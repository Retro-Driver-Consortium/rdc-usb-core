/*
 * test_xhci_enumctl.c - host test of the rest of the xHCI core's
 * enumeration (design record 0050, section 5, pair 4: src/xhci/xhci_enumctl.c,
 * the part moved from rdc-usb-windows's rdcu_hcd_enum.c after pair 2's
 * layer), on a fake host with a scripted clock and counting stubs:
 *
 * - the first answer's settle: a generation asked (HcdEnumSettleAsk, 0
 *   with the wait off, never 0 otherwise, the thread woken by the host's
 *   handle), its deadline armed on the contract's clock (HcdEnumSettleArm,
 *   none with the wait off), and its three answers (HcdEnumSettleStep):
 *   settled (HCD_SETTLE_DONE), nothing left that could settle it
 *   (HCD_SETTLE_TORNDOWN: the root hub not started, detaching, or the
 *   thread not running), and the deadline (HCD_SETTLE_DEADLINE), due at
 *   and not one millisecond before SettleCapMs, a look owed meanwhile
 *   (XHCI_ENUM_SETTLE_STEP_MS); the answer's end (HcdEnumSettleEnd)
 *   retiring an unsettled generation, counting a deadline apart from a
 *   teardown, and waking the thread only when it retired one;
 * - the detach (HcdEnumDetach): nothing to wait for when the thread does
 *   not run; otherwise the route's bit raised, the thread woken, and the
 *   wait for the thread's leaving the contract's event wait on its event,
 *   in slices of HCD_WAIT_SLICE_MS with the bit raised and the lock
 *   released, until it is signalled, then the bit cleared. A cancelled
 *   slice yields for 1 ms before trying again;
 * - the resume and link keep decisions: neutral client-state translation,
 *   independent core suspend inputs and storage-specific vetoes;
 * - the presence word's readers moved with the rest (hcdCycleOwns,
 *   hcdRunAbandoned) with Presented 0 and 1 and the record's host part
 *   null, so a read of the host's PDO would fault;
 * - the send-back's refusals (HcdHoldRequestUsb2) counted through the
 *   contract's atomic add, and the drop (HcdEnumDrop) settling a keep owed
 *   through the contract's exchange, the dormant keeping asked of the host
 *   by its handle only when PnP stopped the PDOs first.
 *
 * xhci_enumctl.c is built in this unit (XHCI_ENUMCTL_C_PATH, so that an
 * altered copy can be built in its place), with the real deadlines
 * (xhci_core.c), the enumeration's pure rules (xhci_enum.c) and the
 * tolerance (xhci_tol.c) linked; the calls it makes that this suite does
 * not drive are counting stubs in tests/host/enumctl_rest.c, and one
 * cumulative check after the settle, detach, resume-keep and presence
 * cases, before the atomics cases (the drop's sweep of the ports reaches
 * them), finds that none was made.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif

#ifndef XHCI_ENUMCTL_C_PATH
#define XHCI_ENUMCTL_C_PATH "../../src/xhci/xhci_enumctl.c"
#endif
#include "xhci_enum.h"
static ULONG gone_enum_step(PXHCI_ENUM_PORT port, const XHCI_ENUM_EVENT *event,
                            PXHCI_ENUM_ACTION action);
#define XhciEnumStep gone_enum_step
#include XHCI_ENUMCTL_C_PATH
#undef XhciEnumStep

static int Fails, Checks;
static const char *Case = "";
/* enumctl_rest.c's counts of the calls this suite does not drive */
extern unsigned long RestStrayCalls;
extern const char *RestStrayLast;

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The fake host ------------------------------------------------- */

static XHCI_CORE Core;
static int HostToken;
#define HOST ((struct _HCD_CONTROLLER *)&HostToken)
#define RHOST ((RDCU_HOST *)&HostToken)

static HCD_USB_DEVICE Dev;
static RDCU_U32 ClientToken;
static ULONG LinkRestores, BotFlags;
static HCD_USB_DEVICE WalkDevs[4];
static HCD_PIPE WalkPipes[3];
static RDCU_U32 WalkHandles[4];
static ULONG WalkActive, QuietCount, DrainMask, SettleCount, ClaimCount;
static ULONG PortReads, RefReleased, DmaProofs, DmaPinned, TicketWaiting;
static RDCU_U32 Now;
static ULONG TicketTest, TicketQueries, ChildWaiting, ChildQueries;
static ULONG ImmediatePendingThrough, RootStateOnRead;
static ULONG HubLooks, HubConnected, HubCsc, HubResets, HubPresents, HubFrees;
static HCD_USB_DEVICE HubDevice, Departed, Arrival;
static PHCD_PORT ArrivalPort;

#include "gone_enum_fake.h"

/* Context: serialized enumeration work with the controller lock released. */
static ULONG gone_enum_step(PXHCI_ENUM_PORT port, const XHCI_ENUM_EVENT *event,
                            PXHCI_ENUM_ACTION action)
{
    if (TicketTest && ArrivalPort != NULL && port == &ArrivalPort->Enum) {
        return gone_enum_reply(ArrivalPort, &Arrival, event, action);
    }
    return XhciEnumStep(port, event, action);
}
#define CMD_TEST_PA 0x2100UL
static ULONG CmdTest, CmdSubmission, CmdLastReset, CmdResetAt, CmdWakeRounds;
static ULONG CmdClaims, CmdRefuse, CmdOwnAtHandoff;
static ULONG CmdElapsed, CmdEventAt, CmdEventKind, CmdLateAt, CmdLateMs;
#define CMD_EVENT_OWN 1
#define CMD_EVENT_LOSS 2
#define CMD_EVENT_MOVED 3
#define CMD_EVENT_CLEAN 4
#define CMD_EVENT_ROUTE 5
#define CMD_EVENT_WATCHDOG 6
static ULONG WrongHost;
static ULONG Wakes, Waits, WaitBadSlice, WaitSignalAt, Sets, Resets;
static ULONG WaitCancelCount, WaitSignals, DelayCalls;
static ULONG WaitFinishAt, WaitJoin, WaitJoinAt, StopDrops;
static ULONG Frozen;
static ULONG ClientState, ClientAsks, Dormants, Adds, Xchgs;
static ULONG LockDepth, LockFaults;
static ULONG WaitSawBit, WaitWrongEvent, WaitLocked;
static ULONG SerialHolds, SerialUnholds, SerialHeld, SerialWrongDev;
static RDCU_BOOL SerialUniqueAnswer;

static void reset_fake(void)
{
    memset(&Core, 0, sizeof(Core));
    memset(&Dev, 0, sizeof(Dev));
    Dev.Host = (struct _HCD_DEVICE_HOST *)(PVOID)&ClientToken;
    Core.Host = HOST;
    LinkRestores = BotFlags = 0;
    Now = 1000;
    CmdTest = CmdSubmission = CmdLastReset = CmdResetAt = CmdWakeRounds = 0;
    CmdClaims = CmdRefuse = CmdOwnAtHandoff = 0;
    CmdElapsed = CmdEventAt = CmdEventKind = CmdLateAt = CmdLateMs = 0;
    WrongHost = 0;
    TicketTest = TicketQueries = ChildWaiting = ChildQueries = 0;
    ImmediatePendingThrough = RootStateOnRead = 0;
    HubLooks = HubConnected = HubCsc = HubResets = HubPresents = HubFrees = 0;
    ArrivalPort = NULL;
    Wakes = Waits = WaitBadSlice = WaitSignalAt = Sets = Resets = 0;
    WaitCancelCount = WaitSignals = DelayCalls = 0;
    WaitFinishAt = WaitJoin = WaitJoinAt = Frozen = StopDrops = 0;
    ClientState = ClientAsks = Dormants = Adds = Xchgs = 0;
    LockDepth = LockFaults = 0;
    WaitSawBit = WaitWrongEvent = WaitLocked = 0;
    SerialHolds = SerialUnholds = SerialHeld = SerialWrongDev = 0;
    SerialUniqueAnswer = RDCU_TRUE;
}

static void host_h(struct _HCD_CONTROLLER *hc)
{
    if (hc != HOST)
        WrongHost++;
}

static void rhost_h(RDCU_HOST *host)
{
    if (host != RHOST)
        WrongHost++;
}

RDCU_U32 RdcuSvcClockMs(void)
{
    return Frozen ? 0 : Now;
}

/* Context: any. The clock stays fixed during the stopped-clock probe. */
void RdcuSvcStall(RDCU_U32 us)
{
    (void)us;
}

/* The event wait: a slice of the clock passes, signalled at the wait
 * WaitSignalAt (1-based). */
RDCU_U32 RdcuSvcEventWait(RDCU_HOST *host, RDCU_EVENT *ev, RDCU_U32 ms)
{
    rhost_h(host);
    Waits++;
    if (Frozen && Waits > 1000) {
        printf("%s: frozen detach retry limit exceeded\n", Case);
        exit(1);
    }
    if (CmdTest && ev == &Core.CmdDoneEvent) {
        CHECK(LockDepth == 0, "command event wait releases the controller lock");
        CHECK(ms <= XHCI_ENUM_BUSY_SLICE_MS, "command waits in slices");
        CmdElapsed += ms;
        Now += ms;
        if (CmdLateAt != 0 && CmdElapsed >= CmdLateAt) {
            CmdLateAt = 0;
            Now += CmdLateMs;
        }
        if (CmdEventAt != 0 && CmdElapsed >= CmdEventAt) {
            CmdEventAt = 0;
            switch (CmdEventKind) {
            case CMD_EVENT_OWN:
                Core.CmdDonePA = CMD_TEST_PA;
                Core.CmdDoneCode = XHCI_CC_SUCCESS;
                Core.CmdDoneControl = 0x1234;
                break;
            case CMD_EVENT_MOVED:
                Core.Hc.CommandGeneration++;
                Core.Hc.CommandState = XHCI_CMD_STATE_IDLE;
                /* Fall through: invalidation also signals loss. */
            case CMD_EVENT_LOSS:
                Core.CmdDoneLost = 1;
                break;
            case CMD_EVENT_CLEAN:
                XhciCmdAbortSet(&Core.CmdAbort, CMD_TEST_PA,
                                Core.Hc.CommandGeneration, 1);
                break;
            case CMD_EVENT_ROUTE:
                Core.CmdWaitLeave = HCD_LEAVE_DETACH;
                break;
            case CMD_EVENT_WATCHDOG:
                Core.Hc.CommandState = XHCI_CMD_STATE_ABORTING;
                Core.Hc.CommandAbortOrigin = XHCI_ABORT_WATCHDOG;
                Core.Hc.CommandAbortAt = Now;
                break;
            }
            return RDCU_WAIT_SIGNALLED;
        }
        if (CmdWakeRounds != 0) {
            CmdWakeRounds--;
            return RDCU_WAIT_SIGNALLED;
        }
        return RDCU_WAIT_TIMED_OUT;
    }
    if (ev != &Core.EnumDetachDone)
        WaitWrongEvent++;
    if ((Core.CmdWaitLeave & HCD_LEAVE_DETACH) != 0)
        WaitSawBit++;
    if (LockDepth != 0)
        WaitLocked++;
    if (ms != HCD_WAIT_SLICE_MS)
        WaitBadSlice++;
    if (Waits == WaitJoinAt) {
        Core.ThreadRunning = 0;
    }
    if (Waits == WaitFinishAt) {
        if (WaitJoin) {
            Core.ThreadRunning = 0;
            HcdEnumDrop(&Core);
        } else {
            hcdDetach(&Core, 0);
        }
    }
    if (Waits <= WaitCancelCount)
        return RDCU_WAIT_CANCELLED;
    if (Waits == WaitSignalAt) {
        WaitSignals++;
        return RDCU_WAIT_SIGNALLED;
    }
    Now += ms;
    return RDCU_WAIT_TIMED_OUT;
}

/* Context: host test work, no lock held. The stop has finished the walk. */
VOID HcdStrictForgetSlots(PXHCI_STRICT_RUN strict)
{
    CHECK(strict == &Core.Strict && LockDepth == 0, "stop clears slot state unlocked");
    StopDrops++;
}

void RdcuSvcEventSet(RDCU_HOST *host, RDCU_EVENT *ev)
{
    rhost_h(host);
    if (ev == &Core.EnumDetachDone) {
        CHECK(LockDepth == 1 && !Core.EnumTeardownPending &&
              !Core.EnumDetachRequested, "signal publishes the locked acknowledgement");
        Sets++;
    }
}

void RdcuSvcEventReset(RDCU_HOST *host, RDCU_EVENT *ev)
{
    (void)ev;
    rhost_h(host);
    Resets++;
}

RDCU_U32 RdcuSvcSleep(RDCU_HOST *host, RDCU_U32 ms)
{
    rhost_h(host);
    Now += ms;
    return RDCU_WAIT_ELAPSED;
}

void HcdSuspDelay(RDCU_HOST *host, RDCU_U32 ms)
{
    rhost_h(host);
    DelayCalls++;
    CHECK(ms == 1 && LockDepth == 0, "an unlocked 1 ms delay");
    CHECK(DelayCalls == Waits && Waits <= WaitCancelCount,
          "one delay immediately after each cancelled wait");
}


RDCU_U32 RdcuSvcAtomicAdd(volatile RDCU_U32 *p, RDCU_I32 delta)
{
    Adds++;
    *p += (RDCU_U32)delta;
    return *p;
}

RDCU_U32 RdcuSvcAtomicXchg(volatile RDCU_U32 *p, RDCU_U32 value)
{
    RDCU_U32 old;

    if (WalkActive) {
        CHECK(p == (volatile RDCU_U32 *)&Core.ResumeKeepPending &&
                  *p == 1 && value == 0 &&
                  (DmaPinned || (Core.Ports[0].Device == NULL &&
                                 Core.Ports[1].Device == NULL &&
                                 Core.Ports[2].Device == NULL)),
              "Pending retires only after invalidation or containment");
    }
    Xchgs++;
    old = *p;
    *p = value;
    return old;
}

VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql)
{
    (void)ext;
    *oldIrql = 0;
    if (LockDepth++ != 0)
        LockFaults++;
}

VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql)
{
    (void)ext;
    (void)oldIrql;
    if (LockDepth-- != 1)
        LockFaults++;
}

void *RdcuSvcMemAlloc(RDCU_SIZE bytes)
{
    (void)bytes;
    return NULL;
}

void RdcuSvcMemFree(void *p)
{
    (void)p;
}

VOID HcdTimerUnlock(PVOID host, RDCU_TOKEN token)
{
    (void)host;
    (void)token;
}

void RdcuSvcDeferAt(RDCU_HOST *host, RDCU_U32 ms)
{
    (void)host;
    (void)ms;
}

void RdcuSvcWakeWork(RDCU_HOST *host)
{
    rhost_h(host);
    Wakes++;
}

ULONG HcdEnumSettleClock(VOID)
{
    return Now * 10000UL;
}

RDCU_U32 RdcuSvcDevClientState(RDCU_HOST *host, RDCU_DEV *dev)
{
    rhost_h(host);
    if (WalkActive) {
        CHECK(LockDepth == 0 && SerialHeld == 0 && Core.ResumeKeepPending,
              "walk observes clients unlocked before retiring Pending");
        CHECK(ClientAsks < 3 &&
                  dev == (RDCU_DEV *)(PVOID)&WalkHandles[ClientAsks],
              "observe root clients in ascending port order");
        return ++ClientAsks <= 2 ? RDCU_DEV_CLIENT_STARTED : 0;
    }
    CHECK(dev == (RDCU_DEV *)(PVOID)Dev.Host && dev != RDCU_NULL,
          "the observed device has a live handle");
    ClientAsks++;
    if (LockDepth != 0 || SerialHeld != 0)
        LockFaults++;
    return ClientState;
}

ULONG HcdCfgLinkKeep(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    CHECK(hc == &Core && dev == &Dev && LockDepth == 0 && SerialHeld == 0,
          "link restore called unlocked for the observed device");
    LinkRestores++;
    return 1;
}

VOID XhciLogNote(PXHCI_EXTENSION ext, const char *name, ULONG value)
{
    CHECK(ext == &Core.Hc, "note for the controller");
    (void)name;
    (void)value;
}

VOID XhciLogNoteLocked(PXHCI_EXTENSION ext, const char *name, ULONG value)
{
    CHECK(LockDepth == 1, "locked note holds the controller lock");
    XhciLogNote(ext, name, value);
}

ULONG HcdTolNow(struct _HCD_CONTROLLER *hc)
{
    host_h(hc);
    return Now;
}

/* The contract's serial hold (record 0050's pair 6): the answer the case
 * sets, each hold and unhold counted, the device's handle and the lock
 * looked at. */
RDCU_BOOL RdcuSvcSerialHold(RDCU_HOST *host, RDCU_DEV *dev)
{
    rhost_h(host);
    if (dev != (RDCU_DEV *)(PVOID)Dev.Host)
        SerialWrongDev++;
    if (LockDepth != 0 || SerialHeld != 0)
        LockFaults++;
    SerialHeld = 1;
    SerialHolds++;
    return SerialUniqueAnswer;
}

void RdcuSvcSerialUnhold(RDCU_HOST *host)
{
    rhost_h(host);
    if (SerialHeld != 1)
        LockFaults++;
    SerialHeld = 0;
    SerialUnholds++;
}

ULONG XhciBotFlags(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    (void)hc;
    (void)dev;
    return BotFlags;
}

VOID HcdDevicePdoDormantAll(struct _HCD_CONTROLLER *hc)
{
    host_h(hc);
    Dormants++;
}

/* ---- The settle -------------------------------------------------------- */

static void case_settle_ask(void)
{
    ULONG t1, t2;

    Case = "the settle asked with the wait off";
    reset_fake();
    CHECK(HcdEnumSettleAsk(&Core) == 0 && Wakes == 0, "no generation, no wake");

    Case = "the settle asked";
    reset_fake();
    Core.SettleCapMs = 3000;
    t1 = HcdEnumSettleAsk(&Core);
    t2 = HcdEnumSettleAsk(&Core);
    CHECK(t1 != 0 && t2 == t1 + 1UL, "a new generation each time");
    CHECK(Wakes == 2 && WrongHost == 0, "the thread woken by the host's handle");
    Core.SettleAsked = 0xFFFFFFFFUL;
    CHECK(HcdEnumSettleAsk(&Core) == 1, "never 0 across the wrap");
    CHECK(LockFaults == 0 && LockDepth == 0, "under the controller lock, released");
}

static void case_settle_answers(void)
{
    XHCI_DEADLINE d;
    ULONG why;
    ULONG next;

    Case = "the settle's deadline with the wait off";
    reset_fake();
    CHECK(HcdEnumSettleArm(&Core, &d) == 0, "no deadline is no wait");

    Case = "the settle done";
    reset_fake();
    Core.SettleCapMs = 3000;
    Core.RootHubStarted = 1;
    Core.ThreadRunning = 1;
    CHECK(HcdEnumSettleArm(&Core, &d) == 1, "armed");
    why = 99;
    next = HcdEnumSettleStep(&Core, 5, &d, &why);
    CHECK(next == XHCI_ENUM_SETTLE_STEP_MS && why == 99, "not yet: another look owed");
    Core.SettleDone = 5;
    next = HcdEnumSettleStep(&Core, 5, &d, &why);
    CHECK(next == 0 && why == HCD_SETTLE_DONE, "settled");
    CHECK(HcdEnumSettleStep(&Core, 0, &d, &why) == 0 && why == HCD_SETTLE_DONE,
          "nothing asked is settled");

    Case = "the settle torn down";
    reset_fake();
    Core.SettleCapMs = 3000;
    Core.RootHubStarted = 0;
    Core.ThreadRunning = 1;
    (void)HcdEnumSettleArm(&Core, &d);
    CHECK(HcdEnumSettleStep(&Core, 5, &d, &why) == 0 && why == HCD_SETTLE_TORNDOWN,
          "the root hub not started");
    Core.RootHubStarted = 1;
    Core.EnumDetachRequested = 1;
    CHECK(HcdEnumSettleStep(&Core, 5, &d, &why) == 0 && why == HCD_SETTLE_TORNDOWN,
          "the root hub detaching");
    Core.EnumDetachRequested = 0;
    Core.ThreadRunning = 0;
    CHECK(HcdEnumSettleStep(&Core, 5, &d, &why) == 0 && why == HCD_SETTLE_TORNDOWN,
          "the thread not running");

    Case = "the settle's deadline";
    reset_fake();
    Core.SettleCapMs = 3000;
    Core.RootHubStarted = 1;
    Core.ThreadRunning = 1;
    (void)HcdEnumSettleArm(&Core, &d);
    Now += 2999;
    why = 99;
    CHECK(HcdEnumSettleStep(&Core, 5, &d, &why) == XHCI_ENUM_SETTLE_STEP_MS && why == 99,
          "not one millisecond early");
    Now += 1;
    CHECK(HcdEnumSettleStep(&Core, 5, &d, &why) == 0 && why == HCD_SETTLE_DEADLINE,
          "due at SettleCapMs");
    CHECK(LockFaults == 0 && LockDepth == 0, "each look under the lock, released");
}

/* Context: host test work, no lock held. */
static void case_settle_frozen(void)
{
    XHCI_DEADLINE d;
    ULONG why;
    ULONG i;

    Case = "the settle's clock stops";
    reset_fake();
    Core.SettleCapMs = XHCI_ENUM_SETTLE_STEP_MS * 3UL;
    Core.RootHubStarted = 1;
    Core.ThreadRunning = 1;
    (void)HcdEnumSettleArm(&Core, &d);
    why = 99;
    for (i = 1; i < 395UL; i++) {
        CHECK(HcdEnumSettleStep(&Core, 5, &d, &why) ==
              XHCI_ENUM_SETTLE_STEP_MS, "another settle look before the cap");
    }
    CHECK(HcdEnumSettleStep(&Core, 5, &d, &why) == 0 &&
          why == HCD_SETTLE_DEADLINE, "poll cap uses the deadline result");
    HcdEnumSettleEnd(&Core, 5, HcdEnumSettleClock(), why);
    CHECK(Core.SettleTimeouts == 1 && Core.SettleDone == 5,
          "an unsettled generation retired and counted");
}

static void case_settle_end(void)
{
    Case = "the answer's end, the generation retired";
    reset_fake();
    Core.SettleDone = 3;
    HcdEnumSettleEnd(&Core, 5, 0, HCD_SETTLE_DEADLINE);
    CHECK(Core.SettleDone == 5, "the generation retired");
    CHECK(Core.SettleTimeouts == 1 && Core.SettleAborts == 0 && Core.SettleWaits == 1,
          "a deadline counted apart");
    CHECK(Wakes == 1 && WrongHost == 0, "the thread woken by the host's handle");

    Case = "the answer's end, the generation settled";
    reset_fake();
    Core.SettleDone = 5;
    HcdEnumSettleEnd(&Core, 5, 0, HCD_SETTLE_TORNDOWN);
    CHECK(Core.SettleAborts == 1 && Core.SettleTimeouts == 0, "a teardown counted apart");
    CHECK(Wakes == 0, "nothing retired, no wake");

    Case = "the answer's end with nothing asked";
    reset_fake();
    HcdEnumSettleEnd(&Core, 0, 0, HCD_SETTLE_DONE);
    CHECK(Core.SettleWaits == 0 && Wakes == 0, "nothing");
}

/* ---- The detach --------------------------------------------------------- */

/* Context: host test work, no lock held. */
static void case_detach(void)
{
    ULONG stop;

    Case = "detach before attachment";
    reset_fake();
    HcdEnumDetach(&Core);
    CHECK(Waits == 0 && Wakes == 0, "nothing to tear down");

    for (stop = 0; stop < 2; stop++) {
        Case = stop ? "cancelled wait through stop's device drop" :
                      "cancelled wait through the worker's detach walk";
        reset_fake();
        (void)HcdEnumAttach(&Core);
        Core.ThreadRunning = 1;
        Core.IsolationApplies = 1;
        WaitFinishAt = 3;
        WaitJoin = stop;
        WaitCancelCount = 5;
        HcdEnumDetach(&Core);
        CHECK(Waits == 3 && Sets == 1 && !Core.EnumDetachRequested &&
              !Core.EnumTeardownPending, "acknowledgement survives cancellation");
        CHECK(DelayCalls == 2 && WaitSawBit == 3,
              "both unfinished waits yielded with the leave bit raised");
        CHECK((Core.CmdWaitLeave & HCD_LEAVE_DETACH) == 0 &&
              LockDepth == 0 && LockFaults == 0 && !WaitWrongEvent &&
              !WaitLocked && !WaitBadSlice && !WrongHost,
              "the fence clears the leave bit and waits unlocked on its event");
    }
}

/* Context: host test work, no lock held. */
static void case_detach_frozen(void)
{
    Case = "bounded detach with no event and frozen clock";
    reset_fake();
    (void)HcdEnumAttach(&Core);
    Core.ThreadRunning = 1;
    Core.IsolationApplies = 1;
    Frozen = 1;
    WaitSignalAt = 1;      /* a signal without acknowledgement */
    CHECK(HcdEnumDetachBounded(&Core, 200UL) == RDCU_E_TIMEOUT &&
          Waits == 391 && Core.EnumDetachRequested,
          "the timed-out caller must retain the PDOs");
    CHECK((Core.CmdWaitLeave & HCD_LEAVE_DETACH) != 0,
          "the pending worker keeps the leave mark");
    WaitFinishAt = Waits + 1;
    CHECK(HcdEnumDetachBounded(&Core, 200UL) == RDCU_OK &&
          !Core.EnumDetachRequested && Resets == 2 &&
          (Core.CmdWaitLeave & HCD_LEAVE_DETACH) == 0,
          "the retry acknowledges worker completion");

    Case = "bounded detach with cancelled waits and frozen clock";
    reset_fake();
    (void)HcdEnumAttach(&Core);
    Core.ThreadRunning = 1;
    Core.IsolationApplies = 1;
    Frozen = 1;
    WaitCancelCount = 2000;
    CHECK(HcdEnumDetachBounded(&Core, 100UL) == RDCU_E_TIMEOUT &&
          Waits == 783 && DelayCalls == 782 && Core.EnumDetachRequested,
          "cancelled retries have a separate poll budget");
    Frozen = 0;
}

/* Context: host test work, no lock held. */
static void case_detach_joined(void)
{
    Case = "stop paused after worker join, before device drop";
    reset_fake();
    (void)HcdEnumAttach(&Core);
    Core.ThreadRunning = 1;
    WaitJoinAt = 1;           /* stop joins while the first wait is parked */
    Core.IsolationApplies = 1;
    CHECK(HcdEnumDetachBounded(&Core, 200UL) == RDCU_E_TIMEOUT &&
          !Core.ThreadRunning && Core.EnumDetachRequested &&
          Core.EnumTeardownPending && Sets == 0 && StopDrops == 0,
          "join alone leaves the caller owning PDOs");
    CHECK(HcdEnumDetachBounded(&Core, 200UL) == RDCU_E_TIMEOUT &&
          (Core.CmdWaitLeave & HCD_LEAVE_DETACH) != 0,
          "a retry in the gap also retains PDOs");
    HcdEnumDrop(&Core);
    CHECK(!Core.EnumDetachRequested && !Core.EnumTeardownPending &&
          Sets == 1 && StopDrops == 1,
          "stop clears the request and signals after the drop");
    CHECK(HcdEnumDetachBounded(&Core, 200UL) == RDCU_OK && Waits == 4 &&
          (Core.CmdWaitLeave & HCD_LEAVE_DETACH) == 0,
          "the post-drop retry can release PDOs");
}

/* ---- The resume keep's flags -------------------------------------------- */

static void case_rkeep(void)
{
    static const ULONG expected[] = {
        0, XHCI_RKEEP_F_STARTED, XHCI_RKEEP_F_SUSPENDED,
        XHCI_RKEEP_F_STARTED | XHCI_RKEEP_F_SUSPENDED, XHCI_RKEEP_F_BUSY,
        XHCI_RKEEP_F_STARTED | XHCI_RKEEP_F_BUSY,
        XHCI_RKEEP_F_SUSPENDED | XHCI_RKEEP_F_BUSY,
        XHCI_RKEEP_F_STARTED | XHCI_RKEEP_F_SUSPENDED | XHCI_RKEEP_F_BUSY
    };
    ULONG i;

    Case = "all eight client words";
    reset_fake();
    Dev.Susp.State = XHCI_SUSP_ACTIVE;
    for (i = 0; i < 8; i++) {
        ClientState = i | 0xFFFFFFF8UL;
        CHECK(hcdRkeepFlags(&Core, &Core.Ports[0], &Dev, 1) ==
                  (XHCI_RKEEP_F_ROOT | expected[i]),
              "only named neutral bits translate, alongside core flags");
    }
    CHECK(ClientAsks == 8 && WrongHost == 0 && LockFaults == 0,
          "one unlocked live observation per decision");
    CHECK(SerialHolds == 0 && SerialUnholds == 0, "no serial hold without a serial");

    Case = "independent core suspend sources";
    ClientState = RDCU_DEV_CLIENT_STARTED;
    Dev.Susp.State = XHCI_SUSP_GONE;
    CHECK((hcdRkeepFlags(&Core, &Core.Ports[0], &Dev, 1) & XHCI_RKEEP_F_SUSPENDED) != 0,
          "core suspend state");
    Dev.Susp.State = XHCI_SUSP_ACTIVE;
    Dev.FwArmedAll = 1;
    CHECK((hcdRkeepFlags(&Core, &Core.Ports[0], &Dev, 1) & XHCI_RKEEP_F_SUSPENDED) != 0,
          "core function wake state");
}

static void case_keep_verdicts(void)
{
    static UCHAR storage[] = {
        9, 2, 18, 0, 1, 1, 0, 0x80, 50,
        9, 4, 0, 0, 0, 8, 6, 0x62, 0
    };
    HCD_PORT *port = &Core.Ports[0];

    Case = "resume storage-specific busy veto";
    reset_fake();
    Dev.Susp.State = XHCI_SUSP_ACTIVE;
    ClientState = RDCU_DEV_CLIENT_STARTED | RDCU_DEV_CLIENT_BUSY;
    CHECK(XhciEnumResumeKeep(1, hcdRkeepFlags(&Core, port, &Dev, 1)) == XHCI_RKEEP_KEEP,
          "busy clean non-storage may keep");
    Dev.Config = storage;
    Dev.ConfigLength = sizeof(storage);
    Dev.SerialState = HCD_SERIAL_OK;
    Dev.SerialId[0] = 'A';
    Dev.XportCount = 1;
    Dev.XportTransport = XHCI_XPORT_UAS;
    Core.MarkGen = 1;
    Dev.QuietMark = XhciEnumQuietMark(Core.MarkGen);
    CHECK(XhciEnumResumeKeep(1, hcdRkeepFlags(&Core, port, &Dev, 1)) == XHCI_RKEEP_WHY_BUSY,
          "otherwise eligible UAS refused busy");
    ClientState = RDCU_DEV_CLIENT_STARTED;
    CHECK(XhciEnumResumeKeep(1, hcdRkeepFlags(&Core, port, &Dev, 1)) == XHCI_RKEEP_KEEP,
          "quiet and idle UAS may keep");
    Dev.QuietMark = 0;
    CHECK(XhciEnumResumeKeep(1, hcdRkeepFlags(&Core, port, &Dev, 1)) == XHCI_RKEEP_WHY_NOT_QUIET,
          "idle UAS needs a quiet declaration");
    Dev.XportTransport = XHCI_XPORT_BOT;
    BotFlags = XHCI_RKEEP_F_BOT | XHCI_RKEEP_F_BOT_ON | XHCI_RKEEP_F_BOT_SYNC;
    ClientState |= RDCU_DEV_CLIENT_BUSY;
    CHECK(XhciEnumResumeKeep(1, hcdRkeepFlags(&Core, port, &Dev, 1)) == XHCI_RKEEP_WHY_BUSY,
          "otherwise eligible BOT refused busy");

    Case = "link keep uses the same live snapshot";
    Dev.XportTransport = XHCI_XPORT_UAS;
    BotFlags = 0;
    Dev.Location = 1;
    port->Device = &Dev;
    Core.LinkKeepOn = 1;
    /* A hub port can recover without root-port refund and sampling. */
    port->Hub = &Core.Hubs[0];
    ClientState = RDCU_DEV_CLIENT_BUSY;
    CHECK(hcdLinkKeep(&Core, port) == HCD_LKEEP_NONE, "missing STARTED refuses link keep");
    ClientState = RDCU_DEV_CLIENT_STARTED | RDCU_DEV_CLIENT_SUSPENDED;
    CHECK(hcdLinkKeep(&Core, port) == HCD_LKEEP_NONE, "host wake refuses link keep");
    ClientState = RDCU_DEV_CLIENT_STARTED | RDCU_DEV_CLIENT_BUSY;
    CHECK(hcdLinkKeep(&Core, port) == HCD_LKEEP_KEPT, "busy UAS can link keep without quiet mark");
    CHECK(LinkRestores == 1 && ClientAsks == 8 && LockFaults == 0,
          "one restore and one unlocked observation per decision");
}

/* The serial's uniqueness through the contract's hold and unhold (record
 * 0050's pair 6; record 0061, section 12): one hold balanced at once by its
 * unhold, by the host's handle and the device's, its host part, with no
 * lock of the contract held; the answer read as the interim one was. */
static void case_rkeep_serial(void)
{
    static UCHAR part[16];
    ULONG f;

    Case = "the resume keep's serial, unique";
    reset_fake();
    Dev.Host = (struct _HCD_DEVICE_HOST *)(PVOID)part;
    Dev.Susp.State = XHCI_SUSP_ACTIVE;
    Dev.SerialState = HCD_SERIAL_OK;
    Dev.SerialId[0] = 'A';
    SerialUniqueAnswer = RDCU_TRUE;
    f = hcdRkeepFlags(&Core, &Core.Ports[0], &Dev, 1);
    CHECK(SerialHolds == 1 && SerialUnholds == 1 && SerialHeld == 0,
          "one hold, balanced by its unhold");
    CHECK(WrongHost == 0 && SerialWrongDev == 0,
          "the host's handle and the device's host part");
    CHECK(LockFaults == 0, "no lock of the contract held across the hold");
    CHECK((f & XHCI_RKEEP_F_SERIAL) != 0, "a unique serial counts");

    Case = "the resume keep's serial, a twin present";
    reset_fake();
    Dev.Host = (struct _HCD_DEVICE_HOST *)(PVOID)part;
    Dev.Susp.State = XHCI_SUSP_ACTIVE;
    Dev.SerialState = HCD_SERIAL_OK;
    Dev.SerialId[0] = 'A';
    SerialUniqueAnswer = RDCU_FALSE;
    f = hcdRkeepFlags(&Core, &Core.Ports[0], &Dev, 1);
    CHECK(SerialHolds == 1 && SerialUnholds == 1 && SerialHeld == 0,
          "one hold, balanced by its unhold");
    CHECK((f & XHCI_RKEEP_F_SERIAL) == 0, "a twin's serial does not count");
}

/* ---- The presence word -------------------------------------------------- */

static void case_presence(void)
{
    PHCD_PORT p;
    int on;

    for (on = 0; on <= 1; on++) {
        Case = on ? "hcdCycleOwns, presented" : "hcdCycleOwns, not presented";
        reset_fake();
        p = &Core.Ports[0];
        p->Device = &Dev;
        Dev.Host = NULL;
        Dev.Presented = (ULONG)on;
        Dev.PdoGroup = 7;
        CHECK(hcdCycleOwns(p, 7) == (ULONG)on, "the group owned only when presented");
        CHECK(hcdCycleOwns(p, 8) == 0, "another group never");

        Case = on ? "hcdRunAbandoned, presented" : "hcdRunAbandoned, not presented";
        Dev.CycleAbandon = 1;
        CHECK(hcdRunAbandoned(p) == (ULONG)!on, "abandoned only before a PDO");
        Dev.CycleAbandon = 0;
        CHECK(hcdRunAbandoned(p) == 0, "not abandoned");
    }
}

/* ---- The refused port notes (design record 0072, section 8) ------------- */

/* A look and a reset's burst refused by a port's spent budget counted once
   each in the counter block's word 366; a reset met with its burst already
   open counted not at all; neither calls a note (the budget's NO path). */
static void case_notes_refused(void)
{
    PHCD_PORT p;
    unsigned long stray;

    Case = "the refused port notes counted";
    reset_fake();
    p = &Core.Ports[0];
    p->PortId = 1;
    p->Notes.Used = XHCI_ENUM_NOTE_BUDGET + 1;
    stray = RestStrayCalls;
    hcdNoteLook(&Core, p, 0);
    CHECK(Core.Counters.PortNotesSuppressed == 1 && p->Notes.Suppressed == 1, "a look refused: one");
    hcdNoteReset(&Core, p, 1, 0, 0, 0);
    CHECK(Core.Counters.PortNotesSuppressed == 2 && p->Notes.Suppressed == 2, "a reset's burst refused: two");
    /* a burst already open, refused (Open 2): XhciEnumNoteBegin charges nothing */
    p->Notes.Open = 2;
    hcdNoteReset(&Core, p, 1, 0, 0, 0);
    CHECK(Core.Counters.PortNotesSuppressed == 2, "a reset inside an open burst: not counted again");
    CHECK(RestStrayCalls == stray, "no note made");
    p->Notes.Open = 0;
}

/* ---- The atomics -------------------------------------------------------- */

static void case_atomics(void)
{
    Case = "a send-back refused";
    reset_fake();
    CHECK(HcdHoldRequestUsb2(&Core, NULL, 1) == FALSE, "no device: refused");
    CHECK(Core.Counters.HoldRequestsRefused == 1 && Adds == 1, "counted by the atomic add");

    Case = "the drop";
    reset_fake();
    Core.ResumeKeepPending = 1;
    Core.ResumeKeepReady = 1;
    HcdEnumDrop(&Core);
    CHECK(Core.ResumeKeepPending == 0 && Xchgs == 1, "the keep settled by the exchange");
    CHECK(Core.ResumeKeepReady == 0 && Dormants == 0, "no dormant keeping asked");

    Case = "the drop after PnP stopped the PDOs";
    reset_fake();
    Core.StopPreserve = 1;
    HcdEnumDrop(&Core);
    CHECK(Dormants == 1 && WrongHost == 0, "the dormant keeping asked by the host's handle");
}

VOID HcdCfgResumeQuiet(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    CHECK(WalkActive && hc == &Core && QuietCount < 2 &&
              dev == &WalkDevs[QuietCount], "quiet kept devices in port order");
    CHECK(dev->SlotId == 0 && Core.SlotDevice[QuietCount + 1] == NULL &&
              LockDepth == 0 && Core.ResumeKeepPending,
          "old slot unlinked before quiet, with Pending still set");
    QuietCount++;
}

ULONG HcdIoDeviceDrain(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    CHECK(hc == &Core && LockDepth == 0, "drain unlocked");
    if (dev == &WalkDevs[2]) {
        DrainMask |= 1;
    }
    if (dev == &WalkDevs[3]) {
        DrainMask |= 2;
    }
    return 1;
}

VOID HcdCfgResumeSettle(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    CHECK(WalkActive && hc == &Core && LockDepth == 0 &&
              QuietCount == 2 && DrainMask == 3,
          "settle only after quiet and drains across all old devices");
    CHECK(SettleCount < 2 && dev == &WalkDevs[SettleCount],
          "settle kept devices in port order");
    SettleCount++;
}

ULONG XhciPoolClaim(PXHCI_RING_POOL pool, ULONG ref, ULONG index)
{
    CHECK(pool == &Core.Hc.RingPool && LockDepth == 1 && SettleCount == 2,
          "claim after settling, with the controller lock");
    CHECK(ref == HCD_RKEEP_REF_BASE + (ClaimCount > 0 ? 1 : 0) &&
              index == ClaimCount + 1,
          "reserve each port's rings under a distinct reference");
    ClaimCount++;
    return index == 3 ? XHCI_POOL_BAD_PARAM : XHCI_POOL_OK;
}

ULONG XhciPoolReleaseDevice(PXHCI_RING_POOL pool, ULONG ref)
{
    CHECK(pool == &Core.Hc.RingPool && LockDepth == 1 && ClaimCount == 3,
          "release failed claims under the controller lock");
    RefReleased |= 1UL << (ref - HCD_RKEEP_REF_BASE);
    return 1;
}

/* Context for these observation fakes: serialized work, controller lock released. */
ULONG XhciReadPortsc(PXHCI_EXTENSION ext, ULONG port)
{
    if (TicketTest) {
        CHECK(ext == &Core.Hc && port == 1 && !LockDepth,
              "inspect the scripted disconnected root port");
        if (!PortReads)
            RootStateOnRead = Core.Ports[0].Enum.State;
        PortReads++;
        return 0;
    }
    CHECK(ext == &Core.Hc && LockDepth == 0 && ClaimCount == 3 &&
              port == 1 && Core.ResumeKeepPending && Core.Ports[2].Device == NULL,
          "first restore observes only after all claims and departures");
    PortReads++;
    return 0;
}

ULONG HcdDevicePdoGone(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev)
{
    host_h(hc);
    if (TicketTest) {
        CHECK(!LockDepth && (dev == &Departed || dev == &HubDevice),
              "report withdrawal of the old device unlocked");
        return dev == &Departed && Core.Hubs[0].Draining ? 20 : 19;
    }
    return dev == &WalkDevs[0] ? 19 : 0;
}

ULONG HcdDevicePdoExists(struct _HCD_CONTROLLER *hc, ULONG ticket)
{
    host_h(hc);
    CHECK(!LockDepth, "withdrawal queried with the controller lock released");
    if (TicketTest && ticket == 20) {
        ChildQueries++;
        return ChildWaiting;
    }
    TicketQueries++;
    CHECK(ticket == 19, "the withdrawal ticket names the departed group");
    return TicketWaiting || TicketQueries <= ImmediatePendingThrough;
}

ULONG HcdCtlProveDmaStopped(PXHCI_EXTENSION ext)
{
    CHECK(ext == &Core.Hc && LockDepth == 0 && Core.ResumeKeepPending,
          "prove DMA stop unlocked before work can drain");
    DmaProofs++;
    return 0;
}

VOID HcdSvcDmaNotStopped(PXHCI_EXTENSION ext)
{
    CHECK(ext == &Core.Hc && DmaProofs == 1 && LockDepth == 0 &&
              Core.ResumeKeepPending, "failed DMA proof pins before Pending clears");
    DmaPinned++;
}

static void case_walk_order(void)
{
    static UCHAR scratch[64];
    unsigned i;

    Case = "invalidated resume, ordered cleanup and partial ring claim";
    reset_fake();
    memset(WalkDevs, 0, sizeof(WalkDevs));
    memset(WalkPipes, 0, sizeof(WalkPipes));
    for (i = 0; i < 4; i++) {
        WalkDevs[i].Host = (struct _HCD_DEVICE_HOST *)(PVOID)&WalkHandles[i];
        WalkDevs[i].Susp.State = XHCI_SUSP_ACTIVE;
        WalkDevs[i].SlotId = i + 1;
        Core.SlotDevice[i + 1] = &WalkDevs[i];
        if (i < 3) {
            Core.Ports[i].PortId = i + 1;
            Core.Ports[i].Enum.State = XHCI_ENUM_PRESENT;
            Core.Ports[i].Enum.PdoExists = i == 0;
            Core.Ports[i].Device = &WalkDevs[i];
        }
    }
    for (i = 0; i < 3; i++) {
        WalkPipes[i].PoolIndex = i + 1;
        WalkDevs[i > 0 ? 1 : 0].Pipes[i + 2] = &WalkPipes[i];
    }
    Core.ScratchVa = scratch;
    Core.ResumeKeepOn = Core.ResumeKeepReady = Core.ResumeKeepPending = 1;
    Core.SlotsInvalidated = 1;
    Core.ResumePhase = XHCI_RETRY_RESUME_PENDING;
    WalkActive = TicketWaiting = 1;
    HcdEnumService(&Core, 1);

    CHECK(ClientAsks == 3 && QuietCount == 2 && SettleCount == 2,
          "two started devices were kept initially and a third departed");
    CHECK(ClaimCount == 3 && RefReleased == 3,
          "release full and partial reservations for both failed restores");
    CHECK(PortReads == 101 && Now == 2000, "absent link timed out at 1000 ms");
    CHECK(Core.ResumeKeepFailed == 2 && Core.ResumeKeepRefused == 1 &&
              Core.ResumeKeepReady == 0 && Core.ResumeKeepPending == 0 &&
              Core.ResumePhase == XHCI_RETRY_RESUME_RUNNING && Xchgs == 1,
          "walk failure accounting and completed Pending");
    CHECK(Core.Ports[0].Enum.State == XHCI_ENUM_GONE &&
              Core.Ports[0].AwaitSerial == 19 && !hcdSettleGone(&Core, &Core.Ports[0]),
          "departure waits for presentation withdrawal");
    TicketWaiting = 0;
    CHECK(hcdSettleGone(&Core, &Core.Ports[0]) &&
              Core.Ports[0].Enum.State != XHCI_ENUM_GONE,
          "port can inspect for arrivals once withdrawal is observed");
    CHECK(LockDepth == 0 && LockFaults == 0 && WrongHost == 0,
          "balanced work locks across the walk");
    WalkActive = 0;
}

/* Context: work, controller lock held. */
VOID HcdIoPipeUnpauseLocked(PHCD_PIPE pipe)
{
    CHECK(LockDepth == 1 && pipe->Paused, "release the CSC pause under lock");
    pipe->Paused--;
}

/* Context: powered work, no locks held. */
static void case_recovery_before_csc(void)
{
    PHCD_PORT port;
    PHCD_USB_DEVICE dev;

    Case = "recovery invalidates slots before the local restore pass";
    reset_fake();
    memset(WalkDevs, 0, sizeof(WalkDevs));
    memset(WalkPipes, 0, sizeof(WalkPipes));
    port = &Core.Ports[0];
    dev = &WalkDevs[0];
    port->PortId = 1;
    port->Enum.State = XHCI_ENUM_PRESENT;
    port->Device = port->ResumeDevice = dev;
    port->ResumeCsc = 1;
    dev->Host = (struct _HCD_DEVICE_HOST *)(PVOID)&WalkHandles[0];
    dev->SlotId = 1;
    dev->ResumePortFence = dev->Ep0Pipe.Paused = 1;
    dev->Pipes[2] = &WalkPipes[0];
    WalkPipes[0].Paused = 2; /* One pause belongs to another owner. */
    Core.SlotDevice[1] = dev;
    Core.ResumeKeepOn = Core.ResumePortReady = Core.ResumeKeepPending = 1;
    Core.ResumePhase = XHCI_RETRY_RESUME_PENDING;
    Core.SlotsInvalidated = 1; /* Recovery HCRST leaves ResumeKeepReady clear. */
    HcdEnumService(&Core, 1);
    CHECK(!port->ResumeDevice && !dev->ResumePortFence &&
              !dev->Ep0Pipe.Paused && WalkPipes[0].Paused == 1,
          "invalidation clears the local fence and only its pause");
    CHECK(!port->Device && !Core.SlotDevice[1] && !Core.ResumeKept &&
              !ClientAsks && !Core.ResumePortReady && !Core.ResumeKeepPending &&
              Core.ResumePhase == XHCI_RETRY_RESUME_RUNNING,
          "recovery drops the device without replay and settles D0");
}

static void case_unproven_walk(void)
{
    Case = "unproven DMA containment precedes walk";
    reset_fake();
    Core.SlotsInvalidated = Core.SlotsUnproven = 1;
    Core.ResumeKeepOn = Core.ResumeKeepReady = Core.ResumeKeepPending = 1;
    WalkActive = 1;
    HcdEnumService(&Core, 1);
    CHECK(DmaProofs == 1 && DmaPinned == 1 && ClientAsks == 0,
          "unproven DMA refuses the client walk and pins");
    CHECK(Core.Hc.ControllerFailed && Core.ResumeKeepPending == 0 && Xchgs == 1,
          "containment completes before retiring Pending");
    WalkActive = 0;
}

ULONG XhciCommandTimeoutMs(PXHCI_EXTENSION ext)
{
    (void)ext;
    return 5000;
}

ULONG XhciCommandAgeMs(PXHCI_EXTENSION ext)
{
    (void)ext;
    return 32000;
}

/* Context: work; controller lock held. This suite drives the waiter. */
ULONG XhciCommandRecoveryOpenLocked(PXHCI_EXTENSION ext)
{
    return !ext->ControllerFailed && !ext->CommandHalted;
}

ULONG XhciCommandKeyMatchesLocked(PXHCI_EXTENSION ext,
                                  const XHCI_COMMAND_KEY *key)
{
    return ext->StartEpoch == key->Epoch &&
           ext->CommandGeneration == key->Generation &&
           ext->CommandKey.PA == key->PA;
}

ULONG xhciCommandAbortRungLocked(PXHCI_EXTENSION ext,
                                const XHCI_COMMAND_KEY *key, ULONG origin)
{
    CHECK(LockDepth == 1 && XhciCommandKeyMatchesLocked(ext, key),
          "fallback abort is keyed under lock");
    if (ext->CommandState != XHCI_CMD_STATE_PENDING) {
        return 0;
    }
    ext->CommandState = XHCI_CMD_STATE_ABORTING;
    ext->CommandAbortOrigin = origin;
    ext->CommandAbortAt = Now;
    return 1;
}

ULONG XhciCommandSubmit(PXHCI_EXTENSION ext, const XHCI_TRB *trb,
                        PULONG pa, ULONG mode)
{
    (void)mode;
    CHECK(CmdTest, "command submitted only by the command scenarios");
    CmdSubmission++;
    ext->CommandGeneration++;
    ext->CommandState = XHCI_CMD_STATE_PENDING;
    ext->CommandTrbPA = *pa = CMD_TEST_PA;
    ext->CommandKey.Epoch = ext->StartEpoch;
    ext->CommandKey.Generation = ext->CommandGeneration;
    ext->CommandKey.PA = *pa;
    ext->CommandControl = trb->Control;
    return XHCI_CMD_OK;
}

VOID HcdSvcRequestResetWhy(PXHCI_EXTENSION ext, ULONG reason, ULONG slot,
                           ULONG port, ULONG extra)
{
    (void)ext;
    (void)slot;
    (void)port;
    (void)extra;
    CmdLastReset = reason;
    CmdResetAt = Now;
}

VOID HcdSvcWhyPlaceLocked(PXHCI_EXTENSION ext, ULONG slot, XHCI_RESET_REC *place)
{
    CHECK(ext == &Core.Hc && LockDepth == 1, "claim captures its place under lock");
    memset(place, 0, sizeof(*place));
    place->Slot = slot;
}

ULONG HcdSvcRequestCommandReset(PXHCI_EXTENSION ext,
                                 const XHCI_COMMAND_RESET *claim)
{
    CHECK(ext == &Core.Hc && LockDepth == 0, "claim crosses an unlocked handoff");
    CmdClaims++;
    if (CmdOwnAtHandoff) {
        Core.CmdDonePA = claim->Key.PA;
        Core.CmdDoneCode = XHCI_CC_SUCCESS;
        Core.CmdDoneControl = 0x1234;
        return 0;
    }
    if (CmdRefuse && CmdClaims <= 2) {
        return 0;
    }
    HcdSvcRequestResetWhy(ext, claim->Reason, claim->Place.Slot, 0, claim->Extra);
    return 1;
}

VOID HcdSvcRequestSettledCommandReset(PXHCI_EXTENSION ext, ULONG reason,
                                      ULONG extra, const XHCI_RESET_REC *place)
{
    HcdSvcRequestResetWhy(ext, reason, place->Slot, place->RootPort, extra);
}

ULONG HcdDrainPending(struct _HCD_CONTROLLER *hc)
{
    (void)hc;
    return 0;
}

RDCU_TOKEN HcdTimerLock(PVOID host)
{
    (void)host;
    return 0;
}

static void setup_command_window(ULONG isolated, ULONG wakes, ULONG start,
                                 ULONG rung)
{

    reset_fake();
    Case = "command abort window";
    CmdTest = 1;
    CmdWakeRounds = wakes;
    Now = start;
    Core.IsolationApplies = isolated;
    Core.CmdHeldEpoch = 0;      /* each window reuses the command's key */
    Core.Hc.Signature = XHCI_EXTENSION_SIGNATURE;
    Core.Hc.TrailingSignature = XHCI_EXTENSION_TRAILING;
    Core.Hc.StartEpoch = 1;
    Core.Hc.HcInfoStatus = XHCI_HC_OK;
    Core.Hc.Flags = XHCI_EXT_FLAG_STARTED | XHCI_EXT_FLAG_RUNNING |
                    XHCI_EXT_FLAG_INITIALIZED;
    if (rung != 0) {
        Core.CmdRung.Valid = 1;
        Core.CmdRung.Epoch = 1;
        Core.CmdRung.Generation = 1;
        Core.CmdRung.Phase = XHCI_CMD_PHASE_COMMAND;
        Core.CmdRung.Deadline = start + rung;
    }
}

static ULONG run_command(ULONG type, PULONG control)
{
    XHCI_TRB trb;

    memset(&trb, 0, sizeof(trb));
    trb.Control = XHCI_TRB_TYPE(type);
    return hcdCommand(&Core, &trb, control);
}

static void run_command_window(ULONG isolated, ULONG wakes, ULONG start,
                               ULONG rung, ULONG elapsed)
{
    ULONG control;
    ULONG verdict;

    setup_command_window(isolated, wakes, start, rung);
    verdict = run_command(XHCI_TRB_TYPE_STOP_EP, &control);
    CHECK(CmdSubmission == 1 && verdict == 0, "one unanswered command");
    CHECK(Core.Hc.CommandState == XHCI_CMD_STATE_ABORTING,
          "fallback abort precedes the reset");
    CHECK(CmdLastReset == XHCI_WHY_CMD_NO_VERDICT,
          "unanswered abort requests no-verdict recovery");
    CHECK(CmdResetAt - start == elapsed, "one fixed abort window after give-up");
}

static void case_command_verdicts(void)
{
    ULONG control;
    ULONG verdict;

    setup_command_window(1, 0, 1000, 0);
    CmdEventAt = 22000;
    CmdEventKind = CMD_EVENT_CLEAN;
    verdict = run_command(XHCI_TRB_TYPE_ADDRESS_DEVICE, &control);
    CHECK(verdict == XHCI_CC_COMMAND_ABORTED && CmdLastReset == 0,
          "clean fallback abort returns the command verdict without recovery");

    setup_command_window(1, 0, 1000, 0);
    CmdEventAt = 22000;
    CmdEventKind = CMD_EVENT_CLEAN;
    verdict = run_command(XHCI_TRB_TYPE_STOP_EP, &control);
    CHECK(verdict == XHCI_CC_COMMAND_ABORTED && CmdLastReset == XHCI_WHY_CMD_KEPT,
          "the same clean abort keeps Stop Endpoint recovery");

    /* A streams open on a controller that is not listed (record 0123). */
    setup_command_window(0, 0, 1000, 0);
    Core.StreamsOpenAlone = 1;
    CmdEventAt = 22000;
    CmdEventKind = CMD_EVENT_CLEAN;
    verdict = run_command(XHCI_TRB_TYPE_CONFIGURE_EP, &control);
    CHECK(verdict == XHCI_CC_COMMAND_ABORTED && CmdLastReset == 0,
          "a streams open's aborted Configure Endpoint resets nothing");

    setup_command_window(0, 0, 1000, 0);
    CmdEventAt = 22000;
    CmdEventKind = CMD_EVENT_CLEAN;
    verdict = run_command(XHCI_TRB_TYPE_CONFIGURE_EP, &control);
    CHECK(verdict == 0 && CmdLastReset == XHCI_WHY_CMD_NO_VERDICT,
          "outside a streams open an unanswered command resets the controller");

    /* The aborted open marks its device, by the command's slot: what the
       teardown stops before Disable Slot (case_retained_after_open). */
    {
        static HCD_USB_DEVICE marked;
        XHCI_TRB trb;

        setup_command_window(0, 0, 1000, 0);
        Core.StreamsOpenAlone = 1;
        memset(&marked, 0, sizeof(marked));
        Core.SlotDevice[1] = &marked;
        CmdEventAt = 22000;
        CmdEventKind = CMD_EVENT_CLEAN;
        memset(&trb, 0, sizeof(trb));
        trb.Control = XHCI_TRB_TYPE(XHCI_TRB_TYPE_CONFIGURE_EP) | (1UL << 24);
        verdict = hcdCommand(&Core, &trb, &control);
        CHECK(verdict == XHCI_CC_COMMAND_ABORTED &&
                  marked.AbortVerdict == XHCI_TRB_TYPE_CONFIGURE_EP,
              "the aborted open marks its device");
        Core.SlotDevice[1] = NULL;
    }

    setup_command_window(1, 0, 1000, 0);
    CmdEventAt = 22000;
    CmdEventKind = CMD_EVENT_ROUTE;
    verdict = run_command(XHCI_TRB_TYPE_STOP_EP, &control);
    CHECK(verdict == HCD_CMD_LEFT && CmdLastReset == 0,
          "route leave still wins inside the abort window");

    setup_command_window(0, 0, 1000, 0);
    CmdEventAt = 200;
    CmdEventKind = CMD_EVENT_LOSS;
    verdict = run_command(XHCI_TRB_TYPE_ENABLE_SLOT, &control);
    CHECK(verdict == 0 && CmdLastReset == XHCI_WHY_CMD_NO_VERDICT &&
          CmdResetAt - 1000 == 200 && Core.Hc.CommandState == XHCI_CMD_STATE_PENDING,
          "genuine loss asks for recovery immediately without another abort");

    setup_command_window(0, 0, 1000, 0);
    CmdEventAt = 200;
    CmdEventKind = CMD_EVENT_MOVED;
    verdict = run_command(XHCI_TRB_TYPE_ENABLE_SLOT, &control);
    CHECK(verdict == 0 && CmdLastReset == 0,
          "the invalidation's loss cannot request recovery in a moved lifetime");

    setup_command_window(0, 3, 1000, 0);
    CmdEventAt = 40;
    CmdEventKind = CMD_EVENT_OWN;
    verdict = run_command(XHCI_TRB_TYPE_ENABLE_SLOT, &control);
    CHECK(verdict == XHCI_CC_SUCCESS && control == 0x1234 && CmdLastReset == 0,
          "own completion published on the final wake wins");
}

/* Context: host test work. What a teardown stops before Disable Slot where
 * the controller is not listed (record 0123). */
static void case_retained_after_open(void)
{
    static HCD_USB_DEVICE dev;
    static HCD_STREAMS st;

    Case = "a retired stream block after an aborted open";
    reset_fake();
    memset(&dev, 0, sizeof(dev));
    memset(&st, 0, sizeof(st));
    st.Dci = 3;
    dev.StreamsRetired = &st;
    Core.IsolationApplies = 0;
    CHECK(hcdDeviceRetainedDcis(&Core, &dev) == 0,
          "an unmarked device of an unlisted controller is torn down as before");
    dev.AbortVerdict = XHCI_TRB_TYPE_CONFIGURE_EP;
    CHECK(hcdDeviceRetainedDcis(&Core, &dev) == (1UL << 3),
          "the aborted open's endpoint is named for the stop before Disable Slot");
}

static void case_command_reset_refused(void)
{
    ULONG isolated;
    ULONG control;

    for (isolated = 0; isolated < 2; isolated++) {
        setup_command_window(isolated, 0, 1000, 0);
        CmdRefuse = 1;
        CHECK(run_command(XHCI_TRB_TYPE_STOP_EP, &control) == 0 &&
              CmdClaims == 1 && CmdLastReset == 0,
              "a refused claim cannot repeat without progress");
    }

    setup_command_window(1, 0, 1000, 0);
    CmdEventAt = 22000;
    CmdEventKind = CMD_EVENT_CLEAN;
    CmdOwnAtHandoff = 1;
    CHECK(run_command(XHCI_TRB_TYPE_STOP_EP, &control) == XHCI_CC_SUCCESS &&
          control == 0x1234 && CmdClaims == 1 && CmdLastReset == 0 &&
          Core.EnumCommandsAborted == 0,
          "a refused kept reset returns the intervening own completion");
}

static void case_command_join_and_late(void)
{
    ULONG control;

    setup_command_window(1, 0, 1000, 0);
    CmdEventAt = 10000;
    CmdEventKind = CMD_EVENT_WATCHDOG;
    CHECK(run_command(XHCI_TRB_TYPE_STOP_EP, &control) == 0 &&
          CmdResetAt - 1000 == 25000 + XHCI_COMMAND_HELD_MS &&
          Core.Hc.CommandAbortOrigin == XHCI_ABORT_WATCHDOG &&
          Core.Hc.CommandWaitWindow,
          "isolated waiter joins the watchdog's original deadline");

    setup_command_window(0, 0, 1000, 5000);
    CmdEventAt = 5000;
    CmdEventKind = CMD_EVENT_WATCHDOG;
    CHECK(run_command(XHCI_TRB_TYPE_STOP_EP, &control) == 0 &&
          CmdResetAt - 1000 == 20000 + XHCI_COMMAND_HELD_MS &&
          Core.Hc.CommandAbortOrigin == XHCI_ABORT_WATCHDOG,
          "the watchdog gets the first abort at the ordinary deadline");

    setup_command_window(1, 0, 1000, 0);
    CmdLateAt = 21000;
    CmdLateMs = 14000;
    CHECK(run_command(XHCI_TRB_TYPE_STOP_EP, &control) == 0 &&
          Core.Hc.CommandAbortAt == 36000 + XHCI_COMMAND_HELD_MS &&
          CmdResetAt == 51000 + XHCI_COMMAND_HELD_MS,
          "late dispatch still receives the full abort window");
}

/* Context for the Gone-ticket fakes below: serialized enumeration or
 * teardown work with the controller lock released, except where stated. */
/* hcdSettleCheck calls this before acquiring the controller lock and
 * again with the lock held. */
ULONG XhciPortIsManaged(const XHCI_PORT_MAP *map, ULONG port)
{
    if (!TicketTest) {
        RestStrayCalls++;
        RestStrayLast = "XhciPortIsManaged";
        return 0;
    }
    return map == &Core.Hc.PortMap && port == 1;
}

ULONG XhciPortIsUsb3(const XHCI_PORT_MAP *map, ULONG port)
{
    (void)map;
    (void)port;
    if (!TicketTest) {
        RestStrayCalls++;
        RestStrayLast = "XhciPortIsUsb3";
    }
    return 0;
}

ULONG XhciLinkPortFeed(PXHCI_LINK_PORT link, ULONG usb3, ULONG portsc,
                       ULONG state, PXHCI_LINK_ACTION action)
{
    (void)link;
    (void)usb3;
    (void)portsc;
    (void)state;
    memset(action, 0, sizeof(*action));
    if (!TicketTest) {
        RestStrayCalls++;
        RestStrayLast = "XhciLinkPortFeed";
    }
    return 0;
}

VOID HcdHubCollect(PXHCI_CORE hc, PHCD_HUB hub)
{
    CHECK(TicketTest && hc == &Core && !hub->Draining && !LockDepth,
          "collect only from a live hub");
}

VOID HcdHubRearm(PXHCI_CORE hc, PHCD_HUB hub)
{
    CHECK(TicketTest && hc == &Core && !hub->Draining && !LockDepth,
          "rearm only a live hub");
}

ULONG HcdHubPortLook(PXHCI_CORE hc, PHCD_HUB hub, ULONG n, ULONG state,
                      PXHCI_HUB_PORT_DECISION decision)
{
    CHECK(TicketTest && hc == &Core && !hub->Draining && !LockDepth,
          "inspect only a live downstream port");
    memset(decision, 0, sizeof(*decision));
    HubLooks |= 1UL << n;
    if (HcdHubPort(hc, hub, n) == ArrivalPort) {
        decision->Connect = HubConnected && (HubCsc || state == XHCI_ENUM_EMPTY);
        HubCsc = 0;
    }
    return 1;
}

ULONG HcdHubPortDebounce(PXHCI_CORE hc, PHCD_HUB hub, ULONG n)
{
    CHECK(HcdHubPort(hc, hub, n) == ArrivalPort && !LockDepth,
          "debounce the downstream arrival unlocked");
    return HubConnected;
}

ULONG HcdHubPortReset(PXHCI_CORE hc, PHCD_HUB hub, ULONG n, PULONG speedClass)
{
    CHECK(HcdHubPort(hc, hub, n) == ArrivalPort && !LockDepth,
          "reset the downstream arrival unlocked");
    HubResets++;
    *speedClass = XHCI_SPEED_HIGH;
    return 1;
}

ULONG XhciHubEnumSpeed(ULONG speedClass)
{
    CHECK(speedClass == XHCI_SPEED_HIGH, "hub reset reports high speed");
    return XHCI_ENUM_SPEED_HIGH;
}

/* Context: enumeration work with the controller lock held. */
VOID HcdPollPromoteLocked(PXHCI_CORE hc, ULONG needMs)
{
    CHECK(hc == &Core && needMs == 0 && LockDepth == 1, "promote for reset");
}

LONG HcdDevicePdoCreate(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev)
{
    host_h(hc);
    CHECK(dev == &Arrival && !LockDepth, "present the fresh hub device unlocked");
    dev->Presented = 1;
    HubPresents++;
    return 0;
}

ULONG XhciHubReleaseOrder(const ULONG *parent, ULONG count, ULONG top, PULONG order)
{
    CHECK(TicketTest && count == HCD_MAX_HUBS && top == 0 &&
          parent[top] == XHCI_HUB_NO_PARENT && parent[1] == XHCI_HUB_DETACHED,
          "the departing hub is the only hub in the subtree");
    order[0] = top;
    return 1;
}

VOID HcdHubForget(PXHCI_CORE hc, PHCD_HUB hub)
{
    CHECK(TicketTest && hc == &Core && hub->Draining && !LockDepth,
          "detach the draining hub's topology");
    if (hub->Device != NULL)
        hub->Device->Hub = NULL;
    hub->Device = NULL;
}

/* Context: teardown work with the controller lock held. */
VOID XhciSuspDeviceGone(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    if (!TicketTest) {
        RestStrayCalls++;
        RestStrayLast = "XhciSuspDeviceGone";
        return;
    }
    CHECK(hc == &Core && (dev == &Departed || dev == &HubDevice) && LockDepth == 1,
          "freeze the departed fixture device under lock");
}

ULONG HcdIoDeviceGone(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev)
{
    if (!TicketTest) {
        RestStrayCalls++;
        RestStrayLast = "HcdIoDeviceGone";
        return 0;
    }
    host_h(hc);
    CHECK(!LockDepth && (dev == &Departed || dev == &HubDevice),
          "retire the departed device's I/O unlocked");
    return 1;
}

VOID HcdCfgDeviceGone(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    CHECK(TicketTest && hc == &Core && (dev == &Departed || dev == &HubDevice),
          "retire the departed device's configurations");
}

VOID HcdStagePipeClose(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    CHECK(TicketTest && hc == &Core &&
          (pipe == &Departed.Ep0Pipe || pipe == &HubDevice.Ep0Pipe),
          "close the departed device's EP0 staging");
}

/* Caller-side checks only: verify settlement of the served ports before
 * free. test_xhci_hubctl exercises the real free and slot reuse. */
VOID HcdHubFree(PXHCI_CORE hc, PHCD_HUB hub)
{
    ULONG n;

    CHECK(hc == &Core && hub->Used && !hub->Changed && !LockDepth,
          "free the hub without marking draining ports");
    for (n = 1; n <= hub->Ports; n++) {
        CHECK(!HcdHubPort(hc, hub, n)->AwaitSerial &&
              !HcdHubPort(hc, hub, n)->AwaitHub,
              "settlement or detach clears the downstream waits before free");
    }
    hub->Used = 0;
    HubFrees++;
}

/* Begin at the state left by teardown after the old device record is gone. */
static void wait_on_ticket(PHCD_PORT port, ULONG ticket)
{
    port->Enum.State = XHCI_ENUM_GONE;
    port->Enum.PdoExists = 1;
    port->AwaitSerial = ticket;
}

static void setup_ticket_work(void)
{
    static UCHAR scratch[64];

    reset_fake();
    memset(&HubDevice, 0, sizeof(HubDevice));
    memset(&Departed, 0, sizeof(Departed));
    memset(&Arrival, 0, sizeof(Arrival));
    Core.GoneTicketPoll = Core.RootHubStarted = 1;
    Core.Hc.Flags = XHCI_EXT_FLAG_STARTED;
    Core.Hc.PortMap.PortCount = 1;
    Core.ScratchVa = scratch;
    Core.Ports[0].PortId = 1;
    TicketTest = TicketWaiting = 1;
    PortReads = 0;
}

static PHCD_HUB ticket_hub(ULONG draining)
{
    PHCD_HUB hub;
    PHCD_PORT port;
    ULONG n;

    hub = &Core.Hubs[0];
    hub->Used = 1;
    hub->Draining = draining;
    hub->Ports = 2;
    hub->Device = draining ? NULL : &HubDevice;
    for (n = 1; n <= hub->Ports; n++) {
        port = HcdHubPort(&Core, hub, n);
        port->PortId = XHCI_MAX_ROOT_PORTS + n;
        port->Hub = hub;
        port->Number = n;
    }
    return hub;
}

static void presented_port(PHCD_PORT port, PHCD_USB_DEVICE device)
{
    port->Device = device;
    port->Enum.State = XHCI_ENUM_PRESENT;
    port->Enum.PdoExists = 1;
    device->Presented = 1;
}

static void case_hub_ticket(unsigned connect_pass)
{
    PHCD_HUB hub;
    ULONG before;

    Case = connect_pass == 0 ? "0114: hub connect after completion" :
           connect_pass == 1 ? "0114: hub change consumed while Gone" :
                               "0114: hub connect with completion";
    setup_ticket_work();
    hub = ticket_hub(0);
    ArrivalPort = HcdHubPort(&Core, hub, 1);
    presented_port(ArrivalPort, &Departed);
    hcdDropPort(&Core, ArrivalPort);
    CHECK(!ArrivalPort->Device && ArrivalPort->Enum.State == XHCI_ENUM_GONE &&
          ArrivalPort->AwaitSerial == 19, "withdrawal leaves a downstream ticket");
    before = TicketQueries;
    if (connect_pass == 1) {
        HubConnected = HubCsc = 1;
        hub->Changed = 1UL << 1;
    }
    HcdEnumService(&Core, 1);
    CHECK(TicketQueries == before + 1, "pending downstream ticket queried once on work");
    CHECK(ArrivalPort->Enum.State == XHCI_ENUM_GONE &&
          ArrivalPort->AwaitSerial == 19 && !HubResets && !HubPresents,
          "pending downstream withdrawal blocks enumeration");
    CHECK(!HubCsc && !hub->Changed, "no downstream change carried to the next pass");

    TicketWaiting = 0;
    if (connect_pass == 2) {
        HubConnected = HubCsc = 1;
        hub->Changed = 1UL << 1;
    }
    HcdEnumService(&Core, 1);
    CHECK(TicketQueries == before + 2 && !ArrivalPort->AwaitSerial,
          "completion pass retires downstream ticket without a removal bit");
    if (connect_pass == 0) {
        CHECK(ArrivalPort->Enum.State == XHCI_ENUM_EMPTY &&
              !HubResets && !HubPresents, "disconnected downstream port settles Empty");
        HubConnected = HubCsc = 1;
        hub->Changed = 1UL << 1;
        HcdEnumService(&Core, 1);
    }
    CHECK(HubResets == 1 && HubPresents == 1 && ArrivalPort->Device == &Arrival &&
          ArrivalPort->Enum.State == XHCI_ENUM_PRESENT && ArrivalPort->Enum.PdoExists,
          "downstream port resets and presents a fresh device");
}

static void case_draining_ticket(void)
{
    PHCD_HUB hub;
    PHCD_PORT root, child;

    Case = "0114: draining hub waits for its child";
    setup_ticket_work();
    hub = ticket_hub(0);
    root = &Core.Ports[0];
    child = HcdHubPort(&Core, hub, 1);
    hub->Upstream = root;
    HubDevice.Hub = hub;
    presented_port(root, &HubDevice);
    presented_port(child, &Departed);
    ChildWaiting = 1;
    hcdDropPort(&Core, root);
    CHECK(!root->Device && !child->Device && hub->Draining &&
          root->AwaitSerial == 19 && root->AwaitHub == hub && child->AwaitSerial == 20,
          "hub withdrawal retains the draining subtree and both tickets");
    TicketQueries = ChildQueries = 0;
    TicketWaiting = 0;
    HcdEnumService(&Core, 1);
    CHECK(TicketQueries == 1 && ChildQueries == 1 && !root->AwaitSerial,
          "upstream ticket retires while child ticket remains pending");
    CHECK(root->Enum.State == XHCI_ENUM_GONE && root->AwaitHub == hub &&
          hub->Used && !HubFrees && !HubLooks && !PortReads,
          "retain the draining subtree without inspecting either port");
    ChildWaiting = 0;
    HcdEnumService(&Core, 1);
    CHECK(TicketQueries == 1 && ChildQueries == 2 && !child->AwaitSerial,
          "a subtree-only wait polls once and never re-queries its upstream ticket");
    CHECK(root->Enum.State == XHCI_ENUM_EMPTY && !root->AwaitHub && HubFrees == 1 &&
          !hub->Used && !HubLooks && PortReads > 0,
          "only the upstream port gets a new inspection after the hub frees");
}

static void case_ticket_wait_forever(void)
{
    PHCD_HUB hub;
    PHCD_PORT root;
    PVOID scratch;
    ULONG pass;

    Case = "0114: pending ticket does not starve another port";
    setup_ticket_work();
    hub = ticket_hub(0);
    root = &Core.Ports[0];
    wait_on_ticket(root, 19);
    scratch = Core.ScratchVa;
    Core.ScratchVa = NULL;
    HcdEnumService(&Core, 1);
    CHECK(!TicketQueries && root->AwaitSerial == 19,
          "work without scratch leaves the wait untouched");
    Core.ScratchVa = scratch;
    Core.RootHubStarted = 0;
    HcdEnumService(&Core, 1);
    CHECK(!TicketQueries && root->AwaitSerial == 19,
          "work before root hub start leaves the wait untouched");
    Core.RootHubStarted = 1;
    for (pass = 1; pass <= 3; pass++) {
        HubLooks = 0;
        hub->Changed = 1UL << 2;
        HcdEnumService(&Core, 1);
        CHECK(TicketQueries == pass, "exactly one query per eligible pass");
        CHECK(root->Enum.State == XHCI_ENUM_GONE && root->AwaitSerial == 19 &&
              !PortReads, "stuck ticket keeps its port Gone without an inspection");
        CHECK(HubLooks == (1UL << 2) && !hub->Changed, "another port makes progress");
    }
    CHECK(!Wakes, "periodic waits request no wake");
}

static void case_ticket_restart(void)
{
    PHCD_PORT root;
    ULONG completed, before;

    for (completed = 0; completed <= 1; completed++) {
        Case = completed ? "0114: completion during stop clears at init" :
                           "0114: wait survives stop and recovery";
        setup_ticket_work();
        root = &Core.Ports[0];
        wait_on_ticket(root, 19);
        HcdEnumDrop(&Core);
        CHECK(root->Enum.State == XHCI_ENUM_GONE && root->AwaitSerial == 19,
              "stop preserves a pending wait");
        TicketWaiting = !completed;
        HcdEnumInit(&Core);
        CHECK((root->Enum.State == XHCI_ENUM_GONE) == !completed &&
              root->AwaitSerial == (completed ? 0UL : 19UL),
              "start retains only the pending ticket");
        before = TicketQueries;
        HcdEnumService(&Core, 0);
        Core.Hc.ControllerFailed = 1;
        HcdEnumService(&Core, 1);
        CHECK(TicketQueries == before &&
              root->AwaitSerial == (completed ? 0UL : 19UL) &&
              (root->Enum.State == XHCI_ENUM_GONE) == !completed,
              "unpowered and halted work leave the wait untouched");
        Core.Hc.ControllerFailed = 0;
        TicketWaiting = 0;
        HcdEnumService(&Core, 1);
        CHECK(TicketQueries == before + !completed &&
              root->Enum.State == XHCI_ENUM_EMPTY && !root->AwaitSerial,
              "recovered work retires a preserved wait once");
        before = TicketQueries;
        HcdEnumService(&Core, 1);
        CHECK(TicketQueries == before, "later work does not poll a retired ticket");
    }
}

static void case_ticket_recovery(void)
{
    PHCD_PORT root;

    Case = "0114: recovery sweep precedes the invalidation rescan";
    setup_ticket_work();
    root = &Core.Ports[0];
    wait_on_ticket(root, 19);
    Core.Hc.ControllerFailed = 1;
    HcdEnumService(&Core, 1);
    CHECK(!TicketQueries && root->AwaitSerial == 19 &&
          root->Enum.State == XHCI_ENUM_GONE && !PortReads,
          "failed work leaves the retained wait untouched");

    Core.Hc.ControllerFailed = 0;
    Core.SlotsInvalidated = 1;
    Core.PortChange[0] = 0xFFFFFFFFUL; /* Recovery schedules a rescan. */
    TicketWaiting = 0;
    /* The immediate invalidation query still sees pending. Completion
     * becomes visible to the sweep later in this same work pass. */
    ImmediatePendingThrough = 1;
    HcdEnumService(&Core, 1);
    CHECK(TicketQueries == 2 && !root->AwaitSerial,
          "recovery observes completion after the immediate drop query");
    CHECK(PortReads > 0 && RootStateOnRead == XHCI_ENUM_EMPTY,
          "invalidation rescan first sees the port after settlement");
}

static void case_ticket_detach(void)
{
    PHCD_HUB hub;

    Case = "0114: detach clears root and downstream waits";
    setup_ticket_work();
    hub = ticket_hub(1);
    wait_on_ticket(&Core.Ports[0], 19);
    Core.Ports[0].AwaitHub = hub;
    wait_on_ticket(HcdHubPort(&Core, hub, 1), 20);
    Core.RootHubStarted = 0;
    hcdDetach(&Core, 0);
    CHECK(!Core.Ports[0].AwaitSerial && !Core.Ports[0].AwaitHub && HubFrees == 1,
          "detach clears the root wait and releases the hub");
    Core.RootHubStarted = 1;
    HcdEnumService(&Core, 1);
    CHECK(!TicketQueries && !ChildQueries, "work never polls a detached ticket");
}

static void case_ticket_removal_indication(void)
{
    PHCD_HUB hub;
    PHCD_PORT root, child;
    ULONG root_reads;

    Case = "0114: WDM indication remains required";
    setup_ticket_work();
    Core.GoneTicketPoll = 0;
    hub = ticket_hub(0);
    root = &Core.Ports[0];
    child = HcdHubPort(&Core, hub, 1);
    wait_on_ticket(root, 19);
    wait_on_ticket(child, 20);
    TicketWaiting = 0;
    HcdEnumService(&Core, 1);
    CHECK(!TicketQueries && !ChildQueries && !PortReads && !HubLooks &&
          root->AwaitSerial == 19 && child->AwaitSerial == 20,
          "unmarked work does not query completed tickets");
    ArrivalPort = child;
    HubConnected = 1;
    Core.PortPdoRemoved[0] = 1UL << 1;
    HcdEnumService(&Core, 1);
    CHECK(!TicketQueries && root->AwaitSerial == 19 && !PortReads,
          "another port's indication does not settle a root serial-only wait");
    CHECK(ChildQueries == 1 && !child->AwaitSerial && HubLooks == (1UL << 1) &&
          HubResets == 1 && HubPresents == 1 && child->Enum.PdoExists,
          "another port's indication still settles and enumerates a live hub port");

    Core.PortPdoRemoved[0] = 1;
    HcdEnumService(&Core, 1);
    CHECK(TicketQueries == 1 && ChildQueries == 1 && !root->AwaitSerial &&
          root->Enum.State == XHCI_ENUM_EMPTY && PortReads > 0,
          "the root port's own indication settles its ticket and inspects it");

    Case = "0114: polling enabled with no ticket";
    Core.GoneTicketPoll = 1;
    root_reads = PortReads;
    HubLooks = 0;
    HcdEnumService(&Core, 1);
    CHECK(TicketQueries == 1 && ChildQueries == 1 && PortReads == root_reads &&
          !HubLooks && !Core.PortChange[0] && !hub->Changed,
          "idle work with no waits makes no completion query or inspection");
}

int main(void)
{
    case_command_verdicts();
    case_retained_after_open();
    case_command_join_and_late();
    case_command_reset_refused();
    run_command_window(0, 4, 1000, 0, 15040);
    run_command_window(1, 0, 1000, 0, 36000);
    /* A rung never served is late like one after a standstill: its one
     * further wait comes first (record 0125). */
    run_command_window(1, 0, 1000, 5000, 36000 + XHCI_COMMAND_HELD_MS);
    run_command_window(1, 0, 0xfffff000UL, 32000, 47000);
    run_command_window(0, 0, 1000, 0, 20000);
    run_command_window(0, 0, 1000, 5000, 25001 + XHCI_COMMAND_HELD_MS);
    case_settle_ask();
    case_settle_answers();
    case_settle_end();
    case_settle_frozen();
    case_detach();
    case_detach_frozen();
    case_detach_joined();
    case_rkeep();
    case_keep_verdicts();
    case_rkeep_serial();
    case_presence();
    case_notes_refused();
    Case = "the rest of the enumeration";
    CHECK(RestStrayCalls == 0, "no stray call of the calls this suite does not drive");
    if (RestStrayCalls != 0)
        printf("  first stray: %s\n", RestStrayLast);
    /* last: the drop's sweep of every port (hcdDropAll) reaches the stubs */
    case_atomics();
    case_walk_order();
    case_unproven_walk();
    case_recovery_before_csc();
    case_hub_ticket(0);
    case_hub_ticket(1);
    case_hub_ticket(2);
    case_draining_ticket();
    case_ticket_wait_forever();
    case_ticket_restart();
    case_ticket_recovery();
    case_ticket_detach();
    case_ticket_removal_indication();
    printf("test_xhci_enumctl: %d checks, %d failures\n", Checks, Fails);
    return Fails ? 1 : 0;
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

#include "wait_log_fake.h"
