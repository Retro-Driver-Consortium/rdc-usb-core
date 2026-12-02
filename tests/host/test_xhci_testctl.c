/*
 * The test build's real input, register and engine hooks (record 0082).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>
#include "xhci_core.h"
#include "xhci_hw.h"
#include "xhci_quirkctl.h"
#include "xhci_enumctl.h"
#include "xhci_cfgctl.h"

static XHCI_CORE Core;
static unsigned Checks, Failures, Leaf, Wakes, Unknowns, Drops, Latches;
static RDCU_U32 LastDrop, LastLatch, HoldMs, Now;
static unsigned Drains, Expiries, Releases, Locked, ResetRequests;
static unsigned Waits, Kicks, DrainDuringWait, HangNotes, HeldCalls;
static char Handle, Host;
static unsigned TurnCount, RateOn, RateOff, HostValues, PortReads, PortWrites;
static unsigned OpReads, OpWrites, PortEvents;
static RDCU_U32 RaiseOnTurn, CancelWord, RouteNote, ReleasedAt;
static int ClearOnTurn, FeedOnTurn;
static RDCU_U32 Portsc, Usbcmd;
static HCD_USB_DEVICE Device;
static HCD_PIPE Pipe, Stream;
static HCD_STREAMS Streams;
static XHCI_TRB TransferTrbs[8], CommandTrbs[8];
static XHCI_RING TransferRing;
static XHCI_TRANSFER Transfer;
static XHCI_TRB LastCommand, Delivered;
static ULONG Context[32], ContextOffset, StreamContext[12];
static ULONG CommandResult, ResyncResult, Doorbell;
static unsigned Commands, Doorbells, Resyncs, CycleMarks, LastWaitKick;
static int Client, StopEvent, ReplaceToken;

#define CTL ((RDCU_CTL *)&Handle)
#define HOST ((RDCU_HOST *)&Host)
#define VALUE(seq, fault, arg) (((RDCU_U32)(seq) << 24) | \
                               ((RDCU_U32)(fault) << 16) | (arg))
#define COMMAND(seq) VALUE(seq, XHCI_INJ_LOST_IRQ, 1)
#define RELEASE(seq) VALUE(seq, XHCI_INJ_RENDEZVOUS, 0)

#define CHECK(expr) do { \
    Checks++; \
    if (!(expr)) { Failures++; printf("line %d: %s\n", __LINE__, #expr); } \
} while (0)

/* Context: any, no lock taken. Only CTL is an xHCI handle in this fake. */
struct _XHCI_CORE *RdcuXhciCore(RDCU_CTL *ctl)
{
    return ctl == CTL ? &Core : RDCU_NULL;
}

/* Context: test producer or consumer. Acquires the independent leaf. */
RDCU_TOKEN RdcuSvcXhciTestLock(RDCU_HOST *host)
{
    CHECK(host == HOST && Leaf == 0);
    ++Leaf;
    return 23;
}

/* Context: test producer or consumer, matching leaf held. */
void RdcuSvcXhciTestUnlock(RDCU_HOST *host, RDCU_TOKEN token)
{
    CHECK(host == HOST && Leaf == 1 && token == 23);
    --Leaf;
}

/* Context: any, no lock, including the leaf already released. */
void RdcuSvcWakeWork(RDCU_HOST *host)
{
    CHECK(host == HOST && Leaf == 0);
    ++Wakes;
}

/* Context: exclusive start or serialized consumer with no leaf held. */
VOID XhciLogNote(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    CHECK(ext == &Core.Hc && Leaf == 0);
    if (strcmp(label, "qemu.inj.unknown") == 0) {
        ++Unknowns;
    } else if (strcmp(label, "qemu.inj.reader.lost") == 0) {
        ++Drops;
        LastDrop = value;
    } else if (strcmp(label, "qemu.inj.latched") == 0) {
        ++Latches;
        LastLatch = value;
    } else if (strcmp(label, "qemu.inj.starthold") == 0) {
        HoldMs = value;
    } else if (strcmp(label, "qemu.inj.starthold.expired") == 0) {
        CHECK(value == 1);
        Expiries++;
    } else if (strcmp(label, "qemu.inj.starthold.released") == 0) {
        Releases++;
    } else if (strcmp(label, "qemu.inj.rv.route") == 0) {
        RouteNote = value;
    } else if (strcmp(label, "qemu.inj.rv.released") == 0) {
        ReleasedAt = value & 0xFFFFUL;
    } else if (strncmp(label, "qemu.inj.", 9) != 0) {
        CHECK(0);
    }
}

/* Context: any, no lock taken in the single-threaded host fake. */
RDCU_U32 RdcuSvcAtomicXchg(volatile RDCU_U32 *word, RDCU_U32 value)
{
    RDCU_U32 old;

    old = *word;
    *word = value;
    return old;
}

/* Context: any, no lock taken in the single-threaded host fake. */
RDCU_U32 RdcuSvcAtomicAdd(volatile RDCU_U32 *word, RDCU_I32 amount)
{
    *word += amount;
    return *word;
}

/* Context: any, no lock taken. */
RDCU_U32 RdcuSvcClockMs(void)
{
    return Now;
}

/* Context: work, no controller or leaf lock held on entry. */
ULONG HcdDrainPending(struct _HCD_CONTROLLER *host)
{
    CHECK((RDCU_HOST *)host == HOST && Leaf == 0 && Locked == 0);
    CHECK(Core.Hc.Tol.Stats.Tolerance == 0);
    Drains++;
    return 1;
}

/* Context: work, no lock held on entry, takes controller lock. */
VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *token)
{
    CHECK(ext == &Core.Hc && Leaf == 0 && Locked == 0);
    Locked = 1;
    *token = 17;
}

/* Context: work with controller lock held, releases it. */
VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD token)
{
    CHECK(ext == &Core.Hc && Leaf == 0 && Locked == 1 && token == 17);
    Locked = 0;
}

/* Context: work with controller lock held, no leaf held. */
VOID XhciLogNoteLocked(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    CHECK(ext == &Core.Hc && Locked == 1 && Leaf == 0);
    if (strcmp(label, "qemu.inj.hang") == 0) {
        ++HangNotes;
    }
    (void)value;
}

/* Context: work, no lock on entry. The fake has no pending reset. */
VOID HcdSvcRequestResetWhy(PXHCI_EXTENSION ext, ULONG reason, ULONG slot,
                          ULONG port, ULONG extra)
{
    CHECK(ext == &Core.Hc && Leaf == 0 && Locked == 0);
    CHECK(reason == XHCI_WHY_INJECTED && slot == 3 && port == 0 &&
          extra == XHCI_INJ_RECYCLE_CFG);
    ResetRequests++;
}

/* Context: any, no lock taken. Uses the production elapsed-time formula. */
ULONG XhciTolElapsed(ULONG now, ULONG stamp, ULONG ticks)
{
    return now - stamp >= ticks;
}

/* Context: work, no lock held. The reader runs during each test turn. */
void RdcuSvcXhciTestWaitTurn(RDCU_HOST *host)
{
    XHCI_LOCK_WORD lock;

    CHECK(host == HOST && !Leaf && !Locked);
    ++TurnCount;
    if (TurnCount == 1 && RaiseOnTurn != 0) {
        XhciControllerLockAcquire(&Core.Hc, &lock);
        XhciTestRouteRaiseLocked(&Core, RaiseOnTurn);
        if (ClearOnTurn) {
            CHECK(XhciTestRouteClearLocked(&Core, RaiseOnTurn));
        }
        XhciControllerLockRelease(&Core.Hc, lock);
    }
    if (TurnCount == 1 && FeedOnTurn) {
        RdcuXhciTestFeed(CTL, COMMAND(4));
        RdcuXhciTestFeed(CTL, RELEASE(5));
    }
}

/* Context: work, no lock held; checks the fast reader's lifetime. */
void RdcuSvcXhciTestReadRate(RDCU_HOST *host, RDCU_BOOL fast)
{
    CHECK(host == HOST && !Leaf && !Locked);
    if (fast) {
        ++RateOn;
    } else {
        ++RateOff;
    }
}

/* Context: work, no lock held. The host receives QSTOP at its FIFO position. */
RDCU_BOOL RdcuSvcXhciTestHostValue(RDCU_HOST *host, RDCU_U32 value)
{
    CHECK(host == HOST && !Leaf && !Locked);
    CHECK(XHCI_INJ_GET_FAULT(value) == XHCI_INJ_QUERY_STOP);
    ++HostValues;
    return RDCU_TRUE;
}

/* Context: work, no lock held or taken. */
RDCU_U32 RdcuSvcWaitCancelled(RDCU_HOST *host)
{
    CHECK(host == HOST && !Leaf && !Locked);
    return CancelWord;
}

/* Context: admitted work. The injected port is selected without a lock. */
ULONG XhciReadPortsc(PXHCI_EXTENSION ext, ULONG port)
{
    CHECK(ext == &Core.Hc && !Leaf && !Locked && port == 1);
    ++PortReads;
    return Portsc;
}

/* Context: admitted work, no lock on the PED write. */
VOID XhciWritePortsc(PXHCI_EXTENSION ext, ULONG port, ULONG value)
{
    CHECK(ext == &Core.Hc && !Leaf && !Locked && port == 1);
    CHECK((value & XHCI_PORTSC_PED) != 0);
    ++PortWrites;
}

/* Context: admitted work, controller lock held. */
ULONG XhciReadOp(PXHCI_EXTENSION ext, ULONG offset)
{
    CHECK(ext == &Core.Hc && offset == XHCI_OP_USBCMD && Locked && !Leaf);
    ++OpReads;
    return Usbcmd;
}

/* Context: admitted work, controller lock held. */
VOID XhciWriteOp(PXHCI_EXTENSION ext, ULONG offset, ULONG value)
{
    CHECK(ext == &Core.Hc && offset == XHCI_OP_USBCMD && Locked && !Leaf);
    CHECK(value == (Usbcmd & ~XHCI_USBCMD_RS));
    ++OpWrites;
}

/* Context: admitted work, controller lock held. */
VOID XhciRootHubPortEvent(PXHCI_EXTENSION ext, ULONG port)
{
    CHECK(ext == &Core.Hc && port == 1 && Locked && !Leaf);
    ++PortEvents;
}

/* Context: start work, controller lock held. */
VOID HcdQuirkPublishLocked(PXHCI_EXTENSION ext, PXHCIHC_COUNTERS counters)
{
    CHECK(ext == &Core.Hc && counters == &Core.Counters && Locked && !Leaf);
}

/* Context: exclusive start, no lock. */
static void startAt(RDCU_U32 tick, RDCU_BOOL found, RDCU_U32 value)
{
    RDCU_XHCI_TEST_START input;

    input.Size = sizeof(input);
    input.InjectFound = found;
    input.InjectValue = value;
    input.StartHoldMs = 0;
    Core.Hc.Tol.Clock = tick;
    CHECK(RdcuXhciTestStart(CTL, &input) == RDCU_OK);
}

/* Context: standalone serialized test, no lock on entry. */
static void testFaults(void)
{
    RDCU_XHCI_TEST_START input = { sizeof(input), 0, 0, 4000 };
    RDCU_U32 value;
    RDCU_U32 raw;
    XHCI_LOCK_WORD lock;

    Core.Hc.Tol.Clock = 100;
    CHECK(RdcuXhciTestStart(CTL, &input) == RDCU_OK);
    CHECK(HoldMs == 3000 && RdcuXhciTestStartHeld(CTL));
    Core.Hc.Tol.Clock = 129;
    CHECK(!XhciTestExpired(&Core));
    XhciTestExpire(&Core);
    CHECK(Drains == 0 && Expiries == 0);
    Core.Hc.Tol.Clock = 130;
    CHECK(!RdcuXhciTestStartHeld(CTL) && XhciTestExpired(&Core));
    XhciTestPrePass(&Core, RDCU_FALSE);
    CHECK(XhciTestExpired(&Core) && Drains == 0);
    XhciTestPrePass(&Core, RDCU_TRUE);
    XhciTestPrePass(&Core, RDCU_TRUE);
    CHECK(!XhciTestExpired(&Core) && Drains == 1 && Expiries == 1);
    CHECK(RdcuXhciTestStart(CTL, &input) == RDCU_OK);
    Core.Hc.Tol.Clock = 160;
    CHECK(XhciTestExpired(&Core));
    XhciTestStartRelease(&Core);
    XhciTestExpire(&Core);
    CHECK(Releases == 1 && Drains == 1);

    CHECK(XhciTestArm(&Core, XHCI_INJ_LOST_IRQ, 0, 2));
    CHECK(RdcuXhciTestDropDelivery(CTL));
    CHECK(RdcuXhciTestDropDelivery(CTL));
    CHECK(!RdcuXhciTestDropDelivery(CTL));
    CHECK(PortReads == 0 && PortWrites == 0 && Doorbells == 0);
    XhciTestPass(&Core);
    CHECK(Core.TestFault.IrqDropped == 2 && !Core.TestFault.IrqArmed);
    CHECK(XhciTestArm(&Core, XHCI_INJ_LOST_IRQ, 0, XHCI_INJ_ARG_FOREVER));
    XhciTestPass(&Core);
    CHECK(RdcuXhciTestDropDelivery(CTL));
    XhciTestClear(&Core);
    CHECK(!RdcuXhciTestDropDelivery(CTL));

    CHECK(!XhciTestArm(&Core, XHCI_INJ_RESET_SLOW, 2, 1));
    CHECK(!XhciTestArm(&Core, XHCI_INJ_RESET_SLOW, 0, 0));
    CHECK(XhciTestArm(&Core, XHCI_INJ_RESET_SLOW, 0, 1));
    Now = 0xFFFFFFFDUL;
    Core.TestEngine.Hang.NoOpPA = 0x2000;
    Core.TestEngine.HangEvN = 2;
    Core.TestEngine.HangEp0Slot = 3;
    XhciTestResetWritten(&Core.Hc);
    CHECK(Core.TestEngine.Hang.NoOpPA == 0 && Core.TestEngine.HangEvN == 0);
    CHECK(Core.TestEngine.HangEp0Slot == 0);
    Now = 6;
    CHECK(XhciTestResetAnswer(&Core.Hc, XHCI_OP_USBCMD, 0) == XHCI_USBCMD_HCRST);
    Now = 7;
    CHECK(XhciTestResetAnswer(&Core.Hc, XHCI_OP_USBCMD, 0) == 0);
    CHECK(XhciTestArm(&Core, XHCI_INJ_RESET_SLOW, 1, XHCI_INJ_ARG_FOREVER));
    XhciTestResetWritten(&Core.Hc);
    Now = 0xFFFFFFFFUL;
    CHECK(XhciTestResetAnswer(&Core.Hc, XHCI_OP_USBSTS, 0) == XHCI_USBSTS_CNR);
    XhciTestClear(&Core);
    CHECK(XhciTestResetAnswer(&Core.Hc, XHCI_OP_USBSTS, 0) == 0);

    CHECK(XhciTestArm(&Core, XHCI_INJ_RETRY_ONES, 0, 1));
    XhciControllerLockAcquire(&Core.Hc, &lock);
    CHECK(XhciTestRetryOnes(&Core, 1) == 0xFFFFFFFFUL);
    CHECK(XhciTestRetryOnes(&Core, 1) == 1);
    XhciControllerLockRelease(&Core.Hc, lock);
    CHECK(XhciTestArm(&Core, XHCI_INJ_RETRY_SWEEP_BREAK, 0, 1));
    value = Core.Hc.Retry.LeaveGen;
    XhciTestSweepBreak(&Core);
    XhciTestSweepBreak(&Core);
    CHECK(Core.Hc.Retry.LeaveGen == value + 1);

    CHECK(XhciTestArm(&Core, XHCI_INJ_RETRY_FAIL, 0, 2));
    CHECK(XhciTestRetryFailNow(&Core));
    XhciTestRetryRunEnd(&Core);
    CHECK(XhciTestRetryFailNow(&Core));
    XhciTestRetryRunEnd(&Core);
    CHECK(!XhciTestRetryFailNow(&Core));
    CHECK(XhciTestArm(&Core, XHCI_INJ_RETRY_PORTSC_ONES, 2, 0));
    CHECK(XhciTestArm(&Core, XHCI_INJ_RETRY_HOLD, 0, 2));
    XhciControllerLockAcquire(&Core.Hc, &lock);
    CHECK(XhciTestRetryPortsc(&Core, 1, 7) == 7);
    CHECK(XhciTestRetryPortsc(&Core, 2, 7) == 0xFFFFFFFFUL);
    Core.Hc.Tol.Clock = 0xFFFFFFFFUL;
    CHECK(XhciTestRetryHeld(&Core));
    Core.Hc.Tol.Clock = 0;
    CHECK(XhciTestRetryHeld(&Core));
    Core.Hc.Tol.Clock = 1;
    CHECK(!XhciTestRetryHeld(&Core));
    XhciControllerLockRelease(&Core.Hc, lock);
    CHECK(XhciTestArm(&Core, XHCI_INJ_RECOVER_EARLY, 0, 0));
    XhciTestDecodeOnes(&Core, XhciTestRecoverEarlyTake(&Core));
    CHECK(XhciTestDecodeAnswer(&Core.Hc, 12) == 0xFFFFFFFFUL);
    XhciTestDecodeOnes(&Core, XhciTestRecoverEarlyTake(&Core));
    CHECK(XhciTestDecodeAnswer(&Core.Hc, 12) == 12);

    raw = XHCI_PORTSC_CCS | XHCI_PORTSC_PED | XHCI_PORTSC_PP;
    CHECK(XhciTestArm(&Core, XHCI_INJ_PED, 2, 0));
    CHECK(XhciTestPortscRead(&Core.Hc, 1, raw) == raw);
    CHECK(XhciTestPortscRead(&Core.Hc, 2, raw) ==
          ((raw & ~XHCI_PORTSC_PED) | XHCI_PORTSC_PEC));
    value = XHCI_PORTSC_PEC | XHCI_PORTSC_PR;
    CHECK(XhciTestPortscWrite(&Core.Hc, 2, value) == value);
    CHECK(XhciTestPortscRead(&Core.Hc, 2, raw) == raw);
    CHECK(XhciTestArm(&Core, XHCI_INJ_OC, 2, 0));
    CHECK(XhciTestPortscRead(&Core.Hc, 2, raw) & XHCI_PORTSC_OCA);
    CHECK(XhciTestArm(&Core, XHCI_INJ_OC_RELEASE, 0, 0));
    CHECK(!(XhciTestPortscRead(&Core.Hc, 2, raw) & XHCI_PORTSC_OCA));
    CHECK(XhciTestPortscWrite(&Core.Hc, 2, XHCI_PORTSC_PP) == XHCI_PORTSC_PP);
    CHECK(XhciTestPortscRead(&Core.Hc, 2, raw) == raw);
    CHECK(XhciTestArm(&Core, XHCI_INJ_DEAD, 0, 1));
    XhciTestPass(&Core);
    XhciControllerLockAcquire(&Core.Hc, &lock);
    CHECK(XhciTestUsbsts(&Core, 0) == 0xFFFFFFFFUL);
    XhciControllerLockRelease(&Core.Hc, lock);
    XhciTestPass(&Core);
    XhciControllerLockAcquire(&Core.Hc, &lock);
    CHECK(XhciTestUsbsts(&Core, 9) == 9);
    XhciControllerLockRelease(&Core.Hc, lock);
    Core.Hc.ControllerFailed = 1;
    CHECK(!XhciTestContainNoProof(&Core));
    Core.Hc.ControllerFailed = 0;
    CHECK(XhciTestContainNoProof(&Core));
    XhciTestPass(&Core);
    CHECK(XhciTestPciCommand(&Core, 0) & XHCI_PCI_COMMAND_BME);
    XhciTestClear(&Core);
    CHECK(!XhciTestPciCommand(&Core, 0));

    CHECK(XhciTestArm(&Core, XHCI_INJ_SET_INTERFACE, 0, 0));
    CHECK(XhciTestSetInterface(&Core, 3, &value) && value == 1);
    CHECK(!XhciTestSetInterface(&Core, 3, &value));
    CHECK(XhciTestArm(&Core, XHCI_INJ_CLEAR_HALT, 0, 2));
    CHECK(XhciTestClearHalt(&Core, 3, 4, &value) && value == HCD_CTL_NOT_SENT);
    CHECK(!XhciTestClearHalt(&Core, 3, 4, &value));
    CHECK(XhciTestArm(&Core, XHCI_INJ_ENUM_DESC, 2, 1));
    CHECK(!XhciTestEnumDesc(&Core, 1) && XhciTestEnumDesc(&Core, 2));
    CHECK(!XhciTestEnumDesc(&Core, 2));
    CHECK(XhciTestArm(&Core, XHCI_INJ_RECYCLE_CFG, 4, XHCI_INJ_RC_NOCOMPLETE | 2));
    CHECK(!XhciTestRecycleConfigure(&Core, 3, 3, &value));
    CHECK(!XhciTestRecycleConfigure(&Core, 3, 4, &value));
    CHECK(XhciTestRecycleConfigure(&Core, 3, 4, &value) && value == 0);
    CHECK(!XhciTestRecycleConfigure(&Core, 3, 4, &value));
    CHECK(ResetRequests == 1);
}


/* Context: exclusive start, no locks. */
void RdcuSvcEventInit(RDCU_HOST *host, RDCU_EVENT *ev, RDCU_U32 kind)
{
    CHECK(host == HOST && ev == &Core.TestEngine.EvDone);
    CHECK(kind == RDCU_EVENT_NOTIFICATION && Leaf == 0 && Locked == 0);
    ev->Storage[0] = 0;
}

/* Context: work, no locks. */
void RdcuSvcEventReset(RDCU_HOST *host, RDCU_EVENT *ev)
{
    CHECK(host == HOST && ev == &Core.TestEngine.EvDone);
    CHECK(Leaf == 0 && Locked == 0);
    ev->Storage[0] = 0;
}

/* Context: deferred, controller held, test leaf released. */
void RdcuSvcEventSet(RDCU_HOST *host, RDCU_EVENT *ev)
{
    CHECK(host == HOST && ev == &Core.TestEngine.EvDone);
    CHECK(Leaf == 0 && Locked == 1);
    ev->Storage[0] = 1;
}

/* Context: work in this fake, no locks. Deferred work runs in the wait. */
void RdcuSvcKick(RDCU_HOST *host)
{
    CHECK(host == HOST && Leaf == 0);
    ++Kicks;
}

/* Context: work, no locks. Cancellation is modelled ahead of the drain. */
void RdcuSvcXhciTestWaitDelivery(RDCU_HOST *host, RDCU_EVENT *ev,
                                const volatile RDCU_U32 *acked)
{
    XHCI_LOCK_WORD lock;
    XHCI_TRB trb;

    CHECK(host == HOST && ev == &Core.TestEngine.EvDone && *acked == 0);
    CHECK(ev->Storage[0] == 0 && Leaf == 0 && Locked == 0);
    CHECK(Kicks > LastWaitKick && Core.TestEngine.Ep.EvPending);
    LastWaitKick = Kicks;
    ++Waits;
    if (DrainDuringWait) {
        XhciControllerLockAcquire(&Core.Hc, &lock);
        CHECK(XhciTestEventTake(&Core.Hc, &trb));
        Delivered = trb;
        XhciTestEventDone(&Core.Hc);
        CHECK(*acked == 1 && ev->Storage[0] == 1);
        XhciControllerLockRelease(&Core.Hc, lock);
    }
}

/* Context: work, no locks. Run the actual publication and withdrawal. */
static void testDelivery(void)
{
    XHCI_LOCK_WORD lock;
    XHCI_TRB event;
    RDCU_U32 value;

    startAt(50, RDCU_FALSE, 0);
    value = VALUE(1, XHCI_INJ_HC_EVENT, 17);
    DrainDuringWait = 1;
    CHECK(XhciTestArmWork(&Core, value));
    CHECK(XHCI_TRB_GET_TYPE(Delivered.Control) == XHCI_TRB_TYPE_HOST_CONTROLLER);
    CHECK(XHCI_TRB_GET_COMPLETION(Delivered.Status) == 17);
    DrainDuringWait = 0;
    CHECK(!XhciTestArmWork(&Core, value));
    CHECK(Waits == 2 && Kicks == 2 && Leaf == 0 && Locked == 0);
    XhciControllerLockAcquire(&Core.Hc, &lock);
    CHECK(!XhciTestEventTake(&Core.Hc, &event));
    XhciControllerLockRelease(&Core.Hc, lock);
}

/* Context: controller lock held, leaf released. */
VOID XhciWriteDoorbell(PXHCI_EXTENSION ext, ULONG slot, ULONG value)
{
    CHECK(ext == &Core.Hc && slot == Device.SlotId && Locked && !Leaf);
    ++Doorbells;
    Doorbell = value;
}

/* Context: controller lock held, including while the leaf is held. */
RDCU_BOOL RdcuSvcXhciTestClientPresent(RDCU_HOST *host, RDCU_DEV *dev)
{
    CHECK(host == HOST && dev == (RDCU_DEV *)&Device && Locked);
    return Client ? RDCU_TRUE : RDCU_FALSE;
}

/* Context: controller lock held. The fixture's device keeps its handle. */
RDCU_DEV *RdcuXhciDevHandle(PHCD_USB_DEVICE dev)
{
    CHECK(dev == &Device && Locked);
    return (RDCU_DEV *)dev;
}

/* Context: controller lock held. Expose the target endpoint context. */
volatile ULONG *XhciCommonAt(PXHCI_EXTENSION ext, ULONG offset)
{
    CHECK(ext == &Core.Hc && offset == ContextOffset && Locked && !Leaf);
    return Context;
}

/* Context: serialized work, no lock. Model command completion and the
 * deferred Stopped event that can arrive before the command returns. */
ULONG HcdThreadCommandRaw(PXHCI_CORE hc, const XHCI_TRB *trb, PULONG control)
{
    XHCI_LOCK_WORD lock;
    XHCI_TRB event;

    CHECK(hc == &Core && !Locked && !Leaf);
    LastCommand = *trb;
    ++Commands;
    *control = XHCI_TRB_TYPE(XHCI_TRB_TYPE_COMMAND_COMPLETION) |
               XHCI_TRB_SLOT_ID(Device.SlotId);
    if (XHCI_TRB_GET_TYPE(trb->Control) == XHCI_TRB_TYPE_STOP_EP && StopEvent) {
        XhciInjTransferEvent(&event, 0x1010, 64, XHCI_CC_STOPPED,
                             Device.SlotId, Pipe.Dci);
        XhciControllerLockAcquire(&Core.Hc, &lock);
        CHECK(XhciTestEventSwallow(&Core.Hc, &event));
        if (ReplaceToken) {
            Transfer.Token++;
        }
        XhciControllerLockRelease(&Core.Hc, lock);
    }
    return CommandResult;
}

/* This operation is outside the paths exercised by this suite. */
ULONG XhciXferRetryHeadIs(const XHCI_TRANSFER_QUEUE *queue, ULONG token)
{
    (void)queue;
    (void)token;
    CHECK(0);
    return 0;
}

/* This operation is outside the paths exercised by this suite. */
ULONG XhciXferRetryPending(const XHCI_TRANSFER_QUEUE *queue, ULONG *token, ULONG *gen)
{
    (void)queue;
    (void)token;
    (void)gen;
    CHECK(0);
    return 0;
}

/* Context: work, no lock held. Only a valid loss records an address. */
VOID XhciLogNoteAddress(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    CHECK(ext == &Core.Hc && !Locked && !Leaf && value == 0x1010);
    CHECK(strcmp(label, "qemu.inj.bulk.lost") == 0);
}

/* Context: controller lock held. This fixture has no pending cycle. */
ULONG XhciTolMarkPending(const XHCI_TOL_MARK *mark)
{
    CHECK(mark == &Device.CycleMark && Locked && !Leaf);
    return 0;
}

/* Context: work, no lock. The hardware-side result is selected per case. */
ULONG HcdCfgQemuStreamResync(PXHCI_CORE hc, ULONG slot, ULONG dci)
{
    CHECK(hc == &Core && slot == Device.SlotId && dci == Pipe.Dci);
    CHECK(!Locked && !Leaf);
    ++Resyncs;
    return ResyncResult;
}

/* Context: command doorbell, controller held and leaf released. */
void RdcuSvcXhciTestCommandHeld(RDCU_HOST *host, RDCU_U32 slot,
                                RDCU_U32 commandPA, RDCU_U32 tick)
{
    CHECK(host == HOST && Locked == 1 && Leaf == 0);
    CHECK(slot == 3 && commandPA == 0x3000 && tick == 51);
    CHECK(HangNotes == HeldCalls + 1);
    ++HeldCalls;
}

/* Context: work, controller lock held. Record the EP0 deadline mark. */
VOID HcdTolCycleMark(PXHCI_CORE hc, PHCD_USB_DEVICE dev, ULONG reason, ULONG dci)
{
    CHECK(hc == &Core && dev == &Device && Locked && !Leaf);
    CHECK(reason == XHCI_TOL_CYCLE_REFUSED_CODE && dci == 1);
    ++CycleMarks;
}

/* Context: standalone serialized work, no lock held on entry. */
static void testEngine(void)
{
    static HCD_USB_DEVICE dev;
    static HCD_PIPE pipe;
    XHCI_TRB trbs[4];
    XHCI_RING ring;
    XHCI_TRB command;
    XHCI_LOCK_WORD lock;

    startAt(51, RDCU_FALSE, 0);
    memset(&ring, 0, sizeof(ring));
    memset(trbs, 0, sizeof(trbs));
    ring.Base = trbs;
    ring.BasePA = 0x1000;
    ring.Trbs = 4;
    trbs[1].Control = XHCI_TRB_CYCLE;
    dev.SlotId = 3;
    dev.Port = 2;
    pipe.Device = &dev;
    pipe.Dci = 4;
    pipe.StreamId = 2;
    pipe.Ring = &ring;
    Core.SlotDevice[3] = &dev;
    CHECK(XhciTestArmWork(&Core, VALUE(1, XHCI_INJ_STALE_DEQUEUE, 1)));
    XhciTestStaleArm(&Core, &dev, &pipe, 1);
    CHECK(Core.TestEngine.StaleSlot == 3 && Core.TestEngine.StaleDci == 4);
    CHECK(Core.TestEngine.StaleStream == 2);
    CHECK(Core.TestEngine.StalePa == 0x1010 && Core.TestEngine.StaleDcs == 1);
    Core.SlotDevice[3] = RDCU_NULL;
    XhciTestStaleArm(&Core, &dev, &pipe, 1);
    CHECK(Core.TestEngine.StaleSlot == 0);

    Core.SlotDevice[3] = &dev;
    CHECK(XhciTestArmWork(&Core, VALUE(2, XHCI_INJ_ADDRESS_HANG, 0)));
    memset(&command, 0, sizeof(command));
    command.Control = XHCI_TRB_TYPE(XHCI_TRB_TYPE_ADDRESS_DEVICE) |
                      XHCI_TRB_SLOT_ID(3);
    XhciTestHangCommand(&Core, &command);
    XhciTestHangSubmitted(&Core);
    XhciControllerLockAcquire(&Core.Hc, &lock);
    CHECK(!XhciTestCmdDoorbell(&Core.Hc) && HeldCalls == 0);
    XhciControllerLockRelease(&Core.Hc, lock);
    XhciTestHangCommand(&Core, &command);
    Core.Hc.CommandType = XHCI_TRB_TYPE_ADDRESS_DEVICE;
    Core.Hc.CommandControl = command.Control;
    Core.Hc.CommandTrbPA = 0x3000;
    XhciControllerLockAcquire(&Core.Hc, &lock);
    CHECK(XhciTestCmdDoorbell(&Core.Hc));
    CHECK(!XhciTestCmdDoorbell(&Core.Hc));
    CHECK(HeldCalls == 1 && HangNotes == 1);
    Core.Hc.CommandRing.Base = CommandTrbs;
    Core.Hc.CommandRing.BasePA = 0x3000;
    Core.Hc.CommandRing.Trbs = sizeof(CommandTrbs) / sizeof(CommandTrbs[0]);
    Core.Hc.CommandTrbPA += 16;
    XhciTestCmdAbortWritten(&Core.Hc);
    CHECK(Core.TestEngine.Hang.HeldPA == 0x3000 && Core.TestEngine.HangEvN == 0);
    Core.Hc.CommandTrbPA = 0x3000;
    Core.TestEngine.Hang.HeldPA = 0x3000;
    Core.TestEngine.HangEvN = 0;
    XhciTestCmdAbortWritten(&Core.Hc);
    CHECK(Core.TestEngine.Hang.HeldPA == 0 && Core.TestEngine.HangEvN != 0);
    CHECK(XhciTestEventTake(&Core.Hc, &command));
    CHECK(XHCI_TRB_GET_TYPE(command.Control) == XHCI_TRB_TYPE_COMMAND_COMPLETION);
    XhciControllerLockRelease(&Core.Hc, lock);
    Core.SlotDevice[3] = RDCU_NULL;
}


/* Context: exclusive start. The ring has one queued bulk IN TD. */
static void startBulk(void)
{
    startAt(50, RDCU_FALSE, 0);
    memset(&Device, 0, sizeof(Device));
    memset(&Pipe, 0, sizeof(Pipe));
    memset(&TransferRing, 0, sizeof(TransferRing));
    memset(TransferTrbs, 0, sizeof(TransferTrbs));
    memset(&Transfer, 0, sizeof(Transfer));
    memset(Context, 0, sizeof(Context));
    Core.Hc.Layout.MaxSlotsEn = 3;
    Core.Hc.Layout.ContextSize = 32;
    CHECK(XhciEndpointContextOffset(&Core.Hc.Layout, 3, 4,
                                    &ContextOffset) == XHCI_LAYOUT_OK);
    Context[2] = 0x1011;
    Device.SlotId = 3;
    Device.Port = 2;
    Device.Pipes[4] = &Pipe;
    Core.SlotDevice[3] = &Device;
    Pipe.Device = &Device;
    Pipe.Dci = 4;
    Pipe.TransferType = XHCI_PIPE_XFER_BULK;
    Pipe.EndpointAddress = 0x82;
    Pipe.Ring = &TransferRing;
    Pipe.Queue = &Pipe.OwnQueue;
    Pipe.Queue->Head = &Transfer;
    Pipe.Queue->Count = 1;
    TransferRing.Base = TransferTrbs;
    TransferRing.BasePA = 0x1000;
    TransferRing.Trbs = sizeof(TransferTrbs) / sizeof(TransferTrbs[0]);
    TransferTrbs[1].Status = 64;
    TransferTrbs[1].Control = XHCI_TRB_CYCLE;
    Transfer.Token = 17;
    Transfer.FirstIndex = Transfer.LastIndex = 1;
    Transfer.TrbCount = 1;
    Client = 1;
    Commands = Doorbells = Resyncs = 0;
    CommandResult = XHCI_CC_SUCCESS;
    ResyncResult = HCD_RESYNC_CLEAN;
    StopEvent = ReplaceToken = 0;
    DrainDuringWait = 1;
}

/* Context: serialized work, no locks. Feed through the FIFO dispatch. */
static void feedFault(ULONG sequence, ULONG fault, ULONG arg)
{
    Core.Hc.Tol.Clock += 10;
    RdcuXhciTestFeed(CTL, VALUE(sequence, fault, arg));
    XhciTestPrePass(&Core, RDCU_TRUE);
}

/* Context: serialized work, no lock held on entry. */
static void testBulk(void)
{
    static const ULONG faults[] = {
        XHCI_INJ_BULK_STOP, XHCI_INJ_BULK_ERROR, XHCI_INJ_BULK_SHORT
    };
    static const ULONG codes[] = {
        XHCI_CC_STOPPED, XHCI_CC_USB_TRANSACTION_ERROR, XHCI_CC_SHORT_PACKET
    };
    XHCI_TRB trb;
    XHCI_LOCK_WORD lock;
    ULONG control, code, lose, waiting;
    unsigned i, waits;

    startBulk();
    feedFault(1, XHCI_INJ_BULK_TIMEOUT, 0);
    lose = Core.TestEngine.Phase;
    CHECK(lose != 0 && Core.TestEngine.BulkLose);
    CHECK(!XhciTestWithholds(&Core, 3, 4));
    XhciTestService(&Core);
    CHECK(Core.TestEngine.Phase == lose && !Core.TestEngine.BulkLost);
    XhciControllerLockAcquire(&Core.Hc, &lock);
    XhciInjTransferEvent(&trb, 0x1010, 0, XHCI_CC_SUCCESS, 3, 5);
    CHECK(!XhciTestEventSwallow(&Core.Hc, &trb));
    XhciInjTransferEvent(&trb, 0x1010, 0, XHCI_CC_SUCCESS, 3, 4);
    CHECK(XhciTestEventSwallow(&Core.Hc, &trb));
    CHECK(XhciTestEventSwallow(&Core.Hc, &trb));
    XhciControllerLockRelease(&Core.Hc, lock);
    CHECK(Core.TestEngine.BulkLostToken == 17 && Core.TestEngine.BulkLostEvents == 2);
    XhciTestService(&Core);
    CHECK(Core.TestEngine.Phase != lose && Core.TestEngine.Phase != 0);
    XhciTestService(&Core);
    CHECK(Core.TestEngine.Ep.Slot == 3 && Core.TestEngine.BulkLose);
    CHECK(XhciTrbStopEndpoint(&trb, 3, 4, 0) == XHCI_RING_OK);
    CHECK(XhciTestCommand(&Core, &trb, &control, &code) && code == XHCI_CC_SUCCESS);
    CHECK(Commands == 1 && !Core.TestEngine.BulkLose && Core.TestEngine.Ep.Slot == 0);
    XhciTestService(&Core);
    CHECK(Core.TestEngine.Phase == 0 && Core.TestEngine.Fault == 0);

    startBulk();
    feedFault(1, XHCI_INJ_BULK_TIMEOUT, 0);
    XhciInjTransferEvent(&trb, 0x1010, 0, XHCI_CC_SUCCESS, 3, 4);
    XhciControllerLockAcquire(&Core.Hc, &lock);
    CHECK(XhciTestEventSwallow(&Core.Hc, &trb));
    XhciControllerLockRelease(&Core.Hc, lock);
    startAt(57, RDCU_FALSE, 0);
    CHECK(!Core.TestEngine.BulkLose && !Core.TestEngine.BulkLost);
    CHECK(Core.TestEngine.BulkLostToken == 0 && Core.TestEngine.BulkLostFirst == 0);
    CHECK(Core.TestEngine.BulkLostEvents == 0 && Core.TestEngine.BulkStream == 0);

    for (i = 0; i < sizeof(faults) / sizeof(faults[0]); ++i) {
        startBulk();
        Pipe.Queue->Head = NULL;
        Pipe.Queue->Count = 0;
        feedFault(1, faults[i], 0);
        waiting = Core.TestEngine.Phase;
        CHECK(waiting != 0 && waiting != lose && XhciTestWithholds(&Core, 3, 4));
        XhciTestService(&Core);
        CHECK(Core.TestEngine.Phase == waiting && Commands == 0);
        XhciControllerLockAcquire(&Core.Hc, &lock);
        CHECK(XhciTestDoorbell(&Core.Hc, 3, 4));
        CHECK(!XhciTestDoorbell(&Core.Hc, 3, 5));
        XhciControllerLockRelease(&Core.Hc, lock);
        Pipe.Queue->Head = &Transfer;
        Pipe.Queue->Count = 1;
        StopEvent = 1;
        waits = Waits;
        XhciTestService(&Core);
        CHECK(Resyncs == 1 && Waits == waits + 1);
        CHECK(XHCI_TRB_GET_TYPE(Delivered.Control) == XHCI_TRB_TYPE_TRANSFER_EVENT);
        CHECK(XHCI_TRB_GET_COMPLETION(Delivered.Status) == codes[i]);
        CHECK(Delivered.Param0 == 0x1010);
        if (faults[i] == XHCI_INJ_BULK_ERROR) {
            CHECK(Doorbells == 0 && XhciTestEpState(&Core, 3, 4, 0) == XHCI_EP_STATE_HALTED);
            CHECK(XhciTrbDisableSlot(&trb, 3) == XHCI_RING_OK);
            StopEvent = 0;
            CHECK(XhciTestCommand(&Core, &trb, &control, &code));
        } else {
            CHECK(Doorbells == 1 && Doorbell == 4);
        }
        XhciTestService(&Core);
        CHECK(Core.TestEngine.Phase == 0 && !XhciTestWithholds(&Core, 3, 4));
        if (faults[i] == XHCI_INJ_BULK_SHORT) {
            CHECK(Commands == 2 && LastCommand.Param0 == 0x1021);
            CHECK(XHCI_TRB_GET_TYPE(LastCommand.Control) == XHCI_TRB_TYPE_SET_TR_DEQUEUE);
            CHECK(XHCI_TRB_GET_RESIDUAL(Delivered.Status) == 32);
        }
    }

    startBulk();
    StopEvent = ReplaceToken = 1;
    waits = Waits;
    feedFault(1, XHCI_INJ_BULK_STOP, 0);
    XhciTestService(&Core);
    CHECK(Commands == 1 && Doorbells == 1 && Waits == waits);
    CHECK(Core.TestEngine.Ep.Abandoned == 1 && !XhciTestWithholds(&Core, 3, 4));

    startBulk();
    feedFault(1, XHCI_INJ_BULK_STOP, 0);
    waiting = Core.TestEngine.Phase;
    feedFault(2, XHCI_INJ_CLEAR, 0);
    CHECK(Core.TestEngine.Phase != waiting && Core.TestEngine.Phase != 0);
    CHECK(XhciTestWithholds(&Core, 3, 4) && Doorbells == 0);
    XhciTestService(&Core);
    CHECK(Core.TestEngine.Phase == 0 && Doorbells == 1 && Commands == 0);
    CHECK(!XhciTestWithholds(&Core, 3, 4));

    startBulk();
    ResyncResult = HCD_RESYNC_FAILED;
    waits = Waits;
    feedFault(1, XHCI_INJ_BULK_STOP, 0);
    XhciTestService(&Core);
    CHECK(Commands == 1 && Resyncs == 1 && Doorbells == 0 && Waits == waits);
    CHECK(Core.TestEngine.Phase == 0 && Core.TestEngine.Ep.Abandoned == 1);
    Core.SlotDevice[3] = NULL;
    DrainDuringWait = 0;
}

/* Context: serialized work, no lock on entry. */
static void testEndpointAndCommand(void)
{
    XHCI_TRB trb;
    XHCI_LOCK_WORD lock;
    ULONG control, code;
    unsigned waits;

    startBulk();
    Pipe.TransferType = XHCI_PIPE_XFER_INTERRUPT;
    feedFault(1, XHCI_INJ_HALT_HALTED, 1);
    waits = Waits;
    XhciTestService(&Core);
    XhciTestService(&Core);
    CHECK(Waits == waits + 1 && Commands == 1);
    CHECK(XHCI_TRB_GET_COMPLETION(Delivered.Status) == XHCI_CC_STALL);
    CHECK(XhciTestEpState(&Core, 3, 4, 0) == XHCI_EP_STATE_HALTED);
    CHECK(XhciTestEpState(&Core, 3, 5, 0) == 0);

    startBulk();
    Device.Ep0 = TransferRing;
    Device.Ep0Xfer.FirstIndex = 1;
    feedFault(1, XHCI_INJ_EP0_THREAD, 1);
    XhciControllerLockAcquire(&Core.Hc, &lock);
    XhciTestEp0Doorbell(&Core, &Device);
    CHECK(Doorbells == 0 && XhciTestEventTake(&Core.Hc, &trb));
    CHECK(XHCI_TRB_GET_COMPLETION(trb.Status) == XHCI_INJ_REFUSED_CC);
    CHECK(XHCI_TRB_GET_EP_ID(trb.Control) == 1 && trb.Param0 == 0x1010);
    XhciTestEventDone(&Core.Hc);
    XhciTestEp0Doorbell(&Core, &Device);
    XhciControllerLockRelease(&Core.Hc, lock);
    CHECK(Doorbells == 1 && Doorbell == 1);

    feedFault(2, XHCI_INJ_SELECT_CONFIG, 1);
    CHECK(!XhciTestSelectConfigure(&Core, 0, &code));
    CHECK(XhciTestSelectConfigure(&Core, 1, &code) && code == XHCI_CC_RESOURCE_ERROR);
    CHECK(!XhciTestSelectConfigure(&Core, 1, &code));

    memset(&Streams, 0, sizeof(Streams));
    Stream = Pipe;
    Stream.StreamId = 2;
    Pipe.Streams = &Streams;
    Streams.Count = 2;
    Streams.Va = StreamContext;
    Streams.Ring[2] = &TransferRing;
    Streams.Pipe[2] = &Stream;
    feedFault(3, XHCI_INJ_STOP_RACE, 1);
    CHECK(XhciTrbStopEndpoint(&trb, 3, 4, 0) == XHCI_RING_OK);
    CHECK(XhciTestCommand(&Core, &trb, &control, &code));
    CHECK(code == XHCI_CC_CONTEXT_STATE_ERROR && Commands == 1);
    CHECK(XhciTestEpState(&Core, 3, 4, XHCI_EP_STATE_STOPPED) == XHCI_EP_STATE_RUNNING);
    CHECK(XhciTestEpState(&Core, 3, 4, XHCI_EP_STATE_STOPPED) == XHCI_EP_STATE_STOPPED);

    feedFault(4, XHCI_INJ_STALE_DEQUEUE, 1);
    XhciTestStaleArm(&Core, &Device, &Stream, 1);
    CHECK(XhciStreamSetDequeueTrb(&trb, 3, 4, 2, 0x1020, 0,
                                 XHCI_STREAM_SCT_PRIMARY_TR) == XHCI_STREAM_OK);
    CHECK(XhciTestCommand(&Core, &trb, &control, &code) && code == XHCI_CC_SUCCESS);
    CHECK(Commands == 2 && LastCommand.Param0 == 0x1013 && LastCommand.Status == trb.Status);
    CHECK(!XhciTestCommand(&Core, &trb, &control, &code));

    feedFault(5, XHCI_INJ_RESTART_RACE, 1);
    feedFault(6, XHCI_INJ_REPAIR_RACE, 1);
    XhciTestRestartRace(&Core, &Device, &Pipe);
    CHECK(Doorbells == 2 && Doorbell == XhciStreamDoorbell(4, 2));
    XhciTestRepairRace(&Core, &Device, &Pipe);
    CHECK(Doorbells == 3 && Doorbell == XhciStreamDoorbell(4, 2));
    XhciTestRestartRace(&Core, &Device, &Pipe);
    XhciTestRepairRace(&Core, &Device, &Pipe);
    CHECK(Doorbells == 3);

    /* A record 0080 stream grant takes precedence over a short injection's
     * synthetic dequeue. The Stop can run, but no Set TR Dequeue may follow. */
    Pipe.StreamContract = 1;
    StreamContext[8] = 0x1011;
    Commands = Doorbells = 0;
    waits = Waits;
    feedFault(7, XHCI_INJ_BULK_SHORT, 0);
    XhciTestService(&Core);
    CHECK(Commands == 1 && XHCI_TRB_GET_TYPE(LastCommand.Control) == XHCI_TRB_TYPE_STOP_EP);
    CHECK(Waits == waits && Core.TestEngine.Ep.Abandoned == 1);
    CHECK(Doorbells == 1 && !XhciTestWithholds(&Core, 3, 4));
    startBulk();
    CHECK(XhciTestArmWork(&Core, VALUE(1, XHCI_INJ_DEVICE_HANG, XHCI_INJ_HG_BIT7)));
    CHECK(!Core.TestEngine.Hang.Armed);
    XhciTestHangLate(&Core, &Device);
    CHECK(Core.TestEngine.Hang.Armed && Core.TestEngine.Hang.Port == Device.Port);
    XhciTestHangPortGone(&Core, Device.Port + 1);
    CHECK(Core.TestEngine.Hang.Fault == XHCI_INJ_DEVICE_HANG);
    XhciTestHangPortGone(&Core, Device.Port);
    CHECK(!Core.TestEngine.Hang.Fault);

    CHECK(XhciTestArmWork(&Core, VALUE(2, XHCI_INJ_EP0_HANG,
                                       XHCI_INJ_HG_BIT7 | (XHCI_INJ_OUT_MARK << 4))));
    XhciControllerLockAcquire(&Core.Hc, &lock);
    XhciTestEp0Doorbell(&Core, &Device);
    XhciControllerLockRelease(&Core.Hc, lock);
    CHECK(Doorbells == 0 && Core.TestEngine.Hang.MarkSlot == Device.SlotId);
    XhciTestWaitLook(&Core, &Device);
    CHECK(CycleMarks == 0);
    Core.Hc.Tol.Clock = Core.TestEngine.Hang.MarkTick;
    XhciTestWaitLook(&Core, &Device);
    XhciTestWaitLook(&Core, &Device);
    CHECK(CycleMarks == 1 && Core.TestEngine.Hang.MarkSlot == 0);
    Core.SlotDevice[3] = NULL;
    DrainDuringWait = 0;
}

/* Context: serialized work, no lock on entry. Uses the actual pre-pass
 * and rendezvous, with concurrent routes and reader input between turns. */
static void testPrePass(void)
{
    static const RDCU_U32 routes[] = {
        HCD_LEAVE_STOP, HCD_LEAVE_REMOVE, HCD_LEAVE_POWER,
        HCD_LEAVE_DIRECT, HCD_LEAVE_SHUT, HCD_LEAVE_QSTOP
    };
    XHCI_LOCK_WORD lock;
    unsigned i;
    unsigned waits;

    startAt(0, RDCU_FALSE, 0);
    Core.Hc.HcInfoStatus = XHCI_HC_OK;
    Core.Hc.Flags = XHCI_EXT_FLAG_STARTED | XHCI_EXT_FLAG_INITIALIZED;
    Core.Hc.Tol.Clock = 10;
    Usbcmd = XHCI_USBCMD_RS;
    waits = Waits;
    RdcuXhciTestFeed(CTL, VALUE(1, XHCI_INJ_HCH, 0));
    RdcuXhciTestFeed(CTL, VALUE(2, XHCI_INJ_HC_EVENT, 1));
    RdcuXhciTestFeed(CTL, VALUE(3, XHCI_INJ_QUERY_STOP, 0));
    XhciTestPrePass(&Core, RDCU_FALSE);
    CHECK(OpReads == 0 && OpWrites == 0 && Waits == waits && HostValues == 1);
    RdcuXhciTestFeed(CTL, VALUE(4, XHCI_INJ_HCH, 0));
    XhciTestPrePass(&Core, RDCU_TRUE);
    CHECK(OpReads == 1 && OpWrites == 1);
    CHECK(PortReads == 0 && PortWrites == 0 && PortEvents == 0);
    Core.Hc.HcInfo.MaxPorts = 1;
    Core.Hc.PortMap.PortCount = 1;
    Core.Hc.PortMap.Class[0] = XHCI_PORT_CLASS_USB2_ONLY;
    Portsc = XHCI_PORTSC_CCS | XHCI_PORTSC_PED | XHCI_PORTSC_PP;
    RdcuXhciTestFeed(CTL, VALUE(7, XHCI_INJ_PED, 0));
    XhciTestPrePass(&Core, RDCU_TRUE);
    CHECK(PortReads == 2 && PortWrites == 1 && PortEvents == 1);
    CHECK((XhciTestPortscRead(&Core.Hc, 1, Portsc) & XHCI_PORTSC_PED) == 0);
    RdcuXhciTestFeed(CTL, VALUE(8, XHCI_INJ_OC, 0));
    XhciTestPrePass(&Core, RDCU_TRUE);
    CHECK(PortReads == 3 && PortWrites == 1 && PortEvents == 2);
    CHECK(XhciTestPortscRead(&Core.Hc, 1, Portsc) & XHCI_PORTSC_OCA);
    CHECK(RdcuXhciTestPswStep(CTL, RDCU_TRUE, VALUE(5, XHCI_INJ_PSW_STEP, 2)) == 2);
    CHECK(RdcuXhciTestPswStep(CTL, RDCU_FALSE, VALUE(5, XHCI_INJ_PSW_STEP, 2)) == 0);
    RdcuXhciTestStreamStart(CTL, RDCU_TRUE,
                          VALUE(6, XHCI_INJ_STREAM_UNTRUSTED, XHCI_INJ_SU_RESYNC_OFF));
    CHECK(Core.TestFault.ResyncOff == 1);
    Core.Hc.Quirk.Mode[XHCI_QK_DEQ_AVOID] = XHCI_QK_MODE_LISTED;
    RdcuXhciTestStreamStart(CTL, RDCU_TRUE,
                          VALUE(9, XHCI_INJ_STREAM_UNTRUSTED, XHCI_INJ_SU_FLAG));
    CHECK(Core.StreamSetDeqUntrusted && Core.Counters.StreamDeqUntrusted);
    Core.TestFault.ResyncOff = 0;

    Core.Hc.RecoveryRequested = 1;
    for (i = 0; i < sizeof(routes)/sizeof(routes[0]); ++i) {
        startAt(0, RDCU_FALSE, 0);
        Core.Hc.Tol.Clock = 10;
        TurnCount = 0;
        RouteNote = 0;
        RaiseOnTurn = routes[i];
        ClearOnTurn = 1;
        RdcuXhciTestFeed(CTL, VALUE(3, XHCI_INJ_RENDEZVOUS, XHCI_INJ_RV_RECOVERY));
        XhciTestPrePass(&Core, RDCU_TRUE);
        CHECK(TurnCount == 1 && ReleasedAt == 1 && RouteNote == routes[i]);
        CHECK(Core.TestRoutes.Standing == 0);
    }
    RaiseOnTurn = 0;
    ClearOnTurn = 0;
    startAt(0, RDCU_FALSE, 0);
    Core.Hc.Tol.Clock = 10;
    XhciControllerLockAcquire(&Core.Hc, &lock);
    XhciTestRouteRaiseLocked(&Core, HCD_LEAVE_POWER);
    XhciTestRouteRaiseLocked(&Core, HCD_LEAVE_POWER);
    CHECK(!XhciTestRouteClearLocked(&Core, HCD_LEAVE_POWER));
    XhciTestRouteRaiseLocked(&Core, HCD_LEAVE_DIRECT);
    XhciTestRouteRaiseLocked(&Core, HCD_LEAVE_DIRECT);
    CHECK(!XhciTestRouteClearLocked(&Core, HCD_LEAVE_DIRECT));
    XhciControllerLockRelease(&Core.Hc, lock);
    TurnCount = 0;
    RdcuXhciTestFeed(CTL, VALUE(3, XHCI_INJ_RENDEZVOUS, XHCI_INJ_RV_RECOVERY));
    XhciTestPrePass(&Core, RDCU_TRUE);
    CHECK(TurnCount == 0 && ReleasedAt == 0 &&
          RouteNote == (HCD_LEAVE_POWER | HCD_LEAVE_DIRECT));
    XhciControllerLockAcquire(&Core.Hc, &lock);
    CHECK(XhciTestRouteClearLocked(&Core, HCD_LEAVE_POWER));
    CHECK(XhciTestRouteClearLocked(&Core, HCD_LEAVE_DIRECT));
    XhciControllerLockRelease(&Core.Hc, lock);

    RdcuXhciTestFeed(CTL, VALUE(4, XHCI_INJ_RENDEZVOUS, XHCI_INJ_RV_RECOVERY));
    XhciTestPrePass(&Core, RDCU_FALSE);
    CHECK(TurnCount == 0 && Core.TestInput.RvPoint == XHCI_INJ_RV_RECOVERY);
    CancelWord = RDCU_CANCEL_STOPPING;
    XhciTestPrePass(&Core, RDCU_TRUE);
    CHECK(TurnCount == 0 && ReleasedAt == 0 && RouteNote == 0);
    CancelWord = RDCU_CANCEL_NONE;

    startAt(0, RDCU_FALSE, 0);
    Core.Hc.Tol.Clock = 10;
    TurnCount = 0;
    FeedOnTurn = 1;
    RdcuXhciTestFeed(CTL, VALUE(3, XHCI_INJ_RENDEZVOUS, XHCI_INJ_RV_RECOVERY));
    XhciTestPrePass(&Core, RDCU_TRUE);
    CHECK(TurnCount == 1 && ReleasedAt == 1 && Core.TestInput.Count == 0);
    FeedOnTurn = 0;

    TurnCount = 0;
    RdcuXhciTestFeed(CTL, VALUE(6, XHCI_INJ_RENDEZVOUS, XHCI_INJ_RV_RECOVERY));
    XhciTestPrePass(&Core, RDCU_TRUE);
    CHECK(TurnCount == 600 && ReleasedAt == 600 && Core.TestInput.RvPoint == 0);
    CHECK(RateOn == RateOff && RateOn == 10 && !Leaf && !Locked);
    RdcuXhciTestFeed(CTL, VALUE(7, XHCI_INJ_RENDEZVOUS, XHCI_INJ_RV_CANCEL));
    XhciTestPrePass(&Core, RDCU_TRUE);
    CHECK(Core.TestInput.RvPoint == XHCI_INJ_RV_CANCEL);
    RdcuXhciTestFeed(CTL, VALUE(8, XHCI_INJ_CLEAR, 0));
    XhciTestPrePass(&Core, RDCU_TRUE);
    CHECK(Core.TestInput.RvPoint == 0 && Core.TestInput.RvSeq == 0);
}

/* Context: standalone producer/consumer test sequence, no lock. */
static ULONG TimerDelivery;
static ULONG TimerRuns;
static ULONG TimerLocked;

RDCU_TOKEN HcdTimerLock(PVOID host)
{
    CHECK(host == HOST && TimerLocked == 0);
    TimerLocked = 1;
    return 1;
}

VOID HcdTimerUnlock(PVOID host, RDCU_TOKEN token)
{
    CHECK(host == HOST && token == 1 && TimerLocked == 1);
    TimerLocked = 0;
}

void RdcuSvcDeferAt(RDCU_HOST *host, RDCU_U32 ms)
{
    CHECK(host == HOST && TimerLocked == 0);
    (void)ms;
    TimerDelivery++;
}

static VOID fakeWatchdog(PVOID owner, PVOID context)
{
    CHECK(owner == &Core && context != NULL && TimerLocked == 0);
    TimerRuns++;
    CHECK(XhciTimerArmWatchdog(&Core.Timers, 50, NULL, 0, fakeWatchdog,
                               NULL, NULL) == XHCI_TIMER_ARM_MUTED);
}

static void testCommandTimerMute(void)
{
    XHCI_TIMER *watchdog;
    ULONG asks;

    startBulk();
    XhciTimersOpen(&Core.Timers, HOST, &Core, 10);
    watchdog = &Core.Timers.Timer[XHCI_TIMER_WATCHDOG];
    TimerDelivery = TimerRuns = TimerLocked = 0;
    CHECK(XhciTimerArmWatchdog(&Core.Timers, 50, NULL, 0, fakeWatchdog,
                               NULL, NULL) == XHCI_TIMER_ARM_MADE);
    asks = TimerDelivery;
    feedFault(1, XHCI_INJ_CMD_TIMER_MUTE, 0);
    CHECK(Core.Timers.WatchdogMute);
    CHECK(XhciTimerArmWatchdog(&Core.Timers, 20, NULL, 0, fakeWatchdog,
                               NULL, NULL) == XHCI_TIMER_ARM_MUTED);
    CHECK(watchdog->Armed && watchdog->Arms == 1 && watchdog->Refused == 0);
    CHECK(Core.Timers.WatchdogMutedArms == 1 && TimerDelivery == asks);
    feedFault(2, XHCI_INJ_BULK_STOP, 0);
    XhciTestService(&Core);
    CHECK(Commands == 1 && Core.Timers.WatchdogMute);
    Now += 50;
    XhciTimersRun(&Core.Timers);
    CHECK(TimerRuns == 1 && !watchdog->Armed && watchdog->Arms == 1);
    CHECK(Core.Timers.WatchdogMutedArms == 2 && TimerDelivery == asks);
    feedFault(3, XHCI_INJ_CLEAR, 0);
    CHECK(!Core.Timers.WatchdogMute && !watchdog->Armed);
    CHECK(XhciTimerArmWatchdog(&Core.Timers, 50, NULL, 0, fakeWatchdog,
                               NULL, NULL) == XHCI_TIMER_ARM_MADE);
    CHECK(watchdog->Armed && watchdog->Arms == 2 && TimerDelivery == asks + 1);
}

int main(void)
{
    RDCU_XHCI_TEST_START input;
    RDCU_U32 remaining;
    RDCU_U32 value;
    unsigned wakes;
    unsigned i;

    Core.Host = HOST;
    XhciTimersOpen(&Core.Timers, HOST, &Core, 10);
    memset(&input, 0, sizeof(input));
    CHECK(RdcuXhciTestStart(CTL, RDCU_NULL) == RDCU_E_PARAM);
    CHECK(RdcuXhciTestStart(CTL, &input) == RDCU_E_PARAM);
    input.Size = sizeof(input);
    CHECK(RdcuXhciTestStart(RDCU_NULL, &input) == RDCU_E_REFUSED);
    RdcuXhciTestFeed(RDCU_NULL, COMMAND(1));
    remaining = XHCI_TEST_PASS_MAX;
    value = 0;
    CHECK(!RdcuXhciTestDropDelivery(RDCU_NULL));
    CHECK(!RdcuXhciTestStartHeld(RDCU_NULL));
    CHECK(Wakes == 0 && Latches == 0 && Leaf == 0);

    startAt(40, RDCU_TRUE, COMMAND(1));
    CHECK(Latches == 1 && LastLatch == COMMAND(1));
    RdcuXhciTestFeed(CTL, COMMAND(1));
    /* A failed read is not fed. The same later successful read stays deduped. */
    RdcuXhciTestFeed(CTL, COMMAND(1));
    RdcuXhciTestFeed(CTL, VALUE(2, 0xFE, 0));
    RdcuXhciTestFeed(CTL, COMMAND(3));
    CHECK(Wakes == 3);
    Core.Hc.Tol.Clock = 49;
    CHECK(!XhciTestTake(&Core, &remaining, &value));
    CHECK(remaining == XHCI_TEST_PASS_MAX && value == 0);
    Core.Hc.Tol.Clock = 50;
    CHECK(XhciTestTake(&Core, &remaining, &value));
    CHECK(value == COMMAND(3) && Unknowns == 1 && remaining == 5);
    CHECK(!XhciTestTake(&Core, &remaining, &value));

    startAt(100, RDCU_FALSE, 0);
    CHECK(LastLatch == 0xFFFFFFFFUL);
    for (i = 1; i <= 10; ++i) {
        RdcuXhciTestFeed(CTL, COMMAND(i));
    }
    remaining = XHCI_TEST_PASS_MAX;
    Core.Hc.Tol.Clock = 110;
    for (i = 3; i <= 10; ++i) {
        CHECK(XhciTestTake(&Core, &remaining, &value) && value == COMMAND(i));
    }
    CHECK(remaining == 0);
    RdcuXhciTestFeed(CTL, COMMAND(11));
    CHECK(!XhciTestTake(&Core, &remaining, &value) && value == COMMAND(10));
    CHECK(Drops == 1 && LastDrop == 2);
    remaining = XHCI_TEST_PASS_MAX;
    CHECK(XhciTestTake(&Core, &remaining, &value) && value == COMMAND(11));
    CHECK(!XhciTestTake(&Core, &remaining, &value) && Drops == 1);

    RdcuXhciTestFeed(CTL, COMMAND(12));
    RdcuXhciTestFeed(CTL, RELEASE(13));
    RdcuXhciTestFeed(CTL, VALUE(14, XHCI_INJ_RENDEZVOUS, 1));
    CHECK(!XhciTestRelease(&Core, 13, &value) && value == COMMAND(11));
    RdcuXhciTestFeed(CTL, RELEASE(15));
    RdcuXhciTestFeed(CTL, COMMAND(15));
    RdcuXhciTestFeed(CTL, COMMAND(16));
    CHECK(XhciTestRelease(&Core, 13, &value) && value == RELEASE(15));
    CHECK(XhciTestTake(&Core, &remaining, &value) && value == COMMAND(16));
    CHECK(!XhciTestTake(&Core, &remaining, &value));

    RdcuXhciTestFeed(CTL, COMMAND(17));
    wakes = Wakes;
    startAt(0xFFFFFFFFUL, RDCU_FALSE, 0);
    Core.Hc.Tol.Clock = 0;
    remaining = XHCI_TEST_PASS_MAX;
    CHECK(!XhciTestTake(&Core, &remaining, &value));
    RdcuXhciTestFeed(CTL, 0);
    CHECK(Wakes == wakes + 1);
    RdcuXhciTestFeed(CTL, COMMAND(17));
    CHECK(Wakes == wakes + 2);
    CHECK(XhciTestTake(&Core, &remaining, &value) && value == COMMAND(17));
    CHECK(remaining == XHCI_TEST_PASS_MAX - 2);
    CHECK(!XhciTestTake(&Core, &remaining, &value) && Leaf == 0);

    testFaults();
    testDelivery();
    testEngine();
    testBulk();
    testEndpointAndCommand();
    testPrePass();

    testCommandTimerMute();
    printf("test_xhci_testctl: %u checks, %u failures\n", Checks, Failures);
    return Failures ? 1 : 0;
}
