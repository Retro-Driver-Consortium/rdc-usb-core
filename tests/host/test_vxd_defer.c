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
#define VXD_FAKE_EXCLUSION_END
#include "vxdfake/all.h"
#include "vxdfake/service.h"

static u32 t_runs[RDCV_DEFER_SLOTS];
static u32 t_run_at[RDCV_DEFER_SLOTS];
static double t_run_ref[RDCV_DEFER_SLOTS];
static u32 t_defer_burn;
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
    t_run_ref[s] = fake_reference_us();
    if (s == 0) fake_advance(t_defer_burn);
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

static void prepare(void)
{
    vxd_reset();
    memset(t_runs, 0, sizeof(t_runs));
    t_passes = t_sleep = t_in_wait = t_ran_in_wait = 0;
    t_rerequest = t_nest_in_deferred = 0;
    t_defer_burn = 0;
    t_depth = t_nested_bad = 0;
    t_host(body);
    th.defer_run = defer_run;
    th.deferred = deferred;
    rdcv_init(&th);
    CHECK(rdcv_prepare() == RDCV_OK, "prepare");
}

static void start(void)
{
    prepare();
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
    CHECK(rdcv_defer_at(5, base + 30) == 1, "a separate slot spans the wrap");
    fake_run_ms(1);
    CHECK(!t_runs[5], "wrapped legacy deadline is not due before rollover");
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


/* Test control, IF enabled except during the modeled timer hold. */
static void test_service_deadline(int wrap)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_ELAPSED origin;
    u32 t, due, stamp_due[2], f, delay_ms = 30;
    double epoch_after;
    int admitted;

    prepare();
    service_profile(&p, 0x030A);
    FAKE_ROOMY_CLOCK(&p);
    service_tsc_select(&p);
    if (wrap) fake_us = 0xFFFE5550UL;
    fake_service_rt_offset = 0xFFFDCC00UL;
    admitted = service_admit(p);
    CHECK(admitted, "0115 one-shot fixture: verified qualification");
    if (!admitted) return;
    epoch_after = fake_reference_us();
    CHECK(rdcv_arm() == RDCV_OK, "0115 one-shot: armed");
    fake_advance(975);
    rdcv_deferred_ready(1);
    CHECK(service_read(origin), "0115 one-shot: epoch readable");
    t = fake_us;
    due = origin.ClockMs + delay_ms;
    rdcv_defer_record(0, delay_ms);
    CHECK(slot[0].state == SLOT_PENDING && slot[0].proved, "0115 one-shot: due point queued");
    stamp_due[0] = slot[0].due_count[0];
    stamp_due[1] = slot[0].due_count[1];
    vxd_event(0, NULL);
    CHECK(fake_timers_of((void *)thk_defer) == 1, "0115 one-shot: deadline armed");
    f = cpu_save_cli();
    fake_service_generation++;
    fake_irq0_req = 1;
    fake_advance(8007);
    fake_held_us = 6000;
    fake_serve_at = fake_us + 7000;
    fake_held_quiet = 1;
    fake_service_flags |= RDCV_CLOCK_CATCHUP_PENDING;
    fake_irq0_req = 0;
    cpu_restore(f);
    vxd_event(0, NULL);                 /* deliver the heartbeat deferred by the hold */
    fake_advance(7100);
    fake_service_flags = RDCV_CLOCK_IRQ0_VERIFIED;
    vxd_event(0, NULL);
    fake_advance(p.ConvergenceUs + 100);
    vxd_event(0, NULL);
    vxd_event(0, NULL);
    CHECK(t_runs[0] == 0 && slot[0].due_count[0] == stamp_due[0] &&
          slot[0].due_count[1] == stamp_due[1],
          "0115 deadline minimum: pending due value survives wrap, hold and reconciliation");
    CHECK(fake_us - t < delay_ms * 1000, "0115 one-shot: recovery finished before the due value");
    if (fake_us - t < delay_ms * 1000)
        fake_run_ms(delay_ms + 6 - (fake_us - t) / 1000);
    fake_fire_timers();
    fake_run_events();
    CHECK(t_runs[0] == 1 && (s32)(t_run_at[0] - due) >= 0 &&
          fake_timers_of((void *)thk_defer) == 0,
          "0115 one-shot: elapsed deadline runs once and retires its timer");
    CHECK(t_runs[0] == 1 && t_run_ref[0] >= epoch_after + delay_ms * 1000UL - 4,
          "0115 deadline minimum: independent epoch bounds execution");
    CHECK(rdcv_stop() == RDCV_OK, "0115 one-shot: stopped");
}

static u32 live_slice_scans;

/* IF clear after admitting a deadline scan. */
static void count_live_slice_scan(void)
{
    if (in_poll) live_slice_scans++;
}

/* Test control, IF enabled. The next due slot stays pending once the
   previous callback leaves less than its independently admitted ceiling. */
static void test_service_defer_slice(void)
{
    RDCV_CLOCK_PROFILE p;
    prepare();
    service_profile(&p, 0x030A);
    FAKE_ROOMY_CLOCK(&p);
    service_tsc_select(&p);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "0115 defer slice fixture: armed");
        return;
    }
    t_defer_burn = 1100;
    rdcv_defer_record(0, 0);
    rdcv_defer_record(1, 0);
    fake_nev = 0;
    live_slice_scans = 0;
    fake_scan_admitted = count_live_slice_scan;
    vxd_event(0, NULL);
    fake_scan_admitted = NULL;
    CHECK(live_slice_scans == 1,
          "0115 defer slice: no second scan once its budget is spent");
    CHECK(t_runs[0] == 1 && !t_runs[1],
          "0115 defer slice: another callback needs its own admission");
    fake_run_ms(th.period_ms);
    CHECK(t_runs[1] == 1, "0115 defer slice: slot runs in the next slice");
    CHECK(rdcv_stop() == RDCV_OK, "0115 defer slice: stopped");
}

/* Test control, IF enabled. An open slot cannot accept work after stop. */
static void test_service_defer_stopped(void)
{
    RDCV_CLOCK_PROFILE p;
    prepare();
    service_profile(&p, 0x030A);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "qualified stopped deadline fixture: armed");
        return;
    }
    CHECK(rdcv_stop() == RDCV_OK, "qualified stopped deadline fixture: stopped");
    CHECK(rdcv_defer_at(0, rdcv_ms() + 5) == -1 && slot[0].state == SLOT_OPEN,
          "qualified stopped deadline: reject new work");
}

/* Test control, stopped executor. Observe the timer at both sides of its due. */
static void test_long_timer(void)
{
    u32 handle;
    start();
    CHECK(rdcv_stop() == RDCV_OK, "long timer fixture: stopped");
    handle = vmm_set_timeout(4294968UL, (void *)thk_defer, 0);
    CHECK(handle != 0, "long timer fixture: timeout registered");
    fake_advance(1000);
    fake_fire_timers();
    CHECK(fake_timers_of((void *)thk_defer) == 1, "long timer: no low-word alias");
    fake_advance(4294966999UL);
    fake_fire_timers();
    CHECK(fake_timers_of((void *)thk_defer) == 1, "long timer: pending until due");
    fake_advance(1);
    fake_fire_timers();
    CHECK(fake_timers_of((void *)thk_defer) == 0, "long timer: delivered at due");
}

/* Test control, stopped executor. The timer models the full signed
   millisecond range independently of the wrapped microsecond counter. */
static void test_max_signed_timer(void)
{
    const u32 delay_ms = 0x7FFFFFFFUL;
    double remaining = (double)delay_ms * 1000.0 - 1.0;
    start();
    CHECK(rdcv_stop() == RDCV_OK, "signed timer fixture: stopped");
    CHECK(vmm_set_timeout(delay_ms, (void *)thk_defer, 0) != 0,
          "signed timer fixture: timeout registered");
    while (remaining >= 1000000000.0) {
        fake_advance(1000000000UL);
        remaining -= 1000000000.0;
        fake_fire_timers();
    }
    fake_advance((u32)remaining);
    fake_fire_timers();
    CHECK(fake_timers_of((void *)thk_defer) == 1, "signed timer: pending one microsecond before due");
    fake_advance(1);
    fake_fire_timers();
    CHECK(fake_timers_of((void *)thk_defer) == 0, "signed timer: delivered at due");
}

/* Test control, IF enabled. Seed a renewed anchor near the real ClockMs
   rollover, then exercise the ordinary delivery path across that boundary. */
static void test_clock_ms_wrap(void)
{
    const double boundary = 4294967296000.0;
    RDCV_CLOCK_PROFILE p;
    RDCV_ELAPSED start, after;
    EL_SAMPLE sample;
    double epoch, t;
    u32 due[2], delay;

    prepare();
    service_profile(&p, 0x030A);
    FAKE_ROOMY_CLOCK(&p);
    service_tsc_select(&p);
    p.TransientPpm = 5;
    p.MinWindowUs = 2000000;
    p.MeasurementPpm = 0;
    p.PresentationErrorUs = 500;
    p.MaxUncheckedUs = p.MaxSampleGapUs = 140000000UL;
    if (!service_admit(p)) {
        CHECK(0, "qualified ClockMs wrap fixture: admitted");
        return;
    }
    epoch = elapsed_origin.hi * 4294967296.0 + elapsed_origin.lo;
    t = epoch + boundary - 3000;
    fake_reference_base = (u32)(t / 4294967296.0) * 4294967296.0;
    fake_us = fake_mod32(t);
    if (!el_sample(&p, &sample, NULL)) {
        CHECK(0, "qualified ClockMs wrap fixture: sampled");
        return;
    }
    t = fake_reference_us() - epoch;
    elapsed_anchor = elapsed_previous = elapsed_window = sample;
    elapsed_last_tsc = sample.tsc;
    elapsed_check = elapsed_ref = sample.ref;
    elapsed_callout = elapsed_check_ref = el_words(sample.ref, sample.ref_hi);
    if (el_take_pair(&p, elapsed_limits.SlowRateNum[0], &elapsed_pair) <= 0) {
        CHECK(0, "qualified ClockMs wrap fixture: paired sample");
        return;
    }
    elapsed_position.us = el_words(fake_mod32(t), (u32)(t / 4294967296.0));
    elapsed_position.frac = 0;
    elapsed_reference = elapsed_position.us;
    elapsed_proved_ref = el_words(sample.ref, sample.ref_hi);
    elapsed_proved_position = elapsed_position;
    if (rdcv_arm() != RDCV_OK || !service_read(start)) {
        CHECK(0, "qualified ClockMs wrap fixture: armed");
        return;
    }
    CHECK(start.ClockMs == fake_mod32((double)(u32)((fake_reference_us() - epoch) / 1000.0)) &&
          start.ClockMs > 0xFFFFFFF0UL, "qualified ClockMs wrap: starts before rollover");
    delay = 4UL - start.ClockMs;
    rdcv_defer_record(0, delay);
    CHECK(slot[0].proved, "qualified ClockMs wrap: wrapped due accepted");
    due[0] = slot[0].due_count[0];
    due[1] = slot[0].due_count[1];
    fake_run_ms(4);
    CHECK(service_read(after) && after.ClockMs < 4 && !t_runs[0] &&
          slot[0].state == SLOT_PENDING && slot[0].due_count[0] == due[0] &&
          slot[0].due_count[1] == due[1],
          "qualified ClockMs wrap: deadline survives rollover without firing early");
    fake_run_ms(30);
    CHECK(t_runs[0] == 1 && t_run_ref[0] >= epoch + boundary + 4000,
          "qualified ClockMs wrap: independent minimum holds");
    CHECK(rdcv_stop() == RDCV_OK, "qualified ClockMs wrap fixture: stopped");
}

/* IF-enabled test control, depth zero. Record with both interrupt and
   contract lock exclusion, then drive delivery using only the heartbeat. */
static void test_record_deadline(void)
{
    RDCV_CLOCK_PROFILE profile;
    RDCV_RESERVATION reservation;
    u32 sets, schedules, f;
    double requested;
    prepare();
    service_profile(&profile, 0x030A);
    FAKE_ROOMY_CLOCK(&profile);
    service_tsc_select(&profile);
    if (!service_admit(profile) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "0115 relative deadline fixture: armed");
        return;
    }
    CHECK(rdcv_defer_at(1, rdcv_ms() + 10) == -1 && slot[1].state == SLOT_OPEN,
          "relative deadline: qualified delivery refuses the legacy absolute entry");
    sets = fake_sets;
    schedules = fake_schedules;
    if (rdcv_reserve_begin(RDCV_RESERVE_SYNC, 0, profile.CallbackUs, &reservation) != RDCV_OK) {
        CHECK(0, "0115 relative deadline: test core reservation");
        return;
    }
    f = rdcv_lock_reserved();
    requested = fake_reference_us();
    rdcv_defer_record(0, 60);
    rdcv_defer_record(0, 10);
    rdcv_defer_record(0, 70);
    rdcv_unlock_reserved(f);
    rdcv_reserve_end(&reservation);
    CHECK(fake_sets == sets && fake_schedules == schedules,
          "0115 relative deadline: recording calls no VMM delivery service");
    CHECK(slot[0].state == SLOT_PENDING,
          "0115 relative deadline: records a pending request under exclusion");
    fake_advance(th.period_ms * 1000UL);
    fake_fire_timers();
    CHECK(!t_runs[0] && fake_nev == 1 && fake_timers_of((void *)thk_defer) == 1,
          "0115 relative deadline: heartbeat arms without a request event");
    fake_run_ms(20);
    CHECK(t_runs[0] == 1 && t_run_ref[0] >= requested + 10000.0 &&
          t_run_ref[0] < requested + 20000.0,
          "0115 relative deadline: shorter replacement runs once within its interval");
    rdcv_defer_close(0);
    rdcv_defer_record(0, 0);
    fake_run_ms(4);
    CHECK(t_runs[0] == 1 && slot[0].state == SLOT_CLOSED && defer_dropped == 1,
          "0115 relative deadline: close counts and drops subsequent requests");
}

/* IF-enabled control followed by a consumed heartbeat, no contract
   lock or interrupt depth. Count clock reads in the full slot scan. */
static void test_heartbeat_slots(int filled, u32 *reads)
{
    RDCV_CLOCK_PROFILE p;
    u32 i, start, before;
    prepare();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "heartbeat scan: fixture armed");
        return;
    }
    if (filled)
        for (i = 0; i < RDCV_DEFER_SLOTS; i++)
            rdcv_defer_record(i, 20UL - i);
    vmm_cancel_timeout(timer_handle);
    before = fake_tsc_reads;
    start = fake_us;
    vxd_timer(0, NULL);
    CHECK(running && fake_us - start <= p.BoundaryUs && !events,
          "heartbeat scan: tail fits the modeled boundary before the pump runs");
    if (filled) {
        CHECK(fake_set_defer == 1 && fake_set_defer_ms <= 14,
              "heartbeat scan: checks through the last slot and registers one timer");
        CHECK(fake_tsc_reads - before <= *reads + RDCV_DEFER_SLOTS,
              "heartbeat scan: at most one additional modeled clock read per slot");
    } else *reads = fake_tsc_reads - before;
}

/* IF-enabled test control, with zero interrupt and lock depth. */
static void test_stop_deadline(void)
{
    RDCV_CLOCK_PROFILE profile;
    u32 sets, schedules, due[2];
    prepare();
    service_profile(&profile, 0x030A);
    FAKE_ROOMY_CLOCK(&profile);
    service_tsc_select(&profile);
    if (!service_admit(profile) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "0115 stop deadline: fixture armed");
        return;
    }
    CHECK(rdcv_defer_service(2000) == RDCV_ERR_STATE, "0115 stop deadline: refused while live");
    CHECK(rdcv_close_admission(0) == RDCV_OK, "0115 stop deadline: enter closing");
    sets = fake_sets;
    schedules = fake_schedules;
    rdcv_defer_record(0, 2);
    rdcv_defer_record(1, 6);
    fake_advance(2500);
    CHECK(rdcv_defer_service(2000) == 1 && t_runs[0] == 1 && !t_runs[1] &&
          fake_sets == sets && fake_schedules == schedules,
          "0115 stop deadline: drain only due slots and arm nothing");
    fake_advance(4000);
    CHECK(rdcv_defer_service(0) == 0 && !t_runs[1], "0115 stop deadline: zero budget runs nothing");
    CHECK(rdcv_defer_service(profile.CallbackUs + profile.BoundaryUs) == 0 && !t_runs[1],
          "0115 stop deadline: prove remaining budget after scanning slots");
    CHECK(rdcv_defer_service(2000) == 1 && t_runs[1] == 1,
          "0115 stop deadline: second due slot drained");
    rdcv_defer_record(3, 1000);
    CHECK(slot[3].proved, "stop deadline: original request proved");
    due[0] = slot[3].due_count[0];
    due[1] = slot[3].due_count[1];
    fake_advance(profile.MaxUncheckedUs);
    rdcv_defer_record(3, 0);
    CHECK(slot[3].state == SLOT_PENDING && slot[3].proved &&
          slot[3].due_count[0] == due[0] && slot[3].due_count[1] == due[1],
          "stop deadline: an unproved request preserves the pending proved deadline");
    rdcv_defer_record(2, 0);
    CHECK(slot[2].state == SLOT_PENDING && !slot[2].proved &&
          rdcv_defer_service(2000) == RDCV_ERR_CLOCK && !t_runs[2],
          "0115 stop deadline: no witness proof never makes a slot due");
    rdcv_defer_close(2);
    CHECK(slot[2].state == SLOT_CLOSED, "0115 stop deadline: close discards the unproved request");
}

/* IF-enabled test control. The request's live stamp crosses the
   rate-check threshold before the original hard expiry. */
static void test_deadline_at_closing(int replacement)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    double requested;

    prepare();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "threshold deadline: fixture armed");
        return;
    }
    if (replacement) {
        rdcv_defer_record(0, p.MaxUncheckedUs / 1000);
        CHECK(slot[0].proved && slot[0].minimum[0] == p.MaxUncheckedUs,
              "threshold deadline: original later request proved");
    }
    fake_advance(p.MaxUncheckedUs - p.StopReserveUs);
    CHECK(running && !rdcv_clock_closing(), "threshold deadline: still live before recording");
    requested = fake_reference_us();
    rdcv_defer_record(0, 2);
    CHECK(service_limits(limits) && rdcv_clock_closing() &&
          limits.Status.Reason == RDCV_CLOCK_CHECK_EXPIRED,
          "threshold deadline: recording itself latches expiry");
    CHECK(slot[0].state == SLOT_PENDING && slot[0].proved &&
          slot[0].minimum[0] == 2000,
          replacement ? "threshold deadline: earlier replacement stamped on witness" :
                        "threshold deadline: empty slot stamped on witness");
    CHECK(rdcv_defer_service(2000) == 0 && !t_runs[0],
          "threshold deadline: drain leaves the slot pending until due");
    fake_advance(2500);
    CHECK(rdcv_defer_service(2000) == 1 && t_runs[0] == 1 &&
          t_run_ref[0] >= requested + 2000,
          "threshold deadline: stop drain runs the proved request");
}

/* Test control, IF enabled, except for the request in the modeled
   bridge. Seed the interval epoch one hour behind the recent anchor. */
static void test_deadline_slow_bridge(int rate_margin)
{
    const double hour_ticks = 3600000000.0 * 3000.0;
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    EL_WORDS age;
    u32 f, proof, late, step;
    double before, rate, optimistic_due;
    prepare();
    service_profile(&p, 0x030A);
    FAKE_ROOMY_CLOCK(&p);
    service_tsc_select(&p);
    p.ReferencePpm = 100;
    p.MeasurementPpm = 300;
    fake_tsc_base += hour_ticks;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK || !service_limits(limits)) {
        CHECK(0, "0115 deadline bridge: fixture armed");
        return;
    }
    CHECK(!limits.LifetimeUs[1] && limits.LifetimeUs[0] > p.StopReserveUs &&
          limits.LifetimeUs[0] <= 70000000UL,
          "deadline lifetime: a 100 ppm reference has a finite hard expiry");
    /* Age the TSC epoch alone. The recently renewed reference pair and
       the current service origins do not depend on elapsed lifetime. */
    age.hi = (u32)(hour_ticks / 4294967296.0);
    age.lo = (u32)(hour_ticks - age.hi * 4294967296.0);
    elapsed_origin_tsc = el_sub(elapsed_origin_tsc, age);
    rate = (double)limits.SlowRateNum[0] + rate_margin *
           ((double)limits.FastRateNum[0] - limits.SlowRateNum[0]) / 2.0;
    fake_rate_step(rate / limits.RateDen);
    f = cpu_save_cli();
    before = fake_reference_us();
    rdcv_defer_record(0, 10);
    cpu_restore(f);
    if (rate_margin) {
        /* Probe between the optimistic bridge duration and the requested
           minimum so a periodically polled pump cannot miss the early edge. */
        optimistic_due = (10000.0 + p.ReferenceErrorUs) * limits.SlowRateNum[0] / rate;
        fake_advance((u32)(before + optimistic_due + limits.ProofFixedUs + 1.0 -
                           fake_reference_us()));
        vxd_event(0, NULL);
    }
    for (step = 0; step < 700 && !t_runs[0]; step++) {
        fake_advance(20);
        fake_fire_timers();
        fake_run_events();
    }
    proof = limits.ProofFixedUs +
            (10000UL * limits.IntervalEnvelopePpm + 999999UL) / 1000000UL;
    late = proof + limits.TickMs * 1000UL + limits.ArmUs + limits.DispatchUs;
    CHECK(t_runs[0] == 1 && t_run_ref[0] >= before + 10000.0,
          "0115 deadline bridge: slow TSC cannot satisfy the interval early");
    CHECK(t_runs[0] == 1 && t_run_ref[0] <= before + 10000.0 + late,
          "0115 deadline resolution: relative request runs inside the published lateness");
}

/* IF-enabled test control, outside the pump, no lock or interrupt depth.
   Renew the actual primary, phase and rate over an hour of the exact
   reference. ReferencePpm 100 has a finite lifetime far shorter than this. */
static void test_deadline_after_hour(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    RDCV_ELAPSED now;
    u32 renewals = 0, late;
    double epoch, before, age;
    prepare();
    service_profile(&p, 0x030A);
    FAKE_ROOMY_CLOCK(&p);
    service_tsc_select(&p);
    if (!service_admit(p)) {
        CHECK(0, "deadline lifetime: exact reference qualified");
        return;
    }
    epoch = fake_reference_us();
    while (fake_reference_us() - epoch < 3600000000.0) {
        fake_advance(8000);
        rdcv_clock_callout();
        if (rdcv_clock_check_live() != RDCV_OK) break;
        renewals++;
    }
    age = fake_reference_us() - epoch;
    CHECK(age >= 3600000000.0 && renewals > 400000UL &&
          service_limits(limits) && limits.Status.State == RDCV_CLOCK_LIVE &&
          (double)elapsed_check_ref.lo >= epoch + age - p.MaxUncheckedUs &&
          (double)elapsed_anchor.ref >= epoch + age - 8100 &&
          service_read(now) && service_fine(now) >= age - limits.ClockResolutionMs * 1000UL &&
          service_fine(now) <= age + limits.ClockResolutionMs * 1000UL,
          "deadline lifetime: an hour of verified primary renewal advances the epoch");
    if (age < 3600000000.0 || rdcv_arm() != RDCV_OK || !service_limits(limits)) {
        CHECK(0, "deadline lifetime: arm after verified renewals");
        return;
    }
    before = fake_reference_us();
    rdcv_defer_record(0, 10);
    late = limits.ProofFixedUs + (10000UL * limits.IntervalEnvelopePpm + 999999UL) /
           1000000UL + limits.TickMs * 1000UL + limits.ArmUs + limits.DispatchUs;
    fake_run_ms(10);
    if (!t_runs[0]) fake_run_ms(late / 1000);
    CHECK(t_runs[0] == 1 && t_run_ref[0] >= before + 10000.0 &&
          t_run_ref[0] <= before + 10000.0 + late,
          "deadline lifetime: a short request keeps its proof margin after an hour");
}

/* IF-enabled test control, except for the modeled bridge request and scan.
   Keep the rate fixed and probe between the two fixed endpoint margins. */
static void test_deadline_fixed_error(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    u32 f, remaining[2];
    int result;
    prepare();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    p.TscReadUs = 8;
    p.EdgeUs = 16;
    p.StallOverheadUs = 32;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK || !service_limits(limits)) {
        CHECK(0, "deadline endpoint error: fixture armed");
        return;
    }
    fake_rate_step((double)limits.FastRateNum[0] / limits.RateDen);
    f = cpu_save_cli();
    fake_tsc_read_us = 0;
    rdcv_defer_record(0, 10);
    fake_advance(10003);
    result = defer_remaining(0, 0, remaining);
    cpu_restore(f);
    CHECK(result == RDCV_OK && !remaining[1] && remaining[0] > 0 &&
          remaining[0] <= 2 * p.TscReadUs,
          "deadline endpoint error: the fixed reference error alone is too small");
}

/* IF-enabled test control. Sweep the integral phases of one IRQ0 period. */
static void test_due_scan_and_callback(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    u32 phase;
    double offset, requested;

    for (phase = 0; phase < 1000; phase++) {
        prepare();
        service_profile(&p, 0x030A);
        service_tsc_select(&p);
        p.Actual[0].IfOffUs = p.Inventory[0].IfOffUs = 500;
        if (!service_admit(p) || rdcv_arm() != RDCV_OK || !service_limits(limits)) {
            CHECK(0, "combined due scan: tight-ceiling fixture admitted");
            return;
        }
        requested = fake_reference_us();
        rdcv_defer_record(0, 1);
        fake_advance(2000);
        offset = fake_reference_us() - fake_serviced_ticks() * fake_period_us();
        fake_advance((u32)(fake_period_us() - offset) + phase);
        fake_tsc_read_us = p.TscReadUs;
        if (rdcv_clock_stamp(&w.call_start) != RDCV_OK) {
            CHECK(0, "combined due scan: slice stamp proved");
            return;
        }
        slice_active = 1;
        defer_due();
        slice_active = 0;
        if (t_runs[0] != 1 || t_run_ref[0] < requested + 1000 ||
            t_run_ref[0] > requested + 1000 + limits.ProofFixedUs +
                           limits.TickMs * 1000UL + limits.ArmUs + limits.DispatchUs +
                           limits.IntervalEnvelopePpm / 1000 + 1) {
            printf("due scan did not deliver at IRQ0 phase %lu\n", phase);
            CHECK(0, "combined due scan: selected callback runs within the deadline at every IRQ0 phase");
            return;
        }
        if (rdcv_stop() != RDCV_OK) {
            CHECK(0, "combined due scan: fixture stopped");
            return;
        }
    }
}

/* IF-enabled closing control. The pending slot has no inventory binding. */
static void test_stop_scan_set(int masked)
{
    RDCV_CLOCK_PROFILE p;
    u32 flags, origin[2], budget;
    int result;

    prepare();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    p.InventoryCount = p.ActualCount = fake_nfn = 2;
    p.Inventory[1] = p.Inventory[0];
    p.Inventory[1].Controller = 0;
    p.Inventory[1].PciAddress = 8;
    p.Inventory[1].LockUs = p.Inventory[1].IfOffUs = 100;
    p.Actual[1] = p.Inventory[1];
    fake_fn[1] = fake_fn[0];
    fake_fn[1].dev = 1;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "set-wide closing scan: fixture armed");
        return;
    }
    rdcv_defer_record(0, 1);
    fake_advance(2000);
    CHECK(rdcv_close_admission(0) == RDCV_OK, "set-wide closing scan: fixture closing");
    service_irq0_auto = 0;
    fake_pic_mask = masked ? 1 : 0;
    flags = cpu_save_cli();
    rdcv_clock_exclusion_origin(origin);
    CHECK(rdcv_clock_exclusion_admit_from(&flags, 315, origin) == RDCV_OK,
          "set-wide closing scan: inherited exclusion admitted");
    fake_advance(300);
    CHECK(rdcv_clock_exclusion_end() == RDCV_OK, "set-wide closing scan: inherited exclusion fits");
    CHECK(el_merge_fits(el_tsc(), p.BoundaryUs + p.Inventory[1].IfOffUs) &&
          !el_merge_fits(el_tsc(), p.BoundaryUs + p.Inventory[0].IfOffUs),
          "set-wide closing scan: inherited room fits only the smaller charge");
    cpu_restore(flags);
    budget = p.CallbackUs + p.BoundaryUs;
    result = rdcv_defer_service(budget + (masked ? p.SetIfOffUs + elapsed_limits.RetryUs + p.EdgeUs : 0));
    CHECK(result == RDCV_ERR_CLOCK && slot[0].state == SLOT_PENDING &&
          !t_runs[0] && !reservation_depth && !elapsed_span_overruns,
          masked ? "set-wide closing scan: exhausted masked retry leaves the due slot pending" :
                   "set-wide closing scan: retains the due slot when only the smaller charge fits");
    if (masked) {
        CHECK(merged_open &&
              el_edge_upper(el_tsc(), el_words(merged_end.lo, merged_end.hi)) > elapsed_limits.RetryUs &&
              !elapsed_limits.Status.Reason && !handoff_owed,
              "set-wide closing scan: exhausted retry latches no reason");
        fake_pic_mask = 0;
        service_irq0_serviced++;
    } else fake_advance(elapsed_limits.RetryUs);
    result = rdcv_defer_service(p.CallbackUs + p.BoundaryUs);
    CHECK(result == 1 && slot[0].state == SLOT_OPEN && t_runs[0] == 1 && !reservation_depth,
          "set-wide closing scan: delivers the retained slot after a proved opportunity");
}

/* IF-enabled test control, with neither interrupt nor contract lock depth. */
int main(void)
{
    u32 heartbeat_reads = 0;
    test_heartbeat_slots(0, &heartbeat_reads);
    test_heartbeat_slots(1, &heartbeat_reads);
    test_record_deadline();
    test_due_scan_and_callback();
    test_deadline_slow_bridge(0);
    test_deadline_slow_bridge(1);
    test_deadline_fixed_error();
    test_deadline_after_hour();
    test_stop_deadline();
    test_stop_scan_set(0);
    test_stop_scan_set(1);
    test_deadline_at_closing(0);
    test_deadline_at_closing(1);
    test_clock_ms_wrap();
    test_service_defer_stopped();
    test_long_timer();
    test_max_signed_timer();
    test_service_deadline(0);
    test_service_deadline(1);
    test_service_defer_slice();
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
