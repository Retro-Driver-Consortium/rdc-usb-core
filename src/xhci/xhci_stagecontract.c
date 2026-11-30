/*
 * xhci_stagecontract.c - the xHCI part's staging entries (record 0081).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "xhci_core.h"
#include "xhci_staging.h"
#include "xhci_dbg.h"
#include "xhci_hw.h"
#include "rdcuxhc.h"

#include "xhci_stage.h"
#include "xhci_enumctl.h"

/* Context: work; controller lock held, before staging opens. */
static void xhciStageApplyOptions(PXHCI_CORE hc)
{
    hc->Staging = XhciStagingOn(hc->StageOptions.StagingFound,
                               hc->StageOptions.StagingValue);
    hc->Hc.DmaStaging = hc->Staging;
    hc->Xpipe.Switch = hc->StageOptions.WideFound
                          ? hc->StageOptions.WideValue : 0xFFFFFFFFUL;
}

/* Context: work; no lock held; takes the controller lock. */
RDCU_STATUS RdcuXhciStageConfigure(RDCU_CTL *ctl,
                                   const RDCU_XHCI_STAGE_OPTIONS *options)
{
    PXHCI_CORE hc;
    XHCI_LOCK_WORD word;

    hc = RdcuXhciCore(ctl);
    if (hc == NULL || options == NULL || options->Size < sizeof(*options) ||
        options->StagePoolFound > 1 || options->StagingFound > 1 ||
        options->WideFound > 1) {
        return RDCU_E_PARAM;
    }
    XhciControllerLockAcquire(&hc->Hc, &word);
    if (hc->StageActive) {
        XhciControllerLockRelease(&hc->Hc, word);
        return RDCU_E_BUSY;
    }
    hc->StageOptions = *options;
    xhciStageApplyOptions(hc);
    XhciControllerLockRelease(&hc->Hc, word);
    return RDCU_OK;
}

/* Context: work; no lock held; takes controller then staging lock. */
RDCU_STATUS RdcuXhciStageSnapshot(RDCU_CTL *ctl,
                                  RDCU_XHCI_STAGE_SNAPSHOT *out)
{
    PXHCI_CORE hc;
    XHCI_LOCK_WORD word;
    RDCU_TOKEN token;
    RDCU_XHCI_STAGE_SNAPSHOT snapshot;

    hc = RdcuXhciCore(ctl);
    if (hc == NULL || out == NULL || out->Size < sizeof(*out)) {
        return RDCU_E_PARAM;
    }
    XhciControllerLockAcquire(&hc->Hc, &word);
    token = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
    snapshot.Size = sizeof(snapshot);
    snapshot.Staging = hc->Staging;
    snapshot.StagePoolFound = hc->StageOptions.StagePoolFound;
    snapshot.StagePoolValue = hc->StageOptions.StagePoolValue;
    snapshot.Slabs = hc->StageSlabCount;
    snapshot.FreeSlabs = hc->StageSlabsFree;
    snapshot.ShortSlabs = hc->StageSlabsShort;
    snapshot.WindowFailuresLeft = hc->StageMapInject;
    snapshot.WindowMaps = hc->StageWindowMaps;
    snapshot.RetryMs = hc->StageRetryMs;
    snapshot.WidePoolsKept = hc->WidePoolsKept;
    RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, token);
    XhciControllerLockRelease(&hc->Hc, word);
    *out = snapshot;
    return RDCU_OK;
}

/* Context: work; start after settings, before admission, no lock held. */
void XhciStageApplyStart(PXHCI_CORE hc)
{
    XHCI_LOCK_WORD word;

    XhciControllerLockAcquire(&hc->Hc, &word);
    hc->StageActive = 1;
    xhciStageApplyOptions(hc);
    XhciControllerLockRelease(&hc->Hc, word);
    XhciLogNote(&hc->Hc, "stage.switch", hc->Staging);
    XHCI_DBG_VALUE("hcd: RdcUsbDmaStaging, effective", hc->Staging);
}

/* Context: work; after release, no lock held. */
void XhciStageEnd(PXHCI_CORE hc)
{
    XHCI_LOCK_WORD word;

    XhciControllerLockAcquire(&hc->Hc, &word);
    hc->StageActive = 0;
    XhciControllerLockRelease(&hc->Hc, word);
}

/* Context: deferred or work, no lock held. The reservation belongs to the
 * caller. StageLock serializes the budget across reserved windows. */
RDCU_U32 RdcuXhciStageWindowPermit(RDCU_CTL *ctl)
{
#if defined(XHCI_FLAVOUR_QEMU)
    PXHCI_CORE hc;
    RDCU_HOST *host;
    RDCU_TOKEN token;
    RDCU_U32 permit;

    hc = RdcuXhciCore(ctl);
    if (hc == NULL) {
        return 1;
    }
    host = (RDCU_HOST *)hc->Host;
    token = RdcuSvcStageLock(host);
    permit = 1;
    if (hc->StageMapInject != 0) {
        if (hc->StageMapInject != 0xFFUL) {
            hc->StageMapInject--;
        }
        permit = 0;
    }
    RdcuSvcStageUnlock(host, token);
    return permit;
#else
    (VOID)ctl;
    return 1;
#endif
}

/* Context: deferred or work, no lock held. The staging lock also protects
 * the retry timer's backoff against a successful temporary map. */
void RdcuXhciStageMapObserved(RDCU_CTL *ctl, RDCU_U32 temporary)
{
    PXHCI_CORE hc;
    RDCU_HOST *host;
    RDCU_TOKEN token;

    if (temporary != 1) {
        return;
    }
    hc = RdcuXhciCore(ctl);
    if (hc == NULL) {
        return;
    }
    host = (RDCU_HOST *)hc->Host;
    token = RdcuSvcStageLock(host);
    hc->StageWindowMaps++;
    hc->StageRetryMs = HCD_STAGE_RETRY_FIRST_MS;
    RdcuSvcStageUnlock(host, token);
}

/* Context: work, no lock held; the controller is not published yet. */
void XhciStageInit(PXHCI_CORE hc)
{
    InitializeListHead(&hc->StageQueue);
    InitializeListHead(&hc->StageCopyQueue);
#if defined(XHCI_FLAVOUR_QEMU)
    hc->StageOptions.QemuPool = HCD_STAGE_QEMU_POOL_NONE;
    hc->StageHoldPoint = HCD_STAGE_HOLD_NONE;
    hc->StageHoldPhase = HCD_STAGE_HOLD_IDLE;
    hc->StageHoldX = NULL;
#endif
    hc->StageClosed = 1;
    hc->StageDeferredClosed = 1;
    hc->StageTimerSet = 0;
    hc->StageOwners = 0;
}

/* Context: work, no lock held. The late-drop word belongs to this
 * invalidation's work sequence; staging options are fixed until release. */
RDCU_BOOL RdcuXhciStageDrainGap(RDCU_CTL *ctl)
{
#if defined(XHCI_FLAVOUR_QEMU)
    PXHCI_CORE hc;

    hc = RdcuXhciCore(ctl);
    if (hc != NULL && hc->QemuDropLate &&
        (hc->StageOptions.QemuFault & HCD_STAGE_QEMU_DRAINGAP) != 0) {
        return RDCU_TRUE;
    }
#else
    (VOID)ctl;
#endif
    return RDCU_FALSE;
}
