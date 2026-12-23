/*
 * xadapt_life.c - fakes of the core's controller sequence that design
 * record 0061's step 3 reaches through the adapter's lifecycle, for
 * test_xhci_adapt.c (xadapt_life.h): the interrupt's claim and the event
 * drain (xhci_evt.c), the controller's initialization, interrupts and stop
 * (xhci_init.c, xhci_cmd.c), the flags' update and the health poll, the
 * frame sampler and the tolerance clock (xhci_ctltimers.c), staging's
 * drain, notes and close (xhci_staging.c), the retry's stop, the poller's
 * open, grant, peek, close, revoke, containment and pass (xhci_poller.c),
 * the enumeration's service, start, drop and leave bits (xhci_enumctl.c),
 * the quirks' start, write and publication (xhci_quirkctl.c), the DMA
 * retention (xhci_staging.c's HcdSvcDmaNotStopped: the pin, then the host
 * told), and, answering their defaults, the pure values the adapter's
 * start reads (the log's switches, the settle caps, staging's switch, the
 * strict checker, the command timeout, the Bulk-Only keep, the version
 * floor, the firmware's offset, the quirk lists, the
 * ring pool, the controller block's addresses). Step 3's second part adds
 * a model of USBCMD, USBSTS, IMAN and the USB Legacy Support capability,
 * the core's suspend and resume with their quirks, the left command's
 * debt after a restore, the retry's power mark, selective suspend's link
 * and the failure's record. Each counts its calls,
 * and those with a context of their own check it (LifeContextBad). The
 * core's stop and quiesce are also built here for the cancelled halt
 * cases, using this file's modeled registers and waits.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "fakehost.h"
#include <string.h>
#include "xadapt_life.h"
#include "xhci_hw.h"
#include "xhci_poller.h"
#include "xhci_enumctl.h"
#include "xhci_quirkctl.h"
#include "xhci_retryctl.h"
#include "xhci_staging.h"
#include "xhci_stage.h"
#include "xhci_log.h"
#include "xhci_bot.h"
#include "xhci_susp.h"
#include "hcd_svc.h"

BOOLEAN LifeIsrClaim;
MPSTATUS LifeInitAnswer;
/* Nonzero only for the halt timing cases. */
ULONG LifeTimedStop;
/* Record 0075: observed inside the controller start, before it succeeds. */
ULONG LifeRootAtInit;
/* Record 0108: the Bus Master Enable mark the start leaves for the
 * controller's initialization. */
ULONG LifeBmeAtInit;
ULONG LifeStopProven;
ULONG LifeRingPending;
ULONG LifeDrainPortEvent;
void (*LifeDrainHook)(PXHCI_EXTENSION ext);
void (*LifeStageHook)(PXHCI_CORE hc);
void (*LifeDropHook)(PXHCI_CORE hc);

ULONG LifeIsrs;
ULONG LifeWorkReaps;
ULONG LifeDrains;
ULONG LifeDrainRearm;
ULONG LifeInits;
USBPORT_RESOURCES LifeInitRes;
ULONG LifeCommandInits;
ULONG LifeEnables;
ULONG LifeDisables;
ULONG LifeStops;
ULONG LifeStopRemoved;
ULONG LifeFailClosed;
ULONG LifeDmaNotStopped;
ULONG LifeHealthPolls;
ULONG LifeFrameStarts;
ULONG LifeTolStarts;
ULONG LifeStageDrains;
ULONG LifeStageNotes;
ULONG LifeStageCloses;
ULONG LifeRetryStops;
ULONG LifePollContains;
ULONG LifeContainAnswer = 1;
ULONG LifePollOpens;
ULONG LifePollRole;
ULONG LifePollGrants;
ULONG LifePollPeeks;
ULONG LifePollCloses;
ULONG LifePollRevokes;
ULONG LifePollThreadPasses;
ULONG LifeEnumServices;
VOID (*LifeEnumHook)(PXHCI_CORE hc);
ULONG LifeEnumPowered;
ULONG LifeEnumInits;
ULONG LifeEnumDrops;
ULONG LifeLeave;
ULONG LifeQuirkBegins;
ULONG LifeQuirkAsm;
ULONG LifeQuirkReaders;
ULONG LifeQuirkReaderKnown;
ULONG LifeQuirkReaderIdentity;
PXHCI_CORE LifeQuirkReaderCore;
ULONG LifeQuirkPublishes;
ULONG LifeStrictStarts;
ULONG LifeTimeoutSet;
ULONG LifeContextBad;

static void LifeReset2(void);
static void lifeRegCheck(PXHCI_EXTENSION ext, int op);
static void lifeReadCount(void);

void LifeReset(void)
{
    LifeIsrClaim = FALSE;
    LifeInitAnswer = MP_STATUS_SUCCESS;
    LifeRootAtInit = 0;
    LifeBmeAtInit = 0xFFFFFFFFUL;
    LifeStopProven = 1;
    LifeRingPending = 0;
    LifeDrainPortEvent = 0;
    LifeDrainHook = 0;
    LifeStageHook = 0;
    LifeDropHook = 0;
    LifeIsrs = 0;
    LifeDrains = 0;
    LifeDrainRearm = 0xFFFFFFFFUL;
    LifeInits = 0;
    {
        PUCHAR p = (PUCHAR)&LifeInitRes;
        ULONG i;

        for (i = 0; i < sizeof(LifeInitRes); i++) {
            p[i] = 0;
        }
    }
    LifeCommandInits = 0;
    LifeEnables = 0;
    LifeDisables = 0;
    LifeStops = 0;
    LifeStopRemoved = 0;
    LifeFailClosed = 0;
    LifeDmaNotStopped = 0;
    LifeHealthPolls = 0;
    LifeFrameStarts = 0;
    LifeTolStarts = 0;
    LifeStageDrains = 0;
    LifeStageNotes = 0;
    LifeStageCloses = 0;
    LifeRetryStops = 0;
    LifePollOpens = 0;
    LifePollRole = 0;
    LifePollGrants = 0;
    LifePollPeeks = 0;
    LifePollCloses = 0;
    LifePollRevokes = 0;
    LifePollThreadPasses = 0;
    LifeEnumServices = 0;
    LifeEnumPowered = 0xFFFFFFFFUL;
    LifeEnumInits = 0;
    LifeEnumDrops = 0;
    LifeLeave = 0;
    LifeQuirkBegins = 0;
    LifeQuirkAsm = 0;
    LifeQuirkReaders = 0;
    LifeQuirkReaderKnown = LifeQuirkReaderIdentity = 0xFFFFFFFFUL;
    LifeQuirkReaderCore = NULL;
    LifeQuirkPublishes = 0;
    LifeStrictStarts = 0;
    LifeTimeoutSet = 0xFFFFFFFFUL;
    LifeContextBad = 0;
    LifeReset2();
}

static void lifeIn(int ctx)
{
    if (FhContext() != ctx) {
        LifeContextBad++;
    }
}

/* ---- The interrupt and the drain (xhci_evt.c) ------------------------ */

BOOLEAN XhciIsr(PXHCI_EXTENSION ext)
{
    (void)ext;
    lifeIn(FH_CTX_INTERRUPT);
    LifeIsrs++;
    return LifeIsrClaim;
}

VOID HcdCfgIsoReap(PXHCI_CORE hc, ULONG stopped)
{
    (void)hc;
    if (!stopped) {
        lifeIn(FH_CTX_WORK);
        LifeWorkReaps++;
    }
}

ULONG XhciEventDpc(PXHCI_EXTENSION ext, BOOLEAN enableInterrupts)
{
    lifeIn(FH_CTX_DEFERRED);
    LifeDrains++;
    LifeDrainRearm = enableInterrupts ? 1UL : 0UL;
    if (LifeDrainPortEvent) {
        XhciCoreFromExt(ext)->PortEvents++;
    }
    if (LifeDrainHook != 0) {
        LifeDrainHook(ext);
    }
    return 0;
}

ULONG XhciEventRingPending(const XHCI_EVENT_RING *ring)
{
    (void)ring;
    return LifeRingPending;
}

/* ---- The controller (xhci_init.c, xhci_cmd.c) ------------------------ */

VOID XhciCommandInit(PXHCI_EXTENSION ext)
{
    (void)ext;
    lifeIn(FH_CTX_WORK);
    LifeCommandInits++;
}

ULONG LifeEventVersion;
ULONG LifeEventFail;
ULONG LifeEventLogged;
int LifeEventDmaDelta;
int LifeEventAsks;                  /* DMA requests of the event ring step */
static ULONG LifeEventErdp;
static ULONG lifeProgramEventRing(PXHCI_EXTENSION ext);

/* The start's initialization: the resource packet kept; on success the
 * decode and the event ring as XhciInitController leaves them (HcInfo
 * good, INITIALIZED, the ring's base), so the drain's admission holds. */
/* Serialized controller startup, with no controller lock held. */
MPSTATUS XhciInitController(PXHCI_EXTENSION ext, PUSBPORT_RESOURCES resources)
{
    lifeIn(FH_CTX_WORK);
    LifeInits++;
    LifeRootAtInit = XhciCoreFromExt(ext)->RootHubStarted;
    LifeBmeAtInit = ext->BusMasterCleared;
    LifeInitRes = *resources;
    /* The take-over's record of the capability it found (xhci_init.c,
     * xhciBiosHandoff, before any failure after it): step 3's second
     * part. */
    ext->LegacyCapOffset = LifeInitLegacy;
    if (LifeInitLegacy != 0 && !LifeInitNoClaim) {
        /* The ownership write and the fake firmware's release (record 0073). */
        LifeLeg[0] = (LifeLeg[0] | XHCI_USBLEGSUP_OS_OWNED) & ~XHCI_USBLEGSUP_BIOS_OWNED;
    }
    if (LifeInitAnswer != MP_STATUS_SUCCESS) {
        ext->InitStep = 1;
        if (LifeTimedStop) {
            /* Fail after Run/Stop was set, so cleanup has a live halt to prove. */
            ext->HcInfoStatus = XHCI_HC_OK;
            ext->HcInfo.OperationalOffset = LifeOpOffset;
            ext->Flags |= XHCI_EXT_FLAG_RUNNING;
            LifeUsbCmd = XHCI_USBCMD_RS;
            LifeUsbSts = 0;
        }
        ext->InitStatus = LifeInitAnswer;
        return LifeInitAnswer;
    }
    ext->HcInfoStatus = XHCI_HC_OK;
    ext->HcInfo.OperationalOffset = LifeOpOffset;
    if (XhciCoreFromExt(ext)->PswHook != NULL &&
        (LifeInitLegacy == 0 || !LifeInitNoClaim)) {
        PXHCI_CORE hc = XhciCoreFromExt(ext);
        LifeUsbSts = XHCI_USBSTS_HCH;
        hc->PswOwed = 1;
        hc->PswSafe = 1;
        hc->PswStartStatus = hc->PswHook(hc->PswContext, XHCI_PSW_APPLY);
        if (hc->PswStartStatus == RDCU_E_GONE) {
            hc->PswOwed = 0;
            hc->PswGone = 1;
        }
        if (hc->PswStartStatus != RDCU_OK) {
            return MP_STATUS_HW_ERROR;
        }
        hc->PswSafe = 0;
        LifeUsbSts = 0;
    }
    ext->Flags |= XHCI_EXT_FLAG_INITIALIZED;
    ext->EventRing.Base = (PVOID)resources->StartVA;
    if (LifeEventVersion != 0) {
        static XHCI_TRB rejected[XHCI_EVENT_RING_ISO_TRBS];
        int live = FhDmaLive;
        ULONG status;

        ext->HcInfo.HciVersion = LifeEventVersion;
        ext->Layout.ErstOffset = 0;
        ext->Layout.ErstEntries = 1;
        ext->Layout.EventRingOffset = XHCI_PAGE_SIZE;
        ext->Layout.EventRingTrbs = XHCI_EVENT_RING_TRBS;
        if (LifeEventFail == 1) {
            FhDmaFailAt = 1;
        } else if (LifeEventFail == 2) {
            FhDmaGive(rejected, 0, sizeof(rejected));
        } else if (LifeEventFail == 3) {
            FhDmaForceNext = 0x10F000;
        } else if (LifeEventFail >= 4) {
            /* 6 to 8 refuse the 64 KiB block. 7 and 8 also reject the
             * 32 KiB one's address, across a 64 KiB line and zero. */
            FhDmaSizeLimit = LifeEventFail == 4 ? 16384UL :
                             LifeEventFail == 5 ? 4096UL : 32768UL;
            if (LifeEventFail == 7) {
                FhDmaForceNext = 0x10F000;
            } else if (LifeEventFail == 8) {
                FhDmaGive(rejected, 0, sizeof(rejected));
            }
        }
        FhDmaAskCount = 0;
        status = lifeProgramEventRing(ext);
        LifeEventAsks = FhDmaAskCount;
        FhDmaSizeLimit = 0;
        LifeEventDmaDelta = FhDmaLive - live;
        LifeEventLogged = strstr(FhLogLast, "using legacy queue grants") != NULL;
        if (status != XHCI_RING_OK) {
            return MP_STATUS_HW_ERROR;
        }
    }
    return MP_STATUS_SUCCESS;
}

VOID XhciEnableInterrupts(PXHCI_EXTENSION ext)
{
    lifeIn(FH_CTX_WORK);
    LifeEnables++;
    ext->Flags |= XHCI_EXT_FLAG_INTERRUPTS;
}

VOID XhciDisableInterrupts(PXHCI_EXTENSION ext)
{
    lifeIn(FH_CTX_WORK);
    LifeDisables++;
    ext->Flags &= ~XHCI_EXT_FLAG_INTERRUPTS;
}

ULONG LifeHaltDelay;
ULONG LifePortPassDelay;           /* PORTSC.PP read-back needs one delay */

ULONG LifeStopHaltCleared;
static ULONG lifeStopPortPowered, lifeStopPortWritten;
ULONG LifeModelXhciStopController(PXHCI_EXTENSION ext);

/* Context: serialized controller work, no controller lock held. */
static ULONG lifeHaltWait(PXHCI_EXTENSION ext)
{
    ULONG start = RdcuSvcClockMs(), i;

    LifeUsbCmd &= ~XHCI_USBCMD_RS;
    for (i = 0; i < 500; i++)
        RdcuSvcStall(20);
    for (i = 0; i < 3; i++) {
        HcdSvcWaitMs(ext, 10);
        if (LifeHaltDelay && RdcuSvcClockMs() - start >= LifeHaltDelay) {
            LifeUsbSts = XHCI_USBSTS_HCH;
            return 1;
        }
    }
    return 0;
}

/* Context: serialized stop work, with no controller lock. */
ULONG XhciStopController(PXHCI_EXTENSION ext)
{
    lifeIn(FH_CTX_WORK);
    LifeStops++;
    /* Whether the removed latch was already set (design record 0070). */
    LifeStopRemoved = ext->RemovedLatch;
    if (LifeTimedStop && (ext->Flags & XHCI_EXT_FLAG_RUNNING)) {
        LifeStopHaltCleared = 0;
        lifeStopPortPowered = LifePortPassDelay;
        lifeStopPortWritten = 0;
        return LifeModelXhciStopController(ext);
    }
    if (XhciCoreFromExt(ext)->PswOwed && LifeStopProven) {
        LifeUsbSts = XHCI_USBSTS_HCH;
        LifeUsbCmd = 0;
    }
    return LifeStopProven;
}

/* Context: serialized shutdown work. */
ULONG XhciQuiesceController(PXHCI_EXTENSION ext)
{
    return XhciStopController(ext);
}

/* The DMA retention as the core makes it (xhci_staging.c): the pin, then
 * the host told; and the stop's fail-closed path reaching it. */
VOID HcdSvcDmaNotStopped(PXHCI_EXTENSION ext)
{
    PXHCI_CORE hc;

    hc = XhciCoreFromExt(ext);
    LifeDmaNotStopped++;
    hc->CommonBufferPinned = 1;
    RdcuSvcDmaKeep((RDCU_HOST *)hc->Host);
}

VOID XhciFailClosedDma(PXHCI_EXTENSION ext)
{
    LifeFailClosed++;
    HcdSvcDmaNotStopped(ext);
}

ULONG XhciControllerUpdateFlags(PXHCI_EXTENSION ext, ULONG clearMask,
                                ULONG setMask)
{
    ULONG old;

    old = ext->Flags;
    ext->Flags = (old & ~clearMask) | setMask;
    return old;
}

/* An operational register read, the pre-pass's containment reading
 * USBSTS: a controller that answers, never all ones unless the suite sets
 * LifeAllOnes; USBCMD and USBSTS from the model (step 3's second part),
 * both 0 after LifeReset. */
ULONG XhciReadOp(PXHCI_EXTENSION ext, ULONG opOffset)
{
    lifeRegCheck(ext, 1);
    lifeReadCount();
    if (LifeAllOnes) {
        return 0xFFFFFFFFUL;
    }
    if (opOffset == XHCI_OP_USBCMD) {
        return LifeUsbCmd;
    }
    if (opOffset == XHCI_OP_USBSTS) {
        return LifeUsbSts;
    }
    return 0;
}

ULONG XhciControllerHealthPoll(PXHCI_EXTENSION ext)
{
    (void)ext;
    lifeIn(FH_CTX_WORK);
    LifeHealthPolls++;
    return 0;
}

VOID XhciRequestControllerResetWhy(PXHCI_EXTENSION ext, ULONG reason,
                                   ULONG slot, ULONG extra)
{
    (void)ext;
    (void)reason;
    (void)slot;
    (void)extra;
}

/* ---- The controller's timers (xhci_ctltimers.c) ---------------------- */

VOID XhciFrameTimerStart(PXHCI_CORE hc)
{
    (void)hc;
    LifeFrameStarts++;
}

VOID XhciTolClockStart(PXHCI_CORE hc)
{
    (void)hc;
    LifeTolStarts++;
}

/* ---- Staging (xhci_staging.c) and the retry (xhci_retryctl.c) -------- */

VOID XhciStageRun(PXHCI_CORE hc)
{
    if (hc->StagePending) {
        hc->StagePending = 0;
        if (LifeStageHook != 0) {
            LifeStageHook(hc);
        }
    }
}

/* Context: work, no lock held. */
VOID XhciStageDrain(PXHCI_CORE hc)
{
    hc->StageClosed = 1;
    hc->StageDeferredClosed = 1;
    LifeStageDrains++;
}

/* Context: work, no lock held. The staging suite exercises actual slab
 * allocations. Here one mock slab lets the adapter drive admission. */
ULONG XhciStageOpen(PXHCI_CORE hc)
{
    return hc->Staging;
}

/* Context: work, no lock held. */
VOID XhciStageOpenPool(PXHCI_CORE hc)
{
    hc->StageSlabCount = 1;
}

/* Context: work, no lock held. */
RDCU_STATUS XhciStageOpenEnd(PXHCI_CORE hc, ULONG capacity)
{
    if (capacity == 0 || hc->StageSlabCount == 0) {
        return RDCU_E_NOMEM;
    }
    hc->StageClosed = 0;
    hc->StageDeferredClosed = 0;
    return RDCU_OK;
}

VOID XhciStageNotes(PXHCI_CORE hc)
{
    (void)hc;
    LifeStageNotes++;
}

VOID XhciStageClose(PXHCI_CORE hc)
{
    (void)hc;
    LifeStageCloses++;
}

VOID HcdRetryStop(PXHCI_EXTENSION ext)
{
    (void)ext;
    LifeRetryStops++;
}

/* ---- The poller (xhci_poller.c) --------------------------------------- */

VOID HcdPollOpen(PXHCI_CORE hc, ULONG role)
{
    (void)hc;
    lifeIn(FH_CTX_WORK);
    LifePollOpens++;
    LifePollRole = role;
}

VOID HcdPollGrant(PXHCI_CORE hc)
{
    (void)hc;
    lifeIn(FH_CTX_WORK);
    LifePollGrants++;
    LifeAtGrant = ++LifeSeq;
}

VOID HcdPollPeekLocked(PXHCI_CORE hc)
{
    (void)hc;
    if (FhCtlHeld() == 0) {
        LifeContextBad++;
    }
    LifePollPeeks++;
}

VOID HcdPollClose(PXHCI_CORE hc)
{
    (void)hc;
    LifePollCloses++;
}

VOID HcdPollRevoke(PXHCI_CORE hc)
{
    (void)hc;
    LifePollRevokes++;
    LifeAtRevoke = ++LifeSeq;
}

ULONG HcdPollContain(PXHCI_CORE hc)
{
    (void)hc;
    if (FhCtlHeld() != 0) {
        LifeContextBad++;
    }
    LifePollContains++;
    return LifeContainAnswer;
}

VOID HcdPollThreadPass(PXHCI_CORE hc)
{
    (void)hc;
    LifePollThreadPasses++;
}

/* ---- The enumeration (xhci_enumctl.c) --------------------------------- */

VOID HcdEnumService(PXHCI_CORE hc, ULONG powered)
{
    lifeIn(FH_CTX_WORK);
    LifeEnumServices++;
    LifeEnumPowered = powered;
    if (LifeEnumHook != 0) {
        LifeEnumHook(hc);
    }
}

VOID HcdEnumInit(PXHCI_CORE hc)
{
    (void)hc;
    LifeEnumInits++;
}

VOID HcdEnumDrop(PXHCI_CORE hc)
{
    lifeIn(FH_CTX_WORK);
    LifeEnumDrops++;
    if (LifeDropHook != 0) {
        LifeDropHook(hc);
    }
}

VOID HcdEnumLeaveRaise(PXHCI_CORE hc, ULONG bit)
{
    (void)hc;
    LifeLeave |= bit;
}

VOID HcdEnumLeaveClear(PXHCI_CORE hc, ULONG bit)
{
    (void)hc;
    LifeLeave &= ~bit;
}

/* ---- The quirks (xhci_quirkctl.c, xhci_quirk.c) ----------------------- */

VOID HcdQuirkStartBegin(PXHCI_EXTENSION ext)
{
    (void)ext;
    LifeQuirkBegins++;
}

VOID HcdQuirkAsmFlow(PXHCI_CORE hc)
{
    (void)hc;
    LifeQuirkAsm++;
}

/* Context: exclusive start work, no contract lock held. Recording handoff;
 * test_xhci_quirkctl exercises the real reader's revision and stream body. */
VOID HcdQuirkStartRun(PXHCI_CORE hc)
{
    LifeQuirkReaders++;
    LifeQuirkReaderCore = hc;
    LifeQuirkReaderKnown = hc->QuirkAttemptKnown;
    LifeQuirkReaderIdentity = hc->QuirkAttemptIdentity;
    HcdQuirkAsmFlow(hc);
}

VOID HcdQuirkPublishLocked(PXHCI_EXTENSION ext, PXHCIHC_COUNTERS c)
{
    (void)ext;
    (void)c;
    LifeQuirkPublishes++;
}

VOID XhciQuirkSetValue(PXHCI_QUIRK_STATE st, ULONG quirk, ULONG found,
                       ULONG value)
{
    (void)st;
    (void)quirk;
    (void)found;
    (void)value;
}

VOID XhciQuirkMatchAll(PXHCI_QUIRK_STATE st, ULONG vendorDevice)
{
    (void)st;
    (void)vendorDevice;
}

ULONG XhciQuirkOn(const XHCI_QUIRK_STATE *st, ULONG quirk)
{
    (void)st;
    (void)quirk;
    return 0;
}

/* ---- The start's pure values, at their defaults ------------------------ */

/* XhciLogApplySwitches is xHCI98's own (xhci_log.c), which the suite links
 * since the log's part (design record 0060, step 2c). */

ULONG XhciEnumSettleCap(ULONG found, ULONG value)
{
    (void)found;
    (void)value;
    return 0;
}

ULONG XhciEnumSettlePortCap(ULONG found, ULONG value, ULONG total)
{
    (void)found;
    (void)value;
    return total;
}

ULONG XhciStagingOn(ULONG found, ULONG value)
{
    return (found && value != 0) ? 1UL : 0UL;
}

VOID HcdStrictStart(PXHCI_STRICT_RUN hc, PXHCI_EXTENSION ext,
                    PXHCIHC_COUNTERS counters)
{
    (void)hc;
    (void)ext;
    (void)counters;
    LifeStrictStarts++;
}

ULONG XhciCommandTimeoutSet(PXHCI_EXTENSION ext, ULONG milliseconds)
{
    (void)ext;
    LifeTimeoutSet = milliseconds;
    return 1;
}

ULONG XhciVersionFloor(ULONG found, ULONG value)
{
    (void)found;
    (void)value;
    return 0x96UL;
}

ULONG XhciPciFirmwareOffset(ULONG pciVendorDevice)
{
    (void)pciVendorDevice;
    return 0;
}

ULONG XhciPoolFree(const XHCI_RING_POOL *pool)
{
    (void)pool;
    return XHCI_MAX_POOL_RINGS;
}

volatile ULONG *XhciCommonAt(PXHCI_EXTENSION ext, ULONG offset)
{
    return (volatile ULONG *)(ext->StartVA + offset);
}

ULONG XhciCommonPA(PXHCI_EXTENSION ext, ULONG offset)
{
    return ext->StartPA + offset;
}

/* ==== Step 3's second part ============================================= */

ULONG LifeInitLegacy;
ULONG LifeInitNoClaim;
ULONG LifeCmdHeld;
ULONG LifeOpOffset;
ULONG LifeRegBad;
ULONG LifeOnesAfter;
ULONG LifeLegCtlOnes;
ULONG LifeUsbCmd;
ULONG LifeUsbSts;
ULONG LifeIman;
ULONG LifeLegOffset;
ULONG LifeLeg[2];
ULONG LifeAllOnes;
ULONG LifeHaltOnClear;
ULONG LifeResetCompletes;
MPSTATUS LifeResumeAnswer;
ULONG LifeResumeReinit;
ULONG LifeResumeCsc;
ULONG LifeResumeRestore;
ULONG LifeResumeBmeAtEntry;
ULONG LifeResumeBmeReadback;
ULONG LifeShutAttempted;
ULONG LifeSeq;
ULONG LifeCmdWrites;
ULONG LifeCmdLast;
ULONG LifeCmdHalted;
int LifeCmdCtx;
ULONG LifeImanWrites;
ULONG LifeImanLast;
ULONG LifeLegWrites;
ULONG LifeHcrstWrites;
ULONG LifeAtHcrst;
ULONG LifeAtLegWrite;
ULONG LifeRetryPower[2];
ULONG LifeQuirkSuspends;
ULONG LifeQuirkResumedCalls;
ULONG LifeQuirkShutdowns;
ULONG LifeQuirkWhy;
ULONG LifeQuirkPsw;
ULONG LifeSuspends;
ULONG LifeResumes;
ULONG LifeLeftRestored;
ULONG LifeWhyRecords;
ULONG LifeAtRevoke;
ULONG LifeAtSuspend;
ULONG LifeAtQuirkSuspend;
ULONG LifeAtResume;
ULONG LifeAtGrant;

static void LifeReset2(void)
{
    LifeInitLegacy = 0;
    LifeEventVersion = LifeEventFail = LifeEventLogged = 0;
    LifeEventDmaDelta = LifeEventAsks = 0;
    LifeEventErdp = 0;
    LifeInitNoClaim = 0;
    LifeCmdHeld = 0;
    LifeOpOffset = 0x20;
    LifeRegBad = 0;
    LifeOnesAfter = 0;
    LifeLegCtlOnes = 0;
    LifeUsbCmd = 0;
    LifeUsbSts = 0;
    LifeIman = 0;
    LifeLegOffset = 0x500;
    LifeLeg[0] = 0;
    LifeLeg[1] = 0;
    LifeAllOnes = 0;
    LifeHaltOnClear = 1;
    LifeResetCompletes = 1;
    LifeResumeAnswer = MP_STATUS_SUCCESS;
    LifeResumeReinit = 0;
    LifeResumeRestore = LifeResumeCsc = 0;
    LifeResumeBmeAtEntry = LifeResumeBmeReadback = 0;
    LifeShutAttempted = 0;
    LifeSeq = 0;
    LifeCmdWrites = 0;
    LifeCmdLast = 0;
    LifeCmdCtx = FH_CTX_NONE;
    LifeImanWrites = 0;
    LifeImanLast = 0;
    LifeLegWrites = 0;
    LifeHcrstWrites = 0;
    LifeAtHcrst = 0;
    LifeAtLegWrite = 0;
    LifeRetryPower[0] = 0;
    LifeRetryPower[1] = 0;
    LifeQuirkSuspends = 0;
    LifeQuirkResumedCalls = 0;
    LifeQuirkShutdowns = 0;
    LifeQuirkWhy = 0xFFFFFFFFUL;
    LifeQuirkPsw = 0xFFFFFFFFUL;
    LifeSuspends = 0;
    LifeResumes = 0;
    LifeLeftRestored = 0;
    LifeWhyRecords = 0;
    LifeAtRevoke = 0;
    LifeAtSuspend = 0;
    LifeAtQuirkSuspend = 0;
    LifeAtResume = 0;
    LifeAtGrant = 0;
}

/* ---- The registers (xhci_pci.c) ----------------------------------------- */

/* Each access counted bad when the extension names no window, or, for an
 * operational register, not the offset the start's decode gave; and each
 * read counted down by LifeOnesAfter, from whose last count every register
 * reads all ones (the controller gone at that read). */
static void lifeRegCheck(PXHCI_EXTENSION ext, int op)
{
    if (ext->ResourceBase == 0 ||
        (op && ext->HcInfo.OperationalOffset != LifeOpOffset)) {
        LifeRegBad++;
    }
}

static void lifeReadCount(void)
{
    if (LifeOnesAfter != 0 && --LifeOnesAfter == 0) {
        LifeAllOnes = 1;
    }
}

/* USBCMD's write: Run/Stop cleared sets HCH where the model halts; HCRST
 * clears itself and CNR where the reset completes, else stays set. */
VOID XhciWriteOp(PXHCI_EXTENSION ext, ULONG opOffset, ULONG value)
{
    lifeRegCheck(ext, 1);
    if (opOffset != XHCI_OP_USBCMD) {
        return;
    }
    LifeCmdWrites++;
    LifeCmdLast = value;
    LifeCmdHalted = ext->CommandHalted;
    LifeCmdCtx = FhContext();
    LifeCmdHeld = (ULONG)FhCtlHeld();
    LifeUsbCmd = value;
    if ((value & XHCI_USBCMD_RS) == 0 && LifeHaltOnClear) {
        LifeUsbSts |= XHCI_USBSTS_HCH;
    }
    if ((value & XHCI_USBCMD_HCRST) != 0) {
        LifeHcrstWrites++;
        LifeAtHcrst = ++LifeSeq;
        if (LifeResetCompletes) {
            LifeUsbCmd &= ~XHCI_USBCMD_HCRST;
            LifeUsbSts &= ~XHCI_USBSTS_CNR;
        } else {
            LifeUsbSts |= XHCI_USBSTS_CNR;
        }
    }
}

ULONG XhciReadIr0(PXHCI_EXTENSION ext, ULONG irOffset)
{
    lifeRegCheck(ext, 0);
    lifeReadCount();
    if (LifeAllOnes) {
        return 0xFFFFFFFFUL;
    }
    return (irOffset == XHCI_IR_IMAN) ? LifeIman : 0;
}

VOID XhciWriteIr0(PXHCI_EXTENSION ext, ULONG irOffset, ULONG value)
{
    (void)ext;
    if (irOffset != XHCI_IR_IMAN) {
        return;
    }
    LifeImanWrites++;
    LifeImanLast = value;
    /* IP is RW1C (xHCI 1.2, section 5.5.2.1). */
    LifeIman = (LifeIman & XHCI_IMAN_IP & ~value) | (value & XHCI_IMAN_IE);
}

ULONG XhciRead32(PXHCI_EXTENSION ext, ULONG barOffset)
{
    lifeRegCheck(ext, 0);
    lifeReadCount();
    if (LifeAllOnes) {
        return 0xFFFFFFFFUL;
    }
    if (barOffset == LifeLegOffset) {
        return LifeLeg[0];
    }
    if (barOffset == LifeLegOffset + XHCI_USBLEGCTLSTS_OFFSET) {
        return LifeLegCtlOnes ? 0xFFFFFFFFUL : LifeLeg[1];
    }
    return 0;
}

VOID XhciWrite32(PXHCI_EXTENSION ext, ULONG barOffset, ULONG value)
{
    lifeRegCheck(ext, 0);
    LifeLegWrites++;
    LifeAtLegWrite = ++LifeSeq;
    if (barOffset == LifeLegOffset) {
        LifeLeg[0] = value;
    } else if (barOffset == LifeLegOffset + XHCI_USBLEGCTLSTS_OFFSET) {
        LifeLeg[1] = value;
    }
}

/* ---- The suspend and the resume (xhci_init.c, xhci_quirkctl.c,
 * xhci_retryctl.c, xhci_enumctl.c) ---------------------------------------- */

VOID HcdRetryPowerLocked(PXHCI_EXTENSION ext, ULONG suspend)
{
    (void)ext;
    if (FhCtlHeld() == 0) {
        LifeContextBad++;
    }
    LifeRetryPower[suspend ? 1 : 0]++;
}

VOID HcdQuirkSuspendRun(PXHCI_CORE hc)
{
    (void)hc;
    lifeIn(FH_CTX_WORK);
    LifeQuirkSuspends++;
    LifeQuirkWhy = (!hc->QuirkStarted || !hc->QuirkMapped) ? XHCI_QK_WHY_NOT_STARTED : (!hc->QuirkPowerAllowed ? XHCI_QK_WHY_NOT_D0 : XHCI_QK_WHY_NONE);
    LifeAtQuirkSuspend = ++LifeSeq;
}

ULONG HcdQuirkShutdownRun(PXHCI_CORE hc, ULONG pswAllowed)
{
    (void)hc;
    lifeIn(FH_CTX_WORK);
    LifeQuirkShutdowns++;
    LifeQuirkWhy = (!hc->QuirkStarted || !hc->QuirkMapped) ? XHCI_QK_WHY_NOT_STARTED : (!hc->QuirkPowerAllowed ? XHCI_QK_WHY_NOT_D0 : XHCI_QK_WHY_NONE);
    LifeQuirkPsw = pswAllowed;
    return LifeShutAttempted;
}

VOID HcdQuirkResumed(PXHCI_CORE hc, ULONG restoresBefore)
{
    (void)hc;
    (void)restoresBefore;
    lifeIn(FH_CTX_WORK);
    LifeQuirkResumedCalls++;
}

/* Context: serialized suspend work, no controller lock held. */
VOID LifeModelXhciSuspendController(PXHCI_EXTENSION ext);

/* Context: serialized suspend work, no controller lock held.
 * Only the timed case needs the production quiesce and halt call. */
VOID XhciSuspendController(PXHCI_EXTENSION ext)
{
    lifeIn(FH_CTX_WORK);
    LifeSuspends++;
    LifeAtSuspend = ++LifeSeq;
    if (LifeTimedStop) {
        LifeModelXhciSuspendController(ext);
        return;
    }
    if (XhciCoreFromExt(ext)->PswOwed) {
        LifeUsbSts = XHCI_USBSTS_HCH;
    }
    ext->Flags |= XHCI_EXT_FLAG_SUSPENDED;
}

/* The resume: on success SUSPENDED cleared, and a reinitialization
 * (counted, the slots invalidated) or a restore (counted) as the suite
 * sets it; a failure leaves the flags. Context: work, no lock held. */
MPSTATUS XhciResumeController(PXHCI_EXTENSION ext)
{
    USHORT command;

    lifeIn(FH_CTX_WORK);
    LifeResumes++;
    LifeAtResume = ++LifeSeq;
    LifeResumeBmeAtEntry = ext->BusMasterCleared;
    /* The real restore/reinit uses the mark after proving HCH. Model its
     * effect on PCI Command so the adapter test can observe the grant. */
    if (ext->BusMasterCleared && (LifeUsbSts & XHCI_USBSTS_HCH) != 0) {
        if (HcdSvcConfigSpace(ext, TRUE, &command, XHCI_PCI_COMMAND,
                              sizeof(command)) != MP_STATUS_SUCCESS) {
            return MP_STATUS_FAILURE;
        }
        if ((command & XHCI_PCI_COMMAND_BME) == 0) {
            command |= XHCI_PCI_COMMAND_BME;
            if (HcdSvcConfigSpace(ext, FALSE, &command, XHCI_PCI_COMMAND,
                                  sizeof(command)) != MP_STATUS_SUCCESS ||
                HcdSvcConfigSpace(ext, TRUE, &command, XHCI_PCI_COMMAND,
                                  sizeof(command)) != MP_STATUS_SUCCESS ||
                (command & XHCI_PCI_COMMAND_BME) == 0) {
                return MP_STATUS_FAILURE;
            }
            LifeResumeBmeReadback = command;
        }
        ext->BusMasterCleared = 0;
    }
    if (LifeResumeAnswer != MP_STATUS_SUCCESS) {
        return LifeResumeAnswer;
    }
    ext->Flags &= ~XHCI_EXT_FLAG_SUSPENDED;
    if (LifeResumeReinit) {
        ext->ResumeReinits++;
        XhciCoreFromExt(ext)->ResumeSlotsInvalidated = 1;
    }
    if (LifeResumeRestore) {
        ext->Quirk.Restores++;
    }
    return MP_STATUS_SUCCESS;
}

/* Context: powered work, serialized by the power gate. */
ULONG XhciPortIsManaged(const XHCI_PORT_MAP *map, ULONG port)
{ return port && port <= map->PortCount; }

/* Context: serialized powered work or stop, no controller lock held. */
ULONG XhciReadPortsc(PXHCI_EXTENSION ext, ULONG port)
{
    (void)ext;
    return XHCI_PORTSC_CCS | XHCI_PORTSC_PED |
           (LifePortPassDelay && lifeStopPortPowered ? XHCI_PORTSC_PP : 0) |
           (port == LifeResumeCsc ? XHCI_PORTSC_CSC : 0);
}

/* Serialized fake resume work. */
VOID HcdEnumUsb2FlapResume(PXHCI_CORE hc)
{
    (void)hc;
}

VOID HcdEnumLeftRestored(PXHCI_CORE hc)
{
    (void)hc;
    LifeLeftRestored++;
}

/* ---- The failure's record (xhci_reset.c) ------------------------------- */

VOID HcdSvcRecordWhyLocked(PXHCI_EXTENSION ext, ULONG reason, ULONG slot,
                           ULONG port, ULONG extra, ULONG begins)
{
    (void)ext;
    (void)reason;
    (void)slot;
    (void)port;
    (void)extra;
    (void)begins;
    if (FhCtlHeld() == 0) {
        LifeContextBad++;
    }
    LifeWhyRecords++;
}

/* Serialized controller work. Close modeled interrupt admission. */
VOID XhciControllerBeginQuiesce(PXHCI_EXTENSION ext)
{
    ext->Flags &= ~XHCI_EXT_FLAG_INITIALIZED;
    LifeUsbCmd &= ~XHCI_USBCMD_INTE;
    LifeIman &= ~XHCI_IMAN_IE;
}

/* Serialized controller work. Only the stop halt is modeled. */
ULONG XhciWaitForBits(PXHCI_EXTENSION ext, ULONG offset, ULONG mask,
                     ULONG want, ULONG timeoutMs, ULONG *last)
{
    ULONG halted;
    if (offset != ext->HcInfo.OperationalOffset + XHCI_OP_USBSTS ||
        mask != XHCI_USBSTS_HCH || want != XHCI_USBSTS_HCH ||
        timeoutMs != 32UL || (LifeUsbCmd & XHCI_USBCMD_RS)) {
        LifeContextBad++;
        if (last) *last = LifeUsbSts;
        return 0;
    }
    halted = lifeHaltWait(ext);
    if (last) *last = XhciReadOp(ext, XHCI_OP_USBSTS);
    return halted;
}

/* Serialized controller work. A timed start or reset wait is unexpected here. */
ULONG XhciWaitForBitsTimed(PXHCI_EXTENSION ext, ULONG offset, ULONG mask,
                          ULONG want, ULONG timeoutMs, ULONG *last, ULONG *waited)
{
    (void)ext;
    (void)offset;
    (void)mask;
    (void)want;
    (void)timeoutMs;
    if (last) *last = 0;
    if (waited) *waited = 0;
    LifeContextBad++;
    return 0;
}

/* Serialized stop work after the controller's halt attempt. No slots are owed. */
VOID XhciSlotDeferredWorkForced(PXHCI_EXTENSION ext, ULONG armMode)
{
    (void)ext;
    (void)armMode;
}

/* Controller lock held at the first slot teardown after quiesce. */
VOID LifeModelXhciSlotInvalidateAll(PXHCI_EXTENSION ext, ULONG stopped)
{
    (void)stopped;
    LifeStopHaltCleared = ext->StopHaltWait == XHCI_STOP_HALT_NONE;
}

/* Serialized stop before the quiesce. PORTSC.PP reflects the write after one delay. */
VOID LifeModelXhciWritePortsc(PXHCI_EXTENSION ext, ULONG port, ULONG value)
{
    if (!LifePortPassDelay || port != 1 || (value & XHCI_PORTSC_PP) ||
        !(LifeUsbCmd & XHCI_USBCMD_RS) || ext->StopHaltWait != XHCI_STOP_HALT_NONE)
        LifeContextBad++;
    lifeStopPortWritten = 1;
}

/* Serialized control. This model cannot prove a PCI Command fence. */
MPSTATUS LifeModelXhciReadPciConfig(PXHCI_EXTENSION ext, ULONG offset,
                                   PVOID buffer, ULONG bytes)
{
    (void)ext;
    (void)offset;
    (void)buffer;
    (void)bytes;
    return MP_STATUS_FAILURE;
}

/* Serialized control. This model refuses PCI Command writes. */
MPSTATUS LifeModelXhciWritePciConfig(PXHCI_EXTENSION ext, ULONG offset,
                                    PVOID buffer, ULONG bytes)
{
    (void)ext;
    (void)offset;
    (void)buffer;
    (void)bytes;
    return MP_STATUS_FAILURE;
}

/* Serialized controller work. Unexpected in the stop model. */
ULONG XhciReadRt(PXHCI_EXTENSION ext, ULONG off)
{
    (void)ext;
    (void)off;
    LifeContextBad++;
    return 0;
}

/* Serialized controller work. Unexpected in the stop model. */
ULONG XhciSlotSaveCommit(PXHCI_EXTENSION ext)
{
    (void)ext;
    LifeContextBad++;
    return 0;
}

/* Serialized controller work. Unexpected in the stop model. */
ULONG XhciSlotSaveBusy(PXHCI_EXTENSION ext)
{
    (void)ext;
    LifeContextBad++;
    return 0;
}

/* Serialized controller work. Unexpected in the stop model. */
ULONG XhciSlotSaveSpoiled(PXHCI_EXTENSION ext)
{
    (void)ext;
    LifeContextBad++;
    return 0;
}

/* Serialized controller work. Unexpected in the stop model. */
VOID XhciRootHubDeferredWork(PXHCI_EXTENSION ext, ULONG mode)
{
    (void)ext;
    (void)mode;
    LifeContextBad++;
}

/* Serialized controller work. Unexpected in the stop model. */
VOID XhciSlotResumeSweep(PXHCI_EXTENSION ext)
{
    (void)ext;
    LifeContextBad++;
}

/* Serialized controller work. Unexpected in the stop model. */
ULONG XhciRootHubInit(PXHCI_EXTENSION ext, ULONG restore)
{
    (void)ext;
    (void)restore;
    LifeContextBad++;
    return 0;
}

/* Serialized controller work. Unexpected in the stop model. */
ULONG XhciEventDiscardStale(PXHCI_EXTENSION ext, PULONG fatal)
{
    (void)ext;
    (void)fatal;
    LifeContextBad++;
    return 0;
}

/* Serialized controller work. Unexpected in the stop model. */
VOID XhciWrite64(PXHCI_EXTENSION ext, ULONG off, ULONG low)
{
    if (LifeEventVersion != 0 &&
        off == ext->HcInfo.RuntimeOffset + XHCI_RT_IR0 + XHCI_IR_ERDP) {
        LifeEventErdp = low;
        return;
    }
    LifeContextBad++;
}

/* Serialized controller work. Unexpected in the stop model. */
ULONG XhciStageCommandProof(ULONG command, ULONG staging)
{
    (void)command;
    (void)staging;
    LifeContextBad++;
    return 0;
}

/* Serialized controller work. Unexpected in the stop model. */
ULONG XhciCommandNoOpSelfTest(PXHCI_EXTENSION ext, ULONG mode)
{
    (void)ext;
    (void)mode;
    LifeContextBad++;
    return 0;
}

/* Serialized controller work. Unexpected in the stop model. */
VOID XhciSlotInit(PXHCI_EXTENSION ext)
{
    (void)ext;
    LifeContextBad++;
}

/* Serialized stop before the quiesce, with no controller lock held. */
VOID XhciDelayMs(PXHCI_EXTENSION ext, ULONG ms)
{
    if (!lifeStopPortWritten || !lifeStopPortPowered) {
        LifeContextBad++;
        return;
    }
    HcdSvcWaitMs(ext, ms);
    lifeStopPortPowered = 0;
}

/* Serialized controller work. Unexpected in the stop model. */
ULONG XhciBarReader(PVOID ctx, ULONG off)
{
    (void)ctx;
    (void)off;
    LifeContextBad++;
    return 0;
}

/* Keep the adapter's existing fakes for unrelated paths. */
#define XhciPciFirmwareOffset LifeModelXhciPciFirmwareOffset
#define XhciPortIsManaged LifeModelXhciPortIsManaged
#define XhciPortIsUsb3 LifeModelXhciPortIsUsb3
#define XhciTdSizeFormOf LifeModelXhciTdSizeFormOf
#define XhciVersionFloor LifeModelXhciVersionFloor
#include "xhci_caps.c"
#define XhciEndpointContextOffset LifeModelXhciEndpointContextOffset
#define XhciPoolFree LifeModelXhciPoolFree
#include "xhci_mem.c"
#define XhciEventRingPending LifeModelXhciEventRingPending
#define XhciRingCapacity LifeModelXhciRingCapacity
#define XhciRingDequeueCycle LifeModelXhciRingDequeueCycle
#define XhciRingDequeuePA LifeModelXhciRingDequeuePA
#define XhciRingFree LifeModelXhciRingFree
#define XhciTrbResetEndpoint LifeModelXhciTrbResetEndpoint
#define XhciTrbSetTrDequeue LifeModelXhciTrbSetTrDequeue
#define XhciTrbStopEndpoint LifeModelXhciTrbStopEndpoint
#include "xhci_ring.c"
#define XhciQuirkMatchAll LifeModelXhciQuirkMatchAll
#define XhciQuirkOn LifeModelXhciQuirkOn
#define XhciQuirkSetValue LifeModelXhciQuirkSetValue
#include "xhci_quirk.c"
#include "xhci_frameax.c"
#define XhciCommonAt LifeModelXhciCommonAt
#define XhciCommonPA LifeModelXhciCommonPA
#define XhciFailClosedDma LifeModelXhciFailClosedDma
#define XhciFrameIdNow LifeModelXhciFrameIdNow
#define XhciFrameNumber LifeModelXhciFrameNumber
#define XhciFrameRead LifeModelXhciFrameRead
#define XhciFrameSample LifeModelXhciFrameSample
#define XhciInitController LifeModelXhciInitController
#define XhciMaskInterrupts LifeModelXhciMaskInterrupts
#define XhciQuiesceController LifeModelXhciQuiesceController
#define XhciRecoverCharge LifeModelXhciRecoverCharge
#define XhciRecoverController LifeModelXhciRecoverController
#define XhciResumeController LifeModelXhciResumeController
#define XhciStopController LifeModelXhciStopController
#define XhciSuspendController LifeModelXhciSuspendController
#define XhciReadPciConfig LifeModelXhciReadPciConfig
#define XhciWritePciConfig LifeModelXhciWritePciConfig
#define XhciSlotInvalidateAll LifeModelXhciSlotInvalidateAll
#define XhciWritePortsc LifeModelXhciWritePortsc
MPSTATUS LifeModelXhciInitController(PXHCI_EXTENSION ext, PUSBPORT_RESOURCES resources);
#include "xhci_init.c"

static ULONG lifeProgramEventRing(PXHCI_EXTENSION ext)
{
    ULONG status = xhciProgramEventRing(ext);

    if (status == XHCI_RING_OK && LifeEventErdp != ext->EventRing.BasePA) {
        LifeRegBad++;
    }
    return status;
}
