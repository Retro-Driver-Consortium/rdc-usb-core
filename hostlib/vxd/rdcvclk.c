/* rdcvclk.c - the VxD helpers' clock: VTD's real time, and Get_System_Time for
   Windows 3.0, with their stalls and the Windows 3.0 check (design record 0035,
   section 3.3).

   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

   Source fingerprints for the rdc-usb-windows files as moved:
   src/vxd/rdcuvxd.c
     SHA-256 f63722bc3bb9c5141e5c2597c2599f768ecc04de90d925192f09ee0ef5f8a68e
     Git blob e89bcebeda54e8ac65a7e17f3febf9c128558984

   VTD's arithmetic is moved from rdc-usb-windows's src/vxd/rdcuvxd.c (record 0035 snapshot), every line placed in
   scripts/arrival/vxdhost-ranges.json; the dispatch by the clock chosen and
   Get_System_Time's rules are written new, to rdc-usb-dos's record 0010, section
   6.2, and are built only with RDCV_WIN3, so that a Windows 95 host compiles VTD's
   clock alone, as it is today.

   Every function here may be called with interrupts on or off. With RDCV_WIN3,
   rdcv_clock_check requires interrupts on and fails at once with them off. */
#include "rdcvlib.h"
#include "rdcvcpu.h"

static u32 kind;                /* RDCV_CLK_*: VTD unless rdcv_clock_init chose another */
static int vtd_kept;            /* VTD was chosen: it is there, a later choice notwithstanding */
static u32 tsc_pm;              /* the time-stamp counter's ticks a millisecond, rounded up, with
                                   its margin; 0: no counter confirms the waits (question 1258) */

/* ---- the clock: VTD_Get_Real_Time, 1,193,182 counts a second (rdc-usb-windows's
   record 0003, section 6.2). Its low dword wraps once an hour; every event reads
   it, so a difference of two reads never spans a wrap. A count that goes back (the
   timer's wrap not yet counted while interrupts were off) is taken as no time
   passed. ---- */
#define RT_PER_MS       1193UL
static u32 rt_last, rt_frac, ms_now;

static u32 vtd_ms(void)
{
    u32 f = cpu_save_cli(), now = vtd_real_time(), d = now - rt_last;
    if ((s32)d > 0) {
        rt_last = now;
        rt_frac += d;
        ms_now += rt_frac / RT_PER_MS;
        rt_frac %= RT_PER_MS;
    }
    cpu_restore(f);
    return ms_now;
}

/* VTD's stall (question 1209): in pieces of at most 50 us asked, each made with
   interrupts off, so that the timer's interrupt is not served inside it and a
   count held back cannot catch up there (question 940), and each summing only the
   count's forward steps between successive reads, so that a count going back (the
   timer wrapping while its interrupt waits) neither counts nor stops it. A piece
   that has summed n counts has lasted more than n - 1 counts of time, the count in
   progress at its first read not being whole; a count is taken at 1,193,182 a
   second, 1,193,181.67 rounded up. So a piece of 50 us sums 61 counts (59.66
   rounded up, and the one in progress), and the last piece of r us sums r x
   1,193,182 / 1,000,000 rounded up, and one more. The time between pieces is not
   counted, and no product overflows for any length of the u32 range. */
#define STALL_PIECE_US      50UL
#define STALL_PIECE_COUNTS  61UL

static void vtd_counts(u32 n)
{
    u32 f = cpu_save_cli(), got = 0, last = vtd_real_time(), now, d;
    while (got < n) {
        now = vtd_real_time();
        d = now - last;
        if ((s32)d > 0) got += d;
        last = now;
    }
    cpu_restore(f);
}

static void vtd_udelay(u32 us)
{
    for (; us > STALL_PIECE_US; us -= STALL_PIECE_US) vtd_counts(STALL_PIECE_COUNTS);
    if (us != 0) vtd_counts((us * 1193182UL + 999999UL) / 1000000UL + 1);
}

#ifdef RDCV_WIN3
/* ---- Get_System_Time: milliseconds since Windows started, VMM 3.00's only clock
   (rdc-usb-dos's record 0010, section 6.2). On Windows 3.0 it was read moving with
   interrupts off, as on Windows 3.1, but losing the timer's periods that passed
   while they were off (record 0035, section 13): neither standing still nor
   keeping the time. So below VMM 3.0Ah no stall reads it: a stall is made of the
   time-stamp counter's ticks where there is one, else of port 80h reads at a rate
   taken, both against Get_System_Time with interrupts on, once its check has
   passed (sys_rate; question 1302). ---- */
#define PORT80_PER_COUNT    2000UL      /* reads allowed for one count to pass */
#define CHECK_COUNTS        100         /* the check: 100 counts ... */
#define CHECK_SEEN          95          /* ... at least 95 values seen ... */
#define CHECK_STEP          2           /* ... no step above 2 */
#define CHECK_READS         (CHECK_COUNTS * PORT80_PER_COUNT)
#define ADVANCE_READS       (20 * PORT80_PER_COUNT)

/* the stalls' rate (question 1302): port 80h reads a millisecond, 1,000 (the
   microsecond a read the record took) until sys_rate takes it, then twice the
   reads counted over 100 of Get_System_Time's counts less three with interrupts
   on, in rounds of 256 reads between reads of the clock: an interrupt served in a
   round lengthens it, so the reads counted are no more than a millisecond's
   without one, the doubling covering interrupts that took up to half the time;
   the counts less three covering the clock's steps of up to 2 at each end and a
   round's part. Held at RATE_PM_MAX, beyond any machine, so that no product of a
   stall's piece overflows. The counter's rate, where CPUID reports it, is taken
   over the same counts (tsc_pm), its first read made before the read of the clock
   that showed the window's first change, its last after the read that ended it,
   so that an interrupt between a read of the clock and one of the counter only
   adds ticks. Every change of the clock in a window must be a step of 1 or 2, as
   the check allows, else the window is dropped (a count that went back, or caught
   up a period at once; on Windows 3.0 at Device_Init a step of 3 or more was read
   now and then); the rate is taken over two windows kept, at most six begun, and
   the larger of each kept, so that a count caught up in steps the check allows
   over one window, which makes that window's rates low, does not set them alone;
   one caught up so over both still makes them low, a stated limit. */
#define RATE_ROUND          256UL       /* port 80h reads between two reads of the clock */
#define RATE_COUNTS         100UL       /* the counts a window is taken over */
#define RATE_LESS           3UL         /* taken off them */
#define RATE_ROUNDS_COUNT   1024UL      /* rounds allowed for one count to pass */
#define RATE_ROUNDS_MAX     (RATE_COUNTS * RATE_ROUNDS_COUNT)   /* rounds allowed a window */
#define RATE_WINDOWS        2
#define RATE_WINDOWS_MAX    6           /* windows begun for the two, those dropped counted */
#define RATE_PM_MAX         4000000UL
static u32 port80_pm = 1000;
static u32 port80_logged;

static void port80_round(void)
{
    u32 n;
    for (n = 0; n < RATE_ROUND; n++) inb(0x80);
}

/* one window, from the clock's next change to the first read 100 counts after it:
   the reads a millisecond (not doubled) in *per and the counter's ticks in *ticks
   (0 when not taken); 1 when taken, -1 when the clock stepped other than by 1 or 2
   (the window dropped), 0 when it stood still past the bound */
static int rate_window(int tsc, u32 *per, u32 *ticks)
{
    u32 g, ga, gb, n, rounds = 0, a[2] = { 0, 0 }, b[2], lo, hi, d;
    g = vmm_system_time();
    for (n = 0;; n++) {
        if (n >= RATE_ROUNDS_COUNT * RATE_ROUND) return 0;
        if (tsc) cpu_tsc(a);
        if ((ga = vmm_system_time()) != g) break;
        inb(0x80);
    }
    if (ga - g > CHECK_STEP) return -1;
    for (gb = ga, n = 0; gb - ga < RATE_COUNTS;) {
        if (++rounds > RATE_ROUNDS_MAX) return 0;
        port80_round();
        g = vmm_system_time();
        if (g == gb) {
            if (++n >= RATE_ROUNDS_COUNT) return 0;
            continue;
        }
        if (g - gb > CHECK_STEP) return -1;
        n = 0;
        gb = g;
    }
    *ticks = 0;
    if (tsc) {
        cpu_tsc(b);
        lo = b[0] - a[0];
        hi = b[1] - a[1] - (b[0] < a[0] ? 1 : 0);
        d = gb - ga - RATE_LESS;
        if (hi == 0 && lo >= d) *ticks = lo / d + (lo % d != 0);
    }
    d = gb - ga - RATE_LESS;
    *per = rounds * RATE_ROUND / d + (rounds * RATE_ROUND % d != 0);
    return 1;
}

/* the rates, below VMM 3.0Ah only, published only once every window has passed;
   0 when one failed (the rates left as they were) */
static int sys_rate(void)
{
    u32 per = 0, tpm = 0, p, t, w, good = 0;
    int tsc = (cpu_id_flip() & 0x200000UL) && (cpu_id1_edx() & 0x10UL), r;
    for (w = 0; good < RATE_WINDOWS; w++) {
        if (w >= RATE_WINDOWS_MAX) return 0;
        r = rate_window(tsc, &p, &t);
        if (r == 0) return 0;
        if (r < 0) continue;
        good++;
        if (p > per) per = p;
        if (t > tpm) tpm = t;
    }
    port80_pm = per > RATE_PM_MAX / 2 ? RATE_PM_MAX : per * 2;
    if (tpm != 0) tsc_pm = tpm + tpm / 512 + 1;
    if (tsc_pm != 0)
        rdcv_host->logf(RDCV_LOG_INFO, "vxd: clock: over %u windows of %u counts of Get_System_Time, the time-stamp "
                        "counter, %u ticks a millisecond, confirms the waits and makes the stalls\n", RATE_WINDOWS,
                        RATE_COUNTS, tsc_pm);
    else
        rdcv_host->logf(RDCV_LOG_INFO, "vxd: clock: over %u windows of %u counts of Get_System_Time, %u port 80h reads "
                        "a millisecond, twice taken for the stalls; %s: the waits read the clock alone\n", RATE_WINDOWS,
                        RATE_COUNTS, port80_pm, tsc ? "the time-stamp counter's rate not taken" : "no time-stamp counter");
    return 1;
}

/* n reads of port 80h, each round's count no product of more than a millisecond's */
static void port80_reads(u32 us)
{
    u32 n;
    rdcv_stats.stall_80++;
    if (!port80_logged) {
        port80_logged = 1;
        rdcv_host->logf(RDCV_LOG_INFO, "vxd: clock: a stall made of port 80h reads, %u a millisecond\n", port80_pm);
    }
    for (; us >= 1000; us -= 1000)
        for (n = port80_pm; n != 0; n--) inb(0x80);
    for (n = (us * port80_pm + 999) / 1000; n != 0; n--) inb(0x80);
}

/* the counter's ticks for us microseconds, in pieces of at most a millisecond, a
   microsecond's ticks taken rounded up; the time between pieces not counted. The
   low dword alone: a piece is far below its wrap. */
static void tsc_udelay(u32 us)
{
    u32 tpus = tsc_pm / 1000 + (tsc_pm % 1000 != 0), piece, need, t0[2], t[2];
    for (; us != 0; us -= piece) {
        piece = us > 1000 ? 1000 : us;
        need = piece * tpus;
        cpu_tsc(t0);
        do cpu_tsc(t);
        while (t[0] - t0[0] < need);
    }
}

/* below VMM 3.0Ah, interrupts on or off: the counter's ticks where its rate was
   taken, else port 80h reads at the rate taken; Get_System_Time not read
   (question 1302) */
static void sys_udelay(u32 us)
{
    if (tsc_pm != 0) tsc_udelay(us);
    else port80_reads(us);
}

/* a wait's step: with interrupts off a stall of 50 us, counted by the wait as the
   clock standing still (rdcv_clock_stands); with them on until the count changes */
static void sys_step(void)
{
    u32 t0, n;
    if (!(cpu_flags() & 0x200)) {
        sys_udelay(50);
        return;
    }
    t0 = vmm_system_time();
    for (n = 0; vmm_system_time() == t0 && n < PORT80_PER_COUNT; n++) inb(0x80);
}

/* whether a wait counts its own steps: on Get_System_Time below VMM 3.0Ah with
   interrupts off, each step a stall of 50 us (sys_step), the clock's own moves
   counted beside them as long as the timer's request does not stand (rdcvexec.c),
   for it moves with interrupts off but loses the periods that pass (question
   1302). From VMM 3.0Ah on, Get_System_Time "must call the timer device to update
   the clock" (the Windows 3.1 kit's reference), and on Windows 3.1 it was read
   moving with interrupts off, behind the time: there a wait's steps are counted
   only while the timer's request stands, each on VTD's forward steps, as on VTD's
   clock (question 1259). */
int rdcv_clock_stands(void)
{
    return kind == RDCV_CLK_SYSTIME && !rdcv_clock_has_vtd() && !(cpu_flags() & 0x200);
}

/* whether the count moves here (Device_Init on 3.0 is to be read, rdc-usb-dos's
   record 0010, section 6.2, item 18) */
int rdcv_clock_advances(void)
{
    u32 t0 = vmm_system_time(), n;
    for (n = 0; n < ADVANCE_READS; n++) {
        if (vmm_system_time() != t0) return 1;
        inb(0x80);
    }
    return 0;
}

/* the check: 100 counts pass within the bound of reads, at least 95 values seen,
   no step above 2; made up to three times, passed at the first that passes
   (question 1260): a read held back by an interrupt or by the machine shows as one
   long step with fewer values seen, which the next check need not meet again,
   while a count that steps by more than 2 fails each */
#define CHECK_TRIES         3
static int check_once(u32 t)
{
    u32 t0 = vmm_system_time(), last = t0, now, seen = 0, step = 0, n;
    int ok;
    for (n = 0; n < CHECK_READS; n++) {
        now = vmm_system_time();
        if (now != last) {
            seen++;
            if (now - last > step) step = now - last;
            last = now;
            if (now - t0 >= CHECK_COUNTS) break;
        }
        inb(0x80);
    }
    ok = n < CHECK_READS && seen >= CHECK_SEEN && step <= CHECK_STEP;
    rdcv_host->logf(ok || t + 1 < CHECK_TRIES ? RDCV_LOG_INFO : RDCV_LOG_ERR, "vxd: clock: Get_System_Time checked "
                    "(%u of %u): %u counts, %u values seen, longest step %u, %u reads: %s\n", t + 1, CHECK_TRIES, last - t0,
                    seen, step, n, ok ? "passed" : "failed");
    return ok;
}

/* below VMM 3.0Ah a try passes only once the stalls' rate is taken after it
   (sys_rate), which needs the clock to move on. Made with interrupts on only: with
   them off the count loses the timer's periods (question 1302), so the check
   fails at once, interrupts left as they are. */
int rdcv_clock_check(void)
{
    u32 t;
    if (!(cpu_flags() & 0x200)) {
        rdcv_host->logf(RDCV_LOG_ERR, "vxd: clock: Get_System_Time's check asked with interrupts off: failed\n");
        return 0;
    }
    for (t = 0; t < CHECK_TRIES; t++) {
        if (!check_once(t)) continue;
        if (rdcv_clock_has_vtd() || sys_rate()) return 1;
        rdcv_host->logf(t + 1 < CHECK_TRIES ? RDCV_LOG_INFO : RDCV_LOG_ERR, "vxd: clock: Get_System_Time stood "
                        "still, or stepped other than by 1 or 2 in five windows, while the stalls' rate was taken (%u "
                        "of %u): failed\n", t + 1, CHECK_TRIES);
    }
    return 0;
}
#else
int rdcv_clock_stands(void)
{
    return 0;
}

int rdcv_clock_advances(void)
{
    return 1;
}

int rdcv_clock_check(void)
{
    return 1;
}
#endif

/* the clock the waits read; VTD's being chosen also says that VTD_Get_Real_Time is
   there, which a later choice of Get_System_Time (a host's own, after
   rdcv_prepare) does not undo, so that the stalls and the steps keep VTD's
   forward steps (question 1259) */
void rdcv_clock_init(u32 k)
{
    kind = k;
    if (k == RDCV_CLK_VTD) vtd_kept = 1;
    rdcv_ms();
}

int rdcv_clock_has_vtd(void)
{
    return kind == RDCV_CLK_VTD || vtd_kept;
}

u32 rdcv_clock_kind(void)
{
    return kind;
}

u32 rdcv_ms(void)
{
#ifdef RDCV_WIN3
    if (kind == RDCV_CLK_SYSTIME) return vmm_system_time();
#endif
    return vtd_ms();
}

/* rdcv_ms, and VTD's counts beyond it, below 1,193 (0 on Get_System_Time), the two
   of one read */
u32 rdcv_clock_read(u32 *part)
{
    u32 f, ms;
#ifdef RDCV_WIN3
    if (kind == RDCV_CLK_SYSTIME) {
        *part = 0;
        return vmm_system_time();
    }
#endif
    f = cpu_save_cli();
    ms = vtd_ms();
    *part = rt_frac;
    cpu_restore(f);
    return ms;
}

/* rdcv_clock_read, and whether the timer's interrupt (IRQ 0) stood requested at
   the PIC, not yet served, when the count was read: VPICD_Get_IRQ_Complete_Status's
   VPICD_Stat_Phys_Req ("The physical interrupt request has been set"), asked after
   the count with interrupts off over both, so that a request set before the count
   was read is seen. A count read while that request stands may stand behind the
   time, and catch up once it is served (question 940). */
#define VPICD_STAT_PHYS_REQ     0x40UL
u32 rdcv_clock_sample(u32 *part, int *held)
{
    u32 f = cpu_save_cli(), ms = rdcv_clock_read(part);
    *held = (vpicd_irq_status(0) & VPICD_STAT_PHYS_REQ) != 0;
    cpu_restore(f);
    return ms;
}

u32 rdcv_fine(void)
{
#ifdef RDCV_WIN3
    if (kind == RDCV_CLK_SYSTIME) return vmm_system_time();
#endif
    return vtd_real_time();
}

u32 rdcv_fine_per_ms(void)
{
    return kind == RDCV_CLK_SYSTIME ? 1 : RT_PER_MS;
}

/* a stall, and a wait's step: on VTD's forward steps wherever VTD_Get_Real_Time
   is there, whichever clock the waits read (question 1259); below VMM 3.0Ah on
   the counter's ticks or port 80h reads at the rate taken (question 1302) */
void rdcv_udelay(u32 us)
{
#ifdef RDCV_WIN3
    if (!rdcv_clock_has_vtd()) {
        sys_udelay(us);
        return;
    }
#endif
    vtd_udelay(us);
}

void rdcv_step(void)
{
#ifdef RDCV_WIN3
    if (!rdcv_clock_has_vtd()) {
        sys_step();
        return;
    }
#endif
    vtd_udelay(50);
}

/* ---- the time-stamp counter, which confirms a wait's length on VTD (question
   1258). VTD's count was read, on Windows 3.1, standing a timer period behind the
   time after the timer's request held off past a period had been served, and
   catching up at a later interrupt, with no request standing in between: a wait
   begun on the count held back counts the catching up as time. The counter is not
   driven by the timer. Where CPUID reports it (EFLAGS's ID bit can be changed, and
   leaf 1's EDX has bit 4), and a clock is there to take its rate by,
   every wait also reads it and ends only once it too shows the length. Its rate:
   its ticks over a stall of 11,933 of VTD's counts made with interrupts off
   (vtd_counts), which has lasted more than 11,932 counts, 10.00015 ms, so that the
   ticks over ten are no fewer than a millisecond's; rounded up, and a 512th more
   and one, for the error of VTD's count against the time (a tenth of a per cent
   was allowed it in the readings, record 0035, section 13). A counter whose rate
   changes after it was taken (a processor that changes its speed) confirms a wait
   late where it slowed and, where it sped up, no less than the clock does alone.
   Without the counter the waits read their clock alone. Below VMM 3.0Ah, where
   VTD_Get_Real_Time is not there, its rate is taken against Get_System_Time once
   that clock's check has passed (sys_rate, question 1302), and nothing is done or
   logged here; there the counter also makes the stalls, so that one that sped up
   after its rate was taken makes them short (a stated limit). Quiet: no line where all is well (a host that forces VTD, whose log
   the move keeps as it was, record 0035, section 8); a rate not taken is logged
   always. ---- */
#define TSC_CAL_COUNTS      11933UL
#define TSC_CAL_MS          10UL

void rdcv_tsc_take(int quiet)
{
    u32 f, a[2], b[2], lo, hi;
    tsc_pm = 0;
#ifdef RDCV_WIN3
    if (!rdcv_clock_has_vtd()) return;
#endif
    if (!rdcv_clock_has_vtd() || !(cpu_id_flip() & 0x200000UL) || !(cpu_id1_edx() & 0x10UL)) {
        if (!quiet) rdcv_log("vxd: clock: no time-stamp counter: the waits read the clock alone\n");
        return;
    }
    f = cpu_save_cli();
    cpu_tsc(a);
    vtd_counts(TSC_CAL_COUNTS);
    cpu_tsc(b);
    cpu_restore(f);
    lo = b[0] - a[0];
    hi = b[1] - a[1] - (b[0] < a[0] ? 1 : 0);
    if (hi != 0 || lo < TSC_CAL_MS) {
        rdcv_host->logf(RDCV_LOG_ERR, "vxd: clock: the time-stamp counter's rate not taken (%x:%08x ticks in 10 ms): "
                        "the waits read the clock alone\n", hi, lo);
        return;
    }
    tsc_pm = lo / TSC_CAL_MS + (lo % TSC_CAL_MS != 0);
    tsc_pm += tsc_pm / 512 + 1;
    if (!quiet)
        rdcv_host->logf(RDCV_LOG_INFO, "vxd: clock: the time-stamp counter, %u ticks a millisecond, confirms the "
                        "waits\n", tsc_pm);
}

void rdcv_tsc_drop(void)
{
    tsc_pm = 0;
}

u32 rdcv_tsc_per_ms(void)
{
    return tsc_pm;
}

/* the counter's ticks since t (t[0] low, t[1] high), with the ticks carried in rem
   (below the rate), turned into whole milliseconds at the rate taken, the rest
   carried in rem; t set to now. A long division, a bit at a time, so that no
   division of 64 bits is asked of the compiler; held at 0FFFFFFFFh. */
u32 rdcv_tsc_ms(u32 *t, u32 *rem)
{
    u32 now[2], lo, hi, r = 0, q = 0, over = 0, i;
    cpu_tsc(now);
    lo = now[0] - t[0];
    hi = now[1] - t[1] - (now[0] < t[0] ? 1 : 0);
    t[0] = now[0];
    t[1] = now[1];
    lo += *rem;
    if (lo < *rem) hi++;
    for (i = 0; i < 64; i++) {
        r = (r << 1) | (hi >> 31);
        hi = (hi << 1) | (lo >> 31);
        lo <<= 1;
        over |= q >> 31;
        q <<= 1;
        if (r >= tsc_pm) {
            r -= tsc_pm;
            q |= 1;
        }
    }
    *rem = r;
    return over ? 0xFFFFFFFFUL : q;
}
