/*
 * test_tbt_adapt.c - the connection manager's adapter, src/usb4/rdcutbt.c,
 * on the fake host of the host contract (fakehost.c), over xHCI98's fake
 * fabric (u4_fakefab.c) and its fake host interface with a firmware
 * connection manager (tbt_fake.h); design record 0051, section 8.
 *
 * - Each field of TBT_HOST and TBT_CFG reaching its service; the
 *   microsecond clock across the low word's wrap, a long gap, another
 *   processor and FineRate 0.
 * - The contexts: an entry called outside work, or from inside a service the
 *   adapter called, refused.
 * - The lifecycle asked and carried out as passes of RdcuTbtWork.
 * - The asks under controlled interleaving: the fake host's exchange calls a
 *   hook, which makes the other party's call at that point.
 * - The teardown's four steps, the window a held ask leaves among them.
 * - Cancellation in each column of section 5.4's table.
 * - The host interface lost and recovered, and contained for good.
 * - The fake fabric and the fake firmware through the adapter: a tunnel's
 *   actions, the queue's overflow.
 * - The stall runs of RDCU_TBT_NEEDS, measured and printed.
 * - The view, RdcuTbtView (design record 0064, section 3): each node kind's
 *   fields known or not on the fake fabric and the firmware model, a
 *   kid and a link, the truncation, the refusals; the PCI Express tunnel
 *   setting (its section 5).
 *
 * The work stack and the parking are test_tbt_park.c's.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fakehost.h"
#include "../../src/usb4/rdcutbt.c"
#include "u4_fakefab.h"
#define TBT_FAKE_DIRECT_IO
#include "tbt_fake.h"

static int Fails;
static int Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

static struct RdcuHost H;
static FAB F;
static RDCU_TBT *T;
static RDCU_SETTING Set[RDCU_TBT_SET_COUNT];
static RDCU_TBT_START St;
static RDCU_TBT_NEEDS Needs;
static RDCU_TBT_CARRY Carried;              /* what the last instance stopped by finish() left */
static FAB F2;                      /* a second interface's fabric (test_two) */
static RDCU_U8 Bar2[64];
static int UseTwo;
static RDCU_U8 Bar[64];             /* its address alone is used: the model answers */

static int UseFw;                   /* the model is tbt_fake.h's */
static unsigned long Reads, Writes; /* registers through the adapter */
static unsigned long StallSum;      /* what RdcuSvcStall was asked, added up */
static unsigned long Run, RunMax;   /* stalls since the last sleep, the most */
static int InWork;
static int StuckCtl;                /* ring controls that do not disable */
static unsigned long DisabledAt, SettleAsked;
static int SettleOpen, CtlReadBack;

/* ---- The host's own rules ------------------------------------------ */

static int AsksInProgress;
static int Quiesced;
static int RefusedByHost;
static int HostFaults;              /* what the fake host fails the test for */

#define WANT_WORK() \
    if (FhContext() != FH_CTX_WORK) { RefusedByHost++; return 0; }

static RDCU_U32 NotBefore;

static int tWork(void)
{
    int r;
    WANT_WORK();
    InWork = 1;
    r = (int)RdcuTbtWork(T, &NotBefore);
    InWork = 0;
    return r;
}

static RDCU_STATUS tAsk(RDCU_U32 kind)
{
    RDCU_STATUS s;
    if (Quiesced || (FhContext() != FH_CTX_WORK && FhContext() != FH_CTX_DEFERRED)) {
        RefusedByHost++;
        return RDCU_E_REFUSED;
    }
    AsksInProgress++;
    s = RdcuTbtAsk(T, kind, kind == RDCU_TBT_ASK_START ? &St : (RDCU_TBT_START *)RDCU_NULL);
    AsksInProgress--;
    return s;
}

static int tEnded(RDCU_U32 kind, RDCU_STATUS *s, RDCU_TBT_STARTED *started)
{
    WANT_WORK();
    return RdcuTbtEnded(T, kind, s, started) != RDCU_FALSE;
}

static int tNext(RDCU_TBT_ACTION *a)
{
    WANT_WORK();
    return RdcuTbtNextAction(T, a) != RDCU_FALSE;
}

static int tDestroy(void)
{
    WANT_WORK();
    if (AsksInProgress != 0) {
        HostFaults++;               /* an accepted ask would be left untold */
    }
    if (RdcuTbtDestroy(T) != RDCU_OK) {
        return 0;
    }
    T = RDCU_NULL;
    return 1;
}

/* ---- The models' registers and time --------------------------------- */

static RDCU_U32 regRead(volatile void *base, RDCU_U32 off, int width)
{
    RDCU_U32 v;
    if (UseTwo && base == (volatile void *)Bar2)
        return F2.Host.Read32(&F2, off);
    if (base != (volatile void *)Bar || width != 4)
        HostFaults++;
    Reads++;
    v = UseFw ? fakeRead32(NULL, off) : F.Host.Read32(&F, off);
    if (StuckCtl && (off == 0x19800 || off == 0x29800))
        v |= 0x80000000UL;
    if (SettleOpen && off == 0x19800) {
        SettleOpen = 0;
        CtlReadBack = 1;
        SettleAsked = StallSum - DisabledAt;
    }
    return v;
}

static void regWrite(volatile void *base, RDCU_U32 off, int width, RDCU_U32 v)
{
    if (UseTwo && base == (volatile void *)Bar2) {
        F2.Host.Write32(&F2, off, v);
        return;
    }
    if (base != (volatile void *)Bar || width != 4)
        HostFaults++;
    Writes++;
    if (off == 0x29800 && v == 0) {
        SettleOpen = 1;
        CtlReadBack = 0;
        DisabledAt = StallSum;
    }
    if (UseFw)
        fakeWrite32(NULL, off, v);
    else
        F.Host.Write32(&F, off, v);
}

static void onStall(RDCU_U32 us, void *c)
{
    (void)c;
    StallSum += us;
    if (InWork) {
        Run += us;
        if (Run > RunMax)
            RunMax = Run;
    }
    if (UseFw)
        fakeStall(NULL, us);
    else
        F.Host.Stall(&F, us);
    if (UseTwo)
        F2.Host.Stall(&F2, us);
}

static void (*SleepDo)(void);
static int SleepDoAt;               /* at this millisecond of sleep from now; 0 none */
static unsigned long SleptMs;

static void onSleepMs(RDCU_HOST *h, void *c)
{
    (void)h;
    (void)c;
    Run = 0;
    SleptMs++;
    if (UseFw)
        fakeSleep(NULL, 1);
    else
        F.Host.Sleep(&F, 1);
    if (UseTwo)
        F2.Host.Sleep(&F2, 1);
    if (SleepDoAt > 0 && --SleepDoAt == 0)
        SleepDo();
}

static void passMs(unsigned long ms)
{
    while (ms--)
        RdcuSvcStall(1000);
}

static void putCfg(unsigned off, RDCU_U32 v)
{
    H.Pci[off] = (RDCU_U8)v;
    H.Pci[off + 1] = (RDCU_U8)(v >> 8);
    H.Pci[off + 2] = (RDCU_U8)(v >> 16);
    H.Pci[off + 3] = (RDCU_U8)(v >> 24);
}

static RDCU_U32 getCfg(unsigned off)
{
    return (RDCU_U32)H.Pci[off] | ((RDCU_U32)H.Pci[off + 1] << 8) |
           ((RDCU_U32)H.Pci[off + 2] << 16) | ((RDCU_U32)H.Pci[off + 3] << 24);
}

static void cfgPresent(void)
{
    putCfg(0x00, (St.Id.Device << 16) | St.Id.Vendor);
    putCfg(0x04, 0x00100002UL);
    putCfg(0x08, St.Id.Class << 8);
    putCfg(0x10, 0xE0000000UL);
    putCfg(0x2C, 0x00001022UL);
}

static void base(RDCU_U32 vendor, RDCU_U32 device, RDCU_U32 cls)
{
    RDCU_U32 i;

    FhReset();
    FhHostInit(&H);
    FhRegRead = regRead;
    FhRegWrite = regWrite;
    FhStallHook = onStall;
    H.WaitHook = onSleepMs;
    FhSetContext(FH_CTX_WORK);
    memset(&St, 0, sizeof(St));
    St.Version = RDCU_CONTRACT_VERSION;
    St.Size = sizeof(St);
    St.Id.Vendor = vendor;
    St.Id.Device = device;
    St.Id.Class = cls;
    St.Subsystem = 0x00001022UL;
    St.Bar0.Base = (volatile void *)Bar;
    St.Bar0.Length = 0x40000;
    St.Bar0.Kind = RDCU_WINDOW_MEMORY;
    for (i = 0; i < RDCU_TBT_SET_COUNT; i++) {
        Set[i].Id = i;
        Set[i].Value = 1;
        Set[i].State = RDCU_SET_FOUND;
    }
    Set[RDCU_TBT_SET_POLL_IDLE_MS].Value = 200;
    Set[RDCU_TBT_SET_CMD_TIMEOUT_MS].Value = 5000;
    Set[RDCU_TBT_SET_APPROVE_TIMEOUT_MS].Value = 10000;
    Set[RDCU_TBT_SET_PREOS_CLEANUP].Value = 0;
    Set[RDCU_TBT_SET_ASM_PCIE7].Value = 0;
    St.Settings = Set;
    St.SettingCount = RDCU_TBT_SET_COUNT;
    St.SettingsVersion = RDCU_TBT_SET_TABLE_VERSION;
    St.ClockResolutionMs = 1;
    St.FineRate = 1194;
    FhFineRate = 1193;
    cfgPresent();
    Reads = Writes = StallSum = Run = RunMax = SleptMs = 0;
    AsksInProgress = Quiesced = RefusedByHost = InWork = 0;
    StuckCtl = SettleOpen = CtlReadBack = SleepDoAt = 0;
    T = RDCU_NULL;
}

static void create(void)
{
    CHECK(RdcuTbtCreate(&H, &T, &Needs) == RDCU_OK && T != RDCU_NULL, "created");
}

/* A software host on the fake fabric; plugged: a USB4 device on port 1. */
static int Dev;
static void setSw(int plugged)
{
    UseFw = 0;
    base(0x1022, 0x1668, 0x0C0340);
    fabInit(&F);
    fabHostMinimal(&F);
    Dev = fabDevice(&F, FAB_DEV_USB4);
    if (plugged)
        fabPlug(&F, 1, Dev);
    FhDmaGive(fabMem(&F), FAB_PHYS, FAB_MEM_BYTES);
    create();
}

/* An integrated host: the same fabric behind the platform's power-up. */
static void setIcl(void)
{
    setSw(0);
    St.Id.Vendor = 0x8086;
    St.Id.Device = 0xA833;
    cfgPresent();
    putCfg(TBT_ICL_VS_CAP_9, 0);
    putCfg(TBT_ICL_VS_CAP_16, 0x1234);
    putCfg(TBT_ICL_VS_CAP_22, 0);
}

static RDCU_STATUS doAsk(RDCU_U32 kind)
{
    RDCU_STATUS s;
    int i;

    s = tAsk(kind);
    if (s != RDCU_OK)
        return s;
    for (i = 0; i < 4; i++) {
        (void)tWork();
        if (tEnded(kind, &s, RDCU_NULL))
            return s;
    }
    return -99;
}

static RDCU_TBT_STARTED Started;
static RDCU_STATUS doStart(void)
{
    RDCU_STATUS s = -99;

    if (tAsk(RDCU_TBT_ASK_START) != RDCU_OK)
        return -98;
    if (tWork() != RDCU_WORK_PASS_DONE)
        return -97;
    memset(&Started, 0xAA, sizeof(Started));
    (void)tEnded(RDCU_TBT_ASK_START, &s, &Started);
    return s;
}

static int Count[5];
static RDCU_TBT_ACTION LastOf[5];
static void drain(void)
{
    RDCU_TBT_ACTION a;

    while (tNext(&a)) {
        if (a.Kind < 5) {
            Count[a.Kind]++;
            LastOf[a.Kind] = a;
        }
    }
}

static void clearCounts(void)
{
    memset(Count, 0, sizeof(Count));
}

/* A host's loop for ms of virtual time. */
static void runFor(unsigned long ms)
{
    while (ms != 0) {
        (void)tWork();
        drain();
        passMs(ms < 10 ? ms : 10);
        ms -= ms < 10 ? ms : 10;
    }
}

/* The stop and the teardown as the contract has them. */
static void finish(RDCU_STATUS want)
{
    RDCU_STATUS s = -99;
    int i;

    (void)tAsk(RDCU_TBT_ASK_STOP);
    Quiesced = 1;
    for (i = 0; i < 4 && tWork() != RDCU_WORK_IDLE; i++)
        ;
    CHECK(i < 4, "idle after the stop");
    CHECK(tEnded(RDCU_TBT_ASK_STOP, &s, RDCU_NULL), "the stop's end read");
    CHECK(s == want, "the stop's status");
    (void)tEnded(RDCU_TBT_ASK_START, &s, RDCU_NULL);
    (void)tEnded(RDCU_TBT_ASK_SUSPEND, &s, RDCU_NULL);
    (void)tEnded(RDCU_TBT_ASK_RESUME, &s, RDCU_NULL);
    CHECK(RdcuTbtCarry(T, &Carried) == RDCU_OK, "what it hands on read");
    CHECK(tDestroy(), "destroyed");
    CHECK(FhMemLive == 0, "no memory left");
    CHECK(FhDmaLive == (want == RDCU_E_KEPT ? 1 : 0), "the block freed, or kept");
    CHECK(H.DmaKept == (want == RDCU_E_KEPT ? 1 : 0), "RdcuSvcDmaKeep where it is kept alone");
    CHECK(FhViolations() == 0, "no violation of the contract");
    CHECK(HostFaults == 0, "no fault of the host's rules");
}

/* ---- The fields ------------------------------------------------------ */

static void test_fields(void)
{
    unsigned long r, w, s;
    TBT_HOST *h;

    Case = "fields";
    setSw(0);
    CHECK(Reads == 0 && Writes == 0, "the creation touches no register");
    CHECK(Needs.WorkStackBytes >= 4096 && Needs.LongestRunUs != 0 && Needs.StoppingRunUs != 0,
          "the needs stated before any ask");
    CHECK(doStart() == RDCU_OK, "started");
    h = &T->Host;
    r = Reads;
    CHECK(h->Read32(h->Context, 0x0800C) == TBT_U4_RX_SIZE && Reads == r + 1, "Read32");
    CHECK(h->Read32(h->Context, 0x40000) == 0xFFFFFFFFUL && Reads == r + 1, "Read32 past the window");
    CHECK(h->Read32(h->Context, 0x3FFFD) == 0xFFFFFFFFUL && Reads == r + 1, "Read32 unaligned");
    w = Writes;
    h->Write32(h->Context, 0x38204, 0x55);
    CHECK(Writes == w + 1 && F.Imr[1] == 0x55, "Write32");
    h->Write32(h->Context, 0x40000, 0x55);
    CHECK(Writes == w + 1, "Write32 past the window");
    s = StallSum;
    h->Stall(h->Context, 20);
    CHECK(StallSum == s + 20, "Stall");
    s = SleptMs;
    h->Sleep(h->Context, 3);
    CHECK(SleptMs == s + 3, "Sleep reaches RdcuSvcSleep");
    CHECK(StallSum < 0xFFFFFFFFUL && h->NowMs(h->Context) == RdcuSvcClockMs(), "NowMs");
    CHECK(h->BootMs == NULL, "no boot clock in the Tier A contract");
    h->Log(h->Context, "a.label", 0x1234ABCDUL);
    CHECK(strcmp(FhLogLast, "cm: a.label 1234abcd") == 0, "Log: one line");
    FhLogDrop = RDCU_TRUE;
    h->Log(h->Context, "b", 1);
    FhLogDrop = RDCU_FALSE;
    CHECK(T->Counters.LogDropped == 1, "a dropped line counted");
    CHECK(!h->Cancelled(h->Context), "Cancelled: not");
    CHECK(T->Cfg.Read32(T->Cfg.Context, 0) == 0x16681022UL, "TBT_CFG.Read32");
    T->Cfg.Write32(T->Cfg.Context, 0x40, 0xA1B2C3D4UL);
    CHECK(getCfg(0x40) == 0xA1B2C3D4UL, "TBT_CFG.Write32");
    H.PciFail = RDCU_E_FAILED;
    CHECK(T->Cfg.Read32(T->Cfg.Context, 0) == 0xFFFFFFFFUL, "a failed read is all ones");
    r = T->CfgWriteFailures;
    T->Cfg.Write32(T->Cfg.Context, 0x40, 0);
    CHECK(T->CfgWriteFailures == r + 1, "a failed write counted");
    H.PciFail = 0;
    H.PciSize = 0x42;
    CHECK(T->Cfg.Read32(T->Cfg.Context, 0x40) == 0xFFFFFFFFUL, "a short read is a failure");
    H.PciSize = 256;
    CHECK((getCfg(0x04) & 4) != 0, "Bus Master set before the rings");
    CHECK((getCfg(0x04) & 0xFFFF0000UL) == 0x00100000UL, "the status half not written");
    finish(RDCU_OK);
    CHECK((getCfg(0x04) & 4) == 0, "Bus Master given back at the stop");
}

static void test_fine(void)
{
    TBT_HOST *h;
    ULONG a, b;

    Case = "fine clock";
    setSw(0);
    St.FineRate = 1000;             /* the fake's rate, exact */
    FhFineRate = 1000;
    CHECK(doStart() == RDCU_OK, "started");
    h = &T->Host;
    CHECK(h->ClockUs != NULL && h->TickUs == 1, "a count each microsecond");
    (void)h->ClockUs(h->Context);
    FhFineAdd += 0xFFFFFFFFUL - (RdcuSvcClockMs() * 1000UL + FhFineAdd) - 250UL;
    (void)h->ClockUs(h->Context);
    a = h->ClockUs(h->Context);
    RdcuSvcStall(700);              /* across the low word's wrap */
    b = h->ClockUs(h->Context);
    CHECK(b - a >= 699 && b - a <= 700, "the wrap carried");
    a = b;
    RdcuSvcStall(333);
    RdcuSvcStall(333);
    RdcuSvcStall(334);
    b = h->ClockUs(h->Context);
    CHECK(b - a >= 999 && b - a <= 1001, "parts of a millisecond carried");
    a = h->ClockUs(h->Context);
    FhFineCpu = 1;
    FhFineAdd += 5000000UL;
    b = h->ClockUs(h->Context);
    CHECK(b == a, "another processor's count: no time");
    RdcuSvcStall(100);
    b = h->ClockUs(h->Context);
    CHECK(b - a >= 99 && b - a <= 101, "and time again from there");
    FhFineCpu = 0;
    (void)h->ClockUs(h->Context);
    a = h->ClockUs(h->Context);
    FhFineAdd += 0xF0000000UL;      /* a long gap inside the low word */
    b = h->ClockUs(h->Context);
    CHECK(b - a <= 0xF0000000UL && b != a, "a long gap never fast");
    finish(RDCU_OK);

    Case = "fine clock rates";
    setSw(0);
    St.FineRate = 1194;             /* 1,193.182 rounded up */
    FhFineRate = 1193;
    CHECK(doStart() == RDCU_OK, "started");
    h = &T->Host;
    CHECK(h->TickUs == 1, "the tick rounded up");
    a = h->ClockUs(h->Context);
    passMs(1000);
    b = h->ClockUs(h->Context);
    CHECK(b - a <= 1000000UL && b - a > 990000UL, "a rate rounded up runs slow, not fast");
    finish(RDCU_OK);
    setSw(0);
    St.FineRate = 4500000UL;        /* above what the microseconds' product holds */
    FhFineRate = 4500000UL;
    CHECK(doStart() == RDCU_OK, "started at 4.5 counts a nanosecond");
    h = &T->Host;
    T->FineRest = 4499999UL;
    FhFineAdd = 0;
    a = h->ClockUs(h->Context);
    CHECK(a - T->FineUs <= 1000UL, "the part below a millisecond inside it");
    finish(RDCU_OK);
    setSw(0);
    St.FineRate = 0;
    St.ClockResolutionMs = 16;
    CHECK(doStart() == RDCU_OK, "started with no fine count");
    CHECK(T->Host.ClockUs == NULL && T->Host.TickUs == 16000UL, "tier A's stand-in, its tick stated");
    finish(RDCU_OK);
    setSw(0);
    St.FineRate = 0xFFFFFFFFUL;     /* the largest, and one over each step of the arithmetic */
    FhFineRate = 1000;
    CHECK(doStart() == RDCU_OK, "started at the largest rate");
    h = &T->Host;
    CHECK(h->TickUs == 1, "its tick");
    a = h->ClockUs(h->Context);
    T->FineRest = 0xFFFFFFFEUL;
    b = h->ClockUs(h->Context);
    CHECK(b - T->FineUs <= 1000UL, "the part below a millisecond inside it");
    FhFineAdd += 0xFFFFFFF0UL;
    b = h->ClockUs(h->Context);
    CHECK(b - a <= 2000UL, "never fast");
    finish(RDCU_OK);
    setSw(0);
    St.FineRate = 0xFFFFFC19UL;     /* rate + 999 is 0 in 32 bits */
    FhFineRate = 1000;
    CHECK(doStart() == RDCU_OK, "started where the ceiling would wrap");
    T->FineRest = 0xFFFFFC18UL;
    h = &T->Host;
    a = h->ClockUs(h->Context);
    CHECK(T->FineUs <= a && a - T->FineUs <= 1000UL, "no division by zero");
    finish(RDCU_OK);
    setSw(0);
    St.FineRate = 1;
    FhFineRate = 1;
    CHECK(doStart() == RDCU_OK, "started at a count a millisecond");
    CHECK(T->Host.TickUs == 1000UL, "its tick");
    a = T->Host.ClockUs(T);
    passMs(7);
    CHECK(T->Host.ClockUs(T) - a == 7000UL, "counted");
    finish(RDCU_OK);
    setSw(0);
    St.FineRate = 18;
    CHECK(doStart() == RDCU_OK, "started on a coarse count");
    CHECK(T->Host.TickUs == 56UL, "its period rounded up");
    finish(RDCU_OK);
}

/* ---- The contexts and reentry ---------------------------------------- */

static int ReenterOnce;
static RDCU_U32 ReWork;
static RDCU_STATUS ReDestroy;
static int ReEnded, ReNext;
static RDCU_STATUS ReView;
static void reenter(void)
{
    RDCU_TBT_ACTION a;
    RDCU_STATUS s;
    RDCU_U32 nb;

    ReWork = RdcuTbtWork(T, &nb);
    ReEnded = RdcuTbtEnded(T, RDCU_TBT_ASK_START, &s, RDCU_NULL) != RDCU_FALSE;
    ReNext = RdcuTbtNextAction(T, &a) != RDCU_FALSE;
    ReDestroy = RdcuTbtDestroy(T);
    {
        RDCU_U8 b[512];
        RDCU_SIZE n = 1;

        ReView = RdcuTbtView(T, b, sizeof(b), &n);
        if (n != 0)
            ReView = -99;
    }
    ReenterOnce = 1;
}

static void test_contexts(void)
{
    RDCU_STATUS s;
    RDCU_TBT_ACTION a;

    Case = "contexts";
    setIcl();
    FhSetContext(FH_CTX_DEFERRED);
    CHECK(!tWork() && !tEnded(RDCU_TBT_ASK_START, &s, RDCU_NULL) && !tNext(&a) && !tDestroy(),
          "refused outside work");
    CHECK(RefusedByHost == 4, "each refused");
    CHECK(tAsk(RDCU_TBT_ASK_START) == RDCU_OK, "an ask in deferred context");
    CHECK(Reads == 0 && Writes == 0, "an ask touches no register");
    CHECK(H.Wakes == 1, "an ask wakes the work entry");
    FhSetContext(FH_CTX_INTERRUPT);
    CHECK(tAsk(RDCU_TBT_ASK_STOP) == RDCU_E_REFUSED, "no ask at interrupt");
    FhSetContext(FH_CTX_WORK);
    ReenterOnce = 0;
    SleepDo = reenter;
    SleepDoAt = 2;
    CHECK(tWork() == RDCU_WORK_PASS_DONE, "the start's pass");
    CHECK(ReenterOnce, "an entry called from inside a service");
    CHECK(ReWork == RDCU_WORK_IDLE && !ReEnded && !ReNext && ReDestroy == RDCU_E_BUSY &&
          ReView == RDCU_E_BUSY, "each refused as a reentry, the view among them");
    CHECK(T->Counters.Reentries == 5, "each counted");
    CHECK(tEnded(RDCU_TBT_ASK_START, &s, RDCU_NULL), "the start ended once, after it");
    CHECK(s == RDCU_OK && T->Started.Kind == RDCU_TBT_KIND_NONE, "no firmware ready: nothing selected");
    Quiesced = 0;
    finish(RDCU_OK);
}

/* ---- The lifecycle --------------------------------------------------- */

static void test_lifecycle(void)
{
    RDCU_STATUS s;
    unsigned long r, w;

    Case = "lifecycle";
    setSw(1);
    CHECK(tWork() == RDCU_WORK_IDLE && Reads == 0, "nothing to do before a start");
    CHECK(tAsk(RDCU_TBT_ASK_SUSPEND) == RDCU_E_PARAM, "no suspend before a start");
    CHECK(tAsk(RDCU_TBT_ASK_RESUME) == RDCU_E_PARAM, "nor a resume");
    CHECK(tAsk(9) == RDCU_E_PARAM, "nor another kind");
    St.Version = (RDCU_CONTRACT_MAJOR << 16) | 6UL;
    CHECK(tAsk(RDCU_TBT_ASK_START) == RDCU_E_PARAM, "a version without this part");
    St.Version = RDCU_CONTRACT_VERSION;
    Set[3].Id = 4;
    CHECK(tAsk(RDCU_TBT_ASK_START) == RDCU_E_PARAM, "a setting out of place");
    Set[3].Id = 3;
    St.SettingCount--;
    CHECK(tAsk(RDCU_TBT_ASK_START) == RDCU_E_PARAM, "a setting short");
    St.SettingCount++;
    St.Bar0.Kind = RDCU_WINDOW_IO;
    CHECK(tAsk(RDCU_TBT_ASK_START) == RDCU_E_PARAM, "no memory window");
    St.Bar0.Kind = RDCU_WINDOW_MEMORY;
    CHECK(tAsk(RDCU_TBT_ASK_START) == RDCU_OK, "the start asked");
    memset(Set, 0xEE, sizeof(Set));     /* read during the ask only */
    St.Bar0.Base = RDCU_NULL;
    CHECK(!tEnded(RDCU_TBT_ASK_START, &s, RDCU_NULL) && Reads == 0, "not carried out by the ask");
    CHECK(tWork() == RDCU_WORK_PASS_DONE, "carried out by a pass");
    CHECK(!tEnded(RDCU_TBT_ASK_SUSPEND, &s, RDCU_NULL), "another kind's end is not it");
    CHECK(tEnded(RDCU_TBT_ASK_START, &s, &Started) && s == RDCU_OK, "ended");
    CHECK(Started.Kind == RDCU_TBT_KIND_SOFTWARE && Started.Ports == T->Cm.U4.PortCount && Started.Ports != 0,
          "the software connection manager");
    CHECK(!tEnded(RDCU_TBT_ASK_START, &s, RDCU_NULL), "an end is read once");
    CHECK(RdcuTbtDestroy(T) == RDCU_E_BUSY, "not destroyed before the stop");
    CHECK(T->U4Config.Approve && T->U4Config.Usb3Tunnel && T->U4Config.SleepEntry &&
          !T->U4Config.AsmPcie7Credits && T->U4Config.PreOsCleanup == 0, "the settings pushed");
    clearCounts();
    runFor(500);
    CHECK(Count[RDCU_TBT_ACT_UP] == 1 && fabPcieUp(&F, 1), "the device's tunnel up, its action drained");
    CHECK(LastOf[RDCU_TBT_ACT_UP].Port == 1 && LastOf[RDCU_TBT_ACT_UP].Generation != 0 &&
          LastOf[RDCU_TBT_ACT_UP].PcieDown == (RDCU_U32)fabPortPcie(&F, 1), "what the action names");
    CHECK(T->Counters.Polls >= 2 && T->Counters.Polls <= 4, "polled at the period");
    r = T->Counters.Polls;
    (void)tWork();
    CHECK((LONG)(NotBefore - RdcuSvcClockMs()) <= 200, "not_before inside the period");

    CHECK(tAsk(RDCU_TBT_ASK_RESUME) == RDCU_E_PARAM, "a resume of a started instance");
    CHECK(tAsk(RDCU_TBT_ASK_START) == RDCU_E_PARAM, "a second start");
    w = Writes;
    CHECK(tAsk(RDCU_TBT_ASK_SUSPEND) == RDCU_OK && Writes == w, "the suspend asked");
    CHECK(tWork() == RDCU_WORK_PASS_DONE && Writes > w, "carried out");
    CHECK(tEnded(RDCU_TBT_ASK_SUSPEND, &s, RDCU_NULL) && s == RDCU_OK, "ended");
    CHECK(!T->Ring.Running && !T->Ring.DmaMayRun, "the rings stopped");
    r = Reads;
    w = Writes;
    runFor(3000);
    CHECK(Reads == r && Writes == w, "suspended: not touched");
    CHECK(doAsk(RDCU_TBT_ASK_RESUME) == RDCU_OK, "resumed");
    clearCounts();
    runFor(600);
    CHECK(fabPcieUp(&F, 1) && T->Ring.Running, "running again");
    CHECK(Count[RDCU_TBT_ACT_DOWN] == 0, "the tunnel kept across the sleep");
    CHECK(T->Live.State == CM_LIVE_ACTIVE, "monitored again");

    CHECK(doAsk(RDCU_TBT_ASK_SUSPEND) == RDCU_OK, "suspended again");
    fabUnplug(&F, 1);
    fabPowerCycle(&F);
    CHECK(doAsk(RDCU_TBT_ASK_RESUME) == RDCU_OK, "resumed with the device gone");
    clearCounts();
    runFor(600);
    CHECK(Count[RDCU_TBT_ACT_DOWN] == 1, "its removal told");
    finish(RDCU_OK);

    Case = "stop before a start";
    setSw(0);
    finish(RDCU_OK);
    Case = "no ask";
    setSw(0);
    CHECK(tDestroy() && FhMemLive == 0, "destroyed before any ask");
    Case = "no memory";
    setSw(0);
    CHECK(tDestroy(), "destroyed");
    FhMemFailAt = 1;
    CHECK(RdcuTbtCreate(&H, &T, &Needs) == RDCU_E_NOMEM && T == RDCU_NULL, "refused");
    Case = "no ring block";
    setSw(0);
    FhDmaFailAt = 1;
    CHECK(doStart() == RDCU_E_NOMEM, "the start fails");
    CHECK(doAsk(RDCU_TBT_ASK_SUSPEND) == RDCU_OK && doAsk(RDCU_TBT_ASK_RESUME) == RDCU_E_FAILED,
          "a failed instance sleeps and stays failed");
    finish(RDCU_OK);
    Case = "off";
    setSw(0);
    Set[RDCU_TBT_SET_MODE].Value = 0;
    CHECK(doStart() == RDCU_OK && Started.Kind == RDCU_TBT_KIND_NONE &&
          Started.Inert == CM_INERT_MODE_OFF && Reads == 0, "nothing runs, nothing touched");
    runFor(2000);
    CHECK(Reads == 0 && Writes == 0, "nor polled");
    CHECK(doAsk(RDCU_TBT_ASK_SUSPEND) == RDCU_OK && doAsk(RDCU_TBT_ASK_RESUME) == RDCU_OK, "asleep and awake");
    finish(RDCU_OK);
    Case = "not a host interface";
    setSw(0);
    St.Id.Device = 0x9999;
    St.Id.Class = 0x0C0330;
    cfgPresent();
    CHECK(doStart() == RDCU_OK && Started.Kind == RDCU_TBT_KIND_NONE && Reads == 0, "no profile");
    finish(RDCU_OK);
    Case = "another function's ids";
    setSw(0);
    putCfg(0, 0x12345678UL);
    CHECK(doStart() == RDCU_E_IO && Reads == 0, "refused");
    finish(RDCU_OK);
    Case = "a host router that does not answer";
    setSw(0);
    F.Stopped = 1;
    CHECK(doStart() == RDCU_E_FAILED, "failed after activation");
    runFor(1000);
    finish(RDCU_OK);

    Case = "integrated";
    setIcl();
    H.Pci[TBT_ICL_VS_CAP_9 + 3] = 0x80;
    CHECK(doStart() == RDCU_OK && Started.Kind == RDCU_TBT_KIND_SOFTWARE, "the firmware ready");
    CHECK((getCfg(TBT_ICL_VS_CAP_22) & TBT_ICL_VS_CAP_22_FORCE_POWER) != 0 && T->Power.ForcePowerSetHere, "force power set");
    runFor(400);
    finish(RDCU_OK);
    CHECK((getCfg(TBT_ICL_VS_CAP_22) & TBT_ICL_VS_CAP_22_FORCE_POWER) == 0, "given back with every port empty");
    setIcl();
    H.Pci[TBT_ICL_VS_CAP_9 + 3] = 0x80;
    fabPlug(&F, 1, Dev);
    CHECK(doStart() == RDCU_OK, "started, a router connected");
    runFor(400);
    finish(RDCU_OK);
    CHECK((getCfg(TBT_ICL_VS_CAP_22) & TBT_ICL_VS_CAP_22_FORCE_POWER) != 0, "kept with a router connected");
}

/* ---- The asks interleaved --------------------------------------------- */

static int HookArm;                     /* 1 the suspend's publication, 2 a stop's, 3 the claim */
static void (*HookDo)(void);
static void onXchg(volatile RDCU_U32 *p, RDCU_U32 v, void *c)
{
    int at;
    (void)c;
    if (T == RDCU_NULL)
        return;
    at = p == &T->StopWord ? 2 : (p == &T->AskWord ? (v != 0 ? 1 : 3) : 0);
    if (HookArm != 0 && at == HookArm) {
        HookArm = 0;
        HookDo();
    }
}

static RDCU_STATUS AskedAs;
static int SuspendTried;
static void callStop(void)
{
    int c = FhContext();
    FhSetContext(FH_CTX_DEFERRED);
    (void)tAsk(RDCU_TBT_ASK_STOP);
    FhSetContext(c);
}
static void callSuspend(void)
{
    int c = FhContext();
    FhSetContext(FH_CTX_DEFERRED);
    AskedAs = tAsk(RDCU_TBT_ASK_SUSPEND);
    SuspendTried = 1;
    FhSetContext(c);
}

static void startRunning(void)
{
    setSw(0);
    CHECK(doStart() == RDCU_OK, "started");
    runFor(300);
    FhXchgHook = onXchg;
    HookArm = 0;
    SuspendTried = 0;
    AskedAs = -99;
}

/* Work until idle, both ends collected. */
static int SuspEnds, StopEnds, StopOrder;
static RDCU_STATUS SuspStatus, StopStatus;
static void settle(void)
{
    RDCU_STATUS s;
    int i, r;

    for (i = 0; i < 8; i++) {
        r = tWork();
        if (tEnded(RDCU_TBT_ASK_SUSPEND, &s, RDCU_NULL)) {
            SuspEnds++;
            SuspStatus = s;
        }
        if (tEnded(RDCU_TBT_ASK_STOP, &s, RDCU_NULL)) {
            StopEnds++;
            StopStatus = s;
            StopOrder = SuspEnds;
        }
        if (r == RDCU_WORK_IDLE)
            break;
    }
}

static void clearEnds(void)
{
    SuspEnds = StopEnds = 0;
    SuspStatus = StopStatus = -99;
    StopOrder = -1;
}

static void ended(void)
{
    FhXchgHook = (FH_XCHG_HOOK)0;
    Quiesced = 1;
    settle();
    CHECK(StopEnds == 1 && StopStatus == RDCU_OK, "the stop ended once");
    if (AskedAs == RDCU_OK)
        CHECK(SuspEnds == 1, "the suspend told once");
    else
        CHECK(SuspEnds == 0 && AskedAs == RDCU_E_CANCELLED, "or refused and nothing recorded");
    CHECK(tDestroy(), "destroyed, no ask left untold");
    CHECK(FhViolations() == 0 && HostFaults == 0, "no violation");
}

static unsigned long WritesAt;
static void test_asks(void)
{
    int ps, pt, k;

    Case = "stop between a suspend's read and its publication";
    startRunning();
    clearEnds();
    HookDo = callStop;
    HookArm = 1;
    callSuspend();
    CHECK(AskedAs == RDCU_OK && T->StopWord == 1 && T->AskWord == RDCU_TBT_ASK_SUSPEND, "both published");
    settle();
    CHECK(SuspStatus == RDCU_E_CANCELLED, "the suspend replaced");
    CHECK(T->Phase == TBT_PH_STOPPED && !T->Cm.U4.Suspended, "the stop run, the suspend not");
    ended();

    Case = "stop between the work entry's read and its claim";
    startRunning();
    clearEnds();
    callSuspend();
    HookDo = callStop;
    HookArm = 3;
    CHECK(tWork() == RDCU_WORK_PASS_DONE, "a pass");
    CHECK(T->Phase == TBT_PH_SUSPENDED, "the suspend begun and run to its end");
    settle();
    CHECK(SuspStatus == RDCU_OK && StopOrder == 1, "and the stop the next pass");
    ended();

    Case = "stop after the claim";
    startRunning();
    clearEnds();
    callSuspend();
    SleepDo = callStop;
    SleepDoAt = 1;                      /* the suspend's own settle */
    CHECK(tWork() == RDCU_WORK_PASS_DONE && T->StopWord == 1, "asked inside the pass");
    CHECK(T->Phase == TBT_PH_SUSPENDED, "the suspend run to its end");
    settle();
    CHECK(SuspStatus == RDCU_OK && StopOrder == 1, "and the stop the next pass");
    ended();

    Case = "stop before a suspend";
    startRunning();
    clearEnds();
    callStop();
    callSuspend();
    CHECK(AskedAs == RDCU_E_CANCELLED && T->AskWord == 0, "refused, nothing recorded");
    ended();

    Case = "a suspend published while the stop's pass waits";
    startRunning();
    clearEnds();
    callSuspend();                      /* published before the stop, then held until inside it */
    T->AskWord = 0;
    callStop();
    SleepDo = callSuspend;
    SleepDoAt = 1;
    CHECK(tWork() == RDCU_WORK_PASS_DONE && SuspendTried, "asked inside the stop's pass");
    CHECK(AskedAs == RDCU_E_CANCELLED, "it reads the stop and is refused");
    T->AskWord = RDCU_TBT_ASK_SUSPEND;  /* one that read the stop's word before it was set */
    AskedAs = RDCU_OK;
    settle();
    CHECK(SuspStatus == RDCU_E_CANCELLED, "one published there is told by the next call");
    T->AskWord = RDCU_TBT_ASK_SUSPEND;
    CHECK(RdcuTbtDestroy(T) == RDCU_E_BUSY, "not destroyed over one outstanding");
    SuspEnds = 0;
    settle();
    CHECK(SuspEnds == 1 && SuspStatus == RDCU_E_CANCELLED, "one after the stop's end is told by the last call");
    ended();

    Case = "two stops";
    startRunning();
    clearEnds();
    HookDo = callStop;
    HookArm = 2;
    callStop();
    callStop();
    AskedAs = RDCU_E_CANCELLED;
    ended();

    Case = "an ask over one not claimed";
    startRunning();
    clearEnds();
    callSuspend();
    callSuspend();
    CHECK(T->Counters.AskOverwritten == 1 && strncmp(FhLogLast, "cm: ask.overwritten", 19) == 0,
          "the host's fault counted and logged");
    callStop();
    ended();

    /* One suspend and one stop, each called before the first work call, at
       its claim's exchange, inside its pass, or after it; and each inside
       the other's exchange. */
    Case = "every interleaving";
    for (ps = 0; ps < 5; ps++) {
        for (pt = 0; pt < 5; pt++) {
            startRunning();
            clearEnds();
            passMs(250);                /* a poll is due */
            if (ps == 0 && pt == 4) {
                HookDo = callStop;      /* the stop inside the suspend's exchange */
                HookArm = 1;
                callSuspend();
            } else if (ps == 4 && pt == 0) {
                HookDo = callSuspend;   /* the suspend inside the stop's */
                HookArm = 2;
                callStop();
            } else {
                for (k = 0; k < 4; k++) {
                    if (k == 1 && (ps == 1 || pt == 1)) {
                        HookDo = ps == 1 ? callSuspend : callStop;
                        HookArm = 3;
                        if (ps == 1 && pt == 1)
                            callStop();
                        (void)tWork();
                    } else if (k == 2 && (ps == 2 || pt == 2)) {
                        SleepDo = ps == 2 ? callSuspend : callStop;
                        SleepDoAt = 1;
                        (void)tWork();
                        if (SleepDoAt != 0) {
                            SleepDoAt = 0;
                            SleepDo();  /* the pass did not wait: at its end */
                        }
                        if (ps == 2 && pt == 2)
                            callStop();
                    } else {
                        if (ps == k && ps != 1 && ps != 2)
                            callSuspend();
                        if (pt == k && pt != 1 && pt != 2)
                            callStop();
                    }
                }
                if (ps == 4)
                    callSuspend();
                if (pt == 4)
                    callStop();
            }
            settle();
            if (T->Phase != TBT_PH_STOPPED)
                settle();
            CHECK(SuspendTried, "the suspend was called");
            ended();
        }
    }
    WritesAt = Writes;
}

/* ---- The teardown's window --------------------------------------------- */

static void stopRunsToItsEnd(void)
{
    RDCU_STATUS s;
    int c = FhContext();

    FhSetContext(FH_CTX_WORK);
    (void)tAsk(RDCU_TBT_ASK_STOP);
    CHECK(tWork() == RDCU_WORK_PASS_DONE && tEnded(RDCU_TBT_ASK_STOP, &s, RDCU_NULL), "the stop ended");
    CHECK(tWork() == RDCU_WORK_IDLE, "a last call, idle");
#if defined(MUT_NO_QUIESCE)
    /* The teardown made while the held suspend can still publish. */
    (void)tDestroy();
    T = (RDCU_TBT *)RdcuSvcMemAlloc(sizeof(struct RdcuTbt));
    T->HostHandle = &H;
#endif
    FhSetContext(c);
}

static void test_teardown(void)
{
    RDCU_STATUS s = -99;

    Case = "the teardown's window";
    startRunning();
    HookDo = stopRunsToItsEnd;
    HookArm = 1;
    callSuspend();                      /* read the stop's word as 0, then held */
    CHECK(AskedAs == RDCU_OK, "the held ask published after the last idle call");
    FhXchgHook = (FH_XCHG_HOOK)0;
    Quiesced = 1;                       /* (1): it has returned, and none can start */
    callSuspend();
    CHECK(AskedAs == RDCU_E_REFUSED, "a publisher that starts after it never reaches the ask");
    CHECK(RdcuTbtDestroy(T) == RDCU_E_BUSY, "not destroyed before the drain");
    CHECK(tWork() == RDCU_WORK_PASS_DONE, "(2): the drain ends it");
    CHECK(RdcuTbtDestroy(T) == RDCU_E_BUSY, "not destroyed before its end is read");
    CHECK(tWork() == RDCU_WORK_IDLE, "idle");
    CHECK(tEnded(RDCU_TBT_ASK_SUSPEND, &s, RDCU_NULL) && s == RDCU_E_CANCELLED, "(3): told");
    CHECK(tDestroy(), "(4): destroyed");
    CHECK(HostFaults == 0, "no ask in progress at the destruction");
    CHECK(FhMemLive == 0 && FhDmaLive == 0 && FhViolations() == 0, "nothing left");
}

/* ---- Cancellation -------------------------------------------------------- */

static void setGone(void)
{
    RdcuSvcWaitCancel(&H, RDCU_CANCEL_GONE);
    WritesAt = Writes + Reads;
}
static void setStopping(void)
{
    RdcuSvcWaitCancel(&H, RDCU_CANCEL_STOPPING);
}

static void test_cancel(void)
{
    unsigned long s, p;
    RDCU_STATUS st;

    Case = "gone during a start's wait";
    setIcl();
    SleepDo = setGone;
    SleepDoAt = 5;
    CHECK(doStart() == RDCU_E_GONE, "ended gone");
    CHECK(SleptMs < 20, "at once");
    CHECK(Reads + Writes == WritesAt && T->Host.Cancelled(T), "nothing more read or written");
    finish(RDCU_OK);

    Case = "gone before a start";
    setSw(0);
    RdcuSvcWaitCancel(&H, RDCU_CANCEL_GONE);
    CHECK(doStart() == RDCU_E_GONE && Reads == 0, "nothing touched");
    finish(RDCU_OK);

    Case = "gone while polling";
    setSw(1);
    CHECK(doStart() == RDCU_OK, "started");
    runFor(500);
    clearCounts();
    setGone();
    runFor(500);
    CHECK(Reads + Writes == WritesAt, "nothing read or written");
    CHECK(Count[RDCU_TBT_ACT_RESYNC] == 1 &&
          LastOf[RDCU_TBT_ACT_RESYNC].Flags == RDCU_TBT_ACTF_UNAVAILABLE, "one RESYNC, unavailable");
    CHECK(T->Live.Revoked, "the gate shut for good");
    T->Host.Write32(T, 0x38204, 1);
    T->Cfg.Write32(T, 0x40, 1);
    CHECK(T->Host.Read32(T, 0x0800C) == 0xFFFFFFFFUL && Reads + Writes == WritesAt && getCfg(0x40) == 0,
          "each access refused at the gate");
    CHECK(doAsk(RDCU_TBT_ASK_SUSPEND) == RDCU_E_GONE && doAsk(RDCU_TBT_ASK_RESUME) == RDCU_E_GONE, "asleep and awake, gone");
    s = getCfg(0x04);
    finish(RDCU_E_KEPT);
    CHECK(Reads + Writes == WritesAt && getCfg(0x04) == s, "the stop writes nothing and keeps the block");

    Case = "gone during a poll's wait";
    setSw(0);
    CHECK(doStart() == RDCU_OK, "started");
    runFor(300);
    fabPlug(&F, 1, Dev);
    SleepDo = setGone;
    SleepDoAt = 1;
    runFor(400);
    CHECK(H.Cancel == RDCU_CANCEL_GONE && Reads + Writes == WritesAt, "the pass ended, nothing more written");
    finish(RDCU_E_KEPT);

    Case = "gone during the stop";
    setSw(0);
    CHECK(doStart() == RDCU_OK, "started");
    runFor(300);
    SleepDo = setGone;
    SleepDoAt = 1;                      /* the settle */
    finish(RDCU_E_KEPT);
    CHECK(Reads + Writes == WritesAt, "nothing after it");

    Case = "stopping before the stop";
    setSw(0);
    St.ClockResolutionMs = 16;
    St.FineRate = 0;
    CHECK(doStart() == RDCU_OK, "started");
    runFor(300);
    FhClockStep = 16;
    p = T->Counters.Polls;
    passMs(300);
    setStopping();
    CHECK(!T->Host.Cancelled(T), "stopping is not Cancelled");
    s = StallSum;
    CHECK(tWork() == RDCU_WORK_PASS_DONE && T->Phase == TBT_PH_STOPPED, "the word makes the next pass the stop");
    CHECK(T->Counters.Polls == p, "no new poll pass");
    CHECK(CtlReadBack && SettleAsked >= TBT_RING_SETTLE_US, "the settle passes before the controls are read back");
    CHECK(T->Counters.MadeUpMs >= 1 && H.DmaKept == 0, "made up by stalls; the rings proven stopped");
    printf("stopping: the stop's pass stalled %lu us\n", StallSum - s);
    CHECK(StallSum - s <= Needs.StoppingRunUs, "inside what the needs state");
    CHECK(tEnded(RDCU_TBT_ASK_STOP, &st, RDCU_NULL) && st == RDCU_OK, "the stop's end, not asked");
    CHECK(tAsk(RDCU_TBT_ASK_SUSPEND) == RDCU_E_CANCELLED, "nothing asked after it");
    CHECK(tAsk(RDCU_TBT_ASK_STOP) == RDCU_OK && tWork() == RDCU_WORK_IDLE, "a stop asked after it: nothing more");
    CHECK(tDestroy() && FhDmaLive == 0 && FhMemLive == 0 && FhViolations() == 0, "the block freed");

    Case = "stopping during the stop";
    setSw(1);
    CHECK(doStart() == RDCU_OK, "started");
    runFor(500);
    SleepDo = setStopping;
    SleepDoAt = 1;
    finish(RDCU_OK);
    CHECK(CtlReadBack, "verified");

    Case = "stopping during a poll";
    setSw(0);
    CHECK(doStart() == RDCU_OK, "started");
    runFor(300);
    fabPlug(&F, 1, Dev);
    passMs(250);
    SleepDo = setStopping;
    SleepDoAt = 1;
    CHECK(tWork() == RDCU_WORK_IDLE && H.Cancel == RDCU_CANCEL_STOPPING, "set inside the pass");
    CHECK(fabPcieUp(&F, 1), "which ran to its end");
    p = T->Counters.Polls;
    passMs(250);
    CHECK(tWork() == RDCU_WORK_PASS_DONE && T->Counters.Polls == p, "then the stop, no new poll pass");
    CHECK(tEnded(RDCU_TBT_ASK_STOP, &st, RDCU_NULL) && st == RDCU_OK && tDestroy(), "ended");
    CHECK(FhViolations() == 0, "no violation");

    Case = "an ask under the stopping word";
    setSw(0);
    CHECK(doStart() == RDCU_OK, "started");
    CHECK(tAsk(RDCU_TBT_ASK_SUSPEND) == RDCU_OK, "asked");
    setStopping();
    CHECK(tWork() == RDCU_WORK_PASS_DONE && T->Phase == TBT_PH_STOPPED, "the stop");
    CHECK(tEnded(RDCU_TBT_ASK_SUSPEND, &st, RDCU_NULL) && st == RDCU_E_CANCELLED, "the suspend replaced");
    finish(RDCU_OK);

    Case = "a stopping sleep on a coarse clock";
    setSw(0);
    CHECK(doStart() == RDCU_OK, "started");
    FhClockStep = 16;
    FhSetClock(1615);
    RdcuSvcStall(999);                  /* one microsecond before the clock's tick */
    setStopping();
    s = StallSum;
    T->Host.Sleep(T, 1);
    CHECK(StallSum - s >= 1000, "the stalls' sum reaches what was asked though the clock moved 16 ms at once");
    CHECK(StallSum - s <= 1050, "and no more");
    finish(RDCU_OK);

    Case = "a sleep stopped partway";
    setSw(0);
    CHECK(doStart() == RDCU_OK, "started");
    SleepDo = setStopping;
    SleepDoAt = 5;
    s = StallSum;
    T->Host.Sleep(T, 10);
    CHECK(StallSum - s >= 10000, "the whole time stalled again");
    finish(RDCU_OK);

    Case = "a made-up sleep ended by gone";
    setSw(0);
    CHECK(doStart() == RDCU_OK, "started");
    setStopping();
    SleepDo = setGone;
    s = StallSum;
    T->Host.Sleep(T, 1);
    CHECK(StallSum - s == 1000, "made up");
    RdcuSvcWaitCancel(&H, RDCU_CANCEL_GONE);
    s = StallSum;
    T->Host.Sleep(T, 1000);
    CHECK(StallSum == s, "gone: at once");
    finish(RDCU_E_KEPT);
}

/* ---- A lost host interface ------------------------------------------------ */

static void lose(void)
{
    F.Gone = 1;
    putCfg(0x00, 0xFFFFFFFFUL);
    putCfg(0x04, 0xFFFFFFFFUL);
    putCfg(0x10, 0xFFFFFFFFUL);
}
static void back(void)
{
    F.Gone = 0;
    cfgPresent();
}

static void test_loss(void)
{
    unsigned long w;
    int i;

    Case = "lost and back, the tunnel kept";
    setSw(1);
    CHECK(doStart() == RDCU_OK, "started");
    runFor(500);
    clearCounts();
    lose();
    runFor(900);
    CHECK(T->Host.Cancelled(T) && H.Cancel == RDCU_CANCEL_NONE, "Cancelled without the cancel word");
    CHECK(T->Cm.U4.Contained, "contained");
    w = Writes;
    T->Host.Write32(T, 0x38204, 1);
    CHECK(Writes == w, "a write refused while it is lost");
    CHECK(Count[RDCU_TBT_ACT_RESYNC] == 1 && LastOf[RDCU_TBT_ACT_RESYNC].Flags == RDCU_TBT_ACTF_UNAVAILABLE, "one RESYNC");
    runFor(3000);
    CHECK(F.GoneWrites <= 8 && Count[RDCU_TBT_ACT_RESYNC] == 1, "nothing more");
    w = Writes;
    runFor(2000);
    CHECK(Writes == w, "nothing written while it is gone");
    back();
    runFor(2500);
    CHECK(T->Live.State == CM_LIVE_ACTIVE && !T->Cm.U4.Contained, "recovered in place");
    CHECK(T->Counters.Recovered == 1 && Count[RDCU_TBT_ACT_RESYNC] == 2 &&
          LastOf[RDCU_TBT_ACT_RESYNC].Flags == RDCU_TBT_ACTF_RECOVERED, "told with one RESYNC");
    CHECK(fabPcieUp(&F, 1) && Count[RDCU_TBT_ACT_DOWN] == 0, "the tunnel verified and kept");
    CHECK((getCfg(0x04) & 6) == 6, "decoding and Bus Master back");
    finish(RDCU_OK);

    Case = "configuration lost";
    setSw(1);
    CHECK(doStart() == RDCU_OK, "started");
    runFor(500);
    clearCounts();
    fabResetHost(&F);
    F.RxSizeReg = 0;
    F.TxCtrl = F.RxCtrl = 0;
    (void)tWork();
    for (i = 0; i < 400 && !T->Cm.U4.Contained; i++) {
        passMs(1);
        (void)tWork();
    }
    CHECK(T->Cm.U4.Contained, "contained on a size register that changed");
    while (Count[RDCU_TBT_ACT_RESYNC] < 1) {
        drain();
        if (++i > 1000)
            break;
    }
    for (i = 0; i < 400 && T->Cm.U4.Contained; i++) {
        passMs(10);
        (void)tWork();                  /* the host drains nothing yet */
    }
    CHECK(!T->Cm.U4.Contained, "recovered");
    CHECK(T->Barred != 0 && !fabPcieUp(&F, 1), "the drained tunnel's port barred");
    for (i = 0; i < 100; i++) {
        passMs(10);
        (void)tWork();
    }
    CHECK(!fabPcieUp(&F, 1), "not rebuilt while the host has not drained");
    drain();
    runFor(1000);
    CHECK(T->Barred == 0 && fabPcieUp(&F, 1), "rebuilt once it has");
    CHECK(Count[RDCU_TBT_ACT_UP] == 1, "and told");
    finish(RDCU_OK);

    Case = "a stop asked while lost";
    setSw(1);
    CHECK(doStart() == RDCU_OK, "started");
    runFor(500);
    lose();
    runFor(900);
    w = Writes;
    finish(RDCU_E_KEPT);
    CHECK(Writes == w, "nothing the gate refuses is written");

    Case = "asleep while lost";
    setSw(1);
    CHECK(doStart() == RDCU_OK, "started");
    runFor(500);
    lose();
    runFor(900);
    w = Writes;
    CHECK(doAsk(RDCU_TBT_ASK_SUSPEND) == RDCU_OK && Writes == w, "nothing written");
    back();
    CHECK(doAsk(RDCU_TBT_ASK_RESUME) == RDCU_E_FAILED, "not running yet");
    clearCounts();
    runFor(4000);
    CHECK(T->Live.State == CM_LIVE_ACTIVE && T->Phase == TBT_PH_RUN, "recovered by a later pass");
    finish(RDCU_OK);

    Case = "lost across a sleep";
    setSw(1);
    CHECK(doStart() == RDCU_OK, "started");
    runFor(500);
    CHECK(doAsk(RDCU_TBT_ASK_SUSPEND) == RDCU_OK, "asleep");
    F.Gone = 1;
    CHECK(doAsk(RDCU_TBT_ASK_RESUME) == RDCU_E_FAILED, "the resume fails");
    CHECK(T->Cm.U4.Contained || T->Phase == TBT_PH_FAILED, "contained, or failed");
    runFor(1000);
    F.Gone = 0;
    finish(T->Ring.DmaMayRun ? RDCU_E_KEPT : RDCU_OK);

    Case = "contained for good";
    setSw(1);
    CHECK(doStart() == RDCU_OK, "started");
    runFor(500);
    lose();
    runFor(900);
    StuckCtl = 1;
    back();
    runFor(3000);
    CHECK(T->Live.State == CM_LIVE_CONTAINED && T->Live.Sub == CM_LIVE_SUB_FINAL, "final");
    CHECK(H.Cancel == RDCU_CANCEL_GONE && T->Live.Revoked, "read as gone, the cancel word set");
    w = Writes + Reads;
    runFor(3000);
    CHECK(Writes + Reads == w, "never again");
    finish(RDCU_E_KEPT);
}

/* ---- What an instance hands the next ------------------------------------- */

static int carryNone(void)
{
    RDCU_U32 i;

    for (i = 0; i < RDCU_TBT_CARRY_WORDS; i++)
        if (Carried.Word[i] != 0)
            return 0;
    return 1;
}

/* The next instance on the same fabric. */
static void again(RDCU_U32 cleanup, const RDCU_TBT_CARRY *carry)
{
    Quiesced = 0;
    H.DmaKept = 0;
    cfgPresent();
    Set[RDCU_TBT_SET_PREOS_CLEANUP].Value = cleanup;
    St.Carry = carry;
    FhDmaGive(fabMem(&F), FAB_PHYS, FAB_MEM_BYTES);
    create();
}

/* Instance A at `cleanup` with a device's tunnel up, stopped. */
static void first(RDCU_U32 cleanup)
{
    setSw(1);
    Set[RDCU_TBT_SET_PREOS_CLEANUP].Value = cleanup;
    CHECK(doStart() == RDCU_OK, "A started");
    runFor(500);
    CHECK(fabPcieUp(&F, 1) && T->Cm.U4.Ports[0].Pcie.Up, "A's tunnel up");
    finish(RDCU_OK);
    CHECK(fabPcieUp(&F, 1), "left up by the stop");
}

static void test_carry(void)
{
    RDCU_STATUS s;
    RDCU_TBT_CARRY k;
    int i;

    Case = "carry: cleaned once";
    first(2);
    CHECK(!carryNone(), "A hands a record on");
    k = Carried;
    again(2, &k);
    CHECK(RdcuTbtCarry(T, &Carried) == RDCU_E_BUSY && carryNone(), "none before the stop");
    CHECK(tAsk(RDCU_TBT_ASK_START) == RDCU_OK, "B's start asked");
    memset(&k, 0xEE, sizeof(k));        /* read during the ask only */
    CHECK(tWork() == RDCU_WORK_PASS_DONE && tEnded(RDCU_TBT_ASK_START, &s, RDCU_NULL) && s == RDCU_OK, "B started");
    CHECK(T->Cm.U4.Counters.PortsCleaned == 0 && T->Cm.U4.PreOsCleaned, "B at 2 cleans nothing: already cleaned");
    CHECK(T->Cm.U4.Ports[0].State == TBT_U4_UP && T->Cm.U4.Ports[0].Pcie.Own, "A's tunnel its own again");
    clearCounts();
    runFor(500);
    CHECK(fabPcieUp(&F, 1) && Count[RDCU_TBT_ACT_DOWN] == 0, "and kept up");
    finish(RDCU_OK);
    CHECK(!carryNone(), "B hands it on");
    k = Carried;
    again(2, &k);
    CHECK(doStart() == RDCU_OK && T->Cm.U4.Counters.PortsCleaned == 0, "and C cleans nothing");
    finish(RDCU_OK);

    Case = "carry: none given";
    first(2);
    again(2, RDCU_NULL);
    CHECK(doStart() == RDCU_OK && T->Cm.U4.Counters.PortsCleaned == 1, "B at 2 cleans");
    finish(RDCU_OK);

    Case = "carry: ownership";
    first(0);
    k = Carried;
    again(0, &k);
    CHECK(doStart() == RDCU_OK && T->Cm.U4.Ports[0].Pcie.Preserved && T->Cm.U4.Ports[0].Pcie.Own, "adopted as its own");
    runFor(300);
    CHECK(doAsk(RDCU_TBT_ASK_SUSPEND) == RDCU_OK, "asleep");
    CHECK(T->Cm.U4.Obligations[0].Used && T->Cm.U4.Obligations[0].BuiltHere, "its own obligation");
    fabPowerCycle(&F);
    CHECK(doAsk(RDCU_TBT_ASK_RESUME) == RDCU_OK, "resumed");
    runFor(500);
    CHECK(fabPcieUp(&F, 1), "and rebuilt after the sleep");
    finish(RDCU_OK);
    first(0);
    again(0, RDCU_NULL);
    CHECK(doStart() == RDCU_OK && T->Cm.U4.Ports[0].Pcie.Preserved && !T->Cm.U4.Ports[0].Pcie.Own, "with none: found and kept, not its own");
    finish(RDCU_OK);

    Case = "carry: too old";
    first(0);
    k = Carried;
    passMs(119000);
    again(0, &k);
    CHECK(doStart() == RDCU_OK && T->Cm.U4.Ports[0].Pcie.Own, "inside two minutes: held");
    finish(RDCU_OK);
    first(0);
    k = Carried;
    passMs(120001);
    again(0, &k);
    CHECK(doStart() == RDCU_OK && !T->Cm.U4.Ports[0].Pcie.Own, "past two minutes: none");
    finish(RDCU_OK);

    Case = "carry: another function's";
    first(0);
    k = Carried;
    St.Subsystem = 0x00001234UL;
    again(0, &k);
    CHECK(doStart() == RDCU_OK && !T->Cm.U4.Ports[0].Pcie.Own, "another subsystem vendor: none");
    finish(RDCU_OK);
    first(0);
    k = Carried;
    St.Id.Device = 0x1669;
    again(0, &k);
    CHECK(doStart() == RDCU_OK && !T->Cm.U4.Ports[0].Pcie.Own, "another id: none");
    finish(RDCU_OK);
    first(0);
    memset(&k, 0x5A, sizeof(k));
    again(0, &k);
    CHECK(doStart() == RDCU_OK && !T->Cm.U4.Ports[0].Pcie.Own, "a block that is not one: none");
    finish(RDCU_OK);

    Case = "carry: a start replaced";
    first(0);
    k = Carried;
    again(0, &k);
    CHECK(tAsk(RDCU_TBT_ASK_START) == RDCU_OK, "asked");
    finish(RDCU_OK);
    CHECK(memcmp(&k, &Carried, sizeof(k)) == 0, "handed on unchanged");
    again(0, &k);
    F.Stopped = 1;                      /* the host router never reached */
    CHECK(doStart() == RDCU_E_FAILED, "B's start fails before the host router");
    finish(RDCU_OK);
    F.Stopped = 0;
    CHECK(memcmp(&k, &Carried, sizeof(k)) == 0, "handed on, no younger");
    k = Carried;
    again(0, &k);
    CHECK(doStart() == RDCU_OK && T->Cm.U4.Ports[0].Pcie.Own, "and C takes the tunnel back");
    finish(RDCU_OK);

    Case = "carry: every start that ends before the host router";
    first(2);
    k = Carried;
    again(2, &k);
    FhDmaFailAt = 1;
    CHECK(doStart() == RDCU_E_NOMEM, "no ring block");
    finish(RDCU_OK);
    CHECK(memcmp(&k, &Carried, sizeof(k)) == 0, "handed on");
    again(2, &k);
    putCfg(0, 0x12345678UL);
    CHECK(doStart() == RDCU_E_IO, "another function answers");
    finish(RDCU_OK);
    CHECK(memcmp(&k, &Carried, sizeof(k)) == 0, "handed on");
    again(2, &k);
    Set[RDCU_TBT_SET_MODE].Value = 0;
    CHECK(doStart() == RDCU_OK && Started.Kind == RDCU_TBT_KIND_NONE, "nothing selected");
    Set[RDCU_TBT_SET_MODE].Value = 1;
    finish(RDCU_OK);
    CHECK(memcmp(&k, &Carried, sizeof(k)) == 0, "handed on");
    again(2, &k);
    H.PciFail = RDCU_E_FAILED;
    CHECK(doStart() == RDCU_E_IO, "no configuration space");
    H.PciFail = 0;
    finish(RDCU_OK);
    CHECK(memcmp(&k, &Carried, sizeof(k)) == 0, "handed on");
    again(0, &k);
    FhDmaFailAt = 1;
    CHECK(doStart() == RDCU_E_NOMEM, "no ring block, the clean-up not set");
    finish(RDCU_OK);
    CHECK(((TBT_CARRY_IN *)&Carried)->Carry.Valid && !((TBT_CARRY_IN *)&Carried)->Carry.Cleaned,
          "handed on, the clean-up's mark not");
    again(2, &k);
    FhDmaFailAt = 1;
    CHECK(doStart() == RDCU_E_NOMEM, "no ring block again");
    passMs(120001);
    finish(RDCU_OK);
    CHECK(carryNone(), "past two minutes: none");
    first(2);
    k = Carried;
    again(2, &k);
    FhDmaFailAt = 1;
    CHECK(doStart() == RDCU_E_NOMEM, "no ring block, then gone");
    setGone();
    finish(RDCU_OK);
    CHECK(carryNone(), "gone: none");

    Case = "carry: another format";
    for (i = 0; i < 3; i++) {
        first(0);
        k = Carried;
        k.Word[i]++;
        again(0, &k);
        CHECK(doStart() == RDCU_OK && !T->Cm.U4.Ports[0].Pcie.Own, "mark, format or size: none");
        finish(RDCU_OK);
        k.Word[i]--;
        k.Word[i] ^= 0x100UL;
        again(0, &k);
        FhDmaFailAt = 1;
        CHECK(doStart() == RDCU_E_NOMEM, "a start that fails");
        finish(RDCU_OK);
        CHECK(carryNone(), "hands none of it on");
    }

    Case = "carry: none from an instance not healthy";
    first(0);
    k = Carried;
    again(0, &k);
    CHECK(doStart() == RDCU_OK && doAsk(RDCU_TBT_ASK_SUSPEND) == RDCU_OK, "suspended");
    finish(RDCU_OK);
    CHECK(carryNone(), "none");
    first(0);
    k = Carried;
    again(0, &k);
    CHECK(doStart() == RDCU_OK, "started");
    setGone();
    finish(RDCU_E_KEPT);
    CHECK(carryNone(), "none from one that is gone");
}

/* Two host interfaces at once, each with its own block. */
static struct RdcuHost H2;
static RDCU_TBT *Two[2];

static void bothRun(unsigned long ms)
{
    RDCU_TBT_ACTION a;
    RDCU_U32 nb;
    int i;

    for (; ms != 0; ms -= 10) {
        for (i = 0; i < 2; i++) {
            (void)RdcuTbtWork(Two[i], &nb);
            while (RdcuTbtNextAction(Two[i], &a))
                ;
        }
        passMs(10);
    }
}

static void bothStart(const RDCU_TBT_CARRY *c0, const RDCU_TBT_CARRY *c1)
{
    RDCU_TBT_START st;
    RDCU_STATUS s;
    int i;

    CHECK(RdcuTbtCreate(&H, &Two[0], &Needs) == RDCU_OK && RdcuTbtCreate(&H2, &Two[1], &Needs) == RDCU_OK, "both created");
    for (i = 0; i < 2; i++) {
        st = St;
        st.Id.Device = i ? 0x1669 : 0x1668;
        st.Bar0.Base = i ? (volatile void *)Bar2 : (volatile void *)Bar;
        st.Carry = i ? c1 : c0;
        CHECK(RdcuTbtAsk(Two[i], RDCU_TBT_ASK_START, &st) == RDCU_OK, "asked");
    }
    for (i = 0; i < 2; i++) {
        FhDmaGive(fabMem(i ? &F2 : &F), FAB_PHYS, FAB_MEM_BYTES);
        (void)RdcuTbtWork(Two[i], &NotBefore);
        CHECK(RdcuTbtEnded(Two[i], RDCU_TBT_ASK_START, &s, RDCU_NULL) && s == RDCU_OK, "started");
    }
}

static void bothStop(RDCU_TBT_CARRY *c0, RDCU_TBT_CARRY *c1)
{
    RDCU_STATUS s;
    int i;

    for (i = 0; i < 2; i++)
        (void)RdcuTbtAsk(Two[i], RDCU_TBT_ASK_STOP, RDCU_NULL);
    for (i = 1; i >= 0; i--) {
        (void)RdcuTbtWork(Two[i], &NotBefore);
        CHECK(RdcuTbtEnded(Two[i], RDCU_TBT_ASK_STOP, &s, RDCU_NULL) && s == RDCU_OK, "stopped");
    }
    for (i = 0; i < 2; i++) {
        CHECK(RdcuTbtCarry(Two[i], i ? c1 : c0) == RDCU_OK, "its record");
        CHECK(RdcuTbtDestroy(Two[i]) == RDCU_OK, "destroyed");
    }
}

static void test_two(void)
{
    RDCU_TBT_CARRY k0, k1;
    int d;

    Case = "two interfaces";
    setSw(1);
    CHECK(tDestroy(), "the one state of the other cases");
    FhHostInit(&H2);
    H2.WaitHook = onSleepMs;
    memcpy(H2.Pci, H.Pci, sizeof(H2.Pci));
    H2.Pci[2] = 0x69;
    fabInit(&F2);
    fabHostMinimal(&F2);
    d = fabDevice(&F2, FAB_DEV_USB4);
    fabPlug(&F2, 2, d);
    UseTwo = 1;
    Set[RDCU_TBT_SET_PREOS_CLEANUP].Value = 2;
    bothStart(RDCU_NULL, RDCU_NULL);
    bothRun(600);
    CHECK(fabPcieUp(&F, 1) && fabPcieUp(&F2, 2), "a tunnel on each, on different ports");
    bothStop(&k0, &k1);
    CHECK(k0.Word[0] == RDCU_TBT_CARRY_MARK && k1.Word[0] == RDCU_TBT_CARRY_MARK &&
          memcmp(&k0, &k1, sizeof(k0)) != 0, "a record of each");
    CHECK(((TBT_CARRY_IN *)&k0)->Carry.Port[0].Used && !((TBT_CARRY_IN *)&k0)->Carry.Port[1].Used &&
          !((TBT_CARRY_IN *)&k1)->Carry.Port[0].Used && ((TBT_CARRY_IN *)&k1)->Carry.Port[1].Used, "each its own tunnel's");
    bothStart(&k0, &k1);
    CHECK(Two[0]->Cm.U4.Ports[0].Pcie.Own && Two[1]->Cm.U4.Ports[1].Pcie.Own &&
          Two[0]->Cm.U4.Counters.PortsCleaned == 0 && Two[1]->Cm.U4.Counters.PortsCleaned == 0, "each takes back its own");
    bothRun(600);
    bothStop(&k0, &k1);
    bothStart(&k1, &k0);
    CHECK(Two[0]->Cm.U4.Counters.PortsCleaned == 1 && Two[1]->Cm.U4.Counters.PortsCleaned == 1,
          "exchanged: neither takes the other's");
    bothRun(600);
    bothStop(&k0, &k1);
    UseTwo = 0;
    CHECK(FhMemLive == 0 && FhDmaLive == 0 && FhViolations() == 0 && HostFaults == 0, "nothing left");
}

/* ---- The actions ------------------------------------------------------------ */

static void viewTbt3(void);

static void test_actions(void)
{
    int i;

    Case = "plug and unplug";
    setSw(0);
    CHECK(doStart() == RDCU_OK, "started");
    runFor(300);
    clearCounts();
    fabPlug(&F, 1, Dev);
    runFor(400);
    CHECK(Count[RDCU_TBT_ACT_UP] == 1 && fabPcieUp(&F, 1), "plugged: up");
    fabUnplug(&F, 1);
    runFor(400);
    CHECK(Count[RDCU_TBT_ACT_DOWN] == 1, "unplugged: down");
    CHECK(LastOf[RDCU_TBT_ACT_DOWN].Port == 1 &&
          LastOf[RDCU_TBT_ACT_DOWN].Generation == LastOf[RDCU_TBT_ACT_UP].Generation, "of the same connection");
    clearCounts();
    for (i = 0; i < 25; i++) {          /* past the queue's 32, nothing drained */
        fabPlug(&F, 1, Dev);
        passMs(250);
        (void)tWork();
        passMs(250);
        (void)tWork();
        fabUnplug(&F, 1);
        passMs(250);
        (void)tWork();
        passMs(250);
        (void)tWork();
    }
    drain();
    runFor(600);
    CHECK(Count[RDCU_TBT_ACT_RESYNC] == 1 && LastOf[RDCU_TBT_ACT_RESYNC].Flags == 0, "the overflow is one RESYNC");
    finish(RDCU_OK);

    Case = "a Thunderbolt 3 device";
    setSw(0);
    Dev = fabDevice(&F, FAB_DEV_TBT3_TR);
    CHECK(doStart() == RDCU_OK, "started");
    runFor(300);
    RunMax = 0;
    fabPlug(&F, 1, Dev);
    runFor(1000);
    CHECK(fabPcieUp(&F, 1), "its tunnel up");
    viewTbt3();
    printf("longest run: %lu us with a Thunderbolt 3 device's EEPROM\n", RunMax);
    CHECK(RunMax <= Needs.LongestRunUs, "inside what the needs state");
    finish(RDCU_OK);

    Case = "a dock, a resume and a removal, timed";
    setSw(1);
    RunMax = 0;
    CHECK(doStart() == RDCU_OK, "started");
    runFor(500);
    CHECK(doAsk(RDCU_TBT_ASK_SUSPEND) == RDCU_OK, "asleep");
    fabPowerCycle(&F);
    (void)doAsk(RDCU_TBT_ASK_RESUME);
    runFor(1000);
    fabUnplug(&F, 1);
    runFor(500);
    F.Stopped = 1;                      /* every request unanswered */
    fabPlug(&F, 2, Dev);
    runFor(500);
    F.Stopped = 0;
    runFor(500);
    printf("longest run: %lu us across a start, a resume, a removal and a silent router\n", RunMax);
    CHECK(RunMax <= Needs.LongestRunUs, "inside what the needs state");
    finish(RDCU_OK);
}

/* ---- The firmware connection manager ----------------------------------------- */

/* Alpine Ridge's, as much of it as a bind and one device need (the frames
   are test_tbt_icm.c's). */
static unsigned long FwReady;

static void fwTx(FAKE *fk, unsigned long pdf, const unsigned long *dw, unsigned long words)
{
    unsigned long r[64];

    (void)fk;
    if (pdf == TBT_PDF_READ) {
        r[0] = dw[0] | 0x80000000UL;
        r[1] = dw[1];
        r[2] = dw[2] | (3UL << 19);
        r[3] = 0x15C08086UL;
        fakeQueue(TBT_PDF_READ, r, 4, 100, 0);
        return;
    }
    if (pdf != TBT_PDF_ICM_CMD || words < 1)
        return;
    if ((dw[0] & 0xFF) == 0x03) {
        FwReady++;
        r[0] = 0x0100e203UL;
        r[1] = 0x28010b60UL;
        fakeQueue(TBT_PDF_ICM_RESP, r, 2, 6000, 0);
    }
}

static void test_firmware(void)
{
    Case = "firmware";
    UseFw = 1;
    base(0x8086, 0x15BF, 0x088000);
    fakeReset();
    g_fake.OnTx = fwTx;
    FwReady = 0;
    FhDmaGive(fakeMem(), FAKE_PHYS, FAKE_MEM_BYTES);
    create();
    CHECK(doStart() == RDCU_OK && Started.Kind == RDCU_TBT_KIND_FIRMWARE, "bound");
    CHECK(FwReady == 1 && T->Cm.Icm.Bound, "driver ready sent");
    CHECK(T->BlockBytes == TBT_RING_DMA_BYTES, "its own block");
    runFor(600);
    CHECK(T->Counters.Polls >= 2 && T->Live.State == CM_LIVE_ACTIVE, "polled and monitored");
    CHECK(doAsk(RDCU_TBT_ASK_SUSPEND) == RDCU_OK && !T->Cm.Icm.Bound, "asleep");
    CHECK(doAsk(RDCU_TBT_ASK_RESUME) == RDCU_OK && T->Cm.Icm.Bound && FwReady == 2, "awake");
    runFor(400);
    clearCounts();
    /* The configuration lost: everything leaves as unavailable, then the
       full recovery on the kept rings' buffer. */
    g_fake.RxSizeReg = 0;
    runFor(1900);
    CHECK(Count[RDCU_TBT_ACT_RESYNC] == 1 &&
          (LastOf[RDCU_TBT_ACT_RESYNC].Flags & RDCU_TBT_ACTF_UNAVAILABLE) != 0, "lost: one RESYNC, unavailable");
    CHECK(T->Live.State == CM_LIVE_ACTIVE && T->Counters.Recovered == 1 && FwReady == 3, "recovered in full");
    runFor(400);
    finish(RDCU_OK);
    CHECK(g_fake.MboxCount != 0, "the unload sent at the stop");

    Case = "firmware gone";
    base(0x8086, 0x15BF, 0x088000);
    fakeReset();
    g_fake.OnTx = fwTx;
    FhDmaGive(fakeMem(), FAKE_PHYS, FAKE_MEM_BYTES);
    create();
    CHECK(doStart() == RDCU_OK, "bound");
    clearCounts();
    setGone();
    runFor(400);
    CHECK(Reads + Writes == WritesAt && Count[RDCU_TBT_ACT_RESYNC] == 1, "nothing touched, told");
    finish(RDCU_E_KEPT);

    Case = "firmware that does not answer";
    base(0x8086, 0x15BF, 0x088000);
    fakeReset();
    FhDmaGive(fakeMem(), FAKE_PHYS, FAKE_MEM_BYTES);
    create();
    CHECK(doStart() == RDCU_E_FAILED, "the bind fails");
    finish(RDCU_OK);

    Case = "firmware in safe mode";
    base(0x8086, 0x15BF, 0x088000);
    fakeReset();
    g_fake.Outmail = (g_fake.Outmail & ~0xF00UL);
    FhDmaGive(fakeMem(), FAKE_PHYS, FAKE_MEM_BYTES);
    create();
    CHECK(doStart() == RDCU_OK && Started.Kind == RDCU_TBT_KIND_NONE && Started.Inert != 0, "left alone");
    CHECK(Writes == 0, "nothing written");
    finish(RDCU_OK);
    UseFw = 0;
}

/* ---- The view (record 0064, section 3) ------------------------------------ */

#define VIEW_MAX    400
static RDCU_U8 ViewBuf[sizeof(RDCU_TBT_VIEW_HEAD) + VIEW_MAX * sizeof(RDCU_TBT_VIEW_NODE)];
static RDCU_TBT_VIEW_HEAD VH;
static RDCU_TBT_VIEW_NODE VN[VIEW_MAX];
static RDCU_SIZE VBytes;

/* The view into ViewBuf, its head and nodes copied out (the buffer has no
   alignment rule). */
static RDCU_STATUS view(RDCU_SIZE max)
{
    RDCU_STATUS s;

    memset(ViewBuf, 0xA5, sizeof(ViewBuf));
    memset(&VH, 0, sizeof(VH));
    memset(VN, 0, sizeof(VN));
    VBytes = 12345;
    s = RdcuTbtView(T, ViewBuf + 1, max, &VBytes);
    if (s == RDCU_OK) {
        memcpy(&VH, ViewBuf + 1, sizeof(VH));
        if (VH.Nodes <= VIEW_MAX)
            memcpy(VN, ViewBuf + 1 + sizeof(VH), VH.Nodes * sizeof(RDCU_TBT_VIEW_NODE));
    }
    return s;
}

/* The fields a kind may hold. */
static RDCU_U32 allowed(RDCU_U32 kind)
{
    switch (kind) {
    case RDCU_TBT_VN_HOST:
        return RDCU_TBT_VK_TYPE | RDCU_TBT_VK_IDS | RDCU_TBT_VK_SECURITY | RDCU_TBT_VK_FIRMWARE;
    case RDCU_TBT_VN_ROUTER:
        return RDCU_TBT_VK_DEPTH | RDCU_TBT_VK_PORT | RDCU_TBT_VK_IDS | RDCU_TBT_VK_ROUTE |
               RDCU_TBT_VK_STATE | RDCU_TBT_VK_APPROVAL | RDCU_TBT_VK_GEN | RDCU_TBT_VK_LANES |
               RDCU_TBT_VK_TUN_PCIE | RDCU_TBT_VK_TUN_USB3 | RDCU_TBT_VK_TUN_DP |
               RDCU_TBT_VK_ADAPTERS | RDCU_TBT_VK_SHORT_ID | RDCU_TBT_VK_VENDOR | RDCU_TBT_VK_MODEL;
    case RDCU_TBT_VN_ADAPTER:
        return RDCU_TBT_VK_DEPTH | RDCU_TBT_VK_PORT | RDCU_TBT_VK_ROUTE | RDCU_TBT_VK_TYPE |
               RDCU_TBT_VK_STATE;
    case RDCU_TBT_VN_TUNNEL:
        return RDCU_TBT_VK_DEPTH | RDCU_TBT_VK_ROUTE | RDCU_TBT_VK_PORT | RDCU_TBT_VK_TYPE |
               RDCU_TBT_VK_STATE | RDCU_TBT_VK_SRC | RDCU_TBT_VK_DST | RDCU_TBT_VK_NEAR_ROUTE |
               RDCU_TBT_VK_BW;
    case RDCU_TBT_VN_DEVICE:
        return RDCU_TBT_VK_DEPTH | RDCU_TBT_VK_PORT | RDCU_TBT_VK_IDS | RDCU_TBT_VK_ROUTE |
               RDCU_TBT_VK_APPROVAL | RDCU_TBT_VK_GEN | RDCU_TBT_VK_LANES |
               RDCU_TBT_VK_TUN_PCIE | RDCU_TBT_VK_TUN_USB3 | RDCU_TBT_VK_TUN_DP |
               RDCU_TBT_VK_SHORT_ID | RDCU_TBT_VK_VENDOR | RDCU_TBT_VK_MODEL;
    default:
        return 0;
    }
}

static int nameZero(const char *s)
{
    int i;

    for (i = 0; i < (int)RDCU_TBT_VIEW_NAME_BYTES; i++)
        if (s[i] != 0)
            return 0;
    return 1;
}

/* Every node: no field its kind does not hold, every field not known all
   ones (a name all zero), every known name ended inside. */
static int viewSane(void)
{
    RDCU_U32 i;
    const RDCU_TBT_VIEW_NODE *n;
    const RDCU_U32 TUN = RDCU_TBT_VK_TUN_PCIE | RDCU_TBT_VK_TUN_USB3 | RDCU_TBT_VK_TUN_DP;
    int ok = 1;

#define FIELD(bit, f) if ((n->Known & (bit)) == 0 && n->f != RDCU_TBT_VIEW_NONE) ok = 0
    if (VH.Version != RDCU_TBT_VIEW_VERSION || VH.HeadBytes != sizeof(RDCU_TBT_VIEW_HEAD) ||
        VH.NodeBytes != sizeof(RDCU_TBT_VIEW_NODE) || VH.Nodes > VH.Needed ||
        VBytes != sizeof(RDCU_TBT_VIEW_HEAD) + VH.Nodes * sizeof(RDCU_TBT_VIEW_NODE))
        return 0;
    for (i = 0; i < VH.Nodes; i++) {
        n = &VN[i];
        if (n->Kind < RDCU_TBT_VN_HOST || n->Kind > RDCU_TBT_VN_DEVICE)
            ok = 0;
        if ((n->Known & ~allowed(n->Kind)) != 0)
            ok = 0;
        FIELD(RDCU_TBT_VK_DEPTH, Depth);
        FIELD(RDCU_TBT_VK_PORT, Port);
        FIELD(RDCU_TBT_VK_IDS, Ids);
        FIELD(RDCU_TBT_VK_ROUTE, RouteLo);
        FIELD(RDCU_TBT_VK_ROUTE, RouteHi);
        FIELD(RDCU_TBT_VK_TYPE, Type);
        FIELD(RDCU_TBT_VK_STATE, State);
        FIELD(RDCU_TBT_VK_APPROVAL, Approval);
        FIELD(RDCU_TBT_VK_GEN, Gen);
        FIELD(RDCU_TBT_VK_LANES, Lanes);
        FIELD(TUN, Tunnels);
        FIELD(RDCU_TBT_VK_SRC, Src);
        FIELD(RDCU_TBT_VK_DST, Dst);
        FIELD(RDCU_TBT_VK_NEAR_ROUTE, NearRouteLo);
        FIELD(RDCU_TBT_VK_NEAR_ROUTE, NearRouteHi);
        FIELD(RDCU_TBT_VK_BW, BwUp);
        FIELD(RDCU_TBT_VK_BW, BwDown);
        FIELD(RDCU_TBT_VK_ADAPTERS, Adapters);
        FIELD(RDCU_TBT_VK_SHORT_ID, ShortId);
        FIELD(RDCU_TBT_VK_SECURITY, Security);
        FIELD(RDCU_TBT_VK_FIRMWARE, Firmware);
        if ((n->Known & RDCU_TBT_VK_VENDOR) == 0 ? !nameZero(n->Vendor) :
            (n->Vendor[0] == 0 || n->Vendor[RDCU_TBT_VIEW_NAME_BYTES - 1] != 0))
            ok = 0;
        if ((n->Known & RDCU_TBT_VK_MODEL) == 0 ? !nameZero(n->Model) :
            (n->Model[0] == 0 || n->Model[RDCU_TBT_VIEW_NAME_BYTES - 1] != 0))
            ok = 0;
        /* Each tunnel state not known holds the record's unknown value. */
        if ((n->Known & TUN) != 0 &&
            ((((n->Known & RDCU_TBT_VK_TUN_PCIE) == 0) != (((n->Tunnels >> 0) & 0xF) == RDCU_TBT_TUN_UNKNOWN)) ||
             (((n->Known & RDCU_TBT_VK_TUN_USB3) == 0) != (((n->Tunnels >> 4) & 0xF) == RDCU_TBT_TUN_UNKNOWN)) ||
             (((n->Known & RDCU_TBT_VK_TUN_DP) == 0) != (((n->Tunnels >> 8) & 0xF) == RDCU_TBT_TUN_UNKNOWN))))
            ok = 0;
    }
#undef FIELD
    return ok;
}

/* The index of the first node of kind after `from` with Port `port` (any
   port for ~0), else -1. */
static int findNode(RDCU_U32 kind, RDCU_U32 from, RDCU_U32 port)
{
    RDCU_U32 i;

    for (i = from; i < VH.Nodes; i++)
        if (VN[i].Kind == kind && (port == 0xFFFFFFFFUL || VN[i].Port == port))
            return (int)i;
    return -1;
}

static ULONG firstOf(const TBT_U4_ROUTER *r, ULONG type)
{
    ULONG a;

    for (a = 1; a <= r->MaxAdp && a < TBT_U4_MAX_ADP; a++)
        if (r->Adp[a].Present && r->Adp[a].Type == type)
            return a;
    return 0;
}

static int countAdapters(const TBT_U4_ROUTER *r)
{
    ULONG a;
    int n = 0;

    for (a = 1; a <= r->MaxAdp && a < TBT_U4_MAX_ADP; a++)
        if (r->Adp[a].Present && r->Adp[a].Type != 0)
            n++;
    return n;
}

/* A Thunderbolt 3 device on port 1 (test_actions): its router's
   generation and flag, its PCI Express tunnel's two adapters. */
static void viewTbt3(void)
{
    const TBT_U4_PORT *p = &T->Cm.U4.Ports[0];
    int at, tn;

    CHECK(view(sizeof(ViewBuf) - 1) == RDCU_OK && viewSane() && VH.Nodes == VH.Needed,
          "the view of a Thunderbolt 3 device");
    at = findNode(RDCU_TBT_VN_ROUTER, 2, 1);
    CHECK(at > 0 && VN[at].Depth == 1 && (VN[at].Gen & 0xFF) == RDCU_TBT_GEN_TBT3 &&
          ((VN[at].Gen >> 8) & 0xFF) == p->Dev.TbtGen && (VN[at].Flags & RDCU_TBT_VF_TBT3) != 0 &&
          (VN[at].Flags & RDCU_TBT_VF_USB4) == 0, "its router: Thunderbolt 3, its generation");
    tn = findNode(RDCU_TBT_VN_TUNNEL, (RDCU_U32)(at > 0 ? at : 0), 1);
    CHECK(tn > at && VN[tn].Type == RDCU_TBT_VT_PCIE && VN[tn].Src == (RDCU_U32)fabPortPcie(&F, 1) &&
          VN[tn].Dst == firstOf(&p->Dev, TBT_ADP_TYPE_PCIE_UP) && VN[tn].Dst != 0,
          "its PCI Express tunnel's two adapters");
    CHECK(findNode(RDCU_TBT_VN_TUNNEL, (RDCU_U32)tn + 1, 0xFFFFFFFFUL) < 0, "no USB3 tunnel");
}

static void test_view(void)
{
    RDCU_SIZE b;
    RDCU_TBT_VIEW_NODE first[3];
    RDCU_U32 full, i, k;
    const TBT_U4_PORT *p;
    const RDCU_TBT_VIEW_NODE *n;
    int at, ad, lane0Seen;

    Case = "view: before a start";
    setSw(1);
    b = 7;
    CHECK(RdcuTbtView(T, ViewBuf, sizeof(ViewBuf), RDCU_NULL) == RDCU_E_PARAM, "no bytes");
    CHECK(RdcuTbtView(T, RDCU_NULL, sizeof(ViewBuf), &b) == RDCU_E_PARAM && b == 0, "no buffer");
    b = 7;
    memset(ViewBuf, 0xA5, sizeof(ViewBuf));
    CHECK(RdcuTbtView(T, ViewBuf, sizeof(RDCU_TBT_VIEW_HEAD) - 1, &b) == RDCU_E_PARAM && b == 0 &&
          ViewBuf[0] == 0xA5, "short of the head: nothing written");
    CHECK(view(sizeof(ViewBuf) - 1) == RDCU_OK && viewSane(), "answered");
    CHECK(VH.Nodes == 1 && VH.Needed == 1 && VH.Kind == RDCU_TBT_VIEW_NONE, "the host alone, no kind");
    CHECK(VN[0].Kind == RDCU_TBT_VN_HOST && VN[0].Known == 0 && VN[0].Flags == 0,
          "nothing of it known before a start was asked");
    CHECK(Reads == 0 && Writes == 0, "no register read for it");
    CHECK(tAsk(RDCU_TBT_ASK_STOP) == RDCU_OK, "a stop before any start");
    for (i = 0; i < 4 && tWork() != RDCU_WORK_IDLE; i++)
        ;
    CHECK(T->Phase == TBT_PH_STOPPED, "carried out");
    CHECK(view(sizeof(ViewBuf) - 1) == RDCU_OK && viewSane() && VH.Nodes == 1 &&
          VH.Kind == RDCU_TBT_VIEW_NONE && (VN[0].Known & RDCU_TBT_VK_TYPE) == 0,
          "after it, the host alone, no kind");
    finish(RDCU_OK);
    setSw(1);

    Case = "view: a software host with a USB4 device";
    CHECK(doStart() == RDCU_OK, "started");
    runFor(500);
    CHECK(fabPcieUp(&F, 1) && fabUsb3Up(&F, 1), "both tunnels up");
    Reads = Writes = 0;
    CHECK(view(sizeof(ViewBuf) - 1) == RDCU_OK && viewSane(), "answered, every node sane");
    CHECK(Reads == 0 && Writes == 0, "no register read for it");
    CHECK(VH.Kind == RDCU_TBT_KIND_SOFTWARE && VH.Nodes == VH.Needed && VH.Nodes > 4, "whole");
    full = VH.Nodes;
    n = &VN[0];
    CHECK(n->Kind == RDCU_TBT_VN_HOST && n->Known == (RDCU_TBT_VK_TYPE | RDCU_TBT_VK_IDS) &&
          n->Type == RDCU_TBT_KIND_SOFTWARE && n->Ids == 0x16681022UL &&
          n->Flags == RDCU_TBT_VF_USB4, "the host: its kind and ids");
    n = &VN[1];
    CHECK(n->Kind == RDCU_TBT_VN_ROUTER && n->Depth == 0 && n->RouteLo == 0 && n->RouteHi == 0 &&
          (n->Known & RDCU_TBT_VK_ROUTE) != 0, "the host router at depth 0, route 0");
    CHECK(n->Adapters == T->Cm.U4.HostRouter.MaxAdp && (n->Known & RDCU_TBT_VK_ADAPTERS) != 0 &&
          (n->Known & (RDCU_TBT_VK_APPROVAL | RDCU_TBT_VK_STATE | RDCU_TBT_VK_PORT)) == 0,
          "its adapter count; no approval, state or port");
    CHECK(n->Flags == RDCU_TBT_VF_USB4 && (n->Gen & 0xFF) == RDCU_TBT_GEN_USB4,
          "a USB4 router, its generation flag alone: no approval known, not active");
    /* The host router's adapters follow it, in order, then the device's
       router. */
    k = (RDCU_U32)countAdapters(&T->Cm.U4.HostRouter);
    lane0Seen = 0;
    p = &T->Cm.U4.Ports[0];
    for (i = 2; i < 2 + k; i++) {
        n = &VN[i];
        CHECK(n->Kind == RDCU_TBT_VN_ADAPTER && n->Depth == 0 && n->RouteLo == 0 &&
              n->Type == T->Cm.U4.HostRouter.Adp[n->Port].Type && (n->Flags & RDCU_TBT_VF_ACTIVE) != 0,
              "a host router adapter: its number and type");
        CHECK(i == 2 || n->Port > VN[i - 1].Port, "in adapter order");
        if (n->Port == p->Lane0) {
            lane0Seen = 1;
            CHECK(p->LinkSeen && p->LinkGeneration == p->Generation &&
                  (n->Known & RDCU_TBT_VK_STATE) != 0 && n->State == p->LinkLane1,
                  "port 1's lane 0: its LANE_ADP_CS_1 as tier A read it");
        } else if (n->Port == T->Cm.U4.Ports[1].Lane0) {
            CHECK(((n->Known & RDCU_TBT_VK_STATE) != 0) ==
                  (T->Cm.U4.Ports[1].LinkSeen && T->Cm.U4.Ports[1].LinkGeneration == T->Cm.U4.Ports[1].Generation),
                  "port 2's lane 0: known where tier A read it for the port as it is");
        } else {
            CHECK((n->Known & RDCU_TBT_VK_STATE) == 0, "any other adapter's state not known");
        }
    }
    CHECK(lane0Seen, "port 1's lane 0 listed");
    at = (int)(2 + k);
    n = &VN[at];
    CHECK(n->Kind == RDCU_TBT_VN_ROUTER && n->Depth == 1 && n->Port == 1 &&
          n->Ids == ((p->Dev.Vendor & 0xFFFF) | (p->Dev.Device << 16)) &&
          n->RouteLo == p->Dev.Route.Lo && n->RouteHi == p->Dev.Route.Hi, "the device's router");
    CHECK(n->Approval == RDCU_TBT_APPR_APPROVED && (n->Flags & RDCU_TBT_VF_ACTIVE) != 0 &&
          (n->State & 0xFF) == TBT_U4_UP && (n->Known & RDCU_TBT_VK_STATE) != 0, "approved, up");
    CHECK((n->Known & (RDCU_TBT_VK_TUN_PCIE | RDCU_TBT_VK_TUN_USB3 | RDCU_TBT_VK_TUN_DP)) ==
          (RDCU_TBT_VK_TUN_PCIE | RDCU_TBT_VK_TUN_USB3 | RDCU_TBT_VK_TUN_DP) &&
          n->Tunnels == (RDCU_TBT_TUN_UP | (RDCU_TBT_TUN_UP << 4)), "its tunnels: PCI Express and USB3 up, no DisplayPort");
    CHECK(n->Adapters == p->Dev.MaxAdp && (n->Known & RDCU_TBT_VK_LANES) != 0, "its adapter count and lanes");
    CHECK((n->Known & RDCU_TBT_VK_SHORT_ID) == 0 ? !p->Dev.UuidValid :
          n->ShortId == (p->Dev.Uuid[3] & 0xFFFF), "its short id as the record gives it");
    k = (RDCU_U32)countAdapters(&p->Dev);
    for (i = 1; i <= k; i++)
        CHECK(VN[at + i].Kind == RDCU_TBT_VN_ADAPTER && VN[at + i].Depth == 1 &&
              VN[at + i].RouteLo == p->Dev.Route.Lo && (VN[at + i].Known & RDCU_TBT_VK_STATE) == 0,
              "the device router's adapters, no lane state");
    ad = at + (int)k + 1;
    n = &VN[ad];
    CHECK(n->Kind == RDCU_TBT_VN_TUNNEL && n->Type == RDCU_TBT_VT_PCIE && n->Port == 1 && n->Depth == 1 &&
          n->State == RDCU_TBT_TUN_UP && n->Flags == RDCU_TBT_VF_ACTIVE, "the PCI Express tunnel");
    CHECK(n->Src == (RDCU_U32)fabPortPcie(&F, 1) && n->Dst == firstOf(&p->Dev, TBT_ADP_TYPE_PCIE_UP) &&
          n->Dst != 0 && n->NearRouteLo == 0 && n->NearRouteHi == 0 && n->RouteLo == p->Dev.Route.Lo,
          "its two adapters and its two routers");
    CHECK((n->Known & RDCU_TBT_VK_BW) == 0 && n->BwUp == RDCU_TBT_VIEW_NONE, "its bandwidth not known");
    n = &VN[ad + 1];
    CHECK(n->Kind == RDCU_TBT_VN_TUNNEL && n->Type == RDCU_TBT_VT_USB3 &&
          n->Src == (RDCU_U32)fabPortUsb3(&F, 1) && n->Dst == firstOf(&p->Dev, TBT_ADP_TYPE_USB3_UP) &&
          n->Dst != 0, "the USB3 tunnel and its two adapters");
    CHECK((RDCU_U32)ad + 2 == full, "nothing else");

    Case = "view: truncated";
    memcpy(first, VN, sizeof(first));
    CHECK(view(sizeof(RDCU_TBT_VIEW_HEAD) + 3 * sizeof(RDCU_TBT_VIEW_NODE) + 5) == RDCU_OK && viewSane(),
          "answered");
    CHECK(ViewBuf[1 + sizeof(RDCU_TBT_VIEW_HEAD) + 3 * sizeof(RDCU_TBT_VIEW_NODE)] == 0xA5,
          "nothing written past the third node");
    CHECK(VH.Nodes == 3 && VH.Needed == full && memcmp(first, VN, sizeof(first)) == 0, "the first three, the whole count");
    CHECK(view(sizeof(RDCU_TBT_VIEW_HEAD)) == RDCU_OK && VH.Nodes == 0 && VH.Needed == full &&
          VBytes == sizeof(RDCU_TBT_VIEW_HEAD) && ViewBuf[1 + sizeof(RDCU_TBT_VIEW_HEAD)] == 0xA5,
          "the head alone, nothing past it");

    Case = "view: a kid and a link";
    {
        TBT_U4_KID *kd = &T->Cm.U4.Kids[0];
        TBT_U4_LINK *l = &T->Cm.U4.Links[0];

        memset(kd, 0, sizeof(*kd));
        kd->Used = TRUE;
        kd->Port = 1;
        kd->Index = 1;
        kd->State = TBT_U4_UP;
        kd->Bonded = TRUE;
        kd->Dev = p->Dev;
        kd->Dev.Route.Lo = 0x0301UL;
        kd->Dev.Depth = 2;
        kd->ParentPcieDown = 9;
        kd->Pcie.Up = TRUE;
        memset(l, 0, sizeof(*l));
        l->Used = TRUE;
        l->Port = 1;
        l->Child.Lo = 0x050301UL;
        CHECK(view(sizeof(ViewBuf) - 1) == RDCU_OK && viewSane() && VH.Nodes == VH.Needed, "answered");
        at = findNode(RDCU_TBT_VN_ROUTER, (RDCU_U32)ad, 0xFFFFFFFFUL);
        n = &VN[at];
        CHECK(at > 0 && n->Depth == 2 && n->Port == 1 && n->RouteLo == 0x0301UL &&
              (n->State & 0xFF) == TBT_U4_UP && n->Lanes == RDCU_TBT_LANES_BONDED &&
              n->Tunnels == RDCU_TBT_TUN_UP, "the kid: depth 2, its state, lanes and tunnel");
        k = (RDCU_U32)countAdapters(&kd->Dev);
        CHECK(VN[at + 1].Kind == RDCU_TBT_VN_ADAPTER && VN[at + 1].Depth == 2 &&
              VN[at + k].Kind == RDCU_TBT_VN_ADAPTER, "its adapters");
        n = &VN[at + k + 1];
        CHECK(n->Kind == RDCU_TBT_VN_TUNNEL && n->Type == RDCU_TBT_VT_PCIE && n->Depth == 2 &&
              n->Src == 9 && n->Dst == firstOf(&kd->Dev, TBT_ADP_TYPE_PCIE_UP) &&
              n->NearRouteLo == p->Dev.Route.Lo && n->RouteLo == 0x0301UL, "the chained tunnel: the parent's adapter and route");
        n = &VN[at + k + 2];
        CHECK(n->Kind == RDCU_TBT_VN_ROUTER && n->Depth == 3 && n->Port == 1 && n->RouteLo == 0x050301UL,
              "the link: its depth from its route");
        CHECK((n->Known & (RDCU_TBT_VK_STATE | RDCU_TBT_VK_IDS | RDCU_TBT_VK_LANES | RDCU_TBT_VK_ADAPTERS |
                           RDCU_TBT_VK_TUN_PCIE | RDCU_TBT_VK_TUN_USB3 | RDCU_TBT_VK_TUN_DP)) == 0 &&
              n->Tunnels == RDCU_TBT_VIEW_NONE && (n->Known & RDCU_TBT_VK_GEN) != 0,
              "its state, ids, lanes, adapters and tunnels not known; its generation known");
        CHECK((RDCU_U32)(at + k + 3) == VH.Nodes, "nothing else");
        memset(kd, 0, sizeof(*kd));
        memset(l, 0, sizeof(*l));
    }

    Case = "view: after the stop";
    (void)tAsk(RDCU_TBT_ASK_STOP);
    for (i = 0; i < 4 && tWork() != RDCU_WORK_IDLE; i++)
        ;
    CHECK(view(sizeof(ViewBuf) - 1) == RDCU_OK && viewSane() && VH.Nodes == 1 &&
          VN[0].Kind == RDCU_TBT_VN_HOST, "the host alone");
    finish(RDCU_OK);
}

static void test_view_fw(void)
{
    TBT_ICM_DEVICE *d;
    const RDCU_TBT_VIEW_NODE *n;

    Case = "view: the firmware's devices";
    UseFw = 1;
    base(0x8086, 0x15BF, 0x088000);
    fakeReset();
    g_fake.OnTx = fwTx;
    FhDmaGive(fakeMem(), FAKE_PHYS, FAKE_MEM_BYTES);
    create();
    CHECK(doStart() == RDCU_OK && Started.Kind == RDCU_TBT_KIND_FIRMWARE, "bound");
    d = &T->Cm.Icm.Devices[2];
    d->InUse = TRUE;
    d->Approved = TRUE;
    d->Boot = TRUE;
    d->Link = 1;
    d->Depth = 1;
    d->RouteValid = TRUE;
    d->Route.Lo = 0x1;
    d->Uuid[3] = 0x1234ABCDUL;
    d->Names.Present = TBT_ICM_NAMES_VENDOR | TBT_ICM_NAMES_MODEL | TBT_ICM_NAMES_INTEL;
    strcpy(d->Names.Vendor, "VENDOR");
    strcpy(d->Names.Model, "MODEL");
    d->Names.TbVendorId = 0x0108;
    d->Names.TbModelId = 0x2233;
    Reads = Writes = 0;
    CHECK(view(sizeof(ViewBuf) - 1) == RDCU_OK && viewSane(), "answered, every node sane");
    CHECK(Reads == 0 && Writes == 0, "no register read for it");
    CHECK(VH.Kind == RDCU_TBT_KIND_FIRMWARE && VH.Nodes == 2 && VH.Needed == 2, "the host and its one device");
    n = &VN[0];
    CHECK(n->Type == RDCU_TBT_KIND_FIRMWARE && n->Flags == 0 && n->Ids == 0x15BF8086UL &&
          n->Security == T->Cm.Icm.Ready.SecurityLevel && (n->Known & RDCU_TBT_VK_SECURITY) != 0 &&
          (n->Known & RDCU_TBT_VK_FIRMWARE) != 0, "the host: its kind, ids, security level and firmware");
    n = &VN[1];
    CHECK(n->Kind == RDCU_TBT_VN_DEVICE && n->Depth == 1 && n->Port == 1 && n->RouteLo == 1 &&
          n->Ids == 0x22330108UL && n->Approval == RDCU_TBT_APPR_BOOT &&
          n->Flags == (RDCU_TBT_VF_APPROVED | RDCU_TBT_VF_FOUND), "the device: place, ids, approved at boot");
    CHECK(n->ShortId == 0xABCDUL && strcmp(n->Vendor, "VENDOR") == 0 && strcmp(n->Model, "MODEL") == 0,
          "its short id and names");
    CHECK((n->Known & (RDCU_TBT_VK_TUN_PCIE | RDCU_TBT_VK_TUN_USB3 | RDCU_TBT_VK_TUN_DP)) == RDCU_TBT_VK_TUN_PCIE &&
          n->Tunnels == (RDCU_TBT_TUN_UP | (RDCU_TBT_TUN_UNKNOWN << 4) | (RDCU_TBT_TUN_UNKNOWN << 8)),
          "its tunnels: PCI Express known, USB3 and DisplayPort not");
    CHECK((n->Known & (RDCU_TBT_VK_LANES | RDCU_TBT_VK_STATE | RDCU_TBT_VK_ADAPTERS)) == 0,
          "its lanes not known; no state or adapters");
    d->Boot = FALSE;
    d->RouteValid = FALSE;
    d->Names.Present = 0;
    CHECK(view(sizeof(ViewBuf) - 1) == RDCU_OK && viewSane(), "answered again");
    n = &VN[1];
    CHECK(n->Flags == RDCU_TBT_VF_APPROVED && (n->Known & (RDCU_TBT_VK_ROUTE | RDCU_TBT_VK_IDS |
          RDCU_TBT_VK_VENDOR | RDCU_TBT_VK_MODEL)) == 0, "no route, ids or names: not known");
    memset(d, 0, sizeof(*d));
    finish(RDCU_OK);

    Case = "view: a host left alone";
    base(0x8086, 0x15BF, 0x088000);
    fakeReset();
    g_fake.Outmail = (g_fake.Outmail & ~0xF00UL);
    FhDmaGive(fakeMem(), FAKE_PHYS, FAKE_MEM_BYTES);
    create();
    CHECK(doStart() == RDCU_OK && Started.Kind == RDCU_TBT_KIND_NONE, "left alone");
    CHECK(view(sizeof(ViewBuf) - 1) == RDCU_OK && viewSane() && VH.Nodes == 1 &&
          VH.Kind == RDCU_TBT_KIND_NONE && VN[0].Type == RDCU_TBT_KIND_NONE &&
          (VN[0].Known & RDCU_TBT_VK_TYPE) != 0, "the host alone, no connection manager");
    finish(RDCU_OK);
    UseFw = 0;
}

/* ---- The PCI Express tunnel setting (record 0064, section 5) -------------- */

static void test_setting(void)
{
    int lines1;

    Case = "setting: no PCI Express tunnel";
    setSw(1);
    Set[RDCU_TBT_SET_PCIE_TUNNEL].Value = 0;
    CHECK(doStart() == RDCU_OK, "started");
    CHECK(T->PcieTunnel == 0 && !T->U4Config.Approve, "taken, folded into tier A's approve");
    clearCounts();
    runFor(500);
    CHECK(!fabPcieUp(&F, 1) && fabUsb3Up(&F, 1), "no PCI Express tunnel, the USB3 tunnel built");
    CHECK(T->Cm.U4.Ports[0].State == TBT_U4_UP && Count[RDCU_TBT_ACT_UP] == 0, "the port up, no action");
    finish(RDCU_OK);

    Case = "setting: a tunnel found built at the start";
    setSw(0);
    fabPlug(&F, 1, Dev);
    fabPreos(&F, 1, 0);
    Set[RDCU_TBT_SET_PCIE_TUNNEL].Value = 0;
    CHECK(doStart() == RDCU_OK, "started");
    runFor(500);
    CHECK(fabPcieUp(&F, 1) && T->Cm.U4.Ports[0].Pcie.Up && T->Cm.U4.Ports[0].Pcie.Preserved,
          "kept as tier A keeps it");
    finish(RDCU_OK);

    Case = "setting: 1 and 2";
    setSw(1);
    Set[RDCU_TBT_SET_PCIE_TUNNEL].Value = 2;
    CHECK(doStart() == RDCU_OK, "started");
    CHECK(T->PcieTunnel == 1 && T->U4Config.Approve, "2 taken as 1");
    runFor(500);
    CHECK(fabPcieUp(&F, 1), "the tunnel built");
    tbtTakeValues(T);
    CHECK(strstr(FhLogLast, "set.pcie-tunnel.refused 00000002") != NULL, "the value logged");
    T->Settings[RDCU_TBT_SET_APPROVE].Value = 0;
    T->Settings[RDCU_TBT_SET_PCIE_TUNNEL].Value = 1;
    tbtTakeValues(T);
    CHECK(T->PcieTunnel == 1 && T->Values.Value[CM_VAL_APPROVE] == 0, "approve 0 apart from the setting");
    finish(RDCU_OK);

    Case = "setting: not used under the firmware";
    UseFw = 1;
    base(0x8086, 0x15BF, 0x088000);
    fakeReset();
    g_fake.OnTx = fwTx;
    FhDmaGive(fakeMem(), FAKE_PHYS, FAKE_MEM_BYTES);
    create();
    CHECK(doStart() == RDCU_OK && Started.Kind == RDCU_TBT_KIND_FIRMWARE, "bound with 1");
    lines1 = FhLogLines;
    finish(RDCU_OK);
    base(0x8086, 0x15BF, 0x088000);
    fakeReset();
    g_fake.OnTx = fwTx;
    FhDmaGive(fakeMem(), FAKE_PHYS, FAKE_MEM_BYTES);
    create();
    Set[RDCU_TBT_SET_PCIE_TUNNEL].Value = 0;
    CHECK(doStart() == RDCU_OK && Started.Kind == RDCU_TBT_KIND_FIRMWARE, "bound with 0");
    CHECK(FhLogLines == lines1 + 1, "one line more: the setting not used");
    finish(RDCU_OK);
    UseFw = 0;
}

int main(void)
{
    test_fields();
    test_fine();
    test_contexts();
    test_lifecycle();
    test_asks();
    test_teardown();
    test_cancel();
    test_loss();
    test_carry();
    test_two();
    test_actions();
    test_firmware();
    test_view();
    test_view_fw();
    test_setting();
    printf("test_tbt_adapt: %d checks, %d failures\n", Checks, Fails);
    return Fails ? 1 : 0;
}
