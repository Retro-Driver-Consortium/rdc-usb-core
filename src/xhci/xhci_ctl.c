/*
 * xhci_ctl.c - the xHCI core's start, recovery, containment and stop
 * (record 0039, record 0034's step 6), as the core's: written new,
 * from the bus driver's hcd_ctl.c (hcdPoll, hcdRecover and its
 * continuations, hcdTerminalRelease, hcdContain and its proof, the
 * backstop and the failed resume's answer), their rules, orders and
 * bounds kept. What changes, as record 0039 states it: none of
 * the bodies takes the host's power gate, which the host holds across the
 * whole pre-pass (question 140); the recovery runs in work context with
 * its stall-only mark and no raise (question 141), and so does the health
 * poll (question 240); the backstop asks its deferred run through
 * RdcuSvcKick.
 *
 * The calls still made to the host go through the interim seam
 * (xhci_ctl.h), each with what removes it, as record 0039 lists them.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "xhci_ctl.h"
#include "xhci_suspctl.h"
#include "xhci_hw.h"
#include "xhci_dbg.h"
#include "hcd_svc.h"
#include "xhci_reset.h"
#include "xhci_retryctl.h"
#include "xhci_retryburst.h"
#include "xhci_quirkctl.h"
#include "xhci_xferio.h"
#include "xhci_staging.h"
#include "xhci_ctltimers.h"
#include "xhci_poll.h"
#include "xhci_poller.h"
#include "xhci_enumctl.h"
#include "xhci_msg4ctl.h"

#define xhciCtlHost(hc) ((struct _HCD_CONTROLLER *)(hc)->Host)

/* The recovery's continuations: the same recovery run again at most this
 * many times, the window charged once. */
#define XHCI_CTL_RECOVER_CONTINUES 3UL

/* ---- Small reads -------------------------------------------------------- */

/* The tolerance clock now, in ticks: the core's count (record 0034, step
 * 3), written only by its callback; one aligned read. Context: any. */
static ULONG xhciCtlTolNow(PXHCI_CORE hc)
{
    return *(volatile ULONG *)&hc->Hc.Tol.Clock;
}

/*
 * The all-ones containment's admission: tolerance on, not yet contained,
 * a started controller, not suspended, with the host's words saying it is
 * powered and present. HcInfoStatus is not asked: a recovery whose
 * reinitialization met the dead window set it bad at its top and never
 * got as far as decoding again, but the layout the start validated is
 * still in HcInfo, and STARTED says the start validated one; asking it
 * would let a recovery shut the containment out for the rest of the
 * lifetime. Context: any; the controller lock held.
 */
static ULONG xhciCtlContainAdmitted(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;

    ext = &hc->Hc;
    return (ext->Tol.Stats.Tolerance && !ext->Tol.Unreadable &&
            (ext->Flags & XHCI_EXT_FLAG_STARTED) != 0 &&
            (ext->Flags & XHCI_EXT_FLAG_SUSPENDED) == 0 &&
            HcdCtlPowered(xhciCtlHost(hc)) &&
            HcdCtlPresent(xhciCtlHost(hc)))
               ? 1UL
               : 0UL;
}

/* At the latch - the window refusing a fourth, or the failures in a row
 * spent - the record of the request the last recovery began from is
 * named and noted. Recording only. Context: any; the controller lock
 * held. */
static VOID xhciCtlLatchCauseLocked(PXHCI_EXTENSION ext)
{
    XHCI_RESET_REC rec;

    if (XhciTolWhyLatch(&ext->Why, &rec)) {
        XhciLogNoteLocked(ext, "ctrl.latched.cause", XhciTolWhyNote(&rec));
    }
}

/* ---- The recovery's continuations --------------------------------------- */

/*
 * Put back the Bus Master Enable this driver cleared (a containment's or an
 * unproven invalidation's proof, BusMasterCleared), and read it back set.
 * The recovery's own step for it refuses under its stall-only mark; this
 * is the same write outside the mark, made only on a controller that
 * sequence has just halted and reset and not yet run. Context: work.
 */
static ULONG xhciCtlRestoreBusMaster(PXHCI_EXTENSION ext)
{
    USHORT command;

    command = 0;
    if (XhciReadPciConfig(ext, XHCI_PCI_COMMAND, &command, sizeof(USHORT)) !=
            MP_STATUS_SUCCESS ||
        command == 0xFFFFU) {
        return 0;
    }
    if ((command & XHCI_PCI_COMMAND_BME) == 0) {
        command = (USHORT)(command | XHCI_PCI_COMMAND_BME);
        if (XhciWritePciConfig(ext, XHCI_PCI_COMMAND, &command,
                               sizeof(USHORT)) != MP_STATUS_SUCCESS) {
            return 0;
        }
        command = 0;
        if (XhciReadPciConfig(ext, XHCI_PCI_COMMAND, &command,
                              sizeof(USHORT)) != MP_STATUS_SUCCESS ||
            command == 0xFFFFU || (command & XHCI_PCI_COMMAND_BME) == 0) {
            return 0;
        }
    }
    ext->BusMasterCleared = 0;
    return 1;
}

/* The reads and the sleep the reset settle is given. */
static VOID xhciCtlSettleRead(PVOID context, PULONG usbcmd, PULONG usbsts)
{
    PXHCI_EXTENSION ext;

    ext = (PXHCI_EXTENSION)context;
    *usbcmd = XhciReadOp(ext, XHCI_OP_USBCMD);
    *usbsts = XhciReadOp(ext, XHCI_OP_USBSTS);
#if defined(XHCI_FLAVOUR_QEMU)
    *usbcmd = XhciTestResetAnswer(ext, XHCI_OP_USBCMD, *usbcmd);
    *usbsts = XhciTestResetAnswer(ext, XHCI_OP_USBSTS, *usbsts);
#endif
}

static VOID xhciCtlSettleSleep(PVOID context, ULONG ms)
{
    HcdSvcWaitMs((PXHCI_EXTENSION)context, ms);
}

/*
 * A reset the recovery left running (XHCI_RECOVER_RESET_BUSY), waited for
 * here with sleeps for the start's own bound instead of the 10 ms stall
 * the recovery's mark allows. Returns 1 when HCRST and CNR both read 0;
 * with a reset this driver wrote still owed, that reset is then proven
 * (RecoverResetProven) for the recovery's next call, which adopts it
 * rather than writing another. 0 when it ran out, or a read was all ones.
 * Context: work.
 */
static ULONG xhciCtlRecoverSettle(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    XHCI_TOL_RESET_IO io;
    ULONG waited;
    ULONG usbcmd;
    ULONG usbsts;
    ULONG r;

    ext = &hc->Hc;
    io.Read = xhciCtlSettleRead;
    io.Sleep = xhciCtlSettleSleep;
    io.Context = ext;
    r = XhciTolResetSettle(&io, XHCI_TOL_RESET_SETTLE_MS,
                           XHCI_TOL_RESET_STEP_MS, &waited, &usbcmd, &usbsts);
    ext->Tol.Stats.ResetSettles++;
    if (waited > ext->Tol.Stats.ResetSettleMsMax) {
        ext->Tol.Stats.ResetSettleMsMax = waited;
    }
    if (r != XHCI_TOL_SETTLE_DONE) {
        ext->Tol.Stats.ResetUnsettled++;
        XhciLogNote(ext, "ctrl.recover.unsettled", usbcmd);
        ext->InitStatus = usbsts;
        return 0;
    }
    XhciLogNote(ext, "ctrl.recover.settled", waited);
    if (ext->RecoverResetOwed) {
        ext->RecoverResetProven = 1;
    }
    return 1;
}

/* ---- The recovery ------------------------------------------------------- */

/*
 * The in-place recovery (record 0039, section 4), hcdRecover's body with
 * no gate of its own: the host holds its power gate across the pre-pass,
 * which excludes every suspend and resume for the whole recovery.
 *
 * Under the controller lock, the try's commit and the admission (requested
 * and failed, readable, not refused, not suspended, the host powered, mode
 * 4 not barred, attempts left, no leave), the all-ones deferral, the
 * pacing, the window; then the poller revoked and its owed retirement
 * contained; XhciRecoverController in work context with its own stall-only
 * mark (InitBelowPassive) and no raise (question 141); up to three
 * continuations, a reset settled with sleeps and Bus Master Enable put
 * back before the rerun; the charge, the latch, and the poller granted
 * again on a recovery that ended well. Context: work; no lock held; the
 * host's power gate held.
 */
static VOID xhciCtlRecover(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    XHCI_LOCK_WORD oldIrql;
    ULONG go;
    ULONG ok;
    ULONG admitted;
    ULONG allOnes;
    ULONG k;
    ULONG barred;
    ULONG tried;
    ULONG triedUsbsts;
    ULONG latched;
    ULONG injRefused;

    ext = &hc->Hc;
    go = 0;
    ok = XHCI_RECOVER_REFUSED;
    triedUsbsts = 0;
    latched = 0;
    injRefused = 0;

    XhciControllerLockAcquire(ext, &oldIrql);
    /* An armed try is committed in this hold, so a leave published under
     * this lock either precedes it and refuses it, or finds the recovery
     * already running. */
    tried = XhciRetryCommitLocked(hc, &triedUsbsts);
    if (ext->RecoveryRequested && ext->ControllerFailed &&
        !ext->Tol.Unreadable && ext->Tol.Window.Refused == 0 &&
        (ext->Flags & XHCI_EXT_FLAG_SUSPENDED) == 0 &&
        HcdCtlPowered(xhciCtlHost(hc)) &&
        !HcdCtlMsg4Barred(xhciCtlHost(hc)) &&
        ext->RecoveryFailuresConsecutive < XHCI_RECOVERY_MAX_ATTEMPTS &&
        !HcdRetryDefersLocked(ext)) {
        go = 1;
        /* A request raised on a window that stopped decoding is left
         * owed, uncharged, while all-ones stands and the containment would
         * be admitted (XhciTolRecoverDefer). A try's commit read
         * USBSTS in this hold already; that read is taken. */
        admitted = xhciCtlContainAdmitted(hc);
        allOnes = 0;
        if (admitted) {
            if (tried) {
                allOnes = (triedUsbsts == 0xFFFFFFFFUL) ? 1UL : 0UL;
            } else {
                allOnes = (XhciReadOp(ext, XHCI_OP_USBSTS) == 0xFFFFFFFFUL)
                              ? 1UL
                              : 0UL;
            }
        }
        if (XhciTolRecoverDefer(ext->Tol.Stats.Tolerance, admitted,
                                allOnes)) {
            go = 0;
        }
        /* After a failed attempt, the next waits its gap; the request
         * stays owed and the work entry's next pass brings it back. */
        if (go && !XhciTolRecoverPaced(ext->RecoveryFailuresConsecutive,
                                       ext->RecoveryFailTick,
                                       xhciCtlTolNow(hc))) {
            go = 0;
            ext->Tol.Stats.RecoverPaced++;
        }
    }
    if (go) {
        ext->RecoveryRequested = 0;
        /* Selective suspend's epoch: the next powered pass settles a Dx
         * pended before it. */
        XhciSuspControllerDownLocked(hc);
        /* The recovery window, charged as a recovery begins, retries
         * included: a fourth inside ten minutes is not begun, and the
         * request is dropped; Window.Refused, cleared only by a start, is
         * the latch. */
        if (!XhciTolWindowAdmit(&ext->Tol.Window, ext->Tol.Stats.Tolerance,
                                xhciCtlTolNow(hc))) {
            go = 0;
            ext->Tol.Stats.WindowRefused++;
            XhciLogNoteLocked(ext, "ctrl.window.refused",
                              ext->Tol.Window.Refused);
            xhciCtlLatchCauseLocked(ext);
            XhciRetryRecoverEndLocked(hc, 0, 1);
        } else if (!tried) {
            /* A burst's re-requested attempt is counted in it. */
            HcdRetryAttemptLocked(ext);
        }
    }
    XhciControllerLockRelease(ext, oldIrql);
    if (!go) {
        return;
    }

    /* The poller's service revoked, then a moved line's owed retirement
     * contained, before the recovery resets. */
    HcdPollRevoke(hc);
    (VOID)HcdPollContain(hc);
    hc->TolStartGen++;
    /* Mode 4's watchdog starts again with the generation. */
    if (HcdMsg4Live(xhciCtlHost(hc))) {
        HcdMsg4JudgeRestart(hc);
    }
#if defined(XHCI_FLAVOUR_QEMU)
    /* Faults 34 and 30: this attempt's capability decode answered all
     * ones; or the attempt refused before it touches the controller,
     * charged as a refusal is. */
    XhciTestDecodeOnes(hc,
                        XhciTestRecoverEarlyTake(hc));
    if (XhciTestRetryFailNow(hc)) {
        XhciRecoverCharge(ext, XHCI_INIT_STEP_NONE, 0);
        XhciLogNote(ext, "qemu.inj.retry.fail",
                    ext->RecoveryFailuresConsecutive);
        ok = XHCI_RECOVER_REFUSED;
        injRefused = 1;
    }
#endif
    if (!injRefused) {
        ok = XhciRecoverController(ext);
    }
#if defined(XHCI_FLAVOUR_QEMU)
    XhciTestDecodeOnes(hc, 0);
#endif
    /*
     * The continuations, each the same recovery run once more, so the
     * window is not charged again. A reset still running is waited out
     * first. A sequence refused at the Bus Master Enable restore had halted
     * and reset the controller and stopped short of Run/Stop only because
     * its mark keeps configuration space out; so has one whose reset just
     * settled, so the bit is put back here before the rerun, whichever of
     * the two stopped it.
     */
    for (k = 0; k < XHCI_CTL_RECOVER_CONTINUES &&
                (ok == XHCI_RECOVER_RESET_BUSY ||
                 ok == XHCI_RECOVER_BME_RESTORE);
         k++) {
        if (ok == XHCI_RECOVER_RESET_BUSY && !xhciCtlRecoverSettle(hc)) {
            break;
        }
        /* Mode 4's bar or its lost message, latched during the settle by
         * the routine's brake, is terminal, and a rerun would clear the
         * latch it holds. */
        XhciControllerLockAcquire(ext, &oldIrql);
        barred = HcdCtlMsg4Barred(xhciCtlHost(hc));
        XhciControllerLockRelease(ext, oldIrql);
        if (barred) {
            XhciLogNote(ext, "ctrl.recover.msg4", 1);
            break;
        }
        if (ext->BusMasterCleared) {
            if (!xhciCtlRestoreBusMaster(ext)) {
                /* The restore refused: no rerun can pass the step. */
                ok = XHCI_RECOVER_BME_RESTORE;
                ext->InitStatus = 0;
                break;
            }
            XhciLogNote(ext, "ctrl.recover.bme.restored", 1);
        }
        hc->TolStartGen++;
        ext->Tol.Stats.RecoverReruns++;
        ok = XhciRecoverController(ext);
    }
    /* Mode 4's loss is terminal: latched while a call ran, the success
     * that call reported clears nothing - the latch is set again under the
     * lock, uncharged, and no service is granted. */
    if (ok == XHCI_RECOVER_RECOVERED) {
        XhciControllerLockAcquire(ext, &oldIrql);
        if (HcdCtlMsg4Lost(xhciCtlHost(hc))) {
            if ((ext->Flags & XHCI_EXT_FLAG_INITIALIZED) != 0) {
                XhciMaskInterrupts(ext);
            }
            ext->ControllerFailed = 1;
            ok = XHCI_RECOVER_REFUSED;
        }
        XhciControllerLockRelease(ext, oldIrql);
        if (ok != XHCI_RECOVER_RECOVERED) {
            XhciLogNote(ext, "ctrl.recover.msg4", 2);
        }
    }
    /* A proof is for the one call it was set for. */
    ext->RecoverResetProven = 0;
    if (ok == XHCI_RECOVER_RESET_BUSY || ok == XHCI_RECOVER_BME_RESTORE) {
        /* Not finished: charged once, as a refusal is. */
        XhciRecoverCharge(ext,
                          ok == XHCI_RECOVER_RESET_BUSY
                              ? XHCI_INIT_STEP_RESET
                              : XHCI_INIT_STEP_BUS_MASTER_RESTORE,
                          ext->InitStatus);
        ok = XHCI_RECOVER_REFUSED;
    }
    /* The poller's service back on the final successful pass; before it,
     * the ASMedia write the reset's mark kept out. */
    if (ok == XHCI_RECOVER_RECOVERED) {
        HcdQuirkAsmFlow(hc);
        HcdPollGrant(hc);
        /* A burst's success ends it, and a latched resume's FAILED phase,
         * before this pass's re-enumeration presents a device. */
        XhciControllerLockAcquire(ext, &oldIrql);
        XhciRetryRecoverEndLocked(hc, 1, 0);
        XhciControllerLockRelease(ext, oldIrql);
    } else {
        ext->RecoveryFailTick = xhciCtlTolNow(hc);
    }

    if (ok != XHCI_RECOVER_RECOVERED) {
        XhciControllerLockAcquire(ext, &oldIrql);
        if (ext->RecoveryFailuresConsecutive < XHCI_RECOVERY_MAX_ATTEMPTS) {
            ext->RecoveryRequested = 1;
        } else {
            xhciCtlLatchCauseLocked(ext);
            /* A burst's run spent, latched again. */
            XhciRetryRecoverEndLocked(hc, 0, 1);
            latched = 1;
        }
        XhciControllerLockRelease(ext, oldIrql);
    }
#if defined(XHCI_FLAVOUR_QEMU)
    if (latched) {
        XhciTestRetryRunEnd(hc);
    }
#else
    UNREFERENCED_PARAMETER(latched);
#endif
}

/* ---- The terminal release ----------------------------------------------- */

/*
 * A terminal no recovery acts on - the window refused one, or the run of
 * failures is spent - leaves the controller latched failed with the
 * transfers it was given still on its rings, and only a recovery's own
 * invalidation ever completed them. So the pre-pass raises that
 * invalidation itself, once per lifetime, with the halt read for its
 * proof; the host's enumeration then drains as after a recovery: with the
 * halt proven every device is dropped and its transfers completed;
 * without it the invalidation's drain takes the containment's proof first
 * and, failing it, keeps (record 0039, section 4). Admitted on a started,
 * powered controller. Context: work; no lock held; the host's power gate
 * held.
 */
static VOID xhciCtlTerminalRelease(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    XHCI_LOCK_WORD oldIrql;
    ULONG terminal;
    ULONG devices;
    ULONG usbsts;
    ULONG i;

    ext = &hc->Hc;
    XhciControllerLockAcquire(ext, &oldIrql);
    if ((ext->Flags & XHCI_EXT_FLAG_STARTED) != 0 &&
        HcdCtlPowered(xhciCtlHost(hc))) {
        terminal = XhciTolTerminalEx(ext->ControllerFailed, ext->Tol.Unreadable,
                                     ext->Tol.Window.Refused,
                                     ext->RecoveryFailuresConsecutive,
                                     XHCI_RECOVERY_MAX_ATTEMPTS,
                                     HcdCtlMsg4Lost(xhciCtlHost(hc)));
        /* Every record with a slot is in the table, written under this
         * lock. */
        devices = 0;
        for (i = 1; i <= XHCI_MAX_SLOTS && !devices; i++) {
            devices = (hc->SlotDevice[i] != NULL) ? 1UL : 0UL;
        }
        if (XhciTolTerminalRelease(terminal, hc->SlotsInvalidated,
                                   hc->TerminalReleased, devices)) {
            hc->TerminalReleased = 1;
            /* The slots stay enabled without a Disable Slot, their buffers
             * about to be given back: no saved image may be restored over
             * them, and no new one is taken while failed. */
            ext->SavedStateValid = 0;
            usbsts = XhciReadOp(ext, XHCI_OP_USBSTS);
            XhciLogNoteLocked(ext, "ctrl.terminal.release", usbsts);
            XhciSlotInvalidateAll(ext, XhciTolHaltProven(usbsts));
        }
    }
    XhciControllerLockRelease(ext, oldIrql);
}

/* ---- The containment and its proof ------------------------------------- */

/*
 * The proof that a contained controller masters nothing (record
 * 0039, question 143): configuration space answers, and Bus Master Enable
 * reads back clear - cleared here when it was set. Stricter than the
 * quiesce's own fallback, which takes a Command register of all ones as a
 * device off the bus: here that is a function that does not answer, and
 * no proof. A clear this driver made is recorded, so a later start or a
 * recovery's continuation puts the bit back. Context: work.
 */
static ULONG xhciCtlProveBme(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    USHORT command;

    ext = &hc->Hc;
    command = 0;
    if (XhciReadPciConfig(ext, XHCI_PCI_COMMAND, &command, sizeof(USHORT)) !=
            MP_STATUS_SUCCESS ||
        command == 0xFFFFU) {
        return 0;
    }
    if ((command & XHCI_PCI_COMMAND_BME) != 0) {
        command = (USHORT)(command & ~XHCI_PCI_COMMAND_BME);
        if (XhciWritePciConfig(ext, XHCI_PCI_COMMAND, &command,
                               sizeof(USHORT)) != MP_STATUS_SUCCESS) {
            return 0;
        }
        ext->BusMasterCleared = 1;
        command = 0;
        if (XhciReadPciConfig(ext, XHCI_PCI_COMMAND, &command,
                              sizeof(USHORT)) != MP_STATUS_SUCCESS ||
            command == 0xFFFFU) {
            return 0;
        }
    }
#if defined(XHCI_FLAVOUR_QEMU)
    /* The test build's all-ones without the proof: the read-back answers
     * set. */
    command = XhciTestPciCommand(hc, command);
#endif
    return (command & XHCI_PCI_COMMAND_BME) == 0 ? 1UL : 0UL;
}

ULONG XhciCtlProof(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    ULONG bme;
    ULONG asked;
    ULONG isolated;
    ULONG proof;

    ext = &hc->Hc;
    bme = xhciCtlProveBme(hc);
    asked = 0;
    isolated = 0;
    if (!bme) {
        /* Where Bus Master Enable gives no proof, the statement that the
         * USB4 tunnel this controller started behind has its path read
         * back closed, the host's to ask. */
        isolated = HcdCtlIsoProof(xhciCtlHost(hc), &asked);
    }
    proof = XhciTolProof(bme, asked, isolated);
    /* The proof's verdict, success included. */
    XhciLogNote(ext, "dma.proof", proof);
    if (asked) {
        XhciLogNote(ext, "tol.proof.tunnel", isolated);
    }
    return proof;
}

/*
 * The all-ones containment (record 0039): a step of its
 * own after the recovery, admitted only on a started, powered and present
 * controller, outside a power transition (the host's gate), and with
 * tolerance on. It reads USBSTS itself. XhciTolDeadStep stamps the first
 * all-ones read with the start generation and clears the stamp on a good
 * read, a refused admission, or a new generation. Once all-ones has stood
 * on every admitted pass for the containment interval, in order:
 *
 *   1 the controller latched failed and Unreadable, under the controller
 *     lock: the drain, commands, enumeration and the health poll stop, the
 *     recovery never acts on it, and every submission path holds a new
 *     request instead of refusing it. Nothing already submitted is
 *     completed;
 *   2 the proof (XhciCtlProof);
 *   3 with it, every device drained and dropped; without it, the
 *     retention first (HcdSvcDmaNotStopped: the pin, staging's admission
 *     closed, the host told), then every device drained, which on the
 *     kept memory holds every transfer on client pages (XhciCtlHoldLocked,
 *     from the drain), each told by the next deferred run.
 *
 * Once per lifetime: Unreadable refuses the admission until a start clears
 * it. Context: work; no lock held; the host's power gate held.
 */
static VOID xhciCtlContain(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    XHCI_LOCK_WORD oldIrql;
    ULONG admitted;
    ULONG allOnes;
    ULONG usbsts;
    ULONG armed;
    ULONG contain;
    ULONG proof;

    ext = &hc->Hc;
    allOnes = 0;
    XhciControllerLockAcquire(ext, &oldIrql);
    admitted = xhciCtlContainAdmitted(hc);
    if (admitted) {
        usbsts = XhciReadOp(ext, XHCI_OP_USBSTS);
#if defined(XHCI_FLAVOUR_QEMU)
        usbsts = XhciTestUsbsts(hc, usbsts);
#endif
        allOnes = (usbsts == 0xFFFFFFFFUL) ? 1UL : 0UL;
    }
    armed = (ext->Tol.Dead.Armed && ext->Tol.Dead.StartGen == hc->TolStartGen)
                ? 1UL
                : 0UL;
    contain = XhciTolDeadStep(&ext->Tol.Dead, ext->Tol.Stats.Tolerance,
                              admitted, allOnes, hc->TolStartGen,
                              xhciCtlTolNow(hc));
    if (!armed && ext->Tol.Dead.Armed) {
        ext->Tol.Stats.DeadEpisodes++;
        XhciLogNoteLocked(ext, "tol.dead.stamp", ext->Tol.Dead.Stamp);
    }
    if (contain) {
        /* Step 1. The reason is Unreadable itself: no recovery request is
         * raised, and one raised elsewhere is never acted on. The enables
         * are masked as any failure masks them. */
        if (!ext->ControllerFailed &&
            (ext->Flags & XHCI_EXT_FLAG_INITIALIZED) != 0) {
            XhciMaskInterrupts(ext);
        }
        ext->ControllerFailed = 1;
        ext->Tol.Unreadable = XHCI_TOL_CONTAINED_UNREADABLE;
        XhciLogNoteLocked(ext, "ctrl.failed.unreadable", xhciCtlTolNow(hc));
    }
    XhciControllerLockRelease(ext, oldIrql);
    if (!contain) {
        return;
    }

    proof = XhciCtlProof(hc);
    if (proof == XHCI_TOL_PROOF_NONE) {
        /* The retention before any hold that follows it (record 0039,
         * section 5). */
        HcdSvcDmaNotStopped(ext);
    }
    HcdEnumContain(hc, proof != XHCI_TOL_PROOF_NONE ? 1UL : 0UL);
    XhciControllerLockAcquire(ext, &oldIrql);
    ext->Tol.Stats.Contained =
        proof == XHCI_TOL_PROOF_TUNNEL ? XHCI_TOL_CONTAIN_TUNNEL
        : proof != XHCI_TOL_PROOF_NONE ? XHCI_TOL_CONTAIN_RELEASED
                                       : XHCI_TOL_CONTAIN_PINNED;
    XhciLogNoteLocked(ext, "tol.contained", ext->Tol.Stats.Contained);
    XhciControllerLockRelease(ext, oldIrql);
}

/* ---- The pre-pass ------------------------------------------------------- */

/* Context: work; controller lock released on entry. */
VOID XhciCtlPrePass(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;

    ext = &hc->Hc;
    if ((ext->Flags & XHCI_EXT_FLAG_STARTED) != 0) {
        ext->CheckCallbacks++;
        /* In work context with no raise (question 240): the poll takes the
         * controller lock for every read and write it makes, which is what
         * serialized it against the drain and the stop. */
        if (XhciControllerHealthPoll(ext)) {
            XhciRequestControllerResetWhy(ext, XHCI_WHY_HEALTH, 0, 0);
        }
    }
    XhciCountersPoll(hc);
    /* Outside the STARTED test: a failed resume is a recovery request on a
     * controller whose flags no longer say it runs. Mode 4's lost
     * connection's thread half first, before the terminal release it
     * leads to. */
    HcdMsg4LostThread(xhciCtlHost(hc));
    HcdMsg4Look(xhciCtlHost(hc));
    xhciCtlRecover(hc);
    xhciCtlTerminalRelease(hc);
    /* A moved line's containment, and a peek under a poll delivery. */
    HcdPollThreadPass(hc);
    xhciCtlContain(hc);
    /* After the containment, so a containment decided in this pass is
     * seen; it arms a try, which the next pass's recovery commits. */
    XhciRetryThreadStep(hc);
}

/* ---- The backstop -------------------------------------------------------- */

/*
 * The lost-interrupt backstop, admitted by the drain's admission.
 * Under the controller lock it peeks at the event TRB at the software
 * dequeue; an event pending at the same index, cycle, drain pass and start
 * generation for the backstop interval was written and never drained, and
 * a deferred run is asked (RdcuSvcKick; on the bus driver its ISR's DPC
 * through the ISR's own admission). It writes no register. A refused
 * admission drops the observation, so timing starts afresh. No power
 * gate: the deferred run admits itself under the controller lock as an
 * interrupt's does at any point of a transition. The tolerance clock's
 * callback runs it before it re-arms, so the stop's shut of the clock
 * waits for this too.
 */
VOID XhciCtlBackstopTick(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    XHCI_LOCK_WORD oldIrql;
    ULONG admitted;
    ULONG pending;
    ULONG queue;
    ULONG watched;
    ULONG judgeGen;
    ULONG lost;

    ext = &hc->Hc;
    judgeGen = 0;
    if (hc->CtlClosed) {
        return;
    }
#if defined(XHCI_FLAVOUR_QEMU)
    /* The start hold keeps the start's No Op undrained. */
    if (XhciTestStartHeld(hc)) {
        return;
    }
#endif
    lost = 0;
    XhciControllerLockAcquire(ext, &oldIrql);
    admitted = HcdCtlDrainAdmitted(xhciCtlHost(hc));
    pending = admitted ? XhciEventRingPending(&ext->EventRing) : 0UL;
    /* Under a connected mode 4 the backstop is the watchdog's detector
     * whatever the tolerance setting says. */
    watched = HcdMsg4WatchedLocked(xhciCtlHost(hc));
    if (watched) {
        HcdMsg4TickLocked(hc, &lost);
        judgeGen = hc->Msg4JudgeGen;
    }
    queue = XhciTolBackstop(&ext->Tol.Obs,
                            (ext->Tol.Stats.Tolerance ||
                             HcdMsg4ServedLocked(xhciCtlHost(hc)))
                                ? 1UL
                                : 0UL,
                            pending, ext->EventRing.Dequeue,
                            ext->EventRing.Ccs, ext->DpcCount,
                            hc->TolStartGen, xhciCtlTolNow(hc));
    XhciControllerLockRelease(ext, oldIrql);
    if (lost) {
        HcdCtlMsg4LostStranded(xhciCtlHost(hc));
        return;
    }
    if (!queue) {
        return;
    }
    RdcuSvcKick((RDCU_HOST *)hc->Host);
    XhciControllerLockAcquire(ext, &oldIrql);
    ext->Tol.Stats.BackstopDrains++;
    /* Charged only to the lifetime that was watched when the event was
     * seen: not across a release, a reconnect or a reset of the judge
     * that came while the lock was dropped. */
    if (watched && HcdMsg4WatchedLocked(xhciCtlHost(hc)) &&
        hc->Msg4JudgeGen == judgeGen) {
        HcdMsg4StrandedLocked(hc, &lost);
    }
    XhciControllerLockRelease(ext, oldIrql);
    if (lost) {
        HcdCtlMsg4LostStranded(xhciCtlHost(hc));
    }
}

/* ---- A failed resume ---------------------------------------------------- */

VOID XhciCtlResumeFailed(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    XHCI_LOCK_WORD oldIrql;

    ext = &hc->Hc;
    XhciControllerLockAcquire(ext, &oldIrql);
    /* Recorded as a request with its reason. */
    HcdSvcRecordWhyLocked(ext, XHCI_WHY_RESUME_FAILED, 0, 0, 0,
                          ext->ControllerFailed ? 0UL : 1UL);
    if (!ext->ControllerFailed) {
        ext->ControllerFailed = 1;
        XhciLogNoteLocked(ext, "ctrl.failed.resume", 1);
    }
    ext->RecoveryRequested = 1;
    XhciControllerLockRelease(ext, oldIrql);
    HcdSvcReportFailed(hc->Host, XHCI_WHY_RESUME_FAILED, NULL);
}

/* ---- The kept transfers (record 0038's helper) -------------------------- */

ULONG XhciCtlHoldLocked(PXHCI_CORE hc, PHCD_XFER x)
{
    if (hc->CtlClosed) {
        /* No hold after the close (record 0038, section 4): the record
         * stays as it is, untold, and the refusal is counted. */
        hc->Kept.Refused++;
        return 0;
    }
    /* Who owns the record is decided here, under the controller lock: a
     * record already retired (DONE, on the done list) is left to its
     * completion, which ends it; any other is held, and from this hold the
     * completion pass skips it should it reach the done list later
     * (XhciCtlKeptLocked), so a transfer is either told kept or completed,
     * never both. */
    if (x->State == HCD_XFER_FREE || x->State == HCD_XFER_DONE) {
        return 0;
    }
    /* Held once for its submission: a held record is neither completed
     * nor reused for the rest of the run, so its mark stays. The transfer
     * held is the request's own, the one the record carries (Client),
     * which a record that is not free always has: the host gives it at
     * the claim, in the claim's hold of this lock (record 0047, slice 6,
     * question 303; record 0039's shadow is no longer needed). */
    if (x->Kept) {
        return 0;
    }
    /* A transfer on a contiguous buffer, DevAddr, is never held: the
     * contract ends it, its callback run, even where the controller may
     * still reach the buffer (rdcuhost.h, the transfer description). Left
     * alone it would have no way to end, since the drain holds instead of
     * draining after an unproven halt; so it is retired here, once, and a
     * pass asked (design record 0061, section 6). A transfer with Pages, or
     * with neither (rdc-usb-windows's), is held as before. */
    if (x->Client->Pages == RDCU_NULL && x->Client->DevAddr != 0) {
        HcdIoRetireLocked(hc, x);
        RdcuSvcKick((RDCU_HOST *)hc->Host);
        return 0;
    }
    x->Kept = 1;
    if (!RdcuKeptHold(&hc->Kept, (RDCU_HOST *)hc->Host, x->Client)) {
        XhciLogNoteLocked(&hc->Hc, "kept.refused", hc->Kept.Refused);
        return 0;
    }
    return 1;
}

/* One pipe's records that are not free. Context: the controller lock
 * held. */
static ULONG xhciCtlHoldPipeLocked(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    ULONG held;
    ULONG i;

    held = 0;
    for (i = 0; i < pipe->XferCount; i++) {
        if (pipe->Xfers[i].State != HCD_XFER_FREE) {
            held += XhciCtlHoldLocked(hc, &pipe->Xfers[i]);
        }
    }
    return held;
}

/* A pipe and its streams' pipes. Context: the controller lock held. */
static ULONG xhciCtlHoldEndpointLocked(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    PHCD_PIPE p;
    ULONG held;
    ULONG id;

    held = xhciCtlHoldPipeLocked(hc, pipe);
    for (id = 1; (p = hcdStreamAt(pipe, id)) != NULL; id++) {
        held += xhciCtlHoldPipeLocked(hc, p);
    }
    return held;
}

ULONG XhciCtlHoldDevice(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    XHCI_LOCK_WORD oldIrql;
    ULONG held;
    ULONG dci;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    held = xhciCtlHoldEndpointLocked(hc, &dev->Ep0Pipe);
    for (dci = 2; dci < 32; dci++) {
        if (dev->Pipes[dci] != NULL) {
            held += xhciCtlHoldEndpointLocked(hc, dev->Pipes[dci]);
        }
    }
    if (held != 0) {
        XhciLogNoteLocked(&hc->Hc, "kept.held", held);
    }
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    return held;
}

/* ---- The stop, the close and the release -------------------------------- */

/* The timers staging serves itself with, shut at the end of its drain. */
#define XHCI_CTL_TIMERS_STAGING ((1UL << XHCI_TIMER_STAGE_RETRY) |          \
                                 (1UL << XHCI_TIMER_STAGE_HOLD))

/* The timers of `mask` shut, a callback of theirs still running waited
 * out in 1 ms sleeps, so nothing of theirs runs after this returns. A
 * wait on processor work alone. Context: work; no lock held. */
static VOID xhciCtlTimersShut(PXHCI_CORE hc, ULONG mask)
{
    while (XhciTimersShut(&hc->Timers, mask) != 0) {
        HcdIoWaitTick(hc->Host);
    }
}

/* Exclusive lifecycle work, no contract lock held, with a mapped and
 * owned function. The fence latch can also mean bus master is owed back
 * after a start that tried to enable it but could not verify the write, or
 * granted by the host to a start that failed before its restore step
 * (record 0108); the proof is the bit read clear either way. */
ULONG XhciCtlPswSafe(PXHCI_EXTENSION ext)
{
    USHORT command;
    RDCU_U32 moved;

    if (XhciTolHaltProven(XhciReadOp(ext, XHCI_OP_USBSTS))) {
        return 1;
    }
    command = 0xFFFFU;
    moved = 0;
    return ext->BusMasterCleared &&
           RdcuSvcPciRead((RDCU_HOST *)XhciCoreFromExt(ext)->Host,
                          XHCI_PCI_COMMAND, &command, sizeof(command),
                          &moved) == RDCU_OK &&
           moved == sizeof(command) && command != 0xFFFFU &&
           !(command & XHCI_PCI_COMMAND_BME);
}

/* Exclusive lifecycle work, no contract lock held. */
RDCU_STATUS XhciCtlPswEnd(PXHCI_CORE hc, ULONG proven, ULONG gone)
{
    RDCU_STATUS status;

    if (!hc->PswOwed) {
        return RDCU_OK;
    }
    hc->PswSafe = proven;
    if (gone) {
        (VOID)hc->PswHook(hc->PswContext, XHCI_PSW_GONE);
        status = RDCU_E_GONE;
    } else if (proven) {
        status = hc->PswHook(hc->PswContext, XHCI_PSW_RESTORE);
    } else {
        status = RDCU_E_FAILED;
    }
    if (status == RDCU_OK || status == RDCU_E_GONE) {
        hc->PswOwed = 0;
        hc->PswGone = status == RDCU_E_GONE;
    }
    XhciLogNote(&hc->Hc, "psw.restore", (ULONG)status);
    return status;
}

/* Exclusive lifecycle work, no contract lock held. */
ULONG XhciCtlStop(PXHCI_CORE hc, ULONG gone)
{
    PXHCI_EXTENSION ext;
    ULONG proven;
    ULONG parked;

    ext = &hc->Hc;
    if (hc->PswStopProven && !gone) {
        (VOID)XhciCtlPswEnd(hc, hc->PswSafe, 0);
        return 1;
    }

    /* Step 1. Staging hands out nothing from here; the timers that touch
     * the controller go before the poller and the halt, so none of their
     * callbacks meets a controller being stopped (record 0034, question
     * 96). */
    (VOID)RdcuSvcAtomicXchg((volatile RDCU_U32 *)&hc->StageClosed, 1);
    xhciCtlTimersShut(hc, XHCI_TIMERS_CONTROLLER);
    /* A try's burst the stop ended is noted so. */
    {
        XHCI_LOCK_WORD tickWord;
        XhciControllerLockAcquire(ext, &tickWord);
        XhciTickStopLocked(hc);
        XhciControllerLockRelease(ext, tickWord);
    }
    HcdRetryStop(ext);
    /* The poller's service revoked and a moved line's owed retirement
     * contained by the stop itself, before anything is disabled or
     * disconnected; closed before the check, so no watcher can move
     * behind it; still owed, it is recorded uncontained. */
    HcdPollRevoke(hc);
    HcdPollClose(hc);
    (VOID)HcdPollContain(hc);
    if (ext->LineMoved && !ext->LineRetired) {
        ext->LineRetireState = XHCI_POLL_RETIRED_UNCONTAINED;
        hc->Counters.LineRetireState = XHCI_POLL_RETIRED_UNCONTAINED;
        XhciLogNote(ext, "intr.retire.uncontained", 1);
    }
    /* The core's started word, after the poller's containment that reads
     * the lifetime. */
    (VOID)XhciControllerUpdateFlags(ext, XHCI_EXT_FLAG_STARTED, 0);

    /*
     * Step 2. Whenever the windows are mapped, not only when INITIALIZED is
     * set: the quiesce and a failed in-place recovery clear INITIALIZED with
     * the controller possibly still running, and XhciStopController carries
     * the admission checks of its own steps. A start that never mapped them
     * left nothing running, and nothing is kept.
     */
    proven = 1;
    if (HcdCtlWindowsMapped(xhciCtlHost(hc)) && ext->ResourceBase != 0) {
        XhciDisableInterrupts(ext);
        ext->StopHaltWait = XHCI_STOP_HALT_REQUESTED;
        if (!XhciStopController(ext)) {
            proven = 0;
            XhciFailClosedDma(ext);
        }
    }
#if defined(XHCI_FLAVOUR_QEMU)
    /* The test build's stage fault bit 0 reports every stop's quiesce not
     * proven, so a reading drives the unproven stop on an emulator whose
     * controller always halts. */
    if (HcdCtlQemuStopUnproven(xhciCtlHost(hc))) {
        XhciLogNote(ext, "qemu.stage.unproven", 1);
        HcdSvcDmaNotStopped(ext);
        proven = 0;
    }
#endif
    if (gone) {
        /* A halt is not proven by gone: the retention first, then the fence
         * (record 0018), whose RDCU_OK ends transfers on client pages as
         * cancelled at the drop; the memory stays kept, as a fence is not a
         * halt. */
        if (proven) {
            HcdSvcDmaNotStopped(ext);
            proven = 0;
        }
        hc->StopFenced = (RdcuSvcBusMasterOff((RDCU_HOST *)hc->Host) == RDCU_OK)
                             ? 1UL
                             : 0UL;
        XhciLogNote(ext, "stop.fenced", hc->StopFenced);
    }

    if (hc->PswHook != NULL) {
        ULONG safe;

        safe = hc->PswSafe;
        if (!gone && (hc->PswOwed || hc->PswStopSeen) &&
            HcdCtlWindowsMapped(xhciCtlHost(hc)) && ext->ResourceBase != 0) {
            /* A stopped or suspended controller can take the
             * no-running-flags shortcut without a fresh halt proof. */
            safe = XhciCtlPswSafe(ext);
            if (proven && !safe) {
                proven = 0;
                XhciFailClosedDma(ext);
            }
        } else if (!gone && (hc->PswOwed || hc->PswStopSeen) && !safe &&
                   proven) {
            HcdSvcDmaNotStopped(ext);
            proven = 0;
        }
        (VOID)XhciCtlPswEnd(hc, safe, gone);
        hc->PswStopProven = proven;
    }

    /* Step 3. The host marks its lifetime not started inside its gate,
     * hands the connectors back once the controller has halted, and lets
     * its gate go before the devices go; its answer is ignored. */
    if (!hc->PswStopSeen) {
        (VOID)RdcuSvcCtlStep((RDCU_HOST *)hc->Host, RDCU_STEP_HALTED);
        hc->PswStopSeen = hc->PswHook != NULL;
    }

    /*
     * Step 4. The devices go once the controller has halted, not before: a
     * client buffer must not go back while a TD on a running ring can still
     * DMA into it. Unproven and not fenced, a device's records stay and are
     * held (XhciCtlHoldDevice, from the drain); with staging, a request the
     * core's own memory carried completes from it and no request stays
     * parked on a child.
     */
    HcdEnumDrop(hc);
    if (hc->CommonBufferPinned && hc->Staging) {
        parked = HcdIoParkCloseAll(xhciCtlHost(hc));
        XhciLogNote(ext, "stage.parked.released", parked);
    }

    /* Step 5 (question 144). Staging's copies in flight and its two
     * timers' callbacks waited out, the retry and hold still served by
     * deferred runs, since the table stays open for them; then those two
     * timers shut. */
    XhciStageDrain(hc);
    xhciCtlTimersShut(hc, XHCI_CTL_TIMERS_STAGING);
    (VOID)XhciControllerUpdateFlags(ext,
                                    XHCI_EXT_FLAG_INTERRUPTS |
                                        XHCI_EXT_FLAG_INITIALIZED,
                                    0);
    return proven;
}

/* Settled delivery and normalized input decide the role, with no host
 * pointer inference. Context: work; no lock held; before admission. */
VOID HcdCtlPollOpen(PXHCI_CORE hc)
{
    if (hc->Hc.EventDelivery == XHCI_POLL_DELIVERY_POLL) {
        HcdPollOpen(hc, XHCI_POLL_ROLE_SERVE);
    } else if (hc->Hc.EventDelivery == XHCI_POLL_DELIVERY_LINE &&
               hc->PollValues.Mode == XHCI_POLL_MODE_AUTO) {
        HcdPollOpen(hc, XHCI_POLL_ROLE_WATCH);
    }
}

/* Context: deferred or work; no controller or timer lock held. */
VOID XhciCtlClose(PXHCI_CORE hc)
{
    XHCI_LOCK_WORD oldIrql;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    (VOID)RdcuSvcAtomicXchg((volatile RDCU_U32 *)&hc->CtlClosed, 1);
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    XhciTimersClose(&hc->Timers);
}

/* Context: work, no contract lock held. The host has drained its maps. */
VOID XhciCtlRelease(PXHCI_CORE hc)
{
    (VOID)XhciCtlPswEnd(hc, hc->PswSafe, hc->Hc.RemovedLatch);
    if (hc->CtlAdmitted) {
        /* The completions still queued, from this work context outside
         * every lock; then the kept transfers still queued told and the
         * start's end told once (record 0038, question 117). */
        HcdIoDeferred(xhciCtlHost(hc));
        HcdCtlKeptEnd(xhciCtlHost(hc));
        hc->CtlAdmitted = 0;
    }
    /* Staging's readings and close and the core's memory: freed when the
     * halt was proven, kept otherwise: staging's frees read the core's pin
     * and give nothing back after it, the host's frees read its kept word
     * (RdcuSvcDmaKeep). The adapter goes with the controller block,
     * after the host drained its maps. */
    XhciStageNotes(hc);
    (VOID)XhciXferWideClose(hc);
    XhciStageClose(hc);
    HcdDmaClose(xhciCtlHost(hc));
}

/* ---- The start ---------------------------------------------------------- */

/* Exclusive attempted-start work; no contract lock held or taken.
 * No concurrent lifecycle, poll or snapshot entry; never waits. */
VOID XhciCtlStartReset(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    PUCHAR p;
    ULONG i;

    ext = &hc->Hc;
    XhciTickReset(hc);
    /* usbport zeroed the miniport extension before every StartController,
     * and the kept sequence relies on it: XhciStopController's RH_CLOSED,
     * for one, is never cleared again because a start rebuilds the
     * extension from that zero. */
    p = (PUCHAR)ext;
    for (i = 0; i < sizeof(XHCI_EXTENSION); i++) {
        p[i] = 0;
    }
    /* Every quirk at its default and unread, before the delivery reads
     * its avoidance. */
    HcdQuirkStartBegin(ext);
    hc->QuirkMapped = hc->QuirkStarted = 0;
    hc->QuirkPowerAllowed = hc->QuirkPowerOwned = 0;
    hc->AttemptPrepared = 0;
    hc->MsiAvoidDecided = 0;
    hc->QuirkAttemptIdentity = 0;
    hc->QuirkAttemptKnown = 0;
    /* A new lifetime serves its requests: the shutdown's latch, before
     * the start admits anything. */
    hc->ShutLatched = 0;
    /* The kept queue before admission opens (record 0038), and the words
     * of the last start and stop. */
    RdcuKeptReset(&hc->Kept);
    hc->CtlAdmitted = 0;
    hc->CtlClosed = 0;
    hc->StopFenced = 0;
    hc->PswStartStatus = RDCU_OK;
    if (!hc->PswOwed) {
        hc->PswStopSeen = hc->PswStopProven = 0;
        hc->PswSafe = 0;
    }
}

/* A failed start's part inside the entry (record 0039, section 3.5): from
 * the reset on the controller stopped, not proven its memory kept; the
 * poller closed before the host disconnects the interrupt; the
 * controller's timers shut, then staging drained while deferred delivery
 * can still finish its work. Memory stays held and the table stays open
 * for the failed-start handshake. Context: work, no contract lock held. */
static RDCU_STATUS xhciCtlStartFail(PXHCI_CORE hc, ULONG reset,
                                    RDCU_STATUS status)
{
    PXHCI_EXTENSION ext;
    ULONG proven;
    RDCU_STATUS restored;

    ext = &hc->Hc;
    proven = hc->PswSafe;
    if (reset) {
        proven = XhciStopController(ext);
        if (proven && hc->PswOwed && !ext->RemovedLatch) {
            proven = XhciCtlPswSafe(ext);
        }
        if (!proven) {
            XhciFailClosedDma(ext);
        }
    }
    restored = XhciCtlPswEnd(hc, proven, ext->RemovedLatch);
    if (hc->PswStartStatus == RDCU_OK && restored != RDCU_OK) {
        status = restored == RDCU_E_GONE ? RDCU_E_GONE : RDCU_E_FAILED;
    }
    HcdPollClose(hc);
    xhciCtlTimersShut(hc, XHCI_TIMERS_CONTROLLER);
    (VOID)RdcuSvcAtomicXchg((volatile RDCU_U32 *)&hc->StageClosed, 1);
    (VOID)XhciControllerUpdateFlags(ext,
                                    XHCI_EXT_FLAG_STARTED |
                                        XHCI_EXT_FLAG_INTERRUPTS |
                                        XHCI_EXT_FLAG_INITIALIZED,
                                    0);
    XhciStageDrain(hc);
    return status;
}

RDCU_STATUS XhciCtlStart(PXHCI_CORE hc, PUSBPORT_RESOURCES res)
{
    PXHCI_EXTENSION ext;
    XHCI_LOCK_WORD oldIrql;
    MPSTATUS mp;
    RDCU_STATUS status;

    ext = &hc->Hc;
    if (hc->PswGone) {
        return RDCU_E_GONE;
    }
    if (hc->PswOwed) {
        return RDCU_E_FAILED;
    }
    /* The poller beside the timers: served under a polled delivery,
     * watching under a line in its automatic mode, closed otherwise. */
    HcdCtlPollOpen(hc);

    /* Before the reset XhciInitController performs, so the connectors are
     * the controller's when it powers its ports and the root hub first
     * enumerates them. */
    status = RdcuSvcCtlStep((RDCU_HOST *)hc->Host, RDCU_STEP_BEFORE_RESET);
    if (status != RDCU_OK) {
        return xhciCtlStartFail(hc, 0, status);
    }

#if defined(XHCI_FLAVOUR_QEMU)
    XhciTimerMuteWatchdog(&hc->Timers, 0);
#endif
    XhciCommandInit(ext);
    ext->InitStartCancel = RDCU_OK;
    mp = XhciInitController(ext, res);
    if (mp != MP_STATUS_SUCCESS) {
        XhciLogNote(ext, "start.refused.step", ext->InitStep);
        XhciLogNote(ext, "start.refused.status", ext->InitStatus);
        status = hc->PswStartStatus;
        if (status == RDCU_OK) {
            status = ext->InitStartCancel != RDCU_OK
                         ? ext->InitStartCancel : RDCU_E_FAILED;
        }
        return xhciCtlStartFail(hc, hc->PswStartStatus == RDCU_OK, status);
    }
    /* The tolerance, firmware, quirk and stream values, the lists matched
     * against the identity just read, and the ASMedia write before
     * anything is enumerated. */
    HcdCtlStartValues(xhciCtlHost(hc));
    /* Before the work entry runs, so no backstop pass reads it mid-write. */
    hc->TolStartGen++;
    (VOID)XhciControllerUpdateFlags(ext, 0, XHCI_EXT_FLAG_STARTED);

    /* The host's route repair, a line's leftover Interrupt Disable, mode
     * 4's readiness: before the first interrupt is enabled. */
    status = RdcuSvcCtlStep((RDCU_HOST *)hc->Host, RDCU_STEP_BEFORE_ENABLE);
    if (status != RDCU_OK) {
        return xhciCtlStartFail(hc, 1, status);
    }
    /* Under a polled delivery no interrupt is ever enabled. With no lock
     * held: the enable takes the controller lock itself. */
    if (ext->EventDelivery != XHCI_POLL_DELIVERY_POLL) {
        ext->InterruptEnables++;
        XhciEnableInterrupts(ext);
    }
    XhciLogNote(ext, "imod.interval", ext->ImodInterval);
    XhciLogNote(ext, "imod.readback", ext->ImodReadback);
    XhciLogNoteAddress(ext, "start.ok", (ULONG)ext->ResourceBase);
    XhciFrameTimerStart(hc);
    XhciTolClockStart(hc);

    /* Admission opened last: from here a transfer may be accepted, and
     * this start's release runs the completions and the kept notices. */
    XhciControllerLockAcquire(ext, &oldIrql);
    hc->CtlAdmitted = 1;
    XhciControllerLockRelease(ext, oldIrql);
    return RDCU_OK;
}

ULONG XhciCtlKeptLocked(PHCD_XFER x)
{
    return x->Kept ? 1UL : 0UL;
}
