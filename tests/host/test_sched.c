/*
 * test_sched.c - host test of the periodic schedule's shared rules
 * (src/common/usbsched.c; design record 0021), on its own: the polling
 * period from bInterval at full, low and high speed, the tree's parent and
 * leaf rules, and the placement of interrupt endpoints on a load table of
 * 32 frame slots (UHCI, OHCI) or 32 x 8 microframe slots (EHCI).
 *
 * The expected periods are written out here from USB 2.0, section 9.6.6
 * (full and low speed: bInterval in frames, 1 to 255; high speed: a period
 * of 2^(bInterval-1) microframes, bInterval 1 to 16) and record 0021,
 * section 3 (the largest power of two not above it, at most 32 frames; 0
 * read as 1, above 16 read as 16 at high speed). The tree is checked by what
 * it must do, not by its numbering: from the leaf of each frame f the chain
 * of parents reaches, once each and in falling order of period, a node of
 * every period P from 32 down to 1 whose frames are those with f mod P
 * equal to its phase; and every node is reached from exactly the leaves of
 * its frames. The placements: the phase whose heaviest slot is lightest,
 * the lowest on a tie; the S-masks of the sub-frame high-speed periods; a
 * placement's charge taken back whole.
 *
 * The periodic budget (design record 0022): the transaction times of USB
 * 2.0, section 5.11.3, for each speed, type and direction at 0 to 1,024
 * bytes, each worked by hand beside its value, with and without bit
 * stuffing, and a split transaction's high-speed time; the frame's and the
 * microframe's limits, a placement at the limit admitted and one beyond it
 * refused with USB_ERR_NOBW and nothing charged, a close giving its time
 * back, nothing placed moved; split endpoints on a translator's tables:
 * start-splits spread over microframes 0 to 3 with their C-masks, a full
 * translator refusing, its frame time and the splits' high-speed time
 * checked, an isochronous stream's microframes avoided by interrupt
 * endpoints placed after it; the log line.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "usbnt.h"

static int Fails;
static const char *Case;

#define NOLIM   USB_SCHED_NO_LIMIT

#define CHECK(cond, what) \
    do { if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* bInterval and the period in frames at full and low speed */
static const UCHAR FsIn[] =      { 0, 1, 2, 3, 4, 7, 8, 10, 16, 31, 32, 33, 64, 128, 255 };
static const ULONG FsFrames[] =  { 1, 1, 2, 2, 4, 4, 8,  8, 16, 16, 32, 32, 32,  32,  32 };

/* bInterval and the period in microframes at high speed */
static const UCHAR HsIn[] =      { 0, 1, 2, 3, 4,  5,  6,  7,   8,   9,  10,  12,  16,  17, 255 };
static const ULONG HsUframes[] = { 1, 1, 2, 4, 8, 16, 32, 64, 128, 256, 256, 256, 256, 256, 256 };

static void Periods(void)
{
    ULONG i;
    char what[80];

    Case = "the period, full and low speed";
    for (i = 0; i < sizeof(FsIn); i++) {
        ULONG f = UsbSchedPeriod(USB_SPEED_FULL, FsIn[i]);
        ULONG l = UsbSchedPeriod(USB_SPEED_LOW, FsIn[i]);
        sprintf(what, "bInterval %u: %lu frames", FsIn[i], (unsigned long)FsFrames[i]);
        CHECK(f == FsFrames[i] * 8 && l == f, what);
        CHECK(f / 8 <= (FsIn[i] ? FsIn[i] : 1UL), "never longer than asked");
    }
    Case = "the period, high speed";
    for (i = 0; i < sizeof(HsIn); i++) {
        ULONG h = UsbSchedPeriod(USB_SPEED_HIGH, HsIn[i]);
        ULONG b = HsIn[i] < 1 ? 1 : HsIn[i] > 16 ? 16 : HsIn[i];
        sprintf(what, "bInterval %u: %lu microframes", HsIn[i], (unsigned long)HsUframes[i]);
        CHECK(h == HsUframes[i], what);
        CHECK(h <= (1UL << (b - 1)), "never longer than asked");
        CHECK(UsbSchedPeriod(USB_SPEED_SUPER, HsIn[i]) == h, "SuperSpeed's encoding as high speed's");
    }
}

/* the period in frames of a node: the number of frames it is reached in
   among 32, from the chains of parents */
static void Tree(void)
{
    ULONG reach[USB_SCHED_NODES][USB_SCHED_FRAMES];
    ULONG f, n, i;

    Case = "the tree";
    memset(reach, 0, sizeof(reach));
    CHECK(UsbSchedParent(0) == USB_SCHED_NODES, "the node of period one has no parent");
    CHECK(UsbSchedParent(USB_SCHED_NODES) == USB_SCHED_NODES, "no parent past the tree");
    for (f = 0; f < 1024; f++) {
        ULONG node = UsbSchedLeaf(f);
        ULONG p = USB_SCHED_FRAMES;
        int steps = 0;
        CHECK(node >= USB_SCHED_FRAMES - 1 && node < USB_SCHED_NODES, "a leaf is a node of period 32");
        CHECK(UsbSchedLeaf(f) == UsbSchedLeaf(f + 32), "entries 32 apart share a leaf");
        while (node < USB_SCHED_NODES && steps < 8) {
            /* the node of period p and phase f mod p is node p - 1 + phase,
               the numbering record 0021 gives; reached in frame f */
            CHECK(node == p - 1 + (f % p), "each step a node of the next shorter period, of frame f's phase");
            if (f < USB_SCHED_FRAMES) {
                reach[node][f]++;
            }
            node = UsbSchedParent(node);
            p /= 2;
            steps++;
        }
        CHECK(steps == 6 && p == 0, "six nodes, periods 32 to 1, then the end");
    }
    for (n = 0; n < USB_SCHED_NODES; n++) {
        ULONG p = 1;
        ULONG count = 0;
        ULONG first = USB_SCHED_FRAMES;
        BOOLEAN bad = FALSE;
        while (p * 2 <= n + 1) {
            p *= 2;
        }
        for (i = 0; i < USB_SCHED_FRAMES; i++) {
            if (reach[n][i] > 1) {
                bad = TRUE;
            }
            if (reach[n][i]) {
                count++;
                if (first == USB_SCHED_FRAMES) {
                    first = i;
                }
                if (i % p != first % p) {
                    bad = TRUE;
                }
            }
        }
        CHECK(count == USB_SCHED_FRAMES / p && !bad && first == n + 1 - p,
              "a node reached once in each frame of its phase, and in no other");
    }
}

static ULONG Load1[USB_SCHED_FRAMES];
static ULONG Load8[USB_SCHED_FRAMES * 8];

static ULONG Sum(const ULONG *L, ULONG N)
{
    ULONG s = 0;
    ULONG i;

    for (i = 0; i < N; i++) {
        s += L[i];
    }
    return s;
}

/* the periods of the balance case, shortest first */
static ULONG Per40(ULONG I)
{
    return (I < 5) ? 4 : (I < 15) ? 8 : (I < 25) ? 16 : 32;
}

static void PlaceFrames(void)
{
    UCHAR node[40];
    UCHAR mask[40];
    ULONG i, j;
    ULONG lo, hi;
    int r;

    Case = "placement on 32 frame slots";
    memset(Load1, 0, sizeof(Load1));
    /* eight endpoints of 8 ms: eight different phases, lowest first */
    for (i = 0; i < 8; i++) {
        r = UsbSchedPlace(Load1, 1, 64, 1, 8, NOLIM, &node[i], &mask[i]);
        CHECK(r == USB_OK && mask[i] == 1, "placed, S-mask 01h");
        CHECK(node[i] == 7 + i, "the lowest phase whose slots are least loaded");
    }
    for (i = 0; i < USB_SCHED_FRAMES; i++) {
        CHECK(Load1[i] == 8, "every slot charged once");
    }
    /* a 2 ms endpoint, then a 4 ms one, after a heavier load on phase 0 */
    r = UsbSchedPlace(Load1, 1, 8 * 8, 1, 64, NOLIM, &node[8], &mask[8]);
    CHECK(r == USB_OK && node[8] == 7, "the ninth 8 ms endpoint back on phase 0");
    r = UsbSchedPlace(Load1, 1, 2 * 8, 1, 8, NOLIM, &node[9], &mask[9]);
    CHECK(r == USB_OK && node[9] == 2, "a 2 ms endpoint on phase 1, phase 0 being heavier");
    r = UsbSchedPlace(Load1, 1, 4 * 8, 1, 8, NOLIM, &node[10], &mask[10]);
    CHECK(r == USB_OK && node[10] == 3 + 2, "a 4 ms endpoint on phase 2: 0 heavy, 1 and 3 hold the 2 ms one");
    /* a 1 ms endpoint on node 0, and the longest periods */
    r = UsbSchedPlace(Load1, 1, 8, 1, 8, NOLIM, &node[11], &mask[11]);
    CHECK(r == USB_OK && node[11] == 0, "a 1 ms endpoint on the node of period one");
    r = UsbSchedPlace(Load1, 1, 256, 1, 8, NOLIM, &node[12], &mask[12]);
    CHECK(r == USB_OK && node[12] >= 31, "a 32 ms endpoint on a leaf");
    r = UsbSchedPlace(Load1, 1, 4096, 1, 8, NOLIM, &node[13], &mask[13]);
    CHECK(r == USB_OK && node[13] >= 31, "a period above 32 ms placed at 32 ms");
    CHECK(UsbSchedPlace(Load1, 1, 1, 1, 8, NOLIM, &node[14], &mask[14]) == USB_OK && node[14] == 0,
          "a sub-frame period on 32 frame slots: every frame");
    /* everything back: the table empty again */
    for (i = 0; i < 15; i++) {
        UsbSchedFree(Load1, 1, node[i], mask[i], (i == 8) ? 64 : 8);
    }
    CHECK(Sum(Load1, USB_SCHED_FRAMES) == 0, "each placement's charge taken back whole");

    /* balance: 40 endpoints of mixed periods, opened shortest period
       first, spread so that no slot carries more than one weight above
       another */
    Case = "balance on 32 frame slots";
    memset(Load1, 0, sizeof(Load1));
    for (i = 0; i < 40; i++) {
        r = UsbSchedPlace(Load1, 1, Per40(i) * 8, 1, 1, NOLIM, &node[i], &mask[i]);
        CHECK(r == USB_OK, "placed");
    }
    lo = hi = Load1[0];
    for (j = 1; j < USB_SCHED_FRAMES; j++) {
        if (Load1[j] < lo) lo = Load1[j];
        if (Load1[j] > hi) hi = Load1[j];
    }
    CHECK(hi - lo <= 1, "slots within one weight of each other");
    for (i = 0; i < 40; i++) {
        ULONG p = Per40(i);
        CHECK(node[i] >= p - 1 && node[i] < 2 * p - 1, "each on a node of its own period");
        UsbSchedFree(Load1, 1, node[i], mask[i], 1);
    }
    CHECK(Sum(Load1, USB_SCHED_FRAMES) == 0, "all taken back");

    /* the heaviest slot decides, not the sum: phase 0 has one heavy slot,
       phase 1 four lighter ones whose sum is more */
    Case = "the heaviest slot";
    memset(Load1, 0, sizeof(Load1));
    for (j = 0; j < USB_SCHED_FRAMES; j++) {
        Load1[j] = (j % 8 == 0) ? 0 : 3;
    }
    Load1[0] = 5;
    Load1[1] = Load1[9] = Load1[17] = Load1[25] = 2;
    r = UsbSchedPlace(Load1, 1, 64, 1, 1, NOLIM, &node[0], &mask[0]);
    CHECK(r == USB_OK && node[0] == 7 + 1, "phase 1, whose heaviest slot is lightest");
    memset(Load1, 0, sizeof(Load1));

    Case = "refusals";
    CHECK(UsbSchedPlace(NULL, 1, 8, 1, 1, NOLIM, &node[0], &mask[0]) == USB_ERR_PARAM, "no table");
    CHECK(UsbSchedPlace(Load1, 4, 8, 1, 1, NOLIM, &node[0], &mask[0]) == USB_ERR_PARAM, "a table of 4 microframes");
    CHECK(UsbSchedPlace(Load1, 1, 0, 1, 1, NOLIM, &node[0], &mask[0]) == USB_ERR_PARAM, "period 0");
    CHECK(UsbSchedPlace(Load1, 1, 24, 1, 1, NOLIM, &node[0], &mask[0]) == USB_ERR_PARAM, "a period of 3 frames");
    CHECK(UsbSchedPlace(Load8, 8, 8, 0, 1, NOLIM, &node[0], &mask[0]) == USB_ERR_PARAM, "no microframe allowed");
    CHECK(UsbSchedPlace(Load8, 8, 3, 0xFF, 1, NOLIM, &node[0], &mask[0]) == USB_ERR_PARAM, "3 microframes");
    CHECK(Sum(Load1, USB_SCHED_FRAMES) == 0 && Sum(Load8, USB_SCHED_FRAMES * 8) == 0, "a refusal charges nothing");
}

static void PlaceUframes(void)
{
    UCHAR node[32];
    UCHAR mask[32];
    ULONG i, s;
    int r;

    Case = "placement on 32 x 8 microframe slots";
    memset(Load8, 0, sizeof(Load8));
    r = UsbSchedPlace(Load8, 8, 1, 0xFF, 1, NOLIM, &node[0], &mask[0]);
    CHECK(r == USB_OK && node[0] == 0 && mask[0] == 0xFF, "1 microframe: every microframe, S-mask FFh");
    r = UsbSchedPlace(Load8, 8, 2, 0xFF, 1, NOLIM, &node[1], &mask[1]);
    CHECK(r == USB_OK && node[1] == 0 && mask[1] == 0x55, "2 microframes: S-mask 55h");
    r = UsbSchedPlace(Load8, 8, 2, 0xFF, 1, NOLIM, &node[2], &mask[2]);
    CHECK(r == USB_OK && node[2] == 0 && mask[2] == 0xAA, "the next 2 microframes: 55h shifted by 1");
    for (i = 0; i < 4; i++) {
        r = UsbSchedPlace(Load8, 8, 4, 0xFF, 1, NOLIM, &node[3 + i], &mask[3 + i]);
        CHECK(r == USB_OK && node[3 + i] == 0 && mask[3 + i] == (UCHAR)(0x11 << i),
              "4 microframes: 11h shifted by its phase, 0 to 3 in turn");
    }
    for (i = 0; i < 8; i++) {
        r = UsbSchedPlace(Load8, 8, 8, 0xFF, 1, NOLIM, &node[7 + i], &mask[7 + i]);
        CHECK(r == USB_OK && node[7 + i] == 0 && mask[7 + i] == (UCHAR)(1 << i),
              "8 microframes: every frame, one microframe, 0 to 7 in turn");
    }
    for (s = 0; s < USB_SCHED_FRAMES * 8; s++) {
        CHECK(Load8[s] == 4, "every microframe slot charged four times");
    }
    /* 16 microframes: a 2 ms node, phase and microframe chosen together */
    r = UsbSchedPlace(Load8, 8, 16, 0xFF, 1, NOLIM, &node[15], &mask[15]);
    CHECK(r == USB_OK && node[15] == 1 && mask[15] == 0x01, "16 microframes: node (2, 0), microframe 0");
    r = UsbSchedPlace(Load8, 8, 16, 0xFF, 1, NOLIM, &node[16], &mask[16]);
    CHECK(r == USB_OK && node[16] == 1 && mask[16] == 0x02, "the next: phase 0 still, microframe 1");
    /* a full-speed endpoint behind a translator: microframe 0 only */
    r = UsbSchedPlace(Load8, 8, 64, 0x01, 1, NOLIM, &node[17], &mask[17]);
    CHECK(r == USB_OK && mask[17] == 0x01 && node[17] == 7 + 1,
          "8 frames, microframe 0 allowed: phase 1, phase 0's microframe 0 being heavier");
    r = UsbSchedPlace(Load8, 8, 1024, 0xFF, 1, NOLIM, &node[18], &mask[18]);
    CHECK(r == USB_OK && node[18] >= 31, "a period above 32 ms placed at 32 ms");
    for (i = 0; i < 19; i++) {
        UsbSchedFree(Load8, 8, node[i], mask[i], 1);
    }
    CHECK(Sum(Load8, USB_SCHED_FRAMES * 8) == 0, "each placement's charge taken back whole");

    /* weights: a heavy endpoint pushes the next off its microframe */
    Case = "weights on microframe slots";
    r = UsbSchedPlace(Load8, 8, 8, 0xFF, 3072, NOLIM, &node[0], &mask[0]);
    CHECK(r == USB_OK && mask[0] == 0x01, "a high-bandwidth endpoint in microframe 0");
    r = UsbSchedPlace(Load8, 8, 2, 0xFF, 64, NOLIM, &node[1], &mask[1]);
    CHECK(r == USB_OK && mask[1] == 0xAA, "a 2 microframe endpoint off microframe 0's pattern");
    UsbSchedFree(Load8, 8, node[0], mask[0], 3072);
    UsbSchedFree(Load8, 8, node[1], mask[1], 64);
    CHECK(Sum(Load8, USB_SCHED_FRAMES * 8) == 0, "taken back");
}

/* ------------------------------------------------------------------ */
/* The periodic budget (record 0022)                                    */
/* ------------------------------------------------------------------ */

/* usbsched.c's log line goes here; the test links no other unit */
static char LogLine[256];
static ULONG LogLines;

void UsbLog(ULONG Level, const char *Fmt, ...)
{
    va_list ap;

    (void)Level;
    va_start(ap, Fmt);
    vsprintf(LogLine, Fmt, ap);
    va_end(ap);
    LogLines++;
}

/*
 * The transaction times, worked by hand from USB 2.0, section 5.11.3, with
 * no host delay: bits = Floor(3.167 + 7/6 * 8 * n), then
 *   high speed      (55 * 8 + bits) * 2.083 ns, isochronous (38 * 8 + bits) * 2.083
 *   full speed      9,107 + 83.54 * bits; isochronous IN 7,268 +, OUT 6,265 +
 *   low speed IN    64,060 + 2 * 335 + 676.67 * bits
 *   low speed OUT   64,107 + 2 * 335 + 667.0 * bits
 * rounded up to the nanosecond. For example n = 8: bits = Floor(3.167 +
 * 74.667) = 77; full speed 9,107 + 6,432.58 = 15,539.58, so 15,540; low
 * speed IN 64,730 + 52,103.59 = 116,833.59, so 116,834. n = 1,024 at high
 * speed: bits = Floor(3.167 + 9,557.33) = 9,560, (440 + 9,560) * 2.083 =
 * 20,830 exactly. A low-speed packet is taken at 64 bytes at most.
 */
typedef struct {
    UCHAR Speed;
    UCHAR Iso;
    UCHAR In;
    ULONG Bytes;
    ULONG Ns;
} BUSTIME;

static const BUSTIME Times[] = {
    /* high speed, interrupt (handshake), IN and OUT alike */
    { USB_SPEED_HIGH, 0, 1, 0, 923 },       /* bits 3:    443 * 2.083 = 922.77 */
    { USB_SPEED_HIGH, 0, 0, 1, 942 },       /* bits 12:   452 * 2.083 = 941.52 */
    { USB_SPEED_HIGH, 0, 1, 8, 1077 },      /* bits 77:   517 * 2.083 = 1,076.91 */
    { USB_SPEED_HIGH, 0, 0, 64, 2167 },     /* bits 600:  1,040 * 2.083 = 2,166.32 */
    { USB_SPEED_HIGH, 0, 1, 512, 10876 },   /* bits 4,781: 5,221 * 2.083 = 10,875.34 */
    { USB_SPEED_HIGH, 0, 0, 1024, 20830 },  /* bits 9,560: 10,000 * 2.083 */
    /* high speed, isochronous (no handshake) */
    { USB_SPEED_HIGH, 1, 1, 0, 640 },       /* 307 * 2.083 = 639.48 */
    { USB_SPEED_HIGH, 1, 0, 1, 659 },       /* 316 * 2.083 = 658.23 */
    { USB_SPEED_HIGH, 1, 1, 8, 794 },       /* 381 * 2.083 = 793.62 */
    { USB_SPEED_HIGH, 1, 0, 64, 1884 },     /* 904 * 2.083 = 1,883.03 */
    { USB_SPEED_HIGH, 1, 1, 512, 10593 },   /* 5,085 * 2.083 = 10,592.06 */
    { USB_SPEED_HIGH, 1, 0, 1024, 20547 },  /* 9,864 * 2.083 = 20,546.71 */
    { USB_SPEED_HIGH, 1, 1, 3072, 60364 },  /* bits 28,675: 28,979 * 2.083 = 60,363.26 */
    /* full speed, interrupt (handshake), IN and OUT alike */
    { USB_SPEED_FULL, 0, 1, 0, 9358 },      /* 9,107 + 3 * 83.54 = 9,357.62 */
    { USB_SPEED_FULL, 0, 0, 1, 10110 },     /* 9,107 + 12 * 83.54 = 10,109.48 */
    { USB_SPEED_FULL, 0, 1, 8, 15540 },     /* 9,107 + 77 * 83.54 = 15,539.58 */
    { USB_SPEED_FULL, 0, 0, 64, 59231 },    /* 9,107 + 600 * 83.54 = 59,231 */
    { USB_SPEED_FULL, 0, 1, 512, 408512 },  /* 9,107 + 4,781 * 83.54 = 408,510.74 + ... */
    /* full speed, isochronous IN */
    { USB_SPEED_FULL, 1, 1, 0, 7519 },      /* 7,268 + 250.62 */
    { USB_SPEED_FULL, 1, 1, 1, 8271 },      /* 7,268 + 1,002.48 */
    { USB_SPEED_FULL, 1, 1, 8, 13701 },     /* 7,268 + 6,432.58 */
    { USB_SPEED_FULL, 1, 1, 64, 57392 },    /* 7,268 + 50,124 */
    { USB_SPEED_FULL, 1, 1, 512, 406673 },  /* 7,268 + 399,404.74 */
    { USB_SPEED_FULL, 1, 1, 1023, 805159 }, /* bits 9,551: 7,268 + 797,890.54 */
    /* full speed, isochronous OUT */
    { USB_SPEED_FULL, 1, 0, 0, 6516 },      /* 6,265 + 250.62 */
    { USB_SPEED_FULL, 1, 0, 1, 7268 },      /* 6,265 + 1,002.48 */
    { USB_SPEED_FULL, 1, 0, 8, 12698 },     /* 6,265 + 6,432.58 */
    { USB_SPEED_FULL, 1, 0, 64, 56389 },    /* 6,265 + 50,124 */
    { USB_SPEED_FULL, 1, 0, 512, 405670 },  /* 6,265 + 399,404.74 */
    { USB_SPEED_FULL, 1, 0, 1023, 804156 }, /* 6,265 + 797,890.54 */
    /* low speed, with its two Hub_LS_Setup terms */
    { USB_SPEED_LOW, 0, 1, 0, 66761 },      /* 64,730 + 3 * 676.67 = 66,760.01 */
    { USB_SPEED_LOW, 0, 1, 1, 72851 },      /* 64,730 + 12 * 676.67 = 72,850.04 */
    { USB_SPEED_LOW, 0, 1, 8, 116834 },     /* 64,730 + 77 * 676.67 = 116,833.59 */
    { USB_SPEED_LOW, 0, 1, 64, 470732 },    /* 64,730 + 600 * 676.67 = 470,732 */
    { USB_SPEED_LOW, 0, 1, 1024, 470732 },  /* taken at 64 bytes */
    { USB_SPEED_LOW, 0, 0, 0, 66778 },      /* 64,777 + 3 * 667 */
    { USB_SPEED_LOW, 0, 0, 1, 72781 },      /* 64,777 + 12 * 667 */
    { USB_SPEED_LOW, 0, 0, 8, 116136 },     /* 64,777 + 77 * 667 */
    { USB_SPEED_LOW, 0, 0, 64, 464977 },    /* 64,777 + 600 * 667 */
};

static void BusTimes(void)
{
    ULONG i;
    char what[120];

    Case = "the transaction times of USB 2.0, section 5.11.3";
    for (i = 0; i < sizeof(Times) / sizeof(Times[0]); i++) {
        const BUSTIME *t = &Times[i];
        ULONG ns = UsbSchedBusTime(t->Speed, t->Iso, t->In, t->Bytes, 0, TRUE);
        sprintf(what, "speed %u %s %s, %lu bytes: %lu ns (got %lu)", t->Speed, t->Iso ? "isochronous" : "interrupt",
                t->In ? "IN" : "OUT", (unsigned long)t->Bytes, (unsigned long)t->Ns, (unsigned long)ns);
        CHECK(ns == t->Ns, what);
        CHECK(UsbSchedBusTime(t->Speed, t->Iso, t->In, t->Bytes, 1000, TRUE) == t->Ns + 1000,
              "the host delay added as given");
    }
    /* high speed and full-speed interrupt: IN and OUT the same formula */
    CHECK(UsbSchedBusTime(USB_SPEED_HIGH, FALSE, TRUE, 64, 0, TRUE) ==
          UsbSchedBusTime(USB_SPEED_HIGH, FALSE, FALSE, 64, 0, TRUE), "high speed IN as OUT");
    CHECK(UsbSchedBusTime(USB_SPEED_FULL, FALSE, TRUE, 64, 0, TRUE) ==
          UsbSchedBusTime(USB_SPEED_FULL, FALSE, FALSE, 64, 0, TRUE), "full speed IN as OUT");
    CHECK(UsbSchedBusTime(USB_SPEED_HIGH, TRUE, TRUE, 4096, 0, TRUE) == 60364, "high speed capped at 3,072 bytes");
    /* without bit stuffing (the best-case budget, USB 2.0, 11.18.1): bits =
       Floor(3.167 + 8 n); full-speed isochronous OUT of 1,023 bytes: 8,187
       bits, 6,265 + 683,941.98, with a think time of 669: 690,876; a
       low-speed IN of 8: 67 bits, 64,730 + 45,336.89 + 669 = 110,736 */
    Case = "the times without bit stuffing";
    CHECK(UsbSchedBusTime(USB_SPEED_FULL, TRUE, FALSE, 1023, 669, FALSE) == 690876, "full-speed isochronous OUT 1,023");
    CHECK(UsbSchedBusTime(USB_SPEED_LOW, FALSE, TRUE, 8, 669, FALSE) == 110736, "low-speed IN 8");
    CHECK(UsbSchedBusTime(USB_SPEED_FULL, FALSE, TRUE, 8, 669, FALSE) == 15374, "full-speed IN 8: 9,107 + 67 * 83.54 + 669");
    /* a split transaction: the high-speed time and 76 + 88 bit times of the
       split token and its gap, 341.6 ns, taken as 342 (EHCI 1.0, Table 4-5) */
    Case = "a split transaction's high-speed time";
    CHECK(UsbSchedSplitTime(FALSE, 0, 0) == 923 + 342, "a start-split of an IN, no data");
    CHECK(UsbSchedSplitTime(FALSE, 64, 67) == 2167 + 67 + 342, "a complete-split with 64 bytes");
    CHECK(UsbSchedSplitTime(TRUE, 188, 0) == UsbSchedBusTime(USB_SPEED_HIGH, TRUE, FALSE, 188, 0, TRUE) + 342,
          "an isochronous start-split with 188 bytes");
}

static void Limits(void)
{
    UCHAR node[20];
    UCHAR mask[20];
    ULONG copy[USB_SCHED_FRAMES * 8];
    ULONG w = UsbSchedBusTime(USB_SPEED_FULL, FALSE, TRUE, 64, 1000, TRUE);
    ULONG i;
    int r;

    /* full speed: 64-byte interrupt endpoints of 1 ms, 60,231 ns each
       with a host delay of 1,000: fourteen fit in 900,000, the fifteenth not */
    Case = "the frame's budget";
    memset(Load1, 0, sizeof(Load1));
    CHECK(w == 60231, "60,231 ns");
    for (i = 0; i < 14; i++) {
        r = UsbSchedPlace(Load1, 1, 8, 1, w, USB_SCHED_FS_LIMIT, &node[i], &mask[i]);
        CHECK(r == USB_OK && node[i] == 0, "placed, every frame");
    }
    memcpy(copy, Load1, sizeof(Load1));
    r = UsbSchedPlace(Load1, 1, 8, 1, w, USB_SCHED_FS_LIMIT, &node[14], &mask[14]);
    CHECK(r == USB_ERR_NOBW, "the fifteenth refused, USB_ERR_NOBW");
    CHECK(memcmp(copy, Load1, sizeof(Load1)) == 0, "a refusal charges nothing, and moves nothing");
    r = UsbSchedPlace(Load1, 1, 64, 1, w, USB_SCHED_FS_LIMIT, &node[14], &mask[14]);
    CHECK(r == USB_ERR_NOBW, "nor at 8 ms: every frame is as full");
    /* exactly at the limit fits; one nanosecond more does not */
    r = UsbSchedPlace(Load1, 1, 8, 1, USB_SCHED_FS_LIMIT - 14 * w + 1, USB_SCHED_FS_LIMIT, &node[14], &mask[14]);
    CHECK(r == USB_ERR_NOBW, "one nanosecond over");
    r = UsbSchedPlace(Load1, 1, 8, 1, USB_SCHED_FS_LIMIT - 14 * w, USB_SCHED_FS_LIMIT, &node[14], &mask[14]);
    CHECK(r == USB_OK && Load1[5] == USB_SCHED_FS_LIMIT, "exactly the limit");
    UsbSchedFree(Load1, 1, node[14], mask[14], USB_SCHED_FS_LIMIT - 14 * w);
    /* no limit: placed whatever the load (a hub's status endpoint) */
    r = UsbSchedPlace(Load1, 1, 8, 1, w, USB_SCHED_NO_LIMIT, &node[14], &mask[14]);
    CHECK(r == USB_OK && Load1[0] == 15 * w, "no limit: placed over the budget");
    UsbSchedFree(Load1, 1, node[14], mask[14], w);
    /* a close gives its time back, and the refused one then fits */
    UsbSchedFree(Load1, 1, node[3], mask[3], w);
    r = UsbSchedPlace(Load1, 1, 8, 1, w, USB_SCHED_FS_LIMIT, &node[3], &mask[3]);
    CHECK(r == USB_OK, "after a close, admitted");
    for (i = 0; i < 14; i++) {
        UsbSchedFree(Load1, 1, node[i], mask[i], w);
    }
    CHECK(Sum(Load1, USB_SCHED_FRAMES) == 0, "all given back");

    /* a placement is not moved for a new one: eight endpoints of 8 ms at
       500,000 ns, one on each phase, leave 400,000 in every slot; one of
       1 ms at 500,000 is refused, though it would fit were two of them on
       one phase */
    Case = "nothing placed is moved";
    for (i = 0; i < 8; i++) {
        r = UsbSchedPlace(Load1, 1, 64, 1, 500000, USB_SCHED_FS_LIMIT, &node[i], &mask[i]);
        CHECK(r == USB_OK && node[i] == 7 + i, "eight of 8 ms on eight phases");
    }
    memcpy(copy, Load1, sizeof(Load1));
    r = UsbSchedPlace(Load1, 1, 8, 1, 500000, USB_SCHED_FS_LIMIT, &node[8], &mask[8]);
    CHECK(r == USB_ERR_NOBW && memcmp(copy, Load1, sizeof(Load1)) == 0, "a 1 ms one refused, nothing moved");
    r = UsbSchedPlace(Load1, 1, 64, 1, 400000, USB_SCHED_FS_LIMIT, &node[8], &mask[8]);
    CHECK(r == USB_OK && node[8] == 7, "an 8 ms one of 400,000 beside the first");
    for (i = 0; i < 8; i++) {
        CHECK(node[i] == 7 + i, "the earlier ones where they were");
    }
    for (i = 0; i < 9; i++) {
        UsbSchedFree(Load1, 1, node[i], mask[i], (i == 8) ? 400000 : 500000);
    }
    CHECK(Sum(Load1, USB_SCHED_FRAMES) == 0, "all given back");

    /* high speed: 1,024-byte endpoints of three transactions, 3 * (20,830 +
       67) = 62,691 ns a microframe: one fits in 100,000, a second not */
    Case = "the microframe's budget";
    memset(Load8, 0, sizeof(Load8));
    w = 3 * UsbSchedBusTime(USB_SPEED_HIGH, FALSE, TRUE, 1024, 67, TRUE);
    CHECK(w == 62691, "62,691 ns");
    r = UsbSchedPlace(Load8, 8, 1, 0xFF, w, USB_SCHED_HS_LIMIT, &node[0], &mask[0]);
    CHECK(r == USB_OK && mask[0] == 0xFF, "every microframe");
    r = UsbSchedPlace(Load8, 8, 1, 0xFF, w, USB_SCHED_HS_LIMIT, &node[1], &mask[1]);
    CHECK(r == USB_ERR_NOBW, "a second refused");
    r = UsbSchedPlace(Load8, 8, 8, 0xFF, 37309, USB_SCHED_HS_LIMIT, &node[1], &mask[1]);
    CHECK(r == USB_OK, "37,309 ns more fits, to the limit");
    r = UsbSchedPlace(Load8, 8, 8, 0xFF, 37309, USB_SCHED_HS_LIMIT, &node[2], &mask[2]);
    CHECK(r == USB_OK && mask[2] != mask[1], "and again in another microframe");
    UsbSchedFree(Load8, 8, node[0], mask[0], w);
    UsbSchedFree(Load8, 8, node[1], mask[1], 37309);
    UsbSchedFree(Load8, 8, node[2], mask[2], 37309);
    CHECK(Sum(Load8, USB_SCHED_FRAMES * 8) == 0, "all given back");
}

static ULONG TtTime[USB_SCHED_FRAMES];
static USHORT TtBytes[USB_SCHED_FRAMES * 8];

static ULONG SumBytes(void)
{
    ULONG s = 0;
    ULONG i;

    for (i = 0; i < USB_SCHED_FRAMES * 8; i++) {
        s += TtBytes[i];
    }
    return s;
}

/* a split interrupt endpoint's charges, as the EHCI core gives them */
static void Interrupt(USB_SPLIT *S, UCHAR Speed, ULONG Bytes)
{
    memset(S, 0, sizeof(*S));
    S->FsTime = UsbSchedBusTime(Speed, FALSE, TRUE, Bytes, 669, TRUE);
    S->FsBytes = (UsbSchedBusTime(Speed, FALSE, TRUE, Bytes, 669, FALSE) * 3 + 1999) / 2000;
    S->SsTime = UsbSchedSplitTime(FALSE, 0, 67);
    S->CsTime = UsbSchedSplitTime(FALSE, Bytes, 67);
}

static void Splits(void)
{
    USB_SPLIT s[12];
    USB_SPLIT iso;
    ULONG copyL[USB_SCHED_FRAMES * 8];
    USHORT copyB[USB_SCHED_FRAMES * 8];
    ULONG i, f;
    int r;

    Case = "split endpoints on one translator";
    memset(Load8, 0, sizeof(Load8));
    memset(TtTime, 0, sizeof(TtTime));
    memset(TtBytes, 0, sizeof(TtBytes));
    /* full-speed 8-byte interrupt: 24 best-case bytes (15,374 ns); four of
       1 ms take start microframes 0, 1, 2, 3, each the one with the most room */
    Interrupt(&s[0], USB_SPEED_FULL, 8);
    CHECK(s[0].FsBytes == 24, "24 bytes: 15,374 * 3 / 2,000 rounded up");
    for (i = 0; i < 4; i++) {
        Interrupt(&s[i], USB_SPEED_FULL, 8);
        r = UsbSchedPlaceSplit(Load8, TtTime, TtBytes, 8, FALSE, &s[i]);
        CHECK(r == USB_OK && s[i].Node == 0, "placed, every frame");
        CHECK(s[i].Smask == (UCHAR)(1 << i) && s[i].Cmask == (UCHAR)(0x1C << i) && s[i].Start == i,
              "start-split in microframe i, complete-splits in i + 2 to i + 4");
    }
    for (i = 0; i < 4; i++) {
        UsbSchedFreeSplit(Load8, TtTime, TtBytes, &s[i]);
    }
    CHECK(Sum(Load8, USB_SCHED_FRAMES * 8) == 0 && Sum(TtTime, USB_SCHED_FRAMES) == 0 && SumBytes() == 0,
          "all given back");

    /* low-speed 8-byte interrupt: 167 bytes, most of a microframe; four of
       1 ms fit, one in each of microframes 0 to 3, a fifth does not: the
       translator full in every microframe a start-split may lead to */
    Case = "a full translator";
    for (i = 0; i < 4; i++) {
        Interrupt(&s[i], USB_SPEED_LOW, 8);
        r = UsbSchedPlaceSplit(Load8, TtTime, TtBytes, 8, FALSE, &s[i]);
        CHECK(r == USB_OK && s[i].Start == i, "a low-speed endpoint in each of microframes 0 to 3");
    }
    CHECK(s[0].FsBytes == 167 && TtBytes[0] == 167 && TtBytes[3] == 167 && TtBytes[4] == 0, "167 bytes each");
    memcpy(copyL, Load8, sizeof(Load8));
    memcpy(copyB, TtBytes, sizeof(TtBytes));
    Interrupt(&s[4], USB_SPEED_LOW, 8);
    r = UsbSchedPlaceSplit(Load8, TtTime, TtBytes, 8, FALSE, &s[4]);
    CHECK(r == USB_ERR_NOBW, "a fifth refused, USB_ERR_NOBW");
    CHECK(memcmp(copyL, Load8, sizeof(Load8)) == 0 && memcmp(copyB, TtBytes, sizeof(TtBytes)) == 0,
          "nothing charged, nothing moved");
    Interrupt(&s[5], USB_SPEED_FULL, 8);
    r = UsbSchedPlaceSplit(Load8, TtTime, TtBytes, 8, FALSE, &s[5]);
    CHECK(r == USB_ERR_NOBW, "a full-speed one of 24 bytes refused too: 21 left in each");
    r = UsbSchedPlaceSplit(Load8, TtTime, TtBytes, 8, TRUE, &s[4]);
    CHECK(r == USB_OK && s[4].Start < 4, "forced: placed over the budget");
    UsbSchedFreeSplit(Load8, TtTime, TtBytes, &s[4]);
    /* a close gives its microframe back; the refused one then takes it */
    UsbSchedFreeSplit(Load8, TtTime, TtBytes, &s[2]);
    Interrupt(&s[4], USB_SPEED_LOW, 8);
    r = UsbSchedPlaceSplit(Load8, TtTime, TtBytes, 8, FALSE, &s[4]);
    CHECK(r == USB_OK && s[4].Start == 2, "after a close, admitted in the microframe it freed");
    CHECK(s[0].Start == 0 && s[1].Start == 1 && s[3].Start == 3, "the others not moved");
    UsbSchedFreeSplit(Load8, TtTime, TtBytes, &s[0]);
    UsbSchedFreeSplit(Load8, TtTime, TtBytes, &s[1]);
    UsbSchedFreeSplit(Load8, TtTime, TtBytes, &s[3]);
    UsbSchedFreeSplit(Load8, TtTime, TtBytes, &s[4]);
    CHECK(Sum(Load8, USB_SCHED_FRAMES * 8) == 0 && Sum(TtTime, USB_SCHED_FRAMES) == 0 && SumBytes() == 0,
          "all given back");

    /* periods of 8 frames: phase and microframe together, the lowest phase
       first; the fifth on phase 1 */
    Case = "split endpoints of 8 ms";
    for (i = 0; i < 6; i++) {
        Interrupt(&s[i], USB_SPEED_LOW, 8);
        r = UsbSchedPlaceSplit(Load8, TtTime, TtBytes, 64, FALSE, &s[i]);
        CHECK(r == USB_OK, "placed");
    }
    CHECK(s[0].Node == 7 && s[3].Node == 7 && s[3].Start == 3, "four on phase 0, microframes 0 to 3");
    CHECK(s[4].Node == 8 && s[4].Start == 0 && s[5].Node == 8 && s[5].Start == 1, "then phase 1");
    for (f = 0; f < USB_SCHED_FRAMES; f++) {
        CHECK(TtTime[f] == ((f % 8 == 0) ? 4 : (f % 8 == 1) ? 2 : 0) * s[0].FsTime, "the frame time of each slot");
    }
    for (i = 0; i < 6; i++) {
        UsbSchedFreeSplit(Load8, TtTime, TtBytes, &s[i]);
    }

    /* the translator's frame time against 90%, apart from its bytes */
    Case = "the translator's frame time";
    memset(&s[0], 0, sizeof(s[0]));
    s[0].FsTime = 500000;
    s[0].FsBytes = 10;
    s[1] = s[0];
    CHECK(UsbSchedPlaceSplit(Load8, TtTime, TtBytes, 8, FALSE, &s[0]) == USB_OK, "500,000 ns");
    CHECK(UsbSchedPlaceSplit(Load8, TtTime, TtBytes, 8, FALSE, &s[1]) == USB_ERR_NOBW, "1,000,000 ns refused");
    UsbSchedFreeSplit(Load8, TtTime, TtBytes, &s[0]);

    /* the high-speed microframes of the splits against 80% */
    Case = "the splits' high-speed time";
    for (f = 0; f < USB_SCHED_FRAMES; f++) {
        Load8[f * 8 + 0] = USB_SCHED_HS_LIMIT - 100;
        Load8[f * 8 + 4] = USB_SCHED_HS_LIMIT - 100;
    }
    Interrupt(&s[0], USB_SPEED_FULL, 8);
    r = UsbSchedPlaceSplit(Load8, TtTime, TtBytes, 8, FALSE, &s[0]);
    CHECK(r == USB_OK && s[0].Smask == 0x08 && s[0].Cmask == 0xE0,
          "microframe 0 full for its start-split, 4 for its complete-splits: start in 3");
    UsbSchedFreeSplit(Load8, TtTime, TtBytes, &s[0]);
    for (f = 0; f < USB_SCHED_FRAMES; f++) {
        Load8[f * 8 + 0] = 0;
        Load8[f * 8 + 4] = 0;
    }
    CHECK(Sum(Load8, USB_SCHED_FRAMES * 8) == 0 && Sum(TtTime, USB_SCHED_FRAMES) == 0 && SumBytes() == 0,
          "all given back");

    /* an isochronous stream charged where its siTDs go, every frame: a
       full-speed OUT of 400 bytes, 412 best-case bytes, 188, 188 and 36 in
       bus microframes 3 to 5 (start-splits in 3 to 5; record 0126); interrupt
       endpoints placed after it avoid the microframes it fills */
    Case = "a split isochronous stream";
    memset(&iso, 0, sizeof(iso));
    iso.FsTime = UsbSchedBusTime(USB_SPEED_FULL, TRUE, FALSE, 400, 669, TRUE);
    iso.FsBytes = (UsbSchedBusTime(USB_SPEED_FULL, TRUE, FALSE, 400, 669, FALSE) * 3 + 1999) / 2000;
    iso.SsTime = UsbSchedSplitTime(TRUE, 188, 67);
    iso.Smask = 0x07;
    CHECK(iso.FsBytes == 412, "412 bytes: 274,513 * 3 / 2,000 rounded up");
    r = UsbSchedPlaceSplit(Load8, TtTime, TtBytes, 0, FALSE, &iso);
    CHECK(r == USB_OK && iso.Node == 0, "charged in every frame");
    CHECK(iso.Start == 3 && iso.Smask == 0x38 && TtBytes[2] == 0 && TtBytes[3] == 188 && TtBytes[4] == 188 &&
          TtBytes[5] == 36 && TtBytes[31 * 8 + 5] == 36, "188, 188, 36 in every frame slot");
    for (i = 0; i < 6; i++) {
        Interrupt(&s[i], USB_SPEED_FULL, 8);
        r = UsbSchedPlaceSplit(Load8, TtTime, TtBytes, 8, FALSE, &s[i]);
        CHECK(r == USB_OK && s[i].Start <= 2, "an interrupt endpoint after it: not in microframe 3");
    }
    CHECK(s[0].Start == 0, "the first where most is left");
    for (i = 0; i < 6; i++) {
        UsbSchedFreeSplit(Load8, TtTime, TtBytes, &s[i]);
    }
    UsbSchedFreeSplit(Load8, TtTime, TtBytes, &iso);
    CHECK(SumBytes() == 0, "the 400-byte stream given back");
    /* the largest: 1,023 bytes, 1,037 best-case bytes, 188 in microframes 0
       to 4 and 97 in 5, within the 1,157 of a frame; a second refused */
    iso.FsBytes = 1037;
    iso.Smask = 0x3F;
    iso.Start = 0;
    r = UsbSchedPlaceSplit(Load8, TtTime, TtBytes, 0, FALSE, &iso);
    CHECK(r == USB_OK && TtBytes[4] == 188 && TtBytes[5] == 97 && TtBytes[6] == 0, "1,037 bytes from microframe 0");
    s[0] = iso;
    r = UsbSchedPlaceSplit(Load8, TtTime, TtBytes, 0, FALSE, &s[0]);
    CHECK(r == USB_ERR_NOBW, "a second refused");
    Interrupt(&s[1], USB_SPEED_FULL, 8);
    CHECK(UsbSchedPlaceSplit(Load8, TtTime, TtBytes, 8, FALSE, &s[1]) == USB_ERR_NOBW,
          "and an interrupt endpoint: microframes 0 to 3 full");
    UsbSchedFreeSplit(Load8, TtTime, TtBytes, &iso);
    /* record 0126: an IN takes the first microframe from which it fits, an
       OUT the last from which its bytes end by Y5; masks and start shifted
       together, all of it given back */
    Case = "split isochronous streams side by side";
    memset(&iso, 0, sizeof(iso));
    iso.FsBytes = 213;
    iso.SsTime = 1000;
    iso.Smask = 0x03;
    memset(&s[0], 0, sizeof(s[0]));
    s[0].FsBytes = 213;
    s[0].CsTime = 1000;
    s[0].Smask = 0x01;
    s[0].Cmask = 0x3C;
    s[1] = s[2] = s[0];
    s[3] = s[4] = iso;
    s[3].FsBytes = 20;
    CHECK(UsbSchedPlaceSplit(Load8, TtTime, TtBytes, 0, FALSE, &iso) == USB_OK && iso.Start == 4 && iso.Smask == 0x30,
          "213 bytes OUT in 4 and 5");
    CHECK(UsbSchedPlaceSplit(Load8, TtTime, TtBytes, 0, FALSE, &s[0]) == USB_OK && s[0].Start == 0 &&
          s[0].Smask == 0x01 && s[0].Cmask == 0x3C, "213 bytes IN in 0 and 1");
    CHECK(UsbSchedPlaceSplit(Load8, TtTime, TtBytes, 0, FALSE, &s[1]) == USB_OK && s[1].Start == 2 &&
          s[1].Smask == 0x04 && s[1].Cmask == 0xF0, "the same again in 2 and 3, complete-splits in 4 to 7");
    CHECK(TtBytes[1] == 25 && TtBytes[2] == 188 && TtBytes[3] == 25 && Load8[7] == 1000, "charged there");
    CHECK(UsbSchedPlaceSplit(Load8, TtTime, TtBytes, 0, FALSE, &s[2]) == USB_ERR_NOBW && s[2].Start == 0 &&
          s[2].Smask == 0x01 && s[2].Cmask == 0x3C, "a third refused, its masks as given");
    CHECK(UsbSchedPlaceSplit(Load8, TtTime, TtBytes, 0, FALSE, &s[3]) == USB_OK && s[3].Start == 5,
          "a small OUT in what is left of 5");
    CHECK(UsbSchedPlaceSplit(Load8, TtTime, TtBytes, 0, FALSE, &s[4]) == USB_ERR_NOBW, "a full one refused");
    CHECK(UsbSchedPlaceSplit(Load8, TtTime, TtBytes, 0, TRUE, &s[4]) == USB_OK && s[4].Start == 0 &&
          s[4].Smask == 0x03, "forced: where it was given");
    for (i = 0; i < 5; i++) {
        if (i != 2) {
            UsbSchedFreeSplit(Load8, TtTime, TtBytes, &s[i]);
        }
    }
    UsbSchedFreeSplit(Load8, TtTime, TtBytes, &iso);
    CHECK(Sum(Load8, USB_SCHED_FRAMES * 8) == 0 && SumBytes() == 0, "all given back");
    memset(&iso, 0, sizeof(iso));
    /* more than a frame's 1,157 bytes never fits, even on an empty one */
    iso.FsBytes = 1158;
    CHECK(UsbSchedPlaceSplit(Load8, TtTime, TtBytes, 0, FALSE, &iso) == USB_ERR_NOBW, "1,158 bytes refused");
    CHECK(Sum(Load8, USB_SCHED_FRAMES * 8) == 0 && Sum(TtTime, USB_SCHED_FRAMES) == 0 && SumBytes() == 0,
          "all given back");

    Case = "split refusals";
    CHECK(UsbSchedPlaceSplit(NULL, TtTime, TtBytes, 8, FALSE, &s[0]) == USB_ERR_PARAM, "no table");
    CHECK(UsbSchedPlaceSplit(Load8, TtTime, TtBytes, 4, FALSE, &s[0]) == USB_ERR_PARAM, "a sub-frame period");
    CHECK(UsbSchedPlaceSplit(Load8, TtTime, TtBytes, 24, FALSE, &s[0]) == USB_ERR_PARAM, "3 frames");
}

static void Log(void)
{
    static HCD_OPS ops;
    static USB_HC hc;
    static USB_DEV dev;
    static USB_PIPE pipe;

    Case = "the log line";
    ops.Name = "ehci";
    hc.Ops = &ops;
    dev.Hc = &hc;
    dev.Index = 7;
    pipe.Dev = &dev;
    pipe.Endpoint = 1;
    pipe.DirIn = 1;
    LogLines = 0;
    UsbSchedLogNoBw(&pipe, FALSE);
    CHECK(LogLines == 1 && strstr(LogLine, "ehci: device 7 endpoint 81:") != NULL && strstr(LogLine, "refused") != NULL,
          "refused: the controller, the device and the endpoint");
    UsbSchedLogNoBw(&pipe, TRUE);
    CHECK(LogLines == 2 && strstr(LogLine, "placed over the budget") != NULL, "a hub's status endpoint");
}

int main(void)
{
    Periods();
    Tree();
    PlaceFrames();
    PlaceUframes();
    BusTimes();
    Limits();
    Splits();
    Log();
    printf("test_sched: %d failures\n", Fails);
    return Fails ? 1 : 0;
}
