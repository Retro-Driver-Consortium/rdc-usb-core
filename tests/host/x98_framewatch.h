/* Shared record 0074 assertions on each core's poll and contract front.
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
    WatchPoll(at + 249);
    CHECK(!Hc->Failed && Host.Failed == 0 && WatchLogs == 0 && W_BUSY(), "249 ms still pending");
    WatchPoll(at + 250);
    CHECK(Hc->Failed && Host.Failed == 1 && WatchLogs == 1, "250 ms fails and reports stopped counter");
    WatchPoll(at + 251);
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
    CHECK(!Hc->Failed && WatchLogs == 0, "600 ms gaps restart watch");
    WatchPoll(at + 2800);
    CHECK(Hc->Failed && Host.Failed == 1 && WatchLogs == 1, "400 ms gap covers stall threshold");
    WatchEnd();

    WatchFresh();
    at = RdcuSvcClockMs();
    WatchPoll(at);
    WatchPoll(at + 249);
    CHECK(W_STOP(), "stop before stall");
    W_RELEASE();
    /* Poison the old run at the front's next start, before its first poll. */
    Hc->FrameWatch.Synced = 1;
    Hc->FrameWatch.Since = at;
    Hc->FrameWatch.Last = at + 249;
    Hc->PortStand[1] = 2;
    CHECK(W_START() == RDCU_OK, "restart");
    CHECK(!Hc->FrameWatch.Synced && Hc->PortStand[1] == 0, "start clears old watch and port run");
    W_FREEZE(1);
    at = RdcuSvcClockMs();
    WatchPoll(at);
    WatchPoll(at + 249);
    CHECK(!Hc->Failed && WatchLogs == 0, "new run has its own 250 ms budget");
    WatchEnd();
}
