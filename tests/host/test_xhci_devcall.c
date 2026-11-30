/*
 * test_xhci_devcall.c - host test of the device layer's call-outs the core
 * answers itself (src/xhci/xhci_devcall.c), with no controller:
 *
 * - hcdTolSumQueue: the four counts an event moved off a transfer queue
 *   (Errors, BadCodes, UnmatchedEvents, ForeignEvents), each the queue's
 *   count less the baseline already summed, added to its own controller-wide
 *   counter (QueueErrors, QueueBadCodes, QueueUnmatched, QueueForeign):
 *   each alone, all four together, a zero move either side, two moves in a
 *   row where the second baseline is the first queue's count, a move across
 *   32 bits, the queue itself unchanged, and no other counter or field of
 *   the tolerance state touched;
 * - the five call-outs the bus driver answered with nothing (the slots'
 *   deferred work and resume sweep, the root hub's deferred work, its report
 *   and its retirement): each leaves the extension byte for byte as it
 *   found it, and the report answers 0 whatever the extension holds.
 *
 * xhci_devcall.c is compiled into this program unchanged, by #include, as
 * tests/xhci98/test_cmd.c compiles xhci_cmd.c. No register is read and no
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
#include "xhci_devcall.h"
#include "test_harness.h"

#include "xhci_devcall.c"

static XHCI_EXTENSION gExt;
static XHCI_EXTENSION gCopy;
static XHCI_TRANSFER_QUEUE gQueue;
static XHCI_TRANSFER_QUEUE gQueueBefore;

/* The controller's sums and one queue, as a case leaves them. */
static void reset(ULONG queueErrors, ULONG queueBadCodes,
                  ULONG queueUnmatched, ULONG queueForeign,
                  ULONG statErrors, ULONG statBadCodes,
                  ULONG statUnmatched, ULONG statForeign)
{
    memset(&gExt, 0, sizeof(gExt));
    memset(&gQueue, 0, sizeof(gQueue));
    gExt.Tol.Stats.QueueErrors = statErrors;
    gExt.Tol.Stats.QueueBadCodes = statBadCodes;
    gExt.Tol.Stats.QueueUnmatched = statUnmatched;
    gExt.Tol.Stats.QueueForeign = statForeign;
    gQueue.Errors = queueErrors;
    gQueue.BadCodes = queueBadCodes;
    gQueue.UnmatchedEvents = queueUnmatched;
    gQueue.ForeignEvents = queueForeign;
    memcpy(&gQueueBefore, &gQueue, sizeof(gQueue));
}

/* One move: the queue's count less its baseline, added to the controller's
 * runs. */
static void sumCase(ULONG queueErrors, ULONG queueBadCodes,
                    ULONG queueUnmatched, ULONG queueForeign,
                    ULONG baseErrors, ULONG baseBadCodes,
                    ULONG baseUnmatched, ULONG baseForeign,
                    ULONG statErrors, ULONG statBadCodes,
                    ULONG statUnmatched, ULONG statForeign,
                    const char *what)
{
    reset(queueErrors, queueBadCodes, queueUnmatched, queueForeign,
          statErrors, statBadCodes, statUnmatched, statForeign);
    hcdTolSumQueue(&gExt, &gQueue, baseErrors, baseBadCodes, baseUnmatched,
                   baseForeign);
    CHECK_EQ(gExt.Tol.Stats.QueueErrors, statErrors + queueErrors - baseErrors,
             what);
    CHECK_EQ(gExt.Tol.Stats.QueueBadCodes,
             statBadCodes + queueBadCodes - baseBadCodes, what);
    CHECK_EQ(gExt.Tol.Stats.QueueUnmatched,
             statUnmatched + queueUnmatched - baseUnmatched, what);
    CHECK_EQ(gExt.Tol.Stats.QueueForeign,
             statForeign + queueForeign - baseForeign, what);
    CHECK(memcmp(&gQueue, &gQueueBefore, sizeof(gQueue)) == 0,
          "the queue's own counts stay where they were");
}

static void test_sum_each(void)
{
    sumCase(13, 20, 30, 40, 10, 20, 30, 40, 10, 20, 30, 40,
            "an error alone");
    sumCase(10, 25, 30, 40, 10, 20, 30, 40, 10, 20, 30, 40,
            "a bad code alone");
    sumCase(10, 20, 31, 40, 10, 20, 30, 40, 10, 20, 30, 40,
            "an unmatched event alone");
    sumCase(10, 20, 30, 47, 10, 20, 30, 40, 10, 20, 30, 40,
            "a foreign event alone");
    sumCase(13, 25, 31, 47, 10, 20, 30, 40, 10, 20, 30, 40,
            "all four moved");
    sumCase(7, 7, 7, 7, 7, 7, 7, 7, 100, 100, 100, 100,
            "nothing moved");
    sumCase(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
            "empty on both sides");
    sumCase(6, 6, 6, 6, 5, 5, 5, 5, 5, 5, 5, 5,
            "one more than the baseline");
    sumCase(0xFFFFFFFFUL, 0xFFFFFFFFUL, 0xFFFFFFFFUL, 0xFFFFFFFFUL,
            0xFF000000UL, 0xFF000000UL, 0xFF000000UL, 0xFF000000UL,
            0x40000000UL, 0x40000000UL, 0x40000000UL, 0x40000000UL,
            "a move across the top of a 32-bit count");
}

/* Two events in a row: the second baseline is the first queue count, so
 * each move is added once and the sums are the queue's own count. */
static void test_sum_twice(void)
{
    reset(4, 5, 6, 7, 0, 0, 0, 0);
    hcdTolSumQueue(&gExt, &gQueue, 1, 2, 3, 4);
    CHECK_EQ(gExt.Tol.Stats.QueueErrors, 3, "the first error");
    CHECK_EQ(gExt.Tol.Stats.QueueBadCodes, 3, "the first bad code");
    CHECK_EQ(gExt.Tol.Stats.QueueUnmatched, 3, "the first unmatched event");
    CHECK_EQ(gExt.Tol.Stats.QueueForeign, 3, "the first foreign event");

    gQueue.Errors = 10;
    gQueue.BadCodes = 11;
    gQueue.UnmatchedEvents = 12;
    gQueue.ForeignEvents = 13;
    hcdTolSumQueue(&gExt, &gQueue, 4, 5, 6, 7);
    CHECK_EQ(gExt.Tol.Stats.QueueErrors, 9, "the two errors summed once each");
    CHECK_EQ(gExt.Tol.Stats.QueueBadCodes, 9, "the two bad codes summed");
    CHECK_EQ(gExt.Tol.Stats.QueueUnmatched, 9, "the two unmatched summed");
    CHECK_EQ(gExt.Tol.Stats.QueueForeign, 9, "the two foreign summed");
}

/* The sum moves its four words and nothing else of the tolerance state. */
static void test_sum_leaves_rest(void)
{
    reset(20, 21, 22, 23, 1, 2, 3, 4);
    gExt.Tol.Stats.Tolerance = 0xAAAA0001UL;
    gExt.Tol.Stats.CapMode = 0xAAAA0002UL;
    gExt.Tol.Stats.BackstopDrains = 0xAAAA0003UL;
    gExt.Tol.Stats.Contained = 0xAAAA0004UL;
    gExt.Tol.Stats.Codes[3] = 0xAAAA0005UL;
    gExt.Tol.Clock = 0xAAAA0006UL;
    gExt.Tol.Window.Refused = 0xAAAA0007UL;
    gExt.RecoveryAttempts = 0xAAAA0008UL;

    hcdTolSumQueue(&gExt, &gQueue, 10, 10, 10, 10);

    CHECK_EQ(gExt.Tol.Stats.QueueErrors, 11, "the errors moved");
    CHECK_EQ(gExt.Tol.Stats.QueueBadCodes, 13, "the bad codes moved");
    CHECK_EQ(gExt.Tol.Stats.QueueUnmatched, 15, "the unmatched moved");
    CHECK_EQ(gExt.Tol.Stats.QueueForeign, 17, "the foreign moved");
    CHECK_EQ(gExt.Tol.Stats.Tolerance, 0xAAAA0001UL, "the setting kept");
    CHECK_EQ(gExt.Tol.Stats.CapMode, 0xAAAA0002UL, "the cap's mode kept");
    CHECK_EQ(gExt.Tol.Stats.BackstopDrains, 0xAAAA0003UL,
             "the backstop's drains kept");
    CHECK_EQ(gExt.Tol.Stats.Contained, 0xAAAA0004UL, "the contained count kept");
    CHECK_EQ(gExt.Tol.Stats.Codes[3], 0xAAAA0005UL, "the codes kept");
    CHECK_EQ(gExt.Tol.Clock, 0xAAAA0006UL, "the tolerance clock kept");
    CHECK_EQ(gExt.Tol.Window.Refused, 0xAAAA0007UL, "the window kept");
    CHECK_EQ(gExt.RecoveryAttempts, 0xAAAA0008UL, "the recoveries kept");
}

/* The five call-outs the core answers itself: nothing, and the report 0. */
static void test_callouts(void)
{
    memset(&gExt, 0xA5, sizeof(gExt));
    memcpy(&gCopy, &gExt, sizeof(gExt));

    XhciSlotDeferredWorkForced(&gExt, 1);
    CHECK(memcmp(&gExt, &gCopy, sizeof(gExt)) == 0,
          "the slots' deferred work does nothing");

    XhciSlotResumeSweep(&gExt);
    CHECK(memcmp(&gExt, &gCopy, sizeof(gExt)) == 0,
          "the resume sweep does nothing");

    XhciRootHubDeferredWork(&gExt, 2);
    CHECK(memcmp(&gExt, &gCopy, sizeof(gExt)) == 0,
          "the root hub's deferred work does nothing");

    CHECK_EQ(XhciRootHubDeferredReport(&gExt), 0,
             "the root hub's report is never taken");
    CHECK(memcmp(&gExt, &gCopy, sizeof(gExt)) == 0,
          "the root hub's report does nothing");

    XhciRootHubRetireOperations(&gExt);
    CHECK(memcmp(&gExt, &gCopy, sizeof(gExt)) == 0,
          "the root hub's retirement does nothing");

    XhciSlotDeferredWorkForced(&gExt, 0);
    XhciSlotResumeSweep(&gExt);
    XhciRootHubDeferredWork(&gExt, 0);
    CHECK_EQ(XhciRootHubDeferredReport(&gExt), 0, "and still nothing reported");
    XhciRootHubRetireOperations(&gExt);
    CHECK(memcmp(&gExt, &gCopy, sizeof(gExt)) == 0,
          "all five together do nothing");
}

int main(void)
{
    test_sum_each();
    test_sum_twice();
    test_sum_leaves_rest();
    test_callouts();

    printf("test_xhci_devcall: %d checks, %d failures\n", checks, failures);
    return failures;
}
