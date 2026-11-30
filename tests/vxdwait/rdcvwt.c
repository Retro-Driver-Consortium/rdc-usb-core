/* rdcvwt.c - the test VxD of the VxD helpers' waits and stalls (design record
   0035, section 13, questions 1218 to 1221; roadmap task 8.5).

   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

   Test code, written new: no image of a release is built from it. A host of
   hostlib/vxd with no core and no controller: it prepares the helpers at
   Device_Init and arms them at Init_Complete, and its work body, run once on the
   work stack by the helpers' pump, reads rdcv_sleep, rdcv_wait and rdcv_udelay
   against a second clock it reads itself, the processor's time-stamp counter, its
   rate taken against the CMOS clock's seconds (question 1220). Every line it
   writes goes to port E9h through the helpers' log and begins "RDCVWT ";
   tests/vxdwait/verdict.py reads them and gives the verdict.

   Built three times by scripts/build-vxdwait.ps1: RDCVWT.386 with the clock the
   helpers choose (VTD from VMM 3.0Ah on, Get_System_Time below it); with
   RDCVWT_SYSTIME, RDCVWS.386, which takes Get_System_Time on every system, so that
   Windows 3.1 is read on each clock; and with RDCVWT_NOTSC, RDCVWN.386, which
   drops the helpers' time-stamp counter once they are armed (rdcv_tsc_drop), so
   that Windows 3.0 is read as a processor without one runs it, the stalls of port
   80h reads at the rate taken (question 1302), while the test still times each
   trial by the counter itself.

   One trial: interrupts held off by the helpers' lock for HOLD_MS, made of port
   80h reads and timed by the counter; inside the hold, Get_System_Time read at its
   start and at its end, VTD's count read at each pass (from VMM 3.0Ah on) with its
   forward steps, its steps back and its standing reads counted, and VPICD's status
   of IRQ 0 read at its start and at its end; then the wait or stall begun inside
   the hold, the lock still held ("in"), or at once after it ("after"), its length
   read by the counter around the call; and once interrupts are on again, VPICD's
   status and Get_System_Time read once more. */
#include <stdarg.h>
#include "rdcvlib.h"
#include "rdcvcpu.h"

#ifdef RDCVWT_SYSTIME
#define IMAGE           "RDCVWS"
#elif defined(RDCVWT_NOTSC)
#define IMAGE           "RDCVWN"
#else
#define IMAGE           "RDCVWT"
#endif

#define HOLD_MS         120     /* over two periods of the timer at its slowest, 54.9 ms */
#define CAL_SECONDS     10      /* the counter's rate: ten of the CMOS clock's seconds */
#define TRIALS          20      /* of each length, each way */
#define IRQON_READS     1000    /* VPICD's status read with interrupts on */
#define RTC_BOUND       50000000UL      /* reads of the CMOS clock allowed for one second */
#define STAT_PHYS_REQ   0x40UL  /* VPICD_Stat_Phys_Req */
#define STACK_DWORDS    4096

/* ---- the time-stamp counter: RDTSC, its low and high dwords ---- */
typedef struct {
    u32 lo, hi;
} TSC;
void tsc_get(TSC *t);
#pragma aux tsc_get = 0x0f 0x31 "mov [ebx],eax" "mov [ebx+4],edx" parm [ebx] modify exact [eax edx];
u32 tsc_lo(void);
#pragma aux tsc_lo = 0x0f 0x31 value [eax] modify exact [eax edx];

/* ---- the log: "RDCVWT " lines, and the helpers' own lines through logf ---- */
static char line[256];

static char *put_num(char *p, char *end, u32 v, u32 base, int neg, int width, char pad)
{
    char tmp[12];
    int n = 0;
    do {
        tmp[n++] = "0123456789abcdef"[v % base];
        v /= base;
    } while (v != 0);
    if (neg) tmp[n++] = '-';
    while (width-- > n && p < end) *p++ = pad;
    while (n > 0 && p < end) *p++ = tmp[--n];
    return p;
}

/* %u %d %x %s %c and %%, with a 0 flag and a width */
static void vfmt(const char *f, va_list ap)
{
    char *p = line, *end = line + sizeof(line) - 1;
    const char *s;
    int width;
    char pad;
    s32 d;
    while (*f && p < end) {
        if (*f != '%') {
            *p++ = *f++;
            continue;
        }
        f++;
        pad = ' ';
        width = 0;
        if (*f == '0') {
            pad = '0';
            f++;
        }
        while (*f >= '0' && *f <= '9') width = width * 10 + (*f++ - '0');
        switch (*f) {
        case 'u':
            p = put_num(p, end, va_arg(ap, u32), 10, 0, width, pad);
            break;
        case 'd':
            d = va_arg(ap, s32);
            p = put_num(p, end, d < 0 ? (u32)-d : (u32)d, 10, d < 0, width, pad);
            break;
        case 'x':
            p = put_num(p, end, va_arg(ap, u32), 16, 0, width, pad);
            break;
        case 's':
            for (s = va_arg(ap, const char *); *s && p < end; s++) *p++ = *s;
            break;
        case 'c':
            *p++ = (char)va_arg(ap, int);
            break;
        case '%':
            *p++ = '%';
            break;
        default:
            if (*f == 0) f--;
            break;
        }
        f++;
    }
    *p = 0;
}

static void vwt_logf(u32 level, const char *fmt, ...)
{
    va_list ap;
    (void)level;
    va_start(ap, fmt);
    vfmt(fmt, ap);
    va_end(ap);
    rdcv_log(line);
}

static void say(const char *fmt, ...)
{
    va_list ap;
    rdcv_log("RDCVWT ");
    va_start(ap, fmt);
    vfmt(fmt, ap);
    va_end(ap);
    rdcv_log(line);
}

/* ---- the host's table ---- */
static u32 work_stack[STACK_DWORDS];
static void work_body(void);

static void nothing(void)
{
}

static int keep_none(u32 bus, u32 dev, u32 fn)
{
    (void)bus;
    (void)dev;
    (void)fn;
    return 0;
}

static const RDCV_HOST host = {
    work_body, nothing, NULL, NULL, NULL, keep_none, vwt_logf,
    work_stack, STACK_DWORDS,
    10, 100, 2,                 /* the period, the pass, the budget (ms) */
    16384,                      /* the heap's part */
    { 16, 8, 0, 0 },            /* the pool's ladder: no controller is served */
    0xFFFFFUL, RDCV_CLOCK_AUTO, 0, 0
};

static u32 vmm;                 /* Get_VMM_Version */
static int prep_rc = 1, arm_rc = 1;
static u32 tpm, tpus;           /* the counter's ticks a millisecond; a microsecond, rounded up */
static u32 trials, fails;

static const char *clock_name(void)
{
    return rdcv_clock_kind() == RDCV_CLK_SYSTIME ? "systime" : "vtd";
}

/* ---- the CMOS clock's seconds (registers 0 and 0Ah, ports 70h and 71h) ---- */
static u8 cmos(u8 reg)
{
    outb(0x70, reg);
    return inb(0x71);
}

static u8 rtc_second(void)
{
    u32 n;
    for (n = 0; n < 100000UL && (cmos(0x0A) & 0x80); n++) ;
    return cmos(0x00);
}

/* the next change of the seconds; 0 when none came within the bound */
static int rtc_edge(void)
{
    u8 s = rtc_second();
    u32 n;
    for (n = 0; n < RTC_BOUND; n++)
        if (rtc_second() != s) return 1;
    return 0;
}

/* hi:lo over d, d below 65536 and the quotient below 2^32 (hi < d): long division
   by 16-bit digits, so that no 64-bit division is asked of the compiler */
static u32 div64(u32 hi, u32 lo, u32 d)
{
    u32 r, a, q1, q0;
    if (hi >= d) return 0;
    a = (hi << 16) | (lo >> 16);
    q1 = a / d;
    r = a % d;
    a = (r << 16) | (lo & 0xFFFFUL);
    q0 = a / d;
    return (q1 << 16) | q0;
}

/* The counter's rate: the ticks between one change of the CMOS clock's seconds and
   the tenth after it, Get_System_Time read beside them. */
static int calibrate(void)
{
    TSC a, b;
    u32 g0, g1, hi, lo, i;
    if (!rtc_edge()) return 0;
    tsc_get(&a);
    g0 = vmm_system_time();
    for (i = 0; i < CAL_SECONDS; i++)
        if (!rtc_edge()) return 0;
    tsc_get(&b);
    g1 = vmm_system_time();
    lo = b.lo - a.lo;
    hi = b.hi - a.hi - (b.lo < a.lo ? 1 : 0);
    tpm = div64(hi, lo, CAL_SECONDS * 1000UL);
    tpus = (tpm + 999) / 1000;
    say("cal secs=%u t0h=%x t0l=%x t1h=%x t1l=%x g0=%u g1=%u tpm=%u tpus=%u\n", CAL_SECONDS, a.hi, a.lo, b.hi,
        b.lo, g0, g1, tpm, tpus);
    return tpm != 0;
}

static u32 irq0_req(void)
{
    return (vpicd_irq_status(0) & STAT_PHYS_REQ) != 0;
}

/* ---- the trials ---- */
enum { K_SLEEP, K_WAIT, K_UDELAY };
static const struct {
    const char *name;
    u32 kind;
    u32 len;                    /* ms for a sleep and a wait, us for a stall */
} kinds[] = {
    { "sleep", K_SLEEP, 1 }, { "sleep", K_SLEEP, 5 }, { "sleep", K_SLEEP, 20 }, { "wait", K_WAIT, 5 },
    { "udelay", K_UDELAY, 1000 }, { "udelay", K_UDELAY, 3000 }, { "udelay", K_UDELAY, 5000 }
};

static RDCV_EVENT never;        /* a wait's event, never set */

static u32 run_one(u32 k)
{
    u32 r = 0;
    switch (kinds[k].kind) {
    case K_SLEEP:
        rdcv_sleep(kinds[k].len);
        break;
    case K_WAIT:
        rdcv_event_init(&never);
        r = (u32)rdcv_wait(&never, kinds[k].len);
        break;
    default:
        rdcv_udelay(kinds[k].len);
        break;
    }
    return r;
}

static void trial(u32 i, u32 k, int in)
{
    u32 f, g0, g1, g2, s0, s1, s2, t0, ta, tb, hold, need, dur, len, r;
    u32 first = 0, last = 0, now, d, vr = 0, vb = 0, vs = 0, vf = 0;
    int has_vtd = vmm >= 0x030A;
    f = rdcv_lock();
    s0 = irq0_req();
    g0 = vmm_system_time();
    if (has_vtd) first = last = vtd_real_time();
    t0 = tsc_lo();
    do {
        inb(0x80);
        if (has_vtd) {
            now = vtd_real_time();
            d = now - last;
            if ((s32)d > 0) vf += d;
            else if (d == 0) vs++;
            else vb++;
            last = now;
            vr++;
        }
        hold = tsc_lo() - t0;
    } while (hold < HOLD_MS * tpm);
    g1 = vmm_system_time();
    s1 = irq0_req();
    if (in) {
        ta = tsc_lo();
        r = run_one(k);
        tb = tsc_lo();
        rdcv_unlock(f);
        f = cpu_save_cli();
        s2 = irq0_req();
        g2 = vmm_system_time();
        cpu_restore(f);
    } else {
        rdcv_unlock(f);
        f = cpu_save_cli();
        s2 = irq0_req();
        g2 = vmm_system_time();
        cpu_restore(f);
        ta = tsc_lo();
        r = run_one(k);
        tb = tsc_lo();
    }
    len = kinds[k].kind == K_UDELAY ? kinds[k].len : kinds[k].len * 1000UL;
    dur = tb - ta;
    need = len * tpus;
    trials++;
    if (dur < need || r != 0) fails++;
    say("trial i=%u kind=%s len=%u var=%s ticks=%u need=%u ok=%u r=%u hold=%u g0=%u g1=%u g2=%u s0=%u s1=%u "
        "s2=%u vr=%u vb=%u vs=%u vf=%u vn=%d\n", i, kinds[k].name, len, in ? "in" : "after", dur, need,
        dur >= need && r == 0, r, hold, g0, g1, g2, s0, s1, s2, vr, vb, vs, vf, (s32)(last - first));
}

/* ---- the probes: how each clock moves once interrupts are on again ----

   One probe: from VMM 3.0Ah on, after a hold of HOLD_MS with interrupts off (or
   with none, its control), PROBE_MS of reads with interrupts on, each of VTD's
   count, Get_System_Time and the counter. VTD's count is set against the counter's
   time in counts (its ticks a count taken as tpm / 1,193, a fiftieth of a per cent
   from the true rate, far below the steps looked for): the largest step of the
   count beyond the counter's time between two reads (jmax, its time from the
   probe's start jat in us and the step itself jv), the count's lead over the
   counter's time since the probe's start at most and least (amax, amin) and at its
   end (aend), and its steps back (vb). Get_System_Time: each change's step set
   against the counter's time since the change before it, the largest excess in us
   (gxmax, its step gs; the first change not judged), and its lead at the end (gend,
   us). A count catching up on time it lost shows as a positive lead; a count
   stepping ahead and back as a large jmax with a step back. */
#define PROBE_MS        200
#define PROBES          4

static void probe(u32 i, int hold)
{
    u32 f, t0, tl, tn, v0 = 0, vl = 0, vn = 0, g0, gl, gn, gt = 0, tpc = tpm / 1193, reads = 0, vb = 0, jat = 0, gs = 0;
    s32 dv, ex, cum = 0, jmax = 0, jv = 0, amax = 0, amin = 0, gx, gxmax = 0;
    int has_vtd = vmm >= 0x030A, gfirst = 1;
    if (hold) {
        f = rdcv_lock();
        t0 = tsc_lo();
        do inb(0x80);
        while (tsc_lo() - t0 < HOLD_MS * tpm);
        rdcv_unlock(f);
    }
    if (has_vtd) v0 = vl = vtd_real_time();
    g0 = gl = vmm_system_time();
    t0 = tl = tsc_lo();
    do {
        if (has_vtd) vn = vtd_real_time();
        gn = vmm_system_time();
        tn = tsc_lo();
        reads++;
        if (has_vtd) {
            dv = (s32)(vn - vl);
            if (dv < 0) vb++;
            ex = dv - (s32)((tn - tl) / tpc);
            if (ex > jmax) {
                jmax = ex;
                jat = (tn - t0) / tpus;
                jv = dv;
            }
            cum = (s32)(vn - v0) - (s32)((tn - t0) / tpc);
            if (cum > amax) amax = cum;
            if (cum < amin) amin = cum;
            vl = vn;
        }
        if (gn != gl) {
            if (!gfirst) {
                gx = (s32)((gn - gl) * 1000UL) - (s32)((tn - gt) / tpus);
                if (gx > gxmax) {
                    gxmax = gx;
                    gs = gn - gl;
                }
            }
            gfirst = 0;
            gt = tn;
            gl = gn;
        }
        tl = tn;
    } while (tn - t0 < PROBE_MS * tpm);
    say("probe i=%u hold=%u reads=%u vb=%u jmax=%d jat=%u jv=%d amax=%d amin=%d aend=%d gxmax=%d gs=%u gend=%d\n", i,
        hold, reads, vb, jmax, jat, jv, amax, amin, cum, gxmax, gs,
        (s32)((gn - g0) * 1000UL) - (s32)((tn - t0) / tpus));
}

static void work_body(void)
{
    u32 i, k, set = 0, f;
    rdcv_pass_begin();
    say("run clock=%s\n", clock_name());
    if (!calibrate()) {
        say("fail what=calibration\n");
        say("end trials=0 fails=1\n");
        rdcv_work_end();
    }
    for (i = 0; i < IRQON_READS; i++) {
        f = cpu_save_cli();
        if (irq0_req()) set++;
        cpu_restore(f);
        inb(0x80);
    }
    say("irqon reads=%u set=%u\n", IRQON_READS, set);
    for (i = 0; i < PROBES; i++) {
        probe(i, 1);
        probe(i, 0);
    }
    for (i = 0; i < TRIALS; i++)
        for (k = 0; k < ARRAY_SIZE(kinds); k++) {
            trial(i, k, 1);
            trial(i, k, 0);
        }
    rdcv_pass_end();
    rdcv_figures("end");
    say("end trials=%u fails=%u\n", trials, fails);
    rdcv_work_end();
}

/* ---- the control entry (rdcvwent.asm): 1 fails the message ---- */
u32 __cdecl vwt_control(u32 msg, u32 vm)
{
    (void)vm;
    switch (msg) {
    case 1:                     /* Device_Init */
        rdcv_init(&host);
        vmm = vmm_version();
        say("begin image=%s vmm=%04x hold=%u trials=%u\n", IMAGE, vmm, HOLD_MS, TRIALS);
        prep_rc = rdcv_prepare();
        say("prepare rc=%d clock=%s\n", prep_rc, clock_name());
        if (prep_rc != RDCV_OK) say("end trials=0 fails=1\n");
        break;
    case 2:                     /* Init_Complete */
        if (prep_rc != RDCV_OK) break;
#ifdef RDCVWT_SYSTIME
        rdcv_clock_init(RDCV_CLK_SYSTIME);
        say("clock forced=systime\n");
        if (!rdcv_clock_check()) {
            say("end trials=0 fails=1\n");
            break;
        }
#endif
        arm_rc = rdcv_arm();
        say("arm rc=%d clock=%s\n", arm_rc, clock_name());
        if (arm_rc != RDCV_OK) say("end trials=0 fails=1\n");
#ifdef RDCVWT_NOTSC
        rdcv_tsc_drop();
        say("drop counter=%u\n", rdcv_tsc_per_ms());
#endif
        break;
    case 5:                     /* System_Exit */
        if (arm_rc == RDCV_OK) say("stop rc=%d\n", rdcv_stop());
        break;
    }
    return 0;
}
