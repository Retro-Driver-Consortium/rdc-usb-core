/* Issue 11 speed source through the enumeration reset action on the xHC
 * fake. Uses test_x98_enumport's reset model and traced capabilities.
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
#include X98_ENUMCTL_C_PATH

static int Fails;
static int Checks;
static const char *Case = "";
extern unsigned long RestStrayCalls;
extern const char *RestStrayLast;

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

#include "x98_speedmap.h"
static XHCI_CORE Core;
static const char *NoteLabel[32];
static ULONG NoteValue[32], NoteCount;
static int HostToken;

#define PORT        13UL
#define HS_SPEED    (3UL << XHCI_PORTSC_SPEED_SHIFT)

/* The port: the firmware's reset runs for FwReads more reads (never when
 * FwNever), then ends with PRC set; a reset the driver writes (PR) runs two
 * reads and ends with PRC and PED. A write with PRC acknowledges it. All ones
 * while Dead. */
static ULONG Portsc;
static ULONG FwReads, FwNever, DrvReads, Dead;
#define MAXW 16
static ULONG Writes[MAXW];
static ULONG WriteCount, Reads, SleptMs, Resets;
static ULONG LockDepth, LockFaults;
static ULONG SlotAttempts, PortResets, GuardNotes, ReleaseNotes, LookNotes;
static ULONG ReleaseReason;

static void reset_fake(void)
{
    memset(&Core, 0, sizeof(Core));
    Core.Host = (struct _HCD_CONTROLLER *)&HostToken;
    Portsc = XHCI_PORTSC_CCS | HS_SPEED;
    FwReads = FwNever = DrvReads = Dead = 0;
    memset(Writes, 0, sizeof(Writes));
    WriteCount = Reads = SleptMs = Resets = 0;
    LockDepth = LockFaults = 0;
    SlotAttempts = PortResets = GuardNotes = ReleaseNotes = LookNotes = 0;
    ReleaseReason = XHCI_U2_FLAP_RELEASED_REPLUG;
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
    if ((value & XHCI_PORTSC_WPR) != 0) {
        /* Persistent SS.Inactive after reset completion. */
        Portsc |= XHCI_PORTSC_WRC;
    }
    if ((value & XHCI_PORTSC_PED) != 0) {
        Portsc = (Portsc & ~XHCI_PORTSC_PLS_MASK) |
                 (XHCI_PLS_DISABLED << XHCI_PORTSC_PLS_SHIFT);
    }
    if ((value & XHCI_PORTSC_PR) != 0) {
        PortResets++;
        Portsc |= XHCI_PORTSC_PR;
        DrvReads = 2;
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
    if (strncmp(label, "usb2.flap.guard ", 16) == 0) {
        GuardNotes++;
        CHECK(strcmp(label, "usb2.flap.guard window.ms=00002710 backoff.ms=0000EA60 port.count") == 0 &&
              value == ((PORT << 8) | 6), "one guard note includes the settings");
        return;
    }
    if (strcmp(label, "usb2.flap.release") == 0) {
        ReleaseNotes++;
        CHECK(value == ((PORT << 8) | ReleaseReason),
              "release note reports why enumeration resumes");
    }
    if (strcmp(label, "enum.port.look") == 0) {
        LookNotes++;
    }
    if (NoteCount < 32) { NoteLabel[NoteCount] = label; NoteValue[NoteCount++] = value; }
}
VOID HcdPollPromoteLocked(PXHCI_CORE hc, ULONG quiet) { (void)hc; (void)quiet; }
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

static PHCD_PORT root_port(void)
{
    PHCD_PORT p;

    p = &Core.Ports[PORT - 1];
    p->PortId = PORT;
    return p;
}

/* Issue 11, docs/issues/11-sunrise-point-ssic-psi-table.md:
 * successful reset at PORTSC 00001203 must pass SuperSpeed
 * to the machine and retain raw ID 4 with fallback provenance in the log.
 * This drives the reset action, not descriptor or PDO creation.
 */
static void E460(void)
{
    PHCD_PORT p;
    XHCI_ENUM_ACTION a;
    XHCI_ENUM_EVENT e;
    Case = "issue11 E460 SSIC";
    reset_fake();
    CHECK(SpeedMap(&Core.Hc.PortMap, 0) == XHCI_CAPS_OK, "traced table parsed");
    p = root_port();
    p->Enum.State = XHCI_ENUM_RESET;
    Portsc = 0x00001203UL;
    NoteCount = 0;
    memset(&a, 0, sizeof(a));
    a.Kind = XHCI_ENUM_ACT_RESET;
    CHECK(hcdPerform(&Core, p, &a, &e), "reset action answered");
    CHECK(e.Kind == XHCI_ENUM_EV_RESET_DONE && e.Ok && e.Speed == XHCI_ENUM_SPEED_SUPER,
          "enumeration receives SuperSpeed");
    CHECK(p->LinkPsiv == 4, "slot's raw speed ID kept");
    CHECK(NoteCount == 3 && strcmp(NoteLabel[0], "enum.port.reset") == 0 &&
          strcmp(NoteLabel[1], "enum.port.speed") == 0 &&
          strcmp(NoteLabel[2], "enum.port.rate") == 0, "ordered reset, speed and rate notes");
    CHECK(NoteValue[1] == XhciEnumNoteSpeed(13, 4, XHCI_SPEED_SUPER, XHCI_PSI_SOURCE_FALLBACK),
          "speed note records fallback source");
    CHECK(NoteValue[2] == XhciEnumNoteRate(13, 5000000UL, 0), "5 Gb/s fallback rate");
    CHECK(!Resets && !LockDepth && !LockFaults, "no recovery and balanced lock");
    /* Feed the reset's result into the enumeration machine, then a refused
     * Enable Slot completion on the final attempt. This is a scripted
     * failure after the traced reset, not a claimed E460 capture. */
    XhciEnumStep(&p->Enum, &e, &a);
    CHECK(p->Enum.State == XHCI_ENUM_ENABLE_SLOT && a.Kind == XHCI_ENUM_ACT_ENABLE_SLOT,
          "decoded reset advances enumeration to Enable Slot");
    p->Enum.Retries = XHCI_ENUM_RETRIES;
    memset(&e, 0, sizeof(e));
    e.Kind = XHCI_ENUM_EV_COMMAND_DONE;
    hcdRun(&Core, p, e);
    CHECK(p->Enum.State == XHCI_ENUM_FAILED && p->Enum.FailCause == XHCI_ENUM_FAIL_NO_SLOT,
          "failed command retains its cause");
    CHECK(NoteCount == 5 && strcmp(NoteLabel[3], "enum.port.fail") == 0 &&
          NoteValue[3] == XhciEnumNoteFail(13, XHCI_ENUM_FAIL_NO_SLOT, XHCI_ENUM_RETRIES, 1) &&
          strcmp(NoteLabel[4], "enum.port.end") == 0,
          "failure cause and final outcome logged after the speed source");
}
/* Context: serialized work. These are the write-one bits of interest
 * to the fake MMIO model. */
ULONG XhciPortscWarmReset(ULONG portsc)
{
    (void)portsc;
    return XHCI_PORTSC_WPR;
}

ULONG XhciPortscDisable(ULONG portsc)
{
    (void)portsc;
    return XHCI_PORTSC_PED;
}

RDCU_U32 RdcuSvcClockMs(void)
{
    return SleptMs;
}

ULONG HcdTolNow(struct _HCD_CONTROLLER *host)
{
    (void)host;
    return SleptMs / 100UL;
}

VOID XhciSuspRootSample(PXHCI_CORE hc, PHCD_PORT p, ULONG portsc, ULONG changes)
{
    (void)hc;
    (void)p;
    (void)portsc;
    (void)changes;
}

static void persistent_error(const char *name, ULONG fallback, ULONG companion,
                             ULONG refresh)
{
    PHCD_PORT p;
    ULONG i;
    ULONG resets;
    ULONG disables;
    ULONG sent;

    Case = name;
    reset_fake();
    CHECK(SpeedMap(&Core.Hc.PortMap, 0) == XHCI_CAPS_OK, "traced table parsed");
    p = root_port();
    Core.SsFlapFallback = fallback;
    Core.Hc.PortMap.Companion[PORT - 1] = (UCHAR)companion;
    Portsc = XHCI_PORTSC_PP | XHCI_PORTSC_CCS | XHCI_PORTSC_PLC |
             (XHCI_PLS_INACTIVE << XHCI_PORTSC_PLS_SHIFT);
    for (i = 0; i < 3; i++) {
        hcdPortChanged(&Core, p);
    }
    CHECK(!p->Link.GaveUp && !Core.Holds[0].Used && p->Flap.Count == 3,
          "three failed samples only spend the warm reset budget");
    if (refresh) {
        SleptMs = p->Flap.First * 100UL + 60000UL;
    }
    hcdPortChanged(&Core, p);
    sent = fallback && companion != XHCI_PORT_NO_COMPANION;
    CHECK(p->Link.GaveUp && Core.Holds[0].Used == sent,
          "the first GIVE_UP immediately takes the eligible fallback hold");
    if (refresh) {
        CHECK(p->Flap.Count == 1 && p->Flap.First == SleptMs / 100UL,
              "the refreshed flap window still sends on GIVE_UP");
    }
    hcdPortChanged(&Core, p);
    resets = 0;
    disables = 0;
    for (i = 0; i < WriteCount && i < MAXW; i++) {
        resets += (Writes[i] & XHCI_PORTSC_WPR) != 0;
        disables += (Writes[i] & XHCI_PORTSC_PED) != 0;
    }
    CHECK(resets == 3 && Core.Counters.SsWarmResets == 3, "exactly three warm resets");
    CHECK(disables == sent, "only a paired port with fallback enabled writes PED once");
    CHECK(Core.Counters.SsLinksGivenUp == (sent ? 0UL : 1UL), "give-up only without fallback");
    CHECK(Core.Holds[0].Used == sent && (!sent || Core.Holds[0].Hold.Kind == XHCI_HOLD_FLAP),
          "fallback owns a flap hold");
    CHECK(!Resets && !LockDepth && !LockFaults, "no controller recovery and balanced lock");
}

/* Context: serialized host test. Stop enumeration at slot admission;
 * the fixture models PORTSC and has no command ring or device layer. */
ULONG XhciTrbEnableSlot(XHCI_TRB *trb, ULONG slotType)
{
    (void)trb;
    (void)slotType;
    SlotAttempts++;
    /* End the attempt here, before the enumerator's internal retry. */
    Portsc &= ~XHCI_PORTSC_CCS;
    return XHCI_RING_OK + 1;
}

/* Context: serialized host test. */
static PHCD_PORT drive_usb2_loop(ULONG enabled, ULONG tolerance,
                               ULONG leaveConnected)
{
    PHCD_PORT p;
    PXHCI_TOL_LOC loc;
    ULONG i;
    ULONG looks;

    reset_fake();
    p = root_port();
    loc = &Core.Hc.Tol.RootLoc[PORT - 1];
    Core.Hc.PortMap.PortCount = PORT;
    Core.Hc.PortMap.ProtocolCount = 1;
    Core.Hc.PortMap.Protocols[0].Major = 2;
    Core.Hc.PortMap.Class[PORT - 1] = XHCI_PORT_CLASS_USB2_ONLY;
    Core.Hc.Tol.Stats.Tolerance = tolerance;
    Core.Usb2FlapGuard = enabled;
    Core.Usb2FlapCount = XHCI_USB2_FLAP_COUNT_DEFAULT;
    Core.Usb2FlapWindowMs = XHCI_USB2_FLAP_WINDOW_MS_DEFAULT;
    Core.Usb2FlapBackoffMs = XHCI_USB2_FLAP_BACKOFF_MS_DEFAULT;
    looks = 0;
    for (i = 0; i < 9; i++) {
        SleptMs = 300 * i;
        if (enabled && i == 5) {
            CHECK(XhciTolLocCharge(loc, XHCI_TOL_CHARGE_REENUM, SleptMs / XHCI_TOL_TICK_MS),
                  "old device spends a re-enumeration charge");
            CHECK(XhciTolLocCharge(loc, XHCI_TOL_CHARGE_REPOWER, SleptMs / XHCI_TOL_TICK_MS),
                  "old device spends a repower charge");
        }
        Portsc = XHCI_PORTSC_PP | XHCI_PORTSC_CSC | XHCI_PORTSC_CCS |
                 (1UL << XHCI_PORTSC_SPEED_SHIFT);
        hcdPortChanged(&Core, p);
        if (enabled && i > 4) {
            CHECK(LookNotes == looks, "held reconnects append no look notes");
        }
        if (leaveConnected && i == 8) {
            break;
        }
        Portsc = XHCI_PORTSC_PP | XHCI_PORTSC_CSC;
        SleptMs = 300 * i + 200;
        hcdPortChanged(&Core, p);
        if (i == 4) {
            looks = LookNotes;
        }
    }
    CHECK(SlotAttempts == (enabled ? 5UL : 9UL),
          "only admitted connections reach Enable Slot");
    CHECK(PortResets == SlotAttempts, "held connections start no port resets");
    CHECK(GuardNotes == enabled && Core.Counters.Usb2FlapEngagements == enabled,
          "hold engages once when enabled");
    CHECK(Core.Hc.Tol.RootLoc[PORT - 1].Hold ==
          (enabled ? XHCI_TOL_HOLD_USB2_LOOP : XHCI_TOL_HOLD_NONE),
          "root hold byte has the value read by the holds IOCTL");
    CHECK(loc->Charges == 2 * enabled && Core.Hc.Tol.Stats.HeldLinkSkips == 0,
          "engaging the guard adds no tolerance charges or link skips");
    return p;
}

/* Context: serialized host test. */
static void check_fresh_location(void)
{
    PXHCI_TOL_LOC loc;

    loc = &Core.Hc.Tol.RootLoc[PORT - 1];
    CHECK(loc->Hold == XHCI_TOL_HOLD_NONE, "hold byte clears on release");
    CHECK(loc->Reenums == 0 && loc->Repowers == 0 && !loc->Charged &&
          loc->Charges == 0 && loc->LastCharge == 0,
          "release clears the old device's tolerance charges");
}

/* Context: serialized host test. */
static void usb2_reconnect_loop(ULONG enabled, ULONG tolerance, ULONG resume)
{
    PHCD_PORT p;

    Case = enabled ? "USB 2 root loop held" : "USB 2 root guard disabled";
    p = drive_usb2_loop(enabled, tolerance, resume);
    if (resume) {
        ReleaseReason = XHCI_U2_FLAP_RELEASED_RESUME;
        HcdEnumUsb2FlapResume(&Core);
        CHECK((Core.PortChange[0] & (1UL << (PORT - 1))) != 0,
              "resume owes a fresh inspection with no elapsed ticks");
    } else {
        SleptMs += 2000;
        Portsc = XHCI_PORTSC_PP | XHCI_PORTSC_CSC | XHCI_PORTSC_CCS |
                 (1UL << XHCI_PORTSC_SPEED_SHIFT);
    }
    hcdPortChanged(&Core, p);
    CHECK(SlotAttempts == (enabled ? 6UL : 10UL) && ReleaseNotes == enabled,
          "release admits enumeration and is logged once");
    check_fresh_location();
}

/* Context: serialized host test. */
static void usb2_backoff_expiry(const char *name, ULONG enabled, ULONG connected)
{
    static UCHAR scratch[16];
    ULONG expiry;
    ULONG attempts;
    ULONG released;
    ULONG reads;
    ULONG looks;

    Case = name;
    drive_usb2_loop(enabled, 0, connected);
    Core.Hc.Flags = XHCI_EXT_FLAG_STARTED;
    Core.RootHubStarted = 1;
    Core.ScratchVa = scratch;
    ReleaseReason = XHCI_U2_FLAP_RELEASED_BACKOFF;
    attempts = SlotAttempts;
    released = enabled && connected ? 1UL : 0UL;
    reads = Reads;
    looks = LookNotes;
    expiry = 5 * 300 + XHCI_USB2_FLAP_BACKOFF_MS_DEFAULT;

    CHECK((Portsc & XHCI_PORTSC_CSC) == 0 && Core.PortChange[0] == 0,
          "no connection event or pending port inspection");
    CHECK(((Portsc & XHCI_PORTSC_CCS) != 0) == (connected != 0),
          "port has the requested connection state");
    for (SleptMs = expiry - 4 * XHCI_TOL_TICK_MS; SleptMs < expiry;
         SleptMs += XHCI_TOL_TICK_MS) {
        HcdEnumService(&Core, 1);
    }
    CHECK(Reads == reads && SlotAttempts == attempts && ReleaseNotes == 0,
          "no inspection, enumeration or release before expiry");
    CHECK(Core.Hc.Tol.RootLoc[PORT - 1].Hold ==
          (enabled ? XHCI_TOL_HOLD_USB2_LOOP : XHCI_TOL_HOLD_NONE),
          "hold byte is unchanged before expiry");
    HcdEnumService(&Core, 1);
    check_fresh_location();
    CHECK(SlotAttempts == attempts + released,
          "only a connected held port reaches Enable Slot at expiry");
    CHECK(ReleaseNotes == released,
          "only a connected release logs reason 4");
    CHECK(Core.Usb2Flap[PORT - 1].Count == released,
          "the released connection enters the window once");
    CHECK((Reads != reads) == (enabled != 0), "expiry inspects only a held port");
    if (!connected) {
        CHECK(LookNotes == looks, "empty expiry is quiet");
    }
    reads = Reads;
    SleptMs += XHCI_TOL_TICK_MS;
    HcdEnumService(&Core, 1);
    CHECK(Reads == reads && SlotAttempts == attempts + released &&
          ReleaseNotes == released,
          "no repeat inspection, attempt or release after expiry");
}

/* Context: serialized host test. */
static void usb2_unreadable_expiry(void)
{
    static UCHAR scratch[16];
    PHCD_PORT p;
    ULONG portBit;

    Case = "USB 2 unreadable backoff expiry";
    p = drive_usb2_loop(1, 0, 0);
    portBit = 1UL << (PORT - 1);
    Core.Hc.Flags = XHCI_EXT_FLAG_STARTED;
    Core.RootHubStarted = 1;
    Core.ScratchVa = scratch;
    SleptMs = 5 * 300 + XHCI_USB2_FLAP_BACKOFF_MS_DEFAULT;

    Core.SettleAsked = 1;
    Dead = 1;
    HcdEnumService(&Core, 1);
    CHECK(Core.Hc.Tol.RootLoc[PORT - 1].Hold == XHCI_TOL_HOLD_USB2_LOOP &&
          (Core.PortChange[0] & portBit) != 0 && p->Unreadable == 1,
          "unreadable expiry keeps the hold and queues a retry");
    CHECK(Core.SettleDone == 0, "settle waits for the expiry inspection");

    Dead = 0;
    SleptMs += XHCI_TOL_TICK_MS;
    HcdEnumService(&Core, 1);
    check_fresh_location();
    CHECK((Core.PortChange[0] & portBit) == 0 && p->Unreadable == 0,
          "readable retry completes the inspection");
    CHECK(Core.SettleDone == 1, "settle completes after the readable retry");
}

/* Context: serialized host test. */
static void usb2_resume_preserves_overcurrent_hold(void)
{
    PXHCI_TOL_LOC loc;

    Case = "USB 2 resume with an independent hold";
    drive_usb2_loop(1, 0, 1);
    loc = &Core.Hc.Tol.RootLoc[PORT - 1];
    XhciTolLocHold(loc, XHCI_TOL_HOLD_OC_WAIT);
    ReleaseReason = XHCI_U2_FLAP_RELEASED_RESUME;
    HcdEnumUsb2FlapResume(&Core);
    CHECK(loc->Hold == XHCI_TOL_HOLD_OC_WAIT && loc->Reenums == 1 &&
          loc->Repowers == 1 && loc->Charges == 2 && loc->Charged,
          "guard release preserves the independent hold and its charges");
}

int main(void)
{
    E460();
    persistent_error("fallback enabled with companion", 1, 1, 0);
    persistent_error("consecutive budget beats window refresh", 1, 1, 1);
    persistent_error("fallback disabled", 0, 1, 0);
    persistent_error("fallback enabled without companion", 1, XHCI_PORT_NO_COMPANION, 0);
    usb2_reconnect_loop(1, 0, 0);
    usb2_reconnect_loop(1, 1, 0);
    usb2_reconnect_loop(0, 0, 0);
    usb2_reconnect_loop(1, 0, 1);
    usb2_backoff_expiry("USB 2 backoff with stable connection", 1, 1);
    usb2_backoff_expiry("USB 2 backoff with empty port", 1, 0);
    usb2_backoff_expiry("USB 2 backoff with guard disabled", 0, 0);
    usb2_unreadable_expiry();
    usb2_resume_preserves_overcurrent_hold();
    CHECK(RestStrayCalls == 0, "no unmodelled dependency");
    if (RestStrayCalls) printf("stray %lu last %s\n", RestStrayCalls, RestStrayLast);
    printf("test_x98_speedroot: %d checks, %d failures\n", Checks, Fails);
    return Fails != 0;
}

/* Context: any. The fixture's clock advances on its scripted waits. */
void RdcuSvcStall(RDCU_U32 us)
{
    (void)us;
}

#include "wait_log_fake.h"
