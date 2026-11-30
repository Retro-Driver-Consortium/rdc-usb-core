/*
 * test_xhci_whyrec.c - host test of a reset request's reason record
 * (src/xhci/xhci_whyrec.c, hcdSvcRecordRecLocked), with no controller:
 *
 * - a request that begins a recovery is counted by its reason and kept in
 *   the reason ring whole: the reason, the extra byte, the slot, the root
 *   port, the route, the VID:PID, the tolerance clock and the recoveries
 *   begun before it; the ring's latch is cleared and one note is logged,
 *   with the reason in 31:24, the root port in 23:16, the slot in 15:8 and
 *   the extra byte in 7:0;
 * - a request that does not begin a recovery is counted and not kept: the
 *   ring, its count, its next slot and its latch stay as they were, and
 *   nothing is logged;
 * - the extra byte and the root port are held to 8 bits each, the slot and
 *   the other fields copied whole;
 * - a reason outside the defined codes is counted as XHCI_WHY_NONE and kept
 *   as that code, while the note carries the request's own low byte;
 * - the clock and the recovery count are the extension's at the call;
 * - the ring holds the last four records, the fifth overwriting the oldest,
 *   its count never above four, and its next slot taken modulo four;
 * - a not-kept request after kept ones changes none of them.
 *
 * xhci_whyrec.c is compiled into this program unchanged, by #include, as
 * tests/xhci98/test_tol.c compiles its subject; the reason ring it calls is
 * the real one, src/xhci/xhci_tol.c, linked. The log is this program's
 * recorder: the unit's only other outward call. No register is read and no
 * controller exists.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

/*
 * GCC on the build host: xhci_types.h's XHCI_C_ASSERT takes a condition
 * built from XHCI_FIELD_OFFSET, which casts a member's address; GCC does
 * not fold that to an integer constant, so the typedef's size is a VLA and
 * a file-scope VLA is an error. The GCC build makes the compile-time copies
 * of this translation unit no-ops; every kit compiler keeps them, and they
 * remain the reading of the headers' other assertions. __stdcall is the
 * miniport ABI's calling convention, which GCC on Linux does not know.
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
#include "xhci_hw.h"
#include "xhci_tol.h"
#include "xhci_whyrec.h"
#include "test_harness.h"

#include "xhci_whyrec.c"

/* The log, recorded: the note the unit makes of a request that begins a
 * recovery (XhciLogNoteLocked, xhci_cmd.c's, which this program answers). */
static ULONG logCalls;
static const char *logLabel;
static ULONG logValue;

VOID XhciLogNoteLocked(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (VOID)ext;
    logCalls++;
    logLabel = label;
    logValue = value;
}

static XHCI_EXTENSION gExt;
static XHCI_RESET_REC gPlace;

/* A start's extension with the ring cleared; the log cleared too. */
static void reset(void)
{
    memset(&gExt, 0, sizeof(gExt));
    XhciTolWhyInit(&gExt.Why);
    gExt.Tol.Clock = 77;
    gExt.RecoveryAttempts = 9;
    memset(&gPlace, 0, sizeof(gPlace));
    logCalls = 0;
    logLabel = NULL;
    logValue = 0;
}

static void place(ULONG reason, ULONG extra, ULONG slot, ULONG rootPort,
                  ULONG route, ULONG vidPid)
{
    gPlace.Reason = reason;
    gPlace.Extra = extra;
    gPlace.Slot = slot;
    gPlace.RootPort = rootPort;
    gPlace.Route = route;
    gPlace.VidPid = vidPid;
}

/* One kept record's fields, at ring slot `at`. */
static void checkRecord(ULONG at, ULONG reason, ULONG extra, ULONG slot,
                        ULONG rootPort, ULONG route, ULONG vidPid,
                        ULONG clock, ULONG recoveries, const char *what)
{
    CHECK_EQ(gExt.Why.Rec[at].Reason, reason, what);
    CHECK_EQ(gExt.Why.Rec[at].Extra, extra, what);
    CHECK_EQ(gExt.Why.Rec[at].Slot, slot, what);
    CHECK_EQ(gExt.Why.Rec[at].RootPort, rootPort, what);
    CHECK_EQ(gExt.Why.Rec[at].Route, route, what);
    CHECK_EQ(gExt.Why.Rec[at].VidPid, vidPid, what);
    CHECK_EQ(gExt.Why.Rec[at].Clock, clock, what);
    CHECK_EQ(gExt.Why.Rec[at].Recoveries, recoveries, what);
}

static void test_kept(void)
{
    reset();
    place(5, 0x2A, 3, 4, 0x00120034UL, 0x12345678UL);
    gExt.Why.Latched = 3;

    hcdSvcRecordRecLocked(&gExt, 5, 0x2A, &gPlace, 1);

    CHECK_EQ(gExt.Why.Counts[5], 1, "counted by its reason");
    CHECK_EQ(gExt.Why.Counts[0], 0, "and not as none");
    CHECK_EQ(gExt.Why.Kept, 1, "one record kept");
    CHECK_EQ(gExt.Why.Next, 1, "the next slot is the second");
    checkRecord(0, 5, 0x2A, 3, 4, 0x00120034UL, 0x12345678UL, 77, 9,
                "the record kept whole");
    CHECK_EQ(gExt.Why.Latched, 0, "a newer recovery clears the latch");
    CHECK_EQ(logCalls, 1, "one note logged");
    CHECK(logLabel != NULL && strcmp(logLabel, "ctrl.failed.why") == 0,
          "the note is ctrl.failed.why");
    CHECK_EQ(logValue, 0x0504032AUL,
             "the note is reason:port:slot:extra");
}

static void test_not_kept(void)
{
    reset();
    place(6, 0x11, 7, 8, 0x00000009UL, 0x000A000BUL);
    gExt.Why.Latched = 3;

    hcdSvcRecordRecLocked(&gExt, 6, 0x11, &gPlace, 0);

    CHECK_EQ(gExt.Why.Counts[6], 1, "counted all the same");
    CHECK_EQ(gExt.Why.Kept, 0, "nothing kept");
    CHECK_EQ(gExt.Why.Next, 0, "the next slot is still the first");
    CHECK_EQ(gExt.Why.Rec[0].Reason, 0, "the ring is untouched");
    CHECK_EQ(gExt.Why.Rec[0].Clock, 0, "the ring's clock is untouched");
    CHECK_EQ(gExt.Why.Latched, 3, "the latch is not the request's to clear");
    CHECK_EQ(logCalls, 0, "nothing logged");
}

/* A request counted twice, kept once. */
static void test_counted_and_kept(void)
{
    reset();
    place(7, 1, 1, 1, 0, 0);
    hcdSvcRecordRecLocked(&gExt, 7, 1, &gPlace, 0);
    hcdSvcRecordRecLocked(&gExt, 7, 1, &gPlace, 1);
    CHECK_EQ(gExt.Why.Counts[7], 2, "both requests counted");
    CHECK_EQ(gExt.Why.Kept, 1, "one kept");
    CHECK_EQ(gExt.Why.Next, 1, "one slot used");
    CHECK_EQ(logCalls, 1, "one note");
}

/* The extra byte and the root port held to 8 bits; the slot, route and
 * VID:PID copied whole. */
static void test_masks(void)
{
    reset();
    place(5, 0x1FF, 0x1FF, 0x1234, 0xFFFFFFFFUL, 0xFFFFFFFFUL);
    hcdSvcRecordRecLocked(&gExt, 5, 0x1FF, &gPlace, 1);

    CHECK_EQ(gExt.Why.Rec[0].Extra, 0xFF, "the extra byte held to 8 bits");
    CHECK_EQ(gExt.Why.Rec[0].RootPort, 0x34, "the root port held to 8 bits");
    CHECK_EQ(gExt.Why.Rec[0].Slot, 0x1FF, "the slot copied whole");
    CHECK_EQ(gExt.Why.Rec[0].Route, 0xFFFFFFFFUL, "the route copied whole");
    CHECK_EQ(gExt.Why.Rec[0].VidPid, 0xFFFFFFFFUL, "the VID:PID copied whole");
    CHECK_EQ(logValue, 0x0534FFFFUL,
             "the note carries the masked port, slot and extra");
}

/* A code no reason names: counted and kept as XHCI_WHY_NONE, the note made
 * from the request's own low byte. */
static void test_unknown_reason(void)
{
    reset();
    place(25, 0x5A, 2, 1, 0, 0);
    hcdSvcRecordRecLocked(&gExt, 25, 0x5A, &gPlace, 1);
    CHECK_EQ(gExt.Why.Counts[0], 1, "counted as none");
    CHECK_EQ(gExt.Why.Counts[25], 0, "not counted past the codes");
    CHECK_EQ(gExt.Why.Kept, 1, "kept");
    CHECK_EQ(gExt.Why.Rec[0].Reason, 0, "kept as none");
    CHECK_EQ(logValue, 0x1901025AUL, "the note names the request's code");

    reset();
    place(0xFFFFFFFFUL, 0, 0, 0, 0, 0);
    hcdSvcRecordRecLocked(&gExt, 0xFFFFFFFFUL, 0, &gPlace, 1);
    CHECK_EQ(gExt.Why.Counts[0], 1, "a huge code counted as none");
    CHECK_EQ(gExt.Why.Rec[0].Reason, 0, "a huge code kept as none");
    CHECK_EQ(logValue, 0xFF000000UL, "the note's low byte of a huge code");
}

/* The clock and the recovery count are the extension's at the call. */
static void test_extension_state(void)
{
    reset();
    place(1, 0, 1, 1, 0, 0);
    gExt.Tol.Clock = 0x11223344UL;
    gExt.RecoveryAttempts = 0x55667788UL;
    hcdSvcRecordRecLocked(&gExt, 1, 0, &gPlace, 1);
    CHECK_EQ(gExt.Why.Rec[0].Clock, 0x11223344UL, "the clock at the call");
    CHECK_EQ(gExt.Why.Rec[0].Recoveries, 0x55667788UL,
             "the recoveries at the call");

    gExt.Tol.Clock = 2;
    gExt.RecoveryAttempts = 3;
    place(2, 0, 1, 1, 0, 0);
    hcdSvcRecordRecLocked(&gExt, 2, 0, &gPlace, 1);
    checkRecord(1, 2, 0, 1, 1, 0, 0, 2, 3, "the second record's own values");
}

/* The ring holds the last four: the fifth overwrites the oldest, the count
 * stays four, the next slot turns over. */
static void test_ring_wrap(void)
{
    ULONG i;

    reset();
    for (i = 1; i <= 4; i++) {
        place(i, i, i, i, i, i);
        hcdSvcRecordRecLocked(&gExt, i, i, &gPlace, 1);
        CHECK_EQ(gExt.Why.Kept, i, "the ring fills");
    }
    CHECK_EQ(gExt.Why.Next, 0, "the fifth slot is the first");
    for (i = 1; i <= 4; i++) {
        checkRecord(i - 1, i, i, i, i, i, i, 77, 9, "the ring's order");
    }

    place(5, 5, 5, 5, 5, 5);
    hcdSvcRecordRecLocked(&gExt, 5, 5, &gPlace, 1);
    CHECK_EQ(gExt.Why.Kept, 4, "four at most");
    CHECK_EQ(gExt.Why.Next, 1, "the next slot turns over");
    checkRecord(0, 5, 5, 5, 5, 5, 5, 77, 9, "the oldest overwritten");
    checkRecord(1, 2, 2, 2, 2, 2, 2, 77, 9, "the second kept");
    checkRecord(3, 4, 4, 4, 4, 4, 4, 77, 9, "the newest kept before this one");
    CHECK_EQ(gExt.Why.Counts[5], 1, "the fifth counted");
    CHECK_EQ(logCalls, 5, "five notes");
    CHECK_EQ(logValue, (5UL << 24) | (5UL << 16) | (5UL << 8) | 5UL,
             "the last note is the fifth request's");
}

/* A not-kept request after kept ones changes none of them. */
static void test_not_kept_after_kept(void)
{
    XHCI_TOL_WHY before;

    reset();
    place(3, 3, 3, 3, 3, 3);
    hcdSvcRecordRecLocked(&gExt, 3, 3, &gPlace, 1);
    place(4, 4, 4, 4, 4, 4);
    hcdSvcRecordRecLocked(&gExt, 4, 4, &gPlace, 1);
    memcpy(&before, &gExt.Why, sizeof(before));

    place(9, 9, 9, 9, 9, 9);
    hcdSvcRecordRecLocked(&gExt, 9, 9, &gPlace, 0);

    CHECK_EQ(gExt.Why.Counts[9], 1, "the request counted");
    CHECK_EQ(gExt.Why.Kept, before.Kept, "the count kept");
    CHECK_EQ(gExt.Why.Next, before.Next, "the next slot kept");
    CHECK_EQ(gExt.Why.Latched, before.Latched, "the latch kept");
    CHECK(memcmp(gExt.Why.Rec, before.Rec, sizeof(before.Rec)) == 0,
          "every kept record unchanged");
    CHECK_EQ(logCalls, 2, "no note for the request that began nothing");
}

/* A place of nothing named is a record all the same. */
static void test_no_place(void)
{
    reset();
    hcdSvcRecordRecLocked(&gExt, 5, 0, &gPlace, 1);
    CHECK_EQ(gExt.Why.Kept, 1, "kept");
    checkRecord(0, 5, 0, 0, 0, 0, 0, 77, 9, "every place word 0");
    CHECK_EQ(logValue, 0x05000000UL, "the note names the reason alone");
}

int main(void)
{
    test_kept();
    test_not_kept();
    test_counted_and_kept();
    test_masks();
    test_unknown_reason();
    test_extension_state();
    test_ring_wrap();
    test_not_kept_after_kept();
    test_no_place();

    printf("test_xhci_whyrec: %d checks, %d failures\n", checks, failures);
    return failures;
}
