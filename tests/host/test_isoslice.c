/*
 * test_isoslice.c - the shared layer's pure part of the isochronous slice,
 * src/common/rdcuiso.c, on the build host (design record 0063, sections
 * 4.1, 4.4, 7 and 8): the frame axis's five rules and the placement of a
 * transfer's packets, each at its edges, at full and high speed, across
 * the 32-bit wrap; and a long run of readings against a model of true
 * time. No host, no controller: the unit calls nothing.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include "rdcuiso.h"

static int Failures;
static int Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { Failures++; printf("FAIL [%s] %s (line %d)\n", Case, what, __LINE__); } } while (0)

/* b is not before a: b - a below 2^31 */
static int NotBack(ULONG a, ULONG b)
{
    return (b - a) < 0x80000000UL;
}

/* ---- The axis ------------------------------------------------------- */

static void CaseAxisStart(void)
{
    RDCU_ISO_AXIS a;

    Case = "the axis: the first reading and the delta";
    RdcuIsoAxisInit(&a);
    CHECK(a.Frame == 0 && a.Running == 0, "init: frame 0, not running");
    CHECK(RdcuIsoAxisRead(&a, 5, 0x7FF, 1000) == 5, "rule 4: the first reading takes the counter's bits");
    CHECK(RdcuIsoAxisRead(&a, 5, 0x7FF, 1000) == 5, "rule 2: no frame passed, the same answer");
    CHECK(RdcuIsoAxisRead(&a, 7, 0x7FF, 1002) == 7, "rule 2: the delta");
    CHECK(RdcuIsoAxisRead(&a, 0x7FE, 0x7FF, 1500) == 0x7FE, "rule 2: 1,015 frames, under half a lap");
    CHECK(RdcuIsoAxisRead(&a, 0x001, 0x7FF, 1503) == 0x801, "rule 2: the counter's wrap carried");
    CHECK((a.Frame & 0x7FF) == 1, "rule 2: the low bits are the counter's");
    CHECK(RdcuIsoAxisRead(&a, 0xF801, 0x7FF, 1503) == 0x801, "bits above the mask ignored");
}

static void CaseAxisIdle(void)
{
    RDCU_ISO_AXIS a;
    ULONG f;

    Case = "the axis: no reading, then running again";
    RdcuIsoAxisInit(&a);
    (void)RdcuIsoAxisRead(&a, 100, 0x7FF, 0);
    CHECK(RdcuIsoAxisIdle(&a) == 101, "rule 3: one more");
    CHECK(RdcuIsoAxisIdle(&a) == 102, "rule 3: one more again");
    CHECK(a.Running == 0, "rule 3: not running");
    /* the counter restarted at 0 (a reset): forward to the next value whose
       low bits are 3, never back */
    f = RdcuIsoAxisRead(&a, 3, 0x7FF, 50000);
    CHECK(f == 0x803, "rule 4: forward to the next congruent value");
    CHECK((f & 0x7FF) == 3 && NotBack(102, f), "rule 4: congruent, not back");
    /* the next reading at once runs by the delta, not by the clock */
    CHECK(RdcuIsoAxisRead(&a, 4, 0x7FF, 50001) == 0x804, "rule 2 after rule 4");
    /* idle, then the counter at the same bits as the last answer: no move */
    RdcuIsoAxisInit(&a);
    (void)RdcuIsoAxisRead(&a, 10, 0x7FF, 0);
    f = RdcuIsoAxisIdle(&a);
    CHECK(f == 11, "idle from 10");
    CHECK(RdcuIsoAxisRead(&a, 11, 0x7FF, 9) == 11, "rule 4: already congruent, the same");
    /* idle, then a counter whose bits are one below the last answer's: a
       whole lap less one forward, never back */
    RdcuIsoAxisInit(&a);
    (void)RdcuIsoAxisRead(&a, 10, 0x7FF, 0);
    (void)RdcuIsoAxisIdle(&a);
    CHECK(RdcuIsoAxisRead(&a, 10, 0x7FF, 5) == 11 + 0x7FF, "rule 4: at most a lap forward");
}

static void CaseAxisLap(void)
{
    RDCU_ISO_AXIS a;
    ULONG f;

    Case = "the axis: the lap's guard";
    /* 1,023 ms later by the clock and the counter 1,023 on: the delta */
    RdcuIsoAxisInit(&a);
    (void)RdcuIsoAxisRead(&a, 0, 0x7FF, 0);
    CHECK(RdcuIsoAxisRead(&a, 1023, 0x7FF, 1023) == 1023, "under half a lap: the delta");
    /* exactly half a lap: the clock, the counter agreeing */
    RdcuIsoAxisInit(&a);
    (void)RdcuIsoAxisRead(&a, 0, 0x7FF, 0);
    CHECK(RdcuIsoAxisRead(&a, 1024, 0x7FF, 1024) == 1024, "half a lap: the clock and the counter agree");
    /* 3,000 ms later: the delta alone would give 952 (a lap lost) */
    RdcuIsoAxisInit(&a);
    (void)RdcuIsoAxisRead(&a, 0, 0x7FF, 0);
    f = RdcuIsoAxisRead(&a, 3000 & 0x7FF, 0x7FF, 3000);
    CHECK(f == 3000, "rule 5: the lap kept");
    /* the clock 3 ms ahead of the counter: the counter's bits kept */
    RdcuIsoAxisInit(&a);
    (void)RdcuIsoAxisRead(&a, 0, 0x7FF, 0);
    f = RdcuIsoAxisRead(&a, 4997 & 0x7FF, 0x7FF, 5000);
    CHECK(f == 4997, "rule 5: the nearest congruent value, behind the clock");
    /* the clock 3 ms behind: ahead of it */
    RdcuIsoAxisInit(&a);
    (void)RdcuIsoAxisRead(&a, 0, 0x7FF, 0);
    f = RdcuIsoAxisRead(&a, 5003 & 0x7FF, 0x7FF, 5000);
    CHECK(f == 5003, "rule 5: the nearest congruent value, ahead of the clock");
    /* half a lap's clock and the counter exactly half a lap apart from it:
       the tie goes forward */
    RdcuIsoAxisInit(&a);
    (void)RdcuIsoAxisRead(&a, 0, 0x7FF, 0);
    f = RdcuIsoAxisRead(&a, (1024 + 1024) & 0x7FF, 0x7FF, 1024);
    CHECK(f == 2048, "rule 5: a tie goes forward");
    /* half a lap's clock and the counter just under half a lap behind it:
       back, but still forward of the last answer */
    RdcuIsoAxisInit(&a);
    (void)RdcuIsoAxisRead(&a, 0, 0x7FF, 0);
    f = RdcuIsoAxisRead(&a, 1, 0x7FF, 1024);
    CHECK(f == 1 && NotBack(0, f) && f != 0, "rule 5: the smallest move still forward");
    /* a clock 2^31 ms on: taken as 2^30, never back */
    RdcuIsoAxisInit(&a);
    (void)RdcuIsoAxisRead(&a, 0, 0x7FF, 0);
    f = RdcuIsoAxisRead(&a, 0, 0x7FF, 0x80000000UL);
    CHECK(f == 0x40000000UL, "rule 5: 2^30 at most");
    /* OHCI's 16-bit counter: its lap is 65,536 frames */
    RdcuIsoAxisInit(&a);
    (void)RdcuIsoAxisRead(&a, 0xFFF0, 0xFFFF, 0);
    CHECK(RdcuIsoAxisRead(&a, 0x0010, 0xFFFF, 32) == 0x10010UL, "16 bits: the wrap carried");
    CHECK(RdcuIsoAxisRead(&a, 0x0010 + 40000, 0xFFFF, 32 + 40000) == 0x10010UL + 40000, "16 bits: the clock");
}

static void CaseAxisWrap(void)
{
    RDCU_ISO_AXIS a;

    Case = "the axis: the 32-bit wrap";
    RdcuIsoAxisInit(&a);
    a.Frame = 0xFFFFFFF0UL;     /* as if it had run that long */
    a.Raw = 0x7F0;
    a.Ms = 0;
    a.Running = 1;
    CHECK(RdcuIsoAxisRead(&a, 0x005, 0x7FF, 21) == 5, "the frame wraps to 5");
    CHECK(RdcuIsoAxisIdle(&a) == 6, "and counts on");
    a.Frame = 0xFFFFFFFFUL;
    CHECK(RdcuIsoAxisIdle(&a) == 0, "rule 3 across the wrap");
}

/* A long run: true time advances by random steps; the controller's counter
   runs or stops; the axis is read at random gaps, some above a lap. While
   the counter runs the answer is the true frame plus one constant set at
   the last restart; every answer is not before the one before. */
static ULONG Rnd = 12345;

static ULONG Next(void)
{
    Rnd = Rnd * 1103515245UL + 12345UL;
    return (Rnd >> 8) & 0xFFFFFF;
}

static void CaseAxisRun(void)
{
    RDCU_ISO_AXIS a;
    ULONG truth = 7;        /* the controller's frame */
    ULONG ms = 900;         /* the host's clock */
    ULONG last;
    ULONG f;
    ULONG off = 0;
    int running = 1;
    int haveOff = 0;
    int i;
    int bad = 0;
    int backs = 0;
    int bits = 0;

    Case = "the axis: a long run against true time";
    RdcuIsoAxisInit(&a);
    last = RdcuIsoAxisRead(&a, truth, 0x7FF, ms);
    off = last - truth;
    haveOff = 1;
    for (i = 0; i < 200000; i++) {
        ULONG r = Next();
        ULONG step = (r % 64 == 0) ? 1000 + (r % 6000) : (r % 300);

        truth += running ? step : 0;
        ms += step;
        if (r % 97 == 0) {
            running = !running;
            if (running) {
                truth = r % 2048;   /* a restart sets the counter anew */
                haveOff = 0;
            }
        }
        if (running) {
            f = RdcuIsoAxisRead(&a, truth, 0x7FF, ms);
            if (((f ^ truth) & 0x7FF) != 0) {
                bits++;
            }
            if (!haveOff) {
                off = f - truth;
                haveOff = 1;
            } else if (f - truth != off) {
                bad++;
            }
        } else {
            f = RdcuIsoAxisIdle(&a);
        }
        if (!NotBack(last, f) || f == last - 1) {
            backs++;
        }
        last = f;
    }
    CHECK(backs == 0, "never back");
    CHECK(bits == 0, "the low bits are the counter's while it runs");
    CHECK(bad == 0, "the true frame plus one constant while it runs");
}

/* ---- The placement -------------------------------------------------- */

static RDCU_ISO_ASK Ask(ULONG policy, ULONG start, ULONG count, ULONG interval, ULONG now)
{
    RDCU_ISO_ASK k;

    k.Policy = policy;
    k.StartFrame = start;
    k.Count = count;
    k.Interval = interval;
    k.Now = now;
    k.NowUf = 0;
    k.Lead = 2;
    k.Restart = 8;
    k.Ahead = 900;
    k.Behind = 1024;
    k.Span = 900;
    k.Started = 0;
    k.NextFrame = 0;
    k.NextUf = 0;
    return k;
}

static void CaseAsap(void)
{
    RDCU_ISO_ASK k;
    RDCU_ISO_PLAN p;

    Case = "ASAP";
    k = Ask(RDCU_ISOP_ASAP, 0, 10, 8, 1000);
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK, "a first transfer");
    CHECK(p.Frame == 1008 && p.Uf == 0 && p.Late == 0 && p.Restarted == 0, "at now + the restart lead");
    CHECK(p.NextFrame == 1018 && p.NextUf == 0, "the next position after ten frames");
    /* the stream continues */
    k.Started = 1;
    k.NextFrame = 1018;
    k.NextUf = 0;
    k.Now = 1010;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Frame == 1018 && p.Restarted == 0, "continues with no gap");
    /* the next position exactly at now + Lead: still continues */
    k.Now = 1016;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Frame == 1018 && p.Restarted == 0, "at the lead: continues");
    /* one frame later: ran dry, restarts, noted */
    k.Now = 1017;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Frame == 1025 && p.Uf == 0 && p.Restarted == 1,
          "ran dry: restarted late");
    /* the queue reaching the span */
    k = Ask(RDCU_ISOP_ASAP, 0, 10, 8, 1000);
    k.Started = 1;
    k.NextFrame = 1891;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.NextFrame == 1901, "the last packet at now + 900");
    k.NextFrame = 1892;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_BUSY, "one frame more: busy");
    k.Span = 0;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK, "span 0: no bound");
    /* high speed: a microframe interval continues inside a frame */
    k = Ask(RDCU_ISOP_ASAP, 0, 12, 1, 500);
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Frame == 508 && p.Uf == 0, "high speed, first");
    CHECK(p.NextFrame == 509 && p.NextUf == 4, "twelve microframes: next at frame + 1, microframe 4");
    k.Started = 1;
    k.NextFrame = p.NextFrame;
    k.NextUf = p.NextUf;
    k.Now = 505;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Frame == 509 && p.Uf == 4, "continues at microframe 4");
    CHECK(p.NextFrame == 511 && p.NextUf == 0, "and ends at a frame's start");
}

static void CaseAtFrame(void)
{
    RDCU_ISO_ASK k;
    RDCU_ISO_PLAN p;
    ULONG f, u;

    Case = "at a frame";
    k = Ask(RDCU_ISOP_AT_FRAME, 1100, 10, 8, 1000);
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Frame == 1100 && p.Uf == 0 && p.Late == 0,
          "in its frame");
    CHECK(p.NextFrame == 1110, "the next position");
    /* the window */
    k.StartFrame = 1900;
    k.Span = 0;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK, "now + Ahead taken");
    k.StartFrame = 1901;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_FRAME, "now + Ahead + 1 refused");
    k.StartFrame = 1000 - 1024;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_FRAME, "now - Behind, all late: refused");
    k = Ask(RDCU_ISOP_AT_FRAME, 1000 - 1024, 2000, 1, 1000);
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_FRAME, "now - Behind with packets late and the span passed");
    k = Ask(RDCU_ISOP_AT_FRAME, 1000 - 1024, 1100 * 8, 1, 1000);
    k.Span = 0;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_PARAM, "a count above 4,096");
    k = Ask(RDCU_ISOP_AT_FRAME, 1000 - 1024, 1100, 8, 1000);
    k.Span = 0;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Late == 1026, "now - Behind taken, 1,026 packets late");
    k.StartFrame = 1000 - 1025;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_FRAME, "now - Behind - 1 refused");
    /* the span on the last packet */
    k = Ask(RDCU_ISOP_AT_FRAME, 1800, 101, 8, 1000);
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK, "the last packet at now + 900");
    k.Count = 102;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_FRAME, "one more: past the span");
    /* late packets */
    k = Ask(RDCU_ISOP_AT_FRAME, 995, 10, 8, 1000);
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Late == 7 && p.Frame == 995, "frames 995 to 1001 late");
    k.StartFrame = 992;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_FRAME, "every packet late (992 to 1001): refused");
    k.StartFrame = 993;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Late == 9, "993 to 1002: the last in time");
    k.StartFrame = 1002;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Late == 0, "at now + Lead: none late");
    /* high speed, late microframes count by their frame */
    k = Ask(RDCU_ISOP_AT_FRAME, 1000, 24, 1, 1000);
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Late == 16, "two frames of eight late");
    RdcuIsoPacketAt(&p, 1, 16, &f, &u);
    CHECK(f == 1002 && u == 0, "the first sent at now + Lead");
    /* overlap */
    k = Ask(RDCU_ISOP_AT_FRAME, 1100, 10, 8, 1000);
    k.Started = 1;
    k.NextFrame = 1105;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_FRAME, "before the queued packets' end: refused");
    k.NextFrame = 1100;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK, "at their end: taken");
    k.NextFrame = 1100;
    k.NextUf = 4;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_FRAME, "inside their last frame: refused");
    k.NextUf = 0;
    k.NextFrame = 1050;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK, "a gap after them: taken");
    /* the queued packets all before the lead: no overlap */
    k.StartFrame = 1000;
    k.NextFrame = 1001;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Late == 2, "queued ones past: only late packets");
    k.NextFrame = 1002;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Late == 2,
          "next position at the lead, the last packet queued (1001) before it: no overlap");
    k.NextFrame = 1003;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_FRAME, "the last packet queued (1002) at the lead: an overlap");
}

static void CaseWrapAndForms(void)
{
    RDCU_ISO_ASK k;
    RDCU_ISO_PLAN p;
    ULONG f, u;

    Case = "the 32-bit wrap and the intervals";
    k = Ask(RDCU_ISOP_AT_FRAME, 0x00000010UL, 8, 8, 0xFFFFFFF0UL);
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Frame == 0x10 && p.Late == 0, "a start after the wrap");
    k = Ask(RDCU_ISOP_AT_FRAME, 0xFFFFFFF0UL, 8, 8, 0x00000010UL);
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_FRAME, "a start before the wrap, all late");
    k.Count = 40;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Late == 34, "across the wrap, 34 late");
    RdcuIsoPacketAt(&p, 8, 34, &f, &u);
    CHECK(f == 0x12 && u == 0, "the first sent");
    CHECK(p.NextFrame == 0x18, "the next position past the wrap");
    k = Ask(RDCU_ISOP_ASAP, 0, 4, 64, 0xFFFFFFFCUL);
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Frame == 4 && p.NextFrame == 36, "ASAP across the wrap, eight frames apart");
    k = Ask(RDCU_ISOP_ASAP, 0, 8, 2, 0);
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.NextFrame == 10 && p.NextUf == 0, "two microframes apart");
    RdcuIsoPacketAt(&p, 2, 5, &f, &u);
    CHECK(f == 9 && u == 2, "packet 5 at frame + 1, microframe 2");
    k = Ask(RDCU_ISOP_ASAP, 0, 2, 0x40000UL, 0);
    k.Span = 0;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.NextFrame == 8 + 2 * 0x8000UL, "the longest interval");
}

/* EHCI's positions: now's microframe counts in the lead and the restart,
   as its core does today (record 0063, section 4.4; hcehci.c 1908, 1912). */
static void CaseMicroframes(void)
{
    RDCU_ISO_ASK k;
    RDCU_ISO_PLAN p;
    ULONG f, u;

    Case = "microframe positions";
    /* the restart: 64 microframes on, rounded up to the interval */
    k = Ask(RDCU_ISOP_ASAP, 0, 8, 1, 1000);
    k.NowUf = 7;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Frame == 1008 && p.Uf == 7, "interval 1: at now's microframe");
    k.Interval = 2;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Frame == 1009 && p.Uf == 0, "interval 2: up to the next frame");
    k.NowUf = 5;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Frame == 1008 && p.Uf == 6, "interval 2 from 5: microframe 6");
    k.Interval = 4;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Frame == 1009 && p.Uf == 0, "interval 4 from 5: the next frame");
    k.NowUf = 4;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Frame == 1008 && p.Uf == 4, "interval 4 from 4: already aligned");
    k.Interval = 64;
    k.NowUf = 1;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Frame == 1009 && p.Uf == 0, "eight frames apart: a frame's start");
    k.NowUf = 0;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Frame == 1008 && p.Uf == 0, "from microframe 0: no rounding");
    /* the lead: 16 microframes from now's */
    k = Ask(RDCU_ISOP_ASAP, 0, 8, 1, 1000);
    k.NowUf = 7;
    k.Started = 1;
    k.NextFrame = 1002;
    k.NextUf = 7;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Frame == 1002 && p.Uf == 7 && p.Restarted == 0,
          "16 microframes ahead: continues");
    k.NextUf = 6;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Restarted == 1 && p.Frame == 1008 && p.Uf == 7,
          "15 microframes ahead: ran dry");
    /* late packets by microframe */
    k = Ask(RDCU_ISOP_AT_FRAME, 1002, 16, 1, 1000);
    k.NowUf = 7;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Late == 7, "frame 1002's microframes 0 to 6 late");
    RdcuIsoPacketAt(&p, 1, p.Late, &f, &u);
    CHECK(f == 1002 && u == 7, "the first sent 16 microframes on");
    k.Interval = 8;
    k.Count = 2;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Late == 1, "a frame's packet at microframe 0, late");
    k.NowUf = 0;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Late == 0, "the same from microframe 0: in time");
    /* an overlap with queued packets that end inside the lead's frame */
    k = Ask(RDCU_ISOP_AT_FRAME, 1003, 8, 1, 1000);
    k.NowUf = 7;
    k.Started = 1;
    k.NextFrame = 1003;
    k.NextUf = 2;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_FRAME, "queued to 1003.2, at or after the lead: overlap");
    k.NextFrame = 1002;
    k.NextUf = 6;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Late == 0, "queued to 1002.6, before the lead: none");
    /* the last packet one microframe back, borrowing from the frame */
    k.StartFrame = 1002;
    k.NextFrame = 1003;
    k.NextUf = 0;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_FRAME, "next 1003.0, the last at 1002.7, the lead: overlap");
    k.NextFrame = 1002;
    k.NextUf = 7;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK, "next 1002.7, the last at 1002.6, before the lead: none");
    /* the borrow: next 1003.0 with the lead at 1003.0, the last packet at
       1002.7 before it */
    k = Ask(RDCU_ISOP_AT_FRAME, 1002, 16, 1, 1001);
    k.Started = 1;
    k.NextFrame = 1003;
    k.NextUf = 0;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK && p.Late == 8, "the last at 1002.7, before a lead of 1003.0: none");
    /* the span as a position */
    k = Ask(RDCU_ISOP_AT_FRAME, 1900, 1, 1, 1000);
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK, "the last packet at now + Span exactly");
    k.Count = 2;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_FRAME, "one microframe past the span");
    k.NowUf = 1;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK, "now at microframe 1: 1900.1 is the span");
    k.Count = 3;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_FRAME, "1900.2 past it");
    k = Ask(RDCU_ISOP_ASAP, 0, 2, 1, 0xFFFFFFF0UL);
    k.NowUf = 3;
    k.Started = 1;
    k.NextFrame = 0xFFFFFFF0UL + 900;
    k.NextUf = 2;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK, "ASAP across the wrap, ending at the span exactly");
    k.Count = 3;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_BUSY, "one microframe past it: busy");
    k = Ask(RDCU_ISOP_ASAP, 0, 1, 1, 0);
    k.NowUf = 8;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_PARAM, "a microframe of 8");
}

static void CaseRefusals(void)
{
    RDCU_ISO_ASK k;
    RDCU_ISO_PLAN p;

    Case = "the refusals leave the plan";
    p.Frame = 77;
    k = Ask(RDCU_ISOP_ASAP, 0, 0, 8, 0);
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_PARAM && p.Frame == 77, "a count of 0");
    k = Ask(RDCU_ISOP_ASAP, 0, 4, 0, 0);
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_PARAM, "an interval of 0");
    k = Ask(RDCU_ISOP_ASAP, 0, 4, 3, 0);
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_PARAM, "an interval not a power of two");
    k = Ask(RDCU_ISOP_ASAP, 0, 4, 0x80000UL, 0);
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_PARAM, "an interval above 2^18");
    k = Ask(2, 0, 4, 8, 0);
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_PARAM, "a policy not listed");
    k = Ask(RDCU_ISOP_AT_FRAME, 0, 4, 8, 0);
    k.Ahead = 0x40000000UL;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_PARAM, "a figure of 2^30");
    k = Ask(RDCU_ISOP_ASAP, 0, 4096, 8, 0);
    k.Span = 0;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_OK, "4,096 packets");
    CHECK(p.NextFrame == 8 + 4096, "their next position");
    k.Count = 4097;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_PARAM, "4,097 packets");
    k = Ask(RDCU_ISOP_AT_FRAME, 1100, 10, 8, 1000);
    p.Frame = 77;
    k.StartFrame = 2000;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_FRAME && p.Frame == 77, "a refused start writes nothing");
    k = Ask(RDCU_ISOP_ASAP, 0, 10, 8, 1000);
    k.Started = 1;
    k.NextFrame = 1892;
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_BUSY && p.Frame == 77, "a span refused writes nothing");
    k = Ask(RDCU_ISOP_AT_FRAME, 1800, 102, 8, 1000);
    CHECK(RdcuIsoPlace(&k, &p) == RDCU_ISOP_E_FRAME && p.Frame == 77, "nor at a frame");
}

int main(void)
{
    CaseAxisStart();
    CaseAxisIdle();
    CaseAxisLap();
    CaseAxisWrap();
    CaseAxisRun();
    CaseAsap();
    CaseAtFrame();
    CaseWrapAndForms();
    CaseMicroframes();
    CaseRefusals();
    if (Failures != 0) {
        printf("test_isoslice: %d of %d checks failed\n", Failures, Checks);
        return 1;
    }
    printf("test_isoslice: all %d checks passed\n", Checks);
    return 0;
}
