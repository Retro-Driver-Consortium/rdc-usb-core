/*
 * xhci_devev.c - the device layer the core calls into (xhci_hw.h, the
 * XhciSlot* and XhciRootHub* contracts): the command completions handed to
 * the waiter, the slot-fatal marks, the Transfer Events matched to the
 * pipes' queues and retired to the transfer path, the stream trace, the
 * soft retry's replay, the stop's settle, the save gate over the pipes,
 * the invalidation and the root ports' change marks. Moved from the bus
 * driver's own file, rdc-usb-windows's src/wdm (rdcu_hcd_dev.c), by
 * scripts/arrival/hcd-ranges.json (rdc-usb-windows's executor note,
 * section 12.6); its code is unchanged but for the core's state in place
 * of the host's controller structure, the calls to the host through its
 * handle (xhci_devev.h), and selective suspend's two reaches handed to the
 * unit's edge (xhci_suspedge.h).
 *
 * What stays with the host: whether requests wait for a pipe's record (its
 * list of them), the system time in the notes' units, and the paths these
 * functions hand retired transfers to (the transfer path's done list and
 * completion pass, the hub's and Bulk-Only's own), until they move.
 *
 * Context: each function carries the contract of xhci_hw.h it implements,
 * and none blocks.
 */

#include "xhci_hw.h"
#include "xhci_xfer.h"
#include "xhci_dbg.h"
#include "xhci_core.h"
#include "xhci_stream.h"
#include "xhci_tol.h"
#include "xhci_devcall.h"
#include "xhci_reset.h"
#include "xhci_devev.h"
#include "xhci_hubctl.h"
#include "xhci_enumctl.h"
#include "xhci_xferio.h"
#include "xhci_botctl.h"
#include "xhci_suspedge.h"

/* The kit's macro, for the build host, whose suites have no DDK. */
#ifndef UNREFERENCED_PARAMETER
#define UNREFERENCED_PARAMETER(p) ((VOID)(p))
#endif

/* ----------------------------------------------------------------------- */
/* Slots and commands                                                       */
/* ----------------------------------------------------------------------- */

/* HCRST has completed (xhci_init.c): no slot, ring or TD the previous run
 * held is followed any more, which is the proof an invalidation raised on a
 * controller not shown halted waits for (XhciSlotInvalidateAll). IRQL:
 * <= DISPATCH_LEVEL (init sequence), controller lock released. */
VOID XhciSlotInit(PXHCI_EXTENSION ext)
{
    PXHCI_CORE hc;
    XHCI_LOCK_WORD oldIrql;

    hc = XhciCoreFromExt(ext);
    XhciControllerLockAcquire(ext, &oldIrql);
    hc->SlotsUnproven = 0;
    /* Every slot went
     * with the HCRST, so a left command's debt, its settlement and the
     * Enable Slot hold end here, whatever was left; a device's own mark
     * stays for its reconciliation. */
    HcdEnumLeftHcrstLocked(hc);
    /* A proof is for the
     * invalidation it proved; an HCRST ends it. */
    ext->Retry.ReleaseProved = 0;
    XhciControllerLockRelease(ext, oldIrql);
}

/* A slot command's Command Completion Event, from the event DPC. IRQL:
 * DISPATCH_LEVEL. */
VOID XhciSlotCommandEvent(PXHCI_EXTENSION ext, ULONG completionCode,
                          ULONG control)
{
    PXHCI_CORE hc;

    hc = XhciCoreFromExt(ext);
    hc->CmdDoneCode = completionCode;
    hc->CmdDoneControl = control;
    hc->CmdDoneLost = 0;
    /* The engine recorded the matched TRB before calling here
     * (xhciCommandCompleted); the waiter takes only its own (rdcu_hcd_enum.c). */
    hc->CmdDonePA = ext->LastCommandTrbPA;
    /* A left
     * command's completion, matched by its TRB and generation, recorded
     * with its code and Slot ID for the thread's settlement pass. */
    if (hc->Left.Owed == XHCI_LEFT_OWED &&
        hc->Left.End == XHCI_LEFT_HOW_NONE &&
        ext->LastCommandTrbPA == hc->Left.PA &&
        ext->CommandGeneration == hc->Left.Gen) {
        hc->Left.End = XHCI_LEFT_HOW_DONE;
        hc->Left.Code = completionCode;
        hc->Left.SlotId = XHCI_TRB_GET_SLOT_ID(control);
    }
    RdcuSvcEventSet((RDCU_HOST *)hc->Host, &hc->CmdDoneEvent);
}

/* The
 * engine ended an abort cleanly (xhciCommandRingStopped, back to IDLE) and
 * recorded the TRB it abandoned and its generation; the waiter's mark is
 * set from them and the waiter woken. A left command it names has ended.
 * IRQL: DISPATCH_LEVEL, controller lock held. */
VOID XhciSlotCommandAbortEnded(PXHCI_EXTENSION ext)
{
    PXHCI_CORE hc;

    hc = XhciCoreFromExt(ext);
    XhciCmdAbortSet(&hc->CmdAbort, ext->CommandAbortEndedPA,
                    ext->CommandAbortEndedGen, ext->CommandAbortEndedHow);
    if (hc->Left.Owed == XHCI_LEFT_OWED &&
        hc->Left.End == XHCI_LEFT_HOW_NONE &&
        ext->CommandAbortEndedPA == hc->Left.PA &&
        ext->CommandAbortEndedGen == hc->Left.Gen) {
        hc->Left.End = XHCI_LEFT_HOW_LOST;
    }
    RdcuSvcEventSet((RDCU_HOST *)hc->Host, &hc->CmdDoneEvent);
}

/* The outstanding command will never complete (ring stopped, controller
 * reset, abort): release its waiter with the loss. IRQL: <= DISPATCH_LEVEL. */
VOID XhciSlotCommandLost(PXHCI_EXTENSION ext)
{
    PXHCI_CORE hc;

    hc = XhciCoreFromExt(ext);
    hc->CmdDoneLost = 1;
    /* A left command aborted, lost or abandoned (the
     * invalidation calls here before the generation moves): ended, with
     * no Slot ID to trust. While the debt is OWED nothing else is
     * submitted, so the outstanding command of that generation is it. */
    if (hc->Left.Owed == XHCI_LEFT_OWED &&
        hc->Left.End == XHCI_LEFT_HOW_NONE &&
        ext->CommandGeneration == hc->Left.Gen) {
        hc->Left.End = XHCI_LEFT_HOW_LOST;
    }
    RdcuSvcEventSet((RDCU_HOST *)hc->Host, &hc->CmdDoneEvent);
}

/*
 * A slot-fatal code on an event naming slotId (Table 6-90, p.468): the
 * device on it is marked for the thread, which takes it down with a Disable
 * Slot and lets it enumerate afresh (rdcu_hcd_enum.c, hcdSlotFatalService). Not
 * a tolerance behaviour - the specification's own recovery - so it is
 * neither gated by RdcUsbTolerance nor charged to a location's budget. IRQL:
 * DISPATCH_LEVEL, controller lock held.
 */
static VOID hcdSlotFatalMark(PXHCI_CORE hc, ULONG slotId, ULONG cc)
{
    PHCD_USB_DEVICE dev;

    hc->SlotFatalEvents++;
    if (slotId < 1 || slotId > XHCI_MAX_SLOTS) {
        return;
    }
    dev = hc->SlotDevice[slotId];
    if (dev == NULL) {
        return;
    }
    if (!dev->SlotFatal) {
        XhciLogNoteLocked(&hc->Hc, "slot.fatal", (slotId << 8) | cc);
    }
    dev->SlotFatal = 1;
    RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
}

/* The command engine matched the event, so its Slot ID is the command's
 * (xhci_cmd.c). IRQL: DISPATCH_LEVEL, controller lock held. */
VOID XhciSlotCommandSlotFatal(PXHCI_EXTENSION ext, ULONG completionCode,
                              ULONG control)
{
    hcdSlotFatalMark(XhciCoreFromExt(ext), XHCI_TRB_GET_SLOT_ID(control),
                     completionCode);
}

/*
 * The location's stable progress, read by the thread: one count
 * for each result that retired a transfer the engine latched as a success -
 * whatever path retired it, a Transfer Event or the drain's settlement of
 * a deferred short packet, and an isochronous transfer once its packets are
 * answered - since every retirement passes through hcdEp0Result or
 * hcdPipeResult once. A rejected, unmatched, trailing or deferred event
 * retires nothing and is not progress. Controller lock held.
 */
static VOID hcdTolCountProgress(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                                const XHCI_XFER_EVENT_RESULT *result)
{
    PXHCI_TRANSFER t;

    if (dev == NULL || dev->Location < 1 || dev->Location > HCD_PORT_COUNT ||
        result->Action != XHCI_XFER_ACTION_COMPLETE) {
        return;
    }
    for (t = result->Completed; t != NULL; t = t->Next) {
        if (t->UsbdStatus == XHCI_USBD_STATUS_SUCCESS) {
            hc->Ports[dev->Location - 1].TolCompletions++;
            return;
        }
    }
}

/*
 * The soft retry's counts,
 * from every result a pipe's event, settle or replay produced, and the
 * thread's wake for a divert: the engine has kept the Transaction Error on
 * the head and set the queue's RetryWanted, which HcdCfgRetryService
 * decides. Controller lock held.
 */
static VOID hcdTolCountRetry(PXHCI_CORE hc,
                             const XHCI_XFER_EVENT_RESULT *result)
{
    PXHCI_TOL_STATS stats;

    stats = &hc->Hc.Tol.Stats;
    if (result->RetryDiverted) {
        stats->RetryDiverts++;
        hc->RetryWork = 1;
        RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
    }
    if (result->RetryExhausted) {
        stats->RetryExhausted++;
    }
    stats->RetryRecovered += result->RetryRecovered;
}

/*
 * A fatal code on an event of
 * `dev`'s pipe, staged for the drain's request. The device is named only
 * when the engine matched the event to a TD queued on that pipe
 * (`result->Matched`), its place copied now under the lock; an event inside
 * no TD - its pointer zero, off the ring, or past every queued TD - still
 * escalates, as the engine's `Fatal` says, but names no device: the pipe
 * its Slot ID reaches proves nothing about who the event was for. Returns
 * `reset`. IRQL: DISPATCH_LEVEL, controller lock held.
 */
static ULONG hcdWhyXferFatal(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                             const XHCI_XFER_EVENT_RESULT *result,
                             ULONG reset)
{
    XHCI_RESET_REC place;
    ULONG matched;

    matched = (reset && result->Matched && dev != NULL) ? 1UL : 0UL;
    if (matched) {
        place.Slot = dev->SlotId;
        place.RootPort = dev->Port & 0xFFUL;
        place.Route = dev->Route;
        place.VidPid = HcdDeviceVidPid(dev);
        place.Reason = 0;
        place.Extra = 0;
        place.Clock = 0;
        place.Recoveries = 0;
    }
    return XhciTolWhyStageXfer(&hc->Hc.Why, reset, matched, result->Code,
                               matched ? &place : NULL);
}

/*
 * What the engine decided about one EP0 event or settle: a completed record
 * that is the thread's own ends its wait. A halted EP0 or a refused retire
 * is counted - the enumeration step that sees the failed status gives the
 * slot back, and a record left queued times out into the reset. Returns
 * nonzero for an event the engine calls fatal. Controller lock held.
 */
static ULONG hcdEp0Result(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                          const XHCI_XFER_EVENT_RESULT *result)
{
    PXHCI_TRANSFER t;

    if (result->Fatal) {
        return 1;
    }
    hcdTolCountProgress(hc, dev, result);
    if (result->NeedsRecovery || result->RefusedRetire) {
        hc->Ep0Recoveries++;
        /* A URB's control transfer halted EP0 (a STALL): the thread owes
         * Reset Endpoint and Set TR Dequeue before the next one can run.
         * A refused retire is left to the thread's timeout and reset. */
        if (result->NeedsRecovery && !result->RefusedRetire) {
            dev->Ep0Halted = 1;
            RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
        }
        if (result->RefusedRetire) {
            dev->Ep0Pipe.DrainPending = 1;
            hc->CancelWork = 1;
            RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
        }
    }
    if (result->Action == XHCI_XFER_ACTION_COMPLETE) {
        for (t = result->Completed; t != NULL; t = t->Next) {
            if (t == &dev->Ep0Xfer) {
                dev->Ep0Done = 1;
                RdcuSvcEventSet((RDCU_HOST *)hc->Host, &hc->XferDoneEvent);
            } else {
                /* A URB's record: completed after the lock's release, by
                 * the deferred work (rdcu_hcd_io.c). */
                hc->Counters.TransfersCompleted++;
                HcdIoRetired(hc, t);
            }
        }
        HcdIoRefillFlush(hc);
    }
    return 0;
}

/* The same decision for a pipe the configuration opened (rdcu_hcd_cfg.c): its
 * retired records go to the deferred work; a halt is the client's to
 * clear with RESET_PIPE, as usbport left it. An isochronous endpoint never
 * halts (xHCI p.177): what it owes is the thread's stop and drain, as a
 * refused retire does. Controller lock held. */
static ULONG hcdPipeResult(PXHCI_CORE hc, PHCD_PIPE pipe,
                           const XHCI_XFER_EVENT_RESULT *result)
{
    PXHCI_TRANSFER t;
    PXHCI_TRANSFER next;

    if (result->Fatal) {
        return 1;
    }
    hcdTolCountProgress(hc, pipe->Device, result);
    hcdTolCountRetry(hc, result);
    if (result->NeedsRecovery && !result->RefusedRetire &&
        pipe->TransferType != XHCI_PIPE_XFER_ISOCH) {
        pipe->Halted = 1;
        /* A stream's own failure: the endpoint's recovery moves this
         * stream alone past its failed TD. */
        if (pipe->StreamId != 0) {
            pipe->StreamFault = 1;
        }
    }
    if (result->RefusedRetire ||
        (result->NeedsRecovery &&
         pipe->TransferType == XHCI_PIPE_XFER_ISOCH)) {
        /* The ring and the record disagree about where the TD ends: the
         * endpoint is Running and owes a Stop plus a drain, which the
         * thread performs (rdcu_hcd_cfg.c). */
        pipe->DrainPending = 1;
        hc->CancelWork = 1;
        RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
    }
    if (result->Action == XHCI_XFER_ACTION_COMPLETE) {
        for (t = result->Completed; t != NULL; t = next) {
            next = t->Next;
            if (hc->Hc.IsoDrainPending &&
                (t->Flags & XHCI_XFER_FLAG_ISOCH) != 0) {
                /* Keep the result away from both deferred copy and
                 * callbacks until the drain can vouch for the events. */
                t->Next = NULL;
                if (hc->Hc.IsoDrainTail != NULL) {
                    hc->Hc.IsoDrainTail->Next = t;
                } else {
                    hc->Hc.IsoDrainHead = t;
                }
                hc->Hc.IsoDrainTail = t;
                continue;
            }
            if (t == &pipe->Device->HubXfer) {
                /* A hub's status-change report: the thread's, not a URB's
                 * (xhci_hubctl.c). */
                HcdHubXferRetired(hc, pipe->Device);
                continue;
            }
            if (t == &pipe->Device->BotXfer) {
                /* The medium check's own (rdcu_hcd_bot.c). */
                XhciBotXferRetired(hc, pipe->Device);
                continue;
            }
            hc->Counters.TransfersCompleted++;
            HcdIoRetired(hc, t);
        }
        /* Refills after the walk, never inside it. */
        HcdIoRefillFlush(hc);
        /* A TD already queued behind the one that completed: its doorbell
         * again, under this lock and its gates (design record 0070). */
        (VOID)HcdIoRingAgainLocked(hc, pipe, result);
    }
    return 0;
}

static ULONG hcdSettlePipe(PXHCI_CORE hc, PHCD_PIPE pipe, ULONG dci,
                           ULONG passed);

/*
 * A Transfer Event on an isochronous pipe. Ring Underrun and Overrun name
 * no TD and never reach the engine: the endpoint left the
 * schedule and a doorbell puts it back - withheld while
 * the thread has the pipe paused or owes it a stop, or the device is being
 * torn down (Gone), since a doorbell then would restart the endpoint under
 * the thread's edit or its teardown. Everything else is
 * the engine's per-packet match; a TRB Error leaves the endpoint in Error,
 * not Halted (p.177), and the thread stops and drains it as it does a
 * refused retire (hcdPipeResult). Returns nonzero for a fatal event. IRQL:
 * DISPATCH_LEVEL, controller lock held.
 */
static ULONG hcdIsoEvent(PXHCI_CORE hc, PHCD_PIPE pipe, ULONG slotId,
                         ULONG dci, const XHCI_TRB *event, ULONG cc)
{
    XHCI_XFER_EVENT_RESULT result;
    PXHCI_TRANSFER_QUEUE q;
    ULONG answered;
    ULONG errors;
    ULONG missed;
    ULONG dropped;
    ULONG answer;
    ULONG settled;

    if (cc == XHCI_CC_RING_UNDERRUN || cc == XHCI_CC_RING_OVERRUN) {
        if (cc == XHCI_CC_RING_UNDERRUN) {
            hc->Hc.IsoRingUnderruns++;
        } else {
            hc->Hc.IsoRingOverruns++;
        }
        /* The controller found the ring empty, so it has
         * passed every TD queued before this event, and a held request's
         * tail, written before it, would have been consumed: what is
         * still held settles now, before the flow's reading and the
         * doorbell below, which a queue holding only that request would
         * otherwise ring for an empty ring at every interval. */
        settled = hcdSettlePipe(hc, pipe, dci, 1);
        /* Nothing queued, the ring ran dry at a service interval
         * and the data flow has ended. */
        pipe->IsoFlowFresh = XhciXferIsoFlowNext(pipe->IsoFlowFresh,
                                                 XHCI_ISO_FLOW_DRY,
                                                 pipe->Queue->Count);
        if (pipe->Queue->Count == 0) {
            if (hc->IsoQueueMs != 0 || HCD_ISO_DEEP(pipe)) {
                /* No live TD remains. The dry event proves the controller
                 * also passed any trailing cancelled No Ops. */
                (VOID)XhciRingSetDequeue(pipe->Ring, XhciRingTrbPA(
                    pipe->Ring, pipe->Ring->Enqueue));
            }
            if (settled != 0) {
                return 0;
            }
            hc->Hc.IsoEventsUnattributed++;
        } else if (pipe->Paused || pipe->Closed || pipe->DrainPending ||
                   pipe->CancelPending || pipe->Device->Gone ||
                   HCD_DEV_FROZEN(pipe->Device)) {
            /* Gone: the device's teardown froze it and may already have
             * stopped this endpoint to complete its requests before the
             * Disable Slot; a late underrun's doorbell would restart it
             * under buffers about to go back. */
            hc->Hc.IsoDoorbellsSuppressed++;
        } else {
            XhciWriteDoorbell(&hc->Hc, slotId, dci);
        }
        return 0;
    }
    /* The engine counts per queue, and a queue goes with its pipe: the
     * block takes what this one event moved. */
    q = pipe->Queue;
    answered = q->IsoPacketsAnswered;
    errors = q->IsoPacketErrors;
    missed = q->IsoMissedService;
    /* RdcUsbIsochSpuriousSuccess: the quirk's
     * scope as this start decided it, and what the event dropped. */
    q->IsoSpuriousScope = XhciQuirkOn(&hc->Hc.Quirk, XHCI_QK_ISOCH_SUCCESS);
    dropped = q->IsoSpuriousDropped;
    answer = XhciXferIsoEvent(q, pipe->Ring, slotId, dci, event->Param0,
                              event->Status, event->Control, &result);
    if (q->IsoSpuriousDropped != dropped) {
        hc->Hc.Quirk.IsochDropped += q->IsoSpuriousDropped - dropped;
        XhciQuirkOutcome(&hc->Hc.Quirk, XHCI_QK_ISOCH_SUCCESS,
                         XHCI_QK_OUT_DONE, XHCI_QK_WHY_NONE);
    }
    hc->Counters.IsoPacketsAnswered += q->IsoPacketsAnswered - answered;
    hc->Counters.IsoPacketErrors += q->IsoPacketErrors - errors;
    hc->Counters.IsoMissedService += q->IsoMissedService - missed;
    if (answer != XHCI_XFER_OK) {
        hc->Counters.TransferEventsUnclaimed++;
        return 0;
    }
    if (result.NeedsRecovery && !result.RefusedRetire && !result.Fatal) {
        hc->Hc.IsoTrbErrorRecoveries++;
    }
    return hcdWhyXferFatal(hc, pipe->Device, &result,
                           hcdPipeResult(hc, pipe, &result));
}

/* The pipe a Transfer Event names, or NULL. Controller lock held. */

/*
 * One entry of the stream
 * trace. Stream endpoints only - the callers decide. IRQL: <=
 * DISPATCH_LEVEL, controller lock held.
 */
VOID HcdTraceLocked(PXHCI_CORE hc, ULONG kind, ULONG slot, ULONG dci,
                    ULONG stream, ULONG a, ULONG b)
{
    PULONG e;

    e = hc->Trace[hc->TraceHead % XHCI_SNAPSHOT_TRACE_ENTRIES];
    e[0] = hcdSysUnitsNow();
    e[1] = ((kind & 0xFFUL) << 24) | ((slot & 0xFFUL) << 16) |
           ((dci & 0xFFUL) << 8) | (stream & 0xFFUL);
    e[2] = a;
    e[3] = b;
    hc->TraceHead++;
}

/* The same, the controller lock taken here. IRQL: <= DISPATCH_LEVEL, the
 * controller lock not held. */
VOID HcdTrace(PXHCI_CORE hc, ULONG kind, ULONG slot, ULONG dci,
              ULONG stream, ULONG a, ULONG b)
{
    XHCI_LOCK_WORD oldIrql;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    HcdTraceLocked(hc, kind, slot, dci, stream, a, b);
    XhciControllerLockRelease(&hc->Hc, oldIrql);
}

/* A capture: the live ring copied whole, numbered, in one hold; the live
 * ring goes on. A read never changes either. IRQL: <= DISPATCH_LEVEL, the
 * controller lock not held. */
VOID HcdTraceCapture(PXHCI_CORE hc, ULONG why)
{
    XHCI_LOCK_WORD oldIrql;
    ULONG i;
    ULONG w;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    for (i = 0; i < XHCI_SNAPSHOT_TRACE_ENTRIES; i++) {
        for (w = 0; w < XHCI_SNAPSHOT_TRACE_ENTRY_WORDS; w++) {
            hc->TraceCap[i][w] = hc->Trace[i][w];
        }
    }
    hc->TraceCapSeq++;
    hc->TraceCapWhy = why;
    hc->TraceCapAt = hcdSysUnitsNow();
    hc->TraceCapHead = hc->TraceHead;
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    XhciLogNote(&hc->Hc, "trace.capture", (hc->TraceCapSeq << 8) | why);
}

static PHCD_PIPE hcdEventPipe(PXHCI_CORE hc, ULONG slotId, ULONG dci)
{
    PHCD_USB_DEVICE dev;

    if (slotId < 1 || slotId > XHCI_MAX_SLOTS || dci < 1 || dci > 31) {
        return NULL;
    }
    dev = hc->SlotDevice[slotId];
    if (dev == NULL) {
        return NULL;
    }
    return (dci == 1) ? &dev->Ep0Pipe : dev->Pipes[dci];
}

/* The stream of an endpoint with streams open whose ring holds `trbPA`: a
 * Transfer Event names its TRB and not its stream (xHCI 6.4.2.1), and every
 * stream ring is one segment (xhci_stream.h, XhciStreamFind). NULL when no
 * stream's ring holds it. Controller lock held. */
static PHCD_PIPE hcdEventStream(PHCD_PIPE pipe, ULONG trbPA)
{
    PHCD_STREAMS s;
    ULONG id;

    s = pipe->Streams;
    id = XhciStreamFind((const XHCI_RING *const *)s->Ring, s->Count + 1UL,
                        trbPA);
    return id == 0 ? NULL : s->Pipe[id];
}

/* A halt on an endpoint with streams open that no stream's TD claims
 * (xhci_tol.h, XhciTolStreamHaltDrain): the endpoint's, recovered on it -
 * Halted with every stream's requests on it, which the thread completes as
 * stalled and resets on both sides (rdcu_hcd_cfg.c, hcdCfgCancelOne), never a
 * cycle of the device. Controller lock held. */
static VOID hcdStreamHaltDrain(PXHCI_CORE hc, PHCD_PIPE endpoint,
                               ULONG slotId, ULONG dci, ULONG cc)
{
    endpoint->Halted = 1;
    endpoint->DrainPending = 1;
    hc->CancelWork = 1;
    XhciLogNoteLocked(&hc->Hc, "tol.stream.halt",
                      (slotId << 16) | (dci << 8) | cc);
    XhciLogNoteLocked(&hc->Hc, "at", hcdSysUnitsNow());
    RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
}


/*
 * Controller tolerance's counting of one Transfer Event: every completion code into the histogram, and an
 * error code's first records into the note ring with the slot and endpoint
 * it named - XhciLogErrorBudget's per-code budget, so a storm of one code
 * cannot crowd out the first of another. IRQL: DISPATCH_LEVEL, controller
 * lock held.
 */
static VOID hcdTolCountEvent(PXHCI_EXTENSION ext, ULONG slotId, ULONG dci,
                             ULONG cc)
{
    XhciTolCountCode(&ext->Tol.Stats, cc);
    if (cc == XHCI_CC_SUCCESS || cc == XHCI_CC_SHORT_PACKET ||
        cc == XHCI_CC_STOPPED || cc == XHCI_CC_STOPPED_LENGTH_INVALID ||
        cc == XHCI_CC_STOPPED_SHORT_PACKET ||
        (cc >= XHCI_CC_VENDOR_INFO_MIN && cc <= XHCI_CC_VENDOR_INFO_MAX)) {
        return;
    }
    if (XhciLogErrorBudget(&ext->Log, cc)) {
        XhciLogNoteLocked(ext, "xfer.error",
                          (slotId << 16) | (dci << 8) | cc);
        /* When, in the same lock hold. */
        XhciLogNoteLocked(ext, "at", hcdSysUnitsNow());
    } else {
        ext->LogErrorsOverBudget++;
    }
}

/*
 * The cycle mark's producer: a Transfer
 * Event on a non-isochronous endpoint whose code the engine refused
 * (claimed 0), on a slot that names a device, in any endpoint state; or a
 * Stall, Transaction, Babble or Split Transaction error the queue could not
 * match (unattributed: zero, off the ring, or inside no TD) on an open
 * pipe, which the thread confirms from the endpoint's context
 * (XhciTolCycleReason). Either marks the device; an isochronous pipe's
 * events never do. IRQL: DISPATCH_LEVEL, controller lock held.
 */
static VOID hcdTolCycleEvent(PXHCI_CORE hc, ULONG slotId, ULONG dci,
                             ULONG cc, ULONG claimed, ULONG unattributed,
                             ULONG isoch, ULONG pipeOpen)
{
    PHCD_USB_DEVICE dev;
    ULONG reason;

    dev = (slotId >= 1 && slotId <= XHCI_MAX_SLOTS) ? hc->SlotDevice[slotId]
                                                    : NULL;
    reason = XhciTolCycleReason(hc->Hc.Tol.Stats.Tolerance, claimed,
                                unattributed, cc, isoch, dev != NULL,
                                pipeOpen);
    if (reason != XHCI_TOL_CYCLE_NONE) {
        HcdTolCycleMark(hc, dev, reason, dci);
    }
}

VOID XhciDeviceNotificationEvent(PXHCI_EXTENSION ext, const XHCI_TRB *event)
{
    XhciSuspEdgeNotification(XhciCoreFromExt(ext), event);
}


/*
 * A Transfer Event, matched by the transfer engine (xhci_xfer.c) against the
 * queue of the pipe its slot and endpoint name - EP0's, or one the
 * configuration opened: the engine checks the TRB address, the slot and the
 * endpoint, latches the short packet's residual, and says which records
 * retire. An event for no open pipe is
 * counted, and escalated when its code is fatal. Returns nonzero when the
 * caller must request a controller reset. IRQL: DISPATCH_LEVEL, controller
 * lock held.
 */
ULONG XhciSlotTransferEvent(PXHCI_EXTENSION ext, const XHCI_TRB *event)
{
    PXHCI_CORE hc;
    PHCD_PIPE pipe;
    PHCD_PIPE endpoint;
    XHCI_XFER_EVENT_RESULT result;
    XHCI_XFER_CODE code;
    ULONG cc;
    ULONG slotId;
    ULONG dci;
    ULONG errors;
    ULONG badCodes;
    ULONG unmatched;
    ULONG foreign;
    ULONG reset;
    PHCD_PIPE traced;

    hc = XhciCoreFromExt(ext);
    slotId = XHCI_TRB_GET_SLOT_ID(event->Control);
    dci = XHCI_TRB_GET_EP_ID(event->Control);
    hcdTolCountEvent(ext, slotId, dci, XHCI_TRB_GET_COMPLETION(event->Status));
    /* The slot's verdict whatever becomes of the event below, which still
     * retires its TD as the engine reads the code: an endpoint recovery
     * leaves the slot exactly as the controller said it cannot use it. */
    if (XhciXferSlotFatal(XHCI_TRB_GET_COMPLETION(event->Status))) {
        hcdSlotFatalMark(hc, slotId, XHCI_TRB_GET_COMPLETION(event->Status));
    }
    endpoint = NULL;
    pipe = hcdEventPipe(hc, slotId, dci);
    cc = XHCI_TRB_GET_COMPLETION(event->Status);
    /* Every event of a stream
     * endpoint in the trace before any path below returns, its stream 0
     * when no ring holds the TRB (or the pointer is not one to resolve). */
    if (pipe != NULL && pipe->Streams != NULL) {
        traced = (XHCI_EVENT_IS_EVENT_DATA(event->Control) ||
                  event->Param1 != 0)
                     ? NULL
                     : hcdEventStream(pipe, event->Param0);
        HcdTraceLocked(hc, XHCI_TRACE_K_EVENT, slotId, dci,
                       (traced != NULL) ? traced->StreamId : 0UL,
                       event->Param0, (cc << 24) | (event->Status & 0x00FFFFFFUL));
    }
    if (pipe != NULL && pipe->Iso != NULL &&
        (cc == XHCI_CC_RING_UNDERRUN || cc == XHCI_CC_RING_OVERRUN)) {
        /* The stream ran dry, and when. */
        XhciIsoTimingDry(&pipe->IsoTiming, hcdSysUnitsNow());
    }
    if (pipe != NULL &&
        XhciXferEventHighRefused(pipe->Queue, event->Control, event->Param1)) {
        /* A TRB pointer above 4 GB names no ring of this driver; its low
         * dword alone could alias a queued TD and complete or retry it.
         * Refused as foreign before anything reads the pointer, and escalated when fatal, as an event no queue owns
         * is. */
        ext->Tol.Stats.QueueForeign++;
        cc = XHCI_TRB_GET_COMPLETION(event->Status);
        if (pipe->Streams != NULL &&
            XhciTolStreamHaltDrain(cc,
                                   XHCI_EVENT_IS_EVENT_DATA(event->Control))) {
            /* On an endpoint with streams, a halt code here is the
             * endpoint's to recover like any other no stream's TD claims
             * (below); the pointer itself is never resolved. */
            hcdStreamHaltDrain(hc, pipe, slotId, dci, cc);
            return 0;
        }
        reset = XhciXferCodeInfo(cc, &code) == XHCI_XFER_OK;
        /* Foreign by pointer, so a halt code here is a halt with no TD on
         * the open pipe the slot and DCI name, and a refused code is one on
         * a device. */
        hcdTolCycleEvent(hc, slotId, dci, cc, reset, 1,
                         pipe->TransferType == XHCI_PIPE_XFER_ISOCH, 1);
        if (reset && code.Fatal) {
            /* The reason the drain records. No TD
             * matched, so no device is named: the Slot ID may have
             * been recycled since. */
            XhciTolWhyStage(&ext->Why, XHCI_WHY_XFER_FATAL, cc, NULL);
            return 1;
        }
        return 0;
    }
    if (pipe != NULL && pipe->Streams != NULL) {
        endpoint = pipe;
        /* An Event Data TRB's event carries that TRB's parameter, not a
         * TRB address; the engine queues none on a stream ring. */
        pipe = XHCI_EVENT_IS_EVENT_DATA(event->Control)
                   ? NULL
                   : hcdEventStream(pipe, event->Param0);
        if (pipe == NULL &&
            XhciTolStreamHaltDrain(XHCI_TRB_GET_COMPLETION(event->Status),
                                   XHCI_EVENT_IS_EVENT_DATA(event->Control))) {
            /* A STALL in a Prime Pipe transaction: no TD was running, so
             * the event names no TRB (xHCI 4.12), yet the endpoint is
             * Halted with every stream's requests on it; or any halt code
             * whose pointer no stream ring holds. The endpoint's, not a
             * stream's: the thread resets it and completes what is on it
             * as stalled (rdcu_hcd_cfg.c, hcdCfgCancelOne). */
            hcdStreamHaltDrain(hc, endpoint, slotId, dci,
                               XHCI_TRB_GET_COMPLETION(event->Status));
            return 0;
        }
    }
    if (pipe == NULL) {
        /* An event no queue owns is still the controller's to escalate
         * when its code is fatal (xhci_xfer.h, XhciXferEvent: "escalating
         * that belongs to the caller that routed the event"; batch (c)). */
        hc->Counters.TransferEventsUnclaimed++;
        cc = XHCI_TRB_GET_COMPLETION(event->Status);
        reset = XhciXferCodeInfo(cc, &code) == XHCI_XFER_OK;
        /* The cycle mark: a refused code on a slot naming a device, whatever its
         * endpoint; and on a streams endpoint, a halt whose pointer no
         * stream ring holds - the endpoint's pipe is open. An Event Data
         * event carries no pointer to judge. */
        if (!XHCI_EVENT_IS_EVENT_DATA(event->Control)) {
            hcdTolCycleEvent(hc, slotId, dci, cc, reset, endpoint != NULL, 0,
                             endpoint != NULL);
        }
        if (reset && code.Fatal) {
            /* The reason the drain records. No TD
             * matched, so no device is named: the Slot ID may have
             * been recycled since. */
            XhciTolWhyStage(&ext->Why, XHCI_WHY_XFER_FATAL, cc, NULL);
            return 1;
        }
        return 0;
    }
    cc = XHCI_TRB_GET_COMPLETION(event->Status);
    if (cc == XHCI_CC_STOPPED || cc == XHCI_CC_STOPPED_LENGTH_INVALID ||
        cc == XHCI_CC_STOPPED_SHORT_PACKET) {
        /* A Stop Endpoint's event: it completes nothing, but its byte
         * count is the only measure of what a stopped TD moved, latched
         * for the abort or cancel that follows. */
        (VOID)XhciXferQueueStopped(pipe->Queue, pipe->Ring, event->Param0,
                                   event->Status);
        /* Selective suspend's stop: the evidence its rewind needs, given
         * to the unit's edge (xhci_suspedge.h). */
        XhciSuspEdgeStopSeen(pipe, event, cc);
        return 0;
    }
    errors = pipe->Queue->Errors;
    badCodes = pipe->Queue->BadCodes;
    unmatched = pipe->Queue->UnmatchedEvents;
    foreign = pipe->Queue->ForeignEvents;
    if (pipe->TransferType == XHCI_PIPE_XFER_ISOCH) {
        reset = hcdIsoEvent(hc, pipe, slotId, dci, event, cc);
        hcdTolSumQueue(ext, pipe->Queue, errors, badCodes, unmatched, foreign);
        return reset;
    }
    if (XhciXferEvent(pipe->Queue, pipe->Ring, slotId, dci, event->Param0,
                      event->Status, event->Control, &result) !=
        XHCI_XFER_OK) {
        hc->Counters.TransferEventsUnclaimed++;
        return 0;
    }
    /* An event inside no
     * queued TD, the first eight of a start, with the TRB it names. */
    if (pipe->Queue->UnmatchedEvents != unmatched &&
        ext->Tol.Stats.QueueUnmatched < 8) {
        XhciLogNoteLocked(ext, "xfer.unmatched",
                          (slotId << 16) | (dci << 8) |
                              (pipe->StreamId & 0xFFUL));
        XhciLogNoteLocked(ext, "xfer.unmatched.trb", event->Param0);
    }
    hcdTolSumQueue(ext, pipe->Queue, errors, badCodes, unmatched, foreign);
    if (result.NeedsRecovery && !result.RefusedRetire) {
        ext->Tol.Stats.QueueHalts++;
    }
    if (endpoint != NULL && !result.Refused && result.Unattributed &&
        XhciTolStreamHaltDrain(result.Code, 0)) {
        /* A halt on a stream's ring inside none of its TDs (the user
         * report in xhci_tol.h): the endpoint's recovery, not a cycle. */
        hcdStreamHaltDrain(hc, endpoint, slotId, dci, result.Code);
    } else if (result.Refused || result.Unattributed) {
        hcdTolCycleEvent(hc, slotId, dci, result.Code, !result.Refused,
                         result.Unattributed, 0, 1);
    }
    if (dci == 1) {
        return hcdWhyXferFatal(hc, pipe->Device, &result,
                               hcdEp0Result(hc, pipe->Device, &result));
    }
    return hcdWhyXferFatal(hc, pipe->Device, &result,
                           hcdPipeResult(hc, pipe, &result));
}

/*
 * The soft retry's replay: the
 * deferred outcome of the TD `token` names on `pipe`'s queue, if it is still
 * the head and still holds one, applied through the engine with the
 * interception bypassed - so the TD completes as today's Transaction Error
 * would have completed it, DEV_NOT_RESPONDING, retired or placed past, the
 * pipe left Halted - and accounted as XhciSlotTransferEvent accounts an
 * event. The completed record goes to the done list: the caller runs
 * HcdIoDeferred once the lock is released. Returns 1 when an outcome was
 * applied. IRQL: <= DISPATCH_LEVEL, controller lock held.
 */
ULONG HcdDevRetryReplay(PXHCI_CORE hc, PHCD_PIPE pipe, ULONG token)
{
    PXHCI_EXTENSION ext;
    XHCI_XFER_EVENT_RESULT result;
    ULONG errors;
    ULONG badCodes;
    ULONG unmatched;
    ULONG foreign;

    ext = &hc->Hc;
    errors = pipe->Queue->Errors;
    badCodes = pipe->Queue->BadCodes;
    unmatched = pipe->Queue->UnmatchedEvents;
    foreign = pipe->Queue->ForeignEvents;
    if (!XhciXferRetryReplay(pipe->Queue, pipe->Ring, pipe->Device->SlotId,
                             pipe->Dci, token, &result)) {
        return 0;
    }
    ext->Tol.Stats.RetryReplayed++;
    hcdTolSumQueue(ext, pipe->Queue, errors, badCodes, unmatched, foreign);
    if (result.NeedsRecovery && !result.RefusedRetire) {
        ext->Tol.Stats.QueueHalts++;
    }
    /* A Transaction Error is not a fatal code (XhciXferCodeInfo), so there
     * is no escalation to return. */
    (VOID)hcdPipeResult(hc, pipe, &result);
    return 1;
}

/* One pipe's settle: a short packet's promised tail that never came. The
 * ring refusing the settle's retire leaves the transfer queued on a Running
 * endpoint, which owes Stop plus a drain (xhci_xfer.h, XhciXferDrainSettled;
 * batch (c)). `passed`: the caller has proof the controller passed every
 * held TD, which settles an isochronous error's hold too. Returns how many were settled. Controller
 * lock held. */
static ULONG hcdSettlePipe(PXHCI_CORE hc, PHCD_PIPE pipe, ULONG dci,
                           ULONG passed)
{
    XHCI_XFER_EVENT_RESULT result;
    ULONG guard;
    ULONG answer;
    ULONG settled;

    settled = 0;
    if (pipe == NULL ||
        ((pipe->IsoWideRing || HCD_ISO_DEEP(pipe)) && !passed) ||
        !XhciXferDeferralsArmed(pipe->Queue)) {
        return 0;
    }
    for (guard = 0; guard < 8; guard++) {
        answer = passed
                     ? XhciXferDrainSettledPassed(pipe->Queue, pipe->Ring,
                                                  &result)
                     : XhciXferDrainSettled(pipe->Queue, pipe->Ring,
                                            &result);
        if (answer != XHCI_XFER_OK) {
            break;
        }
        if (result.Action != XHCI_XFER_ACTION_COMPLETE) {
            if (result.NeedsRecovery || result.RefusedRetire) {
                hc->Ep0Recoveries++;
                pipe->DrainPending = 1;
                hc->CancelWork = 1;
                RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
            }
            break;
        }
        settled++;
        if (dci == 1) {
            (VOID)hcdEp0Result(hc, pipe->Device, &result);
        } else {
            (VOID)hcdPipeResult(hc, pipe, &result);
        }
    }
    return settled;
}

/*
 * On a Stopped endpoint, the held
 * short-deferred TDs the controller's saved dequeue (`deqLow`, `deqHigh`,
 * read by the caller) shows it has passed settle as the drain's settle would,
 * oldest first, so the queue's head is then the TD the controller stopped in
 * or one it has not entered. A reading XhciXferStopPlace calls UNREAD settles
 * nothing. Returns the verdict. Thread, the pipe paused, controller lock held.
 */
ULONG HcdDevStopSettle(PXHCI_CORE hc, PHCD_PIPE pipe, ULONG deqLow,
                       ULONG deqHigh)
{
    XHCI_XFER_STOP_PLACE place;
    XHCI_XFER_EVENT_RESULT result;
    ULONG settled;

    if (XhciXferStopPlace(pipe->Queue, pipe->Ring, deqLow, deqHigh,
                          &place) != XHCI_XFER_OK) {
        return XHCI_XFER_STOP_UNREAD;
    }
    if (place.Verdict == XHCI_XFER_STOP_UNREAD) {
        XHCI_DBG_VALUE("hcd: stopped dequeue not read, slot << 8 | dci",
                       (pipe->Device->SlotId << 8) | pipe->Dci);
        return place.Verdict;
    }
    for (settled = 0; settled < place.Passed; settled++) {
        if (XhciXferDrainSettledPassed(pipe->Queue, pipe->Ring, &result) !=
            XHCI_XFER_OK) {
            break;
        }
        if (result.Action != XHCI_XFER_ACTION_COMPLETE) {
            /* The ring refused the retire: the TD stays queued, now the
             * head and not held, for the drain that refusal asks for. */
            if (result.NeedsRecovery || result.RefusedRetire) {
                pipe->DrainPending = 1;
                hc->CancelWork = 1;
                RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
            }
            break;
        }
        (VOID)hcdPipeResult(hc, pipe, &result);
    }
    if (settled != 0) {
        XHCI_DBG_VALUE("hcd: stopped past held TDs, settled << 16 | dci",
                       (settled << 16) | pipe->Dci);
    }
    return place.Verdict;
}

/* The drain saw the event ring empty: a short packet's promised tail that
 * never came settles now (XhciXferDrainSettled's gate), on every open pipe
 * and every open stream. IRQL: DISPATCH_LEVEL, controller lock held. */
VOID XhciSlotDrainSettled(PXHCI_EXTENSION ext)
{
    PXHCI_CORE hc;
    PHCD_PIPE pipe;
    ULONG slot;
    ULONG dci;
    ULONG id;

    hc = XhciCoreFromExt(ext);
    for (slot = 1; slot <= XHCI_MAX_SLOTS; slot++) {
        if (hc->SlotDevice[slot] == NULL) {
            continue;
        }
        for (dci = 1; dci < 32; dci++) {
            pipe = hcdEventPipe(hc, slot, dci);
            if (pipe != NULL && pipe->Streams != NULL) {
                for (id = 1; id <= pipe->Streams->Count; id++) {
                    (VOID)hcdSettlePipe(hc, pipe->Streams->Pipe[id], dci, 0);
                }
                continue;
            }
            (VOID)hcdSettlePipe(hc, pipe, dci, 0);
        }
    }
}

/* Deferred context, controller lock held. Retirement before this point
 * proved which transfer owned the event, but only the complete drain
 * proves its result can be handed to the client. */
VOID XhciSlotIsoDrainVerdict(PXHCI_EXTENSION ext)
{
    PXHCI_CORE hc;
    PXHCI_TRANSFER t;
    PXHCI_TRANSFER next;
    PHCD_PIPE pipe;
    ULONG slot;
    ULONG dci;

    hc = XhciCoreFromExt(ext);
    for (t = ext->IsoDrainHead; t != NULL; t = next) {
        next = t->Next;
        if (ext->IsoLossLatched) {
            t->Flags |= XHCI_XFER_FLAG_ISO_LOST;
            XhciXferIsoFinalise(t);
            t->Next = ext->IsoLostHead;
            ext->IsoLostHead = t;
        } else {
            t->Next = NULL;
            hc->Counters.TransfersCompleted++;
            HcdIoRetired(hc, t);
        }
    }
    ext->IsoDrainHead = NULL;
    ext->IsoDrainTail = NULL;
    if (!ext->IsoLossLatched) {
        if ((hc->IsoWideRings || hc->IsoQueueMs != 0) && !ext->RemovedLatch) {
            if (hc->IsoQueueMs != 0) {
                hc->IsoFenceEpoch++;
                if (hc->IsoDeepRetiring != NULL) {
                    RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
                }
                while ((pipe = hc->IsoDeepRetiring) != NULL) {
                    hc->IsoDeepRetiring = pipe->RetainNext;
                    pipe->RetainNext = hc->IsoDeepReap;
                    hc->IsoDeepReap = pipe;
                }
            }
            /* A pipe can queue its return after stop cleared the ledger. */
            hc->IsoCapOut = (hc->IsoCapOut >= hc->IsoCreditsPending)
                               ? hc->IsoCapOut - hc->IsoCreditsPending : 0UL;
            hc->IsoWideCapOut = (hc->IsoWideCapOut >= hc->IsoWideCreditsPending)
                                   ? hc->IsoWideCapOut - hc->IsoWideCreditsPending : 0UL;
            hc->IsoOptionalOut = hc->IsoOptionalOut >= hc->IsoOptionalPending
                               ? hc->IsoOptionalOut - hc->IsoOptionalPending : 0UL;
            hc->IsoOptionalPending = 0;
            hc->IsoCreditsPending = 0;
            hc->IsoWideCreditsPending = 0;
        }
        ext->IsoDrainPending = 0;
        HcdIoRefillFlush(hc);
        return;
    }

    /* The stop/reset path still owns the outstanding records and their
     * DMA. Mark their results here even if it must retain those records. */
    for (slot = 1; slot <= XHCI_MAX_SLOTS; slot++) {
        if (hc->SlotDevice[slot] == NULL) {
            continue;
        }
        for (dci = 2; dci < 32; dci++) {
            pipe = hcdEventPipe(hc, slot, dci);
            if (pipe == NULL || pipe->TransferType != XHCI_PIPE_XFER_ISOCH ||
                pipe->Queue == NULL) {
                continue;
            }
            for (t = pipe->Queue->Head; t != NULL; t = t->Next) {
                t->Flags |= XHCI_XFER_FLAG_ISO_LOST;
                XhciXferIsoFinalise(t);
            }
        }
    }
}

/* IRQL: <= DISPATCH_LEVEL, controller lock released. */
VOID XhciSlotDeferredWork(PXHCI_EXTENSION ext, ULONG armMode)
{
    UNREFERENCED_PARAMETER(armMode);
    /* The URB records the drain retired (rdcu_hcd_io.c). */
    HcdIoDeferred(XhciCoreFromExt(ext)->Host);
}


/* One pipe's work anywhere between submission and completion: a record
 * mapping, on the ring, held mapped or retired and not yet completed (any
 * state but FREE), an IRP waiting for a record, or a TD on its queue (the
 * thread's own EP0 record and the hub's status transfer are queued without
 * a record). Controller lock held. */
static ULONG hcdPipeSaveBusy(PHCD_PIPE pipe)
{
    ULONG i;

    if (pipe->Queue->Count != 0 || HcdPipeWaiting(pipe) ||
        !IsListEmpty(&pipe->Held)) {
        return 1;
    }
    for (i = 0; i < pipe->XferCount; i++) {
        if (pipe->Xfers[i].State != HCD_XFER_FREE) {
            return 1;
        }
    }
    return 0;
}

/* Whether any device has work between submission and completion
 * (hcdPipeSaveBusy, every endpoint, EP0 and each open stream). The save
 * gate (xhciSaveState) asked the miniport's device table, which the HCD
 * never fills, so every device passed as idle. Idle, the guard is armed in
 * the same hold of the lock: a publication from here until the image is
 * committed or restored spoils it (HcdIoMapped, XhciSlotSaveCommit).
 * IRQL: <= DISPATCH_LEVEL, controller lock released. */
ULONG XhciSlotSaveBusy(PXHCI_EXTENSION ext)
{
    PXHCI_CORE hc;
    PHCD_USB_DEVICE dev;
    PHCD_PIPE pipe;
    XHCI_LOCK_WORD oldIrql;
    ULONG busy;
    ULONG slot;
    ULONG dci;
    ULONG sid;

    hc = XhciCoreFromExt(ext);
    busy = 0;
    XhciControllerLockAcquire(ext, &oldIrql);
    for (slot = 1; slot <= XHCI_MAX_SLOTS && !busy; slot++) {
        dev = hc->SlotDevice[slot];
        if (dev == NULL) {
            continue;
        }
        for (dci = 1; dci < 32 && !busy; dci++) {
            pipe = (dci == 1) ? &dev->Ep0Pipe : dev->Pipes[dci];
            if (pipe == NULL) {
                continue;
            }
            busy = hcdPipeSaveBusy(pipe);
            for (sid = 1; pipe->Streams != NULL &&
                              sid <= pipe->Streams->Count && !busy;
                 sid++) {
                busy = (pipe->Streams->Pipe[sid] != NULL &&
                        hcdPipeSaveBusy(pipe->Streams->Pipe[sid]))
                           ? 1UL
                           : 0UL;
            }
        }
    }
    if (!busy) {
        hc->SavePublished = 0;
    }
    XhciControllerLockRelease(ext, oldIrql);
    return busy;
}

/* The save's commit, after CSS completed: the image is valid only if
 * nothing was published since the gate armed - a submission after the
 * check, or a mapping that completed, wrote a ring the image may not
 * describe and rang a doorbell the halted controller dropped.
 * Under the lock HcdIoMapped spoils it under, so the two cannot cross.
 * Returns the image's validity. IRQL: <= DISPATCH_LEVEL, controller lock
 * released. */
ULONG XhciSlotSaveCommit(PXHCI_EXTENSION ext)
{
    PXHCI_CORE hc;
    XHCI_LOCK_WORD oldIrql;
    ULONG valid;

    hc = XhciCoreFromExt(ext);
    XhciControllerLockAcquire(ext, &oldIrql);
    valid = XhciTolSaveCommit(hc->SavePublished);
    ext->SavedStateValid = valid;
    XhciControllerLockRelease(ext, oldIrql);
    return valid;
}

/* After a restore has run the controller: 1 when a publication since the
 * save (or during the restore, before Run/Stop) spoiled it, so the resume
 * reinitializes and its invalidation completes that transfer rather than
 * leaving it on a ring whose doorbell the halted controller dropped.
 * IRQL: <= DISPATCH_LEVEL, controller lock released. */
ULONG XhciSlotSaveSpoiled(PXHCI_EXTENSION ext)
{
    PXHCI_CORE hc;
    XHCI_LOCK_WORD oldIrql;
    ULONG spoiled;

    hc = XhciCoreFromExt(ext);
    XhciControllerLockAcquire(ext, &oldIrql);
    spoiled = hc->SavePublished;
    XhciControllerLockRelease(ext, oldIrql);
    return spoiled;
}


/* Every slot is gone (HCRST, stop, recovery): the thread drops the records
 * and settles the ports at its next powered pass (rdcu_hcd_enum.c,
 * hcdInvalidate). The recovery and the resume raise it before their own
 * halt, so a controllerStopped of 0 is remembered: unless the HCRST that
 * follows completes (XhciSlotInit), the drain is not owed a released
 * mapping (HcdEnumService). IRQL: <= DISPATCH_LEVEL, controller lock
 * held. */
VOID XhciSlotInvalidateAll(PXHCI_EXTENSION ext, ULONG controllerStopped)
{
    PXHCI_CORE hc;

    hc = XhciCoreFromExt(ext);
    hc->SlotsInvalidated = 1;
    /* An invalidation the resume raises may keep devices once
     * that resume has succeeded; any other drops a keep still owed. */
    hc->ResumeSlotsInvalidated = hc->ResumeInvalidating;
    hc->ResumeKeepReady = 0;
    if (!controllerStopped) {
        hc->SlotsUnproven = 1;
    }
    /* A new invalidation is
     * proved, or not, afresh. */
    ext->Retry.ReleaseProved = 0;
    RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
}

/* ----------------------------------------------------------------------- */
/* Root ports                                                               */
/* ----------------------------------------------------------------------- */

/* IRQL: PASSIVE_LEVEL, or DISPATCH_LEVEL with InitBelowPassive set. */
ULONG XhciRootHubInit(PXHCI_EXTENSION ext, ULONG afterRestore)
{
    PXHCI_CORE hc;
    ULONG i;

    UNREFERENCED_PARAMETER(afterRestore);
    hc = XhciCoreFromExt(ext);
    for (i = 0; i < HCD_PORT_WORDS; i++) {
        hc->PortChange[i] = 0xFFFFFFFFUL;
    }
    return XHCI_RH_OK;
}

/* One Port Status Change Event, from the event DPC's drain with the
 * controller lock held. The thread reads PORTSC itself; all this
 * keeps is which port to look at. IRQL: DISPATCH_LEVEL. */
VOID XhciRootHubPortEvent(PXHCI_EXTENSION ext, ULONG portId)
{
    PXHCI_CORE hc;

    hc = XhciCoreFromExt(ext);
    if (portId >= 1 && portId <= XHCI_MAX_ROOT_PORTS) {
        hc->PortChange[(portId - 1) / 32UL] |= 1UL << ((portId - 1) % 32UL);
    }
    hc->PortEvents++;
}

