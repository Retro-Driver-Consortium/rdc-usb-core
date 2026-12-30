/*
 * fakehost.h - the fake host of the host contract (src/include/rdcuhost.h;
 * design record 0006, "How a host test fakes the services"): what a test
 * sets and reads of fakehost.c, which defines every RdcuSvc service of the
 * contract.
 *
 * The context check. A test states the context it calls the core in
 * (FhSetContext: work, deferred, interrupt, or none, outside every entry);
 * the fake tracks the contract's locks itself, through its own lock
 * services (the controller lock, the poll lock, the staging lock, the
 * timer lock since 0.13, the serial hold). Each service is checked on
 * entry against the fake's table of the contract's rules: the contexts it
 * may be called in, and whether it may be called with the controller lock
 * held, with the poll or staging lock held, with the timer lock held, and
 * inside the serial hold. A call the contract forbids is
 * recorded as a violation (the service and the reason) and then carried out
 * as if allowed, so that the code under test runs on; the test asserts that
 * no violation was recorded, or the one it expects. Beside the table, each
 * service checks what its own comment rules out (an unlock or unhold of a
 * lock not held, held by another controller, or given another lock's or
 * another controller's token, refused with the lock left held, since each
 * lock is one controller's; RdcuSvcIrqSync from step 4 of the stop on; an
 * atomic delta other than +1 or -1; an event not initialized; a handle the
 * fake did not initialize).
 *
 * Where the header leaves the rule open, the fake takes the reading of
 * docs/roadmap.md, questions 177 and 178 (tests/host/README.md).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef FAKEHOST_H
#define FAKEHOST_H

#include "rdcuhost.h"

/* ---- Contexts (record 0006, "The context vocabulary") -------------- */

#define FH_CTX_NONE         0   /* outside every entry: every service refused */
#define FH_CTX_WORK         1
#define FH_CTX_DEFERRED     2
#define FH_CTX_INTERRUPT    3

void FhSetContext(int ctx);
int FhContext(void);
extern int FhIrqSyncDepth;        /* the fake's callback is running */
/* Simulated ISR arrival just before or just after the excluded callback,
   with the fake in interrupt context. */
extern void (*FhBeforeIrqSync)(RDCU_HOST *Host);
extern void (*FhAfterIrqSync)(RDCU_HOST *Host);

/* ---- The services, by number --------------------------------------- */

#define FH_SVC_MEM_ALLOC        0
#define FH_SVC_MEM_FREE         1
#define FH_SVC_DMA_ALLOC        2
#define FH_SVC_DMA_FREE         3
#define FH_SVC_DMA_KEEP         4
#define FH_SVC_BUS_MASTER_OFF   5
#define FH_SVC_CTL_LOCK         6
#define FH_SVC_CTL_UNLOCK       7
#define FH_SVC_POLL_LOCK        8
#define FH_SVC_POLL_UNLOCK      9
#define FH_SVC_STAGE_LOCK       10
#define FH_SVC_STAGE_UNLOCK     11
#define FH_SVC_SERIAL_HOLD      12
#define FH_SVC_SERIAL_UNHOLD    13
#define FH_SVC_ATOMIC_ADD       14
#define FH_SVC_ATOMIC_XCHG      15
#define FH_SVC_IRQ_SYNC         16
#define FH_SVC_DELIVERY_POLLED  17
#define FH_SVC_STALL            18
#define FH_SVC_SLEEP            19
#define FH_SVC_CLOCK_MS         20
#define FH_SVC_CLOCK_FINE       21
#define FH_SVC_KICK             22
#define FH_SVC_WAKE_WORK        23
#define FH_SVC_DEFER_AT         24
#define FH_SVC_TICK_WANT        25
#define FH_SVC_EVENT_INIT       26
#define FH_SVC_EVENT_SET        27
#define FH_SVC_EVENT_RESET      28
#define FH_SVC_EVENT_WAIT       29
#define FH_SVC_WAIT_CANCEL      30
#define FH_SVC_WAIT_CANCELLED   31
#define FH_SVC_PCI_READ         32
#define FH_SVC_PCI_WRITE        33
#define FH_SVC_PCI_READ_AT      34
#define FH_SVC_PHYS_MAP         35
#define FH_SVC_PHYS_UNMAP       36
#define FH_SVC_XBUF_MAP         37
#define FH_SVC_XBUF_UNMAP       38
#define FH_SVC_CONFIG_PUT       39
#define FH_SVC_CONFIG_GET       40
#define FH_SVC_REPORT_FAILED    41
#define FH_SVC_XFER_KEPT        42
#define FH_SVC_KEPT_DONE        43
#define FH_SVC_DEV_PRESENT      44
#define FH_SVC_DEV_ABSENT       45
#define FH_SVC_DEV_ABSENT_DONE  46
#define FH_SVC_DEV_REFUNCTION   47
#define FH_SVC_DEV_DORMANT_ALL  48
#define FH_SVC_LOG_LINE         49
#define FH_SVC_REG_READ8        50
#define FH_SVC_REG_READ16       51
#define FH_SVC_REG_READ32       52
#define FH_SVC_REG_WRITE8       53
#define FH_SVC_REG_WRITE16      54
#define FH_SVC_REG_WRITE32      55
#define FH_SVC_IO_IN8           56
#define FH_SVC_IO_IN16          57
#define FH_SVC_IO_IN32          58
#define FH_SVC_IO_OUT8          59
#define FH_SVC_IO_OUT16         60
#define FH_SVC_IO_OUT32         61
#define FH_SVC_CTL_STEP         62
#define FH_SVC_DEV_RESET_BEGIN  63      /* 0.11: a port reset's three steps */
#define FH_SVC_DEV_RESET_RESTORE 64
#define FH_SVC_DEV_RESET_END    65
#define FH_SVC_TIMER_LOCK       66      /* 0.13: the timer lock (record 0061, gap T1) */
#define FH_SVC_TIMER_UNLOCK     67
#define FH_SVC_DEV_REQUESTS_IDLE 68
#define FH_SVC_DEV_CLIENT_STATE 69
#define FH_SVC_COUNT            70

const char *FhServiceName(int svc);

/* ---- Violations ------------------------------------------------------ */

#define FH_WHY_CONTEXT      1   /* a context the service may not be called in */
#define FH_WHY_CTL_HELD     2   /* the controller lock held; not in its list */
#define FH_WHY_INNER_HELD   3   /* the poll or staging lock held; not in their list */
#define FH_WHY_SERIAL_HELD  4   /* inside the serial hold */
#define FH_WHY_NOT_HELD     5   /* an unlock or unhold of what is not held */
#define FH_WHY_TOKEN        6   /* an unlock given another token */
#define FH_WHY_STOP_STEP    7   /* RdcuSvcIrqSync from step 4 of the stop on */
#define FH_WHY_ARG          8   /* an argument or handle the contract rules out */
#define FH_WHY_TIMER_HELD   9   /* the timer lock held; not in its list (0.13) */

const char *FhWhyName(int why);

#define FH_VIOLATIONS_KEPT  64

int FhViolations(void);                         /* recorded since FhReset */
int FhViolationAt(int i, int *svc, int *why);   /* 0 when i is past the record */

/* ---- The fake's state ------------------------------------------------ */

/* The model of a register read or write, when set (else the window's
   memory is read and written directly): width 1, 2 or 4. */
typedef RDCU_U32 (*FH_REG_READ)(volatile void *base, RDCU_U32 offset, int width);
typedef void (*FH_REG_WRITE)(volatile void *base, RDCU_U32 offset, int width, RDCU_U32 value);
/* The same for port I/O (else a 64 KiB array of ports). */
typedef RDCU_U32 (*FH_IO_IN)(RDCU_U32 port, int width);
typedef void (*FH_IO_OUT)(RDCU_U32 port, int width, RDCU_U32 value);
/* Run by RdcuSvcSleep and RdcuSvcEventWait at each virtual millisecond, in
   deferred context, as a host with no thread runs the deferred entry
   inside a wait (choice 3). */
typedef void (*FH_WAIT_HOOK)(RDCU_HOST *host, void *context);
/* Called inside a device's upcalls of a port reset and its absence (step
   FH_DEV_BEGIN, _RESTORE, _END, _ABSENT), before the upcall's own count, so
   that a case calls the device layer from inside them */
typedef void (*FH_DEV_HOOK)(RDCU_HOST *host, RDCU_DEV *dev, int step);
#define FH_DEV_BEGIN    1
#define FH_DEV_RESTORE  2
#define FH_DEV_END      3
#define FH_DEV_ABSENT   4
/* Run by RdcuSvcXferKept after it has recorded the notice (KeptCount
   already counts it), in the caller's context and with the locks the
   caller holds, so that a test can act while a notice runs, as another
   context would. */
typedef void (*FH_KEPT_HOOK)(RDCU_HOST *host, RDCU_XFER *xfer, void *context);

#define FH_HOST_MAGIC       0x46484F53UL
#define FH_KEPT_MAX         16
#ifndef FH_DMA_MAX
#define FH_DMA_MAX          64
#endif
#define FH_STEP_MAX         8

struct RdcuHost {
    RDCU_U32        Magic;              /* FH_HOST_MAGIC once FhHostInit ran */
    RDCU_U32        Cancel;             /* the cancel word */
    RDCU_U32        StopStep;           /* the test's step of the stop order, 0 none */

    /* configuration space and the optional routes */
    unsigned        IrqSyncCalls;
    unsigned        PciReads, PciWrites;
    unsigned        PciCommandHighWrites; /* explicit writes at offset 5 */
    unsigned        PciCommandWrites;
    struct {
        RDCU_U32 Offset, Length, Value;
    } PciCommandTrace[8];
    RDCU_STATUS     PciReadFail;        /* independent read failure */
    RDCU_STATUS     PciWriteNext;       /* next write refused or completed uncounted */
    RDCU_BOOL       PciIntxReserved;    /* bit 10 reads zero on this function */
    RDCU_STATUS     PciIntxWriteFail;   /* failure specific to the Command high byte */
    RDCU_U32        PciWriteLimit;      /* nonzero: cap the counted bytes written */
    RDCU_U8         Pci[4096];
    RDCU_U32        PciSize;            /* bytes of Pci a read reaches; 256 or 4096 */
    RDCU_STATUS     PciFail;            /* nonzero: every read and write fails with it */
    RDCU_BOOL       ReadAtSupplied;
    RDCU_U32        ReadAtBdf;          /* (bus << 8) | (device << 3) | function modelled */
    RDCU_U8         ReadAtCfg[256];     /* its space; any other function reads all ones */
    RDCU_BOOL       PhysSupplied;
    RDCU_U8         PhysWindow[4096];
    RDCU_U32        PhysAddress;        /* the address of the last map */
    int             PhysMapped;
    RDCU_BOOL       XbufSupplied;
    RDCU_BOOL       XbufBusy;           /* RdcuSvcXbufMap answers RDCU_E_BUSY */
    RDCU_STATUS (*XbufMapHook)(RDCU_HOST *, RDCU_XFER *, RDCU_SIZE, RDCU_SIZE, void **);
    void (*XbufUnmapHook)(RDCU_HOST *, RDCU_XFER *, void *);
    int             XbufMapped;

    /* what the core asked */
    int             Kicks;
    int             Wakes;
    int             DeferAsks;
    RDCU_BOOL       DeferPending;
    RDCU_U32        DeferDue;           /* an RdcuSvcClockMs value, the earliest asked */
    RDCU_U32        TickWantUs;
    int             TickWants;
    int             DeliveryPolled;
    int             DmaKept;
    int             BusMasterOffs;
    RDCU_STATUS     BusMasterAnswer;
    int             Failed;
    RDCU_U32        FailReason;
    RDCU_BOOL       FailHadPlace;
    RDCU_FAIL_PLACE FailPlace;
    int             KeptCount;
    RDCU_XFER      *KeptXfer[FH_KEPT_MAX];  /* each notice's transfer, in order */
    void           *KeptContext[FH_KEPT_MAX];
    RDCU_STATUS     KeptStatus[FH_KEPT_MAX];
    RDCU_SIZE       KeptActual[FH_KEPT_MAX];
    int             KeptDoneCount;
    int             KeptDoneAt;         /* KeptCount at the last RdcuSvcKeptDone */
    FH_KEPT_HOOK    KeptHook;
    void           *KeptHookContext;

    /* the host's steps inside the start and the stop (record 0039) */
    int             StepCount;
    RDCU_U32        StepSeen[FH_STEP_MAX];  /* each step asked, in order */
    RDCU_STATUS     StepAnswer[4];      /* the answer at each step, by its value */

    /* the run-time store: [0] boot, [1] persistent */
    RDCU_U32        Store[2][RDCU_SET_COUNT];
    RDCU_BOOL       StoreHas[2][RDCU_SET_COUNT];
    RDCU_BOOL       PersistentKept;     /* answer of a persistent write */

    /* the upcalls */
    RDCU_BOOL       SerialUnique;
    int             Presents;
    int             Absents;
    int             Refunctions;
    int             DormantAlls;
    RDCU_STATUS     PresentAnswer;
    RDCU_U32        AbsentTicket;
    RDCU_BOOL       AbsentDoneAnswer;
    unsigned        AbsentDoneQueries;
    RDCU_BOOL       RequestsIdleAnswer;
    RDCU_DEV       *ClientStateDevice;
    RDCU_U32        ClientStateAnswer;
    RDCU_BOOL       ClientStateProtected;
    int             ResetBegins;        /* a port reset's steps (0.11) */
    int             ResetRestores;
    int             ResetEnds;
    RDCU_STATUS     RestoreAnswer;
    RDCU_STATUS     ResetEndStatus;     /* the last End's status */

    FH_WAIT_HOOK    WaitHook;
    void           *WaitHookContext;
    RDCU_BOOL       EventByClock;       /* an event's wait ends by the clock's jump too */

    /* A host that names no device by its serial (rdcuhost.h, the serial
       hold): with SerialNoLock set, RdcuSvcSerialHold and
       RdcuSvcSerialUnhold take and give no lock, and each counts its
       calls for this host, so holds of two hosts may overlap (design
       record 0061, step 1). Appended so no earlier field moves. */
    RDCU_BOOL       SerialNoLock;
    int             SerialHolds;
    int             SerialUnholds;

    /* The device layer's port reset and cycle (design record 0056, step
       7's rest): DevHook, when set, is called inside RdcuSvcDevResetBegin,
       Restore, End and RdcuSvcDevAbsent. Appended so no earlier field
       moves. */
    FH_DEV_HOOK     DevHook;
    /* not 0: RdcuSvcWaitCancelled sets the cancel word (stopping) at the
       read that brings it to 0, so that a case places the word between
       two reads of one thread */
    int             CancelAtRead;

    /* Section 9's row of step 6 of record 0056, its sleeps one at a time:
       Sleeps counts the calls of RdcuSvcSleep; CancelAtSleep, when not 0,
       sets the cancel word (CancelAtSleepReason, or stopping when that is
       0) at the call of RdcuSvcSleep that brings it to 0, before that sleep
       waits, so that the Nth sleep from then is the first the word ends.
       Appended so no earlier field moves. */
    RDCU_U32        SleepGuardMs;      /* guard added to the clock advance for a passive sleep */
    int             Sleeps;
    int             CancelAtSleep;
    RDCU_U32        CancelAtSleepReason;
    /* The WDM stop and release ignore STOPPING in their own sleeps. */
    RDCU_BOOL       StopWaits;

    /* A positive pump period models a qualified worker park on a legal
       nonzero sleep. The wake can be late by up to that period. */
    RDCU_U32        PumpPeriodMs;
    RDCU_U32        WakeLateMs;
    unsigned        Parks;

    /* The device of the last RdcuSvcDevPresent. Appended so no earlier field
       moves. */
    RDCU_DEV       *Presented;
};

/* Every field zeroed, then: the magic, PciSize 256, every optional route
   supplied, SerialUnique, PersistentKept and AbsentDoneAnswer true. */
void FhHostInit(RDCU_HOST *host);

/* The fake's own state back to its start: context none, no lock held, the
   clock at 0, no violation, the counts of memory zeroed and the DMA blocks
   still held given back. A host's own fields are FhHostInit's. */
void FhReset(void);

/* A modelled restart: the boot part of the run-time store cleared. */
void FhRestart(RDCU_HOST *host);

/* Virtual time. */
void FhSetClock(RDCU_U32 ms);
RDCU_U32 FhWallUs(void);              /* raw virtual time modulo 2^32 */
void FhAdvanceUs(RDCU_U32 us);          /* advances without calling a service or hook */

/* Per-work-segment accounting. A park seals Last and clears Current.
   Peak is the component-wise maximum, including the current segment.
   DMA allocation and free count each run slot examined and each slot
   updated. Models can report further work at their observation points.
   Fresh allocation in the fake models prezeroed DMA. */
typedef struct FhStartSegment {
    RDCU_U32 StallUs;
    RDCU_U32 BytesZeroed;
    RDCU_U32 MetadataOps;
} FH_START_SEGMENT;
extern unsigned FhStalls;
extern FH_START_SEGMENT FhStartCurrent, FhStartLast, FhStartPeak;
void FhRecordStartWork(RDCU_U32 bytes_zeroed, RDCU_U32 metadata_ops);
int FhUnlinkUnlocked(void);            /* assert at the unlocked unlink entry */

/* Opt-in service trace. TimeUs is the raw clock modulo 2^32. Service
   identifies the accessor and its width for register calls. */
typedef struct FhServiceCall {
    int Service;
    RDCU_U32 TimeUs;
    volatile void *Base;
    RDCU_U32 Offset;
    RDCU_U32 Value;
} FH_SERVICE_CALL;
void FhTraceStart(void);               /* discard earlier entries and enable tracing */
const FH_SERVICE_CALL *FhTraceAt(unsigned index);
unsigned FhTraceDropped(void);
extern RDCU_U32 FhFineRate;             /* RdcuSvcClockFine counts per ms; 0 none */
extern RDCU_U32 FhFineAdd;              /* added to the low word, so that a test places its wrap */
extern RDCU_U32 FhFineCpu;              /* the processor RdcuSvcClockFine answers */
extern int FhClockFrozen;
extern RDCU_U32 FhClockStep;            /* RdcuSvcClockMs moves by this many ms; 0 or 1 each */
extern RDCU_U32 FhClockRound;           /* 1: RdcuSvcClockMs rounds to the nearest step, a half
                                           up; 0: it floors (record 0057, step 4a) */

/* The fake's own check of the contract's bound on an elapsed time
   (rdcuhost.h 0.8, RdcuSvcClockMs; record 0052, section 7.2): each
   reading is compared with the first and the previous reading made since
   the clock was last set, its step or its rounding last changed: the
   difference of the readings may differ from the real time between them,
   in microseconds, by less than one step (1 ms for a step of 0 or 1), and
   never goes back. The first reading so compared is at most 30 minutes
   of real time before (an older one is replaced by the previous reading,
   and after a gap of 30 minutes the comparison starts again), so that
   both counts may wrap. Each reading that breaks either is counted here;
   a reset clears the count. */
int FhClockFaults(void);

/* Added to every reading of RdcuSvcClockMs (modulo 2^32, so a value
   below 0 is a reading early): a fault the fake's own test plants to see
   its check count it. 0 after a reset. */
extern RDCU_U32 FhClockSkew;

/* Run by RdcuSvcStall with what it was asked, after the clock moved, in
   the caller's context: a model's own time follows it. */
typedef void (*FH_STALL_HOOK)(RDCU_U32 us, void *context);
extern FH_STALL_HOOK FhStallHook;
extern void *FhStallHookContext;

/* Run by RdcuSvcAtomicXchg before the exchange, with the word and the
   value about to be stored: the other party's call, made at that point. The
   hook clears itself where it is to run once. */
typedef void (*FH_XCHG_HOOK)(volatile RDCU_U32 *p, RDCU_U32 value, void *context);
extern FH_XCHG_HOOK FhXchgHook;
extern void *FhXchgHookContext;

/* Arm as the exchange hook when exercising a descriptor publication.
   Copies a caller-supplied span of controller-visible words at each
   exchange and counts observations. A test can inspect the snapshot or
   wrap this callback to advance its model at the same point. */
typedef struct {
    const volatile RDCU_U32 *Words;
    RDCU_U32 *Before;
    unsigned Count;
    unsigned Hits;
} FH_ORDER_SNAPSHOT;

void FhOrderSnapshot(volatile RDCU_U32 *word, RDCU_U32 value, void *context);

/* Run by RdcuSvcCtlUnlock once the controller lock is free (no level of
   it held), with the host it was given: another context that waited for
   the lock taking it at that point, as a host with two processors would
   let it (design record 0061, step 2). Run once: cleared before it runs. */
typedef void (*FH_UNLOCK_HOOK)(RDCU_HOST *host, void *context);
extern FH_UNLOCK_HOOK FhCtlUnlockHook;
extern void *FhCtlUnlockHookContext;

/* Memory. */
extern int FhMemLive;                   /* RdcuSvcMemAlloc blocks not given back */
extern int FhMemFailAt;                 /* the Nth allocation from now fails; 0 none */
/* Run by RdcuSvcMemAlloc before it allocates, once (it clears itself):
   another context's call, made while the caller is at that point. */
typedef void (*FH_MEM_HOOK)(void *context);
extern FH_MEM_HOOK FhMemHook;
extern void *FhMemHookContext;
/* Set, a block given back is counted as given back but its storage kept, up
   to four, until FhMemDrop, which clears it: a caller that reads a block
   freed too early then fails its check in place of the program. */
extern int FhMemHold;
void FhMemDrop(void);
extern int FhDmaLive;
extern int FhDmaFailAt;
extern void (*FhDmaHook)(int Live);     /* called at each request, with the blocks held before it */
extern RDCU_SIZE FhDmaSizeLimit;
/* What RdcuSvcDmaAlloc was asked, refused requests too: the first
   FH_DMA_ASKS since a test set FhDmaAskCount to 0. */
#define FH_DMA_ASKS     8
typedef struct FhDmaAsk { RDCU_SIZE Size, Align, Boundary; } FH_DMA_ASK;
extern FH_DMA_ASK FhDmaAsk[FH_DMA_ASKS];
extern int FhDmaAskCount;
/* Force the next device address to model an allocator that ignores alignment. */
extern RDCU_DEVADDR FhDmaForceNext;
extern RDCU_U32 FhDmaNext;              /* where the next device address is placed from */
/* The memory behind `bytes` of device addresses from `addr`, or RDCU_NULL
   when no block held now covers them: a controller model's DMA, so that an
   access to a block already given back is seen. Any context; no service. */
void *FhDmaCpu(RDCU_DEVADDR addr, RDCU_SIZE bytes);
/* The next RdcuSvcDmaAlloc gives this memory under this device address (a
   model's own), zeroed, where it fits what is asked; one block. */
void FhDmaGive(void *cpu, RDCU_DEVADDR devaddr, RDCU_SIZE size);

/* The log. */
/* Fill the current controller settings table with indexed absent entries. */
void FhSettingsAbsent(RDCU_SETTING settings[RDCU_SET_COUNT]);

extern int FhLogLines;                  /* kept */
extern int FhLogDropped;
extern RDCU_BOOL FhLogDrop;             /* drop every line from now */
extern char FhLogLast[256];

/* Registers and ports. */
extern FH_REG_READ FhRegRead;
extern FH_REG_WRITE FhRegWrite;
extern FH_IO_IN FhIoIn;
extern FH_IO_OUT FhIoOut;
extern RDCU_U8 FhPorts[65536];

/* Lock state, as the fake tracks it. */
int FhCtlHeld(void);
int FhPollHeld(void);
int FhStageHeld(void);
int FhSerialHeld(void);
int FhTimerHeld(void);

/* Optional firmware response after a PCI write; work context (record 0073). */
/* Test context. Inspect the arguments supplied to the fake PCI service. */
int FhPciCommandAt(RDCU_HOST *Host, unsigned Index, RDCU_U32 Offset,
                   RDCU_U32 Length, RDCU_U32 Value);
extern void (*FhPciWriteHook)(RDCU_HOST *Host, RDCU_U32 Offset, RDCU_U32 Length);

#endif
