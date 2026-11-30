/*
 * xhci_retryctl.c - the retry's entries that reach the extension alone: a
 * controller stopped after repeated failures and tried again, whose every
 * decision is xhci_retry.c's and xhci_tol.c's. They moved here from the
 * bus driver's own files, rdc-usb-windows's src/wdm (rdcu_hcd_retry.c), by
 * scripts/arrival/hcd-ranges.json; their code is unchanged but for the
 * parameter, the core's XHCI_EXTENSION in place of the host's controller
 * structure, of which they read nothing else.
 *
 * Record 0078 moves input derivation, port evidence, work and recovery
 * orchestration into xhci_retryburst.c. Host facts and elapsed units use
 * contract services. Resume admission, commit and status are core-owned;
 * the host retains the ordered message re-arm and door transport.
 *
 * Locking: the controller lock alone. The retry state (the extension's
 * Retry) is read and written under it.
 */

#include "xhci_hw.h"
#include "xhci_retryctl.h"

/*
 * The capability guard's revalidation: where the guard is set, the seven
 * capability reads derived again into a local decode and compared with the
 * lifetime's; nothing is written. Returns XHCI_RETRY_REVAL_*. Context:
 * work; controller lock held (the core sweep's admission hold and the
 * recovery commit's). Never waits or acquires a lock.
 */
ULONG hcdRetryRevalLocked(PXHCI_EXTENSION ext)
{
    XHCI_HC_INFO recheck;
    ULONG derived;

    if (ext->HcInfoStatus == XHCI_HC_OK) {
        return XHCI_RETRY_REVAL_NOT_NEEDED;
    }
    derived = (XhciDeriveControllerInfo(ext, &recheck) == XHCI_HC_OK) ? 1UL
                                                                       : 0UL;
    return XhciTolRetryRevalOutcome(
        1, derived, derived ? XhciHcInfoEqual(&ext->HcInfo, &recheck) : 0UL);
}

/* The recovery's admission of a re-requested attempt: 1 when the burst
 * yields to a leave. Context: work; lock held. */
ULONG HcdRetryDefersLocked(PXHCI_EXTENSION ext)
{
    return XhciTolRetryBurstDefers(&ext->Retry);
}

/* An attempt the recovery admitted that the commit did not begin: counted
 * in the burst, if one runs. Context: work; lock held. */
VOID HcdRetryAttemptLocked(PXHCI_EXTENSION ext)
{
    XhciTolRetryBurstAttempt(&ext->Retry);
}

/* The lifetime's end, after the work entry has ended for good: a burst
 * still running ends, its outcome "ended". Context: work (the stop); lock
 * not held, taken here. */
VOID HcdRetryStop(PXHCI_EXTENSION ext)
{
    XHCI_LOCK_WORD oldIrql;

    XhciControllerLockAcquire(ext, &oldIrql);
    if (ext->Retry.Burst) {
        XhciTolRetryBurstEnd(&ext->Retry, XHCI_RETRY_BURST_ENDED);
        XhciLogNoteLocked(ext, "ctrl.retry.burst",
                          (XHCI_RETRY_BURST_ENDED << 16) |
                              (ext->Retry.LastBurstAttempts & 0xFFFFUL));
    }
    XhciControllerLockRelease(ext, oldIrql);
}

/* A leave flag's write: the value and its generation, under the
 * controller lock, before the host's start, stop or removal path does its
 * own work, so that a try in progress sees it. Context: work (the host's
 * start, stop and removal paths); lock not held, taken here. */
VOID HcdRetryLeave(PXHCI_EXTENSION ext, ULONG path, ULONG phase,
                   ULONG outcome)
{
    XHCI_LOCK_WORD oldIrql;

    XhciControllerLockAcquire(ext, &oldIrql);
    XhciTolRetryLeaveWrite(&ext->Retry, path, phase, outcome);
    XhciControllerLockRelease(ext, oldIrql);
}

/* A suspend or a resume: the clean run broken; at a suspend, a latched
 * resume's mark cleared, since the phase becomes pending. Context: work (a
 * suspend or resume entry); lock held. */
VOID HcdRetryPowerLocked(PXHCI_EXTENSION ext, ULONG suspend)
{
    XhciTolRetryCleanBreak(&ext->Retry);
    if (suspend) {
        ext->Retry.ResumeFailed = 0;
    }
}

/* The work entry proved an invalidation that had not been proved, and
 * drained it: a try may now count the slots as released. Context: work;
 * lock not held, taken here. */
VOID HcdRetryReleaseProved(PXHCI_EXTENSION ext)
{
    XHCI_LOCK_WORD oldIrql;

    XhciControllerLockAcquire(ext, &oldIrql);
    ext->Retry.ReleaseProved = 1;
    XhciControllerLockRelease(ext, oldIrql);
}
