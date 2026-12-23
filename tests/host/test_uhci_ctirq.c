/*
 * test_uhci_ctirq.c - the UHCI core's interrupt path, its answer to a
 * controller that reads all ones or fails, its stop and release when the
 * halt is not proven, and its take-over from and hand-back to the
 * firmware, on the fake host of the contract (src/uhci/hcuhci.c built with
 * RDCU_ON_CONTRACT, through its table RdcuCoreUhci and the front). These
 * are the cases of the interim seam's suites test_irq_uhci.c,
 * test_gone_uhci.c and test_bios_uhci.c that test_uhci_ct.c does not
 * cover (design record 0056, section 13.4; release 2's task 2.3-2), each
 * written against the contract's entries: RdcuCtlInterrupt for the
 * handler, RdcuCtlDeferred for the poll, RdcuCtlWork for the worker,
 * RdcuCtlDelivery for the interrupt switch, RdcuCtlStop, RdcuCtlHalt,
 * RdcuCtlRelease and RdcuCtlBiosReturn. docs/testing/seam-cases-uhci.md
 * lists the old cases and where each is now.
 *
 * As test_x98_uhci.c does, it includes test_uhci_ct.c for its register
 * model (USBCMD, USBSTS, USBINTR, FRNUM, FRBASE, SOFMOD and the two root
 * ports, UHCI 1.1, sections 2.1.1 to 2.1.7), its PCI configuration space
 * on the fake (the Command register and LEGSUP, section 5.2.1, stored as
 * written), its runner and its helpers, and runs only the cases below. Its
 * own wrappers of the model's port hooks count reads and writes, the
 * writes the handler makes, and each USBSTS cause a write acknowledges;
 * and log each I/O and PCI write in order with the clock, for the
 * hand-back's order. The interrupt line is asserted while PIRQ is
 * enabled (LEGSUP bit 13) and a cause is set with its enable, or a host
 * system error or process error is set, which no enable masks (sections
 * 4.2.2 and 4.2.3).
 *
 * Built with RDCU_ON_CONTRACT (scripts/test-usb.ps1).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#undef main
#define main uhci_ctirq_unused_main
#include "test_uhci_ct.c"
#undef main
#ifdef RDCU_TEST_WRAPPED
#define main RdcuTestMain
#endif

/* this suite's checks name their case in brackets, so that an altered
   copy's judge reads the whole case name (tests/test-uhci-seam-mutations.py);
   test_uhci_ct.c's own helpers keep their form */
#undef CHECK
#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL [%s] %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- Counting wrappers of the model ------------------------------------ */

static ULONG Reads, Writes, IsrWrites, PciAt;
static ULONG Acked[5];
static int BmeAtReset, BmeAtRun;        /* bus mastering at HCRESET and at Run/Stop's set; -1 none */
static RDCU_U32 FwBase;                 /* the firmware's frame list base, invalid after the take-over */
static int FwValid, PointedAtFw;

/* the write log: 'I' an I/O write (Off its register), 'P' a write of
   configuration space (Off its offset, Val the word there after it) */
typedef struct {
    char        What;
    RDCU_U32    Off;
    RDCU_U32    Val;
    RDCU_U32    Ms;
} EV;
static EV Ev[512];
static int NEv;

static void EvAdd(char What, RDCU_U32 Off, RDCU_U32 Val)
{
    if (NEv < (int)(sizeof(Ev) / sizeof(Ev[0]))) {
        Ev[NEv].What = What;
        Ev[NEv].Off = Off;
        Ev[NEv].Val = Val;
        Ev[NEv].Ms = RdcuSvcClockMs();
        NEv++;
    }
}

/* Any context, as the model */
static RDCU_U32 CIn(RDCU_U32 port, int width)
{
    Reads++;
    return MIn(port, width);
}

/* Any context, as the model */
static void COut(RDCU_U32 port, int width, RDCU_U32 value)
{
    RDCU_U32 off = port - IO;
    int i;

    Writes++;
    if (FhContext() == FH_CTX_INTERRUPT && !FhIrqSyncDepth) {
        IsrWrites++;
    }
    EvAdd('I', off, value);
    if (!U.Dead && off == UR_USBSTS) {
        for (i = 0; i < 5; i++) {
            if ((value & U.Sts) & (1UL << i)) {
                Acked[i]++;
            }
        }
    }
    if (!U.Dead && off == UR_USBCMD) {
        if (value & CMD_HCRESET) {
            BmeAtReset = (PciWord(4) & 4) != 0;
        } else if ((value & CMD_RS) && !(U.Cmd & CMD_RS)) {
            BmeAtRun = (PciWord(4) & 4) != 0;
            if (!FwValid && U.Frbase == FwBase) {
                PointedAtFw = 1;
            }
        }
    }
    if (!U.Dead && off == UR_FRBASE && !FwValid && value == FwBase) {
        PointedAtFw = 1;
    }
    MOut(port, width, value);
}

/* the first write of LEGSUP takes the controller from the firmware, whose
   schedule memory has no lifetime after it; what the core noted by then */
static int TakeOvers;
static USB_BIOS_STATE BiosAtTakeOver;
static void (*PciHookNext)(RDCU_HOST *HostArg, RDCU_U32 Offset, RDCU_U32 Length);

/* Work context, in the fake's PCI write */
static void PciSeen(RDCU_HOST *HostArg, RDCU_U32 Offset, RDCU_U32 Length)
{
    PciAt++;
    EvAdd('P', Offset, (RDCU_U32)PciWord((int)Offset & ~1));
    if (Offset == 0xC0 && FwValid) {
        FwValid = 0;
        TakeOvers++;
        BiosAtTakeOver = Hc->Bios;
    }
    if (PciHookNext != NULL) {
        PciHookNext(HostArg, Offset, Length);
    }
}

static int Find(int From, char What, RDCU_U32 Off, RDCU_U32 Val)
{
    int i;

    for (i = From; i < NEv; i++) {
        if (Ev[i].What == What && Ev[i].Off == Off && Ev[i].Val == Val) {
            return i;
        }
    }
    return -1;
}

/* the first write of a register or offset from event From on, any value */
static int FindAt(int From, char What, RDCU_U32 Off)
{
    int i;

    for (i = From; i < NEv; i++) {
        if (Ev[i].What == What && Ev[i].Off == Off) {
            return i;
        }
    }
    return -1;
}

static void ClearCounts(void)
{
    memset(Acked, 0, sizeof(Acked));
    Reads = Writes = IsrWrites = PciAt = 0;
    NEv = 0;
}

/* ---- The log ----------------------------------------------------------- */

static char Lines[64][160];
static int NLines;

static void Tap(const char *Line)
{
    if (NLines < 64) {
        strncpy(Lines[NLines], Line, sizeof(Lines[0]) - 1);
        Lines[NLines][sizeof(Lines[0]) - 1] = 0;
        NLines++;
    }
}

static int Count(const char *Text)
{
    int i, n = 0;

    for (i = 0; i < NLines; i++) {
        if (strstr(Lines[i], Text) != NULL) {
            n++;
        }
    }
    return n;
}

/* ---- Set-up ------------------------------------------------------------ */

/* A fresh fake, model and counters, the controller created; work context */
static void New(const char *Name, RDCU_U32 Irq)
{
    Fresh(Name);
    FillStart(Irq);
    FhIoIn = CIn;
    FhIoOut = COut;
    FhPciWriteHook = PciSeen;
    PciHookNext = NULL;
    UsbLogTap = Tap;
    NLines = 0;
    BmeAtReset = BmeAtRun = -1;
    FwBase = 0;
    FwValid = 0;
    PointedAtFw = 0;
    TakeOvers = 0;
    ClearCounts();
}

static void Up(const char *Name, RDCU_U32 Irq)
{
    New(Name, Irq);
    CHECK(DoStart() == RDCU_OK && Hc->Running, "started");
    ClearCounts();
}

static void End(void)
{
    UsbLogTap = NULL;
    NoViolation();
}

static RDCU_BOOL Isr(void)
{
    int saved = FhContext();
    RDCU_BOOL r;

    FhSetContext(FH_CTX_INTERRUPT);
    r = RdcuCtlInterrupt(Ctl);
    FhSetContext(saved);
    return r;
}

static void Deferred(void)
{
    int saved = FhContext();

    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(Ctl);
    FhSetContext(saved);
}

static void Work(void)
{
    RDCU_U32 nb = 0;

    FhSetContext(FH_CTX_WORK);
    (void)RdcuCtlWork(Ctl, &nb);
}

/* the line as the model asserts it: PIRQ enabled and a cause set with its
   enable, or a fatal cause */
static int Line(void)
{
    if (U.Dead || !(PciWord(0xC0) & 0x2000)) {
        return 0;
    }
    return (U.Sts & (UhciIrqCauses(U.Intr) | STS_HSE | STS_HCPE)) != 0;
}

/* the line's other device: the handler run while the line is asserted or
   another device's interrupt is pending, as a shared line dispatches it;
   answers the claims, a storm being 200 passes */
static ULONG Claims;
static int Storm;

static void Dispatch(int Other)
{
    ULONG n;

    Claims = 0;
    Storm = 0;
    for (n = 0; n < 200; n++) {
        if (!Other && !Line()) {
            return;
        }
        if (Isr()) {
            Claims++;
            continue;
        }
        Other = 0;
    }
    Storm = 1;
}

/* ---- The handler and the poll (test_irq_uhci.c) ------------------------ */

static void NotOurs(void)
{
    Up("another device's interrupt, nothing of ours pending, on the line", RDCU_IRQ_LINE);
    Dispatch(1);
    CHECK(Claims == 0 && Writes == 0 && !Storm, "not claimed, nothing written, no storm");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    End();

    Up("the transaction causes in USBSTS, polled", RDCU_IRQ_NONE);
    U.Sts = STS_USBINT | STS_ERR | STS_RD;
    CHECK(!Isr() && Writes == 0, "not ours, nothing written");
    Dispatch(1);
    CHECK(Claims == 0 && !Storm, "another device's interrupt reaches its handler");
    CHECK(U.Sts == (STS_USBINT | STS_ERR | STS_RD), "the status left for the poll");
    Deferred();
    CHECK(U.Sts == 0 && Acked[0] == 1 && Acked[1] == 1 && Acked[2] == 1, "the poll acknowledges each once");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    End();
}

/* the handler of a polled controller claims nothing, its fatal causes
   included: with PIRQ closed every cause is the poll's (UhciInterrupt) */
static void PolledFatal(USHORT Bit, const char *Name, const char *Text)
{
    Up(Name, RDCU_IRQ_NONE);
    U.Sts = Bit;
    CHECK(!Isr() && Writes == 0, "not the handler's, nothing written");
    CHECK(U.Sts == Bit, "left for the poll");
    Deferred();
    CHECK(Hc->Failed && Count(Text) == 1, "the poll fails the controller, logged once");
    CHECK(Acked[Bit == STS_HSE ? 3 : 4] == 1 && !(U.Cmd & CMD_RS) && U.Halted, "acknowledged once, halted");
    Deferred();
    CHECK(Count("controller failed") == 1, "a later poll logs nothing more");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    End();
}

static void Cause(USHORT Bits, const char *Name)
{
    int i;
    ULONG w;

    Up(Name, RDCU_IRQ_LINE);
    U.Sts = Bits;
    CHECK(Line(), "the line asserted");
    CHECK(Isr(), "ours");
    for (i = 0; i < 5; i++) {
        if (Bits & (1 << i)) {
            CHECK(Acked[i] == 1, "each cause acknowledged exactly once");
        } else {
            CHECK(Acked[i] == 0, "no other status bit acknowledged");
        }
    }
    CHECK(IsrWrites == 1, "in one write");
    CHECK(!Line(), "the line deasserted");
    w = Writes;
    CHECK(!Isr() && Writes == w, "a second call: not ours, nothing written");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    End();
}

static void FatalLogged(void)
{
    Up("a host system error taken by the handler, on the line", RDCU_IRQ_LINE);
    U.Sts = STS_HSE;
    CHECK(Isr() && Count("controller failed") == 0, "ours, nothing logged by the handler");
    Deferred();
    CHECK(Count("host system error (status 0008); controller failed") == 1, "logged by the poll");
    CHECK(Hc->Failed && Host.Failed == 1, "the controller failed, the host told");
    U.Sts = STS_HSE;
    Deferred();
    CHECK(Count("controller failed") == 1 && Host.Failed == 1, "once");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    End();
}

static void AllOnes(RDCU_U32 Irq)
{
    ULONG r, w;

    Up(Irq ? "all ones, on the line" : "all ones, polled", Irq);
    U.Sts = STS_USBINT;
    U.Dead = 1;
    CHECK(!Isr() && Writes == 0, "not ours, nothing written by the handler");
    Deferred();
    CHECK(Hc->Removed && Hc->DmaKept, "the poll marks the controller removed and kept, in one hold");
    CHECK(Count("controller gone") == 1, "logged once");
    r = Reads;
    w = Writes;
    Deferred();
    Deferred();
    CHECK(!Isr(), "not ours after");
    CHECK(Reads == r && Writes == w, "the controller left alone after");
    CHECK(Count("controller gone") == 1 && Count("controller failed") == 0, "nothing more logged");
    CHECK(Hc->Ops->PortStatus(Hc, 1) == 0 && Hc->Ops->PortStatus(Hc, 2) == 0, "its ports read as empty");
    CHECK(Reads == r && Writes == w, "and are not read");
    CHECK(DoStop(RDCU_FALSE) == RDCU_FALSE && Writes == w, "the stop: not proven, nothing written");
    CloseRelease();
    RdcuCtlDestroy(Ctl);
    End();
}

/* all ones once, then the registers answer again with the port connected */
static void Comeback(RDCU_U32 Irq)
{
    USB_DEV *d;
    ULONG r, w, frees;
    int absents, dma;
    RDCU_U32 word;

    Up(Irq ? "all ones once, then the registers back, on the line" :
             "all ones once, then the registers back, polled", Irq);
    d = Attach();
    CHECK(d != NULL && d->Ready, "a device attached");
    if (d == NULL) {
        Finish();
        End();
        return;
    }
    CHECK(UsbOpenPipe(d, &PipeB, EpBulk) == USB_OK && UsbOpenPipe(d, &PipeI, EpInt) == USB_OK,
          "a bulk and an interrupt endpoint opened");
    Xfer(&XB, &PipeB, 0x9000, 64);
    Calls = 0;
    CHECK(UsbSubmit(&XB) == USB_OK && XB.Busy, "a transfer outstanding");
    U.Dead = 1;
    Deferred();
    CHECK(Hc->Removed && Hc->DmaKept, "the poll marks the controller removed");
    U.Dead = 0;
    U.Sts = STS_USBINT | STS_HSE;
    ClearCounts();
    absents = Host.Absents;
    CHECK(Hc->Ops->PortStatus(Hc, 1) == 0, "its port reads empty, though connected again");
    CHECK(!Isr(), "the handler: not ours");
    Xfer(&XI, &PipeI, 0x9100, 8);
    CHECK(UsbSubmit(&XI) == USB_ERR_NODEV && !XI.Busy, "a new submission refused");
    /* the mark alone, as before the notice sets the cancel word */
    word = Host.Cancel;
    Host.Cancel = RDCU_CANCEL_NONE;
    CHECK(!XI.Busy && UsbSubmit(&XI) == USB_ERR_NODEV && !XI.Busy, "and by the mark alone, the cancel word still clear");
    Host.Cancel = word;
    Deferred();
    CHECK(Host.Cancel == RDCU_CANCEL_GONE, "the removal told to the host: the cancel word gone");
    Work();
    CHECK(Hc->RootDev[1] == d && XB.Busy && Calls == 0, "the work pass stops at the word");
    CHECK(!Hc->Failed && Count("controller failed") == 0, "the host system error read after the removal not taken");
    frees = DmaFrees;
    CHECK(DoStop(RDCU_TRUE) == RDCU_FALSE && Hc->DmaKept && !Hc->Running, "the host's stop, gone: not proven, kept");
    CHECK(Hc->RootDev[1] == NULL && !d->InUse && Host.Absents > absents, "the device removed, told to the host");
    CHECK(!XB.Busy && XB.Status != USB_OK, "its outstanding transfer ended, not completed");
    CHECK(DmaFrees == frees, "the detach gives nothing back");
    ClosePipes();
    CHECK(DmaFrees == frees, "nor the client's closes");
    dma = FhDmaLive;
    CloseRelease();
    CHECK(Calls == 1, "called back once");
    CHECK(FhDmaLive == dma && DmaFrees == frees, "the release keeps the memory");
    r = Reads;
    w = Writes;
    CHECK(r == 0 && w == 0, "no register touched after the removal");
    RdcuCtlDestroy(Ctl);
    End();
}

/* a fatal controller error: logged once, masked, halted (or kept), its
   transfers ended with USB_ERR_IO, its ports empty, new transfers refused,
   no recovery (record 0018); Stuck 1, the host's halt not seen before it,
   2, the failure's own halt not seen */
static void FailCase(RDCU_U32 Irq, int Stuck)
{
    static char name[100];
    USB_DEV *d;
    ULONG frees;
    int dma;

    sprintf(name, "a fatal error, %s%s", Irq ? "on the line" : "polled",
            Stuck == 1 ? ", the host's halt not seen first" : Stuck ? ", the halt not seen at the failure" : "");
    Up(name, Irq);
    d = Attach();
    CHECK(d != NULL && d->Ready, "a device attached");
    if (d == NULL) {
        Finish();
        End();
        return;
    }
    CHECK(UsbOpenPipe(d, &PipeB, EpBulk) == USB_OK && UsbOpenPipe(d, &PipeI, EpInt) == USB_OK,
          "two endpoints opened");
    Xfer(&XB, &PipeB, 0x9000, 64);
    Xfer(&XI, &PipeI, 0x9100, 8);
    Calls = 0;
    CHECK(UsbSubmit(&XB) == USB_OK && UsbSubmit(&XI) == USB_OK, "two transfers outstanding");
    U.HaltNever = Stuck != 0;
    if (Stuck == 1) {
        FhSetContext(FH_CTX_WORK);
        CHECK(RdcuCtlHalt(Ctl) == RDCU_FALSE && Hc->DmaKept, "the host's halt not seen: kept");
        CHECK(Count("did not halt at the host's request; its memory kept") == 1, "logged once");
        CHECK(Hc->Running, "Running unchanged by the halt");
        CHECK(XB.Busy && XI.Busy, "both transfers still on their pipes");
    }
    U.Sts |= STS_HSE;
    if (Irq) {
        Dispatch(0);
        CHECK(Claims == 1 && !Storm, "claimed once, no storm");
    }
    Deferred();
    CHECK(Hc->Failed && Count("controller failed") == 1, "failed, logged once");
    CHECK(U.Intr == 0 && !(U.Cmd & CMD_RS), "its interrupts masked, Run/Stop clear");
    CHECK(!XB.Busy && XB.Status == USB_ERR_IO && !XI.Busy && XI.Status == USB_ERR_IO && Calls == 2,
          "both transfers ended with USB_ERR_IO, each callback once");
    if (!Stuck) {
        CHECK(!Hc->DmaKept && U.Halted, "halted: not kept");
    } else {
        CHECK(Hc->DmaKept && Count("did not halt after the error; its memory kept") == 1, "the halt not seen: kept, logged");
    }
    Xfer(&XE, &PipeB, 0x9000, 64);
    CHECK(UsbSubmit(&XE) == USB_ERR_NODEV && !XE.Busy, "a new transfer refused");
    CHECK(Hc->Ops->PortStatus(Hc, 1) == 0, "its port reads empty, though connected");
    U.Sts |= STS_HSE;
    Deferred();
    CHECK(Count("controller failed") == 1 && Calls == 2, "a later poll does nothing more");
    Work();
    CHECK(Hc->RootDev[1] == NULL && !d->InUse, "the device removed by the worker");
    frees = DmaFrees;
    ClosePipes();
    if (Stuck) {
        CHECK(DmaFrees == frees, "the halt not seen: nothing given back at the closes");
    } else {
        CHECK(DmaFrees > frees, "halted: the endpoints given back, as before");
    }
    CHECK(DoStop(RDCU_FALSE) == (Stuck ? RDCU_FALSE : RDCU_TRUE) && !Hc->Running, "stopped; proven unless kept");
    dma = FhDmaLive;
    CloseRelease();
    if (Stuck) {
        CHECK(FhDmaLive == dma && DmaFrees == frees, "the release gives nothing back");
    } else {
        CHECK(FhDmaLive == 0, "released, every page back");
    }
    RdcuCtlDestroy(Ctl);
    End();
}

/* a start that fails after its reset turns bus mastering off again, the
   decoding left on (record 0018, section 8); a healthy one turns it on
   after the reset and before Run/Stop */
static void BusMasterOrder(void)
{
    New("bus mastering at the start", RDCU_IRQ_NONE);
    CHECK(DoStart() == RDCU_OK, "started");
    CHECK(BmeAtReset == 0 && BmeAtRun == 1 && (PciWord(4) & 4), "off at the reset, on before Run/Stop");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    End();

    New("a start that fails after its reset", RDCU_IRQ_NONE);
    FhDmaFailAt = 1;
    CHECK(DoStart() == RDCU_E_NOMEM, "refused at its first allocation");
    FhDmaFailAt = 0;
    CHECK(BmeAtReset == 0 && Logged(UR_USBCMD, CMD_HCRESET, NULL) == 1, "after the reset, bus mastering off at it");
    CHECK(!(PciWord(4) & 4) && (PciWord(4) & 1), "bus mastering off again, the decoding left on");
    CHECK(!Hc->Running && BmeAtRun == -1, "never run");
    CloseRelease();
    RdcuCtlDestroy(Ctl);
    End();
}

/* a controller its poll finds removed, stopped: ByPoll 1 before the stop,
   0 gone by the host. Its device detached, both endpoints closed, both
   transfers ended and called back, nothing given back to the DMA pool
   (record 0041, question 202). And 2: another processor's deferred run at
   the device's departure in the stop's detach, which the seam's stop met
   with the controller's removal (question 202): here it reads nothing */
static int RsPollAtAbsent;
static int RsPolled;
static ULONG RsReads;

/* Work context, inside RdcuSvcDevAbsent; the deferred run another
   processor makes there */
static void RsAbsent(RDCU_HOST *HostArg, RDCU_DEV *Dev, int Step)
{
    (void)HostArg;
    (void)Dev;
    if (Step == FH_DEV_ABSENT && RsPollAtAbsent && !RsPolled) {
        RsPolled = 1;
        RsReads = Reads;
        Deferred();
        RsReads = Reads - RsReads;
    }
}

static void RemovedStop(int ByPoll)
{
    USB_DEV *d;
    ULONG frees, w;
    int dma;
    RDCU_BOOL proven;

    Up(ByPoll == 2 ? "the stop, a deferred run during its detach" :
       ByPoll ? "the stop of a controller its poll marked removed" : "the stop, gone, with a device", RDCU_IRQ_NONE);
    d = Attach();
    CHECK(d != NULL && d->Ready, "a device attached");
    if (d == NULL) {
        Finish();
        End();
        return;
    }
    CHECK(UsbOpenPipe(d, &PipeB, EpBulk) == USB_OK && UsbOpenPipe(d, &PipeI, EpInt) == USB_OK,
          "two endpoints opened");
    Xfer(&XB, &PipeB, 0x9000, 64);
    Xfer(&XI, &PipeI, 0x9100, 8);
    Calls = 0;
    CHECK(UsbSubmit(&XB) == USB_OK && UsbSubmit(&XI) == USB_OK, "two transfers outstanding");
    if (ByPoll == 1) {
        U.Dead = 1;
        Deferred();
        CHECK(Hc->Removed && Hc->DmaKept, "the poll marks it removed and kept");
    }
    RsPollAtAbsent = (ByPoll == 2);
    RsPolled = 0;
    Host.DevHook = RsAbsent;
    frees = DmaFrees;
    w = Writes;
    proven = DoStop((RDCU_BOOL)(ByPoll == 0));
    Host.DevHook = NULL;
    if (ByPoll == 2) {
        /* the stop's halt is proven before its detach and the poll reads
           no register of a controller no longer running: the race of the
           seam's stop with another processor's poll has no window here */
        CHECK(RsPolled && RsReads == 0 && !Hc->Removed && !Hc->DmaKept, "the run reads no register, marks nothing");
        CHECK(proven == RDCU_TRUE, "the stop proven");
    } else {
        CHECK(proven == RDCU_FALSE && Hc->Removed && Hc->DmaKept, "removed and kept: not proven");
        CHECK(Writes == w, "no register written");
        CHECK(DmaFrees == frees, "no queue head or TD given back at the detach");
    }
    if (ByPoll == 0) {
        CHECK(Count("uhci: removed at the stop; its memory kept") == 1, "logged once");
    }
    CHECK(!Hc->Running && Hc->RootDev[1] == NULL && !d->InUse, "stopped, its device detached");
    CHECK(!XB.Busy && !XI.Busy, "both transfers ended");
    frees = DmaFrees;
    ClosePipes();
    if (ByPoll == 2) {
        CHECK(DmaFrees > frees, "the client's closes give the core's state back");
    } else {
        CHECK(DmaFrees == frees, "nor at the client's closes");
    }
    dma = FhDmaLive;
    CloseRelease();
    CHECK(Calls == 2, "both called back");
    if (ByPoll == 2) {
        CHECK(FhDmaLive == 0, "every page back");
    } else {
        CHECK(FhDmaLive == dma && DmaFrees == frees, "the release keeps the memory");
    }
    RdcuCtlDestroy(Ctl);
    U.Dead = 0;
    End();
}

/* kept by the host's halt not seen; the controller halts after: DmaKept
   final, the release gives nothing back (record 0044) */
static void KeptThenHalted(void)
{
    int dma;
    ULONG frees;

    Up("kept by a halt not seen, halted after", RDCU_IRQ_NONE);
    U.HaltNever = 1;
    FhSetContext(FH_CTX_WORK);
    CHECK(RdcuCtlHalt(Ctl) == RDCU_FALSE && Hc->DmaKept, "the host's halt not seen: kept");
    U.HaltNever = 0;
    (void)DoStop(RDCU_FALSE);
    CHECK(!Hc->Running && U.Halted && Hc->DmaKept, "stopped and halted now, still kept");
    frees = DmaFrees;
    dma = FhDmaLive;
    CloseRelease();
    CHECK(FhDmaLive == dma && DmaFrees == frees && Host.DmaKept == 1, "the release gives nothing back; told once");
    RdcuCtlDestroy(Ctl);
    End();
}

/* reading all ones at the stop, not marked removed: kept at the stop, the
   release giving nothing back (record 0044) */
static void AllOnesAtStop(void)
{
    int dma;
    ULONG frees;

    Up("all ones at the stop, not marked removed", RDCU_IRQ_NONE);
    U.Dead = 1;
    frees = DmaFrees;
    CHECK(DoStop(RDCU_FALSE) == RDCU_FALSE, "not proven");
    CHECK(!Hc->Running && Hc->DmaKept && !Hc->Removed, "stopped and kept, not marked removed");
    CHECK(Count("its halt not seen at the stop; its memory kept") == 1, "logged once");
    dma = FhDmaLive;
    CloseRelease();
    CHECK(FhDmaLive == dma && DmaFrees == frees, "the release gives nothing back");
    RdcuCtlDestroy(Ctl);
    U.Dead = 0;
    End();
}

/* stopped while it answered, reading all ones at the release: kept there */
static void AllOnesAtRelease(void)
{
    int dma;
    ULONG frees;

    Up("all ones at the release", RDCU_IRQ_NONE);
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE && !Hc->DmaKept, "stopped, proven, not kept");
    U.Dead = 1;
    frees = DmaFrees;
    dma = FhDmaLive;
    CloseRelease();
    CHECK(Hc->DmaKept && FhDmaLive == dma && DmaFrees == frees, "the release reads all ones: kept, nothing freed");
    RdcuCtlDestroy(Ctl);
    U.Dead = 0;
    End();
}

/* the descriptors' interrupt on completion as the start's mode says,
   though the start enables nothing before the switch (record 0052) */
static void IocBits(RDCU_U32 Irq)
{
    USB_DEV *d;
    UQH *q;

    Up(Irq ? "the transfers' IOC bits, on the line" : "the transfers' IOC bits, polled", Irq);
    d = Attach();
    CHECK(d != NULL && d->Ready, "a device attached");
    if (d != NULL) {
        CHECK(UsbOpenPipe(d, &PipeB, EpBulk) == USB_OK, "a bulk endpoint opened");
        Xfer(&XB, &PipeB, 0x9000, 192);
        CHECK(UsbSubmit(&XB) == USB_OK, "a transfer of three packets queued");
        q = (UQH *)PipeB.HcPriv;
        CHECK(q != NULL && q->Used == 3, "three TDs");
        if (q != NULL && q->Used == 3) {
            CHECK(((q->Td[2][1] & TD_IOC) != 0) == (Irq != RDCU_IRQ_NONE), "its last TD interrupts on completion as the mode says");
            CHECK(!(q->Td[0][1] & TD_IOC) && !(q->Td[1][1] & TD_IOC), "no other");
        }
        UsbClosePipe(&PipeB);
    }
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    End();
}

/* ---- The interrupt switch (design record 0052; RdcuCtlDelivery) -------- */

static void PlantFatal(RDCU_HOST *HostArg, RDCU_U32 Offset, RDCU_U32 Length)
{
    (void)HostArg;
    (void)Length;
    if (Offset == 0xC0) {
        PciHookNext = NULL;
        U.Sts |= STS_HSE;
        Dispatch(0);
    }
}

/* the switch on after a switch off: LEGSUP before USBINTR, USBINTR inside
   the section with the lock held, a cause set before the switch raising
   the line at it and claimed; a fatal cause raised at the PCI write,
   before the section, claimed by the handler and logged by the poll */
static void SwitchOn(void)
{
    int at = -1, n, syncs;

    Up("the switch on", RDCU_IRQ_LINE);
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !Hc->Irq.Live, "switched off first");
    U.Sts = STS_USBINT;
    U.LogCount = 0;
    syncs = (int)Host.IrqSyncCalls;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_OK, "RDCU_OK");
    n = Logged(UR_USBINTR, 0x000F, &at);
    CHECK(n == 1 && at >= 0 && U.LogLegsup[at] == 0x2000 && U.Intr == 0x000F, "LEGSUP 2000h written before USBINTR 000Fh");
    CHECK(at >= 0 && U.LogSync[at], "USBINTR written inside the section, the lock held");
    CHECK(Hc->Irq.Live && UHCP(Hc)->UseIrq && UHCP(Hc)->LineOpen && Hc->Irq.Fallback == 0, "live in the shared layer and the core");
    CHECK(U.Sts == STS_USBINT && Line(), "the cause set before the switch raises the line");
    ClearCounts();
    Dispatch(0);
    CHECK(Claims == 1 && Acked[0] == 1 && !Storm && !Line(), "and is claimed by the handler, nothing lost");
    syncs = (int)Host.IrqSyncCalls;
    n = (int)Writes;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_OK && (int)Host.IrqSyncCalls == syncs && (int)Writes == n,
          "again: RDCU_OK, nothing done");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    End();

    Up("the switch on: a fatal cause at the PCI write", RDCU_IRQ_LINE);
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK, "switched off first");
    ClearCounts();
    PciHookNext = PlantFatal;
    (void)RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE);
    PciHookNext = NULL;
    CHECK(Claims == 1 && Acked[3] == 1, "the fatal cause claimed by the handler before the section");
    Deferred();
    CHECK(Hc->Failed && Count("host system error") == 1, "the poll logs the fatal cause the handler kept");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    End();
}

static HCD_OPS NoStepOps;

static void FailAtUnlock(RDCU_HOST *HostArg, void *Context)
{
    (void)HostArg;
    (void)Context;
    U.Sts |= STS_HSE;
    Deferred();
}

static void GoneAtUnlock(RDCU_HOST *HostArg, void *Context)
{
    (void)HostArg;
    (void)Context;
    U.Dead = 1;
    Deferred();
}

static void HcpeAtUnlock(RDCU_HOST *HostArg, void *Context)
{
    (void)HostArg;
    (void)Context;
    U.Sts |= STS_HCPE;
    Deferred();
}

static void DeadAtSync(RDCU_HOST *HostArg)
{
    (void)HostArg;
    FhBeforeIrqSync = NULL;
    U.Dead = 1;
}

/* the switch refused, nothing written: a table without IrqStep, the mode
   the start did not build, a controller not running, failed, sleeping or
   removed; all ones inside the section; another processor's poll between
   the entry's first test and its lock that fails the controller or marks
   it removed */
static void Refusals(void)
{
    ULONG w, p;
    RDCU_STATUS r;
    const HCD_OPS *ops;

    Up("the switch refused: a table without IrqStep", RDCU_IRQ_LINE);
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK, "switched off first");
    ops = Hc->Ops;
    NoStepOps = *ops;
    NoStepOps.IrqStep = NULL;
    Hc->Ops = &NoStepOps;
    ClearCounts();
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_E_PARAM && Writes == 0 && PciAt == 0, "RDCU_E_PARAM, nothing written");
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_PARAM && Writes == 0 && PciAt == 0, "the switch off too");
    Hc->Ops = ops;
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    End();

    Up("the switch refused: started polled", RDCU_IRQ_NONE);
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_E_PARAM, "RDCU_E_PARAM");
    CHECK(PciWord(0xC0) == 0x8F00 && Writes == 0 && PciAt == 0 && U.Intr == 0 && !Hc->Irq.Live,
          "nothing written, LEGSUP still 8F00h");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    End();

    Up("the switch refused: not running, failed, sleeping, removed", RDCU_IRQ_LINE);
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK, "switched off first");
    ClearCounts();
    Hc->Running = 0;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_E_BUSY && PciAt == 0, "not running: RDCU_E_BUSY, nothing written");
    Hc->Running = 1;
    Hc->Failed = 1;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_E_BUSY && PciAt == 0, "failed: RDCU_E_BUSY, nothing written");
    Hc->Failed = 0;
    Hc->Sleeping = USB_SLEEP_KEPT;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_E_BUSY && PciAt == 0, "sleeping: RDCU_E_BUSY, nothing written");
    Hc->Sleeping = 0;
    Hc->Removed = 1;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_E_GONE && PciAt == 0, "removed: RDCU_E_GONE, nothing written");
    Hc->Removed = 0;
    CHECK(U.Intr == 0 && !Hc->Irq.Live && Writes == 0, "still masked");

    Case = "the switch refused: all ones inside the section";
    ClearCounts();
    FhBeforeIrqSync = DeadAtSync;
    r = RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE);
    FhBeforeIrqSync = NULL;
    p = PciAt;
    CHECK(r == RDCU_E_FAILED && !Hc->Irq.Live && !UHCP(Hc)->UseIrq, "refused, not live");
    CHECK(U.Intr == 0 && p >= 1, "no register enabled");
    U.Dead = 0;
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    End();

    Up("the switch against a poll that fails the controller", RDCU_IRQ_LINE);
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK, "switched off first");
    ClearCounts();
    FhCtlUnlockHook = FailAtUnlock;
    r = RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE);
    FhCtlUnlockHook = (FH_UNLOCK_HOOK)0;
    CHECK(r != RDCU_OK && Hc->Failed, "refused, failed");
    CHECK(U.Intr == 0 && !Hc->Irq.Live && !UHCP(Hc)->UseIrq, "no enable written, not live");
    CHECK(PciWord(0xC0) == 0x8F00, "PIRQ off");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    End();

    Up("the switch against a poll that fails the controller with a process error", RDCU_IRQ_LINE);
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK, "switched off first");
    ClearCounts();
    FhCtlUnlockHook = HcpeAtUnlock;
    r = RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE);
    FhCtlUnlockHook = (FH_UNLOCK_HOOK)0;
    CHECK(r != RDCU_OK && Hc->Failed && Count("process error") == 1, "refused, failed, logged");
    CHECK(U.Intr == 0 && !Hc->Irq.Live && PciWord(0xC0) == 0x8F00, "unwound: no enable, PIRQ off");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    End();

    Up("the switch against a poll that marks the controller removed", RDCU_IRQ_LINE);
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK, "switched off first");
    ClearCounts();
    FhCtlUnlockHook = GoneAtUnlock;
    r = RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE);
    FhCtlUnlockHook = (FH_UNLOCK_HOOK)0;
    w = Writes;
    CHECK(r == RDCU_E_GONE && Hc->Removed && !Hc->Irq.Live, "RDCU_E_GONE");
    CHECK(PciAt == 0 && PciWord(0xC0) == 0x8F00 && w == 0, "nothing written to a function that may have left");
    U.Dead = 0;
    (void)DoStop(RDCU_FALSE);
    CloseRelease();
    RdcuCtlDestroy(Ctl);
    End();
}

/* Work context, in the fake's PCI write of PIRQ off, before the section:
   a fatal cause raised there, the line already dead; another processor's
   poll there that marks the controller removed, or fails it */
static void FatalAtPirqOff(RDCU_HOST *HostArg, RDCU_U32 Offset, RDCU_U32 Length)
{
    (void)HostArg;
    (void)Length;
    if (Offset == 0xC0 && PciWord(0xC0) == 0x8F00) {
        PciHookNext = NULL;
        U.Sts |= STS_HSE;
        Dispatch(0);
    }
}

static void GoneAtPirqOff(RDCU_HOST *HostArg, RDCU_U32 Offset, RDCU_U32 Length)
{
    (void)HostArg;
    (void)Length;
    if (Offset == 0xC0 && PciWord(0xC0) == 0x8F00) {
        PciHookNext = NULL;
        U.Dead = 1;
        Deferred();
    }
}

static void FailAtPirqOff(RDCU_HOST *HostArg, RDCU_U32 Offset, RDCU_U32 Length)
{
    (void)HostArg;
    (void)Length;
    if (Offset == 0xC0 && PciWord(0xC0) == 0x8F00) {
        PciHookNext = NULL;
        U.Sts |= STS_HSE;
        Deferred();
    }
}

/* the switch off (record 0109): PIRQ off first, then USBINTR 0 inside the
   section with the lock held; a fatal cause raised between the PCI write
   and the section reaches no handler, the line dead, and is the poll's;
   the causes still set acknowledged by the poll after; against a poll
   there that marks the controller removed or fails it; and of a
   controller not live */
static void SwitchOff(void)
{
    int at = -1, pirq;
    ULONG p;
    RDCU_STATUS r;

    Up("the switch off", RDCU_IRQ_LINE);
    U.Sts = STS_USBINT | STS_ERR;
    U.LogCount = 0;
    PciHookNext = FatalAtPirqOff;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK, "RDCU_OK");
    PciHookNext = NULL;
    pirq = Find(0, 'P', 0xC0, 0x8F00);
    CHECK(pirq == 0 && Logged(UR_USBINTR, 0, &at) >= 1 && at >= 0 && U.LogSync[at] && U.LogLegsup[at] == 0x8F00,
          "PIRQ off first, then USBINTR 0 inside the section, the lock held");
    CHECK(U.Intr == 0 && PciWord(0xC0) == 0x8F00 && !Hc->Irq.Live && !UHCP(Hc)->UseIrq && Hc->Irq.Fallback == 0,
          "USBINTR 0, LEGSUP 8F00h, not live, no fall-back recorded");
    CHECK(Claims == 0 && Acked[3] == 0 && (U.Sts & STS_HSE), "a fatal cause raised after the PCI write reaches no handler");
    Deferred();
    CHECK(Acked[0] == 1 && Acked[1] == 1 && Acked[3] == 1, "the poll acknowledges each cause once");
    CHECK(Hc->Failed && Count("host system error") == 1, "and fails the controller, logged");
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && PciAt == 1, "again on a failed controller: nothing written");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    End();

    Up("the switch off against a poll that marks the controller removed", RDCU_IRQ_LINE);
    PciHookNext = GoneAtPirqOff;
    r = RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE);
    PciHookNext = NULL;
    CHECK(r == RDCU_E_GONE && Hc->Removed, "RDCU_E_GONE");
    CHECK(!Hc->Irq.Live, "not live");
    CHECK(PciAt == 1, "no PCI write after the poll: nothing written to a function that may have left");
    U.Dead = 0;
    (void)DoStop(RDCU_FALSE);
    CloseRelease();
    RdcuCtlDestroy(Ctl);
    End();

    Up("the switch off against a poll that fails the controller", RDCU_IRQ_LINE);
    PciHookNext = FailAtPirqOff;
    r = RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE);
    PciHookNext = NULL;
    CHECK(r == RDCU_OK && Hc->Failed && PciWord(0xC0) == 0x8F00 && !Hc->Irq.Live && U.Intr == 0,
          "RDCU_OK, failed, PIRQ and USBINTR off");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    End();

    Up("the watchdog's move against a poll that marks the controller removed", RDCU_IRQ_LINE);
    WatchLook(0);
    Hc->IrqClaims = 20001;
    PciHookNext = GoneAtPirqOff;
    WatchLook(100);
    PciHookNext = NULL;
    CHECK(Hc->Removed && !Hc->Irq.Live && PciAt == 1, "removed, not live, nothing written after the PCI write");
    CHECK(Count("interrupts claimed") == 0, "no move logged");
    U.Dead = 0;
    (void)DoStop(RDCU_FALSE);
    CloseRelease();
    RdcuCtlDestroy(Ctl);
    End();

    Up("the switch off of a controller not live", RDCU_IRQ_NONE);
    p = PciAt;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && Writes == 0 && PciAt == p, "RDCU_OK, nothing written");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    End();
}

/* each start masked again before its own switch: the stop clears the live
   mode, a polled start after it enables nothing, a start on the line
   makes it live again */
static void Restart(void)
{
    Up("each start masked again", RDCU_IRQ_LINE);
    CHECK(Hc->Irq.Live, "live");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE && !Hc->Irq.Live, "the stop: not live");
    CloseRelease();
    FillStart(RDCU_IRQ_NONE);
    CHECK(DoStart() == RDCU_OK, "started again, polled");
    CHECK(U.Intr == 0 && PciWord(0xC0) == 0x8F00 && !Hc->Irq.Live && !UHCP(Hc)->UseIrq, "masked, not live");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CloseRelease();
    FillStart(RDCU_IRQ_LINE);
    CHECK(DoStart() == RDCU_OK && Hc->Irq.Live && U.Intr == 0x000F, "started again on the line: live");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    End();
}

/* ---- The watchdog (design record 0052, section 7) ---------------------- */

/* the line not delivered: the move logged once, never undone by the
   watchdog, undone by the host's switch on */
static void Unrouted(void)
{
    Up("not delivered: the move and after", RDCU_IRQ_LINE);
    WatchLook(0);
    WatchPending();
    WatchLook(99);
    CHECK(Hc->Irq.Stale == 0 && Hc->Irq.LookMs == 0, "a look sooner than 100 ms changes nothing");
    WatchLook(100);
    WatchLook(200);
    WatchLook(300);
    CHECK(!Hc->Irq.Live && Hc->Irq.Fallback == USB_IRQ_UNROUTED && !UHCP(Hc)->UseIrq, "moved: not live, the fall-back recorded");
    CHECK(U.Intr == 0 && PciWord(0xC0) == 0x8F00, "its enables and PIRQ off");
    CHECK(Count("interrupts do not arrive, polling") == 1, "logged once");
    Deferred();
    CHECK(!WatchPendingSet(), "the poll acknowledged the cause");
    WatchPending();
    WatchLook(1000);
    WatchLook(2000);
    CHECK(!Hc->Irq.Live && U.Intr == 0 && Count("interrupts do not arrive") == 1, "the watchdog never switches it on again");
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_OK && Hc->Irq.Live && U.Intr == 0x000F && Hc->Irq.Fallback == 0,
          "the host's switch on does, the fall-back cleared");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    End();
}

/* a run of stale looks cleared by a claim, by nothing pending, and by a
   sleep, after which the first look is afresh */
static void RunCleared(void)
{
    Up("not delivered: a claim between the looks clears the run", RDCU_IRQ_LINE);
    WatchLook(0);
    WatchPending();
    WatchLook(100);
    WatchLook(200);
    CHECK(Hc->Irq.Stale == 2, "two stale looks");
    Hc->IrqClaims++;
    WatchLook(300);
    CHECK(Hc->Irq.Stale == 0 && Hc->Irq.Live, "a claim: the run cleared");
    WatchLook(400);
    WatchLook(500);
    CHECK(Hc->Irq.Stale == 2 && Hc->Irq.Live, "two more");
    U.Sts = 0;
    WatchLook(600);
    CHECK(Hc->Irq.Stale == 0 && Hc->Irq.Live, "nothing pending: the run cleared");
    WatchPending();
    WatchLook(700);
    CHECK(Hc->Irq.Stale == 1, "stale once");
    Hc->Sleeping = USB_SLEEP_KEPT;
    FhSetClock(800);
    CHECK(UsbIrqWatch(Hc, Hc->IrqClaims) == 0 && !Hc->Irq.Looked && Hc->Irq.Stale == 0 && Hc->Irq.Live,
          "sleeping: passed over, the counts cleared");
    Hc->Sleeping = 0;
    WatchLook(900);
    CHECK(Hc->Irq.Looked && Hc->Irq.Stale == 0 && Hc->Irq.LookMs == 900, "after it: a first look afresh");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    End();
}

/* the storm's comparison at its boundaries: strictly more than 200 * T,
   exactly in 32 bits, the count wrapping */
static int StormAt(RDCU_U32 From, RDCU_U32 D, RDCU_U32 T, const char *Name)
{
    int moved;

    Up(Name, RDCU_IRQ_LINE);
    Hc->IrqClaims = From;
    WatchLook(1000);
    Hc->IrqClaims = (From + D) & 0xFFFFFFFFUL;
    WatchLook(1000 + T);
    moved = !Hc->Irq.Live && Hc->Irq.Fallback == USB_IRQ_STORM;
    if (moved) {
        CHECK(U.Intr == 0 && PciWord(0xC0) == 0x8F00 && Host.DeliveryPolled == 1, "moved: masked, the host told");
    } else {
        CHECK(Hc->Irq.Live && Host.DeliveryPolled == 0, "live");
    }
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    End();
    return moved;
}

static void Storms(void)
{
    int logged;

    CHECK(!StormAt(5, 19999, 100, "a storm: 19,999 claims in 100 ms"), "not a storm");
    CHECK(!StormAt(5, 20000, 100, "a storm: 20,000 claims in 100 ms"), "not a storm");
    UsbLogTap = NULL;
    CHECK(StormAt(5, 20001, 100, "a storm: 20,001 claims in 100 ms"), "a storm");
    logged = Count("20001 interrupts claimed in 100 ms, polling");
    CHECK(logged == 1, "logged with the count and the milliseconds");
    CHECK(StormAt(0xFFFFFFF0UL, 20001, 100, "a storm: 20,001 claims in 100 ms, the count wrapping"), "a storm");
    CHECK(!StormAt(0xFFFFFFF0UL, 20000, 100, "a storm: 20,000 claims in 100 ms, the count wrapping"), "not a storm");
    CHECK(StormAt(0, 0xFFFFFFFFUL, 21474836UL, "a storm: 2^32 - 1 claims in 21,474,836 ms"), "a storm");
    CHECK(!StormAt(0, 4294967200UL, 21474836UL, "a storm: 4,294,967,200 claims in 21,474,836 ms"), "not a storm");
    CHECK(!StormAt(0, 0xFFFFFFFFUL, 21474837UL, "a storm: 2^32 - 1 claims in 21,474,837 ms"), "not a storm");
}

/* ---- The take-over and the hand-back (test_bios_uhci.c) ---------------- */

#define FW_BASE     0x00090000UL

/* the firmware's state at boot: LEGSUP's R/W bits Enables with a trap
   status latched, its schedule running at FW_BASE, port 1 connected and
   enabled; the Command register as discovery leaves it */
static void Firmware(const char *Name, USHORT Enables)
{
    New(Name, RDCU_IRQ_NONE);
    PciSet(0xC0, (USHORT)(Enables | 0x0100));
    PciSet(4, 0x0005);
    Start.PciCommand = 0x0001;
    U.Frbase = FW_BASE;
    U.Frnum = 0x123;
    U.Sof = 64;
    U.Cmd = CMD_RS | CMD_MAXP;
    U.Halted = 0;
    U.Plugged = 1;
    U.Port[0] = PORT_CCS | PORT_PED;
    FwBase = FW_BASE;
    FwValid = 1;
}

/* the controller stopped and released, its hand-back owed */
static void StopRelease(void)
{
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CloseRelease();
    CHECK(UHCP(Hc) == NULL && !Hc->DmaKept, "released");
}

/* no write of FLBASEADD, FRNUM, SOFMOD or USBINTR, and no USBCMD write
   with Run/Stop, from event From on */
static int NoSchedule(int From)
{
    int i;

    for (i = From; i < NEv; i++) {
        if (Ev[i].What != 'I') {
            continue;
        }
        if (Ev[i].Off == UR_FRBASE || Ev[i].Off == UR_FRNUM || Ev[i].Off == UR_SOFMOD || Ev[i].Off == UR_USBINTR) {
            return 0;
        }
        if (Ev[i].Off == UR_USBCMD && (Ev[i].Val & CMD_RS)) {
            return 0;
        }
    }
    return 1;
}

static void Lifecycle(void)
{
    int from, rst, p1, p2, pc, l1, l2;
    RDCU_U32 t, outcome;
    RDCU_STATUS r;
    unsigned sleeps;

    Firmware("the lifecycle: the take-over", 0x201F);
    CHECK(DoStart() == RDCU_OK, "started");
    l1 = Find(0, 'P', 0xC0, 0x8F00);
    CHECK(TakeOvers == 1 && l1 >= 0, "LEGSUP written 8F00h");
    CHECK(l1 >= 0 && Find(0, 'I', UR_USBCMD, 0) > l1, "before any write of the controller's registers");
    CHECK(BiosAtTakeOver.Owed && BiosAtTakeOver.Saved && BiosAtTakeOver.Acquired && BiosAtTakeOver.Noted,
          "noted before the first write of LEGSUP");
    CHECK(BiosAtTakeOver.Legsup == 0x211F, "LEGSUP as first found");
    CHECK(Hc->Bios.Legsup == 0x211F && Hc->Bios.Saved && Hc->Bios.Owed && Hc->Bios.Acquired, "kept");

    Case = "the global reset";
    {
        int g = Find(0, 'I', UR_USBCMD, CMD_GRESET);
        int g0 = (g >= 0) ? Find(g + 1, 'I', UR_USBCMD, 0) : -1;
        int h = Find(0, 'I', UR_USBCMD, CMD_HCRESET);
        int halt = Find(0, 'I', UR_USBCMD, 0);
        int bm = -1;
        int i;

        for (i = 0; i < NEv; i++) {
            if (Ev[i].What == 'P' && Ev[i].Off == 4 && !(Ev[i].Val & 4)) {
                bm = i;
                break;
            }
        }
        CHECK(g >= 0 && g0 > g && h > g0, "GRESET set, cleared, then HCRESET");
        CHECK(g >= 0 && g0 > 0 && Ev[g0].Ms - Ev[g].Ms >= 10, "at least 10 ms apart");
        CHECK(halt >= 0 && halt < g && bm >= 0 && bm < g, "after the halt and bus mastering off");
    }
    CHECK(!PointedAtFw, "never pointed at the firmware's schedule");

    Case = "the lifecycle: a restart that finds the marks clear";
    StopRelease();
    CHECK(UHCP(Hc) == NULL, "released");
    CHECK((PciWord(0xC0) & 0x001F) == 0, "the take-over left the enables clear");
    CHECK(DoStart() == RDCU_OK, "started again");
    CHECK(!Hc->Bios.Acquired && Hc->Bios.Owed, "Acquired clear, Owed kept");
    CHECK(Hc->Bios.Saved && Hc->Bios.Legsup == 0x211F, "Saved and Legsup kept");
    StopRelease();

    Case = "the lifecycle: a restart refused before its take-over";
    Start.Size = sizeof(RDCU_START) - 4;
    ClearCounts();
    CHECK(DoStart() == RDCU_E_PARAM, "refused");
    Start.Size = sizeof(RDCU_START);
    CHECK(NEv == 0 && Hc->Bios.Owed && !Hc->Bios.Returned, "nothing written, Owed kept");

    Case = "the lifecycle: the hand-back";
    PciSet(4, 0x0005);                      /* bus mastering left on */
    from = NEv;
    t = RdcuSvcClockMs();
    sleeps = (unsigned)Host.Sleeps;
    outcome = 0;
    r = RdcuCtlBiosReturn(Ctl, &outcome);
    CHECK(r == RDCU_OK && outcome == RDCU_BIOS_NO_PROTOCOL, "RDCU_OK, RDCU_BIOS_NO_PROTOCOL");
    CHECK(!Hc->Bios.Owed && Hc->Bios.Returned, "Owed cleared, Returned set");
    rst = Find(from, 'I', UR_USBCMD, CMD_HCRESET);
    p1 = Find(from, 'I', UR_PORTSC(1), 0x000A);
    p2 = Find(from, 'I', UR_PORTSC(2), 0x000A);
    pc = Find(from, 'P', 4, 0x0001);
    l1 = Find(from, 'P', 0xC0, 0x8F00);
    l2 = Find(from, 'P', 0xC0, 0x2000);
    CHECK(rst == from, "HCRESET first");
    CHECK(p1 > rst && p2 > rst, "then each port written 000Ah");
    CHECK(pc > p1 && pc > p2, "then the Command register put back as discovery found it");
    CHECK(l1 > pc && l2 == l1 + 1 && l2 == NEv - 1, "then LEGSUP 8F00h and 2000h, the last writes");
    CHECK(PciWord(0xC0) == 0x2000, "LEGSUP: USBPIRQDEN alone");
    CHECK((U.Port[0] & PORT_PED) == 0, "the port disabled");
    CHECK(NoSchedule(from), "no schedule register or Run/Stop written by the hand-back");
    CHECK(!PointedAtFw, "never pointed at the firmware's invalidated schedule");
    CHECK(RdcuSvcClockMs() == t && (unsigned)Host.Sleeps == sleeps, "no sleep");

    Case = "the lifecycle: a second hand-back";
    from = NEv;
    r = RdcuCtlBiosReturn(Ctl, &outcome);
    CHECK(r == RDCU_OK && outcome == RDCU_BIOS_NOT_ACQUIRED && NEv == from, "nothing owed: nothing written");

    Case = "the lifecycle: a further start that takes nothing";
    CHECK(DoStart() == RDCU_OK, "started");
    CHECK(!Hc->Bios.Acquired && !Hc->Bios.Owed && !Hc->Bios.Returned && Hc->Bios.Outcome == 0,
          "nothing taken; Returned and Outcome cleared");
    StopRelease();
    from = NEv;
    r = RdcuCtlBiosReturn(Ctl, &outcome);
    CHECK(r == RDCU_OK && outcome == RDCU_BIOS_NOT_ACQUIRED && NEv == from, "RDCU_BIOS_NOT_ACQUIRED, nothing written");
    CHECK(!PointedAtFw, "never pointed at the firmware's schedule");
    RdcuCtlDestroy(Ctl);
    End();
}

static void ResetFails(void)
{
    int from, sleeps;
    RDCU_U32 outcome = 0;
    RDCU_STATUS r;

    Firmware("HCRESET that never clears", 0x201F);
    CHECK(DoStart() == RDCU_OK, "started");
    StopRelease();
    U.ResetStuck = 1;
    PciSet(4, 0x0005);
    from = NEv;
    sleeps = Host.Sleeps;
    r = RdcuCtlBiosReturn(Ctl, &outcome);
    CHECK(Host.Sleeps == sleeps, "no sleep: the reset's wait is counted in stalls");
    CHECK(r == RDCU_E_TIMEOUT && outcome == RDCU_BIOS_RESET_FAILED, "RDCU_E_TIMEOUT, RDCU_BIOS_RESET_FAILED");
    CHECK(Hc->Bios.Owed && !Hc->Bios.Returned, "Owed kept, Returned clear");
    CHECK(FindAt(from, 'P', 0xC0) < 0 && (PciWord(0xC0) & 0x1F) == 0, "LEGSUP untouched: no write of it");
    CHECK(!(PciWord(4) & 4) && Find(from, 'P', 4, 0x0001) >= 0, "bus mastering off");
    CHECK(FindAt(from, 'I', UR_PORTSC(1)) < 0 && FindAt(from, 'I', UR_PORTSC(2)) < 0, "neither port written");

    Case = "HCRESET that never clears: a second call";
    U.ResetStuck = 0;
    U.Cmd = 0;
    from = NEv;
    r = RdcuCtlBiosReturn(Ctl, &outcome);
    CHECK(r == RDCU_OK && outcome == RDCU_BIOS_NO_PROTOCOL, "relinquished");
    CHECK(Find(from, 'I', UR_USBCMD, CMD_HCRESET) == from, "tried again from the reset");
    CHECK(Find(from, 'P', 4, 0x0001) < 0, "the Command register already as discovery found it: not written");
    RdcuCtlDestroy(Ctl);
    End();

    Firmware("HCRESET that never clears, the Command register all ones", 0x201F);
    CHECK(DoStart() == RDCU_OK, "started");
    StopRelease();
    U.ResetStuck = 1;
    PciSet(4, 0xFFFF);
    from = NEv;
    r = RdcuCtlBiosReturn(Ctl, &outcome);
    CHECK(r == RDCU_E_REFUSED && outcome == RDCU_BIOS_REFUSED, "refused, not a reset that timed out");
    CHECK(NEv == from + 1 && Ev[from].Off == UR_USBCMD && Ev[from].Val == CMD_HCRESET, "nothing written after the reset");
    CHECK(Hc->Bios.Owed && !Hc->Bios.Returned, "still owed");
    U.ResetStuck = 0;
    RdcuCtlDestroy(Ctl);
    End();
}

static void NeverOwned(void)
{
    int from;
    RDCU_U32 outcome = 0;
    RDCU_STATUS r;

    Firmware("LEGSUP enables never set", 0x2000);
    CHECK(DoStart() == RDCU_OK, "started");
    CHECK(Hc->Bios.Noted && !Hc->Bios.Saved && !Hc->Bios.Acquired && !Hc->Bios.Owed, "nothing taken");
    CHECK(Hc->Bios.Legsup == 0x2100, "LEGSUP as first found");
    StopRelease();
    from = NEv;
    r = RdcuCtlBiosReturn(Ctl, &outcome);
    CHECK(r == RDCU_OK && outcome == RDCU_BIOS_NOT_ACQUIRED, "RDCU_BIOS_NOT_ACQUIRED");
    CHECK(NEv == from, "nothing written");

    Case = "a later start finds the firmware's enables";
    PciSet(0xC0, 0x0010);
    CHECK(DoStart() == RDCU_OK, "started");
    CHECK(!Hc->Bios.Saved && Hc->Bios.Legsup == 0x2100 && Hc->Bios.Acquired && Hc->Bios.Owed, "Saved kept clear, owed");
    StopRelease();
    r = RdcuCtlBiosReturn(Ctl, &outcome);
    CHECK(r == RDCU_OK && PciWord(0xC0) == 0x2000, "relinquished, USBPIRQDEN as first found");
    RdcuCtlDestroy(Ctl);
    End();
}

static int GoneAtReset;

/* USBCMD reading all ones once the reset is written: the function left in
   the reset's wait */
static RDCU_U32 GoneIn(RDCU_U32 port, int width)
{
    if (GoneAtReset && port == IO + UR_USBCMD && Find(GoneAtReset - 1, 'I', UR_USBCMD, CMD_HCRESET) >= 0) {
        Reads++;
        return 0xFFFF;
    }
    return CIn(port, width);
}

static void Gone(void)
{
    int from;
    RDCU_U32 outcome = 0;
    RDCU_STATUS r;

    Firmware("all ones at the hand-back", 0x201F);
    CHECK(DoStart() == RDCU_OK, "started");
    StopRelease();
    U.Dead = 1;
    from = NEv;
    r = RdcuCtlBiosReturn(Ctl, &outcome);
    CHECK(r == RDCU_E_REFUSED && outcome == RDCU_BIOS_REFUSED, "refused");
    CHECK(NEv == from && Hc->Bios.Owed, "nothing written, still owed");
    U.Dead = 0;
    RdcuCtlDestroy(Ctl);
    End();

    Firmware("all ones from the Command register alone", 0x201F);
    CHECK(DoStart() == RDCU_OK, "started");
    StopRelease();
    PciSet(4, 0xFFFF);
    from = NEv;
    r = RdcuCtlBiosReturn(Ctl, &outcome);
    CHECK(r == RDCU_E_REFUSED && outcome == RDCU_BIOS_REFUSED, "refused");
    CHECK(Find(from, 'P', 0xC0, 0x8F00) < 0 && Find(from, 'P', 4, 0x0001) < 0, "no LEGSUP, no Command register written");
    CHECK(Hc->Bios.Owed && !Hc->Bios.Returned, "still owed, Returned clear");
    RdcuCtlDestroy(Ctl);
    End();

    Firmware("all ones in the reset's wait", 0x201F);
    CHECK(DoStart() == RDCU_OK, "started");
    StopRelease();
    from = NEv;
    GoneAtReset = from + 1;
    FhIoIn = GoneIn;
    r = RdcuCtlBiosReturn(Ctl, &outcome);
    FhIoIn = CIn;
    GoneAtReset = 0;
    CHECK(r == RDCU_E_REFUSED && outcome == RDCU_BIOS_REFUSED, "refused, not a reset that timed out");
    CHECK(NEv == from + 1 && Ev[from].Off == UR_USBCMD && Ev[from].Val == CMD_HCRESET,
          "nothing written after the reset: no bus mastering, no port, no LEGSUP");
    CHECK(Hc->Bios.Owed && !Hc->Bios.Returned, "still owed");
    RdcuCtlDestroy(Ctl);
    End();
}

int main(void)
{
    NotOurs();
    PolledFatal(STS_HSE, "a host system error, polled", "host system error (status 0008); controller failed");
    PolledFatal(STS_HCPE, "a host controller process error, polled", "process error (status 0010); controller failed");
    Cause(STS_USBINT, "USB interrupt alone, on the line");
    Cause(STS_ERR, "USB error interrupt alone, on the line");
    Cause(STS_RD, "resume detect alone, on the line");
    Cause(STS_HSE, "host system error alone, on the line");
    Cause(STS_HCPE, "host controller process error alone, on the line");
    Cause(STS_USBINT | STS_ERR | STS_RD | STS_HSE | STS_HCPE, "every cause together, on the line");
    FatalLogged();
    AllOnes(RDCU_IRQ_LINE);
    AllOnes(RDCU_IRQ_NONE);
    Comeback(RDCU_IRQ_LINE);
    Comeback(RDCU_IRQ_NONE);
    FailCase(RDCU_IRQ_LINE, 0);
    FailCase(RDCU_IRQ_NONE, 0);
    FailCase(RDCU_IRQ_LINE, 1);
    FailCase(RDCU_IRQ_NONE, 1);
    FailCase(RDCU_IRQ_LINE, 2);
    FailCase(RDCU_IRQ_NONE, 2);
    BusMasterOrder();
    RemovedStop(0);
    RemovedStop(1);
    RemovedStop(2);
    KeptThenHalted();
    AllOnesAtStop();
    AllOnesAtRelease();
    IocBits(RDCU_IRQ_LINE);
    IocBits(RDCU_IRQ_NONE);
    SwitchOn();
    Refusals();
    SwitchOff();
    Restart();
    Unrouted();
    RunCleared();
    Storms();
    Lifecycle();
    ResetFails();
    NeverOwned();
    Gone();
    if (Fails == 0) {
        printf("test_uhci_ctirq: all %d checks passed\n", Checks);
        return 0;
    }
    printf("test_uhci_ctirq: %d of %d checks failed\n", Fails, Checks);
    return 1;
}
