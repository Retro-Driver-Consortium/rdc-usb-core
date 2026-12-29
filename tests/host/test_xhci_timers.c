/*
 * test_xhci_timers.c - host test of the xHCI core's logical timers and of
 * the one host delivery that serves them (src/xhci/xhci_timers.c;
 * design record 0034, step 1 and its sections 4.1 to 4.4 and 4.7), with a
 * modelled millisecond clock and a modelled host timer:
 *
 * - arm, a supersession by a newer arm, a stale arm kept out by the order
 *   the timer was armed with, a refusal (closed, a bad index, a context too
 *   long, an interval past half the clock's range);
 * - deadlines across the clock's wrap; an earlier arm while a later one is
 *   outstanding, the host asked for the earlier;
 * - a run that comes early (serves nothing, asks again), one that comes
 *   late (serves each due timer once, its lateness in the right bin);
 * - a run that comes while another is inside the core (re-entrant: from a
 *   callback): owed work recorded and passed by the run inside;
 * - an arm from inside a callback: armed afresh, never lost;
 * - the earliest deadline asked at the end of every run;
 * - the delivery's bookkeeping: an ask arming the host's timer, an earlier
 *   ask cancelling it, the cancel answering TRUE (armed again, earlier) and
 *   FALSE (the queued routine keeps its count), an ask during the routine
 *   armed from its exit, the close cancelling with TRUE and with FALSE, the
 *   count reaching zero only when nothing is armed, queued or running;
 * - the lateness words copied into the counter block's form;
 * - the controller's other timers (step 3): several timers due in one run
 *   served in deadline order where it is not the index order, a tie by
 *   index, deadlines across the wrap ordered modularly, each once, one
 *   armed again already due left for the next run; a periodic timer armed
 *   again from its own callback until it is shut, a shut timer refused and its
 *   running callback reported until it is back while the others still
 *   serve; the cancel's answer (an armed timer taken back, one a run has
 *   claimed not, one dropped by a shut or a close taken back, none twice);
 * - the synchronous waiter's decision (issue 0012): a ladder on time, its
 *   callbacks delivered late past the one-second margin (not given up while
 *   it moves), a callback missing, an arm refused, a stale rung of another
 *   command or start, the absolute bound, a bound across the wrap.
 *
 * Copyright (c) 2026 Retro Driver Consortium
 */

#include <stdio.h>
#include <string.h>
#include "xhci_timers.h"

static int Fails;
static const char *Case = "";

#define CHECK(cond, what) \
    do { if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The modelled host --------------------------------------------- */

static ULONG Now;               /* RdcuSvcClockMs */
static ULONG Asks;              /* RdcuSvcDeferAt calls */
static ULONG LastAsk;           /* its last ms */
static ULONG LockDepth;
static ULONG LockNested;

RDCU_U32 RdcuSvcClockMs(void)
{
    return Now;
}

void RdcuSvcDeferAt(RDCU_HOST *host, RDCU_U32 ms)
{
    (void)host;
    Asks++;
    LastAsk = ms;
}

RDCU_TOKEN HcdTimerLock(PVOID host)
{
    (void)host;
    if (LockDepth != 0) {
        LockNested++;
    }
    LockDepth++;
    return 7;
}

VOID HcdTimerUnlock(PVOID host, RDCU_TOKEN token)
{
    (void)host;
    CHECK(token == 7, "the token handed back");
    if (LockDepth != 0) {
        LockDepth--;
    }
}

/* ---- Callbacks ------------------------------------------------------ */

typedef struct {
    ULONG Epoch;
    ULONG Generation;
    ULONG Phase;
    ULONG Attempt;
} CTX;

static XHCI_TIMERS T;
static ULONG Fired;
static ULONG FiredValue;
static ULONG FiredDepth;        /* the table lock's depth in the callback */
static ULONG Reenter;           /* run XhciTimersRun from the callback */
static ULONG RearmMs;           /* arm again from the callback */
static XHCI_TIMER_ARMED Armed;  /* what arm() was given */

static ULONG older(const UCHAR *context, ULONG contextLength,
                   const UCHAR *heldContext, ULONG heldLength)
{
    CTX in;
    CTX held;

    if (contextLength != sizeof(CTX) || heldLength != sizeof(CTX)) {
        return 0;
    }
    memcpy(&in, context, sizeof(in));
    memcpy(&held, heldContext, sizeof(held));
    if (in.Epoch != held.Epoch) {
        return ((LONG)(in.Epoch - held.Epoch) < 0) ? 1UL : 0UL;
    }
    if (in.Generation != held.Generation) {
        return ((LONG)(in.Generation - held.Generation) < 0) ? 1UL : 0UL;
    }
    if (in.Phase != held.Phase) {
        return (in.Phase < held.Phase) ? 1UL : 0UL;
    }
    return (in.Attempt < held.Attempt) ? 1UL : 0UL;
}

static VOID fire(PVOID owner, PVOID context)
{
    CTX c;

    CHECK(owner == (PVOID)&T, "the owner handed to the callback");
    memcpy(&c, context, sizeof(c));
    Fired++;
    FiredValue = c.Generation;
    FiredDepth = LockDepth;
    if (Reenter) {
        Reenter = 0;
        XhciTimersRun(&T);
    }
    if (RearmMs != 0) {
        CTX n;
        ULONG ms = RearmMs;

        RearmMs = 0;
        memset(&n, 0, sizeof(n));
        n.Generation = c.Generation + 100;
        CHECK(XhciTimerArm(&T, XHCI_TIMER_WATCHDOG, ms, &n, sizeof(n), fire, older, NULL) ==
                  XHCI_TIMER_ARM_MADE, "an arm from the callback made");
    }
}

static void reset(ULONG now)
{
    Now = now;
    Asks = 0;
    LastAsk = 0;
    LockDepth = 0;
    LockNested = 0;
    Fired = 0;
    FiredValue = 0;
    FiredDepth = 0;
    Reenter = 0;
    RearmMs = 0;
    XhciTimersOpen(&T, (PVOID)0x1234, (PVOID)&T, 16);
}

static ULONG armAttempt(ULONG ms, ULONG epoch, ULONG generation, ULONG phase,
                        ULONG attempt)
{
    CTX c;

    memset(&c, 0, sizeof(c));
    c.Epoch = epoch;
    c.Generation = generation;
    c.Phase = phase;
    c.Attempt = attempt;
    memset(&Armed, 0xEE, sizeof(Armed));
    return XhciTimerArm(&T, XHCI_TIMER_WATCHDOG, ms, &c, sizeof(c), fire, older,
                        &Armed);
}

static ULONG arm(ULONG ms, ULONG epoch, ULONG generation, ULONG phase)
{
    return armAttempt(ms, epoch, generation, phase, 0);
}

/* ---- The table ------------------------------------------------------ */

static void Arms(void)
{
    CTX big[3];

    Case = "arms";
    reset(1000);
    CHECK(arm(5000, 1, 10, 0) == XHCI_TIMER_ARM_MADE, "armed");
    CHECK(Asks == 1 && LastAsk == 5000, "the host asked for 5,000 ms");
    CHECK(T.Timer[0].Armed && T.Timer[0].Deadline == 6000, "its deadline");
    CHECK(arm(5000, 1, 11, 0) == XHCI_TIMER_ARM_MADE, "a newer arm supersedes");
    CHECK(T.Timer[0].Superseded == 1 && T.Timer[0].Arms == 2, "counted superseded");
    CHECK(arm(5000, 1, 10, 0) == XHCI_TIMER_ARM_STALE, "an older arm is stale");
    CHECK(T.Timer[0].Stale == 1, "counted stale");
    CHECK(arm(5000, 0, 99, 0) == XHCI_TIMER_ARM_STALE, "an older epoch is stale");
    CHECK(arm(5000, 0xFFFFFFFFUL, 99, 0) == XHCI_TIMER_ARM_STALE,
          "an epoch behind by wrap is stale");
    CHECK(arm(5000, 2, 0, 0) == XHCI_TIMER_ARM_MADE, "a newer epoch supersedes");
    Now = 2000;
    XhciTimersRun(&T);
    CHECK(Fired == 0, "not yet due");
    Now = 7000;
    XhciTimersRun(&T);
    CHECK(Fired == 1 && FiredValue == 0, "the newest fired once");
    CHECK(FiredDepth == 0, "fired with the table lock released");
    CHECK(LockNested == 0, "the table lock never nested");
    CHECK(XhciTimerArm(&T, XHCI_TIMER_COUNT, 10, NULL, 0, fire, NULL, NULL) ==
              XHCI_TIMER_ARM_REFUSED, "a bad index refused");
    CHECK(XhciTimerArm(&T, 0, 10, big, sizeof(big), fire, NULL, NULL) == XHCI_TIMER_ARM_REFUSED,
          "a context too long refused");
    CHECK(XhciTimerArm(&T, 0, 0x80000000UL, NULL, 0, fire, NULL, NULL) == XHCI_TIMER_ARM_REFUSED,
          "an interval past half the range refused");
    CHECK(XhciTimerArm(&T, 0, XHCI_TIMER_LIMIT_MS, NULL, 0, fire, NULL, NULL) == XHCI_TIMER_ARM_MADE,
          "an interval at the bound made");
    XhciTimersClose(&T);
    CHECK(!T.Timer[0].Armed, "the close disarms");
    CHECK(arm(10, 3, 0, 0) == XHCI_TIMER_ARM_REFUSED, "an arm after the close refused");
    CHECK(T.Timer[0].Refused == 3, "the refusals counted");
    Fired = 0;
    Now += 100000;
    XhciTimersRun(&T);
    CHECK(Fired == 0, "a run after the close serves nothing");
}

static void Wrap(void)
{
    Case = "wrap";
    reset(0xFFFFF000UL);
    CHECK(arm(0x2000, 1, 1, 0) == XHCI_TIMER_ARM_MADE, "armed across the wrap");
    CHECK(T.Timer[0].Deadline == 0x00001000UL, "the deadline wrapped");
    Now = 0xFFFFFFFFUL;
    XhciTimersRun(&T);
    CHECK(Fired == 0, "not due before the wrap");
    CHECK(LastAsk == 0x1001, "the rest asked, across the wrap");
    Now = 0x00000FFFUL;
    XhciTimersRun(&T);
    CHECK(Fired == 0, "not due a millisecond before");
    CHECK(LastAsk == 1, "one millisecond asked");
    Now = 0x00001000UL;
    XhciTimersRun(&T);
    CHECK(Fired == 1, "due at its deadline after the wrap");
    CHECK(T.Timer[0].Late[0] == 1, "on time");
}

/* What the watchdog reads of its own arm while it fires. */
static void ClaimedDeadline(void)
{
    ULONG late;

    for (late = 0; late < 2; late++) {
        reset(0xFFFFFF00UL);
        (void)arm(5000, 1, 1 + late, 0);
        Now += 5000UL + late * 10000UL;
        RearmMs = 700;
        XhciTimersRun(&T);
        CHECK(Fired == 1 && T.Timer[XHCI_TIMER_WATCHDOG].ClaimedDue == Now - late * 10000UL,
              "the claimed arm's deadline kept, whatever is armed after it");
    }
}

static void EarlyLate(void)
{
    Case = "early and late runs";
    reset(100);
    CHECK(arm(1000, 1, 1, 0) == XHCI_TIMER_ARM_MADE, "armed for 1,000 ms");
    CHECK(arm(200, 1, 2, 0) == XHCI_TIMER_ARM_MADE, "superseded, earlier");
    CHECK(LastAsk == 200, "the host asked for the earlier");
    Asks = 0;
    Now = 150;
    XhciTimersRun(&T);
    CHECK(Fired == 0, "an early run serves nothing");
    CHECK(T.RunsEmpty == 1, "counted empty");
    CHECK(Asks == 1 && LastAsk == 150, "an early run asks again for the rest");
    Now = 300 + 10;
    XhciTimersRun(&T);
    CHECK(Fired == 1 && FiredValue == 2, "a late run serves it once");
    CHECK(T.Timer[0].Late[1] == 1 && T.Timer[0].LateMax == 10, "10 ms late, within the tick");
    Asks = 0;
    XhciTimersRun(&T);
    CHECK(Fired == 1, "never twice");
    CHECK(Asks == 0, "nothing armed, nothing asked");
    CHECK(arm(10, 1, 3, 0) == XHCI_TIMER_ARM_MADE, "armed again");
    Now += 40;
    XhciTimersRun(&T);
    CHECK(T.Timer[0].Late[2] == 1, "30 ms late: past the tick, within 50 ms");
    CHECK(arm(10, 1, 4, 0) == XHCI_TIMER_ARM_MADE, "armed again");
    Now += 500;
    XhciTimersRun(&T);
    CHECK(T.Timer[0].Late[3] == 1 && T.Timer[0].LateMax == 490, "490 ms late");
}

static void Reentrant(void)
{
    ULONG lateMax[XHCI_TIMER_COUNT_MAX];
    ULONG late[XHCI_TIMER_COUNT_MAX * XHCI_TIMER_LATE_BINS];

    Case = "re-entrant and re-armed runs";
    reset(0);
    CHECK(arm(5, 1, 1, 0) == XHCI_TIMER_ARM_MADE, "armed");
    Now = 5;
    Reenter = 1;
    RearmMs = 0;
    XhciTimersRun(&T);
    CHECK(Fired == 1, "the callback ran once");
    CHECK(T.RunsOwed == 1, "the run from inside recorded owed work");
    CHECK(T.Runs == 1, "and was not a run of its own");
    CHECK(!T.Running, "the run inside ended");
    /* An arm from the callback: armed afresh and asked at the run's end. */
    CHECK(arm(5, 1, 2, 0) == XHCI_TIMER_ARM_MADE, "armed");
    Now = 10;
    RearmMs = 20;
    Asks = 0;
    XhciTimersRun(&T);
    CHECK(Fired == 2 && T.Timer[0].Armed, "the callback's arm stands");
    CHECK(T.Timer[0].Deadline == 30, "its deadline");
    CHECK(LastAsk == 20, "the run ended asking for it");
    /* Re-entry while the callback arms a timer already due: the owed pass
     * serves it in the same run. */
    Now = 30;
    Reenter = 1;
    RearmMs = 0;
    XhciTimersRun(&T);
    CHECK(Fired == 3, "served");
    XhciTimersPublish(&T, lateMax, late);
    CHECK(lateMax[0] == T.Timer[0].LateMax && late[0] == T.Timer[0].Late[0],
          "the lateness words copied");
    CHECK(lateMax[XHCI_TIMER_COUNT] == 0 &&
          late[XHCI_TIMER_COUNT * XHCI_TIMER_LATE_BINS] == 0, "the room past the timers is zero");
}

/* ---- The controller's other timers (step 3) ------------------------- */

static ULONG Order[16];
static ULONG Orders;
static ULONG PeriodMs;          /* the periodic callback's period          */
static ULONG Ticks;             /* its count, advanced only with an arm made */
static ULONG ShutFrom;          /* XhciTimersShut called from a callback    */
static ULONG ShutSeen;          /* what it answered                         */
static ULONG CancelFrom;        /* XhciTimerCancel called from a callback   */
static ULONG CancelSeen;

static VOID note(PVOID owner, PVOID context)
{
    ULONG which;

    (void)owner;
    memcpy(&which, context, sizeof(which));
    if (Orders < 16) {
        Order[Orders++] = which;
    }
    if (ShutFrom != 0) {
        ShutSeen = XhciTimersShut(&T, ShutFrom);
        ShutFrom = 0;
    }
    if (CancelFrom != 0) {
        CancelSeen = XhciTimerCancel(&T, which);
        CancelFrom = 0;
    }
}

static VOID periodic(PVOID owner, PVOID context)
{
    (void)owner;
    /* A bound, so a run that served a timer armed again already due over
     * and over fails its count instead of never ending. */
    if (Ticks >= 8) {
        return;
    }
    if (XhciTimerArm(&T, XHCI_TIMER_TOL, PeriodMs, context, sizeof(ULONG), periodic, NULL,
                     NULL) == XHCI_TIMER_ARM_MADE) {
        Ticks++;
    }
}

static ULONG armNote(ULONG index, ULONG ms)
{
    return XhciTimerArm(&T, index, ms, &index, sizeof(index), note, NULL, NULL);
}

static void Others(void)
{
    ULONG one = 1;
    ULONG i;

    Case = "several timers in one run";
    reset(1000);
    Orders = 0;
    CHECK(armNote(XHCI_TIMER_TOL, 10) == XHCI_TIMER_ARM_MADE, "the clock armed");
    CHECK(armNote(XHCI_TIMER_STAGE_RETRY, 30) == XHCI_TIMER_ARM_MADE, "the retry armed");
    CHECK(armNote(XHCI_TIMER_FRAME, 20) == XHCI_TIMER_ARM_MADE, "the sampler armed");
    CHECK(armNote(XHCI_TIMER_STAGE_HOLD, 500) == XHCI_TIMER_ARM_MADE, "the hold armed");
    CHECK(LastAsk == 500 && Asks == 4, "each arm asked the host");
    Now = 1040;
    Asks = 0;
    XhciTimersRun(&T);
    CHECK(Orders == 3, "the three due served");
    CHECK(Order[0] == XHCI_TIMER_TOL && Order[1] == XHCI_TIMER_FRAME &&
          Order[2] == XHCI_TIMER_STAGE_RETRY, "in deadline order, not index order");
    CHECK(T.Timer[XHCI_TIMER_STAGE_RETRY].Late[1] == 1 && T.Timer[XHCI_TIMER_TOL].Late[2] == 1,
          "each timer's own lateness");
    CHECK(Asks == 1 && LastAsk == 460, "the hold's deadline asked at the run's end");
    XhciTimersRun(&T);
    CHECK(Orders == 3, "none twice");

    Case = "equal deadlines";
    reset(1000);
    Orders = 0;
    CHECK(armNote(XHCI_TIMER_TOL, 20) == XHCI_TIMER_ARM_MADE, "the clock armed");
    CHECK(armNote(XHCI_TIMER_FRAME, 20) == XHCI_TIMER_ARM_MADE, "the sampler armed");
    CHECK(armNote(XHCI_TIMER_STAGE_RETRY, 20) == XHCI_TIMER_ARM_MADE, "the retry armed");
    CHECK(armNote(XHCI_TIMER_STAGE_HOLD, 5) == XHCI_TIMER_ARM_MADE, "the hold armed, earlier");
    Now = 1030;
    XhciTimersRun(&T);
    CHECK(Orders == 4, "the four served");
    CHECK(Order[0] == XHCI_TIMER_STAGE_HOLD && Order[1] == XHCI_TIMER_STAGE_RETRY &&
          Order[2] == XHCI_TIMER_FRAME && Order[3] == XHCI_TIMER_TOL,
          "the earliest first, then a tie by index, not by the order armed");

    Case = "deadline order across the wrap";
    reset(0xFFFFFFF0UL);
    Orders = 0;
    CHECK(armNote(XHCI_TIMER_STAGE_RETRY, 0x30) == XHCI_TIMER_ARM_MADE, "the retry armed");
    CHECK(armNote(XHCI_TIMER_FRAME, 0x20) == XHCI_TIMER_ARM_MADE, "the sampler armed");
    CHECK(armNote(XHCI_TIMER_TOL, 0x8) == XHCI_TIMER_ARM_MADE, "the clock armed");
    CHECK(T.Timer[XHCI_TIMER_TOL].Deadline == 0xFFFFFFF8UL &&
          T.Timer[XHCI_TIMER_FRAME].Deadline == 0x10 &&
          T.Timer[XHCI_TIMER_STAGE_RETRY].Deadline == 0x20, "one deadline before the wrap, two after");
    Now = 0x40;
    XhciTimersRun(&T);
    CHECK(Orders == 3, "the three served");
    CHECK(Order[0] == XHCI_TIMER_TOL && Order[1] == XHCI_TIMER_FRAME &&
          Order[2] == XHCI_TIMER_STAGE_RETRY,
          "the deadline before the wrap first: modular, not by value or index");
    CHECK(T.Timer[XHCI_TIMER_TOL].LateMax == 0x48, "its lateness across the wrap");

    Case = "a timer armed again already due";
    reset(0);
    PeriodMs = 0;
    Ticks = 0;
    CHECK(XhciTimerArm(&T, XHCI_TIMER_TOL, 5, &one, sizeof(one), periodic, NULL, NULL) ==
              XHCI_TIMER_ARM_MADE, "the clock started");
    Now = 5;
    Asks = 0;
    XhciTimersRun(&T);
    CHECK(Ticks == 1, "served once in the run, though armed again due");
    CHECK(T.Timer[XHCI_TIMER_TOL].Armed && Asks == 2 && LastAsk == 0,
          "its arm stands and the run asks again at once");
    XhciTimersRun(&T);
    CHECK(Ticks == 2, "the next run serves it once");
    (VOID)XhciTimersShut(&T, 1UL << XHCI_TIMER_TOL);

    Case = "a periodic timer and its shut";
    reset(0);
    PeriodMs = 100;
    Ticks = 0;
    CHECK(XhciTimerArm(&T, XHCI_TIMER_TOL, PeriodMs, &one, sizeof(one), periodic, NULL, NULL) ==
              XHCI_TIMER_ARM_MADE, "the clock started");
    for (i = 1; i <= 5; i++) {
        Now = i * 100 + 3;
        XhciTimersRun(&T);
    }
    CHECK(Ticks == 5, "armed again from each run, a tick each");
    CHECK(T.Timer[XHCI_TIMER_TOL].Deadline == 603, "its period measured from its run");
    CHECK(armNote(XHCI_TIMER_STAGE_RETRY, 1000) == XHCI_TIMER_ARM_MADE, "the retry armed");
    CHECK(XhciTimersShut(&T, 1UL << XHCI_TIMER_TOL) == 0, "shut: nothing running");
    CHECK(!T.Timer[XHCI_TIMER_TOL].Armed, "the shut disarms");
    CHECK(XhciTimerArm(&T, XHCI_TIMER_TOL, 10, &one, sizeof(one), periodic, NULL, NULL) ==
              XHCI_TIMER_ARM_REFUSED, "an arm of a shut timer refused");
    Now = 2000;
    Orders = 0;
    XhciTimersRun(&T);
    CHECK(Ticks == 5, "no tick after the shut");
    CHECK(Orders == 1 && Order[0] == XHCI_TIMER_STAGE_RETRY, "the other timer still served");
    CHECK(!T.Closed, "the table still open");

    Case = "a shut while the callback runs";
    reset(0);
    Orders = 0;
    CHECK(armNote(XHCI_TIMER_FRAME, 5) == XHCI_TIMER_ARM_MADE, "armed");
    ShutFrom = 1UL << XHCI_TIMER_FRAME;
    ShutSeen = 0;
    Now = 5;
    XhciTimersRun(&T);
    CHECK(ShutSeen == (1UL << XHCI_TIMER_FRAME), "its running callback reported");
    CHECK(XhciTimersShut(&T, 1UL << XHCI_TIMER_FRAME) == 0, "back: the shut's wait ends");
    CHECK(armNote(XHCI_TIMER_FRAME, 5) == XHCI_TIMER_ARM_REFUSED, "and stays shut");
    XhciTimersOpen(&T, (PVOID)0x1234, (PVOID)&T, 16);
    CHECK(armNote(XHCI_TIMER_FRAME, 5) == XHCI_TIMER_ARM_MADE, "the next start's open undoes it");

    Case = "the cancel";
    reset(0);
    CHECK(XhciTimerCancel(&T, XHCI_TIMER_STAGE_RETRY) == 0, "never armed: nothing taken back");
    CHECK(armNote(XHCI_TIMER_STAGE_RETRY, 10) == XHCI_TIMER_ARM_MADE, "armed");
    CHECK(XhciTimerCancel(&T, XHCI_TIMER_STAGE_RETRY) == 1, "an armed timer taken back");
    CHECK(XhciTimerCancel(&T, XHCI_TIMER_STAGE_RETRY) == 0, "not twice");
    Orders = 0;
    Now = 100;
    XhciTimersRun(&T);
    CHECK(Orders == 0, "a cancelled timer never served");
    CHECK(armNote(XHCI_TIMER_STAGE_RETRY, 10) == XHCI_TIMER_ARM_MADE, "armed");
    CancelFrom = 1;
    CancelSeen = 99;
    Now = 110;
    XhciTimersRun(&T);
    CHECK(Orders == 1 && CancelSeen == 0, "claimed by the run: the cancel answers 0");
    CHECK(XhciTimerCancel(&T, XHCI_TIMER_STAGE_RETRY) == 0, "and after it has run");
    CHECK(armNote(XHCI_TIMER_STAGE_RETRY, 10) == XHCI_TIMER_ARM_MADE, "armed");
    (VOID)XhciTimersShut(&T, 1UL << XHCI_TIMER_STAGE_RETRY);
    CHECK(XhciTimerCancel(&T, XHCI_TIMER_STAGE_RETRY) == 1, "dropped by a shut: taken back");
    XhciTimersOpen(&T, (PVOID)0x1234, (PVOID)&T, 16);
    CHECK(armNote(XHCI_TIMER_STAGE_RETRY, 10) == XHCI_TIMER_ARM_MADE, "armed");
    XhciTimersClose(&T);
    CHECK(XhciTimerCancel(&T, XHCI_TIMER_STAGE_RETRY) == 1, "dropped by the close: taken back");
    CHECK(XhciTimerCancel(&T, XHCI_TIMER_COUNT) == 0, "a bad index: nothing");
    CHECK(LockNested == 0, "the table lock never nested");
}

/* ---- The delivery --------------------------------------------------- */

static void Delivery(void)
{
    XHCI_DEFER d;
    ULONG delay;
    ULONG idle;

    Case = "delivery";
    XhciDeferOpen(&d);
    delay = 0;
    CHECK(XhciDeferAsk(&d, 100, 50, &delay) == XHCI_DEFER_ARM && delay == 50,
          "the first ask arms the host's timer");
    CHECK(d.InFlight == 1 && d.Pending, "counted when armed");
    CHECK(XhciDeferAsk(&d, 110, 60, &delay) == XHCI_DEFER_NONE, "a later ask kept out");
    CHECK(XhciDeferAsk(&d, 110, 10, &delay) == XHCI_DEFER_EARLIER, "an earlier ask cancels");
    CHECK(XhciDeferCancelled(&d, 1, 112, &delay) == XHCI_DEFER_ARM && delay == 8,
          "the cancel stopped it: armed again for the rest");
    CHECK(d.InFlight == 1, "the count kept");
    CHECK(XhciDeferAsk(&d, 113, 1, &delay) == XHCI_DEFER_EARLIER, "earlier again");
    CHECK(XhciDeferCancelled(&d, 0, 113, &delay) == XHCI_DEFER_NONE,
          "the cancel failed: the queued routine keeps the count");
    CHECK(d.InFlight == 1, "the count not released by a failed cancel");
    CHECK(XhciDeferEnter(&d) == 1, "the routine enters and runs the core");
    CHECK(!d.Pending && !d.Asked, "the request consumed at the entry");
    CHECK(XhciDeferAsk(&d, 120, 30, &delay) == XHCI_DEFER_NONE,
          "an ask from the core's run is kept for the exit");
    CHECK(XhciDeferAsk(&d, 120, 20, &delay) == XHCI_DEFER_NONE, "the earliest kept");
    CHECK(XhciDeferLeave(&d, 125, &delay, &idle) == XHCI_DEFER_ARM && delay == 15 && !idle,
          "the exit arms again for the earliest asked");
    CHECK(d.InFlight == 1, "the count passed to the timer armed again");
    CHECK(XhciDeferEnter(&d) == 1, "entered");
    CHECK(XhciDeferLeave(&d, 140, &delay, &idle) == XHCI_DEFER_NONE && idle,
          "nothing asked: the count dropped, idle");
    /* The close with the timer armed: the cancel answering TRUE. */
    CHECK(XhciDeferAsk(&d, 200, 100, &delay) == XHCI_DEFER_ARM, "armed");
    CHECK(XhciDeferClose(&d, &idle) == XHCI_DEFER_CANCEL && !idle, "the close cancels");
    CHECK(XhciDeferCancelled(&d, 1, 201, &delay) == XHCI_DEFER_NONE && d.InFlight == 0,
          "stopped: the count dropped");
    CHECK(XhciDeferAsk(&d, 202, 1, &delay) == XHCI_DEFER_NONE, "nothing armed after the close");
    /* The close with the routine queued: the cancel answering FALSE. */
    XhciDeferOpen(&d);
    CHECK(XhciDeferAsk(&d, 300, 1, &delay) == XHCI_DEFER_ARM, "armed");
    CHECK(XhciDeferClose(&d, &idle) == XHCI_DEFER_CANCEL, "the close cancels");
    CHECK(XhciDeferCancelled(&d, 0, 301, &delay) == XHCI_DEFER_NONE && d.InFlight == 1,
          "the queued routine keeps its count: the drain waits");
    CHECK(XhciDeferEnter(&d) == 0, "the routine finds it closed and calls no core");
    CHECK(XhciDeferLeave(&d, 302, &delay, &idle) == XHCI_DEFER_NONE && idle && d.InFlight == 0,
          "its exit drops the last count: the drain ends");
    /* The close while the routine runs, a request made meanwhile. */
    XhciDeferOpen(&d);
    CHECK(XhciDeferAsk(&d, 400, 1, &delay) == XHCI_DEFER_ARM, "armed");
    CHECK(XhciDeferEnter(&d) == 1, "entered");
    CHECK(XhciDeferAsk(&d, 401, 5, &delay) == XHCI_DEFER_NONE, "asked while running");
    CHECK(XhciDeferClose(&d, &idle) == XHCI_DEFER_NONE && !idle, "closed while running");
    CHECK(XhciDeferLeave(&d, 402, &delay, &idle) == XHCI_DEFER_NONE && idle,
          "no re-arm after the close, the count dropped");
}

static void DeliveryMinimum(void)
{
    XHCI_DEFER d;
    ULONG delay;
    ULONG idle;

    Case = "combined delivery uses a relative delay";
    XhciDeferOpen(&d);
    CHECK(XhciDeferAsk(&d, 100, 0, &delay) == XHCI_DEFER_ARM &&
          delay == 1 && d.Due == 100,
          "a first ask due now arms with one millisecond");
    CHECK(XhciDeferEnter(&d) == 1, "the initial DPC enters");
    CHECK(XhciDeferAsk(&d, 110, 2, &delay) == XHCI_DEFER_NONE,
          "the DPC records another request for its exit");
    CHECK(XhciDeferLeave(&d, 115, &delay, &idle) == XHCI_DEFER_ARM &&
          delay == 1 && !idle && d.InFlight == 1,
          "the overdue exit re-arm uses one millisecond and keeps the count");

    XhciDeferOpen(&d);
    CHECK(XhciDeferAsk(&d, 0xFFFFFFFEUL, 10, &delay) == XHCI_DEFER_ARM,
          "a later deadline arms across wrap");
    CHECK(XhciDeferAsk(&d, 0xFFFFFFFFUL, 1, &delay) == XHCI_DEFER_EARLIER,
          "the earlier deadline replaces it");
    CHECK(XhciDeferCancelled(&d, 1, 1, &delay) == XHCI_DEFER_ARM &&
          delay == 1 && d.InFlight == 1,
          "a replacement overdue after wrap also arms one millisecond");
}

/* ---- The synchronous waiter (issue 0012) ---------------------------- */

/* A waiter of command (epoch 3, generation 40), submitted at 1,000 with the
 * default timeout: its first phase ends at 6,000, its nominal second phase
 * at 22,000 (three abort intervals and a second), its absolute bound the
 * backstop's, 1,000 + 32,000. The ladder's rungs are armed by the watchdog
 * as its callbacks run, each publishing its deadline; the cases deliver
 * them late, never, refused or for another command. */
#define W_EPOCH     3UL
#define W_GEN       40UL
#define W_SUBMIT    1000UL
#define W_NOMINAL   22000UL
#define W_BOUND     (W_SUBMIT + 32000UL)
#define W_ABORT     5000UL

static XHCI_TIMER_RUNG Rung;

static void publish(ULONG epoch, ULONG generation, ULONG phase, ULONG at, ULONG ms)
{
    Rung.Valid = 1;
    Rung.Epoch = epoch;
    Rung.Generation = generation;
    Rung.Phase = phase;
    Rung.Deadline = at + ms;
}

/* Whether the waiter gives up at `now`. */
static ULONG giveUp(ULONG now)
{
    return XhciTimerWaitGiveUp(&Rung, W_EPOCH, W_GEN, now, W_BOUND,
                               (LONG)(now - W_NOMINAL) >= 0 ? 1UL : 0UL, W_ABORT);
}

static void Waiter(void)
{
    ULONG t;

    Case = "waiter, ladder on time";
    memset(&Rung, 0, sizeof(Rung));
    publish(W_EPOCH, W_GEN, 0, W_SUBMIT, 5000);         /* the watchdog, at 6,000 */
    publish(W_EPOCH, W_GEN, 1, 6000, W_ABORT);          /* abort rung, 11,000 */
    publish(W_EPOCH, W_GEN, 1, 11000, W_ABORT);         /* 16,000 */
    publish(W_EPOCH, W_GEN, 1, 16000, W_ABORT);         /* 21,000: the last */
    CHECK(!giveUp(21500), "within the nominal wait");
    CHECK(!giveUp(W_NOMINAL), "the last rung reached within an abort interval");
    CHECK(giveUp(26001), "the last rung passed by more than an interval: stalled");

    Case = "waiter, callbacks delivered late";
    memset(&Rung, 0, sizeof(Rung));
    /* Each callback 600 ms late: the rungs drift by 600, 1,200, 1,800 ms,
     * past the one-second margin, the ladder still moving. */
    publish(W_EPOCH, W_GEN, 0, W_SUBMIT, 5000);
    publish(W_EPOCH, W_GEN, 1, 6600, W_ABORT);          /* 11,600 */
    publish(W_EPOCH, W_GEN, 1, 12200, W_ABORT);         /* 17,200 */
    publish(W_EPOCH, W_GEN, 1, 17800, W_ABORT);         /* 22,800 */
    CHECK(!giveUp(W_NOMINAL), "the nominal wait over, the ladder still moving: no reset");
    CHECK(!giveUp(22800), "at the late rung's deadline");
    CHECK(!giveUp(27000), "its verdict may still come within an interval");
    CHECK(giveUp(27801), "only a ladder that stopped is given up");
    /* The old rule gave up at 22,000 whatever the ladder: here the ladder
     * was 800 ms short of its last rung. */
    for (t = W_NOMINAL; t < 27800; t += 100) {
        if (giveUp(t)) {
            CHECK(0, "a progressing ladder given up");
            break;
        }
    }

    Case = "waiter, a callback missing";
    memset(&Rung, 0, sizeof(Rung));
    publish(W_EPOCH, W_GEN, 0, W_SUBMIT, 5000);         /* armed, never fires */
    CHECK(!giveUp(10000), "within the nominal wait");
    CHECK(giveUp(W_NOMINAL), "the watchdog's deadline long passed, nothing newer: stalled");

    Case = "waiter, an arm refused";
    memset(&Rung, 0, sizeof(Rung));                     /* nothing published */
    CHECK(!giveUp(W_NOMINAL - 1), "within the nominal wait");
    CHECK(giveUp(W_NOMINAL), "no rung of this command: given up at the nominal end");

    Case = "waiter, a stale rung of another command";
    memset(&Rung, 0, sizeof(Rung));
    publish(W_EPOCH, W_GEN - 1, 1, 21000, W_ABORT);     /* the command before */
    CHECK(giveUp(W_NOMINAL), "another generation's rung is not this ladder's");
    publish(W_EPOCH - 1, W_GEN, 1, 21000, W_ABORT);     /* the start before */
    CHECK(giveUp(W_NOMINAL), "another epoch's rung is not this ladder's");

    Case = "waiter, the absolute bound";
    memset(&Rung, 0, sizeof(Rung));
    publish(W_EPOCH, W_GEN, 1, W_BOUND, 60000);         /* a rung far ahead */
    CHECK(!giveUp(W_BOUND - 1), "moving, before the bound");
    CHECK(giveUp(W_BOUND), "the bound reached: given up whatever the ladder says");
    CHECK(XhciTimerWaitGiveUp(&Rung, W_EPOCH, W_GEN, 0xFFFFFFF0UL, 0x00000010UL, 0, W_ABORT) == 0,
          "a bound across the clock's wrap not yet reached");
    CHECK(XhciTimerWaitGiveUp(&Rung, W_EPOCH, W_GEN, 0x00000010UL, 0x00000010UL, 0, W_ABORT) == 1,
          "reached after the wrap");
}

/* ---- The rung's publication: in the order of arms ------------------ */

static void Publication(void)
{
    XHCI_TIMER_ARMED a;
    XHCI_TIMER_ARMED b;

    Case = "publication, the armed deadline";
    reset(1000);
    memset(&Rung, 0, sizeof(Rung));
    CHECK(arm(100, W_EPOCH, W_GEN, 0) == XHCI_TIMER_ARM_MADE, "armed");
    a = Armed;
    CHECK(a.Deadline == 1100, "the arm's deadline given back");
    CHECK(a.Sequence == T.Timer[0].Identity, "the arm's number given back");
    Now = 1050;                                         /* its publisher late */
    CHECK(XhciTimerRungPublish(&Rung, &a, W_EPOCH, W_GEN, 0, 0) == 1, "published");
    CHECK(Rung.Deadline == 1100, "the armed deadline, not the publisher's clock plus the interval");
    CHECK(Rung.Sequence == a.Sequence && Rung.Valid, "the arm's number held");
    CHECK(arm(100, W_EPOCH, W_GEN, 0) == XHCI_TIMER_ARM_MADE &&
              Armed.Sequence == a.Sequence + 1, "each made arm numbered after the one before");
    CHECK(arm(100, W_EPOCH, W_GEN - 1, 0) == XHCI_TIMER_ARM_STALE &&
              Armed.Sequence == 0xEEEEEEEEUL && Armed.Deadline == 0xEEEEEEEEUL,
          "a stale arm given nothing");

    Case = "publication, an older arm's publisher resumes after a newer one's";
    /* The watchdog's arm (due at 6,000) made and its publisher paused; the
     * ladder's abort rung armed from its callback, 600 ms late, and
     * published; then the paused publisher resumes. */
    reset(W_SUBMIT);
    memset(&Rung, 0, sizeof(Rung));
    CHECK(arm(5000, W_EPOCH, W_GEN, 0) == XHCI_TIMER_ARM_MADE, "the watchdog armed");
    a = Armed;
    Now = 6600;
    CHECK(armAttempt(W_ABORT, W_EPOCH, W_GEN, 1, 0) == XHCI_TIMER_ARM_MADE, "the abort rung armed");
    b = Armed;
    CHECK(XhciTimerRungPublish(&Rung, &b, W_EPOCH, W_GEN, 1, 0) == 1, "the newer rung published");
    CHECK(XhciTimerRungPublish(&Rung, &a, W_EPOCH, W_GEN, 0, 0) == 0,
          "the older arm's rung kept out");
    CHECK(Rung.Phase == 1 && Rung.Deadline == 11600 && Rung.Sequence == b.Sequence,
          "the newer rung held, its armed deadline");
    CHECK(XhciTimerWaitGiveUp(&Rung, W_EPOCH, W_GEN, 12000, W_BOUND, 1, W_ABORT) == 0,
          "the waiter sees the ladder moving, not the watchdog's passed deadline");
    CHECK(XhciTimerWaitGiveUp(&Rung, W_EPOCH, W_GEN, 16601, W_BOUND, 1, W_ABORT) == 1,
          "and gives up only when the newer rung stopped");

    Case = "publication, in order";
    memset(&Rung, 0, sizeof(Rung));
    CHECK(XhciTimerRungPublish(&Rung, &a, W_EPOCH, W_GEN, 0, 0) == 1, "the older first");
    CHECK(XhciTimerRungPublish(&Rung, &b, W_EPOCH, W_GEN, 1, 0) == 1, "the newer replaces it");
    CHECK(Rung.Phase == 1 && Rung.Deadline == 11600, "the newer rung held");

    Case = "publication, the same rung armed twice";
    reset(1000);
    memset(&Rung, 0, sizeof(Rung));
    T.Sequence = 0xFFFFFFFEUL;                          /* the numbers wrap */
    CHECK(armAttempt(W_ABORT, W_EPOCH, W_GEN, 1, 2) == XHCI_TIMER_ARM_MADE, "armed");
    a = Armed;
    Now = 1200;
    CHECK(armAttempt(W_ABORT, W_EPOCH, W_GEN, 1, 2) == XHCI_TIMER_ARM_MADE, "armed again");
    b = Armed;
    CHECK(a.Sequence == 0xFFFFFFFFUL && b.Sequence == 0, "numbered across the wrap");
    CHECK(XhciTimerRungPublish(&Rung, &b, W_EPOCH, W_GEN, 1, 2) == 1, "the later arm published");
    CHECK(XhciTimerRungPublish(&Rung, &a, W_EPOCH, W_GEN, 1, 2) == 0,
          "the earlier arm of the same rung kept out, across the wrap");
    CHECK(Rung.Deadline == 6200, "the later arm's deadline held");

    Case = "publication, the order of the watchdog's arms";
    memset(&Rung, 0, sizeof(Rung));
    a.Sequence = 10;
    a.Deadline = 5000;
    b.Sequence = 9;
    b.Deadline = 7000;
    CHECK(XhciTimerRungPublish(&Rung, &a, W_EPOCH, W_GEN, 1, 3) == 1, "attempt 3");
    CHECK(XhciTimerRungPublish(&Rung, &b, W_EPOCH, W_GEN, 1, 2) == 0, "an earlier attempt kept out");
    CHECK(XhciTimerRungPublish(&Rung, &b, W_EPOCH, W_GEN, 0, 9) == 0, "an earlier phase kept out");
    CHECK(XhciTimerRungPublish(&Rung, &b, W_EPOCH, W_GEN - 1, 1, 9) == 0,
          "an earlier generation kept out");
    b.Sequence = 99;
    CHECK(XhciTimerRungPublish(&Rung, &b, W_EPOCH - 1, W_GEN + 5, 1, 9) == 0,
          "an earlier start's arm kept out, whatever its number");
    CHECK(Rung.Attempt == 3 && Rung.Deadline == 5000, "the newest held");
    CHECK(XhciTimerRungPublish(&Rung, &b, W_EPOCH, W_GEN, 1, 4) == 1, "a later attempt replaces it");
    CHECK(XhciTimerRungPublish(&Rung, &a, W_EPOCH + 1, 1, 0, 0) == 1, "a later start replaces it");
    memset(&Rung, 0, sizeof(Rung));
    CHECK(XhciTimerRungPublish(&Rung, &b, 0x00000002UL, 1, 0, 0) == 1 &&
              XhciTimerRungPublish(&Rung, &a, 0xFFFFFFFFUL, 1, 0, 0) == 0,
          "the starts compared across the wrap");
}

/* ---- The waiter's loop, modelled -------------------------------------
 * rdc-usb-windows's hcdCommandWaitIsolated on the modelled clock: each look
 * takes the decision (XhciTimerWaitGiveUp, in either phase), then the work
 * after it (the verdict's handling, the lock's release, the drain) takes
 * workMs, then the wait's length is read (XhciTimerWaitSlice), then the
 * thread may be delayed MDelayMs before its relative wait begins (a
 * scheduling delay no relative wait can exclude). No verdict comes. The two
 * flags are the mutants of the loop: the bound looked at only in the second
 * phase, and the slice read at the look, before the work. */
#define M_SLICE     10UL
#define M_AGE       32000UL

static ULONG MGateByPhase;
static ULONG MSliceAtLook;
static ULONG MWaits;
static ULONG MWaitsLate;        /* waits begun at or after the bound */
static ULONG MOverrun;          /* waits ending after the bound */
static ULONG MDelayMs;          /* between the slice's read and the wait */
static ULONG MLateMax;          /* the latest a wait began after the bound */
static ULONG MOverMax;          /* the furthest a wait ended past the bound */
static ULONG MPhase;            /* the phase given up in */

static ULONG model(ULONG submitAt, ULONG returnAt, ULONG phase1Ms, ULONG phase2Ms,
                   ULONG workMs)
{
    ULONG now = returnAt;
    ULONG bound = submitAt + M_AGE;
    ULONG phase1End = returnAt + phase1Ms;
    ULONG phase2End = 0;
    ULONG phase = 1;
    ULONG nominal;
    ULONG expired;
    ULONG slice;
    ULONG looks = 0;

    MWaits = 0;
    MWaitsLate = 0;
    MOverrun = 0;
    MLateMax = 0;
    MOverMax = 0;
    MPhase = 0;
    for (;;) {
        if (phase == 1 && (LONG)(now - phase1End) >= 0) {
            phase = 2;
            phase2End = now + phase2Ms;
        }
        nominal = (phase == 2 && (LONG)(now - phase2End) >= 0) ? 1UL : 0UL;
        if (MGateByPhase && phase != 2) {
            expired = 0;
        } else {
            expired = XhciTimerWaitGiveUp(&Rung, W_EPOCH, W_GEN, now, bound,
                                          nominal, W_ABORT);
        }
        slice = XhciTimerWaitSlice(now, bound, M_SLICE);
        if (expired) {
            MPhase = phase;
            return now;
        }
        if (++looks > 1000000UL) {
            CHECK(0, "the wait never ends");
            return now;
        }
        now += workMs;
        if (!MSliceAtLook) {
            slice = XhciTimerWaitSlice(now, bound, M_SLICE);
        }
        if (slice != 0) {
            now += MDelayMs;
            MWaits++;
            if ((LONG)(now - bound) >= 0) {
                MWaitsLate++;
                if (now - bound > MLateMax) {
                    MLateMax = now - bound;
                }
            }
            now += slice;
            if ((LONG)(now - bound) > 0) {
                MOverrun++;
                if (now - bound > MOverMax) {
                    MOverMax = now - bound;
                }
            }
        }
    }
}

static void WaiterLoop(void)
{
    ULONG at;

    Case = "waiter, the slice";
    CHECK(XhciTimerWaitSlice(1000, 33000, M_SLICE) == M_SLICE, "far from the bound: the slice");
    CHECK(XhciTimerWaitSlice(32997, 33000, M_SLICE) == 3, "near it: the time left");
    CHECK(XhciTimerWaitSlice(33000, 33000, M_SLICE) == 0, "at it: no wait");
    CHECK(XhciTimerWaitSlice(33001, 33000, M_SLICE) == 0, "past it: no wait");
    CHECK(XhciTimerWaitSlice(0xFFFFFFFCUL, 0x00000002UL, M_SLICE) == 6, "across the wrap");
    CHECK(XhciTimerWaitSlice(0x00000002UL, 0x00000002UL, M_SLICE) == 0, "reached after the wrap");

    Case = "waiter, a submit returning past the bound";
    memset(&Rung, 0, sizeof(Rung));
    at = model(1000, 1000 + M_AGE + 1000, 5000, 16000, 1);
    CHECK(at == 1000 + M_AGE + 1000, "given up at the first look");
    CHECK(MPhase == 1, "in the first phase");
    CHECK(MWaits == 0, "no wait begun");

    Case = "waiter, the work before a wait uses up the time left";
    memset(&Rung, 0, sizeof(Rung));
    publish(W_EPOCH, W_GEN, 1, 1000, 60000);            /* moving past the bound */
    at = model(1000, 1000, 5000, 16000, 7);
    CHECK(MWaitsLate == 0, "no wait begun at or after the bound");
    CHECK(MOverrun == 0, "no wait ending after it");
    CHECK((LONG)(at - (1000 + M_AGE)) >= 0 && (LONG)(at - (1000 + M_AGE)) < 7,
          "given up at the first look at or after the bound");
    CHECK(MPhase == 2, "in the second phase");
    at = model(1000, 1000, 5000, 16000, 0);
    CHECK(at == 1000 + M_AGE && MOverrun == 0, "with no work, given up at the bound itself");

    Case = "waiter, a delay between the slice's read and the wait";
    /* A relative wait cannot exclude it: a wait may begin up to the delay
     * after the bound and end up to the delay past it (its length never
     * more than the time left when read), and the give-up comes at the
     * next look, within one slice, the work and the delay of the bound. */
    {
        ULONG work;
        ULONG delay;
        ULONG late = 0;
        ULONG bad = 0;

        for (work = 0; work <= 12; work++) {
            for (delay = 0; delay <= 12; delay++) {
                MDelayMs = delay;
                at = model(1000, 1000, 5000, 16000, work);
                if (MLateMax > delay || MOverMax > delay ||
                    (LONG)(at - (1000 + M_AGE)) < 0 ||
                    at - (1000 + M_AGE) > M_SLICE + work + delay) {
                    bad++;
                }
                if (MWaitsLate != 0) {
                    late++;
                }
            }
        }
        MDelayMs = 0;
        CHECK(bad == 0, "every wait within the delay of the bound, the give-up within a slice, the work and the delay");
        CHECK(late != 0, "the delay does start some waits after the bound (the gap is real)");
    }
}

int main(void)
{
    Arms();
    Wrap();
    EarlyLate();
    ClaimedDeadline();
    Reentrant();
    Others();
    Delivery();
    DeliveryMinimum();
    Waiter();
    Publication();
    WaiterLoop();
    printf("test_xhci_timers: %d failures\n", Fails);
    return Fails ? 1 : 0;
}

/* Synthetic retry clock; context: any, no lock acquired. */
RDCU_U32 RdcuSvcClockUnits(void) { return 0; }
/* Retry disabled model; context: work/deferred, controller lock held. */
void RdcuSvcRetryFacts(RDCU_HOST *host, RDCU_RETRY_FACTS *out)
{
    (void)host;
    out->MessageLost = 0;
    out->MessageBarred = 0;
    out->MessageQueryReleased = 0;
    out->MessageRemoval = 0;
    out->Powered = 0;
    out->SuspendedWhilePowered = 0;
    out->Started = 0;
    out->WindowLive = 0;
    out->LifetimeAdmitted = 0;
}
