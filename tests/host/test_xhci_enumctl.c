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
 *   released, until it is signalled, then the bit cleared;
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
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif

#ifndef XHCI_ENUMCTL_C_PATH
#define XHCI_ENUMCTL_C_PATH "../../src/xhci/xhci_enumctl.c"
#endif
#include XHCI_ENUMCTL_C_PATH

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
static ULONG WrongHost;
static ULONG Wakes, Waits, WaitBadSlice, WaitSignalAt, Sets, Resets;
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
    WrongHost = 0;
    Wakes = Waits = WaitBadSlice = WaitSignalAt = Sets = Resets = 0;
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
    return Now;
}

/* The event wait: a slice of the clock passes, signalled at the wait
 * WaitSignalAt (1-based). */
RDCU_U32 RdcuSvcEventWait(RDCU_HOST *host, RDCU_EVENT *ev, RDCU_U32 ms)
{
    rhost_h(host);
    Waits++;
    if (ev != &Core.EnumDetachDone)
        WaitWrongEvent++;
    if ((Core.CmdWaitLeave & HCD_LEAVE_DETACH) != 0)
        WaitSawBit++;
    if (LockDepth != 0)
        WaitLocked++;
    if (ms != HCD_WAIT_SLICE_MS)
        WaitBadSlice++;
    if (Waits == WaitSignalAt)
        return RDCU_WAIT_SIGNALLED;
    Now += ms;
    return RDCU_WAIT_TIMED_OUT;
}

void RdcuSvcEventSet(RDCU_HOST *host, RDCU_EVENT *ev)
{
    (void)ev;
    rhost_h(host);
    Sets++;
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

static void case_detach(void)
{
    Case = "the detach with no thread";
    reset_fake();
    Core.RootHubStarted = 1;
    HcdEnumDetach(&Core);
    CHECK(Core.RootHubStarted == 0 && Waits == 0 && Wakes == 0, "nothing to wait for");

    Case = "the detach";
    reset_fake();
    Core.RootHubStarted = 1;
    Core.ThreadRunning = 1;
    Core.IsolationApplies = 1;
    WaitSignalAt = 3;
    HcdEnumDetach(&Core);
    CHECK(Core.EnumDetachRequested == 1 && Resets == 1, "asked, its event reset");
    CHECK(Wakes == 1, "the thread woken");
    CHECK(Waits == 3 && WaitBadSlice == 0, "slices of HCD_WAIT_SLICE_MS until signalled");
    CHECK(WaitSawBit == 3, "the route's bit raised through every slice");
    CHECK(WaitWrongEvent == 0 && WaitLocked == 0,
          "the thread's leaving waited on, the controller lock released");
    CHECK((Core.CmdWaitLeave & HCD_LEAVE_DETACH) == 0, "the route's bit cleared after");
    CHECK(WrongHost == 0 && LockDepth == 0, "the host's handle; the lock released");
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
        CHECK(hcdRkeepFlags(&Core, &Core.Ports[0], &Dev) ==
                  (XHCI_RKEEP_F_ROOT | expected[i]),
              "only named neutral bits translate, alongside core flags");
    }
    CHECK(ClientAsks == 8 && WrongHost == 0 && LockFaults == 0,
          "one unlocked live observation per decision");
    CHECK(SerialHolds == 0 && SerialUnholds == 0, "no serial hold without a serial");

    Case = "independent core suspend sources";
    ClientState = RDCU_DEV_CLIENT_STARTED;
    Dev.Susp.State = XHCI_SUSP_GONE;
    CHECK((hcdRkeepFlags(&Core, &Core.Ports[0], &Dev) & XHCI_RKEEP_F_SUSPENDED) != 0,
          "core suspend state");
    Dev.Susp.State = XHCI_SUSP_ACTIVE;
    Dev.FwArmedAll = 1;
    CHECK((hcdRkeepFlags(&Core, &Core.Ports[0], &Dev) & XHCI_RKEEP_F_SUSPENDED) != 0,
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
    CHECK(XhciEnumResumeKeep(1, hcdRkeepFlags(&Core, port, &Dev)) == XHCI_RKEEP_KEEP,
          "busy clean non-storage may keep");
    Dev.Config = storage;
    Dev.ConfigLength = sizeof(storage);
    Dev.SerialState = HCD_SERIAL_OK;
    Dev.SerialId[0] = 'A';
    Dev.XportCount = 1;
    Dev.XportTransport = XHCI_XPORT_UAS;
    Core.MarkGen = 1;
    Dev.QuietMark = XhciEnumQuietMark(Core.MarkGen);
    CHECK(XhciEnumResumeKeep(1, hcdRkeepFlags(&Core, port, &Dev)) == XHCI_RKEEP_WHY_BUSY,
          "otherwise eligible UAS refused busy");
    ClientState = RDCU_DEV_CLIENT_STARTED;
    CHECK(XhciEnumResumeKeep(1, hcdRkeepFlags(&Core, port, &Dev)) == XHCI_RKEEP_KEEP,
          "quiet and idle UAS may keep");
    Dev.QuietMark = 0;
    CHECK(XhciEnumResumeKeep(1, hcdRkeepFlags(&Core, port, &Dev)) == XHCI_RKEEP_WHY_NOT_QUIET,
          "idle UAS needs a quiet declaration");
    Dev.XportTransport = XHCI_XPORT_BOT;
    BotFlags = XHCI_RKEEP_F_BOT | XHCI_RKEEP_F_BOT_ON | XHCI_RKEEP_F_BOT_SYNC;
    ClientState |= RDCU_DEV_CLIENT_BUSY;
    CHECK(XhciEnumResumeKeep(1, hcdRkeepFlags(&Core, port, &Dev)) == XHCI_RKEEP_WHY_BUSY,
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
    f = hcdRkeepFlags(&Core, &Core.Ports[0], &Dev);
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
    f = hcdRkeepFlags(&Core, &Core.Ports[0], &Dev);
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

ULONG XhciReadPortsc(PXHCI_EXTENSION ext, ULONG port)
{
    CHECK(ext == &Core.Hc && LockDepth == 0 && ClaimCount == 3 &&
              port == 1 && Core.ResumeKeepPending && Core.Ports[2].Device == NULL,
          "first restore observes only after all claims and departures");
    PortReads++;
    return 0;
}

ULONG HcdDevicePdoGone(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev)
{
    host_h(hc);
    return dev == &WalkDevs[0] ? 19 : 0;
}

ULONG HcdDevicePdoExists(struct _HCD_CONTROLLER *hc, ULONG ticket)
{
    host_h(hc);
    CHECK(ticket == 19, "the withdrawal ticket names the departed group");
    return TicketWaiting;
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

int main(void)
{
    case_settle_ask();
    case_settle_answers();
    case_settle_end();
    case_detach();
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
