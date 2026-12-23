/*
 * test_xhci_xfermark.c - host test of the xHCI core's cancel marks
 * (src/xhci/xhci_xferio.c, hcdCancelAllOne through
 * HcdIoPipeCancelAll, and HcdIoPipeMarkAll; design record 0047, slice 1):
 * which records of a pipe a cancel marks, on a fake host.
 *
 * A record is marked when it is claimed and serves a client's request,
 * which the transfer the record carries answers (Client, the contract's
 * RDCU_XFER, set by the host exactly while the record holds a request).
 * The cases:
 *
 * - a pipe of four records: one free, two claimed with a request, one
 *   claimed with none (a record the thread uses for its own transfer):
 *   the two with a request marked, with the cancel's status, the others
 *   left; the count returned;
 * - a free record whose Client was left set is not marked (the claim is
 *   tested first);
 * - a stream of the pipe: its record with a request marked too (the mark
 *   of every stream, HcdIoPipeMarkAll and HcdIoPipeCancelAll);
 * - staging on: each marked record not yet promoted is handed to staging's
 *   cancel, and only those;
 * - the pipe's waiting requests taken under the controller lock and
 *   refused after it is let go, once a pipe, with the cancel's status;
 *   the completion pass asked once a pipe.
 *
 * xhci_xferio.c is built in this unit; the calls it makes to the rest of
 * the core and to the host are stubs, those a cancel does not reach
 * counting a stray call.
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

/* ---- The fake host ------------------------------------------------- */

static XHCI_CORE Core;
static HCD_PIPE Pipe;
static HCD_PIPE StreamPipe;
static HCD_STREAMS Streams;
static HCD_USB_DEVICE Device;
static RDCU_XFER Requests[8];   /* the transfers the records carry */

static ULONG LockHeld;
static ULONG LockTaken;
static ULONG LockUnbalanced;
static ULONG Flushes;
static ULONG FlushesUnlocked;
static ULONG Refusals;
static ULONG RefusalsLocked;
static LONG RefusedWith;
static ULONG Deferred;
static ULONG StageCancels;
static ULONG StageCancelOfUnmarked;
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

VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql)
{
    (VOID)ext;
    if (LockHeld) {
        LockUnbalanced++;
    }
    LockHeld = 1;
    LockTaken++;
    *oldIrql = 0;
}

VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql)
{
    (VOID)ext;
    (VOID)oldIrql;
    if (!LockHeld) {
        LockUnbalanced++;
    }
    LockHeld = 0;
}

VOID hcdWaitingFlush(PHCD_PIPE pipe, PLIST_ENTRY out)
{
    (VOID)pipe;
    (VOID)out;
    Flushes++;
    if (!LockHeld) {
        FlushesUnlocked++;
    }
}

VOID hcdWaitingRefuse(PLIST_ENTRY list, PHCD_USB_DEVICE dev, LONG usbd,
                      ULONG contained)
{
    (VOID)list;
    (VOID)dev;
    (VOID)contained;
    Refusals++;
    RefusedWith = usbd;
    if (LockHeld) {
        RefusalsLocked++;
    }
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
VOID HcdIoDeferred(struct _HCD_CONTROLLER *hc)
{
    (VOID)hc;
    Deferred++;
}

VOID HcdStageCancelLocked(PXHCI_CORE hc, PHCD_XFER x, LONG usbd)
{
    (VOID)hc;
    (VOID)usbd;
    StageCancels++;
    if (!x->CancelRequested) {
        StageCancelOfUnmarked++;
    }
}

/* What a cancel does not reach. */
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
VOID HcdTscStamp(PXHCI_XSTAT_STAMP s) { (VOID)s; Stray++; }
ULONG XhciStreamDoorbell(ULONG dci, ULONG streamId) { (VOID)dci; (VOID)streamId; Stray++; return 0; }
ULONG XhciTdSizeFormOf(ULONG hciVersion) { (VOID)hciVersion; Stray++; return 0; }
ULONG XhciTolSavePublish(ULONG initialized) { (VOID)initialized; Stray++; return 0; }
VOID XhciWriteDoorbell(PXHCI_EXTENSION ext, ULONG slot, ULONG value) { (VOID)ext; (VOID)slot; (VOID)value; Stray++; }
PXHCI_TRANSFER XhciXferQueueDrain(PXHCI_TRANSFER_QUEUE queue, LONG usbdStatus,
                                  ULONG *count)
{
    (VOID)queue; (VOID)usbdStatus; (VOID)count;
    Stray++;
    return NULL;
}
ULONG XhciXferSubmitControlEx(PXHCI_TRANSFER_QUEUE queue, PXHCI_RING ring,
                              const XHCI_CONTROL_REQUEST *request,
                              PXHCI_TRANSFER transfer,
                              PVOID transferParameters, XHCI_TRB *scratch,
                              ULONG scratchCount, ULONG linkNoOp,
                              PULONG padded)
{
    (VOID)queue; (VOID)ring; (VOID)request; (VOID)transfer;
    (VOID)transferParameters; (VOID)scratch; (VOID)scratchCount;
    (VOID)linkNoOp; (VOID)padded;
    Stray++;
    return 0;
}
ULONG XhciXferSubmitNormal(PXHCI_TRANSFER_QUEUE queue, PXHCI_RING ring,
                           const XHCI_NORMAL_REQUEST *request,
                           ULONG transferFlagsIn, PXHCI_TRANSFER transfer,
                           PVOID transferParameters, XHCI_TRB *scratch,
                           ULONG scratchCount)
{
    (VOID)queue; (VOID)ring; (VOID)request; (VOID)transferFlagsIn;
    (VOID)transfer; (VOID)transferParameters; (VOID)scratch;
    (VOID)scratchCount;
    Stray++;
    return 0;
}
ULONG XhciXpipeBuild(const USBPORT_SCATTER_GATHER_ELEMENT *el, ULONG count,
                     const XHCI_XPIPE_TD *td,
                     PUSBPORT_SCATTER_GATHER_LIST out, ULONG outRoom)
{
    (VOID)el; (VOID)count; (VOID)td; (VOID)out; (VOID)outRoom;
    Stray++;
    return 0;
}
ULONG XhciXpipePlan(const USBPORT_SCATTER_GATHER_ELEMENT *el, ULONG count,
                    ULONG length, ULONG planned, ULONG mps,
                    ULONG maxElements, PXHCI_XPIPE_CURSOR cur,
                    PXHCI_XPIPE_TD td)
{
    (VOID)el; (VOID)count; (VOID)length; (VOID)planned; (VOID)mps;
    (VOID)maxElements; (VOID)cur; (VOID)td;
    Stray++;
    return 0;
}
ULONG XhciXpipeRecPublish(PXHCI_XPIPE_REC r, ULONG bytes) { (VOID)r; (VOID)bytes; Stray++; return 0; }
ULONG XhciXpipeRecRetire(PXHCI_XPIPE_REC r, ULONG slot, ULONG moved,
                         LONG status, ULONG removed)
{
    (VOID)r; (VOID)slot; (VOID)moved; (VOID)status; (VOID)removed;
    Stray++;
    return 0;
}
ULONG XhciXpipeRecStop(PXHCI_XPIPE_REC r, ULONG kind, LONG status) { (VOID)r; (VOID)kind; (VOID)status; Stray++; return 0; }
VOID XhciXstatClear(PXHCI_XSTAT_STAMP s) { (VOID)s; Stray++; }
ULONG XhciXstatInterval(PXHCI_XSTAT_TIME t, PULONG discarded, PULONG crossed,
                        const XHCI_XSTAT_STAMP *from,
                        const XHCI_XSTAT_STAMP *to)
{
    (VOID)t; (VOID)discarded; (VOID)crossed; (VOID)from; (VOID)to;
    Stray++;
    return 0;
}
ULONG XhciXstatStamped(const XHCI_XSTAT_STAMP *s) { (VOID)s; Stray++; return 0; }

/* The isochronous path, the core's since design record 0047, slice 2,
 * which a cancel does not reach either. */
RDCU_U32 RdcuSvcAtomicAdd(volatile RDCU_U32 *p, RDCU_I32 delta) { (VOID)p; (VOID)delta; Stray++; return 0; }
ULONG XhciFrameIdNow(PXHCI_EXTENSION ext, ULONG *frameId) { (VOID)ext; *frameId = 0; Stray++; return 0; }
VOID XhciFrameSample(PXHCI_EXTENSION ext) { (VOID)ext; Stray++; }
ULONG XhciFrameNumber(PXHCI_EXTENSION ext) { (VOID)ext; Stray++; return 0; }
ULONG XhciIsoTimingPublish(PXHCI_ISO_TIMING t, const XHCI_XSTAT_STAMP *claim,
                           const XHCI_XSTAT_STAMP *now, ULONG waited,
                           ULONG before, ULONG after)
{
    (VOID)t; (VOID)claim; (VOID)now; (VOID)waited; (VOID)before; (VOID)after;
    Stray++;
    return 0;
}
VOID XhciLogNoteLocked(PXHCI_EXTENSION ext, const char *label, ULONG value) { (VOID)ext; (VOID)label; (VOID)value; Stray++; }
ULONG XhciRingCapacity(const XHCI_RING *ring) { (VOID)ring; Stray++; return 0; }
ULONG XhciRingFree(const XHCI_RING *ring) { (VOID)ring; Stray++; return 0; }
ULONG XhciXferIsoBei(ULONG i, ULONG packets, ULONG interval) { (VOID)i; (VOID)packets; (VOID)interval; Stray++; return 0; }
PUSBPORT_ISO_TRANSFER XhciXferIsoBlockAt(PVOID base, ULONG index, ULONG stride) { (VOID)base; (VOID)index; (VOID)stride; Stray++; return NULL; }
VOID XhciXferIsoFinalise(PXHCI_TRANSFER transfer) { (VOID)transfer; Stray++; }
ULONG XhciXferIsoFlowNext(ULONG fresh, ULONG event, ULONG queued) { (VOID)fresh; (VOID)event; (VOID)queued; Stray++; return 0; }
VOID XhciXferIsoFramePolicy(PXHCI_ISO_REQUEST request, ULONG asap, ULONG cfc,
                            ULONG sampled, ULONG fresh, ULONG hciVersion)
{
    (VOID)request; (VOID)asap; (VOID)cfc; (VOID)sampled; (VOID)fresh; (VOID)hciVersion;
    Stray++;
}
ULONG XhciXferIsoSiaNote(ULONG slotId, ULONG dci, ULONG plan, ULONG startFrame, ULONG now)
{
    (VOID)slotId; (VOID)dci; (VOID)plan; (VOID)startFrame; (VOID)now;
    Stray++;
    return 0;
}
ULONG XhciXferIsoStartPlan(const XHCI_ISO_REQUEST *request, ULONG asap, ULONG cfc,
                           ULONG sampled, ULONG fresh, ULONG hciVersion)
{
    (VOID)request; (VOID)asap; (VOID)cfc; (VOID)sampled; (VOID)fresh; (VOID)hciVersion;
    Stray++;
    return 0;
}
ULONG XhciXferSubmitIso(PXHCI_TRANSFER_QUEUE queue, PXHCI_RING ring,
                        const XHCI_ISO_REQUEST *request, ULONG transferFlagsIn,
                        PXHCI_TRANSFER transfer, PVOID transferParameters,
                        XHCI_TRB *scratch, ULONG scratchCount,
                        PXHCI_ISO_LAYOUT layout)
{
    (VOID)queue; (VOID)ring; (VOID)request; (VOID)transferFlagsIn; (VOID)transfer;
    (VOID)transferParameters; (VOID)scratch; (VOID)scratchCount; (VOID)layout;
    Stray++;
    return 0;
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
ULONG hcdSysUnitsNow(VOID) { Stray++; return 0; }

/* ---- The cases ----------------------------------------------------- */

/* A record as the host leaves it: free with no transfer, or claimed with
 * the request's transfer, or claimed for the thread's own use with none. */
static VOID SetRecord(PHCD_PIPE pipe, ULONG i, ULONG state, RDCU_XFER *client)
{
    PHCD_XFER x;

    x = &pipe->Xfers[i];
    memset(x, 0, sizeof(*x));
    x->Pipe = pipe;
    x->State = state;
    x->Client = client;
}

static VOID Reset(ULONG staging)
{
    memset(&Core, 0, sizeof(Core));
    memset(&Pipe, 0, sizeof(Pipe));
    memset(&StreamPipe, 0, sizeof(StreamPipe));
    memset(&Streams, 0, sizeof(Streams));
    memset(&Device, 0, sizeof(Device));
    InitializeListHead(&Core.DoneList);
    Core.Staging = staging;
    Pipe.Device = &Device;
    Pipe.XferCount = 4;
    InitializeListHead(&Pipe.Held);
    StreamPipe.Device = &Device;
    StreamPipe.XferCount = 2;
    InitializeListHead(&StreamPipe.Held);
    SetRecord(&Pipe, 0, HCD_XFER_FREE, NULL);
    SetRecord(&Pipe, 1, HCD_XFER_ON_RING, &Requests[1]);
    SetRecord(&Pipe, 2, HCD_XFER_ON_RING, NULL);
    SetRecord(&Pipe, 3, HCD_XFER_MAPPING, &Requests[3]);
    SetRecord(&StreamPipe, 0, HCD_XFER_FREE, NULL);
    SetRecord(&StreamPipe, 1, HCD_XFER_ON_RING, &Requests[5]);
    LockHeld = 0;
    LockTaken = 0;
    LockUnbalanced = 0;
    Flushes = 0;
    FlushesUnlocked = 0;
    Refusals = 0;
    RefusalsLocked = 0;
    RefusedWith = 0;
    Deferred = 0;
    StageCancels = 0;
    StageCancelOfUnmarked = 0;
    Stray = 0;
}

static VOID WithStream(VOID)
{
    Streams.Count = 1;
    Streams.Pipe[1] = &StreamPipe;
    Pipe.Streams = &Streams;
}

static VOID CheckPipe(const char *what)
{
    (VOID)what;
    CHECK(Pipe.Xfers[0].CancelRequested == 0, "the free record is left");
    CHECK(Pipe.Xfers[1].CancelRequested == 1, "a record with a request is marked");
    CHECK(Pipe.Xfers[1].CancelStatus == XHCI_USBD_STATUS_CANCELED, "with the cancel's status");
    CHECK(Pipe.Xfers[2].CancelRequested == 0, "a record with no request is left");
    CHECK(Pipe.Xfers[2].CancelStatus == 0, "its status untouched");
    CHECK(Pipe.Xfers[3].CancelRequested == 1, "a record with a request in the map pump is marked");
    CHECK(Pipe.Xfers[3].CancelStatus == XHCI_USBD_STATUS_CANCELED, "with the cancel's status");
}

static VOID CheckEdges(ULONG pipes)
{
    CHECK(LockUnbalanced == 0, "the controller lock taken and let go in pairs");
    CHECK(LockHeld == 0, "the controller lock let go at the end");
    CHECK(Flushes == pipes, "the waiting requests taken once a pipe");
    CHECK(FlushesUnlocked == 0, "taken under the controller lock");
    CHECK(RefusalsLocked == 0, "refused with the controller lock let go");
    CHECK(RefusedWith == XHCI_USBD_STATUS_CANCELED, "refused with the cancel's status");
    CHECK(Stray == 0, "nothing else of the core or the host reached");
}

static VOID TestMarkAll(VOID)
{
    ULONG marked;

    Case = "mark all, one pipe";
    Reset(0);
    marked = HcdIoPipeMarkAll(&Core, &Pipe, XHCI_USBD_STATUS_CANCELED);
    CHECK(marked == 2, "two records marked");
    CheckPipe(Case);
    CHECK(Refusals == 1, "the waiting refused once");
    CHECK(Deferred == 1, "the completion pass asked once");
    CheckEdges(1);
}

static VOID TestCancelAll(VOID)
{
    ULONG marked;

    Case = "cancel all, one pipe";
    Reset(0);
    marked = HcdIoPipeCancelAll(&Core, &Pipe, XHCI_USBD_STATUS_CANCELED);
    CHECK(marked == 2, "two records marked");
    CheckPipe(Case);
    CHECK(Refusals == 1, "the waiting refused once");
    CHECK(Deferred == 1, "the completion pass asked once");
    CHECK(IsListEmpty(&Core.DoneList), "nothing held, nothing sent to the done list");
    CheckEdges(1);
}

static VOID TestStaleFree(VOID)
{
    ULONG marked;

    Case = "a free record with a transfer left";
    Reset(0);
    Pipe.Xfers[0].Client = &Requests[0];
    marked = HcdIoPipeMarkAll(&Core, &Pipe, XHCI_USBD_STATUS_CANCELED);
    CHECK(marked == 2, "two records marked");
    CheckPipe(Case);
    CheckEdges(1);

    Reset(0);
    Pipe.Xfers[0].Client = &Requests[0];
    marked = HcdIoPipeCancelAll(&Core, &Pipe, XHCI_USBD_STATUS_CANCELED);
    CHECK(marked == 2, "two records marked by cancel all");
    CheckPipe(Case);
    CheckEdges(1);
}

static VOID TestStreams(VOID)
{
    ULONG marked;

    Case = "mark all, a pipe and its stream";
    Reset(0);
    WithStream();
    marked = HcdIoPipeMarkAll(&Core, &Pipe, XHCI_USBD_STATUS_CANCELED);
    CHECK(marked == 3, "three records marked");
    CheckPipe(Case);
    CHECK(StreamPipe.Xfers[0].CancelRequested == 0, "the stream's free record left");
    CHECK(StreamPipe.Xfers[1].CancelRequested == 1, "the stream's record with a request marked");
    CHECK(Flushes == 2, "both pipes' waiting requests taken in one hold");
    CHECK(LockTaken == 1, "one hold of the controller lock");
    CHECK(Refusals == 1, "refused once");
    CHECK(Deferred == 1, "the completion pass asked once");
    CheckEdges(2);

    Case = "cancel all, a pipe and its stream";
    Reset(0);
    WithStream();
    marked = HcdIoPipeCancelAll(&Core, &Pipe, XHCI_USBD_STATUS_CANCELED);
    CHECK(marked == 3, "three records marked");
    CheckPipe(Case);
    CHECK(StreamPipe.Xfers[1].CancelRequested == 1, "the stream's record with a request marked");
    CHECK(LockTaken == 2, "one hold of the controller lock a pipe");
    CHECK(Refusals == 2, "refused once a pipe");
    CHECK(Deferred == 2, "the completion pass asked once a pipe");
    CheckEdges(2);
}

static VOID TestStaging(VOID)
{
    ULONG marked;

    Case = "staging on";
    Reset(1);
    marked = HcdIoPipeMarkAll(&Core, &Pipe, XHCI_USBD_STATUS_CANCELED);
    CHECK(marked == 2, "two records marked");
    CheckPipe(Case);
    CHECK(StageCancels == 2, "each marked record handed to staging's cancel");
    CHECK(StageCancelOfUnmarked == 0, "only marked records handed to it");
    CheckEdges(1);

    Reset(1);
    marked = HcdIoPipeCancelAll(&Core, &Pipe, XHCI_USBD_STATUS_CANCELED);
    CHECK(marked == 2, "two records marked by cancel all");
    CHECK(StageCancels == 2, "each marked record handed to staging's cancel");
    CHECK(StageCancelOfUnmarked == 0, "only marked records handed to it");
    CheckEdges(1);
}

int main(void)
{
    TestMarkAll();
    TestCancelAll();
    TestStaleFree();
    TestStreams();
    TestStaging();
    if (Fails != 0) {
        printf("test_xhci_xfermark: %d failures\n", Fails);
        return 1;
    }
    printf("test_xhci_xfermark: 0 failures\n");
    return 0;
}
