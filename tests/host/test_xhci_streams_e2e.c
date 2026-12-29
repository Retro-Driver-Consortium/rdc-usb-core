/*
 * test_xhci_streams_e2e.c - a bulk streams endpoint from the contract's
 * entries down to the controller's rings (design record 0123, "What stays
 * unproved"): every file of src/xhci and the units of src/common its image
 * links, unaltered and with no stub, on the fake host of the host contract,
 * against the controller model of xhci_model.c. Two streams of a bulk IN
 * pipe, a transfer on each: one cancelled beside the other by each request
 * form, with late events; the cancel's commands never completing; and the
 * device leaving, down to Disable Slot and the stream memory given back.
 * And the query's count, and an open and a close against each answer of the
 * controller, with the stream memory's fate after each.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rdcuhost.h"
#include "rdcustream.h"
#include "xhci_adapt.h"
#include "fakehost.h"
#include "xhci_model.h"

static int Fails;
static const char *Case = "";

#define CHECK(cond, what) \
    do { if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

#define LEN         512
#define TIMEOUT_MS  500

static RDCU_HOST Host;
static RDCU_CTL *Ctl;
static RDCU_DEV *Dev;
static RDCU_PIPE *Pipe;
static RDCU_PIPE *Stream[2];
static RDCU_SETTING Settings[RDCU_SET_COUNT];
static RDCU_START Start;
static RDCU_STARTED Started;
static RDCU_U32 Window[MODEL_WINDOW / 4];

typedef struct {
    RDCU_XFER X;
    RDCU_U8 *Data;
    RDCU_DEVADDR Pa;
    int Done;
    RDCU_STATUS Status;
    RDCU_SIZE Actual;
    RDCU_U32 StateAtDone;       /* the endpoint's, in the callback */
} T;

static T A, B;

/* Each stream's transfers, one after another: each completion submits the
 * next on the same stream and then, from transfer AskFrom on, asks the
 * stream's cancel whatever the submit answered - a request made while the
 * close that would serve it may be waiting. With AskFrom 1 the first
 * callback only submits, so that transfer is still the stream's when the
 * close detaches it, and the cancel is asked from the callback the close's
 * own drain runs. */
#define CHAIN   4

typedef struct {
    T t[CHAIN];
    int accepted[CHAIN];
} CHAINED;

static CHAINED Chain[2];
static int Cancels;             /* asked from a callback */
static int AskFrom;

/* The stream memory's device address while the streams are open, and what
 * the model saw of it at each Disable Slot. */
static RDCU_DEVADDR Array;
static int DisableSlots, DisableHeld;

/* The controller's and device's limits of the next bring-up, and what the
 * endpoint's record read at its last Configure Endpoint. */
static RDCU_U32 MaxPsa = 4;
static RDCU_U8 MaxStreams = 2;
static ULONG PausedAtConfigure;
/* The next bring-up's controller: a made-up one, on no list, or one the core
 * lists for isolation. */
#define UNLISTED_ID     0x56781234UL
#define LISTED_ID       0x1E318086UL    /* device and vendor */
static RDCU_U32 ControllerId = UNLISTED_ID;
static RDCU_U32 ExtraCaps;      /* the next bring-up's RDCU_CAP_* */

static PHCD_PIPE endpointRecord(void)
{
    PXHCI_CORE core = ((PXHCI_ADAPT_CTL)(PVOID)Ctl)->Core;

    return core->SlotDevice[1] != NULL ? core->SlotDevice[1]->Pipes[3] : NULL;
}
/* The same at each HCRST after the streams were opened. */
static int HaltResets, HaltHeld;

/* While a command hangs: the looks taken before the core gave up on it, the
 * ones that found the stream memory given back, how often each transfer had
 * ended at the last of them, and how long it waited. */
static int Hung, HangLooks, HangWrong, HangA, HangB;
static RDCU_U32 HungAt, GaveUpUs;

static void onReset(void)
{
    if (Array != 0) {
        HaltResets++;
        if (FhDmaCpu(Array, 16) != RDCU_NULL) {
            HaltHeld++;
        }
    }
}

static void watchHang(void)
{
    if (ModelHungPointer == 0 || GaveUpUs != 0) {
        return;
    }
    if (!Hung) {
        Hung = 1;
        HungAt = FhWallUs();
    }
    if (ModelAborts != 0) {
        GaveUpUs = FhWallUs() - HungAt;
        return;
    }
    HangLooks++;
    HangA = A.Done;
    HangB = B.Done;
    if (FhDmaCpu(Array, 16) == RDCU_NULL) {
        HangWrong++;
    }
}

static void onCommand(const MODEL_COMMAND *c)
{
    if (c->Type == MODEL_CMD_CONFIGURE) {
        PHCD_PIPE rec = endpointRecord();

        if (c->Array != 0) {
            Array = c->Array;
        }
        PausedAtConfigure = rec != NULL ? rec->Paused : 0;
    }
    if (c->Type == MODEL_CMD_DISABLE_SLOT && Array != 0) {
        DisableSlots++;
        if (FhDmaCpu(Array, 16) != RDCU_NULL) {
            DisableHeld++;
        }
    }
}

/* ---- The host's loop ------------------------------------------------- */

static void interrupts(void)
{
    int was = FhContext();

    if (ModelInterrupt()) {
        FhSetContext(FH_CTX_INTERRUPT);
        (void)RdcuCtlInterrupt(Ctl);
    }
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(Ctl);
    FhSetContext(was);
}

/* Inside a wait of the core's, at each millisecond. */
/* Virtual milliseconds of waits left before an operation is taken for hung:
 * a wait of the core's with no end would otherwise run to the runner's time
 * limit and say nothing. 0: not watched. */
static long Patience;

static void watchdog(void)
{
    if (Patience != 0 && --Patience == 0) {
        printf("FAIL %s: a wait of the core's never ends\n", Case);
        exit(1);
    }
}

static void stalled(RDCU_U32 us, void *context)
{
    (void)us;
    (void)context;
    watchdog();
}

static void waiting(RDCU_HOST *host, void *context)
{
    (void)host;
    (void)context;
    watchdog();
    ModelStep();
    watchHang();
    interrupts();
}

static void pump(int ms)
{
    RDCU_U32 notBefore;
    int i;

    for (i = 0; i < ms; i++) {
        ModelStep();
        watchHang();
        interrupts();
        FhSetContext(FH_CTX_WORK);
        (void)RdcuCtlWork(Ctl, &notBefore);
        FhAdvanceUs(1000);
    }
    FhSetContext(FH_CTX_WORK);
}

/* ---- Bring-up -------------------------------------------------------- */

static void done(RDCU_XFER *x)
{
    T *t = (T *)x->Context;

    t->Done++;
    t->Status = x->Status;
    t->Actual = x->Actual;
    t->StateAtDone = ModelEndpointState(3);
}

static void buffer(T *t)
{
    memset(t, 0, sizeof(*t));
    t->Data = (RDCU_U8 *)RdcuSvcDmaAlloc(&Host, LEN, 4096, 65536, &t->Pa);
}

static RDCU_STATUS submit(T *t, RDCU_PIPE *pipe)
{
    memset(t->Data, 0xA5, LEN);
    memset(&t->X, 0, sizeof(t->X));
    t->Done = 0;
    t->Status = 77;
    t->X.Buffer = t->Data;
    t->X.DevAddr = t->Pa;
    t->X.Length = LEN;
    t->X.Direction = RDCU_DIR_IN;
    t->X.Complete = done;
    t->X.Context = t;
    FhSetContext(FH_CTX_WORK);
    return RdcuXferSubmit(pipe, &t->X);
}

static int filled(const T *t, RDCU_U8 seed)
{
    int i;

    for (i = 0; i < LEN; i++) {
        if (t->Data[i] != (RDCU_U8)(seed + i)) {
            return 0;
        }
    }
    return 1;
}

static int untouched(const T *t)
{
    int i;

    for (i = 0; i < LEN; i++) {
        if (t->Data[i] != 0xA5) {
            return 0;
        }
    }
    return 1;
}

/* The presented device's bulk IN pipe. */
static int openPipe(void)
{
    RDCU_DEV_INFO info;
    RDCU_STATUS st;

    Dev = Host.Presented;
    st = RdcuDevInfo(Dev, &info);
    CHECK(st == RDCU_OK && info.ConfigLength == 44, "the configuration read");
    if (st != RDCU_OK) {
        return 0;
    }
    st = RdcuPipeOpen(Dev, info.Config + 18, &Pipe);     /* bulk IN */
    CHECK(st == RDCU_OK, "the pipe opened");
    return st == RDCU_OK;
}

/* That pipe opened with two streams. */
static int openStreams(void)
{
    RDCU_U32 count, answer;
    RDCU_STATUS st;

    if (!openPipe()) {
        return 0;
    }
    count = 0;
    st = RdcuPipeStreamsQuery(Pipe, &count, &answer);
    CHECK(st == RDCU_OK && count >= 2, "streams offered");
    st = RdcuPipeStreamsOpen(Pipe, 2, 0, Stream, &answer);
    CHECK(st == RDCU_OK, "two streams opened");
    if (st != RDCU_OK) {
        return 0;
    }
    Array = ModelStreamArray();
    CHECK(Array != 0, "the controller holds a stream array");
    return 1;
}

/* The controller started and the device enumerated. */
static int present(const char *name)
{
    RDCU_PCI_ID id;
    RDCU_STATUS st;
    int i;

    Case = name;
    id.Vendor = ControllerId & 0xFFFFUL;
    id.Device = ControllerId >> 16;
    id.Class = RDCU_PCI_CLASS_XHCI;
    id.Revision = 1;
    FhReset();
    FhHostInit(&Host);
    ModelInit();
    ModelMaxPsa = MaxPsa;
    ModelMaxStreams = MaxStreams;
    PausedAtConfigure = 0;
    ModelCommandHook = onCommand;
    ModelResetHook = onReset;
    FhRegRead = ModelRegRead;
    FhRegWrite = ModelRegWrite;
    Host.WaitHook = waiting;
    FhStallHook = stalled;
    Patience = 0;
    /* the identity the core reads for its lists */
    for (i = 0; i < 4; i++) {
        Host.Pci[i] = (RDCU_U8)(ControllerId >> (8 * i));
    }
    Host.Pci[4] = 0x06;                 /* memory space, bus master */
    Host.Pci[0x3D] = 1;                 /* INTA# */
    Array = 0;
    DisableSlots = DisableHeld = 0;
    HaltResets = HaltHeld = 0;
    Hung = HangLooks = HangWrong = HangA = HangB = 0;
    HungAt = GaveUpUs = 0;
    memset(&A, 0, sizeof(A));
    memset(&B, 0, sizeof(B));

    FhSettingsAbsent(Settings);
    Settings[RDCU_SET_XHCI_COMMAND_TIMEOUT_MS].Value = TIMEOUT_MS;
    Settings[RDCU_SET_XHCI_COMMAND_TIMEOUT_MS].State = RDCU_SET_FOUND;
    memset(&Start, 0, sizeof(Start));
    Start.Version = RDCU_CONTRACT_VERSION;
    Start.Size = (RDCU_U32)sizeof(Start);
    Start.Id = id;
    Start.Windows[0].Base = Window;
    Start.Windows[0].Length = sizeof(Window);
    Start.Windows[0].Kind = RDCU_WINDOW_MEMORY;
    Start.Settings = Settings;
    Start.SettingCount = RDCU_SET_COUNT;
    Start.SettingsVersion = RDCU_SET_TABLE_VERSION;
    Start.IrqMode = RDCU_IRQ_LINE;
    Start.ClockResolutionMs = 1;
    Start.TickMs = 10;
    Start.Caps = RDCU_CAP_WORK_THREAD | ExtraCaps;

    FhSetContext(FH_CTX_WORK);
    st = RdcuCtlCreate(&Host, &id, &Ctl);
    CHECK(st == RDCU_OK, "create");
    if (st != RDCU_OK) {
        return 0;
    }
    st = RdcuCtlStart(Ctl, &Start, &Started);
    CHECK(st == RDCU_OK, "start");
    if (st != RDCU_OK) {
        return 0;
    }
    ModelConnect();
    for (i = 0; i < 3000 && Host.Presents == 0; i++) {
        pump(1);
    }
    CHECK(Host.Presents == 1, "the device presented");
    return Host.Presents == 1;
}

/* And its bulk IN pipe opened with two streams, a buffer for each. */
static int bringUp(const char *name)
{
    if (!present(name) || !openStreams()) {
        return 0;
    }
    buffer(&A);
    buffer(&B);
    return 1;
}

/* One transfer in flight on each stream, each TD the controller's. */
static int bothInFlight(void)
{
    CHECK(submit(&A, Stream[0]) == RDCU_OK, "stream 1 submit");
    CHECK(submit(&B, Stream[1]) == RDCU_OK, "stream 2 submit");
    pump(5);
    CHECK(ModelStreamTd(1) != 0 && ModelStreamTd(2) != 0, "a TD on each ring");
    CHECK(ModelStreamDoorbells(1) != 0 && ModelStreamDoorbells(2) != 0,
          "a doorbell for each stream");
    CHECK(A.Done == 0 && B.Done == 0, "both outstanding");
    return ModelStreamTd(1) != 0 && ModelStreamTd(2) != 0;
}

/* The commands of `type` from log entry `from` on. */
static int commands(int from, RDCU_U32 type)
{
    int i, n = 0;

    for (i = from; i < ModelLogCount; i++) {
        if (ModelLog[i].Type == type) {
            n++;
        }
    }
    return n;
}

static int commandAt(int from, RDCU_U32 type)
{
    int i;

    for (i = from; i < ModelLogCount; i++) {
        if (ModelLog[i].Type == type) {
            return i;
        }
    }
    return -1;
}

static void sound(void)
{
    int svc = 0, why = 0;

    if (ModelFaults != 0) {
        printf("     model: %s (%d faults)\n", ModelFaultText, ModelFaults);
    }
    CHECK(ModelFaults == 0, "the controller model saw no fault");
    if (FhViolations() != 0 && FhViolationAt(0, &svc, &why)) {
        printf("     %s: %s\n", FhServiceName(svc), FhWhyName(why));
    }
    CHECK(FhViolations() == 0, "no service called where the contract forbids it");
}

/* The controller stopped and released: every block and allocation back. */
static void bringDown(void)
{
    int n, i;

    sound();
    CHECK(DisableHeld == DisableSlots, "the stream memory held at each Disable Slot");
    CHECK(HaltHeld == HaltResets, "the stream memory held at each HCRST");
    FhSetContext(FH_CTX_WORK);
    CHECK(RdcuCtlStop(Ctl, RDCU_FALSE), "stop proven");
    RdcuCtlClose(Ctl);
    RdcuCtlRelease(Ctl);
    for (n = 0; n < 2; n++) {
        for (i = 0; i < CHAIN; i++) {
            if (Chain[n].t[i].Data != RDCU_NULL) {
                RdcuSvcDmaFree(&Host, Chain[n].t[i].Data, LEN);
                Chain[n].t[i].Data = RDCU_NULL;
            }
        }
    }
    if (A.Data != RDCU_NULL) {
        RdcuSvcDmaFree(&Host, A.Data, LEN);
        A.Data = RDCU_NULL;
    }
    if (B.Data != RDCU_NULL) {
        RdcuSvcDmaFree(&Host, B.Data, LEN);
        B.Data = RDCU_NULL;
    }
    RdcuCtlDestroy(Ctl);
    CHECK(FhMemLive == 0, "every allocation given back");
    CHECK(FhDmaLive == 0, "every DMA block given back");
    sound();
}

/* ---- Cancel one stream beside the other ------------------------------ */

#define LATE_NONE       0
#define LATE_BETWEEN    1   /* after the Stop's completion */
#define LATE_AFTER      2   /* after stream 1 is in use again */

#define EP_STOPPED      3

/* The two request forms of the contract's cancel: every transfer of the
 * handle (the core's abort of that stream), or one named transfer (the
 * core's cancel service). */
#define BY_PIPE         0
#define BY_XFER         1

static void cancelFirst(int form)
{
    FhSetContext(FH_CTX_WORK);
    if (form == BY_PIPE) {
        CHECK(RdcuXferCancelRequest(Stream[0]) == 1, "one transfer marked");
    } else {
        CHECK(RdcuXferCancelOne(Stream[0], &A.X), "the transfer marked");
    }
}

/* `active`: the stream the controller was executing at the Stop Endpoint;
 * `code`: the late event's completion code. */
static void cancelCase(const char *name, int form, RDCU_U32 active, int late,
                       RDCU_U32 code)
{
    RDCU_U32 old1, td2, bells2;
    int from, stop, deq;

    if (!bringUp(name)) {
        return;
    }
    if (!bothInFlight()) {
        return;
    }
    old1 = ModelStreamTd(1);
    td2 = ModelStreamTd(2);
    bells2 = ModelStreamDoorbells(2);
    from = ModelLogCount;
    ModelActiveStream = active;
    if (late == LATE_BETWEEN) {
        ModelLateCode = code;
        ModelLatePointer = old1;
    }
    cancelFirst(form);
    pump(50);
    ModelActiveStream = 0;

    CHECK(A.Done == 1 && A.Status == RDCU_E_CANCELLED && A.Actual == 0,
          "stream 1's ends once, cancelled");
    CHECK(A.StateAtDone == EP_STOPPED,
          "given back only with the endpoint stopped");
    CHECK(untouched(&A), "stream 1's buffer untouched");
    CHECK(B.Done == 0, "stream 2's still outstanding");
    stop = commandAt(from, MODEL_CMD_STOP_EP);
    deq = commandAt(from, MODEL_CMD_SET_DEQ);
    CHECK(commands(from, MODEL_CMD_STOP_EP) == 1 && stop >= 0 &&
              ModelLog[stop].Dci == 3 && ModelLog[stop].Code == MODEL_CC_SUCCESS,
          "one Stop Endpoint");
    CHECK(commands(from, MODEL_CMD_SET_DEQ) == 1 && deq > stop &&
              ModelLog[deq].Dci == 3 && ModelLog[deq].Stream == 1 &&
              ModelLog[deq].Code == MODEL_CC_SUCCESS,
          "one Set TR Dequeue, stream 1's, after the Stop");
    CHECK(deq >= 0 && (ModelLog[deq].Pointer & ~0xFUL) != old1,
          "stream 1 moved off the cancelled TD");
    CHECK(commands(from, MODEL_CMD_RESET_EP) == 0 &&
              commands(from, MODEL_CMD_CONFIGURE) == 0 &&
              commands(from, MODEL_CMD_DISABLE_SLOT) == 0,
          "no other command");
    CHECK(ModelStreamTd(1) == 0, "nothing left on stream 1's ring");
    CHECK(ModelStreamTd(2) == td2, "stream 2's TD where it was");
    CHECK(ModelStreamDoorbells(2) > bells2,
          "stream 2 rung again after the Stop");

    CHECK(ModelCompleteStream(2, 0x22), "the controller executes stream 2");
    pump(10);
    CHECK(B.Done == 1 && B.Status == RDCU_OK && B.Actual == LEN,
          "stream 2's completes");
    CHECK(filled(&B, 0x22), "with its data");

    CHECK(submit(&A, Stream[0]) == RDCU_OK, "stream 1 takes a transfer again");
    pump(5);
    if (late == LATE_AFTER) {
        ModelPostTransfer(old1, code, LEN, 3);
        pump(5);
        CHECK(A.Done == 0, "a late event of the old TD ends nothing");
    }
    CHECK(ModelCompleteStream(1, 0x11), "the controller executes stream 1");
    pump(10);
    CHECK(A.Done == 1 && A.Status == RDCU_OK && A.Actual == LEN && filled(&A, 0x11),
          "stream 1 used again, its data right");
    CHECK(B.Done == 1 && filled(&B, 0x22), "stream 2's completed once only");
    CHECK(ModelResets == 1, "no controller reset beyond the start's");
    bringDown();
}

/* ---- A command that never completes ---------------------------------- */

/* What a command the controller never completes comes to on this
 * controller, one not listed for isolation: the command ring aborted after
 * the command timeout, the controller reset and reported failed, the device
 * told absent, each transfer ended once, and the stream memory held until
 * the HCRST. `inA` and `inB`: how often each had ended while the command was
 * still outstanding; `stA`: stream 1's status. */
static void timedOut(int resets, int inA, int inB, RDCU_STATUS stA,
                     int connected)
{
    int i, from;
    RDCU_DEVADDR old;

    from = ModelLogCount;

    for (i = 0; i < 20 * TIMEOUT_MS && (Host.Failed == 0 || A.Done == 0 ||
                                        B.Done == 0); i++) {
        pump(1);
    }
    pump(2000);
    CHECK(HangLooks > TIMEOUT_MS / 2 && HangWrong == 0,
          "the stream memory held while the command was outstanding");
    CHECK(HangA == inA && HangB == inB,
          "which transfers had ended while the command was outstanding");
    CHECK(GaveUpUs >= TIMEOUT_MS * 1000UL, "not given up before the timeout");
    CHECK(ModelAborts == 1, "the command ring aborted once");
    CHECK(ModelResets == resets + 1 && HaltResets == 1, "the controller reset once");
    CHECK(Host.Failed >= 1, "reported failed");
    CHECK(Host.Absents == 1, "the device told absent");
    CHECK(A.Done == 1 && A.Status == stA && A.Actual == 0,
          "stream 1's ends once");
    CHECK(B.Done == 1 && B.Status == RDCU_E_GONE && B.Actual == 0,
          "stream 2's ends once, gone");
    CHECK(untouched(&A) && untouched(&B), "no data");
    CHECK(Host.KeptCount == 0, "nothing kept");

    /* The recovery starts the controller again from the reset, and a device
     * still on its port is enumerated anew: its streams open and carry data
     * as before. */
    pump(5000);
    CHECK(FhDmaCpu(Array, 16) == RDCU_NULL, "the old stream memory given back");
    CHECK(commands(from, MODEL_CMD_NOOP) == 1, "the controller started again");
    if (!connected) {
        CHECK(Host.Presents == 1 && commands(from, MODEL_CMD_ENABLE_SLOT) == 0,
              "nothing presented");
    } else {
        old = Array;
        CHECK(Host.Presents == 2, "the device presented again");
        if (Host.Presents == 2 && openStreams()) {
            CHECK(Array != old, "new stream memory");
            CHECK(submit(&A, Stream[0]) == RDCU_OK, "stream 1 submit");
            pump(5);
            CHECK(ModelCompleteStream(1, 0x33),
                  "the controller executes stream 1");
            pump(10);
            CHECK(A.Done == 1 && A.Status == RDCU_OK && filled(&A, 0x33),
                  "stream 1 used again");
        }
    }
    bringDown();
}

/* `type`, the cancel's own command, is taken and not completed. */
static void cancelTimeout(const char *name, int form, RDCU_U32 type, int dead)
{
    int from, resets;

    if (!bringUp(name)) {
        return;
    }
    if (!bothInFlight()) {
        return;
    }
    from = ModelLogCount;
    resets = ModelResets;
    ModelActiveStream = 1;
    ModelHangType = type;
    ModelHangCount = 1;
    ModelAbortDead = dead;
    cancelFirst(form);
    /* A Set TR Dequeue is sent once the cancelled TD is off the queue, its
     * endpoint Stopped, so stream 1's transfer has ended by then. */
    if (type == MODEL_CMD_SET_DEQ) {
        timedOut(resets, 1, 0, RDCU_E_CANCELLED, 1);
    } else {
        timedOut(resets, 0, 0, RDCU_E_GONE, 1);
    }
    CHECK(commandAt(from, type) >= 0, "the command issued");
    CHECK(commands(from, MODEL_CMD_DISABLE_SLOT) == 0,
          "no Disable Slot for the slot the reset took");
}

/* ---- The device leaves with its streams open ------------------------- */

/* `cancel`: stream 1's cancelled as the port reports the departure.
 * `hang`: the teardown's command that never completes, 0 none. */
static void departure(const char *name, int cancel, RDCU_U32 hang)
{
    int from, resets, i, stop, off;
    RDCU_U32 old1, old2;

    if (!bringUp(name)) {
        return;
    }
    if (!bothInFlight()) {
        return;
    }
    old1 = ModelStreamTd(1);
    old2 = ModelStreamTd(2);
    from = ModelLogCount;
    resets = ModelResets;
    ModelActiveStream = 2;
    if (hang != 0) {
        ModelHangType = hang;
        ModelHangCount = 1;
    }
    if (cancel) {
        FhSetContext(FH_CTX_WORK);
        CHECK(RdcuXferCancelRequest(Stream[0]) == 1, "one transfer marked");
    }
    ModelDisconnect();
    if (hang != 0) {
        /* Disable Slot follows the teardown's drain of the stopped
         * endpoint; the stream memory waits for the command. */
        if (hang == MODEL_CMD_DISABLE_SLOT) {
            timedOut(resets, 1, 1, RDCU_E_GONE, 0);
        } else {
            timedOut(resets, 0, 0, RDCU_E_GONE, 0);
        }
        CHECK(commands(from, hang) == 1, "the command issued once");
        return;
    }
    for (i = 0; i < 3000 && (A.Done == 0 || B.Done == 0 ||
                             commands(from, MODEL_CMD_DISABLE_SLOT) == 0); i++) {
        pump(1);
    }
    pump(100);
    stop = commandAt(from, MODEL_CMD_STOP_EP);
    off = commandAt(from, MODEL_CMD_DISABLE_SLOT);
    CHECK(stop >= 0 && ModelLog[stop].Dci == 3 &&
              ModelLog[stop].Code == MODEL_CC_SUCCESS && off > stop,
          "the streams endpoint stopped, then Disable Slot");
    CHECK(commands(from, MODEL_CMD_DISABLE_SLOT) == 1 && DisableSlots == 1 &&
              DisableHeld == 1,
          "one Disable Slot, the stream memory still held at it");
    CHECK(FhDmaCpu(Array, 16) == RDCU_NULL, "the stream memory given back after it");
    CHECK(Host.Absents == 1, "the device told absent");
    CHECK(A.Done == 1 && A.Status == (cancel ? RDCU_E_CANCELLED : RDCU_E_GONE) &&
              A.Actual == 0,
          "stream 1's ends once");
    CHECK(B.Done == 1 && B.Status == RDCU_E_GONE && B.Actual == 0,
          "stream 2's ends once, gone");
    CHECK(untouched(&A) && untouched(&B), "no data");
    CHECK(commands(from, MODEL_CMD_SET_DEQ) == (cancel ? 1 : 0),
          "a Set TR Dequeue for the cancel alone");
    /* Events of the gone slot's TDs, arriving late. */
    ModelPostTransfer(old1, MODEL_CC_STOPPED, LEN, 3);
    ModelPostTransfer(old2, MODEL_CC_SUCCESS, 0, 3);
    pump(10);
    CHECK(A.Done == 1 && B.Done == 1, "late events of a gone slot end nothing");
    CHECK(ModelResets == resets && Host.Failed == 0, "no controller reset");
    bringDown();
}

/* ---- The count a query answers --------------------------------------- */

/* `psa` the controller's MaxPSASize, `exponent` the companion's MaxStreams:
 * the count is 2^exponent streams, no more than the array of 2^(psa+1)
 * entries (32 at most) holds beside the reserved Stream ID 0; 0 where
 * either has none. */
static void queryCase(const char *name, RDCU_U32 psa, RDCU_U8 exponent,
                      RDCU_U32 want)
{
    RDCU_PIPE *many[32];
    RDCU_U32 count, answer;
    RDCU_STATUS st;

    MaxPsa = psa;
    MaxStreams = exponent;
    if (present(name) && openPipe()) {
        FhSetContext(FH_CTX_WORK);
        count = 99;
        st = RdcuPipeStreamsQuery(Pipe, &count, &answer);
        CHECK(st == RDCU_OK && count == want, "the exact count");
        st = RdcuPipeStreamsOpen(Pipe, want + 1, 0, many, &answer);
        CHECK(st == (want == 0 ? RDCU_E_NOT_SUPPLIED : RDCU_E_PARAM),
              "one more is refused");
        CHECK(commands(0, MODEL_CMD_CONFIGURE) == 1,
              "nothing sent beyond the enumeration's selection");
        bringDown();
    }
    MaxPsa = 4;
    MaxStreams = 2;
}

/* ---- An open and a close against each answer of the controller ------- */

#define ANSWER_SUCCESS      0
#define ANSWER_REFUSED      1   /* Parameter Error */
#define ANSWER_RESOURCE     2   /* Resource Error */
#define ANSWER_NONE         3   /* neither completed nor aborted */
#define ANSWER_ABORTED      4   /* not completed, the abort answered */
#define ANSWER_STALL        5   /* CLEAR_FEATURE stalled */

#define CC_RESOURCE         7
#define CC_PARAMETER        17

static void arm(int how)
{
    if (how == ANSWER_REFUSED || how == ANSWER_RESOURCE) {
        ModelRefuseType = MODEL_CMD_CONFIGURE;
        ModelRefuseCode = how == ANSWER_REFUSED ? CC_PARAMETER : CC_RESOURCE;
    } else if (how == ANSWER_NONE || how == ANSWER_ABORTED) {
        ModelHangType = MODEL_CMD_CONFIGURE;
        ModelHangCount = 1;
        ModelAbortDead = how == ANSWER_NONE;
    } else if (how == ANSWER_STALL) {
        ModelStallClear = 1;
    }
}

static int held(RDCU_DEVADDR at)
{
    return FhDmaCpu(at, 16) != RDCU_NULL;
}

/* A transfer on the pipe itself, over the endpoint's own ring. */
static void pipeCarries(RDCU_U8 seed)
{
    CHECK(submit(&A, Pipe) == RDCU_OK, "the pipe takes a transfer");
    pump(5);
    CHECK(ModelCompleteStream(0, seed), "the controller executes it");
    pump(10);
    CHECK(A.Done == 1 && A.Status == RDCU_OK && filled(&A, seed),
          "it completes with its data");
}

static void streamCarries(int n, T *t, RDCU_U8 seed)
{
    CHECK(submit(t, Stream[n - 1]) == RDCU_OK, "the stream takes a transfer");
    pump(5);
    CHECK(ModelCompleteStream((RDCU_U32)n, seed), "the controller executes it");
    pump(10);
    CHECK(t->Done == 1 && t->Status == RDCU_OK && filled(t, seed),
          "it completes with its data");
}

/* The pipe fenced against a host's own transfer. */
static void pipeRefuses(void)
{
    CHECK(submit(&A, Pipe) == RDCU_E_REFUSED, "the pipe takes no transfer");
}

/* The stream memory `at`, still held, waits for the controller reset the
 * failure asked for, and is given back once the controller has started
 * again. */
static void freedByReset(RDCU_DEVADDR at, int resets)
{
    CHECK(Host.Failed >= 1, "the controller reported failed");
    pump(5000);
    CHECK(ModelResets == resets + 1 && HaltResets == 1 && HaltHeld == 1,
          "the stream memory held at the one reset");
    CHECK(!held(at), "given back after it");
}

/* `used`: a transfer ran on the pipe before, so the open restarts the
 * device's sequence with CLEAR_FEATURE. */
static void openCase(const char *name, int how, int used)
{
    RDCU_U32 answer;
    RDCU_STATUS st, want;
    int from, resets, clears;

    if (!present(name) || !openPipe()) {
        return;
    }
    buffer(&A);
    buffer(&B);
    if (used) {
        pipeCarries(0x41);
    }
    from = ModelLogCount;
    resets = ModelResets;
    clears = ModelClears;
    arm(how);
    FhSetContext(FH_CTX_WORK);
    st = RdcuPipeStreamsOpen(Pipe, 2, 0, Stream, &answer);
    want = how == ANSWER_SUCCESS ? RDCU_OK
           : how == ANSWER_RESOURCE ? RDCU_E_NOMEM : RDCU_E_IO;
    CHECK(st == want, "the open's answer");
    CHECK(ModelClears - clears == (used ? 1 : 0),
          "CLEAR_FEATURE sent for a used endpoint alone");
    if (how == ANSWER_STALL) {
        /* Refused by the device before the controller heard of the streams. */
        CHECK(commands(from, MODEL_CMD_CONFIGURE) == 0 && Array == 0,
              "no Configure Endpoint");
        CHECK(endpointRecord()->Streams == NULL &&
                  endpointRecord()->Paused == 0,
              "the endpoint resumed with no streams");
        pipeRefuses();
    } else {
        CHECK(Array != 0, "a Configure Endpoint named a stream array");
        CHECK(PausedAtConfigure != 0,
              "the endpoint held while its context is replaced");
    }
    switch (how) {
    case ANSWER_SUCCESS:
        CHECK(held(Array), "the stream memory held");
        pipeRefuses();
        streamCarries(1, &A, 0x42);
        streamCarries(2, &B, 0x43);
        break;
    case ANSWER_REFUSED:
    case ANSWER_RESOURCE:
        CHECK(!held(Array), "the stream memory given back at once");
        /* With the device's sequence restarted, the host's is too. */
        CHECK(commands(from, MODEL_CMD_CONFIGURE) == (used ? 2 : 1),
              "a fresh context for a used endpoint alone");
        CHECK(endpointRecord()->Streams == NULL &&
                  endpointRecord()->Paused == 0,
              "the endpoint resumed with no streams");
        CHECK(ModelResets == resets && Host.Failed == 0, "no controller reset");
        if (how == ANSWER_RESOURCE) {
            pipeCarries(0x44);
        } else {
            pipeRefuses();
        }
        break;
    case ANSWER_NONE:
        CHECK(held(Array), "the stream memory held on return");
        CHECK(endpointRecord()->Paused != 0, "the endpoint left held");
        freedByReset(Array, resets);
        break;
    case ANSWER_ABORTED:
        CHECK(held(Array), "the stream memory held on return");
        CHECK(endpointRecord()->Paused != 0, "the endpoint left held");
        CHECK(ModelAborts == 1 && ModelResets == resets && Host.Failed == 0,
              "the command aborted, no controller reset");
        pump(5000);
        CHECK(DisableSlots == 1 && DisableHeld == 1,
              "the device cycled, the stream memory held at its Disable Slot");
        CHECK(!held(Array), "given back after it");
        CHECK(Host.Presents == 2 && Host.Absents == 1,
              "the device presented again");
        break;
    default:
        break;
    }
    bringDown();
}

/* A close on a controller listed for isolation or not (`listed`). There an
 * aborted Configure Endpoint fails the device alone, and the detached block
 * waits for its Disable Slot; elsewhere the abort asks the controller reset
 * and the close reads no completion. */
static void closeCase(const char *name, int how, int listed)
{
    RDCU_DEVADDR at;
    RDCU_STATUS st;
    PHCD_STREAMS streams;
    ULONG paused;
    int from, resets, clears, heldOnReturn, alone;

    ControllerId = listed ? LISTED_ID : UNLISTED_ID;
    if (!bringUp(name)) {
        ControllerId = UNLISTED_ID;
        return;
    }
    ControllerId = UNLISTED_ID;
    /* Both ends' sequences used, and a transfer out on each stream. */
    streamCarries(1, &A, 0x51);
    if (!bothInFlight()) {
        return;
    }
    at = Array;
    from = ModelLogCount;
    resets = ModelResets;
    clears = ModelClears;
    PausedAtConfigure = 0;
    arm(how);
    FhSetContext(FH_CTX_WORK);
    st = RdcuPipeStreamsClose(Pipe);
    /* As the close left them, before the work entry runs any recovery. */
    heldOnReturn = held(at);
    streams = endpointRecord()->Streams;
    paused = endpointRecord()->Paused;
    CHECK(st == (how == ANSWER_SUCCESS ? RDCU_OK : RDCU_E_IO),
          "the close's answer");
    CHECK(ModelClears - clears == 1, "one CLEAR_FEATURE");
    CHECK(heldOnReturn == (how != ANSWER_SUCCESS),
          "the stream memory given back by a successful close alone");
    pump(10);
    CHECK(A.Done == 1 && A.Status == RDCU_E_CANCELLED && B.Done == 1 &&
              B.Status == RDCU_E_CANCELLED,
          "what the streams held ends once, cancelled");
    CHECK(untouched(&A) && untouched(&B), "no data");
    alone = how == ANSWER_ABORTED && listed;
    switch (how) {
    case ANSWER_SUCCESS:
        CHECK(PausedAtConfigure != 0,
              "the endpoint held while its context is replaced");
        CHECK(commands(from, MODEL_CMD_CONFIGURE) == 1 && streams == NULL,
              "the streams gone by one Configure Endpoint");
        CHECK(ModelResets == resets && Host.Failed == 0, "no controller reset");
        pipeCarries(0x52);
        break;
    case ANSWER_STALL:
        CHECK(commands(from, MODEL_CMD_CONFIGURE) == 0, "no Configure Endpoint");
        CHECK(streams != NULL && paused == 0,
              "the streams left open, the endpoint resumed");
        CHECK(ModelResets == resets && Host.Failed == 0, "no controller reset");
        streamCarries(1, &A, 0x53);
        FhSetContext(FH_CTX_WORK);
        CHECK(RdcuPipeStreamsClose(Pipe) == RDCU_OK, "a second close");
        CHECK(!held(at), "the stream memory given back");
        pipeCarries(0x54);
        break;
    default:
        CHECK(paused != 0, "the endpoint left held");
        CHECK((streams != NULL) == !alone,
              "the streams attached again, or retired where aborted alone");
        CHECK(ModelAborts == (how == ANSWER_REFUSED ? 0 : 1),
              "the command ring aborted for a command not completed");
        if (alone) {
            CHECK(Host.Failed == 0, "no controller reset asked");
            pump(5000);
            CHECK(ModelResets == resets, "no controller reset");
            CHECK(DisableSlots == 1 && DisableHeld == 1,
                  "the stream memory held at the cycled device's Disable Slot");
            CHECK(!held(at), "given back after it");
        } else {
            freedByReset(at, resets);
        }
        break;
    }
    bringDown();
}

/* ---- A callback that submits again and cancels during a close -------- */

static void chainDone(RDCU_XFER *x);

/* A submit in whatever context the caller is in. */
static RDCU_STATUS chainSubmit(int n, int i)
{
    T *t = &Chain[n].t[i];
    RDCU_STATUS st;

    memset(&t->X, 0, sizeof(t->X));
    t->X.Buffer = t->Data;
    t->X.DevAddr = t->Pa;
    t->X.Length = LEN;
    t->X.Direction = RDCU_DIR_IN;
    t->X.Complete = chainDone;
    t->X.Context = t;
    st = RdcuXferSubmit(Stream[n], &t->X);
    if (st == RDCU_OK) {
        Chain[n].accepted[i] = 1;
    }
    return st;
}

static void chainDone(RDCU_XFER *x)
{
    T *t = (T *)x->Context;
    int n, i;

    t->Done++;
    t->Status = x->Status;
    for (n = 0; n < 2; n++) {
        for (i = 0; i + 1 < CHAIN; i++) {
            if (t == &Chain[n].t[i] && t->Done == 1) {
                (void)chainSubmit(n, i + 1);
                if (i >= AskFrom) {
                    (void)RdcuXferCancelRequest(Stream[n]);
                    Cancels++;
                }
            }
        }
    }
}

#define BY_STREAMS_CLOSE    0
#define BY_PIPE_CLOSE       1
#define BY_DEPARTURE        2
/* The device leaving as both streams' cancels are asked, so that the first
 * callbacks may still find it there. */
#define BY_DEPARTURE_CANCEL 3

static void resubmitCase(const char *what, int how, int askFrom,
                         RDCU_U32 caps)
{
    static char name[128];
    RDCU_STATUS st;
    RDCU_DEVADDR at;
    int n, i, from, once, accepted;

    sprintf(name, "resubmit in %s%s%s", what,
            askFrom != 0 ? ", the cancel asked later" : "",
            caps != 0 ? ", passes at once" : "");
    AskFrom = askFrom;
    ExtraCaps = caps;
    if (!bringUp(name)) {
        ExtraCaps = 0;
        return;
    }
    ExtraCaps = 0;
    memset(Chain, 0, sizeof(Chain));
    Cancels = 0;
    for (n = 0; n < 2; n++) {
        for (i = 0; i < CHAIN; i++) {
            buffer(&Chain[n].t[i]);
        }
    }
    FhSetContext(FH_CTX_WORK);
    CHECK(chainSubmit(0, 0) == RDCU_OK && chainSubmit(1, 0) == RDCU_OK,
          "a transfer on each stream");
    pump(5);
    CHECK(ModelStreamTd(1) != 0 && ModelStreamTd(2) != 0, "a TD on each ring");
    at = Array;
    from = ModelLogCount;
    Patience = 100000;
    FhSetContext(FH_CTX_WORK);
    if (how == BY_STREAMS_CLOSE) {
        st = RdcuPipeStreamsClose(Pipe);
        CHECK(st == RDCU_OK, "the streams closed");
    } else if (how == BY_PIPE_CLOSE) {
        st = RdcuPipeClose(Pipe);
        CHECK(st == RDCU_OK, "the pipe closed");
    } else {
        if (how == BY_DEPARTURE_CANCEL) {
            (void)RdcuXferCancelRequest(Stream[0]);
            (void)RdcuXferCancelRequest(Stream[1]);
        }
        ModelDisconnect();
        for (i = 0; i < 3000 &&
                    commands(from, MODEL_CMD_DISABLE_SLOT) == 0; i++) {
            pump(1);
        }
    }
    pump(1000);
    Patience = 0;
    once = 1;
    accepted = 0;
    for (n = 0; n < 2; n++) {
        for (i = 0; i < CHAIN; i++) {
            accepted += Chain[n].accepted[i];
            if (Chain[n].t[i].Done != Chain[n].accepted[i]) {
                once = 0;
            }
        }
    }
    CHECK(once, "every accepted transfer ends exactly once, no other ends");
    /* A departure that is all the callbacks see refuses their submits. */
    CHECK(Cancels > 0 && (how == BY_DEPARTURE || accepted > 2),
          "the callbacks submitted again and asked the cancel");
    CHECK(!held(at), "the stream memory given back");
    if (how == BY_DEPARTURE || how == BY_DEPARTURE_CANCEL) {
        CHECK(Host.Absents == 1 && DisableSlots == 1 && DisableHeld == 1,
              "one Disable Slot, the stream memory held at it");
    } else {
        /* The work entry still serves: the endpoint carries a transfer. */
        CHECK(Host.Failed == 0, "no controller failure");
        if (how == BY_STREAMS_CLOSE) {
            pipeCarries(0x61);
        }
    }
    bringDown();
    for (n = 0; n < 2; n++) {
        for (i = 0; i < CHAIN; i++) {
            Chain[n].t[i].Data = RDCU_NULL;
        }
    }
}

int main(void)
{
    static const char *const names[2] = { "cancel request", "cancel one" };
    static char name[96];
    int form;

    /* A copy that crashes still shows the checks it failed. */
    setvbuf(stdout, NULL, _IONBF, 0);
    queryCase("query, 4 streams", 4, 2, 4);
    queryCase("query, an array of 4", 1, 2, 3);
    queryCase("query, 16 streams", 4, 4, 16);
    queryCase("query, more than an array holds", 4, 5, 31);
    queryCase("query, a controller with no streams", 0, 2, 0);
    queryCase("query, an endpoint with no streams", 4, 0, 0);
    openCase("open", ANSWER_SUCCESS, 0);
    openCase("open of a used endpoint", ANSWER_SUCCESS, 1);
    openCase("open refused", ANSWER_REFUSED, 0);
    openCase("open of a used endpoint refused", ANSWER_REFUSED, 1);
    openCase("open, Resource Error", ANSWER_RESOURCE, 0);
    openCase("open of a used endpoint, Resource Error", ANSWER_RESOURCE, 1);
    openCase("open, no answer", ANSWER_NONE, 0);
    openCase("open aborted", ANSWER_ABORTED, 0);
    openCase("open, CLEAR_FEATURE stalled", ANSWER_STALL, 1);
    closeCase("close", ANSWER_SUCCESS, 0);
    closeCase("close refused", ANSWER_REFUSED, 0);
    closeCase("close, no answer", ANSWER_NONE, 0);
    closeCase("close aborted", ANSWER_ABORTED, 0);
    closeCase("close aborted, a listed controller", ANSWER_ABORTED, 1);
    closeCase("close, CLEAR_FEATURE stalled", ANSWER_STALL, 0);
    for (form = 0; form < 2; form++) {
        RDCU_U32 caps = form != 0 ? RDCU_CAP_PASS_AT_ONCE : 0;
        int ask;

        for (ask = 0; ask < 2; ask++) {
            resubmitCase("the streams close", BY_STREAMS_CLOSE, ask, caps);
            resubmitCase("the pipe close", BY_PIPE_CLOSE, ask, caps);
            resubmitCase("the departure over a cancel", BY_DEPARTURE_CANCEL,
                         ask, caps);
        }
        /* Every submit is refused there: asked at once or not at all. */
        resubmitCase("the departure", BY_DEPARTURE, 0, caps);
    }

    for (form = BY_PIPE; form <= BY_XFER; form++) {
#define NAMED(what) (sprintf(name, "%s, %s", names[form], what), name)
        cancelCase(NAMED("stream 1 executing"), form, 1, LATE_NONE, 0);
        cancelCase(NAMED("stream 2 executing"), form, 2, LATE_NONE, 0);
        cancelCase(NAMED("late Stopped event before Set TR Dequeue"), form, 1,
                   LATE_BETWEEN, MODEL_CC_STOPPED);
        cancelCase(NAMED("late success before Set TR Dequeue"), form, 2,
                   LATE_BETWEEN, MODEL_CC_SUCCESS);
        cancelCase(NAMED("late Stopped event after reuse"), form, 1, LATE_AFTER,
                   MODEL_CC_STOPPED_LENGTH);
        cancelCase(NAMED("late success after reuse"), form, 2, LATE_AFTER,
                   MODEL_CC_SUCCESS);
        cancelTimeout(NAMED("Stop Endpoint times out"), form,
                      MODEL_CMD_STOP_EP, 0);
        cancelTimeout(NAMED("Set TR Dequeue times out"), form,
                      MODEL_CMD_SET_DEQ, 0);
    }
    cancelTimeout("Stop Endpoint times out, the abort unanswered", BY_PIPE,
                  MODEL_CMD_STOP_EP, 1);
    departure("departure", 0, 0);
    departure("departure over a cancel", 1, 0);
    departure("departure, Stop Endpoint times out", 0, MODEL_CMD_STOP_EP);
    departure("departure, Disable Slot times out", 0, MODEL_CMD_DISABLE_SLOT);
    if (Fails != 0) {
        printf("test_xhci_streams_e2e: %d checks failed\n", Fails);
        return 1;
    }
    printf("test_xhci_streams_e2e: all checks passed\n");
    return 0;
}
