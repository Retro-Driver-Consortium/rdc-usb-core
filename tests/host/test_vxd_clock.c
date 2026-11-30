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
   counts with no step above 2, failing at 94, on a step of 3 and on its bound of
   reads, logged each way. Exit 0 when every check holds. */
#include "vxdfake/all.h"

static u32 c_level, c_chk_level;
static char c_line[512], c_chk[512], c_all[8192];
static u32 sc_every, sc_after;

/* the last line, the last line of the check's tries, and every line; once a try
   of the check has passed, Get_System_Time (sc_fn) steps each sc_after reads, if
   set, for the stalls' rate taken after it */
static void c_logf(u32 level, const char *fmt, ...)
{
    va_list ap;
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
    CHECK(check_with(100, 0, 0, 1990) == 1, "a count each 1,990 reads: within the bound, passed");
    /* each try begins at another phase of the count: 2,010 reads a count reaches
       100 counts within the bound from some phases, 2,100 from none */
    CHECK(check_with(100, 0, 0, 2100) == 0, "a count each 2,100 reads: past the bound of 200,000 reads, failed");
    CHECK(strstr(c_chk, "200000 reads: failed") != NULL, "logged with its reads");
    fake_sys_frozen = 1;
    fake_sys_hold = 3;
    start(RDCV_CLK_SYSTIME);
    fake_sys_frozen = 1;
    CHECK(rdcv_clock_check() == 0, "a count standing still: failed on the bound");
    CHECK(strstr(c_chk, "0 counts, 0 values seen") != NULL, "logged");
    fake_sys_frozen = 0;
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

int main(void)
{
    (void)fake_timers_of;       /* the fake's time-outs, not used here */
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
