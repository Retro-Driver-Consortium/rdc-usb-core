/* rdcvexec.c - the VxD helpers' executor: the lock, the events, the waits, the work
   stack and its states, the one pump with its guard, the time-out's and the global
   event's bodies, the deadlines, and the figures (design record 0035, sections 3.4,
   3.8 and 3.9).

   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

   Source fingerprints for the rdc-usb-windows files as moved:
   src/vxd/rdcuvxd.c
     SHA-256 f63722bc3bb9c5141e5c2597c2599f768ecc04de90d925192f09ee0ef5f8a68e
     Git blob e89bcebeda54e8ac65a7e17f3febf9c128558984
   src/vxd/rdcuos.c
     SHA-256 ccd75071ea26b1e7c923b4a063c758968403997f12b46460c74872be5bdcf198
     Git blob e25fa57b7d6a65d395af3baf7cca99dda2879276

   The record 0035 move from rdc-usb-windows's src/vxd/rdcuvxd.c and rdcuos.c is
   recorded in scripts/arrival/vxdhost-ranges.json with the edits made at that move: the core's
   calls become the host's callbacks, the figures of the period, the pass, the
   budget and the stack the host's, the names rdcv_. Written new from record 0035:
   the pump's guard and owed work, the synchronous entry, the active count, the
   deadline slots and the stop's drain. The service-clock changes under
   record 0115 were written in this repository after the move.

   The shape is rdc-usb-windows's record 0003, section 6.3, and rdc-usb-core record
   0007, sections 4.4 to 4.7, the VxD row: a time-out schedules a global event, and
   the work resumes on its own stack there, never inside the time-out. */
#include "rdcvtime.h"
#include "rdcvheap.h"
#include "rdcvcpu.h"

RDCV_STATS rdcv_stats;
const RDCV_HOST *rdcv_host;

/* ---- the lock (rdc-usb-windows's record 0003, section 6.4) ----

   Every pump is serialized by its guard, and the work never blocks in it. The lock
   also turns interrupts off, so that an interrupt entry, which may run inside the
   event, is excluded too; it returns EFLAGS as they were, and the unlock puts IF
   back. A park is never made with it held (the waits check). */
static u32 lock_depth;
static volatile u32 running;
static u32 set_lock_us, set_if_off_us, heartbeat_us, stop_segment_us, defer_slot_us;
static int lock_measured, service_started;
static RDCV_ELAPSED lock_start;

/* Either IF state and lock state. The live bound may latch a fault. A
   caller already on the admitted unwind can use the reserved stop bound. */
static int span_over(const RDCV_ELAPSED *start, u32 limit)
{
    u32 lower[2], upper[2];
    int result = running ? rdcv_clock_bounds(start, lower, upper) :
                           rdcv_clock_stop_bounds(start, lower, upper);
    return result != RDCV_OK ||
           upper[1] != 0 || upper[0] > limit;
}

/* Any IF, lock or interrupt depth. This fallible host lock admits only live work. */
u32 rdcv_lock(void)
{
    u32 f;
    RDCV_ELAPSED start;
    int measure = !lock_depth && service_started;
    if (rdcv_clock_opted_in() && (!service_started || !running)) return RDCV_LOCK_REFUSED;
    if (measure && rdcv_clock_stamp(&start) != RDCV_OK) return RDCV_LOCK_REFUSED;
    f = cpu_save_cli();
    if (!lock_depth && service_started) {
        u32 limit = set_lock_us < set_if_off_us ? set_lock_us : set_if_off_us;
        if (!measure || !running || rdcv_clock_window(limit) != RDCV_OK) {
            cpu_restore(f);
            return RDCV_LOCK_REFUSED;
        }
        lock_start = start;
        lock_measured = 1;
    }
    lock_depth++;
    if (lock_depth > rdcv_stats.lock_max) rdcv_stats.lock_max = lock_depth;
    return f;
}

/* Any context, on the stack that took the corresponding lock. */
void rdcv_unlock(u32 Irql)
{
    if (Irql == RDCV_LOCK_REFUSED) return;
    if (lock_depth && --lock_depth == 0 && lock_measured) {
        u32 limit = set_lock_us < set_if_off_us ? set_lock_us : set_if_off_us;
        lock_measured = 0;
        /* Leave the qualified dispatch allowance for checking and restoring IF. */
        if (limit <= rdcv_host->boundary_us ||
            span_over(&lock_start, limit - rdcv_host->boundary_us)) rdcv_clock_span_fault();
    }
    cpu_restore(Irql);
}

/* ---- events: a flag ---- */
#define REV(e) ((RDCV_EVENT *)(e))

void rdcv_event_init(RDCV_EVENT *Ev)
{
    REV(Ev)->signaled = 0;
}

void rdcv_event_set(RDCV_EVENT *Ev)
{
    REV(Ev)->signaled = 1;
}

void rdcv_event_reset(RDCV_EVENT *Ev)
{
    REV(Ev)->signaled = 0;
}

int rdcv_signalled(void *ev)
{
    return ev != NULL && REV(ev)->signaled != 0;
}

/* ---- the waits (rdc-usb-core record 0007, sections 4.4 and 4.5) ----

   Before the pump's budget is spent: a step (50 us on VTD's clock) with the inline
   run between steps. After it: park, and return in a later pump. A sleep never ends
   early. Off the work stack (at System_Exit), or with the lock held, nothing may
   park: the wait is served inline, counted and logged once.

   Where the clock cannot be counted on alone (Get_System_Time with interrupts
   off, Windows 3.0, where it moves but loses the timer's periods), the time a wait
   has taken is counted from its steps too, each of which is a stall of at least
   50 us there, of the time-stamp counter's ticks or of port 80h reads at the rate
   taken (rdcvclk.c, question 1302), so that a wait made with the lock held still
   ends; the count is a floor, so the wait never ends early. */
static u32 breach_logged;

/* The time a wait has taken, in milliseconds: the clock's, summed from each read's
   difference with the last and held at 0FFFFFFFFh, so that no length of the u32
   range wraps and no deadline is compared across a wrap; and, apart from it, the
   steps made while the clock stood still, 50 us each, carried in whole
   milliseconds, so that no product in microseconds overflows. The wait has taken
   its length once either reaches it: neither counts time the other counted, so
   neither ends it early. Whether the clock stands is asked at each step, as
   interrupts may come back on inside a wait (the inline run), where a step lasts
   only until the count changes and is not counted.

   On VTD the span is read in VTD's counts (rdcv_clock_read), not in whole
   milliseconds, and turned into milliseconds at VTD's true rate, 1,193,182 counts a
   second (1,193,181.67 rounded up), not at rdcv_ms's 1,193 a millisecond, which is
   short of it. The sum is kept in units of which a count is 500 and a millisecond
   596,591; one of rdcv_ms's milliseconds is 596,500, 91 short. Only the rest below
   a millisecond is carried between reads, so nothing overflows for any length. One
   count, the one in progress at the start, is taken off. On Get_System_Time the
   count is whole milliseconds, in steps of up to 2 by its check (rdcvclk.c), and two
   are taken off as the count first passes them (question 430).

   A count may stand further behind the time while the timer's interrupt is
   requested and not yet served, and catch up when it is served. Each read is
   therefore taken with whether that request stood (rdcv_clock_sample), and the
   interval from a read that found it standing to the next read is not counted:
   whatever the count catches up by is left out with it, and the wait ends later by
   that interval, never earlier (question 940). A wait of 0 ms ends at once.

   A count held back may also stand behind with no request standing, the request
   once served, and catch up at a later interrupt: VTD's count was read so on
   Windows 3.1, a timer period behind after the timer's request had been held off
   past a period, and a period further on 7 ms into a wait. Where the processor's
   time-stamp counter is there (rdcv_tsc_take), each wait therefore also reads it
   from its start, and has taken its length only once the counter too shows it; a
   wait whose clock shows its length first steps or parks on, by what the counter
   still lacks (question 1258). */
#define VTD_UNIT        500             /* units a count */
#define VTD_MS          596591UL        /* units a millisecond of time */
#define VTD_SHORT       91UL            /* what 1,193 counts lack of one */

typedef struct {
    u32 last, frac;             /* the clock at the last read */
    u32 ms;                     /* the whole milliseconds since the start */
    s32 rem;                    /* the units beyond them (VTD) */
    u32 part;                   /* counts still to be taken off (Get_System_Time) */
    u32 stood_ms, stood_us;     /* the steps made while it stood still */
    int held;                   /* the timer's interrupt stood requested at the last read */
    u32 tsc[2], tsc_rem, tsc_ms; /* the counter at the last read, its ticks carried, its ms */
    int tsc_late;               /* the clock showed the length before the counter did */
} SPAN;

static void span_start(SPAN *s)
{
    s->last = rdcv_clock_sample(&s->frac, &s->held);
    s->ms = s->stood_ms = s->stood_us = 0;
    s->rem = rdcv_clock_kind() == RDCV_CLK_SYSTIME ? 0 : -VTD_UNIT;
    s->part = rdcv_clock_kind() == RDCV_CLK_SYSTIME ? 2 : 0;
    s->tsc_rem = s->tsc_ms = 0;
    s->tsc_late = 0;
    if (rdcv_tsc_per_ms() != 0) cpu_tsc(s->tsc);
}

/* whether the counter, where there is one, shows ms since the span's start; read
   only once the clock shows it, and counted once a wait in tsc_held */
static int span_confirmed(SPAN *s, u32 ms)
{
    u32 d;
    if (rdcv_tsc_per_ms() == 0) return 1;
    d = rdcv_tsc_ms(s->tsc, &s->tsc_rem);
    s->tsc_ms = d > 0xFFFFFFFFUL - s->tsc_ms ? 0xFFFFFFFFUL : s->tsc_ms + d;
    if (s->tsc_ms >= ms) return 1;
    if (!s->tsc_late) rdcv_stats.tsc_held++;
    s->tsc_late = 1;
    return 0;
}

static u32 span_read(SPAN *s)
{
    int held, was = s->held;
    u32 frac, now = rdcv_clock_sample(&frac, &held), d = now - s->last, off;
    s->last = now;
    s->held = held;
    if (was) {
        /* the interval began on a count perhaps held back: not counted */
        s->frac = frac;
        d = 0;
    } else if (rdcv_clock_kind() == RDCV_CLK_SYSTIME) {
        /* a count that went back (a period lost while interrupts were off, as
           VTD's count goes back) counted as no time (question 1302) */
        if ((s32)d < 0) d = 0;
        off = d < s->part ? d : s->part;
        s->part -= off;
        d -= off;
    } else {
        s->rem += ((s32)frac - (s32)s->frac) * VTD_UNIT - (s32)(d % VTD_MS * VTD_SHORT);
        s->frac = frac;
        d -= d / VTD_MS * VTD_SHORT;
        if (s->rem < 0) {
            off = ((u32)-s->rem + VTD_MS - 1) / VTD_MS;
            if (off > d) off = d;
            d -= off;
            s->rem += (s32)(off * VTD_MS);
        } else if (s->rem >= (s32)VTD_MS) {
            d += (u32)s->rem / VTD_MS;
            s->rem = (s32)((u32)s->rem % VTD_MS);
        }
    }
    s->ms = d > 0xFFFFFFFFUL - s->ms ? 0xFFFFFFFFUL : s->ms + d;
    return s->ms > s->stood_ms ? s->ms : s->stood_ms;
}

/* a step counted as the clock standing still: where it does (Get_System_Time with
   interrupts off), and on VTD while the timer's interrupt stood requested at the
   last read, whose interval is not counted on the clock. That VTD step is made
   with interrupts off, so that the request is not served inside it and the count
   cannot catch up there, and it sums only the count's forward steps between
   successive reads, so that a count going back (the timer wrapping while its
   interrupt waits) neither counts nor stops it: 61 counts of VTD's, more than 60
   of time, the one in progress at its first read not being whole, so at least
   50 us, the time of a step back left out (questions 940 and 1209). */
#define HELD_STEP_COUNTS    61          /* (50 us * 1,193,182 Hz) rounded up, and one */
static void span_held_step(void)
{
    u32 f = cpu_save_cli(), got = 0, last = vtd_real_time(), now, d;
    while (got < HELD_STEP_COUNTS) {
        now = vtd_real_time();
        d = now - last;
        if ((s32)d > 0) got += d;
        last = now;
    }
    cpu_restore(f);
}

static void span_step(SPAN *s)
{
    int vtd_held = s->held && rdcv_clock_has_vtd();
    int stands = rdcv_clock_stands() || vtd_held;
    if (vtd_held) {
        span_held_step();
    } else {
        rdcv_step();
    }
    if (stands) {
        s->stood_us += 50;
        if (s->stood_us >= 1000) {
            s->stood_us -= 1000;
            if (s->stood_ms != 0xFFFFFFFFUL) s->stood_ms++;
        }
    }
}

/* a park's end, in rdcv_ms's milliseconds: the time left, and with it on VTD what
   they lack of it and one in progress, on Get_System_Time the counts still to be
   taken off; at most 7FFFFFFFh ahead, the most the pump's signed comparison holds;
   a wait resumed before its length has passed parks again */
static u32 span_park_end(const SPAN *s, u32 ms)
{
    u32 left, more = s->part;
    if (s->tsc_late) {
        /* the clock has shown the length; the counter lacks ms - tsc_ms, of which
           the clock's milliseconds, behind or not, give no less than that time
           and the one in progress */
        left = ms - s->tsc_ms;
        if (left > 0x7FFFFFFFUL - 1) left = 0x7FFFFFFFUL - 1;
        return rdcv_ms() + left + 1;
    }
    left = ms - s->ms;
    if (rdcv_clock_kind() != RDCV_CLK_SYSTIME)
        more = left / (VTD_MS - VTD_SHORT) * VTD_SHORT + left % (VTD_MS - VTD_SHORT) * VTD_SHORT / (VTD_MS - VTD_SHORT) + 1;
    if (left > 0x7FFFFFFFUL - more) left = 0x7FFFFFFFUL - more;
    return s->last + left + more;
}

/* Any wait context. Convert the full u32 millisecond request to split us. */
static void wait_target(u32 ms, u32 due[2])
{
    u32 lo = (ms & 0xFFFFUL) * 1000UL;
    u32 hi = (ms >> 16) * 1000UL + (lo >> 16);
    due[0] = (hi << 16) | (lo & 0xFFFFUL);
    due[1] = hi >> 16;
}

/* Any wait context, with a proved lower bound from the original entry. */
static int elapsed_reached(u32 elapsed_lower_us, u32 due_us)
{
    return elapsed_lower_us >= due_us;
}

typedef struct {
    RDCV_ELAPSED stamp;
    u32 credit[2];             /* proved lower bounds of completed intervals */
} WAIT_SPAN;

/* Any IF state, at zero interrupt and lock depth. Keep the requested minimum
   across clock anchors and
   checkpoint before a single reference interval outgrows its proof range. */
static int wait_lower(WAIT_SPAN *span, u32 total[2])
{
    u32 lower[2], upper[2];
    int result = RDCV_ERR_CLOCK;
    if (!rdcv_clock_closing())
        result = rdcv_clock_bounds(&span->stamp, lower, upper);
    if (result != RDCV_OK && rdcv_clock_closing())
        result = rdcv_clock_stop_bounds(&span->stamp, lower, upper);
    if (result != RDCV_OK) return result;
    total[0] = span->credit[0] + lower[0];
    total[1] = span->credit[1] + lower[1] + (total[0] < lower[0]);
    if (lower[1] || lower[0] >= 0x40000000UL) {
        /* The new stamp is at or after the read that earned this credit. */
        result = rdcv_clock_closing() ? rdcv_clock_stop_stamp(&span->stamp) :
                                        rdcv_clock_stamp(&span->stamp);
        if (result != RDCV_OK) return result;
        span->credit[0] = total[0];
        span->credit[1] = total[1];
    }
    return RDCV_OK;
}

/* Any wait context. Compare the complete proved interval to the unchanged due. */
static int wait_minimum(WAIT_SPAN *span, const u32 due[2])
{
    u32 lower[2];
    if (wait_lower(span, lower) != RDCV_OK) return RDCV_WAIT_FAULT;
    return lower[1] > due[1] ||
           (lower[1] == due[1] && elapsed_reached(lower[0], due[0]));
}

#define WAIT_PENDING 3

/* Work stack at zero interrupt and lock depth. Exclude interrupts while
   checking the cancel word, event and clock proof.
   Only a caller identifying a synchronization event consumes its signal. */
static int wait_outcome(WAIT_SPAN *span, const u32 due[2], RDCV_EVENT *ev,
                        const volatile u32 *cancel, int consume)
{
    u32 lo[2], remaining;
    int result;
    u32 f = cpu_save_cli();
    if (cancel && *cancel) result = RDCV_WAIT_CANCELLED;
    else if (rdcv_signalled(ev)) {
        if (consume) rdcv_event_reset(ev);
        result = RDCV_WAIT_SIGNALED;
    } else if (wait_lower(span, lo) != RDCV_OK) result = RDCV_WAIT_FAULT;
    else if (lo[1] > due[1] || (lo[1] == due[1] && elapsed_reached(lo[0], due[0])))
        result = RDCV_WAIT_ELAPSED;
    else {
        remaining = due[0] - lo[0];
        result = WAIT_PENDING;
        if (rdcv_clock_closing() &&
            (due[1] - lo[1] - (due[0] < lo[0]) ||
             rdcv_clock_stop_window(remaining) != RDCV_OK))
            result = RDCV_WAIT_FAULT;
    }
    cpu_restore(f);
    return result;
}

/* Any wait context. Round the park hint up and reprove the minimum at wake.
   Use a short hint when the remaining wait cannot fit one signed comparison. */
static u32 wait_hint(WAIT_SPAN *span, const u32 due[2])
{
    RDCV_ELAPSED now;
    u32 lo[2], remaining, hint = 1;
    if (rdcv_elapsed_read(&now) != RDCV_OK) return rdcv_ms();
    if (wait_lower(span, lo) == RDCV_OK) {
        if (due[1] > lo[1]) hint = 1000;
        else if (due[1] == lo[1] && due[0] > lo[0]) {
            remaining = due[0] - lo[0];
            hint = remaining / 1000 + (remaining % 1000 != 0);
        }
    }
    return now.ClockMs + hint + 1;
}

/* Work stack, unlocked. The cancellation word remains live across the park. */
static void park_wait(u32 not_before, void *ev, const volatile u32 *cancel);

/* Qualified work stack with IF enabled, no lock or interrupt depth.
   The request and its original TSC stamp survive every park. */
int rdcv_wait_ex(RDCV_EVENT *ev, u32 ms, const volatile u32 *cancel, int consume)
{
    WAIT_SPAN span;
    u32 due[2], f;
    int result, parked = 0;
    if (!rdcv_clock_opted_in()) return RDCV_WAIT_FAULT;
    if (!rdcv_on_work_stack() || !rdcv_clock_work_context()) {
        rdcv_clock_fault(RDCV_CLOCK_UNRESERVED);
        return RDCV_WAIT_FAULT;
    }
    f = cpu_save_cli();
    if (cancel && *cancel) result = RDCV_WAIT_CANCELLED;
    else if (rdcv_signalled(ev)) {
        if (consume) rdcv_event_reset(ev);
        result = RDCV_WAIT_SIGNALED;
    } else {
        result = rdcv_clock_closing() ? rdcv_clock_stop_stamp(&span.stamp) :
                                        rdcv_clock_stamp(&span.stamp);
        result = result == RDCV_OK ? WAIT_PENDING : RDCV_WAIT_FAULT;
    }
    cpu_restore(f);
    if (result != WAIT_PENDING) return result;
    span.credit[0] = span.credit[1] = 0;
    wait_target(ms, due);
    for (;;) {
        result = wait_outcome(&span, due, ev, cancel, consume);
        if (result != WAIT_PENDING) return result;
        if (!parked) rdcv_stats.parks++;
        parked = 1;
        park_wait(rdcv_clock_closing() ? 0 : wait_hint(&span, due), ev, cancel);
    }
}

/* Any wait context, on the caller's or work stack. */
static int wait_until(u32 ms, RDCV_EVENT *ev)
{
    int parkable = rdcv_on_work_stack() && lock_depth == 0;
    int parked = 0;
    SPAN s;
    if (!parkable) {
        rdcv_stats.breaches++;
        if (!breach_logged) {
            breach_logged = 1;
            rdcv_log(lock_depth ? "vxd: a wait with the lock held: served inline\n"
                                : "vxd: a wait off the work stack: served inline\n");
        }
    }
    if (rdcv_clock_opted_in()) return rdcv_wait_ex(ev, ms, NULL, 0) == RDCV_WAIT_SIGNALED;
    span_start(&s);
    for (;;) {
        if (ev != NULL && ev->signaled) return 1;
        if (span_read(&s) >= ms && span_confirmed(&s, ms)) break;
        if (parkable && rdcv_budget_spent()) {
            if (!parked) rdcv_stats.parks++;
            parked = 1;
            rdcv_park(span_park_end(&s, ms), ev);
            continue;
        }
        rdcv_inline_poll();
        if (ev != NULL && ev->signaled) return 1;
        rdcv_stats.stalls++;
        span_step(&s);
    }
    if (ev != NULL) {
        /* the deadline passed: one more look, as the NT host has it */
        rdcv_inline_poll();
        return ev->signaled != 0;
    }
    if (parked && s.ms >= ms && s.ms - ms > rdcv_stats.late_max) rdcv_stats.late_max = s.ms - ms;
    return 0;
}

/* Work or inline context as described by wait_until. The legacy void
   entry cannot convey clock fault. Qualified DOS uses rdcv_wait_ex. */
void rdcv_sleep(u32 Ms)
{
    wait_until(Ms, NULL);
}

/* Work or inline context as described by wait_until. The legacy scalar
   entry reports signal only. Qualified DOS uses rdcv_wait_ex and maps a
   clock fault to cancellation. */
int rdcv_wait(RDCV_EVENT *Ev, u32 TimeoutMs)
{
    return wait_until(TimeoutMs, REV(Ev));
}

/* ---- the work stack (rdc-usb-core record 0007, sections 4.4 to 4.6) ----

   The stack is the host's (RDCV_HOST.stack, its size stack_dwords: 16 KB, record
   0007's provisional figure, for RDCUHCD.VXD); the budget, the pass and the period
   are the host's figures. */
#define WORK_FILL           0x5A5A5A5AUL
#define WORK_CANARY         16          /* the bottom 64 bytes, checked at each park and resume */

enum { W_NEW, W_RUNNING, W_PARKED, W_IDLE, W_DEAD };

static struct {
    u32 state;
    u32 sp;                     /* the work side's ESP while parked or idle */
    u32 core_sp;                /* the pump side's ESP while the work runs */
    u32 not_before;             /* the parked wait's end, ms */
    void *ev;                   /* the parked wait's event, or NULL */
    const volatile u32 *cancel; /* the parked wait's caller cancellation */
    u32 call_t0;                /* the fine count at the outermost pump's entry */
    u32 run_t0;                 /* the fine count when the work was last resumed */
    u32 run_max;                /* the longest stretch from a resume to a park or yield */
    u32 starts, resumes, parks, yields, early, passes;
    RDCV_ELAPSED call_start;
    u32 canary_bad;
    u32 last_pass;              /* ms */
} w;

static volatile u32 rdcv_work_wake;
static u32 ready, in_poll, polls, poll_max, last_poll_ms;
static u32 timer_handle, event_handle, events, ev_gap_max, ev_last, if_seen, if_off;
static RDCV_ELAPSED heartbeat_start;
static int heartbeat_seen, slice_active, startup_registering, startup_consumed;
static u32 slice_us, pump_tail_us;
static u32 dma_scrub_tail;
static u32 budget_fine;

/* the pump's guard (section 3.8): one pump at a time; work asked of a nested entry
   is owed; each entry from VMM counted while it touches the helpers' state */
static u32 busy, owed, sync_held, active;

/* the deadlines (section 3.9) */
#define SLOT_OPEN           0           /* no request outstanding */
#define SLOT_PENDING        1           /* a request, due at due */
#define SLOT_CLOSED         2           /* closed: requests refused */
static struct {
    volatile u32 state;
    u32 due;                    /* legacy absolute ms */
    u32 due_count[2];
    u32 minimum[2];             /* relative minimum, split us */
    RDCV_ELAPSED stamp;
    int relative, proved;
} slot[RDCV_DEFER_SLOTS];
static u32 defer_handle, defer_for, defer_dropped;
static int defer_owed;

static void canary(void)
{
    int i;
    for (i = 0; i < WORK_CANARY; i++)
        if (rdcv_host->stack[i] != WORK_FILL) {
            if (!w.canary_bad) rdcv_log("vxd: work: the work stack's bottom was written: overflow\n");
            w.canary_bad++;
            return;
        }
}

int rdcv_on_work_stack(void)
{
    u32 here = cpu_esp();
    return w.state == W_RUNNING && here >= (u32)rdcv_host->stack &&
           here < (u32)(rdcv_host->stack + rdcv_host->stack_dwords);
}

/* Pump/work. Reserve enough budget for the next indivisible admitted step. */
int rdcv_budget_spent(void)
{
    if (rdcv_clock_opted_in()) {
        return !slice_active || span_over(&w.call_start,
             slice_us - rdcv_host->callback_us - rdcv_host->boundary_us);
    }
    return rdcv_fine() - w.call_t0 >= budget_fine;
}

static void run_end(void)
{
    u32 t = rdcv_fine() - w.run_t0;
    if (t > w.run_max) w.run_max = t;
}

/* Unlocked work stack. Return on the same stack in a later pump. */
static void park_wait(u32 not_before, void *ev, const volatile u32 *cancel)
{
    w.not_before = not_before;
    w.ev = ev;
    w.cancel = cancel;
    w.state = W_PARKED;
    w.parks++;
    run_end();
    canary();
    rdcv_switch(&w.sp, w.core_sp);
    canary();
}

/* Unlocked work stack, a park without a caller cancellation word. */
void rdcv_park(u32 not_before, void *ev)
{
    park_wait(not_before, ev, NULL);
}

/* the end of a pass: idle until woken or due */
void rdcv_yield(void)
{
    w.state = W_IDLE;
    w.yields++;
    run_end();
    rdcv_switch(&w.sp, w.core_sp);
}

static void defer_due(void);
/* Caller has interrupts excluded, on the pump stack or in the heartbeat. */
static void defer_arm(void);
/* Pump or standalone inline entry. Acquire/release the common guard. */
static int pump_enter(void);
static void pump_leave(int qualified_slice);

/* Pump with IF enabled, no contract lock, at InterruptDepth zero.
   The caller ends this reservation when the callback returns or parks. */
static int callback_start(RDCV_RESERVATION *reservation)
{
    if (!running || rdcv_budget_spent() ||
        rdcv_reserve_set(RDCV_RESERVE_SYNC, rdcv_host->callback_us, reservation) != RDCV_OK)
        return 0;
    if (!rdcv_budget_spent() && running) return 1;
    rdcv_reserve_end(reservation);
    return 0;
}

/* Inline poll on either stack. Qualified calls require IF enabled and
   zero contract lock and interrupt depth. Off the pump, use a temporary slice. */
void rdcv_inline_poll(void)
{
    int qualified = rdcv_clock_opted_in(), own = qualified && !slice_active, tail = 0;
    RDCV_RESERVATION reservation;
    u32 f;
    if (in_poll || (qualified && (!running || !rdcv_clock_work_context()))) return;
    if (own) {
        f = cpu_save_cli();
        if (!pump_enter()) {
            cpu_restore(f);
            return;
        }
        active++;
        cpu_restore(f);
        slice_active = 1;
        if (rdcv_clock_stamp(&w.call_start) != RDCV_OK) goto release;
        tail = 1;
    }
    if (rdcv_host->inline_poll != NULL && (!qualified || callback_start(&reservation))) {
        in_poll = 1;
        rdcv_host->inline_poll();
        in_poll = 0;
        if (qualified) rdcv_reserve_end(&reservation);
    }
    defer_due();
    if (!own) return;
    if (span_over(&w.call_start, slice_us)) rdcv_clock_span_fault();
release:
    slice_active = 0;
    pump_leave(tail);
    f = cpu_save_cli();
    active--;
    cpu_restore(f);
}

void rdcv_figures(const char *when)
{
    u32 per = rdcv_fine_per_ms();
    rdcv_host->logf(RDCV_LOG_INFO, "vxd: figures %s: events %u, longest gap between events %u ms, events with interrupts "
           "off %u of %u looked at; longest work stretch %u us, longest deferred run %u us\n", when, events,
           ev_gap_max, if_off, if_seen, w.run_max * 1000 / per, poll_max * 1000 / per);
    rdcv_host->logf(RDCV_LOG_INFO, "vxd: figures %s: starts %u, resumes %u, parks %u (waits parked %u), yields %u, "
           "passes %u, events before a park's end %u, deferred runs %u\n", when,
           w.starts, w.resumes, w.parks, rdcv_stats.parks, w.yields, w.passes, w.early, polls);
    rdcv_host->logf(RDCV_LOG_INFO, "vxd: figures %s: inline stall steps %u, latest end %u ms, breaches %u, lock depth %u, "
           "stack bottom written %u, changes %u, devices %u, waits held by the counter %u\n", when, rdcv_stats.stalls,
           rdcv_stats.late_max, rdcv_stats.breaches, rdcv_stats.lock_max, w.canary_bad, rdcv_stats.changes,
           rdcv_stats.devices, rdcv_stats.tsc_held);
    rdcv_host->logf(RDCV_LOG_INFO, "vxd: figures %s: heap %u of %u bytes (peak %u, %u allocations, %u frees), DMA pages %u of %u\n",
           when, rdcv_stats.heap_used, rdcv_stats.heap_size, rdcv_stats.heap_peak, rdcv_stats.allocs, rdcv_stats.frees,
           rdcv_stats.dma_used, rdcv_stats.dma_pages);
}

/* the worker's pass, around the host's body (work_body): its start time and the
   wake cleared; the passes counted */
void rdcv_pass_begin(void)
{
    w.last_pass = rdcv_ms();
    rdcv_work_wake = 0;
}

u32 rdcv_pass_end(void)
{
    return ++w.passes;
}

/* Work stack, IF enabled and no contract lock or interrupt depth.
   A wake cannot revive a worker that has ended. */
void rdcv_work_end(void)
{
    u32 f = cpu_save_cli();
    w.state = W_DEAD;
    rdcv_work_wake = 0;
    cpu_restore(f);
    run_end();
    for (;;) rdcv_switch(&w.sp, w.core_sp);
}

u32 rdcv_worker_state(void)
{
    return w.state;
}

/* Any IF, contract lock or interrupt state. A wake only records work. */
void rdcv_wake(void)
{
    u32 f = cpu_save_cli();
    if (w.state != W_DEAD) rdcv_work_wake = 1;
    cpu_restore(f);
}

void rdcv_deferred_ready(int on)
{
    ready = on != 0;
}

/* the C side of the fresh stack's thunk (rdcvswt.asm, rdcv_work_start): the host's
   body, which never returns */
void __cdecl rdcv_work_entry(void)
{
    rdcv_host->work_body();
}

/* Caller stack, pump guard held, IF enabled for a qualified worker.
   Build the frame rdcv_switch pops, with IF as the pump has it and DF clear. */
static void work_fresh(void)
{
    u32 *p = rdcv_host->stack + rdcv_host->stack_dwords;
    u32 i;
    for (i = 0; i < rdcv_host->stack_dwords; i++) rdcv_host->stack[i] = WORK_FILL;
    *--p = 0;                           /* above the return address: nothing */
    *--p = (u32)rdcv_work_start;
    *--p = 0;                           /* EBP */
    *--p = 0;                           /* EBX */
    *--p = 0;                           /* ESI */
    *--p = 0;                           /* EDI */
    *--p = (cpu_flags() & 0x200) | 2;   /* EFLAGS */
    w.sp = (u32)p;
}

/* Caller stack, pump guard held. Qualified work has a reservation and
   enters with IF enabled at zero interrupt and contract-lock depth. */
static void work_run(void)
{
    if (w.state == W_NEW) {
        work_fresh();
        w.starts++;
    } else {
        w.resumes++;
    }
    w.state = W_RUNNING;
    canary();
    w.run_t0 = rdcv_fine();
    rdcv_switch(&w.core_sp, w.sp);
    /* back on the pump's stack: the work parked, ended its pass, or found nothing */
    canary();
}

/* ---- the time-out and the global event (rdc-usb-windows's record 0003, section 6.3) ---- */

/* IF clear, any interrupt or lock depth. The qualified caller brackets
   the complete exclusion, including registration. */
static void schedule_delivery(void)
{
    if (!running || event_handle) return;
    event_handle = vmm_global_event((void *)thk_event, 0);
    if (service_started && !event_handle) rdcv_clock_fault(RDCV_CLOCK_NO_TIMER_PROOF);
}

/* VMM time-out, any IF state, interrupt depth or lock state. Save flags.
   Clear the consumed handle before any fault can cancel delivery. A refused
   exclusion loses the watchdog, so close through the counted fault path. */
void __cdecl vxd_timer(u32 vm, void *crs)
{
    u32 origin[2], f = cpu_save_cli();
    int measured;
    rdcv_clock_exclusion_origin(origin);
    measured = 0;
    (void)vm;
    (void)crs;
    active++;
    rdcv_clock_entry_begin();
    if (running) {
        timer_handle = 0;
        if (service_started) {
            measured = rdcv_clock_exclusion_admit_from(&f, rdcv_host->boundary_us, origin) == RDCV_OK;
            if (!measured) {
                if (running) rdcv_clock_fault(RDCV_CLOCK_NO_TIMER_PROOF);
                goto leave;
            }
            if (!running) goto leave;
            if (running && heartbeat_seen && span_over(&heartbeat_start, heartbeat_us))
                rdcv_clock_span_fault();
            if (running) rdcv_clock_callout();
            if (running) defer_arm();
        }
        schedule_delivery();
        if (running) {
            timer_handle = vmm_set_timeout(rdcv_host->period_ms, (void *)thk_timer, 0);
            if (service_started && !timer_handle) rdcv_clock_fault(RDCV_CLOCK_NO_TIMER_PROOF);
        }
    } else if (startup_registering) {
        startup_consumed = 1;
        timer_handle = 0;
    }
leave:
    active--;
    if (measured) rdcv_clock_exclusion_end();
    cpu_restore(f);
    rdcv_clock_entry_end();
}

/* VMM one-shot, any IF, interrupt or lock state. Only the pump runs the slot. */
void __cdecl vxd_defer(u32 vm, void *crs)
{
    u32 origin[2], f = cpu_save_cli();
    int measured;
    rdcv_clock_exclusion_origin(origin);
    measured = 0;
    (void)vm;
    (void)crs;
    active++;
    rdcv_clock_entry_begin();
    if (running) {
        defer_handle = 0;
        defer_owed = 1;
        if (service_started) {
            measured = rdcv_clock_exclusion_admit_from(&f, rdcv_host->boundary_us, origin) == RDCV_OK;
            if (!measured || !running) goto leave;
        }
        schedule_delivery();
    }
leave:
    active--;
    if (measured) rdcv_clock_exclusion_end();
    cpu_restore(f);
    rdcv_clock_entry_end();
}

/* Any IF, interrupt or lock state. While closing, mark the requested work owed. */
void rdcv_kick(void)
{
    u32 origin[2], f = cpu_save_cli();
    int measured;
    rdcv_clock_exclusion_origin(origin);
    measured = 0;
    if (running && !event_handle) {
        if (!service_started) schedule_delivery();
        else {
            measured = rdcv_clock_exclusion_admit_from(&f, rdcv_host->boundary_us, origin) == RDCV_OK;
            if (measured && running) schedule_delivery();
        }
    }
    if (!running && rdcv_clock_closing()) owed = 1;
    if (measured) rdcv_clock_exclusion_end();
    cpu_restore(f);
}

/* IF clear. Legacy millisecond deadlines use signed modular ordering. */
static int deadline_reached(u32 now, u32 due)
{
    return (s32)(now - due) >= 0;
}

/* Interrupts excluded, any interrupt or lock depth. Compare TSC counts modulo 2^64. */
static int due_before(const u32 a[2], const u32 b[2])
{
    return ((a[1] - b[1] - (a[0] < b[0])) & 0x80000000UL) != 0;
}

/* Interrupts excluded, including on the stop path, no contract lock.
   Return the remaining minimum in us, or zero when the interval proves it. */
static int defer_remaining(u32 i, int stopping, u32 remaining[2])
{
    u32 lo[2], hi[2];
    int result;
    if (!slot[i].relative || !slot[i].proved) return RDCV_ERR_CLOCK;
    result = stopping ? rdcv_clock_stop_bounds(&slot[i].stamp, lo, hi) :
                        rdcv_clock_bounds(&slot[i].stamp, lo, hi);
    if (result != RDCV_OK) return result;
    if (lo[1] > slot[i].minimum[1] ||
        (lo[1] == slot[i].minimum[1] && elapsed_reached(lo[0], slot[i].minimum[0]))) {
        remaining[0] = remaining[1] = 0;
    } else {
        remaining[0] = slot[i].minimum[0] - lo[0];
        remaining[1] = slot[i].minimum[1] - lo[1] - (slot[i].minimum[0] < lo[0]);
    }
    return RDCV_OK;
}

/* Interrupts excluded, any interrupt or lock depth. Round the VMM timer hint up. */
static u32 defer_delay(const u32 us[2])
{
    u32 q = 0, rem = us[1], bit;
    if (rem >= 500) return 0x7FFFFFFFUL;
    for (bit = 32; bit != 0; bit--) {
        rem = (rem << 1) | ((us[0] >> (bit - 1)) & 1);
        q <<= 1;
        if (rem >= 1000) {
            rem -= 1000;
            q |= 1;
        }
    }
    return q >= 0x7FFFFFFFUL ? 0x7FFFFFFFUL : q + (rem != 0);
}

/* Pump with IF enabled and no contract lock or interrupt depth. Admit a
   qualified scan and its possible dispatch before touching the slot. */
static void defer_due(void)
{
    u32 i, f, now = 0, remaining[2], origin[2];
    int qualified = rdcv_clock_opted_in(), due;
    RDCV_RESERVATION reservation;

    if (in_poll || rdcv_host->defer_run == NULL) return;
    in_poll = 1;
    if (!qualified) now = rdcv_ms();
    for (i = 0; i < RDCV_DEFER_SLOTS && running; i++) {
        if (slot[i].state != SLOT_PENDING) continue;
        if (qualified && rdcv_budget_spent()) break;
        f = cpu_save_cli();
        rdcv_clock_exclusion_origin(origin);
        if (!qualified) {
            due = slot[i].state == SLOT_PENDING && deadline_reached(now, slot[i].due);
            if (due) {
                slot[i].state = SLOT_OPEN;
                defer_owed = 1;
            }
            cpu_restore(f);
            if (due) rdcv_host->defer_run(i);
            continue;
        }
        /* A deadline slot does not identify an Inventory Controller. */
        if (rdcv_clock_scan_begin_from(&f, RDCV_RESERVE_SYNC, rdcv_host->callback_us,
                                       NULL, origin) != RDCV_OK) {
            cpu_restore(f);
            break;
        }
        due = slot[i].state == SLOT_PENDING &&
              defer_remaining(i, 0, remaining) == RDCV_OK && !remaining[0] && !remaining[1] &&
              !rdcv_budget_spent() && running;
        reservation.Slot = 0;
        if (due) {
            rdcv_clock_scan_reserve(RDCV_RESERVE_SYNC, rdcv_host->callback_us, &reservation);
            slot[i].state = SLOT_OPEN;
            defer_owed = 1;
        }
        if (rdcv_clock_exclusion_end() != RDCV_OK && due) {
            slot[i].state = SLOT_PENDING;
            due = 0;
        }
        cpu_restore(f);
        if (due) rdcv_host->defer_run(i);
        if (reservation.Slot) rdcv_reserve_end(&reservation);
    }
    in_poll = 0;
}

/* IF clear on the pump caller's stack or in the heartbeat callback.
   Pump callers have zero interrupt and lock depth. Arming is serialized
   with recording and with the closing latch. The enclosing tail includes
   one scan, at most one interval bound and hint conversion per slot, and
   timeout replacement. The complete tail is charged to BoundaryUs. */
static void defer_arm(void)
{
    u32 i, now, best = 0, have = 0, delay, remaining[2];
    if (!running) return;
    if (service_started) {
        if (!defer_owed) return;
        defer_owed = 0;
        for (i = 0; i < RDCV_DEFER_SLOTS && running; i++) {
            if (slot[i].state != SLOT_PENDING || defer_remaining(i, 0, remaining) != RDCV_OK)
                continue;
            delay = defer_delay(remaining);
            if (!have || delay < best) best = delay;
            have = 1;
        }
        if (!running) return;
        if (defer_handle) vmm_cancel_timeout(defer_handle);
        defer_handle = 0;
        if (have) {
            /* A due slot can still be owed when this pass ran out of budget. */
            defer_handle = vmm_set_timeout(best ? best : 1, (void *)thk_defer, 0);
            if (!defer_handle) rdcv_clock_fault(RDCV_CLOCK_NO_TIMER_PROOF);
        }
        return;
    }
    for (i = 0; i < RDCV_DEFER_SLOTS; i++)
        if (slot[i].state == SLOT_PENDING && (!have || (s32)(slot[i].due - best) < 0)) {
            best = slot[i].due;
            have = 1;
        }
    if (!have) {
        if (defer_handle) vmm_cancel_timeout(defer_handle);
        defer_handle = 0;
    } else if (!defer_handle || defer_for != best) {
        if (defer_handle) vmm_cancel_timeout(defer_handle);
        defer_handle = 0;
        now = rdcv_ms();
        if (deadline_reached(now, best)) schedule_delivery();
        else {
            /* the time-out fires no sooner than best - now milliseconds after a
               time no earlier than now, so the run is never early */
            defer_for = best;
            defer_handle = vmm_set_timeout(best - now, (void *)thk_defer, 0);
        }
    }
}

/* Any IF, interrupt or contract lock state. Record under saved flags;
   the pump tail and heartbeat own delivery registration. */
void rdcv_defer_record(u32 i, u32 ms)
{
    RDCV_ELAPSED stamp;
    u32 f, count[2];
    int proved, status;
    rdcv_clock_entry_begin();
    f = cpu_save_cli();
    if (rdcv_clock_opted_in() && i < RDCV_DEFER_SLOTS) {
        if (slot[i].state == SLOT_CLOSED) defer_dropped++;
        else if (slot[i].state != SLOT_PENDING || !slot[i].relative || slot[i].proved) {
            if (rdcv_clock_closing()) {
                status = rdcv_clock_stop_stamp(&stamp);
            } else {
                status = rdcv_clock_stamp(&stamp);
                /* The live stamp can latch closing at the reserve threshold. */
                if (status == RDCV_ERR_CLOCK && rdcv_clock_closing())
                    status = rdcv_clock_stop_stamp(&stamp);
            }
            proved = status == RDCV_OK &&
                     rdcv_clock_deadline(&stamp, ms, count) == RDCV_OK;
            if (slot[i].state != SLOT_PENDING || !slot[i].relative ||
                (proved && due_before(count, slot[i].due_count))) {
                slot[i].state = SLOT_PENDING;
                slot[i].relative = 1;
                slot[i].proved = proved;
                if (proved) {
                    slot[i].stamp = stamp;
                    slot[i].due_count[0] = count[0];
                    slot[i].due_count[1] = count[1];
                    wait_target(ms, slot[i].minimum);
                }
                defer_owed = 1;
            }
        }
    }
    cpu_restore(f);
    rdcv_clock_entry_end();
}

/* Stop caller, IF enabled, no lock or interrupt depth. Guard is shared
   with live delivery and held until the caller leaves the stop entry. */
static int stop_enter(void)
{
    int result = RDCV_OK;
    int work_context = rdcv_clock_work_context();
    u32 f = cpu_save_cli();
    if (busy) result = RDCV_ERR_BUSY;
    else if (!work_context || !rdcv_clock_closing()) result = RDCV_ERR_STATE;
    else {
        busy = 1;
        active++;
    }
    cpu_restore(f);
    return result;
}

/* Stop caller, guard held, IF enabled, no lock or interrupt depth. */
static int stop_leave(int result)
{
    u32 f = cpu_save_cli();
    active--;
    busy = 0;
    cpu_restore(f);
    return result;
}

/* Stop caller with guard held, any IF, no contract lock or interrupt depth. */
static int stop_scan_charge(const RDCV_ELAPSED *start, u32 allowance, u32 *budget)
{
    u32 lower[2], upper[2];
    if (rdcv_clock_stop_bounds(start, lower, upper) != RDCV_OK || upper[1])
        return RDCV_ERR_CLOCK;
    if (upper[0] > allowance) allowance = upper[0];
    if (allowance > *budget) return RDCV_ERR_CLOCK;
    *budget -= allowance;
    return RDCV_OK;
}

/* Stop caller, guard held, IF enabled, no lock or interrupt depth. */
static int stop_defer(u32 budget_us)
{
    u32 i, f, us[2], origin[2], allowance, retry_budget;
    const u32 boundary = rdcv_host->boundary_us;
    const u32 charge = rdcv_host->callback_us + boundary;
    int eligible, attempted, admitted, fallback, due, result, dispatch, runs = 0;
    RDCV_RESERVATION reservation;
    RDCV_ELAPSED start;

    if (rdcv_host->defer_run == NULL) return 0;
    for (i = 0; i < RDCV_DEFER_SLOTS && budget_us >= defer_slot_us; i++) {
        f = cpu_save_cli();
        rdcv_clock_exclusion_origin(origin);
        if (rdcv_clock_stop_stamp(&start) != RDCV_OK) {
            cpu_restore(f);
            return runs ? runs : RDCV_ERR_CLOCK;
        }
        eligible = slot[i].state == SLOT_PENDING && slot[i].relative &&
                   slot[i].proved && budget_us >= charge;
        attempted = eligible && rdcv_clock_stop_window(charge) == RDCV_OK;
        /* The closing scan also admits the largest inventory allowance. */
        admitted = attempted &&
            rdcv_clock_stop_scan_begin_from(&f, rdcv_host->callback_us, origin,
                                            budget_us - charge, &fallback) == RDCV_OK;
        /* Keep the original CLI edge for bookkeeping in the same exclusion.
           Charge the failed joint attempt against the caller's wall budget. */
        if (attempted && !admitted) {
            if (!fallback ||
                stop_scan_charge(&start, defer_slot_us, &budget_us) != RDCV_OK ||
                budget_us < defer_slot_us ||
                rdcv_clock_stop_stamp(&start) != RDCV_OK) {
                cpu_restore(f);
                return runs ? runs : RDCV_ERR_CLOCK;
            }
        }
        if (!admitted) {
            retry_budget = !attempted && budget_us > boundary ? budget_us - boundary : 0;
            result = rdcv_clock_stop_exclusion_admit_from(&f, boundary, origin, retry_budget);
            if (result == RDCV_OK && rdcv_clock_stop_window(defer_slot_us) != RDCV_OK) {
                rdcv_clock_exclusion_end();
                result = RDCV_ERR_CLOCK;
            }
            if (result != RDCV_OK) {
                cpu_restore(f);
                return runs ? runs : RDCV_ERR_CLOCK;
            }
        }
        due = slot[i].state == SLOT_PENDING && slot[i].relative &&
              defer_remaining(i, 1, us) == RDCV_OK && !us[0] && !us[1];
        allowance = due && admitted ? boundary : defer_slot_us;
        result = stop_scan_charge(&start, allowance, &budget_us);
        dispatch = 0;
        if (result == RDCV_OK && due && admitted && budget_us >= rdcv_host->callback_us) {
            result = rdcv_clock_stop_window(rdcv_host->callback_us);
            if (result == RDCV_OK) {
                rdcv_clock_scan_reserve(RDCV_RESERVE_STOP, rdcv_host->callback_us, &reservation);
                slot[i].state = SLOT_OPEN;
                budget_us -= rdcv_host->callback_us;
                dispatch = 1;
            }
        }
        if (rdcv_clock_exclusion_end() != RDCV_OK) {
            if (dispatch) slot[i].state = SLOT_PENDING;
            result = RDCV_ERR_CLOCK;
        }
        cpu_restore(f);
        if (dispatch) {
            if (result == RDCV_OK) {
                rdcv_host->defer_run(i);
                runs++;
            }
            rdcv_reserve_end(&reservation);
        }
        if (result != RDCV_OK || (due && !admitted && eligible))
            return runs ? runs : RDCV_ERR_CLOCK;
        if (due && !dispatch) break;
    }
    return runs;
}

/* While closing, IF enabled, InterruptDepth zero, no lock, outside the pump. */
int rdcv_defer_service(u32 budget_us)
{
    int result = stop_enter();
    if (result != RDCV_OK) return result;
    return stop_leave(stop_defer(budget_us));
}

/* While closing, IF enabled, InterruptDepth zero, no lock, outside the pump. */
int rdcv_stop_unwind(void)
{
    u32 budget_us = 0xFFFFFFFFUL;
    int result = stop_enter();
    RDCV_RESERVATION reservation;
    if (result != RDCV_OK) return result;
    if (w.state == W_PARKED || ((w.state == W_IDLE || w.state == W_NEW) && rdcv_work_wake)) {
        if (rdcv_reserve_stop_set(stop_segment_us, &budget_us, &reservation) != RDCV_OK)
            return stop_leave(RDCV_ERR_CLOCK);
        work_run();
        rdcv_reserve_end(&reservation);
    }
    if (w.state != W_DEAD && (w.state == W_PARKED || rdcv_work_wake))
        result = RDCV_ERR_ACTIVE;
    return stop_leave(result);
}

/* While closing, IF enabled, InterruptDepth zero, no lock, outside the pump. */
int rdcv_stop_pump(u32 budget_us)
{
    u32 charge;
    int result = stop_enter();
    int ran = 0;
    RDCV_RESERVATION reservation;
    if (result != RDCV_OK) return result;
    charge = rdcv_host->callback_us + rdcv_host->boundary_us;
    if (budget_us < charge ||
        rdcv_reserve_stop_set(rdcv_host->callback_us, &budget_us, &reservation) != RDCV_OK)
        return stop_leave(RDCV_ERR_CLOCK);
    if (ready && rdcv_host->deferred != NULL) {
        rdcv_host->deferred();
        ran = 1;
        budget_us -= charge;
    }
    rdcv_reserve_end(&reservation);
    result = stop_defer(budget_us);
    return stop_leave(ran && result == RDCV_ERR_CLOCK ? 0 : result);
}

/* Any IF, interrupt or lock state. Legacy hosts use absolute deadlines. */
int rdcv_defer_at(u32 s, u32 ms)
{
    u32 f;
    int r;
    if (s >= RDCV_DEFER_SLOTS) return -1;
    f = cpu_save_cli();
    if (slot[s].state == SLOT_CLOSED || rdcv_clock_opted_in()) r = -1;
    else if (slot[s].state == SLOT_PENDING && (s32)(ms - slot[s].due) >= 0) r = 0;
    else {
        slot[s].state = SLOT_PENDING;
        slot[s].due = ms;
        slot[s].relative = 0;
        defer_owed = 1;
        r = 1;
        /* outside a pump, a pump is asked for, whose end arms the time-out; inside
           one, its own end does */
        if (!busy) schedule_delivery();
    }
    cpu_restore(f);
    return r;
}

/* Any IF, interrupt or lock state, including stop. */
void rdcv_defer_close(u32 s)
{
    u32 f;
    if (s >= RDCV_DEFER_SLOTS) return;
    f = cpu_save_cli();
    slot[s].state = SLOT_CLOSED;
    defer_owed = 1;
    cpu_restore(f);
}

/* ---- the pump (section 3.8) ---- */

/* Pump with IF enabled and no contract lock or interrupt depth. Run
   deferred work at most once a millisecond, then deadlines and the worker. */
static void pump_work(u32 now)
{
    u32 t;
    int qualified = rdcv_clock_opted_in();
    RDCV_RESERVATION reservation;
    if (ready && now != last_poll_ms && (!qualified || callback_start(&reservation))) {
        last_poll_ms = now;
        in_poll = 1;
        t = rdcv_fine();
        rdcv_host->deferred();
        t = rdcv_fine() - t;
        in_poll = 0;
        polls++;
        if (t > poll_max) poll_max = t;
        if (qualified) rdcv_reserve_end(&reservation);
    }
    defer_due();
    if (w.state == W_PARKED && (s32)(now - w.not_before) < 0 &&
        !rdcv_signalled(w.ev) && !(w.cancel && *w.cancel)) {
        w.early++;
        return;
    }
    if (w.state != W_NEW && w.state != W_PARKED &&
        !(w.state == W_IDLE &&
          (rdcv_work_wake || (s32)(rdcv_ms() - w.last_pass - rdcv_host->pass_ms) >= 0)))
        return;
    if (qualified && !callback_start(&reservation)) return;
    work_run();
    if (qualified) rdcv_reserve_end(&reservation);
}

/* Clock closing latch or stop, with IF clear at any interrupt/lock depth. */
void rdcv_close_delivery(void)
{
    running = 0;
    if (timer_handle) vmm_cancel_timeout(timer_handle);
    if (defer_handle) vmm_cancel_timeout(defer_handle);
    if (event_handle) vmm_cancel_event(event_handle);
    timer_handle = event_handle = defer_handle = 0;
}

/* Pump caller stack, guard held. Qualified entry requires IF enabled and
   no contract lock or interrupt depth. The tail remains part of the slice. */
static int pump_pass(int (*done)(void *ctx), void *ctx, int *complete,
                     const RDCV_ELAPSED *entry)
{
    u32 now, f;
    RDCV_RESERVATION reservation;
    int qualified = rdcv_clock_opted_in();
    dma_scrub_tail = 0;
    events++;
    if (if_seen < 1000) {
        if_seen++;
        if (!(cpu_flags() & 0x200)) if_off++;
    }
    if (qualified) {
        if (!rdcv_clock_work_context()) {
            rdcv_clock_span_fault();
            return 0;
        }
        if (entry != NULL) w.call_start = *entry;
        else if (rdcv_clock_stamp(&w.call_start) != RDCV_OK) goto fault;
        if (heartbeat_seen && span_over(&heartbeat_start, heartbeat_us)) {
            rdcv_clock_span_fault();
            goto fault;
        }
        f = cpu_save_cli();
        heartbeat_start = w.call_start;
        heartbeat_seen = 1;
        cpu_restore(f);
        slice_active = 1;
        if (rdcv_clock_check_live() != RDCV_OK ||
            rdcv_clock_window(rdcv_host->boundary_us) != RDCV_OK) goto fault;
        if (span_over(&w.call_start, rdcv_host->boundary_us)) {
            rdcv_clock_span_fault();
            goto fault;
        }
    }
    w.call_t0 = rdcv_fine();
    now = rdcv_ms();
    if (events > 1 && now - ev_last > ev_gap_max) ev_gap_max = now - ev_last;
    ev_last = now;
    pump_work(now);
    while (owed && running && !rdcv_budget_spent()) {
        if (qualified && rdcv_clock_window(rdcv_host->boundary_us) != RDCV_OK) break;
        owed = 0;
        pump_work(rdcv_ms());
    }
    if (done != NULL && (!qualified || callback_start(&reservation))) {
        *complete = done(ctx);
        if (qualified) rdcv_reserve_end(&reservation);
    }
    if (qualified && rdcv_clock_window(rdcv_host->boundary_us) != RDCV_OK) goto fault;
    if (rdcv_host->after_event != NULL) {
        if (!qualified) rdcv_host->after_event();
        else {
            u32 need = rdcv_host->boundary_us + pump_tail_us;
            if (need <= slice_us && !span_over(&w.call_start, slice_us - need)) {
                if (rdcv_reserve_set(RDCV_RESERVE_SYNC, rdcv_host->boundary_us,
                                     &reservation) != RDCV_OK) {
                    rdcv_clock_span_fault();
                    goto fault;
                }
                if (!span_over(&w.call_start, slice_us - need) && running)
                    rdcv_host->after_event();
                rdcv_reserve_end(&reservation);
                if (!running) goto fault;
            }
        }
    }
    if (qualified && running && rdcv_dma_needs_scrub() &&
        pump_tail_us <= slice_us && !span_over(&w.call_start, slice_us - pump_tail_us)) {
        rdcv_dma_scrub_tail(&dma_scrub_tail);
        if (!running) goto fault;
    }
    if (qualified && span_over(&w.call_start, slice_us)) {
        rdcv_clock_span_fault();
        goto fault;
    }
    slice_active = 0;
    return qualified;

fault:
    slice_active = 0;
    return 0;
}

/* the guard taken with interrupts off, or the work owed to the pump that holds it */
static int pump_enter(void)
{
    u32 f = cpu_save_cli();
    if (!running) {
        cpu_restore(f);
        return 0;
    }
    if (busy) {
        owed = 1;
        cpu_restore(f);
        return 0;
    }
    busy = 1;
    cpu_restore(f);
    return 1;
}

/* IF clear on the caller stack with the pump guard held. No lock or
   interrupt depth on the qualified path. Keep arming in the slice. */
static void pump_tail(int qualified_slice)
{
    if (service_started && running) {
        u32 remaining_tail = pump_tail_us;
        remaining_tail -= dma_scrub_tail;
        if (qualified_slice && running &&
            (span_over(&w.call_start, slice_us - remaining_tail) ||
             rdcv_clock_window(rdcv_host->boundary_us) != RDCV_OK))
            rdcv_clock_span_fault();
        defer_arm();
        if (owed) schedule_delivery();
        if (qualified_slice && running && span_over(&w.call_start, slice_us))
            rdcv_clock_span_fault();
    } else {
        defer_arm();
        if (owed) schedule_delivery();
    }
}

/* Caller stack, guard held, no lock or interrupt depth when qualified. */
static void pump_leave(int qualified_slice)
{
    u32 f, origin[2];
    int measured = 0;
    rdcv_clock_entry_begin();
    f = cpu_save_cli();
    rdcv_clock_exclusion_origin(origin);
    if (service_started && running)
        measured = rdcv_clock_exclusion_admit_from(&f, rdcv_host->boundary_us, origin) == RDCV_OK;
    if (!service_started || measured) pump_tail(qualified_slice);
    owed = 0;
    busy = dma_scrub_tail = 0;
    if (measured) rdcv_clock_exclusion_end();
    cpu_restore(f);
    rdcv_clock_entry_end();
}

/* Global event on the caller stack. Qualified work requires IF enabled,
   with no contract lock or interrupt depth. A nested event marks work owed. */
void __cdecl vxd_event(u32 vm, void *crs)
{
    u32 f;
    RDCV_ELAPSED entry;
    const RDCV_ELAPSED *start = NULL;
    int work_context = rdcv_clock_work_context();
    (void)vm;
    (void)crs;
    f = cpu_save_cli();
    active++;
    rdcv_clock_entry_begin();
    if (running) event_handle = 0;
    if (service_started && running && !busy) {
        if (!work_context) rdcv_clock_span_fault();
        else if (rdcv_clock_stamp(&entry) == RDCV_OK) start = &entry;
    }
    cpu_restore(f);
    if (work_context && pump_enter()) pump_leave(pump_pass(NULL, NULL, NULL, start));
    f = cpu_save_cli();
    active--;
    cpu_restore(f);
    rdcv_clock_entry_end();
}

/* Qualified IF-enabled host entry, no contract lock or interrupt depth. Owns the pump
   guard and an active reference until rdcv_pump_until or rdcv_sync_end.
   The host pairs a SYNC reservation around each direct core call. */
int rdcv_sync_begin(void)
{
    int work_context = rdcv_clock_work_context();
    u32 f = cpu_save_cli();
    if (!running || busy || (rdcv_clock_opted_in() &&
        (!work_context ||
         rdcv_clock_window(rdcv_host->callback_us + rdcv_host->boundary_us) != RDCV_OK))) {
        cpu_restore(f);
        return RDCV_ERR_BUSY;
    }
    busy = 1;
    sync_held = 1;
    active++;
    cpu_restore(f);
    return RDCV_OK;
}

/* Synchronous caller stack, IF clear, no lock or interrupt depth. */
static int sync_release(void)
{
    if (!sync_held || rdcv_sync_reserved()) return RDCV_ERR_STATE;
    owed = 0;
    busy = 0;
    sync_held = 0;
    active--;
    return RDCV_OK;
}

/* Synchronous caller context, IF enabled, no lock or interrupt depth.
   Release ownership without dispatching any work. */
int rdcv_sync_end(void)
{
    u32 f;
    int result;

    if (!rdcv_clock_work_context()) return RDCV_ERR_STATE;
    f = cpu_save_cli();
    result = sync_release();
    cpu_restore(f);
    return result;
}

/* Synchronous caller stack with the guard from rdcv_sync_begin. Qualified
   entry requires IF enabled and no contract lock or interrupt depth. */
int rdcv_pump_until(int (*done)(void *ctx), void (*expire)(void *ctx), void *ctx, u32 ms)
{
    u32 f, origin[2], excluded;
    int r, qualified, complete, tail, measured, retry;
    SPAN s;
    WAIT_SPAN span;
    RDCV_RESERVATION reservation;
    u32 due[2];
    if (!sync_held || rdcv_sync_reserved() || !rdcv_clock_work_context())
        return RDCV_ERR_STATE;
    qualified = rdcv_clock_opted_in();
    if (qualified) {
        if (!running) {
            r = RDCV_ERR_STATE;
            goto release;
        }
        wait_target(ms, due);
        span.credit[0] = span.credit[1] = 0;
        if (rdcv_clock_stamp(&span.stamp) != RDCV_OK) goto cancelled;
    } else span_start(&s);
    for (;;) {
        complete = 0;
        tail = pump_pass(qualified ? done : NULL, ctx, &complete, NULL);
        if (qualified) {
            retry = 0;
            for (;;) {
                rdcv_clock_entry_begin();
                f = cpu_save_cli();
                rdcv_clock_exclusion_origin(origin);
                /* The synchronous gap check owns the retry and latches
                   exhaustion before it restores IF. */
                excluded = 0;
                measured = running &&
                    rdcv_clock_exclusion_admit_from(&excluded, rdcv_host->boundary_us,
                                                   origin) == RDCV_OK;
                if (measured) {
                    pump_tail(tail);
                    rdcv_clock_exclusion_end();
                }
                cpu_restore(f);
                rdcv_clock_entry_end();
                if (!running) goto cancelled;
                if (measured) break;
                if (retry || rdcv_clock_gap() != RDCV_OK) goto cancelled;
                retry = 1;
            }
        }
        if (!qualified) complete = done(ctx);
        if (complete) {
            r = 1;
            break;
        }
        if (!running) {
            if (qualified) goto cancelled;
            goto expired;
        }
        if (qualified) {
            r = wait_minimum(&span, due);
            if (r == RDCV_WAIT_FAULT) goto cancelled;
            /* The admitted tail needs an IRQ0 opportunity even when
               the request minimum is already proved. */
            if (rdcv_clock_gap() != RDCV_OK || !running) goto cancelled;
            if (r) goto expired;
            r = wait_minimum(&span, due);
            if (r == RDCV_WAIT_FAULT) goto cancelled;
            if (r) goto expired;
        } else {
            if (span_read(&s) >= ms && span_confirmed(&s, ms)) goto expired;
            span_step(&s);
        }
    }
    goto release;

expired:
    /* A live expiry cancels before releasing the guard. Once closing,
       the host's stop owns cancellation. */
    if (expire != NULL) {
        if (!qualified) expire(ctx);
        else if (running &&
                 rdcv_reserve_set(RDCV_RESERVE_SYNC, rdcv_host->callback_us, &reservation) == RDCV_OK) {
            expire(ctx);
            rdcv_reserve_end(&reservation);
        }
    }
cancelled:
    r = 0;
release:
    f = cpu_save_cli();
    if (!qualified) pump_tail(0);
    (void)sync_release();
    cpu_restore(f);
    return r;
}

/* ---- the start and the stop (rdcvvmm.c calls these) ---- */

/* Serialized host control after all delivery has stopped, no lock or IRQ depth. */
void rdcv_exec_init(const RDCV_HOST *host)
{
    u32 i;
    rdcv_host = host;
    w.state = W_NEW;
    rdcv_work_wake = 0;
    service_started = 0;
    ready = owed = 0;
    last_poll_ms = 0;
    defer_owed = 0;
    for (i = 0; i < RDCV_DEFER_SLOTS; i++) slot[i].state = SLOT_OPEN;
}

/* Startup control before timer registration, no lock or interrupt depth.
   The qualified period is PIT reload over PeriodDen Hz. */
static u32 heartbeat_limit(const RDCV_CLOCK_LIMITS *limits)
{
    u32 period = limits->PeriodNum * 2000UL;
    return 10000UL + (period / limits->PeriodDen) * 1000UL +
                     (period % limits->PeriodDen) * 1000UL / limits->PeriodDen;
}

/* Serialized qualified setup, IRQ depth zero and no contract lock. */
static int startup_config(const RDCV_CLOCK_LIMITS *limits, u32 slice_us, u32 heartbeat_us)
{
    u32 period_ms = rdcv_host->period_ms;
    if (!limits->ArmSetupUs || !rdcv_host->callback_us || !rdcv_host->boundary_us ||
        rdcv_host->callback_us != limits->CallbackUs ||
        rdcv_host->boundary_us != limits->BoundaryUs ||
        rdcv_host->callback_us >= slice_us ||
        rdcv_host->boundary_us >= slice_us - rdcv_host->callback_us ||
        rdcv_host->boundary_us >= limits->SetLockUs ||
        rdcv_host->boundary_us >= limits->SetIfOffUs ||
        !period_ms || period_ms > heartbeat_us / 1000 ||
        heartbeat_us - period_ms * 1000UL < slice_us ||
        limits->StopReserveUs <= slice_us ||
        period_ms > (limits->StopReserveUs - slice_us) / 1000) return 0;
    return (!limits->DetectUs ||
            (limits->DetectUs > limits->TimeoutLateUs &&
             limits->DetectUs - limits->TimeoutLateUs == period_ms * 1000UL));
}

/* Qualified setup, IF enabled before mappings or excluded at timer setup,
   with no contract lock or interrupt depth. Charge the first delivery. */
int rdcv_startup_window(u32 mappings, int register_timer)
{
    RDCV_CLOCK_LIMITS limits;
    u32 span, steps[5], i, dispatch = 0, limit;
    limits.Version = RDCV_CLOCK_VERSION;
    limits.Size = sizeof(limits);
    if (rdcv_clock_get_limits(&limits) != RDCV_OK || !limits.PeriodDen) return RDCV_ERR_CLOCK;
    limit = heartbeat_limit(&limits);
    if (!startup_config(&limits, rdcv_host->budget_ms >= 2 ? 2000 :
                        rdcv_host->budget_ms * 1000UL, limit)) return RDCV_ERR_CLOCK;
    if (mappings && (!limits.MapUs || mappings > 0xFFFFFFFFUL / limits.MapUs))
        return RDCV_ERR_CLOCK;
    span = mappings * limits.MapUs;
    steps[0] = register_timer ? limits.ArmSetupUs : 0;
    steps[1] = limits.DetectUs;
    steps[2] = limits.DispatchUs;
    steps[3] = rdcv_host->callback_us;
    steps[4] = rdcv_host->boundary_us;
    for (i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
        if (steps[i] > 0xFFFFFFFFUL - span) return RDCV_ERR_CLOCK;
        span += steps[i];
        if (i < 3) {
            if (steps[i] > limit - dispatch) return RDCV_ERR_CLOCK;
            dispatch += steps[i];
        }
    }
    return rdcv_clock_window(span);
}

/* Serialized arm, no lock or interrupt depth. Production callers keep IF
   excluded through publication of the host's armed state and generation. */
int rdcv_exec_arm(void)
{
    u32 f;
    int qualified = rdcv_clock_opted_in(), attempt;
    RDCV_CLOCK_LIMITS limits;
    heartbeat_seen = lock_measured = 0;
    limits.Version = RDCV_CLOCK_VERSION;
    limits.Size = sizeof(limits);
    if (qualified) {
        if (rdcv_clock_get_limits(&limits) != RDCV_OK || !limits.PeriodDen ||
            (limits.Status.State != RDCV_CLOCK_LIVE &&
             limits.Status.State != RDCV_CLOCK_BRIDGING)) return RDCV_ERR_CLOCK;
        set_lock_us = limits.SetLockUs;
        set_if_off_us = limits.SetIfOffUs;
        stop_segment_us = limits.StopSegmentUs;
        defer_slot_us = limits.TailSlotUs;
        pump_tail_us = limits.BoundaryUs;
        if (limits.PumpTailUs && limits.PumpTailUs < pump_tail_us) pump_tail_us = limits.PumpTailUs;
        heartbeat_us = heartbeat_limit(&limits);
        slice_us = rdcv_host->budget_ms >= 2 ? 2000 : rdcv_host->budget_ms * 1000UL;
        if (rdcv_clock_stamp(&heartbeat_start) != RDCV_OK) return RDCV_ERR_CLOCK;
        heartbeat_seen = 1;
    }
    budget_fine = rdcv_host->budget_ms * rdcv_fine_per_ms();
    f = cpu_save_cli();
    if (qualified) {
        for (attempt = 0; attempt < 2; attempt++) {
            if (rdcv_startup_window(0, 1) != RDCV_OK) break;
            startup_registering = 1;
            startup_consumed = 0;
            if (rdcv_clock_exclusion_try_begin(rdcv_host->boundary_us) != RDCV_OK) {
                startup_registering = 0;
                break;
            }
            timer_handle = vmm_set_timeout(rdcv_host->period_ms, (void *)thk_timer, 0);
            rdcv_clock_exclusion_end();
            if (startup_consumed) timer_handle = 0;
            if (timer_handle && rdcv_clock_stamp(&heartbeat_start) == RDCV_OK &&
                rdcv_startup_window(0, 0) == RDCV_OK && !startup_consumed) {
                startup_registering = 0;
                break;
            }
            startup_registering = 0;
            if (startup_consumed) continue;
            rdcv_close_delivery();
            break;
        }
        if (!timer_handle) {
            cpu_restore(f);
            return RDCV_ERR_CLOCK;
        }
    } else timer_handle = vmm_set_timeout(rdcv_host->period_ms, (void *)thk_timer, 0);
    service_started = qualified;
    running = 1;
    cpu_restore(f);
    return RDCV_OK;
}

/* IF-enabled host control, no contract lock or interrupt depth.
   Close delivery while keeping active callback state observable. */
int rdcv_exec_stop(void)
{
    u32 f = cpu_save_cli();
    int result;
    rdcv_close_delivery();
    result = active ? RDCV_ERR_ACTIVE : RDCV_OK;
    cpu_restore(f);
    return result;
}
