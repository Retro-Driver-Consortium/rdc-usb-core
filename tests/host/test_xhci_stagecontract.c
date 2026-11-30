/*
 * Record 0081: typed options, snapshots and reserved-window accounting.
 * Exercise both release and test-build policy.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif
#include "../../src/xhci/xhci_core.h"
#include "../../src/xhci/xhci_staging.h"
#include "../../src/xhci/xhci_enumctl.h"
#include "../../src/include/rdcuxhc.h"

static XHCI_CORE Core;
static int CtlToken;
static int HostToken;
static ULONG Held, Locks, Unlocks, Overlap;
static ULONG CtlHeld, CtlLocks, CtlUnlocks, NestedLocks;
static RDCU_U32 BudgetAtUnlock, MapsAtUnlock, RetryAtUnlock;
static RDCU_U32 OtherReservation;
static int Checks, Failures;

#define CTL ((RDCU_CTL *)&CtlToken)
#define HOST ((RDCU_HOST *)&HostToken)
#define CHECK(expr) do { \
    Checks++; \
    if (!(expr)) { printf("FAIL at line %d: %s\n", __LINE__, #expr); Failures++; } \
} while (0)

/* Context: deferred or work, no lock held. Resolve only the fake handle. */
PXHCI_CORE RdcuXhciCore(RDCU_CTL *ctl)
{
    return ctl == CTL ? &Core : NULL;
}

/* Context: work, no lock held on entry. */
void XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *word)
{
    if (ext != &Core.Hc || CtlHeld || Held) {
        Overlap++;
    }
    CtlHeld = 1;
    CtlLocks++;
    *word = 9;
}

/* Context: work, controller lock held. */
void XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD word)
{
    if (ext != &Core.Hc || !CtlHeld || Held || word != 9) {
        Overlap++;
    }
    CtlHeld = 0;
    CtlUnlocks++;
}

/* Context: work, no lock held. */
void XhciLogNote(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)label;
    if (ext != &Core.Hc || CtlHeld || Held || value != Core.Staging) {
        Overlap++;
    }
}

/* Context: deferred or work, no lock held on entry. */
RDCU_TOKEN RdcuSvcStageLock(RDCU_HOST *host)
{
    if (Held || host != HOST) {
        Overlap++;
    }
    /* A competing reservation can take the last failure while this
     * caller is waiting for the lock. */
    if (OtherReservation) {
        Core.StageMapInject--;
        OtherReservation = 0;
    }
    Held = 1;
    Locks++;
    if (CtlHeld) {
        NestedLocks++;
    }
    return 5;
}

/* Context: deferred or work, staging lock held. */
void RdcuSvcStageUnlock(RDCU_HOST *host, RDCU_TOKEN token)
{
    if (!Held || host != HOST || token != 5) {
        Overlap++;
    }
    BudgetAtUnlock = Core.StageMapInject;
    MapsAtUnlock = Core.StageWindowMaps;
    RetryAtUnlock = Core.StageRetryMs;
    Held = 0;
    Unlocks++;
}

/* Context: test work, no lock held. */
static void testOptions(void)
{
    RDCU_XHCI_STAGE_OPTIONS options = {0};
    RDCU_XHCI_STAGE_SNAPSHOT out = {0};
    ULONG nested;

    options.Size = sizeof(options) - 1;
    CHECK(RdcuXhciStageConfigure(CTL, &options) == RDCU_E_PARAM);
    options.Size = sizeof(options);
    CHECK(RdcuXhciStageConfigure(NULL, &options) == RDCU_E_PARAM);
    CHECK(RdcuXhciStageConfigure(CTL, NULL) == RDCU_E_PARAM);
    options.StagePoolFound = 2;
    CHECK(RdcuXhciStageConfigure(CTL, &options) == RDCU_E_PARAM);
    options.StagePoolFound = 0;
    options.StagingFound = 2;
    CHECK(RdcuXhciStageConfigure(CTL, &options) == RDCU_E_PARAM);
    options.StagingFound = 0;
    options.WideFound = 2;
    CHECK(RdcuXhciStageConfigure(CTL, &options) == RDCU_E_PARAM);
    CHECK(CtlLocks == 0);
    options.WideFound = 0;
    options.StagingValue = 2;
    options.WideValue = 7;
    CHECK(RdcuXhciStageConfigure(CTL, &options) == RDCU_OK);
    CHECK(!Core.Staging && !Core.Hc.DmaStaging);
    CHECK(Core.Xpipe.Switch == 0xFFFFFFFFUL);
    options.StagingFound = 1;
    options.WideFound = 1;
    options.StagePoolFound = 1;
    options.StagePoolValue = 0xFEEDBEEFUL;
    options.CopyMapCapacity = 1;
    options.QemuFault = 0x80300009UL;
    CHECK(RdcuXhciStageConfigure(CTL, &options) == RDCU_OK);
    CHECK(Core.Staging && Core.Hc.DmaStaging && Core.Xpipe.Switch == 7);
    options.WideValue = 17;
    options.CopyMapCapacity = 0;
    options.QemuFault = 0;
    Core.Hc.DmaStaging = 0;
    Core.Xpipe.Switch = 0;
    XhciStageApplyStart(&Core);
    CHECK(Core.Staging && Core.Hc.DmaStaging && Core.Xpipe.Switch == 7);
    CHECK(Core.StageOptions.CopyMapCapacity == 1);
    CHECK(Core.StageOptions.QemuFault == 0x80300009UL);
    CHECK(RdcuXhciStageConfigure(CTL, &options) == RDCU_E_BUSY);
    CHECK(Core.StageOptions.QemuFault == 0x80300009UL);
    CHECK(!RdcuXhciStageDrainGap(CTL));
    Core.QemuDropLate = 1;
#if defined(XHCI_FLAVOUR_QEMU)
    CHECK(RdcuXhciStageDrainGap(CTL));
    Core.StageOptions.QemuFault &= ~HCD_STAGE_QEMU_DRAINGAP;
    CHECK(!RdcuXhciStageDrainGap(CTL));
#else
    CHECK(!RdcuXhciStageDrainGap(CTL));
#endif
    CHECK(!RdcuXhciStageDrainGap(NULL));
    Core.StageSlabCount = 7;
    Core.StageSlabsFree = 3;
    Core.StageSlabsShort = 2;
    Core.WidePoolsKept = 1;
    nested = NestedLocks;
    out.Size = sizeof(out) - 1;
    out.Staging = 99;
    CHECK(RdcuXhciStageSnapshot(CTL, &out) == RDCU_E_PARAM);
    CHECK(out.Size == sizeof(out) - 1 && out.Staging == 99);
    CHECK(NestedLocks == nested);
    out.Size = sizeof(out);
    CHECK(RdcuXhciStageSnapshot(NULL, &out) == RDCU_E_PARAM);
    CHECK(RdcuXhciStageSnapshot(CTL, NULL) == RDCU_E_PARAM);
    CHECK(RdcuXhciStageSnapshot(CTL, &out) == RDCU_OK);
    CHECK(NestedLocks == nested + 1);
    CHECK(out.Staging && out.StagePoolFound && out.StagePoolValue == 0xFEEDBEEFUL);
    CHECK(out.Slabs == 7 && out.FreeSlabs == 3 && out.ShortSlabs == 2);
    CHECK(out.WindowFailuresLeft == Core.StageMapInject);
    CHECK(out.WindowMaps == 8 && out.RetryMs == HCD_STAGE_RETRY_FIRST_MS);
    CHECK(out.WidePoolsKept == 1);
    XhciStageEnd(&Core);
    options.StagingValue = 0;
    CHECK(RdcuXhciStageConfigure(CTL, &options) == RDCU_OK);
    XhciStageApplyStart(&Core);
    CHECK(!Core.Staging && !Core.Hc.DmaStaging && Core.Xpipe.Switch == 17);
    CHECK(RdcuXhciStageConfigure(CTL, &options) == RDCU_E_BUSY);
    XhciStageEnd(&Core);
    CHECK(RdcuXhciStageSnapshot(CTL, &out) == RDCU_OK && out.WidePoolsKept == 1);
    CHECK(!Held && !CtlHeld && Overlap == 0);
    CHECK(CtlLocks == CtlUnlocks && Locks == Unlocks);
}

/* Context: test entry, no lock held. */
int main(void)
{
    Core.Host = (struct _HCD_CONTROLLER *)HOST;
    XhciStageInit(&Core);
    CHECK(Core.StageClosed && !Core.StageOwners && !Core.StageTimerSet);
    CHECK(IsListEmpty(&Core.StageQueue) && IsListEmpty(&Core.StageCopyQueue));
#if defined(XHCI_FLAVOUR_QEMU)
    CHECK(Core.StageOptions.QemuPool == HCD_STAGE_QEMU_POOL_NONE);
    CHECK(Core.StageHoldPoint == HCD_STAGE_HOLD_NONE &&
          Core.StageHoldPhase == HCD_STAGE_HOLD_IDLE && Core.StageHoldX == NULL);
#endif
    Core.StageMapInject = 1;
    Core.StageWindowMaps = 7;
    Core.StageRetryMs = 40;

    RdcuXhciStageMapObserved(CTL, 0);
    CHECK(Core.StageMapInject == 1 && Core.StageWindowMaps == 7);
    CHECK(Core.StageRetryMs == 40 && Locks == 0);

#if defined(XHCI_FLAVOUR_QEMU)
    /* Two reservations see one finite refusal before a real map is tried. */
    CHECK(RdcuXhciStageWindowPermit(CTL) == 0);
    CHECK(Core.StageMapInject == 0 && BudgetAtUnlock == 0 && Locks == 1);
    CHECK(RdcuXhciStageWindowPermit(CTL) == 1);
    CHECK(Locks == 2);

    Core.StageMapInject = 1;
    OtherReservation = 1;
    CHECK(RdcuXhciStageWindowPermit(CTL) == 1);
    CHECK(Core.StageMapInject == 0 && OtherReservation == 0 && Locks == 3);

    Core.StageMapInject = 255;
    CHECK(RdcuXhciStageWindowPermit(CTL) == 0);
    CHECK(RdcuXhciStageWindowPermit(CTL) == 0);
    CHECK(Core.StageMapInject == 255 && BudgetAtUnlock == 255 && Locks == 5);
#else
    CHECK(RdcuXhciStageWindowPermit(CTL) == 1);
    CHECK(Core.StageMapInject == 1 && Locks == 0);
#endif
    CHECK(Core.StageWindowMaps == 7 && Core.StageRetryMs == 40);

    RdcuXhciStageMapObserved(CTL, 1);
    CHECK(Core.StageWindowMaps == 8 && MapsAtUnlock == 8);
    CHECK(Core.StageRetryMs == HCD_STAGE_RETRY_FIRST_MS);
    CHECK(RetryAtUnlock == HCD_STAGE_RETRY_FIRST_MS);
    CHECK(BudgetAtUnlock == Core.StageMapInject);
    CHECK(RdcuXhciStageWindowPermit(NULL) == 1);
    RdcuXhciStageMapObserved(NULL, 1);
    CHECK(Core.StageWindowMaps == 8 && Core.StageRetryMs == HCD_STAGE_RETRY_FIRST_MS);
    CHECK(Overlap == 0 && Held == 0 && Locks == Unlocks);

    testOptions();

    printf("test_xhci_stagecontract: %d checks, %d failures\n", Checks, Failures);
    return Failures != 0;
}
