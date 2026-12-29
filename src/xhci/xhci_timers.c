/*
 * xhci_timers.c - the core's logical timers and the bookkeeping of the one
 * host delivery that serves them (record 0034, its first step: the rundown,
 * the locking, the clock, the handshake and the lateness; its third step,
 * a timer shut on its own and a cancel). Written new.
 */

#include "xhci_timers.h"

/* Due when the deadline is not ahead of now, on the wrapping clock. */
static ULONG xhciTimerDue(ULONG now, ULONG deadline)
{
    return ((LONG)(now - deadline) >= 0) ? 1UL : 0UL;
}

static VOID xhciTimerCount(PULONG word)
{
    if (*word != 0xFFFFFFFFUL) {
        (*word)++;
    }
}

/* The run's lateness for timer tm, into its largest and its bin. Table
 * lock held. */
static VOID xhciTimerLate(PXHCI_TIMERS t, XHCI_TIMER *tm, ULONG late)
{
    ULONG bin;

    if (late > tm->LateMax) {
        tm->LateMax = late;
    }
    if (late == 0) {
        bin = 0;
    } else if (late <= t->TickMs) {
        bin = 1;
    } else if (late <= XHCI_TIMER_LATE_SOON_MS) {
        bin = 2;
    } else {
        bin = 3;
    }
    xhciTimerCount(&tm->Late[bin]);
}

VOID XhciTimersOpen(PXHCI_TIMERS t, PVOID host, PVOID owner, ULONG tickMs)
{
    PUCHAR p;
    ULONG i;

    p = (PUCHAR)t;
    for (i = 0; i < sizeof(*t); i++) {
        p[i] = 0;
    }
    t->Host = host;
    t->Owner = owner;
    t->TickMs = tickMs;
}

VOID XhciTimersClose(PXHCI_TIMERS t)
{
    RDCU_TOKEN token;
    ULONG i;

    token = HcdTimerLock(t->Host);
    t->Closed = 1;
    for (i = 0; i < XHCI_TIMER_COUNT; i++) {
        t->Timer[i].Armed = 0;
    }
    HcdTimerUnlock(t->Host, token);
}

ULONG XhciTimersShut(PXHCI_TIMERS t, ULONG mask)
{
    RDCU_TOKEN token;
    ULONG firing;
    ULONG i;

    firing = 0;
    token = HcdTimerLock(t->Host);
    for (i = 0; i < XHCI_TIMER_COUNT; i++) {
        if ((mask & (1UL << i)) == 0) {
            continue;
        }
        t->Timer[i].Shut = 1;
        t->Timer[i].Armed = 0;
        if (t->Timer[i].Firing) {
            firing |= 1UL << i;
        }
    }
    HcdTimerUnlock(t->Host, token);
    return firing;
}

ULONG XhciTimerCancel(PXHCI_TIMERS t, ULONG index)
{
    RDCU_TOKEN token;
    XHCI_TIMER *tm;
    ULONG answer;

    if (index >= XHCI_TIMER_COUNT) {
        return 0;
    }
    tm = &t->Timer[index];
    token = HcdTimerLock(t->Host);
    /* The latest arm is unserved while no run claimed its identity; a
     * close or a shut disarms without claiming, so it is taken back too. */
    answer = (tm->Identity != tm->Claimed) ? 1UL : 0UL;
    tm->Armed = 0;
    tm->Claimed = tm->Identity;
    HcdTimerUnlock(t->Host, token);
    return answer;
}

/* Context: deferred or work; timer lock released on entry. */
static ULONG xhciTimerArm(PXHCI_TIMERS t, ULONG index, ULONG milliseconds,
                   const VOID *context, ULONG contextLength,
                   XHCI_TIMER_FIRE *fire, XHCI_TIMER_OLDER *older,
                   XHCI_TIMER_ARMED *armed
#if defined(XHCI_FLAVOUR_QEMU)
                   , ULONG muteWatchdog
#endif
                   )
{
    RDCU_TOKEN token;
    XHCI_TIMER *tm;
    ULONG answer;
    ULONG i;

    if (index >= XHCI_TIMER_COUNT) {
        return XHCI_TIMER_ARM_REFUSED;
    }
    tm = &t->Timer[index];
    token = HcdTimerLock(t->Host);
#if defined(XHCI_FLAVOUR_QEMU)
    if (muteWatchdog && t->WatchdogMute) {
        xhciTimerCount(&t->WatchdogMutedArms);
        HcdTimerUnlock(t->Host, token);
        return XHCI_TIMER_ARM_MUTED;
    }
#endif
    if (t->Closed || tm->Shut || fire == NULL ||
        milliseconds > XHCI_TIMER_LIMIT_MS ||
        contextLength > XHCI_TIMER_CONTEXT_BYTES ||
        (contextLength != 0 && context == NULL)) {
        xhciTimerCount(&tm->Refused);
        answer = XHCI_TIMER_ARM_REFUSED;
    } else if (tm->Armed && older != NULL &&
               older((const UCHAR *)context, contextLength, tm->Context,
                     tm->ContextLength)) {
        xhciTimerCount(&tm->Stale);
        answer = XHCI_TIMER_ARM_STALE;
    } else {
        if (tm->Armed) {
            xhciTimerCount(&tm->Superseded);
        }
        xhciTimerCount(&tm->Arms);
        t->Sequence++;
        tm->Identity = t->Sequence;
        tm->Fire = fire;
        tm->Older = older;
        tm->ContextLength = contextLength;
        for (i = 0; i < XHCI_TIMER_CONTEXT_BYTES; i++) {
            tm->Context[i] = (i < contextLength) ? ((const UCHAR *)context)[i] : 0;
        }
        tm->Deadline = RdcuSvcClockMs() + milliseconds;
        tm->Armed = 1;
        if (armed != NULL) {
            armed->Sequence = tm->Identity;
            armed->Deadline = tm->Deadline;
        }
        answer = XHCI_TIMER_ARM_MADE;
    }
    HcdTimerUnlock(t->Host, token);
    if (answer == XHCI_TIMER_ARM_MADE) {
        /* Outside the table lock: the host's delivery lock is never taken
         * inside it. A later ask never delays an earlier one, and a run
         * asks again at its end, so the order of two asks does not matter. */
        RdcuSvcDeferAt((RDCU_HOST *)t->Host, milliseconds);
    }
    return answer;
}

/* Context: deferred or work; timer lock released on entry. */
ULONG XhciTimerArm(PXHCI_TIMERS t, ULONG index, ULONG milliseconds,
                   const VOID *context, ULONG contextLength,
                   XHCI_TIMER_FIRE *fire, XHCI_TIMER_OLDER *older,
                   XHCI_TIMER_ARMED *armed)
{
    return xhciTimerArm(t, index, milliseconds, context, contextLength,
                        fire, older, armed
#if defined(XHCI_FLAVOUR_QEMU)
                        , 0
#endif
                        );
}

#if defined(XHCI_FLAVOUR_QEMU)
/* Context: deferred or work; timer and controller locks released. */
ULONG XhciTimerArmWatchdog(PXHCI_TIMERS t, ULONG milliseconds,
                           const VOID *context, ULONG contextLength,
                           XHCI_TIMER_FIRE *fire, XHCI_TIMER_OLDER *older,
                           XHCI_TIMER_ARMED *armed)
{
    return xhciTimerArm(t, XHCI_TIMER_WATCHDOG, milliseconds,
                        context, contextLength, fire, older, armed, 1);
}

/* Context: work; timer lock released on entry. This changes future arms. */
VOID XhciTimerMuteWatchdog(PXHCI_TIMERS t, ULONG mute)
{
    RDCU_TOKEN token;

    token = HcdTimerLock(t->Host);
    t->WatchdogMute = mute;
    HcdTimerUnlock(t->Host, token);
}
#endif

VOID XhciTimersRun(PXHCI_TIMERS t)
{
    RDCU_TOKEN token;
    XHCI_TIMER *tm;
    XHCI_TIMER_FIRE *fire;
    UCHAR context[XHCI_TIMER_CONTEXT_BYTES];
    ULONG served;
    ULONG done;
    ULONG pick;
    ULONG first;
    ULONG have;
    ULONG earliest;
    ULONG left;
    ULONG now;
    ULONG i;
    ULONG k;

    token = HcdTimerLock(t->Host);
    if (t->Closed) {
        HcdTimerUnlock(t->Host, token);
        return;
    }
    if (t->Running) {
        t->Owed = 1;
        xhciTimerCount(&t->RunsOwed);
        HcdTimerUnlock(t->Host, token);
        return;
    }
    t->Running = 1;
    xhciTimerCount(&t->Runs);
    first = 1;
    do {
        t->Owed = 0;
        served = 0;
        done = 0;
        while (!t->Closed) {
            /* The due timer of the earliest deadline next (section 4.3),
             * the lower index on a tie; each due timer lies less than half
             * the clock's range behind now, so the modular comparison
             * orders them across the wrap. Once each in a pass: one armed
             * again from a callback, even already due, waits for the next
             * pass or run. */
            now = RdcuSvcClockMs();
            tm = NULL;
            pick = 0;
            for (i = 0; i < XHCI_TIMER_COUNT; i++) {
                if ((done & (1UL << i)) != 0 || !t->Timer[i].Armed ||
                    !xhciTimerDue(now, t->Timer[i].Deadline)) {
                    continue;
                }
                if (tm == NULL || (LONG)(t->Timer[i].Deadline - tm->Deadline) < 0) {
                    tm = &t->Timer[i];
                    pick = i;
                }
            }
            if (tm == NULL) {
                break;
            }
            done |= 1UL << pick;
            /* Claimed in one hold: disarmed, its context copied; an arm
             * that comes while it fires arms afresh. Firing until it is
             * back, for a shut that waits it out. */
            xhciTimerLate(t, tm, now - tm->Deadline);
            tm->Armed = 0;
            tm->Claimed = tm->Identity;
            tm->ClaimedDue = tm->Deadline;
            tm->Firing = 1;
            xhciTimerCount(&tm->Fired);
            fire = tm->Fire;
            for (k = 0; k < XHCI_TIMER_CONTEXT_BYTES; k++) {
                context[k] = tm->Context[k];
            }
            HcdTimerUnlock(t->Host, token);
            fire(t->Owner, context);
            token = HcdTimerLock(t->Host);
            tm->Firing = 0;
            served++;
        }
        if (first && served == 0) {
            xhciTimerCount(&t->RunsEmpty);
        }
        first = 0;
    } while (t->Owed && !t->Closed);
    t->Running = 0;
    have = 0;
    earliest = 0;
    if (!t->Closed) {
        now = RdcuSvcClockMs();
        for (i = 0; i < XHCI_TIMER_COUNT; i++) {
            tm = &t->Timer[i];
            if (!tm->Armed) {
                continue;
            }
            left = xhciTimerDue(now, tm->Deadline) ? 0UL : tm->Deadline - now;
            if (!have || left < earliest) {
                earliest = left;
                have = 1;
            }
        }
    }
    HcdTimerUnlock(t->Host, token);
    if (have) {
        RdcuSvcDeferAt((RDCU_HOST *)t->Host, earliest);
    }
}

VOID XhciTimersPublish(PXHCI_TIMERS t, PULONG lateMax, PULONG late)
{
    RDCU_TOKEN token;
    ULONG i;
    ULONG b;

    token = HcdTimerLock(t->Host);
    for (i = 0; i < XHCI_TIMER_COUNT_MAX; i++) {
        lateMax[i] = (i < XHCI_TIMER_COUNT) ? t->Timer[i].LateMax : 0UL;
        for (b = 0; b < XHCI_TIMER_LATE_BINS; b++) {
            late[i * XHCI_TIMER_LATE_BINS + b] =
                (i < XHCI_TIMER_COUNT) ? t->Timer[i].Late[b] : 0UL;
        }
    }
    HcdTimerUnlock(t->Host, token);
}

ULONG XhciTimerRungPublish(XHCI_TIMER_RUNG *rung, const XHCI_TIMER_ARMED *armed,
                           ULONG epoch, ULONG generation, ULONG phase,
                           ULONG attempt)
{
    LONG order;

    if (rung->Valid) {
        if (epoch != rung->Epoch) {
            order = (LONG)(epoch - rung->Epoch);
        } else if (generation != rung->Generation) {
            order = (LONG)(generation - rung->Generation);
        } else if (phase != rung->Phase) {
            order = (phase > rung->Phase) ? 1L : -1L;
        } else if (attempt != rung->Attempt) {
            order = (attempt > rung->Attempt) ? 1L : -1L;
        } else {
            order = (LONG)(armed->Sequence - rung->Sequence);
        }
        if (order <= 0) {
            return 0;
        }
    }
    rung->Epoch = epoch;
    rung->Generation = generation;
    rung->Phase = phase;
    rung->Attempt = attempt;
    rung->Sequence = armed->Sequence;
    rung->Deadline = armed->Deadline;
    rung->Valid = 1;
    return 1;
}

ULONG XhciTimerRungMoving(const XHCI_TIMER_RUNG *rung, ULONG epoch,
                          ULONG generation, ULONG now, ULONG graceMs)
{
    if (!rung->Valid || rung->Epoch != epoch || rung->Generation != generation) {
        return 0;
    }
    return ((LONG)(now - rung->Deadline) <= (LONG)graceMs) ? 1UL : 0UL;
}

ULONG XhciTimerWaitGiveUp(const XHCI_TIMER_RUNG *rung, ULONG epoch,
                          ULONG generation, ULONG now, ULONG bound,
                          ULONG nominalOver, ULONG graceMs)
{
    if ((LONG)(now - bound) >= 0) {
        return 1;
    }
    if (!nominalOver) {
        return 0;
    }
    return XhciTimerRungMoving(rung, epoch, generation, now, graceMs) ? 0UL : 1UL;
}

ULONG XhciTimerWaitSlice(ULONG now, ULONG bound, ULONG sliceMs)
{
    ULONG left;

    if ((LONG)(now - bound) >= 0) {
        return 0;
    }
    left = bound - now;
    return (left < sliceMs) ? left : sliceMs;
}

/* ---- The one delivery ---------------------------------------------- */

VOID XhciDeferOpen(XHCI_DEFER *d)
{
    d->Closed = 0;
    d->Pending = 0;
    d->Running = 0;
    d->Asked = 0;
    d->Due = 0;
    d->InFlight = 0;
}

ULONG XhciDeferAsk(XHCI_DEFER *d, ULONG now, ULONG ms, PULONG delay)
{
    ULONG due;

    if (d->Closed) {
        return XHCI_DEFER_NONE;
    }
    due = now + ms;
    if (d->Running) {
        /* The routine's exit arms for the earliest asked meanwhile. */
        if (!d->Asked || (LONG)(due - d->Due) < 0) {
            d->Asked = 1;
            d->Due = due;
        }
        return XHCI_DEFER_NONE;
    }
    if (d->Pending) {
        if ((LONG)(due - d->Due) < 0) {
            d->Asked = 1;
            d->Due = due;
            return XHCI_DEFER_EARLIER;
        }
        return XHCI_DEFER_NONE;
    }
    d->Pending = 1;
    d->InFlight++;
    d->Due = due;
    /* Keep the requested deadline for ordering. A zero native delay
     * would become an absolute time on Windows. */
    *delay = (ms != 0) ? ms : 1UL;
    return XHCI_DEFER_ARM;
}

ULONG XhciDeferCancelled(XHCI_DEFER *d, ULONG stopped, ULONG now,
                         PULONG delay)
{
    if (!stopped) {
        /* The routine is queued or running and keeps its count; it serves
         * what is due and the core asks again at the run's end. */
        return XHCI_DEFER_NONE;
    }
    if (d->Closed) {
        d->Pending = 0;
        d->Asked = 0;
        d->InFlight--;
        return XHCI_DEFER_NONE;
    }
    /* The timer stopped: armed again, earlier, its count kept. */
    d->Asked = 0;
    *delay = ((LONG)(d->Due - now) > 0) ? d->Due - now : 1UL;
    return XHCI_DEFER_ARM;
}

ULONG XhciDeferEnter(XHCI_DEFER *d)
{
    d->Pending = 0;
    d->Asked = 0;
    if (d->Closed) {
        return 0;
    }
    d->Running = 1;
    return 1;
}

ULONG XhciDeferLeave(XHCI_DEFER *d, ULONG now, PULONG delay, PULONG idle)
{
    d->Running = 0;
    if (!d->Closed && d->Asked) {
        /* This delivery's count passes to the timer armed again. */
        d->Asked = 0;
        d->Pending = 1;
        *delay = ((LONG)(d->Due - now) > 0) ? d->Due - now : 1UL;
        *idle = 0;
        return XHCI_DEFER_ARM;
    }
    d->InFlight--;
    *idle = (d->InFlight == 0) ? 1UL : 0UL;
    return XHCI_DEFER_NONE;
}

ULONG XhciDeferClose(XHCI_DEFER *d, PULONG idle)
{
    d->Closed = 1;
    d->Asked = 0;
    *idle = (d->InFlight == 0) ? 1UL : 0UL;
    return d->Pending ? XHCI_DEFER_CANCEL : XHCI_DEFER_NONE;
}
