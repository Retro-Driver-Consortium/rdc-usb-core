/* Shared records 0074 and 0125 assertions on each core's poll and contract front.
 * The including replay supplies the model adapters below.
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
extern void (*UsbLogTap)(const char *Line);
static int WatchLogs, StandLogs;
static void WatchLog(const char *line)
{
    if (strstr(line, "frame counter stopped at") != NULL) WatchLogs++;
    if (strstr(line, "change set on 3 polls in a row") != NULL) StandLogs++;
}
static void WatchPoll(ULONG at)
{
    FhSetClock(at);
    FhSetContext(FH_CTX_DEFERRED);
    UsbCtlDeferred(Hc);
    FhSetContext(FH_CTX_WORK);
}
/* n passes, each ms after the one before, the first ms after at. */
static ULONG WatchRun(ULONG at, int n, ULONG ms)
{
    while (n-- > 0) {
        at += ms;
        WatchPoll(at);
    }
    return at;
}
static void WatchFresh(void)
{
    W_FRESH();
    CHECK(W_START() == RDCU_OK, "watch start");
    W_FREEZE(1);
    WatchLogs = StandLogs = 0;
    UsbLogTap = WatchLog;
}
static void WatchEnd(void)
{
    W_ACTIVE();
    CHECK(W_STOP(), "watch stop");
    W_END();
    UsbLogTap = NULL;
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "watch blocks returned");
    NoViolation();
}
/* The whole machine stands still between two passes, the controller with
   it: the counter reads the same after it and then runs on. */
static void HeldRuns(RDCU_U32 us, void *context)
{
    (void)us;
    (void)context;
    W_FREEZE(0);
}
static void WatchHeld(void)
{
    static const ULONG held[] = { 250, 254, 499, 500, 501, 2000, 10000 };
    ULONG at;
    int i, k;

    WatchFresh();
    at = RdcuSvcClockMs();
    for (k = 0; k < 7; k++) {
        for (i = 0; i < 10; i++) {
            W_FREEZE(1);
            WatchPoll(at);
            at += held[k];
            WatchPoll(at);
            at = WatchRun(at, 3, 10);
            W_FREEZE(0);
            at = WatchRun(at, 5, 10);
        }
        CHECK(!Hc->Failed && Host.Failed == 0 && WatchLogs == 0, "a standstill of the machine fails no controller");
    }
    WatchEnd();
    /* standstills one after another, no time to run between them but the
       passes' own stalls, in which the counter moves */
    WatchFresh();
    at = RdcuSvcClockMs();
    WatchPoll(at);
    for (i = 0; i < 40; i++) {
        W_FREEZE(1);
        FhStallHook = HeldRuns;
        at = WatchRun(at, 1, 250);
        FhStallHook = NULL;
    }
    CHECK(!Hc->Failed && Host.Failed == 0 && WatchLogs == 0, "standstills one after another fail no controller");
    WatchEnd();
    /* the same standstills over a controller that is dead: still found */
    for (k = 0; k < 7; k++) {
        WatchFresh();
        at = RdcuSvcClockMs();
        WatchPoll(at);
        at = WatchRun(at, 1, held[k]);
        at = WatchRun(at, 5, 55);
        CHECK(!Hc->Failed, "a dead controller, five passes after a standstill");
        WatchRun(at, 2, 55);
        CHECK(Hc->Failed && Host.Failed == 1 && WatchLogs == 1, "a dead controller found after a standstill");
        WatchEnd();
    }
}
/* A dead controller under a host that passes 18 or 5 times a second, and
   one that never passes within the gap. */
static void WatchRates(void)
{
    static const ULONG step[] = { 55, 200 };
    ULONG at;
    int k;

    for (k = 0; k < 2; k++) {
        WatchFresh();
        at = RdcuSvcClockMs();
        WatchPoll(at);
        at = WatchRun(at, 6, step[k]);
        CHECK(!Hc->Failed && WatchLogs == 0, "slow passes: six are not enough");
        WatchRun(at, 1, step[k]);
        CHECK(Hc->Failed && Host.Failed == 1 && WatchLogs == 1, "slow passes: found at the seventh, 385 ms and 1.4 s");
        WatchEnd();
    }
    WatchFresh();
    at = RdcuSvcClockMs();
    WatchPoll(at);
    WatchRun(at, 100, 600);
    CHECK(!Hc->Failed && WatchLogs == 0, "passes 600 ms apart never fail a controller");
    WatchEnd();
    /* gaps on both sides of the bound by turns: the short ones add up */
    WatchFresh();
    at = RdcuSvcClockMs();
    WatchPoll(at);
    for (k = 0; k < 5; k++) at = WatchRun(WatchRun(at, 1, 510), 1, 490);
    CHECK(!Hc->Failed, "gaps by turns: five short ones are not enough");
    WatchRun(WatchRun(at, 1, 510), 1, 490);
    CHECK(Hc->Failed && Host.Failed == 1 && WatchLogs == 1, "gaps by turns: found at the sixth short one");
    WatchEnd();
}
/* The clock set back or on by an hour or a day. */
static void WatchClock(void)
{
    static const ULONG jump[] = { 3600000UL, (ULONG)0 - 3600000UL, 86400000UL, (ULONG)0 - 86400000UL };
    ULONG at;
    int k;

    for (k = 0; k < 4; k++) {
        WatchFresh();
        FhSetClock(100000000UL);
        at = RdcuSvcClockMs();
        WatchPoll(at);
        at = WatchRun(at, 4, 55);
        at = WatchRun(at, 1, jump[k]);
        at = WatchRun(at, 2, 55);
        CHECK(!Hc->Failed && WatchLogs == 0, "a clock that jumps is no evidence");
        WatchRun(at, 1, 55);
        CHECK(Hc->Failed && Host.Failed == 1 && WatchLogs == 1, "a dead controller found after the jump");
        WatchEnd();
    }
}
static void FrameWatchCases(void)
{
    ULONG at;
    int i, mode;
    WatchFresh();
    W_QUEUE();
    at = RdcuSvcClockMs();
    memset(&Hc->FrameWatch, 0, sizeof(Hc->FrameWatch));
    WatchPoll(at);
    CHECK(!Hc->Failed, "first frozen reading does not fail");
    WatchRun(at, 4, 50);
    WatchPoll(at + 249);
    CHECK(!Hc->Failed && Host.Failed == 0 && WatchLogs == 0 && W_BUSY(), "249 ms still pending");
    WatchPoll(at + 250);
    WatchPoll(at + 251);
    CHECK(!Hc->Failed && Host.Failed == 0 && WatchLogs == 0 && W_BUSY(), "250 ms: two proofs are not enough");
    WatchPoll(at + 252);
    CHECK(Hc->Failed && Host.Failed == 1 && WatchLogs == 1, "250 ms and the third proof fail and report stopped counter");
    WatchPoll(at + 253);
    WatchPoll(at + 500);
    CHECK(Host.Failed == 1 && WatchLogs == 1, "failure and log once");
    CHECK(W_IO(), "queued request ends once with IO error");
    W_CLOSE();
    WatchEnd();

    WatchFresh();
    W_FREEZE(0);
    at = RdcuSvcClockMs();
    for (i = 0; i <= 20; i++) WatchPoll(at + i * 100);
    CHECK(!Hc->Failed && Host.Failed == 0 && WatchLogs == 0, "moving counter for two seconds");
    WatchEnd();

    for (mode = 0; mode < W_MODES; mode++) {
        WatchFresh();
        at = RdcuSvcClockMs();
        WatchPoll(at);
        CHECK(Hc->FrameWatch.Synced, "active state arms watch before state change");
        W_INACTIVE(mode);
        for (i = 0; i <= 8; i++) WatchPoll(at + i * 100);
        CHECK(!Hc->FrameWatch.Synced && !Hc->Failed && Host.Failed == 0 && WatchLogs == 0, "inactive state disarms watch");
        WatchEnd();
    }
    WatchFresh();
    at = RdcuSvcClockMs();
    for (i = 0; i < 5; i++) WatchPoll(at + i * 600);
    CHECK(!Hc->Failed && WatchLogs == 0, "600 ms gaps add nothing");
    WatchPoll(at + 2800);
    CHECK(!Hc->Failed && WatchLogs == 0, "a 400 ms gap counts as one step");
    WatchRun(at + 2800, 3, 200);
    CHECK(!Hc->Failed && WatchLogs == 0, "four steps are not enough");
    WatchPoll(at + 3600);
    WatchRun(at + 3600, 2, 10);
    CHECK(Hc->Failed && Host.Failed == 1 && WatchLogs == 1, "the fifth step covers the stall threshold");
    WatchEnd();
    WatchHeld();
    WatchRates();
    WatchClock();

    WatchFresh();
    at = RdcuSvcClockMs();
    WatchPoll(at);
    WatchRun(at, 4, 50);
    CHECK(W_STOP(), "stop before stall");
    W_RELEASE();
    /* Poison the old run at the front's next start, before its first poll. */
    Hc->FrameWatch.Synced = 1;
    Hc->FrameWatch.Seen = 249;
    Hc->FrameWatch.Last = at + 249;
    Hc->PortStand[1] = 2;
    CHECK(W_START() == RDCU_OK, "restart");
    CHECK(!Hc->FrameWatch.Synced && Hc->PortStand[1] == 0, "start clears old watch and port run");
    W_FREEZE(1);
    at = RdcuSvcClockMs();
    WatchPoll(at);
    WatchRun(at, 4, 50);
    CHECK(!Hc->Failed && WatchLogs == 0, "new run has its own 250 ms budget");
    WatchEnd();
}
