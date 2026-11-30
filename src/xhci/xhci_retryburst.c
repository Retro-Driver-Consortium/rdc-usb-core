/* Retry burst orchestration, record 0078.
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#include "xhci_retryburst.h"
#include "xhci_enumctl.h"
#include "xhci_retryctl.h"
#include "hcd_svc.h"
#include "xhci_hw.h"
#include "xhci_dbg.h"
#include "rdcuxhc.h"


/* Nominal seconds of a tick count, rounded up, held to 16 bits. Context: any;
 * no lock acquired, caller holds the controller lock. */
static ULONG hcdRetrySeconds(ULONG ticks)
{
    ULONG s;

    s = (ticks / 10UL) + ((ticks % 10UL) != 0 ? 1UL : 0UL);
    return (s > 0xFFFFUL) ? 0xFFFFUL : s;
}

/*
 * The admission's inputs (record 38 sections 7.1 and 7.2). `scanSlots` 0
 * keeps DevicesLeft as `in` holds it: a sweep's port holds take it from the
 * admission hold, since device records are made and freed on the
 * controller work sequence alone, which is the one running the sweep. Controller
 * lock held; work or deferred context, no wait or acquisition.
 */
static VOID XhciRetryInputsLocked(PXHCI_CORE hc, PXHCI_TOL_RETRY_IN in,
                         ULONG scanSlots)
{
    PXHCI_EXTENSION ext;
    ULONG i;
    RDCU_RETRY_FACTS facts;

    ext = &hc->Hc;
    RdcuSvcRetryFacts((RDCU_HOST *)hc->Host, &facts);
    in->Value = ext->Retry.Value;
    in->Terminal = XhciTolTerminalEx(ext->ControllerFailed, ext->Tol.Unreadable,
                                     ext->Tol.Window.Refused,
                                     ext->RecoveryFailuresConsecutive,
                                     XHCI_RECOVERY_MAX_ATTEMPTS,
                                     (facts.MessageLost != 0) ? 1UL : 0UL);
    in->Pinned = hc->CommonBufferPinned ? 1UL : 0UL;
    in->Msg4Barred = facts.MessageBarred ? 1UL : 0UL;
    in->D0 = facts.Powered ? 1UL : 0UL;
    in->SuspendedInD0 = facts.SuspendedWhilePowered ? 1UL : 0UL;
    in->ExtSuspended = (ext->Flags & XHCI_EXT_FLAG_SUSPENDED) != 0 ? 1UL : 0UL;
    in->ShutLatched = hc->ShutLatched ? 1UL : 0UL;
    in->Leave = ext->Retry.Leave;
    /* The window mapped is part of a running lifetime here. */
    in->Started = (facts.Started &&
                   (ext->Flags & XHCI_EXT_FLAG_STARTED) != 0 &&
                   facts.WindowLive && ext->ResourceBase != 0)
                      ? 1UL
                      : 0UL;
    in->PnpStarted = facts.LifetimeAdmitted ? 1UL : 0UL;
    in->ThreadStop = hc->ThreadStop ? 1UL : 0UL;
    /* A leave raised while a command is waited for, under this lock. */
    in->CmdWaitLeave = (hc->CmdWaitLeave != 0) ? 1UL : 0UL;
    in->SlotsInvalidated = hc->SlotsInvalidated ? 1UL : 0UL;
    in->SlotsUnproven = hc->SlotsUnproven ? 1UL : 0UL;
    in->ReleaseProved = ext->Retry.ReleaseProved;
    if (scanSlots) {
        in->DevicesLeft = 0;
        for (i = 1; i <= XHCI_MAX_SLOTS && !in->DevicesLeft; i++) {
            in->DevicesLeft = (hc->SlotDevice[i] != NULL) ? 1UL : 0UL;
        }
    }
    in->Pad = 0;
}

/* The managed root ports and their count, for the sweep's end. The
 * controller work sequence; work context, no lock (the port map is fixed for
 * the lifetime). */
static ULONG hcdRetryManaged(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    ULONG count;
    ULONG port;

    ext = &hc->Hc;
    count = ext->PortMap.PortCount;
    if (count > XHCI_MAX_ROOT_PORTS) {
        count = XHCI_MAX_ROOT_PORTS;
    }
    for (port = 1; port <= count; port++) {
        hc->RetryManaged[port - 1] =
            XhciPortIsManaged(&ext->PortMap, port) ? (UCHAR)1 : (UCHAR)0;
    }
    return count;
}

/* The sweep's end carried out: the pure core's verdict per port (its
 * evidence already updated) given to the location observers, the drop
 * first, then the sample. The controller work sequence; work context, no
 * lock held (HcdTolLocObserve takes what it needs). */
static VOID hcdRetryFeed(PXHCI_CORE hc, ULONG count)
{
    ULONG i;
    UCHAR f;

    for (i = 0; i < count; i++) {
        f = hc->RetryFeed[i];
        if ((f & XHCI_RETRY_FEED_BREAK) != 0) {
            HcdTolLocObserve(hc, &hc->Ports[i], 0, 0, 0);
        }
        if ((f & XHCI_RETRY_FEED_SAMPLE) != 0) {
            HcdTolLocObserve(hc, &hc->Ports[i],
                             (f & XHCI_RETRY_FEED_CCS) != 0 ? 1UL : 0UL, 1,
                             (f & XHCI_RETRY_FEED_EDGE) != 0 ? 1UL : 0UL);
        }
    }
}

/* Every root port's evidence dropped, as a
 * discarded sweep drops it. The controller work sequence; work context, no
 * lock held. */
VOID XhciRetryBreakAll(PXHCI_CORE hc, ULONG now)
{
    ULONG count;

    count = hcdRetryManaged(hc);
    (VOID)XhciTolRetrySweepEnd(hc->RetryPort, hc->RetrySweep, hc->RetryManaged,
                               count, 1, 0, now, XHCI_TOL_STABLE_DISC_TICKS,
                               hc->RetryFeed);
    hcdRetryFeed(hc, count);
    hc->RetryHaveLast = 0;
}

/*
 * One sweep of the root ports: an admission hold,
 * then a hold per port, the controller lock released between them; a sweep
 * interrupted is discarded whole and is a missed pass. Returns 1 when an
 * episode completed. Context: work, lifecycle exclusion held, no controller
 * lock on entry; the controller lock is taken in short holds.
 */
ULONG XhciRetrySweep(PXHCI_CORE hc, ULONG now)
{
    PXHCI_EXTENSION ext;
    XHCI_TOL_RETRY_IN in;
    XHCI_LOCK_WORD lockWord;
    ULONG admitted;
    ULONG gen;
    ULONG usbcmd;
    ULONG usbsts;
    ULONG discard;
    ULONG off;
    ULONG offPort;
    ULONG hold;
    ULONG portsc;
    ULONG port;
    ULONG held;
    ULONG episodes;
    ULONG reval;
    ULONG count;
    ULONG gap;

    ext = &hc->Hc;
    discard = 0;
    off = 0;
    offPort = 0;
    gen = 0;
    usbcmd = 0;
    usbsts = 0;
    XhciControllerLockAcquire(ext, &lockWord);
    XhciRetryInputsLocked(hc, &in, 1);
    admitted = 0;
    if (XhciTolRetryAdmit(&in, 0) == XHCI_RETRY_ADMIT_OK) {
        reval = hcdRetryRevalLocked(ext);
        admitted = (reval == XHCI_RETRY_REVAL_NOT_NEEDED ||
                    reval == XHCI_RETRY_REVAL_EQUAL)
                       ? 1UL
                       : 0UL;
    }
    if (!admitted) {
        discard = 1;
    } else {
        gen = ext->Retry.LeaveGen;
        usbcmd = XhciReadOp(ext, XHCI_OP_USBCMD);
        usbsts = XhciReadOp(ext, XHCI_OP_USBSTS);
#if defined(XHCI_FLAVOUR_QEMU)
        usbcmd = XhciTestResetAnswer(ext, XHCI_OP_USBCMD, usbcmd);
        usbsts = XhciTestResetAnswer(ext, XHCI_OP_USBSTS, usbsts);
#endif
        if (usbsts == 0xFFFFFFFFUL) {
            discard = 1;
            off = 1;
        } else if (XhciTolResetRunning(usbcmd, usbsts)) {
            discard = 1;
        }
    }
    XhciControllerLockRelease(ext, lockWord);

    held = 0;
    for (port = 1; !discard && port <= ext->PortMap.PortCount &&
                   port <= XHCI_MAX_ROOT_PORTS; port++) {
        hc->RetrySweep[port - 1] = XHCI_RETRY_NOT_SAMPLED;
        if (!XhciPortIsManaged(&ext->PortMap, port)) {
            continue;
        }
#if defined(XHCI_FLAVOUR_QEMU)
        if (held == 1) {
            XhciTestSweepBreak(hc);
        }
#endif
        XhciControllerLockAcquire(ext, &lockWord);
        XhciRetryInputsLocked(hc, &in, 0);
        admitted = (XhciTolRetryAdmit(&in, 0) == XHCI_RETRY_ADMIT_OK)
                       ? 1UL
                       : 0UL;
        portsc = 0;
        if (admitted && ext->Retry.LeaveGen == gen) {
            portsc = XhciReadPortsc(ext, port);
#if defined(XHCI_FLAVOUR_QEMU)
            portsc = XhciTestRetryPortsc(hc, port, portsc);
#endif
        }
        hold = XhciTolRetrySweepHold(admitted, gen, ext->Retry.LeaveGen,
                                     portsc);
        XhciControllerLockRelease(ext, lockWord);
        if (hold != XHCI_RETRY_HOLD_READ) {
            discard = 1;
            if (hold == XHCI_RETRY_HOLD_OFF) {
                off = 1;
                offPort = port;
            }
            break;
        }
        hc->RetrySweep[port - 1] = portsc;
        held++;
    }

    if (discard) {
        XhciControllerLockAcquire(ext, &lockWord);
        if (XhciTolRetrySweepMissed(&ext->Retry, off, offPort)) {
            XhciLogNoteLocked(ext, "ctrl.retry.sample.off", offPort);
        }
        XhciControllerLockRelease(ext, lockWord);
        /* Discarded whole: no baseline, episode or observer feed from any
         * port of it, every port's evidence dropped. */
        XhciRetryBreakAll(hc, now);
        return 0;
    }

    /* The location observer's only feeder while the controller is failed
     *: the sampled CCS, an edge where it changed,
     * never CSC. */
    gap = XhciTolRetrySampleGap(hc->RetryHaveLast, hc->RetryLast, now);
    count = hcdRetryManaged(hc);
    episodes = XhciTolRetrySweepEnd(hc->RetryPort, hc->RetrySweep,
                                    hc->RetryManaged, count, 0, gap, now,
                                    XHCI_TOL_STABLE_DISC_TICKS, hc->RetryFeed);
    hcdRetryFeed(hc, count);
    if (episodes != 0) {
        XhciControllerLockAcquire(ext, &lockWord);
        for (port = 1; port <= count; port++) {
            if ((hc->RetryFeed[port - 1] & XHCI_RETRY_FEED_EPISODE) == 0) {
                continue;
            }
            if (ext->Retry.Episodes != 0xFFFFFFFFUL) {
                ext->Retry.Episodes++;
            }
            ext->Retry.LastEpisodePort = port;
            XhciLogNoteLocked(
                ext, "ctrl.retry.port",
                (port << 8) |
                    ((hc->RetryFeed[port - 1] & XHCI_RETRY_FEED_CCS) != 0
                         ? 1UL
                         : 0UL));
        }
        XhciControllerLockRelease(ext, lockWord);
    }
    hc->RetryHaveLast = 1;
    hc->RetryLast = now;
    return (episodes != 0) ? 1UL : 0UL;
}

/* Context: work, start serialized before work begins; no lock held. */
VOID XhciRetryStart(PXHCI_CORE hc, ULONG found, ULONG raw, ULONG scale)
{
    PXHCI_EXTENSION ext;
    ULONG i;

    ext = &hc->Hc;
    XhciTolRetryInit(&ext->Retry, found, raw, scale);
    for (i = 0; i < XHCI_MAX_ROOT_PORTS; i++) {
        XhciTolRetryPortBreak(&hc->RetryPort[i]);
        hc->RetrySweep[i] = XHCI_RETRY_NOT_SAMPLED;
    }
    hc->RetryHaveLast = 0;
    hc->RetryLast = 0;
    hc->RetryBreak = 0;
    /* Bit 31 a number, bit 30 another type, 29:16 the number read
     * (held at 16383), 15:0 the value in effect. */
    XhciLogNote(ext, "ctrl.retry.value",
                (found == XHCI_TOL_RETRY_DWORD ? 0x80000000UL
                 : found == XHCI_TOL_RETRY_OTHER_TYPE ? 0x40000000UL
                                                      : 0UL) |
                    (((raw > 16383UL) ? 16383UL : raw) << 16) |
                    ext->Retry.Value);
}

/* Context: work, serialized controller work sequence, lifecycle exclusion
 * held; no controller lock on entry. Takes short controller-lock holds.
 * Observe after containment, then clean, sweep, due and arm. */
VOID XhciRetryThreadStep(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    PXHCI_TOL_RETRY r;
    XHCI_LOCK_WORD oldIrql;
    ULONG now;
    ULONG terminal;
    ULONG ev;
    ULONG wasBurst;
    ULONG healthy;
    ULONG breakAll;
    ULONG sample;
    ULONG episode;
    ULONG cause;
    ULONG refused;
    ULONG devices;
    ULONG i;
    XHCI_TOL_RETRY_HEALTH health;
    RDCU_RETRY_FACTS facts;

    ext = &hc->Hc;
    r = &ext->Retry;
    if (r->State == XHCI_RETRY_OFF) {
        return;
    }
    now = *(volatile ULONG *)&ext->Tol.Clock;
    XhciControllerLockAcquire(ext, &oldIrql);
    RdcuSvcRetryFacts((RDCU_HOST *)hc->Host, &facts);
    terminal = XhciTolTerminalEx(ext->ControllerFailed, ext->Tol.Unreadable,
                                 ext->Tol.Window.Refused,
                                 ext->RecoveryFailuresConsecutive,
                                 XHCI_RECOVERY_MAX_ATTEMPTS,
                                 (facts.MessageLost != 0) ? 1UL : 0UL);
    wasBurst = r->Burst;
    ev = XhciTolRetryObserve(r, terminal, hc->CommonBufferPinned ? 1UL : 0UL,
                             now, RdcuSvcClockUnits());
    breakAll = hc->RetryBreak;
    hc->RetryBreak = 0;
    if (ev == XHCI_RETRY_EV_LATCHED) {
        breakAll = 1;
        XhciLogNoteLocked(ext, "ctrl.retry.latched",
                          (terminal << 24) | ((r->Level & 0xFFUL) << 16) |
                              (r->LatchWait & 0xFFFFUL));
    } else if (ev == XHCI_RETRY_EV_EXCLUDED) {
        if (wasBurst) {
            XhciLogNoteLocked(ext, "ctrl.retry.burst",
                              (XHCI_RETRY_BURST_EXCLUDED << 16) |
                                  (r->LastBurstAttempts & 0xFFFFUL));
        }
        if (XhciTolRetryNoteOnce(r, XHCI_RETRY_NOTE_EXCLUDED)) {
            XhciLogNoteLocked(ext, "ctrl.retry.excluded", terminal);
        }
    }
    devices = 0;
    for (i = 1; i <= XHCI_MAX_SLOTS && !devices; i++) {
        devices = (hc->SlotDevice[i] != NULL) ? 1UL : 0UL;
    }
    r->ReleaseState = XhciTolRetryReleaseBits(
        hc->SlotsInvalidated ? 1UL : 0UL, hc->SlotsUnproven ? 1UL : 0UL,
        r->ReleaseProved, hc->TerminalReleased ? 1UL : 0UL, devices,
        hc->CommonBufferPinned ? 1UL : 0UL);
    health.Terminal = terminal;
    health.Requested = ext->RecoveryRequested ? 1UL : 0UL;
    health.Initialized = (ext->Flags & XHCI_EXT_FLAG_INITIALIZED) != 0 ? 1UL
                                                                        : 0UL;
    health.ExtSuspended = (ext->Flags & XHCI_EXT_FLAG_SUSPENDED) != 0 ? 1UL
                                                                       : 0UL;
    health.D0 = facts.Powered ? 1UL : 0UL;
    health.SuspendedInD0 = facts.SuspendedWhilePowered ? 1UL : 0UL;
    health.Started = facts.Started ? 1UL : 0UL;
    health.Leave = r->Leave;
    health.ShutLatched = hc->ShutLatched ? 1UL : 0UL;
    health.Pad = 0;
    healthy = XhciTolRetryHealthy(&health);
    if (XhciTolRetryCleanPass(r, healthy, ext->ResetControllerCalls, now)) {
        XhciLogNoteLocked(ext, "ctrl.retry.reset", r->BackoffEnds);
    }
    sample = ((r->State == XHCI_RETRY_LATCHED || r->State == XHCI_RETRY_DUE) &&
              !r->SampleOff)
                 ? 1UL
                 : 0UL;
    XhciControllerLockRelease(ext, oldIrql);

    if (breakAll) {
        XhciRetryBreakAll(hc, now);
    }
    episode = sample ? XhciRetrySweep(hc, now) : 0UL;

    XhciControllerLockAcquire(ext, &oldIrql);
    refused = r->StormRefused;
    cause = XhciTolRetryDueStep(r, episode, now, RdcuSvcClockUnits());
    if (r->StormRefused != refused &&
        XhciTolRetryNoteOnce(r, XHCI_RETRY_NOTE_STORM)) {
        XhciLogNoteLocked(ext, "ctrl.retry.storm", r->LastEpisodePort);
    }
    /* Armed at once; a commit the next pass refuses re-arms here, quietly
     * and without a wake, until it commits or the state moves. */
    (VOID)XhciTolRetryArm(r);
    XhciControllerLockRelease(ext, oldIrql);
    if (cause != XHCI_RETRY_CAUSE_NONE) {
        RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
    }
}

/* Context: work, lifecycle exclusion and controller lock continuously held
 * by recovery. No wait or acquisition. Admission, read, revalidation and
 * latch writes belong to this one hold; returns the read in usbsts. */
ULONG XhciRetryCommitLocked(PXHCI_CORE hc, PULONG usbsts)
{
    PXHCI_EXTENSION ext;
    PXHCI_TOL_RETRY r;
    XHCI_TOL_RETRY_IN in;
    XHCI_TOL_RETRY_LATCH latch;
    ULONG status;
    ULONG reval;
    ULONG outcome;
    ULONG now;

    ext = &hc->Hc;
    r = &ext->Retry;
    if (!r->Armed) {
        return 0;
    }
#if defined(XHCI_FLAVOUR_QEMU)
    if (XhciTestRetryHeld(hc)) {
        return 0;
    }
#endif
    now = *(volatile ULONG *)&ext->Tol.Clock;
    XhciRetryInputsLocked(hc, &in, 1);
    if (!XhciTolRetryCommitAdmit(r, XhciTolRetryAdmit(&in, 0))) {
        return 0;
    }
    status = XhciReadOp(ext, XHCI_OP_USBSTS);
#if defined(XHCI_FLAVOUR_QEMU)
    status = XhciTestRetryOnes(hc, status);
#endif
    /* Never an override of the guard; the
     * lifetime's decode restored only when seven reads equal it. No
     * capability read behind a USBSTS of all ones. */
    reval = (status == 0xFFFFFFFFUL) ? XHCI_RETRY_REVAL_NOT_NEEDED
                                     : hcdRetryRevalLocked(ext);
    latch.Failures = ext->RecoveryFailuresConsecutive;
    latch.TerminalReleased = hc->TerminalReleased;
    latch.Requested = ext->RecoveryRequested;
    latch.GuardSet = (ext->HcInfoStatus != XHCI_HC_OK) ? 1UL : 0UL;
    outcome = XhciTolRetryCommitFinish(r, &ext->Tol.Window, &latch, status,
                                       reval, now, RdcuSvcClockUnits());
    if (outcome == XHCI_RETRY_COMMIT_SKIP_ONES) {
        XhciLogNoteLocked(ext, "ctrl.retry.skip", XHCI_RETRY_SKIP_ONES);
        return 0;
    }
    if (outcome != XHCI_RETRY_COMMIT_DONE) {
        XhciLogNoteLocked(ext, "ctrl.retry.skip", XHCI_RETRY_SKIP_LAYOUT);
        return 0;
    }
    if (!latch.GuardSet) {
        ext->HcInfoStatus = XHCI_HC_OK;
    }
    ext->RecoveryFailuresConsecutive = latch.Failures;
    hc->TerminalReleased = latch.TerminalReleased;
    ext->RecoveryRequested = latch.Requested;
    XhciLogNoteLocked(ext, "ctrl.retry",
                      (r->Tries << 16) | hcdRetrySeconds(r->LastWait));
    XhciLogNoteLocked(ext, "ctrl.retry.why", r->LastCause);
    *usbsts = status;
    return 1;
}

/* Context: work, lifecycle exclusion and controller lock held; no wait
 * or acquisition. Finish burst accounting before device presentation. */
VOID XhciRetryRecoverEndLocked(PXHCI_CORE hc, ULONG recovered,
                              ULONG latched)
{
    PXHCI_EXTENSION ext;
    PXHCI_TOL_RETRY r;
    ULONG phase;
    ULONG advance;

    ext = &hc->Hc;
    r = &ext->Retry;
    if (!r->Burst) {
        return;
    }
    if (recovered) {
        XhciTolRetryBurstEnd(r, XHCI_RETRY_BURST_RECOVERED);
        XhciLogNoteLocked(ext, "ctrl.retry.burst",
                          (XHCI_RETRY_BURST_RECOVERED << 16) |
                              (r->LastBurstAttempts & 0xFFFFUL));
        phase = XhciTolRetryResumeEnd(hc->ResumePhase, r->ResumeFailed, 1,
                                      &advance);
        if (advance) {
            hc->ResumePhase = phase;
            hc->MarkGen++;
            r->ResumeFailed = 0;
        }
    } else if (latched) {
        XhciTolRetryBurstEnd(r, XHCI_RETRY_BURST_LATCHED);
        XhciLogNoteLocked(ext, "ctrl.retry.burst",
                          (XHCI_RETRY_BURST_LATCHED << 16) |
                              (r->LastBurstAttempts & 0xFFFFUL));
    }
}

/* Context: work, serialized resume with lifecycle exclusion then controller
 * lock held; no wait or acquisition. Save only the note's admitted terminal
 * across the host's unlocked re-arm; Commit does not admit again. */
ULONG XhciRetryResumeAdmitLocked(PXHCI_CORE hc)
{
    XHCI_TOL_RETRY_IN in;
    RDCU_RETRY_FACTS facts;

    XhciRetryInputsLocked(hc, &in, 1);
    RdcuSvcRetryFacts((RDCU_HOST *)hc->Host, &facts);
    if (XhciTolRetryAdmit(&in, 1) != XHCI_RETRY_ADMIT_OK ||
        facts.MessageQueryReleased || facts.MessageRemoval) {
        return 0;
    }
    hc->RetryResumeTerminal = in.Terminal;
    return 1;
}

/* Context: work, same serialized resume as Admit; lifecycle exclusion then
 * controller lock held, host re-arm succeeded; no wait or acquisition. */
VOID XhciRetryResumeCommitLocked(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    PXHCI_TOL_RETRY r;

    ext = &hc->Hc;
    r = &ext->Retry;
    ext->Flags &= ~XHCI_EXT_FLAG_SUSPENDED;
    ext->SavedStateValid = 0;
    hc->ResumeInvalidating = 0;
    hc->ResumeSlotsInvalidated = 0;
    hc->ResumeKeepReady = 0;
    hc->ResumeKeepPending = 0;
    hc->ResumePhase = XHCI_RETRY_RESUME_FAILED;
    hc->MarkGen++;
    r->ResumeFailed = 1;
    XhciTolRetryCleanBreak(r);
    hc->RetryBreak = 1;
    XhciLogNoteLocked(ext, "ctrl.retry.resume", hc->RetryResumeTerminal);
}

/* Context: work or deferred, controller lock held; no wait or acquisition. */
ULONG XhciRetryStatusLocked(PXHCI_CORE hc, PULONG value, PULONG tries,
                           PULONG nextS)
{
    ULONG never;

    XhciTolRetryStatusWords(&hc->Hc.Retry, hc->Hc.Tol.Clock, RdcuSvcClockUnits(),
                            value, tries, nextS, &never);
    return never;
}
