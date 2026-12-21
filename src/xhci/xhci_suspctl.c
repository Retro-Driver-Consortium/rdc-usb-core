/*
 * xhci_suspctl.c - the selective suspend link machine (record 0083).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "xhci_suspctl.h"
#include "xhci_hubctl.h"
#include "xhci_hw.h"
#include "xhci_susp.h"
#include "rdcuxhc.h"
#include "xhci_cfgctl.h"
#include "xhci_dbg.h"
#include "xhci_devev.h"
#include "xhci_enumctl.h"
#include "xhci_func.h"
#include "xhci_xferio.h"
#include "xhci_link.h"
#include "xhci_sshub.h"
#include "xhci_sshubctl.h"
#include "xhci_tol.h"
#include "xhci_stopstate.h"

/* Deferred or work, controller lock held. Takes no lock. */
static VOID hcdSuspFwDrainLocked(PXHCI_CORE hc, PHCD_USB_DEVICE dev);
/* Serialized work, no lock held or taken. */
static ULONG hcdSuspCfgServes(PXHCI_CORE hc, PHCD_USB_DEVICE dev);

/* USB 2.0 9.4: SET_FEATURE/CLEAR_FEATURE(DEVICE_REMOTE_WAKEUP) to the
 * device. */
#define HCD_SUSP_RT_DEVICE_OUT      0x00U
#define HCD_SUSP_REQ_CLEAR_FEATURE  0x01U
#define HCD_SUSP_REQ_SET_FEATURE    0x03U
#define HCD_SUSP_FEAT_REMOTE_WAKEUP 1U

/* USB 3.2 section 9.4.9 and Table 9-7: SetFeature(
 * FUNCTION_SUSPEND), selector 0, to the function's first interface, its
 * Suspend Options in wIndex 15:8 - bit 0 Low Power Suspend, bit 1 Function
 * Remote Wake - and GetStatus() to that interface (9.4.5): bit 0 Function
 * Remote Wake Capable. */
#define HCD_SUSP_RT_IFACE_OUT       0x01U
#define HCD_SUSP_RT_IFACE_IN        0x81U
#define HCD_SUSP_REQ_GET_STATUS     0x00U
#define HCD_SUSP_FEAT_FUNC_SUSPEND  0U
#define HCD_SUSP_FS_ARM             0x03UL
#define HCD_SUSP_FS_DISARM          0x00UL
#define HCD_SUSP_FWR_CAPABLE        0x01U

/* The susp.fw line's dispositions. */
#define HCD_SUSP_FW_EVENT           1UL /* the suspension's wake (a)      */
#define HCD_SUSP_FW_OBSERVE         2UL /* a hub port's observation (b)   */
#define HCD_SUSP_FW_REFUSAL         3UL /* a refusal's end (c)            */
#define HCD_SUSP_FW_DROPPED         4UL /* a device not suspended, or an
                                         * end not a refusal's            */
#define HCD_SUSP_FW_CLOSED          5UL /* the window closed at receipt   */
#define HCD_SUSP_FW_UNATTRIBUTED    0x8UL /* or'ed: no client function     */

#define HCD_SUSP_MAX_FUNCS RDCU_XHCI_SUSP_MAX_FUNCS

/* Decisions one device is given in one pass. */
#define HCD_SUSP_PASSES             4UL

/* The hub port's poll step (the hub port's existing poll interval). */
#define HCD_SUSP_HUB_POLL_MS        10UL

#define HCD_SUSP_NOTE_BUDGET 64UL
#define HCD_SUSP_REWIND_ABORTED 2UL

/* Any context, with any lock or none. Takes no lock. */
static ULONG hcdSuspHalted(PXHCI_CORE hc)
{
    return hc->Hc.ControllerFailed || hc->ScratchTainted;
}

/* Work or deferred, no lock on entry. Takes the controller lock. */
VOID XhciSuspNote(PXHCI_CORE hc, const char *label, ULONG value)
{
    if (RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->SuspNotes, 1) <= HCD_SUSP_NOTE_BUDGET) {
        XhciLogNote(&hc->Hc, label, value);
    } else {
        (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->Counters.SuspNotesSuppressed, 1);
    }
}

/* Work or deferred, controller lock held. Takes no lock. */
static VOID hcdSuspNoteLocked(PXHCI_CORE hc, const char *label,
                              ULONG value)
{
    if (RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->SuspNotes, 1) <= HCD_SUSP_NOTE_BUDGET) {
        XhciLogNoteLocked(&hc->Hc, label, value);
    } else {
        (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->Counters.SuspNotesSuppressed, 1);
    }
}

/*
 * A wait the machine requires - the dwell, TDRSMDN, TRSMRCY, SP=1's
 * minimum - and only these advance its clock. A relative sample delay
 * can end early, so the work pass uses stalls of 50 us to keep the minimum.
 */
/* Serialized powered work, no lock held or taken. */
static VOID hcdSuspHold(PXHCI_CORE hc, ULONG milliseconds)
{
    ULONG steps;

    for (steps = milliseconds * 20UL; steps != 0; steps--) {
        RdcuSvcStall(50);
    }
    hc->SuspClockMs += milliseconds;
}

/* Serialized powered work, no lock held or taken. */
static ULONG hcdSuspEpState(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                            ULONG dci)
{
    ULONG offset;

    if (XhciEndpointContextOffset(&hc->Hc.Layout, dev->SlotId, dci,
                                  &offset) != XHCI_LAYOUT_OK) {
        return XHCI_EP_STATE_DISABLED;
    }
#if defined(XHCI_FLAVOUR_QEMU)
    return XhciTestEpState(hc, dev->SlotId, dci,
                         XHCI_EP_GET_STATE(XhciCommonAt(&hc->Hc, offset)[0]));
#else
    return XHCI_EP_GET_STATE(XhciCommonAt(&hc->Hc, offset)[0]);
#endif
}

/* Any context with the pipe table stable. Takes no lock. */
static PHCD_PIPE hcdSuspPipe(PHCD_USB_DEVICE dev, ULONG dci)
{
    return (dci == 1) ? &dev->Ep0Pipe : dev->Pipes[dci];
}

/* Any context with the port table stable. Takes no lock. */
static PHCD_PORT hcdSuspPort(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    if (dev->Location == 0 || dev->Location > HCD_PORT_COUNT) {
        return NULL;
    }
    return &hc->Ports[dev->Location - 1];
}

/* Work, controller lock held. Takes no lock. */
static ULONG hcdSuspReadFacts(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    RDCU_XHCI_SUSP_FACTS *facts;

    facts = &hc->SuspFacts;
    facts->Size = sizeof(*facts);
    facts->Version = RDCU_XHCI_SUSP_VERSION;
    facts->Count = 0;
    facts->Present = 0;
    return RdcuSvcXhciSuspRead((RDCU_HOST *)hc->Host,
                              RdcuXhciDevHandle(dev), facts) &&
           facts->Present && facts->Count <= RDCU_XHCI_SUSP_MAX_FUNCS;
}

/* Work, controller lock held. Takes no lock. */
static ULONG hcdSuspLoadSlots(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    const RDCU_XHCI_SUSP_FUNCTION *f;
    PXHCI_SUSP_FUNC slot;
    ULONG i;

    for (i = 0; i < hc->SuspFacts.Count; i++) {
        f = &hc->SuspFacts.Functions[i];
        slot = &hc->SuspFuncs[i];
        slot->PwrState = f->State + XHCI_SUSP_D0;
        slot->PwrWanted = f->Wanted + XHCI_SUSP_D0;
        slot->DxPended = f->SleepPending;
        slot->DxEpoch = f->SleepEpoch;
        slot->D0Pended = f->ActivePending;
        slot->WaitWake = f->WakeRequested;
        slot->Closed = f->Closed;
        slot->Seq = f->Sequence;
        slot->WokeHold = f->WokeHold;
        slot->CompleteDx = 0;
        slot->ToD0 = 0;
        slot->CompleteD0 = 0;
        slot->WakeFn = (dev->FwCapable & f->InterfaceMask) != 0;
        slot->Armed = f->ArmedMask != 0;
        slot->ArmNow = 0;
    }
    return hc->SuspFacts.Count;
}

/* Work, controller lock held. Takes no lock. */
static ULONG hcdSuspReadSlots(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    return hcdSuspReadFacts(hc, dev) ? hcdSuspLoadSlots(hc, dev) : 0;
}

/* Work, any lock state. Initializes the caller's receipt. */
static VOID hcdSuspReceiptInit(RDCU_XHCI_SUSP_RECEIPT *receipt)
{
    receipt->Size = sizeof(*receipt);
    receipt->Version = RDCU_XHCI_SUSP_VERSION;
    receipt->Batch = RDCU_NULL;
    receipt->ClaimedWake = 0;
    receipt->BatchReady = 0;
    receipt->Retry = 0;
}

/* Work, controller lock held. Takes no lock. */
static RDCU_XHCI_SUSP_ACTION *hcdSuspActionInit(PXHCI_CORE hc, ULONG kind)
{
    RDCU_XHCI_SUSP_ACTION *action;

    action = &hc->SuspAction;
    action->Size = sizeof(*action);
    action->Version = RDCU_XHCI_SUSP_VERSION;
    action->Kind = kind;
    action->Count = 0;
    action->WakeWatermark = 0;
    action->CapabilityMask = 0;
    return action;
}

/* Work, controller lock held. Takes no lock. */
static RDCU_XHCI_SUSP_FUNCTION_ACTION *hcdSuspFunctionAction(
    RDCU_XHCI_SUSP_ACTION *action, const RDCU_XHCI_SUSP_FUNCTION *f)
{
    RDCU_XHCI_SUSP_FUNCTION_ACTION *item;

    item = &action->Functions[action->Count++];
    item->Size = sizeof(*item);
    item->Version = RDCU_XHCI_SUSP_VERSION;
    item->Id = f->Id;
    item->Sequence = f->Sequence;
    item->State = f->State;
    item->WokeHold = f->WokeHold;
    item->ArmNow = f->ArmNow;
    item->ArmedSet = 0;
    item->ArmedClear = 0;
    item->ToActive = 0;
    item->CompleteSleep = 0;
    item->CompleteActive = 0;
    return item;
}

/* Work, controller lock held. Takes no lock. */
static VOID hcdSuspCommit(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                          RDCU_XHCI_SUSP_RECEIPT *receipt)
{
    receipt->ClaimedWake = 0;
    RdcuSvcXhciSuspCommit((RDCU_HOST *)hc->Host, RdcuXhciDevHandle(dev),
                         &hc->SuspAction, receipt);
}

/* Work, controller lock held. Takes no lock. */
static VOID hcdSuspAction(PXHCI_CORE hc, PHCD_USB_DEVICE dev, ULONG kind,
                          RDCU_XHCI_SUSP_RECEIPT *receipt)
{
    RDCU_XHCI_SUSP_ACTION *action;

    action = hcdSuspActionInit(hc, kind);
    if (kind == RDCU_XHCI_SUSP_CAPABILITY_CHANGED) {
        action->CapabilityMask = dev->FwCapable;
    }
    hcdSuspCommit(hc, dev, receipt);
}

/* Work, controller lock held. Takes no lock. */
static VOID hcdSuspApply(PXHCI_CORE hc, PHCD_USB_DEVICE dev, ULONG n,
                         RDCU_XHCI_SUSP_RECEIPT *receipt)
{
    RDCU_XHCI_SUSP_ACTION *action;
    RDCU_XHCI_SUSP_FUNCTION_ACTION *item;
    PXHCI_SUSP_FUNC slot;
    ULONG i;

    action = hcdSuspActionInit(hc, RDCU_XHCI_SUSP_APPLY_DECISION);
    for (i = 0; i < n; i++) {
        slot = &hc->SuspFuncs[i];
        item = hcdSuspFunctionAction(action, &hc->SuspFacts.Functions[i]);
        item->WokeHold = slot->WokeHold;
        item->ArmNow = slot->ArmNow;
        item->ToActive = slot->ToD0;
        item->CompleteSleep = slot->CompleteDx;
        item->CompleteActive = slot->CompleteD0;
        if (slot->ToD0) {
            item->State = RDCU_XHCI_SUSP_CLIENT_ACTIVE;
        }
    }
    hcdSuspCommit(hc, dev, receipt);
}

/* Work, no lock held. The host consumes the receipt once. */
static VOID hcdSuspPublish(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                           RDCU_XHCI_SUSP_RECEIPT *receipt)
{
    if (receipt->Retry) {
        RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
    }
    if (receipt->Batch != RDCU_NULL || receipt->BatchReady) {
        RdcuSvcXhciSuspPublish((RDCU_HOST *)hc->Host, RdcuXhciDevHandle(dev),
                              receipt);
    }
}

/* Work, controller lock held. Takes no lock. */
static ULONG hcdSuspClaimWakes(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                              ULONG marked, ULONG watermark,
                              RDCU_XHCI_SUSP_RECEIPT *receipt)
{
    RDCU_XHCI_SUSP_ACTION *action;

    action = hcdSuspActionInit(hc, marked ? RDCU_XHCI_SUSP_CLAIM_WAKE_MARKED :
                                          RDCU_XHCI_SUSP_CLAIM_WAKE_UNSUPPORTED);
    action->WakeWatermark = watermark;
    hcdSuspCommit(hc, dev, receipt);
    return receipt->ClaimedWake;
}


/* Work, controller lock held. Takes no lock. */
static ULONG hcdSuspArmedAll(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    ULONG all;
    ULONG i;

    all = 0;
    if (hcdSuspReadFacts(hc, dev)) {
        for (i = 0; i < hc->SuspFacts.Count; i++) {
            all |= hc->SuspFacts.Functions[i].ArmedMask;
        }
    }
    dev->FwArmedAll = all;
    return all;
}

/* Work, controller lock held. Takes no lock. */
static ULONG hcdSuspFwNote(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                           ULONG bits, ULONG beyond, ULONG disposition)
{
    ULONG masks[HCD_SUSP_MAX_FUNCS];
    ULONG count;
    ULONG index;
    ULONG iface;
    ULONG n;
    ULONG d;

    count = hcdSuspReadFacts(hc, dev) ? hc->SuspFacts.Count : 0;
    for (index = 0; index < count; index++) {
        masks[index] = hc->SuspFacts.Functions[index].InterfaceMask;
    }
    n = 0;
    for (iface = 0; iface < 33; iface++) {
        if (iface < 32 ? (bits & (1UL << iface)) == 0 : !beyond) {
            continue;
        }
        n++;
        index = XhciFuncOwnerOf(masks, count, iface);
        d = disposition;
        if (iface >= 32 || (dev->FwFirsts & (1UL << iface)) == 0 ||
            index >= count) {
            hc->Counters.FuncWakeUnattributed++;
            d |= HCD_SUSP_FW_UNATTRIBUTED;
            index = 0xFF;
        }
        hcdSuspNoteLocked(hc, "susp.fw",
                          ((dev->SlotId & 0xFFUL) << 24) |
                              (((iface < 32) ? iface : 0xFFUL) << 16) |
                              ((index & 0xFFUL) << 8) |
                              ((dev->Susp.State & 0xFUL) << 4) | (d & 0xFUL));
    }
    return n;
}

/* Work, controller lock held. Takes no lock. */
static VOID hcdSuspClaimDue(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                            RDCU_XHCI_SUSP_RECEIPT *receipt)
{
    ULONG claimed;

    if (!dev->Susp.ClaimDue) {
        return;
    }
    claimed = hcdSuspClaimWakes(hc, dev, 1, hc->WakeSeq, receipt);
    XhciSuspWakeCount(&dev->Susp, claimed);
    hc->Counters.SuspWakeEvents++;
    if (claimed == 0) {
        hc->Counters.SuspWakeUnclaimed++;
    }
    hc->Counters.SuspWaitWakesCompleted += claimed;
}

/* Serialized powered work, no lock on entry. Takes the controller lock. */
static VOID hcdSuspGateClose(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    PHCD_PIPE pipe;
    XHCI_LOCK_WORD word;
    ULONG dci;
    ULONG mine;

    for (dci = 1; dci < 32; dci++) {
        pipe = hcdSuspPipe(dev, dci);
        if (pipe == NULL) {
            continue;
        }
        XhciControllerLockAcquire(&hc->Hc, &word);
        mine = pipe->SuspendPause ? 0UL : 1UL;
        pipe->SuspendPause = 1;
        XhciControllerLockRelease(&hc->Hc, word);
        if (mine) {
            HcdIoPipePause(hc, pipe);
        }
    }
}

/* Every endpoint the context reads Stopped, not Halted, with TDs on its
 * ring and no pause but the machine's, rung - each stream with work by
 * its Stream ID - then the gate opened. Under the lock the teardown's
 * freeze sets Gone under, as hcd_hub.c's release.
 */
/* Serialized powered work, no lock on entry. Takes the controller lock. */
static VOID hcdSuspGateOpen(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                            ULONG restart)
{
    PHCD_PIPE pipe;
    PHCD_PIPE p;
    XHCI_LOCK_WORD word;
    ULONG state;
    ULONG dci;
    ULONG id;
    ULONG mine;

    for (dci = 1; dci < 32; dci++) {
        pipe = hcdSuspPipe(dev, dci);
        if (pipe == NULL) {
            continue;
        }
        state = restart ? hcdSuspEpState(hc, dev, dci)
                        : XHCI_EP_STATE_DISABLED;
        XhciControllerLockAcquire(&hc->Hc, &word);
        mine = pipe->SuspendPause;
        if (mine && restart && !dev->Gone && !HCD_DEV_FROZEN(dev) &&
            state == XHCI_EP_STATE_STOPPED && !pipe->Halted &&
            pipe->Paused == 1) {
            if (pipe->Queue->Count != 0) {
                pipe->SeqUsed = 1;
                XhciWriteDoorbell(&hc->Hc, dev->SlotId, dci);
            }
            for (id = 1;
                 pipe->Streams != NULL && id <= pipe->Streams->Count; id++) {
                p = pipe->Streams->Pipe[id];
                if (p != NULL && p->Queue->Count != 0) {
                    pipe->SeqUsed = 1;
                    XhciWriteDoorbell(&hc->Hc, dev->SlotId,
                                      XhciStreamDoorbell(dci, id));
                }
            }
        }
        pipe->SuspendPause = 0;
        XhciControllerLockRelease(&hc->Hc, word);
        if (mine) {
            HcdIoPipeResume(hc, pipe);
        }
    }
}

/* One request through the work sequence's control path, its outcome as a step
 * result.
 */
/* Serialized powered work, no lock held or taken. */
static ULONG hcdSuspRequest(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                            UCHAR type, UCHAR request, USHORT value,
                            USHORT index)
{
    ULONG bytes;
    ULONG outcome;

    outcome = HcdThreadControlOutcome(hc, dev, type, request, value, index,
                                      0, &bytes);
    switch (outcome) {
    case HCD_CTL_DONE:
        return XHCI_SUSP_RES_OK;
    case HCD_CTL_STALLED:
        return XHCI_SUSP_RES_STALL;
    case HCD_CTL_ABANDONED:
        return XHCI_SUSP_RES_TIMEOUT;
    default:
        break;
    }
    if (dev->Ep0Stuck || hcdSuspHalted(hc)) {
        return XHCI_SUSP_RES_TIMEOUT;
    }
    return (outcome == HCD_CTL_NOT_SENT) ? XHCI_SUSP_RES_NOT_SENT
                                         : XHCI_SUSP_RES_FAILED;
}

/* SET/CLEAR_FEATURE(DEVICE_REMOTE_WAKEUP), stage A's arm and disarm.
 */
/* Serialized powered work, no lock held or taken. */
static ULONG hcdSuspControl(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                            UCHAR request)
{
    return hcdSuspRequest(hc, dev, HCD_SUSP_RT_DEVICE_OUT, request,
                          HCD_SUSP_FEAT_REMOTE_WAKEUP, 0);
}

/* EP0 busy for the arm: a client's transfer queued, or a stall whose
 * recovery (hcdEp0Quiet's Reset Endpoint) would run past the arm's bound -
 * that recovery is the next pass's, the device ACTIVE again after the
 * refusal.
 */
/* Serialized powered work, no lock on entry. Takes the controller lock. */
static ULONG hcdSuspEp0Queued(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    XHCI_LOCK_WORD word;
    ULONG busy;

    XhciControllerLockAcquire(&hc->Hc, &word);
    busy = (dev->Ep0Queue.Count != 0 || dev->Ep0Halted) ? 1UL : 0UL;
    XhciControllerLockRelease(&hc->Hc, word);
    return busy;
}

/* The arm's EP0: a first attempt is not sent behind a client's
 * transfer; a repeated one waits for EP0's queue to drain within `bound`
 * milliseconds. OK when the arm may be sent, else NOT_SENT.
 */
/* Serialized powered work, no lock on entry. Takes the controller lock. */
static ULONG hcdSuspArmDrain(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                             ULONG bound)
{
    XHCI_DEADLINE budget;
    ULONG drained;

    if (hcdSuspEp0Queued(hc, dev) != 0 && bound == 0) {
        return XHCI_SUSP_RES_NOT_SENT;
    }
    XhciWaitArm(&budget, bound, 1UL);
    drained = 0;
    for (;;) {
        if (hcdSuspEp0Queued(hc, dev) == 0) {
            drained = 1;
            break;
        }
        if (XhciWaitSpent(&budget, "susp.arm.poll.cap")) {
            break;
        }
        HcdSuspDelay((RDCU_HOST *)hc->Host, 1);
        HcdIoDeferred(hc->Host);
    }
    return drained ? XHCI_SUSP_RES_OK : XHCI_SUSP_RES_NOT_SENT;
}

/* Stage A's arm: DEVICE_REMOTE_WAKEUP.
 */
/* Serialized powered work, no lock on entry. */
static ULONG hcdSuspArm(PXHCI_CORE hc, PHCD_USB_DEVICE dev, ULONG bound)
{
    ULONG result;

    result = hcdSuspArmDrain(hc, dev, bound);
    if (result != XHCI_SUSP_RES_OK) {
        return result;
    }
    /* EP0 drained and its gate closed, so the request's own quiet wait
     * finds nothing to wait for. */
    return hcdSuspControl(hc, dev, HCD_SUSP_REQ_SET_FEATURE);
}

/*
 * After the stop, an endpoint whose context's TR Dequeue Pointer has moved
 * past a TD this stop's own Stopped event shows untouched (XhciSuspEdgeStopSeen: a bulk or interrupt TD, the event at its first TRB
 * with nothing moved) is rewound to the ring's software dequeue (that TD's
 * first TRB) by Set TR Dequeue Pointer. Otherwise an interrupt IN queued before
 * suspend can remain stranded while newly posted work completes. The xHCI
 * stop keeps the stopped TRB as the dequeue (xHCI section 4.6.9), so on such a
 * controller the two agree and nothing is sent; QEMU's stop drops a TD in
 * flight and leaves the dequeue past it ("data might be lost"), so the
 * restart's doorbell would find no TD. Without the evidence - control,
 * isochronous, a TD already measured, an event elsewhere or none - the
 * endpoint is left as the controller has it. Returns 0 when a rewind was
 * due and refused: the TD would be stranded again, so the stop reports the
 * uncertain outcome and the device is cycled. HCD_SUSP_REWIND_ABORTED
 * when its Set TR Dequeue aborted cleanly or left - the device's mark set
 * by it (or one already set) - a third outcome, carried by hcdSuspStop as
 * XHCI_SUSP_RES_ABORTED: never restarted, removed by the device-alone
 * path. Thread only.
 */
/* Serialized powered work, no lock on entry. Takes the controller lock. */
static ULONG hcdSuspRewind(PXHCI_CORE hc, PHCD_USB_DEVICE dev, ULONG dci)
{
    PHCD_PIPE pipe;
    XHCI_LOCK_WORD word;
    ULONG offset;
    ULONG ctxPa;
    ULONG rewind;

    pipe = hcdSuspPipe(dev, dci);
    if (pipe == NULL) {
        return 1;
    }
    rewind = 0;
    XhciControllerLockAcquire(&hc->Hc, &word);
    if (pipe->SuspStopUntouched && pipe->Streams == NULL && dci != 1 &&
        pipe->Queue->Count != 0 && pipe->Queue->Head != NULL &&
        XhciEndpointContextOffset(&hc->Hc.Layout, dev->SlotId, dci,
                                  &offset) == XHCI_LAYOUT_OK) {
        /* Endpoint Context dword 2: TR Dequeue Pointer low, DCS in bit 0. */
        ctxPa = XhciCommonAt(&hc->Hc, offset)[2] & ~0xFUL;
        rewind = (ctxPa != XhciRingDequeuePA(pipe->Ring)) ? 1UL : 0UL;
    }
    pipe->SuspStopWatch = 0;
    pipe->SuspStopUntouched = 0;
    XhciControllerLockRelease(&hc->Hc, word);
    if (!rewind) {
        return 1;
    }
    XHCI_DBG_VALUE("hcd: suspend stop rewound, slot/dci",
                   (dev->SlotId << 8) | dci);
    if (!HcdCfgRewind(hc, dev, pipe)) {
        XHCI_DBG_VALUE("hcd: suspend stop rewind refused, slot/dci",
                       (dev->SlotId << 8) | dci);
        if (HCD_DEV_FROZEN(dev)) {
            return HCD_SUSP_REWIND_ABORTED;
        }
        return 0;
    }
    return 1;
}

/* The pipe's Stopped event watched for while its stop is out, and the
 * watch ended. Thread only.
 */
/* Serialized powered work, no lock on entry. Takes the controller lock. */
static VOID hcdSuspStopWatch(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                             ULONG dci)
{
    PHCD_PIPE pipe;
    XHCI_LOCK_WORD word;

    pipe = hcdSuspPipe(dev, dci);
    if (pipe == NULL) {
        return;
    }
    XhciControllerLockAcquire(&hc->Hc, &word);
    pipe->SuspStopWatch = 1;
    pipe->SuspStopUntouched = 0;
    XhciControllerLockRelease(&hc->Hc, word);
}

/* Serialized powered work, no lock on entry. Takes the controller lock. */
static VOID hcdSuspStopUnwatch(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                               ULONG dci)
{
    PHCD_PIPE pipe;
    XHCI_LOCK_WORD word;

    pipe = hcdSuspPipe(dev, dci);
    if (pipe == NULL) {
        return;
    }
    XhciControllerLockAcquire(&hc->Hc, &word);
    pipe->SuspStopWatch = 0;
    pipe->SuspStopUntouched = 0;
    XhciControllerLockRelease(&hc->Hc, word);
}

/* SetFeature(FUNCTION_SUSPEND) to first interface `iface` with `options`
 *, logged.
 */
/* Serialized powered work, no lock held or taken. */
static ULONG hcdSuspFuncSuspend(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                                ULONG iface, ULONG options)
{
    ULONG result;

    result = hcdSuspRequest(hc, dev, HCD_SUSP_RT_IFACE_OUT,
                            HCD_SUSP_REQ_SET_FEATURE,
                            HCD_SUSP_FEAT_FUNC_SUSPEND,
                            (USHORT)(iface | (options << 8)));
    XhciSuspNote(hc, (options != HCD_SUSP_FS_DISARM) ? "susp.ss.arm"
                                                    : "susp.ss.disarm",
                ((dev->SlotId & 0xFFUL) << 24) | (iface << 16) | result);
    return result;
}

/* Serialized powered work, no lock on entry. Takes the controller lock
 * to read the ordered clients and commit each acknowledged interface. */
static ULONG hcdSuspSsFunctions(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                                 ULONG arm)
{
    XHCI_LOCK_WORD word;
    RDCU_XHCI_SUSP_RECEIPT receipt;
    RDCU_XHCI_SUSP_ACTION *action;
    RDCU_XHCI_SUSP_FUNCTION_ACTION *item;
    RDCU_XHCI_SUSP_FUNCTION *f;
    ULONG count;
    ULONG i;
    ULONG iface;
    ULONG want;
    ULONG result;
    ULONG opened;

    hcdSuspReceiptInit(&receipt);
    XhciControllerLockAcquire(&hc->Hc, &word);
    count = hcdSuspReadFacts(hc, dev) ? hc->SuspFacts.Count : 0;
    XhciControllerLockRelease(&hc->Hc, word);
    opened = 0;
    for (i = 0; i < count; i++) {
        f = &hc->SuspFacts.Functions[i];
        if (arm && !f->ArmNow) {
            continue;
        }
        want = arm ? dev->FwCapable & dev->FwFirsts & f->InterfaceMask &
                     ~f->ArmedMask : f->ArmedMask;
        for (iface = 0; iface < 32; iface++) {
            if ((want & (1UL << iface)) == 0) {
                continue;
            }
            if (arm && !opened) {
                XhciControllerLockAcquire(&hc->Hc, &word);
                XhciSuspFwOpen(&dev->Susp);
                XhciControllerLockRelease(&hc->Hc, word);
                opened = 1;
            }
            result = hcdSuspFuncSuspend(hc, dev, iface,
                                        arm ? HCD_SUSP_FS_ARM :
                                              HCD_SUSP_FS_DISARM);
            if (result != XHCI_SUSP_RES_OK) {
                if (arm) {
                    hc->Counters.SsSuspArmRefused++;
                    /* A transport failure may have applied the arm. */
                    if (result == XHCI_SUSP_RES_FAILED) {
                        result = XHCI_SUSP_RES_TIMEOUT;
                    }
                } else {
                    hc->Counters.SsSuspDisarmFailed++;
                }
                return result;
            }
            XhciControllerLockAcquire(&hc->Hc, &word);
            action = hcdSuspActionInit(hc, RDCU_XHCI_SUSP_ACK_ARMED);
            item = hcdSuspFunctionAction(action, f);
            if (arm) {
                item->ArmedSet = 1UL << iface;
                hc->Counters.SsSuspArms++;
            } else {
                item->ArmedClear = 1UL << iface;
                hc->Counters.SsSuspDisarms++;
            }
            hcdSuspCommit(hc, dev, &receipt);
            XhciControllerLockRelease(&hc->Hc, word);
            hcdSuspPublish(hc, dev, &receipt);
            if (receipt.Retry) {
                return XHCI_SUSP_RES_TIMEOUT;
            }
        }
    }
    return XHCI_SUSP_RES_OK;
}

/* Serialized powered work, no lock on entry. Takes the controller lock
 * while draining EP0 and when acknowledging each arm. */
static ULONG hcdSuspSsArm(PXHCI_CORE hc, PHCD_USB_DEVICE dev, ULONG bound)
{
    ULONG result;

    result = hcdSuspArmDrain(hc, dev, bound);
    return result == XHCI_SUSP_RES_OK ? hcdSuspSsFunctions(hc, dev, 1) : result;
}


/* Serialized powered work, controller lock not held. Takes the lock. */
static ULONG hcdSuspStopState(PXHCI_CORE hc, PHCD_USB_DEVICE dev, ULONG dci)
{
    ULONG state;
    ULONG doorbell;

    state = hcdSuspEpState(hc, dev, dci);
    doorbell = state == XHCI_EP_STATE_STOPPED
                 ? xhciEndpointRung(&hc->Hc, dev->SlotId, dci) : 0;
    return XhciTolStopState(state, doorbell);
}

/* Stop Endpoint with SP=1 on every endpoint from DCI `first` the context
 * may still be running: 1 for every one, 2 for stage B's STOP_FUNCS,
 * every one but EP0; each rewound where its stop lost a TD
 * (hcdSuspRewind).
 */
/* Serialized powered work, no lock on entry. Takes the controller lock. */
static ULONG hcdSuspStop(PXHCI_CORE hc, PHCD_USB_DEVICE dev, ULONG first,
                         PULONG refusedDci)
{
    XHCI_TRB trb;
    ULONG control;
    ULONG code;
    ULONG rewound;
    ULONG dci;
    ULONG state;
    ULONG doorbell;

    *refusedDci = 0;
    if (HCD_DEV_FROZEN(dev)) {
        /* A frozen device owns only the Stop from its teardown - never restarted,
         * removed by the device-alone path. */
        return XHCI_SUSP_RES_ABORTED;
    }
    for (dci = first; dci < 32; dci++) {
        if (hcdSuspPipe(dev, dci) == NULL ||
            hcdSuspStopState(hc, dev, dci) != XHCI_EP_STATE_RUNNING) {
            continue;
        }
        hcdSuspStopWatch(hc, dev, dci);
        code = 0;
        if (XhciTrbStopEndpoint(&trb, dev->SlotId, dci, 1) == XHCI_RING_OK) {
            code = HcdThreadCommand(hc, &trb, &control);
        }
        if (code == XHCI_CC_SUCCESS) {
            rewound = hcdSuspRewind(hc, dev, dci);
            if (rewound == HCD_SUSP_REWIND_ABORTED) {
                return XHCI_SUSP_RES_ABORTED;
            }
            if (!rewound) {
                return XHCI_SUSP_RES_TIMEOUT;
            }
            continue;
        }
        hcdSuspStopUnwatch(hc, dev, dci);
        if (code == XHCI_CC_CONTEXT_STATE_ERROR) {
            state = hcdSuspEpState(hc, dev, dci);
            doorbell = state == XHCI_EP_STATE_STOPPED
                         ? xhciEndpointRung(&hc->Hc, dev->SlotId, dci) : 0;
            if (XhciTolStopState(state, doorbell) != XHCI_EP_STATE_RUNNING) {
                continue;
            }
            if (state == XHCI_EP_STATE_STOPPED) {
                *refusedDci = dci;
            }
        }
        if (XhciTolCmdVerdict(code)) {
            /* An aborted or left Stop keeps the reset, as
             * a Stop that never completed always did - hcdCommand requested
             * it for an aborted one (XhciTolAbortKeepsReset), the
             * settlement owes it for a left one - and is uncertain here,
             * never a refusal that restarts the endpoints. */
            return XHCI_SUSP_RES_TIMEOUT;
        }
        return hcdSuspHalted(hc) ? XHCI_SUSP_RES_TIMEOUT
                                 : XHCI_SUSP_RES_FAILED;
    }
    HcdIoDeferred(hc->Host);
    return XHCI_SUSP_RES_OK;
}

/* A hub port request's failure as a step result.
 */
/* Serialized powered work, no lock held or taken. */
static ULONG hcdSuspHubFailed(PXHCI_CORE hc, PHCD_HUB hub)
{
    if (hcdSuspHalted(hc) || hub->Device == NULL || hub->Device->Ep0Stuck) {
        return XHCI_SUSP_RES_TIMEOUT;
    }
    return XHCI_SUSP_RES_FAILED;
}

/* Stage B's window opened just before the U3 request when no arm request
 * opened it: after the stale change is acknowledged, so nothing of an
 * earlier suspension read meanwhile can be latched.
 */
/* Serialized powered work, no lock on entry. Takes the controller lock. */
static VOID hcdSuspFwOpenNow(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    XHCI_LOCK_WORD word;

    XhciControllerLockAcquire(&hc->Hc, &word);
    XhciSuspFwOpen(&dev->Susp);
    XhciControllerLockRelease(&hc->Hc, word);
}

/* The U3 request, its stale change acknowledged first.
 */
/* Serialized powered work, no lock on entry. Takes the controller lock. */
static ULONG hcdSuspU3(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                       PHCD_PORT q)
{
    ULONG portsc;
    ULONG status;
    ULONG change;

    if (q->Hub != NULL && dev->Susp.Ss) {
        /* A SuperSpeed hub port: a stale C_PORT_LINK_STATE cleared,
         * then SetPortFeature(PORT_LINK_STATE) with U3 in wIndex 15:8. */
        if (!HcdHubPortStatus(hc, q->Hub, q->Number, &status, &change)) {
            return hcdSuspHubFailed(hc, q->Hub);
        }
        if ((change & XHCI_SSHUB_C_PORT_LINK_STATE) != 0 &&
            !HcdHubPortFeature(hc, q->Hub, q->Number, 0,
                               XHCI_SSHUB_FEAT_C_PORT_LINK_STATE)) {
            return hcdSuspHubFailed(hc, q->Hub);
        }
        hcdSuspFwOpenNow(hc, dev);
        XhciSuspU3Issued(&dev->Susp);
        if (!HcdHubPortFeature(hc, q->Hub,
                               q->Number | (XHCI_SSHUB_LINK_U3 << 8), 1,
                               XHCI_SSHUB_FEAT_PORT_LINK_STATE)) {
            /* May have taken effect: uncertain, as stage A's. */
            return XHCI_SUSP_RES_TIMEOUT;
        }
        return XHCI_SUSP_RES_OK;
    }
    if (q->Hub == NULL) {
        portsc = XhciReadPortsc(&hc->Hc, q->PortId);
        if (portsc == 0xFFFFFFFFUL) {
            return XHCI_SUSP_RES_TIMEOUT;
        }
        if ((portsc & XHCI_PORTSC_PLC) != 0) {
            XhciWritePortsc(&hc->Hc, q->PortId,
                            XhciPortscClearChanges(portsc, XHCI_PORTSC_PLC));
            portsc = XhciReadPortsc(&hc->Hc, q->PortId);
        }
        if (dev->Susp.Ss) {
            hcdSuspFwOpenNow(hc, dev);
        }
        XhciWritePortsc(&hc->Hc, q->PortId, XhciPortscSuspend(portsc));
        XhciSuspU3Issued(&dev->Susp);
        return XHCI_SUSP_RES_OK;
    }
    if (!HcdHubPortStatus(hc, q->Hub, q->Number, &status, &change)) {
        return hcdSuspHubFailed(hc, q->Hub);
    }
    if ((change & XHCI_HUB_C_PORT_SUSPEND) != 0 &&
        !HcdHubPortFeature(hc, q->Hub, q->Number, 0,
                           XHCI_HUB_FEAT_C_PORT_SUSPEND)) {
        return hcdSuspHubFailed(hc, q->Hub);
    }
    XhciSuspU3Issued(&dev->Susp);
    if (!HcdHubPortFeature(hc, q->Hub, q->Number, 1,
                           XHCI_HUB_FEAT_PORT_SUSPEND)) {
        /* The request may have taken effect though its transfer failed:
         * nothing proves the link still U0, so it is uncertain, never a
         * refusal that would reopen the gate. */
        return XHCI_SUSP_RES_TIMEOUT;
    }
    return XHCI_SUSP_RES_OK;
}

/* The observation or the verification, polled within
 * `bound` milliseconds by an elapsed-time timer.
 */
/* Serialized powered work, no lock on entry. Takes the controller lock. */
static ULONG hcdSuspPoll(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                         PHCD_PORT q, ULONG verify, ULONG bound)
{
    XHCI_DEADLINE budget;
    XHCI_LOCK_WORD word;
    ULONG answer;
    ULONG portsc;
    ULONG status;
    ULONG change;
    ULONG bits;
    ULONG beyond;

    XhciWaitArm(&budget, bound, q->Hub == NULL ? 1UL : HCD_SUSP_HUB_POLL_MS);
    for (;;) {
        if (q->Hub == NULL) {
            portsc = XhciReadPortsc(&hc->Hc, q->PortId);
            if (portsc == 0xFFFFFFFFUL) {
                answer = XHCI_SUSP_RES_TIMEOUT;
                break;
            }
            answer = verify ? XhciSuspVerifyRoot(portsc)
                            : XhciSuspObserveRoot(portsc);
        } else if (dev->Susp.Ss) {
            /* A SuperSpeed hub port: a C_PORT_LINK_STATE read is
             * cleared, its clear failing a timeout; a wake is read only
             * from the latch, emptied at each poll of the observation
             *, a disconnect ahead of it. */
            if (!HcdHubPortStatus(hc, q->Hub, q->Number, &status, &change)) {
                answer = XHCI_SUSP_RES_TIMEOUT;
                break;
            }
            if ((change & XHCI_SSHUB_C_PORT_LINK_STATE) != 0 &&
                !HcdHubPortFeature(hc, q->Hub, q->Number, 0,
                                   XHCI_SSHUB_FEAT_C_PORT_LINK_STATE)) {
                answer = XHCI_SUSP_RES_TIMEOUT;
                break;
            }
            answer = verify ? XhciSuspVerifySsHub(status, change)
                            : XhciSuspObserveSsHub(status, change);
            if (!verify && answer != XHCI_SUSP_RES_DISCONNECT) {
                XhciControllerLockAcquire(&hc->Hc, &word);
                if (XhciSuspFwTake(&dev->Susp, &bits, &beyond)) {
                    hc->Counters.FuncWakeInSequence +=
                        hcdSuspFwNote(hc, dev, bits, beyond,
                                      HCD_SUSP_FW_OBSERVE);
                    answer = XHCI_SUSP_RES_WAKE;
                }
                XhciControllerLockRelease(&hc->Hc, word);
            }
            if (answer != XHCI_SUSP_POLL_AGAIN) {
                XhciSuspNote(hc, "susp.ss.hub",
                            ((q->Hub->Index & 0xFFUL) << 24) |
                                ((q->Number & 0xFFUL) << 16) |
                                ((XhciSsHubLinkState(status) & 0xFUL) << 12) |
                                ((verify ? XHCI_SUSP_STEP_VERIFY
                                         : XHCI_SUSP_STEP_OBSERVE)
                                 << 4) |
                                (answer & 0xFUL));
                if (answer == XHCI_SUSP_RES_OK) {
                    if (verify) {
                        hc->Counters.SsSuspHubResumes++;
                    } else {
                        hc->Counters.SsSuspHubU3++;
                    }
                }
            }
        } else {
            if (!HcdHubPortStatus(hc, q->Hub, q->Number, &status, &change)) {
                answer = hcdSuspHubFailed(hc, q->Hub);
                if (answer == XHCI_SUSP_RES_FAILED) {
                    answer = XHCI_SUSP_RES_TIMEOUT;
                }
                break;
            }
            if ((change & XHCI_HUB_C_PORT_SUSPEND) != 0 &&
                !HcdHubPortFeature(hc, q->Hub, q->Number, 0,
                                   XHCI_HUB_FEAT_C_PORT_SUSPEND)) {
                /* A transport failure stays uncertain whatever the sample
                 * said. */
                answer = XHCI_SUSP_RES_TIMEOUT;
                break;
            }
            answer = verify ? XhciSuspVerifyHub(status, change)
                            : XhciSuspObserveHub(status, change);
        }
        if (answer != XHCI_SUSP_POLL_AGAIN) {
            break;
        }
        if (XhciWaitSpent(&budget, "susp.port.poll.cap")) {
            answer = XHCI_SUSP_RES_EXPIRED;
            break;
        }
        HcdSuspDelay((RDCU_HOST *)hc->Host,
                     (q->Hub == NULL) ? 1UL : HCD_SUSP_HUB_POLL_MS);
    }
    return answer;
}

/* The resume's signal: PLS=Resume at a root port, or
 * ClearPortFeature(PORT_SUSPEND) at a hub port.
 */
/* Serialized powered work, no lock held or taken. */
static ULONG hcdSuspSignal(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                           PHCD_PORT q)
{
    XHCI_LINK_ACTION act;
    ULONG portsc;

    if (dev->Susp.Ss) {
        /* The one U0 write. At a root port for a link in U3 (a
         * host resume) or in Resume (a device's exit the xHC holds); a port
         * in neither is left to VERIFY, which reads U0 or not. At a
         * SuperSpeed hub port SetPortFeature(PORT_LINK_STATE) with U0,
         * which the hub ignores on a link already in U0. */
        if (q->Hub == NULL) {
            portsc = XhciReadPortsc(&hc->Hc, q->PortId);
            if (portsc == 0xFFFFFFFFUL) {
                return XHCI_SUSP_RES_TIMEOUT;
            }
            if (XhciLinkDecide(&q->Link, portsc, XHCI_LINK_WANT_RESUME,
                               &act) == XHCI_LINK_ACT_SET_U0) {
                XhciWritePortsc(&hc->Hc, q->PortId,
                                XhciPortscResumeDone(portsc));
            }
            return XHCI_SUSP_RES_OK;
        }
        if (!HcdHubPortFeature(hc, q->Hub,
                               q->Number | (XHCI_SSHUB_LINK_U0 << 8), 1,
                               XHCI_SSHUB_FEAT_PORT_LINK_STATE)) {
            return hcdSuspHubFailed(hc, q->Hub);
        }
        XhciSuspNote(hc, "susp.ss.hub",
                    ((q->Hub->Index & 0xFFUL) << 24) |
                        ((q->Number & 0xFFUL) << 16) |
                        (XHCI_SUSP_STEP_SIGNAL << 4));
        return XHCI_SUSP_RES_OK;
    }
    if (q->Hub == NULL) {
        portsc = XhciReadPortsc(&hc->Hc, q->PortId);
        if (portsc == 0xFFFFFFFFUL) {
            return XHCI_SUSP_RES_TIMEOUT;
        }
        XhciWritePortsc(&hc->Hc, q->PortId, XhciPortscResumeSignal(portsc));
        return XHCI_SUSP_RES_OK;
    }
    if (!HcdHubPortFeature(hc, q->Hub, q->Number, 0,
                           XHCI_HUB_FEAT_PORT_SUSPEND)) {
        return hcdSuspHubFailed(hc, q->Hub);
    }
    return XHCI_SUSP_RES_OK;
}

/* Serialized powered work, no lock held or taken. */
static ULONG hcdSuspU0(PXHCI_CORE hc, PHCD_PORT q)
{
    ULONG portsc;

    portsc = XhciReadPortsc(&hc->Hc, q->PortId);
    if (portsc == 0xFFFFFFFFUL) {
        return XHCI_SUSP_RES_TIMEOUT;
    }
    XhciWritePortsc(&hc->Hc, q->PortId, XhciPortscResumeDone(portsc));
    return XHCI_SUSP_RES_OK;
}

/* The sequence's end, in the hold that makes its state visible: a STALL's
 * WAIT_WAKEs claimed, then the refusal's latch (XhciSuspLatch's
 * contract), then a due wake claim; a refusal or an uncertain outcome that
 * ended ACTIVE ends the idle episode. Controller lock held.
 */
/* Work, controller lock held. Takes no lock. */
static VOID hcdSuspEndLocked(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                             RDCU_XHCI_SUSP_RECEIPT *receipt)
{
    ULONG claimed;
    ULONG bits;
    ULONG beyond;
    ULONG n;

    /* Take the window's notifications first. A refusal's latch is
     * the wake's claim, ahead of a STALL's claim and the latch,
     * any other end that is not SUSPENDED drops it. */
    if (dev->Susp.State != XHCI_SUSP_SUSPENDED &&
        XhciSuspFwTake(&dev->Susp, &bits, &beyond)) {
        if (dev->Susp.State == XHCI_SUSP_ACTIVE &&
            dev->Susp.Outcome == XHCI_SUSP_OUT_REFUSED) {
            hc->Counters.FuncWakeInSequence +=
                hcdSuspFwNote(hc, dev, bits, beyond, HCD_SUSP_FW_REFUSAL);
            claimed = hcdSuspClaimWakes(hc, dev, 1, hc->WakeSeq, receipt);
            hc->Counters.SuspWakeEvents++;
            if (claimed == 0) {
                hc->Counters.SuspWakeUnclaimed++;
            }
            hc->Counters.SuspWaitWakesCompleted += claimed;
        } else {
            hc->Counters.FuncWakeIgnored +=
                hcdSuspFwNote(hc, dev, bits, beyond, HCD_SUSP_FW_DROPPED);
        }
    }
    hcdSuspFwDrainLocked(hc, dev);
    if (dev->Susp.State == XHCI_SUSP_ACTIVE &&
        dev->Susp.Outcome == XHCI_SUSP_OUT_REFUSED &&
        dev->Susp.Reason == XHCI_SUSP_WHY_STALL) {
        (VOID)hcdSuspClaimWakes(hc, dev, 0, 0, receipt);
    }
    if (dev->Susp.LatchDue) {
        n = hcdSuspReadSlots(hc, dev);
        XhciSuspLatch(&dev->Susp, hc->SuspFuncs, n);
    }
    hcdSuspClaimDue(hc, dev, receipt);
    if (dev->Susp.State == XHCI_SUSP_ACTIVE &&
        (dev->Susp.Outcome == XHCI_SUSP_OUT_REFUSED ||
         dev->Susp.Outcome == XHCI_SUSP_OUT_UNCERTAIN) &&
        XhciSuspEpisodeEnds(XHCI_SUSP_EPI_REFUSED)) {
        hcdSuspAction(hc, dev, RDCU_XHCI_SUSP_END_IDLE_EPISODE,
                      receipt);
    }
}

/*
 * Run the sequence whose first step `step` (with its wait `wait`) the
 * caller began from link state `old` (read before XhciSuspBegin, for the
 * log line), to its end. Returns the outcome. The host actions a claim takes
 * are completed between steps, outside the lock.
 */
/* Serialized powered work, no lock on entry. Takes the controller lock. */
static ULONG hcdSuspRun(PXHCI_CORE hc, PHCD_USB_DEVICE dev, ULONG step,
                        ULONG wait, ULONG old,
                        RDCU_U32 group, RDCU_U32 generation)
{
    RDCU_XHCI_SUSP_RECEIPT receipt;
    PHCD_PORT q;
    XHCI_LOCK_WORD word;
    ULONG result;
    ULONG refusedDci;

    refusedDci = 0;
    q = hcdSuspPort(hc, dev);
    while (step != XHCI_SUSP_STEP_END) {
        result = XHCI_SUSP_RES_TIMEOUT;
        if (q == NULL || hcdSuspHalted(hc)) {
            result = XHCI_SUSP_RES_TIMEOUT;
        } else {
            if (step == XHCI_SUSP_STEP_RESTART ||
                (step == XHCI_SUSP_STEP_DISARM && dev->Susp.Ss)) {
                hcdSuspHold(hc, wait);
            }
            if (step == XHCI_SUSP_STEP_DISARM ||
                step == XHCI_SUSP_STEP_RESTART) {
                /* Check again while paused and before rollback rings EP0
                 * or the queued transfers. Those doorbells are new evidence. */
                if (refusedDci != 0 &&
                    hcdSuspEpState(hc, dev, refusedDci) == XHCI_EP_STATE_STOPPED) {
                    xhciEndpointForget(&hc->Hc, dev->SlotId, refusedDci);
                }
                refusedDci = 0;
            }
            switch (step) {
            case XHCI_SUSP_STEP_GATE:
                hcdSuspGateClose(hc, dev);
                result = XHCI_SUSP_RES_OK;
                break;
            case XHCI_SUSP_STEP_STOP_FUNCS:
                result = hcdSuspStop(hc, dev, 2, &refusedDci);
                break;
            case XHCI_SUSP_STEP_ARM:
                if (dev->Susp.Ss) {
                    result = hcdSuspSsArm(hc, dev, wait);
                    break;
                }
                result = hcdSuspArm(hc, dev, wait);
                if (result == XHCI_SUSP_RES_OK) {
                    hc->Counters.SuspArms++;
                }
                break;
            case XHCI_SUSP_STEP_STOP:
                result = hcdSuspStop(hc, dev, 1, &refusedDci);
                break;
            case XHCI_SUSP_STEP_U3:
                result = hcdSuspU3(hc, dev, q);
                break;
            case XHCI_SUSP_STEP_OBSERVE:
                result = hcdSuspPoll(hc, dev, q, 0, wait);
                break;
            case XHCI_SUSP_STEP_SIGNAL:
                hcdSuspHold(hc, wait);
                result = hcdSuspSignal(hc, dev, q);
                break;
            case XHCI_SUSP_STEP_U0:
                hcdSuspHold(hc, wait);
                result = hcdSuspU0(hc, q);
                break;
            case XHCI_SUSP_STEP_VERIFY:
                result = hcdSuspPoll(hc, dev, q, 1, wait);
                break;
            case XHCI_SUSP_STEP_RECOVERY:
                hcdSuspHold(hc, wait);
                result = XHCI_SUSP_RES_OK;
                break;
            case XHCI_SUSP_STEP_DISARM:
                if (dev->Susp.Ss) {
                    result = hcdSuspSsFunctions(hc, dev, 0);
                    break;
                }
                result = hcdSuspControl(hc, dev, HCD_SUSP_REQ_CLEAR_FEATURE);
                if (result == XHCI_SUSP_RES_OK) {
                    hc->Counters.SuspDisarms++;
                }
                break;
            case XHCI_SUSP_STEP_RESTART:
                hcdSuspGateOpen(hc, dev, 1);
                result = XHCI_SUSP_RES_OK;
                break;
            default:
                break;
            }
        }
        hcdSuspReceiptInit(&receipt);
        XhciControllerLockAcquire(&hc->Hc, &word);
        if (dev->Susp.Ss) {
            /* At SuperSpeed Armed is the clients' armed masks, reported
             * before the step's result, whatever the step. */
            XhciSuspSsArmed(&dev->Susp, hcdSuspArmedAll(hc, dev) != 0);
        }
        step = XhciSuspAdvance(&dev->Susp, result, hc->SuspClockMs, &wait);
        if (step == XHCI_SUSP_STEP_END) {
            hcdSuspEndLocked(hc, dev, &receipt);
        } else {
            hcdSuspClaimDue(hc, dev, &receipt);
            hcdSuspFwDrainLocked(hc, dev);
        }
        XhciControllerLockRelease(&hc->Hc, word);
        hcdSuspPublish(hc, dev, &receipt);
    }
    XHCI_DBG_VALUE("hcd: suspend sequence, slot/kind/outcome/state",
                   (dev->SlotId << 24) | (dev->Susp.Kind << 16) |
                       (dev->Susp.Outcome << 8) | dev->Susp.State);
    switch (dev->Susp.Outcome) {
    case XHCI_SUSP_OUT_SUSPENDED:
        hc->Counters.SuspSuspended++;
        break;
    case XHCI_SUSP_OUT_ACTIVE:
        hc->Counters.SuspActive++;
        break;
    case XHCI_SUSP_OUT_REFUSED:
        hc->Counters.SuspRefused++;
        hc->Counters.SuspRefusedReason = dev->Susp.Reason;
        break;
    case XHCI_SUSP_OUT_UNCERTAIN:
        hc->Counters.SuspUncertain++;
        break;
    case XHCI_SUSP_OUT_GONE:
        hc->Counters.SuspGone++;
        break;
    case XHCI_SUSP_OUT_ALONE:
        hc->Counters.SuspUncertain++;
        break;
    default:
        break;
    }
    /* The sequence log: the presentation group, the old and new link state, the kind,
     * the outcome and the reason, then the controller's epoch. */
    XhciSuspNote(hc, "susp.seq",
                ((group & 0xFFFUL) << 20) |
                    ((old & 0xFUL) << 16) | ((dev->Susp.State & 0xFUL) << 12) |
                    ((dev->Susp.Kind & 0xFUL) << 8) |
                    ((dev->Susp.Outcome & 0xFUL) << 4) |
                    (dev->Susp.Reason & 0xFUL));
    XhciSuspNote(hc, "susp.seq.epoch", hc->PowerEpoch);
    switch (dev->Susp.State) {
    case XHCI_SUSP_ACTIVE:
        XhciControllerLockAcquire(&hc->Hc, &word);
        RdcuXhciCfgLinkReadyLocked(RdcuXhciDevHandle(dev));
        XhciControllerLockRelease(&hc->Hc, word);
        break;
    case XHCI_SUSP_RECOVERING:
    case XHCI_SUSP_GONE:
        if (dev->Susp.Outcome == XHCI_SUSP_OUT_ALONE) {
            /* The rewind aborted or left - the device fails alone, cycled once
             * through hcdCfgFault's step (a hub keeps the reset), not by
             * the uncertain outcome's cycle a later resume could race. */
            (VOID)HcdCfgFaultMarked(hc, dev);
            break;
        }
        if (!hcdSuspHalted(hc)) {
            /* The device cycle re-establishes it, or takes a device the
             * machine saw leave off its port when the port's own
             * processing would not (a PED loss with CCS kept): either way
             * the old device is dropped and its slots settled at the
             * unlink. Named by its presentation generation,
             * so a replacement is not touched. */
            HcdEnumCycle(hc, dev->Location, generation);
        }
        break;
    default:
        break;
    }
    return dev->Susp.Outcome;
}

/*
 * One decision for one device, and what it begins, in one hold:
 * the slots copied, decided, written back, the completions claimed,
 * and a suspend begun. Returns whether a sequence ran.
 */
/* Serialized powered work, no lock on entry. Takes the controller lock. */
static ULONG hcdSuspDecideOne(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    PXHCI_SUSP_FUNC funcs;
    XHCI_SUSP_DECISION d;
    RDCU_XHCI_SUSP_RECEIPT receipt;
    RDCU_XHCI_SUSP_FACTS *facts;
    PHCD_PORT q;
    XHCI_LOCK_WORD word;
    ULONG step;
    ULONG wait;
    ULONG kind;
    ULONG old;
    ULONG bits;
    ULONG beyond;
    ULONG n;
    RDCU_U32 group;
    RDCU_U32 generation;

    facts = &hc->SuspFacts;
    funcs = hc->SuspFuncs;
    hcdSuspReceiptInit(&receipt);
    step = XHCI_SUSP_STEP_END;
    wait = 0;
    kind = 0;
    q = hcdSuspPort(hc, dev);
    XhciControllerLockAcquire(&hc->Hc, &word);

    /* Take the latch first, before the slots are read. Bits for a
     * SUSPENDED device are its wake event, claimed in this hold, and the
     * wake begins below in the same hold, so a D0 that arrived meanwhile
     * cannot begin a resume that would close the window over it. */
    if (XhciSuspFwTake(&dev->Susp, &bits, &beyond)) {
        if (dev->Susp.State == XHCI_SUSP_SUSPENDED &&
            XhciSuspEvidence(&dev->Susp, XHCI_SUSP_EV_WAKE)) {
            hc->Counters.FuncWakeAsEvent +=
                hcdSuspFwNote(hc, dev, bits, beyond, HCD_SUSP_FW_EVENT);
            hcdSuspClaimDue(hc, dev, &receipt);
            dev->SuspWakeDue = 1;
        } else {
            hc->Counters.FuncWakeIgnored +=
                hcdSuspFwNote(hc, dev, bits, beyond, HCD_SUSP_FW_DROPPED);
        }
    }
    hcdSuspFwDrainLocked(hc, dev);
    if (dev->SuspWakeDue && dev->Susp.State == XHCI_SUSP_SUSPENDED) {
        /* This episode already owns the link. A missing vote must not
         * suppress its wake or change the protocol it suspended with. */
        dev->SuspWakeDue = 0;
        kind = XHCI_SUSP_RUN_WAKE;
        hc->Counters.SuspWakesBegun++;
        old = dev->Susp.State;
        step = XhciSuspBegin(&dev->Susp, kind, 0, 0, hc->SuspClockMs, &wait);
        n = hcdSuspReadFacts(hc, dev);
        group = n ? facts->Group : 0;
        generation = n ? facts->Generation : 0;
        hcdSuspFwDrainLocked(hc, dev);
        XhciControllerLockRelease(&hc->Hc, word);
        hcdSuspPublish(hc, dev, &receipt);
        (VOID)hcdSuspRun(hc, dev, step, wait, old, group, generation);
        return 1;
    }
    dev->SuspWakeDue = 0;
    if (!hcdSuspReadFacts(hc, dev) || facts->ClientHub ||
        facts->SpeedClass > RDCU_SPEED_SUPER_PLUS) {
        XhciControllerLockRelease(&hc->Hc, word);
        hcdSuspPublish(hc, dev, &receipt);
        return 0;
    }
    group = facts->Group;
    generation = facts->Generation;
    dev->Susp.Ss = facts->SpeedClass == RDCU_SPEED_SUPER ||
                   facts->SpeedClass == RDCU_SPEED_SUPER_PLUS;
    n = hcdSuspLoadSlots(hc, dev);
    (VOID)XhciSuspDecide(&dev->Susp, funcs, n, hc->PowerEpoch,
                         hc->PowerDown, &d);
    hcdSuspApply(hc, dev, n, &receipt);
    old = dev->Susp.State;
    if (q != NULL && d.Do != XHCI_SUSP_DO_NONE) {
        dev->Susp.Generation = q->ConnectGen;
        dev->Susp.Root = (q->Hub == NULL) ? 1UL : 0UL;
        if (d.Do == XHCI_SUSP_DO_SUSPEND) {
            kind = XHCI_SUSP_RUN_SUSPEND;
            hc->Counters.SuspSuspendsBegun++;
            step = XhciSuspBegin(&dev->Susp, kind, d.ArmIntent, 0,
                                 hc->SuspClockMs, &wait);
        } else {
            kind = XHCI_SUSP_RUN_RESUME;
            hc->Counters.SuspResumesBegun++;
            step = XhciSuspBegin(&dev->Susp, kind, 0,
                                 d.Do == XHCI_SUSP_DO_REARM ? 1UL : 0UL,
                                 hc->SuspClockMs, &wait);
        }
    }
    if (kind == 0) {
        /* No sequence: a batch of idle callbacks, when 6.2's readiness
         * holds (it asks the link ACTIVE). */
        hcdSuspAction(hc, dev, RDCU_XHCI_SUSP_TRY_IDLE_BATCH, &receipt);
    }
    hcdSuspFwDrainLocked(hc, dev);
    XhciControllerLockRelease(&hc->Hc, word);
    hcdSuspPublish(hc, dev, &receipt);
    if (kind == 0) {
        return 0;
    }
    (VOID)hcdSuspRun(hc, dev, step, wait, old, group, generation);
    return 1;
}

/* The pass over every device. Thread only, powered.
 */
/* Serialized powered work, no lock on entry. */
VOID XhciSuspService(PXHCI_CORE hc)
{
    PHCD_USB_DEVICE dev;
    ULONG slot;
    ULONG i;

    if (!hc->SuspOn || !hc->RootHubStarted) {
        return;
    }
    for (slot = 1; slot <= XHCI_MAX_SLOTS; slot++) {
        for (i = 0; i < HCD_SUSP_PASSES; i++) {
            if (hcdSuspHalted(hc)) {
                return;
            }
            dev = hc->SlotDevice[slot];
            if (dev == NULL || dev->Gone || dev->Hub != NULL ||
                HCD_DEV_FROZEN(dev)) {
                break;
            }
            if (!hcdSuspDecideOne(hc, dev)) {
                break;
            }
        }
    }
}

/* Whether the machine owns the device on port q now (any state but
 * ACTIVE and GONE). Thread only.
 */
/* Serialized powered work, no lock held or taken. */
static PHCD_USB_DEVICE hcdSuspOwner(PXHCI_CORE hc, PHCD_PORT q)
{
    PHCD_USB_DEVICE dev;

    dev = q->Device;
    if (!hc->SuspOn || dev == NULL || dev->Gone ||
        dev->Susp.State == XHCI_SUSP_ACTIVE ||
        dev->Susp.State == XHCI_SUSP_GONE) {
        return NULL;
    }
    return dev;
}

/* Serialized powered work, no lock held or taken. */
ULONG XhciSuspOwnsPort(PXHCI_CORE hc, PHCD_PORT q)
{
    return hcdSuspOwner(hc, q) != NULL;
}

/* One classified sample to the machine; a wake event's claim in the same
 * hold, its sequence owed to the pass.
 */
/* Serialized powered work, no lock on entry. Takes the controller lock. */
static VOID hcdSuspSample(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                          ULONG event)
{
    RDCU_XHCI_SUSP_RECEIPT receipt;
    ULONG cycle;
    RDCU_U32 generation;
    XHCI_LOCK_WORD word;

    hcdSuspReceiptInit(&receipt);
    cycle = 0;
    generation = 0;
    XhciControllerLockAcquire(&hc->Hc, &word);
    if (event == XHCI_SUSP_EV_STALE) {
        hc->Counters.SuspStaleSamples++;
    }
    if (XhciSuspEvidence(&dev->Susp, event)) {
        hcdSuspClaimDue(hc, dev, &receipt);
        dev->SuspWakeDue = 1;
    }
    hcdSuspFwDrainLocked(hc, dev);
    if (event == XHCI_SUSP_EV_DISCONNECT &&
        dev->Susp.State == XHCI_SUSP_GONE && hcdSuspReadFacts(hc, dev)) {
        cycle = 1;
        generation = hc->SuspFacts.Generation;
    }
    XhciControllerLockRelease(&hc->Hc, word);
    hcdSuspPublish(hc, dev, &receipt);
    if (cycle) {
        HcdEnumCycle(hc, dev->Location, generation);
    }
    if (dev->SuspWakeDue) {
        RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
    }
}

/* The root port's acknowledgement hands its sample over: PORTSC as
 * read, the change bits acknowledged. Connection processing goes on
 * unchanged after it.
 */
/* Serialized powered work, no lock on entry. Takes the controller lock. */
VOID XhciSuspRootSample(PXHCI_CORE hc, PHCD_PORT q, ULONG portsc,
                       ULONG acked)
{
    PHCD_USB_DEVICE dev;

    dev = hcdSuspOwner(hc, q);
    if (dev == NULL) {
        return;
    }
    hcdSuspSample(hc, dev,
                  XhciSuspRootEvidence(&dev->Susp, portsc, acked,
                                       q->ConnectGen));
}

/* Serialized powered work, no lock on entry. Takes the controller lock. */
static VOID hcdSuspLost(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    XHCI_LOCK_WORD word;
    ULONG present;
    RDCU_U32 generation;

    XhciControllerLockAcquire(&hc->Hc, &word);
    XhciSuspUncertain(&dev->Susp);
    dev->SuspWakeDue = 0;
    hcdSuspFwDrainLocked(hc, dev);
    present = hcdSuspReadFacts(hc, dev);
    generation = present ? hc->SuspFacts.Generation : 0;
    XhciControllerLockRelease(&hc->Hc, word);
    if (present && !hcdSuspHalted(hc)) {
        HcdEnumCycle(hc, dev->Location, generation);
    }
}

/* A USB 2.0 hub port's finished resume handed over. `acked` the
 * change bits whose clear the hub took; when C_PORT_SUSPEND was seen and
 * its clear failed (`lost`), the hub may have taken it and report no more:
 * the wake would be stranded, so the device is uncertain and cycled, its
 * gate kept closed.
 */
/* Serialized powered work, no lock on entry. Takes the controller lock. */
VOID XhciSuspHubSample(PXHCI_CORE hc, PHCD_PORT q, ULONG status,
                      ULONG acked, ULONG lost)
{
    PHCD_USB_DEVICE dev;

    dev = hcdSuspOwner(hc, q);
    if (dev == NULL) {
        return;
    }
    if (lost) {
        hcdSuspLost(hc, dev);
        return;
    }
    hcdSuspSample(hc, dev,
                  XhciSuspHubEvidence(&dev->Susp, status, acked,
                                      q->ConnectGen));
}

/* A SuperSpeed hub port's sample handed over by its look: `acked`
 * the change bits whose clear the hub took. A finished U3 exit is never a
 * wake here; a C_PORT_LINK_STATE whose clear failed (`lost`) leaves the
 * link's state unknown - uncertain at once, then the cycle - as stage A's
 * lost C_PORT_SUSPEND.
 */
/* Serialized powered work, no lock on entry. Takes the controller lock. */
VOID XhciSuspSsHubSample(PXHCI_CORE hc, PHCD_PORT q, ULONG status,
                        ULONG acked, ULONG lost)
{
    PHCD_USB_DEVICE dev;

    dev = hcdSuspOwner(hc, q);
    if (dev == NULL) {
        return;
    }
    if (lost) {
        hcdSuspLost(hc, dev);
        return;
    }
    hcdSuspSample(hc, dev,
                  XhciSuspSsHubEvidence(&dev->Susp, status, acked,
                                        q->ConnectGen));
}

/*
 * A Device Notification Event for slot `slotId`, from the deferred event hook
 * with the switch on: a FUNCTION_WAKE for a device record is
 * latched while its window is open and the work entry woken, or counted as
 * closed at receipt and dropped; another type, or a slot with no record,
 * is dropped. The record is the one SlotDevice[] names now, under this
 * lock: a record leaves it under the lock before it is freed, and a new
 * device's is entered only after its Enable Slot.
 */
/* Deferred, controller lock held. Takes no lock. */
VOID XhciSuspNotificationLocked(PXHCI_CORE hc, ULONG slotId, ULONG type,
                               ULONG iface)
{
    PHCD_USB_DEVICE dev;

    dev = NULL;
    if (slotId >= 1 && slotId <= XHCI_MAX_SLOTS &&
        slotId <= hc->Hc.Layout.MaxSlotsEn) {
        dev = hc->SlotDevice[slotId];
    }
    if (type != XHCI_DN_TYPE_FUNCTION_WAKE || dev == NULL) {
        hc->Counters.DevNotifyDropped++;
        return;
    }
    hc->Counters.FuncWakeEvents++;
    if (XhciSuspFwReceive(&dev->Susp, iface)) {
        RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
        return;
    }
    hc->Counters.FuncWakeClosed++;
    hcdSuspNoteLocked(hc, "susp.fw",
                      ((slotId & 0xFFUL) << 24) | ((iface & 0xFFUL) << 16) |
                          (0xFFUL << 8) | ((dev->Susp.State & 0xFUL) << 4) |
                          HCD_SUSP_FW_CLOSED);
}

/* The bits set in a mask.
 */
/* Any context and lock state. Takes no lock. */
static ULONG hcdSuspCount(ULONG mask)
{
    ULONG n;

    n = 0;
    while (mask != 0) {
        mask &= mask - 1;
        n++;
    }
    return n;
}

/*
 * The exit, from every return. `ok` the transaction configured the
 * device with the nonzero configuration `config` (`length` bytes, the one
 * SET_CONFIGURATION sent): the first interface of each of its USB 3
 * functions is read with one GetStatus(interface) - the device ACTIVE, a
 * configuration changes run on the work sequence - and the capable ones
 * kept. Any other exit leaves both masks 0. Either way, in the hold that
 * writes them, the host claims wait-wake requests left without a wake function.
 * The receipt is published after unlock.
 */
/* Serialized powered work, no lock on entry. Takes the controller lock. */
VOID XhciSuspCfgExit(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                    const UCHAR *config, ULONG length, ULONG ok)
{
    RDCU_XHCI_SUSP_RECEIPT receipt;
    PUCHAR s;
    XHCI_LOCK_WORD word;
    ULONG firsts;
    ULONG beyond;
    ULONG capable;
    ULONG failed;
    ULONG reads;
    ULONG bytes;
    ULONG outcome;
    ULONG iface;

    if (!hcdSuspCfgServes(hc, dev)) {
        return;
    }
    hcdSuspReceiptInit(&receipt);
    firsts = 0;
    beyond = 0;
    capable = 0;
    failed = 0;
    reads = 0;
    if (ok && config != NULL &&
        XhciFuncFirsts(config, length, &firsts, &beyond) != XHCI_FUNC_OK) {
        firsts = 0;
        beyond = 0;
    }
    if (!ok) {
        firsts = 0;
        beyond = 0;
    }
    if (beyond) {
        hc->Counters.SsSuspFarInterfaces++;
    }
    s = (PUCHAR)hc->ScratchVa;
    for (iface = 0; iface < 32; iface++) {
        if ((firsts & (1UL << iface)) == 0) {
            continue;
        }
        if (dev->Ep0Stuck || hcdSuspHalted(hc)) {
            /* A timeout follows the normal EP0 rules: nothing
             * more is sent, and what was not read is not capable. */
            failed++;
            continue;
        }
        bytes = 0;
        outcome = HcdThreadControlOutcome(hc, dev, HCD_SUSP_RT_IFACE_IN,
                                          HCD_SUSP_REQ_GET_STATUS, 0,
                                          (USHORT)iface, 2, &bytes);
        if (outcome == HCD_CTL_DONE && bytes >= 2) {
            reads++;
            if ((s[0] & HCD_SUSP_FWR_CAPABLE) != 0) {
                capable |= 1UL << iface;
            }
        } else {
            /* A STALL, a failure or a short answer: not capable. */
            failed++;
        }
    }
    hc->Counters.SsSuspCapReads += reads;
    hc->Counters.SsSuspCapFailed += failed;
    hc->Counters.SsSuspCapable += hcdSuspCount(capable);
    XhciControllerLockAcquire(&hc->Hc, &word);
    dev->FwFirsts = firsts;
    dev->FwCapable = capable;
    hcdSuspAction(hc, dev, RDCU_XHCI_SUSP_CAPABILITY_CHANGED, &receipt);
    hc->Counters.SsSuspCapSettled += receipt.ClaimedWake;
    XhciControllerLockRelease(&hc->Hc, word);
    hcdSuspPublish(hc, dev, &receipt);
    XhciSuspNote(hc, "susp.ss.cap",
                ((dev->SlotId & 0xFFUL) << 24) |
                    ((hcdSuspCount(firsts) & 0xFFUL) << 16) |
                    ((hcdSuspCount(capable) & 0xFFUL) << 8) |
                    (failed & 0xFFUL));
}

/* Deferred or work, controller lock held. Count drops before the link
 * record can leave the slot or its next window can open. */
static VOID hcdSuspFwDrainLocked(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    hc->Counters.FuncWakeIgnored += dev->Susp.FwDropped;
    dev->Susp.FwDropped = 0;
}

/* Serialized work, no lock held or taken. The device is unpublished. */
VOID XhciSuspDeviceInit(PHCD_USB_DEVICE dev, PHCD_PORT port)
{
    XhciSuspLinkInit(&dev->Susp, port->Hub == NULL, port->ConnectGen);
    dev->SuspWakeDue = 0;
    dev->FwFirsts = 0;
    dev->FwCapable = 0;
    dev->FwArmedAll = 0;
}

/* Deferred or work under the controller lock, or serialized work with
 * records stable. Takes no lock. */
ULONG XhciSuspLinkActive(PHCD_USB_DEVICE dev)
{
    return dev->Susp.State == XHCI_SUSP_ACTIVE;
}

/* Deferred or work under the controller lock, or serialized work with
 * records stable. Takes no lock. */
RDCU_BOOL XhciSuspDefers(PHCD_USB_DEVICE dev, RDCU_BOOL abortOnly)
{
    return dev != NULL && dev->Susp.State != XHCI_SUSP_ACTIVE && !abortOnly;
}

/* Work, controller lock held. A departing link can leave a closed
 * notification window with drops still to credit. */
VOID XhciSuspDeviceGone(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    XhciSuspGone(&dev->Susp);
    dev->SuspWakeDue = 0;
    hcdSuspFwDrainLocked(hc, dev);
}

/* Serialized work, no lock held or taken. Configuration may precede
 * presentation, so use the device's decoded speed. */
static ULONG hcdSuspCfgServes(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    ULONG cls;

    if (!hc->SuspOn || dev->Gone || dev->Hub != NULL ||
        HCD_DEV_FROZEN(dev)) {
        return 0;
    }
    cls = HcdDeviceSpeedClass(hc, dev);
    return (cls == XHCI_SPEED_SUPER) ? 1UL : 0UL;
}

/* Serialized work, no lock on entry. Clear capability under the
 * controller lock so admission refuses wake while configuration changes. */
VOID XhciSuspCfgEnter(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    XHCI_LOCK_WORD word;

    if (!hcdSuspCfgServes(hc, dev)) {
        return;
    }
    XhciControllerLockAcquire(&hc->Hc, &word);
    dev->FwFirsts = 0;
    dev->FwCapable = 0;
    XhciControllerLockRelease(&hc->Hc, word);
}

/* Lifecycle context, controller lock held. Move the epoch before stale
 * host requests are settled and keep admission down until service resumes. */
VOID XhciSuspControllerDownLocked(PXHCI_CORE hc)
{
    hc->PowerEpoch++;
    hc->PowerDown = 1;
}

/* Serialized powered work, no lock on entry. Takes the controller lock
 * to reopen admission. */
VOID XhciSuspControllerUp(PXHCI_CORE hc)
{
    XHCI_LOCK_WORD word;

    if (!hc->PowerDown) {
        return;
    }
    XhciControllerLockAcquire(&hc->Hc, &word);
    hc->PowerDown = 0;
    XhciControllerLockRelease(&hc->Hc, word);
}

/* Start/work, no lock on entry. Publish switch and counters together
 * before the controller enables Function Wake notifications. */
void XhciSuspConfigure(PXHCI_CORE hc, RDCU_U32 found, RDCU_U32 value,
                       RDCU_BOOL hostReady)
{
    XHCI_LOCK_WORD word;

    if (hc == NULL) {
        return;
    }
    XhciControllerLockAcquire(&hc->Hc, &word);
    hc->Counters.SuspSwitchRead = found;
    hc->SuspOn = (found == RDCU_XHCI_SUSP_DWORD && value == 1 && hostReady);
    hc->Counters.SuspSwitch = hc->SuspOn;
    XhciControllerLockRelease(&hc->Hc, word);
}
