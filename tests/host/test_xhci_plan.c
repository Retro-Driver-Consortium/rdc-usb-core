/*
 * test_xhci_plan.c - host test of the xHCI core's direct-path chunk plan
 * and wide claim (src/xhci/xhci_xferio.c, hcdPlanChunk and hcdWideClaim;
 * design record 0058, step 2), against the two functions as
 * rdc-usb-windows's rdcu_hcd_io.c held them before the step, copied in
 * as the oracle with the MDL's virtual address and the adapter's grant as
 * arguments. The plan: requests followed through every chunk at page
 * offsets, grants, packet sizes and lengths, a control and an isochronous
 * request refused when they do not fit, a grant of 0, the chunk's map
 * registers as the host's queue now reckons them against the oracle's;
 * every page offset at four grants. The claim: its verdicts and counts,
 * the entry taken, an empty pool and a full one, the lock taken once. The
 * stubs are test_xhci_fill.c's; xhci_xpipe.c, the eligibility, is linked.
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

#define CHECK(cond, what) \
    do { if (!(cond)) { if (Fails < 40) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); } Fails++; } } while (0)

/* ---- The fake host and engine -------------------------------------- */

static XHCI_CORE CoreOld;
static XHCI_CORE CoreNew;
static HCD_PIPE Pipe;
static HCD_WIDE_ENTRY PoolOld[HCD_WIDE_ENTRIES];
static HCD_WIDE_ENTRY PoolNew[HCD_WIDE_ENTRIES];

static ULONG FrameNow;
static ULONG SysReads;
static ULONG TimingSays;
static ULONG SubmitAnswer;
static ULONG Submits;
static ULONG Finalised;
static ULONG Stray;
/* Reached by xhci_xferio.c only for a direct record or a retired one (design record 0061, step 2); no case here reaches them. */
ULONG XhciXferQueueRemove(PXHCI_TRANSFER_QUEUE queue, PXHCI_TRANSFER transfer) { (VOID)queue; (VOID)transfer; Stray++; return 0; }
ULONG XhciPagesToSg(PUSBPORT_SCATTER_GATHER_ELEMENT el, ULONG cap, const RDCU_DEVADDR *pages, ULONG pageCount, ULONG pageOffset, ULONG start, ULONG length)
{
    (VOID)el; (VOID)cap; (VOID)pages; (VOID)pageCount; (VOID)pageOffset; (VOID)start; (VOID)length; Stray++; return 0;
}

/* The controller lock: whose it is, held or not, how often taken, and the
 * faults (another's, taken twice, let go unheld). */
static PXHCI_CORE LockOwner;
static ULONG Held;
static ULONG Locks;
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
ULONG XhciRingCapacity(const XHCI_RING *ring) { return ring->Trbs - 2; }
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
    if (ext != &LockOwner->Hc || Held) {
        LockFaults++;
    }
    Held = 1;
    Locks++;
    *oldIrql = 0;
}
VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql)
{
    (VOID)oldIrql;
    if (ext != &LockOwner->Hc || !Held) {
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


/* ---- The oracle: the host's functions before design record 0058, step 2 */

#define PG 4096UL

/* ADDRESS_AND_SIZE_TO_SPAN_PAGES as the two kits reckon it: from the last
 * byte (the Windows 2000 DDK's form) and from the whole pages and the rest
 * (WDK 7.1's form). For any size but 0 the two agree; the test checks it
 * on every chunk. */
static ULONG SpanLast(ULONG va, ULONG size)
{
    return (size - 1) / PG + (((size - 1) % PG) + (va % PG)) / PG + 1;
}

static ULONG SpanWhole(ULONG va, ULONG size)
{
    return size / PG + ((va % PG) + (size % PG) + PG - 1) / PG;
}

/* hcdPlanChunk as rdcu_hcd_io.c had it, the MDL's virtual address `mdlVa`
 * and the adapter's grant `mapRegisters` given; MapCount into *mapCount. */
static ULONG OldPlan(ULONG mapRegisters, ULONG mdlVa, PHCD_XFER x,
                     PULONG mapCount)
{
    ULONG va;
    ULONG remaining;
    ULONG pageOffset;
    ULONG pages;
    ULONG room;
    ULONG mps;

    remaining = x->Length - x->Offset;
    va = mdlVa + x->Offset;
    pageOffset = va & (PG - 1);
    pages = mapRegisters;
    if (pages > HCD_SG_ELEMENTS) {
        pages = HCD_SG_ELEMENTS;
    }
    if (pages == 0) {
        return 0;
    }
    room = pages * PG - pageOffset;
    if (remaining <= room) {
        x->Chunk = remaining;
    } else {
        if (x->Control || x->Isoch) {
            return 0;
        }
        mps = x->Pipe->MaxPacketSize;
        if (mps == 0 || room < mps) {
            return 0;
        }
        x->Chunk = room - (room % mps);
    }
    *mapCount = SpanLast(va, x->Chunk);
    return 1;
}

/* hcdWideClaim as rdcu_hcd_io.c had it, on the core's state `c`, the MDL
 * given by `mdlNull` and `mdlVa`, the grant by `mapRegisters`. */
static VOID OldClaim(PXHCI_CORE c, ULONG mapRegisters, ULONG mdlNull,
                     ULONG mdlVa, PHCD_XFER x)
{
    PHCD_WIDE_ENTRY w;
    ULONG span;
    ULONG verdict;
    ULONG i;

    if (!c->WideEnabled || mdlNull) {
        return;
    }
    span = SpanLast(mdlVa, x->Length);
    w = NULL;
    for (i = 0; c->WidePool != NULL && i < HCD_WIDE_ENTRIES; i++) {
        if (c->WidePool[i].Owner == NULL) {
            w = &c->WidePool[i];
            break;
        }
    }
    verdict = XhciXpipeEligible(hcdIsData(x), x->In, x->Pipe->StreamId != 0,
                                x->Chunk, x->Length, span, mapRegisters,
                                w != NULL);
    if (verdict == XHCI_XPIPE_ELIG_OK) {
        w->Owner = x;
        w->Count = 0;
        x->Wide = w;
        c->Xpipe.Claimed++;
        c->Xpipe.InUse++;
    } else if (verdict == XHCI_XPIPE_ELIG_SPAN) {
        c->Xpipe.AwaySpan++;
    } else if (verdict == XHCI_XPIPE_ELIG_NO_ENTRY) {
        c->Xpipe.AwayPool++;
    }
}

/* ---- Helpers ------------------------------------------------------- */

#define KIND_BULK   0
#define KIND_CTL    1
#define KIND_ISO    2
#define KIND_INT    3

static VOID Fill(PHCD_XFER x, ULONG kind, ULONG length, ULONG pageOffset)
{
    memset(x, 0, sizeof(*x));
    x->Pipe = &Pipe;
    x->Control = (kind == KIND_CTL) ? 1UL : 0UL;
    x->Isoch = (kind == KIND_ISO) ? 1UL : 0UL;
    x->Length = length;
    x->Offset = 0;
    x->Chunk = 0xC0C0C0C0UL;
    /* As the host's fill writes it: the MDL's first byte's page offset. */
    x->StagePage = pageOffset;
}

static VOID PipeOf(ULONG kind, ULONG mps, ULONG stream)
{
    memset(&Pipe, 0, sizeof(Pipe));
    Pipe.MaxPacketSize = mps;
    Pipe.StreamId = stream;
    Pipe.TransferType = (kind == KIND_CTL) ? XHCI_PIPE_XFER_CONTROL
                      : (kind == KIND_ISO) ? XHCI_PIPE_XFER_ISOCH
                      : (kind == KIND_INT) ? XHCI_PIPE_XFER_INTERRUPT
                      : XHCI_PIPE_XFER_BULK;
}

static ULONG Requests;
static ULONG Chunks;
static ULONG Refused;
static ULONG MaxChunks;

/* One request followed through all its chunks by both, as the fill plans
 * the first and the completion pass each next one after the chunk moved
 * all it asked for. */
static VOID Follow(ULONG grant, ULONG mdlVa, ULONG kind, ULONG mps,
                   ULONG length)
{
    HCD_XFER a;
    HCD_XFER b;
    ULONG ra;
    ULONG rb;
    ULONG mapOld;
    ULONG mapNew;
    ULONG n;

    PipeOf(kind, mps, 0);
    Fill(&a, kind, length, mdlVa & (PG - 1));
    Fill(&b, kind, length, mdlVa & (PG - 1));
    CoreNew.MapGrant = grant;
    Requests++;
    n = 0;
    for (;;) {
        mapOld = 0;
        ra = OldPlan(grant, mdlVa, &a, &mapOld);
        rb = hcdPlanChunk(&CoreNew, &b);
        CHECK(ra == rb, "the plan's verdict the oracle's");
        CHECK(a.Chunk == b.Chunk, "the chunk the oracle's");
        if (ra != rb || a.Chunk != b.Chunk) {
            printf("  grant %lu va %08lX kind %lu mps %lu length %lu offset %lu: %lu/%lu chunk %lu/%lu\n",
                   grant, mdlVa, kind, mps, length, a.Offset, ra, rb, a.Chunk, b.Chunk);
            return;
        }
        if (ra == 0) {
            Refused++;
            break;
        }
        /* The host's queue now reckons the chunk's map registers from the
         * chunk the core chose (rdc-usb-windows's HcdDmaMapQueue), as either
         * kit's macro does. */
        mapNew = SpanWhole(mdlVa + b.Offset, b.Chunk);
        CHECK(mapNew == mapOld && SpanLast(mdlVa + b.Offset, b.Chunk) == mapOld,
              "the chunk's map registers the oracle's, by both kits' forms");
        CHECK(b.Chunk != 0 && b.Chunk <= length - b.Offset, "a chunk within the request");
        CHECK(mapNew <= grant && mapNew <= HCD_SG_ELEMENTS, "within the grant and the SG room");
        Chunks++;
        n++;
        a.Offset += a.Chunk;
        b.Offset += b.Chunk;
        if (b.Offset >= length || b.Control || b.Isoch) {
            break;
        }
    }
    if (n > MaxChunks) {
        MaxChunks = n;
    }
}

/* ---- The cases ----------------------------------------------------- */

static VOID TestPlanSweep(VOID)
{
    static const ULONG offs[] = { 0, 1, 2, 100, 511, 512, 513, 1023, 1024, 2047,
                                  2048, 3071, 3584, 4094, 4095 };
    static const ULONG grants[] = { 0, 1, 2, 3, 4, 7, 8, 16, 17, 31, 32, 33, 64,
                                    255, 0x80001UL };
    static const ULONG mpss[] = { 0, 1, 8, 64, 512, 1023, 1024 };
    static const ULONG lens[] = { 1, 2, 511, 512, 513, 4095, 4096, 4097, 8191,
                                  8192, 8193, 12288, 65535, 65536, 65537,
                                  131071, 131072, 131073, 131584, 262144,
                                  1048576, 1048577, 1049088, 4194304,
                                  16777219 };
    ULONG o;
    ULONG g;
    ULONG m;
    ULONG k;
    ULONG l;

    Case = "the plan, followed through every chunk";
    for (o = 0; o < sizeof(offs) / sizeof(offs[0]); o++) {
        for (g = 0; g < sizeof(grants) / sizeof(grants[0]); g++) {
            for (m = 0; m < sizeof(mpss) / sizeof(mpss[0]); m++) {
                for (k = KIND_BULK; k <= KIND_ISO; k++) {
                    for (l = 0; l < sizeof(lens) / sizeof(lens[0]); l++) {
                        Follow(grants[g], 0x10000000UL + offs[o], k, mpss[m], lens[l]);
                    }
                }
            }
        }
    }
    Case = "the plan, every page offset";
    for (o = 0; o < PG; o++) {
        static const ULONG g4[] = { 1, 2, 32, 33 };
        static const ULONG l6[] = { 1, 4096, 8193, 32UL * 4096, 32UL * 4096 + 1, 1048576 };
        for (g = 0; g < 4; g++) {
            for (l = 0; l < 6; l++) {
                Follow(g4[g], 0x20000000UL + o, KIND_BULK, 512, l6[l]);
                Follow(g4[g], 0x20000000UL + o, KIND_BULK, 1024, l6[l]);
            }
        }
    }
    printf("plan: %lu requests, %lu chunks, %lu refused, at most %lu chunks a request\n",
           Requests, Chunks, Refused, MaxChunks);
}

static VOID TestPlanCases(VOID)
{
    HCD_XFER x;
    static const ULONG want[] = { 7680, 4096, 4096, 4128 };
    ULONG i;

    Case = "a grant of 0";
    PipeOf(KIND_BULK, 512, 0);
    Fill(&x, KIND_BULK, 4096, 0);
    CoreNew.MapGrant = 0;
    CHECK(hcdPlanChunk(&CoreNew, &x) == 0 && x.Chunk == 0xC0C0C0C0UL, "refused, the chunk untouched");

    Case = "a control transfer that does not fit";
    PipeOf(KIND_CTL, 64, 0);
    Fill(&x, KIND_CTL, 8193, 0);
    CoreNew.MapGrant = 2;
    CHECK(hcdPlanChunk(&CoreNew, &x) == 0, "refused: one TD, never split");
    Fill(&x, KIND_CTL, 8192, 0);
    CHECK(hcdPlanChunk(&CoreNew, &x) == 1 && x.Chunk == 8192, "taken whole when it fits");
    Fill(&x, KIND_CTL, 8192, 1);
    CHECK(hcdPlanChunk(&CoreNew, &x) == 0, "refused when its first byte is not on a page");

    Case = "an isochronous transfer that does not fit";
    PipeOf(KIND_ISO, 1024, 0);
    Fill(&x, KIND_ISO, 3UL * 4096, 0);
    CoreNew.MapGrant = 2;
    CHECK(hcdPlanChunk(&CoreNew, &x) == 0, "refused: never split");

    Case = "the SG room's bound";
    PipeOf(KIND_BULK, 512, 0);
    Fill(&x, KIND_BULK, 1048576, 0);
    CoreNew.MapGrant = 0x80001UL;
    CHECK(hcdPlanChunk(&CoreNew, &x) == 1 && x.Chunk == HCD_SG_ELEMENTS * PG, "32 pages at most");

    Case = "a packet that would not fit";
    PipeOf(KIND_BULK, 1024, 0);
    Fill(&x, KIND_BULK, 8192, 3500);
    CoreNew.MapGrant = 1;
    CHECK(hcdPlanChunk(&CoreNew, &x) == 0, "596 bytes of room, a 1024-byte packet: refused");

    Case = "a first byte not on a page, followed";
    PipeOf(KIND_BULK, 512, 0);
    Fill(&x, KIND_BULK, 20000, 100);
    CoreNew.MapGrant = 2;
    for (i = 0; i < 4; i++) {
        CHECK(hcdPlanChunk(&CoreNew, &x) == 1 && x.Chunk == want[i], "the chunk, whole packets but the last");
        x.Offset += x.Chunk;
    }
    CHECK(x.Offset == 20000, "the request moved whole");
    CHECK(Stray == 0, "nothing else of the host reached");
}

/* The claim by both, on two cores alike, and the results compared. */
static ULONG Claims;
static ULONG Verdicts[4];

static VOID ClaimBoth(ULONG enabled, ULONG pool, ULONG owned, ULONG grant,
                      ULONG kind, ULONG in, ULONG stream, ULONG mdlVa,
                      ULONG length)
{
    HCD_XFER a;
    HCD_XFER b;
    ULONG i;
    ULONG mapOld;

    PipeOf(kind, 512, stream);
    Fill(&a, kind, length, mdlVa & (PG - 1));
    Fill(&b, kind, length, mdlVa & (PG - 1));
    a.In = in;
    b.In = in;
    /* The fill's plan first, as the host's fill runs it. */
    CoreNew.MapGrant = grant;
    if (length != 0 && OldPlan(grant, mdlVa, &a, &mapOld) != hcdPlanChunk(&CoreNew, &b)) {
        CHECK(0, "the fill's plan the oracle's");
        return;
    }
    CoreOld.WideEnabled = enabled;
    CoreNew.WideEnabled = enabled;
    CoreOld.WidePool = pool ? PoolOld : NULL;
    CoreNew.WidePool = pool ? PoolNew : NULL;
    memset(&CoreOld.Xpipe, 0, sizeof(CoreOld.Xpipe));
    memset(&CoreNew.Xpipe, 0, sizeof(CoreNew.Xpipe));
    for (i = 0; i < HCD_WIDE_ENTRIES; i++) {
        PoolOld[i].Owner = (i < owned) ? (struct _HCD_XFER *)&Pipe : NULL;
        PoolNew[i].Owner = (i < owned) ? (struct _HCD_XFER *)&Pipe : NULL;
        PoolOld[i].Count = 7;
        PoolNew[i].Count = 7;
    }
    OldClaim(&CoreOld, grant, 0, mdlVa, &a);
    LockOwner = &CoreNew;
    Locks = 0;
    Held = 0;
    hcdWideClaim(&CoreNew, &b);
    Claims++;
    CHECK(CoreOld.Xpipe.Claimed == CoreNew.Xpipe.Claimed &&
          CoreOld.Xpipe.InUse == CoreNew.Xpipe.InUse &&
          CoreOld.Xpipe.AwaySpan == CoreNew.Xpipe.AwaySpan &&
          CoreOld.Xpipe.AwayPool == CoreNew.Xpipe.AwayPool, "the counts the oracle's");
    CHECK((a.Wide == NULL) == (b.Wide == NULL), "claimed as the oracle");
    if (a.Wide != NULL && b.Wide != NULL) {
        CHECK(a.Wide - PoolOld == b.Wide - PoolNew, "the same entry");
        CHECK(b.Wide->Owner == &b && b.Wide->Count == 0, "owned by the record, its count cleared");
    }
    for (i = 0; i < HCD_WIDE_ENTRIES; i++) {
        CHECK((PoolOld[i].Owner == &a) == (PoolNew[i].Owner == &b) &&
              PoolOld[i].Count == PoolNew[i].Count, "the pool the oracle's");
    }
    CHECK(!Held && LockFaults == 0, "the lock let go, and only its own");
    CHECK(Locks == ((enabled && length != 0) ? 1UL : 0UL), "the lock taken once when the claim is judged");
    if (CoreNew.Xpipe.Claimed) {
        Verdicts[0]++;
    } else if (CoreNew.Xpipe.AwaySpan) {
        Verdicts[1]++;
    } else if (CoreNew.Xpipe.AwayPool) {
        Verdicts[2]++;
    } else {
        Verdicts[3]++;
    }
}

static VOID TestClaim(VOID)
{
    static const ULONG offs[] = { 0, 1, 2048, 4095 };
    static const ULONG grants[] = { 0, 1, 32, 255, 256, 511, 512, 513, 514, 4096, 0x80001UL };
    static const ULONG lens[] = { 0, 1, 4096, 65536, 131073, 1048576,
                                  2097152UL - 4096, 2097152UL - 4095, 2097152UL - 1,
                                  2097152UL, 2097153UL, 4194304UL };
    ULONG e;
    ULONG p;
    ULONG o;
    ULONG g;
    ULONG k;
    ULONG d;
    ULONG s;
    ULONG l;

    Case = "the claim against the oracle";
    for (e = 0; e < 2; e++) {
        for (p = 0; p < 4; p++) {
            /* No pool; one free; the first entries owned; all owned. */
            ULONG pool = (p != 0) ? 1UL : 0UL;
            ULONG owned = (p == 1) ? 0UL : (p == 2) ? 5UL : HCD_WIDE_ENTRIES;
            for (o = 0; o < sizeof(offs) / sizeof(offs[0]); o++) {
                for (g = 0; g < sizeof(grants) / sizeof(grants[0]); g++) {
                    for (k = KIND_BULK; k <= KIND_INT; k++) {
                        for (d = 0; d < 2; d++) {
                            for (s = 0; s < 2; s++) {
                                for (l = 0; l < sizeof(lens) / sizeof(lens[0]); l++) {
                                    ClaimBoth(e, pool, owned, grants[g], k, d, s ? 3UL : 0UL,
                                              0x30000000UL + offs[o], lens[l]);
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    printf("claim: %lu claims, %lu taken, %lu turned away by the span, %lu by the pool, %lu not counted\n",
           Claims, Verdicts[0], Verdicts[1], Verdicts[2], Verdicts[3]);
    CHECK(Verdicts[0] != 0 && Verdicts[1] != 0 && Verdicts[2] != 0 && Verdicts[3] != 0,
          "every verdict reached");

    Case = "the span's edge at an offset";
    /* 2 MiB from the page's second byte touches 513 pages: a grant of 512
     * turns it away, 513 takes it. */
    ClaimBoth(1, 1, 0, 512, KIND_BULK, 0, 0, 0x30000001UL, 2097152UL);
    CHECK(CoreNew.Xpipe.AwaySpan == 1 && CoreNew.Xpipe.Claimed == 0, "513 pages over a grant of 512");
    ClaimBoth(1, 1, 0, 513, KIND_BULK, 0, 0, 0x30000001UL, 2097152UL);
    CHECK(CoreNew.Xpipe.Claimed == 1, "513 pages within a grant of 513");
    ClaimBoth(1, 1, 0, 512, KIND_BULK, 0, 0, 0x30000000UL, 2097152UL);
    CHECK(CoreNew.Xpipe.Claimed == 1, "512 pages from the page's first byte");

    Case = "a full pool";
    ClaimBoth(1, 1, HCD_WIDE_ENTRIES, 4096, KIND_BULK, 0, 0, 0x30000000UL, 1048576);
    CHECK(CoreNew.Xpipe.AwayPool == 1 && CoreNew.Xpipe.Claimed == 0, "turned away by the pool");
    ClaimBoth(1, 0, 0, 4096, KIND_BULK, 0, 0, 0x30000000UL, 1048576);
    CHECK(CoreNew.Xpipe.AwayPool == 1, "no pool: turned away by the pool");
    CHECK(Stray == 0, "nothing else of the host reached");
}

/* No hardware or locks in this planner fixture. */
static void TestPacketChunk(void)
{
    HCD_XFER x;
    XHCI_RING Ring;

    memset(&x, 0, sizeof(x));
    memset(&Pipe, 0, sizeof(Pipe));
    Ring.Trbs = 64;
    Pipe.Ring = &Ring;
    Pipe.MaxPacketSize = 512;
    Pipe.Ep.MaxBurstSize = 1;
    x.Pipe = &Pipe;
    x.StagePage = 512;
    x.Length = 32 * PG;
    CoreNew.MapGrant = 32;
    CoreNew.Hc.PacketAlign = 1;
    Case = "normal packet chunk";
    CHECK(hcdPlanChunk(&CoreNew, &x) && x.Chunk == 31 * PG - 512,
          "page cap and packet boundary at the end of the TD");
    x.Offset = x.Chunk;
    CHECK(hcdPlanChunk(&CoreNew, &x) && x.Chunk == PG + 512,
          "final chunk retains the remaining bytes");
    CoreNew.Hc.PacketAlign = 0;
    x.Offset = 0;
    CHECK(hcdPlanChunk(&CoreNew, &x) && x.Chunk == 32 * PG - 512,
          "off retains the old cap and packet boundary");
}

int main(void)
{
    LockOwner = &CoreNew;
    TestPlanSweep();
    TestPlanCases();
    TestClaim();
    TestPacketChunk();
    printf("test_xhci_plan: %d failures\n", Fails);
    return Fails ? 1 : 0;
}
