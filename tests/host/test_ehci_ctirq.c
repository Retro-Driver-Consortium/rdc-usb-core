/*
 * test_ehci_ctirq.c - the EHCI core's interrupt path, its answer to a
 * controller that reads all ones or fails, the interrupt switch, and its
 * stop and doorbell when the controller does not answer the doorbell or
 * does not halt, on the fake host of the contract (src/ehci/hcehci.c built
 * with RDCU_ON_CONTRACT, through its table RdcuCoreEhci and the front).
 * These are the cases of the interim seam's suites test_irq_ehci.c and
 * test_ehci_stop.c that test_ehci_ct.c does not cover (design record 0056,
 * section 13.4; release 2's task 2.3-2), each written against the
 * contract's entries: RdcuCtlInterrupt for the handler, RdcuCtlDeferred for
 * the poll, RdcuCtlWork for the worker's port poll, RdcuCtlDelivery for the
 * interrupt switch, RdcuCtlStart, RdcuCtlStop, RdcuCtlHalt, RdcuCtlClose
 * and RdcuCtlRelease; pipes are opened, transfers submitted and pipes
 * cancelled and closed through the shared layer as test_ehci_ct.c does.
 * docs/testing/seam-cases-ehcia.md lists the old cases and where each is
 * now.
 *
 * As test_x98_ehci.c does, it includes test_ehci_ct.c for its register
 * model (EHCI 1.0, sections 2.2 and 2.3: USBCMD with Run/Stop, HCRESET, the
 * schedule enables and the doorbell; USBSTS with HCHalted, the schedules'
 * status, Interrupt on Async Advance and the causes cleared by a write of
 * 1; USBINTR, CONFIGFLAG and two ports), its runner and its helpers, and
 * runs only the cases below. Its own wrappers of the model's register hooks
 * count reads and writes, the writes the handler makes, each USBSTS cause a
 * write acknowledges, and writes made once the controller reads all ones;
 * they may name no companion controller in HCSPARAMS, halt the controller
 * or make it read all ones at the doorbell's write, at a time or at the
 * start's first read of USBSTS, and note bus mastering at the reset, at
 * Run/Stop's set and at the write that clears it. A second controller with
 * a register window and a host of its own answers the doorbell at once.
 *
 * A shared level-triggered line is modelled as a host dispatches it: while
 * the line is asserted, by the controller (a cause of USBSTS 5:0 set with
 * its enable in USBINTR, section 2.3.3) or by another device, the handlers
 * are called in turn; one that claims the interrupt ends the pass and the
 * line is sampled again; the other device's handler clears its request. A
 * line still asserted after 200 passes is an interrupt storm.
 *
 * Built with RDCU_ON_CONTRACT (scripts/test-usb.ps1).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#if !defined(_WIN32)
#define _XOPEN_SOURCE 600
#endif
#include "fakehost.h"

static RDCU_STATUS CiBusMasterOff(RDCU_HOST *HostArg);

/* the core's fence comes to the suite first, which notes what it finds */
#define RdcuSvcBusMasterOff CiBusMasterOff

#undef main
#define main ehci_ctirq_unused_main
#include "test_ehci_ct.c"
#undef main
#undef RdcuSvcBusMasterOff
#ifdef RDCU_TEST_WRAPPED
#define main RdcuTestMain
#endif

/* this suite's checks name their case in brackets, so that an altered
   copy's judge reads the whole case name (tests/test-ehcia-seam-mutations.py);
   test_ehci_ct.c's own helpers keep their form */
#undef CHECK
#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL [%s] %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

#define B_USBINT    0x01UL
#define B_ERR       0x02UL
#define B_PCD       0x04UL
#define B_FLR       0x08UL
#define B_HSE       0x10UL
#define B_IAA       0x20UL

/* ---- The log, as the core writes it ------------------------------------ */

static char CiLog[16384];
static size_t CiLogLen;

/* Any context, as UsbLog's tap */
static void CiTap(const char *Line)
{
    size_t n = strlen(Line);

    if (CiLogLen + n + 1 < sizeof(CiLog)) {
        memcpy(CiLog + CiLogLen, Line, n + 1);
        CiLogLen += n;
    }
}

static ULONG CiCount(const char *Text)
{
    ULONG n = 0;
    const char *p = CiLog;

    while ((p = strstr(p, Text)) != NULL) {
        n++;
        p += strlen(Text);
    }
    return n;
}

/* ---- A second controller's registers ------------------------------------ */

static RDCU_U8 Win2[0x100];
static RDCU_U32 Cmd2, Sts2, Cf2;
static unsigned Reads2, Writes2;

static RDCU_U32 Model2Read(RDCU_U32 Off, int Width)
{
    Reads2++;
    switch (Off) {
    case 0:
        return Width == 1 ? 0x20 : 0x01000020UL;
    case 4:
        return 0x00000002UL;                    /* two ports, no companion */
    case OPB + EOP_USBCMD:
        return Cmd2;
    case OPB + EOP_USBSTS:
        return Sts2 | ((Cmd2 & CMD_RS) ? 0 : STS_HALTED) |
               (((Cmd2 & CMD_ASE) && (Cmd2 & CMD_RS)) ? STS_ASS : 0) |
               (((Cmd2 & CMD_PSE) && (Cmd2 & CMD_RS)) ? STS_PSS : 0);
    case OPB + EOP_CONFIGFLAG:
        return Cf2;
    case OPB + 0x44:
    case OPB + 0x48:
        return PORT_PP;
    default:
        return 0;
    }
}

static void Model2Write(RDCU_U32 Off, RDCU_U32 Value)
{
    Writes2++;
    switch (Off) {
    case OPB + EOP_USBCMD:
        if (Value & CMD_HCRESET) {
            Cmd2 = 0;
            Sts2 = 0;
            Cf2 = 0;
            return;
        }
        Cmd2 = Value & ~CMD_IAAD;
        if (Value & CMD_IAAD) {
            Sts2 |= STS_IAA;
        }
        return;
    case OPB + EOP_USBSTS:
        Sts2 &= ~(Value & STS_ACK_MASK);
        return;
    case OPB + EOP_CONFIGFLAG:
        Cf2 = Value & 1;
        return;
    default:
        return;
    }
}

/* ---- Counting wrappers of the model -------------------------------------- */

static unsigned CiReads, CiWrites, CiIsrWrites, CiIsrIaaWrites, CiWritesDead;
static unsigned CiOtherWrites;          /* writes of any register but USBCMD and USBINTR */
static unsigned CiAcked[6];
static int CiNoCompanion;               /* HCSPARAMS N_CC 0 */
static int CiHaltAtDoorbell;            /* the controller halts at the doorbell's write */
static int CiDeadAtDoorbell;            /* and reads all ones from it */
static RDCU_U32 CiDeadAtMs;             /* all ones from this clock reading; 0 never */
static int CiGoneAtSts;                 /* all ones from the next read of USBSTS */
static int CiBmeAtReset, CiBmeAtRun, CiBmeAtHaltWrite;  /* -1 none */

static int CiInWin2(volatile void *Base, RDCU_U32 Offset)
{
    volatile RDCU_U8 *a = (volatile RDCU_U8 *)Base + Offset;

    return a >= Win2 && a < Win2 + sizeof(Win2);
}

static void CiClock(void)
{
    if (CiDeadAtMs != 0 && RdcuSvcClockMs() >= CiDeadAtMs) {
        Gone = 1;
    }
}

/* Register model, any context */
static RDCU_U32 CiRead(volatile void *Base, RDCU_U32 Offset, int Width)
{
    RDCU_U32 off;

    if (CiInWin2(Base, Offset)) {
        return Model2Read((RDCU_U32)((volatile RDCU_U8 *)Base + Offset - Win2), Width);
    }
    off = (RDCU_U32)((volatile RDCU_U8 *)Base + Offset - Win);
    CiReads++;
    CiClock();
    if (CiGoneAtSts && off == OPB + EOP_USBSTS) {
        CiGoneAtSts = 0;
        Gone = 1;
    }
    if (CiNoCompanion && off == 4 && !Gone) {
        (void)ModelRead(Base, Offset, Width);
        return NPORTS | HcsExtra;
    }
    return ModelRead(Base, Offset, Width);
}

/* Register model, any context */
static void CiWrite(volatile void *Base, RDCU_U32 Offset, int Width, RDCU_U32 Value)
{
    RDCU_U32 off;
    int i;

    if (CiInWin2(Base, Offset)) {
        Model2Write((RDCU_U32)((volatile RDCU_U8 *)Base + Offset - Win2), Value);
        return;
    }
    off = (RDCU_U32)((volatile RDCU_U8 *)Base + Offset - Win);
    CiWrites++;
    if (off != OPB + EOP_USBCMD && off != OPB + EOP_USBINTR) {
        CiOtherWrites++;
    }
    CiClock();
    if (Gone) {
        CiWritesDead++;
    }
    if (FhContext() == FH_CTX_INTERRUPT && !FhIrqSyncDepth) {
        CiIsrWrites++;
        if (off == OPB + EOP_USBSTS && (Value & B_IAA)) {
            CiIsrIaaWrites++;
        }
    }
    if (!Gone && off == OPB + EOP_USBSTS) {
        for (i = 0; i < 6; i++) {
            if ((Value & Sts) & (1UL << i)) {
                CiAcked[i]++;
            }
        }
    }
    if (!Gone && off == OPB + EOP_USBCMD) {
        if (Value & CMD_HCRESET) {
            CiBmeAtReset = (Host.Pci[4] & 4) != 0;
        } else if ((Value & CMD_RS) && !(Cmd & CMD_RS)) {
            CiBmeAtRun = (Host.Pci[4] & 4) != 0;
        } else if (!(Value & CMD_RS) && (Cmd & CMD_RS)) {
            CiBmeAtHaltWrite = (Host.Pci[4] & 4) != 0;
        }
    }
    ModelWrite(Base, Offset, Width, Value);
    if (!Gone && off == OPB + EOP_USBCMD && (Value & CMD_IAAD)) {
        if (CiDeadAtDoorbell) {
            Gone = 1;
        } else if (CiHaltAtDoorbell) {
            Sts |= STS_HALTED;
        }
    }
}

/* the transfer a case watches at the fence, and whether it was still busy
   there: a transfer ended only once the fence is made */
static USB_XFER *CiFenceOf;
static int CiFenceBusy;
static int CiCoreFences;                /* the core's own fences; the shared stop's are its own */

/* Work context, as the service */
static RDCU_STATUS CiBusMasterOff(RDCU_HOST *HostArg)
{
    CiCoreFences++;
    if (CiFenceOf != NULL) {
        CiFenceBusy = CiFenceOf->Busy != 0;
    }
    return RdcuSvcBusMasterOff(HostArg);
}

static void CiClearCounts(void)
{
    memset(CiAcked, 0, sizeof(CiAcked));
    CiReads = CiWrites = CiIsrWrites = CiIsrIaaWrites = CiWritesDead = CiOtherWrites = 0;
}

/* ---- The shared line ------------------------------------------------------ */

static int OtherPending;
static unsigned Passes, Claims;
static int Storm;

static int Line(void)
{
    return !Gone && (Sts & Intr & 0x3F) != 0;
}

/* the host's dispatch of the shared line: the controller's handler first,
   then the other device's; interrupt context for the handler */
static void Dispatch(void)
{
    int was = FhContext();
    unsigned n;

    for (n = 0; n < 200; n++) {
        if (!OtherPending && !Line()) {
            return;
        }
        Passes++;
        FhSetContext(FH_CTX_INTERRUPT);
        if (RdcuCoreEhci.CtlInterrupt(Ctl) == RDCU_TRUE) {
            FhSetContext(was);
            Claims++;
            continue;
        }
        FhSetContext(was);
        OtherPending = 0;
    }
    Storm = 1;
}

/* the handler called once, as a host's interrupt entry */
static RDCU_BOOL Isr(void)
{
    int was = FhContext();
    RDCU_BOOL r;

    FhSetContext(FH_CTX_INTERRUPT);
    r = RdcuCoreEhci.CtlInterrupt(Ctl);
    FhSetContext(was);
    return r;
}

static void Deferred(void)
{
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCoreEhci.CtlDeferred(Ctl);
    FhSetContext(FH_CTX_WORK);
}

static void Work(void)
{
    RDCU_U32 nb = 0;

    FhSetContext(FH_CTX_WORK);
    (void)RdcuCoreEhci.CtlWork(Ctl, &nb);
}

/* ---- A case ---------------------------------------------------------------- */

static RDCU_U32 CiBound;                /* a wait past this clock reading ends the run */

/* Deferred context, as the fake's wait hook: test_ehci_ct.c's runner, and
   a wait the core does not end failed rather than hung */
static int CiRemoveInWait;
static void CiWaitHook(RDCU_HOST *HostArg, void *Context)
{
    if (CiRemoveInWait && Hc != NULL) {
        CiRemoveInWait = 0;
        Hc->Removed = 1;
    }
    Hook(HostArg, Context);
    if (CiBound != 0 && RdcuSvcClockMs() > CiBound) {
        printf("FAIL [%s] a wait the core should end did not end (line %d)\n", Case, __LINE__);
        exit(1);
    }
}

static void CiFresh(const char *Name, int Irq)
{
    Fresh(Name, 0x8086, 0x293A);
    FhRegRead = CiRead;
    FhRegWrite = CiWrite;
    Host.WaitHook = CiWaitHook;
    Start.IrqMode = Irq ? RDCU_IRQ_LINE : RDCU_IRQ_NONE;
    Settings[RDCU_SET_DEBUG_LEVEL].Value = LOG_INFO;
    CiLog[0] = 0;
    CiLogLen = 0;
    UsbLogTap = CiTap;
    CiNoCompanion = CiHaltAtDoorbell = CiDeadAtDoorbell = CiGoneAtSts = 0;
    CiDeadAtMs = 0;
    CiBound = 0;
    CiRemoveInWait = 0;
    CiBmeAtReset = CiBmeAtRun = CiBmeAtHaltWrite = -1;
    CiFenceOf = NULL;
    CiFenceBusy = -1;
    CiCoreFences = 0;
    OtherPending = 0;
    Passes = Claims = 0;
    Storm = 0;
    CiClearCounts();
}

/* a fresh controller started, polled or on the line */
static void CiStart(const char *Name, int Irq)
{
    CiFresh(Name, Irq);
    CHECK(StartIt() == RDCU_OK && Hc->Running, "the start succeeds");
    if (Irq) {
        CHECK(Hc->Irq.Live && E->IrqBuilt && Intr == STS_INTR, "on the line, USBINTR as the start's switch wrote it");
    } else {
        CHECK(!Hc->Irq.Live && !E->IrqBuilt && Intr == 0, "polled: USBINTR 0, built for polling");
    }
    CiClearCounts();
    CiLog[0] = 0;
    CiLogLen = 0;
    Passes = Claims = 0;
}

static int CiIsClosed;

static void CiClosed(void)
{
    RdcuCoreEhci.CtlClose(Ctl);
    RdcuCoreEhci.CtlRelease(Ctl);
    CiIsClosed = 1;
}

static void CiEnd(void)
{
    UsbLogTap = NULL;
    StallHook = NULL;
    if (Ctl != RDCU_NULL && CiIsClosed) {
        RdcuCoreEhci.CtlDestroy(Ctl);
        Ctl = RDCU_NULL;
        Hc = NULL;
        E = NULL;
    } else if (Ctl != RDCU_NULL) {
        EndIt();
    }
    CiIsClosed = 0;
    NoViolation();
}

/* the core's answer whether it holds X off its pipe (HCD_OPS.Retained,
   the interim seam's UsbXferRetained), asked with the lock held; none
   where the table has no such member */
static int Retained(USB_XFER *X)
{
    OS_IRQL irql = HsLock(Hc);
    BOOLEAN r = (BOOLEAN)(Hc->Ops->Retained != NULL && Hc->Ops->Retained(Hc, X));

    HsUnlock(Hc, irql);
    return r ? 1 : 0;
}

/* ---- The handler (design record 0012) -------------------------------------- */

static void NotOurs(int Irq)
{
    unsigned w;
    RDCU_U32 left;

    CiStart(Irq ? "another device, nothing of ours pending, on the line" :
                  "another device, nothing of ours pending, polled", Irq);
    OtherPending = 1;
    Dispatch();
    CHECK(Claims == 0, "not claimed");
    CHECK(CiWrites == 0, "nothing written");
    CHECK(!Storm, "no storm");
    CiEnd();

    CiStart(Irq ? "status bits USBINTR does not enable, on the line" :
                  "status bits USBINTR does not enable, polled", Irq);
    left = B_PCD | B_FLR | B_IAA | (Irq ? 0 : (B_USBINT | B_ERR | B_HSE));
    Sts |= left;
    w = CiWrites;
    CHECK(Isr() == RDCU_FALSE, "not ours");
    CHECK(CiWrites == w, "nothing written");
    OtherPending = 1;
    Dispatch();
    CHECK(Claims == 0 && !Storm, "another device's interrupt reaches its handler");
    CHECK((Sts & 0x3F) == left, "the status left for the poll and the unlink wait");
    CiEnd();
}

static void Cause(RDCU_U32 Bits, const char *Name)
{
    unsigned w;
    int i, other = 0, once = 1;

    CiStart(Name, 1);
    Sts |= Bits | B_PCD | B_FLR;
    CHECK(Isr() == RDCU_TRUE, "ours");
    for (i = 0; i < 6; i++) {
        if (Bits & (1UL << i)) {
            once = once && CiAcked[i] == 1;
        } else if (CiAcked[i] != 0) {
            other++;
        }
    }
    CHECK(once, "each enabled cause acknowledged exactly once");
    CHECK(other == 0, "no other status bit acknowledged");
    CHECK(CiIsrWrites == 1, "one write");
    CHECK(!Line(), "the line deasserted");
    CHECK((Sts & (B_PCD | B_FLR)) == (B_PCD | B_FLR), "Port Change Detect and Frame List Rollover left");
    w = CiWrites;
    CHECK(Isr() == RDCU_FALSE, "a second call: not ours");
    CHECK(CiWrites == w, "a second call writes nothing");
    CiEnd();
}

/* the doorbell answered at the Nth stall of the unlink's wait, another
   device interrupting right after */
static int CiAnswerAt, CiStalls;
static int CiAnswerHook(void)
{
    if (IaadWrites > 0 && CiAnswerAt != 0 && ++CiStalls == CiAnswerAt) {
        CiAnswerAt = 0;
        Sts |= STS_IAA;
        OtherPending = 1;
        Dispatch();
    }
    return 0;
}

static void Unlink(int Irq)
{
    USB_DEV *d;
    USB_PIPE p;
    RDCU_U32 t0;

    CiStart(Irq ? "unlink wait, another device interrupts after the answer, on the line" :
                  "unlink wait, another device interrupts after the answer, polled", Irq);
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &p, 0x81, USB_EP_BULK, 512, 0) == USB_OK, "a queue head");
    DoorbellDead = 1;
    IaadWrites = 0;
    CiStalls = 0;
    CiAnswerAt = 3;
    StallHook = CiAnswerHook;
    CiClearCounts();
    t0 = RdcuSvcClockMs();
    UsbClosePipe(&p);
    StallHook = NULL;
    CHECK(IaadWrites == 1 && CiAnswerAt == 0, "the doorbell rung, answered in the wait");
    CHECK(Passes != 0, "another device's interrupt dispatched during the wait");
    CHECK(!Storm, "no storm");
    CHECK(Claims == 0, "the handler does not claim the doorbell's answer");
    CHECK(CiIsrIaaWrites == 0, "the handler does not acknowledge Interrupt on Async Advance");
    CHECK(CiAcked[5] == 1, "the waiter saw the answer and acknowledged it once");
    CHECK((Sts & STS_IAA) == 0, "Interrupt on Async Advance clear after the wait");
    CHECK(RdcuSvcClockMs() - t0 < 20, "the wait ended at the answer, not at its 20 ms bound");
    CHECK(E->Kept == NULL, "proven: nothing kept");
    DoorbellDead = 0;
    d->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CiEnd();
}

static void FatalLogged(void)
{
    CiStart("a host system error taken by the handler, on the line", 1);
    Sts |= B_HSE;
    CHECK(Isr() == RDCU_TRUE, "ours");
    Deferred();
    CHECK(Hc->Failed && CiCount("host system error (status") == 1, "logged by the poll");
    Deferred();
    CHECK(CiCount("host system error (status") == 1, "once");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CiEnd();
}

static void AllOnes(int Irq)
{
    unsigned r, w;

    CiStart(Irq ? "all ones, on the line" : "all ones, polled", Irq);
    Sts |= B_USBINT;
    Gone = 1;
    CHECK(Isr() == RDCU_FALSE, "not ours");
    CHECK(CiWrites == 0, "nothing written by the handler");
    Deferred();
    CHECK(Hc->Removed, "the poll marks the controller removed");
    /* and kept, in the same hold (design record 0041, question 202) */
    CHECK(Hc->DmaKept, "the poll marks the controller kept");
    CHECK(CiCount("controller gone") == 1, "logged once");
    r = CiReads;
    w = CiWrites;
    Deferred();
    Deferred();
    CHECK(Isr() == RDCU_FALSE, "not ours after");
    CHECK(CiReads == r && CiWrites == w, "the controller left alone after");
    CHECK(CiCount("controller gone") == 1 && CiCount("host system error") == 0, "nothing more logged");
    CHECK(EhciPortStatus(Hc, 1) == 0, "its ports read as empty");
    CHECK(StopIt(RDCU_FALSE) == RDCU_FALSE, "the stop not proven");
    CiEnd();
}

static ULONG Completed;
static ULONG OffsAtDone;
static void Done(USB_XFER *X)
{
    (void)X;
    Completed++;
    OffsAtDone = (ULONG)Host.BusMasterOffs;
}

static USB_XFER X1, X2, X3;
static ULONG CiPages[2] = { 0x300, 0x301 };

/* a high speed device on port 1, presented to the host, its default pipe
   and a bulk IN pipe open, port 1 reading it connected and enabled */
static USB_DEV *CiDevice(USB_PIPE *P2)
{
    USB_DEV *d = MkCtlDev();

    d->Port = 1;
    d->RootPort = 1;
    d->Presented = 1;
    Hc->RootDev[1] = d;
    Portsc[1] = PORT_CCS | PORT_PED | PORT_PP;
    CHECK(d->Ep0.Opened && d->Ep0.HcPriv != NULL, "endpoint 0 opened");
    memset(P2, 0, sizeof(*P2));
    CHECK(OpenEp(d, P2, 0x81, USB_EP_BULK, 512, 0) == USB_OK && P2->HcPriv != NULL, "a bulk endpoint opened");
    Completed = 0;
    return d;
}

/* all ones once, then the registers answer again, the port connected */
static void Comeback(int Irq)
{
    USB_DEV *d;
    USB_PIPE p2;
    unsigned r, w;
    int n;

    CiStart(Irq ? "all ones once, then the registers back, on the line" :
                  "all ones once, then the registers back, polled", Irq);
    d = CiDevice(&p2);
    memset(&X1, 0, sizeof(X1));
    X1.Pipe = &d->Ep0;
    X1.Complete = Done;
    CHECK(UsbSubmit(&X1) == USB_OK && X1.Busy, "a transfer outstanding on endpoint 0");

    Gone = 1;
    Deferred();
    CHECK(Hc->Removed, "the poll marks the controller removed");
    Gone = 0;
    Sts |= B_USBINT | B_HSE;
    r = CiReads;
    w = CiWrites;
    n = Host.Absents;
    CHECK(EhciPortStatus(Hc, 1) == 0, "its port reads empty, though connected again");
    CHECK(Isr() == RDCU_FALSE, "the handler: not ours");
    memset(&X2, 0, sizeof(X2));
    X2.Pipe = &p2;
    X2.Length = 512;
    X2.Phys = 0x10000;
    X2.DirIn = 1;
    CHECK(UsbSubmit(&X2) == USB_ERR_NODEV && !X2.Busy, "a new submission refused");
    /* the removal told: the cancel word gone, so that the host stops the
       controller, gone, and the stop and the close detach its devices */
    CHECK(Host.Cancel == RDCU_CANCEL_GONE, "the host told the controller gone");
    Deferred();
    Work();
    CHECK(StopIt(RDCU_TRUE) == RDCU_FALSE && !Hc->Running, "stopped, gone, not proven");
    UsbClosePipe(&p2);
    CiClosed();
    CHECK(Hc->RootDev[1] == NULL && !d->InUse, "the device removed");
    CHECK(Host.Absents > n, "the change reported to the host");
    CHECK(!X1.Busy && X1.Status == USB_ERR_ABORTED && Completed == 1,
          "its outstanding transfer ended as aborted");
    CHECK(!d->Ep0.Opened, "endpoint 0 closed");
    CHECK(Hc->DmaKept && FhDmaLive > 0,
          "release keeps the memory of a controller whose halt cannot be read (record 0016)");
    CHECK(CiReads == r && CiWrites == w, "no register touched after the removal: no doorbell, no stop");
    CiEnd();
}

/* a fatal controller error marks the controller failed: logged once,
   masked, halted (or kept), its transfers ended with USB_ERR_IO, its ports
   empty, new transfers refused, no recovery (record 0018) */
static void FailCase(int Irq, int Stuck)
{
    USB_DEV *d;
    USB_PIPE p2;
    int dma;

    HaltNever = 0;
    CiStart(Irq ? (Stuck ? "a fatal error, on the line, the halt never seen" : "a fatal error, on the line") :
                  (Stuck ? "a fatal error, polled, the halt never seen" : "a fatal error, polled"), Irq);
    d = CiDevice(&p2);
    memset(&X1, 0, sizeof(X1));
    X1.Pipe = &d->Ep0;
    X1.Complete = Done;
    memset(&X2, 0, sizeof(X2));
    X2.Pipe = &p2;
    X2.Length = 512;
    X2.Pfn = CiPages;
    X2.DirIn = 1;
    X2.Complete = Done;
    CHECK(UsbSubmit(&X1) == USB_OK && UsbSubmit(&X2) == USB_OK, "two transfers outstanding");
    CHECK(!Retained(&X1) && !Retained(&X2), "neither retained while on its pipe (record 0036)");

    HaltNever = Stuck;
    if (Stuck) {
        /* the halt at the host's request not seen first: DmaKept set with
           both transfers still on their pipes, which the failure then ends
           (record 0036) */
        CHECK(RdcuCoreEhci.CtlHalt(Ctl) == RDCU_FALSE && Hc->DmaKept, "the halt at the host's request not seen: kept");
        CHECK(X1.Busy && X2.Busy && !Retained(&X1) && !Retained(&X2), "DmaKept alone: neither retained");
    }
    Sts |= B_HSE;
    if (Irq) {
        Dispatch();
        CHECK(!Storm, "no storm");
    }
    Deferred();
    CHECK(Hc->Failed, "the controller marked failed");
    CHECK(CiCount("controller failed") == 1, "logged once");
    CHECK(Intr == 0, "its interrupts masked");
    CHECK(!(Cmd & CMD_RS), "stopped");
    CHECK(!X1.Busy && X1.Status == USB_ERR_IO, "the transfer on endpoint 0 ended with USB_ERR_IO");
    if (!Stuck) {
        CHECK(!Hc->DmaKept, "halted: not kept");
        CHECK(!X2.Busy && X2.Status == USB_ERR_IO && Completed == 2, "both transfers ended, each callback run once");
        CHECK(!Retained(&X1) && !Retained(&X2), "neither retained (record 0036)");
    } else {
        CHECK(Hc->DmaKept && CiCount("after the error; its memory kept") == 1, "the halt not seen: kept, logged");
        CHECK(X2.Busy && Completed == 1, "the transfer on client pages held, not ended");
        CHECK(Retained(&X2) && !Retained(&X1), "the held transfer retained, the ended one not (record 0036)");
    }
    memset(&X3, 0, sizeof(X3));
    X3.Pipe = &d->Ep0;
    CHECK(UsbSubmit(&X3) == USB_ERR_NODEV && !X3.Busy, "a new transfer refused");
    CHECK(EhciPortStatus(Hc, 1) == 0, "its port reads empty, though connected");
    Sts |= B_HSE;
    Deferred();
    CHECK(CiCount("controller failed") == 1 && Completed == (ULONG)(Stuck ? 1 : 2), "a later poll does nothing more");
    Work();
    CHECK(Hc->RootDev[1] == NULL && !d->InUse, "the device removed by the worker");
    UsbClosePipe(&p2);
    CHECK(StopIt(RDCU_FALSE) == (Stuck ? RDCU_FALSE : RDCU_TRUE) && !Hc->Running, "stopped at the stop");
    dma = FhDmaLive;
    CiClosed();
    if (!Stuck) {
        CHECK(FhDmaLive == 0, "released");
    } else {
        CHECK(Hc->DmaKept && FhDmaLive == dma && FhDmaLive > 0, "the release refuses it");
    }
    CHECK(!Stuck || Retained(&X2), "still retained after the stop and the release");
    HaltNever = 0;
    CiEnd();
}

/* ---- The interrupt switch (design record 0052; record 0049, section 5.2) --- */

static void CiGoDead(RDCU_HOST *HostArg)
{
    (void)HostArg;
    FhBeforeIrqSync = NULL;
    Gone = 1;
}

static RDCU_U32 CiPending(void)
{
    OS_IRQL irql = HsLock(Hc);
    RDCU_U32 r = HsIrqSync(Hc, WatchPendingLook, Hc);

    HsUnlock(Hc, irql);
    return r;
}

static void Switch(void)
{
    unsigned w;

    CiStart("the switch refused: polled at the start", 0);
    w = CiWrites;
    CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_E_PARAM && Intr == 0 && CiWrites == w,
          "RDCU_E_PARAM, nothing written");
    CHECK(Isr() == RDCU_FALSE, "the handler claims nothing");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CiEnd();

    CiStart("the switch off with causes pending", 1);
    Sts |= B_USBINT | B_ERR;
    w = CiWrites;
    CHECK(CiPending() == 1 && CiWrites == w, "pending, nothing written");
    CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK, "RDCU_OK");
    CHECK(Intr == 0 && !Hc->Irq.Live && !E->IrqEnable, "USBINTR 0, not live");
    Deferred();
    CHECK(CiAcked[0] == 1 && CiAcked[1] == 1 && (Sts & (B_USBINT | B_ERR)) == 0, "the poll acknowledged the causes");
    CHECK(Isr() == RDCU_FALSE, "the handler claims nothing after");

    Case = "the switch on with a cause pending";
    Sts |= B_USBINT;
    CiClearCounts();
    CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_OK && Hc->Irq.Live, "RDCU_OK, live");
    CHECK(Intr == STS_INTR && Line(), "USBINTR set: the line raised at once");
    Dispatch();
    CHECK(Claims == 1 && CiAcked[0] == 1 && !Line(), "claimed by the handler");

    Case = "the switch refused: all ones inside the section";
    CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK, "moved to polling");
    FhBeforeIrqSync = CiGoDead;
    CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_LINE) != RDCU_OK && !Hc->Irq.Live, "refused, not live");
    FhBeforeIrqSync = NULL;
    CHECK(CiPending() == 0, "all ones: not pending");
    Gone = 0;
    CHECK(Intr == 0, "nothing enabled");
    CiEnd();
}

/* ---- The stop and the doorbell (design record 0016) ------------------------ */

static USB_DEV *Dv;
static USB_PIPE Pa, Pb;

/* a high speed device with two bulk IN pipes, opened */
static void TwoPipes(void)
{
    Dv = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    memset(&Pa, 0, sizeof(Pa));
    memset(&Pb, 0, sizeof(Pb));
    CHECK(OpenEp(Dv, &Pa, 0x81, USB_EP_BULK, 512, 0) == USB_OK && Pa.HcPriv != NULL, "a bulk pipe opened");
    CHECK(OpenEp(Dv, &Pb, 0x82, USB_EP_BULK, 512, 0) == USB_OK && Pb.HcPriv != NULL, "a second bulk pipe opened");
}

/* the descriptors a bulk queue head gives back: its qTDs and itself */
static unsigned QhFrees(USB_PIPE *P)
{
    EQH *q = (EQH *)P->HcPriv;

    return q != NULL ? (unsigned)q->NTd + 1 : 0;
}

/* transfer 0 on client pages on Pa, transfer 1 on a contiguous buffer on Pb */
static void Outstanding(void)
{
    CHECK(Submit(0, &Pa, 1) == USB_OK && Xf[0].Busy, "a transfer on client pages outstanding");
    CHECK(Submit(1, &Pb, 0) == USB_OK && Xf[1].Busy, "a transfer on a contiguous buffer outstanding");
    CHECK(!Retained(&Xf[0]) && !Retained(&Xf[1]), "neither retained while on its pipe (record 0036)");
}

static void Answered(void)
{
    unsigned frees, f0;

    CiStart("the doorbell answered at a pipe's close", 0);
    TwoPipes();
    frees = QhFrees(&Pa) + QhFrees(&Pb);
    f0 = DmaFrees;
    UsbClosePipe(&Pa);
    UsbClosePipe(&Pb);
    CHECK(IaadWrites == 2, "the doorbell rung for each");
    CHECK(DmaFrees - f0 == frees, "both queue heads freed");
    CHECK(E->Kept == NULL && CiCount("no answer") == 0, "nothing kept");
    Dv->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE && !Hc->DmaKept, "the stop proven");
    CHECK(!(Cmd & CMD_RS), "Run/Stop clear");
    CiClosed();
    CHECK(FhDmaLive == 0 && !E->Started, "released");
    CiEnd();
}

static void UnansweredClose(void)
{
    RDCU_U32 t0;
    unsigned frees, f0;

    CiStart("the doorbell not answered at a pipe's close", 0);
    TwoPipes();
    DoorbellDead = 1;
    t0 = RdcuSvcClockMs();
    f0 = DmaFrees;
    UsbClosePipe(&Pa);
    CHECK(RdcuSvcClockMs() - t0 >= 20, "the wait ran to its bound");
    CHECK(DmaFrees == f0, "its queue head not freed");
    CHECK(Pa.HcPriv == NULL && E->Kept != NULL, "kept");
    CHECK(CiCount("no answer to the doorbell") == 1, "logged once");
    DoorbellDead = 0;
    frees = QhFrees(&Pb);
    UsbClosePipe(&Pb);
    CHECK(DmaFrees - f0 == frees, "the next, answered, freed");
    Dv->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE && !Hc->DmaKept, "the halt seen: the stop proven");
    f0 = DmaFrees;
    CiClosed();
    CHECK(FhDmaLive == 0 && E->Kept == NULL && DmaFrees - f0 > frees, "released, the kept queue head freed with the rest");
    CiEnd();
}

static void UnansweredCancel(int HaltSeen)
{
    unsigned r, w, o, f0;
    int dma;

    CiStart(HaltSeen ? "the doorbell not answered at a cancel, the halt seen" :
                       "the doorbell not answered at a cancel, the halt never seen", 0);
    TwoPipes();
    Outstanding();
    DoorbellDead = 1;
    f0 = DmaFrees;
    UsbCancelPipe(&Pa);
    UsbCancelPipe(&Pb);
    CHECK(Xf[0].Busy && XfDone[0] == 0, "the transfer on client pages held: busy, no callback");
    CHECK(Pa.Cur == NULL && Pa.Tail == NULL, "and off its pipe");
    CHECK(!Xf[1].Busy && Xf[1].Status == USB_ERR_ABORTED, "the transfer on a contiguous buffer ended as aborted");
    CHECK(Retained(&Xf[0]) && !Retained(&Xf[1]), "the held transfer retained, the ended one not (record 0036)");
    CHECK(Pa.HcPriv == NULL && Pb.HcPriv == NULL && DmaFrees == f0, "both queue heads kept");
    Deferred();
    CHECK(XfDone[1] == 1 && XfDone[0] == 0, "the ended one called back at the deferred run, the held one not");
    CHECK(CiCount("no answer to the doorbell") == 2 && CiCount("1 transfer(s) on client pages") == 1,
          "logged, the held transfer counted");
    CHECK(Submit(2, &Pa, 1) == USB_ERR_NODEV && !Xf[2].Busy && Pa.Cur == NULL, "a later transfer on the pipe refused");
    Deferred();
    CHECK(Xf[0].Busy && XfDone[0] == 0, "still held after a poll");
    CHECK(Retained(&Xf[0]), "still retained after a poll");
    UsbClosePipe(&Pa);
    UsbClosePipe(&Pb);
    Dv->InUse = 0;
    CHECK(DmaFrees == f0, "closing the pipes frees nothing");

    HaltNever = !HaltSeen;
    w = CiWrites;
    o = CiOtherWrites;
    if (HaltSeen) {
        CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE && !Hc->DmaKept, "the stop proven");
        CHECK(!Xf[0].Busy && Xf[0].Status == USB_ERR_ABORTED, "the held transfer ended as aborted at the halt");
        CHECK(!Retained(&Xf[0]), "ended at the halt: no longer retained");
        CHECK(CiCount("1 held transfer(s) ended") == 1, "logged");
        CiClosed();
        CHECK(XfDone[0] == 1, "its callback run once");
        CHECK(FhDmaLive == 0 && E->Kept == NULL && DmaFrees - f0 > QhFrees(&Pa), "released, the kept queue heads freed with the rest");
        CiEnd();
        return;
    }
    CHECK(StopIt(RDCU_FALSE) == RDCU_FALSE && Hc->DmaKept && !Hc->Running, "the stop not proven");
    CHECK(CiWrites > w && CiOtherWrites == o, "only the halt written: USBCMD, after the mask of USBINTR");
    CHECK(CiCount("did not halt at the stop") == 1, "logged");
    CHECK(Xf[0].Busy && XfDone[0] == 0, "the transfer still held");
    CHECK(Retained(&Xf[0]), "and retained on the kept controller");
    r = CiReads;
    w = CiWrites;
    dma = FhDmaLive;
    CiClosed();
    RdcuCoreEhci.CtlRelease(Ctl);
    CHECK(DmaFrees == f0 && FhDmaLive == dma && E->Started, "the release refuses it, twice: nothing freed");
    CHECK(CiReads == r && CiWrites == w, "the release reads and writes nothing of it");
    HaltNever = 0;
    CHECK(EhciRelease(Hc) == USB_ERR_DMAKEPT && DmaFrees == f0, "halted since: still kept");
    Deferred();
    CHECK(Xf[0].Busy && XfDone[0] == 0, "and the transfer still held");
    CHECK(Retained(&Xf[0]), "and retained");
    CiEnd();
}

/* a synchronous request on a contiguous buffer outside retention (record
   0045, section 5): ended by its cancel while the queue head it was on is
   kept; then an asynchronous one on a contiguous buffer and one on client
   pages */
static void UnansweredContiguous(void)
{
    USB_DEV *d;
    static UCHAR buf[64];
    ULONG got = 1;
    int rc, kicks;

    CiStart("the doorbell not answered at a synchronous transfer's cancel, a contiguous buffer", 0);
    d = MkCtlDev();
    Hc->RootDev[1] = d;
    CHECK(d->Ep0.Opened, "endpoint 0 opened");
    DeferOn = 1;
    DoorbellDead = 1;
    CiBound = RdcuSvcClockMs() + 10000;
    rc = UsbControl(d, USB_RT_IN, USB_REQ_GET_DESCRIPTOR, USB_DT_DEVICE << 8, 0, 18, buf, 100, &got);
    CiBound = 0;
    CHECK(rc == USB_ERR_TIMEOUT && got == 0, "its transfer ended by the cancel: USB_ERR_TIMEOUT, nothing moved");
    CHECK(d->Ep0.Cur == NULL && d->Ep0.Tail == NULL, "nothing left on the pipe");
    CHECK(d->Ep0.HcPriv == NULL && E->Kept != NULL, "its queue head kept");
    CHECK(E->Held == NULL && CiCount("0 transfer(s) on client pages") == 1, "nothing held");
    DeferOn = 0;

    Case = "the doorbell not answered at a cancel, a contiguous buffer and client pages";
    memset(&Pa, 0, sizeof(Pa));
    memset(&Pb, 0, sizeof(Pb));
    CHECK(OpenEp(d, &Pb, 0x82, USB_EP_BULK, 512, 0) == USB_OK, "a bulk pipe");
    CHECK(Submit(1, &Pb, 0) == USB_OK && Xf[1].Busy, "a transfer on a contiguous buffer outstanding");
    kicks = Host.Kicks;
    UsbCancelPipe(&Pb);
    CHECK(!Xf[1].Busy && Xf[1].Status == USB_ERR_ABORTED && Xf[1].Actual == 0, "ended as aborted before the cancel returned");
    CHECK(Host.Kicks > kicks && XfDone[1] == 0, "its callback asked of the deferred run");
    Deferred();
    CHECK(XfDone[1] == 1, "its callback run by it");
    CHECK(!Retained(&Xf[1]), "not retained");
    CHECK(Pb.HcPriv == NULL && CiCount("0 transfer(s) on client pages") == 2, "its queue head kept with nothing held");
    CHECK(OpenEp(d, &Pa, 0x83, USB_EP_BULK, 512, 0) == USB_OK, "a second bulk pipe");
    CHECK(Submit(0, &Pa, 1) == USB_OK && Xf[0].Busy, "a transfer on client pages outstanding");
    UsbCancelPipe(&Pa);
    CHECK(Xf[0].Busy && XfDone[0] == 0 && Pa.Cur == NULL, "held: busy, off its pipe, no callback");
    CHECK(Retained(&Xf[0]) && E->Held == &Xf[0], "and retained");
    CHECK(CiCount("1 transfer(s) on client pages") == 1, "logged, counted");
    UsbClosePipe(&Pa);
    UsbClosePipe(&Pb);
    DoorbellDead = 0;
    d->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CiEnd();
}

static void HaltedOnItsOwn(void)
{
    unsigned frees, f0;

    CiStart("a controller halted on its own before the doorbell", 0);
    TwoPipes();
    DoorbellDead = 1;
    Sts |= STS_HALTED;
    frees = QhFrees(&Pa);
    f0 = DmaFrees;
    UsbClosePipe(&Pa);
    CHECK(IaadWrites == 0, "the doorbell not rung, the schedule idle");
    CHECK(DmaFrees - f0 == frees && CiCount("no answer") == 0, "proven: freed");
    DoorbellDead = 0;
    UsbClosePipe(&Pb);
    Dv->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CiEnd();

    CiStart("a controller that halts during the doorbell's wait", 0);
    TwoPipes();
    DoorbellDead = 1;
    CiHaltAtDoorbell = 1;
    frees = QhFrees(&Pa);
    f0 = DmaFrees;
    UsbClosePipe(&Pa);
    CHECK(IaadWrites == 1, "the doorbell rung");
    CHECK(DmaFrees - f0 == frees && CiCount("no answer") == 0, "halted: proven, freed");
    DoorbellDead = 0;
    CiHaltAtDoorbell = 0;
    UsbClosePipe(&Pb);
    Dv->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CiEnd();
}

static void GoneDuringDoorbell(void)
{
    unsigned f0;

    CiStart("a controller that reads all ones during the doorbell's wait", 0);
    TwoPipes();
    Outstanding();
    CiDeadAtDoorbell = 1;
    f0 = DmaFrees;
    UsbCancelPipe(&Pa);
    CHECK(IaadWrites == 1 && CiWritesDead == 0, "nothing written to it after it went");
    CHECK(Xf[0].Busy && XfDone[0] == 0 && DmaFrees == f0, "kept, the transfer on client pages held");
    CHECK(Retained(&Xf[0]), "retained (record 0036)");
    CHECK(StopIt(RDCU_FALSE) == RDCU_FALSE && Hc->DmaKept, "the stop not proven: kept");
    CHECK(CiWritesDead == 0, "the stop writes nothing to it");
    UsbClosePipe(&Pa);
    UsbClosePipe(&Pb);
    Dv->InUse = 0;
    CiClosed();
    CHECK(DmaFrees == f0, "the release frees nothing");
    CiEnd();
}

static void RemovedController(void)
{
    unsigned r, w, f0;

    CiStart("a controller marked removed", 0);
    TwoPipes();
    Outstanding();
    Xf[0].Complete = Done;
    Completed = 0;
    OffsAtDone = 0;
    CiFenceOf = &Xf[0];
    Hc->Removed = 1;
    r = CiReads;
    w = CiWrites;
    Host.BusMasterAnswer = RDCU_OK;
    f0 = DmaFrees;
    UsbCancelPipe(&Pa);
    CHECK(!Xf[0].Busy && Xf[0].Status == USB_ERR_ABORTED, "its transfer on client pages ended, not held");
    CHECK(!Retained(&Xf[0]), "fenced: not retained (record 0036)");
    CHECK(Xf[1].Busy && !Retained(&Xf[1]), "the other, still on its pipe, not retained");
    CHECK(Host.BusMasterOffs == 1 && CiFenceBusy == 1, "fenced once, before the transfer ended (record 0018)");
    Deferred();
    CHECK(Completed == 1 && OffsAtDone == 1, "its callback run once, after the fence");
    CHECK(CiCount("bus mastering turned off") == 1, "the fence logged");
    UsbClosePipe(&Pa);
    UsbClosePipe(&Pb);
    Dv->InUse = 0;
    CHECK(DmaFrees == f0, "its queue heads kept");
    CHECK(CiCount("no answer") == 0, "nothing logged for the doorbell");
    CHECK(StopIt(RDCU_FALSE) == RDCU_FALSE && Hc->DmaKept, "the stop not proven: kept");
    CHECK(CiCount("removed at the stop") == 1, "logged");
    CiClosed();
    CHECK(DmaFrees == f0, "the release frees nothing");
    CHECK(CiReads == r && CiWrites == w, "no register touched");
    CHECK(CiCoreFences == 1, "fenced once only by the core");
    CiEnd();
}

/* a removed controller whose host cannot turn bus mastering off: its
   transfer on client pages held, as for a doorbell not answered (record
   0018) */
static void RemovedNotFenced(void)
{
    CiStart("a controller marked removed, the host unable to fence it", 0);
    TwoPipes();
    Outstanding();
    Hc->Removed = 1;
    Host.BusMasterAnswer = RDCU_E_FAILED;
    UsbCancelPipe(&Pa);
    UsbCancelPipe(&Pb);
    CHECK(Host.BusMasterOffs == 1, "the fence asked once");
    CHECK(Xf[0].Busy && Pa.Cur == NULL, "the transfer on client pages held, off its pipe");
    CHECK(!Xf[1].Busy && Xf[1].Status == USB_ERR_ABORTED, "the transfer on a contiguous buffer ended as aborted");
    CHECK(Retained(&Xf[0]) && !Retained(&Xf[1]), "the held transfer retained, the ended one not (record 0036)");
    CHECK(CiCount("could not be turned off") == 1, "logged once");
    UsbClosePipe(&Pa);
    UsbClosePipe(&Pb);
    Dv->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_FALSE && Hc->DmaKept, "kept at the stop");
    Deferred();
    CHECK(Xf[0].Busy, "still held");
    CHECK(Retained(&Xf[0]), "still retained");
    CiEnd();
}

/* a removed controller's interrupt pipe with a transfer on client pages:
   its periodic queue head goes the way an asynchronous one does, fenced
   before the transfer ends, held on a refusal, kept at the close (record
   0018) */
static void RemovedInterrupt(int Fenced)
{
    USB_PIPE pi;
    unsigned f0;

    CiStart(Fenced ? "a controller marked removed, a transfer on client pages on an interrupt pipe, fenced" :
                     "a controller marked removed, a transfer on client pages on an interrupt pipe, not fenced", 0);
    Dv = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    memset(&pi, 0, sizeof(pi));
    CHECK(OpenEp(Dv, &pi, 0x83, USB_EP_INTERRUPT, 64, 4) == USB_OK && pi.HcPriv != NULL, "an interrupt pipe opened");
    CHECK(Submit(2, &pi, 1) == USB_OK && Xf[2].Busy, "a transfer on client pages outstanding on it");
    Xf[2].Complete = Done;
    CiFenceOf = &Xf[2];
    Hc->Removed = 1;
    Host.BusMasterAnswer = Fenced ? RDCU_OK : RDCU_E_FAILED;
    Completed = 0;
    OffsAtDone = 0;
    f0 = DmaFrees;
    UsbCancelPipe(&pi);
    CHECK(Host.BusMasterOffs == 1, "the fence asked once");
    if (Fenced) {
        CHECK(!Xf[2].Busy && Xf[2].Status == USB_ERR_ABORTED, "the transfer ended as aborted");
        CHECK(CiFenceBusy == 1, "after the fence");
        CHECK(!Retained(&Xf[2]), "not retained (record 0036)");
        Deferred();
        CHECK(Completed == 1 && OffsAtDone == 1, "its callback run once, after the fence");
    } else {
        CHECK(Xf[2].Busy && Completed == 0 && pi.Cur == NULL, "the transfer held, off its pipe");
        CHECK(Retained(&Xf[2]), "retained (record 0036)");
    }
    UsbClosePipe(&pi);
    CHECK(DmaFrees == f0, "its queue head kept, not freed");
    Dv->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_FALSE, "the stop not proven");
    CiEnd();
}

/* a poll marks the controller removed during the periodic unlink's 2 ms
   wait: the queue head is not proven free by that wait (record 0018,
   section 3.3) */
static void RemovedDuringUnlink(void)
{
    USB_PIPE pi;
    unsigned f0;

    CiStart("a removal marked during an interrupt pipe's unlink", 0);
    Dv = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    memset(&pi, 0, sizeof(pi));
    CHECK(OpenEp(Dv, &pi, 0x83, USB_EP_INTERRUPT, 64, 4) == USB_OK, "an interrupt pipe opened");
    CHECK(Submit(2, &pi, 1) == USB_OK && Xf[2].Busy, "a transfer on client pages outstanding on it");
    Host.BusMasterAnswer = RDCU_E_FAILED;
    f0 = DmaFrees;
    CiRemoveInWait = 1;
    UsbCancelPipe(&pi);
    CHECK(CiRemoveInWait == 0 && Hc->Removed, "marked removed during the wait");
    CHECK(Host.BusMasterOffs == 1, "the fence asked");
    CHECK(Xf[2].Busy && XfDone[2] == 0 && pi.Cur == NULL, "the transfer held, off its pipe");
    CHECK(Retained(&Xf[2]), "retained (record 0036)");
    UsbClosePipe(&pi);
    CHECK(DmaFrees == f0, "its queue head kept, not freed");
    Dv->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_FALSE, "the stop not proven");
    CiEnd();
}

static void NotStarted(void)
{
    unsigned f0;

    CiFresh("a controller that does not start", 0);
    StartRunHeld = 1;
    CHECK(StartIt() == RDCU_E_IO && !Hc->Running, "the start fails");
    CHECK(CiCount("did not start") == 1, "logged");
    CHECK(CiBmeAtReset == 1 && CiBmeAtRun == 1 && !(Host.Pci[4] & 4), "bus mastering on for the run, off again after the failure");
    CHECK(!(Cmd & CMD_RS), "Run/Stop cleared before the failure");
    CHECK(!Hc->DmaKept, "halted: not kept");
    StartRunHeld = 0;
    CiClosed();
    CHECK(FhDmaLive == 0, "released");
    CiEnd();

    CiFresh("a controller that goes as the start times out", 0);
    StartRunHeld = 1;
    CiDeadAtMs = RdcuSvcClockMs() + 50;
    CHECK(StartIt() != RDCU_OK && !Hc->Running, "the start fails");
    CHECK(CiWritesDead == 0, "nothing written to it after it went");
    CHECK(Hc->DmaKept && CiCount("did not halt") == 1, "kept, logged");
    f0 = DmaFrees;
    CiClosed();
    CHECK(DmaFrees == f0 && FhDmaLive > 0, "the release frees nothing");
    StartRunHeld = 0;
    CiEnd();
}

/* CONFIGFLAG at the stop (design record 0040, section 2): written 0 only
   where HCSPARAMS names companions to route the ports to; a controller with
   none keeps it at 1, halted all the same, its schedules off; one whose
   halt is not seen, or marked removed, has it left as it was */
static void ConfigFlagAtStop(void)
{
    int w, k;

    CiFresh("CONFIGFLAG at the stop, no companion controller", 0);
    CiNoCompanion = 1;
    CHECK(StartIt() == RDCU_OK && !E->HasCompanions, "started, no companion named");
    CHECK(CfgFlag == 1 && CfgFlagWrites == 1 && CfgFlagRs == 1, "the start set CONFIGFLAG, once it ran");
    w = CfgFlagWrites;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE && !Hc->DmaKept, "halted: the stop proven");
    CHECK(CfgFlag == 1 && CfgFlagWrites == w, "CONFIGFLAG not written, still 1");
    CHECK(!(Cmd & (CMD_RS | CMD_PSE | CMD_ASE)) && (Sts & STS_HALTED) && !Hc->Running,
          "halted all the same, both schedules off: the ports kept, not served");
    CHECK(CiCount("CONFIGFLAG kept at 1") == 1, "logged once");
    CiClosed();
    CHECK(FhDmaLive == 0, "released");
    CHECK(StartIt() == RDCU_OK && Hc->Running && CfgFlag == 1, "started again");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE && CfgFlag == 1, "stopped again, CONFIGFLAG still 1");
    CiClosed();
    CHECK(FhDmaLive == 0, "released again");
    CiEnd();

    CiStart("CONFIGFLAG at the stop, one companion controller", 0);
    CHECK(CfgFlag == 1 && E->HasCompanions, "the start set CONFIGFLAG");
    w = CfgFlagWrites;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE && !Hc->DmaKept, "halted: the stop proven");
    CHECK(CfgFlag == 0 && CfgFlagWrites == w + 1, "CONFIGFLAG written 0, the ports routed to the companion");
    CHECK(CiCount("CONFIGFLAG kept") == 0, "nothing logged of it");
    CiEnd();

    for (k = 0; k < 2; k++) {
        CiFresh(k ? "CONFIGFLAG at a stop whose halt is not seen, one companion" :
                    "CONFIGFLAG at a stop whose halt is not seen, no companion", 0);
        CiNoCompanion = !k;
        CHECK(StartIt() == RDCU_OK, "started");
        HaltNever = 1;
        w = CfgFlagWrites;
        CHECK(StopIt(RDCU_FALSE) == RDCU_FALSE && Hc->DmaKept, "kept");
        CHECK(CfgFlag == 1 && CfgFlagWrites == w, "CONFIGFLAG left as it was, with or without companions");
        HaltNever = 0;
        CiEnd();
    }

    CiStart("CONFIGFLAG at the stop of a controller marked removed", 0);
    w = (int)CiWrites;
    Hc->Removed = 1;
    CHECK(StopIt(RDCU_FALSE) == RDCU_FALSE && Hc->DmaKept, "kept");
    CHECK((int)CiWrites == w && CfgFlag == 1, "nothing written, CONFIGFLAG with it");
    CiEnd();
}

/* the firmware left the controller running: Run/Stop and the asynchronous
   schedule set, HCHalted clear (record 0016, section 9) */
static void CiFoundRunning(const char *Name)
{
    CiFresh(Name, 0);
    Cmd = CMD_RS | CMD_ASE;
    Sts = 0;
}

/* Bus mastering seen on at a DMA allocation of the start (FhDmaHook) */
static int CiBmeAtDma;

static void CiDmaBme(int Live)
{
    (void)Live;
    if (Host.Pci[4] & 4) {
        CiBmeAtDma = 1;
    }
}

static void StartHalt(void)
{
    unsigned f0;

    CiFoundRunning("a controller found running that halts");
    CiBmeAtDma = 0;
    FhDmaHook = CiDmaBme;
    CHECK(StartIt() == RDCU_OK && Hc->Running && !Hc->DmaKept, "started, not kept");
    CHECK(ResetWrites == 1, "reset once, after the halt");
    CHECK(CiBmeAtReset == 1 && CiBmeAtRun == 1 && (Host.Pci[4] & 4), "bus mastering turned on after the halt, before the reset");
    CHECK(CiBmeAtHaltWrite == 1, "bus mastering still on at the halt's write, cut only after the halt");
    CHECK(CiBmeAtDma == 0, "bus mastering off while the schedules' memory is made");
    CHECK(CiCount("running as found") == 1 && CiCount("), halted\n") == 1, "logged");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CiEnd();

    CiFoundRunning("a controller found running that never halts");
    HaltNever = 1;
    CHECK(StartIt() == RDCU_E_IO && !Hc->Running, "the start fails");
    CHECK(ResetWrites == 0, "not reset");
    CHECK(CiBmeAtRun == -1 && !(Host.Pci[4] & 4), "bus mastering never turned on, and off");
    CHECK(!(Cmd & CMD_RS), "Run/Stop cleared");
    CHECK(Hc->DmaKept && CiCount("did not halt; not reset, its memory kept") == 1, "kept, logged once");
    f0 = DmaFrees;
    CiClosed();
    CHECK(DmaFrees == f0, "the release frees nothing");
    HaltNever = 0;
    CiEnd();

    CiFoundRunning("a controller found running that goes during the halt's wait");
    HaltNever = 1;
    CiDeadAtMs = RdcuSvcClockMs() + 10;
    CHECK(StartIt() != RDCU_OK && !Hc->Running, "the start fails");
    CHECK(ResetWrites == 0 && CiWritesDead == 0, "not reset, nothing written after it went");
    CHECK(Hc->DmaKept, "kept");
    HaltNever = 0;
    CiEnd();

    CiFresh("a controller that reads all ones at the start's read of USBSTS", 0);
    CiGoneAtSts = 1;
    CHECK(StartIt() == RDCU_E_GONE && !Hc->Running, "refused");
    CHECK(ResetWrites == 0 && CiWritesDead == 0, "not reset, nothing written after it went");
    CHECK(CiCount("controller gone at the start") == 1, "logged");
    CHECK(Hc->DmaKept, "kept: the failed start's stop cannot read its halt");
    CiEnd();
}

/* Run/Stop set again by the worker's write of USBCMD | IAAD from a value
   read before the halt's: at the halt's first stall */
static int CiRaceDone;
static int CiRaceHook(void)
{
    if (!CiRaceDone && Halting) {
        CiRaceDone = 1;
        Cmd |= CMD_RS;
        Sts &= ~STS_HALTED;
    }
    return 0;
}

/* the halt at the host's request, from its shutdown thread while the worker
   is held (RdcuCtlHalt; record 0018, section 7) */
static void HaltAtRequest(void)
{
    USB_DEV *d;
    USB_PIPE p;
    unsigned f0;
    int writes;

    CiStart("halted at the host's request, a transfer on client pages outstanding", 0);
    TwoPipes();
    Outstanding();
    f0 = DmaFrees;
    CHECK(RdcuCoreEhci.CtlHalt(Ctl) == RDCU_TRUE && !Hc->DmaKept, "seen, not kept");
    CHECK(!(Cmd & (CMD_RS | CMD_PSE | CMD_ASE)), "Run/Stop and the schedule enables clear");
    CHECK(Xf[0].Busy && Xf[1].Busy && XfDone[0] == 0 && XfDone[1] == 0, "no transfer ended by the entry");
    CHECK(DmaFrees == f0 && Hc->Running, "nothing freed, Running unchanged");
    CHECK(CiCount("did not halt") == 0, "nothing logged");
    UsbCancelPipe(&Pa);
    UsbCancelPipe(&Pb);
    UsbClosePipe(&Pa);
    UsbClosePipe(&Pb);
    Dv->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop afterwards sees the halt");
    CiEnd();

    CiStart("halted at the host's request, Run/Stop set again by a concurrent write", 0);
    CiRaceDone = 0;
    StallHook = CiRaceHook;
    writes = CmdWrites;
    Halting = 1;
    CHECK(RdcuCoreEhci.CtlHalt(Ctl) == RDCU_TRUE && !(Cmd & CMD_RS), "written clear again, seen");
    Halting = 0;
    StallHook = NULL;
    CHECK(CiRaceDone && CmdWrites == writes + 2, "Run/Stop written clear at each pass that reads it set");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CiEnd();

    CiStart("halted at the host's request between the doorbell's read and write of USBCMD", 0);
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    memset(&p, 0, sizeof(p));
    CHECK(OpenEp(d, &p, 0x81, USB_EP_BULK, 512, 0) == USB_OK, "bulk IN");
    ArmHalt(PT_CMD_READ, 1);
    UsbClosePipe(&p);
    Join();
    CHECK(HaltDone && HaltAnswer == RDCU_TRUE, "the halt made and reported seen");
    CHECK(!(Cmd & (CMD_RS | CMD_PSE | CMD_ASE)), "Run/Stop and the schedule enables clear after the doorbell: the halt not undone");
    d->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    CiEnd();

    CiStart("halted at the host's request, the halt never seen", 0);
    HaltNever = 1;
    CHECK(RdcuCoreEhci.CtlHalt(Ctl) == RDCU_FALSE && Hc->DmaKept, "not seen, kept");
    CHECK(CiCount("did not halt at the host's request") == 1, "logged once");
    CHECK(StopIt(RDCU_FALSE) == RDCU_FALSE, "the stop says so");
    HaltNever = 0;
    CiEnd();

    /* DmaKept alone retains no transfer: one still on its pipe is ended by
       the cancel, its callback run (record 0036) */
    CiStart("halted at the host's request, the halt never seen, transfers outstanding", 0);
    TwoPipes();
    Outstanding();
    HaltNever = 1;
    CHECK(RdcuCoreEhci.CtlHalt(Ctl) == RDCU_FALSE && Hc->DmaKept, "not seen, kept");
    CHECK(Xf[0].Busy && Xf[1].Busy && Pa.Cur == &Xf[0] && Pb.Cur == &Xf[1], "both transfers still on their pipes");
    CHECK(!Retained(&Xf[0]) && !Retained(&Xf[1]), "neither retained: DmaKept alone retains nothing");
    UsbCancelPipe(&Pb);
    Deferred();
    CHECK(!Xf[1].Busy && Xf[1].Status == USB_ERR_ABORTED && XfDone[1] == 1, "the cancel ends the one on a contiguous buffer, its callback run");
    CHECK(!Retained(&Xf[1]), "and it is not retained");
    UsbCancelPipe(&Pa);
    Deferred();
    CHECK(!Xf[0].Busy && Xf[0].Status == USB_ERR_ABORTED && XfDone[0] == 1,
          "the asynchronous schedule read stopped, so the queue head proven free: the one on client pages ended too");
    CHECK(!Retained(&Xf[0]), "and it is not retained");
    UsbClosePipe(&Pa);
    UsbClosePipe(&Pb);
    Dv->InUse = 0;
    HaltNever = 0;
    CiEnd();

    CiStart("halted at the host's request, marked removed", 0);
    Hc->Removed = 1;
    f0 = CiReads + CiWrites;
    CHECK(RdcuCoreEhci.CtlHalt(Ctl) == RDCU_FALSE && Hc->DmaKept && CiReads + CiWrites == f0, "kept, no register touched");
    CiEnd();

    CiFresh("halted at the host's request, never started", 0);
    CHECK(RdcuCoreEhci.CtlHalt(Ctl) == RDCU_TRUE && RegAll == 0, "seen, no register touched");
    CiEnd();
}

/* two EHCI controllers on the core (design record 0041, section 9): the
   second created, started, stopped, released and destroyed through the
   table while the first runs; the first's registers not written by any of
   them, and the first polled on */
static struct RdcuHost Host2;

static void TwoControllers(void)
{
    RDCU_PCI_ID id;
    RDCU_CTL *ctl2 = RDCU_NULL;
    RDCU_START start2;
    RDCU_STARTED started2;
    USB_HC *hc2;
    unsigned w, r;

    CiStart("two controllers, one removed while the other runs", 0);
    memset(Win2, 0, sizeof(Win2));
    Cmd2 = Sts2 = Cf2 = 0;
    Reads2 = Writes2 = 0;
    FhHostInit(&Host2);
    Host2.PciIntxReserved = RDCU_TRUE;
    Host2.Pci[0x04] = 0x06;
    memset(&id, 0, sizeof(id));
    id.Vendor = 0x8086;
    id.Device = 0x293A;
    id.Class = RDCU_PCI_CLASS_EHCI;
    w = CiWrites;
    CHECK(RdcuCoreEhci.CtlCreate(&Host2, &id, &ctl2) == RDCU_OK && ctl2 != RDCU_NULL, "the second created");
    if (ctl2 == RDCU_NULL) {
        CiEnd();
        return;
    }
    hc2 = CTL_HC(ctl2);
    start2 = Start;
    start2.Windows[0].Base = Win2;
    start2.Windows[0].Length = sizeof(Win2);
    memset(&started2, 0, sizeof(started2));
    CHECK(RdcuCoreEhci.CtlStart(ctl2, &start2, &started2) == RDCU_OK && hc2->Running && (Cmd2 & CMD_RS) &&
          Writes2 > 0, "the second started");
    CHECK(RdcuCoreEhci.CtlStop(ctl2, RDCU_FALSE) == RDCU_TRUE && !hc2->Running && !(Cmd2 & CMD_RS),
          "the second stopped, its halt seen");
    RdcuCoreEhci.CtlClose(ctl2);
    RdcuCoreEhci.CtlRelease(ctl2);
    CHECK(!((EHC *)hc2->Priv)->Started && !hc2->DmaKept, "the second released");
    RdcuCoreEhci.CtlDestroy(ctl2);
    CHECK(CiWrites == w, "no register of the first written by the other's start, stop, release or destroy");
    CHECK(Hc->Running && (Cmd & CMD_RS) && !Hc->DmaKept, "the first runs on");
    r = CiReads;
    Deferred();
    CHECK(CiReads > r, "the first polled after");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the first stopped");
    CiEnd();
}

int main(void)
{
    /* each line out at once, so that a run that ends early keeps its readings */
    setvbuf(stdout, NULL, _IONBF, 0);
    NotOurs(1);
    NotOurs(0);
    Cause(B_USBINT, "USB interrupt alone");
    Cause(B_ERR, "USB error interrupt alone");
    Cause(B_HSE, "host system error alone");
    Cause(B_USBINT | B_ERR | B_HSE, "the three enabled causes together");
    Unlink(1);
    Unlink(0);
    FatalLogged();
    AllOnes(1);
    AllOnes(0);
    Comeback(1);
    Comeback(0);
    FailCase(1, 0);
    FailCase(0, 0);
    FailCase(1, 1);
    FailCase(0, 1);
    Switch();
    Answered();
    UnansweredClose();
    UnansweredCancel(1);
    UnansweredCancel(0);
    UnansweredContiguous();
    HaltedOnItsOwn();
    GoneDuringDoorbell();
    RemovedController();
    RemovedNotFenced();
    RemovedInterrupt(1);
    RemovedInterrupt(0);
    RemovedDuringUnlink();
    NotStarted();
    ConfigFlagAtStop();
    StartHalt();
    HaltAtRequest();
    TwoControllers();
    printf("test_ehci_ctirq: %d checks, %d failure(s)\n", Checks, Fails);
    return Fails != 0 ? 1 : 0;
}
