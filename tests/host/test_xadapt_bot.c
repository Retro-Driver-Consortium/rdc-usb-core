/*
 * Bulk-Only accepted-transfer observations (record 0079 step 2).
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
/* Restore the test runner's entry point after renaming the included suite. */
#undef main
#define main xadaptRegressionMain
#include "test_xhci_adapt.c"
#undef main
#ifdef RDCU_TEST_WRAPPED
#define main RdcuTestMain
#endif

/* Context: work; no lock held; the fake completion runs deferred. */
static void botAccepted(void)
{
    OWN a[HCD_PIPE_XFERS + 1];
    UCHAR cbw[31], cdb[16];
    ULONG i, before;
    RDCU_TOKEN word;
    caseStart("0079: accepted, waiting, gated, cancelled and fill-refused BOT");
    rig();
    Dev->BotShape = 1; Dev->BotDciOut = Bulk->Dci; Dev->BotDciIn = 3;
    memset(cdb, 0, sizeof(cdb));
    XhciBotBuildCbw(cbw, 9, 0, 0, cdb, 6);
    XhciBotInit(&Dev->Bot); XhciBotSelected(&Dev->Bot, 1, 0);
    ownInit(&a[0], BulkH, 31); a[0].X.Buffer = cbw;
    Dev->BotLatch = 1;
    CHECK(submit(&a[0]) == RDCU_OK, "CBW accepted");
    CHECK(!Dev->BotLatch && Dev->Bot.State == XHCI_BOT_CBW_SENT,
          "admission clears latch and reads CBW snapshot");
    memset(cbw, 0xDD, sizeof(cbw));
    before = Dev->Bot.Events;
    ringDone(Bulk, 31, XHCI_USBD_STATUS_SUCCESS);
    CHECK(Dev->Bot.Events == before + 1 && Dev->Bot.State == XHCI_BOT_STATUS,
          "completion once before callback, captured CBW survived client change");
    for (i = 0; i < HCD_PIPE_XFERS + 1; i++) {
        ownInit(&a[i], BulkH, 512);
        CHECK(submit(&a[i]) == RDCU_OK, "accepted with last waiting");
    }
    before = Dev->Bot.Events;
    CHECK(recOf(Bulk, &a[HCD_PIPE_XFERS]) == NULL, "last is waiting");
    FhSetContext(FH_CTX_DEFERRED);
    CHECK(RdcuXferCancelRequest(BulkH) != 0, "cancel recorded");
    FhSetContext(FH_CTX_WORK);
    (void)RdcuCtlWork(Ctl, RDCU_NULL); deferred();
    CHECK(Dev->Bot.Events == before + HCD_PIPE_XFERS + 1,
          "every accepted cancellation observed once including waiting");
    before = Dev->Bot.Events;
    Bulk->Host->Gate = 1;
    ownInit(&a[0], BulkH, 512); Dev->BotLatch = 1;
    CHECK(submit(&a[0]) == RDCU_OK && !Dev->BotLatch && recOf(Bulk, &a[0]) == NULL,
          "gated acceptance invalidates latch without publication");
    CHECK(Dev->Bot.Events == before + 1, "gated admission observed");
    FhSetContext(FH_CTX_DEFERRED);
    (void)RdcuXferCancelRequest(BulkH);
    FhSetContext(FH_CTX_WORK); (void)RdcuCtlWork(Ctl, RDCU_NULL); deferred();
    CHECK(Dev->Bot.Events == before + 2, "gated cancel observed once");
    Bulk->Host->Gate = 0;
    before = Dev->Bot.Events;
    ownInit(&a[0], BulkH, 512);
    i = Core->MapGrant; Core->MapGrant = 0;
    CHECK(submit(&a[0]) == RDCU_OK, "fill refusal still accepted");
    Core->MapGrant = i;
    deferred();
    CHECK(Dev->Bot.Events == before + 2 && a[0].Calls == 1,
          "fill refusal observed once before callback");
    word = RdcuSvcCtlLock(&HostA);
    Dev->BotLatch = 1;
    RdcuXhciBotAdmitOutside(RdcuXhciDevHandle(Dev));
    RdcuSvcCtlUnlock(&HostA, word);
    CHECK(!Dev->BotLatch, "outside host admission invalidates latch");
    unrig(); caseEnd();
}

static UCHAR Window[32];
static ULONG MapCount, UnmapCount;
/* Context: deferred/work; no lock held; bounded temporary mapping model. */
static RDCU_STATUS windowMap(RDCU_HOST *host, RDCU_XFER *xfer,
                              RDCU_SIZE off, RDCU_SIZE len, void **va)
{
    (void)host; (void)xfer;
    CHECK(off == 0 && len <= 32 && !FhCtlHeld(), "bounded window outside lock");
    *va = Window; MapCount++;
    return RDCU_OK;
}
/* Context: deferred/work; no lock held; mapping's storage expires now. */
static void poisonUnmap(RDCU_HOST *host, RDCU_XFER *xfer, void *va)
{
    (void)host; (void)xfer;
    CHECK(va == Window && !FhCtlHeld(), "unmap outside lock");
    memset(Window, 0xDD, sizeof(Window)); UnmapCount++;
}
/* Context: work; no lock held; completion runs deferred. */
static void botWindow(void)
{
    OWN a;
    ULONG before;
    UCHAR cdb[16];
    caseStart("0079: base carrier, staged window, poison on unmap, full moved length");
    rig();
    HostA.XbufMapHook = windowMap; HostA.XbufUnmapHook = poisonUnmap;
    MapCount = UnmapCount = 0;
    Dev->BotShape = 1; Dev->BotDciOut = Bulk->Dci; Dev->BotDciIn = 3;
    XhciBotInit(&Dev->Bot); XhciBotSelected(&Dev->Bot, 1, 0);
    memset(cdb, 0, sizeof(cdb));
    XhciBotBuildCbw(Window, 9, 0, 0, cdb, 6);
    ownInit(&a, BulkH, 31);
    CHECK(submit(&a) == RDCU_OK && Dev->Bot.State == XHCI_BOT_CBW_SENT,
          "base carrier snapshots mapped CBW before unmap poison");
    ringDone(Bulk, 31, XHCI_USBD_STATUS_SUCCESS);
    CHECK(MapCount == 1 && UnmapCount == 1, "one submit mapping balanced");
    Bulk->Dci = 3; Bulk->Ep.DirectionIn = 1;
    Dev->Pipes[4] = NULL; Dev->Pipes[3] = Bulk;
    memset(Window, 0, sizeof(Window));
    Window[0] = 0x55; Window[1] = 0x53; Window[2] = 0x42; Window[3] = 0x53; Window[4] = 9;
    ownInit(&a, BulkH, 13); a.X.Direction = RDCU_DIR_IN;
    CHECK(submit(&a) == RDCU_OK, "CSW accepted");
    before = Dev->Bot.Events;
    ringDone(Bulk, 13, XHCI_USBD_STATUS_SUCCESS);
    CHECK(Dev->Bot.Events == before + 1 && Dev->Bot.State == XHCI_BOT_IDLE,
          "CSW captured before poison and observed once");
    CHECK(MapCount == 2 && UnmapCount == 2 && HostA.XbufMapped == 0,
          "completion mapping balanced");
    Dev->Bot.State = XHCI_BOT_DATA; Dev->Bot.Length = 512;
    Dev->Bot.Moved = 0; Dev->Bot.DirIn = 1;
    ownInit(&a, BulkH, 512); a.X.Direction = RDCU_DIR_IN;
    CHECK(submit(&a) == RDCU_OK, "larger IN accepted");
    ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
    CHECK(Dev->Bot.Moved == 512 && a.Actual == 512,
          "32 byte snapshot retains complete actual length");
    HostA.XbufMapHook = NULL; HostA.XbufUnmapHook = NULL;
    unrig(); caseEnd();
}

static ULONG BridgeCalls;
/* Context: deferred/work; no lock held; bytes still belong to the host. */
static void bridgeDone(RDCU_XFER *x)
{
    RDCU_XHCI_XFER *part = (RDCU_XHCI_XFER *)x->Context;
    UCHAR lun;
    ULONG events;
    lun = 0xDD; events = Dev->Bot.Events;
    CHECK(part->Bot.Observed && part->Bot.EndBytes == 1 &&
          part->Bot.End[0] == 2 && Dev->Bot.MaxLun == 2,
          "part snapshot observed before callback");
    CHECK(Dev->Bot.Events == events && lun == 0xDD,
          "callback does not feed a second observation");
    BridgeCalls++;
}
/* Context: work; no lock held; observations also run inside the work pass. */
static void botOwnership(void)
{
    OWN a[HCD_PIPE_XFERS + 1];
    RDCU_XHCI_XFER part;
    ULONG i, before;
    caseStart("0079: HostEnd bridge, at-once completion and waiting promotion");
    rig();
    Dev->BotShape = 1; Dev->BotDciOut = Bulk->Dci; Dev->BotDciIn = 3;
    XhciBotInit(&Dev->Bot); XhciBotSelected(&Dev->Bot, 1, 0);
    ownInit(&a[0], Ep0H, 1);
    memset(&part, 0, sizeof(part)); part.Xfer = a[0].X;
    part.Xfer.Direction = RDCU_DIR_IN;
    part.Xfer.Setup[0] = 0xA1; part.Xfer.Setup[1] = XHCI_BOT_REQ_MAX_LUN;
    part.Xfer.Setup[6] = 1;
    part.Xfer.Flags |= RDCU_XFER_XHCI_BOT;
    part.Bot.HostEnd = 0; part.Xfer.Complete = bridgeDone;
    part.Xfer.Context = &part;
    { static UCHAR lun = 2; part.Xfer.Buffer = &lun; }
    BridgeCalls = 0;
    CHECK(RdcuXferSubmit(Ep0H, &part.Xfer) == RDCU_OK, "part carrier accepted");
    ringDone(&Dev->Ep0Pipe, 1, XHCI_USBD_STATUS_SUCCESS);
    CHECK(BridgeCalls == 1, "bridge callback once");
    Obj->AtOnce = 1;
    ownInit(&a[0], BulkH, 512);
    before = Dev->Bot.Events;
    CHECK(submit(&a[0]) == RDCU_OK, "at-once transfer accepted");
    retire(Bulk, 512); WorkCallbackOk = 1; asked(); WorkCallbackOk = 0;
    CHECK(a[0].Calls == 1 && Dev->Bot.Events == before + 2,
          "at-once admission and end observed once each");
    Obj->AtOnce = 0;
    for (i = 0; i <= HCD_PIPE_XFERS; i++) {
        ownInit(&a[i], BulkH, 512);
        CHECK(submit(&a[i]) == RDCU_OK, "promotion fixture accepted");
    }
    before = Dev->Bot.Events; Dev->BotLatch = 1;
    ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
    CHECK(recOf(Bulk, &a[HCD_PIPE_XFERS]) != NULL &&
          Dev->Bot.Events == before + 1 && Dev->BotLatch == 1,
          "promotion neither submits again nor invalidates the latch twice");
    for (i = 1; i <= HCD_PIPE_XFERS; i++) {
        ringDone(Bulk, 512, XHCI_USBD_STATUS_SUCCESS);
    }
    CHECK(Dev->Bot.Events == before + HCD_PIPE_XFERS + 1,
          "every promoted completion observed once");
    unrig(); caseEnd();
}

/* Context: work; no lock held. Only the real core idle check varies. */
static void latchBusy(void)
{
    OWN a[HCD_PIPE_XFERS + 1];
    ULONG i;
    caseStart("0079: latch refuses outstanding, waiting and gated core transfers");
    rig();
    Dev->Location = 1;
    Dev->BotShape = 1; Dev->Bot.MaxLun = 0; Dev->Bot.State = XHCI_BOT_IDLE;
    Core->Ports[0].Device=Dev;
    Dev->BotFenced=Dev->BotLatch=1;
    Dev->BotRecorded.Source=XHCI_BOT_ID_80H;
    CHECK(XhciBotLatch(Core, Dev), "idle core can latch");
    ownInit(&a[0], BulkH, 512);
    CHECK(submit(&a[0]) == RDCU_E_REFUSED && !Dev->BotLatch,
          "a fenced admission invalidates the snapshot without reaching the pipe");
    Dev->BotKeeping=Dev->BotFenced=0;
    for (i = 0; i <= HCD_PIPE_XFERS; i++) {
        ownInit(&a[i], BulkH, 512);
        CHECK(submit(&a[i]) == RDCU_OK, "busy fixture accepted");
        Dev->Bot.State = XHCI_BOT_IDLE;
        CHECK(!XhciBotLatch(Core, Dev) && !Dev->BotLatch,
              "outstanding or waiting work refuses latch");
    }
    FhSetContext(FH_CTX_DEFERRED); (void)RdcuXferCancelRequest(BulkH);
    FhSetContext(FH_CTX_WORK); (void)RdcuCtlWork(Ctl, RDCU_NULL); deferred();
    Dev->Bot.State = XHCI_BOT_IDLE;
    Dev->BotFenced=Dev->BotLatch=1;
    CHECK(XhciBotLatch(Core, Dev), "retired core work permits latch again");
    Dev->BotFenced=Dev->BotKeeping=0;
    Bulk->Host->Gate = 1;
    ownInit(&a[0], BulkH, 512);
    CHECK(submit(&a[0]) == RDCU_OK, "gated fixture accepted");
    Dev->Bot.State = XHCI_BOT_IDLE;
    CHECK(!XhciBotLatch(Core, Dev) && !Dev->BotLatch, "gated work refuses latch");
    FhSetContext(FH_CTX_DEFERRED); (void)RdcuXferCancelRequest(BulkH);
    FhSetContext(FH_CTX_WORK); (void)RdcuCtlWork(Ctl, RDCU_NULL); deferred();
    Bulk->Host->Gate = 0;
    Core->Ports[0].Device=NULL;
    unrig(); caseEnd();
}

/* Context: work; no lock held. */
int main(void)
{
    latchBusy(); botAccepted(); botWindow(); botOwnership();
    testAtOnce(); testTransfers(); testCancel(); testGate();
    printf("test_xadapt_bot: %lu checks, %d failures\n", Checks, Fails);
    return Fails != 0;
}
