/*
 * fakehost.c - the fake host of the host contract (src/include/rdcuhost.h;
 * design record 0006, "How a host test fakes the services"; roadmap task
 * 1.5): every RdcuSvc service the contract declares, each checked against
 * the context and the locks the contract allows it in (fakehost.h).
 *
 * The rules are FhRules below, one row per service, written from the
 * comment of each service in rdcuhost.h and from the lists of the
 * controller lock and of the poll and staging locks there. A row says the
 * contexts the service may be called in and whether it may be called with
 * the controller lock held, with the poll or staging lock held, and inside
 * the serial hold. Where the header's text leaves a rule open, the row takes
 * docs/roadmap.md, question 177 (a lock's list against a service's own
 * comment) or question 178 (whether the serial hold counts as a lock of the
 * contract), each its recommended option.
 *
 * Virtual time: RdcuSvcStall and the waits advance it, RdcuSvcClockMs reads
 * it. Memory: the C library's allocator with counts. Everything a service
 * is asked is recorded in the host's structure for the test to read.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdlib.h>
#include <string.h>
#include "fakehost.h"

/* ---- The rules --------------------------------------------------------- */

#define IN_W        0x01u   /* work */
#define IN_D        0x02u   /* deferred */
#define IN_I        0x04u   /* interrupt */
#define UNDER_CTL   0x08u   /* with the controller lock held */
#define UNDER_INNER 0x10u   /* with the poll or the staging lock held */
#define UNDER_SER   0x20u   /* inside the serial hold */
#define UNDER_TIMER 0x40u   /* with the timer lock held (0.13) */

#define ANY         (IN_W | IN_D | IN_I)
#define WD          (IN_W | IN_D)
#define ALL_LOCKS   (UNDER_CTL | UNDER_INNER | UNDER_SER)

typedef struct FhRule {
    const char *Name;
    unsigned    Flags;
} FH_RULE;

/*
 * A service that may wait is called with no lock of the contract held and
 * not inside the serial hold ("No lock is held at a wait"; the serial hold:
 * "no wait anywhere in the held interval"). A service named in the
 * controller lock's list ("With it held the core calls only") takes
 * UNDER_CTL; one named in the poll and staging locks' list takes
 * UNDER_INNER; a service whose own comment says "with any lock of the
 * contract held or none" takes both (question 177). A service whose comment
 * says "no lock of the contract held" or "no contract lock held" is refused
 * inside the serial hold (question 178), apart from the controller lock,
 * which the serial hold's comment lets the core take inside it. The
 * register accessors' lists cover port I/O, which the header's "Registers"
 * part declares with them.
 */
static const FH_RULE FhRules[FH_SVC_COUNT] = {
    { "RdcuSvcMemAlloc",        WD | UNDER_SER },           /* work, deferred; never waits */
    { "RdcuSvcMemFree",         WD | UNDER_SER },
    { "RdcuSvcDmaAlloc",        IN_W },                     /* work; may wait */
    { "RdcuSvcDmaFree",         IN_W },
    { "RdcuSvcDmaKeep",         ANY | UNDER_SER },          /* any; not in the locks' lists */
    { "RdcuSvcBusMasterOff",    IN_W },                     /* work; lock not held; may wait */
    { "RdcuSvcCtlLock",         WD | UNDER_SER },           /* deferred, work; no contract lock held on entry */
    { "RdcuSvcCtlUnlock",       WD | ALL_LOCKS },
    { "RdcuSvcPollLock",        WD | UNDER_CTL | UNDER_SER },   /* inside the controller lock or alone */
    { "RdcuSvcPollUnlock",      WD | ALL_LOCKS },
    { "RdcuSvcStageLock",       WD | UNDER_CTL | UNDER_SER },
    { "RdcuSvcStageUnlock",     WD | ALL_LOCKS },
    { "RdcuSvcSerialHold",      IN_W },                     /* work; no contract lock held on entry */
    { "RdcuSvcSerialUnhold",    IN_W | UNDER_SER },
    { "RdcuSvcAtomicAdd",       ANY | ALL_LOCKS | UNDER_TIMER },    /* any; any lock held or none */
    { "RdcuSvcAtomicXchg",      ANY | ALL_LOCKS | UNDER_TIMER },
    { "RdcuSvcIrqSync",         WD | UNDER_CTL | UNDER_SER },   /* never with the poll or staging lock */
    { "RdcuSvcDeliveryPolled",  ANY | UNDER_SER },          /* any; not in the locks' lists */
    { "RdcuSvcStall",           ANY | ALL_LOCKS },          /* any; in both lists */
    { "RdcuSvcSleep",           IN_W },                     /* work; may wait */
    { "RdcuSvcClockMs",         ANY | ALL_LOCKS | UNDER_TIMER },    /* the timer lock's list too */
    { "RdcuSvcClockFine",       ANY | ALL_LOCKS },
    { "RdcuSvcKick",            ANY | ALL_LOCKS },          /* in both lists */
    { "RdcuSvcWakeWork",        ANY | UNDER_CTL | UNDER_SER },  /* in the controller lock's list only */
    { "RdcuSvcDeferAt",         ANY | ALL_LOCKS | UNDER_TIMER },    /* any lock held or none */
    { "RdcuSvcTickWant",        ANY | ALL_LOCKS },          /* any lock held or none (question 177) */
    { "RdcuSvcEventInit",       ANY | UNDER_SER },          /* any; not in the locks' lists */
    { "RdcuSvcEventSet",        ANY | UNDER_CTL | UNDER_SER },  /* the controller lock's list */
    { "RdcuSvcEventReset",      ANY | UNDER_CTL | UNDER_SER },  /* the same, and G2 */
    { "RdcuSvcEventWait",       IN_W },                     /* work; may wait */
    { "RdcuSvcWaitCancel",      ANY | UNDER_SER },          /* any; not in the locks' lists */
    { "RdcuSvcWaitCancelled",   ANY | UNDER_SER },
    { "RdcuSvcPciRead",         IN_W },                     /* work; may wait */
    { "RdcuSvcPciWrite",        IN_W },
    { "RdcuSvcPciReadAt",       IN_W },
    { "RdcuSvcPhysMap",         IN_W },
    { "RdcuSvcPhysUnmap",       IN_W },
    { "RdcuSvcXbufMap",         WD },                       /* deferred, work; no lock of the contract held */
    { "RdcuSvcXbufUnmap",       WD },
    { "RdcuSvcConfigPut",       IN_W },                     /* work; may wait */
    { "RdcuSvcConfigGet",       IN_W },
    { "RdcuSvcReportFailed",    ANY | UNDER_SER },          /* any; lock not held */
    { "RdcuSvcXferKept",        WD },                       /* deferred or work; no contract lock held */
    { "RdcuSvcKeptDone",        IN_W },                     /* work; no contract lock held */
    { "RdcuSvcDevPresent",      IN_W },                     /* the upcalls: work; no lock; may wait */
    { "RdcuSvcDevAbsent",       IN_W },
    { "RdcuSvcDevAbsentDone",   IN_W },                     /* work; no lock of the contract held */
    { "RdcuSvcDevRefunction",   IN_W },
    { "RdcuSvcDevDormantAll",   IN_W },
    { "RdcuSvcLogLine",         ANY | ALL_LOCKS },          /* any; in both lists */
    { "RdcuSvcRegRead8",        ANY | ALL_LOCKS },          /* any; the register accessors */
    { "RdcuSvcRegRead16",       ANY | ALL_LOCKS },
    { "RdcuSvcRegRead32",       ANY | ALL_LOCKS },
    { "RdcuSvcRegWrite8",       ANY | ALL_LOCKS },
    { "RdcuSvcRegWrite16",      ANY | ALL_LOCKS },
    { "RdcuSvcRegWrite32",      ANY | ALL_LOCKS },
    { "RdcuSvcIoIn8",           ANY | ALL_LOCKS },
    { "RdcuSvcIoIn16",          ANY | ALL_LOCKS },
    { "RdcuSvcIoIn32",          ANY | ALL_LOCKS },
    { "RdcuSvcIoOut8",          ANY | ALL_LOCKS },
    { "RdcuSvcIoOut16",         ANY | ALL_LOCKS },
    { "RdcuSvcIoOut32",         ANY | ALL_LOCKS },
    { "RdcuSvcCtlStep",         IN_W },                     /* work; no contract lock held; may wait */
    { "RdcuSvcDevResetBegin",   IN_W },                     /* a port reset's steps: work; no lock; may wait */
    { "RdcuSvcDevResetRestore", IN_W },
    { "RdcuSvcDevResetEnd",     IN_W },
    { "RdcuSvcTimerLock",       WD | ALL_LOCKS },           /* 0.13: alone or inside any lock */
    { "RdcuSvcTimerUnlock",     WD | ALL_LOCKS | UNDER_TIMER },
    { "RdcuSvcDevRequestsIdle",  WD | UNDER_CTL | UNDER_SER },
    { "RdcuSvcDevClientState",   IN_W },
};

static const char *const FhWhyNames[] = {
    "none", "context", "controller lock held", "poll or staging lock held",
    "inside the serial hold", "not held", "another token", "stop step", "argument",
    "timer lock held"
};

const char *FhServiceName(int svc)
{
    if (svc < 0 || svc >= FH_SVC_COUNT)
        return "?";
    return FhRules[svc].Name;
}

const char *FhWhyName(int why)
{
    if (why < 0 || why > FH_WHY_TIMER_HELD)
        return "?";
    return FhWhyNames[why];
}

/* ---- The fake's state ------------------------------------------------ */

static int FhCtx;
static int CtlDepth, PollDepth, StageDepth, SerialDepth, TimerDepth;
static RDCU_HOST *CtlOwner, *PollOwner, *StageOwner, *SerialOwner, *TimerOwner;
static int ViolationCount;
static int ViolationSvc[FH_VIOLATIONS_KEPT];
static int ViolationWhy[FH_VIOLATIONS_KEPT];
static RDCU_U32 NowMs;
static RDCU_U32 NowUs;          /* microseconds past NowMs, below 1,000 */
static RDCU_U32 NowWraps;       /* times NowMs has wrapped since it was set */

unsigned FhStalls;
FH_START_SEGMENT FhStartCurrent, FhStartLast, FhStartPeak;

#define FH_TRACE_MAX 8192
static FH_SERVICE_CALL ServiceTrace[FH_TRACE_MAX];
static unsigned TraceCount, TraceDropped;
static int TraceEnabled;

void FhTraceStart(void)
{
    TraceCount = TraceDropped = 0;
    TraceEnabled = 1;
}

const FH_SERVICE_CALL *FhTraceAt(unsigned index)
{
    return index < TraceCount ? &ServiceTrace[index] : NULL;
}

unsigned FhTraceDropped(void)
{
    return TraceDropped;
}

void FhRecordStartWork(RDCU_U32 bytes_zeroed, RDCU_U32 metadata_ops)
{
    if (FhCtx != FH_CTX_WORK)
        return;
    FhStartCurrent.BytesZeroed += bytes_zeroed;
    FhStartCurrent.MetadataOps += metadata_ops;
    if (FhStartCurrent.BytesZeroed > FhStartPeak.BytesZeroed)
        FhStartPeak.BytesZeroed = FhStartCurrent.BytesZeroed;
    if (FhStartCurrent.MetadataOps > FhStartPeak.MetadataOps)
        FhStartPeak.MetadataOps = FhStartCurrent.MetadataOps;
}

int FhUnlinkUnlocked(void)
{
    return !CtlDepth && !PollDepth && !StageDepth && !SerialDepth && !TimerDepth;
}

/* The clock's check (FhClockFaults): the first and the previous reading
   since the anchor was dropped, each with the real time it was read at,
   in milliseconds and the microseconds within, and the step and rounding
   it was read under. */
static int ClockFaultCount;
static int ClockAnchored;
static RDCU_U32 ClockFirstMs, ClockPrevMs;
static RDCU_U32 ClockFirstRealMs, ClockFirstRealUs, ClockPrevRealMs, ClockPrevRealUs;
static RDCU_U32 ClockAnchorStep, ClockAnchorRound;

RDCU_U32 FhFineRate;
RDCU_U32 FhFineAdd;
RDCU_U32 FhFineCpu;
int FhClockFrozen;
RDCU_U32 FhClockStep;
RDCU_U32 FhClockRound;
RDCU_U32 FhClockSkew;
FH_STALL_HOOK FhStallHook;
void *FhStallHookContext;
FH_XCHG_HOOK FhXchgHook;
void *FhXchgHookContext;
FH_UNLOCK_HOOK FhCtlUnlockHook;
void *FhCtlUnlockHookContext;
int FhMemLive;
int FhMemHold;
static void *HeldBack[4];
static int HeldBackN;
int FhMemFailAt;
FH_MEM_HOOK FhMemHook;
void *FhMemHookContext;
int FhDmaLive;
int FhDmaFailAt;
void (*FhDmaHook)(int Live);
RDCU_SIZE FhDmaSizeLimit;
FH_DMA_ASK FhDmaAsk[FH_DMA_ASKS];
int FhDmaAskCount;
RDCU_DEVADDR FhDmaForceNext;
RDCU_U32 FhDmaNext = 0x00100000UL;
void (*FhPciWriteHook)(RDCU_HOST *Host, RDCU_U32 Offset, RDCU_U32 Length);

int FhLogLines;
int FhLogDropped;
RDCU_BOOL FhLogDrop;
char FhLogLast[256];
FH_REG_READ FhRegRead;
FH_REG_WRITE FhRegWrite;
FH_IO_IN FhIoIn;
FH_IO_OUT FhIoOut;
RDCU_U8 FhPorts[65536];

typedef struct FhDma {
    RDCU_HOST      *Host;
    void           *Raw;        /* what malloc returned */
    void           *Cpu;        /* aligned as asked */
    RDCU_SIZE       Size;
    RDCU_DEVADDR    DevAddr;
} FH_DMA;

static FH_DMA DmaBlocks[FH_DMA_MAX];

/* The fake's event, inside RDCU_EVENT's storage. */
#define FH_EVENT_MAGIC  0x46484556UL

typedef struct FhEvent {
    RDCU_U32    Magic;
    RDCU_U32    Kind;
    RDCU_U32    Signalled;
} FH_EVENT;

RDCU_C_ASSERT(FhEventFits, sizeof(FH_EVENT) <= RDCU_EVENT_SIZE);

#define TOKEN_CTL   ((RDCU_TOKEN)0x0C710C71UL)
#define TOKEN_POLL  ((RDCU_TOKEN)0x0B011B01UL)
#define TOKEN_STAGE ((RDCU_TOKEN)0x05A6E5A6UL)
#define TOKEN_TIMER ((RDCU_TOKEN)0x0713E713UL)

void FhSetContext(int ctx)
{
    FhCtx = ctx;
}

int FhContext(void)
{
    return FhCtx;
}

int FhViolations(void)
{
    return ViolationCount;
}

int FhViolationAt(int i, int *svc, int *why)
{
    if (i < 0 || i >= ViolationCount || i >= FH_VIOLATIONS_KEPT)
        return 0;
    *svc = ViolationSvc[i];
    *why = ViolationWhy[i];
    return 1;
}

int FhCtlHeld(void)
{
    return CtlDepth;
}

int FhPollHeld(void)
{
    return PollDepth;
}

int FhStageHeld(void)
{
    return StageDepth;
}

int FhSerialHeld(void)
{
    return SerialDepth;
}

int FhTimerHeld(void)
{
    return TimerDepth;
}

static void Violate(int svc, int why)
{
    if (ViolationCount < FH_VIOLATIONS_KEPT) {
        ViolationSvc[ViolationCount] = svc;
        ViolationWhy[ViolationCount] = why;
    }
    ViolationCount++;
}

/* The table's check: the context first, then the controller lock, the
   poll and staging locks and the serial hold, the first that fails
   recorded. Returns nonzero when the call is allowed. */
static int Check(int svc)
{
    unsigned f = FhRules[svc].Flags;
    unsigned need;

    if (TraceEnabled) {
        if (TraceCount < FH_TRACE_MAX) {
            FH_SERVICE_CALL *call = &ServiceTrace[TraceCount++];

            memset(call, 0, sizeof(*call));
            call->Service = svc;
            call->TimeUs = NowMs * 1000UL + NowUs;
        } else {
            TraceDropped++;
        }
    }
    switch (FhCtx) {
    case FH_CTX_WORK:      need = IN_W; break;
    case FH_CTX_DEFERRED:  need = IN_D; break;
    case FH_CTX_INTERRUPT: need = IN_I; break;
    default:               need = 0; break;
    }
    if (need == 0 || (f & need) == 0) {
        Violate(svc, FH_WHY_CONTEXT);
        return 0;
    }
    if (CtlDepth > 0 && (f & UNDER_CTL) == 0) {
        Violate(svc, FH_WHY_CTL_HELD);
        return 0;
    }
    if ((PollDepth > 0 || StageDepth > 0) && (f & UNDER_INNER) == 0) {
        Violate(svc, FH_WHY_INNER_HELD);
        return 0;
    }
    if (SerialDepth > 0 && (f & UNDER_SER) == 0) {
        Violate(svc, FH_WHY_SERIAL_HELD);
        return 0;
    }
    if (TimerDepth > 0 && (f & UNDER_TIMER) == 0) {
        Violate(svc, FH_WHY_TIMER_HELD);
        return 0;
    }
    return 1;
}

/* The table's check and the handle's. */
static int CheckHost(int svc, RDCU_HOST *host)
{
    if (!Check(svc))
        return 0;
    if (host == (RDCU_HOST *)RDCU_NULL || host->Magic != FH_HOST_MAGIC) {
        Violate(svc, FH_WHY_ARG);
        return 0;
    }
    return 1;
}

void FhHostInit(RDCU_HOST *host)
{
    memset(host, 0, sizeof(*host));
    host->Magic = FH_HOST_MAGIC;
    host->PciSize = 256;
    host->ReadAtSupplied = RDCU_TRUE;
    host->PhysSupplied = RDCU_TRUE;
    host->XbufSupplied = RDCU_TRUE;
    host->SerialUnique = RDCU_TRUE;
    host->PersistentKept = RDCU_TRUE;
    host->AbsentDoneAnswer = RDCU_TRUE;
    host->RequestsIdleAnswer = RDCU_TRUE;
}

static void *GiveCpu;
static RDCU_DEVADDR GiveDev;
static RDCU_SIZE GiveSize;

void FhDmaGive(void *cpu, RDCU_DEVADDR devaddr, RDCU_SIZE size)
{
    GiveCpu = cpu;
    GiveDev = devaddr;
    GiveSize = size;
}

/* Test setup in work context, with no contract lock or callback active. */
void FhReset(void)
{
    int i;

    TraceEnabled = 0;
    TraceCount = TraceDropped = 0;
    FhStalls = 0;
    memset(&FhStartCurrent, 0, sizeof(FhStartCurrent));
    memset(&FhStartLast, 0, sizeof(FhStartLast));
    memset(&FhStartPeak, 0, sizeof(FhStartPeak));
    FhCtx = FH_CTX_NONE;
    CtlDepth = PollDepth = StageDepth = SerialDepth = TimerDepth = 0;
    CtlOwner = PollOwner = StageOwner = SerialOwner = TimerOwner = (RDCU_HOST *)RDCU_NULL;
    ViolationCount = 0;
    NowMs = 0;
    NowUs = 0;
    NowWraps = 0;
    FhFineRate = 0;
    FhFineAdd = 0;
    FhFineCpu = 0;
    FhClockFrozen = 0;
    FhClockStep = 0;
    FhClockRound = 0;
    FhClockSkew = 0;
    ClockFaultCount = 0;
    ClockAnchored = 0;
    FhStallHook = (FH_STALL_HOOK)0;
    FhXchgHook = (FH_XCHG_HOOK)0;
    FhCtlUnlockHook = (FH_UNLOCK_HOOK)0;
    GiveCpu = NULL;
    FhMemDrop();
    FhMemLive = 0;
    FhMemFailAt = 0;
    FhMemHook = (FH_MEM_HOOK)0;
    for (i = 0; i < FH_DMA_MAX; i++) {
        if (DmaBlocks[i].Raw != NULL)
            free(DmaBlocks[i].Raw);
    }
    memset(DmaBlocks, 0, sizeof(DmaBlocks));
    FhDmaLive = 0;
    FhDmaFailAt = 0;
    FhDmaHook = NULL;
    FhDmaSizeLimit = 0;
    FhDmaForceNext = 0;
    FhDmaNext = 0x00100000UL;
    FhPciWriteHook = NULL;
    FhBeforeIrqSync = NULL;
    FhAfterIrqSync = NULL;
    FhLogLines = 0;
    FhLogDropped = 0;
    FhLogDrop = RDCU_FALSE;
    FhLogLast[0] = '\0';
    FhRegRead = (FH_REG_READ)0;
    FhRegWrite = (FH_REG_WRITE)0;
    FhIoIn = (FH_IO_IN)0;
    FhIoOut = (FH_IO_OUT)0;
    memset(FhPorts, 0, sizeof(FhPorts));
}

void FhRestart(RDCU_HOST *host)
{
    memset(host->Store[0], 0, sizeof(host->Store[0]));
    memset(host->StoreHas[0], 0, sizeof(host->StoreHas[0]));
}

void FhSetClock(RDCU_U32 ms)
{
    NowMs = ms;
    NowUs = 0;
    NowWraps = 0;
    /* real time set, not passed: no reading before compares with one after */
    ClockAnchored = 0;
}

int FhClockFaults(void)
{
    return ClockFaultCount;
}

/* Whether a reading v keeps the bound against an earlier reading w, the
   real time between them passed microseconds: v - w never below 0 and
   differing from passed by less than a step. Unsigned arithmetic, modulo
   2^32, so that the reading's count may wrap; passed is below
   FH_CLOCK_RANGE_MS milliseconds, which ClockCheck keeps it below. A
   reading further ahead than the time passed allows fails before its
   product could wrap; a reading that went back is one of them, its
   difference modulo 2^32 far above any time passed in the range. */
#define FH_CLOCK_RANGE_MS   1800000UL       /* 30 minutes of real time */

static int ClockPairHolds(RDCU_U32 v, RDCU_U32 w, RDCU_U32 passed, RDCU_U32 stepUs)
{
    RDCU_U32 read = v - w;
    RDCU_U32 readUs;
    RDCU_U32 diff;

    if (read > passed / 1000UL + stepUs / 1000UL + 1UL)
        return 0;
    readUs = read * 1000UL;
    diff = readUs > passed ? readUs - passed : passed - readUs;
    return diff < stepUs;
}

/* The real time since an anchor at (ms, us), in microseconds, through
   *passed; 0 when it is FH_CLOCK_RANGE_MS milliseconds or more, judged on
   the millisecond count before any product is made, so that a gap of any
   length is seen as one. */
static int ClockSince(RDCU_U32 ms, RDCU_U32 us, RDCU_U32 *passed)
{
    RDCU_U32 dms = NowMs - ms;

    if (dms >= FH_CLOCK_RANGE_MS)
        return 0;
    *passed = dms * 1000UL + NowUs - us;
    return 1;
}

static void ClockAnchor(RDCU_U32 v)
{
    ClockFirstMs = ClockPrevMs = v;
    ClockFirstRealMs = ClockPrevRealMs = NowMs;
    ClockFirstRealUs = ClockPrevRealUs = NowUs;
}

static void ClockCheck(RDCU_U32 v)
{
    RDCU_U32 stepUs = (FhClockStep > 1 ? FhClockStep : 1UL) * 1000UL;
    RDCU_U32 sincePrev, sinceFirst;

    if (!ClockAnchored || ClockAnchorStep != FhClockStep || ClockAnchorRound != FhClockRound) {
        ClockAnchored = 1;
        ClockAnchorStep = FhClockStep;
        ClockAnchorRound = FhClockRound;
        ClockAnchor(v);
        return;
    }
    /* Past the range the pair compared is the previous reading alone: the
       first is moved to it, or, after a gap as long as the range, both
       start again at this reading, unchecked. */
    if (!ClockSince(ClockPrevRealMs, ClockPrevRealUs, &sincePrev)) {
        ClockAnchor(v);
        return;
    }
    if (!ClockSince(ClockFirstRealMs, ClockFirstRealUs, &sinceFirst)) {
        ClockFirstMs = ClockPrevMs;
        ClockFirstRealMs = ClockPrevRealMs;
        ClockFirstRealUs = ClockPrevRealUs;
        sinceFirst = sincePrev;
    }
    if (!ClockPairHolds(v, ClockFirstMs, sinceFirst, stepUs) ||
        !ClockPairHolds(v, ClockPrevMs, sincePrev, stepUs))
        ClockFaultCount++;
    ClockPrevMs = v;
    ClockPrevRealMs = NowMs;
    ClockPrevRealUs = NowUs;
}

/* One virtual millisecond of a wait: the clock, then the test's hook in
   deferred context, as a host with no thread runs the deferred entry. */
static void WaitStep(RDCU_HOST *host)
{
    int saved;
    FhAdvanceUs(1000);
    if (host->WaitHook != (FH_WAIT_HOOK)0) {
        saved = FhCtx;
        FhCtx = FH_CTX_DEFERRED;
        host->WaitHook(host, host->WaitHookContext);
        FhCtx = saved;
    }
}

/* ---- Memory ------------------------------------------------------------ */

void *RdcuSvcMemAlloc(RDCU_SIZE size)
{
    void *p;
    Check(FH_SVC_MEM_ALLOC);
    if (FhMemHook != (FH_MEM_HOOK)0) {
        FH_MEM_HOOK h = FhMemHook;
        FhMemHook = (FH_MEM_HOOK)0;
        h(FhMemHookContext);
    }
    if (FhMemFailAt > 0 && --FhMemFailAt == 0)
        return RDCU_NULL;
    p = calloc(1, size ? (size_t)size : 1);
    if (p != NULL)
        FhMemLive++;
    return p;
}

void RdcuSvcMemFree(void *p)
{
    Check(FH_SVC_MEM_FREE);
    if (p == NULL)
        return;
    if (FhMemHold && HeldBackN < (int)(sizeof(HeldBack) / sizeof(HeldBack[0]))) {
        HeldBack[HeldBackN++] = p;
    } else {
        free(p);
    }
    FhMemLive--;
}

void FhMemDrop(void)
{
    FhMemHold = 0;
    while (HeldBackN > 0) {
        free(HeldBack[--HeldBackN]);
    }
}

static int IsPowerOfTwo(RDCU_SIZE v)
{
    return v != 0 && (v & (v - 1)) == 0;
}

void *RdcuSvcDmaAlloc(RDCU_HOST *host, RDCU_SIZE size, RDCU_SIZE align,
                      RDCU_SIZE boundary, RDCU_DEVADDR *devaddr)
{
    int i;
    RDCU_UPTR at, raw;
    RDCU_U32 dev;
    FH_DMA *b = (FH_DMA *)NULL;

    CheckHost(FH_SVC_DMA_ALLOC, host);
    *devaddr = 0;
    if (FhDmaAskCount < FH_DMA_ASKS) {
        FhDmaAsk[FhDmaAskCount].Size = size;
        FhDmaAsk[FhDmaAskCount].Align = align;
        FhDmaAsk[FhDmaAskCount].Boundary = boundary;
        FhDmaAskCount++;
    }
    if (size == 0 || !IsPowerOfTwo(align) || !IsPowerOfTwo(boundary) || boundary < RDCU_PAGE_SIZE) {
        Violate(FH_SVC_DMA_ALLOC, FH_WHY_ARG);
        return RDCU_NULL;
    }
    if (size > boundary)
        return RDCU_NULL;
    if (FhDmaHook != NULL)
        FhDmaHook(FhDmaLive);
    if ((FhDmaSizeLimit && size > FhDmaSizeLimit) ||
        (FhDmaFailAt > 0 && --FhDmaFailAt == 0))
        return RDCU_NULL;
    for (i = 0; i < FH_DMA_MAX; i++) {
        if (DmaBlocks[i].Raw == NULL) {
            b = &DmaBlocks[i];
            break;
        }
    }
    FhRecordStartWork(0, (RDCU_U32)(i + (i < FH_DMA_MAX)));
    if (b == (FH_DMA *)NULL)
        return RDCU_NULL;
    /* The device address: aligned, moved to the next boundary when the
       block would cross one, and below 4 GB. */
    dev = (RDCU_U32)((FhDmaNext + (RDCU_U32)align - 1) & ~((RDCU_U32)align - 1));
    if (dev < FhDmaNext)
        return RDCU_NULL;
    if ((dev & ~((RDCU_U32)boundary - 1)) != ((dev + (RDCU_U32)size - 1) & ~((RDCU_U32)boundary - 1))) {
        dev = (dev + (RDCU_U32)boundary - 1) & ~((RDCU_U32)boundary - 1);
        if (dev == 0)
            return RDCU_NULL;
    }
    if ((RDCU_U32)(dev + (RDCU_U32)size - 1) < dev)
        return RDCU_NULL;
    b->Raw = calloc(1, (size_t)(size + align));
    if (b->Raw == NULL)
        return RDCU_NULL;
    FhRecordStartWork(0, 1);
    if (GiveCpu != NULL && GiveSize >= size && (GiveDev & ((RDCU_U32)align - 1)) == 0 &&
        (GiveDev & ~((RDCU_U32)boundary - 1)) == ((GiveDev + (RDCU_U32)size - 1) & ~((RDCU_U32)boundary - 1))) {
        memset(GiveCpu, 0, (size_t)size);
        b->Cpu = GiveCpu;
        b->Size = size;
        b->Host = host;
        b->DevAddr = GiveDev;
        GiveCpu = NULL;
        FhDmaLive++;
        *devaddr = b->DevAddr;
        return b->Cpu;
    }
    if (FhDmaForceNext != 0) {
        dev = FhDmaForceNext;
        FhDmaForceNext = 0;
    }
    raw = (RDCU_UPTR)b->Raw;
    at = (raw + align - 1) & ~(RDCU_UPTR)(align - 1);
    b->Cpu = (void *)at;
    b->Size = size;
    b->Host = host;
    b->DevAddr = dev;
    FhDmaNext = dev + (RDCU_U32)size;
    FhDmaLive++;
    *devaddr = dev;
    return b->Cpu;
}

void RdcuSvcDmaFree(RDCU_HOST *host, void *p, RDCU_SIZE size)
{
    int i;
    CheckHost(FH_SVC_DMA_FREE, host);
    for (i = 0; i < FH_DMA_MAX; i++) {
        if (DmaBlocks[i].Raw != NULL && DmaBlocks[i].Cpu == p) {
            if (DmaBlocks[i].Size != size || DmaBlocks[i].Host != host)
                Violate(FH_SVC_DMA_FREE, FH_WHY_ARG);
            free(DmaBlocks[i].Raw);
            memset(&DmaBlocks[i], 0, sizeof(DmaBlocks[i]));
            FhDmaLive--;
            FhRecordStartWork(0, (RDCU_U32)i + 2);
            return;
        }
    }
    FhRecordStartWork(0, FH_DMA_MAX);
    Violate(FH_SVC_DMA_FREE, FH_WHY_ARG);
}

void *FhDmaCpu(RDCU_DEVADDR addr, RDCU_SIZE bytes)
{
    int i;
    for (i = 0; i < FH_DMA_MAX; i++) {
        if (DmaBlocks[i].Raw != NULL && addr >= DmaBlocks[i].DevAddr &&
            addr - DmaBlocks[i].DevAddr < DmaBlocks[i].Size &&
            bytes <= DmaBlocks[i].Size - (RDCU_SIZE)(addr - DmaBlocks[i].DevAddr)) {
            return (RDCU_U8 *)DmaBlocks[i].Cpu + (addr - DmaBlocks[i].DevAddr);
        }
    }
    return RDCU_NULL;
}

void RdcuSvcDmaKeep(RDCU_HOST *host)
{
    CheckHost(FH_SVC_DMA_KEEP, host);
    host->DmaKept++;
}

RDCU_STATUS RdcuSvcBusMasterOff(RDCU_HOST *host)
{
    CheckHost(FH_SVC_BUS_MASTER_OFF, host);
    host->BusMasterOffs++;
    return host->BusMasterAnswer;
}

/* ---- Locks ------------------------------------------------------------- */

/* Each lock is one controller's (the header: per-controller locks, choice
   4 (b)): the fake keeps the controller that took it and gives a token
   that names both the lock and the controller, so an unlock by another
   controller, or with another lock's or another controller's token, is
   refused and leaves the lock held. */
static RDCU_TOKEN TokenOf(RDCU_TOKEN lock, RDCU_HOST *host)
{
    return (RDCU_TOKEN)(lock ^ (RDCU_UPTR)host);
}

/* An unlock's checks: held, by this controller, with its token. Returns
   nonzero when the lock is to be released. */
static int Release(int svc, int depth, RDCU_HOST *owner, RDCU_HOST *host,
                   RDCU_TOKEN token, RDCU_TOKEN lock)
{
    if (depth == 0 || owner != host) {
        Violate(svc, FH_WHY_NOT_HELD);
        return 0;
    }
    if (token != TokenOf(lock, host)) {
        Violate(svc, FH_WHY_TOKEN);
        return 0;
    }
    return 1;
}

RDCU_TOKEN RdcuSvcCtlLock(RDCU_HOST *host)
{
    CheckHost(FH_SVC_CTL_LOCK, host);
    CtlDepth++;
    CtlOwner = host;
    return TokenOf(TOKEN_CTL, host);
}

void RdcuSvcCtlUnlock(RDCU_HOST *host, RDCU_TOKEN token)
{
    FH_UNLOCK_HOOK hook;

    CheckHost(FH_SVC_CTL_UNLOCK, host);
    if (!Release(FH_SVC_CTL_UNLOCK, CtlDepth, CtlOwner, host, token, TOKEN_CTL))
        return;
    if (--CtlDepth == 0)
        CtlOwner = (RDCU_HOST *)RDCU_NULL;
    /* Another context that waited for the lock goes first once it is free
       (record 0061, step 2): run once, the hook cleared before it runs. */
    if (CtlDepth == 0 && FhCtlUnlockHook != (FH_UNLOCK_HOOK)0) {
        hook = FhCtlUnlockHook;
        FhCtlUnlockHook = (FH_UNLOCK_HOOK)0;
        hook(host, FhCtlUnlockHookContext);
    }
}

RDCU_TOKEN RdcuSvcPollLock(RDCU_HOST *host)
{
    CheckHost(FH_SVC_POLL_LOCK, host);
    PollDepth++;
    PollOwner = host;
    return TokenOf(TOKEN_POLL, host);
}

void RdcuSvcPollUnlock(RDCU_HOST *host, RDCU_TOKEN token)
{
    CheckHost(FH_SVC_POLL_UNLOCK, host);
    if (!Release(FH_SVC_POLL_UNLOCK, PollDepth, PollOwner, host, token, TOKEN_POLL))
        return;
    if (--PollDepth == 0)
        PollOwner = (RDCU_HOST *)RDCU_NULL;
}

RDCU_TOKEN RdcuSvcStageLock(RDCU_HOST *host)
{
    CheckHost(FH_SVC_STAGE_LOCK, host);
    StageDepth++;
    StageOwner = host;
    return TokenOf(TOKEN_STAGE, host);
}

void RdcuSvcStageUnlock(RDCU_HOST *host, RDCU_TOKEN token)
{
    CheckHost(FH_SVC_STAGE_UNLOCK, host);
    if (!Release(FH_SVC_STAGE_UNLOCK, StageDepth, StageOwner, host, token, TOKEN_STAGE))
        return;
    if (--StageDepth == 0)
        StageOwner = (RDCU_HOST *)RDCU_NULL;
}

/* The timer lock (0.13; record 0061, gap T1): the innermost, so a lock of
   the contract taken inside it is refused by the table's check, and only
   the timer lock's list (RdcuSvcClockMs, RdcuSvcDeferAt, the atomic
   operations) is called with it held. */
RDCU_TOKEN RdcuSvcTimerLock(RDCU_HOST *host)
{
    CheckHost(FH_SVC_TIMER_LOCK, host);
    TimerDepth++;
    TimerOwner = host;
    return TokenOf(TOKEN_TIMER, host);
}

void RdcuSvcTimerUnlock(RDCU_HOST *host, RDCU_TOKEN token)
{
    CheckHost(FH_SVC_TIMER_UNLOCK, host);
    if (!Release(FH_SVC_TIMER_UNLOCK, TimerDepth, TimerOwner, host, token, TOKEN_TIMER))
        return;
    if (--TimerDepth == 0)
        TimerOwner = (RDCU_HOST *)RDCU_NULL;
}

RDCU_BOOL RdcuSvcSerialHold(RDCU_HOST *host, RDCU_DEV *dev)
{
    (void)dev;
    CheckHost(FH_SVC_SERIAL_HOLD, host);
    host->SerialHolds++;
    if (host->SerialNoLock)
        return host->SerialUnique;
    SerialDepth++;
    SerialOwner = host;
    return host->SerialUnique;
}

void RdcuSvcSerialUnhold(RDCU_HOST *host)
{
    CheckHost(FH_SVC_SERIAL_UNHOLD, host);
    host->SerialUnholds++;
    if (host->SerialNoLock)
        return;
    if (SerialDepth == 0 || SerialOwner != host) {
        Violate(FH_SVC_SERIAL_UNHOLD, FH_WHY_NOT_HELD);
        return;
    }
    if (--SerialDepth == 0)
        SerialOwner = (RDCU_HOST *)RDCU_NULL;
}

/* ---- Atomic operations --------------------------------------------- */

RDCU_U32 RdcuSvcAtomicAdd(volatile RDCU_U32 *p, RDCU_I32 delta)
{
    Check(FH_SVC_ATOMIC_ADD);
    if (delta != 1 && delta != -1)
        Violate(FH_SVC_ATOMIC_ADD, FH_WHY_ARG);
    *p = *p + (RDCU_U32)delta;
    return *p;
}

void FhOrderSnapshot(volatile RDCU_U32 *word, RDCU_U32 value, void *context)
{
    FH_ORDER_SNAPSHOT *snapshot = context;
    unsigned i;

    (void)word;
    (void)value;
    for (i = 0; i < snapshot->Count; ++i)
        snapshot->Before[i] = snapshot->Words[i];
    snapshot->Hits++;
}

RDCU_U32 RdcuSvcAtomicXchg(volatile RDCU_U32 *p, RDCU_U32 value)
{
    RDCU_U32 old;
    Check(FH_SVC_ATOMIC_XCHG);
    if (FhXchgHook != (FH_XCHG_HOOK)0)
        FhXchgHook(p, value, FhXchgHookContext);
    old = *p;
    *p = value;
    return old;
}

/* ---- The interrupt ----------------------------------------------------- */

int FhIrqSyncDepth;
void (*FhBeforeIrqSync)(RDCU_HOST *Host);
void (*FhAfterIrqSync)(RDCU_HOST *Host);

/* Deferred or work context, with or without the controller lock.
   Calls fn in interrupt context before stop step 4. */
RDCU_U32 RdcuSvcIrqSync(RDCU_HOST *host, RDCU_IRQ_FN fn, void *context)
{
    int saved;
    RDCU_U32 r;
    CheckHost(FH_SVC_IRQ_SYNC, host);
    if (host != RDCU_NULL) {
        host->IrqSyncCalls++;
        if (host->StopStep >= 4)
            Violate(FH_SVC_IRQ_SYNC, FH_WHY_STOP_STEP);
    }
    saved = FhCtx;
    FhCtx = FH_CTX_INTERRUPT;
    if (FhBeforeIrqSync != NULL)
        FhBeforeIrqSync(host);
    FhIrqSyncDepth++;
    r = fn(context);
    FhIrqSyncDepth--;
    if (FhAfterIrqSync != NULL)
        FhAfterIrqSync(host);
    FhCtx = saved;
    return r;
}

void RdcuSvcDeliveryPolled(RDCU_HOST *host)
{
    CheckHost(FH_SVC_DELIVERY_POLLED, host);
    host->DeliveryPolled++;
}

/* ---- Time -------------------------------------------------------------- */

RDCU_U32 FhWallUs(void)
{
    return NowMs * 1000UL + NowUs;
}

void FhAdvanceUs(RDCU_U32 us)
{
    RDCU_U32 was = NowMs;

    NowUs += us % 1000UL;
    NowMs += us / 1000UL + NowUs / 1000UL;
    NowUs %= 1000UL;
    /* a stall moves at most 4,294,968 ms, so at most one wrap */
    if (NowMs < was)
        NowWraps++;
}

void RdcuSvcStall(RDCU_U32 us)
{
    Check(FH_SVC_STALL);
    FhStalls++;
    if (FhCtx == FH_CTX_WORK) {
        FhStartCurrent.StallUs += us;
        if (FhStartCurrent.StallUs > FhStartPeak.StallUs)
            FhStartPeak.StallUs = FhStartCurrent.StallUs;
    }
    FhAdvanceUs(us);
    if (FhStallHook != (FH_STALL_HOOK)0)
        FhStallHook(us, FhStallHookContext);
}

/* Fake service context. The cancel word remains visible to the core. */
static int SleepCancelled(RDCU_HOST *host)
{
    return host->Cancel != RDCU_CANCEL_NONE &&
           (!host->StopWaits || host->Cancel == RDCU_CANCEL_GONE);
}

RDCU_U32 RdcuSvcSleep(RDCU_HOST *host, RDCU_U32 ms)
{
    RDCU_U32 done, guard, start, late = 0;

    if (!CheckHost(FH_SVC_SLEEP, host))
        return RDCU_WAIT_CANCELLED;
    host->Sleeps++;
    if (host->CancelAtSleep != 0 && --host->CancelAtSleep == 0)
        host->Cancel = host->CancelAtSleepReason != 0 ? host->CancelAtSleepReason : RDCU_CANCEL_STOPPING;
    if (SleepCancelled(host))
        return RDCU_WAIT_CANCELLED;
    if (ms != 0 && host->PumpPeriodMs != 0) {
        host->Parks++;
        FhStartLast = FhStartCurrent;
        memset(&FhStartCurrent, 0, sizeof(FhStartCurrent));
        late = host->WakeLateMs < host->PumpPeriodMs ? host->WakeLateMs : host->PumpPeriodMs;
    }
    guard = ms ? host->SleepGuardMs : 0;
    start = guard ? RdcuSvcClockMs() : 0;
    ms += guard;
    for (done = 0; done < ms;) {
        if (SleepCancelled(host))
            return RDCU_WAIT_CANCELLED;
        WaitStep(host);
        done = guard ? RdcuSvcClockMs() - start : done + 1;
    }
    for (done = 0; done < late; done++) {
        if (SleepCancelled(host))
            return RDCU_WAIT_CANCELLED;
        WaitStep(host);
    }
    /* The time has passed in full; a cancel set at its last step still
       ends the sleep cancelled, as a host would see the word first. */
    if (SleepCancelled(host))
        return RDCU_WAIT_CANCELLED;
    return RDCU_WAIT_ELAPSED;
}

/* The phase of real time within a step: the remainder of the whole count
   of milliseconds, NowWraps * 2^32 + NowMs, divided by step, taken without
   a wider type, so that a step that does not divide 2^32 keeps its phase
   across the wrap of NowMs. */
static RDCU_U32 ClockPhase(RDCU_U32 step)
{
    RDCU_U32 wrapRem = (0xFFFFFFFFUL % step + 1UL) % step;

    return ((NowWraps % step) * wrapRem % step + NowMs % step) % step;
}

RDCU_U32 RdcuSvcClockMs(void)
{
    RDCU_U32 v;
    RDCU_U32 r;

    Check(FH_SVC_CLOCK_MS);
    if (FhClockFrozen)
        return 1234;
    if (FhClockStep <= 1) {
        v = NowMs;
    } else {
        /* floored, or rounded to the nearest with a half up, of the whole
           count, then taken modulo 2^32 */
        r = ClockPhase(FhClockStep);
        v = NowMs - r;
        if (FhClockRound && r * 2UL >= FhClockStep)
            v += FhClockStep;
    }
    v += FhClockSkew;
    ClockCheck(v);
    return v;
}

void RdcuSvcClockFine(RDCU_U32 *lo, RDCU_U32 *hi, RDCU_U32 *cpu)
{
    Check(FH_SVC_CLOCK_FINE);
    /* The low word only: a test's virtual time stays far below a wrap of
       the count at any rate it sets. */
    *lo = FhFineRate == 0 ? 0 : NowMs * FhFineRate + (NowUs * FhFineRate) / 1000UL + FhFineAdd;
    *hi = 0;
    *cpu = FhFineCpu;
}

/* ---- Deferred work and waiting --------------------------------------- */

void RdcuSvcKick(RDCU_HOST *host)
{
    CheckHost(FH_SVC_KICK, host);
    host->Kicks++;
}

void RdcuSvcWakeWork(RDCU_HOST *host)
{
    CheckHost(FH_SVC_WAKE_WORK, host);
    host->Wakes++;
}

void RdcuSvcDeferAt(RDCU_HOST *host, RDCU_U32 ms)
{
    RDCU_U32 due;
    CheckHost(FH_SVC_DEFER_AT, host);
    due = NowMs + ms;
    host->DeferAsks++;
    /* Only the earliest asked run is kept, compared modulo 2^32. */
    if (!host->DeferPending || (RDCU_I32)(due - host->DeferDue) < 0) {
        host->DeferDue = due;
        host->DeferPending = RDCU_TRUE;
    }
}

void RdcuSvcTickWant(RDCU_HOST *host, RDCU_U32 us)
{
    CheckHost(FH_SVC_TICK_WANT, host);
    host->TickWantUs = us;
    host->TickWants++;
}

static FH_EVENT *EventOf(int svc, RDCU_EVENT *ev)
{
    FH_EVENT *e = (FH_EVENT *)ev->Storage;
    if (e->Magic != FH_EVENT_MAGIC)
        Violate(svc, FH_WHY_ARG);
    return e;
}

void RdcuSvcEventInit(RDCU_HOST *host, RDCU_EVENT *ev, RDCU_U32 kind)
{
    FH_EVENT *e = (FH_EVENT *)ev->Storage;
    CheckHost(FH_SVC_EVENT_INIT, host);
    if (kind != RDCU_EVENT_SYNCHRONIZATION && kind != RDCU_EVENT_NOTIFICATION)
        Violate(FH_SVC_EVENT_INIT, FH_WHY_ARG);
    e->Magic = FH_EVENT_MAGIC;
    e->Kind = kind;
    e->Signalled = 0;
}

void RdcuSvcEventSet(RDCU_HOST *host, RDCU_EVENT *ev)
{
    CheckHost(FH_SVC_EVENT_SET, host);
    EventOf(FH_SVC_EVENT_SET, ev)->Signalled = 1;
}

void RdcuSvcEventReset(RDCU_HOST *host, RDCU_EVENT *ev)
{
    CheckHost(FH_SVC_EVENT_RESET, host);
    EventOf(FH_SVC_EVENT_RESET, ev)->Signalled = 0;
}

RDCU_U32 RdcuSvcEventWait(RDCU_HOST *host, RDCU_EVENT *ev, RDCU_U32 ms)
{
    RDCU_U32 done = 0;
    RDCU_U32 start = NowMs;
    FH_EVENT *e;
    CheckHost(FH_SVC_EVENT_WAIT, host);
    e = EventOf(FH_SVC_EVENT_WAIT, ev);
    for (;;) {
        /* Cancelled over signalled over timed out. */
        if (host->Cancel != RDCU_CANCEL_NONE)
            return RDCU_WAIT_CANCELLED;
        if (e->Signalled) {
            if (e->Kind == RDCU_EVENT_SYNCHRONIZATION)
                e->Signalled = 0;
            return RDCU_WAIT_SIGNALLED;
        }
        if (done >= ms || (host->EventByClock && NowMs - start >= ms))
            return RDCU_WAIT_TIMED_OUT;
        WaitStep(host);
        done++;
    }
}

void RdcuSvcWaitCancel(RDCU_HOST *host, RDCU_U32 reason)
{
    CheckHost(FH_SVC_WAIT_CANCEL, host);
    if (reason != RDCU_CANCEL_STOPPING && reason != RDCU_CANCEL_GONE) {
        Violate(FH_SVC_WAIT_CANCEL, FH_WHY_ARG);
        return;
    }
    /* Gone replaces stopping, never the other way. */
    if (host->Cancel != RDCU_CANCEL_GONE)
        host->Cancel = reason;
}

RDCU_U32 RdcuSvcWaitCancelled(RDCU_HOST *host)
{
    CheckHost(FH_SVC_WAIT_CANCELLED, host);
    if (host->CancelAtRead != 0 && --host->CancelAtRead == 0)
        host->Cancel = RDCU_CANCEL_STOPPING;
    return host->Cancel;
}

/* ---- PCI configuration ----------------------------------------------- */

/* Work context, no contract lock held. */
RDCU_STATUS RdcuSvcPciRead(RDCU_HOST *host, RDCU_U32 offset, void *buffer,
                           RDCU_U32 length, RDCU_U32 *moved)
{
    RDCU_U32 n;
    CheckHost(FH_SVC_PCI_READ, host);
    *moved = 0;
    host->PciReads++;
    memset(buffer, 0, (size_t)length);
    if (length == 0)
        return RDCU_E_PARAM;
    if (host->PciFail != RDCU_OK)
        return host->PciFail;
    if (offset >= host->PciSize)
        return RDCU_E_SHORT;
    n = host->PciSize - offset < length ? host->PciSize - offset : length;
    if (host->PciReadFail != RDCU_OK)
        return host->PciReadFail;
    memcpy(buffer, host->Pci + offset, (size_t)n);
    *moved = n;
    return n == length ? RDCU_OK : RDCU_E_SHORT;
}

/* Work context, no contract lock held. The hook sees the bytes written. */
/* Test context, after the PCI call whose arguments are checked. */
int FhPciCommandAt(RDCU_HOST *Host, unsigned Index, RDCU_U32 Offset,
                   RDCU_U32 Length, RDCU_U32 Value)
{
    return Index < Host->PciCommandWrites &&
           Index < sizeof(Host->PciCommandTrace) / sizeof(Host->PciCommandTrace[0]) &&
           Host->PciCommandTrace[Index].Offset == Offset &&
           Host->PciCommandTrace[Index].Length == Length &&
           Host->PciCommandTrace[Index].Value == Value;
}

RDCU_STATUS RdcuSvcPciWrite(RDCU_HOST *host, RDCU_U32 offset,
                            const void *buffer, RDCU_U32 length,
                            RDCU_U32 *moved)
{
    RDCU_U32 n;
    RDCU_STATUS write;
    CheckHost(FH_SVC_PCI_WRITE, host);
    *moved = 0;
    host->PciWrites++;
    if (offset == 5)
        host->PciCommandHighWrites++;
    if (offset == 4 || offset == 5) {
        unsigned index = host->PciCommandWrites++;
        const RDCU_U8 *bytes = (const RDCU_U8 *)buffer;
        RDCU_U32 value = 0;
        RDCU_U32 i;

        for (i = 0; i < length && i < 4; i++) {
            value |= (RDCU_U32)bytes[i] << (i * 8);
        }
        if (index < sizeof(host->PciCommandTrace) / sizeof(host->PciCommandTrace[0])) {
            host->PciCommandTrace[index].Offset = offset;
            host->PciCommandTrace[index].Length = length;
            host->PciCommandTrace[index].Value = value;
        }
    }
    if (length == 0)
        return RDCU_E_PARAM;
    if (host->PciFail != RDCU_OK)
        return host->PciFail;
    if (offset >= host->PciSize)
        return RDCU_E_SHORT;
    n = host->PciSize - offset < length ? host->PciSize - offset : length;
    write = host->PciWriteNext;
    host->PciWriteNext = RDCU_OK;
    if (write != RDCU_OK && write != RDCU_E_PCI_UNCOUNTED)
        return write;
    if (host->PciWriteLimit && n > host->PciWriteLimit)
        n = host->PciWriteLimit;
    if (offset == 5 && host->PciIntxWriteFail != RDCU_OK)
        return host->PciIntxWriteFail;
    memcpy(host->Pci + offset, buffer, (size_t)n);
    if (offset <= 5 && offset + n > 5 && host->PciIntxReserved)
        host->Pci[5] &= (RDCU_U8)~4;
    if (FhPciWriteHook != NULL)
        FhPciWriteHook(host, offset, n);
    if (write == RDCU_E_PCI_UNCOUNTED)
        return write;
    *moved = n;
    return n == length ? RDCU_OK : RDCU_E_SHORT;
}

RDCU_STATUS RdcuSvcPciReadAt(RDCU_HOST *host, RDCU_U32 bus, RDCU_U32 device,
                             RDCU_U32 function, RDCU_U32 offset,
                             void *buffer, RDCU_U32 length, RDCU_U32 *moved)
{
    CheckHost(FH_SVC_PCI_READ_AT, host);
    *moved = 0;
    memset(buffer, 0, (size_t)length);
    if (!host->ReadAtSupplied)
        return RDCU_E_NOT_SUPPLIED;
    if (bus > 255 || device > 31 || function > 7 || length == 0 || offset + length > 256
        || offset + length < offset)
        return RDCU_E_PARAM;
    if (((bus << 8) | (device << 3) | function) == host->ReadAtBdf)
        memcpy(buffer, host->ReadAtCfg + offset, (size_t)length);
    else
        memset(buffer, 0xFF, (size_t)length);
    *moved = length;
    return RDCU_OK;
}

RDCU_STATUS RdcuSvcPhysMap(RDCU_HOST *host, RDCU_U32 address,
                           RDCU_SIZE length, volatile void **va)
{
    CheckHost(FH_SVC_PHYS_MAP, host);
    *va = RDCU_NULL;
    if (!host->PhysSupplied)
        return RDCU_E_NOT_SUPPLIED;
    if (length == 0 || length > sizeof(host->PhysWindow) || host->PhysMapped)
        return RDCU_E_PARAM;
    host->PhysAddress = address;
    host->PhysMapped = 1;
    *va = host->PhysWindow;
    return RDCU_OK;
}

void RdcuSvcPhysUnmap(RDCU_HOST *host, volatile void *va, RDCU_SIZE length)
{
    (void)length;
    CheckHost(FH_SVC_PHYS_UNMAP, host);
    if (!host->PhysMapped || va != (volatile void *)host->PhysWindow) {
        Violate(FH_SVC_PHYS_UNMAP, FH_WHY_ARG);
        return;
    }
    host->PhysMapped = 0;
}

/* ---- Client buffers ------------------------------------------------- */

RDCU_STATUS RdcuSvcXbufMap(RDCU_HOST *host, RDCU_XFER *xfer,
                           RDCU_SIZE offset, RDCU_SIZE length, void **va)
{
    CheckHost(FH_SVC_XBUF_MAP, host);
    *va = RDCU_NULL;
    if (host->XbufMapHook != RDCU_NULL) {
        RDCU_STATUS status;
        status = host->XbufMapHook(host, xfer, offset, length, va);
        if (status == RDCU_OK) { host->XbufMapped++; }
        return status;
    }
    if (!host->XbufSupplied)
        return RDCU_E_NOT_SUPPLIED;
    if (host->XbufBusy)
        return RDCU_E_BUSY;
    if (xfer->Buffer == RDCU_NULL || length == 0 || length > 65536UL || offset + length > xfer->Length)
        return RDCU_E_PARAM;
    *va = (RDCU_U8 *)xfer->Buffer + offset;
    host->XbufMapped++;
    return RDCU_OK;
}

void RdcuSvcXbufUnmap(RDCU_HOST *host, RDCU_XFER *xfer, void *va)
{
    (void)xfer;
    (void)va;
    CheckHost(FH_SVC_XBUF_UNMAP, host);
    if (host->XbufMapped == 0) {
        Violate(FH_SVC_XBUF_UNMAP, FH_WHY_ARG);
        return;
    }
    if (host->XbufUnmapHook != RDCU_NULL) {
        host->XbufUnmapHook(host, xfer, va);
    }
    host->XbufMapped--;
}

/* ---- The run-time store --------------------------------------------- */

RDCU_U32 RdcuSvcConfigPut(RDCU_HOST *host, RDCU_U32 setting,
                          RDCU_U32 value, RDCU_U32 keep)
{
    CheckHost(FH_SVC_CONFIG_PUT, host);
    if (setting >= RDCU_SET_COUNT || (keep != RDCU_KEEP_BOOT && keep != RDCU_KEEP_PERSISTENT)) {
        Violate(FH_SVC_CONFIG_PUT, FH_WHY_ARG);
        return RDCU_STORE_FAILED;
    }
    if (keep == RDCU_KEEP_BOOT) {
        if (host->StoreHas[0][setting])
            return RDCU_STORE_EXISTS;
        host->Store[0][setting] = value;
        host->StoreHas[0][setting] = RDCU_TRUE;
        return RDCU_STORE_CREATED;
    }
    if (!host->PersistentKept)
        return RDCU_STORE_NOT_KEPT;
    host->Store[1][setting] = value;
    host->StoreHas[1][setting] = RDCU_TRUE;
    return RDCU_STORE_KEPT;
}

RDCU_U32 RdcuSvcConfigGet(RDCU_HOST *host, RDCU_U32 setting,
                          RDCU_U32 keep, RDCU_U32 *value)
{
    int k;
    CheckHost(FH_SVC_CONFIG_GET, host);
    *value = 0;
    if (setting >= RDCU_SET_COUNT || (keep != RDCU_KEEP_BOOT && keep != RDCU_KEEP_PERSISTENT)) {
        Violate(FH_SVC_CONFIG_GET, FH_WHY_ARG);
        return RDCU_STORE_FAILED;
    }
    k = keep == RDCU_KEEP_BOOT ? 0 : 1;
    if (!host->StoreHas[k][setting])
        return RDCU_STORE_ABSENT;
    *value = host->Store[k][setting];
    return RDCU_STORE_VALUE;
}

/* ---- Recovery and kept transfers --------------------------------------- */

void RdcuSvcReportFailed(RDCU_HOST *host, RDCU_U32 reason,
                         const RDCU_FAIL_PLACE *place)
{
    CheckHost(FH_SVC_REPORT_FAILED, host);
    host->Failed++;
    host->FailReason = reason;
    host->FailHadPlace = place != (const RDCU_FAIL_PLACE *)RDCU_NULL;
    if (place != (const RDCU_FAIL_PLACE *)RDCU_NULL)
        host->FailPlace = *place;
}

void RdcuSvcXferKept(RDCU_HOST *host, RDCU_XFER *xfer)
{
    CheckHost(FH_SVC_XFER_KEPT, host);
    if (host->KeptCount < FH_KEPT_MAX) {
        host->KeptXfer[host->KeptCount] = xfer;
        host->KeptContext[host->KeptCount] = xfer->Context;
        host->KeptStatus[host->KeptCount] = xfer->Status;
        host->KeptActual[host->KeptCount] = xfer->Actual;
    }
    host->KeptCount++;
    if (host->KeptHook != (FH_KEPT_HOOK)0)
        host->KeptHook(host, xfer, host->KeptHookContext);
}

void RdcuSvcKeptDone(RDCU_HOST *host)
{
    CheckHost(FH_SVC_KEPT_DONE, host);
    host->KeptDoneCount++;
    host->KeptDoneAt = host->KeptCount;
}

/* ---- The host's steps (record 0039) --------------------------------- */

RDCU_STATUS RdcuSvcCtlStep(RDCU_HOST *host, RDCU_U32 step)
{
    CheckHost(FH_SVC_CTL_STEP, host);
    if (step < RDCU_STEP_BEFORE_RESET || step > RDCU_STEP_HALTED)
        Violate(FH_SVC_CTL_STEP, FH_WHY_ARG);
    if (host->StepCount < FH_STEP_MAX)
        host->StepSeen[host->StepCount] = step;
    host->StepCount++;
    return step < 4UL ? host->StepAnswer[step] : RDCU_E_PARAM;
}

/* ---- Presentation upcalls ------------------------------------------- */

RDCU_STATUS RdcuSvcDevPresent(RDCU_HOST *host, RDCU_DEV *dev)
{
    CheckHost(FH_SVC_DEV_PRESENT, host);
    host->Presented = dev;
    host->Presents++;
    return host->PresentAnswer;
}

RDCU_U32 RdcuSvcDevAbsent(RDCU_HOST *host, RDCU_DEV *dev)
{
    (void)dev;
    CheckHost(FH_SVC_DEV_ABSENT, host);
    if (host->DevHook != NULL)
        host->DevHook(host, dev, FH_DEV_ABSENT);
    host->Absents++;
    return host->AbsentTicket;
}

/* Observe a live device on serialized work, without a contract lock. */
RDCU_U32 RdcuSvcDevClientState(RDCU_HOST *host, RDCU_DEV *dev)
{
    if (!Check(FH_SVC_DEV_CLIENT_STATE))
        return RDCU_DEV_CLIENT_BUSY;
    if (host == RDCU_NULL || host->Magic != FH_HOST_MAGIC ||
        dev == RDCU_NULL || dev != host->ClientStateDevice ||
        !host->ClientStateProtected) {
        Violate(FH_SVC_DEV_CLIENT_STATE, FH_WHY_ARG);
        return RDCU_DEV_CLIENT_BUSY;
    }
    return host->ClientStateAnswer & (RDCU_DEV_CLIENT_STARTED |
                                     RDCU_DEV_CLIENT_SUSPENDED |
                                     RDCU_DEV_CLIENT_BUSY);
}

/* Context: deferred/work, controller lock held; no other lock taken. */
RDCU_BOOL RdcuSvcDevRequestsIdle(RDCU_HOST *host, RDCU_DEV *dev)
{
    (void)dev;
    if (Check(FH_SVC_DEV_REQUESTS_IDLE) &&
        (CtlDepth == 0 || CtlOwner != host))
        Violate(FH_SVC_DEV_REQUESTS_IDLE, FH_WHY_NOT_HELD);
    return host->RequestsIdleAnswer;
}

RDCU_BOOL RdcuSvcDevAbsentDone(RDCU_HOST *host, RDCU_U32 ticket)
{
    (void)ticket;
    CheckHost(FH_SVC_DEV_ABSENT_DONE, host);
    host->AbsentDoneQueries++;
    return host->AbsentDoneAnswer;
}

RDCU_STATUS RdcuSvcDevRefunction(RDCU_HOST *host, RDCU_DEV *dev)
{
    (void)dev;
    CheckHost(FH_SVC_DEV_REFUNCTION, host);
    host->Refunctions++;
    return host->PresentAnswer;
}

void RdcuSvcDevDormantAll(RDCU_HOST *host)
{
    CheckHost(FH_SVC_DEV_DORMANT_ALL, host);
    host->DormantAlls++;
}

void RdcuSvcDevResetBegin(RDCU_HOST *host, RDCU_DEV *dev)
{
    (void)dev;
    CheckHost(FH_SVC_DEV_RESET_BEGIN, host);
    if (host->DevHook != NULL)
        host->DevHook(host, dev, FH_DEV_BEGIN);
    host->ResetBegins++;
}

RDCU_STATUS RdcuSvcDevResetRestore(RDCU_HOST *host, RDCU_DEV *dev)
{
    (void)dev;
    CheckHost(FH_SVC_DEV_RESET_RESTORE, host);
    if (host->DevHook != NULL)
        host->DevHook(host, dev, FH_DEV_RESTORE);
    host->ResetRestores++;
    return host->RestoreAnswer;
}

void RdcuSvcDevResetEnd(RDCU_HOST *host, RDCU_DEV *dev, RDCU_STATUS status)
{
    (void)dev;
    CheckHost(FH_SVC_DEV_RESET_END, host);
    if (host->DevHook != NULL)
        host->DevHook(host, dev, FH_DEV_END);
    host->ResetEnds++;
    host->ResetEndStatus = status;
}

void FhSettingsAbsent(RDCU_SETTING settings[RDCU_SET_COUNT])
{
    RDCU_U32 i;

    for (i = 0; i < RDCU_SET_COUNT; i++) {
        settings[i].Id = i;
        settings[i].State = RDCU_SET_ABSENT;
        settings[i].Value = 0;
    }
    settings[RDCU_SET_XHCI_PACKET_ALIGN].Value = RDCU_SET_XHCI_PACKET_ALIGN_DEFAULT;
    settings[RDCU_SET_XHCI_DOORBELL_READBACK].Value = RDCU_SET_XHCI_DOORBELL_READBACK_DEFAULT;
    settings[RDCU_SET_ISO_BEFORE_INTERRUPT].Value = RDCU_SET_ISO_BEFORE_INTERRUPT_DEFAULT;
}

/* ---- Log --------------------------------------------------------------- */

RDCU_BOOL RdcuSvcLogLine(const char *text)
{
    size_t n;
    Check(FH_SVC_LOG_LINE);
    if (FhLogDrop) {
        FhLogDropped++;
        return RDCU_FALSE;
    }
    n = strlen(text);
    if (n >= sizeof(FhLogLast))
        n = sizeof(FhLogLast) - 1;
    memcpy(FhLogLast, text, n);
    FhLogLast[n] = '\0';
    FhLogLines++;
    return RDCU_TRUE;
}

/* ---- Registers --------------------------------------------------------- */

static RDCU_U32 RegIn(volatile void *base, RDCU_U32 offset, int width)
{
    volatile RDCU_U8 *p = (volatile RDCU_U8 *)base + offset;
    if (FhRegRead != (FH_REG_READ)0)
        return FhRegRead(base, offset, width);
    if (width == 1)
        return *p;
    if (width == 2)
        return *(volatile RDCU_U16 *)p;
    return *(volatile RDCU_U32 *)p;
}

static void RegOut(volatile void *base, RDCU_U32 offset, int width, RDCU_U32 value)
{
    volatile RDCU_U8 *p = (volatile RDCU_U8 *)base + offset;
    if (FhRegWrite != (FH_REG_WRITE)0) {
        FhRegWrite(base, offset, width, value);
        return;
    }
    if (width == 1)
        *p = (RDCU_U8)value;
    else if (width == 2)
        *(volatile RDCU_U16 *)p = (RDCU_U16)value;
    else
        *(volatile RDCU_U32 *)p = value;
}

/* Reserve the trace entry before a model runs: the model can make
   additional service calls inside a register access. */
static FH_SERVICE_CALL *CheckReg(int svc, volatile void *base, RDCU_U32 offset)
{
    unsigned index = TraceCount;
    FH_SERVICE_CALL *call;

    Check(svc);
    if (index == TraceCount)
        return NULL;
    call = &ServiceTrace[index];
    call->Base = base;
    call->Offset = offset;
    return call;
}

static RDCU_U32 ReadReg(int svc, volatile void *base, RDCU_U32 offset, int width)
{
    FH_SERVICE_CALL *call = CheckReg(svc, base, offset);
    RDCU_U32 value = RegIn(base, offset, width);

    if (call != NULL)
        call->Value = value;
    return value;
}

static void WriteReg(int svc, volatile void *base, RDCU_U32 offset, int width, RDCU_U32 value)
{
    FH_SERVICE_CALL *call = CheckReg(svc, base, offset);

    if (call != NULL)
        call->Value = value;
    RegOut(base, offset, width, value);
}

RDCU_U8 RdcuSvcRegRead8(volatile void *base, RDCU_U32 offset)
{
    return (RDCU_U8)ReadReg(FH_SVC_REG_READ8, base, offset, 1);
}

RDCU_U16 RdcuSvcRegRead16(volatile void *base, RDCU_U32 offset)
{
    return (RDCU_U16)ReadReg(FH_SVC_REG_READ16, base, offset, 2);
}

RDCU_U32 RdcuSvcRegRead32(volatile void *base, RDCU_U32 offset)
{
    return ReadReg(FH_SVC_REG_READ32, base, offset, 4);
}

void RdcuSvcRegWrite8(volatile void *base, RDCU_U32 offset, RDCU_U8 value)
{
    WriteReg(FH_SVC_REG_WRITE8, base, offset, 1, value);
}

void RdcuSvcRegWrite16(volatile void *base, RDCU_U32 offset, RDCU_U16 value)
{
    WriteReg(FH_SVC_REG_WRITE16, base, offset, 2, value);
}

void RdcuSvcRegWrite32(volatile void *base, RDCU_U32 offset, RDCU_U32 value)
{
    WriteReg(FH_SVC_REG_WRITE32, base, offset, 4, value);
}

/* Ports: little-endian bytes of FhPorts, the port taken modulo 64 KiB. */
static RDCU_U32 PortIn(RDCU_U32 port, int width)
{
    RDCU_U32 v = 0;
    int i;
    if (FhIoIn != (FH_IO_IN)0)
        return FhIoIn(port, width);
    for (i = width - 1; i >= 0; i--)
        v = (v << 8) | FhPorts[(port + (RDCU_U32)i) & 0xFFFFUL];
    return v;
}

static void PortOut(RDCU_U32 port, int width, RDCU_U32 value)
{
    int i;
    if (FhIoOut != (FH_IO_OUT)0) {
        FhIoOut(port, width, value);
        return;
    }
    for (i = 0; i < width; i++) {
        FhPorts[(port + (RDCU_U32)i) & 0xFFFFUL] = (RDCU_U8)value;
        value >>= 8;
    }
}

RDCU_U8 RdcuSvcIoIn8(RDCU_U32 port)
{
    Check(FH_SVC_IO_IN8);
    return (RDCU_U8)PortIn(port, 1);
}

RDCU_U16 RdcuSvcIoIn16(RDCU_U32 port)
{
    Check(FH_SVC_IO_IN16);
    return (RDCU_U16)PortIn(port, 2);
}

RDCU_U32 RdcuSvcIoIn32(RDCU_U32 port)
{
    Check(FH_SVC_IO_IN32);
    return PortIn(port, 4);
}

void RdcuSvcIoOut8(RDCU_U32 port, RDCU_U8 value)
{
    Check(FH_SVC_IO_OUT8);
    PortOut(port, 1, value);
}

void RdcuSvcIoOut16(RDCU_U32 port, RDCU_U16 value)
{
    Check(FH_SVC_IO_OUT16);
    PortOut(port, 2, value);
}

void RdcuSvcIoOut32(RDCU_U32 port, RDCU_U32 value)
{
    Check(FH_SVC_IO_OUT32);
    PortOut(port, 4, value);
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
