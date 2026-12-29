/*
 * test_hsvc.c - the contract form of src/include/usbhsvc.h (design record
 * 0056, sections 3 and 9, step 1): two controllers, each on a host of its
 * own of the fake host of the contract (tests/host/fakehost.c), each name
 * reaching its own controller's host and no other; the wait's three answers,
 * the whole sleep, the failed configuration read; the names that keep the
 * seam's spelling.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>
#define RDCU_ON_CONTRACT
#include "usbnt.h"
#include "fakehost.h"

static int Fails;
static int Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

static struct RdcuHost Host[2];
static USB_HC Hc[2];
static USB_DEV Devs[2][USB_MAX_DEVICES];

static void Fresh(const char *name)
{
    int i;

    Case = name;
    FhReset();
    memset(Hc, 0, sizeof(Hc));
    for (i = 0; i < 2; i++) {
        FhHostInit(&Host[i]);
        Hc[i].Host = &Host[i];
        Hc[i].Index = (UCHAR)i;
        /* the seam's way to the function, the same for both, so that a name
           that takes it on the contract reaches neither */
        Hc[i].Bus = 9;
        Hc[i].Dev = 9;
        Hc[i].Fn = 1;
        Hc[i].Devs = Devs[i];
    }
    FhSetContext(FH_CTX_WORK);
}

static void NoViolation(void)
{
    int svc = 0, why = 0;

    if (FhViolationAt(0, &svc, &why)) {
        printf("     %s: %s\n", FhServiceName(svc), FhWhyName(why));
    }
    CHECK(FhViolations() == 0, "no call the contract forbids");
}

/* The lock: the fake refuses an unlock of another controller's, so each
   pair is made on its own host. */
static void TestLock(void)
{
    OS_IRQL t;
    int i, svc = 0, why = 0;

    for (i = 0; i < 2; i++) {
        Fresh("lock");
        t = HsLock(&Hc[i]);
        CHECK(FhCtlHeld() == 1, "the lock held");
        HsUnlock(&Hc[i], t);
        CHECK(FhCtlHeld() == 0, "the lock let go");
        NoViolation();
    }
    Fresh("lock of the other");
    t = HsLock(&Hc[0]);
    HsUnlock(&Hc[1], t);
    CHECK(FhViolationAt(0, &svc, &why) && svc == FH_SVC_CTL_UNLOCK, "an unlock of the other controller is seen");
    HsUnlock(&Hc[0], t);
    CHECK(FhCtlHeld() == 0, "the lock let go at last");
}

static RDCU_U32 SyncSeen;

static RDCU_U32 SyncFn(void *ctx)
{
    SyncSeen = *(RDCU_U32 *)ctx;
    return SyncSeen + 1;
}

/* The fake checks a handle against its magic, so a host that is not one is
   a violation: the other host spoiled, each name made on this one. */
static void Spoil(int i)
{
    Host[1 - i].Magic = 0;
}

static void TestHandles(void)
{
    OS_EVENT ev;
    OS_IRQL t;
    RDCU_U32 arg;
    ULONG phys;
    void *p;
    int i;

    for (i = 0; i < 2; i++) {
        Fresh("every handle its own");
        Spoil(i);
        t = HsLock(&Hc[i]);
        HsUnlock(&Hc[i], t);
        CHECK(HsSleep(&Hc[i], 3) == RDCU_WAIT_ELAPSED, "the sleep passes");
        HsSleepWhole(&Hc[i], 2);
        CHECK(OsTimeMs() == 5, "five milliseconds passed");
        memset(&ev, 0, sizeof(ev));
        HsEventInit(&Hc[i], &ev);
        CHECK(!HsSignalled(HsEventWait(&Hc[i], &ev, 1)), "not set");
        HsEventSet(&Hc[i], &ev);
        CHECK(HsSignalled(HsEventWait(&Hc[i], &ev, 1)), "set");
        CHECK(HsSignalled(HsEventWait(&Hc[i], &ev, 1)), "a notification event: still set");
        HsEventReset(&Hc[i], &ev);
        CHECK(!HsSignalled(HsEventWait(&Hc[i], &ev, 1)), "reset");
        arg = 6 + (RDCU_U32)i;
        CHECK(HsIrqSync(&Hc[i], SyncFn, &arg) == 7 + (RDCU_U32)i && SyncSeen == arg, "the step run, its value answered");
        HsWake(&Hc[i]);
        HsKick(&Hc[i]);
        HsKick(&Hc[i]);
        CHECK(Host[i].Wakes == 1 && Host[i].Kicks == 2, "its own wake and kicks");
        CHECK(Host[1 - i].Wakes == 0 && Host[1 - i].Kicks == 0, "none of the other's");
        CHECK(HsDev(&Hc[i], 5) == &Devs[i][5], "its own device slots");
        CHECK(HsBusMasterOff(&Hc[i]), "the mastering off");
        CHECK(Host[i].BusMasterOffs == 1 && Host[1 - i].BusMasterOffs == 0, "its own function's");
        phys = 0;
        p = HsPageAlloc(&Hc[i], USB_PAGE_SIZE, &phys);
        CHECK(p != NULL && phys != 0 && (phys & (USB_PAGE_SIZE - 1)) == 0, "a page");
        HsPageFree(&Hc[i], p, USB_PAGE_SIZE);       /* the fake refuses another host's block */
        CHECK(FhDmaLive == 0, "the page given back");
        /* one block above a page: an unaligned start would cross its boundary */
        p = HsPageAlloc(&Hc[i], 3 * USB_PAGE_SIZE, &phys);
        CHECK(p != NULL && (phys & (4 * USB_PAGE_SIZE - 1)) == 0, "three pages, aligned to four");
        HsPageFree(&Hc[i], p, 3 * USB_PAGE_SIZE);
        NoViolation();
    }
    Fresh("mastering not turned off");
    Host[1].BusMasterAnswer = RDCU_E_IO;
    CHECK(HsBusMasterOff(&Hc[0]), "the one answers");
    CHECK(!HsBusMasterOff(&Hc[1]), "the other could not");
    Fresh("no page");
    FhDmaFailAt = 1;
    CHECK(HsPageAlloc(&Hc[0], USB_PAGE_SIZE, &phys) == NULL, "none to give");
    NoViolation();
}

static void TestPci(void)
{
    int i;

    Fresh("configuration space");
    for (i = 0; i < 2; i++) {
        Host[i].Pci[0x10] = (RDCU_U8)(0x11 + i);
        Host[i].Pci[0x11] = 0x22;
        Host[i].Pci[0x12] = 0x33;
        Host[i].Pci[0x13] = 0x84;
    }
    for (i = 0; i < 2; i++) {
        CHECK(HsPciRead(&Hc[i], 0x10, 4) == 0x84332211UL + (ULONG)i, "four bytes of its own");
        CHECK(HsPciRead(&Hc[i], 0x10, 2) == 0x2211UL + (ULONG)i, "two");
        CHECK(HsPciRead(&Hc[i], 0x10, 1) == 0x11UL + (ULONG)i, "one");
    }
    CHECK(HsPciWrite(&Hc[1], 0x20, 0xA1B2C3D4UL, 4) == RDCU_OK, "written");
    CHECK(HsPciRead(&Hc[1], 0x20, 4) == 0xA1B2C3D4UL, "read back");
    CHECK(HsPciRead(&Hc[0], 0x20, 4) == 0, "the other's unchanged");
    CHECK(HsPciWrite(&Hc[0], 0x20, 0xFFFF5566UL, 2) == RDCU_OK, "two written");
    CHECK(HsPciRead(&Hc[0], 0x20, 4) == 0x5566UL, "and no more");
    NoViolation();

    Fresh("a failed access");
    Host[0].PciFail = RDCU_E_IO;
    CHECK(HsPciRead(&Hc[0], 0, 4) == 0xFFFFFFFFUL, "all ones, four bytes");
    CHECK(HsPciRead(&Hc[0], 0, 2) == 0xFFFFUL, "all ones, two");
    CHECK(HsPciRead(&Hc[0], 0, 1) == 0xFFUL, "all ones, one");
    CHECK(HsPciWrite(&Hc[0], 4, 0, 2) != RDCU_OK, "a failed write says so");
    CHECK(HsPciRead(&Hc[1], 0, 4) == 0, "the other's reads");
    CHECK(HsPciRead(&Hc[1], 0xFE, 4) == 0xFFFFFFFFUL, "a read that ends short is a failure");
    CHECK(HsPciWrite(&Hc[1], 0xFE, 0, 4) != RDCU_OK, "a write that ends short is one");
    NoViolation();

    Fresh("another function");
    Host[0].ReadAtBdf = (3UL << 8) | (20UL << 3) | 2UL;
    Host[1].ReadAtBdf = Host[0].ReadAtBdf;
    Host[0].ReadAtCfg[8] = 0x40;
    Host[1].ReadAtCfg[8] = 0x41;
    CHECK(HsPciReadAt(&Hc[0], 3, 20, 2, 8, 1) == 0x40, "through its own host");
    CHECK(HsPciReadAt(&Hc[1], 3, 20, 2, 8, 1) == 0x41, "through its own host");
    CHECK(HsPciReadAt(&Hc[0], 2, 20, 3, 8, 1) == 0xFF, "not there");
    CHECK(HsPciReadAt(&Hc[0], 20, 3, 2, 8, 1) == 0xFF, "not there");
    Host[1].ReadAtSupplied = RDCU_FALSE;
    CHECK(HsPciReadAt(&Hc[1], 3, 20, 2, 8, 1) == 0xFF, "no route");
    NoViolation();
}

static void TestWaits(void)
{
    OS_EVENT ev;
    RDCU_U32 r;

    Fresh("a cancelled wait");
    memset(&ev, 0, sizeof(ev));
    HsEventInit(&Hc[0], &ev);
    HsEventSet(&Hc[0], &ev);
    Host[0].Cancel = RDCU_CANCEL_STOPPING;
    r = HsEventWait(&Hc[0], &ev, 10);
    CHECK(!HsSignalled(r) && HsCancelled(r), "cancelled is not signalled");
    r = HsEventWait(&Hc[1], &ev, 10);
    CHECK(HsSignalled(r) && !HsCancelled(r), "the other's wait is not cancelled");
    HsEventReset(&Hc[1], &ev);
    r = HsEventWait(&Hc[1], &ev, 10);
    CHECK(!HsSignalled(r) && !HsCancelled(r), "timed out is neither");
    CHECK(OsTimeMs() == 10, "and waited");

    Fresh("a cancelled sleep");
    Host[0].Cancel = RDCU_CANCEL_GONE;
    CHECK(HsSleep(&Hc[0], 100) == RDCU_WAIT_CANCELLED, "answers so");
    CHECK(OsTimeMs() == 0, "at once");
    HsSleepWhole(&Hc[0], 2);
    CHECK(OsTimeMs() == 2, "the whole sleep passes all the same");
    HsSleepWhole(&Hc[1], 2);
    CHECK(OsTimeMs() == 4, "and passes once when it is not cancelled");
    NoViolation();
}

static RDCU_U32 RegBase, RegWidth, RegValue;

static RDCU_U32 RegIn(volatile void *base, RDCU_U32 offset, int width)
{
    RegBase = (RDCU_U32)(RDCU_UPTR)base + offset;
    RegWidth = (RDCU_U32)width;
    return 0xCAFEBABEUL;
}

static void RegOut(volatile void *base, RDCU_U32 offset, int width, RDCU_U32 value)
{
    RegBase = (RDCU_U32)(RDCU_UPTR)base + offset;
    RegWidth = (RDCU_U32)width;
    RegValue = value;
}

static RDCU_U32 PortAt, PortWidth, PortValue;

static RDCU_U32 PortIn(RDCU_U32 port, int width)
{
    PortAt = port;
    PortWidth = (RDCU_U32)width;
    return 0x12345678UL;
}

static void PortOut(RDCU_U32 port, int width, RDCU_U32 value)
{
    PortAt = port;
    PortWidth = (RDCU_U32)width;
    PortValue = value;
}

/* The names with no handle: the seam's spelling on the contract. */
static void TestKeptSpellings(void)
{
    UCHAR window[16];
    UCHAR *p;
    RDCU_U32 at = (RDCU_U32)(RDCU_UPTR)&window[4];

    Fresh("the seam's spellings");
    FhRegRead = RegIn;
    FhRegWrite = RegOut;
    FhIoIn = PortIn;
    FhIoOut = PortOut;
    CHECK(MmioRd32(window + 4) == 0xCAFEBABEUL && RegBase == at && RegWidth == 4, "MmioRd32");
    CHECK(MmioRd16(window + 4) == 0xBABE && RegBase == at && RegWidth == 2, "MmioRd16");
    CHECK(MmioRd8(window + 4) == 0xBE && RegBase == at && RegWidth == 1, "MmioRd8");
    MmioWr32(window + 4, 0x80000001UL);
    CHECK(RegBase == at && RegWidth == 4 && RegValue == 0x80000001UL, "MmioWr32");
    MmioWr16(window + 4, 0x8001);
    CHECK(RegBase == at && RegWidth == 2 && RegValue == 0x8001, "MmioWr16");
    MmioWr8(window + 4, 0x81);
    CHECK(RegBase == at && RegWidth == 1 && RegValue == 0x81, "MmioWr8");
    CHECK(OsIn8(0xC001) == 0x78 && PortAt == 0xC001 && PortWidth == 1, "OsIn8");
    CHECK(OsIn16(0xC002) == 0x5678 && PortAt == 0xC002 && PortWidth == 2, "OsIn16");
    CHECK(OsIn32(0xC004) == 0x12345678UL && PortAt == 0xC004 && PortWidth == 4, "OsIn32");
    OsOut8(0xC001, 0x91);
    CHECK(PortAt == 0xC001 && PortWidth == 1 && PortValue == 0x91, "OsOut8");
    OsOut16(0xC002, 0x9192);
    CHECK(PortAt == 0xC002 && PortWidth == 2 && PortValue == 0x9192, "OsOut16");
    OsOut32(0xC004, 0x91929394UL);
    CHECK(PortAt == 0xC004 && PortWidth == 4 && PortValue == 0x91929394UL, "OsOut32");
    p = (UCHAR *)OsAlloc(32);
    CHECK(p != NULL && p[0] == 0 && p[31] == 0 && FhMemLive == 1, "OsAlloc zeroed");
    OsFree(p);
    CHECK(FhMemLive == 0, "OsFree");
    OsStallUs(2000);
    CHECK(OsTimeMs() == 2, "OsStallUs, OsTimeMs");
    OsLogStr("a line");
    CHECK(FhLogLines == 1 && strcmp(FhLogLast, "a line") == 0, "OsLogStr");
    FhRegRead = NULL;
    FhRegWrite = NULL;
    FhIoIn = NULL;
    FhIoOut = NULL;
    NoViolation();
}

static ULONG ReadPollReg(void *context, ULONG reg)
{
    return RdcuSvcRegRead32(context, reg);
}

static void SatisfyPoll(RDCU_HOST *host, void *context)
{
    (void)host;
    ((ULONG *)context)[1] = 0x103;
}

static int HeldLeft;

/* The first sleep holds a standstill of 10 s; the register is ready two
   sleeps of the machine's own time later. */
static void HeldPoll(RDCU_HOST *host, void *context)
{
    (void)host;
    if (HeldLeft == 1)
        FhSetClock(RdcuSvcClockMs() + 10000UL);
    if (HeldLeft++ == 3)
        ((ULONG *)context)[1] = 3;
}

/* The time seen, at the clock's edges. */
static void TestSeen(void)
{
    HS_SEEN s;
    ULONG k;

    Fresh("the time a waiter saw");
    HsSeenStart(&s, 0xFFFFFFF0UL);
    CHECK(HsSeenMs(&s, 0xFFFFFFF8UL, 200) == 8 && HsSeenMs(&s, 8, 200) == 24, "small steps count whole, across the wrap");
    CHECK(HsSeenMs(&s, 10008, 200) == 74 && HsSeenMs(&s, 10008, 200) == 74, "a standstill counts 50 ms");
    CHECK(HsSeenMs(&s, 8, 200) == 124 && HsSeenMs(&s, 10, 200) == 126, "a clock set back counts one step");
    HsSeenStart(&s, 0);
    for (k = 1; HsSeenMs(&s, k * 16, 50) <= 50; k++) { }
    CHECK(k == 4, "a clock of 16 ms loses no time at 50 ms");
    HsSeenStart(&s, 0);
    for (k = 1; HsSeenMs(&s, k * 16, 20) <= 20; k++) { }
    CHECK(k == 2, "a clock of 16 ms loses no time at 20 ms");
    HsSeenStart(&s, 0);
    CHECK(HsSeenMs(&s, 16, 2) > 2, "a clock of 16 ms loses no time at 2 ms");
    HsSeenStart(&s, 0);
    for (k = 1; HsSeenMs(&s, k * 1000, 20) <= 20; k++) { }
    CHECK(k == 5, "a short limit takes several looks");
    HsSeenStart(&s, 0);
    CHECK(HsSeenMs(&s, 16, 20) == 16 && HsSeenMs(&s, 1016, 20) == 19 && HsSeenMs(&s, 1017, 20) == 20 &&
          HsSeenMs(&s, 1018, 20) == 21, "a standstill near the limit leaves a look after it");
    CHECK(HsSeenMs(&s, 5000, 20) > 20, "once");
    HsSeenStart(&s, 0);
    CHECK(HsSeenMs(&s, 15, 32) == 15 && HsSeenMs(&s, 31, 32) == 31 && HsSeenMs(&s, 1031, 32) == 31 &&
          HsSeenMs(&s, 1032, 32) == 32 && (HsSeenStart(&s, 980), s.Spent = 980, HsSeenMs(&s, 1000, 1000) == 999),
          "a standstill in the last millisecond leaves a look after it");
    HsSeenStart(&s, 0);
    CHECK(HsSeenMs(&s, 1000, 0) == 1, "no limit: one look");
}

static void TestPollReg(void)
{
    ULONG regs[2] = { 0, 3 };
    OS_IRQL lock;
    RDCU_DEVADDR phys;
    void *dma;
    unsigned i, reads;
    const FH_SERVICE_CALL *call;

    Fresh("start poll matches the masked register");
    CHECK(HsPollReg(&Hc[0], ReadPollReg, regs, 4, 3, 3, 0) == RDCU_OK &&
          Host[0].Sleeps == 0, "a ready register needs no sleep");
    regs[1] = 0;
    Host[0].WaitHook = SatisfyPoll;
    Host[0].WaitHookContext = regs;
    CHECK(HsPollReg(&Hc[0], ReadPollReg, regs, 4, 3, 3, 5) == RDCU_OK &&
          Host[0].Sleeps == 1 && Host[0].Parks == 0, "a later match needs a sleep");

    Fresh("start poll deadline");
    regs[1] = 0;
    CHECK(HsPollReg(&Hc[0], ReadPollReg, regs, 4, 3, 3, 5) == RDCU_E_TIMEOUT &&
          RdcuSvcClockMs() == 5 && Host[0].Sleeps == 5,
          "wait lasts the full timeout on an exact clock");

    Fresh("start poll uses elapsed clock time");
    regs[1] = 0;
    FhSetClock(0xFFFFFFFCUL);
    FhTraceStart();
    Host[0].PumpPeriodMs = 10;
    Host[0].WakeLateMs = 12;
    CHECK(HsPollReg(&Hc[0], ReadPollReg, regs, 4, 3, 3, 5) == RDCU_E_TIMEOUT &&
          RdcuSvcClockMs() == 7 && Host[0].Parks == 1 && Host[0].Sleeps == 1 &&
          FhStalls == 0, "late wake crosses deadline and clock wrap without stalls");
    reads = 0;
    for (i = 0; (call = FhTraceAt(i)) != NULL; i++) {
        if (call->Service == FH_SVC_REG_READ32 && call->Base == regs &&
            call->Offset == 4 && call->Value == 0) reads++;
    }
    CHECK(reads == 2 && !FhTraceDropped(), "one read before and one after the wake");

    Fresh("start poll across a standstill of the machine");
    regs[1] = 0;
    HeldLeft = 1;
    Host[0].WaitHook = HeldPoll;
    Host[0].WaitHookContext = regs;
    CHECK(HsPollReg(&Hc[0], ReadPollReg, regs, 4, 3, 3, 100) == RDCU_OK &&
          Host[0].Sleeps == 3 && RdcuSvcClockMs() >= 10000,
          "a standstill in the wait leaves the register its time");
    Host[0].WaitHook = NULL;
    regs[1] = 0;

    Fresh("start poll abandons on cancel");
    Host[0].PumpPeriodMs = 10;
    Host[0].CancelAtSleep = 1;
    CHECK(HsPollReg(&Hc[0], ReadPollReg, regs, 4, 3, 3, 5) == USB_ERR_ABORTED &&
          Host[0].Parks == 0, "cancelled sleep abandons without parking");
    Host[1].Cancel = RDCU_CANCEL_GONE;
    CHECK(HsPollReg(&Hc[1], ReadPollReg, regs, 4, 0, 0, 0) == USB_ERR_NODEV &&
          Host[1].Sleeps == 0, "removal wins even when the register would match");
    NoViolation();

    Fresh("fake start segment accounting");
    Host[0].PumpPeriodMs = 10;
    FhTraceStart();
    FhAdvanceUs(5);
    RdcuSvcRegWrite32(regs, 4, 0x10);
    call = FhTraceAt(0);
    CHECK(call != NULL && call->Service == FH_SVC_REG_WRITE32 && call->Base == regs &&
          call->Offset == 4 && call->Value == 0x10 && call->TimeUs == 5,
          "register trace records offset, value and raw time");
    RdcuSvcLogLine("between register accesses");
    call = FhTraceAt(1);
    CHECK(call != NULL && call->Service == FH_SVC_LOG_LINE, "trace includes other services");
    RdcuSvcStall(30);
    RdcuSvcStall(70);
    FhRecordStartWork(4 * 4096UL, 9);
    CHECK(RdcuSvcSleep(&Host[0], 1) == RDCU_WAIT_ELAPSED, "first park resumes");
    RdcuSvcStall(10);
    FhRecordStartWork(4096, 2);
    CHECK(FhStalls == 3 && FhStartLast.StallUs == 100 &&
          FhStartLast.BytesZeroed == 4 * 4096UL && FhStartLast.MetadataOps == 9 &&
          FhStartCurrent.StallUs == 10 && FhStartCurrent.BytesZeroed == 4096 &&
          FhStartCurrent.MetadataOps == 2, "a park ends one segment and starts the next");
    CHECK(FhUnlinkUnlocked(), "unlink allowed without a lock");
    lock = HsLock(&Hc[0]);
    CHECK(!FhUnlinkUnlocked() && RdcuSvcSleep(&Host[0], 1) == RDCU_WAIT_CANCELLED &&
          Host[0].Parks == 1 && FhViolations() == 1,
          "sleep and an unlocked unlink are refused under lock");
    HsUnlock(&Hc[0], lock);
    CHECK(FhStartPeak.StallUs == 100 && FhStartPeak.BytesZeroed == 4 * 4096UL &&
          FhStartPeak.MetadataOps == 9, "largest work totals survive the park");

    Fresh("fake DMA metadata work");
    dma = RdcuSvcDmaAlloc(&Host[0], 4096, 4096, 4096, &phys);
    CHECK(dma != NULL && FhStartCurrent.MetadataOps == 2 &&
          FhStartCurrent.BytesZeroed == 0, "fresh DMA counts one slot visit and one update");
    if (dma != NULL)
        RdcuSvcDmaFree(&Host[0], dma, 4096);
    CHECK(FhStartCurrent.MetadataOps == 4, "DMA free counts one slot visit and one update");
    NoViolation();
}

int main(void)
{
    TestLock();
    TestHandles();
    TestPci();
    TestWaits();
    TestSeen();
    TestPollReg();
    TestKeptSpellings();
    printf("test_hsvc: %d checks, %d failed\n", Checks, Fails);
    return Fails != 0;
}
