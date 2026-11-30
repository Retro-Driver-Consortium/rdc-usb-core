/*
 * test_xhci_snap.c - host test of the layout of the snapshot's HCD region
 * (src/xhci/xhci_snap.c: XhciSnapHcdWords, XhciSnapHcdHead,
 * XhciSnapHcdLocate and XhciSnapHcdFlags), with no controller:
 *
 * - the header words the unit answers, each against the number the region's
 *   format fixes (the version, the sizes in bytes, the counts and the record
 *   sizes), and the words that are readings answered 0;
 * - the offsets into the extension and the tolerance state answered as the
 *   structures' own layout, read from objects here and not from the unit's
 *   constants;
 * - the image's length in words for 0, 1, 4 and 255 root ports, and the
 *   cap at XHCI_MAX_ROOT_PORTS;
 * - where every word of a 4-port image lies (the part, the record and the
 *   word), the boundary words, and every index of the image walked: no gap,
 *   no record or word outside its part, nothing past the end;
 * - the unit's layout constants, each against the format's number, and the
 *   arithmetic its own C_ASSERTs state, re-evaluated at run time with those
 *   constants as operands (a word moved, a record's size or a region's place
 *   changed, the check fails, including a constant XhciSnapHcdHead does not
 *   answer);
 * - a record's flags word from each of its three bits alone and together,
 *   any nonzero value taken as set.
 *
 * xhci_snap.c is compiled into this program unchanged, by #include, as
 * tests/xhci98/test_cmd.c compiles xhci_cmd.c; the region's constants are
 * literals from xhci.h's format, so that the test does not agree with the
 * unit by sharing its names. No register is read and no controller exists.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

/*
 * GCC on the build host: xhci_types.h's XHCI_C_ASSERT takes a condition
 * built from XHCI_FIELD_OFFSET, which casts a member's address; GCC does
 * not fold that to an integer constant, so the typedef's size is a VLA and
 * a file-scope VLA is an error. The unit's own assertions are checked here
 * at run time (test_relations), so the GCC build makes the compile-time
 * copies of this translation unit no-ops; every kit compiler keeps them,
 * and they, not this build, remain the reading of the other headers'
 * assertions. __stdcall is the miniport ABI's calling convention, which GCC
 * on Linux does not know.
 */
#if defined(__GNUC__)
#define __stdcall
#include "xhci_types.h"
#undef XHCI_C_ASSERT
#define XHCI_C_ASSERT(name, cond) struct xhci_assert_##name { int unused_; }
#endif

#include <stdio.h>
#include <string.h>
#include "xhci.h"
#include "xhci_counters.h"
#include "xhci_tol.h"
#include "test_harness.h"

#include "xhci_snap.c"

/* The image's format, in words: the header, one root port, the counters. */
#define HEAD_WORDS      1016UL
#define PORT_WORDS      20UL
#define COUNTER_WORDS   367UL

/* One object of each structure the header names parts of, so that an offset
 * is read from the layout here rather than from the unit's own constant. */
static XHCI_EXTENSION gExt;
static XHCI_TOL_STATE gTol;

static ULONG offExtTol(void)
{
    return (ULONG)((PUCHAR)&gExt.Tol - (PUCHAR)&gExt);
}

static ULONG offExtDelivery(void)
{
    return (ULONG)((PUCHAR)&gExt.EventDelivery - (PUCHAR)&gExt);
}

static ULONG offExtWhy(void)
{
    return (ULONG)((PUCHAR)&gExt.Why - (PUCHAR)&gExt);
}

static ULONG offExtRetry(void)
{
    return (ULONG)((PUCHAR)&gExt.Retry - (PUCHAR)&gExt);
}

static ULONG offTolWindow(void)
{
    return (ULONG)((PUCHAR)&gTol.Window - (PUCHAR)&gTol);
}

static ULONG offTolClock(void)
{
    return (ULONG)((PUCHAR)&gTol.Clock - (PUCHAR)&gTol);
}

static ULONG offTolRoot(void)
{
    return (ULONG)((PUCHAR)&gTol.RootLoc - (PUCHAR)&gTol);
}

static ULONG offTolHub(void)
{
    return (ULONG)((PUCHAR)&gTol.HubLoc - (PUCHAR)&gTol);
}

static ULONG head(ULONG ports, ULONG word)
{
    return XhciSnapHcdHead(ports, word);
}

/* Every header word the unit answers, with 4 root ports. The indices are
 * xhci.h's format's; a word whose value moves fails here. */
static void test_header_words(void)
{
    CHECK_EQ(head(4, 0), 1, "version 1");
    CHECK_EQ(head(4, 1), 4064, "the header in bytes (1016 words)");
    CHECK_EQ(head(4, 2), 4, "the port records");
    CHECK_EQ(head(4, 3), 80, "one port record in bytes (20 words)");
    CHECK_EQ(head(4, 4), 4064, "the first port record's offset");
    CHECK_EQ(head(4, 5), 367, "the counter words");
    CHECK_EQ(head(4, 6), (1016UL + 4UL * 20UL) * 4UL,
             "the first counter's offset");
    CHECK_EQ(head(4, 7), 8, "the note budget");

    CHECK_EQ(head(4, 8), offExtTol(), "the tolerance state's offset");
    CHECK_EQ(head(4, 9), (ULONG)sizeof(XHCI_TOL_STATE),
             "the tolerance state's size");
    CHECK_EQ(head(4, 10), (ULONG)(sizeof(XHCI_TOL_STATS) / sizeof(ULONG)),
             "the tolerance counters in words");
    CHECK_EQ(head(4, 11), offTolWindow(), "the window's offset");
    CHECK_EQ(head(4, 12), offTolClock(), "the clock's offset");
    CHECK_EQ(head(4, 13), (ULONG)sizeof(XHCI_TOL_LOC),
             "one location's size");
    CHECK_EQ(head(4, 14), offTolRoot(), "the root locations' offset");
    CHECK_EQ(head(4, 15), 255, "one per root port, the maximum");
    CHECK_EQ(head(4, 16), offTolHub(), "the hub locations' offset");
    CHECK_EQ(head(4, 17), 224, "sixteen hubs of fourteen ports");
    CHECK_EQ(head(4, 18), 14, "a hub object's ports");
    CHECK_EQ(head(4, 19), 0, "the terminal value is a reading");

    CHECK_EQ(head(4, 20), 27, "the routing record in words");
    CHECK_EQ(head(4, 48), 59, "the transfer readings' count-word");
    CHECK_EQ(head(4, 49), 2, "the class driver records");
    CHECK_EQ(head(4, 50), 46, "one class driver record in words");
    CHECK_EQ(head(4, 202), offExtDelivery(),
             "the event delivery's offset");
    CHECK_EQ(head(4, 203), 6, "the event delivery's words");
    CHECK_EQ(head(4, 204), 32, "the stage 2 counters");
    CHECK_EQ(head(4, 240), 8, "the selective suspend records");
    CHECK_EQ(head(4, 241), 8, "one selective suspend record in words");
    CHECK_EQ(head(4, 306), 32, "the transport records");
    CHECK_EQ(head(4, 307), 10, "one transport record in words");
    CHECK_EQ(head(4, 308), 309, "the first transport record's word");
    CHECK_EQ(head(4, 629), 32, "the identification places");
    CHECK_EQ(head(4, 630), 5, "one identification place in words");
    CHECK_EQ(head(4, 631), 632, "the first place's word");
    CHECK_EQ(head(4, 792), 4, "the isochronous records");
    CHECK_EQ(head(4, 793), 16, "one isochronous record in words");
    CHECK_EQ(head(4, 794), 796, "the first isochronous record's word");
    CHECK_EQ(head(4, 795), 0, "the event ring's count is a reading");
    CHECK_EQ(head(4, 860), 2, "the failure records");
    CHECK_EQ(head(4, 861), 33, "one failure record in words");
    CHECK_EQ(head(4, 862), 863, "the first failure record's word");
    CHECK_EQ(head(4, 929), 2, "the failure times' records");
    CHECK_EQ(head(4, 930), 10, "one failure time's record in words");
    CHECK_EQ(head(4, 931), 932, "the first record's word");
    CHECK_EQ(head(4, 952), offExtWhy(), "the reset reasons' offset");
    CHECK_EQ(head(4, 953), (ULONG)sizeof(XHCI_TOL_WHY),
             "the reset reasons' size");
    CHECK_EQ(head(4, 954), offExtRetry(), "the retry state's offset");
    CHECK_EQ(head(4, 955), (ULONG)sizeof(XHCI_TOL_RETRY),
             "the retry state's size");
    CHECK_EQ(head(4, 956), 58, "the port switchover record's words");
    CHECK_EQ(head(4, 957), 0, "the switchover write is a reading");
    CHECK_EQ(head(4, 958), 0, "the switchover record is a reading");
    CHECK_EQ(head(4, 1016), 0, "one past the header");
    CHECK_EQ(head(4, 0xFFFFFFFFUL), 0, "a word far past the header");
}

/* The words the format leaves to the door (hcd_door.c) are readings, not
 * layout: the unit answers 0 for each of them. */
static void test_reading_words(void)
{
    static const ULONG reading[] = {
        19, 21, 30, 47, 51, 60, 109, 110, 120, 201,
        205, 220, 236, 237, 238, 239, 242, 290, 305, 309,
        400, 628, 632, 700, 791, 795, 800, 859, 863, 900,
        928, 932, 951, 957, 958, 959, 1000, 1015
    };
    ULONG i;

    for (i = 0; i < sizeof(reading) / sizeof(reading[0]); i++) {
        CHECK_EQ(head(4, reading[i]), 0, "a reading word answers 0");
    }
}

/* The image's length: the header, one record per root port, the counters;
 * no more root ports than XHCI_MAX_ROOT_PORTS. */
static void test_words(void)
{
    CHECK_EQ(XhciSnapHcdWords(0), 1016UL + 367UL, "no port");
    CHECK_EQ(XhciSnapHcdWords(1), 1016UL + 20UL + 367UL, "one port");
    CHECK_EQ(XhciSnapHcdWords(4), 1463, "four ports");
    CHECK_EQ(XhciSnapHcdWords(255), 6483, "255 ports, the maximum");
    CHECK_EQ(XhciSnapHcdWords(256), XhciSnapHcdWords(255),
             "256 held to the maximum");
    CHECK_EQ(XhciSnapHcdWords(0xFFFFFFFFUL), XhciSnapHcdWords(255),
             "a huge count held to the maximum");

    CHECK_EQ(head(0, 2), 0, "no port named");
    CHECK_EQ(head(256, 2), 255, "the port count held to the maximum");
    CHECK_EQ(head(256, 6), (1016UL + 255UL * 20UL) * 4UL,
             "the counters' offset held to the maximum");
    CHECK_EQ(head(0, 6), 1016UL * 4UL, "the counters follow the header");
}

/* One word's place. */
static void locateCase(ULONG ports, ULONG index, ULONG wantPart,
                       ULONG wantRecord, ULONG wantWord, const char *what)
{
    ULONG record = 0xDEADBEEFUL;
    ULONG word = 0xDEADBEEFUL;
    ULONG part;

    part = XhciSnapHcdLocate(ports, index, &record, &word);
    CHECK_EQ(part, wantPart, what);
    CHECK_EQ(record, wantRecord, what);
    CHECK_EQ(word, wantWord, what);
}

static void test_locate(void)
{
    locateCase(4, 0, 0, 0, 0, "the first header word");
    locateCase(4, 1015, 0, 0, 1015, "the last header word");
    locateCase(4, 1016, 1, 0, 0, "port 0's first word");
    locateCase(4, 1017, 1, 0, 1, "port 0's second word");
    locateCase(4, 1035, 1, 0, 19, "port 0's last word");
    locateCase(4, 1036, 1, 1, 0, "port 1's first word");
    locateCase(4, 1095, 1, 3, 19, "port 3's last word");
    locateCase(4, 1096, 2, 0, 0, "counter 0");
    locateCase(4, 1462, 2, 0, 366, "the last counter");
    locateCase(4, 1463, 3, 0, 0, "one past the image");
    locateCase(4, 0xFFFFFFFFUL, 3, 0, 0, "far past the image");

    locateCase(0, 1015, 0, 0, 1015, "no port: the last header word");
    locateCase(0, 1016, 2, 0, 0, "no port: counter 0");
    locateCase(0, 1382, 2, 0, 366, "no port: the last counter");
    locateCase(0, 1383, 3, 0, 0, "no port: one past the image");

    locateCase(255, 6115, 1, 254, 19, "255 ports: the last port's last word");
    locateCase(255, 6116, 2, 0, 0, "255 ports: counter 0");
    locateCase(255, 6482, 2, 0, 366, "255 ports: the last counter");
    locateCase(255, 6483, 3, 0, 0, "255 ports: one past the image");
    locateCase(300, 6116, 2, 0, 0, "300 held to the maximum");
    locateCase(300, 6483, 3, 0, 0, "300 held: one past the image");
}

/* Every index of an image lies somewhere; each part is filled exactly, in
 * order: the header, the ports, the counters. */
static void walkImage(ULONG ports, const char *what)
{
    ULONG total;
    ULONG i;
    ULONG part;
    ULONG record;
    ULONG word;
    ULONG inHead;
    ULONG inPort;
    ULONG inCounters;

    total = XhciSnapHcdWords(ports);
    inHead = 0;
    inPort = 0;
    inCounters = 0;
    for (i = 0; i < total; i++) {
        part = XhciSnapHcdLocate(ports, i, &record, &word);
        CHECK(part != 3, what);
        if (part == 0) {
            CHECK_EQ(record, 0, what);
            CHECK_EQ(word, i, what);
            inHead++;
        } else if (part == 1) {
            CHECK(record < ports, what);
            CHECK(word < 20, what);
            CHECK_EQ(record * 20 + word, i - 1016UL, what);
            inPort++;
        } else if (part == 2) {
            CHECK_EQ(record, 0, what);
            CHECK(word < 367, what);
            CHECK_EQ(word, i - 1016UL - ports * 20UL, what);
            inCounters++;
        }
    }
    CHECK_EQ(inHead, 1016, what);
    CHECK_EQ(inPort, ports * 20UL, what);
    CHECK_EQ(inCounters, 367, what);
    CHECK_EQ(XhciSnapHcdLocate(ports, total, &record, &word), 3, what);
}

static void test_walk(void)
{
    walkImage(0, "an image of no port");
    walkImage(4, "an image of four ports");
    walkImage(255, "an image of 255 ports");
}

/* The unit's layout constants, each against the number xhci.h's format
 * fixes. The unit's own XHCI_C_ASSERTs name these, but the GCC build makes
 * them no-ops, and a constant can move unseen: XhciSnapHcdHead does not
 * answer XHCI_SNAPSHOT_HCD_XSTAT_AT at all, so from 51 to 52 it would reach
 * the run with nothing to say so. Here the constant itself is the operand
 * and the format's number the expectation. */
static void test_layout_constants(void)
{
    /* The header's fixed words. */
    CHECK_EQ(XHCI_SNAPSHOT_HCD_VERSION_AT, 0, "the version's word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_HEAD_BYTES, 1, "the header's size word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_PORTS, 2, "the port count's word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_PORT_BYTES, 3, "a record's size word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_PORTS_AT, 4, "the first record's offset word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_COUNTERS, 5, "the counter count's word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_COUNTERS_AT, 6,
             "the first counter's offset word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_NOTE_BUDGET, 7, "the note budget's word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_TOL_AT, 8, "the tolerance state's offset word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_TOL_BYTES, 9, "the tolerance size's word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_TOL_STATS, 10,
             "the tolerance counters' word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_TOL_WINDOW_AT, 11, "the window's word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_TOL_CLOCK_AT, 12, "the clock's word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_TOL_LOC_BYTES, 13, "a location's size word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_TOL_ROOT_AT, 14, "the root places' word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_TOL_ROOT_LOCS, 15, "the root places' count");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_TOL_HUB_AT, 16, "the hub places' word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_TOL_HUB_LOCS, 17, "the hub places' count");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_TOL_HUB_PORTS, 18, "a hub object's ports");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_TERMINAL, 19, "the terminal word");

    /* The routing record, then the transfer readings and telemetry. */
    CHECK_EQ(XHCI_SNAPSHOT_HCD_PIRQ_WORDS, 20, "the routing record's word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_PIRQ_AT, 21, "the routing record's offset");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_PIRQ_COUNT, 27, "the routing record's words");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_XSTAT_WORDS, 48,
             "the transfer readings' start");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_TELE_RECORDS, 49, "the class driver count");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_TELE_WORDS, 50, "a class driver record's words");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_XSTAT_AT, 51, "the transfer readings' offset");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_XSTAT_COUNT, 59, "the transfer readings' words");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_TELE_AT, 110, "the first class record's word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_TELE_COUNT, 2, "the class driver records");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_TELE_RECORD_WORDS, 46,
             "one class driver record's words");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_TELE_END, 202, "the class records' end");

    /* The delivery, then stage 2. */
    CHECK_EQ(XHCI_SNAPSHOT_HCD_DELIVERY_AT, 202,
             "the event delivery's offset");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_DELIVERY_WORDS, 203, "the delivery's words");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_DELIVERY_COUNT, 6, "the delivery's six words");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_XPIPE_WORDS, 204, "stage 2's start");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_XPIPE_AT, 205, "stage 2's offset");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_XPIPE_COUNT, 32, "stage 2's words");

    /* Selective suspend's three DNCTRL words and its records. */
    CHECK_EQ(XHCI_SNAPSHOT_HCD_DNCTRL_LIVE, 237, "DNCTRL live's word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_DNCTRL_ENABLES, 238, "the enables' word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_DNCTRL_READBACK, 239, "the read-back's word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_SUSP_RECORDS, 240, "the device records' word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_SUSP_WORDS, 241, "a record's size word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_SUSP_AT, 242, "the first record's word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_SUSP_COUNT, 8, "the device records");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_SUSP_RECORD_WORDS, 8, "one record's words");

    /* The transport records. */
    CHECK_EQ(XHCI_SNAPSHOT_HCD_XPORT_RECORDS, 306, "the transport records");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_XPORT_WORDS, 307, "a record's size word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_XPORT_FIRST, 308, "the first record's word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_XPORT_AT, 309, "the records' offset");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_XPORT_COUNT, 32, "the transport records");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_X_RECORD_WORDS, 10, "one record's words");

    /* The identification places. */
    CHECK_EQ(XHCI_SNAPSHOT_HCD_IDPLACE_RECORDS, 629, "the places' word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_IDPLACE_WORDS, 630, "a place's size word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_IDPLACE_FIRST, 631, "the first place's word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_IDPLACE_AT, 632, "the places' offset");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_IDPLACE_COUNT, 32, "the places");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_IP_RECORD_WORDS, 5, "one place's words");

    /* The isochronous records and the event ring's count. */
    CHECK_EQ(XHCI_SNAPSHOT_HCD_ISOP_RECORDS, 792, "the records' word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_ISOP_WORDS, 793, "a record's size word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_ISOP_FIRST, 794, "the first record's word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_EVT_TRBS, 795, "the event ring's count word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_ISOP_AT, 796, "the records' offset");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_ISOP_COUNT, 4, "the isochronous records");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_IO_RECORD_WORDS, 16, "one record's words");

    /* The failure records and times. */
    CHECK_EQ(XHCI_SNAPSHOT_HCD_UFAIL_RECORDS, 860, "the failures' word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_UFAIL_WORDS, 861, "a record's size word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_UFAIL_FIRST, 862, "the first record's word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_UFAIL_AT, 863, "the failures' offset");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_UFAIL_COUNT, 2, "the failure records");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_UFAIL_RECORD_WORDS, 33, "one record's words");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_UTIME_RECORDS, 929, "the times' word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_UTIME_WORDS, 930, "a record's size word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_UTIME_FIRST, 931, "the first record's word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_UTIME_AT, 932, "the times' offset");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_UTIME_RECORD_WORDS, 10, "one record's words");

    /* The reasons, the retry state and the switchover record. */
    CHECK_EQ(XHCI_SNAPSHOT_HCD_WHY_AT, 952, "the reasons' offset");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_WHY_BYTES, 953, "the reasons' size word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_RETRY_AT, 954, "the retry's offset");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_RETRY_BYTES, 955, "the retry's size word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_PSW_WORDS, 956, "the record's words");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_PSW_WRITE, 957, "the write's word");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_PSW_AT, 958, "the record's offset");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_PSW_COUNT, 58, "the record's words");

    /* The image's parts. */
    CHECK_EQ(XHCI_SNAPSHOT_HCD_HEAD_WORDS, 1016, "the header's words");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_PORT_WORDS, 20, "one port record's words");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_COUNTER_WORDS, 367, "the counter words");
}

/* The unit's own XHCI_C_ASSERTs, re-evaluated at run time: each is the
 * assertion's condition with the unit's constants as operands and the
 * format's numbers as the expectation (the GCC build makes the compile-time
 * copies no-ops). A constant moved alone fails here even where the
 * arithmetic between two constants would still add up. */
static void test_relations(void)
{
    /* xhci_snap_hcd_pirq: the routing record whole, after its count. */
    CHECK_EQ(sizeof(XHCI_PIRQ_STATE), 27UL * sizeof(ULONG),
             "the routing record is 27 words");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_PIRQ_AT + XHCI_SNAPSHOT_HCD_PIRQ_COUNT, 48UL,
             "the routing record ends the readings' start");

    /* xhci_snap_hcd_xstat: the readings, the class records, the delivery. */
    CHECK_EQ(XHCI_SNAPSHOT_HCD_XSTAT_COUNT, 59UL,
             "the readings' count is the format's");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_XSTAT_AT + XHCI_SNAPSHOT_HCD_XSTAT_COUNT,
             110UL, "the readings end where the records begin");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_TELE_AT +
                 XHCI_SNAPSHOT_HCD_TELE_COUNT *
                     XHCI_SNAPSHOT_HCD_TELE_RECORD_WORDS,
             202UL, "the records end where the delivery begins");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_DELIVERY_AT, 202UL,
             "the delivery begins where the records end");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_TELE_END, 202UL, "the records' end");

    /* xhci_snap_hcd_delivery: six contiguous extension words, then stage 2. */
    CHECK_EQ((ULONG)((PUCHAR)&gExt.LineRetireState - (PUCHAR)&gExt),
             offExtDelivery() + (XHCI_SNAPSHOT_HCD_DELIVERY_COUNT - 1) * 4UL,
             "the delivery's six words are contiguous in the extension");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_DELIVERY_WORDS + 1, 204UL,
             "the delivery's two words precede stage 2");

    /* xhci_snap_hcd_xpipe: stage 2 whole, after the delivery. */
    CHECK_EQ(sizeof(XHCI_XPIPE_STATS),
             XHCI_XPIPE_STATS_WORDS * sizeof(ULONG),
             "stage 2 is its words in bytes");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_XPIPE_COUNT, 32UL,
             "stage 2's count is the format's");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_XPIPE_AT + XHCI_SNAPSHOT_HCD_XPIPE_COUNT,
             237UL, "stage 2 ends where DNCTRL's words begin");

    /* xhci_snap_hcd_susp: the three DNCTRL words, the count, the records. */
    CHECK_EQ(XHCI_SNAPSHOT_HCD_DNCTRL_LIVE + 1, 238UL,
             "DNCTRL live, then the enables");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_DNCTRL_ENABLES + 1, 239UL,
             "the enables, then the read-back");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_DNCTRL_READBACK + 1, 240UL,
             "the read-back, then the records");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_SUSP_RECORDS + 1, 241UL,
             "the records, then one record's words");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_SUSP_WORDS + 1, 242UL,
             "one record's words, then the first record");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_SUSP_LAST + 1, 8UL,
             "one selective suspend record is eight words");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_SUSP_AT +
                 XHCI_SNAPSHOT_HCD_SUSP_COUNT *
                     XHCI_SNAPSHOT_HCD_SUSP_RECORD_WORDS,
             306UL, "eight records of eight words");

    /* xhci_snap_hcd_xport: three words, then the transport records. */
    CHECK_EQ(XHCI_SNAPSHOT_HCD_XPORT_RECORDS, 306UL,
             "the records begin where selective suspend ends");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_XPORT_RECORDS + 1, 307UL,
             "the records, then one record's words");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_XPORT_WORDS + 1, 308UL,
             "one record's words, then the first record");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_XPORT_FIRST + 1, 309UL,
             "the record's word, then its index");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_X_COUNT + 1, 10UL,
             "one transport record is ten words");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_XPORT_AT +
                 XHCI_SNAPSHOT_HCD_XPORT_COUNT *
                     XHCI_SNAPSHOT_HCD_X_RECORD_WORDS,
             629UL, "32 records of ten words");

    /* xhci_snap_hcd_idplace: three words, then the places. */
    CHECK_EQ(XHCI_SNAPSHOT_HCD_IDPLACE_RECORDS + 1, 630UL,
             "the places, then one place's words");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_IDPLACE_WORDS + 1, 631UL,
             "one place's words, then the first place");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_IDPLACE_FIRST + 1, 632UL,
             "the place's word, then its index");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_IP_IDFAILS + 1, 5UL,
             "one place is five words");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_IDPLACE_AT +
                 XHCI_SNAPSHOT_HCD_IDPLACE_COUNT *
                     XHCI_SNAPSHOT_HCD_IP_RECORD_WORDS,
             792UL, "32 places of five words");

    /* xhci_snap_hcd_isop: four words, then the isochronous records. */
    CHECK_EQ(XHCI_SNAPSHOT_HCD_ISOP_RECORDS + 1, 793UL,
             "the records, then one record's words");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_ISOP_WORDS + 1, 794UL,
             "one record's words, then the first record");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_ISOP_FIRST + 1, 795UL,
             "the record's word, then the event ring's count");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_EVT_TRBS + 1, 796UL,
             "the count, then the first record");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_IO_DRYAT + 1, 16UL,
             "one isochronous record is sixteen words");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_ISOP_AT +
                 XHCI_SNAPSHOT_HCD_ISOP_COUNT *
                     XHCI_SNAPSHOT_HCD_IO_RECORD_WORDS,
             860UL, "four records of sixteen words");

    /* xhci_snap_hcd_ufail: three words, then the failure records. */
    CHECK_EQ(XHCI_SNAPSHOT_HCD_UFAIL_RECORDS + 1, 861UL,
             "the records, then one record's words");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_UFAIL_WORDS + 1, 862UL,
             "one record's words, then the first record");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_UFAIL_FIRST + 1, 863UL,
             "the record's word, then its index");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_UFAIL_AT +
                 XHCI_SNAPSHOT_HCD_UFAIL_COUNT *
                     XHCI_SNAPSHOT_HCD_UFAIL_RECORD_WORDS,
             929UL, "two records of 33 words");

    /* xhci_snap_hcd_utime: three words, then the failure times. */
    CHECK_EQ(XHCI_SNAPSHOT_HCD_UTIME_RECORDS + 1, 930UL,
             "the records, then one record's words");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_UTIME_WORDS + 1, 931UL,
             "one record's words, then the first record");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_UTIME_FIRST + 1, 932UL,
             "the record's word, then its index");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_UT_ATA + 1, 10UL,
             "one failure time's record is ten words");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_UTIME_AT +
                 XHCI_SNAPSHOT_HCD_UFAIL_COUNT *
                     XHCI_SNAPSHOT_HCD_UTIME_RECORD_WORDS,
             952UL, "two records of ten words");

    /* xhci_snap_hcd_why: the reasons' two words, then the retry's two. */
    CHECK_EQ(XHCI_SNAPSHOT_HCD_WHY_AT + 1, 953UL,
             "the reasons' offset, then their size");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_WHY_BYTES + 1, 954UL,
             "the reasons' size, then the retry's offset");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_RETRY_AT + 1, 955UL,
             "the retry's offset, then its size");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_RETRY_BYTES + 1, 956UL,
             "the retry's size, then the record's words");

    /* xhci_snap_hcd_psw: two words, then the switchover record. */
    CHECK_EQ(XHCI_SNAPSHOT_HCD_PSW_WORDS + 1, 957UL,
             "the record's words, then its write");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_PSW_WRITE + 1, 958UL,
             "the write, then the record");
    CHECK_EQ(XHCI_SNAPSHOT_HCD_PSW_AT + XHCI_SNAPSHOT_HCD_PSW_COUNT, 1016UL,
             "the record ends the header");

    /* xhci_snap_hcd_counters: the counter block whole, word for word. */
    CHECK_EQ(sizeof(XHCIHC_COUNTERS),
             XHCI_SNAPSHOT_HCD_COUNTER_WORDS * sizeof(ULONG),
             "the counter block is 367 words");

    /* The structures the offsets name, in words where the format says so. */
    CHECK_EQ((ULONG)sizeof(XHCIHC_COUNTERS), 367UL * 4UL,
             "the counter block is 367 words");
    CHECK_EQ((ULONG)sizeof(XHCI_PIRQ_STATE), 27UL * 4UL,
             "the routing record is 27 words");
    CHECK_EQ((ULONG)sizeof(XHCI_XPIPE_STATS), 32UL * 4UL,
             "stage 2 is 32 words");
    CHECK_EQ((ULONG)sizeof(XHCI_XSTAT), 59UL * 4UL,
             "the transfer readings are 59 words");
    CHECK_EQ((ULONG)(sizeof(XHCI_TOL_STATS) / sizeof(ULONG)), 304,
             "the tolerance counters are 304 words");
    CHECK_EQ((ULONG)sizeof(XHCI_TOL_LOC), 32, "one location is 32 bytes");
    CHECK_EQ((ULONG)sizeof(XHCI_TOL_WHY), 352, "the reasons are 352 bytes");
    CHECK_EQ((ULONG)sizeof(XHCI_TOL_RETRY), 208, "the retry is 208 bytes");
    CHECK_EQ((ULONG)sizeof(XHCI_TOL_STATE), 16608,
             "the tolerance state is 16,608 bytes");
}

/* The flags word: each bit alone, then together, and any nonzero value set. */
static void test_flags(void)
{
    CHECK_EQ(XhciSnapHcdFlags(0, 0, 0), 0, "nothing");
    CHECK_EQ(XhciSnapHcdFlags(1, 0, 0), 1, "set aside by the settle");
    CHECK_EQ(XhciSnapHcdFlags(0, 1, 0), 2, "a warm reset in flight");
    CHECK_EQ(XhciSnapHcdFlags(0, 0, 1), 4, "PORTSC read all ones");
    CHECK_EQ(XhciSnapHcdFlags(1, 1, 0), 3, "the first two");
    CHECK_EQ(XhciSnapHcdFlags(1, 0, 1), 5, "the first and the third");
    CHECK_EQ(XhciSnapHcdFlags(0, 1, 1), 6, "the second and the third");
    CHECK_EQ(XhciSnapHcdFlags(1, 1, 1), 7, "all three");
    CHECK_EQ(XhciSnapHcdFlags(5, 7, 9), 7, "any nonzero value is set");
    CHECK_EQ(XhciSnapHcdFlags(0, 0, 9), 4, "a value's bit alone");
}

int main(void)
{
    memset(&gExt, 0, sizeof(gExt));
    memset(&gTol, 0, sizeof(gTol));
    test_header_words();
    test_reading_words();
    test_words();
    test_locate();
    test_walk();
    test_layout_constants();
    test_relations();
    test_flags();

    printf("test_xhci_snap: %d checks, %d failures\n", checks, failures);
    return failures;
}
