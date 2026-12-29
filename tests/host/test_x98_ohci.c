/*
 * Host replay on the existing contract suite's controller and fake host.
 * Only the cases below run; the included suite supplies its model and helpers.
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#undef main
#define main x98_unused_ohci_main
#include "test_ohci_ctm.c"
#undef main
#ifdef RDCU_TEST_WRAPPED
#define main RdcuTestMain
#endif

static int Calls;
static void Complete(USB_XFER *x) { (void)x; Calls++; }

/* xHCI98 issue 6, docs/issues/06-full-speed-root-port-bugcheck.md:
 * OHCI analogue, HcRhPortStatus CCS=1 and LSDA=0/1, not xHCI values.
 * Address a real model device, preserving its FS/LS speed in its ED.
 * Issue 12, docs/issues/12-e7250-xp64-boot-enable-slot-refused.md:
 * its dead interrupt line is then replayed by a WDH writeback with
 * interrupts enabled and no call of the ISR; the poll must walk the queue.
 */
static void RootSpeed(int low)
{
    USB_DEV *d;
    USB_PIPE p;
    USB_XFER x;
    OED *q;
    RDCU_U32 nb = 0;
    Fresh(low ? "issue6 low root" : "issue6 full root");
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(DoStart() == RDCU_OK, "started with interrupts enabled");
    R.Port[0] = RH_PPS | RH_CCS | RH_CSC | (low ? RH_LSDA : 0);
    CHECK(RdcuCtlWork(Ctl, &nb) == RDCU_WORK_IDLE, "enumeration completed");
    d = Hc->RootDev[1];
    CHECK(d != NULL && d->Ready && d->Address == 1, "device addressed");
    if (d != NULL) {
        CHECK(d->Speed == (low ? USB_SPEED_LOW : USB_SPEED_FULL), "true root speed");
        memset(&p, 0, sizeof(p));
        CHECK(UsbOpenPipe(d, &p, CfgDesc + 18) == USB_OK, "interrupt pipe opened");
        memset(&x, 0, sizeof(x));
        x.Pipe = &p;
        x.Phys = 0x300000;
        x.Length = 8;
        x.DirIn = 1;
        x.Complete = Complete;
        Calls = 0;
        CHECK(UsbSubmit(&x) == USB_OK, "submitted");
        q = (OED *)p.HcPriv;
        CHECK(((q->Ed[0] & ED_LOWSPEED) != 0) == low, "ED uses device speed");
        CHECK(RetireOne(q, CC_NOERROR, 0), "controller retired TD");
        FrameEnd();
        CHECK((R.Status & INT_WDH) && x.Busy && Calls == 0, "WDH awaits delivery");
        FhSetContext(FH_CTX_DEFERRED);
        UsbCtlDeferred(Hc);
        CHECK(x.Busy && Calls == 0, "done queue held at first sight");
        FhSetClock(RdcuSvcClockMs() + 35);
        UsbCtlDeferred(Hc);
        CHECK(x.Busy && Calls == 0, "held just before 36 ms backstop");
        FhSetClock(RdcuSvcClockMs() + 1);
        UsbCtlDeferred(Hc);
        UsbCtlDeferred(Hc);
        FhSetContext(FH_CTX_WORK);
        CHECK(!x.Busy && x.Status == USB_OK && x.Actual == 8 && Calls == 1,
              "issue12 done queue collected once without ISR");
        CHECK(Hc->Irq.Live && (R.Enable & INT_MIE), "line mode kept");
        UsbClosePipe(&p);
    }
    CHECK(DoStop() == RDCU_TRUE, "stopped");
    Finish();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block returned");
    NoViolation();
}

#define W_FRESH() Fresh("record 0074 frame watch")
#define W_START() DoStart()
#define W_FREEZE(v) (R.FrameFreeze = (v))
#define W_STOP() DoStop()
#define W_END() Finish()
#define W_RELEASE() CloseRelease()
#define W_MODES 1
#define W_INACTIVE(m) (R.Control = 0xC0)
#define W_ACTIVE() (R.Control = CTL_HCFS_OPER)
static USB_PIPE WatchPipe;
static USB_XFER WatchXfer;
static void WatchQueue(void)
{
    USB_DEV *d;
    R.FrameFreeze = 0;
    d = Attach();
    R.FrameFreeze = 1;
    CHECK(d != NULL && d->Ready, "watch device enumerated");
    if (d == NULL || !d->Ready) return;
    memset(&WatchPipe, 0, sizeof(WatchPipe));
    CHECK(UsbOpenPipe(d, &WatchPipe, CfgDesc + 25) == USB_OK, "watch pipe");
    memset(&WatchXfer, 0, sizeof(WatchXfer));
    WatchXfer.Pipe = &WatchPipe;
    WatchXfer.Phys = 0x300000;
    WatchXfer.Length = 8;
    WatchXfer.DirIn = 1;
    WatchXfer.Complete = Complete;
    Calls = 0;
    CHECK(UsbSubmit(&WatchXfer) == USB_OK, "watch submit");
}
#define W_QUEUE() WatchQueue()
#define W_BUSY() WatchXfer.Busy
#define W_IO() (!WatchXfer.Busy && WatchXfer.Status == USB_ERR_IO && Calls == 1)
#define W_CLOSE() UsbClosePipe(&WatchPipe)
#include "x98_framewatch.h"

static int OwnReset, DirtyReset, ClearBefore, FirmwareNever;
static ULONG OwnAt, FirmwareEnd;
static void ResetWrite(volatile void *base, RDCU_U32 off, int width, RDCU_U32 v)
{
    ULONG a = (ULONG)((volatile UCHAR *)base - Space) + off;
    if (a == OR_RHPORT(1)) {
        if ((v & RH_PRSC) && !OwnReset) ClearBefore++;
        if (v & RH_PRS) {
            if (R.Port[0] & (RH_PRS | RH_PRSC)) DirtyReset++;
            OwnReset++;
            OwnAt = RdcuSvcClockMs();
        }
    }
    ModelWrite(base, off, width, v);
    if (a == OR_RHPORT(1) && (v & RH_PRS)) R.ResetLeft = 30;
}
static void ResetHook(RDCU_HOST *h, void *c)
{
    if (!OwnReset && (R.Port[0] & RH_PRS)) {
        if (FirmwareNever) R.ResetLeft = 10000;
        else if (RdcuSvcClockMs() >= FirmwareEnd) R.ResetLeft = 1;
        else R.ResetLeft = 10000;
    }
    Hook(h, c);
}
static void RunningReset(int low, int stale, int never)
{
    RDCU_U32 nb = 0;
    ULONG at;
    UCHAR speed = 0xFF;
    USB_DEV *d;
    Fresh("issue15 OHCI reset inheritance");
    CHECK(DoStart() == RDCU_OK, "started");
    OwnReset = DirtyReset = ClearBefore = 0;
    FirmwareNever = never;
    FhRegWrite = ResetWrite;
    Host.WaitHook = ResetHook;
    R.Port[0] = RH_PPS | RH_CCS | (low ? RH_LSDA : 0) | (stale ? RH_PRSC : RH_PRS);
    at = RdcuSvcClockMs();
    FirmwareEnd = at + 40;
    if (never) {
        CHECK(OhciPortReset(Hc, 1, &speed) == USB_ERR_TIMEOUT, "firmware reset times out");
        CHECK(RdcuSvcClockMs() - at >= 200 && RdcuSvcClockMs() - at <= 210 && !OwnReset, "firmware reset timeout bounded by one sleep beyond budget");
        UsbPortPoll(Hc);
        CHECK(Hc->PortRetry[1] == 1 && Hc->RootDev[1] == NULL, "poll records retry without device");
        UsbPortPoll(Hc);
        CHECK(Hc->PortRetry[1] == 2 && !OwnReset, "poll retries inherited reset");
    } else {
        CHECK(OhciPortReset(Hc, 1, &speed) == USB_OK, "own reset completes");
        CHECK(speed == (low ? USB_SPEED_LOW : USB_SPEED_FULL), "reset speed preserved");
        CHECK(OwnReset == 1 && DirtyReset == 0 && ClearBefore == 1, "inherited PRSC cleared before own PRS");
        CHECK(OwnAt - at == (stale ? 0UL : 40UL), "firmware reset waited out");
        CHECK(RdcuSvcClockMs() - OwnAt >= 40, "own reset completion waited for");
        R.Port[0] |= RH_CSC;
        CHECK(RdcuCtlWork(Ctl, &nb) == RDCU_WORK_IDLE, "enumeration pass");
        d = Hc->RootDev[1];
        CHECK(d != NULL && d->Ready && d->Speed == speed, "device enumerated at true speed");
    }
    FhRegWrite = ModelWrite;
    Host.WaitHook = Hook;
    CHECK(DoStop(), "stopped");
    Finish();
    NoViolation();
}
/* Cancellation and hardware completion can coincide within the inherited
 * reset's sleep. Cancellation must win over PRSC, with no later port write. */
static void InheritedCancelHook(RDCU_HOST *h, void *c)
{
    (void)h;
    (void)c;
    SetCancel();
    R.Port[0] = (R.Port[0] & ~RH_PRS) | RH_PRSC | RH_PES;
}
static void InheritedCancel(RDCU_U32 reason)
{
    UCHAR speed = 0xFF;
    int sleeps;
    int r;
    Fresh("inherited OHCI reset cancelled");
    CHECK(DoStart() == RDCU_OK, "started");
    R.Port[0] = RH_PPS | RH_CCS | RH_PRS;
    R.CancelReason = reason;
    Host.WaitHook = InheritedCancelHook;
    sleeps = Host.Sleeps;
    r = OhciPortReset(Hc, 1, &speed);
    CHECK(R.Cancelled && Host.Cancel == reason && Host.Sleeps == sleeps + 1,
          "cancel word set within inherited wait");
    CHECK(r == (reason == RDCU_CANCEL_GONE ? USB_ERR_NODEV : USB_ERR_ABORTED),
          "inherited wait abandoned with cancel reason");
    CHECK(R.Writes == R.WritesAtCancel && !R.PortWritesAfter && !R.OtherWrites,
          "no writes after cancel, including PRSC clear or new PRS");
    CHECK((R.Port[0] & RH_PRSC) && !(R.Port[0] & RH_PRS) && speed == 0xFF,
          "hardware completion left unacknowledged, no new reset or speed");
    Host.WaitHook = Hook;
    if (reason == RDCU_CANCEL_GONE) {
        CHECK(!DoStop() && Hc->DmaKept && Host.DmaKept == 1, "gone retains unproven DMA");
        Finish();
    } else {
        CHECK(DoStop(), "stopping halt proven");
        Finish();
        CHECK(!FhDmaLive && !FhMemLive, "cancelled reset blocks returned");
    }
    NoViolation();
}

static ULONG GoneAt;

static void FrameUnit(void)
{
    USB_FRAME_WATCH w;
    Case = "record 0074 direct watch";
    memset(&w, 0, sizeof(w));
    CHECK(!UsbFrameWatch(&w, FALSE, 1, 0) && !w.Synced, "Counts FALSE");
    CHECK(!UsbFrameWatch(&w, TRUE, 1, 0) && w.Synced, "first reading");
    CHECK(!UsbFrameWatch(&w, TRUE, 1, 50) && !UsbFrameWatch(&w, TRUE, 1, 100) &&
          !UsbFrameWatch(&w, TRUE, 1, 150) && !UsbFrameWatch(&w, TRUE, 1, 200), "four steps");
    CHECK(!UsbFrameWatch(&w, TRUE, 1, 249), "before boundary");
    CHECK(UsbFrameWatch(&w, TRUE, 1, 250), "exact 250");
    CHECK(!UsbFrameWatch(&w, TRUE, 2, 251), "new frame restarts");
    CHECK(!UsbFrameWatch(&w, TRUE, 2, 751) && w.Seen == 50, "exact 500 gap counts one step");
    CHECK(!UsbFrameWatch(&w, TRUE, 2, 1252) && w.Seen == 50, "501 gap adds nothing");
    CHECK(!UsbFrameWatch(&w, FALSE, 2, 1500) && !w.Synced, "Counts FALSE clears existing run");
    CHECK(!UsbFrameWatch(&w, TRUE, 2, 0xFFFFFF80UL), "wrap first");
    CHECK(!UsbFrameWatch(&w, TRUE, 2, 0xFFFFFFB2UL) && !UsbFrameWatch(&w, TRUE, 2, 0xFFFFFFE4UL) &&
          !UsbFrameWatch(&w, TRUE, 2, 0x16) && !UsbFrameWatch(&w, TRUE, 2, 0x48), "wrap four steps");
    CHECK(!UsbFrameWatch(&w, TRUE, 2, 0x79), "wrap 249");
    CHECK(UsbFrameWatch(&w, TRUE, 2, 0x7A), "wrap exact 250");
}
static void StandWrite(volatile void *b, RDCU_U32 off, int width, RDCU_U32 v)
{
    ModelWrite(b, off, width, v);
    R.Port[0] = RH_PPS | RH_CCS | RH_CSC;
}
static void PortStanding(void)
{
    int i;
    WatchFresh();
    UsbDebugLevel = LOG_ERR;
    /* PortRetry prevents enumeration; every poll still attempts CSC clear. */
    Hc->PortRetry[1] = 3;
    R.Port[0] = RH_PPS | RH_CCS | RH_CSC;
    FhRegWrite = StandWrite;
    for (i = 1; i <= 5; i++) {
        UsbPortPoll(Hc);
        CHECK(StandLogs == (i >= 3 ? 1 : 0), "one error on third standing poll");
    }
    R.Port[0] = RH_PPS | RH_CCS | RH_PES;
    UsbPortPoll(Hc);
    R.Port[0] = RH_PPS | RH_CCS | RH_CSC;
    for (i = 1; i <= 3; i++) {
        UsbPortPoll(Hc);
        CHECK(StandLogs == (i == 3 ? 2 : 1), "condition breaks then logs again on third");
    }
    FhRegWrite = ModelWrite;
    R.Port[0] = RH_PPS | RH_CCS | RH_PES;
    UsbPortPoll(Hc);
    R.Port[0] = RH_PPS | RH_CCS | RH_CSC;
    UsbPortPoll(Hc);
    for (i = 0; i < 5; i++) UsbPortPoll(Hc);
    CHECK(StandLogs == 2, "ordinary single connect change does not log");
    WatchEnd();
}

/* The controller taken out in the wait of a port reset, before any poll
   sees it: every read ones. */
static RDCU_U32 GoneRead(volatile void *b, RDCU_U32 off, int width)
{
    if (RdcuSvcClockMs() >= GoneAt)
        return 0xFFFFFFFFUL;
    return ModelRead(b, off, width);
}
static int GoneWrites;
static void GoneWrite(volatile void *b, RDCU_U32 off, int width, RDCU_U32 v)
{
    if (RdcuSvcClockMs() >= GoneAt)
        GoneWrites++;
    ModelWrite(b, off, width, v);
}
static void ResetGone(ULONG after)
{
    UCHAR speed = 0xFF;

    WatchFresh();
    R.Port[0] = RH_PPS | RH_CCS;
    GoneAt = RdcuSvcClockMs() + after;
    FhRegRead = GoneRead;
    FhRegWrite = GoneWrite;
    GoneWrites = 0;
    Host.WaitHook = NULL;
    CHECK(OhciPortReset(Hc, 1, &speed) == USB_ERR_NODEV && speed == 0xFF && GoneWrites == 0,
          "a controller taken out in a port reset is no port");
    FhRegWrite = ModelWrite;
    Host.WaitHook = Hook;
    FhRegRead = ModelRead;
    WatchEnd();
}

int main(void)
{
    ResetGone(1);
    ResetGone(11);
    InheritedCancel(RDCU_CANCEL_STOPPING);
    InheritedCancel(RDCU_CANCEL_GONE);
    FrameUnit();
    FrameWatchCases();
    RunningReset(0, 0, 0);
    RunningReset(1, 0, 0);
    RunningReset(0, 1, 0);
    RunningReset(0, 0, 1);
    PortStanding();
    RootSpeed(0);
    RootSpeed(1);
    printf("test_x98_ohci: %d checks, %d failures\n", Checks, Fails);
    return Fails != 0;
}
