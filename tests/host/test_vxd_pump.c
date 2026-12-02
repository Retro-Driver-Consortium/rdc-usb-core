/* test_vxd_pump.c - the VxD helpers' one pump and its guard (design record 0035,
   section 3.8; its section 9, test_vxd_pump.c).

   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

   Written new. hostlib/vxd's sources on the fakes (vxdfake/all.h), the worker on a
   real work stack through the real switch (rdcvswt.asm, assembled for the build
   host): the pump entered from the global event, from a host's synchronous entry
   and by the stop; a nested entry attempted from each callback; the time-out and a
   kick delivered at each point where interrupts come back on inside the event;
   rdcv_pump_until on its request and on its time-out, with the longest length, and
   with admission closed while it runs; the pump before rdcv_arm and after
   rdcv_stop. Exit 0 when every check holds. */
#define VXD_FAKE_COUNT_TIMERS
#include "vxdfake/all.h"

static u32 t_passes, t_sleep;
static u32 t_deferred, t_after, t_inline, t_depth, t_nested_bad;
static int t_nest_from;                 /* 1 deferred, 2 inline_poll, 3 after_event, 4 logf */
static int t_nest_done;
static int t_sync_from_after;
static int t_sync_answer;
static u32 t_call_t0_seen, t_call_t0_after;
static u32 t_busy_seen, t_sync_held_seen, t_active_seen;

/* a forwarded request in the host's static storage, and the caller's buffer */
static volatile int t_req, t_req_done, t_req_never;
static int t_copied_back, t_dropped;
static char t_caller_buf[16];

static void nest(int from)
{
    if (t_nest_from == from && !t_nest_done) {
        t_nest_done = 1;
        t_call_t0_seen = w.call_t0;
        vxd_event(0, NULL);
        t_call_t0_after = w.call_t0;
    }
}

static void body(void)
{
    for (;;) {
        rdcv_pass_begin();
        t_passes++;
        if (t_req && !t_req_never) {
            t_req = 0;
            t_req_done = 1;
        }
        if (t_sleep) rdcv_sleep(t_sleep);
        if (t_nest_from == 4 && !t_nest_done) rdcv_figures("in a pass");
        rdcv_pass_end();
        rdcv_yield();
    }
}

static void deferred(void)
{
    if (t_depth) t_nested_bad++;
    if (w.state == W_RUNNING) t_nested_bad++;
    t_depth++;
    t_deferred++;
    nest(1);
    t_depth--;
}

static void inline_poll(void)
{
    if (t_depth) t_nested_bad++;
    t_depth++;
    t_inline++;
    nest(2);
    t_depth--;
}

static void after_event(void)
{
    if (t_depth) t_nested_bad++;
    t_depth++;
    t_after++;
    nest(3);
    if (t_sync_from_after) {
        t_busy_seen = busy;
        t_sync_answer = rdcv_sync_begin();
        t_sync_held_seen = sync_held;
        t_active_seen = active;
        t_sync_from_after = 0;
    }
    t_depth--;
}

static void log_hook(void)
{
    nest(4);
}

static void start(void)
{
    vxd_reset();
    t_passes = t_sleep = t_deferred = t_after = t_inline = t_depth = t_nested_bad = 0;
    t_nest_from = t_nest_done = 0;
    t_req = t_req_done = t_req_never = 0;
    t_copied_back = t_dropped = 0;
    t_host(body);
    th.deferred = deferred;
    th.inline_poll = inline_poll;
    th.after_event = after_event;
    rdcv_init(&th);
    CHECK(rdcv_prepare() == RDCV_OK, "prepare");
}

/* the outermost pump entered from the event, as VMM would call it */
static void one_event(void)
{
    fake_us += 1000;            /* a new millisecond: the deferred run is due */
    vxd_event(0, NULL);
}

static void test_runs(void)
{
    start();
    CHECK(rdcv_arm() == RDCV_OK, "arm");
    rdcv_deferred_ready(1);
    t_sleep = 5;
    fake_run_ms(400);
    CHECK(t_passes >= 3, "the worker ran its passes");
    CHECK(t_deferred > 0, "the deferred run ran");
    CHECK(t_after > 0, "after_event ran");
    CHECK(t_nested_bad == 0, "nothing ran nested, the deferred run never with the worker running");
    CHECK(fake_ev_max <= 1, "never two events queued");
    CHECK(fake_timers_of((void *)thk_timer) == 1, "one periodic time-out");
    CHECK(w.canary_bad == 0, "the canary intact");
    CHECK(busy == 0 && active == 0, "the guard given back, no entry active");
}

static void test_nested(int from, const char *what)
{
    char msg[128];
    start();
    CHECK(rdcv_arm() == RDCV_OK, "arm");
    rdcv_deferred_ready(1);
    if (from == 2) t_sleep = 3;
    fake_run_ms(30);             /* the worker started and between passes */
    t_log_hook = log_hook;
    th.budget_ms = 1000;         /* owed work run by the outer pump */
    budget_fine = th.budget_ms * rdcv_fine_per_ms();
    t_nest_from = from;
    rdcv_wake();
    fake_nev = 0;
    one_event();
    fake_run_ms(20);
    sprintf(msg, "a nested pump from %s: attempted", what);
    CHECK(t_nest_done, msg);
    sprintf(msg, "a nested pump from %s: nothing ran nested", what);
    CHECK(t_nested_bad == 0, msg);
    sprintf(msg, "a nested pump from %s: the budget not reset", what);
    CHECK(t_call_t0_seen == t_call_t0_after, msg);
    sprintf(msg, "a nested pump from %s: owed work run or left, the guard given back", what);
    CHECK(owed == 0 && busy == 0 && active == 0, msg);
    CHECK(fake_ev_max <= 1, "never two events queued");
}

/* with no budget left the owed work is left to an event the pump schedules */
static void test_owed_to_event(void)
{
    start();
    CHECK(rdcv_arm() == RDCV_OK, "arm");
    rdcv_deferred_ready(1);
    fake_run_ms(30);
    th.budget_ms = 0;
    budget_fine = 0;
    t_nest_from = 1;
    fake_nev = 0;
    one_event();
    CHECK(t_nest_done, "the nested entry attempted");
    CHECK(fake_nev == 1, "the owed work left to one event");
    CHECK(owed == 0 && busy == 0, "nothing owed after the pump, the guard given back");
}

static void test_sync_inside(void)
{
    u32 before_ev;
    start();
    CHECK(rdcv_arm() == RDCV_OK, "arm");
    fake_run_ms(30);
    memset(t_caller_buf, 0x5A, sizeof(t_caller_buf));
    t_sync_from_after = 1;
    before_ev = events;
    one_event();
    CHECK(t_sync_answer == RDCV_ERR_BUSY, "rdcv_sync_begin inside a pump answers busy");
    CHECK(t_busy_seen == 1 && t_sync_held_seen == 0, "the guard unchanged, not taken for the caller");
    CHECK(t_active_seen == 1, "the active count unchanged by the refusal");
    CHECK(t_caller_buf[0] == 0x5A && t_caller_buf[15] == 0x5A, "the caller's buffer untouched");
    CHECK(events == before_ev + 1, "one pass, no more");
    CHECK(busy == 0 && sync_held == 0 && active == 0, "all given back after the event");
}

static void test_stop(void)
{
    u32 sets, sch, d;
    start();
    CHECK(rdcv_arm() == RDCV_OK, "arm");
    rdcv_deferred_ready(1);
    fake_run_ms(50);
    rdcv_kick();
    CHECK(rdcv_stop() == RDCV_OK, "the stop drained");
    CHECK(fake_timers_of((void *)thk_timer) == 0, "the periodic time-out cancelled");
    CHECK(fake_nev == 0, "the event cancelled");
    CHECK(fake_bad_cancel == 0, "nothing cancelled that was not outstanding");
    sets = fake_sets;
    sch = fake_schedules;
    d = t_deferred;
    rdcv_kick();
    vxd_timer(0, NULL);
    vxd_defer(0, NULL);
    vxd_event(0, NULL);
    CHECK(rdcv_sync_begin() == RDCV_ERR_BUSY, "the synchronous entry refused after the stop");
    CHECK(rdcv_defer_at(0, rdcv_ms()) == 1, "a deadline may be asked");
    vxd_event(0, NULL);
    CHECK(fake_sets == sets && fake_schedules == sch, "after the stop nothing armed or scheduled by any path");
    CHECK(t_deferred == d, "after the stop the pump runs nothing");
    CHECK(rdcv_stop() == RDCV_ERR_STATE, "a second stop refused");
}

static void test_before_arm(void)
{
    start();
    rdcv_deferred_ready(1);
    vxd_event(0, NULL);
    CHECK(events == 0 && t_deferred == 0 && t_passes == 0, "before rdcv_arm the pump runs nothing");
    CHECK(rdcv_sync_begin() == RDCV_ERR_BUSY, "the synchronous entry refused before the arm");
    CHECK(fake_sets == 0 && fake_schedules == 0, "rdcv_prepare armed and scheduled nothing");
}

/* the active count held across each entry from VMM */
static u32 t_hook_active, t_hook_calls;
static void hook_active(void)
{
    t_hook_calls++;
    if (active > t_hook_active) t_hook_active = active;
}

static void test_active(void)
{
    start();
    CHECK(rdcv_arm() == RDCV_OK, "arm");
    fake_run_ms(30);
    t_hook_active = t_hook_calls = 0;
    fake_irq_hook = hook_active;
    one_event();
    fake_irq_hook = NULL;
    CHECK(t_hook_calls > 0 && t_hook_active == 1, "the event counted active while it touches the state");
    CHECK(active == 0, "and the count lowered at its end");
    t_hook_active = t_hook_calls = 0;
    fake_irq_hook = hook_active;
    vxd_defer(0, NULL);
    fake_irq_hook = NULL;
    CHECK(active == 0, "the deadline's time-out lowers the count");
}

/* a time-out and a kick delivered at the k-th point where interrupts come back
   on inside the event: no event lost, none doubled */
static u32 t_irq_at, t_irq_n, t_irq_hit;
static void hook_timer_kick(void)
{
    int i;
    if (++t_irq_n != t_irq_at) return;
    t_irq_hit = 1;
    for (i = 0; i < FAKE_TIMERS; i++)
        if (fake_tmr[i].handle != 0 && fake_tmr[i].func == (void *)thk_timer) {
            fake_tmr[i].handle = 0;
            vxd_timer(0, NULL);
            break;
        }
    rdcv_kick();
}

static void test_irq_points(void)
{
    u32 k;
    char msg[96];
    for (k = 1; k <= 40; k++) {
        start();
        CHECK(rdcv_arm() == RDCV_OK, "arm");
        rdcv_deferred_ready(1);
        t_sleep = 1;
        fake_run_ms(25);
        fake_nev = 0;
        t_irq_at = k;
        t_irq_n = t_irq_hit = 0;
        fake_irq_hook = hook_timer_kick;
        one_event();
        fake_irq_hook = NULL;
        if (!t_irq_hit) break;          /* past the event's last point */
        sprintf(msg, "an interrupt at point %u: one event queued, not lost, not doubled", k);
        CHECK(fake_nev == 1 && fake_ev_max <= 1, msg);
        sprintf(msg, "an interrupt at point %u: one periodic time-out", k);
        CHECK(fake_timers_of((void *)thk_timer) == 1, msg);
        sprintf(msg, "an interrupt at point %u: the handle names the event queued", k);
        CHECK(event_handle == fake_ev[0], msg);
    }
    CHECK(k > 3, "the event has points where interrupts come back on");
}

static int req_done(void *ctx)
{
    (void)ctx;
    if (t_req_done) {
        memcpy(t_caller_buf, "done", 5);
        t_copied_back = 1;
        return 1;
    }
    return 0;
}

static void req_expire(void *ctx)
{
    (void)ctx;
    t_dropped = 1;
}

static void test_pump_until(void)
{
    int r;
    start();
    CHECK(rdcv_arm() == RDCV_OK, "arm");
    rdcv_deferred_ready(1);
    fake_run_ms(30);
    CHECK(rdcv_pump_until(req_done, req_expire, NULL, 10) == RDCV_ERR_STATE, "no pump before rdcv_sync_begin");
    CHECK(rdcv_sync_begin() == RDCV_OK, "the synchronous entry admitted");
    CHECK(rdcv_sync_begin() == RDCV_ERR_BUSY, "a second one refused while it holds the guard");
    t_req = 1;
    rdcv_wake();
    r = rdcv_pump_until(req_done, req_expire, NULL, 50);
    CHECK(r == 1 && t_copied_back && !t_dropped, "rdcv_pump_until ends on its request");
    CHECK(busy == 0 && sync_held == 0 && active == 0, "the guard given back");
    /* a request that never completes: its time-out, the copy back dropped */
    memset(t_caller_buf, 0x5A, sizeof(t_caller_buf));
    t_copied_back = t_dropped = 0;
    t_req_done = 0;
    t_req = 1;
    t_req_never = 1;
    CHECK(rdcv_sync_begin() == RDCV_OK, "admitted again");
    rdcv_wake();
    r = rdcv_pump_until(req_done, req_expire, NULL, 20);
    CHECK(r == 0 && t_dropped && !t_copied_back, "rdcv_pump_until ends on its time-out, expire called");
    CHECK(t_caller_buf[0] == 0x5A, "nothing copied to the caller after the time-out");
    CHECK(busy == 0 && sync_held == 0 && active == 0, "the guard given back after the time-out");
    /* a completion after it writes nothing to the caller: no pump calls req_done */
    t_req_never = 0;
    fake_run_ms(300);
    CHECK(t_caller_buf[0] == 0x5A, "a later pump does not reach the caller's buffer");
}

/* the time-out on a count a timer period behind with no request standing, caught
   up 3 ms in (question 1258): with the time-stamp counter, not before its length */
static void test_pump_until_caught_up(void)
{
    int r;
    u32 t0;
    start();
    fake_tsc_present = 1;
    rdcv_tsc_take(0);
    CHECK(rdcv_tsc_per_ms() != 0 && rdcv_arm() == RDCV_OK, "the counter's rate taken, armed");
    rdcv_deferred_ready(1);
    fake_run_ms(30);
    t_copied_back = t_dropped = 0;
    t_req_done = 0;
    t_req = 1;
    t_req_never = 1;
    rdcv_ms();
    fake_us += 60000;
    fake_held_us = 54925;
    fake_held_quiet = 1;
    fake_serve_at = fake_us + 3000;
    CHECK(rdcv_sync_begin() == RDCV_OK, "admitted");
    rdcv_wake();
    t0 = fake_us;
    r = rdcv_pump_until(req_done, req_expire, NULL, 20);
    CHECK(r == 0 && t_dropped, "ended on its time-out");
    CHECK(fake_us - t0 >= 20000, "not before 20 ms of time, the catching up not counted");
    CHECK(rdcv_stats.tsc_held == 1, "held by the counter");
    fake_held_quiet = 0;
    t_req_never = 0;
}

/* the longest length, 0FFFFFFFFh ms, not read as passed: the request done at the
   50th look ends it; then admission closed (rdcv_exec_stop, as a stop from inside
   the entry) at the third look: rdcv_pump_until ends at once, expire called, 0
   answered, though its length is far off and its request would be done five looks
   later */
static u32 t_looks, t_done_at, t_close_at;
static int looks_done(void *ctx)
{
    (void)ctx;
    t_looks++;
    if (t_looks == t_close_at) rdcv_exec_stop();
    return t_looks >= t_done_at;
}

static void test_pump_until_closed(void)
{
    int r;
    start();
    CHECK(rdcv_arm() == RDCV_OK, "arm");
    rdcv_deferred_ready(1);
    fake_run_ms(30);
    t_looks = 0;
    t_done_at = 50;
    t_close_at = 0;
    CHECK(rdcv_sync_begin() == RDCV_OK, "admitted");
    r = rdcv_pump_until(looks_done, req_expire, NULL, 0xFFFFFFFFUL);
    CHECK(r == 1 && t_looks == 50 && !t_dropped, "0FFFFFFFFh ms: not ended before its request");
    CHECK(busy == 0 && sync_held == 0 && active == 0, "the guard given back");
    t_looks = 0;
    t_close_at = 3;
    t_done_at = 8;
    CHECK(rdcv_sync_begin() == RDCV_OK, "admitted again");
    r = rdcv_pump_until(looks_done, req_expire, NULL, 0xFFFFFFFFUL);
    CHECK(r == 0 && t_dropped, "admission closed: ended, expire called, 0 answered");
    CHECK(t_looks == 3, "at once: no look after the close");
    CHECK(busy == 0 && sync_held == 0 && active == 0, "the guard given back after the close");
    CHECK(fake_nev == 0 && fake_timers_of((void *)thk_timer) == 0 && fake_timers_of((void *)thk_defer) == 0,
          "nothing scheduled or armed at its exit");
    CHECK(rdcv_sync_begin() == RDCV_ERR_BUSY, "a later entry refused");
}

int main(void)
{
    test_runs();
    test_nested(1, "deferred");
    test_nested(2, "inline_poll");
    test_nested(3, "after_event");
    test_nested(4, "logf");
    test_owed_to_event();
    test_sync_inside();
    test_stop();
    test_before_arm();
    test_active();
    test_irq_points();
    test_pump_until();
    test_pump_until_caught_up();
    test_pump_until_closed();
    printf("test_vxd_pump: %d failures\n", fails);
    return fails ? 1 : 0;
}
