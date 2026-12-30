/*
 * rdcuctl.c - the shared layer's part of the host contract's entries for
 * the cores of src/common's shared layer (design record 0056, sections 2,
 * 5.3 to 5.6 and 6.2, its step 5b): the state made once at the create
 * and freed at the destroy, the settings latched and the inventory's
 * fields reset at each start, the deferred run of one controller, the
 * work entry's pass, the stop in the contract's order (admission closed,
 * the halt or the fence, the host's step, the retirement, the detach),
 * the close, the release, and the notices the seam does not have; with
 * step 7, the device layer's parts (rdcudev.c) at each of them; and the
 * log's part of these cores, the controller's identity (design record
 * 0060, section 4, step 2a) and its counters, with the clear's part
 * (design record 0072, section 4), which call usblogw.c's writers; and
 * the snapshot of these cores (record 0072, sections 1 and 2), each
 * core giving its registers' and schedule's readers. A
 * core's members of its table (src/include/rdcucore.h) call these from
 * their own; a host calls none of them. Declared in usbnt.h.
 *
 * Until the interim seam's end (record 0056, step 11) the contract build's
 * alone, the seam build an empty unit (question 1121); now its one form.
 *
 * Context: each function's own, stated in usbnt.h: work, no lock held,
 * serialized by the host with the controller's other work entries, unless
 * said.
 *
 * C89, ASCII.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */


#include "rdcustart.h"
#include "usbnt.h"
#include "rdcukept.h"
#include "usblogw.h"

/* ---- Create and destroy (section 5.6) ----------------------------- */

int UsbCtlNew(RDCU_HOST *Host, const RDCU_PCI_ID *Id, const RDCU_CORE *Core, const HCD_OPS *Ops,
              UCHAR Type, USB_HC **Out)
{
    USB_HC *hc;

    *Out = NULL;
    /* the kept transfers' queue after USB_HC in the same block (step 7):
       USB_HC's size is a whole number of its alignment, a pointer's at
       least, which is RDCU_KEPT's */
    hc = (USB_HC *)OsAlloc(sizeof(USB_HC) + sizeof(RDCU_KEPT));
    if (hc == NULL) {
        return USB_ERR_NOMEM;
    }
    UsbMemSet(hc, 0, sizeof(USB_HC) + sizeof(RDCU_KEPT));
    hc->Kept = (RDCU_KEPT *)(void *)(hc + 1);
    hc->Devs = (USB_DEV *)OsAlloc(USB_MAX_DEVICES * sizeof(USB_DEV));
    if (hc->Devs == NULL) {
        OsFree(hc);
        return USB_ERR_NOMEM;
    }
    UsbMemSet(hc->Devs, 0, USB_MAX_DEVICES * sizeof(USB_DEV));
    if (UsbDmaCreate(hc) != USB_OK) {
        OsFree(hc->Devs);
        OsFree(hc);
        return USB_ERR_NOMEM;
    }
    hc->Head.Core = Core;
    hc->Host = Host;
    hc->Ops = Ops;
    hc->Type = Type;
    hc->VendorId = (USHORT)Id->Vendor;
    hc->DeviceId = (USHORT)Id->Device;
    /* whole, for the log's identity section (record 0060, section 4) */
    hc->Id = *Id;
    /* closed until a start opens it: nothing is admitted before */
    hc->Shut = 1;
    *Out = hc;
    return USB_OK;
}

void UsbCtlFree(USB_HC *Hc)
{
    /* a controller whose halt was not proven keeps its state, its kept
       pipes and its held transfers' records for the run (section 5.6;
       record 0006) */
    if (Hc->DmaKept) {
        return;
    }
    UsbDmaDestroy(Hc);
    OsFree(Hc->Devs);
    OsFree(Hc);
}

/* ---- The start (sections 5.6 and 6.2) ------------------------------ */

/* A firmware record given by the host (RDCU_START.Firmware; design record
   0073, section 4, questions 1490 and 1492): taken once per USB_HC, before
   the core's take-over, only when it holds: its Size at least this build's,
   its Id the create's, its Reserved words 0, its flags 0 or 1, and its
   Legsup 0 for a class other than UHCI. One that does not hold, or one
   given after a record was taken, is ignored and logged, the start going
   on as with none. Taken, the obligation joins any already held (Owed is
   cleared only when the controller is relinquished), Noted is set so that
   no take-over writes Saved and Legsup after it, and the record's PciCmd,
   where read, stands in for the host's PciCommand at this start and every
   later one. Work context, from UsbCtlStart alone. */
static void UsbCtlTakeRecord(USB_HC *Hc, const RDCU_BIOS_RECORD *Rec)
{
    if (Hc->Bios.Given) {
        UsbLog(LOG_ERR, "bios: a second firmware record, ignored\n");
        return;
    }
    if (Rec->Size < sizeof(RDCU_BIOS_RECORD) ||
        Rec->Id.Vendor != Hc->Id.Vendor || Rec->Id.Device != Hc->Id.Device ||
        Rec->Id.Class != Hc->Id.Class || Rec->Id.Revision != Hc->Id.Revision ||
        Rec->Reserved[0] != 0 || Rec->Reserved[1] != 0 || Rec->Reserved[2] != 0 ||
        Rec->Owed > 1 || Rec->Offered > 1 || Rec->CmdValid > 1 ||
        (Hc->Type != HC_UHCI && Rec->Legsup != 0)) {
        UsbLog(LOG_ERR, "bios: a firmware record malformed or for another kind of controller, ignored\n");
        return;
    }
    if (Rec->Owed) {
        Hc->Bios.Owed = 1;
    }
    Hc->Bios.Offered = (UCHAR)Rec->Offered;
    Hc->Bios.Legsup = (USHORT)Rec->Legsup;
    Hc->Bios.Noted = 1;
    if (Rec->CmdValid) {
        Hc->Bios.GivenCmd = 1;
        Hc->Bios.PciCmd = (USHORT)Rec->PciCmd;
        Hc->Bios.CmdValid = 1;
    }
    Hc->Bios.Given = 1;
}

RDCU_STATUS UsbCtlBiosRecord(RDCU_CTL *Ctl, RDCU_BIOS_RECORD *Out)
{
    USB_HC *Hc = (USB_HC *)(void *)Ctl;

    if (Out == NULL) {
        return RDCU_E_PARAM;
    }
    if (Hc->Counts[RDCU_CTLC_STARTS] == 0 && Hc->Counts[RDCU_CTLC_STARTS_FAILED] == 0) {
        return RDCU_E_REFUSED;
    }
    UsbMemSet(Out, 0, sizeof(*Out));
    Out->Version = RDCU_CONTRACT_VERSION;
    Out->Size = sizeof(RDCU_BIOS_RECORD);
    Out->Id = Hc->Id;
    Out->Owed = Hc->Bios.Owed ? 1 : 0;
    Out->Offered = Hc->Bios.Offered ? 1 : 0;
    Out->CmdValid = Hc->Bios.CmdValid ? 1 : 0;
    Out->PciCmd = Hc->Bios.PciCmd;
    Out->Legsup = (Hc->Type == HC_UHCI) ? Hc->Bios.Legsup : 0;
    return RDCU_OK;
}

/* Work context, serialized with PCI writers, no lock held on entry. */
int UsbCtlStart(USB_HC *Hc, const RDCU_START *Start)
{
    OS_IRQL irql;
    ULONG i;
    int port;
    int r;

    if (!RdcuStartSettingsValid(Start)) {
        return USB_ERR_PARAM;
    }
    if (Hc->Running) {
        return USB_ERR_BUSY;
    }
    /* its held transfers and kept pipes live in its state, which a start
       would reset while the controller may still read what they name */
    if (Hc->DmaKept) {
        return USB_ERR_DMAKEPT;
    }
    if (Hc->Removed) {
        return USB_ERR_NODEV;
    }
    /* the host gives its own default as the Value of an absent or invalid
       setting, so every Value is the one to use */
    for (i = 0; i < RDCU_START_MIN_SETTING_COUNT; i++) {
        Hc->Set[i] = (ULONG)Start->Settings[i].Value;
    }
    /* the two xHCI rules' values, 0 to 2, latched like every other entry;
       nothing in the shared layer reads them, and the xHCI adapter reads
       RDCU_START.Settings itself (record 0121, section 8) */
    Hc->Set[RDCU_SET_XHCI_PACKET_ALIGN] =
        RdcuStartXhciSetting(Start, RDCU_SET_XHCI_PACKET_ALIGN,
                             RDCU_SET_XHCI_PACKET_ALIGN_DEFAULT);
    Hc->Set[RDCU_SET_XHCI_DOORBELL_READBACK] =
        RdcuStartXhciSetting(Start, RDCU_SET_XHCI_DOORBELL_READBACK,
                             RDCU_SET_XHCI_DOORBELL_READBACK_DEFAULT);
    /* off by a found 0 alone (record 0129) */
    Hc->Set[RDCU_SET_ISO_BEFORE_INTERRUPT] =
        (RdcuStartHasIsoSetting(Start) &&
         Start->Settings[RDCU_SET_ISO_BEFORE_INTERRUPT].State == RDCU_SET_FOUND &&
         Start->Settings[RDCU_SET_ISO_BEFORE_INTERRUPT].Value == 0) ? 0 : RDCU_SET_ISO_BEFORE_INTERRUPT_DEFAULT;
    /* one word of the image, the last start's setting (section 5.1) */
    UsbDebugLevel = Hc->Set[RDCU_SET_DEBUG_LEVEL];
    /* a firmware record taken keeps its PCI Command value over every
       later start (design record 0073, section 4) */
    if (!Hc->Bios.Given) {
        Hc->Bios.PciCmd = (USHORT)Start->PciCommand;
        Hc->Bios.CmdValid = (UCHAR)(Start->PciCommandValid ? 1 : 0);
    }
    if (Start->Firmware != NULL) {
        UsbCtlTakeRecord(Hc, Start->Firmware);
    }
    /* the controller's first window and the delivery the host chose
       (step 5c): a memory window's address, an I/O window's first port */
    Hc->Mmio = (UCHAR *)Start->Windows[0].Base;
    Hc->MmioLen = (ULONG)Start->Windows[0].Length;
    Hc->IoBase = (ULONG)Start->Windows[0].Port;
    Hc->IrqMode = Start->IrqMode;
    /* A failed restore can leave our own bit or a pending write behind. */
    if (!Hc->IrqCommand.Valid || !Hc->IrqCommand.Changed) {
        UsbMemSet(&Hc->IrqCommand, 0, sizeof(Hc->IrqCommand));
    } else {
        Hc->IrqCommand.StartedLine = 0;
        Hc->IrqCommand.Implemented = 0;
        Hc->IrqCommand.Masked = 0;
    }
    Hc->IrqCommand.Owned = (UCHAR)((Start->Caps & RDCU_CAP_INTX_OWNED) != 0);
    if (Hc->IrqCommand.Owned && Hc->Bios.GivenCmd) {
        Hc->IrqCommand.Valid = 1;
        Hc->IrqCommand.Initial = (UCHAR)((Hc->Bios.PciCmd & USB_PCI_INTX_DISABLE) != 0);
    }

    /* USB_HC's row of section 5.6's inventory: what each start resets. The
       rest is kept: the host, type, identity and table; the firmware's
       notes but Acquired, Returned and Outcome; DmaKept and Removed, with
       which no start comes here; the device generation; AddrMap, which
       the detaches clear. The done list, the hub list and the held list
       are empty by now, the release having run the first and the detach
       ended the others. MaxXfer to IsoOk are the core's Start's. */
    irql = HsLock(Hc);
    Hc->Failed = 0;
    Hc->Sleeping = 0;
    Hc->IrqWindowClosed = 0;  /* start runs before interrupt connection */
    Hc->SleepStopMaskOwed = 0;
    Hc->HaltMaskDeferred = 0;
    (void)RdcuSvcAtomicXchg(&Hc->HaltAdmission, 0);
    for (port = 0; port <= USB_MAX_PORTS; port++) {
        Hc->PortRetry[port] = 0;
        Hc->PortGbps[port] = 0;
        Hc->RootDev[port] = NULL;
        /* each port's first status of the start logged (record 0072,
           section 6) */
        Hc->PortSeen[port] = 0;
        /* the change bit's run counted afresh (design record 0074,
           section 5) */
        Hc->PortStand[port] = 0;
    }
    /* the frame counter's watch not synced: no reading of the run
       before is a time of this one (design record 0074, section 3) */
    UsbMemSet(&Hc->FrameWatch, 0, sizeof(Hc->FrameWatch));
    UsbMemSet(&Hc->Irq, 0, sizeof(Hc->Irq));
    Hc->Bios.Acquired = 0;
    Hc->Bios.Returned = 0;
    Hc->Bios.Outcome = 0;
    Hc->DoneEpoch = 0;
    Hc->Told = 0;
    UsbDlStart(Hc);
    Hc->Shut = 0;
    HsUnlock(Hc, irql);
    (void)RdcuSvcAtomicXchg(&Hc->Closed, 0);

    Hc->StartPollStallUs = HsStartPollStallUs(Start->Caps);
    r = Hc->Ops->Start(Hc);
    Hc->StartPollStallUs = 0;
    irql = HsLock(Hc);
    if (r != USB_OK) {
        Hc->Running = 0;
        Hc->Shut = 1;
        USB_COUNT(Hc, RDCU_CTLC_STARTS_FAILED);
    } else {
        Hc->IrqCommand.StartedLine = (UCHAR)(Hc->IrqMode == RDCU_IRQ_LINE ||
                                             Hc->IrqMode == RDCU_IRQ_MESSAGE);
        USB_COUNT(Hc, RDCU_CTLC_STARTS);
    }
    HsUnlock(Hc, irql);
    UsbCtlTell(Hc);
    return r;
}

/* ---- The deferred run and the work entry (sections 5.3 and 6.1) ---- */

/* Controller lock held. The frame and port watches exclude sleep time. */
void UsbCtlSleepMarks(USB_HC *Hc, UCHAR Mark)
{
    int i;

    for (i = 0; i < USB_MAX_DEVICES; i++) {
        USB_DEV *dev = HsDev(Hc, i);
        if (dev->InUse || Mark == 0) {
            dev->Sleeping = (UCHAR)(Mark == USB_SLEEP_KEPT);
        }
    }
    if (Mark == USB_SLEEP_KEPT) {
        /* The next running sample must exclude the sleep interval. */
        Hc->IsoAxis.Running = 0;
    }
    Hc->Sleeping = Mark;
    Hc->Irq.Looked = 0;
    Hc->FrameWatch.Synced = 0;
    for (i = 0; i <= USB_MAX_PORTS; i++) {
        Hc->PortStand[i] = 0;
    }
}

/* Serialized work, no lock held. Port 1 is the low bit of Keep. */
void UsbCtlResumeDevices(USB_HC *Hc, ULONG Keep)
{
    int port;
    int i;

    for (port = 1; port <= Hc->NumPorts && port <= USB_MAX_PORTS; port++) {
        if (!(Keep & (1UL << (port - 1))) && Hc->RootDev[port] != NULL) {
            UsbDevDetach(Hc->RootDev[port]);
            Hc->RootDev[port] = NULL;
        }
    }
    for (i = 0; i < USB_MAX_DEVICES; i++) {
        USB_DEV *dev = HsDev(Hc, i);
        if (dev->InUse && !dev->Gone && dev->IsHub) {
            HubResumed(dev);
        }
    }
}

/* Serialized work, no lock held, the schedule restored. */
void UsbCtlWakeDevices(USB_HC *Hc)
{
    OS_IRQL irql = HsLock(Hc);

    UsbCtlSleepMarks(Hc, 0);
    HsUnlock(Hc, irql);
    HsKick(Hc);
    HsWake(Hc);
}

/* Any thread allowed to halt, no lock held. Only one host halt can run.
   A closed gate is biased by -1, so a late increment cannot enter. */
BOOLEAN UsbCtlHaltEnter(USB_HC *Hc)
{
    if (RdcuSvcAtomicAdd(&Hc->HaltAdmission, 1) == 1) {
        return TRUE;
    }
    UsbCtlHaltLeave(Hc);
    return FALSE;
}

/* Halt thread, no lock held. Leave after register access or undo a
   rejected increment. */
void UsbCtlHaltLeave(USB_HC *Hc)
{
    (void)RdcuSvcAtomicAdd(&Hc->HaltAdmission, -1);
}

static BOOLEAN Stop(USB_HC *Hc, BOOLEAN Gone, BOOLEAN Power, BOOLEAN SkipWindow);

/* Serialized work, no lock held. The stop clears the marks and proves DMA. */
RDCU_STATUS UsbCtlSleepFailed(USB_HC *Hc, int Error)
{
    BOOLEAN gone = (BOOLEAN)(Error == USB_ERR_NODEV || Hc->Removed);
    BOOLEAN proven;
    OS_IRQL irql;
    ULONG i;
    ULONG started;

    /* A host sleep can run deferred work before the halt drains. */
    irql = HsLock(Hc);
    if (!Hc->Sleeping) {
        UsbCtlSleepMarks(Hc, USB_SLEEP_KEPT);
    }
    HsUnlock(Hc, irql);
    /* Close admission and drain the caller that incremented first,
       even if the host has already cancelled ordinary waits. */
    (void)RdcuSvcAtomicAdd(&Hc->HaltAdmission, -1);
    started = RdcuSvcClockMs();
    for (i = 0; Hc->HaltAdmission != (RDCU_U32)-1 && i < 100; i++) {
        HsSleepWhole(Hc, 1);
        /* A host sleep can return after its requested millisecond. */
        if (RdcuSvcClockMs() - started >= 100) {
            break;
        }
    }
    proven = Stop(Hc, gone, TRUE, (BOOLEAN)(Hc->HaltAdmission != (RDCU_U32)-1));

    if (gone) {
        return RDCU_E_GONE;
    }
    return (Error == USB_ERR_LOST && proven) ? RDCU_E_LOST : RDCU_E_FAILED;
}

/* Deferred context, no lock held. */
void UsbCtlDeferred(USB_HC *Hc)
{
    /* after the close nothing: no register, no callback, no kick */
    if (Hc->Closed) {
        return;
    }
    UsbPollOne(Hc);
    /* the requests held given in turn, the kept transfers told, the pipes
       spent freed (step 7) */
    UsbDlDeferred(Hc);
    /* hubs detached whose status transfer this run called back */
    UsbHubReap(Hc, FALSE);
    UsbCtlTell(Hc);
}

/* With the cancel word set nothing more is sent: the pass ends at the
   first step that finds it (design record 0056, section 4, class B) */
static BOOLEAN Cancelled(USB_HC *Hc)
{
    return (BOOLEAN)(RdcuSvcWaitCancelled(Hc->Host) != RDCU_CANCEL_NONE);
}

/* Work context inside the host power gate, no contract lock held. */
RDCU_U32 UsbCtlWork(USB_HC *Hc, RDCU_U32 *NotBefore)
{
    (void)NotBefore;
    if (!Hc->Closed && !Cancelled(Hc) && Hc->Irq.Live && Hc->Running &&
        !Hc->Sleeping && !Hc->Failed && !Hc->Removed && !Hc->Retired) {
        (void)UsbIrqWatch(Hc, Hc->IrqClaims);
    }
    /* the hardware part of each request form's cancel owed (step 7) */
    UsbDlWork(Hc);
    /* the translators' buffers first, so that the ports and hubs served
       after find them free (record 0023, section 3); each step only while
       the cancel word is clear, the stop following once it is set */
    if (!Cancelled(Hc)) {
        UsbTtClearSend(Hc, NULL);
    }
    if (!Cancelled(Hc) && Hc->Running) {
        UsbPortPoll(Hc);
    }
    if (!Cancelled(Hc)) {
        HubServiceAll(Hc);
    }
    UsbCtlTell(Hc);
    return RDCU_WORK_IDLE;
}

/* ---- The stop and the retirement (section 5.5) --------------------- */

/* One pipe's queue: ended as aborted, or, after a halt not proven, held
   when it is on client pages and was given to the core. A request held
   apart from the queue (USB_PIPE.HeldHead: a cancel's gate, a Clear TT
   Buffer's hold, the default pipe's turn) was never the core's, so it
   ends first. A client's request is held kept (UsbXferHold, step 7), the
   core's own on USB_HC.KeptHead. Lock taken; never waits. */
static void RetirePipe(USB_HC *Hc, USB_PIPE *Pipe, BOOLEAN Proven)
{
    OS_IRQL irql;
    USB_XFER *x;

    UsbDlEndHeld(Pipe);
    irql = HsLock(Hc);
    Pipe->TtHold &= (UCHAR)~USB_TT_DEFERRED;
    while ((x = Pipe->Cur) != NULL) {
        if (!Proven && x->Pfn != NULL) {
            /* off the queue, still Busy: the controller may still write
               its pages, so it is never ended (record 0045, section 5) */
            Pipe->Cur = x->QNext;
            if (Pipe->Tail == x) {
                Pipe->Tail = NULL;
            }
            x->QNext = NULL;
            if (UsbXferHold(Hc, x)) {
                continue;
            }
            if (Hc->KeptTail != NULL) {
                Hc->KeptTail->QNext = x;
            } else {
                Hc->KeptHead = x;
            }
            Hc->KeptTail = x;
        } else {
            UsbXferDone(x, USB_ERR_ABORTED, 0);
        }
    }
    HsUnlock(Hc, irql);
}

void UsbCtlRetire(USB_HC *Hc, BOOLEAN Proven)
{
    USB_PIPE *p;
    int i;

    /* the core first: its schedule's queues back, or its state kept */
    if (Hc->Ops->Retire != NULL) {
        Hc->Ops->Retire(Hc, Proven);
    }
    for (i = 0; i < USB_MAX_DEVICES; i++) {
        USB_DEV *d = HsDev(Hc, i);
        if (!d->InUse) {
            continue;
        }
        RetirePipe(Hc, &d->Ep0, Proven);
        for (p = d->Pipes; p != NULL; p = p->DevNext) {
            RetirePipe(Hc, p, Proven);
        }
    }
    /* the callbacks of what was ended: a deferred run's, or the release's
       after the close */
    HsPollAfter(Hc);
}

/* Work context, serialized, no lock held on entry. */
BOOLEAN UsbCtlStop(USB_HC *Hc, BOOLEAN Gone)
{
    return Stop(Hc, Gone, FALSE, FALSE);
}

/* Serialized work, no lock held. A skipped window owes a mask retry. */
static BOOLEAN Stop(USB_HC *Hc, BOOLEAN Gone, BOOLEAN Power, BOOLEAN SkipWindow)
{
    OS_IRQL irql;
    BOOLEAN proven;
    BOOLEAN fenced = FALSE;
    BOOLEAN asleep;
    UCHAR armed;
    UCHAR maskReported;
    int port;
    int i;

    /* Close admission before masking, but keep deferred polling out
       until the controller has halted or stopped running (record 0110). */
    irql = HsLock(Hc);
    asleep = (BOOLEAN)(!Power && !Gone && Hc->IrqWindowClosed);
    Hc->Shut = 1;
    USB_COUNT(Hc, RDCU_CTLC_STOPS);
    /* a stop ran in this start: RdcuSvcKeptDone owed at the release (a
       failed start, which no stop follows, makes neither call) */
    Hc->KeptStart = 1;
    if (SkipWindow || asleep) {
        Hc->DmaKept = 1;
        Hc->Running = 0;
    }
    if (asleep) {
        Hc->SleepStopMaskOwed = 1;
    }
    if (SkipWindow) {
        Hc->HaltMaskDeferred = 1;
        Hc->Irq.Armed = 1;
    }
    if (Gone) {
        Hc->Removed = 1;
    }
    if (Hc->Removed) {
        Hc->DmaKept = 1;
    }
    HsUnlock(Hc, irql);

    /* 2: mask before halt, while the host still supplies interrupt
       exclusion. Only the halt proves that DMA has stopped. */
    if (!Hc->Removed && !SkipWindow && !asleep) {
        if (Power) {
            (void)UsbIrqQuiescePowerStop(Hc);
        } else {
            (void)UsbIrqQuiesce(Hc);
        }
    }
    /* The core keeps memory when it cannot prove the halt. The host
       fences a removed controller (record 0018), so the client pages
       may go back after mastering is off while core memory stays kept. */
    if (Hc->Running) {
        Hc->Ops->Stop(Hc);
    }
    irql = HsLock(Hc);
    for (i = 0; i < USB_MAX_DEVICES; i++) {
        HsDev(Hc, i)->Sleeping = 0;
    }
    Hc->Sleeping = 0;
    proven = (BOOLEAN)(Hc->DmaKept == 0);
    armed = Hc->Irq.Armed;
    maskReported = Hc->Irq.MaskReported;
    UsbMemSet(&Hc->Irq, 0, sizeof(Hc->Irq));
    Hc->Irq.Armed = armed;
    Hc->Irq.MaskReported = maskReported;
    HsUnlock(Hc, irql);
    if (!proven && Hc->Removed && !SkipWindow) {
        fenced = (BOOLEAN)HsBusMasterOff(Hc);
    }
    (void)RdcuSvcCtlStep(Hc->Host, RDCU_STEP_HALTED);

    /* 3: the retirement, then the detach, which finds empty queues and,
       after a halt not proven, frees nothing of the core's */
    UsbCtlRetire(Hc, (BOOLEAN)(proven || fenced));
    for (port = 1; port <= Hc->NumPorts && port <= USB_MAX_PORTS; port++) {
        if (Hc->RootDev[port] != NULL) {
            UsbDevDetach(Hc->RootDev[port]);
            Hc->RootDev[port] = NULL;
        }
    }
    /* the devices whose release a left control wait put off, on a root
       port or not, their transfers retired by now */
    UsbDevForgetAll(Hc);
    UsbCtlTell(Hc);
    return proven;
}

/* ---- The close and the release ------------------------------------- */

void UsbCtlClose(USB_HC *Hc)
{
    (void)RdcuSvcAtomicXchg(&Hc->Closed, 1);
}

/* Work context after delivery drains, with no contract lock held. */
int UsbCtlKeepRelease(USB_HC *Hc, int Status)
{
    OS_IRQL irql = HsLock(Hc);

    Hc->DmaKept = 1;
    HsUnlock(Hc, irql);
    UsbCtlTell(Hc);
    return Status;
}

/* Work context after delivery drains, with no contract lock held. */
void UsbCtlRelease(USB_HC *Hc)
{
    int i;
    int released;

    /* the completions still queued, from this work context, no deferred
       run running (rdcuhost.h); the callbacks wake and kick nothing, the
       controller being closed */
    UsbXferRunDone(Hc);
    UsbDlReleaseNotices(Hc);
    /* The private schedules may still name detached state. Verify the
       backend can release them before reaping it or returning the pool. */
    if (Hc->Ops->Release != NULL) {
        released = Hc->Ops->Release(Hc);
        if (released != USB_OK && !Hc->DmaKept) {
            (void)UsbCtlKeepRelease(Hc, released);
        }
    }
    if (!Hc->DmaKept) {
        /* EHCI may have ended held transfers that still name detached state. */
        UsbXferRunDone(Hc);
        UsbDlRelease(Hc);
        UsbHubReap(Hc, TRUE);
        UsbDmaRelease(Hc);
        for (i = 0; i < USB_MAX_DEVICES; i++) {
            USB_DEV *d = HsDev(Hc, i);
            if (d->CtlBounce != NULL) {
                HsPageFree(Hc, d->CtlBounce, d->CtlBounceLen);
                d->CtlBounce = NULL;
                d->CtlBounceLen = 0;
            }
            if (d->Page != NULL) {
                HsPageFree(Hc, d->Page, USB_PAGE_SIZE);
                d->Page = NULL;
                d->PagePhys = 0;
            }
        }
    }
    UsbCtlTell(Hc);
    /* Reopening INTx must follow even the backend's late completions. */
    UsbIrqReleaseCommand(Hc);
}

/* ---- The notices (section 2) and the statuses (section 6.3) -------- */

void UsbCtlTell(USB_HC *Hc)
{
    OS_IRQL irql;
    UCHAR due = 0;

    irql = HsLock(Hc);
    if (Hc->DmaKept && !(Hc->Told & USB_TOLD_KEPT)) {
        due |= USB_TOLD_KEPT;
    }
    if (Hc->Failed && !(Hc->Told & USB_TOLD_FAILED)) {
        due |= USB_TOLD_FAILED;
    }
    if (Hc->Removed && !(Hc->Told & USB_TOLD_GONE)) {
        due |= USB_TOLD_GONE;
    }
    Hc->Told |= due;
    HsUnlock(Hc, irql);
    /* none of the three is in the controller lock's list of calls */
    if (due & USB_TOLD_GONE) {
        RdcuSvcWaitCancel(Hc->Host, RDCU_CANCEL_GONE);
    }
    /* once for the run, a core's halt entry perhaps first (KeptTold) */
    if ((due & USB_TOLD_KEPT) && RdcuSvcAtomicXchg(&Hc->KeptTold, 1) == 0) {
        RdcuSvcDmaKeep(Hc->Host);
    }
    if (due & USB_TOLD_FAILED) {
        RdcuSvcReportFailed(Hc->Host, USB_FAIL_FATAL, RDCU_NULL);
    }
}

/* ---- The log's part: the identity (record 0060, section 4) --------- */

#define CTL_IDENT_WORDS 9UL

static RDCU_U32 Hc2LogCore(UCHAR Type)
{
    switch (Type) {
    case HC_UHCI:
        return RDCU_LOG_CORE_UHCI;
    case HC_OHCI:
        return RDCU_LOG_CORE_OHCI;
    case HC_EHCI:
        return RDCU_LOG_CORE_EHCI;
    default:
        return RDCU_LOG_IDENT_NONE;
    }
}

/* The image's writer: words at At, none written that would reach past
   Max; End the bytes written so. */
typedef struct UsbSnapW {
    unsigned char  *B;
    RDCU_U32        Max;
    RDCU_U32        At;
    RDCU_U32        End;
} USB_SNAPW;

static void SnapPut(USB_SNAPW *W, RDCU_U32 V)
{
    if (W->At <= W->Max && W->Max - W->At >= 4) {
        RdcuLogwPut32(W->B, W->At, V);
        W->End = W->At + 4;
    }
    W->At += 4;
}

/* A root port's words (RDCU_SNAPT_*): its register as read, or
   RDCU_SNAP_NONE; the status the poll last saw; its failed attempts. The
   lock held. */
static void SnapPort(USB_SNAPW *W, const USB_HC *Hc, RDCU_U32 Port, RDCU_U32 Reg)
{
    SnapPut(W, Reg);
    SnapPut(W, (RDCU_U32)Hc->PortSeen[Port]);
    SnapPut(W, (RDCU_U32)Hc->PortRetry[Port]);
}

/* One controller's sections (record 0060, section 4; record 0072, section
   4): its identity, then its counters and its root ports, each of the two
   copied in one hold of its lock, both flagged off at the shared layer's
   debug level 0. A words section that does not fit is left out whole. */
RDCU_STATUS UsbCtlLogPart(RDCU_CTL *Ctl, RDCU_LOG_PART *Part, const USB_SNAP_CORE *Core)
{
    USB_HC *hc = (USB_HC *)(void *)Ctl;
    RDCU_LOGW_ENTRY en;
    OS_IRQL irql;
    ULONG regs[USB_SNAP_REGS_MAX + USB_MAX_PORTS];
    RDCU_U32 bytes = CTL_IDENT_WORDS * 4UL;
    RDCU_U32 cbytes = RDCU_CTLC_WORDS * 4UL;
    RDCU_U32 pbytes;
    RDCU_U32 ports;
    RDCU_U32 at = Part->At;
    RDCU_U32 level = (RDCU_U32)UsbDebugLevel;
    RDCU_U32 w;
    RDCU_U32 i;
    BOOLEAN regsOk;

    ports = (RDCU_U32)hc->NumPorts;
    if (ports > USB_MAX_PORTS) {
        ports = USB_MAX_PORTS;
    }
    pbytes = ports * RDCU_SNAPT_WORDS * 4UL;
    Part->Needed = bytes + (level != 0 ? cbytes + pbytes : 0UL);
    Part->End = at;
    Part->Cut = 0;
    /* asked with no room: nothing written */
    if (Part->Image == NULL) {
        return RDCU_OK;
    }
    en.Kind = RDCU_LOG_KIND_CTL_IDENT;
    en.Instance = Part->Instance;
    en.Version = 1UL;
    en.Flags = 0;
    en.Offset = 0;
    en.Bytes = 0;
    /* these cores have no start epoch, no records and no ladder */
    en.Epoch = 0;
    en.First = en.Next = en.Lost = 0;
    en.Units = 0;
    if (at <= Part->Max && Part->Max - at >= bytes) {
        /* the words read under the controller's lock one at a time; the
           core kind by its type (HC_UHCI to HC_EHCI) */
        w = Hc2LogCore(hc->Type);
        RdcuLogwPut32(Part->Image, at, w);
        RdcuLogwPut32(Part->Image, at + 4, RDCU_LOG_IDENT_NONE);
        RdcuLogwPut32(Part->Image, at + 8, (hc->Id.Vendor & 0xFFFFUL) | ((hc->Id.Device & 0xFFFFUL) << 16));
        RdcuLogwPut32(Part->Image, at + 12, (hc->Id.Revision & 0xFFUL) | ((hc->Id.Class & 0xFFFFFFUL) << 8));
        irql = HsLock(hc);
        w = hc->Running ? 1UL : 0UL;
        HsUnlock(hc, irql);
        RdcuLogwPut32(Part->Image, at + 16, w);
        irql = HsLock(hc);
        w = hc->Failed ? 1UL : 0UL;
        HsUnlock(hc, irql);
        RdcuLogwPut32(Part->Image, at + 20, w);
        /* no ladder: the image's level applied, the value this
           controller's start set it from, and none refused (record 0072,
           section 4) */
        irql = HsLock(hc);
        w = (RDCU_U32)hc->Set[RDCU_SET_DEBUG_LEVEL];
        HsUnlock(hc, irql);
        RdcuLogwPut32(Part->Image, at + 24, level);
        RdcuLogwPut32(Part->Image, at + 28, w);
        RdcuLogwPut32(Part->Image, at + 32, 0UL);
        en.Offset = at;
        en.Bytes = bytes;
        en.Units = CTL_IDENT_WORDS;
        at += bytes;
    } else {
        /* a words section that does not fit is left out whole */
        en.Flags = RDCU_LOGS_CUT_BY_MAX;
        Part->Cut = 1;
    }
    RdcuLogwEntry(Part->Image, Part->EntryAt, &en);
    /* the counters (record 0072, section 3), one hold for the block */
    en.Kind = RDCU_LOG_KIND_CTL_COUNTERS;
    en.Flags = 0;
    en.Offset = 0;
    en.Bytes = 0;
    en.Units = 0;
    if (level == 0) {
        /* nothing served at this verbosity */
        en.Flags = RDCU_LOGS_OFF;
    } else if (at <= Part->Max && Part->Max - at >= cbytes) {
        irql = HsLock(hc);
        for (i = 0; i < RDCU_CTLC_WORDS; i++) {
            RdcuLogwPut32(Part->Image, at + 4 * i, hc->Counts[i]);
        }
        HsUnlock(hc, irql);
        en.Offset = at;
        en.Bytes = cbytes;
        en.Units = RDCU_CTLC_WORDS;
        at += cbytes;
    } else {
        en.Flags = RDCU_LOGS_CUT_BY_MAX;
        Part->Cut = 1;
    }
    RdcuLogwEntry(Part->Image, Part->EntryAt + RDCU_LOG_ENTRY_BYTES, &en);
    /* the root ports (record 0072, section 4): the registers by the
       snapshot's rule, in one hold with the poll's words */
    en.Kind = RDCU_LOG_KIND_CTL_PORTS;
    en.Flags = 0;
    en.Offset = 0;
    en.Bytes = 0;
    en.Units = 0;
    if (level == 0) {
        en.Flags = RDCU_LOGS_OFF;
    } else if (at <= Part->Max && Part->Max - at >= pbytes) {
        USB_SNAPW pw;

        pw.B = Part->Image;
        pw.Max = Part->Max;
        pw.At = at;
        pw.End = at;
        irql = HsLock(hc);
        regsOk = (BOOLEAN)(hc->Running && !hc->Sleeping && !hc->Removed && !hc->Retired && Core->Regs(hc, regs));
        for (i = 1; i <= ports; i++) {
            SnapPort(&pw, hc, i, regsOk ? (RDCU_U32)regs[Core->RegWords + i - 1] : RDCU_SNAP_NONE);
        }
        HsUnlock(hc, irql);
        en.Offset = at;
        en.Bytes = pbytes;
        en.Units = ports;
        at += pbytes;
    } else {
        en.Flags = RDCU_LOGS_CUT_BY_MAX;
        Part->Cut = 1;
    }
    RdcuLogwEntry(Part->Image, Part->EntryAt + 2 * RDCU_LOG_ENTRY_BYTES, &en);
    Part->End = at;
    return RDCU_OK;
}

RDCU_STATUS UsbCtlLogClear(RDCU_CTL *Ctl)
{
    USB_HC *hc = (USB_HC *)(void *)Ctl;
    OS_IRQL irql;

    /* no notes to clear: the clear is counted, no counter goes back */
    irql = HsLock(hc);
    USB_COUNT(hc, RDCU_CTLC_LOG_CLEARS);
    HsUnlock(hc, irql);
    return RDCU_OK;
}

/* ---- The snapshot (record 0072, sections 1 and 2) ------------------ */

static RDCU_U32 SnapSpeed(UCHAR S)
{
    switch (S) {
    case USB_SPEED_LOW:     return RDCU_SPEED_LOW;
    case USB_SPEED_HIGH:    return RDCU_SPEED_HIGH;
    case USB_SPEED_SUPER:   return RDCU_SPEED_SUPER;
    default:                return RDCU_SPEED_FULL;
    }
}

/* The slot a device's Parent or TtHub names, by its address among the
   controller's slots, never by following it (record 0072, section 2):
   the allocation clears a slot inside the lock's hold, but the slot list
   is the first pass's and a pointer is read as it is, so it is matched,
   not followed. FFh for none. */
static RDCU_U32 SnapSlot(USB_HC *Hc, const USB_DEV *P)
{
    RDCU_U32 i;

    for (i = 0; i < USB_MAX_DEVICES; i++) {
        if (P == HsDev(Hc, i)) {
            return i;
        }
    }
    return 0xFFUL;
}

static void SnapDev(USB_SNAPW *W, USB_HC *Hc, UCHAR Slot, const USB_DEV *D)
{
    RDCU_U32 f = 0;
    const USB_DEV *parent = D->Parent;
    const USB_DEV *tt = D->TtHub;

    if (D->IsHub) f |= RDCU_SNAPDF_HUB;
    if (D->Ready) f |= RDCU_SNAPDF_READY;
    if (D->Gone) f |= RDCU_SNAPDF_GONE;
    if (D->Presented) f |= RDCU_SNAPDF_PRESENTED;
    if (D->Absent) f |= RDCU_SNAPDF_ABSENT;
    if (D->Sleeping) f |= RDCU_SNAPDF_SLEEPING;
    if (D->KeptAny) f |= RDCU_SNAPDF_KEPT_ANY;
    if (D->HubMtt) f |= RDCU_SNAPDF_HUB_MTT;
    SnapPut(W, (RDCU_U32)Slot | ((RDCU_U32)D->Address << 8) | (SnapSpeed(D->Speed) << 16) |
                   ((RDCU_U32)D->Depth << 24));
    SnapPut(W, (RDCU_U32)D->Port | ((RDCU_U32)D->RootPort << 8) | (SnapSlot(Hc, parent) << 16) |
                   (SnapSlot(Hc, tt) << 24));
    SnapPut(W, (RDCU_U32)D->TtPort | ((RDCU_U32)D->HubPorts << 8) | (f << 16) | ((RDCU_U32)D->ConfigValue << 24));
    SnapPut(W, (RDCU_U32)D->DevDesc[8] | ((RDCU_U32)D->DevDesc[9] << 8) | ((RDCU_U32)D->DevDesc[10] << 16) |
                   ((RDCU_U32)D->DevDesc[11] << 24));
    SnapPut(W, (RDCU_U32)D->DevDesc[12] | ((RDCU_U32)D->DevDesc[13] << 8) | ((RDCU_U32)D->DevDesc[4] << 16) |
                   ((RDCU_U32)D->DevDesc[7] << 24));
    SnapPut(W, (RDCU_U32)D->Gen);
    SnapPut(W, (RDCU_U32)D->ResetStep | ((RDCU_U32)D->Resetting << 8) | ((RDCU_U32)D->SyncTurn << 16) |
                   ((RDCU_U32)D->SyncLeft << 24));
    SnapPut(W, (RDCU_U32)D->KeptIfs);
}

static void SnapPipe(USB_SNAPW *W, UCHAR Slot, const USB_PIPE *P)
{
    RDCU_U32 f = 0;

    if (P->Opened) f |= RDCU_SNAPPF_OPENED;
    if (P->Halted) f |= RDCU_SNAPPF_HALTED;
    if (P->Toggle) f |= RDCU_SNAPPF_TOGGLE;
    if (P->Client) f |= RDCU_SNAPPF_CLIENT;
    if (P->Reserve) f |= RDCU_SNAPPF_RESERVE;
    if (P->Closing) f |= RDCU_SNAPPF_CLOSING;
    if (P->Kept) f |= RDCU_SNAPPF_KEPT;
    if (P->Late) f |= RDCU_SNAPPF_LATE;
    if (P->Fed) f |= RDCU_SNAPPF_FED;
    if (P->Cur != NULL) f |= RDCU_SNAPPF_QUEUED;
    SnapPut(W, (RDCU_U32)Slot | (((RDCU_U32)(P->Endpoint & 0x0F) | (P->DirIn ? 0x80UL : 0UL)) << 8) |
                   ((RDCU_U32)P->Type << 16) | ((RDCU_U32)P->Interval << 24));
    SnapPut(W, (RDCU_U32)P->MaxPacket | ((RDCU_U32)P->Mult << 16) | ((RDCU_U32)P->MaxBurst << 24));
    SnapPut(W, f | (((RDCU_U32)P->TtHold & 0xFUL) << 12) | ((RDCU_U32)P->Iface << 16));
    SnapPut(W, (RDCU_U32)P->Seq);
    SnapPut(W, (RDCU_U32)P->Gate);
}

static void SnapState(USB_SNAPW *W, const USB_HC *Hc)
{
    RDCU_U32 f = 0;
    RDCU_U32 m = 0;
    const USB_BIOS_STATE *b = &Hc->Bios;

    if (Hc->Running) f |= RDCU_SNAPSF_RUNNING;
    if (Hc->Failed) f |= RDCU_SNAPSF_FAILED;
    if (Hc->Removed) f |= RDCU_SNAPSF_REMOVED;
    if (Hc->Retired) f |= RDCU_SNAPSF_RETIRED;
    if (Hc->DmaKept) f |= RDCU_SNAPSF_DMA_KEPT;
    if (Hc->Shut) f |= RDCU_SNAPSF_SHUT;
    if (Hc->Hot) f |= RDCU_SNAPSF_HOT;
    if (Hc->IsoOk) f |= RDCU_SNAPSF_ISO_OK;
    if (b->Saved) m |= 0x01;
    if (b->Owed) m |= 0x02;
    if (b->Acquired) m |= 0x04;
    if (b->Offered) m |= 0x08;
    if (b->Returned) m |= 0x10;
    if (b->CmdValid) m |= 0x20;
    if (b->Noted) m |= 0x40;
    SnapPut(W, (Hc->Id.Vendor & 0xFFFFUL) | ((Hc->Id.Device & 0xFFFFUL) << 16));
    SnapPut(W, (Hc->Id.Revision & 0xFFUL) | ((Hc->Id.Class & 0xFFFFFFUL) << 8));
    SnapPut(W, f | ((RDCU_U32)Hc->Sleeping << 8) | ((RDCU_U32)Hc->Told << 16));
    SnapPut(W, (RDCU_U32)Hc->NumPorts);
    SnapPut(W, (RDCU_U32)Hc->IrqMode);
    SnapPut(W, (RDCU_U32)Hc->Irq.Live | ((RDCU_U32)Hc->Irq.Fallback << 8) | ((RDCU_U32)Hc->Irq.Stale << 16) |
                   ((RDCU_U32)Hc->Irq.Looked << 24));
    SnapPut(W, (RDCU_U32)Hc->Irq.Claims);
    SnapPut(W, m | ((RDCU_U32)b->Outcome << 8) | ((RDCU_U32)b->PciCmd << 16));
    SnapPut(W, (RDCU_U32)b->Legsup);
    SnapPut(W, (RDCU_U32)Hc->IoBase);
    SnapPut(W, (RDCU_U32)Hc->MmioPhys);
    SnapPut(W, (RDCU_U32)Hc->MmioLen);
    SnapPut(W, (RDCU_U32)Hc->MaxXfer);
    SnapPut(W, (RDCU_U32)Hc->SgMax);
    SnapPut(W, (RDCU_U32)Hc->DevGen);
    SnapPut(W, (RDCU_U32)Hc->IsoMaxPackets);
    SnapPut(W, (RDCU_U32)Hc->TtSeq);
    SnapPut(W, (RDCU_U32)Hc->DoneRuns[0]);
    SnapPut(W, (RDCU_U32)Hc->DoneRuns[1]);
    SnapPut(W, (RDCU_U32)Hc->DoneEpoch | ((RDCU_U32)Hc->DoneGone << 8) | ((RDCU_U32)Hc->KeptStart << 16));
    SnapPut(W, (RDCU_U32)Hc->Irq.LookMs);
    SnapPut(W, (RDCU_U32)Hc->Irq.StaleMs);
}

RDCU_STATUS UsbCtlSnapshot(RDCU_CTL *Ctl, const USB_SNAP_CORE *Core, void *Buffer, RDCU_SIZE Max,
                           RDCU_SIZE *Bytes)
{
    USB_HC *hc = (USB_HC *)(void *)Ctl;
    USB_SNAPW w;
    OS_IRQL irql;
    ULONG regs[USB_SNAP_REGS_MAX + USB_MAX_PORTS];
    ULONG sched[USB_SNAP_SCHED_MAX];
    RDCU_U32 clock;
    RDCU_U32 ports;
    RDCU_U32 devs = 0;
    RDCU_U32 pipes = 0;
    UCHAR slot[USB_MAX_DEVICES];
    RDCU_U32 count[USB_MAX_DEVICES];
    RDCU_U32 k;
    RDCU_U32 n;
    RDCU_U32 nreg;
    RDCU_U32 nsched;
    RDCU_U32 at[7];
    RDCU_U32 end;
    RDCU_U32 i;
    BOOLEAN regsOk;
    BOOLEAN schedOk;
    USB_DEV *d;
    USB_PIPE *p;

    if (Bytes == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    *Bytes = 0;
    if (Buffer == RDCU_NULL || Max < RDCU_SNAP_HEADER_BYTES) {
        return RDCU_E_PARAM;
    }
    w.B = (unsigned char *)Buffer;
    /* a max above 2^32 - 1 taken as 2^32 - 1, as the export takes it */
    w.Max = (RDCU_U32)Max;
    if ((RDCU_SIZE)w.Max != Max) {
        w.Max = 0xFFFFFFFFUL;
    }
    w.At = RDCU_SNAP_HEADER_BYTES;
    w.End = RDCU_SNAP_HEADER_BYTES;
    /* the clock before the hold: inside it no service but the lock's and
       the register reads of the core's reader */
    clock = RdcuSvcClockMs();
    nreg = (RDCU_U32)Core->RegWords;
    nsched = (RDCU_U32)Core->SchedWords;

    irql = HsLock(hc);
    ports = (RDCU_U32)hc->NumPorts;
    if (ports > USB_MAX_PORTS) {
        ports = USB_MAX_PORTS;
    }
    /* the first pass: the slots in use and each one's pipes, its default
       pipe and its list, which its open and close link under this lock.
       A slot's membership is not under the lock (its allocation and
       release), so this list is the image's, kept for the copy */
    for (i = 0; i < USB_MAX_DEVICES; i++) {
        d = HsDev(hc, i);
        if (d->InUse) {
            n = 1;
            for (p = d->Pipes; p != NULL; p = p->DevNext) {
                n++;
            }
            slot[devs] = (UCHAR)i;
            count[devs] = n;
            devs++;
            pipes += n;
        }
    }
    /* the registers only while the core runs the controller awake; never
       one removed or retired, whose function may be gone or powered down */
    regsOk = (BOOLEAN)(hc->Running && !hc->Sleeping && !hc->Removed && !hc->Retired && Core->Regs(hc, regs));
    schedOk = Core->Sched(hc, sched);

    at[0] = RDCU_SNAP_HEADER_BYTES + RDCU_SNAPB_WORDS * 4UL;    /* state */
    at[1] = at[0] + RDCU_SNAPS_WORDS * 4UL;                     /* counters */
    at[2] = at[1] + RDCU_CTLC_WORDS * 4UL;                      /* registers */
    at[3] = at[2] + nreg * 4UL;                                 /* ports */
    at[4] = at[3] + ports * RDCU_SNAPT_WORDS * 4UL;             /* schedule */
    at[5] = at[4] + nsched * 4UL;                               /* devices */
    at[6] = at[5] + devs * RDCU_SNAPD_WORDS * 4UL;              /* pipes */
    end = at[6] + pipes * RDCU_SNAPP_WORDS * 4UL;

    SnapPut(&w, at[0]);
    SnapPut(&w, RDCU_SNAPS_WORDS);
    SnapPut(&w, at[1]);
    SnapPut(&w, RDCU_CTLC_WORDS);
    SnapPut(&w, at[2]);
    SnapPut(&w, nreg);
    SnapPut(&w, at[3]);
    SnapPut(&w, ports);
    SnapPut(&w, RDCU_SNAPT_WORDS);
    SnapPut(&w, at[4]);
    SnapPut(&w, nsched);
    SnapPut(&w, at[5]);
    SnapPut(&w, devs);
    SnapPut(&w, RDCU_SNAPD_WORDS);
    SnapPut(&w, at[6]);
    SnapPut(&w, pipes);
    SnapPut(&w, RDCU_SNAPP_WORDS);
    SnapState(&w, hc);
    for (i = 0; i < RDCU_CTLC_WORDS; i++) {
        SnapPut(&w, hc->Counts[i]);
    }
    for (i = 0; i < nreg; i++) {
        SnapPut(&w, regsOk ? (RDCU_U32)regs[i] : RDCU_SNAP_NONE);
    }
    for (i = 1; i <= ports; i++) {
        SnapPort(&w, hc, i, regsOk ? (RDCU_U32)regs[nreg + i - 1] : RDCU_SNAP_NONE);
    }
    for (i = 0; i < nsched; i++) {
        SnapPut(&w, schedOk ? (RDCU_U32)sched[i] : RDCU_SNAP_NONE);
    }
    for (k = 0; k < devs; k++) {
        SnapDev(&w, hc, slot[k], HsDev(hc, slot[k]));
    }
    /* each slot's pipes as counted: one its list no longer holds (the slot
       released and cleared since the first pass) given as none */
    for (k = 0; k < devs; k++) {
        d = HsDev(hc, slot[k]);
        SnapPipe(&w, slot[k], &d->Ep0);
        p = d->Pipes;
        for (n = 1; n < count[k]; n++) {
            if (p != NULL) {
                SnapPipe(&w, slot[k], p);
                p = p->DevNext;
            } else {
                for (i = 0; i < RDCU_SNAPP_WORDS; i++) {
                    SnapPut(&w, RDCU_SNAP_NONE);
                }
            }
        }
    }
    HsUnlock(hc, irql);

    RdcuLogwPut32(w.B, 4UL * RDCU_SNAPH_MAGIC, RDCU_SNAP_MAGIC);
    RdcuLogwPut32(w.B, 4UL * RDCU_SNAPH_VERSION, RDCU_SNAP_VERSION);
    RdcuLogwPut32(w.B, 4UL * RDCU_SNAPH_HEADER_BYTES, RDCU_SNAP_HEADER_BYTES);
    RdcuLogwPut32(w.B, 4UL * RDCU_SNAPH_TOTAL_BYTES, w.End);
    RdcuLogwPut32(w.B, 4UL * RDCU_SNAPH_NEEDED_BYTES, end);
    RdcuLogwPut32(w.B, 4UL * RDCU_SNAPH_CORE, Hc2LogCore(hc->Type));
    RdcuLogwPut32(w.B, 4UL * RDCU_SNAPH_BODY_VERSION, RDCU_SNAP_BODY_USB);
    RdcuLogwPut32(w.B, 4UL * RDCU_SNAPH_FLAGS,
                  (w.End < end ? RDCU_SNAPF_CUT_BY_MAX : 0UL) | (regsOk ? 0UL : RDCU_SNAPF_NO_REGISTERS));
    RdcuLogwPut32(w.B, 4UL * RDCU_SNAPH_COUNTERS_AT, at[1]);
    RdcuLogwPut32(w.B, 4UL * RDCU_SNAPH_COUNTER_WORDS, RDCU_CTLC_WORDS);
    RdcuLogwPut32(w.B, 4UL * RDCU_SNAPH_CONTRACT, RDCU_CONTRACT_VERSION);
    RdcuLogwPut32(w.B, 4UL * RDCU_SNAPH_CLOCK_MS, clock);
    *Bytes = (RDCU_SIZE)w.End;
    return RDCU_OK;
}

RDCU_STATUS UsbCtlStatus(int R)
{
    if (R <= USB_OK && R >= USB_ERR_BUSY) {
        /* -1 to -9 are the same on both (rdcuhost.h, usbnt.h) */
        return (RDCU_STATUS)R;
    }
    if (R == USB_ERR_NOBW) {
        return RDCU_E_NOBW;
    }
    if (R == USB_ERR_LOST) {
        return RDCU_E_LOST;
    }
    if (R == USB_ERR_FRAME) {
        return RDCU_E_FRAME;
    }
    return RDCU_E_FAILED;
}

