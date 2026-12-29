/*
 * Host replay on the existing contract suite's controller and fake host.
 * Only the cases below run; the included suite supplies its model and helpers.
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#undef main
#define main x98_unused_ehci_main
#include "test_ehci_ct.c"
#undef main
#ifdef RDCU_TEST_WRAPPED
#define main RdcuTestMain
#endif

static int OwnerWrites, ResetWrites;
/* PORTSC's CCS and line status are read-only; a FS device is not enabled
 * when reset ends. EHCI 1.0 2.3.9. The base model has no port device. */
static void PortModelWrite(volatile void *base, RDCU_U32 off, int width, RDCU_U32 v)
{
    RDCU_U32 a = (RDCU_U32)((volatile RDCU_U8 *)base + off - Win);
    if (a == OPB + EOP_PORTSC(1)) {
        RDCU_U32 old = Portsc[1];
        if (v & PORT_OWNER) OwnerWrites++;
        if (v & PORT_PR) ResetWrites++;
        Portsc[1] = (old & (PORT_CCS | PORT_LS_MASK)) |
                    (v & ~(PORT_RWC | PORT_CCS | PORT_LS_MASK | PORT_PED));
        return;
    }
    ModelWrite(base, off, width, v);
}

/* xHCI98 issue 6, docs/issues/06-full-speed-root-port-bugcheck.md:
 * EHCI analogue, CCS=1, PED=0 after reset (FS), or line status K (LS).
 * Neither may be reported High Speed: give the port to the companion.
 */
static void Handoff(int low)
{
    UCHAR speed = 0xFF;
    int r;
    Fresh(low ? "issue6 low handoff" : "issue6 full handoff", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    E->HasCompanions = 1;
    OwnerWrites = ResetWrites = 0;
    Portsc[1] = PORT_CCS | (low ? PORT_LS_K : 0);
    FhRegWrite = PortModelWrite;
    r = EhciPortReset(Hc, 1, &speed);
    CHECK(r == USB_PORT_HANDOFF, "companion handoff");
    CHECK(speed == 0xFF, "no High Speed result");
    CHECK(OwnerWrites == 1 && (Portsc[1] & PORT_OWNER), "owner written once");
    CHECK(ResetWrites == (low ? 0 : 1), "LS handed off before reset, FS after");
    FhRegWrite = ModelWrite;
    CHECK(StopIt(RDCU_FALSE), "stopped");
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block returned");
    NoViolation();
}

/* Issue 12: docs/issues/12-e7250-xp64-boot-enable-slot-refused.md, ISR entered zero times.
 * EHCI analogue: qTD Active clears, USBINT stands pending, no ISR call.
 */
static void DeadLine(void)
{
    USB_DEV *d;
    USB_PIPE p;
    EQH *q;
    Fresh("issue12 dead interrupt", 0x8086, 0x293A);
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(StartIt() == RDCU_OK, "started");
    d = MkDev(1, USB_SPEED_HIGH, 1, NULL, 0);
    memset(&p, 0, sizeof(p));
    CHECK(OpenEp(d, &p, 0x81, USB_EP_BULK, 512, 0) == USB_OK, "pipe opened");
    CHECK(Submit(0, &p, 0) == USB_OK, "submitted");
    q = (EQH *)p.HcPriv;
    CHECK(Xf[0].Busy && XfDone[0] == 0, "pending before poll");
    q->Td[0][2] &= ~(TOK_ACTIVE | TOK_HALTED | (0x7FFFUL << 16));
    Sts |= STS_USBINT;
    CoDeferred();
    CoDeferred();
    CHECK(!Xf[0].Busy && XfDone[0] == 1 && Xf[0].Status == USB_OK && Xf[0].Actual == 512,
          "collected once without ISR");
    CHECK(Hc->Irq.Live && Intr == STS_INTR, "line mode kept");
    UsbClosePipe(&p);
    CHECK(StopIt(RDCU_FALSE), "stopped");
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block returned");
    NoViolation();
}

/* Issue 2, docs/issues/02-bare-metal-wedge-and-portsc-watchdog.md: commands cease answering.
 * EHCI analogue, USBCMD.IAAD written, USBSTS.IAA never set. A cancel must
 * return within the 20 ms budget and keep the unproven DMA until stop.
 */
static void DeadDoorbell(void)
{
    USB_DEV *d;
    USB_PIPE p;
    RDCU_U32 at;
    Fresh("issue2 dead doorbell", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    d = MkDev(1, USB_SPEED_HIGH, 1, NULL, 0);
    memset(&p, 0, sizeof(p));
    CHECK(OpenEp(d, &p, 0x81, USB_EP_BULK, 512, 0) == USB_OK, "pipe opened");
    CHECK(Submit(0, &p, 1) == RDCU_OK, "client transfer submitted");
    DoorbellDead = 1;
    at = RdcuSvcClockMs();
    EhciCancel(&p);
    CHECK(RdcuSvcClockMs() - at >= 20 && RdcuSvcClockMs() - at <= 21,
          "dead doorbell bounded at 20 ms");
    CHECK(IaadWrites == 1 && !(Sts & STS_IAA), "doorbell unanswered");
    CHECK(E->Held == &Xf[0] && E->Kept != NULL && XfDone[0] == 0, "DMA retained, no false completion");
    CHECK(StopIt(RDCU_FALSE), "later stop proven");
    EndIt();
    CHECK(XfDone[0] == 1, "retirement completes once after proof");
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block returned after stop");
    NoViolation();
}

#define W_FRESH() Fresh("record 0074 frame watch", 0x8086, 0x293A)
#define W_START() StartIt()
#define W_FREEZE(v) (FrameFreeze = (v))
#define W_STOP() StopIt(RDCU_FALSE)
#define W_END() EndIt()
#define W_RELEASE() do { RdcuCoreEhci.CtlClose(Ctl); RdcuCoreEhci.CtlRelease(Ctl); Host.Cancel = RDCU_CANCEL_NONE; } while (0)
#define W_MODES 2
#define W_INACTIVE(m) do { if ((m)==0) Cmd &= ~CMD_RS; else Sts |= STS_HALTED; } while (0)
#define W_ACTIVE() do { Cmd |= CMD_RS; Sts &= ~STS_HALTED; } while (0)
static USB_PIPE WatchPipe;
static void WatchQueue(void)
{
    USB_DEV *d = MkDev(1, USB_SPEED_HIGH, 1, NULL, 0);
    memset(&WatchPipe, 0, sizeof(WatchPipe));
    CHECK(OpenEp(d, &WatchPipe, 0x81, USB_EP_BULK, 512, 0) == USB_OK, "watch pipe");
    CHECK(Submit(0, &WatchPipe, 0) == USB_OK, "watch submit");
}
#define W_QUEUE() WatchQueue()
#define W_BUSY() Xf[0].Busy
#define W_IO() (!Xf[0].Busy && Xf[0].Status == USB_ERR_IO && XfDone[0] == 1)
#define W_CLOSE() UsbClosePipe(&WatchPipe)
#include "x98_framewatch.h"
static ULONG ResetSetAt, ResetClearAt;
static int ResetCleared;
static void ResetWrite(volatile void *b, RDCU_U32 off, int width, RDCU_U32 v)
{
    RDCU_U32 a = (RDCU_U32)((volatile RDCU_U8 *)b + off - Win);
    if (a == OPB + EOP_PORTSC(1)) {
        if (v & PORT_PR) ResetSetAt = RdcuSvcClockMs();
        if ((Portsc[1] & PORT_PR) && !(v & PORT_PR)) {
            ResetClearAt = RdcuSvcClockMs();
            ResetCleared++;
        }
    }
    if (a == OPB + EOP_PORTSC(1)) {
        ULONG old = Portsc[1];
        ModelWrite(b, off, width, v);
        Portsc[1] |= old & PORT_CCS;
        if ((old & PORT_PR) && !(v & PORT_PR)) Portsc[1] |= PORT_PED;
    } else ModelWrite(b, off, width, v);
}
/* Only control endpoints are answered, with a minimal high speed device.
   qTD tokens are controller writeback (EHCI 1.0, section 3.5). */
static const UCHAR ResetDevDesc[18] = {
    18, 1, 0, 2, 0, 0, 0, 64, 0x34, 0x12, 0x78, 0x56, 0, 1, 0, 0, 0, 1
};
static const UCHAR ResetCfgDesc[25] = {
    9, 2, 25, 0, 1, 1, 0, 0x80, 50,
    9, 4, 0, 0, 1, 0xFF, 0, 0, 0,
    7, 5, 0x81, 2, 0, 2, 0
};
static void ResetServe(RDCU_HOST *h, void *c)
{
    EQH *q;
    for (q = E->AsyncHead.Next; q != NULL; q = q->Next) {
        USB_PIPE *p = q->Pipe;
        USB_XFER *x;
        const UCHAR *setup, *data = NULL;
        ULONG n = 0, i;
        if (p == NULL || p->Type != USB_EP_CONTROL || (x = p->Cur) == NULL || x->Hc[0] == 0) continue;
        setup = x->Setup != NULL ? x->Setup : p->Dev->Page;
        if (setup[1] == USB_REQ_GET_DESCRIPTOR) {
            if (setup[3] == USB_DT_DEVICE) { data = ResetDevDesc; n = sizeof(ResetDevDesc); }
            if (setup[3] == USB_DT_CONFIG) { data = ResetCfgDesc; n = sizeof(ResetCfgDesc); }
        }
        if (n > x->Length) n = x->Length;
        if (data != NULL && x->Buf != NULL) memcpy(x->Buf, data, n);
        for (i = 0; i < x->Hc[0]; i++) q->Td[i][2] &= ~(TOK_ACTIVE | TOK_HALTED | (0x7FFFUL << 16));
    }
    Hook(h, c);
    UsbCtlDeferred(Hc);
}
static void RunningReset(void)
{
    UCHAR speed = 0xFF;
    USB_DEV *d;
    RDCU_U32 nb = 0;
    Fresh("issue15 software reset pin", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    Portsc[1] = PORT_CCS | PORT_PR;
    ResetSetAt = ResetClearAt = 0;
    ResetCleared = 0;
    FhRegWrite = ResetWrite;
    CHECK(EhciPortReset(Hc, 1, &speed) == USB_OK && speed == USB_SPEED_HIGH, "reset found running returns high speed");
    CHECK(ResetCleared == 1 && ResetClearAt - ResetSetAt == 50 && !(Portsc[1] & PORT_PR), "PR held full 50 ms then written zero");
    Host.WaitHook = ResetServe;
    Portsc[1] |= PORT_CSC;
    CHECK(RdcuCoreEhci.CtlWork(Ctl, &nb) == RDCU_WORK_IDLE, "high speed enumeration pass");
    d = Hc->RootDev[1];
    CHECK(d != NULL && d->Ready && d->Address == 1 && d->Speed == USB_SPEED_HIGH, "high speed device addressed after inherited reset");
    Host.WaitHook = Hook;
    FhRegWrite = ModelWrite;
    CHECK(StopIt(RDCU_FALSE), "stopped");
    EndIt();
    NoViolation();
}

/* Retained sleep uses the real core table, without polling the halted core.
 * Empty ports skip resume signalling delays; FRINDEX stays identical. */
static void RetainedSleep(void)
{
    ULONG at, resumed, frame;
    int i;
    WatchFresh();
    at = RdcuSvcClockMs();
    WatchPoll(at);
    WatchPoll(at + 100);
    frame = Frx;
    for (i = 0; i <= USB_MAX_PORTS; i++) Hc->PortStand[i] = 2;
    CHECK(RdcuCoreEhci.CtlSuspend(Ctl) == RDCU_OK, "retained suspend");
    CHECK(Hc->Sleeping == USB_SLEEP_KEPT && !Hc->FrameWatch.Synced, "suspend disarms watch");
    for (i = 0; i <= USB_MAX_PORTS; i++)
        CHECK(Hc->PortStand[i] == 0, "suspend clears every port run");
    FhSetClock(RdcuSvcClockMs() + 200);
    /* Seed counts during sleep to check the resume boundary separately. */
    for (i = 0; i <= USB_MAX_PORTS; i++) Hc->PortStand[i] = 2;
    CHECK(RdcuCoreEhci.CtlResume(Ctl) == RDCU_OK, "retained resume");
    resumed = RdcuSvcClockMs();
    CHECK(resumed - at < 500 && Frx == frame, "short retained sleep, same frame");
    CHECK(!Hc->Sleeping && !Hc->FrameWatch.Synced, "resume leaves watch disarmed");
    for (i = 0; i <= USB_MAX_PORTS; i++)
        CHECK(Hc->PortStand[i] == 0, "resume clears every port run");
    WatchPoll(resumed);
    CHECK(!Hc->Failed && !Host.Failed && !WatchLogs, "first resumed poll starts fresh");
    WatchRun(resumed, 4, 50);
    WatchPoll(resumed + 249);
    CHECK(!Hc->Failed && !Host.Failed && !WatchLogs, "249 sampled ms after resume");
    WatchPoll(resumed + 250);
    WatchRun(resumed + 250, 2, 1);
    CHECK(Hc->Failed && Host.Failed == 1 && WatchLogs == 1, "250 sampled ms after resume fails");
    WatchEnd();
}

static RDCU_U32 OnesRead(volatile void *b, RDCU_U32 off, int width)
{
    RDCU_U32 a = (RDCU_U32)((volatile RDCU_U8 *)b + off - Win);
    if (a == OPB + EOP_FRINDEX) return 0xFFFFFFFFUL;
    return ModelRead(b, off, width);
}
/* The controller taken out in the third proof, its counter standing at the
   value all ones are masked to. */
static void OnesInProof(RDCU_U32 us, void *context)
{
    (void)us;
    (void)context;
    FhRegRead = OnesRead;
}
static int ProofWrites;
static void CountedWrite(volatile void *b, RDCU_U32 off, int width, RDCU_U32 v)
{
    ProofWrites++;
    ModelWrite(b, off, width, v);
}
static void GoneInProof(void)
{
    ULONG at;

    WatchFresh();
    Frx = 0x3FFF;
    at = RdcuSvcClockMs();
    WatchPoll(at);
    at = WatchRun(at, 6, 50);
    CHECK(!Hc->Failed && Hc->FrameWatch.Proved == 2, "two proofs before the removal");
    FhStallHook = OnesInProof;
    FhRegWrite = CountedWrite;
    ProofWrites = 0;
    Sts |= STS_USBINT;
    WatchRun(at, 1, 50);
    FhRegWrite = ModelWrite;
    FhStallHook = NULL;
    CHECK(ProofWrites == 0, "nothing written after a removal in the proof");
    CHECK(!Hc->Failed && !Host.Failed && !WatchLogs, "a removal in the proof is no stopped counter");
    FhRegRead = ModelRead;
    WatchEnd();
}
static void AllOnesFrame(void)
{
    ULONG at;
    int i;
    WatchFresh();
    at = RdcuSvcClockMs();
    WatchPoll(at);
    CHECK(Hc->FrameWatch.Synced, "valid frame arms watch");
    FhRegRead = OnesRead;
    for (i = 1; i <= 4; i++) {
        WatchPoll(at + i * 100);
        CHECK(!Hc->FrameWatch.Synced && !Hc->Failed && !Host.Failed && !WatchLogs,
              "all ones frame disarms without removal or stopped-counter failure");
    }
    FhRegRead = ModelRead;
    WatchPoll(at + 400);
    WatchRun(at + 400, 4, 50);
    WatchPoll(at + 649);
    CHECK(!Hc->Failed && !WatchLogs, "valid reads get fresh budget after all ones");
    WatchPoll(at + 650);
    WatchRun(at + 650, 2, 1);
    CHECK(Hc->Failed && Host.Failed == 1 && WatchLogs == 1, "valid frozen reads eventually fail");
    WatchEnd();
}

/* The doorbell's wait over a standstill of the machine: the clock runs
   10 s on in its first sleep, the answer comes in its third. */
static int HeldSleeps;
static void HeldDoorbell(RDCU_HOST *h, void *context)
{
    (void)h;
    (void)context;
    if (++HeldSleeps == 1) FhSetClock(RdcuSvcClockMs() + 10000UL);
    if (HeldSleeps == 3) Sts |= STS_IAA;
}
static void HeldAdvance(void)
{
    WatchFresh();
    Cmd |= CMD_ASE;
    Sts |= STS_ASS;
    DoorbellDead = 1;
    HeldSleeps = 0;
    Host.WaitHook = HeldDoorbell;
    CHECK(AsyncWaitAdvance(E) && HeldSleeps == 3, "a standstill leaves the doorbell its time");
    Host.WaitHook = Hook;
    DoorbellDead = 0;
    Sts &= ~STS_IAA;
    WatchEnd();
}

static void CoarseClock(void)
{
    ULONG at;
    int i, moving;
    for (moving = 0; moving <= 1; moving++) {
        WatchFresh();
        FhClockStep = 16;
        W_FREEZE(!moving);
        at = RdcuSvcClockMs();
        WatchPoll(at);
        for (i = 1; i <= 15; i++) WatchPoll(at + i * 16);
        CHECK(RdcuSvcClockMs() - at == 240 && !Hc->Failed && !WatchLogs,
              "coarse clock below sampled threshold");
        WatchPoll(at + 255);
        CHECK(RdcuSvcClockMs() - at == 240 && !Hc->Failed && !WatchLogs,
              "same coarse tick still below threshold");
        WatchPoll(at + 256);
        WatchPoll(at + 257);
        CHECK(!Hc->Failed, "two proofs are not enough");
        WatchPoll(at + 258);
        CHECK(RdcuSvcClockMs() - at == 256 &&
              (moving ? !Hc->Failed && !Host.Failed && !WatchLogs :
                        Hc->Failed && Host.Failed == 1 && WatchLogs == 1),
              "first coarse tick past 250 detects only frozen frames");
        if (moving) {
            for (i = 17; i <= 125; i++) WatchPoll(at + i * 16);
            CHECK(!Hc->Failed && !Host.Failed && !WatchLogs, "coarse moving counter for two seconds");
        }
        FhClockStep = 0;
        WatchEnd();
    }
}

/* A frozen running controller need not obey Run/Stop. Keep both kinds
 * of client-page transfer until DMA is proven unreachable (records 0016
 * and 0038), using the same model and requests as CaseKept. */
static void FrameWatchNoHalt(void)
{
    USB_DEV *d;
    USB_PIPE client, own;
    ULONG at;
    WatchFresh();
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    memset(&client, 0, sizeof(client));
    memset(&own, 0, sizeof(own));
    CHECK(OpenEp(d, &client, 0x81, USB_EP_BULK, 512, 0) == USB_OK, "client pipe");
    CHECK(SubmitClient(0, &client) == USB_OK, "client request on pages");
    CHECK(OpenEp(d, &own, 0x82, USB_EP_BULK, 512, 0) == USB_OK, "core pipe");
    CHECK(Submit(1, &own, 1) == USB_OK, "core transfer on client pages");
    CHECK(client.OutHead == &Xf[0] && client.Cur == &Xf[0] && own.Cur == &Xf[1],
          "both requests queued before failure");
    HaltNever = 1;
    at = RdcuSvcClockMs();
    WatchPoll(at);
    WatchRun(at, 4, 50);
    WatchPoll(at + 249);
    CHECK(!Hc->Failed && !Host.Failed && !WatchLogs && Xf[0].Busy && Xf[1].Busy,
          "frozen requests pending below threshold");
    WatchPoll(at + 250);
    WatchRun(at + 250, 2, 1);
    CHECK(!(Cmd & CMD_RS) && !(Sts & STS_HALTED), "Run/Stop cleared but model refuses halt");
    CHECK(Hc->Failed && Hc->DmaKept && Host.DmaKept == 1, "failed DMA kept and told once");
    CHECK(Host.Failed == 1 && WatchLogs == 1, "failure and stopped counter line once");
    CHECK(client.Kept && client.OutHead == NULL &&
          Host.KeptCount == 1 && Host.KeptXfer[0] == &Rx[0], "client request held kept and told once");
    CHECK(E->Held == &Xf[1] && own.Cur == NULL && client.Cur == NULL,
          "core transfer held instead of completed");
    CHECK(Xf[0].Busy && Xf[1].Busy && XfDone[0] == 0 && XfDone[1] == 0,
          "neither client-page transfer called back");
    WatchPoll(at + 300);
    WatchPoll(at + 500);
    CHECK(Host.DmaKept == 1 && Host.KeptCount == 1 && Host.Failed == 1 && WatchLogs == 1,
          "later polls repeat no keep, failure or stopped counter notice");
    CHECK(client.Kept && client.OutHead == NULL && E->Held == &Xf[1] && Xf[0].Busy && Xf[1].Busy &&
          XfDone[0] == 0 && XfDone[1] == 0, "later polls preserve both held transfers");
    d->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_FALSE, "stop still cannot prove halt");
    EndIt();
    CHECK(XfDone[0] == 0 && XfDone[1] == 0 && Host.KeptCount == 1,
          "unproven stop and release call back neither request");
    CHECK(FhMemLive > 0 && FhDmaLive > 0, "unreachable DMA not proven, storage retained");
    UsbLogTap = NULL;
    NoViolation();
}

int main(void)
{
    FrameWatchNoHalt();
    HeldAdvance();
    GoneInProof();
    RetainedSleep();
    AllOnesFrame();
    CoarseClock();
    FrameWatchCases();
    RunningReset();
    Handoff(0);
    Handoff(1);
    DeadLine();
    DeadDoorbell();
    printf("test_x98_ehci: %d checks, %d failures\n", Checks, Fails);
    return Fails != 0;
}
