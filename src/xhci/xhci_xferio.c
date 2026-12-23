/*
 * xhci_xferio.c - the transfer path's pipe engine: a record's start
 * and publication through the transfer engine, the wide entries and
 * refills, a pipe's pause and resume, the cancel marks and the
 * cancelled wait, the retirement onto the done list and the drains
 * of a pipe, a device and the controller at shutdown
 *. The request's
 * dispatch, its claim of a record and its wait for one, its cancel
 * routines, the fill from the client's request (its buffer's map and
 * an isochronous request's packets) and the completion pass are the
 * host's; this file reaches them through xhci_xferio.h. Locks: the
 * controller lock, then the staging lock, never the reverse.
 */

#include "xhci_hw.h"
#include "xhci_xfer.h"
#include "xhci_pipe.h"
#include "xhci_dbg.h"
#include "xhci_stage.h"
#include "xhci_core.h"
#include "xhci_quirkctl.h"
#include "xhci_devev.h"
#include "xhci_staging.h"
#include "xhci_suspedge.h"
#include "xhci_xferio.h"
#include "xhci_cfgqueue.h"
#include "xhci_botctl.h"
#include "xhci_hubctl.h"
#include "xhci_ctl.h"
#include "xhci_pages.h"

/* A bulk data record: what the transfer statistics measure. */
ULONG hcdIsData(PHCD_XFER x)
{
    return !x->Control && !x->Isoch &&
           x->Pipe->TransferType == XHCI_PIPE_XFER_BULK;
}

/* RdcUsbDmaStaging 0 alone (staging plans its own chunks, xhci_staging.c).
 * The next chunk: the pages it may span are bounded by the adapter's grant
 * as the start applied it (MapGrant, the host's to write) and by the SG
 * elements a record carries; a control transfer is one TD and cannot be
 * split, and neither is an isochronous one - its second chunk would reach
 * the ring only after the first retired, a gap in the stream every time.
 * The chunk's first byte's page offset is that of the request's first
 * byte (StagePage, which the host's fill writes) moved by the bytes the
 * earlier chunks took; the chunk's map registers are the host's to reckon
 * when it queues the chunk (design record 0058, step 2, questions 892 to
 * 894). Returns 0 when the remainder cannot be mapped at all. Context: any,
 * no lock held; called by the host's fill and by the completion pass. */
ULONG hcdPlanChunk(PXHCI_CORE hc, PHCD_XFER x)
{
    ULONG remaining;
    ULONG pageOffset;
    ULONG pages;
    ULONG room;
    ULONG mps;
    ULONG cap;

    remaining = x->Length - x->Offset;
    pageOffset = (x->StagePage + x->Offset) & (RDCU_PAGE_SIZE - 1UL);
    pages = hc->MapGrant;
    if (pages > HCD_SG_ELEMENTS) {
        pages = HCD_SG_ELEMENTS;
    }
    if (hc->Hc.PacketAlign && !x->Control && !x->Isoch) {
        cap = XhciXferNormalCap(x->Pipe->Ring);
        if (pages > cap) {
            pages = cap;
        }
    }
    if (pages == 0) {
        return 0;
    }
    room = pages * RDCU_PAGE_SIZE - pageOffset;
    if (remaining <= room) {
        x->Chunk = remaining;
    } else {
        if (x->Control || x->Isoch) {
            return 0;
        }
        /* A chunk that is not the last ends on a packet boundary, or the
         * device would see a short packet inside one URB (USB 2.0 5.8.3). */
        mps = x->Pipe->MaxPacketSize;
        if (mps == 0 || room < mps) {
            return 0;
        }
        x->Chunk = room - (room % mps);
    }
    return 1;
}

/* Whether a request may need several TDs and so owns its pipe from its
 * start: with staging, longer than its pipe's reserve; with
 * RdcUsbDmaStaging 0, its first chunk short of its length. IRQL: any. */
ULONG hcdMulti(PXHCI_CORE hc, PHCD_XFER x)
{
    if (x->Isoch && (x->Pipe->IsoWideRing || HCD_ISO_DEEP(x->Pipe) ||
                     HCD_ISO_NARROW_DIRECT(hc, x))) {
        /* The request publishes one atomic group and has no map chunks. */
        return 0;
    }
    if (hc->Staging) {
        return HcdStageMulti(x);
    }
    return (x->Length != 0 && x->Chunk < x->Length) ? 1UL : 0UL;
}

/* ----------------------------------------------------------------------- */
/* Stage 2: two TDs of one URB on the ring */
/* ----------------------------------------------------------------------- */

VOID hcdChunkPublished(PXHCI_CORE hc, PHCD_PIPE pipe,
                              PHCD_XFER x, const XHCI_XSTAT_STAMP *entered);

/*
 * RdcUsbDmaStaging 0 alone. At the fill: a record that may be pipelined
 * claims a free wide entry; whether it is pipelined is settled by its
 * first mapping. One that the span limits or an empty pool turn away is
 * counted and stays sequential. The request's page span is reckoned from
 * its first byte's page offset (StagePage) and its length; a request of no
 * bytes, which the host's fill never brings here, claims nothing (design
 * record 0058, step 2, question 894). Context: deferred or work, no lock
 * held; it takes the controller lock.
 */
VOID hcdWideClaim(PXHCI_CORE hc, PHCD_XFER x)
{
    PHCD_WIDE_ENTRY w;
    XHCI_LOCK_WORD oldIrql;
    ULONG span;
    ULONG verdict;
    ULONG i;

    if (!hc->WideEnabled || x->Length == 0) {
        return;
    }
    /* The pages the request touches, without the overflow of adding its
     * whole length to its offset. */
    span = x->Length / RDCU_PAGE_SIZE +
           (x->StagePage + x->Length % RDCU_PAGE_SIZE + RDCU_PAGE_SIZE - 1UL) /
               RDCU_PAGE_SIZE;
    w = NULL;
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    for (i = 0; hc->WidePool != NULL && i < HCD_WIDE_ENTRIES; i++) {
        if (hc->WidePool[i].Owner == NULL) {
            w = &hc->WidePool[i];
            break;
        }
    }
    verdict = XhciXpipeEligible(hcdIsData(x), x->In, x->Pipe->StreamId != 0,
                                x->Chunk, x->Length, span, hc->MapGrant,
                                w != NULL);
    if (verdict == XHCI_XPIPE_ELIG_OK) {
        w->Owner = x;
        w->Count = 0;
        x->Wide = w;
        hc->Xpipe.Claimed++;
        hc->Xpipe.InUse++;
    } else if (verdict == XHCI_XPIPE_ELIG_SPAN) {
        hc->Xpipe.AwaySpan++;
    } else if (verdict == XHCI_XPIPE_ELIG_NO_ENTRY) {
        hc->Xpipe.AwayPool++;
    }
    XhciControllerLockRelease(&hc->Hc, oldIrql);
}
/* The entry back: its first mapping did not promote, or the URB ended.
 * Only an entry of this start's pool counts against InUse: one of a pool
 * a fail-closed stop kept (XhciXferWideClose) is not this start's.
 * Controller lock held. */
VOID hcdWideRelease(PXHCI_CORE hc, PHCD_XFER x)
{
    if (x->Wide != NULL) {
        if (hc->WidePool != NULL && x->Wide >= hc->WidePool &&
            x->Wide < hc->WidePool + HCD_WIDE_ENTRIES &&
            hc->Xpipe.InUse != 0) {
            hc->Xpipe.InUse--;
        }
        x->Wide->Owner = NULL;
        x->Wide = NULL;
    }
}

/* A record whose next TD is published after the completion pass's walk
 * (HcdIoRefillFlush), once. Controller lock held. */
static VOID hcdRefillQueue(PXHCI_CORE hc, PHCD_XFER x)
{
    if (!x->RefillQueued) {
        x->RefillQueued = 1;
        x->RefillNext = hc->RefillHead;
        hc->RefillHead = x;
    }
}

/* The endpoint's doorbell after a publication, read under the lock as
 * HcdIoMapped does, and the save state a publication
 * spoils. Controller lock held. */
static VOID hcdWideDoorbell(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    PHCD_PIPE ep;

    ep = (pipe->Parent != NULL) ? pipe->Parent : pipe;
    ep->SeqUsed = 1;
    hc->Counters.TransfersSubmitted++;
    if (XhciTolSavePublish((hc->Hc.Flags & XHCI_EXT_FLAG_INITIALIZED) !=
                           0)) {
        hc->SavePublished = 1;
        hc->Hc.SavedStateValid = 0;
    }
    XhciWriteDoorbell(&hc->Hc, pipe->Device->SlotId,
                      XhciStreamDoorbell(pipe->Dci, pipe->StreamId));
    if (pipe->StreamId != 0) {
        HcdTraceLocked(hc, XHCI_TRACE_K_DOORBELL, pipe->Device->SlotId,
                       pipe->Dci, pipe->StreamId,
                       XhciStreamDoorbell(pipe->Dci, pipe->StreamId), 2);
    }
}

/*
 * A promoted URB on a big
 * stream ring as one TD - the whole URB, whose list is the entry's wide
 * list (offsets from 0), built into the pool's scratch with the engine's
 * cap at 513. A ring with no room holds it while another record's TD is on
 * it, as a refill is held; any other refusal, or no current pool's
 * scratch, is a failure before the ring. Returns the machine's flags.
 * Controller lock held.
 */
XHCI_C_ASSERT(hcd_wide_cap, XHCI_XFER_MAX_WIDE_DATA_TRBS ==
                                 XHCI_XPIPE_WIDE_ELEMENTS);

static ULONG hcdWideBigOne(PXHCI_CORE hc, PHCD_XFER x)
{
    PHCD_PIPE pipe;
    PHCD_WIDE_ENTRY w;
    PUSBPORT_SCATTER_GATHER_LIST sg;
    XHCI_NORMAL_REQUEST nreq;
    XHCI_XSTAT_STAMP entered;
    ULONG answer;
    ULONG i;

    pipe = x->Pipe;
    w = x->Wide;
    HcdTscStamp(&entered);
    if (hc->WideScratch == NULL || w->Count == 0 ||
        w->Count > XHCI_XPIPE_WIDE_ELEMENTS) {
        hc->Xpipe.PreRing++;
        return XhciXpipeRecStop(&x->Rec, XHCI_XPIPE_OUT_PREFAIL,
                                HCD_USBD_INTERNAL_HC_ERROR);
    }
    sg = &w->WideList.List;
    for (i = 0; i < sizeof(*sg) - sizeof(sg->SgElement); i++) {
        ((PUCHAR)sg)[i] = 0;
    }
    sg->SgElementCount = w->Count;
    for (i = 0; i < sizeof(nreq); i++) {
        ((PUCHAR)&nreq)[i] = 0;
    }
    nreq.TransferLength = x->Length;
    nreq.DirectionIn = (pipe->EndpointAddress & 0x80UL) != 0;
    nreq.MaxPacketSize = pipe->MaxPacketSize;
    nreq.MaxBurstSize = pipe->Ep.MaxBurstSize;
    nreq.PacketAlign = hc->Hc.PacketAlign;
    nreq.SgList = sg;
    nreq.MaxDataTrbs = XHCI_XFER_MAX_WIDE_DATA_TRBS;
    nreq.TdSizeForm = XhciTdSizeFormOf(hc->Hc.HcInfo.HciVersion);
    answer = XhciXferSubmitNormal(pipe->Queue, pipe->Ring, &nreq, x->In,
                                  &x->Xfer, x, hc->WideScratch,
                                  HCD_WIDE_SCRATCH_TRBS);
    if (answer == XHCI_XFER_BUSY && pipe->Queue->Count != 0) {
        if (x->RefillHeld != HCD_REFILL_BUSY) {
            x->RefillHeld = HCD_REFILL_BUSY;
            hc->Xpipe.HeldBusy++;
        }
        return 0;
    }
    if (answer != XHCI_XFER_OK) {
        hc->Xpipe.PreRing++;
        return XhciXpipeRecStop(&x->Rec, XHCI_XPIPE_OUT_PREFAIL,
                                HCD_USBD_INTERNAL_HC_ERROR);
    }
    x->RefillHeld = HCD_REFILL_NONE;
    (VOID)XhciXpipeRecPublish(&x->Rec, x->Length);
    hc->Xpipe.Tds++;
    hc->Xpipe.BigTds++;
    if (x->Xfer.DataTrbCount > hc->Xpipe.TdMaxTrbs) {
        hc->Xpipe.TdMaxTrbs = x->Xfer.DataTrbCount;
    }
    switch (x->Xfer.DataTrbCount) {
    case 256:
        hc->Xpipe.Td256++;
        break;
    case 257:
        hc->Xpipe.Td257++;
        break;
    case 512:
        hc->Xpipe.Td512++;
        break;
    case 513:
        hc->Xpipe.Td513++;
        break;
    default:
        break;
    }
    hcdWideDoorbell(hc, pipe);
    hcdChunkPublished(hc, pipe, x, &entered);
    return 0;
}

/*
 * Publish a promoted record's next TDs (points 5 and 6), up to two on
 * the ring. On an IN stream keep only one in flight so a short packet
 * cannot let the controller run into the next TD. Cut each TD from the
 * wide list, copy its elements and hand it to the engine as a chunk.
 * A pause or a successor awaiting retirement holds the refill. A full ring
 * holds it while another record's TD is on it. Device removal or pipe
 * closure stops the record. Any other refusal is a failure before the
 * ring. Returns the machine's flags. Controller lock held.
 */
static ULONG hcdWidePump(PXHCI_CORE hc, PHCD_XFER x)
{
    PHCD_PIPE pipe;
    PHCD_USB_DEVICE dev;
    PHCD_WIDE_ENTRY w;
    PUSBPORT_SCATTER_GATHER_LIST sg;
    PXHCI_TRANSFER t;
    XHCI_NORMAL_REQUEST nreq;
    XHCI_TRB trbs[XHCI_XFER_MAX_CONTROL_TRBS];
    PXHCI_TRB scratch;
    ULONG scratchCount;
    XHCI_XPIPE_CURSOR saved;
    XHCI_XPIPE_TD td;
    XHCI_XSTAT_STAMP entered;
    ULONG flags;
    ULONG answer;
    ULONG slot;
    ULONG i;
    ULONG cap;
    ULONG limit;

    pipe = x->Pipe;
    dev = pipe->Device;
    w = x->Wide;
    flags = 0;
    cap = XHCI_XPIPE_TD_ELEMENTS;
    if (hc->Hc.PacketAlign) {
        if (pipe->BigRing) {
            cap = XHCI_XPIPE_STREAM_ELEMENTS;
        }
        if (cap > XhciXferNormalCap(pipe->Ring)) {
            cap = XhciXferNormalCap(pipe->Ring);
        }
    }
    limit = (x->In && pipe->BigRing) ? 1UL : 2UL;
    while (!x->Rec.NoMore && XhciXpipeOnRing(&x->Rec) < limit &&
           x->Rec.Planned < x->Length) {
        if (dev->Gone || pipe->Closed || x->CancelRequested) {
            flags |= XhciXpipeRecStop(
                &x->Rec, XHCI_XPIPE_OUT_STOP,
                dev->Gone            ? HCD_USBD_DEVICE_GONE
                : x->CancelRequested ? HCD_XFER_CANCEL_STATUS(x)
                                     : HCD_USBD_CANCELED);
            break;
        }
        if (pipe->Paused || pipe->TruncHeld || HCD_DEV_FROZEN(dev)) {
            if (x->RefillHeld != HCD_REFILL_PAUSE) {
                x->RefillHeld = HCD_REFILL_PAUSE;
                hc->Xpipe.HeldPause++;
            }
            break;
        }
        HcdTscStamp(&entered);
        if (pipe->BigRing && x->Rec.Planned == 0 &&
            (!hc->Hc.PacketAlign || w->Count <= cap)) {
            /* The wide list fits in a single TD. */
            flags |= hcdWideBigOne(hc, x);
            break;
        }
        saved = x->Cursor;
        slot = x->Rec.Published & 1UL;
        if (slot == 0) {
            sg = &x->Sg.List;
            t = &x->Xfer;
        } else {
            sg = &w->Sg.List;
            t = &w->Xfer;
        }
        scratch = trbs;
        scratchCount = XHCI_XFER_MAX_CONTROL_TRBS;
        if (pipe->BigRing) {
            if (hc->WideScratch == NULL) {
                hc->Xpipe.PreRing++;
                flags |= XhciXpipeRecStop(&x->Rec, XHCI_XPIPE_OUT_PREFAIL,
                                          HCD_USBD_INTERNAL_HC_ERROR);
                break;
            }
            scratch = hc->WideScratch;
            scratchCount = HCD_WIDE_SCRATCH_TRBS;
            sg = &((struct _HCD_WIDE_LIST *)(scratch + scratchCount))->List;
        }
        for (i = 0; i < sizeof(*sg) - sizeof(sg->SgElement); i++) {
            ((PUCHAR)sg)[i] = 0;
        }
        /* A non-final chunk ends its TD on a packet boundary. The
         * Normal placement planner handles burst alignment at a Link. */
        if (XhciXpipePlan(w->WideList.List.SgElement, w->Count, x->Length,
                          x->Rec.Planned, pipe->MaxPacketSize, cap,
                          &x->Cursor, &td) != XHCI_XPIPE_OK ||
            XhciXpipeBuild(w->WideList.List.SgElement, w->Count, &td, sg,
                           cap) != td.Count) {
            x->Cursor = saved;
            hc->Xpipe.PreRing++;
            flags |= XhciXpipeRecStop(&x->Rec, XHCI_XPIPE_OUT_PREFAIL,
                                      HCD_USBD_INTERNAL_HC_ERROR);
            break;
        }
        for (i = 0; i < sizeof(nreq); i++) {
            ((PUCHAR)&nreq)[i] = 0;
        }
        nreq.TransferLength = td.Bytes;
        nreq.DirectionIn = (pipe->EndpointAddress & 0x80UL) != 0;
        nreq.MaxPacketSize = pipe->MaxPacketSize;
        nreq.MaxBurstSize = pipe->Ep.MaxBurstSize;
        nreq.PacketAlign = hc->Hc.PacketAlign;
        nreq.SgList = sg;
        nreq.MaxDataTrbs = pipe->BigRing ? cap : 0;
        nreq.TdSizeForm = XhciTdSizeFormOf(hc->Hc.HcInfo.HciVersion);
        answer = XhciXferSubmitNormal(pipe->Queue, pipe->Ring, &nreq, x->In,
                                      t, x, scratch, scratchCount);
        if (answer == XHCI_XFER_BUSY && pipe->Queue->Count != 0) {
            /* Only another TD can hold the room; its retirement retries
             * (HcdIoRetired). */
            x->Cursor = saved;
            if (x->RefillHeld != HCD_REFILL_BUSY) {
                x->RefillHeld = HCD_REFILL_BUSY;
                hc->Xpipe.HeldBusy++;
            }
            break;
        }
        if (answer != XHCI_XFER_OK) {
            x->Cursor = saved;
            hc->Xpipe.PreRing++;
            flags |= XhciXpipeRecStop(&x->Rec, XHCI_XPIPE_OUT_PREFAIL,
                                      HCD_USBD_INTERNAL_HC_ERROR);
            break;
        }
        x->RefillHeld = HCD_REFILL_NONE;
        (VOID)XhciXpipeRecPublish(&x->Rec, td.Bytes);
        hc->Xpipe.Tds++;
        if (XhciXpipeOnRing(&x->Rec) == 2 && !x->PipeCounted) {
            x->PipeCounted = 1;
            hc->Xpipe.Pipelined++;
        }
        hcdWideDoorbell(hc, pipe);
        hcdChunkPublished(hc, pipe, x, &entered);
    }
    return flags;
}

/* The publication half, the record on no list: stopped if its device,
 * pipe or IRP went, else its first TDs published; put on the done list if
 * that finalizes it. Returns 1 then. Controller lock held. */
static ULONG hcdWidePublishLocked(PXHCI_CORE hc, PHCD_XFER x)
{
    PHCD_PIPE pipe;
    PHCD_USB_DEVICE dev;
    ULONG flags;

    pipe = x->Pipe;
    dev = pipe->Device;
    x->State = HCD_XFER_ON_RING;
    x->Engine = 1;
    if (dev->Gone || pipe->Closed || x->CancelRequested || hc->ShutLatched) {
        /* Past the shutdown latch nothing is published. */
        flags = XhciXpipeRecStop(
            &x->Rec, XHCI_XPIPE_OUT_STOP,
            dev->Gone            ? HCD_USBD_DEVICE_GONE
            : hc->ShutLatched    ? XHCI_USBD_STATUS_DEV_NOT_RESPONDING
            : x->CancelRequested ? HCD_XFER_CANCEL_STATUS(x)
                                 : HCD_USBD_CANCELED);
    } else {
        flags = hcdWidePump(hc, x);
    }
    if (flags & XHCI_XPIPE_F_FINAL) {
        x->State = HCD_XFER_DONE;
        InsertTailList(&hc->DoneList, &x->Link);
        return 1;
    }
    return 0;
}

/*
 * A promoted record's mapping is in hand (its routine, or a held record's
 * release): its first TDs published, or the record held as any mapped
 * record is - paused, behind an earlier owner, or behind a truncation -
 * or ended when its device, pipe or IRP went meanwhile. The machine is the
 * only one to finalize it. IRQL: <= DISPATCH_LEVEL, no lock held.
 */
static VOID hcdWideMapped(PXHCI_CORE hc, PHCD_XFER x)
{
    PHCD_PIPE pipe;
    PHCD_USB_DEVICE dev;
    XHCI_LOCK_WORD oldIrql;
    ULONG final;

    pipe = x->Pipe;
    dev = pipe->Device;
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    if (!dev->Gone && !pipe->Closed && !x->CancelRequested &&
        !hc->ShutLatched &&
        (pipe->Paused || pipe->TruncHeld || HCD_DEV_FROZEN(dev) ||
         (pipe->Exclusive != NULL && pipe->Exclusive != x &&
          x->Seq > pipe->Exclusive->Seq))) {
        x->State = HCD_XFER_HELD;
        x->Mapped = 1;
        InsertTailList(&pipe->Held, &x->Link);
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        return;
    }
    final = hcdWidePublishLocked(hc, x);
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    if (final) {
        HcdIoDeferred(hc->Host);
    }
}

/*
 * One TD of a promoted record retired, in ring order (point 6): accounted
 * by the machine; an early end with the successor still queued hands it
 * to the thread - the record Truncating, the pipe's CancelPending and the
 * controller's CancelWork set and the thread woken before the lock is
 * dropped - and no ring is edited here; a full TD with bytes left queues
 * the refill for after the walk. Controller lock held.
 */
static VOID hcdWideRetired(PXHCI_CORE hc, PHCD_XFER x, PXHCI_TRANSFER t,
                           ULONG removed)
{
    PHCD_PIPE pipe;
    ULONG flags;

    pipe = x->Pipe;
    flags = XhciXpipeRecRetire(&x->Rec, (t == &x->Xfer) ? 0UL : 1UL,
                               t->BytesTransferred, t->UsbdStatus, removed);
    if (flags & XHCI_XPIPE_F_ORDER) {
        hc->Xpipe.Order++;
    }
    if (flags & XHCI_XPIPE_F_TRUNCATE) {
        if (t->UsbdStatus == XHCI_USBD_STATUS_SUCCESS) {
            hc->Xpipe.EarlyShort++;
        } else if (t->UsbdStatus == XHCI_USBD_STATUS_INTERNAL_HC_ERROR) {
            hc->Xpipe.EarlyVerdict++;
        } else {
            hc->Xpipe.EarlyError++;
        }
        pipe->TruncHeld++;
        if (!pipe->Device->Gone && !pipe->Closed) {
            pipe->CancelPending = 1;
            hc->CancelWork = 1;
            RdcuSvcWakeWork((RDCU_HOST *)hc->Host);
        }
    }
    if ((flags & XHCI_XPIPE_F_TRUNC_END) && pipe->TruncHeld != 0) {
        pipe->TruncHeld--;
    }
    if (flags & XHCI_XPIPE_F_OVERLAP) {
        /* The controller had the next TD: no gap to measure. */
        hc->Xpipe.Overlap++;
    } else if (flags & XHCI_XPIPE_F_REFILL) {
        /* 36.21's gap opens here, as for a chunk. */
        HcdTscStamp(&x->Retire);
        if (pipe->Queue->Count == 0 && !XhciXstatStamped(&pipe->Empty)) {
            pipe->Empty = x->Retire;
        }
    }
    if (flags & XHCI_XPIPE_F_REFILL) {
        hcdRefillQueue(hc, x);
    }
    if (flags & XHCI_XPIPE_F_FINAL) {
        x->State = HCD_XFER_DONE;
        InsertTailList(&hc->DoneList, &x->Link);
    }
}

/*
 * The refills a pass collected, published now that the engine's completed
 * list - whose intrusive Next links a submission would rewrite - has been
 * walked (point 6). A record finalized in the same pass is skipped. Every
 * path that retires TDs calls it before dropping the lock. Controller lock
 * held.
 */
static VOID hcdIsoRetryDrained(PXHCI_CORE hc);

VOID HcdIoRefillFlush(PXHCI_CORE hc)
{
    PHCD_XFER x;
    ULONG before;
    ULONG flags;

    if (hc->IsoDrainRetry && !hc->Hc.IsoDrainPending) {
        hcdIsoRetryDrained(hc);
    }
    while ((x = hc->RefillHead) != NULL) {
        hc->RefillHead = x->RefillNext;
        x->RefillNext = NULL;
        x->RefillQueued = 0;
        if (!x->Promoted || x->Rec.Finalized ||
            x->State != HCD_XFER_ON_RING) {
            continue;
        }
        before = x->Rec.Published;
        flags = hcdWidePump(hc, x);
        if (x->Rec.Published != before) {
            hc->Xpipe.Refills += x->Rec.Published - before;
        }
        if (flags & XHCI_XPIPE_F_FINAL) {
            x->State = HCD_XFER_DONE;
            InsertTailList(&hc->DoneList, &x->Link);
        }
    }
}

/*
 * A cancel, abort, reset or removal reaching a promoted record (point 6):
 * offered to its machine, which latches the status unless an earlier end
 * did and stops further TDs; the TDs on the ring are the thread's to take
 * off (they retire with their stopped progress). A record held mapped
 * leaves its pipe's held list here. Any other record goes to staging's
 * cancel. Controller lock held.
 */
VOID HcdIoWideStop(PXHCI_CORE hc, PHCD_XFER x, LONG usbd)
{
    ULONG flags;

    if (!x->Promoted) {
        /* A record waiting for staging, or for a window to
         * copy out through, leaves its queue for the done list now
         * (xhci_staging.c); the caller runs the deferred work. Nothing with
         * RdcUsbDmaStaging 0. */
        if (hc->Staging) {
            HcdStageCancelLocked(hc, x, usbd);
        }
        return;
    }
    if (x->Rec.Finalized) {
        return;
    }
    if (x->State == HCD_XFER_HELD) {
        RemoveEntryList(&x->Link);
        x->Mapped = 0;
        x->State = HCD_XFER_ON_RING;
    }
    flags = XhciXpipeRecStop(&x->Rec, XHCI_XPIPE_OUT_STOP, usbd);
    if (flags & XHCI_XPIPE_F_FINAL) {
        x->State = HCD_XFER_DONE;
        InsertTailList(&hc->DoneList, &x->Link);
    }
}

/* A held list's walk that took `x` off it (a cancel, a drain): a promoted
 * record goes through its machine, not straight to the done list. Returns
 * 1 when it was one. Controller lock held. */
static ULONG hcdWideHeldEnd(PXHCI_CORE hc, PHCD_XFER x, LONG usbd)
{
    if (!x->Promoted) {
        return 0;
    }
    x->Mapped = 0;
    x->State = HCD_XFER_ON_RING;
    HcdIoWideStop(hc, x, usbd);
    return 1;
}

/* Whether `t` is a TD of a record whose successor the thread is to take
 * off (rdcu_hcd_cfg.c, hcdCfgCancelPipe): once its early end retired, every TD
 * of it still queued is past the boundary. Controller lock held. */
ULONG HcdIoTruncating(PXHCI_TRANSFER t)
{
    PHCD_XFER x;

    x = HcdIoXferOf(t);
    return x->Promoted && x->Rec.Truncating;
}

/* A free record of the pipe claimed for a request, or NULL when every
 * record is out (record 0047, slice 5): its state, its claim's sequence
 * number, its cancel marks cleared, and an isochronous pipe's claim stamp
 * and peak. The caller holds the controller lock across its admission's
 * checks of the pipe and this claim, so nothing can close the pipe or
 * abort its requests between the two, and gives the record its request
 * (its Client, the request's transfer) in the same hold. Controller lock
 * held. */
PHCD_XFER XhciXferClaimLocked(PHCD_PIPE pipe)
{
    PHCD_XFER x;
    ULONG busy;
    ULONG i;
    ULONG j;

    for (i = 0; i < pipe->XferCount; i++) {
        x = &pipe->Xfers[i];
        if (x->State == HCD_XFER_FREE) {
            /* Claimed with its request, so an abort that runs before the
             * rest is filled in still finds and marks it. */
            x->State = HCD_XFER_MAPPING;
            x->CancelRequested = 0;
            x->CancelStatus = 0;
            x->Mapped = 0;
            x->Seq = ++pipe->Seq;
            if (pipe->Iso != NULL) {
                /* The claim's stamp; a waiter taken by the host's
                 * hcdWaitingStart is marked there. */
                HcdTscStamp(&x->IsoClaim);
                x->IsoWaited = 0;
                /* The most out at once, for the iso.recs note. */
                busy = 0;
                for (j = 0; j < pipe->XferCount; j++) {
                    if (pipe->Xfers[j].State != HCD_XFER_FREE) {
                        busy++;
                    }
                }
                if (busy > pipe->IsoRecordsPeak) {
                    pipe->IsoRecordsPeak = busy;
                }
            }
            return x;
        }
    }
    return NULL;
}

/* A transfer that names its own device addresses, Pages or DevAddr (design
 * record 0058, step 6, built with record 0061, section 6): a host of the
 * contract gives one or the other, and the core makes each chunk's list
 * itself, never asking the host's map. rdc-usb-windows's transfers name
 * neither (record 0058, question 895). Context: any; the record not free. */
static ULONG hcdIoDirect(PHCD_XFER x)
{
    return (x->Client->Pages != RDCU_NULL || x->Client->DevAddr != 0) ? 1UL
                                                                       : 0UL;
}

/*
 * A direct record's chunk, Chunk bytes from Offset, planned by hcdPlanChunk
 * (the host's fill for the first chunk, the completion pass for a later
 * one), made into the record's list one element a page, as the host's
 * channel routine makes it from the runs it maps: from the page list by
 * XhciPagesToSg, or from the one contiguous run DevAddr names, cut at page
 * bounds by XhciXpipeAppendRun. Then on as a mapped chunk is. A list that
 * cannot be made (a page list short of the chunk or not aligned, a run
 * past 4 GB) ends the record INTERNAL_HC_ERROR, as a failed map does.
 * Context: deferred or work, no lock held; the record is the caller's.
 */
static VOID hcdIoDirectMap(PXHCI_CORE hc, PHCD_XFER x)
{
    RDCU_XFER *t;
    ULONG n;

    t = x->Client;
    n = 0;
    if (t->Pages != RDCU_NULL) {
        n = XhciPagesToSg(x->Sg.List.SgElement, HCD_SG_ELEMENTS, t->Pages,
                          (ULONG)t->PageCount, (ULONG)t->PageOffset,
                          x->Offset, x->Chunk);
    } else if ((ULONG)t->DevAddr > 0xFFFFFFFFUL - x->Offset ||
               !XhciXpipeAppendRun(x->Sg.List.SgElement, &n, HCD_SG_ELEMENTS,
                                   (ULONG)t->DevAddr + x->Offset, x->Chunk,
                                   0)) {
        n = 0;
    }
    x->Sg.List.SgElementCount = n;
    if (n == 0) {
        x->Status = HCD_USBD_INTERNAL_HC_ERROR;
    }
    HcdIoMapped(hc, x, n != 0 ? 1UL : 0UL);
}

/*
 * The results the isochronous loss fence still holds for a drain between its
 * passes (record 0063, section 14.5) that a pipe's end or a record's own
 * retirement overtakes: `pipe`'s, or the one record `only`. Each leaves the
 * provisional list, the tail repaired, marked lost with its bytes discarded,
 * and goes to the lost records, so the drain's verdict can neither retire it
 * nor hand its bytes on. Controller lock held.
 */
static VOID hcdIsoHeldLose(PXHCI_CORE hc, PHCD_PIPE pipe, PXHCI_TRANSFER only)
{
    PXHCI_TRANSFER t;
    PXHCI_TRANSFER prev;
    PXHCI_TRANSFER *link;

    prev = NULL;
    link = &hc->Hc.IsoDrainHead;
    while ((t = *link) != NULL) {
        if (only != NULL ? t != only : HcdIoXferOf(t)->Pipe != pipe) {
            prev = t;
            link = &t->Next;
            continue;
        }
        *link = t->Next;
        if (hc->Hc.IsoDrainTail == t) {
            hc->Hc.IsoDrainTail = prev;
        }
        t->Flags |= XHCI_XFER_FLAG_ISO_LOST;
        XhciXferIsoFinalise(t);
        t->Next = hc->Hc.IsoLostHead;
        hc->Hc.IsoLostHead = t;
    }
}

/*
 * A record whose transfer names DevAddr, asked to be held after an
 * unproven halt (XhciCtlHoldLocked; record 0061, section 6, the retention
 * of the two kinds): the contract ends such a transfer rather than holding
 * it, so it is retired here in software, once. Marked cancelled first, so
 * that a record still being filled or mapped ends from there
 * (XhciXferStart, HcdIoMapped) and is left to it; one held leaves its
 * pipe's held list as hcdWaitCancelledOne takes it; one on the ring has its
 * TD taken off the engine's queue, the ring itself not touched, since the
 * controller is not proven stopped. Then the cancel's status, DONE and the
 * done list, which its state DONE keeps from happening twice. Controller
 * lock held; the record neither free nor done.
 */
VOID HcdIoRetireLocked(PXHCI_CORE hc, PHCD_XFER x)
{
    LONG usbd;
    PXHCI_TRANSFER *link;

    x->CancelRequested = 1;
    usbd = HCD_XFER_CANCEL_STATUS(x);
    if (x->State == HCD_XFER_MAPPING) {
        return;
    }
    if (x->State == HCD_XFER_HELD) {
        RemoveEntryList(&x->Link);
        if (hcdWideHeldEnd(hc, x, usbd)) {
            return;
        }
    } else if (x->State == HCD_XFER_ON_RING) {
        if (x->Promoted) {
            HcdIoWideStop(hc, x, usbd);
            return;
        }
        if (x->Isoch) {
            /* A retired isochronous TD the fence holds or has turned over
             * to recovery is on neither the engine's queue nor the done
             * list: it leaves the fence's lists here, so it is retired once
             * and its untrusted bytes are not reported. */
            hcdIsoHeldLose(hc, NULL, &x->Xfer);
            for (link = &hc->Hc.IsoLostHead; *link != NULL;
                 link = &(*link)->Next) {
                if (*link == &x->Xfer) {
                    *link = x->Xfer.Next;
                    x->Xfer.Next = NULL;
                    break;
                }
            }
        }
        (VOID)XhciXferQueueRemove(x->Pipe->Queue, &x->Xfer);
        hc->Counters.TransfersCancelled++;
    }
    x->Engine = 0;
    x->Status = usbd;
    x->State = HCD_XFER_DONE;
    InsertTailList(&hc->DoneList, &x->Link);
}

/* A record on its way: an isochronous one into its own share or refused
 * (NO_MEMORY), never queued; any other to staging's admission
 * (rdcu_hcd_stage.c) - one that moves no data too, so it keeps its place in
 * its pipe's order behind an earlier request still waiting. A direct
 * record's chunk is made into its list here, not mapped. IRQL:
 * <= DISPATCH_LEVEL, no lock held. */
VOID hcdIoStart(PXHCI_CORE hc, PHCD_XFER x)
{
    if (HCD_ISO_DEEP(x->Pipe) || !hc->Staging) {
        if (HCD_ISO_WIDE(x) || HCD_ISO_DEEP(x->Pipe) ||
            HCD_ISO_NARROW_DIRECT(hc, x)) {
            /* The packet walker reads the contract DMA source directly. */
            HcdIoMapped(hc, x, 1);
            return;
        }
        /* RdcUsbDmaStaging 0: the map pump. */
        if (x->Length == 0) {
            HcdIoMapped(hc, x, 1);
        } else {
            x->State = HCD_XFER_MAPPING;
            if (hcdIoDirect(x)) {
                hcdIoDirectMap(hc, x);
            } else {
                HcdDmaMapQueue(hc->Host, x);
            }
        }
        return;
    }
    x->State = HCD_XFER_MAPPING;
    if (x->Isoch) {
        if (x->Length == 0 && !HCD_ISO_WIDE(x)) {
            HcdIoMapped(hc, x, 1);
            return;
        }
        if (!HcdStageIsoFill(hc, x)) {
            x->Status = HCD_USBD_NO_MEMORY;
            HcdIoMapped(hc, x, 0);
            return;
        }
        HcdIoMapped(hc, x, 1);
        return;
    }
    HcdStageSubmit(hc, x);
}

/* A client's pipe handle, checked against the device's open pipes - a
 * handle is a pipe's address, and only one the device still holds is
 * dereferenced. NULL is the default pipe. A stream's handle resolves to its
 * pipe once its streams are live, and an endpoint with streams open takes
 * no transfer on its own handle: it has no stream 0 (rdcu_streams.h).
 * Controller lock held. */
PHCD_PIPE hcdPipeFromHandle(PHCD_USB_DEVICE dev, PVOID handle)
{
    PHCD_PIPE pipe;
    ULONG dci;
    ULONG id;

    if (handle == NULL) {
        return &dev->Ep0Pipe;
    }
    for (dci = 2; dci < 32; dci++) {
        pipe = dev->Pipes[dci];
        if (pipe == NULL) {
            continue;
        }
        if ((PVOID)pipe == handle) {
            return pipe->Streams != NULL ? NULL : pipe;
        }
        if (pipe->Streams != NULL && pipe->Streams->Live) {
            for (id = 1; id <= pipe->Streams->Count; id++) {
                if ((PVOID)pipe->Streams->Pipe[id] == handle) {
                    return pipe->Streams->Pipe[id];
                }
            }
        }
    }
    return NULL;
}

/* ----------------------------------------------------------------------- */
/* Isochronous transfers                                                    */
/* ----------------------------------------------------------------------- */

/* How many SIA publications of an explicit StartFrame, and how many
 * first-TD Frame IDs on a controller without CFC, the driver notes as
 * `iso.sia` and `iso.fid1`: the first few say which pipes and why; the
 * rest are the same streams'. */
#define HCD_ISO_SIA_NOTES 4UL

/*
 * The transfer's packets checked (record 0047, slice 2; design record 0063,
 * section 6, question 1317): the contract's packet list, whose owner fills
 * each packet's Length, which is read and never written: a list of at least
 * one packet and at most maxCount, a buffer of at least one byte, each
 * packet's Offset + Length within it and not past the next packet's
 * Offset (a gap between two packets allowed, as on the other cores), each
 * Length at most maxPacket (0: unbounded). Controller lock not needed: the
 * record is the caller's.
 */
static ULONG hcdIsoPackets(RDCU_XFER *t, ULONG bufferLength, ULONG maxCount,
                           ULONG maxPacket)
{
    RDCU_ISO_PACKET *p;
    ULONG count;
    ULONG i;

    p = t->Packets;
    count = t->PacketCount;
    if (p == NULL || count == 0 || count > maxCount ||
        (bufferLength == 0 && maxPacket <= RDCU_PAGE_SIZE)) {
        return XHCI_PIPE_BAD_PARAM;
    }
    for (i = 0; i < count; i++) {
        if (p[i].Offset > bufferLength ||
            p[i].Length > bufferLength - p[i].Offset ||
            (i + 1 < count &&
             p[i + 1].Offset - p[i].Offset < p[i].Length) ||
            (i + 1 < count && p[i + 1].Offset < p[i].Offset)) {
            return XHCI_PIPE_BAD_PARAM;
        }
        if (maxPacket != 0 && p[i].Length > maxPacket) {
            return XHCI_PIPE_BAD_PARAM;
        }
    }
    return XHCI_PIPE_OK;
}

/* A packet's USBD status as the contract's (the completion pass's mapping,
 * rdc-usb-windows's hcdXferRdcuStatus). */
static RDCU_I32 hcdIsoRdcuStatus(LONG status)
{
    switch (status) {
    case XHCI_USBD_STATUS_SUCCESS:
        return RDCU_OK;
    case HCD_USBD_CANCELED:
        return RDCU_E_CANCELLED;
    case HCD_USBD_DEVICE_GONE:
        return RDCU_E_GONE;
    case HCD_USBD_STALL_PID:
        return RDCU_E_STALL;
    case HCD_USBD_ERROR_SHORT_TRANSFER:
        return RDCU_E_SHORT;
    case HCD_USBD_BAD_START_FRAME:
        return RDCU_E_FRAME;
    default:
        return RDCU_E_IO;
    }
}

/* A record's block: the pipe's blocks are IsoBlockBytes apart, sized at
 * its own packet bound. */
PUSBPORT_ISO_TRANSFER hcdIsoBlock(PHCD_XFER x)
{
    if (HCD_ISO_DEEP(x->Pipe)) {
        return &HCD_ISO_RECORD(x)->Block;
    }
    return XhciXferIsoBlockAt(x->Pipe->Iso, (ULONG)(x - x->Pipe->Xfers),
                              x->Pipe->IsoBlockBytes);
}

/* BEI's interval, Linux's AVOID_BEI_INTERVAL_MIN: an unblocked interrupt at
 * least every eighth TD and at each request's end; none below xHCI 1.0. */
#define HCD_ISO_BEI_INTERVAL 8UL

/*
 * The pipe-dependent half of an isochronous request's checks (the host's
 * dispatch has the rest), on the transfer the record carries: no packet
 * above the endpoint's Max ESIT Payload, which the xHC must not be given
 * (4.14.2.1 p.238), and an explicit StartFrame no further ahead than an
 * xHCI Frame ID can name (4.11.2.5 p.199) - 895 frames, narrower than
 * usbdi.h's 1024. The packets' lengths, the owner's, are checked here
 * (hcdIsoPackets). The frame axis is read here, with no lock held, so it is
 * synced before the publish asks XhciFrameIdNow under the lock. Context:
 * deferred or work, no lock held.
 */
LONG hcdIsoAdmit(PXHCI_CORE hc, PHCD_XFER x)
{
    RDCU_XFER *t;
    PHCD_PIPE pipe;
    ULONG now;

    t = x->Client;
    pipe = x->Pipe;
    /* A zero-bandwidth endpoint (wMaxPacketSize 0, Max ESIT Payload 0:
     * xhci_pipe.c, XhciPipeZeroBandwidth) moves nothing, so a request on it
     * is a client error, refused here before any TRB is built - and before
     * the packets' check, whose bound of 0 means "unbounded". The caller
     * stamps every packet and completes the request at the next tick, as
     * for every other isochronous refusal. */
    if (XhciPipeZeroBandwidth(&pipe->Ep)) {
        XHCI_DBG_VALUE("hcd: isoch URB on a zero-bandwidth pipe, DCI",
                       pipe->Dci);
        return HCD_USBD_INVALID_PARAMETER;
    }
    /* The pipe's own packet bound: 62 on a pool ring, up to 128 on a ring
     * page; the host's dispatch checked the larger one before the pipe was
     * known. */
    if (t->PacketCount > pipe->IsoMaxPackets) {
        (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->Hc.IsoRefusalsTooLarge,
                               1);
        return HCD_USBD_INVALID_PARAMETER;
    }
    if (hcdIsoPackets(t, x->Length, pipe->IsoMaxPackets,
                      pipe->Ep.MaxEsitPayload) != XHCI_PIPE_OK) {
        (VOID)RdcuSvcAtomicAdd(
            (volatile RDCU_U32 *)&hc->Hc.IsoRefusalsMalformed, 1);
        return HCD_USBD_INVALID_PARAMETER;
    }
    now = XhciFrameNumber(&hc->Hc);
    XHCI_DBG_VALUE_CHANGED(
        "hcd: isoch URB, packets << 16 | ASAP << 15 | start - now",
        (t->PacketCount << 16) | (x->Asap ? 0x8000UL : 0UL) |
            (x->Asap ? 0UL : ((t->StartFrame - now) & 0x7FFFUL)));
    if (!x->Asap &&
        XhciPipeIsoStartOk(t->StartFrame, now, XHCI_FRAME_ID_WINDOW_END) !=
            XHCI_PIPE_OK) {
        return HCD_USBD_BAD_START_FRAME;
    }
    return XHCI_USBD_STATUS_SUCCESS;
}

/* The physical address of byte `offset` of the mapped chunk, from the SG
 * element holding it; 0 when none does. */
static ULONG hcdSgPa(const USBPORT_SCATTER_GATHER_LIST *sg, ULONG offset,
                     PULONG pa)
{
    const USBPORT_SCATTER_GATHER_ELEMENT *e;
    ULONG i;

    for (i = 0; i < sg->SgElementCount; i++) {
        e = &sg->SgElement[i];
        if (offset >= e->SgOffset &&
            offset - e->SgOffset < e->SgTransferLength) {
            *pa = e->SgPhysicalAddressLo + (offset - e->SgOffset);
            return 1;
        }
    }
    return 0;
}

/* The packet array and tail table must agree at open, fill and publication.
 * Context: any, with the caller's sizing parameters. */
static ULONG hcdIsoPacketBytes(ULONG packets)
{
    return ((ULONG)XHCI_OFFSET_OF(USBPORT_ISO_TRANSFER, Packet) +
            packets * (ULONG)sizeof(USBPORT_ISO_PACKET) + 7UL) & ~7UL;
}

ULONG hcdIsoRunBlockBytes(ULONG packets, ULONG payload, ULONG staged)
{
    ULONG runs;

    if (packets == 0 || packets > XHCI_XFER_MAX_ISO_PAGE_PACKETS ||
        payload <= RDCU_PAGE_SIZE || payload > 0x80000UL) {
        return 0;
    }
    runs = HcdIsoMaxRuns(payload, staged);
    return hcdIsoPacketBytes(packets) +
           packets * (runs > 2 ? runs - 2 : 0) * (ULONG)sizeof(XHCI_ISO_RUN);
}

/* Controller lock held, with the filled record and its packet block. */
static VOID hcdIsoUseRuns(PHCD_XFER x, XHCI_ISO_REQUEST *request)
{
    request->MaxRuns = HcdIsoMaxRuns(x->Pipe->Ep.MaxEsitPayload,
                                    x->Pipe->IsoShareBytes != 0);
    request->OverflowRunCount = x->IsoRunCount;
    if (x->IsoRunCount != 0) {
        request->OverflowRuns = (const XHCI_ISO_RUN *)
            ((PUCHAR)request->Iso + hcdIsoPacketBytes(x->Pipe->IsoMaxPackets));
    }
}

/* The caller owns the record. A packet is read only within its own source
 * extent. A completed table is exposed only after every packet is checked.
 * Context: deferred or work, no lock held. */
static ULONG hcdIsoFillRuns(PHCD_XFER x)
{
    const RDCU_XFER *t;
    PUSBPORT_ISO_TRANSFER blk;
    PUSBPORT_ISO_PACKET p;
    XHCI_ISO_RUN *table;
    XHCI_ISO_RUN *run;
    ULONG i, off, left, packed, used, needed, limit, capacity, staged;
    ULONG pa, piece, window, index, inPage, next, address, len;

    t = x->Client;
    x->IsoRunCount = 0;
    staged = x->Pipe->IsoShareBytes != 0;
    needed = hcdIsoRunBlockBytes(x->Pipe->IsoMaxPackets,
                                x->Pipe->Ep.MaxEsitPayload, staged);
    if (needed == 0 || needed > x->Pipe->IsoBlockBytes ||
        t->Packets == NULL || t->PacketCount == 0 ||
        t->PacketCount > x->Pipe->IsoMaxPackets || x->Pipe->Iso == NULL) {
        return 0;
    }
    blk = hcdIsoBlock(x);
    capacity = hcdIsoPacketBytes(x->Pipe->IsoMaxPackets);
    table = (XHCI_ISO_RUN *)((PUCHAR)blk + capacity);
    capacity = (needed - capacity) / (ULONG)sizeof(*table);
    limit = HcdIsoMaxRuns(x->Pipe->Ep.MaxEsitPayload, staged);
    blk->Signature = USBPORT_ISO_SIGNATURE;
    blk->NumberOfPackets = t->PacketCount;
    blk->SgElementCount = 0;
    blk->Reserved = 0;
    packed = used = 0;
    for (i = 0; i < t->PacketCount; i++) {
        p = &blk->Packet[i];
        for (index = 0; index < sizeof(*p); index++) {
            ((PUCHAR)p)[index] = 0;
        }
        off = t->Packets[i].Offset;
        left = t->Packets[i].Length;
        if (off > x->Length || left > x->Length - off ||
            left > x->Pipe->Ep.MaxEsitPayload) {
            return 0;
        }
        p->Length = left;
        if (left == 0) {
            p->FragmentCount = 1;
            continue;
        }
        if (staged) {
            if (left > x->Pipe->IsoShareBytes - packed ||
                x->StageKind != HCD_STAGE_K_ISO) {
                return 0;
            }
            off = packed;
            packed += left;
        } else if (t->Pages != NULL) {
            if (t->PageOffset >= RDCU_PAGE_SIZE ||
                off > 0xFFFFFFFFUL - t->PageOffset) {
                return 0;
            }
            off += t->PageOffset;
            if (left - 1UL > 0xFFFFFFFFUL - off) {
                return 0;
            }
        }

        address = len = 0;
        p->Reserved0 = used;
        while (left != 0) {
            piece = left;
            if (!staged && t->Pages != NULL) {
                index = off / RDCU_PAGE_SIZE;
                inPage = off & (RDCU_PAGE_SIZE - 1UL);
                if (index >= t->PageCount ||
                    (t->Pages[index] & (RDCU_PAGE_SIZE - 1UL)) != 0) {
                    return 0;
                }
                pa = t->Pages[index] + inPage;
                next = RDCU_PAGE_SIZE - inPage;
                if (piece > next) {
                    piece = next;
                }
            } else {
                pa = staged ? x->StageSegPa[0] : t->DevAddr;
                if ((!staged && pa == 0) || off > 0xFFFFFFFFUL - pa ||
                    left - 1UL > 0xFFFFFFFFUL - pa - off) {
                    return 0;
                }
                pa += off;
            }
            window = 0x10000UL - (pa & 0xFFFFUL);
            if (piece > window) {
                piece = window;
            }
            if (len != 0 && len <= 0xFFFFFFFFUL - address &&
                address + len == pa && (address >> 16) == (pa >> 16)) {
                len += piece;
            } else {
                address = pa;
                len = piece;
                if (p->FragmentCount >= limit) {
                    return 0;
                }
                p->FragmentCount++;
                if (p->FragmentCount > 2) {
                    if (used == capacity) {
                        return 0;
                    }
                    used++;
                }
            }
            if (p->FragmentCount == 1) {
                p->Fragment0AddressLo = address;
                p->Fragment0Length = len;
            } else if (p->FragmentCount == 2) {
                p->Fragment1AddressLo = address;
                p->Fragment1Length = len;
            } else {
                run = &table[used - 1UL];
                run->AddressLo = address;
                run->AddressHi = 0;
                run->Length = len;
            }
            left -= piece;
            if (left != 0) {
                off += piece;
            }
        }
        if (p->FragmentCount <= 2) {
            p->Reserved0 = 0;
        }
    }
    x->IsoRunCount = used;
    return 1;
}

/* Direct narrow DMA can split once at a host page or 64 KiB boundary.
 * Pages supplied by a contract caller must be page-aligned. The record
 * owns its block or indexed chain. Deferred or work context, no lock held. */
static ULONG hcdIsoFillDirect(PHCD_XFER x)
{
    const RDCU_XFER *t;
    PXHCI_ISO_INDEXED record;
    PXHCI_ISO_SLOT entry;
    PUSBPORT_ISO_TRANSFER block;
    PUSBPORT_ISO_PACKET packet;
    USHORT slot;
    ULONG off, page, pa, first, second, len, i;
    ULONG b;

    t = x->Client;
    block = hcdIsoBlock(x);
    record = NULL;
    slot = 0;
    if (HCD_ISO_DEEP(x->Pipe)) {
        record = HCD_ISO_RECORD(x);
        slot = record->Head;
    } else {
        block->Signature = USBPORT_ISO_SIGNATURE;
        block->NumberOfPackets = t->PacketCount;
        block->SgElementCount = 0;
        block->Reserved = 0;
    }
    for (i = 0; i < t->PacketCount; i++) {
        len = t->Packets[i].Length;
        pa = second = 0;
        first = len;
        if (len != 0) {
            off = t->Packets[i].Offset;
            if (t->Pages != NULL) {
                off += t->PageOffset;
                page = off / RDCU_PAGE_SIZE;
                if (page >= t->PageCount ||
                    (t->Pages[page] & (RDCU_PAGE_SIZE - 1UL)) != 0) {
                    return 0;
                }
                pa = t->Pages[page] + (off & (RDCU_PAGE_SIZE - 1UL));
                first = RDCU_PAGE_SIZE - (off & (RDCU_PAGE_SIZE - 1UL));
                if (len > first) {
                    if (page + 1UL >= t->PageCount ||
                        (t->Pages[page + 1UL] & (RDCU_PAGE_SIZE - 1UL)) != 0) {
                        return 0;
                    }
                    second = t->Pages[page + 1UL];
                }
            } else {
                if (t->DevAddr == 0 || off > 0xFFFFFFFFUL - t->DevAddr ||
                    len - 1UL > 0xFFFFFFFFUL - t->DevAddr - off) {
                    return 0;
                }
                pa = t->DevAddr + off;
                first = 0x10000UL - (pa & 0xFFFFUL);
                second = len > first ? pa + first : 0UL;
            }
            if (first > len) {
                first = len;
            }
        }
        if (record != NULL) {
            entry = &record->Slots[slot];
            slot = entry->Next;
            entry->FrameNumber = 0;
            entry->FirstPA = pa;
            entry->SecondPA = second;
            entry->Status = 0;
            entry->Length = (USHORT)len;
            entry->LengthTransferred = 0;
            entry->FirstLength = (USHORT)first;
            continue;
        }
        packet = &block->Packet[i];
        for (b = 0; b < sizeof(*packet); b++) {
            ((PUCHAR)packet)[b] = 0;
        }
        packet->Length = len;
        packet->FragmentCount = 1;
        packet->Fragment0AddressLo = pa;
        packet->Fragment0Length = first;
        if (first < len) {
            packet->Fragment1AddressLo = second;
            packet->Fragment1Length = len - first;
            packet->FragmentCount = 2;
        }
    }
    return 1;
}

/*
 * The record's block from its transfer's packets and its staged share, each
 * packet one or two page-bounded fragments at the client's own offsets in
 * the share: the share is contiguous and its elements are cut at 64 KB
 * lines (xhci_staging.c), which are page bounds, so a fragment never spans
 * two. Rewritten whole each time, so a record held staged is filled again
 * when released. Context: deferred or work.
 */
ULONG hcdIsoFill(PHCD_XFER x)
{
    RDCU_XFER *t;
    PUSBPORT_ISO_TRANSFER blk;
    PUSBPORT_ISO_PACKET p;
    ULONG lengths[2];
    ULONG page;
    ULONG off;
    ULONG pa;
    ULONG n;
    ULONG i;
    ULONG b;

    if (HCD_ISO_DEEP(x->Pipe)) {
        return hcdIsoFillDirect(x);
    }
    if (HCD_ISO_WIDE(x)) {
        return hcdIsoFillRuns(x);
    }
    t = x->Client;
    blk = hcdIsoBlock(x);
    n = t->PacketCount;
    /* With RdcUsbDmaStaging 0 the client's own page offset (the host's fill). */
    page = x->StagePage;
    blk->Signature = USBPORT_ISO_SIGNATURE;
    blk->NumberOfPackets = n;
    blk->SgElementCount = x->Sg.List.SgElementCount;
    blk->Reserved = 0;
    for (i = 0; i < n; i++) {
        p = &blk->Packet[i];
        for (b = 0; b < sizeof(*p); b++) {
            ((PUCHAR)p)[b] = 0;
        }
        /* The packet's place in the share. */
        off = t->Packets[i].Offset - x->StageIsoBase;
        p->Length = t->Packets[i].Length;
        p->FragmentCount = 1;
        if (p->Length == 0) {
            /* One empty TRB (xhci_xfer.c), at an address the chunk owns. */
            if (!hcdSgPa(&x->Sg.List, 0, &pa)) {
                return 0;
            }
            p->Fragment0AddressLo = pa;
            continue;
        }
        p->FragmentCount = XhciPipeIsoFragments(page, off, p->Length,
                                                lengths);
        if (p->FragmentCount == 0 || !hcdSgPa(&x->Sg.List, off, &pa)) {
            return 0;
        }
        p->Fragment0Length = lengths[0];
        p->Fragment0AddressLo = pa;
        if (p->FragmentCount == 2) {
            if (!hcdSgPa(&x->Sg.List, off + lengths[0], &pa)) {
                return 0;
            }
            p->Fragment1Length = lengths[1];
            p->Fragment1AddressLo = pa;
        }
    }
    return 1;
}

/* Attach the record-owned table without changing the frame policy or the
 * loss fence in the publication function. Context: controller lock held. */
static ULONG hcdIsoSubmit(PXHCI_TRANSFER_QUEUE queue, PXHCI_RING ring,
                          XHCI_ISO_REQUEST *request, ULONG direction,
                          PXHCI_TRANSFER transfer, PVOID parameters,
                          PXHCI_TRB scratch, ULONG scratchCount,
                          PXHCI_ISO_LAYOUT layout)
{
    PHCD_XFER x;

    x = (PHCD_XFER)parameters;
    if (HCD_ISO_WIDE(x)) {
        hcdIsoUseRuns(x, request);
    }
    if (request->Direct) {
        return XhciXferSubmitIsoDirect(queue, ring, request, direction,
                                       transfer, parameters, layout);
    }
    return XhciXferSubmitIso(queue, ring, request, direction, transfer,
                             parameters, scratch, scratchCount, layout);
}

/* Scope the adapter to the existing ISO publication function. */
#define XhciXferSubmitIso hcdIsoSubmit
/*
 * Publish an isochronous record. ASAP is always SIA: SIA is "after the last
 * queued TD" by definition, where an explicit Frame ID from an estimate of
 * the stream's position would open a gap or miss a service whenever the
 * estimate is off by one. An explicit StartFrame gets Frame IDs only when
 * the controller has CFC (4.11.2.5 p.200) and the frame axis is congruent;
 * the engine decides the rest, all or nothing. Without CFC, an explicit
 * StartFrame that starts a data flow (HCD_PIPE.IsoFlowFresh) gets a Frame
 * ID on its first TD alone. An explicit StartFrame that can have no Frame
 * ID goes out with SIA rather than being refused: Windows 7's usbaudio.sys
 * gives every URB of an asynchronous stream an explicit StartFrame, and
 * paces its feedback read by that read's completion. The controller's
 * IsoTrbs and IsoTdLengths and the extension's IsoLayout are shared by
 * the isochronous pipes, which the controller lock makes sound. A private
 * ring uses the layout alone, its TDs built straight on the ring. The
 * transfer's StartFrame is written with packet 0's frame as scheduled, for
 * both policies, an explicit start moved to SIA taking the estimate an
 * ASAP start takes (design record 0063, question 1313), which the host
 * gives its request at the end. Controller lock held.
 */
static ULONG hcdIsoPublish(PXHCI_CORE hc, PHCD_PIPE pipe, PHCD_XFER x)
{
    PXHCI_EXTENSION ext;
    RDCU_XFER *t;
    PUSBPORT_ISO_TRANSFER blk;
    XHCI_ISO_REQUEST req;
    ULONG interval;
    ULONG answer;
    ULONG sampled;
    ULONG fresh;
    ULONG plan;
    ULONG start;
    ULONG now;
    ULONG before;
    ULONG i;
    ULONG scratchCount;
    PXHCI_TRB scratch;
    XHCI_XSTAT_STAMP stamp;
    PXHCI_TRANSFER held;

    ext = &hc->Hc;
    if (ext->IsoLossLatched ||
        (ext->IsoDrainPending && !pipe->IsoWideRing)) {
        return XHCI_XFER_BUSY;
    }
    if (ext->IsoDrainPending) {
        /* An empty pipe with no provisional results has all its credits.
         * Other wide pipes retry when an older record completes after ERDP. */
        if (pipe->Queue->Count != 0) {
            return XHCI_XFER_BUSY;
        }
        for (held = ext->IsoDrainHead; held != NULL; held = held->Next) {
            if (HcdIoXferOf(held)->Pipe == pipe) {
                return XHCI_XFER_BUSY;
            }
        }
    }
    t = x->Client;
    blk = hcdIsoBlock(x);
    interval = pipe->Ep.Interval;
    for (i = 0; i < sizeof(req); i++) {
        ((PUCHAR)&req)[i] = 0;
    }
    req.Iso = blk;
    req.DirectionIn = pipe->Ep.DirectionIn;
    req.MaxPacketSize = pipe->Ep.MaxPacketSize;
    req.MaxBurstSize = pipe->Ep.MaxBurstSize;
    req.MaxEsitPayload = pipe->Ep.MaxEsitPayload;
    req.ExtendedTbc = ext->IsoTbcEnabled;
    req.PacketsPerFrame = (interval <= 3UL) ? (8UL >> interval) : 0UL;
    req.Frames.IstFrames = ext->HcInfo.IstFrames;
    req.TdSizeForm = XhciTdSizeFormOf(ext->HcInfo.HciVersion);
    /* The pipe's bound, the controller's scratch, BEI from xHCI 1.0. */
    req.MaxPackets = pipe->IsoMaxPackets;
    req.TdLengths = hc->IsoTdLengths;
    req.WrapPadding = pipe->IsoWideRing;
    scratch = hc->IsoTrbs;
    scratchCount = pipe->IsoWideRing ? XHCI_XFER_MAX_ISO_PAGE_TRBS
                                    : XHCI_ISO_LEGACY_PAGE_RING_TRBS - 2UL;
    if (HCD_ISO_DEEP(pipe)) {
        req.TdLengths = NULL;
        req.Direct = 1;
        req.WrapPadding = pipe->Ep.MaxEsitPayload > 1;
    }
    req.BeiInterval = (ext->HcInfo.HciVersion >= XHCI_HCIVERSION_1_0)
                          ? HCD_ISO_BEI_INTERVAL
                          : 0UL;
    /* The axis sampled in this hold first, with the lap's guard, so that a
     * publication delayed a lap after the admission's reading still sees
     * the frame now (design record 0063, section 5). */
    XhciFrameSample(ext);
    sampled = XhciFrameIdNow(ext, &now);
    if (sampled) {
        req.Frames.CurrentFrame = now;
    } else {
        now = ext->FrameNumber;
    }
    fresh = pipe->IsoFlowFresh;
    XhciXferIsoFramePolicy(&req, x->Asap, ext->HcInfo.Cfc, sampled, fresh,
                           ext->HcInfo.HciVersion);
    if (!x->Asap) {
        start = t->StartFrame;
    } else if (pipe->Queue->Count != 0) {
        start = pipe->IsoNext;
    } else {
        start = now + ext->HcInfo.IstFrames + 1UL;
    }
    for (i = 0; i < blk->NumberOfPackets; i++) {
        XhciIsoPacketStamp(blk, i, start + XhciPipeIsoFrameOf(i, interval));
    }
    /* The engine falls back to SIA for a group whose Frame IDs it cannot
     * use, which moves an explicit StartFrame to the controller's next
     * service. A start the controller cannot be told - no frame sample, a
     * flow already under way on a controller without CFC, a packet cadence
     * the endpoint's Interval does not share, or a packet outside the IST+1
     * to 895 frame window - is published with SIA, as Linux publishes it,
     * and noted. The plan asks the engine's own decision, so the two cannot
     * drift. A start beyond what a Frame ID can name is still refused, by
     * hcdIsoAdmit. */
    plan = XhciXferIsoStartPlan(&req, x->Asap, ext->HcInfo.Cfc, sampled,
                                fresh, ext->HcInfo.HciVersion);
    /* An explicit start the plan moves to Start Isoch ASAP: its packet 0's
     * frame is not the one asked, so the estimate an ASAP start takes is
     * kept for StartFrame and the pipe's next frame (design record 0063,
     * section 4.4, question 1313). */
    if (!x->Asap && plan != XHCI_ISO_START_FRAME_IDS &&
        plan != XHCI_ISO_START_FIRST_FRAME_ID) {
        start = (pipe->Queue->Count != 0)
                    ? pipe->IsoNext
                    : now + ext->HcInfo.IstFrames + 1UL;
    }
    before = XhciRingCapacity(pipe->Ring) - XhciRingFree(pipe->Ring);
    answer = XhciXferSubmitIso(pipe->Queue, pipe->Ring, &req,
                               req.DirectionIn, &x->Xfer, x, scratch,
                               scratchCount,
                               &ext->IsoLayout);
    if (answer == XHCI_XFER_OK) {
        if (hc->IsoWideRings || hc->IsoQueueMs != 0) {
            pipe->IsoPublished = 1;
        }
        /* The stream's timing; the system time is read only when this
         * publication ended the longest gap, through the host (no service
         * of the contract gives a system time). */
        HcdTscStamp(&stamp);
        if (XhciIsoTimingPublish(&pipe->IsoTiming, &x->IsoClaim, &stamp,
                                 x->IsoWaited, before,
                                 XhciRingCapacity(pipe->Ring) -
                                     XhciRingFree(pipe->Ring))) {
            pipe->IsoTiming.GapAt = hcdSysUnitsNow();
        }
        pipe->IsoFlowFresh = XhciXferIsoFlowNext(pipe->IsoFlowFresh,
                                                 XHCI_ISO_FLOW_PUBLISHED, 0);
        t->StartFrame = start;
        pipe->IsoNext = start + XhciPipeIsoFrames(blk->NumberOfPackets,
                                                  interval);
        ext->IsoSubmits++;
        ext->IsoPacketsSubmitted += ext->IsoLayout.TdCount;
        for (i = 0; i < ext->IsoLayout.TdCount; i++) {
            hc->IsoBeiTds += XhciXferIsoBei(i, ext->IsoLayout.TdCount,
                                            req.BeiInterval);
        }
        if (pipe->IsoPageVa != NULL) {
            if (ext->IsoLayout.TrbCount > hc->IsoPageLargestTrbs) {
                hc->IsoPageLargestTrbs = ext->IsoLayout.TrbCount;
            }
            if (ext->IsoLayout.TdCount > hc->IsoPageLargestPackets) {
                hc->IsoPageLargestPackets = ext->IsoLayout.TdCount;
            }
        }
        if (ext->IsoLayout.FrameIdsUsed) {
            ext->IsoSubmitsWithFrameId++;
        }
        if (ext->IsoLayout.CadenceMismatch && req.PacketsPerFrame != 0) {
            ext->IsoCadenceMismatches++;
        }
        if (plan == XHCI_ISO_START_FIRST_FRAME_ID) {
            hc->IsoStartsFirstFrameId++;
            if (hc->IsoStartsFirstFrameId <= HCD_ISO_SIA_NOTES) {
                XhciLogNoteLocked(ext, "iso.fid1",
                                  XhciXferIsoSiaNote(pipe->Device->SlotId,
                                                     pipe->Dci, plan, start,
                                                     now));
            }
        } else if (plan != XHCI_ISO_START_ASAP &&
                   plan != XHCI_ISO_START_FRAME_IDS) {
            hc->IsoStartsSia++;
            if (hc->IsoStartsSia <= HCD_ISO_SIA_NOTES) {
                XhciLogNoteLocked(ext, "iso.sia",
                                  XhciXferIsoSiaNote(pipe->Device->SlotId,
                                                     pipe->Dci, plan, start,
                                                     now));
            }
        }
        if (HCD_ISO_DEEP(pipe)) {
            XhciLogNoteLocked(ext, "iso.deep.pub",
                              (ext->IsoLayout.TrbCount << 16) |
                              ext->IsoLayout.TdCount);
        } else {
            XHCI_DBG_VALUE_CHANGED(
                "hcd: isoch published, TRBs << 16 | Frame IDs << 8 | packets",
                (ext->IsoLayout.TrbCount << 16) |
                    (ext->IsoLayout.FrameIdsUsed << 8) |
                    (ext->IsoLayout.TdCount & 0xFFUL));
        }
    } else if (answer == XHCI_XFER_ISO_TOO_LARGE) {
        ext->IsoRefusalsTooLarge++;
    } else if (answer != XHCI_XFER_BUSY) {
        ext->IsoRefusalsMalformed++;
    }
    return answer;
}
#undef XhciXferSubmitIso

/*
 * An isochronous record's end: the engine's per-packet answers - every
 * packet no event answered stamped first (XhciXferIsoFinalise) - written
 * into the transfer's packets as usbport writes a URB's: DATA_UNDERRUN is
 * a success and not counted as an error, and the bytes are the IN
 * packet's, 0 for OUT. Each packet's exact USBD status is kept in the
 * host's list the transfer names (HCD_XFER_ISO_USBD), which the contract's
 * status cannot carry; the host gives its request both. The request fails
 * only as a whole (CANCELED, DEVICE_GONE) or with every packet failed. A
 * record the ring never had gives every packet its refusal. Returns the
 * request's status, the bytes in *bytesOut. Context: deferred or work, no
 * lock held.
 */
LONG hcdIsoComplete(PHCD_XFER x, ULONG engine, LONG status,
                    PULONG bytesOut)
{
    RDCU_XFER *t;
    PULONG usbd;
    PUSBPORT_ISO_TRANSFER blk;
    PXHCI_ISO_SLOT entry;
    PXHCI_ISO_INDEXED record;
    USHORT slot;
    ULONG bytes;
    LONG s;
    ULONG errors;
    ULONG len;
    ULONG n;
    ULONG i;

    t = x->Client;
    usbd = (PULONG)t->Core[HCD_XFER_ISO_USBD];
    blk = hcdIsoBlock(x);
    n = t->PacketCount;
    if (engine) {
        XhciXferIsoFinalise(&x->Xfer);
    }
    bytes = 0;
    errors = 0;
    record = HCD_ISO_DEEP(x->Pipe) ? HCD_ISO_RECORD(x) : NULL;
    slot = record != NULL ? record->Head : XHCI_ISO_SLOT_END;
    for (i = 0; i < n; i++) {
        entry = NULL;
        if (record != NULL) {
            entry = &record->Slots[slot];
            slot = entry->Next;
        }
        s = status;
        len = 0;
        if (engine) {
            s = entry != NULL ? entry->Status : blk->Packet[i].Status;
            len = entry != NULL ? entry->LengthTransferred
                                : blk->Packet[i].LengthTransferred;
        }
        if (s == XHCI_USBD_STATUS_DATA_UNDERRUN) {
            s = XHCI_USBD_STATUS_SUCCESS;
        }
        if (s != XHCI_USBD_STATUS_SUCCESS) {
            errors++;
        }
        if (entry != NULL) {
            entry->Status = s;
        } else {
            usbd[i] = (ULONG)s;
        }
        t->Packets[i].Status = hcdIsoRdcuStatus(s);
        t->Packets[i].Actual = x->In ? len : 0;
        bytes += len;
    }
    *bytesOut = bytes;
    if (engine && (x->Xfer.Flags & XHCI_XFER_FLAG_ISO_LOST) != 0) {
        return XHCI_USBD_STATUS_INTERNAL_HC_ERROR;
    }
    if (!engine || XhciPipeUsbdIsCancel((ULONG)status) ||
        status == HCD_USBD_DEVICE_GONE) {
        return status;
    }
    return (errors == n) ? HCD_USBD_ISOCH_REQUEST_FAILED
                         : XHCI_USBD_STATUS_SUCCESS;
}

/* A record's staging, wide and refill state cleared for a new request
 * (record 0047, slice 3): the core's part of the host's fill, made before
 * the request is read, as it was. Context: deferred or work; the record is
 * the caller's. */
VOID hcdIoFillReset(PHCD_XFER x)
{
    x->SysVa = NULL;
    x->StageState = HCD_STAGE_S_NONE;
    x->StageKind = HCD_STAGE_K_NONE;
    x->StageCount = 0;
    x->StageEvent = 0;
    x->StageCopied = 0;
    x->StageAbandon = 0;
    x->StageWaited = 0;
    x->StageMapFails = 0;
    x->Wide = NULL;
    x->Promoted = 0;
    x->RefillHeld = HCD_REFILL_NONE;
    x->RefillQueued = 0;
    x->RefillNext = NULL;
    x->Probe = 0;
    x->IsoRunCount = 0;
}

/*
 * A claimed record filled from the transfer it carries (record 0047, slice
 * 3), once the host has written the transfer from its request and held the
 * request's function to its pipe's type, so the type tells a control and an
 * isochronous transfer: the engine's fields, the SETUP bytes, the length,
 * the chunk at zero, the SG list's header cleared, and an isochronous
 * transfer's admission. Returns the USBD status that refuses the request,
 * or success. Context: deferred or work, no lock held; the record is the
 * caller's.
 */
LONG hcdIoFill(PXHCI_CORE hc, PHCD_XFER x)
{
    LONG usbd;
    RDCU_XFER *t;
    ULONG i;

    t = x->Client;
    x->Control = (x->Pipe->TransferType == XHCI_PIPE_XFER_CONTROL) ? 1UL
                                                                   : 0UL;
    x->Isoch = (x->Pipe->TransferType == XHCI_PIPE_XFER_ISOCH) ? 1UL : 0UL;
    x->In = (t->Direction == RDCU_DIR_IN) ? 1UL : 0UL;
    x->Asap = (x->Isoch && t->StartPolicy == RDCU_ISO_ASAP) ? 1UL : 0UL;
    x->ShortOk = (t->Flags & RDCU_XFER_SHORT_OK) != 0 ? 1UL : 0UL;
    if (x->Control) {
        x->Setup.bmRequestType = t->Setup[0];
        x->Setup.bRequest = t->Setup[1];
        x->Setup.wValue = (USHORT)(t->Setup[2] | (t->Setup[3] << 8));
        x->Setup.wIndex = (USHORT)(t->Setup[4] | (t->Setup[5] << 8));
        x->Setup.wLength = (USHORT)(t->Setup[6] | (t->Setup[7] << 8));
    }
    x->Length = (ULONG)t->Length;
    x->Offset = 0;
    x->Chunk = 0;
    x->ChunksPublished = 0;
    XhciXstatClear(&x->Retire);
    XhciXstatClear(&x->MapQueued);
    x->Status = XHCI_USBD_STATUS_SUCCESS;
    x->Engine = 0;
    x->Sg.List.SgElementCount = 0;
    for (i = 0; i < sizeof(x->Sg.List) - sizeof(x->Sg.List.SgElement);
         i++) {
        ((PUCHAR)&x->Sg.List)[i] = 0;
    }
    if (x->Isoch) {
        usbd = hcdIsoAdmit(hc, x);
        if (usbd != XHCI_USBD_STATUS_SUCCESS) {
            return usbd;
        }
    }
    return XHCI_USBD_STATUS_SUCCESS;
}

/*
 * A staged request's bounds (record 0047, slice 3), after the host has
 * taken its buffer: an isochronous request longer, from packet 0's offset,
 * than its record's share is refused, as one the map registers could not
 * cover was; a control data stage is at most 64 KiB by its wLength and
 * fits a slab, and one claiming more is refused. The share's start is the
 * first packet's offset. On a refusal the client's address is dropped; the
 * host drops its MDL. Returns the USBD status that refuses the request, or
 * success. Context: deferred or work, no lock held; the record is the
 * caller's.
 */
LONG hcdIoFillStaged(PXHCI_CORE hc, PHCD_XFER x)
{
    if (x->Control && x->Length > XHCI_STAGE_SLAB) {
        /* Longer than any wLength: never staged, as one longer than the
         * map grant was never mapped. */
        (VOID)RdcuSvcAtomicAdd(
            (volatile RDCU_U32 *)&hc->Counters.UrbsMalformed, 1);
        x->SysVa = NULL;
        return HCD_USBD_INVALID_PARAMETER;
    }
    x->StageIsoBase = 0;
    if (HCD_ISO_WIDE(x)) {
        /* HcdStageIsoFill checks the packed byte count at staging admission. */
        return XHCI_USBD_STATUS_SUCCESS;
    }
    if (x->Isoch) {
        /* Packet 0's offset: the share holds the packets from there
         * (xhci_staging.c, HcdStageIsoFill); hcdIsoAdmit has checked every
         * offset within the buffer and in order. */
        x->StageIsoBase = x->Client->Packets[0].Offset;
    }
    if (x->Isoch && (x->StageIsoBase > x->Length ||
                     x->Length - x->StageIsoBase > x->Pipe->IsoShareBytes)) {
        (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->IsoStageRefused, 1);
        (VOID)RdcuSvcAtomicAdd(
            (volatile RDCU_U32 *)&hc->Hc.IsoRefusalsTooLarge, 1);
        x->SysVa = NULL;
        return HCD_USBD_NO_MEMORY;
    }
    return XHCI_USBD_STATUS_SUCCESS;
}

/*
 * A filled record started (record 0047, slice 5), its request's cancel
 * routine armed by the host first. A request that may be split into chunks
 * - longer than its pipe's reserve (HcdStageMulti) - owns the pipe from its
 * start, and a request started while another owns it waits here unstaged,
 * on the pipe's Held list: it holds no staging the owner's next chunk may
 * need, and it cannot land between two of the owner's chunks.
 * HcdIoPipeRelease starts it. Context: deferred or work, no lock held.
 */
VOID XhciXferStart(PXHCI_CORE hc, PHCD_XFER x)
{
    PHCD_PIPE pipe;
    PHCD_USB_DEVICE dev;
    XHCI_LOCK_WORD oldIrql;

    pipe = x->Pipe;
    dev = pipe->Device;
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    if (x->CancelRequested || pipe->Closed || dev->Gone || hc->ShutLatched) {
        /* Cancelled, or its pipe or device going, while it was being
         * filled in: it completes now and is never held, so no drain the
         * thread has already passed can miss it. Past the shutdown latch
         * the same, as not responding: no D0 comes to serve it. */
        x->Engine = 0;
        x->Status = dev->Gone          ? HCD_USBD_DEVICE_GONE
                    : hc->ShutLatched  ? XHCI_USBD_STATUS_DEV_NOT_RESPONDING
                    : x->CancelRequested ? HCD_XFER_CANCEL_STATUS(x)
                                       : HCD_USBD_CANCELED;
        x->State = HCD_XFER_DONE;
        InsertTailList(&hc->DoneList, &x->Link);
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        HcdIoDeferred(hc->Host);
        return;
    }
    if (pipe->Exclusive != NULL || pipe->Paused || HCD_DEV_FROZEN(dev)) {
        /* Held unmapped: behind the pipe's owner, or while the thread has
         * it paused - holding no map registers either way, so an abort's
         * cancelled work never waits for registers a held request keeps.
         * A frozen device's too: no doorbell for it, its teardown completes
         * what it holds. */
        x->State = HCD_XFER_HELD;
        InsertTailList(&pipe->Held, &x->Link);
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        return;
    }
    if (hcdMulti(hc, x)) {
        pipe->Exclusive = x;
    }
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    hcdIoStart(hc, x);
}

/*
 * A bulk data chunk is on the ring and its doorbell rung. Counted,
 * and the gap's two parts closed: from its URB's previous chunk's
 * retirement, and from the moment software found this ring empty with a
 * URB unfinished. `entered` is HcdIoMapped's own stamp, so its time to
 * here is the publication's processor cost. Controller lock held.
 */
VOID hcdChunkPublished(PXHCI_CORE hc, PHCD_PIPE pipe,
                              PHCD_XFER x, const XHCI_XSTAT_STAMP *entered)
{
    PXHCI_XSTAT s;
    XHCI_XSTAT_STAMP now;

    s = &hc->Xstat;
    HcdTscStamp(&now);
    x->ChunksPublished++;
    s->Chunks++;
    (VOID)XhciXstatInterval(&s->Gap, &s->Discarded, &s->Crossed, &x->Retire,
                            &now);
    XhciXstatClear(&x->Retire);
    (VOID)XhciXstatInterval(&s->Map, &s->Discarded, &s->Crossed,
                            &x->MapQueued, entered);
    XhciXstatClear(&x->MapQueued);
    (VOID)XhciXstatInterval(&s->Empty, &s->Discarded, &s->Crossed,
                            &pipe->Empty, &now);
    XhciXstatClear(&pipe->Empty);
    (VOID)XhciXstatInterval(&s->Publish, &s->Discarded, &s->Crossed, entered,
                            &now);
}

/* Commit a successfully built TD. Controller lock held. */
static VOID hcdMappedPublished(PXHCI_CORE hc, PHCD_XFER x,
                               const XHCI_XSTAT_STAMP *entered)
{
    PHCD_PIPE pipe = x->Pipe;
    PHCD_PIPE ep = pipe->Parent != NULL ? pipe->Parent : pipe;
    ULONG slot;
    ULONG dci;

    x->State = HCD_XFER_ON_RING;
    x->Engine = 1;
    if (hc->Staging) {
        HcdStagePublishedLocked(hc, x);
    }
    /* The device's sequence moves from here. */
    ep->SeqUsed = 1;
    hc->Counters.TransfersSubmitted++;
    /* On a controller not initialized - suspended, or resuming before
     * Run/Stop - the TD lands on a ring a saved image may describe and
     * its doorbell is dropped: no image is committed or restored over
     * it, and the resume's reinitialization completes it instead
     * (XhciSlotSaveCommit, XhciSlotSaveSpoiled). */
    if (XhciTolSavePublish(
            (hc->Hc.Flags & XHCI_EXT_FLAG_INITIALIZED) != 0)) {
        hc->SavePublished = 1;
        hc->Hc.SavedStateValid = 0;
    }
    /* The doorbell under the lock: once it is released the thread may
     * pause and stop the endpoint, and a doorbell rung after that
     * would restart it under the thread's edit (batch (c)). A doorbell
     * is one register write. */
    slot = pipe->Device->SlotId;
    dci = XhciStreamDoorbell(pipe->Dci, pipe->StreamId);
    XhciWriteDoorbell(&hc->Hc, slot, dci);
    if (pipe->StreamId != 0) {
        HcdTraceLocked(hc, XHCI_TRACE_K_DOORBELL, slot, pipe->Dci,
                       pipe->StreamId, dci, 3);
    }
    if (hcdIsData(x)) {
        hcdChunkPublished(hc, pipe, x, entered);
    }
}

/* A clean ERDP publication can unblock the first deep group on a pipe.
 * Its mapped packet chain is already filled. Controller lock held. */
static VOID hcdIsoRetryDrained(PXHCI_CORE hc)
{
    PHCD_USB_DEVICE dev;
    PHCD_PIPE pipe;
    PHCD_XFER x;
    ULONG slot;
    ULONG dci;
    ULONG answer;
    XHCI_XSTAT_STAMP entered;

    hc->IsoDrainRetry = 0;
    if (hc->Hc.IsoLossLatched || hc->Hc.ControllerFailed ||
        hc->Hc.RemovedLatch || hc->ShutLatched) {
        return;
    }
    for (slot = 1; slot <= XHCI_MAX_SLOTS; slot++) {
        dev = hc->SlotDevice[slot];
        if (dev == NULL || dev->Gone || HCD_DEV_FROZEN(dev)) {
            continue;
        }
        for (dci = 2; dci < 32; dci++) {
            pipe = dev->Pipes[dci];
            if (pipe == NULL || !pipe->RingWait || !HCD_ISO_DEEP(pipe) ||
                pipe->Queue->Count != 0 || pipe->Closed || pipe->Paused ||
                pipe->TruncHeld) {
                continue;
            }
            pipe->RingWait = 0;
            while (!IsListEmpty(&pipe->Held)) {
                x = CONTAINING_RECORD(pipe->Held.Flink, HCD_XFER, Link);
                if (!x->Mapped || x->CancelRequested) {
                    break;
                }
                HcdTscStamp(&entered);
                answer = hcdIsoPublish(hc, pipe, x);
                if (answer == XHCI_XFER_BUSY) {
                    pipe->RingWait = 1;
                    break;
                }
                RemoveEntryList(&x->Link);
                x->Mapped = 0;
                if (answer == XHCI_XFER_OK) {
                    hcdMappedPublished(hc, x, &entered);
                } else {
                    x->Status = (answer == XHCI_XFER_ISO_MALFORMED ||
                                 answer == XHCI_XFER_ISO_TOO_LARGE)
                                    ? HCD_USBD_INVALID_PARAMETER
                                    : HCD_USBD_INTERNAL_HC_ERROR;
                    x->Engine = 0;
                    x->State = HCD_XFER_DONE;
                    InsertTailList(&hc->DoneList, &x->Link);
                }
            }
        }
    }
}

/*
 * A record whose chunk is mapped (or needs no mapping): publish it through
 * the engine and ring the doorbell, or, when the mapping failed, the device
 * has gone, the pipe closed, the IRP was cancelled or the ring refused it,
 * put it straight on the done list. Called from the map pump's execution
 * routine, from HcdIoSubmit, or for a held record from HcdIoPipeRelease.
 *
 * Two gates hold a record mapped but unpublished, on the pipe's Held list
 * (batch (c)): the thread has the
 * pipe Paused while it stops or edits the endpoint, and a request split into
 * chunks owns the pipe (Exclusive) until its last chunk ends, so no other
 * request's TD lands between two of its chunks. The doorbell's slot and DCI
 * are read under the lock: once it is released the record may complete and
 * its pipe be freed.
 *
 * IRQL: <= DISPATCH_LEVEL, no lock held.
 */
VOID HcdIoMapped(PXHCI_CORE hc, PHCD_XFER x, ULONG ok)
{
    PHCD_PIPE pipe;
    PHCD_USB_DEVICE dev;
    XHCI_CONTROL_REQUEST creq;
    XHCI_NORMAL_REQUEST nreq;
    XHCI_TRB trbs[XHCI_XFER_MAX_CONTROL_TRBS];
    XHCI_LOCK_WORD oldIrql;
    ULONG answer;
    ULONG padded;
    ULONG i;
    XHCI_XSTAT_STAMP entered;

    if (x->Promoted) {
        hcdWideMapped(hc, x);
        return;
    }
    HcdTscStamp(&entered);
    pipe = x->Pipe;
    dev = pipe->Device;
    answer = XHCI_XFER_BAD_PARAM;
    if (ok && x->Isoch &&
        !(HCD_ISO_NARROW_DIRECT(hc, x) ? hcdIsoFillDirect(x) : hcdIsoFill(x))) {
        ok = 0;
        x->Status = HCD_USBD_INVALID_PARAMETER;
    }
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    /* A record whose first mapping did not promote is sequential
     * for the rest of its life; its entry goes back. */
    hcdWideRelease(hc, x);
    if (ok && !dev->Gone && !pipe->Closed && !x->CancelRequested &&
        !hc->ShutLatched &&
        (pipe->Paused || pipe->TruncHeld || HCD_DEV_FROZEN(dev) ||
         (pipe->Exclusive != NULL && pipe->Exclusive != x &&
          x->Seq > pipe->Exclusive->Seq) ||
         (x->Isoch && pipe->RingWait &&
          (pipe->Queue->Count != 0 ||
           (HCD_ISO_DEEP(pipe) && hc->Hc.IsoDrainPending))))) {
        /* Held mapped: the thread has the pipe paused, or a request
         * submitted before this one owns it, or an earlier isochronous
         * request waits for ring room. A request submitted before the
         * owner is not held - it goes first, as it was asked first. */
        x->State = HCD_XFER_HELD;
        x->Mapped = 1;
        InsertTailList(&pipe->Held, &x->Link);
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        return;
    }
    /* Past the shutdown latch neither held nor published. */
    if (ok && !dev->Gone && !pipe->Closed && !x->CancelRequested &&
        !hc->ShutLatched) {
        if (x->Control) {
            for (i = 0; i < sizeof(creq); i++) {
                ((PUCHAR)&creq)[i] = 0;
            }
            creq.Setup = x->Setup;
            creq.TransferLength = x->Chunk;
            creq.TransferFlagsIn = x->In;
            creq.MaxPacketSize = dev->Mps0;
            creq.SgList = &x->Sg.List;
            creq.TdSizeForm = XhciTdSizeFormOf(hc->Hc.HcInfo.HciVersion);
            /* The control link's no-op, RdcUsbXhciControlLinkNoOp. */
            answer = XhciXferSubmitControlEx(pipe->Queue, pipe->Ring, &creq,
                                             &x->Xfer, x, trbs,
                                             XHCI_XFER_MAX_CONTROL_TRBS,
                                             HcdQuirkLinkNoOp(hc, dev),
                                             &padded);
            HcdQuirkLinkPadded(&hc->Hc, padded);
        } else if (x->Isoch) {
            answer = hcdIsoPublish(hc, pipe, x);
        } else {
            for (i = 0; i < sizeof(nreq); i++) {
                ((PUCHAR)&nreq)[i] = 0;
            }
            nreq.TransferLength = x->Chunk;
            nreq.DirectionIn = (pipe->EndpointAddress & 0x80UL) != 0;
            nreq.MaxPacketSize = pipe->MaxPacketSize;
            nreq.MaxBurstSize = pipe->Ep.MaxBurstSize;
            nreq.PacketAlign = hc->Hc.PacketAlign;
            nreq.SgList = &x->Sg.List;
            nreq.TdSizeForm = XhciTdSizeFormOf(hc->Hc.HcInfo.HciVersion);
            answer = XhciXferSubmitNormal(pipe->Queue, pipe->Ring, &nreq,
                                          x->In, &x->Xfer, x, trbs,
                                          XHCI_XFER_MAX_CONTROL_TRBS);
        }
    }
    if (answer == XHCI_XFER_OK) {
        hcdMappedPublished(hc, x, &entered);
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        return;
    }
    if (answer == XHCI_XFER_BUSY && x->Isoch &&
        (pipe->Queue->Count != 0 || pipe->IsoWideRing ||
         (HCD_ISO_DEEP(pipe) && hc->Hc.IsoDrainPending))) {
        /* Retry mapped, after a group completes or the drain clears. */
        if (HCD_ISO_DEEP(pipe) && hc->Hc.IsoDrainPending) {
            hc->IsoDrainRetry = 1;
        }
        pipe->RingWait = 1;
        x->State = HCD_XFER_HELD;
        x->Mapped = 1;
        InsertTailList(&pipe->Held, &x->Link);
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        return;
    }
    if (x->Status == XHCI_USBD_STATUS_SUCCESS) {
        x->Status = dev->Gone      ? HCD_USBD_DEVICE_GONE
                    : x->CancelRequested ? HCD_XFER_CANCEL_STATUS(x)
                    : pipe->Closed ? HCD_USBD_CANCELED
                    : hc->ShutLatched ? XHCI_USBD_STATUS_DEV_NOT_RESPONDING
                    : answer == XHCI_XFER_BUSY ? HCD_USBD_ERROR_BUSY
                    : (answer == XHCI_XFER_ISO_MALFORMED ||
                       answer == XHCI_XFER_ISO_TOO_LARGE)
                        ? HCD_USBD_INVALID_PARAMETER
                        : HCD_USBD_INTERNAL_HC_ERROR;
    }
    x->Engine = 0;
    x->State = HCD_XFER_DONE;
    InsertTailList(&hc->DoneList, &x->Link);
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    HcdIoDeferred(hc->Host);
}

/*
 * Give the held records of a pipe their turn, in submission order, once
 * the thread is not pausing it. A record held mapped goes back through
 * HcdIoMapped's gate; the owner of the pipe always passes (it can be held
 * mapped while paused, and nothing else would release it), and so does
 * any record submitted before it. A record held unmapped
 * waits for no owner: the first one starts, taking the pipe if it is split
 * into chunks, and the walk stops there. IRQL: <= DISPATCH_LEVEL, no lock
 * held.
 */
VOID HcdIoPipeRelease(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    LIST_ENTRY mine;
    PLIST_ENTRY entry;
    PLIST_ENTRY next;
    PHCD_XFER owner;
    PHCD_XFER x;
    XHCI_LOCK_WORD oldIrql;
    ULONG done;
    ULONG more;

    done = 0;
again:
    InitializeListHead(&mine);
    more = 0;
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    if (!pipe->Paused && !pipe->TruncHeld) {
        /* The owner's refill a pause held. */
        owner = pipe->Exclusive;
        if (owner != NULL && owner->Promoted &&
            owner->RefillHeld == HCD_REFILL_PAUSE &&
            owner->State == HCD_XFER_ON_RING) {
            hcdRefillQueue(hc, owner);
            HcdIoRefillFlush(hc);
            done = 1;
        }
        for (entry = pipe->Held.Flink; entry != &pipe->Held; entry = next) {
            next = entry->Flink;
            x = CONTAINING_RECORD(entry, HCD_XFER, Link);
            owner = pipe->Exclusive;
            if (x->Promoted) {
                /* A promoted record held mapped is published here,
                 * in this hold of the lock: once it leaves the held list
                 * it is the machine's, and a cancel may finalize it the
                 * moment the lock is dropped.
                 * Records listed before it go first, as the walk orders
                 * every record: it stays held until they are published,
                 * and the walk runs again. */
                if (!IsListEmpty(&mine)) {
                    more = 1;
                    break;
                }
                RemoveEntryList(entry);
                x->Mapped = 0;
                x->State = HCD_XFER_ON_RING;
                hcdWidePublishLocked(hc, x);
                done = 1;
                continue;
            }
            if (x->Mapped) {
                if (owner != NULL && x != owner && x->Seq > owner->Seq) {
                    continue;
                }
            } else {
                if (owner != NULL) {
                    continue;
                }
                if (hcdMulti(hc, x)) {
                    pipe->Exclusive = x;
                }
            }
            RemoveEntryList(entry);
            InsertTailList(&mine, entry);
        }
    }
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    if (done) {
        HcdIoDeferred(hc->Host);
    }
    while (!IsListEmpty(&mine)) {
        entry = RemoveHeadList(&mine);
        x = CONTAINING_RECORD(entry, HCD_XFER, Link);
        if (x->Mapped) {
            x->Mapped = 0;
            HcdIoMapped(hc, x, 1);
        } else {
            hcdIoStart(hc, x);
        }
    }
    if (more) {
        goto again;
    }
}

/* Stream `id` of an endpoint pipe with streams open, or NULL. The thread
 * alone sets and clears Streams, so on the thread it may be walked without
 * the lock; anywhere else, under it. */
PHCD_PIPE hcdStreamAt(PHCD_PIPE pipe, ULONG id)
{
    if (pipe->Streams == NULL || id == 0 || id > pipe->Streams->Count) {
        return NULL;
    }
    return pipe->Streams->Pipe[id];
}

/*
 * The thread's gate around a stop or an edit of the endpoint (rdcu_hcd_cfg.c):
 * Pause holds every record that reaches HcdIoMapped meanwhile; Resume lets
 * them go. IRQL: <= DISPATCH_LEVEL.
 *
 * On an endpoint with streams open, these two and the cancel, drain and
 * wait operations below reach every stream's pipe as well: what
 * the thread does to an endpoint it does to all of it, since a Stop
 * Endpoint stops every stream. On a stream's own pipe they reach that
 * stream alone.
 */
VOID HcdIoPipePause(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    PHCD_PIPE p;
    XHCI_LOCK_WORD oldIrql;
    ULONG id;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    pipe->Paused++;
    for (id = 1; (p = hcdStreamAt(pipe, id)) != NULL; id++) {
        p->Paused++;
    }
    XhciControllerLockRelease(&hc->Hc, oldIrql);
}

/* Pause's own work for a caller
 * already holding the controller lock - the debt's one reference, taken in
 * the hold that withholds a stream's command. */
VOID HcdIoPipePauseLocked(PHCD_PIPE pipe)
{
    PHCD_PIPE p;
    ULONG id;

    pipe->Paused++;
    for (id = 1; (p = hcdStreamAt(pipe, id)) != NULL; id++) {
        p->Paused++;
    }
}

/* hcd.h. */
static ULONG hcdIoPipeIdleLocked(PHCD_PIPE pipe)
{
    ULONG i;

    if (pipe == NULL) {
        return 1;
    }
    if (HcdPipeWaiting(pipe)) {
        return 0;
    }
    for (i = 0; i < pipe->XferCount; i++) {
        if (pipe->Xfers[i].State != HCD_XFER_FREE) {
            return 0;
        }
    }
    return 1;
}

ULONG HcdIoDeviceIdleLocked(PHCD_USB_DEVICE dev)
{
    ULONG dci;

    if (!hcdIoPipeIdleLocked(&dev->Ep0Pipe)) {
        return 0;
    }
    for (dci = 2; dci < 32; dci++) {
        if (!hcdIoPipeIdleLocked(dev->Pipes[dci])) {
            return 0;
        }
    }
    return 1;
}

VOID HcdIoPipeUnpauseLocked(PHCD_PIPE pipe)
{
    PHCD_PIPE p;
    ULONG id;

    if (pipe->Paused != 0) {
        pipe->Paused--;
    }
    for (id = 1; (p = hcdStreamAt(pipe, id)) != NULL; id++) {
        if (p->Paused != 0) {
            p->Paused--;
        }
    }
}

VOID HcdIoPipeResume(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    PHCD_PIPE p;
    XHCI_LOCK_WORD oldIrql;
    ULONG id;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    if (pipe->Paused != 0) {
        pipe->Paused--;
    }
    for (id = 1; (p = hcdStreamAt(pipe, id)) != NULL; id++) {
        if (p->Paused != 0) {
            p->Paused--;
        }
    }
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    HcdIoPipeRelease(hc, pipe);
    for (id = 1; (p = hcdStreamAt(pipe, id)) != NULL; id++) {
        HcdIoPipeRelease(hc, p);
    }
}

/*
 * Mark every record a request holds on the pipe as cancelled, wherever it
 * is - in the map pump, held, or on the ring - and send the held ones to the
 * done list now (the ring's are the caller's to take off once the endpoint
 * is stopped). Returns how many were marked. Controller lock NOT held.
 */
static ULONG hcdCancelAllOne(PXHCI_CORE hc, PHCD_PIPE pipe, LONG usbd)
{
    ULONG contained;
    PHCD_XFER x;
    PLIST_ENTRY entry;
    LIST_ENTRY waiting;
    XHCI_LOCK_WORD oldIrql;
    ULONG marked;
    ULONG i;

    marked = 0;
    InitializeListHead(&waiting);
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    /* The waiting IRPs were submitted before the abort, so they go with
     * it; an IRP submitted after it may take a record or wait. */
    hcdWaitingFlush(pipe, &waiting);
    for (i = 0; i < pipe->XferCount; i++) {
        x = &pipe->Xfers[i];
        if (x->State != HCD_XFER_FREE && x->Client != NULL) {
            x->CancelRequested = 1;
            /* The operation's own status, not CANCELED: an abort for a
             * fault drains with an error every record must report -
             * promoted, held, waiting, or still in the map pump, which
             * completes it with this when it comes out (hcdGo,
             * HcdIoMapped). */
            x->CancelStatus = usbd;
            HcdIoWideStop(hc, x, usbd);
            marked++;
        }
    }
    while (!IsListEmpty(&pipe->Held)) {
        entry = RemoveHeadList(&pipe->Held);
        x = CONTAINING_RECORD(entry, HCD_XFER, Link);
        if (hcdWideHeldEnd(hc, x, usbd)) {
            continue;
        }
        x->Engine = 0;
        x->Status = usbd;
        x->State = HCD_XFER_DONE;
        InsertTailList(&hc->DoneList, &x->Link);
    }
    contained = hc->Hc.Tol.Unreadable != 0 ? 1UL : 0UL;
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    hcdWaitingRefuse(&waiting, pipe->Device, usbd, contained);
    HcdIoDeferred(hc->Host);
    return marked;
}

/*
 * Mark every record a request holds on the pipe - and on each of its
 * streams - as cancelled, wherever it is, and move nothing: the caller
 * drains them (HcdIoDrainPipe) and then settles the marked ones
 * (HcdIoPipeWaitCancelled). The mark is what keeps a record still in the
 * map pump from being held mapped afterwards: HcdIoMapped completes a
 * marked record instead of putting it on Held, where the endpoint's resume
 * would publish it onto a ring the drain just emptied. The
 * waiting IRPs leave in the same hold of the
 * lock and complete with `usbd` once it is released: otherwise a marked
 * record could finish meanwhile and be handed one of them, unmarked
 * (hcdRecordRelease), past the cutoff the mark draws. Returns how many
 * were marked.
 * Controller lock NOT held.
 */
ULONG HcdIoPipeMarkAll(PXHCI_CORE hc, PHCD_PIPE pipe, LONG usbd)
{
    ULONG contained;
    LIST_ENTRY waiting;
    PHCD_PIPE p;
    PHCD_XFER x;
    XHCI_LOCK_WORD oldIrql;
    ULONG marked;
    ULONG id;
    ULONG i;

    marked = 0;
    InitializeListHead(&waiting);
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    for (id = 0, p = pipe; p != NULL; p = hcdStreamAt(pipe, ++id)) {
        hcdWaitingFlush(p, &waiting);
        for (i = 0; i < p->XferCount; i++) {
            x = &p->Xfers[i];
            if (x->State != HCD_XFER_FREE && x->Client != NULL) {
                x->CancelRequested = 1;
                x->CancelStatus = usbd;
                HcdIoWideStop(hc, x, usbd);
                marked++;
            }
        }
    }
    contained = hc->Hc.Tol.Unreadable != 0 ? 1UL : 0UL;
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    hcdWaitingRefuse(&waiting, pipe->Device, usbd, contained);
    /* What staging's cancel moved (HcdIoWideStop). */
    HcdIoDeferred(hc->Host);
    return marked;
}

ULONG HcdIoPipeCancelAll(PXHCI_CORE hc, PHCD_PIPE pipe, LONG usbd)
{
    PHCD_PIPE p;
    ULONG marked;
    ULONG id;

    marked = hcdCancelAllOne(hc, pipe, usbd);
    for (id = 1; (p = hcdStreamAt(pipe, id)) != NULL; id++) {
        marked += hcdCancelAllOne(hc, p, usbd);
    }
    return marked;
}

/*
 * A record of a function PDO that is stopping or being removed marked as
 * its own cancel routine would mark it (record 0047, slice 7): the host
 * asks which records' requests are its PDO's, by the request their
 * transfer names (Client's Context), and marks each through this, as
 * HcdIoPipeMarkAll marks every record of a pipe; the thread then takes the
 * marked ones off the pipe with the survivors kept. Context: any the
 * controller lock is taken in; the controller lock held; the record not
 * free.
 */
VOID XhciXferMarkLocked(PXHCI_CORE hc, PHCD_XFER x)
{
    x->CancelRequested = 1;
    x->Pipe->CancelPending = 1;
    HcdIoWideStop(hc, x, HCD_XFER_CANCEL_STATUS(x));
}

/* Until no record of the pipe is still marked cancelled - each clears its
 * mark when it completes. A record in the map pump completes as CANCELED
 * through HcdIoMapped. With `rounds`, at most that many 1 ms waits, shared
 * by the caller across pipes: 0 when the budget ran out with
 * a record still marked, else 1. IRQL: PASSIVE_LEVEL. */
static ULONG hcdWaitCancelledOne(PXHCI_CORE hc, PHCD_PIPE pipe,
                                 PULONG rounds)
{
    PLIST_ENTRY entry;
    PLIST_ENTRY next;
    PHCD_XFER x;
    XHCI_LOCK_WORD oldIrql;
    ULONG busy;
    ULONG i;

    for (;;) {
        /* A cancelled record that reached the held list after the drain
         * completes from here - the pipe is paused, so nothing else would
         * release it. */
        XhciControllerLockAcquire(&hc->Hc, &oldIrql);
        for (entry = pipe->Held.Flink; entry != &pipe->Held; entry = next) {
            next = entry->Flink;
            x = CONTAINING_RECORD(entry, HCD_XFER, Link);
            if (x->CancelRequested) {
                RemoveEntryList(entry);
                if (hcdWideHeldEnd(hc, x, HCD_XFER_CANCEL_STATUS(x))) {
                    continue;
                }
                x->Engine = 0;
                x->Status = HCD_XFER_CANCEL_STATUS(x);
                x->State = HCD_XFER_DONE;
                InsertTailList(&hc->DoneList, &x->Link);
            }
        }
        /* A record the core holds (XhciCtlHoldLocked) is settled, not
         * busy: it is never freed, the completion pass skipping it, so a
         * hold made while this waits (an unproven halt of a stop beside
         * it) would keep the wait from ending (design record 0061,
         * section 6, the hardware part). Read in the same hold, under the
         * lock the hold is made under. */
        busy = 0;
        for (i = 0; i < pipe->XferCount; i++) {
            if (pipe->Xfers[i].State != HCD_XFER_FREE &&
                pipe->Xfers[i].CancelRequested &&
                !XhciCtlKeptLocked(&pipe->Xfers[i])) {
                busy = 1;
            }
        }
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        if (!busy) {
            break;
        }
        if (rounds != NULL) {
            if (*rounds == 0) {
                return 0;
            }
            (*rounds)--;
        }
        HcdIoWaitTick(hc->Host);
        HcdIoDeferred(hc->Host);
    }
    return 1;
}

VOID HcdIoPipeWaitCancelled(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    PHCD_PIPE p;
    ULONG id;

    (VOID)hcdWaitCancelledOne(hc, pipe, NULL);
    for (id = 1; (p = hcdStreamAt(pipe, id)) != NULL; id++) {
        (VOID)hcdWaitCancelledOne(hc, p, NULL);
    }
}

/* As HcdIoPipeWaitCancelled,
 * within a budget of *rounds 1 ms waits the caller shares across the
 * pipes it settles - a cancelled record still mapping can wait for map
 * registers another device holds, whose own recovery this thread would
 * never reach. Returns 0, the records still marked, when the budget ran
 * out. IRQL: PASSIVE_LEVEL. */
ULONG HcdIoPipeWaitCancelledFor(PXHCI_CORE hc, PHCD_PIPE pipe,
                                PULONG rounds)
{
    PHCD_PIPE p;
    ULONG id;

    if (!hcdWaitCancelledOne(hc, pipe, rounds)) {
        return 0;
    }
    for (id = 1; (p = hcdStreamAt(pipe, id)) != NULL; id++) {
        if (!hcdWaitCancelledOne(hc, p, rounds)) {
            return 0;
        }
    }
    return 1;
}

/* ----------------------------------------------------------------------- */
/* Completion                                                               */
/* ----------------------------------------------------------------------- */

/* The engine retired one of the URB path's records (rdcu_hcd_dev.c, from the
 * event DPC or a settle), or (`removed`) software took it off the queue
 * (the cancel walk, a drain). Controller lock held. */
static VOID hcdIoRetire(PXHCI_CORE hc, PXHCI_TRANSFER t, ULONG removed)
{
    PHCD_XFER x;
    PHCD_XFER owner;

    x = HcdIoXferOf(t);
    if (x->Promoted) {
        hcdWideRetired(hc, x, t, removed);
        return;
    }
    /* Retired by its Transfer Event, or taken off; an IN taken
     * off while the controller may still be mastering copies nothing
     * (rdcu_hcd_stage.c, hcdStageCopyOut). */
    x->StageEvent = removed ? 0UL : 1UL;
    /* A refill the ring had no room for waits for another TD of the
     * pipe to leave it. */
    owner = x->Pipe->Exclusive;
    if (owner != NULL && owner != x && owner->Promoted &&
        owner->RefillHeld == HCD_REFILL_BUSY) {
        hcdRefillQueue(hc, owner);
    }
    x->State = HCD_XFER_DONE;
    InsertTailList(&hc->DoneList, &x->Link);
    /* A bulk chunk that moved all it asked for with more of its URB
     * still to go opens the gap here, as software handles the completion;
     * if the ring now holds nothing, so does the software-empty interval.
     * The URB may yet end instead (cancelled, gone): HcdIoDeferred closes
     * both unrecorded then. */
    if (x->Engine && hcdIsData(x) &&
        x->Xfer.UsbdStatus == XHCI_USBD_STATUS_SUCCESS &&
        x->Xfer.BytesTransferred >= x->Chunk &&
        x->Offset + x->Chunk < x->Length) {
        HcdTscStamp(&x->Retire);
        if (x->Pipe->Queue->Count == 0 &&
            !XhciXstatStamped(&x->Pipe->Empty)) {
            x->Pipe->Empty = x->Retire;
        }
    }
}

VOID HcdIoRetired(PXHCI_CORE hc, PXHCI_TRANSFER t)
{
    hcdIoRetire(hc, t, 0);
}

VOID HcdIoRemoved(PXHCI_CORE hc, PXHCI_TRANSFER t)
{
    hcdIoRetire(hc, t, 1);
}

/* What withholds a doorbell on this pipe: the thread pausing, stopping or
 * editing it, a close, a halt or a stream's fault, a drain or a cancel owed,
 * a truncated record's successor waiting to be taken off, a diverted
 * Transaction Error whose retry is still to be decided (the controller has
 * halted the endpoint though no halt flag is set yet). */
static ULONG hcdIoRingWithheld(const HCD_PIPE *p)
{
    return (p->Paused != 0 || p->Closed || p->Halted || p->StreamFault ||
            p->DrainPending || p->CancelPending || p->TruncHeld != 0 ||
            (p->Queue != NULL && p->Queue->RetryWanted != 0))
               ? 1UL : 0UL;
}

/*
 * The endpoint's doorbell rung again after a completion when another TD is
 * already on the ring (design record 0070, section 5). WINUSB 1.4 rings it
 * because some controllers look at the next queued transfer only after a
 * doorbell; a completion publishes nothing here, so on such a controller a
 * TD queued behind the one that completed waits for the next publication.
 * Bulk and interrupt pipes and their streams, as WINUSB 1.4 rings it; a
 * control or isochronous pipe is left (the underrun's doorbell is the
 * isochronous one, hcdIsoEvent).
 *
 * Rung only where the submit would ring (HcdIoMapped): under the controller
 * lock, which the caller holds, so the thread cannot pause or stop the
 * endpoint between the gates and the write; and only when nothing withholds
 * it, since a doorbell on an endpoint the thread is pausing, stopping or
 * editing would restart it under that edit, and one on a halted endpoint
 * would be rung for a ring no TD of which will run before the recovery.
 * The gates are the submit's and the isochronous underrun's, with a halt
 * and a stream's fault: the completion owes no recovery; the pipe and, for
 * a stream, its endpoint are open, not paused, not halted, owe no drain or
 * cancel and hold no truncated successor; no stream of the endpoint is
 * halted, faulted or waiting on a retry (a halt stops every stream); the
 * device is not gone or
 * frozen; the controller has not failed, is not recorded removed by the
 * host (RemovedLatch, which XhciWriteDoorbell reads too: read here so that
 * the answer and the stream's trace stay true), is not shutting down and is
 * running. A doorbell on a running endpoint with work queued only asks it
 * to look again (xHCI 1.2, 4.7). Returns 1 when it rang.
 *
 * IRQL: DISPATCH_LEVEL, controller lock held.
 */
ULONG HcdIoRingAgainLocked(PXHCI_CORE hc, PHCD_PIPE pipe,
                           const XHCI_XFER_EVENT_RESULT *result)
{
    PHCD_USB_DEVICE dev;
    PHCD_PIPE ep;
    PHCD_PIPE p;
    ULONG value;
    ULONG id;

    if (result->Action != XHCI_XFER_ACTION_COMPLETE || result->Fatal ||
        result->NeedsRecovery || result->RefusedRetire ||
        (pipe->TransferType != XHCI_PIPE_XFER_BULK &&
         pipe->TransferType != XHCI_PIPE_XFER_INTERRUPT) ||
        pipe->Queue == NULL || pipe->Queue->Count == 0) {
        return 0;
    }
    dev = pipe->Device;
    ep = (pipe->Parent != NULL) ? pipe->Parent : pipe;
    if (dev->Gone || HCD_DEV_FROZEN(dev) || hc->ShutLatched ||
        hc->Hc.ControllerFailed || hc->Hc.RemovedLatch ||
        (hc->Hc.Flags & (XHCI_EXT_FLAG_INITIALIZED | XHCI_EXT_FLAG_RUNNING)) !=
            (XHCI_EXT_FLAG_INITIALIZED | XHCI_EXT_FLAG_RUNNING) ||
        hcdIoRingWithheld(pipe) || hcdIoRingWithheld(ep)) {
        return 0;
    }
    for (id = 1; (p = hcdStreamAt(ep, id)) != NULL; id++) {
        if (p->Halted || p->StreamFault || p->DrainPending ||
            (p->Queue != NULL && p->Queue->RetryWanted != 0)) {
            return 0;
        }
    }
    value = XhciStreamDoorbell(pipe->Dci, pipe->StreamId);
    XhciWriteDoorbell(&hc->Hc, dev->SlotId, value);
    if (pipe->StreamId != 0) {
        HcdTraceLocked(hc, XHCI_TRACE_K_DOORBELL, dev->SlotId, pipe->Dci,
                       pipe->StreamId, value, 4);
    }
    return 1;
}

/* ----------------------------------------------------------------------- */
/* The completion pass (record 0047, slice 6)                               */
/* ----------------------------------------------------------------------- */

/*
 * The contract's status of a transfer the engine ended with a USBD status
 * (rdc-usb-windows's executor note, section 12.4, the core's end); the
 * USBD status itself rides in the transfer's Core[1] for the host's finer
 * report. Context: any.
 */
static RDCU_STATUS hcdXferRdcuStatus(LONG status)
{
    switch (status) {
    case XHCI_USBD_STATUS_SUCCESS:
        return RDCU_OK;
    case HCD_USBD_CANCELED:
        return RDCU_E_CANCELLED;
    case HCD_USBD_DEVICE_GONE:
        return RDCU_E_GONE;
    case HCD_USBD_STALL_PID:
        return RDCU_E_STALL;
    case HCD_USBD_ERROR_SHORT_TRANSFER:
        return RDCU_E_SHORT;
    case HCD_USBD_BAD_START_FRAME:
        return RDCU_E_FRAME;
    default:
        return RDCU_E_IO;
    }
}

/*
 * Everything on the done list: an IN's bytes copied out and the chunk's
 * staging given back (HcdStageComplete; a copy-out that could not map
 * waits there and comes back later), then the next chunk of a bulk or
 * interrupt transfer that moved all it asked for started, or the transfer
 * ended: its status and bytes written into the transfer the record
 * carries, the host's ending step asked (HcdIoXferEnding), the record
 * released under the lock (HcdIoRecordReleaseLocked), the transfer's
 * callback called with a copy taken before the release, then the host
 * told for the device's reference and the request the record went to
 * (HcdIoReleased). A record the core holds (XhciCtlHoldLocked) is taken
 * off the list and left. Context: deferred or work, no lock held; never
 * at the same time as a kept notice of the controller, which the host's
 * serialization of its passes gives.
 */
VOID XhciXferDonePass(PXHCI_CORE hc)
{
    PLIST_ENTRY entry;
    PHCD_XFER x;
    PHCD_USB_DEVICE dev;
    XHCI_LOCK_WORD oldIrql;
    LONG status;
    ULONG handed;
    RDCU_XFER ended;
    ULONG bytes;
    ULONG more;
    ULONG release;
    ULONG engine;
    ULONG isData;
    ULONG pieceOk;
    ULONG piece;
    ULONG rest;
    ULONG staged;
    ULONG contained;
    XHCI_XSTAT_STAMP entered;
    XHCI_XSTAT_STAMP done;

    /* The bytes this pass has copied out (HcdStageComplete's bound). */
    staged = 0;
    for (;;) {
        XhciControllerLockAcquire(&hc->Hc, &oldIrql);
        if (IsListEmpty(&hc->DoneList)) {
            XhciControllerLockRelease(&hc->Hc, oldIrql);
            break;
        }
        entry = RemoveHeadList(&hc->DoneList);
        /* A record the core holds (XhciCtlHoldLocked) is the core's for
         * the rest of the run: taken off the list and left, never ended
         * here, so a transfer is either told kept or completed, decided
         * under this lock. */
        if (XhciCtlKeptLocked(CONTAINING_RECORD(entry, HCD_XFER, Link))) {
            XhciControllerLockRelease(&hc->Hc, oldIrql);
            continue;
        }
        /* The containment as of this record's taking, under the lock it is
         * set under. The containment's drain puts its records here after
         * it set it, so each of them reads it; a record taken before it is
         * a departure's, and is decided as one even if the controller is
         * contained by the time it reaches its hold. */
        contained = hc->Hc.Tol.Unreadable != 0 ? 1UL : 0UL;
        XhciControllerLockRelease(&hc->Hc, oldIrql);

        x = CONTAINING_RECORD(entry, HCD_XFER, Link);
        HcdTscStamp(&entered);
        pieceOk = 0;
        piece = 0;
        dev = x->Pipe->Device;
        if (!hc->Staging) {
            /* Staging off: the chunk's map registers back; a direct
             * record's chunk mapped none. */
            if (!hcdIoDirect(x)) {
                HcdDmaUnmap(hc->Host, x);
            }
        } else if (!HcdStageComplete(hc, x, &staged)) {
            continue;
        }
        engine = x->Engine;
        if (engine) {
            status = x->Xfer.UsbdStatus;
            bytes = x->Xfer.BytesTransferred;
        } else {
            status = x->Status;
            bytes = 0;
        }
        if (x->Promoted) {
            /* The wide machine's one finalization put it here; its bytes
             * are the TDs' before the boundary, its status the outcome
             * latched first. A path that sent a held record here without
             * asking the machine is settled as a stop with the status it
             * set. */
            XhciControllerLockAcquire(&hc->Hc, &oldIrql);
            if (!x->Rec.Finalized) {
                (VOID)XhciXpipeRecStop(&x->Rec, XHCI_XPIPE_OUT_STOP,
                                       x->Status);
                x->Rec.Finalized = 1;
            }
            XhciControllerLockRelease(&hc->Hc, oldIrql);
            engine = x->Rec.Published != 0;
            status = XhciXpipeRecStatus(&x->Rec, x->ShortOk,
                                        HCD_USBD_ERROR_SHORT_TRANSFER,
                                        HCD_USBD_CANCELED);
            x->Offset = x->Rec.Committed;
        } else if (x->Isoch) {
            status = hcdIsoComplete(x, engine, status, &bytes);
            x->Offset = bytes;
        } else {
            if (bytes > x->Chunk) {
                bytes = x->Chunk;
            }
            x->Offset += bytes;

            more = status == XHCI_USBD_STATUS_SUCCESS && !x->Control &&
                   x->Engine && bytes == x->Chunk && x->Offset < x->Length &&
                   !dev->Gone && !x->Pipe->Closed && !x->CancelRequested;
            if (more && (hc->Staging || hcdPlanChunk(hc, x))) {
                x->State = HCD_XFER_MAPPING;
                x->Engine = 0;
                if (hcdIsData(x)) {
                    /* The transfer statistics: this pass's cost, before
                     * staging may run the next chunk's publication inside
                     * the call, and the staging's start, which the
                     * publication closes (hcdChunkPublished). */
                    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
                    HcdTscStamp(&x->MapQueued);
                    (VOID)XhciXstatInterval(&hc->Xstat.Complete,
                                            &hc->Xstat.Discarded,
                                            &hc->Xstat.Crossed, &entered,
                                            &x->MapQueued);
                    XhciControllerLockRelease(&hc->Hc, oldIrql);
                }
                if (hc->Staging) {
                    HcdStageSubmit(hc, x);
                } else {
                    /* A direct record's next chunk made into its list
                     * here, never mapped (design record 0061). */
                    if (hcdIoDirect(x)) {
                        hcdIoDirectMap(hc, x);
                    } else {
                        HcdDmaMapQueue(hc->Host, x);
                    }
                }
                continue;
            }
            if (x->CancelRequested && status == XHCI_USBD_STATUS_SUCCESS &&
                x->Offset < x->Length) {
                status = HCD_XFER_CANCEL_STATUS(x);
            } else if (status == XHCI_USBD_STATUS_SUCCESS && !x->Control &&
                       !x->ShortOk && x->Offset < x->Length) {
                /* A short transfer the client did not allow (Windows 2000
                 * DDK usbdi.h:282-284). */
                status = HCD_USBD_ERROR_SHORT_TRANSFER;
            }
        }

        /* The core's end (the executor note, section 12.4, step 1): the
         * transfer the record carries gets its status, its bytes and the
         * engine's own USBD status. */
        x->Client->Status = hcdXferRdcuStatus(status);
        x->Client->Actual = x->Offset;
        x->Client->Core[1] = (RDCU_UPTR)(ULONG)status;

        /* The host's ending step, before the release, which may hand the
         * record and its host part to the next request: the end in the
         * log where it asks for it, a Bulk-Only drive's machine told
         * before the client, the request written from the transfer and
         * its own objects let go. */
        HcdIoXferEnding(hc->Host, x, dev, status);
        /* The owner's release runs while this record is still not free:
         * a record not free keeps its pipe from being closed and freed
         * (HcdIoWaitPipe), so the pipe is alive for the call. Any end of a
         * record also releases one that waited for ring room on the pipe. */
        XhciControllerLockAcquire(&hc->Hc, &oldIrql);
        isData = hcdIsData(x);
        if (isData) {
            /* The transfer statistics: the request's end. A gap it left
             * open closes unrecorded: no next chunk of it will be
             * published, and a ring left empty by it is idle, not a gap. */
            if (XhciXstatStamped(&x->Retire) &&
                x->Pipe->Empty.Lo == x->Retire.Lo &&
                x->Pipe->Empty.Hi == x->Retire.Hi) {
                XhciXstatClear(&x->Pipe->Empty);
            }
            XhciXstatClear(&x->Retire);
            XhciXstatClear(&x->MapQueued);
            if (x->ChunksPublished != 0) {
                XhciXstatUrb(&hc->Xstat, x->Length, x->ChunksPublished);
            }
            /* The pass's first piece, to the pipe's release, which may
             * publish another record inside it (measured as its own). */
            HcdTscStamp(&done);
            pieceOk = XhciXstatDiff(&hc->Xstat.Discarded, &hc->Xstat.Crossed,
                                    &entered, &done, &piece);
        }
        release = (x->Pipe->Exclusive == x) || x->Pipe->RingWait;
        if (x->Pipe->Exclusive == x) {
            x->Pipe->Exclusive = NULL;
        }
        hcdWideRelease(hc, x);
        x->Promoted = 0;
        x->Pipe->RingWait = 0;
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        if (release) {
            HcdIoPipeRelease(hc, x->Pipe);
        }
        if (isData) {
            HcdTscStamp(&entered);
        }
        XhciControllerLockAcquire(&hc->Hc, &oldIrql);
        if (isData) {
            /* The second piece, from the pipe's release to here, before
             * the record is freed and its pipe may go. The pass's cost is
             * the two together: the pipe's release, which runs another
             * record's publication, is left out, and so is the request's
             * completion with the client's routine it runs. */
            HcdTscStamp(&done);
            if (XhciXstatDiff(&hc->Xstat.Discarded, &hc->Xstat.Crossed,
                              &entered, &done, &rest) &&
                pieceOk && rest <= XHCI_XSTAT_INTERVAL_MAX - piece) {
                XhciXstatAddTime(&hc->Xstat.Complete, piece + rest);
            }
        }
        /* The pipe from the record, never from the request, whose lengths
         * the ending step has already rewritten; taken before the record
         * is released: a free record no longer keeps its pipe from being
         * closed and freed (HcdIoWaitPipe polls for FREE), so nothing reads
         * x->Pipe once the lock drops. The core's release (the executor
         * note, section 12.4, step 3): the transfer copied with its request
         * before the release can claim the record and its host part for
         * the next one, with the interim's words (rdcuhost.h, the transfer
         * description: the park's handle and parent, the containment,
         * whether the ring had it). */
        ended = *x->Client;
        ended.Core[2] = (RDCU_UPTR)((x->Pipe == &dev->Ep0Pipe)
                                        ? NULL
                                        : (PVOID)x->Pipe);
        ended.Core[3] = (RDCU_UPTR)(PVOID)x->Pipe->Parent;
        ended.Core[4] = (RDCU_UPTR)contained;
        ended.Core[5] = (RDCU_UPTR)engine;
        handed = HcdIoRecordReleaseLocked(x->Pipe, x);
        XhciControllerLockRelease(&hc->Hc, oldIrql);

        /* The callback, on the copy: the record may be another request's
         * by now. Then the device's reference and, when the record went to
         * a waiting request, that request's launch, both the host's. */
        ended.Complete(&ended);
        HcdIoReleased(hc->Host, dev, handed ? x : NULL);
    }
}

/* ----------------------------------------------------------------------- */
/* A device leaving                                                         */
/* ----------------------------------------------------------------------- */


/*
 * Take every transfer off one pipe's engine queue and complete it with
 * `usbd`. Only once the controller owns none of the pipe's TRBs: its
 * endpoint stopped, deconfigured or disabled, or the slot gone. The
 * thread's own EP0 record is dropped with the rest; it waits on nothing by
 * then. IRQL: PASSIVE_LEVEL.
 */
static VOID hcdDrainOne(PXHCI_CORE hc, PHCD_PIPE pipe, LONG usbd)
{
    ULONG contained;
    PXHCI_TRANSFER t;
    PXHCI_TRANSFER next;
    PXHCI_TRANSFER *lost;
    PLIST_ENTRY entry;
    LIST_ENTRY waiting;
    PHCD_XFER x;
    XHCI_LOCK_WORD oldIrql;
    ULONG count;
    ULONG i;

    InitializeListHead(&waiting);
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    hcdWaitingFlush(pipe, &waiting);
    /* The held records too: they are on neither the engine's queue nor
     * the done list, and a closed or gone pipe never releases them (batch
     * (c)). */
    while (!IsListEmpty(&pipe->Held)) {
        entry = RemoveHeadList(&pipe->Held);
        x = CONTAINING_RECORD(entry, HCD_XFER, Link);
        if (hcdWideHeldEnd(hc, x, usbd)) {
            continue;
        }
        x->Engine = 0;
        x->Status = usbd;
        x->State = HCD_XFER_DONE;
        InsertTailList(&hc->DoneList, &x->Link);
    }
    /* A result the fence still holds for a drain between its passes: the
     * pipe's end comes before that drain's verdict can vouch for it, so it
     * is released below as lost. */
    hcdIsoHeldLose(hc, pipe, NULL);
    /* Keep unanswered DMA and retired-but-untrusted records on the same
     * stop/reset or retained-device lifetime. */
    lost = &hc->Hc.IsoLostHead;
    while ((t = *lost) != NULL) {
        if (HcdIoXferOf(t)->Pipe != pipe) {
            lost = &t->Next;
            continue;
        }
        *lost = t->Next;
        t->Next = NULL;
        HcdIoRemoved(hc, t);
    }
    t = XhciXferQueueDrain(pipe->Queue, usbd, &count);
    while (t != NULL) {
        next = t->Next;
        if (t == &pipe->Device->HubXfer) {
            /* A hub's status-change record carries no IRP (xhci_hubctl.c). */
            t->UsbdStatus = usbd;
            HcdHubXferRetired(hc, pipe->Device);
        } else if (t == &pipe->Device->BotXfer) {
            /* The medium check's own, no IRP (rdcu_hcd_bot.c). */
            t->UsbdStatus = usbd;
            XhciBotXferRetired(hc, pipe->Device);
        } else if (t != &pipe->Device->Ep0Xfer) {
            t->UsbdStatus = (t->Flags & XHCI_XFER_FLAG_ISO_LOST)
                         ? XHCI_USBD_STATUS_INTERNAL_HC_ERROR : usbd;
            hc->Counters.TransfersCancelled++;
            HcdIoRemoved(hc, t);
        }
        t = next;
    }
    /* A pipelined record with nothing left on the queue - its
     * refill held, or its last TD just drained - ends with the drain's
     * status. */
    for (i = 0; i < pipe->XferCount; i++) {
        x = &pipe->Xfers[i];
        if (x->State != HCD_XFER_FREE) {
            HcdIoWideStop(hc, x, usbd);
        }
    }
    HcdIoRefillFlush(hc);
    contained = hc->Hc.Tol.Unreadable != 0 ? 1UL : 0UL;
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    hcdWaitingRefuse(&waiting, pipe->Device, usbd, contained);
    HcdIoDeferred(hc->Host);
}

VOID HcdIoDrainPipe(PXHCI_CORE hc, PHCD_PIPE pipe, LONG usbd)
{
    PHCD_PIPE p;
    ULONG id;

    hcdDrainOne(hc, pipe, usbd);
    for (id = 1; (p = hcdStreamAt(pipe, id)) != NULL; id++) {
        hcdDrainOne(hc, p, usbd);
    }
}

/* Until every record of the pipe is free - a record in staging finishes
 * through HcdIoMapped, which sees Gone or Closed, and one waiting for
 * staging was taken off its queue by the drain (HcdIoWideStop) - and no
 * request waits for one of its records nor any request's cancel routine
 * runs, both asked of the host, the completion pass run between waits
 * (record 0047, slice 7). Context: work, the lowest level, no lock held. */
static VOID hcdWaitPipeOne(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    XHCI_LOCK_WORD oldIrql;
    ULONG busy;
    ULONG i;

    for (;;) {
        /* A waiting request whose cancel routine was running at the drain
         * is still listed until the routine takes it. */
        XhciControllerLockAcquire(&hc->Hc, &oldIrql);
        busy = HcdPipeWaiting(pipe);
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        if (HcdIoCancelsRunning(hc->Host)) {
            busy = 1;
        }
        for (i = 0; i < pipe->XferCount; i++) {
            if (pipe->Xfers[i].State != HCD_XFER_FREE) {
                busy = 1;
            }
        }
        if (!busy) {
            break;
        }
        HcdIoWaitTick(hc->Host);
        HcdIoDeferred(hc->Host);
    }
}

VOID HcdIoWaitPipe(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    PHCD_PIPE p;
    ULONG id;

    hcdWaitPipeOne(hc, pipe);
    for (id = 1; (p = hcdStreamAt(pipe, id)) != NULL; id++) {
        hcdWaitPipeOne(hc, p);
    }
}

/*
 * The thread is freeing the record, with the slot disabled or taken by
 * HCRST, so the controller owns none of its TRBs: refuse new submissions,
 * drain every pipe, complete everything with DEVICE_GONE, and wait for the
 * references. The pipes themselves are freed by HcdCfgDeviceGone after.
 * IRQL: PASSIVE_LEVEL.
 */
/*
 * The drain half alone: refuse new submissions and complete everything the
 * device has queued, without waiting. A stop or a reset invalidation drains
 * every device first and waits after (HcdIoDeviceGone), so no device's wait
 * holds up another's drain - a request of one waiting for map registers
 * another's outstanding transfers keep would otherwise never end (batch
 * (c)). Idempotent. A controller
 * that may still be mastering is drained as one that stopped is - it
 * names only this driver's memory, which the stop keeps - so the device
 * is never kept and 1 is returned; with RdcUsbDmaStaging 0 it is kept
 * and 0 returned. IRQL: PASSIVE_LEVEL.
 */
ULONG HcdIoDeviceDrain(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    XHCI_LOCK_WORD oldIrql;
    ULONG dci;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    dev->Gone = 1;
    XhciSuspEdgeDeviceGone(hc, dev);
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    /* A queued door request holds a reference and no DMA: completed even
     * when the record must be kept, so neither the thread's wait for the
     * references nor a door FDO's REMOVE waits on it. */
    HcdDoorFlushDevice(hc->Host, dev);
    if (hc->CommonBufferPinned && !hc->Staging && !hc->StopFenced) {
        /* RdcUsbDmaStaging 0: the controller could not be
         * proven to have stopped mastering and its rings still name the
         * clients' buffers, so none goes back. The URBs stay pending and
         * the record stays allocated (batch (c)). Its queued commands name
         * no client page and no failed controller serves them: completed
         * with an error. */
        (VOID)XhciCtlHoldDevice(hc, dev);
        HcdCfgFailDevice(hc->Host, dev);
        return 0;
    }
    XhciCfgQueueFlushDevice(hc, dev, hc->Hc.Tol.Unreadable ?
                            RDCU_XHCI_CFG_UNREADABLE : RDCU_XHCI_CFG_REMOVE);
    HcdIoDrainPipe(hc, &dev->Ep0Pipe, HCD_USBD_DEVICE_GONE);
    for (dci = 2; dci < 32; dci++) {
        if (dev->Pipes[dci] != NULL) {
            HcdIoDrainPipe(hc, dev->Pipes[dci], HCD_USBD_DEVICE_GONE);
        }
    }
    return 1;
}

/* One device's pipes drained DEVICE_NOT_RESPONDING for HcdIoShutFlush,
 * its pipes left open and the device not marked gone. IRQL:
 * PASSIVE_LEVEL, the power gate held, no lock held. */
static VOID hcdShutDrainDevice(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    ULONG dci;

    HcdIoDrainPipe(hc, &dev->Ep0Pipe, XHCI_USBD_STATUS_DEV_NOT_RESPONDING);
    for (dci = 2; dci < 32; dci++) {
        if (dev->Pipes[dci] != NULL) {
            HcdIoDrainPipe(hc, dev->Pipes[dci],
                           XHCI_USBD_STATUS_DEV_NOT_RESPONDING);
        }
    }
}

/*
 * The shutdown latch's transfer flush: on the
 * power path after the shutdown's halt, the halt proven, every pipe of
 * every device - the set the thread's drain walks (rdcu_hcd_enum.c,
 * hcdDrainAll), a device reached twice drained harmlessly twice - drained
 * DEVICE_NOT_RESPONDING: its waiting IRPs, held records, engine queue and
 * promoted records. The TDs stay on the halted rings, so the saved image
 * is dropped first and a resume, should one ever come, reinitializes
 * rather than restoring over them. The port and slot tables are the
 * thread's, stable here because the power gate keeps the thread out of
 * its pass. IRQL: PASSIVE_LEVEL (unlike this file's blanket), the power
 * gate held, no lock held.
 */
VOID HcdIoShutFlush(PXHCI_CORE hc)
{
    XHCI_LOCK_WORD oldIrql;
    ULONG i;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    hc->Hc.SavedStateValid = 0;
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    for (i = 0; i < HCD_PORT_COUNT; i++) {
        if (hc->Ports[i].Device != NULL) {
            hcdShutDrainDevice(hc, hc->Ports[i].Device);
        }
    }
    for (i = 1; i <= XHCI_MAX_SLOTS; i++) {
        if (hc->SlotDevice[i] != NULL) {
            hcdShutDrainDevice(hc, hc->SlotDevice[i]);
        }
    }
}

/*
 * A device that is going (record 0047, slice 7): its records drained
 * (HcdIoDeviceDrain), then until no reference on it is left and no
 * request's cancel routine runs, the completion pass run between waits.
 * Returns 0, nothing waited, when the drain keeps the device (staging off,
 * the controller possibly still mastering), else 1; the host then lets go
 * of its own records of the device. Context: work, the lowest level, no
 * lock held.
 */
ULONG XhciXferDeviceGone(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    if (!HcdIoDeviceDrain(hc, dev)) {
        return 0;
    }
    while (dev->Refs != 0 || HcdIoCancelsRunning(hc->Host)) {
        HcdIoWaitTick(hc->Host);
        HcdIoDeferred(hc->Host);
    }
    return 1;
}

/*
 * The wide entry's promotion to a mapping of its whole request, decided
 * and done around the host's mapping of it (design record 0058, step 3,
 * question 896). The host's channel routine, handed the record's map
 * registers, calls the decision first. A record that claimed no wide
 * entry has none: XHCI_XFER_PROMOTE_NONE. Otherwise the
 * decision is XhciXpipePromote's on the base the HAL handed (the host's,
 * read here only for NULL: no registers), the adapter's own grant
 * (MapGrantRaw: only the register-free grant promotes) and whether
 * promotion is on at this start. On XHCI_XPIPE_PROMOTE the host maps the
 * whole request into the entry and says whether every run mapped; either
 * way it then calls XhciXferPromoteEnd. Context: deferred (the host's
 * channel routine); no lock held.
 */
ULONG XhciXferPromoteDecide(PXHCI_CORE hc, PHCD_XFER x, PVOID MapRegisterBase)
{
    ULONG decision;

    decision = XHCI_XFER_PROMOTE_NONE;
    if (x->Wide != NULL) {
        decision = XhciXpipePromote(MapRegisterBase == NULL,
                                    hc->MapGrantRaw, hc->WideEnabled);
    }
    return decision;
}

/*
 * The promotion's end: a wide record not promoted counted by why (the
 * base, promotion off or another grant, or a run of the whole that did
 * not map), which then maps its first chunk as any record does and is
 * sequential (HcdIoMapped gives the entry back); a promoted record given
 * to the machine, its mapped extent the whole request, and published. It
 * is finalized only once the routine has given up its mapping state
 * (XHCI_XPIPE_MAP_ALLOCATED), so it is still the routine's after
 * HcdIoMapped; when that makes it final it goes on the done list and the
 * completion pass is asked. Returns 1 for a promoted record, whose routine
 * then releases the channel, else 0. Context: deferred (the host's channel
 * routine); no lock held; the controller lock taken here.
 */
ULONG XhciXferPromoteEnd(PXHCI_CORE hc, PHCD_XFER x, ULONG decision,
                         ULONG promoted)
{
    XHCI_LOCK_WORD oldIrql;
    ULONG final;

    if (decision != XHCI_XFER_PROMOTE_NONE) {
        XhciControllerLockAcquire(&hc->Hc, &oldIrql);
        if (promoted) {
            /* Its life is the machine's from here. The mapped extent is
             * the whole request; the base is NULL. */
            x->Promoted = 1;
            x->Chunk = x->Length;
            x->Cursor.Element = 0;
            x->Cursor.Skip = 0;
            x->PipeCounted = 0;
            x->RefillHeld = HCD_REFILL_NONE;
            XhciXpipeRecInit(&x->Rec, x->Length, XHCI_XPIPE_MAP_IN_ROUTINE);
            hc->Xpipe.Promoted++;
        } else if (decision == XHCI_XPIPE_PROMOTE_BASE) {
            hc->Xpipe.NoPromoteBase++;
        } else if (decision == XHCI_XPIPE_PROMOTE_OFF ||
                   decision == XHCI_XPIPE_PROMOTE_GRANT) {
            hc->Xpipe.NoPromoteOff++;
        } else {
            hc->Xpipe.NoPromoteRun++;
        }
        XhciControllerLockRelease(&hc->Hc, oldIrql);
    }
    if (promoted) {
        HcdIoMapped(hc, x, 1);
        XhciControllerLockAcquire(&hc->Hc, &oldIrql);
        final = XhciXpipeRecMapState(&x->Rec, XHCI_XPIPE_MAP_ALLOCATED);
        if (final & XHCI_XPIPE_F_FINAL) {
            x->State = HCD_XFER_DONE;
            InsertTailList(&hc->DoneList, &x->Link);
        }
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        if (final & XHCI_XPIPE_F_FINAL) {
            HcdIoDeferred(hc->Host);
        }
        return 1;
    }
    return 0;
}

/* ----------------------------------------------------------------------- */
/* The wide pool's open and close (design record 0058, step 4)              */
/* ----------------------------------------------------------------------- */

/*
 * At a start with RdcUsbDmaStaging 0, before the host's verdict on the
 * whole-request mapping (the switch, the Windows version, the adapter's
 * grant and the register-free check, all the host's): promotion off and no
 * pool, so that a verdict that is not a pass leaves both so. Called before
 * anything is enumerated, so outside the controller lock, as the source
 * clears them. Context: work; no lock held.
 */
VOID XhciXferWideReset(PXHCI_CORE hc)
{
    hc->WideEnabled = 0;
    hc->WidePool = NULL;
    hc->WideScratch = NULL;
    hc->RefillHead = NULL;
}

/*
 * After the host's verdict `check` (an XHCI_XPIPE_CHECK_ value): on a pass
 * the pool made in one allocation from the core's pool service: entries,
 * TRB scratch and, with packet alignment enabled, the shared SG slice.
 * A fail-closed stop keeps the whole allocation. A refused allocation
 * turns the verdict to XHCI_XPIPE_CHECK_NO_MEMORY. The verdict and the
 * pool published under the controller lock, promotion enabled with a
 * pool; then the two notes (xfer.wide.check, xfer.wide.enabled). Context:
 * work; no lock held; the controller lock taken here.
 */
VOID XhciXferWideFinish(PXHCI_CORE hc, ULONG check)
{
    PHCD_WIDE_ENTRY pool;
    XHCI_LOCK_WORD oldIrql;
    ULONG i;

    pool = NULL;
    if (check == XHCI_XPIPE_CHECK_PASS) {
        /* Keep scratch with a retained pool. Only the aligned split path
         * needs the shared SG slice. Both are used under the controller lock. */
        pool = (PHCD_WIDE_ENTRY)RdcuSvcMemAlloc(
            HCD_WIDE_ENTRIES * (ULONG)sizeof(HCD_WIDE_ENTRY) +
            HCD_WIDE_SCRATCH_TRBS * (ULONG)sizeof(XHCI_TRB) +
            (hc->Hc.PacketAlign ? (ULONG)sizeof(struct _HCD_WIDE_LIST) : 0UL));
        if (pool == NULL) {
            check = XHCI_XPIPE_CHECK_NO_MEMORY;
        } else {
            for (i = 0; i < HCD_WIDE_ENTRIES; i++) {
                pool[i].Owner = NULL;
                pool[i].Count = 0;
            }
        }
    }
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    hc->Xpipe.Check = check;
    if (pool != NULL) {
        hc->WidePool = pool;
        hc->WideScratch = (PXHCI_TRB)(pool + HCD_WIDE_ENTRIES);
        hc->WideEnabled = 1;
        hc->Xpipe.Pool = HCD_WIDE_ENTRIES;
    }
    hc->Xpipe.Enabled = hc->WideEnabled;
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    XhciLogNote(&hc->Hc, "xfer.wide.check", check);
    XhciLogNote(&hc->Hc, "xfer.wide.enabled", hc->WideEnabled);
}

/*
 * At a start with RdcUsbDmaStaging 1: promotion withdrawn, a sequential
 * chunk being up to 1 MiB; no pool is made and no record is promoted, the
 * state cleared under the controller lock and the check noted as not run.
 * Context: work; no lock held; the controller lock taken here.
 */
VOID XhciXferWideWithdraw(PXHCI_CORE hc)
{
    XHCI_LOCK_WORD oldIrql;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    hc->WideEnabled = 0;
    hc->WidePool = NULL;
    hc->WideScratch = NULL;
    hc->RefillHead = NULL;
    hc->Xpipe.Check = XHCI_XPIPE_CHECK_NOT_RUN;
    hc->Xpipe.Enabled = 0;
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    XhciLogNote(&hc->Hc, "xfer.wide.check", XHCI_XPIPE_CHECK_NOT_RUN);
    XhciLogNote(&hc->Hc, "xfer.wide.enabled", 0);
}

/*
 * At a stop, after the host's map drain: the pool detached from admission
 * and its entries scanned under the controller lock, the refill head
 * cleared only when no entry is owned. A stop that could not prove the
 * controller stopped mastering keeps its devices' records, and one of them
 * may still own an entry and be finalized by a late cancel: then the pool
 * is left for the rest of the run, as the records it serves are, and 1 is
 * returned, with the cumulative kept count incremented. With no pool 0; else the pool
 * freed, after the lock, and 0. Context: work; no lock held; the
 * controller lock taken here.
 */
ULONG XhciXferWideClose(PXHCI_CORE hc)
{
    XHCI_LOCK_WORD oldIrql;
    PHCD_WIDE_ENTRY pool;
    ULONG owned;
    ULONG i;

    owned = 0;
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    pool = hc->WidePool;
    hc->WidePool = NULL;
    hc->WideScratch = NULL;
    hc->WideEnabled = 0;
    hc->Xpipe.Pool = 0;
    for (i = 0; pool != NULL && i < HCD_WIDE_ENTRIES; i++) {
        if (pool[i].Owner != NULL) {
            owned = 1;
        }
    }
    if (owned) {
        hc->WidePoolsKept++;
    } else {
        hc->RefillHead = NULL;
    }
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    if (pool == NULL) {
        return 0;
    }
    if (owned) {
        return 1;
    }
    XhciMemFree(pool);
    return 0;
}
