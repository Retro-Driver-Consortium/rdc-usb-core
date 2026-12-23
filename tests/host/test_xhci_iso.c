/*
 * test_xhci_iso.c - host test of the xHCI core's isochronous transfer path
 * on the transfer the record carries (src/xhci/xhci_xferio.c,
 * hcdIsoPackets, hcdIsoAdmit, hcdIsoFill, hcdIsoPublish and hcdIsoComplete;
 * design record 0047, slice 2), on a fake host:
 *
 * - the packets' check (design record 0063, section 6): over random packet
 *   lists, the answer of a model of the rule, the owner's lengths read and
 *   never written, each packet within the buffer and not past the next
 *   packet's offset, a gap between two packets admitted;
 * - the admission's refusals: a zero-bandwidth pipe, more packets than the
 *   pipe takes (counted too large), a malformed list (counted malformed),
 *   an explicit start outside the Frame ID window; an ASAP request and an
 *   explicit one inside the window admitted;
 * - the record's block filled from the transfer's packets, at their places
 *   in the share, an empty packet given one empty TRB;
 * - the publication: the frame axis sampled in its hold before the Frame
 *   ID's reading; an explicit start read from the transfer; StartFrame
 *   and the pipe's next frame written for both policies, an explicit start
 *   moved to SIA taking the ASAP estimate (record 0063, step 2x); nothing
 *   written for a refused publication; the system time read through the
 *   host only when the timing says so;
 * - the end of a transfer whose start the admission refused: RDCU_E_FRAME;
 * - the end: each packet's bytes (IN) or 0 (OUT), its contract status, and
 *   its exact USBD status kept in the host's list (a data underrun stored
 *   as success, any other code as it came); the request's status (all
 *   failed, some failed, cancelled, gone, never on the ring) and bytes.
 *
 * xhci_xferio.c is built in this unit and linked with the pure
 * xhci_pipe.c; the engine and the host are stubs.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif
#include "../../src/xhci/xhci_xferio.c"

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

static ULONG FrameNow;
static ULONG SysReads;
static ULONG TimingSays;
static ULONG SubmitAnswer;
static ULONG Submits;
static ULONG Finalised;
static ULONG Stray;
/* Reached by xhci_xferio.c only for a direct record or a retired one (design record 0061, step 2); no case here reaches them. */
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
/* The order of the publication's two calls of the axis (design record
 * 0063, step 2x: the guarded sample first, in the same hold), and the
 * plan's answer for an explicit start (XHCI_ISO_START_FRAME_IDS unless a
 * case moves it). */
static ULONG AxisCalls;
static ULONG SampleAt;
static ULONG IdNowAt;
static ULONG PlanExplicit = XHCI_ISO_START_FRAME_IDS;
VOID XhciFrameSample(PXHCI_EXTENSION ext) { (VOID)ext; SampleAt = ++AxisCalls; }
ULONG XhciFrameIdNow(PXHCI_EXTENSION ext, ULONG *frameId) { (VOID)ext; IdNowAt = ++AxisCalls; *frameId = FrameNow; return 1; }
ULONG XhciFrameNumber(PXHCI_EXTENSION ext) { (VOID)ext; return FrameNow; }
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
VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql) { (VOID)ext; *oldIrql = 0; }
VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql) { (VOID)ext; (VOID)oldIrql; }
VOID hcdWaitingFlush(PHCD_PIPE pipe, PLIST_ENTRY out) { (VOID)pipe; (VOID)out; Stray++; }
VOID hcdWaitingRefuse(PLIST_ENTRY list, PHCD_USB_DEVICE dev, LONG usbd, ULONG contained)
{
    (VOID)list; (VOID)dev; (VOID)usbd; (VOID)contained; Stray++;
}
/* The completion pass's calls (record 0047, slice 6): not reached here. */
VOID HcdDmaUnmap(struct _HCD_CONTROLLER *hc, PHCD_XFER x) { (VOID)hc; (VOID)x; Stray++; }
/* The wide claim's eligibility (xhci_xpipe.c), which the core's own
 * hcdWideClaim calls since design record 0058, step 2: not reached here. */
ULONG XhciXpipeEligible(ULONG bulk, ULONG in, ULONG stream, ULONG chunk,
                        ULONG length, ULONG span, ULONG grant, ULONG entryFree)
{
    (VOID)bulk; (VOID)in; (VOID)stream; (VOID)chunk; (VOID)length; (VOID)span;
    (VOID)grant; (VOID)entryFree; Stray++; return 0;
}
/* The promotion's decision and the promoted record's machine
 * (xhci_xpipe.c), which the core's own XhciXferPromoteDecide and
 * XhciXferPromoteEnd call since design record 0058, step 3: not reached
 * here. */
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
/* The wide pool's open and close (design record 0058, step 4): not
 * reached here. */
void *RdcuSvcMemAlloc(RDCU_SIZE bytes) { (VOID)bytes; Stray++; return NULL; }
VOID XhciMemFree(PVOID p) { (VOID)p; Stray++; }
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
/* A function PDO's requests (record 0047, slice 7): not reached here. */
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
/* The device's holds on kept memory (record 0039, xhci_ctl.c), reached by
 * the drain only. */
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
PXHCI_TRANSFER XhciXferQueueDrain(PXHCI_TRANSFER_QUEUE queue, LONG status, PULONG count)
{
    PXHCI_TRANSFER head;

    (VOID)status;
    head = queue->Head;
    *count = queue->Count;
    queue->Head = queue->Tail = NULL;
    queue->Count = 0;
    return head;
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

/* ---- Helpers ------------------------------------------------------- */

static ULONG Seed = 12345;
static ULONG Rand(ULONG n)
{
    Seed = Seed * 1103515245UL + 12345UL;
    return (Seed >> 8) % n;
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
    /* the owner's lengths (record 0063, section 6): each up to the next
       packet's offset, the last to the buffer's end */
    for (i = 0; i < count && i < XHCI_XFER_MAX_ISO_PAGE_PACKETS; i++) {
        Packets[i].Offset = i * (length / (count ? count : 1));
        Packets[i].Length = (i + 1 < count) ? length / count
                                            : length - Packets[i].Offset;
    }
    FrameNow = 1000;
    AxisCalls = 0;
    SampleAt = 0;
    IdNowAt = 0;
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

/* Section 6's rule (design record 0063, question 1317), written apart: the
 * owner's lengths read, each packet within the buffer, none past the next
 * packet's offset, none above the payload. */
static ULONG ModelPackets(const RDCU_ISO_PACKET *p, ULONG count, ULONG length,
                          ULONG maxCount, ULONG maxp)
{
    ULONG i;
    double end;

    if (count == 0 || count > maxCount || length == 0) {
        return XHCI_PIPE_BAD_PARAM;
    }
    for (i = 0; i < count; i++) {
        end = (double)p[i].Offset + (double)p[i].Length;
        if (end > (double)length) {
            return XHCI_PIPE_BAD_PARAM;
        }
        if (i + 1 < count && (double)p[i + 1].Offset < end) {
            return XHCI_PIPE_BAD_PARAM;
        }
        if (maxp != 0 && p[i].Length > maxp) {
            return XHCI_PIPE_BAD_PARAM;
        }
    }
    return XHCI_PIPE_OK;
}

static VOID TestPacketsEquivalence(VOID)
{
    static RDCU_ISO_PACKET before[XHCI_XFER_MAX_ISO_PAGE_PACKETS];
    ULONG round;
    ULONG count;
    ULONG length;
    ULONG maxp;
    ULONG ref;
    ULONG got;
    ULONG i;
    ULONG step;
    ULONG same;
    ULONG gaps;
    ULONG refused;

    Case = "the packets' check: the owner's lengths, against the rule";
    same = 0;
    refused = 0;
    gaps = 0;
    for (round = 0; round < 20000; round++) {
        count = Rand(132);
        length = Rand(8) == 0 ? 0 : Rand(count * 1100UL + 1UL);
        maxp = Rand(4) == 0 ? 0 : 1 + Rand(3072);
        memset(&Xfer, 0, sizeof(Xfer));
        memset(Packets, 0, sizeof(Packets));
        Xfer.Packets = Packets;
        Xfer.PacketCount = count;
        step = (count != 0) ? length / count : 0;
        for (i = 0; i < count && i < XHCI_XFER_MAX_ISO_PAGE_PACKETS; i++) {
            Packets[i].Offset = (Rand(16) == 0) ? Rand(length + 100) : i * step;
            switch (Rand(128)) {
            case 0:
                Packets[i].Length = Rand(5000);         /* anything */
                break;
            case 1:
                Packets[i].Length = 0xFFFFFFF0UL + Rand(16); /* wraps a sum */
                break;
            case 2:
                Packets[i].Length = step + 1;           /* one past the next */
                break;
            case 3: case 4: case 5: case 6: case 7: case 8:
                Packets[i].Length = (step > 0) ? Rand(step) : 0; /* a gap after */
                break;
            default:
                Packets[i].Length = step;               /* up to the next */
                break;
            }
        }
        if (count > XHCI_XFER_MAX_ISO_PAGE_PACKETS) {
            /* Past the list's room the host keeps the count; the bound refuses
             * it first. */
            got = hcdIsoPackets(&Xfer, length, XHCI_XFER_MAX_ISO_PAGE_PACKETS, maxp);
            CHECK(got == XHCI_PIPE_BAD_PARAM, "a count past the bound refused");
            continue;
        }
        memcpy(before, Packets, sizeof(before));
        ref = ModelPackets(Packets, count, length, XHCI_XFER_MAX_ISO_PAGE_PACKETS, maxp);
        got = hcdIsoPackets(&Xfer, length, XHCI_XFER_MAX_ISO_PAGE_PACKETS, maxp);
        CHECK(ref == got, "the rule's answer");
        CHECK(memcmp(before, Packets, sizeof(before)) == 0,
              "no packet's length or offset written");
        if (got != XHCI_PIPE_OK) {
            refused++;
        }
        if (got == XHCI_PIPE_OK) {
            same++;
            for (i = 0; i + 1 < count; i++) {
                if (Packets[i].Offset + Packets[i].Length < Packets[i + 1].Offset) {
                    gaps++;
                    break;
                }
            }
        }
    }
    CHECK(same > 1000, "enough admitted lists compared");
    CHECK(gaps > 100, "lists with a gap between two packets admitted");
    CHECK(refused > 1000, "enough refused lists compared");
}

static VOID TestAdmit(VOID)
{
    PHCD_XFER x;

    Case = "admission: ASAP admitted";
    x = Reset(8, 8 * 192, 1, 0);
    CHECK(hcdIsoAdmit(&Core, x) == XHCI_USBD_STATUS_SUCCESS, "admitted");
    CHECK(Packets[0].Length == 192 && Packets[7].Length == 192, "the owner's lengths kept");

    Case = "admission: a packet past the next one's offset";
    x = Reset(4, 4 * 192, 1, 0);
    Packets[1].Length = 193;
    CHECK(hcdIsoAdmit(&Core, x) == HCD_USBD_INVALID_PARAMETER, "refused");
    CHECK(Core.Hc.IsoRefusalsMalformed == 1 && Packets[1].Length == 193,
          "counted malformed, its length not rewritten");

    Case = "admission: the last packet past the buffer";
    x = Reset(4, 4 * 192, 1, 0);
    Packets[3].Length = 193;
    CHECK(hcdIsoAdmit(&Core, x) == HCD_USBD_INVALID_PARAMETER, "refused");

    Case = "admission: a gap between two packets";
    x = Reset(4, 4 * 192, 1, 0);
    Packets[1].Length = 100;
    Packets[3].Length = 10;
    CHECK(hcdIsoAdmit(&Core, x) == XHCI_USBD_STATUS_SUCCESS, "admitted");
    CHECK(Packets[1].Length == 100 && Packets[3].Length == 10,
          "the owner's lengths, not the offsets'");
    CHECK(Core.Hc.IsoRefusalsTooLarge == 0 && Core.Hc.IsoRefusalsMalformed == 0, "nothing counted");

    Case = "admission: an explicit start inside the window";
    x = Reset(8, 8 * 192, 0, 1010);
    CHECK(hcdIsoAdmit(&Core, x) == XHCI_USBD_STATUS_SUCCESS, "admitted");

    Case = "admission: an explicit start past the window";
    x = Reset(8, 8 * 192, 0, 1000 + 2000);
    CHECK(hcdIsoAdmit(&Core, x) == HCD_USBD_BAD_START_FRAME, "refused, bad start frame");

    Case = "admission: a zero-bandwidth pipe";
    x = Reset(8, 8 * 192, 1, 0);
    Pipe.Ep.MaxPacketSize = 0;
    Pipe.Ep.MaxEsitPayload = 0;
    CHECK(hcdIsoAdmit(&Core, x) == HCD_USBD_INVALID_PARAMETER, "refused");
    CHECK(Core.Hc.IsoRefusalsTooLarge == 0 && Core.Hc.IsoRefusalsMalformed == 0, "nothing counted");

    Case = "admission: more packets than the pipe takes";
    x = Reset(70, 70 * 100, 1, 0);
    Pipe.IsoMaxPackets = 62;
    CHECK(hcdIsoAdmit(&Core, x) == HCD_USBD_INVALID_PARAMETER, "refused");
    CHECK(Core.Hc.IsoRefusalsTooLarge == 1, "counted too large");
    CHECK(Core.Hc.IsoRefusalsMalformed == 0, "not counted malformed");

    Case = "admission: a packet above the payload";
    x = Reset(2, 4000, 1, 0);
    Packets[1].Offset = 2000;
    CHECK(hcdIsoAdmit(&Core, x) == HCD_USBD_INVALID_PARAMETER, "refused");
    CHECK(Core.Hc.IsoRefusalsMalformed == 1, "counted malformed");

    Case = "admission: offsets out of order";
    x = Reset(3, 600, 1, 0);
    Packets[1].Offset = 400;
    Packets[2].Offset = 300;
    CHECK(hcdIsoAdmit(&Core, x) == HCD_USBD_INVALID_PARAMETER, "refused");
    CHECK(Core.Hc.IsoRefusalsMalformed == 1, "counted malformed");
}

static VOID TestFill(VOID)
{
    PHCD_XFER x;
    PUSBPORT_ISO_TRANSFER blk;

    Case = "the block from the transfer";
    x = Reset(4, 4 * 192, 1, 0);
    Packets[3].Offset = Packets[2].Offset;   /* packet 2 empty */
    Packets[2].Length = 0;
    Packets[3].Length = 384;
    CHECK(hcdIsoAdmit(&Core, x) == XHCI_USBD_STATUS_SUCCESS, "admitted");
    x->StageIsoBase = 0;
    x->StagePage = 0;
    x->Sg.List.SgElementCount = 1;
    x->Sg.List.SgElement[0].SgOffset = 0;
    x->Sg.List.SgElement[0].SgTransferLength = 4 * 192;
    x->Sg.List.SgElement[0].SgPhysicalAddressLo = 0x100000UL;
    CHECK(hcdIsoFill(x) == 1, "filled");
    blk = hcdIsoBlock(x);
    CHECK(blk->NumberOfPackets == 4, "the transfer's count");
    CHECK(blk->Packet[0].Length == 192 && blk->Packet[1].Length == 192, "the owner's lengths");
    CHECK(blk->Packet[2].Length == 0 && blk->Packet[2].FragmentCount == 1, "an empty packet's one TRB");
    CHECK(blk->Packet[3].Length == 384, "the last to the buffer's end");
    CHECK(blk->Packet[1].Fragment0AddressLo == 0x100000UL + 192, "at its place in the share");
    CHECK(blk->Packet[3].Fragment0AddressLo == 0x100000UL + 384, "the last at its offset");
}

static VOID TestPublish(VOID)
{
    PHCD_XFER x;
    PUSBPORT_ISO_TRANSFER blk;

    Case = "publication: an explicit start";
    x = Reset(4, 4 * 192, 0, 1100);
    (VOID)hcdIsoAdmit(&Core, x);
    blk = hcdIsoBlock(x);
    blk->NumberOfPackets = 4;
    CHECK(hcdIsoPublish(&Core, &Pipe, x) == XHCI_XFER_OK, "published");
    CHECK(blk->Packet[0].FrameNumber == 1100, "from the transfer's StartFrame");
    CHECK(Xfer.StartFrame == 1100, "an explicit start by Frame IDs written as asked");
    CHECK(Pipe.IsoNext == 1100 + 4, "the pipe's next frame after it");
    CHECK(SysReads == 0, "no system time read");
    CHECK(SampleAt == 1 && IdNowAt == 2,
          "the axis sampled in the hold before the Frame ID's reading");

    Case = "publication: an explicit start moved to SIA, the pipe idle";
    x = Reset(4, 4 * 192, 0, 1100);
    (VOID)hcdIsoAdmit(&Core, x);
    blk = hcdIsoBlock(x);
    blk->NumberOfPackets = 4;
    Core.Hc.HcInfo.IstFrames = 2;
    PlanExplicit = XHCI_ISO_START_SIA_NO_CFC;
    CHECK(hcdIsoPublish(&Core, &Pipe, x) == XHCI_XFER_OK, "published");
    CHECK(Xfer.StartFrame == 1000 + 2 + 1, "the estimate: now + IST + 1");
    CHECK(Pipe.IsoNext == 1003 + 4, "the pipe's next frame from the estimate");

    Case = "publication: an explicit start moved to SIA behind queued TDs";
    x = Reset(4, 4 * 192, 0, 1100);
    (VOID)hcdIsoAdmit(&Core, x);
    blk = hcdIsoBlock(x);
    blk->NumberOfPackets = 4;
    Queue.Count = 3;
    Pipe.IsoNext = 1040;
    PlanExplicit = XHCI_ISO_START_SIA_UNUSABLE;
    CHECK(hcdIsoPublish(&Core, &Pipe, x) == XHCI_XFER_OK, "published");
    CHECK(Xfer.StartFrame == 1040 && Pipe.IsoNext == 1044,
          "the estimate: the pipe's next frame");

    Case = "publication: a new flow's first Frame ID";
    x = Reset(4, 4 * 192, 0, 1100);
    (VOID)hcdIsoAdmit(&Core, x);
    blk = hcdIsoBlock(x);
    blk->NumberOfPackets = 4;
    Queue.Count = 3;
    Pipe.IsoNext = 1040;
    PlanExplicit = XHCI_ISO_START_FIRST_FRAME_ID;
    CHECK(hcdIsoPublish(&Core, &Pipe, x) == XHCI_XFER_OK, "published");
    CHECK(Xfer.StartFrame == 1100 && Pipe.IsoNext == 1104,
          "the frame asked, which the first TD names");

    Case = "publication: ASAP";
    x = Reset(4, 4 * 192, 1, 77);
    (VOID)hcdIsoAdmit(&Core, x);
    blk = hcdIsoBlock(x);
    blk->NumberOfPackets = 4;
    TimingSays = 1;
    CHECK(hcdIsoPublish(&Core, &Pipe, x) == XHCI_XFER_OK, "published");
    CHECK(Xfer.StartFrame == blk->Packet[0].FrameNumber, "the chosen frame written to the transfer");
    CHECK(Xfer.StartFrame != 77, "not the client's");
    CHECK(SysReads == 1, "the system time read through the host once");
    CHECK(Pipe.IsoTiming.GapAt == 0x12345UL, "the gap stamped with it");

    Case = "publication: refused";
    x = Reset(4, 4 * 192, 1, 77);
    blk = hcdIsoBlock(x);
    blk->NumberOfPackets = 4;
    SubmitAnswer = XHCI_XFER_BUSY;
    CHECK(hcdIsoPublish(&Core, &Pipe, x) == XHCI_XFER_BUSY, "busy");
    CHECK(Xfer.StartFrame == 77, "the transfer's StartFrame untouched");

    Case = "publication: an explicit start refused";
    x = Reset(4, 4 * 192, 0, 1100);
    blk = hcdIsoBlock(x);
    blk->NumberOfPackets = 4;
    PlanExplicit = XHCI_ISO_START_SIA_NO_CFC;
    SubmitAnswer = XHCI_XFER_BUSY;
    CHECK(hcdIsoPublish(&Core, &Pipe, x) == XHCI_XFER_BUSY, "busy");
    CHECK(Xfer.StartFrame == 1100 && Pipe.IsoNext == 0,
          "neither StartFrame nor the pipe's next frame moved");

    Case = "the transfer's end: a bad start frame";
    CHECK(hcdXferRdcuStatus(HCD_USBD_BAD_START_FRAME) == RDCU_E_FRAME,
          "RDCU_E_FRAME");
}

static VOID TestComplete(VOID)
{
    PHCD_XFER x;
    PUSBPORT_ISO_TRANSFER blk;
    ULONG bytes;
    LONG st;

    Case = "publication waits for the event verdict";
    x = Reset(1, 192, 1, 0);
    Core.Hc.IsoDrainPending = 1;
    CHECK(hcdIsoPublish(&Core, x->Pipe, x) == XHCI_XFER_BUSY,
          "a provisional retirement cannot supply ring space");
    Core.Hc.IsoDrainPending = 0;
    Core.Hc.IsoLossLatched = 1;
    CHECK(hcdIsoPublish(&Core, x->Pipe, x) == XHCI_XFER_BUSY,
          "loss keeps ring space frozen until recovery");

    Case = "the end: engine answers, IN";
    x = Reset(4, 4 * 192, 1, 0);
    blk = hcdIsoBlock(x);
    blk->Packet[0].Status = XHCI_USBD_STATUS_SUCCESS;
    blk->Packet[0].LengthTransferred = 192;
    blk->Packet[1].Status = XHCI_USBD_STATUS_DATA_UNDERRUN;
    blk->Packet[1].LengthTransferred = 100;
    blk->Packet[2].Status = (XHCI_USBD_STATUS)0xC0000011L;
    blk->Packet[2].LengthTransferred = 0;
    blk->Packet[3].Status = HCD_USBD_STALL_PID;
    blk->Packet[3].LengthTransferred = 0;
    st = hcdIsoComplete(x, 1, XHCI_USBD_STATUS_SUCCESS, &bytes);
    CHECK(Finalised == 1, "the engine's packets finalised once");
    CHECK(st == XHCI_USBD_STATUS_SUCCESS, "some packets good: success");
    CHECK(bytes == 292, "the bytes");
    CHECK(UsbdList[0] == (ULONG)XHCI_USBD_STATUS_SUCCESS, "a success kept");
    CHECK(UsbdList[1] == (ULONG)XHCI_USBD_STATUS_SUCCESS, "a data underrun stored as success");
    CHECK(UsbdList[2] == 0xC0000011UL, "an error's exact USBD status kept");
    CHECK(UsbdList[3] == (ULONG)HCD_USBD_STALL_PID, "a stall's exact USBD status kept");
    CHECK(Packets[0].Actual == 192 && Packets[1].Actual == 100, "the IN bytes");
    CHECK(Packets[0].Status == RDCU_OK && Packets[1].Status == RDCU_OK, "contract status OK");
    CHECK(Packets[2].Status == RDCU_E_IO, "an error as RDCU_E_IO");
    CHECK(Packets[3].Status == RDCU_E_STALL, "a stall as RDCU_E_STALL");

    Case = "the end: OUT";
    x = Reset(2, 2 * 192, 1, 0);
    x->In = 0;
    blk = hcdIsoBlock(x);
    blk->Packet[0].Status = XHCI_USBD_STATUS_SUCCESS;
    blk->Packet[0].LengthTransferred = 192;
    blk->Packet[1].Status = XHCI_USBD_STATUS_SUCCESS;
    blk->Packet[1].LengthTransferred = 192;
    st = hcdIsoComplete(x, 1, XHCI_USBD_STATUS_SUCCESS, &bytes);
    CHECK(st == XHCI_USBD_STATUS_SUCCESS && bytes == 384, "success, the bytes");
    CHECK(Packets[0].Actual == 0 && Packets[1].Actual == 0, "OUT packets' bytes 0");

    Case = "the end: every packet failed";
    x = Reset(2, 2 * 192, 1, 0);
    blk = hcdIsoBlock(x);
    blk->Packet[0].Status = (XHCI_USBD_STATUS)0xC0000011L;
    blk->Packet[1].Status = (XHCI_USBD_STATUS)0xC0000012L;
    st = hcdIsoComplete(x, 1, XHCI_USBD_STATUS_SUCCESS, &bytes);
    CHECK(st == HCD_USBD_ISOCH_REQUEST_FAILED, "the request failed");
    CHECK(UsbdList[1] == 0xC0000012UL, "each exact status kept");

    Case = "the end: lost events";
    x = Reset(2, 2 * 192, 1, 0);
    blk = hcdIsoBlock(x);
    x->Xfer.Flags = XHCI_XFER_FLAG_ISO_LOST;
    blk->Packet[0].Status = XHCI_USBD_STATUS_INTERNAL_HC_ERROR;
    blk->Packet[1].Status = XHCI_USBD_STATUS_INTERNAL_HC_ERROR;
    st = hcdIsoComplete(x, 1, XHCI_USBD_STATUS_INTERNAL_HC_ERROR, &bytes);
    CHECK(st == XHCI_USBD_STATUS_INTERNAL_HC_ERROR && bytes == 0,
          "controller failure and no bytes");
    CHECK(Packets[0].Actual == 0 && Packets[1].Actual == 0 &&
          Packets[0].Status == RDCU_E_IO && Packets[1].Status == RDCU_E_IO,
          "no bytes in either failed interval");

    Case = "the end: cancelled on the ring";
    x = Reset(2, 2 * 192, 1, 0);
    blk = hcdIsoBlock(x);
    blk->Packet[0].Status = HCD_USBD_CANCELED;
    blk->Packet[1].Status = HCD_USBD_CANCELED;
    st = hcdIsoComplete(x, 1, HCD_USBD_CANCELED, &bytes);
    CHECK(st == HCD_USBD_CANCELED, "the request cancelled");
    CHECK(Packets[0].Status == RDCU_E_CANCELLED, "a cancelled packet");

    Case = "the end: never on the ring";
    x = Reset(3, 3 * 192, 1, 0);
    st = hcdIsoComplete(x, 0, HCD_USBD_DEVICE_GONE, &bytes);
    CHECK(Finalised == 0, "nothing finalised");
    CHECK(st == HCD_USBD_DEVICE_GONE && bytes == 0, "the record's status, no bytes");
    CHECK(UsbdList[0] == (ULONG)HCD_USBD_DEVICE_GONE && UsbdList[2] == (ULONG)HCD_USBD_DEVICE_GONE,
          "every packet the refusal");
    CHECK(Packets[1].Status == RDCU_E_GONE && Packets[1].Actual == 0, "gone, no bytes");
    CHECK(UsbdList[3] == 0xEEEEEEEEUL, "nothing written past the count");

    Case = "the end: a start the admission refused at the fill";
    x = Reset(3, 3 * 192, 0, 1000 + 2000);
    CHECK(hcdIsoAdmit(&Core, x) == HCD_USBD_BAD_START_FRAME, "refused, bad start frame");
    st = hcdIsoComplete(x, 0, HCD_USBD_BAD_START_FRAME, &bytes);
    CHECK(st == HCD_USBD_BAD_START_FRAME && bytes == 0, "the refusal, no bytes");
    CHECK(hcdXferRdcuStatus(st) == RDCU_E_FRAME, "the transfer RDCU_E_FRAME");
    CHECK(Packets[0].Status == RDCU_E_FRAME && Packets[2].Status == RDCU_E_FRAME &&
              Packets[0].Actual == 0 && Packets[2].Actual == 0,
          "every packet RDCU_E_FRAME, no bytes (design record 0063, section 4.7)");
    CHECK(UsbdList[0] == (ULONG)HCD_USBD_BAD_START_FRAME &&
              UsbdList[2] == (ULONG)HCD_USBD_BAD_START_FRAME,
          "the exact USBD status kept");
}

/* The two pipes of the drain cases: the fixture's own (records 1 and 2)
 * and another isochronous pipe of the same device (record 0). */
static HCD_PIPE Other;
static XHCI_TRANSFER_QUEUE OtherQueue;

static VOID DrainReset(VOID)
{
    (VOID)Reset(1, 192, 1, 0);
    memset(&Other, 0, sizeof(Other));
    memset(&OtherQueue, 0, sizeof(OtherQueue));
    /* The fixture's HCD_PIPE has HCD_PIPE_XFERS records, not an isochronous
     * pipe's longer allocation. */
    Pipe.XferCount = HCD_PIPE_XFERS;
    Other.Device = &Device;
    Other.Queue = &OtherQueue;
    Other.XferCount = 1;
    Other.Xfers[0].Pipe = &Other;
    Pipe.Xfers[1].State = HCD_XFER_ON_RING;
    Pipe.Xfers[2].Pipe = &Pipe;
    Pipe.Xfers[2].State = HCD_XFER_ON_RING;
    Pipe.Xfers[2].Isoch = 1;
    Other.Xfers[0].State = HCD_XFER_ON_RING;
    Other.Xfers[0].Isoch = 1;
    Pipe.Xfers[1].Xfer.TransferParameters = &Pipe.Xfers[1];
    Pipe.Xfers[2].Xfer.TransferParameters = &Pipe.Xfers[2];
    Other.Xfers[0].Xfer.TransferParameters = &Other.Xfers[0];
    InitializeListHead(&Core.DoneList);
    InitializeListHead(&Pipe.Held);
    InitializeListHead(&Other.Held);
    Finalised = 0;
}

/* Context: the test's. Whether `x` is on the done list, and how often. */
static ULONG DoneCount(PHCD_XFER x)
{
    PLIST_ENTRY e;
    ULONG n;

    n = 0;
    for (e = Core.DoneList.Flink; e != &Core.DoneList; e = e->Flink) {
        n += (e == &x->Link);
    }
    return n;
}

/*
 * A drain (cancel, close or device gone) between two passes of one event
 * drain whose results the fence still holds (record 0063, section 14.5):
 * the drained pipe's records leave the provisional list, its tail repaired,
 * and are released once as lost; the other pipe's record stays held for the
 * verdict. Then records already on the lost list: this pipe's released with
 * the loss status, the other pipe's left until its own drain.
 */
static VOID TestDrain(VOID)
{
    static const LONG Ends[3] = {
        HCD_USBD_CANCELED, HCD_USBD_CANCELED, HCD_USBD_DEVICE_GONE
    };
    static const char *Names[3] = {
        "cancel between drain passes", "close between drain passes",
        "device gone between drain passes"
    };
    PHCD_XFER x;
    PHCD_XFER y;
    PHCD_XFER z;
    ULONG k;

    for (k = 0; k < 3; k++) {
        Case = Names[k];
        DrainReset();
        x = &Pipe.Xfers[1];
        z = &Pipe.Xfers[2];
        y = &Other.Xfers[0];
        Pipe.Closed = (k == 1);
        Core.Hc.IsoDrainPending = 1;
        Core.Hc.IsoDrainHead = &x->Xfer;
        x->Xfer.Next = &y->Xfer;
        y->Xfer.Next = &z->Xfer;
        Core.Hc.IsoDrainTail = &z->Xfer;
        HcdIoDrainPipe(&Core, &Pipe, Ends[k]);
        CHECK(Core.Hc.IsoDrainHead == &y->Xfer &&
              Core.Hc.IsoDrainTail == &y->Xfer && y->Xfer.Next == NULL,
              "the pipe's provisional records unlinked, the tail repaired");
        CHECK(DoneCount(x) == 1 && DoneCount(z) == 1 &&
              x->State == HCD_XFER_DONE && z->State == HCD_XFER_DONE,
              "the pipe's provisional records released once");
        CHECK((x->Xfer.Flags & XHCI_XFER_FLAG_ISO_LOST) != 0 &&
              (z->Xfer.Flags & XHCI_XFER_FLAG_ISO_LOST) != 0 &&
              Finalised == 2,
              "the pipe's provisional results discarded as lost");
        CHECK(x->StageEvent == 0 && z->StageEvent == 0,
              "no staged copy for a discarded result");
        CHECK(Core.Hc.IsoLostHead == NULL,
              "the released records leave no lost link");
        CHECK(y->State == HCD_XFER_ON_RING && DoneCount(y) == 0 &&
              (y->Xfer.Flags & XHCI_XFER_FLAG_ISO_LOST) == 0,
              "the other pipe's provisional record still held");
        CHECK(Core.Hc.IsoDrainPending == 1, "the verdict still owed");
        /* A later record of the pipe appended after the repair. */
        HcdIoDrainPipe(&Core, &Other, Ends[k]);
        CHECK(Core.Hc.IsoDrainHead == NULL && Core.Hc.IsoDrainTail == NULL,
              "an emptied provisional list has no tail");
        CHECK(DoneCount(y) == 1 && DoneCount(x) == 1 && DoneCount(z) == 1,
              "each record released once over both drains");
    }

    Case = "drain of the provisional list's middle and head";
    DrainReset();
    x = &Pipe.Xfers[1];
    z = &Pipe.Xfers[2];
    y = &Other.Xfers[0];
    Core.Hc.IsoDrainPending = 1;
    Core.Hc.IsoDrainHead = &y->Xfer;
    y->Xfer.Next = &x->Xfer;
    x->Xfer.Next = &z->Xfer;
    Core.Hc.IsoDrainTail = &z->Xfer;
    HcdIoDrainPipe(&Core, &Pipe, HCD_USBD_CANCELED);
    CHECK(Core.Hc.IsoDrainHead == &y->Xfer &&
          Core.Hc.IsoDrainTail == &y->Xfer && y->Xfer.Next == NULL,
          "the tail repaired to the surviving head");

    Case = "lost records on two pipes";
    DrainReset();
    x = &Pipe.Xfers[1];
    z = &Pipe.Xfers[2];
    y = &Other.Xfers[0];
    x->Xfer.Flags = XHCI_XFER_FLAG_ISO_LOST;
    y->Xfer.Flags = XHCI_XFER_FLAG_ISO_LOST;
    x->Xfer.UsbdStatus = XHCI_USBD_STATUS_INTERNAL_HC_ERROR;
    y->Xfer.UsbdStatus = XHCI_USBD_STATUS_INTERNAL_HC_ERROR;
    Core.Hc.IsoLostHead = &y->Xfer;
    y->Xfer.Next = &x->Xfer;
    /* An outstanding record the loss marked, still on the engine's queue. */
    z->Xfer.Flags = XHCI_XFER_FLAG_ISO_LOST;
    Queue.Head = Queue.Tail = &z->Xfer;
    Queue.Count = 1;
    HcdIoDrainPipe(&Core, &Pipe, HCD_USBD_DEVICE_GONE);
    CHECK(Core.Hc.IsoLostHead == &y->Xfer && y->Xfer.Next == NULL &&
          y->State == HCD_XFER_ON_RING && DoneCount(y) == 0,
          "the other pipe's lost record left linked");
    CHECK(DoneCount(x) == 1 && x->State == HCD_XFER_DONE &&
          x->Xfer.Next == NULL && x->StageEvent == 0,
          "this pipe's lost record released once");
    CHECK(x->Xfer.UsbdStatus == XHCI_USBD_STATUS_INTERNAL_HC_ERROR,
          "the released lost record keeps the loss status");
    CHECK(DoneCount(z) == 1 &&
          z->Xfer.UsbdStatus == XHCI_USBD_STATUS_INTERNAL_HC_ERROR,
          "an outstanding lost record drained with the loss status");
    HcdIoDrainPipe(&Core, &Other, HCD_USBD_CANCELED);
    CHECK(Core.Hc.IsoLostHead == NULL && DoneCount(y) == 1 &&
          y->Xfer.UsbdStatus == XHCI_USBD_STATUS_INTERNAL_HC_ERROR,
          "the other pipe releases its own lost record with the loss status");
    CHECK(DoneCount(x) == 1 && DoneCount(z) == 1,
          "the second drain releases nothing of the first pipe again");

    /* The DevAddr hold's software retirement of one record
     * (HcdIoRetireLocked) between two passes: the held record leaves the
     * provisional list and is retired once, never by the verdict. */
    Case = "hold retirement of a held record";
    DrainReset();
    x = &Pipe.Xfers[1];
    z = &Pipe.Xfers[2];
    y = &Other.Xfers[0];
    x->Client = &Xfer;
    Core.Hc.IsoDrainPending = 1;
    Core.Hc.IsoDrainHead = &y->Xfer;
    y->Xfer.Next = &x->Xfer;
    x->Xfer.Next = &z->Xfer;
    Core.Hc.IsoDrainTail = &z->Xfer;
    HcdIoRetireLocked(&Core, x);
    CHECK(Core.Hc.IsoDrainHead == &y->Xfer && y->Xfer.Next == &z->Xfer &&
          Core.Hc.IsoDrainTail == &z->Xfer,
          "the retired record leaves the provisional list");
    CHECK(DoneCount(x) == 1 && x->State == HCD_XFER_DONE,
          "the retired record on the done list once");
    CHECK((x->Xfer.Flags & XHCI_XFER_FLAG_ISO_LOST) != 0 && Finalised == 1,
          "its provisional bytes discarded");
    CHECK(Core.Hc.IsoLostHead == NULL, "and not left on the lost records");
    Core.Hc.IsoDrainHead = &z->Xfer;
    Core.Hc.IsoDrainTail = &z->Xfer;
    HcdIoRetireLocked(&Core, z);
    CHECK(Core.Hc.IsoDrainHead == NULL && Core.Hc.IsoDrainTail == NULL,
          "the last held record leaves no tail");

    Case = "hold retirement of a lost record";
    DrainReset();
    x = &Pipe.Xfers[1];
    y = &Other.Xfers[0];
    x->Client = &Xfer;
    x->Xfer.Flags = XHCI_XFER_FLAG_ISO_LOST;
    Core.Hc.IsoLostHead = &y->Xfer;
    y->Xfer.Next = &x->Xfer;
    HcdIoRetireLocked(&Core, x);
    CHECK(Core.Hc.IsoLostHead == &y->Xfer && y->Xfer.Next == NULL,
          "the retired record leaves the lost records");
    /* A stale lost link would make the drain retry the same record. */
    if (y->Xfer.Next != NULL) {
        return;
    }
    HcdIoDrainPipe(&Core, &Pipe, HCD_USBD_DEVICE_GONE);
    CHECK(DoneCount(x) == 1, "the pipe's drain does not release it again");
    CHECK(Core.Hc.IsoLostHead == &y->Xfer && DoneCount(y) == 0,
          "the other pipe's lost record untouched");

    /* The drain's own host calls (the waiting list, the deferred pass),
     * stubs counted as stray by the earlier cases. */
    Stray = 0;
}

int main(void)
{
    TestPacketsEquivalence();
    TestAdmit();
    TestFill();
    TestPublish();
    TestComplete();
    CHECK(Stray == 0, "nothing else reached");
    TestDrain();
    if (Fails != 0) {
        printf("test_xhci_iso: %d failures\n", Fails);
        return 1;
    }
    printf("test_xhci_iso: 0 failures\n");
    return 0;
}
