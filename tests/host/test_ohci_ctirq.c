/*
 * test_ohci_ctirq.c - the OHCI core's take-over from the firmware, its
 * interrupt path, its answer to a controller that reads all ones or
 * fails, its stop and release when the halt is not proven, and its
 * hand-back to the firmware, on the fake host of the contract
 * (src/ohci/hcohci.c built with RDCU_ON_CONTRACT, through its table
 * RdcuCoreOhci and the front). These are the cases of the interim seam's
 * suites test_ohci_handover.c, test_irq_ohci.c, test_gone_ohci.c and
 * test_bios_ohci.c (its OHCI firmware model) that the contract suites do
 * not cover (design record 0056, section 13.4; release 2's task 2.3-2),
 * each written against the contract's entries: RdcuCtlStart for the
 * take-over, RdcuCtlInterrupt for the handler, RdcuCtlDeferred for the
 * poll, RdcuCtlWork for the worker, RdcuCtlDelivery for the interrupt
 * switch, RdcuCtlStop, RdcuCtlHalt, RdcuCtlRelease and RdcuCtlBiosReturn.
 * docs/testing/seam-cases-ohci.md lists the old cases and where each is
 * now.
 *
 * As test_x98_ohci.c does with test_ohci_ctm.c, it includes test_ohci_ct.c
 * for its register model (HcControl, HcCommandStatus, HcInterruptStatus
 * and the coupled HcInterruptEnable and HcInterruptDisable, OHCI 1.0a,
 * sections 7.1.2 to 7.1.5), its runner and its helpers, and runs only the
 * cases below. Its own wrappers of the model's register hooks count the
 * writes the handler makes and each HcInterruptStatus bit a write
 * acknowledges, and note the PCI Command register's bus mastering at the
 * writes of USBRESET, HostControllerReset and USBOPERATIONAL. The host
 * bus's interrupt line is asserted while MasterInterruptEnable is set and
 * a bit of HcInterruptStatus 6:0 is set with its enable (sections 6.5
 * and 7.1.5).
 *
 * The firmware's cases (the take-over and the hand-back) replace that
 * model by one of the controller and of an SMM driver, written from
 * OpenHCI 1.0a, sections 5.1.1.3, 6.5 and 7.1 and design record 0043,
 * section 10: HcControl with its functional state, list enables and
 * InterruptRouting; HcCommandStatus, whose OwnershipChangeRequest sets
 * OwnershipChange and whose HostControllerReset completes at once;
 * HcInterruptStatus written one to clear; the one enable register set by
 * HcInterruptEnable and cleared by HcInterruptDisable; HcHCCA, the list
 * heads, the frame interval, HcPeriodicStart, HcLSThreshold. After every
 * access it computes the two outputs: the host's interrupt line when
 * InterruptRouting is clear, MasterInterruptEnable set and an enabled
 * status other than OwnershipChange set; the SMI when
 * MasterInterruptEnable is set and an enabled OwnershipChange is set, or
 * InterruptRouting is set and any enabled status is set. Optionally an
 * event (root hub status change, start of frame, writeback done) is
 * latched at every write. The SMM driver, on the SMI of an ownership
 * change, releases a controller it owns a stated number of accesses later
 * (section 5.1.1.3.3: its masks cleared, its lists stopped, routing
 * cleared), or takes back one it does not own on the re-entry request a
 * stated number of reads of HcControl later, or never (5.1.1.3.6):
 * InterruptRouting set and its own set-up written (HcControl operational
 * with its lists, its interrupt enables, its HCCA, and the Command
 * register's decoding and bus mastering). Every register write and every
 * write of configuration space is logged in order. The host's line is
 * counted from the core's first write: a line the firmware left asserted
 * before it is no act of the core's.
 *
 * Built with RDCU_ON_CONTRACT (scripts/test-usb.ps1).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#undef main
#define main ohci_ctirq_unused_main
#include "test_ohci_ct.c"
#undef main
#ifdef RDCU_TEST_WRAPPED
#define main RdcuTestMain
#endif

/* this suite's checks name their case in brackets, so that an altered
   copy's judge reads the whole case name (tests/test-ohci-seam-mutations.py);
   test_ohci_ct.c's own helpers keep their form */
#undef CHECK
#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL [%s] %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The write log ----------------------------------------------------- */

/* 'W' a register write (Off its offset), 'P' a write of configuration
   space (Off its offset, Val the Command word after it) */
typedef struct {
    char        What;
    RDCU_U32    Off;
    RDCU_U32    Val;
    RDCU_U32    Seq;
} EV;
static EV Ev[512];
static int NEv;
static RDCU_U32 Seq;            /* register accesses and PCI writes so far */

static void EvAdd(char What, RDCU_U32 Off, RDCU_U32 Val)
{
    if (NEv < (int)(sizeof(Ev) / sizeof(Ev[0]))) {
        Ev[NEv].What = What;
        Ev[NEv].Off = Off;
        Ev[NEv].Val = Val;
        Ev[NEv].Seq = Seq;
        NEv++;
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

static int WritesTo(int From, RDCU_U32 Off)
{
    int i, n = 0;

    for (i = From; i < NEv; i++) {
        if (Ev[i].What == 'W' && Ev[i].Off == Off) {
            n++;
        }
    }
    return n;
}

/* Work context, in the fake's PCI write */
static void PciSeen(RDCU_HOST *HostArg, RDCU_U32 Offset, RDCU_U32 Length)
{
    (void)HostArg;
    (void)Length;
    Seq++;
    EvAdd('P', Offset & ~1UL, (RDCU_U32)PciCommand());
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

/* ---- Counting wrappers of test_ohci_ct.c's model ------------------------ */

static ULONG IsrWrites;
static ULONG Acked[7];
static int BmeAtUsbReset, BmeAtHcr, BmeAtOper;  /* bus mastering then; -1 none */

/* Any context, as the model */
static RDCU_U32 CRead(volatile void *base, RDCU_U32 offset, int width)
{
    Seq++;
    return ModelRead(base, offset, width);
}

/* Any context, as the model */
static void CWrite(volatile void *base, RDCU_U32 offset, int width, RDCU_U32 value)
{
    ULONG off = (ULONG)((volatile UCHAR *)base - Space) + offset;
    int i;

    Seq++;
    EvAdd('W', off, value);
    if (FhContext() == FH_CTX_INTERRUPT && !FhIrqSyncDepth) {
        IsrWrites++;
    }
    if (!R.Dead && off == OR_INTSTATUS) {
        for (i = 0; i < 7; i++) {
            if ((value & R.Status) & (1UL << i)) {
                Acked[i]++;
            }
        }
    }
    if (!R.Dead && off == OR_CONTROL) {
        if ((value & CTL_HCFS_MASK) == CTL_HCFS_RESET && (R.Control & CTL_HCFS_MASK) != CTL_HCFS_RESET &&
            BmeAtUsbReset < 0) {
            BmeAtUsbReset = (PciCommand() & 4) != 0;
        }
        if ((value & CTL_HCFS_MASK) == CTL_HCFS_OPER && BmeAtOper < 0) {
            BmeAtOper = (PciCommand() & 4) != 0;
        }
    }
    if (!R.Dead && off == OR_CMDSTATUS && (value & CS_HCR) && BmeAtHcr < 0) {
        BmeAtHcr = (PciCommand() & 4) != 0;
    }
    ModelWrite(base, offset, width, value);
}

static void ClearCounts(void)
{
    memset(Acked, 0, sizeof(Acked));
    R.Reads = R.Writes = 0;
    IsrWrites = 0;
    NEv = 0;
}

/* ---- Set-up ------------------------------------------------------------ */

static const UCHAR EpInt[7] = { 7, 5, 0x82, 3, 8, 0, 8 };

static USB_DEV *D;
static USB_PIPE PipeB, PipeI;
static USB_XFER XB, XI, XE;
static int Calls;

static void Called(USB_XFER *X)
{
    (void)X;
    Calls++;
}

/* A fresh fake, model and counters, the controller created; work context */
static void New(const char *Name, RDCU_U32 Irq)
{
    Fresh(Name);
    Start.IrqMode = Irq;
    FhRegRead = CRead;
    FhRegWrite = CWrite;
    FhPciWriteHook = PciSeen;
    UsbLogTap = Tap;
    NLines = 0;
    Seq = 0;
    BmeAtUsbReset = BmeAtHcr = BmeAtOper = -1;
    Calls = 0;
    ClearCounts();
}

static void Up(const char *Name, RDCU_U32 Irq)
{
    New(Name, Irq);
    CHECK(DoStart() == RDCU_OK && Hc->Running && (Irq == RDCU_IRQ_NONE || Hc->Irq.Live), "started");
    ClearCounts();
}

static void End(void)
{
    UsbLogTap = NULL;
    FhPciWriteHook = NULL;
    FhBeforeIrqSync = NULL;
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

static RDCU_BOOL DoStop(RDCU_BOOL Gone)
{
    Run = 0;
    Host.Cancel = Gone ? RDCU_CANCEL_GONE : RDCU_CANCEL_STOPPING;
    FhSetContext(FH_CTX_WORK);
    return RdcuCtlStop(Ctl, Gone);
}

/* the line as the model asserts it */
static int Line(void)
{
    return !R.Dead && (R.Enable & INT_MIE) && (R.Status & R.Enable & 0x7FUL) != 0;
}

/* the handler run while the line is asserted or another device's
   interrupt is pending, as a shared line dispatches it; a storm is 200
   passes */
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

/* a device on root port 1 in the shared layer's first slot, connected and
   enabled, with a bulk IN and an interrupt IN endpoint open, a transfer
   outstanding on each when Both, on the bulk one alone otherwise */
static void Device(int Both)
{
    D = HsDev(Hc, 0);
    D->Hc = Hc;
    D->InUse = 1;
    D->Address = 1;
    D->Ep0.Dev = D;
    D->Speed = USB_SPEED_FULL;
    Hc->RootDev[1] = D;
    R.Reg[OR_RHPORT(1) / 4] = RH_CCS | RH_PES;
    CHECK(UsbOpenPipe(D, &PipeB, EpBulkIn) == USB_OK && UsbOpenPipe(D, &PipeI, EpInt) == USB_OK,
          "a bulk and an interrupt endpoint opened");
    memset(&XB, 0, sizeof(XB));
    XB.Pipe = &PipeB;
    XB.Phys = 0x9000;
    XB.Length = 64;
    XB.DirIn = 1;
    XB.Complete = Called;
    memset(&XI, 0, sizeof(XI));
    XI.Pipe = &PipeI;
    XI.Phys = 0x9100;
    XI.Length = 8;
    XI.DirIn = 1;
    XI.Complete = Called;
    Calls = 0;
    CHECK(UsbSubmit(&XB) == USB_OK && XB.Busy, "a transfer outstanding");
    if (Both) {
        CHECK(UsbSubmit(&XI) == USB_OK && XI.Busy, "a second transfer outstanding");
    }
}

static void ClosePipes(void)
{
    FhSetContext(FH_CTX_WORK);
    if (PipeB.Opened) {
        UsbClosePipe(&PipeB);
    }
    if (PipeI.Opened) {
        UsbClosePipe(&PipeI);
    }
}

/* ---- The handler and the poll (test_irq_ohci.c) ------------------------ */

static void NotOurs(void)
{
    ULONG pend = INT_RHSC | INT_SF | INT_SO;

    Up("another device's interrupt, nothing of ours pending, on the line", RDCU_IRQ_LINE);
    Dispatch(1);
    CHECK(Claims == 0 && R.Writes == 0 && !Storm, "not claimed, nothing written, no storm");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    End();

    Up("events not enabled, on the line", RDCU_IRQ_LINE);
    R.Status = pend;
    CHECK(!Isr() && R.Writes == 0, "not ours, nothing written");
    Dispatch(1);
    CHECK(Claims == 0 && !Storm, "another device's interrupt reaches its handler");
    CHECK(R.Status == pend, "the status left as it was");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    End();

    /* a polled controller's handler claims nothing: no cause is the
       handler's until the switch (OhciInterrupt, IrqCauses) */
    pend = INT_WDH | INT_UE | INT_RHSC | INT_SF;
    Up("the causes left for the poll, polled", RDCU_IRQ_NONE);
    R.Status = pend;
    CHECK(!Isr() && R.Writes == 0 && R.Reads == 0, "not ours, nothing read or written");
    Dispatch(1);
    CHECK(Claims == 0 && !Storm, "another device's interrupt reaches its handler");
    CHECK(R.Status == pend, "the status left for the poll");
    Deferred();
    CHECK(Acked[4] == 1 && Hc->Failed && Count("unrecoverable error; controller failed") == 1,
          "the poll takes the UnrecoverableError, once, and fails the controller");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    End();
}

static void Cause(ULONG Bits, const char *Name)
{
    OHC *o;
    int i;
    int w;

    Up(Name, RDCU_IRQ_LINE);
    o = OHCP(Hc);
    CHECK(R.Enable == (INT_MIE | INT_WDH | INT_UE), "HcInterruptEnable as the switch writes it");
    o->Hcca[33] = 0x12345670UL;
    R.Status = Bits | INT_RHSC | INT_SF;
    CHECK(Line(), "the line asserted");
    CHECK(Isr(), "ours");
    for (i = 0; i < 7; i++) {
        if ((Bits & ~(ULONG)INT_WDH) & (1UL << i)) {
            CHECK(Acked[i] == 1, "each enabled cause acknowledged exactly once");
        } else {
            CHECK(Acked[i] == 0, "no other event acknowledged (WritebackDoneHead is the poll's, record 0024)");
        }
    }
    CHECK(IsrWrites == ((Bits & INT_WDH) ? 2UL : 1UL), "one write, and one masking WritebackDoneHead");
    CHECK(!Line(), "the line deasserted");
    CHECK((R.Status & (INT_RHSC | INT_SF)) == (INT_RHSC | INT_SF), "the events not enabled left");
    if (Bits & INT_WDH) {
        CHECK(o->Hcca[33] == 0x12345670UL, "the HCCA's done head left for the poll");
        CHECK(!(R.Enable & INT_WDH) && (R.Status & INT_WDH), "WritebackDoneHead masked, still set");
        o->Hcca[33] = 0;
    }
    if (Bits & INT_UE) {
        CHECK(o->FatalWord == 1 && !Hc->Failed, "the UnrecoverableError published for the poll, nothing failed");
    }
    w = R.Writes;
    CHECK(!Isr(), "a second call: not ours");
    CHECK(R.Writes == w, "a second call writes nothing");
    if ((Bits & INT_WDH) && !(Bits & INT_UE)) {
        Deferred();
        CHECK(Acked[1] == 1 && !(R.Status & INT_WDH), "acknowledged once, by the poll");
        CHECK((R.Enable & INT_WDH) != 0, "and enabled again");
    }
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    End();
}

static void FatalLogged(void)
{
    Up("an UnrecoverableError taken by the handler, logged by the poll", RDCU_IRQ_LINE);
    R.Status = INT_UE;
    CHECK(Isr(), "ours");
    CHECK(Count("controller failed") == 0, "nothing logged by the handler");
    Deferred();
    CHECK(Count("ohci: unrecoverable error; controller failed") == 1, "logged by the poll");
    Deferred();
    CHECK(Count("controller failed") == 1, "once");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    End();
}

static void AllOnes(RDCU_U32 Irq)
{
    int r, w;

    Up(Irq ? "all ones, on the line" : "all ones, polled", Irq);
    R.Status = INT_WDH;
    R.Dead = 1;
    CHECK(!Isr(), "not ours");
    CHECK(R.Writes == 0, "nothing written by the handler");
    Deferred();
    CHECK(Hc->Removed && Hc->DmaKept, "the poll marks the controller removed and kept in one hold (record 0041, question 202)");
    CHECK(Count("ohci: controller gone (status ffffffff)") == 1, "logged once");
    CHECK(Host.Cancel == RDCU_CANCEL_GONE && Host.DmaKept == 1, "told to the host: the cancel word gone, the memory kept");
    r = R.Reads;
    w = R.Writes;
    Deferred();
    Deferred();
    CHECK(!Isr(), "not ours after");
    CHECK(R.Writes == w && R.Reads == r, "nothing read or written after");
    CHECK(Count("controller gone") == 1 && Count("unrecoverable error") == 0, "nothing more logged");
    CHECK(Hc->Ops->PortStatus(Hc, 1) == 0, "its ports read as empty");
    CHECK(DoStop(RDCU_TRUE) == RDCU_FALSE, "the host's stop, gone: not proven");
    Finish();
    Destroy();
    End();
}

/* all ones once, then the registers answer again with the port connected
   and an event pending: the removal holds; on the contract it is told to
   the host by the cancel word, the work pass stops at it, and the host's
   stop, gone, removes the device and ends its transfer */
static void Comeback(RDCU_U32 Irq)
{
    int r, w;
    ULONG frees;
    int absents, dma;

    Up(Irq ? "all ones once, then the registers back, on the line" :
             "all ones once, then the registers back, polled", Irq);
    Device(0);
    R.Dead = 1;
    Deferred();
    CHECK(Hc->Removed && Hc->DmaKept, "the poll marks the controller removed");
    R.Dead = 0;
    R.Status = INT_WDH | INT_UE;
    ClearCounts();
    absents = Host.Absents;
    CHECK(Hc->Ops->PortStatus(Hc, 1) == 0, "its port reads empty, though connected again");
    CHECK(!Isr(), "the handler: not ours");
    CHECK(UsbSubmit(&XI) == USB_ERR_NODEV && !XI.Busy, "a new submission refused");
    Deferred();
    CHECK(Host.Cancel == RDCU_CANCEL_GONE, "the removal told to the host: the cancel word gone");
    Work();
    CHECK(Hc->RootDev[1] == D && XB.Busy && Calls == 0, "the work pass stops at the word");
    CHECK(!Hc->Failed && Count("controller failed") == 0, "the error read after the removal not taken");
    frees = DmaFrees;
    CHECK(DoStop(RDCU_TRUE) == RDCU_FALSE && Hc->DmaKept && !Hc->Running, "the host's stop, gone: not proven, kept");
    CHECK(Hc->RootDev[1] == NULL && !D->InUse, "the device removed");
    CHECK(Host.Absents == absents, "made by hand, never told present: no absence told");
    CHECK(!XB.Busy && XB.Status != USB_OK, "its outstanding transfer ended, not completed");
    CHECK(DmaFrees == frees, "the detach gives nothing back");
    ClosePipes();
    CHECK(DmaFrees == frees, "nor the client's closes");
    dma = FhDmaLive;
    Finish();
    CHECK(Calls == 1, "called back once");
    CHECK(FhDmaLive == dma && DmaFrees == frees, "the release keeps the memory");
    r = R.Reads;
    w = R.Writes;
    CHECK(r == 0 && w == 0, "no register touched after the removal");
    Destroy();
    End();
}

/* a fatal controller error marks the controller failed: logged once,
   masked, halted (or kept), its transfers ended with USB_ERR_IO, its ports
   empty, new transfers refused, no recovery (record 0018); Stuck 1, the
   host's halt not seen before it, 2, the failure's own halt not seen */
static void FailCase(RDCU_U32 Irq, int Stuck)
{
    static char name[100];
    ULONG frees;
    int dma;

    sprintf(name, "a fatal error, %s%s", Irq ? "on the line" : "polled",
            Stuck == 1 ? ", the host's halt not seen first" : Stuck ? ", the halt not seen at the failure" : "");
    Up(name, Irq);
    Device(1);
    R.HaltNever = Stuck != 0;
    if (Stuck == 1) {
        FhSetContext(FH_CTX_WORK);
        CHECK(RdcuCtlHalt(Ctl) == RDCU_FALSE && Hc->DmaKept, "the host's halt not seen: kept");
        CHECK(Count("ohci: did not halt at the host's request; its memory kept") == 1, "logged once");
        CHECK(Hc->Running, "Running unchanged by the halt");
        CHECK(XB.Busy && XI.Busy, "both transfers still on their pipes");
    }
    R.Status |= INT_UE;
    if (Irq) {
        Dispatch(0);
        CHECK(Claims == 1 && !Storm, "claimed once, no storm");
    }
    Deferred();
    CHECK(Hc->Failed && Count("controller failed") == 1, "failed, logged once");
    CHECK(!(R.Enable & INT_MIE), "its interrupts masked");
    CHECK(Stuck || (R.Control & CTL_HCFS_MASK) == CTL_HCFS_RESET, "stopped");
    CHECK(!XB.Busy && XB.Status == USB_ERR_IO && !XI.Busy && XI.Status == USB_ERR_IO && Calls == 2,
          "both transfers ended with USB_ERR_IO, each callback once");
    if (!Stuck) {
        CHECK(!Hc->DmaKept, "halted: not kept");
    } else {
        CHECK(Hc->DmaKept && Count("ohci: did not stop after the error; its memory kept") == 1,
              "the halt not seen: kept, logged");
    }
    memset(&XE, 0, sizeof(XE));
    XE.Pipe = &PipeB;
    XE.Phys = 0x9000;
    XE.Length = 64;
    XE.DirIn = 1;
    CHECK(UsbSubmit(&XE) == USB_ERR_NODEV && !XE.Busy, "a new transfer refused");
    CHECK(Hc->Ops->PortStatus(Hc, 1) == 0, "its port reads empty, though connected");
    R.Status |= INT_UE;
    Deferred();
    CHECK(Count("controller failed") == 1 && Calls == 2, "a later poll does nothing more");
    Work();
    CHECK(Hc->RootDev[1] == NULL && !D->InUse, "the device removed by the worker");
    frees = DmaFrees;
    ClosePipes();
    if (Stuck) {
        CHECK(DmaFrees == frees, "the halt not seen: nothing given back at the closes");
    } else {
        CHECK(DmaFrees > frees, "halted: the endpoints given back, as before");
    }
    CHECK(DoStop(RDCU_FALSE) == (Stuck ? RDCU_FALSE : RDCU_TRUE) && !Hc->Running, "stopped; proven unless kept");
    dma = FhDmaLive;
    Finish();
    if (Stuck) {
        CHECK(FhDmaLive == dma && DmaFrees == frees, "the release gives nothing back");
    } else {
        CHECK(FhDmaLive == 0, "released, every page back");
    }
    Destroy();
    R.HaltNever = 0;
    End();
}

/* the host's halt made while a bulk endpoint's unlink sleeps between its
   two turns on HcControl (EdUnlink's 2 ms): seen, and the functional
   state still USBRESET after the unlink, the second turn writing nothing
   (record 0018, section 7.2; design record 0056, section 5.7) */
static int HaltInSleep;
static RDCU_BOOL HaltAnswerSeen;

/* Work context, at a millisecond of the core's sleep: another thread's
   halt */
static void HaltHook(RDCU_HOST *HostArg, void *Context)
{
    (void)HostArg;
    (void)Context;
    if (HaltInSleep) {
        HaltInSleep = 0;
        HaltAnswerSeen = RdcuCtlHalt(Ctl);
    }
}

static void HaltDuringUnlink(void)
{
    int w;

    Up("the host's halt while a bulk endpoint's unlink sleeps", RDCU_IRQ_NONE);
    Device(0);
    FhSetContext(FH_CTX_WORK);
    UsbCancelPipe(&PipeB);
    Deferred();
    CHECK((R.Control & CTL_HCFS_MASK) == CTL_HCFS_OPER, "operational");
    Host.WaitHook = HaltHook;
    HaltInSleep = 1;
    HaltAnswerSeen = RDCU_FALSE;
    w = R.ControlWrites;
    FhSetContext(FH_CTX_WORK);
    UsbClosePipe(&PipeB);
    Host.WaitHook = Hook;
    CHECK(HaltInSleep == 0 && HaltAnswerSeen == RDCU_TRUE, "the halt made inside the unlink's sleep and reported seen");
    CHECK((R.Control & CTL_HCFS_MASK) == CTL_HCFS_RESET, "the functional state still USBRESET after the unlink: the stop not undone");
    CHECK(R.ControlWrites == w + 2, "the first turn's write and the halt's; the second turn wrote nothing");
    CHECK(Hc->Running, "Running unchanged");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    ClosePipes();
    Finish();
    Destroy();
    End();
}

/* bus mastering at the start: off once the core owns the controller,
   while it writes USBRESET; on before HostControllerReset, once USBRESET
   reads back; on when it is made operational (record 0018, section 8);
   and a start that fails after its reset turns it off again, the decoding
   left on */
static void BusMasterOrder(void)
{
    New("bus mastering at the start", RDCU_IRQ_NONE);
    R.Control = CTL_HCFS_OPER;                  /* a BIOS driver's schedule running */
    CHECK(DoStart() == RDCU_OK, "started");
    CHECK(BmeAtUsbReset == 1 && BmeAtHcr == 1 && BmeAtOper == 1, "the writes made with bus mastering as found, then on");
    CHECK(Find(0, 'P', 4, 0x0002) >= 0 && Find(0, 'P', 4, 0x0002) < Find(0, 'P', 4, 0x0006),
          "off, then on again");
    CHECK(Find(0, 'P', 4, 0x0006) < Find(0, 'W', OR_CMDSTATUS, CS_HCR), "on before HostControllerReset");
    CHECK(Find(0, 'W', OR_CONTROL, CTL_HCFS_RESET) < Find(0, 'P', 4, 0x0002), "off after the USBRESET that stops the firmware's schedule");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    End();

    New("a start that fails after its reset", RDCU_IRQ_NONE);
    R.HcrStep = 1;
    R.HcrStuck = 1;                             /* HostControllerReset never ends */
    CHECK(DoStart() == RDCU_E_IO, "refused after the reset");
    CHECK(BmeAtHcr == 1 && Count("ohci: reset failed") == 1, "bus mastering on at the reset, the failure logged");
    CHECK(!(PciCommand() & 4) && (PciCommand() & 2), "bus mastering off again, the decoding left on");
    CHECK(!Hc->Running && BmeAtOper == -1, "never made operational");
    Finish();
    Destroy();
    End();
}

/* ---- The interrupt switch (design record 0052; record 0109) ------------ */

static void GoDead(RDCU_HOST *HostArg)
{
    (void)HostArg;
    FhBeforeIrqSync = NULL;
    R.Dead = 1;
}

/* the switch on with a done queue pending: the handler masks
   WritebackDoneHead without acknowledging it and the poll walks the queue
   and acknowledges it; nothing of it is acknowledged by the switch */
static void SwitchDone(void)
{
    Up("the switch on with a done queue pending", RDCU_IRQ_LINE);
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && R.Enable == 0 && !Hc->Irq.Live,
          "moved to polling: every enable clear");
    R.Status = INT_WDH;
    ClearCounts();
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_OK && Hc->Irq.Live, "switched on again");
    CHECK(Acked[1] == 0 && (R.Status & INT_WDH), "the switch acknowledged nothing of the done queue");
    CHECK(R.Enable == (INT_MIE | INT_WDH | INT_UE) && Line(), "the enables set: the line raised at once");
    Dispatch(0);
    CHECK(Claims == 1 && !(R.Enable & INT_WDH) && Acked[1] == 0 && !Line(),
          "the handler masks WritebackDoneHead, unacknowledged");
    Deferred();
    CHECK(Acked[1] == 1 && !(R.Status & INT_WDH) && (R.Enable & INT_WDH),
          "the poll walks the queue, acknowledges it and enables it again");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    End();

    Up("the switch off with a done queue pending", RDCU_IRQ_LINE);
    R.Status = INT_WDH;
    ClearCounts();
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK, "RDCU_OK");
    CHECK(R.Enable == 0 && !Hc->Irq.Live, "MasterInterruptEnable and every cause disabled");
    CHECK(Acked[1] == 0 && (R.Status & INT_WDH), "the queue left for the poll");
    Deferred();
    CHECK(Acked[1] == 1 && !(R.Status & INT_WDH) && R.Enable == 0,
          "the poll walked and acknowledged the queue, enabling nothing");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    End();

    Up("the switch refused: all ones inside the section", RDCU_IRQ_LINE);
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !Hc->Irq.Live, "moved to polling");
    FhBeforeIrqSync = GoDead;
    /* unreadable, not marked gone: RDCU_E_FAILED (rdcuhost.h, RdcuCtlDelivery) */
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_E_FAILED && !Hc->Irq.Live, "RDCU_E_FAILED, not live");
    R.Dead = 0;
    CHECK(R.Enable == 0, "nothing enabled");
    (void)DoStop(RDCU_FALSE);
    Finish();
    Destroy();
    End();

    Up("the switch refused: a polled start", RDCU_IRQ_NONE);
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_E_PARAM && R.Enable == 0 && R.Writes == 0,
          "RDCU_E_PARAM, nothing written");
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    End();
}

/* the pending step: an enabled cause with MasterInterruptEnable, not a
   WritebackDoneHead the handler masked; nothing acknowledged */
static RDCU_U32 PendingLook(void)
{
    OS_IRQL irql = HsLock(Hc);
    RDCU_U32 r = HsIrqSync(Hc, WatchPendingLook, Hc);

    HsUnlock(Hc, irql);
    return r;
}

static void Pending(void)
{
    Up("the pending step", RDCU_IRQ_LINE);
    R.Status = INT_WDH;
    CHECK(PendingLook() == 1 && Acked[1] == 0 && R.Writes == 0, "WritebackDoneHead set and enabled: pending, nothing written");
    Dispatch(0);
    CHECK(PendingLook() == 0, "masked by the handler: not pending");
    R.Status = INT_SF;
    CHECK(PendingLook() == 0, "a cause not enabled: not pending");
    R.Status = INT_UE;
    CHECK(PendingLook() == 1, "UnrecoverableError: pending");
    R.Dead = 1;
    CHECK(PendingLook() == 0, "all ones: not pending");
    R.Dead = 0;
    R.Status = 0;
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    End();
}

/* ---- The stop and release unproven (test_gone_ohci.c) ------------------ */

/* marked removed, stopped: kept at the stop, logged once, no register
   touched, nothing given back by the release or the destroy; with a
   device, its endpoints' descriptors not given back at the detach. ByPoll:
   the poll marked it removed, reading all ones */
static void RemovedStop(int ByPoll)
{
    int dma, mem;
    ULONG frees;

    Up(ByPoll ? "the stop of a controller its poll marked removed, with a device" :
                "the stop of a controller marked removed, with a device", RDCU_IRQ_NONE);
    Device(1);
    if (ByPoll) {
        R.Dead = 1;
        Deferred();
        CHECK(Hc->Removed && Hc->DmaKept, "the poll marks it removed and kept in one hold (record 0041, question 202)");
        R.Dead = 0;
    } else {
        Hc->Removed = 1;
    }
    ClearCounts();
    frees = DmaFrees;
    CHECK(DoStop(RDCU_FALSE) == RDCU_FALSE && !Hc->Running && Hc->DmaKept, "not proven: stopped and marked kept");
    CHECK(Count("ohci: removed at the stop; its memory kept") == 1, "logged once");
    CHECK(Host.DmaKept == 1, "told once");
    CHECK(Hc->RootDev[1] == NULL && !D->InUse, "its device detached");
    CHECK(!XB.Busy && !XI.Busy, "its transfers ended");
    CHECK(DmaFrees == frees, "no descriptor given back at the detach");
    ClosePipes();
    CHECK(DmaFrees == frees, "nor at the client's closes");
    dma = FhDmaLive;
    Finish();
    CHECK(FhDmaLive == dma && DmaFrees == frees, "the release gives nothing back");
    CHECK(R.Reads == 0 && R.Writes == 0, "no register touched");
    CHECK(Calls == 2, "both called back");
    mem = FhMemLive;
    Destroy();
    CHECK(FhMemLive == mem, "the destroy frees nothing of it");
    End();
}

/* kept by the halt at the host's request not seen; the controller reaches
   USBRESET after: the memory still kept, DmaKept being final */
static void KeptThenHalted(void)
{
    int dma;
    ULONG frees;

    Up("kept by a halt not seen, in USBRESET after", RDCU_IRQ_NONE);
    R.HaltNever = 1;
    FhSetContext(FH_CTX_WORK);
    CHECK(RdcuCtlHalt(Ctl) == RDCU_FALSE && Hc->DmaKept, "the halt at the host's request not seen: kept");
    R.HaltNever = 0;
    (void)DoStop(RDCU_FALSE);
    CHECK(!Hc->Running && (R.Control & CTL_HCFS_MASK) == CTL_HCFS_RESET && Hc->DmaKept,
          "stopped, in USBRESET now, still kept");
    frees = DmaFrees;
    dma = FhDmaLive;
    Finish();
    CHECK(FhDmaLive == dma && DmaFrees == frees && Host.DmaKept == 1, "the release gives nothing back; told once");
    Destroy();
    End();
}

/* reading all ones at the stop, not marked removed: kept at the stop,
   its line logged once */
static void AllOnesAtStop(void)
{
    int dma;

    Up("all ones at the stop, not marked removed", RDCU_IRQ_NONE);
    R.Dead = 1;
    CHECK(DoStop(RDCU_FALSE) == RDCU_FALSE && !Hc->Running && Hc->DmaKept && !Hc->Removed, "stopped and marked kept");
    CHECK(Count("ohci: its halt not seen at the stop; its memory kept") == 1, "logged once");
    dma = FhDmaLive;
    Finish();
    CHECK(FhDmaLive == dma, "the release gives nothing back");
    Destroy();
    End();
}

/* stopped while it answered, reading all ones at the release: kept there */
static void AllOnesAtRelease(void)
{
    int dma;
    ULONG frees;

    Up("all ones at the release", RDCU_IRQ_NONE);
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE && !Hc->DmaKept, "stopped, proven, not kept");
    R.Dead = 1;
    frees = DmaFrees;
    dma = FhDmaLive;
    Finish();
    CHECK(Hc->DmaKept && FhDmaLive == dma && DmaFrees == frees, "the release reads all ones: kept, nothing freed");
    CHECK(Host.DmaKept == 1, "told");
    Destroy();
    R.Dead = 0;
    End();
}

/* ---- The firmware's model (test_ohci_handover.c, test_bios_ohci.c) ------ */

#define EVENTS      0x0000007FUL
#define LATCH       (INT_RHSC | INT_SF | INT_WDH)
#define FW_HCCA     0x000A0000UL
#define FW_ENABLE   (INT_MIE | INT_OC | INT_RHSC)
#define FW_CONTROL  (CTL_IR | CTL_HCFS_OPER | CTL_PLE | CTL_CLE | CTL_BLE)

static struct Fw {
    ULONG   Ctl, Status, Enable, Hcca, CtrlHead, BulkHead, FmInt, PerStart, LsThr;
    int     Dead, Inject;
    int     GoneAtRequest;      /* HcControl reads all ones once the request is written */
    int     RequestWritten;
    RDCU_U32 ResetAtUs;         /* the wall clock at the last write of USBRESET */
    int     ShortResets;        /* re-entry requests met with USBRESET held under 50 ms */
    int     SmmAlive;           /* the SMM driver answers at all */
    int     ReleaseAfter;       /* accesses until it releases a controller it owns */
    int     ReentryReads;       /* reads of HcControl until it takes it back; -1 never */
    int     RelPending, ReePending, ReeLeft;
    RDCU_U32 RelAt;
    ULONG   HostIrqs, Smis;
    int     Written;            /* the core has written a register: its line counted from then */
    RDCU_U32 FwSetupSeq;        /* the access at which the firmware wrote its set-up, 0 none */
    int     FwSetups;
    /* the take-over's order */
    RDCU_U32 MieOffSeq;         /* the access that last disabled MasterInterruptEnable, 0 none */
    RDCU_U32 LastReadSeq;
    RDCU_U32 OcEnSeq, OcrSeq;
    int     MieSetAtOcr;
    int     ForcedClear, ForcedClearOk;
} F;

/* the firmware takes the controller back and sets it up (OpenHCI 1.0a,
   section 5.1.1.3.6) */
static void FwReentry(void)
{
    F.Ctl = FW_CONTROL;
    F.Enable = FW_ENABLE;
    F.Hcca = FW_HCCA;
    F.Status &= ~(ULONG)INT_OC;
    Host.Pci[4] = (RDCU_U8)(Host.Pci[4] | 0x06);
    F.FwSetupSeq = Seq;
    F.FwSetups++;
    F.ReePending = 0;
}

static void Evaluate(void)
{
    ULONG pend = F.Status & F.Enable;

    if (F.Written && (F.Enable & INT_MIE) && !(F.Ctl & CTL_IR) && (pend & EVENTS)) {
        F.HostIrqs++;
    }
    if ((F.Enable & INT_MIE) && ((pend & INT_OC) || ((F.Ctl & CTL_IR) && pend))) {
        F.Smis++;
        if (F.SmmAlive && (F.Status & INT_OC)) {
            if ((F.Ctl & CTL_IR) && !F.RelPending) {
                F.RelPending = 1;
                F.RelAt = Seq + (RDCU_U32)F.ReleaseAfter;
            } else if (!(F.Ctl & CTL_IR) && !F.ReePending && F.ReentryReads >= 0) {
                F.ReePending = 1;
                F.ReeLeft = F.ReentryReads;
            }
        }
    }
}

static void Tick(void)
{
    Seq++;
    if (F.RelPending && Seq >= F.RelAt) {
        /* the SMM driver deconfigures, clears its masks, stops its lists
           and gives up routing (section 5.1.1.3.3) */
        F.RelPending = 0;
        F.Enable = 0;
        F.Status &= ~(ULONG)INT_OC;
        F.Ctl &= ~(ULONG)(CTL_IR | CTL_PLE | CTL_IE | CTL_CLE | CTL_BLE);
    }
}

/* Any context, as the model */
static RDCU_U32 FwRead(volatile void *base, RDCU_U32 offset, int width)
{
    ULONG off = (ULONG)((volatile UCHAR *)base - Space) + offset;
    ULONG v;

    (void)width;
    Tick();
    F.LastReadSeq = Seq;
    if (F.Dead) {
        return 0xFFFFFFFFUL;
    }
    switch (off) {
    case OR_REVISION:       v = 0x10; break;
    case OR_CONTROL:        v = (F.GoneAtRequest && F.RequestWritten) ? 0xFFFFFFFFUL : F.Ctl; break;
    case OR_CMDSTATUS:      v = 0; break;
    case OR_INTSTATUS:      v = F.Status; break;
    case OR_INTENABLE:
    case OR_INTDISABLE:     v = F.Enable; break;
    case OR_HCCA:           v = F.Hcca; break;
    case OR_FMINTERVAL:     v = F.FmInt; break;
    case OR_FMNUMBER:       v = RdcuSvcClockMs() & 0xFFFF; break;  /* counts: the poll's frame watch quiet */
    case OR_RHDESCA:        v = 0x00000202UL; break;   /* two ports, no power switching */
    case 0x54:
    case 0x58:              v = RH_PPS; break;
    default:                v = 0; break;
    }
    if (off == OR_CONTROL && F.ReePending) {
        if (F.ReeLeft <= 1) {
            FwReentry();        /* after this read returns its value */
        } else {
            F.ReeLeft--;
        }
    }
    Evaluate();
    return v;
}

/* Any context, as the model */
static void FwWrite(volatile void *base, RDCU_U32 offset, int width, RDCU_U32 value)
{
    ULONG off = (ULONG)((volatile UCHAR *)base - Space) + offset;

    (void)width;
    Tick();
    EvAdd('W', off, value);
    F.Written = 1;
    if (F.Dead) {
        return;
    }
    switch (off) {
    case OR_CONTROL:
        if ((F.Ctl & CTL_IR) && !(value & CTL_IR)) {
            F.ForcedClear = 1;
            F.ForcedClearOk = F.MieOffSeq != 0 && !(F.Enable & INT_MIE) && F.LastReadSeq > F.MieOffSeq &&
                              Count("forcing") == 0;
        }
        if ((value & CTL_HCFS_MASK) == CTL_HCFS_RESET) {
            F.ResetAtUs = FhWallUs();
        }
        F.Ctl = value;
        break;
    case OR_CMDSTATUS:
        if (value & CS_OCR) {
            /* the SMM driver's re-entry asks that the devices were
               deconfigured: USBRESET held for the root port's reset,
               50 ms (OpenHCI 1.0a, sections 5.1.1.3.6 and 5.1.2.1) */
            if (!(F.Ctl & CTL_IR) && (F.Ctl & CTL_HCFS_MASK) == CTL_HCFS_RESET &&
                FhWallUs() - F.ResetAtUs < 50000UL) {
                F.ShortResets++;
            }
            if (F.OcrSeq == 0) {
                F.OcrSeq = Seq;
                F.MieSetAtOcr = (F.Enable & INT_MIE) != 0;
            }
            F.Status |= INT_OC;
            F.RequestWritten = 1;
        }
        if (value & CS_HCR) {
            /* section 7.1.3: a software reset, InterruptRouting kept */
            F.Ctl = (F.Ctl & CTL_IR) | 0xC0;
            F.Enable = 0;
            F.Status = 0;
        }
        break;
    case OR_INTSTATUS:      F.Status &= ~value; break;
    case OR_INTENABLE:
        if ((value & INT_OC) && F.OcEnSeq == 0) {
            F.OcEnSeq = Seq;
        }
        F.Enable |= value;
        break;
    case OR_INTDISABLE:
        if (value & INT_MIE) {
            F.MieOffSeq = Seq;
        }
        F.Enable &= ~value;
        break;
    case OR_HCCA:           F.Hcca = value; break;
    case OR_CTRLHEAD:       F.CtrlHead = value; break;
    case OR_BULKHEAD:       F.BulkHead = value; break;
    case OR_FMINTERVAL:     F.FmInt = value; break;
    case OR_PERIODICSTART:  F.PerStart = value; break;
    case OR_LSTHRESHOLD:    F.LsThr = value; break;
    default:                break;
    }
    if (F.Inject) {
        F.Status |= LATCH;
    }
    Evaluate();
}

/* the firmware's state as at boot: Control its HcControl, Enable and
   Status its enables and events; an SMM driver alive or not. The core's
   run is on the line, so that its stop leaves interrupt enables to the
   hand-back's masks */
static void Firmware(const char *Name, ULONG Control, ULONG Enable, ULONG Status, int Alive)
{
    New(Name, RDCU_IRQ_LINE);
    FhRegRead = FwRead;
    FhRegWrite = FwWrite;
    memset(&F, 0, sizeof(F));
    F.Ctl = Control;
    F.Enable = Enable;
    F.Status = Status;
    F.Hcca = (Control & CTL_IR) ? FW_HCCA : 0;
    F.FmInt = 0x27782EDFUL;
    F.SmmAlive = Alive;
    F.ReleaseAfter = 3;
    F.ReentryReads = 5;
    /* the firmware's bus mastering off and memory decoding on, as the
       host found the Command register (design record 0043, section 3) */
    Host.Pci[4] = 0x02;
    Start.PciCommand = 0x0002;
    Start.PciCommandValid = RDCU_TRUE;
}

/* the controller's own start, and its stop and release; a further start
   follows with the cancel word clear */
static int FwStarted(void)
{
    Host.Cancel = RDCU_CANCEL_NONE;
    return DoStart() == RDCU_OK && Hc->Irq.Live;
}

static void StopRelease(void)
{
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    CHECK(OHCP(Hc) == NULL, "released");
    Host.Cancel = RDCU_CANCEL_NONE;
}

static RDCU_STATUS Return(RDCU_U32 *Outcome)
{
    *Outcome = 0xFFFFFFFFUL;
    FhSetContext(FH_CTX_WORK);
    return RdcuCtlBiosReturn(Ctl, Outcome);
}

/* the firmware's set-up as FwReentry wrote it */
static int FwIntact(void)
{
    return (F.Ctl & CTL_IR) && F.Ctl == FW_CONTROL && F.Enable == FW_ENABLE && F.Hcca == FW_HCCA &&
           (PciCommand() & 0x0006) == 0x0006;
}

/* ---- The take-over (test_ohci_handover.c) ------------------------------ */

static void Over(void)
{
    CHECK(DoStop(RDCU_FALSE) == RDCU_TRUE, "stopped");
    Finish();
    Destroy();
    End();
}

/* an SMM driver owns the controller and releases it after its SMI */
static void Released(const char *Name, ULONG FwEnable)
{
    RDCU_U32 t0;

    Firmware(Name, CTL_IR | CTL_HCFS_OPER, FwEnable, 0, 1);
    t0 = RdcuSvcClockMs();
    CHECK(DoStart() == RDCU_OK, "the start succeeds");
    CHECK(F.OcrSeq != 0, "OwnershipChangeRequest written");
    CHECK(F.OcEnSeq != 0 && F.OcEnSeq < F.OcrSeq, "OwnershipChange enabled before the request");
    CHECK(F.MieSetAtOcr, "MasterInterruptEnable still set at the request");
    CHECK(F.Smis != 0, "the SMI of the ownership change raised");
    CHECK(Count("ohci: BIOS handoff done") == 1, "the hand-over logged as done");
    CHECK(Count("forcing") == 0, "no forced take-over");
    CHECK(!F.ForcedClear, "InterruptRouting not cleared by the core");
    CHECK(RdcuSvcClockMs() - t0 < 200, "released within the SMM driver's time and the core's sleeps");
    CHECK(F.HostIrqs == 0, "no interrupt on the host bus during the start");
    CHECK(Hc->Bios.Acquired && Hc->Bios.Owed, "taken from the firmware, owed back to it");
    Over();
}

static void Handover(void)
{
    RDCU_U32 t0;

    Released("released, OwnershipChange left clear by the firmware", INT_MIE | INT_WDH | INT_RHSC);
    Released("released, OwnershipChange left set by the firmware", INT_MIE | INT_OC | INT_WDH | INT_RHSC);

    /* the firmware left MasterInterruptEnable clear: writing
       OwnershipChange alone does not set it, so no SMI is raised and the
       take-over is forced */
    Firmware("MasterInterruptEnable left clear by the firmware", CTL_IR | CTL_HCFS_OPER, INT_RHSC, INT_RHSC, 1);
    t0 = RdcuSvcClockMs();
    CHECK(DoStart() == RDCU_OK, "the start succeeds");
    CHECK(F.Smis == 0, "no SMI: MasterInterruptEnable is clear");
    CHECK(Count("ohci: BIOS did not release controller, forcing") == 1, "the forced take-over logged");
    CHECK(F.ForcedClear && F.ForcedClearOk, "masked and read back before the routing is cleared and logged");
    CHECK(RdcuSvcClockMs() - t0 >= 1000, "after the 1,000 ms wait");
    CHECK(F.HostIrqs == 0, "no interrupt on the host bus during the start");
    Over();

    /* a dead SMM driver, an enabled event pending at the forced take-over */
    Firmware("dead SMM driver, an enabled event pending", CTL_IR | CTL_HCFS_OPER, INT_MIE | INT_RHSC, INT_RHSC, 0);
    CHECK(DoStart() == RDCU_OK, "the start succeeds");
    CHECK(F.MieSetAtOcr, "MasterInterruptEnable still set at the request");
    CHECK(Count("forcing") == 1, "the forced take-over logged");
    CHECK(F.ForcedClear && F.ForcedClearOk, "masked and read back before the routing is cleared and logged");
    CHECK(F.HostIrqs == 0, "no interrupt on the host bus when the routing is cleared");
    Over();

    /* no SMM driver; a BIOS driver runs the controller with an event
       pending on the host bus: MasterInterruptEnable is the core's first
       write */
    Firmware("no SMM driver, a BIOS driver active", CTL_HCFS_OPER, INT_MIE | INT_RHSC, INT_RHSC, 0);
    CHECK(DoStart() == RDCU_OK, "the start succeeds");
    CHECK(NEv > 0 && Ev[0].What == 'W' && Ev[0].Off == OR_INTDISABLE && Ev[0].Val == INT_MIE && F.OcrSeq == 0,
          "MasterInterruptEnable disabled first, no request");
    CHECK(F.HostIrqs == 0, "no interrupt on the host bus after the core's first write");
    CHECK(Count("BIOS") == 0, "no hand-over line");
    CHECK(!Hc->Bios.Owed, "nothing owed");
    Over();
}

/* ---- The hand-back (test_bios_ohci.c) ---------------------------------- */

/* a controller owed to the firmware, stopped and released, by a take-over
   from an SMM driver */
static void Owned(const char *Name)
{
    Firmware(Name, FW_CONTROL, FW_ENABLE, 0, 1);
    CHECK(FwStarted(), "started");
    CHECK(Hc->Bios.Owed && Hc->Bios.Acquired && Hc->Bios.Saved && !Hc->Bios.Offered, "taken from the firmware");
    StopRelease();
}

/* a hand-back left unanswered */
static void Unanswered(const char *Name)
{
    RDCU_U32 outcome;

    Owned(Name);
    F.ReentryReads = -1;
    CHECK(Return(&outcome) == RDCU_E_TIMEOUT && outcome == RDCU_BIOS_NO_ANSWER && Hc->Bios.Offered,
          "left unanswered");
}

static void Lifecycle(void)
{
    int from, w0, w1, w2, pc, e1, e2, ocr;
    RDCU_U32 outcome, dma;
    int sleeps;

    Firmware("the lifecycle: the take-over", FW_CONTROL, FW_ENABLE, 0, 1);
    CHECK(FwStarted(), "started");
    CHECK(Hc->Bios.Noted && Hc->Bios.Saved && Hc->Bios.Acquired && Hc->Bios.Owed, "Saved, Acquired and Owed");
    CHECK(!(F.Ctl & CTL_IR), "the firmware released it");
    StopRelease();

    Case = "the lifecycle: a restart with InterruptRouting already clear";
    CHECK(FwStarted(), "started again");
    CHECK(!Hc->Bios.Acquired && Hc->Bios.Owed && Hc->Bios.Saved, "Acquired clear, Owed and Saved kept");
    StopRelease();

    /* the contract's form: OHC is made at the create, so no allocation of
       the start fails before its take-over; a start refused before its
       bring-up writes nothing */
    Case = "the lifecycle: a restart refused before its take-over";
    Start.Size = sizeof(Start) - 4;
    from = NEv;
    dma = (RDCU_U32)FhDmaLive;
    CHECK(DoStart() == RDCU_E_PARAM, "the start refused");
    Start.Size = sizeof(Start);
    CHECK(NEv == from && (RDCU_U32)FhDmaLive == dma && Hc->Bios.Owed, "nothing written, Owed kept");

    Case = "the lifecycle: the hand-back, answered within the bound";
    F.Inject = 1;
    F.HostIrqs = 0;
    from = NEv;
    sleeps = Host.Sleeps;
    CHECK(Return(&outcome) == RDCU_OK && outcome == RDCU_BIOS_TAKEN, "RDCU_OK, RDCU_BIOS_TAKEN");
    F.Inject = 0;
    CHECK(!Hc->Bios.Owed && !Hc->Bios.Offered && Hc->Bios.Returned, "Owed and Offered cleared, Returned set");
    w0 = Find(from, 'W', OR_CONTROL, 0);
    w1 = Find(from, 'W', OR_INTDISABLE, 0xC000007FUL);
    w2 = Find(from, 'W', OR_INTSTATUS, 0x4000007FUL);
    pc = Find(from, 'P', 4, 0x0002);
    e1 = Find(from, 'W', OR_INTENABLE, INT_OC);
    e2 = Find(from, 'W', OR_INTENABLE, INT_MIE);
    ocr = Find(from, 'W', OR_CMDSTATUS, CS_OCR);
    CHECK(w0 == from && w1 == w0 + 1 && w2 == w1 + 1, "HcControl 0, every interrupt masked, every status cleared");
    CHECK(pc == w2 + 1, "then the Command register put back, bus mastering as the firmware had it");
    CHECK(e1 == pc + 1 && e2 == e1 + 1, "then OwnershipChange, then MasterInterruptEnable");
    CHECK(ocr == e2 + 1 && ocr == NEv - 1, "then OwnershipChangeRequest, the last write");
    CHECK(F.HostIrqs == 0, "the host's line asserted at no point");
    CHECK(F.Smis > 0 && F.FwSetups == 1, "the firmware's SMI raised, its set-up made");
    CHECK(FwIntact(), "the firmware's set-up and Command bits intact");
    CHECK(WritesTo(from, OR_HCCA) == 0 && WritesTo(from, OR_CTRLHEAD) == 0 && WritesTo(from, OR_BULKHEAD) == 0 &&
          WritesTo(from, OR_FMINTERVAL) == 0, "no schedule register written");
    CHECK(Host.Sleeps == sleeps, "no sleep: the poll is counted in stalls");
    CHECK(F.ShortResets == 0, "USBRESET held 50 ms before the request");
    Destroy();
    End();
}

static void LatePoll(void)
{
    int from;
    RDCU_U32 outcome;

    Owned("the firmware answering just after the last poll");
    F.ReentryReads = 1001;                  /* the 1,001st poll after the request */
    CHECK(Return(&outcome) == RDCU_E_TIMEOUT && outcome == RDCU_BIOS_NO_ANSWER, "RDCU_BIOS_NO_ANSWER");
    CHECK(F.FwSetups == 1 && FwIntact(), "the firmware set it up, intact");
    CHECK(NEv > 0 && Ev[NEv - 1].Off == OR_CMDSTATUS && Ev[NEv - 1].Seq < F.FwSetupSeq, "no write after its answer");
    CHECK(Hc->Bios.Owed && Hc->Bios.Offered && !Hc->Bios.Returned, "Owed and Offered kept, Returned clear");

    Case = "the firmware answering late, then a retry";
    from = NEv;
    CHECK(Return(&outcome) == RDCU_OK && outcome == RDCU_BIOS_TAKEN && NEv == from,
          "step 0: RDCU_BIOS_TAKEN, nothing written");
    CHECK(FwIntact() && !Hc->Bios.Offered && !Hc->Bios.Owed, "intact, the obligation met");

    Case = "the firmware answering late, then a start takes it again";
    CHECK(FwStarted(), "started");
    CHECK(!Hc->Bios.Returned && Hc->Bios.Outcome == 0 && Hc->Bios.Owed && Hc->Bios.Acquired,
          "Returned and Outcome cleared, owed again");
    StopRelease();
    Destroy();
    End();
}

static void AfterReturn(void)
{
    int from;
    RDCU_U32 outcome;

    Unanswered("answered after the call returned, then a retry");
    FwReentry();
    from = NEv;
    CHECK(Return(&outcome) == RDCU_OK && outcome == RDCU_BIOS_TAKEN && NEv == from, "RDCU_BIOS_TAKEN, nothing written");
    CHECK(FwIntact(), "its set-up intact");
    Destroy();
    End();

    Unanswered("answered after the call returned, then a start");
    FwReentry();
    from = NEv;
    CHECK(FwStarted(), "started");
    CHECK(Ev[from].What == 'W' && Ev[from].Off == OR_CMDSTATUS && Ev[from].Val == CS_OCR, "the request first");
    CHECK(Hc->Bios.Owed && Hc->Bios.Acquired && !Hc->Bios.Offered, "taken by the ordinary ownership change");
    CHECK(Count("ohci: BIOS handoff done") >= 1, "the firmware released it");
    StopRelease();
    Destroy();
    End();
}

/* only OwnershipChangeRequest and the OwnershipChange enable (the ordinary
   ownership change) written from From until the firmware released the
   controller at access ReleasedSeq */
static int OnlyRequests(int From, RDCU_U32 ReleasedSeq)
{
    int i;

    for (i = From; i < NEv && Ev[i].Seq < ReleasedSeq; i++) {
        if (Ev[i].What != 'W') {
            return 0;
        }
        if (!(Ev[i].Off == OR_CMDSTATUS && Ev[i].Val == CS_OCR) && !(Ev[i].Off == OR_INTENABLE && Ev[i].Val == INT_OC)) {
            return 0;
        }
    }
    return 1;
}

static void StartOutstanding(void)
{
    int from, i;
    RDCU_U32 released = 0, t0, outcome;

    Unanswered("a start with Offered set, answered just after its first read");
    F.ReentryReads = 1;
    F.ReePending = 1;                       /* the outstanding request's SMI serviced late */
    F.ReeLeft = 1;
    from = NEv;
    CHECK(FwStarted(), "started");
    CHECK(F.FwSetups == 1, "the firmware answered");
    for (i = from; i < NEv; i++) {
        if (Ev[i].What == 'W' && Ev[i].Off != OR_CMDSTATUS && Ev[i].Off != OR_INTENABLE) {
            released = Ev[i].Seq;
            break;
        }
    }
    CHECK(Ev[from].Off == OR_CMDSTATUS && Ev[from].Val == CS_OCR, "only the request first");
    CHECK(released > F.FwSetupSeq + (RDCU_U32)F.ReleaseAfter, "nothing else written until the firmware released it");
    CHECK(OnlyRequests(from, released), "the requests and the OwnershipChange enable only");
    CHECK(Hc->Bios.Owed && Hc->Bios.Acquired && !Hc->Bios.Offered, "the controller the core's");
    StopRelease();
    Destroy();
    End();

    Unanswered("a start with Offered set and no answer in 1,000 ms");
    t0 = RdcuSvcClockMs();
    from = NEv;
    CHECK(FwStarted(), "started");
    CHECK(Ev[from].Off == OR_CMDSTATUS && Ev[from].Val == CS_OCR, "the request");
    CHECK(RdcuSvcClockMs() - t0 >= 1000, "waited the bound");
    CHECK(!Hc->Bios.Offered && Hc->Bios.Owed && !Hc->Bios.Acquired, "Offered cleared, Owed kept");
    CHECK(Count("ohci: the firmware did not answer an outstanding ownership request; taking the controller") == 1,
          "logged");
    StopRelease();
    Destroy();
    End();

    /* the contract's form: a start refused before its bring-up */
    Unanswered("a start with Offered set refused before its take-over");
    Start.Size = sizeof(Start) - 4;
    from = NEv;
    CHECK(DoStart() == RDCU_E_PARAM, "the start refused");
    Start.Size = sizeof(Start);
    CHECK(NEv == from && Hc->Bios.Offered && Hc->Bios.Owed, "nothing written, Offered kept");
    from = NEv;
    CHECK(Return(&outcome) == RDCU_E_TIMEOUT, "the next hand-back unanswered");
    CHECK(NEv == from + 1 && Ev[from].Off == OR_CMDSTATUS && Ev[from].Val == CS_OCR, "only the request written");
    Destroy();
    End();
}

static void Retries(void)
{
    int from;
    RDCU_U32 outcome;

    Unanswered("never answering, then a retry");
    from = NEv;
    CHECK(Return(&outcome) == RDCU_E_TIMEOUT && outcome == RDCU_BIOS_NO_ANSWER, "still RDCU_BIOS_NO_ANSWER");
    CHECK(NEv == from + 1 && Ev[from].What == 'W' && Ev[from].Off == OR_CMDSTATUS && Ev[from].Val == 0x00000008UL,
          "only HcCommandStatus 00000008h written");
    Destroy();
    End();

    Unanswered("never answering, then a retry answered");
    F.ReentryReads = 3;
    CHECK(Return(&outcome) == RDCU_OK && outcome == RDCU_BIOS_TAKEN && FwIntact(), "RDCU_BIOS_TAKEN");
    Destroy();
    End();
}

static void NeverOwned(void)
{
    int from;
    RDCU_U32 outcome;

    Firmware("InterruptRouting never set, USBRESET", CTL_HCFS_RESET, 0, 0, 1);
    CHECK(FwStarted(), "started");
    CHECK(Hc->Bios.Noted && !Hc->Bios.Saved && !Hc->Bios.Owed && !Hc->Bios.Acquired, "nothing taken");
    StopRelease();
    from = NEv;
    CHECK(Return(&outcome) == RDCU_OK && outcome == RDCU_BIOS_NOT_ACQUIRED && NEv == from,
          "RDCU_BIOS_NOT_ACQUIRED, nothing written");
    Destroy();
    End();

    Firmware("InterruptRouting never set, USBOPERATIONAL (a BIOS driver)", CTL_HCFS_OPER | CTL_CLE, 0, 0, 1);
    CHECK(FwStarted(), "started");
    CHECK(!Hc->Bios.Owed, "nothing owed");
    StopRelease();
    from = NEv;
    CHECK(Return(&outcome) == RDCU_OK && outcome == RDCU_BIOS_NOT_ACQUIRED && NEv == from,
          "RDCU_BIOS_NOT_ACQUIRED, nothing written");
    Destroy();
    End();
}

static void Command(void)
{
    int from;
    RDCU_U32 outcome;

    Owned("the Command register as the firmware had it");
    Hc->Bios.PciCmd = (USHORT)PciCommand();
    from = NEv;
    CHECK(Return(&outcome) == RDCU_OK && outcome == RDCU_BIOS_TAKEN, "relinquished");
    {
        int i, p = 0;

        for (i = from; i < NEv; i++) {
            p += Ev[i].What == 'P';
        }
        CHECK(p == 0, "no write of configuration space");
    }
    Destroy();
    End();

    Owned("memory decoding kept on for the polls");
    Hc->Bios.PciCmd = 0x0000;
    Host.Pci[4] = 0x06;
    from = NEv;
    CHECK(Return(&outcome) == RDCU_OK, "relinquished");
    CHECK(Find(from, 'P', 4, 0x0002) >= 0 && Find(from, 'P', 4, 0x0000) < 0, "bus mastering off, memory decoding kept");
    Destroy();
    End();

    Owned("all ones at the hand-back");
    F.Dead = 1;
    from = NEv;
    CHECK(Return(&outcome) == RDCU_E_REFUSED && outcome == RDCU_BIOS_REFUSED && NEv == from && Hc->Bios.Owed,
          "refused, nothing written");
    Destroy();
    End();

    Owned("all ones from the Command register alone");
    Host.PciReadFail = RDCU_E_IO;
    from = NEv;
    CHECK(Return(&outcome) == RDCU_E_REFUSED && outcome == RDCU_BIOS_REFUSED, "refused");
    Host.PciReadFail = RDCU_OK;
    CHECK(Find(from, 'W', OR_INTENABLE, INT_MIE) < 0 && Find(from, 'W', OR_CMDSTATUS, CS_OCR) < 0,
          "nothing written after the read: no enable, no request");
    CHECK(Hc->Bios.Owed && !Hc->Bios.Offered && !Hc->Bios.Returned, "still owed, nothing offered");
    Destroy();
    End();

    Owned("all ones in the poll after the request");
    F.ReentryReads = -1;
    F.GoneAtRequest = 1;
    F.RequestWritten = 0;
    CHECK(Return(&outcome) == RDCU_E_REFUSED && outcome == RDCU_BIOS_REFUSED, "refused, not unanswered");
    CHECK(NEv > 0 && Ev[NEv - 1].Off == OR_CMDSTATUS && Ev[NEv - 1].Val == CS_OCR, "nothing written after the request");
    CHECK(Hc->Bios.Owed && Hc->Bios.Offered && !Hc->Bios.Returned, "still owed, the request outstanding");
    Destroy();
    End();
}

int main(void)
{
    NotOurs();
    Cause(INT_WDH, "WritebackDoneHead alone, on the line");
    Cause(INT_UE, "UnrecoverableError alone, on the line");
    Cause(INT_WDH | INT_UE, "both enabled causes together, on the line");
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
    HaltDuringUnlink();
    BusMasterOrder();
    SwitchDone();
    Pending();
    RemovedStop(0);
    RemovedStop(1);
    KeptThenHalted();
    AllOnesAtStop();
    AllOnesAtRelease();
    Handover();
    Lifecycle();
    LatePoll();
    AfterReturn();
    StartOutstanding();
    Retries();
    NeverOwned();
    Command();
    if (Fails == 0) {
        printf("test_ohci_ctirq: all %d checks passed\n", Checks);
        return 0;
    }
    printf("test_ohci_ctirq: %d of %d checks failed\n", Fails, Checks);
    return 1;
}
