/* vxdfake/all.h - the host tests: the VxD helpers' sources in the test's own
   translation unit, on the fakes (design record 0035, section 9).

   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

   Written new. RDCV_WIN3 on, so that the Windows 3.x paths are built and tested;
   the compile check (scripts/build-vxdh.ps1) builds every file with and without
   it. The fake processor header comes before the sources, whose own include of
   rdcvcpu.h it then stands in for by its guard; the helpers' statics are visible to
   the test, which reads them. The switch is the real one, rdcvswt.asm assembled
   for the build host and linked with the test. */
#ifndef VXDFAKE_ALL_H
#define VXDFAKE_ALL_H

#define RDCV_WIN3

#include "../../../hostlib/vxd/rdcvlib.h"
#include "rdcvcpu.h"
#include "fakevmm.c"
#ifdef VXD_FAKE_EXCLUSION_END
#include "../../../hostlib/vxd/rdcvtime.h"
/* IF clear, at the executor's last clock sample before flag restore. */
static int fake_exclusion_end(void);
#define rdcv_clock_exclusion_end fake_exclusion_end
/* IF clear after scan admission and before the dispatch decision. */
static int fake_scan_begin_from(u32 *flags, u32 kind, u32 maximum,
                                RDCV_RESERVATION *r, const u32 origin[2]);
#define rdcv_clock_scan_begin_from fake_scan_begin_from
/* IF clear after the joint stop scan admission. */
static int fake_stop_scan_begin_from(u32 *flags, u32 maximum, const u32 origin[2],
                                     u32 retry_budget, int *fallback);
#define rdcv_clock_stop_scan_begin_from fake_stop_scan_begin_from
/* IF clear after admission of a stop bookkeeping scan. */
static int fake_stop_exclusion_admit_from(u32 *flags, u32 maximum, const u32 origin[2],
                                          u32 retry_budget);
#define rdcv_clock_stop_exclusion_admit_from fake_stop_exclusion_admit_from
/* Any context. Model counted-entry bookkeeping before clock admission. */
static void fake_clock_entry_begin(void);
#define rdcv_clock_entry_begin fake_clock_entry_begin
/* IF enabled, on the synchronous caller's stack after the tail. */
static int fake_clock_gap(void);
#define rdcv_clock_gap fake_clock_gap
#endif
#include "../../../hostlib/vxd/rdcvexec.c"
#ifdef VXD_FAKE_EXCLUSION_END
#undef rdcv_clock_exclusion_end
#undef rdcv_clock_scan_begin_from
#undef rdcv_clock_stop_scan_begin_from
#undef rdcv_clock_stop_exclusion_admit_from
/* IF clear after admission of a stop bookkeeping scan. */
static int fake_stop_exclusion_admit_from(u32 *flags, u32 maximum, const u32 origin[2],
                                          u32 retry_budget)
{
    int result = rdcv_clock_stop_exclusion_admit_from(flags, maximum, origin, retry_budget);
    if (result == RDCV_OK && fake_scan_admitted) fake_scan_admitted();
    return result;
}
/* IF clear after the joint stop scan admission. */
static int fake_stop_scan_begin_from(u32 *flags, u32 maximum, const u32 origin[2],
                                     u32 retry_budget, int *fallback)
{
    int result = rdcv_clock_stop_scan_begin_from(flags, maximum, origin, retry_budget, fallback);
    if (result == RDCV_OK && fake_scan_admitted) fake_scan_admitted();
    if (result != RDCV_OK && fake_stop_scan_refused) fake_stop_scan_refused(origin);
    return result;
}
/* IF clear after saved flags. Trigger a fault before the ownership point. */
static int fake_scan_begin_from(u32 *flags, u32 kind, u32 maximum,
                                RDCV_RESERVATION *r, const u32 origin[2])
{
    int result = rdcv_clock_scan_begin_from(flags, kind, maximum, r, origin);
    if (result == RDCV_OK && fake_scan_admitted) fake_scan_admitted();
    return result;
}
#undef rdcv_clock_entry_begin
#undef rdcv_clock_gap
static u32 fake_sync_gap_us;

/* IF enabled at the first poll, where an interrupt can change the retained end. */
static void fake_poll_interrupt(void)
{
    void (*hook)(void) = fake_gap_interrupt;
    fake_if_tsc_hook = NULL;
    fake_gap_interrupt = NULL;
    hook();
}

/* IF enabled with the synchronous guard. Time the gap on the fake clock. */
static int fake_clock_gap(void)
{
    u32 begin = fake_us;
    int result;
    if (fake_gap_interrupt) fake_if_tsc_hook = fake_poll_interrupt;
    result = rdcv_clock_gap();
    if (fake_if_tsc_hook == fake_poll_interrupt) fake_if_tsc_hook = NULL;
    fake_sync_gap_us = fake_us - begin;
    return result;
}
/* Any context. Advance time only when the fixture selects a prefix cost. */
static void fake_clock_entry_begin(void)
{
    fake_advance(fake_callout_prefix_us);
    rdcv_clock_entry_begin();
}
/* IF clear, image state before the real exclusion end. */
static int fake_exclusion_end(void)
{
    if (fake_exclusion_observe) fake_exclusion_observe(busy, owed);
    return rdcv_clock_exclusion_end();
}
#endif
#include "../../../hostlib/vxd/rdcvclk.c"
#include "../../../hostlib/vxd/rdcvheap.c"
#include "../../../hostlib/vxd/rdcvpci.c"
#include "../../../hostlib/vxd/rdcvlog.c"
#include "../../../hostlib/vxd/rdcvcom.c"
#include "../../../hostlib/vxd/rdcvvmm.c"
#include "reset.h"

#endif
