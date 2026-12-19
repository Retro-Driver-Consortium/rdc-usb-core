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
#define VXD_FAKE_EXCLUSION_END
#include "vxdfake/all.h"
#include "vxdfake/service.h"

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
static int service_worker_result, service_fence_result;
static u32 service_release_at, service_after_burn;
static int stop_probe, stop_nested, stop_after_wait, stop_finish;
static u32 stop_handoffs, stop_halt_at;
static int stop_run_bit;
static int stop_halt_proved, stop_model_uhci, stop_model_xhci, stop_model_ehci;
static u32 ehci_scalar_ms;
static int ehci_retained, stop_mask_irq0, stop_window_ok;
static u32 stop_halt_us, stop_halt_irq0;
static int irq_wait_probe, irq_wait_returned;
static u32 xhci_command, xhci_iman, xhci_status_reads, xhci_sleeps;
static u32 xhci_stop_cancel, xhci_cancelled_pieces;

/* Stop-request hook, any flags or interrupt/lock depth. */
static void stop_request(u32 generation, u32 reason);
static u32 stop_stalls, stop_deferred_cost, sync_deadline_at;

static void nest(int from)
{
    if (t_nest_from == from && !t_nest_done) {
        t_nest_done = 1;
        t_call_t0_seen = w.call_t0;
        vxd_event(0, NULL);
        t_call_t0_after = w.call_t0;
    }
}

/* Model HCHalted, as read from a stop callback on the work stack. */
static int model_hc_halted(u32 halt_at)
{
    return !stop_run_bit && (s32)(fake_us - halt_at) >= 0;
}

/* Model the UHCI Run/Stop clear, polls with 100-us stalls, and the final
   HCHalted read on the work stack under a STOP reservation. */
static int model_ctl_stop(void)
{
    u32 begin = fake_us, before;
    if (!rdcv_stop_reserved()) return 0;
    stop_run_bit = 0;
    for (stop_stalls = 0; stop_stalls < 500; stop_stalls++) {
        before = fake_us;
        rdcv_stall_reserved(100);
        if (fake_us - before < 100) return 0;
    }
    return model_hc_halted(begin + 50000UL);
}

/* Work stack in STOP, with IF enabled and no lock across the poll.
   Model the USBCMD and IMAN mask order and the USBSTS.HCH poll of
   xhciQuiesceBounded and XhciWaitForBitsTimed (xHCI 4.2, 5.4, 5.5.2). */
static int model_xhci_usbstatus(void)
{
    xhci_status_reads++;
    return !(xhci_command & 5UL) && !(xhci_iman & 2UL) &&
           model_hc_halted(stop_halt_at);
}

/* Work stack in STOP, with IF enabled and no interrupt or lock depth. */
static int model_xhci_quiesce(void)
{
    u32 i, piece;
    if (!rdcv_stop_reserved()) return 0;
    xhci_command &= ~4UL;
    xhci_iman &= ~2UL;
    xhci_command &= ~1UL;
    stop_run_bit = 0;
    if (model_xhci_usbstatus()) return 1;
    for (i = 0; i < 500; i++) {
        rdcv_stall_reserved(20);
        if (model_xhci_usbstatus()) return 1;
    }
    for (i = 0; i < 3; i++) {
        int result = rdcv_wait_ex(NULL, 10, &xhci_stop_cancel, 0);
        if (result == RDCV_WAIT_ELAPSED) xhci_sleeps++;
        else if (result == RDCV_WAIT_CANCELLED) {
            for (piece = 0; piece < 100; piece++) {
                u32 before = fake_us;
                rdcv_stall_reserved(100);
                if (fake_us - before >= 100) xhci_cancelled_pieces++;
            }
        }
        if (model_xhci_usbstatus()) return 1;
    }
    return 0;
}

/* STOP on the work stack, with IF enabled and no contract lock.
   Model the WaitOp USBSTS loop with a stuck clear HCHalted bit (EHCI 2.3.2).
   The independent reference advances during each register read. */
static void model_ehci_waitop(void)
{
    u32 begin = rdcv_ms();
    stop_run_bit = 0;
    fake_advance(35000);
    do {
        fake_advance(100);
        ehci_scalar_ms = rdcv_ms() - begin;
        if (ehci_scalar_ms > 50) break;
        rdcv_stall_reserved(100);
    } while (1);
    ehci_retained = 1;
}

/* Work stack, IF enabled and no interrupt or lock depth. */
static void body(void)
{
    for (;;) {
        rdcv_pass_begin();
        t_passes++;
        if (stop_finish) rdcv_work_end();
        if (stop_model_uhci) {
            u32 begin = fake_us, serviced = service_irq0_serviced;
            if (stop_mask_irq0) fake_pic_mask = 1;
            stop_halt_proved = model_ctl_stop();
            stop_halt_us = fake_us - begin;
            stop_halt_irq0 = service_irq0_serviced - serviced;
            stop_window_ok = rdcv_clock_stop_window(0) == RDCV_OK;
            if (stop_mask_irq0) fake_pic_mask = 0;
        }
        if (stop_model_xhci) stop_halt_proved = model_xhci_quiesce();
        if (stop_model_ehci) model_ehci_waitop();
        if (irq_wait_probe) {
            irq_wait_probe = 0;
            service_interrupt_depth++;
            service_worker_result = rdcv_wait_ex(NULL, 10, NULL, 0);
            irq_wait_returned = 1;
            service_interrupt_depth--;
        }
        if (t_req && !t_req_never) {
            t_req = 0;
            t_req_done = 1;
        }
        if (t_sleep && t_req_never && rdcv_clock_opted_in()) {
            if (stop_halt_at) stop_run_bit = 0;
            service_worker_result = rdcv_wait_ex(NULL, t_sleep, NULL, 0);
            t_req = 0;
            service_release_at = fake_us;
            if (stop_halt_at)
                stop_halt_proved = service_worker_result == RDCV_WAIT_ELAPSED &&
                                   model_hc_halted(stop_halt_at);
            if (stop_after_wait) service_fence_result = rdcv_stop();
        } else if (t_sleep) rdcv_sleep(t_sleep);
        if (t_nest_from == 4 && !t_nest_done) rdcv_figures("in a pass");
        rdcv_pass_end();
        rdcv_yield();
    }
}

/* Deferred stack, IF enabled, pump guard held, no lock or IRQ depth. */
static void deferred(void)
{
    if (t_depth) t_nested_bad++;
    if (w.state == W_RUNNING) t_nested_bad++;
    t_depth++;
    t_deferred++;
    fake_advance(stop_deferred_cost);
    if (stop_probe) stop_nested = rdcv_stop_unwind();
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
    fake_advance(service_after_burn);
    nest(3);
    if (t_sync_from_after) {
        t_busy_seen = busy;
        t_sync_answer = rdcv_sync_begin();
        t_sync_held_seen = sync_held;
        t_active_seen = active;
        t_sync_from_after = 0;
    }
    if (service_release_at && rdcv_state() == RDCV_S_ARMED)
        service_fence_result = rdcv_stop();
    t_depth--;
}

static void log_hook(void)
{
    nest(4);
}

/* Test control, IF enabled with no contract lock or IRQ depth. */
static void start(void)
{
    vxd_reset();
    stop_probe = stop_nested = stop_after_wait = stop_finish = 0;
    stop_handoffs = stop_halt_at = 0;
    stop_halt_proved = stop_model_uhci = stop_model_xhci = 0;
    irq_wait_probe = irq_wait_returned = stop_model_ehci = 0;
    ehci_scalar_ms = 0;
    ehci_retained = stop_mask_irq0 = stop_window_ok = 0;
    xhci_stop_cancel = xhci_cancelled_pieces = 0;
    xhci_command = 5;
    xhci_iman = 2;
    xhci_status_reads = xhci_sleeps = 0;
    stop_run_bit = 1;
    stop_stalls = stop_deferred_cost = sync_deadline_at = 0;
    t_passes = t_sleep = t_deferred = t_after = t_inline = t_depth = t_nested_bad = 0;
    t_nest_from = t_nest_done = 0;
    t_req = t_req_done = t_req_never = 0;
    t_copied_back = t_dropped = 0;
    service_release_at = service_after_burn = 0;
    service_worker_result = service_fence_result = 0;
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


static u32 service_fault_at, service_expired_at;

/* Qualified callback, reserved, with IF enabled and no lock or IRQ depth. */
static int service_pump_done(void *context)
{
    (void)context;
    if (service_fault_at && (s32)(fake_us - service_fault_at) >= 0) {
        /* A completed callback exceeds its qualified indivisible bound.
           The pump has to detect this at the return boundary. */
        fake_advance(th.callback_us + 20);
        return 1;
    }
    return 0;
}

/* Qualified reserved expiry callback or IF-enabled caller cancellation at depth zero. */
static void service_pump_expire(void *context)
{
    (void)context;
    t_dropped = 1;
    service_expired_at = fake_us;
}

/* IF-enabled test control, no lock or interrupt depth. */
static void test_service_pump(int fault)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    u32 begin, passes_before;
    int admitted, result;
    double phase;

    start();
    service_profile(&p, 0x030A);
    FAKE_ROOMY_CLOCK(&p);
    service_tsc_select(&p);
    admitted = service_admit(p);
    CHECK(admitted, "0115 pump fixture: verified qualification");
    if (!admitted) return;
    CHECK(rdcv_arm() == RDCV_OK, "0115 pump: armed");
    rdcv_deferred_ready(1);
    fake_run_ms(th.period_ms);
    fake_advance(6000);
    phase = fake_reference_us() - fake_serviced_ticks() * fake_period_us();
    /* The ordinary expiry callback needs headroom after a verified pass. */
    fake_advance((u32)(fake_period_us() - phase) + 1250);
    fake_held_us = 5050;
    fake_held_quiet = 1;
    fake_serve_at = fake_us + 7060;
    fake_service_generation++;
    begin = fake_us;
    service_fault_at = fault ? begin + 3000 : 0;
    service_expired_at = 0;
    passes_before = events;
    CHECK(rdcv_sync_begin() == RDCV_OK, "0115 pump: synchronous work admitted");
    result = rdcv_pump_until(service_pump_done, service_pump_expire, NULL, 20);
    CHECK(result == 0 && events > passes_before,
          "0115 pump: inline work returns cancellation or proven timeout");
    if (fault) {
        CHECK(!t_dropped, "0115 pump: closing returns control before caller cancellation");
        service_pump_expire(NULL);
        CHECK(service_expired_at - begin >= 3000 &&
              service_expired_at - service_fault_at < p.StopReserveUs &&
              rdcv_sync_begin() == RDCV_ERR_BUSY && busy == 0 && active == 0 &&
              service_limits(limits) && limits.Status.State == RDCV_CLOCK_CLOSING &&
              fake_timers_of((void *)thk_timer) == 0,
              "0115 pump: fault wins over completion and drains within the stop reserve");
    } else {
        CHECK(t_dropped && service_expired_at - begin >= 20000 && service_expired_at - begin < 35000,
              "0115 pump minimum: a forward catch-up jump cannot expire the caller early");
    }
    CHECK(rdcv_stop() == RDCV_OK, "0115 pump: stopped");
}

/* Test control, IF enabled except for an injected invalid pump entry.
   A worker owns a request on the alternate stack until the fault wakes it. */
static void test_service_drain(int if_clear)
{
    RDCV_CLOCK_PROFILE p;
    u32 fault_at;
    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "0115 drain fixture: armed");
        return;
    }
    t_sleep = 400;
    t_req = t_req_never = 1;
    vxd_event(0, NULL);
    CHECK(t_req && rdcv_worker_state() == RDCV_W_PARKED,
          "0115 drain fixture: live request on parked work stack");
    fault_at = fake_us;
    if (if_clear) {
        fake_eflags &= ~0x200UL;
        vxd_event(0, NULL);
        CHECK(t_req && rdcv_worker_state() == RDCV_W_PARKED,
              "0115 drain: IF-clear event does not resume the worker");
        fake_eflags |= 0x200UL;
    } else {
        fake_advance(heartbeat_us + 50);
        fault_at = fake_us;
        vxd_event(0, NULL);
    }
    CHECK(t_req && rdcv_worker_state() == RDCV_W_PARKED,
          "0115 real drain: clock fault leaves the parked worker untouched");
    stop_after_wait = 1;
    {
        RDCV_CLOCK_LIMITS limits;
        int result = rdcv_stop_unwind();
        if (result != RDCV_OK && service_limits(limits))
            printf("drain unwind %d, state %lu, reason %lu, worker %lu, time %lu\n",
                   result, limits.Status.State, limits.Status.Reason, (u32)w.state, fake_us);
        CHECK(result == RDCV_OK, "0115 real drain: explicit unwind resumes worker");
    }
    CHECK(!t_req && service_worker_result == RDCV_WAIT_FAULT && service_release_at &&
          service_release_at - fault_at < p.StopReserveUs + 100 &&
          service_fence_result == RDCV_ERR_ACTIVE && !active &&
          fake_timers_of((void *)thk_timer) == 0 && !fake_nev &&
          rdcv_stop() == RDCV_OK,
          "0115 real drain: parked request releases before successful fence");
}

/* IF-enabled control outside the pump. The timer callback closes admission,
   then DOS owns the unwind and the PCI fence. */
static void test_heartbeat_fault_drain(void)
{
    RDCV_CLOCK_PROFILE p;
    u32 generation, verified, unverified, before;
    start();
    service_profile(&p, 0x030A);
    FAKE_ROOMY_CLOCK(&p);
    service_tsc_select(&p);
    th.stop_request = stop_request;
    fake_fn[0].cfg[1] = 0xABCD0007UL;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "heartbeat drain: fixture armed");
        return;
    }
    t_sleep = 4;
    t_req = t_req_never = 1;
    vxd_event(0, NULL);
    CHECK(t_req && w.state == W_PARKED, "heartbeat drain: worker is parked before timeout");
    generation = rdcv_contain_generation();
    before = t_passes;
    fake_advance(heartbeat_us + 50);
    fake_fire_timers();
    CHECK(!running && stop_handoffs == 1 && t_req && w.state == W_PARKED && t_passes == before,
          "heartbeat drain: the heartbeat closes without resuming the parked worker");
    CHECK(rdcv_stop_unwind() == RDCV_OK && !t_req && service_worker_result == RDCV_WAIT_ELAPSED,
          "heartbeat drain: explicit unwind completes on the stop witness");
    CHECK(fake_fn[0].cfg[1] == 0xABCD0007UL && rdcv_contain(generation, &unverified) == RDCV_OK &&
          rdcv_contain_status(generation, &verified, &unverified) == RDCV_OK &&
          verified == 1 && !unverified && fake_fn[0].cfg[1] == 0xABCD0003UL &&
          fake_cfc_outs == 1 && rdcv_stop() == RDCV_OK,
          "heartbeat drain: DOS fences the controller after the worker releases the request");
}

/* Test control, IF enabled. A late first heartbeat must fault before work. */
static void test_service_heartbeat(void)
{
    RDCV_CLOCK_PROFILE p;
    start();
    service_profile(&p, 0x030A);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "0115 heartbeat fixture: armed");
        return;
    }
    fake_advance(13000);
    vxd_event(0, NULL);
    CHECK(!t_passes && !fake_timers_of((void *)thk_timer),
          "0115 heartbeat: missed first delivery closes before controller work");
    CHECK(rdcv_stop() == RDCV_OK, "0115 heartbeat: stopped");
}

/* Test control, IF enabled. Delay the first tick and inspect the fault
   before running any scheduled event. */
static void test_service_late_timer(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    start();
    service_profile(&p, 0x030A);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "late heartbeat timer fixture: armed");
        return;
    }
    fake_advance(heartbeat_us + 100);
    fake_fire_timers();
    CHECK(events == 0 && service_limits(limits) && limits.Status.State == RDCV_CLOCK_CLOSING,
          "late heartbeat timer: fault latched before any pump");
    fake_run_events();
    CHECK(!running && rdcv_stop() == RDCV_OK,
          "late heartbeat timer: safe delivery closes");
}

/* Test control, IF enabled. Exercise both VMM registration failures. */
static void test_service_heartbeat_registration(int event)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    start();
    service_profile(&p, 0x030A);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "heartbeat registration fixture: armed");
        return;
    }
    fake_timeout_refusals = !event;
    fake_event_refusals = event;
    fake_advance(th.period_ms * 1000UL);
    fake_fire_timers();
    CHECK(service_limits(limits) && limits.Status.State == RDCV_CLOCK_CLOSING,
          "heartbeat registration: failure immediately closes clock admission");
    if (event) {
        fake_advance(th.period_ms * 1000UL);
        fake_fire_timers();
    }
    fake_run_events();
    CHECK(!running && rdcv_stop() == RDCV_OK,
          "heartbeat registration: surviving delivery reaches the safe boundary");
}

/* Test interrupt hook, at first restoration of IF on qualified event entry. */
static void service_stop_on_entry(void)
{
    fake_irq_hook = NULL;
    service_fence_result = rdcv_stop();
}

/* Test control, no lock. Early event timing must hold the active reference
   whenever restoring IF can let stop observe the event. */
static void test_service_active_entry(void)
{
    RDCV_CLOCK_PROFILE p;
    start();
    service_profile(&p, 0x030A);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "qualified active entry fixture: armed");
        return;
    }
    rdcv_kick();
    fake_irq_hook = service_stop_on_entry;
    fake_run_events();
    CHECK(service_fence_result == RDCV_ERR_ACTIVE && !active && !fake_bad_cancel,
          "qualified active entry: stop sees the active event");
    if (stop_pending) CHECK(rdcv_stop() == RDCV_OK, "qualified active entry: stopped");
}

/* Test interrupt hook, after event bookkeeping and before guard acquisition. */
static void service_slow_entry(void)
{
    if (active && !busy) {
        fake_irq_hook = NULL;
        fake_advance(th.boundary_us + 30);
    }
}

/* Test control, unlocked. Inject time before the pump guard or in VMM
   deadline registration while the guard is still held. */
static void test_service_event_overhead(int tail)
{
    RDCV_CLOCK_PROFILE p;
    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "event overhead fixture: armed");
        return;
    }
    if (tail) {
        rdcv_defer_record(0, 100);
        CHECK(slot[0].proved, "event tail fixture: deadline queued");
        rdcv_kick();
        fake_timeout_cost = 2200;
    } else {
        rdcv_kick();
        fake_irq_hook = service_slow_entry;
    }
    fake_run_events();
    fake_irq_hook = NULL;
    if (tail) {
        CHECK(!running && !defer_handle && !event_handle && !timer_handle,
              "event tail overhead: stop delivery in the same pass");
    } else {
        CHECK(!running && !t_passes,
              "event entry overhead: close before controller work");
    }
    CHECK(rdcv_stop() == RDCV_OK, "event overhead fixture: stopped");
}

/* IF-enabled event control before any dispatch, outside the pump.
   Keep the tail's exclusion within SetIfOffUs while exhausting the slice. */
static void test_service_tail_slice(void)
{
    RDCV_CLOCK_PROFILE p;
    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    th.callback_us = p.CallbackUs = 1350;
    th.boundary_us = p.BoundaryUs = 580;
    p.SetLockUs = 650;
    p.Inventory[0].LockUs = p.Actual[0].LockUs = 70;
    p.SetIfOffUs = 760;
    p.Inventory[0].IfOffUs = p.Actual[0].IfOffUs = 160;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "event tail slice fixture: armed");
        return;
    }
    rdcv_deferred_ready(1);
    stop_deferred_cost = 1180;
    service_after_burn = 300;
    fake_timeout_cost = 545;
    rdcv_defer_record(0, 100);
    fake_advance(1250);
    vxd_event(0, NULL);
    CHECK(t_deferred == 1 && t_after == 1 && fake_set_defer == 1,
          "event tail slice fixture: performed the pass and registered the deadline");
    CHECK(!running && !defer_handle, "event tail slice: registration crosses the full slice bound");
}

/* IF clear on the caller stack, after the scrub spent part of its tail. */
static void test_scrub_tail_debit(void)
{
    RDCV_CLOCK_PROFILE p;
    u32 f;
    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "scrub tail debit fixture arms");
        return;
    }
    pump_tail_us = 325;
    CHECK(rdcv_clock_stamp(&w.call_start) == RDCV_OK, "scrub tail debit starts slice");
    fake_advance(slice_us - pump_tail_us + 100);
    dma_scrub_tail = 125;
    f = cpu_save_cli();
    pump_tail(1);
    cpu_restore(f);
    CHECK(running, "pump tail debits the scrub reservation");
}

/* Test control, IF enabled. A slow host boundary consumes its own reserve
   even when the full slice would appear to have time left. */
static void test_service_after_event(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    start();
    service_profile(&p, 0x030A);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "0115 boundary fixture: armed");
        return;
    }
    t_after = 0;
    service_after_burn = th.boundary_us + 30;
    vxd_event(0, NULL);
    CHECK(service_limits(limits) && limits.SpanOverruns != 0 &&
          !fake_timers_of((void *)thk_timer),
          "0115 after_event: boundary overrun closes delivery");
    CHECK(t_after == 1, "0115 after_event: called once in the outer pass");
    CHECK(rdcv_stop() == RDCV_OK, "0115 boundary fixture: stopped");
}

/* Fake stop handoff, any IF, lock or interrupt depth. */
static void stop_request(u32 generation, u32 reason)
{
    (void)generation;
    (void)reason;
    stop_handoffs++;
}

/* IF-enabled test control, outside the pump, no interrupt or lock depth. */
static void test_stop_entries(void)
{
    RDCV_CLOCK_PROFILE profile;
    u32 schedules, passes, begin;
    start();
    service_profile(&profile, 0x030A);
    FAKE_ROOMY_CLOCK(&profile);
    service_tsc_select(&profile);
    th.stop_request = stop_request;
    if (!service_admit(profile) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "0115 stop entries: fixture armed");
        return;
    }
    CHECK(rdcv_stop_unwind() == RDCV_ERR_STATE && rdcv_stop_pump(2000) == RDCV_ERR_STATE,
          "0115 stop entries: live delivery refuses stop-only work");
    vxd_event(0, NULL);
    passes = t_passes;
    CHECK(rdcv_worker_state() == RDCV_W_IDLE, "0115 stop entries: idle worker");
    rdcv_kick();
    rdcv_deferred_ready(1);
    CHECK(rdcv_sync_begin() == RDCV_OK, "0115 close: caller starts with synchronous ownership");
    CHECK(fake_nev == 1 && rdcv_close_admission(0) == RDCV_OK &&
          !fake_nev && !fake_timers_of((void *)thk_timer) && !stop_handoffs,
          "0115 close: cancels the pending event and heartbeat without handoff");
    schedules = fake_schedules;
    vxd_event(0, NULL);
    rdcv_kick();
    CHECK(t_passes == passes && schedules == fake_schedules,
          "0115 close: stale event and kick run and schedule nothing");
    CHECK(rdcv_stop_unwind() == RDCV_ERR_BUSY, "0115 close: synchronous guard blocks stop work");
    CHECK(rdcv_pump_until(service_pump_done, service_pump_expire, NULL, 1) == RDCV_ERR_STATE &&
          !busy && !active && !sync_held && !t_dropped && t_passes == passes,
          "0115 close: synchronous pump refused");
    stop_probe = 1;
    CHECK(rdcv_stop_pump(profile.CallbackUs + profile.BoundaryUs - 1) == RDCV_ERR_CLOCK &&
          !t_deferred, "stop pump: do not enter a deferred pass without one charge");
    CHECK(rdcv_stop_pump(2000) == 0 && t_deferred == 1 && stop_nested == RDCV_ERR_BUSY,
          "0115 stop pump: one deferred callback, nested unwind refused");
    t_sleep = 4;
    t_req = t_req_never = 1;
    begin = fake_us;
    stop_halt_at = begin + 4000;
    rdcv_wake();
    CHECK(rdcv_stop_unwind() == RDCV_ERR_ACTIVE && w.state == W_PARKED && t_req,
          "0115 stop unwind: marked idle worker starts and parks");
    fake_advance(3100);
    CHECK(rdcv_stop_unwind() == RDCV_ERR_ACTIVE && t_req,
          "0115 stop wait: parked before the witness proves the minimum");
    fake_advance(1500);
    CHECK(rdcv_stop_unwind() == RDCV_OK && service_worker_result == RDCV_WAIT_ELAPSED &&
          !t_req && stop_halt_proved && service_release_at - begin >= 4000,
          "0115 stop wait: resumed wait earns its minimum on the witness");
    stop_finish = 1;
    rdcv_wake();
    CHECK(rdcv_stop_unwind() == RDCV_OK && w.state == W_DEAD,
          "0115 stop unwind: work_end finishes the worker");
    passes = t_passes;
    rdcv_wake();
    CHECK(rdcv_stop_unwind() == RDCV_OK && t_passes == passes,
          "0115 stop unwind: wake cannot restart an ended worker");
    CHECK(rdcv_stop() == RDCV_OK, "0115 stop entries: stopped after the unwind");
}

/* IF-enabled control holding a synchronous guard only between calls. */
static void test_sync_end(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION call;
    start();
    service_profile(&p, 0x030A);
    FAKE_ROOMY_CLOCK(&p);
    service_tsc_select(&p);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK || rdcv_sync_begin() != RDCV_OK ||
        rdcv_reserve_begin(RDCV_RESERVE_SYNC, 0, p.CallbackUs, &call) != RDCV_OK) {
        CHECK(0, "synchronous release: fixture admitted a direct call");
        return;
    }
    CHECK(rdcv_sync_end() == RDCV_ERR_STATE && busy && active == 1 && sync_held && !events,
          "synchronous release: stacked SYNC preserves ownership");
    rdcv_reserve_end(&call);
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_SYNC, 0, p.CallbackUs + 1, &call) == RDCV_ERR_STATE &&
          rdcv_sync_end() == RDCV_OK && !busy && !active && !sync_held && !events,
          "synchronous release: refused direct entry gives back the guard without pumping");
    CHECK(rdcv_sync_end() == RDCV_ERR_STATE && !busy && !active,
          "synchronous release: absent guard cannot be given back twice");
    CHECK(rdcv_sync_begin() == RDCV_OK && rdcv_close_admission(0) == RDCV_OK &&
          rdcv_sync_end() == RDCV_OK && !busy && !active && !sync_held && !events,
          "synchronous release: closing gives back ownership without a pass");
}

static u32 sync_deadline_requested;

/* IF-enabled synchronous callbacks, no lock or interrupt depth. */
static int sync_request(void *context)
{
    u32 *passes = (u32 *)context;
    if (++*passes == 1) {
        sync_deadline_requested = fake_us;
        rdcv_defer_record(0, 3);
    }
    if (*passes == 2)
        CHECK(defer_handle != 0, "synchronous tail: relative request armed before the next pass");
    return 0;
}

/* IF-enabled synchronous done callback, guard and a SYNC reservation held. */
static int refuse_sync_expire(void *context)
{
    (void)context;
    th.callback_us++;
    return 0;
}

/* IF-enabled control holding a synchronous guard, interrupt depth zero. */
static void test_sync_expire_refusal(void)
{
    RDCV_CLOCK_PROFILE p;
    start();
    service_profile(&p, 0x030A);
    FAKE_ROOMY_CLOCK(&p);
    service_tsc_select(&p);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK || rdcv_sync_begin() != RDCV_OK) {
        CHECK(0, "synchronous expiry refusal: fixture admitted");
        return;
    }
    CHECK(rdcv_pump_until(refuse_sync_expire, service_pump_expire, NULL, 0) == 0 &&
          running && !t_dropped && !active && !busy && !sync_held,
          "synchronous expiry refusal: give back ownership without calling expire");
}

/* Synchronous pump, IF enabled and no contract lock or interrupt depth. */
static void sync_deadline_run(u32 slot_index)
{
    if (slot_index == 0) sync_deadline_at = fake_us;
}

/* IF-enabled test control, unlocked, interrupt depth zero. */
static void test_sync_tail(void)
{
    RDCV_CLOCK_PROFILE p;
    u32 passes = 0, begin, deadline;
    double phase;
    start();
    service_profile(&p, 0x030A);
    FAKE_ROOMY_CLOCK(&p);
    service_tsc_select(&p);
    th.defer_run = sync_deadline_run;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK || rdcv_sync_begin() != RDCV_OK) {
        CHECK(0, "synchronous tail: fixture admitted");
        return;
    }
    /* Run the due slot after the second IRQ0 and leave enough of that span
       for the expiry callback at five milliseconds. */
    phase = fake_reference_us() - fake_serviced_ticks() * fake_period_us();
    fake_advance((u32)(fake_period_us() - phase) + 1500);
    begin = fake_us;
    CHECK(rdcv_pump_until(sync_request, service_pump_expire, &passes, 5) == 0 &&
          passes > 2 && t_dropped && !active && !busy && !sync_held,
          "synchronous tail: complete a long inline pump with the guard released");
    CHECK(sync_deadline_at - begin >= 3000 && sync_deadline_at - begin < 5000,
          "synchronous tail: run the relative deadline inline before releasing the guard");
    CHECK(rdcv_clock_sync_deadline(3, &deadline) == RDCV_OK &&
          sync_deadline_at - sync_deadline_requested >= 3000 &&
          sync_deadline_at - sync_deadline_requested - 3000 <= deadline,
          "synchronous tail: dispatch the actual deadline within the published bound");
}

/* IF-enabled test control before the first dispatch, no interrupt or lock depth. */
static void test_stop_new_worker(void)
{
    RDCV_CLOCK_PROFILE profile;
    start();
    service_profile(&profile, 0x030A);
    FAKE_ROOMY_CLOCK(&profile);
    service_tsc_select(&profile);
    if (!service_admit(profile) || rdcv_arm() != RDCV_OK ||
        rdcv_close_admission(0) != RDCV_OK) {
        CHECK(0, "first stop pass: fixture closing");
        return;
    }
    CHECK(w.state == W_NEW && !t_passes, "first stop pass: never dispatched");
    rdcv_wake();
    CHECK(rdcv_stop_unwind() == RDCV_OK && t_passes == 1 && w.state == W_IDLE,
          "first stop pass: unwind starts the marked new worker");
}

/* IF-enabled System_Exit model, before first dispatch and outside the pump. */
static void test_stop_segment(int mask_irq0)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION r;
    RDCV_CLOCK_LIMITS limits;
    u32 reason;
    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    /* Allow the halt's piece maxima, rate charges and stall retries. */
    p.StopReserveUs = 94000;
    p.DosStopCapUs = 89000;
    p.StopSegmentUs = 85000;
    if (mask_irq0) {
        p.IrqLatencyUs = 25;
        p.StopSegmentUs = 89000;
        p.DosStopCapUs = 93000;
        p.StopReserveUs = 99000;
    }
    if (!service_admit(p) || rdcv_arm() != RDCV_OK || rdcv_close_admission(0) != RDCV_OK) {
        CHECK(0, "UHCI halt: fixture closed for normal stop");
        return;
    }
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_STOP, 0, p.StopSegmentUs + 1, &r) == RDCV_ERR_STATE &&
          !reservation_depth, "STOP cap: reject a segment longer than the stop cap");
    fake_advance((u32)fake_period_us() + 1);
    if (rdcv_reserve_begin(RDCV_RESERVE_STOP, 0, p.StopSegmentUs, &r) == RDCV_OK)
        rdcv_reserve_end(&r);
    else CHECK(0, "STOP cap: admit the full stop segment");
    if (!service_limits(limits)) {
        CHECK(0, "UHCI halt: stop limits available");
        return;
    }
    reason = limits.Status.Reason;
    stop_model_uhci = 1;
    stop_mask_irq0 = mask_irq0;
    fake_advance((u32)fake_period_us() + 1);
    rdcv_wake();
    if (mask_irq0) {
        int result = rdcv_stop_unwind();
        CHECK(result == RDCV_OK && stop_halt_proved && stop_stalls == 500 &&
              !stop_halt_irq0 && stop_halt_us <= p.StopSegmentUs && stop_window_ok,
              "UHCI halt: masked IRQ0 does not exhaust the stop budget or leave the controller retained");
    } else {
        CHECK(rdcv_stop_unwind() == RDCV_OK && stop_halt_proved && stop_stalls == 500,
              "UHCI halt: STOP segment reaches the final register read after 500 stalls");
        CHECK(service_limits(limits) && !limits.SpanOverruns && limits.Status.Reason == reason,
              "UHCI halt: stall chain preserves the stop reason without span faults");
    }
}

/* IF-clear callout following an earlier modeled IRQ, outside the pump. */
static void test_heartbeat_exclusion(int inherited)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION irq;
    RDCV_CLOCK_LIMITS limits;
    u32 f, sets;
    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    th.callback_us = p.CallbackUs = 1350;
    th.boundary_us = p.BoundaryUs = 350;
    p.Inventory[0].LockUs = p.Actual[0].LockUs = 150;
    p.Inventory[0].IfOffUs = p.Actual[0].IfOffUs = 250;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "heartbeat exclusion: fixture admitted");
        return;
    }
    f = cpu_save_cli();
    service_interrupt_depth++;
    if (rdcv_irq_span_begin(p.Inventory[0].Controller, &irq) == RDCV_OK) {
        fake_advance(inherited ? 270 : 65);
        rdcv_irq_span_end(p.Inventory[0].Controller, &irq);
    } else CHECK(0, "heartbeat exclusion: first IRQ admitted");
    service_interrupt_depth--;
    vmm_cancel_timeout(timer_handle);
    sets = fake_sets;
    fake_timeout_cost = inherited ? 300 : 410;
    vxd_timer(0, NULL);
    cpu_restore(f);
    CHECK(service_limits(limits) && limits.SpanOverruns && !running && !timer_handle,
          "heartbeat exclusion: callback and timer setup share the preceding IRQ span");
    if (!inherited)
        CHECK(fake_timeout_cost + 65 < p.SetIfOffUs && !running,
              "heartbeat exclusion: callback enforces its own maximum below the set ceiling");
    CHECK(fake_sets - sets == (u32)!inherited,
          "heartbeat exclusion: inherited headroom is checked before timer setup");
}

/* IF-enabled control reached when the heartbeat retry restores flags. */
static void close_on_heartbeat_retry(void)
{
    fake_irq_hook = NULL;
    CHECK(running && rdcv_close_admission(0) == RDCV_OK,
          "heartbeat retry: stop can close during the eligible interval");
}

/* IF-enabled VMM callback inherits a recent exclusion with no headroom. */
static void test_heartbeat_retry(int closing)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION irq;
    u32 f, sets;

    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    th.callback_us = p.CallbackUs = 1350;
    th.boundary_us = p.BoundaryUs = 350;
    p.Inventory[0].LockUs = p.Actual[0].LockUs = 150;
    p.Inventory[0].IfOffUs = p.Actual[0].IfOffUs = 250;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "heartbeat retry: fixture admitted");
        return;
    }
    fake_advance(1000);
    service_irq0_auto = 0;
    f = cpu_save_cli();
    service_interrupt_depth++;
    if (rdcv_irq_span_begin(p.Inventory[0].Controller, &irq) == RDCV_OK) {
        fake_advance(225);
        rdcv_irq_span_end(p.Inventory[0].Controller, &irq);
    } else CHECK(0, "heartbeat retry: inherited IRQ admitted");
    service_interrupt_depth--;
    cpu_restore(f);
    fake_advance(65);
    vmm_cancel_timeout(timer_handle);
    sets = fake_sets;
    if (closing) fake_irq_hook = close_on_heartbeat_retry;
    vxd_timer(0, NULL);
    fake_irq_hook = NULL;
    if (closing)
        CHECK(!running && fake_sets == sets && !timer_handle && !event_handle,
              "heartbeat retry: closing prevents all further delivery");
    else
        CHECK(running && fake_sets == sets + 1 && timer_handle,
              "heartbeat retry: IF-enabled callback retries before registering delivery");
}

/* IF-clear VMM delivery following a legal IRQ span, outside the pump. */
static void test_heartbeat_refused(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION irq;
    RDCV_CLOCK_LIMITS limits;
    u32 flags, sets, generation;

    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    th.stop_request = stop_request;
    th.callback_us = p.CallbackUs = 1350;
    th.boundary_us = p.BoundaryUs = 350;
    p.Inventory[0].LockUs = p.Actual[0].LockUs = 150;
    p.Inventory[0].IfOffUs = p.Actual[0].IfOffUs = 250;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "heartbeat refusal: fixture armed");
        return;
    }
    generation = rdcv_contain_generation();
    fake_advance(th.period_ms * 1000UL - 290);
    service_irq0_auto = 0;
    flags = cpu_save_cli();
    service_interrupt_depth++;
    if (rdcv_irq_span_begin(p.Inventory[0].Controller, &irq) == RDCV_OK) {
        fake_advance(225);
        rdcv_irq_span_end(p.Inventory[0].Controller, &irq);
    } else CHECK(0, "heartbeat refusal: inherited IRQ admitted");
    service_interrupt_depth--;
    fake_advance(65);
    CHECK(running && !elapsed_span_overruns && !stop_handoffs &&
          rdcv_clock_window(p.BoundaryUs) == RDCV_OK &&
          merged_open && !el_merge_fits(el_tsc(), p.BoundaryUs),
          "heartbeat refusal: live hard window and insufficient merged headroom");
    CHECK(timer_handle && fake_timers_of((void *)thk_timer) == 1 &&
          !defer_handle && !event_handle && !fake_nev,
          "heartbeat refusal: only the heartbeat is outstanding");
    /* VMM consumes this one-shot as it enters the callback with IF clear. */
    vmm_cancel_timeout(timer_handle);
    sets = fake_sets;
    vxd_timer(0, NULL);
    CHECK(!running && stop_handoffs == 1 && !active && !(cpu_flags() & 0x200) &&
          service_limits(limits) && limits.Status.State == RDCV_CLOCK_CLOSING &&
          handoff_claimed && rdcv_contain_generation() == generation &&
          limits.Status.Reason == RDCV_CLOCK_NO_TIMER_PROOF && !limits.SpanOverruns,
          "heartbeat refusal: closes and hands off at the counted boundary");
    CHECK(fake_sets == sets && !fake_nev && !timer_handle && !defer_handle &&
          !event_handle && !t_passes && !fake_cfc_outs,
          "heartbeat refusal: no delivery, controller work or early fence");
    vxd_timer(0, NULL);
    CHECK(stop_handoffs == 1, "heartbeat refusal: late callback cannot repeat the handoff");
    cpu_restore(flags);
}

static u32 tail_exits, tail_busy, tail_exit_cost;

/* IF clear, immediately before the tail's final TSC sample. */
static void observe_tail_end(u32 guard, u32 pending)
{
    tail_exits++;
    tail_busy |= guard | pending;
    if (!guard && !pending) fake_advance(tail_exit_cost);
    CHECK(!(cpu_flags() & 0x200), "pump tail exclusion: caller flags still excluded");
}

/* IF-enabled test control, outside the pump with zero lock and IRQ depth. */
static void test_tail_exclusion(int expensive_exit)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    RDCV_RESERVATION irq;
    u32 f;
    double phase;
    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK || !pump_enter()) {
        CHECK(0, "pump tail exclusion: fixture owns the guard");
        return;
    }
    if (expensive_exit) {
        phase = fake_reference_us() - fake_serviced_ticks() * fake_period_us();
        fake_advance((u32)(fake_period_us() - phase) + 100);
        f = cpu_save_cli();
        service_interrupt_depth++;
        if (rdcv_irq_span_begin(p.Inventory[0].Controller, &irq) == RDCV_OK) {
            fake_advance(470);
            rdcv_irq_span_end(p.Inventory[0].Controller, &irq);
        } else CHECK(0, "pump tail exclusion: preceding IRQ admitted");
        service_interrupt_depth--;
        cpu_restore(f);
    }
    owed = 1;
    tail_exits = tail_busy = 0;
    tail_exit_cost = expensive_exit ? 140 : 0;
    fake_exclusion_observe = observe_tail_end;
    pump_leave(0);
    fake_exclusion_observe = NULL;
    CHECK(tail_exits == 1 && !tail_busy && !busy && !owed &&
          (cpu_flags() & 0x200),
          "pump tail exclusion: guard cleanup precedes the final exclusion sample");
    if (expensive_exit)
        CHECK(service_limits(limits) && limits.SpanOverruns && !running &&
              !timer_handle && !event_handle,
              "pump tail exclusion: the final edge can overrun the merged span");
}

/* IF clear, under the stop guard at the end of the selected slot's scan. */
static void delay_closing_scan(u32 guard, u32 pending)
{
    (void)pending;
    if (guard) fake_advance(120);
}

/* IF-enabled test control outside the pump, with one deadline ready to run. */
static void test_stop_scan_maximum(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    int result;

    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    th.defer_run = sync_deadline_run;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK ||
        rdcv_close_admission(0) != RDCV_OK) {
        CHECK(0, "closing scan: fixture closing");
        return;
    }
    rdcv_defer_record(0, 1);
    fake_advance(2000);
    fake_exclusion_observe = delay_closing_scan;
    result = rdcv_defer_service(p.CallbackUs + p.BoundaryUs);
    fake_exclusion_observe = NULL;
    CHECK(result == RDCV_ERR_CLOCK && service_limits(limits) &&
          limits.SpanOverruns && slot[0].state == SLOT_PENDING &&
          !sync_deadline_at && !reservation_depth && !busy,
          "closing scan: bracket overrun keeps the selected callback pending");
}

/* IF-enabled control outside the pump, closing with one pass left. */
static void test_stop_pump_partial(void)
{
    RDCV_CLOCK_PROFILE p;
    u32 charge, step;
    start();
    service_profile(&p, 0x030A);
    FAKE_ROOMY_CLOCK(&p);
    service_tsc_select(&p);
    th.defer_run = sync_deadline_run;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK || rdcv_close_admission(0) != RDCV_OK) {
        CHECK(0, "partial stop pump: fixture closing");
        return;
    }
    rdcv_deferred_ready(1);
    charge = p.CallbackUs + p.BoundaryUs;
    rdcv_defer_record(0, 1);
    CHECK(slot[0].proved, "partial stop pump: deadline recorded before the window narrows");
    fake_advance(p.MaxUncheckedUs - charge - 1500);
    for (step = 0; step < 100 && rdcv_clock_stop_window(charge + 250) == RDCV_OK; step++)
        fake_advance(20);
    CHECK(rdcv_clock_stop_window(charge) == RDCV_OK, "partial stop pump: first charge still fits");
    rdcv_defer_record(1, 100);
    CHECK(slot[1].proved, "partial stop pump: later deadline recorded");
    stop_deferred_cost = 350;
    CHECK(rdcv_stop_pump(2 * charge + 50) == 0 && t_deferred == 1 &&
          slot[0].state == SLOT_PENDING && !sync_deadline_at &&
          rdcv_clock_stop_window(charge) == RDCV_ERR_CLOCK && !busy && !active,
          "partial stop pump: completed pass survives refusal of the next deadline scan");
    rdcv_defer_close(0);
    CHECK(rdcv_defer_service(charge) == 0 && slot[1].state == SLOT_PENDING,
          "stop deadline scan: an unrun slot needs only its scan allowance");
    CHECK(rdcv_defer_service(charge + 50) == 0 && slot[1].state == SLOT_PENDING,
          "stop deadline scan: surplus call budget does not turn a future slot into a run");
}

/* IF-enabled test control, unlocked and with zero interrupt depth. */
static void test_service_kick_registration(void)
{
    RDCV_CLOCK_PROFILE p;
    start();
    service_profile(&p, 0x030A);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "0115 kick registration: fixture armed");
        return;
    }
    fake_event_refusals = 1;
    rdcv_kick();
    CHECK(!running && !fake_nev && !fake_timers_of((void *)thk_timer),
          "0115 kick registration: zero event handle closes delivery immediately");
}

/* IF-enabled test control with modeled IRQ entry at zero contract lock depth. */
static void test_irq_work_context(void)
{
    RDCV_CLOCK_PROFILE p;
    start();
    service_profile(&p, 0x030A);
    FAKE_ROOMY_CLOCK(&p);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "IRQ work context: fixture armed");
        return;
    }
    service_interrupt_depth++;
    rdcv_inline_poll();
    service_interrupt_depth--;
    CHECK(!t_inline, "IRQ work context: IF-enabled inline poll runs no callback");
    irq_wait_probe = 1;
    vxd_event(0, NULL);
    CHECK(irq_wait_returned && service_worker_result == RDCV_WAIT_FAULT &&
          w.state != W_PARKED && !reservation_depth && !service_interrupt_depth,
          "IRQ work context: IF-enabled worker wait faults without parking");
}

/* IF-enabled normal exit, before first dispatch and outside the pump. */
static void test_xhci_normal_exit(void)
{
    RDCV_CLOCK_PROFILE p;
    u32 begin;
    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    p.StopReserveUs = 84000;
    p.DosStopCapUs = 79000;
    p.StopSegmentUs = 75000;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK ||
        rdcv_close_admission(0) != RDCV_OK) {
        CHECK(0, "xHCI quiesce: fixture closing");
        return;
    }
    fake_advance((u32)fake_period_us() + 1);
    begin = fake_us;
    stop_halt_at = begin + 30000UL;
    stop_model_xhci = 1;
    rdcv_wake();
    CHECK(rdcv_stop_unwind() == RDCV_ERR_ACTIVE && w.state == W_PARKED &&
          !xhci_command && !xhci_iman && xhci_status_reads == 501 &&
          !stop_halt_proved,
          "xHCI quiesce: mask interrupts, clear Run/Stop, poll and park");
    fake_advance(11000);
    {
        int result = rdcv_stop_unwind();
        if (result != RDCV_ERR_ACTIVE || xhci_status_reads != 502)
            printf("xHCI first sleep: unwind %d, reads %lu, time %lu\n",
                   result, xhci_status_reads, fake_us - begin);
        CHECK(result == RDCV_ERR_ACTIVE && w.state == W_PARKED &&
          xhci_status_reads == 502 && !stop_halt_proved,
          "xHCI quiesce: first sleep followed by an unhalted register read");
    }
    fake_advance(11000);
    CHECK(rdcv_stop_unwind() == RDCV_OK && stop_halt_proved &&
          xhci_sleeps == 2 && xhci_status_reads == 503 &&
          fake_us - begin >= 25000UL && !reservation_depth,
          "xHCI quiesce: normal exit proves USBSTS.HCH after the resumed waits");
}

/* IF-enabled normal exit on the rounded non-parking xHCI path. */
static void test_xhci_stop_budget(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    u32 begin;

    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    p.StopReserveUs = 84000;
    p.DosStopCapUs = 79000;
    p.StopSegmentUs = 75000;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK ||
        rdcv_close_admission(0) != RDCV_OK) {
        CHECK(0, "xHCI stop budget: fixture closing");
        return;
    }
    fake_advance((u32)fake_period_us() + 1);
    stop_model_xhci = 1;
    stop_halt_at = fake_us + p.DosStopCapUs + 1;
    xhci_stop_cancel = 1;
    begin = fake_us;
    rdcv_wake();
    {
        int result = rdcv_stop_unwind();
        if (service_limits(limits) && (result != RDCV_OK || limits.SpanOverruns ||
                                       xhci_cancelled_pieces != 300))
            printf("xHCI stop budget: unwind %d, span overruns %lu, reason %lu, reads %lu, stalls %lu, time %lu\n",
                   result, limits.SpanOverruns, limits.Status.Reason,
                   xhci_status_reads, xhci_cancelled_pieces, fake_us - begin);
        CHECK(result == RDCV_OK && service_limits(limits) &&
          !limits.SpanOverruns && xhci_status_reads == 504 &&
          xhci_cancelled_pieces == 300 && !xhci_sleeps && !stop_halt_proved &&
          fake_us - begin >= 40000UL && fake_us - begin <= p.StopSegmentUs &&
          !busy && !reservation_depth,
          "xHCI stop budget: one segment covers all forty milliseconds under cancellation");
    }
}

/* IF-enabled setup. An insufficient gap is part of the inherited wall age. */
static void test_merged_wall_age(void)
{
    RDCV_CLOCK_PROFILE p;
    u32 flags;
    int second;

    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "merged wall age: fixture armed");
        return;
    }
    service_irq0_auto = 0;
    fake_advance(1000);
    flags = cpu_save_cli();
    if (rdcv_clock_exclusion_try_begin(410) != RDCV_OK) {
        cpu_restore(flags);
        CHECK(0, "merged wall age: first exclusion admitted");
        return;
    }
    fake_advance(390);
    (void)rdcv_clock_exclusion_end();
    cpu_restore(flags);
    fake_advance(80);
    flags = cpu_save_cli();
    second = rdcv_clock_exclusion_try_begin(160);
    if (second == RDCV_OK) (void)rdcv_clock_exclusion_end();
    cpu_restore(flags);
    CHECK(second == RDCV_ERR_CLOCK,
          "merged wall age: charge the unproved gap before the second exclusion");
}

/* IF-enabled synchronous caller, no contract lock or interrupt depth. */
static int done_second_pass(void *context)
{
    u32 *passes = (u32 *)context;
    return ++*passes == 2;
}

static u32 sync_guard_events;

/* IF-enabled fake scheduler. A dispatched event must defer to the sync guard. */
static void dispatch_during_sync(void)
{
    if (!sync_held || !busy) return;
    fake_fire_timers();
    if (fake_nev) {
        sync_guard_events++;
        fake_run_events();
    }
}

/* IF-enabled control, outside the pump, no lock or interrupt depth. */
static void test_sync_gap(int near_end)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    u32 passes = 0, before, serviced, deadline = 0;
    int result;
    double phase;
    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    p.PitReload = fake_service_reload = 2386;
    p.Irq0Advance = 2;
    p.SetIfOffUs = 1880;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK || !service_limits(limits)) {
        (void)service_limits(limits);
        printf("synchronous gap fixture clock state %lu, reason %lu\n",
               limits.Status.State, limits.Status.Reason);
        CHECK(0, "synchronous gap: fixture armed");
        return;
    }
    phase = fake_reference_us() - fake_serviced_ticks() * fake_period_us();
    fake_advance((u32)(2 * fake_period_us() - phase) +
                 (near_end ? (u32)fake_period_us() - 100 : 100));
    if (rdcv_sync_begin() != RDCV_OK) {
        CHECK(0, "synchronous gap: fixture owns the guard");
        return;
    }
    CHECK(limits.SyncDeadlineBaseUs == limits.ArmUs + p.SetIfOffUs +
          limits.RetryUs + limits.DispatchUs + limits.ProofFixedUs &&
          rdcv_clock_sync_deadline(10, &deadline) == RDCV_OK &&
          deadline >= limits.SyncDeadlineBaseUs,
          "synchronous deadline: arming, opportunity, dispatch and request proof");
    rdcv_kick();
    sync_guard_events = 0;
    fake_irq_hook = dispatch_during_sync;
    before = fake_us;
    serviced = service_irq0_serviced;
    result = rdcv_pump_until(done_second_pass, service_pump_expire, &passes, 10);
    fake_irq_hook = NULL;
    CHECK(result == 1 && passes == 2 && fake_us - before <= deadline &&
          service_irq0_serviced - serviced < 2 && sync_guard_events &&
          running && !t_dropped && !busy && !active && !sync_held,
          "synchronous gap: guard-held delivery does not wait for two IRQ0 observations");
}

static u32 sync_pic_until;

/* IF enabled in the retry. Model a line briefly unmasked for acceptance. */
static void accept_irq0_after_masked_polls(void)
{
    if (fake_us < sync_pic_until) return;
    fake_if_tsc_hook = NULL;
    service_irq0_auto = 1;
    service_irq0_observe();
}

/* IF restored after the tail. Rule (b) cannot prove with the line masked. */
static void mask_sync_pic_in_retry(void)
{
    fake_irq_hook = NULL;
    fake_pic_mask = 1;
    sync_pic_until = fake_us + 125;
    fake_if_tsc_hook = accept_irq0_after_masked_polls;
}

/* IF-enabled synchronous dispatch with a PIC failure before IRQ0 proof. */
static void test_sync_retry_pic_then_irq0(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    u32 passes = 0, deadline, begin;
    int result;

    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK || rdcv_sync_begin() != RDCV_OK ||
        !service_limits(limits) || rdcv_clock_sync_deadline(10, &deadline) != RDCV_OK) {
        CHECK(0, "synchronous PIC retry: fixture owns the guard");
        return;
    }
    fake_advance((u32)(fake_period_us() - 200 -
                       (fake_reference_us() - fake_serviced_ticks() * fake_period_us()) +
                       fake_period_us()));
    fake_serve_now();
    service_irq0_auto = 0;
    fake_gap_interrupt = mask_sync_pic_in_retry;
    begin = fake_us;
    result = rdcv_pump_until(done_second_pass, service_pump_expire, &passes, 10);
    fake_if_tsc_hook = NULL;
    fake_pic_mask = 0;
    if (!running || passes != 2)
        printf("PIC retry result %d passes %lu elapsed %lu until %lu limit %lu reason %lu\n",
               result, passes, fake_us - begin, sync_pic_until - begin, limits.RetryUs,
               elapsed_limits.Status.Reason);
    CHECK(result == 1 && passes == 2 && running && !busy &&
          fake_us >= sync_pic_until && fake_us - begin <= deadline,
          "synchronous PIC retry: failed PIC poll leaves time for IRQ0 proof");
}

/* IF-enabled synchronous completion check, under the pump guard. */
static int mask_sync_gap(void *context)
{
    u32 *passes = (u32 *)context;

    ++*passes;
    fake_pic_mask |= 1;
    return 0;
}

/* IF-enabled control. A masked IRQ0 at the tail cannot prove a gap. */
static void test_sync_gap_refusal(void)
{
    RDCV_CLOCK_PROFILE p;
    u32 passes = 0, begin;
    int result;

    start();
    service_profile(&p, 0x030A);
    FAKE_ROOMY_CLOCK(&p);
    service_tsc_select(&p);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK || rdcv_sync_begin() != RDCV_OK) {
        CHECK(0, "synchronous gap refusal: fixture owns the guard");
        return;
    }
    fake_advance(3100);
    begin = fake_us;
    result = rdcv_pump_until(mask_sync_gap, service_pump_expire, &passes, 10);
    fake_pic_mask = 0;
    CHECK(result == 0 && passes == 1 && fake_us - begin < 10000 &&
          !t_dropped && !running && !busy && !active && !sync_held,
          "synchronous gap refusal: no expiry callback before the request minimum");
}

/* IF-enabled test control, before any qualified work and outside the pump. */
static void test_ehci_stop_window(void)
{
    RDCV_CLOCK_PROFILE p;
    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK ||
        rdcv_close_admission(0) != RDCV_OK) {
        CHECK(0, "EHCI WaitOp: fixture closing");
        return;
    }
    fake_advance(p.MaxUncheckedUs - 30000);
    stop_model_ehci = 1;
    rdcv_wake();
    CHECK(rdcv_stop_unwind() == RDCV_OK && ehci_scalar_ms > 50 &&
          rdcv_clock_stop_window(0) == RDCV_ERR_CLOCK && ehci_retained &&
          !stop_run_bit && !stop_halt_proved && !busy && !reservation_depth,
          "EHCI WaitOp: expired stop window returns the unproved halt and retains the controller");
}

/* IF-enabled test control outside the pump, with IRQ0 observation suppressed
   between a modeled IRQ and the live due-slot scan. */
static void test_live_due_exclusion(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    RDCV_RESERVATION irq;
    u32 f;
    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    th.defer_run = sync_deadline_run;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "live due exclusion: fixture armed");
        return;
    }
    rdcv_defer_record(0, 10);
    f = cpu_save_cli();
    service_irq0_serviced++;
    service_interrupt_depth++;
    if (rdcv_irq_span_begin(p.Inventory[0].Controller, &irq) == RDCV_OK) {
        fake_advance(460);
        rdcv_irq_span_end(p.Inventory[0].Controller, &irq);
    } else CHECK(0, "live due exclusion: first IRQ admitted");
    service_interrupt_depth--;
    service_irq0_auto = 0;
    fake_pic_mask |= 1;
    cpu_restore(f);
    CHECK(rdcv_clock_stamp(&w.call_start) == RDCV_OK,
          "live due exclusion: slice stamp proved");
    slice_active = 1;
    defer_due();
    slice_active = 0;
    CHECK(service_limits(limits) && !limits.SpanOverruns && !limits.Status.Reason && running &&
          slot[0].state == SLOT_PENDING && !sync_deadline_at,
          "live due exclusion: refuse the scan when its bound exceeds remaining headroom");
}

/* Modeled fault and same-slot request on the scan's IF restore. */
static void fault_on_due_restore(void)
{
    fake_irq_hook = NULL;
    rdcv_clock_fault(RDCV_CLOCK_NO_TIMER_PROOF);
    rdcv_defer_record(0, 100);
}

/* IF clear at the end of the live scan, before its flags restore. */
static void interrupt_due_scan(u32 guard, u32 pending)
{
    (void)guard;
    (void)pending;
    fake_exclusion_observe = NULL;
    fake_irq_hook = fault_on_due_restore;
}

/* IF clear inside the scan, before selection consumes the slot. */
static void fault_before_due_selection(void)
{
    fake_scan_admitted = NULL;
    fault_on_due_restore();
}

/* IF-enabled control with a pending, already-due deadline. */
static void test_due_restore_fault(int reserved)
{
    RDCV_CLOCK_PROFILE p;
    u32 due[2], charge;

    start();
    service_profile(&p, 0x030A);
    FAKE_ROOMY_CLOCK(&p);
    service_tsc_select(&p);
    th.defer_run = sync_deadline_run;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "due restore: fixture armed");
        return;
    }
    rdcv_defer_record(0, 1);
    due[0] = slot[0].due_count[0];
    due[1] = slot[0].due_count[1];
    fake_advance(2000);
    CHECK(rdcv_clock_stamp(&w.call_start) == RDCV_OK, "due restore: slice stamp proved");
    slice_active = 1;
    busy = 1;
    if (reserved) fake_exclusion_observe = interrupt_due_scan;
    else fake_scan_admitted = fault_before_due_selection;
    defer_due();
    busy = 0;
    slice_active = 0;
    if (reserved) {
        CHECK(!running && sync_deadline_at && !reservation_depth &&
              slot[0].state == SLOT_PENDING && slot[0].proved &&
              slot[0].due_count[0] != due[0] && slot[0].due_count[1] == due[1] &&
              rdcv_defer_service(p.CallbackUs + p.BoundaryUs) == 0,
              "due restore: reserved callback runs and leaves the later request pending");
        return;
    }
    CHECK(!running && slot[0].state == SLOT_PENDING && slot[0].proved &&
          slot[0].due_count[0] == due[0] && slot[0].due_count[1] == due[1] &&
          !sync_deadline_at && !reservation_depth,
          "due restore: fault and same-slot request preserve the selected deadline");
    charge = p.CallbackUs + p.BoundaryUs;
    CHECK(rdcv_defer_service(charge) == 1 && sync_deadline_at &&
          rdcv_defer_service(charge) == 0,
          "due restore: closing drains the original request exactly once");
}

/* IF-enabled control: leave a measured IRQ exclusion open for merging. */
static void retry_slice_irq(const RDCV_CLOCK_PROFILE *p)
{
    RDCV_RESERVATION irq;
    u32 f = cpu_save_cli();

    service_interrupt_depth++;
    if (rdcv_irq_span_begin(p->Inventory[0].Controller, &irq) == RDCV_OK) {
        fake_advance(460);
        rdcv_irq_span_end(p->Inventory[0].Controller, &irq);
    } else CHECK(0, "slice retry: inherited IRQ admitted");
    service_interrupt_depth--;
    cpu_restore(f);
}

/* IF-enabled control with only a few microseconds of spare slice. */
static void test_slice_admission_retry(int scan)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION reservation;
    int started = 0;

    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    th.defer_run = sync_deadline_run;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "slice retry: fixture armed");
        return;
    }
    rdcv_defer_record(0, 1);
    fake_advance(2000);
    service_irq0_auto = 0;
    retry_slice_irq(&p);
    CHECK(rdcv_clock_stamp(&w.call_start) == RDCV_OK, "slice retry: slice stamp proved");
    slice_us = p.CallbackUs + p.BoundaryUs + 50;
    slice_active = 1;
    CHECK(!rdcv_budget_spent(), "slice retry: next step fits before admission");
    if (scan) defer_due();
    else if ((started = callback_start(&reservation)) != 0) rdcv_reserve_end(&reservation);
    CHECK(running && rdcv_budget_spent() && !reservation_depth,
          "slice retry: opportunity consumed the spare slice");
    if (scan)
        CHECK(slot[0].state == SLOT_PENDING && !sync_deadline_at,
              "slice retry: due scan retains its deadline when admission spends the slack");
    else
        CHECK(!started, "slice retry: admitted callback is skipped when its bound no longer fits");
    slice_active = 0;
}

/* IF-enabled empty pump. Its last callback must fit after the retry. */
static void test_after_event_admission_retry(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_ELAPSED entry;
    int tail;

    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    p.Irq0Advance = 0;
    p.Irq0Serviced = NULL;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "after_event retry: fixture armed");
        return;
    }
    fake_advance(2000);
    retry_slice_irq(&p);
    CHECK(rdcv_clock_stamp(&entry) == RDCV_OK, "after_event retry: slice stamp proved");
    slice_us = p.BoundaryUs + p.PumpTailUs + 65;
    w.state = W_DEAD;
    busy = 1;
    tail = pump_pass(NULL, NULL, NULL, &entry);
    if (!tail || !running || t_after || reservation_depth)
        printf("after_event retry state: tail %d running %lu after %lu reservation %lu reason %lu\n",
               tail, running, t_after, reservation_depth, elapsed_limits.Status.Reason);
    CHECK(tail && running && !t_after && !reservation_depth,
          "after_event retry: admission spends the slack and leaves the tail");
    pump_leave(tail);
    CHECK(running && !busy, "after_event retry: tail stays within the slice");
}

/* IF-enabled VMM callback with slow counted-entry work under the initial CLI. */
static void test_timeout_prefix(int heartbeat)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;

    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "time-out prefix: fixture armed");
        return;
    }
    fake_advance(1000);
    if (heartbeat) vmm_cancel_timeout(timer_handle);
    fake_callout_prefix_us = p.BoundaryUs + 1;
    if (heartbeat) vxd_timer(0, NULL);
    else vxd_defer(0, NULL);
    fake_callout_prefix_us = 0;
    CHECK(service_limits(limits) && limits.SpanOverruns && !running &&
          !timer_handle && !event_handle && !active,
          "time-out prefix: counted-entry work belongs to the measured exclusion");
}

/* IF clear during the first stop scan; model more wall time than a slot debit. */
static void delay_future_stop_scan(u32 guard, u32 pending)
{
    (void)guard;
    (void)pending;
    fake_exclusion_observe = NULL;
    fake_advance(30);
}

/* IF clear after joint stop scan admission and before the wall debit. */
static void delay_retry_stop_scan(void)
{
    fake_advance(75);
}

/* IF-enabled closing control. Keep the next due slot when the scan spends its slack. */
static void test_stop_scan_wall_budget(int retry)
{
    RDCV_CLOCK_PROFILE p;
    u32 charge, begin, budget, next = retry ? 3 : 1;
    int result;

    start();
    service_profile(&p, 0x030A);
    if (!retry) FAKE_ROOMY_CLOCK(&p);
    service_tsc_select(&p);
    th.defer_run = sync_deadline_run;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "stop scan wall budget: fixture armed");
        return;
    }
    rdcv_defer_record(0, 100);
    if (retry) {
        rdcv_defer_record(1, 100);
        rdcv_defer_record(2, 100);
    }
    rdcv_defer_record(next, 1);
    fake_advance(2000);
    if (retry) {
        service_irq0_auto = 0;
        retry_slice_irq(&p);
    }
    CHECK(rdcv_close_admission(0) == RDCV_OK, "stop scan wall budget: fixture closing");
    charge = p.CallbackUs + p.BoundaryUs;
    budget = charge + p.TailSlotUs;
    if (retry) {
        budget += p.SetIfOffUs - 460 + elapsed_limits.RetryUs + p.EdgeUs;
        fake_scan_admitted = delay_retry_stop_scan;
    } else fake_exclusion_observe = delay_future_stop_scan;
    begin = fake_us;
    result = rdcv_defer_service(budget);
    fake_scan_admitted = NULL;
    fake_exclusion_observe = NULL;
    if (result || slot[next].state != SLOT_PENDING)
        printf("stop scan wall budget state: retry %d result %d next %d spent %lu budget %lu overruns %lu\n",
               retry, result, slot[next].state, fake_us - begin, budget, elapsed_span_overruns);
    CHECK(result == 0 && slot[0].state == SLOT_PENDING && slot[next].state == SLOT_PENDING &&
          !reservation_depth,
          "stop scan wall budget: future slot consumes more than its minimum debit");
    if (retry) {
        CHECK(fake_us - begin >= p.IrqLatencyUs,
              "stop scan wall budget: future joint admission spends a proved opportunity");
        CHECK(fake_us - begin <= budget,
              "stop scan wall budget: admitted retry stays within the caller budget");
    }
}

static u32 short_stop_retry_polls;

/* IF enabled at a TSC sample, including one inside the opportunity poll. */
static void count_short_stop_retry_poll(void)
{
    short_stop_retry_polls++;
}

/* IF-enabled closing control. A pending slot cannot start an unaffordable retry. */
static void test_stop_scan_short_retry(int due, int near_expiry)
{
    RDCV_CLOCK_PROFILE p;
    u32 budget, begin, charge, step;
    int result;

    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    th.defer_run = sync_deadline_run;
    th.callback_us = p.CallbackUs = 180;
    p.SetIfOffUs = 500;
    p.StopSegmentUs = 2000;
    p.Inventory[0].IfOffUs = 100;
    p.Actual[0].IfOffUs = 100;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "stop scan short retry: fixture armed");
        return;
    }
    /* Exercise the scan with a long retry independently of the stall budget. */
    p.IrqLatencyUs = elapsed_profile.IrqLatencyUs = 420;
    elapsed_limits.RetryUs = el_retry_limit(&p, elapsed_limits.SlowRateNum[0],
                                            elapsed_limits.FastRateNum[0]);
    rdcv_defer_record(0, due ? 1 : 100);
    fake_advance(2000);
    CHECK(rdcv_close_admission(0) == RDCV_OK, "stop scan short retry: fixture closing");
    service_irq0_auto = 0;
    charge = p.CallbackUs + p.BoundaryUs;
    if (near_expiry) {
        fake_advance(p.MaxUncheckedUs - charge - 6000);
        for (step = 0; step < 300 && rdcv_clock_stop_window(charge + 530) == RDCV_OK; step++)
            fake_advance(20);
    }
    service_interrupt_depth++;
    /* An exclusion inherited by the closing scan need not belong to its slot. */
    {
        u32 f = cpu_save_cli(), origin[2];
        rdcv_clock_exclusion_origin(origin);
        CHECK(rdcv_clock_exclusion_admit_from(&f, p.SetIfOffUs, origin) == RDCV_OK,
              "stop scan short retry: inherited exclusion admitted");
        fake_advance(440);
        CHECK(rdcv_clock_exclusion_end() == RDCV_OK,
              "stop scan short retry: inherited exclusion fits");
        cpu_restore(f);
    }
    service_interrupt_depth--;
    budget = due ? charge : p.TailSlotUs + 10;
    if (near_expiry) {
        CHECK(rdcv_clock_stop_window(charge) == RDCV_OK &&
              rdcv_clock_stop_window(charge + 100) == RDCV_ERR_CLOCK,
              "stop scan short retry: base fits but the hard window leaves little slack");
        budget += 2 * elapsed_limits.RetryUs;
    } else {
        CHECK(budget < elapsed_limits.RetryUs,
              "stop scan short retry: caller budget is shorter than the retry");
    }
    begin = fake_us;
    short_stop_retry_polls = 0;
    fake_if_tsc_hook = count_short_stop_retry_poll;
    result = rdcv_defer_service(budget);
    fake_if_tsc_hook = NULL;
    CHECK(result == RDCV_ERR_CLOCK && slot[0].state == SLOT_PENDING &&
          slot[0].proved && !sync_deadline_at && !reservation_depth &&
          !short_stop_retry_polls && !busy && !active &&
          fake_us - begin <= (near_expiry ? 100 : budget),
          near_expiry ? "stop scan short retry: hard window refuses before polling" :
          due ? "stop scan short retry: due slot refuses before overspending" :
                "stop scan short retry: future slot refuses before overspending");
}

/* IF-enabled closing test control. Leave a measured span without IRQ0 proof. */
static void inherit_stop_span(u32 length)
{
    u32 f = cpu_save_cli(), origin[2];
    rdcv_clock_exclusion_origin(origin);
    CHECK(rdcv_clock_exclusion_admit_from(&f, 500, origin) == RDCV_OK,
          "stop retry: inherited exclusion admitted");
    fake_advance(length);
    CHECK(rdcv_clock_exclusion_end() == RDCV_OK,
          "stop retry: inherited exclusion ended within its ceiling");
    cpu_restore(f);
}

static EL_WORDS stop_fallback_start, stop_fallback_origin;
static u32 stop_fallback_opportunity, stop_fallback_admitted;

/* IF clear immediately after the fallback bookkeeping admission. */
static void check_stop_fallback_span(void)
{
    fake_scan_admitted = NULL;
    stop_fallback_admitted = 1;
    CHECK(exclusion_depth &&
          exclusion_start[exclusion_depth - 1].lo == stop_fallback_origin.lo &&
          exclusion_start[exclusion_depth - 1].hi == stop_fallback_origin.hi,
          "stop scan fallback: bookkeeping is bracketed from the first CLI");
    CHECK(merged_open && merged_start.lo == stop_fallback_start.lo &&
          merged_start.hi == stop_fallback_start.hi &&
          merged_opportunity == stop_fallback_opportunity,
          "stop scan fallback: IF-clear first attempt cannot release the inherited span");
}

/* IF clear after a failed joint admission, with no restore yet. */
static void delay_refused_stop_scan(const u32 origin[2])
{
    EL_WORDS end = el_words(merged_end.lo, merged_end.hi);
    EL_WORDS now;
    CHECK(!(cpu_flags() & 0x200), "stop scan fallback: first attempt holds IF clear");
    stop_fallback_origin = el_words(origin[0], origin[1]);
    fake_advance(25);
    now = el_tsc();
    CHECK(!el_gap_proved(stop_fallback_origin, end, el_edge_upper(stop_fallback_origin, end)) &&
          el_gap_proved(now, end, el_edge_upper(now, end)),
          "stop scan fallback: rule b threshold is crossed with IF clear");
    fake_scan_admitted = check_stop_fallback_span;
}

/* IF-enabled closing control. Only the first attempt crosses rule (b). */
static void test_stop_scan_fallback_origin(void)
{
    RDCV_CLOCK_PROFILE p;
    u32 begin;
    int result;

    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    th.defer_run = sync_deadline_run;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK ||
        rdcv_close_admission(0) != RDCV_OK) {
        CHECK(0, "stop scan fallback: fixture closing");
        return;
    }
    rdcv_defer_record(0, 100);
    service_irq0_auto = 0;
    inherit_stop_span(330);
    fake_advance(p.IrqLatencyUs + p.ForeignRateUs - 10);
    stop_fallback_start = merged_start;
    stop_fallback_opportunity = merged_opportunity;
    stop_fallback_admitted = 0;
    begin = fake_us;
    fake_stop_scan_refused = delay_refused_stop_scan;
    result = rdcv_defer_service(p.CallbackUs + p.BoundaryUs + 40);
    fake_stop_scan_refused = NULL;
    fake_scan_admitted = NULL;
    CHECK(stop_fallback_admitted && fake_us - begin >= 25 &&
          result == 0 && slot[0].state == SLOT_PENDING &&
          !sync_deadline_at && !elapsed_span_overruns,
          "stop scan fallback: future slot reaches bookkeeping after joint refusal");
}

/* IF-enabled closing control. The base reservation fits, but its retry cannot. */
static void test_stop_segment_short_retry(int unwind)
{
    RDCV_CLOCK_PROFILE p;
    u32 charge, step, begin;
    int result;

    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    if (!service_admit(p) || rdcv_arm() != RDCV_OK ||
        rdcv_close_admission(0) != RDCV_OK) {
        CHECK(0, "stop segment retry: fixture closing");
        return;
    }
    service_irq0_auto = 0;
    rdcv_deferred_ready(1);
    rdcv_wake();
    charge = (unwind ? p.StopSegmentUs : p.CallbackUs) + p.BoundaryUs;
    if (unwind) {
        fake_advance(p.MaxUncheckedUs - charge - 6000);
        for (step = 0; step < 400 && rdcv_clock_stop_window(charge + 390) == RDCV_OK; step++)
            fake_advance(20);
    }
    inherit_stop_span(330);
    CHECK(rdcv_clock_stop_window(charge) == RDCV_OK &&
          (!unwind || rdcv_clock_stop_window(charge + 80) == RDCV_ERR_CLOCK),
          "stop segment retry: base fits before admission");
    fake_tsc_read_us = 1;
    short_stop_retry_polls = 0;
    begin = fake_us;
    fake_if_tsc_hook = count_short_stop_retry_poll;
    result = unwind ? rdcv_stop_unwind() : rdcv_stop_pump(charge);
    fake_if_tsc_hook = NULL;
    CHECK(result == RDCV_ERR_CLOCK && !short_stop_retry_polls &&
          fake_us - begin < p.IrqLatencyUs &&
          !t_deferred && !t_passes && !reservation_depth && !busy && !active,
          unwind ? "stop unwind retry: hard window refuses before polling" :
                   "stop pump retry: exact caller budget refuses before polling");
}

/* IF-enabled closing control. A successful retry leaves less for the next slot. */
static void test_stop_pump_retry_debit(void)
{
    RDCV_CLOCK_PROFILE p;
    u32 charge;
    int result;

    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    th.defer_run = sync_deadline_run;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK ||
        rdcv_close_admission(0) != RDCV_OK) {
        CHECK(0, "stop pump retry debit: fixture closing");
        return;
    }
    rdcv_deferred_ready(1);
    rdcv_defer_record(0, 1);
    fake_advance(2000);
    service_irq0_auto = 0;
    inherit_stop_span(330);
    charge = p.CallbackUs + p.BoundaryUs;
    fake_tsc_read_us = 1;
    short_stop_retry_polls = 0;
    fake_if_tsc_hook = count_short_stop_retry_poll;
    result = rdcv_stop_pump(2 * charge);
    fake_if_tsc_hook = NULL;
    CHECK(result == 0 && t_deferred == 1 && short_stop_retry_polls &&
          slot[0].state == SLOT_PENDING && !sync_deadline_at &&
          !reservation_depth && !busy && !active,
          "stop pump retry debit: successful retry leaves the next due slot pending");
}

/* IF-enabled synchronous guard with only the elapsed/PIC opportunity rule. */
static void test_sync_gap_rate(void)
{
    RDCV_CLOCK_PROFILE p;
    u32 begin, passes = 0;
    int result;

    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    p.PitReload = fake_service_reload = 3579;
    p.Irq0Serviced = NULL;
    p.Irq0Advance = 0;
    p.IrqLatencyUs = 969;
    p.SetIfOffUs = 1800;
    p.StopSegmentUs = 6200;
    p.ForeignRateUs = 30;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK || rdcv_sync_begin() != RDCV_OK) {
        CHECK(0, "synchronous rate gap: fixture owns the guard");
        return;
    }
    begin = fake_us;
    fake_sync_gap_us = 0;
    result = rdcv_pump_until(done_second_pass, service_pump_expire, &passes, 10);
    CHECK(result == 1 && passes == 2 && running && !t_dropped && !busy &&
          !active && !sync_held && fake_us - begin < 2 * (999 + p.BoundaryUs) &&
          fake_sync_gap_us >= p.IrqLatencyUs + 2 * p.ForeignRateUs,
          "synchronous rate gap: second foreign window is proved inside the retry cap");
}

static u32 sync_gap_later_end;

/* IF-enabled interrupt edge in the retry. Reopen a helper exclusion after
   the retry's first origin, then leave it for the retained-gap check. */
static void move_sync_gap_end(void)
{
    fake_irq_hook = NULL;
    fake_advance(60);
    vxd_defer(0, NULL);
    sync_gap_later_end = fake_us;
}

/* IF-enabled synchronous guard. A delivery callback changes the retained end. */
static void test_sync_gap_moving_end(void)
{
    RDCV_CLOCK_PROFILE p;
    u32 passes = 0;
    int result;

    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    FAKE_ROOMY_CLOCK(&p);
    p.Irq0Serviced = NULL;
    p.Irq0Advance = 0;
    th.callback_us = p.CallbackUs = 1350;
    th.boundary_us = p.BoundaryUs = 350;
    p.Inventory[0].LockUs = p.Actual[0].LockUs = 150;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK || rdcv_sync_begin() != RDCV_OK) {
        CHECK(0, "synchronous moving gap: fixture owns the guard");
        return;
    }
    sync_gap_later_end = 0;
    fake_sync_gap_us = 0;
    fake_gap_interrupt = move_sync_gap_end;
    result = rdcv_pump_until(done_second_pass, service_pump_expire, &passes, 10);
    CHECK(result == 1 && passes == 2 && running && !t_dropped &&
          event_handle && !fake_gap_interrupt && !busy && !active && !sync_held &&
          sync_gap_later_end && fake_sync_gap_us >= 60 + p.IrqLatencyUs + p.ForeignRateUs,
          "synchronous moving gap: wait for proof from the new retained end");
}

/* IF-enabled qualification of a profile with no provable gap inside its cap. */
static void test_sync_gap_impossible(void)
{
    RDCV_CLOCK_PROFILE p;

    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    /* Leave room for the retry charge so qualification isolates the gap proof. */
    p.PitReload = fake_service_reload = 3579;
    p.SetIfOffUs = p.StopSegmentUs = 2400;
    p.Irq0Serviced = NULL;
    p.Irq0Advance = 0;
    p.IrqLatencyUs = 500;
    p.ForeignRateUs = 499;
    CHECK(!service_admit(p) && elapsed_limits.Status.Reason == RDCV_CLOCK_BAD_INVENTORY,
          "synchronous rate gap: refuse when no foreign-window proof fits the cap");
}

/* IF clear at the end of the scan, before the callback stamp and final sample. */
static void delay_scan_stamp(u32 guard, u32 pending)
{
    EL_WORDS age;
    (void)guard;
    (void)pending;
    fake_exclusion_observe = NULL;
    age = el_ticks_us(el_sub(el_tsc(), exclusion_start[exclusion_depth - 1]),
                      elapsed_limits.SlowRateNum[0], 1);
    if (!age.hi && age.lo < rdcv_host->boundary_us - 7)
        fake_advance(rdcv_host->boundary_us - 7 - age.lo);
    fake_tsc_read_us = 4;
}

static u32 exact_scan_elapsed, exact_pair_elapsed;

/* IF clear. Advance to the requested sampled exclusion ceiling. */
static void fill_scan_budget(EL_WORDS from, u32 maximum)
{
    EL_WORDS elapsed = el_sub(el_tsc(), from);
    EL_WORDS target = el_exclusion_ticks(maximum);
    if (elapsed_ms_before(elapsed, target))
        fake_advance(el_sub(target, elapsed).lo / (u32)fake_tsc_per_us);
}

/* IF clear at the end of the first synchronous tail. */
static void fill_sync_tail(u32 guard, u32 pending)
{
    (void)guard;
    (void)pending;
    fake_exclusion_observe = NULL;
    fake_tsc_read_us = 0;
    fill_scan_budget(exclusion_start[exclusion_depth - 1], rdcv_host->boundary_us - 1);
    fake_tsc_read_us = 1;
}

/* IF enabled in the synchronous completion callback. */
static int done_after_tight_tail(void *context)
{
    u32 *passes = (u32 *)context;
    if (++*passes == 1) {
        fake_exclusion_observe = fill_sync_tail;
        return 0;
    }
    return 1;
}

/* IF enabled in a reserved synchronous completion check. Mask IRQ0
   before the admitted tail and leave the request's zero minimum due. */
static int mask_due_sync_tail(void *context)
{
    service_irq0_auto = 0;
    fake_pic_mask = 1;
    return done_after_tight_tail(context);
}

/* IF-enabled test control, with no lock or interrupt depth. */
static void test_sync_due_tail(int tight)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    u32 passes = 0, serviced;
    int result;

    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    if (!tight) p.Actual[0].IfOffUs = p.Inventory[0].IfOffUs = 300;
    th.after_event = NULL;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK || rdcv_sync_begin() != RDCV_OK) {
        CHECK(0, "synchronous due tail: fixture owns the guard");
        return;
    }
    serviced = service_irq0_serviced;
    result = rdcv_pump_until(mask_due_sync_tail, service_pump_expire, &passes, 0);
    CHECK(passes == 1 && !fake_exclusion_observe &&
          service_irq0_serviced == serviced && (fake_pic_mask & 1),
          "synchronous due tail: admitted tail without IRQ0 service");
    CHECK(result == 0 && !t_dropped && !running && service_limits(limits) &&
          limits.SpanOverruns == 1 && limits.Status.Reason == RDCV_CLOCK_PHASE_EXPIRED,
          tight ? "synchronous due tail: exhausted expiry retry latches a span fault" :
                  "synchronous due tail: spare headroom still requires IRQ0 proof");
    CHECK(!busy && !active && !sync_held,
          "synchronous due tail: ownership released before caller cancellation");
    fake_pic_mask = 0;
    CHECK(rdcv_stop() == RDCV_OK, "synchronous due tail: stopped");
}

static u32 sync_tail_end, sync_tail_late_irq;
static int sync_tail_closed_at_irq;

/* IF restored after the last poll has failed. An IRQ0 now makes the
   next reservation possible, but the request has barely started. */
static void sync_tail_irq_after_retry(void)
{
    fake_irq_hook = NULL;
    fake_pic_mask = 0;
    ++service_irq0_serviced;
    sync_tail_late_irq = fake_us;
    sync_tail_closed_at_irq = !running;
}

/* IF enabled on each retry sample. Arrange acceptance at the restore
   after the first poll beyond the window, without changing that poll. */
static void sync_tail_last_poll(void)
{
    EL_WORDS end = el_words(merged_end.lo, merged_end.hi);
    EL_WORDS now = el_add(end, el_words((fake_us - sync_tail_end) *
                                      (u32)fake_tsc_per_us, 0));

    if (el_edge_upper(now, end) <= elapsed_limits.RetryUs) return;
    fake_if_tsc_hook = NULL;
    fake_irq_hook = sync_tail_irq_after_retry;
}

/* IF enabled in the completion callback, with a SYNC reservation held.
   Leave a legal exclusion with too little room for the pump's tail. */
static int saturate_sync_tail(void *context)
{
    u32 origin[2], f;
    ++*(u32 *)context;
    f = cpu_save_cli();
    rdcv_clock_exclusion_origin(origin);
    CHECK(rdcv_clock_exclusion_admit_from(&f, rdcv_host->boundary_us,
                                         origin) == RDCV_OK,
          "synchronous tail refusal: inherited exclusion admitted");
    fill_scan_budget(exclusion_start[exclusion_depth - 1],
                     rdcv_host->boundary_us - 4);
    service_irq0_auto = 0;
    fake_pic_mask = 1;
    rdcv_clock_exclusion_end();
    sync_tail_end = fake_us;
    cpu_restore(f);
    fake_if_tsc_hook = sync_tail_last_poll;
    return 0;
}

/* IF-enabled synchronous control, with a deliberately masked retry. */
static void test_sync_tail_refusal(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    u32 passes = 0, begin;
    int result;

    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    p.InventoryCount = p.ActualCount = 0;
    p.IrqLatencyUs = 50;
    th.after_event = NULL;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK || rdcv_sync_begin() != RDCV_OK) {
        CHECK(0, "synchronous tail refusal: fixture owns the guard");
        return;
    }
    /* Narrow the tail span independently of the stall budget. */
    elapsed_profile.SetIfOffUs = p.BoundaryUs + 1;
    sync_tail_late_irq = 0;
    sync_tail_closed_at_irq = 0;
    begin = fake_us;
    result = rdcv_pump_until(saturate_sync_tail, service_pump_expire, &passes, 20);
    fake_if_tsc_hook = NULL;
    fake_irq_hook = NULL;
    fake_pic_mask = 0;
    CHECK(sync_tail_late_irq > sync_tail_end &&
          sync_tail_late_irq - sync_tail_end + p.EdgeUs > elapsed_limits.RetryUs,
          "synchronous tail refusal: IRQ0 appears only after the exhausted retry");
    CHECK(sync_tail_closed_at_irq && service_limits(limits) &&
          limits.SpanOverruns == 1 && limits.Status.Reason == RDCV_CLOCK_PHASE_EXPIRED,
          "synchronous tail refusal: latch the exhausted retry before accepting IRQ0");
    CHECK(result == 0 && passes == 1 && fake_us - begin < 20000 &&
          !t_dropped && !busy && !active && !sync_held,
          "synchronous tail refusal: no early expire and ownership released");
}

/* IF-enabled synchronous control. A tight tail must get its IF-enabled poll. */
static void test_sync_gap_tight_tail(void)
{
    RDCV_CLOCK_PROFILE p;
    u32 passes = 0;
    int result;

    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    p.Irq0Advance = 0;
    p.Irq0Serviced = NULL;
    p.InventoryCount = p.ActualCount = 0;
    p.IrqLatencyUs = 50;
    th.after_event = NULL;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK || rdcv_sync_begin() != RDCV_OK) {
        CHECK(0, "synchronous tight tail: fixture owns the guard");
        return;
    }
    /* Narrow the tail span independently of the stall budget. */
    elapsed_profile.SetIfOffUs = p.BoundaryUs + 1;
    fake_sync_gap_us = 0;
    result = rdcv_pump_until(done_after_tight_tail, service_pump_expire, &passes, 10);
    CHECK(result == 1 && passes == 2 && running && !busy && !active && !sync_held &&
          fake_sync_gap_us >= p.IrqLatencyUs &&
          fake_sync_gap_us <= elapsed_limits.RetryUs,
          "synchronous tight tail allows the second pump pass");
}

/* IF enabled, outside interrupt and lock context. Leave a legal exclusion
   at the merged ceiling, then give the due scan a full slice to retry. */
static void test_due_scan_tight_inherited_span(void)
{
    RDCV_CLOCK_PROFILE p;
    u32 flags, origin[2], end_us;

    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    th.defer_run = sync_deadline_run;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "saturated due scan: fixture armed");
        return;
    }
    rdcv_defer_record(0, 1);
    fake_advance(2000);
    CHECK(rdcv_clock_window(p.CallbackUs + p.BoundaryUs + elapsed_limits.RetryUs) == RDCV_OK,
          "saturated due scan: hard window proved");
    service_irq0_auto = 0;
    fake_tsc_read_us = 0;
    flags = cpu_save_cli();
    rdcv_clock_exclusion_origin(origin);
    CHECK(rdcv_clock_exclusion_admit_from(&flags, p.SetIfOffUs, origin) == RDCV_OK,
          "saturated due scan: inherited exclusion admitted");
    fill_scan_budget(el_words(origin[0], origin[1]), p.SetIfOffUs);
    CHECK(rdcv_clock_exclusion_end() == RDCV_OK &&
          el_edge_upper(el_words(merged_end.lo, merged_end.hi), merged_start) == p.SetIfOffUs,
          "saturated due scan: inherited exclusion ends at the ceiling");
    end_us = fake_us;
    cpu_restore(flags);
    fake_tsc_read_us = p.TscReadUs;
    CHECK(rdcv_clock_stamp(&w.call_start) == RDCV_OK, "saturated due scan: slice stamp proved");
    slice_us = 2000;
    slice_active = 1;
    CHECK(!rdcv_budget_spent(), "saturated due scan: callback has slice headroom");
    defer_due();
    slice_active = 0;
    if (!running || elapsed_span_overruns || reservation_depth ||
        slot[0].state != SLOT_OPEN || sync_deadline_at < end_us + p.IrqLatencyUs ||
        sync_deadline_at > end_us + elapsed_limits.RetryUs)
        printf("saturated due scan: running %d overruns %lu depth %lu slot %d end %lu callback %lu now %lu cap %lu\n",
               running, elapsed_span_overruns, reservation_depth, slot[0].state,
               end_us, sync_deadline_at, fake_us, elapsed_limits.RetryUs);
    CHECK(running && !elapsed_span_overruns && !reservation_depth &&
          slot[0].state == SLOT_OPEN && sync_deadline_at >= end_us + p.IrqLatencyUs &&
          sync_deadline_at <= end_us + elapsed_limits.RetryUs,
          "saturated due scan: polls from the retained end and runs within RetryUs");
}

/* IF-enabled pump control. A due slot has no inventory binding. */
static void test_due_scan_set(int masked)
{
    RDCV_CLOCK_PROFILE p;
    u32 flags, origin[2], end_us;

    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    th.defer_run = sync_deadline_run;
    p.InventoryCount = p.ActualCount = fake_nfn = 2;
    p.Inventory[1] = p.Inventory[0];
    p.Inventory[1].Controller = 0;
    p.Inventory[1].PciAddress = 8;
    p.Inventory[1].LockUs = p.Inventory[1].IfOffUs = 100;
    p.Actual[1] = p.Inventory[1];
    fake_fn[1] = fake_fn[0];
    fake_fn[1].dev = 1;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "set-wide live scan: fixture armed");
        return;
    }
    rdcv_defer_record(0, 1);
    fake_advance(2000);
    service_irq0_auto = 0;
    fake_pic_mask = masked ? 1 : 0;
    flags = cpu_save_cli();
    rdcv_clock_exclusion_origin(origin);
    service_irq0_serviced++;
    CHECK(rdcv_clock_exclusion_admit_from(&flags, 315, origin) == RDCV_OK,
          "set-wide live scan: inherited exclusion admitted");
    fake_advance(300);
    CHECK(rdcv_clock_exclusion_end() == RDCV_OK, "set-wide live scan: inherited exclusion fits");
    CHECK(el_merge_fits(el_tsc(), p.BoundaryUs + p.Inventory[1].IfOffUs) &&
          !el_merge_fits(el_tsc(), p.BoundaryUs + p.Inventory[0].IfOffUs),
          "set-wide live scan: inherited room fits only the smaller charge");
    end_us = fake_us;
    cpu_restore(flags);
    fake_tsc_read_us = p.TscReadUs;
    CHECK(rdcv_clock_stamp(&w.call_start) == RDCV_OK, "set-wide live scan: slice proved");
    slice_us = p.CallbackUs + p.BoundaryUs + 50;
    slice_active = 1;
    CHECK(!rdcv_budget_spent(), "set-wide live scan: joint step fits before retry");
    defer_due();
    slice_active = 0;
    CHECK(running && slot[0].state == SLOT_PENDING && !sync_deadline_at &&
          fake_us - end_us >= p.IrqLatencyUs && !reservation_depth && !elapsed_span_overruns,
          masked ? "set-wide live scan: exhausted masked retry leaves the due slot live" :
                   "set-wide live scan: retains the due slot when only the smaller charge fits");
    if (masked) {
        CHECK(merged_open &&
              el_edge_upper(el_tsc(), el_words(merged_end.lo, merged_end.hi)) > elapsed_limits.RetryUs &&
              !elapsed_limits.Status.Reason && !handoff_owed,
              "set-wide live scan: exhausted retry latches no reason");
        fake_pic_mask = 0;
    }
    CHECK(rdcv_clock_stamp(&w.call_start) == RDCV_OK, "set-wide live scan: next slice proved");
    service_irq0_serviced++;
    slice_us = 2000;
    slice_active = 1;
    defer_due();
    slice_active = 0;
    CHECK(running && slot[0].state == SLOT_OPEN && sync_deadline_at && !reservation_depth,
          "set-wide live scan: next admitted slice delivers the retained slot");
}

/* IF clear at the scan exit, after slot selection and before the stamp. */
static void fill_due_scan(u32 guard, u32 pending)
{
    (void)guard;
    (void)pending;
    fake_exclusion_observe = NULL;
    fake_tsc_read_us = 0;
    fill_scan_budget(exclusion_start[exclusion_depth - 1], elapsed_profile.BoundaryUs);
}

/* IF enabled in the reserved callback. Dispatch and its lock spend all
   of IfOffUs from the scan's sampled end. No IRQ0 opportunity intervenes. */
static void fill_due_callback(u32 index)
{
    EL_WORDS end = el_words(merged_end.lo, merged_end.hi);
    u32 flags;
    if (index != 0) return;
    exact_scan_elapsed = el_edge_upper(end, merged_start);
    fake_advance(110);
    flags = rdcv_lock_reserved();
    fill_scan_budget(merged_start, elapsed_profile.SetIfOffUs);
    rdcv_unlock_reserved(flags);
    exact_pair_elapsed = el_edge_upper(el_words(merged_end.lo, merged_end.hi), merged_start);
}

/* IF enabled on the pump stack. Joint admission fits at equality. */
static void test_due_scan_tight_pair(void)
{
    RDCV_CLOCK_PROFILE p;

    start();
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    p.Irq0Advance = 0;
    th.defer_run = fill_due_callback;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "tight scan and callback: fixture armed");
        return;
    }
    rdcv_defer_record(0, 1);
    fake_advance(2000);
    CHECK(rdcv_clock_stamp(&w.call_start) == RDCV_OK, "tight scan and callback: slice proved");
    exact_scan_elapsed = exact_pair_elapsed = 0;
    slice_active = 1;
    fake_exclusion_observe = fill_due_scan;
    defer_due();
    fake_tsc_read_us = 1;
    slice_active = 0;
    CHECK(running && !elapsed_span_overruns && exact_scan_elapsed == p.BoundaryUs &&
          exact_pair_elapsed - exact_scan_elapsed == p.Inventory[0].IfOffUs &&
          exact_pair_elapsed == p.SetIfOffUs,
          "tight scan and callback: both ceilings fit at joint admission equality");
}

/* IF-enabled control. The callback stamp alone crosses the scan maximum. */
static void test_due_scan_stamp_edge(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;

    start();
    service_profile(&p, 0x030A);
    FAKE_ROOMY_CLOCK(&p);
    service_tsc_select(&p);
    th.defer_run = sync_deadline_run;
    if (!service_admit(p) || rdcv_arm() != RDCV_OK) {
        CHECK(0, "scan stamp edge: fixture armed");
        return;
    }
    rdcv_defer_record(0, 1);
    fake_advance(2000);
    CHECK(rdcv_clock_stamp(&w.call_start) == RDCV_OK, "scan stamp edge: slice stamp proved");
    slice_active = 1;
    fake_exclusion_observe = delay_scan_stamp;
    defer_due();
    fake_tsc_read_us = 1;
    slice_active = 0;
    CHECK(service_limits(limits) && limits.SpanOverruns && !running &&
          slot[0].state == SLOT_PENDING && !sync_deadline_at,
          "scan stamp edge: callback stamp is charged before flags restore");
}

/* IF-enabled test control with no contract lock or interrupt depth. */
int main(void)
{
    test_due_restore_fault(0);
    test_due_restore_fault(1);
    test_due_scan_stamp_edge();
    test_due_scan_tight_inherited_span();
    test_due_scan_set(0);
    test_due_scan_set(1);
    test_due_scan_tight_pair();
    test_sync_gap_rate();
    test_sync_gap_moving_end();
    test_sync_gap_tight_tail();
    test_sync_gap_impossible();
    test_slice_admission_retry(0);
    test_slice_admission_retry(1);
    test_after_event_admission_retry();
    test_timeout_prefix(0);
    test_timeout_prefix(1);
    test_stop_scan_wall_budget(0);
    test_stop_scan_wall_budget(1);
    test_stop_scan_short_retry(1, 0);
    test_stop_scan_short_retry(0, 0);
    test_stop_scan_short_retry(1, 1);
    test_stop_scan_fallback_origin();
    test_stop_segment_short_retry(0);
    test_stop_segment_short_retry(1);
    test_stop_pump_retry_debit();
    test_live_due_exclusion();
    test_irq_work_context();
    test_xhci_normal_exit();
    test_xhci_stop_budget();
    test_merged_wall_age();
    test_sync_gap(0);
    test_sync_gap(1);
    test_sync_gap_refusal();
    test_sync_tail_refusal();
    test_sync_due_tail(0);
    test_sync_due_tail(1);
    test_sync_retry_pic_then_irq0();
    test_stop_entries();
    test_stop_new_worker();
    test_stop_segment(0);
    test_stop_segment(1);
    test_heartbeat_fault_drain();
    test_heartbeat_exclusion(0);
    test_heartbeat_exclusion(1);
    test_heartbeat_retry(0);
    test_heartbeat_retry(1);
    test_heartbeat_refused();
    test_tail_exclusion(0);
    test_tail_exclusion(1);
    test_stop_scan_maximum();
    test_stop_pump_partial();
    test_sync_tail();
    test_sync_end();
    test_sync_expire_refusal();
    test_service_kick_registration();
    test_service_pump(0);
    test_service_pump(1);
    test_service_drain(0);
    test_service_drain(1);
    test_service_heartbeat();
    test_service_after_event();
    test_service_late_timer();
    test_service_active_entry();
    test_service_event_overhead(0);
    test_service_event_overhead(1);
    test_service_tail_slice();
    test_scrub_tail_debit();
    test_service_heartbeat_registration(0);
    test_service_heartbeat_registration(1);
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
    test_ehci_stop_window();
    printf("test_vxd_pump: %d failures\n", fails);
    return fails ? 1 : 0;
}
