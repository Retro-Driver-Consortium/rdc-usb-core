/*
 * test_xhci_ctltimers.c - host test of the controller's logical timers
 * (src/xhci/xhci_ctltimers.c; design record 0034, its third step): the
 * frame counter's sampler, the tolerance clock, staging's retry and the
 * test build's hold poll, the file included, with the real timer table
 * (src/xhci/xhci_timers.c) linked and a fake host that keeps a millisecond
 * clock, the controller lock, staging's lock and the calls the callbacks
 * make:
 *
 * - the sampler: armed HCD_FRAME_SAMPLE_MS from the start; a run before
 *   its time serves nothing; at its time MFINDEX is sampled and the poll's
 *   peek made, both with the controller lock held, and the timer armed
 *   again for its period measured from the run (a late run moves the next
 *   deadline with it), once per run; shut, it is not armed again, and
 *   neither after the table is closed;
 * - the clock: armed XHCI_TOL_TICK_MS from the start; each tick runs the
 *   backstop's step first and then advances the count, the count only with
 *   an arm made (a tick that shut its own timer, or one after a close,
 *   leaves the count where it was); the next tick's deadline from the run;
 * - the context: two controllers' tables each deliver their own core, the
 *   pointer read back byte by byte;
 * - staging's retry: the arm made for the period asked, its count left to
 *   the caller; refused (the table closed, the timer shut), the armed word
 *   cleared and the count taken back; a run clears the armed word under
 *   staging's lock, then the copy-outs that waited, then the pass, then
 *   drops the count, the pass made with admission closed too; the drain's
 *   cancel takes back an armed retry that has not begun (word and count),
 *   never one a run has claimed or one whose word is clear, and the timer
 *   it took back is not served;
 * - the hold poll (the qemu flavour, as the host's tests build it): the
 *   first poll armed HCD_STAGE_HOLD_POLL_MS from now, the arm refused
 *   giving the hold up (spent, its record and owner count taken back, 0
 *   returned); each poll that finds admission open and polls left arms the
 *   next and lets nothing go; the last poll, a closed admission and an arm
 *   refused each let the hold go, once, with the point and the record the
 *   hold kept, the closed word and a pass number taken under staging's
 *   lock, the lock not held at the let-go, the record cleared and the
 *   phase spent.
 *
 * The file under test is included by XHCI_CTLTIMERS_C_PATH when it is
 * defined, so that an altered copy can be built against the same cases.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(201, 202, 300)
#endif

#ifndef XHCI_FLAVOUR_QEMU
#define XHCI_FLAVOUR_QEMU 1
#endif

#ifndef XHCI_CTLTIMERS_C_PATH
#define XHCI_CTLTIMERS_C_PATH "../../src/xhci/xhci_ctltimers.c"
#endif
#include XHCI_CTLTIMERS_C_PATH

static int Fails;
static int Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The fake host -------------------------------------------------- */

#define FAKE_MAX 16

static XHCI_CORE CoreA;
static XHCI_CORE CoreB;
static int HostA;
static int HostB;

static ULONG Now;               /* RdcuSvcClockMs */
static ULONG Asks;
static int CtlDepth;            /* the controller lock */
static int StageDepth;          /* staging's lock */
static ULONG LockFaults;

/* the order of the calls the callbacks make, as small codes */
#define EV_SAMPLE   1
#define EV_PEEK     2
#define EV_BACKSTOP 3
#define EV_STAGELK  4
#define EV_STAGEUN  5
#define EV_COPIES   6
#define EV_PASS     7
#define EV_ADD      8
#define EV_LETGO    9
static int Ev[64];
static int EvCount;

static void ev(int e)
{
    if (EvCount < 64) {
        Ev[EvCount++] = e;
    }
}

static int evAt(int i)
{
    return (i >= 0 && i < EvCount) ? Ev[i] : -1;
}

static ULONG Samples;
static ULONG SamplesUnderLock;
static ULONG SamplesOn[2];
static ULONG Peeks;
static ULONG PeeksUnderLock;
static ULONG AgeTicks;
static ULONG Backstops;
static ULONG BackstopSeenClock;
static ULONG BackstopShutsTol;
static ULONG BackstopCloses;
static PXHCI_CORE BackstopCore[FAKE_MAX];
static ULONG BackstopCoreCount;
static ULONG Copies;
static ULONG Passes;
static ULONG PassesClosed;
static ULONG StageLocks;
static ULONG AddsUnderStage;
static ULONG LetGos;
static ULONG LetGoUnderStage;
static ULONG LetGoPoint;
static PHCD_XFER LetGoX;
static ULONG LetGoClosed;
static ULONG LetGoPass;
static ULONG StageCloseTable;   /* close the table inside the stage lock */
static ULONG CopiesCancel;      /* cancel the retry from inside the copies */
static ULONG CopiesCancelAnswer;
static PXHCI_CORE CopiesCore;
static ULONG DeferAskAtDepth;
static ULONG ArmedAtLock = 99;      /* StageTimerArmed when staging's lock was last taken */
static ULONG ArmedAtUnlock = 99;    /* StageTimerArmed when staging's lock was last let go */

RDCU_U32 RdcuSvcClockMs(void)
{
    return Now;
}

void RdcuSvcDeferAt(RDCU_HOST *host, RDCU_U32 ms)
{
    (void)host;
    (void)ms;
    Asks++;
    DeferAskAtDepth += (ULONG)(CtlDepth + StageDepth);
}

RDCU_TOKEN HcdTimerLock(PVOID host)
{
    (void)host;
    return 7;
}

VOID HcdTimerUnlock(PVOID host, RDCU_TOKEN token)
{
    (void)host;
    CHECK(token == 7, "the table lock's token handed back");
}

VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql)
{
    (void)ext;
    if (CtlDepth != 0) {
        LockFaults++;
    }
    CtlDepth = 1;
    *oldIrql = 0;
}

VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql)
{
    (void)ext;
    (void)oldIrql;
    if (CtlDepth != 1) {
        LockFaults++;
    }
    CtlDepth = 0;
}

VOID XhciFrameSample(PXHCI_EXTENSION ext)
{
    Samples++;
    if (CtlDepth != 0) {
        SamplesUnderLock++;
    }
    if (ext == &CoreA.Hc) {
        SamplesOn[0]++;
    } else if (ext == &CoreB.Hc) {
        SamplesOn[1]++;
    }
    ev(EV_SAMPLE);
}

VOID HcdPollPeekLocked(PXHCI_CORE hc)
{
    (void)hc;
    Peeks++;
    if (CtlDepth != 0) {
        PeeksUnderLock++;
    }
    ev(EV_PEEK);
}

/* Deferred age entry, reached after the backstop and before rearm. */
VOID XhciCommandAgeTick(PXHCI_EXTENSION ext)
{
    CHECK(ext == &CoreA.Hc || ext == &CoreB.Hc, "tick receives its controller");
    CHECK(CtlDepth == 0 && Backstops == AgeTicks + 1,
          "age runs unlocked after the backstop");
    AgeTicks++;
}

VOID XhciCtlBackstopTick(PXHCI_CORE hc)
{
    Backstops++;
    if (BackstopCoreCount < FAKE_MAX) {
        BackstopCore[BackstopCoreCount++] = hc;
    }
    BackstopSeenClock = hc->Hc.Tol.Clock;
    if (BackstopShutsTol) {
        (VOID)XhciTimersShut(&hc->Timers, 1UL << XHCI_TIMER_TOL);
    }
    if (BackstopCloses) {
        XhciTimersClose(&hc->Timers);
    }
    ev(EV_BACKSTOP);
}

RDCU_TOKEN RdcuSvcStageLock(RDCU_HOST *host)
{
    PXHCI_CORE hc;

    hc = (host == (RDCU_HOST *)&HostB) ? &CoreB : &CoreA;
    if (StageDepth != 0) {
        LockFaults++;
    }
    StageDepth = 1;
    ArmedAtLock = hc->StageTimerArmed;
    StageLocks++;
    ev(EV_STAGELK);
    if (StageCloseTable) {
        StageCloseTable = 0;
        XhciTimersClose(&hc->Timers);
    }
    return 11;
}

void RdcuSvcStageUnlock(RDCU_HOST *host, RDCU_TOKEN token)
{
    (void)host;
    CHECK(token == 11, "staging's token handed back");
    ArmedAtUnlock = (host == (RDCU_HOST *)&HostB) ? CoreB.StageTimerArmed : CoreA.StageTimerArmed;
    if (StageDepth != 1) {
        LockFaults++;
    }
    StageDepth = 0;
    ev(EV_STAGEUN);
}

VOID hcdStageRetryCopies(PXHCI_CORE hc)
{
    Copies++;
    CHECK(StageDepth == 0, "the copy-outs with staging's lock not held");
    CHECK(hc->StageTimerArmed == 0, "the armed word clear before the copy-outs");
    ev(EV_COPIES);
    if (CopiesCancel) {
        CopiesCancel = 0;
        hc->StageTimerArmed = 1;        /* as a drain racing the run would see it */
        CopiesCancelAnswer = hc->StageTimerSet;
        XhciStageRetryCancelLocked(hc);
        CHECK(hc->StageTimerArmed == 1, "a cancel after the run's claim took nothing back");
        CHECK((ULONG)hc->StageTimerSet == CopiesCancelAnswer, "its count kept");
        hc->StageTimerArmed = 0;
    }
}

VOID hcdStagePass(PXHCI_CORE hc)
{
    Passes++;
    if (hc->StageClosed) {
        PassesClosed++;
    }
    CHECK(StageDepth == 0, "the pass with staging's lock not held");
    ev(EV_PASS);
}

VOID hcdStageHoldLetGo(PXHCI_CORE hc, ULONG point, PHCD_XFER x, ULONG closed,
                       ULONG pass)
{
    (void)hc;
    LetGos++;
    if (StageDepth != 0) {
        LetGoUnderStage++;
    }
    LetGoPoint = point;
    LetGoX = x;
    LetGoClosed = closed;
    LetGoPass = pass;
    ev(EV_LETGO);
}

RDCU_U32 RdcuSvcAtomicAdd(volatile RDCU_U32 *p, RDCU_I32 delta)
{
    CHECK(delta == 1 || delta == -1, "an atomic add of one step");
    if (StageDepth != 0) {
        AddsUnderStage++;
    }
    *p = (RDCU_U32)((RDCU_I32)*p + delta);
    ev(EV_ADD);
    return *p;
}

/* ---- Helpers --------------------------------------------------------- */

static void setup(void)
{
    memset(&CoreA, 0, sizeof(CoreA));
    memset(&CoreB, 0, sizeof(CoreB));
    CoreA.Host = &HostA;
    CoreB.Host = &HostB;
    XhciTimersOpen(&CoreA.Timers, &HostA, &CoreA, 16);
    XhciTimersOpen(&CoreB.Timers, &HostB, &CoreB, 16);
    Now = 1000;
    Asks = 0;
    CtlDepth = 0;
    StageDepth = 0;
    LockFaults = 0;
    EvCount = 0;
    Samples = SamplesUnderLock = 0;
    SamplesOn[0] = SamplesOn[1] = 0;
    Peeks = PeeksUnderLock = 0;
    AgeTicks = 0;
    Backstops = 0;
    BackstopSeenClock = 0xFFFFFFFFUL;
    BackstopShutsTol = 0;
    BackstopCloses = 0;
    BackstopCoreCount = 0;
    Copies = Passes = PassesClosed = 0;
    StageLocks = 0;
    AddsUnderStage = 0;
    LetGos = LetGoUnderStage = 0;
    LetGoPoint = 0;
    LetGoX = NULL;
    LetGoClosed = 0;
    LetGoPass = 0;
    StageCloseTable = 0;
    CopiesCancel = 0;
    CopiesCancelAnswer = 0;
    DeferAskAtDepth = 0;
}

static void runTo(PXHCI_CORE hc, ULONG ms)
{
    Now = ms;
    XhciTimersRun(&hc->Timers);
}

/* ---- The sampler ------------------------------------------------------ */

static void caseFrame(void)
{
    PXHCI_CORE hc;

    Case = "the sampler";
    setup();
    hc = &CoreA;
    XhciFrameTimerStart(hc);
    CHECK(hc->Timers.Timer[XHCI_TIMER_FRAME].Armed == 1, "armed by the start");
    CHECK(hc->Timers.Timer[XHCI_TIMER_FRAME].Deadline == 1000 + HCD_FRAME_SAMPLE_MS,
          "due HCD_FRAME_SAMPLE_MS from the start");
    CHECK(HCD_FRAME_SAMPLE_MS == 500UL, "the sampler's period 500 ms");
    CHECK(hc->Timers.Timer[XHCI_TIMER_TOL].Armed == 0 &&
          hc->Timers.Timer[XHCI_TIMER_STAGE_RETRY].Armed == 0, "no other timer armed");
    runTo(hc, 1000 + HCD_FRAME_SAMPLE_MS - 1);
    CHECK(Samples == 0 && Peeks == 0, "nothing served a millisecond early");
    runTo(hc, 1000 + HCD_FRAME_SAMPLE_MS);
    CHECK(Samples == 1 && Peeks == 1, "the sample and the peek made once at the deadline");
    CHECK(SamplesUnderLock == 1 && PeeksUnderLock == 1, "both with the controller lock held");
    CHECK(evAt(0) == EV_SAMPLE && evAt(1) == EV_PEEK, "the sample before the peek");
    CHECK(CtlDepth == 0 && LockFaults == 0, "the lock let go");
    CHECK(SamplesOn[0] == 1 && SamplesOn[1] == 0, "the sample on this controller's extension");
    CHECK(hc->Timers.Timer[XHCI_TIMER_FRAME].Armed == 1, "armed again");
    CHECK(hc->Timers.Timer[XHCI_TIMER_FRAME].Deadline == 1000 + 2 * HCD_FRAME_SAMPLE_MS,
          "its next deadline a period on");
    runTo(hc, 1000 + 2 * HCD_FRAME_SAMPLE_MS);
    CHECK(Samples == 2, "the second sample");
    CHECK(hc->Timers.Timer[XHCI_TIMER_FRAME].Deadline == 1000 + 3 * HCD_FRAME_SAMPLE_MS,
          "and the third armed");
    CHECK(hc->Timers.Timer[XHCI_TIMER_FRAME].Arms == 3, "three arms: the start and two re-arms");
}

static void caseFrameLate(void)
{
    PXHCI_CORE hc;

    Case = "the sampler's late run";
    setup();
    hc = &CoreA;
    XhciFrameTimerStart(hc);
    runTo(hc, 1000 + HCD_FRAME_SAMPLE_MS + 37);
    CHECK(Samples == 1, "served late, once");
    CHECK(hc->Timers.Timer[XHCI_TIMER_FRAME].Deadline ==
              1000 + HCD_FRAME_SAMPLE_MS + 37 + HCD_FRAME_SAMPLE_MS,
          "the period measured from the run, not from the missed deadline");
}

static void caseFrameStops(void)
{
    PXHCI_CORE hc;

    Case = "the sampler shut or closed";
    setup();
    hc = &CoreA;
    XhciFrameTimerStart(hc);
    CHECK(XhciTimersShut(&hc->Timers, XHCI_TIMERS_CONTROLLER) == 0, "shut, none running");
    runTo(hc, 1000 + HCD_FRAME_SAMPLE_MS);
    CHECK(Samples == 0, "a shut sampler is not served");
    XhciFrameTimerStart(hc);
    CHECK(hc->Timers.Timer[XHCI_TIMER_FRAME].Armed == 0 &&
          hc->Timers.Timer[XHCI_TIMER_FRAME].Refused == 1, "a start after the shut refused and counted");

    setup();
    hc = &CoreA;
    XhciFrameTimerStart(hc);
    runTo(hc, 1000 + HCD_FRAME_SAMPLE_MS);
    CHECK(Samples == 1 && hc->Timers.Timer[XHCI_TIMER_FRAME].Armed == 1, "served and armed again");
    XhciTimersClose(&hc->Timers);
    runTo(hc, 1000 + 2 * HCD_FRAME_SAMPLE_MS);
    CHECK(Samples == 1, "a closed table serves nothing more");

    /* the sampler shut by its own run: the arm it makes at its end refused */
    setup();
    hc = &CoreA;
    XhciFrameTimerStart(hc);
    XhciTimersShut(&hc->Timers, 1UL << XHCI_TIMER_TOL);
    runTo(hc, 1000 + HCD_FRAME_SAMPLE_MS);
    CHECK(Samples == 1, "another timer shut leaves the sampler served");
    CHECK(hc->Timers.Timer[XHCI_TIMER_FRAME].Armed == 1, "and armed again");
}

/* ---- The tolerance clock ---------------------------------------------- */

static void caseClock(void)
{
    PXHCI_CORE hc;

    Case = "the tolerance clock";
    setup();
    hc = &CoreA;
    hc->Hc.Tol.Clock = 0;
    XhciTolClockStart(hc);
    CHECK(hc->Timers.Timer[XHCI_TIMER_TOL].Armed == 1, "armed by the start");
    CHECK(hc->Timers.Timer[XHCI_TIMER_TOL].Deadline == 1000 + XHCI_TOL_TICK_MS,
          "due XHCI_TOL_TICK_MS from the start");
    CHECK(hc->Hc.Tol.Clock == 0, "the count not advanced by the start");
    runTo(hc, 1000 + XHCI_TOL_TICK_MS - 1);
    CHECK(Backstops == 0 && hc->Hc.Tol.Clock == 0, "no tick early");
    runTo(hc, 1000 + XHCI_TOL_TICK_MS);
    CHECK(Backstops == 1, "the backstop's step run once");
    CHECK(BackstopSeenClock == 0, "the backstop before the count advances");
    CHECK(hc->Hc.Tol.Clock == 1, "the count advanced once");
    CHECK(hc->Timers.Timer[XHCI_TIMER_TOL].Deadline == 1000 + 2 * XHCI_TOL_TICK_MS,
          "armed again a tick on");
    CHECK(CtlDepth == 0 && StageDepth == 0, "no lock held by the tick");
    runTo(hc, 1000 + 2 * XHCI_TOL_TICK_MS + 9);
    CHECK(hc->Hc.Tol.Clock == 2 && BackstopSeenClock == 1, "the second tick sees count 1, makes 2");
    CHECK(hc->Timers.Timer[XHCI_TIMER_TOL].Deadline ==
              1000 + 2 * XHCI_TOL_TICK_MS + 9 + XHCI_TOL_TICK_MS,
          "the period from the run, so one is credited at under its period at most");
    CHECK(Samples == 0, "the frame sampler not touched by the clock");
    CHECK(AgeTicks == 2, "deferred delivery ages commands without a work pass");
}

static void caseClockNoArm(void)
{
    PXHCI_CORE hc;

    Case = "the tolerance clock without an arm";
    setup();
    hc = &CoreA;
    XhciTolClockStart(hc);
    BackstopShutsTol = 1;
    runTo(hc, 1000 + XHCI_TOL_TICK_MS);
    CHECK(Backstops == 1, "the backstop run on the last tick");
    CHECK(hc->Hc.Tol.Clock == 0, "a tick that could not arm again does not count");
    CHECK(hc->Timers.Timer[XHCI_TIMER_TOL].Armed == 0, "and is not armed");
    runTo(hc, 1000 + 5 * XHCI_TOL_TICK_MS);
    CHECK(Backstops == 1 && hc->Hc.Tol.Clock == 0, "no tick comes once it is shut");

    setup();
    hc = &CoreA;
    XhciTolClockStart(hc);
    BackstopCloses = 1;
    runTo(hc, 1000 + XHCI_TOL_TICK_MS);
    CHECK(hc->Hc.Tol.Clock == 0, "a tick that closed the table does not count");
    CHECK(hc->Timers.Timer[XHCI_TIMER_TOL].Refused == 1, "its arm refused and counted");
}

static void caseContext(void)
{
    Case = "each core's own context";
    setup();
    XhciFrameTimerStart(&CoreA);
    XhciTolClockStart(&CoreB);
    runTo(&CoreA, 1000 + XHCI_TOL_TICK_MS);
    CHECK(Samples == 0 && Backstops == 0, "core A's table serves nothing of core B's");
    runTo(&CoreB, 1000 + XHCI_TOL_TICK_MS);
    CHECK(Backstops == 1 && BackstopCore[0] == &CoreB, "the backstop given core B");
    CHECK(CoreB.Hc.Tol.Clock == 1 && CoreA.Hc.Tol.Clock == 0, "only core B's count advanced");
    runTo(&CoreA, 1000 + HCD_FRAME_SAMPLE_MS);
    CHECK(SamplesOn[0] == 1 && SamplesOn[1] == 0, "the sample on core A's extension");
}

/* ---- Staging's retry --------------------------------------------------- */

static void caseRetryArm(void)
{
    PXHCI_CORE hc;

    Case = "the retry's arm";
    setup();
    hc = &CoreA;
    hc->StageTimerArmed = 1;
    hc->StageTimerSet = 1;
    XhciStageRetryArmLocked(hc, 250);
    CHECK(hc->Timers.Timer[XHCI_TIMER_STAGE_RETRY].Armed == 1, "armed");
    CHECK(hc->Timers.Timer[XHCI_TIMER_STAGE_RETRY].Deadline == 1250, "for the period asked");
    CHECK(hc->StageTimerArmed == 1 && hc->StageTimerSet == 1, "the caller's armed word and count kept");
    CHECK(EvCount == 0, "no atomic add by a made arm");

    setup();
    hc = &CoreA;
    XhciTimersClose(&hc->Timers);
    hc->StageTimerArmed = 1;
    hc->StageTimerSet = 1;
    XhciStageRetryArmLocked(hc, 250);
    CHECK(hc->StageTimerArmed == 0, "refused: the armed word cleared");
    CHECK(hc->StageTimerSet == 0, "refused: the count taken back");

    setup();
    hc = &CoreA;
    XhciTimersShut(&hc->Timers, 1UL << XHCI_TIMER_STAGE_RETRY);
    hc->StageTimerArmed = 1;
    hc->StageTimerSet = 3;
    XhciStageRetryArmLocked(hc, 10);
    CHECK(hc->StageTimerArmed == 0 && hc->StageTimerSet == 2, "a shut timer refused the same way");

    setup();
    hc = &CoreA;
    hc->StageTimerArmed = 1;
    hc->StageTimerSet = 1;
    XhciStageRetryArmLocked(hc, 0x80000000UL);
    CHECK(hc->StageTimerArmed == 0 && hc->StageTimerSet == 0, "an interval past the bound refused the same way");
}

static void caseRetryRun(void)
{
    PXHCI_CORE hc;

    Case = "the retry's run";
    setup();
    hc = &CoreA;
    hc->StageTimerArmed = 1;
    hc->StageTimerSet = 1;
    XhciStageRetryArmLocked(hc, 100);
    runTo(hc, 1099);
    CHECK(Copies == 0 && Passes == 0, "nothing early");
    ArmedAtUnlock = 99;
    ArmedAtLock = 99;
    runTo(hc, 1100);
    CHECK(ArmedAtLock == 1, "the armed word still set when staging's lock was taken");
    CHECK(ArmedAtUnlock == 0, "the armed word cleared before staging's lock was let go");
    CHECK(Copies == 1 && Passes == 1, "the copy-outs and the pass once");
    CHECK(hc->StageTimerArmed == 0, "the armed word cleared");
    CHECK(hc->StageTimerSet == 0, "the arm's count dropped");
    CHECK(evAt(0) == EV_STAGELK && evAt(1) == EV_STAGEUN && evAt(2) == EV_COPIES &&
          evAt(3) == EV_PASS && evAt(4) == EV_ADD && EvCount == 5,
          "armed word under staging's lock, then the copy-outs, the pass, the count");
    CHECK(AddsUnderStage == 0, "the count dropped with staging's lock not held");
    CHECK(hc->Timers.Timer[XHCI_TIMER_STAGE_RETRY].Armed == 0, "not armed again");
    runTo(hc, 5000);
    CHECK(Passes == 1, "one run only");

    setup();
    hc = &CoreA;
    hc->StageTimerArmed = 1;
    hc->StageTimerSet = 1;
    hc->StageClosed = 1;
    XhciStageRetryArmLocked(hc, 10);
    runTo(hc, 1010);
    CHECK(Copies == 1 && Passes == 1 && PassesClosed == 1, "the pass made with admission closed");
    CHECK(hc->StageTimerSet == 0, "and the count dropped");
}

static void caseRetryCancel(void)
{
    PXHCI_CORE hc;

    Case = "the retry's cancel";
    setup();
    hc = &CoreA;
    hc->StageTimerArmed = 1;
    hc->StageTimerSet = 1;
    XhciStageRetryArmLocked(hc, 100);
    XhciStageRetryCancelLocked(hc);
    CHECK(hc->StageTimerArmed == 0, "armed word cleared");
    CHECK(hc->StageTimerSet == 0, "count dropped");
    CHECK(hc->Timers.Timer[XHCI_TIMER_STAGE_RETRY].Armed == 0, "timer taken back");
    runTo(hc, 2000);
    CHECK(Copies == 0 && Passes == 0, "the taken-back retry not served");
    XhciStageRetryCancelLocked(hc);
    CHECK(hc->StageTimerSet == 0, "a second cancel drops nothing more");

    /* the word clear: the timer is not touched, nothing dropped */
    setup();
    hc = &CoreA;
    hc->StageTimerArmed = 0;
    hc->StageTimerSet = 1;
    (VOID)xhciCtlTimerArm(hc, XHCI_TIMER_STAGE_RETRY, 100, xhciStageRetryFire);
    XhciStageRetryCancelLocked(hc);
    CHECK(hc->StageTimerSet == 1, "no armed word: the count kept");
    CHECK(hc->Timers.Timer[XHCI_TIMER_STAGE_RETRY].Armed == 1, "and the timer left armed");

    /* a run that has claimed the arm: the cancel takes nothing back */
    setup();
    hc = &CoreA;
    hc->StageTimerArmed = 1;
    hc->StageTimerSet = 2;
    XhciStageRetryArmLocked(hc, 10);
    CopiesCancel = 1;
    CopiesCore = hc;
    runTo(hc, 1010);
    CHECK(Copies == 1 && Passes == 1, "the run went on after the cancel");
    CHECK(hc->StageTimerSet == 1, "the run's own count dropped, the cancel's not");
}

/* ---- The hold poll (qemu) --------------------------------------------- */

static HCD_XFER HoldX;

static void holdSetup(PXHCI_CORE hc)
{
    hc->StageHoldPhase = 1;
    hc->StageHoldX = &HoldX;
    hc->StageHoldPoint = 5;
    hc->StageHoldPolls = 0;
    hc->StageOwners = 2;
}

static void caseHoldArm(void)
{
    PXHCI_CORE hc;

    Case = "the hold's first poll";
    setup();
    hc = &CoreA;
    holdSetup(hc);
    CHECK(XhciStageHoldArmLocked(hc) == 1, "armed: 1");
    CHECK(hc->Timers.Timer[XHCI_TIMER_STAGE_HOLD].Armed == 1, "the timer armed");
    CHECK(hc->Timers.Timer[XHCI_TIMER_STAGE_HOLD].Deadline == 1000 + HCD_STAGE_HOLD_POLL_MS,
          "HCD_STAGE_HOLD_POLL_MS from now");
    CHECK(hc->StageHoldPhase == 1 && hc->StageHoldX == &HoldX && hc->StageOwners == 2,
          "the hold kept as it was");

    setup();
    hc = &CoreA;
    holdSetup(hc);
    XhciTimersClose(&hc->Timers);
    CHECK(XhciStageHoldArmLocked(hc) == 0, "refused: 0");
    CHECK(hc->StageHoldPhase == HCD_STAGE_HOLD_SPENT, "refused: the hold spent");
    CHECK(hc->StageHoldX == NULL, "refused: its record dropped");
    CHECK(hc->StageOwners == 1, "refused: its owner count taken back");
    CHECK(LetGos == 0, "no let-go from the arm");
}

static void caseHoldPolls(void)
{
    PXHCI_CORE hc;
    ULONG i;
    ULONG t;

    Case = "the hold's polls";
    setup();
    hc = &CoreA;
    holdSetup(hc);
    (VOID)XhciStageHoldArmLocked(hc);
    t = 1000;
    for (i = 1; i < HCD_STAGE_HOLD_POLLS; i++) {
        t += HCD_STAGE_HOLD_POLL_MS;
        runTo(hc, t);
        if (LetGos != 0) {
            break;
        }
    }
    CHECK(LetGos == 0, "no let-go before the last poll");
    CHECK(i == HCD_STAGE_HOLD_POLLS, "the polls up to the last one armed again");
    CHECK(hc->StageHoldPolls == HCD_STAGE_HOLD_POLLS - 1, "polls counted");
    CHECK(hc->Timers.Timer[XHCI_TIMER_STAGE_HOLD].Armed == 1, "the next poll armed");
    CHECK(hc->Timers.Timer[XHCI_TIMER_STAGE_HOLD].Deadline == t + HCD_STAGE_HOLD_POLL_MS,
          "a poll period from the run");
    CHECK(hc->StageHoldPhase == 1 && hc->StageHoldX == &HoldX, "the hold kept");
    CHECK(hc->StagePassNo == 0, "no pass number taken");
    t += HCD_STAGE_HOLD_POLL_MS;
    runTo(hc, t);
    CHECK(LetGos == 1, "the last poll lets the hold go, once");
    CHECK(LetGoPoint == 5 && LetGoX == &HoldX, "with the point and the record it kept");
    CHECK(LetGoClosed == 0, "admission open");
    CHECK(LetGoPass == 1 && hc->StagePassNo == 1, "a pass number taken");
    CHECK(LetGoUnderStage == 0, "staging's lock not held at the let-go");
    CHECK(hc->StageHoldX == NULL && hc->StageHoldPhase == HCD_STAGE_HOLD_SPENT, "the hold spent, its record cleared");
    CHECK(hc->Timers.Timer[XHCI_TIMER_STAGE_HOLD].Armed == 0, "no poll armed after it");
    runTo(hc, t + 100);
    CHECK(LetGos == 1, "once only");
}

static void caseHoldClosed(void)
{
    PXHCI_CORE hc;

    Case = "the hold with admission closed";
    setup();
    hc = &CoreA;
    holdSetup(hc);
    (VOID)XhciStageHoldArmLocked(hc);
    hc->StageClosed = 1;
    runTo(hc, 1000 + HCD_STAGE_HOLD_POLL_MS);
    CHECK(LetGos == 1, "let go at the first poll");
    CHECK(LetGoClosed == 1, "told admission closed");
    CHECK(LetGoPoint == 5 && LetGoX == &HoldX, "the point and record");
    CHECK(LetGoPass == 1, "the pass number");
    CHECK(hc->StageHoldPolls == 0, "the poll count not advanced");
    CHECK(hc->Timers.Timer[XHCI_TIMER_STAGE_HOLD].Armed == 0, "no poll armed");
}

static void caseHoldRefused(void)
{
    PXHCI_CORE hc;

    Case = "the hold's poll that cannot arm again";
    setup();
    hc = &CoreA;
    holdSetup(hc);
    (VOID)XhciStageHoldArmLocked(hc);
    StageCloseTable = 1;
    runTo(hc, 1000 + HCD_STAGE_HOLD_POLL_MS);
    CHECK(LetGos == 1, "let go at once");
    CHECK(LetGoClosed == 0, "admission was open");
    CHECK(LetGoX == &HoldX && LetGoPoint == 5, "with the record");
    CHECK(hc->StageHoldX == NULL && hc->StageHoldPhase == HCD_STAGE_HOLD_SPENT, "the hold spent");
    CHECK(hc->StagePassNo == 1, "a pass number taken");
    CHECK(StageDepth == 0 && LockFaults == 0, "locks balanced");
    CHECK(evAt(EvCount - 1) == EV_LETGO, "the let-go last");
}

int main(void)
{
    caseFrame();
    caseFrameLate();
    caseFrameStops();
    caseClock();
    caseClockNoArm();
    caseContext();
    caseRetryArm();
    caseRetryRun();
    caseRetryCancel();
    caseHoldArm();
    caseHoldPolls();
    caseHoldClosed();
    caseHoldRefused();
    Case = "locks";
    CHECK(LockFaults == 0, "no lock taken twice or let go unheld");
    printf("test_xhci_ctltimers: %d checks, %d failure(s)\n", Checks, Fails);
    return Fails ? 1 : 0;
}

/* Synthetic retry clock; context: any, no lock acquired. */
RDCU_U32 RdcuSvcClockUnits(void) { return 0; }
/* Retry disabled model; context: work/deferred, controller lock held. */
void RdcuSvcRetryFacts(RDCU_HOST *host, RDCU_RETRY_FACTS *out)
{
    (void)host;
    out->MessageLost = 0;
    out->MessageBarred = 0;
    out->MessageQueryReleased = 0;
    out->MessageRemoval = 0;
    out->Powered = 0;
    out->SuspendedWhilePowered = 0;
    out->Started = 0;
    out->WindowLive = 0;
    out->LifetimeAdmitted = 0;
}
