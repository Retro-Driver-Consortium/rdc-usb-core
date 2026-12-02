/* test_vxd_defer.c - the VxD helpers' deadlines and the stop's drain (design record
   0035, section 3.9; its section 9, test_vxd_defer.c).

   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

   Written new. hostlib/vxd's sources on the fakes (vxdfake/all.h), the worker on a
   real work stack through the real switch: an earlier request replacing the
   outstanding one and a later one ignored; the one-shot time-out armed from the
   pump's end for the earliest slot and re-armed when that changes; a request made
   from inside a slot's run kept for the next pump; a request made through a nested
   entry; a wait on the work stack serving a due slot without running the worker or
   nesting; the clock's wrap; a close, and the stop with an event still scheduled
   and a time-out callback part way through, nothing run for a closed slot. Exit 0
   when every check holds. */
#define VXD_FAKE_COUNT_TIMERS
#include "vxdfake/all.h"

static u32 t_runs[RDCV_DEFER_SLOTS];
static u32 t_run_at[RDCV_DEFER_SLOTS];
static u32 t_run_ev[2];                 /* the pump (events) of slot 0's first two runs */
static u32 t_passes, t_sleep, t_in_wait, t_ran_in_wait, t_worker_state_in_run;
static int t_rerequest;                 /* slot 0's run asks again for now */
static int t_nest_in_deferred;
static u32 t_depth, t_nested_bad;

static void body(void)
{
    for (;;) {
        rdcv_pass_begin();
        t_passes++;
        if (t_sleep) {
            t_in_wait = 1;
            rdcv_sleep(t_sleep);
            t_in_wait = 0;
        }
        rdcv_pass_end();
        rdcv_yield();
    }
}

static void defer_run(u32 s)
{
    if (t_depth) t_nested_bad++;
    t_depth++;
    if (s == 0 && t_runs[0] < 2) t_run_ev[t_runs[0]] = events;
    t_runs[s]++;
    t_run_at[s] = rdcv_ms();
    if (t_in_wait) t_ran_in_wait++;
    t_worker_state_in_run = w.state;
    if (s == 0 && t_rerequest) {
        t_rerequest = 0;
        CHECK(rdcv_defer_at(0, rdcv_ms()) == 1, "a request from inside the run kept");
    }
    t_depth--;
}

static void deferred(void)
{
    if (t_depth) t_nested_bad++;
    t_depth++;
    if (t_nest_in_deferred) {
        t_nest_in_deferred = 0;
        vxd_event(0, NULL);                     /* nested: owed */
        CHECK(rdcv_defer_at(3, rdcv_ms()) == 1, "a request made beside a nested entry kept");
    }
    t_depth--;
}

static void start(void)
{
    vxd_reset();
    memset(t_runs, 0, sizeof(t_runs));
    t_passes = t_sleep = t_in_wait = t_ran_in_wait = 0;
    t_rerequest = t_nest_in_deferred = 0;
    t_depth = t_nested_bad = 0;
    t_host(body);
    th.defer_run = defer_run;
    th.deferred = deferred;
    rdcv_init(&th);
    CHECK(rdcv_prepare() == RDCV_OK, "prepare");
    CHECK(rdcv_arm() == RDCV_OK, "arm");
    rdcv_deferred_ready(1);
    fake_run_ms(30);
}

static void test_earliest(void)
{
    u32 now;
    start();
    now = rdcv_ms();
    CHECK(rdcv_defer_at(0, now + 100) == 1, "a first request kept");
    CHECK(rdcv_defer_at(0, now + 50) == 1, "an earlier one replaces it");
    CHECK(rdcv_defer_at(0, now + 80) == 0, "a later one ignored");
    CHECK(rdcv_defer_at(0, now + 50) == 0, "the same time ignored");
    CHECK(slot[0].due == now + 50, "the earliest outstanding");
    CHECK(rdcv_defer_at(RDCV_DEFER_SLOTS, now) == -1, "a slot outside the table refused");
    CHECK(fake_set_defer == 0, "nothing armed from the request itself");
    /* the pump's end arms the one-shot time-out for it */
    fake_run_ms(1);
    CHECK(fake_timers_of((void *)thk_defer) == 1, "the deadline's time-out armed at the pump's end");
    CHECK(defer_for == now + 50, "for the earliest slot");
    /* an earlier slot re-arms it; the old one cancelled */
    CHECK(rdcv_defer_at(1, now + 20) == 1, "a second slot's earlier request");
    fake_run_ms(1);
    CHECK(fake_timers_of((void *)thk_defer) == 1, "still one deadline time-out");
    CHECK(defer_for == now + 20, "re-armed for the new earliest");
    CHECK(fake_bad_cancel == 0, "the old time-out cancelled while outstanding");
    fake_run_ms(100);
    CHECK(t_runs[1] == 1 && t_runs[0] == 1, "each slot run once");
    CHECK((s32)(t_run_at[1] - (now + 20)) >= 0 && (s32)(t_run_at[0] - (now + 50)) >= 0, "never early");
    CHECK((s32)(t_run_at[1] - (now + 20)) <= 3, "slot 1 run within a few milliseconds of its time");
    CHECK(fake_timers_of((void *)thk_defer) == 0, "no deadline time-out left with nothing outstanding");
    CHECK(t_nested_bad == 0, "nothing nested");
}

static void test_rerequest(void)
{
    u32 now, runs;
    start();
    now = rdcv_ms();
    t_rerequest = 1;
    CHECK(rdcv_defer_at(0, now + 5) == 1, "a request");
    for (runs = 0; runs < 20 && t_runs[0] < 2; runs++) fake_run_ms(1);
    CHECK(t_runs[0] == 2, "the slot run, and run again for the request made inside its run");
    CHECK(t_run_ev[1] > t_run_ev[0], "the second run in a later pump, not in the pump of the first");
    CHECK(slot[0].state == SLOT_OPEN, "nothing outstanding after it");
    CHECK(t_nested_bad == 0, "nothing nested");
}

static void test_nested_entry(void)
{
    start();
    t_nest_in_deferred = 1;
    fake_us += 1000;
    vxd_event(0, NULL);
    fake_run_ms(3);
    CHECK(t_runs[3] == 1, "a request made with a nested entry run by the owed work or the next pump");
    CHECK(owed == 0 && busy == 0 && active == 0, "the guard given back");
    CHECK(t_nested_bad == 0, "nothing nested");
}

static void test_wait_serves(void)
{
    start();
    t_sleep = 20;
    th.budget_ms = 1000;        /* the wait stays inline in its pump: no park */
    budget_fine = th.budget_ms * rdcv_fine_per_ms();
    rdcv_wake();
    CHECK(rdcv_defer_at(2, rdcv_ms() + 5) == 1, "a request");
    fake_us += 1000;
    vxd_event(0, NULL);
    CHECK(t_runs[2] == 1, "the wait served the due slot");
    CHECK(t_ran_in_wait == 1, "inside the worker's wait");
    CHECK(t_worker_state_in_run == W_RUNNING, "the worker not resumed for it: it was running its wait");
    CHECK(t_nested_bad == 0 && owed == 0, "no nested pump, nothing owed");
}

static void test_wrap(void)
{
    u32 base;
    start();
    ms_now = 0xFFFFFFF0UL;      /* the millisecond count about to wrap */
    base = rdcv_ms();
    CHECK(rdcv_defer_at(4, base + 30) == 1, "a request past the wrap");
    CHECK(rdcv_defer_at(4, base + 40) == 0, "a later one past the wrap ignored");
    CHECK(rdcv_defer_at(4, base + 10) == 1, "an earlier one before the wrap kept");
    fake_run_ms(1);
    CHECK(fake_set_defer_ms >= 8 && fake_set_defer_ms <= 10, "armed for the time left, across the wrap");
    fake_run_ms(5);
    CHECK(t_runs[4] == 0, "not run before its time");
    fake_run_ms(30);
    CHECK(t_runs[4] == 1, "run once its time has come, across the wrap");
    CHECK((s32)(t_run_at[4] - (base + 10)) >= 0, "never early across the wrap");
}

static u32 t_hook_n, t_hook_at, t_stop_in_hook, t_stop_answer;
static void hook_stop(void)
{
    if (++t_hook_n == t_hook_at) {
        t_stop_in_hook = 1;
        t_stop_answer = (u32)rdcv_stop();
    }
}

static void test_close_and_stop(void)
{
    u32 now, sets, sch;
    start();
    now = rdcv_ms();
    CHECK(rdcv_defer_at(5, now + 50) == 1, "a request");
    fake_run_ms(1);
    rdcv_defer_close(5);
    CHECK(rdcv_defer_at(5, now + 10) == -1, "a request to a closed slot refused");
    fake_run_ms(80);
    CHECK(t_runs[5] == 0, "nothing run for a closed slot");
    CHECK(fake_timers_of((void *)thk_defer) == 0, "its time-out cancelled at a pump's end");
    /* the stop with an event still scheduled and a deadline outstanding */
    CHECK(rdcv_defer_at(6, rdcv_ms() + 40) == 1, "another request");
    fake_run_ms(1);
    rdcv_kick();
    CHECK(fake_nev == 1 && fake_timers_of((void *)thk_defer) == 1, "an event scheduled, a deadline armed");
    CHECK(rdcv_stop() == RDCV_OK, "the stop drained");
    CHECK(fake_nev == 0 && fake_timers_of((void *)thk_defer) == 0 && fake_timers_of((void *)thk_timer) == 0,
          "the event, the deadline and the period cancelled");
    CHECK(fake_bad_cancel == 0, "only handles outstanding cancelled");
    sets = fake_sets;
    sch = fake_schedules;
    fake_run_ms(100);
    CHECK(t_runs[6] == 0, "nothing run after the stop");
    CHECK(fake_sets == sets && fake_schedules == sch, "nothing armed or scheduled after the stop");
    /* a stop made while a time-out's callback is part way through: refused,
       nothing to be given back, and nothing scheduled after its flag */
    start();
    t_hook_n = 0;
    t_hook_at = 1;
    t_stop_in_hook = 0;
    fake_irq_hook = hook_stop;
    fake_eflags = 0x202;
    vxd_event(0, NULL);         /* the hook runs where the event puts IF back, active raised */
    fake_irq_hook = NULL;
    CHECK(t_stop_in_hook && (s32)t_stop_answer == RDCV_ERR_ACTIVE,
          "a stop inside a callback finds it active: nothing to be given back");
    CHECK(active == 0 && running == 0, "the callback ends, admission closed");
    sets = fake_sets;
    sch = fake_schedules;
    vxd_timer(0, NULL);
    rdcv_kick();
    CHECK(fake_sets == sets && fake_schedules == sch, "nothing armed or scheduled after the flag");
}

/* a request accepted at each point where interrupts come back on while a pump
   holds its guard (it schedules nothing itself): the pump's end always sees it,
   arming the deadline's time-out or scheduling the event */
static u32 t_gap_at, t_gap_n, t_gap_hit;
static void hook_gap(void)
{
    if (!busy || ++t_gap_n != t_gap_at) return;
    t_gap_hit = 1;
    CHECK(rdcv_defer_at(7, rdcv_ms() + 5) == 1, "the request accepted inside the pump");
}

static void test_guard_gap(void)
{
    u32 k;
    char msg[112];
    for (k = 1; k <= 60; k++) {
        start();
        fake_nev = 0;
        t_gap_at = k;
        t_gap_n = t_gap_hit = 0;
        fake_irq_hook = hook_gap;
        fake_us += 1000;
        vxd_event(0, NULL);
        fake_irq_hook = NULL;
        if (!t_gap_hit) break;
        sprintf(msg, "a request at point %u of a pump: its time-out armed or the event scheduled", k);
        CHECK(slot[7].state != SLOT_PENDING || defer_handle != 0 || event_handle != 0, msg);
        fake_run_ms(20);
        sprintf(msg, "a request at point %u of a pump: run", k);
        CHECK(t_runs[7] == 1, msg);
    }
    CHECK(k > 3, "the pump has points where interrupts come back on while it holds its guard");
}

int main(void)
{
    test_earliest();
    test_rerequest();
    test_nested_entry();
    test_wait_serves();
    test_wrap();
    test_close_and_stop();
    test_guard_gap();
    printf("test_vxd_defer: %d failures\n", fails);
    return fails ? 1 : 0;
}
