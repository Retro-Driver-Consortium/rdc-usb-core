/*
 * test_xhci_frameax.c - host test of the lap's guard of the xHCI core's
 * frame axis (src/xhci/xhci_frameax.c; design record 0063, section 4.1,
 * rules 1, 2 and 5, step 2x), which XhciFrameRead and XhciFrameSample
 * (xhci_init.c) apply at each reading of MFINDEX:
 *
 * - below half a lap the counter's own delta, across its wrap;
 * - a sampling stalled for 1,024 ms to 65,536 ms, which the delta alone
 *   would answer a lap or more short from 2,048 ms, answered with the true
 *   frame;
 * - the tie at half a lap going forward, the elapsed time taken at most
 *   as 2^30, every advance under the guard above 0 and below 2^31;
 * - a run of 200,000 readings at pseudo-random gaps, on a clock of 1 ms
 *   and on one of a 16 ms resolution (rdcuhost.h's bound), across the
 *   32-bit wrap, against a model of true time: the axis always the true
 *   frame plus the constant it started with, never back.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include "../../src/xhci/xhci_frameax.c"

static int Fails;
static unsigned long Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

static ULONG Seed = 2026;
static ULONG Rand(ULONG n)
{
    Seed = Seed * 1103515245UL + 12345UL;
    return (Seed >> 8) % n;
}

/* One reading on the true time t (a frame a millisecond), the axis at p
   with the counter's last reading last and the clock's at lastMs; the
   clock read now is t + jitter. Returns the advance. */
static ULONG reading(PULONG p, PULONG last, PULONG lastMs, ULONG t, LONG jitter)
{
    ULONG frame = t & XHCI_MFINDEX_FRAME_MASK;
    ULONG ms = t + (ULONG)jitter;
    ULONG adv;

    adv = XhciFrameaxAdvance(*p, frame, *last, ms - *lastMs);

    *p += adv;
    *last = frame;
    *lastMs = ms;
    return adv;
}

static VOID TestDelta(VOID)
{
    Case = "below half a lap: the counter's delta";
    CHECK(XhciFrameaxAdvance(5000, 10, 2040, 18) == 18, "across the wrap");
    CHECK(XhciFrameaxAdvance(5000, 100, 100, 0) == 0, "no frame, no advance");
    CHECK(XhciFrameaxAdvance(5000, 100, 99, 1023) == 1,
          "the delta, not the clock, below half a lap");
    CHECK(XhciFrameaxAdvance(0xFFFFFFF0UL, 3, 2032, 19) == 19,
          "across the 32-bit wrap");
}

static VOID TestStalled(VOID)
{
    static const ULONG gaps[] = { 1024, 1500, 2047, 2048, 2049, 3000, 4096,
                                  5000, 7000, 65536 };
    ULONG g;
    ULONG p;
    ULONG last;
    ULONG lastMs;
    ULONG t;
    ULONG adv;

    Case = "a sampling stalled for a lap or more";
    for (g = 0; g < sizeof(gaps) / sizeof(gaps[0]); g++) {
        t = 0x7FFFF000UL + g * 77UL;
        p = t;
        last = t & XHCI_MFINDEX_FRAME_MASK;
        lastMs = t;
        t += gaps[g];
        adv = reading(&p, &last, &lastMs, t, 0);
        CHECK(p == t, "the true frame after the gap");
        CHECK(adv == gaps[g], "advanced by the gap");
        if (gaps[g] >= 2048) {
            CHECK((gaps[g] & XHCI_MFINDEX_FRAME_MASK) != gaps[g],
                  "a gap the delta alone would answer a lap short");
        }
    }

    Case = "a stalled sampling with the clock 16 ms off";
    p = 1000;
    last = 1000;
    lastMs = 1000;
    (VOID)reading(&p, &last, &lastMs, 1000 + 3000, 16);
    CHECK(p == 4000, "the nearest frame on the counter's bits");
    (VOID)reading(&p, &last, &lastMs, 4000 + 5000, -16);
    CHECK(p == 9000, "and 16 ms the other way");
}

static VOID TestEdges(VOID)
{
    ULONG adv;
    ULONG d;
    ULONG e;
    ULONG worst;

    Case = "the tie at half a lap goes forward";
    /* published + e has low bits 0; the counter reads 1024: half a lap
       either way */
    adv = XhciFrameaxAdvance(0, 1024, 0, 2048);
    CHECK(adv == 2048 + 1024, "forward");
    adv = XhciFrameaxAdvance(0, 1023, 0, 2048);
    CHECK(adv == 2048 + 1023, "forward below the tie");
    adv = XhciFrameaxAdvance(0, 1025, 0, 2048);
    CHECK(adv == 2048 - 1023, "back above the tie");

    Case = "the least advance under the guard";
    adv = XhciFrameaxAdvance(0, 1, 0, 1024);
    CHECK(adv == 1, "half a lap less 1023: one frame");

    Case = "the elapsed time capped at 2^30";
    adv = XhciFrameaxAdvance(0, 0, 0, 0xFFFFFFFFUL);
    CHECK(adv == XHCI_FRAMEAX_MAX_ELAPSED, "2^30, congruent");
    adv = XhciFrameaxAdvance(0, 1024, 0, 0x80000000UL);
    CHECK(adv == XHCI_FRAMEAX_MAX_ELAPSED + 1024, "below 2^31");

    Case = "every advance under the guard above 0 and below 2^31";
    worst = 0;
    for (e = 1024; e < 1024 + 4096; e++) {
        for (d = 0; d < 2048; d += 7) {
            adv = XhciFrameaxAdvance(Rand(0xFFFFFFFFUL), d, Rand(2048), e);
            if (adv == 0 || adv >= 0x80000000UL) {
                worst++;
            }
        }
    }
    CHECK(worst == 0, "none 0, none 2^31 or more");
}

static VOID TestModel(ULONG res)
{
    ULONG p;
    ULONG last;
    ULONG lastMs;
    ULONG t;
    ULONG offset;
    ULONG prev;
    ULONG i;
    ULONG bad;
    ULONG backs;
    ULONG gap;
    ULONG ms;

    Case = (res == 1) ? "a run against true time, a 1 ms clock"
                      : "a run against true time, a 16 ms clock";
    t = 0xFFFC0000UL;
    offset = 0x5A5A0000UL;              /* a constant, a multiple of 2048 */
    p = t + offset;
    last = t & XHCI_MFINDEX_FRAME_MASK;
    lastMs = t - (t % res);
    bad = 0;
    backs = 0;
    for (i = 0; i < 200000UL; i++) {
        switch (Rand(16)) {
        case 0:
            gap = 1024 + Rand(20000);   /* a stall */
            break;
        case 1:
            gap = 900 + Rand(300);      /* about half a lap */
            break;
        default:
            gap = Rand(64);             /* the ordinary case */
            break;
        }
        prev = p;
        t += gap;
        /* the clock read at its resolution: never back, at most res - 1
           behind the frames */
        ms = t - (t % res);
        (VOID)reading(&p, &last, &lastMs, t, (LONG)(ms - t));
        if (p != t + offset) {
            bad++;
        }
        if (p - prev >= 0x80000000UL) {
            backs++;
        }
    }
    CHECK(bad == 0, "the axis the true frame plus its constant");
    CHECK(backs == 0, "never back");
}

int main(void)
{
    TestDelta();
    TestStalled();
    TestEdges();
    TestModel(1);
    TestModel(16);
    if (Fails != 0) {
        printf("test_xhci_frameax: %lu checks, %d failures\n", Checks, Fails);
        return 1;
    }
    printf("test_xhci_frameax: %lu checks, 0 failures\n", Checks);
    return 0;
}
