/* test_vxd_vmm.c - the VxD helpers' prepare and arm, the clock's dispatch by VMM
   version, the pool's ladder and the register windows (design record 0035,
   sections 3.3, 3.6, 3.10 and 5.4; its section 9, test_vxd_vmm.c).

   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

   Written new. rdcvvmm.c with the rest of hostlib/vxd on the fakes (vxdfake/all.h):
   Get_VMM_Version answering 0300h, 030Ah and 0400h and the forced choice; the
   ladder with each rung refused and with every rung refused; a window refused
   (0FFFFFFFFh and 0), the table full, a lookup outside it; rdcv_prepare arming
   nothing and rdcv_arm refused before it; the Windows 3.0 check made in
   rdcv_prepare where the count advances and in rdcv_arm where it does not; a
   failed check at rdcv_arm giving the pool back once, mapping no window and arming
   nothing, with no retry; a failed check at rdcv_prepare taking nothing; on
   Get_System_Time, a wait made with the lock held, one whose inline run turns
   interrupts back on, and waits whose lengths lie at the edges of the u32 range,
   each with interrupts on and with the lock held. Exit 0 when every check holds. */
#define VXD_FAKE_COUNT_TIMERS
#include "vxdfake/all.h"

static void body(void)
{
    for (;;) {
        rdcv_pass_begin();
        rdcv_pass_end();
        rdcv_yield();
    }
}

static void start(u32 clock, u32 ver)
{
    vxd_reset();
    t_host(body);
    th.clock = clock;
    fake_ver = ver;
    rdcv_init(&th);
}

static int logged(const char *s)
{
    return strstr(t_log, s) != NULL || strstr(fake_e9, s) != NULL;
}

static void test_dispatch(void)
{
    start(RDCV_CLOCK_AUTO, 0x0300);
    CHECK(rdcv_prepare() == RDCV_OK, "VMM 3.00: prepared");
    CHECK(rdcv_clock_kind() == RDCV_CLK_SYSTIME, "VMM 3.00: Get_System_Time");
    CHECK(rdcv_fine_per_ms() == 1, "VMM 3.00: one count a millisecond");
    CHECK(logged("VMM 3.00: Get_System_Time"), "VMM 3.00: the choice logged");
    CHECK(fake_version_calls == 1, "VMM 3.00: the version asked once");
    start(RDCV_CLOCK_AUTO, 0x030A);
    CHECK(rdcv_prepare() == RDCV_OK, "VMM 3.0Ah: prepared");
    CHECK(rdcv_clock_kind() == RDCV_CLK_VTD, "VMM 3.0Ah: VTD_Get_Real_Time");
    CHECK(rdcv_fine_per_ms() == 1193, "VMM 3.0Ah: 1,193 counts a millisecond");
    CHECK(logged("VMM 3.0a: VTD_Get_Real_Time"), "VMM 3.0Ah: the choice logged");
    CHECK(fake_sys_reads == 0, "VMM 3.0Ah: Get_System_Time never called");
    start(RDCV_CLOCK_AUTO, 0x0400);
    CHECK(rdcv_prepare() == RDCV_OK, "VMM 4.0: prepared");
    CHECK(rdcv_clock_kind() == RDCV_CLK_VTD, "VMM 4.0: VTD_Get_Real_Time");
    start(RDCV_CLOCK_VTD, 0x0300);
    fake_sys_reads = 0;
    CHECK(rdcv_prepare() == RDCV_OK, "forced: prepared");
    CHECK(rdcv_clock_kind() == RDCV_CLK_VTD, "forced: VTD whatever the version");
    CHECK(fake_version_calls == 0, "forced: the version not asked");
    CHECK(t_log_lines == 0 && !logged("clock"), "forced: nothing logged, as RDCUHCD.VXD logs nothing");
    CHECK(fake_sys_reads == 0, "forced: Get_System_Time never called");
}

static void test_ladder(void)
{
    u32 pages, phys, lin;
    start(RDCV_CLOCK_VTD, 0x0400);
    fake_refuse_rungs = 1;              /* the first rung refused */
    CHECK(rdcv_prepare() == RDCV_OK, "the second rung taken");
    rdcv_pool(&pages, &phys, &lin);
    CHECK(pages == 64 && fake_page_allocs == 2, "64 pages, two calls");
    CHECK(fake_page_flags == (0x02 | 0x04 | 0x08) && fake_page_maxphys == 0xFFFFF,
          "PageUseAlign, PageContig, PageFixed, below the host's highest page");
    CHECK(rdcv_stats.heap_size == 64UL * 1024 && rdcv_stats.dma_pages == 48, "the heap's part and the DMA pages");
    start(RDCV_CLOCK_VTD, 0x0400);
    fake_refuse_rungs = 3;
    CHECK(rdcv_prepare() == RDCV_OK, "the third rung taken");
    rdcv_pool(&pages, &phys, &lin);
    CHECK(pages == 32 && rdcv_stats.heap_size == 32UL * 1024, "32 pages, the heap a quarter of the pool");
    start(RDCV_CLOCK_VTD, 0x0400);
    fake_refuse_rungs = 7;
    CHECK(rdcv_prepare() == RDCV_ERR_NOPOOL, "every rung refused: no pool");
    CHECK(fake_page_allocs == 3, "each rung asked once");
    CHECK(rdcv_arm() == RDCV_ERR_STATE, "no arm without a pool");
    CHECK(fake_sets == 0 && fake_schedules == 0, "nothing armed");
    start(RDCV_CLOCK_VTD, 0x0400);
    fake_no_mech1 = 1;
    CHECK(rdcv_prepare() == RDCV_ERR_NOPCI, "no mechanism #1: refused");
    CHECK(fake_page_allocs == 0, "no pool taken without PCI");
}

static void test_windows(void)
{
    u32 i;
    /* on demand (VMM 4.0): each refusal logged, NULL */
    start(RDCV_CLOCK_VTD, 0x0400);
    CHECK(rdcv_prepare() == RDCV_OK, "prepared");
    fake_map_fixed = 1;
    fake_map_answer = 0xFFFFFFFFUL;
    CHECK(rdcv_map(0xFEB00000UL, 4096) == NULL, "0FFFFFFFFh refused");
    fake_map_answer = 0;
    CHECK(rdcv_map(0xFEB00000UL, 4096) == NULL, "0 refused");
    fake_map_fixed = 0;
    CHECK(rdcv_map(0xFEB00000UL, 4096) != NULL, "an address given");
    CHECK(logged("_MapPhysToLinear refused (ffffffff)"), "the refusal logged as OsMapMmio logged it");
    /* ahead (Windows 3.x): the table */
    start(RDCV_CLOCK_VTD, 0x030A);
    th.map_ahead = 1;
    for (i = 0; i < RDCV_WINDOWS_MAX; i++) CHECK(rdcv_map_ahead(0xFE000000UL + i * 0x10000UL, 0x1000), "a window asked");
    CHECK(!rdcv_map_ahead(0xFD000000UL, 0x1000), "the table full");
    CHECK(fake_maps == 0, "nothing mapped before rdcv_prepare");
    CHECK(rdcv_prepare() == RDCV_OK, "prepared");
    CHECK(fake_maps == RDCV_WINDOWS_MAX, "each window mapped at the prepare");
    CHECK(rdcv_map(0xFE010000UL, 0x1000) == (void *)(0xC0000000UL + 0x0E010000UL), "a window answered");
    CHECK(rdcv_map(0xFE010100UL, 0x100) == (void *)(0xC0000000UL + 0x0E010100UL), "a part of it answered");
    CHECK(rdcv_map(0xFE010800UL, 0x1000) == NULL, "past its end: refused");
    CHECK(rdcv_map(0xFD000000UL, 0x10) == NULL, "outside the table: refused");
    CHECK(fake_maps == RDCV_WINDOWS_MAX, "no mapping made at a lookup");
    CHECK(!rdcv_map_ahead(0xFC000000UL, 0x1000), "too late after the prepare");
    /* a window refused at the prepare: 0, then 0FFFFFFFFh */
    start(RDCV_CLOCK_VTD, 0x030A);
    th.map_ahead = 1;
    rdcv_map_ahead(0xFE000000UL, 0x1000);
    rdcv_map_ahead(0xFE100000UL, 0x1000);
    fake_map_fixed = 1;
    fake_map_answer = 0;
    CHECK(rdcv_prepare() == RDCV_OK, "prepared with the windows refused (0)");
    CHECK(rdcv_map(0xFE000000UL, 0x1000) == NULL && rdcv_map(0xFE100000UL, 0x1000) == NULL,
          "a refused window not answered");
    CHECK(logged("_MapPhysToLinear refused (00000000)"), "each refusal logged");
}

static void test_prepare_arm(void)
{
    start(RDCV_CLOCK_VTD, 0x0400);
    CHECK(rdcv_arm() == RDCV_ERR_STATE, "rdcv_arm refused before rdcv_prepare");
    CHECK(rdcv_prepare() == RDCV_OK, "prepared");
    CHECK(fake_sets == 0 && fake_schedules == 0, "rdcv_prepare arms nothing and schedules nothing");
    CHECK(rdcv_prepare() == RDCV_ERR_STATE, "a second prepare refused");
    CHECK(rdcv_arm() == RDCV_OK, "armed");
    CHECK(fake_timers_of((void *)thk_timer) == 1 && fake_set_defer == 0, "the periodic time-out armed, once");
    CHECK(rdcv_arm() == RDCV_ERR_STATE, "a second arm refused");
    fake_run_ms(35);
    CHECK(events >= 3 && fake_timers_of((void *)thk_timer) == 1, "the period runs the pump, one time-out at a time");
}

/* the 3.0 check where the count advances at the prepare, then at the arm */
static void test_check_places(void)
{
    start(RDCV_CLOCK_AUTO, 0x0300);
    th.map_ahead = 1;
    rdcv_map_ahead(0xFE000000UL, 0x1000);
    CHECK(rdcv_prepare() == RDCV_OK, "prepared, the count advancing");
    CHECK(check_left == 0 && logged("Get_System_Time checked") && logged("passed"), "checked at the prepare");
    CHECK(fake_maps == 1, "the window mapped at the prepare after the check");
    CHECK(rdcv_arm() == RDCV_OK, "armed");
    /* the count standing still at the prepare: the check left to the arm */
    start(RDCV_CLOCK_AUTO, 0x0300);
    th.map_ahead = 1;
    rdcv_map_ahead(0xFE000000UL, 0x1000);
    fake_sys_frozen = 1;
    fake_sys_hold = 500;
    CHECK(rdcv_prepare() == RDCV_OK, "prepared, the count standing still");
    CHECK(check_left == 1 && fake_page_allocs == 1, "the check left, the pool taken");
    CHECK(fake_maps == 0, "no window made before the check (question 79 (a))");
    CHECK(fake_sets == 0, "nothing armed");
    fake_sys_frozen = 0;
    CHECK(rdcv_arm() == RDCV_OK, "armed after the check");
    CHECK(logged("passed") && fake_maps == 1, "the check made by the arm, the window mapped after it");
    CHECK(fake_page_frees == 0, "the pool kept");
    /* interrupts off at the prepare, the count moving (question 1302): the check
       left to the arm, made there with them on */
    start(RDCV_CLOCK_AUTO, 0x0300);
    fake_sys_moves = 1;
    fake_eflags &= ~0x200UL;
    CHECK(rdcv_prepare() == RDCV_OK, "prepared with interrupts off");
    CHECK(check_left == 1 && !logged("Get_System_Time checked"), "the check left to the arm");
    CHECK(logged("interrupts off here: Get_System_Time's check left to the arm"), "logged");
    fake_eflags |= 0x200;
    fake_sys_moves = 0;
    CHECK(rdcv_arm() == RDCV_OK && logged("passed"), "armed with interrupts on after the check");
    /* the arm with interrupts off: the check refused, the pool given back */
    start(RDCV_CLOCK_AUTO, 0x0300);
    fake_sys_frozen = 1;
    fake_sys_hold = 500;
    CHECK(rdcv_prepare() == RDCV_OK && check_left == 1, "prepared, the check left");
    fake_sys_frozen = 0;
    fake_eflags &= ~0x200UL;
    CHECK(rdcv_arm() == RDCV_ERR_CLOCK && fake_page_frees == 1, "the arm with interrupts off: failed, the pool given back");
    fake_eflags |= 0x200;
}

static void test_check_fails(void)
{
    u32 pages, phys, lin;
    /* at the arm: the count still standing (the bound of reads), then in coarse steps */
    start(RDCV_CLOCK_AUTO, 0x0300);
    th.map_ahead = 1;
    rdcv_map_ahead(0xFE000000UL, 0x1000);
    fake_sys_frozen = 1;
    fake_sys_hold = 500;
    CHECK(rdcv_prepare() == RDCV_OK, "prepared, the check left");
    CHECK(rdcv_arm() == RDCV_ERR_CLOCK, "the check fails at the arm on its bound of reads");
    CHECK(fake_page_frees == 1 && fake_freed == fake_pool_handle, "the pool given back once, by its handle");
    CHECK(fake_maps == 0, "no window mapped");
    CHECK(fake_sets == 0 && fake_schedules == 0, "no time-out armed, no event");
    CHECK(rdcv_alloc(16) == NULL && rdcv_dma_alloc(4096, &phys) == NULL, "nothing handed out of a pool given back");
    rdcv_pool(&pages, &phys, &lin);
    CHECK(pages == 0 && lin == 0, "the pool forgotten");
    CHECK(rdcv_arm() == RDCV_ERR_STATE && rdcv_prepare() == RDCV_ERR_STATE, "no retry");
    CHECK(fake_page_frees == 1, "no second free");
    CHECK(rdcv_state() == RDCV_S_FAILED, "failed");
    start(RDCV_CLOCK_AUTO, 0x0300);
    fake_sys_frozen = 1;
    fake_sys_hold = 7;
    CHECK(rdcv_prepare() == RDCV_OK, "prepared, the check left");
    fake_sys_frozen = 0;
    fake_sys_gran = 3;          /* steps of 3: above 2 */
    CHECK(rdcv_arm() == RDCV_ERR_CLOCK, "the check fails on a step above 2");
    CHECK(fake_page_frees == 1, "the pool given back");
    /* at the prepare: nothing taken */
    start(RDCV_CLOCK_AUTO, 0x0300);
    fake_sys_gran = 3;
    CHECK(rdcv_prepare() == RDCV_ERR_CLOCK, "the check fails at the prepare");
    CHECK(fake_page_allocs == 0 && fake_maps == 0 && fake_sets == 0, "nothing taken, nothing armed");
    CHECK(rdcv_arm() == RDCV_ERR_STATE && rdcv_prepare() == RDCV_ERR_STATE, "no retry");
}

/* the 3.0 clock's own rules (question 1302): the check takes the stalls' rate; a
   stall is port 80h reads at it, interrupts on or off, never short and
   Get_System_Time not read; the step until the count changes with interrupts on;
   the budget two counts */
static void test_systime(void)
{
    u32 t0, f, s0, p0;
    start(RDCV_CLOCK_AUTO, 0x0300);
    CHECK(rdcv_prepare() == RDCV_OK, "prepared");
    CHECK(logged("port 80h reads a millisecond, twice taken for the stalls; no time-stamp counter"),
          "the rate taken at the check, logged");
    CHECK(!logged("vxd: clock: no time-stamp counter: the waits read the clock alone"),
          "nothing logged of the counter before the check");
    t0 = fake_us;
    s0 = fake_sys_reads;
    rdcv_udelay(50);
    CHECK(fake_us - t0 >= 50 && fake_us - t0 < 120 && fake_sys_reads == s0,
          "a stall of 50 us: at least 50 us, the clock not read");
    t0 = fake_us;
    rdcv_udelay(1500);
    CHECK(fake_us - t0 >= 1500 && fake_us - t0 < 3200, "1,500 us: at least 1,500 us");
    t0 = vmm_system_time();
    rdcv_step();
    CHECK(vmm_system_time() != t0, "a wait's step ends when the count changes");
    CHECK(rdcv_arm() == RDCV_OK, "armed");
    CHECK(budget_fine == 2, "the budget two counts");
    f = cpu_save_cli();
    t0 = fake_us;
    p0 = fake_port80;
    rdcv_udelay(200);
    CHECK(fake_us - t0 >= 200 && fake_port80 - p0 == (200 * port80_pm + 999) / 1000,
          "interrupts off: port 80h reads at the rate taken");
    rdcv_udelay(10);
    cpu_restore(f);
    CHECK(rdcv_stats.stall_80 == 4, "each stall counted");
    CHECK(logged("a stall made of port 80h reads"), "and logged");
    /* with a counter: its rate taken at the check, the stalls its ticks */
    start(RDCV_CLOCK_AUTO, 0x0300);
    fake_tsc_present = 1;
    fake_tsc_read_us = 1;
    CHECK(rdcv_prepare() == RDCV_OK && rdcv_tsc_per_ms() != 0, "with a counter: prepared, its rate taken");
    CHECK(logged("confirms the waits and makes the stalls"), "logged");
    p0 = fake_port80;
    f = cpu_save_cli();
    t0 = fake_us;
    rdcv_udelay(3000);
    cpu_restore(f);
    CHECK(fake_us - t0 >= 3000 && fake_us - t0 < 3200 && fake_port80 == p0, "a stall of 3 ms: its ticks, no port 80h read");
}

/* Windows 3.0's clock as read there (record 0035, section 13): with interrupts
   off it moves, but at the timer's wrap it goes back to where the period began
   (or, the second form, stands at the period's end) and the request stands from
   then on, so a hold past a period loses the time;
   served once interrupts are on, it is brought up a period at a time no more than
   the time. A sleep and a wait made with the lock held across such wraps end, and
   not before their length; with the counter, a sleep begun after a hold on a
   count that catches up a period at a later interrupt, no request standing, does
   not end early. */
#define LP_PERIOD_US    54925UL
static u32 lp_base_us, lp_base_ms, lp_lost, lp_mode;
static u32 lp_fn(void)
{
    u32 d;
    fake_sys_reads++;
    fake_us += 1;
    d = fake_us - lp_base_us;
    if (fake_eflags & 0x200) {
        /* served: brought up to the time but for what was lost */
        if (d >= LP_PERIOD_US) {
            lp_base_ms += (d - d % LP_PERIOD_US) / 1000;
            lp_base_us += d - d % LP_PERIOD_US;
            d %= LP_PERIOD_US;
        }
        fake_irq0_req = 0;
        return lp_base_ms - lp_lost + d / 1000;
    }
    if (d >= LP_PERIOD_US) fake_irq0_req = 1;
    if (lp_mode && d >= LP_PERIOD_US) return lp_base_ms - lp_lost + (LP_PERIOD_US - 1) / 1000;
    return lp_base_ms - lp_lost + d % LP_PERIOD_US / 1000;
}

static void test_loses_periods(void)
{
    static const u32 len[] = { 1, 5, 20, 130 };
    u32 f, t0, i, early = 0, ended = 0;
    RDCV_EVENT ev;
    start(RDCV_CLOCK_AUTO, 0x0300);
    CHECK(rdcv_prepare() == RDCV_OK, "prepared on Get_System_Time");
    rdcv_event_init(&ev);
    fake_port80_limit = fake_port80 + 5000000UL;
    for (i = 0; i < 8; i++) {
        lp_base_us = fake_us - (i * 7919) % LP_PERIOD_US;
        lp_base_ms = 5000;
        lp_lost = 0;
        lp_mode = i >= 4;
        fake_sys_fn = lp_fn;
        f = rdcv_lock();
        t0 = fake_us;
        if (i & 1) rdcv_sleep(len[i % 4]);
        else if (rdcv_wait(&ev, len[i % 4]) != 0) early++;
        if (fake_us - t0 < len[i % 4] * 1000) early++;
        else ended++;
        rdcv_unlock(f);
        fake_sys_fn = NULL;
        fake_irq0_req = 0;
    }
    fake_port80_limit = 0;
    CHECK(ended == 8 && early == 0, "the lock held across the timer's wraps: every wait ended, none before its length");
}

static u32 cu_at, cu_done;
static u32 cu_fn(void)
{
    fake_sys_reads++;
    fake_us += 1;
    /* a period behind until cu_at, then caught up with no request standing */
    if (!cu_done && (s32)(fake_us - cu_at) >= 0) cu_done = 1;
    return (fake_us - (cu_done ? 0 : LP_PERIOD_US)) / 1000;
}

static void test_caught_up_quietly(void)
{
    u32 t0;
    start(RDCV_CLOCK_AUTO, 0x0300);
    fake_tsc_present = 1;
    CHECK(rdcv_prepare() == RDCV_OK && rdcv_tsc_per_ms() != 0, "prepared, the counter's rate taken");
    fake_us += 100000;
    cu_at = fake_us + 2000;
    cu_done = 0;
    fake_sys_fn = cu_fn;
    t0 = fake_us;
    rdcv_sleep(20);
    fake_sys_fn = NULL;
    CHECK(fake_us - t0 >= 20000, "a period caught up 2 ms into a sleep of 20 ms: not early, the counter holding it");
    CHECK(rdcv_stats.tsc_held == 1, "held by the counter");
    /* without the counter the same sleep ends early: the limit stated */
    start(RDCV_CLOCK_AUTO, 0x0300);
    CHECK(rdcv_prepare() == RDCV_OK && rdcv_tsc_per_ms() == 0, "prepared, no counter");
    fake_us += 100000;
    cu_at = fake_us + 2000;
    cu_done = 0;
    fake_sys_fn = cu_fn;
    t0 = fake_us;
    rdcv_sleep(20);
    fake_sys_fn = NULL;
    CHECK(fake_us - t0 < 20000, "no counter: the sleep ends early by the period caught up (the limit stated)");
}

/* on Windows 3.0's clock, a wait made with the lock held (interrupts off, the
   count standing still) still ends, counting its steps, and never early */
static void test_wait_interrupts_off(void)
{
    u32 f, t0;
    RDCV_EVENT ev;
    start(RDCV_CLOCK_AUTO, 0x0300);
    CHECK(rdcv_prepare() == RDCV_OK, "prepared on Get_System_Time");
    rdcv_event_init(&ev);
    fake_port80_limit = fake_port80 + 2000000UL;
    f = rdcv_lock();
    t0 = fake_us;
    rdcv_sleep(5);
    CHECK(fake_us - t0 >= 5000, "a sleep of 5 ms with the lock held ends, not before 5 ms");
    t0 = fake_us;
    CHECK(rdcv_wait(&ev, 3) == 0, "an unsignalled wait of 3 ms with the lock held ends, unsignalled");
    CHECK(fake_us - t0 >= 3000, "and not before 3 ms");
    rdcv_event_set(&ev);
    CHECK(rdcv_wait(&ev, 1000) == 1, "a signalled wait ends at once");
    rdcv_unlock(f);
    fake_port80_limit = 0;
    t0 = fake_us;
    rdcv_sleep(4);
    CHECK(fake_us - t0 >= 4000, "with interrupts on, the count itself ends the sleep, not before 4 ms (task 8.5)");
}

/* Get_System_Time chosen on VMM 3.0Ah after rdcv_prepare chose VTD, as RDCVWS.386
   takes it on Windows 3.1, where it moves with interrupts off (questions 1258 and
   1259): with the lock held and the timer's request standing, a sleep ends by its
   steps on VTD's counts, with no port 80h loop; with the request not standing, by
   the clock; with the counter, a clock caught up with no request standing does not
   end a sleep early */
static void test_systime_on_31(void)
{
    u32 f, t0, p0;
    start(RDCV_CLOCK_AUTO, 0x030A);
    fake_tsc_present = 0;
    CHECK(rdcv_prepare() == RDCV_OK && rdcv_clock_kind() == RDCV_CLK_VTD, "VMM 3.0Ah: prepared on VTD");
    CHECK(logged("no time-stamp counter"), "no counter: logged");
    rdcv_clock_init(RDCV_CLK_SYSTIME);
    fake_sys_moves = 1;
    p0 = fake_port80;
    fake_irq0_req = 1;
    fake_rt_limit = fake_rt_reads + 2000000UL;
    f = rdcv_lock();
    t0 = fake_us;
    rdcv_sleep(3);
    CHECK(fake_us - t0 >= 3000 && fake_us - t0 < 4000, "the lock held, the request standing: ended by its steps, 3 to 4 ms");
    fake_irq0_req = 0;
    t0 = fake_us;
    rdcv_sleep(5);
    CHECK(fake_us - t0 >= 5000 && fake_us - t0 < 7200, "the request not standing: ended by the clock, 5 to 7.2 ms");
    t0 = fake_us;
    rdcv_udelay(500);
    rdcv_unlock(f);
    CHECK(fake_us - t0 >= 500 && fake_us - t0 < 600, "a stall of 500 us on VTD's counts");
    CHECK(fake_port80 == p0 && rdcv_stats.stall_80 == 0, "no port 80h loop");
    fake_rt_limit = 0;
    /* the counter there */
    start(RDCV_CLOCK_AUTO, 0x030A);
    fake_tsc_present = 1;
    CHECK(rdcv_prepare() == RDCV_OK && rdcv_tsc_per_ms() != 0, "with a counter: its rate taken");
    CHECK(logged("confirms the waits"), "logged");
    rdcv_clock_init(RDCV_CLK_SYSTIME);
    fake_sys_moves = 1;
    rdcv_ms();
    fake_us += 60000;
    fake_held_us = 54925;
    fake_held_quiet = 1;
    fake_serve_at = fake_us + 2000;
    t0 = fake_us;
    rdcv_sleep(5);
    CHECK(fake_us - t0 >= 5000 && fake_us - t0 < 7200, "caught up 2 ms in, no request standing: not early, under 7.2 ms");
    CHECK(rdcv_stats.tsc_held == 1, "held by the counter");
    fake_held_quiet = 0;
    fake_sys_moves = 0;
    /* a host that forces VTD: the counter taken, nothing logged */
    start(RDCV_CLOCK_VTD, 0x0400);
    fake_tsc_present = 1;
    CHECK(rdcv_prepare() == RDCV_OK && rdcv_tsc_per_ms() != 0 && t_log_lines == 0 && !logged("clock"),
          "forced VTD: the counter's rate taken, nothing logged");
}

/* on Windows 3.0's clock, waits begun at every phase of its count, in steps of 1
   and of the 2 its check allows, never end before their length in time, nor more
   than 4 ms after it (task 8.5, question 430) */
static void test_wait_phases(void)
{
    static const u32 len[] = { 1, 2, 3, 7, 20 };
    u32 gran, i, us, t0, early = 0, late = 0;
    SPAN s;
    RDCV_EVENT ev;
    for (gran = 1; gran <= 2; gran++) {
        start(RDCV_CLOCK_AUTO, 0x0300);
        CHECK(rdcv_prepare() == RDCV_OK, "prepared on Get_System_Time");
        rdcv_event_init(&ev);
        fake_sys_gran = gran;
        for (i = 0; i < sizeof(len) / sizeof(len[0]); i++) {
            for (us = 0; us < gran * 1000; us += 37) {
                fake_us = (fake_us / 2000 + 1) * 2000 + us;
                t0 = fake_us;
                if (us & 1) rdcv_sleep(len[i]);
                else if (rdcv_wait(&ev, len[i]) != 0) early++;
                if (fake_us - t0 < len[i] * 1000) early++;
                if (fake_us - t0 > (len[i] + 4) * 1000 + 100) late++;
            }
        }
    }
    span_start(&s);
    CHECK(span_park_end(&s, 20) - s.last == 22, "a park's end further by the two counts still to be taken off");
    CHECK(span_park_end(&s, 0xFFFFFFFFUL) - s.last == 0x7FFFFFFFUL, "the longest 7FFFFFFFh ahead with them");
    CHECK(early == 0, "no wait ended before its length in time, from any phase of the count");
    CHECK(late == 0, "nor more than 4 ms after it");
    fake_sys_gran = 1;
}

/* on Windows 3.0's clock, a count held back at a wait's start (task 8.5, question
   940): the clock left unread for 60 ms, then the timer's interrupt held, its
   request standing and the count behind the time by 3 or 10 ms, until it is
   served 1 us, 2 us (its second read), 100 us or 3 ms into the wait, when the
   count catches up; in steps of 1 and of 2. No wait ends before its length in
   time, nor more than the time to the serving, a step (until the count
   changes) and 4.1 ms after it. */
static void test_held_back(void)
{
    static const u32 len[] = { 1, 3, 20 };
    static const u32 lag[] = { 3000, 10000 };
    static const u32 serve[] = { 1, 2, 100, 3000 };
    u32 gran, i, j, k, t0, early = 0, late = 0, waits = 0;
    RDCV_EVENT ev;
    for (gran = 1; gran <= 2; gran++) {
        start(RDCV_CLOCK_AUTO, 0x0300);
        CHECK(rdcv_prepare() == RDCV_OK, "prepared on Get_System_Time");
        rdcv_event_init(&ev);
        fake_sys_gran = gran;
        for (i = 0; i < 3; i++)
            for (j = 0; j < 2; j++)
                for (k = 0; k < 4; k++) {
                    vmm_system_time();
                    fake_us += 60000;
                    fake_held_us = lag[j];
                    fake_serve_at = fake_us + serve[k];
                    t0 = fake_us;
                    if ((i + j + k) & 1) rdcv_sleep(len[i]);
                    else if (rdcv_wait(&ev, len[i]) != 0) early++;
                    if (fake_us - t0 < len[i] * 1000) early++;
                    if (fake_us - t0 > len[i] * 1000 + serve[k] + gran * 1000 + 4100) late++;
                    waits++;
                }
    }
    CHECK(waits == 48 && early == 0, "a count held back at the start: no wait ended before its length in time");
    CHECK(late == 0, "nor more than the time to the serving, a step and 4.1 ms after it");
    fake_sys_gran = 1;
}

/* an inline run that turns interrupts back on inside a wait made with the lock
   held, on Windows 3.0's clock: the steps made while the count stood still are
   counted, those made after are not, and the wait then ends on the clock, not
   before its length. In the second case the count is held still after interrupts
   come back on (fake_sys_frozen), for 1,000 steps, each lasting until the
   bound of its reads: a wait that went on counting its steps at 50 us each would
   end inside them. */
static u32 ion_after, ion_calls, ion_freeze, ion_frozen_calls;
static void ion_poll(void)
{
    ion_calls++;
    if (ion_calls == ion_after) {
        fake_eflags |= 0x200;
        if (ion_freeze) {
            fake_sys_hold = vmm_system_time();
            fake_sys_frozen = 1;
        }
    } else if (fake_sys_frozen && ++ion_frozen_calls == 1000) {
        fake_sys_frozen = 0;
    }
}

static void test_wait_interrupts_back_on(void)
{
    u32 f, s0, t0, nat;
    start(RDCV_CLOCK_AUTO, 0x0300);
    th.inline_poll = ion_poll;
    CHECK(rdcv_prepare() == RDCV_OK, "prepared on Get_System_Time");
    fake_port80_limit = fake_port80 + 2000000UL;
    ion_after = 100;
    ion_calls = ion_freeze = ion_frozen_calls = 0;
    s0 = vmm_system_time();
    t0 = fake_us;
    f = rdcv_lock();
    rdcv_sleep(20);
    nat = vmm_system_time() - s0;
    CHECK((fake_eflags & 0x200) != 0, "interrupts left on by the inline run");
    rdcv_unlock(f);
    CHECK(ion_calls > ion_after, "the wait went on after interrupts came back on, 5 ms of steps counted of its 20");
    CHECK(nat >= 20 && fake_us - t0 >= 20000, "it ended on the clock, not before 20 ms");
    CHECK(nat <= 22, "and once the clock had passed its length");
    /* the count held still after interrupts come back on */
    start(RDCV_CLOCK_AUTO, 0x0300);
    th.inline_poll = ion_poll;
    CHECK(rdcv_prepare() == RDCV_OK, "prepared on Get_System_Time");
    fake_port80_limit = fake_port80 + 5000000UL;
    ion_after = 100;
    ion_calls = ion_frozen_calls = 0;
    ion_freeze = 1;
    t0 = fake_us;
    f = rdcv_lock();
    rdcv_sleep(20);
    rdcv_unlock(f);
    fake_port80_limit = 0;
    CHECK(ion_frozen_calls >= 1000, "steps made with interrupts on are not counted: no end while the count is held");
    CHECK(fake_us - t0 >= 20000, "and not before 20 ms");
}

/* the waits' lengths at the edges of the u32 range (record 0035, section 3.4), on
   Get_System_Time: 4294967 ms, whose length in microseconds still fits 32 bits;
   4294968 ms, whose does not; 7FFFFFFFh and 80000000h; and 0FFFFFFFFh, which a
   signed deadline reads as passed. The inline run (called before each step)
   jumps the clock forward (fake_sys_add) by at most EDGE_JUMP at a time, up to 10
   ms short of the length, the last 10 ms passing at the clock's own pace; before
   each jump it reads that the wait has not outlived its length. With the lock
   held (interrupts off, the count standing still), the run first lets EDGE_OFF
   steps pass, far more than the 15 a length taken in microseconds leaves of
   4294968 ms, and then turns interrupts back on, as an inline run may: the wait
   must not have ended on its count of steps, and then ends on the clock. Each
   length from the count 0 and from 0FFFFFF00h, so that its end lies past the
   count's wrap. */
#define EDGE_JUMP       0x01000000UL
#define EDGE_OFF        200000UL
static u32 edge_ms, edge_s0, edge_jumped, edge_off_left, edge_late, edge_calls, edge_late_at;

static void edge_poll(void)
{
    u32 nat, left, j;
    edge_calls++;
    if (edge_off_left) {
        if (--edge_off_left == 0) fake_eflags |= 0x200;
        return;
    }
    nat = vmm_system_time() - edge_s0 - edge_jumped;
    left = edge_ms - edge_jumped;
    if (nat > left && nat - left > 2) {
        edge_late++;
        edge_late_at = edge_calls;
    }
    if (edge_jumped < edge_ms - 10) {
        j = edge_ms - 10 - edge_jumped;
        if (j > EDGE_JUMP) j = EDGE_JUMP;
        edge_jumped += j;
        fake_sys_add += j;
    }
}

static void edge_case(u32 ms, u32 base, int lock, int ev_wait)
{
    u32 f = 0, nat;
    int r = 0;
    RDCV_EVENT ev;
    char what[96], msg[192];
    sprintf(what, "%s of %lu ms from %08lx%s", ev_wait ? "an unsignalled wait" : "a sleep", (unsigned long)ms,
            (unsigned long)base, lock ? " with the lock held" : "");
    start(RDCV_CLOCK_AUTO, 0x0300);
    th.inline_poll = edge_poll;
    CHECK(rdcv_prepare() == RDCV_OK, "prepared on Get_System_Time");
    rdcv_event_init(&ev);
    fake_sys_add = base;
    edge_ms = ms;
    edge_jumped = edge_late = edge_calls = edge_late_at = 0;
    edge_off_left = lock ? EDGE_OFF : 0;
    fake_port80_limit = fake_port80 + 45000000UL;   /* EDGE_OFF steps of 50 us at twice the reads taken */
    edge_s0 = vmm_system_time();
    if (lock) f = rdcv_lock();
    if (ev_wait) r = rdcv_wait(&ev, ms);
    else rdcv_sleep(ms);
    nat = vmm_system_time() - edge_s0 - edge_jumped;
    if (lock) rdcv_unlock(f);
    fake_port80_limit = 0;
    if (lock) {
        sprintf(msg, "%s: not ended on its count of steps while the count stood still", what);
        CHECK(edge_off_left == 0, msg);
    }
    sprintf(msg, "%s: not ended before its length", what);
    CHECK(edge_jumped <= ms && nat >= ms - edge_jumped, msg);
    /* an event wait's inline run is called once more after its length has passed,
       its last look; no other call comes late */
    sprintf(msg, "%s: ended once its length had passed", what);
    CHECK(edge_late == 0 || (ev_wait && edge_late == 1 && edge_late_at == edge_calls), msg);
    if (ev_wait) {
        sprintf(msg, "%s: answers unsignalled", what);
        CHECK(r == 0, msg);
    }
}

static void test_wait_edges(void)
{
    static const u32 len[] = { 4294967UL, 4294968UL, 0x7FFFFFFFUL, 0x80000000UL, 0xFFFFFFFFUL };
    u32 i;
    for (i = 0; i < sizeof(len) / sizeof(len[0]); i++) {
        edge_case(len[i], 0, 0, 0);
        edge_case(len[i], 0xFFFFFF00UL, 0, 1);
        edge_case(len[i], 0, 1, 1);
        edge_case(len[i], 0xFFFFFF00UL, 1, 0);
    }
}

int main(void)
{
    test_dispatch();
    test_ladder();
    test_windows();
    test_prepare_arm();
    test_check_places();
    test_systime_on_31();
    test_check_fails();
    test_systime();
    test_loses_periods();
    test_caught_up_quietly();
    test_wait_interrupts_off();
    test_wait_interrupts_back_on();
    test_wait_edges();
    test_wait_phases();
    test_held_back();
    printf("test_vxd_vmm: %d failures\n", fails);
    return fails ? 1 : 0;
}
