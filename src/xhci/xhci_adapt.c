/*
 * xhci_adapt.c - the xHCI core's adapter to the host contract (design
 * record 0061; xhci_adapt.h). Linked only by a host of the contract.
 * Written new.
 *
 * Step 1 (record 0061, section 7): the controller object and its
 * register (section 3), the host parts with their heads, the table
 * RdcuCoreXhci with CtlCreate and CtlDestroy, every other member answering
 * as refused until its step (question 1194), and these interim names
 * (section 5):
 *
 *   way 1, a contract service: HcdTolNow (the core's own tolerance clock);
 *     HcdTscRead, HcdTscStamp (RdcuSvcClockFine); HcdSvcWaitMs
 *     (RdcuSvcSleep); HcdDevicePdoCreate, HcdDevicePdoGone,
 *     HcdDevicePdoExists, HcdDevicePdoRepresentFunctions,
 *     HcdDevicePdoDormantAll (the presentation upcalls);
 *   way 2, the host parts: HcdDeviceHostBytes, HcdIoPipeInitEp0,
 *     HcdPipeHostBytes, HcdPipeHostInit.
 *
 * Step 2 (record 0061, section 6; its section 7): the members XferSubmit,
 * XferCancelRequest and XferCancel, CtlDeferred less the timers and the
 * event drain (both step 3's, with the start), and of CtlWork the
 * request-form cancels' hardware parts; and the rest of way 2, the
 * transfer model: HcdIoDeferred and HcdCtlKeptEnd (the completion gate),
 * HcdIoXferEnding, HcdIoRecordReleaseLocked, HcdIoReleased,
 * HcdPipeWaiting, hcdWaitingFlush, hcdWaitingRefuse, HcdIoCancelsRunning,
 * HcdIoWaitTick, HcdIoParkCloseAll, HcdIoDeviceGone, HcdDmaUnmap and
 * HcdDmaMapQueue; and of the configuration's failure hooks HcdCfgFailDevice,
 * a device kept by an unproven halt ending its transfers no record
 * carries.
 *
 * Step 3, its first part (record 0061, its section 7, "Step 3 as built"):
 * the members CtlStart, CtlInterrupt, CtlStop, CtlClose and CtlRelease;
 * CtlDeferred with the event drain (question 1199) and the logical timers;
 * CtlWork with the core's pre-pass and the enumeration's service; the
 * stop's own work context (StopWork). Of section 5, way 1: HcdSvcReportFailed
 * and HcdSvcConfigSpace. Way 3, the lifecycle's host steps: HcdCtlPowered,
 * HcdCtlPresent, HcdCtlStarted, HcdCtlWindowsMapped, HcdCtlDrainAdmitted,
 * HcdDrainPending, HcdCommandDrain, HcdTimerLock and HcdTimerUnlock (gap
 * T1), HcdCtlStartValues,
 * XhciResourcesRequired, HcdCtlProveDmaStopped, HcdCtlIsoProof,
 * HcdSvcEventRing, HcdDmaClose,
 * the suspend controller epoch (record 0083). Way 4, a feature
 * off, the ones the lifecycle reaches: mode 4's watchdog (HcdCtlMsg4* and
 * HcdMsg4*), the finer timer (HcdTmr*) and hcdSysUnitsNow. Record 0081
 * internalizes the staging lifecycle and deferred pass.
 *
 * Step 3, its second part (record 0061, "Step 3 as built: its second
 * part"; questions 1280 to 1285): the members CtlSuspend and CtlResume,
 * CtlShutdown, CtlHalt, CtlDelivery, CtlBiosReturn and CtlSnapshot. Of
 * section 5, way 3: HcdDmaStreamAlloc, HcdDmaStreamFree and
 * HcdDmaStreamKeep, and HcdEnumSettleClock. Way 4, a feature off: the
 * Bulk-Only machine (HcdBotFlags, HcdBotLatch, HcdBotReopen,
 * HcdBotRestore, HcdBotXferRetired), the selective suspend host services,
 * the door (HcdDoorService, HcdDoorFlushDevice) and the configuration queue's
 * host services. The resume keep asks the contract for client state
 * (record 0082, R1).
 *
 * Record 0050's pair 6 (record 0061, section 12): the core calls
 * RdcuSvcMemAlloc, RdcuSvcWakeWork, RdcuSvcSerialHold and RdcuSvcSerialUnhold
 * itself, and gives its memory back through its own XhciMemFree, so
 * HcdPoolAlloc, HcdPoolFree, HcdThreadWake, HcdSerialHold, HcdSerialUnhold
 * and HcdSerialUnique are no longer defined here.
 *
 * Step 5 (record 0061, "Step 5 as built"; questions 1343 to 1347): the
 * presentation upcalls write the core's presence word and PdoGroup, and
 * the dormant keep leaves the word since contract 0.21 (question 1414: the
 * stop's drop tells every device still presented absent, the host
 * answering 0 for one it kept); scripts/build-usb.ps1's third link takes
 * this unit, xhci_adapt_dev.c and xhci_adapt_off.c with every other object
 * of src/xhci and finds
 * no name left but the contract's services, so an image of the contract
 * may list RdcuCoreXhci (tests/compile/xhci_image.c lists it).
 *
 * Design record 0065 (the xHCI part, rdcuxhc.h; contract 0.18): the member
 * XferCancelOne, one transfer marked by the core's selective path
 * (question 1359); the isochronous packets' exact USBD statuses copied into
 * the host's words named by RDCU_XHCI_XFER (question 1362); the handles'
 * records (RdcuXhciCore and the others); and every name of way 4, with the
 * remaining names of way 3 that are a feature's (HcdCtlStartValues,
 * the common suspend lifecycle),
 * moved unchanged into src/xhci/xhci_adapt_off.c, which a host of the part
 * does not link (question 1356). The way 4 and those names that the steps
 * above name are defined there.
 *
 * Design record 0067 (the completion pass in the asking context; contract
 * 0.20): for a host that states RDCU_CAP_PASS_AT_ONCE, HcdIoDeferred runs
 * the pass at once in the context that asked it, passes in any number at
 * once, a kept notice alone and made by a deferred run, a pass asked inside
 * a submit or a request cancel left to a deferred run, the release taking
 * over what is owed after RdcuCtlClose (xhciAdaptPassEnter and its
 * neighbours); every host's pass pairs each callback with its node through
 * the callback's own copy (xhciAdaptDone), the controller's single token
 * gone. The start's settings (HcdCtlStartSettings) and four host steps of
 * way 3 that are a feature's moved into xhci_adapt_off.c unchanged.
 * Record 0076 internalizes its poll opening and connection facts.
 * Record 0081 runs staging in the contract's serialized deferred entry.
 *
 * Design record 0060, step 2c: the log's part, LogEntries, LogPart and
 * LogClear, over the core's part in xhci_logx.c, reached from the RDCU_CTL
 * through this object (its Core), the identity the one its create kept
 * (its Id).
 *
 * Design record 0063, step 2x: the isochronous slice, CtlFrame and
 * PipeIsoInfo over the core's frame axis (XhciFrameRead, xhci_frameax.h);
 * the submit's refusals of an isochronous transfer before it is accepted,
 * more packets than the pipe takes or a policy not listed (RDCU_E_PARAM,
 * XhciAdaptXferLimits) and an explicit start outside the window
 * (RDCU_E_FRAME); and HCD_USBD_BAD_START_FRAME answered RDCU_E_FRAME.
 *
 * Locks: the controller lock, taken through the core's
 * XhciControllerLockAcquire, and the timer lock the core's table takes
 * through HcdTimerLock. No memory service, no wait and no callback is
 * called with the controller lock held (rdcuhost.h, the controller lock's
 * list).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "rdcustart.h"
#include "xhci_adapt.h"
#include "usbhsvc.h"
#include "xhci_botctl.h"
#include "xhci_hw.h"
#include "xhci_enumctl.h"
#include "xhci_cfgctl.h"
#include "xhci_staging.h"
#include "xhci_xferio.h"
#include "xhci_ctl.h"
#include "xhci_suspctl.h"
#include "xhci_devev.h"
#include "xhci_poller.h"
#include "xhci_ctltimers.h"
#include "xhci_quirkctl.h"
#include "xhci_log.h"
#include "xhci_stage.h"
#include "xhci_bot.h"
#include "hcd_svc.h"
#include "rdcukept.h"
#include "xhci_hubctl.h"
#include "xhci_sshubctl.h"
#include "xhci_susp.h"
#include "xhci_retryctl.h"
#include "xhci_retry.h"
#include "xhci_tol.h"
#include "xhci_quirk.h"
#include "rdcuxhc.h"
#include "xhci_logx.h"
#include "xhci_frameax.h"

/* ---- The register (record 0061, section 3) --------------------------- */

/*
 * One entry a controller. Claim is 1 from the entry's reservation to the
 * end of its destroy, Live 1 while the entry may be matched; each is
 * changed only by RdcuSvcAtomicXchg and only by the context that owns the
 * entry, but a reservation's exchange, which writes 1 over 1 when it loses.
 * Host and Obj are plain stores, made by the owner before Live's exchange
 * publishes them and cleared after its exchange withdraws them.
 */
typedef struct _XHCI_ADAPT_ENTRY {
    volatile RDCU_U32   Claim;
    volatile RDCU_U32   Live;
    RDCU_HOST *volatile Host;
    PXHCI_ADAPT_CTL volatile Obj;
} XHCI_ADAPT_ENTRY;

static XHCI_ADAPT_ENTRY xhciAdaptReg[XHCI_ADAPT_MAX];

/* An entry reserved, its index; XHCI_ADAPT_MAX when none is free.
 * Context: work. */
static ULONG xhciAdaptClaim(VOID)
{
    ULONG i;

    for (i = 0; i < XHCI_ADAPT_MAX; i++) {
        if (xhciAdaptReg[i].Claim != 0) {
            continue;
        }
        if (RdcuSvcAtomicXchg(&xhciAdaptReg[i].Claim, 1) == 0) {
            return i;
        }
    }
    return XHCI_ADAPT_MAX;
}

/* The owner's entry withdrawn and given back: not matched from the first
 * exchange, free from the last. Context: work. */
static VOID xhciAdaptRelease(ULONG i)
{
    (VOID)RdcuSvcAtomicXchg(&xhciAdaptReg[i].Live, 0);
    xhciAdaptReg[i].Obj = NULL;
    xhciAdaptReg[i].Host = NULL;
    (VOID)RdcuSvcAtomicXchg(&xhciAdaptReg[i].Claim, 0);
}

PXHCI_ADAPT_CTL XhciAdaptFind(const void *host)
{
    ULONG i;

    if (host == NULL) {
        return NULL;
    }
    for (i = 0; i < XHCI_ADAPT_MAX; i++) {
        if (xhciAdaptReg[i].Live == 1 &&
            (const void *)xhciAdaptReg[i].Host == host) {
            return xhciAdaptReg[i].Obj;
        }
    }
    return NULL;
}

/* The controller handle of a host handle, for a head; NULL when none. */
static RDCU_CTL *xhciAdaptCtlOf(const void *host)
{
    return (RDCU_CTL *)(PVOID)XhciAdaptFind(host);
}

/* ---- The table's members (record 0061, section 4) -------------------- */

/*
 * RdcuCtlCreate's core part: the front has checked ctl and id and set
 * *ctl to RDCU_NULL. The object, its entry and the core's state, in that
 * order; the entry published with the host and the object; a second live
 * entry for the same host refused, both creates of such a pair perhaps
 * refused but never both taken; the head set and the handle given last.
 * Every failure gives back what it took. Context: work; no lock held.
 */
static RDCU_STATUS xhciAdaptCtlCreate(RDCU_HOST *host, const RDCU_PCI_ID *id,
                                      RDCU_CTL **ctl)
{
    PXHCI_ADAPT_CTL obj;
    PXHCI_CORE core;
    ULONG entry;
    ULONG i;

    if (host == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    obj = (PXHCI_ADAPT_CTL)RdcuSvcMemAlloc(sizeof(XHCI_ADAPT_CTL));
    if (obj == RDCU_NULL) {
        return RDCU_E_NOMEM;
    }
    entry = xhciAdaptClaim();
    if (entry == XHCI_ADAPT_MAX) {
        RdcuSvcMemFree(obj);
        return RDCU_E_NOMEM;
    }
    core = XhciCoreCreate((PVOID)host);
    if (core == NULL) {
        xhciAdaptRelease(entry);
        RdcuSvcMemFree(obj);
        return RDCU_E_NOMEM;
    }
    obj->Host = host;
    obj->Core = core;
    obj->Id = *id;
    obj->Entry = entry;
    obj->GateRunning = 0;
    obj->GateOwed = 0;
    obj->InDeferredDrain = 0;
    obj->AtOnce = 0;
    obj->Passes = 0;
    obj->TellBusy = 0;
    obj->TellOwed = 0;
    obj->PassOwed = 0;
    obj->Closed = 0;
    obj->Submitting = 0;
    obj->StopWork = 0;
    InitializeListHead(&obj->Ended);
    InitializeListHead(&obj->HwOwed);
    /* The completion list, which the bus driver's host sets up with its
     * own objects (rdc-usb-windows's HcdDmaInitObjects). */
    InitializeListHead(&core->DoneList);
    /* A host of the contract maps nothing for the core: a chunk is bounded
     * by the record's list alone (hcdPlanChunk; record 0058, step 6). */
    core->MapGrant = HCD_SG_ELEMENTS;
    obj->IrqMode = RDCU_IRQ_NONE;
    obj->Common = NULL;
    obj->CommonPa = 0;
    obj->CommonBytes = 0;
    obj->Mapped = 0;
    obj->Started = 0;
    obj->Gone = 0;
    /* Step 3: the core's objects the bus driver's host sets up once, with
     * its controller (rdc-usb-windows's HcdControllerInitObjects,
     * HcdPollInitObjects and HcdStageInitObjects): the command's, the
     * transfers' and the detach's events, the root links' deadline, the
     * poller's state, staging's queues and its admission closed; and the
     * timer table opened and closed at once, so that a first start that
     * fails before its own open runs the release on a table that knows its
     * host and arms nothing (that host's HcdTimersInit). */
    RdcuSvcEventInit(host, &core->CmdDoneEvent, RDCU_EVENT_SYNCHRONIZATION);
    RdcuSvcEventInit(host, &core->XferDoneEvent, RDCU_EVENT_NOTIFICATION);
    RdcuSvcEventInit(host, &core->EnumDetachDone, RDCU_EVENT_NOTIFICATION);
    RdcuSvcEventSet(host, &core->EnumDetachDone);
    XhciDeadlineInit(&core->LinkRecoverTimer);
    XhciPollInit(&core->Poll);
    XhciTickReset(core);
    XhciStageInit(core);
    XhciTimersOpen(&core->Timers, (PVOID)host, &core->Hc, XHCI_ADAPT_TICK_MS);
    XhciTimersClose(&core->Timers);
    obj->Head.Core = &RdcuCoreXhci;
    xhciAdaptReg[entry].Host = host;
    xhciAdaptReg[entry].Obj = obj;
    (VOID)RdcuSvcAtomicXchg(&xhciAdaptReg[entry].Live, 1);
    for (i = 0; i < XHCI_ADAPT_MAX; i++) {
        if (i != entry && xhciAdaptReg[i].Live == 1 &&
            xhciAdaptReg[i].Host == host) {
            xhciAdaptRelease(entry);
            XhciCoreFree(core);
            RdcuSvcMemFree(obj);
            return RDCU_E_PARAM;
        }
    }
    *ctl = (RDCU_CTL *)(PVOID)obj;
    return RDCU_OK;
}

/* RdcuCtlDestroy's core part, after the core's last call: the core's
 * state, the entry, the object. Context: work; no lock held. */
static void xhciAdaptCtlDestroy(RDCU_CTL *ctl)
{
    PXHCI_ADAPT_CTL obj;

    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    XhciCoreFree(obj->Core);
    xhciAdaptRelease(obj->Entry);
    RdcuSvcMemFree(obj);
}

/* ---- Step 2: a transfer, its cancel and its retirement (section 6) ---- */

#define xhciAdaptLock(obj, w) XhciControllerLockAcquire(&(obj)->Core->Hc, (w))
#define xhciAdaptUnlock(obj, w) XhciControllerLockRelease(&(obj)->Core->Hc, (w))

/*
 * The host's word that this controller is removed (design record 0070,
 * section 5, question 1446): Gone, which HcdCtlPresent answers, and the
 * core's RemovedLatch, which every doorbell and the DPC's ERDP publications
 * and re-arm read under this same lock, set together inside one hold of it.
 * A doorbell begun before the mark is then written before it, and none is
 * written after it. Never cleared here: the next start clears both.
 * Context: work; the controller lock held.
 */
static VOID xhciAdaptGoneLocked(PXHCI_ADAPT_CTL obj)
{
    if (!obj->Core->Hc.RemovedLatch) {
        XhciLogNoteLocked(&obj->Core->Hc, "ctrl.removed.latch", 1);
    }
    obj->Gone = 1;
    obj->Core->Hc.RemovedLatch = 1;
}

/* A pipe handle's controller object. Context: any. */
static PXHCI_ADAPT_CTL xhciAdaptPipeObj(PHCD_PIPE_HOST ph)
{
    return (PXHCI_ADAPT_CTL)(PVOID)ph->Head.Ctl;
}

/* The contract's status of a USBD status the core ended a transfer with,
 * for the transfers the adapter ends itself (the core's pass maps its own
 * the same way, xhci_xferio.c). Context: any. */
static RDCU_STATUS xhciAdaptStatusOf(LONG usbd)
{
    switch (usbd) {
    case XHCI_USBD_STATUS_SUCCESS:
        return RDCU_OK;
    case HCD_USBD_CANCELED:
        return RDCU_E_CANCELLED;
    case HCD_USBD_DEVICE_GONE:
        return RDCU_E_GONE;
    case HCD_USBD_BAD_START_FRAME:
        return RDCU_E_FRAME;
    default:
        return RDCU_E_IO;
    }
}

/* The record of the pipe that carries `node`'s transfer; NULL when none
 * does (its callback has started, or the node waits or is gated).
 * Controller lock held. */
/* A transfer's node: the pipe's own where it is free, else one of the
 * heap; NULL for no memory. The pipe's own is claimed with no lock taken.
 * Context: deferred or work. */
static PXHCI_ADAPT_NODE xhciAdaptNodeTake(PHCD_PIPE_HOST ph)
{
    ULONG i;

    if (RdcuSvcAtomicXchg(&ph->SpareBusy, 1) != 0) {
        return (PXHCI_ADAPT_NODE)RdcuSvcMemAlloc(sizeof(XHCI_ADAPT_NODE));
    }
    for (i = 0; i < sizeof(ph->Spare); i++) {
        ((PUCHAR)&ph->Spare)[i] = 0;
    }
    return &ph->Spare;
}

/* A node given back, in the hold that takes it off its pipe: after that hold
 * a close may free the pipe, its own node with it. 1 where the node is of the
 * heap, which the caller frees once the lock is let go; the pipe's own is free
 * for the next submit, and not touched again. Controller lock held. */
static ULONG xhciAdaptNodeGiveLocked(PXHCI_ADAPT_NODE node)
{
    if (node == &node->Ph->Spare) {
        (VOID)RdcuSvcAtomicXchg(&node->Ph->SpareBusy, 0);
        return 0;
    }
    return 1;
}

static PHCD_XFER xhciAdaptRecordOf(PXHCI_ADAPT_NODE node)
{
    PHCD_PIPE pipe;
    ULONG i;

    pipe = node->Ph->Pipe;
    for (i = 0; i < pipe->XferCount; i++) {
        if (pipe->Xfers[i].State != HCD_XFER_FREE &&
            pipe->Xfers[i].Client == node->Xfer) {
            return &pipe->Xfers[i];
        }
    }
    return NULL;
}

/* Context: deferred/work; transfer owned by this node; no lock needed. */
static RDCU_XHCI_BOT_BYTES *xhciAdaptBotBytes(PXHCI_ADAPT_NODE node)
{
    if ((node->Xfer->Flags & RDCU_XFER_XHCI_BOT) != 0) {
        return &((RDCU_XHCI_XFER *)(PVOID)node->Xfer)->Bot;
    }
    return &node->Bot;
}

/* Context: deferred/work; no lock held; snapshot copied before unmap.
   A host snapshot is immutable from acceptance through completion. */
static VOID xhciAdaptBotSubmit(PXHCI_ADAPT_CTL obj, PXHCI_ADAPT_NODE node)
{
    RDCU_XFER *t;
    RDCU_XHCI_BOT_BYTES *bot;
    PVOID va;
    ULONG i;
    t = node->Xfer;
    bot = xhciAdaptBotBytes(node);
    if ((t->Flags & RDCU_XFER_XHCI_BOT) != 0) { return; }
    bot->SubmitBytes = 0;
    bot->HostEnd = 0;
    if (t->Direction == RDCU_DIR_OUT && t->Length == XHCI_BOT_CBW_BYTES &&
        RdcuSvcXbufMap(obj->Host, t, 0, XHCI_BOT_CBW_BYTES, &va) == RDCU_OK) {
        for (i = 0; i < XHCI_BOT_CBW_BYTES; i++) {
            bot->Submit[i] = ((PUCHAR)va)[i];
        }
        RdcuSvcXbufUnmap(obj->Host, t, va);
        bot->SubmitBytes = XHCI_BOT_CBW_BYTES;
    }
}

/* Context: deferred/work; no lock held; called before callback/unmap.
   Full Actual is retained even when only a bounded prefix is readable. */
static VOID xhciAdaptBotEnd(PXHCI_ADAPT_CTL obj, PXHCI_ADAPT_NODE node)
{
    RDCU_XFER *t;
    RDCU_XHCI_BOT_BYTES *bot;
    UCHAR head[32];
    PVOID va;
    ULONG i, n, how;
    t = node->Xfer;
    bot = xhciAdaptBotBytes(node);
    n = t->Actual < 32 ? (ULONG)t->Actual : 32;
    if (t->Direction != RDCU_DIR_IN || t->Status != RDCU_OK || n == 0 ||
        RdcuSvcXbufMap(obj->Host, t, 0, n, &va) != RDCU_OK) {
        n = 0;
    } else {
        for (i = 0; i < n; i++) { head[i] = ((PUCHAR)va)[i]; }
        RdcuSvcXbufUnmap(obj->Host, t, va);
    }
    how = t->Status == RDCU_OK ? XHCI_BOT_XFER_OK :
          (ULONG)t->Core[1] == XHCI_USBD_STATUS_STALL_PID ? XHCI_BOT_XFER_STALL :
          t->Status == RDCU_E_CANCELLED ? XHCI_BOT_XFER_CANCEL : XHCI_BOT_XFER_ERROR;
    XhciBotEnd(obj->Core, node->Ph->Pipe->Device, node->Ph->Pipe, bot,
        how, (ULONG)t->Length, (ULONG)t->Actual,
        node->Ph->Pipe == &node->Ph->Pipe->Device->Ep0Pipe ? t->Setup : NULL,
        head, n);
}

/* A node ended by the adapter, its callback owed to the next pass inside
 * the completion gate (never inline, never under the lock). Controller
 * lock held; the node off every list but the outstanding one. */
static VOID xhciAdaptEndLocked(PXHCI_ADAPT_CTL obj, PXHCI_ADAPT_NODE node,
                               LONG usbd)
{
    node->State = XHCI_ADAPT_N_ENDED;
    node->Usbd = usbd;
    node->Status = xhciAdaptStatusOf(usbd);
    InsertTailList(&obj->Ended, &node->Queue);
}

/* A node leaves its pipe's outstanding list: the accounting the cancel's
 * wait reads, and the pipe's event set. The caller frees the node once it
 * has let the lock go. Controller lock held. */
static VOID xhciAdaptLeaveLocked(PXHCI_ADAPT_CTL obj, PXHCI_ADAPT_NODE node)
{
    RemoveEntryList(&node->Link);
    RdcuSvcEventSet(obj->Host, &node->Ph->Left);
}

/*
 * A claimed record given its transfer's fill and started: the core's fill
 * (hcdIoFillReset, hcdIoFill), then the host's part of it that the bus
 * driver's fill makes (rdc-usb-windows's hcdFill): the page offset of the
 * first byte, from PageOffset for Pages or from DevAddr, and the first
 * chunk's plan; then XhciXferStart. A fill that refuses ends the record
 * through the done list with its status, so an eligible completion pass
 * calls it back. A refusal inside submit can ask for one extra DPC per
 * client resubmit. Keep that request so callbacks stay out of the submit
 * call chain and the queue still drains if an active pass has already
 * checked it. An isochronous record's transfer names its record's list of
 * USBD statuses (Core[HCD_XFER_ISO_USBD]), as the bus driver's does.
 * Context: deferred or work; no lock held; the record is the caller's.
 */
static VOID xhciAdaptGo(PXHCI_ADAPT_CTL obj, PHCD_XFER x)
{
    PXHCI_CORE core;
    RDCU_XFER *t;
    XHCI_LOCK_WORD w;
    LONG usbd;

    core = obj->Core;
    t = x->Client;
    hcdIoFillReset(x);
    t->Core[HCD_XFER_ISO_USBD] =
        (x->Pipe->TransferType == XHCI_PIPE_XFER_ISOCH && x->Host != NULL)
            ? (RDCU_UPTR)(PVOID)x->Host->IsoUsbd
            : 0;
    usbd = hcdIoFill(core, x);
    if (usbd == XHCI_USBD_STATUS_SUCCESS && x->Length != 0 &&
        !HCD_ISO_WIDE(x) && !HCD_ISO_DEEP(x->Pipe) &&
        !HCD_ISO_NARROW_DIRECT(core, x)) {
        x->StagePage = (t->Pages != RDCU_NULL)
                           ? (ULONG)t->PageOffset
                           : (ULONG)t->DevAddr & (RDCU_PAGE_SIZE - 1UL);
        if (!hcdPlanChunk(core, x)) {
            usbd = HCD_USBD_INVALID_PARAMETER;
        }
    }
    if (usbd != XHCI_USBD_STATUS_SUCCESS) {
        xhciAdaptLock(obj, &w);
        x->Engine = 0;
        x->Status = usbd;
        x->State = HCD_XFER_DONE;
        InsertTailList(&core->DoneList, &x->Link);
        xhciAdaptUnlock(obj, w);
        HcdIoDeferred((struct _HCD_CONTROLLER *)(PVOID)obj->Host);
        return;
    }
    XhciXferStart(core, x);
}

/* The records `list` holds (linked by their Link, claimed for their
 * transfers under the lock), each started. Context: deferred or work; no
 * lock held. */
static VOID xhciAdaptGoAll(PXHCI_ADAPT_CTL obj, PLIST_ENTRY list)
{
    PLIST_ENTRY entry;

    while (!IsListEmpty(list)) {
        entry = RemoveHeadList(list);
        xhciAdaptGo(obj, CONTAINING_RECORD(entry, HCD_XFER, Link));
    }
}

/*
 * A transfer given a record if it may take one now: the pipe's waiting
 * list empty (so none goes before one that waits) and a record free. The
 * record claimed is put on `go` to be started once the lock is let go;
 * else the node waits. Controller lock held.
 */
static VOID xhciAdaptPlaceLocked(PHCD_PIPE_HOST ph, PXHCI_ADAPT_NODE node,
                                 PLIST_ENTRY go)
{
    PHCD_XFER x;

    x = NULL;
    if (IsListEmpty(&ph->Waiting) &&
        (!HCD_ISO_DEEP(ph->Pipe) ||
         node->Xfer->PacketCount <= HCD_ISO_ARENA_OF(ph->Pipe)->Free)) {
        x = XhciXferClaimLocked(ph->Pipe);
    }
    if (x == NULL) {
        node->State = XHCI_ADAPT_N_WAITING;
        InsertTailList(&ph->Waiting, &node->Queue);
        return;
    }
    x->Client = node->Xfer;
    if (HCD_ISO_DEEP(x->Pipe)) {
        HcdIsoSlotsTakeLocked(x, node->Xfer->PacketCount);
    }
    node->State = XHCI_ADAPT_N_RECORD;
    InsertTailList(go, &x->Link);
}

/*
 * A port reset's gate on the pipe's device (design record 0071, section
 * 3.5; xhci_adapt.h, HCD_DEVICE_HOST.Gate): whether a submit passes it
 * (open) and whether a cancel does (open, or the reset's Begin, where the
 * host's own cancels pass; rdcuhost.h, RdcuSvcDevResetBegin). Read in the
 * hold that admits or marks, the controller lock, under which the device
 * layer writes the word (xhci_adapt_dev.c). Controller lock held. */
static ULONG xhciAdaptSubmitPasses(PHCD_PIPE p)
{
    return p->Device->Host->Gate == XHCI_ADAPT_GATE_OPEN;
}

static ULONG xhciAdaptCancelPasses(PHCD_PIPE p)
{
    ULONG gate;

    gate = p->Device->Host->Gate;
    return gate == XHCI_ADAPT_GATE_OPEN || gate == XHCI_ADAPT_GATE_BEGIN;
}

/*
 * RdcuXferSubmit's core part (record 0061, section 6, the submit). The
 * contract's refusals first, then the node allocated with no lock held;
 * then under the controller lock admission checked, the transfer numbered
 * and listed, and given a record in the claim's hold, or queued behind the
 * pipe's waiting transfers, or kept at the pipe's gate while a cancel's
 * hardware part runs. A claimed record is filled and started once the
 * lock is let go. RDCU_OK: accepted, one callback or one kept notice to
 * come. Context: deferred or work; no lock held. Never waits.
 */
static RDCU_STATUS xhciAdaptXferSubmitIn(RDCU_PIPE *pipe, RDCU_XFER *xfer)
{
    ULONG heap;
    PHCD_PIPE_HOST ph;
    PXHCI_ADAPT_CTL obj;
    PXHCI_ADAPT_NODE node;
    PHCD_PIPE p;
    LIST_ENTRY go;
    XHCI_LOCK_WORD w;
    RDCU_STATUS refused;

    ph = (PHCD_PIPE_HOST)(PVOID)pipe;
    obj = xhciAdaptPipeObj(ph);
    p = ph->Pipe;
    if (xfer->Complete == (RDCU_XFER_DONE)0 ||
        (xfer->Length != 0 && xfer->Pages == RDCU_NULL &&
         xfer->DevAddr == 0 &&
         (p->TransferType != XHCI_PIPE_XFER_ISOCH ||
          p->Ep.MaxEsitPayload <= RDCU_PAGE_SIZE))) {
        return RDCU_E_PARAM;
    }
    /* The limits RdcuDevInfo states (step 4), and an isochronous
     * transfer's packet count and policy (design record 0063, step 2x). */
    if (XhciAdaptXferLimits(p, xfer) != RDCU_OK) {
        return RDCU_E_PARAM;
    }
    /* An explicit start outside the window RdcuPipeIsoInfo states, Behind
     * to Ahead frames about now, refused before anything is kept (record
     * 0063, section 4.4); the core's admission checks it again at the fill
     * (hcdIsoAdmit), a start gone stale meanwhile ending in its callback
     * RDCU_E_FRAME. */
    if (p->TransferType == XHCI_PIPE_XFER_ISOCH &&
        xfer->StartPolicy == RDCU_ISO_AT_FRAME &&
        XhciPipeIsoStartOk(xfer->StartFrame,
                           XhciFrameRead(&obj->Core->Hc, NULL),
                           XHCI_FRAME_ID_WINDOW_END) != XHCI_PIPE_OK) {
        return RDCU_E_FRAME;
    }
    node = xhciAdaptNodeTake(ph);
    if (node == NULL) {
        return RDCU_E_NOMEM;
    }
    node->Xfer = xfer;
    node->Ph = ph;
    node->Marked = 0;
    xhciAdaptBotSubmit(obj, node);
    InitializeListHead(&go);
    refused = RDCU_OK;
    xhciAdaptLock(obj, &w);
    if (!obj->Core->CtlAdmitted || obj->Core->ShutLatched) {
        refused = RDCU_E_REFUSED;
    } else if (p->Closed || p->Device->Gone || p->Device->Host->Absent) {
        /* Absent: the absence a reset or a cycle told inside its call
         * (record 0071, section 3.5), before the core's teardown. */
        refused = RDCU_E_GONE;
    } else if (p->Device->BotFenced || p->Device->ResumePortFence) {
        p->Device->BotLatch = 0;
        refused = RDCU_E_REFUSED;
    } else if (ph->Fenced != 0 || p->Streams != NULL) {
        /* Record 0123: the endpoint's doorbell is a stream's now. */
        refused = RDCU_E_REFUSED;
    } else if (!xhciAdaptSubmitPasses(p)) {
        /* A port reset's gate: the device's transfers refused until its
         * End (record 0071, section 3.5). */
        refused = RDCU_E_REFUSED;
    } else {
        XhciBotAdmit(p->Device, p, xfer, xhciAdaptBotBytes(node));
        node->Seq = ph->NextSeq++;
        InsertTailList(&ph->Outstanding, &node->Link);
        xfer->Core[XHCI_ADAPT_NODE_WORD] = (RDCU_UPTR)(PVOID)node;
        if (ph->Gate != 0) {
            node->State = XHCI_ADAPT_N_GATED;
            InsertTailList(&ph->Gated, &node->Queue);
        } else {
            xhciAdaptPlaceLocked(ph, node, &go);
        }
    }
    heap = 0;
    if (refused != RDCU_OK) {
        heap = xhciAdaptNodeGiveLocked(node);
    }
    xhciAdaptUnlock(obj, w);
    if (refused != RDCU_OK) {
        if (heap) {
            RdcuSvcMemFree(node);
        }
        return refused;
    }
    xhciAdaptGoAll(obj, &go);
    return RDCU_OK;
}

/*
 * The submit and the two request cancels counted in Submitting for the
 * whole of their call (design record 0067, the promise): a completion pass
 * asked inside one of them, through the fill's refusal or the start's own
 * ends (xhciAdaptGo, XhciXferStart), asks a deferred run instead of running
 * at once, so no callback runs inside their call chain. Context: theirs.
 */
static VOID xhciAdaptSubmitting(PXHCI_ADAPT_CTL obj, RDCU_I32 delta)
{
    (VOID)RdcuSvcAtomicAdd(&obj->Submitting, delta);
}

static RDCU_STATUS xhciAdaptXferSubmit(RDCU_PIPE *pipe, RDCU_XFER *xfer)
{
    PXHCI_ADAPT_CTL obj;
    RDCU_STATUS status;

    obj = xhciAdaptPipeObj((PHCD_PIPE_HOST)(PVOID)pipe);
    xhciAdaptSubmitting(obj, 1);
    status = xhciAdaptXferSubmitIn(pipe, xfer);
    xhciAdaptSubmitting(obj, -1);
    return status;
}

/*
 * A cancel's set (record 0061, section 6): its cutoff is the pipe's next
 * number, so its set is every node now on the outstanding list, whatever
 * it is doing; those still able to be ended are marked, a record's through
 * the core's mark, a waiting or gated transfer by ending it here, its
 * callback owed to the next pass. A held record's transfer is left: it is
 * told kept. The pipe's gate is closed for this cancel until its hardware
 * part ends. Returns the cutoff; *marked counts the marks. Controller lock
 * held.
 */
static ULONG xhciAdaptMarkLocked(PXHCI_ADAPT_CTL obj, PHCD_PIPE_HOST ph,
                                 PULONG marked)
{
    PLIST_ENTRY entry;
    PXHCI_ADAPT_NODE node;
    PHCD_XFER x;
    ULONG n;

    n = 0;
    for (entry = ph->Outstanding.Flink; entry != &ph->Outstanding;
         entry = entry->Flink) {
        node = CONTAINING_RECORD(entry, XHCI_ADAPT_NODE, Link);
        if (node->State == XHCI_ADAPT_N_RECORD) {
            x = xhciAdaptRecordOf(node);
            if (x != NULL && !XhciCtlKeptLocked(x)) {
                XhciXferMarkLocked(obj->Core, x);
                n++;
            }
        } else if (node->State == XHCI_ADAPT_N_WAITING ||
                   node->State == XHCI_ADAPT_N_GATED) {
            RemoveEntryList(&node->Queue);
            node->Marked = 1;
            xhciAdaptEndLocked(obj, node, HCD_USBD_CANCELED);
            n++;
        }
    }
    ph->Gate++;
    *marked = n;
    return ph->NextSeq;
}

/*
 * The hardware part of `count` cancels of one pipe (record 0061, section
 * 6), in work context: the configuration's abort, hcdCfgAbort, whose answer
 * ends the part either way and is returned; a pass run for the adapter's
 * own ends; then the gate's count let go, and when it reaches zero the
 * gated transfers not cancelled placed in their order, each given a record
 * or queued, the claimed ones started once the lock is let go. A failed
 * abort leaves the pipe paused for the recovery it requested. Gated
 * transfers placed here wait behind that pause. The caller counts itself
 * in the pipe's Users across the call.
 * Context: work; no lock held. May wait (the abort's own waits).
 */
static LONG xhciAdaptHardware(PXHCI_ADAPT_CTL obj, PHCD_PIPE_HOST ph,
                              ULONG count)
{
    PXHCI_ADAPT_NODE node;
    PLIST_ENTRY entry;
    LIST_ENTRY go;
    XHCI_LOCK_WORD w;
    PHCD_PIPE p;
    LONG usbd;

    p = ph->Pipe;
    usbd = hcdCfgAbort(obj->Core, p->Device, p, HCD_USBD_CANCELED);
    HcdIoDeferred((struct _HCD_CONTROLLER *)(PVOID)obj->Host);
    InitializeListHead(&go);
    xhciAdaptLock(obj, &w);
    ph->Gate = (ph->Gate > count) ? ph->Gate - count : 0;
    if (ph->Gate == 0) {
        while (!IsListEmpty(&ph->Gated)) {
            entry = RemoveHeadList(&ph->Gated);
            node = CONTAINING_RECORD(entry, XHCI_ADAPT_NODE, Queue);
            xhciAdaptPlaceLocked(ph, node, &go);
        }
    }
    xhciAdaptUnlock(obj, w);
    xhciAdaptGoAll(obj, &go);
    return usbd;
}

/* A closed controller or empty completion queues need no request.
 * At-once notice or pass debt sets PassOwed. A held serialized gate
 * gets GateOwed. While a serialized deferred entry has InDeferredDrain
 * set through event drain and staging, its upcoming gate pass covers
 * the request without a kick.
 * Otherwise kick the host. Context: deferred, work or request;
 * controller lock held. */
static VOID xhciAdaptAskPassLocked(PXHCI_ADAPT_CTL obj)
{
    if (obj->Closed || (IsListEmpty(&obj->Core->DoneList) &&
                        IsListEmpty(&obj->Ended))) {
        return;
    }
    if (obj->AtOnce && (obj->TellBusy || obj->TellOwed || obj->PassOwed)) {
        obj->PassOwed = 1;
    } else if (!obj->AtOnce && obj->GateRunning) {
        obj->GateOwed = 1;
    } else if (obj->AtOnce || !obj->InDeferredDrain) {
        /* The serialized deferred drain already leads to the gate. */
        RdcuSvcKick(obj->Host);
    }
}

/* Ask from outside the controller lock. Context: deferred, work or
 * request; no lock held. */
static VOID xhciAdaptAskPass(PXHCI_ADAPT_CTL obj)
{
    XHCI_LOCK_WORD w;

    xhciAdaptLock(obj, &w);
    xhciAdaptAskPassLocked(obj);
    xhciAdaptUnlock(obj, w);
}

/* RdcuXferCancelRequest's core part: the set marked, the hardware part
 * owed to the work entry, the work entry woken, and a deferred run asked
 * for the transfers ended here. Returns the count marked. Context:
 * deferred or work; no lock held. Never waits. */
static RDCU_U32 xhciAdaptXferCancelRequest(RDCU_PIPE *pipe)
{
    PHCD_PIPE_HOST ph;
    PXHCI_ADAPT_CTL obj;
    XHCI_LOCK_WORD w;
    ULONG marked;
    ULONG ended;

    ph = (PHCD_PIPE_HOST)(PVOID)pipe;
    obj = xhciAdaptPipeObj(ph);
    xhciAdaptSubmitting(obj, 1);
    xhciAdaptLock(obj, &w);
    if (!xhciAdaptCancelPasses(ph->Pipe)) {
        /* A reset's gate: nothing marked, no work woken. */
        xhciAdaptUnlock(obj, w);
        xhciAdaptSubmitting(obj, -1);
        return 0;
    }
    (VOID)xhciAdaptMarkLocked(obj, ph, &marked);
    if (ph->Pipe->Closed || ph->Pipe->Device->Gone) {
        /* No part owed: whoever closed the pipe drains it, and may be the
         * work entry itself, waiting inside that drain for a part only the
         * work entry would clear (a callback's cancel during a close). */
        ph->Gate--;
    } else {
        ph->HwCount++;
        if (!ph->OwedLinked) {
            ph->OwedLinked = 1;
            InsertTailList(&obj->HwOwed, &ph->Owed);
        }
    }
    ended = !IsListEmpty(&obj->Ended);
    xhciAdaptUnlock(obj, w);
    RdcuSvcWakeWork(obj->Host);
    if (ended) {
        xhciAdaptAskPass(obj);
    }
    xhciAdaptSubmitting(obj, -1);
    return (RDCU_U32)marked;
}

/*
 * RdcuXferCancelOne's core part (design record 0065, question 1359; rdc-
 * usb-windows's record 0060, section 6.3): the transfer's node found on
 * its pipe's outstanding list in the hold that marks, the one of it whose
 * end has not begun (a node whose callback runs is still listed, and its
 * owner may have given the same storage again). A record's transfer is
 * marked by the core's mark (XhciXferMarkLocked: the record's
 * CancelRequested and the pipe's CancelPending) with the controller's
 * CancelWork set in the same hold, which the configuration's cancel
 * service reads before it looks at any pipe; the work entry, woken once
 * the lock is let go, takes the record off by the core's selective path
 * (HcdCfgCancelService, hcdCfgCancelPipe), which leaves the pipe's other
 * records running. A waiting or gated transfer is ended alone, its
 * callback owed to the next pass. No gate is closed and no abort made.
 * RDCU_FALSE, nothing done: no such node, its record held (told kept) or
 * its end begun. Context: deferred, work or request; no lock held. Never
 * waits.
 */
static RDCU_BOOL xhciAdaptXferCancelOne(RDCU_PIPE *pipe, RDCU_XFER *xfer)
{
    PHCD_PIPE_HOST ph;
    PXHCI_ADAPT_CTL obj;
    PXHCI_ADAPT_NODE node;
    PLIST_ENTRY entry;
    PHCD_XFER x;
    XHCI_LOCK_WORD w;
    ULONG marked;
    ULONG ended;

    ph = (PHCD_PIPE_HOST)(PVOID)pipe;
    obj = xhciAdaptPipeObj(ph);
    marked = 0;
    ended = 0;
    xhciAdaptSubmitting(obj, 1);
    xhciAdaptLock(obj, &w);
    if (!xhciAdaptCancelPasses(ph->Pipe)) {
        /* A reset's gate: nothing done. */
        xhciAdaptUnlock(obj, w);
        xhciAdaptSubmitting(obj, -1);
        return RDCU_FALSE;
    }
    for (entry = ph->Outstanding.Flink; entry != &ph->Outstanding;
         entry = entry->Flink) {
        node = CONTAINING_RECORD(entry, XHCI_ADAPT_NODE, Link);
        if (node->Xfer != xfer) {
            continue;
        }
        if (node->State == XHCI_ADAPT_N_RECORD) {
            x = xhciAdaptRecordOf(node);
            if (x != NULL && !XhciCtlKeptLocked(x)) {
                XhciXferMarkLocked(obj->Core, x);
                obj->Core->CancelWork = 1;
                marked = 1;
            }
            break;
        }
        if (node->State == XHCI_ADAPT_N_WAITING ||
            node->State == XHCI_ADAPT_N_GATED) {
            RemoveEntryList(&node->Queue);
            node->Marked = 1;
            xhciAdaptEndLocked(obj, node, HCD_USBD_CANCELED);
            marked = 1;
            ended = 1;
            break;
        }
    }
    xhciAdaptUnlock(obj, w);
    if (marked && !ended) {
        RdcuSvcWakeWork(obj->Host);
    }
    if (ended) {
        xhciAdaptAskPass(obj);
    }
    xhciAdaptSubmitting(obj, -1);
    return marked ? RDCU_TRUE : RDCU_FALSE;
}

/*
 * The work form's wait: until no node numbered before `cutoff` is left on
 * the pipe's outstanding list. A node whose record the core holds leaves
 * when this looks, under the lock the hold is made under; any other leaves
 * when its callback has returned, setting the pipe's event. The wait is
 * timed so that a hold made meanwhile, which sets no event, is seen.
 * RDCU_E_CANCELLED when the cancel word ends a wait and RDCU_E_TIMEOUT
 * while outstanding transfers still belong to the core. Context: work;
 * no lock held. May wait.
 */
#define XHCI_ADAPT_WAIT_MS      10UL
#define XHCI_ADAPT_DRAIN_MS     5000UL

static RDCU_STATUS xhciAdaptWaitSet(PXHCI_ADAPT_CTL obj, PHCD_PIPE_HOST ph,
                                    ULONG cutoff)
{
    PLIST_ENTRY entry;
    PLIST_ENTRY next;
    PXHCI_ADAPT_NODE node;
    PHCD_XFER x;
    LIST_ENTRY held;
    XHCI_LOCK_WORD w;
    XHCI_DEADLINE budget;
    ULONG left;
    ULONG spent;

    XhciWaitArm(&budget, XHCI_ADAPT_DRAIN_MS, XHCI_ADAPT_WAIT_MS);
    for (;;) {
        InitializeListHead(&held);
        left = 0;
        xhciAdaptLock(obj, &w);
        for (entry = ph->Outstanding.Flink; entry != &ph->Outstanding;
             entry = next) {
            next = entry->Flink;
            node = CONTAINING_RECORD(entry, XHCI_ADAPT_NODE, Link);
            if ((LONG)(node->Seq - cutoff) >= 0) {
                break;
            }
            if (node->State == XHCI_ADAPT_N_RECORD) {
                x = xhciAdaptRecordOf(node);
                if (x != NULL && XhciCtlKeptLocked(x)) {
                    xhciAdaptLeaveLocked(obj, node);
                    ph->KeptSeen++;     /* record 0071: the close's KEPT */
                    if (xhciAdaptNodeGiveLocked(node)) {
                        InsertTailList(&held, &node->Link);
                    }
                    continue;
                }
            }
            left++;
        }
        xhciAdaptUnlock(obj, w);
        while (!IsListEmpty(&held)) {
            entry = RemoveHeadList(&held);
            RdcuSvcMemFree(CONTAINING_RECORD(entry, XHCI_ADAPT_NODE, Link));
        }
        if (left == 0) {
            return RDCU_OK;
        }
        spent = XhciWaitPollsSpent(&budget, "pipe.drain.poll.cap");
        if (RdcuSvcEventWait(obj->Host, &ph->Left,
                            spent ? 0UL : XHCI_ADAPT_WAIT_MS) ==
            RDCU_WAIT_CANCELLED) {
            return RDCU_E_CANCELLED;
        }
        if (spent) {
            return RDCU_E_TIMEOUT;
        }
    }
}

/* RdcuXferCancel's core part: the set marked, the hardware part done here,
 * and the wait, counted in the pipe's Users throughout so the pipe is not
 * freed under them. With `failFast`, a hardware part that failed answers
 * RDCU_E_IO without the wait. The recovery that can drain the marked
 * transfers needs this same work sequence (record 0095). RDCU_E_IO, like
 * RDCU_E_CANCELLED, promises no drain. Context: work; no lock held. May wait. */
static RDCU_STATUS xhciAdaptXferCancelIn(RDCU_PIPE *pipe, int failFast)
{
    PHCD_PIPE_HOST ph;
    PXHCI_ADAPT_CTL obj;
    XHCI_LOCK_WORD w;
    RDCU_STATUS status;
    ULONG marked;
    ULONG cutoff;
    LONG usbd;

    ph = (PHCD_PIPE_HOST)(PVOID)pipe;
    obj = xhciAdaptPipeObj(ph);
    xhciAdaptLock(obj, &w);
    if (!xhciAdaptCancelPasses(ph->Pipe)) {
        xhciAdaptUnlock(obj, w);
        return RDCU_E_BUSY;     /* a reset's gate: nothing done */
    }
    cutoff = xhciAdaptMarkLocked(obj, ph, &marked);
    ph->Users++;
    xhciAdaptUnlock(obj, w);
    usbd = xhciAdaptHardware(obj, ph, 1);
    if (failFast && usbd != XHCI_USBD_STATUS_SUCCESS) {
        status = RDCU_E_IO;
    } else {
        status = xhciAdaptWaitSet(obj, ph, cutoff);
    }
    xhciAdaptLock(obj, &w);
    ph->Users--;
    xhciAdaptUnlock(obj, w);
    return status;
}

/* RdcuXferCancel: the work form, a failed hardware part answered at once
 * (xhciAdaptXferCancelIn). Context: work; no lock held. May wait. */
static RDCU_STATUS xhciAdaptXferCancel(RDCU_PIPE *pipe)
{
    return xhciAdaptXferCancelIn(pipe, 1);
}

/* RdcuPipeClose's drain (design record 0071, section 3.2; xhci_adapt.h):
 * the cancel's work form, RDCU_E_KEPT when its wait found a transfer of
 * the pipe kept. Context: work; no lock held. May wait. */
RDCU_STATUS XhciAdaptPipeDrain(RDCU_PIPE *pipe)
{
    PHCD_PIPE_HOST ph;
    PXHCI_ADAPT_CTL obj;
    XHCI_LOCK_WORD w;
    RDCU_STATUS status;
    ULONG before;
    ULONG after;

    ph = (PHCD_PIPE_HOST)(PVOID)pipe;
    obj = xhciAdaptPipeObj(ph);
    xhciAdaptLock(obj, &w);
    before = ph->KeptSeen;
    xhciAdaptUnlock(obj, w);
    status = xhciAdaptXferCancelIn(pipe, 0);
    xhciAdaptLock(obj, &w);
    after = ph->KeptSeen;
    xhciAdaptUnlock(obj, w);
    if (status == RDCU_OK && after != before) {
        status = RDCU_E_KEPT;
    }
    return status;
}

/*
 * The host's words for an isochronous transfer's USBD statuses (rdcuxhc.h,
 * RDCU_XHCI_XFER; record 0065, question 1362): Usbd of the transfer's
 * wrapper when its flag is set, it has packets and its pipe is
 * isochronous; else RDCU_NULL. Read before the callback, while the
 * transfer is still the core's. Context: any; no lock needed.
 */
static RDCU_U32 *xhciAdaptUsbdOf(PHCD_PIPE pipe, RDCU_XFER *t)
{
    if ((t->Flags & RDCU_XFER_XHCI_USBD) == 0 || t->Packets == RDCU_NULL ||
        pipe->TransferType != XHCI_PIPE_XFER_ISOCH) {
        return RDCU_NULL;
    }
    return ((RDCU_XHCI_XFER *)(PVOID)t)->Usbd;
}

/*
 * The adapter's own ends, inside the completion gate (with
 * RDCU_CAP_PASS_AT_ONCE, inside a counted completion pass): each node the
 * adapter ended (a cancel's waiting or gated transfer, a drain's waiting
 * one), its transfer written and its callback called on the owner's
 * transfer, which is read no more once the callback starts; an
 * isochronous transfer's packets written first, and the host's words of
 * their USBD statuses where it named them (record 0065, question 1362).
 * Then the node leaves its list and is freed once the lock is let go.
 * Context: deferred or work; no lock held; inside the gate.
 */
static VOID xhciAdaptEndOwn(PXHCI_ADAPT_CTL obj)
{
    ULONG heap;
    PXHCI_ADAPT_NODE node;
    PLIST_ENTRY entry;
    RDCU_XFER *t;
    RDCU_U32 *usbd;
    XHCI_LOCK_WORD w;
    ULONG i;

    for (;;) {
        xhciAdaptLock(obj, &w);
        if (IsListEmpty(&obj->Ended)) {
            xhciAdaptUnlock(obj, w);
            return;
        }
        entry = RemoveHeadList(&obj->Ended);
        node = CONTAINING_RECORD(entry, XHCI_ADAPT_NODE, Queue);
        node->State = XHCI_ADAPT_N_ENDING;
        xhciAdaptUnlock(obj, w);
        t = node->Xfer;
        if (t->Packets != RDCU_NULL) {
            usbd = xhciAdaptUsbdOf(node->Ph->Pipe, t);
            for (i = 0; i < (ULONG)t->PacketCount; i++) {
                t->Packets[i].Actual = 0;
                t->Packets[i].Status = node->Status;
                if (usbd != RDCU_NULL) {
                    usbd[i] = (RDCU_U32)node->Usbd;
                }
            }
        }
        t->Status = node->Status;
        t->Actual = 0;
        t->Core[1] = (RDCU_UPTR)(ULONG)node->Usbd;
        xhciAdaptBotEnd(obj, node);
        t->Complete(t);
        xhciAdaptLock(obj, &w);
        xhciAdaptLeaveLocked(obj, node);
        heap = xhciAdaptNodeGiveLocked(node);
        xhciAdaptUnlock(obj, w);
        if (heap) {
            RdcuSvcMemFree(node);
        }
    }
}

/*
 * The completion gate held (record 0061, section 6): the core's pass, the
 * adapter's own ends and the kept notices, run again while a request came
 * meanwhile; the look for one and the gate's release are one hold of the
 * controller lock, so a request is never lost. Context: deferred or work;
 * no lock held; the caller holds the gate (GateRunning set by it).
 */
static VOID xhciAdaptGateHeld(PXHCI_ADAPT_CTL obj)
{
    XHCI_LOCK_WORD w;

    for (;;) {
        XhciXferDonePass(obj->Core);
        xhciAdaptEndOwn(obj);
        RdcuKeptTell(&obj->Core->Kept, obj->Host);
        xhciAdaptLock(obj, &w);
        if (obj->GateOwed) {
            obj->GateOwed = 0;
            xhciAdaptUnlock(obj, w);
            continue;
        }
        obj->GateRunning = 0;
        xhciAdaptUnlock(obj, w);
        return;
    }
}

/* The gate taken and run, or the run owed to its holder, never waited
 * for: so a call from inside a pass is owed, not nested. Context: deferred
 * or work; no lock held. */
static VOID xhciAdaptGateRun(PXHCI_ADAPT_CTL obj)
{
    XHCI_LOCK_WORD w;

    xhciAdaptLock(obj, &w);
    if (obj->GateRunning) {
        obj->GateOwed = 1;
        xhciAdaptUnlock(obj, w);
        return;
    }
    obj->GateRunning = 1;
    xhciAdaptUnlock(obj, w);
    xhciAdaptGateHeld(obj);
}

/*
 * The completion pass in the asking context (design record 0067; a host
 * that states RDCU_CAP_PASS_AT_ONCE): passes in any number at once,
 * counted in Passes, never beside a kept notice or the kept queue's end
 * (rdcukept.h), which run alone (TellBusy). The core's pass takes each
 * record off the done list under the controller lock, and each callback's
 * copy leads back to its own node (xhciAdaptDone), so passes on two
 * processors, or one inside another on one, share nothing else.
 */

/* One pass and the adapter's own ends; then the pass let out, and a notice
 * owed meanwhile asked of a deferred run when it was the last pass out
 * and the controller is not closed (no kick after RdcuCtlClose: the
 * release's own end tells what is left). Context: deferred or work; no
 * lock held; counted in Passes by the caller. */
static VOID xhciAdaptPassRun(PXHCI_ADAPT_CTL obj)
{
    XHCI_LOCK_WORD w;
    ULONG kick;

    XhciXferDonePass(obj->Core);
    xhciAdaptEndOwn(obj);
    xhciAdaptLock(obj, &w);
    obj->Passes--;
    kick = (obj->Passes == 0 && obj->TellOwed && !obj->Closed) ? 1UL : 0UL;
    /* Asked inside the hold that read the close's word (the kick may be
     * asked under any lock: rdcuhost.h, RdcuSvcKick), so that none is asked
     * once the close has returned. */
    if (kick) {
        RdcuSvcKick(obj->Host);
    }
    xhciAdaptUnlock(obj, w);
}

/* A pass let in at once (1), or owed to the deferred run that makes the
 * notice (0) while one runs or is owed. With `release` (the release's own
 * work context, after RdcuCtlClose, when no deferred run can come) the
 * debts are cleared and the pass let in whatever they say: the release's
 * HcdCtlKeptEnd tells what is left, alone, after it. Context: deferred or
 * work; no lock held. */
static ULONG xhciAdaptPassEnter(PXHCI_ADAPT_CTL obj, ULONG release)
{
    XHCI_LOCK_WORD w;
    ULONG in;

    xhciAdaptLock(obj, &w);
    if (release) {
        obj->TellOwed = 0;
        obj->PassOwed = 0;
        in = 1;
    } else {
        in = (!obj->TellBusy && !obj->TellOwed) ? 1UL : 0UL;
        if (!in) {
            obj->PassOwed = 1;
        }
    }
    if (in) {
        obj->Passes++;
    }
    xhciAdaptUnlock(obj, w);
    return in;
}

/* The deferred run's part (RdcuCtlDeferred, after the event drain): its own
 * pass, then, while the kept queue holds a transfer, the notice made alone
 * when no pass runs, else owed to the last pass out; and a pass owed while
 * the notice ran or was owed, made after it, the look for a debt, its
 * clearing and the pass's entry one hold of the controller lock. An empty
 * queue takes nothing and owes nothing. Context: deferred, never nested in
 * itself; no lock held. */
static VOID xhciAdaptPassDeferred(PXHCI_ADAPT_CTL obj)
{
    XHCI_LOCK_WORD w;
    ULONG tell;
    ULONG pass;

    if (xhciAdaptPassEnter(obj, 0)) {
        xhciAdaptPassRun(obj);
    }
    for (;;) {
        tell = 0;
        pass = 0;
        xhciAdaptLock(obj, &w);
        if (obj->Core->Kept.Head == RDCU_NULL) {
            /* Nothing held: no notice owed, none to make. */
            obj->TellOwed = 0;
        } else {
            if (obj->Passes == 0 && !obj->TellBusy) {
                obj->TellBusy = 1;
                obj->TellOwed = 0;
                tell = 1;
            } else {
                obj->TellOwed = 1;
            }
        }
        if (!tell && obj->PassOwed && !obj->TellBusy && !obj->TellOwed) {
            obj->PassOwed = 0;
            obj->Passes++;
            pass = 1;
        }
        xhciAdaptUnlock(obj, w);
        if (tell) {
            RdcuKeptTell(&obj->Core->Kept, obj->Host);
            xhciAdaptLock(obj, &w);
            obj->TellBusy = 0;
            xhciAdaptUnlock(obj, w);
            continue;
        }
        if (pass) {
            xhciAdaptPassRun(obj);
            continue;
        }
        return;
    }
}

/*
 * RdcuCtlDeferred's core part (record 0061, section 6; question 1199, its
 * step 3): the event drain, the staging pass, the completion queue inside
 * the gate, then
 * the logical timers, as rdc-usb-windows's ISR's DPC and its timers' DPC
 * run them. The drain (XhciEventDpc) admits itself under the controller
 * lock (an initialized, unfailed controller, and under a polled delivery
 * the poller's service granted) and re-enables the interrupter unless the
 * delivery is polled; its completions reach the pass through
 * XhciSlotDeferredWork. The gate below runs any remaining completions
 * in this entry. A port's change wakes the work
 * entry, which owns the ports. Under a polled delivery the poller's peek
 * follows, as the bus driver's DPC makes it. The table's run
 * (XhciTimersRun) keeps its own running and owed words and asks its next
 * deadline through RdcuSvcDeferAt itself (record 0034, section 4.2). After
 * RdcuCtlClose it returns at once (the close's word). For a host that
 * stated RDCU_CAP_PASS_AT_ONCE the completion queue is the run's own pass
 * and the kept notices are made by xhciAdaptPassDeferred instead of the
 * gate (design record 0067). Context: deferred; no lock held.
 */
static void xhciAdaptCtlDeferred(RDCU_CTL *ctl)
{
    PXHCI_ADAPT_CTL obj;
    PXHCI_CORE core;
    XHCI_LOCK_WORD w;
    ULONG portEvents;
    ULONG atOnce;

    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    core = obj->Core;
    if (core->CtlClosed) {
        return;
    }
    portEvents = core->PortEvents;
    atOnce = obj->AtOnce;
    if (!atOnce) {
        xhciAdaptLock(obj, &w);
        obj->InDeferredDrain = 1;
        xhciAdaptUnlock(obj, w);
    }
    /* The interrupter re-armed unless polled, or barred by the host's mode
     * 4 (HcdCtlMsg4Barred, xhci_ctl.h: its readiness lost at a suspend,
     * or the connection lost), as the bus driver's drain re-armed it
     * (design record 0068); a host with no mode 4 answers 0 there
     * (xhci_adapt_off.c). */
    (VOID)XhciEventDpc(&core->Hc,
                       (BOOLEAN)((core->Hc.EventDelivery !=
                                      XHCI_POLL_DELIVERY_POLL &&
                                  !HcdCtlMsg4Barred(
                                      (struct _HCD_CONTROLLER *)(PVOID)
                                          obj->Host))
                                     ? TRUE
                                     : FALSE));
    if (core->PortEvents != portEvents) {
        RdcuSvcWakeWork(obj->Host);
    }
    XhciStageRun(core);
    if (!atOnce) {
        xhciAdaptLock(obj, &w);
        obj->InDeferredDrain = 0;
        xhciAdaptUnlock(obj, w);
    }
    if (atOnce) {
        xhciAdaptPassDeferred(obj);
    } else {
        xhciAdaptGateRun(obj);
    }
    XhciTimersRun(&core->Timers);
    if (core->Hc.EventDelivery == XHCI_POLL_DELIVERY_POLL) {
        xhciAdaptLock(obj, &w);
        HcdPollPeekLocked(core);
        xhciAdaptUnlock(obj, w);
    }
}

#include "xhci_adapt_work.h"
/* ---- Step 3: the lifecycle (record 0061, "Step 3 as built") --------- */

/* The DMA blocks the start makes: page-aligned, the controller block's
 * regions each starting on a page (xhci.h, "Fixed region geometry"), and no
 * other boundary asked of the block as a whole, as staging asks none of its
 * own (its XHCI_STAGE_DMA_BOUNDARY). */
#define XHCI_ADAPT_DMA_BOUNDARY 0x80000000UL

/*
 * A firmware record given by the host (RDCU_START.Firmware; design record
 * 0073, section 4, questions 1490 and 1492), taken once per controller
 * object by the start, before anything it does can fail. Taken only when it
 * holds: its Size at least this build's, its Id the create's, its Reserved
 * words 0, its flags 0 or 1 and its Legsup 0 (the class is not UHCI).
 * Taken, BiosTaken is set whatever the record holds; where its CmdValid,
 * its PciCmd stands in for the host's PciCommand at this start and every
 * later one (BiosCmdGiven); BiosGiven is its Owed. The obligation's
 * registers stay the decode's (BiosOwed and the offsets), which the
 * second owner's take-over sets as any take-over that finds OS Owned does.
 * One that does not hold, or one given after a record was taken, is
 * ignored, the start going on as with none, and logged through the
 * contract's text ring (RdcuLogPut), which needs no state of this start:
 * the extension, whose notes a later failure of the start would leave
 * unwritten, is rebuilt by it. Context: work, from the start alone.
 */
static VOID xhciAdaptTakeRecord(PXHCI_ADAPT_CTL obj,
                                const RDCU_BIOS_RECORD *rec)
{
    if (obj->BiosTaken) {
        RdcuLogPut("xhci: bios: a second firmware record, ignored\n");
        return;
    }
    if (rec->Size < (RDCU_U32)sizeof(RDCU_BIOS_RECORD) ||
        rec->Id.Vendor != obj->Id.Vendor ||
        rec->Id.Device != obj->Id.Device ||
        rec->Id.Class != obj->Id.Class ||
        rec->Id.Revision != obj->Id.Revision ||
        rec->Reserved[0] != 0 || rec->Reserved[1] != 0 ||
        rec->Reserved[2] != 0 ||
        rec->Owed > 1 || rec->Offered > 1 || rec->CmdValid > 1 ||
        rec->Legsup != 0) {
        RdcuLogPut("xhci: bios: a firmware record malformed or for another kind of controller, ignored\n");
        return;
    }
    obj->BiosTaken = 1;
    if (rec->CmdValid) {
        obj->PciCommand = rec->PciCmd;
        obj->PciCommandValid = RDCU_TRUE;
        obj->BiosCmdGiven = 1;
    }
    if (rec->Owed) {
        obj->BiosGiven = 1;
    }
}

/* Context: work, no contract lock held; controller lock only,
 * no services beyond lock exclusion, no resolution request or wait. */
RDCU_U32 RdcuXhciTickReport(RDCU_CTL *ctl, RDCU_U32 ticket,
                           RDCU_U32 event, RDCU_U32 actual100ns)
{
    PXHCI_CORE hc;
    XHCI_LOCK_WORD w;
    ULONG result;
    hc = RdcuXhciCore(ctl);
    if (hc == NULL) return 0;
    XhciControllerLockAcquire(&hc->Hc, &w);
    result = XhciTickReportLocked(hc, ticket, event, actual100ns);
    XhciControllerLockRelease(&hc->Hc, w);
    return result;
}

/* Context: work, no contract lock held. Controller then poll lock;
 * no wait, including during early stop. */
RDCU_STATUS RdcuXhciTickRead(RDCU_CTL *ctl, RDCU_XHCI_TICK_STATE *out)
{
    PXHCI_CORE hc;
    XHCI_LOCK_WORD w;
    RDCU_TOKEN p;
    ULONG role;

    if (out == RDCU_NULL) return RDCU_E_PARAM;
    hc = RdcuXhciCore(ctl);
    if (hc == NULL) return RDCU_E_NOT_SUPPLIED;
    XhciControllerLockAcquire(&hc->Hc, &w);
    p = RdcuSvcPollLock((RDCU_HOST *)hc->Host);
    role = hc->Poll.Role;
    out->Eligible = (hc->Poll.State != XHCI_POLL_S_CLOSED &&
                    (role == XHCI_POLL_ROLE_SERVE ||
                     role == XHCI_POLL_ROLE_WATCH)) ? 1UL : 0UL;
    RdcuSvcPollUnlock((RDCU_HOST *)hc->Host, p);
    out->WantUs = hc->Tick.WantUs;
    out->Generation = hc->Tick.Generation;
    out->Stop = hc->Tick.Stop;
    out->Bar = hc->Tick.Bar;
    out->Enabled = hc->Counters.TmrSwitch;
    XhciControllerLockRelease(&hc->Hc, w);
    return RDCU_OK;
}

/* Context: work, no contract lock held; never waits. */
void RdcuXhciTickStop(RDCU_CTL *ctl)
{
    PXHCI_CORE hc;
    XHCI_LOCK_WORD w;
    hc = RdcuXhciCore(ctl);
    if (hc == NULL) return;
    XhciControllerLockAcquire(&hc->Hc, &w);
    XhciTickStopLocked(hc);
    XhciControllerLockRelease(&hc->Hc, w);
}

/* Context: work, no contract lock held, host power gate held; no wait. */
void RdcuXhciTickBar(RDCU_CTL *ctl)
{
    PXHCI_CORE hc;
    XHCI_LOCK_WORD w;
    hc = RdcuXhciCore(ctl);
    if (hc == NULL) return;
    XhciControllerLockAcquire(&hc->Hc, &w);
    XhciTickBarLocked(hc);
    XhciControllerLockRelease(&hc->Hc, w);
}

/* Record 0076, step 1. Context: work, no contract lock held. The
 * controller lock encloses the poll lock; nothing waits. The old apply
 * worker has joined before the start's reset and settings callback. */
RDCU_STATUS RdcuXhciPollInput(RDCU_CTL *ctl,
                              const RDCU_XHCI_POLL_INPUT *in)
{
    PXHCI_ADAPT_CTL obj;
    PXHCI_CORE core;
    XHCI_LOCK_WORD w;
    RDCU_TOKEN p;

    if (in == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    if (ctl == RDCU_NULL ||
        ((RDCU_CTL_HEAD *)(PVOID)ctl)->Core != &RdcuCoreXhci) {
        return RDCU_E_NOT_SUPPLIED;
    }
    if (in->ModeFound > 1 || in->IdleFound > 1 ||
        in->ActiveFound > 1 || in->FineFound > 1 ||
        in->EffectiveMode > XHCI_POLL_MODE_MSG4) {
        return RDCU_E_PARAM;
    }
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    core = obj->Core;
    xhciAdaptLock(obj, &w);
    p = RdcuSvcPollLock(obj->Host);
    if (obj->Started || core->Poll.State != XHCI_POLL_S_CLOSED) {
        RdcuSvcPollUnlock(obj->Host, p);
        xhciAdaptUnlock(obj, w);
        return RDCU_E_BUSY;
    }
    XhciPollValues(&core->PollValues, in->ModeFound, in->Mode,
                   in->IdleFound, in->IdleMs, in->ActiveFound, in->ActiveMs);
    core->PollValues.Mode = in->EffectiveMode;
    core->Counters.TmrSwitchRead =
        in->FineFound ? in->Fine : XHCI_POLL_NOT_FOUND;
    core->Counters.TmrSwitch = (in->FineFound && in->Fine) ? 1UL : 0UL;
    core->Counters.TmrDesired =
        core->PollValues.ActiveMs * XHCI_POLL_TICKS_PER_MS;
    RdcuSvcPollUnlock(obj->Host, p);
    xhciAdaptUnlock(obj, w);
    return RDCU_OK;
}

/*
 * The root ports' enumeration started by the core itself (design record
 * 0075), for a host without the xHCI part's root hub: such a host reaches
 * the core through RDCU_CORE alone and never calls HcdEnumAttach, which the
 * enumeration waits for (RootHubStarted) before it looks at any port. As
 * HcdEnumAttach does for rdc-usb-windows's root hub, the root hub is taken
 * as started and every port is marked changed in one hold of the
 * controller lock, so the work entry's next pass (HcdEnumService) looks at
 * each root port, a device connected before the start among them, as the
 * shared layer's cores poll their root ports from their first work call.
 * The start's HcdEnumInit marked them already, but HcdEnumService takes
 * and clears the marks before it tests RootHubStarted, so they are made
 * again in the hold that sets it. Unlike HcdEnumAttach, no settle
 * generation is asked, since no first answer of a root hub waits for one.
 * RootHubStarted stays set over a stop, as HcdEnumInit keeps it over a
 * restart, and the next start marks every port again. Context: work, from
 * the start alone, after the controller runs.
 */
static VOID xhciAdaptRootPortsStart(PXHCI_ADAPT_CTL obj)
{
    PXHCI_CORE core;
    XHCI_LOCK_WORD w;
    ULONG i;

    core = obj->Core;
    xhciAdaptLock(obj, &w);
    core->RootHubStarted = 1;
    for (i = 0; i < HCD_PORT_WORDS; i++) {
        core->PortChange[i] = 0xFFFFFFFFUL;
    }
    xhciAdaptUnlock(obj, w);
    RdcuSvcWakeWork(obj->Host);
}

/* Record 0121, section 8: the controllers on which the value 1 of
 * RdcUsbXhciPacketAlign and of RdcUsbXhciDoorbellReadback turns the rule
 * on, by PCI vendor and device. Data only: a controller is one row. */
static const struct {
    USHORT Vendor;
    USHORT Device;
} xhciAdaptRuleListed[] = {
    { 0x1912, 0x0014 },     /* Renesas uPD720201 */
    { 0x1912, 0x0015 }      /* Renesas uPD720202 */
};

/* 1 when a rule whose setting reads `mode` (0 to 2, as
 * RdcuStartXhciSetting gives it) is on for the controller `id`: 0 off,
 * 1 on a listed controller only, 2 on every one. Pure. */
static ULONG xhciAdaptRuleOn(RDCU_U32 mode, const RDCU_PCI_ID *id)
{
    ULONG i;

    if (mode == RDCU_START_XHCI_RULE_ALL) {
        return 1;
    }
    if (mode != RDCU_START_XHCI_RULE_LISTED) {
        return 0;
    }
    for (i = 0;
         i < sizeof(xhciAdaptRuleListed) / sizeof(xhciAdaptRuleListed[0]);
         i++) {
        if (id->Vendor == xhciAdaptRuleListed[i].Vendor &&
            id->Device == xhciAdaptRuleListed[i].Device) {
            return 1;
        }
    }
    return 0;
}

/* Record 0121, section 8: a found value above 2 reads as the default 1;
 * `line` names the setting and ends in the value's eight hex digits, so
 * each setting is logged once a start. Context: start work, the table
 * validated. */
static VOID xhciAdaptRuleRangeNote(const RDCU_START *start, RDCU_U32 index,
                                   char *line, ULONG bytes)
{
    if (RdcuStartHasXhciSettings(start) &&
        start->Settings[index].State == RDCU_SET_FOUND &&
        start->Settings[index].Value > RDCU_START_XHCI_RULE_ALL) {
        XhciLogHex32((PUCHAR)line + bytes - sizeof("00000000\n"),
                     start->Settings[index].Value);
        RdcuLogPut(line);
    }
}

/*
 * RdcuCtlStart's core part (record 0061, step 3; record 0039, section 3.1;
 * rdc-usb-windows's hcdStartBody as its model). The start's own checks
 * first, nothing touched on a refusal: a settings table that omits a
 * setting, a structure smaller than this build's, an interrupt mode out of
 * range or a first window that is not a mapped memory window, RDCU_E_PARAM;
 * a controller already started, RDCU_E_BUSY. Then the core's first step
 * (XhciCtlStartReset), the enumeration's ports and the stop's word for its
 * waits cleared, the values above, the delivery (RDCU_IRQ_NONE polled,
 * RDCU_IRQ_LINE a line, RDCU_IRQ_MESSAGE a message whose capability is not
 * read), then HCSPARAMS2 to size the controller block. A short capability
 * window or an all-ones read is logged and refused with RDCU_E_FAILED
 * before allocating DMA. The demand-sized controller block and the
 * enumeration's scratch come from RdcuSvcDmaAlloc (a refused block:
 * RDCU_E_NOMEM; no scratch: the controller started with nothing
 * enumerated, as the bus driver's), the timer table opened at the host's
 * tick, and the resource packet the core reads made from the first
 * window and the block; then the core's start
 * (XhciCtlStart), whose refusal is the failed start's handshake (rdcuhost.h,
 * RdcuCtlStart). On RDCU_OK the lifetime marked started, then the poller's
 * grant, which arms a polled delivery's service (the bus driver grants once
 * its start has returned), and the values stated back. Context: work; no
 * contract lock held; the host's power gate held. May wait.
 */
static RDCU_STATUS xhciAdaptCtlStart(RDCU_CTL *ctl, const RDCU_START *start,
                                     RDCU_STARTED *started)
{
    PXHCI_ADAPT_CTL obj;
    PXHCI_CORE core;
    PXHCI_EXTENSION ext;
    USBPORT_RESOURCES res;
    RDCU_DEVADDR pa;
    RDCU_STATUS status;
    PUCHAR p;
    ULONG prepared;
    ULONG decided;
    ULONG identity;
    ULONG known;
    ULONG keep[9];
    ULONG claim;
    ULONG hcsparams2;
    ULONG scratchpads;
    ULONG commonBytes;
    ULONG commonAlign;
    ULONG i;
    USHORT command;
    RDCU_U32 moved;

    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    core = obj->Core;
    ext = &core->Hc;
    if (started == RDCU_NULL || !RdcuStartSettingsValid(start) ||
        start->IrqMode > RDCU_IRQ_MESSAGE ||
        start->Windows[0].Kind != RDCU_WINDOW_MEMORY ||
        start->Windows[0].Base == RDCU_NULL ||
        start->Windows[0].Length == 0) {
        return RDCU_E_PARAM;
    }
    if (obj->Started || (obj->Mapped && !core->PswOwed)) {
        return RDCU_E_BUSY;
    }
    if (core->PswGone) {
        return RDCU_E_GONE;
    }
    if (core->PswOwed) {
        return RDCU_E_FAILED;
    }
    /* Design record 0073, section 4: a firmware record given is taken
     * before anything that may fail, so that a start failing before its
     * decode still leaves the firmware's debt held (BiosGiven). */
    obj->StartSeen = 1;
    obj->StartUnreleased = 1;
    if (start->Firmware != RDCU_NULL) {
        xhciAdaptTakeRecord(obj, start->Firmware);
    }

    /* Capture only this attempt, after settlement and connection have
     * finished mutating the live slot. Counters live outside Hc. */
    prepared = core->AttemptPrepared;
    decided = prepared && core->MsiAvoidDecided;
    identity = core->QuirkAttemptIdentity;
    known = core->QuirkAttemptKnown;
    if (decided) {
        keep[0] = ext->Quirk.Raw[XHCI_QK_MSI_AVOID];
        keep[1] = ext->Quirk.Mode[XHCI_QK_MSI_AVOID];
        keep[2] = ext->Quirk.Norm[XHCI_QK_MSI_AVOID];
        keep[3] = ext->Quirk.Matched[XHCI_QK_MSI_AVOID];
        keep[4] = ext->Quirk.On[XHCI_QK_MSI_AVOID];
        keep[5] = ext->Quirk.Overridden[XHCI_QK_MSI_AVOID];
        keep[6] = ext->Quirk.Outcome[XHCI_QK_MSI_AVOID];
        keep[7] = ext->Quirk.Why[XHCI_QK_MSI_AVOID];
        keep[8] = ext->Quirk.MsiRefused;
    }
    core->QuirkMapped = core->QuirkStarted = 0;
    core->QuirkPowerAllowed = core->QuirkPowerOwned = 0;
    XhciCtlStartReset(core);
    core->ClockResolutionMs = start->ClockResolutionMs;
    /* Record 0108: a host that owns PCI configuration may hand over a
     * function with Bus Master Enable clear (a DOS host restoring its
     * BARs) and grant the set. After the reset above, so the grant is
     * this start's alone; the gate and the restore step make the write
     * and prove it. Without the grant the mark stays clear, as before. */
    if ((start->Caps & RDCU_CAP_XHCI_RESTORE_BME) != 0) {
        ext->BusMasterCleared = 1;
    }
    if (!prepared) {
        HcdCountersStartBegin(core);
    }
    if (decided) {
        ext->Quirk.Raw[XHCI_QK_MSI_AVOID] = keep[0];
        ext->Quirk.Mode[XHCI_QK_MSI_AVOID] = keep[1];
        ext->Quirk.Norm[XHCI_QK_MSI_AVOID] = keep[2];
        ext->Quirk.Matched[XHCI_QK_MSI_AVOID] = keep[3];
        ext->Quirk.On[XHCI_QK_MSI_AVOID] = keep[4];
        ext->Quirk.Overridden[XHCI_QK_MSI_AVOID] = keep[5];
        ext->Quirk.Outcome[XHCI_QK_MSI_AVOID] = keep[6];
        ext->Quirk.Why[XHCI_QK_MSI_AVOID] = keep[7];
        ext->Quirk.MsiRefused = keep[8];
        core->QuirkAttemptIdentity = identity;
        core->QuirkAttemptKnown = known;
    }
    core->AttemptPrepared = 0;
    core->MsiAvoidDecided = 0;
    /* The window first, before anything that may fail: a hand-back after
     * this start reaches the registers through it (step 3's second
     * part). */
    ext->ResourceBase = (ULONG_PTR)start->Windows[0].Base;
    obj->StopWork = 0;
    obj->Gone = 0;
    obj->IrqMode = start->IrqMode;
    core->PollConnected = (start->IrqMode != RDCU_IRQ_NONE) ? 1UL : 0UL;
    /* Step 3's second part: powered, the delivery the start's, the PCI
     * Command register kept for the hand-back, no outcome yet. */
    obj->Suspended = 0;
    obj->HostPolled = 0;
    if (!obj->BiosCmdGiven) {
        obj->PciCommand = start->PciCommand;
        obj->PciCommandValid = start->PciCommandValid;
    }
    obj->BiosOutcome = 0;
    obj->BiosNone = 0;
    /* Design record 0067: the host's choice of where a pass runs, and the
     * passes' words, for this start; nothing runs a pass before admission
     * opens. */
    obj->AtOnce = ((start->Caps & RDCU_CAP_PASS_AT_ONCE) != 0) ? 1UL : 0UL;
    /* Design record 0071, section 3.1: whether this host selects its
     * devices' configurations, read by each presentation. */
    obj->StartCaps = start->Caps;
    obj->Passes = 0;
    obj->TellBusy = 0;
    obj->TellOwed = 0;
    obj->PassOwed = 0;
    obj->Closed = 0;
    obj->RootPortsAtStart = 0;
    obj->RemovalNotSignalled = 0;
    HcdEnumInit(core);
    HcdEnumLeaveClear(core, HCD_LEAVE_STOP);
    HcdCtlStartSettings((struct _HCD_CONTROLLER *)(PVOID)obj->Host, start);
    core->IsoWideRings = 1;
    core->IsoQueueMs =
        start->Settings[RDCU_SET_ISO_QUEUE_MS].State == RDCU_SET_FOUND
            ? start->Settings[RDCU_SET_ISO_QUEUE_MS].Value
            : RDCU_SET_ISO_QUEUE_MS_DEFAULT;
    ext->IsoFenceEnabled = 1;
    ext->IsoTbcRequested =
        start->Settings[RDCU_SET_XHCI_EXTENDED_TBC].State == RDCU_SET_FOUND &&
        start->Settings[RDCU_SET_XHCI_EXTENDED_TBC].Value == 1;
    ext->PacketAlign = xhciAdaptRuleOn(
        RdcuStartXhciSetting(start, RDCU_SET_XHCI_PACKET_ALIGN,
                             RDCU_SET_XHCI_PACKET_ALIGN_DEFAULT),
        &obj->Id);
    ext->DoorbellReadback = xhciAdaptRuleOn(
        RdcuStartXhciSetting(start, RDCU_SET_XHCI_DOORBELL_READBACK,
                             RDCU_SET_XHCI_DOORBELL_READBACK_DEFAULT),
        &obj->Id);
    {
        char align[] = "xhci: RdcUsbXhciPacketAlign above 2, "
                       "read as 1: 0x00000000\n";
        char readback[] = "xhci: RdcUsbXhciDoorbellReadback above 2, "
                          "read as 1: 0x00000000\n";

        xhciAdaptRuleRangeNote(start, RDCU_SET_XHCI_PACKET_ALIGN, align,
                               sizeof(align));
        xhciAdaptRuleRangeNote(start, RDCU_SET_XHCI_DOORBELL_READBACK, readback,
                               sizeof(readback));
    }
    if (!ext->PacketAlign) {
        RdcuLogPut("xhci: packet align off\n");
    }
    if (!ext->DoorbellReadback) {
        RdcuLogPut("xhci: doorbell readback off\n");
    }
    core->GoneTicketPoll = obj->RemovalNotSignalled;
    ext->EventDelivery = (start->IrqMode == RDCU_IRQ_NONE)
                             ? XHCI_POLL_DELIVERY_POLL
                         : (start->IrqMode == RDCU_IRQ_LINE)
                             ? XHCI_POLL_DELIVERY_LINE
                             : XHCI_POLL_DELIVERY_MESSAGE;
    core->Counters.IntrDelivery = ext->EventDelivery;

    /* A short or vanished BAR cannot supply the count used to size DMA.
     * The full decode checks this geometry again before the reset. */
    if (start->Windows[0].Length < XHCI_CAP_REGISTERS_BYTES) {
        RdcuLogPut("xhci: start refused: short capability window\n");
        return RDCU_E_FAILED;
    }
    hcsparams2 = RdcuSvcRegRead32(start->Windows[0].Base, XHCI_CAP_HCSPARAMS2);
    if (hcsparams2 == 0xFFFFFFFFUL) {
        RdcuLogPut("xhci: start refused: HCSPARAMS2 reads all ones\n");
        return RDCU_E_FAILED;
    }
    scratchpads = XHCI_HCSPARAMS2_MAXSCRATCHPAD(hcsparams2);
    if (scratchpads > 64UL) {
        char line[] = "xhci: scratchpad buffers 0x00000000\n";

        XhciLogHex32((PUCHAR)line + sizeof(line) - sizeof("00000000\n"),
                     scratchpads);
        RdcuLogPut(line);
    }
    commonBytes = XHCI_HC_BYTES_FOR_SCRATCHPADS(scratchpads);
    /* A two-page array must stay within 64 KiB (xHCI 1.2, section 6). */
    commonAlign = XHCI_SPA_EXTRA_BYTES(scratchpads) > XHCI_PAGE_SIZE
        ? 2UL * XHCI_PAGE_SIZE : XHCI_PAGE_SIZE;

    /* A block kept by an earlier stop stays kept by the host; this start's
     * blocks start unpinned (the bus driver's HcdDmaOpen). */
    core->CommonBufferPinned = 0;
    XhciStageApplyStart(core);
    XhciXferWideWithdraw(core);
    if (XhciStageOpen(core)) {
        XhciStageOpenPool(core);
        status = XhciStageOpenEnd(core, core->StageOptions.CopyMapCapacity);
        if (status != RDCU_OK) {
            return status;
        }
    }
    obj->Common = RdcuSvcDmaAlloc(obj->Host, commonBytes,
                                  commonAlign, XHCI_ADAPT_DMA_BOUNDARY, &pa);
    if (obj->Common != RDCU_NULL && (pa & (commonAlign - 1)) != 0) {
        RdcuLogPut("xhci: start refused: misaligned controller DMA block\n");
        RdcuSvcDmaFree(obj->Host, obj->Common, commonBytes);
        obj->Common = RDCU_NULL;
    }
    if (obj->Common == RDCU_NULL) {
        XhciStageDrain(core);
        return RDCU_E_NOMEM;
    }
    obj->CommonPa = pa;
    obj->CommonBytes = commonBytes;
    ext->Layout.TotalBytes = commonBytes;
    obj->Mapped = 1;
    core->QuirkMapped = 1;
    core->QuirkPowerAllowed = 1;
    core->QuirkPowerOwned = 0;
    core->ScratchVa = RdcuSvcDmaAlloc(obj->Host, HCD_SCRATCH_BYTES,
                                      XHCI_PAGE_SIZE, XHCI_ADAPT_DMA_BOUNDARY,
                                      &pa);
    core->ScratchPa = (core->ScratchVa != RDCU_NULL) ? (ULONG)pa : 0UL;
    /* without it no port is ever enumerated: the start says so (design
       record 0122) */
    if (core->ScratchVa == RDCU_NULL) {
        RdcuLogPut("xhci: start refused: no memory for the scratch page\n");
        RdcuSvcDmaFree(obj->Host, obj->Common, commonBytes);
        obj->Common = NULL;
        obj->CommonPa = 0;
        obj->CommonBytes = 0;
        obj->Mapped = 0;
        core->QuirkMapped = core->QuirkPowerAllowed = 0;
        XhciStageDrain(core);
        return RDCU_E_NOMEM;
    }
    XhciTimersOpen(&core->Timers, (PVOID)obj->Host, ext,
                   start->TickMs != 0 ? (ULONG)start->TickMs
                                      : XHCI_ADAPT_TICK_MS);

    ext->DeliverUnderUsbportLockOnly = 0;
    ext->DeliverPerEndpointOnly = 0;
    ext->ArmThroughExOnly = 0;
    ext->RootHubReportThroughDpc = 0;
    ext->Signature = XHCI_EXTENSION_SIGNATURE;
    ext->TrailingSignature = XHCI_EXTENSION_TRAILING;
    ext->ResourcesTypes =
        (start->IrqMode != RDCU_IRQ_NONE)
            ? XhciResourcesRequired
            : (XhciResourcesRequired & ~(ULONG)USBPORT_RESOURCES_INTERRUPT);
    ext->ResourceBase = (ULONG_PTR)start->Windows[0].Base;
    ext->IoSpaceLength = (ULONG)start->Windows[0].Length;
    ext->FreshCommonZeroed = (start->Caps & RDCU_CAP_DMA_ZEROED) != 0;
    ext->SegmentCommonZero = (start->Caps & RDCU_CAP_SEGMENT_BOUNDED) != 0;
    ext->StartPollStallUs = HsStartPollStallUs(start->Caps);
    ext->StartVA = (ULONG_PTR)obj->Common;
    ext->StartPA = (ULONG)obj->CommonPa;
    p = (PUCHAR)&res;
    for (i = 0; i < sizeof(res); i++) {
        p[i] = 0;
    }
    res.ResourcesTypes = ext->ResourcesTypes;
    res.ResourceBase = (PVOID)start->Windows[0].Base;
    res.IoSpaceLength = ext->IoSpaceLength;
    res.StartVA = ext->StartVA;
    res.StartPA = ext->StartPA;

    /* Record 0108, section 3: record what the host handed us. Step 17
     * owns the set after HCRST and before ERSTBA, while the xHC is halted. */
    if ((start->Caps & RDCU_CAP_XHCI_RESTORE_BME) != 0 &&
        RdcuSvcPciRead(obj->Host, XHCI_PCI_COMMAND, &command,
                       sizeof(command), &moved) == RDCU_OK &&
        moved == sizeof(command) && command != 0xFFFFU) {
        XhciLogNote(ext, (command & XHCI_PCI_COMMAND_BME) != 0
                             ? "bme.set.granted" : "bme.clear.granted",
                    command);
    }
    status = XhciCtlStart(core, &res);
    /* The take-over found the capability (xhci_init.c, xhciBiosHandoff,
     * which records its offset before its first read of USBLEGSUP, and
     * declines with nothing written when that read is all ones): owed to
     * the firmware, whether or not the start went on (record 0043, section
     * 3), unless USBLEGSUP now reads OS Owned clear, which only a take-over
     * that wrote nothing leaves. A read of all ones keeps it owed: the
     * hand-back then refuses on its own reads. An earlier debt is kept. */
    if (!core->PswGone && ext->LegacyCapOffset != 0) {
        claim = XhciRead32(ext, ext->LegacyCapOffset);
        if (claim == 0xFFFFFFFFUL ||
            (claim & XHCI_USBLEGSUP_OS_OWNED) != 0) {
            obj->BiosOwed = 1;
            obj->BiosCap = ext->LegacyCapOffset;
            obj->BiosOpOffset = ext->HcInfo.OperationalOffset;
        }
    }
    obj->BiosNone = (status == RDCU_OK && ext->LegacyCapOffset == 0) ? 1UL
                                                                       : 0UL;
    if (status != RDCU_OK) {
        core->QuirkMapped = core->QuirkStarted = 0;
        core->QuirkPowerAllowed = core->QuirkPowerOwned = 0;
        return status;
    }
    /* the controller block's DMA address, at the ladder's address rung
       alone, after the start's reset of the notes (design record 0072,
       section 8, question 1472) */
    XhciLogNoteAddress(ext, "start.common.pa", ext->StartPA);
    obj->Started = 1;
    core->QuirkStarted = 1;
    HcdPollGrant(core);
    /* Design record 0075: a host without a root hub of its own has its
     * root ports enumerated from this start (xhciAdaptRootPortsStart); a
     * host of the xHCI part starts its root hub through HcdEnumAttach. */
    if (obj->RootPortsAtStart) {
        xhciAdaptRootPortsStart(obj);
    }
    started->DeferredPeriodMs = XHCI_ADAPT_DEFERRED_MS;
    started->WorkPeriodMs = XHCI_ADAPT_WORK_MS;
    started->TimerCount = XHCI_TIMER_COUNT;
    started->WorkStackBytes = 0;
    return RDCU_OK;
}

/* RdcuCtlInterrupt's core part: the core's interrupt claim (XhciIsr, which
 * acknowledges USBSTS.EINT and IMAN.IP and touches only the controller's
 * registers and its counters), and a deferred run asked for the drain when
 * it was this controller's, as the bus driver's ISR queues its DPC.
 * Context: interrupt. Takes no lock, never waits. */
static RDCU_BOOL xhciAdaptCtlInterrupt(RDCU_CTL *ctl)
{
    PXHCI_ADAPT_CTL obj;
    BOOLEAN claimed;

    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    claimed = XhciIsr(&obj->Core->Hc);
    /* A delivery the host moved to polling (RdcuCtlDelivery, step 3's
     * second part) answers no interrupt as its own: the poll path's call
     * still acknowledges, and its RdcuCtlDeferred follows. */
    if (!claimed || obj->HostPolled) {
        return RDCU_FALSE;
    }
    RdcuSvcKick(obj->Host);
    return RDCU_TRUE;
}

/* The members the second part of step 3 builds (question 1228), each
 * defined at the end of this file ("Step 3, its second part"). */
static RDCU_STATUS xhciAdaptPowerDelivery(PXHCI_ADAPT_CTL obj, RDCU_U32 mode);
static RDCU_STATUS xhciAdaptPowerSuspend(PXHCI_ADAPT_CTL obj);
static RDCU_STATUS xhciAdaptPowerResume(PXHCI_ADAPT_CTL obj);
static RDCU_BOOL xhciAdaptPowerHalt(PXHCI_ADAPT_CTL obj);
static RDCU_STATUS xhciAdaptPowerBios(PXHCI_ADAPT_CTL obj, RDCU_U32 *outcome);
static RDCU_BOOL xhciAdaptPowerShutdown(PXHCI_ADAPT_CTL obj);
static RDCU_STATUS xhciAdaptPowerSnapshot(PXHCI_ADAPT_CTL obj, void *buffer,
                                          RDCU_SIZE max, RDCU_SIZE *bytes);

static RDCU_STATUS xhciAdaptCtlDelivery(RDCU_CTL *ctl, RDCU_U32 mode)
{
    return xhciAdaptPowerDelivery((PXHCI_ADAPT_CTL)(PVOID)ctl, mode);
}

static RDCU_STATUS xhciAdaptCtlSuspend(RDCU_CTL *ctl)
{
    return xhciAdaptPowerSuspend((PXHCI_ADAPT_CTL)(PVOID)ctl);
}

static RDCU_STATUS xhciAdaptCtlResume(RDCU_CTL *ctl)
{
    return xhciAdaptPowerResume((PXHCI_ADAPT_CTL)(PVOID)ctl);
}

/*
 * RdcuCtlStop's core part (record 0039, section 3.2; rdc-usb-windows's
 * hcdStopBody around the core's stop): this is the stop's own work context
 * (StopWork, kept to the release's end), so the completions the stop's
 * drains end run their callbacks here, inside the completion gate, which
 * rdcuhost.h allows the stop alone among work contexts; selective
 * suspend's epoch moved and its admission closed, and the enumeration's
 * command waits told the stop (HCD_LEAVE_STOP), as the bus driver makes
 * them before its join; then the core's stop, steps 1 to 5, whose answer is
 * whether the halt was proven. gone is kept for HcdCtlPresent and, in the
 * same hold of the controller lock that closes selective suspend's
 * admission, latched for the core's doorbells (xhciAdaptGoneLocked), before
 * anything else of the stop. Context: work; the host's power gate held on
 * entry. May wait.
 */
static RDCU_BOOL xhciAdaptCtlStop(RDCU_CTL *ctl, RDCU_BOOL gone)
{
    PXHCI_ADAPT_CTL obj;
    XHCI_LOCK_WORD w;
    ULONG proven;

    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    obj->StopWork = 1;
    gone = gone || obj->Core->PswGone;
    xhciAdaptLock(obj, &w);
    if (gone) {
        xhciAdaptGoneLocked(obj);
    }
    XhciSuspControllerDownLocked(obj->Core);
    xhciAdaptUnlock(obj, w);
    HcdEnumLeaveRaise(obj->Core, HCD_LEAVE_STOP);
    obj->Core->QuirkStarted = 0;
    obj->Core->QuirkPowerAllowed = obj->Core->QuirkPowerOwned = 0;
    proven = XhciCtlStop(obj->Core, gone ? 1UL : 0UL);
    obj->Started = 0;
    return proven ? RDCU_TRUE : RDCU_FALSE;
}

static RDCU_BOOL xhciAdaptCtlHalt(RDCU_CTL *ctl)
{
    return xhciAdaptPowerHalt((PXHCI_ADAPT_CTL)(PVOID)ctl);
}

/* RdcuCtlClose's core part: the core's close (XhciCtlClose), the timer
 * table closed and the close's word set, from which the deferred entry
 * returns at once and no kick, wake, deadline or hold is asked. Context:
 * deferred or work, since the table's close takes the timer lock
 * (rdcuhost.h, RdcuCtlClose at 0.13). The adapter's own close word first,
 * under the controller lock, which a pass in the asking context reads in
 * the hold that asks its kick (design record 0067). Never waits. */
static void xhciAdaptCtlClose(RDCU_CTL *ctl)
{
    PXHCI_ADAPT_CTL obj;
    XHCI_LOCK_WORD w;

    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    xhciAdaptLock(obj, &w);
    obj->Closed = 1;
    xhciAdaptUnlock(obj, w);
    XhciCtlClose(obj->Core);
    obj->Core->PollConnected = 0;
}

/*
 * RdcuCtlRelease's core part (record 0039, section 3.4): the core's release
 * in the stop order's work context (StopWork), which for a start that
 * opened admission runs the completions still queued here, inside the
 * gate, and ends the kept queue (HcdCtlKeptEnd); then staging's close and
 * the start's blocks given back unless kept (HcdDmaClose). After a failed
 * start neither completions nor kept notices. The counters' mirror read
 * once more (XhciCountersPoll), as the bus driver's stop reads it after its
 * release. From its return the window is no longer the core's
 * (HcdCtlWindowsMapped). Context: work. May wait.
 */
static void xhciAdaptCtlRelease(RDCU_CTL *ctl)
{
    PXHCI_ADAPT_CTL obj;

    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    obj->StopWork = 1;
    obj->Core->QuirkMapped = obj->Core->QuirkStarted = 0;
    obj->Core->QuirkPowerAllowed = obj->Core->QuirkPowerOwned = 0;
    XhciCtlRelease(obj->Core);
    XhciStageEnd(obj->Core);
    XhciCountersPoll(obj->Core);
    obj->Mapped = 0;
    obj->Started = 0;
    obj->StartUnreleased = 0;
    obj->StopWork = 0;
}

static RDCU_STATUS xhciAdaptCtlBiosReturn(RDCU_CTL *ctl, RDCU_U32 *outcome)
{
    return xhciAdaptPowerBios((PXHCI_ADAPT_CTL)(PVOID)ctl, outcome);
}

/* RdcuCtlBiosRecord (design record 0073, section 3): owed where a start's
 * decode holds the debt (BiosOwed) or a record taken gave it (BiosGiven),
 * the PCI Command value the hand-back would put back, Offered and Legsup
 * 0. Changes nothing. Context: work; no contract lock held; never waits. */
static RDCU_STATUS xhciAdaptCtlBiosRecord(RDCU_CTL *ctl, RDCU_BIOS_RECORD *out)
{
    PXHCI_ADAPT_CTL obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    PUCHAR p;
    ULONG i;

    if (out == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    if (!obj->StartSeen) {
        return RDCU_E_REFUSED;
    }
    p = (PUCHAR)out;
    for (i = 0; i < sizeof(*out); i++) {
        p[i] = 0;
    }
    out->Version = RDCU_CONTRACT_VERSION;
    out->Size = (RDCU_U32)sizeof(RDCU_BIOS_RECORD);
    out->Id = obj->Id;
    out->Owed = (obj->BiosOwed || obj->BiosGiven) ? 1UL : 0UL;
    out->CmdValid = obj->PciCommandValid ? 1UL : 0UL;
    out->PciCmd = obj->PciCommand;
    return RDCU_OK;
}

static RDCU_BOOL xhciAdaptCtlShutdown(RDCU_CTL *ctl)
{
    return xhciAdaptPowerShutdown((PXHCI_ADAPT_CTL)(PVOID)ctl);
}

static RDCU_STATUS xhciAdaptCtlSnapshot(RDCU_CTL *ctl, void *buffer,
                                        RDCU_SIZE max, RDCU_SIZE *bytes)
{
    return xhciAdaptPowerSnapshot((PXHCI_ADAPT_CTL)(PVOID)ctl, buffer, max,
                                  bytes);
}

/* The log's part (design record 0060, step 2c): the controller's four
 * sections and the clear of its notes, by the core's part on the state this
 * object holds, with the identity its create kept. The contexts and the
 * answers of XhciLogxPart and XhciLogxClear (xhci_logx.h), which take the
 * controller lock themselves. */
static RDCU_STATUS xhciAdaptLogPart(RDCU_CTL *ctl, RDCU_LOG_PART *part)
{
    PXHCI_ADAPT_CTL obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;

    return XhciLogxPart(obj->Core, &obj->Id, part);
}

static RDCU_STATUS xhciAdaptLogClear(RDCU_CTL *ctl)
{
    return XhciLogxClear(((PXHCI_ADAPT_CTL)(PVOID)ctl)->Core);
}

/* The isochronous slice (design record 0063, step 2x; rdcuhost.h,
 * RdcuCtlFrame and RdcuPipeIsoInfo): the core's frame axis with the
 * microframe of the same reading, XhciFrameRead, which takes the
 * controller lock and answers a stopped controller by rule 3. Context:
 * deferred or work; no contract lock held; never waits. */
static RDCU_STATUS xhciAdaptCtlFrame(RDCU_CTL *ctl, RDCU_FRAME *now)
{
    PXHCI_ADAPT_CTL obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    ULONG uf;

    if (now == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    now->Frame = (RDCU_U32)XhciFrameRead(&obj->Core->Hc, &uf);
    now->Microframe = (RDCU_U32)uf;
    return RDCU_OK;
}

/* An isochronous pipe's limits (record 0063, section 5, the xHCI column):
 * the interval of its Endpoint Context (2^Interval microframes), the
 * pipe's packet bound, the Max ESIT Payload up to a page (the engine
 * splits a packet into at most two page-bounded fragments,
 * XhciPipeIsoFragments), a lead of the Isochronous Scheduling Threshold
 * and a frame (the ASAP start's, hcdIsoPublish), the Frame ID window's 895
 * frames ahead and usbdi's 1,024 behind, no span but the ring's, and the
 * flag that a start may move. RDCU_E_GONE once the device's absence
 * notice has begun (its host part's Absent, as RdcuDevInfo). Context:
 * deferred or work; no contract lock held; never waits. */
static RDCU_STATUS xhciAdaptPipeIsoInfo(RDCU_PIPE *pipe, RDCU_ISO_INFO *info)
{
    PHCD_PIPE_HOST ph = (PHCD_PIPE_HOST)(PVOID)pipe;
    PXHCI_ADAPT_CTL obj = xhciAdaptPipeObj(ph);
    PHCD_PIPE p = ph->Pipe;
    ULONG uf;

    if (info == RDCU_NULL || p->TransferType != XHCI_PIPE_XFER_ISOCH) {
        return RDCU_E_PARAM;
    }
    if (p->Device->Host->Absent) {
        return RDCU_E_GONE;
    }
    info->Frame = (RDCU_U32)XhciFrameRead(&obj->Core->Hc, &uf);
    info->Microframe = (RDCU_U32)uf;
    info->IntervalUframes = 1UL << p->Ep.Interval;
    info->MaxPackets = p->IsoMaxPackets;
    info->MaxPacketBytes = p->Ep.MaxEsitPayload;
    info->Lead = obj->Core->Hc.HcInfo.IstFrames + 1UL;
    info->Ahead = XHCI_FRAME_ID_WINDOW_END;
    info->Behind = XHCI_PIPE_ISO_START_RANGE;
    info->Span = 0;
    info->Flags = RDCU_ISOF_MOVES;
    return RDCU_OK;
}

/* The device layer's members are step 4's and design record 0071's, in
 * xhci_adapt_dev.c, the configuration's selection last (0.23). The log's
 * part, record 0060's step 2c; the isochronous slice, record 0063's step
 * 2x; the one-transfer cancel, record 0065's; the firmware's record,
 * record 0073's. */
/* Work context, serialized with start and stop. The common and scratch
 * runs may have to skip the tail before a 2 GiB boundary. The slabs
 * are the first allocations, all the same size, so at most one can
 * skip a partial slab before that boundary.
 */
static ULONG xhciDmaPages(ULONG bytes)
{
    return (bytes + XHCI_PAGE_SIZE - 1) / XHCI_PAGE_SIZE;
}

static RDCU_STATUS xhciAdaptCtlDmaNeed(RDCU_CTL *ctl, RDCU_DMA_NEED *need)
{
    PXHCI_ADAPT_CTL obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    PXHCI_CORE core = obj->Core;
    ULONG commonPages, scratchPages, slabs, slabPages, configPages;
    ULONG streamBytes, streamPages, streamStagePages, pipePages;

    if (obj->Gone || core->PswGone || core->Hc.RemovedLatch ||
        (obj->Mapped && obj->Started && !obj->Suspended &&
         RdcuSvcRegRead32((volatile void *)core->Hc.ResourceBase,
                        XHCI_CAP_HCSPARAMS2) == 0xFFFFFFFFUL)) {
        return RDCU_E_GONE;
    }
    need->Exact = obj->Started != 0;
    commonPages = xhciDmaPages(need->Exact ? obj->CommonBytes :
        XHCI_HC_BYTES_FOR_SCRATCHPADS(XHCI_MAX_SCRATCHPAD));
    scratchPages = xhciDmaPages(HCD_SCRATCH_BYTES);
    slabs = need->Exact ? core->StageSlabCount + (core->StageCtlVa != NULL) :
                           XHCI_STAGE_POOL_KIB_MAX * 1024UL / XHCI_STAGE_SLAB + 1;
    slabPages = xhciDmaPages(XHCI_STAGE_SLAB);
    configPages = xhciDmaPages(HCD_CONFIG_DMA_BYTES);
    /* One array alignment allowance, the usable streams and the pad ring. */
    streamBytes = XHCI_STREAM_BIG_ALIGN +
        XHCI_STREAM_MAX_ENTRIES * XHCI_STREAM_BIG_RING_TRBS * XHCI_TRB_BYTES;
    streamPages = xhciDmaPages(streamBytes);
    streamStagePages = xhciDmaPages((XHCI_STREAM_MAX_ENTRIES - 1) *
        (XHCI_STAGE_PAGE + HCD_STREAM_XFERS * XHCI_STAGE_SMALL));
    pipePages = xhciDmaPages(XHCI_STAGE_PAGE + HCD_PIPE_XFERS * XHCI_STAGE_SMALL);

    need->Base = 2 * (commonPages + scratchPages) - 1 +
                 slabs * slabPages + (slabs ? slabPages - 1 : 0);
    /* The ordinary device contexts and endpoint rings are carved from
     * Common. Configuration can require its own aligned 64 KiB block.
     * A wide bulk endpoint can also request a stream array and rings.
     */
    need->PerDevice = 2 * configPages - 1;
    need->PerIntPipe = 2 * pipePages - 1;
    need->PerBulkPipe = need->PerIntPipe + (2 * slabPages - 1) +
                       (2 * streamPages - 1) + (2 * streamStagePages - 1);
    need->Align = HCD_CONFIG_DMA_BYTES;
    need->Boundary = XHCI_ADAPT_DMA_BOUNDARY;
    need->Margin = commonPages + scratchPages + slabs * slabPages +
                   configPages + streamPages + streamStagePages + slabPages + pipePages;
    if (obj->Started && core->IsoQueueMs != 0) {
        ULONG isoPages;
        ULONG eventPages;

        /* The full 64 KiB segment, also when this start had to take less.
         * Provision one aligned, 64 KiB-bounded run for each candidate
         * periodic endpoint, with the ring-pad quirk's page. The packet
         * arena uses MemAlloc. */
        isoPages = xhciDmaPages(HcdIsoDeepBytes(HCD_ISO_DEEP_MOST_TRBS, 1));
        eventPages = xhciDmaPages(XHCI_EVENT_RING_ISO_BYTES);
        need->Base += 2UL * eventPages - 1UL;
        /* The contract exposes periodic pipe provisioning as PerIntPipe. */
        need->PerIntPipe += 2UL * isoPages - 1UL;
        need->Margin += isoPages + eventPages;
    }
    return RDCU_OK;
}

const RDCU_CORE RdcuCoreXhci = {
    RDCU_CONTRACT_VERSION, RDCU_PCI_CLASS_XHCI,
    xhciAdaptCtlCreate, xhciAdaptCtlStart, xhciAdaptCtlInterrupt,
    xhciAdaptCtlDelivery, xhciAdaptCtlDeferred, xhciAdaptCtlWork,
    xhciAdaptCtlSuspend, xhciAdaptCtlResume, xhciAdaptCtlStop,
    xhciAdaptCtlHalt, xhciAdaptCtlClose, xhciAdaptCtlRelease,
    xhciAdaptCtlBiosReturn, xhciAdaptCtlDestroy, xhciAdaptCtlShutdown,
    xhciAdaptCtlSnapshot,
    xhciAdaptXferSubmit, xhciAdaptXferCancelRequest, xhciAdaptXferCancel,
    XhciAdaptPipeClose, XhciAdaptPipeReset,
    XhciAdaptDevControl, XhciAdaptDevControlData, XhciAdaptDevInfo,
    XhciAdaptDevPipe0,
    XhciAdaptPipeOpen, XhciAdaptDevSelectAlt, XhciAdaptDevReset,
    XHCI_LOGX_ENTRIES, xhciAdaptLogPart, xhciAdaptLogClear,
    xhciAdaptCtlFrame, xhciAdaptPipeIsoInfo,
    xhciAdaptXferCancelOne,
    XhciAdaptDevSelectConfig,
    xhciAdaptCtlBiosRecord, xhciAdaptCtlDmaNeed,
    XhciAdaptStreamsQuery, XhciAdaptStreamsOpen, XhciAdaptStreamsClose
};

/* Serialized work, no contract lock held (record 0107). */
RDCU_STATUS RdcuXhciPswBind(RDCU_CTL *ctl,
                           RDCU_STATUS (*hook)(void *context, RDCU_U32 phase),
                           void *context)
{
    PXHCI_CORE core;
    PXHCI_ADAPT_CTL obj;

    core = RdcuXhciCore(ctl);
    if (core == NULL) {
        return RDCU_E_PARAM;
    }
    obj = (PXHCI_ADAPT_CTL)(PVOID)ctl;
    if (obj->Started) {
        return RDCU_E_BUSY;
    }
    if (core->PswOwed || core->CommonBufferPinned || obj->HaltKept) {
        return RDCU_E_FAILED;
    }
    if (obj->Mapped || obj->StartUnreleased) {
        return RDCU_E_BUSY;
    }
    if (core->PswGone || obj->Gone || obj->BiosOwed || obj->BiosGiven) {
        return RDCU_E_REFUSED;
    }
    core->PswHook = hook;
    core->PswContext = hook != NULL ? context : NULL;
    return RDCU_OK;
}

/* ---- The xHCI part's handles' records (record 0065; rdcuxhc.h) ------- */

/* Each with the context and the answers rdcuxhc.h states: any context, no
 * lock; a handle of another core's answered RDCU_NULL by its head's table.
 */
struct _XHCI_CORE *RdcuXhciCore(RDCU_CTL *ctl)
{
    if (ctl == RDCU_NULL || RDCU_CTL_CORE(ctl) != &RdcuCoreXhci) {
        return RDCU_NULL;
    }
    return ((PXHCI_ADAPT_CTL)(PVOID)ctl)->Core;
}

struct _HCD_USB_DEVICE *RdcuXhciDev(RDCU_DEV *dev)
{
    if (dev == RDCU_NULL ||
        RDCU_CTL_CORE(RDCU_DEV_CTL(dev)) != &RdcuCoreXhci) {
        return RDCU_NULL;
    }
    return ((PHCD_DEVICE_HOST)(PVOID)dev)->Dev;
}

RDCU_DEV *RdcuXhciDevHandle(struct _HCD_USB_DEVICE *dev)
{
    if (dev == NULL) {
        return RDCU_NULL;
    }
    return (RDCU_DEV *)(PVOID)dev->Host;
}

struct _HCD_PIPE *RdcuXhciPipe(RDCU_PIPE *pipe)
{
    if (pipe == RDCU_NULL ||
        RDCU_CTL_CORE(RDCU_PIPE_CTL(pipe)) != &RdcuCoreXhci) {
        return RDCU_NULL;
    }
    return ((PHCD_PIPE_HOST)(PVOID)pipe)->Pipe;
}

RDCU_PIPE *RdcuXhciPipeHandle(struct _HCD_PIPE *pipe)
{
    if (pipe == NULL) {
        return RDCU_NULL;
    }
    return (RDCU_PIPE *)(PVOID)pipe->Host;
}

/* Start/work, no lock held. Configure takes and releases the controller lock. */
void RdcuXhciSuspConfigure(RDCU_CTL *ctl, RDCU_U32 found, RDCU_U32 value,
                           RDCU_BOOL hostReady)
{
    XhciSuspConfigure(RdcuXhciCore(ctl), found, value, hostReady);
}

/* ---- Way 1: the contract's services (record 0061, section 5) --------- */

/* The pool, the work wake and the serial hold are the core's own calls of
 * the contract's services since record 0050's pair 6 (record 0061, section
 * 12), and their interim definitions have gone from here. */

/* The tolerance clock in XHCI_TOL_TICK_MS ticks: the core's own word, as
 * rdc-usb-windows reads it; 0 for a host with no live controller.
 * Context: any. */
ULONG HcdTolNow(struct _HCD_CONTROLLER *hc)
{
    PXHCI_ADAPT_CTL obj;

    obj = XhciAdaptFind(hc);
    if (obj == NULL) {
        return 0;
    }
    return *(volatile ULONG *)&obj->Core->Hc.Tol.Clock;
}

/* The fine count, low and high words. Context: any. */
VOID HcdTscRead(PULONG lo, PULONG hi)
{
    RDCU_U32 l;
    RDCU_U32 h;
    RDCU_U32 cpu;

    RdcuSvcClockFine(&l, &h, &cpu);
    *lo = (ULONG)l;
    *hi = (ULONG)h;
}

/* One time-stamp with its processor; all zero is "not stamped", so a
 * count of zero is taken as one later, as rdc-usb-windows's does.
 * Context: any. */
VOID HcdTscStamp(PXHCI_XSTAT_STAMP s)
{
    RDCU_U32 l;
    RDCU_U32 h;
    RDCU_U32 cpu;

    RdcuSvcClockFine(&l, &h, &cpu);
    s->Lo = (ULONG)l;
    s->Hi = (ULONG)h;
    s->Cpu = (ULONG)cpu;
    if (s->Lo == 0 && s->Hi == 0) {
        s->Lo = 1;
    }
}

/* Work context, with no contract lock. The stop halt reserves the
 * full delay even if the host's stop word cancels sleep. */
VOID HcdSvcWaitMs(PXHCI_EXTENSION ext, ULONG milliseconds)
{
    RDCU_HOST *host = (RDCU_HOST *)XhciCoreFromExt(ext)->Host;
    unsigned int piece;

    if (RdcuSvcSleep(host, (RDCU_U32)milliseconds) == RDCU_WAIT_CANCELLED &&
        ext->StopHaltWait == XHCI_STOP_HALT_ACTIVE) {
        while (milliseconds != 0) {
            for (piece = 0; piece < 10; piece++)
                RdcuSvcStall(100);
            milliseconds--;
        }
    }
}


/*
 * The presentation upcalls (record 0050, section 5, pair 6), the device
 * given as its handle, its host part. The create's status crosses as a
 * kit's would: a success is not negative. HcdDevicePdoExists asks whether
 * the withdrawal named by the ticket still holds its port, the inverse of
 * RdcuSvcDevAbsentDone for the same ticket; no ticket, 0. A refunction's
 * answer, which the core does not read, is 1 for a success. Context: work.
 *
 * The core's presence word and group (record 0061, step 5; question 1343)
 * are written here, as rdc-usb-windows's host writes them beside its PDOs:
 * a presentation the host took (RDCU_OK) sets Presented and gives PdoGroup
 * the presentation's generation, never 0, which names this presentation
 * to the core's cycles (hcdCycleOwns) and no later one; a refused one
 * leaves both. The withdrawal clears Presented before the host is told and
 * keeps PdoGroup, as that host does; a device the host was never given (or
 * already withdrawn: the teardown reports a device at its freeze and again
 * as it goes, xhci_enumctl.c's hcdReportGone and hcdDeviceGo) is not told
 * absent, and the answer is 0, nothing to wait for (question 1344), as the
 * shared layer's UsbDlDetach does and that host's HcdDevicePdoGone answers
 * for a device with no PDO.
 */
LONG HcdDevicePdoCreate(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev)
{
    RDCU_STATUS st;

    XhciAdaptDevPresenting(dev);
    /* Design record 0071, section 3.1: a host that does not select its
     * devices' configurations is given each configured, or nothing. */
    st = XhciAdaptDevConfigure(dev);
    if (st != RDCU_OK) {
        return (LONG)st;
    }
    st = RdcuSvcDevPresent((RDCU_HOST *)(PVOID)hc,
                           (RDCU_DEV *)(PVOID)dev->Host);
    if (st == RDCU_OK) {
        dev->PdoGroup = dev->Host->Generation;
        dev->Presented = 1;
        /* Record 0123: a streams open inside the upcall whose command was
         * aborted marked a device not yet published, which nothing cycles
         * afterwards. Now it is published. */
        if (HCD_DEV_FROZEN(dev) && dev->Hub == NULL && !dev->AloneCycled) {
            HcdCfgCycleAlone(((PXHCI_ADAPT_CTL)(PVOID)dev->Host->Head.Ctl)->Core,
                             dev);
        }
    }
    return (LONG)st;
}

/* A device the adapter already told absent inside a reset or a cycle
 * (design record 0071, section 3.5; question 1454) is told nothing more:
 * its presence word cleared and the ticket that absence gave answered
 * once, 0 after. */
ULONG HcdDevicePdoGone(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev)
{
    ULONG ticket;

    if (dev == NULL) {
        return 0;
    }
    XhciAdaptDevAbsenting(dev);
    if (dev->Presented == 0) {
        return 0;
    }
    dev->Presented = 0;
    if (dev->Host->AbsentTold) {
        ticket = dev->Host->AbsentTicket;
        dev->Host->AbsentTicket = 0;
        return ticket;
    }
    return (ULONG)RdcuSvcDevAbsent((RDCU_HOST *)(PVOID)hc,
                                   (RDCU_DEV *)(PVOID)dev->Host);
}

ULONG HcdDevicePdoExists(struct _HCD_CONTROLLER *hc, ULONG serial)
{
    if (serial == 0) {
        return 0;
    }
    return RdcuSvcDevAbsentDone((RDCU_HOST *)(PVOID)hc, (RDCU_U32)serial)
               ? 0UL
               : 1UL;
}

ULONG HcdDevicePdoRepresentFunctions(struct _HCD_CONTROLLER *hc,
                                     PHCD_USB_DEVICE dev)
{
    return RdcuSvcDevRefunction((RDCU_HOST *)(PVOID)hc,
                                (RDCU_DEV *)(PVOID)dev->Host) == RDCU_OK
               ? 1UL
               : 0UL;
}

/* The dormant keep: the host keeps dormant those of the devices it
 * presents for this controller that it chooses to (rdc-usb-windows
 * chooses by its PDO groups' state) and lets go of their handles. The core
 * calls it from its drop at a stop (HcdEnumDrop), which then tells every
 * device still presented absent (hcdDropAll, through HcdDevicePdoGone),
 * as at any drop: the host answers 0 for a device it kept, so its port is
 * left with nothing to wait for, and withdraws one it did not keep, whose
 * port waits for that withdrawal's ticket across the restart. So the
 * presence word is not touched here: the core does not know which devices
 * the host kept, and a word cleared on one it did not keep would leave it
 * never told absent (contract 0.21; record 0065, section 7, question 1414,
 * which replaces record 0061's question 1347). Context: work, the work
 * entry not running. */
VOID HcdDevicePdoDormantAll(struct _HCD_CONTROLLER *hc)
{
    RdcuSvcDevDormantAll((RDCU_HOST *)(PVOID)hc);
}

/* ---- Way 2: the host parts and their heads --------------------------- */

/* A pipe of `records` records with its host parts after the records,
 * every record free, as rdc-usb-windows's HcdIoPipeInitCount lays it out:
 * the core zeroed the whole allocation first. The pipe's head names the
 * device's controller. Context: work, before the pipe is used. */
static VOID xhciAdaptPipeInit(PHCD_PIPE pipe, PHCD_USB_DEVICE dev,
                              ULONG records, PHCD_XFER_HOST hosts)
{
    PHCD_PIPE_HOST ph;
    ULONG i;

    ph = (PHCD_PIPE_HOST)&hosts[records];
    pipe->Signature = XHCI_ADAPT_PIPE_SIGNATURE;
    pipe->Device = dev;
    pipe->Host = ph;
    pipe->XferCount = records;
    XhciXstatClear(&pipe->Empty);
    ph->Head.Ctl = xhciAdaptCtlOf(dev->Controller);
    ph->Pipe = pipe;
    InitializeListHead(&ph->Waiting);
    InitializeListHead(&ph->Outstanding);
    InitializeListHead(&ph->Gated);
    InitializeListHead(&ph->Owed);
    ph->NextSeq = 0;
    ph->Gate = 0;
    ph->HwCount = 0;
    ph->OwedLinked = 0;
    ph->Users = 0;
    ph->SpareBusy = 0;
    RdcuSvcEventInit((RDCU_HOST *)(PVOID)dev->Controller, &ph->Left,
                     RDCU_EVENT_SYNCHRONIZATION);
    InitializeListHead(&pipe->Held);
    for (i = 0; i < records; i++) {
        pipe->Xfers[i].Pipe = pipe;
        pipe->Xfers[i].Host = &hosts[i];
        hosts[i].IsoPackets = NULL;
        hosts[i].IsoUsbd = NULL;
        pipe->Xfers[i].Client = NULL;
        pipe->Xfers[i].State = HCD_XFER_FREE;
        pipe->Xfers[i].Wide = NULL;
        pipe->Xfers[i].Promoted = 0;
        pipe->Xfers[i].RefillQueued = 0;
        pipe->Xfers[i].RefillNext = NULL;
        pipe->Xfers[i].Probe = 0;
        pipe->Xfers[i].StageState = HCD_STAGE_S_NONE;
        pipe->Xfers[i].StageKind = HCD_STAGE_K_NONE;
    }
    pipe->TruncHeld = 0;
    pipe->ReserveSlab = 0xFFFFFFFFUL;
}

/* A device record's host part's bytes: the part, the default pipe's
 * records' host parts and its own. Context: any. */
ULONG HcdDeviceHostBytes(VOID)
{
    return (ULONG)(sizeof(HCD_DEVICE_HOST) +
                   HCD_PIPE_XFERS * sizeof(HCD_XFER_HOST) +
                   sizeof(HCD_PIPE_HOST));
}

/* The device's head and its default pipe, before the record is published:
 * EP0's ring and queue are the record's own. Context: work. */
VOID HcdIoPipeInitEp0(PHCD_USB_DEVICE dev)
{
    PHCD_DEVICE_HOST dh;
    PHCD_PIPE pipe;

    dh = dev->Host;
    dh->Head.Ctl = xhciAdaptCtlOf(dev->Controller);
    dh->Dev = dev;
    pipe = &dev->Ep0Pipe;
    xhciAdaptPipeInit(pipe, dev, HCD_PIPE_XFERS, XHCI_ADAPT_EP0_HOSTS(dev));
    pipe->Dci = 1;
    pipe->EndpointAddress = 0;
    pipe->TransferType = XHCI_PIPE_XFER_CONTROL;
    pipe->Ring = &dev->Ep0;
    pipe->Queue = &dev->Ep0Queue;
}

/* A pipe's host bytes after its records: the records' host parts, the
 * pipe's own and, for an isochronous pipe, each record's packet lists.
 * Context: any. */
ULONG HcdPipeHostBytes(ULONG records, ULONG iso)
{
    ULONG bytes;

    bytes = (ULONG)(records * sizeof(HCD_XFER_HOST) + sizeof(HCD_PIPE_HOST));
    if (iso) {
        bytes += records * XHCI_ADAPT_ISO_LIST_BYTES;
    }
    return bytes;
}

/* A new pipe's host parts set up, after the core has zeroed the pipe with
 * them, and an isochronous pipe's lists after them. Context: work. */
VOID HcdPipeHostInit(PHCD_PIPE pipe, PHCD_USB_DEVICE dev, ULONG records,
                     ULONG iso)
{
    PHCD_XFER_HOST hosts;
    PUCHAR lists;
    ULONG i;

    hosts = (PHCD_XFER_HOST)((PUCHAR)pipe + XhciPipeRecordBytes(records));
    xhciAdaptPipeInit(pipe, dev, records, hosts);
    if (!iso) {
        return;
    }
    lists = (PUCHAR)(pipe->Host + 1);
    for (i = 0; i < records; i++) {
        hosts[i].IsoPackets =
            (RDCU_ISO_PACKET *)(lists + i * XHCI_ADAPT_ISO_LIST_BYTES);
        hosts[i].IsoUsbd =
            (PULONG)(lists + i * XHCI_ADAPT_ISO_LIST_BYTES +
                     XHCI_XFER_MAX_ISO_PAGE_PACKETS * sizeof(RDCU_ISO_PACKET));
    }
}

/* ---- Way 2: the transfer model (record 0061, section 5; step 2) ------ */

/* The completion pass over the done list, with the adapter's own ends and
 * the kept notices, asked: with queued completions, a deferred run is
 * asked (RdcuSvcKick) or the pass is owed to the gate's owner. The core
 * calls this from work paths too (a fill refused, a drain, a wait).
 * Only the stop's own work context, StopWork set (step 3), runs the gate
 * here. A call after the controller is destroyed asks nothing.
 *
 * For a host that stated RDCU_CAP_PASS_AT_ONCE (design record 0067) the
 * pass runs here at once, in the asking context, as xHCI98's HcdIoDeferred
 * runs it: owed to the deferred run while a kept notice runs or is owed;
 * a deferred run asked instead while a submit or a request cancel of the
 * controller runs (Submitting), so no callback runs inside their call
 * chain; and after RdcuCtlClose, in the release's own work context, let in
 * whatever is owed (xhciAdaptPassEnter). Context: deferred or work; no
 * lock held. */
VOID HcdIoDeferred(struct _HCD_CONTROLLER *hc)
{
    PXHCI_ADAPT_CTL obj;
    XHCI_LOCK_WORD w;
    ULONG closed;

    obj = XhciAdaptFind(hc);
    if (obj == NULL) {
        return;
    }
    if (obj->AtOnce) {
        xhciAdaptLock(obj, &w);
        closed = obj->Closed;
        if (!closed && obj->Submitting != 0) {
            xhciAdaptAskPassLocked(obj);
            xhciAdaptUnlock(obj, w);
            return;
        }
        xhciAdaptUnlock(obj, w);
        if (closed) {
            if (obj->StopWork && xhciAdaptPassEnter(obj, 1)) {
                xhciAdaptPassRun(obj);
            }
            return;
        }
        if (xhciAdaptPassEnter(obj, 0)) {
            xhciAdaptPassRun(obj);
        }
        return;
    }
    if (obj->StopWork) {
        xhciAdaptGateRun(obj);
        return;
    }
    xhciAdaptAskPass(obj);
}

/*
 * The kept queue's end (RdcuKeptEnd), alone at the completion gate: the
 * gate taken by waiting, 1 ms between tries, while a pass holds it, as
 * rdc-usb-windows's waits by a delay; then left as a pass leaves it,
 * running what was owed meanwhile. Never from inside a pass. Context:
 * work; no lock held. May wait.
 */
VOID HcdCtlKeptEnd(struct _HCD_CONTROLLER *hc)
{
    PXHCI_ADAPT_CTL obj;
    XHCI_LOCK_WORD w;

    obj = XhciAdaptFind(hc);
    if (obj == NULL) {
        return;
    }
    if (obj->AtOnce) {
        /* Design record 0067: alone, the passes in waited out; then a pass
         * owed meanwhile made here, the release's own work context. */
        for (;;) {
            xhciAdaptLock(obj, &w);
            if (obj->Passes == 0 && !obj->TellBusy) {
                obj->TellBusy = 1;
                xhciAdaptUnlock(obj, w);
                break;
            }
            xhciAdaptUnlock(obj, w);
            HcdIoWaitTick(hc);
        }
        RdcuKeptEnd(&obj->Core->Kept, obj->Host);
        xhciAdaptLock(obj, &w);
        obj->TellBusy = 0;
        obj->TellOwed = 0;
        xhciAdaptUnlock(obj, w);
        if (xhciAdaptPassEnter(obj, 1)) {
            xhciAdaptPassRun(obj);
        }
        return;
    }
    for (;;) {
        xhciAdaptLock(obj, &w);
        if (!obj->GateRunning) {
            obj->GateRunning = 1;
            xhciAdaptUnlock(obj, w);
            break;
        }
        xhciAdaptUnlock(obj, w);
        HcdIoWaitTick(hc);
    }
    RdcuKeptEnd(&obj->Core->Kept, obj->Host);
    xhciAdaptLock(obj, &w);
    if (obj->GateOwed) {
        obj->GateOwed = 0;
        xhciAdaptUnlock(obj, w);
        xhciAdaptGateHeld(obj);
        return;
    }
    obj->GateRunning = 0;
    xhciAdaptUnlock(obj, w);
}

/*
 * The pass's ending step: nothing to write back (the pass has written
 * Status, Actual and Core[1]) but, for an isochronous transfer whose host
 * named its words (record 0065, question 1362), each packet's exact USBD
 * status copied from the record's list (hcdIsoComplete's), before the
 * release may hand the record to the next request; the transfer's node
 * marked ending, and the owner's callback kept in it while the transfer
 * names the adapter's own (xhciAdaptDone) in its place, so that the copy
 * the core makes next and calls back leads to this node, whatever pass
 * runs beside this one (design record 0067, the pairing). Context:
 * deferred or work; no lock held; inside a pass.
 */
static void xhciAdaptDone(RDCU_XFER *copy);

VOID HcdIoXferEnding(struct _HCD_CONTROLLER *hc, PHCD_XFER x,
                     PHCD_USB_DEVICE dev, LONG status)
{
    PXHCI_ADAPT_CTL obj;
    PXHCI_ADAPT_NODE node;
    XHCI_LOCK_WORD w;
    RDCU_U32 *usbd;
    ULONG i;

    (void)dev;
    (void)status;
    obj = XhciAdaptFind(hc);
    if (obj == NULL) {
        return;
    }
    usbd = xhciAdaptUsbdOf(x->Pipe, x->Client);
    if (usbd != RDCU_NULL && HCD_ISO_DEEP(x->Pipe)) {
        PXHCI_ISO_INDEXED record;
        USHORT slot;

        record = HCD_ISO_RECORD(x);
        for (slot = record->Head, i = 0; slot != XHCI_ISO_SLOT_END;
             slot = record->Slots[slot].Next, i++) {
            usbd[i] = (RDCU_U32)record->Slots[slot].Status;
        }
    } else if (usbd != RDCU_NULL && x->Host != NULL && x->Host->IsoUsbd != NULL) {
        for (i = 0; i < (ULONG)x->Client->PacketCount; i++) {
            usbd[i] = (RDCU_U32)x->Host->IsoUsbd[i];
        }
    }
    node = (PXHCI_ADAPT_NODE)(PVOID)x->Client->Core[XHCI_ADAPT_NODE_WORD];
    xhciAdaptBotEnd(obj, node);
    xhciAdaptLock(obj, &w);
    node->State = XHCI_ADAPT_N_ENDING;
    node->Done = x->Client->Complete;
    x->Client->Complete = xhciAdaptDone;
    xhciAdaptUnlock(obj, w);
}

/*
 * The callback the core calls on its copy of a transfer whose end the pass
 * began (HcdIoXferEnding): the node and the owner's callback read from the
 * copy, the owner's callback put back in the owner's transfer and in the
 * copy before it is called, so that the owner sees its own and may give
 * its storage again from inside; then, its return, the node leaves its
 * pipe's outstanding list (setting the pipe's event for the cancel's wait)
 * and is freed once the lock is let go. Nothing of the owner's transfer is
 * touched after the call. Context: the callback's; no lock held.
 */
static void xhciAdaptDone(RDCU_XFER *copy)
{
    ULONG heap;
    PXHCI_ADAPT_NODE node;
    PXHCI_ADAPT_CTL obj;
    RDCU_XFER_DONE done;
    XHCI_LOCK_WORD w;

    node = (PXHCI_ADAPT_NODE)(PVOID)copy->Core[XHCI_ADAPT_NODE_WORD];
    obj = xhciAdaptPipeObj(node->Ph);
    done = node->Done;
    node->Xfer->Complete = done;
    copy->Complete = done;
    done(copy);
    xhciAdaptLock(obj, &w);
    xhciAdaptLeaveLocked(obj, node);
    heap = xhciAdaptNodeGiveLocked(node);
    xhciAdaptUnlock(obj, w);
    if (heap) {
        RdcuSvcMemFree(node);
    }
}

/*
 * The record's release, its transfer copied by the pass: handed to the
 * pipe's first waiting transfer (1), which it then carries, or freed (0).
 * Nothing is handed on a pipe closing or a device going: their drains take
 * the waiting transfers. As rdc-usb-windows's hcdRecordRelease. Controller
 * lock held.
 */
ULONG HcdIoRecordReleaseLocked(PHCD_PIPE pipe, PHCD_XFER x)
{
    PHCD_PIPE_HOST ph;
    PXHCI_ADAPT_NODE node;
    PLIST_ENTRY entry;

    ph = pipe->Host;
    x->CancelRequested = 0;
    x->CancelStatus = 0;
    x->Mapped = 0;
    /* A detached producer's chain stays in the retired arena through
     * the same fence as the ring. No new request can claim this record. */
    if (HCD_ISO_DEEP(pipe) && !pipe->Closed && !pipe->Device->Gone) {
        HcdIsoSlotsGiveLocked(x);
    }
    if (pipe->Closed || pipe->Device->Gone || IsListEmpty(&ph->Waiting)) {
        x->Client = NULL;
        x->State = HCD_XFER_FREE;
        return 0;
    }
    entry = ph->Waiting.Flink;
    node = CONTAINING_RECORD(entry, XHCI_ADAPT_NODE, Queue);
    if (HCD_ISO_DEEP(pipe)) {
        if (node->Xfer->PacketCount > HCD_ISO_ARENA_OF(pipe)->Free) {
            x->Client = NULL;
            x->State = HCD_XFER_FREE;
            return 0;
        }
        HcdIsoSlotsTakeLocked(x, node->Xfer->PacketCount);
    }
    RemoveEntryList(entry);
    node->State = XHCI_ADAPT_N_RECORD;
    x->Client = node->Xfer;
    x->State = HCD_XFER_MAPPING;
    x->Seq = ++pipe->Seq;
    if (pipe->Iso != NULL) {
        HcdTscStamp(&x->IsoClaim);
        x->IsoWaited = 1;
    }
    return 1;
}

/*
 * After the callback has returned (its node already gone, xhciAdaptDone):
 * a record handed to a waiting transfer is filled and started. Context:
 * deferred or work; no lock held; inside a pass.
 */
VOID HcdIoReleased(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev,
                   PHCD_XFER next)
{
    PXHCI_ADAPT_CTL obj;

    (void)dev;
    obj = XhciAdaptFind(hc);
    if (obj == NULL) {
        return;
    }
    if (next != NULL) {
        xhciAdaptGo(obj, next);
    }
}

/* Whether the pipe still has work of the adapter's: a transfer waiting for
 * a record, any node still listed (a callback that has not returned
 * included: the pass frees the record before it), a hardware part owed,
 * or a cancel running outside the lock. The core's wait before a pipe is
 * freed (HcdIoWaitPipe) waits while this answers 1, so nothing of the
 * adapter's reads a freed pipe. Controller lock held. */
ULONG HcdPipeWaiting(PHCD_PIPE pipe)
{
    PHCD_PIPE_HOST ph;

    ph = pipe->Host;
    return (!IsListEmpty(&ph->Waiting) || !IsListEmpty(&ph->Outstanding) ||
            ph->OwedLinked || ph->Users != 0)
               ? 1UL
               : 0UL;
}

/*
 * Every waiting transfer of the pipe taken onto `out`, for the drain's
 * refusal. On a pipe closed or a device gone, the drain is the pipe's last:
 * the gated transfers go with the waiting ones, and a hardware part a
 * request-form cancel still owes is dropped, its gate count with it, so
 * that nothing waits for a work entry that will not serve a freed pipe. An
 * abort's flush (the pipe open) leaves the gated ones, which came after its
 * cutoff. Controller lock held.
 */
VOID hcdWaitingFlush(PHCD_PIPE pipe, PLIST_ENTRY out)
{
    PHCD_PIPE_HOST ph;
    PXHCI_ADAPT_NODE node;
    PLIST_ENTRY entry;

    ph = pipe->Host;
    while (!IsListEmpty(&ph->Waiting)) {
        entry = RemoveHeadList(&ph->Waiting);
        node = CONTAINING_RECORD(entry, XHCI_ADAPT_NODE, Queue);
        node->State = XHCI_ADAPT_N_FLUSHED;
        InsertTailList(out, entry);
    }
    if (!pipe->Closed && !pipe->Device->Gone) {
        return;
    }
    while (!IsListEmpty(&ph->Gated)) {
        entry = RemoveHeadList(&ph->Gated);
        node = CONTAINING_RECORD(entry, XHCI_ADAPT_NODE, Queue);
        node->State = XHCI_ADAPT_N_FLUSHED;
        InsertTailList(out, entry);
    }
    if (ph->OwedLinked) {
        RemoveEntryList(&ph->Owed);
        ph->OwedLinked = 0;
        ph->Gate = (ph->Gate > ph->HwCount) ? ph->Gate - ph->HwCount : 0;
        ph->HwCount = 0;
    }
}

/* What hcdWaitingFlush took, ended by the adapter with `usbd`, each
 * callback owed to the next pass inside the gate, which the core's caller
 * asks next. A contract host parks nothing, so the containment changes
 * nothing. Context: deferred or work; no lock held. */
VOID hcdWaitingRefuse(PLIST_ENTRY list, PHCD_USB_DEVICE dev, LONG usbd,
                      ULONG contained)
{
    PXHCI_ADAPT_CTL obj;
    PXHCI_ADAPT_NODE node;
    PLIST_ENTRY entry;
    XHCI_LOCK_WORD w;

    (void)contained;
    if (IsListEmpty(list)) {
        return;
    }
    obj = XhciAdaptFind(dev->Controller);
    if (obj == NULL) {
        return;
    }
    xhciAdaptLock(obj, &w);
    while (!IsListEmpty(list)) {
        entry = RemoveHeadList(list);
        node = CONTAINING_RECORD(entry, XHCI_ADAPT_NODE, Queue);
        xhciAdaptEndLocked(obj, node, usbd);
    }
    xhciAdaptUnlock(obj, w);
}

/* The adapter's queues of one pipe, its streams' with it, taken by the
 * drain's flush. Controller lock held. */
static VOID xhciAdaptFlushEndpointLocked(PHCD_PIPE pipe, PLIST_ENTRY out)
{
    PHCD_PIPE p;
    ULONG id;

    hcdWaitingFlush(pipe, out);
    for (id = 1; (p = hcdStreamAt(pipe, id)) != NULL; id++) {
        hcdWaitingFlush(p, out);
    }
}

/*
 * A going device kept by an unproven halt (HcdIoDeviceDrain, which holds
 * its records instead of draining them): the transfers no record carries,
 * waiting or gated on any of its pipes, hold nothing the controller can
 * reach, so they are ended DEVICE_GONE here, each once, and a hardware
 * part a request-form cancel still owes is dropped; the records, their
 * rings and their held transfers are left as the hold left them. A
 * Windows unproven stop flushes the configuration queue after the
 * controller's stop returns. The device's Gone is
 * set by the drain first, so each pipe's flush is its last. Context:
 * work; no lock held.
 */
VOID HcdCfgFailDevice(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev)
{
    PXHCI_ADAPT_CTL obj;
    LIST_ENTRY out;
    PLIST_ENTRY e;
    XHCI_LOCK_WORD w;
    ULONG dci;
    ULONG count;

    obj = XhciAdaptFind(hc);
    if (obj == NULL) {
        return;
    }
    InitializeListHead(&out);
    xhciAdaptLock(obj, &w);
    xhciAdaptFlushEndpointLocked(&dev->Ep0Pipe, &out);
    for (dci = 2; dci < 32; dci++) {
        if (dev->Pipes[dci] != NULL) {
            xhciAdaptFlushEndpointLocked(dev->Pipes[dci], &out);
        }
    }
    xhciAdaptUnlock(obj, w);
    if (IsListEmpty(&out)) {
        return;
    }
    /* the transfers so ended, counted in a note, as xHCI98's own failure
       of a kept device counted its (design record 0072, section 8,
       question 1472) */
    count = 0;
    for (e = out.Flink; e != &out; e = e->Flink) {
        count++;
    }
    XhciLogNote(&obj->Core->Hc, "cfg.stranded", count);
    hcdWaitingRefuse(&out, dev, HCD_USBD_DEVICE_GONE, 0);
    HcdIoDeferred(hc);
}

/* No request of a contract host has a cancel routine of its own: the
 * adapter's cancel runs inside its callers. Context: any. */
ULONG HcdIoCancelsRunning(struct _HCD_CONTROLLER *hc)
{
    (void)hc;
    return 0;
}

/* A poll for another owner's progress must yield even during cancellation.
 * Context: work; no lock held. */
VOID HcdIoWaitTick(struct _HCD_CONTROLLER *hc)
{
    RDCU_HOST *host;

    host = (RDCU_HOST *)(PVOID)hc;
    if (RdcuSvcSleep(host, 1) == RDCU_WAIT_CANCELLED) {
        HcdSuspDelay(host, 1);
    }
}

/* A contract host parks no request on a child: nothing to release.
 * Context: work; no lock held. */
ULONG HcdIoParkCloseAll(struct _HCD_CONTROLLER *hc)
{
    (void)hc;
    return 0;
}

/* A device going: its records drained and its references waited out by
 * the core; a contract host keeps no record of its own for a device.
 * Returns 0 when the drain keeps the device. Context: work; no lock
 * held. */
ULONG HcdIoDeviceGone(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev)
{
    PXHCI_ADAPT_CTL obj;

    obj = XhciAdaptFind(hc);
    if (obj == NULL) {
        return 1;
    }
    return XhciXferDeviceGone(obj->Core, dev);
}

/* The chunk's map registers given back: a contract host's transfer named
 * its own device addresses and mapped none; a record of no bytes mapped
 * none either. Context: deferred or work; no lock held. */
VOID HcdDmaUnmap(struct _HCD_CONTROLLER *hc, PHCD_XFER x)
{
    (void)hc;
    (void)x;
}

/* A chunk to the host's map: never reached on a contract host, whose
 * transfers name Pages or DevAddr (the submit refuses a transfer with
 * bytes and neither), so answered as a map that failed. Context: deferred
 * or work; no lock held. */
VOID HcdDmaMapQueue(struct _HCD_CONTROLLER *hc, PHCD_XFER x)
{
    PXHCI_ADAPT_CTL obj;

    obj = XhciAdaptFind(hc);
    if (obj == NULL) {
        return;
    }
    x->Status = HCD_USBD_INTERNAL_HC_ERROR;
    HcdIoMapped(obj->Core, x, 0);
}

/* ---- Step 3, way 1: the failure's notice and configuration space ----- */

/* The failure transition the core has made, told to the host, which wakes
 * its work entry (rdcuhost.h, RdcuSvcReportFailed), as rdc-usb-windows's
 * wakes its thread: the core's reason and its place, the record's root
 * port as the contract's Port. Context: any; the controller lock not
 * held. */
VOID HcdSvcReportFailed(PVOID host, ULONG reason,
                        const XHCI_RESET_REC *place)
{
    RDCU_FAIL_PLACE p;

    if (place == NULL) {
        RdcuSvcReportFailed((RDCU_HOST *)host, (RDCU_U32)reason,
                            (const RDCU_FAIL_PLACE *)RDCU_NULL);
        return;
    }
    p.Extra = (RDCU_U32)place->Extra;
    p.Slot = (RDCU_U32)place->Slot;
    p.Port = (RDCU_U32)place->RootPort;
    p.Route = (RDCU_U32)place->Route;
    p.VidPid = (RDCU_U32)place->VidPid;
    RdcuSvcReportFailed((RDCU_HOST *)host, (RDCU_U32)reason, &p);
}

/* The controller's configuration space, by offset: a success only when the
 * whole length moved, as the core's callers take a short transfer for a
 * failure (the bus driver's IRP answers a status alone). Context: work. May
 * wait. */
MPSTATUS HcdSvcConfigSpace(PXHCI_EXTENSION ext, BOOLEAN read, PVOID buffer,
                           ULONG offset, ULONG length)
{
    RDCU_HOST *host;
    RDCU_STATUS status;
    RDCU_U32 moved;

    host = (RDCU_HOST *)XhciCoreFromExt(ext)->Host;
    moved = 0;
    if (read) {
        status = RdcuSvcPciRead(host, (RDCU_U32)offset, buffer,
                                (RDCU_U32)length, &moved);
    } else {
        status = RdcuSvcPciWrite(host, (RDCU_U32)offset, buffer,
                                 (RDCU_U32)length, &moved);
    }
    return (status == RDCU_OK && moved == (RDCU_U32)length)
               ? MP_STATUS_SUCCESS
               : MP_STATUS_FAILURE;
}

/* ---- Step 3, way 3: the lifecycle's host steps ----------------------- */

/* The resource mask XhciInitController holds a start to, as the bus driver
 * gives it: the memory window and, unless the delivery is polled, the
 * interrupt (the start clears that bit for RDCU_IRQ_NONE). */
ULONG XhciResourcesRequired = USBPORT_RESOURCES_MEMORY |
                              USBPORT_RESOURCES_INTERRUPT;

/* Powered: the host runs the work entry, the start and the stop inside its
 * power gate, so a live controller is powered here but from a suspend that
 * answered RDCU_OK to its resume (step 3's second part), as the bus
 * driver's reads its D0 and its suspend in D0. Present: not told
 * gone by the stop or by the cancel word (the work entry reads it). Started:
 * from a start that answered RDCU_OK to its stop. The window: given by the
 * start, until the release. Each 0 for a host with no live controller.
 * Context: any; the controller lock held or not. */
ULONG HcdCtlPowered(struct _HCD_CONTROLLER *hc)
{
    PXHCI_ADAPT_CTL obj;

    obj = XhciAdaptFind(hc);
    return (obj != NULL && !obj->Suspended) ? 1UL : 0UL;
}

ULONG HcdCtlPresent(struct _HCD_CONTROLLER *hc)
{
    PXHCI_ADAPT_CTL obj;

    obj = XhciAdaptFind(hc);
    return (obj != NULL && !obj->Gone) ? 1UL : 0UL;
}

ULONG HcdCtlStarted(struct _HCD_CONTROLLER *hc)
{
    PXHCI_ADAPT_CTL obj;

    obj = XhciAdaptFind(hc);
    return (obj != NULL && obj->Started) ? 1UL : 0UL;
}

ULONG HcdCtlWindowsMapped(struct _HCD_CONTROLLER *hc)
{
    PXHCI_ADAPT_CTL obj;

    obj = XhciAdaptFind(hc);
    return (obj != NULL && obj->Mapped) ? 1UL : 0UL;
}

/* The drain's admission, the backstop's and the command path's, as the bus
 * driver's hcdDrainAdmitted: a good, initialized, unfailed controller,
 * powered, not suspended, not closed, its event ring made. Context: any
 * the controller lock is taken in; the controller lock held. */
ULONG HcdCtlDrainAdmitted(struct _HCD_CONTROLLER *hc)
{
    PXHCI_ADAPT_CTL obj;
    PXHCI_EXTENSION ext;

    obj = XhciAdaptFind(hc);
    if (obj == NULL) {
        return 0;
    }
    ext = &obj->Core->Hc;
    return (ext->HcInfoStatus == XHCI_HC_OK &&
            (ext->Flags & XHCI_EXT_FLAG_INITIALIZED) != 0 &&
            (ext->Flags & XHCI_EXT_FLAG_SUSPENDED) == 0 &&
            !ext->ControllerFailed && HcdCtlPowered(hc) &&
            !obj->Core->CtlClosed && ext->EventRing.Base != NULL)
               ? 1UL
               : 0UL;
}

/* A drain asked, under that admission, only when an event stands at the
 * dequeue: a deferred run (RdcuSvcKick), where the bus driver queues its
 * ISR's DPC. Returns whether one was asked. Context: work; no lock held. */
ULONG HcdDrainPending(struct _HCD_CONTROLLER *hc)
{
    PXHCI_ADAPT_CTL obj;
    XHCI_LOCK_WORD w;
    ULONG queue;

    obj = XhciAdaptFind(hc);
    if (obj == NULL) {
        return 0;
    }
    xhciAdaptLock(obj, &w);
    queue = (HcdCtlDrainAdmitted(hc) &&
             XhciEventRingPending(&obj->Core->Hc.EventRing))
                ? 1UL
                : 0UL;
    xhciAdaptUnlock(obj, w);
    if (queue) {
        RdcuSvcKick(obj->Host);
    }
    return queue;
}

/* The command path's drain (the engine met busy with an earlier command
 * whose completion came with no interrupt): the same; the bus driver's
 * count of them is its own. Context: work; no lock held. */
ULONG HcdCommandDrain(struct _HCD_CONTROLLER *hc)
{
    return HcdDrainPending(hc);
}

/* The timer table's lock (gap T1; question 1198): the contract's timer
 * lock, innermost, taken by an arm, a cancel and the table's run. The
 * host handle is the table's (XhciTimersOpen's host). Context: deferred,
 * work; alone or inside the controller, poll or staging lock. */
RDCU_TOKEN HcdTimerLock(PVOID host)
{
    return RdcuSvcTimerLock((RDCU_HOST *)host);
}

VOID HcdTimerUnlock(PVOID host, RDCU_TOKEN token)
{
    RdcuSvcTimerUnlock((RDCU_HOST *)host, token);
}

/* The containment's proof for an invalidation no halt has proven: the
 * core's own (XhciCtlProof), as the bus driver wraps it, so that a read of
 * all ones is still no proof. Context: work; no lock held. */
ULONG HcdCtlProveDmaStopped(PXHCI_EXTENSION ext)
{
    return XhciCtlProof(XhciCoreFromExt(ext)) != XHCI_TOL_PROOF_NONE ? 1UL
                                                                     : 0UL;
}

/* The start's blocks given back after the core's release, unless the core
 * pinned them (HcdSvcDmaNotStopped, which told the host RdcuSvcDmaKeep):
 * then they stay, the host keeping every block of the controller for the
 * run. Context: work; no lock held. */
VOID HcdDmaClose(struct _HCD_CONTROLLER *hc)
{
    PXHCI_ADAPT_CTL obj;
    PXHCI_CORE core;

    obj = XhciAdaptFind(hc);
    if (obj == NULL) {
        return;
    }
    core = obj->Core;
    if (!core->CommonBufferPinned) {
        if (core->IsoEventVa != NULL) {
            RdcuSvcDmaFree(obj->Host, core->IsoEventVa,
                           core->IsoEventTrbs * XHCI_TRB_BYTES);
        }
        if (core->ConfigDmaVa != NULL) {
            RdcuSvcDmaFree(obj->Host, core->ConfigDmaVa, HCD_CONFIG_DMA_BYTES);
        }
        if (core->ScratchVa != NULL) {
            RdcuSvcDmaFree(obj->Host, core->ScratchVa, HCD_SCRATCH_BYTES);
        }
        if (obj->Common != NULL) {
            RdcuSvcDmaFree(obj->Host, obj->Common, obj->CommonBytes);
        }
    }
    if ((core->IsoQueueMs != 0 || core->IsoQueueFallback) &&
        !core->CommonBufferPinned) {
        HcdCfgIsoReap(core, 1);
    }
    core->IsoEventVa = NULL;
    core->IsoEventPa = 0;
    core->IsoEventTrbs = 0;
    core->IsoEventTried = 0;
    /* Pinned or not: the next start resets the controller and programs a new
     * event ring, so no event of a pipe counted here can reach it. */
    if (core->IsoWideRings || core->IsoQueueMs != 0) {
        core->IsoCapOut = 0;
        core->IsoOptionalOut = 0;
        core->IsoOptionalPending = 0;
        core->IsoWideCapOut = 0;
        core->IsoCreditsPending = 0;
        core->IsoWideCreditsPending = 0;
    }
    core->IsoQueueFallback = 0;
    core->ConfigDmaVa = NULL;
    core->ConfigDmaPa = 0;
    core->ScratchVa = NULL;
    core->ScratchPa = 0;
    obj->Common = NULL;
    obj->CommonPa = 0;
    obj->CommonBytes = 0;
}

/* ==== Step 3, its second part (record 0061, "Step 3 as built: its second
 * part") ============================================================= */

/* ---- The power entries (questions 1280 and 1281) ----------------------- */

/*
 * RdcuCtlSuspend's core part, the controller's half of rdc-usb-windows's
 * device power IRP to a lower state (its HcdControllerPower and
 * hcdSuspendSettled): the poller's service revoked and an owed retirement
 * of a moved line contained, before the controller is suspended; under
 * the controller lock, selective suspend's epoch moved, the resume's phase
 * PENDING from here to the resume's end, and the retry's clean run broken;
 * the suspend's quirk with the host's verdict (the AMD bit, before the
 * halt); then the core's suspend (XhciSuspendController: the interrupts
 * masked, the halt, the Save State). From its return the controller reads
 * not powered (HcdCtlPowered), and the work entry serves it unpowered.
 * Answers RDCU_E_GONE for a controller told gone, RDCU_E_BUSY for one not
 * started or already suspended, nothing touched; else RDCU_OK. Context:
 * work; no other work entry of the controller running. May wait.
 */
static RDCU_STATUS xhciAdaptPowerSuspend(PXHCI_ADAPT_CTL obj)
{
    PXHCI_CORE core;
    XHCI_LOCK_WORD w;

    core = obj->Core;
    if (obj->Gone) {
        return RDCU_E_GONE;
    }
    if (!obj->Started || obj->Suspended) {
        return RDCU_E_BUSY;
    }
    xhciAdaptLock(obj, &w);
    XhciTickBarLocked(core);
    xhciAdaptUnlock(obj, w);
    XhciBotCaptureSleep(core);
    HcdPollRevoke(core);
    (VOID)HcdPollContain(core);
    xhciAdaptLock(obj, &w);
    XhciSuspControllerDownLocked(obj->Core);
    core->ResumePhase = XHCI_RETRY_RESUME_PENDING;
    HcdRetryPowerLocked(&core->Hc, 1);
    xhciAdaptUnlock(obj, w);
    HcdQuirkSuspendRun(core);
    XhciSuspendController(&core->Hc);
    obj->Suspended = 1;
    if (!core->QuirkPowerOwned) core->QuirkPowerAllowed = 0;
    return RDCU_OK;
}

/* Context: powered work, power gate held; no lock held on entry.
 * Save CSC before port work can acknowledge it. A probe interrupted
 * mid-command also needs a departure, even on an unchanged port. */
static ULONG xhciAdaptResumePorts(PXHCI_ADAPT_CTL obj, ULONG restored)
{
    PXHCI_CORE core;
    PHCD_PORT p;
    PHCD_USB_DEVICE dev;
    XHCI_LOCK_WORD w;
    ULONG i;
    ULONG dci;
    ULONG portsc;
    ULONG pending;

    core = obj->Core;
    pending = 0;
    for (i = 0; i < XHCI_MAX_ROOT_PORTS; i++) {
        p = &core->Ports[i];
        dev = p->Device;
        if (dev == NULL) {
            p->ResumeDevice = NULL;
            continue;
        }
        if (p->ResumeDevice == dev && p->ResumeConnectGen == p->ConnectGen &&
            p->ResumeMarkGen == core->MarkGen && dev->ResumePortFence) {
            pending = 1;
            continue;
        }
        portsc = 0;
        if (restored && core->ResumeKeepOn &&
            XhciPortIsManaged(&core->Hc.PortMap, p->PortId)) {
            portsc = XhciReadPortsc(&core->Hc, p->PortId);
        }
        p->ResumeDevice = NULL;
        p->ResumeCsc = portsc != 0xFFFFFFFFUL && (portsc & XHCI_PORTSC_CSC);
        if (!p->ResumeCsc && !dev->BotProbeFault) {
            XhciBotFinishSleep(core, dev);
            continue;
        }
        xhciAdaptLock(obj, &w);
        p->ResumeDevice = dev;
        p->ResumeConnectGen = p->ConnectGen;
        p->ResumeMarkGen = core->MarkGen;
        dev->ResumePortFence = 1;
        HcdIoPipePauseLocked(&dev->Ep0Pipe);
        for (dci = 2; dci < 32; dci++) {
            if (dev->Pipes[dci] != NULL) {
                HcdIoPipePauseLocked(dev->Pipes[dci]);
            }
        }
        xhciAdaptUnlock(obj, w);
        pending = 1;
    }
    return pending;
}

/* Exclusive resume work, without a contract lock. The stop keeps or
 * retires DMA and restores routing with the same proof as an unload. */
static RDCU_STATUS xhciAdaptPswResumeFailed(PXHCI_ADAPT_CTL obj)
{
    RDCU_BOOL proven;

    proven = xhciAdaptCtlStop((RDCU_CTL *)(PVOID)obj, obj->Gone);
    if (proven) {
        obj->Suspended = 0;
    }
    return proven ? RDCU_E_LOST : RDCU_E_FAILED;
}

/*
 * RdcuCtlResume's core part, the controller's half of the bus driver's D0
 * (its hcdD0Finish and hcdResume): the shutdown's latch cleared, the
 * tolerance's start generation advanced and the retry's clean run broken;
 * then, unless the controller stands at a terminal a resume would clear
 * (XhciTolResumeRefused, mode 4's loss the host's HcdCtlMsg4Lost, which a
 * host with no mode 4 answers 0; design record 0068), the resume: the phase
 * PENDING, the invalidation the resume's reinitialization raises marked,
 * the core's resume (XhciResumeController: a Restore State, or a
 * reinitialization). A resume that failed ends FAILED and is the core's
 * own recovery's (XhciCtlResumeFailed: the controller declared failed, a
 * recovery asked, the host told through RdcuSvcReportFailed, which wakes
 * its work entry). One that succeeded settles the run of failed
 * recoveries, the left command's debt after a Restore State, and the
 * resume keep: a reinitialization leaves the devices to the work entry's
 * next pass, which keeps or drops them and ends the phase, the resume not
 * waiting for it (question 1281); otherwise the phase ends RUNNING here;
 * then the resumed quirks. Last, powered again, the poller's grant (its own
 * admission refuses a failed controller) and the work entry woken.
 * Answers RDCU_E_BUSY for a controller not suspended, RDCU_E_GONE for one
 * told gone, nothing touched; else RDCU_OK, a resume that failed into the
 * core's recovery and a terminal not resumed included (question 1281).
 * With a routing binding, a failed resume instead tears down and reports
 * LOST for a proved stop or FAILED for an unproved stop (record 0106).
 * Context: work; no other work entry of the controller running. May wait.
 */
static RDCU_STATUS xhciAdaptPowerResume(PXHCI_ADAPT_CTL obj)
{
    PXHCI_CORE core;
    PXHCI_EXTENSION ext;
    XHCI_LOCK_WORD w;
    ULONG terminal;
    ULONG restores;
    ULONG reinits;
    ULONG failures;
    RDCU_STATUS status;

    core = obj->Core;
    ext = &core->Hc;
    if (!obj->Suspended) {
        return RDCU_E_BUSY;
    }
    if (obj->Gone || core->PswGone) {
        return RDCU_E_GONE;
    }
    if (core->PswHook != NULL && (core->ShutLatched || core->PswStopSeen)) {
        return xhciAdaptPswResumeFailed(obj);
    }
    if (!core->QuirkPowerOwned) core->QuirkPowerAllowed = 1;
    xhciAdaptLock(obj, &w);
    core->ShutLatched = 0;
    xhciAdaptUnlock(obj, w);
    core->TolStartGen++;
    xhciAdaptLock(obj, &w);
    HcdRetryPowerLocked(ext, 0);
    xhciAdaptUnlock(obj, w);
    terminal = XhciTolTerminalEx(ext->ControllerFailed, ext->Tol.Unreadable,
                                 ext->Tol.Window.Refused,
                                 ext->RecoveryFailuresConsecutive,
                                 XHCI_RECOVERY_MAX_ATTEMPTS,
                                 HcdCtlMsg4Lost((struct _HCD_CONTROLLER *)(PVOID)
                                                    obj->Host)
                                     ? 1UL
                                     : 0UL);
    if (XhciTolResumeRefused(terminal)) {
        /* Not resumed: a reinitialization would clear the failure latch,
         * and each terminal holds until a stop and a start (the retry's
         * tries, which may take a latched controller to D0, are a feature
         * off here). */
        XhciLogNote(ext, "resume.terminal", terminal);
        if (core->PswHook != NULL) {
            return xhciAdaptPswResumeFailed(obj);
        }
    } else {
        if (core->PswOwed) {
            /* A suspend can report success without stopping the xHC.
             * Check the powered controller before changing its routing. */
            if (!XhciTolHaltProven(XhciReadOp(ext, XHCI_OP_USBSTS))) {
                XhciLogNote(ext, "psw.resume.unhalted", 1);
                return xhciAdaptPswResumeFailed(obj);
            }
            status = core->PswHook(core->PswContext, XHCI_PSW_REAPPLY);
            XhciLogNote(ext, "psw.reapply", (ULONG)status);
            if (status == RDCU_E_GONE) {
                core->PswOwed = 0;
                core->PswGone = 1;
                xhciAdaptLock(obj, &w);
                xhciAdaptGoneLocked(obj);
                xhciAdaptUnlock(obj, w);
            }
            if (status != RDCU_OK) {
                return xhciAdaptPswResumeFailed(obj);
            }
        }
        restores = ext->Quirk.Restores;
        reinits = ext->ResumeReinits;
        xhciAdaptLock(obj, &w);
        core->ResumePhase = XHCI_RETRY_RESUME_PENDING;
        xhciAdaptUnlock(obj, w);
        core->ResumeInvalidating = 1;
        core->ResumeSlotsInvalidated = 0;
        core->ResumeKeepReady = 0;
        core->ResumePortReady = 0;
        /* A D3hot to D0 transition can reset PCI Command. Carry this
         * start's grant into either resume path, which proves the halt. */
        if ((obj->StartCaps & RDCU_CAP_XHCI_RESTORE_BME) != 0) {
            ext->BusMasterCleared = 1;
            XhciLogNote(ext, "bme.resume.granted", 1);
        }
        if (XhciResumeController(ext) != MP_STATUS_SUCCESS) {
            core->ResumeInvalidating = 0;
            if (core->PswHook != NULL) {
                return xhciAdaptPswResumeFailed(obj);
            }
            core->QuirkPowerAllowed = 0;
            xhciAdaptLock(obj, &w);
            core->ResumePhase = XHCI_RETRY_RESUME_FAILED;
            core->MarkGen++;
            xhciAdaptUnlock(obj, w);
            XhciCtlResumeFailed(core);
        } else {
            core->ResumeInvalidating = 0;
            xhciAdaptLock(obj, &w);
            failures = ext->RecoveryFailuresConsecutive;
            ext->RecoveryFailuresConsecutive = XhciTolResumeFailures(
                failures, (ext->ResumeReinits != reinits) ? 1UL : 0UL);
            if (ext->RecoveryFailuresConsecutive != failures) {
                XhciLogNoteLocked(ext, "ctrl.run.resumed", failures);
            }
            xhciAdaptUnlock(obj, w);
            if (!core->ResumeSlotsInvalidated &&
                ext->Quirk.Restores != restores) {
                HcdEnumLeftRestored(core);
            }
            core->ResumeKeepReady = core->ResumeSlotsInvalidated;
            if (!core->ResumeKeepReady) {
                core->ResumePortReady =
                    xhciAdaptResumePorts(obj, ext->Quirk.Restores != restores);
            }
            core->ResumeKeepPending = core->ResumePortReady ||
                (core->ResumeKeepReady && core->ResumeKeepOn) ? 1L : 0L;
            if (!core->ResumeKeepReady && !core->ResumePortReady) {
                xhciAdaptLock(obj, &w);
                core->ResumePhase = XHCI_RETRY_RESUME_RUNNING;
                core->MarkGen++;
                xhciAdaptUnlock(obj, w);
            }
            HcdQuirkResumed(core, restores);
            HcdEnumUsb2FlapResume(core);
        }
    }
    obj->Suspended = 0;
    HcdPollGrant(core);
    RdcuSvcWakeWork(obj->Host);
    return RDCU_OK;
}

/* ---- The shutdown (question 1282) --------------------------------------- */

/*
 * RdcuCtlShutdown's core part, the controller's half of the bus driver's
 * shutdown D3 that is not its suspend: the shutdown's latch set (from it
 * the core refuses new work and ends what it retires DEVICE_NOT_RESPONDING,
 * as the bus driver's latch does; a resume or a start clears it), then the
 * core's shutdown quirks with the host's verdict (HcdQuirkShutdownRun: the
 * routing given back to the EHCI on the Intel parts that list it, and the
 * reset after a proven halt where its setting asks). A helper binding
 * owns restoration in place of the separate routing quirk.
 * No suspend, no flush and no log flush: the contract's shutdown is not a
 * stop, and the host's RdcuCtlStop after it retires what is outstanding.
 * Returns RDCU_TRUE when a quirk was attempted. Context: work; no other
 * entry of the controller running. May wait.
 */
static RDCU_BOOL xhciAdaptPowerShutdown(PXHCI_ADAPT_CTL obj)
{
    PXHCI_CORE core;
    PXHCI_EXTENSION ext;
    XHCI_LOCK_WORD w;
    ULONG already;
    ULONG proven;
    ULONG attempted;

    core = obj->Core;
    ext = &core->Hc;
    xhciAdaptLock(obj, &w);
    already = core->ShutLatched;
    core->ShutLatched = 1;
    xhciAdaptUnlock(obj, w);

    attempted = 0;
    if (core->PswOwed && !already) {
        proven = core->PswSafe;
        if (obj->Mapped && !obj->Gone && !proven) {
            /* Quiesce can skip an already closed controller. Read a
             * real halt or use its confirmed PCI bus-master fence. */
            (VOID)XhciQuiesceController(ext);
            proven = XhciCtlPswSafe(ext);
        }
        (VOID)XhciCtlPswEnd(core, proven, obj->Gone);
        attempted = 1;
    }
    if (!core->PswGone) {
        attempted |= HcdQuirkShutdownRun(core, core->PswHook == NULL);
    }
    return attempted ? RDCU_TRUE : RDCU_FALSE;
}

/* ---- The halt from the host's own thread (question 1283) --------------- */

/* The halt's bound: "The xHC shall halt within 16 ms. after software clears
 * the Run/Stop bit" (xHCI 1.2, section 5.4.1, as xhci_init.c quotes it),
 * doubled as the core's own halt waits double it (xhci_init.c,
 * XHCI_HALT_TIMEOUT_MS). */
#define XHCI_ADAPT_HALT_MS      32UL

/*
 * RdcuCtlHalt's core part: Run/Stop cleared by one write of USBCMD (its
 * RsvdP bits as read, HCRST never carried, every other defined bit kept),
 * then USBSTS.HCH polled every millisecond by RdcuSvcStall within the
 * bound. RDCU_TRUE once HCH reads set on a USBSTS that is not all ones
 * (XhciTolHaltProven). Otherwise RDCU_FALSE, the host told RdcuSvcDmaKeep
 * once for the run, by the exchange of HaltKept. A controller whose window
 * no start has given, or whose release has taken it back, runs no
 * lifetime: RDCU_TRUE, unless its memory is already kept. Close admission
 * and drain command turns as in record 0056, section 5.7, before clearing
 * R/S. Take no lock: the work thread may be held inside it. Frees nothing
 * and ends no transfer. Context: work or the host's own thread, beside another
 * entry of the controller; never beside the start, the stop, the release
 * or another halt. Stalls, never sleeps.
 */
static RDCU_BOOL xhciAdaptPowerHalt(PXHCI_ADAPT_CTL obj)
{
    PXHCI_EXTENSION ext;
    ULONG usbcmd;
    ULONG usbsts;
    ULONG waited;

    ext = &obj->Core->Hc;
    if (!obj->Mapped) {
        return (obj->Core->CommonBufferPinned || obj->HaltKept) ? RDCU_FALSE
                                                                 : RDCU_TRUE;
    }
    (VOID)RdcuSvcAtomicXchg((volatile RDCU_U32 *)&ext->CommandHalted, 1);
    for (waited = 0; ext->CommandUsers != 0; waited++) {
        if (waited >= 100UL) {
            goto keep;
        }
        RdcuSvcStall(10);
    }
    usbcmd = XhciReadOp(ext, XHCI_OP_USBCMD);
    if (usbcmd != 0xFFFFFFFFUL) {
        if ((usbcmd & XHCI_USBCMD_RS) != 0) {
            XhciWriteOp(ext, XHCI_OP_USBCMD,
                        (usbcmd & XHCI_USBCMD_RSVDP_MASK) |
                            ((usbcmd & XHCI_USBCMD_DEFINED_MASK) &
                             ~(XHCI_USBCMD_RS | XHCI_USBCMD_HCRST)));
        }
        for (waited = 0;; waited++) {
            usbsts = XhciReadOp(ext, XHCI_OP_USBSTS);
            if (XhciTolHaltProven(usbsts)) {
                return RDCU_TRUE;
            }
            if (usbsts == 0xFFFFFFFFUL || waited >= XHCI_ADAPT_HALT_MS) {
                break;
            }
            RdcuSvcStall(1000);
        }
    }
keep:
    if (RdcuSvcAtomicXchg(&obj->HaltKept, 1) == 0) {
        RdcuSvcDmaKeep(obj->Host);
    }
    return RDCU_FALSE;
}

/* ---- The delivery's move (question 1284) -------------------------------- */

/* What one move under the interrupt's exclusion found. */
typedef struct _XHCI_ADAPT_MOVE {
    PXHCI_ADAPT_CTL Obj;
    ULONG           Gone;
} XHCI_ADAPT_MOVE, *PXHCI_ADAPT_MOVE;

/*
 * The move to polling under RdcuSvcIrqSync, the controller lock held: the
 * delivery and its counters made the poll's and HostPolled set, from which
 * the interrupt entry answers no interrupt as its own; then USBCMD.INTE
 * cleared from the value read (RsvdP as read, HCRST never carried), then
 * IMAN.IE, with IP written 0 so that a pending one stays for the drain:
 * the masking order of the core's quiesce. A register read as all ones is
 * the controller gone: not live, nothing more written. Context: interrupt.
 */
static RDCU_U32 xhciAdaptQuietSync(void *context)
{
    PXHCI_ADAPT_MOVE move;
    PXHCI_EXTENSION ext;
    ULONG usbcmd;
    ULONG iman;

    move = (PXHCI_ADAPT_MOVE)context;
    ext = &move->Obj->Core->Hc;
    move->Obj->HostPolled = 1;
    ext->EventDelivery = XHCI_POLL_DELIVERY_POLL;
    ext->Flags &= ~XHCI_EXT_FLAG_INTERRUPTS;
    move->Obj->Core->Counters.IntrDelivery = XHCI_POLL_DELIVERY_POLL;
    move->Obj->Core->Counters.IntrReason = XHCI_POLL_R_FORCED_POLL;
    usbcmd = XhciReadOp(ext, XHCI_OP_USBCMD);
    if (usbcmd == 0xFFFFFFFFUL) {
        move->Gone = 1;
        return 0;
    }
    XhciWriteOp(ext, XHCI_OP_USBCMD,
                (usbcmd & XHCI_USBCMD_RSVDP_MASK) |
                    ((usbcmd & XHCI_USBCMD_DEFINED_MASK) &
                     ~(XHCI_USBCMD_INTE | XHCI_USBCMD_HCRST)));
    iman = XhciReadIr0(ext, XHCI_IR_IMAN);
    if (iman == 0xFFFFFFFFUL) {
        move->Gone = 1;
        return 0;
    }
    XhciWriteIr0(ext, XHCI_IR_IMAN, iman & ~(XHCI_IMAN_IE | XHCI_IMAN_IP));
    return 1;
}

/*
 * The move back under RdcuSvcIrqSync, the controller lock held: both
 * registers read first, all ones the controller gone, nothing written and
 * the delivery left the poll's; else the delivery the start's again, its
 * counters, LineMoved and LineRetired cleared and HostPolled with them;
 * IMAN.IE set (IP written 0), then USBCMD.INTE, the order of the core's
 * start (the interrupter, then XhciEnableInterrupts). Context: interrupt.
 */
static RDCU_U32 xhciAdaptLiveSync(void *context)
{
    PXHCI_ADAPT_MOVE move;
    PXHCI_EXTENSION ext;
    ULONG usbcmd;
    ULONG iman;

    move = (PXHCI_ADAPT_MOVE)context;
    ext = &move->Obj->Core->Hc;
    usbcmd = XhciReadOp(ext, XHCI_OP_USBCMD);
    iman = XhciReadIr0(ext, XHCI_IR_IMAN);
    if (usbcmd == 0xFFFFFFFFUL || iman == 0xFFFFFFFFUL) {
        move->Gone = 1;
        return 0;
    }
    ext->EventDelivery = (move->Obj->IrqMode == RDCU_IRQ_LINE)
                             ? XHCI_POLL_DELIVERY_LINE
                             : XHCI_POLL_DELIVERY_MESSAGE;
    move->Obj->Core->Counters.IntrDelivery = ext->EventDelivery;
    move->Obj->Core->Counters.IntrReason = XHCI_POLL_R_NONE;
    ext->LineMoved = 0;
    ext->LineRetired = 0;
    ext->Flags |= XHCI_EXT_FLAG_INTERRUPTS;
    move->Obj->HostPolled = 0;
    XhciWriteIr0(ext, XHCI_IR_IMAN, (iman & ~XHCI_IMAN_IP) | XHCI_IMAN_IE);
    XhciWriteOp(ext, XHCI_OP_USBCMD,
                (usbcmd & XHCI_USBCMD_RSVDP_MASK) |
                    ((usbcmd & XHCI_USBCMD_DEFINED_MASK &
                      ~XHCI_USBCMD_HCRST) |
                     XHCI_USBCMD_INTE));
    return 1;
}

/*
 * RdcuCtlDelivery's core part (rdcuhost.h). To RDCU_IRQ_NONE: the enables
 * and the live mode cleared inside RdcuSvcIrqSync with the controller lock
 * held (xhciAdaptQuietSync), then the poller opened to serve (the start
 * opens none under a line or a message, question 1230; one already open is
 * left as it is) and granted, and a kick, whose drain takes what is still
 * pending; the core calls no RdcuSvcDeliveryPolled for it. To the start's
 * mode: the poller's service revoked first (its timer parks at its next
 * run; the stop closes it), then, the controller tested again under the
 * lock, the delivery made live inside RdcuSvcIrqSync (xhciAdaptLiveSync),
 * then a kick; a controller a refusal leaves is not live, and the poll's
 * service is granted again. Already in the mode asked: RDCU_OK, nothing
 * written, the start's polled delivery included. RDCU_E_PARAM: a mode that
 * is neither, or a switch on of a controller started RDCU_IRQ_NONE;
 * RDCU_E_GONE: told gone, or a register read all ones during the move;
 * RDCU_E_BUSY: not started, suspended or failed when called; RDCU_E_FAILED:
 * failed during the call. The xHCI core has no PCI part of the move
 * (UHCI's PIRQ enable). Context: work; no contract lock held; never beside
 * another work entry of the controller. Never sleeps.
 */
static RDCU_STATUS xhciAdaptPowerDelivery(PXHCI_ADAPT_CTL obj, RDCU_U32 mode)
{
    PXHCI_CORE core;
    PXHCI_EXTENSION ext;
    XHCI_ADAPT_MOVE move;
    XHCI_LOCK_WORD w;
    RDCU_STATUS status;

    core = obj->Core;
    ext = &core->Hc;
    if (mode != RDCU_IRQ_NONE &&
        (mode != obj->IrqMode || obj->IrqMode == RDCU_IRQ_NONE)) {
        return RDCU_E_PARAM;
    }
    if (obj->Gone) {
        return RDCU_E_GONE;
    }
    if (!obj->Started || obj->Suspended || ext->ControllerFailed) {
        return RDCU_E_BUSY;
    }
    /* Even an automatic poll move still owes its connected interval.
     * Retire/contain before NONE permits the host to drain and disconnect. */
    if (mode == RDCU_IRQ_NONE && core->PollConnected &&
        ext->LineMoved && !ext->LineRetired) {
        if (HcdPollContain(core) != 1) {
            return RDCU_E_BUSY;
        }
    }
    if ((mode == RDCU_IRQ_NONE) ==
        (ext->EventDelivery == XHCI_POLL_DELIVERY_POLL)) {
        if (mode == RDCU_IRQ_NONE) {
            xhciAdaptLock(obj, &w);
            core->PollConnected = 0;
            xhciAdaptUnlock(obj, w);
        }
        return RDCU_OK;
    }
    move.Obj = obj;
    move.Gone = 0;
    status = RDCU_OK;
    if (mode == RDCU_IRQ_NONE) {
        xhciAdaptLock(obj, &w);
        (VOID)RdcuSvcIrqSync(obj->Host, xhciAdaptQuietSync, &move);
        if (!move.Gone) {
            core->PollConnected = 0;
        }
        xhciAdaptUnlock(obj, w);
        if (move.Gone) {
            return RDCU_E_GONE;
        }
        HcdPollOpen(core, XHCI_POLL_ROLE_SERVE);
        HcdPollGrant(core);
        RdcuSvcKick(obj->Host);
        return RDCU_OK;
    }
    HcdPollRevoke(core);
    xhciAdaptLock(obj, &w);
    if (obj->Gone) {
        status = RDCU_E_GONE;
    } else if (ext->ControllerFailed) {
        status = RDCU_E_FAILED;
    } else {
        /* Connection is guaranteed before entry, including a failed move. */
        core->PollConnected = 1;
        (VOID)RdcuSvcIrqSync(obj->Host, xhciAdaptLiveSync, &move);
        if (move.Gone) {
            status = RDCU_E_GONE;
        }
    }
    xhciAdaptUnlock(obj, w);
    if (status != RDCU_OK) {
        HcdPollGrant(core);
        return status;
    }
    RdcuSvcKick(obj->Host);
    return RDCU_OK;
}

/* ---- The hand-back to the firmware (question 1285) --------------------- */

/* USBLEGCTLSTS bit 13, SMI on OS Ownership Enable (xHCI 1.2, section
 * 7.1.2, Table 7-5): whether the firmware asked to be told of the
 * relinquish. */
#define XHCI_ADAPT_LEGCTL_SMI_OS_OWN    0x00002000UL

/* The reset's bounds (record 0043, section 5.0: xHCI's HCRST 1,000 ms and
 * CNR 1,000 ms), stalled in 1 ms steps. */
#define XHCI_ADAPT_RESET_MS     1000UL

/* PCI's Command register (PCI Local Bus Specification 3.0, section 6.2.2):
 * I/O Space, Memory Space and Bus Master. */
#define XHCI_ADAPT_PCI_COMMAND  0x04UL
#define XHCI_ADAPT_PCI_IO       0x0001U
#define XHCI_ADAPT_PCI_MEMORY   0x0002U
#define XHCI_ADAPT_PCI_MASTER   0x0004U

/* What a wait for bits to clear found. */
#define XHCI_ADAPT_WAIT_CLEAR   1UL     /* the bits read clear            */
#define XHCI_ADAPT_WAIT_LATE    2UL     /* still set at the bound         */
#define XHCI_ADAPT_WAIT_GONE    3UL     /* the register read all ones     */

/* An operational register's bits waited clear within the reset's bound, by
 * 1 ms stalls: clear, still set at the bound, or the controller gone (a
 * read of all ones), told apart so that a controller gone during the
 * hand-back is refused with nothing more written. Context: work. Stalls. */
static ULONG xhciAdaptClearWithin(PXHCI_EXTENSION ext, ULONG op, ULONG bits)
{
    ULONG value;
    ULONG waited;

    for (waited = 0;; waited++) {
        value = XhciReadOp(ext, op);
        if (value == 0xFFFFFFFFUL) {
            return XHCI_ADAPT_WAIT_GONE;
        }
        if ((value & bits) == 0) {
            return XHCI_ADAPT_WAIT_CLEAR;
        }
        if (waited >= XHCI_ADAPT_RESET_MS) {
            return XHCI_ADAPT_WAIT_LATE;
        }
        RdcuSvcStall(1000);
    }
}

/*
 * The PCI Command register put back from the start's RDCU_START.PciCommand
 * (record 0043, question 192, as revised): in one write, made only where it
 * changes the register, before the offer and never after it; bus mastering
 * as PciCommand held it, the I/O and memory decoding as it held them or as
 * the hand-back's remaining steps need them (the memory window for the OS
 * Owned write), whichever is on; the other bits as they read. Nothing when
 * the host read no PciCommand, or the register cannot be read. Returns 0
 * when the register reads FFFFh, the function gone from the bus, nothing
 * written; else 1. Context: work.
 */
static ULONG xhciAdaptCommandBack(PXHCI_ADAPT_CTL obj)
{
    PXHCI_EXTENSION ext;
    USHORT command;
    USHORT want;

    if (!obj->PciCommandValid) {
        return 1;
    }
    ext = &obj->Core->Hc;
    command = 0xFFFF;
    if (HcdSvcConfigSpace(ext, TRUE, &command, XHCI_ADAPT_PCI_COMMAND,
                          sizeof(command)) != MP_STATUS_SUCCESS) {
        return 1;
    }
    if (command == 0xFFFF) {
        return 0;
    }
    want = (USHORT)((command & ~(XHCI_ADAPT_PCI_IO | XHCI_ADAPT_PCI_MEMORY |
                                 XHCI_ADAPT_PCI_MASTER)) |
                    (obj->PciCommand &
                     (XHCI_ADAPT_PCI_IO | XHCI_ADAPT_PCI_MEMORY |
                      XHCI_ADAPT_PCI_MASTER)) |
                    XHCI_ADAPT_PCI_MEMORY);
    if (want != command) {
        (VOID)HcdSvcConfigSpace(ext, FALSE, &want, XHCI_ADAPT_PCI_COMMAND,
                                sizeof(want));
    }
    return 1;
}

/* A reset that did not complete within its bound: nothing offered, bus
 * mastering turned off, the controller still owed. Context: work. */
static RDCU_STATUS xhciAdaptBiosLate(PXHCI_ADAPT_CTL obj, RDCU_U32 *outcome)
{
    *outcome = RDCU_BIOS_RESET_FAILED;
    obj->BiosOutcome = RDCU_BIOS_RESET_FAILED;
    (VOID)RdcuSvcBusMasterOff(obj->Host);
    return RDCU_E_TIMEOUT;
}

/*
 * RdcuCtlBiosReturn's core part (record 0043, sections 4 to 6, for xHCI;
 * rdcuhost.h): after the release, the window still mapped by the host,
 * before the destroy or the next start. In order:
 *
 * - the refusals, nothing written: no outcome storage, RDCU_E_PARAM; the
 *   controller's memory kept (the core's pin, or a halt not seen),
 *   RDCU_E_FAILED; started, or not yet released, RDCU_E_BUSY; told gone,
 *   RDCU_E_REFUSED; each with REFUSED;
 * - nothing to relinquish, RDCU_OK: relinquished already since the last
 *   start, its outcome kept; else no start's take-over claimed the
 *   capability: NO_CAPABILITY when the last start answered RDCU_OK, its
 *   take-over having found none (BiosNone), NOT_ACQUIRED otherwise; but
 *   a debt of a firmware record taken (BiosGiven) that no start has
 *   decoded, RDCU_E_REFUSED with REFUSED, nothing written (design record
 *   0073, section 4);
 * - the reset with the halt seen (xHCI 1.2, section 5.4.1: no HCRST while
 *   HCH is 0): USBSTS read, all ones or HCH clear refused, RDCU_E_REFUSED
 *   with REFUSED, nothing written; CNR waited clear, HCRST written (RsvdP
 *   as read, no other defined bit), 1 ms with no register access (the
 *   core's own reset keeps it, xhci_init.c, xhciReset), HCRST and CNR
 *   waited clear (section 5.4.2), the saved image no longer valid. One that
 *   does not complete: RESET_FAILED, RDCU_E_TIMEOUT, bus mastering turned
 *   off (RdcuSvcBusMasterOff), nothing offered, still owed, so that a later
 *   call tries again from the reset. A register read as all ones during the
 *   waits, or a Command register read as FFFFh, is the controller gone:
 *   RDCU_E_REFUSED with REFUSED, nothing more written, still owed;
 * - the Command register put back (xhciAdaptCommandBack);
 * - the offer: OS Owned written 0 in USBLEGSUP, its other bits as read
 *   (BIOS Owned is the firmware's), nothing written after it (section
 *   4.22.1); NOTIFIED when USBLEGCTLSTS, read before the offer, asks the
 *   SMI on OS Ownership (bit 13), SILENT otherwise. The core's take-over
 *   keeps that bit as the firmware had it, clearing every other SMI enable
 *   (xhci_init.c, xhciBiosHandoff; design record 0073, section 5, question
 *   1491), so the bit read here is the firmware's latest choice. A USBLEGSUP or
 *   USBLEGCTLSTS read as all ones refuses, RDCU_E_REFUSED with REFUSED,
 *   nothing more written. BiosGiven, the firmware's debt of a record
 *   taken (design record 0073), is cleared with BiosOwed.
 *
 * The registers are reached through the window of the last start, which
 * sets it before anything it does can fail, and the operational offset the
 * owing start decoded (BiosOpOffset), since a later start resets the
 * extension and may fail before its own decode.
 *
 * Context: work; no contract lock held. Stalls within the bounds above;
 * never sleeps.
 */
static RDCU_STATUS xhciAdaptPowerBios(PXHCI_ADAPT_CTL obj, RDCU_U32 *outcome)
{
    PXHCI_CORE core;
    PXHCI_EXTENSION ext;
    ULONG offset;
    ULONG usbsts;
    ULONG usbcmd;
    ULONG wait;
    ULONG dw0;
    ULONG ctl;
    RDCU_STATUS status;

    if (outcome == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    core = obj->Core;
    ext = &core->Hc;
    *outcome = RDCU_BIOS_REFUSED;
    if (core->CommonBufferPinned || obj->HaltKept) {
        return RDCU_E_FAILED;
    }
    if (obj->Started || obj->Mapped || obj->StartUnreleased) {
        return RDCU_E_BUSY;
    }
    if (obj->Gone || core->PswGone) {
        return RDCU_E_REFUSED;
    }
    if (core->PswOwed) {
        status = XhciCtlPswEnd(core, core->PswSafe, 0);
        if (status == RDCU_E_GONE) {
            return RDCU_E_REFUSED;
        }
        if (status != RDCU_OK) {
            /* Routing still owed: refused, nothing written to the
             * semaphore; a later call retries the restore. */
            return RDCU_E_FAILED;
        }
    }
    /* Design record 0073, section 4: the firmware's debt taken with a
     * record but no start of this core's has decoded the controller, so
     * there are no offsets to write through: refused, never answered as
     * nothing owed, until a start decodes it. */
    if (!obj->BiosOwed && obj->BiosGiven) {
        RdcuLogPut("xhci: bios: owed to the firmware, the controller not decoded; not handed back\n");
        XhciLogNote(ext, "bios.owed.undecoded", 1);
        return RDCU_E_REFUSED;
    }
    if (!obj->BiosOwed) {
        if (obj->BiosOutcome == RDCU_BIOS_NOTIFIED ||
            obj->BiosOutcome == RDCU_BIOS_SILENT) {
            *outcome = obj->BiosOutcome;
        } else if (obj->BiosNone) {
            *outcome = RDCU_BIOS_NO_CAPABILITY;
        } else {
            *outcome = RDCU_BIOS_NOT_ACQUIRED;
        }
        return RDCU_OK;
    }
    /* The registers as the owing start decoded them: a later start resets
     * the extension, and one that failed before its decode leaves the
     * window it was given (set first by that start) with no operational
     * offset. */
    offset = obj->BiosCap;
    ext->HcInfo.OperationalOffset = obj->BiosOpOffset;
    usbsts = XhciReadOp(ext, XHCI_OP_USBSTS);
    if (!XhciTolHaltProven(usbsts)) {
        return RDCU_E_REFUSED;
    }
    usbcmd = XhciReadOp(ext, XHCI_OP_USBCMD);
    if (usbcmd == 0xFFFFFFFFUL) {
        return RDCU_E_REFUSED;
    }
    switch (xhciAdaptClearWithin(ext, XHCI_OP_USBSTS, XHCI_USBSTS_CNR)) {
    case XHCI_ADAPT_WAIT_GONE:
        return RDCU_E_REFUSED;
    case XHCI_ADAPT_WAIT_LATE:
        return xhciAdaptBiosLate(obj, outcome);
    default:
        break;
    }
    XhciWriteOp(ext, XHCI_OP_USBCMD,
                (usbcmd & XHCI_USBCMD_RSVDP_MASK) | XHCI_USBCMD_HCRST);
    RdcuSvcStall(1000);
    wait = xhciAdaptClearWithin(ext, XHCI_OP_USBCMD, XHCI_USBCMD_HCRST);
    if (wait == XHCI_ADAPT_WAIT_CLEAR) {
        wait = xhciAdaptClearWithin(ext, XHCI_OP_USBSTS, XHCI_USBSTS_CNR);
    }
    if (wait == XHCI_ADAPT_WAIT_GONE) {
        return RDCU_E_REFUSED;
    }
    if (wait == XHCI_ADAPT_WAIT_LATE) {
        return xhciAdaptBiosLate(obj, outcome);
    }
    ext->SavedStateValid = 0;
    if (!xhciAdaptCommandBack(obj)) {
        return RDCU_E_REFUSED;
    }
    dw0 = XhciRead32(ext, offset);
    ctl = XhciRead32(ext, offset + XHCI_USBLEGCTLSTS_OFFSET);
    if (dw0 == 0xFFFFFFFFUL || ctl == 0xFFFFFFFFUL) {
        return RDCU_E_REFUSED;
    }
    XhciWrite32(ext, offset, dw0 & ~XHCI_USBLEGSUP_OS_OWNED);
    obj->BiosOwed = 0;
    obj->BiosGiven = 0;
    obj->BiosOutcome = ((ctl & XHCI_ADAPT_LEGCTL_SMI_OS_OWN) != 0)
                           ? RDCU_BIOS_NOTIFIED
                           : RDCU_BIOS_SILENT;
    *outcome = obj->BiosOutcome;
    return RDCU_OK;
}

/* ---- The snapshot (question 1286) --------------------------------------- */

/* A word of the snapshot's header, little-endian at its index. */
static VOID xhciAdaptSnapWord(PUCHAR to, ULONG index, ULONG v)
{
    to += 4UL * index;
    to[0] = (UCHAR)v;
    to[1] = (UCHAR)(v >> 8);
    to[2] = (UCHAR)(v >> 16);
    to[3] = (UCHAR)(v >> 24);
}

/*
 * RdcuCtlSnapshot's core part (design record 0072, section 1): the
 * snapshot's header, then the core's counter block (XHCIHC_COUNTERS,
 * XHCI_CORE.Counters) in its layout as it stands, as much of it as max
 * leaves, copied under the controller lock; *bytes the count copied. The
 * xHCI core builds no region of its own for a snapshot: the bus driver's
 * is its door's, made of that host's words (question 1286). RDCU_E_PARAM,
 * nothing written, with no count's storage, or, *bytes 0, no buffer or a
 * max below the header. Context: work, deferred; no lock held on entry.
 * Never waits.
 */
static RDCU_STATUS xhciAdaptPowerSnapshot(PXHCI_ADAPT_CTL obj, void *buffer,
                                          RDCU_SIZE max, RDCU_SIZE *bytes)
{
    const UCHAR *from;
    PUCHAR to;
    XHCI_LOCK_WORD w;
    RDCU_SIZE whole;
    RDCU_SIZE n;
    RDCU_SIZE i;
    ULONG clock;

    if (bytes == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    *bytes = 0;
    if (buffer == RDCU_NULL || max < RDCU_SNAP_HEADER_BYTES) {
        return RDCU_E_PARAM;
    }
    whole = (RDCU_SIZE)sizeof(obj->Core->Counters);
    n = whole;
    if (n > max - RDCU_SNAP_HEADER_BYTES) {
        n = max - RDCU_SNAP_HEADER_BYTES;
    }
    clock = (ULONG)RdcuSvcClockMs();
    from = (const UCHAR *)&obj->Core->Counters;
    to = (PUCHAR)buffer;
    xhciAdaptLock(obj, &w);
    for (i = 0; i < n; i++) {
        to[RDCU_SNAP_HEADER_BYTES + i] = from[i];
    }
    xhciAdaptUnlock(obj, w);
    xhciAdaptSnapWord(to, RDCU_SNAPH_MAGIC, RDCU_SNAP_MAGIC);
    xhciAdaptSnapWord(to, RDCU_SNAPH_VERSION, RDCU_SNAP_VERSION);
    xhciAdaptSnapWord(to, RDCU_SNAPH_HEADER_BYTES, RDCU_SNAP_HEADER_BYTES);
    xhciAdaptSnapWord(to, RDCU_SNAPH_TOTAL_BYTES,
                      (ULONG)(RDCU_SNAP_HEADER_BYTES + n));
    xhciAdaptSnapWord(to, RDCU_SNAPH_NEEDED_BYTES,
                      (ULONG)(RDCU_SNAP_HEADER_BYTES + whole));
    xhciAdaptSnapWord(to, RDCU_SNAPH_CORE, RDCU_LOG_CORE_XHCI);
    xhciAdaptSnapWord(to, RDCU_SNAPH_BODY_VERSION, RDCU_SNAP_BODY_XHCI);
    xhciAdaptSnapWord(to, RDCU_SNAPH_FLAGS,
                      (n < whole) ? RDCU_SNAPF_CUT_BY_MAX : 0UL);
    xhciAdaptSnapWord(to, RDCU_SNAPH_COUNTERS_AT, RDCU_SNAP_HEADER_BYTES);
    xhciAdaptSnapWord(to, RDCU_SNAPH_COUNTER_WORDS,
                      (ULONG)(whole / sizeof(ULONG)));
    xhciAdaptSnapWord(to, RDCU_SNAPH_CONTRACT, RDCU_CONTRACT_VERSION);
    xhciAdaptSnapWord(to, RDCU_SNAPH_CLOCK_MS, clock);
    *bytes = RDCU_SNAP_HEADER_BYTES + n;
    return RDCU_OK;
}

/* ---- Way 3: the streams' and the isochronous rings' blocks, the settle
 * clock ------------------------------------------------------------------ */

/*
 * A stream endpoint's block or an isochronous pipe's ring page
 * (xhci_cfgctl.c) on RdcuSvcDmaAlloc, page-aligned with no other boundary
 * asked, as the bus driver's are whole pages (its HcdDmaStreamAlloc): with
 * a page-aligned base the ordinary layout places each ring, at most a page,
 * at a multiple of its own size, so that it crosses neither a page nor a
 * 64 KB line, and the array lies in the first page; the big layout places
 * its 16 KiB rings on 16 KiB-aligned addresses of the block it is granted,
 * so that none crosses a 64 KB line (xhci_stream.h; xHCI 1.2, section 6,
 * Table 6-1); and an isochronous
 * ring page is at most a page of TRBs (XHCI_ISO_PAGE_MAX_RING_TRBS). NULL
 * when refused. Context: work.
 */
PVOID HcdDmaStreamAlloc(struct _HCD_CONTROLLER *hc, ULONG bytes,
                        RDCU_DEVADDR *pa)
{
    PXHCI_ADAPT_CTL obj;
    RDCU_DEVADDR d;
    PVOID va;

    obj = XhciAdaptFind(hc);
    if (obj == NULL || bytes == 0) {
        return NULL;
    }
    d = 0;
    va = RdcuSvcDmaAlloc(obj->Host, (RDCU_SIZE)bytes, XHCI_PAGE_SIZE,
                         XHCI_ADAPT_DMA_BOUNDARY, &d);
    if (va != RDCU_NULL) {
        *pa = d;
    }
    return va;
}

/* Its release once the controller holds no pointer into it; while a bus
 * master may still run (the core's pin, which told the host
 * RdcuSvcDmaKeep), kept for the run as the start's blocks are (HcdDmaClose).
 * Context: work. */
VOID HcdDmaStreamFree(struct _HCD_CONTROLLER *hc, ULONG bytes,
                      RDCU_DEVADDR pa, PVOID va)
{
    PXHCI_ADAPT_CTL obj;

    (void)pa;
    obj = XhciAdaptFind(hc);
    if (obj == NULL || va == NULL || obj->Core->CommonBufferPinned) {
        return;
    }
    RdcuSvcDmaFree(obj->Host, va, (RDCU_SIZE)bytes);
}

/* One block its caller could not retire (a ring page the controller may
 * still read): the contract keeps no single block, so every block of the
 * controller is kept for the run (RdcuSvcDmaKeep; record 0058, section 5,
 * "One block kept"), and the caller never gives that block back. Context:
 * work. */
VOID HcdDmaStreamKeep(struct _HCD_CONTROLLER *hc, ULONG bytes)
{
    PXHCI_ADAPT_CTL obj;

    (void)bytes;
    obj = XhciAdaptFind(hc);
    if (obj != NULL) {
        RdcuSvcDmaKeep(obj->Host);
    }
}

/* The settle's clock in the bus driver's unit, 100 ns, from the contract's
 * millisecond clock as the poller's own clock is (xhci_poller.c,
 * hcdPollNow); its differences are taken modulo 2^32 (XhciEnumElapsedMs).
 * Context: any. */
ULONG HcdEnumSettleClock(VOID)
{
    return (ULONG)RdcuSvcClockMs() * 10000UL;
}

/* Portable Bulk-Only inputs (record 0079). Context: work; no lock held;
   the orchestration takes the controller lock, never waits. */
void RdcuXhciBotSleepClass(RDCU_CTL *ctl, RDCU_U32 keepMask)
{
    XhciBotSleepClass(RdcuXhciCore(ctl), keepMask);
}

/* Resolved settings after start reset. Context: work; no lock held;
   the orchestration takes the controller lock, never waits. */
void RdcuXhciBotValues(RDCU_CTL *ctl, RDCU_U32 enabled,
                       RDCU_U32 keepMask, RDCU_U32 testDelayMs)
{
    XhciBotValues(RdcuXhciCore(ctl), enabled, keepMask, testDelayMs);
}

/* Context: deferred/work; controller lock held; takes no lock, never waits. */
void RdcuXhciBotAdmitOutside(RDCU_DEV *dev)
{
    PHCD_USB_DEVICE d;
    d = RdcuXhciDev(dev);
    if (d != NULL) { d->BotLatch = 0; }
}



/* Context: work; no lock held; takes controller lock, never waits. */
void RdcuXhciBotSlowEnd(RDCU_DEV *dev, RDCU_PIPE *pipe,
                       RDCU_U32 event, RDCU_U32 result)
{
    PHCD_USB_DEVICE d;
    d = RdcuXhciDev(dev);
    if (d != NULL) {
        XhciBotSlowEnd(RdcuXhciCore(RDCU_DEV_CTL(dev)), d, event,
                        RdcuXhciPipe(pipe), result);
    }
}
