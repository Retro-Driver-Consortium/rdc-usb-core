/*
 * test_xhci_claim.c - host test of the xHCI core's claim and start of a
 * record (src/xhci/xhci_xferio.c, XhciXferClaimLocked and
 * XhciXferStart; design record 0047, slice 5), on test_xhci_iso.c's stubs:
 * the first free record claimed, its state, its marks cleared and its
 * claim's number advanced, NULL with every record out, an isochronous
 * pipe's claim stamp and peak; a start that finds its request cancelled,
 * its pipe closing, its device gone or the shutdown latched ended on the
 * done list with that status and the completion pass asked, one held
 * behind the pipe's owner, a pause or a frozen device, a request that
 * may take several TDs made the pipe's owner, and one started into
 * staging; the controller lock taken and let go in pairs.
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

/* ---- Helpers ------------------------------------------------------- */

static PHCD_XFER Reset(ULONG iso)
{
    ULONG i;

    memset(&Core, 0, sizeof(Core));
    memset(&Pipe, 0, sizeof(Pipe));
    memset(&Device, 0, sizeof(Device));
    memset(&Queue, 0, sizeof(Queue));
    InitializeListHead(&Core.DoneList);
    InitializeListHead(&Pipe.Held);
    Core.Staging = 1;
    Core.Host = (PVOID)&Queue;
    Pipe.Device = &Device;
    /* The pipe here is the declared one, with HCD_PIPE_XFERS records. */
    Pipe.XferCount = HCD_PIPE_XFERS;
    Pipe.Iso = iso ? (struct _HCD_ISO_BLOCK *)Blocks : NULL;
    Pipe.Seq = 40;
    for (i = 0; i < Pipe.XferCount; i++) {
        Pipe.Xfers[i].Pipe = &Pipe;
        Pipe.Xfers[i].State = HCD_XFER_FREE;
        Pipe.Xfers[i].CancelRequested = 1;
        Pipe.Xfers[i].CancelStatus = 7;
        Pipe.Xfers[i].Mapped = 1;
        Pipe.Xfers[i].IsoWaited = 1;
    }
    Locked = 0;
    LockPairs = 0;
    Deferred = 0;
    Submits2 = 0;
    MultiSays = 0;
    Stamps = 0;
    Stray = 0;
    return &Pipe.Xfers[0];
}

/* ---- The cases ----------------------------------------------------- */

static VOID TestClaim(VOID)
{
    PHCD_XFER x;
    ULONG i;

    Case = "the claim of a free record";
    (VOID)Reset(0);
    Pipe.Xfers[0].State = HCD_XFER_ON_RING;
    x = XhciXferClaimLocked(&Pipe);
    CHECK(x == &Pipe.Xfers[1], "the first free record");
    CHECK(x->State == HCD_XFER_MAPPING, "claimed");
    CHECK(x->CancelRequested == 0 && x->CancelStatus == 0 && x->Mapped == 0, "its marks cleared");
    CHECK(x->Seq == 41 && Pipe.Seq == 41, "the claim's number advanced");
    CHECK(Stamps == 0, "no isochronous stamp");
    x = XhciXferClaimLocked(&Pipe);
    CHECK(x == &Pipe.Xfers[2] && x->Seq == 42, "the next free record, the next number");

    Case = "every record out";
    (VOID)Reset(0);
    for (i = 0; i < Pipe.XferCount; i++) {
        Pipe.Xfers[i].State = HCD_XFER_ON_RING;
    }
    CHECK(XhciXferClaimLocked(&Pipe) == NULL, "none");
    CHECK(Pipe.Seq == 40, "no number taken");

    Case = "an isochronous pipe's claim";
    (VOID)Reset(1);
    Pipe.Xfers[0].State = HCD_XFER_ON_RING;
    Pipe.Xfers[1].State = HCD_XFER_ON_RING;
    Pipe.IsoRecordsPeak = 1;
    x = XhciXferClaimLocked(&Pipe);
    CHECK(x == &Pipe.Xfers[2], "the first free record");
    CHECK(Stamps == 1 && x->IsoWaited == 0, "stamped, not a waiter");
    CHECK(Pipe.IsoRecordsPeak == 3, "the peak of records out");
}

static VOID TestStart(VOID)
{
    PHCD_XFER x;

    Case = "a start of a cancelled request";
    x = Reset(0);
    x->State = HCD_XFER_MAPPING;
    x->CancelRequested = 1;
    x->CancelStatus = 0;
    XhciXferStart(&Core, x);
    CHECK(x->State == HCD_XFER_DONE && x->Status == HCD_USBD_CANCELED, "done, cancelled");
    CHECK(!IsListEmpty(&Core.DoneList), "on the done list");
    CHECK(Deferred == 1 && Submits2 == 0, "the completion pass asked, nothing started");
    CHECK(LockPairs == 1 && !Locked, "one hold of the lock, let go before the pass");

    Case = "a start of a request cancelled with a status";
    x = Reset(0);
    x->CancelRequested = 1;
    x->CancelStatus = (LONG)0xC0000011L;
    XhciXferStart(&Core, x);
    CHECK(x->Status == (LONG)0xC0000011L, "the cancel's own status");

    Case = "a start on a closing pipe";
    x = Reset(0);
    x->CancelRequested = 0;
    Pipe.Closed = 1;
    XhciXferStart(&Core, x);
    CHECK(x->State == HCD_XFER_DONE && x->Status == HCD_USBD_CANCELED, "done, cancelled");

    Case = "a start on a gone device";
    x = Reset(0);
    x->CancelRequested = 1;
    Device.Gone = 1;
    XhciXferStart(&Core, x);
    CHECK(x->Status == HCD_USBD_DEVICE_GONE, "device gone, before the cancel");

    Case = "a start past the shutdown latch";
    x = Reset(0);
    x->CancelRequested = 0;
    Core.ShutLatched = 1;
    XhciXferStart(&Core, x);
    CHECK(x->Status == XHCI_USBD_STATUS_DEV_NOT_RESPONDING, "not responding");

    Case = "a start behind the pipe's owner";
    x = Reset(0);
    x->CancelRequested = 0;
    Pipe.Exclusive = &Pipe.Xfers[3];
    XhciXferStart(&Core, x);
    CHECK(x->State == HCD_XFER_HELD && !IsListEmpty(&Pipe.Held), "held on the pipe");
    CHECK(Submits2 == 0 && Deferred == 0, "not started");
    CHECK(LockPairs == 1 && !Locked, "one hold of the lock");

    Case = "a start on a paused pipe";
    x = Reset(0);
    x->CancelRequested = 0;
    Pipe.Paused = 1;
    XhciXferStart(&Core, x);
    CHECK(x->State == HCD_XFER_HELD, "held");

    Case = "a start on a frozen device";
    x = Reset(0);
    x->CancelRequested = 0;
    Device.AdmitRefused = 1;
    XhciXferStart(&Core, x);
    CHECK(x->State == HCD_XFER_HELD, "held");

    Case = "a start of a request of several TDs";
    x = Reset(0);
    x->CancelRequested = 0;
    x->Length = 4096;
    MultiSays = 1;
    XhciXferStart(&Core, x);
    CHECK(Pipe.Exclusive == x, "the pipe's owner");
    CHECK(Submits2 == 1 && x->State == HCD_XFER_MAPPING, "started into staging");
    CHECK(LockPairs == 1 && !Locked, "staging entered with the lock let go");

    Case = "a start of a request of one TD";
    x = Reset(0);
    x->CancelRequested = 0;
    x->Length = 512;
    XhciXferStart(&Core, x);
    CHECK(Pipe.Exclusive == NULL && Submits2 == 1, "started, no owner");
}

int main(void)
{
    TestClaim();
    TestStart();
    CHECK(Stray == 0, "nothing else reached");
    if (Fails != 0) {
        printf("test_xhci_claim: %d failures\n", Fails);
        return 1;
    }
    printf("test_xhci_claim: 0 failures\n");
    return 0;
}
