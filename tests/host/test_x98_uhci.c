/*
 * Host replay on the existing contract suite's controller and fake host.
 * Only the cases below run; the included suite supplies its model and helpers.
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#undef main
#define main x98_unused_uhci_main
#include "test_uhci_ct.c"
#undef main
#ifdef RDCU_TEST_WRAPPED
#define main RdcuTestMain
#endif

/* xHCI98 issue 6, docs/issues/06-full-speed-root-port-bugcheck.md:
 * the cause is a false High Speed report for FS/LS on a root port.
 * UHCI analogue, not an xHCI register replay: PORTSC CCS=1, LSDA=0/1.
 * Address through the schedule, then complete with the interrupt line dead
 * (issue 12, docs/issues/12-e7250-xp64-boot-enable-slot-refused.md: ISR never entered).
 */
static void RootSpeed(int low)
{
    USB_DEV *d;
    UQH *q;
    RDCU_U32 nb = 0;
    Fresh(low ? "issue6 low root" : "issue6 full root");
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(DoStart() == RDCU_OK, "started with interrupts enabled");
    U.Plugged = 1;
    U.Port[0] = (USHORT)(PORT_CCS | PORT_CSC | (low ? PORT_LSDA : 0));
    CHECK(RdcuCtlWork(Ctl, &nb) == RDCU_WORK_IDLE, "enumeration completed");
    d = Hc->RootDev[1];
    CHECK(d != NULL && d->Ready && d->Address == 1, "device addressed");
    if (d != NULL) {
        CHECK(d->Speed == (low ? USB_SPEED_LOW : USB_SPEED_FULL), "true root speed");
        CHECK(UsbOpenPipe(d, &PipeI, EpInt) == USB_OK, "interrupt pipe opened");
        Xfer(&XI, &PipeI, 0x9100, 8);
        Calls = 0;
        CHECK(UsbSubmit(&XI) == USB_OK, "submitted");
        q = (UQH *)PipeI.HcPriv;
        CHECK(((q->Td[0][1] & TD_LS) != 0) == low, "TD uses device speed");
        CHECK(XI.Busy && Calls == 0, "completion pending before poll");
        q->Td[0][1] = (q->Td[0][1] & ~(TD_ACTIVE | 0x7FFUL)) | ActLen(8);
        FhSetContext(FH_CTX_DEFERRED);
        UsbCtlDeferred(Hc);
        UsbCtlDeferred(Hc);
        FhSetContext(FH_CTX_WORK);
        CHECK(!XI.Busy && Calls == 1 && XI.Status == USB_OK && XI.Actual == 8,
              "issue12 completion collected exactly once without ISR");
        CHECK(UHCP(Hc)->UseIrq && U.Intr != 0, "line mode kept");
        UsbClosePipe(&PipeI);
    }
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block returned");
    NoViolation();
}

#define W_FRESH() Fresh("record 0074 frame watch")
#define W_START() DoStart()
#define W_FREEZE(v) (U.FrameFreeze = (v))
#define W_STOP() DoStop(RDCU_FALSE)
#define W_END() Finish()
#define W_RELEASE() CloseRelease()
#define W_MODES 4
#define W_INACTIVE(m) do { if ((m)==0) U.Cmd |= CMD_EGSM; else if ((m)==1) U.Cmd &= ~CMD_RS; else if ((m)==2) U.Halted = 1; else U.Cmd |= CMD_FGR; } while (0)
#define W_ACTIVE() do { U.Cmd = CMD_RS; U.Halted = 0; } while (0)
static void WatchQueue(void)
{
    USB_DEV *d;
    U.FrameFreeze = 0;
    d = Attach();
    U.FrameFreeze = 1;
    CHECK(d != NULL && d->Ready, "watch device enumerated");
    if (d == NULL || !d->Ready) return;
    CHECK(UsbOpenPipe(d, &PipeI, EpInt) == USB_OK, "watch pipe");
    Xfer(&XI, &PipeI, 0x9100, 8);
    Calls = 0;
    CHECK(UsbSubmit(&XI) == USB_OK, "watch submit");
}
#define W_QUEUE() WatchQueue()
#define W_BUSY() XI.Busy
#define W_IO() (!XI.Busy && XI.Status == USB_ERR_IO && Calls == 1)
#define W_CLOSE() UsbClosePipe(&PipeI)
#include "x98_framewatch.h"

static ULONG ResetSetAt, ResetClearAt;
static int ResetCleared;
static void ResetOut(RDCU_U32 port, int width, RDCU_U32 value)
{
    if (port == IO + UR_PORTSC(1)) {
        if (value & PORT_PR) ResetSetAt = RdcuSvcClockMs();
        if ((U.Port[0] & PORT_PR) && !(value & PORT_PR)) {
            ResetClearAt = RdcuSvcClockMs();
            ResetCleared++;
        }
    }
    MOut(port, width, value);
}
static void RunningReset(int low)
{
    USB_DEV *d;
    UCHAR speed = 0xFF;
    RDCU_U32 nb = 0;
    Fresh("issue15 software reset pin");
    CHECK(DoStart() == RDCU_OK, "started");
    U.Plugged = 1;
    U.Port[0] = PORT_CCS | PORT_CSC | PORT_PR | (low ? PORT_LSDA : 0);
    ResetSetAt = ResetClearAt = 0;
    ResetCleared = 0;
    FhIoOut = ResetOut;
    CHECK(UhciPortReset(Hc, 1, &speed) == USB_OK &&
          speed == (low ? USB_SPEED_LOW : USB_SPEED_FULL), "reset found running keeps speed");
    CHECK(ResetCleared == 1 && ResetClearAt - ResetSetAt == 50, "PR held for full 50 ms then written zero");
    FhIoOut = MOut;
    U.Port[0] |= PORT_CSC;
    CHECK(RdcuCtlWork(Ctl, &nb) == RDCU_WORK_IDLE, "reset enumeration pass");
    d = Hc->RootDev[1];
    CHECK(d != NULL && d->Ready && d->Speed == (low ? USB_SPEED_LOW : USB_SPEED_FULL), "running reset still enumerates at true speed");
    CHECK(DoStop(RDCU_FALSE), "stopped");
    Finish();
    NoViolation();
}

/* A control transfer over a standstill of the machine: the clock runs
   10 s on in the wait's first step, the model answers nothing until the
   wait is over its limit, then runs. Dead: it never answers again. */
static ULONG HeldSteps, HeldUntil;
static void HeldHook(RDCU_HOST *h, void *c)
{
    if (++HeldSteps == 1) FhSetClock(RdcuSvcClockMs() + 10000UL);
    if (HeldSteps >= HeldUntil) Hook(h, c);
    else if (HeldSteps > 200) UsbCtlDeferred(Hc);   /* the cancel's pass */
}
static void HeldControl(ULONG until, int want, RDCU_BOOL byClock)
{
    USB_DEV *d;
    UCHAR desc[8];
    ULONG got = 0;
    int r;

    Fresh("control transfer over a standstill");
    CHECK(DoStart() == RDCU_OK, "started");
    d = Attach();
    CHECK(d != NULL && d->Ready, "attached before the standstill");
    if (d != NULL && d->Ready) {
        HeldSteps = 0;
        HeldUntil = until;
        Host.WaitHook = HeldHook;
        Host.EventByClock = byClock;        /* the first wait ends at its first wake */
        r = UsbControl(d, USB_RT_IN | USB_RT_STD | USB_RT_DEVICE, USB_REQ_GET_DESCRIPTOR,
                       USB_DT_DEVICE << 8, 0, 8, desc, 100, &got);
        Host.WaitHook = Hook;
        Host.EventByClock = RDCU_FALSE;
        CHECK(r == want, "the transfer has its time after the standstill, once");
        CHECK(want == USB_OK ? HeldSteps == until : HeldSteps > 200 && HeldSteps < 210,
              "one further wait");
    }
    CHECK(DoStop(RDCU_FALSE), "stopped");
    Finish();
    NoViolation();
}

int main(void)
{
    HeldControl(103, USB_OK, RDCU_FALSE);
    HeldControl(4, USB_OK, RDCU_TRUE);
    HeldControl(0xFFFFFFFFUL, USB_ERR_TIMEOUT, RDCU_FALSE);
    FrameWatchCases();
    RunningReset(0);
    RunningReset(1);
    RootSpeed(0);
    RootSpeed(1);
    printf("test_x98_uhci: %d checks, %d failures\n", Checks, Fails);
    return Fails != 0;
}
