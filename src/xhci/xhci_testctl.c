/*
 * xhci_testctl.c - the test build's controller state (design record 0082).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#if defined(XHCI_FLAVOUR_QEMU)
#include "xhci_core.h"
#include "xhci_hw.h"
#include "xhci_dbg.h"
#include "xhci_enumctl.h"
#include "xhci_cfgctl.h"
#include "xhci_xfer.h"
#include "xhci_quirkctl.h"
#include "hcd_svc.h"

#define XHCI_TEST_READ_TICKS 10UL
#define XHCI_TEST_START_HOLD_MAX 3000UL

/* An endpoint fault's phase (serialized work). */
#define XHCI_TEST_PHASE_IDLE      0UL  /* ready to inject while one is left  */
#define XHCI_TEST_PHASE_ANSWERING 1UL  /* until the answers end              */
#define XHCI_TEST_PHASE_STALE     2UL  /* until the stale halt is read       */
#define XHCI_TEST_PHASE_GONE      3UL  /* until the device leaves            */
#define XHCI_TEST_PHASE_BULK_WAIT 4UL  /* a bulk doorbell withheld,
                                      * until a TD sits behind it          */
#define XHCI_TEST_PHASE_BULK_HELD 5UL  /* BULK_TIMEOUT: until the driver's
                                      * own stop ends the withholding      */
#define XHCI_TEST_PHASE_BULK_CLEAR 6UL /* CLEAR met a withholding: the next
                                      * pass gives the doorbells back      */
#define XHCI_TEST_PHASE_BULK_LOSE 7UL  /* BULK_TIMEOUT: until a TD's
                                      * completion is lost                 */

/* Tolerance ticks allowed for the driver to settle an answered fault. */
#define XHCI_TEST_SETTLE_TICKS 50UL

static VOID xhciTestClearFault(PXHCI_CORE hc);
static VOID xhciTestResetHang(PXHCI_EXTENSION ext);
static VOID xhciTestClearEngine(PXHCI_CORE hc);
static VOID xhciTestDisarmEndpoint(PXHCI_CORE hc);
static ULONG xhciTestBulkLoseEvent(PXHCI_CORE hc, const XHCI_TRB *ev);
static ULONG xhciTestBulkFire(PXHCI_CORE hc);
static VOID xhciTestBulkRelease(PXHCI_CORE hc);

/* Context: any, lock-free. The tolerance clock is a wrapping word. */
static RDCU_U32 xhciTestTolNow(PXHCI_CORE hc)
{
    return *(volatile RDCU_U32 *)&hc->Hc.Tol.Clock;
}

/* Context: exclusive lifecycle work, no contract lock. Old producers and
 * consumers have joined before the new epoch, so no leaf hold is needed. */
RDCU_STATUS RdcuXhciTestStart(RDCU_CTL *ctl, const RDCU_XHCI_TEST_START *in)
{
    PXHCI_CORE hc;
    XHCI_TEST_INPUT *input;
    RDCU_U32 holdMs;
    RDCU_U32 holdUntil;
    XHCI_LOCK_WORD lock;

    if (in == RDCU_NULL || in->Size < sizeof(*in)) {
        return RDCU_E_PARAM;
    }
    hc = RdcuXhciCore(ctl);
    if (hc == RDCU_NULL) {
        return RDCU_E_REFUSED;
    }

    xhciTestClearFault(hc);
    xhciTestClearEngine(hc);
    /* The old loss watch belongs to the previous slot lifetime. */
    XhciControllerLockAcquire(&hc->Hc, &lock);
    hc->TestEngine.BulkLose = 0;
    hc->TestEngine.BulkLost = 0;
    hc->TestEngine.BulkLostToken = 0;
    hc->TestEngine.BulkLostFirst = 0;
    hc->TestEngine.BulkLostEvents = 0;
    hc->TestEngine.BulkStream = 0;
    XhciControllerLockRelease(&hc->Hc, lock);
    XhciInjEpClear(&hc->TestEngine.Ep);
    RdcuSvcEventInit((RDCU_HOST *)hc->Host, &hc->TestEngine.EvDone,
                     RDCU_EVENT_NOTIFICATION);
    hc->TestEngine.EvAcked = 0;
    hc->TestInput.RvPoint = 0;
    hc->TestInput.RvReached = 0;
    hc->TestInput.RvSeq = 0;
    hc->TestEngine.Fault = 0;
    hc->TestEngine.Left = 0;
    hc->TestEngine.Port = 0;
    hc->TestEngine.Phase = XHCI_TEST_PHASE_IDLE;
    hc->TestEngine.Since = 0;
    hc->TestEngine.WaitNoted = 0;
    hc->TestEngine.Dev = NULL;
    hc->TestEngine.Slot = 0;
    hc->TestEngine.Dci = 0;
    hc->TestEngine.OwnCmd = 0;
    input = &hc->TestInput;
    XhciInjTriggerStart(&input->Trigger, in->InjectFound, in->InjectValue);
    input->ReadAt = xhciTestTolNow(hc);
    input->Head = 0;
    input->Count = 0;
    input->Lost = 0;
    input->LostNoted = 0;
    input->Last = 0;
    input->LastValid = RDCU_FALSE;
    input->Open = RDCU_FALSE;
    XhciLogNote(&hc->Hc, "qemu.inj.latched",
                in->InjectFound ? in->InjectValue : 0xFFFFFFFFUL);
    holdMs = in->StartHoldMs;
    if (holdMs > XHCI_TEST_START_HOLD_MAX) {
        holdMs = XHCI_TEST_START_HOLD_MAX;
    }
    holdUntil = 0;
    if (holdMs != 0) {
        holdUntil = xhciTestTolNow(hc) +
                    (holdMs + XHCI_TOL_TICK_MS - 1UL) / XHCI_TOL_TICK_MS;
    }
    (VOID)RdcuSvcAtomicXchg(&hc->TestFault.StartHoldTicks, holdUntil);
    hc->TestFault.IrqNoted = hc->TestFault.IrqDropped;
    XhciLogNote(&hc->Hc, "qemu.inj.starthold", holdMs);
    return RDCU_OK;
}

/* Context: test producer, no lock on entry. Wake only after releasing the
 * leaf, because the consumer may immediately take it on another processor. */
void RdcuXhciTestFeed(RDCU_CTL *ctl, RDCU_U32 value)
{
    PXHCI_CORE hc;
    XHCI_TEST_INPUT *input;
    RDCU_HOST *host;
    RDCU_TOKEN token;

    hc = RdcuXhciCore(ctl);
    if (hc == RDCU_NULL) {
        return;
    }
    host = (RDCU_HOST *)hc->Host;
    input = &hc->TestInput;
    token = RdcuSvcXhciTestLock(host);
    if (input->LastValid && value == input->Last) {
        RdcuSvcXhciTestUnlock(host, token);
        return;
    }
    input->Last = value;
    input->LastValid = RDCU_TRUE;
    if (input->Count == XHCI_TEST_FIFO_DEPTH) {
        input->Head = (input->Head + 1) % XHCI_TEST_FIFO_DEPTH;
        input->Count--;
        input->Lost++;
    }
    input->Queue[(input->Head + input->Count) % XHCI_TEST_FIFO_DEPTH] = value;
    input->Count++;
    RdcuSvcXhciTestUnlock(host, token);
    RdcuSvcWakeWork(host);
}

/* Context: serialized consumer, no lock on entry. Takes the leaf for the
 * FIFO only and returns its drop count when it cannot take another value. */
static RDCU_BOOL xhciTestQueueTake(RDCU_HOST *host, XHCI_TEST_INPUT *input,
                                  RDCU_U32 remaining, RDCU_U32 *value,
                                  RDCU_U32 *lost)
{
    RDCU_TOKEN token;
    RDCU_BOOL taken;

    token = RdcuSvcXhciTestLock(host);
    taken = (remaining != 0 && input->Count != 0);
    if (taken) {
        *value = input->Queue[input->Head];
        input->Head = (input->Head + 1) % XHCI_TEST_FIFO_DEPTH;
        input->Count--;
    } else {
        *lost = input->Lost;
    }
    RdcuSvcXhciTestUnlock(host, token);
    return taken;
}

/* Context: serialized work, no lock on entry.
 * Diagnostics take the controller lock after the leaf is released. Stale
 * sequences and unknown faults spend a pass slot each. */
RDCU_BOOL XhciTestTake(PXHCI_CORE hc, RDCU_U32 *remaining, RDCU_U32 *value)
{
    RDCU_HOST *host;
    XHCI_TEST_INPUT *input;
    RDCU_U32 now;
    RDCU_U32 next;
    RDCU_U32 lost;
    RDCU_U32 verdict;

    if (remaining == RDCU_NULL || value == RDCU_NULL) {
        return RDCU_FALSE;
    }
    host = (RDCU_HOST *)hc->Host;
    input = &hc->TestInput;
    if (!input->Open) {
        now = xhciTestTolNow(hc);
        if (now - input->ReadAt < XHCI_TEST_READ_TICKS &&
            now >= input->ReadAt) {
            return RDCU_FALSE;
        }
        input->Open = RDCU_TRUE;
    }

    while (xhciTestQueueTake(host, input, *remaining, &next, &lost)) {
        --*remaining;
        verdict = XhciInjTake(&input->Trigger, 1, next);
        if (verdict == XHCI_INJ_TAKE_FIRE) {
            *value = next;
            return RDCU_TRUE;
        }
        if (verdict == XHCI_INJ_TAKE_UNKNOWN) {
            XHCI_DBG_VALUE("qemu inject: no such fault", next);
            XhciLogNote(&hc->Hc, "qemu.inj.unknown", next);
        }
    }
    if (lost != input->LostNoted) {
        input->LostNoted = lost;
        XHCI_DBG_VALUE("qemu inject: readings dropped so far", lost);
        XhciLogNote(&hc->Hc, "qemu.inj.reader.lost", lost);
    }
    return RDCU_FALSE;
}

/* Context: serialized work, no lock on entry.
 * A successful release retires its prefix and consumes its sequence. */
RDCU_BOOL XhciTestRelease(PXHCI_CORE hc, RDCU_U32 seq, RDCU_U32 *value)
{
    RDCU_HOST *host;
    XHCI_TEST_INPUT *input;
    RDCU_TOKEN token;
    RDCU_U32 next;
    RDCU_U32 i;

    if (value == RDCU_NULL) {
        return RDCU_FALSE;
    }
    host = (RDCU_HOST *)hc->Host;
    input = &hc->TestInput;
    token = RdcuSvcXhciTestLock(host);
    for (i = 0; i < input->Count; i++) {
        next = input->Queue[(input->Head + i) % XHCI_TEST_FIFO_DEPTH];
        if (XHCI_INJ_GET_SEQ(next) != seq &&
            XHCI_INJ_GET_FAULT(next) == XHCI_INJ_RENDEZVOUS &&
            XHCI_INJ_GET_ARG(next) == 0) {
            input->Head = (input->Head + i + 1) % XHCI_TEST_FIFO_DEPTH;
            input->Count -= i + 1;
            RdcuSvcXhciTestUnlock(host, token);
            *value = next;
            (void)XhciInjTake(&input->Trigger, 1, next);
            return RDCU_TRUE;
        }
    }
    RdcuSvcXhciTestUnlock(host, token);
    return RDCU_FALSE;
}

/* Context: Serialized work, no lock on entry. Logging takes the controller lock. */
ULONG XhciTestClearHalt(PXHCI_CORE hc, ULONG slot, ULONG dci,
                      PULONG outcome)
{
    if (hc->TestFault.ClearHalt == 0) {
        return 0;
    }
    *outcome = hc->TestFault.ClearHalt - 1;
    hc->TestFault.ClearHalt = 0;
    XHCI_DBG_VALUE("qemu inject: device clear answered, slot/dci/outcome",
                   (slot << 24) | (dci << 16) | *outcome);
    XhciLogNote(&hc->Hc, "qemu.inj.clearhalt",
                (slot << 24) | (dci << 16) | *outcome);
    return 1;
}

/* Context: Work or deferred, controller and staging locks may be held. Takes the test leaf.
 */
ULONG XhciTestContainNoProof(PXHCI_CORE hc)
{
    RDCU_TOKEN leaf;

    if (hc->Hc.ControllerFailed) {
        XHCI_DBG_TEXT("qemu inject: the staging hold's DEAD_NOPROOF refused,"
                      " the controller has failed");
        return 0;
    }
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    XhciInjArmDead(&hc->TestFault.Regs, 0, 1);
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    XHCI_DBG_TEXT("qemu inject: the staging hold arms DEAD_NOPROOF");
    return 1;
}

/* Context: Start or recovery work, no lock on entry. Reads the attempt flag. */
ULONG XhciTestDecodeAnswer(PXHCI_EXTENSION ext, ULONG value)
{
    return XhciCoreFromExt(ext)->TestFault.DecodeOnes ? 0xFFFFFFFFUL : value;
}

/* Context: Serialized work, no lock on entry. Logging takes the controller lock. */
ULONG XhciTestEnumDesc(PXHCI_CORE hc, ULONG port)
{
    if (hc->TestFault.EnumDesc == 0 ||
        (hc->TestFault.EnumDescPort != 0 && hc->TestFault.EnumDescPort != port)) {
        return 0;
    }
    if (hc->TestFault.EnumDesc != 0xFFFFFFFFUL) {
        hc->TestFault.EnumDesc--;
    }
    XHCI_DBG_VALUE("qemu inject: device descriptor's bMaxPacketSize0 0, "
                   "port", port);
    XhciLogNote(&hc->Hc, "qemu.inj.enumdesc", port);
    return 1;
}

/* Context: serialized work, no lock. Publish the armed window last. */
static VOID xhciTestIrqArm(PXHCI_CORE hc, ULONG budget, ULONG forever)
{
    (VOID)RdcuSvcAtomicXchg(&hc->TestFault.IrqArmed, 0);
    (VOID)RdcuSvcAtomicXchg(&hc->TestFault.IrqTaken, 0);
    (VOID)RdcuSvcAtomicXchg(&hc->TestFault.IrqBudget, budget);
    (VOID)RdcuSvcAtomicXchg(&hc->TestFault.IrqForever, forever ? 1 : 0);
    if (budget != 0 || forever) {
        (VOID)RdcuSvcAtomicXchg(&hc->TestFault.IrqArmed, 1);
    }
}

/* Context: interrupt, lock-free. A drop crossing a rearm may consume
 * one count of that new window. A disarmed window consumes none. */
RDCU_BOOL RdcuXhciTestDropDelivery(RDCU_CTL *ctl)
{
    PXHCI_CORE hc;
    ULONG taken;

    hc = RdcuXhciCore(ctl);
    if (hc == RDCU_NULL || !hc->TestFault.IrqArmed) {
        return 0;
    }
    taken = RdcuSvcAtomicAdd(&hc->TestFault.IrqTaken, 1);
    if (!XhciInjIrqDrop(1, (ULONG)hc->TestFault.IrqForever, taken,
                        (ULONG)hc->TestFault.IrqBudget)) {
        return 0;
    }
    (VOID)RdcuSvcAtomicAdd(&hc->TestFault.IrqDropped, 1);
    return 1;
}

/* Context: serialized work, unlocked. Logs after releasing the leaf. */
static VOID xhciTestRetryArm(PXHCI_CORE hc, ULONG fault, ULONG port,
                           ULONG arg)
{
    RDCU_TOKEN leaf;
    ULONG count;

    count = (arg == 0) ? 1UL
            : (arg == XHCI_INJ_ARG_FOREVER) ? 0xFFFFFFFFUL
                                            : arg;
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    switch (fault) {
    case XHCI_INJ_RETRY_FAIL:
        hc->TestFault.RetryFail = count;
        break;
    case XHCI_INJ_RETRY_ONES:
        hc->TestFault.RetryOnes = count;
        break;
    case XHCI_INJ_RETRY_PORTSC_ONES:
        hc->TestFault.RetryPortsc = 1;
        hc->TestFault.RetryPortscPort = port;
        break;
    case XHCI_INJ_RETRY_HOLD:
        hc->TestFault.RetryHoldTicks = (arg == 0) ? XHCI_INJ_RETRY_HOLD_TICKS : arg;
        hc->TestFault.RetryHolding = 0;
        break;
    case XHCI_INJ_RECOVER_EARLY:
        hc->TestFault.RecoverEarly = count;
        break;
    default:
        hc->TestFault.SweepBreak = count;
        break;
    }
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    XhciLogNote(&hc->Hc, "qemu.inj.retry.armed", (fault << 16) | arg);
}

/* Context: any, lock-free, including interrupt delivery. */
RDCU_BOOL RdcuXhciTestStartHeld(RDCU_CTL *ctl)
{
    PXHCI_CORE hc;

    hc = RdcuXhciCore(ctl);
    return hc != RDCU_NULL && XhciTestStartHeld(hc);
}

/* Context: any, lock-free. Read the deadline once. */
ULONG XhciTestStartHeld(PXHCI_CORE hc)
{
    ULONG end;

    end = (ULONG)hc->TestFault.StartHoldTicks;
    return (end != 0 && xhciTestTolNow(hc) < end) ? 1UL : 0UL;
}

/* Context: work or deferred, no lock held. */
VOID XhciTestStartRelease(PXHCI_CORE hc)
{
    if (RdcuSvcAtomicXchg(&hc->TestFault.StartHoldTicks, 0) != 0) {
        XhciLogNote(&hc->Hc, "qemu.inj.starthold.released", xhciTestTolNow(hc));
    }
}

/* Context: Work, no lock on entry. Takes the test leaf. */
USHORT XhciTestPciCommand(PXHCI_CORE hc, USHORT command)
{
    RDCU_TOKEN leaf;
    ULONG answer;

    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    answer = XhciInjPciCommand(&hc->TestFault.Regs, command);
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    return (USHORT)answer;
}

/* Context: Work or deferred, controller lock optional. Takes the test leaf. */
ULONG XhciTestPortscRead(PXHCI_EXTENSION ext, ULONG port, ULONG value)
{
    PXHCI_CORE hc;
    RDCU_TOKEN leaf;
    ULONG answer;

    hc = XhciCoreFromExt(ext);
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    answer = XhciInjPortscRead(&hc->TestFault.Regs, port, value);
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    return answer;
}

/* Context: Work or deferred, controller lock optional. Takes the test leaf. */
ULONG XhciTestPortscWrite(PXHCI_EXTENSION ext, ULONG port, ULONG value)
{
    PXHCI_CORE hc;
    RDCU_TOKEN leaf;
    ULONG written;

    hc = XhciCoreFromExt(ext);
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    written = XhciInjPortscWrite(&hc->TestFault.Regs, port, value);
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    return written;
}

/* Context: Work, no lock on entry. Takes and releases the test leaf before logging.
 */
ULONG XhciTestRecoverEarlyTake(PXHCI_CORE hc)
{
    RDCU_TOKEN leaf;
    ULONG take;

    take = 0;
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    if (hc->TestFault.RecoverEarly != 0) {
        if (hc->TestFault.RecoverEarly != 0xFFFFFFFFUL) {
            hc->TestFault.RecoverEarly--;
        }
        take = 1;
    }
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    if (take) {
        XhciLogNote(&hc->Hc, "qemu.inj.retry.early", 1);
    }
    return take;
}

/* Context: Serialized work, no lock on entry. Reset request and logging may take the controller lock.
 */
ULONG XhciTestRecycleConfigure(PXHCI_CORE hc, ULONG slot, ULONG dci,
                             PULONG code)
{
    ULONG arg;

    if (hc->TestFault.RecycleCfg == 0 ||
        (hc->TestFault.RecycleDci != 0 && hc->TestFault.RecycleDci != dci)) {
        return 0;
    }
    if (hc->TestFault.RecycleSkip != 0) {
        hc->TestFault.RecycleSkip--;
        return 0;
    }
    arg = hc->TestFault.RecycleCfg - 1;
    hc->TestFault.RecycleCfg = 0;
    if ((arg & XHCI_INJ_RC_NOCOMPLETE) != 0) {
        *code = 0;
        HcdSvcRequestResetWhy(&hc->Hc, XHCI_WHY_INJECTED, slot, 0,
                              XHCI_INJ_RECYCLE_CFG);
    } else {
        *code = XHCI_CC_RESOURCE_ERROR;
    }
    XhciLogNote(&hc->Hc, "qemu.inj.recycle",
                (slot << 24) | ((dci & 0xFFUL) << 16) | ((arg & 0xFUL) << 8) |
                    (*code & 0xFFUL));
    return 1;
}

/* Context: Work or deferred reset, controller lock optional. Takes the test leaf.
 */
ULONG XhciTestResetAnswer(PXHCI_EXTENSION ext, ULONG opOffset, ULONG value)
{
    PXHCI_CORE hc;
    RDCU_U32 now;
    RDCU_TOKEN leaf;
    ULONG held;
    ULONG cnr;

    hc = XhciCoreFromExt(ext);
    if (!hc->TestFault.ResetHolding) {
        return value;
    }
    now = RdcuSvcClockMs();
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    held = 0;
    cnr = hc->TestFault.ResetCnr;
    if (hc->TestFault.ResetHolding) {
        held = XhciInjResetHeld(hc->TestFault.ResetHoldMs,
                                now - hc->TestFault.ResetStamp);
        if (!held) {
            hc->TestFault.ResetHolding = 0;
        }
    }
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    return XhciInjResetAnswer(opOffset, value, held, cnr);
}

/* Context: reset work or stall-only deferred reset, unlocked.
 * Takes the test leaf. */
VOID XhciTestResetWritten(PXHCI_EXTENSION ext)
{
    PXHCI_CORE hc;
    RDCU_U32 now;
    RDCU_TOKEN leaf;
    ULONG hold;

    hc = XhciCoreFromExt(ext);
    xhciTestResetHang(ext);
    if (!hc->TestFault.ResetArmed) {
        return;
    }
    now = RdcuSvcClockMs();
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    hold = 0;
    if (hc->TestFault.ResetArmed) {
        hc->TestFault.ResetHolding = 1;
        hc->TestFault.ResetStamp = now;
        hold = hc->TestFault.ResetHoldMs;
    }
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    if (hold != 0) {
        XHCI_DBG_VALUE("qemu inject: HCRST held, ms", hold);
    }
}

/* Context: Work, no lock on entry. Takes the test leaf. */
ULONG XhciTestRetryFailNow(PXHCI_CORE hc)
{
    RDCU_TOKEN leaf;
    ULONG refuse;

    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    refuse = (hc->TestFault.RetryFail != 0) ? 1UL : 0UL;
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    return refuse;
}

/* Context: Work, controller lock held. Takes and releases the test leaf before logging.
 */
ULONG XhciTestRetryHeld(PXHCI_CORE hc)
{
    RDCU_TOKEN leaf;
    ULONG now;
    ULONG held;
    ULONG began;

    now = xhciTestTolNow(hc);
    held = 0;
    began = 0;
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    if (hc->TestFault.RetryHoldTicks != 0) {
        if (!hc->TestFault.RetryHolding) {
            hc->TestFault.RetryHolding = 1;
            hc->TestFault.RetryHoldStart = now;
            began = 1;
        }
        if (XhciTolElapsed(now, hc->TestFault.RetryHoldStart,
                           hc->TestFault.RetryHoldTicks)) {
            hc->TestFault.RetryHoldTicks = 0;
            hc->TestFault.RetryHolding = 0;
        } else {
            held = 1;
        }
    }
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    if (began) {
        XhciLogNoteLocked(&hc->Hc, "qemu.inj.retry.hold", now);
    }
    return held;
}

/* Context: Work, controller lock held. Takes and releases the test leaf before logging.
 */
ULONG XhciTestRetryOnes(PXHCI_CORE hc, ULONG usbsts)
{
    RDCU_TOKEN leaf;
    ULONG answer;

    answer = usbsts;
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    if (hc->TestFault.RetryOnes != 0) {
        if (hc->TestFault.RetryOnes != 0xFFFFFFFFUL) {
            hc->TestFault.RetryOnes--;
        }
        answer = 0xFFFFFFFFUL;
    }
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    if (answer != usbsts) {
        XhciLogNoteLocked(&hc->Hc, "qemu.inj.retry.ones", usbsts);
    }
    return answer;
}

/* Context: Work, controller lock held. Takes the test leaf. */
ULONG XhciTestRetryPortsc(PXHCI_CORE hc, ULONG port, ULONG portsc)
{
    RDCU_TOKEN leaf;
    ULONG answer;

    answer = portsc;
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    if (hc->TestFault.RetryPortsc &&
        (hc->TestFault.RetryPortscPort == 0 || hc->TestFault.RetryPortscPort == port)) {
        answer = 0xFFFFFFFFUL;
    }
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    return answer;
}

/* Context: Work, no lock on entry. Takes the test leaf. */
VOID XhciTestRetryRunEnd(PXHCI_CORE hc)
{
    RDCU_TOKEN leaf;

    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    if (hc->TestFault.RetryFail != 0 && hc->TestFault.RetryFail != 0xFFFFFFFFUL) {
        hc->TestFault.RetryFail--;
    }
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
}

/* Context: Serialized work, no lock on entry. Logging takes the controller lock. */
ULONG XhciTestSetInterface(PXHCI_CORE hc, ULONG slot, PULONG stalled)
{
    if (hc->TestFault.SetInterface == 0) {
        return 0;
    }
    *stalled = (hc->TestFault.SetInterface == 1) ? 1UL : 0UL;
    hc->TestFault.SetInterface = 0;
    XHCI_DBG_VALUE("qemu inject: SET_INTERFACE answered, slot/stalled",
                   (slot << 24) | *stalled);
    XhciLogNote(&hc->Hc, "qemu.inj.setif", (slot << 24) | *stalled);
    return 1;
}

/* Context: Work, no lock on entry. Releases the leaf before taking the controller lock.
 */
VOID XhciTestSweepBreak(PXHCI_CORE hc)
{
    RDCU_TOKEN leaf;
    XHCI_LOCK_WORD lock;
    ULONG take;

    take = 0;
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    if (hc->TestFault.SweepBreak != 0) {
        if (hc->TestFault.SweepBreak != 0xFFFFFFFFUL) {
            hc->TestFault.SweepBreak--;
        }
        take = 1;
    }
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    if (!take) {
        return;
    }
    XhciControllerLockAcquire(&hc->Hc, &lock);
    hc->Hc.Retry.LeaveGen++;
    XhciControllerLockRelease(&hc->Hc, lock);
    XhciLogNote(&hc->Hc, "qemu.inj.retry.sweep", 1);
}

/* Context: Work or deferred, controller lock held. Takes the test leaf. */
ULONG XhciTestUsbsts(PXHCI_CORE hc, ULONG usbsts)
{
    RDCU_TOKEN leaf;
    ULONG answer;

    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    answer = XhciInjUsbsts(&hc->TestFault.Regs, usbsts);
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    return answer;
}

/* Context: work with host power admission, no contract lock. The hold's
 * interrupt may already have acknowledged IMAN.IE even at tolerance zero. */
void XhciTestExpire(PXHCI_CORE hc)
{
    RDCU_U32 found;

    if (XhciTestExpired(hc) &&
        RdcuSvcAtomicXchg(&hc->TestFault.StartHoldTicks, 0) != 0) {
        found = HcdDrainPending(hc->Host);
        XhciLogNote(&hc->Hc, "qemu.inj.starthold.expired", found);
    }
}

/* Context: serialized work, no lock. A positive answer still needs power
 * admission, and Expire rechecks because command progress may clear it. */
RDCU_BOOL XhciTestExpired(PXHCI_CORE hc)
{
    return hc->TestFault.StartHoldTicks != 0 &&
           !XhciTestStartHeld(hc);
}

/* Context: serialized work, no lock. Snapshot before health/containment,
 * so a finite fault expires even when either reader skips the pass. */
void XhciTestPass(PXHCI_CORE hc)
{
    RDCU_TOKEN leaf;
    RDCU_U32 dropped;
    XHCI_TEST_FAULT *fault;

    fault = &hc->TestFault;
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    (VOID)XhciInjDeadPass(&fault->Regs);
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);

    dropped = fault->IrqDropped;
    if (dropped != fault->IrqNoted) {
        fault->IrqNoted = dropped;
        XHCI_DBG_VALUE("qemu inject: interrupts lost so far", dropped);
        XhciLogNote(&hc->Hc, "qemu.inj.irq.lost", dropped);
    }
    if (XhciInjIrqSpent(fault->IrqArmed, fault->IrqForever,
                       fault->IrqTaken, fault->IrqBudget)) {
        xhciTestIrqArm(hc, 0, 0);
    }
}

/* Context: exclusive start or serialized work, no lock. Takes the leaf
 * for register, reset and retry state. ISR state uses only atomics. */
/* Context: serialized work or exclusive start, no lock on entry. */
static VOID xhciTestClearFault(PXHCI_CORE hc)
{
    RDCU_TOKEN leaf;
    XHCI_TEST_FAULT *fault;

    fault = &hc->TestFault;
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    XhciInjRegsClear(&fault->Regs);
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    xhciTestIrqArm(hc, 0, 0);

    fault->ClearHalt = 0;
    fault->SetInterface = 0;
    fault->EnumDesc = 0;
    fault->RecycleCfg = 0;
    fault->RecycleDci = 0;
    fault->RecycleSkip = 0;

    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    fault->ResetArmed = 0;
    fault->ResetHolding = 0;
    fault->RetryFail = 0;
    fault->RetryOnes = 0;
    fault->RetryPortsc = 0;
    fault->RetryPortscPort = 0;
    fault->RetryHoldTicks = 0;
    fault->RetryHolding = 0;
    fault->RecoverEarly = 0;
    fault->SweepBreak = 0;
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
}

/* Context: serialized work, no lock on entry. Short controller and leaf
 * holds end before returning. An endpoint already stopped settles in work. */
void XhciTestClear(PXHCI_CORE hc)
{
    XhciTimerMuteWatchdog(&hc->Timers, 0);
    xhciTestClearFault(hc);
    xhciTestClearEngine(hc);
    xhciTestDisarmEndpoint(hc);
    hc->TestInput.RvPoint = 0;
    hc->TestInput.RvSeq = 0;
}

/* Context: serialized recovery work, no lock. The capability decoder
 * sees this mark for a single attempt. */
void XhciTestDecodeOnes(PXHCI_CORE hc, RDCU_U32 on)
{
    hc->TestFault.DecodeOnes = on;
}

/* Context: serialized work, no lock. Register and reset arms take leaf. */
static RDCU_BOOL xhciTestArmRegister(PXHCI_CORE hc, RDCU_U32 fault,
                                    RDCU_U32 port, RDCU_U32 arg)
{
    RDCU_TOKEN leaf;
    RDCU_BOOL done;
    XHCI_TEST_FAULT *state;

    state = &hc->TestFault;
    done = RDCU_TRUE;
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    switch (fault) {
    case XHCI_INJ_PED:
        XhciInjArmPec(&state->Regs, port);
        break;
    case XHCI_INJ_OC:
        XhciInjArmOc(&state->Regs, port);
        break;
    case XHCI_INJ_OC_RELEASE:
        done = state->Regs.OcActive != 0;
        XhciInjReleaseOc(&state->Regs);
        break;
    case XHCI_INJ_DEAD:
    case XHCI_INJ_DEAD_NOPROOF:
        XhciInjArmDead(&state->Regs, arg, fault == XHCI_INJ_DEAD_NOPROOF);
        break;
    case XHCI_INJ_RESET_SLOW:
        if (arg == 0 || port > 1) {
            done = RDCU_FALSE;
            break;
        }
        state->ResetHoldMs = XhciInjResetHoldMs(arg);
        state->ResetCnr = port;
        state->ResetHolding = 0;
        state->ResetArmed = 1;
        break;
    default:
        done = RDCU_FALSE;
        break;
    }
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    return done;
}

/* Context: serialized work, no lock. Changes test state only. */
RDCU_BOOL XhciTestArm(PXHCI_CORE hc, RDCU_U32 fault, RDCU_U32 port,
                          RDCU_U32 arg)
{
    RDCU_U32 count;
    XHCI_TEST_FAULT *state;

    state = &hc->TestFault;
    switch (fault) {
    case XHCI_INJ_LOST_IRQ:
        count = XhciInjLostCount(arg);
        if (count == 0xFFFFFFFFUL) {
            xhciTestIrqArm(hc, 0, 1);
        } else {
            xhciTestIrqArm(hc, count, 0);
        }
        break;
    case XHCI_INJ_CLEAR_HALT:
        if (arg > 2) {
            return RDCU_FALSE;
        }
        state->ClearHalt = (arg == 0 ? HCD_CTL_STALLED :
                            arg == 1 ? HCD_CTL_FAILED : HCD_CTL_NOT_SENT) + 1;
        break;
    case XHCI_INJ_SET_INTERFACE:
        if (arg > 1) {
            return RDCU_FALSE;
        }
        state->SetInterface = arg + 1;
        break;
    case XHCI_INJ_RECYCLE_CFG:
        state->RecycleCfg = arg + 1;
        state->RecycleDci = port;
        state->RecycleSkip = arg & 0xFUL;
        if (state->RecycleSkip != 0) {
            state->RecycleSkip--;
        }
        break;
    case XHCI_INJ_ENUM_DESC:
        state->EnumDesc = (arg == 0) ? 1UL :
                          (arg == XHCI_INJ_ARG_FOREVER) ? 0xFFFFFFFFUL : arg;
        state->EnumDescPort = port;
        break;
    case XHCI_INJ_RETRY_FAIL:
    case XHCI_INJ_RETRY_ONES:
    case XHCI_INJ_RETRY_PORTSC_ONES:
    case XHCI_INJ_RETRY_HOLD:
    case XHCI_INJ_RECOVER_EARLY:
    case XHCI_INJ_RETRY_SWEEP_BREAK:
        xhciTestRetryArm(hc, fault, port, arg);
        break;
    default:
        return xhciTestArmRegister(hc, fault, port, arg);
    }
    return RDCU_TRUE;
}
/* Context: serialized work or exclusive start; no lock on entry. */
static VOID xhciTestClearEngine(PXHCI_CORE hc)
{
    RDCU_TOKEN leaf;

    hc->TestEngine.SelectConfig = 0;
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    hc->TestEngine.StopRace = 0;
    hc->TestEngine.StopRaceReads = 0;
    hc->TestEngine.StaleDeq = 0;
    hc->TestEngine.StaleSlot = 0;
    hc->TestEngine.RestartRace = 0;
    hc->TestEngine.RepairRace = 0;
    XhciInjHangEnd(&hc->TestEngine.Hang);       /* faults 24 to 2B */
    hc->TestEngine.HangEvN = 0;
    hc->TestEngine.HangEvAt = 0;
    hc->TestEngine.HangEp0Slot = 0;
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
}

/* Context: Deferred or serialized work, controller lock held. Takes the
 * test leaf. */
ULONG XhciTestEventSwallow(PXHCI_EXTENSION ext, const XHCI_TRB *ev)
{
    PXHCI_CORE hc;
    RDCU_TOKEN leaf;
    ULONG swallowed;

    hc = XhciCoreFromExt(ext);
    /* The completion of the layer's own No Op is the layer's, never the
     * engine's; after outcome 4's completion the Stopped event is owed at the
     * next TRB. */
    if ((hc->TestEngine.Hang.NoOpPA != 0 || hc->TestEngine.Hang.StopOwedPA != 0) &&
        XHCI_TRB_GET_TYPE(ev->Control) == XHCI_TRB_TYPE_COMMAND_COMPLETION) {
        ULONG ate;
        ULONG owe;

        ate = 0;
        owe = 0;
        leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
        if (hc->TestEngine.Hang.NoOpPA != 0 &&
            (ev->Param0 & ~0xFUL) == hc->TestEngine.Hang.NoOpPA) {
            hc->TestEngine.Hang.NoOpPA = 0;
            ate = 1;
        } else if (hc->TestEngine.Hang.StopOwedPA != 0 &&
                   (ev->Param0 & ~0xFUL) == hc->TestEngine.Hang.StopOwedPA &&
                   hc->TestEngine.HangEvN == 0) {
            XhciInjCommandEvent(&hc->TestEngine.HangEv[0],
                                hc->TestEngine.Hang.StopOwedPA + XHCI_TRB_BYTES,
                                XHCI_CC_COMMAND_RING_STOPPED);
            hc->TestEngine.HangEvN = 1;
            hc->TestEngine.HangEvAt = 0;
            hc->TestEngine.Hang.StopOwedPA = 0;
            owe = 1;
        }
        RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
        if (ate) {
            XhciLogNoteLocked(ext, "qemu.inj.noop.retired", 1);
            return 1;
        }
        if (owe) {
            RdcuSvcKick((RDCU_HOST *)hc->Host);
        }
    }
    /* BULK_TIMEOUT: a completion the driver never sees. */
    if (hc->TestEngine.BulkLose && xhciTestBulkLoseEvent(hc, ev)) {
        return 1;
    }
    if (!hc->TestEngine.Ep.Watch) {
        return 0;
    }
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    swallowed = XhciInjEpSwallow(&hc->TestEngine.Ep, ev);
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    if (swallowed) {
        XhciLogNoteLocked(ext, "qemu.inj.stopped",
                          XHCI_TRB_GET_COMPLETION(ev->Status));
    }
    return swallowed;
}

/* The injected Transfer Event, taken by the drain at the top of its pass
 * and handed to the handler a ring event meets. */
/* Context: Deferred or serialized work, controller lock held. Takes the
 * test leaf. */
ULONG XhciTestEventTake(PXHCI_EXTENSION ext, XHCI_TRB *ev)
{
    PXHCI_CORE hc;
    RDCU_TOKEN leaf;
    ULONG taken;

    hc = XhciCoreFromExt(ext);
    if (!hc->TestEngine.Ep.EvPending && hc->TestEngine.HangEvAt < hc->TestEngine.HangEvN) {
        /* One of the hang outcome's events, a pass each. */
        leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
        taken = 0;
        if (hc->TestEngine.HangEvAt < hc->TestEngine.HangEvN && hc->TestEngine.HangEvAt < 2) {
            *ev = hc->TestEngine.HangEv[hc->TestEngine.HangEvAt];
            hc->TestEngine.HangEvAt++;
            if (hc->TestEngine.HangEvAt >= hc->TestEngine.HangEvN) {
                hc->TestEngine.HangEvN = 0;
                hc->TestEngine.HangEvAt = 0;
            }
            taken = 1;
        }
        RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
        return taken;
    }
    if (!hc->TestEngine.Ep.EvPending) {
        return 0;
    }
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    taken = hc->TestEngine.Ep.EvPending;
    if (taken) {
        ev->Param0 = hc->TestEngine.Ep.Ev.Param0;
        ev->Param1 = hc->TestEngine.Ep.Ev.Param1;
        ev->Status = hc->TestEngine.Ep.Ev.Status;
        ev->Control = hc->TestEngine.Ep.Ev.Control;
        hc->TestEngine.Ep.EvPending = 0;
    }
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    return taken;
}

/* The injected event has been handled: a thread waiting on it goes on. */
/* Context: Deferred or serialized work, controller lock held. Takes no
 * test leaf. */
VOID XhciTestEventDone(PXHCI_EXTENSION ext)
{
    PXHCI_CORE hc;

    hc = XhciCoreFromExt(ext);
    (VOID)RdcuSvcAtomicXchg(&hc->TestEngine.EvAcked, 1);
    RdcuSvcEventSet((RDCU_HOST *)hc->Host, &hc->TestEngine.EvDone);
    /* The hang outcome's next event, at the next pass. */
    if (hc->TestEngine.HangEvN != 0) {
        RdcuSvcKick((RDCU_HOST *)hc->Host);
    }
}

/* A doorbell for the answered endpoint is dropped: a halted endpoint
 * ignores it, and the real one, Stopped, would otherwise restart. */
/* Context: Deferred or serialized work, controller lock held. Takes the
 * test leaf. */
ULONG XhciTestDoorbell(PXHCI_EXTENSION ext, ULONG slot, ULONG value)
{
    PXHCI_CORE hc;
    RDCU_TOKEN leaf;
    ULONG dropped;

    hc = XhciCoreFromExt(ext);
    if (!hc->TestEngine.Ep.Block) {
        return 0;
    }
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    dropped = XhciInjEpDoorbell(&hc->TestEngine.Ep, slot, value);
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    return dropped;
}

/* An Endpoint Context state read (xhci_enumctl.c, xhci_cfgctl.c,
 * xhci_hubctl.c). */
/* Context: Deferred or serialized work, controller lock optional. Takes
 * the test leaf. */
ULONG XhciTestEpState(PXHCI_CORE hc, ULONG slot, ULONG dci, ULONG state)
{
    RDCU_TOKEN leaf;
    ULONG answer;

    if (hc->TestEngine.StopRaceReads != 0) {
        /* Fault 1A's one Running read after its Stop. */
        leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
        if (hc->TestEngine.StopRaceReads != 0 && hc->TestEngine.StopRaceSlot == slot &&
            hc->TestEngine.StopRaceDci == dci) {
            hc->TestEngine.StopRaceReads = 0;
            RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
            return XHCI_EP_STATE_RUNNING;
        }
        RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    }
    if (hc->TestEngine.Ep.Slot == 0) {
        return state;
    }
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    answer = XhciInjEpState(&hc->TestEngine.Ep, slot, dci, state);
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    return answer;
}

/* Whether the layer withholds this endpoint's doorbells (its own stop, a bulk
 * fault's watch or an answered halt), which holds the endpoint as a pause
 * would for the QEMU stream resync (xhci_cfgctl.c, HcdCfgQemuStreamResync). */
/* Context: Serialized work, no lock on entry. Takes the test leaf. */
ULONG XhciTestWithholds(PXHCI_CORE hc, ULONG slot, ULONG dci)
{
    RDCU_TOKEN leaf;
    ULONG held;

    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    held = (hc->TestEngine.Ep.Block && hc->TestEngine.Ep.Slot != 0 &&
            hc->TestEngine.Ep.Slot == slot && hc->TestEngine.Ep.Dci == dci) ? 1UL : 0UL;
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    return held;
}

/* The thread's EP0 doorbell for its own control transfer (xhci_enumctl.c,
 * hcdThreadControlQuiet), rung here unless an armed EP0 fault fits the
 * device: then the doorbell is withheld - the controller never sees the TD,
 * as with a device that never answers - and a refused code for the TD is
 * delivered by the drain, whose cycle mark ends the thread's wait. The
 * cycle's Disable Slot takes the TD back. */
/* Context: Deferred or serialized work, controller lock held. Takes the
 * test leaf. */
VOID XhciTestEp0Doorbell(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    RDCU_TOKEN leaf;
    ULONG fire;
    ULONG first;

    fire = 0;
    if (hc->TestEngine.Hang.Fault == XHCI_INJ_EP0_HANG ||
        hc->TestEngine.Hang.Fault == XHCI_INJ_DEVICE_HANG) {
        /* A device that never answers - no event, the thread's deadline meets
         * the silence. */
        leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
        fire = XhciInjHangEp0(&hc->TestEngine.Hang, dev->Port, dev->Route);
        if (fire) {
            hc->TestEngine.HangEp0Slot = dev->SlotId;
            /* Bit 7's latch, and outcome 7's mark deadline. */
            XhciInjHangLatch(&hc->TestEngine.Hang, dev->SlotId, xhciTestTolNow(hc));
        }
        RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
        if (fire) {
            XhciLogNoteLocked(&hc->Hc, "qemu.inj.hang",
                              (hc->TestEngine.Hang.Fault << 24) | (dev->Port << 16) |
                                  (dev->SlotId << 8));
            return;
        }
    }
    if (hc->TestEngine.Ep.Ep0Want != 0) {
        first = dev->Ep0Xfer.FirstIndex;
        leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
        fire = XhciInjEp0Fires(&hc->TestEngine.Ep, dev->Port, RdcuSvcXhciTestClientPresent((RDCU_HOST *)hc->Host,
                                               RdcuXhciDevHandle(dev)));
        if (fire) {
            XhciInjTransferEvent(
                &hc->TestEngine.Ep.Ev, XhciRingTrbPA(&dev->Ep0, first),
                XHCI_TRB_GET_LENGTH(dev->Ep0.Base[first].Status),
                XHCI_INJ_REFUSED_CC, dev->SlotId, 1);
            hc->TestEngine.Ep.EvPending = 1;
        }
        RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    }
    if (!fire) {
        XhciWriteDoorbell(&hc->Hc, dev->SlotId, 1);
        return;
    }
    RdcuSvcKick((RDCU_HOST *)hc->Host);
    XHCI_DBG_VALUE("qemu inject: EP0 doorbell withheld, slot", dev->SlotId);
    XhciLogNoteLocked(&hc->Hc, "qemu.inj.ep0", dev->SlotId);
}

/* The command ring given up or rebuilt - every invalidation
 * (xhciCommandInvalidateLocked), the start's and a recovery's ring setup
 * (xhciProgramCommandRing), the restore (xhciRestoreState) and the HCRST
 * (XhciTestResetWritten). The layer's addresses on the ring and the hang
 * outcome's events not yet delivered go with it (XhciInjHangRingGone), so its
 * No Op marker never meets a later command at the same address and no queued
 * Command Ring Stopped or Command Aborted reaches a new ring generation; a
 * 0x26 armed by a device's behaviour stays armed. hcd_svc.h. */
/* Context: Deferred or serialized work, controller lock optional. Takes
 * the test leaf. */
VOID XhciTestCmdRingReset(PXHCI_EXTENSION ext)
{
    PXHCI_CORE hc;
    RDCU_TOKEN leaf;

    hc = XhciCoreFromExt(ext);
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    XhciInjHangRingGone(&hc->TestEngine.Hang);
    hc->TestEngine.HangEvN = 0;
    hc->TestEngine.HangEvAt = 0;
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
}

/* Context: Reset work or stall-only deferred reset, no lock on entry.
 * Takes the test leaf. */
static VOID xhciTestResetHang(PXHCI_EXTENSION ext)
{
    PXHCI_CORE hc;
    RDCU_TOKEN leaf;

    hc = XhciCoreFromExt(ext);
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    if (hc->TestEngine.Hang.Fault != 0 || hc->TestEngine.Hang.NoOpPA != 0) {
        /* The ring is rebuilt; a 0x26 armed by a device's behaviour stays
         * armed across the recovery. */
        XhciInjHangRingGone(&hc->TestEngine.Hang);
        hc->TestEngine.HangEvN = 0;
        hc->TestEngine.HangEvAt = 0;
        hc->TestEngine.HangEp0Slot = 0;
    }
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
}

/* Fault 19. The next Configure Endpoint of an interface switch - the switch's
 * own (`rollback` 0; a function's unconfigure or release shares it) or the
 * rollback's (1), as armed - is answered and never issued, once: refused with
 * Resource Error, so the controller changed nothing, as xHCI 4.6.6 has a
 * refusal leave it; or with no completion (code 0) and the controller reset
 * requested, as hcdCommand answers a command that never completes - the HCRST
 * then the proof that releases what the switch held. Returns 1 with *code when
 * it answered.
 *
 * Fault 19's answer. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
ULONG XhciTestSelectConfigure(PXHCI_CORE hc, ULONG rollback, PULONG code)
{
    ULONG arg;

    if (hc->TestEngine.SelectConfig == 0) {
        return 0;
    }
    arg = hc->TestEngine.SelectConfig - 1;
    if ((arg & 1UL) != (rollback ? 1UL : 0UL)) {
        return 0;
    }
    hc->TestEngine.SelectConfig = 0;
    if (arg >= 2) {
        *code = 0;
        HcdSvcRequestResetWhy(&hc->Hc, XHCI_WHY_INJECTED, 0, 0,
                              XHCI_INJ_SELECT_CONFIG);
    } else {
        *code = XHCI_CC_RESOURCE_ERROR;
    }
    XHCI_DBG_VALUE("qemu inject: Configure Endpoint answered, rollback/code",
                   (rollback << 8) | *code);
    XhciLogNote(&hc->Hc, "qemu.inj.selcfg", (rollback << 8) | *code);
    return 1;
}

/* Fault 1D's target: the cancel about to send its stream's Set TR Dequeue
 * names the stream and its taken-off head TD's first TRB (`firstIndex` on the
 * pipe's ring), or with dev NULL ends the window. Only while 1D has sends
 * left. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
VOID XhciTestStaleArm(PXHCI_CORE hc, PHCD_USB_DEVICE dev, PHCD_PIPE pipe,
                    ULONG firstIndex)
{
    XHCI_LOCK_WORD lock;
    RDCU_TOKEN leaf;
    ULONG pa;
    ULONG cycle;
    ULONG valid;

    XhciControllerLockAcquire(&hc->Hc, &lock);
    valid = dev != NULL && pipe != NULL && dev->SlotId != 0 &&
            dev->SlotId <= XHCI_MAX_SLOTS &&
            hc->SlotDevice[dev->SlotId] == dev && !dev->Gone &&
            pipe->Device == dev && !pipe->Closed && pipe->Ring != NULL &&
            firstIndex < pipe->Ring->Trbs;
    pa = 0;
    cycle = 0;
    if (valid) {
        pa = XhciRingTrbPA(pipe->Ring, firstIndex);
        cycle = pipe->Ring->Base[firstIndex].Control & XHCI_TRB_CYCLE;
    }
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    hc->TestEngine.StaleSlot = 0;
    if (valid && hc->TestEngine.StaleDeq != 0) {
        hc->TestEngine.StalePa = pa;
        hc->TestEngine.StaleDcs = cycle;
        hc->TestEngine.StaleDci = pipe->Dci;
        hc->TestEngine.StaleStream = pipe->StreamId;
        hc->TestEngine.StaleSlot = dev->SlotId;
    }
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    XhciControllerLockRelease(&hc->Hc, lock);
}

/* Fault 1E: before a stream's Set TR Dequeue, a doorbell for another stream of
 * the endpoint with a TD queued, so QEMU may run the endpoint between the
 * driver's read of it and the command. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
static VOID xhciTestRaceRing(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                           PHCD_PIPE pipe, PULONG left, const char *note,
                           ULONG anyStream)
{
    PHCD_PIPE ep;
    PHCD_PIPE p;
    RDCU_TOKEN leaf;
    XHCI_LOCK_WORD lock;
    ULONG id;
    ULONG rung;

    if (*left == 0) {
        return;
    }
    ep = (pipe->Parent != NULL) ? pipe->Parent : pipe;
    rung = 0;
    XhciControllerLockAcquire(&hc->Hc, &lock);
    for (id = 1; ep->Streams != NULL && id <= ep->Streams->Count; id++) {
        p = ep->Streams->Pipe[id];
        if (p != NULL && p != pipe && p->Queue->Count != 0 && !dev->Gone &&
            !HCD_DEV_FROZEN(dev)) {
            XhciWriteDoorbell(&hc->Hc, dev->SlotId,
                              XhciStreamDoorbell(p->Dci, p->StreamId));
            rung = p->StreamId;
            break;
        }
    }
    /* Fault 1F: with no other stream holding a TD, another stream is rung
     * all the same - its ring empty, so nothing runs on it, but the doorbell
     * takes the endpoint Running (xHCI 4.6.10), which is the window this
     * fault is for. */
    for (id = 1; anyStream && rung == 0 && ep->Streams != NULL &&
                 id <= ep->Streams->Count && !dev->Gone &&
                 !HCD_DEV_FROZEN(dev); id++) {
        p = ep->Streams->Pipe[id];
        if (p != NULL && p != pipe) {
            XhciWriteDoorbell(&hc->Hc, dev->SlotId,
                              XhciStreamDoorbell(p->Dci, p->StreamId));
            rung = p->StreamId;
        }
    }
    XhciControllerLockRelease(&hc->Hc, lock);
    if (rung == 0) {
        return;
    }
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    if (*left != 0) {
        (*left)--;
    }
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    XhciLogNote(&hc->Hc, note,
                (dev->SlotId << 16) | (pipe->Dci << 8) | (rung & 0xFFUL));
}

/* Fault 1E's entry (described above xhciTestRaceRing). */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
VOID XhciTestRestartRace(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                       PHCD_PIPE pipe)
{
    xhciTestRaceRing(hc, dev, pipe, &hc->TestEngine.RestartRace, "qemu.inj.restart", 0);
}

/* Fault 1F: the same doorbell, rung where the stream dequeue's read-back is
 * about to resend after a difference, so the endpoint may run between the
 * difference and the resend. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
VOID XhciTestRepairRace(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                      PHCD_PIPE pipe)
{
    xhciTestRaceRing(hc, dev, pipe, &hc->TestEngine.RepairRace, "qemu.inj.repairrace",
                   1);
}

/* The layer's own command, which its command hook lets through. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
static ULONG xhciTestSend(PXHCI_CORE hc, const XHCI_TRB *trb,
                        PULONG control)
{
    return HcdThreadCommandRaw(hc, trb, control);
}

/* xhciTestSend with the completion's control word dropped. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
static ULONG xhciTestOwnCommand(PXHCI_CORE hc, const XHCI_TRB *trb)
{
    ULONG control;

    return xhciTestSend(hc, trb, &control);
}

/* An injected event handed to the drain and waited for. Returns 1 when the
 * drain took it; one it never took is withdrawn. */
/* Context: Serialized work, unlocked on entry. Takes the leaf for
 * publication and withdrawal, and waits unlocked. */
static ULONG XhciTestDeliver(PXHCI_CORE hc, const XHCI_TRB *ev)
{
    RDCU_TOKEN leaf;
    ULONG posted;
    ULONG withdrawn;

    (VOID)RdcuSvcAtomicXchg(&hc->TestEngine.EvAcked, 0);
    RdcuSvcEventReset((RDCU_HOST *)hc->Host, &hc->TestEngine.EvDone);
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    posted = !hc->TestEngine.Ep.EvPending;
    if (posted) {
        hc->TestEngine.Ep.Ev.Param0 = ev->Param0;
        hc->TestEngine.Ep.Ev.Param1 = ev->Param1;
        hc->TestEngine.Ep.Ev.Status = ev->Status;
        hc->TestEngine.Ep.Ev.Control = ev->Control;
        hc->TestEngine.Ep.EvPending = 1;
    }
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    if (!posted) {
        return 0;
    }
    RdcuSvcKick((RDCU_HOST *)hc->Host);
    RdcuSvcXhciTestWaitDelivery((RDCU_HOST *)hc->Host,
                                &hc->TestEngine.EvDone,
                                &hc->TestEngine.EvAcked);
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    withdrawn = hc->TestEngine.Ep.EvPending;
    hc->TestEngine.Ep.EvPending = 0;
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    return withdrawn ? 0UL : 1UL;
}

/* The target endpoint rung, as a submission or the driver's own recovery
 * rings it, while its device is still the one the slot names. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
static VOID xhciTestRing(PXHCI_CORE hc)
{
    PHCD_USB_DEVICE dev;
    XHCI_LOCK_WORD lock;

    XhciControllerLockAcquire(&hc->Hc, &lock);
    dev = hc->SlotDevice[hc->TestEngine.Slot];
    if (dev != NULL && dev == hc->TestEngine.Dev && !dev->Gone &&
        !HCD_DEV_FROZEN(dev) &&
        dev->Pipes[hc->TestEngine.Dci] != NULL && !dev->Pipes[hc->TestEngine.Dci]->Closed) {
        XhciWriteDoorbell(&hc->Hc, hc->TestEngine.Slot, hc->TestEngine.Dci);
    }
    XhciControllerLockRelease(&hc->Hc, lock);
}

/* An attempt given up: the answers end, the count and the note, and the
 * endpoint rung so the TD the layer stopped runs again. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
static VOID xhciTestAbandon(PXHCI_CORE hc, ULONG why)
{
    RDCU_TOKEN leaf;

    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    XhciInjEpEnd(&hc->TestEngine.Ep);
    hc->TestEngine.Ep.Abandoned++;
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    XHCI_DBG_VALUE("qemu inject: abandoned, slot/dci/why",
                   (hc->TestEngine.Slot << 16) | (hc->TestEngine.Dci << 8) | why);
    XhciLogNote(&hc->Hc, "qemu.inj.abandon",
                (hc->TestEngine.Slot << 16) | (hc->TestEngine.Dci << 8) | why);
    xhciTestRing(hc);
}

/* The context's TR Dequeue Pointer, DCS masked off. */
/* Context: Deferred or serialized work, controller lock held. Takes no
 * test leaf. */
static ULONG xhciTestCtxDequeue(PXHCI_CORE hc, ULONG slot, ULONG dci)
{
    ULONG offset;

    if (XhciEndpointContextOffset(&hc->Hc.Layout, slot, dci, &offset) !=
        XHCI_LAYOUT_OK) {
        return 0;
    }
    return XhciCommonAt(&hc->Hc, offset)[2] & XHCI_EP_DEQUEUE_MASK;
}

/* The layer's Stop Endpoint on the target, its Stopped event swallowed by
 * the drain, and the TD named by `token` confirmed at the controller's
 * dequeue (XhciInjStopVerdict) - put back with a Set TR Dequeue when QEMU
 * fetched it ahead with nothing moved. Returns 1 with the TD's first TRB
 * and its length, the doorbells still dropped; otherwise the attempt is
 * abandoned. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
static ULONG xhciTestStop(PXHCI_CORE hc, ULONG token, PULONG firstPA,
                        PULONG firstLen)
{
    PHCD_PIPE pipe;
    PXHCI_TRANSFER head;
    PXHCI_RING ring;
    XHCI_TRB trb;
    RDCU_TOKEN leaf;
    XHCI_LOCK_WORD lock;
    ULONG code;
    ULONG seen;
    ULONG seenPA;
    ULONG seenCode;
    ULONG seenResidual;
    ULONG verdict;
    ULONG same;
    ULONG first;
    ULONG len;
    ULONG dcs;

    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    XhciInjEpWatch(&hc->TestEngine.Ep, hc->TestEngine.Slot, hc->TestEngine.Dci);
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    code = 0;
    if (XhciTrbStopEndpoint(&trb, hc->TestEngine.Slot, hc->TestEngine.Dci, 0) ==
        XHCI_RING_OK) {
        code = xhciTestOwnCommand(hc, &trb);
    }
    /* The Stopped event precedes the command's completion on the event
     * ring (xHCI 4.6.9), so it has been drained by now if there was one. */
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    hc->TestEngine.Ep.Watch = 0;
    seen = hc->TestEngine.Ep.StopSeen;
    seenPA = hc->TestEngine.Ep.StopPA;
    seenCode = hc->TestEngine.Ep.StopCode;
    seenResidual = hc->TestEngine.Ep.StopResidual;
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    if (code != XHCI_CC_SUCCESS) {
        xhciTestAbandon(hc, 0x80UL | (code & 0x7FUL));
        return 0;
    }

    verdict = XHCI_INJ_STOP_BROKEN;
    same = 0;
    first = 0;
    len = 0;
    dcs = 0;
    XhciControllerLockAcquire(&hc->Hc, &lock);
    pipe = (hc->TestEngine.Dev != NULL &&
            hc->SlotDevice[hc->TestEngine.Slot] == hc->TestEngine.Dev &&
            !hc->TestEngine.Dev->Gone)
               ? hc->TestEngine.Dev->Pipes[hc->TestEngine.Dci]
               : NULL;
    head = (pipe != NULL) ? pipe->Queue->Head : NULL;
    if (head != NULL) {
        ring = pipe->Ring;
        same = (head->Token == token) ? 1UL : 0UL;
        first = XhciRingTrbPA(ring, head->FirstIndex);
        len = XHCI_TRB_GET_LENGTH(ring->Base[head->FirstIndex].Status);
        dcs = ring->Base[head->FirstIndex].Control & XHCI_TRB_CYCLE;
        verdict = XhciInjStopVerdict(
            xhciTestCtxDequeue(hc, hc->TestEngine.Slot, hc->TestEngine.Dci), first,
            XhciInjAfterPA(ring->BasePA, head->LastIndex),
            head->TrbCount == 1, len, seen, seenPA, seenCode, seenResidual);
    }
    XhciControllerLockRelease(&hc->Hc, lock);

    if (verdict == XHCI_INJ_STOP_REPOINT) {
        verdict = XHCI_INJ_STOP_BROKEN;
        if (XhciTrbSetTrDequeue(&trb, hc->TestEngine.Slot, hc->TestEngine.Dci, first, dcs) ==
                XHCI_RING_OK &&
            xhciTestOwnCommand(hc, &trb) == XHCI_CC_SUCCESS) {
            leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
            hc->TestEngine.Ep.Repointed++;
            RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
            XhciControllerLockAcquire(&hc->Hc, &lock);
            if (xhciTestCtxDequeue(hc, hc->TestEngine.Slot, hc->TestEngine.Dci) == first) {
                verdict = XHCI_INJ_STOP_OK;
            }
            XhciControllerLockRelease(&hc->Hc, lock);
        }
    }
    if (verdict != XHCI_INJ_STOP_OK || !same) {
        /* A TD moved on, or one this layer cannot put back. */
        xhciTestAbandon(hc, (verdict << 1) | same);
        return 0;
    }
    *firstPA = first;
    *firstLen = len;
    return 1;
}

/* The answer to a held Reset Endpoint (RACE_RING): it has taken effect -
 * the answers end, the real endpoint is Stopped - and the endpoint is rung
 * as a submission arriving meanwhile would ring it, resuming the TD before
 * the thread does. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
static VOID xhciTestHeldRing(PXHCI_CORE hc)
{
    RDCU_TOKEN leaf;

    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    XhciInjEpEnd(&hc->TestEngine.Ep);
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    xhciTestRing(hc);
    XhciLogNote(&hc->Hc, "qemu.inj.held.ring",
                (hc->TestEngine.Slot << 8) | hc->TestEngine.Dci);
}

/* RACE_SECOND: the held Reset Endpoint has taken effect and a ring resumed
 * the TD; another real stop, the TD confirmed at the dequeue again, Halted
 * answered again and a second Transaction Error delivered - a newer
 * generation - all before the held completion is returned. The answers
 * then stand for the next Reset Endpoint. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
static VOID xhciTestHeldSecond(PXHCI_CORE hc)
{
    PHCD_PIPE pipe;
    XHCI_TRB ev;
    RDCU_TOKEN leaf;
    XHCI_LOCK_WORD lock;
    ULONG token;
    ULONG first;
    ULONG len;

    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    hc->TestEngine.Ep.State = 0;
    hc->TestEngine.Ep.Block = 0;
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    xhciTestRing(hc);
    token = 0;
    XhciControllerLockAcquire(&hc->Hc, &lock);
    pipe = (hc->TestEngine.Dev != NULL &&
            hc->SlotDevice[hc->TestEngine.Slot] == hc->TestEngine.Dev &&
            !hc->TestEngine.Dev->Gone)
               ? hc->TestEngine.Dev->Pipes[hc->TestEngine.Dci]
               : NULL;
    if (pipe != NULL && pipe->Queue->Head != NULL) {
        token = pipe->Queue->Head->Token;
    }
    XhciControllerLockRelease(&hc->Hc, lock);
    if (pipe == NULL) {
        leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
        XhciInjEpEnd(&hc->TestEngine.Ep);
        RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
        return;
    }
    if (!xhciTestStop(hc, token, &first, &len)) {
        return;
    }
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    hc->TestEngine.Ep.State = XHCI_EP_STATE_HALTED;
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    XhciInjTransferEvent(&ev, first, len, XHCI_CC_USB_TRANSACTION_ERROR,
                         hc->TestEngine.Slot, hc->TestEngine.Dci);
    if (!XhciTestDeliver(hc, &ev)) {
        xhciTestAbandon(hc, 0x40UL);
        return;
    }
    XhciLogNote(&hc->Hc, "qemu.inj.held.second",
                (hc->TestEngine.Slot << 8) | hc->TestEngine.Dci);
}

/* Whether a Reset Endpoint for the target is the soft retry's own, for the
 * TD it still holds (XhciInjCommand's `retrySurvives`): the pipe not paused
 * - every operation that resets a halted endpoint for itself, an abort, a
 * cancel or a client's reset, pauses it - and RetryWanted naming the TD
 * the queue still has at its head with its deferred outcome. Read under
 * the controller lock the queue is kept under, which this function takes
 * itself. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
static ULONG xhciTestRetrySurvives(PXHCI_CORE hc, ULONG slot, ULONG dci)
{
    PHCD_USB_DEVICE dev;
    PHCD_PIPE pipe;
    XHCI_LOCK_WORD lock;
    ULONG token;
    ULONG survives;

    survives = 0;
    if (slot == 0 || slot > XHCI_MAX_SLOTS || dci < 2 || dci > 31) {
        return 0;
    }
    XhciControllerLockAcquire(&hc->Hc, &lock);
    dev = hc->SlotDevice[slot];
    pipe = (dev != NULL && dev == hc->TestEngine.Dev && !dev->Gone)
               ? dev->Pipes[dci]
               : NULL;
    if (pipe != NULL && !pipe->Paused && !pipe->Closed &&
        XhciXferRetryPending(pipe->Queue, &token, NULL) &&
        XhciXferRetryHeadIs(pipe->Queue, token)) {
        survives = 1;
    }
    XhciControllerLockRelease(&hc->Hc, lock);
    return survives;
}

/* Every command the thread issues (xhci_enumctl.c, hcdCommand), before it is
 * sent: the layer's own pass, and so does everything that does not meet
 * the answered endpoint (XhciInjCommand). A Reset Endpoint or Set TR
 * Dequeue the answers cover is completed here without reaching the
 * controller - `*code`, and a Command Completion's DW3 in `*control` -
 * and a held one after the race it holds for, which runs only for the
 * soft retry's own reset (xhciTestRetrySurvives). A command that ends the
 * answers only by succeeding (a Disable Slot, a Configure Endpoint that
 * drops or adds the endpoint, its Address Device or Reset Device, a Set TR
 * Dequeue leaving Error) is sent from here, once, and its completion
 * returned; the answers end on its Success. Returns 1 when this function
 * produced the completion. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
ULONG XhciTestCommand(PXHCI_CORE hc, const XHCI_TRB *trb, PULONG control,
                    PULONG code)
{
    PHCD_USB_DEVICE dev;
    RDCU_TOKEN leaf;
    XHCI_LOCK_WORD lock;
    ULONG verdict;
    ULONG answer;
    ULONG icc;
    ULONG icDrop;
    ULONG icAdd;
    ULONG survives;
    ULONG type;
    ULONG ended;
    ULONG slot;
    ULONG dci;
    ULONG race;

    /* Fault 1D. The cancel's own stream Set TR Dequeue, while armed, goes out
     * for real with the cancelled head TD's first TRB and its cycle; QEMU
     * takes it and writes the Stream Context, which the driver's read-back
     * then meets. */
    if (!hc->TestEngine.OwnCmd && hc->TestEngine.StaleDeq != 0 && hc->TestEngine.StaleSlot != 0 &&
        XHCI_TRB_GET_TYPE(trb->Control) == XHCI_TRB_TYPE_SET_TR_DEQUEUE &&
        XHCI_TRB_GET_SLOT_ID(trb->Control) == hc->TestEngine.StaleSlot &&
        XHCI_TRB_GET_EP_ID(trb->Control) == hc->TestEngine.StaleDci &&
        ((trb->Status >> 16) & 0xFFFFUL) == hc->TestEngine.StaleStream) {
        XHCI_TRB stale;

        stale = *trb;
        stale.Param0 = hc->TestEngine.StalePa | (trb->Param0 & 0x0EUL) |
                       (hc->TestEngine.StaleDcs & 1UL);
        stale.Param1 = 0;
        leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
        if (hc->TestEngine.StaleDeq != 0) {
            hc->TestEngine.StaleDeq--;
        }
        RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
        XhciLogNote(&hc->Hc, "qemu.inj.staledeq",
                    (hc->TestEngine.StaleSlot << 16) | (hc->TestEngine.StaleDci << 8) |
                        (hc->TestEngine.StaleStream & 0xFFUL));
        *code = xhciTestSend(hc, &stale, control);
        return 1;
    }
    /* Fault 1A, before the endpoint faults' own pass. The Stop is sent for
     * real, so the endpoint is truly Stopped; the driver is told Context State
     * Error, and its next read of the context is told Running - the race of a
     * Stop with the endpoint's restart that an Intel 7 Series controller has
     * shown on a stream endpoint. */
    if (!hc->TestEngine.OwnCmd && hc->TestEngine.StopRace != 0 &&
        XHCI_TRB_GET_TYPE(trb->Control) == XHCI_TRB_TYPE_STOP_EP) {
        slot = XHCI_TRB_GET_SLOT_ID(trb->Control);
        dci = XHCI_TRB_GET_EP_ID(trb->Control);
        race = 0;
        XhciControllerLockAcquire(&hc->Hc, &lock);
        dev = (slot >= 1 && slot <= XHCI_MAX_SLOTS) ? hc->SlotDevice[slot]
                                                    : NULL;
        if (dev != NULL && !dev->Gone && dci >= 2 && dci < 32 &&
            dev->Pipes[dci] != NULL && dev->Pipes[dci]->Streams != NULL) {
            race = 1;
        }
        XhciControllerLockRelease(&hc->Hc, lock);
        if (race) {
            answer = xhciTestSend(hc, trb, control);
            if (answer != XHCI_CC_SUCCESS) {
                /* Not proven Stopped: the real outcome, no race. */
                *code = answer;
                return 1;
            }
            leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
            if (hc->TestEngine.StopRace != 0) {
                hc->TestEngine.StopRace--;
            }
            hc->TestEngine.StopRaceSlot = slot;
            hc->TestEngine.StopRaceDci = dci;
            hc->TestEngine.StopRaceReads = 1;
            RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
            XhciLogNote(&hc->Hc, "qemu.inj.stoprace", (slot << 8) | dci);
            *code = XHCI_CC_CONTEXT_STATE_ERROR;
            return 1;
        }
    }
    if (hc->TestEngine.OwnCmd || hc->TestEngine.Ep.Slot == 0) {
        return 0;
    }
    type = XHCI_TRB_GET_TYPE(trb->Control);
    icDrop = 0;
    icAdd = 0;
    if (type == XHCI_TRB_TYPE_CONFIGURE_EP &&
        XhciInputControlContextOffset(&hc->Hc.Layout, &icc) ==
            XHCI_LAYOUT_OK) {
        /* The Input Control Context the command is about to be issued
         * with: Drop flags in DW0, Add flags in DW1. */
        icDrop = XhciCommonAt(&hc->Hc, icc)[0];
        icAdd = XhciCommonAt(&hc->Hc, icc)[1];
    }
    survives = (type == XHCI_TRB_TYPE_RESET_EP)
                   ? xhciTestRetrySurvives(hc, XHCI_TRB_GET_SLOT_ID(trb->Control),
                                         XHCI_TRB_GET_EP_ID(trb->Control))
                   : 0UL;
    answer = XHCI_CC_SUCCESS;
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    verdict = XhciInjCommand(&hc->TestEngine.Ep, trb, icDrop, icAdd, survives,
                             &answer);
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    switch (verdict) {
    case XHCI_INJ_CMD_SEND_END:
        answer = xhciTestSend(hc, trb, control);
        leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
        XhciInjCommandSent(&hc->TestEngine.Ep, XHCI_TRB_GET_SLOT_ID(trb->Control),
                           answer);
        ended = (hc->TestEngine.Ep.Slot == 0) ? 1UL : 0UL;
        RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
        if (ended) {
            /* BULK_TIMEOUT's losing ends with the command that ended the
             * fault, before the recovery that sent it goes on. */
            XhciControllerLockAcquire(&hc->Hc, &lock);
            hc->TestEngine.BulkLose = 0;
            XhciControllerLockRelease(&hc->Hc, lock);
        }
        *code = answer;
        return 1;
    case XHCI_INJ_CMD_ANSWER:
        break;
    case XHCI_INJ_CMD_RING:
        xhciTestHeldRing(hc);
        answer = XHCI_CC_SUCCESS;
        break;
    case XHCI_INJ_CMD_SECOND:
        xhciTestHeldSecond(hc);
        answer = XHCI_CC_SUCCESS;
        break;
    default:
        return 0;
    }
    *code = answer;
    *control = XHCI_TRB_SLOT_ID(XHCI_TRB_GET_SLOT_ID(trb->Control)) |
               XHCI_TRB_TYPE(XHCI_TRB_TYPE_COMMAND_COMPLETION);
    XhciLogNote(&hc->Hc, "qemu.inj.answer",
                (XHCI_TRB_GET_TYPE(trb->Control) << 24) |
                    (XHCI_TRB_GET_SLOT_ID(trb->Control) << 16) |
                    (XHCI_TRB_GET_EP_ID(trb->Control) << 8) | answer);
    return 1;
}

/* The first pipe that fits (XhciInjPipeFits), taken as the target, and its
 * head TD's token; 0 when none does. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
static ULONG xhciTestPick(PXHCI_CORE hc, PULONG token)
{
    PHCD_USB_DEVICE dev;
    PHCD_PIPE pipe;
    XHCI_LOCK_WORD lock;
    ULONG slot;
    ULONG dci;
    ULONG found;

    found = 0;
    XhciControllerLockAcquire(&hc->Hc, &lock);
    for (slot = 1; slot <= XHCI_MAX_SLOTS && !found; slot++) {
        dev = hc->SlotDevice[slot];
        if (dev == NULL) {
            continue;
        }
        for (dci = 2; dci < 32 && !found; dci++) {
            pipe = dev->Pipes[dci];
            if (pipe == NULL ||
                !XhciInjPipeFits(
                    hc->TestEngine.Port, dev->Port, RdcuSvcXhciTestClientPresent((RDCU_HOST *)hc->Host,
                                               RdcuXhciDevHandle(dev)),
                    dev->Hub != NULL, dev->Gone, pipe->TransferType,
                    pipe->EndpointAddress,
                    pipe->Streams != NULL || pipe->StreamId != 0,
                    pipe->Paused || pipe->Closed || pipe->Halted ||
                        pipe->DrainPending || pipe->CancelPending,
                    pipe->Queue->Head != NULL, pipe->Queue->RetryWanted)) {
                continue;
            }
            hc->TestEngine.Dev = dev;
            hc->TestEngine.Slot = slot;
            hc->TestEngine.Dci = dci;
            *token = pipe->Queue->Head->Token;
            found = 1;
        }
    }
    XhciControllerLockRelease(&hc->Hc, lock);
    return found;
}

/* One injection of the armed pipe fault, on the first pipe that fits; none
 * fitting is noted once and tried again next pass. A refused code needs no
 * stop - the cycle's Disable Slot takes the TD back - and waits for the
 * device to leave; a retry or a halt stops the endpoint first. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
static VOID xhciTestPipeFire(PXHCI_CORE hc)
{
    PHCD_PIPE pipe;
    PXHCI_RING ring;
    XHCI_TRB ev;
    RDCU_TOKEN leaf;
    XHCI_LOCK_WORD lock;
    ULONG fault;
    ULONG kind;
    ULONG token;
    ULONG first;
    ULONG len;
    ULONG state;

    fault = hc->TestEngine.Fault;
    if (!xhciTestPick(hc, &token)) {
        if (!hc->TestEngine.WaitNoted) {
            hc->TestEngine.WaitNoted = 1;
            XhciLogNote(&hc->Hc, "qemu.inj.waiting", fault);
        }
        return;
    }
    hc->TestEngine.WaitNoted = 0;
    (VOID)XhciInjSpend(&hc->TestEngine.Left);
    kind = XhciInjKind(fault);
    XHCI_DBG_VALUE("qemu inject: fault/slot/dci",
                   (fault << 16) | (hc->TestEngine.Slot << 8) | hc->TestEngine.Dci);
    XhciLogNote(&hc->Hc, "qemu.inj.ep",
                (fault << 16) | (hc->TestEngine.Slot << 8) | hc->TestEngine.Dci);

    if (kind == XHCI_INJ_KIND_REFUSED) {
        if (fault == XHCI_INJ_EP_NOT_ENABLED) {
            /* As a doorbell for a Disabled endpoint raises it (xHCI 4.7):
             * pointer, length and ED 0. */
            XhciInjTransferEvent(&ev, 0, 0, XHCI_CC_EP_NOT_ENABLED,
                                 hc->TestEngine.Slot, hc->TestEngine.Dci);
        } else {
            XhciControllerLockAcquire(&hc->Hc, &lock);
            pipe = hc->TestEngine.Dev->Pipes[hc->TestEngine.Dci];
            ring = pipe->Ring;
            first = 0;
            len = 0;
            if (pipe->Queue->Head != NULL) {
                first = XhciRingTrbPA(ring, pipe->Queue->Head->FirstIndex);
                len = XHCI_TRB_GET_LENGTH(
                    ring->Base[pipe->Queue->Head->FirstIndex].Status);
            }
            XhciControllerLockRelease(&hc->Hc, lock);
            XhciInjTransferEvent(&ev, first, len, XHCI_INJ_REFUSED_CC,
                                 hc->TestEngine.Slot, hc->TestEngine.Dci);
        }
        if (!XhciTestDeliver(hc, &ev)) {
            XhciLogNote(&hc->Hc, "qemu.inj.undelivered", fault);
        }
        hc->TestEngine.Phase = XHCI_TEST_PHASE_GONE;
        hc->TestEngine.Since = xhciTestTolNow(hc);
        return;
    }

    if (!xhciTestStop(hc, token, &first, &len)) {
        return;
    }
    state = XhciInjHaltStateOf(fault);
    if (kind == XHCI_INJ_KIND_RETRY) {
        XhciInjTransferEvent(&ev, first, len, XHCI_CC_USB_TRANSACTION_ERROR,
                             hc->TestEngine.Slot, hc->TestEngine.Dci);
    } else {
        /* A halt naming no TD: pointer 0, or for the Error variant a TRB
         * of the event ring, which no transfer ring holds. */
        XhciInjTransferEvent(
            &ev, fault == XHCI_INJ_HALT_ERROR ? hc->Hc.EventRing.BasePA : 0UL,
            0, XHCI_CC_STALL, hc->TestEngine.Slot, hc->TestEngine.Dci);
    }
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    if (state != 0) {
        hc->TestEngine.Ep.State = state;
        hc->TestEngine.Ep.Hold = XhciInjHoldOf(fault);
    } else {
        /* HALT_STALE: the real Stopped endpoint, the TD back at its
         * dequeue; a submission's ring may restart it from here. */
        XhciInjEpEnd(&hc->TestEngine.Ep);
    }
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    if (!XhciTestDeliver(hc, &ev)) {
        xhciTestAbandon(hc, 0x40UL);
        return;
    }
    hc->TestEngine.Phase = (fault == XHCI_INJ_HALT_STALE) ? XHCI_TEST_PHASE_STALE
                                                  : XHCI_TEST_PHASE_ANSWERING;
    hc->TestEngine.Since = xhciTestTolNow(hc);
}

/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
VOID XhciTestService(PXHCI_CORE hc)
{
    RDCU_TOKEN leaf;
    XHCI_LOCK_WORD lock;
    ULONG now;
    ULONG same;
    ULONG marked;
    ULONG phase;
    ULONG lost;

    if (hc->TestEngine.Fault == 0 && hc->TestEngine.Phase == XHCI_TEST_PHASE_IDLE &&
        hc->TestEngine.Ep.Slot == 0) {
        return;
    }
    now = xhciTestTolNow(hc);
    same = 0;
    marked = 0;
    if (hc->TestEngine.Phase != XHCI_TEST_PHASE_IDLE || hc->TestEngine.Ep.Slot != 0) {
        XhciControllerLockAcquire(&hc->Hc, &lock);
        same = (hc->TestEngine.Slot != 0 && hc->SlotDevice[hc->TestEngine.Slot] == hc->TestEngine.Dev &&
                hc->TestEngine.Dev != NULL && !hc->TestEngine.Dev->Gone) ? 1UL : 0UL;
        marked = same && XhciTolMarkPending(&hc->TestEngine.Dev->CycleMark);
        XhciControllerLockRelease(&hc->Hc, lock);
    }
    if (hc->TestEngine.Ep.Slot != 0 && !same) {
        leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
        XhciInjEpEnd(&hc->TestEngine.Ep);
        RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    }
    switch (hc->TestEngine.Phase) {
    case XHCI_TEST_PHASE_ANSWERING:
        if (hc->TestEngine.Ep.Slot != 0) {
            return;
        }
        XhciLogNote(&hc->Hc, "qemu.inj.ended", hc->TestEngine.Fault);
        break;
    case XHCI_TEST_PHASE_STALE:
        if (same && marked && now - hc->TestEngine.Since < XHCI_TEST_SETTLE_TICKS) {
            return;
        }
        xhciTestRing(hc);
        XhciLogNote(&hc->Hc, "qemu.inj.stale.ring", same);
        break;
    case XHCI_TEST_PHASE_GONE:
        if (same && now - hc->TestEngine.Since < XHCI_TEST_SETTLE_TICKS) {
            return;
        }
        break;
    case XHCI_TEST_PHASE_BULK_WAIT:
        /* The withholding ended before any TD met it - its
         * device left, or the driver stopped the endpoint - or the fault
         * is carried out now on the TD it holds. */
        if (hc->TestEngine.Ep.Slot == 0) {
            XhciLogNote(&hc->Hc, "qemu.inj.bulk.ended", hc->TestEngine.Fault);
            break;
        }
        phase = xhciTestBulkFire(hc);
        if (phase != XHCI_TEST_PHASE_IDLE) {
            hc->TestEngine.Phase = phase;
            hc->TestEngine.Since = now;
            return;
        }
        break;
    case XHCI_TEST_PHASE_BULK_LOSE:
        /* BULK_TIMEOUT armed: ended unmet - its device left, or the
         * driver's own stop, reset or dequeue move came first - or met,
         * a TD's completion lost, then held until the driver recovers. */
        XhciControllerLockAcquire(&hc->Hc, &lock);
        lost = hc->TestEngine.BulkLost;
        if (hc->TestEngine.Ep.Slot == 0) {
            hc->TestEngine.BulkLose = 0;
        }
        XhciControllerLockRelease(&hc->Hc, lock);
        if (hc->TestEngine.Ep.Slot == 0) {
            XhciLogNote(&hc->Hc, "qemu.inj.bulk.ended", hc->TestEngine.Fault);
            break;
        }
        if (!lost) {
            return;
        }
        (VOID)XhciInjSpend(&hc->TestEngine.Left);
        /* A TRB's physical address: level 4 alone. */
        XhciLogNoteAddress(&hc->Hc, "qemu.inj.bulk.lost",
                           hc->TestEngine.BulkLostFirst);
        hc->TestEngine.Phase = XHCI_TEST_PHASE_BULK_HELD;
        hc->TestEngine.Since = now;
        return;
    case XHCI_TEST_PHASE_BULK_CLEAR:
        if (hc->TestEngine.Ep.Slot != 0 && hc->TestEngine.Ep.Bulk && !hc->TestEngine.Ep.Block) {
            /* Nothing withheld: the losing ends; a completion already
             * lost stays the driver's to recover. */
            leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
            XhciInjEpEnd(&hc->TestEngine.Ep);
            RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
        } else if (hc->TestEngine.Ep.Slot != 0 && hc->TestEngine.Ep.Bulk &&
                   hc->TestEngine.Ep.State == 0) {
            xhciTestBulkRelease(hc);
        }
        XhciLogNote(&hc->Hc, "qemu.inj.bulk.cleared", hc->TestEngine.BulkStream);
        break;
    case XHCI_TEST_PHASE_BULK_HELD:
        XhciControllerLockAcquire(&hc->Hc, &lock);
        lost = hc->TestEngine.BulkLose;
        XhciControllerLockRelease(&hc->Hc, lock);
        if (hc->TestEngine.Ep.Slot != 0 && lost) {
            return;
        }
        /* Ended: the driver's own command, the device's departure, or the
         * lost TD leaving the queue (xhciTestBulkLoseEvent). */
        if (hc->TestEngine.Ep.Slot != 0) {
            leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
            XhciInjEpEnd(&hc->TestEngine.Ep);
            RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
        }
        XhciControllerLockAcquire(&hc->Hc, &lock);
        hc->TestEngine.BulkLose = 0;
        XhciControllerLockRelease(&hc->Hc, lock);
        XhciLogNote(&hc->Hc, "qemu.inj.bulk.released",
                    (hc->TestEngine.BulkLostEvents << 16) | (hc->TestEngine.Slot << 8) |
                        hc->TestEngine.Dci);
        break;
    default:
        break;
    }
    hc->TestEngine.Phase = XHCI_TEST_PHASE_IDLE;
    if (hc->TestEngine.Fault == 0) {
        return;
    }
    if (hc->TestEngine.Left == 0 || XhciInjKind(hc->TestEngine.Fault) == XHCI_INJ_KIND_BULK) {
        XhciLogNote(&hc->Hc, "qemu.inj.done", hc->TestEngine.Fault);
        hc->TestEngine.Fault = 0;
        return;
    }
    xhciTestPipeFire(hc);
}

/* The target endpoint's pipe while its device is still the one the slot
 * names, else NULL. */
/* Context: Deferred or serialized work, controller lock held. Takes no
 * test leaf. */
static PHCD_PIPE xhciTestBulkPipe(PXHCI_CORE hc)
{
    PHCD_USB_DEVICE dev;

    dev = hc->SlotDevice[hc->TestEngine.Slot];
    if (dev == NULL || dev != hc->TestEngine.Dev || dev->Gone) {
        return NULL;
    }
    return dev->Pipes[hc->TestEngine.Dci];
}

/* The ring a stream (0: the endpoint itself) runs on, its pipe in *p. */
/* Context: Deferred or serialized work, controller lock held. Takes no
 * test leaf. */
static PXHCI_RING xhciTestBulkRing(PHCD_PIPE pipe, ULONG stream,
                                 PHCD_PIPE *p)
{
    *p = NULL;
    if (pipe == NULL) {
        return NULL;
    }
    if (stream == 0) {
        if (pipe->Streams != NULL) {
            return NULL;
        }
        *p = pipe;
        return pipe->Ring;
    }
    if (pipe->Streams == NULL || stream > pipe->Streams->Count ||
        pipe->Streams->Pipe[stream] == NULL) {
        return NULL;
    }
    *p = pipe->Streams->Pipe[stream];
    return pipe->Streams->Ring[stream];
}

/* Every TD the withholding held back started: the endpoint rung, or each
 * of its streams with one queued, by hcdCfgStreamKick's checks.
 * Controller lock taken. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
static VOID xhciTestBulkKick(PXHCI_CORE hc)
{
    PHCD_PIPE pipe;
    PHCD_PIPE p;
    XHCI_LOCK_WORD lock;
    ULONG id;

    XhciControllerLockAcquire(&hc->Hc, &lock);
    pipe = xhciTestBulkPipe(hc);
    if (pipe != NULL && !pipe->Closed && !HCD_DEV_FROZEN(pipe->Device)) {
        if (pipe->Streams == NULL) {
            if (pipe->Queue->Count != 0 && !pipe->Paused) {
                XhciWriteDoorbell(&hc->Hc, hc->TestEngine.Slot, hc->TestEngine.Dci);
            }
        } else {
            for (id = 1; id <= pipe->Streams->Count; id++) {
                p = pipe->Streams->Pipe[id];
                if (p != NULL && p->Queue->Count != 0 && !p->Paused &&
                    !p->Closed) {
                    XhciWriteDoorbell(&hc->Hc, hc->TestEngine.Slot,
                                      XhciStreamDoorbell(hc->TestEngine.Dci, id));
                }
            }
        }
    }
    XhciControllerLockRelease(&hc->Hc, lock);
}

/* The withholding ended by the layer itself, and every TD it held
 * started. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
static VOID xhciTestBulkRelease(PXHCI_CORE hc)
{
    RDCU_TOKEN leaf;

    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    XhciInjEpEnd(&hc->TestEngine.Ep);
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    xhciTestBulkKick(hc);
}

/* xhciTestAbandon for a bulk fault: counted and noted the same, and every
 * stream rung, not stream 0 alone. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
static VOID xhciTestBulkAbandon(PXHCI_CORE hc, ULONG why)
{
    RDCU_TOKEN leaf;

    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    hc->TestEngine.Ep.Abandoned++;
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    XhciLogNote(&hc->Hc, "qemu.inj.abandon",
                (hc->TestEngine.Slot << 16) | (hc->TestEngine.Dci << 8) | why);
    xhciTestBulkRelease(hc);
}

/* The attempt given up after the QEMU stream resync could not finish: counted
 * and noted as an abandon (0x44), the withholding ended - and nothing rung,
 * since a stream may still be unrepaired; the controller reset the resync
 * requested invalidates the endpoint. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
static VOID xhciTestBulkGiveUp(PXHCI_CORE hc)
{
    RDCU_TOKEN leaf;

    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    hc->TestEngine.Ep.Abandoned++;
    XhciInjEpEnd(&hc->TestEngine.Ep);
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    XhciLogNote(&hc->Hc, "qemu.inj.abandon",
                (hc->TestEngine.Slot << 16) | (hc->TestEngine.Dci << 8) | 0x44UL);
}

/* `index` within the TD [first, last] of one ring, the TD wrapping past
 * the Link when last precedes first; the Link itself is never a TD's. */
/* Context: Any context with the supplied ring geometry stable. Takes no
 * lock. */
static ULONG xhciTestInTd(const XHCI_RING *ring, ULONG index, ULONG first,
                        ULONG last)
{
    if (index + 1UL == ring->Trbs) {
        return 0;
    }
    if (first <= last) {
        return index >= first && index <= last;
    }
    return index >= first || index <= last;
}

/* The transfer with `token` still on the queue, or NULL. Controller lock
 * held. */
/* Context: Deferred or serialized work, controller lock held. Takes no
 * test leaf. */
static PXHCI_TRANSFER xhciTestTdOf(PHCD_PIPE p, ULONG token)
{
    PXHCI_TRANSFER t;

    for (t = p->Queue->Head; t != NULL; t = t->Next) {
        if (t->Token == token) {
            return t;
        }
    }
    return NULL;
}

/* BULK_TIMEOUT's hook in the drain, with the controller lock held. Armed,
 * the first Transfer Event of the target endpoint whose pointer - its high
 * word 0 - lies on the endpoint's ring, or one stream's, inside the TD at
 * that ring's head is lost, and that TD (by its ring and token) becomes
 * the lost one. From then every Transfer Event on that one ring is lost
 * too, so neither a short's tail nor a successor's completion reaches the
 * engine, which would otherwise sweep the lost TD as failed: the TD stays
 * outstanding, with the controller past it, until the driver's own stop, reset
 * or dequeue move ends the losing as it is sent (XhciTestCommand) or the TD
 * leaves the queue - then nothing more is lost. Events of other rings pass.
 * Returns 1 to swallow the event. */
/* Context: Deferred or serialized work, controller lock held. Takes no
 * test leaf; the controller lock protects the loss watch. */
static ULONG xhciTestBulkLoseEvent(PXHCI_CORE hc, const XHCI_TRB *ev)
{
    PHCD_PIPE pipe;
    PHCD_PIPE p;
    PXHCI_RING ring;
    PXHCI_TRANSFER head;
    ULONG index;
    ULONG id;
    ULONG lo;
    ULONG hi;

    if (XHCI_TRB_GET_TYPE(ev->Control) != XHCI_TRB_TYPE_TRANSFER_EVENT ||
        XHCI_TRB_GET_SLOT_ID(ev->Control) != hc->TestEngine.Slot ||
        XHCI_TRB_GET_EP_ID(ev->Control) != hc->TestEngine.Dci ||
        XHCI_EVENT_IS_EVENT_DATA(ev->Control) || ev->Param1 != 0) {
        return 0;
    }
    pipe = xhciTestBulkPipe(hc);
    if (pipe == NULL) {
        hc->TestEngine.BulkLose = 0;
        return 0;
    }
    if (hc->TestEngine.BulkLost) {
        ring = xhciTestBulkRing(pipe, hc->TestEngine.BulkStream, &p);
        if (ring == NULL || xhciTestTdOf(p, hc->TestEngine.BulkLostToken) == NULL) {
            /* The lost TD has left the queue: the fault is over. */
            hc->TestEngine.BulkLose = 0;
            return 0;
        }
        if (XhciRingIndexFromPA(ring, ev->Param0, &index) != XHCI_RING_OK) {
            return 0;
        }
        hc->TestEngine.BulkLostEvents++;
        return 1;
    }
    lo = (pipe->Streams != NULL) ? 1UL : 0UL;
    hi = (pipe->Streams != NULL) ? pipe->Streams->Count : 0UL;
    for (id = lo; id <= hi; id++) {
        ring = xhciTestBulkRing(pipe, id, &p);
        if (ring == NULL || p->Queue->Head == NULL ||
            XhciRingIndexFromPA(ring, ev->Param0, &index) != XHCI_RING_OK) {
            continue;
        }
        head = p->Queue->Head;
        if (!xhciTestInTd(ring, index, head->FirstIndex, head->LastIndex)) {
            return 0;
        }
        hc->TestEngine.BulkLost = 1;
        hc->TestEngine.BulkLostToken = head->Token;
        hc->TestEngine.BulkLostFirst = XhciRingTrbPA(ring, head->FirstIndex);
        hc->TestEngine.BulkStream = id;
        hc->TestEngine.BulkLostEvents = 1;
        return 1;
    }
    return 0;
}

/* A bulk fault armed: the first bulk endpoint of a published device at the
 * port (0 any) whose address is `address` (0: the first bulk IN) has its
 * doorbells withheld from now. Refused when another fault is armed or in
 * flight or no endpoint fits. Returns 1 when armed. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
static ULONG xhciTestArmBulk(PXHCI_CORE hc, ULONG fault, ULONG port,
                           ULONG address)
{
    PHCD_USB_DEVICE dev;
    PHCD_PIPE pipe;
    XHCI_LOCK_WORD lock;
    RDCU_TOKEN leaf;
    ULONG slot;
    ULONG dci;
    ULONG found;

    found = 0;
    XhciControllerLockAcquire(&hc->Hc, &lock);
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    if (hc->TestEngine.Fault != 0 || hc->TestEngine.Phase != XHCI_TEST_PHASE_IDLE ||
        hc->TestEngine.Ep.Slot != 0 || hc->TestEngine.Ep.Ep0Want != 0) {
        RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
        XhciControllerLockRelease(&hc->Hc, lock);
        return 0;
    }
    for (slot = 1; slot <= XHCI_MAX_SLOTS && !found; slot++) {
        dev = hc->SlotDevice[slot];
        if (dev == NULL || dev->Gone || !RdcuSvcXhciTestClientPresent((RDCU_HOST *)hc->Host,
                                              RdcuXhciDevHandle(dev)) || dev->Hub != NULL ||
            (port != 0 && dev->Port != port)) {
            continue;
        }
        for (dci = 2; dci < 32 && !found; dci++) {
            pipe = dev->Pipes[dci];
            if (pipe == NULL || pipe->Closed ||
                pipe->TransferType != XHCI_PIPE_XFER_BULK) {
                continue;
            }
            if (address != 0 ? pipe->EndpointAddress != address
                             : (pipe->EndpointAddress & 0x80UL) == 0) {
                continue;
            }
            hc->TestEngine.Dev = dev;
            hc->TestEngine.Slot = slot;
            hc->TestEngine.Dci = dci;
            hc->TestEngine.Ep.Slot = slot;
            hc->TestEngine.Ep.Dci = dci;
            hc->TestEngine.Ep.State = 0;
            hc->TestEngine.Ep.Bulk = 1;
            hc->TestEngine.Fault = fault;
            hc->TestEngine.Left = 1;
            hc->TestEngine.BulkStream = 0;
            if (fault == XHCI_INJ_BULK_TIMEOUT) {
                /* No doorbell withheld: QEMU runs the TD and its
                 * completion is lost on the way to the driver. */
                hc->TestEngine.Ep.Block = 0;
                hc->TestEngine.BulkLose = 1;
                hc->TestEngine.BulkLost = 0;
                hc->TestEngine.BulkLostEvents = 0;
                hc->TestEngine.Phase = XHCI_TEST_PHASE_BULK_LOSE;
            } else {
                hc->TestEngine.Ep.Block = 1;
                hc->TestEngine.Phase = XHCI_TEST_PHASE_BULK_WAIT;
            }
            found = 1;
        }
    }
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    XhciControllerLockRelease(&hc->Hc, lock);
    if (found) {
        hc->TestEngine.Since = xhciTestTolNow(hc);
        XhciLogNote(&hc->Hc, "qemu.inj.bulk.armed",
                    (fault << 16) | (hc->TestEngine.Slot << 8) | hc->TestEngine.Dci);
    }
    return found;
}

/* The TD the withheld doorbell left on a ring - the endpoint's, or the
 * lowest stream's that has one: its token, stream, last TRB and that
 * TRB's length, and the ring position after the TD with the cycle that
 * position carries or will carry (one Link crossing separates it from the
 * producer when it lies past the enqueue: XhciRingDequeueCycle's rule, at
 * that index). 0 when no TD waits yet. Controller lock taken. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
static ULONG xhciTestBulkHead(PXHCI_CORE hc, PULONG token, PULONG stream,
                            PULONG lastPA, PULONG lastLen, PULONG afterPA,
                            PULONG afterCycle)
{
    PHCD_PIPE pipe;
    PHCD_PIPE p;
    PXHCI_RING ring;
    PXHCI_TRANSFER head;
    XHCI_LOCK_WORD lock;
    ULONG id;
    ULONG first;
    ULONG last;
    ULONG after;
    ULONG found;

    found = 0;
    XhciControllerLockAcquire(&hc->Hc, &lock);
    pipe = xhciTestBulkPipe(hc);
    first = 0;
    last = (pipe != NULL && pipe->Streams != NULL) ? pipe->Streams->Count : 0;
    if (pipe != NULL && pipe->Streams != NULL) {
        first = 1;
    }
    for (id = first; pipe != NULL && id <= last && !found; id++) {
        ring = xhciTestBulkRing(pipe, id, &p);
        if (ring == NULL || p->Queue->Head == NULL) {
            continue;
        }
        head = p->Queue->Head;
        *token = head->Token;
        *stream = id;
        *lastPA = XhciRingTrbPA(ring, head->LastIndex);
        *lastLen = XHCI_TRB_GET_LENGTH(ring->Base[head->LastIndex].Status);
        after = XhciRingNextIndex(ring, head->LastIndex);
        *afterPA = XhciRingTrbPA(ring, after);
        *afterCycle = (after > ring->Enqueue) ? (ring->Cycle ^ 1UL)
                                              : ring->Cycle;
        found = 1;
    }
    XhciControllerLockRelease(&hc->Hc, lock);
    return found;
}

/* A dequeue move on one stream (0: the endpoint), the layer's own command.
 * Returns its completion code. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
static ULONG xhciTestBulkSetDequeue(PXHCI_CORE hc, ULONG stream, ULONG pa,
                                  ULONG cycle)
{
    XHCI_TRB trb;
    PHCD_PIPE ep;
    XHCI_LOCK_WORD lock;
    ULONG contract;
    ULONG built;

    /* Never on an endpoint held to the stream contract, whose streams get no
     * Set TR Dequeue from anyone; the attempt fails, and its caller abandons
     * the injection. */
    XhciControllerLockAcquire(&hc->Hc, &lock);
    ep = (hc->TestEngine.Dev != NULL && hc->SlotDevice[hc->TestEngine.Slot] == hc->TestEngine.Dev &&
          !hc->TestEngine.Dev->Gone)
             ? hc->TestEngine.Dev->Pipes[hc->TestEngine.Dci]
             : NULL;
    contract = (ep != NULL && ep->StreamContract) ? 1UL : 0UL;
    XhciControllerLockRelease(&hc->Hc, lock);
    if (contract) {
        XhciLogNote(&hc->Hc, "qemu.inj.contract",
                    (hc->TestEngine.Slot << 16) | (hc->TestEngine.Dci << 8) | stream);
        return XHCI_CC_INVALID;
    }
    if (stream == 0) {
        built = XhciTrbSetTrDequeue(&trb, hc->TestEngine.Slot, hc->TestEngine.Dci, pa,
                                    cycle) == XHCI_RING_OK;
    } else {
        built = XhciStreamSetDequeueTrb(&trb, hc->TestEngine.Slot, hc->TestEngine.Dci,
                                        stream, pa, cycle,
                                        XHCI_STREAM_SCT_PRIMARY_TR) ==
                XHCI_STREAM_OK;
    }
    return built ? xhciTestOwnCommand(hc, &trb) : XHCI_CC_INVALID;
}

/* xhciTestStop for a bulk TD on the endpoint or one of its streams: the
 * layer's Stop Endpoint with its Stopped event swallowed, and the TD named
 * by `token` confirmed at the dequeue - the Endpoint Context's, or the
 * stream's Stream Context's - and put back with a dequeue move when the
 * controller fetched it ahead with nothing moved. Returns 1 with the TD's
 * first TRB and length and the swallowed event's code, pointer and
 * residual (*seen 0 when none came); otherwise the attempt is abandoned.
 * The doorbells stay withheld. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
static ULONG xhciTestBulkStop(PXHCI_CORE hc, ULONG stream, ULONG token,
                            PULONG firstPA, PULONG firstLen,
                            PULONG firstCycle, PULONG seen,
                            PULONG seenCode, PULONG seenPA,
                            PULONG seenResidual)
{
    PHCD_PIPE pipe;
    PHCD_PIPE p;
    PXHCI_RING ring;
    PXHCI_TRANSFER head;
    XHCI_TRB trb;
    RDCU_TOKEN leaf;
    XHCI_LOCK_WORD lock;
    ULONG code;
    ULONG verdict;
    ULONG same;
    ULONG first;
    ULONG len;
    ULONG dcs;
    ULONG deq;
    ULONG resync;

    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    XhciInjEpWatch(&hc->TestEngine.Ep, hc->TestEngine.Slot, hc->TestEngine.Dci);
    hc->TestEngine.Ep.Bulk = 1;
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    code = 0;
    if (XhciTrbStopEndpoint(&trb, hc->TestEngine.Slot, hc->TestEngine.Dci, 0) ==
        XHCI_RING_OK) {
        code = xhciTestOwnCommand(hc, &trb);
    }
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    hc->TestEngine.Ep.Watch = 0;
    *seen = hc->TestEngine.Ep.StopSeen;
    *seenPA = hc->TestEngine.Ep.StopPA;
    *seenCode = hc->TestEngine.Ep.StopCode;
    *seenResidual = hc->TestEngine.Ep.StopResidual;
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    if (code != XHCI_CC_SUCCESS) {
        xhciTestBulkAbandon(hc, 0x80UL | (code & 0x7FUL));
        return 0;
    }

    verdict = XHCI_INJ_STOP_BROKEN;
    same = 0;
    first = 0;
    len = 0;
    dcs = 0;
    XhciControllerLockAcquire(&hc->Hc, &lock);
    pipe = xhciTestBulkPipe(hc);
    ring = xhciTestBulkRing(pipe, stream, &p);
    head = (ring != NULL) ? p->Queue->Head : NULL;
    if (head != NULL) {
        same = (head->Token == token) ? 1UL : 0UL;
        first = XhciRingTrbPA(ring, head->FirstIndex);
        len = XHCI_TRB_GET_LENGTH(ring->Base[head->FirstIndex].Status);
        dcs = ring->Base[head->FirstIndex].Control & XHCI_TRB_CYCLE;
        deq = (stream == 0)
                  ? xhciTestCtxDequeue(hc, hc->TestEngine.Slot, hc->TestEngine.Dci)
                  : (((volatile ULONG *)((PUCHAR)pipe->Streams->Va +
                                         stream * 16UL))[0] &
                     XHCI_EP_DEQUEUE_MASK);
        verdict = XhciInjStopVerdict(
            deq, first, XhciInjAfterPA(ring->BasePA, head->LastIndex),
            head->TrbCount == 1, len, *seen, *seenPA, *seenCode,
            *seenResidual);
    }
    XhciControllerLockRelease(&hc->Hc, lock);

    if (verdict == XHCI_INJ_STOP_REPOINT) {
        verdict = XHCI_INJ_STOP_BROKEN;
        if (xhciTestBulkSetDequeue(hc, stream, first, dcs) == XHCI_CC_SUCCESS) {
            leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
            hc->TestEngine.Ep.Repointed++;
            RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
            verdict = XHCI_INJ_STOP_OK;
        }
    }
    /* The stream resync QEMU's xHCI owes after this stop, which the command
     * path leaves to the layer's own stop so the verdict above read the Stream
     * Context as QEMU left it; before anything is rung or delivered, the
     * doorbells still withheld. One that had to stop the endpoint again - QEMU
     * restarted it on its own, and may have moved the TD the verdict found
     * untouched - or gave up ends the attempt: abandoned (0x43) after a
     * re-stop, given up with nothing rung (0x44) when the resync failed and
     * requested the controller reset. */
    resync = HcdCfgQemuStreamResync(hc, hc->TestEngine.Slot, hc->TestEngine.Dci);
    if (resync == HCD_RESYNC_FAILED) {
        xhciTestBulkGiveUp(hc);
        return 0;
    }
    if (resync != HCD_RESYNC_CLEAN) {
        xhciTestBulkAbandon(hc, 0x43UL);
        return 0;
    }
    if (verdict != XHCI_INJ_STOP_OK || !same) {
        /* Already fetched or moved on - QEMU's device wakeup can start a
         * stream behind a withheld doorbell: refused, not reported as
         * held. */
        xhciTestBulkAbandon(hc, (verdict << 1) | same);
        return 0;
    }
    *firstPA = first;
    *firstLen = len;
    *firstCycle = dcs ? 1UL : 0UL;
    return 1;
}

/* BULK_WAIT's step: once a TD waits behind the withheld doorbell, the
 * armed fault is carried out on it. Returns the phase to go on in. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
static ULONG xhciTestBulkFire(PXHCI_CORE hc)
{
    XHCI_TRB ev;
    RDCU_TOKEN leaf;
    ULONG token;
    ULONG stream;
    ULONG lastPA;
    ULONG lastLen;
    ULONG afterPA;
    ULONG afterCycle;
    ULONG first;
    ULONG len;
    ULONG cycle;
    ULONG seen;
    ULONG seenCode;
    ULONG seenPA;
    ULONG seenResidual;
    ULONG fault;
    ULONG tries;
    ULONG delivered;

    fault = hc->TestEngine.Fault;
    if (!xhciTestBulkHead(hc, &token, &stream, &lastPA, &lastLen, &afterPA,
                        &afterCycle)) {
        return XHCI_TEST_PHASE_BULK_WAIT;
    }
    hc->TestEngine.BulkStream = stream;
    (VOID)XhciInjSpend(&hc->TestEngine.Left);
    XhciLogNote(&hc->Hc, "qemu.inj.bulk",
                (fault << 24) | (stream << 16) | (hc->TestEngine.Slot << 8) |
                    hc->TestEngine.Dci);
    if (fault == XHCI_INJ_BULK_SHORT && lastLen < 2) {
        xhciTestBulkAbandon(hc, 0x41UL);
        return XHCI_TEST_PHASE_IDLE;
    }
    if (!xhciTestBulkStop(hc, stream, token, &first, &len, &cycle, &seen,
                        &seenCode, &seenPA, &seenResidual)) {
        return XHCI_TEST_PHASE_IDLE;
    }
    UNREFERENCED_PARAMETER(cycle);
    switch (fault) {
    case XHCI_INJ_BULK_STOP:
        /* The stop the controller reported for the TD, handed to the driver as
         * it came; QEMU reports none for a TD it never fetched, so then the
         * event a stop at a TD's start gives: its first TRB, nothing moved. */
        if (seen && seenPA == first) {
            XhciInjTransferEvent(&ev, seenPA, seenResidual, seenCode,
                                 hc->TestEngine.Slot, hc->TestEngine.Dci);
        } else {
            XhciInjTransferEvent(&ev, first, len, XHCI_CC_STOPPED,
                                 hc->TestEngine.Slot, hc->TestEngine.Dci);
        }
        XhciLogNote(&hc->Hc, "qemu.inj.bulk.stopped",
                    (seen << 8) | (seen ? seenCode : 0UL));
        if (!XhciTestDeliver(hc, &ev)) {
            XhciLogNote(&hc->Hc, "qemu.inj.undelivered", fault);
        }
        xhciTestBulkRelease(hc);
        return XHCI_TEST_PHASE_IDLE;
    case XHCI_INJ_BULK_ERROR:
        leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
        hc->TestEngine.Ep.State = XHCI_EP_STATE_HALTED;
        hc->TestEngine.Ep.Hold = XHCI_INJ_HOLD_NONE;
        RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
        XhciInjTransferEvent(&ev, first, len, XHCI_CC_USB_TRANSACTION_ERROR,
                             hc->TestEngine.Slot, hc->TestEngine.Dci);
        if (!XhciTestDeliver(hc, &ev)) {
            xhciTestBulkAbandon(hc, 0x40UL);
            return XHCI_TEST_PHASE_IDLE;
        }
        return XHCI_TEST_PHASE_ANSWERING;
    case XHCI_INJ_BULK_SHORT:
        /* The controller past the TD before the driver retires it, so the
         * next doorbell starts the next TD and never this one again. */
        if (xhciTestBulkSetDequeue(hc, stream, afterPA, afterCycle) !=
            XHCI_CC_SUCCESS) {
            xhciTestBulkAbandon(hc, 0x42UL);
            return XHCI_TEST_PHASE_IDLE;
        }
        /* On the TD's last TRB, which carries its IOC: one event ends it,
         * with no trailing event to follow (xHCI 4.10.1.1). The dequeue is
         * past the TD already, so the event must reach the driver: tried
         * again. */
        XhciInjTransferEvent(&ev, lastPA, lastLen / 2, XHCI_CC_SHORT_PACKET,
                             hc->TestEngine.Slot, hc->TestEngine.Dci);
        delivered = 0;
        for (tries = 0; tries < 3 && !delivered; tries++) {
            delivered = XhciTestDeliver(hc, &ev);
        }
        if (!delivered) {
            /* Never rewound: a successor may have run meanwhile. The TD is
             * then a lost completion, as code 14's, for the driver's own
             * timeout. */
            XhciLogNote(&hc->Hc, "qemu.inj.undelivered", fault);
        }
        xhciTestBulkRelease(hc);
        return XHCI_TEST_PHASE_IDLE;
    default:
        xhciTestBulkRelease(hc);
        return XHCI_TEST_PHASE_IDLE;
    }
}

/* An endpoint fault armed: refused while another is armed or in flight, so
 * the guest ends one (CLEAR) before it aims the next. Returns 1 when
 * armed. */
/* Context: Serialized work, unlocked on entry. Takes the test leaf. */
static ULONG xhciTestArmEndpoint(PXHCI_CORE hc, ULONG fault, ULONG port,
                               ULONG arg)
{
    RDCU_TOKEN leaf;
    ULONG armed;

    armed = 0;
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    if (hc->TestEngine.Fault == 0 && hc->TestEngine.Phase == XHCI_TEST_PHASE_IDLE &&
        hc->TestEngine.Ep.Slot == 0 && hc->TestEngine.Ep.Ep0Want == 0) {
        armed = 1;
        if (XhciInjKind(fault) == XHCI_INJ_KIND_EP0) {
            XhciInjEp0Arm(&hc->TestEngine.Ep, fault, port, XhciInjLostCount(arg));
        } else {
            hc->TestEngine.Fault = fault;
            hc->TestEngine.Left = XhciInjLostCount(arg);
            hc->TestEngine.Port = port;
            hc->TestEngine.WaitNoted = 0;
        }
    }
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    return armed;
}

/* CLEAR's half for the endpoint faults: nothing further is injected, and
 * an injected event no drain has taken is withdrawn; an injection in
 * flight runs to its end, so no endpoint is left Stopped under a driver
 * that believes it halted. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
static VOID xhciTestDisarmEndpoint(PXHCI_CORE hc)
{
    RDCU_TOKEN leaf;
    XHCI_LOCK_WORD lock;

    hc->TestEngine.Fault = 0;
    hc->TestEngine.Left = 0;
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    XhciInjEp0Arm(&hc->TestEngine.Ep, 0, 0, 0);
    hc->TestEngine.Ep.EvPending = 0;
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    /* A bulk doorbell still withheld with nothing emulated is
     * given back by the next thread pass, under the power gate with the
     * controller running (XhciTestService), never from here. */
    if (hc->TestEngine.Phase == XHCI_TEST_PHASE_BULK_WAIT ||
        hc->TestEngine.Phase == XHCI_TEST_PHASE_BULK_HELD ||
        hc->TestEngine.Phase == XHCI_TEST_PHASE_BULK_LOSE) {
        hc->TestEngine.Phase = XHCI_TEST_PHASE_BULK_CLEAR;
    }
    /* Nothing more is lost from now. */
    XhciControllerLockAcquire(&hc->Hc, &lock);
    hc->TestEngine.BulkLose = 0;
    XhciControllerLockRelease(&hc->Hc, lock);
}

/* The place of the device a command or a transfer names: its root port and
 * route, 0 and 0 when no record holds the slot. */
/* Context: Deferred or serialized work, controller lock held. Takes no
 * test leaf. */
static VOID xhciTestHangPlace(PXHCI_CORE hc, ULONG slot, PULONG port,
                            PULONG route)
{
    PHCD_USB_DEVICE dev;

    *port = 0;
    *route = 0;
    if (slot == 0 || slot > XHCI_MAX_SLOTS) {
        return;
    }
    dev = hc->SlotDevice[slot];
    if (dev != NULL) {
        *port = dev->Port;
        *route = dev->Route;
    }
}

/* A command that fits is marked for the submit about to be made
 * (its type and slot); nothing is spent here. The doorbell of that very
 * command, once the engine has placed it, spends the count and withholds
 * (XhciTestCmdDoorbell); XhciTestHangSubmitted ends the mark whatever the submit
 * answered, so a refused or busy submission leaves nothing for a later
 * command's doorbell to take. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
VOID XhciTestHangCommand(PXHCI_CORE hc, const XHCI_TRB *trb)
{
    RDCU_TOKEN leaf;
    XHCI_LOCK_WORD lockIrql;
    ULONG port;
    ULONG route;
    ULONG type;
    ULONG slot;

    if (hc->TestEngine.Hang.Fault == 0 || hc->TestEngine.OwnCmd) {
        return;
    }
    type = XHCI_TRB_GET_TYPE(trb->Control);
    slot = XHCI_TRB_GET_SLOT_ID(trb->Control);
    XhciControllerLockAcquire(&hc->Hc, &lockIrql);
    xhciTestHangPlace(hc, slot, &port, &route);
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    if (XhciInjHangCmdFits(&hc->TestEngine.Hang, type, port, route)) {
        hc->TestEngine.Hang.HoldNext = 1;
        hc->TestEngine.Hang.HoldType = type;
        hc->TestEngine.Hang.HoldSlot = slot;
        hc->TestEngine.Hang.HoldRec = 0;
    } else if (XhciInjHangRecoveryFits(&hc->TestEngine.Hang, type, slot,
                                       XHCI_TRB_GET_EP_ID(trb->Control))) {
        /* The latched slot's recovery command, matched by its slot rather than
         * its place, since the device's record may already be going. */
        hc->TestEngine.Hang.HoldNext = 1;
        hc->TestEngine.Hang.HoldType = type;
        hc->TestEngine.Hang.HoldSlot = slot;
        hc->TestEngine.Hang.HoldRec = 1;
    }
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    XhciControllerLockRelease(&hc->Hc, lockIrql);
}

/* The submit has answered (placed, refused or busy): the mark
 * ends. */
/* Context: Serialized work, unlocked on entry. Takes the test leaf. */
VOID XhciTestHangSubmitted(PXHCI_CORE hc)
{
    RDCU_TOKEN leaf;

    if (!hc->TestEngine.Hang.HoldNext) {
        return;
    }
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    hc->TestEngine.Hang.HoldNext = 0;
    hc->TestEngine.Hang.HoldType = 0;
    hc->TestEngine.Hang.HoldSlot = 0;
    hc->TestEngine.Hang.HoldRec = 0;
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
}

/* The command doorbell: withheld only when the command the
 * engine has just made outstanding is the marked one (its type and slot,
 * from the submit that placed it), and only then is the count spent. */
/* Context: Deferred or serialized work, controller lock held. Takes the
 * test leaf. */
ULONG XhciTestCmdDoorbell(PXHCI_EXTENSION ext)
{
    PXHCI_CORE hc;
    RDCU_TOKEN leaf;
    ULONG held;
    ULONG rec;
    ULONG type;
    ULONG port;
    ULONG route;
    ULONG slot;

    hc = XhciCoreFromExt(ext);
    if (!hc->TestEngine.Hang.HoldNext) {
        return 0;
    }
    held = 0;
    rec = 0;
    type = 0;
    port = 0;
    slot = 0;
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    if (hc->TestEngine.Hang.HoldNext && ext->CommandTrbPA != 0 &&
        ext->CommandType == hc->TestEngine.Hang.HoldType &&
        XHCI_TRB_GET_SLOT_ID(ext->CommandControl) == hc->TestEngine.Hang.HoldSlot) {
        slot = hc->TestEngine.Hang.HoldSlot;
        type = hc->TestEngine.Hang.HoldType;
        if (hc->TestEngine.Hang.HoldRec) {
            /* The recovery command, consumed only here, at the
             * doorbell of the command the engine has placed. */
            if (XhciInjHangRecoveryTake(
                    &hc->TestEngine.Hang, type, slot,
                    XHCI_TRB_GET_EP_ID(ext->CommandControl))) {
                held = 1;
                rec = 1;
                hc->TestEngine.Hang.HeldPA = ext->CommandTrbPA;
            }
        } else {
            xhciTestHangPlace(hc, slot, &port, &route);
            if (XhciInjHangCmd(&hc->TestEngine.Hang, type, port, route)) {
                held = 1;
                hc->TestEngine.Hang.HeldPA = ext->CommandTrbPA;
                XhciInjHangLatch(&hc->TestEngine.Hang, slot, xhciTestTolNow(hc));
            }
        }
        hc->TestEngine.Hang.HoldNext = 0;
        hc->TestEngine.Hang.HoldType = 0;
        hc->TestEngine.Hang.HoldSlot = 0;
        hc->TestEngine.Hang.HoldRec = 0;
    }
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    if (rec) {
        XHCI_DBG_VALUE("qemu inject: recovery command withheld, slot/type",
                       (slot << 8) | type);
        XhciLogNoteLocked(ext, "qemu.inj.hang.recovery",
                          (hc->TestEngine.Hang.Fault << 24) | (slot << 16) |
                              (type << 8) | hc->TestEngine.Hang.Outcome);
    } else if (held) {
        XhciLogNoteLocked(ext, "qemu.inj.hang",
                          (hc->TestEngine.Hang.Fault << 24) | (port << 16) |
                              (slot << 8) | hc->TestEngine.Hang.Outcome);
    }
    if (held) {
        RdcuSvcXhciTestCommandHeld((RDCU_HOST *)hc->Host, slot, ext->CommandTrbPA,
                                  xhciTestTolNow(hc));
    }
    return held;
}

/* Context: Deferred or serialized work, controller lock held. Takes the
 * test leaf. */
VOID XhciTestCmdAbortWritten(PXHCI_EXTENSION ext)
{
    PXHCI_CORE hc;
    XHCI_TRB ev[2];
    RDCU_TOKEN leaf;
    ULONG count;
    ULONG rewrite;
    ULONG ring;
    ULONG held;
    ULONG index;
    ULONG badPA;

    hc = XhciCoreFromExt(ext);
    if (hc->TestEngine.Hang.HeldPA == 0) {
        return;
    }
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    held = hc->TestEngine.Hang.HeldPA;
    if (held != ext->CommandTrbPA) {
        /* Not the command it withheld: nothing to act out. */
        RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
        return;
    }
    badPA = XhciRingTrbPA(&ext->CommandRing, ext->CommandRing.Trbs - 1) +
            2UL * XHCI_TRB_BYTES;
    count = XhciInjHangEvents(XhciInjHangActOutcome(hc->TestEngine.Hang.Outcome),
                              held,
                              held + XHCI_TRB_BYTES, badPA, ev, &rewrite,
                              &ring);
    hc->TestEngine.Hang.HeldPA = 0;
    if (rewrite &&
        XhciRingIndexFromPA(&ext->CommandRing, held, &index) == XHCI_RING_OK &&
        XhciRingNoOpAtType(&ext->CommandRing, index,
                           XHCI_TRB_TYPE_NOOP_COMMAND) == XHCI_RING_OK) {
        /* The layer's own No Op, never the engine's marker: its
         * completion is swallowed here (XhciTestEventSwallow). */
        hc->TestEngine.Hang.NoOpPA = held;
    }
    if (ring) {
        hc->TestEngine.Hang.StopOwedPA = held;
    }
    hc->TestEngine.HangEvN = count;
    hc->TestEngine.HangEvAt = 0;
    if (count > 0) {
        hc->TestEngine.HangEv[0] = ev[0];
    }
    if (count > 1) {
        hc->TestEngine.HangEv[1] = ev[1];
    }
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    XhciLogNoteLocked(ext, "qemu.inj.outcome",
                      (hc->TestEngine.Hang.Outcome << 8) | count);
    if (ring) {
        XhciWriteDoorbell(ext, XHCI_DB_COMMAND, 0);
    }
    if (count > 0) {
        RdcuSvcKick((RDCU_HOST *)hc->Host);
    }
}

/* Context: Serialized work, unlocked on entry. Takes the test leaf. */
VOID XhciTestHangLate(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    RDCU_TOKEN leaf;
    ULONG armed;
    ULONG withheld;

    if (hc->TestEngine.Hang.Fault != XHCI_INJ_DEVICE_HANG) {
        return;
    }
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    withheld = (hc->TestEngine.HangEp0Slot == dev->SlotId) ? 1UL : 0UL;
    armed = XhciInjHangLate(&hc->TestEngine.Hang, dev->Port, dev->Route, withheld);
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    if (armed) {
        XhciLogNote(&hc->Hc, "qemu.inj.armed",
                    (dev->Port << 16) | (dev->SlotId << 8));
    }
}

/* Outcome 7's mark deadline, looked at by the controller thread's
 * own EP0 wait for `dev` at each look, before that look takes the controller
 * lock. Armed for this device's slot and passed, it is disarmed under the
 * injection lock (one shot); then, that lock let go, the cycle is marked
 * through the one entry point every mark takes (HcdTolCycleMark, reason
 * REFUSED_CODE, DCI 1) under the controller lock, only while the record is
 * still the slot's. The same wait's look resolves the mark. No callback
 * exists, so nothing outlives the wait to be drained. */
/* Context: Serialized work, unlocked on entry. Any waits occur outside
 * contract locks. */
VOID XhciTestWaitLook(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    RDCU_TOKEN leaf;
    XHCI_LOCK_WORD lock;
    ULONG slot;
    ULONG due;
    ULONG marked;

    if (hc->TestEngine.Hang.MarkSlot == 0) {
        return;
    }
    slot = dev->SlotId;
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    due = XhciInjHangMarkDue(&hc->TestEngine.Hang, slot, xhciTestTolNow(hc));
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    if (!due) {
        return;
    }
    marked = 0;
    XhciControllerLockAcquire(&hc->Hc, &lock);
    if (slot != 0 && slot <= XHCI_MAX_SLOTS && hc->SlotDevice[slot] == dev) {
        HcdTolCycleMark(hc, dev, XHCI_TOL_CYCLE_REFUSED_CODE, 1);
        marked = 1;
    }
    XhciControllerLockRelease(&hc->Hc, lock);
    XHCI_DBG_VALUE("qemu inject: mark deadline in the wait, slot", slot);
    XhciLogNote(&hc->Hc, "qemu.inj.hang.mark", (slot << 8) | marked);
}

/* Context: Serialized work, unlocked on entry. Takes the test leaf. */
VOID XhciTestHangPortGone(PXHCI_CORE hc, ULONG port)
{
    RDCU_TOKEN leaf;
    ULONG ended;

    if (hc->TestEngine.Hang.Fault != XHCI_INJ_DEVICE_HANG) {
        return;
    }
    leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
    ended = XhciInjHangGone(&hc->TestEngine.Hang, port);
    if (ended) {
        hc->TestEngine.HangEp0Slot = 0;
    }
    RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
    if (ended) {
        XhciLogNote(&hc->Hc, "qemu.inj.disarm", port);
    }
}

/* Context: serialized work, no lock on entry. A synthetic event
 * may wait; this takes no power admission beyond the caller's scope. */
RDCU_BOOL XhciTestArmWork(PXHCI_CORE hc, RDCU_U32 value)
{
    RDCU_TOKEN leaf;
    ULONG done;
    ULONG fault;
    ULONG arg;

    done = 1;
    fault = XHCI_INJ_GET_FAULT(value);
    arg = XHCI_INJ_GET_ARG(value);
    switch (fault) {
    case XHCI_INJ_CMD_TIMER_MUTE:
        XhciTimerMuteWatchdog(&hc->Timers, 1);
        break;
    case XHCI_INJ_STOP_RACE:
        /* Fault 1A: arg Stops (0 one, 255 held to 255). */
        leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
        hc->TestEngine.StopRace = (arg == 0) ? 1UL : arg;
        RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
        break;
    case XHCI_INJ_STALE_DEQUEUE:
        /* Fault 1D: arg sends (0 one). */
        leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
        hc->TestEngine.StaleDeq = (arg == 0) ? 1UL : arg;
        RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
        break;
    case XHCI_INJ_RESTART_RACE:
        /* Fault 1E: arg doorbells (0 one). */
        leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
        hc->TestEngine.RestartRace = (arg == 0) ? 1UL : arg;
        RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
        break;
    case XHCI_INJ_REPAIR_RACE:
        /* Fault 1F: arg doorbells at the read-back's resend (0 one). */
        leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
        hc->TestEngine.RepairRace = (arg == 0) ? 1UL : arg;
        RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
        break;
    case XHCI_INJ_SELECT_CONFIG:
        /* arg 0/1 refused at the switch's Configure / the rollback, 2/3 no
         * completion. */
        if (arg <= 3) {
            hc->TestEngine.SelectConfig = arg + 1;
        } else {
            done = 0;
        }
        break;
    case XHCI_INJ_ADDRESS_HANG:
    case XHCI_INJ_EP0_HANG:
    case XHCI_INJ_DEVICE_HANG:
    case XHCI_INJ_CFGEP_HANG:
    case XHCI_INJ_RESETEP_HANG:
    case XHCI_INJ_SETDEQ_HANG:
    case XHCI_INJ_EVAL_HANG:
    case XHCI_INJ_RESETDEV_HANG:
        /* A command or the thread's control transfer withheld. */
        leaf = RdcuSvcXhciTestLock((RDCU_HOST *)hc->Host);
        XhciInjHangArm(&hc->TestEngine.Hang, fault, XHCI_INJ_GET_PORT(value), arg);
        hc->TestEngine.HangEvN = 0;
        hc->TestEngine.HangEvAt = 0;
        hc->TestEngine.HangEp0Slot = 0;
        RdcuSvcXhciTestUnlock((RDCU_HOST *)hc->Host, leaf);
        if (hc->TestEngine.Hang.Fault == 0) {
            /* 0x26 behind a hub: refused (xhci_inj.h). */
            XhciLogNote(&hc->Hc, "qemu.inj.hang.refused", value);
            break;
        }
        XhciLogNote(&hc->Hc, "qemu.inj.hang.armed",
                    (fault << 24) | (XHCI_INJ_GET_PORT(value) << 16) |
                        (hc->TestEngine.Hang.ByBehaviour << 8) | arg);
        break;
    case XHCI_INJ_HC_EVENT:
        /* One Host Controller Event, code arg, through the drain - the
         * escalation a release build met unrecorded. */
        {
            XHCI_TRB ev;

            XhciInjHostControllerEvent(&ev, arg);
            done = XhciTestDeliver(hc, &ev);
        }
        break;
    default:
        if (XhciInjKind(fault) == XHCI_INJ_KIND_BULK) {
            done = xhciTestArmBulk(hc, fault, XHCI_INJ_GET_PORT(value), arg);
        } else if (XhciInjKind(fault) != XHCI_INJ_KIND_OTHER) {
            done = xhciTestArmEndpoint(hc, fault, XHCI_INJ_GET_PORT(value), arg);
        } else {
            done = 0;
        }
        break;
    }
    return done != 0;
}

/* Context: admitted serialized work, no lock taken or held. */
static ULONG xhciTestRunning(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;

    ext = &hc->Hc;
    return (ext->HcInfoStatus == XHCI_HC_OK &&
            (ext->Flags & XHCI_EXT_FLAG_STARTED) != 0 &&
            (ext->Flags & XHCI_EXT_FLAG_INITIALIZED) != 0 &&
            (ext->Flags & XHCI_EXT_FLAG_SUSPENDED) == 0 &&
            !ext->ControllerFailed) ? 1UL : 0UL;
}

/* Context: admitted serialized work, no lock taken or held. */
static ULONG xhciTestPickPort(PXHCI_CORE hc, ULONG wanted)
{
    PXHCI_EXTENSION ext;
    ULONG port;

    ext = &hc->Hc;
    for (port = 1; port <= ext->HcInfo.MaxPorts; port++) {
        if (XhciInjPortFits(&ext->PortMap, port, wanted,
                            XhciReadPortsc(ext, port))) {
            return port;
        }
    }
    return 0;
}

/* Context: admitted work, no lock on entry. The normal port event
 * takes the controller lock, then work is woken after unlock. */
static VOID xhciTestPortEvent(PXHCI_CORE hc, ULONG port)
{
    XHCI_LOCK_WORD lock;

    XhciControllerLockAcquire(&hc->Hc, &lock);
    XhciRootHubPortEvent(&hc->Hc, port);
    XhciControllerLockRelease(&hc->Hc, lock);
    RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
}

/* Context: admitted serialized work with powered registers, no lock
 * on entry. USBCMD read-modify-write holds the controller lock. */
static ULONG xhciTestHardware(PXHCI_CORE hc, ULONG fault, ULONG wanted)
{
    PXHCI_EXTENSION ext;
    XHCI_LOCK_WORD lock;
    ULONG port;
    ULONG portsc;
    ULONG usbcmd;

    ext = &hc->Hc;
    port = 0;
    if (!xhciTestRunning(hc)) {
        return 0;
    }
    switch (fault) {
    case XHCI_INJ_PED:
        port = xhciTestPickPort(hc, wanted);
        if (port == 0) {
            break;
        }
        portsc = XhciReadPortsc(ext, port);
        (VOID)XhciTestArm(hc, fault, port, 0);
        /* PED is RW1C: writing 1 disables the port, the one way software
         * can, and the controller sets no PEC for it (xHCI 5.4.8, PORTSC) -
         * which is why PEC is answered here. QEMU ignores the write
         * altogether (hcd-xhci.c, xhci_port_write), so PED is answered
         * clear too; on hardware the write is the fault. */
        XhciWritePortsc(ext, port, XhciPortscDisable(portsc));
        xhciTestPortEvent(hc, port);
        break;
    case XHCI_INJ_OC:
        port = xhciTestPickPort(hc, wanted);
        if (port == 0) {
            break;
        }
        (VOID)XhciTestArm(hc, fault, port, 0);
        xhciTestPortEvent(hc, port);
        break;
    case XHCI_INJ_HCH:
        /* Under the controller lock, as every USBCMD read-modify-write is
         * on a running controller; the health poll finds HCH. */
        XhciControllerLockAcquire(ext, &lock);
        usbcmd = XhciReadOp(ext, XHCI_OP_USBCMD);
        if (usbcmd != 0xFFFFFFFFUL) {
            XhciWriteOp(ext, XHCI_OP_USBCMD, usbcmd & ~XHCI_USBCMD_RS);
            port = 1;
        }
        XhciControllerLockRelease(ext, lock);
        break;
    default:
        break;
    }
    return port;
}

/* Context: exclusive start work, no lock on entry. Publishes the
 * forced quirk under the controller lock. */
static VOID xhciTestStreamApply(PXHCI_CORE hc, ULONG arg)
{
    PXHCI_QUIRK_STATE st;
    XHCI_LOCK_WORD lock;

    if ((arg & XHCI_INJ_SU_FLAG) != 0) {
        st = &hc->Hc.Quirk;
        XhciControllerLockAcquire(&hc->Hc, &lock);
        XhciQuirkSetEffective(st, XHCI_QK_DEQ_AVOID, 1,
                              XhciQuirkEffective(st->Mode[XHCI_QK_DEQ_AVOID],
                                                 1),
                              0);
        HcdQuirkPublishLocked(&hc->Hc, &hc->Counters);
        XhciControllerLockRelease(&hc->Hc, lock);
        hc->StreamSetDeqUntrusted = XhciQuirkOn(st, XHCI_QK_DEQ_AVOID);
    }
    if ((arg & XHCI_INJ_SU_RESYNC_OFF) != 0) {
        hc->TestFault.ResyncOff = 1;
    }
    hc->Counters.StreamDeqUntrusted = hc->StreamSetDeqUntrusted;
    XhciLogNote(&hc->Hc, "qemu.inj.streamflag",
                (hc->StreamSetDeqUntrusted << 1) | hc->TestFault.ResyncOff);
}

/* Context: exclusive start work, no lock on entry. The caller admits
 * the start milestone; only a matching reading changes the quirk. */
void RdcuXhciTestStreamStart(RDCU_CTL *ctl, RDCU_BOOL found, RDCU_U32 value)
{
    PXHCI_CORE hc;

    hc = RdcuXhciCore(ctl);
    if (hc != RDCU_NULL && found &&
        XHCI_INJ_GET_FAULT(value) == XHCI_INJ_STREAM_UNTRUSTED) {
        xhciTestStreamApply(hc, XHCI_INJ_GET_ARG(value));
    }
}

/* Context: start work, no lock on entry. Decodes the borrowed reading. */
RDCU_U32 RdcuXhciTestPswStep(RDCU_CTL *ctl, RDCU_BOOL found, RDCU_U32 value)
{
    PXHCI_CORE hc;

    hc = RdcuXhciCore(ctl);
    if (hc != RDCU_NULL && found &&
        XHCI_INJ_GET_FAULT(value) == XHCI_INJ_PSW_STEP) {
        XhciLogNote(&hc->Hc, "qemu.inj.psw", XHCI_INJ_GET_ARG(value));
        return XHCI_INJ_GET_ARG(value);
    }
    return 0;
}

/* Context: serialized work, no lock on entry. May take the controller
 * and leaf locks, and waits for injected events only while powered. */
static VOID xhciTestFire(PXHCI_CORE hc, ULONG value, RDCU_BOOL powered)
{
    PXHCI_EXTENSION ext;
    XHCI_LOCK_WORD lock;
    ULONG fault;
    ULONG arg;
    ULONG done;
    ULONG failed;

    ext = &hc->Hc;
    fault = XHCI_INJ_GET_FAULT(value);
    arg = XHCI_INJ_GET_ARG(value);
    done = 1;
    /* A fault aimed at a failed controller is refused: nothing would
     * meet it, and an all-ones answer would stand until CLEAR. CLEAR and
     * OC_RELEASE end faults and are always taken. */
    if (XhciInjNeedsLive(fault)) {
        XhciControllerLockAcquire(ext, &lock);
        failed = ext->ControllerFailed ? 1UL : 0UL;
        XhciControllerLockRelease(ext, lock);
        if (failed) {
            fault = XHCI_INJ_NONE;
            done = 0;
        }
    }
    switch (fault) {
    case XHCI_INJ_NONE:
        break;
    case XHCI_INJ_CLEAR:
        XhciTestClear(hc);
        break;
    case XHCI_INJ_LOST_IRQ:
    case XHCI_INJ_OC_RELEASE:
    case XHCI_INJ_CLEAR_HALT:
    case XHCI_INJ_SET_INTERFACE:
    case XHCI_INJ_RECYCLE_CFG:
    case XHCI_INJ_ENUM_DESC:
    case XHCI_INJ_DEAD:
    case XHCI_INJ_DEAD_NOPROOF:
    case XHCI_INJ_RETRY_FAIL:
    case XHCI_INJ_RETRY_ONES:
    case XHCI_INJ_RETRY_PORTSC_ONES:
    case XHCI_INJ_RETRY_HOLD:
    case XHCI_INJ_RECOVER_EARLY:
    case XHCI_INJ_RETRY_SWEEP_BREAK:
    case XHCI_INJ_RESET_SLOW:
        done = XhciTestArm(hc, fault, XHCI_INJ_GET_PORT(value), arg);
        break;
    case XHCI_INJ_STREAM_UNTRUSTED:
        /* Read at the controller's start only (RdcuXhciTestStreamStart); fired later
         * it changes nothing and is noted. */
        XhciLogNote(&hc->Hc, "qemu.inj.streamflag.ignored", arg);
        break;
    case XHCI_INJ_PSW_STEP:
        /* Read by a start that reaches the port switchover's step only
         * (RdcuXhciTestPswStep). */
        XhciLogNote(&hc->Hc, "qemu.inj.psw.ignored", arg);
        break;
    case XHCI_INJ_RENDEZVOUS:
        /* Arm a point; arg 0 disarms. The arming command's sequence is kept:
         * any later 23/0 is the release. */
        hc->TestInput.RvPoint = arg;
        hc->TestInput.RvReached = 0;
        hc->TestInput.RvSeq = XHCI_INJ_GET_SEQ(value);
        break;
    case XHCI_INJ_QUERY_STOP:
        /* Fault 2D: armed or refused there, with its own note. */
        done = RdcuSvcXhciTestHostValue((RDCU_HOST *)hc->Host, value);
        break;
    case XHCI_INJ_CMD_TIMER_MUTE:
    case XHCI_INJ_STOP_RACE:
    case XHCI_INJ_STALE_DEQUEUE:
    case XHCI_INJ_RESTART_RACE:
    case XHCI_INJ_REPAIR_RACE:
    case XHCI_INJ_SELECT_CONFIG:
    case XHCI_INJ_ADDRESS_HANG:
    case XHCI_INJ_EP0_HANG:
    case XHCI_INJ_DEVICE_HANG:
    case XHCI_INJ_CFGEP_HANG:
    case XHCI_INJ_RESETEP_HANG:
    case XHCI_INJ_SETDEQ_HANG:
    case XHCI_INJ_EVAL_HANG:
    case XHCI_INJ_RESETDEV_HANG:
        done = XhciTestArmWork(hc, value);
        break;
    case XHCI_INJ_HC_EVENT:
        done = powered && XhciTestArmWork(hc, value);
        break;
    default:
        if (XhciInjKind(fault) != XHCI_INJ_KIND_OTHER) {
            done = XhciTestArmWork(hc, value);
        } else {
            done = powered ? xhciTestHardware(hc, fault, XHCI_INJ_GET_PORT(value)) : 0;
        }
        break;
    }
    if (done) {
        XHCI_DBG_VALUE("qemu inject: fired", value);
        XhciLogNote(ext, "qemu.inj.fire", value);
        if (fault == XHCI_INJ_PED || fault == XHCI_INJ_OC) {
            XhciLogNote(ext, "qemu.inj.port", done);
        }
    } else {
        XHCI_DBG_VALUE("qemu inject: refused", value);
        XhciLogNote(ext, "qemu.inj.refused", value);
    }
}

/* Context: work, controller lock held. Observe even routes for which the
 * isolation-specific command waiter has no standing request. */
void XhciTestRouteRaiseLocked(PXHCI_CORE hc, ULONG bit)
{
    if (bit == HCD_LEAVE_POWER) {
        hc->TestRoutes.Power++;
    } else if (bit == HCD_LEAVE_DIRECT) {
        hc->TestRoutes.Direct++;
    }
    hc->TestRoutes.Standing |= bit;
    hc->TestRoutes.Latched |= bit;
}

/* Context: work, controller lock held. Only the last same-route waiter
 * clears the standing bit; the rendezvous owns the latch. */
RDCU_BOOL XhciTestRouteClearLocked(PXHCI_CORE hc, ULONG bit)
{
    if (bit == HCD_LEAVE_POWER && hc->TestRoutes.Power != 0) {
        if (--hc->TestRoutes.Power != 0) return RDCU_FALSE;
    } else if (bit == HCD_LEAVE_DIRECT && hc->TestRoutes.Direct != 0) {
        if (--hc->TestRoutes.Direct != 0) return RDCU_FALSE;
    }
    hc->TestRoutes.Standing &= ~bit;
    return RDCU_TRUE;
}

/* Context: admitted serialized work. Holds no lock across a wait.
 * Only the recovery point ends for a standing or transient leave route.
 * Timeout leaves unrelated readings in the FIFO. */
VOID XhciTestRendezvous(PXHCI_CORE hc, ULONG point)
{
    XHCI_LOCK_WORD lock;
    ULONG value;
    ULONG standing;
    ULONG latched;
    ULONG i;

    if (hc->TestInput.RvPoint == 0 || hc->TestInput.RvPoint != point) {
        return;
    }
    if (point == XHCI_INJ_RV_RECOVERY) {
        /* Only a route raised from here on is latched for this hold. */
        XhciControllerLockAcquire(&hc->Hc, &lock);
        hc->TestRoutes.Latched = 0;
        XhciControllerLockRelease(&hc->Hc, lock);
    }
    hc->TestInput.RvReached++;
    XhciLogNote(&hc->Hc, "qemu.inj.rv.reached", (point << 16) | hc->TestInput.RvReached);
    /* At once on the debugcon line too: the ring is not flushed while the
     * thread holds here, and a test times its next step on this line. */
    XHCI_DBG_VALUE("qemu inject: rendezvous reached, point/count",
                   (point << 16) | hc->TestInput.RvReached);
    RdcuSvcXhciTestReadRate((RDCU_HOST *)hc->Host, RDCU_TRUE);
    for (i = 0; i < 600; i++) {
        /* The recovery's entry lets the thread go at once when a route's bit
         * is raised - a power transition, a removal or a stop - so the
         * recovery meets it; also when one was raised and lowered since the
         * last poll (HcdEnumLeaveRaise's latch). */
        if (point == XHCI_INJ_RV_RECOVERY) {
            XhciControllerLockAcquire(&hc->Hc, &lock);
            standing = hc->TestRoutes.Standing | hc->CmdWaitLeave;
            latched = hc->TestRoutes.Latched;
            XhciControllerLockRelease(&hc->Hc, lock);
            if (XhciInjRvRouteLets(point, standing, latched) ||
                RdcuSvcWaitCancelled((RDCU_HOST *)hc->Host) != RDCU_CANCEL_NONE) {
                XhciLogNote(&hc->Hc, "qemu.inj.rv.route", standing | latched);
                break;
            }
        }
        /* A release written before this first read counts as well: the
         * baseline is the arming command's sequence, not this read's. */
        if (XhciTestRelease(hc, hc->TestInput.RvSeq, &value)) {
            break;
        }
        RdcuSvcXhciTestWaitTurn((RDCU_HOST *)hc->Host);
    }
    RdcuSvcXhciTestReadRate((RDCU_HOST *)hc->Host, RDCU_FALSE);
    hc->TestInput.RvPoint = 0;
    XhciLogNote(&hc->Hc, "qemu.inj.rv.released", (point << 16) | i);
}

/* Context: serialized work, no lock on entry, host power lifetime
 * admitted. Account each reading even when register access is unavailable. */
void XhciTestPrePass(PXHCI_CORE hc, RDCU_BOOL powered)
{
    RDCU_U32 remaining;
    ULONG value;

    if (powered) {
        XhciTestExpire(hc);
    }
    XhciTestPass(hc);
    remaining = XHCI_TEST_PASS_MAX;
    while (XhciTestTake(hc, &remaining, &value)) {
        xhciTestFire(hc, value, powered);
    }
    if (powered && hc->Hc.RecoveryRequested) {
        XhciTestRendezvous(hc, XHCI_INJ_RV_RECOVERY);
    }
}

#else
typedef int XhciTestCtlReleaseUnit;
#endif
