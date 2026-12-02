/*
 * xhci_ctltimers.c - the frame counter's sampler, the tolerance clock,
 * staging's retry and the test build's hold poll as logical timers of the
 * core's table (record 0034, its third step), in place of the kernel
 * timers and deferred routines the host kept for them; each callback runs
 * from the core's deferred run, in deferred context, no lock held on
 * entry. Their periods and rules are the host routines' (rdc-usb-windows's
 * rdcu_hcd_svc.c, hcdFrameDpc and hcdTolDpc; rdcu_hcd_stage.c,
 * hcdStageTimerDpc and the poll of hcdStageHoldDpc). Written new.
 */

#include "xhci_hw.h"
#include "xhci_tol.h"
#include "xhci_core.h"
#include "xhci_staging.h"
#include "xhci_ctltimers.h"
#include "xhci_ctl.h"
#include "xhci_poller.h"

/* Each arm's context is the core's state, by value; the callback reads it
 * back byte by byte, the run's copy having no alignment of its own. */
static PXHCI_CORE xhciCtlTimerCore(PVOID context)
{
    PXHCI_CORE hc;
    PUCHAR to;
    const UCHAR *from;
    ULONG i;

    hc = NULL;
    to = (PUCHAR)&hc;
    from = (const UCHAR *)context;
    for (i = 0; i < (ULONG)sizeof(hc); i++) {
        to[i] = from[i];
    }
    return hc;
}

static ULONG xhciCtlTimerArm(PXHCI_CORE hc, ULONG index, ULONG ms,
                             XHCI_TIMER_FIRE *fire)
{
    return XhciTimerArm(&hc->Timers, index, ms, &hc, (ULONG)sizeof(hc), fire,
                        NULL, NULL);
}

/* ---- The frame counter's sampler -------------------------------------- */

/* XhciFrameSample reads nothing from a controller not running; the peek
 * acts under a poll delivery only. */
static VOID xhciFrameFire(PVOID owner, PVOID context)
{
    PXHCI_CORE hc;
    XHCI_LOCK_WORD oldIrql;

    UNREFERENCED_PARAMETER(owner);
    hc = xhciCtlTimerCore(context);
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    XhciFrameSample(&hc->Hc);
    HcdPollPeekLocked(hc);
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    (VOID)xhciCtlTimerArm(hc, XHCI_TIMER_FRAME, HCD_FRAME_SAMPLE_MS,
                          xhciFrameFire);
}

VOID XhciFrameTimerStart(PXHCI_CORE hc)
{
    (VOID)xhciCtlTimerArm(hc, XHCI_TIMER_FRAME, HCD_FRAME_SAMPLE_MS,
                          xhciFrameFire);
}

/* ---- The tolerance clock ---------------------------------------------- */

/* The backstop's step first, on every tick, then the count, which only
 * this callback writes (readers take one aligned ULONG). Each tick is
 * served at its deadline or after it on RdcuSvcClockMs, never before; the
 * period, from the run, is xhci_tol.h's tick, which credits one at less
 * than its period. */
static VOID xhciTolFire(PVOID owner, PVOID context)
{
    PXHCI_CORE hc;

    UNREFERENCED_PARAMETER(owner);
    hc = xhciCtlTimerCore(context);
    XhciCtlBackstopTick(hc);
    XhciCommandAgeTick(&hc->Hc);
    if (xhciCtlTimerArm(hc, XHCI_TIMER_TOL, XHCI_TOL_TICK_MS, xhciTolFire) ==
        XHCI_TIMER_ARM_MADE) {
        hc->Hc.Tol.Clock++;
    }
}

VOID XhciTolClockStart(PXHCI_CORE hc)
{
    (VOID)xhciCtlTimerArm(hc, XHCI_TIMER_TOL, XHCI_TOL_TICK_MS, xhciTolFire);
}

/* ---- Staging's retry -------------------------------------------------- */

/* Closed or not: a pass with admission closed ends what waits. The
 * copy-outs that waited first, then the pass, then the arm's count. */
static VOID xhciStageRetryFire(PVOID owner, PVOID context)
{
    PXHCI_CORE hc;
    RDCU_TOKEN token;

    UNREFERENCED_PARAMETER(owner);
    hc = xhciCtlTimerCore(context);
    token = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
    hc->StageTimerArmed = 0;
    RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, token);
    hcdStageRetryCopies(hc);
    hcdStagePass(hc);
    (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->StageTimerSet, -1);
}

VOID XhciStageRetryArmLocked(PXHCI_CORE hc, ULONG ms)
{
    if (xhciCtlTimerArm(hc, XHCI_TIMER_STAGE_RETRY, ms, xhciStageRetryFire) !=
        XHCI_TIMER_ARM_MADE) {
        hc->StageTimerArmed = 0;
        (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->StageTimerSet, -1);
    }
}

VOID XhciStageRetryCancelLocked(PXHCI_CORE hc)
{
    if (hc->StageTimerArmed &&
        XhciTimerCancel(&hc->Timers, XHCI_TIMER_STAGE_RETRY)) {
        hc->StageTimerArmed = 0;
        (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->StageTimerSet, -1);
    }
}

#if defined(XHCI_FLAVOUR_QEMU)
/* ---- The test build's hold poll --------------------------------------- */

/* Every HCD_STAGE_HOLD_POLL_MS until staging's admission closes or
 * HCD_STAGE_HOLD_POLLS polls have passed; then the hold is let go, the
 * record it kept and a pass number taken under the staging lock, what it
 * kept handed to the host to go on as it would have. A poll that cannot
 * be armed again lets go at once. */
static VOID xhciStageHoldFire(PVOID owner, PVOID context)
{
    PXHCI_CORE hc;
    PHCD_XFER x;
    RDCU_TOKEN token;
    ULONG point;
    ULONG closed;
    ULONG pass;

    UNREFERENCED_PARAMETER(owner);
    hc = xhciCtlTimerCore(context);
    token = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
    closed = hc->StageClosed ? 1UL : 0UL;
    if (!closed && ++hc->StageHoldPolls < HCD_STAGE_HOLD_POLLS &&
        xhciCtlTimerArm(hc, XHCI_TIMER_STAGE_HOLD, HCD_STAGE_HOLD_POLL_MS,
                        xhciStageHoldFire) == XHCI_TIMER_ARM_MADE) {
        RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, token);
        return;
    }
    point = hc->StageHoldPoint;
    x = hc->StageHoldX;
    hc->StageHoldX = NULL;
    hc->StageHoldPhase = HCD_STAGE_HOLD_SPENT;
    pass = ++hc->StagePassNo;
    RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, token);
    hcdStageHoldLetGo(hc, point, x, closed, pass);
}

ULONG XhciStageHoldArmLocked(PXHCI_CORE hc)
{
    if (xhciCtlTimerArm(hc, XHCI_TIMER_STAGE_HOLD, HCD_STAGE_HOLD_POLL_MS,
                        xhciStageHoldFire) == XHCI_TIMER_ARM_MADE) {
        return 1;
    }
    hc->StageHoldPhase = HCD_STAGE_HOLD_SPENT;
    hc->StageHoldX = NULL;
    (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->StageOwners, -1);
    return 0;
}
#endif
