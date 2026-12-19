/* test_vxd_exec.c - the VxD helpers' executor: the event's decisions over virtual
   time, the waits, the lock and the events (design record 0035, sections 3.4 and
   3.8; its section 9, test_vxd_exec.c).

   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

   Written new. rdcvexec.c with the rest of hostlib/vxd on the fakes
   (vxdfake/all.h), VTD forced, the worker on a real work stack through the real
   switch (rdcvswt.asm, assembled for the build host), each pump entered by calling
   the global event's body at a virtual time the test sets. The event's decisions:
   the deferred run only once the host is ready, at most once a millisecond, never
   while the worker runs; a parked worker resumed when its wait has ended or its
   event is set, not before, each early pump counted; an idle worker resumed when
   woken or when its pass is due, the wake cleared by the pass; a worker with
   nothing to run never resumed. The waits: a sleep never ends early; on the work
   stack, stall steps of at least 50 us with the inline run between them until the
   pump's budget is spent, then the park, the wait counted parked once; off the
   work stack, or with the lock held on it, served inline, never parked, counted
   and logged once; an event set before the wait or during it ends the wait at
   once; the last look after the deadline; the latest end. The lock's depth, its
   most and IF put back; the events; rdcv_on_work_stack. Exit 0 when every check
   holds. */
#include "vxdfake/all.h"
#include "vxdfake/service.h"

/* ---- the worker: one action a pass, then idle ---- */
#define B_IDLE          0
#define B_SLEEP         1
#define B_WAIT          2
#define B_END           3
#define B_LOCKED_SLEEP  4
#define B_WAIT_EX       5

static int b_mode;
static u32 b_ms, b_burn;
static RDCV_EVENT b_ev;
static u32 b_probe, b_reserved_segments;
static u32 b_passes, b_done, b_t0_us, b_t1_us, b_t0_ms, b_t1_ms, b_on_stack, b_parks0, b_parks1;
static int b_ret, b_consume;
static const volatile u32 *b_cancel;
static u32 service_signal_at;
static int service_cancel;
static volatile u32 service_cancel_word;

/* IF enabled on the work stack, InterruptDepth and contract lock depth zero. */
static void probe_reservation(void)
{
    u32 before = fake_us;
    rdcv_stall_reserved(1);
    if (fake_us - before >= 1) b_reserved_segments++;
}

/* Work stack at depth zero, unlocked, with the pump's reservation. */
static void body(void)
{
    u32 f;
    for (;;) {
        if (b_probe) probe_reservation();
        rdcv_pass_begin();
        b_passes++;
        b_on_stack = (u32)rdcv_on_work_stack();
        if (b_mode != B_IDLE) {
            int mode = b_mode;
            b_mode = B_IDLE;
            fake_advance(b_burn);       /* work done before the wait begins */
            b_burn = 0;
            b_t0_us = fake_us;
            b_t0_ms = rdcv_ms();
            b_parks0 = w.parks;
            if (mode == B_SLEEP) rdcv_sleep(b_ms);
            else if (mode == B_WAIT) b_ret = rdcv_wait(&b_ev, b_ms);
            else if (mode == B_WAIT_EX) b_ret = rdcv_wait_ex(&b_ev, b_ms, b_cancel, b_consume);
            else if (mode == B_END) rdcv_work_end();
            else if (mode == B_LOCKED_SLEEP) {
                f = rdcv_lock();
                rdcv_sleep(b_ms);
                rdcv_unlock(f);
            }
            if (b_probe) probe_reservation();
            b_t1_us = fake_us;
            b_t1_ms = rdcv_ms();
            b_parks1 = w.parks;
            b_done++;
        }
        rdcv_pass_end();
        rdcv_yield();
    }
}

/* ---- the callbacks ---- */
static u32 d_calls, d_bad, d_last_ms;
/* IF-enabled deferred pass with no contract lock or interrupt depth. */
static void deferred(void)
{
    if (service_signal_at && (s32)(fake_us - service_signal_at) >= 0) {
        rdcv_event_set(&b_ev);
        if (service_cancel) service_cancel_word = 1;
        service_signal_at = 0;
    }
    d_calls++;
    d_last_ms = rdcv_ms();
    if (w.state == W_RUNNING) d_bad++;
}

#define I_MAX 4096
static u32 i_calls, i_us[I_MAX], i_fine[I_MAX], i_ms[I_MAX];
static u32 i_set_at;                    /* the call at which the inline run sets i_ev (0 never) */
static u32 i_set_ms, i_start_ms;        /* or once i_set_ms have passed since i_start_ms */
static RDCV_EVENT *i_ev;
static u32 service_inline_burn;
static u32 i_req_until, i_req_clear_us; /* IRQ 0's request standing until that call */

static void inline_poll(void)
{
    u32 n = i_calls++;
    fake_advance(service_inline_burn);
    if (i_req_until != 0 && i_calls == i_req_until) {
        fake_irq0_req = 0;
        i_req_clear_us = fake_us;
    }
    if (n < I_MAX) {
        i_us[n] = fake_us;
        i_fine[n] = rdcv_fine() - w.call_t0;
        i_ms[n] = rdcv_ms() - i_start_ms;
    }
    if (i_ev != NULL && ((i_set_at != 0 && i_calls == i_set_at) ||
                         (i_set_ms != 0 && rdcv_ms() - i_start_ms >= i_set_ms)))
        rdcv_event_set(i_ev);
}

/* IF-enabled test control, with no interrupt or lock depth. */
static void prepare(void)
{
    vxd_reset();
    t_host(body);
    th.deferred = deferred;
    th.inline_poll = inline_poll;
    th.clock = RDCV_CLOCK_VTD;
    rdcv_init(&th);
    b_mode = B_IDLE;
    b_probe = b_reserved_segments = 0;
    b_ms = b_burn = 0;
    b_passes = b_done = b_on_stack = 0;
    b_ret = -1;
    b_cancel = NULL;
    b_consume = 1;
    rdcv_event_init(&b_ev);
    d_calls = d_bad = 0;
    i_calls = i_set_at = i_set_ms = i_start_ms = 0;
    i_req_until = i_req_clear_us = 0;
    i_ev = NULL;
    service_signal_at = 0;
    service_cancel = 0;
    service_cancel_word = 0;
    service_inline_burn = 0;
    CHECK(rdcv_prepare() == RDCV_OK, "prepared");
}

static void start(void)
{
    prepare();
    CHECK(rdcv_arm() == RDCV_OK, "armed");
    fake_us = (fake_us / 1000000 + 1) * 1000000;     /* a whole second: the tests' times from here */
}

/* one pump at us microseconds past the time t */
static void pump_at(u32 t, u32 us)
{
    fake_us = t + us;
    vxd_event(0, NULL);
}

static u32 count(const char *hay, const char *needle)
{
    u32 n = 0;
    const char *p = hay;
    while ((p = strstr(p, needle)) != NULL) {
        n++;
        p += strlen(needle);
    }
    return n;
}

static void test_deferred(void)
{
    u32 t;
    start();
    while (rdcv_ms(), rt_frac > 2) fake_us++;       /* the start of a millisecond of the clock */
    t = fake_us;
    pump_at(t, 100);
    CHECK(d_calls == 0, "not ready: the deferred run not called");
    CHECK(b_passes == 1 && rdcv_worker_state() == RDCV_W_IDLE, "the worker started, its pass run, idle");
    rdcv_deferred_ready(1);
    pump_at(t, 1100);
    CHECK(d_calls == 1, "ready: the deferred run called");
    pump_at(t, 1500);
    pump_at(t, 1900);
    CHECK(d_calls == 1, "not again in the same millisecond");
    pump_at(t, 2100);
    CHECK(d_calls == 2, "again in the next");
    pump_at(t, 9100);
    CHECK(d_calls == 3, "once after a gap, not once for each millisecond missed");
    rdcv_deferred_ready(0);
    pump_at(t, 10100);
    CHECK(d_calls == 3, "no longer ready: not called");
    CHECK(d_bad == 0, "never with the worker running");
}

/* a sleep parked on the work stack: resumed at its end, not before */
static void test_parked_sleep(void)
{
    u32 t, early0;
    start();
    t = fake_us;
    pump_at(t, 0);                      /* the worker started, idle */
    b_mode = B_SLEEP;
    b_ms = 20;
    rdcv_wake();
    pump_at(t, 1000);
    CHECK(b_done == 0 && rdcv_worker_state() == RDCV_W_PARKED, "the sleep parked once the budget was spent");
    CHECK(rdcv_stats.parks == 1, "the wait counted parked");
    early0 = w.early;
    pump_at(t, 6000);
    pump_at(t, 11000);
    pump_at(t, 16000);
    pump_at(t, 20500);
    CHECK(b_done == 0 && rdcv_worker_state() == RDCV_W_PARKED, "not resumed before its end");
    CHECK(w.early == early0 + 4, "each pump before its end counted early");
    pump_at(t, 23000);
    CHECK(b_done == 1, "resumed after its end, the sleep over");
    CHECK(b_t1_ms - b_t0_ms >= 20, "never early: 20 milliseconds of the clock passed");
    CHECK(b_t1_us - b_t0_us >= 20000, "never early in time: at least 20 ms, the first millisecond not counted whole (task 8.5)");
    CHECK(rdcv_stats.parks == 1, "a wait counted parked once");
    CHECK(rdcv_stats.late_max >= 1 && rdcv_stats.late_max <= 2, "the latest end: resumed about a millisecond late");
    CHECK(b_on_stack == 1, "rdcv_on_work_stack inside the worker");
    CHECK(!rdcv_on_work_stack(), "and not outside it");
}

/* a wait begun with the budget already spent parks before the clock's count has
   changed: the count still to be taken off is in the park's end, which no length
   puts past what the pump's signed comparison holds (task 8.5, question 430) */
static void test_park_at_once(void)
{
    u32 t, early0, stalls0;
    fake_us = 0;
    start();
    t = fake_us;
    pump_at(t, 0);
    b_mode = B_SLEEP;
    b_ms = 20;
    b_burn = 3500;
    rdcv_wake();
    stalls0 = rdcv_stats.stalls;
    pump_at(t, 1000);
    CHECK(rdcv_worker_state() == RDCV_W_PARKED && rdcv_stats.stalls == stalls0, "parked with no step");
    early0 = w.early;
    pump_at(t, 24200);          /* 19.7 ms on: 20 counts of the clock */
    CHECK(rdcv_ms() - b_t0_ms == 20 && fake_us - b_t0_us < 20000, "20 counts passed, less than 20 ms of time");
    CHECK(b_done == 0 && w.early == early0 + 1, "not resumed at 20 counts");
    pump_at(t, 26000);
    CHECK(b_done == 1 && fake_us - b_t0_us >= 20000 && rdcv_stats.parks == 1, "resumed after its length, parked once");
    start();
    t = fake_us;
    pump_at(t, 0);
    b_mode = B_SLEEP;
    b_ms = 0xFFFFFFFFUL;
    b_burn = 3500;
    rdcv_wake();
    pump_at(t, 1000);
    CHECK(rdcv_worker_state() == RDCV_W_PARKED && w.not_before - rdcv_ms() == 0x7FFFFFFFUL, "the longest park's end: 7FFFFFFFh ahead");
    early0 = w.early;
    pump_at(t, 6000);
    CHECK(w.early == early0 + 1, "not taken as passed");
}

/* the budget: steps of at least 50 us with the inline run between them, the park
   once the budget is spent */
static void test_budget(void)
{
    u32 t, i, gaps_ok = 1, n;
    start();
    t = fake_us;
    pump_at(t, 0);
    b_mode = B_SLEEP;
    b_ms = 30;
    rdcv_wake();
    pump_at(t, 1000);
    n = i_calls;
    CHECK(rdcv_worker_state() == RDCV_W_PARKED && b_parks0 + 1 == w.parks, "parked within the pump");
    CHECK(n >= 20 && n <= 45, "about 2 ms of steps before the park");
    for (i = 1; i < n && i < I_MAX; i++)
        if (i_us[i] - i_us[i - 1] < 50) gaps_ok = 0;
    CHECK(gaps_ok, "the inline run between steps of at least 50 us");
    CHECK(rdcv_stats.stalls == n, "each step counted");
    CHECK(i_fine[n - 1] < budget_fine, "the last step begun inside the budget");
    CHECK(rdcv_fine() - w.call_t0 >= budget_fine, "the park made once the budget was spent");
    CHECK(rdcv_stats.breaches == 0, "nothing served inline");
}

/* a wait parked on its event: resumed when the event is set, not before */
static void test_parked_event(void)
{
    u32 t;
    start();
    t = fake_us;
    pump_at(t, 0);
    b_mode = B_WAIT;
    b_ms = 1000;
    rdcv_wake();
    pump_at(t, 1000);
    CHECK(rdcv_worker_state() == RDCV_W_PARKED && b_done == 0, "the wait parked");
    pump_at(t, 8000);
    CHECK(b_done == 0, "not resumed with its event unset");
    rdcv_event_set(&b_ev);
    pump_at(t, 8200);
    CHECK(b_done == 1 && b_ret == 1, "resumed at the next pump once its event is set, answering set");
    CHECK(b_t1_ms - b_t0_ms < 20, "long before its time-out");
    /* the time-out: answered unset */
    rdcv_event_reset(&b_ev);
    b_mode = B_WAIT;
    b_ms = 5;
    rdcv_wake();
    pump_at(t, 20000);
    pump_at(t, 23000);
    CHECK(b_done == 1, "not resumed before its time-out");
    pump_at(t, 27000);
    CHECK(b_done == 2 && b_ret == 0, "resumed at its time-out, answering unset");
    CHECK(b_t1_ms - b_t0_ms >= 5, "not before 5 ms");
}

static void test_idle(void)
{
    u32 t, p;
    start();
    t = fake_us;
    pump_at(t, 0);
    p = b_passes;
    pump_at(t, 5000);
    pump_at(t, 50000);
    CHECK(b_passes == p, "an idle worker not resumed before its pass is due");
    rdcv_wake();
    pump_at(t, 51000);
    CHECK(b_passes == p + 1, "resumed when woken");
    pump_at(t, 52000);
    CHECK(b_passes == p + 1, "the wake cleared by the pass");
    pump_at(t, 51000 + 99000);
    CHECK(b_passes == p + 1, "not at 99 ms");
    pump_at(t, 51000 + 101000);
    CHECK(b_passes == p + 2, "resumed when its pass is due");
    CHECK(rdcv_pass_end() == w.passes && w.passes == p + 3, "the passes counted");
}

static void test_work_end(void)
{
    u32 t, p, r;
    start();
    t = fake_us;
    pump_at(t, 0);
    b_mode = B_END;
    rdcv_wake();
    pump_at(t, 1000);
    p = b_passes;
    r = w.resumes;
    CHECK(rdcv_worker_state() == RDCV_W_DEAD, "nothing to run: dead");
    rdcv_wake();
    pump_at(t, 2000);
    pump_at(t, 500000);
    CHECK(b_passes == p && b_done == 0, "never resumed, woken or due");
    CHECK(w.resumes == r && rdcv_worker_state() == RDCV_W_DEAD, "not switched to at all");
}

/* a sleep of 0FFFFFFFFh ms, longer than the 7FFFFFFFh ms a park's end may lie ahead: parked, resumed
   at that end, parked again for the rest, counted parked once; VTD answered by
   the test, a count a read, jumped 70000000h counts between pumps */
static void test_long_sleep(void)
{
    u32 t, n = 0;
    start();
    t = fake_us;
    pump_at(t, 0);
    fake_rt_manual = 1;
    fake_rt_val = vtd_real_time();
    fake_rt_step = 1;
    fake_rt_limit = fake_rt_reads + 50000000UL;
    b_mode = B_SLEEP;
    b_ms = 0xFFFFFFFFUL;
    rdcv_wake();
    vxd_event(0, NULL);
    CHECK(rdcv_worker_state() == RDCV_W_PARKED && rdcv_stats.parks == 1, "parked");
    while (b_done == 0 && n < 6000) {
        fake_rt_val += 0x70000000UL;
        vxd_event(0, NULL);
        n++;
    }
    CHECK(b_done == 1, "the sleep ended");
    /* the length passes the millisecond count's wrap, so it is read from the jumps */
    CHECK((double)n * (double)0x70000000UL / 1193.182 + 1.0 >= 4294967295.0, "not before its length");
    CHECK((double)(n - 1) * (double)0x70000000UL / 1193.182 < 4294967295.0, "and at the first pump after it");
    CHECK(b_parks1 == b_parks0 + 2, "parked twice: its end beyond what one park holds");
    CHECK(rdcv_stats.parks == 1, "counted parked once");
    fake_rt_manual = 0;
    fake_rt_limit = 0;
}

/* long waits at VTD's true rate, 1,193,182 counts a second, the fake's: a sleep of
   20,000 ms inline, and parked, not before 20,000 ms of time; rdcv_ms's milliseconds
   alone are 3 ms short there (question 430) */
static void test_long_rate(void)
{
    u32 t, t0, i;
    start();
    t0 = fake_us;
    rdcv_sleep(20000);
    CHECK(fake_us - t0 >= 20000000UL && fake_us - t0 < 20000200UL, "inline: 20,000 ms, no less, under 0.2 ms more");
    start();
    t = fake_us;
    pump_at(t, 0);
    b_mode = B_SLEEP;
    b_ms = 20000;
    rdcv_wake();
    pump_at(t, 1000);
    CHECK(rdcv_worker_state() == RDCV_W_PARKED, "parked");
    for (i = 1; b_done == 0 && i < 100000; i++) pump_at(t, 19990000UL + i * 100);
    CHECK(b_done == 1 && b_t1_us - b_t0_us >= 20000000UL, "parked: not before 20,000 ms");
    CHECK(b_t1_us - b_t0_us < 20003000UL, "and within 3 ms after");
}

/* the span's arithmetic against exact counts (each product below 2 to the 53rd):
   the milliseconds read are the whole ones in the counts passed less one, at
   1,193,182 a second, for jumps of every size to 0FFFFFFFFh ms, and a park's end
   covers the time left or is the most one park holds */
static void test_span_arithmetic(void)
{
    static const u32 len[] = { 0, 1, 2, 6554, 6555, 6556, 596499UL, 596500UL, 596501UL, 4294967UL, 4294968UL,
                               0x7FFAFFFFUL, 0x7FFB0000UL, 0x7FFFFFFEUL, 0x7FFFFFFFUL, 0x80000000UL, 0xFFFFFFFFUL };
    u32 seed, i, r, j, x, bad = 0, ends = 0, full = 0;
    double total;
    SPAN s;
    start();
    fake_rt_val = vtd_real_time();
    fake_rt_manual = 1;
    fake_rt_step = 0;
    for (seed = 1; seed <= 24; seed++) {
        x = seed * 2654435769UL;
        fake_rt_val += x & 0xFFF;
        rdcv_ms();
        span_start(&s);
        total = 0;
        for (i = 0; i < 20000; i++) {
            x = x * 1664525UL + 1013904223UL;
            j = x >> 8;
            if (seed % 4 == 0) j = 0x7FFF0000UL + (j & 0xFFFF);
            else if (seed % 4 == 1) j &= 0x3;
            else if (seed % 4 == 2) j &= 0xFFF;
            else j = (x & 0x40) ? j & 0x7FF : j * 7;
            j &= 0x7FFFFFFFUL;
            fake_rt_val += j;
            total += (double)j;
            r = span_read(&s);
            if (r == 0xFFFFFFFFUL) {
                if ((total - 1.0) * 500.0 < 4294967295.0 * 596591.0) bad++;
                full++;
                break;
            }
            if (total >= 1.0 && ((double)r * 596591.0 > (total - 1.0) * 500.0 ||
                                 ((double)r + 1.0) * 596591.0 <= (total - 1.0) * 500.0)) bad++;
            if (total < 1.0 && r != 0) bad++;
        }
    }
    CHECK(bad == 0, "the milliseconds read are exact at every read");
    CHECK(full >= 6, "up to 0FFFFFFFFh, where they are held");
    for (i = 0; i < sizeof(len) / sizeof(len[0]); i++) {
        span_start(&s);
        j = span_park_end(&s, len[i]) - s.last;
        if (j > 0x7FFFFFFFUL) ends++;
        if (j != 0x7FFFFFFFUL && (double)j * 596500.0 < (double)len[i] * 596591.0) ends++;
        if (j != 0x7FFFFFFFUL && ((double)j - 2.0) * 596500.0 > (double)len[i] * 596591.0) ends++;
        if (j == 0x7FFFFFFFUL && len[i] < 0x7FFA0000UL) ends++;
    }
    CHECK(ends == 0, "a park's end covers the time left, by at most 2 ms, or is 7FFFFFFFh ahead");
    fake_rt_manual = 0;
    fake_rt_step = 1;
}

/* waits off the work stack, and with the lock held */
static void test_inline(void)
{
    u32 t0, m0, i, n, gaps_ok = 1, f;
    RDCV_EVENT ev;
    start();
    rdcv_event_init(&ev);
    t0 = fake_us;
    m0 = rdcv_ms();
    rdcv_sleep(5);
    n = i_calls;
    CHECK(rdcv_ms() - m0 >= 5 && fake_us - t0 > 4000, "a sleep off the work stack: not before 5 ms of the clock");
    CHECK(rdcv_stats.breaches == 1, "served inline, counted");
    CHECK(count(fake_e9, "vxd: a wait off the work stack: served inline\n") == 1, "logged");
    CHECK(n >= 50 && rdcv_stats.stalls == n, "its steps with the inline run between");
    for (i = 1; i < n && i < I_MAX; i++)
        if (i_us[i] - i_us[i - 1] < 50) gaps_ok = 0;
    CHECK(gaps_ok, "each step at least 50 us");
    CHECK(rdcv_stats.parks == 0 && rdcv_worker_state() == RDCV_W_NEW, "nothing parked");
    rdcv_sleep(1);
    CHECK(rdcv_stats.breaches == 2, "a second counted");
    f = rdcv_lock();
    rdcv_sleep(1);
    rdcv_unlock(f);
    CHECK(rdcv_stats.breaches == 3, "with the lock held: counted");
    CHECK(count(fake_e9, "served inline") == 1, "logged once only");
    CHECK(strstr(fake_e9, "with the lock held") == NULL, "the first kind's line the only one");
    /* the lock's line, when it comes first */
    start();
    f = rdcv_lock();
    rdcv_sleep(1);
    rdcv_unlock(f);
    CHECK(count(fake_e9, "vxd: a wait with the lock held: served inline\n") == 1, "with the lock held first: its line");
    /* an event set before: at once, no step */
    start();
    rdcv_event_init(&ev);
    rdcv_event_set(&ev);
    CHECK(rdcv_wait(&ev, 1000) == 1 && i_calls == 0 && rdcv_stats.stalls == 0, "an event set before: at once, no step");
    /* set during it by the inline run: at once after that run */
    rdcv_event_reset(&ev);
    i_ev = &ev;
    i_set_at = 5;
    t0 = fake_us;
    CHECK(rdcv_wait(&ev, 10) == 1, "an event set by the fifth inline run: the wait answers set");
    CHECK(i_calls == 5 && rdcv_stats.stalls == 4, "at once: no step after the run that set it");
    CHECK(fake_us - t0 < 1000, "long before its time-out");
    /* unset: the time-out, and the last look after it */
    rdcv_event_reset(&ev);
    i_ev = NULL;
    i_set_at = 0;
    i_calls = 0;
    i_start_ms = rdcv_ms();
    t0 = fake_us;
    CHECK(rdcv_wait(&ev, 3) == 0, "unset: the wait answers unset at its time-out");
    CHECK(rdcv_ms() - i_start_ms >= 3 && fake_us - t0 > 2000, "not before 3 ms of the clock");
    CHECK(i_calls > 0 && i_ms[i_calls - 1] >= 3, "the inline run looked at once more after the deadline");
    /* set at that last look: answered set */
    rdcv_event_reset(&ev);
    i_ev = &ev;
    i_calls = 0;
    i_start_ms = rdcv_ms();
    i_set_ms = 3;
    CHECK(rdcv_wait(&ev, 3) == 1, "an event set at the last look: answered set");
    i_ev = NULL;
    i_set_ms = 0;
    /* The first millisecond (task 8.5, question 430): a wait begun with the
       clock's millisecond in progress nearly spent does not count that millisecond
       whole, so it never ends before its length in time ("a sleep never ends
       early", RdcuSvcSleep's "at least ms milliseconds"), and ends within one
       millisecond and a step after it. */
    while (rdcv_ms(), rt_frac < 1150) fake_us += 5;
    t0 = fake_us;
    m0 = rdcv_ms();
    rdcv_sleep(1);
    CHECK(rdcv_ms() - m0 >= 2, "a sleep of 1 ms begun at the end of a millisecond: the part spent not counted");
    CHECK(fake_us - t0 >= 1000, "never early: at least 1 ms of time (task 8.5)");
    CHECK(fake_us - t0 < 2100, "and not a whole millisecond more than it needs");
    /* begun at the start of a millisecond: as long, not two */
    while (rdcv_ms(), rt_frac > 10) fake_us += 5;
    t0 = fake_us;
    rdcv_sleep(1);
    CHECK(fake_us - t0 >= 1000 && fake_us - t0 < 2100, "a sleep of 1 ms begun at the start of a millisecond: at least 1 ms, under 2.1 ms");
    /* longer, and an event's time-out, begun at the end of a millisecond */
    while (rdcv_ms(), rt_frac < 1150) fake_us += 5;
    t0 = fake_us;
    rdcv_sleep(5);
    CHECK(fake_us - t0 >= 5000 && fake_us - t0 < 6100, "a sleep of 5 ms begun at the end of a millisecond: at least 5 ms, under 6.1 ms");
    rdcv_event_reset(&ev);
    while (rdcv_ms(), rt_frac < 1150) fake_us += 5;
    t0 = fake_us;
    CHECK(rdcv_wait(&ev, 3) == 0, "unset: answered unset");
    CHECK(fake_us - t0 >= 3000, "a time-out of 3 ms begun at the end of a millisecond: at least 3 ms of time");
    /* a wait of 0 ms: at once, no step */
    n = rdcv_stats.stalls;
    t0 = fake_us;
    rdcv_sleep(0);
    CHECK(rdcv_stats.stalls == n && fake_us - t0 < 50, "a sleep of 0 ms: at once, no step");
}

/* A count held back at a wait's start (task 8.5, question 940): the clock left
   unread for 60 ms, then the timer's interrupt held, its request standing and the
   count behind the time by 2, 10 or 54.9 ms, until it is served 1 us, 2 us (the
   wait's second read), 100 us or 3 ms into it, when the count catches up. The
   interval from a read that found the request standing is not counted, so no wait
   ends before its length in time, and none ends more than the time to the serving,
   a step and 1.2 ms after it.
   Then a request standing with no count held back, at every read: the wait is not
   counted while it stands. And a sleep parked at once on a held-back count: the
   catching up, seen at its resumption, is not counted. */
static void test_held_back(void)
{
    static const u32 len[] = { 1, 5, 20 };
    static const u32 lag[] = { 2000, 10000, 54900 };
    static const u32 serve[] = { 1, 2, 100, 3000 };
    u32 i, j, k, t, t0, early = 0, late = 0, waits = 0, calls0, done_at = 0, f;
    RDCV_EVENT ev;
    start();
    rdcv_event_init(&ev);
    for (i = 0; i < 3; i++)
        for (j = 0; j < 3; j++)
            for (k = 0; k < 4; k++) {
                rdcv_ms();
                fake_us += 60000;
                fake_held_us = lag[j];
                fake_serve_at = fake_us + serve[k];
                t0 = fake_us;
                if ((i + j + k) & 1) rdcv_sleep(len[i]);
                else if (rdcv_wait(&ev, len[i]) != 0) early++;
                if (fake_us - t0 < len[i] * 1000) early++;
                if (fake_us - t0 > len[i] * 1000 + serve[k] + 1200) late++;
                waits++;
            }
    CHECK(waits == 36 && early == 0, "a count held back at the start: no wait ended before its length in time");
    CHECK(late == 0, "nor more than the time to the serving, a step and 1.2 ms after it");
    /* the request standing at every read until the 30th inline run, 1.5 ms of
       steps: the clock not counted while it stood, the steps counted instead */
    calls0 = fake_vpicd_calls;
    fake_held_us = 0;
    fake_irq0_req = 1;
    fake_rt_limit = fake_rt_reads + 2000000UL;
    i_calls = 0;
    i_req_until = 30;
    t0 = fake_us;
    rdcv_sleep(3);
    CHECK(i_req_clear_us - t0 >= 1500 && i_req_clear_us - t0 < 3000, "the request stood for 1.5 ms of steps");
    CHECK(fake_us - i_req_clear_us >= 3000, "the clock not counted while it stood: the sleep 3 ms after it was served");
    CHECK(fake_us - i_req_clear_us < 4300, "and counted from then");
    CHECK(fake_vpicd_calls - calls0 > 30, "each read asks VPICD for IRQ 0's request");
    /* standing at every read of a wait made with the lock held: its steps end it */
    i_req_until = 0;
    fake_irq0_req = 1;
    f = rdcv_lock();
    t0 = fake_us;
    rdcv_sleep(2);
    rdcv_unlock(f);
    CHECK(fake_us - t0 >= 2000 && fake_us - t0 < 3000, "with the lock held and the request standing throughout: ended by its steps, not before 2 ms");
    fake_irq0_req = 0;
    /* the lock held on a count 10 ms behind whose serving falls due 0.5 ms in: not
       served while interrupts are off, the wait ended by its steps */
    rdcv_ms();
    fake_us += 60000;
    fake_held_us = 10000;
    fake_serve_at = fake_us + 500;
    f = rdcv_lock();
    t0 = fake_us;
    rdcv_sleep(2);
    CHECK(fake_held_us != 0, "with the lock held: the request not served");
    rdcv_unlock(f);
    CHECK(fake_us - t0 >= 2000 && fake_us - t0 < 3000, "and the sleep ended by its steps, not before 2 ms");
    rdcv_fine();
    CHECK(fake_held_us == 0, "served once interrupts are back on");
    /* the same, VTD's count going back every 1 ms while its interrupt waits, the
       wait begun 10 us before it first goes back: the steps still end it */
    rdcv_ms();
    fake_us += 60000;
    fake_held_us = 1;
    fake_wrap_us = 1000;
    fake_wrap_t0 = fake_us - 1 - 990;
    fake_serve_at = fake_us + 500;
    f = rdcv_lock();
    t0 = fake_us;
    rdcv_sleep(2);
    CHECK(fake_held_us != 0, "with the lock held and the count going back: the request not served");
    rdcv_unlock(f);
    CHECK(fake_us - t0 >= 2000 && fake_us - t0 < 3100, "and the sleep ended by its steps, not before 2 ms");
    fake_wrap_us = 0;
    fake_rt_limit = 0;
    /* parked at once, on a count 10 ms behind, served 5 ms into the wait */
    start();
    t = fake_us;
    pump_at(t, 0);
    b_mode = B_SLEEP;
    b_ms = 20;
    b_burn = 3500;
    rdcv_wake();
    fake_held_us = 10000;
    fake_serve_at = t + 60000 + 5000;
    pump_at(t, 60000);
    CHECK(rdcv_worker_state() == RDCV_W_PARKED, "parked at once on the held-back count");
    for (k = 61000; k <= 120000 && !b_done; k += 1000) {
        pump_at(t, k);
        if (b_done) done_at = k;
    }
    CHECK(b_done == 1, "resumed and ended");
    CHECK(b_t1_us - b_t0_us >= 20000, "never early in time: at least 20 ms, the catching up not counted");
    CHECK(done_at != 0 && done_at - 60000 - 3500 <= 20000 + 5000 + 12000, "within the serving, a park and its margin after it");
}

/* a count a timer period behind with no request standing, caught up 7 ms into a
   wait parked at once, as VTD's was read doing on Windows 3.1 (question 1258):
   with no time-stamp counter the wait ends early, the limit the record states;
   with one, never early, held by it once, and ended within a park and its margin
   of its length. The same for a sleep made inline, the budget not spent. */
static u32 caught_up(int tsc, u32 *done_at, u32 *held)
{
    u32 t, k;
    start();
    fake_tsc_present = tsc;
    rdcv_tsc_take(0);
    t = fake_us;
    pump_at(t, 0);
    b_mode = B_SLEEP;
    b_ms = 20;
    b_burn = 3500;
    rdcv_wake();
    fake_held_us = 54925;
    fake_held_quiet = 1;
    fake_serve_at = t + 60000 + 7000;
    pump_at(t, 60000);
    CHECK(rdcv_worker_state() == RDCV_W_PARKED, "parked at once on the count held back");
    *done_at = 0;
    for (k = 61000; k <= 120000 && !b_done; k += 1000) {
        pump_at(t, k);
        if (b_done) *done_at = k;
    }
    CHECK(b_done == 1, "resumed and ended");
    *held = rdcv_stats.tsc_held;
    fake_held_quiet = 0;
    return b_t1_us - b_t0_us;
}

static void test_caught_up(void)
{
    u32 d, done_at, held, t0;
    d = caught_up(0, &done_at, &held);
    CHECK(d < 20000 && held == 0, "no counter: the catching up counted, the wait early (the limit stated)");
    d = caught_up(1, &done_at, &held);
    CHECK(rdcv_tsc_per_ms() != 0, "the counter's rate taken");
    CHECK(d >= 20000, "with the counter: never early in time");
    CHECK(held == 1, "held by the counter once");
    CHECK(done_at - 60000 - 3500 <= 20000 + 2000, "and ended within 2 ms of its length");
    /* inline, the budget not spent: the clock catches up 2 ms in */
    start();
    fake_tsc_present = 1;
    rdcv_tsc_take(0);
    rdcv_ms();
    fake_us += 60000;
    fake_held_us = 54925;
    fake_held_quiet = 1;
    fake_serve_at = fake_us + 2000;
    t0 = fake_us;
    rdcv_sleep(5);
    CHECK(fake_us - t0 >= 5000 && fake_us - t0 < 6200, "inline: at least 5 ms and under 6.2 ms");
    CHECK(rdcv_stats.tsc_held == 1, "held by the counter");
    fake_held_quiet = 0;
}

/* a wait with the lock held on the work stack: served inline, never parked, past
   the budget */
static void test_locked_on_stack(void)
{
    u32 t;
    start();
    t = fake_us;
    pump_at(t, 0);
    b_mode = B_LOCKED_SLEEP;
    b_ms = 6;
    rdcv_wake();
    pump_at(t, 1000);
    CHECK(b_done == 1, "the sleep ended inside the pump");
    CHECK(b_parks1 == b_parks0 && rdcv_stats.parks == 0, "never parked with the lock held");
    CHECK(b_t1_ms - b_t0_ms >= 6 && b_t1_us - b_t0_us > 5000, "not before 6 ms of the clock, past the budget");
    CHECK(rdcv_stats.breaches == 1 && count(fake_e9, "vxd: a wait with the lock held: served inline\n") == 1,
          "counted and logged");
    CHECK(lock_depth == 0 && (fake_eflags & 0x200) != 0, "the lock given back, interrupts on");
}

static void test_lock(void)
{
    u32 f1, f2, f3;
    RDCV_EVENT ev;
    start();
    f1 = rdcv_lock();
    CHECK((f1 & 0x200) != 0 && !(fake_eflags & 0x200), "the lock: interrupts off, EFLAGS as they were returned");
    CHECK(lock_depth == 1, "depth 1");
    f2 = rdcv_lock();
    CHECK(lock_depth == 2 && rdcv_stats.lock_max == 2 && !(f2 & 0x200), "nested: depth 2, the most kept");
    rdcv_unlock(f2);
    CHECK(lock_depth == 1 && !(fake_eflags & 0x200), "the inner unlock: interrupts still off");
    rdcv_unlock(f1);
    CHECK(lock_depth == 0 && (fake_eflags & 0x200) != 0, "the outer: interrupts back on");
    rdcv_unlock(f1);
    CHECK(lock_depth == 0, "an unlock too many leaves the depth at 0");
    f1 = rdcv_lock();
    CHECK(lock_depth == 1, "and the next lock counts from 0");
    rdcv_unlock(f1);
    CHECK(rdcv_stats.lock_max == 2, "the most kept");
    fake_eflags &= ~0x200UL;
    f3 = rdcv_lock();
    rdcv_unlock(f3);
    CHECK(!(fake_eflags & 0x200), "taken with interrupts off: left off");
    fake_eflags |= 0x200;
    rdcv_event_init(&ev);
    CHECK(!rdcv_signalled(&ev), "an event initialised unset");
    rdcv_event_set(&ev);
    CHECK(rdcv_signalled(&ev), "set");
    rdcv_event_set(&ev);
    CHECK(rdcv_signalled(&ev), "set twice: set");
    rdcv_event_reset(&ev);
    CHECK(!rdcv_signalled(&ev), "reset");
    CHECK(!rdcv_signalled(NULL), "no event: unset");
}


/* IF-enabled test control, unlocked at depth zero. */
static void test_service_wait(int long_wait, int sleep)
{
    RDCV_CLOCK_PROFILE profile;
    u32 us, minimum;
    prepare();
    service_profile(&profile, 0x030A);
    if (!service_admit(profile) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "0115 wait fixture: armed with verified qualification");
        return;
    }
    rdcv_deferred_ready(1);
    fake_run_ms(8);
    fake_advance((975 + 1000 - fake_us % 1000) % 1000);
    fake_held_us = 6050;
    fake_held_quiet = 1;
    fake_serve_at = fake_us + 7060;
    fake_service_flags |= RDCV_CLOCK_CATCHUP_PENDING;
    fake_service_generation++;
    b_mode = sleep ? B_SLEEP : B_WAIT_EX;
    b_ms = long_wait ? 20 : 1;
    minimum = b_ms * 1000UL;
    rdcv_wake();
    for (us = 0; us < 50000 && !b_done; us += 1000) {
        if ((s32)(fake_us - fake_serve_at) >= 0)
            fake_service_flags &= ~RDCV_CLOCK_CATCHUP_PENDING;
        vxd_event(0, NULL);
        fake_advance(1000);
    }
    CHECK(b_done && b_on_stack && b_parks1 > b_parks0 &&
          b_t1_us - b_t0_us >= minimum && b_t1_us - b_t0_us < minimum + 15000 &&
          (sleep || b_ret == RDCV_WAIT_ELAPSED),
          "0115 parked minimum: real-stack expiration survives stale entry and late catch-up");
    if (!long_wait)
        CHECK(b_t1_us - b_t0_us >= 1000 && b_t1_us - b_t0_us < 6000,
              "0115 sub-tick minimum: earns the entire 1 ms");
    CHECK(rdcv_stop() == RDCV_OK, "0115 wait: stopped");
}

/* IF-enabled test control with zero lock and interrupt depth. */
static void test_service_signal(int cancel)
{
    RDCV_CLOCK_PROFILE p;
    prepare();
    service_profile(&p, 0x030A);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "0115 wait precedence fixture: armed");
        return;
    }
    rdcv_deferred_ready(1);
    b_mode = B_WAIT_EX;
    b_ms = 1;
    b_consume = cancel != 0;
    b_cancel = &service_cancel_word;
    service_cancel = cancel;
    service_signal_at = fake_us + 1000;
    rdcv_wake();
    vxd_event(0, NULL);
    fake_run_ms(4);
    if (cancel) {
        CHECK(!service_signal_at && b_ret == RDCV_WAIT_CANCELLED && rdcv_signalled(&b_ev) && running,
              "0115 precedence: cancellation wins over signal and timeout");
    } else {
        CHECK(!service_signal_at && b_ret == RDCV_WAIT_SIGNALED && rdcv_signalled(&b_ev),
              "0115 precedence: notification signal wins over timeout and stays set");
        b_mode = B_WAIT_EX;
        b_ms = 0;
        b_consume = 1;
        rdcv_wake();
        vxd_event(0, NULL);
        CHECK(b_ret == RDCV_WAIT_SIGNALED && !rdcv_signalled(&b_ev),
              "0115 synchronization signal: consumed exactly once");
        b_mode = B_WAIT_EX;
        rdcv_wake();
        vxd_event(0, NULL);
        CHECK(b_ret == RDCV_WAIT_ELAPSED, "0115 wait outcome: zero timeout is elapsed");
    }
    CHECK(rdcv_stop() == RDCV_OK, "0115 wait precedence: stopped");
}

/* Test control, IF enabled. The failed span must leave IF and depth intact
   and a fault before entry must have its own wait result. */
static void test_service_lock(void)
{
    RDCV_CLOCK_PROFILE p;
    u32 token, flags;
    prepare();
    service_profile(&p, 0x030A);
    if (rdcv_clock_qualify(&p) != RDCV_OK || rdcv_arm() != RDCV_OK) {
        CHECK(0, "0115 lock fixture: armed");
        return;
    }
    flags = cpu_flags();
    token = rdcv_lock();
    CHECK(token == flags && lock_depth == 1 && !(cpu_flags() & 0x200),
          "0115 lock: valid token preserves entry flags");
    fake_advance(p.SetLockUs + 50);
    rdcv_unlock(token);
    CHECK(rdcv_wait_ex(NULL, 0, NULL, 0) == RDCV_WAIT_FAULT,
          "0115 wait outcome: lock overrun is a fault before entry");
    token = rdcv_lock();
    CHECK(token == RDCV_LOCK_REFUSED && cpu_flags() == flags && lock_depth == 0,
          "0115 lock refusal: expired admission leaves IF and lock depth alone");
    rdcv_unlock(token);
    CHECK(cpu_flags() == flags, "0115 lock refusal: invalid token cannot restore flags");
    CHECK(rdcv_stop() == RDCV_OK, "0115 lock: stopped");
}

/* Test control, IF enabled. A current reading can be valid while there is
   too little qualified time to finish an indivisible lock hold. */
static void test_service_lock_window(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_ELAPSED stamp;
    u32 token, flags;
    prepare();
    service_profile(&p, 0x030A);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "0115 lock window fixture: armed");
        return;
    }
    fake_advance(p.MaxUncheckedUs - p.StopReserveUs - p.SetLockUs / 2);
    CHECK(rdcv_clock_stamp(&stamp) == RDCV_OK, "0115 lock window fixture: current stamp is live");
    flags = cpu_flags();
    token = rdcv_lock();
    CHECK(token == RDCV_LOCK_REFUSED && cpu_flags() == flags && !lock_depth,
          "0115 lock window: refuse prospective hold despite a live stamp");
    rdcv_unlock(token);
    CHECK(rdcv_stop() == RDCV_OK, "0115 lock window: stopped");
}

/* Test control, IF enabled and off the work stack. */
static void test_service_inline_span(void)
{
    RDCV_CLOCK_PROFILE p;
    prepare();
    service_profile(&p, 0x030A);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "0115 inline span fixture: armed");
        return;
    }
    service_inline_burn = th.callback_us + 40;
    rdcv_inline_poll();
    rdcv_inline_poll();
    CHECK(i_calls == 1 && rdcv_wait_ex(NULL, 0, NULL, 0) == RDCV_WAIT_FAULT,
          "0115 inline span: off-stack overrun faults before another poll");
    CHECK(rdcv_stop() == RDCV_OK, "0115 inline span: stopped");
}

/* Test control models external dispatch, which owns the exclusion flags. */
static void test_service_irq_span(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    RDCV_RESERVATION irq;
    u32 f;
    prepare();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    p.Inventory[0].IfOffUs = p.Actual[0].IfOffUs = 500;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "0115 IRQ span fixture: armed");
        return;
    }
    f = cpu_save_cli();
    service_interrupt_depth++;
    if (rdcv_irq_span_begin(p.Inventory[0].Controller, &irq) == RDCV_OK) {
        fake_advance(p.SetIfOffUs + 40);
        rdcv_irq_span_end(p.Inventory[0].Controller, &irq);
        CHECK(service_limits(limits) && limits.SpanOverruns == 1 &&
              rdcv_irq_span_begin(p.Inventory[0].Controller, &irq) == RDCV_ERR_CLOCK &&
              !reservation_depth, "0115 IRQ span: dispatch overrun counted and next span refused");
    } else CHECK(0, "0115 IRQ span: dispatch admitted");
    service_interrupt_depth--;
    cpu_restore(f);
    CHECK(rdcv_stop() == RDCV_OK, "0115 IRQ span: stopped");
}

/* Test control, IF enabled. Legal anchor renewals cover the same wait
   across a full wrap of the reference's low word. */
static void test_service_long_interval(void)
{
    RDCV_CLOCK_PROFILE p;
    WAIT_SPAN span;
    u32 lower[2], i;
    double before, measured;
    prepare();
    service_profile(&p, 0x030A);
    p.MaxUncheckedUs = p.MaxSampleGapUs = 120000000UL;
    p.TransientPpm = 1;
    p.MeasurementPpm = 0;
    if (!service_admit(p) || rdcv_clock_stamp(&span.stamp) != RDCV_OK) {
        CHECK(0, "0115 long wait fixture: qualified epoch");
        return;
    }
    span.credit[0] = span.credit[1] = lower[0] = lower[1] = 0;
    before = fake_reference_us();
    for (i = 0; i < 44; i++) {
        fake_advance(100000000UL);
        if (rdcv_clock_check_live() != RDCV_OK || wait_lower(&span, lower) != RDCV_OK) break;
    }
    measured = lower[1] * 4294967296.0 + lower[0];
    CHECK(i == 44 && lower[1] == 1 && measured <= fake_reference_us() - before &&
          measured >= fake_reference_us() - before - 100,
          "0115 long wait: accumulating lower bounds survives a reference low-word wrap");
}

/* IF-enabled test control at depth zero, unlocked. */
static void test_callback_reservations(void)
{
    RDCV_CLOCK_PROFILE profile;
    unsigned i;
    prepare();
    service_profile(&profile, 0x030A);
    FAKE_ROOMY_CLOCK(&profile);
    service_tsc_select(&profile);
    if (!service_admit(profile) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "0115 callback reservations: fixture armed");
        return;
    }
    b_probe = 1;
    b_mode = B_WAIT_EX;
    b_ms = 6;
    rdcv_wake();
    vxd_event(0, NULL);
    CHECK(b_reserved_segments == 1 && w.state == W_PARKED,
          "0115 callback reservations: worker enters reserved and then parks");
    for (i = 0; i < 12 && !b_done; i++) {
        fake_advance(1000);
        vxd_event(0, NULL);
    }
    CHECK(b_reserved_segments == 2 && b_done && b_ret == RDCV_WAIT_ELAPSED,
          "0115 callback reservations: resumed segment owns a new reservation");
}

/* IF-enabled test control, unlocked and outside the work stack. */
static void test_unreserved_wait(void)
{
    RDCV_CLOCK_PROFILE profile;
    RDCV_CLOCK_LIMITS limits;
    u32 cfg_before;
    prepare();
    service_profile(&profile, 0x030A);
    service_tsc_select(&profile);
    fake_nfn = 1;
    fake_fn[0].bus = 2;
    fake_fn[0].dev = 4;
    fake_fn[0].fn = 1;
    fake_fn[0].cfg[0] = 0x12348086UL;
    fake_fn[0].cfg[1] = 0xDEAD0007UL;
    fake_fn[0].cfg[2] = 0x0C030001UL;
    fake_fn[0].cfg[3] = 0;
    profile.Inventory[0].PciAddress = profile.Actual[0].PciAddress = 0x221;
    cfg_before = fake_fn[0].cfg[1];
    if (!service_admit(profile) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "0115 unreserved wait: fixture armed");
        return;
    }
    CHECK(rdcv_wait_ex(NULL, 0, NULL, 0) == RDCV_WAIT_FAULT &&
          service_limits(limits) && limits.Status.Reason == RDCV_CLOCK_UNRESERVED && !running &&
          fake_fn[0].cfg[1] == (cfg_before & ~4UL),
          "0115 unreserved wait: no off-stack elapsed success");
}

/* Fake core, IF enabled and no interrupt depth, inside its direct SYNC call. */
static void probe_sync_lock(void)
{
    u32 f = rdcv_lock_reserved();
    CHECK(f & 0x200, "0115 direct core lock: reserved lock saves caller flags");
    CHECK(!(cpu_flags() & 0x200), "0115 direct core lock: IF excluded");
    rdcv_unlock_reserved(f);
}

/* Test control with IF enabled, no contract lock or interrupt depth except
   during the modeled pair of IRQ dispatches. */
static void test_sync_irq_reservation(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION call, irq;
    u32 f;
    prepare();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    p.Inventory[0].IfOffUs = p.Actual[0].IfOffUs = 400;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK ||
        rdcv_sync_begin() != RDCV_OK) {
        CHECK(0, "0115 direct reservation: armed with synchronous guard");
        return;
    }
    fake_advance((u32)fake_period_us() + 1);
    if (rdcv_reserve_begin(RDCV_RESERVE_SYNC, 0, p.CallbackUs, &call) == RDCV_OK) {
        f = cpu_save_cli();
        service_interrupt_depth++;
        if (rdcv_irq_span_begin(p.Inventory[0].Controller, &irq) == RDCV_OK) {
            CHECK(irq.Slot > call.Slot, "0115 direct reservation: IRQ nests over SYNC");
            fake_advance(p.SetIfOffUs / 2);
            rdcv_irq_span_end(p.Inventory[0].Controller, &irq);
            CHECK(rdcv_irq_span_begin(p.Inventory[0].Controller, &irq) == RDCV_ERR_CLOCK &&
                  reservation_depth == 1,
                  "0115 IRQ reservations: adjacent interrupts share one exclusion ceiling");
        } else CHECK(0, "0115 direct reservation: first nested IRQ admitted");
        service_interrupt_depth--;
        cpu_restore(f);
        probe_sync_lock();
        rdcv_reserve_end(&call);
    } else CHECK(0, "0115 direct reservation: SYNC admitted before a direct call");
}

/* IF-enabled test control between IRQs. Starve IRQ0 or allow the modeled
   IRQ0 service, with or without an explicit control sample. */
static void test_irq0_between_dispatches(int observe)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION irq;
    u32 f, pass;
    int admitted;
    prepare();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    p.Inventory[0].IfOffUs = p.Actual[0].IfOffUs = 400;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "IRQ0 service fixture: armed");
        return;
    }
    fake_irq0_req = observe == 0;
    if (!observe) fake_pic_mask |= 1;
    for (pass = 0; pass != 3; pass++) {
        f = cpu_save_cli();
        service_interrupt_depth++;
        admitted = rdcv_irq_span_begin(p.Inventory[0].Controller, &irq) == RDCV_OK;
        if (observe || pass == 0)
            CHECK(admitted, observe == 2 ?
                  "modeled IRQ0 service releases the merged span without a control sample" :
                  "verified IRQ0 service between dispatches releases the merged span");
        else CHECK(!admitted && !reservation_depth,
                   "unobserved IRQ0 gap does not authorize another controller dispatch");
        if (admitted) {
            fake_advance(100);
            rdcv_irq_span_end(p.Inventory[0].Controller, &irq);
        }
        service_interrupt_depth--;
        cpu_restore(f);
        fake_advance(1100);
        if (observe == 1) CHECK(rdcv_clock_check_live() == RDCV_OK, "IRQ0 service fixture: clean sample");
    }
}

/* IF-enabled test control at depth zero, unlocked. */
int main(void)
{
    test_callback_reservations();
    test_unreserved_wait();
    test_sync_irq_reservation();
    test_irq0_between_dispatches(0);
    test_irq0_between_dispatches(1);
    test_irq0_between_dispatches(2);
    test_service_wait(0, 0);
    test_service_wait(0, 1);
    test_service_wait(1, 0);
    test_service_wait(1, 1);
    test_service_signal(0);
    test_service_signal(1);
    test_service_lock();
    test_service_lock_window();
    test_service_inline_span();
    test_service_irq_span();
    test_service_long_interval();
    (void)fake_run_ms;
    test_deferred();
    test_parked_sleep();
    test_park_at_once();
    test_budget();
    test_parked_event();
    test_idle();
    test_work_end();
    test_long_sleep();
    test_long_rate();
    test_span_arithmetic();
    test_inline();
    test_held_back();
    test_caught_up();
    test_locked_on_stack();
    test_lock();
    printf("test_vxd_exec: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
