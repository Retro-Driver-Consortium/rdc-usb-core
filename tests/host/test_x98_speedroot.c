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

static void reset_fake(void)
{
    memset(&Core, 0, sizeof(Core));
    Core.Host = (struct _HCD_CONTROLLER *)&HostToken;
    Portsc = XHCI_PORTSC_CCS | HS_SPEED;
    FwReads = FwNever = DrvReads = Dead = 0;
    memset(Writes, 0, sizeof(Writes));
    WriteCount = Reads = SleptMs = Resets = 0;
    LockDepth = LockFaults = 0;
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

int main(void)
{
    E460();
    persistent_error("fallback enabled with companion", 1, 1, 0);
    persistent_error("consecutive budget beats window refresh", 1, 1, 1);
    persistent_error("fallback disabled", 0, 1, 0);
    persistent_error("fallback enabled without companion", 1, XHCI_PORT_NO_COMPANION, 0);
    CHECK(RestStrayCalls == 0, "no unmodelled dependency");
    if (RestStrayCalls) printf("stray %lu last %s\n", RestStrayCalls, RestStrayLast);
    printf("test_x98_speedroot: %d checks, %d failures\n", Checks, Fails);
    return Fails != 0;
}
