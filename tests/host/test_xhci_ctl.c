/*
 * test_xhci_ctl.c - host test of the xHCI core's pre-pass, stop, close,
 * release and start (design record 0039, its commits 3 to 5:
 * src/xhci/xhci_ctl.c), on a fake host that records the order of
 * what the core does and the locks it holds:
 *
 * - the recovery's admission: each word that refuses it (not requested,
 *   not failed, unreadable, the window refused, suspended, not powered,
 *   mode 4 barred, the attempts spent, a retry's leave), the all-ones
 *   deferral, the pacing after a failure, the window's refusal and its
 *   latch;
 * - a recovered run: the poller revoked before and granted after, the
 *   start generation advanced, the request taken; the continuations (a
 *   reset settled then rerun, Bus Master Enable put back then rerun, a
 *   restore refused, three at most); a failed run asked again, and the
 *   latch once the attempts are spent;
 * - no gate: the test holds the power gate across every call, each host
 *   step finds it held, and the core takes none;
 * - the terminal release, once;
 * - the containment: its admission, the all-ones interval on the
 *   tolerance clock, the proof (Bus Master Enable cleared and read back
 *   clear; a Command read of all ones, or a read-back still set, no
 *   proof), and without a proof the retention before the drain and before
 *   the first hold; each record of a device held once, its
 *   request's transfer (the record's Client, its Context here the record)
 *   told by the next deferred run, the controller lock not held at the
 *   notice;
 * - the backstop asking a deferred run; a failed resume;
 * - the stop: record 0006's steps 1 to 3 as recorded calls (the
 *   controller's timers shut, called again while a callback runs, before
 *   the poller; revoked, closed and contained before the disable; the
 *   disable with no lock held; RDCU_STEP_HALTED after the halt and before
 *   the first drop, inside the gate, the drop outside it; staging's drain
 *   and then its timers last; the table left open); proven, not proven
 *   (the retention before the halted step and before the first hold, the
 *   records held and told by a deferred run after the stop, none told
 *   from it), staging on (parked requests released, nothing held), gone
 *   with the fence made and refused, no windows mapped;
 * - the close: the table closed and the close's word set, no kick after
 *   it, no hold;
 * - the release: the completions before the tells, the tells before the
 *   start's end, RdcuSvcKeptDone once, then staging and the memory; after
 *   a failed start no completion and no kept notice;
 * - the start: its first step (the extension zeroed, the quirks' defaults,
 *   the kept queue and the last start's words, the generation kept); a
 *   start that succeeds (the poller opened, each step point once in
 *   order, the reset after the first, the values, STARTED before the
 *   second, the enable after it with no lock held and before admission,
 *   the sampler and the clock, admission last), polled (no enable); each
 *   failure in turn (refused before the reset, the init refused with its
 *   stop proven and not proven, refused before the enable), each followed
 *   by the handshake: the poller closed, the controller's timers shut and
 *   staging's admission closed inside the entry, no memory freed and the
 *   table left open there, no stop, then the close and the release with
 *   no completion and no kept notice.
 *
 * xhci_ctl.c is built in this unit (XHCI_CTL_C_PATH names it, so that an
 * altered copy can be built in its place), with the pure tolerance rules
 * of xhci_tol.c and record 0038's helper linked; every other call it makes
 * is a stub here.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>
#include "xhci_msg4ctl.h"

#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif

/* An altered copy that takes the host's power gate calls this. */
void HcdPowerGateEnter(void *hc);

#ifndef XHCI_CTL_C_PATH
#define XHCI_CTL_C_PATH "../../src/xhci/xhci_ctl.c"
#endif
#include XHCI_CTL_C_PATH

static int Fails;
static const char *Case = "";

#define CHECK(cond, what) \
    do { if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The fake host's record ---------------------------------------- */

#define EV_REVOKE   1
#define EV_CONTAIN  2
#define EV_GRANT    3
#define EV_RECOVER  4
#define EV_KEEP     5
#define EV_ENUM     6
#define EV_KICK     7
#define EV_TELL     8
#define EV_COUNTERS 9
#define EV_LOST     10
#define EV_LOOK     11
#define EV_POLLPASS 12
#define EV_RETRYSTEP 13
#define EV_INVALIDATE 14
#define EV_HEALTH   15
#define EV_SHUT_CTL 16
#define EV_RETRYSTOP 17
#define EV_POLLCLOSE 18
#define EV_DISABLE  19
#define EV_STOPCTL  20
#define EV_FAILCLOSED 21
#define EV_HALTED   22
#define EV_DROP     23
#define EV_PARKCLOSE 24
#define EV_STAGEDRAIN 25
#define EV_SHUT_STAGE 26
#define EV_TCLOSE   27
#define EV_DEFERRED 28
#define EV_STAGENOTES 29
#define EV_WIDECLOSE 30
#define EV_STAGECLOSE 31
#define EV_DMACLOSE 32
#define EV_BMOFF    33
#define EV_KEPTDONE 34
#define EV_POLLOPEN 35
#define EV_BEFORE_RESET 36
#define EV_CMDINIT  37
#define EV_INIT     38
#define EV_VALUES   39
#define EV_BEFORE_ENABLE 40
#define EV_ENABLE   41
#define EV_FRAME    42
#define EV_TOLCLOCK 43
/* The host's own readings and objects of staging after the core's (record
 * 0047, slice 8). */
#define EV_MAX      256

static int Ev[EV_MAX];
static int EvCount;

static void seq(int e)
{
    if (EvCount < EV_MAX)
        Ev[EvCount] = e;
    EvCount++;
}

static int pos(int e)
{
    int i;
    for (i = 0; i < EvCount && i < EV_MAX; i++)
        if (Ev[i] == e)
            return i;
    return -1;
}

static int count(int e)
{
    int i, n = 0;
    for (i = 0; i < EvCount && i < EV_MAX; i++)
        if (Ev[i] == e)
            n++;
    return n;
}

static XHCI_CORE Core;
static int HostToken;
static int LockHeld;
static int LockFaults;      /* a ...Locked stub reached without the lock */
static int GateHeld;
static int GateFaults;      /* a host step reached without the gate */
static int GateTaken;       /* the core took the gate itself */

/* scripted answers */
static ULONG Powered, Present, Msg4Barred, Msg4Lost;
static ULONG RetryTried, RetryUsbsts, RetryDefers;
static ULONG RecoverAnswer[8];
static int RecoverCalls;
static int RecoverUnderLock;
static ULONG Usbsts, Usbcmd;
static ULONG ResetClearsAfter;  /* sleeps after which HCRST reads clear */
static ULONG Sleeps;
static ULONG CancelWord, DelayCalls, DelayMs;
static USHORT PciCmd;
static int PciDead, PciStuck;
static ULONG IsoAsked, IsoIsolated;
static ULONG HealthEscalate;
static ULONG DrainAdmitted, RingPending;
static ULONG Msg4Live, Msg4Watched, Msg4Served, RestartAtKick;
static int Msg4Losses;

/* counts */
static int Resets, Charges, Masks, Attempts, SuspDowns, AsmFlows;
static int EndRecovered, EndLatched, Ends;
static int Invalidates;
static ULONG InvalidateStopped;
static int WhyRecords, ReportsFailed, ReportsUnderLock;
static int Kicks, Tells, TellsUnderLock, KeptDones, Keeps, KeepsUnderLock;
static void *TellContext[16];
static int ContainProof;
static int Stray;
/* The engine's software retirement of a record the hold cannot keep (xhci_xferio.c, design record 0061, step 2), as the engine does it: the record to the done list. Controller lock held. */
VOID HcdIoRetireLocked(PXHCI_CORE hc, PHCD_XFER x)
{
    x->CancelRequested = 1;
    x->State = HCD_XFER_DONE;
    InsertTailList(&hc->DoneList, &x->Link);
}

static PHCD_USB_DEVICE ContainDev;

static void gate(void)
{
    if (!GateHeld)
        GateFaults++;
}

static void locked(void)
{
    if (!LockHeld)
        LockFaults++;
}

void HcdPowerGateEnter(void *hc)
{
    (void)hc;
    GateTaken++;
}

/* ---- The controller lock and the contract's lock ------------------- */

VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql)
{
    (void)ext;
    *oldIrql = 0;
    if (LockHeld)
        LockFaults++;
    LockHeld = 1;
}

VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql)
{
    (void)ext;
    (void)oldIrql;
    if (!LockHeld)
        LockFaults++;
    LockHeld = 0;
}

RDCU_TOKEN RdcuSvcCtlLock(RDCU_HOST *host)
{
    (void)host;
    if (LockHeld)
        LockFaults++;
    LockHeld = 1;
    return 0;
}

void RdcuSvcCtlUnlock(RDCU_HOST *host, RDCU_TOKEN token)
{
    (void)host;
    (void)token;
    LockHeld = 0;
}

/* ---- The contract's services record 0038's helper calls ------------ */

void RdcuSvcKick(RDCU_HOST *host)
{
    CHECK(host == (RDCU_HOST *)&HostToken, "the kick names the host");
    Kicks++;
    seq(EV_KICK);
    if (Msg4Watched || Msg4Served) {
        CHECK(!LockHeld, "the mode-4 backstop kick runs unlocked");
    }
    if (RestartAtKick) {
        HcdMsg4JudgeRestart(&Core);
    }
}

void RdcuSvcXferKept(RDCU_HOST *host, RDCU_XFER *xfer)
{
    (void)host;
    if (Tells < 16)
        TellContext[Tells] = xfer->Context;
    Tells++;
    if (LockHeld)
        TellsUnderLock++;
    CHECK(xfer->Status == RDCU_E_KEPT, "a told transfer reads kept");
    seq(EV_TELL);
}

void RdcuSvcKeptDone(RDCU_HOST *host)
{
    (void)host;
    KeptDones++;
    seq(EV_KEPTDONE);
}

/* ---- The core's own calls ------------------------------------------ */

ULONG XhciControllerHealthPoll(PXHCI_EXTENSION ext)
{
    (void)ext;
    if (LockHeld)
        LockFaults++;
    seq(EV_HEALTH);
    return HealthEscalate;
}

VOID XhciRequestControllerResetWhy(PXHCI_EXTENSION ext, ULONG reason,
                                   ULONG slot, ULONG extra)
{
    (void)ext;
    (void)slot;
    (void)extra;
    CHECK(reason == XHCI_WHY_HEALTH, "the health poll's reason");
    Resets++;
}

ULONG XhciRecoverController(PXHCI_EXTENSION ext)
{
    ULONG a;

    (void)ext;
    gate();
    if (LockHeld)
        RecoverUnderLock++;
    a = RecoverCalls < 8 ? RecoverAnswer[RecoverCalls] : XHCI_RECOVER_REFUSED;
    RecoverCalls++;
    seq(EV_RECOVER);
    if (a == XHCI_RECOVER_RESET_BUSY) {
        Usbcmd = XHCI_USBCMD_HCRST;
        Sleeps = 0;
    }
    return a;
}

VOID XhciRecoverCharge(PXHCI_EXTENSION ext, ULONG step, ULONG status)
{
    (void)step;
    (void)status;
    ext->RecoveryFailuresConsecutive++;
    Charges++;
}

VOID XhciMaskInterrupts(PXHCI_EXTENSION ext)
{
    (void)ext;
    locked();
    Masks++;
}

ULONG XhciReadOp(PXHCI_EXTENSION ext, ULONG opOffset)
{
    (void)ext;
    return opOffset == XHCI_OP_USBCMD ? Usbcmd : Usbsts;
}

MPSTATUS XhciReadPciConfig(PXHCI_EXTENSION ext, ULONG offset, PVOID buffer,
                           ULONG length)
{
    (void)ext;
    (void)offset;
    (void)length;
    if (LockHeld)
        LockFaults++;
    *(USHORT *)buffer = PciDead ? (USHORT)0xFFFFU : PciCmd;
    return MP_STATUS_SUCCESS;
}

MPSTATUS XhciWritePciConfig(PXHCI_EXTENSION ext, ULONG offset, PVOID buffer,
                            ULONG length)
{
    (void)ext;
    (void)offset;
    (void)length;
    if (!PciDead && !PciStuck)
        PciCmd = *(USHORT *)buffer;
    return MP_STATUS_SUCCESS;
}

VOID HcdSvcWaitMs(PXHCI_EXTENSION ext, ULONG milliseconds)
{
    (void)ext;
    (void)RdcuSvcSleep((RDCU_HOST *)Core.Host, milliseconds);
}

RDCU_U32 RdcuSvcSleep(RDCU_HOST *host, RDCU_U32 ms)
{
    (void)host;
    (void)ms;
    if (LockHeld)
        LockFaults++;
    Sleeps++;
    if (CancelWord != RDCU_CANCEL_NONE)
        return RDCU_WAIT_CANCELLED;
    if (Sleeps >= ResetClearsAfter)
        Usbcmd = 0;
    return RDCU_WAIT_ELAPSED;
}

void HcdSuspDelay(RDCU_HOST *host, RDCU_U32 ms)
{
    CHECK(host == (RDCU_HOST *)Core.Host && !LockHeld && ms == 1,
          "the host's unlocked 1 ms delay seam");
    DelayCalls++;
    DelayMs += ms;
}

VOID XhciSlotInvalidateAll(PXHCI_EXTENSION ext, ULONG controllerStopped)
{
    (void)ext;
    locked();
    Invalidates++;
    InvalidateStopped = controllerStopped;
    seq(EV_INVALIDATE);
}

ULONG XhciEventRingPending(const XHCI_EVENT_RING *ring)
{
    (void)ring;
    locked();
    return RingPending;
}

VOID XhciLogNote(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)ext;
    (void)label;
    (void)value;
}

VOID XhciLogNoteLocked(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)ext;
    (void)label;
    (void)value;
    locked();
}

VOID HcdQuirkAsmFlow(PXHCI_CORE hc)
{
    (void)hc;
    if (LockHeld)
        LockFaults++;
    AsmFlows++;
}

ULONG HcdRetryDefersLocked(PXHCI_EXTENSION ext)
{
    (void)ext;
    locked();
    return RetryDefers;
}

VOID HcdRetryAttemptLocked(PXHCI_EXTENSION ext)
{
    (void)ext;
    locked();
    Attempts++;
}

VOID HcdSvcDmaNotStopped(PXHCI_EXTENSION ext)
{
    (void)ext;
    if (LockHeld)
        KeepsUnderLock++;
    Core.CommonBufferPinned = 1;
    Keeps++;
    seq(EV_KEEP);
}

VOID HcdSvcRecordWhyLocked(PXHCI_EXTENSION ext, ULONG reason, ULONG slot,
                           ULONG port, ULONG extra, ULONG begins)
{
    (void)ext;
    (void)slot;
    (void)port;
    (void)extra;
    (void)begins;
    locked();
    CHECK(reason == XHCI_WHY_RESUME_FAILED, "the failed resume's reason");
    WhyRecords++;
}

VOID HcdSvcReportFailed(PVOID host, ULONG reason, const XHCI_RESET_REC *place)
{
    (void)place;
    CHECK(host == (PVOID)&HostToken, "the notice names the host");
    CHECK(reason == XHCI_WHY_RESUME_FAILED, "the notice's reason");
    if (LockHeld)
        ReportsUnderLock++;
    ReportsFailed++;
}

PHCD_PIPE hcdStreamAt(PHCD_PIPE pipe, ULONG id)
{
    (void)pipe;
    (void)id;
    return NULL;
}

/* ---- The host's words and steps (the interim seam) ----------------- */

ULONG HcdCtlPowered(struct _HCD_CONTROLLER *hc) { (void)hc; return Powered; }
ULONG HcdCtlPresent(struct _HCD_CONTROLLER *hc) { (void)hc; return Present; }
ULONG HcdCtlMsg4Barred(struct _HCD_CONTROLLER *hc) { (void)hc; return Msg4Barred; }
ULONG HcdCtlMsg4Lost(struct _HCD_CONTROLLER *hc) { (void)hc; return Msg4Lost; }

VOID XhciCountersPoll(PXHCI_CORE hc) { (void)hc; gate(); seq(EV_COUNTERS); }
VOID HcdMsg4LostThread(struct _HCD_CONTROLLER *hc) { (void)hc; gate(); seq(EV_LOST); }
VOID HcdMsg4Look(struct _HCD_CONTROLLER *hc) { (void)hc; gate(); seq(EV_LOOK); }
/* The poller's entries are the core's own since record 0034, step 4
 * (xhci_poller.c), stubbed here as the host's were: this test reads the
 * order the pre-pass, the stop and the release call them in. */
VOID HcdPollThreadPass(PXHCI_CORE hc) { (void)hc; gate(); seq(EV_POLLPASS); }
VOID XhciRetryThreadStep(PXHCI_CORE hc) { (void)hc; gate(); seq(EV_RETRYSTEP); }

ULONG XhciRetryCommitLocked(PXHCI_CORE hc, PULONG usbsts)
{
    (void)hc;
    locked();
    *usbsts = RetryUsbsts;
    return RetryTried;
}

VOID XhciRetryRecoverEndLocked(PXHCI_CORE hc, ULONG recovered,
                              ULONG latched)
{
    (void)hc;
    locked();
    Ends++;
    EndRecovered += recovered ? 1 : 0;
    EndLatched += latched ? 1 : 0;
}

VOID XhciSuspControllerDownLocked(PXHCI_CORE hc) { (void)hc; locked(); SuspDowns++; }
VOID HcdPollRevoke(PXHCI_CORE hc) { (void)hc; gate(); seq(EV_REVOKE); }
ULONG HcdPollContain(PXHCI_CORE hc) { (void)hc; gate(); seq(EV_CONTAIN); return 1; }
VOID HcdPollGrant(PXHCI_CORE hc) { (void)hc; gate(); seq(EV_GRANT); }
ULONG HcdMsg4Live(struct _HCD_CONTROLLER *hc) { (void)hc; gate(); return Msg4Live; }

ULONG HcdCtlIsoProof(struct _HCD_CONTROLLER *hc, PULONG asked)
{
    (void)hc;
    *asked = IsoAsked;
    return IsoAsked ? IsoIsolated : 0UL;
}

/* The enumeration's drain, as the moved enumeration makes it (the core's,
 * xhci_enumctl.c, since record 0050's pair 4, called core to core with the
 * core's state): with no proof, every device kept, its records held from
 * the drain (HcdIoDeviceDrain's kept branch). */
static ULONG EnumNotCore;

VOID HcdEnumContain(PXHCI_CORE hc, ULONG proof)
{
    if (hc != &Core)
        EnumNotCore++;
    gate();
    if (LockHeld)
        LockFaults++;
    ContainProof = (int)proof;
    seq(EV_ENUM);
    if (!proof && ContainDev != NULL)
        (void)XhciCtlHoldDevice(&Core, ContainDev);
}

ULONG HcdCtlDrainAdmitted(struct _HCD_CONTROLLER *hc) { (void)hc; locked(); return DrainAdmitted; }
ULONG HcdMsg4WatchedLocked(struct _HCD_CONTROLLER *hc) { (void)hc; locked(); return Msg4Watched; }
ULONG HcdMsg4ServedLocked(struct _HCD_CONTROLLER *hc) { (void)hc; locked(); return Msg4Watched || Msg4Served; }
VOID HcdCtlMsg4LostStranded(struct _HCD_CONTROLLER *hc)
{
    (void)hc;
    CHECK(!LockHeld, "mode-4 loss published unlocked");
    Msg4Losses++;
}

/* ---- The stop, the close and the release (record 0039, commit 4) ---- */

static ULONG Mapped, StopProven, ShutBusy;
static RDCU_STATUS StepAnswer[4];
static RDCU_STATUS BmAnswer;
static int DisableUnderLock, DropUnderGate, Steps, StepUnderGate;
static int TimersClosed;
static PHCD_USB_DEVICE DropDev;

ULONG XhciTimersShut(PXHCI_TIMERS t, ULONG mask)
{
    (void)t;
    seq(mask == XHCI_TIMERS_CONTROLLER ? EV_SHUT_CTL : EV_SHUT_STAGE);
    if (LockHeld)
        LockFaults++;
    if (ShutBusy != 0) {
        ShutBusy--;
        return 1;
    }
    return 0;
}

VOID XhciTimersClose(PXHCI_TIMERS t)
{
    (void)t;
    TimersClosed++;
    seq(EV_TCLOSE);
}

ULONG XhciControllerUpdateFlags(PXHCI_EXTENSION ext, ULONG clearMask,
                                ULONG setMask)
{
    ULONG old;

    old = ext->Flags;
    ext->Flags = (ext->Flags & ~clearMask) | setMask;
    return old;
}

VOID XhciDisableInterrupts(PXHCI_EXTENSION ext)
{
    (void)ext;
    if (LockHeld)
        DisableUnderLock++;
    seq(EV_DISABLE);
}

ULONG XhciStopController(PXHCI_EXTENSION ext)
{
    (void)ext;
    seq(EV_STOPCTL);
    return StopProven;
}

VOID XhciFailClosedDma(PXHCI_EXTENSION ext)
{
    seq(EV_FAILCLOSED);
    HcdSvcDmaNotStopped(ext);
}

VOID HcdRetryStop(PXHCI_EXTENSION ext)
{
    (void)ext;
    seq(EV_RETRYSTOP);
}

RDCU_U32 RdcuSvcAtomicXchg(volatile RDCU_U32 *p, RDCU_U32 value)
{
    RDCU_U32 old;

    old = *p;
    *p = value;
    return old;
}

/* No live PCI function in this controller orchestration suite. */
RDCU_STATUS RdcuSvcPciRead(RDCU_HOST *host, RDCU_U32 offset, void *value,
                           RDCU_U32 bytes, RDCU_U32 *moved)
{
    (void)host;
    (void)offset;
    (void)value;
    (void)bytes;
    *moved = 0;
    return RDCU_E_IO;
}

RDCU_STATUS RdcuSvcBusMasterOff(RDCU_HOST *host)
{
    (void)host;
    seq(EV_BMOFF);
    return BmAnswer;
}

/* The host's halted step lets its power gate go, as the bus driver's
 * does. */
RDCU_STATUS RdcuSvcCtlStep(RDCU_HOST *host, RDCU_U32 step)
{
    (void)host;
    Steps++;
    if (LockHeld)
        LockFaults++;
    if (step == RDCU_STEP_HALTED) {
        if (GateHeld)
            StepUnderGate++;
        seq(EV_HALTED);
        GateHeld = 0;
    } else {
        seq(step == RDCU_STEP_BEFORE_RESET ? EV_BEFORE_RESET : EV_BEFORE_ENABLE);
    }
    return step < 4UL ? StepAnswer[step] : RDCU_E_PARAM;
}

ULONG HcdCtlWindowsMapped(struct _HCD_CONTROLLER *hc) { (void)hc; return Mapped; }
VOID HcdPollClose(PXHCI_CORE hc) { (void)hc; seq(EV_POLLCLOSE); }

/* The enumeration's drop, as the bus driver's drain makes it: a device on
 * kept memory with staging off and no fence keeps its records, each held
 * from the drain (HcdIoDeviceDrain's kept branch). */
VOID HcdEnumDrop(PXHCI_CORE hc)
{
    if (hc != &Core)
        EnumNotCore++;
    if (GateHeld)
        DropUnderGate++;
    seq(EV_DROP);
    if (DropDev != NULL && Core.CommonBufferPinned && !Core.Staging &&
        !Core.StopFenced)
        (void)XhciCtlHoldDevice(&Core, DropDev);
}

ULONG HcdIoParkCloseAll(struct _HCD_CONTROLLER *hc) { (void)hc; seq(EV_PARKCLOSE); return 0; }
/* Staging's drain, readings and close are the core's (record 0047, slice
 * 8), the host's readings and close of its own after them. */
/* Context: work, no lock held. Record the drain before delivery closes. */
VOID XhciStageDrain(PXHCI_CORE hc)
{
    CHECK(LockHeld == 0 && !hc->CtlClosed, "staging drains with delivery open");
    hc->StageClosed = 1;
    hc->StageDeferredClosed = 1;
    seq(EV_STAGEDRAIN);
}
VOID XhciStageNotes(PXHCI_CORE hc) { (void)hc; seq(EV_STAGENOTES); }
VOID XhciStageClose(PXHCI_CORE hc) { (void)hc; seq(EV_STAGECLOSE); }
ULONG XhciXferWideClose(PXHCI_CORE hc) { (void)hc; seq(EV_WIDECLOSE); return 0; }
VOID HcdDmaClose(struct _HCD_CONTROLLER *hc) { (void)hc; seq(EV_DMACLOSE); }
VOID HcdIoDeferred(struct _HCD_CONTROLLER *hc) { (void)hc; seq(EV_DEFERRED); }

/* The host's end of the kept queue, as the bus driver makes it once no
 * completion pass or tell of its own can run beside it. */
VOID HcdCtlKeptEnd(struct _HCD_CONTROLLER *hc)
{
    (void)hc;
    if (LockHeld)
        LockFaults++;
    RdcuKeptEnd(&Core.Kept, (RDCU_HOST *)&HostToken);
}

/* ---- The start (record 0039, commit 5) ------------------------------ */

static MPSTATUS InitAnswer;
static int EnableUnderLock, EnableAdmitted, EnableNotStarted;
static int QuirkDefaults;

static ULONG OpenRole, Opens;
VOID HcdPollOpen(PXHCI_CORE hc, ULONG role)
{
    (void)hc;
    OpenRole = role;
    Opens++;
    seq(EV_POLLOPEN);
}
VOID HcdCtlStartValues(struct _HCD_CONTROLLER *hc) { (void)hc; seq(EV_VALUES); }

VOID XhciCommandInit(PXHCI_EXTENSION ext)
{
    (void)ext;
    seq(EV_CMDINIT);
}

MPSTATUS XhciInitController(PXHCI_EXTENSION ext, PUSBPORT_RESOURCES resources)
{
    (void)resources;
    seq(EV_INIT);
    if (InitAnswer != MP_STATUS_SUCCESS) {
        ext->InitStep = 7;
        ext->InitStatus = 0x1234;
    } else {
        ext->Flags |= XHCI_EXT_FLAG_INITIALIZED;
    }
    return InitAnswer;
}

VOID XhciEnableInterrupts(PXHCI_EXTENSION ext)
{
    if (LockHeld)
        EnableUnderLock++;
    if (Core.CtlAdmitted)
        EnableAdmitted++;
    if ((ext->Flags & XHCI_EXT_FLAG_STARTED) == 0)
        EnableNotStarted++;
    seq(EV_ENABLE);
}

VOID XhciLogNoteAddress(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)ext;
    (void)label;
    (void)value;
}

VOID XhciFrameTimerStart(PXHCI_CORE hc) { (void)hc; seq(EV_FRAME); }
VOID XhciTolClockStart(PXHCI_CORE hc) { (void)hc; seq(EV_TOLCLOCK); }

VOID HcdQuirkStartBegin(PXHCI_EXTENSION ext)
{
    (void)ext;
    QuirkDefaults++;
}

/* ---- Set-up --------------------------------------------------------- */

static HCD_USB_DEVICE Dev;
static HCD_PIPE Pipe2;
/* Each record's request transfer, as the host gives one at every claim
 * (record 0047, slice 6): a hold queues the record's Client, whose Context
 * names the fake host's request, here the record itself. */
static RDCU_XFER DevClients[HCD_PIPE_XFERS];
static RDCU_XFER Pipe2Clients[HCD_PIPE_XFERS];

static void reset(void)
{
    PXHCI_EXTENSION ext;
    ULONG i;

    memset(&Core, 0, sizeof(Core));
    Core.Host = &HostToken;
    ext = &Core.Hc;
    ext->Tol.Stats.Tolerance = 1;
    ext->Flags = XHCI_EXT_FLAG_STARTED | XHCI_EXT_FLAG_INITIALIZED;
    RdcuKeptReset(&Core.Kept);
    memset(Ev, 0, sizeof(Ev));
    EvCount = 0;
    LockHeld = 0;
    LockFaults = 0;
    GateHeld = 1;
    GateFaults = 0;
    GateTaken = 0;
    Powered = 1;
    Present = 1;
    Msg4Barred = 0;
    Msg4Lost = 0;
    Msg4Live = Msg4Watched = Msg4Served = RestartAtKick = 0;
    Msg4Losses = 0;
    RetryTried = 0;
    RetryUsbsts = 0;
    RetryDefers = 0;
    memset(RecoverAnswer, 0, sizeof(RecoverAnswer));
    RecoverCalls = 0;
    RecoverUnderLock = 0;
    Usbsts = 0;
    Usbcmd = 0;
    ResetClearsAfter = 3;
    Sleeps = 0;
    PciCmd = (USHORT)(0x0002U | XHCI_PCI_COMMAND_BME);
    PciDead = 0;
    PciStuck = 0;
    IsoAsked = 0;
    IsoIsolated = 0;
    HealthEscalate = 0;
    DrainAdmitted = 0;
    RingPending = 0;
    Resets = Charges = Masks = Attempts = SuspDowns = AsmFlows = 0;
    EndRecovered = EndLatched = Ends = 0;
    Invalidates = 0;
    InvalidateStopped = 0;
    WhyRecords = ReportsFailed = ReportsUnderLock = 0;
    Kicks = Tells = TellsUnderLock = KeptDones = Keeps = KeepsUnderLock = 0;
    memset(TellContext, 0, sizeof(TellContext));
    ContainProof = -1;
    Stray = 0;
    ContainDev = NULL;
    memset(&Dev, 0, sizeof(Dev));
    memset(&Pipe2, 0, sizeof(Pipe2));
    memset(DevClients, 0, sizeof(DevClients));
    memset(Pipe2Clients, 0, sizeof(Pipe2Clients));
    for (i = 0; i < HCD_PIPE_XFERS; i++) {
        Dev.Ep0Pipe.Xfers[i].Client = &DevClients[i];
        DevClients[i].Context = &Dev.Ep0Pipe.Xfers[i];
        Pipe2.Xfers[i].Client = &Pipe2Clients[i];
        Pipe2Clients[i].Context = &Pipe2.Xfers[i];
    }
    Mapped = 1;
    StopProven = 1;
    ShutBusy = 0;
    memset(StepAnswer, 0, sizeof(StepAnswer));
    BmAnswer = RDCU_OK;
    InitAnswer = MP_STATUS_SUCCESS;
    EnableUnderLock = EnableAdmitted = EnableNotStarted = 0;
    QuirkDefaults = 0;
    DisableUnderLock = DropUnderGate = Steps = StepUnderGate = 0;
    TimersClosed = 0;
    DropDev = NULL;
    Core.Hc.ResourceBase = 0x1000;
}

/* A controller that asks a recovery. */
static void failed(void)
{
    Core.Hc.ControllerFailed = 1;
    Core.Hc.RecoveryRequested = 1;
}

static void pass(void)
{
    XhciCtlPrePass(&Core);
}

static void clean(void)
{
    CHECK(GateFaults == 0, "every host step found the gate held");
    CHECK(GateTaken == 0, "the core took no gate");
    CHECK(LockFaults == 0, "the controller lock as the seam says");
    CHECK(LockHeld == 0, "no lock left held");
    CHECK(RecoverUnderLock == 0, "the recovery called with no lock held");
}

/* ---- The recovery's admission -------------------------------------- */

static void refused(const char *name, int which)
{
    Case = name;
    reset();
    failed();
    switch (which) {
    case 0: Core.Hc.RecoveryRequested = 0; break;
    case 1: Core.Hc.ControllerFailed = 0; break;
    case 2: Core.Hc.Tol.Unreadable = 1; break;
    case 3: Core.Hc.Tol.Window.Refused = 1; break;
    case 4: Core.Hc.Flags |= XHCI_EXT_FLAG_SUSPENDED; break;
    case 5: Powered = 0; break;
    case 6: Msg4Barred = 1; break;
    case 7: Core.Hc.RecoveryFailuresConsecutive = XHCI_RECOVERY_MAX_ATTEMPTS; break;
    case 8: RetryDefers = 1; break;
    }
    pass();
    CHECK(RecoverCalls == 0, "no recovery begun");
    CHECK(count(EV_REVOKE) == 0, "the poller not revoked");
    CHECK(Core.TolStartGen == 0, "the generation unchanged");
    CHECK(Core.Hc.Tol.Window.Count == 0, "the window not charged");
    CHECK(which == 0 || Core.Hc.RecoveryRequested == 1, "the request left owed");
    clean();
}

static void caseAdmission(void)
{
    refused("not requested", 0);
    refused("not failed", 1);
    refused("unreadable", 2);
    refused("window refused before", 3);
    refused("suspended", 4);
    refused("not powered", 5);
    refused("mode 4 barred", 6);
    refused("attempts spent", 7);
    refused("a retry's leave defers", 8);
}

static void caseDeferral(void)
{
    Case = "the all-ones deferral";
    reset();
    failed();
    Usbsts = 0xFFFFFFFFUL;
    pass();
    CHECK(RecoverCalls == 0, "deferred while all ones and the containment admitted");
    CHECK(Core.Hc.RecoveryRequested == 1, "left owed");
    CHECK(Core.Hc.Tol.Window.Count == 0, "uncharged");
    clean();

    Case = "the all-ones deferral, a try's read";
    reset();
    failed();
    RetryTried = 1;
    RetryUsbsts = 0xFFFFFFFFUL;
    pass();
    CHECK(RecoverCalls == 0, "deferred on the try's own read");
    clean();
}

static void casePacing(void)
{
    Case = "the pacing";
    reset();
    failed();
    Core.Hc.RecoveryFailuresConsecutive = 1;
    Core.Hc.RecoveryFailTick = 10;
    Core.Hc.Tol.Clock = 11;
    pass();
    CHECK(RecoverCalls == 0, "inside the gap: not begun");
    CHECK(Core.Hc.Tol.Stats.RecoverPaced == 1, "counted as paced");
    CHECK(Core.Hc.RecoveryRequested == 1, "left owed");
    Core.Hc.Tol.Clock = 10 + XHCI_TOL_RECOVER_GAP_TICKS;
    RecoverAnswer[0] = XHCI_RECOVER_RECOVERED;
    pass();
    CHECK(RecoverCalls == 1, "past the gap: begun");
    clean();
}

static void caseWindow(void)
{
    int i;

    Case = "the window refused";
    reset();
    for (i = 0; i < (int)XHCI_TOL_RECOVERIES; i++) {
        failed();
        RecoverAnswer[RecoverCalls] = XHCI_RECOVER_RECOVERED;
        pass();
    }
    CHECK(RecoverCalls == (int)XHCI_TOL_RECOVERIES, "three begun");
    CHECK(Core.Hc.Tol.Window.Count == XHCI_TOL_RECOVERIES, "each charged once");
    Ends = EndLatched = 0;
    failed();
    pass();
    CHECK(RecoverCalls == (int)XHCI_TOL_RECOVERIES, "a fourth not begun");
    CHECK(Core.Hc.Tol.Window.Refused == 1, "the latch set");
    CHECK(Core.Hc.Tol.Stats.WindowRefused == 1, "counted");
    CHECK(Ends == 1 && EndLatched == 1, "the retry's burst ended latched");
    CHECK(Core.Hc.RecoveryRequested == 0, "the request dropped");
    clean();
}

/* ---- A recovered run and the continuations ------------------------- */

static void caseRecovered(void)
{
    Case = "a recovered run";
    reset();
    Msg4Live = 1;
    failed();
    RecoverAnswer[0] = XHCI_RECOVER_RECOVERED;
    pass();
    CHECK(RecoverCalls == 1, "one call");
    CHECK(pos(EV_REVOKE) >= 0 && pos(EV_REVOKE) < pos(EV_RECOVER), "the poller revoked before");
    CHECK(pos(EV_CONTAIN) >= 0 && pos(EV_CONTAIN) < pos(EV_RECOVER), "its retirement contained before");
    CHECK(pos(EV_GRANT) > pos(EV_RECOVER), "the poller granted after");
    CHECK(Core.TolStartGen == 1, "the generation advanced");
    CHECK(Core.Hc.RecoveryRequested == 0, "the request taken");
    CHECK(Core.Hc.Tol.Window.Count == 1, "charged once");
    CHECK(Attempts == 1 && SuspDowns == 1 && Core.Msg4JudgeGen == 1,
          "the live but unwatched recovery advances the judge generation");
    CHECK(AsmFlows == 1, "the ASMedia write after");
    CHECK(Ends == 1 && EndRecovered == 1 && EndLatched == 0, "the burst ended recovered");
    clean();
}

static void caseContinuations(void)
{
    Case = "a reset settled, then rerun";
    reset();
    failed();
    RecoverAnswer[0] = XHCI_RECOVER_RESET_BUSY;
    RecoverAnswer[1] = XHCI_RECOVER_RECOVERED;
    pass();
    CHECK(RecoverCalls == 2, "rerun once");
    CHECK(Sleeps >= 3, "the settle slept");
    CHECK(Core.Hc.Tol.Stats.ResetSettles == 1, "one settle");
    CHECK(Core.Hc.Tol.Stats.RecoverReruns == 1, "one rerun");
    CHECK(Core.Hc.Tol.Window.Count == 1, "the window charged once");
    CHECK(Core.TolStartGen == 2, "the generation advanced for the rerun");
    CHECK(count(EV_GRANT) == 1, "granted after the rerun");
    clean();

    Case = "Bus Master Enable put back";
    reset();
    failed();
    Core.Hc.BusMasterCleared = 1;
    PciCmd = 0x0002U;
    RecoverAnswer[0] = XHCI_RECOVER_BME_RESTORE;
    RecoverAnswer[1] = XHCI_RECOVER_RECOVERED;
    pass();
    CHECK(RecoverCalls == 2, "rerun once");
    CHECK((PciCmd & XHCI_PCI_COMMAND_BME) != 0, "the bit set");
    CHECK(Core.Hc.BusMasterCleared == 0, "the mark cleared");
    CHECK(count(EV_GRANT) == 1, "granted");
    clean();

    Case = "a restore refused";
    reset();
    failed();
    Core.Hc.BusMasterCleared = 1;
    PciCmd = 0x0002U;
    PciStuck = 1;
    RecoverAnswer[0] = XHCI_RECOVER_BME_RESTORE;
    RecoverAnswer[1] = XHCI_RECOVER_RECOVERED;
    pass();
    CHECK(RecoverCalls == 1, "no rerun");
    CHECK(Charges == 1, "charged once");
    CHECK(count(EV_GRANT) == 0, "not granted");
    CHECK(Core.Hc.RecoveryRequested == 1, "asked again");
    clean();

    Case = "three continuations at most";
    reset();
    failed();
    ResetClearsAfter = 0;
    RecoverAnswer[0] = XHCI_RECOVER_RESET_BUSY;
    RecoverAnswer[1] = XHCI_RECOVER_RESET_BUSY;
    RecoverAnswer[2] = XHCI_RECOVER_RESET_BUSY;
    RecoverAnswer[3] = XHCI_RECOVER_RESET_BUSY;
    RecoverAnswer[4] = XHCI_RECOVER_RECOVERED;
    pass();
    CHECK(RecoverCalls == 4, "the first and three reruns");
    CHECK(Charges == 1, "unfinished: charged once");
    CHECK(count(EV_GRANT) == 0, "not granted");
    CHECK(Core.Hc.Tol.Window.Count == 1, "the window charged once");
    clean();
}

static void caseFailures(void)
{
    int i;

    Case = "failures asked again, then latched";
    reset();
    for (i = 0; i < (int)XHCI_RECOVERY_MAX_ATTEMPTS; i++) {
        if (i == 0)
            failed();
        Core.Hc.Tol.Clock += XHCI_TOL_RECOVER_GAP_TICKS;
        RecoverAnswer[RecoverCalls] = XHCI_RECOVER_RESET_BUSY;
        ResetClearsAfter = 1000000UL;
        Usbcmd = XHCI_USBCMD_HCRST;
        pass();
        if (i + 1 < (int)XHCI_RECOVERY_MAX_ATTEMPTS)
            CHECK(Core.Hc.RecoveryRequested == 1, "asked again");
    }
    CHECK(Core.Hc.RecoveryFailuresConsecutive == XHCI_RECOVERY_MAX_ATTEMPTS, "each charged");
    CHECK(Core.Hc.RecoveryRequested == 0, "not asked once spent");
    CHECK(EndLatched == 1, "the burst latched");
    CHECK(count(EV_GRANT) == 0, "never granted");
    CHECK(Core.Hc.RecoveryFailTick == Core.Hc.Tol.Clock, "the failure stamped");
    clean();
}

/* ---- The pre-pass's order and the terminal release ----------------- */

static void caseOrder(void)
{
    Case = "the pre-pass's order";
    reset();
    HealthEscalate = 1;
    pass();
    CHECK(Resets == 1, "the health poll's escalation requested");
    CHECK(Core.Hc.CheckCallbacks == 1, "counted");
    CHECK(pos(EV_HEALTH) < pos(EV_COUNTERS) && pos(EV_COUNTERS) < pos(EV_LOST) &&
          pos(EV_LOST) < pos(EV_LOOK) && pos(EV_LOOK) < pos(EV_POLLPASS) &&
          pos(EV_POLLPASS) < pos(EV_RETRYSTEP), "hcdPoll's order");
    clean();

    Case = "not started: no health poll";
    reset();
    Core.Hc.Flags = 0;
    pass();
    CHECK(count(EV_HEALTH) == 0, "no health poll");
    CHECK(count(EV_COUNTERS) == 1 && count(EV_RETRYSTEP) == 1, "the rest runs");
    clean();
}

static void caseTerminal(void)
{
    Case = "the terminal release once";
    reset();
    Core.Hc.ControllerFailed = 1;
    Core.Hc.RecoveryFailuresConsecutive = XHCI_RECOVERY_MAX_ATTEMPTS;
    Core.SlotDevice[1] = &Dev;
    Core.Hc.SavedStateValid = 1;
    Usbsts = XHCI_USBSTS_HCH;
    pass();
    CHECK(Invalidates == 1 && InvalidateStopped == 1, "invalidated, the halt its proof");
    CHECK(Core.TerminalReleased == 1, "marked");
    CHECK(Core.Hc.SavedStateValid == 0, "no image restored over it");
    pass();
    CHECK(Invalidates == 1, "once per lifetime");
    clean();

    Case = "the terminal release, not powered";
    reset();
    Core.Hc.ControllerFailed = 1;
    Core.Hc.RecoveryFailuresConsecutive = XHCI_RECOVERY_MAX_ATTEMPTS;
    Core.SlotDevice[1] = &Dev;
    Powered = 0;
    pass();
    CHECK(Invalidates == 0, "not released");
    clean();
}

/* ---- The containment ------------------------------------------------ */

static void deadFor(int ticks)
{
    int i;
    for (i = 0; i <= ticks; i++) {
        pass();
        Core.Hc.Tol.Clock++;
    }
}

static void caseContainProof(void)
{
    Case = "contained, proven";
    reset();
    Usbsts = 0xFFFFFFFFUL;
    pass();
    CHECK(Core.Hc.Tol.Dead.Armed == 1 && Core.Hc.Tol.Stats.DeadEpisodes == 1, "stamped");
    CHECK(Core.Hc.ControllerFailed == 0, "not yet");
    Core.Hc.Tol.Clock += XHCI_TOL_CONTAIN_TICKS;
    pass();
    CHECK(Core.Hc.ControllerFailed == 1 && Core.Hc.Tol.Unreadable == XHCI_TOL_CONTAINED_UNREADABLE,
          "latched failed and unreadable");
    CHECK(Masks == 1, "masked");
    CHECK((PciCmd & XHCI_PCI_COMMAND_BME) == 0 && Core.Hc.BusMasterCleared == 1, "the bit cleared");
    CHECK(ContainProof == 1, "drained as proven");
    CHECK(Keeps == 0, "no retention");
    CHECK(Core.Hc.Tol.Stats.Contained == XHCI_TOL_CONTAIN_RELEASED, "released");
    Core.Hc.Tol.Clock += XHCI_TOL_CONTAIN_TICKS;
    pass();
    CHECK(count(EV_ENUM) == 1, "once per lifetime");
    clean();

    Case = "an interval not reached";
    reset();
    Usbsts = 0xFFFFFFFFUL;
    pass();
    Core.Hc.Tol.Clock += XHCI_TOL_CONTAIN_TICKS - 1;
    pass();
    CHECK(Core.Hc.ControllerFailed == 0, "not contained");
    Usbsts = 0;
    pass();
    CHECK(Core.Hc.Tol.Dead.Armed == 0, "a good read clears the stamp");
    clean();

    Case = "the containment not admitted";
    reset();
    Usbsts = 0xFFFFFFFFUL;
    Present = 0;
    deadFor((int)XHCI_TOL_CONTAIN_TICKS + 1);
    CHECK(count(EV_ENUM) == 0, "not contained when not present");
    clean();

    Case = "the tunnel's proof";
    reset();
    Usbsts = 0xFFFFFFFFUL;
    PciStuck = 1;
    IsoAsked = 1;
    IsoIsolated = 1;
    deadFor((int)XHCI_TOL_CONTAIN_TICKS);
    CHECK(ContainProof == 1, "proven by the tunnel");
    CHECK(Core.Hc.Tol.Stats.Contained == XHCI_TOL_CONTAIN_TUNNEL, "the tunnel's");
    clean();
}

static void noProof(const char *name, int dead)
{
    PHCD_XFER a, b, c;

    Case = name;
    reset();
    Usbsts = 0xFFFFFFFFUL;
    if (dead)
        PciDead = 1;
    else
        PciStuck = 1;
    Dev.Ep0Pipe.XferCount = 2;
    Dev.Ep0Pipe.Xfers[0].State = HCD_XFER_ON_RING;
    Dev.Ep0Pipe.Xfers[1].State = HCD_XFER_FREE;
    Pipe2.XferCount = 2;
    Pipe2.Xfers[0].State = HCD_XFER_HELD;
    Pipe2.Xfers[1].State = HCD_XFER_MAPPING;
    Dev.Pipes[2] = &Pipe2;
    ContainDev = &Dev;
    a = &Dev.Ep0Pipe.Xfers[0];
    b = &Pipe2.Xfers[0];
    c = &Pipe2.Xfers[1];
    deadFor((int)XHCI_TOL_CONTAIN_TICKS);
    CHECK(ContainProof == 0, "drained unproven");
    CHECK(Keeps == 1 && KeepsUnderLock == 0, "the retention, no lock held");
    CHECK(pos(EV_KEEP) >= 0 && pos(EV_KEEP) < pos(EV_ENUM), "the retention before the drain");
    CHECK(pos(EV_KICK) > pos(EV_KEEP), "the retention before the first hold");
    CHECK(Kicks == 1, "the first hold asked one deferred run");
    CHECK(Core.Kept.Held == 3, "three records held");
    CHECK(Core.Hc.Tol.Stats.Contained == XHCI_TOL_CONTAIN_PINNED, "pinned");
    CHECK(XhciCtlHoldDevice(&Core, &Dev) == 0, "a second drain holds nothing");
    CHECK(Core.Kept.Held == 3, "still three");
    CHECK(Tells == 0, "nothing told before the deferred run");
    RdcuKeptTell(&Core.Kept, (RDCU_HOST *)&HostToken);
    CHECK(Tells == 3, "each told once by the deferred run");
    CHECK(TellsUnderLock == 0, "no lock held at the notice");
    CHECK(TellContext[0] == (void *)a && TellContext[1] == (void *)b &&
          TellContext[2] == (void *)c, "each told with its record, in the order held");
    clean();
}

static void caseContainNoProof(void)
{
    noProof("no proof: a read of all ones", 1);
    noProof("no proof: read back still set", 0);
}

/* ---- The backstop and a failed resume ------------------------------ */

static void caseBackstop(void)
{
    Case = "the backstop";
    reset();
    GateHeld = 0;
    DrainAdmitted = 1;
    RingPending = 1;
    XhciCtlBackstopTick(&Core);
    CHECK(Kicks == 0, "first sight only stamps");
    Core.Hc.Tol.Clock += XHCI_TOL_BACKSTOP_TICKS;
    XhciCtlBackstopTick(&Core);
    CHECK(Kicks == 1, "a stranded event asks one deferred run");
    CHECK(Core.Hc.Tol.Stats.BackstopDrains == 1, "counted");
    RingPending = 0;
    Core.Hc.Tol.Clock += XHCI_TOL_BACKSTOP_TICKS;
    XhciCtlBackstopTick(&Core);
    CHECK(Kicks == 1, "nothing pending, nothing asked");
    CHECK(Stray == 0, "mode 4 not reached unwatched");
    CHECK(LockFaults == 0 && LockHeld == 0, "the lock as the seam says");
}

static void caseMode4Backstop(void)
{
    ULONG i, lost;
    XHCI_LOCK_WORD saved;

    Case = "mode-4 query release, kick race and unlocked loss";
    reset();
    GateHeld = 0;
    Core.Hc.Tol.Stats.Tolerance = 0;
    DrainAdmitted = RingPending = 1;
    XhciCtlBackstopTick(&Core);
    Core.Hc.Tol.Clock += XHCI_TOL_BACKSTOP_TICKS;
    XhciCtlBackstopTick(&Core);
    CHECK(Kicks == 0, "tolerance off and no mode-4 route: no kick");

    Msg4Served = 1;
    XhciCtlBackstopTick(&Core);
    Core.Hc.Tol.Clock += XHCI_TOL_BACKSTOP_TICKS - 1;
    XhciCtlBackstopTick(&Core);
    CHECK(Kicks == 0, "the query-released route still gives delivery four ticks");
    Core.Hc.Tol.Clock++;
    XhciCtlBackstopTick(&Core);
    CHECK(Kicks == 1 && Core.Counters.Msg4Stranded == 0,
          "query-released mode serves the ring without charging the judge");

    Msg4Served = 0;
    Msg4Watched = 1;
    RestartAtKick = 1;
    Core.Hc.EventRing.Dequeue++;
    XhciCtlBackstopTick(&Core);
    Core.Hc.Tol.Clock += XHCI_TOL_BACKSTOP_TICKS;
    XhciCtlBackstopTick(&Core);
    CHECK(Kicks == 2 && Core.Msg4JudgeGen == 1 && Core.Counters.Msg4Stranded == 0,
          "a reset inside the unlocked kick invalidates the watched observation");

    RestartAtKick = 0;
    for (i = 0; i < XHCI_MSG4_STRANDED_LIMIT; i++) {
        Core.Hc.EventRing.Dequeue++;
        XhciCtlBackstopTick(&Core);
        Core.Hc.Tol.Clock += XHCI_TOL_BACKSTOP_TICKS;
        XhciCtlBackstopTick(&Core);
    }
    CHECK(Kicks == 10 && Core.Counters.Msg4Stranded == 8 && Msg4Losses == 1,
          "eight stranded observations with matching generations report loss");
    CHECK(LockFaults == 0 && LockHeld == 0, "kick, judge and loss holds balance");

    reset();
    GateHeld = 0;
    Msg4Watched = 1;
    XhciControllerLockAcquire(&Core.Hc, &saved);
    for (i = 0; i < XHCI_MSG4_STRANDED_LIMIT; i++) {
        Core.Hc.EventsTotal++;
        HcdMsg4DrainLocked(&Core, &lost);
    }
    XhciControllerLockRelease(&Core.Hc, saved);
    XhciCtlBackstopTick(&Core);
    CHECK(Msg4Losses == 0, "an armed run still has its grace tick");
    Core.Hc.Tol.Clock++;
    XhciCtlBackstopTick(&Core);
    XhciCtlBackstopTick(&Core);
    CHECK(Msg4Losses == 1 && Kicks == 0,
          "the backstop publishes deadline loss once without a kick");
    CHECK(LockFaults == 0 && LockHeld == 0, "tick and loss holds balance");
}

static void caseResumeFailed(void)
{
    Case = "a failed resume";
    reset();
    GateHeld = 0;
    XhciCtlResumeFailed(&Core);
    CHECK(Core.Hc.ControllerFailed == 1 && Core.Hc.RecoveryRequested == 1, "failed, asked");
    CHECK(WhyRecords == 1, "the reason recorded under the lock");
    CHECK(ReportsFailed == 1 && ReportsUnderLock == 0, "the host told, no lock held");
    CHECK(LockFaults == 0 && LockHeld == 0, "the lock released");
}

/* ---- The stop, the close and the release ---------------------------- */

/* A device with two records in use on its default pipe. */
static void stopDevice(void)
{
    Dev.Ep0Pipe.XferCount = 2;
    Dev.Ep0Pipe.Xfers[0].State = HCD_XFER_ON_RING;
    Dev.Ep0Pipe.Xfers[1].State = HCD_XFER_HELD;
    DropDev = &Dev;
}

static void stopOrder(void)
{
    CHECK(pos(EV_SHUT_CTL) >= 0 && pos(EV_SHUT_CTL) < pos(EV_RETRYSTOP), "the controller's timers shut first");
    CHECK(pos(EV_RETRYSTOP) < pos(EV_REVOKE), "the retry's burst ended before the poller");
    CHECK(pos(EV_REVOKE) < pos(EV_POLLCLOSE) && pos(EV_POLLCLOSE) < pos(EV_CONTAIN), "revoked, closed, contained");
    CHECK(pos(EV_CONTAIN) < pos(EV_HALTED), "the poller before the halt's step");
    CHECK(pos(EV_HALTED) < pos(EV_DROP), "the halted step before the first drop");
    CHECK(pos(EV_DROP) < pos(EV_STAGEDRAIN), "the devices before staging's drain");
    CHECK(pos(EV_STAGEDRAIN) < pos(EV_SHUT_STAGE), "staging's timers shut after its drain");
    CHECK(count(EV_TCLOSE) == 0, "the table left open by the stop");
    CHECK(Steps == 1 && StepUnderGate == 1, "the halted step once, inside the gate");
    CHECK(DropUnderGate == 0, "the gate let go before the devices go");
    CHECK(Core.StageClosed == 1, "staging's admission closed");
    CHECK((Core.Hc.Flags & (XHCI_EXT_FLAG_STARTED | XHCI_EXT_FLAG_INITIALIZED)) == 0, "the flags cleared");
    CHECK(Tells == 0, "no kept transfer told from the stop");
    CHECK(LockFaults == 0 && LockHeld == 0, "no lock left held");
}

static void caseStopProven(void)
{
    ULONG proven;

    Case = "the stop, proven";
    reset();
    ShutBusy = 2;
    stopDevice();
    proven = XhciCtlStop(&Core, 0);
    CHECK(proven == 1, "proven");
    stopOrder();
    CHECK(count(EV_SHUT_CTL) == 3, "the shut called again until no callback runs");
    CHECK(pos(EV_CONTAIN) < pos(EV_DISABLE) && pos(EV_DISABLE) < pos(EV_STOPCTL), "disabled, then stopped");
    CHECK(pos(EV_STOPCTL) < pos(EV_HALTED), "the halt before its step");
    CHECK(DisableUnderLock == 0, "the disable with no lock held");
    CHECK(count(EV_FAILCLOSED) == 0 && Keeps == 0, "nothing kept");
    CHECK(Kicks == 0 && Core.Kept.Held == 0, "nothing held");
}

static void caseStopUnproven(void)
{
    ULONG proven;

    Case = "the stop, not proven";
    reset();
    StopProven = 0;
    stopDevice();
    proven = XhciCtlStop(&Core, 0);
    CHECK(proven == 0, "not proven");
    stopOrder();
    CHECK(count(EV_FAILCLOSED) == 1 && Keeps == 1, "the retention once");
    CHECK(pos(EV_KEEP) < pos(EV_HALTED), "the retention before the halted step");
    CHECK(Core.Kept.Held == 2 && Kicks == 1, "both records held, one deferred run asked");
    CHECK(pos(EV_KEEP) < pos(EV_KICK), "the retention before the first hold");
    /* A deferred run between the stop and the close tells them. */
    RdcuKeptTell(&Core.Kept, (RDCU_HOST *)&HostToken);
    CHECK(Tells == 2 && TellsUnderLock == 0, "told by the deferred run, no lock held");
    CHECK(TellContext[0] == (void *)&Dev.Ep0Pipe.Xfers[0], "the record its own Context");
}

static void caseStopStaged(void)
{
    Case = "the stop, not proven, staging on";
    reset();
    StopProven = 0;
    Core.Staging = 1;
    stopDevice();
    (void)XhciCtlStop(&Core, 0);
    CHECK(count(EV_PARKCLOSE) == 1 && pos(EV_DROP) < pos(EV_PARKCLOSE), "parked requests released after the drop");
    CHECK(Core.Kept.Held == 0, "nothing held: the core's own memory carried them");
}

static void caseStopGone(void)
{
    ULONG proven;

    Case = "the stop, gone, fenced";
    reset();
    stopDevice();
    proven = XhciCtlStop(&Core, 1);
    CHECK(proven == 0, "gone is no proof");
    CHECK(Keeps == 1 && pos(EV_KEEP) < pos(EV_BMOFF), "the retention, then the fence");
    CHECK(count(EV_BMOFF) == 1 && Core.StopFenced == 1, "fenced once");
    CHECK(Core.Kept.Held == 0, "fenced: the transfers end, none held");
    CHECK(pos(EV_BMOFF) < pos(EV_HALTED), "the fence before the halted step");

    Case = "the stop, gone, the fence refused";
    reset();
    BmAnswer = RDCU_E_NOT_SUPPLIED;
    stopDevice();
    proven = XhciCtlStop(&Core, 1);
    CHECK(proven == 0 && Keeps == 1 && Core.StopFenced == 0, "kept, not fenced");
    CHECK(Core.Kept.Held == 2, "held as an unproven stop holds");
}

static void caseStopUnmapped(void)
{
    ULONG proven;

    Case = "the stop, no windows mapped";
    reset();
    Mapped = 0;
    proven = XhciCtlStop(&Core, 0);
    CHECK(proven == 1, "nothing ran, nothing kept");
    CHECK(count(EV_DISABLE) == 0 && count(EV_STOPCTL) == 0, "the controller not touched");
    CHECK(count(EV_HALTED) == 1 && count(EV_DROP) == 1, "the host's step and the drop still made");
}

static void caseClose(void)
{
    int kicks;

    Case = "the close";
    reset();
    StopProven = 0;
    stopDevice();
    (void)XhciCtlStop(&Core, 0);
    GateHeld = 0;
    XhciCtlClose(&Core);
    CHECK(TimersClosed == 1 && Core.CtlClosed == 1, "the table closed and the close's word set");
    kicks = Kicks;
    DrainAdmitted = 1;
    RingPending = 1;
    XhciCtlBackstopTick(&Core);
    XhciCtlBackstopTick(&Core);
    CHECK(Kicks == kicks, "no kick asked after the close");
    LockHeld = 1;
    CHECK(XhciCtlHoldLocked(&Core, &Dev.Ep0Pipe.Xfers[0]) == 0, "no hold after the close");
    LockHeld = 0;
}

static void caseRelease(void)
{
    Case = "the release after a start that opened admission";
    reset();
    StopProven = 0;
    stopDevice();
    Core.CtlAdmitted = 1;
    (void)XhciCtlStop(&Core, 0);
    XhciCtlClose(&Core);
    EvCount = 0;
    XhciCtlRelease(&Core);
    CHECK(count(EV_DEFERRED) == 1 && pos(EV_DEFERRED) < pos(EV_TELL), "the completions before the tells");
    CHECK(Tells == 2 && pos(EV_TELL) < pos(EV_KEPTDONE), "the tells before the start's end");
    CHECK(KeptDones == 1, "RdcuSvcKeptDone once");
    CHECK(pos(EV_KEPTDONE) < pos(EV_STAGENOTES), "the end before staging's close");
    CHECK(pos(EV_STAGENOTES) < pos(EV_WIDECLOSE) && pos(EV_WIDECLOSE) < pos(EV_STAGECLOSE) &&
          pos(EV_STAGECLOSE) < pos(EV_DMACLOSE), "staging closed, then the memory");
    CHECK(Core.CtlAdmitted == 0, "admission's word cleared");

    Case = "the release after a failed start";
    reset();
    Core.CtlAdmitted = 0;
    XhciCtlClose(&Core);
    EvCount = 0;
    XhciCtlRelease(&Core);
    CHECK(count(EV_DEFERRED) == 0 && Tells == 0 && KeptDones == 0, "no completion, no kept notice");
    CHECK(count(EV_DMACLOSE) == 1, "the memory freed or kept once");
}

/* ---- The start --------------------------------------------------- */

static USBPORT_RESOURCES Res;

static RDCU_STATUS startNow(void)
{
    Core.Hc.Flags = 0;
    Core.Hc.EventDelivery = XHCI_POLL_DELIVERY_LINE;
    return XhciCtlStart(&Core, &Res);
}

static void caseStartReset(void)
{
    Case = "the start's first step";
    reset();
    Core.Hc.ControllerFailed = 1;
    Core.Hc.Flags = 0xFFFFFFFFUL;
    Core.ShutLatched = 1;
    Core.CtlAdmitted = 1;
    Core.CtlClosed = 1;
    Core.StopFenced = 1;
    Core.Kept.Ended = 1;
    Core.TolStartGen = 9;
    Core.AttemptPrepared = 1;
    Core.MsiAvoidDecided = 1;
    Core.QuirkAttemptIdentity = 0x12345678UL;
    Core.QuirkAttemptKnown = 1;
    XhciCtlStartReset(&Core);
    CHECK(!Core.AttemptPrepared && !Core.MsiAvoidDecided &&
          !Core.QuirkAttemptIdentity && !Core.QuirkAttemptKnown,
          "first reset invalidates every failed-attempt fact");

    CHECK(Core.Hc.ControllerFailed == 0 && Core.Hc.Flags == 0, "the extension zeroed");
    CHECK(QuirkDefaults == 1, "the quirks at their defaults");
    CHECK(Core.ShutLatched == 0, "the shutdown's latch cleared");
    CHECK(Core.CtlAdmitted == 0 && Core.CtlClosed == 0 && Core.StopFenced == 0, "the last start's and stop's words cleared");
    CHECK(Core.Kept.Ended == 0, "the kept queue reset");
    CHECK(Core.TolStartGen == 9, "the start generation kept: never reset");
}

static void caseStartOk(void)
{
    RDCU_STATUS st;

    Case = "a start that succeeds";
    reset();
    st = startNow();
    CHECK(st == RDCU_OK, "started");
    CHECK(pos(EV_POLLOPEN) >= 0 && pos(EV_POLLOPEN) < pos(EV_BEFORE_RESET), "the poller opened first");
    CHECK(pos(EV_BEFORE_RESET) < pos(EV_CMDINIT) && pos(EV_CMDINIT) < pos(EV_INIT), "routed before the reset");
    CHECK(pos(EV_INIT) < pos(EV_VALUES) && pos(EV_VALUES) < pos(EV_BEFORE_ENABLE), "the values after the init");
    CHECK(pos(EV_BEFORE_ENABLE) < pos(EV_ENABLE), "the interrupts enabled only after the step");
    CHECK(pos(EV_ENABLE) < pos(EV_FRAME) && pos(EV_FRAME) < pos(EV_TOLCLOCK), "the sampler and the clock armed after");
    CHECK(count(EV_BEFORE_RESET) == 1 && count(EV_BEFORE_ENABLE) == 1 && Steps == 2, "each step point once");
    CHECK(EnableUnderLock == 0, "the enable with no lock held");
    CHECK(EnableAdmitted == 0, "admission not yet open at the enable");
    CHECK(EnableNotStarted == 0, "STARTED set before the enable");
    CHECK(Core.CtlAdmitted == 1, "admission opened last");
    CHECK(Core.TolStartGen == 1, "the start generation advanced");
    CHECK(count(EV_STOPCTL) == 0 && count(EV_POLLCLOSE) == 0 && Keeps == 0, "nothing undone");
    CHECK(LockFaults == 0 && LockHeld == 0, "no lock left held");

    Case = "a start under a polled delivery";
    reset();
    Core.Hc.Flags = 0;
    Core.Hc.EventDelivery = XHCI_POLL_DELIVERY_POLL;
    st = XhciCtlStart(&Core, &Res);
    CHECK(st == RDCU_OK && count(EV_ENABLE) == 0, "no interrupt enabled");
    CHECK(Core.CtlAdmitted == 1, "admission opened");
}

/* A failed start's part inside the entry, and the handshake after it. */
static void startFailed(int reset)
{
    CHECK(Core.CtlAdmitted == 0, "no admission opened");
    CHECK(count(EV_POLLCLOSE) == 1 && count(EV_SHUT_CTL) >= 1, "the poller closed, the controller's timers shut");
    CHECK(count(EV_STAGEDRAIN) == 1 && pos(EV_SHUT_CTL) < pos(EV_STAGEDRAIN),
          "staging drained after the controller's timers shut");
    CHECK(Core.StageClosed && Core.StageDeferredClosed, "staging closed");
    CHECK(count(EV_STOPCTL) == (reset ? 1 : 0), reset ? "the controller stopped" : "nothing to stop before the reset");
    CHECK(count(EV_DMACLOSE) == 0 && count(EV_TCLOSE) == 0, "no memory freed and the table left open in the entry");
    CHECK(count(EV_HALTED) == 0 && count(EV_DROP) == 0, "no stop");
    CHECK(count(EV_ENABLE) == 0 && count(EV_FRAME) == 0, "no interrupt enabled, no timer armed");
    XhciCtlClose(&Core);
    XhciCtlRelease(&Core);
    CHECK(count(EV_DEFERRED) == 0 && Tells == 0 && KeptDones == 0, "no completion and no kept notice");
    CHECK(count(EV_DMACLOSE) == 1, "the memory freed or kept by the release");
    CHECK(LockFaults == 0 && LockHeld == 0, "no lock left held");
}

static void caseStartFails(void)
{
    RDCU_STATUS st;

    Case = "a start refused before the reset";
    reset();
    StepAnswer[RDCU_STEP_BEFORE_RESET] = RDCU_E_REFUSED;
    st = startNow();
    CHECK(st == RDCU_E_REFUSED, "the host's refusal returned");
    CHECK(count(EV_INIT) == 0 && Steps == 1, "no reset, no second step");
    startFailed(0);

    Case = "a start whose init is refused, the stop proven";
    reset();
    InitAnswer = MP_STATUS_FAILURE;
    st = startNow();
    CHECK(st == RDCU_E_FAILED, "failed");
    CHECK(Core.Hc.InitStep == 7 && Core.Hc.InitStatus == 0x1234, "the init's step and status kept");
    CHECK(count(EV_FAILCLOSED) == 0 && Keeps == 0, "nothing kept");
    startFailed(1);

    Case = "a start whose init is refused, the stop not proven";
    reset();
    InitAnswer = MP_STATUS_FAILURE;
    StopProven = 0;
    st = startNow();
    CHECK(st == RDCU_E_FAILED, "failed");
    CHECK(count(EV_FAILCLOSED) == 1 && Keeps == 1, "the memory kept");
    startFailed(1);

    Case = "a start refused before the enable";
    reset();
    StepAnswer[RDCU_STEP_BEFORE_ENABLE] = RDCU_E_REFUSED;
    st = startNow();
    CHECK(st == RDCU_E_REFUSED, "the host's refusal returned");
    CHECK(Steps == 2, "both step points reached");
    startFailed(1);
}

/* ---- Who owns a record: the hold against the completion pass -------- */

static int Completed[8];
static int CompletedCount;

/* The bus driver's completion pass (rdcu_hcd_io.c, HcdIoDeferred), its
 * ownership rule: each record taken off the done list under the controller
 * lock; one the core holds left there, never ended; any other ended. */
static void donePass(void)
{
    LIST_ENTRY *e;
    PHCD_XFER x;
    XHCI_LOCK_WORD q;
    int i;

    for (;;) {
        XhciControllerLockAcquire(&Core.Hc, &q);
        if (IsListEmpty(&Core.DoneList)) {
            XhciControllerLockRelease(&Core.Hc, q);
            break;
        }
        e = RemoveHeadList(&Core.DoneList);
        x = CONTAINING_RECORD(e, HCD_XFER, Link);
        if (XhciCtlKeptLocked(x)) {
            XhciControllerLockRelease(&Core.Hc, q);
            continue;
        }
        x->State = HCD_XFER_FREE;
        XhciControllerLockRelease(&Core.Hc, q);
        for (i = 0; i < 8; i++)
            if (x == &Dev.Ep0Pipe.Xfers[i])
                break;
        if (CompletedCount < 8)
            Completed[CompletedCount] = i;
        CompletedCount++;
    }
}

/* A record retired to the done list by the engine, as xhci_xferio.c does. */
static void retire(PHCD_XFER x)
{
    XHCI_LOCK_WORD q;

    XhciControllerLockAcquire(&Core.Hc, &q);
    x->State = HCD_XFER_DONE;
    InsertTailList(&Core.DoneList, &x->Link);
    XhciControllerLockRelease(&Core.Hc, q);
}

static int told(PHCD_XFER x)
{
    int i, n = 0;
    for (i = 0; i < Tells && i < 16; i++)
        if (TellContext[i] == (void *)x)
            n++;
    return n;
}

static void caseOwnership(void)
{
    PHCD_XFER r;
    int i, both;

    Case = "the hold and the completion pass decide each record once";
    reset();
    InitializeListHead(&Core.DoneList);
    CompletedCount = 0;
    Core.CommonBufferPinned = 1;
    /* The default pipe's HCD_PIPE_XFERS (4) records, no more: a fifth
     * would lie past the array, in the device's Pipes[], which the hold
     * walks next. Record 2 stands for every state that is neither free nor
     * done (on the ring, mapping, held), which the hold takes alike. */
    r = Dev.Ep0Pipe.Xfers;
    Dev.Ep0Pipe.XferCount = HCD_PIPE_XFERS;
    r[0].State = HCD_XFER_FREE;
    r[1].State = HCD_XFER_ON_RING;
    r[2].State = HCD_XFER_MAPPING;
    r[3].State = HCD_XFER_ON_RING;
    /* Record 3 retired before the drain: on the done list, its completion
     * owed. */
    retire(&r[3]);
    GateHeld = 0;
    CHECK(XhciCtlHoldDevice(&Core, &Dev) == 2, "two records held: not the free one, not the retired one");
    /* Record 1 retired by the engine after its hold, then a completion pass;
     * a cancel's pass running a second time beside it finds nothing more. */
    retire(&r[1]);
    donePass();
    donePass();
    CHECK(CompletedCount == 1 && Completed[0] == 3, "only the retired record completed");
    CHECK(Tells == 0, "nothing told before the deferred run");
    RdcuKeptTell(&Core.Kept, (RDCU_HOST *)&HostToken);
    CHECK(Tells == 2, "the two held records told");
    both = 0;
    for (i = 0; i < (int)HCD_PIPE_XFERS; i++)
        if (told(&r[i]) && i == 3)
            both++;
    CHECK(both == 0 && told(&r[3]) == 0, "the completed record never told");
    CHECK(told(&r[0]) == 0, "the free record never told");
    CHECK(told(&r[1]) == 1 && told(&r[2]) == 1, "each held record told once");
    CHECK(r[1].State == HCD_XFER_DONE, "the held record left as the pass found it, never ended");

    Case = "a record held over the pipe's life: drained again, retired again";
    /* The device drained a second time (a second invalidation, then the
     * stop) and the held record retired once more: no second hold, no
     * completion, no second notice. */
    CHECK(XhciCtlHoldDevice(&Core, &Dev) == 0, "nothing held twice");
    retire(&r[2]);
    donePass();
    RdcuKeptTell(&Core.Kept, (RDCU_HOST *)&HostToken);
    CHECK(CompletedCount == 1 && Tells == 2, "no completion and no notice more");
    XhciCtlClose(&Core);
    Core.CtlAdmitted = 1;
    XhciCtlRelease(&Core);
    CHECK(KeptDones == 1 && Tells == 2, "the start's end told once, nothing told again");
    CHECK(LockFaults == 0 && LockHeld == 0, "no lock left held");
}

/* Isolated lifecycle suite: request policy itself is test_xhci_tickctl's.
 * Context: work before producers, or controller lock held, respectively. */
VOID XhciTickReset(PXHCI_CORE hc) { hc->Tick.Stop = 0; }
VOID XhciTickStopLocked(PXHCI_CORE hc) { hc->Tick.Stop = 1; }

static void roles(void)
{
    Case = "record 0076: settled role";
    Opens = 0;
    Core.Hc.EventDelivery = XHCI_POLL_DELIVERY_LINE;
    Core.PollValues.Mode = XHCI_POLL_MODE_AUTO;
    HcdCtlPollOpen(&Core);
    CHECK(Opens == 1 && OpenRole == XHCI_POLL_ROLE_WATCH, "AUTO line watches");
    Core.Hc.EventDelivery = XHCI_POLL_DELIVERY_MESSAGE;
    HcdCtlPollOpen(&Core);
    CHECK(Opens == 1, "message never watches");
    Core.Hc.EventDelivery = XHCI_POLL_DELIVERY_LINE;
    Core.PollValues.Mode = XHCI_POLL_MODE_POLL;
    HcdCtlPollOpen(&Core);
    CHECK(Opens == 1, "nonautomatic line never watches");
    Core.Hc.EventDelivery = XHCI_POLL_DELIVERY_POLL;
    HcdCtlPollOpen(&Core);
    CHECK(Opens == 2 && OpenRole == XHCI_POLL_ROLE_SERVE, "poll serves");
}

static void caseTimerShutWait(void)
{
    Case = "timer shutdown with cancellation set";
    CancelWord = RDCU_CANCEL_STOPPING;
    ShutBusy = 3;
    Sleeps = DelayCalls = DelayMs = 0;
    xhciCtlTimersShut(&Core, XHCI_TIMERS_CONTROLLER);
    CHECK(Sleeps == 3 && ShutBusy == 0, "three cancelled tries before the timer is idle");
    CHECK(DelayCalls == 3 && DelayMs == 3, "one real 1 ms delay per cancelled try");

    Case = "timer shutdown with an uncancelled tick";
    CancelWord = RDCU_CANCEL_NONE;
    ShutBusy = 1;
    Sleeps = DelayCalls = DelayMs = 0;
    xhciCtlTimersShut(&Core, XHCI_TIMERS_CONTROLLER);
    CHECK(Sleeps == 1 && ShutBusy == 0, "one uncancelled sleep");
    CHECK(DelayCalls == 0, "the uncancelled sleep needs no extra delay");
}

int main(void)
{
    roles();
    caseAdmission();
    caseDeferral();
    casePacing();
    caseWindow();
    caseRecovered();
    caseContinuations();
    caseFailures();
    caseOrder();
    caseTerminal();
    caseContainProof();
    caseContainNoProof();
    caseBackstop();
    caseMode4Backstop();
    caseResumeFailed();
    caseStopProven();
    caseStopUnproven();
    caseStopStaged();
    caseStopGone();
    caseStopUnmapped();
    caseClose();
    caseRelease();
    caseStartReset();
    caseStartOk();
    caseStartFails();
    caseOwnership();
    caseTimerShutWait();
    Case = "the enumeration's calls";
    CHECK(EnumNotCore == 0, "HcdEnumContain and HcdEnumDrop given the core's state");
    printf("test_xhci_ctl: %d failure(s)\n", Fails);
    return Fails ? 1 : 0;
}
