/*
 * test_tbt_park.c - the connection manager's adapter, src/usb4/rdcutbt.c, on
 * a host with no thread: RdcuTbtWork run on the VxD helpers' executor
 * (hostlib/vxd, design record 0035) on a work stack of the size
 * RDCU_TBT_NEEDS states, through the real switch, over xHCI98's fake fabric
 * (u4_fakefab.c); design record 0051, section 8, "a host with no thread".
 *
 * A wait past the pump's budget parks and returns in a later pump, in the
 * start's firmware-ready poll, a poll pass, a suspend, a resume and the
 * stop's settle; an ask made while a pass is parked begins only after it; an
 * inline wait's polls run a controller's deferred entry and never an entry
 * of the adapter; the actions are drained only after a return that is not
 * parked; a stop asked while parked wins at the next boundary; the removal
 * while parked. The stack's high-water mark, with the fabric's model and
 * the C library on it, is measured and printed.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#include "vxdfake/all.h"
#include "rdcuhost.h"
#include "../../src/usb4/rdcutbt.c"
#include "u4_fakefab.h"

static FAB F;
static RDCU_TBT *T;
static RDCU_TBT_NEEDS Needs;
static RDCU_TBT_START St;
static RDCU_SETTING Set[RDCU_TBT_SET_COUNT];
static unsigned char Pci[256];
static unsigned char Bar[16];
static RDCU_U32 CancelWord;
static RDCV_EVENT CancelEv;
static u32 LastUs;
static u32 Wakes, Kept, Freed;
static u32 InTbt;               /* RdcuTbtWork runs or is parked */
static u32 Deferreds;           /* a controller's deferred entry, run by an inline wait */
static u32 DeferredInTbt;
static u32 Mem[65536];

/* ---- the services, over the helpers ---- */

static void follow(void)
{
    u32 d = fake_us - LastUs;
    LastUs = fake_us;
    if (d != 0) F.Host.Stall(&F, d);
}

void *RdcuSvcMemAlloc(RDCU_SIZE size)
{
    if (size > sizeof(Mem)) return NULL;
    memset(Mem, 0xCC, sizeof(Mem));
    return Mem;
}
void RdcuSvcMemFree(void *p) { (void)p; }
void *RdcuSvcDmaAlloc(RDCU_HOST *host, RDCU_SIZE size, RDCU_SIZE align, RDCU_SIZE boundary, RDCU_DEVADDR *dev)
{
    (void)host; (void)align; (void)boundary;
    if (size > FAB_MEM_BYTES) return NULL;
    *dev = FAB_PHYS;
    return fabMem(&F);
}
void RdcuSvcDmaFree(RDCU_HOST *host, void *p, RDCU_SIZE size) { (void)host; (void)p; (void)size; Freed++; }
void RdcuSvcDmaKeep(RDCU_HOST *host) { (void)host; Kept++; }
RDCU_U32 RdcuSvcAtomicXchg(volatile RDCU_U32 *p, RDCU_U32 v)
{
    RDCU_U32 old = *p;
    *p = v;
    return old;
}
void RdcuSvcStall(RDCU_U32 us) { rdcv_udelay(us); follow(); }
RDCU_U32 RdcuSvcSleep(RDCU_HOST *host, RDCU_U32 ms)
{
    (void)host;
    if (CancelWord != RDCU_CANCEL_NONE) return RDCU_WAIT_CANCELLED;
    (void)rdcv_wait(&CancelEv, ms);
    follow();
    return CancelWord != RDCU_CANCEL_NONE ? RDCU_WAIT_CANCELLED : RDCU_WAIT_ELAPSED;
}
RDCU_U32 RdcuSvcClockMs(void) { return rdcv_ms(); }
void RdcuSvcClockFine(RDCU_U32 *lo, RDCU_U32 *hi, RDCU_U32 *cpu) { *lo = rdcv_fine(); *hi = 0; *cpu = 0; }
void RdcuSvcWakeWork(RDCU_HOST *host) { (void)host; Wakes++; rdcv_wake(); }
void RdcuSvcWaitCancel(RDCU_HOST *host, RDCU_U32 reason)
{
    (void)host;
    if (reason > CancelWord) CancelWord = reason;
    rdcv_event_set(&CancelEv);
}
RDCU_U32 RdcuSvcWaitCancelled(RDCU_HOST *host) { (void)host; return CancelWord; }
RDCU_STATUS RdcuSvcPciRead(RDCU_HOST *host, RDCU_U32 off, void *b, RDCU_U32 n, RDCU_U32 *moved)
{
    (void)host;
    memcpy(b, Pci + off, n);
    *moved = n;
    return RDCU_OK;
}
RDCU_STATUS RdcuSvcPciWrite(RDCU_HOST *host, RDCU_U32 off, const void *b, RDCU_U32 n, RDCU_U32 *moved)
{
    (void)host;
    memcpy(Pci + off, b, n);
    *moved = n;
    return RDCU_OK;
}
RDCU_BOOL RdcuSvcLogLine(const char *text) { (void)text; return RDCU_TRUE; }
static u32 Regs;
RDCU_U32 RdcuSvcRegRead32(volatile void *base, RDCU_U32 off)
{
    (void)base;
    Regs++;
    follow();
    return F.Host.Read32(&F, off);
}
void RdcuSvcRegWrite32(volatile void *base, RDCU_U32 off, RDCU_U32 v)
{
    (void)base;
    Regs++;
    follow();
    F.Host.Write32(&F, off, v);
}

/* ---- the host ---- */

static u32 Passes, PassDone, Parked, ActUp, ActDown, ActResync, DrainedInPark;
static RDCU_U32 NotBefore;
static RDCU_HOST *Handle = (RDCU_HOST *)Bar;

static void drain(void)
{
    RDCU_TBT_ACTION a;
    while (RdcuTbtNextAction(T, &a)) {
        if (InTbt) DrainedInPark++;
        if (a.Kind == RDCU_TBT_ACT_UP) ActUp++;
        else if (a.Kind == RDCU_TBT_ACT_DOWN) ActDown++;
        else ActResync++;
    }
}

static void body(void)
{
    u32 r;
    for (;;) {
        rdcv_pass_begin();
        if (T != NULL) {
            Passes++;
            InTbt = 1;
            r = RdcuTbtWork(T, &NotBefore);
            InTbt = 0;
            if (r == RDCU_WORK_PASS_DONE) PassDone++;
            drain();
        }
        rdcv_pass_end();
        rdcv_yield();
    }
}

static void deferred(void)
{
    Deferreds++;
}

/* A controller's deferred entry, inside the adapter's own wait. */
static void inline_poll(void)
{
    Deferreds++;
    if (InTbt) DeferredInTbt++;
}

static void putCfg(u32 off, u32 v)
{
    Pci[off] = (unsigned char)v;
    Pci[off + 1] = (unsigned char)(v >> 8);
    Pci[off + 2] = (unsigned char)(v >> 16);
    Pci[off + 3] = (unsigned char)(v >> 24);
}

static int Dev;
static void start(int icl)
{
    u32 i;

    vxd_reset();
    T = NULL;
    memset(Pci, 0, sizeof(Pci));
    CancelWord = RDCU_CANCEL_NONE;
    rdcv_event_init(&CancelEv);
    Wakes = Kept = Freed = InTbt = Deferreds = DeferredInTbt = Regs = 0;
    Passes = PassDone = Parked = ActUp = ActDown = ActResync = DrainedInPark = 0;
    fabInit(&F);
    fabHostMinimal(&F);
    Dev = fabDevice(&F, FAB_DEV_USB4);
    LastUs = fake_us;
    CHECK(RdcuTbtCreate(Handle, &T, &Needs) == RDCU_OK, "created");
    t_host(body);
    th.deferred = deferred;
    th.inline_poll = inline_poll;
    th.pass_ms = 10;
    CHECK(Needs.WorkStackBytes / 4 <= T_STACK_DWORDS, "the stated stack is one this test has");
    th.stack_dwords = Needs.WorkStackBytes / 4;
    rdcv_init(&th);
    CHECK(rdcv_prepare() == RDCV_OK && rdcv_arm() == RDCV_OK, "armed");
    memset(&St, 0, sizeof(St));
    St.Version = RDCU_CONTRACT_VERSION;
    St.Size = sizeof(St);
    St.Id.Vendor = icl ? 0x8086 : 0x1022;
    St.Id.Device = icl ? 0xA833 : 0x1668;
    St.Id.Class = 0x0C0340;
    St.Subsystem = 0x00001022UL;
    St.Bar0.Base = Bar;
    St.Bar0.Length = 0x40000;
    St.Bar0.Kind = RDCU_WINDOW_MEMORY;
    for (i = 0; i < RDCU_TBT_SET_COUNT; i++) {
        Set[i].Id = i;
        Set[i].Value = 1;
    }
    Set[RDCU_TBT_SET_POLL_IDLE_MS].Value = 200;
    Set[RDCU_TBT_SET_CMD_TIMEOUT_MS].Value = 5000;
    Set[RDCU_TBT_SET_APPROVE_TIMEOUT_MS].Value = 10000;
    Set[RDCU_TBT_SET_PREOS_CLEANUP].Value = 0;
    Set[RDCU_TBT_SET_ASM_PCIE7].Value = 0;
    St.Settings = Set;
    St.SettingCount = RDCU_TBT_SET_COUNT;
    St.SettingsVersion = RDCU_TBT_SET_TABLE_VERSION;
    St.ClockResolutionMs = 2;
    St.FineRate = rdcv_fine_per_ms() + 1;
    putCfg(0x00, (St.Id.Device << 16) | St.Id.Vendor);
    putCfg(0x04, 2);
    putCfg(0x10, 0xE0000000UL);
}

static u32 HighWater;
static void measure(void)
{
    u32 i;
    for (i = 0; i < th.stack_dwords && t_stack[i] == WORK_FILL; i++)
        ;
    CHECK(i > 16, "the stack's bottom never reached");
    if ((th.stack_dwords - i) * 4 > HighWater) HighWater = (th.stack_dwords - i) * 4;
}

/* Pumps until the worker is parked inside the adapter, or ms have passed. */
static int untilParked(u32 ms)
{
    while (ms--) {
        fake_run_ms(1);
        if (rdcv_worker_state() == RDCV_W_PARKED && InTbt) return 1;
    }
    return 0;
}

static int untilEnded(RDCU_U32 kind, RDCU_STATUS *s, u32 ms)
{
    while (ms--) {
        if (!InTbt && RdcuTbtEnded(T, kind, s, NULL)) return 1;
        if (rdcv_worker_state() == RDCV_W_PARKED && InTbt) Parked++;
        fake_run_ms(1);
    }
    return 0;
}

static void finish(RDCU_STATUS want)
{
    RDCU_STATUS s = -99;
    u32 i;

    CHECK(untilEnded(RDCU_TBT_ASK_STOP, &s, 5000) && s == want, "the stop ended");
    for (i = 0; i < 100 && (InTbt || T->AskWord != 0); i++) fake_run_ms(1);
    fake_run_ms(30);
    (void)RdcuTbtEnded(T, RDCU_TBT_ASK_START, &s, NULL);
    (void)RdcuTbtEnded(T, RDCU_TBT_ASK_SUSPEND, &s, NULL);
    (void)RdcuTbtEnded(T, RDCU_TBT_ASK_RESUME, &s, NULL);
    CHECK(!InTbt && RdcuTbtDestroy(T) == RDCU_OK, "destroyed");
    T = NULL;
    CHECK(DrainedInPark == 0, "no action drained while parked");
    CHECK(rdcv_stats.breaches == 0, "no wait served off the work stack");
    measure();
}

/* The start's firmware-ready poll, parked; a controller's deferred entry
   run meanwhile; nothing of the adapter entered. */
static void test_start(void)
{
    RDCU_STATUS s = -99;
    RDCU_TBT_ACTION a;
    u32 d, r;

    start(1);
    putCfg(TBT_ICL_VS_CAP_16, 0x1234);
    CHECK(RdcuTbtAsk(T, RDCU_TBT_ASK_START, &St) == RDCU_OK && Regs == 0 && Wakes == 1, "asked");
    CHECK(untilParked(100), "the start's wait parked");
    CHECK(DeferredInTbt != 0, "an inline wait's polls ran the controller's deferred entry");
    r = T->Counters.Reentries;
    CHECK(!RdcuTbtEnded(T, RDCU_TBT_ASK_START, &s, NULL) && !RdcuTbtNextAction(T, &a) &&
          RdcuTbtDestroy(T) == RDCU_E_BUSY, "parked: every entry refused");
    {
        /* The view (record 0064, section 3.3): refused while the pass is
           parked, nothing written. */
        unsigned char vb[400];
        RDCU_SIZE vn = 7;
        u32 i;
        int same = 1;

        for (i = 0; i < sizeof(vb); i++)
            vb[i] = 0x5A;
        CHECK(RdcuTbtView(T, vb, sizeof(vb), &vn) == RDCU_E_BUSY && vn == 0, "parked: the view refused");
        for (i = 0; i < sizeof(vb); i++)
            if (vb[i] != 0x5A)
                same = 0;
        CHECK(same, "nothing of the view written");
    }
    CHECK(T->Counters.Reentries == r + 4, "as a reentry");
    d = Deferreds;
    fake_run_ms(100);
    CHECK(Deferreds > d && rdcv_worker_state() == RDCV_W_PARKED, "the deferred entry keeps running while parked");
    Pci[TBT_ICL_VS_CAP_9 + 3] = 0x80;
    CHECK(untilEnded(RDCU_TBT_ASK_START, &s, 5000) && s == RDCU_OK, "ended in a later pump");
    CHECK(T->Phase == TBT_PH_RUN && PassDone == 1, "running");
    CHECK(RdcuTbtAsk(T, RDCU_TBT_ASK_STOP, NULL) == RDCU_OK, "stop");
    finish(RDCU_OK);
    CHECK(Kept == 0 && Freed == 1, "the block freed");
}

/* A poll pass, a suspend, a resume and the stop, each parked. */
static void test_passes(void)
{
    RDCU_STATUS s = -99;
    u32 polls, budget;

    start(0);
    (void)RdcuTbtAsk(T, RDCU_TBT_ASK_START, &St);
    CHECK(untilEnded(RDCU_TBT_ASK_START, &s, 5000) && s == RDCU_OK, "started");
    fake_run_ms(300);
    fabPlug(&F, 1, Dev);
    CHECK(untilParked(1000), "a poll pass parked, a router connecting");
    polls = T->Counters.Polls;
    CHECK(RdcuTbtAsk(T, RDCU_TBT_ASK_SUSPEND, NULL) == RDCU_OK, "a suspend asked while it is parked");
    CHECK(T->AskWord == RDCU_TBT_ASK_SUSPEND && !T->Cm.U4.Suspended, "not begun inside the parked pass");
    fake_run_ms(1);
    if (InTbt) CHECK(T->AskWord == RDCU_TBT_ASK_SUSPEND, "nor at the resumption of the pass");
    CHECK(untilEnded(RDCU_TBT_ASK_SUSPEND, &s, 5000) && s == RDCU_OK, "carried out after it");
    CHECK(T->Counters.Polls == polls && ActUp == 1, "the pass ended first, its action drained, no other poll between");
    CHECK(T->Cm.U4.Suspended && !T->Ring.Running, "suspended");
    Parked = 0;
    (void)RdcuTbtAsk(T, RDCU_TBT_ASK_RESUME, NULL);
    CHECK(untilEnded(RDCU_TBT_ASK_RESUME, &s, 30000) && s == RDCU_OK, "resumed");
    fake_run_ms(600);
    CHECK(T->Ring.Running && fabPcieUp(&F, 1), "running again, the tunnel up");
    budget = budget_fine;
    budget_fine = 0;                    /* spent at once: the settle parks */
    (void)RdcuTbtAsk(T, RDCU_TBT_ASK_SUSPEND, NULL);
    CHECK(untilParked(100) && T->Phase == TBT_PH_RUN, "a suspend of a tunnel parked in its settle");
    CHECK(!RdcuTbtEnded(T, RDCU_TBT_ASK_SUSPEND, &s, NULL), "not ended");
    CHECK(untilEnded(RDCU_TBT_ASK_SUSPEND, &s, 5000) && s == RDCU_OK, "ended in a later pump");
    budget_fine = budget;
    fabPowerCycle(&F);
    Parked = 0;
    (void)RdcuTbtAsk(T, RDCU_TBT_ASK_RESUME, NULL);
    CHECK(untilEnded(RDCU_TBT_ASK_RESUME, &s, 60000), "a resume that rebuilds it");
    CHECK(Parked != 0, "parked on the way");
    fake_run_ms(600);
    CHECK(fabPcieUp(&F, 1), "rebuilt");
    F.Host.Stall(&F, 0);
    fabUnplug(&F, 1);
    fake_run_ms(600);
    CHECK(ActDown == 1, "a removal drained");
    CHECK(RdcuTbtAsk(T, RDCU_TBT_ASK_STOP, NULL) == RDCU_OK, "stop");
    finish(RDCU_OK);
    CHECK(Kept == 0 && Freed == 1, "the block freed");
}

/* The stop's settle parked: the budget spent before it by a slow model. */
static void test_stop(void)
{
    RDCU_STATUS s = -99;

    start(0);
    (void)RdcuTbtAsk(T, RDCU_TBT_ASK_START, &St);
    CHECK(untilEnded(RDCU_TBT_ASK_START, &s, 5000) && s == RDCU_OK, "started");
    fake_run_ms(300);
    th.budget_ms = 0;
    budget_fine = 0;
    (void)RdcuTbtAsk(T, RDCU_TBT_ASK_STOP, NULL);
    CHECK(untilParked(100) && T->Phase != TBT_PH_STOPPED, "the settle parked");
    CHECK(!T->Ring.Running && T->Ring.DmaMayRun, "the rings not yet proven stopped");
    CHECK(RdcuTbtAsk(T, RDCU_TBT_ASK_SUSPEND, NULL) == RDCU_E_CANCELLED, "nothing asked over it");
    T->AskWord = RDCU_TBT_ASK_SUSPEND;  /* one that read the stop's word before it was set */
    finish(RDCU_OK);
    CHECK(Kept == 0 && Freed == 1 && PassDone >= 2, "proven, the block freed; the late suspend told");

    /* a stop asked while a poll pass is parked: the next pass */
    start(0);
    (void)RdcuTbtAsk(T, RDCU_TBT_ASK_START, &St);
    CHECK(untilEnded(RDCU_TBT_ASK_START, &s, 5000) && s == RDCU_OK, "started");
    fake_run_ms(300);
    fabPlug(&F, 1, Dev);
    CHECK(untilParked(1000), "a poll pass parked");
    (void)RdcuTbtAsk(T, RDCU_TBT_ASK_STOP, NULL);
    CHECK(T->Phase == TBT_PH_RUN, "not begun inside it");
    finish(RDCU_OK);
    CHECK(fabPcieUp(&F, 1), "the pass ran to its end first");
}

/* The removal while a pass is parked. */
static void test_gone(void)
{
    RDCU_STATUS s = -99;
    u32 r;

    start(0);
    (void)RdcuTbtAsk(T, RDCU_TBT_ASK_START, &St);
    CHECK(untilEnded(RDCU_TBT_ASK_START, &s, 5000) && s == RDCU_OK, "started");
    fake_run_ms(300);
    fabPlug(&F, 1, Dev);
    CHECK(untilParked(1000), "a poll pass parked");
    r = Regs;
    RdcuSvcWaitCancel(Handle, RDCU_CANCEL_GONE);
    fake_run_ms(50);
    CHECK(!InTbt && Regs == r, "the pass unwound, nothing more touched");
    CHECK(ActResync == 1, "told once");
    (void)RdcuTbtAsk(T, RDCU_TBT_ASK_STOP, NULL);
    finish(RDCU_E_KEPT);
    CHECK(Regs == r && Kept == 1 && Freed == 0, "the stop writes nothing, the block kept");
}

int main(void)
{
    test_start();
    test_passes();
    test_stop();
    test_gone();
    printf("the work stack's high-water mark: %lu of %lu bytes\n", (unsigned long)HighWater,
           (unsigned long)Needs.WorkStackBytes);
    printf("test_tbt_park: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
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
