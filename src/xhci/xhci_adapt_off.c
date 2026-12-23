/*
 * xhci_adapt_off.c - the xHCI core's features off, for a host of the
 * contract that has none of them (design record 0065, section 4; question
 * 1356): the interim names the core asks of its host for a feature of
 * rdc-usb-windows's bus driver beyond the contract, each answered as that
 * host answers with the feature switched off (record 0061, section 5, way
 * 4; its question 1195). Split out of the adapter, src/xhci/xhci_adapt.c,
 * unchanged, so that a host that supplies the features itself, through
 * the contract's xHCI part (src/include/rdcuxhc.h), links the adapter and
 * not this unit. The names this unit defines are the part's services: a
 * host of the part defines every one of them, a host without links this
 * unit, and the image never defines one twice.
 *
 * What it holds: every name of record 0061's way 4 (mode 4's watchdog, the
 * retry's burst, the finer timer,
 * the notes' system time, the Bulk-Only machine, selective suspend's device
 * parts, the door, the configuration's slow queue and its hooks, the
 * streams' grant, the resume keep's flags), and of its way 3 the three that
 * rdc-usb-windows's design record 0060, section 5, counts a feature's: the
 * values read once the identity is known (HcdCtlStartValues; its question
 * 1405). Design record
 * 0067 adds, moved from the adapter unchanged: the start's settings
 * (HcdCtlStartSettings, the adapter's xhciAdaptStartValues renamed), and
 * the remaining host steps of way 3 that are that driver's features:
 * the USB4 tunnel's statement of isolation (HcdCtlIsoProof) and the larger
 * event ring (HcdSvcEventRing). Design record 0065, section 14, adds the
 * hold around the core's own release (HcdCfgReleaseEnter,
 * HcdCfgReleaseLeave); design record 0071, section 3.7, the request an
 * interface select serves (HcdCfgSelectSource).
 *
 * Locks: the controller lock, taken through the core's
 * XhciControllerLockAcquire, as the adapter takes it. Context: as each
 * declaration states.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "xhci_adapt.h"
#include "xhci_hw.h"
#include "xhci_enumctl.h"
#include "xhci_cfgctl.h"
#include "xhci_staging.h"
#include "xhci_xferio.h"
#include "xhci_ctl.h"
#include "xhci_retryburst.h"
#include "xhci_devev.h"
#include "xhci_poller.h"
#include "xhci_ctltimers.h"
#include "xhci_quirkctl.h"
#include "xhci_log.h"
#include "xhci_stage.h"
#include "xhci_bot.h"
#include "hcd_svc.h"
#include "xhci_hubctl.h"
#include "xhci_sshubctl.h"
#include "xhci_susp.h"
#include "xhci_retryctl.h"
#include "xhci_retry.h"
#include "xhci_tol.h"
#include "xhci_quirk.h"
#include "rdcuxhc.h"

/* ---- Way 3: the five that are a feature's ---------------------------- */

/* PCI's Revision ID, the configuration header's byte at 08h (PCI Local Bus
 * Specification 3.0, section 6.1, Figure 6-1). */
#define XHCI_ADAPT_PCI_REVISION 0x08UL

/*
 * The values read once the controller's identity is known, from the core's
 * start after its initialization, as the bus driver's HcdCtlStartValues
 * makes them (its hcdTolApplies, hcdFirmwareNote, HcdQuirkStart and
 * hcdStreamDeqApplies), each value of the host's own as that host takes it
 * absent (question 1229): the interval cap's and the isolation's test on
 * the identity, QEMU's stream-context quirk, the VIA VL805's firmware
 * noted, every quirk at its absent value matched against the identity and
 * the PCI revision, the ASMedia write before anything is enumerated
 * (HcdQuirkAsmFlow), and the stream dequeue avoidance from the quirks.
 * Context: work; no lock held.
 */
VOID HcdCtlStartValues(struct _HCD_CONTROLLER *hc)
{
    PXHCI_ADAPT_CTL obj;
    PXHCI_CORE core;
    PXHCI_EXTENSION ext;
    PXHCI_QUIRK_STATE st;
    ULONG offset;
    ULONG value;
    ULONG mode;
    ULONG listed;
    ULONG applies;
    ULONG i;

    obj = XhciAdaptFind(hc);
    if (obj == NULL) {
        return;
    }
    core = obj->Core;
    ext = &core->Hc;
    ext->Tol.Stats.CapApplied = XhciTolCapApplies(ext->Tol.Stats.CapMode,
                                                  ext->PciVendorDevice);
    core->QemuStreamQuirk = XhciTolQemuStreamQuirk(ext->PciVendorDevice);
    core->Counters.QemuStreamQuirk = core->QemuStreamQuirk;
    core->EndpointDeqRefused = NULL;
    core->EndpointDeqCycled = 0;
    mode = (ext->Why.IsolationState >> XHCI_TOL_ISO_MODE_SHIFT) & 0xFFUL;
    listed = XhciIsolationListed(ext->PciVendorDevice);
    applies = XhciTolIsolationApplies(mode, listed);
    ext->Why.IsolationState = XhciTolIsolationState(mode, listed, applies);
    core->IsolationApplies = applies;
    offset = XhciPciFirmwareOffset(ext->PciVendorDevice);
    if (offset != 0) {
        value = 0xFFFFFFFFUL;
        if (HcdSvcConfigSpace(ext, TRUE, &value, offset, sizeof(value)) !=
            MP_STATUS_SUCCESS) {
            value = 0xFFFFFFFFUL;
        }
        XhciLogNote(ext, "pci.vl805.fw", value);
    }
    st = &ext->Quirk;
    for (i = 0; i < XHCI_QK_COUNT; i++) {
        if (i != XHCI_QK_MSI_AVOID) {
            XhciQuirkSetValue(st, i, 0, 0);
        }
    }
    HcdQuirkStartRun(core);
}

/* ---- Step 3, way 4: the features off that the lifecycle reaches ------ */

/*
 * Mode 4's host predicates and notifications (record 0082). The judge
 * stays in the core; this host offers no watched or served connection.
 * Context and locks: as each declaration in xhci_ctl.h states.
 */
ULONG HcdCtlMsg4Barred(struct _HCD_CONTROLLER *hc)
{
    (void)hc;
    return 0;
}

ULONG HcdCtlMsg4Lost(struct _HCD_CONTROLLER *hc)
{
    (void)hc;
    return 0;
}

VOID HcdCtlMsg4LostStranded(struct _HCD_CONTROLLER *hc)
{
    (void)hc;
}

/* Context: work; no contract lock held or taken. */
ULONG HcdMsg4Live(struct _HCD_CONTROLLER *hc)
{
    (void)hc;
    return 0;
}

VOID HcdMsg4Look(struct _HCD_CONTROLLER *hc)
{
    (void)hc;
}

VOID HcdMsg4LostThread(struct _HCD_CONTROLLER *hc)
{
    (void)hc;
}

ULONG HcdMsg4WatchedLocked(struct _HCD_CONTROLLER *hc)
{
    (void)hc;
    return 0;
}

ULONG HcdMsg4ServedLocked(struct _HCD_CONTROLLER *hc)
{
    (void)hc;
    return 0;
}

/* The notes' system time, which no service of the contract gives
 * (xhci_devev.h): 0. Context: any. */
ULONG hcdSysUnitsNow(VOID)
{
    return 0;
}

/* ---- Way 4: the features off of the second part (question 1195) ------- */

/* Work, no lock held or taken. Keep the host's normal sleep and use
 * short stalls only if cancelled. The contract clock can be coarser
 * than the requested delay. */
VOID HcdSuspDelay(RDCU_HOST *host, RDCU_U32 ms)
{
    if (RdcuSvcSleep(host, ms) == RDCU_WAIT_CANCELLED) {
        while (ms != 0) {
            RdcuSvcStall(1000);
            ms--;
        }
    }
}

/*
 * The door (rdc-usb-windows's rdcu_hcd_door.c: its IOCTLs' queue) and the
 * configuration's device flush have no host-owned work when the part is
 * off. The core owns the configuration queue's scheduling. Context: as
 * each declaration states.
 */
VOID HcdDoorService(struct _HCD_CONTROLLER *hc, ULONG serve)
{
    (void)hc;
    (void)serve;
}

VOID HcdDoorFlushDevice(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev)
{
    (void)hc;
    (void)dev;
}

/* The hold of a device around the core's own release (record 0065,
 * section 14): only a host of the part records a function's release (its
 * entry HcdCfgReleaseFunction, list (b) of rdcuxhc.h), so for a host
 * without, no release runs and there is nothing to hold off. Context: as
 * declared (xhci_cfgctl.h). */
VOID HcdCfgReleaseEnter(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev)
{
    (void)hc;
    (void)dev;
}

VOID HcdCfgReleaseLeave(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev)
{
    (void)hc;
    (void)dev;
}

/* The request an interface select serves (design record 0071, section
 * 3.7; rdcuxhc.h): a host without the part splits no device into
 * functions and gives no composite record, so the select is the device's
 * own, on its selected configuration. Context: as declared. */
void HcdCfgSelectSource(struct _HCD_CONTROLLER *hc,
                        struct _HCD_USB_DEVICE *dev, RDCU_U32 *function,
                        RDCU_U32 *mask, const RDCU_U8 **record,
                        RDCU_U32 *recordLength)
{
    (void)hc;
    (void)dev;
    *function = 0;
    *mask = 0;
    *record = (const RDCU_U8 *)RDCU_NULL;
    *recordLength = 0;
}

/* ---- Design record 0067: the start's settings and four host steps of
 * way 3 that are a feature's (the poller's watcher, the line, the USB4
 * tunnel's statement, the larger event ring) ---------------------------- */

/*
 * The start's settings, asked by the adapter's start after the core's
 * first step and before anything reads them (design record 0067; moved
 * here from the adapter's xhciAdaptStartValues, its body unchanged): a host
 * of the part, rdc-usb-windows's, writes them itself from its device key
 * (its hcdReadLogSwitches and hcdReadValues). With none, the values that
 * host reads from its device key before the core's start: the
 * command timeout from RDCU_START's settings table, which carries it
 * (RDCU_SET_XHCI_COMMAND_TIMEOUT_MS), and every other value as that host
 * takes it absent, since the table carries none of them yet (question
 * 1229): the log at its default verbosity, the interrupter's moderation
 * not read, the poller's automatic mode and its default periods, no fast
 * polling, the settle caps', the tolerance's, the
 * isolation's and the transfer limit's defaults, staging off, the hub speed
 * fallback, the USB 2.0 BOS read, the command checker, the stream dequeue
 * repair, a device kept across a resume and across its link's recovery,
 * the flapping link's fallback, and the version floor at 0.96. The
 * Bulk-Only keep's default is that of every system but Windows 2000
 * (XhciBotKeepDefault(XHCI_BOT_POLICY_OFF)). The bus driver's own words (its wide map, its
 * firmware tables, its URB policies) have no counterpart here. With no
 * root hub of the host's own, the start is told to enumerate the root
 * ports itself (RootPortsAtStart; design record 0075). The contract also
 * supplies no removal indication (RemovalNotSignalled; design record 0114).
 * Context: start work with enumeration excluded and no contract lock held.
 */
VOID HcdCtlStartSettings(struct _HCD_CONTROLLER *hc, const RDCU_START *start)
{
    PXHCI_ADAPT_CTL obj;
    PXHCI_CORE core;
    PXHCI_EXTENSION ext;
    ULONG why;
    RDCU_XHCI_POLL_INPUT poll = {0};

    obj = XhciAdaptFind(hc);
    if (obj == NULL) {
        return;
    }
    core = obj->Core;
    ext = &core->Hc;
    ext->Log.SwitchRead = 1;
    ext->Log.SwitchStatusVerbosity = MP_STATUS_FAILURE;
    ext->Log.SwitchStatusDebugView = MP_STATUS_FAILURE;
    (VOID)XhciLogApplySwitches(&ext->Log, XHCI_LOG_VERBOSITY_DEFAULT, 0);
    ext->ImodStatus = MP_STATUS_FAILURE;
    ext->ImodRequested = 0;
    /* The poller's mode and periods absent: the automatic mode, the idle
     * and active periods' defaults (the bus driver's hcdSettleDelivery). */
    (VOID)RdcuXhciPollInput((RDCU_CTL *)(PVOID)obj, &poll);
    core->FastPollMode = XhciPipeFastMode(0);
    core->SettleCapMs = XhciEnumSettleCap(0, 0);
    core->SettlePortMs = XhciEnumSettlePortCap(0, 0, core->SettleCapMs);
    XhciTolStart(&ext->Tol, 0, 0, 0, 0, 0, 0, 0);
    XhciTolWhyInit(&ext->Why);
    XhciRetryStart(core, 0, 0, 1);
    core->IsolationApplies = 0;
    ext->Why.IsolationValue = XHCI_TOL_ISO_NONE;
    ext->Why.IsolationState = XhciTolIsolationMode(0, 0)
                              << XHCI_TOL_ISO_MODE_SHIFT;
    core->Xstat.CommandBytes = XhciXpolValue(XHCI_XPOL_FOUND_NONE, 0, &why);
    core->Xstat.ValueWhy = why;
    core->Xstat.ValueRaw = 0;
    core->HubSpeedFallback = 1;
    core->Counters.Usb2HubSpeedFallbackOn = core->HubSpeedFallback;
    core->HubSpeedNotes = 0;
    core->Usb2Bos = 1;
    core->StrictOn = 1;
    core->Counters.StrictOn = core->StrictOn;
    HcdStrictStart(&core->Strict, ext, &core->Counters);
    (VOID)XhciCommandTimeoutSet(
        ext, (ULONG)start->Settings[RDCU_SET_XHCI_COMMAND_TIMEOUT_MS].Value);
    core->StreamDeqRepair = 1;
    core->ResumeKeepOn = 1;
    core->ResumeKeepBot = XhciBotKeepDefault(XHCI_BOT_POLICY_OFF);
    core->LinkKeepOn = 1;
    core->SsFlapFallback = 1;
    core->Usb2FlapGuard = XHCI_USB2_FLAP_GUARD_DEFAULT;
    core->Usb2FlapCount = XHCI_USB2_FLAP_COUNT_DEFAULT;
    core->Usb2FlapWindowMs = XHCI_USB2_FLAP_WINDOW_MS_DEFAULT;
    core->Usb2FlapBackoffMs = XHCI_USB2_FLAP_BACKOFF_MS_DEFAULT;
    ext->HciAccept096Value = 0xFFFFFFFFUL;
    ext->HciFloor = XhciVersionFloor(0, 0);
    /* No root hub of the host's own (design record 0075): the start takes
     * the root hub as started and marks every root port, as the bus
     * driver's root hub does through HcdEnumAttach when it starts. */
    obj->RootPortsAtStart = 1;
    obj->RemovalNotSignalled = 1;
}

/* The USB4 tunnel's statement of isolation: not asked, a host of the
 * contract having none until the connection manager's adapter gives one
 * (record 0051). Context: work; no lock held. */
ULONG HcdCtlIsoProof(struct _HCD_CONTROLLER *hc, PULONG asked)
{
    (void)hc;
    *asked = 0;
    return 0;
}

/* The first call is exclusive start work, after the capability recheck
 * and before ERST is programmed. Reinitialization uses the same choice. */
ULONG HcdSvcEventRing(PXHCI_EXTENSION ext, volatile XHCI_TRB **va,
                      PULONG pa)
{
    PXHCI_CORE hc;
    RDCU_DEVADDR address;
    PVOID segment;
    ULONG i;
    ULONG trbs;
    ULONG bytes;

    hc = XhciCoreFromExt(ext);
    if (hc->IsoWideRings || hc->IsoQueueMs != 0) {
        ext->IsoFenceEnabled = 1;
        if (!hc->IsoEventTried && ext->HcInfoStatus == XHCI_HC_OK &&
            (hc->IsoQueueMs != 0 ||
             ext->HcInfo.HciVersion >= XHCI_HCIVERSION_1_0)) {
            hc->IsoEventTried = 1;
            trbs = hc->IsoQueueMs != 0 ? XHCI_EVENT_RING_ISO_TRBS
                                      : XHCI_EVENT_RING_BIG_TRBS;
retryEvent:
            bytes = trbs * XHCI_TRB_BYTES;
            address = 0;
            /* A whole 64 KiB block fits its boundary only on a line of it. */
            segment = RdcuSvcDmaAlloc((RDCU_HOST *)hc->Host, bytes,
                         bytes == 0x10000UL ? 0x10000UL : XHCI_PAGE_SIZE,
                         0x10000UL, &address);
            if (segment != NULL) {
                if ((hc->IsoQueueMs != 0 && address == 0) ||
                    (address & (XHCI_PAGE_SIZE - 1UL)) != 0 ||
                    bytes > 0x10000UL - (address & 0xFFFFUL)) {
                    RdcuSvcDmaFree((RDCU_HOST *)hc->Host, segment, bytes);
                } else {
                    for (i = 0; i < bytes / sizeof(ULONG); i++) {
                        ((volatile ULONG *)segment)[i] = 0;
                    }
                    hc->IsoEventVa = segment;
                    hc->IsoEventPa = address;
                    hc->IsoEventTrbs = trbs;
                }
            }
            if (hc->IsoEventVa == NULL && trbs == XHCI_EVENT_RING_ISO_TRBS) {
                trbs = XHCI_EVENT_RING_ISO_LESS_TRBS;
                XhciLogNote(ext, "iso.segment", trbs);
                goto retryEvent;
            }
            if (hc->IsoQueueMs != 0 && hc->IsoEventVa == NULL) {
                hc->IsoQueueFallback = 1;
                hc->IsoQueueMs = 0;
                (VOID)RdcuSvcLogLine("xHCI: isochronous event segment unavailable, using legacy queue grants");
                if (hc->IsoWideRings &&
                    ext->HcInfo.HciVersion >= XHCI_HCIVERSION_1_0) {
                    trbs = XHCI_EVENT_RING_BIG_TRBS;
                    goto retryEvent;
                }
            }
        }
        if (hc->IsoEventVa != NULL) {
            *va = (volatile XHCI_TRB *)hc->IsoEventVa;
            *pa = hc->IsoEventPa;
            return hc->IsoEventTrbs;
        }
    }
    *va = (volatile XHCI_TRB *)XhciCommonAt(ext, ext->Layout.EventRingOffset);
    *pa = XhciCommonPA(ext, ext->Layout.EventRingOffset);
    return ext->Layout.EventRingTrbs;
}

/* Context: exclusive start work; no contract lock held. No test milestone
 * is supplied by a host without the part. */
VOID HcdCtlStartStreamHook(struct _HCD_CONTROLLER *host)
{
    (void)host;
}

/* Work, no lock held or taken; nonwaiting, no borrowed bytes retained. */
RDCU_U32 HcdLogEmit(struct _HCD_CONTROLLER *host, const RDCU_U8 *bytes, RDCU_U32 count)
{
    (void)host; (void)bytes; (void)count;
    return 0;
}
/* Work, controller held, timer not held; no lock taken, nonwaiting. */
void HcdLogHostWordsLocked(struct _HCD_CONTROLLER *host, struct _XHCI_LOG *log, RDCU_U32 position)
{
    (void)host; (void)log; (void)position;
}

/* Work, controller lock held. This host presents no suspend clients. */
RDCU_BOOL RdcuSvcXhciSuspRead(RDCU_HOST *host, RDCU_DEV *dev,
                             RDCU_XHCI_SUSP_FACTS *out)
{
    (void)host;
    (void)dev;
    out->Count = 0;
    out->Present = 0;
    return RDCU_FALSE;
}

/* Work, controller lock held. No client owns a slot. */
void RdcuSvcXhciSuspCommit(RDCU_HOST *host, RDCU_DEV *dev,
                          const RDCU_XHCI_SUSP_ACTION *in,
                          RDCU_XHCI_SUSP_RECEIPT *out)
{
    (void)host;
    (void)dev;
    (void)in;
    out->Batch = RDCU_NULL;
    out->ClaimedWake = 0;
    out->BatchReady = 0;
    out->Retry = 0;
}

/* Work, no contract lock held. No receipt can own host storage. */
void RdcuSvcXhciSuspPublish(RDCU_HOST *host, RDCU_DEV *dev,
                           RDCU_XHCI_SUSP_RECEIPT *receipt)
{
    (void)host;
    (void)dev;
    receipt->Batch = RDCU_NULL;
    receipt->ClaimedWake = 0;
    receipt->BatchReady = 0;
    receipt->Retry = 0;
}

/* Context: controller lock held. The off host submits no tokens. */
void RdcuSvcXhciCfgDescribe(RDCU_HOST *host, RDCU_XHCI_CFG_LINK *link,
                           RDCU_XHCI_CFG_OP *op)
{
    (void)host;
    (void)link;
    op->Device = RDCU_NULL;
}

/* Context: work for DEFER, request or work for CLAIM, controller lock
 * held. Work inside the device gate with no lock for the other phases. */
RDCU_STATUS RdcuSvcXhciCfgPrepare(RDCU_HOST *host, RDCU_XHCI_CFG_OP *op,
                                 RDCU_U32 phase, RDCU_XHCI_CFG_PREP *prep,
                                 const RDCU_XHCI_CFG_RESULT *result)
{
    (void)host;
    (void)op;
    (void)phase;
    (void)prep;
    (void)result;
    return RDCU_OK;
}

/* Context: work; no lock, device gate open. */
void RdcuSvcXhciCfgDone(RDCU_HOST *host, void *cookie,
                       const RDCU_XHCI_CFG_RESULT *result)
{
    (void)host;
    (void)cookie;
    (void)result;
}

#if defined(XHCI_FLAVOUR_QEMU)
/* Context: work, no lock held. Charge in 50 us units so both the
 * shortest cancellation fallback and a full sleep use the same cap. */
static ULONG xhciOffWaitSlice(RDCU_HOST *host, ULONG ms)
{
    if (RdcuSvcSleep(host, ms) == RDCU_WAIT_CANCELLED) {
        RdcuSvcStall(50);
        return 1UL;
    }
    return ms * 20UL;
}

/* Context: work, no lock held. Keep a full turn even if sleep declines
 * after cancellation. The clock wraps and runs through the stall. */
void RdcuSvcXhciTestWaitTurn(RDCU_HOST *host)
{
    XHCI_DEADLINE budget;
    RDCU_U32 start;
    RDCU_U32 elapsed;
    ULONG polls;

    start = RdcuSvcClockMs();
    elapsed = 0;
    XhciWaitArm(&budget, 100UL * 20UL, 1UL);
    while (elapsed < 100UL) {
        polls = xhciOffWaitSlice(host, 100UL - elapsed);
        elapsed = RdcuSvcClockMs() - start;
        if (elapsed < 100UL &&
            XhciWaitCharge(&budget, polls, "test.turn.poll.cap")) {
            break;
        }
    }
}

/* Context: work, no lock held. On a polled host a short sleep pumps
 * deferred work. A cancelled sleep still leaves the posted event live. */
void RdcuSvcXhciTestWaitDelivery(RDCU_HOST *host, RDCU_EVENT *event,
                                const volatile RDCU_U32 *acked)
{
    XHCI_DEADLINE budget;
    RDCU_U32 start;
    RDCU_U32 elapsed;
    RDCU_U32 slice;
    ULONG polls;

    (VOID)event;
    start = RdcuSvcClockMs();
    XhciWaitArm(&budget, RDCU_XHCI_TEST_DELIVERY_MS * 20UL, 1UL);
    while (!*acked) {
        elapsed = RdcuSvcClockMs() - start;
        if (elapsed >= RDCU_XHCI_TEST_DELIVERY_MS) {
            break;
        }
        slice = RDCU_XHCI_TEST_DELIVERY_MS - elapsed;
        if (slice > 10) {
            slice = 10;
        }
        polls = xhciOffWaitSlice(host, slice);
        if (!*acked && XhciWaitCharge(&budget, polls, "test.delivery.poll.cap")) {
            break;
        }
    }
}
#endif
