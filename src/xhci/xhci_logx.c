/*
 * xhci_logx.c - the xHCI core's part of the log's export (design record
 * 0060, section 5, step 2b; xhci_logx.h): the drain, the part and the
 * clear on PXHCI_CORE. Nothing of xhci_log.c, XHCI_LOG or the extension
 * changes; the state the export keeps is XHCI_CORE's Logx.
 *
 * Whether the oldest held byte begins a record (record 0037, section 3.3):
 * bytes leave the ring's front by an overwrite, counted in BytesDropped,
 * or by a drain, which only lowers Used. Every drain goes through
 * XhciLogxDrain, which keeps Drained, DrainEnd and the last byte taken;
 * every look (an export, a clear, a drain) notes a change of BytesDropped.
 * The front's position is Drained + BytesDropped, modulo 2^32. Then, in
 * order: Untouched with BytesDropped 0, nothing ever left, the oldest held
 * byte begins a record; no drop seen since the last drain and the front
 * at DrainEnd, the last bytes to leave were drained, and it begins one
 * when the last byte drained was LF; otherwise they were overwritten, and
 * with Used below the ring's size the position before the oldest held
 * byte still holds the byte written before it, LF or not; with the ring
 * full that position holds the newest byte, so the oldest record is taken
 * as cut. A cut oldest record is skipped and flagged RDCU_LOGS_CUT.
 *
 * C89, ASCII. Calls no service but the controller lock's, through
 * XhciControllerLockAcquire and XhciControllerLockRelease.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "xhci_logx.h"
#include "xhci_hw.h"
#include "usblogw.h"

#include "rdcuxhc.h"

/* Publication: serialized work, controller held; timer is taken only
 * for its copy and released before all host callbacks. */
static VOID hcdLogTolLocked(PXHCI_CORE hc, PXHCI_LOG log)
{
    PXHCI_TOL_STATS s;
    PXHCI_TOL_LOC loc;
    ULONG i;

    PXHCI_EXTENSION ext;

    ext = &hc->Hc;
    s = &ext->Tol.Stats;
    XhciLogAppend(log, "tol.mode", s->Tolerance, 1);
    XhciLogAppend(log, "tol.cap.mode", s->CapMode, 1);
    XhciLogAppend(log, "tol.cap.applied", s->CapApplied, 1);
    XhciLogAppend(log, "tol.cap.intervals", s->CapIntervals, 1);
    XhciLogAppend(log, "tol.avgtrb.mode", s->AvgTrbMode, 1);
    XhciLogAppend(log, "tol.backstop.drains", s->BackstopDrains, 1);
    /* Not a tolerance counter (roadmap-hcd 37.4), beside the backstop's so
     * the two drains of a late event are read together. */
    XhciLogAppend(log, "rearm.peek.pending", ext->RearmPeekPending, 1);
    XhciLogAppend(log, "rearm.peek.drains", ext->RearmPeekDrains, 1);
    XhciLogAppend(log, "tol.q.errors", s->QueueErrors, 1);
    XhciLogAppend(log, "tol.q.badcodes", s->QueueBadCodes, 1);
    XhciLogAppend(log, "tol.q.unmatched", s->QueueUnmatched, 1);
    XhciLogAppend(log, "tol.q.foreign", s->QueueForeign, 1);
    XhciLogAppend(log, "tol.q.halts", s->QueueHalts, 1);
    XhciLogAppend(log, "tol.retry.diverts", s->RetryDiverts, 1);
    XhciLogAppend(log, "tol.retry.resets", s->RetryResets, 1);
    XhciLogAppend(log, "tol.retry.recovered", s->RetryRecovered, 1);
    XhciLogAppend(log, "tol.retry.exhausted", s->RetryExhausted, 1);
    XhciLogAppend(log, "tol.retry.replayed", s->RetryReplayed, 1);
    XhciLogAppend(log, "tol.retry.resetfailed", s->RetryResetFailed, 1);
    XhciLogAppend(log, "tol.cycle.refused.code",
                  s->Cycles[XHCI_TOL_CYCLE_REFUSED_CODE], 1);
    XhciLogAppend(log, "tol.cycle.halt.notd",
                  s->Cycles[XHCI_TOL_CYCLE_HALT_NO_TD], 1);
    XhciLogAppend(log, "tol.cycle.ped", s->Cycles[XHCI_TOL_CYCLE_PED], 1);
    XhciLogAppend(log, "tol.cycle.prepdo", s->CyclesPrePdo, 1);
    XhciLogAppend(log, "tol.cycle.dropped", s->CyclesDropped, 1);
    XhciLogAppend(log, "tol.cycle.budget", s->CyclesRefused, 1);
    XhciLogAppend(log, "tol.halt.reads", s->HaltReads, 1);
    XhciLogAppend(log, "tol.halt.stale", s->HaltStale, 1);
    XhciLogAppend(log, "tol.port.ped", s->PedFaults, 1);
    XhciLogAppend(log, "tol.port.oc", s->OcFaults, 1);
    XhciLogAppend(log, "tol.port.repowers", s->Repowers, 1);
    XhciLogAppend(log, "tol.loc.holds", s->Holds, 1);
    XhciLogAppend(log, "tol.hch.recoveries", s->HchRecoveries, 1);
    XhciLogAppend(log, "tol.window.refused", s->WindowRefused, 1);
    XhciLogAppend(log, "tol.window.count", ext->Tol.Window.Count, 1);
    XhciLogAppend(log, "tol.dead.episodes", s->DeadEpisodes, 1);
    XhciLogAppend(log, "tol.contained", s->Contained, 1);
    HcdLogHostWordsLocked((struct _HCD_CONTROLLER *)hc->Host, log, RDCU_XHCI_LOG_ISOLATION);
    XhciLogAppend(log, "tol.clock", ext->Tol.Clock, 1);
    for (i = 0; i < 256; i++) {
        if (s->Codes[i] != 0) {
            XhciLogAppend(log, "tol.code", i, 1);
            XhciLogAppend(log, "tol.code.count", s->Codes[i], 1);
        }
    }
    for (i = 0; i < XHCI_TOL_ROOT_PORTS; i++) {
        loc = &ext->Tol.RootLoc[i];
        if (loc->Charges != 0 || loc->Hold != XHCI_TOL_HOLD_NONE) {
            XhciLogAppend(log, "tol.loc.port", i + 1, 1);
            XhciLogAppend(log, "tol.loc.charges", loc->Charges, 1);
            XhciLogAppend(log, "tol.loc.reenums", loc->Reenums, 1);
            XhciLogAppend(log, "tol.loc.repowers", loc->Repowers, 1);
            XhciLogAppend(log, "tol.loc.hold", loc->Hold, 1);
            XhciLogAppend(log, "tol.loc.rearms", loc->Rearms, 1);
        }
    }
    /* A hub port's location by its port object's location number, past the
     * root ports' (hcd.h, HCD_PORT). */
    for (i = 0; i < XHCI_TOL_HUB_LOCS; i++) {
        loc = &ext->Tol.HubLoc[i];
        if (loc->Charges != 0 || loc->Hold != XHCI_TOL_HOLD_NONE) {
            XhciLogAppend(log, "tol.loc.port", XHCI_TOL_ROOT_PORTS + i + 1, 1);
            XhciLogAppend(log, "tol.loc.charges", loc->Charges, 1);
            XhciLogAppend(log, "tol.loc.reenums", loc->Reenums, 1);
            XhciLogAppend(log, "tol.loc.repowers", loc->Repowers, 1);
            XhciLogAppend(log, "tol.loc.hold", loc->Hold, 1);
            XhciLogAppend(log, "tol.loc.rearms", loc->Rearms, 1);
        }
    }
}
/*
 * The counter block, appended under the lock at a stop's flush: the set the
 * miniport published (branch 1.2.0.0, xhciLogCountersLocked), less what the
 * HCD has no field for, plus the HCD's own transfer-path and pool counts.
 * Controller lock held. Context: work, controller lock held; no other lock taken.
 */
static VOID hcdLogCountersLocked(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    PXHCI_LOG log;
    ULONG i;

    ext = &hc->Hc;
    log = &ext->Log;
    XhciTimersPublish(&hc->Timers, hc->Counters.TimerLateMax, hc->Counters.TimerLate);
    XhciLogAppend(log, "ext.flags", ext->Flags, 1);
    XhciLogAppend(log, "init.step", ext->InitStep, 1);
    XhciLogAppend(log, "init.status", ext->InitStatus, 1);
    XhciLogAppend(log, "ctrl.failed", ext->ControllerFailed, 1);
    XhciLogAppend(log, "ctrl.reset.calls", ext->ResetControllerCalls, 1);
    XhciLogAppend(log, "ctrl.recover.attempts", ext->RecoveryAttempts, 1);
    XhciLogAppend(log, "ctrl.recover.done", ext->RecoveryCompletions, 1);
    XhciLogAppend(log, "isr.entries", ext->InterruptCount, 1);
    XhciLogAppend(log, "isr.claimed", ext->InterruptsClaimed, 1);
    XhciLogAppend(log, "dpc.count", ext->DpcCount, 1);
    XhciLogAppend(log, "imod.interval", ext->ImodInterval, 1);
    XhciLogAppend(log, "imod.readback", ext->ImodReadback, 1);
    XhciLogAppend(log, "events.total", ext->EventsTotal, 1);
    XhciLogAppend(log, "slots.enabled", hc->Counters.SlotsEnabled, 1);
    XhciLogAppend(log, "devices.addressed", hc->Counters.DevicesAddressed, 1);
    XhciLogAppend(log, "cmd.issued", ext->CommandsIssued, 1);
    XhciLogAppend(log, "cmd.timedout", ext->CommandsTimedOut, 1);
    XhciLogAppend(log, "cmd.abandoned", ext->CommandsAbandoned, 1);
    XhciLogAppend(log, "quiesce.failures", ext->QuiesceFailures, 1);
    XhciLogAppend(log, "restore.stale.dropped", ext->RestoreEventsDiscarded,
                  1);
    XhciLogAppend(log, "restore.fatal", ext->RestoreEventsFatal, 1);
    XhciLogAppend(log, "restore.lastfatal.kind", ext->RestoreFatalKind, 1);
    XhciLogAppend(log, "restore.lastfatal.code", ext->RestoreFatalCode, 1);
    XhciLogAppend(log, "power.suspends", ext->SuspendCount, 1);
    XhciLogAppend(log, "power.resumes", ext->ResumeReinits, 1);
    HcdLogHostWordsLocked((struct _HCD_CONTROLLER *)hc->Host, log, RDCU_XHCI_LOG_URB);
    HcdLogHostWordsLocked((struct _HCD_CONTROLLER *)hc->Host, log, RDCU_XHCI_LOG_STREAMS);
    XhciLogAppend(log, "enum.cmd.timedout", hc->EnumCommandsTimedOut, 1);
    XhciLogAppend(log, "enum.cmd.refused", hc->EnumCommandsRefused, 1);
    XhciLogAppend(log, "cmd.left.refused", hc->CmdLeftRefused, 1);
    XhciLogAppend(log, "cmd.left.settled", hc->CmdLeftSettled, 1);
    XhciLogAppend(log, "cmd.settle.commands", hc->CmdSettleCommands, 1);
    XhciLogAppend(log, "cmd.enable.held", hc->CmdEnableRefused, 1);
    XhciLogAppend(log, "enum.cmd.busy", hc->EnumCommandsBusy, 1);
    XhciLogAppend(log, "enum.cmd.busy.cleared", hc->EnumCommandsBusyCleared,
                  1);
    HcdLogHostWordsLocked((struct _HCD_CONTROLLER *)hc->Host, log, RDCU_XHCI_LOG_ENUM);
    XhciLogAppend(log, "enum.wait.drains", hc->EnumWaitDrains, 1);
    XhciLogAppend(log, "enum.xfer.timedout", hc->EnumTransfersTimedOut, 1);
    XhciLogAppend(log, "enum.xfer.departed", hc->EnumTransfersDeparted, 1);
    XhciLogAppend(log, "serial.ids", hc->SerialIdsTaken, 1);
    XhciLogAppend(log, "serial.refused", hc->SerialIdsRefused, 1);
    XhciLogAppend(log, "serial.readfailed", hc->SerialReadsFailed, 1);
    HcdLogHostWordsLocked((struct _HCD_CONTROLLER *)hc->Host, log, RDCU_XHCI_LOG_SERIAL);
    XhciLogAppend(log, "serial.deferred", hc->SerialDeferrals, 1);
    XhciLogAppend(log, "serial.defer.ok", hc->SerialDeferOk, 1);
    XhciLogAppend(log, "serial.defer.fail", hc->SerialDeferFailed, 1);
    /* Task 45.40: each root port's identity memory and deferral latch, from
     * the port's own state, which a log note can be overwritten before. */
    for (i = 0; i < XHCI_MAX_ROOT_PORTS; i++) {
        if (hc->Ports[i].Id.VidPid != 0 || hc->Ports[i].Id.Latch != 0) {
            XhciLogAppend(log, "id.port", i + 1, 1);
            XhciLogAppend(log, "id.mem.vidpid", hc->Ports[i].Id.VidPid, 1);
            XhciLogAppend(log, "id.mem.serial", hc->Ports[i].Id.Serial, 1);
            XhciLogAppend(log, "id.defer.latch", hc->Ports[i].Id.Latch, 1);
        }
    }
    /* And each place behind a hub that has a record. */
    for (i = 0; i < HCD_ID_PLACES; i++) {
        if (hc->IdPlaces[i].Key != 0) {
            XhciLogAppend(log, "id.place", hc->IdPlaces[i].Key, 1);
            XhciLogAppend(log, "id.mem.vidpid", hc->IdPlaces[i].VidPid, 1);
            XhciLogAppend(log, "id.mem.serial", hc->IdPlaces[i].Serial, 1);
            XhciLogAppend(log, "id.defer.latch", hc->IdPlaces[i].Latch, 1);
        }
    }
    XhciLogAppend(log, "fastpoll.mode", hc->FastPollMode, 1);
    XhciLogAppend(log, "fastpoll.opened", hc->FastPollOpened, 1);
    XhciLogAppend(log, "fastpoll.fallbacks", hc->FastPollFallbacks, 1);
    HcdLogHostWordsLocked((struct _HCD_CONTROLLER *)hc->Host, log, RDCU_XHCI_LOG_DOOR);
    XhciLogAppend(log, "log.dropped", log->BytesDropped, 1);
    XhciLogAppend(log, "log.errors.overbudget", ext->LogErrorsOverBudget, 1);
    XhciLogAppend(log, "log.appends", log->Appends, 1);
    XhciLogAppend(log, "log.suppressed", log->Suppressed, 1);
    XhciLogAppend(log, "log.emits", log->DebugViewEmits, 1);
    /* Event delivery (design record 15 section 8). */
    XhciLogAppend(log, "intr.mode.read", hc->Counters.IntrModeRead, 1);
    XhciLogAppend(log, "intr.mode", hc->Counters.IntrMode, 1);
    XhciLogAppend(log, "intr.delivery", hc->Counters.IntrDelivery, 1);
    XhciLogAppend(log, "intr.reason", hc->Counters.IntrReason, 1);
    XhciLogAppend(log, "intr.pin.status", hc->Counters.IntrPinStatus, 1);
    XhciLogAppend(log, "intr.pin", hc->Counters.IntrPin, 1);
    XhciLogAppend(log, "poll.idle.ms", hc->Counters.PollIdleMs, 1);
    XhciLogAppend(log, "poll.active.ms", hc->Counters.PollActiveMs, 1);
    XhciLogAppend(log, "poll.role", hc->Counters.PollRole, 1);
    XhciLogAppend(log, "poll.period.last", hc->Counters.PollPeriodLast, 1);
    XhciLogAppend(log, "poll.state.last", hc->Counters.PollStateLast, 1);
    XhciLogAppend(log, "poll.runs", hc->Counters.PollRuns, 1);
    XhciLogAppend(log, "poll.runs.events", hc->Counters.PollRunsWithEvents,
                  1);
    XhciLogAppend(log, "poll.peeks", hc->Counters.PollPeeks, 1);
    XhciLogAppend(log, "poll.peek.hits", hc->Counters.PollPeekHits, 1);
    XhciLogAppend(log, "poll.promotions", hc->Counters.PollPromotions, 1);
    XhciLogAppend(log, "poll.parks", hc->Counters.PollParks, 1);
    XhciLogAppend(log, "poll.kicks", hc->Counters.PollKicks, 1);
    XhciLogAppend(log, "poll.displaced", hc->Counters.PollArmsDisplaced, 1);
    XhciLogAppend(log, "poll.interval.min", hc->Counters.PollIntervalMinMs,
                  1);
    XhciLogAppend(log, "poll.interval.max", hc->Counters.PollIntervalMaxMs,
                  1);
    XhciLogAppend(log, "poll.interval.discarded",
                  hc->Counters.PollIntervalsDiscarded, 1);
    XhciLogAppend(log, "watch.looks", hc->Counters.WatchLooks, 1);
    XhciLogAppend(log, "watch.asserted", hc->Counters.WatchAsserted, 1);
    XhciLogAppend(log, "watch.stale", hc->Counters.WatchStalePairs, 1);
    XhciLogAppend(log, "intr.moves", hc->Counters.LineMoves, 1);
    XhciLogAppend(log, "intr.retire.attempts",
                  hc->Counters.LineRetireAttempts, 1);
    XhciLogAppend(log, "intr.retire.state", ext->LineRetireState, 1);
    XhciLogAppend(log, "intr.moved.masked", hc->Counters.LineMoveMasked, 1);
    XhciLogAppend(log, "intr.values.found", hc->Counters.IntrValuesFound, 1);
    /* The finer timer (task 38.3; design record 15 section 7.2.9). */
    XhciLogAppend(log, "poll.timer.switch.read", hc->Counters.TmrSwitchRead,
                  1);
    XhciLogAppend(log, "poll.timer.switch", hc->Counters.TmrSwitch, 1);
    XhciLogAppend(log, "poll.timer.source", hc->Counters.TmrSource, 1);
    XhciLogAppend(log, "poll.timer.thread", hc->Counters.TmrThread, 1);
    XhciLogAppend(log, "poll.timer.held", hc->Counters.TmrHeld, 1);
    XhciLogAppend(log, "poll.timer.holds", hc->Counters.TmrHolds, 1);
    XhciLogAppend(log, "poll.timer.releases", hc->Counters.TmrReleases, 1);
    XhciLogAppend(log, "poll.timer.releases.forced",
                  hc->Counters.TmrReleasesForced, 1);
    XhciLogAppend(log, "poll.timer.holds.raced", hc->Counters.TmrHoldsRaced,
                  1);
    XhciLogAppend(log, "poll.timer.obs.crossed", hc->Counters.TmrObsCrossed,
                  1);
    XhciLogAppend(log, "poll.timer.desired", hc->Counters.TmrDesired, 1);
    XhciLogAppend(log, "poll.timer.actual.held", hc->Counters.TmrActualHeld,
                  1);
    XhciLogAppend(log, "poll.timer.actual.released",
                  hc->Counters.TmrActualReleased, 1);
    XhciLogAppend(log, "poll.timer.release.cause",
                  hc->Counters.TmrReleaseCause, 1);
    XhciLogAppend(log, "poll.timer.held.ms", hc->Counters.TmrHeldMs, 1);
    XhciLogAppend(log, "poll.timer.obs.released.count",
                  hc->Counters.TmrObsReleasedCount, 1);
    XhciLogAppend(log, "poll.timer.obs.released.sum",
                  hc->Counters.TmrObsReleasedSumMs, 1);
    XhciLogAppend(log, "poll.timer.obs.released.late",
                  hc->Counters.TmrObsReleasedLate, 1);
    XhciLogAppend(log, "poll.timer.obs.held.count",
                  hc->Counters.TmrObsHeldCount, 1);
    XhciLogAppend(log, "poll.timer.obs.held.sum",
                  hc->Counters.TmrObsHeldSumMs, 1);
    XhciLogAppend(log, "poll.timer.obs.held.late",
                  hc->Counters.TmrObsHeldLate, 1);
    XhciLogAppend(log, "hlpr.msi.verdict", hc->Counters.HlprMsiVerdict, 1);
    XhciLogAppend(log, "hlpr.timer.verdict", hc->Counters.HlprTimerVerdict,
                  1);
#if defined(XHCI_FLAVOUR_QEMU)
    /* The stand-in dead line's withheld claims (record 15 section 11), at
     * every stop: mode 1 under the latch has no move to note them at. */
    XhciLogAppend(log, "qemu.inj.deadline.isr", (ULONG)hc->QemuDeadClaims,
                  1);
#endif
    /* Selective suspend (design record 14; 36.33). */
    XhciLogAppend(log, "susp.switch.read", hc->Counters.SuspSwitchRead, 1);
    XhciLogAppend(log, "susp.switch", hc->Counters.SuspSwitch, 1);
    XhciLogAppend(log, "susp.suspends", hc->Counters.SuspSuspendsBegun, 1);
    XhciLogAppend(log, "susp.resumes", hc->Counters.SuspResumesBegun, 1);
    XhciLogAppend(log, "susp.wakes", hc->Counters.SuspWakesBegun, 1);
    XhciLogAppend(log, "susp.out.suspended", hc->Counters.SuspSuspended, 1);
    XhciLogAppend(log, "susp.out.active", hc->Counters.SuspActive, 1);
    XhciLogAppend(log, "susp.out.refused", hc->Counters.SuspRefused, 1);
    XhciLogAppend(log, "susp.refused.reason", hc->Counters.SuspRefusedReason, 1);
    XhciLogAppend(log, "susp.out.uncertain", hc->Counters.SuspUncertain, 1);
    XhciLogAppend(log, "susp.out.gone", hc->Counters.SuspGone, 1);
    XhciLogAppend(log, "susp.arms", hc->Counters.SuspArms, 1);
    XhciLogAppend(log, "susp.disarms", hc->Counters.SuspDisarms, 1);
    XhciLogAppend(log, "susp.wake.events", hc->Counters.SuspWakeEvents, 1);
    XhciLogAppend(log, "susp.wake.unclaimed", hc->Counters.SuspWakeUnclaimed, 1);
    XhciLogAppend(log, "susp.waitwake.done", hc->Counters.SuspWaitWakesCompleted, 1);
    XhciLogAppend(log, "susp.stale", hc->Counters.SuspStaleSamples, 1);
    XhciLogAppend(log, "susp.dirp.pended", hc->Counters.SuspDxPended, 1);
    XhciLogAppend(log, "susp.dx.stale", hc->Counters.SuspDxStale, 1);
    XhciLogAppend(log, "susp.slow.deferred", hc->Counters.SuspSlowDeferred, 1);
    XhciLogAppend(log, "idle.batches", hc->Counters.IdleBatches, 1);
    XhciLogAppend(log, "idle.calls", hc->Counters.IdleCalls, 1);
    XhciLogAppend(log, "idle.returns", hc->Counters.IdleReturns, 1);
    XhciLogAppend(log, "idle.skips", hc->Counters.IdleSkips, 1);
    XhciLogAppend(log, "idle.cancels", hc->Counters.IdleCancels, 1);
    XhciLogAppend(log, "idle.abandoned", hc->Counters.IdleAbandoned, 1);
    XhciLogAppend(log, "idle.quarantined", hc->Counters.IdleQuarantined, 1);
    XhciLogAppend(log, "susp.notes.suppressed", hc->Counters.SuspNotesSuppressed, 1);
    /* Stage B (36.38; design record 14 section 8.10). */
    XhciLogAppend(log, "susp.ss.arms", hc->Counters.SsSuspArms, 1);
    XhciLogAppend(log, "susp.ss.arm.refused",
                  hc->Counters.SsSuspArmRefused, 1);
    XhciLogAppend(log, "susp.ss.disarms", hc->Counters.SsSuspDisarms, 1);
    XhciLogAppend(log, "susp.ss.disarm.failed",
                  hc->Counters.SsSuspDisarmFailed, 1);
    XhciLogAppend(log, "susp.ss.hub.u3", hc->Counters.SsSuspHubU3, 1);
    XhciLogAppend(log, "susp.ss.hub.resumes",
                  hc->Counters.SsSuspHubResumes, 1);
    XhciLogAppend(log, "susp.ss.cap.reads", hc->Counters.SsSuspCapReads, 1);
    XhciLogAppend(log, "susp.ss.cap.failed", hc->Counters.SsSuspCapFailed, 1);
    XhciLogAppend(log, "susp.ss.capable", hc->Counters.SsSuspCapable, 1);
    XhciLogAppend(log, "susp.ss.far", hc->Counters.SsSuspFarInterfaces, 1);
    XhciLogAppend(log, "susp.fw.events", hc->Counters.FuncWakeEvents, 1);
    XhciLogAppend(log, "susp.fw.closed", hc->Counters.FuncWakeClosed, 1);
    XhciLogAppend(log, "susp.fw.as.event", hc->Counters.FuncWakeAsEvent, 1);
    XhciLogAppend(log, "susp.fw.in.sequence",
                  hc->Counters.FuncWakeInSequence, 1);
    XhciLogAppend(log, "susp.fw.ignored", hc->Counters.FuncWakeIgnored, 1);
    XhciLogAppend(log, "susp.fw.unattributed",
                  hc->Counters.FuncWakeUnattributed, 1);
    XhciLogAppend(log, "susp.dn.dropped", hc->Counters.DevNotifyDropped, 1);
    XhciLogAppend(log, "susp.ss.cap.settled",
                  hc->Counters.SsSuspCapSettled, 1);
    /* Composite devices as devnodes (task 36.43). */
    XhciLogAppend(log, "composite.parents", hc->Counters.CompositeParents,
                  1);
    XhciLogAppend(log, "composite.represented",
                  hc->Counters.CompositeRepresented, 1);
    /* Task 38.12: the composite devnode's own selects. */
    XhciLogAppend(log, "composite.selects", hc->Counters.CompositeSelects, 1);
    XhciLogAppend(log, "composite.refused",
                  hc->Counters.CompositeSelectRefused, 1);
    XhciLogAppend(log, "composite.rewrites", hc->Counters.CompositeRewrites,
                  1);
    XhciLogAppend(log, "composite.mismatches",
                  hc->Counters.CompositeMismatches, 1);
    XhciLogAppend(log, "composite.intervals",
                  hc->Counters.CompositeIntervals, 1);
    /* Issue 18's behind-hub speed IDs. */
    XhciLogAppend(log, "hub.speed.nospeed",
                  hc->Counters.TopoBehindHubNoSpeed, 1);
    XhciLogAppend(log, "hub.speed.fallbacks",
                  hc->Counters.Usb2HubSpeedFallbacks, 1);
    /* Controllers below xHCI 1.0 (task 38.11): what a refused start's
     * flush carries at XhciLogVerbosity 0 (design record 17 section
     * 4.14.7). */
    XhciLogAppend(log, "hc.versions", hc->Counters.HciVersions, 1);
    XhciLogAppend(log, "hc.accept096", hc->Counters.HciAccept096Value, 1);
    XhciLogAppend(log, "hc.version.policy", hc->Counters.HciVersionPolicy, 1);
    hcdLogTolLocked(hc, log);
}


#define LOGX_LF             10
#define LOGX_IDENT_WORDS    9UL
#define LOGX_CHUNK          64

/* The bounds of record 0037, section 3.2, "Limits": the log state at most
   64 words, the counters at most 4,096. */
XHCI_C_ASSERT(xhci_logx_state_bound, XHCI_LOGX_STATE_WORDS <= 64);
XHCI_C_ASSERT(xhci_logx_counters_bound, sizeof(XHCIHC_COUNTERS) <= 4096 * sizeof(ULONG));
XHCI_C_ASSERT(xhci_logx_counters_words, sizeof(XHCIHC_COUNTERS) % sizeof(ULONG) == 0);
/* XHCI_LOG's 22 words from Enabled to FlushFailures, then ErrorRecords */
XHCI_C_ASSERT(xhci_logx_state_run,
              XHCI_FIELD_OFFSET(XHCI_LOG, FlushFailures) - XHCI_FIELD_OFFSET(XHCI_LOG, Enabled) ==
              21 * sizeof(ULONG));
XHCI_C_ASSERT(xhci_logx_error_slots, XHCI_LOG_ERROR_SLOTS == 64);

#define LOGX_COUNTER_WORDS  ((ULONG)(sizeof(XHCIHC_COUNTERS) / sizeof(ULONG)))

/* A look, the controller lock held (record 0037, section 3.3): the epoch's
   check first, then a drop noted. */
static VOID xhciLogxLook(PXHCI_CORE core)
{
    PXHCI_EXTENSION ext = &core->Hc;
    ULONG dropped = ext->Log.BytesDropped;

    if (!core->Logx.Valid || core->Logx.Epoch != ext->StartEpoch) {
        /* another start's state: reset, the clears kept */
        core->Logx.Valid = 1;
        core->Logx.Epoch = ext->StartEpoch;
        core->Logx.Drained = 0;
        core->Logx.DrainEnd = 0;
        core->Logx.LastByte = 0;
        core->Logx.Untouched = 1;
        core->Logx.DroppedSeen = 0;
        core->Logx.DroppedSinceDrain = 0;
        core->Logx.ClearAt = 0;
        core->Logx.ClearLive = 0;
    }
    if (dropped != 0) {
        core->Logx.Untouched = 0;
    }
    if (dropped != core->Logx.DroppedSeen) {
        core->Logx.DroppedSinceDrain = 1;
        core->Logx.DroppedSeen = dropped;
    }
    /* a clear is told apart from a cursor only within 2^31 records */
    if (core->Logx.ClearLive && ext->Log.Appends - core->Logx.ClearAt >= RDCU_LOGW_HALF) {
        core->Logx.ClearLive = 0;
    }
}

ULONG XhciLogxDrain(PXHCI_CORE core, UCHAR *out, ULONG capacity)
{
    PXHCI_LOG log = &core->Hc.Log;
    ULONG took;

    xhciLogxLook(core);
    took = XhciLogDrain(log, out, capacity);
    if (took != 0) {
        core->Logx.Drained += took;
        core->Logx.DrainEnd = core->Logx.Drained + log->BytesDropped;
        core->Logx.LastByte = out[took - 1];
        core->Logx.DroppedSinceDrain = 0;
        core->Logx.DroppedSeen = log->BytesDropped;
        core->Logx.Untouched = 0;
    }
    return took;
}

/* The held byte at offset i from the oldest. */
static UCHAR xhciLogxByte(PXHCI_LOG log, ULONG i)
{
    return log->Ring[(log->Head + XHCI_LOG_RING_BYTES - log->Used + i) & XHCI_LOG_RING_MASK];
}

/* Whether the oldest held byte begins a record (the head comment's rules). */
static BOOLEAN xhciLogxBegins(PXHCI_CORE core)
{
    PXHCI_LOG log = &core->Hc.Log;

    if (core->Logx.Untouched && log->BytesDropped == 0) {
        return TRUE;
    }
    if (!core->Logx.DroppedSinceDrain && core->Logx.Drained + log->BytesDropped == core->Logx.DrainEnd) {
        return (BOOLEAN)(core->Logx.LastByte == LOGX_LF);
    }
    if (log->Used < XHCI_LOG_RING_BYTES) {
        return (BOOLEAN)(log->Ring[(log->Head + XHCI_LOG_RING_BYTES - log->Used - 1) & XHCI_LOG_RING_MASK] ==
                         LOGX_LF);
    }
    return FALSE;
}

/* A words section at *at: whole when it fits in max, else left out; its
   entry at entryAt. words RDCU_NULL: OFF at this verbosity. */
static VOID xhciLogxWords(RDCU_LOG_PART *part, ULONG entryAt, ULONG kind, ULONG epoch, const ULONG *words,
                          ULONG count, ULONG *at)
{
    RDCU_LOGW_ENTRY en;
    ULONG bytes = count * 4UL;
    ULONG i;

    en.Kind = kind;
    en.Instance = part->Instance;
    en.Version = 1;
    en.Flags = 0;
    en.Offset = en.Bytes = en.First = en.Next = en.Lost = en.Units = 0;
    en.Epoch = epoch;
    if (words == NULL) {
        en.Flags = RDCU_LOGS_OFF;
    } else if (*at <= part->Max && part->Max - *at >= bytes) {
        for (i = 0; i < count; i++) {
            RdcuLogwPut32(part->Image, *at + 4 * i, words[i]);
        }
        en.Offset = *at;
        en.Bytes = bytes;
        en.Units = count;
        *at += bytes;
    } else {
        en.Flags = RDCU_LOGS_CUT_BY_MAX;
        part->Cut = 1;
    }
    RdcuLogwEntry(part->Image, entryAt, &en);
}

/* The notes: the selection by a walk of the held bytes, copied straight
   into the image; *whole the bytes a whole answer takes from its start. */
static VOID xhciLogxNotes(PXHCI_CORE core, RDCU_LOG_PART *part, ULONG entryAt, ULONG *at, ULONG *whole)
{
    PXHCI_EXTENSION ext = &core->Hc;
    PXHCI_LOG log = &ext->Log;
    RDCU_LOGW_ENTRY en;
    ULONG h = log->Used;
    ULONG r = log->Appends;
    ULONG lfs = 0, skip = 0, f, held, start, lost = 0, flags = 0;
    ULONG a, b, n, q, s, k, room, i;

    for (i = 0; i < h; i++) {
        if (xhciLogxByte(log, i) == LOGX_LF) {
            lfs++;
        }
    }
    f = r - lfs;
    if (h != 0 && !xhciLogxBegins(core)) {
        /* the oldest held bytes the tail of record r - lfs: skipped */
        while (skip < h - 1 && xhciLogxByte(log, skip) != LOGX_LF) {
            skip++;
        }
        skip++;
        f++;
        flags |= RDCU_LOGS_CUT;
    }
    held = r - f;
    room = 0;
    if (part->Image != NULL && *at <= part->Max) {
        room = (part->Max - *at) & ~3UL;
    }
    if (part->Mode == RDCU_LOG_NEWEST) {
        /* the newest whole records that fit, walking back from the end */
        *whole = h - skip;
        b = h;
        a = h;
        n = 0;
        while (a > skip) {
            s = a - 1;          /* the LF that ends this record */
            while (s > skip && xhciLogxByte(log, s - 1) != LOGX_LF) {
                s--;
            }
            if (b - s > room) {
                break;
            }
            a = s;
            n++;
        }
        start = r - n;
        if (n < held) {
            flags |= RDCU_LOGS_CUT_BY_MAX;
        }
    } else {
        start = f;
        if (part->HasCursor) {
            flags |= RdcuLogwCursor(r, f, core->Logx.ClearLive, core->Logx.ClearAt, ext->StartEpoch,
                                    part->CurEpoch, part->CurNext, &start, &lost);
        }
        /* the start record's first byte, by its count of LFs from skip */
        a = skip;
        for (k = start - f; k > 0 && a < h; k--) {
            while (a < h && xhciLogxByte(log, a) != LOGX_LF) {
                a++;
            }
            a++;
        }
        if (a > h) {
            a = h;
        }
        *whole = h - a;
        b = a;
        n = 0;
        while (b < h) {
            q = b;
            while (q < h && xhciLogxByte(log, q) != LOGX_LF) {
                q++;
            }
            if (q >= h || q + 1 - a > room) {
                break;
            }
            b = q + 1;
            n++;
        }
        if (b < h) {
            flags |= RDCU_LOGS_CUT_BY_MAX;
        }
    }
    if (log->DebugViewEnabled) {
        flags |= RDCU_LOGS_EMITTED;
    }
    if (part->Image == NULL) {
        return;
    }
    if (flags & RDCU_LOGS_CUT_BY_MAX) {
        part->Cut = 1;
    }
    for (i = a; i < b; i++) {
        part->Image[*at + i - a] = xhciLogxByte(log, i);
    }
    for (i = b - a; i < RDCU_LOGW_PAD4(b - a); i++) {
        part->Image[*at + i] = 0;
    }
    en.Kind = RDCU_LOG_KIND_XHCI_NOTES;
    en.Instance = part->Instance;
    en.Version = 1;
    en.Flags = flags;
    en.Offset = (*at <= part->Max) ? *at : 0;
    en.Bytes = b - a;
    en.Epoch = ext->StartEpoch;
    en.First = start;
    en.Next = start + n;
    en.Lost = lost;
    en.Units = n;
    RdcuLogwEntry(part->Image, entryAt, &en);
    *at += RDCU_LOGW_PAD4(b - a);
}

RDCU_STATUS XhciLogxPart(PXHCI_CORE core, const RDCU_PCI_ID *id, RDCU_LOG_PART *part)
{
    PXHCI_EXTENSION ext = &core->Hc;
    PXHCI_LOG log = &ext->Log;
    XHCI_LOCK_WORD irql;
    ULONG ident[LOGX_IDENT_WORDS];
    ULONG state[XHCI_LOGX_STATE_WORDS];
    const ULONG *run;
    ULONG level, epoch, at, notesWhole = 0, i;

    part->Needed = 0;
    part->Cut = 0;
    part->End = part->At;
    at = part->At;
    XhciControllerLockAcquire(ext, &irql);
    xhciLogxLook(core);
    level = log->Verbosity;
    epoch = ext->StartEpoch;
    /* the identity: the location not known to the core (question 1179) */
    ident[0] = RDCU_LOG_CORE_XHCI;
    ident[1] = RDCU_LOG_IDENT_NONE;
    ident[2] = id != NULL ? ((id->Vendor & 0xFFFFUL) | ((id->Device & 0xFFFFUL) << 16)) : RDCU_LOG_IDENT_NONE;
    ident[3] = id != NULL ? ((id->Revision & 0xFFUL) | ((id->Class & 0xFFFFFFUL) << 8)) : RDCU_LOG_IDENT_NONE;
    /* started: the flag the stop clears, not StartEpoch, which says only
       that a start was tried (record 0060, section 4) */
    ident[4] = (ext->Flags & XHCI_EXT_FLAG_STARTED) != 0 ? 1UL : 0UL;
    ident[5] = ext->ControllerFailed != 0 ? 1UL : 0UL;
    ident[6] = log->Verbosity;
    ident[7] = log->VerbosityRead;
    ident[8] = log->VerbosityRefused;
    part->Needed += LOGX_IDENT_WORDS * 4UL;
    if (level >= XHCI_LOG_VERBOSITY_COUNTERS) {
        run = &log->Enabled;
        for (i = 0; i < 22; i++) {
            state[i] = run[i];
        }
        for (i = 0; i < 16; i++) {
            state[22 + i] = (ULONG)log->ErrorRecords[4 * i] | ((ULONG)log->ErrorRecords[4 * i + 1] << 8) |
                            ((ULONG)log->ErrorRecords[4 * i + 2] << 16) |
                            ((ULONG)log->ErrorRecords[4 * i + 3] << 24);
        }
        state[38] = core->Logx.Drained;
        state[39] = core->Logx.Clears;
        state[40] = core->Logx.ClearLive ? core->Logx.ClearAt : RDCU_LOG_IDENT_NONE;
        part->Needed += XHCI_LOGX_STATE_WORDS * 4UL + LOGX_COUNTER_WORDS * 4UL;
    }
    if (part->Image != NULL) {
        /* the small words sections first, whole, before the notes take
           what room is left (question 1181) */
        xhciLogxWords(part, part->EntryAt, RDCU_LOG_KIND_CTL_IDENT, epoch, ident, LOGX_IDENT_WORDS, &at);
        xhciLogxWords(part, part->EntryAt + RDCU_LOG_ENTRY_BYTES, RDCU_LOG_KIND_XHCI_LOG_STATE, epoch,
                      level >= XHCI_LOG_VERBOSITY_COUNTERS ? state : (const ULONG *)NULL,
                      XHCI_LOGX_STATE_WORDS, &at);
        xhciLogxWords(part, part->EntryAt + 2 * RDCU_LOG_ENTRY_BYTES, RDCU_LOG_KIND_XHCI_COUNTERS, epoch,
                      level >= XHCI_LOG_VERBOSITY_COUNTERS ? (const ULONG *)&core->Counters : (const ULONG *)NULL,
                      LOGX_COUNTER_WORDS, &at);
    }
    if (level >= XHCI_LOG_VERBOSITY_RING) {
        xhciLogxNotes(core, part, part->EntryAt + 3 * RDCU_LOG_ENTRY_BYTES, &at, &notesWhole);
        part->Needed += RDCU_LOGW_PAD4(notesWhole);
    } else if (part->Image != NULL) {
        xhciLogxWords(part, part->EntryAt + 3 * RDCU_LOG_ENTRY_BYTES, RDCU_LOG_KIND_XHCI_NOTES, epoch,
                      (const ULONG *)NULL, 0, &at);
    }
    XhciControllerLockRelease(ext, irql);
    part->End = at;
    return RDCU_OK;
}

RDCU_STATUS XhciLogxClear(PXHCI_CORE core)
{
    PXHCI_EXTENSION ext = &core->Hc;
    XHCI_LOCK_WORD irql;
    UCHAR chunk[LOGX_CHUNK];

    XhciControllerLockAcquire(ext, &irql);
    xhciLogxLook(core);
    while (XhciLogxDrain(core, chunk, LOGX_CHUNK) != 0) {
    }
    core->Logx.ClearAt = ext->Log.Appends;
    core->Logx.ClearLive = 1;
    core->Logx.Clears++;
    XhciControllerLockRelease(ext, irql);
    return RDCU_OK;
}

/* Serialized work, no contract lock on entry. Stop/unmap/destruction and
 * sink settings are excluded externally. Emits only with all locks released;
 * borrowed bytes remain live through each synchronous callback. */
XHCI_LOG_FLUSH_RESULT XhciLogFlushRun(PXHCI_CORE core, ULONG reason, ULONG counters)
{
    XHCI_LOG_FLUSH_RESULT result;
    PXHCI_EXTENSION ext;
    XHCI_LOCK_WORD word;
    ULONG chunk;
    UCHAR bytes[256];

    result.State = XHCI_LOG_RUN_INVALID;
    result.Decision = 0;
    result.AcceptedBytes = 0;
    if (core == NULL || core->Hc.Signature != XHCI_EXTENSION_SIGNATURE) return result;
    ext = &core->Hc;
    XhciControllerLockAcquire(ext, &word);
    if (core->FlushBusy) {
        result.State = XHCI_LOG_RUN_BUSY;
        XhciControllerLockRelease(ext, word);
        return result;
    }
    if (!ext->Log.DebugViewEnabled) {
        result.State = XHCI_LOG_RUN_DISABLED;
        XhciControllerLockRelease(ext, word);
        return result;
    }
    core->FlushBusy = 1;
    XhciControllerLockRelease(ext, word);
    if (!HcdLogEmit((struct _HCD_CONTROLLER *)core->Host, NULL, 0)) {
        result.State = XHCI_LOG_RUN_SINK_OFF;
        goto finished;
    }
    XhciControllerLockAcquire(ext, &word);
    if (counters) {
        ext->Log.Publishing = 1;
        hcdLogCountersLocked(core);
    }
    result.Decision = XhciLogFlushBegin(&ext->Log, reason);
    ext->Log.Publishing = 0;
    XhciControllerLockRelease(ext, word);
    if (result.Decision != XHCI_LOG_FLUSH_GO) {
        result.State = XHCI_LOG_RUN_NO_GO;
        goto finished;
    }
    for (;;) {
        XhciControllerLockAcquire(ext, &word);
        chunk = XhciLogxDrain(core, bytes, sizeof(bytes));
        XhciControllerLockRelease(ext, word);
        if (chunk == 0) break;
        /* Probe promises full acceptance for the run. A short result is
         * a host contract violation; it cannot make drained bytes reappear. */
        (void)HcdLogEmit((struct _HCD_CONTROLLER *)core->Host, bytes, chunk);
        result.AcceptedBytes += chunk;
    }
    XhciControllerLockAcquire(ext, &word);
    if (result.AcceptedBytes != 0) {
        ext->Log.DebugViewEmits++;
        ext->Log.DebugViewBytes += result.AcceptedBytes;
    }
    XhciLogFlushEnd(&ext->Log, result.AcceptedBytes, 1);
    XhciControllerLockRelease(ext, word);
    result.State = XHCI_LOG_RUN_DONE;
finished:
    XhciControllerLockAcquire(ext, &word);
    core->FlushBusy = 0;
    XhciControllerLockRelease(ext, word);
    return result;
}
