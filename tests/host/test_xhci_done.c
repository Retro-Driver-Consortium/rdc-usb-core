/*
 * test_xhci_done.c - host test of the xHCI core's completion pass
 * (src/xhci/xhci_xferio.c, XhciXferDonePass; design record 0047,
 * slice 6), on test_xhci_claim.c's fake engine: each record's end written
 * into the transfer it carries (the contract's status for each USBD
 * status, the bytes, the engine's own status in Core[1]); the host's
 * ending step asked once, with the status, before the release and with the
 * lock let go; the release under the lock; the callback given a copy taken
 * before the release, with the interim's words (the park's handle, NULL
 * on the default pipe, and parent, the containment, whether the ring had
 * it), outside the lock and after the release; the host told after the
 * callback, with the record when it went to a waiting request; a record
 * the core holds taken off the list and left; a record whose copy-out
 * waits left; the next chunk of a transfer that moved all it asked for
 * staged, mapped or, with no plan, ended (the plan the core's own since
 * design record 0058, step 2, steered by the grant in MapGrant); a cancelled transfer that moved
 * less ended with the cancel's status, a short IN with no short allowed
 * ended short.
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

/* ---- Helpers ------------------------------------------------------- */

static RDCU_XFER Clients[HCD_PIPE_XFERS];
static HCD_PIPE Parent;

static VOID Reset(VOID)
{
    ULONG i;

    memset(&Core, 0, sizeof(Core));
    memset(&Pipe, 0, sizeof(Pipe));
    memset(&Device, 0, sizeof(Device));
    memset(&Queue, 0, sizeof(Queue));
    memset(Clients, 0, sizeof(Clients));
    InitializeListHead(&Core.DoneList);
    InitializeListHead(&Pipe.Held);
    InitializeListHead(&Device.Ep0Pipe.Held);
    Core.Staging = 1;
    Core.Host = (PVOID)&Queue;
    Pipe.Device = &Device;
    Pipe.Parent = &Parent;
    Pipe.XferCount = HCD_PIPE_XFERS;
    Pipe.TransferType = XHCI_PIPE_XFER_BULK;
    Device.Ep0Pipe.Device = &Device;
    Device.Ep0Pipe.XferCount = HCD_PIPE_XFERS;
    Device.Ep0Pipe.TransferType = XHCI_PIPE_XFER_CONTROL;
    for (i = 0; i < HCD_PIPE_XFERS; i++) {
        Pipe.Xfers[i].Pipe = &Pipe;
        Pipe.Xfers[i].State = HCD_XFER_FREE;
        Device.Ep0Pipe.Xfers[i].Pipe = &Device.Ep0Pipe;
        Device.Ep0Pipe.Xfers[i].State = HCD_XFER_FREE;
    }
    Locked = 0;
    LockPairs = 0;
    Stray = 0;
    EventCount = 0;
    StageSays = 1;
    Core.MapGrant = 0;
    HandSays = 0;
    EndingStatus = 0;
    EndingDev = NULL;
    ReleasedNext = (PHCD_XFER)1;
    ReleasedDev = NULL;
    memset(&Seen, 0, sizeof(Seen));
    SeenCount = 0;
}

/* A record of `pipe` ended by the engine with `usbd` and `bytes`, carrying
 * its request's transfer, on the done list. */
static PHCD_XFER Retired(PHCD_PIPE pipe, ULONG i, LONG usbd, ULONG bytes, ULONG length)
{
    PHCD_XFER x;

    x = &pipe->Xfers[i];
    x->State = HCD_XFER_DONE;
    x->Engine = 1;
    x->Xfer.UsbdStatus = usbd;
    x->Xfer.BytesTransferred = bytes;
    x->Length = length;
    x->Chunk = length;
    x->Offset = 0;
    x->In = 1;
    x->ShortOk = 1;
    x->Client = &Clients[i];
    Clients[i].Context = (void *)x;
    Clients[i].Length = length;
    Clients[i].Complete = Done;
    InsertTailList(&Core.DoneList, &x->Link);
    return x;
}

/* One record of the bulk pipe ended with `usbd`; the contract's status and
 * the USBD status its callback is given. */
static VOID EndWith(LONG usbd, RDCU_STATUS want, const char *what)
{
    Reset();
    (VOID)Retired(&Pipe, 0, usbd, 0, 0);
    XhciXferDonePass(&Core);
    CHECK(SeenCount == 1 && Seen.Status == want, what);
    CHECK(Seen.Core[1] == (RDCU_UPTR)(ULONG)usbd, "the engine's USBD status in Core[1]");
}

/* ---- The cases ----------------------------------------------------- */

static VOID TestEnd(VOID)
{
    PHCD_XFER x;

    Case = "a bulk IN that moved all it asked for";
    Reset();
    x = Retired(&Pipe, 2, XHCI_USBD_STATUS_SUCCESS, 512, 512);
    XhciXferDonePass(&Core);
    CHECK(Order(0) == ((((EV_STAGE * 10UL + EV_ENDING) * 10 + EV_RELEASE) * 10 + EV_DONE) * 10 + EV_RELEASED),
          "copy-out, ending step, release, callback, then the host told");
    CHECK(EndingStatus == XHCI_USBD_STATUS_SUCCESS && EndingDev == &Device, "the ending step given the status and device");
    CHECK(EndingStatusSeen == (ULONG)RDCU_OK && EndingActual == 512, "the transfer written before the ending step");
    CHECK(SeenCount == 1, "one callback");
    CHECK(Seen.Status == RDCU_OK && Seen.Actual == 512, "its status and bytes");
    CHECK(Seen.Context == (void *)x, "the request's transfer");
    CHECK(Seen.Core[1] == (RDCU_UPTR)(ULONG)XHCI_USBD_STATUS_SUCCESS, "the engine's status");
    CHECK(Seen.Core[2] == (RDCU_UPTR)(PVOID)&Pipe, "the park's handle, the pipe");
    CHECK(Seen.Core[3] == (RDCU_UPTR)(PVOID)&Parent, "the park's parent");
    CHECK(Seen.Core[4] == 0 && Seen.Core[5] == 1, "not contained; the ring had it");
    CHECK(AnyLocked(EV_RELEASE), "the release under the lock");
    CHECK(!AnyLocked(EV_ENDING) && !AnyLocked(EV_DONE) && !AnyLocked(EV_RELEASED),
          "the ending step, the callback and the host's after-step with the lock let go");
    CHECK(ReleasedNext == NULL && ReleasedDev == &Device, "freed: no next request, the device's reference");
    CHECK(x->State == HCD_XFER_FREE && IsListEmpty(&Core.DoneList), "freed, the list empty");
    CHECK(!Locked && LockPairs != 0xFFFF, "the lock in pairs");

    Case = "each USBD status's contract status";
    EndWith(HCD_USBD_CANCELED, RDCU_E_CANCELLED, "cancelled");
    EndWith(HCD_USBD_DEVICE_GONE, RDCU_E_GONE, "gone");
    EndWith(HCD_USBD_STALL_PID, RDCU_E_STALL, "stalled");
    EndWith(HCD_USBD_ERROR_SHORT_TRANSFER, RDCU_E_SHORT, "short");
    EndWith((LONG)0xC0000011L, RDCU_E_IO, "any other an I/O error");

    Case = "a record handed to a waiting request";
    Reset();
    HandSays = 1;
    x = Retired(&Pipe, 1, XHCI_USBD_STATUS_SUCCESS, 64, 64);
    XhciXferDonePass(&Core);
    CHECK(SeenCount == 1 && Seen.Context == (void *)x && Seen.Status == RDCU_OK && Seen.Actual == 64,
          "the callback given the copy taken before the release");
    CHECK(ReleasedNext == x, "the host told with the record for its launch");

    Case = "the default pipe, a contained controller, a transfer the ring never had";
    Reset();
    x = Retired(&Device.Ep0Pipe, 0, 0, 0, 8);
    x->Engine = 0;
    x->Status = HCD_USBD_CANCELED;
    x->Control = 1;
    Core.Hc.Tol.Unreadable = 1;
    XhciXferDonePass(&Core);
    CHECK(SeenCount == 1 && Seen.Status == RDCU_E_CANCELLED, "ended with the record's status");
    CHECK(Seen.Actual == 0, "no bytes");
    CHECK(Seen.Core[2] == 0, "no park handle on the default pipe");
    CHECK(Seen.Core[4] == 1 && Seen.Core[5] == 0, "contained; the ring never had it");

    Case = "a short IN with no short allowed";
    Reset();
    x = Retired(&Pipe, 0, XHCI_USBD_STATUS_SUCCESS, 100, 512);
    x->ShortOk = 0;
    XhciXferDonePass(&Core);
    CHECK(Seen.Status == RDCU_E_SHORT && Seen.Actual == 100, "short, its bytes");
    CHECK(Seen.Core[1] == (RDCU_UPTR)(ULONG)HCD_USBD_ERROR_SHORT_TRANSFER, "the short status");
    CHECK(EndingStatus == HCD_USBD_ERROR_SHORT_TRANSFER, "the ending step given it");

    Case = "a cancelled transfer that moved less than asked";
    Reset();
    x = Retired(&Pipe, 0, XHCI_USBD_STATUS_SUCCESS, 100, 512);
    x->CancelRequested = 1;
    XhciXferDonePass(&Core);
    CHECK(Seen.Status == RDCU_E_CANCELLED, "cancelled");
}

static VOID TestLeft(VOID)
{
    PHCD_XFER x;
    PHCD_XFER y;

    Case = "a record the core holds";
    Reset();
    x = Retired(&Pipe, 0, XHCI_USBD_STATUS_SUCCESS, 8, 8);
    x->Kept = 1;
    Clients[0].Status = RDCU_E_KEPT;
    y = Retired(&Pipe, 1, XHCI_USBD_STATUS_SUCCESS, 8, 8);
    XhciXferDonePass(&Core);
    CHECK(SeenCount == 1 && Seen.Context == (void *)y, "only the other record ended");
    CHECK(x->State == HCD_XFER_DONE && Clients[0].Status == RDCU_E_KEPT, "the held one left as it was");
    CHECK(IsListEmpty(&Core.DoneList), "both off the list");
    CHECK(LockPairs != 0xFFFF && !Locked, "decided under the lock");

    Case = "a copy-out that waits";
    Reset();
    StageSays = 0;
    (VOID)Retired(&Pipe, 0, XHCI_USBD_STATUS_SUCCESS, 8, 8);
    XhciXferDonePass(&Core);
    CHECK(SeenCount == 0 && Order(0) == EV_STAGE, "left to the copy-out");
}

static VOID TestChunks(VOID)
{
    PHCD_XFER x;

    Case = "the next chunk, staged";
    Reset();
    x = Retired(&Pipe, 0, XHCI_USBD_STATUS_SUCCESS, 4096, 8192);
    x->Chunk = 4096;
    XhciXferDonePass(&Core);
    CHECK(SeenCount == 0 && Order(0) == EV_STAGE * 10UL + EV_SUBMIT, "staged again, not ended");
    CHECK(x->State == HCD_XFER_MAPPING && x->Engine == 0 && x->Offset == 4096, "mapping, its offset moved");
    CHECK(!AnyLocked(EV_SUBMIT), "staging entered with the lock let go");

    Case = "the next chunk, mapped";
    Reset();
    Core.Staging = 0;
    Core.MapGrant = 1;
    x = Retired(&Pipe, 0, XHCI_USBD_STATUS_SUCCESS, 4096, 8192);
    x->Chunk = 4096;
    x->StagePage = 0;
    XhciXferDonePass(&Core);
    CHECK(SeenCount == 0 && Order(0) == EV_UNMAP * 10UL + EV_MAPQ, "unmapped, queued");
    CHECK(x->Chunk == 4096 && x->Offset == 4096, "planned by the core: the second page");

    Case = "the next chunk with no plan";
    Reset();
    Core.Staging = 0;
    Core.MapGrant = 0;
    x = Retired(&Pipe, 0, XHCI_USBD_STATUS_SUCCESS, 4096, 8192);
    x->Chunk = 4096;
    XhciXferDonePass(&Core);
    CHECK(SeenCount == 1 && Seen.Status == RDCU_OK && Seen.Actual == 4096, "ended with what it moved");

    Case = "no next chunk on a pipe closing";
    Reset();
    x = Retired(&Pipe, 0, XHCI_USBD_STATUS_SUCCESS, 4096, 8192);
    x->Chunk = 4096;
    Pipe.Closed = 1;
    XhciXferDonePass(&Core);
    CHECK(SeenCount == 1 && Seen.Actual == 4096, "ended");

    Case = "the pipe's owner let go";
    Reset();
    x = Retired(&Pipe, 0, XHCI_USBD_STATUS_SUCCESS, 8, 8);
    Pipe.Exclusive = x;
    XhciXferDonePass(&Core);
    CHECK(Pipe.Exclusive == NULL && SeenCount == 1, "no longer the owner, ended");
}

int main(void)
{
    TestEnd();
    TestLeft();
    TestChunks();
    CHECK(Stray == 0, "nothing else reached");
    if (Fails != 0) {
        printf("test_xhci_done: %d failures\n", Fails);
        return 1;
    }
    printf("test_xhci_done: 0 failures\n");
    return 0;
}
