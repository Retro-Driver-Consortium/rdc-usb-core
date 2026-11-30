/*
 * test_xhci_msg4ctl.c - mode-4 watchdog state, locking and PCI (record 0082).
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#include <stdio.h>
#include <string.h>
#include "xhci_msg4ctl.h"
#include "xhci_ctl.h"
#include "xhci_hw.h"
#include "../xhci98/test_harness.h"

static XHCI_CORE Core;
static struct _HCD_CONTROLLER { ULONG Watched; } Host;
static ULONG Held, Acquires, ReadCount, WriteCount, Notes, LastNote;
static ULONG ReadFails, WriteFails, PciId, StrandOnUnlock;
static USHORT PciCommand;

VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *saved)
{
    CHECK(ext == &Core.Hc && !Held, "take the controller lock once");
    Held = 1;
    Acquires++;
    *saved = 17;
}

VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD saved)
{
    ULONG lost;

    CHECK(ext == &Core.Hc && Held && saved == 17, "release the same hold");
    Held = 0;
    if (StrandOnUnlock) {
        /* A waiting producer acquires the lock just after the look returns it. */
        StrandOnUnlock = 0;
        Held = 1;
        HcdMsg4StrandedLocked(&Core, &lost);
        Held = 0;
    }
}

ULONG HcdMsg4WatchedLocked(struct _HCD_CONTROLLER *host)
{
    CHECK(host == &Host && Held, "watch admission under the controller lock");
    return host->Watched;
}

VOID XhciLogNoteLocked(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    CHECK(ext == &Core.Hc && Held && label != NULL, "note in controller hold");
    LastNote = value;
    Notes++;
}

VOID XhciLogNote(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    XHCI_LOCK_WORD saved;

    XhciControllerLockAcquire(ext, &saved);
    XhciLogNoteLocked(ext, label, value);
    XhciControllerLockRelease(ext, saved);
}

MPSTATUS XhciReadPciConfig(PXHCI_EXTENSION ext, ULONG offset, PVOID buffer,
                           ULONG length)
{
    CHECK(ext == &Core.Hc && !Held, "PCI read without a controller hold");
    ReadCount++;
    if (ReadFails == ReadCount) {
        return MP_STATUS_FAILURE;
    }
    if (offset == XHCI_PCI_COMMAND) {
        CHECK(length == sizeof(USHORT), "read Command at its width");
        *(PUSHORT)buffer = PciCommand;
    } else {
        CHECK(offset == XHCI_PCI_VENDOR_DEVICE && length == sizeof(ULONG),
              "read vendor/device identity at its width");
        *(PULONG)buffer = PciId;
    }
    return MP_STATUS_SUCCESS;
}

MPSTATUS XhciWritePciConfig(PXHCI_EXTENSION ext, ULONG offset, PVOID buffer,
                            ULONG length)
{
    CHECK(ext == &Core.Hc && !Held, "PCI write without a controller hold");
    CHECK(offset == XHCI_PCI_COMMAND && length == sizeof(USHORT),
          "write Command at its width");
    WriteCount++;
    if (WriteFails) {
        return MP_STATUS_FAILURE;
    }
    PciCommand = *(PUSHORT)buffer;
    return MP_STATUS_SUCCESS;
}

static void reset(void)
{
    memset(&Core, 0, sizeof(Core));
    Core.Host = &Host;
    Host.Watched = 0;
    Held = Acquires = ReadCount = WriteCount = Notes = LastNote = 0;
    ReadFails = WriteFails = StrandOnUnlock = 0;
    PciId = 0x12348086UL;
    PciCommand = 0x0007U;
}

static void judge_lifetime(void)
{
    XHCI_LOCK_WORD saved;
    ULONG i, lost, holds;

    reset();
    Core.Msg4JudgeGen = 15;
    Core.Msg4Judge.Tripped = 1;
    Core.Msg4Judge.Stranded = 8;
    Core.Msg4LookOwed = 1;
    Core.Hc.EventsTotal = 100;
    Core.Hc.InterruptsClaimed = 6;
    HcdMsg4JudgeFresh(&Core);
    CHECK(Acquires == 0 && Core.Msg4JudgeGen == 16 &&
          Core.Msg4JudgeEvents == 100 && Core.Msg4Judge.Claims == 0,
          "exclusive Fresh advances the generation and saves the event baseline");
    CHECK(HcdMsg4StrandedCount(&Core) == 0 && !Core.Msg4Judge.Tripped &&
          !HcdMsg4TakeLook(&Core, 0), "Fresh clears last lifetime's totals, trip and look");

    XhciControllerLockAcquire(&Core.Hc, &saved);
    holds = Acquires;
    Core.Hc.EventsTotal += 5;
    HcdMsg4JudgeResetLocked(&Core);
    CHECK(Acquires == holds && Held && Core.Msg4JudgeGen == 17 &&
          Core.Msg4Judge.Claims == 6 && Core.Msg4JudgeEvents == 105,
          "the No Op can reset without nesting its publication hold");
    Core.Hc.EventsTotal += 4;
    lost = 7;
    HcdMsg4DrainLocked(&Core, &lost);
    CHECK(lost == 0 && Core.Msg4JudgeEvents == 109 && Core.Msg4Judge.Run == 0,
          "unwatched drain advances only the baseline");
    Host.Watched = 1;
    HcdMsg4DrainLocked(&Core, &lost);
    CHECK(Core.Msg4Judge.Run == 0, "old events cannot be charged on re-admission");
    for (i = 0; i < 8; i++) {
        Core.Hc.Tol.Clock = 0xFFFFFFFFUL;
        Core.Hc.EventsTotal++;
        HcdMsg4DrainLocked(&Core, &lost);
        CHECK(Core.Msg4Judge.Run == i + 1, "one judge charge per event-bearing drain");
    }
    CHECK(lost == 0 && Core.Msg4Judge.DeadlineValid && Core.Msg4Judge.Deadline == 0,
          "eight drains arm a grace tick across wrap");
    HcdMsg4TickLocked(&Core, &lost);
    CHECK(lost == 0, "the grace tick has not elapsed");
    Core.Hc.Tol.Clock++;
    Host.Watched = 0;
    HcdMsg4TickLocked(&Core, &lost);
    CHECK(lost == 0, "unwatched expiry does not charge");
    Host.Watched = 1;
    Core.Hc.InterruptsClaimed++;
    HcdMsg4TickLocked(&Core, &lost);
    CHECK(lost == 0 && !Core.Msg4Judge.DeadlineValid, "a new claim wins at expiry");
    for (i = 0; i < 8; i++) {
        Core.Hc.EventsTotal++;
        HcdMsg4DrainLocked(&Core, &lost);
    }
    Core.Hc.Tol.Clock++;
    HcdMsg4TickLocked(&Core, &lost);
    CHECK(lost == 1 && Notes == 1 && LastNote == 8, "the elapsed grace trips once");
    HcdMsg4TickLocked(&Core, &lost);
    CHECK(lost == 0 && Notes == 1, "a second tick cannot trip again");
    HcdMsg4StrandedLocked(&Core, &lost);
    CHECK(lost == 0 && Core.Counters.Msg4Stranded == 1,
          "stranded still updates counters and look after a trip");
    XhciControllerLockRelease(&Core.Hc, saved);

    holds = Acquires;
    HcdMsg4JudgeRestart(&Core);
    CHECK(Acquires == holds + 1 && Core.Msg4JudgeGen == 18 &&
          Core.Msg4JudgeEvents == Core.Hc.EventsTotal &&
          Core.Msg4Judge.Claims == Core.Hc.InterruptsClaimed,
          "restart snapshots claims and events inside one controller hold");
    CHECK(HcdMsg4StrandedCount(&Core) == 1 && Core.Msg4Judge.Tripped &&
          Core.Msg4Judge.Run == 0 && !Core.Msg4Judge.DeadlineValid,
          "restart preserves the diagnostic total and trip, dropping the deadline");
    StrandOnUnlock = 1;
    CHECK(HcdMsg4TakeLook(&Core, 0) == 1, "the owed look survives restart and is immediate");
    CHECK(HcdMsg4TakeLook(&Core, 0) == 1, "an immediately following producer owes another look");
    CHECK(HcdMsg4TakeLook(&Core, 0) == 0, "the same look is consumed once");
    CHECK(HcdMsg4TakeLook(&Core, 1) == 1, "normal cadence works without an owed look");
    XhciControllerLockAcquire(&Core.Hc, &saved);
    HcdMsg4StrandedLocked(&Core, &lost);
    XhciControllerLockRelease(&Core.Hc, saved);
    CHECK(HcdMsg4TakeLook(&Core, 0) == 1, "a later notification survives the earlier take");
    CHECK_EQ(Held, 0, "observer locks are released");
}

static void pci_paths(void)
{
    reset();
    ReadFails = 1;
    HcdMsg4ClearBusMaster(&Core);
    CHECK(ReadCount == 1 && WriteCount == 0 && LastNote == 0xFFFFFFFFUL,
          "failed first Command read has no write or readback");
    ReadFails = 0;
    PciCommand = 0xFFFFU;
    HcdMsg4ClearBusMaster(&Core);
    CHECK(ReadCount == 2 && WriteCount == 0 && LastNote == 0xFFFFFFFFUL,
          "all-ones Command has no write or readback");

    PciCommand = 0x0007U;
    HcdMsg4ClearBusMaster(&Core);
    CHECK(ReadCount == 4 && WriteCount == 1 &&
          PciCommand == 0x0003U && LastNote == 0x0003UL,
          "only BME is cleared and the result is read back");
    WriteFails = 1;
    PciCommand = 0x0007U;
    HcdMsg4ClearBusMaster(&Core);
    CHECK(ReadCount == 6 && WriteCount == 2 && LastNote == 0x0007UL,
          "read back even after a failed write");
    ReadFails = 8;
    HcdMsg4ClearBusMaster(&Core);
    CHECK(ReadCount == 8 && WriteCount == 3 && LastNote == 0xFFFFUL,
          "failed readback keeps the existing 16-bit sentinel");

    CHECK(!XhciMsg4ConfigGone(&Core), "ordinary identity means present");
    PciId = 0xFFFFFFFFUL;
    ReadFails = 10;
    CHECK(!XhciMsg4ConfigGone(&Core), "failed identity read supplies no absence proof");
    CHECK(XhciMsg4ConfigGone(&Core), "successful all-ones read means gone");
    CHECK(ReadCount == 11 && WriteCount == 3 && !Held,
          "presence uses one read per call without writes or a retained lock");
}

int main(void)
{
    judge_lifetime();
    pci_paths();
    printf("test_xhci_msg4ctl: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
