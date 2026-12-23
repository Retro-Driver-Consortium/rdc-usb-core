/*
 * test_xhci_fencestop.c - host test of the isochronous event-loss fence
 * through a cancel, a controller stop, a reset and a restart (design record
 * 0063, section 14.5; task 4.15), on the real event drain, device layer,
 * transfer engine and pipe drain:
 *
 * - a bounded drain retires two shorts while the fence holds their results;
 *   a cancel racing the drain marks the records and delivers nothing; the
 *   continuation reads Host Controller Event Ring Full, Host Controller
 *   Event Lost or Transfer Event Lost, suppresses the surviving tail and
 *   turns every held result over to recovery, one reset asked; publication
 *   is refused from the first pass through the loss until a clean event
 *   ring; the stop keeps the latch, the stop's drains release every record
 *   once with zero Actual, no staged copy and the loss status; the restart's
 *   event ring clears the fence, and a short after it is measured and
 *   retired normally;
 * - a reset and restart between two passes of a drain, with no loss read:
 *   the held results join the lost records at the new event ring, never
 *   retired by the next drain's verdict, and are released once;
 * - a cancel's drain between two passes: the pipe's held results released
 *   once as lost, the verdict that follows retiring nothing again.
 *
 * The event, initialization, device-event, transfer and configuration
 * units are included in the fixture. The engine and pipe units are linked.
 * The BAR is a model:
 * USBCMD's halt and reset complete before the next read, and the event
 * producer writes the continuation's events at the first mid-drain ERDP
 * write, after the consumer has freed their slots. Offsets are from xHCI
 * 1.2, sections 5.4 and 5.5.2.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "xhci_adapt.h"
#include "xhci_xferio.h"
#include "test_harness.h"

#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif

#ifndef XHCI_EVT_C_PATH
#define XHCI_EVT_C_PATH "xhci_evt.c"
#endif
#ifndef XHCI_INIT_C_PATH
#define XHCI_INIT_C_PATH "xhci_init.c"
#endif
#ifndef XHCI_DEVEV_C_PATH
#define XHCI_DEVEV_C_PATH "xhci_devev.c"
#endif
#ifndef XHCI_XFERIO_C_PATH
#define XHCI_XFERIO_C_PATH "xhci_xferio.c"
#endif
#include XHCI_EVT_C_PATH
#include XHCI_INIT_C_PATH
#include XHCI_DEVEV_C_PATH
#include XHCI_XFERIO_C_PATH
#include "xhci_cfgctl.c"

#define OPS 0x20UL
#define RTS 0x600UL
#define ERDP (RTS + 0x20UL + 0x18UL)
#define EVENT_PA 0x100000UL
#define PIPE_PA 0x200000UL
#define RECORDS 4
#define VENDOR_EVENT 48UL

static XHCI_CORE Core;
static HCD_USB_DEVICE Device;
static HCD_PIPE Pipe;
static XHCI_TRB Events[XHCI_EVENT_RING_BIG_TRBS];
static XHCI_TRB Td[32];
static UCHAR CommonBacking[XHCI_HC_BYTES_FOR_SCRATCHPADS(0) + XHCI_PAGE_SIZE];
static ULONG *Common;
static ULONG Regs[1024];
static USBPORT_ISO_TRANSFER Blocks[RECORDS];
static RDCU_XFER Clients[RECORDS];
static RDCU_ISO_PACKET Packets[RECORDS];
static UCHAR Stage[1024];
/* The continuation's events, written at the first mid-drain ERDP. */
static XHCI_TRB Next[2];
static ULONG NextCount;
static ULONG LockDepth, ResetRequests;
static ULONG FenceKick, FenceSleeps, FenceRuns, DeepWork, AbortEnds;
static ULONG FenceCommand, FenceEpOffset, FenceStops, DeepDmaFrees, ClientEnds;
static LONG DeepEndStatus;
static ULONG ProbeCredits, Probes, ProbesRefused;
static ULONG CreditsAtErdp;
static ULONG RestoreModel;

void RdcuSvcRegWrite32(volatile void *base, RDCU_U32 offset, RDCU_U32 value)
{
    ULONG i;

    (void)base;
    if (offset == OPS + XHCI_OP_USBCMD) {
        /* The model completes Halt and HCRST before the next read. */
        Regs[offset / 4] = value & ~XHCI_USBCMD_HCRST;
        Regs[(OPS + XHCI_OP_USBSTS) / 4] =
            (value & XHCI_USBCMD_RS) ? 0 : XHCI_USBSTS_HCH;
        return;
    }
    if (offset == OPS + XHCI_OP_USBSTS) {
        Regs[offset / 4] &= ~(value & ~XHCI_USBSTS_HCH);
        return;
    }
    if (offset / 4 < sizeof(Regs) / sizeof(Regs[0])) {
        Regs[offset / 4] = value;
    }
    if (offset != ERDP) {
        return;
    }
    CreditsAtErdp = Core.IsoCapOut;
    if (ProbeCredits && LockDepth) {
        /* Whether a record could publish into slots this drain retired,
         * asked at each ERDP write the drain makes under its lock. */
        Probes++;
        if (hcdIsoPublish(&Core, &Pipe, &Pipe.Xfers[RECORDS - 1]) ==
            XHCI_XFER_BUSY) {
            ProbesRefused++;
        }
    }
    if ((value & 8UL) == 0 && NextCount != 0) {
        /* The producer's second lap: the other cycle state. */
        for (i = 0; i < NextCount; i++) {
            Events[i] = Next[i];
            Events[i].Control &= ~XHCI_TRB_CYCLE;
        }
        NextCount = 0;
    }
}

RDCU_U32 RdcuSvcRegRead32(volatile void *base, RDCU_U32 offset)
{
    (void)base;
    return offset / 4 < sizeof(Regs) / sizeof(Regs[0])
         ? Regs[offset / 4] : 0xFFFFFFFFUL;
}

/* What the rest of xhci_init.c and xhci_xferio.c call outside this model:
 * linked so that each compiler links the included files whole; a call is
 * counted in Unexpected, which the cases check stays zero. */
static ULONG Unexpected;
static const char *LastStub = "";
static ULONG Wakes;

static void Stub(const char *name)
{
    Unexpected++;
    LastStub = name;
}

RDCU_U32 RdcuSvcAtomicAdd(volatile RDCU_U32 *p, RDCU_I32 delta)
{
    *p += (RDCU_U32)delta;
    return *p;
}

void RdcuSvcWakeWork(RDCU_HOST *host)
{
    (void)host;
    Wakes++;
}

VOID HcdCfgFailDevice(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev)
{
    (void)hc; (void)dev; Stub("HcdCfgFailDevice");
}
ULONG HcdDeviceVidPid(PHCD_USB_DEVICE dev) { (void)dev; return 0; }
VOID HcdDmaMapQueue(struct _HCD_CONTROLLER *hc, PHCD_XFER x)
{
    (void)hc; (void)x; Stub("HcdDmaMapQueue");
}
VOID HcdDmaUnmap(struct _HCD_CONTROLLER *hc, PHCD_XFER x)
{
    (void)hc; (void)x; Stub("HcdDmaUnmap");
}
VOID HcdDoorFlushDevice(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev)
{
    (void)hc; (void)dev; Stub("HcdDoorFlushDevice");
}
VOID HcdEnumLeftHcrstLocked(PXHCI_CORE hc)
{
    (void)hc; Stub("HcdEnumLeftHcrstLocked");
}
VOID HcdHubXferRetired(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    (void)hc; (void)dev; Stub("HcdHubXferRetired");
}
ULONG HcdIoCancelsRunning(struct _HCD_CONTROLLER *hc) { (void)hc; return 0; }
VOID HcdIoDeferred(struct _HCD_CONTROLLER *hc)
{
    (void)hc;
    if (DeepWork) {
        XhciXferDonePass(&Core);
    }
}
ULONG HcdIoRecordReleaseLocked(PHCD_PIPE pipe, PHCD_XFER x)
{
    (void)pipe;
    if (DeepWork) {
        if (HCD_ISO_DEEP(pipe)) {
            HcdIsoSlotsGiveLocked(x);
        }
        x->Client = NULL;
        x->State = HCD_XFER_FREE;
        x->CancelRequested = 0;
        x->CancelStatus = 0;
    } else {
        Stub("HcdIoRecordReleaseLocked");
    }
    return 0;
}
VOID HcdIoReleased(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev, PHCD_XFER next)
{
    (void)hc; (void)dev; (void)next;
    if (!DeepWork) {
        Stub("HcdIoReleased");
    }
}
VOID HcdIoWaitTick(struct _HCD_CONTROLLER *hc) { (void)hc; }
VOID HcdIoXferEnding(struct _HCD_CONTROLLER *hc, PHCD_XFER x, PHCD_USB_DEVICE dev, LONG status)
{
    (void)hc; (void)x; (void)dev;
    if (DeepWork) {
        CHECK_EQ(status, DeepEndStatus, "completion has the expected engine status");
        AbortEnds++;
    } else {
        Stub("HcdIoXferEnding");
    }
}
ULONG HcdPipeWaiting(PHCD_PIPE pipe) { (void)pipe; return 0; }
ULONG HcdQuirkLinkNoOp(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    (void)hc; (void)dev; return 0;
}
VOID HcdQuirkLinkPadded(PXHCI_EXTENSION ext, ULONG padded)
{
    (void)ext; (void)padded;
}
VOID HcdStageCancelLocked(PXHCI_CORE hc, PHCD_XFER x, LONG usbd)
{
    (void)hc; (void)x; (void)usbd; Stub("HcdStageCancelLocked");
}
ULONG HcdStageComplete(PXHCI_CORE hc, PHCD_XFER x, PULONG budget)
{
    (void)hc; (void)x; (void)budget; Stub("HcdStageComplete"); return 0;
}
ULONG HcdStageIsoFill(PXHCI_CORE hc, PHCD_XFER x)
{
    (void)hc; (void)x; Stub("HcdStageIsoFill"); return 0;
}
ULONG HcdStageMulti(PHCD_XFER x) { (void)x; Stub("HcdStageMulti"); return 0; }
VOID HcdStagePublishedLocked(PXHCI_CORE hc, PHCD_XFER x)
{
    (void)hc; (void)x; Stub("HcdStagePublishedLocked");
}
VOID HcdStageSubmit(PXHCI_CORE hc, PHCD_XFER x)
{
    (void)hc; (void)x; Stub("HcdStageSubmit");
}
VOID HcdTolCycleMark(PXHCI_CORE hc, PHCD_USB_DEVICE dev, ULONG reason, ULONG dci)
{
    (void)hc; (void)dev; (void)reason; (void)dci; Stub("HcdTolCycleMark");
}
void RdcuSvcEventSet(RDCU_HOST *host, RDCU_EVENT *ev)
{
    (void)host; (void)ev; Stub("RdcuSvcEventSet");
}
void *RdcuSvcMemAlloc(RDCU_SIZE size)
{
    (void)size; Stub("RdcuSvcMemAlloc"); return 0;
}
VOID XhciBotXferRetired(PXHCI_CORE core, PHCD_USB_DEVICE dev)
{
    (void)core; (void)dev; Stub("XhciBotXferRetired");
}
void XhciCfgQueueFlushDevice(PXHCI_CORE hc, PHCD_USB_DEVICE dev, RDCU_U32 reason)
{
    (void)hc; (void)dev; (void)reason; Stub("XhciCfgQueueFlushDevice");
}
ULONG XhciCtlHoldDevice(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    (void)hc; (void)dev; Stub("XhciCtlHoldDevice"); return 0;
}
ULONG XhciCtlKeptLocked(PHCD_XFER x) { (void)x; return 0; }
ULONG XhciFrameaxAdvance(ULONG published, ULONG frame, ULONG last, ULONG elapsedMs)
{
    (void)published; (void)frame; (void)last; (void)elapsedMs; Stub("XhciFrameaxAdvance"); return 0;
}
VOID XhciIsoTimingDry(PXHCI_ISO_TIMING t, ULONG at) { (void)t; (void)at; }
ULONG XhciIsoTimingPublish(PXHCI_ISO_TIMING t, const XHCI_XSTAT_STAMP *claim, const XHCI_XSTAT_STAMP *now, ULONG waited, ULONG before, ULONG after)
{
    (void)t; (void)claim; (void)now; (void)waited; (void)before; (void)after; return 0;
}
ULONG XhciLogErrorBudget(PXHCI_LOG log, ULONG completionCode)
{
    (void)log; (void)completionCode; return 0;
}
VOID XhciMemFree(PVOID p)
{
    if (DeepWork) {
        free(p);
    } else {
        Stub("XhciMemFree");
    }
}
/* The start wait counter and the log line of xhci_core.c and the host fake are not
 * linked into this fixture; the code under test only reaches them from paths it
 * does not drive. */
VOID XhciWaitArm(PXHCI_DEADLINE d, ULONG limitMs, ULONG stepMs)
{ (void)d; (void)limitMs; (void)stepMs; Stub("XhciWaitArm"); }
ULONG XhciWaitStartPollsSpent(PXHCI_DEADLINE d, ULONG stallUs, const char *trace)
{ (void)d; (void)stallUs; (void)trace; Stub("XhciWaitStartPollsSpent"); return 0; }
RDCU_BOOL RdcuSvcLogLine(const char *line)
{ (void)line; return RDCU_TRUE; }
ULONG XhciPagesToSg(PUSBPORT_SCATTER_GATHER_ELEMENT el, ULONG cap, const RDCU_DEVADDR *pages, ULONG pageCount, ULONG pageOffset, ULONG start, ULONG length)
{
    (void)el; (void)cap; (void)pages; (void)pageCount; (void)pageOffset; (void)start; (void)length; Stub("XhciPagesToSg"); return 0;
}
ULONG XhciQuirkMatches(ULONG quirk, ULONG vendorDevice)
{
    (void)quirk; (void)vendorDevice; return 0;
}
ULONG XhciReadRt(PXHCI_EXTENSION ext, ULONG rtOffset)
{
    (void)ext; (void)rtOffset; return 0;
}
VOID XhciWriteDoorbell(PXHCI_EXTENSION ext, ULONG slot, ULONG value)
{
    ULONG dci = value & 0xFFUL;

    if (ext == &Core.Hc && slot == Device.SlotId &&
        slot != 0 && dci != 0 && dci < 32) {
        ext->EndpointDoorbells[slot] |= 1UL << dci;
    } else {
        Stub("XhciWriteDoorbell");
    }
}
VOID XhciXstatAddTime(PXHCI_XSTAT_TIME t, ULONG counts)
{
    (void)t; (void)counts;
}
VOID XhciXstatClear(PXHCI_XSTAT_STAMP s) { (void)s; }
ULONG XhciXstatDiff(PULONG discarded, PULONG crossed, const XHCI_XSTAT_STAMP *from, const XHCI_XSTAT_STAMP *to, PULONG counts)
{
    (void)discarded; (void)crossed; (void)from; (void)to; (void)counts; return 0;
}
ULONG XhciXstatInterval(PXHCI_XSTAT_TIME t, PULONG discarded, PULONG crossed, const XHCI_XSTAT_STAMP *from, const XHCI_XSTAT_STAMP *to)
{
    (void)t; (void)discarded; (void)crossed; (void)from; (void)to; return 0;
}
ULONG XhciXstatStamped(const XHCI_XSTAT_STAMP *s) { (void)s; return 0; }
VOID XhciXstatUrb(PXHCI_XSTAT s, ULONG length, ULONG chunks)
{
    (void)s; (void)length; (void)chunks;
}
ULONG hcdSysUnitsNow(VOID) {  return 0; }
VOID hcdWaitingFlush(PHCD_PIPE pipe, PLIST_ENTRY out)
{
    (void)pipe; (void)out;
}
VOID hcdWaitingRefuse(PLIST_ENTRY list, PHCD_USB_DEVICE dev, LONG usbd, ULONG contained)
{
    (void)list; (void)dev; (void)usbd; (void)contained;
}
VOID HcdTscStamp(PXHCI_XSTAT_STAMP s) { (void)s; }
ULONG XhciResourcesRequired = 0;
VOID HcdSvcDmaNotStopped(PXHCI_EXTENSION ext) { (VOID)ext; Stub("HcdSvcDmaNotStopped"); }
VOID XhciQuirkOutcome(PXHCI_QUIRK_STATE st, ULONG quirk, ULONG outcome, ULONG why)
{
    (VOID)st; (VOID)quirk; (VOID)outcome; (VOID)why; Stub("XhciQuirkOutcome");
}
MPSTATUS XhciWritePciConfig(PXHCI_EXTENSION ext, ULONG offset, PVOID buffer, ULONG length)
{
    (VOID)ext; (VOID)offset; (VOID)buffer; (VOID)length; Stub("XhciWritePciConfig"); return 0;
}
ULONG XhciStageCommandProof(ULONG command, ULONG staging) { (VOID)command; (VOID)staging; Stub("XhciStageCommandProof"); return 0; }
VOID XhciDelayMs(PXHCI_EXTENSION ext, ULONG milliseconds) { (VOID)ext; (VOID)milliseconds; Stub("XhciDelayMs"); }

/* The register helpers of xhci_pci.c, on the modelled BAR. */
ULONG XhciRead32(PXHCI_EXTENSION ext, ULONG barOffset)
{
    (void)ext;
    return RdcuSvcRegRead32(Regs, barOffset);
}

ULONG XhciBarReader(PVOID context, ULONG offset)
{
    return XhciRead32((PXHCI_EXTENSION)context, offset);
}

ULONG XhciReadPortsc(PXHCI_EXTENSION ext, ULONG port)
{
    return XhciReadOp(ext, XHCI_OP_PORTSC(port));
}

VOID XhciWritePortsc(PXHCI_EXTENSION ext, ULONG port, ULONG value)
{
    XhciWriteOp(ext, XHCI_OP_PORTSC(port), value);
}

ULONG XhciCommandNoOpSelfTest(PXHCI_EXTENSION ext, ULONG armMode)
{
    (void)ext; (void)armMode;
    CHECK(DeepWork, "only the modeled restart submits a startup No Op");
    return XHCI_CMD_OK;
}

VOID XhciWrite64(PXHCI_EXTENSION ext, ULONG barOffset, ULONG low)
{
    (void)ext;
    RdcuSvcRegWrite32(Regs, barOffset, low);
    RdcuSvcRegWrite32(Regs, barOffset + 4, 0);
}

ULONG XhciReadOp(PXHCI_EXTENSION ext, ULONG opOffset)
{
    return XhciRead32(ext, OPS + opOffset);
}

VOID XhciWriteOp(PXHCI_EXTENSION ext, ULONG opOffset, ULONG value)
{
    (void)ext;
    if (RestoreModel && opOffset == XHCI_OP_USBSTS) {
        Regs[(OPS + opOffset) / 4] &= ~value;
        return;
    }
    RdcuSvcRegWrite32(Regs, OPS + opOffset, value);
}

ULONG XhciReadIr0(PXHCI_EXTENSION ext, ULONG irOffset)
{
    return XhciRead32(ext, RTS + 0x20UL + irOffset);
}

VOID XhciWriteIr0(PXHCI_EXTENSION ext, ULONG irOffset, ULONG value)
{
    (void)ext;
    RdcuSvcRegWrite32(Regs, RTS + 0x20UL + irOffset, value);
}

ULONG XhciWaitForBitsTimed(PXHCI_EXTENSION ext, ULONG barOffset, ULONG mask,
                           ULONG want, ULONG timeoutMs, ULONG *lastValue,
                           ULONG *waitedUs)
{
    ULONG value;

    (void)timeoutMs;
    value = XhciRead32(ext, barOffset);
    if (lastValue != NULL) {
        *lastValue = value;
    }
    if (waitedUs != NULL) {
        *waitedUs = 0;
    }
    return (value & mask) == want;
}

ULONG XhciCommandEvent(PXHCI_EXTENSION ext, const XHCI_TRB *event)
{
    (void)ext;
    if (DeepWork) {
        FenceCommand = XHCI_TRB_GET_COMPLETION(event->Status);
    } else {
        CHECK(0, "no command event in this model");
    }
    return 0;
}

VOID XhciLogNote(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)ext; (void)label; (void)value;
}

VOID XhciLogNoteLocked(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)ext; (void)label; (void)value;
}

VOID XhciRequestControllerResetWhy(PXHCI_EXTENSION ext, ULONG reason,
                                   ULONG slot, ULONG extra)
{
    (void)ext; (void)reason; (void)slot; (void)extra;
    CHECK_EQ(LockDepth, 0, "reset request made with the lock released");
    ResetRequests++;
}

void RdcuSvcStall(RDCU_U32 us) { (void)us; }
RDCU_U32 RdcuSvcClockMs(void) { return 0; }
void RdcuSvcKick(RDCU_HOST *host)
{
    (void)host;
    FenceKick = 1;
}

/* A sleeping work thread advances only the deferred work the host owes. */
RDCU_U32 RdcuSvcSleep(RDCU_HOST *host, RDCU_U32 ms)
{
    (void)host;
    (void)ms;
    if (DeepWork) {
        FenceSleeps++;
        CHECK_EQ(LockDepth, 0, "work sleeps with the controller unlocked");
        if (FenceKick) {
            FenceKick = 0;
            FenceRuns++;
            (void)XhciEventDpc(&Core.Hc, FALSE);
        }
    }
    return RDCU_WAIT_ELAPSED;
}
RDCU_U32 RdcuSvcWaitCancelled(RDCU_HOST *host) { (void)host; return 0; }

/* What the stop and the run reach of xhci_pci.c, xhci_cmd.c and
 * xhci_quirk.c, modelled: register writes on the BAR, the flag update under
 * the lock, no quirk, a PCI command word with bus mastering on, and a
 * quiesce whose command and port halves this model has no part of. */
VOID XhciWrite32(PXHCI_EXTENSION ext, ULONG barOffset, ULONG value)
{
    (void)ext;
    RdcuSvcRegWrite32(Regs, barOffset, value);
}

ULONG XhciWaitForBits(PXHCI_EXTENSION ext, ULONG barOffset, ULONG mask,
                      ULONG want, ULONG timeoutMs, ULONG *lastValue)
{
    return XhciWaitForBitsTimed(ext, barOffset, mask, want, timeoutMs,
                                lastValue, NULL);
}

ULONG XhciQuirkOn(const XHCI_QUIRK_STATE *st, ULONG quirk)
{
    (void)st;
    (void)quirk;
    return 0;
}

ULONG XhciControllerUpdateFlags(PXHCI_EXTENSION ext, ULONG clearMask,
                                ULONG setMask)
{
    XHCI_LOCK_WORD old;
    ULONG previous;

    XhciControllerLockAcquire(ext, &old);
    previous = ext->Flags;
    ext->Flags = (previous & ~clearMask) | setMask;
    XhciControllerLockRelease(ext, old);
    return previous;
}

VOID XhciControllerBeginQuiesce(PXHCI_EXTENSION ext)
{
    (void)ext;
}

MPSTATUS XhciReadPciConfig(PXHCI_EXTENSION ext, ULONG offset, PVOID buffer,
                           ULONG length)
{
    ULONG i;

    (void)ext;
    for (i = 0; i < length; i++) {
        ((PUCHAR)buffer)[i] = 0;
    }
    if (offset == XHCI_PCI_COMMAND && length >= 2) {
        ((PUCHAR)buffer)[0] = 0x06;
    }
    if (offset == XHCI_PCI_INTERRUPT_PIN && length == 1) {
        ((PUCHAR)buffer)[0] = 1;
    }
    return MP_STATUS_SUCCESS;
}

VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *old)
{
    (void)ext;
    CHECK_EQ(LockDepth, 0, "controller lock acquired once");
    LockDepth++;
    *old = 0;
}

VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD old)
{
    (void)ext;
    (void)old;
    CHECK_EQ(LockDepth, 1, "controller lock released once");
    LockDepth--;
}

ULONG HcdSvcEventRing(PXHCI_EXTENSION ext, volatile XHCI_TRB **va, PULONG pa)
{
    (void)ext;
    *va = Events;
    *pa = EVENT_PA;
    return sizeof(Events) / sizeof(Events[0]);
}

VOID XhciRequestControllerResetPlaced(PXHCI_EXTENSION ext, ULONG reason,
                                      ULONG extra, const XHCI_RESET_REC *place)
{
    (void)ext;
    (void)reason;
    (void)extra;
    (void)place;
    CHECK_EQ(LockDepth, 0, "reset asked after the drain's lock is released");
    ResetRequests++;
}

/* Record i given one 1,024-byte IN packet and published through the real
 * engine; *event is its short with residual 100 (924 bytes). */
static int submit(ULONG i, XHCI_TRB *event)
{
    XHCI_ISO_REQUEST req;
    XHCI_ISO_LAYOUT layout;
    XHCI_TRB scratch[2];
    PHCD_XFER x;
    PUSBPORT_ISO_TRANSFER block;

    x = &Pipe.Xfers[i];
    block = &Blocks[i];
    memset(x, 0, sizeof(*x));
    memset(block, 0, sizeof(*block));
    memset(&Clients[i], 0, sizeof(Clients[i]));
    memset(&Packets[i], 0, sizeof(Packets[i]));
    memset(&req, 0, sizeof(req));
    block->Signature = USBPORT_ISO_SIGNATURE;
    block->NumberOfPackets = 1;
    block->Packet[0].Length = 1024;
    block->Packet[0].FragmentCount = 1;
    block->Packet[0].Fragment0Length = 1024;
    block->Packet[0].Fragment0AddressLo = 0x300000UL + 4096UL * i;
    req.Iso = block;
    req.DirectionIn = 1;
    req.MaxPacketSize = 1024;
    req.MaxEsitPayload = 1024;
    req.TdSizeForm = XHCI_TD_SIZE_FORM_PACKETS;
    x->Pipe = &Pipe;
    x->Client = &Clients[i];
    x->State = HCD_XFER_ON_RING;
    x->Engine = 1;
    x->Isoch = 1;
    x->In = 1;
    x->StageCount = 1;
    x->Length = 1024;
    x->StageSeg[0] = Stage;
    x->Client->Length = 1024;
    x->Client->PacketCount = 1;
    x->Client->Packets = &Packets[i];
    Packets[i].Length = 1024;
    if (XhciXferSubmitIso(Pipe.Queue, Pipe.Ring, &req, 1, &x->Xfer,
                          x, scratch, 2, &layout) != XHCI_XFER_OK) {
        CHECK(0, "submit a real isochronous TD");
        return 0;
    }
    memset(event, 0, sizeof(*event));
    event->Param0 = XhciRingTrbPA(Pipe.Ring, x->Xfer.FirstIndex);
    event->Status = (XHCI_CC_SHORT_PACKET << 24) | 100;
    event->Control = XHCI_TRB_TYPE(XHCI_TRB_TYPE_TRANSFER_EVENT) |
                     (Device.SlotId << 24) | (Pipe.Dci << 16) |
                     XHCI_TRB_CYCLE;
    return 1;
}

ULONG HcdThreadCommand(PXHCI_CORE hc, const XHCI_TRB *trb, PULONG control)
{
    PXHCI_EVENT_RING ring = &hc->Hc.EventRing;
    XHCI_TRB *event = &Events[ring->Dequeue];
    ULONG type = XHCI_TRB_GET_TYPE(trb->Control);
    ULONG slot = trb->Control >> 24;
    ULONG dci = (trb->Control >> 16) & 31UL;

    CHECK(DeepWork && (type == XHCI_TRB_TYPE_STOP_EP ||
                       type == XHCI_TRB_TYPE_RESET_EP ||
                       type == XHCI_TRB_TYPE_SET_TR_DEQUEUE ||
                       type == XHCI_TRB_TYPE_CONFIGURE_EP ||
                       type == XHCI_TRB_TYPE_DISABLE_SLOT),
          "configuration sends a command the controller models");
    if (type == XHCI_TRB_TYPE_DISABLE_SLOT) {
        Common[FenceEpOffset / 4] = XHCI_EP_STATE_DISABLED;
    }
    memset(event, 0, sizeof(*event));
    event->Status = XHCI_CC_SUCCESS << 24;
    event->Control = XHCI_TRB_TYPE(XHCI_TRB_TYPE_COMMAND_COMPLETION) |
                     (Device.SlotId << 24) | ring->Ccs;
    FenceCommand = 0;
    /* The IRQ's pass ends before the wait returns to the work thread. */
    (void)XhciEventDpc(&hc->Hc, FALSE);
    *control = event->Control;
    if (FenceCommand == XHCI_CC_SUCCESS) {
        if (type == XHCI_TRB_TYPE_STOP_EP || type == XHCI_TRB_TYPE_RESET_EP) {
            hc->Hc.EndpointDoorbells[slot] &= ~(1UL << dci);
            Common[FenceEpOffset / 4] = XHCI_EP_STATE_STOPPED;
            if (type == XHCI_TRB_TYPE_STOP_EP) {
                FenceStops++;
            }
        } else if (type == XHCI_TRB_TYPE_DISABLE_SLOT) {
            hc->Hc.EndpointDoorbells[slot] = 0;
        }
    }
    return FenceCommand;
}

VOID HcdDmaStreamFree(struct _HCD_CONTROLLER *host, ULONG bytes,
                      RDCU_DEVADDR pa, PVOID va)
{
    (void)host; (void)bytes; (void)pa;
    CHECK(DeepWork && va != NULL, "retired DMA is freed in work context");
    DeepDmaFrees++;
}

ULONG XhciSuspLinkActive(PHCD_USB_DEVICE dev)
{
    return dev == &Device;
}

ULONG HcdEnumLeftInputOk(PXHCI_CORE hc)
{
    return hc == &Core;
}

VOID HcdDeviceSlotParams(PHCD_USB_DEVICE dev, ULONG withHub,
                         PXHCI_SLOT_PARAMS params)
{
    (void)dev; (void)withHub;
    memset(params, 0, sizeof(*params));
    params->Psiv = 1;
    params->RootHubPort = 1;
}

ULONG HcdThreadControl(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                       UCHAR type, UCHAR request, USHORT value,
                       USHORT index, ULONG length, PULONG bytes)
{
    CHECK(hc == &Core && dev == &Device && !type && request == 9 &&
          value == 1 && !index && !length, "replay selects configuration 1");
    *bytes = 0;
    return 1;
}

VOID HcdStagePipeClose(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    (void)hc; (void)pipe;
    CHECK(DeepWork, "fixture closes an unstaged deep pipe");
}

VOID HcdSvcRequestResetWhy(PXHCI_EXTENSION ext, ULONG reason,
                           ULONG slot, ULONG extra, ULONG command)
{
    (void)command;
    XhciRequestControllerResetWhy(ext, reason, slot, extra);
}

static void arm_pipe(void)
{
    memset(&Pipe, 0, sizeof(Pipe));
    memset(Td, 0, sizeof(Td));
    Device.SlotId = 1;
    Device.Pipes[2] = &Pipe;
    Core.SlotDevice[1] = &Device;
    Pipe.Device = &Device;
    Pipe.TransferType = XHCI_PIPE_XFER_ISOCH;
    Pipe.Dci = 2;
    Pipe.XferCount = RECORDS;
    Pipe.Ring = &Pipe.OwnRing;
    Pipe.Queue = &Pipe.OwnQueue;
    InitializeListHead(&Pipe.Held);
    XhciXferQueueInit(Pipe.Queue);
    CHECK_EQ(XhciRingInit(Pipe.Ring, Td, PIPE_PA, 32, XHCI_RING_KIND_ISOCH),
             XHCI_RING_OK, "initialize the isochronous ring");
}

/* A running controller with the fence on, a clean event ring and the pipe
 * armed; record 3 is the publication probe's. */
static int fresh(void)
{
    memset(&Core, 0, sizeof(Core));
    memset(&Device, 0, sizeof(Device));
    memset(Regs, 0, sizeof(Regs));
    memset(Stage, 0xA5, sizeof(Stage));
    InitializeListHead(&Core.DoneList);
    Core.Hc.ResourceBase = (ULONG_PTR)Regs;
    Core.Hc.IoSpaceLength = sizeof(Regs);
    Common = (ULONG *)(((ULONG_PTR)CommonBacking + XHCI_PAGE_SIZE - 1) &
                       ~(ULONG_PTR)(XHCI_PAGE_SIZE - 1));
    Core.Hc.StartVA = (ULONG_PTR)Common;
    Core.Hc.StartPA = 0x400000UL;
    Core.Hc.HcInfo.OperationalOffset = OPS;
    Core.Hc.HcInfo.RuntimeOffset = RTS;
    Core.Hc.HcInfo.MaxSlots = 1;
    Core.Hc.Signature = XHCI_EXTENSION_SIGNATURE;
    Core.Hc.IsoFenceEnabled = 1;
    Core.Hc.Flags = XHCI_EXT_FLAG_INITIALIZED | XHCI_EXT_FLAG_RUNNING;
    Regs[(OPS + XHCI_OP_USBCMD) / 4] = XHCI_USBCMD_RS;
    if (xhciProgramEventRing(&Core.Hc) != XHCI_RING_OK) {
        CHECK(0, "program the initial event ring");
        return 0;
    }
    arm_pipe();
    ResetRequests = Probes = ProbesRefused = 0;
    NextCount = 0;
    Unexpected = 0;
    Wakes = 0;
    return 1;
}

/* The first pass's events: shorts on records 0 and 1, then vendor events
 * to the drain's bound; record 2 stays queued, *tail its short. */
static int load_first(XHCI_TRB *tail)
{
    XHCI_TRB event;
    ULONG i;

    for (i = 0; i < 2; i++) {
        if (!submit(i, &event)) {
            return 0;
        }
        Events[i] = event;
    }
    if (!submit(2, tail)) {
        return 0;
    }
    for (i = 2; i < XHCI_DPC_MAX_EVENTS; i++) {
        memset(&Events[i], 0, sizeof(Events[i]));
        Events[i].Control = XHCI_TRB_TYPE(VENDOR_EVENT) | XHCI_TRB_CYCLE;
    }
    /* By default the continuation holds one vendor event. */
    memset(&Next[0], 0, sizeof(Next[0]));
    Next[0].Control = XHCI_TRB_TYPE(VENDOR_EVENT);
    NextCount = 1;
    return 1;
}

/* The first pass: it ends at its bound with the continuation's events
 * (Next, written at its first mid-drain ERDP) pending. */
static void first_pass(VOID)
{
    ULONG done;

    ProbeCredits = 1;
    done = 0;
    (void)XhciEventDpcDrained(&Core.Hc, FALSE, &done);
    CHECK_EQ(done, XHCI_DPC_MAX_EVENTS, "the first pass ends at its bound");
    CHECK_EQ(Core.Hc.IsoDrainPending, 1, "the verdict waits for the continuation");
    CHECK(Core.Hc.IsoDrainHead == &Pipe.Xfers[0].Xfer &&
          Pipe.Xfers[0].Xfer.Next == &Pipe.Xfers[1].Xfer &&
          Core.Hc.IsoDrainTail == &Pipe.Xfers[1].Xfer,
          "both retired results held, in order");
    CHECK_EQ(Blocks[0].Packet[0].LengthTransferred, 924,
             "the short measured provisionally");
    CHECK(IsListEmpty(&Core.DoneList), "no completion before the verdict");
    CHECK(Probes != 0 && ProbesRefused == Probes,
          "no publication into retired slots at any ERDP of the pass");
    CHECK_EQ(NextCount, 0, "the continuation's events written");
}

/* Context: the test's. How often record i is on the done list. */
static ULONG done_count(ULONG i)
{
    PLIST_ENTRY e;
    ULONG n;

    n = 0;
    for (e = Core.DoneList.Flink; e != &Core.DoneList; e = e->Flink) {
        n += (e == &Pipe.Xfers[i].Link);
    }
    return n;
}

/* The records 0 to 2 released once each with zero Actual, no staged copy
 * and status `status` (the loss status for 0 and 1; `last` for 2). */
static void check_released(LONG last)
{
    ULONG i;

    for (i = 0; i < 3; i++) {
        CHECK_EQ(done_count(i), 1, "each record released once");
        CHECK_EQ(Pipe.Xfers[i].Xfer.BytesTransferred, 0,
                 "no untrusted Actual at release");
        CHECK_EQ(Blocks[i].Packet[0].LengthTransferred, 0,
                 "the packet's Actual discarded");
        CHECK_EQ(Pipe.Xfers[i].StageEvent, 0, "no staged copy at release");
    }
    CHECK_EQ(Pipe.Xfers[0].Xfer.UsbdStatus, XHCI_USBD_STATUS_INTERNAL_HC_ERROR,
             "a held result released with the loss status");
    CHECK_EQ(Pipe.Xfers[1].Xfer.UsbdStatus, XHCI_USBD_STATUS_INTERNAL_HC_ERROR,
             "the second held result released with the loss status");
    CHECK_EQ(Pipe.Xfers[2].Xfer.UsbdStatus, last,
             "the queued record drained with its status");
    CHECK(Core.Hc.IsoDrainHead == NULL && Core.Hc.IsoDrainTail == NULL &&
          Core.Hc.IsoLostHead == NULL, "no held or lost link left");
}

/* The restart: a clean event ring, the controller run, then one short on a
 * fresh ring measured and retired normally. */
static void restart_and_short(void)
{
    XHCI_TRB event;
    ULONG done;
    PLIST_ENTRY e;

    ProbeCredits = 0;
    CHECK_EQ(xhciProgramEventRing(&Core.Hc), XHCI_RING_OK,
             "the restart programs a clean event ring");
    CHECK_EQ(Core.Hc.IsoLossLatched, 0, "the clean ring clears the latch");
    CHECK_EQ(Core.Hc.IsoDrainPending, 0, "and the owed verdict");
    CHECK(xhciRunController(&Core.Hc, &done, NULL, 0), "the controller runs again");
    Core.Hc.Flags |= XHCI_EXT_FLAG_INITIALIZED;
    InitializeListHead(&Core.DoneList);
    arm_pipe();
    if (!submit(3, &event)) {
        return;
    }
    Events[0] = event;
    (void)XhciEventDpc(&Core.Hc, FALSE);
    CHECK_EQ(Blocks[3].Packet[0].LengthTransferred, 924,
             "a short after the restart measured normally");
    e = Core.DoneList.Flink;
    CHECK(e == &Pipe.Xfers[3].Link && e->Flink == &Core.DoneList,
          "only the new short retired after the restart");
    CHECK_EQ(Pipe.Xfers[3].Xfer.Flags & XHCI_XFER_FLAG_ISO_LOST, 0,
             "the new result not marked lost");
}

static void loss_case(ULONG type, ULONG code)
{
    XHCI_TRB tail;
    LONG usbd;

    if (!fresh() || !load_first(&tail)) {
        return;
    }
    /* The loss and the surviving tail, written once the pass freed slots. */
    memset(&Next[0], 0, sizeof(Next[0]));
    Next[0].Control = XHCI_TRB_TYPE(type);
    Next[0].Status = code << 24;
    if (type == XHCI_TRB_TYPE_TRANSFER_EVENT) {
        Next[0].Param0 = tail.Param0;
        Next[0].Control |= (Device.SlotId << 24) | (Pipe.Dci << 16);
    }
    Next[1] = tail;
    NextCount = 2;
    first_pass();

    /* A cancel racing the drain: every record marked, nothing delivered. */
    CHECK_EQ(HcdIoPipeCancelAll(&Core, &Pipe, HCD_USBD_CANCELED), 3,
             "the cancel marks the held and the queued records");
    CHECK(IsListEmpty(&Core.DoneList), "the cancel delivers no held result");
    CHECK(Core.Hc.IsoDrainHead == &Pipe.Xfers[0].Xfer,
          "the held results stay held through the cancel's marks");

    ProbesRefused = Probes = 0;
    (void)XhciEventDpc(&Core.Hc, FALSE);
    CHECK_EQ(Core.Hc.IsoLossLatched, 1, "the loss latched");
    CHECK_EQ(ResetRequests, 1, "one reset asked for the loss");
    CHECK(Probes != 0 && ProbesRefused == Probes,
          "publication refused through the loss");
    CHECK_EQ(Blocks[2].Packet[0].LengthTransferred, 0,
             "the surviving tail not measured");
    CHECK(Core.Hc.IsoDrainHead == NULL && Core.Hc.IsoDrainTail == NULL,
          "the verdict empties the held list");
    CHECK(Core.Hc.IsoLostHead != NULL, "the held results go to recovery");
    CHECK((Pipe.Xfers[2].Xfer.Flags & XHCI_XFER_FLAG_ISO_LOST) != 0,
          "the outstanding record marked lost");
    CHECK(IsListEmpty(&Core.DoneList), "the verdict releases no DMA");

    CHECK_EQ(XhciStopController(&Core.Hc), 1, "the controller stop proves halt");
    CHECK_EQ(Core.Hc.IsoLossLatched, 1, "the stop keeps the latch");
    CHECK_EQ(hcdIsoPublish(&Core, &Pipe, &Pipe.Xfers[RECORDS - 1]),
             XHCI_XFER_BUSY, "no credit reused before the clean ring");

    /* The stop's drain of the device, met twice. */
    usbd = XHCI_USBD_STATUS_DEV_NOT_RESPONDING;
    HcdIoDrainPipe(&Core, &Pipe, usbd);
    HcdIoDrainPipe(&Core, &Pipe, usbd);
    check_released(XHCI_USBD_STATUS_INTERNAL_HC_ERROR);
    restart_and_short();
    CHECK_EQ(ResetRequests, 1, "only the one reset asked");
    CHECK_EQ(Unexpected, 0, "no stub reached");
    if (Unexpected != 0) {
        printf("  last stub reached: %s\n", LastStub);
    }
}

static void reset_case(void)
{
    XHCI_TRB tail;
    XHCI_TRB event;
    ULONG i;

    if (!fresh() || !load_first(&tail)) {
        return;
    }
    first_pass();
    CHECK_EQ(XhciStopController(&Core.Hc), 1, "the controller stop proves halt");
    CHECK_EQ(xhciProgramEventRing(&Core.Hc), XHCI_RING_OK,
             "the reset's restart programs a clean event ring");
    CHECK(Core.Hc.IsoDrainHead == NULL && Core.Hc.IsoDrainTail == NULL,
          "the clean ring leaves no held result");
    CHECK(Core.Hc.IsoLostHead == &Pipe.Xfers[1].Xfer &&
          Pipe.Xfers[1].Xfer.Next == &Pipe.Xfers[0].Xfer,
          "the held results join the lost records");
    for (i = 0; i < 2; i++) {
        CHECK((Pipe.Xfers[i].Xfer.Flags & XHCI_XFER_FLAG_ISO_LOST) != 0,
              "a held result marked lost at the reset");
        CHECK_EQ(Blocks[i].Packet[0].LengthTransferred, 0,
                 "its provisional Actual discarded");
    }
    CHECK_EQ(Core.Hc.IsoDrainPending, 0, "no verdict owed on the new ring");
    /* A drain on the new ring with no loss: its verdict retires only what
     * it held itself. */
    memset(&event, 0, sizeof(event));
    event.Control = XHCI_TRB_TYPE(VENDOR_EVENT) | XHCI_TRB_CYCLE;
    Events[0] = event;
    (void)XhciEventDpc(&Core.Hc, FALSE);
    CHECK(IsListEmpty(&Core.DoneList),
          "the next verdict retires no result of the old ring");
    HcdIoDrainPipe(&Core, &Pipe, XHCI_USBD_STATUS_DEV_NOT_RESPONDING);
    HcdIoDrainPipe(&Core, &Pipe, XHCI_USBD_STATUS_DEV_NOT_RESPONDING);
    check_released(XHCI_USBD_STATUS_DEV_NOT_RESPONDING);
    CHECK_EQ(Unexpected, 0, "no stub reached");
    if (Unexpected != 0) {
        printf("  last stub reached: %s\n", LastStub);
    }
}

static void cancel_case(void)
{
    XHCI_TRB tail;

    if (!fresh() || !load_first(&tail)) {
        return;
    }
    first_pass();
    CHECK_EQ(HcdIoPipeCancelAll(&Core, &Pipe, HCD_USBD_CANCELED), 3,
             "the cancel marks the held and the queued records");
    /* The thread's drain once the endpoint stopped. */
    HcdIoDrainPipe(&Core, &Pipe, HCD_USBD_CANCELED);
    CHECK(Core.Hc.IsoDrainHead == NULL && Core.Hc.IsoDrainTail == NULL,
          "the cancel's drain takes the pipe's held results");
    CHECK_EQ(Core.Hc.IsoDrainPending, 1, "the drain's verdict still owed");
    (void)XhciEventDpc(&Core.Hc, FALSE);
    CHECK_EQ(Core.Hc.IsoDrainPending, 0, "the continuation's verdict given");
    check_released(HCD_USBD_CANCELED);
    CHECK_EQ(ResetRequests, 0, "no reset without a loss");
    CHECK_EQ(Unexpected, 0, "no stub reached");
    if (Unexpected != 0) {
        printf("  last stub reached: %s\n", LastStub);
    }
}

#define DEEP_PACKETS 328UL
#define DEEP_TRBS (2UL * DEEP_PACKETS + 3UL)

static struct {
    HCD_PIPE Pipe;
    HCD_XFER More[HCD_ISO_DEEP_MOST_XFERS - HCD_PIPE_XFERS];
} DeepPipe;
static struct {
    HCD_ISO_ARENA Arena;
    XHCI_ISO_SLOT More[DEEP_PACKETS - 1];
} DeepArena;
static XHCI_TRB DeepRing[DEEP_TRBS];
static RDCU_DEVADDR DeepPages[DEEP_PACKETS + 1];
static ULONG LegacyUsbd[HCD_ISO_PIPE_XFERS][DEEP_PACKETS];
static RDCU_XFER DeepClients[HCD_ISO_DEEP_MOST_XFERS];
static RDCU_ISO_PACKET DeepPackets[HCD_ISO_DEEP_MOST_XFERS][DEEP_PACKETS];

static PHCD_PIPE deep_arm(void)
{
    PHCD_PIPE p;

    if (!fresh()) {
        return NULL;
    }
    memset(&DeepPipe, 0, sizeof(DeepPipe));
    memset(DeepRing, 0, sizeof(DeepRing));
    p = &DeepPipe.Pipe;
    p->Device = &Device;
    Device.Pipes[2] = p;
    p->Dci = 2;
    p->TransferType = XHCI_PIPE_XFER_ISOCH;
    p->XferCount = HCD_ISO_DEEP_XFERS;
    p->Iso = (PHCD_ISO_BLOCK)(PVOID)&DeepArena.Arena;
    p->IsoMaxPackets = DEEP_PACKETS;
    p->Ep.Interval = 3;
    p->Ep.MaxPacketSize = 1023;
    p->Ep.MaxEsitPayload = 1023;
    p->Ep.DirectionIn = 1;
    Core.IsoQueueMs = 320;
    Core.Hc.HcInfo.HciVersion = XHCI_HCIVERSION_1_0;
    p->Ring = &p->OwnRing;
    p->Queue = &p->OwnQueue;
    InitializeListHead(&p->Held);
    HcdIsoSlotsInit(&DeepArena.Arena, DEEP_PACKETS);
    XhciXferQueueInit(p->Queue);
    CHECK_EQ(XhciRingInit(p->Ring, DeepRing, PIPE_PA, DEEP_TRBS,
                          XHCI_RING_KIND_ISOCH), XHCI_RING_OK,
             "initialize deep segment");
    return p;
}

static void deep_client_success(RDCU_XFER *req);
static void deep_client_refused(RDCU_XFER *req);

/* Exercise the real direct fill and publication under the host's record
 * ownership. Each split packet starts two bytes before a page boundary. */
static void deep_submit(PHCD_PIPE p, ULONG index, ULONG count, ULONG split)
{
    PHCD_XFER x;
    RDCU_XFER *t;
    XHCI_LOCK_WORD old;
    ULONG i;
    ULONG stride;

    x = &p->Xfers[index];
    t = &DeepClients[index];
    memset(t, 0, sizeof(*t));
    t->Complete = Core.IsoQueueMs == 0 && count == 63
                      ? deep_client_refused : deep_client_success;
    x->Pipe = p;
    x->Client = t;
    x->Isoch = x->In = x->Asap = 1;
    stride = split ? RDCU_PAGE_SIZE : 16UL;
    t->Length = x->Length = (count - 1UL) * stride +
                             (p->Ep.MaxEsitPayload == 1 ? 1UL : 4UL);
    t->DevAddr = 0x300000UL;
    if (split == 2) {
        /* One contiguous run instead of a page list. */
        t->DevAddr += RDCU_PAGE_SIZE - 2UL;
    } else if (split) {
        t->Pages = DeepPages;
        t->PageCount = count + 1UL;
        t->PageOffset = RDCU_PAGE_SIZE - 2UL;
        for (i = 0; i <= count; i++) {
            DeepPages[i] = 0x300000UL + i * 2UL * RDCU_PAGE_SIZE;
        }
    }
    t->PacketCount = count;
    t->Packets = DeepPackets[index];
    if (!HCD_ISO_DEEP(p)) {
        t->Core[HCD_XFER_ISO_USBD] = (RDCU_UPTR)LegacyUsbd[index];
    }
    for (i = 0; i < count; i++) {
        t->Packets[i].Length = p->Ep.MaxEsitPayload == 1 ? 1 : 4;
        t->Packets[i].Offset = i * stride;
    }
    if (HCD_ISO_DEEP(p)) {
        XhciControllerLockAcquire(&Core.Hc, &old);
        HcdIsoSlotsTakeLocked(x, count);
        XhciControllerLockRelease(&Core.Hc, old);
    } else if (Core.IsoQueueMs == 0) {
        /* The legacy adapter plans its single direct-map chunk first. */
        x->Offset = 0;
        x->StagePage = (ULONG)t->DevAddr & (RDCU_PAGE_SIZE - 1UL);
        CHECK(hcdPlanChunk(&Core, x) && x->Chunk == x->Length,
              "legacy mapping covers the full request");
    }
    XhciXferStart(&Core, x);
}

/* Model one Transfer Event per packet's IOC TRB. The deferred entry
 * publishes ERDP and delivers the group's result through the done pass. */
static void deep_complete(PHCD_XFER x, ULONG split, ULONG shortAt)
{
    PXHCI_EVENT_RING ring = &Core.Hc.EventRing;
    PHCD_PIPE p = x->Pipe;
    ULONG index = x->Xfer.FirstIndex;
    ULONG at = ring->Dequeue;
    ULONG cycle = ring->Ccs;
    ULONG i;

    if (x->State != HCD_XFER_ON_RING) {
        CHECK(0, "the submitted group is on the ring");
        return;
    }
    for (i = 0; i < x->Client->PacketCount; i++) {
        if (x->Xfer.IsoPadCount != 0 && index == x->Xfer.IsoPadIndex) {
            index = 0;                  /* the wrap's padding */
        }
        if (split) {
            index = XhciRingNextIndex(p->Ring, index);
        }
        Events[at].Param0 = XhciRingTrbPA(p->Ring, index);
        Events[at].Param1 = 0;
        Events[at].Status = (i == shortAt) ? (XHCI_CC_SHORT_PACKET << 24) | 1UL
                                         : XHCI_CC_SUCCESS << 24;
        Events[at].Control = XHCI_TRB_TYPE(XHCI_TRB_TYPE_TRANSFER_EVENT) |
                             (Device.SlotId << 24) | (p->Dci << 16) | cycle;
        if (++at == ring->Trbs) {
            at = 0;
            cycle ^= 1UL;
        }
        index = XhciRingNextIndex(p->Ring, index);
    }
    (void)XhciEventDpc(&Core.Hc, FALSE);
    CHECK(x->State == HCD_XFER_FREE, "the clean drain returns the group");
}

static void deep_client_success(RDCU_XFER *req)
{
    CHECK_EQ(req->Status, RDCU_OK, "client receives the completed group");
}

static void deep_client_refused(RDCU_XFER *req)
{
    CHECK(req->Status != RDCU_OK, "baseline request fails at ring capacity");
}

static void deep_client_done(RDCU_XFER *req)
{
    CHECK_EQ(req->Status, RDCU_E_CANCELLED, "client receives cancellation");
    ClientEnds++;
}

static void deep_configure_model(PHCD_PIPE p)
{
    XHCI_HC_LAYOUT *layout = &Core.Hc.Layout;

    layout->MaxSlotsEn = 1;
    layout->ContextSize = 32;
    layout->DeviceContextOffset = 512;
    layout->PoolRingCount = 1;
    layout->PoolRingTrbs = 64;
    layout->PoolRingOffset = 1024;
    layout->InputContextOffset = 2048;
    layout->InputContextBytes = 1056;
    CHECK_EQ(XhciEndpointContextOffset(layout, 1, p->Dci, &FenceEpOffset),
             XHCI_LAYOUT_OK, "locate the model endpoint's state");
    Common[FenceEpOffset / 4] = XHCI_EP_STATE_RUNNING;
    Common[FenceEpOffset / 4 + 2] = PIPE_PA | 1UL;
    FenceKick = FenceSleeps = FenceRuns = FenceStops = 0;
    AbortEnds = DeepDmaFrees = ClientEnds = 0;
    p->IsoPageVa = DeepRing;
    p->IsoPagePa = PIPE_PA;
    p->IsoPageBytes = sizeof(DeepRing);
    p->Ep.EpType = XHCI_EP_TYPE_ISOCH_OUT;
    p->Ep.AverageTrbLength = 4;
    InitializeListHead(&Device.Ep0Pipe.Held);
    DeepEndStatus = HCD_USBD_CANCELED;
    DeepWork = 1;
}

static void deep_groups(void)
{
    PHCD_PIPE p;
    XHCI_LOCK_WORD old;
    ULONG i;
    ULONG index;

    p = deep_arm();
    if (p == NULL) {
        return;
    }
    deep_configure_model(p);
    for (i = 0; i < 20; i++) {
        deep_submit(p, i, 16, 0);
        DeepClients[i].Complete = deep_client_done;
    }
    CHECK(p->Queue->Count == 20 && DeepArena.Arena.Free == 8,
          "all 20 groups publish before any completion");
    if (p->Queue->Count != 20) {
        DeepWork = 0;
        return;
    }
    /* The controller has not reflected the last producer doorbell yet. */
    Common[FenceEpOffset / 4] = XHCI_EP_STATE_STOPPED;
    CHECK(xhciEndpointRung(&Core.Hc, Device.SlotId, p->Dci),
          "deep publication records doorbell evidence");
    XhciControllerLockAcquire(&Core.Hc, &old);
    XhciXferMarkLocked(&Core, &p->Xfers[10]);
    Core.CancelWork = 1;
    XhciControllerLockRelease(&Core.Hc, old);
    HcdCfgCancelService(&Core);
    CHECK_EQ(FenceStops, 1, "cancel stops the producer with stale Stopped state");
    CHECK(p->Queue->Count == 19 && DeepArena.Arena.Free == 24 &&
          ClientEnds == 1 && FenceRuns == 1,
          "a middle cancellation uses the stop fence and returns just its packet chain");
    if (ClientEnds != 1) {
        DeepWork = 0;
        return;
    }
    deep_submit(p, 10, 24, 0);
    DeepClients[10].Complete = deep_client_done;
    CHECK(DeepArena.Arena.Free == 0 && p->Queue->Count == 20,
          "a new request uses the returned slots while the survivors remain queued");
    CHECK_EQ(hcdCfgAbort(&Core, &Device, p, HCD_USBD_CANCELED),
             XHCI_USBD_STATUS_SUCCESS, "abort the surviving requests");
    CHECK_EQ(FenceStops, 2, "abort stops the producer after it is rung again");
    CHECK(!xhciEndpointRung(&Core.Hc, Device.SlotId, p->Dci),
          "successful Stop retires the producer evidence");
    CHECK(ClientEnds == 21 && DeepArena.Arena.Free == DEEP_PACKETS,
          "each published request completes exactly once");
    index = DeepArena.Arena.Head;
    for (i = 0; i < DEEP_PACKETS && index < DEEP_PACKETS; i++) {
        index = DeepArena.Arena.Slots[index].Next;
    }
    CHECK(i == DEEP_PACKETS && index == XHCI_ISO_SLOT_END,
          "free chain contains exactly P distinct in-range slots");

    deep_submit(p, 0, 1, 0);
    DeepClients[0].Complete = deep_client_done;
    Common[FenceEpOffset / 4] = XHCI_EP_STATE_STOPPED;
    HcdIoPipePause(&Core, p);
    CHECK(hcdCfgResetQuietAs(&Core, &Device, p, HCD_USBD_CANCELED),
          "RESET_PORT quiets a rung producer with stale Stopped state");
    CHECK_EQ(FenceStops, 3, "RESET_PORT stops it before the fence");
    CHECK(FenceRuns == 3 && !p->Queue->Count &&
          !xhciEndpointRung(&Core.Hc, Device.SlotId, p->Dci),
          "RESET_PORT fences and drains the stopped producer");
    DeepWork = 0;
}

/* xHCI 1.2 sections 5.3, 5.4 and 7.2. One USB 2 protocol port,
 * with a 4 KiB page size and the fixture's fixed BAR windows. */
static ULONG deep_restart(void)
{
    MPSTATUS status;

    Regs[XHCI_CAP_CAPLENGTH / 4] = (XHCI_HCIVERSION_1_0 << 16) | OPS;
    Regs[XHCI_CAP_HCSPARAMS1 / 4] = 0x01000101UL;
    Regs[XHCI_CAP_HCCPARAMS1 / 4] = (0x500UL / 4UL) << 16;
    Regs[XHCI_CAP_DBOFF / 4] = 0x800UL;
    Regs[XHCI_CAP_RTSOFF / 4] = RTS;
    Regs[(OPS + XHCI_OP_PAGESIZE) / 4] = 1;
    Regs[0x500 / 4] = 0x02000002UL;
    Regs[0x504 / 4] = 0x20425355UL;
    Regs[0x508 / 4] = 0x00000101UL;
    status = XhciInitController(&Core.Hc, NULL);
    if (status != MP_STATUS_SUCCESS) {
        printf("reinit failed at step %lu, status %lu\n",
               Core.Hc.InitStep, Core.Hc.InitStatus);
        return 0;
    }
    return 1;
}

/* One transfer event and its complete deferred pass. */
static void pipe_event(PHCD_PIPE p, ULONG index, ULONG cc, ULONG residual)
{
    PXHCI_EVENT_RING ring = &Core.Hc.EventRing;
    XHCI_TRB *event = &Events[ring->Dequeue];

    event->Param0 = XhciRingTrbPA(p->Ring, index);
    event->Param1 = 0;
    event->Status = (cc << 24) | residual;
    event->Control = XHCI_TRB_TYPE(XHCI_TRB_TYPE_TRANSFER_EVENT) |
                     (Device.SlotId << 24) | (p->Dci << 16) | ring->Ccs;
    (void)XhciEventDpc(&Core.Hc, FALSE);
}

static void deep_split_tail(void)
{
    PHCD_PIPE p = deep_arm();
    PHCD_XFER x;
    ULONG tail;

    if (p == NULL) {
        return;
    }
    deep_configure_model(p);
    DeepEndStatus = XHCI_USBD_STATUS_SUCCESS;
    deep_submit(p, 0, 1, 1);
    x = &p->Xfers[0];
    x->Client->Complete = deep_client_success;
    tail = x->Xfer.LastIndex;
    pipe_event(p, x->Xfer.FirstIndex, XHCI_CC_SHORT_PACKET, 1);
    CHECK(x->State == HCD_XFER_ON_RING && p->Queue->Count == 1 &&
          DeepArena.Arena.Free == DEEP_PACKETS - 1 && AbortEnds == 0,
          "a clean drain cannot return the chain before the split IOC");
    if (p->Queue->Count == 1) {
        pipe_event(p, tail, XHCI_CC_SUCCESS, 0);
        CHECK(AbortEnds == 1 && DeepArena.Arena.Free == DEEP_PACKETS &&
              DeepPackets[0][0].Actual == 1, "tail returns the measured short once");
        CHECK_EQ((ULONG)DeepArena.Arena.Slots[DeepArena.Arena.Head].Status,
                 XHCI_USBD_STATUS_SUCCESS,
                 "the slot has the reported status, a short being a success");
    }
    DeepWork = 0;
}

/* A pipe of 32 records, all on the ring, all cancelled in one pass. */
static void deep_records(void)
{
    PHCD_PIPE p = deep_arm();
    XHCI_LOCK_WORD old;
    ULONG i;

    if (p == NULL) {
        return;
    }
    p->XferCount = HCD_ISO_DEEP_MOST_XFERS;
    deep_configure_model(p);
    for (i = 0; i < HCD_ISO_DEEP_MOST_XFERS; i++) {
        deep_submit(p, i, 10, 0);
        DeepClients[i].Complete = deep_client_done;
    }
    CHECK(p->Queue->Count == HCD_ISO_DEEP_MOST_XFERS && DeepArena.Arena.Free == 8,
          "32 requests are on the ring");
    XhciControllerLockAcquire(&Core.Hc, &old);
    for (i = 0; i < HCD_ISO_DEEP_MOST_XFERS; i++) {
        XhciXferMarkLocked(&Core, &p->Xfers[i]);
    }
    Core.CancelWork = 1;
    XhciControllerLockRelease(&Core.Hc, old);
    HcdCfgCancelService(&Core);
    CHECK(p->Queue->Count == 0 && ClientEnds == HCD_ISO_DEEP_MOST_XFERS &&
          FenceStops == 1 && DeepArena.Arena.Free == DEEP_PACKETS,
          "one cancel takes every marked record");
    DeepWork = 0;
}

/* Full-speed sound as a host keeps it: 20 requests of sixteen 1 ms packets
 * on the 328-packet ring, the oldest completed and submitted again for
 * several laps, from the fill to the client's callback. */
static void deep_sound(ULONG split)
{
    PHCD_PIPE p = deep_arm();
    ULONG step, i, bad;

    if (p == NULL) {
        return;
    }
    deep_configure_model(p);
    DeepEndStatus = XHCI_USBD_STATUS_SUCCESS;
    bad = 0;
    for (step = 0; step < 20; step++) {
        deep_submit(p, step, 16, split);
    }
    CHECK(p->Queue->Count == 20 && DeepArena.Arena.Free == 8,
          "320 packets of sound are queued");
    for (step = 0; step < 100 && p->Queue->Count == 20; step++) {
        i = step % 20;
        deep_complete(&p->Xfers[i], split, step % 16);
        if (AbortEnds != step + 1 ||
            DeepPackets[i][step % 16].Actual != 3 ||
            DeepPackets[i][(step + 1) % 16].Actual != 4 ||
            DeepPackets[i][15].Status != RDCU_OK) {
            bad++;
        }
        deep_submit(p, i, 16, split);
    }
    CHECK(step == 100 && p->Queue->Count == 20, "sound runs five times round its requests");
    CHECK_EQ(bad, 0, "every packet has its own bytes and status");
    DeepWork = 0;
}

/* The model fetches the cancelled suffix before reporting a dry ring.
 * A data TRB still owned by the controller would execute instead. */
static void fetch_cancelled_suffix(PHCD_PIPE p, ULONG index, ULONG slots)
{
    ULONG count = 0;

    while (index != p->Ring->Enqueue && count < slots) {
        ULONG control = p->Ring->Base[index].Control;
        CHECK((control & XHCI_TRB_CYCLE) != 0 &&
              XHCI_TRB_GET_TYPE(control) == XHCI_TRB_TYPE_NOOP &&
              (control & XHCI_TRB_IOC) == 0,
              "each fetched cancelled TRB is an executable, silent No Op");
        if (!(control & XHCI_TRB_CYCLE) ||
            XHCI_TRB_GET_TYPE(control) != XHCI_TRB_TYPE_NOOP ||
            (control & XHCI_TRB_IOC)) {
            return;
        }
        index = XhciRingNextIndex(p->Ring, index);
        count++;
    }
    CHECK(count == slots && index == p->Ring->Enqueue,
          "controller consumed the whole cancelled suffix");
    if (count == slots && index == p->Ring->Enqueue) {
        pipe_event(p, index, XHCI_CC_RING_UNDERRUN, 0);
    }
}

static void trailing_cancel(ULONG legacy)
{
    PHCD_PIPE p = deep_arm();
    XHCI_LOCK_WORD old;
    ULONG tail, slots;

    if (p == NULL) {
        return;
    }
    deep_configure_model(p);
    if (legacy) {
        p->IsoPageVa = NULL;
        p->XferCount = HCD_ISO_PIPE_XFERS;
        p->IsoMaxPackets = 31;
        p->IsoBlockBytes = XhciXferIsoBlockBytes(p->IsoMaxPackets);
        p->Iso = (PHCD_ISO_BLOCK)calloc(p->XferCount, p->IsoBlockBytes);
        CHECK(p->Iso != NULL, "allocate legacy packet blocks");
        if (p->Iso == NULL) {
            DeepWork = 0;
            return;
        }
    } else {
        p->Ep.MaxEsitPayload = p->Ep.MaxPacketSize = 1;
    }
    CHECK_EQ(XhciRingInit(p->Ring, DeepRing, PIPE_PA,
                          legacy ? 64 : DEEP_PACKETS + 2,
                          XHCI_RING_KIND_ISOCH), XHCI_RING_OK,
             "initialize transfer ring");
    deep_submit(p, 0, 1, 0);
    deep_submit(p, 1, p->IsoMaxPackets - 1, legacy);
    tail = p->Xfers[1].Xfer.FirstIndex;
    slots = legacy ? 60 : DEEP_PACKETS - 1;
    DeepClients[1].Complete = deep_client_done;
    CHECK(p->Queue->Count == 2 && p->Xfers[1].Xfer.TrbCount == slots,
          "both groups published and the trailing group has the expected TRBs");
    XhciControllerLockAcquire(&Core.Hc, &old);
    XhciXferMarkLocked(&Core, &p->Xfers[1]);
    Core.CancelWork = 1;
    XhciControllerLockRelease(&Core.Hc, old);
    HcdCfgCancelService(&Core);
    CHECK(p->Queue->Count == 1 && ClientEnds == 1,
          "stop and cancel leave just the front group");
    if (p->Queue->Count == 1 && ClientEnds == 1) {
        DeepEndStatus = XHCI_USBD_STATUS_SUCCESS;
        deep_complete(&p->Xfers[0], 0, DEEP_PACKETS);
        CHECK(XhciRingFree(p->Ring) == (legacy ? 2UL : 1UL),
              "completion alone leaves the No Ops owned");
        fetch_cancelled_suffix(p, tail, slots);
        CHECK(XhciRingFree(p->Ring) == XhciRingCapacity(p->Ring),
              "only the dry event frees the cancelled positions");
        deep_submit(p, 0, p->IsoMaxPackets, legacy);
        CHECK(p->Queue->Count == 1 && p->Xfers[0].State == HCD_XFER_ON_RING &&
              p->Xfers[0].Xfer.TrbCount == (legacy ? 62 : DEEP_PACKETS),
              "a full request fits after the controller runs dry");
        if (p->Queue->Count == 1) {
            deep_complete(&p->Xfers[0], legacy, DEEP_PACKETS);
        }
    }
    if (legacy) {
        free(p->Iso);
    }
    DeepWork = 0;
}

static void legacy_close(ULONG wide, ULONG queueMs)
{
    PHCD_PIPE p = deep_arm();
    PHCD_PIPE retired;
    XHCI_TRB command;
    ULONG control;

    if (p == NULL) {
        return;
    }
    deep_configure_model(p);
    Core.IsoQueueMs = queueMs;
    Core.IsoWideRings = 1;
    retired = (PHCD_PIPE)calloc(1, XhciPipeRecordBytes(HCD_ISO_PIPE_XFERS));
    CHECK(retired != NULL, "allocate a legacy producer");
    if (retired == NULL) {
        DeepWork = 0;
        return;
    }
    retired->Device = &Device;
    retired->Dci = 2;
    retired->TransferType = XHCI_PIPE_XFER_ISOCH;
    retired->XferCount = HCD_ISO_PIPE_XFERS;
    retired->IsoWideRing = wide;
    retired->IsoPublished = 1;
    retired->IsoCount = 71;
    retired->Ring = &retired->OwnRing;
    retired->Queue = &retired->OwnQueue;
    InitializeListHead(&retired->Held);
    Device.Pipes[2] = retired;
    XhciPoolInit(&Core.Hc.RingPool);
    CHECK_EQ(XhciPoolAcquire(&Core.Hc.RingPool, 1, 0, &retired->PoolIndex),
             XHCI_POOL_OK, "reserve the closed pipe's pool index");
    Device.PoolRings = 1;
    Core.IsoCapOut = 895;
    Core.IsoWideCapOut = wide ? 71 : 0;
    XhciTrbDisableSlot(&command, Device.SlotId);
    CHECK_EQ(HcdThreadCommand(&Core, &command, &control), XHCI_CC_SUCCESS,
             "Disable Slot's completion drains before the close");
    HcdCfgDeviceGone(&Core, &Device);
    CHECK((FenceKick != 0) == (queueMs != 0) && Core.IsoCreditsPending == 71 && Core.IsoCapOut == 895,
          "legacy or wide close schedules a drain while holding its charge");
    (void)RdcuSvcSleep(NULL, 1);
    if (queueMs != 0) {
        CHECK(Core.IsoCapOut == 824 && !Core.IsoCreditsPending && !Core.IsoWideCapOut,
              "the requested drain restores the producer credits");
    } else {
        CHECK(Core.IsoCapOut == 895 && Core.IsoCreditsPending == 71 &&
              Core.IsoWideCapOut == (wide ? 71UL : 0UL),
              "setting zero leaves the charge pending until another event");
    }
    DeepWork = 0;
}

/* The adapter's work entry and real reaper share the modeled controller.
 * There are no owed commands or enumeration changes in these passes. */
#define xhciAdaptLock(obj, w) XhciControllerLockAcquire(&(obj)->Core->Hc, (w))
#define xhciAdaptUnlock(obj, w) XhciControllerLockRelease(&(obj)->Core->Hc, (w))
static VOID xhciAdaptGoneLocked(PXHCI_ADAPT_CTL obj)
{
    (void)obj;
    Stub("xhciAdaptGoneLocked");
}
static LONG xhciAdaptHardware(PXHCI_ADAPT_CTL obj, PHCD_PIPE_HOST ph, ULONG count)
{
    (void)obj; (void)ph; (void)count;
    Stub("xhciAdaptHardware");
    return 0;
}
VOID HcdEnumLeaveRaise(PXHCI_CORE hc, ULONG bit)
{
    (void)hc; (void)bit;
    Stub("HcdEnumLeaveRaise");
}
VOID XhciCtlPrePass(PXHCI_CORE hc) { (void)hc; }
VOID HcdEnumService(PXHCI_CORE hc, ULONG powered) { (void)hc; (void)powered; }
#include "xhci_adapt_work.h"

static void run_close_work(void)
{
    XHCI_ADAPT_CTL obj;
    RDCU_U32 next = 0;

    memset(&obj, 0, sizeof(obj));
    obj.Core = &Core;
    obj.Started = 1;
    InitializeListHead(&obj.HwOwed);
    CHECK(xhciAdaptCtlWork((RDCU_CTL *)(void *)&obj, &next) == RDCU_WORK_IDLE,
          "adapter work pass finishes idle");
}

static void deep_stop_and_close(ULONG reset)
{
    PHCD_PIPE p;
    PHCD_PIPE retired;
    XHCI_TRB command;
    ULONG control;
    ULONG wakes;

    p = deep_arm();
    if (p == NULL) {
        return;
    }
    deep_configure_model(p);
    Core.IsoCapOut = p->IsoCount = 71;
    Core.IsoOptionalOut = p->IsoOptional = 611;
    deep_submit(p, 0, 1, 0);
    DeepClients[0].Complete = deep_client_done;
    CHECK(p->IsoPublished && p->Queue->Count == 1, "lone producer published");
    CHECK_EQ(hcdCfgAbort(&Core, &Device, p, HCD_USBD_CANCELED),
             XHCI_USBD_STATUS_SUCCESS, "abort completes after its own fence");
    CHECK(FenceSleeps == 1 && FenceRuns == 1 && ResetRequests == 0 &&
          AbortEnds == 1 && ClientEnds == 1 && !p->Queue->Count &&
          DeepArena.Arena.Free == DEEP_PACKETS,
          "a threaded host services the requested drain and returns the record");
    if (p->Queue->Count != 0) {
        DeepWork = 0;
        return;
    }
    /* The model owns the fixture's static allocations. Retire a heap pipe
       and its arena so the actual work reaper can release both. */
    retired = (PHCD_PIPE)malloc(XhciPipeRecordBytes(HCD_ISO_DEEP_XFERS));
    CHECK(retired != NULL, "allocate pipe for the close");
    if (retired == NULL) {
        DeepWork = 0;
        return;
    }
    memcpy(retired, p, XhciPipeRecordBytes(HCD_ISO_DEEP_XFERS));
    retired->Iso = (PHCD_ISO_BLOCK)malloc(sizeof(DeepArena));
    CHECK(retired->Iso != NULL, "allocate arena for the close");
    if (retired->Iso == NULL) {
        free(retired);
        DeepWork = 0;
        return;
    }
    Core.IsoDeepPipes = 1;
    retired->Queue = &retired->OwnQueue;
    retired->Ring = &retired->OwnRing;
    InitializeListHead(&retired->Held);
    Device.Pipes[2] = retired;
    XhciPoolInit(&Core.Hc.RingPool);
    CHECK_EQ(XhciPoolAcquire(&Core.Hc.RingPool, 1, 0, &retired->PoolIndex),
             XHCI_POOL_OK, "reserve the retired pipe's pool index");
    Device.PoolRings = 1;

    XhciTrbDisableSlot(&command, Device.SlotId);
    CHECK_EQ(HcdThreadCommand(&Core, &command, &control), XHCI_CC_SUCCESS,
             "Disable Slot completion drains before device close");
    HcdCfgDeviceGone(&Core, &Device);
    CHECK(FenceKick && Device.Pipes[2] == NULL && Core.IsoDeepRetiring == retired,
          "closing the last pipe requests its own follow-up drain");
    run_close_work();
    CHECK(!DeepDmaFrees && Core.IsoDeepPipes == 1 &&
          Core.IsoOptionalOut == 611 && Core.IsoOptionalPending == 611,
          "work retains the pipe before a fence");
    wakes = Wakes;

    if (reset) {
        /* HCRST runs before the deferred drain can take the kick. */
        CHECK(deep_restart(), "production reinitialization completes before deferred service");
    } else {
        (void)RdcuSvcSleep(NULL, 1);
    }
    CHECK(Wakes > wakes, "the fence wakes the work reaper");
    run_close_work();
    CHECK(DeepDmaFrees == 1 && !Core.IsoCapOut && !Core.IsoCreditsPending &&
          !Core.IsoOptionalOut && !Core.IsoOptionalPending &&
          Core.IsoDeepRetiring == NULL && Core.IsoDeepReap == NULL &&
          !Core.IsoDeepPipes,
          "work frees the retired backing and credits after the fence");
    DeepWork = 0;
}

static void private_replay(ULONG legacy, ULONG queueMs)
{
    static HCD_PIPE pooled;
    PHCD_PIPE p;
    ULONG before;
    ULONG poolOffset = 0;

    p = deep_arm();
    if (p == NULL) {
        return;
    }
    deep_configure_model(p);
    Core.IsoQueueMs = queueMs;
    if (legacy) {
        p->XferCount = HCD_ISO_PIPE_XFERS;
        p->IsoMaxPackets = legacy == 2 ? 56 : 112;
        p->Ep.MaxEsitPayload = p->Ep.MaxPacketSize = legacy == 2 ? 1023 : 1;
        CHECK_EQ(XhciRingInit(p->Ring, DeepRing, PIPE_PA, 114,
                              XHCI_RING_KIND_ISOCH), XHCI_RING_OK,
                 "initialize the legacy private page");
    } else {
        p->PoolIndex = 0xFFFFFFFFUL;
        Core.IsoCapOut = p->IsoCount = DEEP_TRBS - 2 + HCD_ISO_DEEP_XFERS + 1;
        deep_submit(p, 0, 1, 0);
        DeepClients[0].Complete = deep_client_done;
        CHECK_EQ(hcdCfgAbort(&Core, &Device, p, HCD_USBD_CANCELED),
                 XHCI_USBD_STATUS_SUCCESS, "drain before replay");

        memset(&pooled, 0, sizeof(pooled));
        pooled.Device = &Device;
        pooled.Dci = 3;
        pooled.TransferType = XHCI_PIPE_XFER_BULK;
        pooled.Ep.EpType = XHCI_EP_TYPE_BULK_IN;
        pooled.Ep.MaxPacketSize = 512;
        pooled.Ep.ErrorCount = 3;
        pooled.Ep.AverageTrbLength = 512;
        pooled.Ring = &pooled.OwnRing;
        pooled.Queue = &pooled.OwnQueue;
        InitializeListHead(&pooled.Held);
        XhciXferQueueInit(pooled.Queue);
        Device.Pipes[3] = &pooled;
        Device.PoolRings = 1;
        CHECK_EQ(XhciPoolClaim(&Core.Hc.RingPool, Device.SlotId, pooled.PoolIndex),
                 XHCI_POOL_OK, "old slot owns one pool ring");
        HcdIoPipePause(&Core, &pooled);
    }
    HcdIoPipePause(&Core, p);
    Device.ConfigValue = 1;
    CHECK(deep_restart(), "production reinitialization restarts the event ring");
    Core.SlotDevice[Device.SlotId] = &Device;
    if (!legacy) {
        CHECK(!Core.Hc.RingPool.InUse &&
              XhciPoolFree(&Core.Hc.RingPool) == XHCI_MAX_POOL_RINGS,
              "production reinitialization clears the old pool ownership");
        CHECK_EQ(XhciPoolClaim(&Core.Hc.RingPool, XHCI_MAX_SLOTS + 1UL,
                               pooled.PoolIndex), XHCI_POOL_OK,
                 "claim only the pool-backed sibling under a temporary owner");
        CHECK_EQ(XhciPoolRehome(&Core.Hc.RingPool, XHCI_MAX_SLOTS + 1UL,
                                Device.SlotId), 1, "move the sole claim to the new slot");
        CHECK_EQ(XhciPoolDeviceCount(&Core.Hc.RingPool, XHCI_MAX_SLOTS + 1UL), 0,
                 "the temporary owner no longer holds a ring");
    }
    before = FenceRuns;
    CHECK(HcdCfgResumeReplay(&Core, &Device, 0) && !p->Paused &&
          FenceRuns == before + !legacy && !ResetRequests,
          "production replay completes with the required fence");
    if (queueMs == 0) {
        CHECK(p->Ring->BasePA == XhciCommonPA(&Core.Hc, Core.Hc.Layout.PoolRingOffset) &&
              p->Ring->Kind == XHCI_RING_KIND_ENDPOINT && XhciRingCapacity(p->Ring) == 62,
              "setting zero restores the pool ring in endpoint form");
    } else {
        CHECK(p->Ring->BasePA == PIPE_PA && XhciRingCapacity(p->Ring) >= p->IsoMaxPackets,
              "opt-in replay keeps the private segment");
    }
    if (!legacy) {
        CHECK_EQ(XhciPoolRingOffset(&Core.Hc.Layout, pooled.PoolIndex, &poolOffset),
                 XHCI_LAYOUT_OK, "locate the pool-backed sibling's ring");
        CHECK(!pooled.Paused && pooled.Ring->BasePA == XhciCommonPA(&Core.Hc, poolOffset) &&
              Device.PoolRings == 1 && Core.Hc.RingPool.InUse == 1 &&
              XhciPoolDeviceCount(&Core.Hc.RingPool, Device.SlotId) == 1 &&
              XhciPoolFree(&Core.Hc.RingPool) == XHCI_MAX_POOL_RINGS - 1,
              "replay opens the pool-backed sibling with one pool entry");
        CHECK(p->Ring->Base == DeepRing && p->PoolIndex == 0xFFFFFFFFUL &&
              p->IsoMaxPackets == DEEP_PACKETS && p->XferCount == HCD_ISO_DEEP_XFERS &&
              XhciRingCapacity(p->Ring) == DEEP_TRBS - 2 &&
              p->IsoCount == DEEP_TRBS - 2 + HCD_ISO_DEEP_XFERS + 1 &&
              Core.IsoCapOut == p->IsoCount,
              "replay preserves the private segment and the full deep grant");
    }
    if (legacy) {
        /* With two positions per packet, the 112-slot page admits 56
         * split packets whose DMA span is larger than the SG table. */
        p->IsoBlockBytes = XhciXferIsoBlockBytes(p->IsoMaxPackets);
        p->Iso = (PHCD_ISO_BLOCK)calloc(1, p->IsoBlockBytes);
        CHECK(p->Iso != NULL, "allocate the legacy packet block");
        if (p->Iso != NULL) {
            if (queueMs == 0) {
                Core.MapGrant = 1;
                DeepEndStatus = HCD_USBD_INVALID_PARAMETER;
                deep_submit(p, 0, 63, 0);
                CHECK(Core.Hc.IsoLayout.TrbCount == 63 &&
                      p->Queue->Count == 0 && AbortEnds == 1,
                      "63 built single-TRB packets cannot publish on the baseline pool ring");
                free(p->Iso);
                DeepWork = 0;
                return;
            }
            DeepEndStatus = XHCI_USBD_STATUS_SUCCESS;
            deep_submit(p, 0, p->IsoMaxPackets, legacy == 2);
            CHECK(p->Queue->Count == 1 && p->Xfers[0].Xfer.TrbCount == 112,
                  "the replayed page publishes its full packet grant");
            if (p->Queue->Count == 1) {
                DeepClients[0].Complete = deep_client_success;
                deep_complete(&p->Xfers[0], legacy == 2, DEEP_PACKETS);
            }
            free(p->Iso);
        }
    }
    DeepWork = 0;
}

/* A start that had to fall back to the setting-zero segment. The controller
 * reset discards the events of a closed pipe, so its fenced charge returns
 * there, and an open wide pipe keeps its page over the replay. */
static void fallback_replay(ULONG fallback)
{
    PHCD_PIPE p;

    p = deep_arm();
    if (p == NULL) {
        return;
    }
    deep_configure_model(p);
    Core.IsoQueueMs = 0;
    Core.IsoQueueFallback = fallback;
    Core.IsoWideRings = 1;
    p->XferCount = HCD_ISO_PIPE_XFERS;
    p->IsoMaxPackets = 56;
    p->IsoWideRing = 1;
    p->IsoCount = 71;
    CHECK_EQ(XhciRingInit(p->Ring, DeepRing, PIPE_PA, 114,
                          XHCI_RING_KIND_ISOCH), XHCI_RING_OK,
             "initialize the wide page");
    Core.IsoCapOut = Core.IsoWideCapOut = 142;
    Core.IsoCreditsPending = Core.IsoWideCreditsPending = 71;
    HcdIoPipePause(&Core, p);
    Device.ConfigValue = 1;
    CHECK(deep_restart(), "production reinitialization restarts the event ring");
    CHECK(Core.IsoCapOut == (fallback ? 71UL : 142UL) &&
          Core.IsoWideCapOut == Core.IsoCapOut &&
          Core.IsoCreditsPending == (fallback ? 0UL : 71UL) &&
          Core.IsoWideCreditsPending == Core.IsoCreditsPending,
          "only a fallback start returns the fenced charge at the reset");
    Core.SlotDevice[Device.SlotId] = &Device;
    CHECK(HcdCfgResumeReplay(&Core, &Device, 0) && !p->Paused,
          "production replay completes");
    CHECK(p->Ring->Kind == (ULONG)(fallback ? XHCI_RING_KIND_ISOCH : XHCI_RING_KIND_ENDPOINT) &&
          p->Ring->BasePA == (fallback ? (ULONG)PIPE_PA :
              XhciCommonPA(&Core.Hc, Core.Hc.Layout.PoolRingOffset)) &&
          XhciRingCapacity(p->Ring) == (fallback ? 112UL : 62UL),
          "the fallback keeps the wide page, setting zero takes the pool ring");
    Core.IsoQueueFallback = 0;
    DeepWork = 0;
}

static void deep_drain_retry(void)
{
    PHCD_PIPE p;
    ULONG i;

    p = deep_arm();
    if (p == NULL) {
        return;
    }
    for (i = 0; i < XHCI_DPC_MAX_EVENTS; i++) {
        Events[i].Control = XHCI_TRB_TYPE(VENDOR_EVENT) | XHCI_TRB_CYCLE;
    }
    memset(&Next[0], 0, sizeof(Next[0]));
    Next[0].Control = XHCI_TRB_TYPE(VENDOR_EVENT);
    NextCount = 1;
    (void)XhciEventDpc(&Core.Hc, FALSE);
    CHECK(Core.Hc.IsoDrainPending && p->Queue->Count == 0, "bounded drain on an empty pipe");
    deep_submit(p, 0, 1, 0);
    CHECK(p->Queue->Count == 0 && p->Xfers[0].State == HCD_XFER_HELD &&
          IsListEmpty(&Core.DoneList), "busy submit is retained for the verdict");
    (void)XhciEventDpc(&Core.Hc, FALSE);
    CHECK(!Core.Hc.IsoDrainPending && p->Queue->Count == 1 &&
          p->Xfers[0].State == HCD_XFER_ON_RING && IsListEmpty(&p->Held),
          "clean ERDP alone publishes the held group on the empty pipe");
}

static void deep_single(void)
{
    PHCD_PIPE p;

    p = deep_arm();
    if (p == NULL) {
        return;
    }
    DeepWork = 1;
    DeepEndStatus = XHCI_USBD_STATUS_SUCCESS;
    deep_submit(p, 0, DEEP_PACKETS, 0);
    DeepClients[0].Complete = deep_client_success;
    deep_complete(&p->Xfers[0], 0, 256);
    CHECK_EQ(DeepPackets[0][255].Actual, 4, "packet 255 full");
    CHECK_EQ(DeepPackets[0][256].Actual, 3, "packet 256 short");
    CHECK_EQ(DeepPackets[0][DEEP_PACKETS - 1].Actual, 4, "last packet full");
    CHECK_EQ(DeepArena.Arena.Free, DEEP_PACKETS, "full request recycled");

    /* Start at an even index so this split group crosses the Link between
     * two TDs. The separate engine fixture exercises a pad before a TD. */
    deep_submit(p, 0, DEEP_PACKETS, 1);
    DeepClients[0].Complete = deep_client_success;
    CHECK_EQ(p->Xfers[0].Xfer.TrbCount, DEEP_PACKETS * 2,
             "two TRBs per split packet");
    CHECK_EQ(p->Ring->Cycle, 0, "producer toggles on the Link");
    deep_complete(&p->Xfers[0], 1, 256);
    CHECK_EQ(DeepPackets[0][256].Actual, 3, "wrapped packet 256 short");
    CHECK_EQ(XhciRingFree(p->Ring), DEEP_TRBS - 2, "whole split group retired");
    CHECK_EQ(DeepArena.Arena.Free, DEEP_PACKETS, "whole split chain returned");
    DeepWork = 0;
}

/* Setting zero through the fill, the publication, the events and the
 * completion, against the trace of the tree before private rings of 1,024
 * packets (record 0063, section 15.7): every TRB of the ring with its cycle,
 * the transfer record's place, the request blocks and the client's results. */
#define ZERO_RING_TRACE 0xD4834113UL
static ULONG RingTrace;

static void ring_trace(const void *data, ULONG bytes)
{
    const UCHAR *at = (const UCHAR *)data;

    while (bytes-- != 0) {
        RingTrace = (RingTrace ^ *at++) * 16777619UL;
    }
}

static void setting_zero_trace(void)
{
    PHCD_PIPE p;
    RDCU_XFER *t;
    ULONG variant, step, oldest, count, split;

    RingTrace = 2166136261UL;
    for (variant = 0; variant < 8; variant++) {
        p = deep_arm();
        if (p == NULL) {
            return;
        }
        deep_configure_model(p);
        Core.IsoQueueMs = 0;
        Core.MapGrant = HCD_SG_ELEMENTS;
        DeepEndStatus = XHCI_USBD_STATUS_SUCCESS;
        p->IsoPageVa = NULL;
        p->XferCount = HCD_ISO_PIPE_XFERS;
        p->IsoMaxPackets = 62;
        p->Ep.Interval = variant & 1 ? 0 : 3;
        p->Ep.DirectionIn = (variant >> 1) & 1;
        p->IsoBlockBytes = XhciXferIsoBlockBytes(p->IsoMaxPackets);
        p->Iso = (PHCD_ISO_BLOCK)calloc(p->XferCount, p->IsoBlockBytes);
        CHECK(p->Iso != NULL, "allocate the setting-zero blocks");
        if (p->Iso == NULL) {
            DeepWork = 0;
            return;
        }
        CHECK_EQ(XhciRingInit(p->Ring, DeepRing, PIPE_PA, 64,
                              XHCI_RING_KIND_ISOCH), XHCI_RING_OK,
                 "the pool ring");
        oldest = 0;
        for (step = 0; step < 48; step++) {
            count = 2 + (step * 5 + variant) % 7;
            split = (variant & 4) >> 1;
            deep_submit(p, step % 4, count, split);
            t = &DeepClients[step % 4];
            CHECK(p->Xfers[step % 4].State == HCD_XFER_ON_RING, "published");
            ring_trace(DeepRing, 64 * sizeof(XHCI_TRB));
            ring_trace(&p->Xfers[step % 4].Xfer.FirstIndex, sizeof(ULONG));
            ring_trace(&p->Xfers[step % 4].Xfer.LastIndex, sizeof(ULONG));
            ring_trace(&p->Xfers[step % 4].Xfer.TrbCount, sizeof(ULONG));
            ring_trace(&t->StartFrame, sizeof(t->StartFrame));
            if (step - oldest == 2) {
                t = &DeepClients[oldest % 4];
                deep_complete(&p->Xfers[oldest % 4], split, step % 11);
                ring_trace(p->Iso, p->XferCount * p->IsoBlockBytes);
                ring_trace(DeepPackets[oldest % 4],
                           (ULONG)t->PacketCount * sizeof(RDCU_ISO_PACKET));
                ring_trace(LegacyUsbd[oldest % 4],
                           (ULONG)t->PacketCount * sizeof(ULONG));
                ring_trace(&t->Actual, sizeof(t->Actual));
                oldest++;
            }
        }
        free(p->Iso);
        DeepWork = 0;
    }
    if (RingTrace != ZERO_RING_TRACE) {
        printf("setting-zero ring trace 0x%08lX\n", RingTrace);
    }
    CHECK(RingTrace == ZERO_RING_TRACE, "the trace of the tree before");
}

int main(void)
{
    setting_zero_trace();
    loss_case(XHCI_TRB_TYPE_HOST_CONTROLLER, XHCI_CC_EVENT_RING_FULL);
    loss_case(XHCI_TRB_TYPE_HOST_CONTROLLER, XHCI_CC_EVENT_LOST);
    loss_case(XHCI_TRB_TYPE_TRANSFER_EVENT, XHCI_CC_EVENT_LOST);
    reset_case();
    cancel_case();
    deep_groups();
    deep_single();
    deep_drain_retry();
    deep_stop_and_close(0);
    deep_stop_and_close(1);
    private_replay(0, 320);
    private_replay(1, 320);
    private_replay(1, 0);
    private_replay(2, 320);
    fallback_replay(1);
    fallback_replay(0);
    deep_split_tail();
    deep_records();
    deep_sound(0);
    deep_sound(1);
    trailing_cancel(0);
    trailing_cancel(1);
    legacy_close(0, 320);
    legacy_close(0, 0);
    legacy_close(1, 320);
    legacy_close(1, 0);
    printf("test_xhci_fencestop: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
