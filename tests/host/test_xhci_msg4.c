/*
 * test_xhci_msg4.c - neutral mode-4 vectors (record 0082, M1).
 * Source: xHCI98 3.6.0.0 snapshot.
 */

#include <stdio.h>
#include "xhci_msg4.h"
#include "xhci.h"
#define XHCI_TEST_EQ_ONLY
#include "../xhci98/test_harness.h"

static void test_window(void)
{
    UCHAR bar[XHCI_CAP_REGISTERS_BYTES];
    ULONG_PTR base;
    ULONG length;

    base = 1;
    length = 1;
    CHECK_EQ(XhciMsg4Window(NULL, sizeof(bar), &base, &length), 0,
             "no map refused");
    CHECK_EQ(base, 0, "no map clears base");
    CHECK_EQ(length, 0, "no map clears length");
    CHECK_EQ(XhciMsg4Window(bar, 0, &base, &length), 0,
             "zero length refused");
    CHECK_EQ(XhciMsg4Window(bar, sizeof(bar) - 1, &base, &length), 0,
             "short capability window refused");
    CHECK_EQ(base | length, 0, "short window gives neither field");
    CHECK_EQ(XhciMsg4Window(bar, sizeof(bar), &base, &length), 1,
             "exact capability window accepted");
    CHECK_EQ(base == (ULONG_PTR)bar, 1, "mapped address preserved");
    CHECK_EQ(length, sizeof(bar), "exact size preserved");
    CHECK_EQ(XhciMsg4Window(bar, 0x10000UL, &base, &length), 1,
             "full BAR accepted");
    CHECK_EQ(base == (ULONG_PTR)bar, 1, "full BAR address preserved");
    CHECK_EQ(length, 0x10000UL, "full BAR length preserved");
    CHECK_EQ(XhciMsg4Window(NULL, 0, &base, &length), 0,
             "invalid window after valid refused");
    CHECK_EQ(base | length, 0, "invalid window clears previous answer");
}

static void test_stray(void)
{
    ULONG run;
    ULONG i;
    ULONG trips;

    run = 0;
    CHECK_EQ(XhciMsg4StrayStep(&run, 1, 0), 0, "claimed: no stray");
    CHECK_EQ(run, 0, "claimed: run 0");
    CHECK_EQ(XhciMsg4StrayStep(&run, 0, 0), 0, "one stray");
    CHECK_EQ(run, 1, "run 1");
    CHECK_EQ(XhciMsg4StrayStep(&run, 0, 1), 0, "an event pending ends it");
    CHECK_EQ(run, 0, "pending: run 0");
    trips = 0;
    for (i = 0; i < XHCI_MSG4_STRAY_LIMIT - 1; i++) {
        trips += XhciMsg4StrayStep(&run, 0, 0);
    }
    CHECK_EQ(trips, 0, "below the limit: no trip");
    CHECK_EQ(XhciMsg4StrayStep(&run, 0, 0), 1, "the limit: tripped");
    CHECK_EQ(XhciMsg4StrayStep(&run, 0, 0), 0, "once only");
    CHECK_EQ(run, XHCI_MSG4_STRAY_LIMIT, "held at the limit");
    CHECK_EQ(XhciMsg4StrayStep(&run, 1, 0), 0, "a claim resets");
    CHECK_EQ(run, 0, "reset");
    for (i = 0; i < XHCI_MSG4_STRAY_LIMIT - 1; i++) {
        (VOID)XhciMsg4StrayStep(&run, 0, 0);
    }
    (VOID)XhciMsg4StrayStep(&run, 1, 0);
    CHECK_EQ(XhciMsg4StrayStep(&run, 0, 0), 0, "a claim one short: none");
}

static void test_refusals(void)
{
    XHCI_MSG4_REFUSALS t;
    ULONG i;

    t.Count = 0;
    t.Latched = 0;
    CHECK_EQ(XhciMsg4Bdf(2, 0x1F, 7), 0x02FFUL, "bus 15:8, dev 7:3, fn 2:0");
    CHECK_EQ(XhciMsg4Refused(&t, 1, 0x18), 0, "empty");
    CHECK_EQ(XhciMsg4Refused(&t, 0, 0x18), 0, "empty, location unknown");
    CHECK_EQ(XhciMsg4RefusalAdd(&t, 1, 0x18), 1, "added");
    CHECK_EQ(XhciMsg4RefusalAdd(&t, 1, 0x18), 1, "again, once");
    CHECK_EQ(t.Count, 1, "one entry");
    CHECK_EQ(XhciMsg4Refused(&t, 1, 0x18), 1, "found");
    CHECK_EQ(XhciMsg4Refused(&t, 1, 0x19), 0, "another function");
    CHECK_EQ(XhciMsg4Refused(&t, 0, 0x18), 0, "unknown location: table not asked");
    CHECK_EQ(XhciMsg4RefusalCount(&t), 1, "count 1");
    for (i = 1; i < XHCI_MSG4_REFUSAL_SLOTS; i++) {
        (VOID)XhciMsg4RefusalAdd(&t, 1, 0x100 + i);
    }
    CHECK_EQ(t.Count, XHCI_MSG4_REFUSAL_SLOTS, "full");
    CHECK_EQ(t.Latched, 1, "full: the latch at once");
    CHECK_EQ(XhciMsg4Refused(&t, 1, 0x200), 1, "full: another refused");
    CHECK_EQ(XhciMsg4RefusalAdd(&t, 1, 0x200), 0, "full: not added");
    CHECK_EQ(t.Count, XHCI_MSG4_REFUSAL_SLOTS, "full: count kept");
    CHECK_EQ(XhciMsg4Refused(&t, 1, 0x300), 1, "latched: every function");
    CHECK_EQ(XhciMsg4Refused(&t, 0, 0), 1, "latched: unknown too");
    CHECK_EQ(XhciMsg4RefusalCount(&t), XHCI_MSG4_REFUSAL_SLOTS + 1,
             "count with the latch");

    t.Count = 0;
    t.Latched = 0;
    CHECK_EQ(XhciMsg4RefusalAdd(&t, 0, 0), 1, "location never read");
    CHECK_EQ(t.Latched, 1, "it latches");
    CHECK_EQ(t.Count, 0, "nothing entered");
    CHECK_EQ(XhciMsg4Refused(&t, 1, 0x18), 1, "every function refused");
}

static void test_share(void)
{
    CHECK_EQ(XhciMsg4ShareValue(XHCI_MSG4_NOT_FOUND), 8,
             "absent: 8, sharing on (the owner)");
    CHECK_EQ(XhciMsg4ShareValue(1), 0, "1: one to an IRQ is no sharing");
    CHECK_EQ(XhciMsg4ShareValue(0), 0, "0, not offered, runs as 1");
    CHECK_EQ(XhciMsg4ShareValue(2), 2, "2");
    CHECK_EQ(XhciMsg4ShareValue(5), 5, "5");
    CHECK_EQ(XhciMsg4ShareValue(8), 8, "8");
    CHECK_EQ(XhciMsg4ShareValue(9), 9, "9");
    CHECK_EQ(XhciMsg4ShareValue(16), 16, "16, the cap");
    CHECK_EQ(XhciMsg4ShareValue(17), 16, "17 runs as 16");
    CHECK_EQ(XhciMsg4ShareValue(0xFFFFFFFEUL), 16, "huge runs as 16");
    CHECK_EQ(XhciMsg4MaxMembers(0), 0, "off: 0, the library's default");
    CHECK_EQ(XhciMsg4MaxMembers(6), 6, "the cap");
    CHECK_EQ(XhciMsg4MaxMembers(XhciMsg4ShareValue(XHCI_MSG4_NOT_FOUND)), 8,
             "absent: a cap of 8");
}

static void test_judge(void)
{
    XHCI_MSG4_JUDGE j;
    ULONG i;
    ULONG trips;

    j.Stranded = 0;
    j.Tripped = 0;
    XhciMsg4JudgeReset(&j, 100);

    
    trips = 0;
    for (i = 0; i < 7; i++) {
        trips += XhciMsg4JudgeStranded(&j, 1000 + i * 80);
    }
    CHECK_EQ(trips, 0, "seven: no trip");
    CHECK_EQ(j.Stranded, 7, "counted");
    CHECK_EQ(XhciMsg4JudgeStranded(&j, 1000 + 7 * 80 + 41), 0,
             "the eighth 601 ticks after the first: no trip");
    CHECK_EQ(XhciMsg4JudgeStranded(&j, 1000 + 8 * 80), 1,
             "the ninth: eight within 600 of the second");
    CHECK_EQ(j.Tripped, 1, "latched");
    CHECK_EQ(XhciMsg4JudgeStranded(&j, 1700), 0, "once only");
    CHECK_EQ(j.Stranded, 10, "still counted");

    
    j.Stranded = 0;
    j.Tripped = 0;
    XhciMsg4JudgeReset(&j, 0);
    trips = 0;
    for (i = 0; i < 8; i++) {
        trips += XhciMsg4JudgeStranded(&j, 0xFFFFFFF0UL + i * 10);
    }
    CHECK_EQ(trips, 1, "eight across the wrap: a trip");

    
    j.Stranded = 0;
    j.Tripped = 0;
    XhciMsg4JudgeReset(&j, 0);
    for (i = 0; i < 7; i++) {
        (VOID)XhciMsg4JudgeStranded(&j, 10 + i);
    }
    XhciMsg4JudgeReset(&j, 0);
    CHECK_EQ(XhciMsg4JudgeStranded(&j, 20), 0, "after a reset: one");
    CHECK_EQ(j.Stranded, 8, "the lifetime's count kept");

    
    j.Stranded = 0;
    j.Tripped = 0;
    XhciMsg4JudgeReset(&j, 50);
    for (i = 0; i < 7; i++) {
        XhciMsg4JudgeDrain(&j, 1, 50, 200);
    }
    CHECK_EQ(j.DeadlineValid, 0, "seven drains: no deadline");
    XhciMsg4JudgeDrain(&j, 0, 50, 200);
    CHECK_EQ(j.Run, 7, "a drain that took nothing judges nothing");
    XhciMsg4JudgeDrain(&j, 3, 50, 200);
    CHECK_EQ(j.DeadlineValid, 1, "the eighth fixes a deadline");
    CHECK_EQ(j.Deadline, 201, "one tick ahead");
    XhciMsg4JudgeDrain(&j, 1, 50, 205);
    CHECK_EQ(j.Deadline, 201, "later drains do not move it");
    CHECK_EQ(XhciMsg4JudgeTick(&j, 50, 200), 0, "before the deadline");
    CHECK_EQ(XhciMsg4JudgeTick(&j, 50, 201), 1, "the deadline: a trip");
    CHECK_EQ(XhciMsg4JudgeTick(&j, 50, 202), 0, "once only");

    
    j.Stranded = 0;
    j.Tripped = 0;
    XhciMsg4JudgeReset(&j, 50);
    for (i = 0; i < 8; i++) {
        XhciMsg4JudgeDrain(&j, 1, 50, 300);
    }
    CHECK_EQ(j.DeadlineValid, 1, "deadline fixed");
    CHECK_EQ(XhciMsg4JudgeTick(&j, 51, 300), 0, "a claim before it");
    CHECK_EQ(j.DeadlineValid, 0, "the deadline cancelled");
    CHECK_EQ(j.Run, 0, "the run ended");
    CHECK_EQ(XhciMsg4JudgeTick(&j, 51, 400), 0, "no trip later");
    for (i = 0; i < 7; i++) {
        XhciMsg4JudgeDrain(&j, 1, 51, 500);
    }
    XhciMsg4JudgeDrain(&j, 1, 52, 500);
    CHECK_EQ(j.Run, 0, "a moved count in a drain ends the run");
    CHECK_EQ(j.DeadlineValid, 0, "and fixes nothing");

    
    j.Stranded = 0;
    j.Tripped = 0;
    XhciMsg4JudgeReset(&j, 0);
    for (i = 0; i < 8; i++) {
        XhciMsg4JudgeDrain(&j, 1, 0, 0xFFFFFFFFUL);
    }
    CHECK_EQ(j.Deadline, 0, "deadline wraps to 0");
    CHECK_EQ(XhciMsg4JudgeTick(&j, 0, 0xFFFFFFFFUL), 0, "not yet");
    CHECK_EQ(XhciMsg4JudgeTick(&j, 0, 0), 1, "reached across the wrap");
}

static void test_pack(void)
{
    UCHAR r[16];
    ULONG w[4];
    ULONG i;

    for (i = 0; i < 16; i++) {
        r[i] = (UCHAR)(i + 1);
    }
    XhciMsg4PackReasons(r, w);
    CHECK_EQ(w[0], 0x04030201UL, "IRQs 0 to 3");
    CHECK_EQ(w[2], 0x0C0B0A09UL, "IRQs 8 to 11");
    CHECK_EQ(w[3], 0x100F0E0DUL, "IRQs 12 to 15");
}

int main(void)
{
    test_window();
    test_refusals();
    test_stray();
    test_share();
    test_judge();
    test_pack();
    printf("test_xhci_msg4: %d checks, %d failures\n", checks, failures);
    return failures;
}
