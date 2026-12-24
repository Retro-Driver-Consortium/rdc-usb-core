/* test_vxd_clock.c - the VxD helpers' clock: VTD's real time and Get_System_Time
   for Windows 3.0, their stalls and steps, and the Windows 3.0 check (design
   record 0035, section 3.3; its section 9, test_vxd_clock.c).

   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

   Written new. rdcvclk.c with the rest of hostlib/vxd on the fakes (vxdfake/all.h),
   RDCV_WIN3 on. VTD_Get_Real_Time answered by the test count for count
   (fake_rt_manual): its arithmetic, the fraction of a millisecond carried, a count
   that goes back taken as no time and not counted again, the low dword's wrap; the
   stall never shorter than its length in the counts it read less the one in
   progress at its first read, its pieces of 61 counts for 50 us and the last
   rounded up and one, up to and past the old product's wrap and across the
   count's; the steps 61 counts. In virtual time: a stall begun on a count held
   back, and one with interrupts off on a count going back (question 1209).
   Get_System_Time in virtual time and, for the check, answered value by value
   (fake_sys_fn): below VMM 3.0Ah (question 1302) a stall n port 80h reads at
   1,000 a millisecond before the rate is taken, the clock not read; the rates
   taken after the check, the reads doubled, a stall at them never short with
   interrupts on or off, nor when interrupts took half of each round of the rate;
   with a counter, its rate no less than its ticks a millisecond and every stall
   its ticks; the counter dropped; the rate's bound; a try failed when the clock
   stands still while the rate is taken, or steps other than by 1 or 2 in every
   window; a window dropped when the clock goes back or steps by 3 in it, the try
   still passing; the larger of the two windows' rates kept when the clock runs
   fast over one, with and without the counter; the counter read before the read
   of the clock that opens a window; the check
   refused with interrupts off; the step until the count changes, bounded, and a
   stall of 50 us with interrupts off; whether the clock stands; the budget two counts against 2,386 on VTD; whether the count
   advances, on its bound of reads; the 3.0 check passing at 95 values of 100
   counts with no step above 2 whatever a read of port 80h takes, failing at 94,
   on a step of 3 and on its bound of reads with the count unchanged, logged
   each way. Exit 0 when every check holds. */
#include "vxdfake/all.h"
#include "vxdfake/service.h"
#undef service_admit
#define service_admit(p) (el_qualify(&(p), (p).RecoveryProof != NULL) == RDCV_OK)
#include <math.h>

static u32 c_level, c_chk_level, c_calls;
static char c_line[512], c_chk[512], c_all[8192];
static u32 sc_every, sc_after;

/* the last line, the last line of the check's tries, and every line; once a try
   of the check has passed, Get_System_Time (sc_fn) steps each sc_after reads, if
   set, for the stalls' rate taken after it */
static void c_logf(u32 level, const char *fmt, ...)
{
    va_list ap;
    c_calls++;
    c_level = level;
    va_start(ap, fmt);
    vsprintf(c_line, fmt, ap);
    va_end(ap);
    if (strlen(c_all) + strlen(c_line) < sizeof(c_all)) strcat(c_all, c_line);
    if (strstr(c_line, "Get_System_Time checked") != NULL) {
        strcpy(c_chk, c_line);
        c_chk_level = level;
        if (sc_after != 0 && strstr(c_line, ": passed\n") != NULL) sc_every = sc_after;
    }
}

static void body(void)
{
    for (;;) rdcv_yield();
}

static void start(u32 kind)
{
    vxd_reset();
    t_host(body);
    th.logf = c_logf;
    rdcv_init(&th);
    c_level = c_chk_level = 0;
    c_line[0] = c_chk[0] = c_all[0] = 0;
    rdcv_clock_init(kind);
}

/* VTD answered by the test: the count v, each read adding step */
static void vtd_at(u32 v, u32 step)
{
    fake_rt_manual = 1;
    fake_rt_val = v;
    fake_rt_step = step;
}

/* the clock's state as at a read of the count v with no fraction over */
static void vtd_from(u32 v)
{
    vtd_at(v, 0);
    rt_last = v;
    rt_frac = 0;
    ms_now = 100;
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

static void test_vtd_arith(void)
{
    u32 m0, i;
    start(RDCV_CLK_VTD);
    vtd_from(1000);
    m0 = rdcv_ms();
    CHECK(m0 == 100, "no count passed: no time");
    fake_rt_val += 1192;
    CHECK(rdcv_ms() == m0, "1,192 counts: no millisecond yet");
    fake_rt_val += 1;
    CHECK(rdcv_ms() == m0 + 1, "the 1,193rd count: one millisecond");
    fake_rt_val += 600;
    CHECK(rdcv_ms() == m0 + 1, "600 counts: none");
    fake_rt_val += 600;
    CHECK(rdcv_ms() == m0 + 2, "600 more: the fraction carried makes one");
    fake_rt_val += 1185;
    CHECK(rdcv_ms() == m0 + 2, "the 7 counts left over carried: 1,185 more is still short");
    fake_rt_val += 1;
    CHECK(rdcv_ms() == m0 + 3, "and 1,186 makes the next");
    /* a count at a time: 1,193 reads, one millisecond exactly */
    for (i = 0; i < 1193; i++) {
        fake_rt_val++;
        rdcv_ms();
    }
    CHECK(rdcv_ms() == m0 + 4, "1,193 single counts: one millisecond");
    fake_rt_val += 1193UL * 1000;
    CHECK(rdcv_ms() == m0 + 1004, "a second's counts at once: 1,000 milliseconds");
    CHECK(rdcv_fine() == fake_rt_val && rdcv_fine_per_ms() == 1193, "rdcv_fine the count itself, 1,193 a millisecond");
    CHECK(rdcv_clock_kind() == RDCV_CLK_VTD, "the clock VTD");
}

static void test_vtd_back(void)
{
    u32 m0;
    start(RDCV_CLK_VTD);
    vtd_from(50000);
    m0 = rdcv_ms();
    fake_rt_val -= 3000;
    CHECK(rdcv_ms() == m0, "a count that goes back: no time passed");
    fake_rt_val = 50000 + 1193;
    CHECK(rdcv_ms() == m0 + 1, "the dip not counted again on the way forward");
    fake_rt_val = 50000 + 1193;
    CHECK(rdcv_ms() == m0 + 1, "the same count again: no time");
    /* the low dword's wrap: from 0FFFFFF00h to 400h is 500h counts */
    start(RDCV_CLK_VTD);
    vtd_from(0xFFFFFF00UL);
    m0 = rdcv_ms();
    fake_rt_val = 0x00000400UL;
    CHECK(rdcv_ms() == m0 + 1, "across the wrap: 1,280 counts, one millisecond");
    fake_rt_val += 1106;
    CHECK(rdcv_ms() == m0 + 2, "the 87 counts over carried across the wrap");
}

/* the time n counts of VTD's prove, in microseconds: n - 1 whole counts, the one in
   progress at the first read not being whole, at the true rate, 1,193,181.67 a
   second (question 1209) */
static double vtd_proved_us(u32 n)
{
    return n == 0 ? 0.0 : (double)(n - 1) * 1000000.0 / 1193181.67;
}

/* a stall's counts read one a read: the first read to the last; its pieces of 50 us
   at 61 counts each and the last of r us at r x 1,193,182 / 1,000,000 rounded up
   and one, each piece's first read one count after the last piece's last */
static u32 vtd_stall_counts(u32 us)
{
    u32 n = 0, pieces = 0;
    for (; us > 50; us -= 50) {
        n += 61;
        pieces++;
    }
    if (us != 0) {
        n += (u32)((us * 1193182.0 + 999999.0) / 1000000.0) + 1;
        pieces++;
    }
    return pieces == 0 ? 0 : n + pieces - 1;
}

static void test_vtd_stall(void)
{
    static const u32 us[] = { 1, 2, 3, 49, 50, 51, 99, 100, 101, 999, 1000, 1001, 25000, 3600140, 3600141, 3600200 };
    u32 i, v0, d, ok_len = 1, ok_count = 1, f, t0;
    start(RDCV_CLK_VTD);
    for (i = 0; i < sizeof(us) / sizeof(us[0]); i++) {
        vtd_at(0x10000000UL, 1);
        v0 = fake_rt_val;
        rdcv_udelay(us[i]);
        /* the count of the last read less that of the first */
        d = fake_rt_val - 1 - v0;
        if (vtd_proved_us(d) < (double)us[i]) ok_len = 0;
        if (d != vtd_stall_counts(us[i])) ok_count = 0;
    }
    CHECK(ok_len, "a stall: never shorter than asked from any phase of the count, up to and past the product's old wrap");
    CHECK(ok_count, "a stall: pieces of 61 counts for 50 us and the rest rounded up, and one, no more");
    vtd_at(0x40000000UL, 61);
    v0 = fake_rt_val;
    rdcv_udelay(100000000UL);
    d = fake_rt_val - 61 - v0;
    CHECK(vtd_proved_us(d) >= 100000000.0, "a stall of 100 s: never shorter, no product overflowing");
    vtd_at(0x40000000UL, 1);
    v0 = fake_rt_val;
    rdcv_udelay(0);
    CHECK(fake_rt_val == v0, "a stall of 0 us: no read");
    vtd_at(0xFFFFFFC0UL, 1);
    v0 = fake_rt_val;
    rdcv_udelay(50);
    CHECK(fake_rt_val - 1 - v0 == 61 && vtd_proved_us(61) >= 50.0, "a stall across the count's wrap: 61 counts, 50 us proved");
    vtd_at(0x20000000UL, 7);
    v0 = fake_rt_val;
    rdcv_udelay(10);
    CHECK(fake_rt_val - 7 - v0 >= 13 && fake_rt_val - 7 - v0 <= 13 + 6, "counts in steps of 7: ended at the first read past 13");
    vtd_at(0x30000000UL, 1);
    v0 = fake_rt_val;
    rdcv_step();
    CHECK(fake_rt_val - 1 - v0 == 61 && vtd_proved_us(61) >= 50.0 && vtd_proved_us(60) < 50.0,
          "a wait's step on VTD: 61 counts, the fewest that prove 50 us");
    vtd_at(0x30000000UL, 1);
    f = cpu_save_cli();
    v0 = fake_rt_val;
    span_held_step();
    cpu_restore(f);
    CHECK(fake_rt_val - 1 - v0 == 61, "a wait's step counted while the timer's request stands: 61 counts, 50 us proved");
    fake_rt_manual = 0;
    /* a count held back 10 ms, its catching up served 30 us into a stall of 200 us
       (question 940): not counted */
    fake_us += 60000;
    fake_held_us = 10000;
    fake_serve_at = fake_us + 30;
    t0 = fake_us;
    rdcv_udelay(200);
    CHECK(fake_held_us == 0, "the held-back count served inside the stall");
    CHECK(fake_us - t0 >= 200 && fake_us - t0 < 260, "a stall begun on a held-back count: at least 200 us, the catching up not counted");
    /* with interrupts off, the count going back every 1 ms (the timer wrapping while
       its interrupt waits): the stall ends, and not early */
    for (i = 0; i < 2; i++) {
        f = cpu_save_cli();
        fake_held_us = 1;
        fake_wrap_us = i == 0 ? 1000 : 100;
        fake_wrap_t0 = fake_us - 1 - (fake_wrap_us - 10);
        fake_serve_at = fake_us + 1000000;
        fake_rt_limit = fake_rt_reads + 100000UL;
        t0 = fake_us;
        rdcv_udelay(3000);
        CHECK(fake_us - t0 >= 3000 && fake_us - t0 < 3300,
              i == 0 ? "a stall of 3 ms with interrupts off on a count going back each 1 ms: ended, at least 3 ms"
                     : "a stall of 3 ms with interrupts off on a count going back each 100 us: ended, at least 3 ms");
        cpu_restore(f);
    }
    fake_wrap_us = 0;
    fake_held_us = 0;
    fake_rt_limit = 0;
    f = cpu_save_cli();
    vtd_at(0x30000000UL, 1);
    v0 = fake_port80;
    rdcv_udelay(50);
    CHECK(fake_port80 == v0 && rdcv_stats.stall_80 == 0, "VTD with interrupts off: no port 80h loop");
    CHECK(!rdcv_clock_stands(), "VTD never stands");
    cpu_restore(f);
}

/* ---- Get_System_Time ---- */

static void test_sys_basics(void)
{
    u32 t;
    start(RDCV_CLK_SYSTIME);
    t = vmm_system_time();
    CHECK(rdcv_ms() - t <= 1, "rdcv_ms the count");
    CHECK(rdcv_fine() - t <= 1 && rdcv_fine_per_ms() == 1, "rdcv_fine the same count, 1 a millisecond");
    CHECK(rdcv_clock_kind() == RDCV_CLK_SYSTIME, "the clock Get_System_Time");
    CHECK(!rdcv_clock_stands(), "with interrupts on it does not stand");
    fake_eflags &= ~0x200UL;
    CHECK(rdcv_clock_stands(), "with interrupts off it stands");
    fake_eflags |= 0x200;
}

/* below VMM 3.0Ah (question 1302): before the rate is taken, a stall is port 80h
   reads at 1,000 a millisecond, with interrupts on or off, and Get_System_Time is
   not read; from any phase of its count; not counted as the clock standing */
static void test_sys_stall(void)
{
    static const u32 us[] = { 1, 50, 999, 1000, 1001, 2500 };
    u32 i, f, t0, p0, s0, ok = 1;
    start(RDCV_CLK_SYSTIME);
    for (i = 0; i < sizeof(us) / sizeof(us[0]); i++) {
        fake_us += 333;
        t0 = fake_us;
        p0 = fake_port80;
        s0 = fake_sys_reads;
        rdcv_udelay(us[i]);
        if (fake_port80 - p0 != us[i] || fake_us - t0 != us[i] || fake_sys_reads != s0) ok = 0;
    }
    CHECK(ok, "before the rate: a stall of n us is n port 80h reads, Get_System_Time not read");
    /* a count held back, or the request standing at every read: nothing read */
    fake_held_us = 10000;
    fake_serve_at = fake_us + 100;
    fake_irq0_req = 1;
    t0 = fake_us;
    p0 = fake_vpicd_calls;
    rdcv_udelay(3000);
    CHECK(fake_us - t0 == 3000 && fake_vpicd_calls == p0, "a count held back and the request standing: no matter");
    fake_held_us = 0;
    fake_irq0_req = 0;
    f = cpu_save_cli();
    t0 = fake_us;
    rdcv_udelay(200);
    CHECK(fake_us - t0 == 200 && !(fake_eflags & 0x200), "interrupts off: the same, and left off");
    cpu_restore(f);
    CHECK(rdcv_stats.stall_80 == 8, "each counted as a stall of port 80h reads");
    CHECK(count(fake_e9, "vxd: clock: a stall made of port 80h reads, 1000 a millisecond\n") == 1 ||
              count(c_all, "vxd: clock: a stall made of port 80h reads, 1000 a millisecond\n") == 1,
          "logged once, with its rate");
    CHECK(strstr(c_all, "stands still") == NULL, "Get_System_Time not called standing still");
}

/* the rate taken after the check, in virtual time where each read of port 80h
   lets a microsecond pass: the reads counted over 100 counts less three, doubled;
   a stall at it never short, and no more than about twice its length */
static void test_sys_ints_off(void)
{
    static const u32 us[] = { 1, 50, 999, 1000, 1001, 2500, 20000 };
    u32 f, t0, i, ok = 1, late = 0;
    start(RDCV_CLK_SYSTIME);
    CHECK(rdcv_clock_check() == 1, "the check passed");
    CHECK(rdcv_tsc_per_ms() == 0 && fake_cpuid_bad == 0, "no counter, and no CPUID asked on a 386");
    CHECK(port80_pm >= 2 * 1000 && port80_pm <= 2 * 1000 * 1000 / 950,
          "the rate: twice the reads of a millisecond, the counts less three");
    CHECK(strstr(c_all, "port 80h reads a millisecond, twice taken for the stalls; no time-stamp counter: the waits "
                        "read the clock alone\n") != NULL, "logged");
    for (i = 0; i < sizeof(us) / sizeof(us[0]); i++) {
        f = (i & 1) ? cpu_save_cli() : cpu_flags();
        t0 = fake_us;
        rdcv_udelay(us[i]);
        if (fake_us - t0 < us[i]) ok = 0;
        if (fake_us - t0 > us[i] * 21 / 10 + 2) late++;
        cpu_restore(f);
    }
    CHECK(ok, "a stall at the rate taken, interrupts on or off: never shorter than asked");
    CHECK(late == 0, "nor more than 2.1 times its length");
    f = cpu_save_cli();
    t0 = fake_us;
    rdcv_step();
    CHECK(fake_us - t0 >= 50 && fake_us - t0 <= 110, "a wait's step with interrupts off: a stall of 50 us");
    cpu_restore(f);
    CHECK(rdcv_stats.stall_80 == 8, "each counted");
    /* the rate held at its most, the product of a piece kept below 2^32 */
    port80_pm = RATE_PM_MAX;
    fake_port80 = 0;
    rdcv_udelay(999);
    CHECK(fake_port80 == 3996000UL, "999 us at 4,000,000 a millisecond: no product wrapped");
}

/* the rate taken while interrupts took half of each round (each read of the clock
   taking as long as the round's reads): the doubling keeps a stall made with
   interrupts off, where none is taken, no shorter than asked */
static void test_sys_rate_irq(void)
{
    u32 f, t0;
    start(RDCV_CLK_SYSTIME);
    fake_read_us = 256;
    CHECK(rdcv_clock_check() == 1, "the check passed, the clock's reads slow");
    fake_read_us = 1;
    CHECK(port80_pm >= 1000 && port80_pm < 1100, "the rate: half the reads of a millisecond, doubled");
    f = cpu_save_cli();
    t0 = fake_us;
    rdcv_udelay(5000);
    cpu_restore(f);
    CHECK(fake_us - t0 >= 5000, "a stall of 5 ms with interrupts off: not short");
}

/* the counter below VMM 3.0Ah: its rate taken over the same counts, with its
   margin; every stall made of its ticks, interrupts on or off, from a base near
   its low dword's wrap; no port 80h read, Get_System_Time not read; CPUID there
   with no counter: none; the counter dropped by the host: the stalls port 80h
   reads at the rate taken */
static void test_sys_tsc(void)
{
    static const u32 us[] = { 1, 50, 999, 1000, 1001, 2500, 100000 };
    u32 f, t0, p0, s0, i, ok = 1, late = 0, pm;
    start(RDCV_CLK_SYSTIME);
    fake_tsc_present = 1;
    fake_tsc_base = 4294967296.0 - 3000000.0;
    fake_tsc_read_us = 1;
    CHECK(rdcv_clock_check() == 1, "the check passed");
    pm = rdcv_tsc_per_ms();
    CHECK(pm >= 3000000UL && pm <= 3000000UL * 100 / 96, "the counter's rate: no less than its ticks a millisecond, "
                                                         "the counts less three");
    CHECK(strstr(c_all, "the time-stamp counter, ") != NULL && strstr(c_all, "confirms the waits and makes the stalls\n"),
          "logged");
    for (i = 0; i < sizeof(us) / sizeof(us[0]); i++) {
        f = (i & 1) ? cpu_save_cli() : cpu_flags();
        t0 = fake_us;
        p0 = fake_port80;
        s0 = fake_sys_reads;
        rdcv_udelay(us[i]);
        if (fake_us - t0 < us[i] || fake_port80 != p0 || fake_sys_reads != s0) ok = 0;
        if (fake_us - t0 > us[i] * 105 / 100 + 3) late++;   /* each read of it a microsecond here */
        cpu_restore(f);
    }
    CHECK(ok, "a stall of the counter's ticks: never shorter than asked, no port 80h read, the clock not read");
    CHECK(late == 0, "nor more than 5 per cent over it");
    CHECK(rdcv_stats.stall_80 == 0, "none counted as port 80h reads");
    f = cpu_save_cli();
    t0 = fake_us;
    rdcv_step();
    CHECK(fake_us - t0 >= 50 && fake_us - t0 <= 53, "a wait's step with interrupts off: 50 us of its ticks");
    cpu_restore(f);
    rdcv_tsc_drop();
    CHECK(rdcv_tsc_per_ms() == 0, "dropped by the host: none");
    t0 = fake_us;
    p0 = fake_port80;
    rdcv_udelay(1000);
    CHECK(fake_us - t0 >= 1000 && fake_port80 - p0 == port80_pm, "the stalls then port 80h reads at the rate taken");
    start(RDCV_CLK_SYSTIME);
    fake_cpuid_only = 1;
    CHECK(rdcv_clock_check() == 1 && rdcv_tsc_per_ms() == 0, "CPUID with no counter: no rate");
    CHECK(strstr(c_all, "; no time-stamp counter:") != NULL, "logged");
    /* chosen after VTD (Windows 3.1): no rate taken by the check */
    start(RDCV_CLK_VTD);
    rdcv_clock_init(RDCV_CLK_SYSTIME);
    fake_tsc_present = 1;
    CHECK(rdcv_clock_check() == 1 && rdcv_tsc_per_ms() == 0 && port80_pm == 1000,
          "where VTD is there the check takes no rate");
    CHECK(strstr(c_all, "windows of 100 counts") == NULL, "and logs none");
}

/* the clock standing still once the check has passed: the rate not taken, the
   try failed, and a later try passes with its rate */
static u32 st_calls, st_stop_from, st_stop_to, st_val;
static u32 st_fn(void)
{
    st_calls++;
    if (st_calls < st_stop_from || st_calls >= st_stop_to) st_val += (st_calls % 3 == 0);
    return st_val;
}

static void test_sys_rate_stands(void)
{
    start(RDCV_CLK_SYSTIME);
    st_calls = 0;
    st_val = 50;
    st_stop_from = 400;         /* past the first try's 300 reads ... */
    st_stop_to = 400 + 1024 * 2; /* ... for more than a count's bound of rounds */
    fake_sys_fn = st_fn;
    CHECK(rdcv_clock_check() == 1, "a later try passed");
    fake_sys_fn = NULL;
    CHECK(strstr(c_all, "while the stalls' rate was taken (1 of 3): failed\n") != NULL,
          "the first try failed on the rate, logged");
    CHECK(strstr(c_all, "checked (2 of 3)") != NULL && strstr(c_all, "windows of 100 counts of Get_System_Time") != NULL,
          "the second try's rate taken");
}

/* the stalls' rate taken over a clock that misbehaves once a try of the check has
   passed (rf_fn, armed by the log's line of the passing try): a count that goes
   back, or steps by 3, inside the first window, or a step of 3 at its first
   change, drops that window, and the rate is taken over the next two; a count
   stepping by 3 every 30 ms drops every window and fails each try; a count running at twice the time for 40 ms of the first window, or of
   the second, makes that window's rates low, and the larger of the two windows'
   is kept */
#define RF_BACK         1
#define RF_STEP3        2
#define RF_FAST         3
#define RF_FAST2        4
#define RF_EDGE3        5
#define RF_EVERY3       6
static u32 rf_mode, rf_arm_ms, rf_extra, rf_done, rf_calls;
static u32 rf_last, rf_tsc_last;        /* the value and the counter's reads at the last read */
static int rf_edge_seen, rf_edge_tsc;   /* the first change after arming; the counter read just before it */
static int rf_after_seen, rf_after_tsc; /* the read after that change; the counter not read between */
static u32 rf_edge_reads;               /* the counter's reads at that change */
static int rf_armed;

static u32 rf_fn(void)
{
    u32 ms;
    fake_sys_reads++;
    fake_us += 1;
    ms = fake_us / 1000;
    if (rf_edge_seen && !rf_after_seen) {
        rf_after_seen = 1;
        rf_after_tsc = fake_tsc_reads == rf_edge_reads;
    }
    if (rf_armed && !rf_edge_seen && rf_calls > 0 && ms + rf_extra != rf_last) {
        rf_edge_seen = 1;
        rf_edge_tsc = fake_tsc_reads > rf_tsc_last;
        rf_edge_reads = fake_tsc_reads;
    }
    rf_tsc_last = fake_tsc_reads;
    if (rf_armed && !rf_done) {
        rf_calls++;
        if (rf_mode == RF_FAST) {
            if (ms < rf_arm_ms + 40) rf_extra = ms - rf_arm_ms;
            else rf_done = 1;
        } else if (rf_mode == RF_FAST2) {
            if (ms >= rf_arm_ms + 110 && ms < rf_arm_ms + 150) rf_extra = ms - rf_arm_ms - 110;
            else if (ms >= rf_arm_ms + 150) rf_done = 1;
        } else if (rf_mode == RF_EVERY3) {
            if (ms >= rf_arm_ms + 30) {
                rf_extra += 3;
                rf_arm_ms = ms;
            }
        } else if (rf_mode == RF_EDGE3) {
            if (rf_calls == 2) {
                rf_extra += 3;
                rf_done = 1;
            }
        } else if (ms >= rf_arm_ms + 50) {
            if (rf_mode == RF_BACK) rf_extra -= 5;
            else rf_extra += 3;
            rf_done = 1;
        }
    }
    rf_last = ms + rf_extra;
    return rf_last;
}

static void rf_logf(u32 level, const char *fmt, ...)
{
    va_list ap;
    char line[512];
    va_start(ap, fmt);
    vsprintf(line, fmt, ap);
    va_end(ap);
    c_level = level;
    if (strlen(c_all) + strlen(line) < sizeof(c_all)) strcat(c_all, line);
    if (!rf_armed && strstr(line, ": passed\n") != NULL) {
        rf_armed = 1;
        rf_arm_ms = fake_us / 1000;
    }
}

static int rf_check(u32 mode, int tsc)
{
    int r;
    start(RDCV_CLK_SYSTIME);
    fake_tsc_present = tsc;
    rf_edge_seen = rf_edge_tsc = rf_after_seen = rf_after_tsc = 0;
    rf_last = rf_tsc_last = 0;
    th.logf = rf_logf;
    rf_mode = mode;
    rf_armed = 0;
    rf_done = 0;
    rf_extra = 0;
    rf_calls = 0;
    fake_sys_fn = rf_fn;
    r = rdcv_clock_check();
    fake_sys_fn = NULL;
    return r;
}

static void test_sys_rate_clock(void)
{
    u32 f;
    CHECK(rf_check(RF_BACK, 0) == 1 && rf_done, "a count gone back inside the rate's first window: passed");
    CHECK(strstr(c_all, "failed") == NULL && strstr(c_all, "checked (2 of 3)") == NULL,
          "at the first try, the window dropped");
    CHECK(port80_pm >= 2000 && port80_pm <= 2105, "the rate then taken as on a good clock");
    CHECK(rf_check(RF_STEP3, 0) == 1 && rf_done && strstr(c_all, "failed") == NULL && port80_pm >= 2000 &&
              port80_pm <= 2105, "a step of 3 inside it: the same");
    CHECK(rf_check(RF_EVERY3, 0) == 0, "a step of 3 every 30 ms: every window dropped, every try failed");
    CHECK(strstr(c_all, "in five windows, while the stalls' rate was taken (1 of 3): failed") != NULL &&
              c_level == RDCV_LOG_ERR, "logged, the last try as an error");
    CHECK(port80_pm == 1000, "no rate published");
    CHECK(rf_check(RF_FAST, 0) == 1 && rf_done, "a count at twice the time over the first window: passed");
    CHECK(port80_pm >= 2000 && port80_pm <= 2105, "the larger window's rate kept, not the half one's");
    CHECK(rf_check(RF_FAST2, 0) == 1 && rf_done && port80_pm >= 2000 && port80_pm <= 2105,
          "the same over the second window: the first's rate kept");
    CHECK(rf_check(RF_EDGE3, 0) == 1 && rf_done && strstr(c_all, "failed") == NULL && port80_pm >= 2000 &&
              port80_pm <= 2105, "a step of 3 at the first window's first change: that window dropped, passed");
    /* with the counter: the larger window's rate kept, a stall of its ticks not
       short; and its first read made just before the read of the clock that
       opened the first window */
    CHECK(rf_check(RF_FAST, 1) == 1 && rdcv_tsc_per_ms() >= 3000000UL && rdcv_tsc_per_ms() <= 3000000UL * 100 / 96,
          "the counter's rate over a window run fast and a good one: the good one's");
    CHECK(rf_edge_seen && rf_edge_tsc, "the counter read just before the clock's read that opened the window");
    CHECK(rf_after_seen && rf_after_tsc, "and not again before the next read of the clock");
    CHECK(rf_check(RF_FAST2, 1) == 1 && rdcv_tsc_per_ms() >= 3000000UL && rdcv_tsc_per_ms() <= 3000000UL * 100 / 96,
          "the same with the second window run fast");
    fake_tsc_read_us = 1;
    f = fake_us;
    rdcv_udelay(5000);
    CHECK(fake_us - f >= 5000, "a stall of its ticks at that rate: not short");
    fake_tsc_read_us = 0;
    /* interrupts off: the check refused, no read made */
    start(RDCV_CLK_SYSTIME);
    f = cpu_save_cli();
    fake_sys_reads = 0;
    CHECK(rdcv_clock_check() == 0 && fake_sys_reads == 0, "asked with interrupts off: failed, the clock not read");
    CHECK(!(fake_eflags & 0x200), "interrupts left off");
    cpu_restore(f);
    CHECK(c_level == RDCV_LOG_ERR && strstr(c_line, "asked with interrupts off: failed") != NULL, "logged as an error");
}

static void test_sys_step(void)
{
    u32 c0, t0;
    start(RDCV_CLK_SYSTIME);
    fake_us = (fake_us / 1000 + 1) * 1000 + 10;
    c0 = vmm_system_time();
    t0 = fake_port80;
    rdcv_step();
    CHECK(vmm_system_time() == c0 + 1, "a wait's step: until the count changes, and no further");
    CHECK(fake_port80 - t0 < 2000, "within its bound");
    fake_sys_frozen = 1;
    fake_sys_hold = 5;
    t0 = fake_port80;
    rdcv_step();
    CHECK(fake_port80 - t0 == 2000, "the count standing still: the step ends after 2,000 reads");
    fake_sys_frozen = 0;
    CHECK(rdcv_stats.stall_80 == 0, "not counted as a stall with interrupts off");
}

static void test_budget(void)
{
    start(RDCV_CLK_SYSTIME);
    rdcv_exec_arm();
    CHECK(budget_fine == 2, "Get_System_Time: the budget two counts");
    start(RDCV_CLK_VTD);
    rdcv_exec_arm();
    CHECK(budget_fine == 2 * 1193, "VTD: the budget 2,386 counts");
}

static void test_advances(void)
{
    u32 t0;
    start(RDCV_CLK_SYSTIME);
    t0 = fake_port80;
    CHECK(rdcv_clock_advances() == 1, "the count moving: it advances");
    CHECK(fake_port80 - t0 <= 1000, "seen within a count");
    fake_sys_frozen = 1;
    fake_sys_hold = 9;
    t0 = fake_port80;
    CHECK(rdcv_clock_advances() == 0, "the count standing still: it does not");
    CHECK(fake_port80 - t0 == 40000, "after its bound of 40,000 reads");
    fake_sys_frozen = 0;
}

/* Get_System_Time value by value: one step every sc_every reads, its sizes in
   sc_step in turn, over again for each of the check's tries (or, with sc_once,
   once, and steps of 1 after) */
static u32 sc_val, sc_calls, sc_i, sc_n;
static int sc_once;
static u8 sc_step[256];

static u32 sc_fn(void)
{
    sc_calls++;
    if (sc_calls % sc_every == 0) {
        sc_val += sc_n == 0 || (sc_once && sc_i >= sc_n) ? 1 : sc_step[sc_i % sc_n];
        sc_i++;
    }
    return sc_val;
}

/* steps of 1 (ones of them), with a step of 2 after every few (twos of them),
   and a step of big at the middle when big is not 0 */
static int check_with(u32 ones, u32 twos, u32 big, u32 every)
{
    u32 i, n = 0;
    for (i = 0; i < ones; i++) {
        sc_step[n++] = 1;
        if (twos && i % 10 == 5) {
            sc_step[n++] = 2;
            twos--;
        }
        if (big && i == ones / 2) sc_step[n++] = (u8)big;
    }
    while (twos--) sc_step[n++] = 2;
    start(RDCV_CLK_SYSTIME);
    sc_val = 1000;
    sc_calls = sc_i = 0;
    sc_n = n;
    sc_every = every;
    sc_after = 3;
    fake_sys_fn = sc_fn;
    i = rdcv_clock_check();
    fake_sys_fn = NULL;
    sc_after = 0;
    return (int)i;
}

static u32 fl_calls;
static u32 fl_fn(void)
{
    fl_calls++;
    return 1000 + (fl_calls & 1);
}

static void test_check(void)
{
    CHECK(check_with(100, 0, 0, 3) == 1, "100 counts in 100 values: passed");
    CHECK(c_chk_level == RDCV_LOG_INFO && strstr(c_chk, "100 counts, 100 values seen, longest step 1") != NULL &&
          strstr(c_chk, ": passed\n") != NULL, "logged as passed");
    CHECK(check_with(90, 5, 0, 3) == 1, "95 values, steps of 1 and 2: passed");
    CHECK(strstr(c_chk, "100 counts, 95 values seen, longest step 2") != NULL, "logged with its figures");
    CHECK(check_with(88, 6, 0, 3) == 0, "94 values: failed");
    CHECK(c_chk_level == RDCV_LOG_ERR && strstr(c_chk, "94 values seen") != NULL && strstr(c_chk, ": failed\n") != NULL,
          "logged as failed, as an error");
    CHECK(check_with(97, 0, 3, 3) == 0, "a step of 3 among 98 values: failed");
    CHECK(strstr(c_chk, "longest step 3") != NULL && strstr(c_chk, "failed") != NULL, "logged with the step");
    CHECK(strstr(c_chk, "(3 of 3)") != NULL, "the third try's line the last (question 1260)");
    sc_once = 1;
    CHECK(check_with(97, 0, 3, 3) == 1, "a step of 3 once, then steps of 1: passed at the second try");
    CHECK(c_chk_level == RDCV_LOG_INFO && strstr(c_chk, "(2 of 3)") != NULL && strstr(c_chk, ": passed\n") != NULL,
          "logged as passed at the second");
    CHECK(check_with(88, 6, 11, 3) == 1, "94 values and a step of 11 once: passed at the second try");
    sc_once = 0;
    /* the bound is on the reads made while the count does not change, not on the
       reads of the whole check: how long a read of port 80h takes decides only
       how many reads a count lasts */
    CHECK(check_with(100, 0, 0, 1990) == 1, "a count each 1,990 reads: passed");
    CHECK(check_with(100, 0, 0, 2100) == 1, "a count each 2,100 reads, over 200,000 in all: passed");
    CHECK(check_with(100, 0, 0, 39000) == 1, "a count each 39,000 reads: passed");
    CHECK(check_with(100, 0, 0, 90000) == 0, "a count unchanged for 40,000 reads: failed");
    CHECK(strstr(c_all, "0 counts, 0 values seen, longest step 0, 40000 reads: failed") != NULL &&
          strstr(c_chk, "(3 of 3)") != NULL, "the first try logged with its reads, all three failed");
    fake_sys_frozen = 1;
    fake_sys_hold = 3;
    start(RDCV_CLK_SYSTIME);
    fake_sys_frozen = 1;
    CHECK(rdcv_clock_check() == 0, "a count standing still: failed on the bound");
    CHECK(strstr(c_chk, "0 counts, 0 values seen") != NULL, "logged");
    fake_sys_frozen = 0;
    /* a count that changes and never advances: ended at its first step back */
    start(RDCV_CLK_SYSTIME);
    fl_calls = 0;
    fake_sys_fn = fl_fn;
    CHECK(rdcv_clock_check() == 0, "a count going to and fro: failed");
    fake_sys_fn = NULL;
    CHECK(fl_calls < 16 && strstr(c_chk, "longest step 4294967295") != NULL, "ended at once, each try");
}

/* Get_System_Time chosen after VTD (Windows 3.1, rdcv_prepare having chosen VTD):
   it does not stand still with interrupts off there, and the stalls and steps are
   made on VTD's forward steps, with no port 80h loop (question 1259) */
static void test_vtd_kept(void)
{
    u32 f, p0, r0, t0;
    start(RDCV_CLK_VTD);
    rdcv_clock_init(RDCV_CLK_SYSTIME);
    CHECK(rdcv_clock_kind() == RDCV_CLK_SYSTIME && rdcv_clock_has_vtd(), "VTD kept after Get_System_Time is chosen");
    f = cpu_save_cli();
    CHECK(!rdcv_clock_stands(), "with interrupts off Get_System_Time not taken as standing still where VTD is there");
    p0 = fake_port80;
    r0 = fake_rt_reads;
    t0 = fake_us;
    rdcv_udelay(200);
    CHECK(fake_port80 == p0 && rdcv_stats.stall_80 == 0, "a stall with interrupts off: no port 80h loop");
    CHECK(fake_rt_reads - r0 > 4 && fake_us - t0 >= 200 && fake_us - t0 < 260, "made on VTD's counts, at least 200 us");
    t0 = fake_us;
    rdcv_step();
    CHECK(fake_port80 == p0 && fake_us - t0 >= 50 && fake_us - t0 < 70, "a step: 50 us on VTD's counts");
    cpu_restore(f);
    t0 = fake_us;
    rdcv_udelay(3000);
    CHECK(fake_port80 == p0 && fake_us - t0 >= 3000 && fake_us - t0 < 3300, "a stall with interrupts on: VTD's counts too");
    /* and below VMM 3.0Ah, Get_System_Time alone, as before */
    start(RDCV_CLK_SYSTIME);
    CHECK(!rdcv_clock_has_vtd(), "Get_System_Time chosen alone: no VTD");
    f = cpu_save_cli();
    CHECK(rdcv_clock_stands(), "there it stands with interrupts off");
    p0 = fake_port80;
    rdcv_udelay(200);
    CHECK(fake_port80 - p0 == 200, "and a stall with interrupts off is its port 80h loop");
    cpu_restore(f);
}

/* the time-stamp counter (question 1258): its rate taken where there is one and
   VTD, rounded up with its margin; none without either; its milliseconds across
   its low dword's wrap, across more than 2^32 ticks, with the rest carried */
static void test_tsc(void)
{
    u32 t[2], rem = 0, ms = 0, i, pm;
    start(RDCV_CLK_VTD);
    fake_tsc_present = 0;
    rdcv_tsc_take(0);
    CHECK(rdcv_tsc_per_ms() == 0 && strstr(fake_e9, "no time-stamp counter") != NULL, "no counter: none taken, logged");
    CHECK(fake_cpuid_bad == 0, "no CPUID asked where EFLAGS's ID bit does not change (a 386)");
    start(RDCV_CLK_VTD);
    fake_cpuid_only = 1;
    rdcv_tsc_take(0);
    CHECK(rdcv_tsc_per_ms() == 0, "CPUID there but no counter: none taken");
    start(RDCV_CLK_SYSTIME);
    fake_tsc_present = 1;
    rdcv_tsc_take(0);
    CHECK(rdcv_tsc_per_ms() == 0, "a counter but no VTD (VMM 3.00): none taken");
    start(RDCV_CLK_VTD);
    fake_tsc_present = 1;
    fake_tsc_per_us = 3000.0;
    fake_tsc_base = 4294967296.0 - 5000.0;  /* the low dword wraps inside the stall */
    rdcv_tsc_take(0);
    pm = rdcv_tsc_per_ms();
    CHECK(pm >= 3000000UL, "the rate no less than the counter's ticks a millisecond");
    CHECK(pm <= 3000000UL + 3000000UL / 256, "and above it by no more than its margin and the stall's reads");
    CHECK(c_level == RDCV_LOG_INFO && strstr(c_line, "confirms the waits") != NULL, "logged");
    /* VTD's count 0.15 per cent fast: the stall ends that much early, and the
       margin still keeps the rate no less than the counter's */
    start(RDCV_CLK_VTD);
    fake_tsc_present = 1;
    fake_rt_scale = 1.0015;
    rdcv_tsc_take(0);
    CHECK(rdcv_tsc_per_ms() >= 3000000UL, "VTD 0.15 per cent fast: the rate still no less than the counter's");
    fake_rt_scale = 1.0;
    pm = rdcv_tsc_per_ms();
    fake_tsc_per_us = 3000.0;
    cpu_tsc(t);
    for (i = 0; i < 1000; i++) {
        fake_us += 777;
        ms += rdcv_tsc_ms(t, &rem);
    }
    CHECK(ms == (u32)(777000.0 * 3000.0 / pm), "777 ms in reads of 777 us: the rest carried, the whole ms counted");
    cpu_tsc(t);
    rem = 0;
    fake_us += 3000000UL;                   /* 9,000,000,000 ticks: past 2^32 */
    ms = rdcv_tsc_ms(t, &rem);
    CHECK(ms == (u32)(9000000000.0 / pm) && rem == (u32)(9000000000.0 - (double)ms * pm), "more than 2^32 ticks at once");
    /* a counter slower than its rate: it counts fewer milliseconds than passed */
    fake_tsc_per_us = 2000.0;
    cpu_tsc(t);
    rem = 0;
    fake_us += 30000;
    CHECK(rdcv_tsc_ms(t, &rem) < 30, "a counter slowed after its rate was taken counts fewer: a wait later, not earlier");
}


static void test_service_fake(void)
{
    RDCV_CLOCK_PROFILE p;
    u32 a[2], b[2], c[2], raw, f;
    double reference;

    start(RDCV_CLK_SYSTIME);
    service_profile(&p, 0x0300);
    fake_tsc_read_us = 0;
    fake_advance(10000);
    cpu_tsc(a);
    reference = fake_reference_us();
    fake_rate_step(1500);
    cpu_tsc(b);
    CHECK(a[0] == b[0] && a[1] == b[1], "0115 model: piecewise TSC is continuous at the rate step");
    f = cpu_save_cli();
    raw = vmm_system_time();
    fake_advance(3000);
    fake_service_missed += 2;
    cpu_tsc(c);
    CHECK(c[0] - b[0] == 4501500 && c[1] == b[1] &&
          vmm_system_time() == raw && fake_reference_us() - reference == 3002,
          "0115 model: elapsed reference advances independently of TSC and deferred IRQ0");
    cpu_restore(f);
    CHECK(vmm_system_time() - raw == 1, "0115 model: one IRQ0 delivered after three periods and two lost");
}

/* Each case independently requests an epoch. A refused fixture must fail the
   case before downstream reads, waits or controller work are attempted. */
static void test_service_profile(u32 version, int carry)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    RDCV_ELAPSED first, next, held;
    u32 i, start_us, f, vtd, pic;
    int read_ok = 1, fine_ok = 1, pair_ok = 1, monotone = 1;
    double prev_time, delta;

    start(version == 0x0300 ? RDCV_CLK_SYSTIME : RDCV_CLK_VTD);
    service_profile(&p, version);
    fake_advance(1919000);
    fake_service_sys_offset = 0UL - (u32)((fake_reference_us() + p.MinWindowUs + 15000) /
                                          fake_period_us());
    fake_service_rt_offset = 0UL - fake_mod32((fake_reference_us() + p.MinWindowUs + 15000) *
                                             1.193182);
    if (carry) {
        /* An increment of 1 ms with a fractional extra ms every 256 ticks. */
        p.SystemTimeCarryNum = fake_service_carry_num = 1;
        p.SystemTimeCarryDen = fake_service_carry_den = 256;
    }
    {
        int admitted = service_admit(p);
        CHECK(admitted, "0115 profile: verified qualification");
        if (!admitted) return;
    }
    CHECK(service_read(first), "0115 profile: initial snapshot");
    CHECK(service_limits(limits) && limits.FineRate == 1000 &&
          limits.PeriodNum == 1193 && limits.PeriodDen == 1193182 &&
          limits.TickMs == 1 && limits.ClockResolutionMs <= 16 &&
          limits.EnvelopePpm == p.TransientPpm + p.MeasurementPpm + 40 &&
          limits.TransientPpm == p.TransientPpm && limits.ReferencePpm == p.ReferencePpm &&
          limits.ReferenceErrorUs == p.ReferenceErrorUs &&
          limits.Configuration == p.Configuration && limits.Source == rdcv_clock_kind() &&
          limits.InventoryCount == 1 && limits.SetIfOffUs == p.SetIfOffUs,
          "0115 profile: published limits and inventory");
    start_us = fake_us;
    prev_time = fake_reference_us();
    for (i = 0; i < 1100; i++) {
        RDCV_ELAPSED sample;
        double sampled = fake_reference_us();
        fake_advance(7);
        read_ok &= service_read(sample);
        delta = fake_reference_us() - start_us;
        fine_ok &= fabs(service_fine(sample) - service_fine(first) - delta) <= 5;
        pair_ok &= fabs((s32)(sample.ClockMs - first.ClockMs) -
                        delta / 1000) < limits.ClockResolutionMs;
        if (i != 0) {
            pair_ok &= fabs((s32)(sample.ClockMs - next.ClockMs) -
                            (sampled - prev_time) / 1000) < limits.ClockResolutionMs;
            monotone &= (s32)(sample.ClockMs - next.ClockMs) >= 0;
        }
        next = sample;
        prev_time = sampled;
    }
    CHECK(read_ok && fine_ok, "0115 fraction: fine clock carries fractions across short reads and timer wrap");
    CHECK(pair_ok && monotone, "0115 profile: pairwise bounded monotone ClockMs");
    vtd = fake_rt_reads;
    pic = fake_vpicd_calls;
    CHECK(rdcv_clock_diagnostic_begin(120000) == RDCV_OK, "0115 profile: diagnostic reservation");
    f = cpu_save_cli();
    fake_irq0_req = 1;
    fake_service_generation++;
    fake_service_missed += 119;
    fake_advance(119982);
    CHECK(service_read(held) && (s32)(held.ClockMs - next.ClockMs) >= 118 &&
          service_fine(held) - service_fine(next) > 119000 &&
          held.ClockUnits == (u32)(service_fine(held) * 10 / 1048576),
          "0115 hold progress: all service outputs advance past one timer period");
    CHECK(fake_rt_reads == vtd && fake_vpicd_calls == pic,
          "0115 hold: published bridge avoids VTD and VPICD");
    fake_irq0_req = 0;
    cpu_restore(f);
    service_interrupt_depth++;
    CHECK(service_read(next) && fake_rt_reads == vtd && fake_vpicd_calls == pic,
          "0115 handler: an IF-enabled interrupt still reads only the published bridge");
    service_interrupt_depth--;
    CHECK(rdcv_clock_check_live() == RDCV_OK && service_read(next) &&
          fabs(service_fine(next) - service_fine(first) -
               (fake_us - start_us)) < 10,
          "0115 profile: exact PIT phase through missed periods and serviced tick carry");
}

static void test_service_reconcile(int fast)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_ELAPSED initial, before, after, stale;
    RDCV_CLOCK_LIMITS limits;
    u32 epoch, f, old_us;
    double expected;

    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    {
        int admitted = service_admit(p);
        CHECK(admitted, "0115 reconciliation: verified qualification");
        if (!admitted) return;
    }
    CHECK(service_read(initial), "0115 reconciliation: epoch readable");
    epoch = fake_us;
    CHECK(rdcv_clock_diagnostic_begin(90000) == RDCV_OK, "0115 reconciliation: diagnostic reservation");
    f = cpu_save_cli();
    fake_rate_step(fast ? 3012.0 : 2988.0);
    fake_service_generation++;
    fake_advance(90000);
    fake_held_us = 61050;
    fake_held_quiet = 1;
    fake_serve_at = fake_us + 7060;
    fake_service_flags |= RDCV_CLOCK_CATCHUP_PENDING;
    cpu_restore(f);
    CHECK(rdcv_clock_check_live() == RDCV_OK && service_limits(limits) &&
          limits.Status.State == RDCV_CLOCK_BRIDGING && service_read(stale) &&
          service_fine(stale) - service_fine(initial) > 89000,
          "0115 IRQ0 clear: a stale VTD count cannot validate recovery");
    fake_advance(7080);
    fake_service_flags &= ~RDCV_CLOCK_CATCHUP_PENDING;
    CHECK(rdcv_clock_check_live() == RDCV_OK && service_limits(limits) &&
          limits.Status.State == RDCV_CLOCK_BRIDGING,
          "0115 catch-up: a plausible count still requires a convergence interval");
    fake_advance(100);
    CHECK(rdcv_clock_check_live() == RDCV_OK && service_limits(limits) &&
          limits.Status.State == RDCV_CLOCK_BRIDGING,
          "0115 catch-up: a plausible count still requires the full convergence interval");
    old_us = fake_us - epoch;
    fake_advance((fast ? 104720UL : 104990UL) - old_us);
    CHECK(service_read(before), "0115 reconciliation: read before adopting VTD");
    CHECK(rdcv_clock_check_live() == RDCV_OK && service_read(after),
          "0115 reconciliation: converged VTD is adopted");
    expected = service_fine(initial) + fake_us - epoch;
    CHECK(fabs(service_fine(after) - expected) < 15 &&
          service_fine(after) - service_fine(stale) < 16000,
          "0115 catch-up once: recovered position credits only the signed difference");
    CHECK(fast ? after.ClockUnits < before.ClockUnits : after.ClockUnits > before.ClockUnits,
          "0115 units: valid reconciliation changes complete units in either direction");
    CHECK((s32)(after.ClockMs - before.ClockMs) >= 0 && service_limits(limits) &&
          fabs((s32)(after.ClockMs - before.ClockMs)) < limits.ClockResolutionMs,
          "0115 downward hold: ClockMs remains monotone through reconciliation");
    fake_advance(5000);
    CHECK(service_read(after) && (s32)(after.ClockMs - before.ClockMs) > 0,
          "0115 downward hold: ClockMs resumes when the corrected estimate advances");
}

/* Fake IF-enabled control. Keep the live bridge through a suspect raw step. */
static void test_service_backstep(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_ELAPSED a, b;
    RDCV_CLOCK_LIMITS limits;
    int admitted, bridged;

    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030B);
    fake_service_rt_offset = 0xFFFDA000UL;
    admitted = service_admit(p);
    CHECK(admitted, "0115 VTD backstep: verified qualification");
    if (!admitted) return;
    CHECK(service_read(a), "0115 VTD backstep: read at the validated anchor");
    fake_advance(3000);
    fake_service_rt_offset -= 11932;
    fake_service_generation++;
    bridged = rdcv_clock_check_live() == RDCV_OK && service_read(b) &&
              service_limits(limits) && limits.Status.State == RDCV_CLOCK_BRIDGING;
    CHECK(bridged, "0115 VTD backstep: suspect sample must leave the live bridge available");
    CHECK(bridged && fabs(service_fine(b) - service_fine(a) - 3000) < 20,
          "0115 VTD backstep: bridge across the dip without wrapping it");
    if (bridged)
        CHECK(fabs(service_fine(b) - service_fine(a) - 3000) < 20,
              "0115 VTD backstep publication: suspect modular delta was not published");
    fake_service_rt_offset += 11932;
    fake_advance(4000);
    CHECK(rdcv_clock_check_live() == RDCV_OK && service_read(b) &&
          fabs(service_fine(b) - service_fine(a) - 7000) < 30,
          "0115 VTD backstep: time returning to the old position is credited once");
}

static void test_service_rate(double rate, int hold, int transient, int accept)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    RDCV_ELAPSED sample;
    u32 f = 0, start_us;
    int admitted, live;

    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    admitted = service_admit(p);
    CHECK(admitted, "0115 rate fixture: verified qualification");
    if (!admitted) return;
    start_us = fake_us;
    if (hold) {
        f = cpu_save_cli();
        fake_irq0_req = 1;
        fake_service_generation++;
    }
    fake_rate_step(rate);
    fake_advance(hold ? 5000 : p.MinWindowUs + 1000);
    if (transient) fake_rate_step(3000);
    if (transient || (hold && fabs(rate - 3000.0) > 15.0))
        fake_service_flags |= RDCV_CLOCK_TRANSIENT_FAULT;
    if (hold) {
        fake_irq0_req = 0;
        cpu_restore(f);
    }
    live = rdcv_clock_check_live();
    if (accept) {
        CHECK(live == RDCV_OK && service_read(sample) &&
              fabs(service_fine(sample) - (fake_us - start_us)) < 1500,
              "0115 live rate: in-envelope deviation remains usable");
    } else {
        CHECK(live == RDCV_ERR_CLOCK && service_limits(limits) &&
              limits.Status.Reason == RDCV_CLOCK_RATE &&
              rdcv_clock_window(0) == RDCV_ERR_CLOCK,
              "0115 live rate: outside-envelope change revokes live admission");
        CHECK(fake_us - start_us < p.MaxUncheckedUs - p.StopReserveUs,
              "0115 live rate: stop reserve remains after detection");
    }
}

static void test_service_expiry(int phase)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    int admitted;
    u32 f;

    start(phase ? RDCV_CLK_SYSTIME : RDCV_CLK_VTD);
    service_profile(&p, phase ? 0x0300 : 0x030A);
    if (phase) {
        p.MismatchPpm = 200;
    } else {
        p.MaxCatchupUs = p.MaxUncheckedUs;
    }
    admitted = service_admit(p);
    CHECK(admitted, "0115 expiry fixture: verified qualification");
    if (!admitted) return;
    CHECK(service_limits(limits), "0115 expiry: limits published");
    if (phase) {
        double expiry = limits.LifetimeUs[1] * 4294967296.0 + limits.LifetimeUs[0];
        u32 span = p.MaxAnchorUs + p.DiagnosticHoldUs + p.MaxCatchupUs;
        double phase = 2 * p.AnchorErrorUs + p.PresentationErrorUs + 2 +
                       ceil(span * (p.TransientPpm + p.MeasurementPpm + 40) / 1000000.0) +
                       2 * p.ReferenceErrorUs;
        double expected = floor((7000 - phase) * 1000000 / p.MismatchPpm);
        u32 i, original_check = elapsed_check;
        double epoch = fake_reference_us();
        CHECK(expiry == expected && expiry > p.StopReserveUs && expiry < 40000000,
              "0115 phase expiry: cumulative system-time mismatch bounds the lifetime");
        if (expiry <= p.StopReserveUs || expiry >= 40000000) return;
        for (i = 1; i <= (u32)expiry / 1000; i++) {
            fake_advance(1000);
            if (rdcv_clock_check_live() != RDCV_OK) break;
        }
        (void)service_limits(limits);
        if (fabs(fake_reference_us() - epoch - (expected - p.StopReserveUs)) >= 2000)
            printf("0115 phase close at iteration %lu, expected %.0f us, reason %lu\n",
                   (unsigned long)i, expected - p.StopReserveUs, (unsigned long)limits.Status.Reason);
        CHECK(limits.Status.Reason == RDCV_CLOCK_PHASE_EXPIRED &&
              elapsed_check - original_check > expected - p.MaxUncheckedUs &&
              fabs(fake_reference_us() - epoch - (expected - p.StopReserveUs)) < 2000,
              "0115 phase expiry: clean rate checks cannot renew cumulative phase");
    } else {
        f = cpu_save_cli();
        fake_service_generation++;
        fake_service_flags |= RDCV_CLOCK_WINDOW_DIRTY;
        fake_advance(2000);
        cpu_restore(f);
        CHECK(rdcv_clock_check_live() == RDCV_OK, "0115 window: a dirty window does not immediately end a bounded bridge");
        fake_service_flags &= ~RDCV_CLOCK_WINDOW_DIRTY;
        fake_advance(p.MaxUncheckedUs - p.StopReserveUs);
        CHECK(rdcv_clock_check_live() == RDCV_ERR_CLOCK && service_limits(limits) &&
              limits.Status.Reason == RDCV_CLOCK_CHECK_EXPIRED,
              "0115 window: clean endpoints cannot renew an expired interrupted check");
    }
}

/* Fake IF-enabled control. The caller supplies a separate complete-gap
   proof, even after a locally successful calibration. */
static int recovery_proof(void *context, const u32 since[2], const u32 until[2])
{
    int *proved = (int *)context;
    return *proved && until[0] - since[0] < 240000UL && until[1] == since[1];
}

static u32 recovery_start;
static u32 recovery_seen;

/* Fake IF-enabled calibration. Record the submitted pre-gap endpoint. */
static int recovery_capture(void *context, const u32 since[2], const u32 until[2])
{
    recovery_seen = since[0];
    return recovery_proof(context, since, until);
}

/* Fake IF-enabled control. Close and requalify the same elapsed epoch. */
static void test_service_sleep(int continuity)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_ELAPSED a, b;
    RDCV_CLOCK_LIMITS limits;
    int admitted;
    u32 t, raw, frac;
    double anchor_us, numerator;

    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    p.Context = &continuity;
    p.RecoveryProof = recovery_capture;
    recovery_seen = 0;
    admitted = service_admit(p);
    CHECK(admitted, "0115 sleep fixture: verified qualification");
    if (!admitted) return;
    fake_advance(1237);
    CHECK(rdcv_clock_check_live() == RDCV_OK && service_read(a),
          "0115 sleep: pre-gap fraction saved");
    anchor_us = elapsed_position.us.hi * 4294967296.0 + elapsed_position.us.lo;
    raw = elapsed_anchor.raw;
    frac = elapsed_position.frac;
    recovery_start = elapsed_proved_ref.lo;
    t = fake_us;
    fake_service_generation++;
    fake_rate_step(0.0);
    fake_advance(16007);
    fake_rate_step(3000.0);
    fake_service_continuity = continuity;
    fake_service_flags |= RDCV_CLOCK_CONTINUITY_LOST;
    CHECK(rdcv_clock_check_live() == RDCV_ERR_CLOCK, "0115 sleep: lost TSC continuity closes admission");
    fake_service_flags = RDCV_CLOCK_IRQ0_VERIFIED;
    if (continuity) {
        RDCV_CLOCK_PROFILE different = p;
        different.PresentationErrorUs++;
        CHECK(!service_admit(different) && service_read(b) && service_limits(limits) &&
              limits.PresentationErrorUs == p.PresentationErrorUs,
              "0115 recovery: failed staged profile keeps the active stop proof");
        CHECK(service_admit(p) && service_read(b) &&
              fabs(service_fine(b) - service_fine(a) - (fake_us - t)) < 20,
              "0115 recovery: verified sleep preserves the epoch and fractional elapsed");
        CHECK(recovery_seen == recovery_start,
              "0115 recovery proof start: includes the interval before detection");
        numerator = (double)(u32)(elapsed_anchor.raw - raw) * 1000000.0 + frac;
        CHECK(elapsed_position.us.hi == 0 &&
              elapsed_position.us.lo == (u32)(anchor_us + floor(numerator / 1193182.0)) &&
              elapsed_position.frac == (u32)fmod(numerator, 1193182.0),
              "0115 recovery fraction: retain the exact paired position after the closed gap");
    } else {
        fake_service_continuity = 1;
        CHECK(!service_admit(p) && service_limits(limits) &&
              limits.Status.Reason == RDCV_CLOCK_NO_CONTINUITY,
              "0115 recovery: an unproved interval cannot be joined to the epoch");
    }
}

/* Test control. Seed a previously renewed anchor from the independent fake
   reference, then exercise real sampling and publication across each wrap. */
static void service_seed_elapsed(RDCV_CLOCK_PROFILE *p, double target)
{
    double now, epoch = elapsed_origin.hi * 4294967296.0 + elapsed_origin.lo;
    EL_SAMPLE sample;
    while (target - (fake_reference_us() - epoch) >= 1000000000.0)
        fake_advance(1000000000UL);
    fake_advance((u32)(target - (fake_reference_us() - epoch)));
    if (!el_sample(p, &sample, NULL)) return;
    now = sample.ref_hi * 4294967296.0 + sample.ref - epoch;
    elapsed_anchor = elapsed_previous = elapsed_window = sample;
    elapsed_last_tsc = sample.tsc;
    elapsed_check = elapsed_ref = sample.ref;
    elapsed_position.us.lo = fake_mod32(now);
    elapsed_position.us.hi = (u32)(now / 4294967296.0);
    elapsed_position.frac = 0;
    elapsed_reference = elapsed_position.us;
    elapsed_proved_ref = el_words(sample.ref, sample.ref_hi);
    elapsed_proved_position = elapsed_position;
}

static void test_service_output_wrap(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_ELAPSED prev, now;
    double epoch, t1, t2;
    u32 i;
    int admitted;

    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    p.TransientPpm = 5;
    p.MinWindowUs = 2000000;
    p.MeasurementPpm = 0;
    p.PresentationErrorUs = 500;
    p.MaxUncheckedUs = p.MaxSampleGapUs = 1100000000UL;
    CHECK(!service_admit(p), "0115 envelope: rollover gap must budget the calibration allowance");
    p.MaxUncheckedUs = p.MaxSampleGapUs = 140000000UL;
    admitted = service_admit(p);
    CHECK(admitted, "0115 rollover fixture: verified qualification");
    if (!admitted) return;
    epoch = elapsed_origin.hi * 4294967296.0 + elapsed_origin.lo;
    for (i = 0; i < 2; i++) {
        double boundary = 4294967296.0 * (i ? 1048576.0 / 10 : 1000);
        service_seed_elapsed(&p, floor(boundary) - 300);
        t1 = fake_reference_us() - epoch;
        CHECK(service_read(prev), "0115 rollover: read before independent wrap boundary");
        fake_advance(600);
        t2 = fake_reference_us() - epoch;
        CHECK(rdcv_clock_check_live() == RDCV_OK && service_read(now) &&
              fabs(service_fine(now) - t2) < 10 &&
              prev.ClockMs == fake_mod32(floor(t1 / 1000.0)) &&
              now.ClockMs == fake_mod32(floor(t2 / 1000.0)) &&
              prev.ClockUnits == fake_mod32(floor(t1 * 10.0 / 1048576.0)) &&
              now.ClockUnits == fake_mod32(floor(t2 * 10.0 / 1048576.0)) &&
              (i ? now.ClockUnits < prev.ClockUnits : now.ClockMs < prev.ClockMs),
              "0115 rollover: independent millisecond and complete-unit wrap pairs");
    }
}

static void test_service_stall(u32 version)
{
    RDCV_CLOCK_PROFILE p;
    u32 f, t, wrap_at;
    int admitted;

    start(version == 0x0300 ? RDCV_CLK_SYSTIME : RDCV_CLK_VTD);
    service_profile(&p, version);
    wrap_at = fake_us + p.MinWindowUs + 20000;
    fake_service_rt_offset = 0UL - fake_mod32(wrap_at * 1.193182);
    admitted = service_admit(p);
    CHECK(admitted, "0115 stall fixture: verified qualification");
    if (!admitted) return;
    if (version != 0x0300) {
        while ((s32)(wrap_at - fake_us) > 10050) {
            fake_advance(10000);
            if (rdcv_clock_check_live() != RDCV_OK) break;
        }
        CHECK((s32)(wrap_at - fake_us) > 50 && wrap_at - fake_us <= 10050,
              "0115 stall: verified approach to raw VTD wrap");
        if ((s32)(wrap_at - fake_us) <= 50 || wrap_at - fake_us > 10050) return;
        fake_advance(wrap_at - fake_us - 25);
    }
    f = cpu_save_cli();
    fake_rate_step(3012.0);
    t = fake_us;
    rdcv_udelay(125);
    CHECK(fake_us - t >= 125 && fake_us - t < 155,
          "0115 stall: upper and lower bounds through an IF-off timer wrap");
    fake_rate_step(2988.0);
    t = fake_us;
    rdcv_udelay(125);
    CHECK(fake_us - t >= 125 && fake_us - t < 155,
          "0115 stall: slow endpoint still respects the maximum duration");
    cpu_restore(f);
}

/* Fake reference injection leaves the independent stop/stall source intact. */
static int reference_glitch(void *context, u32 words[2])
{
    s32 shift = *(s32 *)context;
    if (!service_reference(NULL, words)) return 0;
    if (shift < 0 && words[0] < (u32)(0 - shift)) words[1]--;
    if (shift > 0 && words[0] > 0xFFFFFFFFUL - (u32)shift) words[1]++;
    words[0] += (u32)shift;
    return 1;
}

static void test_service_stop_clock(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_ELAPSED a, b;
    u32 t;

    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    if (!service_admit(p)) {
        CHECK(0, "0115 stop clock: admission");
        return;
    }
    fake_advance(120320);
    CHECK(service_read(a) && a.ClockMs >= 120 && a.ClockUnits != 0, "0115 stop clock: established epoch");
    t = fake_us;
    fake_service_continuity = 0;
    rdcv_clock_span_fault();
    fake_advance(2200);
    CHECK(service_read(b) && rdcv_clock_window(0) == RDCV_ERR_CLOCK &&
          b.ClockMs >= a.ClockMs + 2 && b.ClockUnits >= a.ClockUnits &&
          fabs(service_fine(b) - service_fine(a) - (fake_us - t)) < 5 &&
          rdcv_ms() == b.ClockMs && rdcv_fine() == b.ClockFine[0] &&
          rdcv_clock_units() == b.ClockUnits &&
          rdcv_clock_stop_window(p.StopReserveUs - 2225) == RDCV_OK &&
          rdcv_clock_stop_window(p.StopReserveUs - 2200) == RDCV_ERR_CLOCK,
          "0115 stop clock: reserved witness preserves all service values and charges reference error");
    fake_advance(p.StopReserveUs);
    CHECK(!service_read(b) && rdcv_ms() >= a.ClockMs && rdcv_fine() >= a.ClockFine[0],
          "0115 stop clock: expired proof retains the last scalar publication");
}

static void test_service_tsc_order(int jump)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    RDCV_ELAPSED a, b;

    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    if (!service_admit(p)) {
        CHECK(0, "0115 TSC ordering: admission");
        return;
    }
    fake_advance(200);
    CHECK(service_read(a), "0115 TSC ordering: an accepted sample");
    fake_tsc_read_us = 0;
    fake_tsc_base += jump ? 2305843009213693952.0 : -6000.0;
    CHECK(service_read(b) && service_limits(limits) &&
          limits.Status.State == RDCV_CLOCK_CLOSING && limits.Status.Reason == RDCV_CLOCK_RATE &&
          service_fine(b) >= service_fine(a),
          "0115 TSC ordering: reject adjacent backstep and product wrap with stop proof intact");
}

static void test_service_preflight(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    u32 mode, f = 0;
    for (mode = 0; mode < 6; mode++) {
        start(RDCV_CLK_SYSTIME);
        service_profile(&p, 0x0300);
        if (mode == 0) f = cpu_save_cli();
        if (mode == 1) p.CpuLeg = RDCV_CLOCK_CPU_PHYSICAL;
        if (mode == 2) {
            p.CpuLeg = RDCV_CLOCK_CPU_PHYSICAL;
            p.CpuProof = RDCV_CLOCK_CPU_PROOF_PHYSICAL;
            p.CpuModel = RDCV_CLOCK_CPU_PENTIUM_M_D800;
        }
        if (mode == 3) p.Usb4Requested = 1;
        if (mode == 4) p.ManagerFineRate = 1000;
        if (mode == 5) { p.DeviationPpm = 41; p.MeasurementPpm = 19; }
        CHECK(!service_admit(p), "0115 refusal profile: invalid context or configuration refused");
        if (mode == 0) cpu_restore(f);
        CHECK(rdcv_clock_opted_in() && service_limits(limits) &&
              limits.Status.State == RDCV_CLOCK_CLOSED && limits.Status.Reason,
              "0115 refusal profile: refusal survives return to IF-enabled control");
    }
}

static void test_service_anchor_deadline(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    RDCV_ELAPSED sample;

    start(RDCV_CLK_SYSTIME);
    service_profile(&p, 0x0300);
    p.MaxCatchupUs = 25000;
    if (!service_admit(p)) {
        CHECK(0, "0115 anchor deadline: admission");
        return;
    }
    fake_service_flags |= RDCV_CLOCK_WINDOW_DIRTY;
    fake_advance(p.MaxAnchorUs - p.StopReserveUs - 100);
    CHECK(rdcv_clock_check_live() == RDCV_OK && service_read(sample),
          "0115 anchor deadline: dirty phase remains usable before the reserve");
    fake_advance(100);
    CHECK(rdcv_clock_check_live() == RDCV_ERR_CLOCK && service_limits(limits) &&
          limits.Status.Reason == RDCV_CLOCK_PHASE_EXPIRED && service_read(sample),
          "0115 anchor deadline: ordinary dirty service cannot borrow diagnostic allowance");
}

/* Fake any context. Fail the primary reference after the first delay piece. */
static void stall_break_reference(void *context, u32 us)
{
    service_stall(context, us);
    fake_service_continuity = 0;
}

static void test_service_stall_fault(int mode)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    u32 t;
    s32 shift = 0;

    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    p.ContinuityRead = reference_glitch;
    p.Context = &shift;
    if (mode == 4) p.StallPiece = stall_break_reference;
    if (!service_admit(p)) {
        CHECK(0, "0115 stall failure: admission");
        return;
    }
    t = fake_us;
    if (mode == 0) { fake_service_continuity = 0; fake_rate_step(0.0); }
    if (mode == 1) shift = -8;
    if (mode == 2) shift = 0x40000000L;
    if (mode == 3) fake_rate_step(0.0);
    rdcv_udelay(125);
    CHECK(fake_us - t >= 125 && fake_us - t <= 125 + 3 * p.StallOverheadUs &&
          service_limits(limits) && limits.Status.State == RDCV_CLOCK_CLOSING,
          "0115 stall failure: independent source supplies a bounded minimum after clock failure");
}

static void test_service_system_arithmetic(void)
{
    RDCV_CLOCK_PROFILE p;
    EL_SAMPLE a, b;
    start(RDCV_CLK_SYSTIME);
    service_profile(&p, 0x0300);
    memset(&a, 0, sizeof(a));
    memset(&b, 0, sizeof(b));
    p.SystemTimeCarryNum = 1;
    p.SystemTimeCarryDen = 3;
    p.SystemTimeCarryPhase = 1;
    a.ticks.lo = 0xFFFFFFFFUL;
    a.ticks.hi = 1;
    b.ticks.hi = 2;
    a.raw = 0xFFFFFFFFUL;
    b.raw = 1;
    CHECK(el_system_delta(&p, &a, &b),
          "0115 carry phase: nonzero carry remainder across full serviced and raw wrap");
    p.SystemTimeIncrement = 0x80000001UL;
    p.SystemTimeCarryNum = p.SystemTimeCarryPhase = 0;
    b.ticks.lo = 1;
    b.raw = 1;
    CHECK(!el_system_delta(&p, &a, &b),
          "0115 carry phase: two serviced increments cannot wrap into a small accepted delta");
}

static void test_service_reference_bounds(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_ELAPSED start_stamp;
    u32 lower[2], upper[2];
    double t;

    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    p.ReferencePpm = 100;
    p.MinWindowUs = 180000;
    p.MaxUncheckedUs = p.MaxSampleGapUs = 300000;
    if (!service_admit(p)) {
        CHECK(0, "0115 wait accuracy: admission");
        return;
    }
    CHECK(rdcv_clock_stamp(&start_stamp) == RDCV_OK, "0115 wait accuracy: initial stamp");
    t = fake_reference_us() - 1;
    fake_advance(100000);
    CHECK(rdcv_clock_bounds(&start_stamp, lower, upper) == RDCV_OK &&
          lower[1] == 0 && lower[0] <= fake_reference_us() - t - 12 &&
          upper[1] == 0 && upper[0] >= fake_reference_us() - t + 11,
          "0115 wait accuracy: measured interval charges frequency and endpoint error");
}

/* Fake IF-enabled control. Repeated adjacent duplicates cannot renew phase. */
static void test_service_duplicate_vtd(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_ELAPSED a, b;
    RDCV_CLOCK_LIMITS limits;
    u32 i;

    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    if (!service_admit(p)) {
        CHECK(0, "0115 duplicate VTD: admission");
        return;
    }
    CHECK(service_read(a), "0115 duplicate VTD: initial clock");
    fake_rt_manual = 1;
    fake_rt_val = elapsed_anchor.raw;
    for (i = 0; i < 30; i++) {
        fake_advance(4);
        if (rdcv_clock_check_live() != RDCV_OK) break;
        if (i == 0)
            CHECK(service_limits(limits) && limits.Status.State == RDCV_CLOCK_BRIDGING,
                  "0115 duplicate VTD: repeated short samples must bridge from the first duplicate");
    }
    CHECK(i == 30 && service_read(b) && service_limits(limits) &&
          limits.Status.State == RDCV_CLOCK_BRIDGING &&
          service_fine(b) - service_fine(a) >= 120,
          "0115 duplicate VTD: repeated short samples cannot spend anchor skew again");
}

static void test_service_reserve_limit(int catchup)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    RDCV_ELAPSED sample;
    u32 limit, elapsed;

    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    if (catchup) p.MaxCatchupUs = 20000;
    else p.MaxSampleGapUs = 160000;
    limit = (catchup ? p.MaxCatchupUs : p.MaxSampleGapUs) - p.StopReserveUs;
    if (!service_admit(p)) {
        CHECK(0, "0115 stop limit: admission");
        return;
    }
    fake_service_flags |= RDCV_CLOCK_WINDOW_DIRTY;
    if (catchup) CHECK(rdcv_clock_check_live() == RDCV_OK, "0115 stop limit: start bounded catch-up");
    elapsed = fake_us - elapsed_anchor.ref;
    fake_advance(limit - elapsed - 100);
    CHECK(service_read(sample) && rdcv_clock_window(0) == RDCV_OK,
          "0115 stop limit: live immediately before the independent close threshold");
    fake_advance(100);
    CHECK(rdcv_clock_window(0) == RDCV_ERR_CLOCK && service_limits(limits) &&
          limits.Status.Reason == RDCV_CLOCK_PHASE_EXPIRED && service_read(sample),
          "0115 stop limit: sample and catch-up deadlines reserve stop time independently");
}

static void test_service_closed_wrap(void)
{
    RDCV_CLOCK_PROFILE p;
    int proof = 1;

    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    p.Context = &proof;
    p.RecoveryProof = recovery_proof;
    if (!service_admit(p)) {
        CHECK(0, "0115 closed wrap: admission");
        return;
    }
    rdcv_clock_span_fault();
    fake_advance(0x80000000UL);
    fake_advance(0x80000000UL);
    CHECK(!service_admit(p) && rdcv_clock_window(0) == RDCV_ERR_CLOCK,
          "0115 closed wrap: an unseen complete reference wrap cannot alias into a short gap");
}

/* Fake IF-enabled control. Reject a physical proof without a qualified identity. */
static void test_service_physical_identity(void)
{
    RDCV_CLOCK_PROFILE p;
    start(RDCV_CLK_SYSTIME);
    service_profile(&p, 0x0300);
    p.CpuLeg = RDCV_CLOCK_CPU_PHYSICAL;
    p.CpuProof = RDCV_CLOCK_CPU_PROOF_PHYSICAL;
    CHECK(!service_admit(p), "0115 physical identity: caller enum cannot admit an unqualified machine");
}

/* Fake IF-enabled control. Accept continuity across a calibration window. */
static int recovery_pit_proof(void *context, const u32 since[2], const u32 until[2])
{
    (void)context;
    return until[1] == since[1] && until[0] - since[0] < 1400000UL;
}

/* Fake IF-enabled control. Model two measured recovery endpoints with an
   intervening clean calibration and a stop sample newer than the anchor. */
static void test_service_closed_pit(int late)
{
    RDCV_CLOCK_PROFILE p;
    start(RDCV_CLK_SYSTIME);
    service_profile(&p, 0x0300);
    p.RecoveryProof = recovery_pit_proof;
    p.MinWindowUs = 800000;
    p.TransientPpm = 500;
    p.MeasurementPpm = 0;
    p.PitReload = fake_service_reload = 1432;
    if (!service_admit(p)) {
        CHECK(0, "0115 closed PIT: admission");
        return;
    }
    fake_advance(late ? 330000 : 20000);
    rdcv_clock_span_fault();
    CHECK(service_admit(p) == !late,
          "0115 closed PIT: actual anchor span including closed time and calibration must prove uniqueness");
}

/* Fake IF-enabled control. A short plateau near the end of convergence
   is within endpoint uncertainty but cannot certify timer progress. */
static void test_service_vtd_plateau(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    if (!service_admit(p)) {
        CHECK(0, "0115 VTD plateau: admission");
        return;
    }
    fake_service_flags |= RDCV_CLOCK_WINDOW_DIRTY;
    fake_advance(1000);
    CHECK(rdcv_clock_check_live() == RDCV_OK, "0115 VTD plateau: bridge entry");
    fake_service_flags &= ~RDCV_CLOCK_WINDOW_DIRTY;
    fake_advance(1000);
    CHECK(rdcv_clock_check_live() == RDCV_OK, "0115 VTD plateau: convergence entry");
    fake_advance(p.ConvergenceUs - 2);
    CHECK(rdcv_clock_check_live() == RDCV_OK, "0115 VTD plateau: adjacent progress");
    fake_rt_manual = 1;
    fake_rt_val = elapsed_previous.raw;
    fake_advance(4);
    CHECK(rdcv_clock_check_live() == RDCV_OK && service_limits(limits) &&
          limits.Status.State == RDCV_CLOCK_BRIDGING && !elapsed_candidate_valid &&
          !elapsed_window_valid, "0115 VTD plateau: duplicate breaks recovery and rate evidence");
}

/* Fake IF-enabled control. An independent stop source may still have time
   left since fault detection while the original proof is about to expire. */
static void test_service_stop_hard_expiry(int catchup)
{
    RDCV_CLOCK_PROFILE p;
    u32 hard;
    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    p.MaxUncheckedUs = 180000;
    p.MaxCatchupUs = 20000;
    p.MaxSampleGapUs = 240000;
    if (!service_admit(p)) {
        CHECK(0, "0115 hard stop: admission");
        return;
    }
    hard = elapsed_check + p.MaxUncheckedUs;
    if (catchup) {
        fake_service_flags |= RDCV_CLOCK_WINDOW_DIRTY;
        fake_advance(1000);
        CHECK(rdcv_clock_check_live() == RDCV_OK, "0115 hard stop: catch-up begins");
        hard = elapsed_recovery + p.MaxCatchupUs;
    }
    fake_advance(hard - fake_us - 100);
    CHECK(rdcv_clock_window(0) == RDCV_ERR_CLOCK &&
          rdcv_clock_stop_window(50) == RDCV_OK &&
          rdcv_clock_stop_window(150) == RDCV_ERR_CLOCK,
          "0115 hard stop: detection cannot extend the original hard deadline");
}

/* Fake IF-enabled control. Small adjacent offsets pass the local correction
   and rate gates. The epoch phase must still leave the full bridge reserve. */
static void test_service_vtd_drift(int positive)
{
    RDCV_CLOCK_PROFILE p;
    u32 i;
    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    p.AnchorErrorUs = 700;
    p.PresentationErrorUs = 10;
    p.TransientPpm = p.MeasurementPpm = 0;
    if (!service_admit(p)) {
        CHECK(0, "0115 VTD epoch envelope: admission");
        return;
    }
    for (i = 0; i < 880; i++) {
        fake_advance(50000);
        fake_service_rt_offset += positive ? 2UL : 0UL - 2UL;
        if (rdcv_clock_check_live() != RDCV_OK || elapsed_anchor.ref != elapsed_previous.ref)
            break;
    }
    CHECK(i > 810 && i < 880, "0115 VTD epoch envelope: reject slow drift past the local phase allocation");
}

/* Fake IF-enabled control. The stop reserve cannot cover this whole call. */
static void test_service_unreserved_stall(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    u32 before;
    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    if (!service_admit(p)) {
        CHECK(0, "0115 unreserved stall: admission");
        return;
    }
    rdcv_clock_span_fault();
    before = fake_us;
    rdcv_udelay(p.StopReserveUs);
    CHECK(fake_us - before < 50 && service_limits(limits) &&
          limits.Status.State == RDCV_CLOCK_CLOSING,
          "0115 unreserved stall: no pieces after complete reservation fails");
}

static unsigned interrupted_pieces;

/* Fake any context. Inject a continuity failure and an overrun inside the
   first piece so the original hard limit cannot cover the rest of the call. */
static void stall_overrun(void *context, u32 us)
{
    (void)context;
    if (interrupted_pieces++ == 0) {
        fake_advance(10250);
        fake_service_continuity = 0;
    }
    fake_advance(us);
}

/* Fake IF-enabled control. Close after the first piece and reject the
   rest when the independent stop window cannot cover it. */
static void test_service_interrupted_stall(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    p.StallPiece = stall_overrun;
    interrupted_pieces = 0;
    if (!service_admit(p)) {
        CHECK(0, "0115 interrupted stall: admission");
        return;
    }
    fake_advance(p.MaxUncheckedUs - p.StopReserveUs - 350);
    rdcv_udelay(125);
    CHECK(interrupted_pieces == 1 && service_limits(limits) &&
          limits.Status.State == RDCV_CLOCK_CLOSING,
          "0115 interrupted stall: remaining pieces need a valid stop window");
}

/* Fake IF-enabled control. Predict complete units and the carried remainder
   from a single origin across repeated anchor adoption and a raw wrap. */
static void test_service_vtd_rebases(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    RDCV_ELAPSED value;
    double numerator, reference, start_us;
    u32 i, origin, previous, raw, old_anchor;
    int wrapped = 0, anchored = 1, exact = 1, progress = 1;
    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    fake_service_rt_offset = 0UL - fake_mod32((fake_reference_us() +
                                               p.MinWindowUs + 14000) * 1.193182);
    if (!service_admit(p)) {
        CHECK(0, "0115 VTD rebase: admission");
        return;
    }
    start_us = fake_reference_us();
    origin = previous = elapsed_anchor.raw;
    for (i = 0; i < 160; i++) {
        fake_advance(837);
        elapsed_profile.MaxCatchupUs = p.MaxCatchupUs = 120000;
    old_anchor = elapsed_anchor.ref;
        if (rdcv_clock_check_live() != RDCV_OK || !service_limits(limits) ||
            limits.Status.State != RDCV_CLOCK_LIVE || elapsed_anchor.ref == old_anchor) {
            anchored = 0;
            break;
        }
        raw = elapsed_anchor.raw;
        wrapped |= raw < previous;
        previous = raw;
        numerator = (double)(u32)(raw - origin) * 1000000.0;
        exact &= elapsed_position.us.hi == 0 &&
                 elapsed_position.us.lo == (u32)floor(numerator / 1193182.0) &&
                 elapsed_position.frac == (u32)fmod(numerator, 1193182.0);
        reference = fake_reference_us() - start_us;
        if (!service_read(value)) {
            progress = 0;
            break;
        }
        if (floor((reference - 6) * 10 / 1048576.0) ==
            floor((reference + 6) * 10 / 1048576.0))
            progress &= value.ClockUnits == (u32)floor(reference * 10 / 1048576.0);
    }
    CHECK(anchored && wrapped, "0115 VTD rebase: raw wrap adopts a live anchor");
    CHECK(exact && progress && i == 160, "0115 VTD rebase: exact carry and independent complete units");
}

/* Fake IF-enabled control. Reconstruct ordinary 3.0 anchors from one PIT
   epoch using exact cumulative ticks and independently sampled phase. */
static void test_service_pit_rebases(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    RDCV_ELAPSED value;
    double numerator, reference, start_us;
    u32 i, first_phase, first_ticks, previous;
    int exact = 1, anchored = 1, progress = 1;
    start(RDCV_CLK_SYSTIME);
    service_profile(&p, 0x0300);
    if (!service_admit(p)) {
        CHECK(0, "0115 PIT rebase: admission");
        return;
    }
    start_us = fake_reference_us();
    first_ticks = elapsed_anchor.ticks.lo;
    first_phase = elapsed_anchor.evidence.PhaseUs;
    for (i = 0; i < 160; i++) {
        fake_advance(837);
        previous = elapsed_anchor.ref;
        if (rdcv_clock_check_live() != RDCV_OK || !service_limits(limits) ||
            limits.Status.State != RDCV_CLOCK_LIVE || elapsed_anchor.ref == previous) {
            anchored = 0;
            break;
        }
        numerator = (double)(elapsed_anchor.ticks.lo - first_ticks) * p.PitReload * 1000000.0;
        numerator += ((double)elapsed_anchor.evidence.PhaseUs - first_phase) * 1193182.0;
        exact &= elapsed_position.us.hi == 0 &&
                 elapsed_position.us.lo == (u32)floor(numerator / 1193182.0) &&
                 elapsed_position.frac == (u32)fmod(numerator, 1193182.0);
        reference = fake_reference_us() - start_us;
        if (!service_read(value)) {
            progress = 0;
            break;
        }
        if (floor((reference - 6) * 10 / 1048576.0) ==
            floor((reference + 6) * 10 / 1048576.0))
            progress &= value.ClockUnits == (u32)floor(reference * 10 / 1048576.0);
    }
    CHECK(anchored && exact && progress && i == 160,
          "0115 PIT rebase: exact carry and independent complete units");
}

static void test_service_fraction_limits(void)
{
    RDCV_CLOCK_PROFILE p;
    EL_TIME a, b;
    EL_WINDOW window;
    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    a.us = el_words(100, 0);
    a.frac = 0;
    b.us = el_words(110, 0);
    b.frac = 1;
    CHECK(!el_phase_close(a, b, 10) && !el_phase_close(b, a, 10),
          "0115 phase fraction: either signed correction beyond the cap is refused");
    memset(&window, 0, sizeof(window));
    window.duration = window.last.ref = 1000000;
    window.last.tsc = el_words(999010, 0);
    CHECK(!elapsed_rate_valid(&p, &window, 1000, 1),
          "0115 rate rounding: one ppm cannot admit a full tick per millisecond of error");
    window.first.tsc_skew = 1000000;
    CHECK(!elapsed_rate_valid(&p, &window, 1000, 5000),
          "0115 rate rounding: endpoint skew cannot underflow the measurement interval");
}

/* Fake IF-enabled control. Service changes between each bracket endpoint. */
static int timer_crossing(void *context, RDCV_CLOCK_EVIDENCE *sample)
{
    fake_service_generation++;
    return service_evidence(context, sample);
}

static void test_service_sample_bracket(void)
{
    RDCV_CLOCK_PROFILE p;
    EL_SAMPLE sample;
    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    p.Evidence = timer_crossing;
    CHECK(!el_sample(&p, &sample, NULL),
          "0115 timer bracket: a service generation crossing every sample is unproved");
}

/* Build host test entry; each fixture initializes its own interrupt state. */
/* IF-enabled setup; nested begins and ends run with IRQ depth raised. */
static void test_reservation_stack(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    RDCV_RESERVATION r[RDCV_RESERVE_DEPTH + 1];
    u32 i, f;
    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    p.IrqArrivals = p.IrqDepth = RDCV_RESERVE_DEPTH;
    p.Actual[0].IfOffUs = p.Inventory[0].IfOffUs = 100;
    if (!service_admit(p)) {
        CHECK(0, "0115 reservation fixture qualifies");
        return;
    }
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_SYNC, 0, p.CallbackUs + 1, &r[0]) ==
          RDCV_ERR_STATE, "0115 reservation rejects a maximum above CallbackUs");
    CHECK(rdcv_reserve_begin(0, 0, 1, &r[0]) == RDCV_ERR_STATE,
          "0115 reservation rejects an unknown kind");
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_STOP, 0, 1, &r[0]) == RDCV_ERR_CLOCK,
          "0115 reservation refuses STOP while live");
    f = cpu_save_cli();
    service_interrupt_depth = 1;
    CHECK(rdcv_irq_span_begin(p.Inventory[0].Controller, &r[0]) == RDCV_OK,
          "0115 reservation admits an IRQ for the listed controller");
    for (i = 1; i < RDCV_RESERVE_DEPTH; i++)
        CHECK(rdcv_reserve_begin(RDCV_RESERVE_IRQ, p.Inventory[0].Controller,
                                 p.Inventory[0].IfOffUs / 2, &r[i]) == RDCV_OK,
              "0115 reservation pushes nested IRQ");
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_SYNC, 0, 1, &r[i]) == RDCV_ERR_STATE,
          "0115 reservation rejects a ninth entry");
    while (i > 1) rdcv_reserve_end(&r[--i]);
    rdcv_irq_span_end(p.Inventory[0].Controller, &r[0]);
    service_interrupt_depth = 0;
    cpu_restore(f);
    fake_advance(p.IrqLatencyUs + 10);
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_SYNC, 0, 10, &r[0]) == RDCV_OK,
          "0115 reservation can be reused after LIFO ends");
    fake_advance(20);
    rdcv_reserve_end(&r[0]);
    CHECK(service_limits(limits) && limits.SpanOverruns == 1 &&
          limits.Status.State == RDCV_CLOCK_CLOSING,
          "0115 reservation overrun latches and counts a fault");
}

/* IF-enabled setup. The two IRQ entries have no proved service gap. */
static void test_reservation_merge(int masked)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION r;
    u32 f;
    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 merged span fixture qualifies");
        return;
    }
    service_irq0_auto = 0;
    fake_pic_mask = (u8)masked;
    f = cpu_save_cli();
    service_interrupt_depth = 1;
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_IRQ, 1, 300, &r) == RDCV_OK,
          "0115 merged span admits the first IRQ");
    fake_advance(250);
    rdcv_reserve_end(&r);
    service_interrupt_depth = 0;
    cpu_restore(f);
    fake_advance(masked ? 150 : 10);
    f = cpu_save_cli();
    service_interrupt_depth = 1;
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_IRQ, 1, 400, &r) == RDCV_ERR_CLOCK,
          "0115 short or masked service gap does not reset merged span");
    service_interrupt_depth = 0;
    cpu_restore(f);
    fake_pic_mask = 0;
}

/* IF-enabled setup. Only the explicit service word can release this span. */
static void test_irq0_word(u32 then, u32 now, u32 needed, int expected)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION r = {0};
    RDCV_CLOCK_LIMITS limits;
    volatile u32 serviced = then;
    u32 flags;
    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    p.Irq0Advance = needed;
    if (!service_admit(p)) {
        CHECK(0, "0115 IRQ0 word fixture qualifies");
        return;
    }
    CHECK(service_limits(limits) && limits.Irq0Serviced == p.Irq0Serviced &&
          limits.Irq0Advance == needed, "0115 publishes the IRQ0 word and advance");
    elapsed_profile.Irq0Serviced = &serviced;
    flags = cpu_save_cli();
    service_interrupt_depth = 1;
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_IRQ, 1, 300, &r) == RDCV_OK,
          "0115 IRQ0 word begins the first exclusion");
    fake_advance(250);
    rdcv_reserve_end(&r);
    service_interrupt_depth = 0;
    cpu_restore(flags);
    serviced = now;
    fake_pic_mask = 1;
    flags = cpu_save_cli();
    service_interrupt_depth = 1;
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_IRQ, 1, 400, &r) == expected,
          expected == RDCV_OK ? "0115 IRQ0 wrap releases the merged span" :
                                "0115 insufficient IRQ0 advance keeps the merged span");
    if (r.Slot) rdcv_reserve_end(&r);
    service_interrupt_depth = 0;
    cpu_restore(flags);
    fake_pic_mask = 0;
}

/* Fake IRQ0 delivered on the first restore that enables interrupts. */
static void service_irq0_on_restore(void)
{
    if (reservation_depth) return;
    service_irq0_serviced++;
    fake_serve_hook = fake_serve_now;
}

/* IF-enabled setup. An IRQ at restore belongs to the gap after exclusion. */
static void test_irq0_after_end(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION r = {0};
    u32 flags;
    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 IRQ0 restore fixture qualifies");
        return;
    }
    service_irq0_auto = 0;
    service_irq0_serviced = 10;
    service_interrupt_depth = 1;
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_IRQ, 1, 300, &r) == RDCV_OK,
          "0115 IRQ0 restore begins the first exclusion");
    fake_advance(250);
    fake_serve_hook = service_irq0_on_restore;
    rdcv_reserve_end(&r);
    flags = cpu_save_cli();
    /* A short closing edge can leave room for the next IRQ even if
       its retained service word was sampled too late. */
    CHECK(merged_end_seen && merged_serviced == 10 && service_irq0_serviced == 11 &&
          rdcv_reserve_begin(RDCV_RESERVE_IRQ, 1, 400, &r) == RDCV_OK,
          "0115 IRQ0 on flag restore belongs after the exclusion");
    if (r.Slot) rdcv_reserve_end(&r);
    service_interrupt_depth = 0;
    cpu_restore(flags);
}

/* IF-enabled setup, followed by nested IRQ reservations with IF clear. */
static void test_irq0_consumed_once(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION prior = {0}, outer = {0}, inner = {0};
    u32 flags;
    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    p.IrqDepth = 2;
    p.SetIfOffUs = 650;
    p.Actual[0].IfOffUs = p.Inventory[0].IfOffUs = 550;
    if (!service_admit(p)) {
        CHECK(0, "0115 nested IRQ0 fixture qualifies");
        return;
    }
    service_irq0_auto = 0;
    service_irq0_serviced = 10;
    flags = cpu_save_cli();
    service_interrupt_depth = 1;
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_IRQ, 1, 300, &prior) == RDCV_OK,
          "0115 nested IRQ0 fixture begins the prior exclusion");
    fake_advance(250);
    if (prior.Slot) rdcv_reserve_end(&prior);
    service_interrupt_depth = 0;
    cpu_restore(flags);
    service_irq0_serviced++;
    flags = cpu_save_cli();
    service_interrupt_depth = 1;
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_IRQ, 1, 550, &outer) == RDCV_OK,
          "0115 nested IRQ0 fixture uses a new service at the outer entry");
    fake_advance(260);
    service_interrupt_depth = 2;
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_IRQ, 1, 400, &inner) == RDCV_ERR_CLOCK,
          "0115 nested IRQ cannot reuse consumed service to reset the outer span");
    if (inner.Slot) rdcv_reserve_end(&inner);
    service_interrupt_depth = 1;
    if (outer.Slot) rdcv_reserve_end(&outer);
    service_interrupt_depth = 0;
    cpu_restore(flags);
}

/* IF-enabled control. Inject a sample inconsistent with IRQ0 service. */
static int bad_service_word(void *context, RDCV_CLOCK_EVIDENCE *sample)
{
    int valid = service_evidence(context, sample);
    sample->ServicedTicks[0]++;
    return valid;
}

/* IF-enabled control. An inconsistent sample closes a live clock. */
static void test_service_word_mismatch(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 mismatching service word fixture qualifies");
        return;
    }
    elapsed_profile.Evidence = bad_service_word;
    CHECK(rdcv_clock_check_live() == RDCV_ERR_CLOCK && service_limits(limits) &&
          limits.Status.State == RDCV_CLOCK_CLOSING &&
          limits.Status.Reason == RDCV_CLOCK_NO_TIMER_PROOF,
          "0115 mismatching IRQ0 sample latches NO_TIMER_PROOF");
}

/* IF-enabled control. Mandatory IRQ0 and stop inputs are validated. */
static void test_bad_irq0_profile(int mode)
{
    RDCV_CLOCK_PROFILE p;
    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    if (mode == 0) p.Irq0Serviced = NULL;
    if (mode == 1) { p.Irq0Serviced = NULL; p.Irq0Advance = 2; }
    if (mode == 2) p.Irq0Advance = 3;
    if (mode == 3) p.StopSegmentUs = p.CallbackUs - 1;
    CHECK(!service_admit(p), "0115 rejects an invalid IRQ0 or stop segment input");
}

/* IF-enabled control observes service after a prior interrupt-off span. */
static void test_reservation_merge_recovery(int masked)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION r;
    u32 flags;
    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 merged recovery fixture qualifies");
        return;
    }
    flags = cpu_save_cli();
    service_interrupt_depth = 1;
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_IRQ, 1, 300, &r) == RDCV_OK,
          "0115 merged recovery begins the first IRQ");
    fake_advance(250);
    rdcv_reserve_end(&r);
    service_interrupt_depth = 0;
    fake_pic_mask = (u8)masked;
    cpu_restore(flags);
    if (!masked) (void)rdcv_clock_check_live();
    fake_advance(2000);
    if (!masked) (void)rdcv_clock_check_live();
    flags = cpu_save_cli();
    service_interrupt_depth = 1;
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_IRQ, 1, 400, &r) ==
          (masked ? RDCV_ERR_CLOCK : RDCV_OK),
          masked ? "0115 matching masked service gap keeps the merged span" :
                   "0115 verified IRQ0 service releases the merged span");
    if (reservation_depth) rdcv_reserve_end(&r);
    service_interrupt_depth = 0;
    cpu_restore(flags);
    fake_pic_mask = 0;
}

/* IF-enabled entry, then an outer and nested reserved exclusion. */
static void test_reserved_lock(int reserved)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    RDCV_RESERVATION r;
    u32 f, inner;
    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 lock fixture qualifies");
        return;
    }
    if (reserved)
        CHECK(rdcv_reserve_begin(RDCV_RESERVE_SYNC, 0, 1000, &r) == RDCV_OK,
              "0115 lock reservation begins");
    f = rdcv_lock_reserved();
    CHECK(f != RDCV_LOCK_REFUSED && (f & 0x200) && !(cpu_flags() & 0x200),
          "0115 reserved lock always takes exclusion");
    if (f == RDCV_LOCK_REFUSED) return;
    if (reserved) {
        inner = rdcv_lock_reserved();
        CHECK(!(inner & 0x200), "0115 nested reserved lock sees IF clear");
        fake_advance(p.SetLockUs + 2);
        rdcv_unlock_reserved(inner);
        CHECK(!(cpu_flags() & 0x200), "0115 nested unlock keeps exclusion");
    }
    rdcv_unlock_reserved(f);
    if (reserved) rdcv_reserve_end(&r);
    CHECK((cpu_flags() & 0x200) && service_limits(limits) &&
          limits.SpanOverruns == 1 &&
          limits.Status.Reason == (u32)(reserved ? RDCV_CLOCK_PHASE_EXPIRED : RDCV_CLOCK_UNRESERVED),
          "0115 lock exit restores flags and records the applicable fault");
}

static int stall_reference_frozen;
static u32 stall_reference_time;

/* IF-enabled model reference with a forward step that cannot time a piece. */
static int stall_reference_step(void *context, u32 us[2])
{
    service_reference(NULL, us);
    if (fake_tsc_reads > *(u32 *)context) us[0] += 100;
    if (stall_reference_frozen) us[0] = stall_reference_time;
    return 1;
}

/* IF-enabled, then inside a live reservation when the case requires one. */
static void test_reserved_stall(int mode)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    RDCV_RESERVATION r;
    u32 before, reads, timestamp, threshold = 0xFFFFFFFFUL;
    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    p.WitnessSource = p.StallSource = RDCV_SOURCE_TSC;
    p.StopRead = NULL;
    p.StallPiece = NULL;
    p.TscReadUs = 1;
    p.Context = &threshold;
    p.ContinuityRead = stall_reference_step;
    stall_reference_frozen = 0;
    if (!service_admit(p)) {
        CHECK(0, "0115 stall fixture qualifies");
        return;
    }
    if (mode)
        CHECK(rdcv_reserve_begin(RDCV_RESERVE_SYNC, 0, mode == 1 ? 40 : 300, &r) ==
              RDCV_OK, "0115 stall reservation begins");
    before = fake_us;
    reads = fake_tsc_reads;
    timestamp = fake_stall_spin_reads;
    if (mode < 2) rdcv_contain_new_generation();
    if (mode == 3) threshold = reads + 10;
    if (mode == 4) {
        stall_reference_frozen = 1;
        stall_reference_time = before;
    }
    rdcv_stall_reserved(75);
    if (mode < 2)
        CHECK(service_limits(limits) && limits.Status.Reason == RDCV_CLOCK_UNRESERVED &&
              fake_tsc_reads - reads < 10 && fake_stall_spin_reads == timestamp &&
              (contain_verified | contain_gone) == 1,
              "0115 stall refuses before its first piece");
    else
        CHECK(fake_us - before >= 75 && fake_us - before <= 105 &&
              service_limits(limits) &&
              limits.Status.Reason == (u32)(mode >= 3 ? RDCV_CLOCK_STALL_SOURCE : 0),
              "0115 stall finishes on TSC with source attribution");
    if (mode) rdcv_reserve_end(&r);
}

static u32 witness_illegal, witness_requests, witness_delay, witness_backstep;

/* IF enabled, no helper lock or VPICD depth. */
static int witness_reference(void *context, u32 words[2])
{
    witness_requests++;
    if (!(cpu_flags() & 0x200) || service_interrupt_depth || reserved_lock_depth)
        witness_illegal++;
    if (witness_delay) fake_advance(witness_delay);
    if (!service_reference(context, words)) return 0;
    words[0] -= witness_backstep;
    return 1;
}

/* Pure comparison on qualified pairs. The earlier projection must retain
   the reference rate margin in addition to both endpoints' uncertainty. */
static void test_primary_pair_reference_margin(void)
{
    RDCV_CLOCK_PROFILE p = {0};
    EL_PAIR earlier, later;
    p.ReferencePpm = 100;
    earlier.tsc = earlier.tsc_end = earlier.reference = el_words(0, 0);
    earlier.uncertainty = later.uncertainty = 1;
    later.tsc = later.tsc_end = el_words(100000, 0);
    later.reference = el_words(100010, 0);
    CHECK(el_primary_agrees(&p, &later, &earlier, 1000, 1000, 120000),
          "0115 primary comparison retains reference drift over the span");
    later.reference = el_words(100014, 0);
    CHECK(!el_primary_agrees(&p, &later, &earlier, 1000, 1000, 120000),
          "0115 primary comparison rejects beyond the widened projection");
}

/* IF-enabled control. This fixture selects both TSC roles. */
static void witness_profile(RDCV_CLOCK_PROFILE *profile)
{
    service_profile(profile, 0x030A);
    profile->WitnessSource = profile->StallSource = RDCV_SOURCE_TSC;
    profile->ContinuityRead = witness_reference;
    profile->StopRead = NULL;
    profile->StallPiece = NULL;
    profile->TscReadUs = 1;
    witness_illegal = witness_requests = witness_delay = witness_backstep = 0;
    fake_clock_hypervisor = 1;
    fake_clock_hyper_max = 0x40000000UL;
    fake_clock_hyper_reads = 0;
    fake_clock_overlap = fake_clock_distinct_period = 0;
}

/* IF-enabled VPICD dispatch. Nested admission uses the retained begin
   edge, and the outer reservation still measures its full elapsed time. */
static void test_irq_with_if_enabled(int proved, int overrun)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION outer = {0}, inner = {0};
    u32 flags, begin_revision, end_revision;
    int result;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.IrqArrivals = p.IrqDepth = 2;
    if (!service_admit(p)) {
        CHECK(0, "0115 IF-enabled IRQ fixture qualifies");
        return;
    }
    service_irq0_auto = 0;
    fake_pic_mask = 1;
    service_interrupt_depth = 1;
    begin_revision = merged_revision;
    result = rdcv_irq_span_begin(1, &outer);
    CHECK(result == RDCV_OK && outer.Slot && (cpu_flags() & 0x200),
          "0115 outer IRQ returns with IF enabled");
    if (result != RDCV_OK) return;
    CHECK(!merged_active && merged_end_seen && merged_revision != begin_revision,
          "0115 outer IRQ retains its begin edge before restoring IF");

    fake_advance(330);
    if (proved) service_irq0_serviced++;
    flags = cpu_save_cli();
    service_interrupt_depth = 2;
    result = rdcv_reserve_begin(RDCV_RESERVE_IRQ, 1, 300, &inner);
    if (proved)
        CHECK(result == RDCV_OK && inner.Slot && !rdcv_clock_closing(),
              "0115 nested IRQ admits after service inside an IF-enabled IRQ");
    else
        CHECK(result == RDCV_ERR_CLOCK && !inner.Slot && !rdcv_clock_closing(),
              "0115 nested IRQ refuses without service inside an IF-enabled IRQ");
    if (inner.Slot) rdcv_reserve_end(&inner);
    service_interrupt_depth = 1;
    cpu_restore(flags);

    if (overrun) fake_advance(200);
    end_revision = merged_revision;
    rdcv_irq_span_end(1, &outer);
    CHECK(!outer.Slot && !merged_active && merged_revision != end_revision &&
          (cpu_flags() & 0x200),
          "0115 outer IRQ retains its separate end edge and pops the reservation");
    CHECK(elapsed_span_overruns == (u32)overrun && rdcv_clock_closing() == overrun,
          "0115 IF-enabled IRQ enforces its whole reservation ceiling");
    service_interrupt_depth = 0;
    fake_pic_mask = 0;
}

/* IF-enabled IRQ begin, then an invalid IF-clear end. */
static void test_irq_split_end_if_clear(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION r = {0};
    u32 flags;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 split IRQ end fixture qualifies");
        return;
    }
    service_interrupt_depth = 1;
    CHECK(rdcv_irq_span_begin(1, &r) == RDCV_OK && r.Slot,
          "0115 split IRQ begin succeeds with IF set");
    if (!r.Slot) return;
    flags = cpu_save_cli();
    rdcv_irq_span_end(1, &r);
    CHECK(elapsed_span_overruns == 1 && rdcv_clock_closing() &&
          !r.Slot && !irq_reservation_depth && !(cpu_flags() & 0x200),
          "0115 split IRQ end with IF clear latches a span fault");
    cpu_restore(flags);
    service_interrupt_depth = 0;
}

/* IF-enabled synchronous entry with consecutive stalls above SetIfOffUs. */
static void test_live_stall_chain(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION r = {0};
    u32 i, before;
    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    p.CallbackUs = 1700;
    p.IrqLatencyUs = 10;
    if (!service_admit(p) ||
        rdcv_reserve_begin(RDCV_RESERVE_SYNC, 1, 1500, &r) != RDCV_OK) {
        CHECK(0, "0115 live stall chain fixture admits its reservation");
        return;
    }
    before = fake_us;
    for (i = 0; i < 12; i++) rdcv_stall_reserved(100);
    rdcv_reserve_end(&r);
    CHECK(fake_us - before >= 1200 && !elapsed_span_overruns && !rdcv_clock_closing(),
          "0115 live stall chain completes without a span fault");
}

/* IF-enabled synchronous stall with a nearly full span already open. */
static void test_live_stall_wait_count(int short_budget)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION r = {0};
    u32 f, before, opportunity;
    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    service_tsc_select(&p);
    p.CallbackUs = 2400;
    p.StopSegmentUs = 2600;
    p.DosStopCapUs = 3000;
    if (!service_admit(p) ||
        rdcv_reserve_begin(RDCV_RESERVE_SYNC, 1, short_budget ? 2200 : 2400, &r) != RDCV_OK) {
        CHECK(0, "0115 nineteen-piece stall fixture qualifies and reserves");
        return;
    }
    service_irq0_auto = 0;
    f = cpu_save_cli();
    CHECK(rdcv_clock_exclusion_try_begin(580) == RDCV_OK,
          "0115 nineteen-piece stall opens the inherited span");
    fake_advance(555);
    rdcv_clock_exclusion_end();
    cpu_restore(f);
    fake_cli_step_us = fake_restore_step_us = 2;
    before = fake_us;
    opportunity = merged_opportunity;
    rdcv_stall_reserved(950);
    fake_cli_step_us = fake_restore_step_us = 0;
    rdcv_reserve_end(&r);
    if (short_budget) {
        CHECK(fake_us - before < 950 && elapsed_limits.Status.Reason == RDCV_CLOCK_UNRESERVED,
              "0115 nineteen-piece stall refuses a reservation sized for only two waits");
        return;
    }
    CHECK(p.SetIfOffUs == 600 && el_stall_maximum(&p, 50, elapsed_limits.SlowRateNum[0],
                                                elapsed_limits.FastRateNum[0]) == 61 &&
          el_stall_waits(&p, 19, 61) == 4 &&
          fake_us - before >= 950 && merged_opportunity - opportunity == 3 &&
          !elapsed_span_overruns && !rdcv_clock_closing(),
          "0115 nineteen-piece stall completes with three waits and no span fault");
}

/* IF-enabled qualification on either side of the outer lock ceiling. */
static void test_lock_hold_inventory(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    u32 service;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.Inventory[0].LockUs = p.Actual[0].LockUs = p.SetLockUs - p.BoundaryUs;
    CHECK(el_profile_limits(&p, &limits, &service, NULL) == 0,
          "0115 qualification accepts the lock hold ceiling");
    p.Inventory[0].LockUs++;
    p.Actual[0].LockUs++;
    CHECK(el_profile_limits(&p, &limits, &service, NULL) == RDCV_CLOCK_BAD_INVENTORY,
          "0115 qualification rejects a lock above the hold ceiling");
}

/* IF-enabled control. Polling a primary sample does not renew phase. */
static void test_witness_phase_age(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    RDCV_ELAPSED sample;
    u32 age, anchor;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.MaxSampleGapUs = 180000;
    p.MaxUncheckedUs = 600000;
    if (!service_admit(p) || !service_limits(limits)) {
        CHECK(0, "0115 bridge age fixture qualifies");
        return;
    }
    anchor = elapsed_anchor.ref;
    fake_rate_step((double)limits.FastRateNum[0] / limits.RateDen);
    for (age = 1000; age < p.MaxSampleGapUs - 2000; age += 1000) {
        fake_advance(anchor + age - (u32)fake_reference_us());
        rdcv_clock_callout();
        if (rdcv_elapsed_read(&sample) != RDCV_OK) break;
    }
    CHECK(age >= p.MaxSampleGapUs - 2000 && elapsed_anchor.ref == anchor,
          "0115 long bridge reaches its charged live phase edge without renewal");
    fake_advance(4000);
    rdcv_clock_callout();
    (void)rdcv_elapsed_read(&sample);
    CHECK(service_limits(limits) && limits.Status.State == RDCV_CLOCK_CLOSING &&
          limits.Status.Reason == RDCV_CLOCK_PHASE_EXPIRED,
          "0115 polling and callouts cannot extend phase past its live edge");
    CHECK(rdcv_clock_stop_window(100) == RDCV_OK,
          "0115 long phase bridge retains its stop reserve");
    fake_advance(p.StopReserveUs);
    CHECK(rdcv_clock_stop_window(0) == RDCV_ERR_CLOCK,
          "0115 stop cannot extend the original phase hard expiry");
}

/* IF-enabled live verification, then primary failure without a scalar poll. */
static void test_verified_witness_endpoint(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_ELAPSED sample;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 verified witness endpoint fixture qualifies");
        return;
    }
    witness_delay = 1;
    fake_advance(4000);
    CHECK(rdcv_clock_check_live() == RDCV_OK,
          "0115 live check validates a bracketed primary endpoint");
    fake_service_continuity = 0;
    CHECK(rdcv_clock_stamp(&sample) == RDCV_ERR_CLOCK &&
          elapsed_pair.reference.lo == elapsed_previous.ref &&
          elapsed_pair.reference.hi == elapsed_previous.ref_hi &&
          elapsed_pair.uncertainty >= witness_delay + p.ReferenceErrorUs,
          "0115 primary loss retains the just-verified bracketed endpoint");
}

/* IF-enabled qualification. The exact nominal period lies above 999 us. */
static void test_fractional_if_off(void)
{
    RDCV_CLOCK_PROFILE p;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.SetIfOffUs = 999 - p.IrqLatencyUs;
    CHECK(service_admit(p), "0115 accepts IF-off plus latency below the exact fractional period");
}

/* IF-off clock reads followed by a qualified primary backstep. */
static void test_tsc_snapshot_hold_and_backstep(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    RDCV_ELAPSED a, b, stamp;
    u32 f;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p) || rdcv_elapsed_read(&a) != RDCV_OK) {
        CHECK(0, "0115 qualified scalar hold fixture starts at a verified pair");
        return;
    }
    f = cpu_save_cli();
    fake_advance(2540);
    CHECK(rdcv_elapsed_read(&b) == RDCV_OK &&
          b.ClockFine[0] - a.ClockFine[0] >= 2520 &&
          b.ClockFine[0] - a.ClockFine[0] <= 2560,
          "0115 qualified ClockFine progresses through an IF-off hold");
    cpu_restore(f);
    fake_tsc_read_us = 0;
    CHECK(rdcv_clock_stamp(&stamp) == RDCV_OK,
          "0115 qualified backstep starts at a current primary pair");
    witness_backstep = 1;
    CHECK(rdcv_clock_stamp(&stamp) == RDCV_ERR_CLOCK &&
          service_limits(limits) && limits.Status.Reason == RDCV_CLOCK_NO_CONTINUITY,
          "0115 qualified snapshot refuses a primary backstep");
}

/* Control setup, followed by snapshots in interrupt and lock contexts. */
static void test_tsc_witness(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    RDCV_ELAPSED stamp, sample, adjacent;
    RDCV_RESERVATION r;
    u32 f, low[2], high[2], requests, before;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 TSC witness without callbacks qualifies");
        return;
    }
    CHECK(rdcv_clock_stamp(&stamp) == RDCV_OK, "0115 witness captures a live interval stamp");
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_SYNC, 0, 100, &r) == RDCV_OK,
          "0115 witness reserves the test lock");
    f = rdcv_lock_reserved();
    service_interrupt_depth = 1;
    requests = witness_requests;
    CHECK(rdcv_clock_stamp(&adjacent) == RDCV_OK &&
          rdcv_clock_bounds(&adjacent, low, high) == RDCV_OK &&
          low[0] == 0 && low[1] == 0,
          "0115 interval no wider than endpoint uncertainty has zero lower bound");
    fake_advance(15);
    CHECK(rdcv_clock_bounds(&stamp, low, high) == RDCV_OK &&
          low[1] == 0 && high[1] == 0 && low[0] <= 20 && high[0] >= 15 &&
          high[0] > low[0] && witness_requests == requests,
          "0115 witness interval uses fast lower and slow upper bounds without VTD");
    service_interrupt_depth = 0;
    rdcv_unlock_reserved(f);
    rdcv_reserve_end(&r);
    CHECK(rdcv_clock_stamp(&stamp) == RDCV_OK, "0115 witness stamps the comparison interval");
    fake_advance(5000);
    CHECK(rdcv_clock_bounds(&stamp, low, high) == RDCV_OK &&
          low[0] < 5000 && high[0] > 5000,
          "0115 witness fast lower and slow upper straddle reference elapsed");
    before = elapsed_origin.lo;
    fake_service_continuity = 0;
    (void)rdcv_elapsed_read(&sample);
    fake_advance(300);
    CHECK(rdcv_elapsed_read(&sample) == RDCV_OK &&
          sample.ClockFine[1] == 0 && sample.ClockFine[0] <= fake_us - before &&
          sample.ClockFine[0] + 100 >= fake_us - before,
          "0115 published handover position follows elapsed time in the retained epoch");
    CHECK(service_limits(limits) && limits.Status.State == RDCV_CLOCK_CLOSING &&
          limits.Status.Reason == RDCV_CLOCK_NO_CONTINUITY && !witness_illegal,
          "0115 witness hands over after primary loss in legal context");
    fake_advance(p.StopReserveUs + 1000);
    CHECK(rdcv_clock_stop_stamp(&stamp) == RDCV_OK &&
          rdcv_clock_stop_window(1000) == RDCV_OK,
          "0115 witness stop runs to original hard expiry");
    fake_advance(p.MaxUncheckedUs);
    CHECK(rdcv_clock_stop_stamp(&stamp) == RDCV_ERR_CLOCK &&
          rdcv_clock_stop_bounds(&stamp, low, high) == RDCV_ERR_CLOCK &&
          rdcv_clock_stop_window(0) == RDCV_ERR_CLOCK,
          "0115 witness refuses beyond original hard expiry");
}

/* IF enabled. A skewed reference bracket must fail after three attempts. */
static void test_tsc_witness_skew(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_ELAPSED sample;
    u32 requests;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 skew fixture qualifies");
        return;
    }
    requests = witness_requests;
    witness_delay = p.AnchorErrorUs + 1;
    CHECK(rdcv_clock_stamp(&sample) == RDCV_ERR_CLOCK &&
          witness_requests == requests + 3,
          "0115 witness retries an overwide pair at most three times");
}

/* IF-enabled control. Double providers and the witnessless 3.0 leg refuse. */
static void test_tsc_witness_refusal(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.StopRead = service_stop_reference;
    CHECK(!service_admit(p), "0115 witness rejects a second provider");
    start(RDCV_CLK_SYSTIME);
    service_profile(&p, 0x0300);
    p.WitnessSource = p.StallSource = RDCV_SOURCE_NONE;
    p.StopRead = NULL;
    p.StallPiece = NULL;
    CHECK(!service_admit(p) && service_limits(limits) &&
          limits.Status.Reason == RDCV_CLOCK_NO_WITNESS,
          "0115 witnessless Windows 3.0 closes with NO_WITNESS");
}

static u32 fence_generation, fence_nested;

/* Interrupt with no contract lock, injected between saved-flags sections. */
static void fence_interrupt(void)
{
    if (fake_cfc_outs == 1 && !fence_nested) {
        fence_nested++;
        (void)rdcv_contain(fence_generation, NULL);
    }
}

/* IF enabled before admission. Add two modeled PCI functions and a missing one. */
static void fence_profile(RDCV_CLOCK_PROFILE *p)
{
    u32 i;
    service_profile(p, 0x030A);
    p->InventoryCount = p->ActualCount = 3;
    fake_nfn = 3;
    for (i = 0; i < fake_nfn; i++) {
        fake_fn[i].bus = 2;
        fake_fn[i].dev = i + 4;
        fake_fn[i].fn = 1;
        memset(fake_fn[i].cfg, 0, sizeof(fake_fn[i].cfg));
        fake_fn[i].cfg[0] = 0x12348086UL;
        fake_fn[i].cfg[1] = 0xDEAD0007UL;
        fake_fn[i].cfg[2] = 0x0C030001UL;
        p->Inventory[i] = p->Inventory[0];
        p->Inventory[i].Controller = i + 1;
        p->Inventory[i].PciAddress = 0x200 + (i + 4) * 8 + 1;
        p->Actual[i] = p->Inventory[i];
    }
}

/* Any context. Count the modeled VMM, VPICD and logging callouts. */
static u32 fence_callouts(void)
{
    return fake_vpicd_calls + fake_rt_reads + fake_sys_reads + fake_version_calls +
           fake_page_allocs + fake_page_frees + fake_maps + fake_sets +
           fake_cancel_t + fake_schedules + fake_cancel_e + c_calls +
           fake_e9_len + fake_com_len;
}

/* IF-enabled qualification, followed by a fence that may be interrupted. */
static void test_pci_fence(int mode)
{
    RDCV_CLOCK_PROFILE p;
    u32 verified = 0, unverified = 0, writes, addresses, callouts;
    start(RDCV_CLK_VTD);
    fence_profile(&p);
    if (mode >= 2) {
        if (mode == 2) {
            p.Inventory[1].PciAddress = p.Inventory[0].PciAddress;
            p.Actual[1] = p.Inventory[1];
        } else {
            fake_fn[1].cfg[3] = 0x00010000UL;
        }
        CHECK(!service_admit(p), "0115 fence rejects duplicate address or non-type-0 header");
        return;
    }
    if (!service_admit(p)) {
        CHECK(0, "0115 fence fixture qualifies");
        return;
    }
    rdcv_contain_new_generation();
    fence_generation = rdcv_contain_generation();
    fake_cf8 = 0x80080008UL;
    fake_w1c_status = 1;
    fake_nfn = 2;
    fake_cfc_outs = fake_cfg_if_on = 0;
    addresses = fake_cf8_outs;
    callouts = fence_callouts();
    CHECK(fence_generation && rdcv_contain(fence_generation + 1, &unverified) == RDCV_ERR_STATE &&
          fake_cf8_outs == addresses, "0115 fence refuses stale generation without port access");
    if (mode) fake_cfg_readonly = 1;
    else {
        fence_nested = 0;
        fake_irq_hook = fence_interrupt;
    }
    CHECK(rdcv_contain(fence_generation, &unverified) == (mode ? RDCV_ERR_FENCE : RDCV_OK) &&
          unverified == (mode ? 3UL : 0) && fake_cf8 == 0x80080008UL &&
          fake_cfg_if_on == 0, "0115 fence preserves CF8 and reports the unverified mask");
    fake_irq_hook = NULL;
    CHECK(mode || (fence_nested == 1 && fake_cfc_outs == 2),
          "0115 nested fence writes each controller once");
    CHECK(rdcv_contain_status(fence_generation, &verified, &unverified) == RDCV_OK &&
          verified == (mode ? 0UL : 3UL) && unverified == (mode ? 3UL : 0),
          "0115 fence reports verified, unverified and gone separately");
    writes = fake_cfc_outs;
    fake_cfg_readonly = 0;
    CHECK(rdcv_contain(fence_generation, &unverified) == RDCV_OK &&
          unverified == 0 && fake_cfc_outs == writes + (mode ? 2 : 0) &&
          fake_fn[0].cfg[1] == 0xDEAD0003UL && fake_fn[1].cfg[1] == 0xDEAD0003UL,
          "0115 fence preserves status and retries only unverified functions");
    CHECK(fence_callouts() == callouts, "0115 fence calls no VMM, VPICD or log service");
}

/* IF-enabled fixture around an infallible lock invoked without reservation. */
static void test_pci_fence_host_defect(void)
{
    RDCV_CLOCK_PROFILE p;
    u32 flags, writes;
    start(RDCV_CLK_VTD);
    fence_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 host defect fence fixture qualifies");
        return;
    }
    rdcv_contain_new_generation();
    writes = fake_cfc_outs;
    rdcv_stall_reserved(10);
    CHECK(fake_cfc_outs == writes + 3, "0115 unreserved stall fences before returning");
    flags = rdcv_lock_reserved();
    CHECK(!(cpu_flags() & 0x200) && fake_cfc_outs == writes + 3,
          "0115 unreserved lock takes exclusion and fences idempotently");
    rdcv_unlock_reserved(flags);
}

/* IF-enabled control. The fake has a recorded CPUID for its own rates. */
static void test_clock_binding(int mode)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (mode == 1) fake_clock_hypervisor = 0;
    if (mode == 2) fake_tsc_per_us = 4500.0;
    if (mode == 3) p.PitReload = fake_service_reload = 1200;
    if (mode == 4) fake_clock_overlap = 1;
    if (mode == 8) fake_clock_distinct_period = 1;
    if (mode == 5) fake_clock_hyper_max = 0;
    if (mode == 6) fake_service_reload = 1200;
    if (mode == 7) {
        fake_service_reload = 1194;
        p.ReferencePpm = 1000;
        p.MeasurementPpm = 1400;
        p.TransientPpm = 1000;
    }
    if (mode == 0) {
        p.CpuLeg = 0;
        p.CpuProof = 0;
        p.CpuModel = 0xFFFFFFFFUL;
        p.Configuration = 0;
        CHECK(service_admit(p) && fake_clock_hyper_reads,
              "0115 binding ignores caller CPU identity and configuration");
    } else if (mode == 8) {
        CHECK(service_admit(p), "0115 measured period distinguishes overlapping leg rates");
    } else {
        CHECK(!service_admit(p) && service_limits(limits) &&
              limits.Status.Reason == RDCV_CLOCK_BAD_CONFIGURATION,
              "0115 binding refuses physical, wrong rate/period, duplicate or malformed leg");
        if (mode == 1)
            CHECK(!fake_clock_hyper_reads,
                  "0115 binding never reads hypervisor leaf without its feature bit");
    }
    fake_clock_hypervisor = 1;
    fake_clock_overlap = fake_clock_distinct_period = 0;
}

/* IF-enabled control. Raw TSC wraps with live endpoints on both sides. */
static void test_tsc_witness_wrap(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_ELAPSED stamp;
    u32 low[2], high[2];
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    fake_tsc_base = -fake_reference_us() * fake_tsc_per_us;
    fake_tsc_offset_hi = 0xFFFFFFFFUL;
    fake_tsc_offset_lo = 0xFFFFFFFFUL - 450000000UL;
    CHECK(service_admit(p) && rdcv_clock_stamp(&stamp) == RDCV_OK &&
          stamp.ClockFine[1] == 0xFFFFFFFFUL,
          "0115 TSC rollover fixture stamps before wrap");
    fake_advance(60000);
    CHECK(rdcv_clock_bounds(&stamp, low, high) == RDCV_OK &&
          low[1] == 0 && high[1] == 0 && low[0] <= 60000 && high[0] >= 60000,
          "0115 witness proves a bounded interval across full TSC rollover");
    fake_tsc_offset_hi = fake_tsc_offset_lo = 0;
    fake_tsc_base = 0;
}

static u32 paired_recovery_endpoint, paired_recovery_expected, paired_recovery_until;

/* IF-enabled recovery control, with no lock or VPICD depth. */
static int paired_recovery(void *context, const u32 since[2], const u32 until[2])
{
    (void)context;
    if (until[0] > since[0]) {
        paired_recovery_endpoint = since[0];
        paired_recovery_until = until[0];
    }
    return 1;
}

/* IF-enabled qualification with an interval covered by the paired witness. */
static void test_paired_recovery_endpoint(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_ELAPSED sample;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.RecoveryProof = paired_recovery;
    CHECK(service_admit(p) && rdcv_clock_stamp(&sample) == RDCV_OK,
          "0115 paired recovery has a live primary endpoint");
    paired_recovery_expected = elapsed_pair.reference.lo;
    paired_recovery_endpoint = 0;
    fake_advance(3000);
    fake_service_continuity = 0;
    CHECK(rdcv_clock_stamp(&sample) == RDCV_ERR_CLOCK,
          "0115 paired recovery loses primary after the endpoint");
    fake_advance(800);
    CHECK(rdcv_clock_stop_stamp(&sample) == RDCV_OK,
          "0115 paired recovery retains a witness ahead of the endpoint");
    fake_service_continuity = 1;
    CHECK(el_qualify(&p, 1) == RDCV_OK,
          "0115 diagnostic recovery succeeds with the retained epoch");
    CHECK(paired_recovery_until == elapsed_pair.reference.lo,
          "0115 recovery proof ends at the installed primary endpoint");
    CHECK(paired_recovery_endpoint == paired_recovery_expected,
          "0115 recovery proof starts from the retained pair's primary endpoint");
}

/* IF-enabled primary. Step only after the calibration endpoint. */
static int stepped_qualification_pair(void *context, u32 words[2])
{
    int result = witness_reference(context, words);
    /* Qualification checks PCI identity between calibration and pairing. */
    if (fake_cf8_outs) words[0] += 100;
    return result;
}

/* IF-enabled qualification. The first pair must agree with the calibration. */
static void test_calibration_pair_step(void)
{
    RDCV_CLOCK_PROFILE p;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 calibration endpoint fixture qualifies");
        return;
    }
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    fake_cf8_outs = 0;
    p.ContinuityRead = stepped_qualification_pair;
    CHECK(!service_admit(p), "0115 qualification refuses a primary step after calibration");
}

static u32 handoff_calls, handoff_generation, handoff_reason, handoff_flags;
static u32 handoff_fence_writes;

/* Any IF, InterruptDepth or lock state. Capture the state visible to DOS. */
static void capture_handoff(u32 generation, u32 reason)
{
    handoff_calls++;
    handoff_generation = generation;
    handoff_reason = reason;
    handoff_flags = cpu_flags();
    handoff_fence_writes = fake_cfc_outs;
}

/* IF-enabled control. Refusal cases leave opt-in clear for bad host tables. */
static void test_clock_handoff_admission(int mode)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    int result;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (mode == 0) th.host_size--;
    if (mode == 1) th.stop_request = NULL;
    if (mode == 2)
        p.StopReserveUs = th.period_ms * 1000 + p.TimeoutLateUs +
                          p.CallbackUs + p.BoundaryUs + p.StopRequestUs + p.DosStopCapUs - 1;
    if (mode == 3) {
        p.AnchorErrorUs = 50;
        p.PresentationErrorUs = 5000;
        p.MaxSampleGapUs = 360000;
    }
    result = rdcv_clock_qualify(&p);
    if (mode < 2)
        CHECK(result == RDCV_ERR_STATE && !rdcv_clock_opted_in(),
              "0115 handoff refuses size or NULL hook before opt-in");
    else if (mode < 4)
        CHECK(result == RDCV_ERR_CLOCK, "0115 handoff refuses undersized reserve or phase envelope");
    else
        CHECK(result == RDCV_OK && service_limits(limits) &&
              limits.DetectUs == th.period_ms * 1000 + p.TimeoutLateUs &&
              limits.HandoffUs == p.CallbackUs + p.BoundaryUs + p.StopRequestUs &&
              limits.ProofFixedUs == 2 * p.TscReadUs + 1 &&
              limits.DispatchUs == p.DispatchUs && limits.ContainUs == p.ContainUs,
              "0115 handoff publishes admission and deadline limits");
}

/* IF-enabled control, then a counted outer entry with a nested fault. */
static void test_clock_handoff(int mode)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    u32 writes, verified, unverified, prior_unverified = 0, generation;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (mode != 0) {
        fence_profile(&p);
        service_tsc_select(&p);
    }
    th.stop_request = capture_handoff;
    if (!service_admit(p)) {
        CHECK(0, "0115 handoff fixture qualifies");
        return;
    }
    rdcv_contain_new_generation();
    handoff_calls = 0;
    writes = fake_cfc_outs;
    generation = rdcv_contain_generation();
    if (mode == 2) {
        CHECK(rdcv_clock_normal_close(0) == RDCV_OK, "0115 normal exit claims handoff");
        CHECK(service_limits(limits), "0115 claimed stop has limits");
        fake_advance(elapsed_service - p.DosStopCapUs / 2);
        CHECK(rdcv_clock_stop_window(0) == RDCV_OK &&
              rdcv_clock_stop_window(limits.HandoffUs + p.DosStopCapUs) == RDCV_ERR_CLOCK,
              "0115 claimed stop has short but unexpired room");
        CHECK(rdcv_contain_status(generation, &verified, &unverified) == RDCV_OK &&
              !verified && fake_cfc_outs == writes,
              "0115 claimed stop starts unfenced");
        prior_unverified = unverified;
    }
    rdcv_clock_entry_begin();
    if (mode == 1) fake_advance(p.MaxUncheckedUs + 1);
    rdcv_clock_span_fault();
    CHECK(handoff_calls == 0, "0115 nested helper defers handoff to outer exit");
    rdcv_clock_entry_end();
    if (mode != 2)
        CHECK(handoff_calls == 1 && handoff_generation == rdcv_contain_generation() &&
              handoff_reason == RDCV_CLOCK_PHASE_EXPIRED && (handoff_flags & 0x200),
              "0115 handoff occurs once with generation and restored flags");
    if (mode == 1)
        CHECK(handoff_fence_writes == writes + 3,
              "0115 late fault fences before stop request");
    if (mode == 2)
        CHECK(rdcv_contain_status(generation, &verified, &unverified) == RDCV_OK &&
              !verified && unverified == prior_unverified && fake_cfc_outs == writes,
              "0115 later fault leaves the claimed stop fence untouched");
    rdcv_clock_fault(RDCV_CLOCK_STALL_SOURCE);
    CHECK(handoff_calls == (u32)(mode != 2) && service_limits(limits) &&
          limits.HandoffReason == RDCV_CLOCK_STALL_SOURCE,
          "0115 later fault updates reason without repeating handoff");
}

/* IF-enabled control. A retained witness cannot renew an expired lifetime. */
static void test_reference_epoch_wrap(void)
{
    RDCV_CLOCK_PROFILE p;
    EL_WORDS expired;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 reference wrap fixture qualifies");
        return;
    }
    expired = el_add(elapsed_pair.reference, el_words(5, 1));
    CHECK(el_hard_reason(expired, 0) != 0,
          "0115 hard gate refuses an age beyond the reference low-word wrap");
}

/* IF-enabled control. PCI configuration is read before fence authorization. */
static void test_zero_address_header(int mismatch)
{
    RDCV_CLOCK_PROFILE p;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    fake_nfn = 1;
    fake_fn[0].bus = fake_fn[0].dev = fake_fn[0].fn = 0;
    fake_fn[0].cfg[0] = 0x12348086UL;
    fake_fn[0].cfg[2] = 0x0C030001UL;
    fake_fn[0].cfg[3] = mismatch == 0 ? 0x00010000UL : 0;
    if (mismatch == 1) fake_fn[0].cfg[0] ^= 1;
    if (mismatch == 2) fake_fn[0].cfg[0] ^= 0x00010000UL;
    if (mismatch == 3) fake_fn[0].cfg[2] ^= 0x00000100UL;
    if (mismatch == 4) fake_fn[0].cfg[2] ^= 0x00010000UL;
    if (mismatch == 5) fake_fn[0].cfg[2] ^= 0x01000000UL;
    CHECK(!service_admit(p) && !fake_cfc_outs,
          "0115 fence rejects a bridge header or identity mismatch at 00:00.0");
}

/* IF-enabled control. Recovery callbacks cannot enter the public pin. */
static void test_public_recovery_refusal(void)
{
    RDCV_CLOCK_PROFILE p;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.RecoveryProof = paired_recovery;
    CHECK(rdcv_clock_qualify(&p) == RDCV_ERR_CLOCK,
          "0115 public qualification refuses RecoveryProof");
}

/* IF-enabled control with a reference witness, so the reservation's
   elapsed check is the only TSC read needed at a matching end. */
static void test_reservation_end_reads(u32 kind)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION r = {0}, unmatched = {0};
    u32 reads;
    start(RDCV_CLK_VTD);
    service_profile(&p, 0x030A);
    if (!service_admit(p)) {
        CHECK(0, "0115 reservation end read fixture qualifies");
        return;
    }
    if (kind == RDCV_RESERVE_STOP) {
        rdcv_contain_new_generation();
        if (rdcv_clock_normal_close(0) != RDCV_OK) {
            CHECK(0, "0115 reservation end read fixture enters closing");
            return;
        }
    }
    if (rdcv_reserve_begin(kind, 1, 200, &r) != RDCV_OK) {
        CHECK(0, "0115 reservation end read fixture admits the segment");
        return;
    }
    reads = fake_tsc_reads;
    rdcv_reserve_end(&unmatched);
    CHECK(fake_tsc_reads == reads && r.Slot,
          "0115 unmatched reservation end takes no TSC sample");
    reads = fake_tsc_reads;
    rdcv_reserve_end(&r);
    CHECK(fake_tsc_reads - reads == 1 && !r.Slot,
          "0115 IF-enabled SYNC and STOP ends take only the elapsed sample");
}

/* IF-enabled control. The stop segment has an independent cap and proof. */
static void test_stop_segment(int mode)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION r;
    RDCV_CLOCK_LIMITS limits;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.StopSegmentUs = p.CallbackUs + 10;
    if (mode == 1) p.StopSegmentUs = p.DosStopCapUs + 1;
    if (mode == 2) p.Irq0ServiceUs = p.StopSegmentUs;
    if (mode == 3) p.ForeignRateUs = p.StopSegmentUs;
    if (mode == 4) {
        p.IrqLatencyUs = 450;
        p.SetIfOffUs = 500;
        p.Inventory[0].IfOffUs = p.Actual[0].IfOffUs = 400;
        CHECK(!service_admit(p) && elapsed_limits.Status.Reason == RDCV_CLOCK_NO_TIMER_PROOF,
              "0115 stop segment qualification includes stall retry charges");
        return;
    }
    if (mode == 5) {
        p.StallOverheadUs = p.SetIfOffUs - STALL_PIECE_US - p.EdgeUs;
        CHECK(!service_admit(p) && elapsed_limits.Status.Reason == RDCV_CLOCK_NO_TIMER_PROOF,
              "0115 stop segment qualification rejects a span that fits no stall piece");
        return;
    }
    if (mode) {
        CHECK(!service_admit(p), "0115 stop segment rejects an impossible interrupt budget");
        return;
    }
    if (!service_admit(p)) {
        CHECK(0, "0115 stop segment fixture qualifies");
        return;
    }
    CHECK(service_limits(limits) && limits.StopSegmentUs == p.StopSegmentUs &&
          limits.ForeignRateUs == p.ForeignRateUs && limits.Irq0ServiceUs == p.Irq0ServiceUs,
          "0115 stop segment publishes its service rates and cap");
    rdcv_contain_new_generation();
    CHECK(rdcv_clock_normal_close(0) == RDCV_OK &&
          rdcv_reserve_begin(RDCV_RESERVE_STOP, 0, p.StopSegmentUs + 1, &r) == RDCV_ERR_STATE &&
          rdcv_reserve_begin(RDCV_RESERVE_STOP, 0, p.StopSegmentUs, &r) == RDCV_OK,
          "0115 STOP reservation admits its cap above CallbackUs");
    if (reservation_depth) rdcv_reserve_end(&r);
}

/* IF-enabled control. Witness hard expiry includes reference rate uncertainty. */
static void test_witness_expiry_margin(void)
{
    RDCV_CLOCK_PROFILE p;
    EL_WORDS end;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.ReferencePpm = 100;
    p.MeasurementPpm = 300;
    if (!service_admit(p)) {
        CHECK(0, "0115 reference-rate fixture qualifies");
        return;
    }
    end = el_add(elapsed_check_ref, el_words(p.MaxUncheckedUs - 20, 0));
    CHECK(el_hard_reason(end, 0) == RDCV_CLOCK_CHECK_EXPIRED,
          "0115 witness hard gate charges the reference rate margin");
}

/* IF-enabled setup, with one nested IRQ inside the outer IRQ fixture. */
static void test_irq_depth_limit(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION outer, inner;
    u32 f;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 IRQ depth fixture qualifies");
        return;
    }
    f = cpu_save_cli();
    service_interrupt_depth = 1;
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_IRQ, 1, 30, &outer) == RDCV_OK,
          "0115 IRQ nesting fixture starts the outer IRQ");
    service_interrupt_depth++;
    inner.Slot = 0;
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_IRQ, 1, 20, &inner) != RDCV_OK &&
          !inner.Slot && reservation_depth == 1,
          "0115 qualified IRQ depth refusal pushes nothing");
    if (inner.Slot) rdcv_reserve_end(&inner);
    service_interrupt_depth--;
    rdcv_reserve_end(&outer);
    service_interrupt_depth = 0;
    cpu_restore(f);
}

/* IF-enabled setup. The second IRQ fits on its own but exceeds the merged cap. */
static void test_irq_merged_overrun(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION r;
    RDCV_CLOCK_LIMITS limits;
    u32 f;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 cumulative IRQ fixture qualifies");
        return;
    }
    f = cpu_save_cli();
    service_interrupt_depth = 1;
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_IRQ, 1, 400, &r) == RDCV_OK,
          "0115 cumulative IRQ first reservation begins");
    fake_advance(350);
    rdcv_reserve_end(&r);
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_IRQ, 1, 200, &r) == RDCV_OK,
          "0115 cumulative IRQ second reservation begins");
    fake_advance(180);
    merged_start = el_sub(merged_start, el_stall_ticks(100, elapsed_limits.FastRateNum[0]));
    rdcv_reserve_end(&r);
    service_interrupt_depth = 0;
    cpu_restore(f);
    CHECK(service_limits(limits) && limits.SpanOverruns == 1 &&
          limits.Status.State == RDCV_CLOCK_CLOSING,
          "0115 cumulative IRQ exit detects exceeding SetIfOffUs");
}

/* IF-enabled control. The first primary read of a reserved stall can fail. */
static void test_stall_initial_loss(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    RDCV_RESERVATION r;
    u32 before;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p) || rdcv_reserve_begin(RDCV_RESERVE_SYNC, 0, 250, &r) != RDCV_OK) {
        CHECK(0, "0115 initial primary stall fixture qualifies");
        return;
    }
    fake_service_continuity = 0;
    before = fake_us;
    rdcv_stall_reserved(50);
    CHECK(fake_us - before >= 50 && fake_us - before <= 70 && service_limits(limits) &&
          limits.Status.Reason == RDCV_CLOCK_NO_CONTINUITY,
          "0115 stall finishes and latches loss on its first primary read");
    rdcv_reserve_end(&r);
}

/* IF-enabled control, with an unobserved piece under a contract lock. */
static void test_unobserved_stall(int disagrees)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    RDCV_RESERVATION r;
    RDCV_ELAPSED stamp;
    u32 f, calls, before;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p) || rdcv_reserve_begin(RDCV_RESERVE_SYNC, 0, 250, &r) != RDCV_OK) {
        CHECK(0, "0115 unobserved stall fixture qualifies");
        return;
    }
    f = rdcv_lock_reserved();
    calls = witness_requests;
    before = fake_us;
    rdcv_stall_reserved(30);
    CHECK(witness_requests == calls && !witness_illegal,
          "0115 lock-held stall calls no primary reference");
    CHECK(fake_us - before >= 30 && !rdcv_clock_closing(),
          "0115 unobserved healthy stall finishes without closing");
    rdcv_unlock_reserved(f);
    fake_advance(50);
    if (disagrees) witness_backstep = 45;
    else fake_service_continuity = 0;
    CHECK(rdcv_clock_stamp(&stamp) == RDCV_ERR_CLOCK && service_limits(limits) &&
          limits.Status.Reason == RDCV_CLOCK_NO_CONTINUITY,
          disagrees ? "0115 later disagreement is unrelated to the unobserved stall" :
                      "0115 later primary loss is unrelated to the unobserved stall");
    rdcv_reserve_end(&r);
}

/* IF-enabled control. The advertised deadline resolution must be usable. */
static void test_deadline_tick_limit(void)
{
    RDCV_CLOCK_PROFILE p;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.TickMs = 0xFFFFFFFFUL;
    CHECK(!service_admit(p), "0115 deadline proof rejects an overflowing TickMs");
}

/* IF-enabled control. An IRQ0 observation can precede a retried sample. */
static int pending_on_retry(void *context, RDCV_CLOCK_EVIDENCE *sample)
{
    u32 *calls = context;
    if ((*calls)++ == 1) fake_service_generation++;
    if (!service_evidence(NULL, sample)) return 0;
    if (*calls == 1) sample->Flags |= RDCV_CLOCK_CATCHUP_PENDING;
    return 1;
}

/* IF-enabled control. The first pending endpoint survives a sample retry. */
static void test_pending_origin(void)
{
    RDCV_CLOCK_PROFILE p;
    EL_SAMPLE sample;
    u32 calls = 0, before;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    before = fake_us;
    p.Context = &calls;
    p.Evidence = pending_on_retry;
    CHECK(el_sample(&p, &sample, NULL) && calls >= 4 && sample.pending &&
          sample.pending_ref.lo == before && sample.ref > sample.pending_ref.lo,
          "0115 catch-up retains the first pending endpoint across a retried sample");
}

/* IF-enabled control. Qualification requires measured deadline allowances. */
static void test_deadline_tail_proof(int mode)
{
    RDCV_CLOCK_PROFILE p, leg;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.TailFixedUs = 20;
    p.TailSlotUs = 5;
    p.PumpTailUs = 75;
    leg = p;
    if (mode == 0) leg.TailSlotUs = 0;
    if (mode == 1) leg.TailFixedUs = 0;
    if (mode == 2) leg.TailSlotUs = p.BoundaryUs / RDCV_DEFER_SLOTS;
    if (mode == 3) leg.PumpTailUs = p.BoundaryUs + 1;
    if (mode == 4) leg.TickMs = p.TickMs + 1;
    if (mode == 5) leg.TailSlotUs = 0xFFFFFFFFUL;
    if (mode == 6) leg.PumpTailUs = 0;
    if (mode == 7) p.PumpTailUs = 74;
    fake_clock_leg_constants = &leg;
    CHECK(!service_admit(p), "0115 refuses a missing or insufficient deadline tail proof");
    fake_clock_leg_constants = NULL;
}

/* IF-enabled control. The qualified path publishes the selected leg's data. */
static void test_recorded_leg_constants(void)
{
    RDCV_CLOCK_PROFILE p, leg;
    RDCV_CLOCK_LIMITS limits;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    leg = p;
    leg.DispatchUs += 31;
    leg.TimeoutLateUs += 32;
    leg.ContainUs += 33;
    leg.MapUs += 34;
    leg.ArmSetupUs += 35;
    leg.EdgeUs += 3;
    p.TickMs = leg.TickMs += 1;
    leg.TailFixedUs += 1;
    leg.TailSlotUs += 1;
    leg.PumpTailUs += 1;
    p.PumpTailUs = leg.PumpTailUs + 1;
    fake_clock_leg_constants = &leg;
    CHECK(service_admit(p) && service_limits(limits) &&
          limits.DispatchUs == leg.DispatchUs && limits.TimeoutLateUs == leg.TimeoutLateUs &&
          limits.ContainUs == leg.ContainUs && limits.MapUs == leg.MapUs &&
          limits.ArmSetupUs == leg.ArmSetupUs && limits.TickMs == leg.TickMs &&
          limits.TailFixedUs == leg.TailFixedUs && limits.TailSlotUs == leg.TailSlotUs &&
          limits.PumpTailUs == leg.PumpTailUs &&
          elapsed_profile.DispatchUs == leg.DispatchUs &&
          elapsed_profile.EdgeUs == leg.EdgeUs && limits.EdgeUs == leg.EdgeUs &&
          limits.RetryUs > leg.IrqLatencyUs + leg.ForeignRateUs,
          "0115 binding uses the selected leg's active and published constants");
    fake_clock_leg_constants = NULL;
}

/* IF-enabled control followed by a lock, a stall and unsealed IRQ entry. */
static void test_combined_exclusions(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION call, irq;
    u32 f;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p) || rdcv_reserve_begin(RDCV_RESERVE_SYNC, 0, 800, &call) != RDCV_OK) {
        CHECK(0, "0115 combined exclusions fixture qualifies");
        return;
    }
    service_irq0_auto = 0;
    f = rdcv_lock_reserved();
    fake_advance(120);
    rdcv_unlock_reserved(f);
    rdcv_stall_reserved(50);
    fake_advance(35);
    f = cpu_save_cli();
    service_interrupt_depth++;
    irq.Slot = 0;
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_IRQ, 1, 400, &irq) == RDCV_ERR_CLOCK &&
          !irq.Slot && reservation_depth == 1,
          "0115 lock and stall consume one prospective IRQ allowance");
    if (irq.Slot) rdcv_reserve_end(&irq);
    service_interrupt_depth--;
    cpu_restore(f);
    rdcv_reserve_end(&call);
}

/* IF-enabled setup. Isolate each guard independently of the other two. */
static void test_primary_context_guard(int mode)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_ELAPSED stamp;
    u32 f = 0, calls;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 context guard fixture qualifies");
        return;
    }
    calls = witness_requests;
    CHECK(rdcv_clock_work_context(), "0115 work context admits IF-enabled unlocked control");
    if (mode == 0) f = cpu_save_cli();
    if (mode == 1) service_interrupt_depth = 1;
    if (mode == 2) reserved_lock_depth = 1;
    CHECK(!rdcv_clock_work_context(), "0115 work context rejects IF, depth and lock violations");
    CHECK(rdcv_clock_stamp(&stamp) == RDCV_OK && witness_requests == calls &&
          !witness_illegal,
          "0115 each primary context guard independently keeps the callout forbidden");
    if (mode == 0) cpu_restore(f);
    service_interrupt_depth = reserved_lock_depth = 0;
}

/* IF-enabled control. A normal IRQ0 service discards a pending bracket. */
static int pending_service_on_retry(void *context, RDCV_CLOCK_EVIDENCE *sample)
{
    u32 *calls = context;
    ++*calls;
    if (*calls == 1) {
        fake_irq0_req = 1;
        service_irq0_auto = 0;
        service_irq0_serviced = fake_mod32(fake_serviced_ticks()) - 1;
    } else {
        fake_irq0_req = 0;
        service_irq0_auto = 1;
        service_irq0_observe();
    }
    if (!service_evidence(NULL, sample)) return 0;
    if (*calls == 1) sample->ServicedTicks[0]--;
    return 1;
}

/* IF-enabled control. A retry cannot supply a live anchor or rate endpoint. */
static void test_pending_live_retry(void)
{
    RDCV_CLOCK_PROFILE p;
    u32 calls = 0, old_anchor, old_check, generation, age;
    EL_WORDS end;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 pending live fixture qualifies");
        return;
    }
    elapsed_profile.MaxCatchupUs = p.MaxCatchupUs = 120000;
    old_anchor = elapsed_anchor.ref;
    old_check = elapsed_check;
    generation = fake_service_generation;
    fake_advance(p.MinWindowUs + 500);
    elapsed_profile.Context = &calls;
    elapsed_profile.Evidence = pending_service_on_retry;
    CHECK(rdcv_clock_check_live() == RDCV_OK && calls >= 4 &&
          fake_service_generation == generation && elapsed_previous.pending &&
          elapsed_limits.Status.State == RDCV_CLOCK_BRIDGING && elapsed_anchor.ref == old_anchor,
          "0115 pending retry prevents a live VTD anchor at the same generation");
    CHECK(elapsed_check == old_check && !elapsed_window_valid,
          "0115 pending retry rejects the live rate window");
    CHECK(elapsed_recovery_ref.lo == elapsed_previous.pending_ref.lo &&
          elapsed_recovery_ref.hi == elapsed_previous.pending_ref.hi,
          "0115 live catch-up ages from the first pending bracket");
    age = p.MaxCatchupUs - p.StopReserveUs - 2 * p.ReferenceErrorUs;
    end = el_add(elapsed_previous.pending_ref, el_words(age, 0));
    CHECK(!el_hard_reason(el_sub(end, el_words(1, 0)), p.StopReserveUs) &&
          el_hard_reason(end, p.StopReserveUs) == RDCV_CLOCK_PHASE_EXPIRED,
          "0115 live catch-up expires at the first pending bracket threshold");
}

/* IF clear. Exercise both sides of the uncertainty and the epoch floor. */
static void test_witness_position_edge(void)
{
    RDCV_CLOCK_PROFILE p;
    EL_WORDS lo, hi, now, delta;
    u32 f;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 witness position fixture qualifies");
        return;
    }
    f = cpu_save_cli();
    elapsed_pair.uncertainty = 8;
    elapsed_pair.reference = el_add(elapsed_origin, el_words(6, 0));
    delta = el_mul32(3, elapsed_limits.FastRateNum[0]);
    now = el_add(elapsed_pair.tsc, el_div(delta, elapsed_limits.RateDen, NULL));
    CHECK(el_pair_position(now, &lo, &hi) &&
          lo.lo - elapsed_origin.lo <= 1 && hi.lo - elapsed_origin.lo >= 17,
          "0115 witness widens the position below the pair and above the advance");
    delta = el_mul32(12, elapsed_limits.FastRateNum[0]);
    now = el_add(elapsed_pair.tsc, el_div(delta, elapsed_limits.RateDen, NULL));
    CHECK(el_pair_position(now, &lo, &hi) &&
          lo.lo - elapsed_origin.lo >= 9 && lo.lo - elapsed_origin.lo <= 10 &&
          hi.lo - elapsed_origin.lo >= 26,
          "0115 witness widens both endpoints above the uncertainty threshold");
    elapsed_pair.tsc = el_tsc();
    elapsed_pair.reference = el_add(elapsed_origin, el_words(1, 0));
    CHECK(el_tsc_stop(0, NULL) == RDCV_OK &&
          elapsed_published.ClockFine[0] == 0 && !elapsed_published.ClockFine[1],
          "0115 near-epoch witness handover does not publish a negative position");
    cpu_restore(f);
}

/* IF-enabled entry after an earlier exclusion with or without IRQ0 service. */
static void test_prospective_segment(int stall, int stopping, int serviced)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION first, work;
    u32 f, began;
    int result;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 prospective segment fixture qualifies");
        return;
    }
    if (stopping) {
        rdcv_contain_new_generation();
        CHECK(rdcv_clock_normal_close(0) == RDCV_OK, "0115 prospective stop enters closing");
    }
    service_irq0_auto = 0;
    fake_pic_mask = (u8)!serviced;
    f = cpu_save_cli();
    if (rdcv_reserve_begin(stopping ? RDCV_RESERVE_STOP : RDCV_RESERVE_SYNC,
                           0, 555, &first) != RDCV_OK) {
        CHECK(0, "0115 earlier exclusion fits");
        cpu_restore(f);
        return;
    }
    fake_advance(545);
    rdcv_reserve_end(&first);
    cpu_restore(f);
    if (serviced) service_irq0_serviced++;
    work.Slot = 0;
    began = fake_us;
    result = rdcv_reserve_begin(stopping ? RDCV_RESERVE_STOP : RDCV_RESERVE_SYNC, 0,
                                stall ? 225 : 500, &work);
    CHECK(result == (serviced ? RDCV_OK : RDCV_ERR_CLOCK) &&
          (work.Slot != 0) == serviced,
          "0115 IF-enabled segment admits lock or stall only when merged span fits");
    if (result == RDCV_OK) {
        if (stall) rdcv_stall_reserved(50);
        else {
            f = rdcv_lock_reserved();
            fake_advance(10);
            rdcv_unlock_reserved(f);
        }
        rdcv_reserve_end(&work);
    }
    CHECK(!serviced || (fake_us > began && !elapsed_span_overruns),
          "0115 admitted lock or stall completes within a fresh span");
}

/* IF-enabled control. The complete tail, rather than its ceiling, sets ArmUs. */
static void test_tail_dominates_arm(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    th.period_ms = 1;
    p.PitReload = fake_service_reload = 2386;
    p.BoundaryUs = 1590;
    p.PumpTailUs = 1550;
    p.SetLockUs = 1700;
    p.SetIfOffUs = 1850;
    p.CallbackUs = 400;
    p.Inventory[0].IfOffUs = p.Actual[0].IfOffUs = 260;
    p.Inventory[0].LockUs = p.Actual[0].LockUs = 110;
    CHECK(service_admit(p) && service_limits(limits) && limits.ArmUs == 1550,
          "0115 complete pump tail dominates ArmUs without using BoundaryUs");
}

/* IF clear. A helper-owned callback must fit the inherited merged span. */
static void test_helper_exclusion(int serviced)
{
    RDCV_CLOCK_PROFILE p;
    u32 f;
    int result;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 helper exclusion fixture qualifies");
        return;
    }
    service_irq0_auto = 0;
    f = cpu_save_cli();
    CHECK(rdcv_clock_exclusion_try_begin(560) == RDCV_OK,
          "0115 bounded helper exclusion opens a fresh span");
    fake_advance(550);
    rdcv_clock_exclusion_end();
    cpu_restore(f);
    if (serviced) service_irq0_serviced++;
    f = cpu_save_cli();
    result = rdcv_clock_exclusion_try_begin(p.BoundaryUs);
    CHECK(result == (serviced ? RDCV_OK : RDCV_ERR_CLOCK) &&
          exclusion_depth == (u32)serviced,
          "0115 helper callback refuses an inherited span without headroom");
    if (result == RDCV_OK) rdcv_clock_exclusion_end();
    cpu_restore(f);
}

/* VPICD context after qualification. Charge expensive IRQ entry and exit work. */
static void test_irq_reservation_edges(int slow_exit)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION irq;
    u32 f;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 IRQ edge fixture qualifies");
        return;
    }
    f = cpu_save_cli();
    service_interrupt_depth = 1;
    if (!slow_exit) fake_tsc_read_us = 10;
    if (rdcv_reserve_begin(RDCV_RESERVE_IRQ, 1, 100, &irq) != RDCV_OK) {
        CHECK(0, "0115 IRQ edge fixture admits the IRQ");
        service_interrupt_depth = 0;
        cpu_restore(f);
        return;
    }
    fake_tsc_read_us = slow_exit ? 12 : 1;
    fake_advance(slow_exit ? 79 : 85);
    rdcv_reserve_end(&irq);
    CHECK(elapsed_span_overruns == 1, slow_exit ?
          "0115 IRQ end charges the final expiry check" :
          "0115 IRQ origin charges the prospective check");
    service_interrupt_depth = 0;
    cpu_restore(f);
}

/* IF enabled. An admitted short segment bounds the hold inside it. */
static void test_short_reserved_lock(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION work;
    u32 f;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.Inventory[0].IfOffUs = p.Actual[0].IfOffUs = 200;
    if (!service_admit(p)) {
        CHECK(0, "0115 short lock fixture qualifies");
        return;
    }
    service_irq0_auto = 0;
    f = cpu_save_cli();
    if (rdcv_clock_exclusion_try_begin(330) != RDCV_OK) {
        CHECK(0, "0115 short lock fixture opens its first exclusion");
        cpu_restore(f);
        return;
    }
    fake_advance(300);
    rdcv_clock_exclusion_end();
    cpu_restore(f);
    if (rdcv_reserve_begin(RDCV_RESERVE_SYNC, 0, 120, &work) != RDCV_OK) {
        CHECK(0, "0115 short lock segment fits the remaining merged span");
        return;
    }
    fake_advance(70);
    f = rdcv_lock_reserved();
    fake_advance(10);
    rdcv_unlock_reserved(f);
    rdcv_reserve_end(&work);
    CHECK(!elapsed_span_overruns && !rdcv_clock_closing(),
          "0115 short reserved lock uses the enclosing segment proof");
}

/* IF clear. A fresh lower witness endpoint can precede the live anchor. */
static void test_bridge_near_anchor(int behind)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_ELAPSED stamp;
    u32 f;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 near-anchor bridge fixture qualifies");
        return;
    }
    f = cpu_save_cli();
    fake_tsc_read_us = 0;
    elapsed_anchor.tsc = elapsed_pair.tsc = elapsed_last_tsc = el_tsc();
    elapsed_pair.uncertainty = 8;
    elapsed_pair.reference = el_words(elapsed_anchor.ref - (behind ? 20 : 0),
                                      elapsed_anchor.ref_hi);
    CHECK(rdcv_clock_stamp(&stamp) == (behind ? RDCV_ERR_CLOCK : RDCV_OK) &&
          rdcv_clock_closing() == behind,
          "0115 witness interval must reach the anchor for a near-anchor bridge stamp");
    cpu_restore(f);
}

/* IF-enabled test control. Accept service between Evidence and its check. */
static void evidence_edge_service(void)
{
    service_irq0_serviced++;
    fake_service_missed--;
    fake_before_cli = NULL;
}

/* IF enabled. Arrange matching data before and after one accepted tick. */
static int evidence_at_edge(void *context, RDCV_CLOCK_EVIDENCE *sample)
{
    int valid = service_evidence(context, sample);
    if (fake_service_missed) fake_before_cli = evidence_edge_service;
    return valid;
}

/* IF enabled. The first callback returns evidence; the edge retry refuses it. */
static int evidence_edge_refuses(void *context, RDCV_CLOCK_EVIDENCE *sample)
{
    if (!fake_service_missed) return 0;
    return evidence_at_edge(context, sample);
}

/* IF-enabled qualification and live check with an outstanding mismatch. */
static void test_evidence_edge_refusal(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_EVIDENCE sample;
    RDCV_CLOCK_LIMITS limits;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 refusing Evidence edge fixture qualifies");
        return;
    }
    service_irq0_auto = 0;
    fake_service_missed = 1;
    (void)service_evidence(NULL, &sample);
    service_irq0_serviced = sample.ServicedTicks[0];
    elapsed_profile.Evidence = evidence_edge_refuses;
    CHECK(rdcv_clock_check_live() == RDCV_ERR_CLOCK && !fake_service_missed &&
          service_limits(limits) && limits.Status.Reason == RDCV_CLOCK_NO_TIMER_PROOF,
          "0115 Evidence refusal on an edge retry latches NO_TIMER_PROOF");
}

/* IF-enabled qualification followed by the callback comparison. */
static void test_evidence_edge(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_EVIDENCE sample;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 Evidence edge fixture qualifies");
        return;
    }
    service_irq0_auto = 0;
    fake_service_missed = 1;
    (void)service_evidence(NULL, &sample);
    service_irq0_serviced = sample.ServicedTicks[0];
    p.Evidence = evidence_at_edge;
    CHECK(el_evidence(&p, &sample) && !rdcv_clock_closing() &&
          sample.ServicedTicks[0] == service_irq0_serviced,
          "0115 Evidence retries one accepted service at the sample edge");
}

/* IF enabled. Qualify both optional-word forms and reject invalid bounds. */
static void test_merged_profile(int mode)
{
    RDCV_CLOCK_PROFILE p;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.Inventory[0].IfOffUs = p.Actual[0].IfOffUs = p.SetIfOffUs - p.BoundaryUs;
    if (mode == 0) { p.Irq0Serviced = NULL; p.Irq0Advance = 0; }
    if (mode == 1) p.Irq0Advance = 0;
    if (mode == 2) p.Inventory[0].IfOffUs++;
    if (mode == 3) {
        RDCV_CLOCK_LIMITS limits;
        u32 service;
        p.ForeignRateUs = 1000 - p.IrqLatencyUs;
        CHECK(el_profile_limits(&p, &limits, &service, NULL) == RDCV_CLOCK_BAD_INVENTORY,
              "0115 profile limits reject foreign service and latency filling a window");
    }
    if (mode == 4) {
        p.InventoryCount = p.ActualCount = 0;
        p.BoundaryUs = p.SetIfOffUs + 1;
    }
    CHECK(service_admit(p) == (mode < 2),
          mode < 2 ? "0115 qualification permits a disabled IRQ0 advance" :
          "0115 qualification rejects an impossible merged span bound");
}

/* IF-enabled setup. Exercise rule (b) independently of counter service. */
static void test_pic_gap(int first_masked, int last_masked, u32 gap, int expected)
{
    RDCV_CLOCK_PROFILE p;
    u32 flags;
    int result;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 PIC gap fixture qualifies");
        return;
    }
    service_irq0_auto = 0;
    flags = cpu_save_cli();
    CHECK(rdcv_clock_exclusion_try_begin(500) == RDCV_OK,
          "0115 PIC gap opens its first exclusion");
    fake_advance(450);
    fake_pic_mask = (u8)first_masked;
    rdcv_clock_exclusion_end();
    cpu_restore(flags);
    fake_advance(gap);
    fake_pic_mask = (u8)last_masked;
    flags = cpu_save_cli();
    result = rdcv_clock_exclusion_try_begin(200);
    CHECK((result == RDCV_OK) == expected,
          "0115 PIC gap requires clear mask at both edges and enough lower-bound time");
    if (result == RDCV_OK) rdcv_clock_exclusion_end();
    cpu_restore(flags);
    fake_pic_mask = 0;
}

/* IF clear during the helper exclusion. Test its individual maximum. */
static void test_helper_own_maximum(void)
{
    RDCV_CLOCK_PROFILE p;
    u32 flags;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 helper maximum fixture qualifies");
        return;
    }
    flags = cpu_save_cli();
    CHECK(rdcv_clock_exclusion_try_begin(p.BoundaryUs) == RDCV_OK,
          "0115 helper maximum admits its own boundary");
    fake_advance(p.BoundaryUs + 10);
    rdcv_clock_exclusion_end();
    CHECK(elapsed_span_overruns == 1,
          "0115 helper boundary overrun faults below the set ceiling");
    cpu_restore(flags);
}

/* IF-enabled setup, then a counted fault with the handoff still owed. */
static void test_stop_before_handoff(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION r = {0};
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 pending handoff fixture qualifies");
        return;
    }
    rdcv_contain_new_generation();
    rdcv_clock_entry_begin();
    rdcv_clock_span_fault();
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_STOP, 0, 20, &r) == RDCV_ERR_CLOCK && !r.Slot,
          "0115 STOP refuses until the generation handoff is claimed");
    if (r.Slot) rdcv_reserve_end(&r);
    rdcv_clock_entry_end();
}

/* IF enabled. Zero work still requires caller ownership. */
static void test_zero_stall(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 zero stall fixture qualifies");
        return;
    }
    rdcv_contain_new_generation();
    rdcv_stall_reserved(0);
    CHECK(service_limits(limits) && limits.Status.Reason == RDCV_CLOCK_UNRESERVED,
          "0115 zero stall without a reservation faults");
}

/* IF enabled. A transient all-ones readback must be retried. */
static void test_fence_lost_readback(void)
{
    RDCV_CLOCK_PROFILE p;
    u32 generation, unverified, writes;
    start(RDCV_CLK_VTD);
    fence_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 fence readback fixture qualifies");
        return;
    }
    rdcv_contain_new_generation();
    generation = rdcv_contain_generation();
    fake_command_lost_after_write = fake_cfc_outs + 1;
    CHECK(rdcv_contain(generation, &unverified) == RDCV_ERR_FENCE && unverified == 1,
          "0115 all-ones fence readback remains unverified");
    writes = fake_cfc_outs;
    CHECK(rdcv_contain(generation, &unverified) == RDCV_OK && !unverified &&
          fake_cfc_outs == writes + 1,
          "0115 all-ones fence readback is retried");
}

/* IF-enabled scalar reads with wait admission past the original hard expiry. */
static void test_expired_scalar_progress(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_ELAPSED stamp;
    u32 ms, units, advance;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 expired scalar fixture qualifies");
        return;
    }
    rdcv_contain_new_generation();
    CHECK(rdcv_clock_normal_close(0) == RDCV_OK, "0115 scalar fixture closes");
    fake_advance(p.MaxUncheckedUs + 1000);
    ms = rdcv_ms();
    units = rdcv_clock_units();
    fake_advance(250000);
    advance = rdcv_ms() - ms;
    CHECK(advance >= 248 && advance < 250 && (u32)(rdcv_clock_units() - units) >= 2 &&
          rdcv_clock_stop_stamp(&stamp) == RDCV_ERR_CLOCK,
          "0115 expired scalar clocks progress while stop stamps refuse");
}

/* IF-enabled callers may retry after a proved opportunity, with no IRQ0
   count change. The exclusion itself is held with IF clear. */
static void test_if_enabled_retry(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION r = {0};
    u32 flags, before, after;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 retry fixture qualifies");
        return;
    }
    service_irq0_auto = 0;
    flags = cpu_save_cli();
    CHECK(rdcv_clock_exclusion_try_begin(310) == RDCV_OK,
          "0115 retry opens the earlier exclusion");
    fake_advance(300);
    rdcv_clock_exclusion_end();
    cpu_restore(flags);
    before = fake_us;
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_SYNC, 1, p.CallbackUs, &r) == RDCV_OK && r.Slot,
          "0115 IF-enabled admission retries after one proved opportunity");
    after = fake_us;
    CHECK(after - before >= p.IrqLatencyUs &&
          after - before <= p.IrqLatencyUs + p.ForeignRateUs + p.BoundaryUs,
          "0115 admission retry leaves IF enabled for a bounded gap");
    if (r.Slot) rdcv_reserve_end(&r);
}

/* IF enabled. Two exclusions inside one long entry exceed its static
   merged-span bound, even though the reservation still has time. */
static void test_second_exclusion_exit(int stall)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION r = {0};
    u32 flags, before;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 second exclusion fixture qualifies");
        return;
    }
    fake_pic_mask = 1;
    service_irq0_auto = 0;
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_SYNC, 1, p.CallbackUs, &r) == RDCV_OK && r.Slot,
          "0115 fresh entry is admitted by its controller extent");
    flags = rdcv_lock_reserved();
    fake_advance(10);
    rdcv_unlock_reserved(flags);
    fake_advance(555);
    before = fake_us;
    if (stall) {
        rdcv_stall_reserved(50);
        CHECK(fake_us - before >= 50, "0115 overrun still completes the admitted stall");
    } else {
        flags = rdcv_lock_reserved();
        CHECK((cpu_flags() & 0x200) == 0 && !rdcv_clock_closing(),
              "0115 second lock enters and still holds the saved-flags exclusion");
        fake_advance(60);
        rdcv_unlock_reserved(flags);
    }
    CHECK(rdcv_clock_closing() && elapsed_span_overruns == 1,
          "0115 late second exclusion latches exactly once at exit");
    rdcv_reserve_end(&r);
    fake_pic_mask = 0;
}

/* IF clear. The PIC mask read at the helper's exit is part of its boundary. */
static void test_helper_exit_edge(void)
{
    RDCV_CLOCK_PROFILE p;
    u32 flags;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 helper exit fixture qualifies");
        return;
    }
    flags = cpu_save_cli();
    CHECK(rdcv_clock_exclusion_try_begin(p.BoundaryUs) == RDCV_OK,
          "0115 helper exit fixture admits the boundary");
    fake_advance(p.BoundaryUs - 15);
    fake_pic_read_us = 20;
    CHECK(rdcv_clock_exclusion_end() == RDCV_ERR_CLOCK && elapsed_span_overruns == 1,
          "0115 helper exit charges its PIC mask sample before restoring flags");
    fake_pic_read_us = 0;
    cpu_restore(flags);
}

/* IF-enabled setup. A declared edge allowance covers unsampled restore time. */
static void test_exclusion_suffix(u32 suffix, int expected)
{
    RDCV_CLOCK_PROFILE p;
    u32 flags;
    int result;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.EdgeUs = 2 + suffix;
    if (!service_admit(p)) {
        CHECK(0, "0115 exclusion suffix fixture qualifies");
        return;
    }
    flags = cpu_save_cli();
    CHECK(rdcv_clock_exclusion_try_begin(40) == RDCV_OK,
          "0115 exclusion suffix is admitted");
    fake_advance(35);
    fake_restore_step_us = suffix;
    result = rdcv_clock_exclusion_end();
    cpu_restore(flags);
    fake_restore_step_us = 0;
    CHECK(result == expected, "0115 exclusion maximum includes the unsampled suffix");
}

/* Qualified fixture. Compare an exact gap against the IF-set requirement. */
static void test_gap_deducts_edges(void)
{
    RDCV_CLOCK_PROFILE p;
    EL_WORDS first = el_words(100, 0);
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.EdgeUs = 8;
    if (!service_admit(p)) {
        CHECK(0, "0115 gap edge fixture qualifies");
        return;
    }
    elapsed_limits.FastRateNum[0] = elapsed_limits.SlowRateNum[0] = 1000;
    CHECK(!el_gap_proved(el_words(222, 0), first, 130) &&
          el_gap_proved(el_words(223, 0), first, 131),
          "0115 rule b deducts EdgeUs from the unwidened lower bound once");
}

/* IF-enabled control. The middle restore and CLI are sampled within the span. */
static void test_merged_edge_charge_once(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION r = {0};
    EL_WORDS age, target;
    u32 flags;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.EdgeUs = 8;
    p.Irq0Advance = 0;
    if (!service_admit(p)) {
        CHECK(0, "0115 merged edge fixture qualifies");
        return;
    }
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_SYNC, 1, p.CallbackUs, &r) == RDCV_OK,
          "0115 merged edge fixture admits the segment");
    if (!r.Slot) return;
    fake_restore_step_us = fake_cli_step_us = 2;
    flags = rdcv_lock_reserved();
    fake_advance(250);
    rdcv_unlock_reserved(flags);
    CHECK(!elapsed_span_overruns, "0115 first exclusion fits");
    fake_advance(20);
    flags = rdcv_lock_reserved();
    fake_restore_step_us = fake_cli_step_us = fake_tsc_read_us = 0;
    age = el_sub(el_tsc(), merged_start);
    target = el_exclusion_ticks(p.SetIfOffUs - 3);
    CHECK(elapsed_ms_before(age, target), "0115 merged edge fixture has time for the second lock");
    if (elapsed_ms_before(age, target))
        fake_advance(el_sub(target, age).lo / (u32)fake_tsc_per_us);
    rdcv_unlock_reserved(flags);
    fake_tsc_read_us = 1;
    CHECK(!elapsed_span_overruns &&
          el_edge_upper(el_words(merged_end.lo, merged_end.hi), merged_start) >
              p.SetIfOffUs - p.EdgeUs,
          "0115 merged span charges EdgeUs once");
    fake_restore_step_us = fake_cli_step_us = 0;
    rdcv_reserve_end(&r);
}

/* IF-enabled qualification. Refuse absent edges or an insufficient stall allowance. */
static void test_bad_edge_profile(u32 edges, u32 stall_overhead)
{
    RDCV_CLOCK_PROFILE p;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.EdgeUs = edges;
    p.StallOverheadUs = stall_overhead;
    CHECK(!service_admit(p), "0115 rejects the exclusion or stall bound before admission");
}

/* IF clear. The joint scan charges the selected callback's stamp. */
static void test_joint_scan_exit_stamp(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION r = {0};
    u32 f;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 joint scan exit fixture qualifies");
        return;
    }
    f = cpu_save_cli();
    CHECK(rdcv_clock_scan_begin(&f, RDCV_RESERVE_SYNC, p.CallbackUs, &r) == RDCV_OK,
          "0115 joint scan opens its exclusion");
    fake_advance(p.BoundaryUs - 18);
    fake_tsc_read_us = 10;
    CHECK(rdcv_clock_exclusion_end() == RDCV_ERR_CLOCK && elapsed_span_overruns == 1,
          "0115 joint scan charges the callback stamp at exclusion exit");
    fake_tsc_read_us = 1;
    cpu_restore(f);
    if (r.Slot) rdcv_reserve_end(&r);
}

/* IF enabled between exclusions. IRQ0 acceptance is modeled only by the
   PIC proof, which must charge two foreign windows for gaps over 1 ms. */
static void test_gap_foreign_rounding(u32 gap, int expected)
{
    RDCV_CLOCK_PROFILE p;
    u32 flags;
    int result;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.Irq0Serviced = NULL;
    p.Irq0Advance = 0;
    p.StopSegmentUs = 7000;
    p.DosStopCapUs = 8000;
    p.StopReserveUs = 16000;
    if (!service_admit(p)) {
        CHECK(0, "0115 multi-window gap fixture qualifies");
        return;
    }
    /* Exercise gap rounding without qualifying this stop service rate. */
    elapsed_profile.ForeignRateUs = 500;
    flags = cpu_save_cli();
    CHECK(rdcv_clock_exclusion_try_begin(310) == RDCV_OK,
          "0115 multi-window gap opens an exclusion");
    fake_advance(300);
    rdcv_clock_exclusion_end();
    cpu_restore(flags);
    fake_advance(gap);
    flags = cpu_save_cli();
    result = rdcv_clock_exclusion_try_begin(200);
    CHECK((result == RDCV_OK) == expected,
          "0115 PIC proof rounds the foreign charge up to complete milliseconds");
    if (result == RDCV_OK) rdcv_clock_exclusion_end();
    cpu_restore(flags);
}

static u32 retry_irq_delay;
static int retry_irq_admitted, retry_irq_unmask;

/* IF-enabled fake interrupt entry, with InterruptDepth raised for VPICD. */
static void callback_during_gap(void)
{
    RDCV_RESERVATION irq = {0};
    u32 f;
    fake_if_tsc_hook = NULL;
    fake_advance(retry_irq_delay);
    f = cpu_save_cli();
    service_interrupt_depth++;
    retry_irq_admitted = rdcv_irq_span_begin(1, &irq) == RDCV_OK;
    if (retry_irq_admitted) {
        fake_advance(30);
        if (retry_irq_unmask) fake_pic_mask = 0;
        rdcv_irq_span_end(1, &irq);
    }
    service_interrupt_depth--;
    cpu_restore(f);
}

/* IF enabled. An admitted IRQ either proves the gap or supplies the next end. */
static void test_retry_uses_last_end(int proves, int unmask)
{
    RDCV_CLOCK_PROFILE p;
    u32 f, before;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.Irq0Serviced = NULL;
    p.Irq0Advance = 0;
    if (!service_admit(p)) {
        CHECK(0, "0115 retry replacement fixture qualifies");
        return;
    }
    f = cpu_save_cli();
    CHECK(rdcv_clock_exclusion_try_begin(100) == RDCV_OK,
          "0115 retry replacement opens the initial exclusion");
    fake_advance(30);
    fake_pic_mask = (u8)unmask;
    rdcv_clock_exclusion_end();
    cpu_restore(f);
    before = fake_us;
    retry_irq_delay = proves ? 150 : 45;
    retry_irq_admitted = 0;
    retry_irq_unmask = unmask;
    fake_if_tsc_hook = callback_during_gap;
    if (unmask)
        CHECK(rdcv_clock_gap() == RDCV_OK && !fake_if_tsc_hook && retry_irq_admitted,
              "0115 interrupted retry reloads the joining IRQ's clear PIC endpoint");
    else
        CHECK(rdcv_clock_gap() == RDCV_OK && !fake_if_tsc_hook && retry_irq_admitted,
              "0115 interrupted retry admits the IRQ and proves a gap");
    if (proves)
        CHECK(fake_us - before >= 180 && fake_us - before < 240,
              "0115 an IRQ proving at begin ends the waited span");
    else
        CHECK(fake_us - before >= 190 &&
              fake_us - before <= p.IrqLatencyUs + p.ForeignRateUs + p.BoundaryUs + 5,
              "0115 interrupted retry proves the gap after the later exclusion");
    fake_if_tsc_hook = NULL;
    fake_pic_mask = 0;
}

/* IF-enabled control. Exercise each admission after a tail charged exactly
   SetIfOffUs, with and without permission to restore IF for polling. */
static void test_retry_at_ceiling(int direct, int allow_if)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    RDCV_RESERVATION r = {0};
    u32 f, tail_end, origin[2], serviced, revision;
    int result, fallback;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.Irq0Serviced = NULL;
    p.Irq0Advance = 0;
    if (!service_admit(p) || !service_limits(limits)) {
        CHECK(0, "0115 synchronous tail fixture qualifies");
        return;
    }
    if (direct >= 5) {
        rdcv_contain_new_generation();
        CHECK(rdcv_clock_normal_close(0) == RDCV_OK, "0115 saturated stop fixture closes");
    }
    service_irq0_auto = 0;
    fake_tsc_read_us = 0;
    fake_rate_step((double)limits.SlowRateNum[0] / limits.RateDen);
    f = cpu_save_cli();
    CHECK(rdcv_clock_exclusion_try_begin(p.SetIfOffUs) == RDCV_OK,
          "0115 synchronous fixture opens its tail exclusion");
    fake_advance(p.SetIfOffUs - p.EdgeUs);
    rdcv_clock_exclusion_end();
    CHECK((direct >= 5 ? rdcv_clock_closing() : !rdcv_clock_closing()) &&
          el_edge_upper(el_words(merged_end.lo, merged_end.hi), merged_start) == p.SetIfOffUs,
          "0115 synchronous tail reaches the ceiling without exceeding it");
    tail_end = fake_us;
    serviced = service_irq0_serviced;
    revision = merged_revision;
    if (allow_if) cpu_restore(f);
    fake_tsc_read_us = 1;
    if (direct == 1) {
        result = rdcv_reserve_begin(RDCV_RESERVE_SYNC, 1, p.CallbackUs, &r);
        CHECK(result == RDCV_OK && r.Slot && !rdcv_clock_closing() &&
              (cpu_flags() & 0x200) && fake_us - tail_end >= p.IrqLatencyUs &&
              fake_us - tail_end <= limits.RetryUs,
              "0115 direct SYNC polls from the tail at the ceiling");
        if (result == RDCV_OK) rdcv_reserve_end(&r);
    } else if (!direct) {
        CHECK(rdcv_clock_gap() == RDCV_OK && !rdcv_clock_closing() &&
              fake_us - tail_end >= p.IrqLatencyUs && fake_us - tail_end <= limits.RetryUs,
              "0115 synchronous gap polls from the tail at the ceiling");
        CHECK(!merged_open,
              "0115 synchronous gap leaves the proved span closed for the next exclusion");
    } else {
        u32 saved = cpu_save_cli();
        rdcv_clock_exclusion_origin(origin);
        if (direct == 2)
            result = rdcv_clock_scan_begin_from(&saved, RDCV_RESERVE_SYNC, p.CallbackUs, &r, origin);
        else if (direct == 3)
            result = rdcv_clock_exclusion_admit_from(&saved, p.BoundaryUs, origin);
        else if (direct == 4) {
            cpu_restore(saved);
            service_interrupt_depth++;
            result = rdcv_irq_span_begin(1, &r);
            saved = cpu_save_cli();
        } else if (direct == 5)
            result = rdcv_clock_stop_scan_begin_from(&saved, p.CallbackUs, origin, 1000, &fallback);
        else
            result = rdcv_clock_stop_exclusion_admit_from(&saved, p.BoundaryUs, origin, 1000);
        if (allow_if) {
            CHECK(result == RDCV_OK && (saved & 0x200) &&
                  (direct == 4 ? r.Slot != 0 : exclusion_depth == 1) &&
                  !elapsed_span_overruns && (direct >= 5 ? rdcv_clock_closing() : !rdcv_clock_closing()) &&
                  fake_us - tail_end >= p.IrqLatencyUs &&
                  fake_us - tail_end <= limits.RetryUs + 8 &&
                  service_irq0_serviced == serviced,
                  direct == 2 ? "0115 live scan polls from the tail at the ceiling" :
                  direct == 3 ? "0115 helper polls from the tail at the ceiling" :
                  direct == 4 ? "0115 IRQ polls from the tail at the ceiling" :
                  direct == 5 ? "0115 closing scan polls from the tail at the ceiling" :
                                "0115 closing helper polls from the tail at the ceiling");
        } else {
            CHECK(result == RDCV_ERR_CLOCK && !r.Slot && !exclusion_depth &&
                  !(saved & 0x200) && !(cpu_flags() & 0x200) &&
                  fake_us - tail_end < p.IrqLatencyUs && !elapsed_span_overruns &&
                  merged_revision == revision,
                  "0115 saturated admission with saved IF clear refuses without polling");
        }
        if (result == RDCV_OK && direct != 4) rdcv_clock_exclusion_end();
        cpu_restore(saved);
        if (r.Slot) {
            if (direct == 4) rdcv_irq_span_end(1, &r);
            else rdcv_reserve_end(&r);
        }
        if (direct == 4) service_interrupt_depth--;
    }
    if (!allow_if) cpu_restore(f);
}

static u32 retry_foreign_delay, retry_foreign_at, retry_foreign_end;

/* IF enabled at the poll sample. Inject the full allowed foreign hold just
   before the first rule (b) candidate, without opening a helper exclusion. */
static void foreign_at_retry_candidate(void)
{
    u32 f;
    if (fake_us < retry_foreign_at) return;
    fake_if_tsc_hook = NULL;
    f = cpu_save_cli();
    fake_advance(retry_foreign_delay);
    cpu_restore(f);
    retry_foreign_end = fake_us;
}

/* IF-enabled control. One full foreign hold fits in the poll spacing D. */
static void test_retry_foreign_at_candidate(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    u32 f, before, slow, fast, den, ticks, upper, step;
    int result;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.Irq0Advance = 0;
    p.ForeignRateUs = 40;
    if (!service_admit(p) || !service_limits(limits)) {
        CHECK(0, "0115 foreign retry fixture qualifies");
        return;
    }
    f = cpu_save_cli();
    CHECK(rdcv_clock_exclusion_try_begin(100) == RDCV_OK, "0115 foreign retry opens a span");
    fake_advance(30);
    rdcv_clock_exclusion_end();
    cpu_restore(f);
    before = fake_us;
    retry_foreign_delay = p.ForeignRateUs;
    retry_foreign_end = 0;
    retry_foreign_at = before + p.IrqLatencyUs + retry_foreign_delay;
    fake_if_tsc_hook = foreign_at_retry_candidate;
    result = rdcv_clock_gap();
    fake_if_tsc_hook = NULL;
    slow = limits.SlowRateNum[0];
    fast = limits.FastRateNum[0];
    den = limits.RateDen;
    ticks = ((p.IrqLatencyUs + p.ForeignRateUs + p.EdgeUs) * fast + den - 1) / den;
    upper = (ticks * den + slow - 1) / slow + p.EdgeUs;
    step = ((p.ForeignRateUs + p.EdgeUs) * fast + slow - 1) / slow;
    CHECK(result == RDCV_OK && retry_foreign_end && limits.RetryUs == upper + step &&
          fake_us - before <= limits.RetryUs + p.EdgeUs + 2,
          "0115 full foreign hold at the poll candidate fits the retry window");
}

/* IF-enabled qualification. The actual outward gap crosses a foreign window. */
static void test_retry_unattainable(u32 advance)
{
    RDCV_CLOCK_PROFILE p;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!advance) p.Irq0Serviced = NULL;
    p.Irq0Advance = advance;
    p.IrqLatencyUs = 398;
    p.ForeignRateUs = 601;
    CHECK(!service_admit(p) && elapsed_limits.Status.Reason == RDCV_CLOCK_BAD_INVENTORY,
          "0115 qualification refuses a 999-us opportunity outside the retry cap");
}

/* IF enabled. A longer PIT period leaves room to charge both windows. */
static void test_retry_999_two_windows(void)
{
    RDCV_CLOCK_PROFILE p;
    u32 f, before;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.PitReload = fake_service_reload = 2386;
    p.Irq0Serviced = NULL;
    p.Irq0Advance = 0;
    p.MeasurementPpm = 1;
    p.TransientPpm = 0;
    p.BoundaryUs = 650;
    p.SetIfOffUs = 1450;
    p.SetLockUs = 1000;
    p.Inventory[0].LockUs = p.Actual[0].LockUs = 350;
    p.StopSegmentUs = 7000;
    p.DosStopCapUs = 8000;
    p.StopReserveUs = 16000;
    if (!service_admit(p)) {
        CHECK(0, "0115 two-window 999-us opportunity fixture qualifies");
        return;
    }
    /* Exercise the two-window retry independently of the stop budget. */
    elapsed_profile.IrqLatencyUs = 503;
    elapsed_profile.ForeignRateUs = 496;
    elapsed_limits.RetryUs = el_retry_limit(&elapsed_profile, elapsed_limits.SlowRateNum[0],
                                           elapsed_limits.FastRateNum[0]);
    f = cpu_save_cli();
    CHECK(rdcv_clock_exclusion_try_begin(100) == RDCV_OK,
          "0115 two-window retry opens its preceding exclusion");
    fake_advance(40);
    rdcv_clock_exclusion_end();
    cpu_restore(f);
    before = fake_us;
    CHECK(rdcv_clock_gap() == RDCV_OK && fake_us - before >= 1498 &&
          fake_us - before <= 503 + 496 + p.BoundaryUs,
          "0115 retry proves a 999-us allowance by charging both foreign windows");
}

/* IF enabled. The synchronous bound pays fixed and request-local costs. */
static void test_synchronous_deadline_bound(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    u32 published, margin, slow, difference;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p) || !service_limits(limits)) {
        CHECK(0, "0115 synchronous deadline fixture qualifies");
        return;
    }
    slow = limits.SlowRateNum[0];
    difference = limits.FastRateNum[0] - slow;
    margin = (37000UL * difference + slow - 1) / slow;
    CHECK(rdcv_clock_sync_deadline(37, &published) == RDCV_OK &&
          published == limits.ArmUs + p.SetIfOffUs + limits.RetryUs +
                       limits.DispatchUs + 2 * p.TscReadUs + 1 + margin,
          "0115 synchronous deadline publishes arm, gap, dispatch and proof costs");
}

/* IF enabled inside a STOP reservation. Expiry refuses a new stall piece. */
static void test_stall_past_stop(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION r = {0};
    u32 before;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 expired stall fixture qualifies");
        return;
    }
    rdcv_contain_new_generation();
    CHECK(rdcv_clock_normal_close(0) == RDCV_OK &&
          rdcv_reserve_begin(RDCV_RESERVE_STOP, 0, p.StopSegmentUs, &r) == RDCV_OK,
          "0115 expired stall fixture starts with an admitted STOP reservation");
    elapsed_check_ref = el_sub(elapsed_check_ref, el_words(p.MaxUncheckedUs, 0));
    before = fake_us;
    rdcv_stall_reserved(50);
    CHECK(fake_us - before < 50, "0115 stall refuses new work after stop proof expires");
    if (r.Slot) rdcv_reserve_end(&r);
}

/* IF enabled before the hold. The unlock's final expiry gate runs before
   the edge sample, even when the individual lock is within its hold cap. */
static void test_lock_exit_edge(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION r = {0};
    u32 flags;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.Actual[0].IfOffUs = p.Inventory[0].IfOffUs = 250;
    if (!service_admit(p)) {
        CHECK(0, "0115 lock exit fixture qualifies");
        return;
    }
    service_irq0_auto = 0;
    fake_pic_mask = 1;
    flags = cpu_save_cli();
    CHECK(rdcv_clock_exclusion_try_begin(270) == RDCV_OK,
          "0115 lock exit opens the earlier exclusion");
    fake_advance(250);
    rdcv_clock_exclusion_end();
    cpu_restore(flags);
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_SYNC, 1, p.CallbackUs, &r) == RDCV_OK,
          "0115 lock exit admits the enclosing entry");
    if (!r.Slot) return;
    flags = rdcv_lock_reserved();
    fake_advance(320);
    fake_tsc_read_us = 18;
    rdcv_unlock_reserved(flags);
    fake_tsc_read_us = 1;
    CHECK(elapsed_span_overruns == 1,
          "0115 lock exit charges the final expiry gate before restoring flags");
    rdcv_reserve_end(&r);
    fake_pic_mask = 0;
}

static u32 retry_fault_after;

/* Fake IF-enabled interruption during the admission retry. */
static void fault_during_retry(void)
{
    if (fake_us <= retry_fault_after) return;
    fake_irq_hook = NULL;
    rdcv_clock_fault(RDCV_CLOCK_NO_CONTINUITY);
}

/* IF enabled. A fault accepted during the retry terminates it promptly. */
static void test_retry_fault_handoff(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION r = {0};
    RDCV_CLOCK_LIMITS limits;
    u32 flags;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 interrupted retry fixture qualifies");
        return;
    }
    rdcv_contain_new_generation();
    service_irq0_auto = 0;
    flags = cpu_save_cli();
    CHECK(rdcv_clock_exclusion_try_begin(310) == RDCV_OK,
          "0115 interrupted retry opens the earlier exclusion");
    fake_advance(300);
    rdcv_clock_exclusion_end();
    cpu_restore(flags);
    retry_fault_after = fake_us;
    fake_irq_hook = fault_during_retry;
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_SYNC, 1, p.CallbackUs, &r) == RDCV_ERR_CLOCK &&
          !r.Slot && fake_us - retry_fault_after < p.BoundaryUs &&
          service_limits(limits) && limits.HandoffReason == RDCV_CLOCK_NO_CONTINUITY,
          "0115 an interrupted retry preserves the fault and leaves promptly");
    fake_irq_hook = NULL;
}

/* IF enabled between two locks in one long reservation, without word proof. */
static void test_two_locks_pic_gap(u32 gap, u32 expected_overruns)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION r = {0};
    u32 flags;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.Irq0Serviced = NULL;
    p.Irq0Advance = 0;
    if (!service_admit(p)) {
        CHECK(0, "0115 two-lock gap fixture qualifies");
        return;
    }
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_SYNC, 1, p.CallbackUs, &r) == RDCV_OK && r.Slot,
          "0115 two-lock gap admits its long entry");
    if (!r.Slot) return;
    flags = rdcv_lock_reserved();
    fake_advance(270);
    rdcv_unlock_reserved(flags);
    fake_advance(gap);
    flags = rdcv_lock_reserved();
    fake_advance(350);
    rdcv_unlock_reserved(flags);
    CHECK(elapsed_span_overruns == expected_overruns,
          "0115 two locks merge unless their IF-enabled gap proves an opportunity");
    rdcv_reserve_end(&r);
}

/* VPICD context after IF-enabled setup. Count the saved-flags work ahead
   of the reservation's first sample. */
static void test_irq_wrapper_origin(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION r = {0};
    EL_WORDS before;
    u32 flags;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p)) {
        CHECK(0, "0115 IRQ wrapper fixture qualifies");
        return;
    }
    flags = cpu_save_cli();
    fake_cli_step_us = 10;
    service_interrupt_depth = 1;
    before = el_tsc();
    CHECK(rdcv_irq_span_begin(1, &r) == RDCV_OK && r.Slot &&
          el_span_upper(merged_start, before) < 28,
          "0115 IRQ wrapper stamps before nested admission bookkeeping");
    CHECK(el_span_upper(merged_start, before) < 18,
          "0115 IRQ public entry and admission share their first CLI");
    if (r.Slot) rdcv_irq_span_end(1, &r);
    fake_cli_step_us = 0;
    service_interrupt_depth = 0;
    cpu_restore(flags);
}

/* IF-enabled caller. A slow modeled TSC read separates the exclusion edge
   from the minimum-duration stamp used by the stall. */
static void test_stall_target_edge(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_RESERVATION r = {0};
    u32 began;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.BoundaryUs = 20;
    p.SetIfOffUs = 80;
    p.IrqLatencyUs = 30;
    p.ForeignRateUs = 0;
    p.SetLockUs = 60;
    p.Actual[0].IfOffUs = p.Inventory[0].IfOffUs = 60;
    p.Actual[0].LockUs = p.Inventory[0].LockUs = 40;
    p.TailFixedUs = p.TailSlotUs = 1;
    p.PumpTailUs = 20;
    p.StallOverheadUs = 25;
    if (!service_admit(p)) {
        CHECK(0, "0115 stall target fixture qualifies");
        return;
    }
    CHECK(rdcv_reserve_begin(RDCV_RESERVE_SYNC, 1, p.CallbackUs, &r) == RDCV_OK && r.Slot,
          "0115 stall target fixture admits its entry");
    if (!r.Slot) return;
    fake_tsc_read_us = 17;
    began = fake_us;
    rdcv_stall_reserved(50);
    CHECK(fake_us - began >= 50 && elapsed_span_overruns == 1,
          "0115 stall charges its exclusion edge before the minimum-duration stamp");
    fake_tsc_read_us = 1;
    rdcv_reserve_end(&r);
}

/* IF-enabled qualification with two PCI functions sharing an IRQ identity. */
static void test_duplicate_irq_controller(int equal_limits)
{
    RDCV_CLOCK_PROFILE p;
    start(RDCV_CLK_VTD);
    fence_profile(&p);
    p.Inventory[1].Controller = p.Inventory[0].Controller;
    if (!equal_limits) p.Inventory[1].IfOffUs = 100;
    p.Actual[1] = p.Inventory[1];
    CHECK(!service_admit(p) && elapsed_limits.Status.Reason == RDCV_CLOCK_BAD_INVENTORY,
          equal_limits ? "0115 duplicate IRQ controller with equal limits is refused" :
                         "0115 duplicate IRQ controller with unequal limits is refused");
}

/* IF-enabled control. The retained span can cover the smaller charge only. */
static void test_mixed_inventory_charge(int scan, int stopping, int allow_if, int masked)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    RDCV_RESERVATION r = {0};
    u32 flags, origin[2], began, reason;
    int fallback, result;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.ActualCount = p.InventoryCount = fake_nfn = 2;
    p.Inventory[1] = p.Inventory[0];
    p.Inventory[1].PciAddress = 8;
    p.Inventory[0].Controller = scan ? 0xFFFFFFFFUL : 0;
    p.Inventory[0].IfOffUs = p.Inventory[0].LockUs = 100;
    p.Actual[0] = p.Inventory[0];
    p.Actual[1] = p.Inventory[1];
    fake_fn[1] = fake_fn[0];
    fake_fn[1].dev = 1;
    if (!scan && masked) {
        p.Irq0Serviced = &service_irq0_serviced;
        p.Irq0Advance = 1;
    }
    if (!service_admit(p) || !service_limits(limits)) {
        CHECK(0, "0115 largest controller fixture qualifies");
        return;
    }
    if (stopping) {
        rdcv_contain_new_generation();
        CHECK(rdcv_clock_normal_close(0) == RDCV_OK, "0115 mixed scan fixture closes");
    }
    reason = elapsed_limits.Status.Reason;
    service_irq0_auto = 0;
    fake_pic_mask = masked;
    flags = cpu_save_cli();
    CHECK(rdcv_clock_exclusion_try_begin(475) == RDCV_OK,
          "0115 largest controller fixture opens an exclusion");
    fake_advance(scan ? 300 : 430);
    rdcv_clock_exclusion_end();
    cpu_restore(flags);
    if (scan) {
        u32 outer = 0;
        if (!allow_if) outer = cpu_save_cli();
        began = fake_us;
        flags = cpu_save_cli();
        rdcv_clock_exclusion_origin(origin);
        if (stopping)
            result = rdcv_clock_stop_scan_begin_from(&flags, p.CallbackUs, origin,
                                                    masked ? 1000 : 0, &fallback);
        else
            result = rdcv_clock_scan_begin_from(&flags, RDCV_RESERVE_SYNC, p.CallbackUs,
                                               &r, origin);
        if (masked) {
            CHECK(result == RDCV_ERR_CLOCK && !r.Slot && !exclusion_depth &&
                  fake_us - began >= limits.RetryUs - p.EdgeUs &&
                  elapsed_limits.Status.Reason == reason && !elapsed_span_overruns &&
                  rdcv_clock_closing() == stopping,
                  stopping ? "0115 closing scan retry exhaustion only refuses" :
                             "0115 live scan retry exhaustion only refuses");
        } else if (stopping) {
            CHECK(result == RDCV_ERR_CLOCK && fallback && !exclusion_depth,
                  "0115 closing scan charges the set and refuses without retry slack");
        } else if (allow_if) {
            CHECK(result == RDCV_OK && r.Slot && fake_us - began >= p.IrqLatencyUs,
                  "0115 live scan charges the set and retries before admission");
        } else {
            CHECK(result == RDCV_ERR_CLOCK && !r.Slot && !exclusion_depth,
                  "0115 live scan charges the set and refuses with saved IF clear");
        }
        if (result == RDCV_OK) rdcv_clock_exclusion_end();
        cpu_restore(flags);
        if (r.Slot) rdcv_reserve_end(&r);
        if (!allow_if) cpu_restore(outer);
    } else if (masked) {
        flags = cpu_save_cli();
        service_interrupt_depth++;
        result = rdcv_irq_span_begin(p.Inventory[1].Controller, &r);
        CHECK(result == RDCV_ERR_CLOCK && !r.Slot && !elapsed_span_overruns,
              "0115 larger IRQ refuses when only the smaller cap fits");
        if (r.Slot) rdcv_irq_span_end(p.Inventory[1].Controller, &r);
        result = rdcv_irq_span_begin(p.Inventory[0].Controller, &r);
        CHECK(result == RDCV_OK && r.Slot &&
              reservations[r.Slot - 1].maximum == p.Inventory[0].IfOffUs,
              "0115 smaller IRQ admits when only its own cap fits");
        if (r.Slot) rdcv_irq_span_end(p.Inventory[0].Controller, &r);
        service_interrupt_depth--;
        cpu_restore(flags);
        fake_advance(1000);
        service_irq0_serviced++;
        flags = cpu_save_cli();
        service_interrupt_depth++;
        result = rdcv_irq_span_begin(p.Inventory[1].Controller, &r);
        CHECK(result == RDCV_OK && r.Slot &&
              reservations[r.Slot - 1].maximum == p.Inventory[1].IfOffUs,
              "0115 larger IRQ reserves its own cap after proved service");
        if (r.Slot) {
            fake_advance(110);
            rdcv_irq_span_end(p.Inventory[1].Controller, &r);
        }
        CHECK(!elapsed_span_overruns && elapsed_limits.Status.Reason == reason,
              "0115 larger IRQ can finish beyond the smaller cap");
        service_interrupt_depth--;
        cpu_restore(flags);
        fake_advance(1000);
        service_irq0_serviced++;
        flags = cpu_save_cli();
        service_interrupt_depth++;
        result = rdcv_reserve_begin(RDCV_RESERVE_IRQ, p.Inventory[0].Controller, 110, &r);
        CHECK(result == RDCV_ERR_CLOCK && !r.Slot,
              "0115 explicit smaller IRQ cannot reserve above its own cap");
        if (r.Slot) rdcv_reserve_end(&r);
        result = rdcv_reserve_begin(RDCV_RESERVE_IRQ, p.Inventory[1].Controller, 110, &r);
        CHECK(result == RDCV_OK && r.Slot,
              "0115 explicit larger IRQ can reserve above the smaller cap");
        if (r.Slot) rdcv_reserve_end(&r);
        result = rdcv_irq_span_begin(p.Inventory[0].Controller, &r);
        CHECK(result == RDCV_OK && r.Slot,
              "0115 smaller IRQ can reserve again after proved service");
        if (r.Slot) {
            fake_advance(110);
            rdcv_irq_span_end(p.Inventory[0].Controller, &r);
        }
        CHECK(elapsed_span_overruns == 1 && rdcv_clock_closing(),
              "0115 smaller IRQ exit latches an overrun inside the larger cap");
        service_interrupt_depth--;
        cpu_restore(flags);
    } else {
        fake_pic_mask = 1;
        CHECK(rdcv_reserve_begin(RDCV_RESERVE_SYNC, 0, p.CallbackUs, &r) == RDCV_OK && r.Slot,
              "0115 controller zero can use its own small inventory extent");
        if (r.Slot) rdcv_reserve_end(&r);
        CHECK(rdcv_reserve_set(RDCV_RESERVE_SYNC, p.CallbackUs, &r) == RDCV_ERR_CLOCK && !r.Slot,
              "0115 pump uses the full set extent even when controller zero would fit");
        if (r.Slot) rdcv_reserve_end(&r);
    }
    fake_pic_mask = 0;
}

static u32 interval_delay_at, interval_step_at;

/* IF-enabled model reference, with independent bracket length and position. */
static int interval_reference(void *context, u32 us[2])
{
    if (witness_requests + 1 == interval_delay_at) fake_advance(7);
    if (!witness_reference(context, us)) return 0;
    if (interval_step_at && witness_requests >= interval_step_at) us[0] += 40;
    return 1;
}

/* IF-enabled control. The periodic case lengthens only its own pair. */
static void test_primary_interval(int mode, int disagree)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    RDCV_ELAPSED sample;
    int result;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.ContinuityRead = interval_reference;
    interval_delay_at = interval_step_at = 0;
    if (!service_admit(p)) {
        CHECK(0, "0115 primary interval fixture qualifies");
        return;
    }
    fake_tsc_read_us = 0;
    CHECK(rdcv_clock_stamp(&sample) == RDCV_OK, "0115 primary interval retains a short pair");
    fake_advance(100);
    interval_delay_at = witness_requests + (mode == 2 ? 2 : 1);
    if (disagree) interval_step_at = interval_delay_at;
    if (mode == 0) result = rdcv_elapsed_read(&sample);
    else if (mode == 1) result = rdcv_clock_stamp(&sample);
    else result = rdcv_clock_check_live();
    CHECK(service_limits(limits), "0115 primary interval reports clock limits");
    if (disagree) {
        CHECK(limits.Status.State == RDCV_CLOCK_CLOSING &&
              limits.Status.Reason == RDCV_CLOCK_NO_CONTINUITY,
              "0115 disjoint primary intervals latch loss of continuity");
    } else {
        CHECK(result == RDCV_OK && limits.Status.Reason == 0 &&
              elapsed_pair.uncertainty >= 7 + p.ReferenceErrorUs,
              mode == 0 ? "0115 scalar accepts a longer primary bracket" :
              mode == 1 ? "0115 stamp accepts a longer primary bracket" :
                          "0115 periodic sample accepts a longer primary bracket");
    }
}

static u32 primary_edge_irq_us;

/* IF enabled after the primary bracket and before the snapshot CLI. */
static void primary_edge_irq(void)
{
    RDCV_RESERVATION irq = {0};
    u32 flags, began;
    fake_before_cli = NULL;
    flags = cpu_save_cli();
    service_interrupt_depth++;
    if (rdcv_irq_span_begin(1, &irq) == RDCV_OK) {
        began = fake_us;
        fake_advance(40);
        rdcv_irq_span_end(1, &irq);
        primary_edge_irq_us = fake_us - began;
    }
    service_interrupt_depth--;
    cpu_restore(flags);
}

static int primary_edge_armed;

/* IF enabled. The next saved-flags CLI follows the closing TSC sample. */
static int primary_edge_reference(void *context, u32 words[2])
{
    int valid = witness_reference(context, words);
    if (primary_edge_armed) {
        primary_edge_armed = 0;
        fake_before_cli = primary_edge_irq;
    }
    return valid;
}

/* IF-enabled scalar or stamp with an admitted IRQ after the pair. */
static void test_primary_snapshot_irq(int stamp)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_ELAPSED before, after;
    int result;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    p.AnchorErrorUs = 24;
    p.ContinuityRead = primary_edge_reference;
    primary_edge_armed = 0;
    if (!service_admit(p)) {
        CHECK(0, "0115 primary edge fixture qualifies");
        return;
    }
    fake_tsc_read_us = 0;
    CHECK(rdcv_elapsed_read(&before) == RDCV_OK, "0115 primary edge retains the initial pair");
    fake_advance(100);
    primary_edge_irq_us = 0;
    primary_edge_armed = 1;
    result = stamp ? rdcv_clock_stamp(&after) : rdcv_elapsed_read(&after);
    CHECK(primary_edge_irq_us == 40 && !fake_before_cli,
          "0115 admitted IRQ runs after the primary pair");
    CHECK(result == RDCV_OK && !rdcv_clock_closing(),
          stamp ? "0115 stamp accepts IRQ after its primary bracket" :
                  "0115 scalar accepts IRQ after its primary bracket");
    if (!stamp && result == RDCV_OK)
        CHECK(after.ClockFine[0] - before.ClockFine[0] == 140,
              "0115 scalar position includes the post-bracket IRQ");
}

static u32 stall_irq_after, stall_irq_us;

/* At an IF-enabled restore edge, simulate delivery of an admitted IRQ span. */
static void stall_restore_irq(void)
{
    RDCV_RESERVATION irq = {0};
    u32 flags, began;
    if (fake_stall_spin_reads <= stall_irq_after) return;
    fake_irq_hook = NULL;
    flags = cpu_save_cli();
    service_interrupt_depth++;
    if (rdcv_irq_span_begin(1, &irq) == RDCV_OK) {
        began = fake_us;
        fake_advance(40);
        rdcv_irq_span_end(1, &irq);
        stall_irq_us = fake_us - began;
    }
    service_interrupt_depth--;
    cpu_restore(flags);
}

/* IF-enabled caller in an admitted SYNC reservation. */
static void test_stall_restore_irq(void)
{
    RDCV_CLOCK_PROFILE p;
    RDCV_CLOCK_LIMITS limits;
    RDCV_RESERVATION r = {0};
    u32 began;
    start(RDCV_CLK_VTD);
    witness_profile(&p);
    if (!service_admit(p) ||
        rdcv_reserve_begin(RDCV_RESERVE_SYNC, 1, 300, &r) != RDCV_OK) {
        CHECK(0, "0115 interrupted TSC stall fixture admits the segment");
        return;
    }
    stall_irq_after = fake_stall_spin_reads;
    stall_irq_us = 0;
    fake_irq_hook = stall_restore_irq;
    began = fake_us;
    rdcv_stall_reserved(50);
    fake_irq_hook = NULL;
    CHECK(stall_irq_us >= 40 && fake_us - began >= 90 && fake_us - began < 120,
          "0115 stall restore admits a 40 us IRQ after the 50 us piece");
    rdcv_reserve_end(&r);
    CHECK(service_limits(limits) && limits.Status.Reason == 0,
          "0115 stall restore IRQ does not fault agreeing clocks");
}

/* IF-enabled host test control. Each fixture establishes its own context. */
int main(void)
{
    test_primary_snapshot_irq(0);
    test_primary_snapshot_irq(1);
    test_primary_interval(0, 0);
    test_primary_interval(1, 0);
    test_primary_interval(2, 0);
    test_primary_interval(0, 1);
    test_primary_interval(1, 1);
    test_primary_interval(2, 1);
    test_stall_restore_irq();
    test_reservation_end_reads(RDCV_RESERVE_SYNC);
    test_reservation_end_reads(RDCV_RESERVE_STOP);
    test_joint_scan_exit_stamp();
    test_retry_999_two_windows();
    test_primary_pair_reference_margin();
    test_retry_unattainable(0);
    test_retry_unattainable(1);
    test_retry_unattainable(2);
    test_exclusion_suffix(1, RDCV_OK);
    test_exclusion_suffix(6, RDCV_ERR_CLOCK);
    test_gap_deducts_edges();
    test_merged_edge_charge_once();
    test_bad_edge_profile(0, 10);
    test_bad_edge_profile(1, 10);
    test_bad_edge_profile(8, 8);
    test_retry_at_ceiling(0, 1);
    test_retry_at_ceiling(1, 1);
    test_retry_at_ceiling(2, 1);
    test_retry_at_ceiling(2, 0);
    test_retry_at_ceiling(3, 1);
    test_retry_at_ceiling(3, 0);
    test_retry_at_ceiling(4, 1);
    test_retry_at_ceiling(4, 0);
    test_retry_at_ceiling(5, 1);
    test_retry_at_ceiling(5, 0);
    test_retry_at_ceiling(6, 1);
    test_retry_at_ceiling(6, 0);
    test_retry_uses_last_end(0, 0);
    test_retry_uses_last_end(0, 1);
    test_retry_uses_last_end(1, 0);
    test_retry_foreign_at_candidate();
    test_witness_phase_age();
    test_verified_witness_endpoint();
    test_fractional_if_off();
    test_tsc_snapshot_hold_and_backstep();
    test_mixed_inventory_charge(1, 0, 1, 0);
    test_mixed_inventory_charge(1, 0, 0, 0);
    test_mixed_inventory_charge(1, 1, 1, 0);
    test_mixed_inventory_charge(1, 0, 1, 1);
    test_mixed_inventory_charge(1, 1, 1, 1);
    test_mixed_inventory_charge(0, 0, 1, 0);
    test_mixed_inventory_charge(0, 0, 0, 1);
    test_duplicate_irq_controller(0);
    test_duplicate_irq_controller(1);
    test_two_locks_pic_gap(150, 0);
    test_two_locks_pic_gap(30, 1);
    test_irq_wrapper_origin();
    test_stall_target_edge();
    test_retry_fault_handoff();
    test_lock_exit_edge();
    test_helper_exit_edge();
    test_gap_foreign_rounding(1050, 0);
    test_gap_foreign_rounding(1130, 1);
    test_synchronous_deadline_bound();
    test_stall_past_stop();
    test_if_enabled_retry();
    test_second_exclusion_exit(0);
    test_second_exclusion_exit(1);
    test_evidence_edge();
    test_evidence_edge_refusal();
    test_merged_profile(0);
    test_merged_profile(1);
    test_merged_profile(2);
    test_merged_profile(3);
    test_merged_profile(4);
    test_pic_gap(0, 0, 130, 1);
    test_pic_gap(0, 0, 108, 0);
    test_pic_gap(1, 0, 130, 0);
    test_pic_gap(0, 1, 130, 0);
    test_helper_own_maximum();
    test_stop_before_handoff();
    test_zero_stall();
    test_fence_lost_readback();
    test_expired_scalar_progress();
    test_reference_epoch_wrap();
    test_zero_address_header(0);
    test_zero_address_header(1);
    test_zero_address_header(2);
    test_zero_address_header(3);
    test_zero_address_header(4);
    test_zero_address_header(5);
    test_public_recovery_refusal();
    test_stop_segment(0);
    test_stop_segment(1);
    test_stop_segment(2);
    test_stop_segment(3);
    test_stop_segment(4);
    test_stop_segment(5);
    test_witness_expiry_margin();
    test_irq_depth_limit();
    test_irq_merged_overrun();
    test_stall_initial_loss();
    test_unobserved_stall(0);
    test_unobserved_stall(1);
    test_deadline_tick_limit();
    test_deadline_tail_proof(0);
    test_deadline_tail_proof(1);
    test_deadline_tail_proof(2);
    test_deadline_tail_proof(3);
    test_deadline_tail_proof(4);
    test_deadline_tail_proof(5);
    test_deadline_tail_proof(6);
    test_pending_origin();
    test_pending_live_retry();
    test_clock_binding(8);
    test_helper_exclusion(0);
    test_helper_exclusion(1);
    test_irq_reservation_edges(0);
    test_irq_reservation_edges(1);
    test_witness_position_edge();
    test_bridge_near_anchor(0);
    test_bridge_near_anchor(1);
    test_tail_dominates_arm();
    test_deadline_tail_proof(7);
    test_prospective_segment(0, 0, 0);
    test_prospective_segment(1, 0, 0);
    test_prospective_segment(0, 1, 0);
    test_prospective_segment(1, 1, 0);
    test_prospective_segment(0, 0, 1);
    test_prospective_segment(1, 1, 1);
    test_short_reserved_lock();
    test_recorded_leg_constants();
    test_combined_exclusions();
    test_primary_context_guard(0);
    test_primary_context_guard(1);
    test_primary_context_guard(2);
    test_service_sample_bracket();
    test_service_physical_identity();
    test_service_closed_pit(0);
    test_service_closed_pit(1);
    test_service_vtd_plateau();
    test_service_stop_hard_expiry(0);
    test_service_stop_hard_expiry(1);
    test_service_vtd_drift(0);
    test_service_vtd_drift(1);
    test_service_vtd_rebases();
    test_service_pit_rebases();
    test_service_unreserved_stall();
    test_service_interrupted_stall();
    test_service_fraction_limits();
    test_service_closed_wrap();
    test_service_reserve_limit(0);
    test_service_reserve_limit(1);
    test_service_system_arithmetic();
    test_service_reference_bounds();
    test_service_duplicate_vtd();
    test_service_stop_clock();
    test_service_tsc_order(0);
    test_service_tsc_order(1);
    test_service_preflight();
    test_service_anchor_deadline();
    test_service_stall_fault(0);
    test_service_stall_fault(1);
    test_service_stall_fault(2);
    test_service_stall_fault(3);
    test_service_stall_fault(4);

    test_reservation_stack();
    test_reservation_merge(0);
    test_reservation_merge(1);
    test_irq0_word(10, 11, 2, RDCV_ERR_CLOCK);
    test_irq0_word(0xFFFFFFFFUL, 1, 2, RDCV_OK);
    test_irq0_word(10, 10, 1, RDCV_ERR_CLOCK);
    test_irq0_word(10, 9, 1, RDCV_ERR_CLOCK);
    test_irq0_after_end();
    test_irq0_consumed_once();
    test_irq_with_if_enabled(0, 0);
    test_irq_with_if_enabled(1, 0);
    test_irq_with_if_enabled(1, 1);
    test_irq_split_end_if_clear();
    test_live_stall_chain();
    test_live_stall_wait_count(0);
    test_live_stall_wait_count(1);
    test_lock_hold_inventory();
    test_service_word_mismatch();
    test_bad_irq0_profile(0);
    test_bad_irq0_profile(1);
    test_bad_irq0_profile(2);
    test_bad_irq0_profile(3);
    test_reservation_merge_recovery(0);
    test_reservation_merge_recovery(1);
    test_reserved_lock(0);
    test_reserved_lock(1);
    test_reserved_stall(0);
    test_reserved_stall(1);
    test_reserved_stall(2);
    test_reserved_stall(3);
    test_reserved_stall(4);
    test_tsc_witness();
    test_tsc_witness_skew();
    test_tsc_witness_refusal();
    test_paired_recovery_endpoint();
    test_calibration_pair_step();
    test_tsc_witness_wrap();
    test_pci_fence(0);
    test_pci_fence(1);
    test_pci_fence(2);
    test_pci_fence(3);
    test_pci_fence_host_defect();
    {
        int mode;
        for (mode = 0; mode < 8; mode++) test_clock_binding(mode);
        for (mode = 0; mode < 5; mode++) test_clock_handoff_admission(mode);
        for (mode = 0; mode < 3; mode++) test_clock_handoff(mode);
    }
    test_service_fake();
    test_service_profile(0x0300, 0);
    test_service_profile(0x0300, 1);
    test_service_profile(0x030A, 0);
    test_service_reconcile(1);
    test_service_reconcile(0);
    test_service_backstep();
    test_service_rate(3014.4, 0, 0, 1);
    test_service_rate(2985.6, 0, 0, 1);
    test_service_rate(3014.85, 0, 0, 0);
    test_service_rate(2985.15, 0, 0, 0);
    test_service_rate(3012.0, 1, 0, 1);
    test_service_rate(2988.0, 1, 0, 1);
    test_service_rate(3018.0, 1, 0, 0);
    test_service_rate(2982.0, 1, 0, 0);
    test_service_rate(3024.0, 1, 1, 0);
    test_service_rate(2976.0, 0, 1, 0);
    test_service_expiry(0);
    test_service_expiry(1);
    test_service_sleep(1);
    test_service_sleep(0);
    test_service_output_wrap();
    test_service_stall(0x0300);
    test_service_stall(0x030A);
    (void)fake_run_ms;
    test_vtd_arith();
    test_vtd_back();
    test_vtd_stall();
    test_sys_basics();
    test_sys_stall();
    test_sys_ints_off();
    test_sys_rate_irq();
    test_sys_tsc();
    test_sys_rate_stands();
    test_sys_rate_clock();
    test_sys_step();
    test_budget();
    test_advances();
    test_check();
    test_vtd_kept();
    test_tsc();
    printf("test_vxd_clock: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
