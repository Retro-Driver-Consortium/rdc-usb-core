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
#include "rdcvtime.h"
#include "rdcvcpu.h"

/* Record 0115's opt-in path is local to the Win3 build. */
#ifdef RDCV_WIN3
static u32 elapsed_epoch, elapsed_initialized;
static void el_stall(u32 us);
static int el_tsc_stall_selected(void);
static void elapsed_limits_reset(void);
static int el_snapshot(RDCV_ELAPSED *elapsed);
static int el_tsc_snapshot(RDCV_ELAPSED *elapsed, RDCV_ELAPSED *stamp);
#endif

static u32 contain_generation, contain_count;
static u32 contain_address[RDCV_DEFER_SLOTS];
static u32 contain_verified, contain_unverified, contain_gone;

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
#define ADVANCE_READS       (20 * PORT80_PER_COUNT)
#define CHECK_STILL         ADVANCE_READS   /* reads of port 80h with the count unchanged: it
                                           stands still. Counted from each change, not over the
                                           whole check, so that a fast read (down to 25 ns) does
                                           not end a moving count's check early. A step above
                                           CHECK_STEP ends the check at once (a count gone back
                                           is one), so it reads at most CHECK_COUNTS x this */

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
    u32 t0 = vmm_system_time(), last = t0, now, seen = 0, step = 0, n, still = 0;
    int ok;
    for (n = 0; still < CHECK_STILL; n++, still++) {
        now = vmm_system_time();
        if (now != last) {
            seen++;
            if (now - last > step) step = now - last;
            last = now;
            still = 0;
            if (step > CHECK_STEP || now - t0 >= CHECK_COUNTS) break;
        }
        inb(0x80);
    }
    ok = still < CHECK_STILL && seen >= CHECK_SEEN && step <= CHECK_STEP;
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

/* Initialization only, before delivery, with no contract lock. Clears the
   qualified epoch and the sticky opt-in. Choosing VTD also means VTD_Get_Real_Time is
   there, which a later choice of Get_System_Time (a host's own, after
   rdcv_prepare) does not undo, so that the stalls and the steps keep VTD's
   forward steps (question 1259) */
void rdcv_clock_init(u32 k)
{
#ifdef RDCV_WIN3
    elapsed_epoch = elapsed_initialized = 0;
    elapsed_limits_reset();
#endif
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
    RDCV_ELAPSED sample;
    if (elapsed_epoch) {
        (void)el_snapshot(&sample);
        return sample.ClockMs;
    }
    if (kind == RDCV_CLK_SYSTIME) return vmm_system_time();
#endif
    return vtd_ms();
}

/* Any context. Legacy returns the millisecond count and VTD remainder
   together. In a qualified epoch, return the coherent ClockMs and zero part. */
u32 rdcv_clock_read(u32 *part)
{
    u32 f, ms;
#ifdef RDCV_WIN3
    RDCV_ELAPSED sample;
    if (elapsed_epoch) {
        (void)el_snapshot(&sample);
        *part = 0;
        return sample.ClockMs;
    }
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

/* Any context allowed by the selected clock. In a qualified epoch use
   the snapshot, set held to zero and skip VPICD. Legacy samples the timer
   and whether its interrupt (IRQ 0) stood requested at
   the PIC, not yet served, when the count was read: VPICD_Get_IRQ_Complete_Status's
   VPICD_Stat_Phys_Req ("The physical interrupt request has been set"), asked after
   the count with interrupts off over both, so that a request set before the count
   was read is seen. A count read while that request stands may stand behind the
   time, and catch up once it is served (question 940). */
#define VPICD_STAT_PHYS_REQ     0x40UL
u32 rdcv_clock_sample(u32 *part, int *held)
{
    u32 f, ms;
#ifdef RDCV_WIN3
    if (elapsed_epoch) {
        *held = 0;
        return rdcv_clock_read(part);
    }
#endif
    f = cpu_save_cli();
    ms = rdcv_clock_read(part);
    *held = (vpicd_irq_status(0) & VPICD_STAT_PHYS_REQ) != 0;
    cpu_restore(f);
    return ms;
}

u32 rdcv_fine(void)
{
#ifdef RDCV_WIN3
    RDCV_ELAPSED sample;
    if (elapsed_epoch) {
        (void)el_snapshot(&sample);
        return sample.ClockFine[0];
    }
    if (kind == RDCV_CLK_SYSTIME) return vmm_system_time();
#endif
    return vtd_real_time();
}

u32 rdcv_fine_per_ms(void)
{
#ifdef RDCV_WIN3
    if (elapsed_epoch) return 1000;
#endif
    return kind == RDCV_CLK_SYSTIME ? 1 : RT_PER_MS;
}

/* Any context in the admitted span, including a held lock. A qualified
   epoch uses the profile's bounded pieces. Legacy uses VTD's forward steps
   wherever VTD_Get_Real_Time
   is there, whichever clock the waits read (question 1259); below VMM 3.0Ah on
   the counter's ticks or port 80h reads at the rate taken (question 1302) */
void rdcv_udelay(u32 us)
{
#ifdef RDCV_WIN3
    if (elapsed_epoch) {
        if (el_tsc_stall_selected()) rdcv_stall_reserved(us);
        else el_stall(us);
        return;
    }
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
    if (elapsed_epoch) {
        el_stall(50);
        return;
    }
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

#ifdef RDCV_WIN3
#define EL_PIT_HZ 1193182UL
#define EL_SECOND 1000000UL
#define EL_HALF   0x80000000UL
#define EL_RATE_DEN 1000UL

typedef struct { u32 lo, hi; } EL_WORDS;
typedef struct {
    RDCV_RESERVATION *handle;
    EL_WORDS start;
    u32 maximum, kind;
    int excludes;
} EL_RESERVATION;

static EL_RESERVATION reservations[RDCV_RESERVE_DEPTH];
static u32 reservation_depth, irq_reservation_depth, exclusion_depth;
static EL_WORDS merged_start;
static volatile EL_WORDS merged_end;
static volatile u32 merged_revision;
static volatile u32 merged_opportunity;
static volatile u32 merged_serviced;
static u32 merged_active;
static volatile int merged_pic_clear;
static EL_WORDS exclusion_start[RDCV_RESERVE_DEPTH];
static u32 exclusion_maximum[RDCV_RESERVE_DEPTH];
static EL_RESERVATION *exclusion_callback[RDCV_RESERVE_DEPTH];
static EL_WORDS scalar_tsc, scalar_last_tsc;
static int scalar_expired;
static volatile int merged_open, merged_end_seen;
static u32 reserved_lock_depth;
static EL_WORDS reserved_lock_start;
typedef struct {
    EL_WORDS reference, tsc, tsc_end;
    u32 uncertainty;
} EL_PAIR;
static EL_PAIR elapsed_pair;
static EL_WORDS elapsed_callout, elapsed_check_ref;
static u32 clock_entries, clock_generation;
static int handoff_owed, handoff_claimed;

typedef struct {
    EL_WORDS us;
    u32 frac;                       /* numerator over EL_PIT_HZ */
} EL_TIME;

static EL_TIME scalar_position;

typedef struct {
    EL_WORDS tsc, ticks, pending_ref;
    u32 ref, ref_hi, raw, tsc_skew;
    int pending;
    RDCV_CLOCK_EVIDENCE evidence;
} EL_SAMPLE;

/* Any context with stable source and destination samples. */
static void el_sample_copy(EL_SAMPLE *dst, const EL_SAMPLE *src)
{
    dst->tsc.lo = src->tsc.lo;
    dst->tsc.hi = src->tsc.hi;
    dst->ticks.lo = src->ticks.lo;
    dst->ticks.hi = src->ticks.hi;
    dst->pending_ref.lo = src->pending_ref.lo;
    dst->pending_ref.hi = src->pending_ref.hi;
    dst->pending = src->pending;
    dst->ref = src->ref;
    dst->ref_hi = src->ref_hi;
    dst->raw = src->raw;
    dst->tsc_skew = src->tsc_skew;
    dst->evidence.Flags = src->evidence.Flags;
    dst->evidence.ServiceGeneration = src->evidence.ServiceGeneration;
    dst->evidence.ServicedTicks[0] = src->evidence.ServicedTicks[0];
    dst->evidence.ServicedTicks[1] = src->evidence.ServicedTicks[1];
    dst->evidence.PhaseUs = src->evidence.PhaseUs;
    dst->evidence.PhaseUncertaintyUs = src->evidence.PhaseUncertaintyUs;
}

/* Any context with a stable paired endpoint. */
static void el_pair_copy(EL_PAIR *dst, const EL_PAIR *src)
{
    dst->reference.lo = src->reference.lo;
    dst->reference.hi = src->reference.hi;
    dst->tsc.lo = src->tsc.lo;
    dst->tsc.hi = src->tsc.hi;
    dst->tsc_end.lo = src->tsc_end.lo;
    dst->tsc_end.hi = src->tsc_end.hi;
    dst->uncertainty = src->uncertainty;
}

typedef struct {
    EL_SAMPLE first, last;
    u32 duration, uncertainty;
} EL_WINDOW;

static RDCV_CLOCK_PROFILE elapsed_profile;
static RDCV_CLOCK_LIMITS elapsed_limits;
static EL_SAMPLE elapsed_anchor, elapsed_candidate, elapsed_window;
static EL_TIME elapsed_position;
static EL_WORDS elapsed_reference, published_ms, elapsed_last_tsc, elapsed_origin;
static EL_WORDS elapsed_proved_ref, elapsed_origin_tsc;
static EL_TIME elapsed_proved_position;
static RDCV_ELAPSED elapsed_published;

/* Any context under saved flags. Copy the published values together. */
static void el_elapsed_copy(RDCV_ELAPSED *dst)
{
    dst->ClockMs = elapsed_published.ClockMs;
    dst->ClockFine[0] = elapsed_published.ClockFine[0];
    dst->ClockFine[1] = elapsed_published.ClockFine[1];
    dst->ClockUnits = elapsed_published.ClockUnits;
}
static EL_SAMPLE elapsed_previous;
static u32 elapsed_diagnostic;
static EL_WORDS elapsed_diagnostic_end, elapsed_recovery_ref;
static EL_WORDS elapsed_closing_ref, elapsed_stop_last;
static int elapsed_closing_catchup;
static u32 elapsed_ref, elapsed_check, elapsed_service, elapsed_candidate_valid, elapsed_recovery;
static volatile u32 elapsed_span_overruns;
static u32 elapsed_window_valid;
static u32 nominal_rate_num, nominal_rate_den;
typedef struct {
    u32 maximum, vendor[3], identity, extended, features, invariant;
    u32 hypervisor[3];
} EL_CPU;
static EL_CPU elapsed_cpu;

/* Any IF, interrupt or lock context after clock qualification. */
static int el_tsc_stall_selected(void)
{
    return elapsed_profile.WitnessSource == RDCV_SOURCE_TSC;
}

/* IF-enabled control. A stable feature signature is necessary for continuity;
    an invariant TSC bit alone supplies neither profile proof nor sleep proof. */
static int el_cpu_signature(EL_CPU *signature)
{
    if (!(cpu_id_flip() & 0x200000UL)) return 0;
#ifdef RDCV_CPU_CLOCK_CPUID
    {
        u32 regs[4];
        cpu_clock_cpuid(0, regs);
        if (regs[0] < 1) return 0;
        signature->maximum = regs[0];
        signature->vendor[0] = regs[1];
        signature->vendor[1] = regs[2];
        signature->vendor[2] = regs[3];
        cpu_clock_cpuid(1, regs);
        if (!(regs[3] & 0x10UL)) return 0;
        signature->identity = regs[0];
        signature->extended = regs[2];
        signature->features = regs[3];
        signature->hypervisor[0] = signature->hypervisor[1] = signature->hypervisor[2] = 0;
        if (signature->extended & 0x80000000UL) {
            cpu_clock_cpuid(0x40000000UL, regs);
            if (regs[0] >= 0x40000000UL) {
                signature->hypervisor[0] = regs[1];
                signature->hypervisor[1] = regs[2];
                signature->hypervisor[2] = regs[3];
            }
        }
        signature->invariant = 0;
        cpu_clock_cpuid(0x80000000UL, regs);
        if (regs[0] >= 0x80000007UL) {
            cpu_clock_cpuid(0x80000007UL, regs);
            signature->invariant = regs[3] & 0x100UL;
        }
    }
#else
    if (!(cpu_id1_edx() & 0x10UL)) return 0;
    signature->maximum = 0;
    signature->hypervisor[0] = signature->hypervisor[1] = signature->hypervisor[2] = 0;
    signature->vendor[0] = signature->vendor[1] = signature->vendor[2] = 0;
    signature->identity = signature->extended = signature->invariant = 0;
    signature->features = cpu_id1_edx();
#endif
    return 1;
}

/* Any context. Object representation is used only for conservative identity
   checks or copying versioned structs on the same compiler. */
static int el_same(const void *a, const void *b, u32 size)
{
    const u8 *x = (const u8 *)a, *y = (const u8 *)b;
    while (size--) if (*x++ != *y++) return 0;
    return 1;
}

/* Any context. The caller protects shared destination state. */
static void el_copy(void *out, const void *in, u32 size)
{
    volatile u8 *dest = (volatile u8 *)out;
    const u8 *src = (const u8 *)in;
    while (size--) *dest++ = *src++;
}

typedef struct {
    u32 vmm, configuration, reload, minimum_rate, maximum_rate;
    u32 stall, witness, period_num, period_den;
    EL_CPU cpu;
    const char *accelerator;
    const RDCV_CLOCK_PROFILE *constants;
    u32 stall_loop_us;           /* one complete piece-loop iteration */
} EL_LEG;

/* Production has no measured TCG, WHPX or physical leg. */
static const EL_LEG elapsed_legs[] = {
#ifdef RDCV_CLOCK_FIXTURE
    {0x030A, 1, 1193, 2900000UL, 3100000UL, RDCV_SOURCE_TSC, RDCV_SOURCE_TSC, 1193, EL_PIT_HZ,
     {1, {0x756E6547UL, 0x6C65746EUL, 0x49656E69UL}, 0x525, 0x80000000UL,
      0x10, 0, {0x54474354UL, 0x43544743UL, 0x47435447UL}}, "fixture", NULL, 1},
    {0x030A, 1, 1193, 2900000UL, 3100000UL, RDCV_SOURCE_TSC, RDCV_SOURCE_TSC, 1200, EL_PIT_HZ,
     {1, {0x756E6547UL, 0x6C65746EUL, 0x49656E69UL}, 0x525, 0x80000000UL,
      0x10, 0, {0x54474354UL, 0x43544743UL, 0x47435447UL}}, "fixture", NULL, 1},
    {0x030A, 1, 2386, 2900000UL, 3100000UL, RDCV_SOURCE_TSC, RDCV_SOURCE_TSC, 2386, EL_PIT_HZ,
     {1, {0x756E6547UL, 0x6C65746EUL, 0x49656E69UL}, 0x525, 0x80000000UL,
      0x10, 0, {0x54474354UL, 0x43544743UL, 0x47435447UL}}, "fixture", NULL, 1},
    {0x030A, 1, 3579, 2900000UL, 3100000UL, RDCV_SOURCE_TSC, RDCV_SOURCE_TSC, 3579, EL_PIT_HZ,
     {1, {0x756E6547UL, 0x6C65746EUL, 0x49656E69UL}, 0x525, 0x80000000UL,
      0x10, 0, {0x54474354UL, 0x43544743UL, 0x47435447UL}}, "fixture", NULL, 1},
    {0x030B, 2, 1193, 2900000UL, 3100000UL, RDCV_SOURCE_TSC, RDCV_SOURCE_TSC, 1193, EL_PIT_HZ,
     {1, {0x756E6547UL, 0x6C65746EUL, 0x49656E69UL}, 0x525, 0x80000000UL,
      0x10, 0, {0x54474354UL, 0x43544743UL, 0x47435447UL}}, "fixture", NULL, 1},
#endif
    {0, 0, 0, 0, 0, 0, 0, 0, 0, {0, {0, 0, 0}, 0, 0, 0, 0, {0, 0, 0}}, NULL, NULL, 0}
};

/* IF-enabled qualification. Historical host-only tests still exercise the
   previous clock arithmetic with their independent fake callback sources. */
static int el_historical_fixture(const RDCV_CLOCK_PROFILE *p)
{
#ifdef RDCV_CLOCK_FIXTURE
    return p && p->WitnessSource == RDCV_SOURCE_NONE && p->StopRead && p->StallPiece;
#else
    (void)p;
    return 0;
#endif
}

/* IF-enabled calibration. Check the period against the measured window. */
static int el_period_matches(const EL_LEG *leg, const EL_WINDOW *w);

/* IF-enabled control. A NULL window means the calibration has yet to run. */
static const EL_LEG *el_bind(const RDCV_CLOCK_PROFILE *p, const EL_CPU *cpu, u32 low, u32 high,
                              const EL_WINDOW *window)
{
    const EL_LEG *leg, *selected = NULL;
    u32 count = 0;
    for (leg = elapsed_legs; leg->vmm; leg++) {
#ifdef RDCV_CLOCK_FIXTURE
        if (leg->period_num == 1200 && !fake_clock_distinct_period) continue;
#endif
        if (!leg->period_num || leg->period_num > 65535UL ||
            !leg->period_den || leg->period_den >= EL_HALF ||
            leg->vmm != p->VmmVersion || leg->reload != p->PitReload ||
            leg->stall != p->StallSource || leg->witness != p->WitnessSource ||
            !el_same(&leg->cpu, cpu, 7 * sizeof(u32)) ||
            !el_same(leg->cpu.hypervisor, cpu->hypervisor, sizeof(cpu->hypervisor))) continue;
        if ((cpu->extended & 0x80000000UL) &&
            !(cpu->hypervisor[0] || cpu->hypervisor[1] || cpu->hypervisor[2])) continue;
#ifndef RDCV_CLOCK_FIXTURE
        if (!leg->constants) continue;
#endif
        if (low && (low < leg->minimum_rate || high > leg->maximum_rate)) continue;
        if (window && !el_period_matches(leg, window)) continue;
        selected = leg;
        count++;
#ifdef RDCV_CLOCK_FIXTURE
        if (fake_clock_overlap) count++;
#endif
    }
    return count && (!low || count == 1) ? selected : NULL;
}

/* IF-enabled control. Only measured leg constants replace host inputs. */
static void el_apply_leg(RDCV_CLOCK_PROFILE *p, const RDCV_CLOCK_PROFILE *measured)
{
    p->TimeoutLateUs = measured->TimeoutLateUs;
    p->DispatchUs = measured->DispatchUs;
    p->ContainUs = measured->ContainUs;
    p->MapUs = measured->MapUs;
    p->ArmSetupUs = measured->ArmSetupUs;
    p->TscReadUs = measured->TscReadUs;
    p->EdgeUs = measured->EdgeUs;
    p->StallOverheadUs = measured->StallOverheadUs;
    p->TailFixedUs = measured->TailFixedUs;
    p->TailSlotUs = measured->TailSlotUs;
    p->PumpTailUs = measured->PumpTailUs;
    p->ReferencePpm = measured->ReferencePpm;
    p->ReferenceErrorUs = measured->ReferenceErrorUs;
    p->MeasurementPpm = measured->MeasurementPpm;
    p->TransientPpm = measured->TransientPpm;
    p->IrqLatencyUs = measured->IrqLatencyUs;
    if (p->MinWindowUs < measured->MinWindowUs) p->MinWindowUs = measured->MinWindowUs;
}

/* Control, before starting a clock lifetime. */
static void elapsed_limits_reset(void)
{
    u8 *byte = (u8 *)&elapsed_limits;
    u32 n;
    for (n = 0; n < sizeof(elapsed_limits); n++) byte[n] = 0;
    elapsed_span_overruns = 0;
    reservation_depth = reserved_lock_depth = irq_reservation_depth = exclusion_depth = 0;
    merged_open = merged_end_seen = scalar_expired = 0;
    merged_active = 0;
    elapsed_closing_catchup = 0;
    clock_generation = 0;
    handoff_owed = handoff_claimed = 0;
}

/* The following word arithmetic helpers are usable in any context. */
static EL_WORDS el_words(u32 lo, u32 hi)
{
    EL_WORDS x;
    x.lo = lo;
    x.hi = hi;
    return x;
}

static EL_WORDS el_add(EL_WORDS a, EL_WORDS b)
{
    EL_WORDS r;
    r.lo = a.lo + b.lo;
    r.hi = a.hi + b.hi + (r.lo < a.lo);
    return r;
}

static EL_WORDS el_sub(EL_WORDS a, EL_WORDS b)
{
    return el_words(a.lo - b.lo, a.hi - b.hi - (a.lo < b.lo));
}

static int elapsed_ms_before(EL_WORDS a, EL_WORDS b)
{
    return a.hi < b.hi || (a.hi == b.hi && a.lo < b.lo);
}

/* Any context. Raw TSC comparisons order intervals below half a wrap. */
static int el_tsc_before(EL_WORDS a, EL_WORDS b)
{
    return (el_sub(a, b).hi & EL_HALF) != 0;
}

static EL_WORDS el_mul32(u32 a, u32 b)
{
    u32 lo = (a & 65535UL) * (b & 65535UL);
    u32 m = (a >> 16) * (b & 65535UL) + (lo >> 16);
    u32 n = (a & 65535UL) * (b >> 16) + (m & 65535UL);
    return el_words((n << 16) | (lo & 65535UL), (a >> 16) * (b >> 16) + (m >> 16) + (n >> 16));
}

static EL_WORDS el_mul(EL_WORDS a, u32 b)
{
    EL_WORDS r = el_mul32(a.lo, b);
    r.hi += a.hi * b;
    return r;
}

/* Any context. The divisor is positive and below half a word. */
static EL_WORDS el_div(EL_WORDS a, u32 d, u32 *rem)
{
    EL_WORDS q;
    u32 i, r = a.hi % d;
    q.hi = a.hi / d;
    if (r == 0) {
        q.lo = a.lo / d;
        r = a.lo % d;
    } else {
        q.lo = 0;
        for (i = 0; i < 32; i++) {
            r = (r << 1) | (a.lo >> 31);
            a.lo <<= 1;
            q.lo <<= 1;
            if (r >= d) {
                r -= d;
                q.lo |= 1;
            }
        }
    }
    if (rem != NULL) *rem = r;
    return q;
}

/* Any context. Ceil the drift so that even a short bridge pays for it. */
static u32 el_drift(u32 us, u32 ppm)
{
    return el_div(el_add(el_mul32(us, ppm), el_words(EL_SECOND - 1, 0)),
                  EL_SECOND, NULL).lo;
}

/* Any context. Sum of admitted short-term rate errors. */
static u32 el_envelope(const RDCV_CLOCK_PROFILE *p)
{
    return p->TransientPpm + p->MeasurementPpm + 40;
}

/* Any context. Bounds for a measured reference interval. Ppm is expressed
   against the observed interval, including the outward conversion allowance. */
static u32 el_ref_margin(const RDCV_CLOCK_PROFILE *p, u32 span)
{
    return 2 * p->ReferenceErrorUs + el_drift(span, p->ReferencePpm);
}

/* Any context. Validate full-reference ordering before taking a small delta. */
static int el_ref_delta(EL_WORDS end, EL_WORDS begin, u32 *span)
{
    EL_WORDS d = el_sub(end, begin);
    if (d.hi || d.lo >= EL_HALF) return 0;
    *span = d.lo;
    return 1;
}

/* Any context. Read either qualified witness without changing its epoch. */
static int el_ref_read(const RDCV_CLOCK_PROFILE *p, int stop, EL_WORDS *ref)
{
    u32 words[2];
    int (*read)(void *, u32 *) = stop ? p->StopRead : p->ContinuityRead;
    if (!read || (!stop && p->WitnessSource == RDCV_SOURCE_TSC &&
        (!(cpu_flags() & 0x200) || *p->InterruptDepth || reserved_lock_depth)) ||
        !read(p->Context, words)) return 0;
    *ref = el_words(words[0], words[1]);
    return 1;
}

/* Any context. Compare the primary source with the stop witness before
   accepting a time sample. Neither callback can replace the other's epoch. */
static int el_live_ref(const RDCV_CLOCK_PROFILE *p, EL_WORDS *ref)
{
    EL_WORDS stop;
    u32 skew;
    if (p->WitnessSource == RDCV_SOURCE_TSC) return el_ref_read(p, 0, ref);
    return el_ref_read(p, 0, ref) && el_ref_read(p, 1, &stop) &&
           (el_ref_delta(stop, *ref, &skew) || el_ref_delta(*ref, stop, &skew)) &&
           skew <= p->AnchorErrorUs;
}

/* Any context. Compare integral distances. */
static u32 el_difference(u32 a, u32 b)
{
    return a >= b ? a - b : b - a;
}

/* Any context once guarded CPUID established TSC support. */
static EL_WORDS el_tsc(void)
{
    u32 t[2];
    cpu_tsc(t);
    return el_words(t[0], t[1]);
}

/* Any context, with IF restored to its entry state before this check. */
static int el_primary_context(const RDCV_CLOCK_PROFILE *p)
{
    return (cpu_flags() & 0x200) && !*p->InterruptDepth && !reserved_lock_depth;
}

/* IF enabled, InterruptDepth and helper lock depth zero. */
static int el_read_pair(const RDCV_CLOCK_PROFILE *p, EL_PAIR *pair)
{
    pair->tsc = el_tsc();
    if (!el_ref_read(p, 0, &pair->reference)) return 0;
    pair->tsc_end = el_tsc();
    return !el_tsc_before(pair->tsc_end, pair->tsc);
}

/* IF enabled, InterruptDepth and helper lock depth zero. */
static int el_take_pair(const RDCV_CLOCK_PROFILE *p, u32 slow, EL_PAIR *pair)
{
    u32 tries, rem;
    for (tries = 0; tries < 3; tries++) {
        EL_WORDS ticks, width;
        if (!el_read_pair(p, pair)) return 0;
        ticks = el_sub(pair->tsc_end, pair->tsc);
        if (ticks.hi >= 0x00400000UL) continue;
        width = el_div(el_mul(ticks, 1000), slow, &rem);
        if (!width.hi && width.lo <= p->AnchorErrorUs &&
            width.lo + (rem != 0) + p->ReferenceErrorUs <= p->AnchorErrorUs) {
            pair->uncertainty = width.lo + (rem != 0) + p->ReferenceErrorUs;
            return 1;
        }
    }
    return 0;
}

/* Any context. Apply the same whole-window charge to retries and admission. */
static u32 el_gap_windows(u32 upper)
{
    return upper / 1000 + (upper % 1000 != 0);
}

/* IF-enabled qualification. Bound the first qualifying rule (b) poll. */
static u32 el_retry_limit(const RDCV_CLOCK_PROFILE *p, u32 slow, u32 fast)
{
    u32 windows;
    EL_WORDS round = el_words(slow - 1, 0);
    EL_WORDS step = el_div(el_add(el_mul32(p->ForeignRateUs + p->EdgeUs, fast), round),
                           slow, NULL);
    for (windows = 1; windows <= 2; windows++) {
        u32 lower = p->IrqLatencyUs + windows * p->ForeignRateUs + p->EdgeUs;
        EL_WORDS ticks, upper;
        ticks = el_div(el_add(el_mul32(lower, fast), el_words(999, 0)), 1000, NULL);
        upper = el_div(el_add(el_mul(ticks, 1000), round), slow, NULL);
        upper = el_add(el_add(upper, el_words(p->EdgeUs, 0)), step);
        if (!upper.hi && upper.lo <= 1000 * windows) return upper.lo;
    }
    return 0;
}

/* Any context with stable pairs and qualified rates. Project the earlier
   pair across the new bracket and compare the two uncertainty intervals. */
static int el_primary_agrees(const RDCV_CLOCK_PROFILE *p, const EL_PAIR *pair,
                             const EL_PAIR *previous, u32 slow, u32 fast, u32 max_span)
{
    EL_WORDS ticks, lower, upper;
    u32 span, rem, margin;
    if (!el_ref_delta(pair->reference, previous->reference, &span) ||
        span >= max_span || el_tsc_before(pair->tsc, previous->tsc)) return 0;
    ticks = el_sub(pair->tsc, previous->tsc);
    lower = el_div(el_mul(ticks, 1000), fast, NULL);
    ticks = el_sub(pair->tsc_end, previous->tsc);
    if (ticks.hi >= 0x00400000UL) return 0;
    upper = el_div(el_mul(ticks, 1000), slow, &rem);
    margin = previous->uncertainty + pair->uncertainty + el_drift(span, p->ReferencePpm);
    return !lower.hi && (lower.lo <= span || lower.lo - span <= margin) &&
           (upper.hi || span <= upper.lo || span - upper.lo <= margin + (rem != 0));
}

/* IF-enabled qualification. Correlate the first pair with the calibrated
   endpoint before it can supply expiry or handover positions. */
static int el_pair_matches_anchor(const RDCV_CLOCK_PROFILE *p, const EL_PAIR *pair,
                                  const EL_SAMPLE *sample, u32 slow, u32 fast)
{
    EL_PAIR previous;
    previous.reference = el_words(sample->ref, sample->ref_hi);
    previous.tsc = sample->tsc;
    previous.uncertainty = sample->tsc_skew + p->ReferenceErrorUs;
    return el_primary_agrees(p, pair, &previous, slow, fast, p->MaxSampleGapUs);
}

/* IF clear, any InterruptDepth or lock. The pair anchors both endpoints. */
static int el_pair_position(EL_WORDS now, EL_WORDS *lo, EL_WORDS *hi)
{
    EL_WORDS ticks, lower, upper;
    u32 rem;
    if (el_tsc_before(now, elapsed_pair.tsc)) return 0;
    ticks = el_sub(now, elapsed_pair.tsc);
    if (ticks.hi >= 0x00400000UL) return 0;
    ticks = el_mul(ticks, elapsed_limits.RateDen);
    lower = el_div(ticks, elapsed_limits.FastRateNum[0], NULL);
    upper = el_div(ticks, elapsed_limits.SlowRateNum[0], &rem);
    if (upper.hi || upper.lo >= EL_HALF - elapsed_pair.uncertainty - 1) return 0;
    *lo = el_sub(el_add(elapsed_pair.reference, lower), el_words(elapsed_pair.uncertainty, 0));
    *hi = el_add(elapsed_pair.reference, el_words(upper.lo + (rem != 0) +
                                                elapsed_pair.uncertainty, 0));
    return 1;
}

/* Any context. The full reference age includes its rate error and reserve. */
static int el_hard_expired(EL_WORDS end, EL_WORDS origin, u32 limit)
{
    u32 age;
    return !el_ref_delta(end, origin, &age) || age >= limit ||
           el_ref_margin(&elapsed_profile, age) >= limit - age;
}

/* IF clear, any InterruptDepth or lock. Test each original hard expiry. */
static u32 el_hard_reason(EL_WORDS end, u32 reserve)
{
    const RDCV_CLOCK_PROFILE *p = &elapsed_profile;
    EL_WORDS life = el_words(elapsed_limits.LifetimeUs[0], elapsed_limits.LifetimeUs[1]);
    EL_WORDS reserved = el_add(end, el_words(reserve, 0));
    if (elapsed_ms_before(reserved, end) ||
        el_hard_expired(reserved, elapsed_check_ref, p->MaxUncheckedUs))
        return RDCV_CLOCK_CHECK_EXPIRED;
    if ((kind == RDCV_CLK_VTD && p->WitnessSource == RDCV_SOURCE_TSC &&
         el_hard_expired(reserved, el_words(elapsed_anchor.ref, elapsed_anchor.ref_hi),
                         p->MaxSampleGapUs + p->StopReserveUs)) ||
        el_hard_expired(reserved, elapsed_pair.reference, p->MaxSampleGapUs) ||
        el_hard_expired(reserved, elapsed_callout, elapsed_service) ||
        (kind == RDCV_CLK_SYSTIME &&
         el_hard_expired(reserved, el_words(elapsed_anchor.ref, elapsed_anchor.ref_hi),
                         p->MaxAnchorUs)) ||
        (elapsed_diagnostic && !elapsed_ms_before(reserved, elapsed_diagnostic_end) &&
         el_hard_expired(reserved, elapsed_diagnostic_end, p->MaxCatchupUs)) ||
        (!elapsed_diagnostic &&
         (elapsed_closing_catchup || elapsed_limits.Status.State == RDCV_CLOCK_BRIDGING) &&
         el_hard_expired(reserved, elapsed_recovery_ref, p->MaxCatchupUs)) ||
        ((life.lo || life.hi) && !elapsed_ms_before(el_sub(reserved, elapsed_origin), life)))
        return RDCV_CLOCK_PHASE_EXPIRED;
    return 0;
}

/* Any context under saved flags. The PIT fraction survives anchor changes. */
static EL_TIME el_add_pit(EL_TIME origin, u32 counts)
{
    EL_TIME r;
    EL_WORDS n = el_add(el_mul32(counts, EL_SECOND), el_words(origin.frac, 0));
    r.us = el_add(origin.us, el_div(n, EL_PIT_HZ, &r.frac));
    return r;
}

/* Any context. The caller proves that ticks times den fits in two words. */
static EL_TIME elapsed_convert_tsc(EL_WORDS ticks, u32 num, u32 den)
{
    EL_TIME r;
    u32 rem;
    r.us = el_div(el_mul(ticks, den), num, &rem);
    r.frac = el_div(el_mul32(rem, EL_PIT_HZ), num, NULL).lo;
    return r;
}

/* Any context under saved flags, after the tick delta is validated. */
static EL_TIME el_bridge(EL_WORDS tsc)
{
    EL_WORDS tsc_delta = el_sub(tsc, elapsed_anchor.tsc);
    EL_TIME r = elapsed_convert_tsc(tsc_delta, nominal_rate_num, nominal_rate_den);
    r.frac += elapsed_position.frac;
    r.us = el_add(elapsed_position.us, el_add(r.us, el_words(r.frac / EL_PIT_HZ, 0)));
    r.frac %= EL_PIT_HZ;
    return r;
}

/* Any context. Latch closing and owe the DOS handoff. */
static int el_fault(u32 reason);

/* IF-enabled control or pump, with no contract lock. The callback may
   inspect VMM state, so exclude interrupts only for the word comparison. */
static int el_evidence(const RDCV_CLOCK_PROFILE *p, RDCV_CLOCK_EVIDENCE *sample)
{
    u32 flags, attempt, before, after;
    if (!p->Irq0Serviced) return p->Evidence(p->Context, sample);
    for (attempt = 0; attempt < 2; attempt++) {
        flags = cpu_save_cli();
        before = *p->Irq0Serviced;
        cpu_restore(flags);
        if (!p->Evidence(p->Context, sample)) {
            if (attempt) (void)el_fault(RDCV_CLOCK_NO_TIMER_PROOF);
            return 0;
        }
        flags = cpu_save_cli();
        after = *p->Irq0Serviced;
        if (sample->ServicedTicks[0] == after) {
            cpu_restore(flags);
            return 1;
        }
        if (attempt || before == after) {
            (void)el_fault(RDCV_CLOCK_NO_TIMER_PROOF);
            cpu_restore(flags);
            return 0;
        }
        cpu_restore(flags);
    }
    return 0;
}

/* IF-enabled control, outside the pump lock. The witness brackets timer service
   and reports breaks since the previous observation, even between calls. */
static int el_sample(const RDCV_CLOCK_PROFILE *p, EL_SAMPLE *s, EL_PAIR *pair)
{
    RDCV_CLOCK_EVIDENCE before;
    EL_WORDS ref, after;
    u32 skew, tries, flags = 0;
    s->pending = 0;
    s->pending_ref = el_words(0, 0);
    for (tries = 0; tries < 3; tries++) {
        if (pair) {
            if (!el_take_pair(p, elapsed_limits.SlowRateNum[0], pair)) return 0;
            ref = pair->reference;
            s->tsc = pair->tsc;
        } else {
            if (!el_live_ref(p, &ref)) return 0;
            s->tsc = el_tsc();
        }
        s->ref = ref.lo;
        s->ref_hi = ref.hi;
        if (!el_ref_read(p, 0, &after) || !el_ref_delta(after, ref, &s->tsc_skew) ||
            s->tsc_skew > p->AnchorErrorUs) return 0;
        if (!el_evidence(p, &before)) return 0;
        if (vpicd_irq_status(0) & VPICD_STAT_PHYS_REQ) before.Flags |= RDCV_CLOCK_CATCHUP_PENDING;
        s->raw = kind == RDCV_CLK_SYSTIME ? vmm_system_time() : vtd_real_time();
        if (vpicd_irq_status(0) & VPICD_STAT_PHYS_REQ) before.Flags |= RDCV_CLOCK_CATCHUP_PENDING;
        if (!el_evidence(p, &s->evidence) ||
            !el_ref_read(p, 0, &after) || !el_ref_delta(after, ref, &skew) ||
            skew > p->AnchorErrorUs || s->evidence.PhaseUncertaintyUs > p->AnchorErrorUs - skew)
            return 0;
        if (!s->pending && ((before.Flags | s->evidence.Flags) & RDCV_CLOCK_CATCHUP_PENDING)) {
            s->pending_ref = ref;
            s->pending = 1;
        }
        flags |= (before.Flags | s->evidence.Flags) &
                 (RDCV_CLOCK_CONTINUITY_LOST | RDCV_CLOCK_TRANSIENT_FAULT |
                  RDCV_CLOCK_CATCHUP_PENDING);
        if (before.ServicedTicks[0] == s->evidence.ServicedTicks[0] &&
            before.ServicedTicks[1] == s->evidence.ServicedTicks[1] &&
            before.ServiceGeneration == s->evidence.ServiceGeneration) {
            s->evidence.Flags |= flags | (before.Flags & ~RDCV_CLOCK_IRQ0_VERIFIED);
            if (!(before.Flags & RDCV_CLOCK_IRQ0_VERIFIED))
                s->evidence.Flags &= ~RDCV_CLOCK_IRQ0_VERIFIED;
            s->evidence.PhaseUncertaintyUs += skew;
            s->ticks = el_words(s->evidence.ServicedTicks[0], s->evidence.ServicedTicks[1]);
            return 1;
        }
    }
    return 0;
}

/* IF-enabled control. Convert verified IRQ0 service and endpoint PIT phase
   to the same duration as the TSC and VTD brackets. */
static int el_timer_delta(const RDCV_CLOCK_PROFILE *p, const EL_SAMPLE *a,
                          const EL_SAMPLE *b, u32 *counts, u32 *us)
{
    EL_WORDS ticks = el_sub(b->ticks, a->ticks);
    EL_WORDS pit = el_mul(ticks, p->PitReload);
    EL_WORDS time;
    u32 period = el_div(el_mul32(p->PitReload, EL_SECOND), EL_PIT_HZ, NULL).lo;
    if (ticks.hi || pit.hi || a->evidence.PhaseUs > period || b->evidence.PhaseUs > period)
        return 0;
    *counts = pit.lo;
    time = el_div(el_mul32(pit.lo, EL_SECOND), EL_PIT_HZ, NULL);
    time = el_sub(el_add(time, el_words(b->evidence.PhaseUs, 0)), el_words(a->evidence.PhaseUs, 0));
    if (time.hi) return 0;
    *us = time.lo;
    return 1;
}

/* IF-enabled control. A raw system-time step must agree with cumulative serviced
   ticks and the stated carry, even across raw wrap. */
static int el_system_delta(const RDCV_CLOCK_PROFILE *p, const EL_SAMPLE *a, const EL_SAMPLE *b)
{
    EL_WORDS ticks = el_sub(b->ticks, a->ticks), delta;
    u32 phase;
    if (ticks.hi) return 0;
    /* Reduce the absolute tick count before multiplying. Only the phase of
       that count influences the carry accumulated over this interval. */
    el_div(a->ticks, p->SystemTimeCarryDen, &phase);
    el_div(el_add(el_mul32(phase, p->SystemTimeCarryNum),
                  el_words(p->SystemTimeCarryPhase, 0)), p->SystemTimeCarryDen, &phase);
    delta = el_add(el_mul32(ticks.lo, p->SystemTimeIncrement),
                   el_div(el_add(el_mul32(ticks.lo, p->SystemTimeCarryNum), el_words(phase, 0)),
                          p->SystemTimeCarryDen, NULL));
    return !delta.hi && delta.lo < EL_HALF && b->raw - a->raw == delta.lo;
}

/* Any IF, InterruptDepth or lock state. A clean sample requires verified
   service and no condition that invalidates the timer window.
   The rate window is continuous only when service evidence
   and timer progression agree at both endpoints. */
static int el_clean(const EL_SAMPLE *s)
{
    return (s->evidence.Flags & (RDCV_CLOCK_IRQ0_VERIFIED | RDCV_CLOCK_WINDOW_DIRTY |
           RDCV_CLOCK_CATCHUP_PENDING | RDCV_CLOCK_CONTINUITY_LOST |
           RDCV_CLOCK_TRANSIENT_FAULT)) == RDCV_CLOCK_IRQ0_VERIFIED;
}

/* IF-enabled control. A duplicate proves no phase progress. */
static int elapsed_extend_vtd(u32 delta)
{
    return delta != 0;
}

/* IF-enabled control, outside the contract lock. */
static int el_window(const RDCV_CLOCK_PROFILE *p, const EL_SAMPLE *a,
                     const EL_SAMPLE *b, EL_WINDOW *w)
{
    u32 pit, us, span, raw = b->raw - a->raw;
    if (!el_clean(a) || !el_clean(b) ||
        a->evidence.ServiceGeneration != b->evidence.ServiceGeneration ||
        a->evidence.PhaseUncertaintyUs > p->AnchorErrorUs ||
        b->evidence.PhaseUncertaintyUs > p->AnchorErrorUs ||
        !el_ref_delta(el_words(b->ref, b->ref_hi), el_words(a->ref, a->ref_hi), &span) ||
        !el_timer_delta(p, a, b, &pit, &us)) return 0;
    w->uncertainty = a->evidence.PhaseUncertaintyUs + b->evidence.PhaseUncertaintyUs + 4;
    if (kind == RDCV_CLK_SYSTIME) {
        if (!el_system_delta(p, a, b)) return 0;
        w->duration = us;
    } else {
        if (!elapsed_extend_vtd(raw) || raw >= EL_HALF) return 0;
        w->duration = el_div(el_mul32(raw, EL_SECOND), EL_PIT_HZ, NULL).lo;
        if (el_difference(w->duration, us) > w->uncertainty) return 0;
    }
    if (el_difference(w->duration, span) > w->uncertainty + el_ref_margin(p, span)) return 0;
    el_sample_copy(&w->first, a);
    el_sample_copy(&w->last, b);
    return 1;
}

/* IF-enabled control. Compute ticks per 1,000 us without rounding a short
   window into a minimum-wait rate. Compare both endpoint intervals. */
static u32 el_rate(const EL_WINDOW *w, u32 duration, int round_up)
{
    EL_WORDS d = el_sub(w->last.tsc, w->first.tsc), rate;
    u32 rem;
    if (el_tsc_before(w->last.tsc, w->first.tsc) || d.hi >= 0x00400000UL || !duration || duration >= EL_HALF)
        return 0;
    if (!round_up && d.hi == 0 && d.lo <= 1) return 0;
    d = round_up ? el_add(d, el_words(1, 0)) : el_sub(d, el_words(1, 0));
    rate = el_div(el_mul(d, 1000), duration, &rem);
    return rate.hi || rate.lo == 0xFFFFFFFFUL ? 0 : rate.lo + (round_up && rem != 0);
}

/* IF-enabled control. Round measured bounds out and acceptance bounds in. */
static int elapsed_rate_valid(const RDCV_CLOCK_PROFILE *p, const EL_WINDOW *w,
                              u32 nominal, u32 ppm)
{
    u32 low, high, margin, span, uncertainty;
    if (w->duration <= w->uncertainty ||
        !el_ref_delta(el_words(w->last.ref, w->last.ref_hi),
                      el_words(w->first.ref, w->first.ref_hi), &span)) return 0;
    uncertainty = el_ref_margin(p, span);
    if (span <= uncertainty + w->first.tsc_skew ||
        span >= EL_HALF - uncertainty - w->last.tsc_skew) return 0;
    low = el_rate(w, span + uncertainty + w->last.tsc_skew, 0);
    high = el_rate(w, span - uncertainty - w->first.tsc_skew, 1);
    margin = el_div(el_mul32(nominal, ppm), EL_SECOND, NULL).lo;
    return low && high && low >= nominal - margin && high <= nominal + margin;
}

/* Any IF, InterruptDepth or lock state. Latch closing under the same
   saved flags that cancel delivery. Defer the DOS call until outer exit. */
static int el_fault(u32 reason)
{
    u32 f = cpu_save_cli();
    if (elapsed_limits.Status.State != RDCV_CLOCK_CLOSING) {
        elapsed_closing_catchup = elapsed_limits.Status.State == RDCV_CLOCK_BRIDGING;
        elapsed_closing_ref = elapsed_proved_ref;
        if (elapsed_epoch && elapsed_profile.WitnessSource != RDCV_SOURCE_TSC) {
            EL_WORDS ref;
            u32 gap;
            if (el_ref_read(&elapsed_profile, 1, &ref) &&
                el_ref_delta(ref, elapsed_proved_ref, &gap)) elapsed_closing_ref = ref;
        }
        elapsed_stop_last = elapsed_closing_ref;
        elapsed_limits.Status.State = elapsed_epoch ? RDCV_CLOCK_CLOSING : RDCV_CLOCK_CLOSED;
        elapsed_limits.Status.Reason = reason;
        if (clock_generation) rdcv_close_delivery();
    }
    if (clock_generation && elapsed_profile.WitnessSource == RDCV_SOURCE_TSC) {
        EL_WORDS lo, hi;
        u32 required = elapsed_limits.HandoffUs + elapsed_profile.DosStopCapUs;
        elapsed_limits.Status.Reason = elapsed_limits.HandoffReason = reason;
        if (reason && !handoff_claimed) handoff_owed = 1;
        if (reason && !handoff_claimed && reason != RDCV_CLOCK_UNRESERVED &&
            (!el_pair_position(el_tsc(), &lo, &hi) || el_hard_reason(hi, required)))
            (void)rdcv_contain(clock_generation, NULL);
    }
    cpu_restore(f);
    return RDCV_ERR_CLOCK;
}

/* Any context under saved flags. The independent clock enforces deadlines even
   when TSC stalls. Distances are taken only within the admitted half-wrap gap. */
static int el_expiry(u32 ref, EL_WORDS lifetime)
{
    const RDCV_CLOCK_PROFILE *p = &elapsed_profile;
    EL_WORDS expiry = el_words(elapsed_limits.LifetimeUs[0], elapsed_limits.LifetimeUs[1]);
    if ((expiry.lo || expiry.hi) &&
        !elapsed_ms_before(el_add(lifetime, el_words(p->StopReserveUs, 0)), expiry))
        return el_fault(RDCV_CLOCK_PHASE_EXPIRED);
    if (ref - elapsed_check + el_ref_margin(p, ref - elapsed_check) >=
        p->MaxUncheckedUs - p->StopReserveUs)
        return el_fault(RDCV_CLOCK_CHECK_EXPIRED);
    if (ref - elapsed_anchor.ref + el_ref_margin(p, ref - elapsed_anchor.ref) >=
            p->MaxSampleGapUs - p->StopReserveUs ||
        ref - elapsed_anchor.ref + el_ref_margin(p, ref - elapsed_anchor.ref) >=
            elapsed_service - p->StopReserveUs ||
        (elapsed_diagnostic && (u32)(ref - elapsed_diagnostic_end.lo) < EL_HALF &&
         ref - elapsed_diagnostic_end.lo + el_ref_margin(p, ref - elapsed_diagnostic_end.lo) >=
            p->MaxCatchupUs - p->StopReserveUs) ||
        (!elapsed_diagnostic && kind == RDCV_CLK_SYSTIME &&
         ref - elapsed_anchor.ref + el_ref_margin(p, ref - elapsed_anchor.ref) >=
            p->MaxAnchorUs - p->StopReserveUs) ||
        (!elapsed_diagnostic && elapsed_limits.Status.State == RDCV_CLOCK_BRIDGING &&
         ref - elapsed_recovery + el_ref_margin(p, ref - elapsed_recovery) >=
            p->MaxCatchupUs - p->StopReserveUs))
        return el_fault(RDCV_CLOCK_PHASE_EXPIRED);
    return RDCV_OK;
}

/* Any context under saved flags. Test a future endpoint without publishing it. */
static int el_prospective(u32 span_us)
{
    EL_WORDS lifetime;
    u32 ref = elapsed_proved_ref.lo;
    if (elapsed_profile.WitnessSource == RDCV_SOURCE_TSC) {
        EL_WORDS lo, hi;
        u32 reason;
        if (!el_pair_position(el_tsc(), &lo, &hi) || span_us >= EL_HALF)
            return el_fault(RDCV_CLOCK_PHASE_EXPIRED);
        reason = el_hard_reason(el_add(hi, el_words(span_us, 0)), elapsed_profile.StopReserveUs);
        return reason ? el_fault(reason) : RDCV_OK;
    }
    if (span_us >= EL_HALF - (ref - elapsed_anchor.ref))
        return el_fault(RDCV_CLOCK_PHASE_EXPIRED);
    lifetime = el_add(el_sub(elapsed_proved_ref, elapsed_origin), el_words(span_us, 0));
    return el_expiry(ref + span_us, lifetime);
}

/* Any context in an admitted controller or stop span, including IF clear
   and a held lock. Whole-call admission precedes independently timed pieces. */
static void el_stall(u32 us)
{
    const RDCV_CLOCK_PROFILE *p = &elapsed_profile;
    u32 piece, maximum, span, f, before = 0, budget = 0, remaining;
    EL_WORDS begin, end, start;
    RDCV_ELAPSED stamp;
    int measured = el_ref_read(p, 1, &start);
    if (us <= EL_HALF - 1) {
        maximum = (us / STALL_PIECE_US + (us % STALL_PIECE_US != 0));
        if (maximum <= (EL_HALF - 1 - us) / p->StallOverheadUs) {
            budget = us + maximum * p->StallOverheadUs;
            f = cpu_save_cli();
            before = rdcv_clock_stamp(&stamp) == RDCV_OK &&
                     el_prospective(budget) == RDCV_OK;
            cpu_restore(f);
        }
    }
    if (us && (!budget || (!before && rdcv_clock_stop_window(budget) != RDCV_OK))) {
        f = cpu_save_cli();
        el_fault(RDCV_CLOCK_PHASE_EXPIRED);
        cpu_restore(f);
        return;
    }
    remaining = budget;
    while (us) {
        piece = us > STALL_PIECE_US ? STALL_PIECE_US : us;
        if (before && !el_live_ref(p, &begin)) {
            f = cpu_save_cli();
            el_fault(RDCV_CLOCK_NO_CONTINUITY);
            cpu_restore(f);
            before = 0;
        }
        if (!before && rdcv_clock_stop_window(remaining) != RDCV_OK) return;
        p->StallPiece(p->Context, piece);
        remaining -= piece + p->StallOverheadUs;
        if (before &&
            (!el_live_ref(p, &end) || !el_ref_delta(end, begin, &span) ||
             span > piece + p->StallOverheadUs + el_ref_margin(p, piece) ||
             span + el_ref_margin(p, piece) < piece)) {
            f = cpu_save_cli();
            el_fault(RDCV_CLOCK_NO_CONTINUITY);
            cpu_restore(f);
            before = 0;
        }
        us -= piece;
    }
    if (before) (void)rdcv_clock_stamp(&stamp);
    if (budget && (!measured || !el_ref_read(p, 1, &end) || !el_ref_delta(end, start, &span) ||
                   span > budget + el_ref_margin(p, budget))) {
        f = cpu_save_cli();
        el_fault(RDCV_CLOCK_PHASE_EXPIRED);
        cpu_restore(f);
    }
}

/* IF-enabled control before admission. */
static int el_inventory(const RDCV_CLOCK_PROFILE *p)
{
    u32 i, j, seen = 0;
    u32 lock_cap = p->SetLockUs < p->SetIfOffUs ? p->SetLockUs : p->SetIfOffUs;
    if (p->InventoryCount != p->ActualCount || p->InventoryCount > RDCV_DEFER_SLOTS ||
        p->InventoryCount > 32 || !p->SetIfOffUs || !p->SetLockUs ||
        p->BoundaryUs > p->SetIfOffUs) return 0;
    for (i = 0; i < p->ActualCount; i++) {
        const RDCV_CLOCK_SPAN *a = &p->Actual[i];
        const RDCV_CLOCK_SPAN *entry = &p->Inventory[i];
        if (entry->PciAddress > 0xFFFFUL) return 0;
        for (j = 0; j < i; j++) {
            const RDCV_CLOCK_SPAN *prior = &p->Inventory[j];
            /* The IRQ reservation names one function by Controller alone. */
            if (entry->PciAddress == prior->PciAddress ||
                entry->Controller == prior->Controller) return 0;
        }
        for (j = 0; j < p->InventoryCount; j++) {
            const RDCV_CLOCK_SPAN *b = &p->Inventory[j];
            if (a->Controller == b->Controller && a->DeliveryMode == b->DeliveryMode &&
                a->PciAddress == b->PciAddress && a->PciVendor == b->PciVendor &&
                a->PciDevice == b->PciDevice && a->PciClass == b->PciClass) {
                if ((seen & (1UL << j)) || !a->LockUs || !a->IfOffUs ||
                    a->LockUs > b->LockUs || a->IfOffUs > b->IfOffUs ||
                    b->LockUs > (lock_cap > p->BoundaryUs ? lock_cap - p->BoundaryUs : 0) ||
                    b->IfOffUs > p->SetIfOffUs ||
                    p->BoundaryUs > p->SetIfOffUs - b->IfOffUs) return 0;
                seen |= 1UL << j;
                break;
            }
        }
        if (j == p->InventoryCount) return 0;
    }
    return 1;
}

/* IF-enabled control on a bound leg, before any Command write is authorized. */
static int el_pci_inventory(const RDCV_CLOCK_PROFILE *p)
{
    u32 i;
    for (i = 0; i < p->InventoryCount; i++) {
        const RDCV_CLOCK_SPAN *entry = &p->Inventory[i];
        u32 address = entry->PciAddress;
        u32 bus = address >> 8, dev = (address >> 3) & 31, fn = address & 7;
        u32 id = rdcv_pci_raw(bus, dev, fn, 0);
        u32 class_code = rdcv_pci_raw(bus, dev, fn, 8);
        u32 header = rdcv_pci_raw(bus, dev, fn, 0x0C);
        if ((id & 0xFFFFUL) == 0xFFFFUL || ((header >> 16) & 0x7F) ||
            (id & 0xFFFFUL) != entry->PciVendor || (id >> 16) != entry->PciDevice ||
            (class_code >> 8) != entry->PciClass) return 0;
    }
    return 1;
}

/* IF-enabled control. Require twice the uncertainty to be strictly below
   the exact PIT period, without flooring the period to microseconds. */
static int el_pit_unique(const RDCV_CLOCK_PROFILE *p, u32 uncertainty)
{
    return elapsed_ms_before(el_mul32(uncertainty, 2 * EL_PIT_HZ),
                             el_mul32(p->PitReload, EL_SECOND));
}

/* Any context. Allow one wait for an inherited span and count fresh spans
   with room for the edge and the charges between pieces. */
static u32 el_stall_waits(const RDCV_CLOCK_PROFILE *p, u32 pieces, u32 maximum)
{
    u32 per_span;
    if (!maximum || p->EdgeUs >= p->SetIfOffUs ||
        maximum > p->SetIfOffUs - p->EdgeUs) return 0;
    per_span = (p->SetIfOffUs - p->EdgeUs) / (maximum + p->EdgeUs);
    if (!per_span) return 0;
    return 1 + pieces / per_span + (pieces % per_span != 0);
}

/* Any context. Round the stall minimum up to whole ticks at the fast rate. */
static EL_WORDS el_stall_ticks(u32 us, u32 fast)
{
    return el_div(el_add(el_mul32(us, fast), el_words(EL_RATE_DEN - 1, 0)),
                  EL_RATE_DEN, NULL);
}

/* Any context. Measure the same ticks at the slow rate for the maximum. */
static u32 el_stall_maximum(const RDCV_CLOCK_PROFILE *p, u32 us, u32 slow, u32 fast)
{
    EL_WORDS ticks;
    if (!slow) return 0;
    ticks = el_stall_ticks(us, fast);
    return el_div(el_add(el_mul(ticks, EL_RATE_DEN), el_words(slow - 1, 0)),
                  slow, NULL).lo + p->StallOverheadUs;
}

/* IF-enabled qualification. Use the exact reload period in the ceiling. */
static int el_stop_segment_valid(const RDCV_CLOCK_PROFILE *p, u32 period_num,
                                 u32 period_den, u32 period_floor, u32 retry_us,
                                 u32 maximum)
{
    EL_WORDS demand, period, cost;
    u32 lo, hi, millis, pieces, waits;
    if (!period_floor || !maximum || p->StopSegmentUs > p->DosStopCapUs ||
        !p->Irq0ServiceUs || p->Irq0ServiceUs > p->StopSegmentUs ||
        p->ForeignRateUs > p->StopSegmentUs) return 0;
    demand = el_mul32(p->StopSegmentUs, period_den);
    period = el_mul32(period_num, EL_SECOND);
    lo = 1;
    hi = p->StopSegmentUs / period_floor + 1;
    while (lo < hi) {
        u32 mid = lo + (hi - lo) / 2;
        if (elapsed_ms_before(el_mul(period, mid), demand))
            lo = mid + 1;
        else
            hi = mid;
    }
    millis = p->StopSegmentUs / 1000 + (p->StopSegmentUs % 1000 != 0);
    cost = el_add(el_mul32(lo + 1, p->Irq0ServiceUs),
                  el_mul32(millis, p->ForeignRateUs));
    pieces = p->StopSegmentUs / maximum + (p->StopSegmentUs % maximum != 0);
    waits = el_stall_waits(p, pieces, maximum);
    if (!waits) return 0;
    cost = el_add(cost, el_mul32(waits, retry_us));
    return !cost.hi && cost.lo <= p->StopSegmentUs;
}

/* IF-enabled control. Build the limits before the status allows any reader. */
static u32 el_profile_limits(const RDCV_CLOCK_PROFILE *p, RDCV_CLOCK_LIMITS *l,
                             u32 *service, const EL_LEG *leg)
{
    EL_WORDS period_us;
    u32 i, period, period_num, period_den, period_rem, span, allowance;
    if (!p || p->Version != RDCV_CLOCK_VERSION || p->Size != sizeof(*p) ||
        p->VmmVersion != vmm_version() ||
        (p->VmmVersion != 0x0300 && p->VmmVersion != 0x030A && p->VmmVersion != 0x030B) ||
        kind != (u32)(p->VmmVersion == 0x0300 ? RDCV_CLK_SYSTIME : RDCV_CLK_VTD))
        return RDCV_CLOCK_NO_TIMER_PROOF;
    if (el_historical_fixture(p)) {
        if (!p->Configuration) return RDCV_CLOCK_NO_TIMER_PROOF;
        if (p->CpuLeg != RDCV_CLOCK_CPU_EMULATED ||
            p->CpuProof != RDCV_CLOCK_CPU_PROOF_EMULATOR ||
            (p->CpuModel == RDCV_CLOCK_CPU_PENTIUM_M_D800 && p->VmmVersion == 0x0300))
            return RDCV_CLOCK_NO_TSC;
    } else if (p->VmmVersion == 0x0300) {
        return RDCV_CLOCK_NO_WITNESS;
    }
    if (p->Usb4Requested || p->ManagerFineRate) return RDCV_CLOCK_NO_TIMER_PROOF;
    if (p->WitnessSource == RDCV_SOURCE_TSC || p->StallSource == RDCV_SOURCE_TSC) {
        if (p->StopRead || p->StallPiece) return RDCV_CLOCK_BAD_CONFIGURATION;
        if (p->VmmVersion == 0x0300 || p->WitnessSource != RDCV_SOURCE_TSC ||
            p->StallSource != RDCV_SOURCE_TSC || !p->TscReadUs ||
            p->TscReadUs > p->AnchorErrorUs) return RDCV_CLOCK_NO_WITNESS;
        if (!p->EdgeUs || p->EdgeUs < 2 * p->TscReadUs ||
            p->StallOverheadUs <= p->EdgeUs ||
            (leg && (!leg->stall_loop_us ||
                     p->StallOverheadUs - p->EdgeUs < leg->stall_loop_us)))
            return RDCV_CLOCK_NO_TIMER_PROOF;
    } else if (!el_historical_fixture(p)) {
        return RDCV_CLOCK_NO_WITNESS;
    }
    if (!p->Continuity || !p->ContinuityRead || !p->StallOverheadUs || p->StallOverheadUs > 1000 ||
        p->ReferencePpm > 5000 || !p->ReferenceErrorUs ||
        p->ReferenceErrorUs > p->AnchorErrorUs) return RDCV_CLOCK_NO_CONTINUITY;
    if (!el_inventory(p)) return RDCV_CLOCK_BAD_INVENTORY;
    if (!p->DeviationPpm || p->DeviationPpm > 5000 || p->TransientPpm > 5000 ||
        p->MeasurementPpm >= p->DeviationPpm - 1 ||
        p->DeviationPpm <= p->MeasurementPpm + 40) return RDCV_CLOCK_RATE;
    if (!p->TimerProof || !p->BiosHandoff || !p->SmiBounded || !p->Evidence ||
        p->Irq0Advance > 2 || (!p->Irq0Serviced && p->Irq0Advance) ||
        p->StopSegmentUs < p->CallbackUs ||
        !p->InterruptDepth || !p->PitReload || p->PitReload > 65535 ||
        !p->TickMs || p->TickMs >= EL_HALF / 1000 || !p->StopReserveUs || !p->MaxCatchupUs ||
        p->ConvergenceUs > p->MaxCatchupUs || !p->ConvergenceUs ||
        p->MaxUncheckedUs >= EL_HALF || p->MaxSampleGapUs >= EL_HALF ||
        p->DiagnosticHoldUs >= EL_HALF / 4 || p->MaxAnchorUs >= EL_HALF / 4 ||
        p->MaxCatchupUs >= EL_HALF / 4 || p->StopReserveUs >= EL_HALF / 4 ||
        p->MinWindowUs < (kind == RDCV_CLK_SYSTIME ? 800000UL : 100000UL) ||
        p->MinWindowUs >= p->MaxUncheckedUs ||
        p->StopReserveUs >= p->MaxUncheckedUs - p->MinWindowUs ||
        p->StopReserveUs >= p->MaxSampleGapUs || p->StopReserveUs >= p->MaxCatchupUs ||
        p->ConvergenceUs >= p->MaxCatchupUs - p->StopReserveUs ||
        p->MismatchPpm > 5000 || p->AnchorErrorUs > 7000 || p->PresentationErrorUs > 7000)
        return RDCV_CLOCK_NO_TIMER_PROOF;
    period_num = leg ? leg->period_num : p->PitReload;
    period_den = leg ? leg->period_den : EL_PIT_HZ;
    period_us = el_div(el_mul32(period_num, EL_SECOND), period_den, &period_rem);
    if (period_us.hi || period_us.lo >= EL_HALF) return RDCV_CLOCK_BAD_CONFIGURATION;
    period = period_us.lo;
    if (p->IrqLatencyUs > period || p->SetIfOffUs > period - p->IrqLatencyUs ||
        (!period_rem && p->SetIfOffUs == period - p->IrqLatencyUs) ||
        p->IrqLatencyUs >= 1000 || p->ForeignRateUs >= 1000 - p->IrqLatencyUs)
        return RDCV_CLOCK_BAD_INVENTORY;
    if (p->WitnessSource == RDCV_SOURCE_TSC) {
        u32 delay, handoff, irq, largest = 0;
        if (leg && (!p->PumpTailUs || p->PumpTailUs > p->BoundaryUs ||
            !p->TailFixedUs || p->TailFixedUs > p->BoundaryUs ||
            !p->TailSlotUs ||
            p->TailSlotUs > (p->BoundaryUs - p->TailFixedUs) / RDCV_DEFER_SLOTS))
            return RDCV_CLOCK_BAD_CONFIGURATION;
        if (!rdcv_host->period_ms || rdcv_host->period_ms > EL_HALF / 4000 ||
            !p->TimeoutLateUs || !p->StopRequestUs || !p->DosStopCapUs || !p->DispatchUs ||
            !p->ContainUs || !p->IrqArrivals || !p->IrqDepth ||
            !p->CallbackUs || !p->BoundaryUs ||
            p->TimeoutLateUs >= EL_HALF / 4 || p->CallbackUs >= EL_HALF / 4 ||
            p->BoundaryUs >= EL_HALF / 4 || p->StopRequestUs >= EL_HALF / 4 ||
            p->DosStopCapUs >= EL_HALF / 4 || p->ForeignUs >= EL_HALF / 4 ||
            p->VpicdEntryUs >= EL_HALF / 4 || p->VpicdExitUs >= EL_HALF / 4)
            return RDCV_CLOCK_NO_TIMER_PROOF;
        delay = rdcv_host->period_ms * 1000 + p->TimeoutLateUs;
        handoff = p->CallbackUs + p->BoundaryUs + p->StopRequestUs;
        if (!el_stop_segment_valid(p, period_num, period_den, period, 0,
                                   STALL_PIECE_US + p->StallOverheadUs) ||
            delay + handoff + p->DosStopCapUs > p->StopReserveUs)
            return RDCV_CLOCK_NO_TIMER_PROOF;
        for (i = 0; i < p->InventoryCount; i++) {
            irq = p->Inventory[i].IfOffUs;
            if (irq > p->CallbackUs) return RDCV_CLOCK_BAD_INVENTORY;
            if (irq > largest) largest = irq;
        }
        irq = largest + p->VpicdEntryUs + p->VpicdExitUs;
        if (p->ForeignUs > p->CallbackUs ||
            irq > (p->CallbackUs - p->ForeignUs) / p->IrqArrivals)
            return RDCV_CLOCK_BAD_INVENTORY;
        l->DetectUs = delay;
        l->HandoffUs = handoff;
        l->ArmUs = delay > p->PumpTailUs ? delay : p->PumpTailUs;
    }
    if (kind == RDCV_CLK_SYSTIME &&
        (!p->SystemTimeIncrement || !p->SystemTimeCarryDen || p->SystemTimeCarryDen >= EL_HALF ||
         p->SystemTimeCarryNum >= p->SystemTimeCarryDen ||
         p->SystemTimeCarryPhase >= p->SystemTimeCarryDen || p->MaxAnchorUs <= p->StopReserveUs))
        return RDCV_CLOCK_NO_TIMER_PROOF;
    span = p->MaxAnchorUs + p->DiagnosticHoldUs + p->MaxCatchupUs;
    if (kind == RDCV_CLK_SYSTIME) {
        if (span >= p->MaxSampleGapUs) return RDCV_CLOCK_NO_TIMER_PROOF;
        allowance = el_drift(span, el_envelope(p)) + 2 * p->AnchorErrorUs + el_ref_margin(p, span) + 2;
        if (!el_pit_unique(p, allowance)) return RDCV_CLOCK_NO_TIMER_PROOF;
    } else {
        u32 half_wrap_us = el_div(el_mul32(EL_HALF - 1, EL_SECOND), EL_PIT_HZ, NULL).lo;
        if (p->MaxSampleGapUs >= half_wrap_us)
            return RDCV_CLOCK_NO_TIMER_PROOF;
        span = p->MaxSampleGapUs;
    }
    *service = span;
    if (p->WitnessSource == RDCV_SOURCE_TSC) span += p->StopReserveUs;
    allowance = 2 * p->AnchorErrorUs + p->PresentationErrorUs + 2 +
                el_drift(span, el_envelope(p)) + el_ref_margin(p, span);
    if (allowance > 7000) return RDCV_CLOCK_NO_TIMER_PROOF;
    if (p->MismatchPpm || p->ReferencePpm) {
        EL_WORDS life = el_div(el_mul32(7000 - allowance, EL_SECOND),
                               p->MismatchPpm + p->ReferencePpm, NULL);
        if (life.hi == 0 && life.lo <= p->StopReserveUs) return RDCV_CLOCK_NO_TIMER_PROOF;
        l->LifetimeUs[0] = life.lo;
        l->LifetimeUs[1] = life.hi;
        allowance = 7000;
    } else {
        l->LifetimeUs[0] = l->LifetimeUs[1] = 0;
    }
    l->Source = kind;
    l->Configuration = el_historical_fixture(p) ? p->Configuration : 0;
    l->MeasurementPpm = p->MeasurementPpm;
    l->DeviationPpm = p->DeviationPpm;
    l->MinWindowUs = p->MinWindowUs;
    l->MaxUncheckedUs = p->MaxUncheckedUs;
    l->MaxCatchupUs = p->MaxCatchupUs;
    l->MaxSampleGapUs = p->MaxSampleGapUs;
    l->MaxAnchorUs = p->MaxAnchorUs;
    l->StopReserveUs = p->StopReserveUs;
    l->EnvelopePpm = el_envelope(p);
    l->TransientPpm = p->TransientPpm;
    l->ReferencePpm = p->ReferencePpm;
    l->ReferenceErrorUs = p->ReferenceErrorUs;
    l->AnchorErrorUs = p->AnchorErrorUs;
    l->PresentationErrorUs = p->PresentationErrorUs;
    l->PhaseBoundUs = allowance;
    l->ClockResolutionMs = 2 + 2 * allowance / 1000;
    l->TickMs = p->TickMs;
    l->FineRate = 1000;
    l->PeriodNum = period_num;
    l->PeriodDen = period_den;
    l->InventoryCount = p->InventoryCount;
    for (i = 0; i < p->InventoryCount; i++) {
        const RDCV_CLOCK_SPAN *entry = &p->Inventory[i];
        RDCV_CLOCK_SPAN *published = &l->Inventory[i];
        published->Controller = entry->Controller;
        published->DeliveryMode = entry->DeliveryMode;
        published->LockUs = entry->LockUs;
        published->IfOffUs = entry->IfOffUs;
        published->PciAddress = entry->PciAddress;
        published->PciVendor = entry->PciVendor;
        published->PciDevice = entry->PciDevice;
        published->PciClass = entry->PciClass;
    }
    l->SetLockUs = p->SetLockUs;
    l->SetIfOffUs = p->SetIfOffUs;
    l->CallbackUs = p->CallbackUs;
    l->BoundaryUs = p->BoundaryUs;
    l->TimeoutLateUs = p->TimeoutLateUs;
    l->MapUs = p->MapUs;
    l->ArmSetupUs = p->ArmSetupUs;
    l->DispatchUs = p->DispatchUs;
    l->ContainUs = p->ContainUs;
    l->IrqArrivals = p->IrqArrivals;
    l->IrqDepth = p->IrqDepth;
    l->Irq0Serviced = p->Irq0Serviced;
    l->Irq0Advance = p->Irq0Advance;
    l->TailFixedUs = p->TailFixedUs;
    l->TailSlotUs = p->TailSlotUs;
    l->PumpTailUs = p->PumpTailUs;
    l->StopSegmentUs = p->StopSegmentUs;
    l->ForeignRateUs = p->ForeignRateUs;
    l->Irq0ServiceUs = p->Irq0ServiceUs;
    l->ProofFixedUs = 2 * p->TscReadUs + 1;
    l->EdgeUs = p->EdgeUs;
    return 0;
}

/* IF-enabled calibration. Check the effective period over the complete
   verified service interval, independently of the rate calibration. */
static int el_period_matches(const EL_LEG *leg, const EL_WINDOW *w)
{
    const EL_SAMPLE *a = &w->first, *b = &w->last;
    EL_WORDS ticks = el_sub(b->ticks, a->ticks);
    EL_WORDS counts, expected, measured;
    if (ticks.hi || !ticks.lo) return 0;
    counts = el_mul32(ticks.lo, leg->period_num);
    if (counts.hi >= 4096UL) return 0;
    expected = el_div(el_mul(counts, EL_SECOND), leg->period_den, NULL);
    expected = el_add(expected, el_words(b->evidence.PhaseUs, 0));
    measured = el_add(el_words(w->duration, 0), el_words(a->evidence.PhaseUs, 0));
    return !expected.hi && !measured.hi &&
           el_difference(expected.lo, measured.lo) <= w->uncertainty;
}

/* IF-enabled calibration. Reject dirty intervals and verify VTD against
   the independent bracket before applying any particular recorded reload. */
static int el_calibration_window(const RDCV_CLOCK_PROFILE *p, const EL_SAMPLE *a,
                                 const EL_SAMPLE *b, EL_WINDOW *w)
{
    u32 raw = b->raw - a->raw, span;
    if (p->WitnessSource != RDCV_SOURCE_TSC) return el_window(p, a, b, w);
    if (!el_clean(a) || !el_clean(b) ||
        a->evidence.ServiceGeneration != b->evidence.ServiceGeneration ||
        elapsed_ms_before(b->ticks, a->ticks) || !raw || raw >= EL_HALF ||
        !el_ref_delta(el_words(b->ref, b->ref_hi), el_words(a->ref, a->ref_hi), &span))
        return 0;
    w->duration = el_div(el_mul32(raw, EL_SECOND), EL_PIT_HZ, NULL).lo;
    w->uncertainty = a->evidence.PhaseUncertaintyUs + b->evidence.PhaseUncertaintyUs + 4;
    if (el_difference(w->duration, span) > w->uncertainty + el_ref_margin(p, span)) return 0;
    el_sample_copy(&w->first, a);
    el_sample_copy(&w->last, b);
    return 1;
}

/* IF-enabled control. Each sampled segment must belong to the same verified
   service generation. Port reads pace polling and bound a stopped timer. */
static int el_calibrate(const RDCV_CLOCK_PROFILE *p, EL_WINDOW *w)
{
    EL_SAMPLE first, last, sample;
    u32 polls, i;
    if (!el_sample(p, &first, NULL) || !el_clean(&first)) return 0;
    el_sample_copy(&last, &first);
    for (polls = 0; polls < 131072UL; polls++) {
        for (i = 0; i < 64; i++) inb(0x80);
        if (!el_sample(p, &sample, NULL) || el_tsc_before(sample.tsc, last.tsc) ||
            !el_calibration_window(p, &last, &sample, w)) return 0;
        el_sample_copy(&last, &sample);
        if (last.ref - first.ref >= p->MinWindowUs + 16) {
            if (!el_calibration_window(p, &first, &last, w)) return 0;
            return w->duration >= p->MinWindowUs && w->uncertainty <= w->duration / 400;
        }
    }
    return 0;
}

/* IF-enabled qualification. The selected leg covers the calibration interval. */
static const EL_LEG *el_calibrated_leg(const RDCV_CLOCK_PROFILE *p, const EL_CPU *cpu,
                                       const EL_WINDOW *w, u32 gap)
{
    u32 error = el_ref_margin(p, gap), low, high;
    if (gap <= error + w->first.tsc_skew || gap >= EL_HALF - error - w->last.tsc_skew)
        return NULL;
    low = el_rate(w, gap + error + w->last.tsc_skew, 0);
    high = el_rate(w, gap - error - w->first.tsc_skew, 1);
    return low && high ? el_bind(p, cpu, low, high, w) : NULL;
}

/* Any context. Compare exact positions in the common fractional epoch. */
static int el_phase_close(EL_TIME a, EL_TIME b, u32 max_us);

/* IF-enabled control without a contract lock. Charge the complete VTD
   anchor offset to the local phase allocation. The profile separately
   reserves presentation, reference error, and the full bridge and stop span. */
static int el_vtd_phase(const RDCV_CLOCK_PROFILE *p, const EL_SAMPLE *sample, EL_TIME position)
{
    EL_TIME reference;
    reference.us = el_sub(el_words(sample->ref, sample->ref_hi), elapsed_origin);
    reference.frac = 0;
    return el_phase_close(position, reference, 2 * p->AnchorErrorUs + 2);
}

/* IF-enabled control. Reconstruct elapsed PIT phase from both endpoints. */
static int el_system_anchor(const EL_SAMPLE *s, EL_TIME bridge, EL_TIME *position);
#endif
/* Serialized IF-enabled qualification, without a contract lock or VPICD
   depth. Only host diagnostics can supply closed-interval evidence. */
static int el_qualify(const RDCV_CLOCK_PROFILE *profile, int diagnostic_recovery)
{
#ifdef RDCV_WIN3
    EL_WINDOW window;
    EL_PAIR pair;
    static RDCV_CLOCK_LIMITS limits;
    static RDCV_CLOCK_PROFILE bound_profile;
    const EL_LEG *leg;
    EL_WORDS ref, stop, previous;
    EL_TIME position;
    EL_CPU signature;
    u32 reason, rate, f, reserve, gap, service, skew, i, since[2], until[2];
    u8 *byte = (u8 *)&limits;
    int recovering;
    if (!rdcv_host || rdcv_host->host_size != sizeof(RDCV_HOST) ||
        !rdcv_host->stop_request) return RDCV_ERR_STATE;
    f = cpu_save_cli();
    recovering = elapsed_epoch != 0;
    elapsed_initialized = 1;
    if (!diagnostic_recovery && (recovering ||
        (profile && profile->Version == RDCV_CLOCK_VERSION &&
         profile->Size == sizeof(*profile) && profile->RecoveryProof))) {
        if (!recovering) el_fault(RDCV_CLOCK_BAD_CONFIGURATION);
        cpu_restore(f);
        return RDCV_ERR_CLOCK;
    }
    if (!(f & 0x200) || reserved_lock_depth ||
        (profile && profile->Version == RDCV_CLOCK_VERSION &&
         profile->Size == sizeof(*profile) && profile->InterruptDepth &&
         *profile->InterruptDepth)) {
        el_fault(RDCV_CLOCK_NO_TIMER_PROOF);
        cpu_restore(f);
        return RDCV_ERR_CLOCK;
    }
    previous = elapsed_profile.WitnessSource == RDCV_SOURCE_TSC ?
               elapsed_pair.reference : elapsed_proved_ref;
    cpu_restore(f);
    if (recovering && (elapsed_limits.Status.State != RDCV_CLOCK_CLOSING ||
        !profile || profile->Version != RDCV_CLOCK_VERSION || profile->Size != sizeof(*profile) ||
        (el_historical_fixture(profile) ? !el_same(profile, &elapsed_profile, sizeof(*profile)) :
          (profile->VmmVersion != elapsed_profile.VmmVersion ||
           !el_same(&profile->Usb4Requested, &elapsed_profile.Usb4Requested,
                    sizeof(*profile) - 7 * sizeof(u32)))) ||
        !profile->RecoveryProof)) return RDCV_ERR_CLOCK;
    for (i = 0; i < sizeof(limits); i++) byte[i] = 0;
    reason = el_profile_limits(profile, &limits, &service, NULL);
    if (reason) return el_fault(reason);
    if (!el_cpu_signature(&signature) ||
        (recovering && !el_same(&signature, &elapsed_cpu, sizeof(signature))))
        return el_fault(RDCV_CLOCK_NO_TSC);
    if (!el_historical_fixture(profile) && !el_bind(profile, &signature, 0, 0, NULL))
        return el_fault(RDCV_CLOCK_BAD_CONFIGURATION);
    if (!el_calibrate(profile, &window)) return el_fault(RDCV_CLOCK_NO_TIMER_PROOF);
    gap = window.last.ref - window.first.ref;
    if (!el_historical_fixture(profile)) {
        const RDCV_CLOCK_PROFILE *measured;
        leg = el_calibrated_leg(profile, &signature, &window, gap);
        if (!leg) return el_fault(RDCV_CLOCK_BAD_CONFIGURATION);
        measured = leg->constants;
#ifdef RDCV_CLOCK_FIXTURE
        if (fake_clock_leg_constants) measured = fake_clock_leg_constants;
#endif
        if (measured) {
            if (!measured->TickMs || profile->TickMs < measured->TickMs ||
                profile->PumpTailUs < measured->PumpTailUs)
                return el_fault(RDCV_CLOCK_BAD_CONFIGURATION);
            el_copy(&bound_profile, profile, sizeof(bound_profile));
            el_apply_leg(&bound_profile, measured);
            profile = &bound_profile;
        }
        reason = el_profile_limits(profile, &limits, &service, leg);
        if (reason) return el_fault(reason);
        if (measured) {
            if (!el_calibrate(profile, &window)) return el_fault(RDCV_CLOCK_NO_TIMER_PROOF);
            gap = window.last.ref - window.first.ref;
            if (el_calibrated_leg(profile, &signature, &window, gap) != leg)
                return el_fault(RDCV_CLOCK_BAD_CONFIGURATION);
        }
        limits.Configuration = leg->configuration;
    }
    if (!el_pci_inventory(profile)) return el_fault(RDCV_CLOCK_BAD_INVENTORY);
    ref = el_words(window.last.ref, window.last.ref_hi);
    rate = el_rate(&window, gap, 0);
    if (rate < 10 || rate >= EL_HALF - EL_HALF / 100 ||
        !elapsed_rate_valid(profile, &window, rate, 40 + profile->MeasurementPpm))
        return el_fault(RDCV_CLOCK_RATE);
    reserve = el_drift(rate, el_envelope(profile));
    if (reserve >= rate) return el_fault(RDCV_CLOCK_RATE);
    if (profile->WitnessSource == RDCV_SOURCE_TSC) {
        EL_WORDS total;
        if (recovering) {
            if (rate - reserve < elapsed_limits.SlowRateNum[0] ||
                rate + reserve > elapsed_limits.FastRateNum[0]) return RDCV_ERR_CLOCK;
            rate = nominal_rate_num;
            reserve = elapsed_limits.FastRateNum[0] - rate;
        }
        limits.RetryUs = el_retry_limit(profile, rate - reserve, rate + reserve);
        if (!limits.RetryUs) return el_fault(RDCV_CLOCK_BAD_INVENTORY);
        {
            u32 num = limits.PeriodNum, den = limits.PeriodDen;
            u32 period = el_div(el_mul32(num, EL_SECOND), den, NULL).lo;
            u32 maximum = el_stall_maximum(profile, STALL_PIECE_US, rate - reserve, rate + reserve);
            if (!el_stop_segment_valid(profile, num, den, period, limits.RetryUs, maximum))
                return el_fault(RDCV_CLOCK_NO_TIMER_PROOF);
        }
        total = el_add(el_words(limits.ArmUs, 0),
                       el_words(profile->SetIfOffUs + limits.RetryUs, 0));
        total = el_add(total, el_words(limits.DispatchUs, 0));
        if (total.hi || total.lo >= EL_HALF - limits.ProofFixedUs)
            return el_fault(RDCV_CLOCK_NO_TIMER_PROOF);
        limits.SyncDeadlineBaseUs = total.lo + limits.ProofFixedUs;
        if (!el_take_pair(profile, rate - reserve, &pair) ||
            !el_pair_matches_anchor(profile, &pair, &window.last, rate - reserve, rate + reserve))
            return el_fault(RDCV_CLOCK_NO_WITNESS);
    } else if (!el_ref_read(profile, 1, &stop) || !el_ref_delta(stop, ref, &skew) ||
               skew > profile->AnchorErrorUs + el_ref_margin(profile, skew)) {
        return el_fault(RDCV_CLOCK_NO_CONTINUITY);
    }
    position.us = el_words(0, 0);
    position.frac = 0;
    if (recovering) {
        EL_WORDS covered = profile->WitnessSource == RDCV_SOURCE_TSC ? pair.reference : ref;
        if (!el_ref_delta(covered, previous, &gap) || gap >= profile->MaxSampleGapUs ||
            !el_ref_delta(ref, el_words(elapsed_anchor.ref, elapsed_anchor.ref_hi), &gap) ||
            gap >= profile->MaxSampleGapUs) return RDCV_ERR_CLOCK;
        since[0] = previous.lo;
        since[1] = previous.hi;
        until[0] = covered.lo;
        until[1] = covered.hi;
        if (!profile->RecoveryProof(profile->Context, since, until)) return RDCV_ERR_CLOCK;
        if (kind == RDCV_CLK_SYSTIME) {
            EL_TIME reference = elapsed_position;
            reference.us = el_add(reference.us, el_words(gap, 0));
            if (!el_system_anchor(&window.last, reference, &position)) return RDCV_ERR_CLOCK;
        } else {
            u32 delta = window.last.raw - elapsed_anchor.raw;
            if (!delta || delta >= EL_HALF) return RDCV_ERR_CLOCK;
            position = el_add_pit(elapsed_position, delta);
            if (!el_vtd_phase(profile, &window.last, position)) return RDCV_ERR_CLOCK;
        }
        if ((limits.LifetimeUs[0] || limits.LifetimeUs[1]) &&
            !elapsed_ms_before(el_add(el_sub(covered, elapsed_origin), el_words(profile->StopReserveUs, 0)),
                               el_words(limits.LifetimeUs[0], limits.LifetimeUs[1])))
            return RDCV_ERR_CLOCK;
    }
    f = cpu_save_cli();
    if (!recovering) el_copy(&elapsed_profile, profile, sizeof(*profile));
    limits.SpanOverruns = recovering ? elapsed_span_overruns : 0;
    el_copy(&elapsed_limits, &limits, sizeof(limits));
    elapsed_span_overruns = limits.SpanOverruns;
    elapsed_cpu.maximum = signature.maximum;
    elapsed_cpu.vendor[0] = signature.vendor[0];
    elapsed_cpu.vendor[1] = signature.vendor[1];
    elapsed_cpu.vendor[2] = signature.vendor[2];
    elapsed_cpu.identity = signature.identity;
    elapsed_cpu.extended = signature.extended;
    elapsed_cpu.features = signature.features;
    elapsed_cpu.invariant = signature.invariant;
    elapsed_cpu.hypervisor[0] = signature.hypervisor[0];
    elapsed_cpu.hypervisor[1] = signature.hypervisor[1];
    elapsed_cpu.hypervisor[2] = signature.hypervisor[2];
    elapsed_service = service;
    nominal_rate_num = rate;
    nominal_rate_den = EL_RATE_DEN;
    elapsed_limits.RateNum[0] = rate;
    elapsed_limits.RateDen = nominal_rate_den;
    elapsed_limits.SlowRateNum[0] = rate - reserve;
    elapsed_limits.FastRateNum[0] = rate + reserve;
    elapsed_limits.IntervalEnvelopePpm =
        el_div(el_add(el_mul32(2 * reserve, EL_SECOND), el_words(rate - reserve - 1, 0)),
               rate - reserve, NULL).lo;
    tsc_pm = rate + reserve;
    el_sample_copy(&elapsed_anchor, &window.last);
    el_sample_copy(&elapsed_window, &window.last);
    el_sample_copy(&elapsed_previous, &window.last);
    elapsed_last_tsc = window.last.tsc;
    elapsed_ref = elapsed_check = window.last.ref;
    elapsed_callout = elapsed_check_ref = ref;
    if (profile->WitnessSource == RDCV_SOURCE_TSC) el_pair_copy(&elapsed_pair, &pair);
    elapsed_reference = recovering ? el_sub(ref, elapsed_origin) : el_words(0, 0);
    elapsed_position = position;
    elapsed_proved_ref = ref;
    elapsed_proved_position = elapsed_position;
    if (!recovering) {
        elapsed_origin = ref;
        elapsed_origin_tsc = window.last.tsc;
        published_ms = el_words(0, 0);
        elapsed_published.ClockMs = elapsed_published.ClockFine[0] =
            elapsed_published.ClockFine[1] = elapsed_published.ClockUnits = 0;
    }
    scalar_position = position;
    scalar_tsc = scalar_last_tsc = elapsed_last_tsc;
    scalar_expired = 0;
    elapsed_window_valid = 1;
    elapsed_closing_catchup = 0;
    elapsed_candidate_valid = elapsed_diagnostic = 0;
    elapsed_epoch = 1;
    elapsed_limits.Status.State = RDCV_CLOCK_LIVE;
    elapsed_limits.Status.Reason = 0;
    cpu_restore(f);
    return RDCV_OK;
#else
    (void)profile;
    (void)diagnostic_recovery;
    if (!rdcv_host || rdcv_host->host_size != sizeof(RDCV_HOST) ||
        !rdcv_host->stop_request) return RDCV_ERR_STATE;
    return RDCV_ERR_CLOCK;
#endif
}

/* Serialized IF-enabled control without a contract lock, before controller
   access. A lifetime that has entered closing cannot qualify again. */
int rdcv_clock_qualify(const RDCV_CLOCK_PROFILE *profile)
{
    return el_qualify(profile, 0);
}

/* IF-enabled, quiesced control. This reservation never renews a live anchor. */
int rdcv_clock_diagnostic_begin(u32 us)
{
#ifdef RDCV_WIN3
    RDCV_ELAPSED stamp;
    u32 f;
    if (!(cpu_flags() & 0x200)) return RDCV_ERR_CLOCK;
    f = cpu_save_cli();
    if (!elapsed_epoch || elapsed_diagnostic || !us ||
        us > elapsed_profile.DiagnosticHoldUs ||
        rdcv_clock_stamp(&stamp) != RDCV_OK) {
        cpu_restore(f);
        return RDCV_ERR_CLOCK;
    }
    elapsed_diagnostic_end = el_add(elapsed_proved_ref, el_words(us, 0));
    elapsed_diagnostic = 1;
    if (el_prospective(us) != RDCV_OK) {
        elapsed_diagnostic = 0;
        cpu_restore(f);
        return RDCV_ERR_CLOCK;
    }
    cpu_restore(f);
    return RDCV_OK;
#else
    (void)us;
    return RDCV_ERR_CLOCK;
#endif
}

#ifdef RDCV_WIN3
/* Control under saved flags. Keep the epoch and replace only the estimated
   position that the new phase resolves. */
static void elapsed_apply_phase(EL_TIME target, EL_TIME bridge)
{
    EL_WORDS correction = el_sub(target.us, bridge.us);
    elapsed_position.us = el_add(elapsed_position.us, correction);
    elapsed_position.frac = target.frac;
}

/* Any context. Compare phase without dropping the fractional endpoint. */
static int el_phase_close(EL_TIME a, EL_TIME b, u32 max_us)
{
    EL_WORDS d;
    if (elapsed_ms_before(a.us, b.us) ||
        (a.us.lo == b.us.lo && a.us.hi == b.us.hi && a.frac < b.frac)) {
        EL_TIME temp = a;
        a = b;
        b = temp;
    }
    d = el_sub(a.us, b.us);
    if (a.frac < b.frac) {
        d = el_sub(d, el_words(1, 0));
        a.frac += EL_PIT_HZ;
    }
    return !d.hi && (d.lo < max_us || (d.lo == max_us && a.frac == b.frac));
}

/* IF-enabled control. Reconstruct nearest whole lost period in the common
   PIT numerator. Endpoint timer quantization is charged separately. */
static int el_system_anchor(const EL_SAMPLE *s, EL_TIME bridge, EL_TIME *position)
{
    const RDCV_CLOCK_PROFILE *p = &elapsed_profile;
    EL_TIME serviced, reference;
    EL_WORDS delta, period = el_mul32(p->PitReload, EL_SECOND), lost_counts;
    u32 pit, service, span, skew, uncertainty, lost;
    if (!el_ref_delta(el_words(s->ref, s->ref_hi),
                      el_words(elapsed_anchor.ref, elapsed_anchor.ref_hi), &span) ||
        !el_clean(s) || !el_system_delta(p, &elapsed_anchor, s) ||
        !el_timer_delta(p, &elapsed_anchor, s, &pit, &service)) return 0;
    serviced = el_add_pit(elapsed_position, pit);
    serviced.us = el_sub(el_add(serviced.us, el_words(s->evidence.PhaseUs, 0)),
                         el_words(elapsed_anchor.evidence.PhaseUs, 0));
    skew = elapsed_anchor.evidence.PhaseUncertaintyUs + s->evidence.PhaseUncertaintyUs +
           el_ref_margin(p, span) + 2;
    uncertainty = skew + el_drift(span, el_envelope(p));
    if (!el_pit_unique(p, uncertainty)) return 0;
    reference = elapsed_position;
    reference.us = el_add(reference.us, el_words(span, 0));
    lost = 0;
    if (elapsed_ms_before(serviced.us, bridge.us) ||
        (serviced.us.lo == bridge.us.lo && serviced.us.hi == bridge.us.hi &&
         serviced.frac < bridge.frac)) {
        delta = el_sub(bridge.us, serviced.us);
        if (delta.hi || delta.lo >= EL_HALF) return 0;
        delta = el_sub(el_add(el_mul32(delta.lo, EL_PIT_HZ), el_words(bridge.frac, 0)),
                       el_words(serviced.frac, 0));
        /* Division by a whole period is factored without rounding the
           half-period boundary out of the numerator. */
        period = el_words((period.lo >> 1) | (period.hi << 31), period.hi >> 1);
        lost_counts = el_div(el_add(delta, period), EL_SECOND, NULL);
        if (lost_counts.hi) return 0;
        lost = lost_counts.lo / p->PitReload;
    }
    if (lost > (0xFFFFFFFFUL - pit) / p->PitReload ||
        (lost && s->evidence.ServiceGeneration == elapsed_anchor.evidence.ServiceGeneration)) return 0;
    *position = el_add_pit(serviced, lost * p->PitReload);
    return el_phase_close(*position, bridge, uncertainty) &&
           el_phase_close(*position, reference, skew);
}

/* IF-enabled control. Keep raw ordering relative to the last trusted timer
   position so a return from a dip cannot add elapsed time. */
static int elapsed_bridge_for_backstep(u32 delta)
{
    (void)delta;
    elapsed_candidate_valid = elapsed_window_valid = 0;
    return 0;
}

/* IF-enabled control. Recovery requires continuous forward progress. */
static int elapsed_vtd_converged(const EL_WINDOW *w)
{
    return w->duration >= elapsed_profile.ConvergenceUs;
}

/* IF-enabled control. Compare with a retained reference phase as well as
   the current anchor so repeated short samples cannot reuse endpoint skew. */
static int el_vtd_anchor(const EL_SAMPLE *s, EL_TIME bridge, EL_TIME *position)
{
    const RDCV_CLOCK_PROFILE *p = &elapsed_profile;
    EL_WINDOW window;
    u32 vtd_delta = s->raw - elapsed_anchor.raw;
    u32 adjacent = s->raw - elapsed_previous.raw;
    u32 span = s->ref - elapsed_anchor.ref;
    u32 skew = 2 * p->AnchorErrorUs + el_ref_margin(p, span) + 2;
    if (vtd_delta >= EL_HALF || adjacent >= EL_HALF)
        return elapsed_bridge_for_backstep(vtd_delta);
    *position = el_add_pit(elapsed_position, vtd_delta);
    if (!el_vtd_phase(p, s, *position) ||
        !el_phase_close(*position, bridge, skew + el_drift(span, el_envelope(p))) ||
        !el_clean(s) || !elapsed_extend_vtd(vtd_delta)) {
        elapsed_candidate_valid = 0;
        return 0;
    }
    if (elapsed_limits.Status.State == RDCV_CLOCK_LIVE &&
        el_window(p, &elapsed_previous, s, &window) &&
        el_window(p, &elapsed_anchor, s, &window)) return 1;
    if (!el_window(p, &elapsed_previous, s, &window)) {
        elapsed_candidate_valid = 0;
        if (!adjacent) return 0;
    }
    if (elapsed_candidate_valid && el_window(p, &elapsed_candidate, s, &window) &&
        elapsed_vtd_converged(&window)) return 1;
    if (!elapsed_candidate_valid || !el_window(p, &elapsed_candidate, s, &window)) {
        el_sample_copy(&elapsed_candidate, s);
        elapsed_candidate_valid = 1;
    }
    return 0;
}

/* IF-enabled control. A clean rate check never renews phase by itself. */
static int el_check_rate(const EL_SAMPLE *s, int *renewed)
{
    EL_WINDOW window;
    if (!el_clean(s) || (kind == RDCV_CLK_VTD && s->raw == elapsed_previous.raw)) {
        elapsed_window_valid = 0;
        return 1;
    }
    if (!elapsed_window_valid || !el_window(&elapsed_profile, &elapsed_previous, s, &window) ||
        !el_window(&elapsed_profile, &elapsed_window, s, &window)) {
        el_sample_copy(&elapsed_window, s);
        elapsed_window_valid = 1;
        return 1;
    }
    if (window.duration < elapsed_profile.MinWindowUs) return 1;
    if (!elapsed_rate_valid(&elapsed_profile, &window, nominal_rate_num,
                            elapsed_profile.DeviationPpm - elapsed_profile.MeasurementPpm - 40))
        return 0;
    el_sample_copy(&elapsed_window, s);
    *renewed = 1;
    return 1;
}

/* Any context under saved flags. Independent progress rejects a stopped TSC,
   an unexpected jump or backstep, without using a timer service. */
static int el_bridge_valid(EL_WORDS tsc, u32 ref, EL_WORDS last, EL_TIME *bridge)
{
    EL_WORDS d;
    const RDCV_CLOCK_PROFILE *p = &elapsed_profile;
    u32 span = ref - elapsed_anchor.ref;
    if (el_tsc_before(tsc, last) || el_tsc_before(tsc, elapsed_anchor.tsc)) return 0;
    d = el_sub(tsc, elapsed_anchor.tsc);
    if (d.hi >= 0x00400000UL) return 0;
    *bridge = el_bridge(tsc);
    d = el_sub(bridge->us, elapsed_position.us);
    return !d.hi && el_difference(d.lo, span) <= el_drift(span, el_envelope(p)) +
                        p->AnchorErrorUs + el_ref_margin(p, span) + 1;
}


#endif

/* IF-enabled pump or control, outside a contract lock. */
static int el_check_live_entry(void)
{
#ifdef RDCV_WIN3
    EL_SAMPLE s;
    EL_PAIR pair;
    EL_PAIR *sample_pair = elapsed_profile.WitnessSource == RDCV_SOURCE_TSC ? &pair : NULL;
    EL_TIME bridge, position;
    EL_WORDS lifetime, last;
    EL_CPU signature;
    u32 f, reason = 0, ref, gap;
    int anchor = 0, rate_renewed = 0;
    if (!elapsed_epoch || elapsed_limits.Status.State == RDCV_CLOCK_CLOSING ||
        !(cpu_flags() & 0x200) || *elapsed_profile.InterruptDepth ||
        reserved_lock_depth) return RDCV_ERR_CLOCK;
    if (elapsed_profile.WitnessSource == RDCV_SOURCE_TSC) {
        RDCV_ELAPSED sample;
        if (el_tsc_snapshot(NULL, &sample) != RDCV_OK) return RDCV_ERR_CLOCK;
    }
    f = cpu_save_cli();
    last = elapsed_last_tsc;
    cpu_restore(f);
    if (!el_cpu_signature(&signature) || !el_same(&signature, &elapsed_cpu, sizeof(signature)))
        reason = RDCV_CLOCK_RATE;
    else if (!el_sample(&elapsed_profile, &s, sample_pair)) {
        if (elapsed_limits.Status.State == RDCV_CLOCK_CLOSING) return RDCV_ERR_CLOCK;
        reason = RDCV_CLOCK_NO_CONTINUITY;
    } else if (s.evidence.Flags & RDCV_CLOCK_CONTINUITY_LOST) reason = RDCV_CLOCK_NO_CONTINUITY;
    else if (s.evidence.Flags & RDCV_CLOCK_TRANSIENT_FAULT) reason = RDCV_CLOCK_RATE;
    ref = reason ? elapsed_ref : s.ref;
    f = cpu_save_cli();
    lifetime = el_add(elapsed_reference, el_words(ref - elapsed_ref, 0));
    if (reason) {
        el_fault(reason);
    } else if (!el_ref_delta(el_words(s.ref, s.ref_hi),
                             el_words(elapsed_previous.ref, elapsed_previous.ref_hi), &gap)) {
        el_fault(RDCV_CLOCK_NO_CONTINUITY);
    } else if (sample_pair && !el_tsc_before(pair.tsc, elapsed_pair.tsc) &&
               !el_primary_agrees(&elapsed_profile, &pair, &elapsed_pair,
                                  elapsed_limits.SlowRateNum[0], elapsed_limits.FastRateNum[0],
                                  EL_HALF)) {
        el_fault(RDCV_CLOCK_NO_CONTINUITY);
    }
    if (elapsed_limits.Status.State != RDCV_CLOCK_CLOSING &&
        (elapsed_profile.WitnessSource == RDCV_SOURCE_TSC ?
         el_prospective(0) : el_expiry(ref, lifetime)) == RDCV_OK &&
               !el_bridge_valid(s.tsc, ref, last, &bridge)) {
        el_fault(RDCV_CLOCK_RATE);
    }
    cpu_restore(f);
    if (elapsed_limits.Status.State == RDCV_CLOCK_CLOSING) return RDCV_ERR_CLOCK;

    if (!el_check_rate(&s, &rate_renewed)) reason = RDCV_CLOCK_RATE;
    else if (kind == RDCV_CLK_SYSTIME) {
        anchor = el_system_anchor(&s, bridge, &position);
        if (!anchor && el_clean(&s)) reason = RDCV_CLOCK_NO_TIMER_PROOF;
    } else {
        anchor = el_vtd_anchor(&s, bridge, &position);
    }

    f = cpu_save_cli();
    if (reason) el_fault(reason);
    if (elapsed_limits.Status.State == RDCV_CLOCK_CLOSING) {
        cpu_restore(f);
        return RDCV_ERR_CLOCK;
    }
    if (rate_renewed) {
        elapsed_check = ref;
        elapsed_check_ref = el_words(ref, s.ref_hi);
    }
    elapsed_reference = lifetime;
    elapsed_ref = ref;
    if (anchor) {
        EL_TIME vtd_position = position, bridge_position = bridge;
        if (!el_phase_close(position, bridge, elapsed_profile.PresentationErrorUs)) {
            el_fault(RDCV_CLOCK_PHASE_EXPIRED);
            cpu_restore(f);
            return RDCV_ERR_CLOCK;
        }
        elapsed_position = bridge;
        elapsed_apply_phase(vtd_position, bridge_position);
        el_sample_copy(&elapsed_anchor, &s);
        elapsed_candidate_valid = elapsed_diagnostic = 0;
        elapsed_limits.Status.State = RDCV_CLOCK_LIVE;
    } else {
        if (elapsed_limits.Status.State != RDCV_CLOCK_BRIDGING) {
            elapsed_recovery_ref = el_words(elapsed_previous.ref, elapsed_previous.ref_hi);
            if (elapsed_profile.WitnessSource == RDCV_SOURCE_TSC) {
                if (elapsed_previous.pending)
                    elapsed_recovery_ref = elapsed_previous.pending_ref;
                else if (s.pending)
                    elapsed_recovery_ref = s.pending_ref;
            }
            elapsed_recovery = elapsed_recovery_ref.lo;
        }
        elapsed_limits.Status.State = RDCV_CLOCK_BRIDGING;
        if ((elapsed_profile.WitnessSource == RDCV_SOURCE_TSC ?
             el_prospective(0) : el_expiry(ref, lifetime)) != RDCV_OK) {
            cpu_restore(f);
            return RDCV_ERR_CLOCK;
        }
    }
    el_sample_copy(&elapsed_previous, &s);
    if (el_tsc_before(elapsed_last_tsc, s.tsc)) elapsed_last_tsc = s.tsc;
    if (!elapsed_ms_before(el_words(s.ref, s.ref_hi), elapsed_proved_ref)) {
        if (sample_pair && !el_tsc_before(pair.tsc, elapsed_pair.tsc))
            el_pair_copy(&elapsed_pair, sample_pair);
        elapsed_proved_ref = el_words(s.ref, s.ref_hi);
        elapsed_proved_position = anchor ? position : bridge;
    }
    cpu_restore(f);
    return RDCV_OK;
#else
    return RDCV_ERR_CLOCK;
#endif
}

/* IF enabled, no lock and InterruptDepth zero. */
int rdcv_clock_check_live(void)
{
    int result;
    rdcv_clock_entry_begin();
    result = el_check_live_entry();
    rdcv_clock_entry_end();
    return result;
}

/* Any context. All published quantities come from the same saved-flags view. */
int rdcv_clock_get_limits(RDCV_CLOCK_LIMITS *limits)
{
#ifdef RDCV_WIN3
    u32 f;
    if (!limits || limits->Version != RDCV_CLOCK_VERSION || limits->Size != sizeof(*limits))
        return RDCV_ERR_CLOCK;
    f = cpu_save_cli();
    if (!elapsed_initialized) {
        cpu_restore(f);
        return RDCV_ERR_CLOCK;
    }
    el_copy(limits, &elapsed_limits, sizeof(*limits));
    limits->SpanOverruns = elapsed_span_overruns;
    limits->ContainVerified = contain_verified;
    limits->ContainUnverified = contain_unverified;
    limits->ContainGone = contain_gone;
    limits->Version = RDCV_CLOCK_VERSION;
    limits->Size = sizeof(*limits);
    cpu_restore(f);
    return RDCV_OK;
#else
    (void)limits;
    return RDCV_ERR_CLOCK;
#endif
}

#ifdef RDCV_WIN3
/* Any context under saved flags. Retain one coherent snapshot for stop. */
static void el_publish(EL_TIME bridge)
{
    EL_WORDS ms = el_div(bridge.us, 1000, NULL);
    EL_WORDS units = el_add(el_mul(bridge.us, 10), el_words(bridge.frac * 10 / EL_PIT_HZ, 0));
    if (elapsed_ms_before(ms, published_ms)) ms = published_ms;
    published_ms = ms;
    scalar_position = bridge;
    elapsed_published.ClockFine[0] = bridge.us.lo;
    elapsed_published.ClockFine[1] = bridge.us.hi;
    elapsed_published.ClockMs = ms.lo;
    elapsed_published.ClockUnits = (units.lo >> 20) | (units.hi << 12);
}

/* Under saved flags during closure, including under a contract lock held
   by admitted stop/fence work. This path is reserved for that work and
   never restores admission. A violated witness contract retains the last
   proved coherent snapshot for scalar callers. */
static int el_stop_read(u32 span_us, EL_WORDS *stamp)
{
    EL_TIME position = elapsed_proved_position;
    EL_WORDS ref;
    const RDCV_CLOCK_PROFILE *p = &elapsed_profile;
    EL_WORDS end, expiry = el_words(elapsed_limits.LifetimeUs[0], elapsed_limits.LifetimeUs[1]);
    u32 gap, age, hard_anchor, elapsed, check_age, catchup_age;
    if (!el_ref_read(p, 1, &ref) || elapsed_ms_before(ref, elapsed_stop_last) ||
        !el_ref_delta(ref, elapsed_closing_ref, &gap) || gap > p->StopReserveUs ||
        span_us > p->StopReserveUs - gap ||
        el_ref_margin(p, gap) > p->StopReserveUs - gap - span_us ||
        !el_ref_delta(ref, elapsed_proved_ref, &gap) ||
        !el_ref_delta(ref, el_words(elapsed_anchor.ref, elapsed_anchor.ref_hi), &age) ||
        span_us >= EL_HALF - age) return RDCV_ERR_CLOCK;
    elapsed = age + span_us;
    elapsed += el_ref_margin(p, elapsed);
    hard_anchor = !elapsed_diagnostic && kind == RDCV_CLK_SYSTIME ? p->MaxAnchorUs : elapsed_service;
    end = el_add(el_sub(ref, elapsed_origin), el_words(span_us, 0));
    check_age = ref.lo + span_us - elapsed_check;
    catchup_age = ref.lo + span_us -
                  (elapsed_diagnostic ? elapsed_diagnostic_end.lo : elapsed_recovery);
    if (elapsed > hard_anchor || elapsed > p->MaxSampleGapUs ||
        check_age >= EL_HALF || check_age + el_ref_margin(p, check_age) > p->MaxUncheckedUs ||
        ((elapsed_diagnostic || elapsed_closing_catchup) && catchup_age < EL_HALF &&
         catchup_age + el_ref_margin(p, catchup_age) > p->MaxCatchupUs) ||
        ((expiry.lo || expiry.hi) && elapsed_ms_before(expiry, end))) return RDCV_ERR_CLOCK;
    elapsed_stop_last = ref;
    if (stamp != NULL) *stamp = el_sub(ref, elapsed_origin);
    position.us = el_add(position.us, el_words(gap, 0));
    el_publish(position);
    return RDCV_OK;
}

/* Any context under saved flags. The witness measures the stop position
   against the unmodified hard expiries of the closing lifetime. */
static int el_tsc_stop(u32 span_us, EL_WORDS *stamp)
{
    EL_WORDS now = el_tsc(), lo, hi;
    EL_TIME position;
    if (scalar_expired || span_us >= EL_HALF) return RDCV_ERR_CLOCK;
    if (!el_pair_position(now, &lo, &hi) || el_hard_reason(hi, 0)) {
        scalar_expired = 1;
        return RDCV_ERR_CLOCK;
    }
    if (span_us && el_hard_reason(el_add(hi, el_words(span_us, 0)), 0))
        return RDCV_ERR_CLOCK;
    position.us = elapsed_ms_before(lo, elapsed_origin) ?
                  el_words(0, 0) : el_sub(lo, elapsed_origin);
    position.frac = 0;
    el_publish(position);
    scalar_tsc = scalar_last_tsc = now;
    if (stamp) *stamp = now;
    return RDCV_OK;
}

/* IF clear in a closing TSC lifetime. Advance only the scalar clocks;
   the retained fine count supplies their phase at the last proved read. */
static void el_expired_scalars(void)
{
    EL_WORDS now = el_tsc(), ticks, advance, fine, ms_base, units;
    if (el_tsc_before(now, scalar_last_tsc)) return;
    ticks = el_sub(now, scalar_tsc);
    if (ticks.hi >= 0x00400000UL) return;
    advance = el_div(el_mul(ticks, elapsed_limits.RateDen),
                     elapsed_limits.FastRateNum[0], NULL);
    fine = scalar_position.us;
    ms_base = el_mul(published_ms, 1000);
    if (elapsed_ms_before(ms_base, fine)) ms_base = fine;
    elapsed_published.ClockMs = el_div(el_add(ms_base, advance), 1000, NULL).lo;
    units = el_add(el_mul(el_add(fine, advance), 10),
                   el_words(scalar_position.frac * 10 / EL_PIT_HZ, 0));
    elapsed_published.ClockUnits = (units.lo >> 20) | (units.hi << 12);
    scalar_last_tsc = now;
}

/* Any context. Take the primary pair outside IF exclusion and commit it
   only if an interrupt did not already publish a newer sample. */
static int el_tsc_snapshot(RDCV_ELAPSED *elapsed, RDCV_ELAPSED *stamp)
{
    const RDCV_CLOCK_PROFILE *p = &elapsed_profile;
    EL_PAIR pair;
    EL_WORDS lo, hi, now, ref;
    EL_TIME bridge;
    u32 f, reason = 0;
    int result = RDCV_ERR_CLOCK, paired = 0, accept = 0;
    if (elapsed_limits.Status.State != RDCV_CLOCK_CLOSING && el_primary_context(p))
        paired = el_take_pair(p, elapsed_limits.SlowRateNum[0], &pair) ? 1 : -1;
    f = cpu_save_cli();
    if (elapsed_limits.Status.State != RDCV_CLOCK_CLOSING) {
        now = el_tsc();
        if (!el_pair_position(now, &lo, &hi)) {
            reason = RDCV_CLOCK_RATE;
        } else {
            reason = el_hard_reason(hi, p->StopReserveUs);
            ref = lo;
            if (!reason && paired < 0) reason = RDCV_CLOCK_NO_CONTINUITY;
            if (!reason && paired > 0 && !el_tsc_before(pair.tsc, elapsed_pair.tsc)) {
                if (!el_primary_agrees(p, &pair, &elapsed_pair, elapsed_limits.SlowRateNum[0],
                                       elapsed_limits.FastRateNum[0], EL_HALF))
                    reason = RDCV_CLOCK_NO_CONTINUITY;
                else {
                    accept = 1;
                    ref = pair.reference;
                }
            }
            if (!reason) {
                EL_WORDS anchor_ref = el_words(elapsed_anchor.ref, elapsed_anchor.ref_hi);
                u32 bridge_ref = ref.lo;
                if (accept) {
                    EL_WORDS ticks = el_sub(now, pair.tsc);
                    /* Correlate at one instant even if an IRQ ran after the pair. */
                    if (el_tsc_before(now, pair.tsc_end) || ticks.hi >= 0x00400000UL)
                        reason = RDCV_CLOCK_RATE;
                    else
                        bridge_ref += elapsed_convert_tsc(ticks, nominal_rate_num, nominal_rate_den).us.lo;
                } else if (elapsed_ms_before(ref, anchor_ref) &&
                           !elapsed_ms_before(hi, anchor_ref)) {
                    /* A lower witness endpoint can precede a fresh anchor. */
                    bridge_ref = anchor_ref.lo;
                }
                if (!reason && !el_bridge_valid(now, bridge_ref, elapsed_last_tsc, &bridge))
                    reason = RDCV_CLOCK_RATE;
            }
            if (!reason) {
                if (accept) el_pair_copy(&elapsed_pair, &pair);
                elapsed_last_tsc = now;
                elapsed_proved_ref = ref;
                elapsed_proved_position = bridge;
                el_publish(bridge);
                scalar_tsc = scalar_last_tsc = now;
                result = RDCV_OK;
            }
        }
        if (reason) el_fault(reason);
    }
    if (elapsed_limits.Status.State == RDCV_CLOCK_CLOSING) {
        if (!stamp) {
            if (!scalar_expired) {
                result = el_tsc_stop(0, NULL);
                if (result != RDCV_OK) scalar_expired = 1;
            }
            if (scalar_expired && elapsed) el_expired_scalars();
        }
    }
    if (elapsed) el_elapsed_copy(elapsed);
    if (stamp && result == RDCV_OK) {
        el_elapsed_copy(stamp);
        stamp->ClockFine[0] = now.lo;
        stamp->ClockFine[1] = now.hi;
    }
    cpu_restore(f);
    return result;
}

/* Any context. A lifetime always has a retained scalar service value. */
static int el_snapshot_inner(RDCV_ELAPSED *elapsed)
{
    EL_TIME bridge;
    EL_WORDS lifetime, tsc, ref;
    u32 gap, f;
    int result = RDCV_ERR_CLOCK;
    if (!elapsed) return RDCV_ERR_CLOCK;
    if (elapsed_epoch && elapsed_profile.WitnessSource == RDCV_SOURCE_TSC)
        return el_tsc_snapshot(elapsed, NULL);
    f = cpu_save_cli();
    if (elapsed_epoch) {
        if (elapsed_limits.Status.State != RDCV_CLOCK_CLOSING) {
            if (!el_live_ref(&elapsed_profile, &ref) ||
                !el_ref_delta(ref, elapsed_proved_ref, &gap)) {
                el_fault(RDCV_CLOCK_NO_CONTINUITY);
            } else {
                lifetime = el_sub(ref, elapsed_origin);
                tsc = el_tsc();
                if (el_expiry(ref.lo, lifetime) == RDCV_OK) {
                    if (!el_bridge_valid(tsc, ref.lo, elapsed_last_tsc, &bridge)) {
                        el_fault(RDCV_CLOCK_RATE);
                    } else {
                        elapsed_last_tsc = tsc;
                        elapsed_proved_ref = ref;
                        elapsed_proved_position = bridge;
                        el_publish(bridge);
                        result = RDCV_OK;
                    }
                }
            }
        }
        if (elapsed_limits.Status.State == RDCV_CLOCK_CLOSING) result = el_stop_read(0, NULL);
        el_elapsed_copy(elapsed);
    }
    cpu_restore(f);
    return result;
}

/* Any IF, InterruptDepth or lock state, including a scalar service read. */
static int el_snapshot(RDCV_ELAPSED *elapsed)
{
    int result;
    rdcv_clock_entry_begin();
    result = el_snapshot_inner(elapsed);
    rdcv_clock_entry_end();
    return result;
}
#endif

/* Any context. Read clocks from the live bridge or reserved stop witness. */
int rdcv_elapsed_read(RDCV_ELAPSED *elapsed)
{
#ifdef RDCV_WIN3
    return el_snapshot(elapsed);
#else
    (void)elapsed;
    return RDCV_ERR_CLOCK;
#endif
}

/* Any context during a qualified epoch. Beyond stop expiry, the TSC
   lower bound advances the scalar clocks without a phase guarantee. */
u32 rdcv_clock_units(void)
{
#ifdef RDCV_WIN3
    RDCV_ELAPSED sample;
    if (elapsed_epoch) {
        (void)el_snapshot(&sample);
        return sample.ClockUnits;
    }
#endif
    return 0;
}

/* Any context. Refusal is sticky for the current prepared instance. */
int rdcv_clock_opted_in(void)
{
#ifdef RDCV_WIN3
    return elapsed_initialized != 0;
#else
    return 0;
#endif
}

/* Any context. Check the proposed end as well as the current snapshot. */
static int el_window_entry(u32 span_us)
{
#ifdef RDCV_WIN3
    RDCV_ELAPSED sample;
    u32 f = cpu_save_cli();
    int result = RDCV_ERR_CLOCK;
    if (!elapsed_diagnostic && rdcv_clock_stamp(&sample) == RDCV_OK)
        result = el_prospective(span_us);

    cpu_restore(f);
    return result;
#else
    (void)span_us;
    return RDCV_ERR_CLOCK;
#endif
}

/* Any IF, InterruptDepth or lock state. */
int rdcv_clock_window(u32 span_us)
{
    int result;
    rdcv_clock_entry_begin();
    result = el_window_entry(span_us);
    rdcv_clock_entry_end();
    return result;
}

/* Any context. Latch a detected overrun before the next controller entry. */
static void el_span_fault_entry(void)
{
#ifdef RDCV_WIN3
    u32 f = cpu_save_cli();
    elapsed_span_overruns++;
    el_fault(RDCV_CLOCK_PHASE_EXPIRED);
    cpu_restore(f);
#endif
}

/* Any IF, InterruptDepth or lock state. */
void rdcv_clock_span_fault(void)
{
    rdcv_clock_entry_begin();
    el_span_fault_entry();
    rdcv_clock_entry_end();
}

/* Any context. The witness path samples raw TSC with the position for the
   interval stamp. The historical fixture stamps the reference epoch. */
static int el_stamp_entry(RDCV_ELAPSED *stamp)
{
#ifdef RDCV_WIN3
    EL_WORDS position;
    u32 f = cpu_save_cli();
    int result = RDCV_ERR_CLOCK;
    if (stamp && elapsed_epoch && elapsed_profile.WitnessSource == RDCV_SOURCE_TSC) {
        cpu_restore(f);
        return el_tsc_snapshot(NULL, stamp);
    }
    if (elapsed_epoch && elapsed_limits.Status.State != RDCV_CLOCK_CLOSING &&
        rdcv_elapsed_read(stamp) == RDCV_OK && elapsed_limits.Status.State != RDCV_CLOCK_CLOSING) {
        position = el_sub(elapsed_proved_ref, elapsed_origin);
        stamp->ClockFine[0] = position.lo;
        stamp->ClockFine[1] = position.hi;
        result = RDCV_OK;
    }

    cpu_restore(f);
    return result;
#else
    (void)stamp;
    return RDCV_ERR_CLOCK;
#endif
}

/* Any IF, InterruptDepth or lock state. */
int rdcv_clock_stamp(RDCV_ELAPSED *stamp)
{
    int result;
    rdcv_clock_entry_begin();
    result = el_stamp_entry(stamp);
    rdcv_clock_entry_end();
    return result;
}

/* Any context during drain. Read a prospective reserved stop interval. */
static int el_stop_window_entry(u32 span_us)
{
#ifdef RDCV_WIN3
    u32 f = cpu_save_cli();
    int result = RDCV_ERR_CLOCK;
    if (elapsed_epoch && elapsed_limits.Status.State == RDCV_CLOCK_CLOSING)
        result = elapsed_profile.WitnessSource == RDCV_SOURCE_TSC ?
                 el_tsc_stop(span_us, NULL) : el_stop_read(span_us, NULL);
    else if (elapsed_epoch)
        result = rdcv_clock_window(span_us);
    cpu_restore(f);
    return result;
#else
    (void)span_us;
    return RDCV_ERR_CLOCK;
#endif
}

/* Any IF, InterruptDepth or lock state. */
int rdcv_clock_stop_window(u32 span_us)
{
    int result;
    rdcv_clock_entry_begin();
    result = el_stop_window_entry(span_us);
    rdcv_clock_entry_end();
    return result;
}

/* Any context while closing. The work-stack resume uses the full stop cap. */
int rdcv_clock_stop_segment_window(void)
{
#ifdef RDCV_WIN3
    if (!rdcv_clock_closing()) return RDCV_ERR_CLOCK;
    return rdcv_clock_stop_window(elapsed_profile.StopSegmentUs + elapsed_profile.BoundaryUs);
#else
    return RDCV_ERR_CLOCK;
#endif
}

/* Any context during drain. Preserve the interval stamp's reference epoch. */
static int el_stop_stamp_entry(RDCV_ELAPSED *stamp)
{
#ifdef RDCV_WIN3
    u32 f = cpu_save_cli();
    int result;
    if (elapsed_epoch && elapsed_limits.Status.State == RDCV_CLOCK_CLOSING) {
        EL_WORDS time;
        result = elapsed_profile.WitnessSource == RDCV_SOURCE_TSC ?
                 el_tsc_stop(0, &time) : el_stop_read(0, &time);
        if (result == RDCV_OK) {
            el_elapsed_copy(stamp);
            stamp->ClockFine[0] = time.lo;
            stamp->ClockFine[1] = time.hi;
        }
    } else {
        result = rdcv_clock_stamp(stamp);
    }
    cpu_restore(f);
    return result;
#else
    (void)stamp;
    return RDCV_ERR_CLOCK;
#endif
}

/* Any IF, InterruptDepth or lock state. */
int rdcv_clock_stop_stamp(RDCV_ELAPSED *stamp)
{
    int result;
    rdcv_clock_entry_begin();
    result = el_stop_stamp_entry(stamp);
    rdcv_clock_entry_end();
    return result;
}

#ifdef RDCV_WIN3
/* Any context. Reference endpoint and frequency error apply to the interval.
   Absolute due times additionally pay for the presentation of ClockMs. */
static int el_bounds(const RDCV_ELAPSED *start, u32 lower[2], u32 upper[2], int stopping)
{
    RDCV_ELAPSED stamp;
    EL_WORDS delta, lo, hi, margin;
    if ((stopping ? rdcv_clock_stop_stamp(&stamp) : rdcv_clock_stamp(&stamp)) != RDCV_OK)
        return RDCV_ERR_CLOCK;
    delta = el_words(stamp.ClockFine[0], stamp.ClockFine[1]);
    if (elapsed_profile.WitnessSource == RDCV_SOURCE_TSC) {
        EL_WORDS before = start ? el_words(start->ClockFine[0], start->ClockFine[1]) :
                                  elapsed_origin_tsc;
        EL_WORDS ticks;
        u32 rem;
        if (el_tsc_before(delta, before)) return RDCV_ERR_CLOCK;
        ticks = el_sub(delta, before);
        if (ticks.hi >= 0x00400000UL) return RDCV_ERR_CLOCK;
        ticks = el_mul(ticks, elapsed_limits.RateDen);
        lo = el_div(ticks, elapsed_limits.FastRateNum[0], NULL);
        hi = el_div(ticks, elapsed_limits.SlowRateNum[0], &rem);
        margin = el_words(2 * elapsed_profile.TscReadUs, 0);
        lo = elapsed_ms_before(lo, margin) ? el_words(0, 0) : el_sub(lo, margin);
        hi = el_add(hi, el_add(margin, el_words(rem != 0, 0)));
        lower[0] = lo.lo;
        lower[1] = lo.hi;
        upper[0] = hi.lo;
        upper[1] = hi.hi;
        return RDCV_OK;
    }
    if (start) {
        EL_WORDS before = el_words(start->ClockFine[0], start->ClockFine[1]);
        if (elapsed_ms_before(delta, before)) return RDCV_ERR_CLOCK;
        delta = el_sub(delta, before);
    }
    if (delta.hi && start) return RDCV_ERR_CLOCK;
    margin = el_div(el_mul(delta, elapsed_profile.ReferencePpm), EL_SECOND, NULL);
    margin = el_add(margin, el_words(2 * elapsed_profile.ReferenceErrorUs + 1 +
                                    (start ? 0 : elapsed_limits.PhaseBoundUs), 0));
    lo = elapsed_ms_before(delta, margin) ? el_words(0, 0) : el_sub(delta, margin);
    hi = el_add(delta, margin);
    lower[0] = lo.lo;
    lower[1] = lo.hi;
    upper[0] = hi.lo;
    upper[1] = hi.hi;
    return RDCV_OK;
}
#endif

/* Any context. Live elapsed bounds. */
static int el_bounds_entry(const RDCV_ELAPSED *start, u32 lower[2], u32 upper[2])
{
#ifdef RDCV_WIN3
    return el_bounds(start, lower, upper, 0);
#else
    (void)start;
    (void)lower;
    (void)upper;
    return RDCV_ERR_CLOCK;
#endif
}

/* Any IF, InterruptDepth or lock state. */
int rdcv_clock_bounds(const RDCV_ELAPSED *start, u32 lower[2], u32 upper[2])
{
    int result;
    rdcv_clock_entry_begin();
    result = el_bounds_entry(start, lower, upper);
    rdcv_clock_entry_end();
    return result;
}

/* Any context. Reserved stop elapsed bounds. */
static int el_stop_bounds_entry(const RDCV_ELAPSED *start, u32 lower[2], u32 upper[2])
{
#ifdef RDCV_WIN3
    return el_bounds(start, lower, upper, 1);
#else
    (void)start;
    (void)lower;
    (void)upper;
    return RDCV_ERR_CLOCK;
#endif
}

/* Any IF, InterruptDepth or lock state. */
int rdcv_clock_stop_bounds(const RDCV_ELAPSED *start, u32 lower[2], u32 upper[2])
{
    int result;
    rdcv_clock_entry_begin();
    result = el_stop_bounds_entry(start, lower, upper);
    rdcv_clock_entry_end();
    return result;
}

#ifdef RDCV_WIN3
/* Any context. Convert an interval rounded outward. */
static EL_WORDS el_ticks_us(EL_WORDS ticks, u32 rate, int upper)
{
    EL_WORDS numerator = el_mul(ticks, elapsed_limits.RateDen);
    if (upper) numerator = el_add(numerator, el_words(rate - 1, 0));
    return el_div(numerator, rate, NULL);
}

/* Any context after the guarded TSC check. An unprovable age cannot fit. */
static u32 el_upper_with_margin(EL_WORDS end, EL_WORDS begin, u32 margin)
{
    EL_WORDS span, ticks;
    if (el_tsc_before(end, begin) || !elapsed_limits.SlowRateNum[0])
        return EL_HALF;
    ticks = el_sub(end, begin);
    if (ticks.hi >= 0x00400000UL) return EL_HALF;
    span = el_ticks_us(ticks, elapsed_limits.SlowRateNum[0], 1);
    if (span.hi || span.lo >= EL_HALF - margin) return EL_HALF;
    return span.lo + margin;
}

/* Any context after the guarded TSC check. General interval stamps. */
static u32 el_span_upper(EL_WORDS end, EL_WORDS begin)
{
    return el_upper_with_margin(end, begin, 2 * elapsed_profile.TscReadUs);
}

/* Any context after the guarded TSC check. Exclusions and their gaps. */
static u32 el_edge_upper(EL_WORDS end, EL_WORDS begin)
{
    return el_upper_with_margin(end, begin, elapsed_profile.EdgeUs);
}

/* IF clear, any InterruptDepth or lock depth. Check live or stop
   expiry after a non-fallible service or segment has finished. */
static void el_finished_span(void)
{
    if (elapsed_profile.WitnessSource != RDCV_SOURCE_TSC) return;
    if (elapsed_limits.Status.State != RDCV_CLOCK_CLOSING) (void)el_prospective(0);
    else if (el_tsc_stop(0, NULL) != RDCV_OK) el_fault(RDCV_CLOCK_PHASE_EXPIRED);
}

/* IF clear. Find the IRQ ceiling of one qualified controller. */
static u32 el_irq_maximum(u32 controller)
{
    u32 i;
    for (i = 0; i < elapsed_profile.InventoryCount; i++) {
        const RDCV_CLOCK_SPAN *span = &elapsed_profile.Inventory[i];
        if (span->Controller == controller) return span->IfOffUs;
    }
    return 0;
}

/* Any context. Compare the retained interval using both outward bounds. */
static int el_gap_proved(EL_WORDS now, EL_WORDS end, u32 upper)
{
    const RDCV_CLOCK_PROFILE *p = &elapsed_profile;
    EL_WORDS lower, required;

    if (upper == EL_HALF) return 0;
    lower = el_ticks_us(el_sub(now, end), elapsed_limits.FastRateNum[0], 0);
    required = el_add(el_mul32(el_gap_windows(upper), p->ForeignRateUs),
                      el_words(p->IrqLatencyUs + p->EdgeUs, 0));
    return !elapsed_ms_before(lower, required);
}

/* Any context. Test an IRQ0 observation against the matching end. */
static int el_gap_irq0(u32 serviced)
{
    const RDCV_CLOCK_PROFILE *p = &elapsed_profile;
    u32 advance;
    if (!p->Irq0Advance) return 0;
    advance = *p->Irq0Serviced - serviced;
    return advance >= p->Irq0Advance && advance < EL_HALF;
}

/* IF clear at the start of an exclusion. With an active outer exclusion
   there has been no interval in which IRQ0 could be accepted. */
static void el_merge_observe(EL_WORDS now)
{
    if (!merged_open || !merged_end_seen || merged_active) return;
    if (el_gap_irq0(merged_serviced) ||
        (merged_pic_clear && !(inb(0x21) & 1) &&
         el_gap_proved(now, el_words(merged_end.lo, merged_end.hi),
                       el_edge_upper(now, el_words(merged_end.lo, merged_end.hi))))) {
        merged_opportunity++;
        merged_open = 0;
        merged_revision++;
    }
}

/* IF clear. Charge the whole span when no opportunity has released it. */
static int el_merge_fits(EL_WORDS now, u32 maximum)
{
    u32 age = merged_open ? el_edge_upper(now, merged_start) : 0;
    return age <= elapsed_profile.SetIfOffUs && maximum <= elapsed_profile.SetIfOffUs - age;
}

/* IF clear after checking opportunity at the start of an exclusion. */
static void el_merge_begin(EL_WORDS now)
{
    if (!merged_open) {
        merged_start = now;
        merged_end_seen = 0;
        merged_open = 1;
    }
    merged_active++;
}

/* IF clear. Convert the outward ceiling before the final TSC sample. */
static EL_WORDS el_limit_ticks(u32 maximum, u32 margin)
{
    return el_div(el_mul32(maximum >= margin ? maximum - margin : 0,
                           elapsed_limits.SlowRateNum[0]), elapsed_limits.RateDen, NULL);
}

/* IF clear. Include the unsampled edges of an exclusion in its ceiling. */
static EL_WORDS el_exclusion_ticks(u32 maximum)
{
    u32 edge = elapsed_profile.EdgeUs;
    return el_limit_ticks(maximum, edge);
}

/* IF clear after the exit work. An IRQ that reopened IF also checks its
   entire reservation at this sample, with the interval stamp margin. */
static int el_merge_finish(EL_WORDS origin, u32 maximum, EL_RESERVATION *callback,
                           int stall_piece, const EL_RESERVATION *finished)
{
    EL_WORDS now, cap = el_exclusion_ticks(maximum);
    EL_WORDS merged_cap = el_exclusion_ticks(elapsed_profile.SetIfOffUs);
    EL_WORDS reservation_cap;
    u32 margin = 2 * elapsed_profile.TscReadUs;
    int outer = !--merged_active, result = RDCV_OK, over_piece, over_span;
    if (finished) reservation_cap = el_limit_ticks(finished->maximum, margin);
    if (callback) callback->start = el_tsc();
    if (outer) {
        merged_serviced = elapsed_profile.Irq0Serviced ? *elapsed_profile.Irq0Serviced : 0;
        merged_pic_clear = !(inb(0x21) & 1);
    }
    now = el_tsc();
    over_piece = maximum < elapsed_profile.EdgeUs || el_tsc_before(now, origin) ||
                 elapsed_ms_before(cap, el_sub(now, origin));
    over_span = el_tsc_before(now, merged_start) ||
                elapsed_ms_before(merged_cap, el_sub(now, merged_start));
    if (finished && (finished->maximum < margin || el_tsc_before(now, finished->start) ||
                     elapsed_ms_before(reservation_cap, el_sub(now, finished->start))))
        over_piece = 1;
    if (over_piece || over_span) {
        if (over_span || !stall_piece) rdcv_clock_span_fault();
        if (over_piece && stall_piece) el_fault(RDCV_CLOCK_STALL_SOURCE);
        if (outer) now = el_tsc();
        result = RDCV_ERR_CLOCK;
    }
    if (outer) {
        merged_end.lo = now.lo;
        merged_end.hi = now.hi;
        merged_end_seen = 1;
        merged_revision++;
    }
    return result;
}

/* IF clear at the end of an exclusion, after its substantive exit work. */
static int el_merge_end(EL_WORDS origin, u32 maximum, EL_RESERVATION *callback,
                        int stall_piece)
{
    return el_merge_finish(origin, maximum, callback, stall_piece, NULL);
}

/* Enter with IF set and no active exclusion. Return with IF clear.
   An interrupt that joins changes the retained end. One that proves a
   gap releases the waited span even if it leaves a new span open. */
static int el_gap_poll(u32 *flags, EL_WORDS *origin, u32 initial_state, u32 opportunity)
{
    const volatile u32 *state = &elapsed_limits.Status.State;
    u32 revision, upper;
    EL_WORDS end, now;
    int proved;

    for (;;) {
        do {
            revision = merged_revision;
            now = el_tsc();
            end = el_words(merged_end.lo, merged_end.hi);
            upper = el_edge_upper(now, end);
            proved = el_gap_irq0(merged_serviced) ||
                     (merged_pic_clear && !(inb(0x21) & 1) &&
                      el_gap_proved(now, end, upper));
        } while (*state == initial_state && opportunity == merged_opportunity &&
                 (revision != merged_revision ||
                  (!proved && upper <= elapsed_limits.RetryUs)));
        *flags = cpu_save_cli();
        *origin = el_tsc();
        if (*state != initial_state) return 0;
        if (opportunity != merged_opportunity) return 1;
        if (revision != merged_revision) {
            cpu_restore(*flags);
            continue;
        }
        if (!proved) return 0;
        merged_open = 0;
        merged_revision++;
        merged_opportunity++;
        return 1;
    }
}
/* IF clear with saved IF set and no active exclusion. Poll from the
   retained endpoint, including any changes made as IF comes back on. */
static int el_retry_gap(u32 *flags, EL_WORDS *origin)
{
    u32 state = elapsed_limits.Status.State, opportunity = merged_opportunity;
    cpu_restore(*flags);
    return el_gap_poll(flags, origin, state, opportunity);
}

/* IF clear at stop admission. Allow for a join up to the open span's
   ceiling, then a retry window. A rejected entry may sample after that
   ceiling without extending the retained span. */
static int el_stop_retry_fits(EL_WORDS origin, u32 base, u32 budget)
{
    const RDCV_CLOCK_PROFILE *p = &elapsed_profile;
    EL_WORDS ticks = el_sub(origin, merged_start);
    u32 retry = elapsed_limits.RetryUs + p->EdgeUs;
    if (!merged_open || el_tsc_before(origin, merged_start)) return 0;
    if (!elapsed_ms_before(el_exclusion_ticks(p->SetIfOffUs), ticks)) {
        u32 age = el_ticks_us(ticks, elapsed_limits.SlowRateNum[0], 0).lo;
        retry += p->SetIfOffUs - age;
    }
    return retry <= budget && rdcv_clock_stop_window(base + retry) == RDCV_OK;
}

/* IF clear, with no retry unless the caller can restore an IF-set state.
   A stop scan supplies its final charge and the slack available for a retry.
   The original scan origin expires once IF is restored for polling. */
static int el_helper_exclusion(u32 *flags, u32 maximum, u32 charge, EL_WORDS origin,
                                u32 retry_base, u32 retry_budget, int *fallback)
{
    if (exclusion_depth == RDCV_RESERVE_DEPTH) return RDCV_ERR_STATE;
    el_merge_observe(origin);
    if (!el_merge_fits(origin, charge)) {
        if (!(*flags & 0x200) || merged_active ||
            (retry_base && !el_stop_retry_fits(origin, retry_base, retry_budget)))
            return RDCV_ERR_CLOCK;
        if (fallback) *fallback = 0;
        if (!el_retry_gap(flags, &origin)) return RDCV_ERR_CLOCK;
        if (!el_merge_fits(origin, charge)) return RDCV_ERR_CLOCK;
    }
    el_merge_begin(origin);
    exclusion_callback[exclusion_depth] = NULL;
    exclusion_start[exclusion_depth] = origin;
    exclusion_maximum[exclusion_depth++] = maximum;
    return RDCV_OK;
}

/* IF clear. Bound the first merged exclusion of an IF-enabled entry. */
static u32 el_entry_if_off(u32 controller, int whole_set)
{
    u32 i, largest = 0;
    for (i = 0; i < elapsed_profile.InventoryCount; i++) {
        const RDCV_CLOCK_SPAN *span = &elapsed_profile.Inventory[i];
        if (!whole_set && controller == span->Controller) return span->IfOffUs;
        if (span->IfOffUs > largest) largest = span->IfOffUs;
    }
    return largest;
}

/* IF clear. Record the scope of an already admitted callback or segment. */
static void el_reservation_push(u32 kind, u32 maximum, int excludes,
                                EL_WORDS origin, RDCV_RESERVATION *r)
{
    EL_RESERVATION *slot = &reservations[reservation_depth];
    if (excludes) el_merge_begin(origin);
    if (kind == RDCV_RESERVE_IRQ) irq_reservation_depth++;
    slot->excludes = excludes;
    slot->handle = r;
    slot->start = origin;
    slot->maximum = maximum;
    slot->kind = kind;
    r->Slot = ++reservation_depth;
}

#endif

/* IF clear immediately after saving flags, through the matching end. */
int rdcv_clock_exclusion_admit(u32 *flags, u32 max_us)
{
#ifdef RDCV_WIN3
    if (elapsed_epoch && elapsed_profile.WitnessSource == RDCV_SOURCE_TSC)
        return el_helper_exclusion(flags, max_us, max_us, el_tsc(), 0, 0, NULL);
#else
    (void)flags;
    (void)max_us;
#endif
    return RDCV_OK;
}

/* IF clear immediately after CLI. Save an origin for a qualified callback. */
void rdcv_clock_exclusion_origin(u32 origin[2])
{
#ifdef RDCV_WIN3
    if (elapsed_epoch && elapsed_profile.WitnessSource == RDCV_SOURCE_TSC) {
        cpu_tsc(origin);
        return;
    }
#endif
    origin[0] = origin[1] = 0;
}

/* IF clear. The origin precedes callback entry and handle bookkeeping. */
int rdcv_clock_exclusion_admit_from(u32 *flags, u32 max_us, const u32 origin[2])
{
#ifdef RDCV_WIN3
    if (elapsed_epoch && elapsed_profile.WitnessSource == RDCV_SOURCE_TSC)
        return el_helper_exclusion(flags, max_us, max_us, el_words(origin[0], origin[1]), 0, 0, NULL);
#else
    (void)flags;
    (void)max_us;
    (void)origin;
#endif
    return RDCV_OK;
}

/* IF clear at the closing scan, with the remainder reserved by its caller. */
int rdcv_clock_stop_exclusion_admit_from(u32 *flags, u32 maximum, const u32 stamp[2],
                                        u32 retry_budget)
{
#ifdef RDCV_WIN3
    if (elapsed_epoch && elapsed_profile.WitnessSource == RDCV_SOURCE_TSC &&
        elapsed_limits.Status.State == RDCV_CLOCK_CLOSING)
        return el_helper_exclusion(flags, maximum, maximum, el_words(stamp[0], stamp[1]),
                                   maximum, retry_budget, NULL);
#else
    (void)flags;
    (void)maximum;
    (void)stamp;
    (void)retry_budget;
#endif
    return RDCV_ERR_CLOCK;
}

/* IF clear and unable to enable it during admission. */
int rdcv_clock_exclusion_try_begin(u32 max_us)
{
    u32 flags = 0;
    return rdcv_clock_exclusion_admit(&flags, max_us);
}

/* IF-enabled unlocked control between two exclusions. */
int rdcv_clock_gap(void)
{
#ifdef RDCV_WIN3
    int ready;
    EL_WORDS origin;
    u32 f, opportunity = merged_opportunity, state = elapsed_limits.Status.State;
    if (!elapsed_epoch || elapsed_profile.WitnessSource != RDCV_SOURCE_TSC ||
        !(cpu_flags() & 0x200) || merged_active || reserved_lock_depth ||
        *elapsed_profile.InterruptDepth || state == RDCV_CLOCK_CLOSING)
        return RDCV_ERR_CLOCK;
    if (!merged_open) return RDCV_OK;
    ready = el_gap_poll(&f, &origin, state, opportunity);
    if (!ready && elapsed_limits.Status.State != RDCV_CLOCK_CLOSING)
        rdcv_clock_span_fault();
    cpu_restore(f);
    return ready ? RDCV_OK : RDCV_ERR_CLOCK;
#else
    return RDCV_ERR_CLOCK;
#endif
}

/* IF clear at the scan entry, with saved flags available for one retry.
   The scan and selected callback share a single prospective admission. */
static int el_scan_begin_from(u32 *flags, u32 kind, u32 max_us, RDCV_RESERVATION *r,
                              const u32 stamp[2], u32 retry_budget, int *fallback)
{
#ifdef RDCV_WIN3
    const RDCV_CLOCK_PROFILE *p = &elapsed_profile;
    EL_WORDS origin;
    int result;
    u32 boundary = p->BoundaryUs, if_off;
    int stopping = kind == RDCV_RESERVE_STOP;
    if (!elapsed_epoch || p->WitnessSource != RDCV_SOURCE_TSC) return RDCV_ERR_STATE;
    origin = el_words(stamp[0], stamp[1]);
    if (reservation_depth == RDCV_RESERVE_DEPTH ||
        (kind != RDCV_RESERVE_SYNC && !stopping) ||
        max_us > (stopping ? p->StopSegmentUs : p->CallbackUs))
        return RDCV_ERR_STATE;
    if (stopping != (elapsed_limits.Status.State == RDCV_CLOCK_CLOSING) ||
        (stopping && !handoff_claimed)) return RDCV_ERR_CLOCK;
    if_off = el_entry_if_off(0, 1);
    result = el_helper_exclusion(flags, boundary, boundary + if_off, origin,
                                 stopping ? boundary + max_us : 0, retry_budget, fallback);
    if (result != RDCV_OK) return result;
    if ((stopping ? rdcv_clock_stop_window(boundary + max_us) :
                    rdcv_clock_window(boundary + max_us)) != RDCV_OK) {
        if (fallback) *fallback = 0;
        rdcv_clock_exclusion_end();
        return RDCV_ERR_CLOCK;
    }
    if (r) rdcv_clock_scan_reserve(kind, max_us, r);
    return RDCV_OK;
#else
    (void)flags;
    (void)kind;
    (void)max_us;
    (void)r;
    (void)stamp;
    (void)retry_budget;
    (void)fallback;
    return RDCV_ERR_STATE;
#endif
}

/* IF clear at entry and return. Live scans may retry once. */
int rdcv_clock_scan_begin_from(u32 *flags, u32 kind, u32 max_us, RDCV_RESERVATION *r,
                              const u32 stamp[2])
{
    return el_scan_begin_from(flags, kind, max_us, r, stamp, 0, NULL);
}

/* IF clear at a closing scan. The caller owns the reservation and budget.
   On refusal, fallback permits reuse of the original CLI's stamp. */
int rdcv_clock_stop_scan_begin_from(u32 *flags, u32 max_us, const u32 stamp[2],
                                   u32 retry_budget, int *fallback)
{
    *fallback = 1;
    return el_scan_begin_from(flags, RDCV_RESERVE_STOP, max_us, NULL, stamp,
                              retry_budget, fallback);
}

/* IF clear inside an admitted scan, after the dispatch decision. */
void rdcv_clock_scan_reserve(u32 kind, u32 max_us, RDCV_RESERVATION *r)
{
#ifdef RDCV_WIN3
    u32 index = exclusion_depth - 1;
    el_reservation_push(kind, max_us, 0, exclusion_start[index], r);
    exclusion_callback[index] = &reservations[reservation_depth - 1];
#else
    (void)kind;
    (void)max_us;
    (void)r;
#endif
}

/* IF clear immediately after CLI. End with rdcv_clock_exclusion_end. */
int rdcv_clock_scan_begin(u32 *flags, u32 kind, u32 max_us, RDCV_RESERVATION *r)
{
    u32 origin[2];
    rdcv_clock_exclusion_origin(origin);
    return rdcv_clock_scan_begin_from(flags, kind, max_us, r, origin);
}

/* Any context. Check whether qualified work may run in this context. */
int rdcv_clock_work_context(void)
{
#ifdef RDCV_WIN3
    if (elapsed_initialized) return elapsed_epoch && el_primary_context(&elapsed_profile);
#endif
    return 1;
}

/* Serialized IF-enabled arm. The profile's limits are fixed through arm. */
u32 rdcv_clock_dma_tail_budget(u32 slice)
{
#ifdef RDCV_WIN3
    const RDCV_CLOCK_LIMITS *limits = &elapsed_limits;
    u32 tail = limits->PumpTailUs, deferred;
    if (tail > limits->BoundaryUs) tail = limits->BoundaryUs;
    if (tail > slice) return 0;
    deferred = limits->TailFixedUs + RDCV_DEFER_SLOTS * limits->TailSlotUs;
    if (tail <= deferred) return 0;
    tail -= deferred;
    return tail < limits->CallbackUs ? tail : limits->CallbackUs;
#else
    (void)slice;
    return 0;
#endif
}

#ifndef RDCV_DMA_CLOCK_WORK
#define RDCV_DMA_CLOCK_WORK() ((void)0)
#endif

/* Qualified arm or pump. Use the admitted slow TSC rate. */
u32 rdcv_clock_dma_us(u32 ticks)
{
#ifdef RDCV_WIN3
    RDCV_DMA_CLOCK_WORK();
    return el_span_upper(el_words(ticks, 0), el_words(0, 0));
#else
    (void)ticks;
    return 0;
#endif
}

#define DMA_SCRUB_TIMER_EDGE_ARRIVALS 2
#define DMA_SCRUB_TSC_READS           8
#define DMA_SCRUB_CLOCK_EDGES         4

/* Qualified arm or pump. Budget the same interrupt arrivals used by
   qualification, a timer arrival at either edge, and the scrub bookkeeping. */
u32 rdcv_clock_dma_overhead(u32 span, u32 words)
{
#ifdef RDCV_WIN3
    const RDCV_CLOCK_PROFILE *p = &elapsed_profile;
    u32 i, irq = 0, period;
    for (i = 0; i < p->InventoryCount; i++) {
        RDCV_DMA_CLOCK_WORK();
        if (p->Inventory[i].IfOffUs > irq) irq = p->Inventory[i].IfOffUs;
    }
    RDCV_DMA_CLOCK_WORK();
    irq += p->VpicdEntryUs + p->VpicdExitUs;
    period = el_div(el_mul32(elapsed_limits.PeriodNum, EL_SECOND),
                    elapsed_limits.PeriodDen, NULL).lo;
    if (!period) period = 1;
    return (span / period + DMA_SCRUB_TIMER_EDGE_ARRIVALS) * p->Irq0ServiceUs + p->ForeignUs +
           irq * p->IrqArrivals + DMA_SCRUB_TSC_READS * p->TscReadUs +
           DMA_SCRUB_CLOCK_EDGES * p->EdgeUs + rdcv_clock_dma_us(1024 + 64 * words);
#else
    (void)span;
    (void)words;
    return 0;
#endif
}

/* IF-enabled pump tail. Account for the remainder of an enclosing span. */
u32 rdcv_dma_scrub_room(void)
{
#ifdef RDCV_WIN3
    u32 f = cpu_save_cli(), room = elapsed_profile.CallbackUs;
    if (reservation_depth) {
        const EL_RESERVATION *r = &reservations[reservation_depth - 1];
        u32 used = el_span_upper(el_tsc(), r->start);
        room = used < r->maximum ? r->maximum - used : 0;
    }
    cpu_restore(f);
    return room;
#else
    return 0;
#endif
}

/* IF clear immediately before restoring flags for the matching begin. */
int rdcv_clock_exclusion_end(void)
{
#ifdef RDCV_WIN3
    if (exclusion_depth) {
        u32 index = --exclusion_depth;
        return el_merge_end(exclusion_start[index], exclusion_maximum[index],
                            exclusion_callback[index], 0);
    }
#endif
    return RDCV_OK;
}

/* Any context, including IF clear, any depth or an existing lock. */
static int el_reserve_begin_entry(u32 kind, u32 controller, u32 max_us,
                                  RDCV_RESERVATION *r, int irq_wrapper, int whole_set,
                                  u32 *stop_budget, const u32 *scrub_origin)
{
#ifdef RDCV_WIN3
    u32 f = cpu_save_cli(), irq_cap = 0;
    int result = RDCV_ERR_STATE;
    EL_WORDS origin, retry_start;
    if (elapsed_epoch) retry_start = origin = el_tsc();
    if (irq_wrapper) clock_entries++;
    if (kind == RDCV_RESERVE_IRQ) irq_cap = el_irq_maximum(controller);
    if (irq_wrapper) max_us = irq_cap;
    if (r && reservation_depth < RDCV_RESERVE_DEPTH &&
        (kind == RDCV_RESERVE_SYNC || kind == RDCV_RESERVE_IRQ || kind == RDCV_RESERVE_STOP) &&
        max_us <= (kind == RDCV_RESERVE_STOP ? elapsed_profile.StopSegmentUs :
                   elapsed_profile.CallbackUs)) {
        u32 budget = max_us + elapsed_profile.BoundaryUs;
        int stopping = kind == RDCV_RESERVE_STOP, retried = 0;
        u32 available = stop_budget ? *stop_budget : 0xFFFFFFFFUL;
        int excludes = kind == RDCV_RESERVE_IRQ || !(f & 0x200) || reserved_lock_depth;
        u32 if_off = excludes ? max_us : el_entry_if_off(controller, whole_set);
        result = RDCV_ERR_CLOCK;
        if (elapsed_epoch && budget >= max_us && budget <= available &&
            (kind != RDCV_RESERVE_IRQ ||
             (max_us && irq_reservation_depth < elapsed_profile.IrqDepth &&
              *elapsed_profile.InterruptDepth <= elapsed_profile.IrqDepth &&
              max_us <= irq_cap))) {
            el_merge_observe(origin);
            if (!scrub_origin && !el_merge_fits(origin, if_off) && (f & 0x200) && !merged_active) {
                if (stopping && (elapsed_limits.Status.State != RDCV_CLOCK_CLOSING ||
                                 !handoff_claimed ||
                                 !el_stop_retry_fits(origin, budget, available - budget))) {
                    cpu_restore(f);
                    return RDCV_ERR_CLOCK;
                }
                /* A refused entry has not started a measured exclusion. */
                if (!el_retry_gap(&f, &origin)) {
                    cpu_restore(f);
                    return RDCV_ERR_CLOCK;
                }
                retried = 1;
            }
            if (el_merge_fits(origin, if_off) &&
                stopping == (elapsed_limits.Status.State == RDCV_CLOCK_CLOSING) &&
                (!stopping || handoff_claimed) &&
                (stopping ? rdcv_clock_stop_window(budget) : rdcv_clock_window(budget)) == RDCV_OK) {
                EL_WORDS now = el_tsc();
                u32 debit = stop_budget && retried ? el_span_upper(now, retry_start) : 0;
                if (debit < EL_HALF && debit <= available - budget &&
                    (!excludes || el_edge_upper(now, origin) <= max_us)) {
                    if (scrub_origin) now = el_words(scrub_origin[0], scrub_origin[1]);
                    el_reservation_push(kind, max_us, excludes, excludes ? origin : now, r);
                    if (stop_budget) *stop_budget -= debit;
                    result = RDCV_OK;
                    if (kind == RDCV_RESERVE_IRQ && (f & 0x200)) {
                        /* The reservation spans the handler, but this
                           exclusion ends before the handler can run. */
                        reservations[reservation_depth - 1].excludes = 0;
                        result = el_merge_end(origin, max_us, NULL, 0);
                        if (result != RDCV_OK) {
                            irq_reservation_depth--;
                            reservation_depth--;
                            r->Slot = 0;
                        }
                    }
                }
            }
        }
    }
    cpu_restore(f);
    return result;
#else
    (void)kind;
    (void)controller;
    (void)max_us;
    (void)r;
    (void)irq_wrapper;
    (void)whole_set;
    (void)stop_budget;
    (void)scrub_origin;
    return RDCV_ERR_STATE;
#endif
}

/* Any IF, InterruptDepth or lock state. */
int rdcv_reserve_begin(u32 kind, u32 controller, u32 max_us, RDCV_RESERVATION *r)
{
    int result;
    rdcv_clock_entry_begin();
    result = el_reserve_begin_entry(kind, controller, max_us, r, 0, 0, NULL, NULL);
    rdcv_clock_entry_end();
    return result;
}

/* IF-enabled pump. Include planning and admission in the scrub span.
   If exclusion admission would need a gap retry, leave the scrub pending. */
int rdcv_reserve_scrub(u32 owner, u32 maximum, const u32 origin[2], RDCV_RESERVATION *r)
{
    int result;
    rdcv_clock_entry_begin();
    result = el_reserve_begin_entry(RDCV_RESERVE_SYNC, owner, maximum, r, 0, 0, NULL, origin);
    rdcv_clock_entry_end();
    return result;
}

/* IF-enabled pump, after a refused scrub admission. */
void rdcv_clock_scrub_check(const u32 origin[2], u32 maximum)
{
#ifdef RDCV_WIN3
    if (el_span_upper(el_tsc(), el_words(origin[0], origin[1])) > maximum)
        rdcv_clock_span_fault();
#else
    (void)origin;
    (void)maximum;
#endif
}

/* Any IF, InterruptDepth or lock state. The pump can select any controller. */
int rdcv_reserve_set(u32 kind, u32 max_us, RDCV_RESERVATION *r)
{
    int result;
    if (kind == RDCV_RESERVE_IRQ) return RDCV_ERR_STATE;
    rdcv_clock_entry_begin();
    result = el_reserve_begin_entry(kind, 0, max_us, r, 0, 1, NULL, NULL);
    rdcv_clock_entry_end();
    return result;
}

/* IF-enabled stop with no interrupt depth or contract lock. The caller
   reserves the segment and boundary; a successful retry debits its own time. */
int rdcv_reserve_stop_set(u32 max_us, u32 *budget_us, RDCV_RESERVATION *r)
{
    int result;
    rdcv_clock_entry_begin();
    result = el_reserve_begin_entry(RDCV_RESERVE_STOP, 0, max_us, r, 0, 1, budget_us, NULL);
    rdcv_clock_entry_end();
    return result;
}

/* Same IF/lock/depth and stack context as the successful begin. */
static void el_reserve_end_entry(RDCV_RESERVATION *r)
{
#ifdef RDCV_WIN3
    u32 f = cpu_save_cli();
    EL_WORDS origin;
    int split = reservation_depth && reservations[reservation_depth - 1].handle == r &&
        reservations[reservation_depth - 1].kind == RDCV_RESERVE_IRQ &&
        !reservations[reservation_depth - 1].excludes;
    if (split && elapsed_epoch && (f & 0x200)) origin = el_tsc();
    if (reservation_depth && reservations[reservation_depth - 1].handle == r) {
        EL_RESERVATION *slot = &reservations[--reservation_depth];
        r->Slot = 0;
        if (slot->kind == RDCV_RESERVE_IRQ) {
            irq_reservation_depth--;
            if (!slot->excludes) {
                if (!(f & 0x200)) {
                    rdcv_clock_span_fault();
                    cpu_restore(f);
                    return;
                }
                el_merge_observe(origin);
                el_merge_begin(origin);
                el_finished_span();
                (void)el_merge_finish(origin, slot->maximum, NULL, 0, slot);
                cpu_restore(f);
                return;
            }
        }
        el_finished_span();
        if (slot->excludes) (void)el_merge_end(slot->start, slot->maximum, NULL, 0);
        else if (el_span_upper(el_tsc(), slot->start) > slot->maximum) rdcv_clock_span_fault();
    }
    cpu_restore(f);
#else
    (void)r;
#endif
}

/* Same IF, InterruptDepth and lock stack as the matching begin. */
void rdcv_reserve_end(RDCV_RESERVATION *r)
{
    rdcv_clock_entry_begin();
    el_reserve_end_entry(r);
    rdcv_clock_entry_end();
}

/* VPICD dispatch with InterruptDepth raised, any IF or lock state. */
int rdcv_irq_span_begin(u32 controller, RDCV_RESERVATION *r)
{
    int result;
    result = el_reserve_begin_entry(RDCV_RESERVE_IRQ, controller, 0, r, 1, 0, NULL, NULL);
    rdcv_clock_entry_end();
    return result;
}

/* Same IF, InterruptDepth and lock stack as the matching begin. */
void rdcv_irq_span_end(u32 controller, RDCV_RESERVATION *r)
{
    rdcv_clock_entry_begin();
    (void)controller;
    el_reserve_end_entry(r);
    rdcv_clock_entry_end();
}

#ifdef RDCV_WIN3
/* Any context under saved flags. Contain before returning to a defective host. */
static void el_unreserved(void)
{
    u32 generation = rdcv_contain_generation();
    elapsed_span_overruns++;
    el_fault(RDCV_CLOCK_UNRESERVED);
    if (generation) (void)rdcv_contain(generation, NULL);
}

/* Any context. A reference read is permitted only outside interrupt or lock. */
static int el_stall_reference(EL_PAIR *pair)
{
    if (elapsed_limits.Status.State == RDCV_CLOCK_CLOSING ||
        !el_primary_context(&elapsed_profile)) return 0;
    return el_read_pair(&elapsed_profile, pair) ? 1 : -1;
}

/* IF enabled, no interrupt depth or contract lock. The inner and outer
   endpoints include both bracket widths in the bounds on reference advance. */
static int el_stall_agrees(const RDCV_CLOCK_PROFILE *p, const EL_PAIR *before,
                           const EL_PAIR *after)
{
    EL_WORDS lower;
    u32 span, upper, margin;
    if (!el_ref_delta(after->reference, before->reference, &span) ||
        el_tsc_before(after->tsc, before->tsc_end)) return 0;
    upper = el_span_upper(after->tsc_end, before->tsc);
    if (upper == EL_HALF) return 0;
    lower = el_ticks_us(el_sub(after->tsc, before->tsc_end),
                        elapsed_limits.FastRateNum[0], 0);
    margin = el_ref_margin(p, span);
    return !lower.hi && (lower.lo <= span || lower.lo - span <= margin + 2 * p->TscReadUs) &&
           (span <= upper || span - upper <= margin);
}
#endif

/* Any context, including IF clear and a lock held, inside a reservation. */
static void el_stall_entry(u32 us)
{
#ifdef RDCV_WIN3
    u32 f, piece, whole, age, maximum, slow, fast;
    int skip_waits = 0;
    EL_WORDS bound, begin, end, now;
    const RDCV_CLOCK_PROFILE *p = &elapsed_profile;
    f = cpu_save_cli();
    if (!reservation_depth || p->StallSource != RDCV_SOURCE_TSC) {
        el_unreserved();
        cpu_restore(f);
        return;
    }
    if (!us) {
        cpu_restore(f);
        return;
    }
    whole = us / STALL_PIECE_US;
    piece = us % STALL_PIECE_US;
    slow = elapsed_limits.SlowRateNum[0];
    fast = elapsed_limits.FastRateNum[0];
    maximum = el_stall_maximum(p, whole ? STALL_PIECE_US : piece, slow, fast);
    bound = el_mul32(whole, maximum);
    if (piece) {
        u32 tail = whole ? el_stall_maximum(p, piece, slow, fast) : maximum;
        bound = el_add(bound, el_words(tail, 0));
    }
    now = el_tsc();
    age = el_span_upper(now, reservations[reservation_depth - 1].start);
    if (!bound.hi && (f & 0x200) && !merged_active && !reserved_lock_depth) {
        el_merge_observe(now);
        if (!el_merge_fits(now, bound.lo)) {
            u32 waits = el_stall_waits(p, whole + (piece != 0), maximum);
            if (!waits) {
                el_unreserved();
                cpu_restore(f);
                return;
            }
            bound = el_add(bound, el_mul32(waits, elapsed_limits.RetryUs));
        }
    }
    bound = el_add(bound, el_words(age, 0));
    if (!maximum || bound.hi || bound.lo > reservations[reservation_depth - 1].maximum) {
        el_unreserved();
        cpu_restore(f);
        return;
    }
    if (elapsed_limits.Status.State == RDCV_CLOCK_CLOSING &&
        el_tsc_stop(bound.lo - age, NULL) != RDCV_OK) {
        cpu_restore(f);
        return;
    }
    cpu_restore(f);

    while (us) {
        EL_PAIR before, after;
        int paired = el_stall_reference(&before), gap_failed = 0;
        u32 reason = paired < 0 ? RDCV_CLOCK_NO_CONTINUITY : 0;
        EL_WORDS target, ticks, edge;
        piece = us > STALL_PIECE_US ? STALL_PIECE_US : us;
        f = cpu_save_cli();
        edge = el_tsc();
        target = el_stall_ticks(piece, fast);
        maximum = el_stall_maximum(p, piece, slow, fast);
        el_merge_observe(edge);
        if (!skip_waits && (f & 0x200) && !merged_active && !reserved_lock_depth &&
            merged_open && !el_merge_fits(edge, maximum))
            gap_failed = !el_retry_gap(&f, &edge);
        if (gap_failed) skip_waits = 1;
        el_merge_begin(edge);
        begin = el_tsc();
        do {
            end = el_tsc();
            ticks = el_sub(end, begin);
        } while (elapsed_ms_before(ticks, target));
        if (el_edge_upper(end, begin) > maximum)
            reason = RDCV_CLOCK_STALL_SOURCE;
        if (el_merge_end(edge, maximum, NULL, 1) != RDCV_OK) gap_failed = 0;
        cpu_restore(f);

        if (paired > 0 && !reason && elapsed_limits.Status.State != RDCV_CLOCK_CLOSING) {
            paired = el_stall_reference(&after);
            if (paired < 0) reason = RDCV_CLOCK_NO_CONTINUITY;
            else if (paired > 0 && !el_stall_agrees(p, &before, &after))
                reason = RDCV_CLOCK_STALL_SOURCE;
        }
        f = cpu_save_cli();
        if (gap_failed) rdcv_clock_span_fault();
        el_finished_span();
        if (reason) el_fault(reason);
        cpu_restore(f);
        us -= piece;
    }
#else
    (void)us;
#endif
}

/* Any IF, InterruptDepth or lock state. */
void rdcv_stall_reserved(u32 us)
{
    rdcv_clock_entry_begin();
    el_stall_entry(us);
    rdcv_clock_entry_end();
}

/* Any context and lock depth. Always preserve exclusion through unlock. */
static u32 el_lock_entry(void)
{
    u32 f = cpu_save_cli();
#ifdef RDCV_WIN3
    if (!reserved_lock_depth && elapsed_epoch) {
        reserved_lock_start = el_tsc();
        el_merge_observe(reserved_lock_start);
        el_merge_begin(reserved_lock_start);
    }
    reserved_lock_depth++;
    if (!reservation_depth) el_unreserved();
#endif
    return f;
}

/* Any IF, InterruptDepth or lock state. */
u32 rdcv_lock_reserved(void)
{
    u32 result;
    rdcv_clock_entry_begin();
    result = el_lock_entry();
    rdcv_clock_entry_end();
    return result;
}

/* Same call stack and interrupt depth as the matching lock. IF clear. */
static void el_unlock_entry(u32 flags)
{
#ifdef RDCV_WIN3
    if (reserved_lock_depth && !--reserved_lock_depth && elapsed_epoch) {
        const RDCV_CLOCK_PROFILE *p = &elapsed_profile;
        u32 cap = p->SetLockUs < p->SetIfOffUs ? p->SetLockUs : p->SetIfOffUs;
        u32 hold = cap > p->BoundaryUs ? cap - p->BoundaryUs : 0;
        el_finished_span();
        (void)el_merge_end(reserved_lock_start, reservation_depth ? hold : EL_HALF, NULL, 0);
    }
#endif
    cpu_restore(flags);
}

/* Same IF, InterruptDepth and lock stack as the matching begin. */
void rdcv_unlock_reserved(u32 flags)
{
    rdcv_clock_entry_begin();
    el_unlock_entry(flags);
    rdcv_clock_entry_end();
}

/* Any context, including a lock held or an interrupt in progress. */
static int el_reservation_on_stack(u32 kind)
{
#ifdef RDCV_WIN3
    u32 f = cpu_save_cli(), i;
    int found = 0;
    for (i = 0; i < reservation_depth; i++)
        if (reservations[i].kind == kind) found = 1;
    cpu_restore(f);
    return found;
#else
    (void)kind;
    return 0;
#endif
}

/* Any context. Check the saved reservation stack. */
int rdcv_stop_reserved(void)
{
    return el_reservation_on_stack(RDCV_RESERVE_STOP);
}

/* Any context. The synchronous guard cannot leave a reservation on stack. */
int rdcv_sync_reserved(void)
{
    return el_reservation_on_stack(RDCV_RESERVE_SYNC);
}

/* Any context, including a lock held or an interrupt in progress. */
int rdcv_clock_closing(void)
{
#ifdef RDCV_WIN3
    u32 f = cpu_save_cli();
    int closing = elapsed_epoch && elapsed_limits.Status.State == RDCV_CLOCK_CLOSING;
    cpu_restore(f);
    return closing;
#else
    return 0;
#endif
}

/* Any context. Return the synchronous deadline's full lateness bound. */
int rdcv_clock_sync_deadline(u32 ms, u32 *limit_us)
{
#ifdef RDCV_WIN3
    u32 f = cpu_save_cli(), rem, base = elapsed_limits.SyncDeadlineBaseUs;
    int result = RDCV_ERR_CLOCK;
    if (limit_us && elapsed_epoch && base && ms < EL_HALF / 1000) {
        u32 slow = elapsed_limits.SlowRateNum[0];
        EL_WORDS margin = el_div(el_mul32(ms * 1000UL, elapsed_limits.FastRateNum[0] - slow),
                                 slow, &rem);
        if (!margin.hi && margin.lo < EL_HALF - base - (rem != 0)) {
            *limit_us = base + margin.lo + (rem != 0);
            result = RDCV_OK;
        }
    }
    cpu_restore(f);
    return result;
#else
    (void)ms;
    (void)limit_us;
    return RDCV_ERR_CLOCK;
#endif
}

/* Any IF, InterruptDepth or lock state. */
void rdcv_clock_entry_begin(void)
{
#ifdef RDCV_WIN3
    u32 f = cpu_save_cli();
    clock_entries++;
    cpu_restore(f);
#endif
}

/* Any IF, InterruptDepth or lock state. Claim under saved flags. */
void rdcv_clock_entry_end(void)
{
#ifdef RDCV_WIN3
    u32 f = cpu_save_cli(), generation = 0, reason = 0;
    void (*request)(u32 generation, u32 reason) = NULL;
    if (clock_entries && !--clock_entries && handoff_owed && !handoff_claimed) {
        handoff_owed = 0;
        handoff_claimed = 1;
        generation = clock_generation;
        reason = elapsed_limits.HandoffReason;
        request = rdcv_host->stop_request;
    }
    cpu_restore(f);
    if (request) request(generation, reason);
#endif
}

/* Heartbeat callback, any IF, InterruptDepth or lock state. The existing
   origin must still fit before it can be replaced by this callout. */
void rdcv_clock_callout(void)
{
#ifdef RDCV_WIN3
    RDCV_ELAPSED stamp;
    u32 f;
    rdcv_clock_entry_begin();
    if (rdcv_clock_stamp(&stamp) == RDCV_OK &&
        elapsed_profile.WitnessSource == RDCV_SOURCE_TSC) {
        EL_WORDS lo, hi;
        f = cpu_save_cli();
        if (elapsed_limits.Status.State != RDCV_CLOCK_CLOSING &&
            el_pair_position(el_words(stamp.ClockFine[0], stamp.ClockFine[1]), &lo, &hi))
            elapsed_callout = lo;
        cpu_restore(f);
    }
    rdcv_clock_entry_end();
#endif
}

/* Any IF, InterruptDepth or lock state. */
void rdcv_clock_fault(u32 reason)
{
#ifdef RDCV_WIN3
    u32 f;
    rdcv_clock_entry_begin();
    f = cpu_save_cli();
    if (reason == RDCV_CLOCK_UNRESERVED) el_unreserved();
    else el_fault(reason);
    cpu_restore(f);
    rdcv_clock_entry_end();
#else
    (void)reason;
#endif
}

/* IF-enabled control without a contract lock. */
int rdcv_clock_normal_close(u32 reason)
{
#ifdef RDCV_WIN3
    u32 f = cpu_save_cli();
    int result = RDCV_ERR_STATE;
    if ((f & 0x200) && elapsed_epoch && clock_generation &&
        !reserved_lock_depth && !*elapsed_profile.InterruptDepth) {
        if (elapsed_limits.Status.State != RDCV_CLOCK_CLOSING) {
            handoff_claimed = 1;
            el_fault(0);
            elapsed_limits.Status.Reason = elapsed_limits.HandoffReason = reason;
        }
        result = RDCV_OK;
    }
    cpu_restore(f);
    return result;
#else
    (void)reason;
    return RDCV_ERR_STATE;
#endif
}

/* Any context, including IF clear, inside the lifetime of the stamp. */
int rdcv_clock_deadline(const RDCV_ELAPSED *stamp, u32 ms, u32 due[2])
{
#ifdef RDCV_WIN3
    u32 f = cpu_save_cli();
    int result = RDCV_ERR_CLOCK;
    if (elapsed_epoch && elapsed_profile.WitnessSource == RDCV_SOURCE_TSC && stamp && due) {
        EL_WORDS ticks = el_mul32(ms, elapsed_limits.FastRateNum[0]);
        EL_WORDS margin = el_stall_ticks(2 * elapsed_profile.TscReadUs, elapsed_limits.FastRateNum[0]);
        EL_WORDS before = el_words(stamp->ClockFine[0], stamp->ClockFine[1]);
        EL_WORDS advance = el_add(ticks, margin);
        if (!elapsed_ms_before(advance, ticks) && advance.hi < EL_HALF) {
            ticks = el_add(before, advance);
            due[0] = ticks.lo;
            due[1] = ticks.hi;
            result = RDCV_OK;
        }
    }
    cpu_restore(f);
    return result;
#else
    (void)stamp;
    (void)ms;
    (void)due;
    return RDCV_ERR_CLOCK;
#endif
}

/* Serialized arm, before any controller access; preserves the caller's IF. */
void rdcv_contain_new_generation(void)
{
    u32 f = cpu_save_cli();
    if (!++contain_generation) ++contain_generation;
    contain_verified = contain_unverified = contain_gone = contain_count = 0;
#ifdef RDCV_WIN3
    if (elapsed_epoch) {
        u32 i;
        clock_generation = contain_generation;
        handoff_owed = handoff_claimed = 0;
        contain_count = elapsed_profile.InventoryCount;
        for (i = 0; i < contain_count; i++)
            contain_address[i] = elapsed_profile.Inventory[i].PciAddress;
    }
#endif
    cpu_restore(f);
}

/* Any IF, InterruptDepth or lock state. */
u32 rdcv_contain_generation(void)
{
    u32 f = cpu_save_cli(), generation = contain_generation;
    cpu_restore(f);
    return generation;
}

/* Any IF, InterruptDepth or lock state. PCI mechanism #1 and type-0
   Command semantics are as in record 0035 section 3.5 and record 0115
   section 7.3. Restore CF8 before allowing a nested fence. */
int rdcv_contain(u32 generation, u32 *unverified)
{
    u32 i, f, mask;
    int result = RDCV_ERR_STATE;
    for (i = 0; i < RDCV_DEFER_SLOTS; i++) {
        f = cpu_save_cli();
        if (!generation || generation != contain_generation) {
            cpu_restore(f);
            return RDCV_ERR_STATE;
        }
        if (i >= contain_count) {
            cpu_restore(f);
            break;
        }
        mask = 1UL << i;
        if (!((contain_verified | contain_gone) & mask)) {
            u32 save = inl(0xCF8);
            u16 command;
            outl(0xCF8, 0x80000004UL | (contain_address[i] << 8));
            command = inw(0xCFC);
            contain_unverified &= ~mask;
            if (command == 0xFFFFU) contain_gone |= mask;
            else {
                outw(0xCFC, (u16)(command & ~4U));
                command = inw(0xCFC);
                if (command & 4U) contain_unverified |= mask;
                else contain_verified |= mask;
            }
            outl(0xCF8, save);
        }
        cpu_restore(f);
    }
    f = cpu_save_cli();
    if (generation == contain_generation) {
        if (unverified) *unverified = contain_unverified;
        result = contain_unverified ? RDCV_ERR_FENCE : RDCV_OK;
    }
    cpu_restore(f);
    return result;
}

/* Any IF, InterruptDepth or lock state; saved flags cover all marks. */
int rdcv_contain_status(u32 generation, u32 *verified, u32 *unverified)
{
    u32 f = cpu_save_cli();
    int result = RDCV_ERR_STATE;
    if (generation && generation == contain_generation) {
        if (verified) *verified = contain_verified;
        if (unverified) *unverified = contain_unverified;
        result = RDCV_OK;
    }
    cpu_restore(f);
    return result;
}
