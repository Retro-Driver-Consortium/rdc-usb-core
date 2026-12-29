/*
 * usbcore.c - controller discovery, transfer management and device
 * enumeration.
 *
 * Threading model: all enumeration, configuration and synchronous
 * transfers run in one worker context. Host controller schedules are
 * protected by the global OS lock; completions are collected under the
 * lock and their callbacks run after it is released.
 *
 * usbxfer.c in rdc-usb-core: the transfer layer of WINUSB 1.4's src/usbcore.c in the NT-line 1.3 snapshot,
 * lines 1-670, less the includes of other subsystems; the class ticks through
 * the class table (design record 0008; docs/provenance/ranges.json).
 */

#include "usbnt.h"


/* Each controller has its own done list and its own counts of the runs of
   callbacks taken and not yet finished, by the epoch they were taken in
   (USB_HC.DoneHead to DoneEpoch; design record 0056, section 5.1); read and
   written under the lock. Epoch 0 outside a stop; a stop opens epoch 1 at
   its start (UsbXferDrainOpen) and, at its end, closes it and waits out its
   runs (UsbXferDrain), never a run taken before it began, such as one whose
   callback called it (design record 0041, question 203), and never another
   controller's. */

/* The seam's alone: the transfers ended with no controller, which UsbSubmit
   accepted none of (a class core's transfer ended by its own call of
   UsbXferDone; design record 0056, question 512). In no stop's epoch. */
static USB_XFER *LooseHead;
static USB_XFER *LooseTail;

/* ------------------------------------------------------------------ */
/* Descriptor helpers                                                   */
/* ------------------------------------------------------------------ */

const UCHAR *UsbNextDesc(const UCHAR *Cur, const UCHAR *End)
{
    if (Cur == NULL || Cur >= End || Cur[0] < 2) {
        return NULL;
    }
    Cur += Cur[0];
    if (Cur + 2 > End || Cur[0] < 2 || Cur + Cur[0] > End) {
        return NULL;
    }
    return Cur;
}

const UCHAR *UsbFindDesc(const UCHAR *Start, const UCHAR *End, UCHAR Type)
{
    const UCHAR *d = Start;

    while (d != NULL) {
        d = UsbNextDesc(d, End);
        if (d == NULL) {
            return NULL;
        }
        if (d[1] == Type) {
            return d;
        }
        if (d[1] == USB_DT_INTERFACE && Type != USB_DT_INTERFACE) {
            return NULL;
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Transfers                                                            */
/* ------------------------------------------------------------------ */

/* Called by host controller drivers with the lock held */
void UsbXferDone(USB_XFER *Xfer, LONG Status, ULONG Actual)
{
    USB_PIPE *p = Xfer->Pipe;
    USB_HC *hc = Xfer->Owner;
    USB_XFER **head;
    USB_XFER **tail;

    if (!Xfer->Busy) {
        return;
    }
    /* the controller that accepted it, not the one its pipe's device is on:
       a retained transfer outlives its device's slot, which another
       controller's device may have since (design record 0056, section
       5.1); no owner after its end, so a later end UsbSubmit did not
       precede never follows a controller removed since */
    Xfer->Owner = NULL;
    Xfer->Busy = 0;
    Xfer->Status = Status;
    Xfer->Actual = Actual;
    if (p != NULL) {
        USB_XFER *prev = NULL;
        USB_XFER *q = p->Cur;
        while (q != NULL && q != Xfer) {
            prev = q;
            q = q->QNext;
        }
        if (q == Xfer) {
            if (prev == NULL) {
                p->Cur = Xfer->QNext;
            } else {
                prev->QNext = Xfer->QNext;
            }
            if (p->Tail == Xfer) {
                p->Tail = prev;
            }
        }
        Xfer->QNext = NULL;
        if (Status == USB_ERR_STALL) {
            p->Halted = 1;
        }
    }
    head = (hc != NULL) ? &hc->DoneHead : &LooseHead;
    tail = (hc != NULL) ? &hc->DoneTail : &LooseTail;
    Xfer->DoneNext = NULL;
    if (*tail != NULL) {
        (*tail)->DoneNext = Xfer;
    } else {
        *head = Xfer;
    }
    *tail = Xfer;
}

/* Physical address of byte Off of a transfer and the contiguous run from there */
ULONG UsbXferPhys(USB_XFER *X, ULONG Off, ULONG *Run)
{
    ULONG left = X->Length - Off;

    /* a client's page list is RDCU_XFER.Pages, the device address of each
       page; Pfn is then only the mark that there is one (design record
       0056, section 6.5) */
    if (X->Pfn != NULL && X->Req != NULL) {
        const RDCU_DEVADDR *pg = X->Req->Pages;
        ULONG o = X->PageOff + Off;
        ULONG idx = o / USB_PAGE_SIZE;
        ULONG in = o % USB_PAGE_SIZE;
        ULONG run = USB_PAGE_SIZE - in;
        while (run < left && pg[idx + 1] == pg[idx] + USB_PAGE_SIZE) {
            run += USB_PAGE_SIZE;
            idx++;
        }
        *Run = (run < left) ? run : left;
        return (ULONG)pg[o / USB_PAGE_SIZE] + in;
    }
    if (X->Pfn != NULL) {
        ULONG o = X->PageOff + Off;
        ULONG idx = o / USB_PAGE_SIZE;
        ULONG in = o % USB_PAGE_SIZE;
        ULONG run = USB_PAGE_SIZE - in;
        while (run < left && X->Pfn[idx + 1] == X->Pfn[idx] + 1) {
            run += USB_PAGE_SIZE;
            idx++;
        }
        *Run = (run < left) ? run : left;
        return X->Pfn[o / USB_PAGE_SIZE] * USB_PAGE_SIZE + in;
    }
    *Run = left;
    return X->Phys + Off;
}

static void RunCompletions(USB_XFER *List)
{
    while (List != NULL) {
        USB_XFER *next = List->DoneNext;
        if (List->Complete != NULL) {
            List->Complete(List);
        }
        List = next;
    }
}

/* The controller's done list taken, and its run counted in its current
   epoch until DoneRun has made every callback of it. Lock held. */
static USB_XFER *DoneTake(USB_HC *Hc, UCHAR *Epoch)
{
    USB_XFER *list = Hc->DoneHead;

    Hc->DoneHead = NULL;
    Hc->DoneTail = NULL;
    *Epoch = Hc->DoneEpoch;
    if (list != NULL) {
        Hc->DoneRuns[*Epoch]++;
    }
    return list;
}

/* The callbacks of a list DoneTake took, then its run uncounted; the last
   run of a controller removed meanwhile frees it (UsbXferRemoved). No lock
   held. */
static void DoneRun(USB_HC *Hc, USB_XFER *List, UCHAR Epoch)
{
    OS_IRQL irql;
    BOOLEAN last;

    if (List == NULL) {
        return;
    }
    RunCompletions(List);
    irql = HsLock(Hc);
    Hc->DoneRuns[Epoch]--;
    last = (BOOLEAN)(Hc->DoneGone && Hc->DoneRuns[0] == 0 && Hc->DoneRuns[1] == 0);
    HsUnlock(Hc, irql);
    if (last) {
        OsFree(Hc);
    }
}

/* A controller out of the table, stopped and released, its memory not kept
   (usbnt.h): what is still on its done list is called back here, since no
   poll meets it again. TRUE: no run of its callbacks goes on, the caller
   frees it. FALSE: one does (taken before its stop began, by another
   processor or by the poll whose callback this call was made from), and
   that run's end frees it. */
BOOLEAN UsbXferRemoved(USB_HC *Hc)
{
    OS_IRQL irql;
    USB_XFER *list;
    UCHAR epoch;
    BOOLEAN last;

    irql = HsLock(Hc);
    list = DoneTake(Hc, &epoch);
    HsUnlock(Hc, irql);
    /* not yet marked, so this run's end does not free it */
    DoneRun(Hc, list, epoch);
    irql = HsLock(Hc);
    Hc->DoneGone = 1;
    last = (BOOLEAN)(Hc->DoneRuns[0] == 0 && Hc->DoneRuns[1] == 0);
    HsUnlock(Hc, irql);
    return last;
}

/* Opens the stop's epoch, before it ends any transfer: every run taken
   from here until UsbXferDrain counts in epoch 1 (usbnt.h; design record
   0041, question 203). A transfer the stop ends reaches the done list
   after this, so only a run of epoch 1 can hold it. Work context, no lock
   held; serialized as the stop. */
void UsbXferDrainOpen(USB_HC *Hc)
{
    OS_IRQL irql = HsLock(Hc);

    Hc->DoneEpoch = 1;
    HsUnlock(Hc, irql);
}

/* Closes the stop's epoch and waits until every run taken in it has made
   its last callback (usbnt.h; design record 0041, question 203). The
   epoch goes back to 0 first, under the lock, so a run taken later is not
   waited for and ticks that never stop cannot hold the stop; a run taken
   before the stop opened its epoch, the run a stop called from a callback
   is part of among them, is never waited for, so such a stop does not wait
   for itself. Another controller's run is never waited for. Callers are
   serialized (the stop), so epoch 1 has no run left from a stop before. Work context, no lock held; waits (OsSleepMs)
   only while such a run is still in progress on another processor, or in
   a thread of the host that the wait lets run. */
void UsbXferDrain(USB_HC *Hc)
{
    OS_IRQL irql;
    ULONG left;

    irql = HsLock(Hc);
    Hc->DoneEpoch = 0;
    left = Hc->DoneRuns[1];
    HsUnlock(Hc, irql);
    while (left != 0) {
        HsSleep(Hc, 1);
        irql = HsLock(Hc);
        left = Hc->DoneRuns[1];
        HsUnlock(Hc, irql);
    }
}

/* The deferred run of one controller (usbnt.h; design record 0056,
   section 5.3): UsbPollAll's pass for it alone, the host running it and
   never beside itself, so that work never calls it. Deferred context, the
   lock not held on entry. */
void UsbPollOne(USB_HC *Hc)
{
    OS_IRQL irql;
    USB_XFER *list;
    BOOLEAN wake;
    UCHAR epoch = 0;

    irql = HsLock(Hc);
    /* a sleeping controller is not polled, its registers not read; its
       done list is still taken (design record 0042, section 4) */
    if (Hc->Running && !Hc->Sleeping) {
        Hc->Ops->Poll(Hc);
    }
    wake = UsbTtClearTake(Hc);
    list = DoneTake(Hc, &epoch);
    HsUnlock(Hc, irql);
    if (wake) {
        HsWake(Hc);
    }
    DoneRun(Hc, list, epoch);
}

/* The callbacks of what is on the done list, with no poll: the release's,
   from work context when no deferred run can be running (rdcuhost.h,
   RdcuCtlRelease). The lock not held on entry. */
void UsbXferRunDone(USB_HC *Hc)
{
    OS_IRQL irql;
    USB_XFER *list;
    UCHAR epoch = 0;

    irql = HsLock(Hc);
    list = DoneTake(Hc, &epoch);
    HsUnlock(Hc, irql);
    DoneRun(Hc, list, epoch);
}

/* The interrupt of one controller, for a host with one interrupt per
   controller (design record 0041, section 3.6): no other slot read, so a
   removal of another controller never meets it. Interrupt context;
   takes no lock, never waits. The power path owns the window gate.
   The backend owns source claim eligibility. */
BOOLEAN UsbInterruptController(USB_HC *Hc)
{
    /* An unmasked source can still assert after the controller halts.
       The core's handler owns the claim gate until the mask is proven. */
    if (Hc->Closed || Hc->IrqWindowClosed ||
        Hc->Ops->Interrupt == NULL || !Hc->Ops->Interrupt(Hc)) {
        return FALSE;
    }
    (void)RdcuSvcAtomicAdd(&Hc->IrqClaims, 1);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* The interrupt switch and the watchdog (design record 0052; record    */
/* 0049, section 5.2; usbnt.h)                                          */
/* ------------------------------------------------------------------ */

/* One step of IrqStep run inside HsIrqSync: the step goes in and its
   answer comes out through the context, the service returning nothing */
typedef struct _IRQ_SYNC {
    USB_HC *Hc;
    int     Step;
    int     Answer;
    BOOLEAN ReopenWindow;
    const RDCU_U32 *ExpectedClaims;
} IRQ_SYNC;

#define IRQ_OFF_VETOED 2  /* private answer of the excluded watchdog OFF */

/* Interrupt context inside HsIrqSync, controller lock already held.
   The result travels through the context (record 0056, section 2). */
static RDCU_U32 IrqSyncRun(void *Ctx)
{
    IRQ_SYNC *s = (IRQ_SYNC *)Ctx;

    if (s->ExpectedClaims != NULL && s->Hc->IrqClaims != *s->ExpectedClaims) {
        s->Answer = IRQ_OFF_VETOED;
    } else {
        s->Answer = s->Hc->Ops->IrqStep(s->Hc, s->Step);
        if (s->ReopenWindow) {
            s->Hc->IrqWindowClosed = 0;
        }
    }
    return 0;
}

/* The step run excluded from the controller's handler. Lock held, so that
   the poll does not run meanwhile (record 0049, section 5.2) */
static int IrqSync(USB_HC *Hc, int Step, const RDCU_U32 *ExpectedClaims, BOOLEAN ReopenWindow)
{
    IRQ_SYNC s;

    s.Hc = Hc;
    s.Step = Step;
    s.Answer = USB_ERR_NODEV;
    s.ReopenWindow = ReopenWindow;
    s.ExpectedClaims = ExpectedClaims;
    HsIrqSync(Hc, IrqSyncRun, &s);
    return s.Answer;
}

/* Interrupt context inside HsIrqSync, with the controller lock held. */
static RDCU_U32 IrqCloseWindow(void *Ctx)
{
    ((USB_HC *)Ctx)->IrqWindowClosed = 1;
    return 0;
}

/* Work context with the controller lock held, after powered proof. */
void UsbIrqCloseWindow(USB_HC *Hc)
{
    HsIrqSync(Hc, IrqCloseWindow, Hc);
}

/* Whether a step may be made, read with the lock held, where the poll
   cannot fail the controller or mark it removed meanwhile (design record
   0052, section 4.2, step 3) */
static int IrqUsable(USB_HC *Hc)
{
    if (Hc->Removed || Hc->Retired) {
        return USB_ERR_NODEV;
    }
    if (Hc->Failed) {
        return USB_ERR_IO;
    }
    if (!Hc->Running || Hc->Sleeping) {
        return USB_ERR_BUSY;
    }
    return USB_OK;
}

/* The refusals read with no lock held, which only spare a write; the test
   that decides is IrqUsable's, under the lock (section 4.2, step 1) */
static int IrqRefused(USB_HC *Hc)
{
    if (Hc->Ops->IrqStep == NULL) {
        return USB_ERR_PARAM;
    }
    if (Hc->Removed || Hc->Retired) {
        return USB_ERR_NODEV;
    }
    if (!Hc->Running || Hc->Failed || Hc->Sleeping) {
        return USB_ERR_BUSY;
    }
    return USB_OK;
}

/* The watchdog's counts, so that its next look starts afresh. Work
   context, serialized */
static void IrqCountsClear(USB_HC *Hc)
{
    Hc->Irq.Looked = 0;
    Hc->Irq.Stale = 0;
    Hc->Irq.Claims = 0;
    Hc->Irq.LookMs = 0;
    Hc->Irq.StaleMs = 0;
}

/* Reuse the first Command read before a write. Work context, serialized
   with the other Command writers, no lock held. */
ULONG UsbIrqReadCommand(USB_HC *Hc)
{
    ULONG command = HsPciRead(Hc, 4, 2) & 0xFFFF;

    if (Hc->IrqCommand.Owned && !Hc->IrqCommand.Valid && command != 0xFFFF) {
        Hc->IrqCommand.Valid = 1;
        Hc->IrqCommand.Initial = (UCHAR)((command & USB_PCI_INTX_DISABLE) != 0);
    }
    return command;
}

/* Verify even an uncounted write. Use byte enables so a late config
   write cannot undo bus mastering in the low byte. Work, no lock. */
static int IrqWriteCommandByte(USB_HC *Hc, ULONG Offset, ULONG Value, ULONG Mask)
{
    RDCU_STATUS write = HsPciWrite(Hc, Offset, Value, 1);
    ULONG read = HsPciRead(Hc, 4, 2) & 0xFFFF;
    ULONG byte = read >> ((Offset - 4) * 8);

    if (Offset == 5) {
        Hc->IrqCommand.Pending = (UCHAR)(write == RDCU_E_TIMEOUT || write == RDCU_E_BUSY);
    }
    if ((write != RDCU_OK && write != RDCU_E_PCI_UNCOUNTED) ||
        read == 0xFFFF || (byte & Mask) != (Value & Mask)) {
        return USB_ERR_IO;
    }
    return USB_OK;
}

/* Work context, serialized, no lock held. IRQ_ON follows only if the
   line is verified open. MSI uses its own capability (PCI 2.3, 6.8). */
static int IrqCommandOn(USB_HC *Hc)
{
    ULONG command;

    if (!Hc->IrqCommand.Owned || Hc->IrqMode != RDCU_IRQ_LINE) {
        return USB_OK;
    }
    command = UsbIrqReadCommand(Hc);
    if (command == 0xFFFF) {
        return USB_ERR_IRQ_ENABLE;
    }
    if ((command & USB_PCI_INTX_DISABLE) || Hc->IrqCommand.Pending) {
        Hc->IrqCommand.Changed = 1;
        if (IrqWriteCommandByte(Hc, 5, (command & ~USB_PCI_INTX_DISABLE) >> 8,
                                USB_PCI_INTX_DISABLE >> 8) != USB_OK) {
            return USB_ERR_IRQ_ENABLE;
        }
    }
    return USB_OK;
}

static const char IrqCommandAbsent[] = "Interrupt Disable not implemented";

/* Work context, serialized, no lock held, with the ownership grant.
   Return the failed proof, or NULL on success. Require an accepted write
   even if the bit reads set now: a failed ON can still be in flight. */
const char *UsbIrqCommandOff(USB_HC *Hc)
{
    ULONG command = UsbIrqReadCommand(Hc);
    RDCU_STATUS write;
    ULONG read;

    if (command == 0xFFFF) {
        return "Command unreadable";
    }
    Hc->IrqCommand.Changed = 1;
    write = HsPciWrite(Hc, 5, (command | USB_PCI_INTX_DISABLE) >> 8, 1);
    Hc->IrqCommand.Pending = (UCHAR)(write == RDCU_E_TIMEOUT || write == RDCU_E_BUSY);
    read = HsPciRead(Hc, 4, 2) & 0xFFFF;
    if (write != RDCU_OK && write != RDCU_E_PCI_UNCOUNTED) {
        return "Command write refused";
    }
    if (read == 0xFFFF) {
        return "Command unreadable";
    }
    if (!(read & USB_PCI_INTX_DISABLE)) {
        return Hc->IrqCommand.Implemented ? "Interrupt Disable read back clear" :
                                           IrqCommandAbsent;
    }
    Hc->IrqCommand.Implemented = 1;
    return NULL;
}

/* Work context, serialized, no lock held. Only a proved source mask or
   a hand-back reset allows us to reopen the line after disconnect. */
static int IrqRestoreCommand(USB_HC *Hc, ULONG Keep, BOOLEAN RestoreDecode,
                             BOOLEAN SourceMasked, BOOLEAN RestoreFirmware)
{
    ULONG command;
    ULONG want;
    BOOLEAN restoreIntx = (BOOLEAN)(Hc->IrqCommand.Owned && Hc->IrqCommand.Valid &&
                                    (Hc->IrqCommand.StartedLine || Hc->IrqCommand.Changed || RestoreFirmware));

    if (Hc->Removed || Hc->Retired) {
        return USB_ERR_NODEV;
    }
    if (!restoreIntx && !(RestoreDecode && Hc->Bios.CmdValid)) {
        return USB_OK;
    }
    command = HsPciRead(Hc, 4, 2) & 0xFFFF;
    if (command == 0xFFFF) {
        return USB_ERR_NODEV;
    }
    want = Hc->IrqCommand.Initial ? USB_PCI_INTX_DISABLE : 0;
    if (restoreIntx && !SourceMasked && !want &&
        ((command & USB_PCI_INTX_DISABLE) || Hc->IrqCommand.Pending)) {
        UsbLog(LOG_ERR, "%s at %02x:%02x.%u: keeping PCI Interrupt Disable at hand-back, source mask owed\n",
               Hc->Ops->Name, Hc->Bus, Hc->Dev, Hc->Fn);
        return USB_ERR_IO;
    }
    if (RestoreDecode && Hc->Bios.CmdValid) {
        ULONG decode = (command & ~7UL) | (Hc->Bios.PciCmd & 4) |
                       ((Hc->Bios.PciCmd | Keep) & 3);

        if (decode != command) {
            if (Hc->IrqCommand.Owned) {
                if (IrqWriteCommandByte(Hc, 4, decode & 0xFF, 7) != USB_OK) {
                    return USB_ERR_IO;
                }
            } else {
                /* Legacy hand-back preserves the other bits in the word. */
                HsPciWrite(Hc, 4, decode, 2);
            }
        }
    }
    if (restoreIntx) {
        if ((command & USB_PCI_INTX_DISABLE) != want || Hc->IrqCommand.Pending) {
            Hc->IrqCommand.Changed = 1;
            if (IrqWriteCommandByte(Hc, 5, ((command & ~USB_PCI_INTX_DISABLE) | want) >> 8,
                                    USB_PCI_INTX_DISABLE >> 8) != USB_OK) {
                return USB_ERR_IO;
            }
        }
        Hc->IrqCommand.Changed = 0;
    }
    return USB_OK;
}

/* Work context after disconnect and drain, no lock held. */
void UsbIrqReleaseCommand(USB_HC *Hc)
{
    if (!Hc->IrqCommand.Owned || !Hc->IrqCommand.Changed || Hc->Removed || Hc->Retired) {
        return;
    }
    if (Hc->DmaKept || ((Hc->Irq.Armed || Hc->Irq.Live) && !Hc->IrqCommand.Initial)) {
        UsbLog(LOG_ERR, "%s at %02x:%02x.%u: keeping PCI Interrupt Disable at release (%s)\n",
               Hc->Ops->Name, Hc->Bus, Hc->Dev, Hc->Fn,
               Hc->DmaKept ? "DMA kept" : "source mask owed");
    } else if (IrqRestoreCommand(Hc, 0, FALSE,
                                 (BOOLEAN)(!Hc->Irq.Armed && !Hc->Irq.Live), FALSE) != USB_OK) {
        UsbLog(LOG_ERR, "%s at %02x:%02x.%u: cannot restore PCI Interrupt Disable\n",
               Hc->Ops->Name, Hc->Bus, Hc->Dev, Hc->Fn);
    }
}

/* Work context before the firmware offer, no lock held. */
int UsbIrqBiosCommand(USB_HC *Hc, ULONG Keep, BOOLEAN RestoreDecode,
                     BOOLEAN SourceMasked)
{
    return IrqRestoreCommand(Hc, Keep, RestoreDecode,
                             (BOOLEAN)(SourceMasked || (!Hc->Irq.Armed && !Hc->Irq.Live)),
                             (BOOLEAN)(Hc->Bios.Owed && Hc->Bios.GivenCmd));
}

/* PCI configuration is a work service. Check for a removal under the
   lock, then drop it before the PCI step (record 0052, section 4.3).
   Work context, serialized, no lock held on entry. */
static int IrqPciOff(USB_HC *Hc, int Step)
{
    OS_IRQL irql = HsLock(Hc);
    BOOLEAN gone = (BOOLEAN)(Hc->Removed || Hc->Retired);

    HsUnlock(Hc, irql);
    if (gone) {
        return USB_ERR_NODEV;
    }
    if (Step == USB_IRQ_PCI_OFF_MASKED &&
        RdcuSvcWaitCancelled(Hc->Host) != RDCU_CANCEL_NONE) {
        return USB_ERR_ABORTED;
    }
    return Hc->Ops->IrqStep(Hc, Step);
}

/* Work context, serialized, with or without the controller lock.
   A polled takeover with no source owed leaves the host's line alone. */
static BOOLEAN IrqNeedsCommand(USB_HC *Hc)
{
    return (BOOLEAN)(Hc->IrqCommand.Owned &&
                     (Hc->IrqCommand.StartedLine || Hc->IrqCommand.PowerMaskOwed ||
                      Hc->Irq.Armed || Hc->Irq.Live));
}

/* Work context, serialized, no lock held, before step 4 of the stop.
   A stop also masks the registers of a controller started polled. */
static int IrqQuiesce(USB_HC *Hc, UCHAR Kind, const RDCU_U32 *ExpectedClaims,
                      int Step, BOOLEAN PowerStop)
{
    OS_IRQL irql;
    int pci;
    int regs;
    BOOLEAN report;
    BOOLEAN intx = FALSE;
    BOOLEAN resume = (BOOLEAN)(Step == USB_IRQ_RESUME_OFF);
    BOOLEAN powerStopMask = (BOOLEAN)(PowerStop || Hc->HaltMaskDeferred);
    BOOLEAN power = (BOOLEAN)(Step != USB_IRQ_OFF || powerStopMask);
    BOOLEAN pciNeeded = (BOOLEAN)(Hc->Irq.Armed || Hc->Irq.Live ||
                                  (power && Hc->IrqCommand.StartedLine));
    BOOLEAN commandNeeded = (BOOLEAN)(IrqNeedsCommand(Hc) &&
                                     !((resume || powerStopMask) && Hc->IrqMode == RDCU_IRQ_MESSAGE));
    const char *command = "Interrupt Disable not attempted";

    if (Hc->Removed || Hc->Retired) {
        return USB_ERR_NODEV;
    }
    if (Hc->Ops->IrqStep == NULL) {
        return USB_OK;
    }
    /* Close UHCI's PIRQ first so it cannot assert after the handler's
       decline is published. A failed write still owes a PCI mask, and
       the register mask can still suppress its maskable causes. */
    pci = USB_OK;
    if (Kind == 0 && !resume) {
        if (pciNeeded) {
            pci = IrqPciOff(Hc, USB_IRQ_PCI_OFF);
        }
        if (commandNeeded && !Hc->Removed && !Hc->Retired) {
            command = UsbIrqCommandOff(Hc);
        }
    }
    if (Kind != 0 && RdcuSvcWaitCancelled(Hc->Host) != RDCU_CANCEL_NONE) {
        IrqCountsClear(Hc);
        return USB_ERR_ABORTED;
    }
    irql = HsLock(Hc);
    if (Hc->Removed || Hc->Retired) {
        pci = USB_ERR_NODEV;
        regs = USB_ERR_NODEV;
    } else {
        if (Kind != 0) {
            regs = IrqUsable(Hc);
            if (regs != USB_OK) {
                HsUnlock(Hc, irql);
                return regs;
            }
        }
        /* A failed suspend can already have closed the ISR window.
           Once the halt drains, let the ISR service any source we cannot mask. */
        regs = IrqSync(Hc, Step, ExpectedClaims, (BOOLEAN)(resume || powerStopMask));
    }
    IrqCountsClear(Hc);
    if (regs == IRQ_OFF_VETOED) {
        HsUnlock(Hc, irql);
        return regs;
    }
    /* The OHCI poll must not re-enable WDH after the register proof. */
    Hc->Irq.Live = 0;
    if ((Kind != 0 || resume) && !Hc->Removed && !Hc->Retired) {
        /* Keep UHCI's fatal gate until PCI OFF proves the line closed. */
        HsUnlock(Hc, irql);
        pci = USB_OK;
        if (!resume || pciNeeded) {
            pci = IrqPciOff(Hc, resume ? USB_IRQ_RESUME_PCI_OFF : USB_IRQ_PCI_OFF_MASKED);
        }
        if (commandNeeded && pci != USB_ERR_ABORTED && !Hc->Removed && !Hc->Retired) {
            command = UsbIrqCommandOff(Hc);
        }
        irql = HsLock(Hc);
        if (pci == USB_ERR_ABORTED) {
            /* Stop still owes PIRQ even though the register mask committed. */
            Hc->Irq.Armed = 1;
            Hc->Irq.Fallback = 0;
            HsUnlock(Hc, irql);
            return pci;
        }
    }
    if (Hc->Removed || Hc->Retired) {
        pci = USB_ERR_NODEV;
    } else if (command == NULL) {
        intx = (BOOLEAN)(Hc->IrqMode != RDCU_IRQ_MESSAGE);
        command = intx ? "Interrupt Disable set" : "Interrupt Disable does not mask MSI";
    }
    if (intx) {
        Hc->IrqCommand.Masked = 1;
    }
    /* On power-down an owned PCI mask also has to be proven when
       applicable. An accepted write reading an unimplemented bit clear
       still leaves the device-specific masks to be proven. */
    if (commandNeeded && Hc->IrqMode != RDCU_IRQ_MESSAGE &&
        (power || Hc->IrqCommand.PowerMaskOwed)) {
        Hc->IrqCommand.PowerMaskOwed = (UCHAR)(!intx && command != IrqCommandAbsent);
    }
    if (pci == USB_OK && Hc->IrqCommand.PowerMaskOwed) {
        pci = USB_ERR_IO;
    }
    /* A committed register mask publishes fallback even if PIRQ is owed. */
    Hc->Irq.Fallback = (!Hc->Removed && !Hc->Retired && regs == USB_OK) ? Kind : 0;
    /* An unreadable mask gives neither a removal nor a halt proof. */
    Hc->Irq.Armed = (UCHAR)(pci != USB_OK || regs != USB_OK);
    report = (BOOLEAN)(Hc->Irq.Armed && !Hc->Irq.MaskReported &&
                       !Hc->Removed && !Hc->Retired);
    Hc->Irq.MaskReported = Hc->Irq.Armed;
    HsUnlock(Hc, irql);
    if (report && Hc->IrqCommand.Owned) {
        UsbLog(LOG_ERR, "%s at %02x:%02x.%u: %s (LEGSUP %d, registers %d, %s)\n",
               Hc->Ops->Name, Hc->Bus, Hc->Dev, Hc->Fn,
               intx ? "PCI Command bit 10 applied, source mask owed" : "cannot quiesce interrupts",
               pci, regs, command);
    } else if (report) {
        UsbLog(LOG_ERR, "%s at %02x:%02x.%u: cannot quiesce interrupts (PCI %d, registers %d)\n",
               Hc->Ops->Name, Hc->Bus, Hc->Dev, Hc->Fn, pci, regs);
    }
    return pci != USB_OK ? pci : regs;
}

/* Work context, serialized, no lock held, before step 4 of the stop. */
int UsbIrqQuiesce(USB_HC *Hc)
{
    return IrqQuiesce(Hc, 0, NULL, USB_IRQ_OFF, FALSE);
}

/* Work context, no lock held. Keep the saved IRQ mask for delivery ON. */
int UsbIrqQuiesceSleep(USB_HC *Hc)
{
    return IrqQuiesce(Hc, 0, NULL, USB_IRQ_SLEEP_OFF, FALSE);
}

/* Work context, no lock held. D0 and PCI configuration are accessible. */
int UsbIrqQuiesceResume(USB_HC *Hc)
{
    return IrqQuiesce(Hc, 0, NULL, USB_IRQ_RESUME_OFF, FALSE);
}

/* Work context, no lock held, during a failed power transition. */
int UsbIrqQuiescePowerStop(USB_HC *Hc)
{
    return IrqQuiesce(Hc, 0, NULL, USB_IRQ_OFF, TRUE);
}

/* Work context, serialized, no lock held. */
int UsbControllerInterrupts(USB_HC *Hc)
{
    OS_IRQL irql;
    UCHAR armed;
    int r;

    r = IrqRefused(Hc);
    if (r != USB_OK) {
        return r;
    }
    if (Hc->Irq.Live) {
        return USB_OK;
    }
    if (Hc->IrqMode == RDCU_IRQ_LINE && Hc->IrqCommand.Masked && Hc->Irq.Armed) {
        irql = HsLock(Hc);
        r = IrqUsable(Hc);
        HsUnlock(Hc, irql);
        if (r != USB_OK) {
            return r;
        }
        /* Finish the owed masks before opening a line that can already
           have pending enabled causes at the PCI step. */
        r = UsbIrqQuiesce(Hc);
        if (r == USB_ERR_NODEV && (Hc->Removed || Hc->Retired)) {
            return r;
        }
        if (Hc->Irq.Armed) {
            return USB_ERR_IRQ_ENABLE;
        }
    }
    irql = HsLock(Hc);
    r = IrqUsable(Hc);
    armed = Hc->Irq.Armed;
    if (r == USB_OK) {
        Hc->Irq.Armed = 1;
    }
    HsUnlock(Hc, irql);
    if (r != USB_OK) {
        return r;
    }

    /* UHCI's fatal causes can reach the connected handler from PCI_ON,
       before the register enables are set (record 0012, A.3). */
    r = Hc->Ops->IrqStep(Hc, USB_IRQ_PCI_ON);
    if (r == USB_OK) {
        r = IrqCommandOn(Hc);
    }
    irql = HsLock(Hc);
    if (r == USB_ERR_PARAM) {
        /* A controller that declined to build interrupts wrote nothing. */
        Hc->Irq.Armed = armed;
    }
    if (r == USB_OK) {
        r = IrqUsable(Hc);
        if (r == USB_OK) {
            Hc->Irq.Armed = 1;
            r = IrqSync(Hc, USB_IRQ_ON, NULL, FALSE);
        }
    }
    /* Inaccessibility during ON is a failed enable until removal is
       established. The unwind may still owe a mask on a present device. */
    if (r == USB_ERR_NODEV && !Hc->Removed && !Hc->Retired) {
        r = USB_ERR_IO;
    }
    if (r == USB_OK) {
        Hc->IrqCommand.Masked = 0;
        Hc->Irq.Live = 1;
        Hc->Irq.Fallback = 0;
        Hc->Irq.MaskReported = 0;
        IrqCountsClear(Hc);
    }
    HsUnlock(Hc, irql);
    if (r != USB_OK) {
        if (r != USB_ERR_PARAM && !Hc->Removed && !Hc->Retired) {
            (void)UsbIrqQuiesce(Hc);
        }
        return r;
    }
    /* a completion that raised no status while the controller was not
       live raises nothing at the switch, and would otherwise wait for the
       next interrupt on a host whose deferred run follows only a claim
       (xHCI's events queued while IE was 0, IP clear) */
    HsPollAfter(Hc);
    return USB_OK;
}

/* Work context, serialized, no lock held. Kind names a watchdog move,
   or is zero for an explicit request. A kept start lets a stopped
   controller retry an owed mask until release. */
static int IrqToPolled(USB_HC *Hc, UCHAR Kind, const RDCU_U32 *ExpectedClaims)
{
    OS_IRQL irql;
    int r;

    irql = HsLock(Hc);
    if (Hc->Removed || Hc->Retired) {
        r = USB_ERR_NODEV;
    } else if (Hc->Ops->IrqStep == NULL) {
        r = USB_ERR_PARAM;
    } else if (Kind != 0) {
        r = IrqUsable(Hc);
    } else if (Hc->Closed || (!Hc->Running && !Hc->KeptStart) ||
               (Hc->Sleeping && (Hc->Irq.Armed || Hc->Irq.Live))) {
        r = USB_ERR_BUSY;
    } else if (Hc->HaltMaskDeferred && Hc->HaltAdmission != (RDCU_U32)-1) {
        /* The stopped controller owes a mask. The halt still owns the window. */
        r = USB_ERR_IO;
    } else if (Hc->SleepStopMaskOwed) {
        /* D0 may have reopened a source before core resume. The
           closed register window prevents refreshing the proof. */
        r = USB_ERR_IO;
    } else {
        r = USB_OK;
    }
    if (r != USB_OK || Hc->Sleeping ||
        (!Hc->Irq.Armed && !Hc->Irq.Live && (Hc->IrqWindowClosed || !IrqNeedsCommand(Hc)))) {
        HsUnlock(Hc, irql);
        return r;
    }
    HsUnlock(Hc, irql);

    r = IrqQuiesce(Hc, Kind, ExpectedClaims, USB_IRQ_OFF, FALSE);
    if (r == IRQ_OFF_VETOED || r == USB_ERR_ABORTED) {
        return r;
    }
    /* Publish the new delivery before asking the host to run the poll. */
    if (Kind != 0 && Hc->Irq.Fallback == Kind) {
        RdcuSvcDeliveryPolled(Hc->Host);
    }
    if (r == USB_ERR_NODEV && !Hc->Removed && !Hc->Retired) {
        r = USB_ERR_IO;
    }
    /* Pending causes belong to the poll, including OHCI's done queue. */
    if (Hc->Running && !Hc->Removed && !Hc->Retired) {
        HsPollAfter(Hc);
    }
    return r;
}

/* Work context, serialized, no lock held. */
int UsbControllerPolled(USB_HC *Hc)
{
    return IrqToPolled(Hc, 0, NULL);
}

/* the looks' figures (design record 0052, section 7.2; question 416) */
#define IRQ_LOOK_MS         100         /* a look at least this long after the last */
#define IRQ_STALE_LOOKS     3           /* stale looks in a row that make the move */
#define IRQ_STALE_MS        200         /* the first and the last of them at least this far apart */
#define IRQ_STORM_PER_MS    200         /* 200,000 claimed interrupts a second */
#define IRQ_STORM_T_MAX     21474836UL  /* the longest T whose 200 * T fits 32 bits */

/* Work context, no lock held, serialized with delivery and stop. */
int UsbIrqWatch(USB_HC *Hc, RDCU_U32 Claims)
{
    USB_IRQ_STATE *w = &Hc->Irq;
    OS_IRQL irql;
    ULONG now;
    ULONG d;
    ULONG t;
    int pending;
    int r;

    if (Hc->Closed || !w->Live || !Hc->Running || Hc->Failed || Hc->Sleeping ||
        Hc->Removed || Hc->Retired) {
        IrqCountsClear(Hc);
        return 0;
    }
    now = OsTimeMs();
    if (!w->Looked) {
        w->Looked = 1;
        w->Claims = Claims;
        w->LookMs = now;
        w->Stale = 0;
        return 0;
    }
    /* differences modulo 2^32, the count and the clock wrapping there */
    t = (now - w->LookMs) & 0xFFFFFFFFUL;
    if (t < IRQ_LOOK_MS) {
        return 0;
    }
    d = (Claims - w->Claims) & 0xFFFFFFFFUL;
    w->Claims = Claims;
    w->LookMs = now;
    /* a storm, compared exactly: the product cannot overflow for T up to
       IRQ_STORM_T_MAX, and for a longer T no 32-bit D exceeds 200 * T */
    if (t <= IRQ_STORM_T_MAX && d > IRQ_STORM_PER_MS * t) {
        r = IrqToPolled(Hc, USB_IRQ_STORM, NULL);
        if (r == USB_OK) {
            UsbLog(LOG_ERR, "%s at %02x:%02x.%u: %lu interrupts claimed in %lu ms, polling\n",
                   Hc->Ops->Name, Hc->Bus, Hc->Dev, Hc->Fn, d, t);
        }
        return w->Fallback ? w->Fallback : r;
    }
    if (d != 0) {
        w->Stale = 0;
        return 0;
    }
    /* An enabled cause may be waiting for a handler that never runs.
       Read it with the poll and the handler excluded. Leave it pending
       for the next look or for the poll after a successful move. */
    pending = 0;
    if (RdcuSvcWaitCancelled(Hc->Host) != RDCU_CANCEL_NONE) {
        IrqCountsClear(Hc);
        return 0;
    }
    irql = HsLock(Hc);
    if (IrqUsable(Hc) == USB_OK && w->Live) {
        pending = IrqSync(Hc, USB_IRQ_PENDING, NULL, FALSE);
    }
    HsUnlock(Hc, irql);
    if (pending != 1) {
        w->Stale = 0;
        return 0;
    }
    if (w->Stale == 0) {
        w->StaleMs = now;
    }
    if (w->Stale < 255) {
        w->Stale++;
    }
    if (w->Stale >= IRQ_STALE_LOOKS && ((now - w->StaleMs) & 0xFFFFFFFFUL) >= IRQ_STALE_MS) {
        r = IrqToPolled(Hc, USB_IRQ_UNROUTED, &Claims);
        if (r == USB_OK) {
            UsbLog(LOG_ERR, "%s at %02x:%02x.%u: interrupts do not arrive, polling\n",
                   Hc->Ops->Name, Hc->Bus, Hc->Dev, Hc->Fn);
        }
        return w->Fallback ? w->Fallback : (r == IRQ_OFF_VETOED ? 0 : r);
    }
    return 0;
}


/* The contract build's form (design record 0056, sections 4, 5.2 and 5.5,
   question 1157): admission closed by the stop and the cancel word as step
   5b has them; whether the request is given to the core now, held, or
   refused busy is UsbDlAdmit's; a held request is on its pipe's held list,
   not on the queue the core reads, until UsbDlFeed gives it; a client's
   request is numbered and outstanding from its acceptance. Deferred or
   work context; the lock not held on entry. */
int UsbSubmit(USB_XFER *Xfer)
{
    USB_PIPE *p = Xfer->Pipe;
    USB_HC *hc = p->Dev->Hc;
    OS_IRQL irql;
    int r;
    /* read before the lock, the service not being in its list: with the
       cancel word set nothing more is sent (design record 0056, section 4;
       rdcuhost.h, RdcuCtlWork) */
    RDCU_U32 cancel = RdcuSvcWaitCancelled(hc->Host);

    irql = HsLock(hc);
    /* a controller marked removed or failed completes nothing more (records
       0012 and 0018); admission closed by the stop, before its halt */
    if (p->Dev->Gone || !p->Opened || !hc->Running || hc->Removed || hc->Failed || hc->Shut) {
        HsUnlock(hc, irql);
        return USB_ERR_NODEV;
    }
    if (cancel != RDCU_CANCEL_NONE) {
        HsUnlock(hc, irql);
        return cancel == RDCU_CANCEL_GONE ? USB_ERR_NODEV : USB_ERR_ABORTED;
    }
    if (p->Type == USB_EP_ISOCH && (Xfer->Iso == NULL || Xfer->IsoCount == 0 || !hc->IsoOk)) {
        HsUnlock(hc, irql);
        return USB_ERR_PARAM;
    }
    /* a control stage longer than wLength can say, or on a page list, which
       the cores' control paths do not read (design record 0055, section 5) */
    if (p->Type == USB_EP_CONTROL && (Xfer->Length > 0xFFFF || Xfer->Pfn != NULL)) {
        HsUnlock(hc, irql);
        return USB_ERR_PARAM;
    }
    /* an isochronous stream cannot wait out a sleep (design record 0042,
       section 6) */
    if (p->Type == USB_EP_ISOCH && hc->Sleeping) {
        HsUnlock(hc, irql);
        return USB_ERR_BUSY;
    }
    r = UsbDlAdmit(p, Xfer);
    if (r < 0) {
        HsUnlock(hc, irql);
        return r;
    }
    Xfer->Owner = hc;
    Xfer->Busy = 1;
    Xfer->HwOff = 0;
    Xfer->Status = USB_ERR_BUSY;
    Xfer->Actual = 0;
    Xfer->QNext = NULL;
    if (Xfer->Req != NULL) {
        UsbDlAccept(Xfer);
    }
    if (r != 0 || (hc->Sleeping && (hc->Type == HC_UHCI || hc->Type == HC_OHCI))) {
        UsbDlHold(Xfer);
        HsUnlock(hc, irql);
        return USB_OK;
    }
    if (p->Cur == NULL) {
        p->Cur = Xfer;
    } else {
        p->Tail->QNext = Xfer;
    }
    p->Tail = Xfer;
    r = UsbDlGive(Xfer);
    if (r != USB_OK) {
        USB_XFER *prev = NULL;
        USB_XFER *q = p->Cur;
        while (q != NULL && q != Xfer) {
            prev = q;
            q = q->QNext;
        }
        if (prev == NULL) {
            p->Cur = NULL;
        } else {
            prev->QNext = NULL;
        }
        p->Tail = prev;
        Xfer->Owner = NULL;
        Xfer->Busy = 0;
        Xfer->Status = r;
        if (Xfer->Req != NULL) {
            UsbDlRefused(Xfer);
        }
    }
    HsUnlock(hc, irql);
    return r;
}

void UsbCancelPipe(USB_PIPE *Pipe)
{
    OS_IRQL irql;

    /* the requests held, never the core's, ended first (design record
       0056, question 1157) */
    UsbDlEndHeld(Pipe);
    if (Pipe->Cur == NULL) {
        return;
    }
    /* a deferred queue was never given to the core, whose Cancel would read
       descriptors these transfers never had: they end here, in the same
       hold of the lock as the test, so the hub class cannot submit them in
       between (record 0023, section 4.2) */
    irql = HsLock(Pipe->Dev->Hc);
    if (Pipe->TtHold & USB_TT_DEFERRED) {
        Pipe->TtHold &= (UCHAR)~USB_TT_DEFERRED;
        while (Pipe->Cur != NULL) {
            UsbXferDone(Pipe->Cur, USB_ERR_ABORTED, 0);
        }
        HsUnlock(Pipe->Dev->Hc, irql);
        HsPollAfter(Pipe->Dev->Hc);
        return;
    }
    HsUnlock(Pipe->Dev->Hc, irql);
    if (Pipe->Dev->Hc->Running && Pipe->Dev->Hc->Ops->Cancel != NULL && Pipe->HcPriv != NULL) {
        Pipe->Dev->Hc->Ops->Cancel(Pipe);
    }
    irql = HsLock(Pipe->Dev->Hc);
    while (Pipe->Cur != NULL) {
        UsbXferDone(Pipe->Cur, USB_ERR_ABORTED, 0);
    }
    HsUnlock(Pipe->Dev->Hc, irql);
    HsPollAfter(Pipe->Dev->Hc);
}

/* The synchronous control transfer on the contract (design record 0056,
   section 5.3; question 484): its end word and its event are the device's
   (USB_DEV.SyncEnd, CtlEvent), as its transfer (CtlXfer) and its data
   stage (the device's page) are, all lasting to the release; nothing of it
   is on a stack. The callback, made by a deferred run, sets the word and
   the event in one hold of the lock, which the contract allows; after it
   the waiter alone reads them. */
static void SyncDone(USB_XFER *Xfer)
{
    USB_DEV *d = Xfer->Pipe->Dev;
    OS_IRQL irql = HsLock(d->Hc);

    d->SyncEnd = 1;
    HsEventSet(d->Hc, &d->CtlEvent);
    HsUnlock(d->Hc, irql);
}

/* A waiter the cancel word sent away: the device marked unless the
   transfer's end was taken meanwhile (the callback having set the word in
   the same hold as the event, the precedence of cancelled over signalled
   may hide it); HsAbandon's answer. Work context, no lock held. */
static int SyncLeave(USB_DEV *d)
{
    OS_IRQL irql = HsLock(d->Hc);

    if (!d->SyncEnd) {
        d->SyncLeft = 1;
    }
    HsUnlock(d->Hc, irql);
    return HsAbandon(d->Hc);
}

/* The wait for the transfer's end. A wait that came back SYNC_LATE_MS or
   more after its limit slept through a standstill of the machine, in which
   the controller did nothing either: once, a further wait of up to
   SYNC_MORE_MS (design record 0125). Work context, no lock held. */
#define SYNC_LATE_MS    100UL
#define SYNC_MORE_MS    500UL
static RDCU_U32 SyncWait(USB_DEV *d, ULONG TimeoutMs)
{
    ULONG t0 = OsTimeMs();
    RDCU_U32 w = HsEventWait(d->Hc, &d->CtlEvent, TimeoutMs);
    ULONG t;

    if (HsCancelled(w) || HsSignalled(w)) {
        return w;
    }
    t = (OsTimeMs() - t0) & 0xFFFFFFFFUL;
    if (t < TimeoutMs || t - TimeoutMs < SYNC_LATE_MS) {
        return w;
    }
    return HsEventWait(d->Hc, &d->CtlEvent,
                       TimeoutMs < SYNC_MORE_MS ? TimeoutMs : SYNC_MORE_MS);
}

/* Work context, no lock held. The wait is the event's, which a deferred
   run sets: work never polls (section 5.3). A wait the cancel word ends
   leaves at once, its transfer still accepted (SyncLeft): its end is the
   stop's retirement, and its callback then touches the device alone
   (section 5.5); the answer is HsAbandon's. A time-out cancels the pipe,
   which ends the transfer and asks for a deferred run, and waits for the
   callback that run makes. */
static int XferSync(USB_XFER *X, ULONG TimeoutMs)
{
    USB_DEV *d = X->Pipe->Dev;
    USB_HC *hc = d->Hc;
    OS_IRQL irql;
    ULONG t0;
    RDCU_U32 w;
    UCHAR done;
    int r, timedout = 0;

    /* a pipe held for a Clear TT Buffer: its request is sent here, before
       the transfer (record 0023, section 3) */
    if (X->Pipe->TtHold != 0) {
        UsbTtClearSend(hc, X->Pipe);
    }
    irql = HsLock(hc);
    d->SyncEnd = 0;
    /* the default pipe's turn the core's until UsbControl returns, its
       recovery after an error included: no client's request is given to
       the core meanwhile (design record 0056, question 1157) */
    d->SyncTurn = 1;
    HsEventReset(hc, &d->CtlEvent);
    HsUnlock(hc, irql);
    r = UsbSubmit(X);
    if (r == USB_ERR_BUSY && X->Pipe->Type == USB_EP_CONTROL) {
        /* a control transfer of another caller is on the way: a retry,
           class B of section 4 */
        t0 = OsTimeMs();
        while (r == USB_ERR_BUSY && OsTimeMs() - t0 < TimeoutMs) {
            HsSleepB(hc, 1, return HsAbandon(hc));
            r = UsbSubmit(X);
        }
    }
    if (r != USB_OK) {
        return r;
    }
    /* the hold may have come between the test above and the submission
       (record 0023, section 8) */
    if (X->Pipe->TtHold & USB_TT_DEFERRED) {
        UsbTtClearSend(hc, X->Pipe);
    }
    w = SyncWait(d, TimeoutMs);
    if (HsCancelled(w)) {
        return SyncLeave(d);
    }
    if (!HsSignalled(w)) {
        timedout = 1;
        /* that request alone: a client's held behind it stays (design
           record 0056, question 1164); ended before it was given, it never
           went out, and the default pipe, a client's request perhaps on
           it, is not reset (USB_ERR_BUSY, which UsbControl does not) */
        if (!UsbDlCancelOne(X)) {
            timedout = 2;
        }
    }
    for (;;) {
        irql = HsLock(hc);
        done = d->SyncEnd;
        HsUnlock(hc, irql);
        if (done) {
            break;
        }
        w = HsEventWait(hc, &d->CtlEvent, TimeoutMs);
        if (HsCancelled(w)) {
            return SyncLeave(d);
        }
    }
    r = X->Status;
    if (timedout == 2 && r == USB_ERR_ABORTED) {
        return USB_ERR_BUSY;
    }
    return timedout && r == USB_ERR_ABORTED ? USB_ERR_TIMEOUT : r;
}

/* Work sequence, no lock held. Only configuration reads need a second DMA area. */
int UsbControl(USB_DEV *Dev, UCHAR ReqType, UCHAR Req, USHORT Value, USHORT Index,
               USHORT Len, void *Data, ULONG TimeoutMs, ULONG *Actual)
{
    USB_XFER *x = &Dev->CtlXfer;
    UCHAR *setup = Dev->Page;
    UCHAR *bounce = Dev->Page + USB_DEV_DATA_OFF;
    ULONG phys = Dev->PagePhys + USB_DEV_DATA_OFF;
    int r;

    if (Actual != NULL) {
        *Actual = 0;
    }
    if (Dev->Gone) {
        return USB_ERR_NODEV;
    }
    /* a transfer whose waiter left is still accepted, in CtlXfer and the
       page: nothing of the device is sent until the stop has ended it
       (design record 0056, section 5.3) */
    if (Dev->SyncLeft) {
        return USB_ERR_ABORTED;
    }
    if (Len > USB_DEV_DATA_MAX) {
        if (ReqType != (USB_RT_IN | USB_RT_STD | USB_RT_DEVICE) ||
            Req != USB_REQ_GET_DESCRIPTOR || (Value >> 8) != USB_DT_CONFIG ||
            Data == NULL || Dev->CtlBounce != NULL) {
            return USB_ERR_PARAM;
        }
        bounce = (UCHAR *)HsPageAlloc(Dev->Hc, Len, &phys);
        if (bounce == NULL) {
            return USB_ERR_NOMEM;
        }
        Dev->CtlBounce = bounce;
        Dev->CtlBounceLen = Len;
    }
    setup[0] = ReqType;
    setup[1] = Req;
    PUT16(setup + 2, Value);
    PUT16(setup + 4, Index);
    PUT16(setup + 6, Len);
    if (!(ReqType & USB_RT_IN) && Len != 0) {
        UsbMemCpy(bounce, Data, Len);
    }
    UsbMemSet(x, 0, sizeof(*x));
    x->Pipe = &Dev->Ep0;
    x->SetupPhys = Dev->PagePhys;
    x->Buf = bounce;
    x->Phys = phys;
    x->Length = Len;
    x->DirIn = (UCHAR)((ReqType & USB_RT_IN) ? 1 : 0);
    x->Complete = SyncDone;
    x->Context = &Dev->CtlEvent;

    r = XferSync(x, TimeoutMs ? TimeoutMs : 5000);
    if (r == USB_OK && x->Actual > Len) {
        r = USB_ERR_BABBLE;
    }
    if (r == USB_OK) {
        if ((ReqType & USB_RT_IN) && x->Actual != 0 && Data != NULL) {
            UsbMemCpy(Data, bounce, x->Actual);
        }
        if (Actual != NULL) {
            *Actual = x->Actual;
        }
    } else if (!Dev->Gone && (r == USB_ERR_STALL || r == USB_ERR_IO || r == USB_ERR_BABBLE || r == USB_ERR_TIMEOUT)) {
        if (Dev->Hc->Ops->PipeReset != NULL) {
            Dev->Hc->Ops->PipeReset(&Dev->Ep0);
        }
        Dev->Ep0.Halted = 0;
    }
    /* the default pipe's turn given back, a client's request held behind
       it given to the core (design record 0056, question 1157) */
    UsbDlTurnEnd(Dev);
    /* EHCI can take a QH off its pipe without proving its retirement.
       An abandoned waiter likewise cannot vouch for the DMA's lifetime. */
    if (Len > USB_DEV_DATA_MAX && !Dev->SyncLeft && !Dev->Hc->DmaKept &&
        (r == USB_OK || Dev->Ep0.HcPriv != NULL)) {
        HsPageFree(Dev->Hc, bounce, Len);
        Dev->CtlBounce = NULL;
        Dev->CtlBounceLen = 0;
    }
    return r;
}

int UsbGetDescriptor(USB_DEV *Dev, UCHAR Type, UCHAR Index, USHORT LangId, void *Buf, USHORT Len, ULONG *Actual)
{
    return UsbControl(Dev, USB_RT_IN | USB_RT_STD | USB_RT_DEVICE, USB_REQ_GET_DESCRIPTOR,
                      (USHORT)((Type << 8) | Index), LangId, Len, Buf,
                      Type == USB_DT_CONFIG && Len > 9 ? 5000 : 1000, Actual);
}

int UsbOpenPipe(USB_DEV *Dev, USB_PIPE *Pipe, const UCHAR *Ep)
{
    ULONG mark;
    USHORT mps = GET16(Ep + 4);
    int r;
    OS_IRQL irql;

    UsbMemSet(Pipe, 0, sizeof(*Pipe));
    Pipe->Dev = Dev;
    Pipe->Endpoint = (UCHAR)(Ep[2] & 0x0F);
    Pipe->DirIn = (UCHAR)((Ep[2] & 0x80) ? 1 : 0);
    Pipe->Type = (UCHAR)(Ep[3] & 3);
    Pipe->Interval = Ep[6];
    Pipe->MaxPacket = (USHORT)(mps & 0x7FF);
    Pipe->Mult = 1;
    if (Dev->Speed == USB_SPEED_HIGH && (Pipe->Type == USB_EP_ISOCH || Pipe->Type == USB_EP_INTERRUPT)) {
        Pipe->Mult = (UCHAR)(((mps >> 11) & 3) + 1);
        if (Pipe->Mult > 3) {
            Pipe->Mult = 3;
        }
    }
    if (Pipe->Type == USB_EP_ISOCH) {
        Pipe->IsoSlots = UsbIsoSlotUframes(Pipe);
        Pipe->IsoUsage = (UCHAR)(Ep[3] & 0x30);
    }
    if (Dev->Speed == USB_SPEED_SUPER && Dev->Config != NULL) {
        const UCHAR *comp = UsbNextDesc(Ep, Dev->Config + Dev->ConfigLen);
        if (comp != NULL && comp[1] == USB_DT_SS_EP_COMP && comp[0] >= 6) {
            Pipe->MaxBurst = comp[2];
            if (Pipe->Type == USB_EP_ISOCH) {
                Pipe->Mult = (UCHAR)((comp[3] & 3) + 1);
            }
        }
    }
    if (Pipe->MaxPacket == 0) {
        return USB_ERR_PARAM;
    }
    Pipe->Head.Ctl = (RDCU_CTL *)(void *)&Dev->Hc->Head;
    mark = UsbDmaMark(Dev->Hc);
    r = Dev->Hc->Ops->PipeOpen(Pipe);
    if (r != USB_OK) {
        UsbDmaTrim(Dev->Hc, mark);
    }
    if (r == USB_OK) {
        Pipe->Opened = 1;
        /* on the device's list, for retirement (design record 0056,
           section 5.5), linked under the lock, which the snapshot's walk
           holds (design record 0072, section 2) */
        irql = HsLock(Dev->Hc);
        Pipe->DevNext = Dev->Pipes;
        Dev->Pipes = Pipe;
        HsUnlock(Dev->Hc, irql);
        /* an endpoint opened again while its Clear TT Buffer is queued
           starts held (record 0023, section 8) */
        UsbTtClearOpen(Pipe);
    }
    return r;
}

/* After a core's close or reset of a pipe: an isochronous one's can poll
   every such pipe first (UHCI's and EHCI's close, OHCI's and EHCI's
   reset) and so end another pipe's transfer, whose callback is asked for
   here. Work context, no lock held. */
static void DoneAsk(USB_HC *Hc)
{
    OS_IRQL irql = HsLock(Hc);
    BOOLEAN done = (BOOLEAN)(Hc->DoneHead != NULL);

    HsUnlock(Hc, irql);
    if (done) {
        HsKick(Hc);
    }
}

void UsbClosePipe(USB_PIPE *Pipe)
{
    USB_PIPE **at;
    OS_IRQL irql;

    if (!Pipe->Opened) {
        return;
    }
    UsbCancelPipe(Pipe);
    /* after a halt not proven the core's state of the pipe is its kept
       list's (its Retire): nothing is freed that the controller may still
       read (design record 0056, section 5.5) */
    if (!Pipe->Dev->Hc->DmaKept)
    Pipe->Dev->Hc->Ops->PipeClose(Pipe);
    DoneAsk(Pipe->Dev->Hc);
    UsbTtClearForget(Pipe);
    Pipe->Opened = 0;
    /* unlinked under the lock, which the snapshot's walk holds (design
       record 0072, section 2) */
    irql = HsLock(Pipe->Dev->Hc);
    for (at = &Pipe->Dev->Pipes; *at != NULL; at = &(*at)->DevNext) {
        if (*at == Pipe) {
            *at = Pipe->DevNext;
            break;
        }
    }
    Pipe->DevNext = NULL;
    HsUnlock(Pipe->Dev->Hc, irql);
}

int UsbResetPipeToggle(USB_PIPE *Pipe)
{
    int r = USB_OK;

    if (Pipe->Cur != NULL) {
        UsbCancelPipe(Pipe);
    }
    if (Pipe->Dev->Hc->Ops->PipeReset != NULL) {
        r = Pipe->Dev->Hc->Ops->PipeReset(Pipe);
        DoneAsk(Pipe->Dev->Hc);
    }
    if (r == USB_OK) {
        Pipe->Toggle = 0;
        Pipe->Halted = 0;
    }
    return r;
}

/* Reset the physical USB port and rebuild the controller's default endpoint.
 * The worker serializes address-zero access. The caller drains every client
 * and closes all non-control endpoints before entering; it restores the saved
 * configuration/interfaces and pipes afterwards. No arrival/removal is faked.
 */
int UsbResetDevice(USB_DEV *Dev)
{
    ULONG mark;
    const HCD_OPS *ops = Dev->Hc->Ops;
    UCHAR address = Dev->Address, speed = Dev->Speed, descriptor[18];
    ULONG got = 0;
    int r;

    if (Dev->Gone || !Dev->Hc->Running || Dev->Hc->Removed) return USB_ERR_NODEV;
    /* endpoint 0's pending Clear TT Buffer is sent before the reset takes
       the device through address 0, where it would no longer be found
       (record 0023, section 8) */
    if (Dev->Ep0.TtHold != 0) UsbTtClearSend(Dev->Hc, &Dev->Ep0);
    UsbClosePipe(&Dev->Ep0);
    if (ops->DevFree != NULL) ops->DevFree(Dev);
    r = Dev->Parent ? HubResetChild(Dev, &speed) : ops->PortReset(Dev->Hc, Dev->Port, &speed);
    /* a root port's reset, one line at the level of the port status change
       lines, before every return that follows it (design record 0072,
       section 6) */
    if (!Dev->Parent) {
        UsbLog(LOG_DBG, "%s port %d reset for device %u: %d speed %u\n", ops->Name, Dev->Port, Dev->Index, r,
               speed);
    }
    if (r == USB_PORT_HANDOFF) r = USB_ERR_NODEV;
    if (r != USB_OK) return r;
    /* A different speed may need new endpoint/TT descriptors: require PnP. */
    if (speed != Dev->Speed) return USB_ERR_NODEV;
    /* a root reset the cancel word ended: nothing more written to the port,
       as in UsbPortPoll (design record 0056, section 4, class B); the
       default pipe is closed and the core's device state freed already */
    if (!Dev->Parent && RdcuSvcWaitCancelled(Dev->Hc->Host) != RDCU_CANCEL_NONE) {
        return HsAbandon(Dev->Hc);
    }
    if (!Dev->Parent) ops->PortClearChange(Dev->Hc, Dev->Port);
    /* class B of section 4 (design record 0056): abandoned on the contract
       by the failure path; here, before DevInit, the default pipe is
       closed and the core's device state freed already */
    HsSleepB(Dev->Hc, 20, return HsAbandon(Dev->Hc));
    Dev->Address = 0;
    Dev->Ep0.Toggle = 0;
    Dev->Ep0.Halted = 0;
    Dev->Ep0.Cur = Dev->Ep0.Tail = NULL;
    Dev->Ep0.HcPriv = NULL;
    r = ops->DevInit(Dev);
    if (r != USB_OK) goto fail;
    mark = UsbDmaMark(Dev->Hc);
    r = ops->PipeOpen(&Dev->Ep0);
    if (r != USB_OK) {
        ops->PipeClose(&Dev->Ep0);
        UsbDmaTrim(Dev->Hc, mark);
        goto fail;
    }
    Dev->Ep0.Opened = 1;
    UsbTtClearOpen(&Dev->Ep0);
    if (ops->DevSetAddress != NULL) {
        r = ops->DevSetAddress(Dev);
    } else {
        /* Keep the previous address reserved in AddrMap throughout reset. */
        r = UsbControl(Dev, USB_RT_OUT | USB_RT_STD | USB_RT_DEVICE,
                       USB_REQ_SET_ADDRESS, address, 0, 0, NULL, 1000, NULL);
        if (r == USB_OK) {
            HsSleepB(Dev->Hc, 10, r = HsAbandon(Dev->Hc); goto fail);
            Dev->Address = address;
        }
    }
    if (r != USB_OK) goto fail;
    HsSleepB(Dev->Hc, 2, r = HsAbandon(Dev->Hc); goto fail);
    if (ops->DevUpdate != NULL) {
        r = ops->DevUpdate(Dev);
        if (r != USB_OK) goto fail;
    }
    r = UsbGetDescriptor(Dev, USB_DT_DEVICE, 0, 0, descriptor, sizeof(descriptor), &got);
    if (r == USB_OK) {
        int i;
        if (got != sizeof(descriptor)) r = USB_ERR_IO;
        else for (i = 0; i < 18; i++) if (descriptor[i] != Dev->DevDesc[i]) { r = USB_ERR_NODEV; break; }
    }
    if (r == USB_OK) return USB_OK;
fail:
    /* a control wait the cancel word ended left its transfer accepted: the
       default pipe and the core's state stay for the stop's retirement and
       UsbDevForgetAll (design record 0056, section 5.3) */
    if (!Dev->SyncLeft) {
    UsbClosePipe(&Dev->Ep0);
    if (ops->DevFree != NULL) ops->DevFree(Dev);
    }
    if (ops->DevSetAddress == NULL) Dev->Address = address;
    return r;
}

/*
 * Service interval of an isochronous endpoint in microframes: 2^(bInterval-1)
 * microframes at high/super speed, 2^(bInterval-1) frames at full speed.
 */
ULONG UsbIsoSlotUframes(USB_PIPE *Pipe)
{
    ULONG b = Pipe->Interval;

    if (b < 1) {
        b = 1;
    }
    if (b > 16) {
        b = 16;
    }
    if (Pipe->Dev->Speed == USB_SPEED_HIGH || Pipe->Dev->Speed == USB_SPEED_SUPER) {
        return 1UL << (b - 1);
    }
    return 8UL << (b - 1);
}

int UsbSetInterface(USB_DEV *Dev, UCHAR Interface, UCHAR Alt)
{
    return UsbControl(Dev, USB_RT_OUT | USB_RT_STD | USB_RT_INTERFACE, USB_REQ_SET_INTERFACE,
                      Alt, Interface, 0, NULL, 1000, NULL);
}

int UsbClearHalt(USB_PIPE *Pipe)
{
    int r;

    r = UsbControl(Pipe->Dev, USB_RT_OUT | USB_RT_STD | USB_RT_ENDPOINT, USB_REQ_CLEAR_FEATURE,
                   USB_FEATURE_ENDPOINT_HALT, (USHORT)(Pipe->Endpoint | (Pipe->DirIn ? 0x80 : 0)),
                   0, NULL, 1000, NULL);
    /* Synchronize the host DATA0 state only after the device accepted the
       clear. A failed control/reset must not publish a usable endpoint. */
    if (r != USB_OK) return r;
    return UsbResetPipeToggle(Pipe);
}
