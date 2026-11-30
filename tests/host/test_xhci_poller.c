/*
 * test_xhci_poller.c - host test of the xHCI core's poller (src/xhci/
 * xhci_poller.c; design record 0034, step 4), the file included with its
 * pure half xhci_poll.c and the real timer table xhci_timers.c, on a fake
 * host that keeps a millisecond clock, the contract's poll lock, the
 * deferred run's asks, the kick, the interrupt's exclusion and the
 * delivery notice, and a register model of IMAN and USBCMD:
 *
 * - the grant: the poll timer armed on the core's table at the active
 *   period, the kick counted, the finer timer's grant told;
 * - a run with nothing to do: the next poll at the idle period from the
 *   run, the interval observed in milliseconds;
 * - the promotion (record 0034, section 4.5): before the poll's run (the
 *   armed deadline taken back and brought earlier), during it (owed, taken
 *   by the run's end, its state kept), after it (brought earlier again),
 *   and a later need never moving it later; each ending with the earliest
 *   deadline asked of the host;
 * - the doorbell's need: an interrupt endpoint's interval, a hub's status
 *   endpoint at the idle period;
 * - the close: from an armed timer (taken back, no wait), during a run
 *   (closing, ended by the run, nothing armed after it);
 * - an arm the table refuses: the poller parked, the close ending at once;
 * - the move from a dead line: the delivery notice once, under the
 *   controller lock; the retirement under the interrupt's exclusion,
 *   never with the poll lock held; the role SERVE;
 * - the peek: the deferred run asked under a poll delivery with an event
 *   pending, not once the poller is closed;
 * - the clock across the millisecond count's wrap;
 * - the containment of a controller not started: nothing tried.
 *
 * The file under test is included by XHCI_POLLER_SRC when it is defined,
 * so that an altered copy can be built against the same cases.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif
#ifdef XHCI_POLLER_SRC
#include XHCI_POLLER_SRC
#else
#include "../../src/xhci/xhci_poller.c"
#endif

static int Fails;
static const char *Case = "";

#define CHECK(cond, what) \
    do { if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The fake host ------------------------------------------------- */

static XHCI_CORE Core;
static HCD_USB_DEVICE Dev;
static HCD_PIPE Pipe;
static int HostToken;

static ULONG NowMs;             /* RdcuSvcClockMs */
static ULONG DeferAsks;
static ULONG DeferLastMs;
static ULONG CtlDepth;          /* the controller lock */
static ULONG PollDepth;         /* the poll lock */
static ULONG OrderBroken;       /* the controller lock taken inside the poll lock */
static ULONG Kicks;
static ULONG KicksUnlocked;     /* a kick with the poll lock not held */
static ULONG IrqSyncs;
static ULONG IrqSyncUnderPoll;
static ULONG Polled;            /* RdcuSvcDeliveryPolled */
static ULONG PolledUnderCtl;

static ULONG Started;
static ULONG Powered;
static ULONG DrainAdmitted;
static ULONG Waits;             /* HcdIoWaitTick */
static ULONG Wakes;
static ULONG Resets;
static ULONG TmrGrants;
static ULONG TmrBounds;
static ULONG TmrActive;
static ULONG TmrActiveCalls;
static ULONG TmrSignals;
static ULONG TmrObserves;
static ULONG RingPending;
static ULONG EventsPerDrain;
static ULONG Iman;
static ULONG Usbcmd;
static ULONG PciCommand;
/* A step made inside the run's drain, as another context would. */
static void (*DuringDrain)(void);

static ULONG ClockReads, EpochClockReads;
RDCU_U32 RdcuSvcClockMs(void) { ClockReads++; return NowMs; }

void RdcuSvcDeferAt(RDCU_HOST *host, RDCU_U32 ms)
{
    CHECK(host == (RDCU_HOST *)&HostToken, "the deferred run asked of our host");
    DeferAsks++;
    DeferLastMs = ms;
}

RDCU_TOKEN HcdTimerLock(PVOID host) { (void)host; return 3; }
VOID HcdTimerUnlock(PVOID host, RDCU_TOKEN token) { (void)host; (void)token; }

RDCU_TOKEN RdcuSvcPollLock(RDCU_HOST *host)
{
    CHECK(host == (RDCU_HOST *)&HostToken, "the poll lock of our host");
    CHECK(PollDepth == 0, "the poll lock not taken twice");
    PollDepth++;
    return 5;
}

void RdcuSvcPollUnlock(RDCU_HOST *host, RDCU_TOKEN token)
{
    (void)host;
    CHECK(token == 5, "the poll lock's token handed back");
    CHECK(PollDepth == 1, "the poll lock released once");
    PollDepth = 0;
}

void RdcuSvcKick(RDCU_HOST *host)
{
    (void)host;
    Kicks++;
    if (PollDepth == 0) {
        KicksUnlocked++;
    }
}

RDCU_U32 RdcuSvcIrqSync(RDCU_HOST *host, RDCU_IRQ_FN fn, void *context)
{
    (void)host;
    IrqSyncs++;
    if (PollDepth != 0) {
        IrqSyncUnderPoll++;
    }
    return fn(context);
}

void RdcuSvcDeliveryPolled(RDCU_HOST *host)
{
    (void)host;
    Polled++;
    if (CtlDepth != 0) {
        PolledUnderCtl++;
    }
}

VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql)
{
    (void)ext;
    if (PollDepth != 0) {
        OrderBroken++;
    }
    CHECK(CtlDepth == 0, "the controller lock not taken twice");
    CtlDepth++;
    *oldIrql = 0;
}

VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql)
{
    (void)ext;
    (void)oldIrql;
    CHECK(CtlDepth == 1, "the controller lock released once");
    CtlDepth = 0;
}

VOID XhciLogNote(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)ext; (void)label; (void)value;
}

VOID XhciLogNoteLocked(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)ext; (void)label; (void)value;
}

ULONG XhciReadOp(PXHCI_EXTENSION ext, ULONG opOffset)
{
    (void)ext;
    return (opOffset == XHCI_OP_USBCMD) ? Usbcmd : 0UL;
}

VOID XhciWriteOp(PXHCI_EXTENSION ext, ULONG opOffset, ULONG value)
{
    (void)ext;
    if (opOffset == XHCI_OP_USBCMD) {
        Usbcmd = value;
    }
}

ULONG XhciReadIr0(PXHCI_EXTENSION ext, ULONG irOffset)
{
    (void)ext;
    (void)irOffset;
    return Iman;
}

/* IP is write-one-to-clear; IE as written. */
VOID XhciWriteIr0(PXHCI_EXTENSION ext, ULONG irOffset, ULONG value)
{
    (void)ext;
    (void)irOffset;
    Iman = (value & XHCI_IMAN_IE) |
           ((Iman & XHCI_IMAN_IP) & ~(value & XHCI_IMAN_IP));
}

MPSTATUS XhciReadPciConfig(PXHCI_EXTENSION ext, ULONG offset, PVOID buffer,
                           ULONG length)
{
    (void)ext; (void)offset; (void)length;
    *(USHORT *)buffer = (USHORT)PciCommand;
    return MP_STATUS_SUCCESS;
}

MPSTATUS XhciWritePciConfig(PXHCI_EXTENSION ext, ULONG offset, PVOID buffer,
                            ULONG length)
{
    (void)ext; (void)offset; (void)length;
    PciCommand = *(USHORT *)buffer;
    return MP_STATUS_SUCCESS;
}

ULONG XhciEventRingPending(const XHCI_EVENT_RING *ring)
{
    (void)ring;
    return RingPending;
}

ULONG XhciEventDpcDrained(PXHCI_EXTENSION ext, BOOLEAN enableInterrupts,
                          PULONG drained)
{
    (void)enableInterrupts;
    CHECK(CtlDepth == 0 && PollDepth == 0, "the drain with no lock held");
    if (DuringDrain != NULL) {
        DuringDrain();
    }
    *drained = EventsPerDrain;
    ext->EventsTotal += EventsPerDrain;
    return 0;
}

VOID XhciRequestControllerResetWhy(PXHCI_EXTENSION ext, ULONG reason,
                                   ULONG extra, ULONG extra2)
{
    (void)ext; (void)reason; (void)extra; (void)extra2;
    Resets++;
}

ULONG HcdCtlDrainAdmitted(struct _HCD_CONTROLLER *hc) { (void)hc; return DrainAdmitted; }
ULONG HcdCtlPowered(struct _HCD_CONTROLLER *hc) { (void)hc; return Powered; }
ULONG HcdCtlStarted(struct _HCD_CONTROLLER *hc) { (void)hc; return Started; }

void RdcuSvcWakeWork(RDCU_HOST *host) { (void)host; Wakes++; }

/* The close's wait: a run that the close waits for never comes in one
 * thread, so the wait gives up after a few ticks, counted as a failure,
 * by closing the poller itself. */
VOID HcdIoWaitTick(struct _HCD_CONTROLLER *hc)
{
    (void)hc;
    Waits++;
    if (Waits > 5) {
        CHECK(0, "the close waited for a run that cannot come");
        Core.Poll.State = XHCI_POLL_S_CLOSED;
    }
}

VOID XhciTickGrantLocked(PXHCI_CORE hc)
{
    (void)hc;
    CHECK(CtlDepth == 1 && PollDepth == 0, "the grant told under the controller lock alone");
    TmrGrants++;
}

VOID XhciTickBoundaryLocked(PXHCI_CORE hc)
{
    (void)hc;
    CHECK(CtlDepth == 1 && PollDepth == 0, "a boundary told under the controller lock alone");
    TmrBounds++;
}

VOID XhciTickActiveLocked(PXHCI_CORE hc, ULONG active)
{
    (void)hc;
    CHECK(CtlDepth == 1 && PollDepth == 0, "ACTIVE told under the controller lock alone");
    TmrActive = active;
    TmrActiveCalls++;
}

VOID XhciTickReconcileLocked(PXHCI_CORE hc)
{
    (void)hc;
    TmrSignals++;
}

ULONG XhciTickEpoch(PXHCI_CORE hc)
{
    (void)hc;
    CHECK(CtlDepth == 0 && PollDepth == 0, "the epoch read with no lock held");
    EpochClockReads = ClockReads;
    return 2;
}

VOID XhciTickObserveLocked(PXHCI_CORE hc, ULONG now, ULONG epoch,
                         ULONG armedMs)
{
    (void)hc; (void)now; (void)armedMs;
    CHECK(CtlDepth == 1 && PollDepth == 1, "the observation under both locks");
    CHECK(epoch == 2, "the observation given the epoch read at the entry");
    CHECK(ClockReads > EpochClockReads, "epoch precedes the timestamp");
    TmrObserves++;
}

/* ---- Helpers --------------------------------------------------------- */

#define ACTIVE_MS 1UL
#define IDLE_MS 50UL
#define T_POLL (&Core.Timers.Timer[XHCI_TIMER_POLL])

static void reset(ULONG role, ULONG delivery)
{
    memset(&Core, 0, sizeof(Core));
    memset(&Dev, 0, sizeof(Dev));
    memset(&Pipe, 0, sizeof(Pipe));
    Core.Host = &HostToken;
    Core.PollValues.ActiveMs = ACTIVE_MS;
    Core.PollValues.IdleMs = IDLE_MS;
    Core.PollValues.Mode = XHCI_POLL_MODE_AUTO;
    Core.Hc.Flags = XHCI_EXT_FLAG_STARTED | XHCI_EXT_FLAG_INITIALIZED;
    Core.Hc.EventDelivery = delivery;
    Core.Hc.HcInfo.MaxSlots = 4;
    Core.Hc.HcInfoStatus = XHCI_HC_OK;
    Core.Hc.CommandState = XHCI_CMD_STATE_IDLE;
    NowMs = 1000;
    DeferAsks = 0;
    DeferLastMs = 0;
    CtlDepth = 0;
    PollDepth = 0;
    OrderBroken = 0;
    Kicks = 0;
    KicksUnlocked = 0;
    IrqSyncs = 0;
    IrqSyncUnderPoll = 0;
    Polled = 0;
    PolledUnderCtl = 0;
    Core.PollConnected = 1;
    Started = 1;
    Powered = 1;
    DrainAdmitted = 1;
    Waits = 0;
    Wakes = 0;
    Resets = 0;
    TmrGrants = 0;
    TmrBounds = 0;
    TmrActive = 0;
    TmrActiveCalls = 0;
    TmrSignals = 0;
    TmrObserves = 0;
    RingPending = 0;
    EventsPerDrain = 0;
    Iman = 0;
    Usbcmd = 0;
    PciCommand = 0;
    DuringDrain = NULL;
    XhciPollInit(&Core.Poll);
    XhciTimersOpen(&Core.Timers, &HostToken, &Core, 16);
    HcdPollOpen(&Core, role);
}

/* The deadline armed on the core's table, as ms from now. */
static LONG armedIn(void)
{
    return (LONG)(T_POLL->Deadline - NowMs);
}

static void runAt(ULONG ms)
{
    NowMs = ms;
    XhciTimersRun(&Core.Timers);
}

static void promote(ULONG needMs)
{
    XHCI_LOCK_WORD w;

    XhciControllerLockAcquire(&Core.Hc, &w);
    HcdPollPromoteLocked(&Core, needMs);
    XhciControllerLockRelease(&Core.Hc, w);
}

static void doorbell(ULONG slot, ULONG value)
{
    XHCI_LOCK_WORD w;

    XhciControllerLockAcquire(&Core.Hc, &w);
    HcdSvcDoorbell(&Core.Hc, slot, value);
    XhciControllerLockRelease(&Core.Hc, w);
}

/* ---- The cases ------------------------------------------------------ */

static void caseGrant(void)
{
    Case = "the grant";
    reset(XHCI_POLL_ROLE_SERVE, XHCI_POLL_DELIVERY_POLL);
    CHECK(Core.Poll.State == XHCI_POLL_S_PARKED, "opened parked");
    HcdPollGrant(&Core);
    CHECK(Core.Hc.PollService == 1, "the service granted");
    CHECK(Core.Poll.State == XHCI_POLL_S_ARMED, "armed");
    CHECK(T_POLL->Armed == 1, "the poll timer armed on the core's table");
    CHECK(armedIn() == (LONG)ACTIVE_MS, "at the active period");
    CHECK(DeferAsks >= 1 && DeferLastMs == ACTIVE_MS, "the earliest asked of the host");
    CHECK(Core.Counters.PollKicks == 1, "the kick counted");
    CHECK(Core.Counters.PollPeriodLast == ACTIVE_MS, "the period recorded");
    CHECK(TmrGrants == 1, "the finer timer told of the grant");
    CHECK(OrderBroken == 0, "the lock order kept");
}

static void caseIdleRun(void)
{
    Case = "a run with nothing to do";
    reset(XHCI_POLL_ROLE_SERVE, XHCI_POLL_DELIVERY_POLL);
    HcdPollGrant(&Core);
    runAt(1001);
    CHECK(Core.Counters.PollRuns == 1, "one run");
    CHECK(Core.Poll.State == XHCI_POLL_S_ARMED, "armed again");
    CHECK(armedIn() == (LONG)IDLE_MS, "at the idle period from the run");
    CHECK(Core.Counters.PollStateLast == XHCI_POLL_BUS_IDLE, "its state idle");
    CHECK(TmrActive == 0 && TmrActiveCalls == 1, "the finer timer told not ACTIVE");
    CHECK(TmrObserves == 1, "the phase observed once");
    runAt(1051);
    CHECK(Core.Counters.PollRuns == 2, "a second run at the idle deadline");
    CHECK(Core.Counters.PollIntervalMinMs == 50 &&
              Core.Counters.PollIntervalMaxMs == 50,
          "the interval observed in milliseconds");
    CHECK(OrderBroken == 0, "the lock order kept");
}

static void casePromoteBefore(void)
{
    Case = "a promotion before the run";
    reset(XHCI_POLL_ROLE_SERVE, XHCI_POLL_DELIVERY_POLL);
    HcdPollGrant(&Core);
    runAt(1001);                        /* armed at 1051 */
    NowMs = 1010;
    promote(8);
    CHECK(Core.Poll.State == XHCI_POLL_S_ARMED, "still armed");
    CHECK(armedIn() == 8, "brought earlier, to the need");
    CHECK(DeferLastMs == 8, "the earlier deadline asked of the host");
    CHECK(Core.Counters.PollPromotions == 1, "the promotion counted");
    CHECK(Core.Counters.PollStateLast == XHCI_POLL_BUS_PERIODIC, "its state periodic");
    CHECK(T_POLL->Arms == 3, "one arm made for it");
    runAt(1017);
    CHECK(Core.Counters.PollRuns == 1, "not served before its deadline");
    runAt(1018);
    CHECK(Core.Counters.PollRuns == 2, "served at it");
}

static void promoteDuring(void)
{
    XHCI_LOCK_WORD w;

    NowMs += 1;
    XhciControllerLockAcquire(&Core.Hc, &w);
    HcdPollPromoteLocked(&Core, 0);     /* the active period */
    XhciControllerLockRelease(&Core.Hc, w);
}

static void casePromoteDuring(void)
{
    Case = "a promotion during the run";
    reset(XHCI_POLL_ROLE_SERVE, XHCI_POLL_DELIVERY_POLL);
    HcdPollGrant(&Core);
    DuringDrain = promoteDuring;
    runAt(1001);
    DuringDrain = NULL;
    CHECK(Core.Counters.PollPromotions == 1, "the promotion counted");
    CHECK(Core.Poll.State == XHCI_POLL_S_ARMED, "armed by the run's end");
    /* owed at 1003 (1002 + 1 ms); the run's end at 1002 arms the earlier
     * of the owed deadline and its idle decision */
    CHECK(armedIn() <= 1, "the owed deadline won the arm, not the idle period");
    CHECK(DeferLastMs <= 1, "and the host asked for it");
    CHECK(Core.Counters.PollStateLast == XHCI_POLL_BUS_ACTIVE,
          "the state that asked for it kept");
    CHECK(TmrActive == 0, "the run's own decision told last");
}

static void casePromoteAfterAndLater(void)
{
    Case = "a promotion after the run, and a later need";
    reset(XHCI_POLL_ROLE_SERVE, XHCI_POLL_DELIVERY_POLL);
    HcdPollGrant(&Core);
    runAt(1001);                        /* armed at 1051 */
    NowMs = 1040;
    promote(30);                        /* 1070: later than 1051 */
    CHECK(armedIn() == 11, "a later need never moves it later");
    CHECK(Core.Counters.PollPromotions == 0, "nothing counted");
    promote(4);                         /* 1044 */
    CHECK(armedIn() == 4, "an earlier one brings it earlier");
    CHECK(DeferLastMs == 4, "and the host asked for it");
    CHECK(TmrActive == 0, "a periodic need not ACTIVE");
    promote(0);
    CHECK(armedIn() == (LONG)ACTIVE_MS, "the active period's need");
    CHECK(TmrActive == 1, "ACTIVE for the finer timer");
}

static void caseDoorbell(void)
{
    Case = "the doorbell's need";
    reset(XHCI_POLL_ROLE_SERVE, XHCI_POLL_DELIVERY_POLL);
    Core.SlotDevice[1] = &Dev;
    Dev.Pipes[3] = &Pipe;
    Pipe.TransferType = XHCI_PIPE_XFER_INTERRUPT;
    Pipe.Ep.Interval = 6;               /* 2^6 x 125 us = 8 ms */
    HcdPollGrant(&Core);
    runAt(1001);                        /* armed at 1051 */
    NowMs = 1010;
    doorbell(1, 3);
    CHECK(armedIn() == 8, "the interrupt endpoint's interval");
    Dev.Hub = (struct _HCD_HUB *)&Dev;
    runAt(1018);
    NowMs = 1020;
    doorbell(1, 3);
    CHECK(armedIn() == (LONG)(1068 - 1020), "a hub's status endpoint at the idle period: no change");
    Dev.Hub = NULL;
    Core.Hc.EventDelivery = XHCI_POLL_DELIVERY_LINE;
    doorbell(1, 3);
    CHECK(armedIn() == (LONG)(1068 - 1020), "nothing under a line delivery");
}

static void caseCloseArmed(void)
{
    Case = "the close of an armed poller";
    reset(XHCI_POLL_ROLE_SERVE, XHCI_POLL_DELIVERY_POLL);
    HcdPollGrant(&Core);
    HcdPollClose(&Core);
    CHECK(Core.Poll.State == XHCI_POLL_S_CLOSED, "closed");
    CHECK(T_POLL->Armed == 0, "the arm taken back from the table");
    CHECK(Waits == 0, "no wait");
    runAt(1100);
    CHECK(Core.Counters.PollRuns == 0, "never served");
}

static void closeDuring(void)
{
    RDCU_TOKEN t;

    t = RdcuSvcPollLock((RDCU_HOST *)&HostToken);
    CHECK(XhciPollCloseBegin(&Core.Poll) == XHCI_POLL_C_WAIT, "the close waits for the run");
    RdcuSvcPollUnlock((RDCU_HOST *)&HostToken, t);
}

static void caseCloseFiring(void)
{
    Case = "the close during a run";
    reset(XHCI_POLL_ROLE_SERVE, XHCI_POLL_DELIVERY_POLL);
    HcdPollGrant(&Core);
    DuringDrain = closeDuring;
    runAt(1001);
    DuringDrain = NULL;
    CHECK(Core.Poll.State == XHCI_POLL_S_CLOSED, "the run's end closed it");
    CHECK(T_POLL->Armed == 0, "nothing armed after it");
    HcdPollClose(&Core);
    CHECK(Waits == 0, "the close then ends at once");
}

static void caseRefused(void)
{
    Case = "an arm the table refuses";
    reset(XHCI_POLL_ROLE_SERVE, XHCI_POLL_DELIVERY_POLL);
    XhciTimersClose(&Core.Timers);
    HcdPollGrant(&Core);
    CHECK(Core.Poll.State == XHCI_POLL_S_PARKED, "parked, not armed");
    CHECK(T_POLL->Refused == 1, "the refusal counted by the table");
    HcdPollClose(&Core);
    CHECK(Core.Poll.State == XHCI_POLL_S_CLOSED, "closed");
    CHECK(Waits == 0, "the close ends at once");
}

static void caseMove(void)
{
    ULONG t;

    Case = "the move from a dead line";
    reset(XHCI_POLL_ROLE_WATCH, XHCI_POLL_DELIVERY_LINE);
    Core.Hc.Flags |= XHCI_EXT_FLAG_INTERRUPTS;
    Iman = XHCI_IMAN_IP | XHCI_IMAN_IE;
    Usbcmd = XHCI_USBCMD_INTE;
    HcdPollGrant(&Core);
    CHECK(armedIn() == (LONG)XHCI_POLL_WATCH_MS, "the watcher at its own period");
    for (t = 1100; t <= 1500 && Polled == 0; t += XHCI_POLL_WATCH_MS) {
        runAt(t);
    }
    CHECK(Polled == 1, "the host told once");
    CHECK(PolledUnderCtl == 1, "told under the controller lock");
    CHECK(Core.Hc.EventDelivery == XHCI_POLL_DELIVERY_POLL, "the delivery a poll");
    CHECK(Core.Hc.LineMoved == 1, "the line moved");
    CHECK((Core.Hc.Flags & XHCI_EXT_FLAG_INTERRUPTS) == 0, "the re-arm closed off");
    CHECK(Core.Poll.Role == XHCI_POLL_ROLE_SERVE, "the role SERVE");
    CHECK(Core.Counters.IntrReason == XHCI_POLL_R_AUTO_LINE_DEAD, "the reason");
    CHECK(IrqSyncs >= 1 && IrqSyncUnderPoll == 0,
          "the retirement under the interrupt's exclusion, never with the poll lock");
    CHECK(Core.Hc.LineRetired == 1, "the line retired");
    CHECK(TmrSignals == 1, "the finer timer's thread told");
    CHECK(Core.Counters.PollRuns == 1, "the move's run served the ring");
    CHECK(OrderBroken == 0, "the lock order kept");
}

static void casePeek(void)
{
    XHCI_LOCK_WORD w;

    Case = "the peek";
    reset(XHCI_POLL_ROLE_SERVE, XHCI_POLL_DELIVERY_POLL);
    HcdPollGrant(&Core);
    RingPending = 1;
    XhciControllerLockAcquire(&Core.Hc, &w);
    HcdPollPeekLocked(&Core);
    XhciControllerLockRelease(&Core.Hc, w);
    CHECK(Kicks == 1 && KicksUnlocked == 0, "the deferred run asked, under the poll lock");
    HcdPollClose(&Core);
    XhciControllerLockAcquire(&Core.Hc, &w);
    HcdPollPeekLocked(&Core);
    XhciControllerLockRelease(&Core.Hc, w);
    CHECK(Kicks == 1, "not once the poller is closed");
    RingPending = 0;
}

static void caseWrap(void)
{
    Case = "the clock across the wrap";
    reset(XHCI_POLL_ROLE_SERVE, XHCI_POLL_DELIVERY_POLL);
    NowMs = 0xFFFFFFF0UL;
    HcdPollGrant(&Core);
    runAt(0xFFFFFFF1UL);                /* armed 50 ms on, past the wrap */
    CHECK(armedIn() == (LONG)IDLE_MS, "armed across the wrap");
    NowMs = 0x10UL;
    promote(4);
    CHECK(armedIn() == 4, "a promotion compared across the wrap");
    runAt(0x14UL);
    CHECK(Core.Counters.PollRuns == 2, "served after the wrap");
    CHECK(Core.Counters.PollIntervalMinMs == 35, "the interval across the wrap");
}

static void caseContain(void)
{
    Case = "the containment";
    reset(XHCI_POLL_ROLE_SERVE, XHCI_POLL_DELIVERY_POLL);
    Core.Hc.LineMoved = 1;
    Started = 0;
    CHECK(HcdPollContain(&Core) == 2, "not started: nothing tried");
    CHECK(IrqSyncs == 0 && PciCommand == 0, "no register or configuration access");
    Started = 1;
    Powered = 0;
    CHECK(HcdPollContain(&Core) == 2, "not powered: nothing tried");
    Powered = 1;
    Iman = XHCI_IMAN_IP | XHCI_IMAN_IE;
    Usbcmd = XHCI_USBCMD_INTE;
    CHECK(HcdPollContain(&Core) == 1, "retired");
    CHECK(Core.Hc.LineRetired == 1, "the line retired");
    CHECK(IrqSyncs >= 1, "under the interrupt's exclusion");
}

int main(void)
{
    caseGrant();
    caseIdleRun();
    casePromoteBefore();
    casePromoteDuring();
    casePromoteAfterAndLater();
    caseDoorbell();
    caseCloseArmed();
    caseCloseFiring();
    caseRefused();
    caseMove();
    casePeek();
    caseWrap();
    caseContain();
    if (Fails != 0) {
        printf("test_xhci_poller: %d failures\n", Fails);
        return 1;
    }
    printf("test_xhci_poller: all cases passed\n");
    return 0;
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
