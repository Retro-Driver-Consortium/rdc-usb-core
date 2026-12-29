/*
 * xhci_core.c - the allocation and release of the core's own state for a
 * controller, XHCI_CORE (xhci_core.h). Written new for the move of the
 * executor's state out of rdc-usb-windows's src/wdm (its note on the
 * executor's move, section 10). With them the deadlines that replace the
 * bus driver's two relative kernel timers (record 0050, section 5, pair 1).
 */

#include "xhci_core.h"

/*
 * A zeroed state for one controller, keeping the host's handle; NULL when
 * the pool has none. Zeroed by a byte loop: the kit spells RtlZeroMemory
 * as memset, which a driver's import list does not carry. The host calls it
 * once, before any field is touched, and keeps the pointer for the life of
 * its controller object. Context: work; lock not held.
 */
PXHCI_CORE XhciCoreCreate(PVOID host)
{
    PXHCI_CORE core;
    PUCHAR p;
    ULONG i;

    core = (PXHCI_CORE)RdcuSvcMemAlloc((ULONG)sizeof(XHCI_CORE));
    if (core == NULL) {
        return NULL;
    }
    p = (PUCHAR)core;
    for (i = 0; i < (ULONG)sizeof(XHCI_CORE); i++) {
        p[i] = 0;
    }
    core->Host = host;
    return core;
}

/*
 * The state released, once, after the host's last access to it; NULL is
 * nothing. Context: work; lock not held.
 */
VOID XhciCoreFree(PXHCI_CORE core)
{
    XhciMemFree(core);
}

/*
 * The core's memory given back (xhci_core.h): RdcuSvcMemFree, NULL being
 * nothing, as the host's pool took it before record 0050's pair 6 (record
 * 0061, section 12). Context: work, deferred; no lock of the contract held.
 */
VOID XhciMemFree(PVOID p)
{
    if (p != NULL) {
        RdcuSvcMemFree(p);
    }
}

/*
 * The deadlines (XHCI_DEADLINE, xhci_core.h): a hub's re-arm tick and the
 * root links' warm-reset bound, which the bus driver kept as relative
 * kernel timers its thread polled with a zero wait. A deadline is a value
 * of RdcuSvcClockMs, due when the clock is not before it on the wrapping
 * count, (LONG)(now - due) >= 0, and every interval armed is under half the
 * clock's range (record 0034, section 4.3). It is seen due only when its
 * caller reads it, with no bound on how late that is; on a coarse clock it
 * is due at the first value at or past it, never at an earlier one.
 * Context: any, with any lock held or none, as RdcuSvcClockMs may be
 * called; the caller serialises each deadline's use (the thread alone uses
 * both).
 */

/* Not armed and not due, as a kernel timer initialised; the count of
 * refusals kept. */
VOID XhciDeadlineInit(PXHCI_DEADLINE d)
{
    d->Armed = 0;
    d->Fired = 0;
    d->Due = 0;
    d->PollsLeft = 0;
    d->PollLimit = 0;
    d->PollSample = 0;
    d->PollProbeLeft = 0;
    d->PollFinalLook = 0;
}

/* Armed ms from now: a later arm replaces an earlier one, due or not, as a
 * kernel timer set again does. An interval past half the clock's range
 * (XHCI_TIMER_LIMIT_MS) is the caller's error: refused, counted, the
 * deadline as it was, 0. 1 when armed. */
ULONG XhciDeadlineArm(PXHCI_DEADLINE d, ULONG ms)
{
    if (ms > XHCI_TIMER_LIMIT_MS) {
        d->Refused++;
        return 0;
    }
    d->Due = RdcuSvcClockMs() + ms;
    d->Armed = 1;
    d->Fired = 0;
    return 1;
}

/* Whether the deadline has come: never for one not armed since it was
 * initialised; once seen due, due at every later read until it is armed
 * again, as a fired kernel timer stays signalled. */
ULONG XhciDeadlineDue(PXHCI_DEADLINE d)
{
    if (d->Fired) {
        return 1;
    }
    if (d->Armed && (LONG)(RdcuSvcClockMs() - d->Due) >= 0) {
        d->Armed = 0;
        d->Fired = 1;
        return 1;
    }
    return 0;
}

/* Disarmed: not due until armed again, unless its time had come when it
 * was stopped, as a kernel timer cancelled after its expiry stays
 * signalled. */
VOID XhciDeadlineStop(PXHCI_DEADLINE d)
{
    (VOID)XhciDeadlineDue(d);
    d->Armed = 0;
}

/* Context: any, caller serializes use of this wait. stepMs is nonzero.
 * The nominal count determines when to check for a stopped clock.
 * Saturate for a caller that supplies a very large limit. */
VOID XhciWaitArm(PXHCI_DEADLINE d, ULONG limitMs, ULONG stepMs)
{
    ULONG polls;

    XhciDeadlineInit(d);
    d->Refused = 0;
    d->Held = 0;
    (VOID)XhciDeadlineArm(d, limitMs);
    polls = limitMs / stepMs + (limitMs % stepMs != 0);
    d->PollLimit = (polls > (0xFFFFFFFFUL - 64UL) / 4UL) ?
                    0xFFFFFFFFUL : polls * 4UL + 64UL;
    d->PollsLeft = d->PollLimit;
    d->PollSample = d->Due - limitMs;
}

/* Context: any, caller serializes this wait. A due deadline read
 * XHCI_WAIT_LATE_MS or more after its time slept through a standstill of
 * the machine: once, armed again for the shorter of limitMs and
 * XHCI_WAIT_MORE_MS, 1 (design record 0125). */
ULONG XhciWaitHeld(PXHCI_DEADLINE d, ULONG limitMs)
{
    if (!d->Fired || d->Held ||
        (LONG)(RdcuSvcClockMs() - d->Due) < (LONG)XHCI_WAIT_LATE_MS) {
        return 0;
    }
    d->Held = 1;
    return XhciDeadlineArm(d, limitMs < XHCI_WAIT_MORE_MS ? limitMs : XHCI_WAIT_MORE_MS);
}

/* RdcuSvcClockMs can hold a healthy sample for up to 16 ms. */
#define XHCI_WAIT_PROBE_US     50UL
#define XHCI_WAIT_PROBE_TOTAL_US 16000UL

/* Context: any, including under the controller lock. Caller serializes
 * this wait. Probe only after repeated unchanged samples. Each short
 * stall leaves the caller another look at completion and cancellation. */
static ULONG xhciWaitCharge(PXHCI_DEADLINE d, ULONG polls, ULONG probe,
                            ULONG probeStalls, const char *trace)
{
    ULONG now;

    if (d->PollsLeft == 0 && d->PollProbeLeft == 0) {
        return 1;
    }
    now = RdcuSvcClockMs();
    if (now != d->PollSample) {
        d->PollSample = now;
        d->PollsLeft = d->PollLimit;
        d->PollProbeLeft = 0;
    }
    if (d->PollsLeft != 0) {
        if (polls > d->PollsLeft) {
            polls = d->PollsLeft;
        }
        d->PollsLeft -= polls;
        if (d->PollsLeft != 0) {
            return 0;
        }
        /* Reserve a look for the caller after the last verification stall. */
        d->PollProbeLeft = probe + (probe != 0 && d->PollFinalLook);
    }
    if (d->PollProbeLeft > d->PollFinalLook) {
        while (probeStalls-- != 0)
            RdcuSvcStall(XHCI_WAIT_PROBE_US);
        d->PollProbeLeft--;
        if (d->PollProbeLeft != 0) {
            return 0;
        }
        now = RdcuSvcClockMs();
        if (now != d->PollSample) {
            d->PollSample = now;
            d->PollsLeft = d->PollLimit;
            return 0;
        }
    }
    d->PollProbeLeft = 0;
    (VOID)RdcuSvcLogLine(trace);
    return 1;
}

/* Context: any, caller serializes this wait. Charge proven intervals. */
ULONG XhciWaitCharge(PXHCI_DEADLINE d, ULONG polls, const char *trace)
{
    return xhciWaitCharge(d, polls, 0, 0, trace);
}

/* Context: any, caller serializes this wait. Verify unpaced retries. */
ULONG XhciWaitPollsSpent(PXHCI_DEADLINE d, const char *trace)
{
    return xhciWaitCharge(d, 1UL, XHCI_WAIT_PROBE_TOTAL_US / XHCI_WAIT_PROBE_US,
                          1, trace);
}

/* Context: work, no contract lock held. A qualified caller parks after
 * each probe look, and checks completion and cancellation on the next. */
ULONG XhciWaitStartPollsSpent(PXHCI_DEADLINE d, ULONG stallUs, const char *trace)
{
    ULONG probeStalls = stallUs == 0 ? 2 : 1;

    return xhciWaitCharge(d, 1UL,
                          XHCI_WAIT_PROBE_TOTAL_US / (probeStalls * XHCI_WAIT_PROBE_US),
                          probeStalls, trace);
}

/* Context: any, caller serializes this wait. Preserve the clock's normal
 * expiry and report a poll cap only when it is the reason for expiry. */
ULONG XhciWaitSpent(PXHCI_DEADLINE d, const char *trace)
{
    return XhciDeadlineDue(d) || XhciWaitPollsSpent(d, trace);
}
