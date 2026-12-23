/*
 * test_xhci_ringagain.c - host test of the doorbell the xHCI core rings
 * again after a completion when another TD is already queued on the ring
 * (src/xhci/xhci_xferio.c, HcdIoRingAgainLocked; design record 0070,
 * section 5), on test_xhci_done.c's fakes, the doorbell, its value and the
 * stream trace recorded: rung once, under the lock, with the endpoint's DCI
 * and the stream's ID, for a bulk or interrupt pipe or a stream of one whose
 * completion owes no recovery and whose ring still holds a TD; withheld for
 * each gate alone - no completion, a fatal, halting or refused completion, an
 * empty ring, a control or isochronous pipe, the pipe or its endpoint paused,
 * closed, halted, faulted, owing a drain or a cancel or holding a truncated
 * successor, another stream of the endpoint halted, faulted or owing a drain,
 * the device gone or frozen, the controller failed, recorded removed by the
 * host (its RemovedLatch), shutting down, not initialized or not running.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif
#if defined(XHCI_XFERIO_C_PATH)
#include XHCI_XFERIO_C_PATH
#else
#include "../../src/xhci/xhci_xferio.c"
#endif

static int Fails;
static int Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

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
VOID hcdWaitingFlush(PHCD_PIPE pipe, PLIST_ENTRY out) { (VOID)pipe; (VOID)out; Stray++; }
VOID hcdWaitingRefuse(PLIST_ENTRY list, PHCD_USB_DEVICE dev, LONG usbd, ULONG contained)
{
    (VOID)list; (VOID)dev; (VOID)usbd; (VOID)contained; Stray++;
}
VOID HcdIoDeferred(struct _HCD_CONTROLLER *hc)
{
    (VOID)hc;
    if (Locked) {
        LockPairs = 0xFFFF;
    }
    Deferred++;
}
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
VOID HcdDoorFlushDevice(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev) { (VOID)hc; (VOID)dev; Stray++; }
/* The device's holds on kept memory (record 0039, xhci_ctl.c), reached by
 * the drain only. */
ULONG XhciCtlHoldDevice(PXHCI_CORE hc, PHCD_USB_DEVICE dev) { (VOID)hc; (VOID)dev; Stray++; return 0; }
VOID HcdHubXferRetired(PXHCI_CORE hc, PHCD_USB_DEVICE dev) { (VOID)hc; (VOID)dev; Stray++; }
VOID HcdIoWaitTick(struct _HCD_CONTROLLER *hc) { (VOID)hc; Stray++; }
ULONG HcdIoCancelsRunning(struct _HCD_CONTROLLER *hc) { (VOID)hc; Stray++; return 0; }
ULONG HcdPipeWaiting(PHCD_PIPE pipe) { (VOID)pipe; Stray++; return 0; }
ULONG HcdQuirkLinkNoOp(PXHCI_CORE hc, PHCD_USB_DEVICE dev) { (VOID)hc; (VOID)dev; Stray++; return 0; }
VOID HcdQuirkLinkPadded(PXHCI_EXTENSION ext, ULONG padded) { (VOID)ext; (VOID)padded; Stray++; }
ULONG HcdStageIsoFill(PXHCI_CORE hc, PHCD_XFER x) { (VOID)hc; (VOID)x; Stray++; return 0; }
ULONG HcdStageMulti(PHCD_XFER x)
{
    (VOID)x;
    return MultiSays;
}
VOID HcdStagePublishedLocked(PXHCI_CORE hc, PHCD_XFER x) { (VOID)hc; (VOID)x; Stray++; }
void RdcuSvcWakeWork(RDCU_HOST *host) { (VOID)host; Stray++; }
static ULONG Traces;
static ULONG TraceStream;
static ULONG TraceSite;
VOID HcdTraceLocked(PXHCI_CORE hc, ULONG kind, ULONG slot, ULONG dci,
                    ULONG stream, ULONG a, ULONG b)
{
    (VOID)hc; (VOID)slot; (VOID)dci; (VOID)a;
    if (kind == XHCI_TRACE_K_DOORBELL) {
        Traces++;
        TraceStream = stream;
        TraceSite = b;
    } else {
        Stray++;
    }
}
VOID HcdTscStamp(PXHCI_XSTAT_STAMP s)
{
    (VOID)s;
    Stamps++;
}
/* The stream doorbell's value as xhci_stream.c forms it: the DB Target in
 * 7:0, the stream in 31:16 (xHCI 1.2, 5.6). */
ULONG XhciStreamDoorbell(ULONG dci, ULONG streamId) { return dci | (streamId << 16); }
ULONG XhciTdSizeFormOf(ULONG hciVersion) { (VOID)hciVersion; return 0; }
ULONG XhciTolSavePublish(ULONG initialized) { (VOID)initialized; Stray++; return 0; }
static ULONG Rings;
static ULONG RingSlot;
static ULONG RingValue;
static ULONG RingUnlocked;
VOID XhciWriteDoorbell(PXHCI_EXTENSION ext, ULONG slot, ULONG value)
{
    (VOID)ext;
    if (!Locked) {
        RingUnlocked++;
    }
    Rings++;
    RingSlot = slot;
    RingValue = value;
}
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
ULONG XhciXstatInterval(PXHCI_XSTAT_TIME t, PULONG discarded, PULONG crossed,
                        const XHCI_XSTAT_STAMP *from, const XHCI_XSTAT_STAMP *to)
{
    (VOID)t; (VOID)discarded; (VOID)crossed; (VOID)from; (VOID)to;
    Stray++;
    return 0;
}


/* ---- The completion pass's calls, recorded ----------------------- */

#define EV_ENDING   1
#define EV_RELEASE  2
#define EV_DONE     3
#define EV_RELEASED 4
#define EV_SUBMIT   5
#define EV_MAPQ     7
#define EV_UNMAP    8
#define EV_STAGE    9

static int Events[64];
static int EventLocked[64];
static int EventCount;
static ULONG StageSays;
static ULONG HandSays;
static LONG EndingStatus;
static PHCD_USB_DEVICE EndingDev;
static ULONG EndingStatusSeen;
static RDCU_SIZE EndingActual;
static PHCD_XFER ReleasedNext;
static PHCD_USB_DEVICE ReleasedDev;
static RDCU_XFER Seen;
static ULONG SeenCount;
static RDCU_XFER Handed;

static VOID Ev(int e)
{
    if (EventCount < 64) {
        Events[EventCount] = e;
        EventLocked[EventCount] = (int)Locked;
    }
    EventCount++;
}

/* The order of the events from `from`, as a number: each event a digit. */
static ULONG Order(int from)
{
    ULONG n;
    int i;

    n = 0;
    for (i = from; i < EventCount && i < 64; i++) {
        n = n * 10 + (ULONG)Events[i];
    }
    return n;
}

static int AnyLocked(int e)
{
    int i;

    for (i = 0; i < EventCount && i < 64; i++) {
        if (Events[i] == e && EventLocked[i]) {
            return 1;
        }
    }
    return 0;
}

VOID HcdDmaUnmap(struct _HCD_CONTROLLER *hc, PHCD_XFER x) { (VOID)hc; (VOID)x; Ev(EV_UNMAP); }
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
VOID HcdDmaMapQueue(struct _HCD_CONTROLLER *hc, PHCD_XFER x) { (VOID)hc; (VOID)x; Ev(EV_MAPQ); }
VOID HcdStageSubmit(PXHCI_CORE hc, PHCD_XFER x) { (VOID)hc; (VOID)x; Ev(EV_SUBMIT); }
ULONG HcdStageComplete(PXHCI_CORE hc, PHCD_XFER x, PULONG budget)
{
    (VOID)hc; (VOID)x; (VOID)budget;
    Ev(EV_STAGE);
    return StageSays;
}
/* The host's ending step: what it reads of the transfer at that point. */
VOID HcdIoXferEnding(struct _HCD_CONTROLLER *hc, PHCD_XFER x, PHCD_USB_DEVICE dev, LONG status)
{
    (VOID)hc;
    EndingStatus = status;
    EndingDev = dev;
    EndingStatusSeen = (ULONG)x->Client->Status;
    EndingActual = x->Client->Actual;
    Ev(EV_ENDING);
}
/* The host's release: when HandSays, the record handed to the next
 * request, which the host writes into the record's transfer as a claim
 * does; else freed. */
ULONG HcdIoRecordReleaseLocked(PHCD_PIPE pipe, PHCD_XFER x)
{
    (VOID)pipe;
    Ev(EV_RELEASE);
    if (HandSays) {
        x->Client->Context = (void *)&Handed;
        x->Client->Status = RDCU_E_IO;
        x->Client->Actual = 0x77;
        x->State = HCD_XFER_MAPPING;
        return 1;
    }
    x->State = HCD_XFER_FREE;
    return 0;
}
VOID HcdIoReleased(struct _HCD_CONTROLLER *hc, PHCD_USB_DEVICE dev, PHCD_XFER next)
{
    (VOID)hc;
    ReleasedDev = dev;
    ReleasedNext = next;
    Ev(EV_RELEASED);
}
static VOID Done(RDCU_XFER *t)
{
    Seen = *t;
    SeenCount++;
    Ev(EV_DONE);
}
ULONG XhciCtlKeptLocked(PHCD_XFER x)
{
    if (!Locked) {
        LockPairs = 0xFFFF;
    }
    return x->Kept ? 1UL : 0UL;
}
LONG XhciXpipeRecStatus(const XHCI_XPIPE_REC *r, ULONG shortOk, LONG shortStatus, LONG cancelStatus)
{
    (VOID)r; (VOID)shortOk; (VOID)shortStatus; (VOID)cancelStatus; Stray++; return 0;
}
ULONG XhciXpipeRecStop(PXHCI_XPIPE_REC r, ULONG kind, LONG status) { (VOID)r; (VOID)kind; (VOID)status; Stray++; return 0; }
ULONG XhciXstatDiff(PULONG discarded, PULONG crossed, const XHCI_XSTAT_STAMP *from,
                    const XHCI_XSTAT_STAMP *to, PULONG counts)
{
    (VOID)discarded; (VOID)crossed; (VOID)from; (VOID)to; (VOID)counts; return 0;
}
VOID XhciXstatAddTime(PXHCI_XSTAT_TIME t, ULONG counts) { (VOID)t; (VOID)counts; Stray++; }
VOID XhciXstatUrb(PXHCI_XSTAT s, ULONG length, ULONG chunks) { (VOID)s; (VOID)length; (VOID)chunks; }
VOID XhciXstatClear(PXHCI_XSTAT_STAMP s) { (VOID)s; }
ULONG XhciXstatStamped(const XHCI_XSTAT_STAMP *s) { (VOID)s; return 0; }

/* ---- The cases ----------------------------------------------------- */

static HCD_STREAMS Streams;
static HCD_PIPE Endpoint;
static HCD_PIPE StreamPipe[4];
static XHCI_TRANSFER_QUEUE StreamQueue[4];
static XHCI_XFER_EVENT_RESULT Result;

#define RA_SLOT 5UL
#define RA_DCI  4UL

/* A bulk pipe whose completion ended one TD with another still on its ring,
 * on a running controller. */
static VOID Fresh(VOID)
{
    memset(&Core, 0, sizeof(Core));
    memset(&Pipe, 0, sizeof(Pipe));
    memset(&Device, 0, sizeof(Device));
    memset(&Queue, 0, sizeof(Queue));
    memset(&Result, 0, sizeof(Result));
    memset(&Streams, 0, sizeof(Streams));
    memset(&Endpoint, 0, sizeof(Endpoint));
    memset(StreamPipe, 0, sizeof(StreamPipe));
    memset(StreamQueue, 0, sizeof(StreamQueue));
    Core.Hc.Flags = XHCI_EXT_FLAG_INITIALIZED | XHCI_EXT_FLAG_RUNNING;
    Device.SlotId = RA_SLOT;
    Pipe.Device = &Device;
    Pipe.Dci = RA_DCI;
    Pipe.TransferType = XHCI_PIPE_XFER_BULK;
    Pipe.Queue = &Queue;
    Queue.Count = 1;
    Result.Action = XHCI_XFER_ACTION_COMPLETE;
    Result.CompletedCount = 1;
    Rings = 0;
    RingSlot = 0;
    RingValue = 0;
    RingUnlocked = 0;
    Traces = 0;
    TraceStream = 0;
    TraceSite = 0;
    Stray = 0;
    Locked = 1;
}

/* Stream 2 of an endpoint with three streams open, its own ring holding a
 * TD. */
static PHCD_PIPE FreshStream(VOID)
{
    ULONG i;

    Fresh();
    Endpoint.Device = &Device;
    Endpoint.Dci = RA_DCI;
    Endpoint.TransferType = XHCI_PIPE_XFER_BULK;
    Endpoint.Streams = &Streams;
    Streams.Count = 3;
    for (i = 1; i <= 3; i++) {
        StreamPipe[i].Device = &Device;
        StreamPipe[i].Dci = RA_DCI;
        StreamPipe[i].TransferType = XHCI_PIPE_XFER_BULK;
        StreamPipe[i].StreamId = i;
        StreamPipe[i].Parent = &Endpoint;
        StreamPipe[i].Queue = &StreamQueue[i];
        Streams.Pipe[i] = &StreamPipe[i];
    }
    StreamQueue[2].Count = 1;
    return &StreamPipe[2];
}

static VOID Withheld(PHCD_PIPE pipe, const char *what)
{
    Case = what;
    CHECK(HcdIoRingAgainLocked(&Core, pipe, &Result) == 0, "answered 0");
    CHECK(Rings == 0, "no doorbell");
    CHECK(Traces == 0, "nothing traced");
}

static VOID TestRings(VOID)
{
    PHCD_PIPE s;

    Fresh();
    Case = "bulk, a TD queued behind";
    CHECK(HcdIoRingAgainLocked(&Core, &Pipe, &Result) == 1, "answered 1");
    CHECK(Rings == 1, "one doorbell");
    CHECK(RingSlot == RA_SLOT, "the device's slot");
    CHECK(RingValue == RA_DCI, "the endpoint's DCI, stream 0");
    CHECK(RingUnlocked == 0, "under the lock");
    CHECK(Traces == 0, "no stream trace for a plain ring");
    CHECK(Stray == 0, "nothing else reached");

    Fresh();
    Pipe.TransferType = XHCI_PIPE_XFER_INTERRUPT;
    Case = "interrupt, a TD queued behind";
    CHECK(HcdIoRingAgainLocked(&Core, &Pipe, &Result) == 1, "answered 1");
    CHECK(Rings == 1, "one doorbell");

    Fresh();
    Queue.Count = 3;
    Result.CompletedCount = 2;
    Case = "two completed, three still queued";
    CHECK(HcdIoRingAgainLocked(&Core, &Pipe, &Result) == 1, "answered 1");
    CHECK(Rings == 1, "one doorbell for the pass, not one per TD");

    s = FreshStream();
    Case = "a stream, a TD queued behind on its ring";
    CHECK(HcdIoRingAgainLocked(&Core, s, &Result) == 1, "answered 1");
    CHECK(Rings == 1, "one doorbell");
    CHECK(RingSlot == RA_SLOT, "the device's slot");
    CHECK(RingValue == (RA_DCI | (2UL << 16)), "the endpoint's DCI and stream 2");
    CHECK(Traces == 1, "the stream trace taken");
    CHECK(TraceStream == 2, "for stream 2");
    CHECK(TraceSite == 4, "at the re-ring's site");
    CHECK(Stray == 0, "nothing else reached");
}

static VOID TestResultGates(VOID)
{
    Fresh();
    Result.Action = XHCI_XFER_ACTION_NONE;
    Withheld(&Pipe, "nothing completed");
    Fresh();
    Result.Fatal = 1;
    Withheld(&Pipe, "a fatal completion");
    Fresh();
    Result.NeedsRecovery = 1;
    Withheld(&Pipe, "a completion that halted the endpoint");
    Fresh();
    Result.NeedsRecovery = 1;
    Result.RefusedRetire = 1;
    Withheld(&Pipe, "a refused retire");
    Fresh();
    Result.RefusedRetire = 1;
    Withheld(&Pipe, "a refused retire alone");
    Fresh();
    Queue.Count = 0;
    Withheld(&Pipe, "nothing left on the ring");
    Fresh();
    Pipe.Queue = NULL;
    Withheld(&Pipe, "no queue");
    Fresh();
    Pipe.TransferType = XHCI_PIPE_XFER_CONTROL;
    Withheld(&Pipe, "a control pipe");
    Fresh();
    Pipe.TransferType = XHCI_PIPE_XFER_ISOCH;
    Withheld(&Pipe, "an isochronous pipe");
}

static VOID TestPipeGates(VOID)
{
    Fresh();
    Pipe.Paused = 1;
    Withheld(&Pipe, "paused");
    Fresh();
    Pipe.Closed = 1;
    Withheld(&Pipe, "closed");
    Fresh();
    Pipe.Halted = 1;
    Withheld(&Pipe, "halted");
    Fresh();
    Pipe.StreamFault = 1;
    Withheld(&Pipe, "faulted");
    Fresh();
    Pipe.DrainPending = 1;
    Withheld(&Pipe, "a drain owed");
    Fresh();
    Pipe.CancelPending = 1;
    Withheld(&Pipe, "a cancel owed");
    Fresh();
    Pipe.TruncHeld = 1;
    Withheld(&Pipe, "a truncated successor held");
    Fresh();
    Queue.RetryWanted = 1;
    Withheld(&Pipe, "a diverted error's retry to be decided");
}

static VOID TestStreamGates(VOID)
{
    PHCD_PIPE s;

    s = FreshStream();
    Endpoint.Paused = 1;
    Withheld(s, "the endpoint paused");
    s = FreshStream();
    Endpoint.Closed = 1;
    Withheld(s, "the endpoint closed");
    s = FreshStream();
    Endpoint.Halted = 1;
    Withheld(s, "the endpoint halted");
    s = FreshStream();
    Endpoint.DrainPending = 1;
    Withheld(s, "the endpoint owing a drain");
    s = FreshStream();
    Endpoint.CancelPending = 1;
    Withheld(s, "the endpoint owing a cancel");
    s = FreshStream();
    Endpoint.TruncHeld = 1;
    Withheld(s, "the endpoint holding a truncated successor");
    s = FreshStream();
    s->Paused = 1;
    Withheld(s, "the stream paused");
    s = FreshStream();
    StreamPipe[1].Halted = 1;
    Withheld(s, "stream 1 halted");
    s = FreshStream();
    StreamPipe[3].StreamFault = 1;
    Withheld(s, "stream 3 faulted");
    s = FreshStream();
    StreamPipe[3].DrainPending = 1;
    Withheld(s, "stream 3 owing a drain");
    s = FreshStream();
    StreamQueue[1].RetryWanted = 1;
    Withheld(s, "stream 1 with a retry to be decided");
    s = FreshStream();
    StreamPipe[1].CancelPending = 1;
    Case = "another stream owing a cancel";
    CHECK(HcdIoRingAgainLocked(&Core, s, &Result) == 1,
          "a cancel of another stream withholds nothing here (that stream's own)");
}

static VOID TestDeviceAndController(VOID)
{
    PHCD_PIPE s;

    Fresh();
    Device.Gone = 1;
    Withheld(&Pipe, "the device gone");
    Fresh();
    Device.FailedAlone = 1;
    Withheld(&Pipe, "the device frozen");
    Fresh();
    Core.ShutLatched = 1;
    Withheld(&Pipe, "shutting down");
    Fresh();
    Core.Hc.ControllerFailed = 1;
    Withheld(&Pipe, "the controller failed");
    Fresh();
    Core.Hc.RemovedLatch = 1;
    Withheld(&Pipe, "the controller recorded removed");
    s = FreshStream();
    Core.Hc.RemovedLatch = 1;
    Withheld(s, "a stream, the controller recorded removed");
    Fresh();
    Core.Hc.Flags = XHCI_EXT_FLAG_RUNNING;
    Withheld(&Pipe, "not initialized");
    Fresh();
    Core.Hc.Flags = XHCI_EXT_FLAG_INITIALIZED;
    Withheld(&Pipe, "not running");
}

int main(void)
{
    TestRings();
    TestResultGates();
    TestPipeGates();
    TestStreamGates();
    TestDeviceAndController();
    printf("test_xhci_ringagain: %d checks, %d failures\n", Checks, Fails);
    return Fails != 0 ? 1 : 0;
}
