/*
 * test_x98_enumport.c - host regression test of two fixes xHCI98 made to a
 * root port's handling after field reports, as they stand in the xHCI core's
 * enumeration (src/xhci/xhci_enumctl.c), driven through the code itself on a
 * scripted PORTSC:
 *
 * - xHCI98's issue 15 (Windows XP x64 Setup booted from a USB stick on an
 *   Intel controller, STOP 0x7B): the firmware's port reset still running at
 *   the handoff is waited out (hcdAwaitRunningReset, at most the warm reset's
 *   1 s in 10 ms steps), its PRC acknowledged so that its end is not taken
 *   for the driver's own, and the driver's reset then made (hcdResetPort);
 *   a reset that never ends fails the port as before (cases running_reset,
 *   running_reset_stale_prc and running_reset_never);
 * - xHCI98's issue 29 follow-up (the link-flap hold): a hold whose release
 *   reads PORTSC as all ones keeps its entry and owes the port's inspection
 *   again, and reads that stay unreadable request the controller's recovery
 *   (hcdHoldRelease, hcdPortUnreadable; case hold_unreadable).
 *
 * Record 0075: the real HcdEnumService sees no root port before the
 * adapter's start marks, then reads the connected port and acknowledges
 * CSC. The link fake returns no feed or action: this case stops at the
 * inspection, before device creation, not at a substitute service entry.
 * Empty background services are intentional fakes; all other calls remain
 * counting stray stubs.
 *
 * Record 0083: resume invalidation and the waiter release precede the
 * selective suspend pass, which an unpowered pass leaves pending.
 *
 * xhci_enumctl.c is built in this unit (X98_ENUMCTL_C_PATH, so that an
 * altered copy can be built in its place) with the core's state
 * (xhci_core.c), the enumeration rules (xhci_enum.c) and the tolerance rules
 * (xhci_tol.c); PORTSC, the clock and the calls these paths make are faked
 * here, and every other call is a counting stub in
 * tests/host/x98_enumport_rest.c, which the last case checks was never made.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif

#ifndef X98_ENUMCTL_C_PATH
#define X98_ENUMCTL_C_PATH "../../src/xhci/xhci_enumctl.c"
#endif
#include "xhci_enum.h"
static ULONG gone_enum_step(PXHCI_ENUM_PORT port, const XHCI_ENUM_EVENT *event,
                            PXHCI_ENUM_ACTION action);
#define XhciEnumStep gone_enum_step
#include X98_ENUMCTL_C_PATH
#undef XhciEnumStep

static int Fails;
static int Checks;
static const char *Case = "";
extern unsigned long RestStrayCalls;
extern const char *RestStrayLast;
extern unsigned long HcdCfgRetryServiceCalls;
extern unsigned long HcdCfgCancelServiceCalls;
extern unsigned long XhciCfgServiceCalls;
extern unsigned long HcdDoorServiceCalls;
extern unsigned long XhciSuspControllerUpCalls;
extern unsigned long XhciSuspRootSampleCalls;
extern unsigned long HcdPollPortsBusyCalls;
extern unsigned long HcdTolNowCalls;
extern unsigned long XhciLinkFlapSampleCalls;

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

static XHCI_CORE Core;
static int HostToken;

#define PORT        2UL
#define HS_SPEED    (3UL << XHCI_PORTSC_SPEED_SHIFT)

/* The port: the firmware's reset runs for FwReads more reads (never when
 * FwNever), then ends with PRC set; a reset the driver writes (PR) runs one
 * read and ends with PRC and PED. A write with PRC acknowledges it. All ones
 * while Dead. */
static ULONG Portsc;
static ULONG FwReads, FwNever, DrvReads, Dead;
#define MAXW 16
static ULONG Writes[MAXW];
static ULONG WriteCount, Reads, SleptMs, Resets;
static ULONG LockDepth, LockFaults;
static ULONG SuspendPasses, PassKeepPending, PassResumePhase, PassPortWrites;
static ULONG StrictClears;
static ULONG TicketTest, TicketPending, TicketQueries, PortResets, Presents;
static HCD_USB_DEVICE Departed, Arrival;

#include "gone_enum_fake.h"

/* Context: serialized enumeration work with the controller lock released. */
static ULONG gone_enum_step(PXHCI_ENUM_PORT port, const XHCI_ENUM_EVENT *event,
                            PXHCI_ENUM_ACTION action)
{
    if (TicketTest && port == &Core.Ports[PORT - 1].Enum) {
        return gone_enum_reply(&Core.Ports[PORT - 1], &Arrival, event, action);
    }
    return XhciEnumStep(port, event, action);
}

/* Context for the Gone-ticket fakes below: serialized enumeration or
 * teardown work with the controller lock released, except where stated. */
ULONG HcdDevicePdoGone(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev)
{
    CHECK(hc == Core.Host && dev == &Departed && !LockDepth,
          "withdraw the old presentation unlocked");
    return 19;
}

ULONG HcdDevicePdoExists(struct _HCD_CONTROLLER *hc, ULONG ticket)
{
    CHECK(hc == Core.Host && ticket == 19 && !LockDepth,
          "query the withdrawal ticket unlocked");
    TicketQueries++;
    return TicketPending;
}

LONG HcdDevicePdoCreate(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev)
{
    CHECK(hc == Core.Host && dev == &Arrival && !LockDepth,
          "present the fresh device unlocked");
    dev->Presented = 1;
    Presents++;
    return 0;
}

/* Context: enumeration work with the controller lock held. */
VOID HcdPollPromoteLocked(PXHCI_CORE hc, ULONG needMs)
{
    CHECK(hc == &Core && needMs == 0 && LockDepth == 1, "promote for reset");
}

ULONG XhciPortSpeedClass(const XHCI_PORT_MAP *map, ULONG port, ULONG psiv,
                         PULONG speedClass)
{
    CHECK(map == &Core.Hc.PortMap && port == PORT && psiv == 3,
          "decode the scripted high-speed reset");
    *speedClass = XHCI_SPEED_HIGH;
    return 1;
}

ULONG XhciPortSpeedSource(const XHCI_PORT_MAP *map, ULONG port, ULONG psiv)
{
    CHECK(map == &Core.Hc.PortMap && port == PORT && psiv == 3,
          "report the speed source for the scripted port");
    return 0;
}

ULONG XhciPortRate(const XHCI_PORT_MAP *map, ULONG port, ULONG psiv,
                   PULONG kbps, PULONG plus)
{
    CHECK(map == &Core.Hc.PortMap && port == PORT && psiv == 3,
          "report the rate for the scripted port");
    *kbps = 480000;
    *plus = 0;
    return 1;
}

/* Context: teardown work with the controller lock held. */
VOID XhciSuspDeviceGone(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    CHECK(hc == &Core && dev == &Departed && LockDepth == 1,
          "freeze the withdrawn device under lock");
}

ULONG HcdIoDeviceGone(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev)
{
    CHECK(hc == Core.Host && dev == &Departed && !LockDepth,
          "retire the withdrawn device unlocked");
    return 1;
}

VOID HcdCfgDeviceGone(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    CHECK(hc == &Core && dev == &Departed, "retire the old configuration");
}

VOID HcdStagePipeClose(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    CHECK(hc == &Core && pipe == &Departed.Ep0Pipe, "close old EP0 staging");
}

void RdcuSvcMemFree(void *ptr)
{
    CHECK(ptr == &Departed, "release the old fixture record");
}

void HcdStrictForgetSlots(PXHCI_STRICT_RUN strict)
{
    CHECK(strict == &Core.Strict && !LockDepth && Core.ResumeKeepPending,
          "reset forgets the slots before releasing the resume waiter");
    StrictClears++;
}

void XhciSuspService(PXHCI_CORE hc)
{
    SuspendPasses++;
    PassKeepPending = hc->ResumeKeepPending;
    PassResumePhase = hc->ResumePhase;
    PassPortWrites = WriteCount;
    CHECK(hc == &Core && !LockDepth, "suspend runs on serialized work");
}

RDCU_U32 RdcuSvcAtomicXchg(volatile RDCU_U32 *word, RDCU_U32 value)
{
    RDCU_U32 previous;

    CHECK(word == (volatile RDCU_U32 *)&Core.ResumeKeepPending &&
          value == 0 && !LockDepth && StrictClears == 1,
          "release the resume waiter after invalidation");
    previous = *word;
    *word = value;
    return previous;
}

static void reset_fake(void)
{
    memset(&Core, 0, sizeof(Core));
    Core.Host = (struct _HCD_CONTROLLER *)&HostToken;
    Portsc = XHCI_PORTSC_CCS | HS_SPEED;
    FwReads = FwNever = DrvReads = Dead = 0;
    memset(Writes, 0, sizeof(Writes));
    WriteCount = Reads = SleptMs = Resets = 0;
    LockDepth = LockFaults = 0;
    SuspendPasses = PassKeepPending = PassResumePhase = PassPortWrites = 0;
    StrictClears = 0;
    TicketTest = TicketPending = TicketQueries = PortResets = Presents = 0;
}

ULONG XhciReadPortsc(PXHCI_EXTENSION ext, ULONG port)
{
    (void)ext;
    Reads++;
    if (port != PORT || Dead)
        return 0xFFFFFFFFUL;
    if ((Portsc & XHCI_PORTSC_PR) != 0) {
        if (DrvReads != 0) {
            if (--DrvReads == 0)
                Portsc = (Portsc & ~XHCI_PORTSC_PR) | XHCI_PORTSC_PRC |
                         XHCI_PORTSC_PED;
        } else if (!FwNever) {
            if (FwReads == 0)
                Portsc = (Portsc & ~XHCI_PORTSC_PR) | XHCI_PORTSC_PRC;
            else
                FwReads--;
        }
    }
    return Portsc;
}

VOID XhciWritePortsc(PXHCI_EXTENSION ext, ULONG port, ULONG value)
{
    (void)ext;
    (void)port;
    if (WriteCount < MAXW)
        Writes[WriteCount] = value;
    WriteCount++;
    Portsc &= ~(value & XHCI_PORTSC_CHANGE_MASK);
    if ((value & XHCI_PORTSC_PR) != 0) {
        Portsc |= XHCI_PORTSC_PR;
        DrvReads = 2;
        PortResets++;
    }
}

/* The change bits named, written one to clear; nothing else. */
ULONG XhciPortscClearChanges(ULONG portsc, ULONG changeBits)
{
    (void)portsc;
    return changeBits;
}

ULONG XhciPortscReset(ULONG portsc)
{
    (void)portsc;
    return XHCI_PORTSC_PR;
}

ULONG XhciPortIsUsb3(const XHCI_PORT_MAP *map, ULONG port)
{
    (void)map;
    (void)port;
    return 0;
}

RDCU_U32 RdcuSvcSleep(RDCU_HOST *host, RDCU_U32 ms)
{
    (void)host;
    SleptMs += ms;
    return 0;
}

/* This fixture's sleeps always elapse. */
void HcdSuspDelay(RDCU_HOST *host, RDCU_U32 ms)
{
    (void)host;
    (void)ms;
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

VOID HcdSvcRequestResetWhy(PXHCI_EXTENSION ext, ULONG reason, ULONG slot,
                           ULONG port, ULONG extra)
{
    (void)ext; (void)reason; (void)slot; (void)port; (void)extra;
    Resets++;
}

/* The only managed port is the scripted one. */
ULONG XhciPortIsManaged(const XHCI_PORT_MAP *map, ULONG port)
{
    (void)map;
    return port == PORT;
}

/* Model the USB 2.0 connect decisions needed by the ticket cases. */
ULONG XhciLinkPortFeed(PXHCI_LINK_PORT link, ULONG usb3, ULONG portsc,
                        ULONG state, PXHCI_LINK_ACTION action)
{
    (void)link; (void)usb3;
    memset(action, 0, sizeof(*action));
    if (TicketTest && (portsc & XHCI_PORTSC_CCS) != 0 &&
        ((portsc & XHCI_PORTSC_CSC) != 0 || state == XHCI_ENUM_EMPTY)) {
        return XHCI_LINK_FEED_CONNECT;
    }
    return 0;
}

static PHCD_PORT root_port(void)
{
    PHCD_PORT p;

    p = &Core.Ports[PORT - 1];
    p->PortId = PORT;
    return p;
}

/* Issue 15: the firmware's reset runs 70 ms more at the first look. Waited
 * out in 10 ms steps, its PRC acknowledged before the driver's own reset is
 * written, and the port comes back enabled at High Speed. As xHCI98 2.3.0.0
 * had it, the port was refused at once ("a reset already running"). */
static void case_running_reset(void)
{
    ULONG speed, after, prWait, r;

    Case = "running_reset";
    reset_fake();
    Portsc |= XHCI_PORTSC_PR;
    FwReads = 8;     /* the first look, then 7 reads 10 ms apart */
    r = hcdResetPort(&Core, root_port(), &speed, &after, &prWait);
    CHECK(r == 1, "the port comes back enabled");
    CHECK(speed == 3, "at the speed PORTSC reads");
    CHECK(prWait == XhciEnumNoteResetWait(PORT, 1, 70),
          "enum.port.prwait: ended after 70 ms");
    CHECK(WriteCount >= 2 && Writes[0] == XHCI_PORTSC_PRC,
          "the firmware reset's PRC acknowledged first");
    CHECK((Writes[1] & XHCI_PORTSC_PR) != 0, "then the driver's own reset");
    CHECK(LockDepth == 0 && LockFaults == 0, "no lock held");
}

/* Issue 15: the firmware's reset ends at the wait's first read and leaves
 * PRC set. Without the acknowledgement the driver's own reset loop would take
 * that PRC for its own reset's end and find the port not yet enabled. */
static void case_running_reset_stale_prc(void)
{
    ULONG speed, after, prWait, r;

    Case = "running_reset_stale_prc";
    reset_fake();
    Portsc |= XHCI_PORTSC_PR;
    FwReads = 1;     /* running at the first look, ended at the next read */
    r = hcdResetPort(&Core, root_port(), &speed, &after, &prWait);
    CHECK(r == 1, "the driver's reset completes on its own PRC");
    CHECK(prWait == XhciEnumNoteResetWait(PORT, 1, 0),
          "enum.port.prwait: ended at once, still noted");
}

/* Issue 15: a reset that never ends: waited out for the warm reset's 1 s,
 * then the port fails as before, with no reset of the driver's written. */
static void case_running_reset_never(void)
{
    ULONG speed, after, prWait, r, i, wrotePr;

    Case = "running_reset_never";
    reset_fake();
    Portsc |= XHCI_PORTSC_PR;
    FwNever = 1;
    r = hcdResetPort(&Core, root_port(), &speed, &after, &prWait);
    wrotePr = 0;
    for (i = 0; i < WriteCount && i < MAXW; i++)
        if ((Writes[i] & XHCI_PORTSC_PR) != 0)
            wrotePr = 1;
    CHECK(r == 0, "the port fails");
    CHECK(SleptMs == HCD_WARM_RESET_WAIT_MS, "after the warm reset's budget");
    CHECK(prWait == XhciEnumNoteResetWait(PORT, 0, HCD_WARM_RESET_WAIT_MS),
          "enum.port.prwait: never ended");
    CHECK(!wrotePr, "no reset of the driver's written over a running one");
}

/* The link-flap hold's release on an unreadable PORTSC: the entry stays, the
 * port's inspection is owed again, and after HCD_PORT_UNREADABLE_PASSES such
 * reads the controller's recovery is requested. Taking all ones as a readable
 * state would end the hold and drop the port's work. */
static void case_hold_unreadable(void)
{
    HCD_HOLD h;
    PHCD_PORT p;
    ULONG i;
    volatile ULONG passes;

    Case = "hold_unreadable";
    reset_fake();
    p = root_port();
    memset(&h, 0, sizeof(h));
    h.Used = 1;
    h.Port = PORT;
    Dead = 1;
    hcdHoldRelease(&Core, &h);
    CHECK(h.Used == 1, "the hold's entry kept");
    CHECK(h.Hold.Kind == XHCI_HOLD_NONE, "its pure hold ended");
    CHECK(p->Unreadable == 1, "the unreadable read counted");
    CHECK((Core.PortChange[(PORT - 1) / 32UL] & (1UL << ((PORT - 1) % 32UL))) != 0,
          "the port's inspection owed again");
    CHECK(WriteCount == 0, "nothing written to an unreadable port");
    CHECK(Resets == 0, "no recovery yet");
    passes = HCD_PORT_UNREADABLE_PASSES;
    CHECK(passes == 50, "the threshold is 50 reads");
    for (i = 2; i < 50; i++)
        hcdHoldRelease(&Core, &h);
    CHECK(Resets == 0, "no recovery through the 49th unreadable read");
    hcdHoldRelease(&Core, &h);
    CHECK(Resets == 1, "recovery requested at the 50th");
    hcdHoldRelease(&Core, &h);
    hcdHoldRelease(&Core, &h);
    CHECK(Resets == 1, "and asked once");
    CHECK(h.Used == 1, "the entry still kept, for the recovery to forget");
}

static void case_start_marks(void)
{
    ULONG i;
    static UCHAR scratch[16];

    Case = "0075: start marks permit inspection";
    reset_fake();
    Core.Hc.Flags = XHCI_EXT_FLAG_STARTED;
    Core.Hc.PortMap.PortCount = PORT;
    Core.ScratchVa = scratch;
    root_port();
    Portsc |= XHCI_PORTSC_CSC;
    /* Pending work even before the root hub starts makes the guard's
     * refusal observable; the service consumes these bits on that pass. */
    for (i = 0; i < HCD_PORT_WORDS; i++)
        Core.PortChange[i] = 0xFFFFFFFFUL;
    HcdEnumService(&Core, 1);
    CHECK(Core.RootHubStarted == 0, "root hub not started");
    CHECK(Reads == 0, "no PORTSC read before the marks");
    CHECK(WriteCount == 0, "no PORTSC write before the marks");
    CHECK(DrvReads == 0 && Resets == 0, "no port or controller reset");
    /* The adapter's xhciAdaptRootPortsStart marking (record 0075). */
    Core.RootHubStarted = 1;
    for (i = 0; i < HCD_PORT_WORDS; i++)
        Core.PortChange[i] = 0xFFFFFFFFUL;
    HcdEnumService(&Core, 1);
    CHECK(Reads == 2, "the managed connected port inspected and resolver reread");
    CHECK(WriteCount == 1 && Writes[0] == XHCI_PORTSC_CSC,
          "inspection acknowledges the controller's CSC");
    CHECK(LockDepth == 0 && LockFaults == 0, "service releases its lock");
    CHECK(HcdCfgRetryServiceCalls != 0, "intentional HcdCfgRetryService called");
    CHECK(HcdCfgCancelServiceCalls != 0, "intentional HcdCfgCancelService called");
    CHECK(XhciCfgServiceCalls != 0, "intentional XhciCfgService called");
    CHECK(HcdDoorServiceCalls != 0, "intentional HcdDoorService called");
    CHECK(XhciSuspControllerUpCalls != 0, "intentional XhciSuspControllerUp called");
    CHECK(XhciSuspRootSampleCalls != 0, "intentional XhciSuspRootSample called");
    CHECK(SuspendPasses == 1 && PassPortWrites == WriteCount,
          "selective suspend runs after the port acknowledgement");
    CHECK(HcdPollPortsBusyCalls != 0, "intentional HcdPollPortsBusy called");
    CHECK(HcdTolNowCalls != 0, "intentional HcdTolNow called");
    CHECK(XhciLinkFlapSampleCalls != 0, "intentional XhciLinkFlapSample called");
}

static void case_suspend_after_invalidation(void)
{
    static UCHAR scratch[16];

    Case = "0083: resume settles before selective suspend";
    reset_fake();
    Core.Hc.Flags = XHCI_EXT_FLAG_STARTED;
    Core.RootHubStarted = 1;
    Core.ScratchVa = scratch;
    Core.SlotsInvalidated = 1;
    Core.ResumeKeepReady = 1;
    Core.ResumeKeepPending = 1;
    Core.ResumePhase = XHCI_RETRY_RESUME_PENDING;
    HcdEnumService(&Core, 0);
    CHECK(Core.SlotsInvalidated && Core.ResumeKeepReady &&
          Core.ResumeKeepPending && !SuspendPasses && !StrictClears,
          "unpowered service leaves resume and link work owed");

    HcdEnumService(&Core, 1);
    CHECK(!Core.SlotsInvalidated && !Core.ResumeKeepReady &&
          !Core.ResumeKeepPending, "powered service settles resume once");
    CHECK(SuspendPasses == 1 && !PassKeepPending &&
          PassResumePhase == XHCI_RETRY_RESUME_RUNNING,
          "link service follows the resume terminal");
}

static void root_connect(void)
{
    Portsc = XHCI_PORTSC_CCS | XHCI_PORTSC_CSC | HS_SPEED;
    Core.PortChange[(PORT - 1) / 32UL] |= 1UL << ((PORT - 1) % 32UL);
}

static void case_gone_ticket(unsigned connect_pass)
{
    static UCHAR scratch[16];
    PHCD_PORT p;
    ULONG before;

    Case = connect_pass == 0 ? "0114: connect after ticket completion" :
           connect_pass == 1 ? "0114: CSC consumed while Gone" :
           connect_pass == 2 ? "0114: connect with ticket completion" :
                               "0114: marked removal allows root presentation";
    reset_fake();
    memset(&Departed, 0, sizeof(Departed));
    memset(&Arrival, 0, sizeof(Arrival));
    Core.Hc.Flags = XHCI_EXT_FLAG_STARTED;
    Core.Hc.PortMap.PortCount = PORT;
    Core.ScratchVa = scratch;
    Core.RootHubStarted = 1;
    Core.GoneTicketPoll = connect_pass != 3;
    TicketTest = TicketPending = 1;
    Portsc = 0;
    p = root_port();
    p->Device = &Departed;
    p->Enum.State = XHCI_ENUM_PRESENT;
    p->Enum.PdoExists = 1;
    hcdDropPort(&Core, p); /* The controller already took the old slot. */
    CHECK(!p->Device && p->Enum.State == XHCI_ENUM_GONE && p->AwaitSerial == 19,
          "withdrawal leaves the old ticket on the root port");

    before = TicketQueries;
    if (connect_pass == 1)
        root_connect();
    HcdEnumService(&Core, 1);
    CHECK(TicketQueries == before + Core.GoneTicketPoll,
          "pending ticket queried once only with periodic polling enabled");
    CHECK(p->Enum.State == XHCI_ENUM_GONE && p->AwaitSerial == 19 &&
          !PortResets && !Presents, "pending withdrawal blocks enumeration");
    if (connect_pass == 1) {
        CHECK(!(Portsc & XHCI_PORTSC_CSC) && !Core.PortChange[0],
              "the early connect leaves no CSC or software mark");
    }

    TicketPending = 0;
    before = TicketQueries;
    if (connect_pass >= 2)
        root_connect();
    if (connect_pass == 3)
        Core.PortPdoRemoved[(PORT - 1) / 32UL] = 1UL << ((PORT - 1) % 32UL);
    HcdEnumService(&Core, 1);
    CHECK(TicketQueries == before + 1 && !p->AwaitSerial,
          "completion pass retires the ticket");
    if (connect_pass == 0) {
        CHECK(p->Enum.State == XHCI_ENUM_EMPTY && !PortResets && !Presents,
              "completion on a disconnected port leaves it Empty");
        root_connect();
        HcdEnumService(&Core, 1);
    }
    CHECK(PortResets == 1 && Presents == 1 && p->Device == &Arrival &&
          p->Enum.State == XHCI_ENUM_PRESENT && p->Enum.PdoExists,
          "connected port resets once and presents a fresh device");
    before = TicketQueries;
    HcdEnumService(&Core, 1);
    CHECK(TicketQueries == before && PortResets <= 1 && Presents <= 1,
          "idle work neither queries a retired ticket nor repeats enumeration");
}

int main(void)
{
    case_running_reset();
    case_running_reset_stale_prc();
    case_running_reset_never();
    case_hold_unreadable();
    case_start_marks();
    case_suspend_after_invalidation();
    case_gone_ticket(0);
    case_gone_ticket(1);
    case_gone_ticket(2);
    case_gone_ticket(3);
    Case = "stray";
    CHECK(RestStrayCalls == 0, "no call the suite does not drive");
    if (RestStrayCalls != 0)
        printf("  stray calls %lu, last %s\n", RestStrayCalls, RestStrayLast);
    printf("test_x98_enumport: %d checks, %d failures\n", Checks, Fails);
    return Fails == 0 ? 0 : 1;
}

/* Context: any. The fixture's clock advances on its scripted waits. */
void RdcuSvcStall(RDCU_U32 us)
{
    (void)us;
}

#include "wait_log_fake.h"
