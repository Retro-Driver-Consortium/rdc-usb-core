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

   Moved from rdc-usb-windows's src/vxd/rdcuvxd.c and rdcuos.c (record 0035 snapshot), every line placed in
   scripts/arrival/vxdhost-ranges.json with each edit and its reason: the core's
   calls become the host's callbacks, the figures of the period, the pass, the
   budget and the stack the host's, the names rdcv_. Written new from record 0035:
   the pump's guard and owed work, the synchronous entry, the active count, the
   deadline slots and the stop's drain.

   The shape is rdc-usb-windows's record 0003, section 6.3, and rdc-usb-core record
   0007, sections 4.4 to 4.7, the VxD row: a time-out schedules a global event, and
   the work resumes on its own stack there, never inside the time-out. */
#include "rdcvlib.h"
#include "rdcvcpu.h"

RDCV_STATS rdcv_stats;
const RDCV_HOST *rdcv_host;

/* ---- the lock (rdc-usb-windows's record 0003, section 6.4) ----

   Every pump is serialized by its guard, and the work never blocks in it. The lock
   also turns interrupts off, so that an interrupt entry, which may run inside the
   event, is excluded too; it returns EFLAGS as they were, and the unlock puts IF
   back. A park is never made with it held (the waits check). */
static u32 lock_depth;

u32 rdcv_lock(void)
{
    u32 f = cpu_save_cli();
    lock_depth++;
    if (lock_depth > rdcv_stats.lock_max) rdcv_stats.lock_max = lock_depth;
    return f;
}

void rdcv_unlock(u32 Irql)
{
    if (lock_depth) lock_depth--;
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

static int wait_until(u32 ms, RDCV_EVENT *ev)
{
    int parkable = rdcv_on_work_stack() && lock_depth == 0;
    int parked = 0;
    SPAN s;
    span_start(&s);
    if (!parkable) {
        rdcv_stats.breaches++;
        if (!breach_logged) {
            breach_logged = 1;
            rdcv_log(lock_depth ? "vxd: a wait with the lock held: served inline\n"
                                : "vxd: a wait off the work stack: served inline\n");
        }
    }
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

void rdcv_sleep(u32 Ms)
{
    wait_until(Ms, NULL);
}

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
    u32 call_t0;                /* the fine count at the outermost pump's entry */
    u32 run_t0;                 /* the fine count when the work was last resumed */
    u32 run_max;                /* the longest stretch from a resume to a park or yield */
    u32 starts, resumes, parks, yields, early, passes;
    u32 canary_bad;
    u32 last_pass;              /* ms */
} w;

static volatile u32 rdcv_work_wake;
static u32 ready, in_poll, polls, poll_max, last_poll_ms;
static u32 timer_handle, event_handle, running, events, ev_gap_max, ev_last, if_seen, if_off;
static u32 budget_fine;

/* the pump's guard (section 3.8): one pump at a time; work asked of a nested entry
   is owed; each entry from VMM counted while it touches the helpers' state */
static u32 busy, owed, sync_held, active;

/* the deadlines (section 3.9) */
#define SLOT_OPEN           0           /* no request outstanding */
#define SLOT_PENDING        1           /* a request, due at due */
#define SLOT_CLOSED         2           /* closed: requests refused */
static struct {
    u32 state;
    u32 due;                    /* ms */
} slot[RDCV_DEFER_SLOTS];
static u32 defer_handle, defer_for;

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

int rdcv_budget_spent(void)
{
    return rdcv_fine() - w.call_t0 >= budget_fine;
}

static void run_end(void)
{
    u32 t = rdcv_fine() - w.run_t0;
    if (t > w.run_max) w.run_max = t;
}

/* the park: back to the pump's stack; returns in a later pump */
void rdcv_park(u32 not_before, void *ev)
{
    w.not_before = not_before;
    w.ev = ev;
    w.state = W_PARKED;
    w.parks++;
    run_end();
    canary();
    rdcv_switch(&w.sp, w.core_sp);
    canary();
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

/* the deferred run inside a wait, never nested in a deferred run; the deadlines
   that are due run here too, in place of a pump (section 3.9) */
void rdcv_inline_poll(void)
{
    if (in_poll) return;
    in_poll = 1;
    if (rdcv_host->inline_poll != NULL) rdcv_host->inline_poll();
    in_poll = 0;
    defer_due();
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

/* the worker has nothing to run (the host's start found no controller): dead,
   parked for good */
void rdcv_work_end(void)
{
    w.state = W_DEAD;
    run_end();
    for (;;) rdcv_switch(&w.sp, w.core_sp);
}

u32 rdcv_worker_state(void)
{
    return w.state;
}

void rdcv_wake(void)
{
    rdcv_work_wake = 1;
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

/* a fresh work stack: the frame rdcv_switch pops (EFLAGS, EDI, ESI, EBX, EBP) and the
   thunk as its return address. EFLAGS: IF as the pump has it, DF clear. */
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

/* The time-out runs inside the timer's interrupt: it only schedules the event and
   arms itself again, both services VMM allows there, as WINUSB's does. Its handle
   is cleared at entry with interrupts off (section 3.8), and the active count held
   until its last access. */
void __cdecl vxd_timer(u32 vm, void *crs)
{
    u32 f;
    (void)vm;
    (void)crs;
    f = cpu_save_cli();
    timer_handle = 0;
    active++;
    if (running) {
        if (!event_handle) event_handle = vmm_global_event((void *)thk_event, 0);
        timer_handle = vmm_set_timeout(rdcv_host->period_ms, (void *)thk_timer, 0);
    }
    active--;
    cpu_restore(f);
}

/* the deadline's one-shot time-out (section 3.9): it schedules the event and
   nothing else */
void __cdecl vxd_defer(u32 vm, void *crs)
{
    u32 f;
    (void)vm;
    (void)crs;
    f = cpu_save_cli();
    defer_handle = 0;
    active++;
    if (running && !event_handle) event_handle = vmm_global_event((void *)thk_event, 0);
    active--;
    cpu_restore(f);
}

/* the event scheduled now: from an interrupt handler, a forwarded request, or work
   that wants a pump; nothing once admission is closed */
void rdcv_kick(void)
{
    u32 f = cpu_save_cli();
    if (running && !event_handle) event_handle = vmm_global_event((void *)thk_event, 0);
    cpu_restore(f);
}

/* each slot whose deadline has come: consumed with interrupts off, then its run;
   never nested in a deferred run, never after admission is closed */
static void defer_due(void)
{
    u32 i, f, now;
    if (in_poll || rdcv_host->defer_run == NULL) return;
    in_poll = 1;
    now = rdcv_ms();
    for (i = 0; i < RDCV_DEFER_SLOTS; i++) {
        f = cpu_save_cli();
        if (!running || slot[i].state != SLOT_PENDING || (s32)(now - slot[i].due) < 0) {
            cpu_restore(f);
            continue;
        }
        slot[i].state = SLOT_OPEN;
        cpu_restore(f);
        rdcv_host->defer_run(i);
    }
    in_poll = 0;
}

/* at the pump's end, on its caller's stack, with interrupts off from before this
   scan until the pump's guard is given back, so that a request accepted while the
   guard is held (which arms nothing itself) is always seen here: the one-shot
   time-out armed for the earliest outstanding slot, re-armed when that changed,
   cancelled when none is left; a slot already due gets the event at once. Never
   from the work stack. */
static void defer_arm(void)
{
    u32 i, now, best = 0, have = 0;
    if (!running) return;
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
        if ((s32)(best - now) <= 0) {
            if (!event_handle) event_handle = vmm_global_event((void *)thk_event, 0);
        } else {
            /* the time-out fires no sooner than best - now milliseconds after a
               time no earlier than now, so the run is never early */
            defer_for = best;
            defer_handle = vmm_set_timeout(best - now, (void *)thk_defer, 0);
        }
    }
}

int rdcv_defer_at(u32 s, u32 ms)
{
    u32 f;
    int r;
    if (s >= RDCV_DEFER_SLOTS) return -1;
    f = cpu_save_cli();
    if (slot[s].state == SLOT_CLOSED) r = -1;
    else if (slot[s].state == SLOT_PENDING && (s32)(ms - slot[s].due) >= 0) r = 0;
    else {
        slot[s].state = SLOT_PENDING;
        slot[s].due = ms;
        r = 1;
        /* outside a pump, a pump is asked for, whose end arms the time-out; inside
           one, its own end does */
        if (!busy && running && !event_handle) event_handle = vmm_global_event((void *)thk_event, 0);
    }
    cpu_restore(f);
    return r;
}

void rdcv_defer_close(u32 s)
{
    u32 f;
    if (s >= RDCV_DEFER_SLOTS) return;
    f = cpu_save_cli();
    slot[s].state = SLOT_CLOSED;
    cpu_restore(f);
}

/* ---- the pump (section 3.8) ---- */

/* the work of one pass at the time now: the deferred run at most once a
   millisecond and never while the worker runs, the deadlines due, then the worker
   by its state */
static void pump_work(u32 now)
{
    u32 t;
    if (ready && now != last_poll_ms) {
        last_poll_ms = now;
        in_poll = 1;
        t = rdcv_fine();
        rdcv_host->deferred();
        t = rdcv_fine() - t;
        in_poll = 0;
        polls++;
        if (t > poll_max) poll_max = t;
    }
    defer_due();
    switch (w.state) {
    case W_NEW:
        work_run();
        break;
    case W_PARKED:
        if ((s32)(now - w.not_before) >= 0 || rdcv_signalled(w.ev)) work_run();
        else w.early++;
        break;
    case W_IDLE:
        if (rdcv_work_wake || (s32)(rdcv_ms() - w.last_pass - rdcv_host->pass_ms) >= 0) work_run();
        break;
    }
}

/* one outermost pass: its figures and its budget's start, the work, the owed work
   while the budget allows, the host's after_event */
static void pump_pass(void)
{
    u32 now;
    events++;
    if (if_seen < 1000) {
        if_seen++;
        if (!(cpu_flags() & 0x200)) if_off++;
    }
    w.call_t0 = rdcv_fine();
    now = rdcv_ms();
    if (events > 1 && now - ev_last > ev_gap_max) ev_gap_max = now - ev_last;
    ev_last = now;
    pump_work(now);
    while (owed && running && !rdcv_budget_spent()) {
        owed = 0;
        pump_work(rdcv_ms());
    }
    if (rdcv_host->after_event != NULL) rdcv_host->after_event();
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

/* the guard given back: the deadline's time-out armed, and work still owed left to
   an event (unless admission is closed), in one section with interrupts off */
static void pump_leave(void)
{
    u32 f;
    f = cpu_save_cli();
    defer_arm();
    if (owed && running && !event_handle) event_handle = vmm_global_event((void *)thk_event, 0);
    owed = 0;
    busy = 0;
    cpu_restore(f);
}

/* The global event: VMM runs one at a time, never inside an interrupt, and the
   helpers never block in it. One pump an event; a nested one owes its work. */
void __cdecl vxd_event(u32 vm, void *crs)
{
    u32 f;
    (void)vm;
    (void)crs;
    f = cpu_save_cli();
    event_handle = 0;
    active++;
    cpu_restore(f);
    if (pump_enter()) {
        pump_pass();
        pump_leave();
    }
    f = cpu_save_cli();
    active--;
    cpu_restore(f);
}

int rdcv_sync_begin(void)
{
    u32 f = cpu_save_cli();
    if (!running || busy) {
        cpu_restore(f);
        return RDCV_ERR_BUSY;
    }
    busy = 1;
    sync_held = 1;
    active++;
    cpu_restore(f);
    return RDCV_OK;
}

int rdcv_pump_until(int (*done)(void *ctx), void (*expire)(void *ctx), void *ctx, u32 ms)
{
    u32 f;
    int r;
    SPAN s;
    if (!sync_held) return RDCV_ERR_STATE;
    span_start(&s);
    for (;;) {
        pump_pass();
        if (done(ctx)) {
            r = 1;
            break;
        }
        if ((span_read(&s) >= ms && span_confirmed(&s, ms)) || !running) {
            /* cancelled while the guard is still held, so that no later pump
               completes it into the caller's buffer */
            if (expire != NULL) expire(ctx);
            r = 0;
            break;
        }
        span_step(&s);
    }
    f = cpu_save_cli();
    defer_arm();
    if (owed && running && !event_handle) event_handle = vmm_global_event((void *)thk_event, 0);
    owed = 0;
    busy = 0;
    sync_held = 0;
    active--;
    cpu_restore(f);
    return r;
}

/* ---- the start and the stop (rdcvvmm.c calls these) ---- */

void rdcv_exec_init(const RDCV_HOST *host)
{
    rdcv_host = host;
}

/* the time-out armed and the pump admitted, as rdc-usb-windows's usb_start did */
void rdcv_exec_arm(void)
{
    u32 f;
    budget_fine = rdcv_host->budget_ms * rdcv_fine_per_ms();
    f = cpu_save_cli();
    running = 1;
    timer_handle = vmm_set_timeout(rdcv_host->period_ms, (void *)thk_timer, 0);
    cpu_restore(f);
}

/* (1) admission closed, so that nothing is scheduled or armed from here on, by any
   path; (2) each handle still set cancelled, its callback not yet called, since
   each callback clears its handle at entry with interrupts off; (3) the active
   count read: no callback of the helpers blocks, so it is zero here unless the
   caller is itself inside one */
int rdcv_exec_stop(void)
{
    u32 f, a;
    f = cpu_save_cli();
    running = 0;
    if (timer_handle) vmm_cancel_timeout(timer_handle);
    if (defer_handle) vmm_cancel_timeout(defer_handle);
    if (event_handle) vmm_cancel_event(event_handle);
    timer_handle = event_handle = defer_handle = 0;
    a = active;
    cpu_restore(f);
    return a == 0 ? RDCV_OK : RDCV_ERR_ACTIVE;
}
