/*
 * test_xhci_reset.c - host test of the xHCI core's reset transition
 * (src/xhci/xhci_reset.c): a request to reset the controller, which masks
 * the interrupt enables, latches the first failure, records the request's
 * reason and place (src/xhci/xhci_whyrec.c, linked, with the pure rules of
 * xhci_tol.c) and notifies the host. The file is included, on a fake host
 * that records the order of what the transition does and the lock held at
 * each step, over a core whose slot records the test fills:
 *
 * - the first request: the interrupts masked once, inside the lock and
 *   before the latch (the controller not yet marked failed when it is
 *   masked), the controller marked failed, the recovery requested, the
 *   request counted by reason and kept in the ring with its place (the
 *   slot, the root port, the route and the device's vendor and product
 *   read from the slot's record, the tolerance clock and the recoveries
 *   before it), the notes `ctrl.failed.here` and `ctrl.failed.why`, and
 *   the host told once, with the lock let go, after the record, with the
 *   place and the reason;
 * - a controller not initialized: not masked, the rest the same;
 * - a request when the controller has already failed: counted by reason,
 *   not kept in the ring (the latch's first stays), no mask, no new
 *   request for the recovery, no note, the host told again;
 * - the place: slot 0 and a slot past the last name only the port, a free
 *   slot names the slot and the port, a slot with a device its port, route
 *   and vendor and product, the port and the extra byte masked to a byte;
 * - the placed form: the place given is the one recorded and told, whatever
 *   the slot's record holds, and none given is all zero;
 * - a request while a left command's debt stands: a request of the
 *   thread's own deferred, never discarded (the first one's reason, extra
 *   and place kept in the debt, later ones counted), nothing latched,
 *   recorded or told, the suppression counted and noted for the first
 *   XHCI_NOTE_ESCALATIONS only; a reason that reports the controller goes
 *   ahead; the placed form defers with the place it was given; the debt
 *   clear, nothing deferred;
 * - a request given no extension: nothing done;
 * - the staging entries: the record entry reading the slot's place and
 *   recording (counted, kept when it begins), the stage entry staging the
 *   reason with the device of the slot copied at once, a slot 0 staging
 *   none, and the place entry reading a slot's place for its caller.
 *
 * The file under test is included by XHCI_RESET_C_PATH when it is defined,
 * so that an altered copy can be built against the same cases.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(201, 202, 300)
#endif

#ifndef XHCI_RESET_C_PATH
#define XHCI_RESET_C_PATH "../../src/xhci/xhci_reset.c"
#endif
#include XHCI_RESET_C_PATH

static int Fails;
static int Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The fake host -------------------------------------------------- */

static XHCI_CORE Core;
static HCD_USB_DEVICE Devs[XHCI_MAX_SLOTS + 1];
static int HostToken;

static int LockHeld;
static int LockFaults;

#define EV_MASK     1
#define EV_REPORT   2
#define EV_NOTE     3
#define EV_VIDPID   4
static int Ev[64];
static int EvCount;

static ULONG Masks;
static ULONG MaskUnderLock;
static ULONG MaskFailedThen;        /* ControllerFailed when masked */
static ULONG Now;
static ULONG Reports;
static ULONG ReportUnderLock;
static PVOID ReportHost;
static ULONG ReportReason;
static XHCI_RESET_REC ReportPlace;
static ULONG ReportFailedThen;
static ULONG ReportKept;            /* ring records kept when told */
static ULONG ReportCount;           /* Why.Counts[reason] when told */
static ULONG VidPidCalls;
static ULONG VidPidUnderLock;
static ULONG Notes;
static ULONG NotesUnlocked;
static const char *NoteLabel[32];
static ULONG NoteValue[32];

static void ev(int e)
{
    if (EvCount < 64) {
        Ev[EvCount++] = e;
    }
}

static int count(int e)
{
    int i;
    int n;

    n = 0;
    for (i = 0; i < EvCount; i++) {
        if (Ev[i] == e) {
            n++;
        }
    }
    return n;
}

static int pos(int e)
{
    int i;

    for (i = 0; i < EvCount; i++) {
        if (Ev[i] == e) {
            return i;
        }
    }
    return -1;
}

RDCU_U32 RdcuSvcAtomicAdd(volatile RDCU_U32 *p, RDCU_I32 delta)
{
    CHECK(LockHeld, "command reset turn is counted under lock");
    *p += delta;
    return *p;
}

RDCU_U32 RdcuSvcClockMs(void)
{
    CHECK(LockHeld, "reset checks the waiter deadline under lock");
    return Now;
}

VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql)
{
    (void)ext;
    if (LockHeld) {
        LockFaults++;
    }
    LockHeld = 1;
    *oldIrql = 0;
}

VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql)
{
    (void)ext;
    (void)oldIrql;
    if (!LockHeld) {
        LockFaults++;
    }
    LockHeld = 0;
}

VOID XhciMaskInterrupts(PXHCI_EXTENSION ext)
{
    Masks++;
    if (LockHeld) {
        MaskUnderLock++;
    }
    MaskFailedThen = ext->ControllerFailed;
    ev(EV_MASK);
}

VOID XhciLogNoteLocked(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)ext;
    if (!LockHeld) {
        NotesUnlocked++;
    }
    if (Notes < 32) {
        NoteLabel[Notes] = label;
        NoteValue[Notes] = value;
    }
    Notes++;
    ev(EV_NOTE);
}

ULONG HcdDeviceVidPid(PHCD_USB_DEVICE dev)
{
    VidPidCalls++;
    if (!LockHeld) {
        VidPidUnderLock++;        /* counts a call made WITHOUT the lock */
    }
    ev(EV_VIDPID);
    return 0x10000000UL | (dev->Route & 0xFFFFUL) | ((dev->Port & 0xFFUL) << 16);
}

VOID HcdSvcReportFailed(PVOID host, ULONG reason, const XHCI_RESET_REC *place)
{
    PXHCI_EXTENSION ext;

    ext = &Core.Hc;
    Reports++;
    if (LockHeld) {
        ReportUnderLock++;
    }
    ReportHost = host;
    ReportReason = reason;
    ReportPlace = *place;
    ReportFailedThen = ext->ControllerFailed;
    ReportKept = ext->Why.Kept;
    ReportCount = ext->Why.Counts[reason];
    ev(EV_REPORT);
}

/* ---- Helpers -------------------------------------------------------- */

static const char *noteAt(ULONG i)
{
    return (i < Notes && i < 32) ? NoteLabel[i] : "";
}

static int noteIs(ULONG i, const char *label, ULONG value)
{
    return i < Notes && i < 32 && strcmp(NoteLabel[i], label) == 0 &&
           NoteValue[i] == value;
}

static void reset(void)
{
    ULONG i;

    memset(&Core, 0, sizeof(Core));
    memset(Devs, 0, sizeof(Devs));
    Core.Host = &HostToken;
    Core.Hc.Flags = XHCI_EXT_FLAG_STARTED | XHCI_EXT_FLAG_INITIALIZED;
    Core.Hc.Tol.Clock = 77;
    Core.Hc.RecoveryAttempts = 3;
    Core.Left.Owed = XHCI_LEFT_CLEAR;
    LockHeld = 0;
    LockFaults = 0;
    memset(Ev, 0, sizeof(Ev));
    EvCount = 0;
    Masks = MaskUnderLock = 0;
    MaskFailedThen = 99;
    Reports = ReportUnderLock = 0;
    ReportHost = NULL;
    ReportReason = 0;
    memset(&ReportPlace, 0xEE, sizeof(ReportPlace));
    ReportFailedThen = 99;
    ReportKept = 99;
    ReportCount = 99;
    VidPidCalls = VidPidUnderLock = 0;
    Notes = NotesUnlocked = 0;
    for (i = 0; i < 32; i++) {
        NoteLabel[i] = "";
        NoteValue[i] = 0;
    }
}

static void seat(ULONG slot, ULONG port, ULONG route)
{
    Devs[slot].Port = port;
    Devs[slot].Route = route;
    Core.SlotDevice[slot] = &Devs[slot];
}

static ULONG vidPidOf(ULONG slot)
{
    return 0x10000000UL | (Devs[slot].Route & 0xFFFFUL) |
           ((Devs[slot].Port & 0xFFUL) << 16);
}

/* ---- The cases ------------------------------------------------------ */

static void caseFirst(void)
{
    PXHCI_EXTENSION ext;
    const XHCI_RESET_REC *r;

    Case = "the first request";
    reset();
    ext = &Core.Hc;
    seat(2, 3, 0x0405);
    HcdSvcRequestResetWhy(ext, XHCI_WHY_CMD_KEPT, 2, 9, 0x1AB);
    CHECK(ext->ControllerFailed == 1, "the controller marked failed");
    CHECK(ext->RecoveryRequested == 1, "the recovery requested");
    CHECK(ext->ResetControllerCalls == 1, "the request counted");
    CHECK(Masks == 1 && MaskUnderLock == 1, "the interrupts masked once, inside the lock");
    CHECK(MaskFailedThen == 0, "masked before the controller is marked failed");
    CHECK(ext->Why.Counts[XHCI_WHY_CMD_KEPT] == 1, "counted by reason");
    CHECK(ext->Why.Kept == 1 && ext->Why.Next == 1, "kept in the ring");
    r = &ext->Why.Rec[0];
    CHECK(r->Reason == XHCI_WHY_CMD_KEPT, "the record's reason");
    CHECK(r->Extra == 0xAB, "the extra masked to a byte");
    CHECK(r->Slot == 2, "the record's slot");
    CHECK(r->RootPort == 3, "the root port from the device, not the argument");
    CHECK(r->Route == 0x0405, "the route from the device");
    CHECK(r->VidPid == vidPidOf(2), "the vendor and product the host read");
    CHECK(r->Clock == 77 && r->Recoveries == 3, "the clock and the recoveries before it");
    CHECK(Notes == 2, "two notes");
    CHECK(noteIs(0, "ctrl.failed.here", 1), "the note ctrl.failed.here, the call count");
    CHECK(noteIs(1, "ctrl.failed.why",
                 (XHCI_WHY_CMD_KEPT << 24) | (3UL << 16) | (2UL << 8) | 0xABUL),
          "the note ctrl.failed.why, reason, port, slot, extra");
    CHECK(Reports == 1, "the host told once");
    CHECK(ReportUnderLock == 0, "told with the lock let go");
    CHECK(ReportHost == (PVOID)&HostToken, "told on the core's host");
    CHECK(ReportReason == XHCI_WHY_CMD_KEPT, "told the reason");
    CHECK(ReportPlace.Slot == 2 && ReportPlace.RootPort == 3 &&
              ReportPlace.Route == 0x0405 && ReportPlace.VidPid == vidPidOf(2),
          "told the place");
    CHECK(ReportFailedThen == 1 && ReportKept == 1 && ReportCount == 1,
          "told after the latch and the record");
    CHECK(pos(EV_MASK) < pos(EV_REPORT) && count(EV_REPORT) == 1, "mask before notify");
    CHECK(Ev[EvCount - 1] == EV_REPORT, "the notice last");
    CHECK(VidPidCalls == 1 && VidPidUnderLock == 0, "the device's ids read once, with the lock held");
    CHECK(LockHeld == 0 && LockFaults == 0, "the lock balanced");
}

static void caseNotInitialized(void)
{
    PXHCI_EXTENSION ext;

    Case = "a controller not initialized";
    reset();
    ext = &Core.Hc;
    ext->Flags = XHCI_EXT_FLAG_STARTED;
    HcdSvcRequestResetWhy(ext, XHCI_WHY_HEALTH, 0, 5, 7);
    CHECK(Masks == 0, "not masked");
    CHECK(ext->ControllerFailed == 1 && ext->RecoveryRequested == 1, "latched all the same");
    CHECK(Reports == 1 && ext->Why.Kept == 1, "recorded and told");
    CHECK(ext->Why.Rec[0].RootPort == 5 && ext->Why.Rec[0].Slot == 0,
          "slot 0 names only the port");
    CHECK(Notes == 2 && noteIs(0, "ctrl.failed.here", 1), "both notes");
}

static void caseAlreadyFailed(void)
{
    PXHCI_EXTENSION ext;

    Case = "a request when the controller has failed";
    reset();
    ext = &Core.Hc;
    HcdSvcRequestResetWhy(ext, XHCI_WHY_HEALTH, 0, 1, 2);
    ext->RecoveryRequested = 0;
    Masks = 0;
    Notes = 0;
    Reports = 0;
    HcdSvcRequestResetWhy(ext, XHCI_WHY_EVENT_RING, 0, 4, 9);
    CHECK(ext->ResetControllerCalls == 2, "counted");
    CHECK(Masks == 0, "not masked again");
    CHECK(ext->RecoveryRequested == 0, "no new request for the recovery");
    CHECK(ext->Why.Counts[XHCI_WHY_EVENT_RING] == 1, "counted by reason");
    CHECK(ext->Why.Kept == 1 && ext->Why.Rec[0].Reason == XHCI_WHY_HEALTH,
          "not kept in the ring: the first request's record stays");
    CHECK(Notes == 0, "no note");
    CHECK(Reports == 1 && ReportReason == XHCI_WHY_EVENT_RING, "the host told again");
    CHECK(ReportPlace.RootPort == 4, "with its own place");
    CHECK(LockFaults == 0, "the lock balanced");
}

static void casePlace(void)
{
    PXHCI_EXTENSION ext;

    Case = "the place";
    reset();
    ext = &Core.Hc;
    seat(0, 9, 0x55);                   /* a record at slot 0 is never read */
    HcdSvcRequestResetWhy(ext, XHCI_WHY_HEALTH, 0, 0x1234, 0);
    CHECK(ReportPlace.Slot == 0 && ReportPlace.RootPort == 0x34 &&
              ReportPlace.Route == 0 && ReportPlace.VidPid == 0,
          "slot 0: only the port, masked to a byte");
    CHECK(VidPidCalls == 0, "no device read for slot 0");

    reset();
    ext = &Core.Hc;
    seat(1, 6, 0x11);
    HcdSvcRequestResetWhy(ext, XHCI_WHY_HEALTH, XHCI_MAX_SLOTS + 1, 8, 0);
    CHECK(ReportPlace.Slot == 0 && ReportPlace.RootPort == 8, "a slot past the last: only the port");
    CHECK(VidPidCalls == 0, "no device read");

    reset();
    ext = &Core.Hc;
    HcdSvcRequestResetWhy(ext, XHCI_WHY_HEALTH, XHCI_MAX_SLOTS, 8, 0);
    CHECK(ReportPlace.Slot == XHCI_MAX_SLOTS && ReportPlace.RootPort == 8 &&
              ReportPlace.Route == 0 && ReportPlace.VidPid == 0,
          "the last slot, free: the slot and the port");

    reset();
    ext = &Core.Hc;
    HcdSvcRequestResetWhy(ext, XHCI_WHY_HEALTH, 3, 7, 0);
    CHECK(ReportPlace.Slot == 3 && ReportPlace.RootPort == 7 && VidPidCalls == 0,
          "a free slot: the slot and the port, no device read");

    reset();
    ext = &Core.Hc;
    seat(XHCI_MAX_SLOTS, 0x1F2, 0x000ABCDEUL);
    HcdSvcRequestResetWhy(ext, XHCI_WHY_HEALTH, XHCI_MAX_SLOTS, 1, 0x155);
    CHECK(ReportPlace.Slot == XHCI_MAX_SLOTS, "the last slot with a device");
    CHECK(ReportPlace.RootPort == 0xF2, "the device's port masked to a byte");
    CHECK(ReportPlace.Route == 0x000ABCDEUL, "its route");
    CHECK(ReportPlace.VidPid == vidPidOf(XHCI_MAX_SLOTS), "its ids");
    CHECK(ext->Why.Rec[0].Extra == 0x55, "the extra's high bits dropped in the ring");
}

static void casePlaced(void)
{
    PXHCI_EXTENSION ext;
    XHCI_RESET_REC place;

    Case = "the placed form";
    reset();
    ext = &Core.Hc;
    seat(1, 6, 0x11);
    memset(&place, 0, sizeof(place));
    place.Slot = 9;
    place.RootPort = 0x42;
    place.Route = 0x7777;
    place.VidPid = 0xABCD1234UL;
    HcdSvcRequestResetPlaced(ext, XHCI_WHY_ENGINE_DIVERGED, 5, &place);
    CHECK(Reports == 1 && ReportReason == XHCI_WHY_ENGINE_DIVERGED, "told");
    CHECK(ReportPlace.Slot == 9 && ReportPlace.RootPort == 0x42 &&
              ReportPlace.Route == 0x7777 && ReportPlace.VidPid == 0xABCD1234UL,
          "the place given is the one told");
    CHECK(ext->Why.Rec[0].Slot == 9 && ext->Why.Rec[0].VidPid == 0xABCD1234UL &&
              ext->Why.Rec[0].RootPort == 0x42 && ext->Why.Rec[0].Route == 0x7777,
          "and the one recorded");
    CHECK(VidPidCalls == 0, "no device read");
    CHECK(Masks == 1 && ext->ControllerFailed == 1, "latched as ever");

    reset();
    ext = &Core.Hc;
    seat(1, 6, 0x11);
    HcdSvcRequestResetPlaced(ext, XHCI_WHY_ENGINE_DIVERGED, 5, NULL);
    CHECK(Reports == 1, "told");
    CHECK(ReportPlace.Slot == 0 && ReportPlace.RootPort == 0 && ReportPlace.Route == 0 &&
              ReportPlace.VidPid == 0,
          "no place given: all zero");
    CHECK(ext->Why.Rec[0].Extra == 5, "the extra kept");
}

static void caseLeftDebt(void)
{
    PXHCI_EXTENSION ext;
    XHCI_RESET_REC place;
    ULONG i;
    ULONG extra;
    XHCI_RESET_REC got;

    Case = "a request while a left command's debt stands";
    reset();
    ext = &Core.Hc;
    seat(2, 3, 0x0405);
    Core.Left.Owed = XHCI_LEFT_OWED;
    HcdSvcRequestResetWhy(ext, XHCI_WHY_DISABLE_SLOT, 2, 9, 0x31);
    CHECK(ext->ControllerFailed == 0 && ext->RecoveryRequested == 0, "nothing latched");
    CHECK(ext->ResetControllerCalls == 0, "nothing counted as a call");
    CHECK(Masks == 0 && Reports == 0, "not masked, the host not told");
    CHECK(ext->Why.Kept == 0 && ext->Why.Counts[XHCI_WHY_DISABLE_SLOT] == 0, "nothing recorded");
    CHECK(Core.Left.Deferred == XHCI_WHY_DISABLE_SLOT && Core.Left.DeferredExtra == 0x31,
          "the reason and extra kept in the debt");
    CHECK(Core.Left.DeferredCount == 1, "counted");
    CHECK(Core.Left.DeferredAt.Slot == 2 && Core.Left.DeferredAt.RootPort == 3 &&
              Core.Left.DeferredAt.Route == 0x0405 && Core.Left.DeferredAt.VidPid == vidPidOf(2),
          "its place read when it was made");
    CHECK(ext->Tol.Stats.ResetLeftSuppressed == 1, "the suppression counted");
    CHECK(Notes == 1 && noteIs(0, "ctrl.reset.left",
                               (XHCI_WHY_DISABLE_SLOT << 24) | (2UL << 16) | 0x31UL),
          "noted: reason, slot, extra");
    CHECK(NotesUnlocked == 0 && LockHeld == 0 && LockFaults == 0, "inside the lock, balanced");

    /* a second request: counted, the first one's reason kept */
    HcdSvcRequestResetWhy(ext, XHCI_WHY_PORTSC_DEAD, 0, 1, 0);
    CHECK(Core.Left.Deferred == XHCI_WHY_DISABLE_SLOT && Core.Left.DeferredCount == 2,
          "later ones counted, the first kept");
    CHECK(ext->Tol.Stats.ResetLeftSuppressed == 2 && Notes == 2, "noted again");
    /* the notes are bounded */
    for (i = 0; i < 10; i++) {
        HcdSvcRequestResetWhy(ext, XHCI_WHY_PORTSC_DEAD, 0, 1, 0);
    }
    CHECK(ext->Tol.Stats.ResetLeftSuppressed == 12, "every suppression counted");
    CHECK(Notes == XHCI_NOTE_ESCALATIONS, "noted for the first XHCI_NOTE_ESCALATIONS only");
    CHECK(strcmp(noteAt(XHCI_NOTE_ESCALATIONS - 1), "ctrl.reset.left") == 0, "the label");

    /* a reason that reports the controller goes ahead */
    reset();
    ext = &Core.Hc;
    Core.Left.Owed = XHCI_LEFT_SETTLING;
    HcdSvcRequestResetWhy(ext, XHCI_WHY_HEALTH, 0, 1, 0);
    CHECK(ext->ControllerFailed == 1 && Reports == 1, "a reason that is not the thread's goes ahead");
    CHECK(Core.Left.Deferred == 0 && ext->Tol.Stats.ResetLeftSuppressed == 0, "nothing deferred");

    /* the placed form defers with the place given */
    reset();
    ext = &Core.Hc;
    seat(1, 6, 0x11);
    Core.Left.Owed = XHCI_LEFT_OWED;
    memset(&place, 0, sizeof(place));
    place.Slot = 9;
    place.RootPort = 0x42;
    place.Route = 0x7777;
    place.VidPid = 0xABCD1234UL;
    HcdSvcRequestResetPlaced(ext, XHCI_WHY_SLOT_ID, 6, &place);
    CHECK(Reports == 0 && ext->ControllerFailed == 0, "deferred");
    extra = 0;
    CHECK(XhciLeftDebtTakeDeferred(&Core.Left, &extra, &got) == XHCI_WHY_SLOT_ID, "the deferred reason");
    CHECK(extra == 6 && got.Slot == 9 && got.RootPort == 0x42 && got.Route == 0x7777 &&
              got.VidPid == 0xABCD1234UL,
          "its extra and the place given");
    CHECK(Notes == 1 && noteIs(0, "ctrl.reset.left", (XHCI_WHY_SLOT_ID << 24) | 6UL),
          "noted with the slot 0 of the placed form");

    /* the debt clear: not deferred */
    reset();
    ext = &Core.Hc;
    HcdSvcRequestResetWhy(ext, XHCI_WHY_DISABLE_SLOT, 0, 1, 0);
    CHECK(ext->ControllerFailed == 1 && Reports == 1 && Core.Left.DeferredCount == 0,
          "no debt: the request goes ahead");
}

static void caseNull(void)
{
    Case = "no extension";
    reset();
    HcdSvcRequestResetWhy(NULL, XHCI_WHY_HEALTH, 1, 1, 1);
    HcdSvcRequestResetPlaced(NULL, XHCI_WHY_HEALTH, 1, NULL);
    CHECK(Reports == 0 && Masks == 0 && Notes == 0 && LockFaults == 0 && EvCount == 0,
          "nothing done");
}

static void caseEntries(void)
{
    PXHCI_EXTENSION ext;
    XHCI_RESET_REC place;

    Case = "the record, stage and place entries";
    reset();
    ext = &Core.Hc;
    seat(2, 3, 0x0405);
    LockHeld = 1;
    HcdSvcRecordWhyLocked(ext, XHCI_WHY_EP0_LATE, 2, 9, 0x1FF, 1);
    LockHeld = 0;
    CHECK(ext->Why.Counts[XHCI_WHY_EP0_LATE] == 1, "the record entry counts");
    CHECK(ext->Why.Kept == 1 && ext->Why.Rec[0].Reason == XHCI_WHY_EP0_LATE &&
              ext->Why.Rec[0].Slot == 2 && ext->Why.Rec[0].RootPort == 3 &&
              ext->Why.Rec[0].Extra == 0xFF,
          "kept when it begins, with the slot's place");
    CHECK(ext->ControllerFailed == 0 && Reports == 0 && Masks == 0, "and does nothing else");
    CHECK(Notes == 1 && noteIs(0, "ctrl.failed.why",
                               (XHCI_WHY_EP0_LATE << 24) | (3UL << 16) | (2UL << 8) | 0xFFUL),
          "the note");
    LockHeld = 1;
    HcdSvcRecordWhyLocked(ext, XHCI_WHY_EP0_LATE, 2, 9, 0x1FF, 0);
    LockHeld = 0;
    CHECK(ext->Why.Counts[XHCI_WHY_EP0_LATE] == 2 && ext->Why.Kept == 1, "counted, not kept when it does not begin");
    CHECK(Notes == 1, "no second note");

    reset();
    ext = &Core.Hc;
    seat(2, 3, 0x0405);
    LockHeld = 1;
    HcdSvcWhyStageLocked(ext, XHCI_WHY_XFER_FATAL, 2, 0x44);
    LockHeld = 0;
    CHECK(ext->Why.Staged == XHCI_WHY_XFER_FATAL && ext->Why.StagedExtra == 0x44,
          "the stage entry stages the reason");
    CHECK(ext->Why.StagedSlot == 2 && ext->Why.StagedPort == 3 &&
              ext->Why.StagedRoute == 0x0405 && ext->Why.StagedVidPid == vidPidOf(2),
          "with the device of the slot copied at once");
    seat(2, 8, 0x99);
    CHECK(ext->Why.StagedPort == 3 && ext->Why.StagedRoute == 0x0405,
          "a later holder of the slot changes nothing");

    reset();
    ext = &Core.Hc;
    seat(2, 3, 0x0405);
    LockHeld = 1;
    HcdSvcWhyStageLocked(ext, XHCI_WHY_XFER_FATAL, 0, 0x44);
    LockHeld = 0;
    CHECK(ext->Why.Staged == XHCI_WHY_XFER_FATAL && ext->Why.StagedSlot == 0 &&
              ext->Why.StagedPort == 0 && ext->Why.StagedRoute == 0 &&
              ext->Why.StagedVidPid == 0,
          "an event matched to none stages no device");
    CHECK(VidPidCalls == 0, "no device read");

    reset();
    ext = &Core.Hc;
    seat(2, 3, 0x0405);
    memset(&place, 0xEE, sizeof(place));
    LockHeld = 1;
    HcdSvcWhyPlaceLocked(ext, 2, &place);
    LockHeld = 0;
    CHECK(place.Slot == 2 && place.RootPort == 3 && place.Route == 0x0405 &&
              place.VidPid == vidPidOf(2),
          "the place entry reads a slot's place");
    LockHeld = 1;
    HcdSvcWhyPlaceLocked(ext, 0, &place);
    LockHeld = 0;
    CHECK(place.Slot == 0 && place.RootPort == 0 && place.Route == 0 && place.VidPid == 0,
          "slot 0: all zero, the port 0");
}

/* Context: deferred or work, lock held. The command engine is faked
 * here so the reset transition can be exercised with competing evidence. */
ULONG XhciCommandRecoveryOpenLocked(PXHCI_EXTENSION ext)
{
    CHECK(LockHeld, "reset rechecks admission under lock");
    return !ext->ControllerFailed && !ext->RemovedLatch &&
           !ext->CommandHalted && (ext->Flags & XHCI_EXT_FLAG_INITIALIZED);
}

ULONG XhciCommandKeyMatchesLocked(PXHCI_EXTENSION ext,
                                  const XHCI_COMMAND_KEY *key)
{
    CHECK(LockHeld, "reset rechecks identity under lock");
    return key->Epoch == ext->StartEpoch &&
           key->Generation == ext->CommandGeneration &&
           key->PA == ext->CommandKey.PA;
}

static PXHCI_EXTENSION commandClaim(XHCI_COMMAND_RESET *claim, ULONG reason)
{
    PXHCI_EXTENSION ext;

    reset();
    ext = &Core.Hc;
    memset(claim, 0, sizeof(*claim));
    ext->Flags |= XHCI_EXT_FLAG_INITIALIZED;
    ext->StartEpoch = 1;
    ext->CommandGeneration = 5;
    ext->CommandKey.Epoch = 1;
    ext->CommandKey.Generation = 5;
    ext->CommandKey.PA = 0x1500;
    ext->CommandState = XHCI_CMD_STATE_ABORTING;
    claim->Key = ext->CommandKey;
    claim->Reason = reason;
    claim->Place.Slot = 2;
    claim->Place.RootPort = 3;
    claim->Extra = XHCI_TRB_TYPE_STOP_EP;
    claim->Isolated = 1;
    return ext;
}

static void caseCommandClaims(void)
{
    PXHCI_EXTENSION ext;
    XHCI_COMMAND_RESET claim;
    XHCI_RESET_REC saved;
    ULONG reason;
    ULONG extra;
    ULONG i;

    Case = "command claim: stop versus own completion";
    ext = commandClaim(&claim, XHCI_WHY_HEALTH);
    ext->CommandState = XHCI_CMD_STATE_IDLE;
    CHECK(!HcdSvcRequestCommandReset(ext, &claim) && !Reports,
          "Ring Stopped before commit defeats a stuck claim");
    ext->CommandState = XHCI_CMD_STATE_ABORTING;
    Core.CmdDonePA = claim.Key.PA;
    CHECK(HcdSvcRequestCommandReset(ext, &claim) && Reports == 1,
          "own completion leaves a stuck claim eligible with Ring Stopped owed");
    ext->CommandState = XHCI_CMD_STATE_IDLE;
    claim.Reason = XHCI_WHY_ENGINE_ABORT_STUCK;
    CHECK(!HcdSvcRequestCommandReset(ext, &claim) && Reports == 1 &&
          ext->RecoveryRequested, "late stop and competing claim leave one reset");

    Case = "command claim: waiter joins during age handoff";
    ext = commandClaim(&claim, XHCI_WHY_HEALTH);
    ext->CommandAbortOrigin = XHCI_ABORT_AGE;
    ext->CommandAbortAt = 0xFFFFF000UL;
    ext->CommandAgeEscalated = 1;
    ext->CommandWaitWindow = 1;
    Now = ext->CommandAbortAt + HCD_COMMAND_ABORT_WINDOW_MS - 1UL;
    CHECK(!HcdSvcRequestCommandReset(ext, &claim) && !Reports &&
          !ext->CommandAgeEscalated, "a joined waiter postpones and reopens age nomination");
    Now++;
    CHECK(HcdSvcRequestCommandReset(ext, &claim) && Reports == 1,
          "the age claim can commit at the waiter's deadline");

    Case = "command claim: late verdicts";
    ext = commandClaim(&claim, XHCI_WHY_CMD_NO_VERDICT);
    Core.CmdDonePA = claim.Key.PA;
    CHECK(!HcdSvcRequestCommandReset(ext, &claim), "late own completion wins");
    Core.CmdDonePA = 0;
    Core.CmdWaitLeave = 1;
    CHECK(!HcdSvcRequestCommandReset(ext, &claim), "late route leave wins");
    Core.CmdWaitLeave = 0;
    XhciCmdAbortSet(&Core.CmdAbort, claim.Key.PA, claim.Key.Generation, 1);
    CHECK(!HcdSvcRequestCommandReset(ext, &claim), "late clean abort wins");
    ext->CommandState = XHCI_CMD_STATE_IDLE;
    claim.Reason = XHCI_WHY_CMD_KEPT;
    CHECK(HcdSvcRequestCommandReset(ext, &claim) && Reports == 1 &&
          ReportReason == XHCI_WHY_CMD_KEPT, "Stop Endpoint reset survives Ring Stopped");

    Case = "command claim: invalidation and halt";
    ext = commandClaim(&claim, XHCI_WHY_CMD_NO_VERDICT);
    ext->CommandGeneration++;
    CHECK(!HcdSvcRequestCommandReset(ext, &claim), "generation invalidation wins");
    ext->CommandGeneration--;
    ext->StartEpoch++;
    CHECK(!HcdSvcRequestCommandReset(ext, &claim), "epoch invalidation wins");
    ext->StartEpoch--;
    ext->Flags &= ~XHCI_EXT_FLAG_INITIALIZED;
    CHECK(!HcdSvcRequestCommandReset(ext, &claim), "quiesce closes admission");
    ext->Flags |= XHCI_EXT_FLAG_INITIALIZED;
    ext->CommandHalted = 1;
    CHECK(!HcdSvcRequestCommandReset(ext, &claim) && !Reports,
          "explicit halt closes admission");

    Case = "command claim: left debt";
    ext = commandClaim(&claim, XHCI_WHY_CMD_NO_VERDICT);
    Core.Left.Owed = XHCI_LEFT_SETTLING;
    CHECK(HcdSvcRequestCommandReset(ext, &claim), "waiter records its obligation");
    CHECK(HcdSvcRequestCommandReset(ext, &claim) && Core.Left.DeferredCount == 1,
          "the same command records its obligation once");
    CHECK(!Reports && !ext->RecoveryRequested && Core.Left.DeferredAt.Slot == 2,
          "the place is saved and recovery stays uncommitted");
    Core.Left.Owed = XHCI_LEFT_CLEAR;
    reason = XhciLeftDebtTakeDeferred(&Core.Left, &extra, &saved);
    ext->CommandGeneration++;
    HcdSvcRequestSettledCommandReset(ext, reason, extra, &saved);
    CHECK(Reports == 1 && ReportReason == XHCI_WHY_CMD_NO_VERDICT &&
          ReportPlace.RootPort == 3, "settlement delivers the original place once");
    CHECK(!XhciLeftDebtTakeDeferred(&Core.Left, &extra, &saved),
          "settlement has consumed the saved request");

    for (i = 0; i < 2; i++) {
        ext = commandClaim(&claim, XHCI_WHY_CMD_NO_VERDICT);
        Core.Left.Owed = XHCI_LEFT_SETTLING;
        CHECK(HcdSvcRequestCommandReset(ext, &claim), "waiter records its obligation");
        claim.Reason = i ? XHCI_WHY_ENGINE_ABORT_STUCK : XHCI_WHY_HEALTH;
        CHECK(HcdSvcRequestCommandReset(ext, &claim) && Reports == 1 &&
              ReportReason == claim.Reason, "stuck-ring reset bypasses debt");
        saved = Core.Left.DeferredAt;
        HcdSvcRequestSettledCommandReset(ext, saved.Reason, saved.Extra, &saved);
        CHECK(Reports == 1, "an age or watchdog commit cancels settlement's handoff");
        XhciLeftDebtHcrst(&Core.Left);
        CHECK(!XhciLeftDebtTakeDeferred(&Core.Left, &extra, &saved),
              "HCRST discharges the waiter obligation");
    }
}

int main(void)
{
    caseFirst();
    caseNotInitialized();
    caseAlreadyFailed();
    casePlace();
    casePlaced();
    caseLeftDebt();
    caseNull();
    caseEntries();
    caseCommandClaims();
    printf("test_xhci_reset: %d checks, %d failure(s)\n", Checks, Fails);
    return Fails ? 1 : 0;
}
