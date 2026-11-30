/*
 * xhci_poller.c - polled event delivery and the dead-line watcher, the
 * executor of xhci_poll.c's decisions (record 0034, step 4), moved from the
 * bus driver's poller (rdc-usb-windows's rdcu_hcd_poll.c): the poller's
 * owner machine on a logical timer of the core's table (XHCI_TIMER_POLL,
 * xhci_timers.h) in place of the host's kernel timer and its deferred
 * routine, its state under the contract's poll lock (RdcuSvcPollLock), the
 * clock RdcuSvcClockMs, the peek's deferred run RdcuSvcKick, the line's
 * retirement under RdcuSvcIrqSync, and the move to polled delivery told to
 * the host through RdcuSvcDeliveryPolled. The core timer policy and
 * observer are in xhci_tickctl.c; application stays with the host.
 *
 * Lock order: the controller lock, then the poll lock; never the reverse.
 * RdcuSvcIrqSync is called with the controller lock held or with no lock,
 * never with the poll lock held. Neither lock is held across a wait or a
 * configuration request.
 *
 * Times are the pure half's unit, 100 ns, taken from RdcuSvcClockMs
 * (hcdPollNow): the product of the millisecond count and 10,000 is
 * continuous across the count's wrap, since 2^32 x 10,000 is 0 in a 32-bit
 * word, and the pure half compares by signed difference.
 *
 * Context: each function carries its own, in the contract's terms.
 */

#include "xhci_hw.h"
#include "xhci_dbg.h"
#include "xhci_core.h"
#include "xhci_poller.h"
#include "xhci_tickctl.h"
#include "xhci_ctl.h"
#include "xhci_devev.h"
#include "xhci_xferio.h"
#include "hcd_svc.h"

/* The pure core's copies of the register bits (xhci_poll.h) are xhci.h's. */
XHCI_C_ASSERT(hcd_poll_inte, XHCI_POLL_USBCMD_INTE == XHCI_USBCMD_INTE);
XHCI_C_ASSERT(hcd_poll_hcrst, XHCI_POLL_USBCMD_HCRST == XHCI_USBCMD_HCRST);
XHCI_C_ASSERT(hcd_poll_cnr, XHCI_POLL_USBSTS_CNR == XHCI_USBSTS_CNR);
XHCI_C_ASSERT(hcd_poll_ip, XHCI_POLL_IMAN_IP == XHCI_IMAN_IP);
XHCI_C_ASSERT(hcd_poll_ie, XHCI_POLL_IMAN_IE == XHCI_IMAN_IE);

static VOID hcdPollFire(PVOID owner, PVOID context);
static VOID hcdPollQemuLatch(PXHCI_CORE hc, ULONG now);

/* The contract's clock in the pure half's 100 ns unit. Context: any. */
static ULONG hcdPollNow(VOID)
{
    return RdcuSvcClockMs() * XHCI_POLL_TICKS_PER_MS;
}

/* The host's handle, for the interim seam's calls. */
#define hcdPollHost(hc) ((struct _HCD_CONTROLLER *)(hc)->Host)

/*
 * The owner's arm of the poll timer, with the period and the state that
 * chose it recorded together. The arm's context is the core's state, by
 * value. An arm the table refuses (closed, or the timer shut) leaves no
 * arm to serve or to take back, so the poller parks, as a kick finds it,
 * and the table counts the refusal; a close then finds it parked and ends
 * at once. Context: deferred or work; the poll lock held.
 */
static VOID hcdPollArm(PXHCI_CORE hc, ULONG ms, ULONG state)
{
    if (XhciTimerArm(&hc->Timers, XHCI_TIMER_POLL, ms, &hc,
                     (ULONG)sizeof(hc), hcdPollFire, NULL,
                     NULL) != XHCI_TIMER_ARM_MADE) {
        hc->Poll.State = XHCI_POLL_S_PARKED;
        hc->Poll.DueValid = 0;
        hc->Poll.OwedValid = 0;
        return;
    }
    hc->Counters.PollPeriodLast = ms;
    hc->Counters.PollStateLast = state;
}

/* The state a first arm (a kick, or a kick owed) stands for. Context:
 * deferred or work; the poll lock held. */
static ULONG hcdPollFirstState(PXHCI_CORE hc)
{
    return (hc->Poll.Role == XHCI_POLL_ROLE_WATCH) ? XHCI_POLL_BUS_WATCH
                                                   : XHCI_POLL_BUS_ACTIVE;
}

/*
 * A start whose delivery is a poll (SERVE), or whose effective mode is 0
 * under a line (WATCH): CLOSED becomes PARKED; the grant arms it. Only
 * after the previous release saw CLOSED. Context: work; no lock held.
 */
VOID HcdPollOpen(PXHCI_CORE hc, ULONG role)
{
    RDCU_TOKEN pollIrql;

    pollIrql = RdcuSvcPollLock((RDCU_HOST *)hc->Host);
    if (XhciPollOpen(&hc->Poll, role)) {
        hc->PollObs.LastValid = 0;
        hc->PollObs.Last = 0;
        hc->PollObs.MinMs = XHCI_POLL_NOT_FOUND;
        hc->PollObs.MaxMs = 0;
        hc->PollObs.Discarded = 0;
        hc->PollLastEvents = 0;
        hc->PollLastEventTime = 0;
        hc->PollEventSeen = 0;
        hc->PollContainAsked = 0;
        hc->Counters.PollRole = role;
    }
    RdcuSvcPollUnlock((RDCU_HOST *)hc->Host, pollIrql);
}

/* The poller's admission to the hardware (record 15 section 5.3).
 * Context: deferred or work; the controller lock held. */
static ULONG hcdPollAdmitted(PXHCI_CORE hc)
{
    return (hc->Hc.PollService && !hc->Hc.ControllerFailed &&
            HcdCtlDrainAdmitted(hcdPollHost(hc)))
               ? 1UL
               : 0UL;
}

/*
 * The grant (record 15 section 5.3): after the start's or a resume's D0
 * is published, or a recovery succeeded, with the power gate held. Sets
 * PollService only on a controller the poller's whole admission takes,
 * advances the generation, and kicks. Context: work; no lock held; the
 * host's power gate held by the caller.
 */
VOID HcdPollGrant(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    XHCI_LOCK_WORD oldIrql;
    RDCU_TOKEN pollIrql;
    ULONG ms;
    ULONG now;

    ext = &hc->Hc;
    now = hcdPollNow();
    XhciControllerLockAcquire(ext, &oldIrql);
    if ((ext->Flags & XHCI_EXT_FLAG_STARTED) != 0 &&
        (ext->Flags & XHCI_EXT_FLAG_INITIALIZED) != 0 &&
        HcdCtlDrainAdmitted(hcdPollHost(hc))) {
        ext->PollService = 1;
        ext->PollServiceGen++;
        XhciTickGrantLocked(hc);
#if defined(XHCI_FLAVOUR_QEMU)
        if (hc->QemuDeadLine > 1 && !hc->QemuDeadLatched) {
            hc->QemuDeadAt =
                now + (hc->QemuDeadLine - 1) * XHCI_POLL_TICKS_PER_MS;
        }
#endif
        pollIrql = RdcuSvcPollLock((RDCU_HOST *)hc->Host);
        if (XhciPollKick(&hc->Poll, now, hc->PollValues.ActiveMs, &ms)) {
            hcdPollArm(hc, ms, hcdPollFirstState(hc));
            hc->Counters.PollKicks++;
        } else if (hc->Poll.KickOwed) {
            hc->Counters.PollKicks++;
        }
        RdcuSvcPollUnlock((RDCU_HOST *)hc->Host, pollIrql);
    }
    XhciControllerLockRelease(ext, oldIrql);
}

/* A lifecycle caller's early revocation (record 15 section 4.2, the
 * containment's step 2). Context: deferred or work; no lock held. */
VOID HcdPollRevoke(PXHCI_CORE hc)
{
    XHCI_LOCK_WORD oldIrql;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    hc->Hc.PollService = 0;
    hc->Hc.PollServiceGen++;
    /* A boundary for the finer timer (record 15 section 7.2.6). */
    XhciTickBoundaryLocked(hc);
    XhciControllerLockRelease(&hc->Hc, oldIrql);
}

/*
 * The close, first in the release, before the interrupt is disconnected
 * (record 15 section 5.2). Waits for CLOSED, then takes and drops the
 * poll lock once more so the timer callback's last release of it has
 * happened. Context: work; no lock held. May wait.
 */
VOID HcdPollClose(PXHCI_CORE hc)
{
    RDCU_TOKEN pollIrql;
    ULONG step;
    ULONG closed;

    for (;;) {
        pollIrql = RdcuSvcPollLock((RDCU_HOST *)hc->Host);
        step = XhciPollCloseBegin(&hc->Poll);
        if (step == XHCI_POLL_C_CANCEL) {
            (VOID)XhciPollCloseDone(&hc->Poll,
                                    XhciTimerCancel(&hc->Timers,
                                                    XHCI_TIMER_POLL));
        }
        closed = (hc->Poll.State == XHCI_POLL_S_CLOSED) ? 1UL : 0UL;
        RdcuSvcPollUnlock((RDCU_HOST *)hc->Host, pollIrql);
        if (closed) {
            break;
        }
        HcdIoWaitTick(hcdPollHost(hc));
    }
    pollIrql = RdcuSvcPollLock((RDCU_HOST *)hc->Host);
    RdcuSvcPollUnlock((RDCU_HOST *)hc->Host, pollIrql);
}

/* ------------------------------------------------------------------ */
/* The line's retirement (record 15 section 4.2, step 3)              */
/* ------------------------------------------------------------------ */

typedef struct _HCD_POLL_SYNC {
    PXHCI_CORE Hc;
    ULONG Result;
} HCD_POLL_SYNC, *PHCD_POLL_SYNC;

/* XhciPollRetire's register access. Context: interrupt, under
 * RdcuSvcIrqSync. */
static ULONG hcdPollRegRead(PVOID context, ULONG reg)
{
    PXHCI_EXTENSION ext;

    ext = &((PXHCI_CORE)context)->Hc;
    if (reg == XHCI_POLL_REG_USBCMD) {
        return XhciReadOp(ext, XHCI_OP_USBCMD);
    }
    if (reg == XHCI_POLL_REG_USBSTS) {
        return XhciReadOp(ext, XHCI_OP_USBSTS);
    }
    return XhciReadIr0(ext, XHCI_IR_IMAN);
}

/* INTE cleared from the validated value, RsvdP preserved, HCRST never
 * carried - XhciMaskInterrupts' own write. Context: interrupt. */
static VOID hcdPollClearInte(PVOID context, ULONG usbcmd)
{
    XhciWriteOp(&((PXHCI_CORE)context)->Hc, XHCI_OP_USBCMD,
                (usbcmd & XHCI_USBCMD_RSVDP_MASK) |
                    ((usbcmd & XHCI_USBCMD_DEFINED_MASK) &
                     ~(XHCI_USBCMD_INTE | XHCI_USBCMD_HCRST)));
}

/* Context: interrupt, under RdcuSvcIrqSync (XhciPollRetire's). */
static VOID hcdPollWriteIman(PVOID context, ULONG value)
{
    XhciWriteIr0(&((PXHCI_CORE)context)->Hc, XHCI_IR_IMAN, value);
}

/* Under RdcuSvcIrqSync: the retirement, and LineRetired published inside
 * it. Context: interrupt. */
static RDCU_U32 hcdPollRetireSync(void *Context)
{
    PHCD_POLL_SYNC sync;
    XHCI_POLL_REGS io;

    sync = (PHCD_POLL_SYNC)Context;
    io.Context = sync->Hc;
    io.Read = hcdPollRegRead;
    io.ClearInte = hcdPollClearInte;
    io.WriteIman = hcdPollWriteIman;
    sync->Result = XhciPollRetire(&io);
    if (sync->Result == XHCI_POLL_RETIRE_PROVEN) {
        sync->Hc->Hc.LineRetired = 1;
    }
    return 1;
}

/* Under RdcuSvcIrqSync: a proof made outside it (the PCI Interrupt
 * Disable read back) published. Context: interrupt. */
static RDCU_U32 hcdPollPublishSync(void *Context)
{
    ((PHCD_POLL_SYNC)Context)->Hc->Hc.LineRetired = 1;
    return 1;
}

/*
 * One retirement attempt under the interrupt's exclusion, on a valid
 * register layout only. Returns whether LineRetired now holds. Context:
 * deferred or work; the controller lock held (it reads HcInfoStatus under
 * it), the poll lock not held.
 */
static ULONG hcdPollRetireLocked(PXHCI_CORE hc, PULONG result)
{
    PXHCI_EXTENSION ext;
    HCD_POLL_SYNC sync;

    ext = &hc->Hc;
    if (result != NULL) {
        *result = XHCI_POLL_RETIRE_ENABLES;
    }
    if (!ext->LineMoved || ext->LineRetired) {
        return ext->LineRetired;
    }
    if (!hc->PollConnected ||
        ext->HcInfoStatus != XHCI_HC_OK) {
        return 0;
    }
    sync.Hc = hc;
    sync.Result = XHCI_POLL_RETIRE_ENABLES;
    (VOID)RdcuSvcIrqSync((RDCU_HOST *)hc->Host, hcdPollRetireSync, &sync);
    if (result != NULL) {
        *result = sync.Result;
    }
    hc->Counters.LineRetireAttempts++;
    if (ext->LineRetired) {
        ext->LineRetireState = XHCI_POLL_RETIRED_ACK;
        hc->Counters.LineRetireState = XHCI_POLL_RETIRED_ACK;
        XhciLogNoteLocked(ext, "intr.retired", XHCI_POLL_RETIRED_ACK);
    }
    return ext->LineRetired;
}

/*
 * The containment at work level (record 15 section 4.2): the retirement
 * under the interrupt's exclusion once more, then PCI Interrupt Disable,
 * read back. Returns 1 when the line is retired (or nothing is owed), 0
 * when it is still owed, 2 when the controller is not started in D0 and
 * nothing was tried. Context: work; no lock held; the host's power gate
 * held; a lifecycle caller revokes first (HcdPollRevoke).
 */
ULONG HcdPollContain(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    HCD_POLL_SYNC sync;
    XHCI_LOCK_WORD oldIrql;
    USHORT command;
    ULONG retired;

    ext = &hc->Hc;
    if (!ext->LineMoved || ext->LineRetired) {
        return 1;
    }
    if (!HcdCtlStarted(hcdPollHost(hc)) || !HcdCtlPowered(hcdPollHost(hc))) {
        XhciLogNote(ext, "intr.contain.unpowered", 1);
        return 2;
    }
    XhciControllerLockAcquire(ext, &oldIrql);
    retired = hcdPollRetireLocked(hc, NULL);
    XhciControllerLockRelease(ext, oldIrql);
    if (retired) {
        return 1;
    }

    command = 0;
    if (XhciReadPciConfig(ext, XHCI_PCI_COMMAND, &command, sizeof(USHORT)) !=
            MP_STATUS_SUCCESS ||
        command == 0xFFFFU) {
        return 0;
    }
    if ((command & XHCI_PCI_COMMAND_INTX_DISABLE) == 0) {
        command = (USHORT)(command | XHCI_PCI_COMMAND_INTX_DISABLE);
        if (XhciWritePciConfig(ext, XHCI_PCI_COMMAND, &command,
                               sizeof(USHORT)) != MP_STATUS_SUCCESS) {
            return 0;
        }
        command = 0;
        if (XhciReadPciConfig(ext, XHCI_PCI_COMMAND, &command,
                              sizeof(USHORT)) != MP_STATUS_SUCCESS ||
            command == 0xFFFFU ||
            (command & XHCI_PCI_COMMAND_INTX_DISABLE) == 0) {
            return 0;
        }
    }
    sync.Hc = hc;
    sync.Result = 0;
    if (hc->PollConnected) {
        (VOID)RdcuSvcIrqSync((RDCU_HOST *)hc->Host, hcdPollPublishSync,
                             &sync);
    } else {
        ext->LineRetired = 1;
    }
    XhciControllerLockAcquire(ext, &oldIrql);
    ext->LineRetireState = XHCI_POLL_RETIRED_INTX_DISABLE;
    hc->Counters.LineRetireState = XHCI_POLL_RETIRED_INTX_DISABLE;
    XhciLogNoteLocked(ext, "intr.retired", XHCI_POLL_RETIRED_INTX_DISABLE);
    XhciControllerLockRelease(ext, oldIrql);
    return 1;
}

/*
 * The controller thread's share, once per pass: an owed retirement
 * contained, and the recovery asked for once when it cannot be
 * (containment step 3); and a peek. Context: work; no lock held; from the
 * core's pre-pass with the host's power gate held by the caller (record
 * 0039, question 140).
 */
VOID HcdPollThreadPass(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    XHCI_LOCK_WORD oldIrql;
    ULONG contained;

    ext = &hc->Hc;
    if (ext->LineMoved && !ext->LineRetired) {
        contained = HcdPollContain(hc);
        if (contained == 0 && !hc->PollContainAsked) {
            hc->PollContainAsked = 1;
            XhciLogNote(ext, "intr.retire.recover", 1);
            XhciRequestControllerResetWhy(ext, XHCI_WHY_POLL_RETIRE, 0, 0);
        }
    }
    XhciControllerLockAcquire(ext, &oldIrql);
    hcdPollQemuLatch(hc, hcdPollNow());
    HcdPollPeekLocked(hc);
    XhciControllerLockRelease(ext, oldIrql);
}

/* ------------------------------------------------------------------ */
/* Peeks and promotions (record 15 sections 6.2 and 7.1)               */
/* ------------------------------------------------------------------ */

/*
 * An event the ring holds and no drain has taken, under a poll delivery
 * only: the host's deferred drain asked (RdcuSvcKick) through its own
 * admission, never drained inline. Context: deferred or work; the
 * controller lock held.
 */
VOID HcdPollPeekLocked(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    RDCU_TOKEN pollIrql;

    ext = &hc->Hc;
    if (ext->EventDelivery != XHCI_POLL_DELIVERY_POLL || !ext->PollService) {
        return;
    }
    hc->Counters.PollPeeks++;
    if (!hcdPollAdmitted(hc) || !XhciEventRingPending(&ext->EventRing)) {
        return;
    }
    hc->Counters.PollPeekHits++;
    pollIrql = RdcuSvcPollLock((RDCU_HOST *)hc->Host);
    if (XhciPollPeekAdmit(&hc->Poll)) {
        RdcuSvcKick((RDCU_HOST *)hc->Host);
    }
    RdcuSvcPollUnlock((RDCU_HOST *)hc->Host, pollIrql);
}

/*
 * A need of `needMs` brings the next poll earlier, never later, under a
 * poll delivery only. Context: deferred or work; the controller lock held.
 */
VOID HcdPollPromoteLocked(PXHCI_CORE hc, ULONG needMs)
{
    RDCU_TOKEN pollIrql;
    ULONG now;
    ULONG deadline;
    ULONG step;
    ULONG ms;
    ULONG displaced;
    ULONG cancelled;

    if (hc->Hc.EventDelivery != XHCI_POLL_DELIVERY_POLL) {
        return;
    }
    if (needMs < hc->PollValues.ActiveMs) {
        needMs = hc->PollValues.ActiveMs;
    }
    now = hcdPollNow();
    deadline = now + needMs * XHCI_POLL_TICKS_PER_MS;
    pollIrql = RdcuSvcPollLock((RDCU_HOST *)hc->Host);
    step = XhciPollPromote(&hc->Poll, deadline);
    if (step == XHCI_POLL_P_CANCEL) {
        cancelled = XhciTimerCancel(&hc->Timers, XHCI_TIMER_POLL);
        if (XhciPollPromoteDone(&hc->Poll, deadline, cancelled, now,
                                hc->PollValues.ActiveMs,
                                hc->PollValues.IdleMs, &ms, &displaced)) {
            hcdPollArm(hc, ms,
                       (needMs <= hc->PollValues.ActiveMs)
                           ? XHCI_POLL_BUS_ACTIVE
                           : XHCI_POLL_BUS_PERIODIC);
            if (displaced) {
                hc->Counters.PollArmsDisplaced++;
            }
        }
        hc->Counters.PollPromotions++;
    } else if (step == XHCI_POLL_P_OWED) {
        /* The earliest owed deadline keeps the state that asked for it
         * (record 15 section 8). */
        if (hc->Poll.OwedValid && hc->Poll.Owed == deadline) {
            hc->PollOwedState = (needMs <= hc->PollValues.ActiveMs)
                                    ? XHCI_POLL_BUS_ACTIVE
                                    : XHCI_POLL_BUS_PERIODIC;
        }
        hc->Counters.PollPromotions++;
    }
    RdcuSvcPollUnlock((RDCU_HOST *)hc->Host, pollIrql);
    /* A promotion whose need is the active period is ACTIVE for the finer
     * timer (record 15 section 7.2.6). */
    if (step != XHCI_POLL_P_NONE && needMs <= hc->PollValues.ActiveMs) {
        XhciTickActiveLocked(hc, 1);
    }
}

/*
 * Every doorbell, after the write (xhci_pci.c, XhciWriteDoorbell): the
 * promotion its need asks for, then a peek. Doorbell 0 is a command, DCI 1
 * a control endpoint; an interrupt endpoint needs its service interval,
 * and anything the lookup cannot place the active period. Context:
 * deferred or work; the controller lock held (every caller holds it).
 */
VOID HcdSvcDoorbell(PXHCI_EXTENSION ext, ULONG slot, ULONG value)
{
    PXHCI_CORE hc;
    PHCD_USB_DEVICE dev;
    PHCD_PIPE pipe;
    ULONG dci;
    ULONG need;

    if (ext->EventDelivery != XHCI_POLL_DELIVERY_POLL) {
        return;
    }
    hc = XhciCoreFromExt(ext);
    need = 0;
    if (slot != 0 && slot <= XHCI_MAX_SLOTS) {
        dev = hc->SlotDevice[slot];
        dci = value & 0xFFUL;
        if (dev != NULL && dci > 1 && dci < 32) {
            pipe = dev->Pipes[dci];
            if (pipe != NULL &&
                pipe->TransferType == XHCI_PIPE_XFER_INTERRUPT) {
                /* A hub's status endpoint never asks for less than the
                 * idle period (record 15 section 6.1). */
                need = (dev->Hub != NULL)
                           ? hc->PollValues.IdleMs
                           : XhciPollIntervalMs(pipe->Ep.Interval);
            }
        }
    }
    HcdPollPromoteLocked(hc, need);
    HcdPollPeekLocked(hc);
}

/* The thread's count of ports in reset or enumeration (record 15 section
 * 6.1). Context: work; no lock held. */
VOID HcdPollPortsBusy(PXHCI_CORE hc, ULONG busy)
{
    XHCI_LOCK_WORD oldIrql;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    hc->PollPortsBusy = busy;
    XhciControllerLockRelease(&hc->Hc, oldIrql);
}

/*
 * The qemu flavour's delayed dead line (record 15 section 11), latched by
 * whichever looks first - the watcher's run or the controller thread, so
 * mode 1, which has no watcher, latches too. Context: deferred or work;
 * the controller lock held.
 */
static VOID hcdPollQemuLatch(PXHCI_CORE hc, ULONG now)
{
#if defined(XHCI_FLAVOUR_QEMU)
    if (hc->QemuDeadLine > 1 && !hc->QemuDeadLatched &&
        hc->Hc.PollService && (LONG)(now - hc->QemuDeadAt) >= 0) {
        hc->QemuDeadLatched = 1;
        XhciLogNoteLocked(&hc->Hc, "qemu.inj.deadline", 1);
    }
#else
    UNREFERENCED_PARAMETER(hc);
    UNREFERENCED_PARAMETER(now);
#endif
}

/* ------------------------------------------------------------------ */
/* The timer's callback (record 15 sections 4.2, 5.2 and 6.1)          */
/* ------------------------------------------------------------------ */

/* The bus as this pass's drain left it. Context: deferred; the controller
 * lock held. */
static VOID hcdPollBus(PXHCI_CORE hc, PXHCI_POLL_BUS bus)
{
    PXHCI_EXTENSION ext;
    PHCD_USB_DEVICE dev;
    PHCD_PIPE pipe;
    PHCD_PIPE sp;
    ULONG slots;
    ULONG i;
    ULONG dci;
    ULONG id;
    ULONG ms;

    ext = &hc->Hc;
    bus->Command = (ext->CommandState != XHCI_CMD_STATE_IDLE) ? 1UL : 0UL;
    bus->Async = 0;
    bus->PeriodicMs = 0;
    bus->PortsBusy = (hc->PollPortsBusy != 0) ? 1UL : 0UL;
    slots = ext->HcInfo.MaxSlots;
    if (slots > XHCI_MAX_SLOTS) {
        slots = XHCI_MAX_SLOTS;
    }
    for (i = 1; i <= slots && !bus->Async; i++) {
        dev = hc->SlotDevice[i];
        if (dev == NULL) {
            continue;
        }
        if (dev->Ep0Queue.Count != 0) {
            bus->Async = 1;
            break;
        }
        for (dci = 2; dci < 32 && !bus->Async; dci++) {
            pipe = dev->Pipes[dci];
            if (pipe == NULL) {
                continue;
            }
            if (pipe->Streams != NULL) {
                for (id = 1; id <= pipe->Streams->Count &&
                             id < XHCI_STREAM_MAX_ENTRIES;
                     id++) {
                    sp = pipe->Streams->Pipe[id];
                    if (sp != NULL && sp->Queue != NULL &&
                        sp->Queue->Count != 0) {
                        bus->Async = 1;
                        break;
                    }
                }
                continue;
            }
            if (pipe->Queue == NULL || pipe->Queue->Count == 0) {
                continue;
            }
            if (pipe->TransferType != XHCI_PIPE_XFER_INTERRUPT) {
                bus->Async = 1;
                break;
            }
            if (dev->Hub != NULL) {
                /* A hub's status endpoint: nothing shorter than the idle
                 * period (record 15 section 6.1). */
                continue;
            }
            ms = XhciPollIntervalMs(pipe->Ep.Interval);
            if (ms == 0) {
                ms = 1;
            }
            if (bus->PeriodicMs == 0 || ms < bus->PeriodicMs) {
                bus->PeriodicMs = ms;
            }
        }
    }
}

/*
 * One look (record 15 section 4.2): IP, IE and INTE all 1. Two reads,
 * no write. Context: deferred; the controller lock held.
 */
static ULONG hcdPollLook(PXHCI_CORE hc)
{
    PXHCI_EXTENSION ext;
    ULONG iman;
    ULONG usbcmd;

    ext = &hc->Hc;
#if defined(XHCI_FLAVOUR_QEMU)
    if (hc->QemuDeadLatched) {
        return 1;
    }
#endif
    iman = XhciReadIr0(ext, XHCI_IR_IMAN);
    if (iman == 0xFFFFFFFFUL ||
        (iman & (XHCI_IMAN_IP | XHCI_IMAN_IE)) !=
            (XHCI_IMAN_IP | XHCI_IMAN_IE)) {
        return 0;
    }
    usbcmd = XhciReadOp(ext, XHCI_OP_USBCMD);
    if (usbcmd == 0xFFFFFFFFUL || (usbcmd & XHCI_USBCMD_INTE) == 0) {
        return 0;
    }
    return 1;
}

/*
 * The move (record 15 section 4.2), by the watcher's run as the owner:
 * the delivery and reason, the host told (RdcuSvcDeliveryPolled: its own
 * words of the delivery, its reason and the routing quirk's), the re-arm
 * closed off, LineMoved, the retirement under the interrupt's exclusion,
 * and the role. Context: deferred; the controller lock held.
 */
static VOID hcdPollMove(PXHCI_CORE hc, ULONG pairs)
{
    PXHCI_EXTENSION ext;
    RDCU_TOKEN pollIrql;
    ULONG result;

    ext = &hc->Hc;
    ext->EventDelivery = XHCI_POLL_DELIVERY_POLL;
    RdcuSvcDeliveryPolled((RDCU_HOST *)hc->Host);
    hc->Counters.IntrDelivery = XHCI_POLL_DELIVERY_POLL;
    hc->Counters.IntrReason = XHCI_POLL_R_AUTO_LINE_DEAD;
    ext->Flags &= ~XHCI_EXT_FLAG_INTERRUPTS;
    ext->LineMoved = 1;
    ext->LineRetireState = XHCI_POLL_RETIRED_OWED;
    hc->Counters.LineRetireState = XHCI_POLL_RETIRED_OWED;
    hc->Counters.LineMoves = 1;
    XhciLogNoteLocked(ext, "intr.moved", pairs);
#if defined(XHCI_FLAVOUR_QEMU)
    /* The claims the stand-in dead line withheld up to the move (record 15
     * section 11): what the ISR acknowledged and queued no drain for. */
    XhciLogNoteLocked(ext, "qemu.inj.deadline.isr",
                      (ULONG)hc->QemuDeadClaims);
#endif
    (VOID)hcdPollRetireLocked(hc, &result);
    /* The mask's own outcome, apart from the IP step's (record 15 section
     * 8): both enables proven down unless the first step failed. */
    hc->Counters.LineMoveMasked =
        (result == XHCI_POLL_RETIRE_PROVEN || result == XHCI_POLL_RETIRE_IP)
            ? 1UL
            : 0UL;
    XhciLogNoteLocked(ext, "intr.moved.masked", hc->Counters.LineMoveMasked);
    pollIrql = RdcuSvcPollLock((RDCU_HOST *)hc->Host);
    XhciPollServe(&hc->Poll);
    hc->Counters.PollRole = XHCI_POLL_ROLE_SERVE;
    RdcuSvcPollUnlock((RDCU_HOST *)hc->Host, pollIrql);
    /* The role is SERVE and the delivery poll: the finer timer's inputs. */
    XhciTickReconcileLocked(hc);
}

/*
 * The poll timer's callback, from the core's deferred run (XhciTimersRun),
 * where the host's kernel timer's deferred routine was. Its context is the
 * core's state, by value, read back byte by byte, the run's copy having no
 * alignment of its own. Context: deferred; no lock held on entry.
 */
static VOID hcdPollFire(PVOID owner, PVOID context)
{
    PXHCI_CORE hc;
    PXHCI_EXTENSION ext;
    XHCI_POLL_BUS bus;
    XHCI_LOCK_WORD oldIrql;
    RDCU_TOKEN pollIrql;
    PUCHAR to;
    const UCHAR *from;
    ULONG take;
    ULONG role;
    ULONG now;
    ULONG decision;
    ULONG state;
    ULONG ms;
    ULONG displaced;
    ULONG asserted;
    ULONG claims;
    ULONG dead;
    ULONG pairs;
    ULONG drained;
    ULONG bounds;
    ULONG portEvents;
    ULONG epoch;
    ULONG armed;
    ULONG i;

    UNREFERENCED_PARAMETER(owner);

    hc = NULL;
    to = (PUCHAR)&hc;
    from = (const UCHAR *)context;
    for (i = 0; i < (ULONG)sizeof(hc); i++) {
        to[i] = from[i];
    }
    ext = &hc->Hc;
    /* The finer timer's observation epoch, read BEFORE the entry time
     * (record 15 section 7.2.9): a call that lands between the two reads
     * moves the epoch past this value, so the observation's read below
     * sees it and the sample counts nothing. Read after the time, a call
     * landing between them would date a pre-call time under the post-call
     * epoch. */
    epoch = XhciTickEpoch(hc);
    now = hcdPollNow();
    decision = hc->PollValues.IdleMs;
    state = XHCI_POLL_BUS_IDLE;

    pollIrql = RdcuSvcPollLock((RDCU_HOST *)hc->Host);
    take = XhciPollTake(&hc->Poll);
    role = hc->Poll.Role;
    /* The period this run was armed for. */
    armed = hc->Counters.PollPeriodLast;
    RdcuSvcPollUnlock((RDCU_HOST *)hc->Host, pollIrql);
    if (take == XHCI_POLL_TAKE_NONE) {
        return;
    }
    if (take == XHCI_POLL_TAKE_CLOSING) {
        goto epilogue;
    }

    XhciControllerLockAcquire(ext, &oldIrql);
    if (!hcdPollAdmitted(hc)) {
        pollIrql = RdcuSvcPollLock((RDCU_HOST *)hc->Host);
        XhciPollPark(&hc->Poll);
        RdcuSvcPollUnlock((RDCU_HOST *)hc->Host, pollIrql);
        hc->Counters.PollParks++;
        /* The park is a boundary for the finer timer (section 7.2.6). */
        XhciTickBoundaryLocked(hc);
        XhciControllerLockRelease(ext, oldIrql);
        goto epilogue;
    }

    if (role == XHCI_POLL_ROLE_WATCH) {
        hcdPollQemuLatch(hc, now);
        hc->Counters.WatchLooks++;
        asserted = hcdPollLook(hc);
        claims = ext->InterruptsClaimed;
#if defined(XHCI_FLAVOUR_QEMU)
        claims -= (ULONG)hc->QemuDeadClaims;
#endif
        pollIrql = RdcuSvcPollLock((RDCU_HOST *)hc->Host);
        dead = XhciPollWatchLook(&hc->Poll, ext->PollServiceGen, asserted,
                                 claims, now);
        pairs = hc->Poll.WatchPairs;
        RdcuSvcPollUnlock((RDCU_HOST *)hc->Host, pollIrql);
        if (asserted) {
            hc->Counters.WatchAsserted++;
            if (pairs != 0) {
                hc->Counters.WatchStalePairs++;
            }
        }
        if (!dead || hc->PollValues.Mode != XHCI_POLL_MODE_AUTO ||
            ext->EventDelivery != XHCI_POLL_DELIVERY_LINE) {
            XhciControllerLockRelease(ext, oldIrql);
            goto epilogue;
        }
        hcdPollMove(hc, pairs);
    }

    /* The service pass. An owed retirement is tried at its start. */
    (VOID)hcdPollRetireLocked(hc, NULL);
    bounds = ext->DrainBoundHits;
    portEvents = hc->PortEvents;
    XhciControllerLockRelease(ext, oldIrql);

    drained = 0;
    (VOID)XhciEventDpcDrained(ext, FALSE, &drained);
    if (hc->PortEvents != portEvents) {
        RdcuSvcWakeWork((RDCU_HOST *)hcdPollHost(hc));
    }

    XhciControllerLockAcquire(ext, &oldIrql);
    hc->Counters.PollRuns++;
    if (drained != 0) {
        hc->Counters.PollRunsWithEvents++;
    }
    if (ext->EventsTotal != hc->PollLastEvents) {
        hc->PollLastEvents = ext->EventsTotal;
        hc->PollLastEventTime = now;
        hc->PollEventSeen = 1;
    }
    hcdPollBus(hc, &bus);
    bus.DrainedRecently = XhciPollRecent(&hc->PollEventSeen,
                                         hc->PollLastEventTime, now,
                                         hc->PollValues.IdleMs);
    bus.Bounded = (ext->DrainBoundHits != bounds &&
                   XhciEventRingPending(&ext->EventRing))
                      ? 1UL
                      : 0UL;
    decision = XhciPollDecidePeriod(&bus, hc->PollValues.ActiveMs,
                                    hc->PollValues.IdleMs, &state);
    /* The finer timer: held while ACTIVE, given back otherwise (record 15
     * section 7.2.6, decision T3). */
    XhciTickActiveLocked(hc,
                       (state == XHCI_POLL_BUS_ACTIVE) ? 1UL : 0UL);
    pollIrql = RdcuSvcPollLock((RDCU_HOST *)hc->Host);
    XhciPollObserve(&hc->PollObs, now);
    hc->Counters.PollIntervalMinMs = hc->PollObs.MinMs;
    hc->Counters.PollIntervalMaxMs = hc->PollObs.MaxMs;
    hc->Counters.PollIntervalsDiscarded = hc->PollObs.Discarded;
    /* The phase observation (section 7.2.9): this run's sample against the
     * last coherent one, the epoch read again in this hold, by the host
     * that keeps the finer timer. */
    XhciTickObserveLocked(hc, now, epoch, armed);
    RdcuSvcPollUnlock((RDCU_HOST *)hc->Host, pollIrql);
    XhciControllerLockRelease(ext, oldIrql);

epilogue:
    /* The only place the callback gives the poller up (record 15 section
     * 5.2): after both locks are released, the poll lock alone. The time is
     * taken again, so a PollOwed that fell due during the pass is served at
     * once (section 6.2) and the armed deadline is the one set. */
    now = hcdPollNow();
    pollIrql = RdcuSvcPollLock((RDCU_HOST *)hc->Host);
    if (hc->Poll.Role == XHCI_POLL_ROLE_WATCH) {
        state = XHCI_POLL_BUS_WATCH;
    } else if (hc->Poll.ParkPending) {
        state = XHCI_POLL_BUS_ACTIVE;
    } else if (hc->Poll.State == XHCI_POLL_S_FIRING && hc->Poll.OwedValid &&
               XhciPollEarlier(hc->Poll.Owed,
                               now + decision * XHCI_POLL_TICKS_PER_MS)) {
        /* A promotion owed during the pass wins the arm: the state is the
         * one that asked for it (record 15 section 8). */
        state = hc->PollOwedState;
    }
    if (XhciPollEnd(&hc->Poll, decision, now, hc->PollValues.ActiveMs,
                    hc->PollValues.IdleMs, &ms, &displaced)) {
        hcdPollArm(hc, ms, state);
        if (displaced) {
            hc->Counters.PollArmsDisplaced++;
        }
    }
    RdcuSvcPollUnlock((RDCU_HOST *)hc->Host, pollIrql);
}
