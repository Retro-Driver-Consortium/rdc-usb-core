/* vxdfake/reset.h - the host tests: the VxD helpers' state back to a VxD's start
   (design record 0035, section 9).

   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

   Written new. A test includes the helpers' sources in its own translation unit,
   after vxdfake/rdcvcpu.h and vxdfake/fakevmm.c, and this file after them: every
   static of the helpers zeroed, as a host's Sys_Critical_Init zeroes its BSS, and
   the fake's state reset, so that each case of a test starts as a VxD does. */
/* IF-enabled test control with zero interrupt and lock depth. */
static void vxd_reset(void)
{
    /* rdcvexec.c */
    lock_depth = breach_logged = 0;
    service_started = heartbeat_seen = slice_active = lock_measured = 0;
    defer_slot_us = pump_tail_us = 0;
    startup_registering = startup_consumed = 0;
    memset(&w, 0, sizeof(w));
    rdcv_work_wake = 0;
    ready = in_poll = polls = poll_max = last_poll_ms = 0;
    timer_handle = event_handle = running = events = ev_gap_max = ev_last = if_seen = if_off = 0;
    budget_fine = 0;
    busy = owed = sync_held = active = 0;
    memset(slot, 0, sizeof(slot));
    defer_handle = defer_for = defer_dropped = 0;
    defer_owed = 0;
    memset(&rdcv_stats, 0, sizeof(rdcv_stats));
    rdcv_host = NULL;
    /* rdcvclk.c */
    kind = 0;
    vtd_kept = 0;
    tsc_pm = 0;
    rt_last = rt_frac = ms_now = 0;
    port80_logged = 0;
    port80_pm = 1000;
    /* rdcvvmm.c */
    state = 0;
    pool_phys = pool_lin = pool_pages = pool_handle = 0;
    check_left = 0;
    qualification_required = stop_pending = 0;
    memset(win, 0, sizeof(win));
    nwin = 0;
    /* rdcvpci.c, rdcvcom.c */
    probed = 0;
    rdcv_com_port = 0;
    fake_clock_hypervisor = 1;
    fake_clock_hyper_max = 0x40000000UL;
    fake_clock_hyper_reads = 0;
    fake_clock_overlap = 0;
    fake_reset();
}
