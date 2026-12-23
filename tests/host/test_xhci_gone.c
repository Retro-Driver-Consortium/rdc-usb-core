/*
 * test_xhci_gone.c - host test of the xHCI core's parts of a function
 * PDO's cancel, the pipe's wait and the device's departure
 * (src/xhci/xhci_xferio.c, XhciXferMarkLocked, HcdIoWaitPipe and
 * XhciXferDeviceGone; design record 0047, slice 7), on test_xhci_claim.c's
 * fake engine with the host's waits modelled: a record marked cancelled
 * with its pipe's pending mark and staging's cancel given the cancel's
 * status; a pipe's wait ended only when no request waits (asked under the
 * controller lock), no cancel routine runs and every record is free, with
 * the completion pass after each wait, and each stream's pipe waited for
 * too; a device the drain keeps returned at once, and a device drained
 * waited out until its references are back and no cancel routine runs.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif
#include "../../src/xhci/xhci_xferio.c"
#include <stdlib.h>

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
static ULONG Locked;
static ULONG LockPairs;
static ULONG Deferred;
static ULONG Submits2;
static ULONG MultiSays;
static ULONG Stamps;

RDCU_U32 RdcuSvcAtomicAdd(volatile RDCU_U32 *p, RDCU_I32 delta)
{
    *p += (RDCU_U32)delta;
    return *p;
}
ULONG XhciFrameIdNow(PXHCI_EXTENSION ext, ULONG *frameId) { (VOID)ext; *frameId = FrameNow; return 1; }
VOID XhciFrameSample(PXHCI_EXTENSION ext) { (VOID)ext; }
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
    return asap ? XHCI_ISO_START_ASAP : XHCI_ISO_START_FRAME_IDS;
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
VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql)
{
    (VOID)ext;
    *oldIrql = 0;
    if (Locked) {
        LockPairs = 0xFFFF;
    }
    Locked = 1;
}
VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql)
{
    (VOID)ext;
    (VOID)oldIrql;
    if (!Locked) {
        LockPairs = 0xFFFF;
    } else if (LockPairs != 0xFFFF) {
        LockPairs++;
    }
    Locked = 0;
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
VOID XhciBotXferRetired(PXHCI_CORE hc, PHCD_USB_DEVICE dev) { (VOID)hc; (VOID)dev; Stray++; }
VOID HcdDmaMapQueue(struct _HCD_CONTROLLER *hc, PHCD_XFER x) { (VOID)hc; (VOID)x; Stray++; }
/* The device's holds on kept memory (record 0039, xhci_ctl.c), reached by
 * the drain only. */
VOID HcdHubXferRetired(PXHCI_CORE hc, PHCD_USB_DEVICE dev) { (VOID)hc; (VOID)dev; Stray++; }
ULONG HcdQuirkLinkNoOp(PXHCI_CORE hc, PHCD_USB_DEVICE dev) { (VOID)hc; (VOID)dev; Stray++; return 0; }
VOID HcdQuirkLinkPadded(PXHCI_EXTENSION ext, ULONG padded) { (VOID)ext; (VOID)padded; Stray++; }
ULONG HcdStageIsoFill(PXHCI_CORE hc, PHCD_XFER x) { (VOID)hc; (VOID)x; Stray++; return 0; }
ULONG HcdStageMulti(PHCD_XFER x)
{
    (VOID)x;
    return MultiSays;
}
VOID HcdStagePublishedLocked(PXHCI_CORE hc, PHCD_XFER x) { (VOID)hc; (VOID)x; Stray++; }
VOID HcdStageSubmit(PXHCI_CORE hc, PHCD_XFER x)
{
    (VOID)hc;
    (VOID)x;
    if (Locked) {
        LockPairs = 0xFFFF;
    }
    Submits2++;
}
void RdcuSvcWakeWork(RDCU_HOST *host) { (VOID)host; Stray++; }
VOID HcdTraceLocked(PXHCI_CORE hc, ULONG kind, ULONG slot, ULONG dci,
                    ULONG stream, ULONG a, ULONG b)
{
    (VOID)hc; (VOID)kind; (VOID)slot; (VOID)dci; (VOID)stream; (VOID)a; (VOID)b;
    Stray++;
}
VOID HcdTscStamp(PXHCI_XSTAT_STAMP s)
{
    (VOID)s;
    Stamps++;
}
ULONG XhciStreamDoorbell(ULONG dci, ULONG streamId) { (VOID)dci; (VOID)streamId; Stray++; return 0; }
ULONG XhciTdSizeFormOf(ULONG hciVersion) { (VOID)hciVersion; return 0; }
ULONG XhciTolSavePublish(ULONG initialized) { (VOID)initialized; Stray++; return 0; }
VOID XhciWriteDoorbell(PXHCI_EXTENSION ext, ULONG slot, ULONG value) { (VOID)ext; (VOID)slot; (VOID)value; Stray++; }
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


/* ---- The waits' host, modelled ----------------------------------- */

static ULONG Ticks;
static ULONG Passes;
static ULONG WaitingAsks;
static ULONG WaitingUnlocked;
static ULONG WaitingFor;        /* ticks the pipe's requests wait */
static ULONG CancelsFor;        /* ticks a cancel routine runs */
static ULONG FreeAfter;         /* the pass that frees the busy records */
static ULONG RefsDropEach;      /* references each tick returns */
static PHCD_USB_DEVICE RefsDev;
static ULONG StageCancels;
static LONG StageCancelStatus;
static ULONG Fails2, Flushes, DoorFlushes, Holds, FlushReason, Drains;
static PHCD_PIPE BusyPipes[4];

VOID HcdIoWaitTick(struct _HCD_CONTROLLER *hc)
{
    (VOID)hc;
    if (Locked) {
        LockPairs = 0xFFFF;
    }
    Ticks++;
    if (Ticks > 1000) {
        printf("FAIL %s: a wait that never ends\n", Case);
        exit(1);
    }
    if (WaitingFor != 0) {
        WaitingFor--;
    }
    if (CancelsFor != 0) {
        CancelsFor--;
    }
    if (RefsDev != NULL && RefsDev->Refs != 0) {
        RefsDev->Refs -= (LONG)RefsDropEach;
    }
}

/* The completion pass: from the FreeAfter'th on, each busy record freed. */
VOID HcdIoDeferred(struct _HCD_CONTROLLER *hc)
{
    ULONG k;
    ULONG i;

    (VOID)hc;
    if (Locked) {
        LockPairs = 0xFFFF;
    }
    Passes++;
    if (FreeAfter != 0 && Passes >= FreeAfter) {
        for (k = 0; k < 4; k++) {
            if (BusyPipes[k] == NULL) {
                continue;
            }
            for (i = 0; i < BusyPipes[k]->XferCount; i++) {
                BusyPipes[k]->Xfers[i].State = HCD_XFER_FREE;
            }
        }
    }
}

ULONG HcdPipeWaiting(PHCD_PIPE pipe)
{
    (VOID)pipe;
    WaitingAsks++;
    if (!Locked) {
        WaitingUnlocked++;
    }
    return WaitingFor != 0 ? 1UL : 0UL;
}

ULONG HcdIoCancelsRunning(struct _HCD_CONTROLLER *hc)
{
    (VOID)hc;
    return CancelsFor != 0 ? 1UL : 0UL;
}

VOID HcdStageCancelLocked(PXHCI_CORE hc, PHCD_XFER x, LONG usbd)
{
    (VOID)hc; (VOID)x;
    if (!Locked) {
        LockPairs = 0xFFFF;
    }
    StageCancels++;
    StageCancelStatus = usbd;
}
VOID HcdCfgFailDevice(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev) { (VOID)hc; (VOID)dev; Fails2++; }
/* Context: work, no lock. The configuration flush follows mark-gone
 * and the door flush, ahead of pipe drain and reference waiting. */
VOID XhciCfgQueueFlushDevice(PXHCI_CORE hc, PHCD_USB_DEVICE dev, RDCU_U32 reason)
{
    CHECK(hc == &Core && dev == &Device && dev->Gone, "departing device");
    CHECK(DoorFlushes == 1 && Drains == 0 && Ticks == 0, "before the drains and wait");
    Flushes++;
    FlushReason = reason;
}
VOID HcdDoorFlushDevice(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev) { (VOID)hc; (VOID)dev; DoorFlushes++; }
ULONG XhciCtlHoldDevice(PXHCI_CORE hc, PHCD_USB_DEVICE dev) { (VOID)hc; (VOID)dev; Holds++; return 0; }
/* The drain's engine queue and waiting requests: empty here. */
PXHCI_TRANSFER XhciXferQueueDrain(PXHCI_TRANSFER_QUEUE queue, LONG usbdStatus, ULONG *count)
{
    (VOID)queue; (VOID)usbdStatus;
    *count = 0;
    Drains++;
    return NULL;
}
VOID hcdWaitingFlush(PHCD_PIPE pipe, PLIST_ENTRY out) { (VOID)pipe; (VOID)out; }
VOID hcdWaitingRefuse(PLIST_ENTRY list, PHCD_USB_DEVICE dev, LONG usbd, ULONG contained)
{
    (VOID)list; (VOID)dev; (VOID)usbd; (VOID)contained;
}

/* ---- Helpers ------------------------------------------------------- */

static HCD_PIPE StreamPipe;
static HCD_STREAMS Streams;

static VOID Reset(VOID)
{
    ULONG i;

    memset(&Core, 0, sizeof(Core));
    memset(&Pipe, 0, sizeof(Pipe));
    memset(&StreamPipe, 0, sizeof(StreamPipe));
    memset(&Streams, 0, sizeof(Streams));
    memset(&Device, 0, sizeof(Device));
    memset(&Queue, 0, sizeof(Queue));
    memset(BusyPipes, 0, sizeof(BusyPipes));
    InitializeListHead(&Core.DoneList);
    InitializeListHead(&Pipe.Held);
    InitializeListHead(&StreamPipe.Held);
    InitializeListHead(&Device.Ep0Pipe.Held);
    Core.Staging = 1;
    Core.Host = (PVOID)&Queue;
    Pipe.Device = &Device;
    Pipe.XferCount = HCD_PIPE_XFERS;
    StreamPipe.Device = &Device;
    StreamPipe.XferCount = HCD_PIPE_XFERS;
    Device.Ep0Pipe.Device = &Device;
    Device.Ep0Pipe.XferCount = HCD_PIPE_XFERS;
    Device.Ep0Pipe.Queue = &Queue;
    for (i = 0; i < HCD_PIPE_XFERS; i++) {
        Pipe.Xfers[i].Pipe = &Pipe;
        Pipe.Xfers[i].State = HCD_XFER_FREE;
        StreamPipe.Xfers[i].Pipe = &StreamPipe;
        StreamPipe.Xfers[i].State = HCD_XFER_FREE;
        Device.Ep0Pipe.Xfers[i].Pipe = &Device.Ep0Pipe;
        Device.Ep0Pipe.Xfers[i].State = HCD_XFER_FREE;
    }
    Locked = 0;
    LockPairs = 0;
    Stray = 0;
    Ticks = Passes = WaitingAsks = WaitingUnlocked = 0;
    WaitingFor = CancelsFor = FreeAfter = RefsDropEach = 0;
    RefsDev = NULL;
    StageCancels = 0;
    StageCancelStatus = 0;
    Fails2 = Flushes = DoorFlushes = Holds = FlushReason = 0;
    Drains = 0;
}

/* ---- The cases ----------------------------------------------------- */

static VOID TestMark(VOID)
{
    PHCD_XFER x;

    Case = "a record of the PDO marked";
    Reset();
    x = &Pipe.Xfers[1];
    x->State = HCD_XFER_ON_RING;
    Locked = 1;
    XhciXferMarkLocked(&Core, x);
    Locked = 0;
    CHECK(x->CancelRequested == 1, "marked cancelled");
    CHECK(Pipe.CancelPending == 1, "its pipe's pending mark");
    CHECK(StageCancels == 1 && StageCancelStatus == HCD_USBD_CANCELED, "staging's cancel, CANCELED");
    CHECK(Pipe.Xfers[0].CancelRequested == 0 && Pipe.Xfers[2].CancelRequested == 0, "no other record");

    Case = "a record already cancelled with an abort's status";
    Reset();
    x = &Pipe.Xfers[0];
    x->State = HCD_XFER_ON_RING;
    x->CancelStatus = (LONG)0xC0000011L;
    Locked = 1;
    XhciXferMarkLocked(&Core, x);
    Locked = 0;
    CHECK(StageCancelStatus == (LONG)0xC0000011L, "the abort's own status");

    Case = "a record marked with staging off";
    Reset();
    Core.Staging = 0;
    x = &Pipe.Xfers[0];
    x->State = HCD_XFER_ON_RING;
    Locked = 1;
    XhciXferMarkLocked(&Core, x);
    Locked = 0;
    CHECK(x->CancelRequested == 1 && Pipe.CancelPending == 1 && StageCancels == 0, "marked, no staging");
}

static VOID TestWait(VOID)
{
    Case = "a pipe already idle";
    Reset();
    HcdIoWaitPipe(&Core, &Pipe);
    CHECK(Ticks == 0 && Passes == 0, "no wait");
    CHECK(WaitingAsks == 1 && WaitingUnlocked == 0, "the waiting requests asked under the lock");
    CHECK(LockPairs == 1 && !Locked, "one hold of the lock");

    Case = "requests waiting";
    Reset();
    WaitingFor = 3;
    HcdIoWaitPipe(&Core, &Pipe);
    CHECK(Ticks == 3 && Passes == 3, "three waits, a pass after each");
    CHECK(WaitingUnlocked == 0 && LockPairs != 0xFFFF, "asked under the lock, waited outside it");

    Case = "a cancel routine running";
    Reset();
    CancelsFor = 2;
    HcdIoWaitPipe(&Core, &Pipe);
    CHECK(Ticks == 2 && Passes == 2, "two waits");

    Case = "records out until the fourth pass";
    Reset();
    Pipe.Xfers[2].State = HCD_XFER_ON_RING;
    BusyPipes[0] = &Pipe;
    FreeAfter = 4;
    HcdIoWaitPipe(&Core, &Pipe);
    CHECK(Ticks == 4 && Passes == 4, "four waits");
    CHECK(Pipe.Xfers[2].State == HCD_XFER_FREE, "free at the end");

    Case = "a stream's pipe waited for too";
    Reset();
    Pipe.Streams = &Streams;
    Streams.Count = 1;
    Streams.Pipe[1] = &StreamPipe;
    StreamPipe.Xfers[0].State = HCD_XFER_MAPPING;
    BusyPipes[0] = &StreamPipe;
    FreeAfter = 2;
    HcdIoWaitPipe(&Core, &Pipe);
    CHECK(Ticks == 2 && WaitingAsks == 4, "the endpoint once, the stream three times");
    CHECK(StreamPipe.Xfers[0].State == HCD_XFER_FREE, "the stream's record free");
}

static VOID TestGone(VOID)
{
    Case = "a device the drain keeps";
    Reset();
    Core.CommonBufferPinned = 1;
    Core.Staging = 0;
    Device.Refs = 3;
    CHECK(XhciXferDeviceGone(&Core, &Device) == 0, "kept");
    CHECK(Ticks == 0 && Passes == 0, "nothing waited");
    CHECK(Holds == 1 && Fails2 == 1 && Flushes == 0, "held, its configuration work failed");
    CHECK(Device.Gone == 1, "marked gone");

    Case = "a device drained and waited out";
    Reset();
    Device.Refs = 2;
    RefsDev = &Device;
    RefsDropEach = 1;
    CHECK(XhciXferDeviceGone(&Core, &Device) == 1, "gone");
    CHECK(Device.Gone == 1 && Flushes == 1 && DoorFlushes == 1, "marked, its work flushed");
    CHECK(FlushReason == RDCU_XHCI_CFG_REMOVE, "ordinary queue disposal");
    CHECK(Drains == 1, "its default pipe drained");
    CHECK(Ticks == 2 && Device.Refs == 0, "two waits, the references back");
    CHECK(Passes >= 2, "a pass after each wait");

    Case = "a departing device behind unreadable containment";
    Reset();
    Core.Hc.Tol.Unreadable = 1;
    CHECK(XhciXferDeviceGone(&Core, &Device) == 1, "gone");
    CHECK(Flushes == 1 && FlushReason == RDCU_XHCI_CFG_UNREADABLE,
          "configuration queue sees containment");

    Case = "a cancel routine still running at the last reference";
    Reset();
    CancelsFor = 3;
    CHECK(XhciXferDeviceGone(&Core, &Device) == 1, "gone");
    CHECK(Ticks == 3, "waited out");
}

int main(void)
{
    TestMark();
    TestWait();
    TestGone();
    CHECK(Stray == 0, "nothing else reached");
    if (Fails != 0) {
        printf("test_xhci_gone: %d failures\n", Fails);
        return 1;
    }
    printf("test_xhci_gone: 0 failures\n");
    return 0;
}
