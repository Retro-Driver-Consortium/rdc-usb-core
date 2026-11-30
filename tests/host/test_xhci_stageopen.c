/*
 * test_xhci_stageopen.c - host test of the xHCI core's staging open, drain,
 * readings and close (src/xhci/xhci_staging.c, XhciStageOpen,
 * XhciStageOpenPool, XhciStageOpenEnd, XhciStageDrain, XhciStageNotes and
 * XhciStageClose; design record 0047, slice 8), on test_xhci_dmakeep.c's
 * fake host: the start's words cleared and the queues emptied; staging off
 * leaving admission closed with no pool; the pool's slabs up to the
 * budget, a shortfall counted and a refused table taken as no slab, the
 * control slab; admission opened only with a window and the control slab;
 * the drain closing admission, cancelling the retry under the staging
 * lock and waiting out the core's deferred obligations, the timer and every
 * owner; the close detaching the slabs under the staging lock and freeing
 * them, the table and the control slab outside it. Since design record
 * 0058, step 5: every block asked of the contract's RdcuSvcDmaAlloc with the
 * host's handle, a page's alignment and staging's boundary; a pipe's
 * blocks (a bulk pipe's records' block and its own slab reserve, a control
 * or interrupt pipe's page, an isochronous pipe's shares), a failed open's
 * cleanup, the streams' block and the pool's slabs each given back once
 * through RdcuSvcDmaFree, with its size, while the controller is not
 * pinned, and none once the retention has pinned it.
 *
 * The file under test is included by XHCI_STAGING_C_PATH when it is
 * defined, so that an altered copy can be built in its place.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* Staging's file and its pure half are built here, in this unit, so that
 * Open Watcom's notes on the candidate as it stands (a comment opened
 * inside a comment, the list header's unused static functions) are left
 * out of this test's warnings, as they are compiled nowhere else on that
 * compiler. */
#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif
#if defined(XHCI_STAGING_C_PATH)
#include XHCI_STAGING_C_PATH
#else
#include "../../src/xhci/xhci_staging.c"
#endif
#include "../../src/xhci/xhci_stage.c"
#include "../../src/xhci/hcd_svc.h"

static int Fails;
static const char *Case = "";

#define CHECK(cond, what) \
    do { if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The fake host ------------------------------------------------- */

static XHCI_CORE Core;
static int HostToken;           /* the host handle the core names */
static ULONG Kicks;
static ULONG Queued;
static ULONG InsertRefused;
static ULONG StageHeld;
static ULONG StagePairs;
#if defined(XHCI_FLAVOUR_QEMU)
static ULONG HoldArmed;
static ULONG HoldArmRefused;
static ULONG HoldDischarge;
static ULONG HeldAtPublication;
#endif
static ULONG TestPublish;
static ULONG Published;
static HCD_USB_DEVICE Device;
static HCD_PIPE Pipe;
static HCD_XFER Record;
static ULONG Keeps;
static ULONG KeepHost;          /* the handle each notice named was ours */
static ULONG KeepSawPin;        /* the pin set when the host was told */
static ULONG KeepSawClosed;     /* admission closed when the host was told */
static ULONG KeepAfterKick;     /* the kick (when made) came before the notice */
static ULONG LockHeld;
static ULONG KeepUnderLock;
static ULONG Stray;             /* a stub of the rest of staging reached */

void RdcuSvcDmaKeep(RDCU_HOST *host)
{
    Keeps++;
    if (host == (RDCU_HOST *)&HostToken) {
        KeepHost++;
    }
    if (Core.CommonBufferPinned == 1) {
        KeepSawPin++;
    }
    if (Core.StageClosed == 1) {
        KeepSawClosed++;
    }
    if (Kicks != 0) {
        KeepAfterKick++;
    }
    if (LockHeld) {
        KeepUnderLock++;
    }
}


void RdcuSvcKick(RDCU_HOST *host)
{
    CHECK(host == (RDCU_HOST *)&HostToken, "the kick names the host");
    CHECK(StageHeld && Core.StagePending, "publish a pending pass under the lock");
    Kicks++;
    if (Queued) {
        InsertRefused++;
    }
    Queued = 1;
}

RDCU_U32 RdcuSvcAtomicXchg(volatile RDCU_U32 *p, RDCU_U32 value)
{
    RDCU_U32 old;

    old = *p;
    *p = value;
    return old;
}

RDCU_U32 RdcuSvcAtomicAdd(volatile RDCU_U32 *p, RDCU_I32 delta)
{
    *p += (RDCU_U32)delta;
    return *p;
}

/* ---- The rest of staging's calls: never reached by a retention ------ */


VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql)
{
    (void)ext;
    *oldIrql = 0;
    LockHeld = 1;
    Stray++;
}

VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql)
{
    (void)ext;
    (void)oldIrql;
    LockHeld = 0;
    Stray++;
}



/* The copies' calls, the core's since design record 0047, slice 4: the
 * host's mapping of a client's buffer, the time-stamp count and the
 * isochronous block. */
RDCU_STATUS RdcuSvcXbufMap(RDCU_HOST *host, RDCU_XFER *xfer,
                           RDCU_SIZE offset, RDCU_SIZE length, void **va)
{
    (void)host;
    (void)xfer;
    (void)offset;
    (void)length;
    *va = NULL;
    Stray++;
    return RDCU_E_BUSY;
}

void RdcuSvcXbufUnmap(RDCU_HOST *host, RDCU_XFER *xfer, void *va)
{
    (void)host;
    (void)xfer;
    (void)va;
    Stray++;
}

VOID HcdTscRead(PULONG lo, PULONG hi)
{
    *lo = 0;
    *hi = 0;
    Stray++;
}

PUSBPORT_ISO_TRANSFER XhciXferIsoBlockAt(PVOID base, ULONG index,
                                         ULONG stride)
{
    (void)base;
    (void)index;
    (void)stride;
    Stray++;
    return NULL;
}

VOID XhciXferIsoFinalise(PXHCI_TRANSFER transfer)
{
    (void)transfer;
    Stray++;
}

VOID XhciStageRetryArmLocked(PXHCI_CORE hc, ULONG ms)
{
    (void)hc;
    (void)ms;
    Stray++;
}

ULONG HcdTolNow(struct _HCD_CONTROLLER *hc)
{
    (void)hc;
    Stray++;
    return 0;
}

VOID HcdIoMapped(PXHCI_CORE hc, PHCD_XFER x, ULONG ok)
{
    (void)hc;
    if (!TestPublish) {
        Stray++;
        return;
    }
    CHECK(!StageHeld && !LockHeld, "publication runs without locks");
    CHECK(Core.StageOwners != 0, "publication retains its owner");
    CHECK(x == &Record && (!ok || x->StageState != HCD_STAGE_S_NONE),
          "publication names the staged transfer");
    Published++;
#if defined(XHCI_FLAVOUR_QEMU)
    HeldAtPublication = (ULONG)Core.StageOwners;
#endif
}

VOID HcdIoDeferred(struct _HCD_CONTROLLER *hc)
{
    (void)hc;
    if (!TestPublish) {
        Stray++;
        return;
    }
    CHECK(!StageHeld && !LockHeld, "copy completion runs without locks");
    CHECK(Core.StageOwners != 0, "copy completion retains its owner");
    Published++;
#if defined(XHCI_FLAVOUR_QEMU)
    HeldAtPublication = (ULONG)Core.StageOwners;
    if (Core.StageHoldPoint == HCD_STAGE_HOLD_DPC) {
        CHECK(Core.StageHeld, "the deferred hold owns its whole continuation");
    }
#endif
}

#if defined(XHCI_FLAVOUR_QEMU)
ULONG XhciTestContainNoProof(PXHCI_CORE hc)
{
    (void)hc;
    Stray++;
    return 0;
}

ULONG XhciStageHoldArmLocked(PXHCI_CORE hc)
{
    CHECK(StageHeld && hc->StageOwners != 0, "hold armed with an owner and lock");
    if (HoldArmRefused) {
        hc->StageHoldPhase = HCD_STAGE_HOLD_SPENT;
        hc->StageHoldX = NULL;
        hc->StageOwners--;
        return 0;
    }
    HoldArmed = 1;
    return 1;
}

/* The timer fake delivers the poll's continuation. The timer suite uses
 * the real timer table and tests how the poll gets here. */
static void release_hold(void)
{
    PHCD_XFER x;

    CHECK(HoldArmed && Core.StageClosed, "the poll can discharge during drain");
    HoldArmed = 0;
    x = Core.StageHoldX;
    Core.StageHoldX = NULL;
    Core.StageHoldPhase = HCD_STAGE_HOLD_SPENT;
    hcdStageHoldLetGo(&Core, Core.StageHoldPoint, x, 1, ++Core.StagePassNo);
    HoldDischarge++;
}
#endif

/* ---- Staging's open, drain and close's host, recorded -------------- */

static ULONG Notes;
static ULONG LastNoteValue;
static const char *LastNote;
static ULONG PoolAllocs, PoolFrees, PoolFailNext;
static PVOID PoolFreed;
static HCD_STAGE_SLAB SlabTable[64];
static ULONG DmaAllocs, DmaFrees, DmaFreeUnderStage, DmaAllocLeft;
static ULONG Ticks, CancelsLocked, Cancels, RunningFinishesAt;
static UCHAR Blocks[66][16];
static ULONG BlockBytes[66];
static ULONG BlockFreed[66];
static ULONG DmaArgFaults;      /* a block asked or given back amiss */

void *RdcuSvcMemAlloc(RDCU_SIZE bytes)
{
    PoolAllocs++;
    if (PoolFailNext || bytes > sizeof(SlabTable)) {
        return NULL;
    }
    return (PVOID)SlabTable;
}
VOID XhciMemFree(PVOID p)
{
    PoolFrees++;
    PoolFreed = p;
}
/* The contract's DMA blocks (design record 0058, step 5): each asked with
 * the host's handle, a page's alignment and staging's boundary, and given
 * back once, with its size; a slab's size where only slabs are asked. */
static ULONG SlabsOnly;

void *RdcuSvcDmaAlloc(RDCU_HOST *host, RDCU_SIZE size, RDCU_SIZE align,
                      RDCU_SIZE boundary, RDCU_DEVADDR *devaddr)
{
    if (host != (RDCU_HOST *)&HostToken || align != RDCU_PAGE_SIZE ||
        boundary != 0x80000000UL || size == 0 || size > boundary ||
        (SlabsOnly && size != XHCI_STAGE_SLAB)) {
        DmaArgFaults++;
    }
    if (DmaAllocLeft == 0 || DmaAllocs >= 66) {
        *devaddr = 0;
        return NULL;
    }
    DmaAllocLeft--;
    BlockBytes[DmaAllocs] = (ULONG)size;
    BlockFreed[DmaAllocs] = 0;
    *devaddr = (RDCU_DEVADDR)(0x10000UL + DmaAllocs * 0x1000UL);
    return (void *)Blocks[DmaAllocs++];
}
void RdcuSvcDmaFree(RDCU_HOST *host, void *p, RDCU_SIZE size)
{
    ULONG i;

    if (host != (RDCU_HOST *)&HostToken) {
        DmaArgFaults++;
    }
    for (i = 0; i < DmaAllocs; i++) {
        if (p == (void *)Blocks[i]) {
            break;
        }
    }
    if (i == DmaAllocs || BlockFreed[i] || BlockBytes[i] != (ULONG)size) {
        DmaArgFaults++;
    } else {
        BlockFreed[i] = 1;
    }
    DmaFrees++;
    if (StageHeld) {
        DmaFreeUnderStage++;
    }
}
VOID XhciLogNote(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)ext;
    Notes++;
    LastNote = label;
    LastNoteValue = value;
}
RDCU_TOKEN RdcuSvcStageLock(RDCU_HOST *host)
{
    CHECK(host == (RDCU_HOST *)&HostToken, "the staging lock names the host");
    CHECK(!StageHeld, "the staging lock not taken twice");
    StageHeld = 1;
    return (RDCU_TOKEN)7;
}
void RdcuSvcStageUnlock(RDCU_HOST *host, RDCU_TOKEN token)
{
    (void)host;
    CHECK(StageHeld && token == (RDCU_TOKEN)7, "the staging lock let go with its token");
    StageHeld = 0;
    StagePairs++;
}
VOID XhciStageRetryCancelLocked(PXHCI_CORE hc)
{
    (void)hc;
    Cancels++;
    if (StageHeld) {
        CancelsLocked++;
    }
}
/* A queued kick or due hold is pumped, without entering work again. */
static void run_deferred(void)
{
    Queued = 0;
    XhciStageRun(&Core);
}

VOID HcdIoWaitTick(struct _HCD_CONTROLLER *hc)
{
    (void)hc;
    CHECK(!StageHeld && !LockHeld, "drain waits outside locks");
    Ticks++;
    if (Ticks > 20) {
        printf("FAIL %s: a wait that never ends\n", Case);
        exit(1);
    }
    if (RunningFinishesAt && Ticks == RunningFinishesAt) {
        Core.StageRunning = 0;
    }
#if defined(XHCI_FLAVOUR_QEMU)
    if (HoldArmed) {
        release_hold();
        return;
    }
#endif
    if (Queued) {
        run_deferred();
    } else if (Core.StageOwners != 0) {
        Core.StageOwners--;
    } else if (Core.StageTimerSet != 0) {
        Core.StageTimerSet--;
    }
}

/* ---- The cases ------------------------------------------------------ */

static void reset(void)
{
    memset(&Core, 0, sizeof(Core));
    Core.Host = &HostToken;
    Stray = 0;
    StageHeld = StagePairs = 0;
    Notes = 0;
    LastNote = NULL;
    PoolAllocs = PoolFrees = PoolFailNext = 0;
    PoolFreed = NULL;
    memset(SlabTable, 0, sizeof(SlabTable));
    DmaAllocs = DmaFrees = DmaFreeUnderStage = 0;
    DmaAllocLeft = 1000;
    DmaArgFaults = 0;
    SlabsOnly = 1;
    memset(BlockBytes, 0, sizeof(BlockBytes));
    memset(BlockFreed, 0, sizeof(BlockFreed));
    Ticks = CancelsLocked = Cancels = RunningFinishesAt = 0;
    Kicks = Queued = InsertRefused = Published = TestPublish = 0;
#if defined(XHCI_FLAVOUR_QEMU)
    HoldArmed = HoldArmRefused = HoldDischarge = HeldAtPublication = 0;
    Core.StageOptions.QemuPool = HCD_STAGE_QEMU_POOL_NONE;
#endif
    InitializeListHead(&Core.StageQueue);
    InitializeListHead(&Core.StageCopyQueue);
    InitializeListHead(&Core.DoneList);
    memset(&Device, 0, sizeof(Device));
    memset(&Pipe, 0, sizeof(Pipe));
    memset(&Record, 0, sizeof(Record));
    Pipe.Device = &Device;
    Record.Pipe = &Pipe;
}

static void test_open(void)
{
    Case = "staging off";
    reset();
    Core.StageMapFails = 5;
    Core.StageWaits = 3;
    Core.StageSlabsHigh = 9;
    Core.StageClosed = 0;
    CHECK(XhciStageOpen(&Core) == 0, "off");
    CHECK(Core.StageMapFails == 0 && Core.StageWaits == 0 && Core.StageSlabsHigh == 0, "the start's words cleared");
    CHECK(Core.StageRetryMs == HCD_STAGE_RETRY_FIRST_MS, "the retry at its first period");
    CHECK(IsListEmpty(&Core.StageQueue) && IsListEmpty(&Core.StageCopyQueue), "the queues empty");
    CHECK(Core.StageClosed == 1, "admission left closed");
    CHECK(Notes != 0 && LastNoteValue == 0, "no slab noted");
    CHECK(PoolAllocs == 0 && DmaAllocs == 0, "no pool");

    Case = "staging on: the pool";
    reset();
    Core.Staging = 1;
    Core.StageClosed = 1;
    Core.StageOptions.StagePoolFound = 1;
    Core.StageOptions.StagePoolValue = 4;
    CHECK(XhciStageOpen(&Core) == 1, "on");
    CHECK(Core.StageClosed == 1, "admission still closed");
    XhciStageOpenPool(&Core);
    CHECK(PoolAllocs == 1 && Core.StageSlabs == SlabTable, "the slab table");
    CHECK(Core.StageSlabCount == XhciStagePoolSlabs(1, 4) && Core.StageSlabsFree == Core.StageSlabCount,
          "every slab granted, all free");
    CHECK(Core.StageSlabsShort == 0, "no shortfall");
    CHECK(SlabTable[0].Va == (PUCHAR)Blocks[0] && SlabTable[0].Pa == 0x10000UL &&
          SlabTable[0].State == HCD_STAGE_SLAB_FREE, "a slab's addresses and state");
    CHECK(Core.StageCtlVa == (PUCHAR)Blocks[Core.StageSlabCount], "the control slab after them");
    CHECK(XhciStageOpenEnd(&Core, 4) == RDCU_OK, "opened");
    CHECK(Core.StageClosed == 0, "admission open");

    Case = "a pool granted in part";
    reset();
    Core.Staging = 1;
    Core.StageOptions.StagePoolFound = 1;
    Core.StageOptions.StagePoolValue = 4;
    DmaAllocLeft = 2;
    CHECK(XhciStageOpen(&Core) == 1, "on");
    XhciStageOpenPool(&Core);
    CHECK(Core.StageSlabCount == 2 && Core.StageSlabsShort == XhciStagePoolSlabs(1, 4) - 2, "two slabs, the rest short");
    CHECK(Core.StageCtlVa == NULL, "no control slab left");
    Core.StageClosed = 1;
    CHECK(XhciStageOpenEnd(&Core, 4) == RDCU_E_NOMEM, "refused without the control slab");
    CHECK(Core.StageClosed == 1, "admission left closed");

    Case = "the slab table refused";
    reset();
    Core.Staging = 1;
    Core.StageOptions.StagePoolFound = 1;
    Core.StageOptions.StagePoolValue = 4;
    PoolFailNext = 1;
    (VOID)XhciStageOpen(&Core);
    XhciStageOpenPool(&Core);
    CHECK(Core.StageSlabs == NULL && Core.StageSlabCount == 0, "no slab");
    CHECK(Core.StageSlabsShort == XhciStagePoolSlabs(1, 4), "every slab short");
    CHECK(DmaAllocs == 1 && Core.StageCtlVa != NULL, "the control slab still");

    Case = "no window";
    reset();
    Core.Staging = 1;
    Core.StageClosed = 1;
    (VOID)XhciStageOpen(&Core);
    XhciStageOpenPool(&Core);
    CHECK(XhciStageOpenEnd(&Core, 0) == RDCU_E_NOMEM, "refused with no window");
    CHECK(Core.StageClosed == 1, "admission left closed");
}

static void test_drain(void)
{
    Case = "drain joins a queued pass, timer and processor owners";
    reset();
    HcdStageCloseAdmission(&Core);
    Core.StageTimerSet = 1;
    Core.StageOwners = 3;
    XhciStageDrain(&Core);
    CHECK(Core.StageClosed == 1 && Core.StageDeferredClosed == 1, "drain closed");
    CHECK(Cancels == 1 && CancelsLocked == 1, "retry cancelled under staging lock");
    CHECK(Ticks == 5, "queued pass, timer and owners waited out");
    CHECK(!Queued && !Core.StagePending && !Core.StageTimerSet && !Core.StageOwners,
          "everything joined");

    Case = "stop during a running pass";
    reset();
    Core.StageRunning = 1;
    RunningFinishesAt = 3;
    XhciStageDrain(&Core);
    CHECK(Ticks == 3 && !Core.StageRunning, "stop waits out the running pass");

    Case = "drain waits for an owner after its pass";
    reset();
    Core.StageOwners = 3;
    XhciStageDrain(&Core);
    CHECK(Ticks == 3 && Core.StageOwners == 0, "copy and publication owners joined");

    Case = "stop kicks a waiter after cancelling its retry";
    reset();
    TestPublish = 1;
    Record.StageState = HCD_STAGE_S_WAITING;
    InsertTailList(&Core.StageQueue, &Record.Link);
    XhciStageDrain(&Core);
    CHECK(CancelsLocked == 1 && Kicks == 1 && Ticks == 1,
          "the wait pumps the pass the drain requested");
    CHECK(Published == 1 && IsListEmpty(&Core.StageQueue) &&
          Record.Status == XHCI_USBD_STATUS_DEV_NOT_RESPONDING,
          "a waiting record ends before the drain returns");

    Case = "an empty drain does not ask a closed host to pump";
    reset();
    XhciStageDrain(&Core);
    {
        RDCU_TOKEN token;
        token = RdcuSvcStageLock((RDCU_HOST *)Core.Host);
        hcdStageKickLocked(&Core);
        RdcuSvcStageUnlock((RDCU_HOST *)Core.Host, token);
    }
    CHECK(Ticks == 0 && Core.StageClosed && !Kicks, "no kick after drain");
}

/* The former DPC retained one queue count if insertion reported an
 * already queued DPC. The count did not include the failed insertion.
 * After dequeue, a new insertion owed a separate pass. */
static void test_deferred(void)
{
    RDCU_TOKEN token;
    ULONG oldOutstanding;
    ULONG oldPasses;

    Case = "queued insertion coalesces, including a host refusal";
    reset();
    Queued = 1;                 /* an unrelated host DPC is already queued */
    token = RdcuSvcStageLock((RDCU_HOST *)Core.Host);
    hcdStageKickLocked(&Core);
    hcdStageKickLocked(&Core);
    RdcuSvcStageUnlock((RDCU_HOST *)Core.Host, token);
    oldOutstanding = 0;
    oldOutstanding++;           /* count the first insert */
    oldOutstanding++;           /* count the second before inserting */
    oldOutstanding--;           /* the second insert reports already queued */
    CHECK(Kicks == 1 && InsertRefused == 1 && Core.StagePending == oldOutstanding,
          "one stage obligation, as with a refused second insertion");
    oldPasses = oldOutstanding;
    run_deferred();
    CHECK(Core.StagePassNo == oldPasses && !Core.StagePending,
          "the queued host run serves the one pass");
    run_deferred();
    CHECK(Core.StagePassNo == oldPasses, "the next run has no stage work");
}

#if defined(XHCI_FLAVOUR_QEMU)
static void test_holds(void)
{
    ULONG points[] = {HCD_STAGE_HOLD_DPC, HCD_STAGE_HOLD_WAITING,
                      HCD_STAGE_HOLD_FILLING, HCD_STAGE_HOLD_READY,
                      HCD_STAGE_HOLD_DRAINING, HCD_STAGE_HOLD_COPY};
    RDCU_TOKEN token;
    ULONG i;
    PHCD_XFER x;

    for (i = 0; i < sizeof(points) / sizeof(points[0]); i++) {
        Case = "stop with a test hold";
        reset();
        TestPublish = 1;
        Core.StageHoldPoint = points[i];
        x = &Record;
        switch (points[i]) {
        case HCD_STAGE_HOLD_DPC:
            hcdStageRequest(&Core);
            run_deferred();
            CHECK(Core.StageHeld && !Core.StageRunning && !Core.StagePending,
                  "the old DPC's one parked count is a held pass");
            hcdStageRequest(&Core);
            run_deferred();
            CHECK(Core.StageHeld && !Core.StagePending && Core.StagePassNo == 1,
                  "a later kick executes without discharging the parked pass");
            x->In = 1;
            x->Engine = 1;
            x->StageState = HCD_STAGE_S_COPY_PENDING;
            InsertTailList(&Core.StageCopyQueue, &x->Link);
            break;
        case HCD_STAGE_HOLD_READY:
        case HCD_STAGE_HOLD_FILLING:
            x->StageState = points[i] == HCD_STAGE_HOLD_READY ?
                HCD_STAGE_S_READY : HCD_STAGE_S_FILLING;
            Core.StagePassBusy = 1;
            Core.StageOwners = 1;
            CHECK(hcdStageHoldTake(&Core, points[i], x), "hold owns a publication");
            break;
        case HCD_STAGE_HOLD_DRAINING:
            CHECK(hcdStageHoldTake(&Core, points[i], x), "hold owns a copy-out");
            break;
        default:
            token = RdcuSvcStageLock((RDCU_HOST *)Core.Host);
            CHECK(hcdStageHoldsLocked(&Core, points[i], x), "queue hold armed");
            RdcuSvcStageUnlock((RDCU_HOST *)Core.Host, token);
            break;
        }
        XhciStageDrain(&Core);
        CHECK(HoldDischarge == 1 && !Core.StageHeld && !Core.StageOwners &&
              !Core.StagePassBusy && !Core.StagePending, "one complete discharge");
        if (points[i] == HCD_STAGE_HOLD_DPC || points[i] == HCD_STAGE_HOLD_FILLING ||
            points[i] == HCD_STAGE_HOLD_READY || points[i] == HCD_STAGE_HOLD_DRAINING) {
            CHECK(Published == 1 && HeldAtPublication != 0,
                  "publish or retire exactly once before dropping the hold");
        }
    }

    Case = "a refused DPC hold runs its pass";
    reset();
    Core.StageHoldPoint = HCD_STAGE_HOLD_DPC;
    HoldArmRefused = 1;
    hcdStageRequest(&Core);
    run_deferred();
    CHECK(Core.StagePassNo == 1 && !Core.StageHeld && !Core.StageOwners,
          "no count remains when the hold timer refuses the arm");
}
#endif

static void test_close(void)
{
    Case = "the readings";
    reset();
    XhciStageNotes(&Core);
    CHECK(Notes >= 17, "staging's readings");

    Case = "the close";
    reset();
    Core.Staging = 1;
    Core.StageOptions.StagePoolFound = 1;
    Core.StageOptions.StagePoolValue = 4;
    (VOID)XhciStageOpen(&Core);
    XhciStageOpenPool(&Core);
    DmaFrees = 0;
    XhciStageClose(&Core);
    CHECK(StagePairs == 1, "one hold of the staging lock");
    CHECK(Core.StageSlabs == NULL && Core.StageSlabCount == 0 && Core.StageSlabsFree == 0, "the pool detached");
    CHECK(DmaFrees == XhciStagePoolSlabs(1, 4) + 1, "every slab and the control slab freed");
    CHECK(DmaFreeUnderStage == 0, "freed outside the staging lock");
    CHECK(PoolFrees == 1 && PoolFreed == (PVOID)SlabTable, "the table freed");
    CHECK(Core.StageCtlVa == NULL, "the control slab gone");

    Case = "a close with no pool";
    reset();
    XhciStageClose(&Core);
    CHECK(DmaFrees == 0 && PoolFrees == 1 && PoolFreed == NULL, "nothing to free but a NULL table");

    Case = "a close after the retention";
    reset();
    Core.Staging = 1;
    Core.StageOptions.StagePoolFound = 1;
    Core.StageOptions.StagePoolValue = 4;
    (VOID)XhciStageOpen(&Core);
    XhciStageOpenPool(&Core);
    HcdSvcDmaNotStopped(&Core.Hc);
    XhciStageClose(&Core);
    CHECK(Keeps == 1, "the host told once");
    CHECK(DmaFrees == 0, "no slab and no control slab given back");
    CHECK(Core.StageSlabs == NULL && Core.StageSlabCount == 0 && Core.StageCtlVa == NULL,
          "the pool detached all the same");
    CHECK(PoolFrees == 1 && PoolFreed == (PVOID)SlabTable, "the table, plain memory, freed");
    CHECK(DmaArgFaults == 0, "every block asked as the contract has it");
}

/* The pipes and streams the frees are read on. */
static HCD_PIPE PipeA;
static HCD_STREAMS StreamsA;
static HCD_PIPE StreamPipes[3];

static void pipe_init(PHCD_PIPE p, ULONG type, ULONG xfers)
{
    memset(p, 0, sizeof(*p));
    p->TransferType = type;
    p->XferCount = xfers;
    p->IsoMaxPackets = 8;
    p->Ep.MaxEsitPayload = 1024;
}

/* Every block asked so far given back exactly once. */
static ULONG all_freed(void)
{
    ULONG i;

    for (i = 0; i < DmaAllocs; i++) {
        if (!BlockFreed[i]) {
            return 0;
        }
    }
    return 1;
}

static void frees_reset(ULONG pinned)
{
    reset();
    SlabsOnly = 0;
    Core.Staging = 1;
    Core.CommonBufferPinned = pinned;
}

static void test_frees(void)
{
    ULONG pinned;
    ULONG id;

    for (pinned = 0; pinned < 2; pinned++) {
        Case = pinned ? "a bulk pipe closed after the retention" : "a bulk pipe opened and closed";
        frees_reset(pinned);
        pipe_init(&PipeA, XHCI_PIPE_XFER_BULK, 4);
        CHECK(HcdStagePipeOpen(&Core, &PipeA) == XHCI_USBD_STATUS_SUCCESS, "opened");
        CHECK(DmaAllocs == 2 && BlockBytes[0] == XhciStagePages(4 * XHCI_STAGE_SMALL) &&
              BlockBytes[1] == XHCI_STAGE_SLAB, "the records' block, then its own slab");
        HcdStagePipeClose(&Core, &PipeA);
        CHECK(DmaFrees == (pinned ? 0UL : 2UL), "both given back, or none once pinned");
        CHECK(pinned || all_freed(), "each once, with its size");
        CHECK(PipeA.StageVa == NULL && PipeA.ReserveOwnVa == NULL, "the pipe's words cleared");
        CHECK(DmaArgFaults == 0, "every block asked and given back as the contract has it");

        Case = pinned ? "an interrupt pipe closed after the retention" : "an interrupt pipe opened and closed";
        frees_reset(pinned);
        pipe_init(&PipeA, XHCI_PIPE_XFER_INTERRUPT, 2);
        CHECK(HcdStagePipeOpen(&Core, &PipeA) == XHCI_USBD_STATUS_SUCCESS, "opened");
        CHECK(DmaAllocs == 1 && BlockBytes[0] == XhciStagePages(XHCI_STAGE_PAGE + 2 * XHCI_STAGE_SMALL),
              "the page and the records' buffers, one block");
        HcdStagePipeClose(&Core, &PipeA);
        CHECK(DmaFrees == (pinned ? 0UL : 1UL), "given back, or not once pinned");
        CHECK(pinned || all_freed(), "once, with its size");
        CHECK(DmaArgFaults == 0, "as the contract has it");

        Case = pinned ? "an isochronous pipe closed after the retention" : "an isochronous pipe opened and closed";
        frees_reset(pinned);
        pipe_init(&PipeA, XHCI_PIPE_XFER_ISOCH, 3);
        CHECK(HcdStagePipeOpen(&Core, &PipeA) == XHCI_USBD_STATUS_SUCCESS, "opened");
        CHECK(DmaAllocs == 1 && BlockBytes[0] == XhciStagePages(3 * XhciStageIsoShare(8, 1024)),
              "the shares, one block");
        HcdStagePipeClose(&Core, &PipeA);
        CHECK(DmaFrees == (pinned ? 0UL : 1UL), "given back, or not once pinned");
        CHECK(pinned || all_freed(), "once, with its size");
        CHECK(DmaArgFaults == 0, "as the contract has it");

        Case = pinned ? "a failed open after the retention" : "a failed open's cleanup";
        frees_reset(pinned);
        DmaAllocLeft = 1;
        pipe_init(&PipeA, XHCI_PIPE_XFER_BULK, 4);
        CHECK(HcdStagePipeOpen(&Core, &PipeA) == HCD_USBD_NO_MEMORY, "refused: no slab of its own, no pool");
        CHECK(DmaAllocs == 1, "the records' block alone given");
        CHECK(DmaFrees == (pinned ? 0UL : 1UL), "the records' block given back, or not once pinned");
        CHECK(pinned || all_freed(), "once, with its size");
        CHECK(Core.StageNoReserve == 1, "counted");
        CHECK(DmaArgFaults == 0, "as the contract has it");

        Case = pinned ? "streams closed after the retention" : "streams opened and closed";
        frees_reset(pinned);
        memset(&StreamsA, 0, sizeof(StreamsA));
        StreamsA.Count = 3;
        for (id = 1; id <= 3; id++) {
            pipe_init(&StreamPipes[id - 1], XHCI_PIPE_XFER_BULK, HCD_STREAM_XFERS);
            StreamsA.Pipe[id] = &StreamPipes[id - 1];
        }
        CHECK(HcdStageStreamsOpen(&Core, &StreamsA) == 1, "opened");
        CHECK(DmaAllocs == 1 && BlockBytes[0] ==
              XhciStagePages(3 * XHCI_STAGE_PAGE + 3 * HCD_STREAM_XFERS * XHCI_STAGE_SMALL),
              "every stream's page and buffers, one block");
        HcdStageStreamsClose(&Core, &StreamsA);
        CHECK(DmaFrees == (pinned ? 0UL : 1UL), "given back, or not once pinned");
        CHECK(pinned || all_freed(), "once, with its size");
        CHECK(StreamsA.StageVa == NULL, "the block's word cleared");
        CHECK(DmaArgFaults == 0, "as the contract has it");
    }

    Case = "staging off: no block";
    reset();
    pipe_init(&PipeA, XHCI_PIPE_XFER_BULK, 4);
    CHECK(HcdStagePipeOpen(&Core, &PipeA) == XHCI_USBD_STATUS_SUCCESS, "opened");
    HcdStagePipeClose(&Core, &PipeA);
    CHECK(DmaAllocs == 0 && DmaFrees == 0, "none asked, none given back");
}

int main(void)
{
    test_open();
    test_drain();
    test_deferred();
#if defined(XHCI_FLAVOUR_QEMU)
    test_holds();
#endif
    test_close();
    test_frees();
    CHECK(Stray == 0, "nothing else reached");
    printf("test_xhci_stageopen: %d failure(s)\n", Fails);
    return Fails ? 1 : 0;
}
