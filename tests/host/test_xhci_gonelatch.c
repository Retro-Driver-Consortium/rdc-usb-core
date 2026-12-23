/*
 * test_xhci_gonelatch.c - host test of the removed latch (design record
 * 0070, section 5; questions 1445 to 1447): between the host's mark that a
 * controller is removed and the stop's quiesce clearing INITIALIZED, no
 * store made without a read of its register first reaches the controller.
 *
 * - every doorbell passes XhciWriteDoorbell (src/xhci/xhci_pci.c): with the
 *   latch clear each shape the core rings is written, at DBOFF plus four
 *   times the slot, and the poll delivery's promotion follows it
 *   (HcdSvcDoorbell); with it set none is written or followed, each counted
 *   in RemovedDoorbells: the command ring's (slot 0), a control endpoint's
 *   (DCI 1), the one rung again behind a completion and the submission's
 *   (an endpoint's DCI), a stream's (DCI and stream ID), the soft retry's
 *   (the DCI alone); a slot past MaxSlots is refused first, as before, and
 *   counted as nothing else;
 * - the latch withholds nothing else: an operational register's write and
 *   a plain register write are made as before, so the stop's own halt and
 *   mask still reach the controller;
 * - the DPC in the interval (XhciEventDpc, src/xhci/xhci_evt.c): the events
 *   the controller wrote before it went are still taken off the ring and
 *   dispatched, under the controller lock, and the drain settled; no ERDP
 *   is written, mid-drain or at its end, each counted in RemovedErdp; the
 *   interrupter is not re-armed and no reset is asked; with the latch clear
 *   the same drain publishes ERDP with Event Handler Busy at its end and
 *   re-arms;
 * - built with XHCI_FLAVOUR_QEMU (test_xhci_gonelatch_qemu), the test
 *   build's doorbell injections are asked only with the latch clear.
 *
 * xhci_pci.c and xhci_evt.c are compiled into this program by #include (a
 * path given by XHCI_PCI_C_PATH or XHCI_EVT_C_PATH replaces either, for an
 * altered copy); their outward calls are this file's. Offsets are literals
 * from xHCI 1.2, sections 5.5.2 and 5.6: ERDP at RTSOFF + 0x20 + 0x18 and
 * DB[n] at DBOFF + 4n. The adapter's setting of the latch, inside one hold
 * of the controller lock, is test_xhci_adapt's; the gate of the doorbell
 * rung again behind a completion is test_xhci_ringagain's.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>
#include "xhci.h"
#include "test_harness.h"

#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif

#include "rdcuhost.h"

#if defined(XHCI_PCI_C_PATH)
#include XHCI_PCI_C_PATH
#else
#include "xhci_pci.c"
#endif
#if defined(XHCI_EVT_C_PATH)
#include XHCI_EVT_C_PATH
#else
#include "xhci_evt.c"
#endif

/* ------------------------------------------------------------------ */
/* The modelled BAR and the host                                       */
/* ------------------------------------------------------------------ */

#define OPS        0x20UL       /* CAPLENGTH                          */
#define RTS        0x600UL      /* RTSOFF                             */
#define DBS        0x800UL      /* DBOFF                              */
#define R_ERDP     (RTS + 0x20UL + 0x18UL)
#define BAR_WORDS  0x400UL

static XHCI_EXTENSION gExt;
static ULONG bar[BAR_WORDS];

#define WLOG_MAX 64
static ULONG wlogOff[WLOG_MAX];
static ULONG wlogVal[WLOG_MAX];
static ULONG wlogCount;

static int lockHeld;
static ULONG lockPairs;
static ULONG unlockedWrites;
static ULONG readCount;
static ULONG readOffset;
static ULONG writesAtRead;
static ULONG promotionsAtRead;
static int readUnderLock;
static volatile void *readBase;
static ULONG svcDoorbells;
static ULONG svcDoorbellSlot;
static ULONG svcDoorbellValue;

RDCU_U32 RdcuSvcRegRead32(volatile void *base, RDCU_U32 offset)
{
    readCount++;
    readOffset = offset;
    writesAtRead = wlogCount;
    promotionsAtRead = svcDoorbells;
    readUnderLock = lockHeld;
    readBase = base;
    if (offset >= DBS && offset <= DBS + gExt.HcInfo.MaxSlots * XHCI_DB_STRIDE) {
        return 0;
    }
    return (offset / 4UL < BAR_WORDS) ? bar[offset / 4UL] : 0xFFFFFFFFUL;
}

void RdcuSvcRegWrite32(volatile void *base, RDCU_U32 offset, RDCU_U32 value)
{
    (void)base;
    if (wlogCount < WLOG_MAX) {
        wlogOff[wlogCount] = offset;
        wlogVal[wlogCount] = value;
    }
    wlogCount++;
    if (!lockHeld) {
        unlockedWrites++;
    }
    if (offset / 4UL < BAR_WORDS) {
        bar[offset / 4UL] = value;
    }
}

void RdcuSvcStall(RDCU_U32 us)
{
    (void)us;
}

VOID HcdSvcWaitMs(PXHCI_EXTENSION ext, ULONG milliseconds)
{
    (void)ext;
    (void)milliseconds;
}

MPSTATUS HcdSvcConfigSpace(PXHCI_EXTENSION ext, BOOLEAN read, PVOID buffer,
                           ULONG offset, ULONG length)
{
    (void)ext;
    (void)read;
    (void)buffer;
    (void)offset;
    (void)length;
    return MP_STATUS_SUCCESS;
}

/* The poll delivery's promotion and peek that follow each doorbell. */
VOID HcdSvcDoorbell(PXHCI_EXTENSION ext, ULONG slot, ULONG value)
{
    (void)ext;
    svcDoorbells++;
    svcDoorbellSlot = slot;
    svcDoorbellValue = value;
}

VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql)
{
    (void)ext;
    lockHeld = 1;
    *oldIrql = 0;
}

VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql)
{
    (void)ext;
    (void)oldIrql;
    lockHeld = 0;
    lockPairs++;
}

/* ------------------------------------------------------------------ */
/* The event ring and what the drain calls                             */
/* ------------------------------------------------------------------ */

static ULONG ringLeft;          /* events still on the fake ring        */
static ULONG dequeues;
static ULONG dequeuesUnlocked;
static ULONG settles;
static ULONG rearms;
static ULONG resetsAsked;
static ULONG erdpEhb;           /* the ehb of the last ERDP value formed */
static ULONG stray;
static ULONG lossType;
static ULONG lossCode;
static ULONG isoDispatched;
static ULONG isoVerdicts;
static ULONG isoLossVerdicts;
static ULONG placedResets;

ULONG XhciEventRingPending(const XHCI_EVENT_RING *ring)
{
    (void)ring;
    return ringLeft != 0 ? 1UL : 0UL;
}

/* A vendor-defined event (type 48, xHCI 1.2, Table 6-91): the drain counts
 * and drops it with no call of its own, so what is read here is the
 * drain's handling alone. */
ULONG XhciEventRingDequeue(PXHCI_EVENT_RING ring, XHCI_TRB *out)
{
    (void)ring;
    if (ringLeft == 0) {
        return XHCI_RING_EMPTY;
    }
    if (!lockHeld) {
        dequeuesUnlocked++;
    }
    ringLeft--;
    dequeues++;
    memset(out, 0, sizeof(*out));
    out->Control = 48UL << 10;
    if (lossType != 0) {
        if (dequeues == 1 || ringLeft == 0) {
            out->Control = XHCI_TRB_TYPE(XHCI_TRB_TYPE_TRANSFER_EVENT);
        } else if (ringLeft == 1) {
            out->Control = XHCI_TRB_TYPE(lossType);
            out->Status = lossCode << 24;
        }
    }
    return XHCI_RING_OK;
}

ULONG XhciEventRingDequeuePA(const XHCI_EVENT_RING *ring)
{
    (void)ring;
    return 0x1000UL;
}

ULONG XhciEventRingErdpValue(const XHCI_EVENT_RING *ring, ULONG ehb)
{
    (void)ring;
    erdpEhb = ehb;
    return 0x1000UL | (ehb ? 0x8UL : 0UL);
}

VOID XhciSlotDrainSettled(PXHCI_EXTENSION ext)
{
    (void)ext;
    settles++;
}

VOID XhciSlotIsoDrainVerdict(PXHCI_EXTENSION ext)
{
    CHECK_EQ(erdpEhb, 1, "verdict follows the final ERDP write");
    CHECK_EQ(lockHeld, 1, "verdict still holds the controller lock");
    isoVerdicts++;
    isoLossVerdicts += ext->IsoLossLatched;
}

ULONG XhciRearmInterrupter(PXHCI_EXTENSION ext)
{
    (void)ext;
    rearms++;
    return 1;
}

VOID XhciRequestControllerResetWhy(PXHCI_EXTENSION ext, ULONG reason,
                                   ULONG slot, ULONG extra)
{
    (void)ext;
    (void)reason;
    (void)slot;
    (void)extra;
    resetsAsked++;
}

VOID XhciRequestControllerResetPlaced(PXHCI_EXTENSION ext, ULONG reason,
                                      ULONG extra,
                                      const XHCI_RESET_REC *place)
{
    (void)ext;
    (void)reason;
    (void)extra;
    (void)place;
    placedResets++;
    if (ext->IsoFenceEnabled) {
        ext->ControllerFailed = 1;
    }
    resetsAsked++;
}

ULONG XhciTolWhyTake(PXHCI_TOL_WHY w, PULONG extra, PXHCI_RESET_REC place)
{
    (void)w;
    (void)extra;
    (void)place;
    return 0;
}

VOID XhciTolWhyStage(PXHCI_TOL_WHY w, ULONG reason, ULONG extra,
                     const XHCI_RESET_REC *place)
{
    (void)w;
    (void)reason;
    (void)extra;
    (void)place;
    resetsAsked++;
}

ULONG XhciRootHubDeferredReport(PXHCI_EXTENSION ext)
{
    (void)ext;
    return 0;
}

VOID XhciRootHubDeferredWork(PXHCI_EXTENSION ext, ULONG armMode)
{
    (void)ext;
    (void)armMode;
}

VOID XhciSlotDeferredWork(PXHCI_EXTENSION ext, ULONG armMode)
{
    (void)ext;
    (void)armMode;
}

/* Reached by no case here: each counts a stray call. */
VOID XhciRootHubPortEvent(PXHCI_EXTENSION ext, ULONG portId)
{
    (void)ext;
    (void)portId;
    stray++;
}

ULONG XhciCommandEvent(PXHCI_EXTENSION ext, const XHCI_TRB *event)
{
    (void)ext;
    (void)event;
    stray++;
    return 0;
}

ULONG XhciSlotTransferEvent(PXHCI_EXTENSION ext, const XHCI_TRB *event)
{
    (void)ext;
    (void)event;
    if (ext->IsoFenceEnabled) {
        CHECK_EQ(ext->IsoDrainPending, 1, "result is provisional during dispatch");
        isoDispatched++;
        return 0;
    }
    stray++;
    return 0;
}

VOID XhciDeviceNotificationEvent(PXHCI_EXTENSION ext, const XHCI_TRB *event)
{
    (void)ext;
    (void)event;
    stray++;
}

VOID XhciMaskInterrupts(PXHCI_EXTENSION ext)
{
    (void)ext;
    stray++;
}

ULONG XhciUnmaskInterrupts(PXHCI_EXTENSION ext)
{
    (void)ext;
    stray++;
    return 0;
}

ULONG XhciXferCodeInfo(ULONG completionCode, PXHCI_XFER_CODE info)
{
    (void)completionCode;
    (void)info;
    stray++;
    return 0;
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
}

#if defined(XHCI_FLAVOUR_QEMU)
/* The test build's injections (hcd_svc.h): counted, each answering that it
 * takes nothing, so the doorbell goes on to its write. */
static ULONG injDoorbells;
static ULONG injCmdDoorbells;

ULONG XhciTestDoorbell(PXHCI_EXTENSION ext, ULONG slot, ULONG value)
{
    (void)ext;
    (void)slot;
    (void)value;
    injDoorbells++;
    return 0;
}

ULONG XhciTestCmdDoorbell(PXHCI_EXTENSION ext)
{
    (void)ext;
    injCmdDoorbells++;
    return 0;
}

ULONG XhciTestEventTake(PXHCI_EXTENSION ext, XHCI_TRB *ev)
{
    (void)ext;
    (void)ev;
    return 0;
}

ULONG XhciTestEventSwallow(PXHCI_EXTENSION ext, const XHCI_TRB *ev)
{
    (void)ext;
    (void)ev;
    return 0;
}

VOID XhciTestEventDone(PXHCI_EXTENSION ext)
{
    (void)ext;
    stray++;
}

ULONG XhciTestPortscRead(PXHCI_EXTENSION ext, ULONG port, ULONG value)
{
    (void)ext;
    (void)port;
    stray++;
    return value;
}

ULONG XhciTestPortscWrite(PXHCI_EXTENSION ext, ULONG port, ULONG value)
{
    (void)ext;
    (void)port;
    stray++;
    return value;
}

ULONG XhciTestResetAnswer(PXHCI_EXTENSION ext, ULONG opOffset, ULONG value)
{
    (void)ext;
    (void)opOffset;
    stray++;
    return value;
}
#endif

/* ------------------------------------------------------------------ */
/* The cases                                                           */
/* ------------------------------------------------------------------ */

static void fresh(ULONG removed)
{
    memset(&gExt, 0, sizeof(gExt));
    memset(bar, 0, sizeof(bar));
    gExt.Signature = XHCI_EXTENSION_SIGNATURE;
    gExt.ResourceBase = (ULONG_PTR)bar;
    gExt.IoSpaceLength = BAR_WORDS * 4UL;
    gExt.HcInfo.OperationalOffset = OPS;
    gExt.HcInfo.RuntimeOffset = RTS;
    gExt.HcInfo.DoorbellOffset = DBS;
    gExt.HcInfo.MaxSlots = 8;
    gExt.Flags = XHCI_EXT_FLAG_INITIALIZED | XHCI_EXT_FLAG_INTERRUPTS;
    gExt.RemovedLatch = removed;
    gExt.DoorbellReadback = 1;
    wlogCount = 0;
    readCount = 0;
    lockHeld = 0;
    lockPairs = 0;
    unlockedWrites = 0;
    svcDoorbells = 0;
    svcDoorbellSlot = 0;
    svcDoorbellValue = 0;
    ringLeft = 0;
    dequeues = 0;
    dequeuesUnlocked = 0;
    settles = 0;
    rearms = 0;
    resetsAsked = 0;
    erdpEhb = 0xFFUL;
    stray = 0;
    lossType = 0;
    lossCode = 0;
    isoDispatched = 0;
    isoVerdicts = 0;
    isoLossVerdicts = 0;
    placedResets = 0;
}

/* The doorbells the core rings, by slot and value: the command ring's;
 * EP0's; an endpoint's DCI, as the submission's (HcdIoMapped), the one
 * rung again behind a completion (HcdIoRingAgainLocked) and the soft
 * retry's ring it; and a stream's, DCI 4 with stream 2 in 31:16. */
static const ULONG ringSlot[] = { 0UL, 3UL, 5UL, 5UL, 8UL };
static const ULONG ringValue[] = { 0UL, 1UL, 4UL, 4UL | (2UL << 16), 31UL };
#define RINGS (sizeof(ringSlot) / sizeof(ringSlot[0]))

/* Single-threaded fixture, models the controller lock. */
static void test_doorbell_rung(void)
{
    ULONG i;

    for (i = 0; i < RINGS; i++) {
        fresh(0);
        lockHeld = 1;
        XhciWriteDoorbell(&gExt, ringSlot[i], ringValue[i]);
        CHECK_EQ(wlogCount, 1, "latch clear: one register write");
        CHECK_EQ(wlogOff[0], DBS + 4UL * ringSlot[i], "at DB[slot]");
        CHECK_EQ(wlogVal[0], ringValue[i], "with the doorbell's value");
        if (ringSlot[i] == 0) {
            CHECK_EQ(readCount, 0, "command doorbell has no read-back");
        } else {
            CHECK_EQ(readCount, 1, "endpoint doorbell has exactly one read-back");
            CHECK_EQ(readOffset, wlogOff[0], "read-back at the written offset");
            CHECK(readBase == bar, "read-back through the same register window");
            CHECK_EQ(writesAtRead, 1, "read-back after the write");
            CHECK_EQ(promotionsAtRead, 0, "read-back before poll promotion");
            CHECK(readUnderLock, "read-back under the controller lock");
        }
        CHECK_EQ(svcDoorbells, 1, "the promotion follows it");
        CHECK(svcDoorbellSlot == ringSlot[i] &&
                  svcDoorbellValue == ringValue[i],
              "told its slot and value");
        CHECK_EQ(gExt.RemovedDoorbells, 0, "nothing withheld");
        CHECK_EQ(gExt.EndpointDoorbells[ringSlot[i]],
                 ringSlot[i] != 0 ? 1UL << (ringValue[i] & 0xFFUL) : 0,
                 "only a transfer doorbell records its Target");
    }
    fresh(0);
    gExt.DoorbellReadback = 0;
    lockHeld = 1;
    XhciWriteDoorbell(&gExt, 5, 4);
    CHECK_EQ(wlogCount, 1, "disabled read-back still writes");
    CHECK_EQ(readCount, 0, "disabled read-back does not read");
    CHECK_EQ(svcDoorbells, 1, "disabled read-back still promotes");

    fresh(0);
    lockHeld = 1;
    XhciWriteDoorbell(&gExt, 5, 0);
    XhciWriteDoorbell(&gExt, 5, 32);
    CHECK_EQ(gExt.EndpointDoorbells[5], 0, "invalid Targets record nothing");
    XhciWriteDoorbell(&gExt, 5, 4);
    XhciWriteDoorbell(&gExt, 5, 4 | (2UL << 16));
    CHECK_EQ(gExt.EndpointDoorbells[5], 1UL << 4, "streams share the DCI bit");
    gExt.RemovedLatch = 1;
    XhciWriteDoorbell(&gExt, 5, 7);
    CHECK_EQ(gExt.EndpointDoorbells[5], 1UL << 4, "withheld writes record nothing");
    gExt.RemovedLatch = 0;
    gExt.CommandTrbPA = 0x10000;
    gExt.CommandControl = (5UL << 24) | (7UL << 16) |
                          (XHCI_TRB_TYPE_STOP_EP << XHCI_TRB_TYPE_SHIFT);
    XhciWriteDoorbell(&gExt, 6, 7);
    CHECK_EQ(gExt.CommandRungDcis, 0, "another slot cannot change the witness");
    XhciWriteDoorbell(&gExt, 5, 7 | (2UL << 16));
    CHECK_EQ(gExt.CommandRungDcis, 1UL << 7,
             "a real endpoint doorbell after command issue records its DCI");
    lockHeld = 0;
}

static void test_doorbell_withheld(void)
{
    ULONG i;

    fresh(1);
    lockHeld = 1;
    for (i = 0; i < RINGS; i++) {
        XhciWriteDoorbell(&gExt, ringSlot[i], ringValue[i]);
        CHECK_EQ(wlogCount, 0, "latch set: no register written");
        CHECK_EQ(readCount, 0, "latch set: no register read");
        CHECK_EQ(svcDoorbells, 0, "no promotion");
        CHECK_EQ(gExt.RemovedDoorbells, i + 1, "each withheld counted");
    }
    CHECK_EQ(bar[(DBS + 4UL * 5UL) / 4UL], 0, "DB[5] never written");

    /* The slot's bound first, as before, counted as nothing else. */
    fresh(1);
    lockHeld = 1;
    XhciWriteDoorbell(&gExt, 9, 1);
    CHECK_EQ(wlogCount, 0, "a slot past MaxSlots: nothing written");
    CHECK_EQ(gExt.RemovedDoorbells, 0, "refused by the bound, not the latch");
    fresh(0);
    lockHeld = 1;
    XhciWriteDoorbell(&gExt, 9, 1);
    CHECK_EQ(wlogCount, 0, "latch clear: the bound still refuses");
    CHECK_EQ(readCount, 0, "a slot past MaxSlots: no read-back");

    /* The mark between two doorbells of one pass: the first written, the
     * second withheld. */
    fresh(0);
    lockHeld = 1;
    XhciWriteDoorbell(&gExt, 5, 4);
    gExt.RemovedLatch = 1;
    XhciWriteDoorbell(&gExt, 5, 4);
    CHECK_EQ(wlogCount, 1, "the doorbell before the mark only");
    CHECK_EQ(readCount, 1, "only the write before the mark is flushed");
    CHECK_EQ(gExt.RemovedDoorbells, 1, "the one after it withheld");
}

static void test_other_writes_kept(void)
{
    fresh(1);
    XhciWriteOp(&gExt, 0x00UL, 0x2UL);
    XhciWrite32(&gExt, OPS + 0x04UL, 0x8UL);
    CHECK_EQ(wlogCount, 2, "latch set: the stop's own writes still made");
    CHECK(wlogOff[0] == OPS && wlogVal[0] == 0x2UL, "USBCMD written");
    CHECK(wlogOff[1] == OPS + 0x04UL && wlogVal[1] == 0x8UL,
          "USBSTS written");
    CHECK_EQ(gExt.RemovedDoorbells + gExt.RemovedErdp, 0,
             "counted as nothing withheld");
}

static void test_dpc_in_interval(void)
{
    ULONG i;
    ULONG erdpWrites;

    /* More events than one publication's batch, so that a mid-drain ERDP
     * write is owed too. */
    fresh(1);
    ringLeft = XHCI_ERDP_PUBLISH_EVERY + 2UL;
    (void)XhciEventDpc(&gExt, TRUE);
    CHECK_EQ(dequeues, XHCI_ERDP_PUBLISH_EVERY + 2UL,
             "latch set: every event already written taken off the ring");
    CHECK_EQ(dequeuesUnlocked, 0, "under the controller lock");
    CHECK_EQ(gExt.EventsVendor, XHCI_ERDP_PUBLISH_EVERY + 2UL,
             "and dispatched");
    CHECK_EQ(settles, 1, "the drain settled at the empty ring");
    CHECK_EQ(wlogCount, 0, "no register written: no ERDP, no IMAN");
    CHECK_EQ(gExt.RemovedErdp, 2, "the mid-drain and the final ERDP withheld");
    CHECK_EQ(rearms, 0, "the interrupter not re-armed");
    CHECK_EQ(resetsAsked, 0, "no reset asked");
    CHECK_EQ(lockPairs, 1, "one hold of the lock");
    CHECK_EQ(stray, 0, "nothing else reached");

    /* The same drain on a controller not recorded removed. */
    fresh(0);
    ringLeft = XHCI_ERDP_PUBLISH_EVERY + 2UL;
    (void)XhciEventDpc(&gExt, TRUE);
    erdpWrites = 0;
    for (i = 0; i < wlogCount && i < WLOG_MAX; i++) {
        if (wlogOff[i] == R_ERDP) {
            erdpWrites++;
        }
    }
    CHECK_EQ(erdpWrites, 2, "latch clear: ERDP mid-drain and at the end");
    CHECK_EQ(bar[R_ERDP / 4UL], 0x1008UL, "the last with Event Handler Busy");
    CHECK_EQ(erdpEhb, 1, "formed with EHB for the empty ring");
    CHECK_EQ(unlockedWrites, 0, "each under the lock");
    CHECK_EQ(rearms, 1, "the interrupter re-armed");
    CHECK_EQ(gExt.RemovedErdp, 0, "nothing withheld");

    /* An empty ring in the interval: the final publication alone owed. */
    fresh(1);
    (void)XhciEventDpc(&gExt, TRUE);
    CHECK_EQ(wlogCount, 0, "latch set, nothing on the ring: no write");
    CHECK_EQ(gExt.RemovedErdp, 1, "the final ERDP withheld");
    CHECK_EQ(rearms, 0, "not re-armed");
}

#if defined(XHCI_FLAVOUR_QEMU)
/* The test build's injections come after the latch: a removed controller's
 * doorbell reaches neither, a present one's reaches the one of its kind. */
static void test_qemu_injections(void)
{
    fresh(0);
    lockHeld = 1;
    injDoorbells = 0;
    injCmdDoorbells = 0;
    XhciWriteDoorbell(&gExt, 5, 4);
    XhciWriteDoorbell(&gExt, 0, 0);
    CHECK(injDoorbells == 1 && injCmdDoorbells == 1,
          "latch clear: the endpoint's and the command's injection asked");
    CHECK_EQ(wlogCount, 2, "and both written");
    fresh(1);
    lockHeld = 1;
    injDoorbells = 0;
    injCmdDoorbells = 0;
    XhciWriteDoorbell(&gExt, 5, 4);
    XhciWriteDoorbell(&gExt, 0, 0);
    CHECK(injDoorbells == 0 && injCmdDoorbells == 0,
          "latch set: no injection asked");
    CHECK_EQ(wlogCount, 0, "nothing written");
    CHECK_EQ(gExt.RemovedDoorbells, 2, "both counted withheld");
}
#endif

static void test_iso_loss_drain(void)
{
    ULONG i;

    for (i = 0; i < 3; i++) {
        fresh(0);
        gExt.IsoFenceEnabled = 1;
        lossType = i == 2 ? XHCI_TRB_TYPE_TRANSFER_EVENT
                          : XHCI_TRB_TYPE_HOST_CONTROLLER;
        lossCode = i == 0 ? XHCI_CC_EVENT_RING_FULL : XHCI_CC_EVENT_LOST;
        ringLeft = XHCI_DPC_MAX_EVENTS + 2;
        (void)XhciEventDpc(&gExt, TRUE);
        CHECK_EQ(isoDispatched, 1, "first result reaches the device layer");
        CHECK_EQ(isoVerdicts, 0, "bounded drain holds the first result");
        CHECK_EQ(gExt.IsoDrainPending, 1, "hold survives the continuation");
        (void)XhciEventDpc(&gExt, TRUE);
        CHECK_EQ(isoDispatched, 1, "loss and surviving tail bypass TD dispatch");
        CHECK_EQ(isoVerdicts, 1, "one verdict across both passes");
        CHECK_EQ(isoLossVerdicts, 1, "loss invalidates the provisional result");
        (void)XhciEventDpc(&gExt, TRUE);
        CHECK_EQ(placedResets, 1, "only one recovery requested");
    }
}

int main(void)
{
    test_doorbell_rung();
    test_doorbell_withheld();
    test_other_writes_kept();
    test_dpc_in_interval();
    test_iso_loss_drain();
#if defined(XHCI_FLAVOUR_QEMU)
    test_qemu_injections();
#endif
    printf("test_xhci_gonelatch: %d checks, %d failures\n", checks, failures);
    return failures != 0 ? 1 : 0;
}
