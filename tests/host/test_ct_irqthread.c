/*
 * test_ct_irqthread.c - the shared layer's interrupt switch and the
 * watchdog's pending read against a second thread, on the fake host of
 * the contract (src/common/usbxfer.c: UsbControllerInterrupts,
 * UsbControllerPolled, UsbIrqWatch and the interrupt entry,
 * UsbInterruptController; design record 0052, sections 4, 7 and 12;
 * record 0049, section 5.2): the interim seam's cases of
 * test_irq_thread.c, which no contract suite covers (design record 0056,
 * section 13.4; release 2's task 2.3-2; docs/testing/seam-cases-common.md).
 * The cores' own steps and handlers are their contract suites'; here a
 * model core of the test's own gives the steps (HCD_OPS.IrqStep), the
 * handler and the poll, over a model of a controller with one interrupt
 * cause, one fatal cause, an enable register and a PCI line enable.
 *
 * The test includes src/common/usbxfer.c with the contract's controller
 * lock (RdcuSvcCtlLock and RdcuSvcCtlUnlock) and RdcuSvcIrqSync led
 * through its own functions first, which call the fake's and mark the
 * points at which a case lets the second thread run. The second thread
 * (the deferred run, RdcuCtlDeferred's UsbCtlDeferred, or the host's
 * interrupt handler, RdcuCtlInterrupt's UsbInterruptController) is a fiber
 * of the build host's own (a ucontext elsewhere), as test_ehci_ct.c runs
 * its second thread. Started at the point a case names, it runs until it
 * ends or must wait: for the controller lock while the entry's thread
 * holds it, or, as the handler, while the entry's thread is inside
 * RdcuSvcIrqSync (the exclusion of the interrupt object's lock, which
 * KeSynchronizeExecution gives); the entry's thread then goes on, and the
 * waiting thread runs as soon as what kept it out is let go. So each case
 * reads one interleaving, and a thread kept out is seen not to have ended
 * when the point is left.
 *
 * Cases: the switch on and the switch off with the second thread's poll
 * at each point of the entry, a poll that finds nothing, one that fails
 * the controller and one that finds it gone; a handler in progress when
 * the section of the switch on, of the switch off or of the watchdog's
 * pending read begins, and one that starts inside it; and both threads
 * running with a switch of thread at every point.
 *
 * Built with RDCU_ON_CONTRACT (scripts/test-usb.ps1).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#if !defined(_WIN32)
#define _XOPEN_SOURCE 600
#include <ucontext.h>
#endif
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "fakehost.h"
#include "usbnt.h"

static RDCU_TOKEN TLock(RDCU_HOST *Host);
static void TUnlock(RDCU_HOST *Host, RDCU_TOKEN Token);
static RDCU_U32 TSync(RDCU_HOST *Host, RDCU_IRQ_FN Fn, void *Context);

#define RdcuSvcCtlLock(h)           TLock((h))
#define RdcuSvcCtlUnlock(h, t)      TUnlock((h), (t))
#define RdcuSvcIrqSync(h, f, c)     TSync((h), (f), (c))
#include "../../src/common/usbxfer.c"
#undef RdcuSvcCtlLock
#undef RdcuSvcCtlUnlock
#undef RdcuSvcIrqSync

static int Fails;
static int Checks;
static const char *Case = "";
static char CaseBuf[160];

/* each check names its case whole in brackets, so that an altered copy's
   judge reads the whole name (tests/test-common-seam-mutations.py) */
#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL [%s] %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The second thread ----------------------------------------------- */

static void (*T2Fn)(void);
static int T2Alive;
static int OnT2;
static int CtxMain, CtxT2;

#if defined(_WIN32)
void * __stdcall ConvertThreadToFiber(void *Param);
/* the stack's size a SIZE_T, as wide as a pointer */
void * __stdcall CreateFiber(size_t Stack, void (__stdcall *Start)(void *), void *Param);
void __stdcall SwitchToFiber(void *Fiber);
void __stdcall DeleteFiber(void *Fiber);

static void *MainFiber;
static void *T2Fiber;

static void __stdcall T2Entry(void *Param)
{
    (void)Param;
    T2Fn();
    T2Alive = 0;
    OnT2 = 0;
    CtxT2 = FhContext();
    FhSetContext(CtxMain);
    SwitchToFiber(MainFiber);
}

static void T2Switch(void)
{
    SwitchToFiber(T2Fiber);
}

static void MainSwitch(void)
{
    SwitchToFiber(MainFiber);
}

static void T2Make(void)
{
    if (MainFiber == NULL) {
        MainFiber = ConvertThreadToFiber(NULL);
    }
    T2Fiber = CreateFiber((size_t)262144UL, T2Entry, NULL);
}

static void T2Drop(void)
{
    if (T2Fiber != NULL) {
        DeleteFiber(T2Fiber);
        T2Fiber = NULL;
    }
}
#else
static ucontext_t MainCtx;
static ucontext_t T2Ctx;
static char T2Stack[262144];

static void T2Entry(void)
{
    T2Fn();
    T2Alive = 0;
    OnT2 = 0;
    CtxT2 = FhContext();
    FhSetContext(CtxMain);
    swapcontext(&T2Ctx, &MainCtx);
}

static void T2Switch(void)
{
    swapcontext(&MainCtx, &T2Ctx);
}

static void MainSwitch(void)
{
    swapcontext(&T2Ctx, &MainCtx);
}

static void T2Make(void)
{
    getcontext(&T2Ctx);
    T2Ctx.uc_stack.ss_sp = T2Stack;
    T2Ctx.uc_stack.ss_size = sizeof(T2Stack);
    T2Ctx.uc_link = NULL;
    makecontext(&T2Ctx, T2Entry, 0);
}

static void T2Drop(void)
{
}
#endif

/* to the second thread, each thread with its own context in the fake */
static void ToT2(void)
{
    if (!T2Alive || OnT2) {
        return;
    }
    CtxMain = FhContext();
    FhSetContext(CtxT2);
    OnT2 = 1;
    T2Switch();
}

/* back to the entry's thread */
static void ToMain(void)
{
    CtxT2 = FhContext();
    FhSetContext(CtxMain);
    OnT2 = 0;
    MainSwitch();
}

/* the second thread made, its work fn, not yet run */
static void Spawn(void (*fn)(void), int ctx)
{
    T2Drop();
    T2Fn = fn;
    T2Alive = 1;
    CtxT2 = ctx;
    T2Make();
}

/* the second thread run to its end; one that never ends is a failure */
static void Join(void)
{
    unsigned long n = 0;

    while (T2Alive) {
        if (++n > 100000UL) {
            CHECK(0, "the second thread ended");
            T2Alive = 0;
            break;
        }
        ToT2();
    }
    T2Drop();
}

/* ---- The points ------------------------------------------------------ */

#define P_BEFORE    1   /* about to take the lock (the Nth of the entry) */
#define P_LOCKED    2   /* the Nth lock taken */
#define P_UNLOCKED  3   /* the Nth lock let go */
#define P_SYNC      4   /* inside the exclusion, the step not yet run */
#define P_INTR      5   /* inside the exclusion, the enables just written */
#define P_SYNCED    6   /* out of the exclusion, the lock still held */
#define P_PCION     7   /* the step's PCI line enable written, no lock held */
#define P_PCIOFF    8   /* about to write the PCI line enable off, no lock held */

static int HoldKind, HoldNth;   /* the point to let the second thread go at, once */
static int HeldHit, HeldDone;
static int FreeRun;             /* the second thread let go at every point */
static int MainLocks;           /* the entry's locks so far */
static int LockOwner;           /* 0 free, 1 the entry's thread, 2 the second */
static int LockDepth;
static int T2WaitLock, T2WaitSync;
static int MainInSync;
static int InHandler;           /* the second thread's handler is running */
static int SyncSeen;            /* the entry reached the exclusion while a handler was held */
static int Looking;
static int SeenCore, SeenShared;
static USB_HC *Hc;
static int UseIrq;              /* the model core's live mode */

static const char *PointName(int kind, int nth)
{
    static char b[48];

    switch (kind) {
    case P_BEFORE:      sprintf(b, "before lock %d", nth); break;
    case P_LOCKED:      sprintf(b, "lock %d taken", nth); break;
    case P_UNLOCKED:    sprintf(b, "lock %d let go", nth); break;
    case P_SYNC:        return "inside the exclusion, before the step";
    case P_INTR:        return "inside the exclusion, the enables written";
    case P_SYNCED:      return "out of the exclusion, the lock held";
    case P_PCION:       return "the PCI line enabled";
    case P_PCIOFF:      return "before the PCI line's disable";
    default:            return "?";
    }
    return b;
}

static void At(int kind, int nth)
{
    if (OnT2) {
        return;
    }
    if (FreeRun) {
        ToT2();
        return;
    }
    if (HoldKind != kind || (HoldNth != 0 && HoldNth != nth)) {
        return;
    }
    HoldKind = 0;
    HeldHit = 1;
    ToT2();
    HeldDone = !T2Alive;
}

static RDCU_TOKEN TLock(RDCU_HOST *Host)
{
    RDCU_TOKEN t;
    int nth = 0;

    if (OnT2) {
        while (LockOwner == 1) {
            T2WaitLock = 1;
            ToMain();
        }
        T2WaitLock = 0;
    } else {
        nth = ++MainLocks;
        if (LockDepth == 0) {
            At(P_BEFORE, nth);
        }
    }
    t = RdcuSvcCtlLock(Host);
    LockOwner = OnT2 ? 2 : 1;
    LockDepth++;
    /* the modes as the second thread's first hold of the lock finds them */
    if (OnT2 && Looking) {
        Looking = 0;
        SeenCore = UseIrq;
        SeenShared = Hc->Irq.Live;
    }
    if (!OnT2 && LockDepth == 1) {
        At(P_LOCKED, nth);
    }
    return t;
}

static void TUnlock(RDCU_HOST *Host, RDCU_TOKEN Token)
{
    int main = !OnT2;

    RdcuSvcCtlUnlock(Host, Token);
    if (--LockDepth == 0) {
        LockOwner = 0;
        if (main) {
            At(P_UNLOCKED, MainLocks);
            if (T2WaitLock) {
                ToT2();
            }
        }
    }
}

static RDCU_U32 TSync(RDCU_HOST *Host, RDCU_IRQ_FN Fn, void *Context)
{
    RDCU_U32 r;

    if (OnT2) {
        return RdcuSvcIrqSync(Host, Fn, Context);
    }
    /* the exclusion: a handler in progress ends first */
    while (InHandler && T2Alive) {
        SyncSeen = 1;
        ToT2();
    }
    MainInSync = 1;
    At(P_SYNC, 0);
    r = RdcuSvcIrqSync(Host, Fn, Context);
    MainInSync = 0;
    At(P_SYNCED, 0);
    if (T2WaitSync) {
        ToT2();
    }
    return r;
}

/* ---- The model ------------------------------------------------------- */

#define B_INT       0x0001      /* the transaction cause, enabled by bit 0 */
#define B_FATAL     0x0008      /* a host system error: no enable masks it */

static RDCU_HOST Host;
static RDCU_CORE Core;
static RDCU_SETTING Settings[RDCU_SET_COUNT];
static RDCU_START Start;
static USHORT Sts, Intr;
static int Dead, PciOn, PciWrites, Fatal;
static int Claims, AckedInt;
static int HoldHandler;         /* the handler waits after its read of the status */
static USHORT IntrHeld;         /* the enables when that wait was left */
static int Polls;

static int IStart(USB_HC *hc)
{
    hc->Running = 1;
    hc->NumPorts = 0;
    hc->MaxXfer = 4096;
    return USB_OK;
}

static void IStop(USB_HC *hc)
{
    hc->Running = 0;
}

static ULONG IPortStatus(USB_HC *hc, int port)
{
    (void)hc;
    (void)port;
    return 0;
}

static void IPortClear(USB_HC *hc, int port)
{
    (void)hc;
    (void)port;
}

/* lock held, deferred: all ones marks the controller removed and kept; a
   fatal cause fails it, its enables cleared, as a core's poll does */
static void IPoll(USB_HC *hc)
{
    Polls++;
    if (Dead) {
        hc->Removed = 1;
        hc->DmaKept = 1;
        return;
    }
    if (Fatal || (Sts & B_FATAL)) {
        Fatal = 0;
        Sts = (USHORT)(Sts & ~B_FATAL);
        hc->Failed = 1;
        Intr = 0;
        UseIrq = 0;
    }
}

/* the handler: the status read, then, live, each cause enabled claimed
   and acknowledged, a fatal cause whatever the enables */
static BOOLEAN IInterrupt(USB_HC *hc)
{
    USHORT sts = Dead ? 0xFFFF : Sts;
    USHORT mine;

    (void)hc;
    if (HoldHandler && OnT2) {
        HoldHandler = 0;
        ToMain();
        IntrHeld = Intr;
    }
    if (sts == 0xFFFF) {
        return FALSE;
    }
    mine = (USHORT)((UseIrq ? (sts & Intr & B_INT) : 0) | (sts & B_FATAL));
    if (mine == 0) {
        return FALSE;
    }
    if (mine & B_INT) {
        AckedInt++;
    }
    if (mine & B_FATAL) {
        Fatal = 1;
    }
    Sts = (USHORT)(Sts & ~mine);
    return TRUE;
}

static int IRelease(USB_HC *hc)
{
    (void)hc;
    return USB_OK;
}

/* the steps (usbnt.h, USB_IRQ_*) */
static int IIrqStep(USB_HC *hc, int step)
{
    (void)hc;
    switch (step) {
    case USB_IRQ_PCI_ON:
        PciWrites++;
        if (!Dead) {
            PciOn = 1;
        }
        At(P_PCION, 0);
        return USB_OK;
    case USB_IRQ_ON:
        if (Dead) {
            return USB_ERR_NODEV;
        }
        Intr = 0x000F;
        At(P_INTR, 0);
        UseIrq = 1;
        return USB_OK;
    case USB_IRQ_OFF:
    case USB_IRQ_SLEEP_OFF:
    case USB_IRQ_RESUME_OFF:
        if (Dead) {
            return USB_ERR_NODEV;
        }
        Intr = 0;
        At(P_INTR, 0);
        UseIrq = 0;
        return USB_OK;
    case USB_IRQ_PCI_OFF:
    case USB_IRQ_PCI_OFF_MASKED:
    case USB_IRQ_RESUME_PCI_OFF:
        At(P_PCIOFF, 0);
        PciWrites++;
        if (!Dead) {
            PciOn = 0;
        }
        return USB_OK;
    case USB_IRQ_PENDING:
        if (Dead) {
            return 0;
        }
        return (Sts & Intr & B_INT) ? 1 : 0;
    default:
        return USB_ERR_PARAM;
    }
}

static const HCD_OPS IOps = {
    "model", IStart, IStop, IPortStatus, IPortClear, NULL, NULL,
    NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
    NULL, IPoll, IInterrupt, NULL, IRelease, NULL, NULL, NULL, NULL, NULL, IIrqStep,
    NULL
};

/* ---- The second thread's work ----------------------------------------- */

/* the host's handler, kept out of the exclusion's function */
static void Isr(void)
{
    int ctx = FhContext();

    while (MainInSync) {
        T2WaitSync = 1;
        ToMain();
    }
    T2WaitSync = 0;
    FhSetContext(FH_CTX_INTERRUPT);
    InHandler = 1;
    if (UsbInterruptController(Hc)) {
        Claims++;
    }
    InHandler = 0;
    FhSetContext(ctx);
}

static void Poll(void)
{
    FhSetContext(FH_CTX_DEFERRED);
    UsbCtlDeferred(Hc);
}

static void PollFail(void)
{
    Sts = (USHORT)(Sts | B_FATAL);
    Isr();
    Poll();
}

static void PollGone(void)
{
    Dead = 1;
    Poll();
}

/* ---- Set-up ------------------------------------------------------------ */

static void NoViolation(void)
{
    int svc = 0, why = 0;

    if (FhViolationAt(0, &svc, &why)) {
        printf("     %s: %s\n", FhServiceName(svc), FhWhyName(why));
    }
    CHECK(FhViolations() == 0, "no call the contract forbids");
}

static void Begin(const char *name)
{
    RDCU_PCI_ID id;
    RDCU_U32 i;

    Case = name;
    FhReset();
    FhHostInit(&Host);
    FhSetContext(FH_CTX_WORK);
    memset(&Start, 0, sizeof(Start));
    for (i = 0; i < RDCU_SET_COUNT; i++) {
        Settings[i].Id = i;
        Settings[i].State = RDCU_SET_FOUND;
        Settings[i].Value = 0;
    }
    Settings[RDCU_SET_XHCI_EXTENDED_TBC].State = RDCU_SET_ABSENT;
    Settings[RDCU_SET_ISO_QUEUE_MS].State = RDCU_SET_ABSENT;
    Settings[RDCU_SET_XHCI_PACKET_ALIGN].State = RDCU_SET_ABSENT;
    Settings[RDCU_SET_XHCI_PACKET_ALIGN].Value = RDCU_SET_XHCI_PACKET_ALIGN_DEFAULT;
    Settings[RDCU_SET_XHCI_DOORBELL_READBACK].State = RDCU_SET_ABSENT;
    Settings[RDCU_SET_XHCI_DOORBELL_READBACK].Value = RDCU_SET_XHCI_DOORBELL_READBACK_DEFAULT;
    Settings[RDCU_SET_XHCI_COMMAND_TIMEOUT_MS].Value = 5000;
    Settings[RDCU_SET_DEBUG_LEVEL].Value = LOG_DBG;
    Settings[RDCU_SET_USB3_HUBS].Value = 1;
    Settings[RDCU_SET_AMD_SMBUS_REV].Value = 0xFFFFFFFFUL;
    Settings[RDCU_SET_MAX_PCI_BUS].Value = 255;
    Start.Version = RDCU_CONTRACT_VERSION;
    Start.Size = sizeof(RDCU_START);
    Start.Settings = Settings;
    Start.SettingCount = RDCU_SET_COUNT;
    Start.SettingsVersion = RDCU_SET_TABLE_VERSION;
    Start.PciCommand = 0x0006;
    Start.PciCommandValid = RDCU_TRUE;
    Start.IrqMode = RDCU_IRQ_LINE;
    memset(&id, 0, sizeof(id));
    id.Vendor = 0x8086;
    id.Device = 0x7020;
    id.Class = RDCU_PCI_CLASS_UHCI;
    Sts = Intr = 0;
    Dead = PciOn = PciWrites = UseIrq = Fatal = 0;
    Claims = AckedInt = Polls = 0;
    HoldHandler = 0;
    IntrHeld = 0xEEEE;
    HoldKind = HoldNth = 0;
    HeldHit = HeldDone = 0;
    FreeRun = 0;
    MainLocks = 0;
    LockOwner = LockDepth = 0;
    T2WaitLock = T2WaitSync = 0;
    MainInSync = 0;
    InHandler = 0;
    SyncSeen = 0;
    Looking = 0;
    SeenCore = SeenShared = -1;
    T2Alive = 0;
    OnT2 = 0;
    Hc = NULL;
    CHECK(UsbCtlNew(&Host, &id, &Core, &IOps, HC_UHCI, &Hc) == USB_OK && Hc != NULL, "created");
    if (Hc != NULL) {
        CHECK(UsbCtlStart(Hc, &Start) == USB_OK && Hc->Running, "started");
    }
}

static void End(void)
{
    Join();
    FhSetContext(FH_CTX_WORK);
    FreeRun = 0;
    Dead = 0;
    if (Hc != NULL) {
        if (Hc->Running) {
            (void)UsbCtlStop(Hc, FALSE);
        }
        UsbCtlClose(Hc);
        UsbCtlRelease(Hc);
        if (Hc->DmaKept) {
            /* freed by the test, as the host never does */
            UsbDmaDestroy(Hc);
            RdcuSvcMemFree(Hc->Devs);
            RdcuSvcMemFree(Hc);
        } else {
            UsbCtlFree(Hc);
        }
        Hc = NULL;
    }
    CHECK(FhMemLive == 0, "every block of plain memory given back");
    NoViolation();
}

/* the second thread's work fn made, the entry call held at the point
   given; kept: the lock or the exclusion keeps the second thread out
   there, so that it has not ended when the point is left */
static int Entry(int kind, int nth, int kept, void (*fn)(void), int (*call)(USB_HC *hc))
{
    int r;

    Spawn(fn, FH_CTX_DEFERRED);
    Looking = 1;
    SeenCore = SeenShared = -1;
    HoldKind = kind;
    HoldNth = nth;
    MainLocks = 0;
    PciWrites = 0;
    r = call(Hc);
    HoldKind = 0;
    Join();
    CHECK(HeldHit, "the point reached");
    CHECK(HeldDone == !kept, kept ? "the second thread kept out" : "the second thread ran to its end at the point");
    return r;
}

static const char *Name(const char *base, int kind, int nth)
{
    sprintf(CaseBuf, "%s, %s", base, PointName(kind, nth));
    return CaseBuf;
}

/* ---- The switch on --------------------------------------------------- */

static void SwitchOn(void)
{
    /* the entry's points in order, and whether the lock or the
       exclusion keeps the second thread out at each */
    static const int kind[] = { P_BEFORE, P_LOCKED, P_UNLOCKED, P_PCION, P_BEFORE, P_LOCKED, P_SYNC, P_INTR, P_SYNCED, P_UNLOCKED };
    static const int nth[] = { 1, 1, 1, 0, 2, 2, 0, 0, 0, 2 };
    static const int kept[] = { 0, 1, 0, 0, 0, 1, 1, 1, 1, 0 };
    int i, r, after, before1;

    for (i = 0; i < 10; i++) {
        /* the second thread's run is after the section when it is kept
           out of lock 2's hold or let go after it */
        after = (nth[i] == 2 && kind[i] != P_BEFORE) || (nth[i] == 0 && kind[i] != P_PCION);
        before1 = (kind[i] == P_BEFORE && nth[i] == 1);

        Begin(Name("the switch on, a poll that finds nothing", kind[i], nth[i]));
        r = Entry(kind[i], nth[i], kept[i], Poll, UsbControllerInterrupts);
        CHECK(r == USB_OK && Hc->Irq.Live && UseIrq && Intr == 0x000F && PciOn, "USB_OK, live in both, enabled");
        CHECK(SeenCore == (after ? 1 : 0) && SeenShared == SeenCore,
              after ? "the poll ran after the section, and found it live in the core and the shared layer"
                    : "the poll found it not live in both");
        End();

        Begin(Name("the switch on, a poll that fails the controller", kind[i], nth[i]));
        r = Entry(kind[i], nth[i], kept[i], PollFail, UsbControllerInterrupts);
        if (after) {
            CHECK(r == USB_OK && Hc->Failed && Intr == 0, "the fatal cause claimed and the controller failed by a poll after it");
            CHECK(Claims == 1, "claimed once");
        } else if (before1) {
            CHECK(r == USB_ERR_IO && Hc->Failed && !Hc->Irq.Live, "USB_ERR_IO, not live");
            CHECK(PciWrites == 0 && !PciOn && Intr == 0, "refused before any write");
        } else {
            CHECK(r == USB_ERR_IO && Hc->Failed && !Hc->Irq.Live && !UseIrq, "USB_ERR_IO, not live in either");
            CHECK(Intr == 0 && !PciOn && PciWrites == 2, "no enable written, the PCI line enable unwound");
        }
        End();

        Begin(Name("the switch on, a poll that finds the controller gone", kind[i], nth[i]));
        r = Entry(kind[i], nth[i], kept[i], PollGone, UsbControllerInterrupts);
        CHECK(Hc->Removed, "marked removed by the poll");
        if (!after) {
            CHECK(r == USB_ERR_NODEV && !Hc->Irq.Live, "USB_ERR_NODEV, not live");
            CHECK(PciWrites == (before1 ? 0 : 1), "nothing written after the PCI step");
        } else if (kind[i] == P_LOCKED || kind[i] == P_SYNC) {
            /* gone before the step, inside the section, which no poll has
               marked: a failed enable until the removal is established
               (usbxfer.c, UsbControllerInterrupts); the poll kept out
               marks it at the lock's release, before the unwind, which
               then writes nothing */
            CHECK(r == USB_ERR_IO && !Hc->Irq.Live, "before the step: USB_ERR_IO, not live");
            CHECK(PciWrites == 1, "the PCI step's write alone, no unwind to a function marked gone");
        } else {
            CHECK(r == USB_OK && PciWrites == 1, "after the step: USB_OK, the removal the poll's to find");
        }
        End();
    }
}

/* ---- The switch off --------------------------------------------------- */

static void Off(const char *name)
{
    Begin(name);
    if (Hc != NULL) {
        CHECK(UsbControllerInterrupts(Hc) == USB_OK && Hc->Irq.Live, "switched on");
    }
}

static void SwitchOff(void)
{
    /* the entry's points in order: lock 1 IrqToPolled's test, lock 2
       IrqPciOff's test of a removal, the PCI step with no lock, lock 3 the
       section; and whether the lock or the exclusion keeps the second
       thread out at each */
    static const int kind[] = { P_BEFORE, P_LOCKED, P_UNLOCKED, P_BEFORE, P_LOCKED, P_UNLOCKED, P_PCIOFF,
                                P_BEFORE, P_LOCKED, P_SYNC, P_INTR, P_SYNCED, P_UNLOCKED };
    static const int nth[] = { 1, 1, 1, 2, 2, 2, 0, 3, 3, 0, 0, 0, 3 };
    static const int kept[] = { 0, 1, 0, 0, 1, 0, 0, 0, 1, 1, 1, 1, 0 };
    int i, r, after, early, gap;

    for (i = 0; i < 13; i++) {
        /* the second thread's run is after the section when it is kept
           out of lock 3's hold or let go after it */
        after = (nth[i] == 3 && kind[i] != P_BEFORE) || (nth[i] == 0 && kind[i] != P_PCIOFF);
        /* it runs before the quiesce's own test of a removal */
        early = (nth[i] == 1);
        /* it runs after IrqPciOff's test and before its write */
        gap = (nth[i] == 2 && kind[i] != P_BEFORE) || kind[i] == P_PCIOFF;

        Off(Name("the switch off, a poll that finds nothing", kind[i], nth[i]));
        r = Entry(kind[i], nth[i], kept[i], Poll, UsbControllerPolled);
        CHECK(r == USB_OK, "USB_OK");
        CHECK(Intr == 0 && !PciOn && !Hc->Irq.Live && !UseIrq, "not live in either, nothing enabled");
        CHECK(SeenCore == (after ? 0 : 1) && SeenShared == SeenCore,
              after ? "the poll after the section found one mode in both, polled"
                    : "the poll before the section found one mode in both, live");
        End();

        Off(Name("the switch off, a poll that finds the controller gone", kind[i], nth[i]));
        r = Entry(kind[i], nth[i], kept[i], PollGone, UsbControllerPolled);
        CHECK(Hc->Removed, "marked removed");
        if (early) {
            CHECK(r == USB_ERR_NODEV && PciWrites == 0 && Hc->Irq.Live,
                  "the removal found before the quiesce: USB_ERR_NODEV, nothing written, the mode left to the removal");
        } else if (kind[i] == P_BEFORE && nth[i] == 2) {
            CHECK(r == USB_ERR_NODEV && PciWrites == 0 && !Hc->Irq.Live,
                  "the removal found at the PCI step's test: USB_ERR_NODEV, no PCI write, not live");
        } else if (gap) {
            /* the gap that remains (record 0052, section 4.3): the poll's
               mark after the test under the lock and before the write */
            CHECK(r == USB_ERR_NODEV && PciWrites == 1 && !Hc->Irq.Live,
                  "one write, to a function that no longer answers; then USB_ERR_NODEV, not live");
        } else if (kind[i] == P_BEFORE) {
            CHECK(r == USB_ERR_NODEV && PciWrites == 1 && !Hc->Irq.Live,
                  "the removal found in the section's hold: USB_ERR_NODEV, the one write before it, not live");
        } else if (kind[i] == P_LOCKED || kind[i] == P_SYNC) {
            /* gone inside the hold before the step, which no poll has
               marked when the step reads all ones; the poll kept out marks
               it at the lock's release, before the answer is made, which
               stays USB_ERR_NODEV (usbxfer.c, IrqToPolled) */
            CHECK(r == USB_ERR_NODEV && PciWrites == 1 && !Hc->Irq.Live,
                  "the step's read of all ones: USB_ERR_NODEV once the removal is marked, the one write before it, not live");
        } else {
            CHECK(r == USB_OK && PciWrites == 1 && !Hc->Irq.Live, "after the step: USB_OK, one write, not live");
        }
        End();
    }
}

/* ---- Handlers --------------------------------------------------------- */

/* a handler on the second thread that has read the status when the entry
   reaches the exclusion */
static void HandlerStarts(void)
{
    HoldHandler = 1;
    Spawn(Isr, FH_CTX_INTERRUPT);
    ToT2();
    CHECK(T2Alive && InHandler && !HoldHandler, "the handler in progress");
}

static void Handlers(void)
{
    Begin("the switch on, a handler in progress");
    HandlerStarts();
    CHECK(UsbControllerInterrupts(Hc) == USB_OK && Intr == 0x000F, "USB_OK, the enables written");
    Join();
    CHECK(SyncSeen && IntrHeld == 0, "the enables not written until the handler returned");
    End();

    Off("the switch off, a handler in progress");
    Sts = B_INT;
    HandlerStarts();
    CHECK(UsbControllerPolled(Hc) == USB_OK && Intr == 0, "USB_OK, the enables cleared");
    Join();
    CHECK(SyncSeen && IntrHeld == 0x000F, "the enables not cleared until the handler returned");
    CHECK(Claims == 1 && AckedInt == 1 && Sts == 0, "the handler's cause claimed and acknowledged once, by it");
    End();

    Off("the watchdog's read, a handler in progress");
    FhSetClock(1000);
    CHECK(UsbIrqWatch(Hc, Hc->IrqClaims) == 0, "the first look");
    FhSetClock(1100);
    Sts = B_INT;
    HandlerStarts();
    CHECK(UsbIrqWatch(Hc, Hc->IrqClaims) == 0 && Hc->Irq.Stale == 0,
          "the cause taken by the handler before the read: not stale");
    Join();
    CHECK(SyncSeen && Claims == 1 && Sts == 0, "claimed");
    End();

    Begin("the switch on, a handler that starts inside the section");
    Sts = B_INT;
    Spawn(Isr, FH_CTX_INTERRUPT);
    HoldKind = P_INTR;
    HoldNth = 0;
    CHECK(UsbControllerInterrupts(Hc) == USB_OK, "USB_OK");
    Join();
    CHECK(HeldHit && !HeldDone, "the handler kept out of the section");
    CHECK(Claims == 1 && AckedInt == 1 && Sts == 0, "then claimed the cause, the mode live");
    End();
}

/* ---- Both threads running -------------------------------------------- */

static int Quit;

static void Free(void)
{
    unsigned long n = 0;

    while (!Quit) {
        if ((++n & 3) == 0) {
            Sts = (USHORT)(Sts | B_INT);
        }
        Isr();
        Poll();
        if (!Quit) {
            ToMain();
        }
    }
}

static void Freely(void)
{
    int i, bad = 0;

    Begin("both threads running, a switch of thread at every point");
    Quit = 0;
    Spawn(Free, FH_CTX_DEFERRED);
    FreeRun = 1;
    for (i = 0; i < 500; i++) {
        if (UsbControllerInterrupts(Hc) != USB_OK || Intr != 0x000F || !PciOn || !Hc->Irq.Live || !UseIrq) {
            bad++;
        }
        if (UsbControllerPolled(Hc) != USB_OK || Intr != 0 || PciOn || Hc->Irq.Live || UseIrq) {
            bad++;
        }
    }
    FreeRun = 0;
    Quit = 1;
    Join();
    CHECK(bad == 0, "each switch complete");
    CHECK(!Hc->Failed && !Hc->Removed, "the controller still running");
    FhSetContext(FH_CTX_DEFERRED);
    UsbCtlDeferred(Hc);
    FhSetContext(FH_CTX_WORK);
    CHECK((Sts & Intr) == 0, "no enabled cause left");
    End();
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    SwitchOn();
    SwitchOff();
    Handlers();
    Freely();
    if (Fails == 0) {
        printf("test_ct_irqthread: all %d checks passed\n", Checks);
        return 0;
    }
    printf("test_ct_irqthread: %d of %d checks failed\n", Fails, Checks);
    return 1;
}
