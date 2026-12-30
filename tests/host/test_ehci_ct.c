/*
 * test_ehci_ct.c - the EHCI core on the host contract (src/ehci/hcehci.c
 * built with RDCU_ON_CONTRACT; design record 0056, step 6, section 9's row
 * of step 6): its table RdcuCoreEhci over the shared layer's contract
 * build (src/common/rdcuctl.c and the units it serves), on the fake host
 * of the contract (fakehost.c), against a register model of the
 * controller.
 *
 * The test includes the core's source, as the seam's EHCI suites do, with
 * RdcuSvcAtomicAdd, RdcuSvcAtomicXchg, RdcuSvcSleep and OsStallUs led
 * through the test's own functions first, which call the fake's and mark
 * the points at which a case starts a second thread; the shared layer is
 * linked as it is. Registers are the fake's model (FhRegRead,
 * FhRegWrite).
 *
 * The second thread (the host's halt, RdcuCtlHalt, which takes no lock and
 * may run while another entry of the controller is held anywhere,
 * rdcuhost.h) is a fiber of the build host's own (a ucontext elsewhere):
 * started at the point a case names, it runs until its first stall, and
 * the two then switch at each stall or sleep, the test's thread only with
 * the controller lock free, so that every interleaving is the one the case
 * asks for.
 *
 * The model (EHCI 1.0, sections 2.2 and 2.3): the capability registers
 * (two ports, one companion, no extended capability unless a case gives
 * the legacy support capability); USBCMD's Run/Stop, HCRESET, the schedule
 * enables and the doorbell; USBSTS's HCHalted following Run/Stop, the
 * schedules' status following their enables (after a lag of reads a case
 * may set), Interrupt on Async Advance answering the doorbell, the
 * interrupt causes cleared by a write of 1; USBINTR, FRINDEX, the list
 * bases, CONFIGFLAG and the two ports. A case may make the halt never
 * seen, the doorbell never answered, the asynchronous schedule's status
 * stuck at 1, or every read all ones.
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
#include <stdlib.h>
#include <string.h>
#include "fakehost.h"

static RDCU_U32 TAdd(volatile RDCU_U32 *P, RDCU_I32 Delta);
static RDCU_U32 TXchg(volatile RDCU_U32 *P, RDCU_U32 Value);
static RDCU_U32 TSleep(RDCU_HOST *Host, RDCU_U32 Ms);
static void TStall(RDCU_U32 Us);
static RDCU_U32 TClockMs(void);
static RDCU_TOKEN TLock(RDCU_HOST *Host);
static RDCU_STATUS TPciWrite(RDCU_HOST *Host, RDCU_U32 Offset, const void *Buffer,
                             RDCU_U32 Length, RDCU_U32 *Moved);

static RDCU_STATUS TPciRead(RDCU_HOST *Host, RDCU_U32 Offset, void *Buffer,
                            RDCU_U32 Length, RDCU_U32 *Moved);

#define RdcuSvcPciWrite              TPciWrite
#define RdcuSvcPciRead               TPciRead
#include "usbnt.h"
#undef RdcuSvcPciWrite
#undef RdcuSvcPciRead

#undef OsTimeMs
#define OsTimeMs()                  TClockMs()
#undef OsStallUs
#define OsStallUs(us)               TStall((RDCU_U32)(us))
#define RdcuSvcAtomicAdd(p, d)      TAdd((p), (d))
#define RdcuSvcAtomicXchg(p, v)     TXchg((p), (v))
#define RdcuSvcSleep(h, ms)         TSleep((h), (ms))
#define RdcuSvcCtlLock(h)           TLock((h))

static unsigned DmaFrees;
static ULONG DmaBlockFailAt;
static int ReleaseFreeKeptDone; /* kept end notices at the first private DMA free */
static void CountDmaFree(USB_HC *Hc, void *Ptr, ULONG Size);

/* The descriptor pool zeros one whole size-class block on each take. */
static void *CountDmaAlloc(USB_HC *hc, ULONG size, ULONG *phys)
{
    void *p;

    if (DmaBlockFailAt != 0 && --DmaBlockFailAt == 0) {
        return NULL;
    }
    p = HsDmaAlloc(hc, size, phys);

    if (p != NULL)
        FhRecordStartWork(size, 0);
    return p;
}
static ULONG CleanupCapTraces;

/* Any context. Track the cleanup trace separately from start diagnostics. */
static RDCU_BOOL CountCleanupCap(const char *text)
{
    if (!strcmp(text, "ehci.op.poll.cap"))
        CleanupCapTraces++;
    return RdcuSvcLogLine(text);
}

#define RdcuSvcLogLine CountCleanupCap
#define HsDmaAlloc(hc, size, phys) CountDmaAlloc((hc), (size), (phys))
#define HsDmaFree(hc, p, size) CountDmaFree((hc), (p), (size))
#include "../../src/ehci/hcehci.c"
#undef HsDmaFree
#undef HsDmaAlloc
#undef RdcuSvcLogLine

/* Work context, as the backend returns private DMA blocks to its pool. */
static void CountDmaFree(USB_HC *Hc, void *Ptr, ULONG Size)
{
    DmaFrees++;
    if (ReleaseFreeKeptDone < 0) {
        ReleaseFreeKeptDone = Hc->Host->KeptDoneCount;
    }
    HsDmaFree(Hc, Ptr, Size);
}

/* A word of a snapshot image (design record 0072) */
static RDCU_U32 SnapW(const unsigned char *b, RDCU_U32 off)
{
    return (RDCU_U32)b[off] | ((RDCU_U32)b[off + 1] << 8) | ((RDCU_U32)b[off + 2] << 16) |
           ((RDCU_U32)b[off + 3] << 24);
}

/* The body's head word i */
#define SNAPB(b, i) SnapW((b), RDCU_SNAP_HEADER_BYTES + 4UL * (i))

#undef OsTimeMs
#undef OsStallUs
#undef RdcuSvcAtomicAdd
#undef RdcuSvcAtomicXchg
#undef RdcuSvcSleep
#undef RdcuSvcCtlLock

#include "../../src/common/rdcufront.c"

const RDCU_CORE *const RdcuCoreList[] = { &RdcuCoreEhci, RDCU_NULL };

static int Fails;
static int Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The second thread ----------------------------------------------- */

static void (*T2Fn)(void);
static int T2Alive;
static int OnT2;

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
    SwitchToFiber(MainFiber);
}

static void ToT2(void)
{
    OnT2 = 1;
    SwitchToFiber(T2Fiber);
}

static void ToMain(void)
{
    OnT2 = 0;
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
    swapcontext(&T2Ctx, &MainCtx);
}

static void ToT2(void)
{
    OnT2 = 1;
    swapcontext(&MainCtx, &T2Ctx);
}

static void ToMain(void)
{
    OnT2 = 0;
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

/* the second thread started, running until its first switch */
static void Spawn(void (*Fn)(void))
{
    T2Drop();
    T2Fn = Fn;
    T2Alive = 1;
    T2Make();
    ToT2();
}

/* the second thread run to its end; one that never ends is a failure */
static void Join(void)
{
    unsigned long n = 0;

    while (T2Alive) {
        if (++n > 1000000UL) {
            printf("FAIL %s: the second thread did not end\n", Case);
            Fails++;
            T2Alive = 0;
            break;
        }
        ToT2();
    }
    T2Drop();
}

/* ---- The points at which a case starts the second thread --------------- */

#define PT_NONE         0
#define PT_CW_UP        1   /* CtlWriters raised: before the add */
#define PT_CW_DOWN      2   /* CtlWriters lowered: before the add */
#define PT_ASLEEP_CLR   3   /* Asleep cleared: before the exchange */
#define PT_CMD_READ     4   /* USBCMD read: its value taken, before the reader has it */
#define PT_CMD_RS       5   /* USBCMD written with Run/Stop: after the write */
#define PT_AFTER_TURN   6   /* the first stall or sleep of the test's thread after CtlWriters lowered the Nth time */
#define PT_FATAL_TAKE   7   /* FatalWord taken (exchanged with 0): before the exchange */
#define PT_FATAL_AFTER  8   /* FatalWord taken: after the exchange */
#define PT_CMD_WR       9   /* USBCMD written (any value but HCRESET): after the write */
#define PT_RU_DOWN      10  /* RegUsers lowered by the test's thread: before the add, or at a stall of 1 us */

static int PtKind;
static int PtNth;
static int PtSeen;
static int PtTurnEnded;
static void (*PtFn)(void);
static int PtNested;            /* PtFn run in place, on the test's thread */

static void Arm(int Kind, int Nth, void (*Fn)(void))
{
    PtKind = Kind;
    PtNth = Nth;
    PtSeen = 0;
    PtTurnEnded = 0;
    PtFn = Fn;
    PtNested = 0;
}

static void Point(int Kind)
{
    void (*fn)(void);

    if (PtKind == PT_NONE || OnT2 || Kind != PtKind) {
        return;
    }
    if (++PtSeen != PtNth) {
        return;
    }
    fn = PtFn;
    PtKind = PT_NONE;
    if (PtNested) {
        fn();
    } else {
        Spawn(fn);
    }
}

/* ---- The model ------------------------------------------------------- */

#define OPB         0x20
#define NPORTS      2

static RDCU_U8 Win[0x100];
static RDCU_U32 Cmd, Sts, Intr, Frx, PerBase, AsyncBase, CtrlDs, CfgFlag;
static int FrameFreeze, FrameStep;
static ULONG FrameAt;
static RDCU_U32 Portsc[NPORTS + 1];
static int ServeConfig, ConfigQtds, TtClearRequests;
static UCHAR ConfigReply[65535];
static RDCU_U32 Hccp;
static int BmeClearedWhileRunning;
static int Gone, HaltNever, DoorbellDead, AssStuck, SchedLag;
static EHC *E;
static RDCU_U32 AdvanceDeadline;

static void IrqAdvanceAnswer(void);

/* Any model context. Inject IAA between the wait's first look and its
   deadline decision. */
static RDCU_U32 TClockMs(void)
{
    RDCU_U32 now = RdcuSvcClockMs();

    if (AdvanceDeadline && now >= AdvanceDeadline) {
        AdvanceDeadline = 0;
        Sts |= STS_IAA;
        IrqAdvanceAnswer();
    }
    return now;
}
static int CmdWrites, ResetWrites, IaadWrites, RsSets, PortWrites, CfgFlagWrites;
static int CfgFlagRs, ResetDma;     /* the runs begun at the last write of CONFIGFLAG 1, the DMA blocks held at the last HCRESET */
static int UnlockedAfterReset, CfgInOneHold;    /* the lock given up since the HCRESET; not at CONFIGFLAG 1 */
static EQH *CountUnlinkQh;
static int CountedUnlinks;
static int Halting;             /* the host's halt is running, on either thread */
static int RegT2;               /* register accesses made by the halt */
static int IrqMaskAt, HaltAt, RestoreAt;
static int IrqStatusMiss, IrqMaskStuck, IrqReadback, IrqReadMiss;
static RDCU_U32 IrqBeforeMask;
static void (*OnIrqRestore)(void);
static int RegAll;              /* every register access */
static RDCU_U32 HcsExtra;       /* bits added to HCSPARAMS (0x10: port power control) */
static int StartResetHeld, StartRunHeld;
static RDCU_U32 WindowsSettleUs, SettleStarted, SettleElapsed[3];
static int SettleWait, SettleSleeps, WaitSleeps[3];
static int WatchStartCancel, StartCancelWrites;
static int HaltLag;             /* reads of USBSTS that still show the controller running once halted */
static int HaltYield;           /* the halt on the second thread gives the processor back at its first register access */

static void AfterReset(RDCU_HOST *HostArg, void *Context)
{
    (void)HostArg;
    (void)Context;
    UnlockedAfterReset = 1;
}

static void SchedFollow(void)
{
    if (SchedLag > 0) {
        SchedLag--;
        return;
    }
    Sts &= ~(STS_PSS | STS_ASS);
    if (!(Sts & STS_HALTED)) {
        if (Cmd & CMD_PSE) {
            Sts |= STS_PSS;
        }
        if (Cmd & CMD_ASE) {
            Sts |= STS_ASS;
        }
    }
    if (AssStuck) {
        Sts |= STS_ASS;
    }
}

static void FrameTick(void)
{
    ULONG now = RdcuSvcClockMs();
    if (!FrameFreeze && !FrameStep && (Cmd & CMD_RS) && !(Sts & STS_HALTED)) {
        Frx = (Frx + (now - FrameAt) * 8) & 0x3FFF;
    }
    FrameAt = now;
}

/* Register model, any context, including interrupt exclusion. */
static RDCU_U32 ModelRead(volatile void *Base, RDCU_U32 Offset, int Width)
{
    RDCU_U32 off = (RDCU_U32)((volatile RDCU_U8 *)Base + Offset - Win);
    RDCU_U32 v;

    if (SettleWait && FhWallUs() - SettleStarted >= WindowsSettleUs) {
        if (SettleWait == 1) {
            HaltNever = 0;
            Sts |= STS_HALTED;
        } else if (SettleWait == 2) {
            Cmd &= ~CMD_HCRESET;
        } else {
            StartRunHeld = 0;
            Sts &= ~STS_HALTED;
        }
        SettleElapsed[SettleWait - 1] = FhWallUs() - SettleStarted;
        WaitSleeps[SettleWait - 1] = E->Hc->Host->Sleeps - SettleSleeps;
        SettleWait = 0;
    }
    FrameTick();
    RegAll++;
    if (Halting) {
        RegT2++;
        if (OnT2 && HaltYield) {
            HaltYield = 0;
            ToMain();
        }
    }
    if (Gone) {
        return Width == 1 ? 0xFF : (Width == 2 ? 0xFFFF : 0xFFFFFFFFUL);
    }
    switch (off) {
    case 0:
        return Width == 1 ? 0x20 : 0x01000020UL;
    case 4:
        return NPORTS | (1UL << 12) | HcsExtra;
    case 8:
        return Hccp;
    case OPB + EOP_USBCMD:
        v = Cmd;
        Point(PT_CMD_READ);
        return v;
    case OPB + EOP_USBSTS:
        if (FhIrqSyncDepth && IrqStatusMiss) {
            IrqStatusMiss--;
            return 0xFFFFFFFFUL;
        }
        SchedFollow();
        if (HaltLag > 0 && !(Cmd & CMD_RS) && (Sts & STS_HALTED)) {
            HaltLag--;
            return Sts & ~STS_HALTED;
        }
        return Sts;
    case OPB + EOP_USBINTR:
        if (FhIrqSyncDepth && FhCtlHeld()) {
            IrqReadback++;
            if (IrqReadMiss) {
                IrqReadMiss--;
                return 0xFFFFFFFFUL;
            }
        }
        return Intr;
    case OPB + EOP_FRINDEX:
        if (FrameStep && !FrameFreeze) Frx = (Frx + 8) & 0x3FFF;
        return Frx;
    case OPB + EOP_CTRLDSSEGMENT:
        return CtrlDs;
    case OPB + EOP_PERIODICBASE:
        return PerBase;
    case OPB + EOP_ASYNCLISTADDR:
        return AsyncBase;
    case OPB + EOP_CONFIGFLAG:
        return CfgFlag;
    case OPB + 0x44:
        return Portsc[1];
    case OPB + 0x48:
        return Portsc[2];
    default:
        return 0;
    }
}

/* Register model, any context, including interrupt exclusion. */
static void ModelWrite(volatile void *Base, RDCU_U32 Offset, int Width, RDCU_U32 Value)
{
    RDCU_U32 off = (RDCU_U32)((volatile RDCU_U8 *)Base + Offset - Win);

    (void)Width;
    FrameTick();
    RegAll++;
    if (Halting) {
        RegT2++;
    }
    if (Gone) {
        return;
    }
    if (WatchStartCancel && E->Hc->Host->Cancel != RDCU_CANCEL_NONE &&
        !((off == OPB + EOP_USBINTR && Value == 0) ||
          (off == OPB + EOP_CONFIGFLAG && Value == 0 && E->Hc->Host->Cancel != RDCU_CANCEL_GONE) ||
          (off == OPB + EOP_USBCMD &&
           !(Value & (CMD_RS | CMD_PSE | CMD_ASE | CMD_HCRESET))))) {
        StartCancelWrites++;
    }
    switch (off) {
    case OPB + EOP_USBCMD:
        if (WindowsSettleUs && ((Value & CMD_HCRESET) || (Value & CMD_RS) || HaltNever)) {
            SettleWait = (Value & CMD_HCRESET) ? 2 : ((Value & CMD_RS) ? 3 : 1);
            SettleStarted = FhWallUs();
            SettleSleeps = E->Hc->Host->Sleeps;
        }
        if (!(Value & CMD_RS)) {
            HaltAt = RegAll;
        }
        CmdWrites++;
        if (Value & CMD_HCRESET) {
            ResetWrites++;
            ResetDma = FhDmaLive;
            UnlockedAfterReset = 0;
            FhCtlUnlockHook = AfterReset;
            Cmd = StartResetHeld ? CMD_HCRESET : 0;
            Sts = STS_HALTED;
            Intr = 0;
            CfgFlag = 0;
            return;
        }
        Cmd = Value & ~CMD_IAAD;
        if (Value & CMD_RS) {
            RsSets++;
            if (!StartRunHeld)
                Sts &= ~STS_HALTED;
        } else if (!HaltNever) {
            Sts |= STS_HALTED;
        }
        if ((Value & CMD_IAAD) != 0) {
            IaadWrites++;
            if (CountUnlinkQh && !CountUnlinkQh->Linked)
                ++CountedUnlinks;
            if (!DoorbellDead) {
                Sts |= STS_IAA;
            }
        }
        SchedFollow();
        if (Value & CMD_RS) {
            Point(PT_CMD_RS);
        }
        Point(PT_CMD_WR);
        return;
    case OPB + EOP_USBSTS:
        if ((Value & STS_IAA) && FhContext() == FH_CTX_INTERRUPT && !FhIrqSyncDepth) {
            CHECK(E->IrqAdvance, "IAA latch is visible before the ISR acknowledges status");
        }
        Sts &= ~(Value & STS_ACK_MASK);
        return;
    case OPB + EOP_USBINTR:
        if (Value == 0 && FhIrqSyncDepth && FhCtlHeld()) {
            IrqMaskAt = RegAll;
            IrqBeforeMask = Intr;
            if (IrqMaskStuck == 2) {
                return;
            }
            if (IrqMaskStuck == 3) {
                Value = Intr & STS_USBINT;
            }
        } else if (Value == 0 && IrqMaskStuck == 1) {
            return;
        }
        Intr = Value;
        if (Value != 0 && OnIrqRestore != NULL) {
            RestoreAt = RegAll;
            OnIrqRestore();
        }
        return;
    case OPB + EOP_CTRLDSSEGMENT:
        CtrlDs = Value;
        return;
    case OPB + EOP_PERIODICBASE:
        PerBase = Value;
        return;
    case OPB + EOP_ASYNCLISTADDR:
        AsyncBase = Value;
        return;
    case OPB + EOP_CONFIGFLAG:
        CfgFlagWrites++;
        CfgFlag = Value;
        if (Value & 1) {
            CfgFlagRs = RsSets;
            CfgInOneHold = !UnlockedAfterReset;
        }
        return;
    case OPB + 0x44:
    case OPB + 0x48:
        PortWrites++;
        if (ServeConfig && off == OPB + 0x44 && (Portsc[1] & PORT_PR) && !(Value & PORT_PR)) {
            Value |= PORT_PED;
        }
        Portsc[off == OPB + 0x44 ? 1 : 2] = Value & ~PORT_RWC;
        return;
    default:
        return;
    }
}

/* ---- The test's services ------------------------------------------------ */

static int XchgFatal;           /* exchanges of FatalWord */
static int XchgHostHalt;        /* exchanges of HostHalt */
static int FirstHaltCall;       /* the halt's first call: 1 the exchange of HostHalt */
static int HaltCalls;           /* calls the halt has made since it began */
static int HaltStalls10;        /* the halt's stalls of 10 us */
static int CancelledSleeps;
static int MainStalls;
static int (*StallHook)(void);  /* run at each stall of the second thread or the halt */

static RDCU_U32 TAdd(volatile RDCU_U32 *P, RDCU_I32 Delta)
{
    RDCU_U32 r;

    if (E != NULL && P == &E->CtlWriters) {
        if (Delta > 0) {
            Point(PT_CW_UP);
        } else {
            Point(PT_CW_DOWN);
            if (PtKind == PT_AFTER_TURN && !OnT2 && ++PtSeen == PtNth) {
                PtTurnEnded = 1;
            }
        }
    }
    if (E != NULL && P == &E->RegUsers && Delta < 0) {
        Point(PT_RU_DOWN);
    }
    if (Halting) {
        HaltCalls++;
    }
    r = RdcuSvcAtomicAdd(P, Delta);
    return r;
}

/* The start's reset of EHC's row (EhciStartReset, question 1184): its
   exchanges of the five words the halt, the handler, the suspend and the
   resume exchange or add, made before the started word is set, are counted
   here and nowhere else; with the lock held; and, at the first, whether a
   field of the row poisoned before the start still reads its poison, so
   that nothing of the row was reset before the hold. A lock taken after
   the reset began and before the started word was set is a second hold. */
#define RESET_POISON    0xA5A5A5A5UL
static int ResetXchgs;
static int ResetXchgsHeld;
static int ResetPoisonSeen;
static int ResetRelocks;

static int ResetWord(volatile RDCU_U32 *P)
{
    return P == &E->HostHalt || P == &E->RegUsers || P == &E->Asleep || P == &E->CtlWriters ||
           P == &E->FatalWord;
}

static RDCU_TOKEN TLock(RDCU_HOST *Host)
{
    if (E != NULL && ResetXchgs > 0 && !E->Started) {
        ResetRelocks++;
    }
    return RdcuSvcCtlLock(Host);
}

static RDCU_U32 TXchg(volatile RDCU_U32 *P, RDCU_U32 Value)
{
    RDCU_U32 r;

    if (E != NULL && !E->Started && Value == 0 && ResetWord(P)) {
        if (++ResetXchgs == 1) {
            ResetPoisonSeen = E->SuspendAt == RESET_POISON && E->UfExt == RESET_POISON &&
                              E->Load[0] == RESET_POISON && E->CoreHalt == 1 && E->HandoffResult == USB_ERR_NODEV;
        }
        if (FhCtlHeld()) {
            ResetXchgsHeld++;
        }
        return RdcuSvcAtomicXchg(P, Value);
    }
    if (E != NULL && P == &E->Asleep && Value == 0) {
        Point(PT_ASLEEP_CLR);
    }
    if (E != NULL && P == &E->FatalWord) {
        XchgFatal++;
        if (Value == 0) {
            Point(PT_FATAL_TAKE);
        }
    }
    if (E != NULL && P == &E->HostHalt) {
        XchgHostHalt++;
        if (HaltCalls == 0 && FirstHaltCall == 0) {
            FirstHaltCall = 1;
        }
    }
    if (Halting) {
        HaltCalls++;
    }
    r = RdcuSvcAtomicXchg(P, Value);
    if (E != NULL && P == &E->FatalWord && Value == 0) {
        Point(PT_FATAL_AFTER);
    }
    return r;
}

static void MainSwitch(void)
{
    if (PtKind == PT_AFTER_TURN && PtTurnEnded && !FhCtlHeld()) {
        PtTurnEnded = 0;
        PtKind = PT_NONE;
        Spawn(PtFn);
        return;
    }
    if (T2Alive && !FhCtlHeld()) {
        ToT2();
    }
}

static void TStall(RDCU_U32 Us)
{
    RdcuSvcStall(Us);
    if (Halting && Us == 10) {
        HaltStalls10++;
    }
    /* a stall of 1 us of the test's thread: the point an altered copy
       places between its read and its write of RegUsers, standing for
       another processor's step there */
    if (!OnT2 && Us == 1) {
        Point(PT_RU_DOWN);
    }
    if (StallHook != NULL) {
        (void)StallHook();
    }
    /* the halt, a fast processor, runs on through its stalls but those of
       its wait for the turns */
    if (OnT2 && Halting && Us != 10) {
        return;
    }
    if (OnT2) {
        ToMain();
        return;
    }
    MainStalls++;
    MainSwitch();
}

static RDCU_U32 TSleep(RDCU_HOST *Host, RDCU_U32 Ms)
{
    RDCU_U32 r = RdcuSvcSleep(Host, Ms);

    if (r == RDCU_WAIT_CANCELLED) {
        /* a loop that sleeps cancelled, its time never passing, never
           ends: a failure, not a hang */
        if (++CancelledSleeps > 200000) {
            printf("FAIL %s: a wait the cancel word ended does not end (line %d)\n", Case, __LINE__);
            exit(2);
        }
    }
    if (!OnT2) {
        MainSwitch();
    }
    return r;
}

/* ---- Set-up ------------------------------------------------------------- */

static struct RdcuHost Host;
static RDCU_CTL *Ctl;
static USB_HC *Hc;
static RDCU_SETTING Settings[RDCU_SET_COUNT];
static RDCU_START Start;
static RDCU_STARTED Started;
static int DeferOn;
static int MemCreated;
static int CancelAtWaitMs;      /* the cancel word set at this virtual millisecond of the waits from now */
static RDCU_U32 CancelReason;
static int Stalls100;           /* the fake's stalls of 100 us, every caller's */

static void AnswerControl(EQH *q)
{
    static const UCHAR device[] = { 18, 1, 0, 2, 0, 0, 0, 64, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1 };
    USB_XFER *x = q->Pipe->Cur;
    const UCHAR *setup, *data = NULL;
    ULONG size = 0, offset = 0;
    int i;

    if (q->Pipe->Type != USB_EP_CONTROL || x == NULL) {
        return;
    }
    setup = x->Pipe->Dev->Page;
    if (setup[0] == 0x23 && setup[1] == 8) {
        ++TtClearRequests;
    }
    if (setup[1] == USB_REQ_GET_DESCRIPTOR && setup[3] == USB_DT_DEVICE) {
        data = device;
        size = sizeof(device);
    } else if (setup[1] == USB_REQ_GET_DESCRIPTOR && setup[3] == USB_DT_CONFIG) {
        data = ConfigReply;
        size = sizeof(ConfigReply);
        if (x->Length > USB_DEV_DATA_MAX) {
            ConfigQtds = q->NData;
        }
    }
    for (i = 0; i < (int)x->Hc[0]; i++) {
        ULONG length = q->TdLen[i];
        ULONG token = q->Td[i][2];

        if (i >= q->DataTd && i < q->DataTd + q->NData) {
            CHECK(q->Td[i][3] == x->Phys + offset && offset + length <= size,
                  "qTD points to the correct span of the requested data");
            if (data == NULL || offset + length > size) {
                q->Td[i][2] = TOK_HALTED;
                break;
            }
            memcpy((UCHAR *)x->Buf + offset, data + offset, length);
            offset += length;
        }
        q->Td[i][2] = token & ~(TOK_ACTIVE | (0x7FFFUL << 16));
    }
    q->Qh[6] &= ~TOK_ACTIVE;
}

static void Hook(RDCU_HOST *h, void *context)
{
    (void)context;
    if (CancelAtWaitMs > 0 && --CancelAtWaitMs == 0) {
        h->Cancel = CancelReason;
    }
    if (DeferOn && Hc != NULL) {
        if (ServeConfig) {
            EQH *q;
            for (q = E->AsyncHead.Next; q != NULL; q = q->Next) {
                AnswerControl(q);
            }
        }
        UsbCtlDeferred(Hc);
    }
}

static void StallSeen(RDCU_U32 Us, void *Context)
{
    (void)Context;
    if (Us == 100) {
        Stalls100++;
    }
}

static void FillStart(RDCU_U32 Vendor, RDCU_U32 Device)
{
    RDCU_U32 i;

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
    Settings[RDCU_SET_ISO_BEFORE_INTERRUPT].State = RDCU_SET_ABSENT;
    Settings[RDCU_SET_ISO_BEFORE_INTERRUPT].Value = RDCU_SET_ISO_BEFORE_INTERRUPT_DEFAULT;
    Settings[RDCU_SET_XHCI_COMMAND_TIMEOUT_MS].Value = 5000;
    Settings[RDCU_SET_DEBUG_LEVEL].Value = 1;
    Settings[RDCU_SET_USB3_HUBS].Value = 1;
    Settings[RDCU_SET_AMD_SMBUS_REV].Value = 0xFFFFFFFFUL;
    Settings[RDCU_SET_MAX_PCI_BUS].Value = 0;
    Start.Version = RDCU_CONTRACT_VERSION;
    Start.Size = sizeof(RDCU_START);
    Start.Id.Vendor = Vendor;
    Start.Id.Device = Device;
    Start.Id.Class = RDCU_PCI_CLASS_EHCI;
    Start.Windows[0].Base = Win;
    Start.Windows[0].Length = sizeof(Win);
    Start.Windows[0].Kind = RDCU_WINDOW_MEMORY;
    Start.Settings = Settings;
    Start.SettingCount = RDCU_SET_COUNT;
    Start.SettingsVersion = RDCU_SET_TABLE_VERSION;
    Start.IrqMode = RDCU_IRQ_NONE;
    Start.PciCommand = 0x0006;
    Start.PciCommandValid = RDCU_TRUE;
}

static void NoViolation(void)
{
    int svc = 0, why = 0;

    if (FhViolationAt(0, &svc, &why)) {
        printf("     %s: %s\n", FhServiceName(svc), FhWhyName(why));
    }
    CHECK(FhViolations() == 0, "no call the contract forbids");
}

/* As NoViolation, where the halt ran on the second thread while the test's
   thread held the controller lock: the fake keeps one record of the lock,
   so the halt's notice of memory kept (RdcuSvcDmaKeep, made with no lock
   of its own) reads as made with the lock held. That one, and no other */
static void NoViolationButHaltKeep(void)
{
    int i, svc = 0, why = 0, other = 0;

    for (i = 0; FhViolationAt(i, &svc, &why); i++) {
        if (svc != FH_SVC_DMA_KEEP || why != FH_WHY_CTL_HELD) {
            printf("     %s: %s\n", FhServiceName(svc), FhWhyName(why));
            other++;
        }
    }
    CHECK(FhViolations() == 1 && other == 0, "no call the contract forbids but the halt's notice beside the held lock");
}

/* Model setup in work context with no callback running. */
static void ModelReset(void)
{
    memset(Win, 0, sizeof(Win));
    FrameFreeze = FrameStep = 0;
    FrameAt = 0;
    Cmd = 0;
    Sts = STS_HALTED;
    Intr = Frx = PerBase = AsyncBase = CtrlDs = CfgFlag = 0;
    memset(Portsc, 0, sizeof(Portsc));
    Hccp = 0;
    BmeClearedWhileRunning = 0;
    Gone = HaltNever = DoorbellDead = AssStuck = SchedLag = 0;
    AdvanceDeadline = 0;
    CmdWrites = ResetWrites = IaadWrites = RsSets = PortWrites = CfgFlagWrites = 0;
    RegT2 = RegAll = 0;
    HcsExtra = 0;
    HaltLag = HaltYield = StartResetHeld = StartRunHeld = 0;
    WatchStartCancel = StartCancelWrites = 0;
    IrqStatusMiss = IrqMaskStuck = IrqReadback = IrqReadMiss = 0;
    IrqMaskAt = HaltAt = RestoreAt = 0;
    IrqBeforeMask = 0;
}

/* a fresh fake, model and controller, created; work context */
static void Fresh(const char *Name, RDCU_U32 Vendor, RDCU_U32 Device)
{
    RDCU_PCI_ID id;

    Case = Name;
    FhReset();
    FhHostInit(&Host);
    Host.PciIntxReserved = RDCU_TRUE;
    Host.WaitHook = Hook;
    Host.Pci[0x04] = 0x06;
    ModelReset();
    FhRegRead = ModelRead;
    FhRegWrite = ModelWrite;
    FillStart(Vendor, Device);
    Arm(PT_NONE, 0, NULL);
    XchgFatal = XchgHostHalt = FirstHaltCall = HaltCalls = HaltStalls10 = CancelledSleeps = MainStalls = 0;
    ResetXchgs = ResetXchgsHeld = ResetPoisonSeen = ResetRelocks = 0;
    StallHook = NULL;
    DeferOn = 0;
    CancelAtWaitMs = 0;
    CancelReason = RDCU_CANCEL_NONE;
    Stalls100 = 0;
    FhStallHook = StallSeen;
    T2Alive = OnT2 = Halting = 0;
    FhSetContext(FH_CTX_WORK);
    memset(&id, 0, sizeof(id));
    id.Vendor = Vendor;
    id.Device = Device;
    id.Class = RDCU_PCI_CLASS_EHCI;
    Ctl = RDCU_NULL;
    Hc = NULL;
    E = NULL;
    CHECK(RdcuCoreEhci.CtlCreate(&Host, &id, &Ctl) == RDCU_OK && Ctl != RDCU_NULL, "created");
    if (Ctl != RDCU_NULL) {
        Hc = CTL_HC(Ctl);
        E = (EHC *)Hc->Priv;
    }
    MemCreated = FhMemLive;
}

static RDCU_STATUS StartIt(void)
{
    memset(&Started, 0, sizeof(Started));
    return RdcuCoreEhci.CtlStart(Ctl, &Start, &Started);
}

static RDCU_BOOL StopIt(RDCU_BOOL GoneArg)
{
    return RdcuCoreEhci.CtlStop(Ctl, GoneArg);
}

/* the close, the release and the destroy, the host's order after a stop */
static void EndIt(void)
{
    RdcuCoreEhci.CtlClose(Ctl);
    RdcuCoreEhci.CtlRelease(Ctl);
    RdcuCoreEhci.CtlDestroy(Ctl);
    Ctl = RDCU_NULL;
    Hc = NULL;
    E = NULL;
}

/* ---- Devices, pipes and transfers made by hand -------------------------- */

static USB_DEV *MkDev(int Index, UCHAR Speed, UCHAR Address, USB_DEV *TtHub, UCHAR TtPort)
{
    USB_DEV *d = HsDev(Hc, Index);

    memset(d, 0, sizeof(*d));
    d->Index = (UCHAR)Index;
    d->InUse = 1;
    d->Hc = Hc;
    d->Speed = Speed;
    d->Address = Address;
    d->Head.Ctl = (RDCU_CTL *)(void *)&Hc->Head;
    d->Ep0.Head.Ctl = d->Head.Ctl;
    d->Ep0.Dev = d;
    d->TtHub = TtHub;
    d->TtPort = TtPort;
    return d;
}

static int OpenEp(USB_DEV *D, USB_PIPE *P, UCHAR Addr, UCHAR Attr, USHORT Mps, UCHAR Interval)
{
    UCHAR ep[7];

    ep[0] = 7;
    ep[1] = USB_DT_ENDPOINT;
    ep[2] = Addr;
    ep[3] = Attr;
    ep[4] = (UCHAR)(Mps & 0xFF);
    ep[5] = (UCHAR)(Mps >> 8);
    ep[6] = Interval;
    return UsbOpenPipe(D, P, ep);
}

#define XF_MAX  8

static USB_XFER Xf[XF_MAX];
static int XfDone[XF_MAX];
static LONG XfStatus[XF_MAX];
static ULONG Pfns[4];
static UCHAR Buf[XF_MAX][1024];

static void XfComplete(USB_XFER *X)
{
    int i = (int)(X - Xf);

    XfDone[i]++;
    XfStatus[i] = X->Status;
}

/* transfer i on P, 512 bytes, on client pages or contiguous */
static int Submit(int I, USB_PIPE *P, int Pages)
{
    USB_XFER *x = &Xf[I];

    memset(x, 0, sizeof(*x));
    XfDone[I] = 0;
    XfStatus[I] = 0;
    x->Pipe = P;
    x->Buf = Buf[I];
    x->Length = 512;
    x->DirIn = P->DirIn;
    if (Pages) {
        Pfns[0] = 0x200;
        Pfns[1] = 0x201;
        x->Pfn = Pfns;
        x->PageOff = 0x100;
    } else {
        x->Phys = 0x00300000UL + (ULONG)I * 0x1000UL;
    }
    x->Complete = XfComplete;
    return UsbSubmit(x);
}

/* transfer i on P as a client's request (record 0056, step 7): on client
   pages, with an owner's transfer, so that the shared layer numbers it on
   P's outstanding list and holds it kept where the core retains it */
static RDCU_XFER Rx[XF_MAX];
static RDCU_DEVADDR RxPages[2] = { 0x00200000UL, 0x00201000UL };

static int SubmitClient(int I, USB_PIPE *P)
{
    memset(&Rx[I], 0, sizeof(Rx[I]));
    Rx[I].Pages = RxPages;
    Rx[I].PageCount = 2;
    Rx[I].PageOffset = 0x100;
    Rx[I].Length = 512;
    Xf[I].Req = RDCU_NULL;
    memset(&Xf[I], 0, sizeof(Xf[I]));
    XfDone[I] = 0;
    XfStatus[I] = 0;
    Xf[I].Pipe = P;
    Xf[I].Buf = Buf[I];
    Xf[I].Length = 512;
    Xf[I].DirIn = P->DirIn;
    Pfns[0] = 0x200;
    Pfns[1] = 0x201;
    Xf[I].Pfn = Pfns;
    Xf[I].PageOff = 0x100;
    Xf[I].Complete = XfComplete;
    Xf[I].Req = &Rx[I];
    return UsbSubmit(&Xf[I]);
}

static int OnKept(USB_XFER *X)
{
    USB_XFER *k;

    for (k = Hc->KeptHead; k != NULL; k = k->QNext) {
        if (k == X) {
            return 1;
        }
    }
    return 0;
}

/* ---- The one-transfer cancel (record 0065, question 1358, on the core's
   register model): several bulk transfers queued on one pipe, the middle
   one ended alone, the others completing normally and in order ---------- */

#include "qfake_ehci.h"

#define CO_MAX 82

static USB_XFER Cox[CO_MAX];
static int CoDone[CO_MAX];
static LONG CoStatus[CO_MAX];
static RDCU_XFER CoReq[CO_MAX];
static UCHAR CoBuf[CO_MAX][64];
static int CoOrder[CO_MAX];
static ULONG CoActual[CO_MAX];
static int CoOrderN;
static int CoCancelFrom;        /* the transfer whose callback cancels CoCancelOf */
static int CoCancelOf;
static RDCU_BOOL CoCancelAnswer;

static void CoComplete(USB_XFER *X)
{
    int i = (int)(X - Cox);

    CoDone[i]++;
    CoStatus[i] = X->Status;
    CoActual[i] = X->Actual;
    CoOrder[i] = ++CoOrderN;
    if (i == CoCancelFrom) {
        CoCancelFrom = -1;
        CoCancelAnswer = UsbDlXferCancelOne((RDCU_PIPE *)(void *)X->Pipe, &CoReq[CoCancelOf]);
    }
}

static int CoSubmitSize(int I, USB_PIPE *P, ULONG Size)
{
    memset(&CoReq[I], 0, sizeof(CoReq[I]));
    CoReq[I].Pipe = (RDCU_PIPE *)(void *)P;
    CoReq[I].Buffer = CoBuf[I];
    CoReq[I].Length = Size;
    CoReq[I].Direction = P->DirIn ? RDCU_DIR_IN : RDCU_DIR_OUT;
    CoDone[I] = 0;
    CoStatus[I] = 0;
    CoOrder[I] = 0;
    memset(&Cox[I], 0, sizeof(Cox[I]));
    Cox[I].Pipe = P;
    Cox[I].Buf = CoBuf[I];
    Cox[I].Phys = 0x00120000UL + (ULONG)I * 0x1000UL;
    Cox[I].Length = Size;
    Cox[I].DirIn = P->DirIn;
    Cox[I].Complete = CoComplete;
    Cox[I].Req = &CoReq[I];
    return UsbSubmit(&Cox[I]);
}

static int CoSubmit(int I, USB_PIPE *P)
{
    return CoSubmitSize(I, P, 64);
}

/* one deferred run, as the host's tick */
static void CoDeferred(void)
{
    FhSetContext(FH_CTX_DEFERRED);
    UsbCtlDeferred(Hc);
    FhSetContext(FH_CTX_WORK);
}

/* the transfer the core has, retired by the model as the controller would
   write it: its one qTD done with the whole 64 bytes, then a deferred run */
static void CoRetire(EQH *qb)
{
    if (qb != NULL && qb->Pipe->Cur != NULL) {
        qb->Td[qb->Pipe->Cur->Hc[2]][2] &= ~(TOK_ACTIVE | TOK_HALTED | (0x7FFFUL << 16));
    }
    CoDeferred();
}

/* ---- The halt on the second thread ------------------------------------- */

static RDCU_BOOL HaltAnswer;
static int HaltDone;

static void HaltFn(void)
{
    HaltCalls = 0;
    FirstHaltCall = 0;
    Halting = 1;
    HaltAnswer = RdcuCoreEhci.CtlHalt(Ctl);
    Halting = 0;
    HaltDone = 1;
}

static void ArmHalt(int Kind, int Nth)
{
    HaltAnswer = RDCU_FALSE;
    HaltDone = 0;
    RegT2 = 0;
    Arm(Kind, Nth, HaltFn);
}

/* ---- Cases ------------------------------------------------------------- */

/* The create: the state made once, the AMD-8111's EHCI refused with
   nothing allocated (section 6.1, G-a) */
static void CaseCreate(void)
{
    RDCU_PCI_ID id;
    RDCU_CTL *c = (RDCU_CTL *)(void *)&Host;

    Case = "create";
    FhReset();
    FhHostInit(&Host);
    FhSetContext(FH_CTX_WORK);
    memset(&id, 0, sizeof(id));
    id.Vendor = 0x1022;
    id.Device = 0x7463;
    id.Class = RDCU_PCI_CLASS_EHCI;
    CHECK(RdcuCoreEhci.CtlCreate(&Host, &id, &c) == RDCU_E_NOT_SUPPLIED, "the AMD-8111's EHCI refused");
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "nothing allocated for it");
    CHECK(RdcuCoreEhci.Class == RDCU_PCI_CLASS_EHCI && RdcuCoreEhci.Version == RDCU_CONTRACT_VERSION,
          "the table's class and version");
    /* the device layer's members the shared layer's (src/common/rdcudev.c;
       record 0056, step 7, whose cases are test_ctdev.c's) */
    CHECK(RdcuCoreEhci.XferSubmit == UsbDlXferSubmit && RdcuCoreEhci.XferCancelRequest == UsbDlXferCancelRequest &&
          RdcuCoreEhci.XferCancel == UsbDlXferCancel && RdcuCoreEhci.DevControl == UsbDlDevControl &&
          RdcuCoreEhci.DevControlData == UsbDlDevControlData && RdcuCoreEhci.DevInfo == UsbDlDevInfo &&
          RdcuCoreEhci.DevPipe0 == UsbDlDevPipe0, "the device layer's entries the shared layer's (step 7)");
    CHECK(RdcuCoreEhci.XferCancelOne == UsbDlXferCancelOne, "the one-transfer cancel the shared layer's (record 0065)");
    CHECK(RdcuCoreEhci.DevSelectConfig == UsbDlDevSelectConfig,
          "RdcuDevSelectConfig the shared layer's since record 0071, section 10");
    CHECK(RdcuCoreEhci.PipeOpen == UsbDlPipeOpen && RdcuCoreEhci.PipeClose == UsbDlPipeClose &&
          RdcuCoreEhci.PipeReset == UsbDlPipeReset, "a pipe's open, close and reset the shared layer's");
    CHECK(RdcuCoreEhci.DevSelectAlt == UsbDlDevSelectAlt && RdcuCoreEhci.DevReset == UsbDlDevReset,
          "RdcuDevSelectAlt and RdcuDevReset the shared layer's since step 7's rest (question 1234)");

    Fresh("create", 0x8086, 0x293A);
    CHECK(Hc != NULL && E != NULL && (void *)Ctl == (void *)&Hc->Head, "the handle is USB_HC's head");
    CHECK(Hc->Head.Core == &RdcuCoreEhci && Hc->Ops == &EhciOps && Hc->Type == HC_EHCI, "its table and type");
    CHECK(E->Hc == Hc && E->IsoFirst != NULL && !E->Started && EHCP(Hc) == NULL, "EHC made, not started");
    CHECK(FhDmaLive == 0, "no DMA memory at the create");
    CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_BUSY, "EHCI NONE before start is busy");
    CHECK(RegAll == 0 && Host.PciReads == 0 && Host.PciWrites == 0 &&
          Host.IrqSyncCalls == 0, "EHCI NONE before start makes no register, PCI or IRQ sync access");
    CHECK(FhMemLive > 0, "plain memory at the create");
    RdcuCoreEhci.CtlDestroy(Ctl);
    CHECK(FhMemLive == 0, "the destroy frees what the create made");
    NoViolation();
}

/* The start, the stop, the release and the destroy; the host's steps, the
   started values, the mode the start reads from RDCU_START.IrqMode */
static void CaseLife(void)
{
    RDCU_STATUS s;

    Fresh("life", 0x8086, 0x293A);
    s = StartIt();
    CHECK(s == RDCU_OK, "started");
    CHECK(Host.StepCount == 2 && Host.StepSeen[0] == RDCU_STEP_BEFORE_RESET &&
          Host.StepSeen[1] == RDCU_STEP_BEFORE_ENABLE, "the two steps of the start, in order");
    CHECK(Started.DeferredPeriodMs == 10 && Started.WorkPeriodMs == 100, "the periods stated");
    CHECK(Hc->Running && E->Started && EHCP(Hc) == E, "running, started");
    CHECK((Cmd & CMD_RS) && (Cmd & CMD_SCHED) == CMD_SCHED && !(Sts & STS_HALTED), "the model runs");
    CHECK(Intr == 0 && !E->IrqEnable && !E->IrqBuilt, "polled: nothing enabled, IrqBuilt clear");
    CHECK(CfgFlag == 1 && Hc->NumPorts == NPORTS, "CONFIGFLAG 1, two ports");
    CHECK(CfgFlagWrites == 1 && CfgFlagRs == 1, "the ports are taken once the controller runs");
    CHECK(ResetWrites == 1 && ResetDma != 0 && ResetDma == FhDmaLive,
          "no memory is made between the reset and the ports");
    CHECK(CfgInOneHold && UnlockedAfterReset, "the reset and the ports in one hold of the lock");
    /* the snapshot (design record 0072, section 2) */
    {
        static unsigned char img[2048];
        RDCU_SIZE n = 0;
        RDCU_U32 ra, pa, sa;
        RDCU_U32 nb = 0;
        int port;

        memset(img, 0xEE, sizeof(img));
        CHECK(RdcuCoreEhci.CtlSnapshot(Ctl, img, sizeof(img), &n) == RDCU_OK && n == SnapW(img, 16),
              "the snapshot whole");
        CHECK(SnapW(img, 20) == RDCU_LOG_CORE_EHCI && SnapW(img, 28) == 0, "EHCI's image, its registers read");
        ra = SNAPB(img, RDCU_SNAPB_REGS_AT);
        pa = SNAPB(img, RDCU_SNAPB_PORTS_AT);
        sa = SNAPB(img, RDCU_SNAPB_SCHED_AT);
        CHECK(SNAPB(img, RDCU_SNAPB_REG_WORDS) == 11 && SNAPB(img, RDCU_SNAPB_SCHED_WORDS) == 5 &&
                  SNAPB(img, RDCU_SNAPB_PORT_COUNT) == NPORTS,
              "eleven registers, five schedule words, the ports");
        CHECK(SnapW(img, ra) == MmioRd32(E->Cap) && SnapW(img, ra + 4) == MmioRd32(E->Cap + 4) &&
                  SnapW(img, ra + 8) == MmioRd32(E->Cap + 8),
              "the capability words");
        CHECK(SnapW(img, ra + 12) == OpRd(E, EOP_USBCMD) && SnapW(img, ra + 16) == OpRd(E, EOP_USBSTS) &&
                  SnapW(img, ra + 20) == OpRd(E, EOP_USBINTR) && SnapW(img, ra + 32) == OpRd(E, EOP_PERIODICBASE) &&
                  SnapW(img, ra + 36) == OpRd(E, EOP_ASYNCLISTADDR) && SnapW(img, ra + 40) == OpRd(E, EOP_CONFIGFLAG),
              "the operational registers");
        for (port = 1; port <= NPORTS; port++) {
            CHECK(SnapW(img, pa + 12 * (RDCU_U32)(port - 1)) == OpRd(E, EOP_PORTSC(port)), "each PORTSC");
        }
        CHECK(SnapW(img, sa) == E->FramesPhys && SnapW(img, sa + 4) == E->Frames[0] &&
                  SnapW(img, sa + 8) == E->AsyncHead.QhPhys && SnapW(img, sa + 12) == E->AsyncHead.Qh[0] &&
                  SnapW(img, sa + 16) == E->TreePhys[0],
              "the frame list, the asynchronous head, the tree's root");
        /* empty powered ports: their first poll makes no line though the
           status carries the high-speed bits (record 0072, section 6) */
        FhSetContext(FH_CTX_WORK);
        (void)RdcuCoreEhci.CtlWork(Ctl, &nb);
        CHECK(Hc->Counts[RDCU_CTLC_PORT_CHANGES] == 0 && Hc->PortSeen[1] == 0 && Hc->PortSeen[2] == 0,
              "empty ports: no change seen");
        /* asleep: the registers not read */
        E->Asleep = 1;
        CHECK(RdcuCoreEhci.CtlSnapshot(Ctl, img, sizeof(img), &n) == RDCU_OK && SnapW(img, 28) == RDCU_SNAPF_NO_REGISTERS &&
                  SnapW(img, ra) == RDCU_SNAP_NONE,
              "Asleep: no register read");
        E->Asleep = 0;
    }
    CHECK(FhMemLive == MemCreated, "the start allocates no plain memory");
    CHECK(FhDmaLive > 0, "the start's DMA memory");
    {
        int writes = CmdWrites;
        int dma = FhDmaLive;

        CHECK(StartIt() == RDCU_E_BUSY, "a second start refused");
        Start.Size = sizeof(RDCU_START) - 4;
        CHECK(StartIt() == RDCU_E_PARAM, "a start too short refused");
        Start.Size = sizeof(RDCU_START);
        CHECK(CmdWrites == writes && (Cmd & CMD_RS) && Hc->Running && E->Started, "nothing touched by either");
        CHECK(FhDmaLive == dma && FhMemLive == MemCreated && Host.StepCount == 2, "nothing taken, no step asked");
    }
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    CHECK(Host.StepCount == 3 && Host.StepSeen[2] == RDCU_STEP_HALTED, "the halted step");
    CHECK(!(Cmd & CMD_RS) && (Sts & STS_HALTED) && CfgFlag == 0, "halted, its ports to the companion");
    RdcuCoreEhci.CtlClose(Ctl);
    RdcuCoreEhci.CtlRelease(Ctl);
    CHECK(!E->Started && EHCP(Hc) == NULL, "released: the started word cleared");
    CHECK(FhDmaLive == 0, "every DMA page given back");
    CHECK(FhMemLive == MemCreated, "the state stays");
    /* after the release: the schedule's memory freed, its words none and
       no register read (design record 0072, section 2) */
    {
        static unsigned char img[2048];
        RDCU_SIZE n = 0;
        RDCU_U32 sa, i;
        int none = 1;

        CHECK(RdcuCoreEhci.CtlSnapshot(Ctl, img, sizeof(img), &n) == RDCU_OK &&
                  SnapW(img, 28) == RDCU_SNAPF_NO_REGISTERS,
              "released: the snapshot, no register read");
        sa = SNAPB(img, RDCU_SNAPB_SCHED_AT);
        for (i = 0; i < SNAPB(img, RDCU_SNAPB_SCHED_WORDS); i++) {
            if (SnapW(img, sa + 4 * i) != RDCU_SNAP_NONE) {
                none = 0;
            }
        }
        CHECK(none, "released: every schedule word none");
    }
    CHECK(Host.DmaKept == 0, "no memory kept");
    RdcuCoreEhci.CtlDestroy(Ctl);
    CHECK(FhMemLive == 0, "all freed at the destroy");
    NoViolation();

    Fresh("life, interrupts", 0x8086, 0x293A);
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(StartIt() == RDCU_OK, "started");
    CHECK(Host.StepCount == 2 && E->IrqBuilt, "IrqBuilt from IrqMode");
    CHECK(E->IrqEnable && Intr == STS_INTR, "switched on inside the start, after its steps (section 6.1)");
    CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !E->IrqEnable && Intr == 0, "polled");
    CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_OK, "delivery switched on again");
    CHECK(E->IrqEnable && Intr == STS_INTR, "USBINTR enabled");
    CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_MESSAGE) == RDCU_E_PARAM, "another mode refused");
    CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !E->IrqEnable && Intr == 0, "back to polled");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    NoViolation();
}

/* Two starts of one controller: no state allocated by a start or a
   release, every field of EHC poisoned after the release and reset by the
   next start but Hc and IsoFirst's memory, whose content is reset
   (section 5.6) */
static void CaseTwoStarts(void)
{
    ULONG **iso;
    int i;
    int dirty = 0;

    Fresh("two starts", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "first start");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "first stop proven");
    RdcuCoreEhci.CtlClose(Ctl);
    RdcuCoreEhci.CtlRelease(Ctl);
    CHECK(FhMemLive == MemCreated && FhDmaLive == 0, "back to the create's memory");
    iso = E->IsoFirst;
    memset(E, 0xA5, sizeof(*E));
    E->Hc = Hc;
    E->IsoFirst = iso;
    E->Started = 0;
    memset(iso, 0xA5, 1024 * sizeof(ULONG *));
    CHECK(StartIt() == RDCU_OK, "second start");
    CHECK(FhMemLive == MemCreated, "the second start allocates no plain memory");
    CHECK(E->Hc == Hc && E->IsoFirst == iso, "Hc and IsoFirst kept");
    for (i = 0; i < 1024; i++) {
        if (iso[i] != NULL) {
            dirty++;
        }
    }
    CHECK(dirty == 0, "IsoFirst's content reset");
    CHECK(E->HostHalt == 0 && E->CoreHalt == 0 && E->Suspending == 0 && E->Asleep == 0, "the marks reset");
    CHECK(E->CtlWriters == 0 && E->RegUsers == 0 && E->FatalWord == 0, "the counts and the pending word reset");
    CHECK(E->Kept == NULL && E->Held == NULL && E->Tts == NULL && E->IsoList == NULL, "the lists reset");
    CHECK(E->Fence == 0 && E->ClockResolutionMs == 0 && E->SmbusRevRead == 0 && E->HandoffResult == 0, "the rest reset");
    CHECK(E->Fatal == 0 && E->SuspendAt == 0 && E->IrqEnable == 0 && E->StepFail == RDCU_OK, "and the words of the row");
    dirty = 0;
    for (i = 0; i < USB_SCHED_FRAMES * 8; i++) {
        if (E->Load[i] != 0) {
            dirty++;
        }
    }
    for (i = 0; i < USB_SCHED_NODES; i++) {
        if (E->TreeFirst[i] != NULL) {
            dirty++;
        }
    }
    CHECK(dirty == 0 && E->IntHead.Next == NULL, "the tree's load and lists reset");
    CHECK(E->Started == 1 && E->BmeOn == 1, "started, bus mastering on");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "second stop proven");
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    NoViolation();
}

/* The start's reset of EHC's row and its started word in one hold of the
   lock, the five words the halt, the handler, the suspend and the resume
   exchange or add reset by exchange, nothing of the row reset before the
   hold (design record 0056, sections 5.6 and 5.7; question 1184) */
static void CaseResetUnderLock(void)
{
    Fresh("the start's reset of EHC in the lock's hold", 0x8086, 0x293A);
    E->SuspendAt = RESET_POISON;
    E->UfExt = RESET_POISON;
    E->Load[0] = RESET_POISON;
    E->CoreHalt = 1;
    E->HandoffResult = USB_ERR_NODEV;
    E->HostHalt = E->RegUsers = E->Asleep = E->CtlWriters = E->FatalWord = 1;
    ResetXchgs = ResetXchgsHeld = ResetPoisonSeen = ResetRelocks = 0;
    CHECK(StartIt() == RDCU_OK, "started");
    CHECK(ResetXchgs == 5, "HostHalt, RegUsers, Asleep, CtlWriters and FatalWord reset by exchange, before the started word");
    CHECK(ResetXchgsHeld == 5, "each with the controller lock held");
    CHECK(ResetPoisonSeen, "nothing of the row reset before the hold");
    CHECK(ResetRelocks == 0, "the started word set in the same hold");
    CHECK(E->Started && EHCP(Hc) == E, "started");
    CHECK(E->HostHalt == 0 && E->RegUsers == 0 && E->Asleep == 0 && E->CtlWriters == 0 && E->FatalWord == 0,
          "the five words reset");
    CHECK(E->SuspendAt == 0 && E->CoreHalt == 0 && E->HandoffResult == 0, "the row's poison reset");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped, proven");
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    NoViolation();
}

/* The host's steps refusing the start: its own status answered, the
   controller halted, the release giving back what the start took */
static void CaseSteps(void)
{
    Fresh("step before reset refused", 0x8086, 0x293A);
    Host.StepAnswer[RDCU_STEP_BEFORE_RESET] = RDCU_E_BUSY;
    CHECK(StartIt() == RDCU_E_BUSY, "the host's own status");
    CHECK(Host.StepCount == 1, "no later step asked");
    CHECK(!(Cmd & CMD_RS) && (Sts & STS_HALTED) && RsSets == 0, "never run");
    CHECK(!Hc->Running && Host.DmaKept == 0, "not running, nothing kept");
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    NoViolation();

    Fresh("step before enable refused", 0x8086, 0x293A);
    Host.StepAnswer[RDCU_STEP_BEFORE_ENABLE] = RDCU_E_IO;
    CHECK(StartIt() == RDCU_E_IO, "the host's own status");
    CHECK(Host.StepCount == 2 && RsSets == 1, "refused after the masked start");
    CHECK(!BmeClearedWhileRunning && !(Host.Pci[4] & 4),
          "EHCI halts before clearing BME on enable refusal");
    CHECK(!(Cmd & CMD_RS) && (Sts & STS_HALTED), "halted again");
    CHECK(!Hc->Running && Host.DmaKept == 0, "not running, nothing kept");
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    NoViolation();

    Fresh("start, the halt never seen", 0x8086, 0x293A);
    Host.StepAnswer[RDCU_STEP_BEFORE_ENABLE] = RDCU_E_IO;
    HaltNever = 1;
    CHECK(StartIt() == RDCU_E_IO, "refused");
    CHECK(Hc->DmaKept && Host.DmaKept >= 1 && (Host.Pci[4] & 4),
          "unproved EHCI halt keeps DMA and leaves BME alone");
    CHECK(CfgFlagWrites == 2 && CfgFlag == 0, "its ports back with the companions all the same");
    RdcuCoreEhci.CtlClose(Ctl);
    RdcuCoreEhci.CtlRelease(Ctl);
    CHECK(FhDmaLive > 0, "nothing given back");
    RdcuCoreEhci.CtlDestroy(Ctl);
    CHECK(FhMemLive > 0, "the state kept for the run");
    NoViolation();

    Fresh("start, gone", 0x8086, 0x293A);
    Gone = 1;
    CHECK(StartIt() == RDCU_E_GONE, "gone");
    NoViolation();
}

/* EhciSmbusRev on the contract: the settings latched and the host's read
   of another function (RdcuSvcPciReadAt) in place of the seam's */
static void CaseSmbus(void)
{
    Fresh("SMBus revision read", 0x1002, 0x4396);
    Host.ReadAtBdf = (0UL << 8) | (0x14UL << 3) | 0UL;
    memset(Host.ReadAtCfg, 0, sizeof(Host.ReadAtCfg));
    Host.ReadAtCfg[0] = 0x02;
    Host.ReadAtCfg[1] = 0x10;
    Host.ReadAtCfg[2] = 0x85;
    Host.ReadAtCfg[3] = 0x43;
    Host.ReadAtCfg[8] = 0x3A;
    Host.ReadAtCfg[0x0E] = 0x80;
    CHECK(StartIt() == RDCU_OK, "started");
    CHECK(E->SmbusRevRead && E->SmbusRev == 0x3A, "the SMBus function's revision found by the host's read");
    CHECK((Host.Pci[0x53] & 0x08) != 0, "the SB700 fix made");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    EndIt();
    NoViolation();

    Fresh("SMBus revision given", 0x1002, 0x4396);
    Settings[RDCU_SET_AMD_SMBUS_REV].Value = 0x20;
    Host.ReadAtBdf = (0UL << 8) | (0x14UL << 3) | 0UL;
    Host.ReadAtCfg[8] = 0x3A;
    CHECK(StartIt() == RDCU_OK, "started");
    CHECK(E->SmbusRev == 0x20 && (Host.Pci[0x53] & 0x08) == 0, "the setting's revision, no fix");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    EndIt();
    NoViolation();
}

/* The doorbell, a turn: rung on a running controller, refused by each of
   the three marks */
static void CaseDoorbell(void)
{
    USB_DEV *d;
    USB_PIPE p;
    USB_PIPE p2;

    Fresh("doorbell", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &p, 0x81, USB_EP_BULK, 512, 0) == USB_OK, "a bulk pipe opened");
    UsbClosePipe(&p);
    CHECK(IaadWrites == 1, "the doorbell rung once");
    CHECK(E->CtlWriters == 0 && E->RegUsers == 0, "the turn and the user ended");

    /* the host's halt marked: refused, the halt read */
    CHECK(OpenEp(d, &p2, 0x82, USB_EP_BULK, 512, 0) == USB_OK, "a second bulk pipe opened");
    CHECK(RdcuCoreEhci.CtlHalt(Ctl) == RDCU_TRUE, "the host's halt seen");
    AssStuck = 1;
    UsbClosePipe(&p2);
    CHECK(IaadWrites == 1 && !(Cmd & CMD_RS), "refused by HostHalt: no doorbell, Run/Stop not written again");
    CHECK(E->CtlWriters == 0 && E->RegUsers == 0, "the turn and the user ended");
    d->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    NoViolation();

    Fresh("doorbell refused by the suspend's mark", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &p, 0x81, USB_EP_BULK, 512, 0) == USB_OK, "a bulk pipe opened");
    E->Suspending = 1;
    Cmd &= ~CMD_RS;
    Sts |= STS_HALTED;
    AssStuck = 1;
    UsbClosePipe(&p);
    CHECK(IaadWrites == 0 && RsSets == 1, "no doorbell; the suspend's halt waited for");
    E->Suspending = 0;
    d->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    NoViolation();
}

/* The pending word (section 5.4): the handler publishes by an exchange,
   the poll takes it by one; an error published just before the take is
   seen by it, one just after by the next poll; the controller failed is
   halted under the core's mark, which refuses the doorbell */
static void PendingHandler(void)
{
    int was = FhContext();

    Sts |= STS_HSE;
    FhSetContext(FH_CTX_INTERRUPT);
    (void)RdcuCoreEhci.CtlInterrupt(Ctl);
    FhSetContext(was);
}

static void CasePending(void)
{
    USB_DEV *d;
    USB_PIPE p;

    Fresh("pending word", 0x8086, 0x293A);
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(StartIt() == RDCU_OK, "started");
    CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_OK, "live");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &p, 0x81, USB_EP_BULK, 512, 0) == USB_OK, "a bulk pipe opened");
    Sts |= STS_HSE;
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCoreEhci.CtlInterrupt(Ctl) == RDCU_TRUE, "claimed");
    FhSetContext(FH_CTX_WORK);
    CHECK(XchgFatal == 1 && E->FatalWord == 1 && !(Sts & STS_HSE), "published by an exchange, acknowledged");
    CHECK(Host.Kicks >= 1, "kicked");
    CHECK(!Hc->Failed, "not failed by the handler");
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCoreEhci.CtlDeferred(Ctl);
    FhSetContext(FH_CTX_WORK);
    CHECK(XchgFatal == 2 && E->FatalWord == 0, "taken by an exchange");
    CHECK(Hc->Failed && E->CoreHalt && !(Cmd & CMD_RS) && (Sts & STS_HALTED), "failed, halted, the core's mark");
    CHECK(Host.Failed == 1, "the failure told");
    AssStuck = 1;
    UsbClosePipe(&p);
    CHECK(IaadWrites == 0, "the doorbell refused by the core's mark");
    d->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped, proven");
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    NoViolation();

    Fresh("pending word, published before the take", 0x8086, 0x293A);
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(StartIt() == RDCU_OK, "started");
    CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_OK, "live");
    Arm(PT_FATAL_TAKE, 1, PendingHandler);
    PtNested = 1;
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCoreEhci.CtlDeferred(Ctl);
    FhSetContext(FH_CTX_WORK);
    CHECK(Hc->Failed, "the poll that read USBSTS before it fails the controller");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    EndIt();
    NoViolation();

    Fresh("pending word, published after the take", 0x8086, 0x293A);
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(StartIt() == RDCU_OK, "started");
    CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_OK, "live");
    Arm(PT_FATAL_AFTER, 1, PendingHandler);
    PtNested = 1;
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCoreEhci.CtlDeferred(Ctl);
    CHECK(!Hc->Failed && E->FatalWord == 1, "not seen by that poll, kept");
    RdcuCoreEhci.CtlDeferred(Ctl);
    FhSetContext(FH_CTX_WORK);
    CHECK(Hc->Failed, "seen by the next poll");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    EndIt();
    NoViolation();
}

/* The stop's retirement, the halt proven: every queue taken back with no
   wait, every transfer ended as aborted, the closes freeing every
   descriptor, the release giving every page back */
static void CaseRetireProven(void)
{
    USB_DEV *d;
    USB_PIPE pb, pb2, pi, pg, ps;
    EQH *qb;
    EISO *iso;
    int i;

    Fresh("retirement, proven", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &pb, 0x81, USB_EP_BULK, 512, 0) == USB_OK, "bulk IN");
    CHECK(OpenEp(d, &pb2, 0x02, USB_EP_BULK, 512, 0) == USB_OK, "bulk OUT");
    CHECK(OpenEp(d, &pi, 0x83, USB_EP_INTERRUPT, 64, 4) == USB_OK, "interrupt IN");
    CHECK(OpenEp(d, &pg, 0x84, USB_EP_INTERRUPT, 64, 4) == USB_OK, "a second interrupt IN");
    CHECK(OpenEp(d, &ps, 0x85, USB_EP_ISOCH, 512, 1) == USB_OK, "isochronous IN");
    CHECK(Submit(0, &pb, 1) == USB_OK, "page-backed bulk transfer");
    CHECK(Submit(1, &pb2, 0) == USB_OK, "contiguous bulk transfer");
    CHECK(Submit(2, &pi, 1) == USB_OK, "page-backed interrupt transfer");
    pg.TtHold = USB_TT_HELD;
    CHECK(Submit(3, &pg, 1) == USB_OK && (pg.TtHold & USB_TT_DEFERRED), "a transfer held behind a Clear TT Buffer");
    qb = (EQH *)pb.HcPriv;
    iso = (EISO *)ps.HcPriv;
    IsoLink(E, iso, 0, 5);
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    CHECK(qb->Qh[4] == qb->TdPhys[qb->Dummy] && qb->Qh[5] == LINK_T, "the queue head's overlay idle");
    CHECK(SW_LINKED(IsoTd(iso)[0]) == 0 && E->IsoFirst[5] == NULL, "the isochronous descriptor unlinked");
    CHECK(pb.HcPriv != NULL && pi.HcPriv != NULL && ps.HcPriv != NULL, "the pipes' state still named");
    CHECK(Hc->KeptHead == NULL, "nothing held");
    RdcuCoreEhci.CtlClose(Ctl);
    UsbClosePipe(&pb);
    UsbClosePipe(&pb2);
    UsbClosePipe(&pi);
    UsbClosePipe(&pg);
    UsbClosePipe(&ps);
    d->InUse = 0;
    CHECK(E->AsyncHead.Next == NULL && E->IntHead.Next == NULL && E->IsoList == NULL, "every list empty");
    RdcuCoreEhci.CtlRelease(Ctl);
    for (i = 0; i < 4; i++) {
        CHECK(XfDone[i] == 1 && XfStatus[i] == USB_ERR_ABORTED, "each transfer ended as aborted, once");
    }
    CHECK(FhDmaLive == 0, "every page given back");
    CHECK(FhMemLive == MemCreated, "every pipe's plain memory freed");
    RdcuCoreEhci.CtlDestroy(Ctl);
    CHECK(FhMemLive == 0, "all freed");
    NoViolation();
}

/* The halt not proven (section 5.5): the queue heads and the ring kept
   where they are and no longer named by their pipes; transfers on client
   pages given to the core held, never ended, while the model writes their
   pages; contiguous and gate-held ones ended as aborted; the detach's
   closes free nothing; the release and the destroy give nothing back */
static void CaseRetireUnproven(void)
{
    USB_DEV *d;
    USB_PIPE pb, pb2, pi, pg, ps;
    int dma;
    int mem;

    Fresh("retirement, not proven", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &pb, 0x81, USB_EP_BULK, 512, 0) == USB_OK, "bulk IN");
    CHECK(OpenEp(d, &pb2, 0x02, USB_EP_BULK, 512, 0) == USB_OK, "bulk OUT");
    CHECK(OpenEp(d, &pi, 0x83, USB_EP_INTERRUPT, 64, 4) == USB_OK, "interrupt IN");
    CHECK(OpenEp(d, &pg, 0x84, USB_EP_INTERRUPT, 64, 4) == USB_OK, "a second interrupt IN");
    CHECK(OpenEp(d, &ps, 0x85, USB_EP_ISOCH, 512, 1) == USB_OK, "isochronous IN");
    CHECK(Submit(0, &pb, 1) == USB_OK, "page-backed bulk transfer");
    CHECK(Submit(1, &pb2, 0) == USB_OK, "contiguous bulk transfer");
    CHECK(Submit(2, &pi, 1) == USB_OK, "page-backed interrupt transfer");
    pg.TtHold = USB_TT_HELD;
    CHECK(Submit(3, &pg, 1) == USB_OK, "a transfer held behind a Clear TT Buffer");
    HaltNever = 1;
    CHECK(StopIt(RDCU_FALSE) == RDCU_FALSE, "the stop not proven");
    CHECK(Host.DmaKept >= 1, "the memory kept, told");
    CHECK(pb.HcPriv == NULL && pb2.HcPriv == NULL && pi.HcPriv == NULL && pg.HcPriv == NULL &&
          ps.HcPriv == NULL, "no pipe names its state");
    CHECK(E->AsyncHead.Next != NULL && E->IntHead.Next != NULL && E->IsoList != NULL, "the state kept on its lists");
    CHECK(OnKept(&Xf[0]) && OnKept(&Xf[2]) && Xf[0].Busy && Xf[2].Busy, "the page-backed transfers held");
    /* the controller writes the client's pages after the stop */
    memset(Buf[0], 0x5A, sizeof(Buf[0]));
    memset(Buf[2], 0x5A, sizeof(Buf[2]));
    dma = FhDmaLive;
    mem = FhMemLive;
    RdcuCoreEhci.CtlClose(Ctl);
    UsbClosePipe(&pb);
    UsbClosePipe(&pb2);
    UsbClosePipe(&pi);
    UsbClosePipe(&pg);
    UsbClosePipe(&ps);
    d->InUse = 0;
    CHECK(FhDmaLive == dma && FhMemLive == mem, "the closes free nothing");
    RdcuCoreEhci.CtlRelease(Ctl);
    CHECK(XfDone[1] == 1 && XfStatus[1] == USB_ERR_ABORTED, "the contiguous transfer ended as aborted");
    CHECK(XfDone[3] == 1 && XfStatus[3] == USB_ERR_ABORTED, "the gate-held transfer ended as aborted");
    CHECK(XfDone[0] == 0 && XfDone[2] == 0, "the held transfers never ended");
    CHECK(FhDmaLive == dma, "the release gives nothing back");
    RdcuCoreEhci.CtlDestroy(Ctl);
    CHECK(FhMemLive == mem, "the destroy frees nothing");
    NoViolation();
}

/* A doorbell not answered: the queue head kept (QhKeep), its transfer on
   client pages held on Held; a proven stop ends it and the release frees
   the queue head; a stop not proven keeps both */
static void CaseKept(void)
{
    USB_DEV *d;
    USB_PIPE pb;
    USB_PIPE pb2;

    Fresh("unlink not proven, then a proven stop", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &pb, 0x81, USB_EP_BULK, 512, 0) == USB_OK, "bulk IN");
    CHECK(Submit(0, &pb, 1) == USB_OK, "page-backed transfer");
    DoorbellDead = 1;
    UsbClosePipe(&pb);
    CHECK(E->Kept != NULL && E->Held == &Xf[0] && Xf[0].Busy && XfDone[0] == 0, "kept and held");
    DoorbellDead = 0;
    d->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    CHECK(E->Held == NULL, "the held transfer ended at the halt");
    EndIt();
    CHECK(XfDone[0] == 1 && XfStatus[0] == USB_ERR_ABORTED, "called back, aborted");
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    NoViolation();

    Fresh("unlink not proven, then a stop not proven", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &pb, 0x81, USB_EP_BULK, 512, 0) == USB_OK, "bulk IN");
    CHECK(Submit(0, &pb, 1) == USB_OK, "page-backed transfer");
    DoorbellDead = 1;
    UsbClosePipe(&pb);
    d->InUse = 0;
    HaltNever = 1;
    CHECK(StopIt(RDCU_FALSE) == RDCU_FALSE, "the stop not proven");
    EndIt();
    CHECK(XfDone[0] == 0 && Xf[0].Busy, "the held transfer never ended");
    CHECK(FhMemLive > 0 && FhDmaLive > 0, "nothing given back");
    NoViolation();

    Fresh("unlink not proven, then gone and fenced", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &pb, 0x81, USB_EP_BULK, 512, 0) == USB_OK, "bulk IN");
    CHECK(Submit(0, &pb, 1) == USB_OK, "page-backed transfer");
    DoorbellDead = 1;
    UsbClosePipe(&pb);
    d->InUse = 0;
    Host.BusMasterAnswer = RDCU_OK;
    CHECK(StopIt(RDCU_TRUE) == RDCU_FALSE, "gone: not proven");
    CHECK(Host.BusMasterOffs == 1, "fenced");
    CHECK(E->Held == NULL, "the held transfer ended once the fence was made");
    EndIt();
    CHECK(XfDone[0] == 1 && XfStatus[0] == USB_ERR_ABORTED, "called back, aborted");
    NoViolation();

    Fresh("unlink not proven, then gone, the fence refused", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &pb, 0x81, USB_EP_BULK, 512, 0) == USB_OK, "bulk IN");
    CHECK(Submit(0, &pb, 1) == USB_OK, "page-backed transfer");
    DoorbellDead = 1;
    UsbClosePipe(&pb);
    d->InUse = 0;
    Host.BusMasterAnswer = RDCU_E_FAILED;
    CHECK(StopIt(RDCU_TRUE) == RDCU_FALSE, "gone: not proven");
    CHECK(E->Held == &Xf[0], "the held transfer still held");
    EndIt();
    CHECK(XfDone[0] == 0, "never ended");
    NoViolation();

    /* a client's request (step 7): held kept through the shared layer,
       never on Held, so that neither the halt's end of Held nor the
       failure's ends it, and a cancel waiting on its pipe is answered */
    Fresh("a client's request at an unlink not proven, then a proven stop", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &pb, 0x81, USB_EP_BULK, 512, 0) == USB_OK, "bulk IN");
    CHECK(SubmitClient(0, &pb) == USB_OK && pb.OutHead == &Xf[0], "a client's request, outstanding");
    DoorbellDead = 1;
    UsbClosePipe(&pb);
    CHECK(E->Kept != NULL && E->Held == NULL && pb.Kept && pb.OutHead == NULL && XfDone[0] == 0,
          "the queue head kept; the request held kept, not on Held, off its outstanding list");
    DoorbellDead = 0;
    d->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    EndIt();
    CHECK(XfDone[0] == 0 && Host.KeptCount == 1 && Host.KeptDoneCount == 1,
          "never called back; told kept once, the start's end told");
    NoViolation();

    Fresh("a client's request at a fatal error whose halt is not seen", 0x8086, 0x293A);
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(StartIt() == RDCU_OK, "started");
    CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_OK, "live");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &pb, 0x81, USB_EP_BULK, 512, 0) == USB_OK, "bulk IN");
    CHECK(SubmitClient(0, &pb) == USB_OK, "a client's request");
    CHECK(OpenEp(d, &pb2, 0x82, USB_EP_BULK, 512, 0) == USB_OK, "a second bulk pipe");
    CHECK(Submit(1, &pb2, 1) == USB_OK, "the core's own on it, on client pages");
    HaltNever = 1;
    PendingHandler();
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCoreEhci.CtlDeferred(Ctl);
    FhSetContext(FH_CTX_WORK);
    CHECK(Hc->Failed && Hc->DmaKept, "failed, its halt not seen");
    CHECK(pb.Kept && pb.OutHead == NULL && XfDone[0] == 0 && Host.KeptCount == 1,
          "the client's request held kept and told by the deferred run");
    CHECK(E->Held == &Xf[1] && XfDone[1] == 0, "the core's own on Held");
    d->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_FALSE, "the stop not proven");
    EndIt();
    CHECK(XfDone[0] == 0 && Host.KeptCount == 1, "never called back, told once");
    NoViolation();
}

/* Split pipes behind a hub with a translator per port (record 0046) and
   behind a single one: the budgets kept by the stop not proven, given
   back by the closes after a proven one */
static void CaseMtt(void)
{
    USB_DEV *hub, *a, *b;
    USB_PIPE pa, pb;
    ETT *t;
    int n;
    int pass;

    for (pass = 0; pass < 3; pass++) {
        Fresh(pass == 0 ? "multi-TT, proven" : pass == 1 ? "multi-TT, not proven" : "single TT, proven",
              0x8086, 0x293A);
        CHECK(StartIt() == RDCU_OK, "started");
        hub = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
        hub->IsHub = 1;
        hub->HubMtt = (UCHAR)(pass < 2 ? 1 : 0);
        a = MkDev(2, USB_SPEED_FULL, 3, hub, 1);
        b = MkDev(3, USB_SPEED_FULL, 4, hub, 2);
        CHECK(OpenEp(a, &pa, 0x81, USB_EP_INTERRUPT, 8, 10) == USB_OK, "a full speed interrupt pipe on port 1");
        CHECK(OpenEp(b, &pb, 0x81, USB_EP_INTERRUPT, 8, 10) == USB_OK, "a full speed interrupt pipe on port 2");
        n = 0;
        for (t = E->Tts; t != NULL; t = t->Next) {
            n++;
        }
        CHECK(n == (pass < 2 ? 2 : 1), "the translators' budgets");
        if (pass == 1) {
            HaltNever = 1;
            CHECK(StopIt(RDCU_FALSE) == RDCU_FALSE, "not proven");
            UsbClosePipe(&pa);
            UsbClosePipe(&pb);
            n = 0;
            for (t = E->Tts; t != NULL; t = t->Next) {
                n++;
            }
            CHECK(n == 2, "the budgets kept");
            a->InUse = b->InUse = hub->InUse = 0;
            EndIt();
        } else {
            CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "proven");
            UsbClosePipe(&pa);
            UsbClosePipe(&pb);
            CHECK(E->Tts == NULL, "every budget given back");
            a->InUse = b->InUse = hub->InUse = 0;
            EndIt();
            CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
        }
        NoViolation();
    }
}

/* The host's halt with no lock (section 5.7) */
static int EndTurnAt;
static int EndTurnHook(void)
{
    if (EndTurnAt > 0 && --EndTurnAt == 0) {
        /* the turn on the other processor writes Run/Stop as it read it,
           then ends */
        Cmd |= CMD_RS;
        Sts &= ~STS_HALTED;
        E->CtlWriters = 0;
    }
    return 0;
}

static void CaseHalt(void)
{
    OS_IRQL irql;

    Fresh("halt", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    /* held inside the controller lock by the work entry */
    irql = HsLock(Hc);
    HaltCalls = 0;
    FirstHaltCall = 0;
    XchgHostHalt = 0;
    Halting = 1;
    CHECK(RdcuCoreEhci.CtlHalt(Ctl) == RDCU_TRUE, "seen");
    Halting = 0;
    HsUnlock(Hc, irql);
    CHECK(FirstHaltCall == 1 && XchgHostHalt == 1, "HostHalt published by an exchange, the halt's first act");
    CHECK(E->HostHalt == 1 && E->RegUsers == 0, "marked; its count lowered");
    CHECK(!(Cmd & CMD_RS) && (Sts & STS_HALTED), "Run/Stop cleared, halted");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    EndIt();
    NoViolation();

    Fresh("halt never seen", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    HaltNever = 1;
    CHECK(RdcuCoreEhci.CtlHalt(Ctl) == RDCU_FALSE, "not seen");
    CHECK(Hc->DmaKept && Host.DmaKept == 1 && E->RegUsers == 0, "kept and told; its count lowered");
    CHECK(StopIt(RDCU_FALSE) == RDCU_FALSE, "the stop not proven");
    EndIt();
    NoViolation();

    Fresh("halt, a turn past the bound", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    E->CtlWriters = 1;
    CmdWrites = 0;
    Halting = 1;
    HaltStalls10 = 0;
    CHECK(RdcuCoreEhci.CtlHalt(Ctl) == RDCU_FALSE, "not proven");
    Halting = 0;
    CHECK(HaltStalls10 == 100, "100 stalls of 10 us waited");
    CHECK(CmdWrites == 0 && (Cmd & CMD_RS), "no register written");
    CHECK(Hc->DmaKept && Host.DmaKept == 1 && E->RegUsers == 0, "kept and told; its count lowered");
    E->CtlWriters = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_FALSE, "the stop not proven");
    EndIt();
    NoViolation();

    Fresh("halt, a turn ending within the bound", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    E->CtlWriters = 1;
    Cmd &= ~CMD_RS;
    Sts |= STS_HALTED;
    EndTurnAt = 3;
    StallHook = EndTurnHook;
    Halting = 1;
    CHECK(RdcuCoreEhci.CtlHalt(Ctl) == RDCU_TRUE, "seen");
    Halting = 0;
    StallHook = NULL;
    CHECK(!(Cmd & CMD_RS) && (Sts & STS_HALTED), "the turn's Run/Stop cleared after it");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    EndIt();
    NoViolation();

    Fresh("halt, removed", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    Hc->Removed = 1;
    CmdWrites = 0;
    CHECK(RdcuCoreEhci.CtlHalt(Ctl) == RDCU_FALSE, "not proven");
    CHECK(CmdWrites == 0, "nothing written");
    CHECK(StopIt(RDCU_TRUE) == RDCU_FALSE, "the stop not proven");
    EndIt();
    NoViolation();
}

/* The doorbell's read of USBCMD held across the halt: the halt waits for
   the turn and clears the Run/Stop it wrote back */
static void CaseDoorbellHalt(void)
{
    USB_DEV *d;
    USB_PIPE p;

    Fresh("doorbell held across the halt", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &p, 0x81, USB_EP_BULK, 512, 0) == USB_OK, "bulk IN");
    ArmHalt(PT_CMD_READ, 1);
    UsbClosePipe(&p);
    CHECK(IaadWrites == 1, "the doorbell rung by the turn the halt waited for");
    Join();
    CHECK(HaltDone && HaltAnswer == RDCU_TRUE, "the halt seen");
    CHECK(!(Cmd & CMD_RS) && (Sts & STS_HALTED), "Run/Stop clear at the end");
    CHECK(E->CtlWriters == 0 && E->RegUsers == 0, "every count lowered");
    d->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    NoViolation();
}

static void CaseSleepFrame(void)
{
    RDCU_FRAME fr;

    Fresh("EHCI frame axis across sleep", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    FrameFreeze = 1;
    Frx = (100 << 3) | 2;
    CHECK(RdcuCtlFrame(Ctl, &fr) == RDCU_OK && fr.Frame == 100 && fr.Microframe == 2, "first frame");
    CHECK(RdcuCtlSuspend(Ctl) == RDCU_OK, "suspended");
    RdcuSvcStall(1500000UL);
    CHECK(RdcuCtlResume(Ctl) == RDCU_OK, "resumed");
    Frx = (117 << 3) | 5;
    CHECK(RdcuCtlFrame(Ctl, &fr) == RDCU_OK && fr.Frame == 117 && fr.Microframe == 5,
          "wake advances only to the next matching frame");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stopped");
    EndIt();
    NoViolation();
}

/* A normal suspend and resume, which runs; the sleep marks */
static void Suspended(const char *Name)
{
    Fresh(Name, 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    CHECK(RdcuCoreEhci.CtlSuspend(Ctl) == RDCU_OK, "suspended");
}

static void CaseSleep(void)
{
    USB_DEV *d;

    Suspended("suspend and resume");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    d->InUse = 0;
    CHECK(E->Asleep == 1 && E->Suspending == 1 && Hc->Sleeping == USB_SLEEP_KEPT, "asleep, marked");
    CHECK(!(Cmd & CMD_RS) && (Sts & STS_HALTED) && (Cmd & CMD_SCHED) == 0, "halted, schedules off");
    CHECK(E->CtlWriters == 0 && E->RegUsers == 0, "every turn ended");
    CHECK(RdcuCoreEhci.CtlSuspend(Ctl) == RDCU_E_BUSY, "a second suspend refused");
    CHECK(RdcuCoreEhci.CtlResume(Ctl) == RDCU_OK, "resumed");
    CHECK(E->Asleep == 0 && E->Suspending == 0 && Hc->Sleeping == 0, "awake, unmarked");
    CHECK((Cmd & CMD_RS) && (Cmd & CMD_SCHED) == CMD_SCHED && !(Sts & STS_HALTED), "running, schedules on");
    CHECK(RdcuCoreEhci.CtlResume(Ctl) == RDCU_E_BUSY, "a second resume refused");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    NoViolation();

    Suspended("halt while asleep");
    RegAll = 0;
    CHECK(RdcuCoreEhci.CtlHalt(Ctl) == RDCU_FALSE, "not proven (question 1143)");
    CHECK(RegAll == 0, "no register touched");
    CHECK(Hc->DmaKept && Host.DmaKept == 1 && E->RegUsers == 0, "kept and told; its count lowered");
    CHECK(RdcuCoreEhci.CtlResume(Ctl) == RDCU_E_FAILED, "the resume refused, the controller stopped");
    CHECK(Hc->Sleeping == 0 && !Hc->Running, "stopped");
    EndIt();
    NoViolation();

    /* the suspend's waits with the cancel word set: class P, each to its
       own bound with time passing */
    Fresh("suspend, its waits cancelled", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    Host.Cancel = RDCU_CANCEL_STOPPING;
    /* the schedules never seen off: the wait runs to its 20 ms */
    SchedLag = 1000000;
    CHECK(RdcuCoreEhci.CtlSuspend(Ctl) == RDCU_OK, "suspended");
    CHECK(CancelledSleeps > 0, "the cancel word ended its sleeps");
    CHECK(E->Asleep == 1, "asleep");
    SchedLag = 0;
    Host.Cancel = RDCU_CANCEL_NONE;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    EndIt();
    NoViolation();

    /* the resume's sleeps of class B with the cancel word set: abandoned */
    Suspended("resume, abandoned");
    Host.Cancel = RDCU_CANCEL_STOPPING;
    CHECK(EhciResume(Hc) == USB_ERR_ABORTED, "abandoned, stopping");
    Host.Cancel = RDCU_CANCEL_NONE;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    EndIt();
    NoViolation();

    Suspended("resume, abandoned, gone");
    Host.Cancel = RDCU_CANCEL_GONE;
    CHECK(RdcuCoreEhci.CtlResume(Ctl) == RDCU_E_GONE, "gone");
    CHECK(!Hc->Running && Hc->Removed && Hc->DmaKept, "stopped as gone");
    EndIt();
    NoViolation();

    /* the take-over at the resume with the cancel word set: abandoned,
       nothing more written */
    Suspended("resume, the take-over abandoned");
    Hccp = 0x68UL << 8;
    E->HccParams = Hccp;
    Host.Pci[0x68] = 0x01;
    Host.Pci[0x6A] = 0x01;
    Host.Cancel = RDCU_CANCEL_STOPPING;
    CHECK(EhciResume(Hc) == USB_ERR_ABORTED, "abandoned");
    CHECK(Host.Pci[0x6A] == 0x01 && !Hc->Removed, "BIOS Owned not forced; not taken as gone");
    Host.Cancel = RDCU_CANCEL_NONE;
    Host.Pci[0x6A] = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    EndIt();
    NoViolation();

    /* the state lost: the stop's steps made by the resume, RDCU_E_LOST */
    Suspended("resume, the state lost");
    CfgFlag = 0;
    CHECK(RdcuCoreEhci.CtlResume(Ctl) == RDCU_E_LOST, "lost, the halt proven");
    CHECK(!Hc->Running && Hc->Sleeping == 0 && Host.StepSeen[Host.StepCount - 1] == RDCU_STEP_HALTED,
          "stopped by the resume");
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    NoViolation();

    /* a suspend that fails: the stop's steps made by it (question 1140) */
    Fresh("suspend, the halt not seen", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    HaltNever = 1;
    CHECK(RdcuCoreEhci.CtlSuspend(Ctl) == RDCU_E_FAILED, "failed");
    CHECK(!Hc->Running && Hc->DmaKept && Host.DmaKept >= 1 && Hc->Sleeping == 0, "stopped, kept, told");
    EndIt();
    NoViolation();
}

/* The port reset's sleeps, class B: the reset abandoned with the cancel
   word set, the port left in reset for the stop's halt */
static void CasePortReset(void)
{
    UCHAR speed = 0;

    Fresh("port reset abandoned", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    Portsc[1] = PORT_CCS | PORT_PP;
    PortWrites = 0;
    Host.Cancel = RDCU_CANCEL_STOPPING;
    CHECK(EhciPortReset(Hc, 1, &speed) == USB_ERR_ABORTED, "abandoned, stopping");
    CHECK(PortWrites == 1 && (Portsc[1] & PORT_PR), "the reset written, nothing after it");
    Host.Cancel = RDCU_CANCEL_GONE;
    PortWrites = 0;
    CHECK(EhciPortReset(Hc, 1, &speed) == USB_ERR_NODEV, "abandoned, gone");
    CHECK(PortWrites == 1, "nothing after the reset");
    Host.Cancel = RDCU_CANCEL_NONE;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    EndIt();
    NoViolation();
}

/* The halt published from the second thread while the resume is held at
   each point of its turn (section 5.7, the table of the halt's beginning) */
static void ResumeRace(const char *Name, int Kind, int Nth, int BeforeCheck)
{
    int r;
    int rs;

    Suspended(Name);
    rs = RsSets;
    ArmHalt(Kind, Nth);
    r = EhciResume(Hc);
    Join();
    if (BeforeCheck) {
        /* the halt found Asleep set: not proven, no register touched
           (question 1143) */
        CHECK(HaltDone && HaltAnswer == RDCU_FALSE && Hc->DmaKept, "the halt not proven, the memory kept");
        CHECK(r == USB_ERR_DMAKEPT, "the resume answers USB_ERR_DMAKEPT");
        CHECK(RegT2 == 0 && RsSets == rs, "the halt touched no register; never run");
    } else {
        CHECK(HaltDone && HaltAnswer == RDCU_TRUE, "the halt seen");
        CHECK(r == USB_ERR_IO, "the resume answers USB_ERR_IO");
    }
    CHECK(!(Cmd & CMD_RS) && (Sts & STS_HALTED), "Run/Stop clear at the end");
    CHECK(E->HostHalt == 1, "HostHalt still set");
    CHECK(E->CtlWriters == 0 && E->RegUsers == 0, "every count lowered");
    CHECK(EhciResume(Hc) == (BeforeCheck ? USB_ERR_DMAKEPT : USB_ERR_IO), "a second resume refused");
    CHECK(StopIt(RDCU_FALSE) == (BeforeCheck ? RDCU_FALSE : RDCU_TRUE), "the stop proven, or not after a halt not proven");
    EndIt();
    if (BeforeCheck) {
        NoViolationButHaltKeep();
    } else {
        NoViolation();
    }
}

/* The halt published from the second thread while the suspend is held at a
   point of one of its two turns (the schedules off, Run/Stop kept; Run/Stop
   off): before the turn's check, between its check and its write (its read
   of USBCMD), after its write, as its count is lowered, and after the turn
   (design record 0056, section 9, row 6: "the same against the suspend's
   two turns"). Each ends with the halt seen, the suspend refused with
   USB_ERR_IO, Run/Stop clear, HostHalt still set, and a second suspend and
   a resume refused. Lag makes a stall follow the turn where none would
   (the schedules' status, or the halt, seen after Lag reads) */
static void SuspendRace(const char *Name, int Kind, int Nth, int Lag)
{
    int r;

    Fresh(Name, 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    ArmHalt(Kind, Nth);
    if (Kind == PT_AFTER_TURN && Nth == 1) {
        SchedLag = Lag;
    } else {
        HaltLag = Lag;
    }
    r = EhciSuspend(Hc);
    CHECK(PtKind == PT_NONE, "the halt begun at its point");
    CHECK(E->RegUsers == 0, "the suspend answered after the halt's count was lowered");
    CHECK(HaltDone, "the suspend answered after the halt ended");
    Join();
    CHECK(HaltDone && HaltAnswer == RDCU_TRUE, "the halt seen");
    CHECK(r == USB_ERR_IO, "the suspend answers USB_ERR_IO");
    CHECK(!(Cmd & CMD_RS) && (Sts & STS_HALTED), "Run/Stop clear at the end");
    CHECK(E->Asleep == 0 && E->CtlWriters == 0, "not asleep; every turn ended");
    CHECK(E->HostHalt == 1, "HostHalt still set");
    CHECK(EhciSuspend(Hc) == USB_ERR_IO && EhciResume(Hc) == USB_ERR_IO, "a second suspend and a resume refused");
    CHECK(!(Cmd & CMD_RS) && E->RegUsers == 0 && E->CtlWriters == 0, "still halted, every count lowered");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    EndIt();
    NoViolation();
}

/* The resume finds the controller running (the firmware ran it in the
   sleep) and halts it; the host's halt, begun inside the resume's first
   turn or as the resume reads USBCMD for its own halt, reads the
   registers, never answering from Asleep */
static void FoundRunning(const char *Name, int Kind, int Nth, int Never)
{
    int r;

    Suspended(Name);
    Cmd |= CMD_RS | CMD_SCHED;
    Sts &= ~STS_HALTED;
    HaltNever = Never;
    ArmHalt(Kind, Nth);
    r = EhciResume(Hc);
    Join();
    if (Kind == PT_CW_UP) {
        /* begun before the resume's first count: Asleep still set, so not
           proven though the controller runs (question 1143) */
        CHECK(HaltDone && HaltAnswer == RDCU_FALSE && RegT2 == 0 && Hc->DmaKept, "not proven, kept, no register touched");
        CHECK(r == USB_ERR_DMAKEPT, "the resume refused");
        CHECK(StopIt(RDCU_FALSE) == RDCU_FALSE, "the stop not proven");
        EndIt();
        NoViolationButHaltKeep();
        return;
    }
    CHECK(HaltDone && RegT2 > 0, "the halt read the registers");
    if (Never) {
        CHECK(HaltAnswer == RDCU_FALSE && Hc->DmaKept, "the halt not seen: not proven, kept");
        CHECK(r == USB_ERR_DMAKEPT, "the resume answers USB_ERR_DMAKEPT");
        CHECK(StopIt(RDCU_FALSE) == RDCU_FALSE, "the stop not proven");
    } else {
        CHECK(HaltAnswer == RDCU_TRUE, "the halt seen");
        CHECK(r == USB_ERR_IO, "the resume answers USB_ERR_IO");
        CHECK(!(Cmd & CMD_RS) && (Sts & STS_HALTED), "Run/Stop clear at the end");
        CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    }
    EndIt();
    NoViolation();
}

/* The halt begun inside the resume's first turn, through the table: the
   resume answers early, refused by HostHalt, and its stop is made only
   after the halt has ended (the stop may not run beside a halt) */
static void MemberResumeRace(void)
{
    RDCU_STATUS s;

    Suspended("halt in the first turn of a resume through the table");
    ArmHalt(PT_ASLEEP_CLR, 1);
    s = RdcuCoreEhci.CtlResume(Ctl);
    CHECK(HaltDone && HaltAnswer == RDCU_TRUE, "the halt ended, seen, before the resume's stop");
    CHECK(s == RDCU_E_FAILED, "the resume refused, the controller stopped");
    CHECK(E->RegUsers == 0 && !Hc->Running && Host.DmaKept == 0, "every count lowered; stopped, proven");
    Join();
    EndIt();
    NoViolation();
}

/* The halt begun as a doorbell's register user leaves (UsersDown's
   lowering of RegUsers, made under the lock), the halt's raise of the
   count published before that lowering and the halt held there, at its
   first register access, until the user has left (design record 0056,
   section 5.7: "an update of RegUsers made as an ordinary read and write,
   with the halt's raise between the two"): neither the raise nor the
   lowering lost, the count 0 once both have ended */
static void CaseRegUsersRace(void)
{
    USB_DEV *d;
    USB_PIPE p;

    Fresh("halt as a doorbell's register user leaves", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &p, 0x81, USB_EP_BULK, 512, 0) == USB_OK, "bulk IN");
    ArmHalt(PT_RU_DOWN, 1);
    HaltYield = 1;
    CHECK(QhUnlink(E, (EQH *)p.HcPriv) == TRUE, "the unlink proven by the doorbell's answer");
    CHECK(PtKind == PT_NONE && T2Alive && !HaltDone, "the halt begun as the user left, held after its raise");
    CHECK(IaadWrites == 1, "the doorbell rung and answered before it");
    Join();
    CHECK(HaltDone && HaltAnswer == RDCU_TRUE, "the halt seen");
    CHECK(E->RegUsers == 0, "the count 0: neither the halt's raise nor the user's leaving lost");
    CHECK(!(Cmd & CMD_RS) && (Sts & STS_HALTED), "halted");
    UsbClosePipe(&p);
    d->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    NoViolation();
}

/* A device made by hand with what enumeration gives it for a control
   transfer: its page, its event and its default pipe opened on the core */
static USB_DEV *MkCtlDev(void)
{
    USB_DEV *d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    ULONG phys = 0;

    d->Page = (UCHAR *)HsPageAlloc(Hc, USB_PAGE_SIZE, &phys);
    d->PagePhys = phys;
    HsEventInit(Hc, &d->CtlEvent);
    d->Ep0.Type = USB_EP_CONTROL;
    d->Ep0.MaxPacket = 64;
    if (d->Page != NULL && Hc->Ops->PipeOpen(&d->Ep0) == USB_OK) {
        d->Ep0.Opened = 1;
    }
    return d;
}

static int Scribble(void)
{
    volatile UCHAR junk[512];
    int i, sum = 0;

    for (i = 0; i < 512; i++) {
        junk[i] = 0xCC;
    }
    for (i = 0; i < 512; i++) {
        sum += junk[i];
    }
    return sum;
}

/* A control transfer whose wait the cancel word ends, through the EHCI
   core (design record 0056, sections 5.3 and 9, row 6): the waiter gone
   with HsAbandon's answer, the transfer still accepted and its qTDs the
   controller's, no other control transfer of the device sent, the stack
   written over, the stop's retirement ending it and its callback at the
   release touching the device alone */
static void CaseControlCancelled(RDCU_U32 Reason)
{
    USB_DEV *d;
    EQH *q;
    UCHAR status[2];
    UCHAR desc[18];
    ULONG got = 0;
    int r;
    int gone = Reason == RDCU_CANCEL_GONE;

    Fresh(gone ? "a control transfer whose wait is cancelled, gone" : "a control transfer whose wait is cancelled",
          0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    d = MkCtlDev();
    q = (EQH *)d->Ep0.HcPriv;
    CHECK(d->Ep0.Opened && q != NULL, "the default pipe opened on the core");
    if (q == NULL) {
        return;
    }
    DeferOn = 1;
    CancelReason = Reason;
    CancelAtWaitMs = 3;
    r = UsbControl(d, USB_RT_IN, USB_REQ_GET_STATUS, 0, 0, 2, status, 1000, &got);
    CHECK(r == (gone ? USB_ERR_NODEV : USB_ERR_ABORTED), "the waiter gone with the cancel word's answer");
    CHECK(Host.Cancel == Reason && CancelAtWaitMs == 0, "the word set during the wait");
    CHECK(d->SyncLeft && !d->SyncEnd && d->CtlXfer.Busy, "the waiter's leaving marked, the transfer still accepted");
    CHECK(q->Linked && (q->Td[0][2] & TOK_ACTIVE) && d->Ep0.Cur == &d->CtlXfer,
          "its qTDs still the controller's, on the schedule");
    /* not made where the leaving was not marked: it would write over the
       accepted transfer, which the checks above have already failed */
    if (d->SyncLeft) {
        CHECK(UsbControl(d, USB_RT_IN, USB_REQ_GET_DESCRIPTOR, (USHORT)(USB_DT_DEVICE << 8), 0, 18, desc, 1000,
                         &got) == USB_ERR_ABORTED, "a second control transfer of the device refused");
        CHECK(d->Page[1] == USB_REQ_GET_STATUS && d->CtlXfer.Busy && d->Ep0.Cur == &d->CtlXfer,
              "nothing of it sent: the setup packet and the transfer as they were");
    }
    CHECK(Scribble() == 512 * 0xCC, "the stack written over");
    if (gone) {
        Host.BusMasterAnswer = RDCU_OK;
    }
    CHECK(StopIt((RDCU_BOOL)gone) == (gone ? RDCU_FALSE : RDCU_TRUE), "the stop: proven unless gone");
    CHECK(!d->CtlXfer.Busy && d->CtlXfer.Status == USB_ERR_ABORTED, "the retirement ended it as aborted");
    RdcuCoreEhci.CtlClose(Ctl);
    RdcuCoreEhci.CtlRelease(Ctl);
    CHECK(d->SyncEnd == 1, "its callback, at the release, touching the device alone");
    RdcuCoreEhci.CtlDestroy(Ctl);
    Ctl = RDCU_NULL;
    Hc = NULL;
    E = NULL;
    if (!gone) {
        CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    }
    NoViolation();
}

/* Each class R wait of EHCI with the cancel word set (design record 0056,
   section 4: QhUnlink's for a periodic queue head, IsoCancel's): the whole
   2 ms pass, in 20 stalls of 100 us where the sleep answered cancelled,
   before the queue head is proven free or the descriptors' frames taken as
   passed */
static void CaseRWait(int Iso)
{
    USB_DEV *d;
    USB_PIPE pi, ps;
    EQH *q;
    EISO *iso;
    RDCU_U32 t0;

    Fresh(Iso ? "IsoCancel's wait, the cancel word set" : "QhUnlink's periodic wait, the cancel word set",
          0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &pi, 0x83, USB_EP_INTERRUPT, 64, 4) == USB_OK, "interrupt IN");
    CHECK(OpenEp(d, &ps, 0x85, USB_EP_ISOCH, 512, 1) == USB_OK, "isochronous IN");
    CHECK(Submit(0, &pi, 0) == USB_OK, "an interrupt transfer");
    q = (EQH *)pi.HcPriv;
    iso = (EISO *)ps.HcPriv;
    IsoLink(E, iso, 0, 5);
    Host.Cancel = RDCU_CANCEL_STOPPING;
    Stalls100 = 0;
    t0 = RdcuSvcClockMs();
    Hc->Ops->Cancel(Iso ? &ps : &pi);
    CHECK(RdcuSvcClockMs() - t0 >= 2 && Stalls100 == 20, "the whole 2 ms passed, in 20 stalls of 100 us");
    if (Iso) {
        CHECK(SW_LINKED(IsoTd(iso)[0]) == 0 && E->IsoFirst[5] == NULL, "the descriptor unlinked");
    } else {
        CHECK(pi.HcPriv == q && q->Linked && E->Kept == NULL, "proven, the queue head linked again");
    }
    Host.Cancel = RDCU_CANCEL_NONE;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    RdcuCoreEhci.CtlClose(Ctl);
    UsbClosePipe(&pi);
    UsbClosePipe(&ps);
    d->InUse = 0;
    RdcuCoreEhci.CtlRelease(Ctl);
    RdcuCoreEhci.CtlDestroy(Ctl);
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    NoViolation();
}

/* The start's sleeps of class B, each the first the cancel word ends
   (design record 0056, sections 4 and 9, row 6): the take-over's (the
   firmware never giving the controller up), the 5 ms after CONFIGFLAG (the
   start ended by the word set before it, stopping or gone), the 20 ms of
   port power: the start abandoned with the word's answer, no sleep after
   it, nothing of the start made after it, not running, nothing kept */
#define SS_HANDOFF  0
#define SS_CONFIG   1
#define SS_POWER    2

static void CaseStartSleep(int Which, RDCU_U32 Reason)
{
    static const char *const names[3][2] = {
        { "the start's take-over abandoned", "the start's take-over abandoned, gone" },
        { "a start ended by the cancel word, stopping", "a start ended by the cancel word, gone" },
        { "the start's port power sleep cancelled", "the start's port power sleep cancelled, gone" }
    };
    int gone = Reason == RDCU_CANCEL_GONE;

    Fresh(names[Which][gone], 0x8086, 0x293A);
    if (Which == SS_HANDOFF) {
        Hccp = 0x68UL << 8;
        Host.Pci[0x68] = 0x01;
        Host.Pci[0x6A] = 0x01;
        Host.CancelAtSleep = 1;
        Host.CancelAtSleepReason = Reason;
    } else if (Which == SS_CONFIG) {
        Host.CancelAtSleep = 1;
        Host.CancelAtSleepReason = Reason;
    } else {
        HcsExtra = 0x10;
        Host.CancelAtSleep = 2;
        Host.CancelAtSleepReason = Reason;
    }
    CHECK(StartIt() == (gone ? RDCU_E_GONE : RDCU_E_CANCELLED), "abandoned, the cancel word's answer");
    CHECK(Host.Sleeps == (Which == SS_POWER ? 2 : 1), "no sleep after the one the word ended");
    if (Which == SS_HANDOFF) {
        CHECK(Host.Pci[0x6B] == 0x01 && Host.Pci[0x6A] == 0x01, "OS Owned written, BIOS Owned not forced");
        CHECK(RsSets == 0 && Host.StepCount == 0, "never run, no step asked");
    } else {
        CHECK(Host.StepCount == 2 && RsSets == 1 && CfgFlagWrites >= 1, "run, both steps, CONFIGFLAG written before it");
        CHECK(PortWrites == (Which == SS_POWER ? NPORTS : 0), "port power written before it, nothing after");
        CHECK(!(Cmd & CMD_RS) && (Sts & STS_HALTED), "halted by the failed start");
        CHECK(CfgFlag == (RDCU_U32)gone, "its ports given back, unless the controller is gone");
    }
    CHECK(!Hc->Running && Host.DmaKept == 0, "not running, nothing kept");
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    NoViolation();
}

static void DmaCancel(int Live)
{
    if (Live == 1) {
        Host.Cancel = RDCU_CANCEL_STOPPING;
    }
}

static void DmaRuns(int Live)
{
    if (Live == 1) {
        Sts &= ~STS_HALTED;
    }
}

static void DmaGone(int Live)
{
    if (Live == 1) {
        Gone = 1;
    }
}

/* No memory for the schedules, or the start cancelled or the controller gone
   while it is made: neither reset nor run */
static void CaseStartNoMemory(void)
{
    Fresh("a start without memory for its schedules", 0x8086, 0x293A);
    FhDmaFailAt = 1;
    CHECK(StartIt() == RDCU_E_NOMEM, "refused for want of memory");
    CHECK(ResetWrites == 0 && RsSets == 0 && CfgFlag == 0, "never reset, never run, its ports with the companions");
    FhDmaFailAt = 0;
    CHECK(!Hc->Running && Host.DmaKept == 0, "not running, nothing kept");
    EndIt();
    Fresh("a start cancelled while its memory is made", 0x8086, 0x293A);
    FhDmaHook = DmaCancel;
    CHECK(StartIt() == RDCU_E_CANCELLED, "abandoned, the cancel word's answer");
    CHECK(ResetWrites == 0 && RsSets == 0 && CfgFlagWrites == 0, "neither reset nor run, no port taken");
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    NoViolation();
    Fresh("a controller that runs again while its memory is made", 0x8086, 0x293A);
    FhDmaHook = DmaRuns;
    CHECK(StartIt() == RDCU_E_IO, "refused");
    CHECK(ResetWrites == 0 && RsSets == 0 && CfgFlagWrites <= 1 && CfgFlag == 0, "not reset while it runs, no port taken");
    CHECK(!(Host.Pci[4] & 4), "bus mastering not left on");
    EndIt();
    NoViolation();
    Fresh("a controller gone while its memory is made", 0x8086, 0x293A);
    FhDmaHook = DmaGone;
    CHECK(StartIt() == RDCU_E_GONE, "found gone");
    CHECK(ResetWrites == 0 && RsSets == 0 && CfgFlagWrites == 0, "neither reset nor run, no port taken");
    CHECK(Host.DmaKept == 1, "its halt cannot be read: its memory kept");
    EndIt();
    NoViolation();
}

/* A start with port power control: two sleeps, the second the 20 ms after
   the power, so that CaseStartSleep's numbering is the start's */
static void CaseStartPower(void)
{
    Fresh("a start with port power control", 0x8086, 0x293A);
    HcsExtra = 0x10;
    CHECK(StartIt() == RDCU_OK, "started");
    CHECK(Host.Sleeps == 2 && PortWrites == NPORTS && (Portsc[1] & PORT_PP) && (Portsc[2] & PORT_PP),
          "port power written, then two sleeps in all");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    EndIt();
    NoViolation();
}

/* The port's sleeps of class B after the first: ReleasePort's, which the
   cancel word ends with no time passed, and the port reset's second, after
   which nothing is written to the port */
static void CasePortSleeps(RDCU_U32 Reason)
{
    UCHAR speed = 0;
    RDCU_U32 t0;
    int gone = Reason == RDCU_CANCEL_GONE;

    Fresh(gone ? "the port's later sleeps cancelled, gone" : "the port's later sleeps cancelled", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    Portsc[1] = PORT_CCS | PORT_PP | PORT_LS_K;
    PortWrites = 0;
    Host.Cancel = Reason;
    t0 = RdcuSvcClockMs();
    CHECK(EhciPortReset(Hc, 1, &speed) == USB_PORT_HANDOFF, "a low speed device handed to the companion");
    CHECK((Portsc[1] & PORT_OWNER) && PortWrites == 1, "the port's owner written");
    CHECK(RdcuSvcClockMs() == t0, "ReleasePort's 10 ms ended by the word, no time passed");
    Host.Cancel = RDCU_CANCEL_NONE;
    Portsc[1] = PORT_CCS | PORT_PP;
    PortWrites = 0;
    Host.Sleeps = 0;
    Host.CancelAtSleep = 2;
    Host.CancelAtSleepReason = Reason;
    CHECK(EhciPortReset(Hc, 1, &speed) == (gone ? USB_ERR_NODEV : USB_ERR_ABORTED),
          "the port reset abandoned at its second sleep");
    CHECK(Host.Sleeps == 2 && PortWrites == 2 && !(Portsc[1] & (PORT_PR | PORT_OWNER)),
          "the reset written and ended, nothing written after the sleep");
    Host.Cancel = RDCU_CANCEL_NONE;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    EndIt();
    NoViolation();
}

/* The resume's sleeps of class B after its first: the 20 ms of the ports'
   resume signalling, after which Force Port Resume is not ended, and the
   10 ms of recovery, after which the schedules are not turned on; each the
   first the cancel word ends */
static void CaseResumeSleep(int Nth)
{
    int r;

    Fresh(Nth == 2 ? "the resume's 20 ms of signalling cancelled" : "the resume's 10 ms of recovery cancelled",
          0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    Portsc[1] = PORT_CCS | PORT_PED | PORT_PP;
    CHECK(RdcuCoreEhci.CtlSuspend(Ctl) == RDCU_OK && (Portsc[1] & PORT_SUSPEND), "suspended, port 1 suspended");
    PortWrites = 0;
    Host.Sleeps = 0;
    Host.CancelAtSleep = Nth;
    r = EhciResume(Hc);
    CHECK(r == USB_ERR_ABORTED, "abandoned, stopping");
    CHECK(Host.Sleeps == Nth, "no sleep after it");
    if (Nth == 2) {
        CHECK(PortWrites == 1 && (Portsc[1] & PORT_FPR), "Force Port Resume written and not ended");
    } else {
        CHECK(PortWrites >= 2 && !(Portsc[1] & PORT_FPR), "Force Port Resume ended before it");
    }
    CHECK((Cmd & CMD_SCHED) == 0, "the schedules not turned on");
    CHECK(E->RegUsers == 0 && E->CtlWriters == 0, "every count lowered");
    Host.Cancel = RDCU_CANCEL_NONE;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    EndIt();
    NoViolation();
}

/* Each loop of class P with the cancel word set, alone (design record
   0056, section 4): its sleeps stalled 100 us where the word ends them, so
   that it goes on to its own bound, answering not proven (or kept) when
   what it waits for is never seen and proven when it is seen late within
   the bound. The doorbell's (WaitOpSleep, 20 ms), the suspend's two
   (WaitOpGone: the schedules off, 20 ms; the halt, 50 ms), the drain of
   the register users (100 ms), the wait for the suspend's halt (100 ms),
   and QhUnlink's answer for a controller marked removed */
static int LateAt;
static int LateKind;

#define LATE_IAA    1
#define LATE_USERS  2
#define LATE_HALT   3

static int LateHook(void)
{
    if (OnT2 || LateAt <= 0 || --LateAt != 0) {
        return 0;
    }
    if (LateKind == LATE_IAA) {
        Sts |= STS_IAA;
    } else if (LateKind == LATE_USERS) {
        E->RegUsers = 0;
    } else {
        Cmd &= ~CMD_RS;
        Sts |= STS_HALTED;
    }
    return 0;
}

#define PL_DOORBELL 0
#define PL_SCHEDOFF 1
#define PL_HALT     2
#define PL_DRAIN    3
#define PL_SUSPHALT 4

static void CasePLoop(int Which, int Late)
{
    static const char *const names[5] = {
        "the doorbell's wait", "the suspend's wait for the schedules off", "the suspend's wait for its halt",
        "the drain of the register users", "the wait for the suspend's halt"
    };
    static const RDCU_U32 bound[5] = { 20, 20, 50, 100, 100 };
    USB_DEV *d = NULL;
    USB_PIPE p;
    RDCU_U32 t0, dt;
    int ok = 0;
    int kept = 0;

    Fresh(names[Which], 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    if (Which == PL_DOORBELL) {
        d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
        CHECK(OpenEp(d, &p, 0x81, USB_EP_BULK, 512, 0) == USB_OK, "bulk IN");
        DoorbellDead = 1;
    }
    LateAt = 0;
    if (Late) {
        LateAt = 40;
        LateKind = Which == PL_DOORBELL ? LATE_IAA : Which == PL_DRAIN ? LATE_USERS : LATE_HALT;
        StallHook = LateHook;
    }
    Host.Cancel = RDCU_CANCEL_STOPPING;
    CancelledSleeps = 0;
    Stalls100 = 0;
    t0 = RdcuSvcClockMs();
    if (Which == PL_DOORBELL) {
        ok = QhUnlink(E, (EQH *)p.HcPriv);
    } else if (Which == PL_SCHEDOFF) {
        SchedLag = Late ? 40 : 1000000;
        StallHook = NULL;
        ok = EhciSuspend(Hc) == USB_OK;
        SchedLag = 0;
    } else if (Which == PL_HALT) {
        HaltLag = Late ? 40 : 0;
        HaltNever = !Late;
        StallHook = NULL;
        ok = EhciSuspend(Hc) == USB_OK;
        kept = !ok && Hc->DmaKept;
        HaltLag = 0;
    } else if (Which == PL_DRAIN) {
        E->RegUsers = 1;
        ok = DrainUsers(E);
        kept = !ok && Hc->DmaKept;
        E->RegUsers = 0;
    } else {
        ok = WaitSuspendHalt(E);
    }
    dt = RdcuSvcClockMs() - t0;
    StallHook = NULL;
    CHECK(CancelledSleeps > 0, "the cancel word ended its sleeps");
    if (Which == PL_SCHEDOFF) {
        /* not seen, the suspend goes on and halts the controller all the
           same; seen late, at once */
        CHECK(ok && E->Asleep == 1, "suspended either way");
        CHECK(Late ? dt < bound[Which] : (dt > bound[Which] && dt <= bound[Which] + 1),
              Late ? "seen late, within its 20 ms" : "on to its own 20 ms and no further");
    } else if (Late) {
        CHECK(ok && dt < bound[Which], "seen late within its bound: proven");
    } else {
        /* the loops end at the first reading past the bound (their test is
           "more than"), the clock counting whole milliseconds */
        CHECK(!ok && dt > bound[Which] && dt <= bound[Which] + 1, "never seen: not proven, at its own bound and no further");
        CHECK(Stalls100 >= 50, "the time passed in stalls of 100 us");
        if (Which == PL_HALT || Which == PL_DRAIN) {
            CHECK(kept, "the memory kept");
        }
    }
    Host.Cancel = RDCU_CANCEL_NONE;
    if (Which == PL_DOORBELL) {
        DoorbellDead = 0;
        UsbClosePipe(&p);
        d->InUse = 0;
    }
    if (Which == PL_HALT && !Late) {
        CHECK(StopIt(RDCU_FALSE) == RDCU_FALSE, "the stop not proven");
        EndIt();
    } else if (Which == PL_DRAIN && !Late) {
        CHECK(StopIt(RDCU_FALSE) == RDCU_FALSE, "the stop after the memory kept not proven");
        EndIt();
    } else {
        HaltNever = 0;
        CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
        EndIt();
        CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    }
    NoViolation();
}

/* QhUnlink on a controller marked removed, with the cancel word set: its
   2 ms sleep ended by the word, the queue head out of the list in memory
   only and not proven free (class P, section 4) */
static void CaseUnlinkRemoved(void)
{
    USB_DEV *d;
    USB_PIPE p;
    EQH *q;

    Fresh("QhUnlink on a controller marked removed, the cancel word set", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &p, 0x81, USB_EP_BULK, 512, 0) == USB_OK, "bulk IN");
    q = (EQH *)p.HcPriv;
    Hc->Removed = 1;
    Host.Cancel = RDCU_CANCEL_STOPPING;
    RegAll = 0;
    CHECK(QhUnlink(E, q) == FALSE, "not proven");
    CHECK(!q->Linked && E->AsyncHead.Next != q && RegAll == 0, "out of the list in memory only, no register touched");
    Hc->Removed = 0;
    Host.Cancel = RDCU_CANCEL_NONE;
    UsbClosePipe(&p);
    d->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    NoViolation();
}

/* The halt not proven (section 5.5), each kind of request at once: on
   client pages given to the core, on a bulk and an interrupt pipe (held,
   never ended); contiguous, on a bulk pipe and an isochronous pipe whose
   request was submitted (ended as aborted, the isochronous descriptors
   kept on the frame list); held at a cancel's gate, on a bulk and an
   isochronous pipe, never the core's (ended as aborted by the retirement,
   before any close); one ended before the stop (its status and its one
   callback kept). The model's controller then writes the client's pages the
   held qTD names; read back after the closes, the release and the destroy,
   the bytes and the qTD as the controller left them */
static USB_ISO_PACKET IsoPk[2][2];

static int SubmitIso(int I, USB_PIPE *P, int Pk)
{
    USB_XFER *x = &Xf[I];

    memset(x, 0, sizeof(*x));
    XfDone[I] = 0;
    XfStatus[I] = 0;
    x->Pipe = P;
    x->Buf = Buf[I];
    x->Phys = 0x00300000UL + (ULONG)I * 0x1000UL;
    x->Length = 512;
    x->DirIn = 1;
    IsoPk[Pk][0].Offset = 0;
    IsoPk[Pk][0].Length = 256;
    IsoPk[Pk][1].Offset = 256;
    IsoPk[Pk][1].Length = 256;
    x->Iso = IsoPk[Pk];
    x->IsoCount = 2;
    x->Complete = XfComplete;
    return UsbSubmit(x);
}

static void CaseRetireUnprovenFull(void)
{
    USB_DEV *d;
    USB_PIPE pb, pb2, pi, ps, pgb, pgs;
    EQH *qb, *q2;
    EISO *iso;
    int i, linked, same, dma, mem;

    Fresh("retirement, not proven, each kind of request", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &pb, 0x81, USB_EP_BULK, 512, 0) == USB_OK, "bulk IN");
    CHECK(OpenEp(d, &pb2, 0x02, USB_EP_BULK, 512, 0) == USB_OK, "bulk OUT");
    CHECK(OpenEp(d, &pi, 0x83, USB_EP_INTERRUPT, 64, 4) == USB_OK, "interrupt IN");
    CHECK(OpenEp(d, &ps, 0x85, USB_EP_ISOCH, 512, 1) == USB_OK, "isochronous IN");
    CHECK(OpenEp(d, &pgb, 0x86, USB_EP_BULK, 512, 0) == USB_OK, "a second bulk IN");
    CHECK(OpenEp(d, &pgs, 0x87, USB_EP_ISOCH, 512, 1) == USB_OK, "a second isochronous IN");
    /* one ended before the stop: the model's controller retires its qTDs */
    CHECK(Submit(4, &pb2, 0) == USB_OK, "a contiguous bulk transfer");
    q2 = (EQH *)pb2.HcPriv;
    for (i = 0; q2 != NULL && i < (int)Xf[4].Hc[0]; i++) {
        q2->Td[i][2] &= ~(TOK_ACTIVE | (0x7FFFUL << 16));
    }
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCoreEhci.CtlDeferred(Ctl);
    FhSetContext(FH_CTX_WORK);
    CHECK(!Xf[4].Busy && Xf[4].Status == USB_OK && XfDone[4] == 1, "ended before the stop, called back once");
    CHECK(Submit(0, &pb, 1) == USB_OK, "page-backed bulk transfer");
    CHECK(Submit(1, &pb2, 0) == USB_OK, "contiguous bulk transfer");
    CHECK(Submit(2, &pi, 1) == USB_OK, "page-backed interrupt transfer");
    CHECK(SubmitIso(3, &ps, 0) == USB_OK, "contiguous isochronous transfer, given to the core");
    pgb.Gate = 1;
    pgs.Gate = 1;
    CHECK(Submit(5, &pgb, 1) == USB_OK && pgb.HeldHead == &Xf[5], "a bulk transfer held at a cancel's gate");
    CHECK(SubmitIso(6, &pgs, 1) == USB_OK && pgs.HeldHead == &Xf[6], "an isochronous transfer held at a cancel's gate");
    qb = (EQH *)pb.HcPriv;
    iso = (EISO *)ps.HcPriv;
    CHECK(qb != NULL && (qb->Td[0][3] & ~0xFFFUL) == 0x00200000UL, "the bulk qTD names the client's page");
    HaltNever = 1;
    CHECK(StopIt(RDCU_FALSE) == RDCU_FALSE, "the stop not proven");
    /* read before any close or release */
    CHECK(!Xf[5].Busy && Xf[5].Status == USB_ERR_ABORTED && !Xf[6].Busy && Xf[6].Status == USB_ERR_ABORTED &&
          pgb.HeldHead == NULL && pgs.HeldHead == NULL, "the gate-held transfers ended by the retirement itself");
    CHECK(!Xf[1].Busy && Xf[1].Status == USB_ERR_ABORTED, "the contiguous bulk transfer ended as aborted");
    CHECK(!Xf[3].Busy && Xf[3].Status == USB_ERR_ABORTED, "the contiguous isochronous transfer ended as aborted");
    CHECK(OnKept(&Xf[0]) && OnKept(&Xf[2]) && Xf[0].Busy && Xf[2].Busy, "the page-backed transfers held");
    CHECK(Xf[4].Status == USB_OK && XfDone[4] == 1, "the one ended before keeps its status");
    linked = 0;
    for (i = 0; i < 1024; i++) {
        if (E->IsoFirst[i] != NULL) {
            linked++;
        }
    }
    {
        EISO *k = E->IsoList;
        while (k != NULL && k != iso) {
            k = k->Next;
        }
        CHECK(iso != NULL && k == iso && iso->Used == 1 && SW_LINKED(IsoTd(iso)[0]) && linked == 1,
              "the isochronous descriptor kept on its list and the frame list");
    }
    CHECK(qb != NULL && (qb->Td[0][2] & TOK_ACTIVE) && (qb->Td[0][3] & ~0xFFFUL) == 0x00200000UL,
          "the bulk qTD still the controller's, naming the client's page");
    /* the controller writes the client's pages after the stop */
    memset(Buf[0], 0x5A, sizeof(Buf[0]));
    memset(Buf[2], 0x5A, sizeof(Buf[2]));
    dma = FhDmaLive;
    mem = FhMemLive;
    RdcuCoreEhci.CtlClose(Ctl);
    UsbClosePipe(&pb);
    UsbClosePipe(&pb2);
    UsbClosePipe(&pi);
    UsbClosePipe(&ps);
    UsbClosePipe(&pgb);
    UsbClosePipe(&pgs);
    d->InUse = 0;
    CHECK(FhDmaLive == dma && FhMemLive == mem, "the closes free nothing");
    RdcuCoreEhci.CtlRelease(Ctl);
    CHECK(XfDone[1] == 1 && XfDone[3] == 1 && XfDone[5] == 1 && XfDone[6] == 1, "each ended one called back once");
    CHECK(XfDone[0] == 0 && XfDone[2] == 0 && XfDone[4] == 1, "the held never, the one ended before not again");
    CHECK(FhDmaLive == dma, "the release gives nothing back");
    RdcuCoreEhci.CtlDestroy(Ctl);
    CHECK(FhMemLive == mem, "the destroy frees nothing");
    same = 1;
    for (i = 0; i < 512; i++) {
        if (Buf[0][i] != 0x5A || Buf[2][i] != 0x5A) {
            same = 0;
        }
    }
    CHECK(same, "read back: the client's pages as the controller wrote them");
    CHECK((qb->Td[0][2] & TOK_ACTIVE) && (qb->Td[0][3] & ~0xFFFUL) == 0x00200000UL,
          "read back: the qTD as the controller left it");
    NoViolation();
}

static void CaseRaces(void)
{
    MemberResumeRace();
    /* the resume's first turn clears Asleep before any register is read;
       its Run/Stop turn is the second */
    ResumeRace("halt before the resume's first check", PT_CW_UP, 1, 1);
    ResumeRace("halt in the resume's first turn", PT_ASLEEP_CLR, 1, 0);
    ResumeRace("halt before the Run/Stop turn's check", PT_CW_UP, 2, 0);
    ResumeRace("halt between the check and the Run/Stop write", PT_CMD_READ, 1, 0);
    ResumeRace("halt after the Run/Stop write", PT_CMD_RS, 1, 0);
    ResumeRace("halt after Suspending cleared", PT_ASLEEP_CLR, 2, 0);
    ResumeRace("halt after Asleep cleared", PT_CW_DOWN, 2, 0);
    ResumeRace("halt after the Run/Stop turn", PT_AFTER_TURN, 2, 0);
    FoundRunning("halt before the first count of a resume that finds the controller running", PT_CW_UP, 1, 0);
    FoundRunning("halt in the first turn of a resume that finds the controller running", PT_ASLEEP_CLR, 1, 0);
    FoundRunning("halt while the resume halts a controller found running", PT_CMD_READ, 1, 0);
    FoundRunning("halt never seen while the resume halts a controller found running", PT_CMD_READ, 1, 1);
    SuspendRace("halt before the suspend's first turn's check", PT_CW_UP, 1, 0);
    SuspendRace("halt in the suspend's first turn", PT_CMD_READ, 1, 0);
    SuspendRace("halt after the suspend's first turn's write", PT_CMD_WR, 1, 0);
    SuspendRace("halt as the suspend's first turn's count is lowered", PT_CW_DOWN, 1, 0);
    SuspendRace("halt after the suspend's first turn", PT_AFTER_TURN, 1, 4);
    SuspendRace("halt before the suspend's second turn's check", PT_CW_UP, 2, 0);
    SuspendRace("halt in the suspend's second turn", PT_CMD_READ, 2, 0);
    SuspendRace("halt after the suspend's second turn's write", PT_CMD_WR, 2, 0);
    SuspendRace("halt as the suspend's second turn's count is lowered", PT_CW_DOWN, 2, 0);
    SuspendRace("halt after the suspend's second turn", PT_AFTER_TURN, 2, 2);
}

/* ---- The isochronous slice's wiring (design record 0063, step 3e) ----- */

static RDCU_XFER RxIso;

static void RxIsoComplete(RDCU_XFER *X)
{
    (void)X;
}

static RDCU_ISO_PACKET PkIso[130];
static UCHAR IsoBig[130 * 64];

/* an isochronous transfer of N 64-byte packets at 64-byte offsets on P,
   with Policy and StartFrame; the owner's buffer IsoBig, its device
   address the core reads for its descriptors */
static void IsoAsk(USB_PIPE *P, RDCU_ISO_PACKET *Pk, ULONG N, RDCU_U32 Policy, RDCU_U32 Start)
{
    ULONG i;

    memset(&RxIso, 0, sizeof(RxIso));
    for (i = 0; i < N; i++) {
        Pk[i].Offset = i * 64;
        Pk[i].Length = 64;
        Pk[i].Actual = 0;
        Pk[i].Status = RDCU_OK;
    }
    RxIso.Pipe = (RDCU_PIPE *)(void *)P;
    RxIso.Buffer = IsoBig;
    RxIso.DevAddr = 0x00300000UL;
    RxIso.Length = N * 64;
    RxIso.Direction = RDCU_DIR_IN;
    RxIso.Packets = Pk;
    RxIso.PacketCount = N;
    RxIso.StartPolicy = Policy;
    RxIso.StartFrame = Start;
    RxIso.Complete = RxIsoComplete;
}

static USB_XFER XfIso;
static USB_XFER XfIsoB;
static USB_XFER XfIsoC;
static USB_XFER XfIsoD;
static USB_ISO_PACKET PkSeam[130];
static USB_ISO_PACKET PkSeamB[16];
static USB_ISO_PACKET PkSeamC[2];
static USB_ISO_PACKET PkSeamD[2];

static void XfIsoDone(USB_XFER *X)
{
    (void)X;
}

/* a submit of N 64-byte packets straight to the core, without the device
   layer's request pool: the core's IsoSubmit alone */
static int IsoGoX(USB_XFER *X, USB_ISO_PACKET *Pk, USB_PIPE *P, ULONG N, RDCU_U32 Policy, RDCU_U32 Start)
{
    ULONG i;

    memset(X, 0, sizeof(*X));
    for (i = 0; i < N; i++) {
        Pk[i].Offset = i * 64;
        Pk[i].Length = 64;
        Pk[i].Actual = 0;
        Pk[i].Status = USB_ERR_BUSY;
    }
    X->Pipe = P;
    X->Iso = Pk;
    X->IsoCount = N;
    X->IsoPolicy = (ULONG)Policy;
    X->IsoStart = Start;
    X->Length = N * 64;
    X->Phys = 0x00300000UL;
    X->DirIn = 1;
    X->Complete = XfIsoDone;
    return UsbSubmit(X);
}

static int IsoGo(USB_PIPE *P, ULONG N, RDCU_U32 Policy, RDCU_U32 Start)
{
    return IsoGoX(&XfIso, PkSeam, P, N, Policy, Start);
}

/* the close, the pipe's close and the release after a proven stop */
static void IsoEnd(USB_DEV *D, USB_PIPE *P)
{
    RdcuCoreEhci.CtlClose(Ctl);
    UsbClosePipe(P);
    D->InUse = 0;
    RdcuCoreEhci.CtlRelease(Ctl);
    RdcuCoreEhci.CtlDestroy(Ctl);
    Ctl = RDCU_NULL;
    Hc = NULL;
    E = NULL;
}

/* A deferred poll at every unlock of the controller lock, and in every wait,
   while a cancel runs: the interleavings a cancel must allow. */
static int StormIn;
static int StormPolls;

static void StormUnlock(RDCU_HOST *host, void *context)
{
    (void)host;
    (void)context;
    if (!StormIn) {
        StormIn = 1;
        StormPolls++;
        UsbCtlDeferred(Hc);
        StormIn = 0;
    }
    FhCtlUnlockHook = StormUnlock;
}

static void StormWait(RDCU_HOST *host, void *context)
{
    Frx = (Frx + 100 * 8) & 0x3FFF;
    StormUnlock(host, context);
}

/* Every qTD of a request retired by the controller, Left bytes of its data
   not moved. */
static void StormRetire(EQH *q, USB_XFER *x, ULONG Left)
{
    ULONG i, slot = x->Hc[2];

    if (q->Pipe->Type == USB_EP_CONTROL) {
        for (i = 0; i < x->Hc[0]; i++) {
            q->Td[i][2] &= ~(TOK_ACTIVE | (0x7FFFUL << 16));
        }
        q->Td[q->DataTd][2] |= Left << 16;
        return;
    }
    q->Td[slot][2] = (q->Td[slot][2] & ~(TOK_ACTIVE | (0x7FFFUL << 16))) | (Left << 16);
}

/* A cancel of one or two queued requests with polls inside it. Ended: the
   first one retired in full (1) or short (2) before the cancel, not yet
   polled, and 3 and 4 the same with no poll inside the
   cancel at all. Contract: the contract's cancel of each request, its hardware part
   in the work entry; else the core's own cancel of the pipe. */
static void CaseCancelStorm(UCHAR Type, int In, int Ended, int Contract, int Split)
{
    static USB_XFER iso[2];
    static USB_ISO_PACKET pk[2][4];
    USB_DEV *d, *hub = NULL;
    USB_PIPE pipe;
    USB_PIPE *p = &pipe;
    USB_XFER *x[2];
    ULONG want = 64, i, k;
    ULONG n = Type != USB_EP_CONTROL ? 2 : 1;
    RDCU_U32 nb = 0;
    int quiet = Ended > 2;

    if (quiet) {
        Ended -= 2;
    }
    Fresh("a cancel with deferred polls inside it", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    if (Type == USB_EP_CONTROL) {
        d = MkCtlDev();
        p = &d->Ep0;
        p->DirIn = (UCHAR)In;
    } else {
        if (Split) {
            hub = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
        }
        d = MkDev(2, (UCHAR)(Split ? USB_SPEED_FULL : USB_SPEED_HIGH), 3, hub, (UCHAR)Split);
        CHECK(OpenEp(d, p, (UCHAR)(In ? 0x81 : 0x01), Type, 64,
                     (UCHAR)(Type == USB_EP_BULK ? 0 : Split ? 1 : 4)) == USB_OK, "pipe opened");
    }
    FrameFreeze = 1;
    Frx = 0;
    if (Type == USB_EP_ISOCH) {
        EISO *ring = (EISO *)p->HcPriv;

        want = 4 * 64;
        for (i = 0; i < 2; i++) {
            x[i] = &iso[i];
            CHECK(IsoGoX(x[i], pk[i], p, 4, RDCU_ISO_ASAP, 0) == USB_OK, "queued");
        }
        if (Ended) {
            for (k = 0; k < 4; k++) {
                ULONG *t = IsoTd(ring)[k];
                ULONG left = (k == 3 && Ended == 2) ? 16 : 0;

                if (Split) {
                    t[3] = (t[3] & ~(SITD_ACTIVE | (0x3FFUL << 16))) | (left << 16);
                } else {
                    t[1 + SW_SLOT(t)] = (t[1 + SW_SLOT(t)] & ~(ITD_ACTIVE | 0x0FFF0000UL)) | ((64 - left) << 16);
                }
            }
            if (Ended == 2 && (In || Split)) {
                want -= 16;
            }
            /* past the first request's last frame, not the second's */
            Frx = ((x[0]->IsoFrame + 3 + 2) * 8) & 0x3FFF;
        }
    } else {
        CoOrderN = 0;
        CoCancelFrom = CoCancelOf = -1;
        for (i = 0; i < n; i++) {
            x[i] = &Cox[i];
            CHECK(CoSubmit((int)i, p) == USB_OK, "queued");
        }
        if (Ended) {
            StormRetire((EQH *)p->HcPriv, x[0], Ended == 2 ? 16 : 0);
            want -= Ended == 2 ? 16 : 0;
        }
    }
    if (Contract) {
        for (i = 0; i < n; i++) {
            (void)UsbDlXferCancelOne((RDCU_PIPE *)(void *)p, &CoReq[i]);
        }
    }
    StormPolls = 0;
    if (!quiet) {
        Host.WaitHook = StormWait;
        FhCtlUnlockHook = StormUnlock;
    } else {
        Host.WaitHook = (FH_WAIT_HOOK)0;
    }
    if (Contract) {
        (void)UsbCtlWork(Hc, &nb);
    } else {
        UsbCancelPipe(p);
    }
    FhCtlUnlockHook = (FH_UNLOCK_HOOK)0;
    Host.WaitHook = Hook;
    CoDeferred();
    CHECK((StormPolls != 0) == !quiet && p->Cur == NULL, "polls ran and the pipe is empty");
    for (i = 0; i < n; i++) {
        CHECK(!x[i]->Busy && (Type == USB_EP_ISOCH || CoDone[i] == 1), "ended once");
        if (i == 0 && Ended) {
            CHECK(x[i]->Status == USB_OK && x[i]->Actual == want,
                  "one that ended before the cancel keeps its status and length");
        } else {
            CHECK(x[i]->Status == USB_ERR_ABORTED && x[i]->Actual == 0,
                  "a cancelled request is never reported as moved");
        }
    }
    /* the pipe goes on: the same request object used again completes */
    if (Type == USB_EP_ISOCH) {
        CHECK(IsoGoX(x[0], pk[0], p, 1, RDCU_ISO_ASAP, 0) == USB_OK, "queued again");
        Frx = ((x[0]->IsoFrame + 2) * 8) & 0x3FFF;
        CoDeferred();
        CHECK(!x[0]->Busy && x[0]->Status == USB_OK, "ended by its frame");
    } else {
        CHECK(CoSubmit(0, p) == USB_OK, "queued again");
        StormRetire((EQH *)p->HcPriv, x[0], 0);
        CoDeferred();
        CHECK(CoDone[0] == 1 && x[0]->Status == USB_OK && x[0]->Actual == 64, "completes");
    }
    if (Type == USB_EP_CONTROL) {
        UsbClosePipe(p);
        HsPageFree(Hc, d->Page, USB_PAGE_SIZE);
        d->Page = NULL;
    }
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    if (Type != USB_EP_CONTROL) {
        if (hub != NULL) {
            hub->InUse = 0;
        }
        IsoEnd(d, p);
    } else {
        EndIt();
    }
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    NoViolation();
}

static void CaseCancelStorms(void)
{
    static const UCHAR types[] = { USB_EP_CONTROL, USB_EP_ISOCH, USB_EP_BULK, USB_EP_INTERRUPT };
    int t, in, ended;

    for (t = 0; t < 4; t++) {
        for (in = 0; in < 2; in++) {
            for (ended = 0; ended < 5; ended++) {
                CaseCancelStorm(types[t], in, ended, 0, 0);
                CaseCancelStorm(types[t], in, ended, types[t] != USB_EP_ISOCH, types[t] == USB_EP_ISOCH);
            }
        }
    }
}

static void CaseIso(void)
{
    USB_DEV *d;
    USB_PIPE p;
    EISO *iso;
    RDCU_FRAME fr;
    RDCU_ISO_INFO info;
    ULONG now;

    /* the table's two entries, the core's HCD_OPS member and IsoMaxPackets */
    Fresh("the isochronous slice's wiring", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    CHECK(RdcuCoreEhci.CtlFrame == UsbDlCtlFrame && RdcuCoreEhci.PipeIsoInfo == UsbDlPipeIsoInfo,
          "the table's CtlFrame and PipeIsoInfo the shared layer's");
    CHECK(EhciOps.FrameRead == EhciFrameRead, "FrameRead in HCD_OPS");
    CHECK(Hc->IsoMaxPackets == EISO_DESC, "IsoMaxPackets 128 at the start");
    FrameStep = 1; /* deterministic frame-axis progression for this case */
    Frx = 0;
    CHECK(RdcuCoreEhci.CtlFrame(Ctl, &fr) == RDCU_OK && fr.Frame == 1 && fr.Microframe == 0,
          "the frame read: FRINDEX >> 3, its microframe");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &p, 0x85, USB_EP_ISOCH, 512, 4) == USB_OK, "an isochronous pipe opened");
    CHECK(RdcuCoreEhci.PipeIsoInfo((RDCU_PIPE *)&p, &info) == RDCU_OK, "a pipe's limits");
    CHECK(info.IntervalUframes == 8 && info.MaxPackets == 128 && info.MaxPacketBytes == 512 &&
          info.Lead == 2 && info.Ahead == 900 && info.Behind == 1024 && info.Span == 900 && info.Flags == 0,
          "the figures of section 5");
    CHECK(info.Frame == 2 && info.Microframe == 0, "the frame read in the same call");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    IsoEnd(d, &p);
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    NoViolation();

    /* an ASAP transfer: placed at the restart lead, IsoFrame from the plan */
    Fresh("an isochronous transfer, ASAP", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &p, 0x85, USB_EP_ISOCH, 512, 4) == USB_OK, "an isochronous pipe opened");
    iso = (EISO *)p.HcPriv;
    FrameStep = 1; /* deterministic frame-axis progression for this case */
    Frx = 0;
    CHECK(IsoGo(&p, 2, RDCU_ISO_ASAP, 0) == USB_OK, "accepted");
    now = Hc->IsoAxis.Frame;
    CHECK(now == 1, "the axis's first reading: FRINDEX >> 3");
    CHECK(p.Cur != NULL && p.Cur->IsoFrame == now + USB_ISO_RESTART_FRAMES, "IsoFrame from the plan");
    CHECK(SW_FRAME(IsoTd(iso)[0]) == now + USB_ISO_RESTART_FRAMES &&
          SW_FRAME(IsoTd(iso)[1]) == now + USB_ISO_RESTART_FRAMES + 1,
          "each packet in its own frame, at the restart lead");
    CHECK(E->Frames[(now + USB_ISO_RESTART_FRAMES) & 1023] == IsoPhys(iso)[0] &&
          E->Frames[(now + USB_ISO_RESTART_FRAMES + 1) & 1023] == IsoPhys(iso)[1],
          "the iTDs linked in the frame list");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    IsoEnd(d, &p);
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    NoViolation();

    /* an explicit start whose leading packets are late */
    Fresh("an explicit start, its leading packets late", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &p, 0x85, USB_EP_ISOCH, 512, 4) == USB_OK, "an isochronous pipe opened");
    iso = (EISO *)p.HcPriv;
    FrameStep = 1; /* deterministic frame-axis progression for this case */
    Frx = 0;
    CHECK(RdcuCoreEhci.CtlFrame(Ctl, &fr) == RDCU_OK && fr.Frame == 1, "the frame read");
    /* the submit's reading is the next frame: packet 0 at it, packets 1 and
       2 a frame on, all but the last before now + Lead */
    CHECK(IsoGo(&p, 3, RDCU_ISO_AT_FRAME, fr.Frame + 1) == USB_OK, "accepted");
    now = Hc->IsoAxis.Frame;
    CHECK(now == fr.Frame + 1, "the submit reads the next frame");
    CHECK(p.Cur != NULL && p.Cur->IsoFrame == fr.Frame + 1, "IsoFrame the start asked");
    CHECK(p.Cur != NULL && p.Cur->Iso[0].Status == USB_ERR_FRAME && p.Cur->Iso[0].Actual == 0 &&
          p.Cur->Iso[1].Status == USB_ERR_FRAME && p.Cur->Iso[1].Actual == 0,
          "the late packets answered USB_ERR_FRAME, Actual 0");
    CHECK(p.Cur != NULL && p.Cur->Iso[2].Status == USB_ERR_BUSY, "the last packet queued");
    CHECK(iso->Used == 1 && SW_FRAME(IsoTd(iso)[0]) == fr.Frame + 3 && SW_FIRST(IsoTd(iso)[0]) == 2 &&
          SW_LINKED(IsoTd(iso)[0]) && !SW_LINKED(IsoTd(iso)[1]),
          "only the last packet linked, in its frame's entry");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    IsoEnd(d, &p);
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    NoViolation();

    /* a start outside the window, and one all late: refused, nothing queued */
    Fresh("a refused start", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &p, 0x85, USB_EP_ISOCH, 512, 4) == USB_OK, "an isochronous pipe opened");
    FrameStep = 1; /* deterministic frame-axis progression for this case */
    Frx = 0;
    CHECK(RdcuCoreEhci.CtlFrame(Ctl, &fr) == RDCU_OK && fr.Frame == 1, "the frame read");
    CHECK(IsoGo(&p, 2, RDCU_ISO_AT_FRAME, fr.Frame + 1 + USB_ISO_AHEAD_FRAMES + 1) == USB_ERR_FRAME,
          "after Ahead refused");
    CHECK(p.Cur == NULL, "nothing queued");
    CHECK(IsoGo(&p, 2, RDCU_ISO_AT_FRAME, fr.Frame + 1 - USB_ISO_BEHIND_FRAMES - 1) == USB_ERR_FRAME,
          "before Behind refused");
    CHECK(p.Cur == NULL, "nothing queued");
    CHECK(IsoGo(&p, 2, RDCU_ISO_AT_FRAME, fr.Frame - 1) == USB_ERR_FRAME, "all late refused");
    CHECK(p.Cur == NULL, "nothing queued");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    IsoEnd(d, &p);
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    NoViolation();

    /* the MaxPackets boundary: 128 the core's ring holds, one more refused
       by the shared layer before the core */
    Fresh("the MaxPackets boundary", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &p, 0x85, USB_EP_ISOCH, 512, 4) == USB_OK, "an isochronous pipe opened");
    iso = (EISO *)p.HcPriv;
    FrameStep = 1; /* deterministic frame-axis progression for this case */
    Frx = 0;
    CHECK(IsoGo(&p, 128, RDCU_ISO_ASAP, 0) == USB_OK, "128 packets accepted");
    CHECK(iso->Used == 128, "128 descriptors, one a packet");
    IsoAsk(&p, PkIso, 129, RDCU_ISO_ASAP, 0);
    CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)&p, &RxIso) == RDCU_E_PARAM, "129 refused before the core");
    CHECK(iso->Used == 128, "nothing more taken");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    IsoEnd(d, &p);
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    NoViolation();

    /* a stream across the 32-bit microframe count's lap (record 0063,
       section 4.4): the pipe's next position is a frame on the axis, so a
       second ASAP submit continues where the first one's packets end, and
       an explicit start over those frames is refused */
    Fresh("a stream across the microframe count's lap", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &p, 0x85, USB_EP_ISOCH, 512, 4) == USB_OK, "an isochronous pipe opened");
    iso = (EISO *)p.HcPriv;
    FrameStep = 1; /* deterministic frame-axis progression for this case */
    Frx = 0;
    CHECK(RdcuCoreEhci.CtlFrame(Ctl, &fr) == RDCU_OK && fr.Frame == 1, "the first reading");
    /* 6.2 days on, at a corner of the frame axis whose low 11 bits are the
       counter's again: the axis moves to 0x20000000 on the next reading */
    FhSetClock(Hc->IsoAxis.Ms + 0x20000000UL);
    FrameStep = 1; /* deterministic frame-axis progression for this case */
    Frx = 0;
    CHECK(RdcuCoreEhci.CtlFrame(Ctl, &fr) == RDCU_OK && fr.Frame == 0x20000001UL,
          "the axis at 0x20000001, past the microframe count's lap");
    CHECK(IsoGoX(&XfIsoB, PkSeamB, &p, 16, RDCU_ISO_ASAP, 0) == USB_OK, "sixteen packets");
    CHECK(XfIsoB.IsoFrame == 0x2000000AUL, "placed at the restart lead, now 0x20000002");
    CHECK(IsoGoX(&XfIsoC, PkSeamC, &p, 2, RDCU_ISO_ASAP, 0) == USB_OK, "two more");
    CHECK(XfIsoC.IsoFrame == 0x2000001AUL, "continued at the first transfer's next position");
    CHECK(p.IsoLate == 0, "no restart marked");
    CHECK(E->Frames[0x2000001AUL & 1023] == IsoPhys(iso)[16],
          "the second transfer's first iTD in its frame's entry");
    CHECK(IsoGoX(&XfIsoD, PkSeamD, &p, 2, RDCU_ISO_AT_FRAME, 0x20000010UL) == USB_ERR_FRAME,
          "an explicit start over the queued frames refused");
    CHECK(p.Cur == &XfIsoB && XfIsoB.QNext == &XfIsoC, "nothing queued");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    IsoEnd(d, &p);
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "all freed");
    NoViolation();
}

/* Start with an explicit setting, then exercise the controller's copy. */
static void StartIsoQueue(const char *name, ULONG ms)
{
    Fresh(name, 0x8086, 0x293A);
    Settings[RDCU_SET_ISO_QUEUE_MS].State = RDCU_SET_FOUND;
    Settings[RDCU_SET_ISO_QUEUE_MS].Value = ms;
    CHECK(StartIt() == RDCU_OK, "started with queue setting");
    FrameFreeze = 1;
    Frx = 0;
    Settings[RDCU_SET_ISO_QUEUE_MS].Value = 0;
}

static void CaseIsoGrants(void)
{
    static const struct { ULONG Ms; UCHAR Interval; ULONG Count; ULONG Pages; } cases[] = {
        { 0, 1, 128, 2 }, { 1, 1, 128, 4 }, { 15, 1, 128, 4 },
        { 16, 1, 136, 5 }, { 98, 1, 792, 25 }, { 98, 2, 400, 25 },
        { 150, 1, 1208, 38 }, { 160, 1, 1288, 41 },
        { 255, 1, 2048, 64 }, { 320, 1, 2048, 64 },
        { 320, 2, 1288, 64 }, { 320, 4, 328, 64 },
        { 320, 5, 168, 64 }, { 321, 5, 169, 64 }, { 320, 6, 128, 64 }, { 0xFFFFFFFFUL, 16, 2048, 64 }
    };
    ULONG i;
    USB_DEV *d;
    USB_PIPE p;
    RDCU_ISO_INFO info;
    RDCU_DMA_NEED need;
    int mem, dma;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        StartIsoQueue("EHCI isochronous grants and DMA estimate", cases[i].Ms);
        d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
        mem = FhMemLive;
        CHECK(RdcuCtlDmaNeed(Ctl, &need) == RDCU_OK && need.PerIntPipe == cases[i].Pages &&
              need.Base == 4 && need.PerDevice == 34 && need.PerBulkPipe == 3 &&
              need.Margin == 960 && need.Align == 65536 && need.Boundary == 65536,
              "only the periodic pipe estimate grows");
        dma = FhDmaLive;
        CHECK(OpenEp(d, &p, 0x85, USB_EP_ISOCH, 64, cases[i].Interval) == USB_OK, "open");
        CHECK(RdcuCoreEhci.PipeIsoInfo((RDCU_PIPE *)&p, &info) == RDCU_OK &&
              info.MaxPackets == cases[i].Count && ((EISO *)p.HcPriv)->Count == cases[i].Count &&
              info.Flags == (cases[i].Ms ? RDCU_ISOF_DEEP : 0),
              "latched setting sizes both the advertised grant and the descriptor ring");
        UsbClosePipe(&p);
        CHECK(FhMemLive == mem && E->IsoList == NULL, "close returns the arrays and the schedule");
        CHECK(FhDmaLive == dma + (cases[i].Count == 128 ? 4 : 0),
              "close returns a larger ring's pages to the host");
        CHECK(OpenEp(d, &p, 0x85, USB_EP_ISOCH | 0x10, 64, 1) == USB_OK &&
              RdcuCoreEhci.PipeIsoInfo((RDCU_PIPE *)&p, &info) == RDCU_OK &&
              info.MaxPackets == 128 && info.Flags == (cases[i].Ms ? RDCU_ISOF_DEEP : 0),
              "feedback IN stays at 128");
        CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stop");
        IsoEnd(d, &p);
        CHECK(FhMemLive == 0 && FhDmaLive == 0, "release returns the descriptor pages");
        NoViolation();
    }
}

static void CaseIsoFallback(void)
{
    int failure;
    USB_DEV *d;
    USB_PIPE p;
    int mem, dma;
    unsigned frees;

    /* Ordinary memory, each of the 25 pages of 792 descriptors and each of
       the 50 pages of the reserve refused in turn. */
    StartIsoQueue("EHCI isochronous allocation fallback", 98);
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    /* the fallback's pool pages taken now, so that every count below is the
       larger ring's alone */
    E->IsoQueueMs = 0;
    CHECK(OpenEp(d, &p, 0x85, USB_EP_ISOCH, 64, 1) == USB_OK, "the usual ring");
    UsbClosePipe(&p);
    E->IsoQueueMs = 98;
    mem = FhMemLive;
    dma = FhDmaLive;
    for (failure = 0; failure <= 75; failure++) {
        frees = DmaFrees;
        FhMemFailAt = failure == 0;
        FhDmaFailAt = failure;
        CHECK(OpenEp(d, &p, 0x85, USB_EP_ISOCH, 64, 1) == USB_OK &&
              p.IsoFlags == 0 && p.IsoMaxPackets == 0 && ((EISO *)p.HcPriv)->Count == 128,
              "allocation failure retries with the setting-zero grant");
        CHECK(FhDmaLive == dma && FhDmaFailAt == 0, "a failed ring leaves no page behind it");
        UsbClosePipe(&p);
        CHECK(FhMemLive == mem && FhDmaLive == dma && E->IsoList == NULL &&
              DmaFrees - frees == 128, "fallback and close unwind allocations");
    }
    FhDmaFailAt = 76;
    CHECK(OpenEp(d, &p, 0x85, USB_EP_ISOCH, 64, 1) == USB_OK &&
          p.IsoFlags == RDCU_ISOF_DEEP && p.IsoMaxPackets == 792 && FhDmaLive == dma + 25 &&
          FhDmaFailAt == 1, "25 pages and a reserve of 50 give the requested grant");
    FhDmaFailAt = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stop");
    IsoEnd(d, &p);
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "release returns memory");
    NoViolation();

    /* the usual ring's own blocks fail one by one after the larger ring */
    StartIsoQueue("EHCI unwinds every partially allocated descriptor ring", 98);
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    mem = FhMemLive;
    for (failure = 1; failure <= 128; failure++) {
        frees = DmaFrees;
        FhDmaFailAt = 1;
        DmaBlockFailAt = (ULONG)failure;
        CHECK(OpenEp(d, &p, 0x85, USB_EP_ISOCH, 64, 1) == USB_ERR_NOMEM &&
              DmaFrees - frees == (unsigned)(failure - 1) && FhMemLive == mem && E->IsoList == NULL,
              "a refused open gives back exactly what it took");
    }
    d->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stop");
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "release returns pooled pages");
    NoViolation();
}

/* The host's free pages at the first open, which the deep ring's reserve
   must leave usable by the pipes opened after it (section 16.5). */
#define POOL_MOST 130
#define POOL_PIPES 7
static void *PoolHog[FH_DMA_MAX];

static ULONG PoolRun(ULONG ms, ULONG left, int mode, ULONG *ring)
{
    static const struct { UCHAR Addr, Attr; USHORT Mps; UCHAR Interval; } eps[POOL_PIPES] = {
        { 0x81, USB_EP_ISOCH, 0x1400, 1 }, { 0x82, USB_EP_BULK, 512, 0 },
        { 0x03, USB_EP_BULK, 512, 0 }, { 0x84, USB_EP_INTERRUPT, 64, 4 },
        { 0x05, USB_EP_ISOCH, 192, 4 }, { 0x86, USB_EP_ISOCH | 0x10, 4, 4 },
        { 0x87, USB_EP_BULK, 512, 0 }
    };
    USB_DEV *d;
    USB_PIPE pipes[POOL_PIPES];
    ULONG phys, i, n = 0, opened = 0;

    StartIsoQueue("EHCI pool shared by a camera and the pipes after it", ms);
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    memset(pipes, 0, sizeof(pipes));
    while (n < FH_DMA_MAX && (PoolHog[n] = HsPageAlloc(Hc, USB_PAGE_SIZE, &phys)) != NULL) {
        n++;
    }
    CHECK(n >= left && n < FH_DMA_MAX, "the host has no page left");
    for (i = 0; i < left && n != 0; i++) {
        HsPageFree(Hc, PoolHog[--n], USB_PAGE_SIZE);
    }
    *ring = 0;
    for (i = 0; i < POOL_PIPES; i++) {
        if (OpenEp(d, &pipes[i], eps[i].Addr, eps[i].Attr, eps[i].Mps, eps[i].Interval) == USB_OK) {
            opened |= 1UL << i;
        }
        if (i == 0 && opened) {
            *ring = ((EISO *)pipes[0].HcPriv)->Count;
            if (mode) {
                UsbClosePipe(&pipes[0]);
            }
        }
    }
    while (n != 0) {
        HsPageFree(Hc, PoolHog[--n], USB_PAGE_SIZE);
    }
    for (i = 0; i < POOL_PIPES; i++) {
        if (pipes[i].Opened) {
            UsbClosePipe(&pipes[i]);
        }
    }
    CoDeferred();
    d->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stop");
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "release returns all memory");
    NoViolation();
    return opened;
}

static void CaseIsoSharedPool(void)
{
    int mode;
    ULONG left, zero, deep, ring, first;

    for (mode = 0; mode < 2; mode++) {
        first = 0;
        for (left = 0; left <= POOL_MOST; left++) {
            zero = PoolRun(0, left, mode, &ring);
            deep = PoolRun(320, left, mode, &ring);
            CHECK((zero & ~deep) == 0, "320 ms opens every pipe setting zero opens");
            if (first == 0 && ring == 2048) {
                first = left;
            }
        }
        CHECK(first == 64 + 50, "the deep ring opens from its 64 pages and the reserve");
    }
}

static RDCU_XFER CameraReq[17];
static RDCU_ISO_PACKET CameraPk[17][130];
static UCHAR CameraData[16 * 64 * 3072];
static ULONG CameraDone;

static void CameraComplete(RDCU_XFER *x)
{
    (void)x;
    CameraDone++;
}

static void CameraAsk(USB_PIPE *p, ULONG index, ULONG count, ULONG bytes, ULONG skew)
{
    ULONG i;
    RDCU_XFER *x = &CameraReq[index];

    IsoAsk(p, CameraPk[index], count, RDCU_ISO_ASAP, 0);
    *x = RxIso;
    for (i = 0; i < count; i++) {
        x->Packets[i].Offset = i * bytes;
        x->Packets[i].Length = bytes;
    }
    x->Length = count * bytes;
    x->DevAddr += (index % 16) * 64 * 3072 + skew;
    x->Buffer = CameraData + (index % 16) * 64 * 3072;
    x->Complete = CameraComplete;
}

/* The hand-built pipe does not have a heap-owned contract handle. */
static void FreeIsoFixture(USB_PIPE *p)
{
    CoDeferred();
    while (p->Free != NULL) {
        USB_XFER *x = p->Free;
        p->Free = x->OutNext;
        OsFree(x->IsoMem);
        OsFree(x);
    }
}

static void CaseIsoCamera(void)
{
    USB_DEV *d;
    USB_PIPE p, refused;
    EISO *iso;
    ULONG i, head;
    ULONG load;
    int mem, dma;
    RDCU_DMA_NEED need;

    StartIsoQueue("EHCI high-bandwidth camera admission and replay", 150);
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &p, 0x85, USB_EP_ISOCH, 0x1400, 1) == USB_OK, "three 1024-byte transactions");
    iso = (EISO *)p.HcPriv;
    dma = FhDmaLive;
    mem = FhMemLive;
    load = E->Load[0];
    CHECK(OpenEp(d, &refused, 0x86, USB_EP_ISOCH, 0x1400, 1) == USB_ERR_NOBW &&
          FhMemLive == mem && FhDmaLive == dma &&
          E->Load[0] == load && E->IsoList == iso,
          "bandwidth refusal gives back its full reservation");
    CameraDone = 0;
    for (i = 0; i < 16; i++) {
        CameraAsk(&p, i, 64, 3072, 64);
        CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)&p, &CameraReq[i]) == RDCU_OK,
              "196608-byte request with page-straddling packets");
    }
    CHECK(iso->Used == 128 && iso->NextFrame - p.Cur->IsoFrame == 128,
          "16 times 64 packets cover 128 ms and consume 128 packed iTDs");
    CHECK(SW_COUNT(IsoTd(iso)[0]) == 8 &&
          (IsoTd(iso)[0][15] & ~0xFFFUL) == (CameraReq[0].DevAddr & ~0xFFFUL) + 0x6000,
          "an unaligned packed frame uses the seventh page");
    CHECK(!RdcuCoreEhci.XferCancelOne((RDCU_PIPE *)&p, &CameraReq[8]), "middle cancel refused");
    head = iso->Head;
    CameraAsk(&p, 16, 8, 3072, 0);
    CameraReq[16].Packets[1].Offset = 0x7000;
    CameraReq[16].Length = 0x8000;
    CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)&p, &CameraReq[16]) == RDCU_E_PARAM &&
          iso->Head == head && iso->Used == 128 && SW_LINKED(IsoTd(iso)[0]),
          "eighth page leaves live descriptors and charges intact");
    CameraReq[16].Packets[1].Offset = 0x7000 - 3071;
    CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)&p, &CameraReq[16]) == RDCU_E_PARAM &&
          iso->Head == head && iso->Used == 128,
          "a packet that starts in the seventh page and ends in the eighth is refused");
    CameraAsk(&p, 16, 1, 3073, 0);
    CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)&p, &CameraReq[16]) == RDCU_E_PARAM,
          "3073 exceeds Mult 3");
    CameraAsk(&p, 16, 1, 64, 0);
    CameraReq[16].DevAddr = 0xFFFFFFE0UL;
    CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)&p, &CameraReq[16]) == RDCU_E_PARAM,
          "DMA extent crosses 4 GiB");
    CameraReq[16].DevAddr = 0x300000UL;
    CameraReq[16].Length = RDCU_ISO_DEEP_MAX_BYTES + 1;
    CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)&p, &CameraReq[16]) == RDCU_E_PARAM,
          "deep byte ceiling");
    CameraReq[16].Length--;
    CHECK(RdcuCoreEhci.CtlSuspend(Ctl) == RDCU_OK && iso->Used == 0,
          "kept suspend retires all charges");
    CHECK(RdcuCtlDmaNeed(Ctl, &need) == RDCU_OK && need.PerIntPipe == 38, "sleep keeps DMA estimate");
    CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)&p, &CameraReq[16]) == RDCU_E_BUSY,
          "sleep refuses admission");
    CHECK(RdcuCoreEhci.CtlResume(Ctl) == RDCU_OK, "kept resume");
    CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)&p, &CameraReq[16]) == RDCU_OK &&
          iso->Used == 1, "resume replays with the exact byte ceiling");
    UsbCancelPipe(&p);
    CHECK(iso->Used == 0, "cancel releases charges for replay");
    CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)&p, &CameraReq[16]) == RDCU_OK,
          "request can be submitted again");
    UsbClosePipe(&p);
    FreeIsoFixture(&p);
    d->InUse = 0;
    CHECK(E->IsoList == NULL && CameraDone == 18, "close drains every accepted request once");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stop");
    RdcuCoreEhci.CtlClose(Ctl);
    RdcuCoreEhci.CtlRelease(Ctl);
    CHECK(RdcuCtlDmaNeed(Ctl, &need) == RDCU_OK && need.PerIntPipe == 2, "release restores baseline estimate");
    RdcuCoreEhci.CtlDestroy(Ctl);
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "release returns all memory");
    NoViolation();
}

static RDCU_ISO_PACKET DeepLimitPk[793];

static void CaseIsoPacked(void)
{
    USB_DEV *d;
    USB_PIPE p, other;
    EISO *iso, *otherIso;
    ULONG i, n, frame;
    ULONG *prior;

    StartIsoQueue("EHCI packed queue and prior-lap admission", 98);
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &p, 0x85, USB_EP_ISOCH, 0x1400, 1) == USB_OK, "camera pipe");
    CHECK(OpenEp(d, &other, 0x86, USB_EP_ISOCH, 64, 1) == USB_OK, "small pipe sharing a frame");
    iso = (EISO *)p.HcPriv;
    otherIso = (EISO *)other.HcPriv;
    CameraDone = 0;
    CameraAsk(&other, 16, 1, 64, 0);
    CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)&other, &CameraReq[16]) == RDCU_OK, "queue the other pipe");
    prior = IsoTd(otherIso)[0];
    frame = SW_FRAME(prior);
    SW_FRAME(prior) = frame - 1024;
    CameraAsk(&p, 0, 49, 3072, 0);
    CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)&p, &CameraReq[0]) == RDCU_OK &&
          E->IsoFirst[frame & 1023] == IsoTd(iso)[0] && SW_NEXT(IsoTd(iso)[0]) == prior,
          "a new lap links before a descriptor awaiting retirement");
    SW_FRAME(prior) = frame;
    for (i = 1; i < 12; i++) {
        n = (i < 10 ? 80 : (i == 10 ? 15 : 8));
        CameraAsk(&p, i, n, 3072, 0);
        CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)&p, &CameraReq[i]) == RDCU_OK,
              "high-bandwidth request uses the reported grant");
        if (i == 10) {
            CHECK(iso->NextFrame - frame == 98, "98 ms of camera services");
        }
    }
    CHECK(iso->Used == 109 && SW_COUNT(IsoTd(iso)[6]) == 1 &&
          SW_FRAME(IsoTd(iso)[6]) == SW_FRAME(IsoTd(iso)[7]) &&
          SW_NEXT(IsoTd(iso)[0]) == prior, "request boundaries split iTDs and share frame links");
    CameraAsk(&p, 12, 1, 3072, 0);
    CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)&p, &CameraReq[12]) == RDCU_OK &&
          iso->Used == 110, "a request over the grant fits while iTDs remain free");
    IsoAsk(&p, DeepLimitPk, 793, RDCU_ISO_ASAP, 0);
    CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)&p, &RxIso) == RDCU_E_PARAM,
          "one request above the grant is PARAM");
    UsbClosePipe(&p);
    FreeIsoFixture(&p);
    CHECK(SW_LINKED(prior) && E->IsoFirst[frame & 1023] == prior,
          "close preserves the other pipe in the shared frame slot");
    UsbClosePipe(&other);
    FreeIsoFixture(&other);
    d->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stop");
    EndIt();
    CHECK(CameraDone == 14 && FhMemLive == 0 && FhDmaLive == 0, "requests and allocations reclaimed");
    NoViolation();
}

static void CaseIsoLegacyLimits(void)
{
    ULONG enabled;
    USB_DEV *d, *hub;
    USB_PIPE p;
    RDCU_ISO_INFO info;

    /* high speed at setting zero, then one split pipe at both settings */
    for (enabled = 0; enabled < 3; enabled++) {
        StartIsoQueue("EHCI legacy byte limit and split ring", enabled == 2 ? 320 : 0);
        hub = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
        d = MkDev(2, (UCHAR)(enabled ? USB_SPEED_FULL : USB_SPEED_HIGH), 3, enabled ? hub : NULL, 1);
        CHECK(OpenEp(d, &p, 0x85, USB_EP_ISOCH, 64, (UCHAR)(enabled ? 1 : 4)) == USB_OK, "legacy pipe");
        CHECK(RdcuCoreEhci.PipeIsoInfo((RDCU_PIPE *)&p, &info) == RDCU_OK &&
              info.Flags == 0 && info.MaxPackets == 128 && ((EISO *)p.HcPriv)->Count == 128,
              "legacy pipe reports 128 with no deep flag");
        CameraAsk(&p, 0, 2, 64, 0);
        CameraReq[0].Length = 65537;
        CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)&p, &CameraReq[0]) == RDCU_E_PARAM,
              "65537 bytes refused");
        CameraReq[0].Length--;
        CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)&p, &CameraReq[0]) == RDCU_OK &&
              ((EISO *)p.HcPriv)->Used == 2, "65536 bytes accepted with one descriptor per service");
        if (enabled) {
            CHECK(((EISO *)p.HcPriv)->Split && IsoTd((EISO *)p.HcPriv)[0][2] == 0x1C01,
                  "split IN keeps its start and complete masks");
        }
        UsbClosePipe(&p);
        FreeIsoFixture(&p);
        d->InUse = hub->InUse = 0;
        CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stop");
        EndIt();
        CHECK(FhMemLive == 0 && FhDmaLive == 0, "release returns all memory");
        NoViolation();
    }
}

/* A deep pipe across the 2^29-frame lap of the microframe count. */
static void CaseIsoDeepLap(void)
{
    USB_DEV *d;
    USB_PIPE p;
    EISO *iso;
    RDCU_FRAME fr;

    StartIsoQueue("EHCI deep pipe across the microframe count's lap", 98);
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &p, 0x85, USB_EP_ISOCH, 64, 4) == USB_OK, "deep pipe");
    iso = (EISO *)p.HcPriv;
    CHECK(RdcuCoreEhci.CtlFrame(Ctl, &fr) == RDCU_OK, "the first reading");
    FhSetClock(Hc->IsoAxis.Ms + 0x20000000UL);
    CHECK(RdcuCoreEhci.CtlFrame(Ctl, &fr) == RDCU_OK && fr.Frame >= 0x20000000UL, "past the lap");
    CameraDone = 0;
    CameraAsk(&p, 0, 4, 64, 0);
    CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)&p, &CameraReq[0]) == RDCU_OK &&
          p.Cur->IsoFrame >= 0x20000000UL && SW_FRAME(IsoTd(iso)[0]) == p.Cur->IsoFrame &&
          SW_FRAME(IsoTd(iso)[1]) == p.Cur->IsoFrame + 1,
          "each descriptor carries its frame on the axis");
    UsbClosePipe(&p);
    FreeIsoFixture(&p);
    d->InUse = 0;
    CHECK(CameraDone == 1 && StopIt(RDCU_FALSE) == RDCU_TRUE, "stop");
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "release returns all memory");
    NoViolation();
}

static USB_PIPE *WaitPipe;
static ULONG WaitPolls;
static ULONG WaitSubmit;

/* A deferred poll past every request's last frame, inside the cancel's
   unlocked wait. */
static void IsoWaitPoll(RDCU_HOST *h, void *context)
{
    EISO *iso = (EISO *)WaitPipe->HcPriv;

    (void)h;
    (void)context;
    if (iso != NULL && !iso->Started && WaitPolls == 0) {
        WaitPolls++;
        Frx = (Frx + 100 * 8) & 0x3FFF;
        UsbCtlDeferred(Hc);
        if (WaitSubmit) {
            CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)WaitPipe, &CameraReq[1]) == RDCU_OK &&
                  WaitPipe->HeldHead != NULL, "a submit during the cancel is held");
        }
    } else if (WaitPolls != 0) {
        UsbCtlDeferred(Hc);
    }
}

static void CaseIsoCancelPoll(void)
{
    USB_DEV *d, *hub;
    USB_PIPE p;
    ULONG split;

    for (split = 0; split < 2; split++) {
        StartIsoQueue("EHCI opted-in cancel against a deferred poll", 320);
        hub = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
        d = MkDev(2, (UCHAR)(split ? USB_SPEED_FULL : USB_SPEED_HIGH), 3, split ? hub : NULL, 1);
        CHECK(OpenEp(d, &p, 0x05, USB_EP_ISOCH, 64, (UCHAR)(split ? 1 : 4)) == USB_OK, "OUT pipe");
        CHECK(!split == ((p.IsoFlags & RDCU_ISOF_DEEP) != 0), "deep or split ring");
        CameraDone = 0;
        CameraAsk(&p, 0, 8, 64, 0);
        CameraReq[0].Direction = RDCU_DIR_OUT;
        CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)&p, &CameraReq[0]) == RDCU_OK, "queued OUT");
        CameraAsk(&p, 1, 8, 64, 0);
        CameraReq[1].Direction = RDCU_DIR_OUT;
        WaitPipe = &p;
        WaitPolls = 0;
        WaitSubmit = 1;
        Host.WaitHook = IsoWaitPoll;
        CHECK(RdcuCoreEhci.XferCancel((RDCU_PIPE *)&p) == RDCU_OK, "cancel drained");
        Host.WaitHook = Hook;
        CoDeferred();
        CHECK(WaitPolls == 1 && CameraDone == 1 && CameraReq[0].Status == RDCU_E_CANCELLED &&
              CameraReq[0].Actual == 0, "a cancelled OUT is never credited as sent");
        CHECK(p.HeldHead == NULL && ((EISO *)p.HcPriv)->Used != 0,
              "the held request is given after the cancel");
        WaitPolls = WaitSubmit = 0;
        Host.WaitHook = IsoWaitPoll;
        UsbClosePipe(&p);
        Host.WaitHook = Hook;
        CoDeferred();
        CHECK(WaitPolls == 1 && CameraDone == 2 && CameraReq[1].Status == RDCU_E_CANCELLED &&
              CameraReq[1].Actual == 0, "a poll inside the close credits nothing");
        FreeIsoFixture(&p);
        d->InUse = hub->InUse = 0;
        CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stop");
        EndIt();
        CHECK(FhMemLive == 0 && FhDmaLive == 0, "release returns all memory");
        NoViolation();
    }
}

/* A resume that lost the state, then a suspend whose halt is not seen, each
   with a deep queue live before the suspend. */
static void CaseIsoSleepLoss(void)
{
    USB_DEV *d;
    USB_PIPE p;
    EISO *iso;
    ULONG unproven;

    for (unproven = 0; unproven < 2; unproven++) {
        StartIsoQueue("EHCI deep queue through a failed sleep", 98);
        d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
        CHECK(OpenEp(d, &p, 0x85, USB_EP_ISOCH, 1024, 1) == USB_OK, "deep pipe");
        iso = (EISO *)p.HcPriv;
        CameraDone = 0;
        CameraAsk(&p, 0, 64, 1024, 0);
        CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)&p, &CameraReq[0]) == RDCU_OK, "queued");
        if (unproven) {
            HaltNever = 1;
            CHECK(RdcuCoreEhci.CtlSuspend(Ctl) == RDCU_E_FAILED && Hc->DmaKept,
                  "the halt not seen, the DMA kept");
        } else {
            CHECK(RdcuCoreEhci.CtlSuspend(Ctl) == RDCU_OK && iso->Used == 0, "suspended");
            CfgFlag = 0;
            CHECK(RdcuCoreEhci.CtlResume(Ctl) == RDCU_E_LOST, "lost, the halt proven");
        }
        CHECK(!Hc->Running, "stopped");
        CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)&p, &CameraReq[0]) != RDCU_OK,
              "no submit after the stop");
        UsbClosePipe(&p);
        FreeIsoFixture(&p);
        CHECK(CameraDone == 1, "the request ended once");
        d->InUse = 0;
        EndIt();
        CHECK(unproven ? FhDmaLive != 0 : FhMemLive == 0 && FhDmaLive == 0,
              "release returns the memory, or keeps the DMA the controller may read");
        NoViolation();
    }
}

static RDCU_XFER SparseReq[401];
static RDCU_ISO_PACKET SparsePk[401];

/* The random run of two pipes: requests of 1 to 128 packets, packed or not,
   polls and restarts. Setting zero's run records what it accepts. A deep run
   submits only that and must accept all of it. */
#define PAIR_STEPS 600
#define PAIR_LIVE 160
static UCHAR PairZero[PAIR_STEPS];
static RDCU_XFER PairReq[PAIR_LIVE];
static RDCU_ISO_PACKET PairPk[PAIR_LIVE][128];
static UCHAR PairBusy[PAIR_LIVE];
static ULONG PairMost, PairRefused;

static void PairComplete(RDCU_XFER *x)
{
    PairBusy[x - PairReq] = 0;
}

static void PairRun(ULONG ms, ULONG seed, UCHAR interval, UCHAR attr)
{
    USB_DEV *d;
    USB_PIPE pipes[2];
    USB_PIPE *p;
    EISO *iso;
    ULONG i, k, n, op, live;
    RDCU_STATUS r;

    StartIsoQueue("EHCI paired admission with setting zero", ms);
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &pipes[0], 0x85, attr, 64, interval) == USB_OK &&
          OpenEp(d, &pipes[1], 0x86, USB_EP_ISOCH, 64, interval) == USB_OK, "paired pipes");
    memset(PairBusy, 0, sizeof(PairBusy));
    for (i = 0; i < PAIR_STEPS; i++) {
        seed = seed * 1664525UL + 1013904223UL;
        op = (seed >> 24) & 15;
        n = op < 4 ? 1 : 1 + ((seed >> 12) & 127);
        if (op >= 14) {
            Frx = (Frx + (1 + ((seed >> 16) & 63)) * 8) & 0x3FFF;
            CoDeferred();
            continue;
        }
        for (k = 0; k < PAIR_LIVE && PairBusy[k]; k++) {
        }
        if (k == PAIR_LIVE || (ms != 0 && !PairZero[i])) {
            if (ms == 0) {
                PairZero[i] = 0;
            }
            continue;
        }
        /* one in four on the second pipe, one in seven at a named frame */
        p = &pipes[((seed >> 20) & 3) == 0];
        iso = (EISO *)p->HcPriv;
        if (op >= 12) {
            RDCU_ISO_INFO info;

            CHECK(RdcuCoreEhci.PipeIsoInfo((RDCU_PIPE *)p, &info) == RDCU_OK, "frame read");
            IsoAsk(p, PairPk[k], n, RDCU_ISO_AT_FRAME, info.Frame + ((seed >> 4) & 511));
        } else {
            IsoAsk(p, PairPk[k], n, RDCU_ISO_ASAP, 0);
        }
        PairReq[k] = RxIso;
        PairReq[k].Complete = PairComplete;
        PairBusy[k] = 1;
        r = RdcuCoreEhci.XferSubmit((RDCU_PIPE *)p, &PairReq[k]);
        if (r != RDCU_OK) {
            PairBusy[k] = 0;
        }
        if (ms == 0) {
            PairZero[i] = (UCHAR)(r == RDCU_OK);
            PairRefused += r != RDCU_OK;
            for (live = 0, k = 0; k < PAIR_LIVE; k++) {
                live += PairBusy[k] && PairReq[k].Pipe == (RDCU_PIPE *)&pipes[0]
                            ? PairReq[k].PacketCount : 0;
            }
            if (live > PairMost) {
                PairMost = live;
            }
        } else {
            CHECK(r == RDCU_OK, "a deep pipe accepts what setting zero accepts");
        }
        CHECK(iso->Used <= iso->Count, "descriptors within the ring");
    }
    for (k = 0; k < 2; k++) {
        UsbClosePipe(&pipes[k]);
        FreeIsoFixture(&pipes[k]);
    }
    d->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stop");
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "release returns all memory");
    NoViolation();
}

/* More than 128 linked descriptors taken off the schedule by a cancel and by
   a close, and the memory of a ring whose controller's memory became kept
   inside the close's wait. */
static ULONG KeepWaits, KeepAt;

static void IsoWaitKeep(RDCU_HOST *h, void *context)
{
    (void)h;
    (void)context;
    if (++KeepWaits == KeepAt) {
        Hc->DmaKept = 1;
    }
}

/* The controller reads physical addresses alone: each descriptor's own, and
   what the frame list and the links name. */
static void IsoCheckPhys(EISO *iso)
{
    ULONG i, k, named = 0, wrong = 0;

    for (i = 0; i < iso->Count; i++) {
        ULONG *t = IsoTd(iso)[i];
        ULONG phys = IsoPhys(iso)[i];
        ULONG fi = SW_FRAME(t) & 1023;

        k = i - i % 32;
        wrong += (IsoPhys(iso)[k] & 0xFFF) != 0 || phys != IsoPhys(iso)[k] + (i - k) * 128 ||
                 (UCHAR *)t != (UCHAR *)IsoTd(iso)[k] + (i - k) * 128;
        for (k = 0; k < i; k++) {
            wrong += IsoPhys(iso)[k] == phys;
        }
        if (E->IsoFirst[fi] == t) {
            wrong += E->Frames[fi] != phys;
            named++;
        }
        for (k = 0; k < iso->Count; k++) {
            if (SW_NEXT(IsoTd(iso)[k]) == t) {
                wrong += IsoTd(iso)[k][0] != phys;
                named++;
            }
        }
    }
    CHECK(wrong == 0, "each descriptor's address is its own, and is the one its frame or link names");
    CHECK(named == iso->Count, "every descriptor is named once");
}

/* A failed controller with its memory kept still takes an open: a ring that
   is refused was never on the schedule and leaves no page behind. */
static void CaseIsoRefusedKept(void)
{
    static const int fail[] = { 5, 14, 63 };
    USB_DEV *d;
    USB_PIPE camera, p;
    int dma, mem, i;

    StartIsoQueue("EHCI refused deep opens with the memory kept", 98);
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    /* the usual ring's pool pages taken first */
    FhDmaFailAt = 1;
    CHECK(OpenEp(d, &p, 0x85, USB_EP_ISOCH, 64, 2) == USB_OK && p.IsoFlags == 0, "the usual ring");
    UsbClosePipe(&p);
    dma = FhDmaLive;
    /* part way through 13 pages, then the reserve's first and last page */
    for (i = 0; i < 3; i++) {
        Hc->DmaKept = 1;
        FhDmaFailAt = fail[i];
        CHECK(OpenEp(d, &p, 0x85, USB_EP_ISOCH, 64, 2) == USB_OK && p.IsoFlags == 0 &&
              FhDmaFailAt == 0 && FhDmaLive == dma, "a ring given up returns its pages");
        Hc->DmaKept = 0;
        UsbClosePipe(&p);
    }
    CHECK(OpenEp(d, &camera, 0x85, USB_EP_ISOCH, 0x1400, 1) == USB_OK, "camera pipe");
    dma = FhDmaLive;
    mem = FhMemLive;
    Hc->DmaKept = 1;
    for (i = 0; i < 3; i++) {
        CHECK(OpenEp(d, &p, 0x86, USB_EP_ISOCH, 0x1400, 1) == USB_ERR_NOBW &&
              FhDmaLive == dma && FhMemLive == mem, "a bandwidth refusal returns its pages");
    }
    Hc->DmaKept = 0;
    UsbClosePipe(&camera);
    d->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stop");
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "release returns all memory");
    NoViolation();
}

static void CaseIsoCancelFull(void)
{
    USB_DEV *d;
    USB_PIPE p;
    EISO *iso;
    ULONG i, round, linked;
    int dma;

    StartIsoQueue("EHCI cancel and close of a full deep ring", 98);
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    dma = FhDmaLive;
    CHECK(OpenEp(d, &p, 0x85, USB_EP_ISOCH, 64, 2) == USB_OK, "interval two");
    iso = (EISO *)p.HcPriv;
    CHECK(iso->Count == 400 && FhDmaLive == dma + 13, "13 pages of the host");
    for (round = 0; round < 2; round++) {
        CameraDone = 0;
        for (i = 0; i < 400; i++) {
            IsoAsk(&p, &SparsePk[i], 1, RDCU_ISO_ASAP, 0);
            SparseReq[i] = RxIso;
            SparseReq[i].Complete = CameraComplete;
            CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)&p, &SparseReq[i]) == RDCU_OK, "queued");
        }
        for (linked = 0, i = 0; i < 400; i++) {
            linked += SW_LINKED(IsoTd(iso)[i]) != 0;
        }
        CHECK(linked == 400, "every descriptor linked");
        IsoCheckPhys(iso);
        if (round == 0) {
            DeferOn = 1;
            CHECK(RdcuCoreEhci.XferCancel((RDCU_PIPE *)&p) == RDCU_OK, "cancel drained");
            DeferOn = 0;
            for (linked = 0, i = 0; i < 400; i++) {
                linked += SW_LINKED(IsoTd(iso)[i]) != 0 || (IsoTd(iso)[i][1 + SW_SLOT(IsoTd(iso)[i])] & ITD_ACTIVE);
            }
            CHECK(linked == 0 && iso->Used == 0, "no descriptor linked or active");
        } else {
            UsbClosePipe(&p);
            CHECK(FhDmaLive == dma, "close returns the ring's pages");
        }
        CoDeferred();
        for (linked = 0, i = 0; i < 1024; i++) {
            linked += E->IsoFirst[i] != NULL;
        }
        CHECK(linked == 0 && CameraDone == 400, "no frame keeps a descriptor and each request ended once");
    }
    FreeIsoFixture(&p);
    /* the first close counts its waits, the second sets the mark in the last */
    KeepAt = 0;
    for (round = 0; round < 2; round++) {
        CHECK(OpenEp(d, &p, 0x85, USB_EP_ISOCH, 64, 2) == USB_OK && FhDmaLive == dma + 13, "opened again");
        /* a descriptor on the schedule, the only thing the core's close waits
           for (design record 0128); UsbClosePipe would take it off first */
        IsoTd((EISO *)p.HcPriv)[0][0] = LINK_T;
        IsoLink(E, (EISO *)p.HcPriv, 0, 9);
        KeepWaits = 0;
        Host.WaitHook = IsoWaitKeep;
        EhciPipeClose(&p);
        Host.WaitHook = Hook;
        d->Pipes = p.DevNext;       /* as UsbClosePipe takes it off */
        CHECK(E->IsoList == NULL && Hc->DmaKept == (round != 0) &&
              FhDmaLive == dma + (round != 0 ? 13 : 0),
              "a ring's pages are kept with the controller's memory");
        KeepAt = KeepWaits;
    }
    Hc->DmaKept = 0;
    d->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stop");
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 13, "only the kept ring's pages remain");
    NoViolation();
}

static void CaseIsoPaired(void)
{
    static const ULONG settings[] = { 1, 98, 320 };
    static const UCHAR intervals[] = { 1, 2, 4, 5 };
    ULONG n, s;

    PairMost = PairRefused = 0;
    for (n = 0; n < 16; n++) {
        PairRun(0, 0x63 + n * 0x71B11UL, intervals[n % 4], USB_EP_ISOCH);
        for (s = 0; s < 3; s++) {
            PairRun(settings[s], 0x63 + n * 0x71B11UL, intervals[n % 4],
                    (UCHAR)(USB_EP_ISOCH | (n >= 12 && s == 2 ? 0x10 : 0)));
        }
    }
    CHECK(PairMost > 792 && PairRefused != 0,
          "setting zero packs above the grant and also fills its ring");
}

static void CaseIsoSparse(void)
{
    USB_DEV *d;
    USB_PIPE p;
    EISO *iso;
    ULONG i;
    RDCU_U32 first;

    StartIsoQueue("EHCI sparse ring admission", 98);
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &p, 0x85, USB_EP_ISOCH, 64, 2) == USB_OK, "interval two");
    iso = (EISO *)p.HcPriv;
    Frx = 1013 * 8;
    for (i = 0; i < 401; i++) {
        IsoAsk(&p, &SparsePk[i], 1, RDCU_ISO_ASAP, 0);
        SparseReq[i] = RxIso;
        SparseReq[i].Complete = CameraComplete;
    }
    CameraDone = 0;
    for (i = 0; i < 400; i++) {
        CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)&p, &SparseReq[i]) == RDCU_OK,
              "single-packet submission uses one descriptor");
    }
    first = p.Cur->IsoFrame;
    CHECK(iso->Used == 400 && iso->Head == 0 &&
          SW_FRAME(IsoTd(iso)[0]) == first &&
          SW_FRAME(IsoTd(iso)[399]) == first + 99,
          "400 descriptors cross the frame-list wrap and fill the ring");
    CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)&p, &SparseReq[400]) == RDCU_E_BUSY &&
          SW_LINKED(IsoTd(iso)[0]) && SW_LINKED(IsoTd(iso)[399]) && iso->Head == 0,
          "one over the ring leaves older descriptors linked");
    Frx = (Frx + 112 * 8) & 0x3FFF;
    CoDeferred();
    CHECK(CameraDone == 400 && iso->Used == 0, "poll returns every charge");
    CHECK(RdcuCoreEhci.XferSubmit((RDCU_PIPE *)&p, &SparseReq[400]) == RDCU_OK &&
          iso->Head == 1 && SW_LINKED(IsoTd(iso)[0]), "restart reuses the wrapped ring");
    UsbClosePipe(&p);
    FreeIsoFixture(&p);
    CHECK(CameraDone == 401 && E->IsoList == NULL, "close retires the restarted request");
    d->InUse = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stop");
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "release returns all memory");
    NoViolation();
}

static void CaseCancelOne(void)
{
    USB_DEV *d;
    USB_PIPE pb;
    EQH *qb;
    RDCU_U32 nb = 0;
    int reg;
    int iw;
    int wakes;
    int kicks;

    Fresh("the one-transfer cancel: the one the core has, marked alone", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &pb, 0x81, USB_EP_BULK, 512, 0) == USB_OK, "bulk IN");
    qb = (EQH *)pb.HcPriv;
    CHECK(qb != NULL, "the core's queue head");
    if (qb == NULL) {
        EndIt();
        return;
    }
    CoOrderN = 0;
    CoCancelFrom = -1;
    CoCancelOf = -1;
    CHECK(CoSubmit(0, &pb) == USB_OK, "one in flight");
    CHECK(qb->Pipe->Cur == &Cox[0] && (qb->Td[0][2] & TOK_ACTIVE), "its qTD the controller's");
    wakes = Host.Wakes;
    kicks = Host.Kicks;
    CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&pb, &CoReq[0]) == RDCU_TRUE, "marked");
    CHECK(pb.Gate == 1 && Hc->AskHead == &pb && Host.Wakes == wakes + 1 && Host.Kicks == kicks,
          "the gate closed, the hardware part owed to the work entry, a deferred run asked, not made");
    CHECK((qb->Td[0][2] & TOK_ACTIVE), "the core not asked yet: its qTD still active");
    CHECK(CoSubmit(1, &pb) == USB_OK && CoSubmit(2, &pb) == USB_OK, "two more accepted behind the gate");
    CHECK(pb.HeldHead != NULL && pb.HeldHead->Req == &CoReq[1] && !pb.HeldHead->Marked &&
          pb.HeldTail != NULL && pb.HeldTail->Req == &CoReq[2] && !pb.HeldTail->Marked,
          "both held, neither marked");
    CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&pb, &CoReq[0]) == RDCU_TRUE && pb.Gate == 2,
          "the one the core has again: marked alone, the held ones not");

    Case = "the one-transfer cancel: the hardware part";
    iw = IaadWrites;
    FhSetContext(FH_CTX_WORK);
    (void)UsbCtlWork(Hc, &nb);
    CHECK(IaadWrites == iw + 1, "the core's cancel rang the doorbell once");
    CHECK(CoDone[0] == 0, "the marked one's callback a deferred run's, not made yet");
    CHECK(pb.Gate == 0 && Hc->AskHead == NULL && pb.Cur != NULL && pb.Cur->Req == &CoReq[1] &&
          pb.Cur->QNext == &Cox[2] && pb.HeldHead == NULL,
          "the gate open and both held requests given in order");
    CoDeferred();
    CHECK(CoDone[0] == 1 && CoStatus[0] == USB_ERR_ABORTED && CoOrder[0] == 1,
          "the marked one called back once, cancelled");
    CHECK(CoDone[1] == 0 && CoDone[2] == 0, "the others not ended");
    CoRetire(qb);
    CHECK(CoDone[1] == 1 && CoStatus[1] == USB_OK && CoOrder[1] == 2, "the next completes normally, in order");
    CoRetire(qb);
    CHECK(CoDone[2] == 1 && CoStatus[2] == USB_OK && CoOrder[2] == 3, "the last completes normally, in order");
    CHECK(qb->Qh[5] == LINK_T && !(qb->Td[0][2] & TOK_ACTIVE), "the queue head's overlay idle, no dangling link");

    Case = "the one-transfer cancel: nothing to mark";
    wakes = Host.Wakes;
    kicks = Host.Kicks;
    reg = RegAll;
    CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&pb, &CoReq[0]) == RDCU_FALSE, "its callback done: not marked");
    CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&pb, &CoReq[3]) == RDCU_FALSE, "never submitted: not marked");
    CHECK(UsbDlXferCancelOne(RDCU_NULL, &CoReq[1]) == RDCU_FALSE &&
          UsbDlXferCancelOne((RDCU_PIPE *)(void *)&pb, RDCU_NULL) == RDCU_FALSE,
          "no pipe, no transfer: not marked");
    CHECK(Host.Wakes == wakes && Host.Kicks == kicks && RegAll == reg && pb.Gate == 0,
          "nothing asked, no register touched");

    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    RdcuCoreEhci.CtlClose(Ctl);
    UsbClosePipe(&pb);
    d->InUse = 0;
    RdcuCoreEhci.CtlRelease(Ctl);
    RdcuCoreEhci.CtlDestroy(Ctl);
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block back");
    NoViolation();

    Fresh("the one-transfer cancel: the middle held one ended from inside another's callback", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    CHECK(OpenEp(d, &pb, 0x81, USB_EP_BULK, 512, 0) == USB_OK, "bulk IN");
    qb = (EQH *)pb.HcPriv;
    CoOrderN = 0;
    CoCancelFrom = -1;
    CoCancelOf = -1;
    CHECK(CoSubmit(0, &pb) == USB_OK, "one in flight");
    CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&pb, &CoReq[0]) == RDCU_TRUE, "the gate closed");
    CHECK(CoSubmit(1, &pb) == USB_OK && CoSubmit(2, &pb) == USB_OK, "two held behind it");
    /* the transfer the core has completes normally before the hardware part,
       its callback cancelling the middle held one */
    CoCancelFrom = 0;
    CoCancelOf = 1;
    {
        int ckicks = Host.Kicks;
        CoRetire(qb);
        CHECK(CoDone[0] == 1 && CoStatus[0] == USB_OK, "the one the core has completed, its status kept");
        CHECK(CoCancelAnswer == RDCU_TRUE, "the middle held one marked from inside that callback");
        CHECK(Host.Kicks == ckicks + 1, "a deferred run asked for the middle one's callback");
        CHECK(CoDone[1] == 0, "no callback of the middle one inside it");
    }
    CoDeferred();
    CHECK(CoDone[1] == 1 && CoStatus[1] == USB_ERR_ABORTED && CoDone[2] == 0,
          "the middle one called back once, cancelled; the last held untouched");
    FhSetContext(FH_CTX_WORK);
    (void)UsbCtlWork(Hc, &nb);
    CHECK(pb.Gate == 0 && Hc->AskHead == NULL && pb.Cur != NULL && pb.Cur->Req == &CoReq[2],
          "nothing marked left, so the core was not asked; the gate open, the last one given");
    CoRetire(qb);
    CHECK(CoDone[2] == 1 && CoStatus[2] == USB_OK, "the last one completes normally");
    CHECK(CoOrder[0] == 1 && CoOrder[1] == 2 && CoOrder[2] == 3,
          "the three called back in their order, the middle cancelled between two successes");

    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    RdcuCoreEhci.CtlClose(Ctl);
    UsbClosePipe(&pb);
    d->InUse = 0;
    RdcuCoreEhci.CtlRelease(Ctl);
    RdcuCoreEhci.CtlDestroy(Ctl);
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "every block back");
    NoViolation();
}


#define RdcuCtlStop(c, g) RdcuCoreEhci.CtlStop((c), (g))
#define RdcuCtlClose(c) RdcuCoreEhci.CtlClose(c)
#define RdcuCtlRelease(c) RdcuCoreEhci.CtlRelease(c)
#define RdcuCtlDestroy(c) RdcuCoreEhci.CtlDestroy(c)
#define RdcuCtlBiosRecord(c, o) RdcuCoreEhci.CtlBiosRecord((c), (o))
#define RdcuCtlBiosReturn(c, o) RdcuCoreEhci.CtlBiosReturn((c), (o))
#define R73OfferCheck(out) ((out).Offered == 1)
#define R73_BAD_COUNT 12
#define R73Fresh() Fresh("record 0073: firmware record", 0x8086, 0x1234)
#define R73Start() StartIt()
#define R73Accesses() RegAll
static void R73NewModel(void) { E = (EHC *)Hc->Priv; }
static void R73PciWrite(RDCU_HOST *host, RDCU_U32 off, RDCU_U32 len)
{
    (void)len;
    if (off == 0x6B && (host->Pci[off] & 1)) {
        host->Pci[0x6A] = 0; /* firmware services ownership SMI */
    }
}
static void R73Firmware(int smi)
{
    Hccp = 0x6800;
    Host.Pci[0x68] = 1;
    Host.Pci[0x6A] = 1;
    FhPciWriteHook = R73PciWrite;
    Host.Pci[0x6D] = smi ? 0x20 : 0;
}
static void R73Return(int mode, const RDCU_BIOS_RECORD *rec)
{
    RDCU_U32 outcome;
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK &&
          outcome == ((mode & 1) ? RDCU_BIOS_NOTIFIED : RDCU_BIOS_SILENT),
          "0073: hand-back follows the live firmware SMI enable");
    CHECK((Host.Pci[4] & 6UL) == ((mode == 0 ? 7UL : rec->PciCmd) & 6) &&
          (Host.Pci[0x6B] & 1) == 0, "0073: PCI Command restored and OS Owned cleared");
}
#include "firmware_record_cases.h"

static RDCU_U32 PciFaultOffset;
static int PciShort;
static int PciUncounted;
static int PciDrop;
static int PciApplyOnError;
static RDCU_U32 PciFailReadback;
static ULONG PciReadsHigh;      /* the core's reads at 40h or above */
static int PciFailAfterWrite;
static RDCU_STATUS PciWriteError = RDCU_E_IO;
static int PciRelatchStatus;
static int PciWrites;
static int PciBlockOnTimeout;
static int PciWritePending;

static RDCU_STATUS TPciRead(RDCU_HOST *HostArg, RDCU_U32 Offset, void *Buffer,
                            RDCU_U32 Length, RDCU_U32 *Moved)
{
    if (Offset + Length > 0x40) {
        PciReadsHigh++;
    }
    if (PciFailReadback && Offset == PciFailReadback) {
        PciFailReadback = 0;
        *Moved = 0;
        return RDCU_E_IO;
    }
    return RdcuSvcPciRead(HostArg, Offset, Buffer, Length, Moved);
}

static RDCU_STATUS TPciWrite(RDCU_HOST *HostArg, RDCU_U32 Offset, const void *Buffer,
                             RDCU_U32 Length, RDCU_U32 *Moved)
{
    PciWrites++;
    if (Offset == 4 && (HostArg->Pci[4] & 4) &&
        !(*(const UCHAR *)Buffer & 4) && (Cmd & (CMD_RS | CMD_PSE | CMD_ASE)))
        BmeClearedWhileRunning++;
    if (WatchStartCancel && HostArg->Cancel != RDCU_CANCEL_NONE &&
        (Offset != 4 || (*(const UCHAR *)Buffer & 4))) {
        StartCancelWrites++;
    }
    if (PciWritePending) {
        *Moved = 0;
        return RDCU_E_BUSY;
    }
    if (Offset != PciFaultOffset) {
        return RdcuSvcPciWrite(HostArg, Offset, Buffer, Length, Moved);
    }
    *Moved = 0;
    if (PciUncounted) {
        if (!PciDrop) {
            (void)RdcuSvcPciWrite(HostArg, Offset, Buffer, Length, Moved);
            if (Offset == 0x6C) {
                HostArg->Pci[0x6F] &= 0x1F; /* the model clears W1C status */
                if (PciRelatchStatus) {
                    HostArg->Pci[0x6F] |= 0x40; /* Command write status latches again */
                }
            }
            *Moved = 0;
        }
        if (PciFailAfterWrite) {
            PciFailReadback = Offset;
        }
        return RDCU_E_PCI_UNCOUNTED;
    }
    if (PciApplyOnError) {
        (void)RdcuSvcPciWrite(HostArg, Offset, Buffer, Length, Moved);
        *Moved = 0;
    }
    if (!PciShort) {
        if (PciBlockOnTimeout && PciWriteError == RDCU_E_TIMEOUT) {
            PciWritePending = 1;
        }
        return PciWriteError;
    }
    if (Length > 1) {
        (void)RdcuSvcPciWrite(HostArg, Offset, Buffer, Length - 1, Moved);
    }
    return RDCU_OK; /* the contract adapter must catch the short count */
}

static void CasePciWriteResults(void)
{
    unsigned int i, mode;
    ULONG logLevel = UsbDebugLevel;
    static const struct {
        RDCU_U32 Vendor, Device, Offset;
        UCHAR Before, After;
    } cases[] = {
        { 0x1002, 0x4386, 0x53, 0x40, 0x48 },
        { 0x1106, 0x3104, 0x4B, 0x03, 0x23 },
        { 0x8086, 0x1234, 4, 0x03, 0x07 },
        { 0x8086, 0x1234, 4, 0x07, 0x03 }
    };

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        for (mode = 0; mode < 5; mode++) {
            RDCU_U32 off = cases[i].Offset;
            int writes = PciWrites;
            int failed = mode >= 2;

            Fresh("chip fixes and bus-master write results", cases[i].Vendor, cases[i].Device);
            Hc->VendorId = (RDCU_U16)cases[i].Vendor;
            Hc->DeviceId = (RDCU_U16)cases[i].Device;
            Host.Pci[8] = 0x60;
            Host.Pci[off] = cases[i].Before;
            PciFaultOffset = mode != 0 ? off : 0;
            PciUncounted = mode == 1 || mode == 2 || mode == 4;
            PciDrop = mode == 2;
            PciFailAfterWrite = mode == 4;
            UsbDebugLevel = LOG_INFO;
            FhLogLast[0] = 0;
            if (off != 4) {
                EhciChipFixes(Hc);
                CHECK(strstr(FhLogLast, failed ? "write failed" : "set (was") != NULL,
                      "the quirk log matches the verified write result");
            } else {
                EhciBusMaster(Hc, (BOOLEAN)(i == 2));
                CHECK(failed ? strstr(FhLogLast, "write failed") != NULL : FhLogLast[0] == 0,
                      "bus mastering logs only a failed or unverified write");
            }
            CHECK(PciWrites == writes + 1, "one write to the configuration register");
            CHECK(Host.Pci[off] == ((mode == 2 || mode == 3) ? cases[i].Before : cases[i].After),
                  "the chip bit or BME follows the applied write");
            PciFaultOffset = 0;
            PciUncounted = PciDrop = PciFailAfterWrite = 0;
            EndIt();
            NoViolation();
        }
    }

    Fresh("failed hand-back reset with an unconfirmed bus-master clear", 0x8086, 0x1234);
    R73Firmware(1);
    CHECK(StartIt() == RDCU_OK && StopIt(RDCU_FALSE) == RDCU_TRUE, "acquired and stopped");
    RdcuCtlClose(Ctl);
    RdcuCtlRelease(Ctl);
    Sts &= ~STS_HALTED;
    PciFaultOffset = 4;
    PciUncounted = PciDrop = 1;
    Host.Pci[4] = 7;
    CHECK(EhciBiosReturn(Hc) == USB_ERR_TIMEOUT && Hc->Bios.Outcome == USB_BIOS_RESET_FAILED,
          "a running controller still refuses hand-back");
    CHECK(Host.Pci[4] == 7 && strstr(FhLogLast, "bus-master disable failed") != NULL,
          "the unconfirmed emergency BME clear is logged");
    PciFaultOffset = 0;
    PciUncounted = PciDrop = 0;
    RdcuCtlDestroy(Ctl);
    UsbDebugLevel = logLevel;
    NoViolation();
}

static void CaseOwnershipWriteFailures(void)
{
    static const RDCU_U32 takeover[] = { 0x6B, 0x6A, 0x6C };
    static const RDCU_U32 handback[] = { 4, 0x6B };
    RDCU_BIOS_RECORD record;
    RDCU_U32 outcome;
    unsigned int i;

    for (PciShort = 0; PciShort <= 1; PciShort++) {
        for (i = 0; i < sizeof(takeover) / sizeof(takeover[0]); i++) {
            Fresh("failed takeover write", 0x8086, 0x1234);
            R73Firmware(1);
            if (takeover[i] == 0x6A) {
                FhPciWriteHook = NULL; /* BIOS stays owned until forced */
            }
            PciFaultOffset = takeover[i];
            CHECK(StartIt() == RDCU_E_IO, "the start reports a PCI write error");
            CHECK(Hc->Bios.Acquired == 0 && Hc->Bios.Owed == 1,
                  "unclaimed; an attempted OS Owned write is owed");
            CHECK(Host.Pci[0x6B] == (i != 0) && CmdWrites == 0 && CfgFlagWrites == 0,
                  "no operational command or routing write before takeover");
            CHECK(RdcuCtlBiosRecord(Ctl, &record) == RDCU_OK && record.Owed == 1,
                  "the exported record retains the obligation");
            PciFaultOffset = 0;
            EndIt();
            NoViolation();
        }

        for (i = 0; i < sizeof(handback) / sizeof(handback[0]); i++) {
            Fresh("failed hand-back write", 0x8086, 0x1234);
            R73Firmware(1);
            CHECK(StartIt() == RDCU_OK && Hc->Bios.Acquired == 1 && Hc->Bios.Owed == 1,
                  "ownership acquired");
            CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
            RdcuCtlClose(Ctl);
            RdcuCtlRelease(Ctl);
            Hc->Bios.CmdValid = 1;
            Hc->Bios.PciCmd = 7;
            Host.Pci[4] = 2; /* require a Command write before relinquishing */
            PciFaultOffset = handback[i];
            CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_E_REFUSED &&
                  outcome == RDCU_BIOS_REFUSED, "failed write cannot report firmware notification");
            CHECK(Hc->Bios.Owed == 1 && Hc->Bios.Returned == 0 && Host.Pci[0x6B] == 1,
                  "failed write retains the obligation and OS Owned");
            CHECK(RdcuCtlBiosRecord(Ctl, &record) == RDCU_OK && record.Owed == 1,
                  "the exported record still carries the obligation");
            PciFaultOffset = 0;
            CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK &&
                  outcome == RDCU_BIOS_NOTIFIED, "a successful retry notifies the firmware");
            CHECK(Hc->Bios.Owed == 0 && Hc->Bios.Returned == 1 && Host.Pci[0x6B] == 0,
                  "successful retry clears the obligation and OS Owned");
            RdcuCtlDestroy(Ctl);
            NoViolation();
        }
    }
    PciShort = 0;
}

static void CaseNeverAcquired(void)
{
    static const RDCU_STATUS failures[] = {
        RDCU_E_IO, RDCU_E_PCI_UNCOUNTED, RDCU_E_BUSY, RDCU_E_TIMEOUT
    };
    RDCU_U32 outcome;
    unsigned int i;
    int scenario;
    int writes;
    int accesses;
    int pending;

    for (i = 0; i < sizeof(failures) / sizeof(failures[0]); i++) {
        pending = failures[i] == RDCU_E_TIMEOUT;
        for (scenario = 0; scenario < 3; scenario++) {
            Fresh("hand-back after failed OS Owned assertion", 0x8086, 0x1234);
            R73Firmware(1);
            Host.Pci[4] = 7;
            PciFaultOffset = 0x6B;
            PciWriteError = failures[i];
            PciUncounted = PciDrop = failures[i] == RDCU_E_PCI_UNCOUNTED;
            CHECK(StartIt() == RDCU_E_IO && Hc->Bios.Owed && Host.Pci[0x6B] == 0,
                  "failed assertion leaves OS Owned clear and records Owed");
            RdcuCtlClose(Ctl);
            RdcuCtlRelease(Ctl);
            if (scenario == 1) {
                /* Firmware can start its schedule after the release's halt read. */
                Sts = 0;
                Cmd = CMD_RS;
            }
            CfgFlag = 1;
            writes = PciWrites;
            accesses = RegAll;
            CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == (pending ? RDCU_E_REFUSED : RDCU_OK) &&
                  outcome == (pending ? RDCU_BIOS_REFUSED : RDCU_BIOS_NOT_ACQUIRED),
                  "a clear semaphore only leaves a pending assertion owed");
            CHECK(Hc->Bios.Owed == pending && !Hc->Bios.Returned,
                  "only an outstanding assertion can still require hand-back");
            CHECK(RegAll == accesses + 1 && CmdWrites == 0 && CfgFlag == 1 && CfgFlagWrites == 0,
                  "only HCCPARAMS is read; USBCMD and CONFIGFLAG remain untouched");
            CHECK(PciWrites == writes && Host.Pci[4] == 7 && Host.Pci[0x6A] == 1,
                  "BME and firmware ownership are left alone");
            PciFaultOffset = 0;
            PciWriteError = RDCU_E_IO;
            PciUncounted = PciDrop = 0;
            if (pending) {
                Host.Pci[0x6B] = 1; /* the outstanding assertion arrives */
                Host.Pci[0x6A] = (UCHAR)(scenario != 0);
                accesses = RegAll;
                CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK && outcome == RDCU_BIOS_NOTIFIED &&
                      !Hc->Bios.Owed && Hc->Bios.Returned && Host.Pci[0x6B] == 0,
                      "a late assertion is relinquished even if firmware still owns EHCI");
                CHECK(RegAll == accesses + 1 && CmdWrites == 0 && CfgFlag == 1 && CfgFlagWrites == 0,
                      "late assertion reads only HCCPARAMS and leaves operational registers alone");
                CHECK(PciWrites == writes + 1 && Host.Pci[4] == 7 &&
                      Host.Pci[0x6A] == (UCHAR)(scenario != 0),
                      "late hand-back writes only OS Owned and leaves BME and BIOS Owned alone");
            }
            RdcuCtlDestroy(Ctl);
            NoViolation();
        }
    }
}

typedef enum {
    CHIP_FIX_FIRST_START,
    CHIP_FIX_FIRMWARE_RECLAIM,
    CHIP_FIX_OS_STILL_OWNS
} CHIP_FIX_SCENARIO;

static void CaseBusyAfterChipFix(CHIP_FIX_SCENARIO Scenario)
{
    RDCU_U32 outcome;
    int writes;
    int accesses;
    int resets;
    static const char * const names[] = {
        "OS Owned blocked by a timed-out chip fix",
        "OS Owned blocked after firmware reclaim",
        "OS Owned blocked while the OS still owns EHCI"
    };

    Fresh(names[Scenario], 0x1106, 0x3104);
    R73Firmware(1);
    Hc->VendorId = 0x1106;
    Hc->DeviceId = 0x3104;
    Host.Pci[8] = 0x60;
    if (Scenario != CHIP_FIX_FIRST_START) {
        CHECK(StartIt() == RDCU_OK && E->OsOwnedSeen && Host.Pci[0x6B] == 1,
              "the first takeover established OS Owned");
        CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the first run stopped");
        RdcuCtlClose(Ctl);
        RdcuCtlRelease(Ctl);
        if (Scenario == CHIP_FIX_FIRMWARE_RECLAIM) {
            /* Model firmware reclaim across sleep before the fresh start. */
            Host.Pci[0x6A] = 1;
            Host.Pci[0x6B] = 0;
        }
    }
    Host.Pci[0x4B] = 0x03;
    Host.Pci[4] = 7;
    PciFaultOffset = 0x4B;
    PciWriteError = RDCU_E_TIMEOUT;
    PciBlockOnTimeout = 1;
    writes = PciWrites;
    CHECK(StartIt() == RDCU_E_IO && PciWritePending && PciWrites == writes + 2 &&
          Host.Pci[0x4B] == 0x03 && Host.Pci[0x6B] == (Scenario == CHIP_FIX_OS_STILL_OWNS),
          "the VIA write times out and the OS Owned write is blocked");
    if (Scenario == CHIP_FIX_OS_STILL_OWNS) {
        CHECK(E->OsOwnedSeen && !E->OsOwnedPending,
              "BUSY preserves confirmed ownership when OS Owned stays set");
    }
    RdcuCtlClose(Ctl);
    RdcuCtlRelease(Ctl);

    if (Scenario == CHIP_FIX_OS_STILL_OWNS) {
        CfgFlag = 1;
        resets = ResetWrites;
        CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_E_REFUSED && outcome == RDCU_BIOS_REFUSED &&
              Hc->Bios.Owed && !Hc->Bios.Returned && Host.Pci[0x6B] == 1,
              "the pending chip fix blocks hand-back and leaves it owed");
        CHECK(ResetWrites == resets + 1 && CfgFlag == 0 && Host.Pci[4] == 7,
              "hand-back resets EHCI and drops CONFIGFLAG before the blocked Command restore");

        PciWritePending = 0;
        resets = ResetWrites;
        writes = PciWrites;
        CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK && outcome == RDCU_BIOS_NOTIFIED &&
              !Hc->Bios.Owed && Hc->Bios.Returned && Host.Pci[0x6B] == 0,
              "the retry returns confirmed ownership to firmware");
        CHECK(ResetWrites == resets + 1 && CfgFlag == 0,
              "the retry issues HCRESET and leaves CONFIGFLAG clear");
        CHECK(PciWrites == writes + 2 && Host.Pci[4] == 6 && Host.Pci[0x6A] == 0,
              "the retry restores PCI Command and clears only OS Owned");
    } else {
        accesses = RegAll;
        CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK && outcome == RDCU_BIOS_NOT_ACQUIRED &&
              !Hc->Bios.Owed && !Hc->Bios.Returned,
              "a blocked assertion with OS Owned clear reports no acquisition");
        CHECK(RegAll == accesses + 1, "hand-back reads only HCCPARAMS");
        CHECK(PciWrites == writes + 2 && Host.Pci[4] == 7 && Host.Pci[0x6A] == 1 &&
              Host.Pci[0x6B] == 0, "hand-back leaves BME and firmware ownership alone");
    }
    PciFaultOffset = 0;
    PciWriteError = RDCU_E_IO;
    PciBlockOnTimeout = PciWritePending = 0;
    RdcuCtlDestroy(Ctl);
    NoViolation();
}

static void CaseOwnershipUncounted(void)
{
    RDCU_U32 outcome;
    unsigned int i;
    static const RDCU_U32 offsets[] = { 0x6B, 0x6C };

    PciUncounted = 1;
    for (i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
        for (PciDrop = 0; PciDrop <= 1; PciDrop++) {
            Fresh("uncounted takeover write", 0x8086, 0x1234);
            R73Firmware(1);
            Host.Pci[0x6C] = 1;
            Host.Pci[0x6F] = 0x20;
            PciFaultOffset = offsets[i];
            CHECK(StartIt() == (PciDrop ? RDCU_E_IO : RDCU_OK),
                  "read back the byte semaphore or the dword SMI register");
            CHECK(Hc->Bios.Acquired == !PciDrop && Hc->Bios.Owed == 1,
                  "claim only the verified takeover, retain any obligation");
            if (!PciDrop) {
                CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
            }
            EndIt();
            NoViolation();
        }
    }
    Fresh("uncounted SMI write with relatched R/WC status", 0x8086, 0x1234);
    R73Firmware(1);
    Host.Pci[0x6C] = 1;
    PciFaultOffset = 0x6C;
    PciDrop = 0;
    PciRelatchStatus = 1;
    CHECK(StartIt() == RDCU_OK && Hc->Bios.Acquired && Host.Pci[0x6C] == 0 && Host.Pci[0x6F] == 0x40,
          "readback checks the SMI enables even when a status bit latches again");
    PciRelatchStatus = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    EndIt();
    NoViolation();

    Fresh("uncounted hand-back write", 0x8086, 0x1234);
    R73Firmware(1);
    PciFaultOffset = 0;
    CHECK(StartIt() == RDCU_OK, "acquired");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "the stop proven");
    RdcuCtlClose(Ctl);
    RdcuCtlRelease(Ctl);
    PciFaultOffset = 0x6B;
    PciDrop = 1;
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_E_REFUSED &&
          outcome == RDCU_BIOS_REFUSED && Hc->Bios.Owed == 1,
          "an uncounted write that did not clear OS Owned remains owed");
    PciDrop = 0;
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK &&
          outcome == RDCU_BIOS_NOTIFIED && Hc->Bios.Owed == 0,
          "an uncounted retry that clears OS Owned completes hand-back");
    RdcuCtlDestroy(Ctl);
    PciFaultOffset = 0;
    PciUncounted = 0;
    NoViolation();
}

static void CheckRelinquishOnly(void)
{
    RDCU_U32 outcome;
    int accesses = RegAll;
    int cmdWrites = CmdWrites;
    int cfgWrites = CfgFlagWrites;
    ULONG cfgFlag = CfgFlag;
    UCHAR pciCommand = Host.Pci[4];
    UCHAR biosOwned = Host.Pci[0x6A];
    int writes = PciWrites;

    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK && outcome == RDCU_BIOS_NOTIFIED &&
          !Hc->Bios.Owed && Hc->Bios.Returned && Host.Pci[0x6B] == 0,
          "hand-back relinquishes the OS Owned semaphore");
    CHECK(!E->OsOwnedSeen && !E->OsOwnedPending,
          "relinquish clears the seen and pending ownership flags");
    CHECK(RegAll == accesses + 1 && CmdWrites == cmdWrites &&
          CfgFlag == cfgFlag && CfgFlagWrites == cfgWrites,
          "relinquish reads only HCCPARAMS and leaves operational registers alone");
    CHECK(PciWrites == writes + 1 && Host.Pci[4] == pciCommand && Host.Pci[0x6A] == biosOwned,
          "relinquish writes only OS Owned and preserves PCI Command and BIOS Owned");
}

static void CasePendingAfterAcquired(void)
{
    Fresh("late OS Owned retry after a proven takeover", 0x8086, 0x1234);
    R73Firmware(1);
    CHECK(StartIt() == RDCU_OK && StopIt(RDCU_FALSE) == RDCU_TRUE, "acquired and stopped");
    RdcuCtlClose(Ctl);
    RdcuCtlRelease(Ctl);

    /* Firmware took ownership again before the next start. */
    Host.Pci[0x6A] = 1;
    Host.Pci[0x6B] = 0;
    PciFaultOffset = 0x6B;
    PciWriteError = RDCU_E_TIMEOUT;
    CHECK(StartIt() == RDCU_E_IO && Host.Pci[0x6B] == 0,
          "the second assertion times out before setting OS Owned");
    RdcuCtlClose(Ctl);
    RdcuCtlRelease(Ctl);
    PciFaultOffset = 0;
    PciWriteError = RDCU_E_IO;
    Host.Pci[0x6B] = 1; /* the outstanding assertion arrives */
    Host.Pci[0x6A] = 0; /* firmware releases ownership in response */
    CHECK(E->OsOwnedSeen && E->OsOwnedPending,
          "the pending retry coexists with evidence of the first assertion");
    CheckRelinquishOnly();
    RdcuCtlDestroy(Ctl);
    NoViolation();
}

static void CaseBusyAfterPendingAssertion(void)
{
    RDCU_U32 outcome;
    int writes;

    Fresh("OS Owned retry blocked by an earlier assertion", 0x8086, 0x1234);
    R73Firmware(1);
    PciFaultOffset = 0x6B;
    PciWriteError = RDCU_E_TIMEOUT;
    PciBlockOnTimeout = 1;
    CHECK(StartIt() == RDCU_E_IO && PciWritePending && Host.Pci[0x6B] == 0,
          "the first assertion times out and remains outstanding");
    RdcuCtlClose(Ctl);
    RdcuCtlRelease(Ctl);

    PciFaultOffset = 0;
    PciWriteError = RDCU_E_IO;
    writes = PciWrites;
    CHECK(StartIt() == RDCU_E_IO && PciWritePending && PciWrites == writes + 1 &&
          Host.Pci[0x6B] == 0, "the outstanding assertion blocks the second write");
    RdcuCtlClose(Ctl);
    RdcuCtlRelease(Ctl);
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_E_REFUSED && outcome == RDCU_BIOS_REFUSED &&
          Hc->Bios.Owed && !Hc->Bios.Returned,
          "BUSY preserves the obligation to return the earlier assertion");
    CHECK(PciWrites == writes + 1, "hand-back makes no write while OS Owned reads clear");

    PciBlockOnTimeout = PciWritePending = 0;
    Host.Pci[0x6B] = 1; /* the outstanding assertion arrives */
    Host.Pci[0x6A] = 0;
    CheckRelinquishOnly();
    RdcuCtlDestroy(Ctl);
    NoViolation();
}

static void CaseOwnershipEdges(void)
{
    RDCU_U32 outcome;
    int accesses;
    int mode;

    Fresh("forced BIOS Owned clear remains best effort", 0x8086, 0x1234);
    R73Firmware(1);
    FhPciWriteHook = NULL;
    PciFaultOffset = 0x6A;
    PciUncounted = PciDrop = 1;
    CHECK(StartIt() == RDCU_OK && (Host.Pci[0x6A] & 1) && Hc->Bios.Acquired,
          "an unconfirmed BIOS semaphore clear permits takeover");
    PciFaultOffset = 0;
    PciUncounted = PciDrop = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "halt proven");
    RdcuCtlClose(Ctl);
    RdcuCtlRelease(Ctl);
    CHECK(E->OsOwnedSeen && !E->OsOwnedPending && Host.Pci[0x6A] == 1 && Host.Pci[0x6B] == 1,
          "BIOS Owned still reads set after a confirmed OS Owned assertion");
    CheckRelinquishOnly();
    RdcuCtlDestroy(Ctl);
    NoViolation();

    Fresh("OS Owned write took effect despite the error", 0x8086, 0x1234);
    R73Firmware(1);
    PciFaultOffset = 0x6B;
    PciApplyOnError = 1;
    CHECK(StartIt() == RDCU_E_IO && Host.Pci[0x6B] == 1 &&
          Hc->Bios.Owed && !Hc->Bios.Acquired, "an ambiguous acquisition is owed");
    PciFaultOffset = 0;
    PciApplyOnError = 0;
    RdcuCtlClose(Ctl);
    RdcuCtlRelease(Ctl);
    CHECK(!E->OsOwnedSeen && !E->OsOwnedPending && Host.Pci[0x6A] == 0,
          "only the lack of a confirmed assertion requires relinquish-only hand-back");
    CheckRelinquishOnly();
    RdcuCtlDestroy(Ctl);
    NoViolation();

    for (mode = 0; mode < 2; mode++) {
        Fresh("hand-back with OS Owned already clear", 0x8086, 0x1234);
        R73Firmware(1);
        CHECK(StartIt() == RDCU_OK && StopIt(RDCU_FALSE) == RDCU_TRUE, "acquired and halted");
        RdcuCtlClose(Ctl);
        RdcuCtlRelease(Ctl);
        if (mode == 0) {
            Host.Pci[0x6B] = 0;
        } else {
            PciFaultOffset = 0x6B;
            PciUncounted = 1;
            PciFailReadback = 0x6B;
            CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_E_REFUSED &&
                  outcome == RDCU_BIOS_REFUSED && Host.Pci[0x6B] == 0 && Hc->Bios.Owed,
                  "write took effect but the readback failed");
            PciFaultOffset = 0;
            PciUncounted = 0;
        }
        CHECK((Host.Pci[0x6D] & 0x20) && RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK &&
              outcome == RDCU_BIOS_SILENT && !Hc->Bios.Owed,
              "a clear semaphore does not prove an SMI on this attempt");
        RdcuCtlDestroy(Ctl);
        NoViolation();
    }

    Fresh("resume takeover failure leaves operational registers alone", 0x8086, 0x1234);
    R73Firmware(1);
    CHECK(StartIt() == RDCU_OK && RdcuCoreEhci.CtlSuspend(Ctl) == RDCU_OK, "started and suspended");
    Cmd |= CMD_RS; /* firmware restarted it while asleep */
    accesses = RegAll;
    PciFaultOffset = 0x6B;
    CHECK(RdcuCoreEhci.CtlResume(Ctl) == RDCU_E_FAILED && !Hc->Bios.Acquired &&
          Hc->Bios.Owed && !Hc->Running && Hc->DmaKept,
          "failed resume retires the run and retains DMA");
    CHECK(RegAll == accesses, "failed resume leaves every MMIO register untouched");
    PciFaultOffset = 0;
    EndIt();
    NoViolation();
}

static void CaseLargeConfig(void)
{
    static const UCHAR header[] = { 9, 2, 255, 255, 0, 1, 0, 128, 50 };
    USB_DEV *d;
    RDCU_U32 nb = 0;

    Fresh("large configuration through EHCI's asynchronous schedule", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    memcpy(ConfigReply, header, sizeof(header));
    ConfigReply[sizeof(ConfigReply) - 1] = 0xA5;
    Portsc[1] = PORT_CCS | PORT_CSC | PORT_PP;
    ServeConfig = DeferOn = 1;
    ConfigQtds = 0;
    (void)RdcuCoreEhci.CtlWork(Ctl, &nb);
    ServeConfig = 0;
    d = Hc->RootDev[1];
    CHECK(ConfigQtds == 4 && d != NULL && d->Ready && d->ConfigLen == sizeof(ConfigReply) &&
          memcmp(d->Config, ConfigReply, sizeof(ConfigReply)) == 0 && d->CtlBounce == NULL,
          "four data qTDs, complete cache and retired bounce");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "halt proven");
    EndIt();
    CHECK(FhMemLive == 0 && FhDmaLive == 0, "all blocks freed");
    NoViolation();
}

static void CaseConfigDmaKept(int halt)
{
    USB_DEV *d;
    UCHAR *kept;
    ULONG got;
    int live;

    Fresh("EHCI timeout with an unanswered doorbell on a bounced read", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "started");
    d = MkCtlDev();
    Hc->RootDev[1] = d;
    CHECK(d->Ep0.Opened, "opened EP0");
    DeferOn = DoorbellDead = 1;
    live = FhDmaLive;
    CHECK(UsbControl(d, USB_RT_IN, USB_REQ_GET_DESCRIPTOR, USB_DT_CONFIG << 8, 0,
                     8192, ConfigReply, 3, &got) == USB_ERR_TIMEOUT && got == 0,
          "timeout reports no data");
    kept = d->CtlBounce;
    CHECK(kept != NULL && d->CtlBounceLen == 8192 && d->Ep0.HcPriv == NULL &&
          E->Kept != NULL && FhDmaLive == live + 1,
          "unanswered doorbell keeps the QH and its bounce");
    HaltNever = !halt;
    CHECK(StopIt(RDCU_FALSE) == (RDCU_BOOL)halt, "stop result matches hardware proof");
    if (halt) {
        CHECK(d->CtlBounce == NULL && d->CtlBounceLen == 0, "proven stop frees the bounce before release");
    } else {
        CHECK(Hc->DmaKept && d->CtlBounce == kept, "unproven stop keeps the bounce");
    }
    RdcuCoreEhci.CtlClose(Ctl);
    RdcuCoreEhci.CtlRelease(Ctl);
    if (halt) {
        CHECK(FhDmaLive == 0, "release frees remaining DMA exactly once");
    } else {
        CHECK(d->CtlBounce == kept, "release respects DMA keep");
    }
    RdcuCoreEhci.CtlDestroy(Ctl);
    Ctl = NULL;
    Hc = NULL;
    E = NULL;
    NoViolation();
}

/* The model injects the host halt's first store during the excluded
   restore. The halt can set this word without the controller lock. */
static void FailAfterIrqRestore(void)
{
    (void)RdcuSvcAtomicXchg(&E->HostHalt, 1);
}

/* Test driver in work context. */
static void CaseIrqQuiesce(void)
{
    int access;
    unsigned pci;

    Fresh("0109 EHCI live stop", 0x8086, 0x293A);
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(StartIt() == RDCU_OK && Intr == STS_INTR, "started on the line");
    IrqMaskAt = HaltAt = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stop proven");
    CHECK(IrqMaskAt > 0 && HaltAt > IrqMaskAt && Intr == 0 && !Hc->Irq.Armed,
          "USBINTR cleared inside IRQ sync before halt");
    EndIt();
    NoViolation();

    Fresh("0109 EHCI failed resume after USBINTR restore", 0x8086, 0x293A);
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(StartIt() == RDCU_OK && RdcuCoreEhci.CtlSuspend(Ctl) == RDCU_OK, "started and suspended");
    access = RegAll;
    CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_BUSY && RegAll == access,
          "kept suspend refuses a mask with no register access");
    OnIrqRestore = FailAfterIrqRestore;
    RestoreAt = IrqMaskAt = 0;
    CHECK(RdcuCoreEhci.CtlResume(Ctl) == RDCU_E_FAILED, "resume refused after restore");
    OnIrqRestore = NULL;
    CHECK(RestoreAt > 0 && IrqMaskAt > RestoreAt && Intr == 0 && !Hc->Irq.Armed,
          "the failed resume's stop masked USBINTR inside IRQ sync");
    access = RegAll;
    pci = Host.PciWrites;
    CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && RegAll == access &&
          Host.PciWrites == pci, "NONE accepts the stopped controller without touching it");
    EndIt();
    NoViolation();

    Fresh("0109 EHCI stop before start", 0x8086, 0x293A);
    access = RegAll;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE && RegAll == access, "unmapped registers untouched");
    EndIt();
    NoViolation();
}


/* Test driver in work context, with explicit interrupt and deferred calls. */
static void CaseIrqFailurePaths(void)
{
    int stopOnly;
    unsigned sync;

    for (stopOnly = 0; stopOnly < 2; stopOnly++) {
        Fresh(stopOnly ? "0109 EHCI poll failure then stop alone" : "0109 EHCI poll failure then NONE", 0x8086, 0x293A);
        Start.IrqMode = RDCU_IRQ_LINE;
        CHECK(StartIt() == RDCU_OK, "started on the line");
        IrqMaskStuck = 1;   /* the model drops masks outside interrupt exclusion */
        Sts |= STS_HSE;
        FhSetContext(FH_CTX_INTERRUPT);
        CHECK(RdcuCoreEhci.CtlInterrupt(Ctl) == RDCU_TRUE, "HSE delivered");
        FhSetContext(FH_CTX_DEFERRED);
        RdcuCoreEhci.CtlDeferred(Ctl);
        CHECK(Hc->Failed && Intr == STS_INTR && (Sts & STS_HALTED), "HSE poll halted with the enable still present");
        FhSetContext(FH_CTX_WORK);
        if (!stopOnly) {
            CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && IrqBeforeMask == STS_INTR &&
                  Intr == 0 && IrqReadback == 1 && !Hc->Irq.Armed, "NONE verified the failed controller's mask");
        }
        CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE && Intr == 0 && !Hc->Irq.Armed &&
              IrqReadback == (stopOnly ? 1 : 2) && (!stopOnly || IrqBeforeMask == STS_INTR),
              "stop verified the failed controller's mask");
        EndIt();
        NoViolation();
    }

    Fresh("0109 EHCI stop with Running already clear", 0x8086, 0x293A);
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(StartIt() == RDCU_OK && RdcuCoreEhci.CtlHalt(Ctl) == RDCU_TRUE && Intr == STS_INTR,
          "halt leaves the interrupt enable outstanding");
    Hc->Running = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE && Intr == 0 && !Hc->Irq.Armed &&
          IrqBeforeMask == STS_INTR && IrqReadback == 1, "stop masks even with Running clear on entry");
    EndIt();
    NoViolation();

    Fresh("0109 EHCI host system error during a line suspend", 0x8086, 0x293A);
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(StartIt() == RDCU_OK && Intr == STS_INTR, "started on the line");
    Sts |= STS_HSE;
    CHECK(RdcuCoreEhci.CtlSuspend(Ctl) == RDCU_E_FAILED && Hc->Failed && !Hc->Running &&
          !Hc->DmaKept && Intr == 0 && IrqReadback == 2 && !Hc->Irq.Armed,
          "suspend and its failure stop each verify the mask without host NONE");
    CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && IrqReadback == 2,
          "NONE accepts the controller after the suspend failure's stop");
    EndIt();
    NoViolation();

    Fresh("0109 EHCI start retries an unreadable unwind", 0x8086, 0x293A);
    Start.IrqMode = RDCU_IRQ_LINE;
    IrqStatusMiss = 2;
    CHECK(StartIt() == RDCU_E_IO && IrqStatusMiss == 0 && IrqReadback == 1 &&
          !Hc->Irq.Armed && !Hc->DmaKept, "failed ON and first OFF precede a verified direct-stop mask");
    sync = Host.IrqSyncCalls;
    Host.StopStep = 4;
    EndIt();
    CHECK(Host.IrqSyncCalls == sync, "failed-start disconnect and release need no further IRQ sync");
    NoViolation();
}

/* Test driver in work context except for interrupt acknowledgement. */
static void CaseIrqUnverifiedMask(void)
{
    int stopFirst, readFault;

    for (stopFirst = 0; stopFirst < 2; stopFirst++) {
        Fresh(stopFirst ? "0109 EHCI transient OFF at stop" : "0109 EHCI transient OFF at NONE", 0x8086, 0x293A);
        Start.IrqMode = RDCU_IRQ_LINE;
        CHECK(StartIt() == RDCU_OK, "started on the line");
        IrqStatusMiss = 1;
        if (stopFirst) {
            CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE && !Hc->Running, "next access proved the halt");
        } else {
            CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED, "transient status is an unproven mask");
        }
        CHECK(IrqStatusMiss == 0 && Hc->Irq.Armed && !Hc->Removed && !Hc->DmaKept &&
              IrqMaskAt == 0 && Intr == STS_INTR, "transient OFF avoided the write and left only the mask owed");
        CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && Intr == 0 && IrqReadback == 1 &&
              !Hc->Irq.Armed, "valid subsequent OFF proves the mask");
        if (!stopFirst) {
            CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "halt proven after mask retry");
        }
        EndIt();
        NoViolation();
    }

    for (readFault = 0; readFault < 2; readFault++) {
        Fresh(readFault ? "0109 EHCI all-ones USBINTR read-back" : "0109 EHCI USBINTR mask read-back mismatch",
              0x8086, 0x293A);
        Start.IrqMode = RDCU_IRQ_LINE;
        CHECK(StartIt() == RDCU_OK, "started on the line");
        IrqMaskStuck = 2;
        IrqReadMiss = readFault;
        Sts |= STS_HSE;
        CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED &&
              Intr == STS_INTR && IrqReadback == 1 && Hc->Irq.Armed && E->IrqEnable,
              "unproven read-back in exclusion left the handler available");
        FhSetContext(FH_CTX_INTERRUPT);
        CHECK(RdcuCoreEhci.CtlInterrupt(Ctl) == RDCU_TRUE && !(Sts & STS_HSE), "unmasked HSE was acknowledged");
        FhSetContext(FH_CTX_WORK);
        IrqMaskStuck = 0;
        CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !Hc->Irq.Armed && !E->IrqEnable,
              "retry proved mask");
        Sts |= STS_HSE;
        FhSetContext(FH_CTX_INTERRUPT);
        CHECK(RdcuCoreEhci.CtlInterrupt(Ctl) == RDCU_FALSE && (Sts & STS_HSE), "only proof makes the handler decline");
        FhSetContext(FH_CTX_WORK);
        CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "halt proven");
        EndIt();
        NoViolation();
    }
}

/* Work and interrupt contexts on a shared line after a partial mask. */
static void CaseIrqPartialMask(void)
{
    Fresh("0109 EHCI partial USBINTR mask", 0x8086, 0x293A);
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(StartIt() == RDCU_OK, "started on the line");
    IrqMaskStuck = 3;
    Sts |= STS_HSE;
    CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED &&
          Intr == STS_USBINT && Hc->Irq.Armed, "partial read-back still owes a mask");
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCoreEhci.CtlInterrupt(Ctl) == RDCU_FALSE && (Sts & STS_HSE) && !E->FatalWord,
          "shared interrupt with only disabled HSE pending is declined");
    Sts |= STS_USBINT;
    CHECK(RdcuCoreEhci.CtlInterrupt(Ctl) == RDCU_TRUE && !(Sts & STS_USBINT) &&
          (Sts & STS_HSE) && !E->FatalWord, "ISR acknowledges only the enabled pending cause");
    FhSetContext(FH_CTX_WORK);
    IrqMaskStuck = 0;
    CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !Intr && !Hc->Irq.Armed,
          "retry verifies the complete mask");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "halt proven");
    EndIt();
    NoViolation();
}

/* Work context. The register window ends at release. */
static void CaseIrqReleased(void)
{
    unsigned sync;
    int access;

    Fresh("0109 EHCI NONE after release", 0x8086, 0x293A);
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(StartIt() == RDCU_OK, "started on the line");
    IrqMaskStuck = 2;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE && Hc->Irq.Armed, "halt proven with mask owed");
    Host.StopStep = 4;
    RdcuCtlClose(Ctl);
    RdcuCtlRelease(Ctl);
    CHECK(!E->Started, "register run released");
    sync = Host.IrqSyncCalls;
    access = RegAll;
    CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_BUSY && Hc->Irq.Armed &&
          Host.IrqSyncCalls == sync && RegAll == access,
          "released NONE preserves the mask debt without register access or synchronization");
    RdcuCtlDestroy(Ctl);
    NoViolation();
}

/* Interrupt entry injected when the model answers the doorbell. */
static void IrqAdvanceAnswer(void)
{
    int was = FhContext();

    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCoreEhci.CtlInterrupt(Ctl) == RDCU_TRUE && !(Sts & STS_IAA),
          "ISR consumes the enabled doorbell answer before the unlink wait reads it");
    FhSetContext(was);
}

/* Work context inside the doorbell wait, with the controller lock dropped. */
static int IrqAdvanceAfterOff(void)
{
    StallHook = NULL;
    Intr = STS_IAA;
    CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED && Hc->Irq.Armed,
          "OFF read-back exposes enabled IAA during an active unlink wait");
    Sts |= STS_IAA;
    IrqAdvanceAnswer();
    return 0;
}

/* Work and interrupt contexts. Test each additional enable in isolation. */
static void CaseIrqExtraCauses(void)
{
    static const ULONG causes[] = { STS_PCD, STS_FLR, STS_IAA };
    ULONG cause;
    unsigned i;

    Fresh("0109 EHCI partial mask with extra enables", 0x8086, 0x293A);
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(StartIt() == RDCU_OK, "started on the line");
    Sts |= STS_PCD | STS_FLR | STS_IAA;
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCoreEhci.CtlInterrupt(Ctl) == RDCU_FALSE &&
          (Sts & (STS_PCD | STS_FLR | STS_IAA)) == (STS_PCD | STS_FLR | STS_IAA),
          "normal live delivery leaves disabled PCD, FLR and IAA for their owners");
    FhSetContext(FH_CTX_WORK);
    IrqMaskStuck = 2;
    for (i = 0; i < sizeof(causes) / sizeof(causes[0]); i++) {
        cause = causes[i];
        Intr = cause;
        Sts |= STS_PCD | STS_FLR | STS_IAA;
        CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED &&
              Hc->Irq.Armed && Intr == cause, "each defined extra enable leaves the mask owed");
        FhSetContext(FH_CTX_INTERRUPT);
        CHECK(RdcuCoreEhci.CtlInterrupt(Ctl) == RDCU_TRUE &&
              (Sts & (STS_PCD | STS_FLR | STS_IAA)) == ((STS_PCD | STS_FLR | STS_IAA) & ~cause),
              "ISR acknowledges each enabled extra cause and leaves disabled causes pending");
        FhSetContext(FH_CTX_WORK);
    }
    Sts |= STS_ASS | STS_IAA;
    Arm(PT_CMD_WR, 1, IrqAdvanceAnswer);
    PtNested = 1;
    CHECK(AsyncWaitAdvance(E), "unlink wait sees the enabled IAA consumed by the ISR");
    CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_OK && Intr == STS_INTR,
          "start the next unlink wait with IAA disabled");
    DoorbellDead = 1;
    StallHook = IrqAdvanceAfterOff;
    CHECK(AsyncWaitAdvance(E) && StallHook == NULL,
          "unlink wait sees IAA consumed after a concurrent partial OFF");
    StallHook = NULL;
    Sts |= STS_IAA;
    CHECK(!AsyncWaitAdvance(E), "stale IAA cannot prove a new doorbell");
    Intr = 0x40;
    CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && !Hc->Irq.Armed && !E->IrqEnable,
          "a reserved read-back bit is outside the proof and claim masks");
    IrqMaskStuck = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "halt proven");
    EndIt();
    NoViolation();
}

/* Interrupt context inside HsIrqSync, controller lock held. */
static RDCU_U32 WatchPendingLook(void *Context)
{
    return EhciIrqStep((USB_HC *)Context, USB_IRQ_PENDING);
}

/* Work context, with an ISR at the turn where the deadline expires. */
static void CaseAdvanceDeadline(void)
{
    OS_IRQL irql;

    Fresh("0109 EHCI stale latch and deadline ISR", 0x8086, 0x293A);
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(StartIt() == RDCU_OK, "started on the line");
    Sts |= STS_IAA;
    irql = HsLock(Hc);
    CHECK(HsIrqSync(Hc, WatchPendingLook, Hc) == 0, "pending look ignores disabled IAA");
    HsUnlock(Hc, irql);
    IrqMaskStuck = 2;
    Intr = STS_IAA;
    CHECK(RdcuCoreEhci.CtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED, "IAA remains enabled");
    irql = HsLock(Hc);
    CHECK(HsIrqSync(Hc, WatchPendingLook, Hc) == 1 && (Sts & STS_IAA),
          "pending look sees enabled IAA without acknowledging it");
    HsUnlock(Hc, irql);
    Sts |= STS_ASS;
    DoorbellDead = 1;
    AdvanceDeadline = RdcuSvcClockMs() + 21;
    CHECK(AsyncWaitAdvance(E) && !AdvanceDeadline && IaadWrites == 1,
          "the final observation sees IAA consumed by the ISR at the deadline");
    Sts |= STS_IAA;
    IrqAdvanceAnswer();
    CHECK(!AsyncWaitAdvance(E) && IaadWrites == 2,
          "a stale latch alone cannot answer a new doorbell");
    IrqMaskStuck = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "halt proven");
    EndIt();
    NoViolation();
}

#define RdcuCtlWork(c, n) RdcuCoreEhci.CtlWork((c), (n))
#define RdcuCtlInterrupt(c) RdcuCoreEhci.CtlInterrupt(c)
#define RdcuCtlDeferred(c) RdcuCoreEhci.CtlDeferred(c)
#define RdcuCtlDelivery(c, m) RdcuCoreEhci.CtlDelivery((c), (m))

/* Work context, with the model's line connected before start. */
static void WatchStart(const char *Name)
{
    Fresh(Name, 0x8086, 0x293A);
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(StartIt() == RDCU_OK && Hc->Irq.Live, "started on the line");
}

/* Work context after the model's IRQ scenario. */
static void WatchFinish(void)
{
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "watch case stopped");
    EndIt();
    NoViolation();
}

/* Model injection in work or simulated interrupt context. */
static void WatchPending(void)
{
    Sts |= STS_USBINT;
}

/* Model injection in work or simulated interrupt context. */
static void WatchCause(void)
{
    WatchPending();
}

/* Work context, after a look or a deferred pass. */
static int WatchPendingSet(void)
{
    return (Sts & STS_USBINT) != 0;
}

/* Work context, after a delivery attempt. */
static int WatchMasked(void)
{
    return !Intr && !E->IrqEnable;
}

/* Work context, reads only the model's OFF trace. */
static unsigned WatchMaskWrites(void)
{
    return (unsigned)IrqMaskAt;
}

#include "irq_watch_cases.h"

USB_XFER *FhArmHub(USB_DEV *Dev, struct _HUB **Hub);

static USB_XFER_DONE ReleaseHubDone;
static USB_DEV *ReleaseHubDev;
static int ReleaseHubCompletions;

/* Work context during the release, with no lock held. */
static void CompleteReleaseHub(USB_XFER *X)
{
    CHECK(FhContext() == FH_CTX_WORK && !FhCtlHeld() && Hc->Closed &&
          Hc->HubsSpent == X->Context && ReleaseHubDev->Page != NULL &&
          X->Status == USB_ERR_ABORTED,
          "held hub completion precedes hub and device page release");
    CHECK((Host.Pci[5] & 4) != 0, "Command stays masked through the held hub completion");
    ReleaseHubCompletions++;
    ReleaseHubDone(X);
}

/* Work context, with a held hub status transfer left for release to end. */
static void TestReleaseHeldHub(void)
{
    USB_DEV *d;
    USB_XFER *x;
    struct _HUB *hub;
    EQH *q;

    Fresh("0109 release drains a held hub completion before restart", 0x8086, 0x293A);
    Start.IrqMode = RDCU_IRQ_LINE;
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Host.PciIntxReserved = RDCU_FALSE;
    CHECK(StartIt() == RDCU_OK && Hc->Irq.Live, "started on the line");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    d->Page = (UCHAR *)HsPageAlloc(Hc, USB_PAGE_SIZE, &d->PagePhys);
    CHECK(d->Page != NULL, "device page allocated");
    x = d->Page != NULL ? FhArmHub(d, &hub) : NULL;
    CHECK(x != NULL && x->Busy && x->Req == NULL, "core-owned hub status transfer active");
    if (x == NULL || !x->Busy) {
        WatchFinish();
        return;
    }
    Pfns[0] = d->PagePhys >> 12;
    x->Pfn = Pfns;
    x->PageOff = USB_DEV_SCRATCH_OFF;
    q = (EQH *)x->Pipe->HcPriv;
    (void)QhUnlink(E, q);
    QhKeep(E, q);
    CHECK(E->Held == x && E->Kept == q, "the unlink fixture holds the hub transfer");
    ReleaseHubDev = d;
    ReleaseHubCompletions = 0;
    ReleaseHubDone = x->Complete;
    x->Complete = CompleteReleaseHub;

    /* Reserve this held transfer for the backend's release-time halt proof. */
    E->Held = NULL;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "stop proved the halt");
    E->Held = x;
    HubDetach(d);
    d->InUse = 0;
    CHECK(Hc->HubsSpent == hub && Hc->DoneHead == NULL && x->Busy,
          "detached hub still owns its held transfer at release");
    RdcuCtlClose(Ctl);
    RdcuCtlRelease(Ctl);
    CHECK(ReleaseHubCompletions == 1 && Hc->DoneHead == NULL &&
          Hc->DoneTail == NULL && Hc->HubsSpent == NULL && d->Page == NULL,
          "release drains the held hub completion before reclaiming its state");
    CHECK((Host.Pci[5] & 4) == 0, "release restores Command after the held completion drains");
    if (Hc->DoneHead != NULL) {
        /* A failed assertion left a stale pointer. Do not run it. */
        RdcuCtlDestroy(Ctl);
        return;
    }
    CHECK(StartIt() == RDCU_OK, "new start after release");
    FhSetContext(FH_CTX_DEFERRED);
    RdcuCtlDeferred(Ctl);
    FhSetContext(FH_CTX_WORK);
    CHECK(ReleaseHubCompletions == 1 && Hc->DoneHead == NULL,
          "the new start and deferred run have no old completion");
    WatchFinish();
}

/* Work context, release after successful stop and close. */
static void TestReleaseProof(void)
{
    int mode;
    int dma;
    unsigned frees;
    struct _HUB *hub;

    for (mode = 0; mode < 3; mode++) {
        WatchStart(mode == 0 ? "0109 release with halt proof" :
                   mode == 1 ? "0109 release loses halt proof" :
                               "0109 release has a nonempty schedule");
        CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE && !Hc->DmaKept, "stop proved the halt");
        RdcuCtlClose(Ctl);
        hub = FhSpentHub(Hc);
        CHECK(hub != NULL, "detached hub queued for reaping");
        dma = FhDmaLive;
        frees = DmaFrees;
        if (mode == 1) {
            Sts &= ~STS_HALTED;
        } else if (mode == 2) {
            E->AsyncHead.Next = &E->IntHead;
        }
        ReleaseFreeKeptDone = -1;
        RdcuCtlRelease(Ctl);
        CHECK(Host.KeptDoneCount == 1, "release ends kept notices once");
        if (mode == 0) {
            CHECK(!Hc->DmaKept && Host.DmaKept == 0 && !Hc->HubsSpent &&
                  !FhDmaLive && DmaFrees > frees,
                  "ordinary release returns hubs and DMA");
            CHECK(ReleaseFreeKeptDone == 1, "kept end notice precedes the first private DMA free");
        } else {
            CHECK(Hc->DmaKept && Host.DmaKept == 1 && Hc->HubsSpent == hub &&
                  FhDmaLive == dma && DmaFrees == frees, "release refusal keeps the hub and DMA with one notice");
            UsbCtlTell(Hc);
            CHECK(Host.DmaKept == 1, "keep notice stays once-only");
            Host.Cancel = RDCU_CANCEL_NONE;
            CHECK(StartIt() == RDCU_E_FAILED, "controller cannot start again");
        }
        if (mode != 0 && Hc->HubsSpent == hub) {
            Hc->HubsSpent = NULL;
            FhFreeSpentHub(hub);
        }
        ReleaseFreeKeptDone = 0;
        RdcuCtlDestroy(Ctl);
        NoViolation();
    }
}

/* Simulated interrupt entry at the boundary before the suspend mask. */
static void WatchSuspendClaim(RDCU_HOST *HostArg)
{
    (void)HostArg;
    FhBeforeIrqSync = NULL;
    Sts |= STS_USBINT;
    CHECK(Hc->Sleeping != USB_SLEEP_KEPT && Intr == STS_INTR &&
          RdcuCtlInterrupt(Ctl) == RDCU_TRUE,
          "handler can still claim before the retained suspend mask");
}

/* Work context with line delivery and no contract lock held. */
static void TestSuspendIrqMask(void)
{
    WatchStart("0109 retained suspend masks IRQ before marking kept");
    FhBeforeIrqSync = WatchSuspendClaim;
    CHECK(RdcuCoreEhci.CtlSuspend(Ctl) == RDCU_OK, "controller suspended");
    FhBeforeIrqSync = NULL;
    CHECK(Hc->IrqClaims == 1 && Hc->Sleeping == USB_SLEEP_KEPT &&
          IrqMaskAt > 0 && IrqBeforeMask == STS_INTR && IrqReadback == 1 && Intr == 0,
          "suspend proves USBINTR off under exclusion before marking kept");
    WatchFinish();

    WatchStart("0109 retained suspend refuses an unproven IRQ mask");
    IrqMaskStuck = 2;
    CHECK(RdcuCoreEhci.CtlSuspend(Ctl) == RDCU_E_FAILED && !Hc->Sleeping &&
          !Hc->Running && Hc->Irq.Armed, "unproven mask leaves no kept sleep");
    IrqMaskStuck = 0;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK, "final NONE proves the mask");
    EndIt();
    NoViolation();
}

static int ResumeRestored, ResumeClaimed;

/* Register write observation in the resume's excluded callback. */
static void WatchResumeRestore(void)
{
    ResumeRestored = FhIrqSyncDepth && FhCtlHeld() && Hc->Sleeping;
    Sts |= STS_USBINT;
}

/* Simulated interrupt context just after the resume callback. */
static void WatchResumeClaim(RDCU_HOST *HostArg)
{
    (void)HostArg;
    if (RestoreAt != 0) {
        FhAfterIrqSync = NULL;
        ResumeClaimed = RdcuCtlInterrupt(Ctl) == RDCU_TRUE;
    }
}

/* Work context, no contract lock held. */
static void TestResumeIrqEligibility(void)
{
    WatchStart("0109 retained resume restores IRQ eligibility");
    CHECK(RdcuCoreEhci.CtlSuspend(Ctl) == RDCU_OK, "controller suspended");
    RestoreAt = ResumeRestored = ResumeClaimed = 0;
    OnIrqRestore = WatchResumeRestore;
    FhAfterIrqSync = WatchResumeClaim;
    CHECK(RdcuCoreEhci.CtlResume(Ctl) == RDCU_OK, "retained resume succeeded");
    FhAfterIrqSync = NULL;
    OnIrqRestore = NULL;
    CHECK(ResumeRestored && ResumeClaimed && !(Sts & STS_USBINT) && Hc->IrqClaims == 1,
          "restore under exclusion makes a pending cause claimable immediately");
    WatchFinish();
}

/* Work, interrupt and deferred contexts. BUSY or TIMEOUT is an
   enable failure with no live source after the failed-start unwind. */
static void CaseIntxCommand(void)
{
    static const RDCU_STATUS faults[] = { RDCU_E_BUSY, RDCU_E_TIMEOUT };
    unsigned i;

    for (i = 0; i < sizeof(faults) / sizeof(faults[0]); i++) {
        Fresh("0109 EHCI LINE Command write refusal", 0x8086, 0x293A);
        Start.IrqMode = RDCU_IRQ_LINE;
        Start.Caps |= RDCU_CAP_INTX_OWNED;
        Host.PciIntxReserved = RDCU_FALSE;
        Host.Pci[5] = 4;
        Host.PciIntxWriteFail = faults[i];
        CHECK(StartIt() == RDCU_E_FAILED && !Hc->Irq.Live && Intr == 0 &&
              Host.PciCommandHighWrites >= 2,
              "EHCI BUSY or TIMEOUT fails LINE and attempts Command OFF on unwind");
        EndIt();
        NoViolation();
    }

    Fresh("0109 EHCI Command contains a pending cause", 0x8086, 0x293A);
    Start.IrqMode = RDCU_IRQ_LINE;
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Host.PciIntxReserved = RDCU_FALSE;
    Host.Pci[5] = 4;
    CHECK(StartIt() == RDCU_OK && Host.Pci[5] == 0, "EHCI enables INTx at PCI_ON");
    IrqMaskStuck = 3;
    Intr = STS_USBINT;
    Sts |= STS_USBINT;
    FhSetClock(1000);
    (void)UsbIrqWatch(Hc, 0);
    FhSetClock(1100);
    CHECK(UsbIrqWatch(Hc, 20001) == USB_ERR_IO && Hc->Irq.Armed &&
          Host.Pci[5] == 4 && Host.DeliveryPolled == 0,
          "EHCI watchdog with only bit 10 applied gives no polled notice");
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED &&
          Intr == STS_USBINT && E->IrqEnable == STS_USBINT && Host.Pci[5] == 4,
          "EHCI NONE with bit 10 applied and USBINTR stuck keeps handler dispatch eligible");
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE && !(Sts & STS_USBINT),
          "Command proof keeps EHCI USBINT claimable");
    FhSetContext(FH_CTX_WORK);
    IrqMaskStuck = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "EHCI stopped");
    EndIt();
    CHECK(Host.Pci[5] == 4, "EHCI release restores the initial set bit");
    NoViolation();
}


/* Work and interrupt contexts with bit 10 reserved to the host. */
static void CaseIntxHostOwned(void)
{
    Fresh("0109 EHCI host-owned Command", 0x8086, 0x293A);
    Start.IrqMode = RDCU_IRQ_LINE;
    Host.PciIntxReserved = RDCU_FALSE;
    Host.Pci[5] = 4;
    Host.PciIntxWriteFail = RDCU_E_TIMEOUT;
    CHECK(StartIt() == RDCU_OK && Host.Pci[5] == 4 &&
          Host.PciCommandHighWrites == 0, "no-cap EHCI start leaves the host gate untouched");
    IrqMaskStuck = 3;
    Intr = STS_USBINT;
    Sts |= STS_USBINT;
    FhSetClock(1000);
    (void)UsbIrqWatch(Hc, 0);
    FhSetClock(1100);
    CHECK(UsbIrqWatch(Hc, 20001) == USB_ERR_IO && Hc->Irq.Armed &&
          Host.DeliveryPolled == 0 && Host.PciCommandHighWrites == 0,
          "no-cap EHCI watchdog needs register proof");
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_E_FAILED,
          "no-cap EHCI NONE needs register proof");
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuCtlInterrupt(Ctl) == RDCU_TRUE, "no-cap EHCI handler claims owed causes");
    FhSetContext(FH_CTX_WORK);
    IrqMaskStuck = 0;
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "no-cap EHCI stopped");
    EndIt();
    CHECK(Host.Pci[5] == 4 && Host.PciCommandHighWrites == 0,
          "no-cap EHCI stop and release leave the host gate untouched");
    NoViolation();
}

/* Work context. Model the host's NONE before Dx and LINE after D0. */
static void CaseIntxPower(void)
{
    unsigned writes;

    Fresh("0109 EHCI retained LINE suspend preserves Command", 0x8086, 0x293A);
    Start.IrqMode = RDCU_IRQ_LINE;
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Host.PciIntxReserved = RDCU_FALSE;
    CHECK(StartIt() == RDCU_OK && Hc->Irq.Live, "started on the line");
    writes = Host.PciCommandHighWrites;
    CHECK(RdcuCoreEhci.CtlSuspend(Ctl) == RDCU_OK && Hc->Sleeping == USB_SLEEP_KEPT &&
          Intr == 0 && Host.Pci[5] == 0 && Host.PciCommandHighWrites == writes,
          "retained suspend masks USBINTR and preserves the open Command gate");
    CHECK(RdcuCoreEhci.CtlResume(Ctl) == RDCU_OK && Intr != 0 &&
          Host.Pci[5] == 0 && Host.PciCommandHighWrites == writes,
          "retained LINE resume restores USBINTR and preserves Command");
    WatchFinish();

    Fresh("0109 EHCI Command across retained suspend", 0x8086, 0x293A);
    Start.IrqMode = RDCU_IRQ_LINE;
    Start.Caps |= RDCU_CAP_INTX_OWNED;
    Host.PciIntxReserved = RDCU_FALSE;
    CHECK(StartIt() == RDCU_OK && RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK &&
          Host.Pci[5] == 4, "EHCI sets the gate before Dx");
    writes = Host.PciCommandHighWrites;
    CHECK(RdcuCoreEhci.CtlSuspend(Ctl) == RDCU_OK && RdcuCoreEhci.CtlResume(Ctl) == RDCU_OK &&
          Host.Pci[5] == 4 && Host.PciCommandHighWrites == writes && Intr == 0,
          "EHCI resume leaves the polled gate closed");
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_LINE) == RDCU_OK && Host.Pci[5] == 0 &&
          Host.PciCommandHighWrites == writes + 1 && Intr != 0,
          "EHCI LINE after D0 reopens the gate");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE, "EHCI stopped after D0");
    EndIt();
    NoViolation();
}

/* Work context. Match the pre-grant PCI Command trace with the host's gate set. */
static void TestLegacyCommandTrace(void)
{
    RDCU_U32 outcome;

    Fresh("0109 EHCI legacy Command write sequence", 0x8086, 0x1234);
    R73Firmware(1);
    Start.IrqMode = RDCU_IRQ_LINE;
    Host.PciIntxReserved = RDCU_FALSE;
    Start.PciCommand = 2;
    Host.Pci[4] = 0x46;
    Host.Pci[5] = 5;
    CHECK(StartIt() == RDCU_OK && Host.PciCommandWrites == 2 &&
          FhPciCommandAt(&Host, 0, 4, 2, 0x0542) &&
          FhPciCommandAt(&Host, 1, 4, 2, 0x0546),
          "EHCI legacy start writes the two original Command words");
    CHECK(StopIt(RDCU_FALSE) == RDCU_TRUE && Host.PciCommandWrites == 2,
          "EHCI legacy stop leaves Command alone");
    RdcuCtlClose(Ctl);
    RdcuCtlRelease(Ctl);
    CHECK(Host.PciCommandWrites == 2, "EHCI legacy release leaves Command alone");
    Sts &= ~STS_HALTED;
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_E_TIMEOUT &&
          outcome == RDCU_BIOS_RESET_FAILED && Host.PciCommandWrites == 3 &&
          FhPciCommandAt(&Host, 2, 4, 2, 0x0542),
          "EHCI legacy reset failure writes the original BME-clear word");
    Sts |= STS_HALTED;
    Host.Pci[4] = 0x46;
    CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK && outcome == RDCU_BIOS_NOTIFIED &&
          Host.PciCommandWrites == 4 && FhPciCommandAt(&Host, 3, 4, 2, 0x0542),
          "EHCI legacy hand-back writes the original decode and BME word");
    RdcuCtlDestroy(Ctl);
    NoViolation();
}

/* Work context. Firmware can be active in the operational window already. */
static void TestIntxBiosRelinquish(void)
{
    RDCU_U32 outcome;
    unsigned writes;
    int alreadyClear, accesses;

    for (alreadyClear = 0; alreadyClear <= 1; alreadyClear++) {
        Fresh("0109 EHCI Command on relinquish-only hand-back", 0x8086, 0x1234);
        R73Firmware(1);
        Start.IrqMode = RDCU_IRQ_LINE;
        Start.Caps |= RDCU_CAP_INTX_OWNED;
        Host.PciIntxReserved = RDCU_FALSE;
        Host.Pci[5] = 1;
        CHECK(StartIt() == RDCU_OK && StopIt(RDCU_FALSE) == RDCU_TRUE,
              "EHCI started and stopped with source proof");
        RdcuCtlClose(Ctl);
        RdcuCtlRelease(Ctl);
        Host.Pci[5] = 5;
        if (alreadyClear) {
            Host.Pci[0x6B] = 0;
        } else {
            Host.Pci[0x6A] = 1;
        }
        writes = Host.PciCommandWrites;
        accesses = RegAll;
        CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK &&
              outcome == (alreadyClear ? RDCU_BIOS_SILENT : RDCU_BIOS_NOTIFIED) &&
              Host.Pci[0x6B] == 0 && !Hc->Bios.Owed && RegAll == accesses + 1 &&
              Host.PciCommandWrites == writes + 1 && FhPciCommandAt(&Host, writes, 5, 1, 1),
              "EHCI relinquish-only restores bit 10 without touching operational registers");
        RdcuCtlDestroy(Ctl);
        NoViolation();
    }
}

enum { START_HALT, START_RESET, START_RUN, START_HANDOFF };

static void HoldStartWait(int wait)
{
    if (wait == START_HALT) {
        Cmd = CMD_RS;
        Sts = 0;
        HaltNever = 1;
    } else if (wait == START_RESET) {
        StartResetHeld = 1;
    } else if (wait == START_RUN) {
        StartRunHeld = 1;
    } else {
        unsigned i;
        Hccp = 0x68UL << 8;
        for (i = 0; i < EHCI_HANDOFF_CAPS; i++) {
            unsigned off = 0x68 + 8 * i;
            Host.Pci[off] = 1;
            Host.Pci[off + 1] = (UCHAR)(i + 1 == EHCI_HANDOFF_CAPS ? off : off + 8);
            Host.Pci[off + 2] = 1;
        }
    }
}

static void CaseStartWaitBound(int wait, RDCU_U32 late)
{
    static const char *const names[] = {
        "start halt bound", "start reset bound", "start run bound", "start handoff bound"
    };
    static const RDCU_U32 bounds[] = {
        EHCI_START_HALT_MS, EHCI_START_RESET_MS, EHCI_START_RUN_MS, EHCI_HANDOFF_MS
    };
    RDCU_U32 elapsed, wait_end, allowance, start, count;
    RDCU_STATUS status;
    const FH_SERVICE_CALL *call;
    unsigned i;

    Fresh(names[wait], 0x8086, 0x293A);
    HoldStartWait(wait);
    HcsExtra = 0x10;
    Start.Caps |= RDCU_CAP_SEGMENT_BOUNDED;
    Host.PumpPeriodMs = 10;
    Host.WakeLateMs = late;
    FhTraceStart();
    start = RdcuSvcClockMs();
    status = StartIt();
    elapsed = RdcuSvcClockMs() - start;
    CHECK(status == (wait == START_HANDOFF ? RDCU_OK : RDCU_E_IO), "start timeout outcome");
    CHECK(Host.Parks > 0, late ? "late wake parks the start wait" : "start wait parks");
    wait_end = elapsed;
    if (wait == START_HALT)
        wait_end = FhStartPeak.StallUs / 1000 <= elapsed ?
                   elapsed - FhStartPeak.StallUs / 1000 : 0;
    if (wait == START_HANDOFF)
        wait_end -= EHCI_CONFIG_SETTLE_MS + EHCI_PORT_POWER_MS + 2 * late;
    allowance = late ? 1 + late + (wait == START_HANDOFF ? EHCI_HANDOFF_STEP_MS : 1) : 0;
    count = wait == START_HANDOFF ? EHCI_HANDOFF_CAPS : 1;
    CHECK(wait_end >= count * bounds[wait] && wait_end <= count * (bounds[wait] + allowance),
          late ? "start wait late elapsed bound" : "start wait elapsed bound");
    if (wait != START_HALT) {
        CHECK(FhStartPeak.StallUs <= RDCU_START_SEG_STALL_US &&
              FhStartPeak.BytesZeroed <= 4 * USB_PAGE_SIZE &&
              FhStartPeak.StallUs + FhStartPeak.BytesZeroed + FhStartPeak.MetadataOps <= 20000,
              "start segment work bound");
    } else {
        CHECK(FhStartPeak.StallUs >= 1000 * EHCI_START_HALT_MS &&
              FhStartPeak.StallUs <= 1000 * (EHCI_START_HALT_MS + 1) + 100,
              late ? "late start cleanup retains the stall bound" : "failed start cleanup retains the stall bound");
    }
    if (wait == START_HANDOFF) {
        for (i = 0; i < EHCI_HANDOFF_CAPS; i++)
            CHECK(Host.Pci[0x6A + 8 * i] == 0, "each BIOS semaphore timed out and was cleared");
        CHECK(ResetWrites == 1, late ? "late BIOS timeout still allows reset" : "handoff timeout still starts");
        CHECK(StopIt(RDCU_FALSE), "stop proven");
    } else {
        for (i = 0; (call = FhTraceAt(i)) != NULL; i++) {
            if (call->Service == FH_SVC_REG_WRITE32 && call->Offset == OPB + EOP_USBINTR)
                CHECK(call->Value == 0, "failed start leaves interrupts masked");
        }
    }
    EndIt();
    NoViolation();
}

/* The worker sees each transition only on the next late wake. */
static void AnswerLateStart(RDCU_HOST *host, void *context)
{
    RDCU_U32 *last = (RDCU_U32 *)context;
    RDCU_U32 elapsed = RdcuSvcClockMs() - *last;

    (void)host;
    if (HaltNever && !(Cmd & CMD_RS) && elapsed >= EHCI_START_HALT_MS - 10) {
        HaltNever = 0;
        Sts |= STS_HALTED;
        *last = RdcuSvcClockMs();
    } else if ((Cmd & CMD_HCRESET) && elapsed >= EHCI_START_RESET_MS - 10) {
        Cmd &= ~CMD_HCRESET;
        *last = RdcuSvcClockMs();
    } else if ((Cmd & CMD_RS) && StartRunHeld && elapsed >= EHCI_START_RUN_MS - 10) {
        Sts &= ~STS_HALTED;
        StartRunHeld = 0;
    }
}

static void CaseLateStart(void)
{
    RDCU_U32 start, last, elapsed;
    const RDCU_U32 waits = EHCI_START_HALT_MS + EHCI_START_RESET_MS + EHCI_START_RUN_MS;
    const RDCU_U32 sleeps = EHCI_CONFIG_SETTLE_MS + EHCI_PORT_POWER_MS;
    const RDCU_U32 late = 10;

    Fresh("EHCI start with late hardware", 0x8086, 0x293A);
    HoldStartWait(START_HALT);
    HoldStartWait(START_RESET);
    HoldStartWait(START_RUN);
    HcsExtra = 0x10;
    Start.Caps |= RDCU_CAP_SEGMENT_BOUNDED;
    Host.PumpPeriodMs = late;
    Host.WakeLateMs = late;
    Host.WaitHook = AnswerLateStart;
    Host.WaitHookContext = &last;
    start = last = RdcuSvcClockMs();
    CHECK(StartIt() == RDCU_OK, "all late start transitions were observed");
    elapsed = RdcuSvcClockMs() - start;
    CHECK(elapsed >= waits - 3 * late + sleeps + 2 * late &&
          elapsed <= waits + sleeps + 3 * (1 + 1 + late) + 2 * late,
          "sum of late waits fits the success bound");
    CHECK(FhStartPeak.StallUs <= RDCU_START_SEG_STALL_US, "even a late halt parks");
    CHECK(FhStartPeak.BytesZeroed >= EHCI_FRAME_BYTES && FhStartPeak.BytesZeroed <= 4 * USB_PAGE_SIZE &&
          FhStartPeak.StallUs + FhStartPeak.BytesZeroed + FhStartPeak.MetadataOps <= 20000,
          "full start schedule fits the fake worker budget");
    CHECK(StopIt(RDCU_FALSE), "late start stops normally");
    EndIt();
    NoViolation();
}

/* Work context. A register that stays unsettled until the wait expires. */
static ULONG ReadUnsettled(void *context, ULONG reg)
{
    (void)context;
    (void)reg;
    return 0;
}

static void CasePartialStallBudget(void)
{
    Fresh("start poll with a partial stall step", 0x8086, 0x293A);
    CHECK(HsPollRegOn(&Host, ReadUnsettled, NULL, 0, 1, 1, 5, 70) == RDCU_E_TIMEOUT &&
          FhStalls == 4 && Host.Sleeps == 5,
          "partial stall budget parks after four polls");
    EndIt();
    NoViolation();
}

static void CaseWindowsStart(RDCU_U32 us, RDCU_U32 step, int dos)
{
    RDCU_U32 expected, total, expectedTotal, locked;
    int i, polls, waitsMatch = 1;

    Fresh("EHCI healthy start register timing", 0x8086, 0x293A);
    HoldStartWait(START_HALT);
    HoldStartWait(START_RESET);
    HoldStartWait(START_RUN);
    HcsExtra = 0x10;
    Start.Caps = dos ? RDCU_CAP_SEGMENT_BOUNDED :
                      RDCU_CAP_WORK_THREAD | RDCU_CAP_INTX_OWNED;
    Host.PumpPeriodMs = dos ? 10 : 0;
    Host.SleepGuardMs = step;
    Start.ClockResolutionMs = FhClockStep = step;
    WindowsSettleUs = us;
    SettleWait = 0;
    memset(SettleElapsed, 0, sizeof(SettleElapsed));
    if (us == 1000 && !dos) {
        Start.Size = sizeof(Start) - 4;
        CHECK(StartIt() == RDCU_E_PARAM && FhStalls == 0 && Host.Sleeps == 0,
              "EHCI rejects a short start before waiting");
        Start.Size = sizeof(Start);
    }
    CHECK(StartIt() == RDCU_OK, "healthy EHCI starts");
    total = FhWallUs();
    WindowsSettleUs = SettleWait = 0;
    polls = dos ? (int)(us / 1000) : (us > 1000);
    /* the reset's stalls with the lock held, before its ordinary wait */
    locked = !dos && us > 1000 ? 10UL * EHCI_START_RESET_STALLS : 0;
    expected = dos ? us : (us > 1000 ? 32000UL : us);
    expectedTotal = dos ? 28000UL : (us > 1000 ? 176000UL : 50000UL);
    printf("EHCI step %lu settle %lu: %lu/%d %lu/%d %lu/%d, total %lu/%d\n",
           step, us, SettleElapsed[0], WaitSleeps[0], SettleElapsed[1],
           WaitSleeps[1], SettleElapsed[2], WaitSleeps[2], total, Host.Sleeps);
    for (i = 0; i < 3; i++)
        waitsMatch = waitsMatch && SettleElapsed[i] == expected + (i == 1 ? locked : 0) && WaitSleeps[i] == polls;
    CHECK(waitsMatch, dos ? "EHCI qualified register wait still parks" :
          (us == 1000 ? "EHCI fast Windows start avoids parking" :
                        "EHCI slow Windows start parks after the stall budget"));
    CHECK(total == expectedTotal + locked && Host.Sleeps == 2 + 3 * polls,
          "EHCI start accounts for every sleep");
    if (dos)
        CHECK(FhStartPeak.StallUs <= RDCU_START_SEG_STALL_US,
              "EHCI qualified start keeps its segment stall cap");
    CHECK(StopIt(RDCU_FALSE), "healthy start stops");
    EndIt();
    NoViolation();
}

static void CaseStartPollCancel(int wait, RDCU_U32 reason)
{
    Fresh("start register cancellation", 0x8086, 0x293A);
    HoldStartWait(wait);
    Start.Caps |= RDCU_CAP_SEGMENT_BOUNDED;
    Host.PumpPeriodMs = 10;
    Host.CancelAtSleep = 1;
    Host.CancelAtSleepReason = reason;
    WatchStartCancel = 1;
    CHECK(StartIt() == (reason == RDCU_CANCEL_GONE ? RDCU_E_GONE : RDCU_E_CANCELLED),
          wait == START_RESET && reason == RDCU_CANCEL_STOPPING ?
          "start poll returns the cancel word" : "start wait propagates cancellation");
    CHECK(Host.Sleeps == 1 && !Host.Parks, "cancelled wait does not park");
    CHECK(CfgFlagWrites == (wait != START_RUN ? 0 : reason == RDCU_CANCEL_GONE ? 1 : 2) &&
          CfgFlag == (RDCU_U32)(wait == START_RUN && reason == RDCU_CANCEL_GONE),
          "a cancelled start leaves the ports with the companions");
    CHECK(!StartCancelWrites && !PortWrites && RsSets == (wait == START_RUN) &&
          ResetWrites == (wait == START_RESET || wait == START_RUN) && Intr == 0,
          "only failed start obligations after cancellation");
    CHECK(Host.DmaKept == (wait == START_HALT), "failed halt keeps the owner");
    if (wait == START_RUN && reason == RDCU_CANCEL_STOPPING) {
        CHECK(!BmeClearedWhileRunning && !(Host.Pci[4] & 4),
              "EHCI halts before clearing BME on run failure");
    }
    EndIt();
    NoViolation();
}

static void CaseCancelledMaskKeep(void)
{
    unsigned stalls;
    int readbacks, sleeps, live;

    Fresh("EHCI cancelled mask and retention", 0x8086, 0x293A);
    Start.IrqMode = RDCU_IRQ_LINE;
    CHECK(StartIt() == RDCU_OK && Intr != 0, "started with interrupt delivery");
    live = FhDmaLive;
    readbacks = IrqReadback;
    stalls = FhStalls;
    sleeps = Host.Sleeps;
    Host.Cancel = RDCU_CANCEL_STOPPING;
    CHECK(RdcuCtlDelivery(Ctl, RDCU_IRQ_NONE) == RDCU_OK && Intr == 0 &&
          IrqReadback > readbacks && Host.Sleeps == sleeps && FhStalls == stalls,
          "cancelled mask reads back without waiting");
    HaltNever = 1;
    CHECK(!StopIt(RDCU_FALSE), "stop cannot prove the halt");
    CHECK(Host.DmaKept == 1 && Host.Sleeps == sleeps && FhStalls > stalls,
          "cancelled stop stalls then keeps the owner");
    EndIt();
    CHECK(FhDmaLive == live, "release retains the unproved schedule");
    NoViolation();
}

static void CaseStartNeed(void)
{
    RDCU_DMA_NEED need;
    RDCU_U32 base;
    int reg;

    Fresh("EHCI DMA need", 0x8086, 0x293A);
    CHECK(RdcuCtlDmaNeed(Ctl, &need) == RDCU_OK && !need.Exact, "unmapped DMA need");
    base = need.Base;
    CHECK(base == 4, "base counts the four DMA runs");
    CHECK(need.PerDevice == 34 && need.PerBulkPipe == 3 && need.PerIntPipe == 2 &&
          need.Align == 65536 && need.Boundary == 65536 && need.Margin == 15 * USB_MAX_DEVICES,
          "EHCI need includes the endpoint pools and configuration bounce slack");
    FhDmaFailAt = (int)base + 1;
    CHECK(StartIt() == RDCU_OK && FhDmaLive == (int)base && FhDmaFailAt == 1,
          "start on exactly Base pages");
    reg = RegAll;
    CHECK(RdcuCtlDmaNeed(Ctl, &need) == RDCU_OK && need.Exact && need.Base == base,
          "mapped DMA need is exact");
    CHECK(RegAll == reg + 1, "DMA need checks the status register once");
    Gone = 1;
    CHECK(RdcuCtlDmaNeed(Ctl, &need) == RDCU_E_GONE, "DMA need detects unreadable hardware");
    CHECK(StopIt(RDCU_TRUE) == RDCU_FALSE, "gone stop keeps the owner");
    CHECK(RdcuCtlDmaNeed(Ctl, &need) == RDCU_E_GONE, "gone DMA need");
    EndIt();

    Fresh("EHCI DMA need short range", 0x8086, 0x293A);
    FhDmaFailAt = (int)base;
    CHECK(StartIt() == RDCU_E_NOMEM, "one page below Base fails admission");
    EndIt();
    CHECK(FhDmaLive == 0, "short range cleanup frees every page");
    NoViolation();
}

/* One device can address 15 endpoints in each direction. Populate all
   of them while its largest configuration bounce is still retained. */
static void CasePipeNeed(void)
{
    RDCU_DMA_NEED need;
    USB_DEV *d;
    USB_PIPE pipes[30];
    ULONG got;
    RDCU_U32 first;
    unsigned i;

    Fresh("EHCI populated device DMA need", 0x8086, 0x293A);
    first = FhDmaNext + USB_PAGE_SIZE;
    FhDmaNext = first;
    CHECK(RdcuCtlDmaNeed(Ctl, &need) == RDCU_OK, "sizing estimate available");
    CHECK(StartIt() == RDCU_OK, "started from a misaligned bounce range");
    d = MkCtlDev();
    Hc->RootDev[1] = d;
    CHECK(d->Ep0.Opened, "opened endpoint zero");
    DeferOn = DoorbellDead = 1;
    CHECK(UsbControl(d, USB_RT_IN, USB_REQ_GET_DESCRIPTOR, USB_DT_CONFIG << 8, 0,
                     sizeof(ConfigReply), ConfigReply, 3, &got) == USB_ERR_TIMEOUT &&
          d->CtlBounce != NULL, "largest bounce retained");
    memset(pipes, 0, sizeof(pipes));
    for (i = 0; i < 30; i++) {
        UCHAR addr = (UCHAR)(1 + i % 15 + (i >= 15 ? 0x80 : 0));
        UCHAR type = (UCHAR)(i < 29 ? USB_EP_BULK : USB_EP_INTERRUPT);
        CHECK(OpenEp(d, &pipes[i], addr, type, 512, 8) == USB_OK,
              "endpoint pool admitted");
    }
    CHECK(FhDmaNext - first <= USB_PAGE_SIZE *
          (need.Base + need.PerDevice + 29 * need.PerBulkPipe + need.PerIntPipe + need.Margin),
          "populated device fits the published estimate");
    DoorbellDead = 0;
    for (i = 0; i < 30; i++) {
        if (pipes[i].Opened)
            UsbClosePipe(&pipes[i]);
    }
    CHECK(StopIt(RDCU_FALSE), "stop proves retirement of the retained bounce");
    EndIt();
    CHECK(FhDmaLive == 0, "all device and schedule pages released");
    NoViolation();
}

static volatile RDCU_U32 *QueueMap(void *Context, RDCU_U32 Address)
{
    EQH *q = Context;
    int i;
    for (i = 0; i < q->NTd; ++i) {
        if (q->TdPhys[i] == Address)
            return q->Td[i];
    }
    return NULL;
}

static void QueueStart(USB_PIPE *p, QFAKE_EHCI *model, UCHAR addr, UCHAR type)
{
    USB_DEV *d;
    EQH *q;

    Fresh("EHCI queued transfers", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "queue controller started");
    d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
    Hc->RootDev[1] = d;
    memset(p, 0, sizeof(*p));
    CHECK(OpenEp(d, p, addr, type, 512, 8) == USB_OK, "queue pipe opened");
    q = p->HcPriv;
    memset(model, 0, sizeof(*model));
    model->Qh = q->Qh;
    model->Map = QueueMap;
    model->Context = q;
    model->Linked = 1;
    CoCancelFrom = -1;
    CoOrderN = 0;
}

static void QueueEnd(USB_PIPE *p)
{
    UsbClosePipe(p);
    CHECK(StopIt(RDCU_FALSE), "queue controller stopped");
    EndIt();
    NoViolation();
}

static void QueueRun(QFAKE_EHCI *model)
{
    int steps = 0;
    while ((model->Qh[6] & TOK_ACTIVE) || QfakeEhciFetch(model)) {
        CHECK(++steps <= 81, "bounded hardware queue");
        if (steps > 81)
            break;
        QfakeEhciProgress(model, 0x7fff);
        QfakeEhciRetire(model, 0, 0);
    }
}

static void CaseQueueDepth(UCHAR addr, UCHAR type)
{
    USB_PIPE p;
    QFAKE_EHCI model;
    EQH *q;
    ULONG before[81][16];
    ULONG overlay[17];
    int n = (type == USB_EP_INTERRUPT) ? 8 : 80;
    int i, result;
    volatile ULONG *dummy;

    QueueStart(&p, &model, addr, type);
    q = model.Context;
    dummy = QueueMap(q, q->Qh[4]);
    CHECK(Hc->QueueOk, "EHCI advertises queued requests");
    CHECK(q->NTd == n + 1 && dummy && dummy[2] == TOK_HALTED,
          "idle overlay points to the Halted dummy");
    CHECK(CoSubmit(0, &p) == USB_OK && QfakeEhciFetch(&model), "oldest fetched");
    CHECK(QfakeEhciProgress(&model, 13) == 13, "overlay holds partial progress");
    for (i = 1; i < n; ++i)
        CHECK(CoSubmit(i, &p) == USB_OK, "append behind active overlay");
    for (i = 0; i < q->NTd; ++i)
        memcpy(before[i], q->Td[i], sizeof(before[i]));
    memcpy(overlay, q->Qh, sizeof(overlay));
    CHECK(q->Peak == n && q->Depth == n && q->FreeN == 0, "depth and descriptor bound");
    result = CoSubmit(n, &p);
    CHECK(result == USB_ERR_BUSY, "full pool refuses next submit");
    for (i = 0; i < q->NTd; ++i)
        CHECK(!memcmp(before[i], q->Td[i], sizeof(before[i])), "BUSY preserves every descriptor");
    CHECK(!memcmp(overlay, q->Qh, sizeof(overlay)), "BUSY preserves overlay");
    CHECK(q->Peak == n && q->Depth == n && q->FreeN == 0, "BUSY preserves counters");
    if (result != USB_ERR_BUSY) {
        QueueEnd(&p);
        return;
    }
    p.Gate = 1;
    CHECK(CoSubmit(n, &p) == USB_OK && p.HeldHead == &Cox[n], "held behind a closed gate");
    p.Gate = 0;
    CoDeferred();
    CHECK(p.HeldHead == &Cox[n] && CoDone[n] == 0, "BUSY request still held on a full EHCI pool");
    QfakeEhciProgress(&model, 51);
    QfakeEhciRetire(&model, 0, 0);
    CoDeferred();
    CHECK(!p.HeldHead && p.Tail == &Cox[n], "first retirement admits held request");
    QueueRun(&model);
    CoDeferred();
    for (i = 0; i < n; ++i)
        CHECK(CoDone[i] == 1 && CoOrder[i] == i + 1 && CoStatus[i] == USB_OK &&
              CoActual[i] == 64, "queued completions preserve order and bytes");
    CHECK(CoDone[n] == 1 && CoStatus[n] == USB_OK, "held transfer completed once");
    CHECK(q->Refreshes == 0, "ordinary queue never refreshed");
    QueueEnd(&p);
}

static void CaseQueueCancel(int partial)
{
    USB_PIPE p;
    QFAKE_EHCI model;
    ULONG token;
    ULONG next, alt;
    EQH *q;

    QueueStart(&p, &model, 0x81, USB_EP_BULK);
    q = model.Context;
    CHECK(CoSubmitSize(0, &p, partial == 2 ? 45056 : 64) == USB_OK && QfakeEhciFetch(&model),
          "predecessor fetched");
    QfakeEhciProgress(&model, 19);
    if (!partial)
        QfakeEhciRetire(&model, 1, 0);
    CHECK(CoSubmit(1, &p) == USB_OK && CoSubmit(2, &p) == USB_OK, "cancel queue built");
    token = model.Qh[6];
    next = model.Qh[4];
    alt = model.Qh[5];
    CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&p, &CoReq[1]), "middle cancel accepted");
    UsbDlWork(Hc);
    CHECK(model.Qh[6] == token, "cancel preserves predecessor overlay token");
    CHECK((partial == 2 ? model.Qh[4] == next : model.Qh[4] != next) &&
          model.Qh[5] != alt, "cancel repairs cached Next and Alt");
    if (partial) {
        ULONG i, slot = Cox[0].Hc[2];

        for (i = 0; i < Cox[0].Hc[0]; ++i) {
            CHECK(q->Td[slot][1] == q->TdPhys[Cox[2].Hc[2]], "predecessor Alt repaired");
            if (i + 1 == Cox[0].Hc[0])
                CHECK(q->Td[slot][0] == q->TdPhys[Cox[2].Hc[2]], "predecessor Next repaired");
            slot = q->SlotNext[slot];
        }
    }
    CHECK(CoSubmit(3, &p) == USB_OK, "append after middle cancel");
    if (partial)
        QfakeEhciRetire(&model, 1, 0);
    QueueRun(&model);
    CoDeferred();
    CHECK(CoDone[1] == 1 && CoStatus[1] == USB_ERR_ABORTED, "only marked transfer aborted");
    CHECK(CoDone[0] == 1 && CoActual[0] == 19 && CoStatus[0] == USB_OK &&
          CoDone[2] == 1 && CoStatus[2] == USB_OK && CoDone[3] == 1 &&
          CoStatus[3] == USB_OK, "short predecessor and successors completed");
    QueueEnd(&p);
}

static void CaseQueueShort(int pos)
{
    USB_PIPE p;
    QFAKE_EHCI model;
    ULONG bytes = 0;
    int i;

    QueueStart(&p, &model, 0x81, USB_EP_BULK);
    CHECK(CoSubmitSize(0, &p, 45056) == USB_OK && CoSubmit(1, &p) == USB_OK &&
          CoSubmit(2, &p) == USB_OK, "three transfers queued for short");
    for (i = 0; i <= pos; ++i) {
        CHECK(QfakeEhciFetch(&model), "short transfer qTD fetched");
        bytes += QfakeEhciProgress(&model, i == pos ? 19 : 0x7fff);
        QfakeEhciRetire(&model, i == pos, 0);
    }
    QueueRun(&model);
    CoDeferred();
    CHECK(CoDone[0] == 1 && CoActual[0] == bytes && CoStatus[0] == USB_OK &&
          CoDone[1] == 1 && CoActual[1] == 64 && CoDone[2] == 1 && CoActual[2] == 64,
          "alternate link reaches both successors");
    QueueEnd(&p);
}

static void CaseQueueCancelReusedStall(void)
{
    USB_PIPE p;
    QFAKE_EHCI model;
    EQH *q;
    ULONG slot;

    QueueStart(&p, &model, 0x81, USB_EP_BULK);
    q = model.Context;
    CHECK(CoSubmit(0, &p) == USB_OK && CoSubmit(1, &p) == USB_OK &&
          QfakeEhciFetch(&model), "fetch the request that will stall");
    slot = Cox[0].Hc[2];
    QfakeEhciRetire(&model, 0, TOK_HALTED);
    CoDeferred();
    CHECK(CoDone[0] == 1 && CoStatus[0] == USB_ERR_STALL && q->Stopped &&
          model.Qh[3] == q->TdPhys[slot] && !q->Td[slot][2],
          "stalled qTD freed while the overlay still points to it");
    CHECK(CoSubmitSize(2, &p, 45056) == USB_OK && Cox[2].Hc[0] >= 3 &&
          q->SlotNext[Cox[2].Hc[2]] == slot && CoSubmit(3, &p) == USB_OK,
          "later request reuses the stalled slot as an interior qTD");
    CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&p, &CoReq[2]), "mark the request reusing the slot");
    UsbDlWork(Hc);
    CoDeferred();
    CHECK(CoDone[2] == 1 && CoStatus[2] == USB_ERR_ABORTED && !model.Qh[3],
          "cancel returns the reused qTD and clears the stale overlay pointer");
    CHECK(q->Stopped && (model.Qh[6] & TOK_HALTED) && !QfakeEhciFetch(&model) &&
          !CoDone[1] && !CoDone[3], "cancel of reused qTD keeps the stalled overlay halted");
    QueueEnd(&p);
}

static void CaseQueueStall(int reset)
{
    USB_PIPE p;
    QFAKE_EHCI model;

    QueueStart(&p, &model, 0x81, USB_EP_BULK);
    CHECK(CoSubmit(0, &p) == USB_OK && CoSubmit(1, &p) == USB_OK &&
          CoSubmit(2, &p) == USB_OK && QfakeEhciFetch(&model), "stall queue fetched");
    QfakeEhciRetire(&model, 0, TOK_HALTED);
    CoDeferred();
    CHECK(CoDone[0] == 1 && CoStatus[0] == USB_ERR_STALL && CoActual[0] == 0,
          "first-packet STALL completes with STALL");
    if (CoDone[0] != 1) {
        QueueEnd(&p);
        return;
    }
    CHECK(((EQH *)model.Context)->Stopped, "halt with successors sets Stopped");
    CHECK(CoSubmit(3, &p) == USB_OK && !QfakeEhciFetch(&model), "append on Stopped pipe");
    CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&p, &CoReq[1]), "cancel on Stopped pipe");
    UsbDlWork(Hc);
    CoDeferred();
    CHECK(((EQH *)model.Context)->Stopped && !QfakeEhciFetch(&model) &&
          CoDone[2] == 0 && CoDone[3] == 0,
          "partial cancel leaves pipe Stopped");
    if (!((EQH *)model.Context)->Stopped) {
        QueueEnd(&p);
        return;
    }
    CHECK(((EQH *)model.Context)->Refreshes == 0, "real STALL owes no refresh");
    if (reset) {
        UsbResetPipeToggle(&p);
    } else {
        CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&p, &CoReq[2]) &&
              UsbDlXferCancelOne((RDCU_PIPE *)(void *)&p, &CoReq[3]), "cancel the last stopped requests");
        UsbDlWork(Hc);
    }
    CoDeferred();
    CHECK(!((EQH *)model.Context)->Stopped, "empty queue clears Stopped");
    CHECK(CoDone[2] == 1 && CoStatus[2] == USB_ERR_ABORTED &&
          CoDone[3] == 1 && CoStatus[3] == USB_ERR_ABORTED, "reset aborts stopped successors");
    CHECK(CoSubmit(0, &p) == USB_OK && QfakeEhciFetch(&model) &&
          !(model.Qh[6] & TOK_TOGGLE), "reset resumes at DATA0");
    QueueRun(&model);
    CoDeferred();
    QueueEnd(&p);
}

static QFAKE_EHCI *QueueAtOrder;
static ULONG QueueOrderSlot;
static int QueueOrderHits;

static void QueueOrder(volatile RDCU_U32 *Word, RDCU_U32 Value, void *Context)
{
    QFAKE_EHCI *m = QueueAtOrder;
    volatile ULONG *td = QueueMap(m->Context, QueueOrderSlot);
    volatile ULONG *tail, *next;
    ULONG off = 0;
    unsigned i;

    (void)Word;
    (void)Value;
    (void)Context;
    ++QueueOrderHits;
    CHECK(td && td[2] == TOK_HALTED && td[3] == Cox[0].Phys,
          "old dummy body complete and Halted before order barrier");
    tail = td ? QueueMap(m->Context, td[1]) : NULL;
    CHECK(tail && tail[2] == TOK_HALTED && tail[0] == LINK_T &&
          tail[1] == LINK_T, "new dummy and alternate link published before order barrier");
    next = td;
    for (i = 0; i < Cox[0].Hc[0] && next && next != tail; ++i) {
        ULONG length = Cox[0].Length - off;

        if (length > 0x5000)
            length = 0x5000;
        CHECK(next[3] == Cox[0].Phys + off && next[1] == td[1],
              "every qTD body published before activation");
        if (i)
            CHECK((next[2] & (TOK_ACTIVE | TOK_HALTED | TOK_IOC | (0x7fffUL << 16))) ==
                  (TOK_ACTIVE | (length << 16) | ((off + length == Cox[0].Length) ? TOK_IOC : 0)),
                  "every successor qTD token complete before activation");
        off += length;
        next = QueueMap(m->Context, next[0]);
    }
    CHECK(next == tail && off == Cox[0].Length && i <= EHCI_QUEUE_BULK,
          "qTD publication bounded by the pool");
    if (m->Quirks)
        CHECK(QfakeEhciFetch(m) && m->CopiedInactive && (m->Qh[6] & TOK_HALTED),
              "quirky overlay halts when it caches the inactive dummy");
}

static void QueueOrderTerminated(volatile RDCU_U32 *Word, RDCU_U32 Value, void *Context)
{
    QueueOrder(Word, Value, Context);
    QueueAtOrder->Qh[4] = LINK_T;
    QueueAtOrder->Qh[6] &= TOK_TOGGLE;
}

static void CaseQueueSubmitProbe(void)
{
    USB_PIPE p;
    QFAKE_EHCI model;
    EQH *q;
    RDCU_U32 nb = 0;
    int doorbells;

    QueueStart(&p, &model, 0x81, USB_EP_BULK);
    q = model.Context;
    model.Quirks = QFAKE_EHCI_INACTIVE_COPY;
    QueueAtOrder = &model;
    QueueOrderSlot = model.Qh[4];
    doorbells = IaadWrites;
    FhXchgHook = QueueOrderTerminated;
    CHECK(CoSubmit(0, &p) == USB_OK, "terminated overlay submit accepted");
    FhXchgHook = NULL;
    CHECK(q->RefreshOwed && IaadWrites == doorbells,
          "submit detects terminated overlay without a poll or unlink");
    (void)RdcuCoreEhci.CtlWork(Ctl, &nb);
    CHECK(IaadWrites == doorbells + 1, "work performs the refresh owed by submit");
    model.Quirks = 0;
    QueueRun(&model);
    CoDeferred();
    CHECK(CoDone[0] == 1 && CoStatus[0] == USB_OK, "submit-side refresh runs the transfer");
    QueueEnd(&p);
}

static void CaseQueueOrder(unsigned quirks, ULONG length)
{
    USB_PIPE p;
    QFAKE_EHCI model;
    RDCU_U32 nb = 0;
    ULONG body[13];
    volatile ULONG *td;
    unsigned i;
    int doorbells;
    RDCU_DMA_NEED need;

    QueueStart(&p, &model, 0x81, USB_EP_BULK);
    Hc->QueueOk = 0; /* Windows hosts give the core one request per pipe. */
    model.Quirks = quirks;
    QueueAtOrder = &model;
    QueueOrderSlot = model.Qh[4];
    QueueOrderHits = 0;
    doorbells = IaadWrites;
    FhXchgHook = QueueOrder;
    CHECK(CoSubmitSize(0, &p, length) == USB_OK, "transfer activated");
    FhXchgHook = NULL;
    CHECK(QueueOrderHits == 1, "one order barrier publishes the transfer");
    CHECK(RdcuCtlDmaNeed(Ctl, &need) == RDCU_OK &&
          need.PerBulkPipe == EHCI_PIPE_PAGES(EHCI_QUEUE_BULK + 1) &&
          need.PerIntPipe == EHCI_PIPE_PAGES(EHCI_QUEUE_INT + 1),
          "DMA estimate includes queue pools and dummies");
    if (quirks) {
        td = QueueMap(model.Context, QueueOrderSlot);
        for (i = 0; i < 13; ++i)
            body[i] = td[i];
        CHECK(!QfakeEhciFetch(&model), "swallowed dummy blocks hardware until refresh");
        if (quirks & QFAKE_EHCI_HALTED_WRITEBACK) {
            /* EHCI 1.0, 4.10.3: write-back includes the current offset. */
            td[3] = 0;
        }
        CoDeferred();
        CHECK(CoDone[0] == 0 && IaadWrites == doorbells, "poll neither ends the transfer nor unlinks");
        if (!(quirks & QFAKE_EHCI_HALTED_WRITEBACK)) {
            EQH *q = model.Context;

            CHECK(q->ProbeDelay == 2 && !q->RefreshOwed, "first poll records persistence");
            FhAdvanceUs(1000);
            CoDeferred();
            CHECK(!q->RefreshOwed, "one service interval does not owe a refresh");
            (void)RdcuCoreEhci.CtlWork(Ctl, &nb);
            CHECK(IaadWrites == doorbells, "short persistence does not unlink");
            FhAdvanceUs(1000);
            CoDeferred();
            CHECK(q->RefreshOwed, "two service intervals owe a refresh");
        }
        (void)RdcuCoreEhci.CtlWork(Ctl, &nb);
        CHECK(IaadWrites == doorbells + 1, "work refreshes a swallowed dummy once");
        for (i = 0; i < 13; ++i)
            CHECK(td[i] == body[i], "refresh rebuilds the original qTD body");
        CHECK(model.Qh[5] == body[1], "refresh restores overlay Alt");
        model.Quirks = 0;
    }
    QueueRun(&model);
    CoDeferred();
    CHECK(CoDone[0] == 1 && CoActual[0] == length && CoStatus[0] == USB_OK,
          "first qTD runs after publication");
    (void)RdcuCoreEhci.CtlWork(Ctl, &nb);
    CHECK(IaadWrites == doorbells + (quirks != 0), "no spurious refresh after completion");
    QueueEnd(&p);
}

static void CaseQueueMarked(int mask, int progress)
{
    USB_PIPE p;
    QFAKE_EHCI model;
    int i, sleeps;
    int order = 0;

    QueueStart(&p, &model, 0x81, USB_EP_INTERRUPT);
    for (i = 0; i < 3; ++i)
        CHECK(CoSubmit(i, &p) == USB_OK, "marked case enqueued");
    if (progress) {
        CHECK(QfakeEhciFetch(&model), "cancelled current fetched");
        QfakeEhciProgress(&model, 13);
        model.Qh[6] |= TOK_TOGGLE;
    }
    for (i = 0; i < 3; ++i) {
        if (mask & (1 << i))
            CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&p, &CoReq[i]), "mark selected request");
    }
    sleeps = Host.Sleeps;
    UsbDlWork(Hc);
    CHECK(Host.Sleeps == sleeps + 1, "marked periodic cancel sleeps once");
    if (progress)
        CHECK(!(model.Qh[6] & TOK_ACTIVE) && (model.Qh[6] & TOK_TOGGLE),
              "cancelled current overlay reset with toggle kept");
    CoDeferred();
    for (i = 0; i < 3; ++i) {
        if (mask & (1 << i)) {
            CHECK(CoDone[i] == 1 && CoStatus[i] == USB_ERR_ABORTED && CoOrder[i] == ++order,
                  "marked request cancelled exactly once");
        } else {
            CHECK(CoDone[i] == 0, "cancel keeps unmarked requests queued");
        }
    }
    QueueRun(&model);
    CoDeferred();
    for (i = 0; i < 3; ++i) {
        if (!(mask & (1 << i)))
            CHECK(CoDone[i] == 1 && CoStatus[i] == USB_OK && CoActual[i] == 64 &&
                  CoOrder[i] == ++order, "cancel survivors complete in order");
    }
    QueueEnd(&p);
}

static void CaseQueueStop(void)
{
    USB_PIPE p;
    QFAKE_EHCI model;
    EQH *q;
    ULONG token;
    int i, sleeps;

    QueueStart(&p, &model, 0x81, USB_EP_INTERRUPT);
    q = model.Context;
    for (i = 0; i < 3; ++i)
        CHECK(CoSubmit(i, &p) == USB_OK, "stop case enqueued");
    token = q->Td[Cox[0].Hc[2]][2];
    sleeps = Host.Sleeps;
    Host.Cancel = RDCU_CANCEL_STOPPING;
    CHECK(UsbDlXferCancel((RDCU_PIPE *)(void *)&p) == RDCU_E_CANCELLED,
          "cancel word refuses synchronous cancel");
    CHECK(Host.Sleeps == sleeps && q->Td[Cox[0].Hc[2]][2] == token,
          "cancel word leaves hardware untouched");
    CHECK(StopIt(RDCU_FALSE), "stop retires queue");
    CoDeferred();
    for (i = 0; i < 3; ++i)
        CHECK(CoDone[i] == 1 && CoStatus[i] != USB_OK, "stop completes each queued request once");
    UsbClosePipe(&p);
    EndIt();
    NoViolation();
}

static void QueueResumeDuringWait(RDCU_HOST *host, void *context)
{
    QFAKE_EHCI *model = context;

    CHECK(!FhCtlHeld() && !((EQH *)model->Context)->Linked, "unlink wait is outside the lock");
    host->WaitHook = NULL;
    model->Quirks = 0;
    model->Qh[6] = 0;
    CHECK(QfakeEhciFetch(model), "controller fetched the slot before unlink proof");
    CHECK(QfakeEhciProgress(model, 17) == 17, "controller advanced the overlay");
}

static void CaseQueueRefreshRecheck(void)
{
    USB_PIPE p;
    QFAKE_EHCI model;
    EQH *q;
    RDCU_U32 nb = 0;

    QueueStart(&p, &model, 0x81, USB_EP_INTERRUPT);
    q = model.Context;
    CHECK(CoSubmit(0, &p) == USB_OK, "request ready at terminated overlay");
    model.Qh[4] = LINK_T;
    CoDeferred();
    CHECK(q->RefreshOwed && q->Refreshes == 0, "terminated overlay owes work");
    model.Qh[4] = q->TdPhys[Cox[0].Hc[2]];
    Host.WaitHook = QueueResumeDuringWait;
    Host.WaitHookContext = &model;
    (void)RdcuCoreEhci.CtlWork(Ctl, &nb);
    CHECK(FhViolations() == 0, "refresh unlink and waits obey the lock contract");
    CHECK(q->Refreshes == 0 && (model.Qh[6] & TOK_ACTIVE) &&
          ((model.Qh[6] >> 16) & 0x7fff) == 47, "re-check preserves hardware progress");
    QueueRun(&model);
    CoDeferred();
    CHECK(CoDone[0] == 1 && CoActual[0] == 64, "rechecked request completes");
    QueueEnd(&p);
}

/* The work entry's own unlink not proven: it ends the pipe's requests. */
static void CaseQueueRefreshUnproven(void)
{
    USB_PIPE p;
    QFAKE_EHCI model;
    EQH *q;
    RDCU_U32 nb = 0;
    int kicks;

    QueueStart(&p, &model, 0x81, USB_EP_BULK);
    q = model.Context;
    CHECK(CoSubmit(0, &p) == USB_OK, "request ready at terminated overlay");
    model.Qh[4] = LINK_T;
    CoDeferred();
    CHECK(q->RefreshOwed, "terminated overlay owes work");
    DoorbellDead = 1;
    kicks = Host.Kicks;
    (void)RdcuCoreEhci.CtlWork(Ctl, &nb);
    DoorbellDead = 0;
    CHECK(p.Cur == NULL && CoDone[0] == 0, "ended by the work entry, not called back by it");
    CHECK(Host.Kicks > kicks, "the callback of a request the refresh ended is asked for");
    CoDeferred();
    CHECK(CoDone[0] == 1 && CoStatus[0] == USB_ERR_ABORTED, "called back once, aborted");
    QueueEnd(&p);
}

static void CaseQueueSleep(void)
{
    USB_PIPE p;
    QFAKE_EHCI model;
    int bells;
    RDCU_U32 nb = 0;

    QueueStart(&p, &model, 0x81, USB_EP_BULK);
    CHECK(CoSubmit(0, &p) == USB_OK && QfakeEhciFetch(&model), "queue active before suspend");
    CHECK(RdcuCoreEhci.CtlSuspend(Ctl) == RDCU_OK, "queue suspended");
    CHECK(CoSubmit(1, &p) == USB_OK && CoSubmit(2, &p) == USB_OK &&
          p.Tail == &Cox[2] && !p.HeldHead, "suspended queue accepts two appends");
    bells = IaadWrites;
    CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&p, &CoReq[1]), "cancel racing suspended queue");
    CHECK(RdcuCoreEhci.CtlResume(Ctl) == RDCU_OK, "queue resumed");
    (void)RdcuCoreEhci.CtlWork(Ctl, &nb);
    CHECK(IaadWrites <= bells + 1, "cancel used at most the normal doorbell");
    QueueRun(&model);
    CoDeferred();
    CHECK(CoDone[0] == 1 && CoStatus[0] == USB_OK && CoDone[1] == 1 &&
          CoStatus[1] == USB_ERR_ABORTED && CoDone[2] == 1 && CoStatus[2] == USB_OK,
          "resume runs remaining queue in order");
    QueueEnd(&p);
}

static void CaseQueueRetained(void)
{
    USB_PIPE p;
    QFAKE_EHCI model;
    int bells;

    QueueStart(&p, &model, 0x81, USB_EP_BULK);
    CHECK(CoSubmit(0, &p) == USB_OK && SubmitClient(0, &p) == USB_OK &&
          Submit(1, &p, 1) == USB_OK && CoSubmit(1, &p) == USB_OK, "mixed queue backs different pages");
    DoorbellDead = 1;
    bells = IaadWrites;
    CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&p, &CoReq[0]), "cancel with unproved unlink");
    UsbDlWork(Hc);
    CoDeferred();
    CHECK(IaadWrites == bells + 1 && p.HcPriv == NULL &&
          CoDone[0] == 1 && CoStatus[0] == USB_ERR_ABORTED &&
          CoDone[1] == 1 && CoStatus[1] == USB_ERR_ABORTED,
          "failed proof aborts all requests without client pages");
    CHECK(XfDone[0] == 0 && XfDone[1] == 0 && E->Held == &Xf[1] &&
          Host.KeptCount == 1 && Host.KeptXfer[0] == &Rx[0],
          "client pages stay held until halt");
    DoorbellDead = 0;
    CHECK(StopIt(RDCU_FALSE), "halt proved after unlink failed");
    CoDeferred();
    CHECK(XfDone[0] == 0 && XfDone[1] == 1 && XfStatus[1] == USB_ERR_ABORTED,
          "held client receives no callback and internal transfer ends once at halt");
    UsbClosePipe(&p);
    EndIt();
    NoViolation();
}

/* cancelDepth: the requests given when the oldest is cancelled; 0, the
   oldest ends with an error; below 0, with a stall */
static void CaseQueueSplit(int cancelDepth, int full, int drain)
{
    USB_PIPE p;
    QFAKE_EHCI model;
    USB_DEV *hubdev, *d;
    struct _HUB *hub;
    EQH *q;
    USB_PIPE filler[8];
    ULONG seq;
    int i;
    RDCU_U32 nb = 0;

    Fresh("EHCI split queue TT hold", 0x8086, 0x293A);
    CHECK(StartIt() == RDCU_OK, "controller started");
    hubdev = MkCtlDev();
    Hc->RootDev[1] = hubdev;
    Portsc[1] = Portsc[2] = PORT_CCS | PORT_PED | PORT_PP;
    CHECK(hubdev->Ep0.Opened && FhArmHub(hubdev, &hub) != NULL, "translator hub opened");
    d = MkDev(2, USB_SPEED_FULL, 3, hubdev, 1);
    Hc->RootDev[2] = d;
    memset(&p, 0, sizeof(p));
    CHECK(OpenEp(d, &p, 0x81, USB_EP_BULK, 64, 0) == USB_OK, "split bulk pipe opened");
    q = p.HcPriv;
    memset(&model, 0, sizeof(model));
    model.Qh = q->Qh;
    model.Map = QueueMap;
    model.Context = q;
    model.Linked = 1;
    CoCancelFrom = -1;
    CoOrderN = 0;
    seq = Hc->TtSeq;

    if (cancelDepth > 0) {
        Hc->QueueOk = (UCHAR)(cancelDepth > 1);
        CHECK(CoSubmit(0, &p) == USB_OK && QfakeEhciFetch(&model), "split oldest fetched");
        QfakeEhciProgress(&model, 13);
        if (cancelDepth > 1)
            CHECK(CoSubmit(1, &p) == USB_OK, "split survivor queued");
        CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&p, &CoReq[0]), "split oldest marked");
        if (full) {
            OS_IRQL irql = HsLock(Hc);

            memset(filler, 0, sizeof(filler));
            for (i = 0; i < 8; ++i) {
                filler[i].Dev = d;
                filler[i].Type = USB_EP_BULK;
                filler[i].Endpoint = (UCHAR)(i + 2);
                UsbTtClearReport(&filler[i]);
            }
            HsUnlock(Hc, irql);
            CHECK(Hc->TtSeq == seq + 8, "TT clear table filled");
            seq = Hc->TtSeq;
        }
        TtClearRequests = 0;
        CountUnlinkQh = q;
        CountedUnlinks = 0;
        UsbDlWork(Hc);
        CoDeferred();
        CHECK(CountedUnlinks == 1, "split cancel rings one doorbell");
        if (full) {
            CHECK(Hc->TtSeq == seq && !p.TtHold &&
                  (model.Qh[6] & TOK_HALTED) && !QfakeEhciFetch(&model),
                  "full TT table leaves survivors halted");
            if (drain) {
                CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&p, &CoReq[1]),
                      "mark the last survivor while the TT table is full");
                UsbDlWork(Hc);
                CoDeferred();
                CHECK(!q->Depth && CoDone[1] == 1 && CoStatus[1] == USB_ERR_ABORTED &&
                      Hc->TtSeq == seq && !p.TtHold, "queue drains before a TT slot is available");
                CHECK(CoSubmit(2, &p) == USB_OK && q->Depth == 1 && !p.HeldHead,
                      "new split request reaches the drained queue");
                CHECK(q->TtPaused == EHCI_TT_RETRY && (model.Qh[6] & TOK_HALTED) &&
                      !QfakeEhciFetch(&model) && !CoDone[2],
                      "refilled split queue stays halted while the TT table is full");
            }
            DeferOn = ServeConfig = 1;
            (void)RdcuCoreEhci.CtlWork(Ctl, &nb);
            CHECK(Hc->TtSeq == seq + 1 && TtClearRequests == 8 && p.TtHold &&
                  !QfakeEhciFetch(&model) && CountedUnlinks == (drain ? 2 : 1),
                  "draining a full table queues the missing clear without restarting");
            DeferOn = ServeConfig = 0;
        }
        CHECK(CoDone[0] == 1 && CoStatus[0] == USB_ERR_ABORTED &&
              Hc->TtSeq == seq + 1 && p.TtHold == USB_TT_HELD, "split cancel reports TT clear");
        if (!drain)
            CHECK(CoSubmit(2, &p) == USB_OK && p.HeldHead == &Cox[2], "new split request held");
        if (cancelDepth > 1) {
            CHECK((model.Qh[6] & TOK_HALTED) && !(model.Qh[6] & TOK_ACTIVE) &&
                  !QfakeEhciFetch(&model), "split survivor cannot run before TT clear");
        }
        DeferOn = ServeConfig = 1;
        (void)RdcuCoreEhci.CtlWork(Ctl, &nb);
        DeferOn = ServeConfig = 0;
        CHECK(!p.TtHold && !p.HeldHead && Hc->TtSeq == seq + 1, "work sends split TT clear");
        CHECK(TtClearRequests == (full ? 9 : 1) &&
              CountedUnlinks == (cancelDepth > 1 ? 2 : 1) + drain,
              "only survivor resume needs a second doorbell after TT clear");
        CountUnlinkQh = NULL;
        QueueRun(&model);
        CoDeferred();
        CHECK(CoDone[2] == 1 && CoStatus[2] == USB_OK &&
              (cancelDepth == 1 || drain || (CoDone[1] == 1 && CoStatus[1] == USB_OK &&
                                  CoOrder[1] < CoOrder[2])), "split requests run in order after TT clear");
        QueueEnd(&p);
        return;
    }

    CHECK(CoSubmit(0, &p) == USB_OK && CoSubmit(1, &p) == USB_OK &&
          CoSubmit(2, &p) == USB_OK && QfakeEhciFetch(&model), "split queue fetched");
    if (cancelDepth < 0) {
        /* a stall is the device's answer: the translator holds nothing
           (record 0023, section 2) */
        QfakeEhciRetire(&model, 0, TOK_HALTED);
        CoDeferred();
        CHECK(CoDone[0] == 1 && CoStatus[0] == USB_ERR_STALL && q->Stopped, "split stall ends the oldest");
        CHECK(Hc->TtSeq == seq && !p.TtHold, "split stall reports no TT clear");
        CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&p, &CoReq[1]) &&
              UsbDlXferCancelOne((RDCU_PIPE *)(void *)&p, &CoReq[2]), "drain stalled split pipe");
        UsbDlWork(Hc);
        CoDeferred();
        CHECK(!q->Stopped && CoDone[1] == 1 && CoDone[2] == 1, "drain clears stalled split pipe");
        QueueEnd(&p);
        return;
    }
    model.Qh[6] &= ~TOK_CERR3;
    QfakeEhciRetire(&model, 0, TOK_HALTED | TOK_XACT);
    CoDeferred();
    CHECK(CoDone[0] == 1 && CoStatus[0] == USB_ERR_IO && q->Stopped &&
          Hc->TtSeq == seq + 1 && p.TtHold == USB_TT_HELD, "split error reports one TT clear");
    CHECK(CoSubmit(3, &p) == USB_OK && p.HeldHead == &Cox[3] && p.TtHold == USB_TT_HELD,
          "later request held without marking the given queue deferred");

    DeferOn = ServeConfig = 1;
    UsbTtClearSend(Hc, &p);
    DeferOn = ServeConfig = 0;
    CoDeferred();
    CHECK(Hc->TtSeq == seq + 1 && !p.TtHold && !p.HeldHead && p.Tail == &Cox[3] &&
          q->Stopped && !QfakeEhciFetch(&model), "TT clear feeds behind stopped requests");

    CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&p, &CoReq[1]) &&
          UsbDlXferCancelOne((RDCU_PIPE *)(void *)&p, &CoReq[2]) &&
          UsbDlXferCancelOne((RDCU_PIPE *)(void *)&p, &CoReq[3]), "drain stopped split pipe");
    UsbDlWork(Hc);
    CoDeferred();
    CHECK(!q->Stopped && CoDone[1] == 1 && CoDone[2] == 1 && CoDone[3] == 1,
          "drain clears stopped split pipe");
    QueueEnd(&p);
}

static void CaseQueueSingleError(void)
{
    USB_PIPE p;
    QFAKE_EHCI model;
    EQH *q;

    QueueStart(&p, &model, 0x81, USB_EP_BULK);
    q = model.Context;
    Hc->QueueOk = 0; /* Windows hosts give the core one request per pipe. */
    CHECK(CoSubmitSize(0, &p, 45056) == USB_OK && QfakeEhciFetch(&model), "single request fetched");
    CHECK(QfakeEhciProgress(&model, 0x5000) == 0x5000, "first qTD completed");
    QfakeEhciRetire(&model, 0, 0);
    CHECK(QfakeEhciFetch(&model) && QfakeEhciProgress(&model, 512) == 512,
          "failing qTD made partial progress");
    model.Qh[6] &= ~TOK_CERR3;
    QfakeEhciRetire(&model, 0, TOK_HALTED | TOK_XACT);
    CoDeferred();
    CHECK(CoDone[0] == 1 && CoStatus[0] == USB_ERR_IO && !q->Stopped && !q->Refreshes,
          "single error leaves pipe runnable");
    CHECK(CoActual[0] == 0x5000 + 512, "single error counts bytes from the failing qTD");
    CHECK(CoSubmit(1, &p) == USB_OK, "request after single error accepted");
    QueueRun(&model);
    CoDeferred();
    CHECK(CoDone[1] == 1 && CoStatus[1] == USB_OK, "next request succeeds after single error");
    QueueEnd(&p);
}

static void CaseQueueCancelTwice(int retired)
{
    USB_PIPE p;
    QFAKE_EHCI model;
    EQH *q;
    unsigned middle;

    QueueStart(&p, &model, 0x81, USB_EP_BULK);
    q = model.Context;
    CHECK(CoSubmit(0, &p) == USB_OK && CoSubmit(1, &p) == USB_OK &&
          CoSubmit(2, &p) == USB_OK && QfakeEhciFetch(&model), "three requests queued for removal");
    middle = Cox[1].Hc[2];
    CHECK(q->Td[middle][2] & TOK_ACTIVE, "middle slot active before cancellation");
    if (retired) {
        QfakeEhciProgress(&model, 64);
        QfakeEhciRetire(&model, 0, 0);
    }
    CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&p, &CoReq[retired ? 0 : 1]),
          "first removal marked");
    UsbDlWork(Hc);
    CoDeferred();
    if (retired) {
        CHECK(CoDone[0] == 1 && CoStatus[0] == USB_OK && CoActual[0] == 64,
              "cancel harvests an already retired marked request");
    } else {
        CHECK(!(q->Td[middle][2] & TOK_ACTIVE), "cancel frees an inactive qTD");
        CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&p, &CoReq[0]), "predecessor removal marked");
        UsbDlWork(Hc);
        CHECK(model.Qh[4] == q->TdPhys[Cox[2].Hc[2]], "second cancel skips the freed middle slot");
    }
    QueueRun(&model);
    CoDeferred();
    CHECK(CoDone[2] == 1 && CoStatus[2] == USB_OK, "last survivor completes after removal");
    QueueEnd(&p);
}

static void QueueCheckLateMark(RDCU_HOST *host, void *context)
{
    USB_PIPE *p = context;

    host->WaitHook = NULL;
    CHECK(!FhCtlHeld() && p->Cur == &Cox[1] && Cox[1].Busy && !Cox[1].HwOff,
          "late mark stays on hardware until its own unlink");
}

static void QueueLateMark(RDCU_HOST *host, void *context)
{
    USB_PIPE *p = context;

    CHECK(!FhCtlHeld() && Cox[0].HwOff && !Cox[1].HwOff,
          "second cancel injected after the first descriptor removal");
    CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)p, &CoReq[1]), "second cancel mark accepted");
    host->WaitHook = QueueCheckLateMark;
}

static void QueueArmLateMark(RDCU_HOST *host, void *context)
{
    host->WaitHook = NULL;
    FhCtlUnlockHookContext = context;
    FhCtlUnlockHook = QueueLateMark;
}

static void CaseQueueLateMark(void)
{
    USB_PIPE p;
    QFAKE_EHCI model;
    int sleeps;

    QueueStart(&p, &model, 0x81, USB_EP_INTERRUPT);
    CHECK(CoSubmit(0, &p) == USB_OK && CoSubmit(1, &p) == USB_OK &&
          CoSubmit(2, &p) == USB_OK, "late-mark queue built");
    CHECK(UsbDlXferCancelOne((RDCU_PIPE *)(void *)&p, &CoReq[0]), "first cancel mark accepted");
    Host.WaitHook = QueueArmLateMark;
    Host.WaitHookContext = &p;
    sleeps = Host.Sleeps;
    UsbDlWork(Hc);
    CoDeferred();
    CHECK(Host.Sleeps == sleeps + 2 && CoDone[0] == 1 && CoDone[1] == 1 &&
          CoStatus[0] == USB_ERR_ABORTED && CoStatus[1] == USB_ERR_ABORTED && !CoDone[2],
          "late mark requires a second hardware pass");
    QueueRun(&model);
    CoDeferred();
    CHECK(CoDone[2] == 1 && CoStatus[2] == USB_OK, "survivor runs after both cancels");
    QueueEnd(&p);
}

/* In the cancel's wait for the doorbell, the queue head off the schedule:
   the controller finishes the qTD, and the deferred run of its interrupt
   cannot see the queue. */
static void QueueSpentWait(RDCU_HOST *host, void *context)
{
    QFAKE_EHCI *model = context;

    host->WaitHook = Hook;
    QfakeEhciProgress(model, 0x7fff);
    QfakeEhciRetire(model, 0, 0);
    CoDeferred();
    CHECK(CoDone[0] == 0 && Cox[0].Busy, "the interrupt's deferred run passes the unlinked queue");
}

static void CaseQueueEndsInCancel(void)
{
    USB_PIPE p;
    QFAKE_EHCI model;
    int kicks;

    QueueStart(&p, &model, 0x81, USB_EP_INTERRUPT);
    CHECK(CoSubmit(0, &p) == USB_OK && QfakeEhciFetch(&model), "request on the controller");
    CHECK(UsbDlXferCancelRequest((RDCU_PIPE *)(void *)&p) == 1, "request marked");
    kicks = Host.Kicks;
    Host.WaitHook = QueueSpentWait;
    Host.WaitHookContext = &model;
    UsbDlWork(Hc);
    CHECK(Host.WaitHook == Hook && p.Cur == NULL && CoDone[0] == 0, "ended in the cancel, not called back by it");
    Host.WaitHook = Hook;
    Host.WaitHookContext = NULL;
    CHECK(Host.Kicks == kicks + 1, "the callback of a request ended during its cancel is asked for");
    CoDeferred();
    CHECK(CoDone[0] == 1 && CoStatus[0] == USB_OK, "called back once with the controller's status");
    QueueEnd(&p);
}

static ULONG ProbeStalls, WaitLooks, WaitMaximum, MatchAtProbe, CancelAtProbe;
static const char *WaitBound;
static ULONG HaltStalls;

/* Fake host work and deferred contexts. Fail promptly on an unbounded loop. */
static void BoundWaitLook(void)
{
    if (++WaitLooks > WaitMaximum) {
        CHECK(0, WaitBound);
        exit(1);
    }
}

static void BoundWaitSleep(RDCU_HOST *host, void *context)
{
    (void)host;
    (void)context;
    BoundWaitLook();
}

static void BoundWaitStall(RDCU_U32 us, void *context)
{
    (void)context;
    BoundWaitLook();
    if (us == 100)
        HaltStalls++;
    if (us == 50 && ++ProbeStalls == CancelAtProbe)
        Host.Cancel = MatchAtProbe;
}

static ULONG ReadBoundWait(void *context, ULONG reg)
{
    (void)context;
    (void)reg;
    return CancelAtProbe == 0 && MatchAtProbe != 0 &&
           ProbeStalls >= MatchAtProbe;
}

static void ArmWaitFixture(ULONG max, const char *failure)
{
    ProbeStalls = WaitLooks = MatchAtProbe = CancelAtProbe = 0;
    HaltStalls = 0;
    WaitMaximum = max;
    WaitBound = failure;
    Host.WaitHook = BoundWaitSleep;
    FhStallHook = BoundWaitStall;
}

/* Work context. A fixed sample can outlive both elapsed sleeps and stalls. */
static void CaseBoundedStartWaits(void)
{
    RDCU_STATUS status;
    RDCU_U32 start;
    ULONG mode, logLevel = UsbDebugLevel;
    BOOLEAN gone;
    int logs;
    const char *pollBound = "fixed shared poll reaches its count bound";
    const char *haltBound = "fixed cleanup halt reaches its count bound";
    const char *biosBound = "fixed BIOS handoff reaches its count bound";

    static const char *const pollChecks[] = {
        "fixed shared poll reaches its count bound",
        "shared poll accepts a match on its final look",
        "shared poll preserves GONE during verification",
        "shared poll preserves GONE on its final look",
        "fixed shared poll reaches its count bound",
        "shared poll preserves CANCELLED on its final look"
    };

    for (mode = 0; mode < 6; mode++) {
        /* Leave the final-look cancel for the poll itself to observe. */
        RDCU_U32 stallBudget = mode >= 3 ? 100000UL : 0;

        Fresh("fixed shared start poll", 0x8086, 0x293A);
        ArmWaitFixture(550, pollBound);
        Host.PumpPeriodMs = 1;
        FhClockFrozen = 1;
        if (mode == 1)
            MatchAtProbe = 320;
        if (mode == 2 || mode == 3 || mode == 5) {
            CancelAtProbe = mode == 2 ? 1 : 320;
            MatchAtProbe = mode == 5 ? RDCU_CANCEL_STOPPING : RDCU_CANCEL_GONE;
        }
        logs = FhLogLines;
        status = HsPollRegOn(&Host, ReadBoundWait, NULL, 0, 1, 1, 1,
                             stallBudget);
        CHECK(status == ((mode == 0 || mode == 4) ? RDCU_E_TIMEOUT :
                         mode == 1 ? RDCU_OK :
                         mode == 5 ? RDCU_E_CANCELLED : RDCU_E_GONE) &&
              FhLogLines == logs + (mode == 0 || mode == 4) &&
              ProbeStalls == (mode == 2 ? 2UL : 320UL), pollChecks[mode]);
        if (stallBudget != 0) {
            CHECK(Host.Sleeps == 0, "stall budget counts toward the bound");
        } else {
            CHECK(FhStartPeak.StallUs <= RDCU_START_SEG_STALL_US,
                  "qualified shared probe parks within the stall segment");
        }
        RdcuCtlDestroy(Ctl);
        NoViolation();
    }

    Fresh("coarse shared poll across wrap", 0x8086, 0x293A);
    ArmWaitFixture(27000, "coarse poll reaches its elapsed deadline");
    FhSetClock(0xFFFFFFF0UL);
    FhClockStep = 16;
    start = RdcuSvcClockMs();
    logs = FhLogLines;
    status = HsPollRegOn(&Host, ReadBoundWait, NULL, 0, 1, 1, 500, 520000UL);
    CHECK(status == RDCU_E_TIMEOUT && RdcuSvcClockMs() - start == 512 &&
          RdcuSvcClockMs() < start && FhLogLines == logs && ProbeStalls == 0,
          "coarse poll reaches its elapsed deadline");
    RdcuCtlDestroy(Ctl);
    NoViolation();

    for (mode = 0; mode < 2; mode++) {
        Fresh("EHCI cleanup halt", 0x8086, 0x293A);
        HoldStartWait(START_HALT);
        Start.Caps |= RDCU_CAP_SEGMENT_BOUNDED;
        Host.CancelAtSleep = 1;
        Start.ClockResolutionMs = FhClockStep = 16;
        FhClockFrozen = mode == 0;
        ArmWaitFixture(662, haltBound);
        CleanupCapTraces = 0;
        start = RdcuSvcClockMs();
        CHECK(RdcuCtlStart(Ctl, &Start, &Started) == RDCU_E_CANCELLED &&
              Hc->DmaKept && Host.DmaKept == 1 && !Hc->Running &&
              ProbeStalls == 0 && Host.Sleeps == 1,
              "failed start keeps DMA when the halt remains unproved");
        if (mode == 0)
            CHECK(HaltStalls == 661 && RdcuSvcClockMs() == start &&
                  CleanupCapTraces == 1,
                  haltBound);
        else
            CHECK(HaltStalls == 640 && RdcuSvcClockMs() - start == 64 &&
                  CleanupCapTraces == 0,
                  "coarse cleanup halt waits through its elapsed deadline");
        RdcuCtlDestroy(Ctl);
        NoViolation();
    }

    UsbDebugLevel = logLevel;
    for (mode = START_HALT; mode <= START_RUN; mode++) {
        Fresh("fixed EHCI start register wait", 0x8086, 0x293A);
        HoldStartWait(mode);
        Start.Caps |= RDCU_CAP_SEGMENT_BOUNDED;
        Host.PumpPeriodMs = 1;
        FhClockFrozen = 1;
        ArmWaitFixture(2100, "fixed EHCI start register poll terminates");
        logs = FhLogLines;
        CHECK(StartIt() == RDCU_E_IO && ProbeStalls == 320 &&
              Host.Parks >= 160 && FhLogLines > logs,
              "fixed EHCI start register poll terminates");
        if (mode != START_HALT)
            CHECK(FhStartPeak.StallUs <= RDCU_START_SEG_STALL_US,
                  "fixed EHCI start probe stays within its segment");
        RdcuCtlDestroy(Ctl);
        NoViolation();
    }

    UsbDebugLevel = 0;  /* Count only the cap trace. */
    for (mode = 0; mode < 3; mode++) {
        Fresh("fixed EHCI BIOS handoff", 0x8086, 0x293A);
        R73Firmware(1);
        FhPciWriteHook = NULL;
        E->HccParams = Hccp;
        Host.PumpPeriodMs = 1;
        FhClockFrozen = 1;
        ArmWaitFixture(5200, biosBound);
        if (mode != 0) {
            /* Deliver cancellation to the final look after a stall-only probe. */
            Hc->StartPollStallUs = HS_START_POLL_STALL_US;
            CancelAtProbe = 320;
            MatchAtProbe = mode == 1 ? RDCU_CANCEL_STOPPING : RDCU_CANCEL_GONE;
        }
        logs = FhLogLines;
        status = EhciHandoff(E, &gone);
        CHECK(status == (mode == 0 ? USB_OK :
                        mode == 1 ? RDCU_E_CANCELLED : RDCU_E_GONE) &&
              !gone && !!Host.Pci[0x6A] == (mode != 0) &&
              FhLogLines == logs + (mode == 0) && ProbeStalls == 320,
              mode == 0 ? biosBound :
              "fixed BIOS handoff preserves cancellation on its final look");
        if (mode == 0)
            CHECK(FhStartPeak.StallUs <= RDCU_START_SEG_STALL_US,
                  "qualified BIOS handoff probe parks within the stall segment");
        RdcuCtlDestroy(Ctl);
        NoViolation();
    }
    UsbDebugLevel = logLevel;
}

/* Design record 0122: every allocation of a pipe's open failed in turn (kind 0
   the plain memory, 1 the DMA pages): the open refused, nothing kept, the pages
   it took given back to the host; then the open succeeds. */
static int OpenArmed(USB_DEV *dev, const UCHAR *ep, int kind, int n)
{
    static USB_PIPE pipe;
    int mem = FhMemLive, dma = FhDmaLive, left, r;

    memset(&pipe, 0, sizeof(pipe));
    if (kind) {
        FhDmaFailAt = n;
    } else {
        FhMemFailAt = n;
    }
    r = UsbOpenPipe(dev, &pipe, ep);
    left = kind ? FhDmaFailAt : FhMemFailAt;
    FhDmaFailAt = FhMemFailAt = 0;
    if (r != USB_OK) {
        CHECK(left == 0, "refused only for the failed allocation");
        CHECK(FhMemLive == mem && FhDmaLive == dma, "nothing kept, its pages given back");
        return 1;
    }
    UsbClosePipe(&pipe);
    return left == 0;           /* 0: the open has fewer allocations than n */
}

static void TestAllocSweep(void)
{
    static const UCHAR EpBulk[7] = { 7, 5, 0x82, 2, 0, 2, 0 };
    static const UCHAR EpInt[7] = { 7, 5, 0x83, 3, 8, 0, 4 };
    static const UCHAR EpIso[7] = { 7, 5, 0x84, 1, 64, 0, 4 };
    const UCHAR *eps[3];
    int e, kind, n;

    eps[0] = EpBulk;
    eps[1] = EpInt;
    eps[2] = EpIso;
    for (n = 1; n <= 64; n++) {
        int reached = 0;
        for (kind = 0; kind < 2; kind++) {
            RDCU_STATUS s;

            Fresh("each allocation of the start failing", 0x8086, 0x24DD);
            if (kind) {
                FhDmaFailAt = n;
            } else {
                FhMemFailAt = n;
            }
            s = StartIt();
            reached += (kind ? FhDmaFailAt : FhMemFailAt) == 0;
            FhDmaFailAt = FhMemFailAt = 0;
            if (s == RDCU_OK) {
                (void)StopIt(RDCU_FALSE);
            }
            EndIt();
            CHECK(FhMemLive == 0 && FhDmaLive == 0, "a start that failed left nothing");
        }
        if (reached == 0) {
            break;
        }
    }
    CHECK(n > 1 && n <= 64, "the start's allocations were reached");
    for (e = 0; e < 3; e++) {
        for (kind = 0; kind < 2; kind++) {
            USB_DEV *d;

            Fresh("each allocation of a pipe's open failing", 0x8086, 0x24DD);
            CHECK(StartIt() == RDCU_OK, "started");
            d = MkDev(1, USB_SPEED_HIGH, 2, NULL, 0);
            for (n = 1; n <= 1200 && OpenArmed(d, eps[e], kind, n); n++) {
            }
            CHECK(n <= 1200, "the sweep ended");
            d->InUse = 0;
            (void)StopIt(RDCU_FALSE);
            EndIt();
            CHECK(FhMemLive == 0 && FhDmaLive == 0, "destroyed, every page back");
        }
    }
    NoViolation();
}

int main(void)
{
    TestAllocSweep();
    CaseIntxCommand();
    TestLegacyCommandTrace();
    TestIntxBiosRelinquish();
    CaseIntxHostOwned();
    CaseIntxPower();
    TestContractWatch();
    TestReleaseProof();
    TestReleaseHeldHub();
    TestSuspendIrqMask();
    TestResumeIrqEligibility();
    CaseIrqReleased();
    CaseIrqExtraCauses();
    CaseAdvanceDeadline();
    CaseIrqQuiesce();
    CaseIrqFailurePaths();
    CaseIrqUnverifiedMask();
    CaseIrqPartialMask();
    CaseLargeConfig();
    CaseConfigDmaKept(1);
    CaseConfigDmaKept(0);
    TestFirmwareRecord();
    CasePciWriteResults();
    CaseOwnershipWriteFailures();
    CaseNeverAcquired();
    CaseBusyAfterChipFix(CHIP_FIX_FIRST_START);
    CaseBusyAfterChipFix(CHIP_FIX_FIRMWARE_RECLAIM);
    CaseBusyAfterChipFix(CHIP_FIX_OS_STILL_OWNS);
    CaseOwnershipUncounted();
    CasePendingAfterAcquired();
    CaseBusyAfterPendingAssertion();
    CaseOwnershipEdges();
    /* the log's part: the identity, no notes (design record 0060, step 2a) */
    CHECK(RdcuCoreEhci.LogEntries == USB_LOGX_ENTRIES && RdcuCoreEhci.LogPart == EhciCtlLogPart &&
              RdcuCoreEhci.LogClear == UsbCtlLogClear,
          "the table names the part: identity, counters, ports, and the counting clear (record 0072)");
    {
        int wait;
        for (wait = START_HALT; wait <= START_HANDOFF; wait++) {
            CaseStartWaitBound(wait, 0);
            CaseStartWaitBound(wait, 10);
            CaseStartPollCancel(wait, RDCU_CANCEL_STOPPING);
            CaseStartPollCancel(wait, RDCU_CANCEL_GONE);
        }
    }
    CaseLateStart();
    CasePartialStallBudget();
    CaseWindowsStart(1000, 10, 0);
    CaseWindowsStart(3000, 16, 0);
    CaseWindowsStart(1000, 0, 1);
    CaseStartNeed();
    CasePipeNeed();
    CaseQueueDepth(0x81, USB_EP_BULK);
    CaseQueueDepth(0x01, USB_EP_BULK);
    CaseQueueDepth(0x81, USB_EP_INTERRUPT);
    CaseQueueCancel(0);
    CaseQueueCancel(1);
    CaseQueueCancel(2);
    CaseQueueShort(0);
    CaseQueueShort(1);
    CaseQueueShort(2);
    CaseQueueCancelReusedStall();
    CaseQueueStall(0);
    CaseQueueStall(1);
    CaseQueueSplit(-1, 0, 0);
    CaseQueueSplit(0, 0, 0);
    CaseQueueSplit(1, 0, 0);
    CaseQueueSplit(2, 0, 0);
    CaseQueueSplit(2, 1, 0);
    CaseQueueSplit(2, 1, 1);
    CaseQueueCancelTwice(0);
    CaseQueueCancelTwice(1);
    CaseQueueSingleError();
    CaseQueueMarked(1, 0);
    CaseQueueMarked(1, 1);
    CaseQueueMarked(4, 0);
    CaseQueueMarked(5, 0);
    CaseQueueMarked(7, 0);
    CaseQueueStop();
    CaseQueueRetained();
    CaseQueueRefreshRecheck();
    CaseQueueRefreshUnproven();
    CaseQueueSleep();
    CaseQueueLateMark();
    CaseQueueEndsInCancel();
    CaseQueueSubmitProbe();
    CaseQueueOrder(0, 64);
    CaseQueueOrder(0, EHCI_QUEUE_BULK * 0x5000UL);
    CaseQueueOrder(QFAKE_EHCI_INACTIVE_COPY, 45056);
    CaseQueueOrder(QFAKE_EHCI_INACTIVE_COPY | QFAKE_EHCI_HALTED_WRITEBACK, 45056);
    CaseQueueOrder(QFAKE_EHCI_INACTIVE_COPY | QFAKE_EHCI_HALTED_WRITEBACK, 64);
    CaseCancelledMaskKeep();
    CaseCreate();
    CaseLife();
    CaseTwoStarts();
    CaseResetUnderLock();
    CaseSteps();
    CaseStartNoMemory();
    CaseStartPower();
    CaseStartSleep(SS_HANDOFF, RDCU_CANCEL_STOPPING);
    CaseStartSleep(SS_HANDOFF, RDCU_CANCEL_GONE);
    CaseStartSleep(SS_CONFIG, RDCU_CANCEL_STOPPING);
    CaseStartSleep(SS_CONFIG, RDCU_CANCEL_GONE);
    CaseStartSleep(SS_POWER, RDCU_CANCEL_STOPPING);
    CaseStartSleep(SS_POWER, RDCU_CANCEL_GONE);
    CaseSmbus();
    CaseDoorbell();
    CasePending();
    CaseRetireProven();
    CaseRetireUnproven();
    CaseRetireUnprovenFull();
    CaseKept();
    CaseMtt();
    CaseHalt();
    CaseDoorbellHalt();
    CaseSleepFrame();
    CaseSleep();
    CasePortReset();
    CasePortSleeps(RDCU_CANCEL_STOPPING);
    CasePortSleeps(RDCU_CANCEL_GONE);
    CaseResumeSleep(2);
    CaseResumeSleep(3);
    CaseControlCancelled(RDCU_CANCEL_STOPPING);
    CaseControlCancelled(RDCU_CANCEL_GONE);
    CaseRWait(0);
    CaseRWait(1);
    {
        int w;
        for (w = PL_DOORBELL; w <= PL_SUSPHALT; w++) {
            CasePLoop(w, 0);
            CasePLoop(w, 1);
        }
    }
    CaseUnlinkRemoved();
    CaseRegUsersRace();
    CaseRaces();
    CaseIso();
    CaseIsoGrants();
    CaseIsoFallback();
    CaseIsoSharedPool();
    CaseIsoCamera();
    CaseIsoPacked();
    CaseIsoLegacyLimits();
    CaseIsoSparse();
    CaseIsoPaired();
    CaseIsoCancelPoll();
    CaseIsoCancelFull();
    CaseIsoRefusedKept();
    CaseIsoDeepLap();
    CaseIsoSleepLoss();
    CaseCancelStorms();
    CaseCancelOne();
    CaseBoundedStartWaits();
    printf("test_ehci_ct: %d checks, %d failure(s)\n", Checks, Fails);
    return Fails != 0 ? 1 : 0;
}
