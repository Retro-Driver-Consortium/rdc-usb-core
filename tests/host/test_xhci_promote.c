/*
 * test_xhci_promote.c - host test of the xHCI core's promotion of a wide
 * record (src/xhci/xhci_xferio.c, XhciXferPromoteDecide and
 * XhciXferPromoteEnd; design record 0058, step 3), against the block of
 * the bus driver's channel routine that did it before the step
 * (rdc-usb-windows's rdcu_hcd_dma.c, hcdMapExecute), copied in as the
 * oracle with the adapter's own grant and the whole-request mapping's
 * answer as arguments. Each case is run twice, once by the oracle and
 * once by the two entries around the same fake mapping, on two copies of
 * one state: a record with and without a wide entry; a base handed and
 * none; the register-free grant and others, with the test build's cut
 * of the grant beside it; promotion on and off; the whole request mapped
 * and not; and a promoted record held (its pipe paused, its successor
 * truncating, its device frozen, an earlier owner) or ended (its device
 * gone, its pipe closed, its request cancelled, the shutdown latched).
 * The decision each makes, the counts of XhciXpipePromote's verdicts, the
 * promoted record's fields and its machine, where it ends up (the done
 * list, its pipe's held list, neither), whether the completion pass is
 * asked, how often the lock is taken and the routine's answer are the
 * oracle's, and each is checked against what the case expects. The stubs
 * are test_xhci_plan.c's; xhci_xpipe.c, the decision and the machine, is
 * linked.
 *
 * The file under test is included by XHCI_XFERIO_C_PATH when it is
 * defined, so that an altered copy can be built in its place.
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
static char CaseBuf[160];

#define CHECK(cond, what) \
    do { if (!(cond)) { if (Fails < 40) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); } Fails++; } } while (0)

/* ---- The fake host and engine -------------------------------------- */

/* One world each for the oracle and the entries: the core's state, the
 * record, its pipe, its device and its wide entry. */
typedef struct _WORLD {
    XHCI_CORE Core;
    HCD_XFER X;
    HCD_PIPE Pipe;
    HCD_XFER Earlier;
    HCD_USB_DEVICE Dev;
    HCD_WIDE_ENTRY Entry;
    ULONG Deferred;
    ULONG Locks;
    ULONG MapWides;
    ULONG MapWideWide;
} WORLD;

static WORLD WOld;
static WORLD WNew;
static WORLD *Now;
static int HostTag;

static ULONG FrameNow;
static ULONG SysReads;
static ULONG TimingSays;
static ULONG SubmitAnswer;
static ULONG Submits;
static ULONG Finalised;
static ULONG Stray;
static ULONG CheckWide;
static ULONG CheckDirect;
static ULONG WideSubmits;
static ULONG WideBytes;
/* Reached by xhci_xferio.c only for a direct record or a retired one (design record 0061, step 2); no case here reaches them. */
ULONG XhciXferQueueRemove(PXHCI_TRANSFER_QUEUE queue, PXHCI_TRANSFER transfer) { (VOID)queue; (VOID)transfer; Stray++; return 0; }
ULONG XhciPagesToSg(PUSBPORT_SCATTER_GATHER_ELEMENT el, ULONG cap, const RDCU_DEVADDR *pages, ULONG pageCount, ULONG pageOffset, ULONG start, ULONG length)
{
    (VOID)el; (VOID)cap; (VOID)pages; (VOID)pageCount; (VOID)pageOffset; (VOID)start; (VOID)length; Stray++; return 0;
}

/* The controller lock: whose it is, held or not, and the faults
 * (another's, taken twice, let go unheld). */
static ULONG Held;
static ULONG LockFaults;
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
ULONG XhciRingCapacity(const XHCI_RING *ring)
{
    return ring != NULL ? ring->Trbs - 2 : 0;
}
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

/* The controller lock. */
VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql)
{
    if (ext != &Now->Core.Hc || Held) {
        LockFaults++;
    }
    Held = 1;
    Now->Locks++;
    *oldIrql = 0;
}
VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql)
{
    (VOID)oldIrql;
    if (ext != &Now->Core.Hc || !Held) {
        LockFaults++;
    }
    Held = 0;
}
VOID hcdWaitingFlush(PHCD_PIPE pipe, PLIST_ENTRY out) { (VOID)pipe; (VOID)out; Stray++; }
VOID hcdWaitingRefuse(PLIST_ENTRY list, PHCD_USB_DEVICE dev, LONG usbd, ULONG contained)
{
    (VOID)list; (VOID)dev; (VOID)usbd; (VOID)contained; Stray++;
}
/* The completion pass's calls (record 0047, slice 6): not reached here. */
VOID HcdDmaUnmap(struct _HCD_CONTROLLER *hc, PHCD_XFER x) { (VOID)hc; (VOID)x; Stray++; }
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
ULONG XhciXstatDiff(PULONG discarded, PULONG crossed, const XHCI_XSTAT_STAMP *from,
                    const XHCI_XSTAT_STAMP *to, PULONG counts)
{
    (VOID)discarded; (VOID)crossed; (VOID)from; (VOID)to; (VOID)counts; Stray++; return 0;
}
VOID XhciXstatAddTime(PXHCI_XSTAT_TIME t, ULONG counts) { (VOID)t; (VOID)counts; Stray++; }
VOID XhciXstatUrb(PXHCI_XSTAT s, ULONG length, ULONG chunks) { (VOID)s; (VOID)length; (VOID)chunks; Stray++; }
/* The completion pass, asked with the host's handle, which is this
 * world's tag; never with the lock held. */
VOID HcdIoDeferred(struct _HCD_CONTROLLER *hc)
{
    if ((PVOID)hc != (PVOID)&HostTag || Held) {
        LockFaults++;
    }
    Now->Deferred++;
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
/* The wide pool's open and close (design record 0058, step 4): not
 * reached here. */
void *RdcuSvcMemAlloc(RDCU_SIZE bytes) { (VOID)bytes; Stray++; return NULL; }
VOID XhciMemFree(PVOID p) { (VOID)p; Stray++; }
VOID XhciLogNote(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (VOID)ext; (VOID)label; (VOID)value; Stray++;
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
    if (CheckDirect) {
        CHECK(request->PacketAlign == 1 && request->MaxPacketSize == 512 &&
              request->MaxBurstSize == 0, "HS bulk submission uses one packet");
        Submits++;
        return XHCI_XFER_OK;
    }
    if (CheckWide) {
        CHECK(request->MaxPacketSize == 1024 && request->MaxBurstSize == 15,
              "wide submission uses programmed burst");
        CHECK(scratchCount == (WNew.Pipe.BigRing ? HCD_WIDE_SCRATCH_TRBS :
                               XHCI_XFER_MAX_CONTROL_TRBS), "wide TRB scratch");
        CHECK(request->SgList->SgElementCount <= (WNew.Pipe.BigRing ?
              (request->PacketAlign ? 511UL : 513UL) : XHCI_XPIPE_TD_ELEMENTS),
              "wide submission respects the setting's cap");
        CHECK(request->PacketAlign == WNew.Core.Hc.PacketAlign,
              "wide submission preserves the setting");
        CHECK(request->MaxDataTrbs == (WNew.Pipe.BigRing ?
              (request->PacketAlign ? XHCI_XPIPE_STREAM_ELEMENTS :
               XHCI_XFER_MAX_WIDE_DATA_TRBS) : 0),
              "wide submission passes the data cap to the engine");
        if (request->TransferLength < WNew.X.Length - WideBytes) {
            CHECK(request->TransferLength % 1024 == 0 &&
                  request->TransferLength % 16384 != 0,
                  "wide non-final TD ends at a packet within a burst");
        }
        WideBytes += request->TransferLength;
        WideSubmits++;
        return XHCI_XFER_OK;
    }
    Stray++;
    return 0;
}
VOID XhciXstatClear(PXHCI_XSTAT_STAMP s) { (VOID)s; Stray++; }
ULONG XhciXstatInterval(PXHCI_XSTAT_TIME t, PULONG discarded, PULONG crossed,
                        const XHCI_XSTAT_STAMP *from, const XHCI_XSTAT_STAMP *to)
{
    (VOID)t; (VOID)discarded; (VOID)crossed; (VOID)from; (VOID)to;
    Stray++;
    return 0;
}
ULONG XhciXstatStamped(const XHCI_XSTAT_STAMP *s) { (VOID)s; Stray++; return 0; }

/* ---- The oracle: the channel routine's block before design record 0058,
 * step 3 ------------------------------------------------------------ */

/* The host's whole-request mapping (hcdMapWide): counted, with whether
 * the record had its wide entry when asked, and answered by MapWideSays. */
static ULONG MapWideSays;

static ULONG FakeMapWide(PHCD_XFER x)
{
    Now->MapWides++;
    if (x->Wide != NULL) {
        Now->MapWideWide++;
    }
    return MapWideSays;
}

/* hcdMapExecute's promotion as rdcu_hcd_dma.c had it, on the core's state
 * `c`, the adapter's own grant `grantRaw` given; 1 where the routine went
 * to its release. */
static ULONG OldPromote(PXHCI_CORE c, ULONG grantRaw, PHCD_XFER x,
                        PVOID MapRegisterBase)
{
    XHCI_LOCK_WORD oldIrql;
    ULONG decision;
    ULONG promoted;
    ULONG final;

    promoted = 0;
    if (x->Wide != NULL) {
        decision = XhciXpipePromote(MapRegisterBase == NULL,
                                    grantRaw, c->WideEnabled);
        if (decision == XHCI_XPIPE_PROMOTE) {
            promoted = FakeMapWide(x);
        }
        XhciControllerLockAcquire(&c->Hc, &oldIrql);
        if (promoted) {
            x->Promoted = 1;
            x->Chunk = x->Length;
            x->Cursor.Element = 0;
            x->Cursor.Skip = 0;
            x->PipeCounted = 0;
            x->RefillHeld = HCD_REFILL_NONE;
            XhciXpipeRecInit(&x->Rec, x->Length, XHCI_XPIPE_MAP_IN_ROUTINE);
            c->Xpipe.Promoted++;
        } else if (decision == XHCI_XPIPE_PROMOTE_BASE) {
            c->Xpipe.NoPromoteBase++;
        } else if (decision == XHCI_XPIPE_PROMOTE_OFF ||
                   decision == XHCI_XPIPE_PROMOTE_GRANT) {
            c->Xpipe.NoPromoteOff++;
        } else {
            c->Xpipe.NoPromoteRun++;
        }
        XhciControllerLockRelease(&c->Hc, oldIrql);
    }
    if (promoted) {
        HcdIoMapped(c, x, 1);
        XhciControllerLockAcquire(&c->Hc, &oldIrql);
        final = XhciXpipeRecMapState(&x->Rec, XHCI_XPIPE_MAP_ALLOCATED);
        if (final & XHCI_XPIPE_F_FINAL) {
            x->State = HCD_XFER_DONE;
            InsertTailList(&c->DoneList, &x->Link);
        }
        XhciControllerLockRelease(&c->Hc, oldIrql);
        if (final & XHCI_XPIPE_F_FINAL) {
            HcdIoDeferred((struct _HCD_CONTROLLER *)c->Host);
        }
        return 1;
    }
    return 0;
}

/* The same block as the step makes it: the two entries around the host's
 * mapping, the decision handed back. */
static ULONG NewPromote(PXHCI_CORE c, PHCD_XFER x, PVOID MapRegisterBase,
                        PULONG decisionOut)
{
    ULONG decision;
    ULONG promoted;

    promoted = 0;
    decision = XhciXferPromoteDecide(c, x, MapRegisterBase);
    if (decision == XHCI_XPIPE_PROMOTE) {
        promoted = FakeMapWide(x);
    }
    *decisionOut = decision;
    return XhciXferPromoteEnd(c, x, decision, promoted);
}

/* ---- The cases ------------------------------------------------------ */

/* Where a promoted record's pipe, device, request or controller stands
 * when the entries publish it: held (the first four) or ended. */
#define ST_PAUSED   0
#define ST_TRUNC    1
#define ST_FROZEN   2
#define ST_OWNER    3
#define ST_GONE     4
#define ST_CLOSED   5
#define ST_CANCEL   6
#define ST_SHUT     7
#define ST_COUNT    8

static const char *const StName[ST_COUNT] = {
    "paused", "truncating", "frozen", "earlier owner",
    "device gone", "pipe closed", "cancelled", "shutdown"
};

#define LEN     0x40000UL
#define CHUNK   0x2000UL
#define SEQ     5UL

static UCHAR RecPattern[sizeof(XHCI_XPIPE_REC)];

static VOID Setup(WORLD *w, ULONG wide, ULONG enabled, ULONG raw, ULONG cut,
                  ULONG st)
{
    memset(w, 0, sizeof(*w));
    InitializeListHead(&w->Core.DoneList);
    InitializeListHead(&w->Pipe.Held);
    w->Core.Host = (PVOID)&HostTag;
    w->Core.WideEnabled = enabled;
    w->Core.MapGrantRaw = raw;
    w->Core.MapGrant = cut;
    w->Pipe.Device = &w->Dev;
    w->Pipe.TransferType = XHCI_PIPE_XFER_BULK;
    w->Pipe.MaxPacketSize = 512;
    w->Pipe.EndpointAddress = 0x02;
    w->X.Pipe = &w->Pipe;
    w->X.State = HCD_XFER_MAPPING;
    w->X.Length = LEN;
    w->X.Chunk = CHUNK;
    w->X.Seq = SEQ;
    /* What the promotion clears or sets, set otherwise beforehand. */
    w->X.Cursor.Element = 3;
    w->X.Cursor.Skip = 7;
    w->X.PipeCounted = 1;
    w->X.RefillHeld = HCD_REFILL_BUSY;
    memcpy(&w->X.Rec, RecPattern, sizeof(w->X.Rec));
    w->Earlier.Seq = 1;
    if (wide) {
        w->Entry.Owner = &w->X;
        w->X.Wide = &w->Entry;
    }
    switch (st) {
    case ST_PAUSED: w->Pipe.Paused = 1; break;
    case ST_TRUNC:  w->Pipe.TruncHeld = 1; break;
    case ST_FROZEN: w->Dev.FailedAlone = 1; break;
    case ST_OWNER:  w->Pipe.Exclusive = &w->Earlier; break;
    case ST_GONE:   w->Dev.Gone = 1; break;
    case ST_CLOSED: w->Pipe.Closed = 1; break;
    case ST_CANCEL: w->X.CancelRequested = 1; break;
    default:        w->Core.ShutLatched = 1; break;
    }
}

static ULONG OnDone(const WORLD *w)
{
    return w->Core.DoneList.Flink == &w->X.Link &&
           w->X.Link.Flink == &w->Core.DoneList;
}

static ULONG OnHeld(const WORLD *w)
{
    return w->Pipe.Held.Flink == &w->X.Link &&
           w->X.Link.Flink == &w->Pipe.Held;
}

static ULONG Cases;
static ULONG Counted[4];
static ULONG PromotedCases;
static ULONG EndedCases;
static ULONG HeldCases;
static ULONG NotWide;

static VOID RunCase(ULONG wide, ULONG baseNull, ULONG enabled, ULONG raw,
                    ULONG cut, ULONG says, ULONG st)
{
    PVOID base;
    ULONG retOld;
    ULONG retNew;
    ULONG decision;
    ULONG want;
    ULONG promoted;
    ULONG ended;

    sprintf(CaseBuf, "wide %lu base %s on %lu grant %lx cut %lx mapped %lu %s",
            wide, baseNull ? "NULL" : "given", enabled, raw, cut, says,
            StName[st]);
    Case = CaseBuf;
    base = baseNull ? NULL : (PVOID)&RecPattern[0];
    MapWideSays = says;
    Setup(&WOld, wide, enabled, raw, cut, st);
    Setup(&WNew, wide, enabled, raw, cut, st);
    Now = &WOld;
    retOld = OldPromote(&WOld.Core, raw, &WOld.X, base);
    CHECK(!Held, "the oracle let go of the lock");
    Now = &WNew;
    retNew = NewPromote(&WNew.Core, &WNew.X, base, &decision);
    CHECK(!Held, "the entries let go of the lock");
    Cases++;

    /* The oracle's outcome. */
    CHECK(retNew == retOld, "the routine's answer the oracle's");
    CHECK(WNew.Locks == WOld.Locks, "the lock taken as often as the oracle");
    CHECK(WNew.Deferred == WOld.Deferred, "the pass asked as the oracle asks it");
    CHECK(WNew.MapWides == WOld.MapWides, "the whole request mapped as the oracle");
    CHECK(WNew.MapWideWide == WOld.MapWideWide, "the mapping asked with the entry");
    CHECK(memcmp(&WNew.Core.Xpipe, &WOld.Core.Xpipe, sizeof(WNew.Core.Xpipe)) == 0,
          "the counts the oracle's");
    CHECK(WNew.X.Promoted == WOld.X.Promoted, "Promoted the oracle's");
    CHECK(WNew.X.Chunk == WOld.X.Chunk, "Chunk the oracle's");
    CHECK(WNew.X.Cursor.Element == WOld.X.Cursor.Element &&
          WNew.X.Cursor.Skip == WOld.X.Cursor.Skip, "the cursor the oracle's");
    CHECK(WNew.X.PipeCounted == WOld.X.PipeCounted, "PipeCounted the oracle's");
    CHECK(WNew.X.RefillHeld == WOld.X.RefillHeld, "RefillHeld the oracle's");
    CHECK(WNew.X.State == WOld.X.State, "the record's state the oracle's");
    CHECK(WNew.X.Mapped == WOld.X.Mapped, "Mapped the oracle's");
    CHECK(WNew.X.Engine == WOld.X.Engine, "Engine the oracle's");
    CHECK(memcmp(&WNew.X.Rec, &WOld.X.Rec, sizeof(WNew.X.Rec)) == 0,
          "the machine the oracle's");
    CHECK(OnDone(&WNew) == OnDone(&WOld), "on the done list as the oracle");
    CHECK(OnHeld(&WNew) == OnHeld(&WOld), "held as the oracle");
    CHECK((WNew.Entry.Owner == &WNew.X) == (WOld.Entry.Owner == &WOld.X),
          "the entry's owner the oracle's");

    /* What the case expects. */
    if (!wide) {
        NotWide++;
        CHECK(decision == XHCI_XFER_PROMOTE_NONE, "no entry: no decision");
        CHECK(WNew.Locks == 0, "no entry: the lock not taken");
        CHECK(WNew.MapWides == 0, "no entry: the whole request not mapped");
        CHECK(WNew.Core.Xpipe.Promoted == 0 && WNew.Core.Xpipe.NoPromoteBase == 0 &&
              WNew.Core.Xpipe.NoPromoteOff == 0 && WNew.Core.Xpipe.NoPromoteRun == 0,
              "no entry: nothing counted");
        CHECK(retNew == 0, "no entry: its first chunk mapped next");
        CHECK(WNew.X.Chunk == CHUNK && WNew.X.State == HCD_XFER_MAPPING,
              "no entry: the record untouched");
        return;
    }
    want = !enabled ? XHCI_XPIPE_PROMOTE_OFF
         : raw != XHCI_XPIPE_FREE_GRANT ? XHCI_XPIPE_PROMOTE_GRANT
         : !baseNull ? XHCI_XPIPE_PROMOTE_BASE
         : XHCI_XPIPE_PROMOTE;
    CHECK(decision == want, "the decision XhciXpipePromote's on the raw grant");
    Counted[want]++;
    CHECK(WNew.MapWides == (want == XHCI_XPIPE_PROMOTE ? 1UL : 0UL),
          "the whole request mapped only on a promotion");
    CHECK(WNew.MapWides == WNew.MapWideWide, "the mapping asked with the entry");
    promoted = (want == XHCI_XPIPE_PROMOTE && says);
    CHECK(WNew.Core.Xpipe.Promoted == (promoted ? 1UL : 0UL), "Promoted counted");
    CHECK(WNew.Core.Xpipe.NoPromoteBase == (want == XHCI_XPIPE_PROMOTE_BASE ? 1UL : 0UL),
          "NoPromoteBase counted");
    CHECK(WNew.Core.Xpipe.NoPromoteOff ==
              ((want == XHCI_XPIPE_PROMOTE_OFF || want == XHCI_XPIPE_PROMOTE_GRANT) ? 1UL : 0UL),
          "NoPromoteOff counted");
    CHECK(WNew.Core.Xpipe.NoPromoteRun == ((want == XHCI_XPIPE_PROMOTE && !says) ? 1UL : 0UL),
          "NoPromoteRun counted");
    if (!promoted) {
        CHECK(retNew == 0, "not promoted: its first chunk mapped next");
        CHECK(WNew.Locks == 1, "not promoted: the lock taken once, for the count");
        CHECK(WNew.Deferred == 0, "not promoted: the pass not asked");
        CHECK(WNew.X.Promoted == 0 && WNew.X.Chunk == CHUNK &&
              WNew.X.Cursor.Element == 3 && WNew.X.Cursor.Skip == 7 &&
              WNew.X.PipeCounted == 1 && WNew.X.RefillHeld == HCD_REFILL_BUSY &&
              WNew.X.State == HCD_XFER_MAPPING,
              "not promoted: the record untouched");
        CHECK(memcmp(&WNew.X.Rec, RecPattern, sizeof(RecPattern)) == 0,
              "not promoted: the machine untouched");
        CHECK(!OnDone(&WNew) && !OnHeld(&WNew), "not promoted: on no list");
        return;
    }
    PromotedCases++;
    ended = (st >= ST_GONE);
    CHECK(retNew == 1, "promoted: the routine goes to its release");
    CHECK(WNew.X.Promoted == 1, "promoted: Promoted set");
    CHECK(WNew.X.Chunk == LEN, "promoted: the mapped extent the whole request");
    CHECK(WNew.X.Cursor.Element == 0 && WNew.X.Cursor.Skip == 0,
          "promoted: the cursor cleared");
    CHECK(WNew.X.PipeCounted == 0, "promoted: PipeCounted cleared");
    CHECK(WNew.X.RefillHeld == HCD_REFILL_NONE, "promoted: no refill held");
    CHECK(WNew.X.Rec.Length == LEN, "promoted: the machine over the whole request");
    CHECK(WNew.X.Rec.MapState == XHCI_XPIPE_MAP_ALLOCATED,
          "promoted: the mapping state given up");
    CHECK(WNew.Locks == 3,
          "promoted: the lock taken for the start, the publication and the end");
    if (ended) {
        EndedCases++;
        CHECK(WNew.X.State == HCD_XFER_DONE, "ended: the record done");
        CHECK(OnDone(&WNew), "ended: on the done list");
        CHECK(WNew.Deferred == 1, "ended: the pass asked once");
        CHECK(WNew.X.Rec.Finalized == 1, "ended: finalized at the end");
    } else {
        HeldCases++;
        CHECK(WNew.X.State == HCD_XFER_HELD && WNew.X.Mapped == 1, "held: held mapped");
        CHECK(OnHeld(&WNew), "held: on its pipe's held list");
        CHECK(WNew.Deferred == 0, "held: the pass not asked");
        CHECK(WNew.X.Rec.Finalized == 0, "held: not finalized");
    }
}

static VOID TestSweep(VOID)
{
    static const ULONG raw[4] = { XHCI_XPIPE_FREE_GRANT, XHCI_XPIPE_FREE_GRANT, 0x10UL, 0UL };
    static const ULONG cut[4] = { XHCI_XPIPE_FREE_GRANT, 2UL, 0x10UL, 0UL };
    ULONG wide;
    ULONG baseNull;
    ULONG enabled;
    ULONG g;
    ULONG says;
    ULONG st;

    for (wide = 0; wide < 2; wide++) {
        for (baseNull = 0; baseNull < 2; baseNull++) {
            for (enabled = 0; enabled < 2; enabled++) {
                for (g = 0; g < 4; g++) {
                    for (says = 0; says < 2; says++) {
                        for (st = 0; st < ST_COUNT; st++) {
                            RunCase(wide, baseNull, enabled, raw[g], cut[g], says, st);
                        }
                    }
                }
            }
        }
    }
    Case = "sweep";
    CHECK(Cases == 512, "every case run");
    CHECK(NotWide == 256, "the records with no entry");
    CHECK(Counted[XHCI_XPIPE_PROMOTE] == 32, "the promotions decided");
    CHECK(Counted[XHCI_XPIPE_PROMOTE_BASE] == 32, "a base handed");
    CHECK(Counted[XHCI_XPIPE_PROMOTE_OFF] == 128, "promotion off");
    CHECK(Counted[XHCI_XPIPE_PROMOTE_GRANT] == 64, "another grant");
    CHECK(PromotedCases == 16 && EndedCases == 8 && HeldCases == 8,
          "the promoted records, ended and held");
}

/* The grant the decision reads is the adapter's own, not the test build's
 * cut: the register-free grant cut to two registers still promotes, and a
 * cut that reads register-free over another grant does not. A decision
 * of none does nothing. */
static VOID TestRawGrant(VOID)
{
    ULONG decision;

    Case = "the raw grant";
    Now = &WNew;
    Setup(&WNew, 1, 1, XHCI_XPIPE_FREE_GRANT, 2UL, ST_PAUSED);
    decision = XhciXferPromoteDecide(&WNew.Core, &WNew.X, NULL);
    CHECK(decision == XHCI_XPIPE_PROMOTE, "the raw grant promotes under a cut");
    Setup(&WNew, 1, 1, 0x10UL, XHCI_XPIPE_FREE_GRANT, ST_PAUSED);
    decision = XhciXferPromoteDecide(&WNew.Core, &WNew.X, NULL);
    CHECK(decision == XHCI_XPIPE_PROMOTE_GRANT, "another raw grant does not");
    Case = "no decision";
    Setup(&WNew, 1, 1, XHCI_XPIPE_FREE_GRANT, XHCI_XPIPE_FREE_GRANT, ST_GONE);
    CHECK(XhciXferPromoteEnd(&WNew.Core, &WNew.X, XHCI_XFER_PROMOTE_NONE, 0) == 0,
          "no decision: nothing to do");
    CHECK(WNew.Locks == 0 && WNew.Core.Xpipe.NoPromoteRun == 0,
          "no decision: nothing counted, the lock not taken");
}

static VOID TestDirectNormal(VOID)
{
    static XHCI_RING ring;
    static XHCI_TRANSFER_QUEUE queue;

    Case = "direct HS bulk";
    Setup(&WNew, 0, 0, 0, 0, ST_PAUSED);
    WNew.Pipe.Paused = 0;
    WNew.Pipe.Ring = &ring;
    WNew.Pipe.Queue = &queue;
    WNew.Core.Hc.PacketAlign = 1;
    Now = &WNew;
    Submits = 0;
    CheckDirect = 1;
    HcdIoMapped(&WNew.Core, &WNew.X, 1);
    CheckDirect = 0;
    CHECK(Submits == 1 && WNew.X.State == HCD_XFER_ON_RING,
          "direct builder publishes one TD");
}

static VOID TestWideStream(ULONG align, ULONG in, ULONG bigRing,
                           ULONG earlyShort, LONG status)
{
    static struct {
        XHCI_TRB Trbs[HCD_WIDE_SCRATCH_TRBS];
        struct _HCD_WIDE_LIST Slice;
    } scratch;
    static XHCI_RING ring;
    static XHCI_TRANSFER_QUEUE queue;

    ULONG first;
    ULONG moved;

    if (!bigRing) {
        Case = "fallback IN stream";
    } else if (status == HCD_USBD_STALL_PID) {
        Case = "aligned IN stream stall";
    } else if (status == HCD_USBD_CANCELED) {
        Case = "aligned IN stream cancel";
    } else if (in) {
        Case = earlyShort ? "aligned IN stream short" : "aligned IN stream full";
    } else {
        Case = align ? "aligned OUT stream" : "disabled wide stream alignment";
    }
    Setup(&WNew, 1, 1, XHCI_XPIPE_FREE_GRANT, XHCI_XPIPE_FREE_GRANT, ST_PAUSED);
    WNew.Pipe.Paused = 0;
    WNew.Pipe.BigRing = bigRing;
    WNew.Pipe.StreamId = 1;
    WNew.Pipe.MaxPacketSize = 1024;
    WNew.Pipe.Ep.MaxBurstSize = 15;
    WNew.Pipe.Ring = &ring;
    WNew.Pipe.Queue = &queue;
    ring.Trbs = bigRing ? XHCI_STREAM_BIG_RING_TRBS : XHCI_POOL_RING_TRBS;
    WNew.Core.Hc.PacketAlign = align;
    WNew.Core.WideScratch = scratch.Trbs;
    WNew.X.In = in;
    WNew.Pipe.EndpointAddress = in ? 0x82 : 0x02;
    WNew.X.Promoted = 1;
    WNew.X.State = HCD_XFER_ON_RING;
    WNew.X.PipeCounted = 0;
    WNew.X.Length = 2UL * 1024 * 1024;
    WNew.X.Cursor.Element = WNew.X.Cursor.Skip = 0;
    XhciXpipeRecInit(&WNew.X.Rec, WNew.X.Length, XHCI_XPIPE_MAP_ALLOCATED);
    CHECK(XhciXpipeAppendRun(WNew.Entry.WideList.List.SgElement,
                            &WNew.Entry.Count, XHCI_XPIPE_WIDE_ELEMENTS,
                            0x400001UL, WNew.X.Length, 0), "wide mapping");
    Now = &WNew;
    WideSubmits = WideBytes = 0;
    CheckWide = 1;
    CHECK(hcdWidePump(&WNew.Core, &WNew.X) == 0, "pump publishes without stopping");
    if (!bigRing) {
        CHECK(WideSubmits == 2 && XhciXpipeOnRing(&WNew.X.Rec) == 2 &&
              WNew.X.Rec.Planned < WNew.X.Length && WNew.Core.Xpipe.Pipelined == 1,
              "fallback IN stream pipelines two TDs");
    } else if (in) {
        first = WNew.X.Rec.TdBytes[0];
        CHECK(WideSubmits == 1 && XhciXpipeOnRing(&WNew.X.Rec) == 1 &&
              first != 0 && first == WNew.X.Rec.Planned && first < WNew.X.Length,
              "IN stream keeps one TD in flight");
        moved = (earlyShort || status != XHCI_USBD_STATUS_SUCCESS) ? 1024UL : first;
        WNew.X.Xfer.BytesTransferred = moved;
        WNew.X.Xfer.UsbdStatus = status;
        if (status == HCD_USBD_CANCELED) {
            HcdIoWideStop(&WNew.Core, &WNew.X, status);
            CHECK(!WNew.X.Rec.Finalized && !OnDone(&WNew) &&
                  XhciXpipeOnRing(&WNew.X.Rec) == 1,
                  "cancel waits for the IN TD on the ring");
            WNew.X.Xfer.UsbdStatus = XHCI_USBD_STATUS_SUCCESS;
        }
        hcdWideRetired(&WNew.Core, &WNew.X, &WNew.X.Xfer,
                       status == HCD_USBD_CANCELED);
        if (status != XHCI_USBD_STATUS_SUCCESS) {
            CHECK(WNew.Core.RefillHead == NULL &&
                  hcdWidePump(&WNew.Core, &WNew.X) == 0 && WideSubmits == 1 &&
                  WNew.X.Rec.Published == 1 && WNew.X.Rec.Planned == first,
                  "ended IN stream submits no second TD");
            CHECK(WNew.X.Rec.Finalized && XhciXpipeOnRing(&WNew.X.Rec) == 0 &&
                  WNew.X.Rec.Committed == moved && OnDone(&WNew),
                  "ended IN stream finishes with the committed count");
            CHECK(XhciXpipeRecStatus(&WNew.X.Rec, 1, HCD_USBD_ERROR_SHORT_TRANSFER,
                                    HCD_USBD_CANCELED) == status,
                  status == HCD_USBD_STALL_PID ? "stall IN stream keeps the stall status"
                                               : "cancel IN stream keeps the cancel status");
        } else if (earlyShort) {
            CHECK(WNew.Core.RefillHead == NULL, "short IN stream queues no refill");
            CHECK(hcdWidePump(&WNew.Core, &WNew.X) == 0 && WideSubmits == 1 &&
                  WNew.X.Rec.Published == 1 && WNew.X.Rec.Planned == first,
                  "short IN stream submits no second TD");
            CHECK(WNew.X.Rec.Finalized && XhciXpipeOnRing(&WNew.X.Rec) == 0 &&
                  WNew.X.Rec.Committed == moved && OnDone(&WNew),
                  "short IN stream finishes with the short count");
            CHECK(XhciXpipeRecStatus(&WNew.X.Rec, 1, HCD_USBD_ERROR_SHORT_TRANSFER,
                                    HCD_USBD_CANCELED) == XHCI_USBD_STATUS_SUCCESS &&
                  XhciXpipeRecStatus(&WNew.X.Rec, 0, HCD_USBD_ERROR_SHORT_TRANSFER,
                                    HCD_USBD_CANCELED) == HCD_USBD_ERROR_SHORT_TRANSFER,
                  "short IN stream reports the status for the short-transfer policy");
        } else {
            CHECK(WNew.Core.RefillHead == &WNew.X, "full IN stream chunk queues a refill");
            HcdIoRefillFlush(&WNew.Core);
            CHECK(WideSubmits == 2 && XhciXpipeOnRing(&WNew.X.Rec) == 1 &&
                  WideBytes == WNew.X.Length && WNew.X.Rec.Planned == WNew.X.Length,
                  "full IN stream chunk publishes the remainder");
        }
        CHECK(WNew.Core.Xpipe.Pipelined == 0, "IN stream does not count as pipelined");
    } else {
        CHECK(WideSubmits == (align ? 2UL : 1UL), "expected number of wide TDs");
        CHECK(WideBytes == WNew.X.Length && WNew.X.Rec.Planned == WNew.X.Length,
              "wide pump publishes the whole URB");
        CHECK(WNew.Core.Xpipe.Pipelined == align, "OUT stream counts pipelining");
    }
    CheckWide = 0;
}

int main(void)
{
    memset(RecPattern, 0x5A, sizeof(RecPattern));
    TestSweep();
    TestRawGrant();
    Case = "the host";
    CHECK(Stray == 0, "nothing else of the host reached");
    CHECK(LockFaults == 0, "the lock taken and let go in pairs, the pass asked unlocked");
    TestDirectNormal();
    TestWideStream(1, 0, 1, 0, XHCI_USBD_STATUS_SUCCESS);
    TestWideStream(0, 0, 1, 0, XHCI_USBD_STATUS_SUCCESS);
    TestWideStream(1, 1, 1, 1, XHCI_USBD_STATUS_SUCCESS);
    TestWideStream(1, 1, 1, 0, XHCI_USBD_STATUS_SUCCESS);
    TestWideStream(1, 1, 0, 0, XHCI_USBD_STATUS_SUCCESS);
    TestWideStream(1, 1, 1, 0, HCD_USBD_STALL_PID);
    TestWideStream(1, 1, 1, 0, HCD_USBD_CANCELED);
    printf("test_xhci_promote: %lu cases (%lu promoted: %lu ended, %lu held); %d failures\n",
           Cases, PromotedCases, EndedCases, HeldCases, Fails);
    return Fails ? 1 : 0;
}
