/*
 * test_fakehost.c - the self-test of the fake host of the host contract
 * (tests/host/fakehost.c; design record 0006, "How a host test fakes the
 * services" and "How it will be tested"; roadmap task 1.5).
 *
 * - The grid: every service but the unlocks and the unhold is called in
 *   each context (work, deferred, interrupt) and, in work and deferred, in
 *   each state of the locks (none; the controller lock; it with the poll or
 *   the staging lock; the poll or the staging lock alone; and, in work, the
 *   serial hold alone and with the controller lock). The verdict expected
 *   at each point, accepted or refused and the reason, comes from this
 *   file's own table, written from rdcuhost.h apart from the fake's, so an
 *   error in either table shows as a mismatch. Each service is also called
 *   outside every entry, where the fake refuses it.
 * - The unlocks and the unhold: accepted when held, refused when not held,
 *   with another token, or in a context they may not be called in.
 * - RdcuSvcIrqSync: its function runs in interrupt context and its value
 *   comes back; a lock taken there is refused, an event set there with the
 *   controller lock held is accepted; refused from step 4 of the stop on.
 * - What each service's own comment rules out: an atomic delta other than
 *   +1 or -1, an event not initialized, a cancel reason not stated, a
 *   handle the fake did not initialize.
 * - What the fake does, so that a suite can rely on it: virtual time, the
 *   waits and their precedence, the cancel word, memory and DMA memory with
 *   their counts and placement, the deadline kept earliest, configuration
 *   space and the optional routes, the run-time store across a modelled
 *   restart, the log, the records of recovery, kept transfers and upcalls,
 *   and the registers and ports.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fakehost.h"

static int Fails;
static int Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

static struct RdcuHost Host;
static struct RdcuHost Host2;
static RDCU_EVENT Ev;
static RDCU_U32 ClientToken;
static void *Blk;
static void *DmaBlk;
static RDCU_DEVADDR DmaDev;
static volatile void *PhysVa;
static void *XbufVa;
static RDCU_XFER Xfer;
static RDCU_U8 XferBuf[64];
static volatile RDCU_U32 Word;
static RDCU_U32 Regs[64];
static RDCU_U8 Cfg[16];
static RDCU_U32 Moved;
static RDCU_FAIL_PLACE Place;
static int SeenCtx;

static void Fresh(const char *name)
{
    Case = name;
    FhReset();
    FhHostInit(&Host);
    FhHostInit(&Host2);
    memset(&Ev, 0, sizeof(Ev));
    memset(&Xfer, 0, sizeof(Xfer));
    memset(Regs, 0, sizeof(Regs));
    Blk = NULL;
    DmaBlk = NULL;
    Word = 0;
    SeenCtx = -1;
}

/* No violation recorded since the last FhReset. */
static void Clean(const char *what)
{
    int svc, why;
    if (FhViolations() != 0 && FhViolationAt(0, &svc, &why))
        printf("   first violation: %s, %s\n", FhServiceName(svc), FhWhyName(why));
    CHECK(FhViolations() == 0, what);
}

/* The violation recorded at index i is svc's, for why. */
static int ViolationIs(int i, int svc, int why)
{
    int s, w;
    return FhViolationAt(i, &s, &w) && s == svc && w == why;
}

static RDCU_U32 IrqFn(void *context)
{
    SeenCtx = FhContext();
    return (RDCU_U32)(RDCU_UPTR)context;
}

/* ---- One call of each service, and what it needs first ------------- */

static void PrepEvent(void) { RdcuSvcEventInit(&Host, &Ev, RDCU_EVENT_SYNCHRONIZATION); }
static void PrepMem(void) { Blk = RdcuSvcMemAlloc(8); }
static void PrepDma(void) { DmaBlk = RdcuSvcDmaAlloc(&Host, 64, 64, 4096, &DmaDev); }
static void PrepPhys(void) { RdcuSvcPhysMap(&Host, 0x000E0000UL, 16, &PhysVa); }
static void PrepXfer(void)
{
    Xfer.Buffer = XferBuf;
    Xfer.Length = sizeof(XferBuf);
}
static void PrepXbuf(void)
{
    PrepXfer();
    RdcuSvcXbufMap(&Host, &Xfer, 0, 16, &XbufVa);
}
static void PrepKept(void)
{
    Xfer.Status = RDCU_E_KEPT;
    Xfer.Context = &Xfer;
}

static void CMemAlloc(void) { Blk = RdcuSvcMemAlloc(8); }
static void CMemFree(void) { RdcuSvcMemFree(Blk); Blk = NULL; }
static void CDmaAlloc(void) { DmaBlk = RdcuSvcDmaAlloc(&Host, 64, 64, 4096, &DmaDev); }
static void CDmaFree(void) { RdcuSvcDmaFree(&Host, DmaBlk, 64); DmaBlk = NULL; }
static void CDmaKeep(void) { RdcuSvcDmaKeep(&Host); }
static void CBusMasterOff(void) { (void)RdcuSvcBusMasterOff(&Host); }
static void CCtlLock(void) { (void)RdcuSvcCtlLock(&Host); }
static void CPollLock(void) { (void)RdcuSvcPollLock(&Host); }
static void CStageLock(void) { (void)RdcuSvcStageLock(&Host); }
static void CSerialHold(void) { (void)RdcuSvcSerialHold(&Host, (RDCU_DEV *)RDCU_NULL); }
static void CAtomicAdd(void) { (void)RdcuSvcAtomicAdd(&Word, 1); }
static void CAtomicXchg(void) { (void)RdcuSvcAtomicXchg(&Word, 5); }
static void CIrqSync(void) { (void)RdcuSvcIrqSync(&Host, IrqFn, RDCU_NULL); }
static void CDeliveryPolled(void) { RdcuSvcDeliveryPolled(&Host); }
static void CStall(void) { RdcuSvcStall(10); }
static void CSleep(void) { (void)RdcuSvcSleep(&Host, 2); }
static void CClockMs(void) { (void)RdcuSvcClockMs(); }
static void CClockFine(void) { RDCU_U32 a, b, c; RdcuSvcClockFine(&a, &b, &c); }
static void CKick(void) { RdcuSvcKick(&Host); }
static void CWakeWork(void) { RdcuSvcWakeWork(&Host); }
static void CDeferAt(void) { RdcuSvcDeferAt(&Host, 5); }
static void CTickWant(void) { RdcuSvcTickWant(&Host, 125); }
static void CEventInit(void) { RdcuSvcEventInit(&Host, &Ev, RDCU_EVENT_NOTIFICATION); }
static void CEventSet(void) { RdcuSvcEventSet(&Host, &Ev); }
static void CEventReset(void) { RdcuSvcEventReset(&Host, &Ev); }
static void CEventWait(void) { (void)RdcuSvcEventWait(&Host, &Ev, 2); }
static void CWaitCancel(void) { RdcuSvcWaitCancel(&Host, RDCU_CANCEL_STOPPING); }
static void CWaitCancelled(void) { (void)RdcuSvcWaitCancelled(&Host); }
static void CPciRead(void) { (void)RdcuSvcPciRead(&Host, 0, Cfg, 4, &Moved); }
static void CPciWrite(void) { (void)RdcuSvcPciWrite(&Host, 4, Cfg, 2, &Moved); }
static void CPciReadAt(void) { (void)RdcuSvcPciReadAt(&Host, 0, 31, 3, 0, Cfg, 4, &Moved); }
static void CPhysMap(void) { (void)RdcuSvcPhysMap(&Host, 0x000E0000UL, 16, &PhysVa); }
static void CPhysUnmap(void) { RdcuSvcPhysUnmap(&Host, PhysVa, 16); }
static void CXbufMap(void) { (void)RdcuSvcXbufMap(&Host, &Xfer, 0, 16, &XbufVa); }
static void CXbufUnmap(void) { RdcuSvcXbufUnmap(&Host, &Xfer, XbufVa); }
static void CConfigPut(void) { (void)RdcuSvcConfigPut(&Host, 0, 7, RDCU_KEEP_BOOT); }
static void CConfigGet(void) { RDCU_U32 v; (void)RdcuSvcConfigGet(&Host, 0, RDCU_KEEP_BOOT, &v); }
static void CReportFailed(void) { RdcuSvcReportFailed(&Host, 3, (const RDCU_FAIL_PLACE *)RDCU_NULL); }
static void CXferKept(void) { RdcuSvcXferKept(&Host, &Xfer); }
static void CKeptDone(void) { RdcuSvcKeptDone(&Host); }
static void CDevPresent(void) { (void)RdcuSvcDevPresent(&Host, (RDCU_DEV *)RDCU_NULL); }
static void CDevAbsent(void) { (void)RdcuSvcDevAbsent(&Host, (RDCU_DEV *)RDCU_NULL); }
static void PrepClientState(void)
{
    Host.ClientStateDevice = (RDCU_DEV *)(void *)&ClientToken;
    Host.ClientStateProtected = RDCU_TRUE;
}
static void CClientState(void)
{
    (void)RdcuSvcDevClientState(&Host, (RDCU_DEV *)(void *)&ClientToken);
}
static void CRequestsIdle(void) { (void)RdcuSvcDevRequestsIdle(&Host, (RDCU_DEV *)RDCU_NULL); }
static void CDevAbsentDone(void) { (void)RdcuSvcDevAbsentDone(&Host, 1); }
static void CDevRefunction(void) { (void)RdcuSvcDevRefunction(&Host, (RDCU_DEV *)RDCU_NULL); }
static void CDevDormantAll(void) { RdcuSvcDevDormantAll(&Host); }
static void CLogLine(void) { (void)RdcuSvcLogLine("line"); }
static void CRegRead8(void) { (void)RdcuSvcRegRead8(Regs, 0); }
static void CRegRead16(void) { (void)RdcuSvcRegRead16(Regs, 0); }
static void CRegRead32(void) { (void)RdcuSvcRegRead32(Regs, 0); }
static void CRegWrite8(void) { RdcuSvcRegWrite8(Regs, 0, 1); }
static void CRegWrite16(void) { RdcuSvcRegWrite16(Regs, 0, 1); }
static void CRegWrite32(void) { RdcuSvcRegWrite32(Regs, 0, 1); }
static void CIoIn8(void) { (void)RdcuSvcIoIn8(0x60); }
static void CIoIn16(void) { (void)RdcuSvcIoIn16(0x60); }
static void CIoIn32(void) { (void)RdcuSvcIoIn32(0x60); }
static void CIoOut8(void) { RdcuSvcIoOut8(0x60, 1); }
static void CIoOut16(void) { RdcuSvcIoOut16(0x60, 1); }
static void CIoOut32(void) { RdcuSvcIoOut32(0x60, 1); }
static void CCtlStep(void) { (void)RdcuSvcCtlStep(&Host, RDCU_STEP_BEFORE_RESET); }
static void CResetBegin(void) { RdcuSvcDevResetBegin(&Host, (RDCU_DEV *)RDCU_NULL); }
static void CResetRestore(void) { (void)RdcuSvcDevResetRestore(&Host, (RDCU_DEV *)RDCU_NULL); }
static void CResetEnd(void) { RdcuSvcDevResetEnd(&Host, (RDCU_DEV *)RDCU_NULL, RDCU_OK); }
static void CTimerLock(void) { (void)RdcuSvcTimerLock(&Host); }

/*
 * The expected rules, written from rdcuhost.h for this test: the contexts
 * ("W" work, "D" deferred, "I" interrupt) and the locks under which the
 * service may be called ("c" the controller lock held, "i" the poll or
 * staging lock held, "s" inside the serial hold). The lock's lists govern
 * where they and a service's comment differ, except that a comment naming
 * "any lock of the contract" allows every lock (question 177); "no lock of
 * the contract held" includes the serial hold, but the controller lock may
 * be taken inside it (question 178).
 */
typedef struct Row {
    int         Svc;
    const char *Ctx;
    const char *Locks;
    void      (*Prep)(void);
    void      (*Call)(void);
} ROW;

#define NOPREP ((void (*)(void))0)

static const ROW Rows[] = {
    { FH_SVC_MEM_ALLOC,       "WD",  "s",   NOPREP,    CMemAlloc },
    { FH_SVC_MEM_FREE,        "WD",  "s",   PrepMem,   CMemFree },
    { FH_SVC_DMA_ALLOC,       "W",   "",    NOPREP,    CDmaAlloc },
    { FH_SVC_DMA_FREE,        "W",   "",    PrepDma,   CDmaFree },
    { FH_SVC_DMA_KEEP,        "WDI", "s",   NOPREP,    CDmaKeep },
    { FH_SVC_BUS_MASTER_OFF,  "W",   "",    NOPREP,    CBusMasterOff },
    { FH_SVC_CTL_LOCK,        "WD",  "s",   NOPREP,    CCtlLock },
    { FH_SVC_POLL_LOCK,       "WD",  "cs",  NOPREP,    CPollLock },
    { FH_SVC_STAGE_LOCK,      "WD",  "cs",  NOPREP,    CStageLock },
    { FH_SVC_SERIAL_HOLD,     "W",   "",    NOPREP,    CSerialHold },
    { FH_SVC_ATOMIC_ADD,      "WDI", "cis", NOPREP,    CAtomicAdd },
    { FH_SVC_ATOMIC_XCHG,     "WDI", "cis", NOPREP,    CAtomicXchg },
    { FH_SVC_IRQ_SYNC,        "WD",  "cs",  NOPREP,    CIrqSync },
    { FH_SVC_DELIVERY_POLLED, "WDI", "s",   NOPREP,    CDeliveryPolled },
    { FH_SVC_STALL,           "WDI", "cis", NOPREP,    CStall },
    { FH_SVC_SLEEP,           "W",   "",    NOPREP,    CSleep },
    { FH_SVC_CLOCK_MS,        "WDI", "cis", NOPREP,    CClockMs },
    { FH_SVC_CLOCK_FINE,      "WDI", "cis", NOPREP,    CClockFine },
    { FH_SVC_KICK,            "WDI", "cis", NOPREP,    CKick },
    { FH_SVC_WAKE_WORK,       "WDI", "cs",  NOPREP,    CWakeWork },
    { FH_SVC_DEFER_AT,        "WDI", "cis", NOPREP,    CDeferAt },
    { FH_SVC_TICK_WANT,       "WDI", "cis", NOPREP,    CTickWant },
    { FH_SVC_EVENT_INIT,      "WDI", "s",   NOPREP,    CEventInit },
    { FH_SVC_EVENT_SET,       "WDI", "cs",  PrepEvent, CEventSet },
    { FH_SVC_EVENT_RESET,     "WDI", "cs",  PrepEvent, CEventReset },
    { FH_SVC_EVENT_WAIT,      "W",   "",    PrepEvent, CEventWait },
    { FH_SVC_WAIT_CANCEL,     "WDI", "s",   NOPREP,    CWaitCancel },
    { FH_SVC_WAIT_CANCELLED,  "WDI", "s",   NOPREP,    CWaitCancelled },
    { FH_SVC_PCI_READ,        "W",   "",    NOPREP,    CPciRead },
    { FH_SVC_PCI_WRITE,       "W",   "",    NOPREP,    CPciWrite },
    { FH_SVC_PCI_READ_AT,     "W",   "",    NOPREP,    CPciReadAt },
    { FH_SVC_PHYS_MAP,        "W",   "",    NOPREP,    CPhysMap },
    { FH_SVC_PHYS_UNMAP,      "W",   "",    PrepPhys,  CPhysUnmap },
    { FH_SVC_XBUF_MAP,        "WD",  "",    PrepXfer,  CXbufMap },
    { FH_SVC_XBUF_UNMAP,      "WD",  "",    PrepXbuf,  CXbufUnmap },
    { FH_SVC_CONFIG_PUT,      "W",   "",    NOPREP,    CConfigPut },
    { FH_SVC_CONFIG_GET,      "W",   "",    NOPREP,    CConfigGet },
    { FH_SVC_REPORT_FAILED,   "WDI", "s",   NOPREP,    CReportFailed },
    { FH_SVC_XFER_KEPT,       "WD",  "",    PrepKept,  CXferKept },
    { FH_SVC_KEPT_DONE,       "W",   "",    NOPREP,    CKeptDone },
    { FH_SVC_DEV_PRESENT,     "W",   "",    NOPREP,    CDevPresent },
    { FH_SVC_DEV_ABSENT,      "W",   "",    NOPREP,    CDevAbsent },
    { FH_SVC_DEV_REQUESTS_IDLE, "WD", "cs", NOPREP, CRequestsIdle },
    { FH_SVC_DEV_CLIENT_STATE, "W", "", PrepClientState, CClientState },
    { FH_SVC_DEV_ABSENT_DONE, "W",   "",    NOPREP,    CDevAbsentDone },
    { FH_SVC_DEV_REFUNCTION,  "W",   "",    NOPREP,    CDevRefunction },
    { FH_SVC_DEV_DORMANT_ALL, "W",   "",    NOPREP,    CDevDormantAll },
    { FH_SVC_LOG_LINE,        "WDI", "cis", NOPREP,    CLogLine },
    { FH_SVC_REG_READ8,       "WDI", "cis", NOPREP,    CRegRead8 },
    { FH_SVC_REG_READ16,      "WDI", "cis", NOPREP,    CRegRead16 },
    { FH_SVC_REG_READ32,      "WDI", "cis", NOPREP,    CRegRead32 },
    { FH_SVC_REG_WRITE8,      "WDI", "cis", NOPREP,    CRegWrite8 },
    { FH_SVC_REG_WRITE16,     "WDI", "cis", NOPREP,    CRegWrite16 },
    { FH_SVC_REG_WRITE32,     "WDI", "cis", NOPREP,    CRegWrite32 },
    { FH_SVC_IO_IN8,          "WDI", "cis", NOPREP,    CIoIn8 },
    { FH_SVC_IO_IN16,         "WDI", "cis", NOPREP,    CIoIn16 },
    { FH_SVC_IO_IN32,         "WDI", "cis", NOPREP,    CIoIn32 },
    { FH_SVC_IO_OUT8,         "WDI", "cis", NOPREP,    CIoOut8 },
    { FH_SVC_IO_OUT16,        "WDI", "cis", NOPREP,    CIoOut16 },
    { FH_SVC_IO_OUT32,        "WDI", "cis", NOPREP,    CIoOut32 },
    { FH_SVC_CTL_STEP,        "W",   "",    NOPREP,    CCtlStep },
    { FH_SVC_DEV_RESET_BEGIN, "W",   "",    NOPREP,    CResetBegin },
    { FH_SVC_DEV_RESET_RESTORE, "W", "",    NOPREP,    CResetRestore },
    { FH_SVC_DEV_RESET_END,   "W",   "",    NOPREP,    CResetEnd },
    { FH_SVC_TIMER_LOCK,      "WD",  "cis", NOPREP,    CTimerLock }
};

#define ROW_COUNT ((int)(sizeof(Rows) / sizeof(Rows[0])))

/* The states of the locks the grid calls a service in. */
#define ST_NONE         0
#define ST_CTL          1
#define ST_CTL_POLL     2
#define ST_CTL_STAGE    3
#define ST_POLL         4
#define ST_STAGE        5
#define ST_SERIAL       6
#define ST_SERIAL_CTL   7
#define ST_COUNT        8

static const char *const StateNames[ST_COUNT] = {
    "no lock", "controller lock", "controller and poll locks", "controller and staging locks",
    "poll lock alone", "staging lock alone", "serial hold", "serial hold and controller lock"
};

static const char *const CtxNames[] = { "none", "work", "deferred", "interrupt" };

/* Takes the locks of state st in context ctx through the fake's own
   services, then leaves the context at ctx. */
static void Establish(int ctx, int st)
{
    FhSetContext(ctx);
    if (st == ST_SERIAL || st == ST_SERIAL_CTL)
        (void)RdcuSvcSerialHold(&Host, (RDCU_DEV *)RDCU_NULL);
    if (st == ST_CTL || st == ST_CTL_POLL || st == ST_CTL_STAGE || st == ST_SERIAL_CTL)
        (void)RdcuSvcCtlLock(&Host);
    if (st == ST_CTL_POLL || st == ST_POLL)
        (void)RdcuSvcPollLock(&Host);
    if (st == ST_CTL_STAGE || st == ST_STAGE)
        (void)RdcuSvcStageLock(&Host);
}

static int Has(const char *s, char c)
{
    return strchr(s, c) != NULL;
}

/* The reason this file's table expects, 0 for accepted. */
static int Expected(const ROW *r, int ctx, int st)
{
    char c = ctx == FH_CTX_WORK ? 'W' : ctx == FH_CTX_DEFERRED ? 'D' : ctx == FH_CTX_INTERRUPT ? 'I' : '?';
    int ctl = st == ST_CTL || st == ST_CTL_POLL || st == ST_CTL_STAGE || st == ST_SERIAL_CTL;
    int inner = st == ST_CTL_POLL || st == ST_CTL_STAGE || st == ST_POLL || st == ST_STAGE;
    int serial = st == ST_SERIAL || st == ST_SERIAL_CTL;
    if (!Has(r->Ctx, c))
        return FH_WHY_CONTEXT;
    if (ctl && !Has(r->Locks, 'c'))
        return FH_WHY_CTL_HELD;
    if (inner && !Has(r->Locks, 'i'))
        return FH_WHY_INNER_HELD;
    if (serial && !Has(r->Locks, 's'))
        return FH_WHY_SERIAL_HELD;
    if (r->Svc == FH_SVC_DEV_REQUESTS_IDLE && !ctl)
        return FH_WHY_NOT_HELD;
    return 0;
}

static int GridAccepted[FH_SVC_COUNT];
static int GridRefused[FH_SVC_COUNT];

static void GridPoint(const ROW *r, int ctx, int st)
{
    int before, want, got = 0, svc = -1, n;
    char what[256];

    Fresh("the grid");
    FhSetContext(FH_CTX_WORK);
    if (r->Prep != NOPREP)
        r->Prep();
    Establish(ctx, st);
    sprintf(what, "%s set up in %s with %s", FhServiceName(r->Svc), CtxNames[ctx], StateNames[st]);
    Clean(what);
    before = FhViolations();
    r->Call();
    n = FhViolations() - before;
    if (n > 0)
        FhViolationAt(before, &svc, &got);
    want = Expected(r, ctx, st);
    sprintf(what, "%s in %s with %s: expected %s, got %s (%d recorded)", FhServiceName(r->Svc),
            CtxNames[ctx], StateNames[st], want ? FhWhyName(want) : "accepted",
            n ? FhWhyName(got) : "accepted", n);
    if (want == 0) {
        CHECK(n == 0, what);
        GridAccepted[r->Svc]++;
    } else {
        CHECK(n == 1 && svc == r->Svc && got == want, what);
        GridRefused[r->Svc]++;
    }
    /* What the call left allocated goes back in a clean state. */
    FhReset();
    FhSetContext(FH_CTX_WORK);
    if (Blk != NULL) {
        RdcuSvcMemFree(Blk);
        Blk = NULL;
    }
}

static void CaseGrid(void)
{
    int i, st;
    int covered = 0;
    for (i = 0; i < ROW_COUNT; i++) {
        for (st = 0; st < ST_COUNT; st++)
            GridPoint(&Rows[i], FH_CTX_WORK, st);
        for (st = 0; st <= ST_STAGE; st++)
            GridPoint(&Rows[i], FH_CTX_DEFERRED, st);
        GridPoint(&Rows[i], FH_CTX_INTERRUPT, ST_NONE);
        GridPoint(&Rows[i], FH_CTX_NONE, ST_NONE);
    }
    Case = "the grid";
    for (i = 0; i < ROW_COUNT; i++) {
        CHECK(GridAccepted[Rows[i].Svc] > 0, FhServiceName(Rows[i].Svc));
        CHECK(GridRefused[Rows[i].Svc] > 0, FhServiceName(Rows[i].Svc));
    }
    /* Every service is in the grid once, but the five that release, which
       CaseUnlocks and CaseTimerLock call. */
    for (i = 0; i < FH_SVC_COUNT; i++) {
        int released = i == FH_SVC_CTL_UNLOCK || i == FH_SVC_POLL_UNLOCK || i == FH_SVC_STAGE_UNLOCK
            || i == FH_SVC_SERIAL_UNHOLD || i == FH_SVC_TIMER_UNLOCK;
        int points = GridAccepted[i] + GridRefused[i];
        CHECK(released ? points == 0 : points == 16, FhServiceName(i));
        if (points)
            covered++;
    }
    CHECK(covered + 5 == FH_SVC_COUNT, "the grid covers every other service");
}

/* ---- The unlocks and the unhold -------------------------------------- */

static void CaseUnlocks(void)
{
    RDCU_TOKEN t, p, s;
    int ctxs[2], k;

    ctxs[0] = FH_CTX_WORK;
    ctxs[1] = FH_CTX_DEFERRED;
    for (k = 0; k < 2; k++) {
        Fresh(k == 0 ? "the unlocks, held, in work" : "the unlocks, held, in deferred");
        FhSetContext(ctxs[k]);
        t = RdcuSvcCtlLock(&Host);
        p = RdcuSvcPollLock(&Host);
        RdcuSvcPollUnlock(&Host, p);
        s = RdcuSvcStageLock(&Host);
        RdcuSvcStageUnlock(&Host, s);
        RdcuSvcCtlUnlock(&Host, t);
        p = RdcuSvcPollLock(&Host);
        RdcuSvcPollUnlock(&Host, p);
        Clean("each lock taken and released");
        CHECK(FhCtlHeld() == 0 && FhPollHeld() == 0 && FhStageHeld() == 0, "nothing held after");
    }

    Fresh("the serial hold, held");
    FhSetContext(FH_CTX_WORK);
    CHECK(RdcuSvcSerialHold(&Host, (RDCU_DEV *)RDCU_NULL) == RDCU_TRUE, "unique by default");
    t = RdcuSvcCtlLock(&Host);
    RdcuSvcCtlUnlock(&Host, t);
    RdcuSvcSerialUnhold(&Host);
    Clean("held, the controller lock inside it, released");
    Host.SerialUnique = RDCU_FALSE;
    CHECK(RdcuSvcSerialHold(&Host, (RDCU_DEV *)RDCU_NULL) == RDCU_FALSE, "the answer the test set");
    RdcuSvcSerialUnhold(&Host);

    Fresh("an unlock of a lock not held");
    FhSetContext(FH_CTX_WORK);
    RdcuSvcCtlUnlock(&Host, (RDCU_TOKEN)0);
    CHECK(FhViolations() == 1 && ViolationIs(0, FH_SVC_CTL_UNLOCK, FH_WHY_NOT_HELD), "controller");
    RdcuSvcPollUnlock(&Host, (RDCU_TOKEN)0);
    CHECK(FhViolations() == 2 && ViolationIs(1, FH_SVC_POLL_UNLOCK, FH_WHY_NOT_HELD), "poll");
    RdcuSvcStageUnlock(&Host, (RDCU_TOKEN)0);
    CHECK(FhViolations() == 3 && ViolationIs(2, FH_SVC_STAGE_UNLOCK, FH_WHY_NOT_HELD), "staging");
    RdcuSvcSerialUnhold(&Host);
    CHECK(FhViolations() == 4 && ViolationIs(3, FH_SVC_SERIAL_UNHOLD, FH_WHY_NOT_HELD), "serial");

    Fresh("an unlock of another controller's lock");
    FhSetContext(FH_CTX_WORK);
    t = RdcuSvcCtlLock(&Host);
    RdcuSvcCtlUnlock(&Host2, t);
    CHECK(FhViolations() == 1 && ViolationIs(0, FH_SVC_CTL_UNLOCK, FH_WHY_NOT_HELD), "refused");
    CHECK(FhCtlHeld() == 1, "still held");

    /* The poll and staging locks and the serial hold are each one
       controller's too: released by another controller, they stay held. */
    Fresh("the poll and staging locks and the serial hold released by another controller");
    FhSetContext(FH_CTX_WORK);
    p = RdcuSvcPollLock(&Host);
    RdcuSvcPollUnlock(&Host2, p);
    CHECK(FhViolations() == 1 && ViolationIs(0, FH_SVC_POLL_UNLOCK, FH_WHY_NOT_HELD), "poll refused");
    CHECK(FhPollHeld() == 1, "poll still held");
    RdcuSvcPollUnlock(&Host, p);
    CHECK(FhViolations() == 1 && FhPollHeld() == 0, "poll released by its own controller");
    s = RdcuSvcStageLock(&Host);
    RdcuSvcStageUnlock(&Host2, s);
    CHECK(FhViolations() == 2 && ViolationIs(1, FH_SVC_STAGE_UNLOCK, FH_WHY_NOT_HELD), "staging refused");
    CHECK(FhStageHeld() == 1, "staging still held");
    RdcuSvcStageUnlock(&Host, s);
    CHECK(FhViolations() == 2 && FhStageHeld() == 0, "staging released by its own controller");
    (void)RdcuSvcSerialHold(&Host, (RDCU_DEV *)RDCU_NULL);
    RdcuSvcSerialUnhold(&Host2);
    CHECK(FhViolations() == 3 && ViolationIs(2, FH_SVC_SERIAL_UNHOLD, FH_WHY_NOT_HELD), "unhold refused");
    CHECK(FhSerialHeld() == 1, "hold still held");
    RdcuSvcSerialUnhold(&Host);
    CHECK(FhViolations() == 3 && FhSerialHeld() == 0, "unheld by its own controller");

    /* A token another controller's lock gave is not this controller's. */
    Fresh("an unlock with another controller's token");
    FhSetContext(FH_CTX_WORK);
    t = RdcuSvcCtlLock(&Host2);
    RdcuSvcCtlUnlock(&Host2, t);
    p = RdcuSvcPollLock(&Host2);
    RdcuSvcPollUnlock(&Host2, p);
    s = RdcuSvcStageLock(&Host2);
    RdcuSvcStageUnlock(&Host2, s);
    Clean("the second controller's locks taken and released");
    (void)RdcuSvcCtlLock(&Host);
    RdcuSvcCtlUnlock(&Host, t);
    CHECK(FhViolations() == 1 && ViolationIs(0, FH_SVC_CTL_UNLOCK, FH_WHY_TOKEN), "controller refused");
    CHECK(FhCtlHeld() == 1, "controller still held");
    (void)RdcuSvcPollLock(&Host);
    RdcuSvcPollUnlock(&Host, p);
    CHECK(FhViolations() == 2 && ViolationIs(1, FH_SVC_POLL_UNLOCK, FH_WHY_TOKEN), "poll refused");
    CHECK(FhPollHeld() == 1, "poll still held");
    FhReset();
    FhSetContext(FH_CTX_WORK);
    (void)RdcuSvcStageLock(&Host);
    RdcuSvcStageUnlock(&Host, s);
    CHECK(FhViolations() == 1 && ViolationIs(0, FH_SVC_STAGE_UNLOCK, FH_WHY_TOKEN), "staging refused");
    CHECK(FhStageHeld() == 1, "staging still held");

    Fresh("an unlock with another token");
    FhSetContext(FH_CTX_WORK);
    t = RdcuSvcCtlLock(&Host);
    p = RdcuSvcPollLock(&Host);
    s = (RDCU_TOKEN)((RDCU_UPTR)p + 1);
    RdcuSvcPollUnlock(&Host, s);
    CHECK(FhViolations() == 1 && ViolationIs(0, FH_SVC_POLL_UNLOCK, FH_WHY_TOKEN), "poll");
    RdcuSvcCtlUnlock(&Host, p);
    CHECK(FhViolations() == 2 && ViolationIs(1, FH_SVC_CTL_UNLOCK, FH_WHY_TOKEN), "controller");
    (void)t;

    Fresh("an unlock in interrupt context");
    FhSetContext(FH_CTX_DEFERRED);
    t = RdcuSvcCtlLock(&Host);
    FhSetContext(FH_CTX_INTERRUPT);
    RdcuSvcCtlUnlock(&Host, t);
    CHECK(FhViolations() == 1 && ViolationIs(0, FH_SVC_CTL_UNLOCK, FH_WHY_CONTEXT), "controller");

    Fresh("the unhold in deferred context");
    FhSetContext(FH_CTX_WORK);
    (void)RdcuSvcSerialHold(&Host, (RDCU_DEV *)RDCU_NULL);
    FhSetContext(FH_CTX_DEFERRED);
    RdcuSvcSerialUnhold(&Host);
    CHECK(FhViolations() == 1 && ViolationIs(0, FH_SVC_SERIAL_UNHOLD, FH_WHY_CONTEXT), "refused");

    Fresh("the unhold with the controller lock held");
    FhSetContext(FH_CTX_WORK);
    (void)RdcuSvcSerialHold(&Host, (RDCU_DEV *)RDCU_NULL);
    t = RdcuSvcCtlLock(&Host);
    RdcuSvcSerialUnhold(&Host);
    CHECK(FhViolations() == 1 && ViolationIs(0, FH_SVC_SERIAL_UNHOLD, FH_WHY_CTL_HELD), "refused");

    Fresh("two controller locks at once");
    FhSetContext(FH_CTX_WORK);
    t = RdcuSvcCtlLock(&Host);
    (void)RdcuSvcCtlLock(&Host2);
    CHECK(FhViolations() == 1 && ViolationIs(0, FH_SVC_CTL_LOCK, FH_WHY_CTL_HELD), "refused");
}

/* ---- The timer lock (0.13; record 0061, gap T1) ---------------------- */

/* The services the timer lock's list allows with it held. */
static int TimerListed(int svc)
{
    return svc == FH_SVC_CLOCK_MS || svc == FH_SVC_DEFER_AT || svc == FH_SVC_ATOMIC_ADD ||
           svc == FH_SVC_ATOMIC_XCHG;
}

static void CaseTimerLock(void)
{
    RDCU_TOKEN t, c, p, s;
    int ctxs[2], k, i, before, n, svc, why;
    char what[256];

    ctxs[0] = FH_CTX_WORK;
    ctxs[1] = FH_CTX_DEFERRED;
    for (k = 0; k < 2; k++) {
        Fresh(k == 0 ? "the timer lock, alone and inside each lock, in work"
                     : "the timer lock, alone and inside each lock, in deferred");
        FhSetContext(ctxs[k]);
        t = RdcuSvcTimerLock(&Host);
        CHECK(FhTimerHeld() == 1, "held alone");
        RdcuSvcTimerUnlock(&Host, t);
        c = RdcuSvcCtlLock(&Host);
        t = RdcuSvcTimerLock(&Host);
        RdcuSvcTimerUnlock(&Host, t);
        p = RdcuSvcPollLock(&Host);
        t = RdcuSvcTimerLock(&Host);
        RdcuSvcTimerUnlock(&Host, t);
        RdcuSvcPollUnlock(&Host, p);
        s = RdcuSvcStageLock(&Host);
        t = RdcuSvcTimerLock(&Host);
        RdcuSvcTimerUnlock(&Host, t);
        RdcuSvcStageUnlock(&Host, s);
        RdcuSvcCtlUnlock(&Host, c);
        Clean("taken and released alone and inside the controller, poll and staging locks");
        CHECK(FhTimerHeld() == 0, "nothing held after");
    }

    /* Every service of the grid called with the timer lock alone held, in
       work context: the timer lock's list accepted, every other refused for
       the timer lock, the innermost (no lock taken inside it). */
    for (i = 0; i < ROW_COUNT; i++) {
        if (!Has(Rows[i].Ctx, 'W'))
            continue;
        Fresh("a service with the timer lock held");
        FhSetContext(FH_CTX_WORK);
        if (Rows[i].Prep != NOPREP)
            Rows[i].Prep();
        t = RdcuSvcTimerLock(&Host);
        before = FhViolations();
        Rows[i].Call();
        n = FhViolations() - before;
        svc = -1;
        why = 0;
        if (n > 0)
            FhViolationAt(before, &svc, &why);
        sprintf(what, "%s with the timer lock held: %s", FhServiceName(Rows[i].Svc),
                n ? FhWhyName(why) : "accepted");
        if (TimerListed(Rows[i].Svc))
            CHECK(n == 0, what);
        else
            CHECK(n == 1 && svc == Rows[i].Svc && why == FH_WHY_TIMER_HELD, what);
        FhReset();
        FhSetContext(FH_CTX_WORK);
        if (Blk != NULL) {
            RdcuSvcMemFree(Blk);
            Blk = NULL;
        }
    }

    Fresh("the timer lock's unlock refused");
    FhSetContext(FH_CTX_WORK);
    RdcuSvcTimerUnlock(&Host, (RDCU_TOKEN)0);
    CHECK(FhViolations() == 1 && ViolationIs(0, FH_SVC_TIMER_UNLOCK, FH_WHY_NOT_HELD), "not held");
    t = RdcuSvcTimerLock(&Host);
    RdcuSvcTimerUnlock(&Host2, t);
    CHECK(FhViolations() == 2 && ViolationIs(1, FH_SVC_TIMER_UNLOCK, FH_WHY_NOT_HELD), "another controller");
    CHECK(FhTimerHeld() == 1, "still held");
    RdcuSvcTimerUnlock(&Host, (RDCU_TOKEN)((RDCU_UPTR)t + 1));
    CHECK(FhViolations() == 3 && ViolationIs(2, FH_SVC_TIMER_UNLOCK, FH_WHY_TOKEN), "another token");
    RdcuSvcTimerUnlock(&Host, t);
    CHECK(FhViolations() == 3 && FhTimerHeld() == 0, "released by its own controller");

    Fresh("the timer lock in interrupt context");
    FhSetContext(FH_CTX_INTERRUPT);
    (void)RdcuSvcTimerLock(&Host);
    CHECK(FhViolations() == 1 && ViolationIs(0, FH_SVC_TIMER_LOCK, FH_WHY_CONTEXT), "refused");
}

/* ---- RdcuSvcIrqSync ------------------------------------------------- */

static RDCU_U32 IrqTakesLock(void *context)
{
    (void)context;
    (void)RdcuSvcCtlLock(&Host);
    return 0;
}

static RDCU_U32 IrqSetsEvent(void *context)
{
    (void)context;
    RdcuSvcEventSet(&Host, &Ev);
    (void)RdcuSvcRegRead32(Regs, 4);
    (void)RdcuSvcAtomicXchg(&Word, 1);
    RdcuSvcKick(&Host);
    return 9;
}

static void CaseIrqSync(void)
{
    RDCU_TOKEN t;

    Fresh("RdcuSvcIrqSync runs its function in interrupt context");
    FhSetContext(FH_CTX_DEFERRED);
    CHECK(RdcuSvcIrqSync(&Host, IrqFn, (void *)(RDCU_UPTR)42) == 42, "its value");
    CHECK(SeenCtx == FH_CTX_INTERRUPT, "interrupt context inside");
    CHECK(FhContext() == FH_CTX_DEFERRED, "the context restored");
    Clean("accepted");

    Fresh("a lock taken in RdcuSvcIrqSync's function");
    FhSetContext(FH_CTX_WORK);
    (void)RdcuSvcIrqSync(&Host, IrqTakesLock, RDCU_NULL);
    CHECK(FhViolations() == 1 && ViolationIs(0, FH_SVC_CTL_LOCK, FH_WHY_CONTEXT), "refused");

    Fresh("RdcuSvcIrqSync with the controller lock held");
    FhSetContext(FH_CTX_WORK);
    RdcuSvcEventInit(&Host, &Ev, RDCU_EVENT_NOTIFICATION);
    t = RdcuSvcCtlLock(&Host);
    CHECK(RdcuSvcIrqSync(&Host, IrqSetsEvent, RDCU_NULL) == 9, "its value");
    RdcuSvcCtlUnlock(&Host, t);
    Clean("an event set, a register read, an exchange and a kick inside");
    CHECK(Host.Kicks == 1, "the kick");

    Fresh("RdcuSvcIrqSync at the stop's steps");
    FhSetContext(FH_CTX_WORK);
    Host.StopStep = 3;
    (void)RdcuSvcIrqSync(&Host, IrqFn, RDCU_NULL);
    Clean("step 3 accepted");
    Host.StopStep = 4;
    (void)RdcuSvcIrqSync(&Host, IrqFn, RDCU_NULL);
    CHECK(FhViolations() == 1 && ViolationIs(0, FH_SVC_IRQ_SYNC, FH_WHY_STOP_STEP), "step 4 refused");
    Host.StopStep = 6;
    (void)RdcuSvcIrqSync(&Host, IrqFn, RDCU_NULL);
    CHECK(FhViolations() == 2 && ViolationIs(1, FH_SVC_IRQ_SYNC, FH_WHY_STOP_STEP), "step 6 refused");
}

/* ---- What each service's comment rules out ------------------------- */

static void CaseArguments(void)
{
    RDCU_EVENT raw;
    struct RdcuHost stray;

    Fresh("an atomic delta");
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuSvcAtomicAdd(&Word, 1) == 1, "+1");
    CHECK(RdcuSvcAtomicAdd(&Word, -1) == 0, "-1");
    Clean("+1 and -1 accepted");
    (void)RdcuSvcAtomicAdd(&Word, 2);
    CHECK(FhViolations() == 1 && ViolationIs(0, FH_SVC_ATOMIC_ADD, FH_WHY_ARG), "+2 refused");
    CHECK(RdcuSvcAtomicXchg(&Word, 7) == 2 && Word == 7, "the exchange");

    Fresh("an event not initialized");
    FhSetContext(FH_CTX_DEFERRED);
    memset(&raw, 0, sizeof(raw));
    RdcuSvcEventSet(&Host, &raw);
    CHECK(FhViolations() == 1 && ViolationIs(0, FH_SVC_EVENT_SET, FH_WHY_ARG), "refused");
    RdcuSvcEventInit(&Host, &raw, 3);
    CHECK(FhViolations() == 2 && ViolationIs(1, FH_SVC_EVENT_INIT, FH_WHY_ARG), "a kind not stated");

    Fresh("a cancel reason");
    FhSetContext(FH_CTX_INTERRUPT);
    RdcuSvcWaitCancel(&Host, RDCU_CANCEL_NONE);
    CHECK(FhViolations() == 1 && ViolationIs(0, FH_SVC_WAIT_CANCEL, FH_WHY_ARG), "none refused");
    CHECK(Host.Cancel == RDCU_CANCEL_NONE, "the word unchanged");

    Fresh("a handle the fake did not initialize");
    FhSetContext(FH_CTX_WORK);
    memset(&stray, 0, sizeof(stray));
    RdcuSvcKick(&stray);
    CHECK(FhViolations() == 1 && ViolationIs(0, FH_SVC_KICK, FH_WHY_ARG), "refused");
}

/* ---- What the fake does --------------------------------------------- */

static int HookCalls;
static int HookCtx;
static RDCU_U32 HookSetAt;      /* the virtual ms at which the hook acts */

static void HookCancel(RDCU_HOST *host, void *context)
{
    (void)context;
    HookCalls++;
    HookCtx = FhContext();
    if (RdcuSvcClockMs() == HookSetAt)
        RdcuSvcWaitCancel(host, RDCU_CANCEL_GONE);
}

static void HookSet(RDCU_HOST *host, void *context)
{
    HookCalls++;
    HookCtx = FhContext();
    if (RdcuSvcClockMs() == HookSetAt)
        RdcuSvcEventSet(host, (RDCU_EVENT *)context);
}

static void CaseTime(void)
{
    RDCU_U32 lo, hi, cpu;

    Fresh("virtual time");
    FhSetContext(FH_CTX_WORK);
    CHECK(RdcuSvcClockMs() == 0, "starts at 0");
    RdcuSvcStall(999);
    CHECK(RdcuSvcClockMs() == 0, "999 us");
    RdcuSvcStall(1);
    CHECK(RdcuSvcClockMs() == 1, "1,000 us");
    RdcuSvcStall(2500);
    CHECK(RdcuSvcClockMs() == 3, "3,500 us");
    CHECK(RdcuSvcSleep(&Host, 10) == RDCU_WAIT_ELAPSED && RdcuSvcClockMs() == 13, "a sleep of 10");
    FhSetClock(0xFFFFFFFEUL);
    RdcuSvcStall(3000);
    CHECK(RdcuSvcClockMs() == 1, "the count wraps");
    RdcuSvcClockFine(&lo, &hi, &cpu);
    CHECK(lo == 0 && hi == 0 && cpu == 0, "no fine count by default");
    FhSetClock(2);
    FhFineRate = 1000;
    RdcuSvcClockFine(&lo, &hi, &cpu);
    CHECK(lo == 2000, "the fine count at its rate");
    Clean("time");

    Fresh("a sleep cancelled");
    FhSetContext(FH_CTX_WORK);
    RdcuSvcWaitCancel(&Host, RDCU_CANCEL_STOPPING);
    CHECK(RdcuSvcSleep(&Host, 10) == RDCU_WAIT_CANCELLED, "cancelled at once");
    CHECK(RdcuSvcClockMs() == 0, "no time passed");
    Host.Cancel = RDCU_CANCEL_NONE;
    Host.WaitHook = HookCancel;
    HookSetAt = 4;
    HookCalls = 0;
    CHECK(RdcuSvcSleep(&Host, 10) == RDCU_WAIT_CANCELLED, "cancelled from the deferred entry");
    CHECK(RdcuSvcClockMs() == 4 && HookCalls == 4, "at the 4th ms");
    CHECK(HookCtx == FH_CTX_DEFERRED && FhContext() == FH_CTX_WORK, "the hook in deferred context");
    CHECK(Host.Cancel == RDCU_CANCEL_GONE, "gone");
    RdcuSvcWaitCancel(&Host, RDCU_CANCEL_STOPPING);
    CHECK(RdcuSvcWaitCancelled(&Host) == RDCU_CANCEL_GONE, "gone is not replaced by stopping");
    Clean("sleep");

    Fresh("the cancel word set at the Nth sleep");
    FhSetContext(FH_CTX_WORK);
    Host.CancelAtSleep = 3;
    CHECK(RdcuSvcSleep(&Host, 2) == RDCU_WAIT_ELAPSED && RdcuSvcSleep(&Host, 2) == RDCU_WAIT_ELAPSED,
          "the first two sleeps run out");
    CHECK(RdcuSvcClockMs() == 4 && Host.Cancel == RDCU_CANCEL_NONE, "4 ms, the word clear");
    CHECK(RdcuSvcSleep(&Host, 5) == RDCU_WAIT_CANCELLED && RdcuSvcClockMs() == 4, "the third ended at once");
    CHECK(Host.Cancel == RDCU_CANCEL_STOPPING && Host.CancelAtSleep == 0 && Host.Sleeps == 3,
          "stopping, by default; three sleeps counted");
    Host.Cancel = RDCU_CANCEL_NONE;
    Host.CancelAtSleep = 1;
    Host.CancelAtSleepReason = RDCU_CANCEL_GONE;
    CHECK(RdcuSvcSleep(&Host, 5) == RDCU_WAIT_CANCELLED && Host.Cancel == RDCU_CANCEL_GONE, "the reason asked");
    Host.Cancel = RDCU_CANCEL_NONE;
    CHECK(RdcuSvcSleep(&Host, 1) == RDCU_WAIT_ELAPSED && Host.Cancel == RDCU_CANCEL_NONE, "once only");
    Clean("sleep at N");
}

static void CaseEvents(void)
{
    Fresh("a synchronization event");
    FhSetContext(FH_CTX_WORK);
    RdcuSvcEventInit(&Host, &Ev, RDCU_EVENT_SYNCHRONIZATION);
    CHECK(RdcuSvcEventWait(&Host, &Ev, 3) == RDCU_WAIT_TIMED_OUT && RdcuSvcClockMs() == 3, "not set at init");
    RdcuSvcEventSet(&Host, &Ev);
    CHECK(RdcuSvcEventWait(&Host, &Ev, 3) == RDCU_WAIT_SIGNALLED && RdcuSvcClockMs() == 3, "signalled at once");
    CHECK(RdcuSvcEventWait(&Host, &Ev, 0) == RDCU_WAIT_TIMED_OUT, "the signal consumed");
    RdcuSvcEventSet(&Host, &Ev);
    RdcuSvcEventReset(&Host, &Ev);
    CHECK(RdcuSvcEventWait(&Host, &Ev, 0) == RDCU_WAIT_TIMED_OUT, "reset");
    Host.WaitHook = HookSet;
    Host.WaitHookContext = &Ev;
    HookSetAt = 8;
    CHECK(RdcuSvcEventWait(&Host, &Ev, 100) == RDCU_WAIT_SIGNALLED, "set from the deferred entry");
    CHECK(RdcuSvcClockMs() == 8, "at the 8th ms");
    Clean("synchronization");

    Fresh("a notification event");
    FhSetContext(FH_CTX_WORK);
    RdcuSvcEventInit(&Host, &Ev, RDCU_EVENT_NOTIFICATION);
    RdcuSvcEventSet(&Host, &Ev);
    CHECK(RdcuSvcEventWait(&Host, &Ev, 0) == RDCU_WAIT_SIGNALLED, "signalled");
    CHECK(RdcuSvcEventWait(&Host, &Ev, 0) == RDCU_WAIT_SIGNALLED, "still set");
    RdcuSvcEventReset(&Host, &Ev);
    CHECK(RdcuSvcEventWait(&Host, &Ev, 0) == RDCU_WAIT_TIMED_OUT, "until reset");
    Clean("notification");

    Fresh("cancelled over signalled");
    FhSetContext(FH_CTX_WORK);
    RdcuSvcEventInit(&Host, &Ev, RDCU_EVENT_SYNCHRONIZATION);
    RdcuSvcEventSet(&Host, &Ev);
    RdcuSvcWaitCancel(&Host, RDCU_CANCEL_STOPPING);
    CHECK(RdcuSvcEventWait(&Host, &Ev, 5) == RDCU_WAIT_CANCELLED, "cancelled");
    Host.Cancel = RDCU_CANCEL_NONE;
    CHECK(RdcuSvcEventWait(&Host, &Ev, 0) == RDCU_WAIT_SIGNALLED, "the event left as it was");
    Clean("precedence");
}

static void CaseMemory(void)
{
    void *a, *b;
    RDCU_DEVADDR d1, d2;

    Fresh("memory");
    FhSetContext(FH_CTX_DEFERRED);
    a = RdcuSvcMemAlloc(24);
    CHECK(a != NULL && FhMemLive == 1, "allocated");
    CHECK(((RDCU_U8 *)a)[0] == 0 && ((RDCU_U8 *)a)[23] == 0, "zeroed");
    FhMemFailAt = 2;
    b = RdcuSvcMemAlloc(8);
    CHECK(b != NULL, "the first after the switch");
    CHECK(RdcuSvcMemAlloc(8) == NULL, "the 2nd fails");
    RdcuSvcMemFree(a);
    RdcuSvcMemFree(b);
    CHECK(FhMemLive == 0, "every block back");
    Clean("memory");

    Fresh("DMA memory");
    FhSetContext(FH_CTX_WORK);
    a = RdcuSvcDmaAlloc(&Host, 100, 64, 4096, &d1);
    CHECK(a != NULL && (d1 & 63) == 0 && ((RDCU_UPTR)a & 63) == 0, "aligned");
    FhDmaNext = 0x00200F80UL;
    b = RdcuSvcDmaAlloc(&Host, 0x100, 32, 4096, &d2);
    CHECK(b != NULL && d2 == 0x00201000UL, "moved past the boundary it would cross");
    CHECK(FhDmaLive == 2, "two live");
    RdcuSvcDmaFree(&Host, b, 0x100);
    RdcuSvcDmaFree(&Host, a, 100);
    CHECK(FhDmaLive == 0, "both back");
    FhDmaNext = 0xFFFFF000UL;
    CHECK(RdcuSvcDmaAlloc(&Host, 0x2000, 4096, 0x10000, &d1) == NULL, "none above 4 GB");
    FhDmaNext = 0xFFFFE000UL;
    a = RdcuSvcDmaAlloc(&Host, 0x1000, 4096, 4096, &d1);
    CHECK(a != NULL && d1 == 0xFFFFE000UL, "the top of the range");
    FhDmaFailAt = 1;
    CHECK(RdcuSvcDmaAlloc(&Host, 16, 16, 4096, &d2) == NULL && d2 == 0, "the Nth fails");
    Clean("DMA memory");
    RdcuSvcDmaFree(&Host, (void *)&d2, 16);
    CHECK(FhViolations() == 1 && ViolationIs(0, FH_SVC_DMA_FREE, FH_WHY_ARG), "a block not given");
    (void)RdcuSvcDmaAlloc(&Host, 16, 16, 100, &d2);
    CHECK(FhViolations() == 2 && ViolationIs(1, FH_SVC_DMA_ALLOC, FH_WHY_ARG), "a boundary not a power of two");
}

static RDCU_XFER Xfer2;
static int KeptHookCalls;
static int KeptHookCount;       /* KeptCount as the hook saw it */
static int KeptHookCtx;
static int KeptHookCtl;         /* the controller lock on the hook's entry */
static int KeptHookCtlInside;   /* and once the hook took it */
static RDCU_XFER *KeptHookXfer;
static void *KeptHookArg;

/* Records what it was given and takes the controller lock, as a hold made
   while a notice runs would. */
static void KeptHook(RDCU_HOST *host, RDCU_XFER *xfer, void *context)
{
    RDCU_TOKEN t;
    KeptHookCalls++;
    KeptHookCount = host->KeptCount;
    KeptHookCtx = FhContext();
    KeptHookCtl = FhCtlHeld();
    KeptHookXfer = xfer;
    KeptHookArg = context;
    t = RdcuSvcCtlLock(host);
    KeptHookCtlInside = FhCtlHeld();
    RdcuSvcCtlUnlock(host, t);
}

static void CaseRequests(void)
{
    Fresh("deferred runs and timer resolution");
    FhSetContext(FH_CTX_INTERRUPT);
    FhSetClock(100);
    RdcuSvcDeferAt(&Host, 50);
    CHECK(Host.DeferPending && Host.DeferDue == 150, "asked");
    RdcuSvcDeferAt(&Host, 10);
    CHECK(Host.DeferDue == 110, "an earlier ask kept");
    RdcuSvcDeferAt(&Host, 80);
    CHECK(Host.DeferDue == 110 && Host.DeferAsks == 3, "a later ask never delays it");
    FhSetClock(0xFFFFFFF0UL);
    Host.DeferPending = RDCU_FALSE;
    RdcuSvcDeferAt(&Host, 0x20);
    RdcuSvcDeferAt(&Host, 0x30);
    CHECK(Host.DeferDue == 0x10, "compared across the wrap");
    RdcuSvcKick(&Host);
    RdcuSvcWakeWork(&Host);
    RdcuSvcTickWant(&Host, 125);
    RdcuSvcDeliveryPolled(&Host);
    RdcuSvcDmaKeep(&Host);
    CHECK(Host.Kicks == 1 && Host.Wakes == 1 && Host.TickWantUs == 125 && Host.DeliveryPolled == 1
          && Host.DmaKept == 1, "recorded");
    Clean("requests");

    Fresh("recovery, kept transfers and the upcalls");
    FhSetContext(FH_CTX_WORK);
    Place.Slot = 3;
    RdcuSvcReportFailed(&Host, 17, &Place);
    CHECK(Host.Failed == 1 && Host.FailReason == 17 && Host.FailHadPlace && Host.FailPlace.Slot == 3, "failed");
    Host.BusMasterAnswer = RDCU_E_FAILED;
    CHECK(RdcuSvcBusMasterOff(&Host) == RDCU_E_FAILED && Host.BusMasterOffs == 1, "bus master off");
    Xfer.Context = &Place;
    Xfer.Status = RDCU_E_KEPT;
    RdcuSvcXferKept(&Host, &Xfer);
    RdcuSvcKeptDone(&Host);
    CHECK(Host.KeptCount == 1 && Host.KeptContext[0] == &Place && Host.KeptStatus[0] == RDCU_E_KEPT
          && Host.KeptDoneCount == 1, "kept");
    Host.AbsentTicket = 5;
    Host.AbsentDoneAnswer = RDCU_FALSE;
    CHECK(RdcuSvcDevPresent(&Host, (RDCU_DEV *)RDCU_NULL) == RDCU_OK, "present");
    CHECK(RdcuSvcDevAbsent(&Host, (RDCU_DEV *)RDCU_NULL) == 5, "the ticket");
    CHECK(RdcuSvcDevAbsentDone(&Host, 5) == RDCU_FALSE, "not done");
    (void)RdcuSvcDevRefunction(&Host, (RDCU_DEV *)RDCU_NULL);
    RdcuSvcDevDormantAll(&Host);
    CHECK(Host.Presents == 1 && Host.Absents == 1 && Host.Refunctions == 1 && Host.DormantAlls == 1, "counted");
    Host.RestoreAnswer = RDCU_E_NOMEM;
    RdcuSvcDevResetBegin(&Host, (RDCU_DEV *)RDCU_NULL);
    CHECK(RdcuSvcDevResetRestore(&Host, (RDCU_DEV *)RDCU_NULL) == RDCU_E_NOMEM, "the restore's answer");
    RdcuSvcDevResetEnd(&Host, (RDCU_DEV *)RDCU_NULL, RDCU_E_NOMEM);
    CHECK(Host.ResetBegins == 1 && Host.ResetRestores == 1 && Host.ResetEnds == 1
          && Host.ResetEndStatus == RDCU_E_NOMEM, "a reset's steps counted");
    Clean("records");

    Fresh("each notice's transfer, the end's place and the notice's hook");
    FhSetContext(FH_CTX_DEFERRED);
    PrepKept();
    Xfer.Actual = 7;
    Xfer2 = Xfer;
    Xfer2.Actual = 9;
    RdcuSvcXferKept(&Host, &Xfer);
    CHECK(Host.KeptXfer[0] == &Xfer && Host.KeptActual[0] == 7, "the transfer and Actual as the notice read them");
    CHECK(Host.KeptDoneAt == 0, "no end yet");
    Host.KeptHook = KeptHook;
    Host.KeptHookContext = &Place;
    KeptHookCalls = 0;
    RdcuSvcXferKept(&Host, &Xfer2);
    CHECK(Host.KeptXfer[1] == &Xfer2 && Host.KeptActual[1] == 9, "the second transfer");
    CHECK(KeptHookCalls == 1 && KeptHookXfer == &Xfer2 && KeptHookArg == (void *)&Place,
          "the hook given the transfer and its context");
    CHECK(KeptHookCount == 2, "the hook run after the notice is counted");
    CHECK(KeptHookCtx == FH_CTX_DEFERRED && KeptHookCtl == 0, "the hook in the caller's context, no lock held");
    CHECK(KeptHookCtlInside == 1 && FhCtlHeld() == 0, "the controller lock taken and let go in the hook");
    FhSetContext(FH_CTX_WORK);
    RdcuSvcKeptDone(&Host);
    CHECK(Host.KeptDoneCount == 1 && Host.KeptDoneAt == 2, "the end after two notices");
    Host.KeptHook = (FH_KEPT_HOOK)0;
    RdcuSvcXferKept(&Host, &Xfer);
    CHECK(KeptHookCalls == 1 && Host.KeptCount == 3, "no hook once unset");
    RdcuSvcKeptDone(&Host);
    CHECK(Host.KeptDoneCount == 2 && Host.KeptDoneAt == 3, "the place of the last end");
    Clean("kept");
}

static void CaseConfig(void)
{
    RDCU_U32 v;
    RDCU_U8 b[8];
    volatile void *va;
    void *xva;

    Fresh("configuration space");
    FhSetContext(FH_CTX_WORK);
    Host.Pci[0] = 0x86;
    Host.Pci[1] = 0x80;
    Host.Pci[255] = 0x5A;
    CHECK(RdcuSvcPciRead(&Host, 0, b, 2, &Moved) == RDCU_OK && Moved == 2 && b[0] == 0x86 && b[1] == 0x80, "read");
    CHECK(RdcuSvcPciRead(&Host, 254, b, 4, &Moved) == RDCU_E_SHORT && Moved == 2 && b[1] == 0x5A && b[2] == 0,
          "a short read");
    b[0] = 0x06;
    CHECK(RdcuSvcPciWrite(&Host, 4, b, 1, &Moved) == RDCU_OK && Moved == 1 && Host.Pci[4] == 0x06, "write");
    Host.PciFail = RDCU_E_GONE;
    b[0] = 0x11;
    CHECK(RdcuSvcPciRead(&Host, 0, b, 1, &Moved) == RDCU_E_GONE && Moved == 0 && b[0] == 0, "a failed read zeroed");
    Host.ReadAtBdf = (0 << 8) | (31 << 3) | 3;
    Host.ReadAtCfg[0] = 0x22;
    CHECK(RdcuSvcPciReadAt(&Host, 0, 31, 3, 0, b, 1, &Moved) == RDCU_OK && b[0] == 0x22, "another function");
    CHECK(RdcuSvcPciReadAt(&Host, 0, 30, 0, 0, b, 1, &Moved) == RDCU_OK && b[0] == 0xFF, "one not there");
    CHECK(RdcuSvcPciReadAt(&Host, 0, 32, 0, 0, b, 1, &Moved) == RDCU_E_PARAM, "device 32");
    Host.ReadAtSupplied = RDCU_FALSE;
    CHECK(RdcuSvcPciReadAt(&Host, 0, 31, 3, 0, b, 1, &Moved) == RDCU_E_NOT_SUPPLIED && b[0] == 0, "not supplied");
    CHECK(RdcuSvcPhysMap(&Host, 0x000F0000UL, 16, &va) == RDCU_OK && va != RDCU_NULL
          && Host.PhysAddress == 0x000F0000UL, "a window mapped");
    RdcuSvcPhysUnmap(&Host, va, 16);
    Host.PhysSupplied = RDCU_FALSE;
    CHECK(RdcuSvcPhysMap(&Host, 0x000F0000UL, 16, &va) == RDCU_E_NOT_SUPPLIED, "no window");
    PrepXfer();
    CHECK(RdcuSvcXbufMap(&Host, &Xfer, 8, 16, &xva) == RDCU_OK && xva == (void *)(XferBuf + 8), "a buffer mapped");
    RdcuSvcXbufUnmap(&Host, &Xfer, xva);
    Host.XbufBusy = RDCU_TRUE;
    CHECK(RdcuSvcXbufMap(&Host, &Xfer, 0, 16, &xva) == RDCU_E_BUSY, "none now");
    Host.XbufSupplied = RDCU_FALSE;
    CHECK(RdcuSvcXbufMap(&Host, &Xfer, 0, 16, &xva) == RDCU_E_NOT_SUPPLIED, "no staging");
    Clean("configuration space");

    Fresh("the run-time store");
    FhSetContext(FH_CTX_WORK);
    CHECK(RdcuSvcConfigGet(&Host, 0, RDCU_KEEP_BOOT, &v) == RDCU_STORE_ABSENT, "absent");
    CHECK(RdcuSvcConfigPut(&Host, 0, 9, RDCU_KEEP_BOOT) == RDCU_STORE_CREATED, "created");
    CHECK(RdcuSvcConfigPut(&Host, 0, 10, RDCU_KEEP_BOOT) == RDCU_STORE_EXISTS, "exists");
    CHECK(RdcuSvcConfigGet(&Host, 0, RDCU_KEEP_BOOT, &v) == RDCU_STORE_VALUE && v == 9, "never overwritten");
    CHECK(RdcuSvcConfigPut(&Host, 1, 4, RDCU_KEEP_PERSISTENT) == RDCU_STORE_KEPT, "kept");
    FhRestart(&Host);
    CHECK(RdcuSvcConfigGet(&Host, 0, RDCU_KEEP_BOOT, &v) == RDCU_STORE_ABSENT, "the boot value gone after a restart");
    CHECK(RdcuSvcConfigGet(&Host, 1, RDCU_KEEP_PERSISTENT, &v) == RDCU_STORE_VALUE && v == 4, "the persistent one kept");
    Host.PersistentKept = RDCU_FALSE;
    CHECK(RdcuSvcConfigPut(&Host, 1, 5, RDCU_KEEP_PERSISTENT) == RDCU_STORE_NOT_KEPT, "not kept");
    Clean("store");
    CHECK(RdcuSvcConfigPut(&Host, RDCU_SET_COUNT, 0, RDCU_KEEP_BOOT) == RDCU_STORE_FAILED, "a setting not in the table");
    CHECK(FhViolations() == 1 && ViolationIs(0, FH_SVC_CONFIG_PUT, FH_WHY_ARG), "refused");
}

static RDCU_U32 LastRegOffset;
static RDCU_U32 LastRegValue;

static RDCU_U32 ModelRead(volatile void *base, RDCU_U32 offset, int width)
{
    (void)base;
    return 0xA0000000UL | (offset << 4) | (RDCU_U32)width;
}

static void ModelWrite(volatile void *base, RDCU_U32 offset, int width, RDCU_U32 value)
{
    (void)base;
    (void)width;
    LastRegOffset = offset;
    LastRegValue = value;
}

static void CaseLogAndRegisters(void)
{
    Fresh("the log");
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(RdcuSvcLogLine("first") == RDCU_TRUE && FhLogLines == 1 && strcmp(FhLogLast, "first") == 0, "kept");
    FhLogDrop = RDCU_TRUE;
    CHECK(RdcuSvcLogLine("second") == RDCU_FALSE && FhLogDropped == 1 && FhLogLines == 1, "dropped");
    Clean("log");

    Fresh("registers and ports");
    FhSetContext(FH_CTX_INTERRUPT);
    RdcuSvcRegWrite32(Regs, 8, 0x12345678UL);
    CHECK(Regs[2] == 0x12345678UL && RdcuSvcRegRead32(Regs, 8) == 0x12345678UL, "a window's memory");
    RdcuSvcRegWrite16(Regs, 16, 0xBEEF);
    RdcuSvcRegWrite8(Regs, 20, 0x7E);
    CHECK(RdcuSvcRegRead16(Regs, 16) == 0xBEEF && RdcuSvcRegRead8(Regs, 20) == 0x7E, "16 and 8 bits");
    FhRegRead = ModelRead;
    FhRegWrite = ModelWrite;
    CHECK(RdcuSvcRegRead32(Regs, 0x40) == 0xA0000404UL, "the model's read");
    RdcuSvcRegWrite32(Regs, 0x44, 3);
    CHECK(LastRegOffset == 0x44 && LastRegValue == 3, "the model's write");
    RdcuSvcIoOut32(0x3F8, 0x11223344UL);
    CHECK(FhPorts[0x3F8] == 0x44 && FhPorts[0x3FB] == 0x11, "ports little-endian");
    CHECK(RdcuSvcIoIn16(0x3FA) == 0x1122 && RdcuSvcIoIn8(0x3F9) == 0x33 && RdcuSvcIoIn32(0x3F8) == 0x11223344UL,
          "read back");
    RdcuSvcIoOut16(0x60, 0xA55A);
    RdcuSvcIoOut8(0x64, 0xFE);
    CHECK(FhPorts[0x60] == 0x5A && FhPorts[0x61] == 0xA5 && FhPorts[0x64] == 0xFE, "16 and 8 bits");
    Clean("registers");
}

/* ---- What the connection manager's adapter's suite asks of the fake ---- */

static int HookRuns;
static RDCU_U32 HookSaw, StallSaw;
static void XchgHook(volatile RDCU_U32 *p, RDCU_U32 value, void *context)
{
    CHECK(p == &Word && context == (void *)&HookRuns, "the hook's word and context");
    HookSaw = *p * 16 + value;
    HookRuns++;
}
static void StallHook(RDCU_U32 us, void *context)
{
    (void)context;
    StallSaw += us;
}
static int UnlockSaw;
static RDCU_TOKEN Tok;
static void UnlockHook(RDCU_HOST *host, void *context)
{
    CHECK(host == &Host && context == (void *)&UnlockSaw && !FhCtlHeld(),
          "the unlock hook's host and context, the lock free");
    UnlockSaw++;
}

static void CaseHooks(void)
{
    static RDCU_U32 Give[64];
    RDCU_U32 lo, hi, cpu;

    Case = "hooks";
    FhReset();
    FhHostInit(&Host);
    FhSetContext(FH_CTX_WORK);
    Word = 3;
    FhXchgHook = XchgHook;
    FhXchgHookContext = (void *)&HookRuns;
    CHECK(RdcuSvcAtomicXchg(&Word, 5) == 3 && Word == 5, "the exchange");
    CHECK(HookRuns == 1 && HookSaw == 3 * 16 + 5, "its hook runs before it");
    FhStallHook = StallHook;
    RdcuSvcStall(70);
    RdcuSvcStall(30);
    CHECK(StallSaw == 100, "a stall's hook has what was asked");
    FhClockStep = 16;
    FhSetClock(31);
    CHECK(RdcuSvcClockMs() == 16, "a coarse clock");
    RdcuSvcStall(1000);
    CHECK(RdcuSvcClockMs() == 32, "moves a step at once");
    FhFineRate = 1000;
    FhFineAdd = 0xFFFFFFFFUL;
    FhFineCpu = 2;
    RdcuSvcClockFine(&lo, &hi, &cpu);
    CHECK(lo == 32 * 1000 - 1 && cpu == 2, "the fine count placed, its processor");
    FhDmaGive((void *)Give, 0x00400000UL, sizeof(Give));
    memset(Give, 0xEE, sizeof(Give));
    CHECK(RdcuSvcDmaAlloc(&Host, 128, 16, 4096, &DmaDev) == (void *)Give && DmaDev == 0x00400000UL &&
          Give[0] == 0 && FhDmaLive == 1, "a block given");
    DmaBlk = RdcuSvcDmaAlloc(&Host, 128, 16, 4096, &DmaDev);
    CHECK(DmaBlk != (void *)Give && FhDmaLive == 2, "one block");
    RdcuSvcDmaFree(&Host, (void *)Give, 128);
    RdcuSvcDmaFree(&Host, DmaBlk, 128);
    CHECK(FhDmaLive == 0, "given back");
    /* The unlock hook (record 0061, step 2): run once, after the lock is
       free, and cleared before it runs. */
    UnlockSaw = 0;
    FhCtlUnlockHook = UnlockHook;
    FhCtlUnlockHookContext = (void *)&UnlockSaw;
    Tok = RdcuSvcCtlLock(&Host);
    CHECK(UnlockSaw == 0, "not run at the lock");
    RdcuSvcCtlUnlock(&Host, Tok);
    CHECK(UnlockSaw == 1 && FhCtlUnlockHook == (FH_UNLOCK_HOOK)0,
          "run once the lock is free, and cleared");
    Tok = RdcuSvcCtlLock(&Host);
    RdcuSvcCtlUnlock(&Host, Tok);
    CHECK(UnlockSaw == 1, "not run again");
    FhCtlUnlockHook = UnlockHook;
    FhReset();
    CHECK(FhXchgHook == (FH_XCHG_HOOK)0 && FhStallHook == (FH_STALL_HOOK)0 && FhClockStep == 0 &&
          FhFineAdd == 0 && FhFineCpu == 0 && FhCtlUnlockHook == (FH_UNLOCK_HOOK)0,
          "a reset takes them off");
    FhSetContext(FH_CTX_WORK);
    Clean("hooks");
}

/* The clock's bound (rdcuhost.h 0.8, RdcuSvcClockMs; record 0057, step
   4a): readings of a modelled real time at steps of 1, 10 and 16 ms,
   floored and rounded, each phase of the step, keep the bound the fake
   checks; and record 0052, section 7.2's rule holds on them: two readings
   at least 36 apart mean more than 20 ms real, and 52 ms real always reads
   36 or more. */
#define CLOCK_READS     1200
static RDCU_U32 ClockRead[CLOCK_READS];
static RDCU_U32 ClockReal[CLOCK_READS];

static void CaseClock(void)
{
    static const RDCU_U32 steps[3] = { 1, 10, 16 };
    RDCU_U32 si, rnd, phase, i, j;
    int ruleBad, ruleOk;

    Case = "clock";
    for (si = 0; si < 3; si++) {
        for (rnd = 0; rnd < 2; rnd++) {
            for (phase = 0; phase < steps[si]; phase += (steps[si] > 4 ? 3 : 1)) {
                FhReset();
                FhHostInit(&Host);
                FhSetContext(FH_CTX_WORK);
                FhClockStep = steps[si];
                FhClockRound = rnd;
                FhSetClock(1000 + phase);
                for (i = 0; i < CLOCK_READS; i++) {
                    ClockRead[i] = RdcuSvcClockMs();
                    ClockReal[i] = (1000 + phase) * 1000UL + i * 250UL;
                    RdcuSvcStall(250);
                }
                CHECK(FhClockFaults() == 0, "every reading within a step of the real time");
                ruleBad = 0;
                ruleOk = 1;
                for (i = 0; i < CLOCK_READS; i++) {
                    for (j = i + 1; j < CLOCK_READS; j++) {
                        if (ClockRead[j] - ClockRead[i] >= 36 && ClockReal[j] - ClockReal[i] <= 20000UL)
                            ruleBad++;
                        if (ClockReal[j] - ClockReal[i] >= 52000UL && ClockRead[j] - ClockRead[i] < 36)
                            ruleOk = 0;
                    }
                }
                CHECK(ruleBad == 0, "36 read is more than 20 ms real");
                CHECK(ruleOk, "52 ms real reads 36 or more");
                Clean("clock");
            }
        }
    }

    /* The readings themselves: floored, and rounded half up. */
    FhReset();
    FhHostInit(&Host);
    FhSetContext(FH_CTX_WORK);
    FhClockStep = 16;
    FhSetClock(23);
    CHECK(RdcuSvcClockMs() == 16, "floored");
    FhClockRound = 1;
    CHECK(RdcuSvcClockMs() == 16, "rounded down below the half");
    RdcuSvcStall(1000);
    CHECK(RdcuSvcClockMs() == 32, "rounded up at the half");
    FhClockStep = 10;
    FhSetClock(4);
    CHECK(RdcuSvcClockMs() == 0, "10 ms, below the half");
    FhSetClock(5);
    CHECK(RdcuSvcClockMs() == 10, "10 ms, at the half");
    CHECK(FhClockFaults() == 0, "a step or rounding changed, or the clock set, starts afresh");

    /* The check itself, on faults planted: a reading a step late after one
       a step early, one going back by less than a step, and a drift each
       step of which is in the bound but not the whole. */
    FhClockRound = 0;
    FhClockStep = 16;
    FhSetClock(1007);
    RdcuSvcStall(750);
    CHECK(RdcuSvcClockMs() == 992, "a step early, by the floor");
    RdcuSvcStall(250);
    FhClockSkew = 16;
    CHECK(RdcuSvcClockMs() == 1024 && FhClockFaults() == 1, "a step late after it: counted");
    FhClockSkew = 0;
    FhSetClock(1008);
    (void)RdcuSvcClockMs();
    RdcuSvcStall(250);
    FhClockSkew = 0xFFFFFFFFUL;
    CHECK(RdcuSvcClockMs() == 1007 && FhClockFaults() == 2, "back by a millisecond: counted");
    FhSetClock(1008);
    FhClockSkew = 0;
    (void)RdcuSvcClockMs();
    for (i = 1; i <= 3; i++) {
        RdcuSvcStall(250);
        FhClockSkew = 8 * i;
        (void)RdcuSvcClockMs();
    }
    CHECK(FhClockFaults() == 3, "a drift: counted against the first reading");
    FhSetClock(1008);
    FhClockSkew = 0;
    (void)RdcuSvcClockMs();
    FhClockSkew = 16;
    CHECK(RdcuSvcClockMs() == 1024 && FhClockFaults() == 4, "a whole step with no time passed: counted");

    /* Long intervals and the counts' wraps: readings 1,000 s apart for
       5,000 s, past the 2,147,484 ms at which a signed product of the
       first pair's milliseconds would overflow and past the wrap of the
       count of real microseconds; then across the wrap of the
       millisecond count itself. */
    FhReset();
    FhHostInit(&Host);
    FhSetContext(FH_CTX_WORK);
    FhClockStep = 16;
    FhSetClock(1008);
    (void)RdcuSvcClockMs();
    for (i = 0; i < 5; i++) {
        RdcuSvcStall(1000000000UL);
        (void)RdcuSvcClockMs();
    }
    CHECK(FhClockFaults() == 0, "readings 1,000 s apart for 5,000 s: within the bound");
    FhClockSkew = 16;
    (void)RdcuSvcClockMs();
    CHECK(FhClockFaults() == 1, "a step late after 5,000 s: counted");
    FhClockSkew = 0;
    FhSetClock(0xFFFFFF00UL);
    (void)RdcuSvcClockMs();
    for (i = 0; i < 40; i++) {
        RdcuSvcStall(10000);
        (void)RdcuSvcClockMs();
    }
    CHECK(RdcuSvcClockMs() < 0x100UL, "the count wrapped");
    CHECK(FhClockFaults() == 1, "across the wrap of the count: within the bound");
    /* A step that does not divide 2^32, floored and rounded, across the
       wrap: the phase kept, so 19 ms reads as 20 floored or 10 rounded. */
    for (rnd = 0; rnd < 2; rnd++) {
        FhClockStep = 10;
        FhClockRound = rnd;
        FhSetClock(0xFFFFFFF5UL);
        ClockRead[0] = RdcuSvcClockMs();
        for (i = 0; i < 19; i++) {
            RdcuSvcStall(1000);
            ClockRead[1] = RdcuSvcClockMs();
        }
        CHECK(ClockRead[0] == (rnd ? 0xFFFFFFFAUL : 0xFFFFFFF0UL) && ClockRead[1] == 4UL &&
              FhClockFaults() == 1, "10 ms steps across the wrap: the phase kept, within the bound");
    }
    FhClockStep = 16;
    FhClockRound = 0;
    FhSetClock(2000);
    (void)RdcuSvcClockMs();
    RdcuSvcStall(1000);
    FhClockSkew = 4294968UL;
    (void)RdcuSvcClockMs();
    CHECK(FhClockFaults() == 2, "4,294,968 ms ahead, whose microseconds wrap to near the time passed: counted");
    FhClockSkew = 0;
    FhClockStep = 1;
    FhSetClock(3000);
    (void)RdcuSvcClockMs();
    RdcuSvcStall(4000000000UL);
    RdcuSvcStall(294968000UL);
    CHECK(RdcuSvcClockMs() == 3000UL + 4294968UL, "4,294,968 ms passed with no reading between");
    CHECK(FhClockFaults() == 2, "a gap past the range, its microseconds wrapping to near 0: started again, not counted");
    FhReset();
    CHECK(FhClockRound == 0 && FhClockSkew == 0 && FhClockFaults() == 0, "a reset floors, takes the skew off and clears the count");
    FhSetContext(FH_CTX_WORK);
    Clean("clock");
}

static void CaseClientState(void)
{
    RDCU_DEV *device = (RDCU_DEV *)(void *)&ClientToken;

    Fresh("client state lifetime");
    FhSetContext(FH_CTX_WORK);
    PrepClientState();
    CHECK(RdcuSvcDevClientState(&Host, device) == 0, "no client facts");
    Host.ClientStateAnswer = 0xFFFFFFFFUL;
    CHECK(RdcuSvcDevClientState(&Host, device) == 7, "only the three state bits");
    Clean("work observation");
    CHECK(RdcuSvcDevClientState(&Host2, device) == RDCU_DEV_CLIENT_BUSY,
          "wrong host is conservative");
    Host.ClientStateProtected = RDCU_FALSE;
    CHECK(RdcuSvcDevClientState(&Host, device) == RDCU_DEV_CLIENT_BUSY,
          "lookup requires protected presentation");
    Host.ClientStateProtected = RDCU_TRUE;
    Host.ClientStateDevice = RDCU_NULL;
    CHECK(RdcuSvcDevClientState(&Host, device) == RDCU_DEV_CLIENT_BUSY,
          "retired handle rejected");
    CHECK(FhViolations() == 3, "all three lifetime violations recorded");
}

int main(void)
{
    CaseGrid();
    CaseClientState();
    CaseUnlocks();
    CaseTimerLock();
    CaseIrqSync();
    CaseArguments();
    CaseTime();
    CaseEvents();
    CaseMemory();
    CaseRequests();
    CaseConfig();
    CaseLogAndRegisters();
    CaseHooks();
    CaseClock();
    FhReset();
    if (Fails) {
        printf("test_fakehost: %d of %d checks failed\n", Fails, Checks);
        return 1;
    }
    printf("test_fakehost: all %d checks passed\n", Checks);
    return 0;
}
