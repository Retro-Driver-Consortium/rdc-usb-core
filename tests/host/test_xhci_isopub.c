/*
 * test_xhci_isopub.c - host test of the xHCI core's isochronous publication
 * (src/xhci/xhci_xferio.c, hcdIsoPublish and its admission hcdIsoAdmit) over
 * the real frame reads (XhciFrameNumber, XhciFrameSample and XhciFrameIdNow
 * in src/xhci/xhci_init.c, with the lap's guard src/xhci/xhci_frameax.c;
 * design record 0063, step 2x, section 8):
 *
 * - the published frame for an ASAP start and for an explicit StartFrame,
 *   the real axis reading a model MFINDEX that advances, wraps (the 14-bit
 *   microframe index, 3FFFh to 0), stalls (the sampling stalled), and a
 *   publication delayed a lap with no sample between (record 0063 rule 5);
 * - the Frame ID window: an explicit StartFrame at the window's edges
 *   admitted, one past it answered HCD_USBD_BAD_START_FRAME, which the
 *   status maps to RDCU_E_FRAME, with no StartFrame written;
 * - both policies.
 *
 * xhci_init.c is included here with its two host services redirected to the
 * model (XhciReadRt, RdcuSvcClockMs) and the controller lock a no-op; the
 * controller's start/stop/suspend sequence its other functions run is not
 * reached, and every function it calls outside the frame reads is a stub, as
 * are the functions the rest of that file calls, so that every compiler links
 * the one object whole without function-level linking. A stub that is reached
 * fails the test. xhci_xferio.c is built in this unit with the engine
 * stubbed, as test_xhci_iso.c builds it; xhci_frameax.c and the pure
 * xhci_pipe.c are linked.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif
#include "xhci_init.c"
#include "xhci_xferio.c"

static int Fails;
static const char *Case = "";

#define CHECK(cond, what) \
    do { if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The fake host and engine -------------------------------------- */

static XHCI_CORE Core;
static HCD_PIPE Pipe;
static HCD_USB_DEVICE Device;
static XHCI_TRANSFER_QUEUE Queue;
static XHCI_RING Ring;
static RDCU_XFER Xfer;
static RDCU_ISO_PACKET Packets[XHCI_XFER_MAX_ISO_PAGE_PACKETS];
static ULONG UsbdList[XHCI_XFER_MAX_ISO_PAGE_PACKETS];
static UCHAR Blocks[HCD_ISO_PIPE_XFERS * 8192];

/* The model: the host's clock and the controller's MFINDEX register. */
static ULONG ClockMs;
static ULONG Mfindex;

static ULONG SysReads;
static ULONG TimingSays;
static ULONG SubmitAnswer;
static ULONG Submits;
static ULONG Finalised;
static ULONG Stray;

/* Reached by xhci_xferio.c only for a direct record or a retired one; no
 * case here reaches them. */
ULONG XhciXferQueueRemove(PXHCI_TRANSFER_QUEUE queue, PXHCI_TRANSFER transfer) { (VOID)queue; (VOID)transfer; Stray++; return 0; }
ULONG XhciXpipeAppendRun(PUSBPORT_SCATTER_GATHER_ELEMENT el, PULONG count, ULONG cap, ULONG pa, ULONG run, ULONG offset)
{
    (VOID)el; (VOID)count; (VOID)cap; (VOID)pa; (VOID)run; (VOID)offset; Stray++; return 0;
}
ULONG XhciPagesToSg(PUSBPORT_SCATTER_GATHER_ELEMENT el, ULONG cap, const RDCU_DEVADDR *pages, ULONG pageCount, ULONG pageOffset, ULONG start, ULONG length)
{
    (VOID)el; (VOID)cap; (VOID)pages; (VOID)pageCount; (VOID)pageOffset; (VOID)start; (VOID)length; Stray++; return 0;
}

RDCU_U32 RdcuSvcAtomicAdd(volatile RDCU_U32 *p, RDCU_I32 delta)
{
    *p += (RDCU_U32)delta;
    return *p;
}

/* The frame axis's two host services: the clock beside it, and the MFINDEX
 * register the model drives. */
/* This model exercises the non-start path. */
RDCU_U32 RdcuSvcSleep(RDCU_HOST *host, RDCU_U32 ms)
{
    (void)host;
    (void)ms;
    return RDCU_WAIT_ELAPSED;
}

RDCU_U32 RdcuSvcClockMs(void)
{
    return (RDCU_U32)ClockMs;
}

/* The cancel word the start's wait for the firmware reads (design record
 * 0071, section 5): the start is not run here. */
RDCU_U32 RdcuSvcWaitCancelled(RDCU_HOST *host)
{
    (void)host;
    return RDCU_CANCEL_NONE;
}
ULONG XhciReadRt(PXHCI_EXTENSION ext, ULONG rtOffset)
{
    (VOID)ext;
    return (rtOffset == XHCI_RT_MFINDEX) ? Mfindex : 0;
}
void RdcuSvcStall(RDCU_U32 us) { (VOID)us; }
RDCU_TOKEN RdcuSvcCtlLock(RDCU_HOST *host) { (VOID)host; return 0; }
void RdcuSvcCtlUnlock(RDCU_HOST *host, RDCU_TOKEN token) { (VOID)host; (VOID)token; }

/* The plan's answer for an explicit start (XHCI_ISO_START_FRAME_IDS unless a
 * case moves it). */
static ULONG PlanExplicit = XHCI_ISO_START_FRAME_IDS;
VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql) { (VOID)ext; *oldIrql = 0; }
VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql) { (VOID)ext; (VOID)oldIrql; }
ULONG XhciIsoTimingPublish(PXHCI_ISO_TIMING t, const XHCI_XSTAT_STAMP *claim,
                           const XHCI_XSTAT_STAMP *now, ULONG waited,
                           ULONG before, ULONG after)
{
    (VOID)t; (VOID)claim; (VOID)now; (VOID)waited; (VOID)before; (VOID)after;
    return TimingSays;
}
VOID XhciLogNoteLocked(PXHCI_EXTENSION ext, const char *label, ULONG value) { (VOID)ext; (VOID)label; (VOID)value; }
ULONG XhciRingCapacity(const XHCI_RING *ring) { (VOID)ring; return 64; }
ULONG XhciRingFree(const XHCI_RING *ring) { (VOID)ring; return 64; }
ULONG XhciXferIsoBei(ULONG i, ULONG packets, ULONG interval) { (VOID)i; (VOID)packets; (VOID)interval; return 0; }
PUSBPORT_ISO_TRANSFER XhciXferIsoBlockAt(PVOID base, ULONG index, ULONG stride)
{
    return (PUSBPORT_ISO_TRANSFER)((PUCHAR)base + index * stride);
}
VOID XhciXferIsoFinalise(PXHCI_TRANSFER transfer) { (VOID)transfer; Finalised++; }
ULONG XhciXferIsoFlowNext(ULONG fresh, ULONG event, ULONG queued) { (VOID)fresh; (VOID)event; (VOID)queued; return 0; }
VOID XhciXferIsoFramePolicy(PXHCI_ISO_REQUEST request, ULONG asap, ULONG cfc,
                            ULONG sampled, ULONG fresh, ULONG hciVersion)
{
    (VOID)request; (VOID)asap; (VOID)cfc; (VOID)sampled; (VOID)fresh; (VOID)hciVersion;
}
ULONG XhciXferIsoSiaNote(ULONG slotId, ULONG dci, ULONG plan, ULONG startFrame, ULONG now)
{
    (VOID)slotId; (VOID)dci; (VOID)plan; (VOID)startFrame; (VOID)now;
    return 0;
}
ULONG XhciXferIsoStartPlan(const XHCI_ISO_REQUEST *request, ULONG asap, ULONG cfc,
                           ULONG sampled, ULONG fresh, ULONG hciVersion)
{
    (VOID)request; (VOID)cfc; (VOID)sampled; (VOID)fresh; (VOID)hciVersion;
    return asap ? XHCI_ISO_START_ASAP : PlanExplicit;
}
ULONG XhciXferSubmitIso(PXHCI_TRANSFER_QUEUE queue, PXHCI_RING ring,
                        const XHCI_ISO_REQUEST *request, ULONG transferFlagsIn,
                        PXHCI_TRANSFER transfer, PVOID transferParameters,
                        XHCI_TRB *scratch, ULONG scratchCount,
                        PXHCI_ISO_LAYOUT layout)
{
    (VOID)queue; (VOID)ring; (VOID)request; (VOID)transferFlagsIn; (VOID)transfer;
    (VOID)transferParameters; (VOID)scratch; (VOID)scratchCount;
    layout->TdCount = 0;
    Submits++;
    return SubmitAnswer;
}
/* No case here has a private ring. */
ULONG XhciXferSubmitIsoDirect(PXHCI_TRANSFER_QUEUE queue, PXHCI_RING ring,
                              const XHCI_ISO_REQUEST *request, ULONG transferFlagsIn,
                              PXHCI_TRANSFER transfer, PVOID transferParameters,
                              PXHCI_ISO_LAYOUT layout)
{
    (VOID)queue; (VOID)ring; (VOID)request; (VOID)transferFlagsIn; (VOID)transfer;
    (VOID)transferParameters; (VOID)layout;
    Stray++;
    return 0;
}
ULONG hcdSysUnitsNow(VOID) { SysReads++; return 0x12345UL; }

/* What the isochronous path does not reach. */
VOID hcdWaitingFlush(PHCD_PIPE pipe, PLIST_ENTRY out) { (VOID)pipe; (VOID)out; Stray++; }
VOID hcdWaitingRefuse(PLIST_ENTRY list, PHCD_USB_DEVICE dev, LONG usbd, ULONG contained)
{
    (VOID)list; (VOID)dev; (VOID)usbd; (VOID)contained; Stray++;
}
VOID HcdDmaUnmap(struct _HCD_CONTROLLER *hc, PHCD_XFER x) { (VOID)hc; (VOID)x; Stray++; }
ULONG XhciXpipeEligible(ULONG bulk, ULONG in, ULONG stream, ULONG chunk,
                        ULONG length, ULONG span, ULONG grant, ULONG entryFree)
{
    (VOID)bulk; (VOID)in; (VOID)stream; (VOID)chunk; (VOID)length; (VOID)span;
    (VOID)grant; (VOID)entryFree; Stray++; return 0;
}
ULONG XhciXpipePromote(ULONG baseNull, ULONG grant, ULONG enabled)
{
    (VOID)baseNull; (VOID)grant; (VOID)enabled; Stray++; return 0;
}
VOID XhciXpipeRecInit(PXHCI_XPIPE_REC r, ULONG length, ULONG mapState)
{
    (VOID)r; (VOID)length; (VOID)mapState; Stray++;
}
ULONG XhciXpipeRecMapState(PXHCI_XPIPE_REC r, ULONG mapState)
{
    (VOID)r; (VOID)mapState; Stray++; return 0;
}
void *RdcuSvcMemAlloc(RDCU_SIZE bytes) { (VOID)bytes; Stray++; return NULL; }
void RdcuSvcMemFree(void *p) { (VOID)p; Stray++; }
#include "wait_log_fake.h"
VOID XhciLogNote(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (VOID)ext; (VOID)label; (VOID)value; Stray++;
}
VOID HcdIoXferEnding(struct _HCD_CONTROLLER *hc, PHCD_XFER x, PHCD_USB_DEVICE dev, LONG status)
{
    (VOID)hc; (VOID)x; (VOID)dev; (VOID)status; Stray++;
}
ULONG HcdIoRecordReleaseLocked(PHCD_PIPE pipe, PHCD_XFER x) { (VOID)pipe; (VOID)x; Stray++; return 0; }
VOID HcdIoReleased(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev, PHCD_XFER next)
{
    (VOID)hc; (VOID)dev; (VOID)next; Stray++;
}
ULONG HcdStageComplete(PXHCI_CORE hc, PHCD_XFER x, PULONG budget) { (VOID)hc; (VOID)x; (VOID)budget; Stray++; return 0; }
ULONG XhciCtlKeptLocked(PHCD_XFER x) { (VOID)x; Stray++; return 0; }
ULONG HcdIoCancelsRunning(struct _HCD_CONTROLLER *hc) { (VOID)hc; Stray++; return 0; }
LONG XhciXpipeRecStatus(const XHCI_XPIPE_REC *r, ULONG shortOk, LONG shortStatus, LONG cancelStatus)
{
    (VOID)r; (VOID)shortOk; (VOID)shortStatus; (VOID)cancelStatus; Stray++; return 0;
}
ULONG XhciXstatDiff(PULONG discarded, PULONG crossed, const XHCI_XSTAT_STAMP *from,
                    const XHCI_XSTAT_STAMP *to, PULONG counts)
{
    (VOID)discarded; (VOID)crossed; (VOID)from; (VOID)to; (VOID)counts; Stray++; return 0;
}
VOID XhciXstatAddTime(PXHCI_XSTAT_TIME t, ULONG counts) { (VOID)t; (VOID)counts; Stray++; }
VOID XhciXstatUrb(PXHCI_XSTAT s, ULONG length, ULONG chunks) { (VOID)s; (VOID)length; (VOID)chunks; Stray++; }
VOID HcdIoDeferred(struct _HCD_CONTROLLER *hc) { (VOID)hc; Stray++; }
VOID HcdStageCancelLocked(PXHCI_CORE hc, PHCD_XFER x, LONG usbd) { (VOID)hc; (VOID)x; (VOID)usbd; Stray++; }
VOID XhciBotXferRetired(PXHCI_CORE hc, PHCD_USB_DEVICE dev) { (VOID)hc; (VOID)dev; Stray++; }
VOID HcdCfgFailDevice(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev) { (VOID)hc; (VOID)dev; Stray++; }
/* Context: work, no lock. An unexpected drain in this suite. */
VOID XhciCfgQueueFlushDevice(PXHCI_CORE hc, PHCD_USB_DEVICE dev, RDCU_U32 reason)
{
    (VOID)hc;
    (VOID)dev;
    (VOID)reason;
    Stray++;
}
VOID HcdDmaMapQueue(struct _HCD_CONTROLLER *hc, PHCD_XFER x) { (VOID)hc; (VOID)x; Stray++; }
VOID HcdDoorFlushDevice(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev) { (VOID)hc; (VOID)dev; Stray++; }
ULONG XhciCtlHoldDevice(PXHCI_CORE hc, PHCD_USB_DEVICE dev) { (VOID)hc; (VOID)dev; Stray++; return 0; }
VOID HcdHubXferRetired(PXHCI_CORE hc, PHCD_USB_DEVICE dev) { (VOID)hc; (VOID)dev; Stray++; }
VOID HcdIoWaitTick(struct _HCD_CONTROLLER *hc) { (VOID)hc; Stray++; }
ULONG HcdPipeWaiting(PHCD_PIPE pipe) { (VOID)pipe; Stray++; return 0; }
ULONG HcdQuirkLinkNoOp(PXHCI_CORE hc, PHCD_USB_DEVICE dev) { (VOID)hc; (VOID)dev; Stray++; return 0; }
VOID HcdQuirkLinkPadded(PXHCI_EXTENSION ext, ULONG padded) { (VOID)ext; (VOID)padded; Stray++; }
ULONG HcdStageIsoFill(PXHCI_CORE hc, PHCD_XFER x) { (VOID)hc; (VOID)x; Stray++; return 0; }
ULONG HcdStageMulti(PHCD_XFER x) { (VOID)x; Stray++; return 0; }
VOID HcdStagePublishedLocked(PXHCI_CORE hc, PHCD_XFER x) { (VOID)hc; (VOID)x; Stray++; }
VOID HcdStageSubmit(PXHCI_CORE hc, PHCD_XFER x) { (VOID)hc; (VOID)x; Stray++; }
void RdcuSvcWakeWork(RDCU_HOST *host) { (VOID)host; Stray++; }
VOID HcdTraceLocked(PXHCI_CORE hc, ULONG kind, ULONG slot, ULONG dci,
                    ULONG stream, ULONG a, ULONG b)
{
    (VOID)hc; (VOID)kind; (VOID)slot; (VOID)dci; (VOID)stream; (VOID)a; (VOID)b;
    Stray++;
}
VOID HcdTscStamp(PXHCI_XSTAT_STAMP s) { (VOID)s; }
ULONG XhciStreamDoorbell(ULONG dci, ULONG streamId) { (VOID)dci; (VOID)streamId; Stray++; return 0; }
ULONG XhciTdSizeFormOf(ULONG hciVersion) { (VOID)hciVersion; return 0; }
ULONG XhciTolSavePublish(ULONG initialized) { (VOID)initialized; Stray++; return 0; }
VOID XhciWriteDoorbell(PXHCI_EXTENSION ext, ULONG slot, ULONG value) { (VOID)ext; (VOID)slot; (VOID)value; Stray++; }
PXHCI_TRANSFER XhciXferQueueDrain(PXHCI_TRANSFER_QUEUE queue, LONG usbdStatus, ULONG *count)
{
    (VOID)queue; (VOID)usbdStatus; (VOID)count;
    Stray++;
    return NULL;
}
ULONG XhciXferSubmitControlEx(PXHCI_TRANSFER_QUEUE queue, PXHCI_RING ring,
                              const XHCI_CONTROL_REQUEST *request,
                              PXHCI_TRANSFER transfer, PVOID transferParameters,
                              XHCI_TRB *scratch, ULONG scratchCount,
                              ULONG linkNoOp, PULONG padded)
{
    (VOID)queue; (VOID)ring; (VOID)request; (VOID)transfer; (VOID)transferParameters;
    (VOID)scratch; (VOID)scratchCount; (VOID)linkNoOp; (VOID)padded;
    Stray++;
    return 0;
}
ULONG XhciXferSubmitNormal(PXHCI_TRANSFER_QUEUE queue, PXHCI_RING ring,
                           const XHCI_NORMAL_REQUEST *request, ULONG transferFlagsIn,
                           PXHCI_TRANSFER transfer, PVOID transferParameters,
                           XHCI_TRB *scratch, ULONG scratchCount)
{
    (VOID)queue; (VOID)ring; (VOID)request; (VOID)transferFlagsIn; (VOID)transfer;
    (VOID)transferParameters; (VOID)scratch; (VOID)scratchCount;
    Stray++;
    return 0;
}
ULONG XhciXpipeBuild(const USBPORT_SCATTER_GATHER_ELEMENT *el, ULONG count,
                     const XHCI_XPIPE_TD *td, PUSBPORT_SCATTER_GATHER_LIST out,
                     ULONG outRoom)
{
    (VOID)el; (VOID)count; (VOID)td; (VOID)out; (VOID)outRoom;
    Stray++;
    return 0;
}
ULONG XhciXpipePlan(const USBPORT_SCATTER_GATHER_ELEMENT *el, ULONG count,
                    ULONG length, ULONG planned, ULONG mps, ULONG maxElements,
                    PXHCI_XPIPE_CURSOR cur, PXHCI_XPIPE_TD td)
{
    (VOID)el; (VOID)count; (VOID)length; (VOID)planned; (VOID)mps;
    (VOID)maxElements; (VOID)cur; (VOID)td;
    Stray++;
    return 0;
}
ULONG XhciXpipeRecPublish(PXHCI_XPIPE_REC r, ULONG bytes) { (VOID)r; (VOID)bytes; Stray++; return 0; }
ULONG XhciXpipeRecRetire(PXHCI_XPIPE_REC r, ULONG slot, ULONG moved, LONG status, ULONG removed)
{
    (VOID)r; (VOID)slot; (VOID)moved; (VOID)status; (VOID)removed;
    Stray++;
    return 0;
}
ULONG XhciXpipeRecStop(PXHCI_XPIPE_REC r, ULONG kind, LONG status) { (VOID)r; (VOID)kind; (VOID)status; Stray++; return 0; }
VOID XhciXstatClear(PXHCI_XSTAT_STAMP s) { (VOID)s; Stray++; }
ULONG XhciXstatInterval(PXHCI_XSTAT_TIME t, PULONG discarded, PULONG crossed,
                        const XHCI_XSTAT_STAMP *from, const XHCI_XSTAT_STAMP *to)
{
    (VOID)t; (VOID)discarded; (VOID)crossed; (VOID)from; (VOID)to;
    Stray++;
    return 0;
}
ULONG XhciXstatStamped(const XHCI_XSTAT_STAMP *s) { (VOID)s; Stray++; return 0; }

/* What the rest of xhci_init.c calls; its controller sequence is not reached,
 * so a call here fails the test. Stubbing them is what lets MSVC 6.0 and Open
 * Watcom 2 link the file whole: without them a plain link fails on these
 * calls, and MSVC 6.0's /Gy with the linker's /OPT:REF keeps an unreferenced
 * function and its reference too. */
ULONG XhciResourcesRequired = 0;
VOID XhciWrite32(PXHCI_EXTENSION ext, ULONG barOffset, ULONG value) { (VOID)ext; (VOID)barOffset; (VOID)value; Stray++; }
ULONG XhciRead32(PXHCI_EXTENSION ext, ULONG barOffset) { (VOID)ext; (VOID)barOffset; Stray++; return 0; }
ULONG XhciDeriveHcInfo(ULONG capDword0, ULONG hcsparams1, ULONG hcsparams2,
                       ULONG hccparams1, ULONG hccparams2, ULONG dboff,
                       ULONG rtsoff, ULONG mappedBytes, ULONG floor,
                       PXHCI_HC_INFO info)
{
    (VOID)capDword0; (VOID)hcsparams1; (VOID)hcsparams2; (VOID)hccparams1;
    (VOID)hccparams2; (VOID)dboff; (VOID)rtsoff; (VOID)mappedBytes; (VOID)floor;
    (VOID)info; Stray++; return 0;
}
VOID XhciWriteIr0(PXHCI_EXTENSION ext, ULONG irOffset, ULONG value) { (VOID)ext; (VOID)irOffset; (VOID)value; Stray++; }
ULONG XhciReadIr0(PXHCI_EXTENSION ext, ULONG irOffset) { (VOID)ext; (VOID)irOffset; Stray++; return 0; }
ULONG XhciReadOp(PXHCI_EXTENSION ext, ULONG opOffset) { (VOID)ext; (VOID)opOffset; Stray++; return 0; }
VOID XhciWriteOp(PXHCI_EXTENSION ext, ULONG opOffset, ULONG value) { (VOID)ext; (VOID)opOffset; (VOID)value; Stray++; }
VOID HcdSvcDmaNotStopped(PXHCI_EXTENSION ext) { (VOID)ext; Stray++; }
VOID XhciQuirkOutcome(PXHCI_QUIRK_STATE st, ULONG quirk, ULONG outcome, ULONG why)
{
    (VOID)st; (VOID)quirk; (VOID)outcome; (VOID)why; Stray++;
}
ULONG XhciQuirkOn(const XHCI_QUIRK_STATE *st, ULONG quirk) { (VOID)st; (VOID)quirk; Stray++; return 0; }
VOID XhciSlotDeferredWorkForced(PXHCI_EXTENSION ext, ULONG armMode) { (VOID)ext; (VOID)armMode; Stray++; }
ULONG XhciControllerUpdateFlags(PXHCI_EXTENSION ext, ULONG clearMask, ULONG setMask)
{
    (VOID)ext; (VOID)clearMask; (VOID)setMask; Stray++; return 0;
}
ULONG XhciSlotSaveCommit(PXHCI_EXTENSION ext) { (VOID)ext; Stray++; return 0; }
ULONG XhciSlotSaveBusy(PXHCI_EXTENSION ext) { (VOID)ext; Stray++; return 0; }
ULONG XhciSlotSaveSpoiled(PXHCI_EXTENSION ext) { (VOID)ext; Stray++; return 0; }
ULONG XhciTolSaveRefused(ULONG failed) { (VOID)failed; Stray++; return 0; }
ULONG XhciWaitForBits(PXHCI_EXTENSION ext, ULONG barOffset, ULONG mask,
                      ULONG want, ULONG timeoutMs, ULONG *lastValue)
{
    (VOID)ext; (VOID)barOffset; (VOID)mask; (VOID)want; (VOID)timeoutMs;
    (VOID)lastValue; Stray++; return 0;
}

ULONG XhciWaitForBitsTimed(PXHCI_EXTENSION ext, ULONG barOffset, ULONG mask,
                           ULONG want, ULONG timeoutMs, ULONG *lastValue,
                           ULONG *waitedUs)
{
    *waitedUs = 0;
    return XhciWaitForBits(ext, barOffset, mask, want, timeoutMs, lastValue);
}
VOID XhciSlotInvalidateAll(PXHCI_EXTENSION ext, ULONG controllerStopped) { (VOID)ext; (VOID)controllerStopped; Stray++; }
VOID XhciRootHubDeferredWork(PXHCI_EXTENSION ext, ULONG armMode) { (VOID)ext; (VOID)armMode; Stray++; }
VOID XhciSlotResumeSweep(PXHCI_EXTENSION ext) { (VOID)ext; Stray++; }
VOID XhciEnableInterrupts(PXHCI_EXTENSION ext) { (VOID)ext; Stray++; }
ULONG XhciRootHubInit(PXHCI_EXTENSION ext, ULONG afterRestore) { (VOID)ext; (VOID)afterRestore; Stray++; return 0; }
ULONG XhciEventDiscardStale(PXHCI_EXTENSION ext, PULONG fatalEvent) { (VOID)ext; (VOID)fatalEvent; Stray++; return 0; }
ULONG XhciRingInit(PXHCI_RING ring, volatile XHCI_TRB *base, ULONG basePA,
                   ULONG trbs, ULONG kind)
{
    (VOID)ring; (VOID)base; (VOID)basePA; (VOID)trbs; (VOID)kind;
    Stray++; return 0;
}
ULONG XhciEventRingInit(PXHCI_EVENT_RING ring, volatile XHCI_TRB *base,
                        ULONG basePA, ULONG trbs)
{
    (VOID)ring; (VOID)base; (VOID)basePA; (VOID)trbs; Stray++; return 0;
}
ULONG XhciEventRingErdpValue(const XHCI_EVENT_RING *ring, ULONG ehb) { (VOID)ring; (VOID)ehb; Stray++; return 0; }
ULONG HcdSvcEventRing(PXHCI_EXTENSION ext, volatile XHCI_TRB **va, PULONG pa)
{
    (VOID)ext; (VOID)va; (VOID)pa; Stray++; return 0;
}
VOID XhciWrite64(PXHCI_EXTENSION ext, ULONG barOffset, ULONG low) { (VOID)ext; (VOID)barOffset; (VOID)low; Stray++; }
ULONG XhciHcInfoEqual(const XHCI_HC_INFO *a, const XHCI_HC_INFO *b) { (VOID)a; (VOID)b; Stray++; return 0; }
MPSTATUS XhciReadPciConfig(PXHCI_EXTENSION ext, ULONG offset, PVOID buffer, ULONG length)
{
    (VOID)ext; (VOID)offset; (VOID)buffer; (VOID)length; Stray++; return 0;
}
MPSTATUS XhciWritePciConfig(PXHCI_EXTENSION ext, ULONG offset, PVOID buffer, ULONG length)
{
    (VOID)ext; (VOID)offset; (VOID)buffer; (VOID)length; Stray++; return 0;
}
VOID XhciControllerBeginQuiesce(PXHCI_EXTENSION ext) { (VOID)ext; Stray++; }
ULONG XhciTolResetRunning(ULONG usbcmd, ULONG usbsts) { (VOID)usbcmd; (VOID)usbsts; Stray++; return 0; }
ULONG XhciTolHaltProven(ULONG usbsts) { (VOID)usbsts; Stray++; return 0; }
ULONG XhciStageCommandProof(ULONG command, ULONG staging) { (VOID)command; (VOID)staging; Stray++; return 0; }
ULONG XhciTolLocUnpowered(const XHCI_TOL_LOC *loc) { (VOID)loc; Stray++; return 0; }
ULONG XhciPortClass(const XHCI_PORT_MAP *map, ULONG port) { (VOID)map; (VOID)port; Stray++; return 0; }
ULONG XhciPortMapEqual(const XHCI_PORT_MAP *a, const XHCI_PORT_MAP *b) { (VOID)a; (VOID)b; Stray++; return 0; }
ULONG XhciPortscNeutral(ULONG portsc) { (VOID)portsc; Stray++; return 0; }
ULONG XhciPortscWith(ULONG portsc, ULONG bits) { (VOID)portsc; (VOID)bits; Stray++; return 0; }
ULONG XhciReadPortsc(PXHCI_EXTENSION ext, ULONG port) { (VOID)ext; (VOID)port; Stray++; return 0; }
VOID XhciWritePortsc(PXHCI_EXTENSION ext, ULONG port, ULONG value) { (VOID)ext; (VOID)port; (VOID)value; Stray++; }
VOID XhciDelayMs(PXHCI_EXTENSION ext, ULONG milliseconds) { (VOID)ext; (VOID)milliseconds; Stray++; }
ULONG XhciFindExtendedCap(XHCI_READ32 read, PVOID context, ULONG xecpDwords,
                          ULONG mappedBytes, ULONG capabilityId,
                          ULONG requiredBytes, ULONG *byteOffset)
{
    (VOID)read; (VOID)context; (VOID)xecpDwords; (VOID)mappedBytes;
    (VOID)capabilityId; (VOID)requiredBytes; (VOID)byteOffset;
    Stray++; return 0;
}
ULONG XhciParseExtendedCaps(XHCI_READ32 read, PVOID context, ULONG xecpDwords,
                            ULONG mappedBytes, ULONG maxPorts,
                            PXHCI_PORT_MAP map)
{
    (VOID)read; (VOID)context; (VOID)xecpDwords; (VOID)mappedBytes;
    (VOID)maxPorts; (VOID)map; Stray++; return 0;
}
ULONG XhciBarReader(PVOID context, ULONG byteOffset) { (VOID)context; (VOID)byteOffset; Stray++; return 0; }
ULONG XhciCheckCapDword0(ULONG capDword0, ULONG mappedBytes, ULONG floor,
                         ULONG *capLength, ULONG *hciVersion)
{
    (VOID)capDword0; (VOID)mappedBytes; (VOID)floor; (VOID)capLength;
    (VOID)hciVersion; Stray++; return 0;
}
ULONG XhciCommandNoOpSelfTest(PXHCI_EXTENSION ext, ULONG armMode) { (VOID)ext; (VOID)armMode; Stray++; return 0; }
ULONG XhciComputeLayout(ULONG contextSize, ULONG hwMaxSlots,
                        ULONG scratchpadCount, ULONG hcPageSizeMask,
                        PXHCI_HC_LAYOUT layout)
{
    (VOID)contextSize; (VOID)hwMaxSlots; (VOID)scratchpadCount;
    (VOID)hcPageSizeMask; (VOID)layout; Stray++; return 0;
}
ULONG XhciCheckResourceRange(ULONG_PTR startVA, ULONG startPA, ULONG bytes) { (VOID)startVA; (VOID)startPA; (VOID)bytes; Stray++; return 0; }
VOID XhciPoolInit(PXHCI_RING_POOL pool) { (VOID)pool; Stray++; }
VOID XhciSlotInit(PXHCI_EXTENSION ext) { (VOID)ext; Stray++; }
ULONG XhciScratchpadPageOffset(const XHCI_HC_LAYOUT *layout, ULONG index, ULONG *offset)
{
    (VOID)layout; (VOID)index; (VOID)offset; Stray++; return 0;
}

/* ---- Helpers ------------------------------------------------------- */

static VOID SetMfindex(ULONG frame, ULONG uf)
{
    Mfindex = ((frame & XHCI_MFINDEX_FRAME_MASK) << 3) | (uf & 7UL);
}

/* A controller that is running and whose axis is already synced at `frame`,
 * its last reading the same, the clock beside it `clock`. */
static VOID AxisSynced(ULONG frame, ULONG uf, ULONG clock)
{
    Core.Hc.Signature = XHCI_EXTENSION_SIGNATURE;
    Core.Hc.HcInfoStatus = XHCI_HC_OK;
    Core.Hc.ControllerFailed = 0;
    Core.Hc.Flags = XHCI_EXT_FLAG_INITIALIZED | XHCI_EXT_FLAG_RUNNING;
    Core.Hc.FrameSynced = 1;
    Core.Hc.FrameCongruent = 1;
    Core.Hc.FrameSampleStale = 0;
    Core.Hc.FrameNumber = frame;
    Core.Hc.FrameLast = frame & XHCI_MFINDEX_FRAME_MASK;
    Core.Hc.FrameReadFailures = 0;
    Core.Hc.FrameStalls = 0;
    Core.Hc.FrameSamples = 0;
    Core.FrameClockMs = clock;
    SetMfindex(frame, uf);
    ClockMs = clock;
}

/* A claimed record of an isochronous pipe carrying the transfer, as the
 * host's fill leaves it. */
static PHCD_XFER Reset(ULONG count, ULONG length, ULONG asap, ULONG start)
{
    PHCD_XFER x;
    ULONG i;

    memset(&Core, 0, sizeof(Core));
    memset(&Pipe, 0, sizeof(Pipe));
    memset(&Device, 0, sizeof(Device));
    memset(&Queue, 0, sizeof(Queue));
    memset(&Xfer, 0, sizeof(Xfer));
    memset(Packets, 0, sizeof(Packets));
    memset(UsbdList, 0xEE, sizeof(UsbdList));
    memset(Blocks, 0, sizeof(Blocks));
    Pipe.Device = &Device;
    Pipe.XferCount = HCD_ISO_PIPE_XFERS;
    Pipe.Iso = (struct _HCD_ISO_BLOCK *)Blocks;
    Pipe.IsoBlockBytes = 8192;
    Pipe.IsoMaxPackets = XHCI_XFER_MAX_ISO_PAGE_PACKETS;
    Pipe.Ep.MaxPacketSize = 1024;
    Pipe.Ep.MaxEsitPayload = 1024;
    Pipe.Ep.Interval = 3;
    Pipe.Ep.TransferType = XHCI_PIPE_XFER_ISOCH;
    Pipe.Queue = &Queue;
    Pipe.Ring = &Ring;
    Core.Hc.HcInfo.IstFrames = 2;
    x = &Pipe.Xfers[1];
    x->Pipe = &Pipe;
    x->State = HCD_XFER_MAPPING;
    x->Client = &Xfer;
    x->Isoch = 1;
    x->Asap = asap;
    x->In = 1;
    x->Length = length;
    Xfer.Packets = Packets;
    Xfer.PacketCount = count;
    Xfer.StartFrame = start;
    Xfer.Length = length;
    Xfer.Core[HCD_XFER_ISO_USBD] = (RDCU_UPTR)UsbdList;
    for (i = 0; i < count && i < XHCI_XFER_MAX_ISO_PAGE_PACKETS; i++) {
        Packets[i].Offset = i * (length / (count ? count : 1));
        Packets[i].Length = (i + 1 < count) ? length / count
                                            : length - Packets[i].Offset;
    }
    PlanExplicit = XHCI_ISO_START_FRAME_IDS;
    SysReads = 0;
    TimingSays = 0;
    SubmitAnswer = XHCI_XFER_OK;
    Submits = 0;
    Finalised = 0;
    Stray = 0;
    return x;
}

/* ---- The cases ----------------------------------------------------- */

static VOID TestAdmit(VOID)
{
    PHCD_XFER x;

    /* now, from the real axis, is 1000. */
    Case = "admission: ASAP over the real frame read";
    x = Reset(8, 8 * 192, 1, 0);
    AxisSynced(1000, 0, 1000);
    CHECK(hcdIsoAdmit(&Core, x) == XHCI_USBD_STATUS_SUCCESS, "admitted");
    CHECK(Core.Hc.FrameNumber == 1000, "the axis read once, congruent");

    Case = "the window: an explicit start at now + 895";
    x = Reset(8, 8 * 192, 0, 1000 + 895);
    AxisSynced(1000, 0, 1000);
    CHECK(hcdIsoAdmit(&Core, x) == XHCI_USBD_STATUS_SUCCESS, "admitted");

    Case = "the window: now + 896 refused, no StartFrame written";
    x = Reset(8, 8 * 192, 0, 1000 + 896);
    AxisSynced(1000, 0, 1000);
    CHECK(hcdIsoAdmit(&Core, x) == HCD_USBD_BAD_START_FRAME, "refused, bad start frame");
    CHECK(hcdXferRdcuStatus(HCD_USBD_BAD_START_FRAME) == RDCU_E_FRAME,
          "the status maps to RDCU_E_FRAME");
    CHECK(Xfer.StartFrame == 1000 + 896, "the start asked, not written back");

    Case = "the window: now - 1024 admitted";
    x = Reset(8, 8 * 192, 0, (ULONG)(1000 - 1024));
    AxisSynced(1000, 0, 1000);
    CHECK(hcdIsoAdmit(&Core, x) == XHCI_USBD_STATUS_SUCCESS, "admitted");

    Case = "a start in the past: now - 1025 refused, no StartFrame written";
    x = Reset(8, 8 * 192, 0, (ULONG)(1000 - 1025));
    AxisSynced(1000, 0, 1000);
    CHECK(hcdIsoAdmit(&Core, x) == HCD_USBD_BAD_START_FRAME, "refused, bad start frame");
    CHECK(hcdXferRdcuStatus(HCD_USBD_BAD_START_FRAME) == RDCU_E_FRAME,
          "the status maps to RDCU_E_FRAME");
    CHECK(Xfer.StartFrame == (ULONG)(1000 - 1025), "no StartFrame written");
}

static VOID TestPublish(VOID)
{
    PHCD_XFER x;
    PUSBPORT_ISO_TRANSFER blk;

    Case = "publication: ASAP over the real axis";
    x = Reset(4, 4 * 192, 1, 77);
    AxisSynced(100, 0, 1000);
    blk = hcdIsoBlock(x);
    blk->NumberOfPackets = 4;
    CHECK(hcdIsoPublish(&Core, &Pipe, x) == XHCI_XFER_OK, "published");
    CHECK(Xfer.StartFrame == 100 + 2 + 1, "now + IST + 1");
    CHECK(blk->Packet[0].FrameNumber == 103, "packet 0's frame");
    CHECK(Pipe.IsoNext == 103 + 4, "the pipe's next frame");

    Case = "publication: the axis advancing since the admission's reading";
    x = Reset(4, 4 * 192, 1, 77);
    AxisSynced(100, 0, 1000);
    CHECK(hcdIsoAdmit(&Core, x) == XHCI_USBD_STATUS_SUCCESS, "admitted at 100");
    ClockMs = 1010;
    SetMfindex(110, 0);
    blk = hcdIsoBlock(x);
    blk->NumberOfPackets = 4;
    CHECK(hcdIsoPublish(&Core, &Pipe, x) == XHCI_XFER_OK, "published");
    CHECK(Core.Hc.FrameNumber == 110, "the axis advanced by the counter's delta");
    CHECK(Xfer.StartFrame == 110 + 3, "published at the frame now");

    Case = "publication: MFINDEX wrapping from 3FFFh to 0";
    x = Reset(4, 4 * 192, 1, 77);
    AxisSynced(2047, 7, 2000);
    blk = hcdIsoBlock(x);
    blk->NumberOfPackets = 4;
    CHECK(hcdIsoPublish(&Core, &Pipe, x) == XHCI_XFER_OK, "published at 2047");
    CHECK(Xfer.StartFrame == 2047 + 3, "packet 0 at the last frame");
    ClockMs = 2001;
    SetMfindex(0, 0);
    CHECK(hcdIsoPublish(&Core, &Pipe, x) == XHCI_XFER_OK, "published across the wrap");
    CHECK(Core.Hc.FrameNumber == 2048, "one frame on, never back");
    CHECK(Xfer.StartFrame == 2048 + 3, "the next start after the wrap");

    Case = "publication: a stalled sampling";
    x = Reset(4, 4 * 192, 1, 77);
    AxisSynced(100, 0, 1000);
    Mfindex = 0xFFFFFFFFUL;
    blk = hcdIsoBlock(x);
    blk->NumberOfPackets = 4;
    CHECK(hcdIsoPublish(&Core, &Pipe, x) == XHCI_XFER_OK, "published, SIA");
    CHECK(Core.Hc.FrameNumber == 100, "the published number, unchanged by the stall");
    CHECK(Xfer.StartFrame == 100 + 3, "estimated from the published number");
    CHECK(Core.Hc.FrameReadFailures == 2, "the sample and the Frame ID each refused");

    Case = "the axis while the controller is stopped (rule 3)";
    AxisSynced(100, 0, 1000);
    Core.Hc.Flags &= ~XHCI_EXT_FLAG_RUNNING;
    CHECK(XhciFrameNumber(&Core.Hc) == 101, "one more, no counter run");
    CHECK(XhciFrameNumber(&Core.Hc) == 102, "one more again");
    CHECK(Core.Hc.FrameSynced == 0 && Core.Hc.FrameCongruent == 0,
          "the congruence dropped with the stall");

    Case = "publication: delayed a lap with no sample between (rule 5)";
    x = Reset(4, 4 * 192, 1, 77);
    AxisSynced(100, 0, 1000);
    CHECK(hcdIsoAdmit(&Core, x) == XHCI_USBD_STATUS_SUCCESS, "admitted at 100");
    ClockMs = 6000;
    SetMfindex(1004, 0);        /* (100 + 5000) & 0x7FF */
    blk = hcdIsoBlock(x);
    blk->NumberOfPackets = 4;
    CHECK(hcdIsoPublish(&Core, &Pipe, x) == XHCI_XFER_OK, "published");
    CHECK(Core.Hc.FrameNumber == 5100, "the guard recovered the lap");
    CHECK(Xfer.StartFrame == 5100 + 3, "the publication sees the frame now");

    Case = "publication: an explicit start by Frame IDs";
    x = Reset(4, 4 * 192, 0, 500);
    AxisSynced(100, 0, 1000);
    blk = hcdIsoBlock(x);
    blk->NumberOfPackets = 4;
    PlanExplicit = XHCI_ISO_START_FRAME_IDS;
    CHECK(hcdIsoPublish(&Core, &Pipe, x) == XHCI_XFER_OK, "published");
    CHECK(Xfer.StartFrame == 500, "the frame asked, written as scheduled");
    CHECK(blk->Packet[0].FrameNumber == 500, "packet 0 at the frame asked");

    Case = "publication: an explicit start moved to SIA, the pipe idle";
    x = Reset(4, 4 * 192, 0, 500);
    AxisSynced(100, 0, 1000);
    blk = hcdIsoBlock(x);
    blk->NumberOfPackets = 4;
    PlanExplicit = XHCI_ISO_START_SIA_NO_CFC;
    CHECK(hcdIsoPublish(&Core, &Pipe, x) == XHCI_XFER_OK, "published");
    CHECK(Xfer.StartFrame == 100 + 2 + 1, "the estimate: now + IST + 1");
    CHECK(Pipe.IsoNext == 103 + 4, "the pipe's next frame from the estimate");

    Case = "publication: an explicit start moved to SIA behind queued TDs";
    x = Reset(4, 4 * 192, 0, 500);
    AxisSynced(100, 0, 1000);
    blk = hcdIsoBlock(x);
    blk->NumberOfPackets = 4;
    Queue.Count = 3;
    Pipe.IsoNext = 140;
    PlanExplicit = XHCI_ISO_START_SIA_UNUSABLE;
    CHECK(hcdIsoPublish(&Core, &Pipe, x) == XHCI_XFER_OK, "published");
    CHECK(Xfer.StartFrame == 140 && Pipe.IsoNext == 144,
          "the estimate: the pipe's next frame");

    Case = "publication: refused, no StartFrame written";
    x = Reset(4, 4 * 192, 0, 500);
    AxisSynced(100, 0, 1000);
    blk = hcdIsoBlock(x);
    blk->NumberOfPackets = 4;
    SubmitAnswer = XHCI_XFER_BUSY;
    CHECK(hcdIsoPublish(&Core, &Pipe, x) == XHCI_XFER_BUSY, "busy");
    CHECK(Xfer.StartFrame == 500 && Pipe.IsoNext == 0,
          "neither StartFrame nor the pipe's next frame moved");
}

int main(void)
{
    TestAdmit();
    TestPublish();
    CHECK(Stray == 0, "nothing else reached");
    if (Fails != 0) {
        printf("test_xhci_isopub: %d failures\n", Fails);
        return 1;
    }
    printf("test_xhci_isopub: 0 failures\n");
    return 0;
}

/* Synthetic retry clock; context: any, no lock acquired. */
RDCU_U32 RdcuSvcClockUnits(void) { return 0; }
/* Retry disabled model; context: work/deferred, controller lock held. */
void RdcuSvcRetryFacts(RDCU_HOST *host, RDCU_RETRY_FACTS *out)
{
    (void)host;
    out->MessageLost = 0;
    out->MessageBarred = 0;
    out->MessageQueryReleased = 0;
    out->MessageRemoval = 0;
    out->Powered = 0;
    out->SuspendedWhilePowered = 0;
    out->Started = 0;
    out->WindowLive = 0;
    out->LifetimeAdmitted = 0;
}
