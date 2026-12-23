/*
 * xhci_staging.c - every transfer's data staged through buffers the
 * driver owns: the admission pass and its order, the pool's bookkeeping,
 * the copy-out's wait and retry, the hold, the pipes' and streams'
 * staging, and the copies themselves (record 0047, slice 4), which reach
 * the client's buffer through the host's mapping (RdcuSvcXbufMap). The
 * deferred pass runs in the core's serialized deferred entry. The retry
 * and the hold's poll are
 * logical timers of the core (xhci_ctltimers.c; record 0034, step 3).
 * Locks: the controller lock, then the staging lock, never the reverse;
 * no copy runs under either.
 */

#include "xhci_hw.h"
#include "xhci_xfer.h"
#include "xhci_stage.h"
#include "xhci_dbg.h"
#include "xhci_core.h"
#include "xhci_tol.h"
#include "xhci_staging.h"
#include "xhci_xferio.h"
#include "xhci_ctltimers.h"

#if defined(XHCI_FLAVOUR_QEMU)
/*
 * The hold. Once a start, the first record to reach the state
 * RdcUsbQemuStageFault bits 19:16 name is kept in it until staging's
 * admission closes or HCD_STAGE_HOLD_POLLS polls have passed (its poll,
 * xhci_ctltimers.c), then goes on as it would have. The hold is counted in
 * StageOwners from here to its letting go, so the stop's join
 * (HcdStageDrain) waits for it as for any owner; a record it keeps is not
 * free, so its pipe stays open. With bit 2 the injection of all ones
 * without the proof is armed as it begins. Returns 1 when the hold began,
 * with `x` (NULL for the modes that keep no one record); 0, the hold
 * given up for this start, when its poll cannot be armed. StageLock held.
 */

static ULONG hcdStageHoldTakeLocked(PXHCI_CORE hc, ULONG point,
                                    PHCD_XFER x)
{

    if (hc->StageHoldPoint != point ||
        hc->StageHoldPhase != HCD_STAGE_HOLD_IDLE || hc->StageClosed) {
        return 0;
    }
    hc->StageHoldPhase = HCD_STAGE_HOLD_HELD;
    hc->StageHoldX = x;
    hc->StageHoldPolls = 0;
    (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->StageOwners, 1);
    if (!XhciStageHoldArmLocked(hc)) {
        return 0;
    }
    XHCI_DBG_VALUE("stage.hold: taken, state", point);
    XHCI_DBG_VALUE("stage.hold: record", x);
    if ((hc->StageOptions.QemuFault & HCD_STAGE_QEMU_CONTAIN) != 0) {
        (VOID)XhciTestContainNoProof(hc);
    }
    return 1;
}

/* The same with StageLock taken here. IRQL: <= DISPATCH_LEVEL, StageLock
 * not held. */
ULONG hcdStageHoldTake(PXHCI_CORE hc, ULONG point, PHCD_XFER x)
{
    RDCU_TOKEN oldIrql;
    ULONG taken;

    if (hc->StageHoldPoint != point) {
        return 0;
    }
    oldIrql = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
    taken = hcdStageHoldTakeLocked(hc, point, x);
    RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, oldIrql);
    return taken;
}

/* The modes that keep every record of a kind rather than one (WAITING,
 * COPY_PENDING): whether the hold stands, begun at the first record to
 * meet it. StageLock held. */
ULONG hcdStageHoldsLocked(PXHCI_CORE hc, ULONG point,
                                 PHCD_XFER x)
{
    if (hc->StageHoldPoint != point) {
        return 0;
    }
    if (hc->StageHoldPhase == HCD_STAGE_HOLD_HELD) {
        return 1;
    }
    return hcdStageHoldTakeLocked(hc, point, x);
}
/* While COPY_PENDING is held no copy-out gives up (hcdStageMustEnd). */
#define HCD_STAGE_HOLD_COPIES(hc)                                          \
    ((hc)->StageHoldPoint == HCD_STAGE_HOLD_COPY &&                        \
     (hc)->StageHoldPhase == HCD_STAGE_HOLD_HELD)
#else
#define HCD_STAGE_HOLD_COPIES(hc) 0
#endif

/* `n` bytes from `src` to `dst`, which do not overlap (record 0047, slice
 * 4): whole 32-bit words while both are word-aligned, then the bytes left,
 * as the host's mover did with its string moves; no C library routine is
 * called. Context: any. */
static VOID hcdStageBytes(PUCHAR dst, const UCHAR *src, ULONG n)
{
    ULONG words;

    if ((((ULONG)(ULONG_PTR)dst | (ULONG)(ULONG_PTR)src) & 3UL) == 0) {
        words = n >> 2;
        while (words != 0) {
            *(ULONG *)dst = *(const ULONG *)src;
            dst += 4;
            src += 4;
            words--;
        }
        n &= 3UL;
    }
    while (n != 0) {
        *dst++ = *src++;
        n--;
    }
}

/* `n` bytes between the TD's staging at `stageOff` and `client`, in the
 * direction `toStage` (an OUT's fill) or back (an IN's copy-out). */
static VOID hcdStageMove(PHCD_XFER x, ULONG stageOff, PUCHAR client, ULONG n,
                         ULONG toStage)
{
    ULONG seg;
    ULONG within;
    ULONG piece;
    PUCHAR s;

    while (n > 0) {
        seg = stageOff / x->StageSegBytes;
        within = stageOff % x->StageSegBytes;
        piece = x->StageSegBytes - within;
        if (piece > n) {
            piece = n;
        }
        s = x->StageSeg[seg] + within;
        if (toStage) {
            hcdStageBytes(s, client, piece);
        } else {
            hcdStageBytes(client, s, piece);
        }
        stageOff += piece;
        client += piece;
        n -= piece;
    }
}

/*
 * Move `bytes` between the client's buffer at `clientOff` and the TD's
 * staging at `stageOff`, through the host's mapping of the client's buffer
 * (RdcuSvcXbufMap, at most XHCI_STAGE_XBUF_BYTES at a time; record 0047,
 * slice 4). Returns 1, or 0 when the host had no mapping now: what was
 * moved before stays moved, and the caller retries the whole copy. The
 * caller is counted in StageOwners. Context: deferred or work, no lock
 * held.
 */
ULONG hcdStageCopy(PXHCI_CORE hc, PHCD_XFER x, ULONG toStage,
                   ULONG clientOff, ULONG stageOff, ULONG bytes)
{
    PVOID va;
    RDCU_TOKEN stageIrql;
    ULONG lo0;
    ULONG hi0;
    ULONG lo1;
    ULONG hi1;
    ULONG ticks;
    ULONG moved;
    ULONG n;
    ULONG ok;
#if defined(XHCI_FLAVOUR_QEMU)
    ULONG held;
#endif

    if (bytes == 0) {
        return 1;
    }
#if defined(XHCI_FLAVOUR_QEMU)
    /* The hold of COPY_PENDING fails every copy-out, as a mapping the host
     * did not give, while it stands. */
    if (!toStage && hc->StageHoldPoint == HCD_STAGE_HOLD_COPY) {
        stageIrql = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
        held = hcdStageHoldsLocked(hc, HCD_STAGE_HOLD_COPY, x);
        RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, stageIrql);
        if (held) {
            return 0;
        }
    }
#endif
    HcdTscRead(&lo0, &hi0);
    moved = 0;
    ok = 1;
    while (moved < bytes) {
        n = bytes - moved;
        if (n > XHCI_STAGE_XBUF_BYTES) {
            n = XHCI_STAGE_XBUF_BYTES;
        }
        if (RdcuSvcXbufMap((RDCU_HOST *)hc->Host, x->Client, clientOff + moved,
                           n, &va) != RDCU_OK) {
            ok = 0;
            break;
        }
        hcdStageMove(x, stageOff + moved, (PUCHAR)va, n, toStage);
        RdcuSvcXbufUnmap((RDCU_HOST *)hc->Host, x->Client, va);
        moved += n;
    }
    HcdTscRead(&lo1, &hi1);
    /* In units of 1024 counts; a pair across a wrap of the high word is
     * dropped (HcdTscRead's counts are per processor). */
    ticks = (hi1 == hi0 && lo1 >= lo0) ? ((lo1 - lo0) >> 10) : 0UL;
    stageIrql = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
    if (moved != 0) {
        hc->StageCopyBytesLo += moved;
        if (hc->StageCopyBytesLo < moved) {
            hc->StageCopyBytesHi++;
        }
    }
    hc->StageCopyTicks += ticks;
    if (ticks > hc->StageCopyLongest) {
        hc->StageCopyLongest = ticks;
    }
    if (!ok) {
        hc->StageMapFails++;
    }
    RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, stageIrql);
    /* What moved before a failure counts against a pass's bound too. */
    x->StageMoved += moved;
    return ok;
}

/* Publish before asking the host. A kick during a running pass owes
 * another pass. Context: deferred or work, staging lock held. */
static VOID hcdStageKickLocked(PXHCI_CORE hc)
{
    if (!hc->StageDeferredClosed && !hc->StagePending) {
        hc->StagePending = 1;
        RdcuSvcKick((RDCU_HOST *)hc->Host);
    }
}

#if defined(XHCI_FLAVOUR_QEMU)
/* Context: deferred, no lock held. */
static VOID hcdStageRequest(PXHCI_CORE hc)
{
    RDCU_TOKEN token;

    token = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
    hcdStageKickLocked(hc);
    RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, token);
}
#endif

/* The retry timer, counted from its setting; not once admission is
 * closed. StageLock held. */
static VOID hcdStageArmLocked(PXHCI_CORE hc)
{

    if (hc->StageClosed || hc->StageTimerArmed) {
        return;
    }
    hc->StageTimerArmed = 1;
    (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->StageTimerSet, 1);
    XhciStageRetryArmLocked(hc, hc->StageRetryMs);
    if (hc->StageRetryMs < HCD_STAGE_RETRY_LAST_MS) {
        hc->StageRetryMs *= 2UL;
        if (hc->StageRetryMs > HCD_STAGE_RETRY_LAST_MS) {
            hc->StageRetryMs = HCD_STAGE_RETRY_LAST_MS;
        }
    }
}

/* Whether a record's mappings have failed for HCD_STAGE_MAP_GIVEUP_MS,
 * stamping its first failure: measured on the controller's tolerance clock
 * (rdcu_hcd_svc.c, HcdTolNow; XHCI_TOL_TICK_MS a tick), which counts elapsed
 * time no wall-clock change moves, the difference wrap-safe. */
static ULONG hcdStageGiveUp(PXHCI_CORE hc, PHCD_XFER x)
{
    ULONG now;

    now = HcdTolNow(hc->Host);
    if (x->StageMapFails++ == 0) {
        x->StageFailAt = now;
        return 0;
    }
    return ((now - x->StageFailAt) * XHCI_TOL_TICK_MS >=
            HCD_STAGE_MAP_GIVEUP_MS) ? 1UL : 0UL;
}

/*
 * A record whose copy failed: whether it must end now instead of waiting
 * for a window - admission closed, its device gone, its pipe closed, its
 * IRP cancelled or the shutdown latched, any of which no retry outlives,
 * or, for a copy that failed (`failed`), the give-up reached - and the
 * status it ends with. Decided under the
 * controller lock, which every drain and cancel holds while it marks a
 * record and walks the pipe's records (HcdIoWideStop): either the record
 * is queued before that walk, which then finds it, or this sees the mark.
 * Controller lock and StageLock held.
 */
static ULONG hcdStageMustEnd(PXHCI_CORE hc, PHCD_XFER x, ULONG failed,
                             LONG *usbd)
{
    PHCD_PIPE pipe;

    pipe = x->Pipe;
    if (pipe->Device->Gone) {
        *usbd = HCD_USBD_DEVICE_GONE;
    } else if (x->CancelRequested) {
        *usbd = HCD_XFER_CANCEL_STATUS(x);
    } else if (pipe->Closed) {
        *usbd = HCD_USBD_CANCELED;
    } else if (hc->ShutLatched || hc->StageClosed) {
        *usbd = XHCI_USBD_STATUS_DEV_NOT_RESPONDING;
    } else if (failed && !HCD_STAGE_HOLD_COPIES(hc) &&
               hcdStageGiveUp(hc, x)) {
        hc->StageGiveups++;
        *usbd = HCD_USBD_NO_MEMORY;
    } else {
        return 0;
    }
    return 1;
}

/* ----------------------------------------------------------------------- */
/* Taking and giving staging                                                */
/* ----------------------------------------------------------------------- */

/* The record's list rebuilt from its segments for `chunk` bytes. */
static ULONG hcdStageSg(PHCD_XFER x, ULONG chunk)
{
    ULONG n;
    ULONG off;
    ULONG piece;
    ULONG i;

    n = 0;
    off = 0;
    for (i = 0; i < x->StageCount && off < chunk; i++) {
        piece = chunk - off;
        if (piece > x->StageSegBytes) {
            piece = x->StageSegBytes;
        }
        if (!XhciStageRuns(x->Sg.List.SgElement, &n, HCD_SG_ELEMENTS,
                           x->StageSegPa[i], piece, off)) {
            return 0;
        }
        off += piece;
    }
    x->Sg.List.SgElementCount = n;
    return off == chunk;
}

/* One contiguous run of staging as the TD's one segment. */
static VOID hcdStageOne(PHCD_XFER x, ULONG kind, PUCHAR va, ULONG pa,
                        ULONG bytes)
{
    x->StageKind = kind;
    x->StageCount = 1;
    x->StageSegBytes = bytes;
    x->StageSeg[0] = va;
    x->StageSegPa[0] = pa;
}

/*
 * The staging a TD needs, all in one step: its small
 * buffer; else slabs of the shared pool; else its pipe's reserve, or for
 * a control data stage longer than its reserve the control slab. A
 * request that does not own its pipe is admitted whole or not at all; a
 * control transfer is never split. Sets Chunk and the list. Returns 0
 * when nothing fits. Controller lock and StageLock held.
 */
static ULONG hcdStageTake(PXHCI_CORE hc, PHCD_XFER x)
{
    PHCD_PIPE pipe;
    ULONG remaining;
    ULONG want;
    ULONG need;
    ULONG take;
    ULONG chunk;
    ULONG excl;
    ULONG mps;
    ULONG used;
    ULONG i;
    ULONG k;
    ULONG cap;

    pipe = x->Pipe;
    remaining = x->Length - x->Offset;
    excl = (pipe->Exclusive == x) ? 1UL : 0UL;
    mps = pipe->MaxPacketSize;
    want = (remaining < XHCI_STAGE_TD_BYTES || x->Control)
               ? remaining
               : XHCI_STAGE_TD_BYTES;
#if defined(XHCI_FLAVOUR_QEMU)
    /* The hold of WAITING fails every take while it stands. */
    if (hcdStageHoldsLocked(hc, HCD_STAGE_HOLD_WAITING, x)) {
        return 0;
    }
#endif

    /* 0. Nothing to move (a zero-length request queued for its place in
     * its pipe's order): admitted with no staging. */
    if (remaining == 0) {
        x->StageKind = HCD_STAGE_K_NONE;
        x->StageCount = 0;
        x->Chunk = 0;
        x->Sg.List.SgElementCount = 0;
        return 1;
    }

    /* 1. The record's own small buffer. */
    if (remaining <= XHCI_STAGE_SMALL && x->SmallVa != NULL) {
        hcdStageOne(x, HCD_STAGE_K_SMALL, x->SmallVa, x->SmallPa,
                    XHCI_STAGE_SMALL);
        x->Chunk = remaining;
        hc->StageSmallTakes++;
        return hcdStageSg(x, x->Chunk);
    }

    /* 2. Slabs of the shared pool: all it needs, or - a request that owns
     * its pipe or fits anyway - what is free. */
    need = (want + XHCI_STAGE_SLAB - 1UL) / XHCI_STAGE_SLAB;
    if (need > HCD_STAGE_TD_SLABS) {
        need = HCD_STAGE_TD_SLABS;
    }
    take = (need <= hc->StageSlabsFree) ? need : hc->StageSlabsFree;
    if (hc->Hc.PacketAlign && !x->Control && !x->Isoch) {
        /* A page-aligned slab can span a 64 KiB line and need two TRBs. */
        cap = XhciXferNormalCap(pipe->Ring) / 2UL;
        if (take > cap) {
            take = cap;
        }
    }
    if (x->Control && take < need) {
        take = 0;
    }
    chunk = (take != 0)
                ? XhciStageChunk(remaining, take * XHCI_STAGE_SLAB, mps,
                                 x->Control)
                : 0;
    if (chunk != 0 && (chunk == remaining || excl) &&
        hc->StageSlabs != NULL) {
        k = 0;
        for (i = 0; i < hc->StageSlabCount && k < take; i++) {
            if (hc->StageSlabs[i].State == HCD_STAGE_SLAB_FREE) {
                hc->StageSlabs[i].State = HCD_STAGE_SLAB_TD;
                x->StageSlab[k] = (USHORT)i;
                x->StageSeg[k] = hc->StageSlabs[i].Va;
                x->StageSegPa[k] = hc->StageSlabs[i].Pa;
                k++;
            }
        }
        x->StageKind = HCD_STAGE_K_SHARED;
        x->StageCount = k;
        x->StageSegBytes = XHCI_STAGE_SLAB;
        hc->StageSlabsFree -= k;
        used = hc->StageSlabCount - hc->StageSlabsFree;
        if (used > hc->StageSlabsHigh) {
            hc->StageSlabsHigh = used;
        }
        hc->StageSharedTakes++;
        x->Chunk = XhciStageChunk(remaining, k * XHCI_STAGE_SLAB, mps,
                                  x->Control);
        if (x->Chunk == 0 || !hcdStageSg(x, x->Chunk)) {
            return 0;
        }
        return 1;
    }

    /* 3. The pipe's reserve, or the control slab. */
    if (x->Control && remaining > pipe->ReserveBytes) {
        if (hc->StageCtlVa == NULL || hc->StageCtlBusy ||
            remaining > XHCI_STAGE_SLAB) {
            return 0;
        }
        hc->StageCtlBusy = 1;
        hcdStageOne(x, HCD_STAGE_K_CONTROL, hc->StageCtlVa,
                    hc->StageCtlPa, XHCI_STAGE_SLAB);
        x->Chunk = remaining;
        hc->StageReserveTakes++;
        return hcdStageSg(x, x->Chunk);
    }
    if (pipe->ReserveKind == HCD_STAGE_RES_NONE || pipe->ReserveBusy) {
        return 0;
    }
    /* A stream's page reserve must make progress even when a burst spans
     * several pages. A non-final chunk ends on a packet boundary. */
    chunk = XhciStageChunk(remaining, pipe->ReserveBytes, mps, x->Control);
    if (chunk == 0 || (chunk != remaining && !excl)) {
        return 0;
    }
    pipe->ReserveBusy = 1;
    hcdStageOne(x, HCD_STAGE_K_RESERVE, pipe->ReserveVa, pipe->ReservePa,
                pipe->ReserveBytes);
    x->Chunk = chunk;
    hc->StageReserveTakes++;
    return hcdStageSg(x, x->Chunk);
}

/* The TD's staging back. Returns 1 when staging another TD may be waiting
 * for came back. StageLock held. */
static ULONG hcdStageGiveLocked(PXHCI_CORE hc, PHCD_XFER x)
{
    ULONG back;
    ULONG i;
    ULONG s;

    back = 0;
    switch (x->StageKind) {
    case HCD_STAGE_K_SHARED:
        for (i = 0; i < x->StageCount; i++) {
            s = x->StageSlab[i];
            if (hc->StageSlabs != NULL && s < hc->StageSlabCount &&
                hc->StageSlabs[s].State == HCD_STAGE_SLAB_TD) {
                hc->StageSlabs[s].State = HCD_STAGE_SLAB_FREE;
                hc->StageSlabsFree++;
            }
        }
        back = 1;
        break;
    case HCD_STAGE_K_RESERVE:
        x->Pipe->ReserveBusy = 0;
        back = 1;
        break;
    case HCD_STAGE_K_CONTROL:
        hc->StageCtlBusy = 0;
        back = 1;
        break;
    default:
        break;
    }
    x->StageKind = HCD_STAGE_K_NONE;
    x->StageCount = 0;
    return back && !IsListEmpty(&hc->StageQueue);
}

/* ----------------------------------------------------------------------- */
/* Admission                                                                */
/* ----------------------------------------------------------------------- */

/* Whether a request may need several TDs, so owns its pipe from its start
 * (rdcu_hcd_io.c, hcdGo): longer than its pipe's reserve and its small buffer
 * both, which is all it is sure of. */
ULONG HcdStageMulti(PHCD_XFER x)
{
    ULONG room;

    if (x->Control || x->Isoch || x->Length == 0) {
        return 0;
    }
    room = x->Pipe->ReserveBytes;
    if (x->SmallVa != NULL && room < XHCI_STAGE_SMALL) {
        room = XHCI_STAGE_SMALL;
    }
    return (x->Length > room) ? 1UL : 0UL;
}

/*
 * The next TD to admit, taken off StageQueue with its staging, or one to
 * end without it (*end: its device or pipe gone, its IRP cancelled, the
 * shutdown latched, or admission closed). A TD behind its pipe's owner
 * goes to the pipe's held list without staging, as hcdGo holds one
 * (HcdIoPipeRelease starts it). NULL: nothing can move in this pass.
 * IRQL: <= DISPATCH_LEVEL, no lock held.
 */
static PHCD_XFER hcdStagePick(PXHCI_CORE hc, ULONG pass, PULONG end)
{
    RDCU_TOKEN stageIrql;
    PLIST_ENTRY entry;
    PLIST_ENTRY next;
    PHCD_XFER x;
    PHCD_XFER owner;
    PHCD_PIPE pipe;
    XHCI_LOCK_WORD oldIrql;

    *end = 0;
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    stageIrql = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
    for (entry = hc->StageQueue.Flink; entry != &hc->StageQueue;
         entry = next) {
        next = entry->Flink;
        x = CONTAINING_RECORD(entry, HCD_XFER, Link);
        pipe = x->Pipe;
        if (hc->StageClosed || pipe->Device->Gone || pipe->Closed ||
            x->CancelRequested || hc->ShutLatched) {
            RemoveEntryList(entry);
            x->StageState = HCD_STAGE_S_NONE;
            *end = 1;
            goto out;
        }
        if (pipe->StageBlockPass == pass) {
            continue;
        }
        owner = pipe->Exclusive;
        if (owner != NULL && owner != x && x->Seq > owner->Seq) {
            RemoveEntryList(entry);
            x->StageState = HCD_STAGE_S_NONE;
            x->State = HCD_XFER_HELD;
            x->Mapped = 0;
            InsertTailList(&pipe->Held, &x->Link);
            continue;
        }
        if (!hcdStageTake(hc, x)) {
            /* Whatever a failed take was given goes back with it. */
            (VOID)hcdStageGiveLocked(hc, x);
            pipe->StageBlockPass = pass;
            if (!x->StageWaited) {
                x->StageWaited = 1;
                hc->StageWaits++;
                if (x->Control) {
                    hc->StageControlWaits++;
                }
            }
            continue;
        }
        RemoveEntryList(entry);
        x->StageCopied = 0;
        x->StageEvent = 0;
        x->StageState = x->In ? HCD_STAGE_S_READY : HCD_STAGE_S_FILLING;
        if (x->Chunk > hc->StageTdBytesMax) {
            hc->StageTdBytesMax = x->Chunk;
        }
        if (x->Sg.List.SgElementCount > hc->StageTdElementsMax) {
            hc->StageTdElementsMax = x->Sg.List.SgElementCount;
        }
        goto out;
    }
    x = NULL;
out:
    RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, stageIrql);
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    return x;
}

/*
 * An admitted OUT's bytes into its staging. On a window that would not
 * map, the TD gives its staging back and goes back to the head of the
 * queue, its pipe held back for the rest of the pass and the retry timer
 * set; it ends instead, x->Status set, when it must (hcdStageMustEnd:
 * past the give-up NO_MEMORY). Returns 1 when the TD is ready to publish,
 * 0 when it went back (*ended: it ends instead).
 */
ULONG hcdStageFill(PXHCI_CORE hc, PHCD_XFER x, ULONG pass,
                          PULONG ended, PULONG moved)
{
    RDCU_TOKEN stageIrql;
    XHCI_LOCK_WORD oldIrql;
    RDCU_TOKEN stageToken;
    ULONG first;
    ULONG ok;
    LONG usbd;

    *ended = 0;
    x->StageMoved = 0;
    ok = x->In || hcdStageCopy(hc, x, 1, x->Offset, 0, x->Chunk);
    *moved = x->StageMoved;
    if (ok) {
        stageToken = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
        x->StageState = HCD_STAGE_S_READY;
        x->StageMapFails = 0;
        RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, stageToken);
        return 1;
    }
    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    stageIrql = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
    (VOID)hcdStageGiveLocked(hc, x);
    usbd = XHCI_USBD_STATUS_SUCCESS;
    if (hcdStageMustEnd(hc, x, 1, &usbd)) {
        x->StageState = HCD_STAGE_S_NONE;
        x->Status = usbd;
        *ended = 1;
    }
    /* Read before the record is queued again: from then on a cancel or
     * a drain may end it and its pipe may go, so x is not touched after
     * the locks are released on that path. */
    first = (x->StageMapFails == 1) ? 1UL : 0UL;
    if (!*ended) {
        x->StageState = HCD_STAGE_S_WAITING;
        InsertHeadList(&hc->StageQueue, &x->Link);
        x->Pipe->StageBlockPass = pass;
        hcdStageArmLocked(hc);
    }
    RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, stageIrql);
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    if (*ended && usbd == HCD_USBD_NO_MEMORY) {
        XhciLogNote(&hc->Hc, "xfer.stage.giveup", hc->StageGiveups);
    } else if (first) {
        XhciLogNote(&hc->Hc, "xfer.stage.mapfail", hc->StageMapFails);
    }
    return 0;
}

/*
 * One admission pass, as many TDs as can move, publishing each. One runs
 * at a time; a caller finding one running asks it to go round again.
 * After HCD_STAGE_PASS_BYTES the rest goes to another deferred pass.
 * Context: deferred or work, no lock held.
 */
VOID hcdStagePass(PXHCI_CORE hc)
{
    PHCD_XFER x;
    RDCU_TOKEN oldIrql;
    ULONG pass;
    ULONG copied;
    ULONG end;
    ULONG ended;
    ULONG moved;
    ULONG more;

    oldIrql = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
    if (hc->StagePassBusy) {
        hc->StagePassAgain = 1;
        RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, oldIrql);
        return;
    }
    hc->StagePassBusy = 1;
    (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->StageOwners, 1);
    RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, oldIrql);

    copied = 0;
    more = 0;
    for (;;) {
        oldIrql = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
        hc->StagePassAgain = 0;
        pass = ++hc->StagePassNo;
        RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, oldIrql);
        for (;;) {
            x = hcdStagePick(hc, pass, &end);
            if (x == NULL) {
                break;
            }
            if (end) {
                /* HcdIoMapped's refusal names the reason (Gone, the
                 * cancel, the pipe closed, the latch). */
                if (x->Status == XHCI_USBD_STATUS_SUCCESS && hc->StageClosed &&
                    !x->Pipe->Device->Gone && !x->Pipe->Closed &&
                    !x->CancelRequested && !hc->ShutLatched) {
                    x->Status = XHCI_USBD_STATUS_DEV_NOT_RESPONDING;
                }
                HcdIoMapped(hc, x, 0);
                continue;
            }
#if defined(XHCI_FLAVOUR_QEMU)
            /* The hold takes this pass with its record -
             * StagePassBusy and its count in StageOwners - and carries it
             * on (hcdStageHoldDpc). */
            if (!x->In && hcdStageHoldTake(hc, HCD_STAGE_HOLD_FILLING, x)) {
                return;
            }
#endif
            if (!hcdStageFill(hc, x, pass, &ended, &moved)) {
                copied += moved;
                if (ended) {
                    HcdIoMapped(hc, x, 0);
                }
                if (copied >= HCD_STAGE_PASS_BYTES) {
                    more = 1;
                    break;
                }
                continue;
            }
            copied += moved;
#if defined(XHCI_FLAVOUR_QEMU)
            if (hcdStageHoldTake(hc, HCD_STAGE_HOLD_READY, x)) {
                return;
            }
#endif
            HcdIoMapped(hc, x, 1);
            if (copied >= HCD_STAGE_PASS_BYTES) {
                more = 1;
                break;
            }
        }
        oldIrql = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
        if (more || !hc->StagePassAgain) {
            hc->StagePassBusy = 0;
            if (more) {
                hcdStageKickLocked(hc);
            }
            RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, oldIrql);
            break;
        }
        RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, oldIrql);
    }
    (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->StageOwners, -1);
}

/* A TD of `x` wants staging: queued in arrival order, and a pass run.
 * IRQL: <= DISPATCH_LEVEL, no lock held. */
VOID HcdStageSubmit(PXHCI_CORE hc, PHCD_XFER x)
{
    RDCU_TOKEN oldIrql;

    oldIrql = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
    x->StageState = HCD_STAGE_S_WAITING;
    x->StageKind = HCD_STAGE_K_NONE;
    x->StageCopied = 0;
    x->StageAbandon = 0;
    x->StageWaited = 0;
    x->StageMapFails = 0;
    InsertTailList(&hc->StageQueue, &x->Link);
    RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, oldIrql);
    hcdStagePass(hc);
}

/*
 * An isochronous record into its own share: its packets
 * back to back from the share's byte 0, which is packet 0's offset in the
 * client's buffer (StageIsoBase) - the packets follow one another there
 * (rdcu_hcd_urb.c and hcdIsoAdmit check it), so each lands at its client offset
 * less the base. Never queued, never retried. Returns 0 when the share
 * cannot hold it or its OUT copy cannot map at once: refused NO_MEMORY,
 * counted. IRQL: <= DISPATCH_LEVEL, no lock held.
 */
ULONG HcdStageIsoFill(PXHCI_CORE hc, PHCD_XFER x)
{
    PHCD_PIPE pipe;
    ULONG index;
    ULONG bytes;
    ULONG pa;
    ULONG n;
    ULONG ok;
    ULONG i;
    ULONG off;
    ULONG len;
    ULONG wide;
    const RDCU_ISO_PACKET *packets;

    pipe = x->Pipe;
    index = (ULONG)(x - pipe->Xfers);
    wide = HCD_ISO_WIDE(x);
    if (hc->StageClosed || pipe->StageVa == NULL ||
        pipe->IsoShareBytes == 0 ||
        (!wide && (x->StageIsoBase > x->Length ||
                   x->Length - x->StageIsoBase > pipe->IsoShareBytes))) {
        (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->IsoStageRefused, 1);
        return 0;
    }
    packets = x->Client->Packets;
    if (wide) {
        bytes = 0;
        for (i = 0; i < x->Client->PacketCount; i++) {
            off = packets[i].Offset;
            len = packets[i].Length;
            if (off > x->Length || len > x->Length - off ||
                len > pipe->IsoShareBytes - bytes) {
                (VOID)RdcuSvcAtomicAdd(
                    (volatile RDCU_U32 *)&hc->IsoStageRefused, 1);
                return 0;
            }
            bytes += len;
        }
    } else {
        bytes = x->Length - x->StageIsoBase;
    }
    off = index * pipe->IsoShareBytes;
    if (wide && (off > pipe->StageBytes ||
                 pipe->IsoShareBytes > pipe->StageBytes - off ||
                 off > 0xFFFFFFFFUL - pipe->StagePa ||
                 (bytes != 0 && bytes - 1UL >
                  0xFFFFFFFFUL - pipe->StagePa - off))) {
        (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->IsoStageRefused, 1);
        return 0;
    }
    pa = pipe->StagePa + off;
    hcdStageOne(x, HCD_STAGE_K_ISO, pipe->StageVa + index *
                                         pipe->IsoShareBytes,
                pa, pipe->IsoShareBytes);
    x->StagePage = pa & (RDCU_PAGE_SIZE - 1UL);
    x->Offset = 0;
    x->Chunk = bytes;
    n = 0;
    /* A URB of zero-length packets alone still names an address inside the
     * share for their empty TRBs (hcdIsoFill), so at least one byte. */
    if (!wide && !XhciStageRuns(x->Sg.List.SgElement, &n, HCD_SG_ELEMENTS, pa,
                                bytes != 0 ? bytes : 1UL, 0)) {
        (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->IsoStageRefused, 1);
        return 0;
    }
    x->Sg.List.SgElementCount = n;
    ok = 1;
    if (!x->In) {
        (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->StageOwners, 1);
        if (wide) {
            off = 0;
            for (i = 0; i < x->Client->PacketCount && ok; i++) {
                len = packets[i].Length;
                ok = hcdStageCopy(hc, x, 1, packets[i].Offset, off, len);
                off += len;
            }
        } else {
            ok = hcdStageCopy(hc, x, 1, x->StageIsoBase, 0, bytes);
        }
        (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->StageOwners, -1);
    }
    if (!ok) {
        (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->IsoStageRefused, 1);
        return 0;
    }
    x->StageCopied = 0;
    x->StageAbandon = 0;
    x->StageEvent = 0;
    x->StageState = HCD_STAGE_S_READY;
    return 1;
}

/* ----------------------------------------------------------------------- */
/* Publication, completion and cancellation                                 */
/* ----------------------------------------------------------------------- */

/* The TD is on the ring. In the qemu flavour every element it names is
 * checked inside its own staging (StageForeignAddress stays 0).
 * Controller lock held. */
VOID HcdStagePublishedLocked(PXHCI_CORE hc, PHCD_XFER x)
{
    RDCU_TOKEN stageIrql;
#if defined(XHCI_FLAVOUR_QEMU)
    PUSBPORT_SCATTER_GATHER_ELEMENT e;
    ULONG found;
    ULONG i;
    ULONG s;

    for (i = 0; x->Chunk != 0 && i < x->Sg.List.SgElementCount; i++) {
        e = &x->Sg.List.SgElement[i];
        found = 0;
        for (s = 0; s < x->StageCount; s++) {
            if (e->SgPhysicalAddressLo >= x->StageSegPa[s] &&
                e->SgPhysicalAddressLo - x->StageSegPa[s] <
                    x->StageSegBytes &&
                e->SgTransferLength <=
                    x->StageSegBytes -
                        (e->SgPhysicalAddressLo - x->StageSegPa[s])) {
                found = 1;
            }
        }
        if (!found) {
            hc->StageForeignAddress++;
        }
    }
#endif
    stageIrql = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
    if (x->StageState == HCD_STAGE_S_READY) {
        x->StageState = HCD_STAGE_S_PUBLISHED;
    }
    RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, stageIrql);
}

/*
 * An IN's bytes back to its client: the TD's own count, or each
 * isochronous packet's that the controller reported good (a failed or
 * unreported packet leaves the client's bytes untouched and reports
 * none), the packets read from the transfer the record carries. Only a TD
 * that retired through its Transfer Event is copied when the controller may
 * still be mastering (CommonBufferPinned): one taken off then reports no
 * bytes, its packets none. Returns 0 when the host had no mapping now.
 * Context: deferred or work, no lock held.
 */
ULONG hcdStageCopyOut(PXHCI_CORE hc, PHCD_XFER x)
{
    RDCU_XFER *t;
    PUSBPORT_ISO_TRANSFER blk;
    ULONG allowed;
    ULONG bytes;
    ULONG len;
    ULONG off;
    ULONG n;
    ULONG i;
    ULONG ok;

    allowed = (x->StageEvent || !hc->CommonBufferPinned) ? 1UL : 0UL;
    ok = 1;
    (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->StageOwners, 1);
    if (x->Isoch) {
        if ((x->Xfer.Flags & XHCI_XFER_FLAG_ISO_LOST) != 0) {
            allowed = 0;
        }
        t = x->Client;
        blk = XhciXferIsoBlockAt(x->Pipe->Iso, (ULONG)(x - x->Pipe->Xfers),
                                 x->Pipe->IsoBlockBytes);
        XhciXferIsoFinalise(&x->Xfer);
        n = t->PacketCount;
        for (i = 0; i < n && ok; i++) {
            len = blk->Packet[i].LengthTransferred;
            off = t->Packets[i].Offset;
            if (!allowed ||
                (blk->Packet[i].Status != XHCI_USBD_STATUS_SUCCESS &&
                 blk->Packet[i].Status != XHCI_USBD_STATUS_DATA_UNDERRUN)) {
                blk->Packet[i].LengthTransferred = 0;
                continue;
            }
            if (len != 0 && off >= x->StageIsoBase && off < x->Length &&
                len <= x->Length - off) {
                ok = hcdStageCopy(hc, x, 0, off, off - x->StageIsoBase, len);
            }
        }
    } else {
        bytes = x->Xfer.BytesTransferred;
        if (bytes > x->Chunk) {
            bytes = x->Chunk;
        }
        if (!allowed) {
            x->Xfer.BytesTransferred = 0;
        } else {
            ok = hcdStageCopy(hc, x, 0, x->Offset, 0, bytes);
        }
    }
    (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->StageOwners, -1);
    return ok;
}

/* Copy from requested packet positions, even after a short or failed
 * interval. The record owns the share until this pass ends. Context:
 * deferred or work, no lock held. */
static ULONG hcdStageCopyResult(PXHCI_CORE hc, PHCD_XFER x)
{
    const RDCU_XFER *t;
    PUSBPORT_ISO_TRANSFER blk;
    PUSBPORT_ISO_PACKET packet;
    ULONG allowed, i, packed, len, actual, ok;

    if (!HCD_ISO_WIDE(x)) {
        return hcdStageCopyOut(hc, x);
    }
    allowed = (x->StageEvent || !hc->CommonBufferPinned) &&
              !x->CancelRequested &&
              (x->Xfer.Flags & XHCI_XFER_FLAG_ISO_LOST) == 0;
    t = x->Client;
    blk = XhciXferIsoBlockAt(x->Pipe->Iso, (ULONG)(x - x->Pipe->Xfers),
                             x->Pipe->IsoBlockBytes);
    (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->StageOwners, 1);
    XhciXferIsoFinalise(&x->Xfer);
    packed = 0;
    ok = 1;
    for (i = 0; i < t->PacketCount && ok; i++) {
        packet = &blk->Packet[i];
        len = t->Packets[i].Length;
        actual = packet->LengthTransferred;
        if (!allowed || actual > len ||
            (packet->Status != XHCI_USBD_STATUS_SUCCESS &&
             packet->Status != XHCI_USBD_STATUS_DATA_UNDERRUN)) {
            packet->LengthTransferred = 0;
        } else {
            ok = hcdStageCopy(hc, x, 0, t->Packets[i].Offset, packed, actual);
        }
        packed += len;
    }
    (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->StageOwners, -1);
    return ok;
}

/*
 *
 * A copy-out that waits rather than runs now - its window would not map
 * (`failed`), or this pass has copied its bound - put on StageCopyQueue,
 * the retry timer set for a failure and a deferred pass owed for the bound; or
 * ended, its data dropped, when it must (hcdStageMustEnd). Decided under
 * the controller lock and StageLock (see hcdStageMustEnd). Returns 1 when
 * it was queued: the caller touches the record no further. Context:
 * deferred or work, no lock held.
 */
ULONG hcdStageCopyWait(PXHCI_CORE hc, PHCD_XFER x, ULONG failed)
{
    RDCU_TOKEN stageIrql;
    XHCI_LOCK_WORD oldIrql;
    LONG usbd;

    XhciControllerLockAcquire(&hc->Hc, &oldIrql);
    stageIrql = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
    if (!hcdStageMustEnd(hc, x, failed, &usbd)) {
        x->StageState = HCD_STAGE_S_COPY_PENDING;
        if (failed) {
            InsertTailList(&hc->StageCopyQueue, &x->Link);
            hcdStageArmLocked(hc);
        } else {
            InsertHeadList(&hc->StageCopyQueue, &x->Link);
            hcdStageKickLocked(hc);
        }
        RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, stageIrql);
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        return 1;
    }
    /* Ended: its data is lost, as a transfer error loses it. */
    RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, stageIrql);
    XhciControllerLockRelease(&hc->Hc, oldIrql);
    if (usbd == HCD_USBD_NO_MEMORY) {
        XhciLogNote(&hc->Hc, "xfer.stage.giveup", hc->StageGiveups);
    }
    x->StageAbandon = 1;
    x->Engine = 0;
    x->Status = usbd;
    return 0;
}

/*
 * A TD off the ring, on its way to complete or to its next chunk
 * (rdcu_hcd_io.c, HcdIoDeferred, before it reads the TD's outcome): an IN's
 * copy-out, then the staging back. `*budget` counts the bytes this pass
 * of the deferred work has copied; past HCD_STAGE_PASS_BYTES a copy-out
 * waits for a deferred staging pass. Returns 0 when the
 * record waits on StageCopyQueue holding its staging - its window would
 * not map, or the bound was reached - and the retry puts it back on the
 * done list. Context: deferred or work, no lock held.
 */
ULONG HcdStageComplete(PXHCI_CORE hc, PHCD_XFER x, PULONG budget)
{
    RDCU_TOKEN oldIrql;
    ULONG back;
    ULONG ok;
#if defined(XHCI_FLAVOUR_QEMU)
    ULONG held;
#endif

    if (x->StageKind == HCD_STAGE_K_NONE) {
        x->StageState = HCD_STAGE_S_NONE;
        return 1;
    }
    if (x->In && x->Engine && !x->StageCopied && !x->StageAbandon) {
        oldIrql = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
        x->StageState = HCD_STAGE_S_DRAINING;
#if defined(XHCI_FLAVOUR_QEMU)
        /* The hold keeps it DRAINING, its copy-out not made,
         * as a record waiting for a window is kept (hcdStageHoldDpc). */
        held = hcdStageHoldTakeLocked(hc, HCD_STAGE_HOLD_DRAINING, x);
#endif
        RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, oldIrql);
#if defined(XHCI_FLAVOUR_QEMU)
        if (held) {
            return 0;
        }
#endif
        if (*budget >= HCD_STAGE_PASS_BYTES) {
            if (hcdStageCopyWait(hc, x, 0)) {
                return 0;
            }
        } else {
            x->StageMoved = 0;
            ok = hcdStageCopyResult(hc, x);
            *budget += x->StageMoved;
            if (!ok && hcdStageCopyWait(hc, x, 1)) {
                return 0;
            }
        }
        x->StageCopied = 1;
    }
    oldIrql = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
    back = hcdStageGiveLocked(hc, x);
    x->StageState = HCD_STAGE_S_NONE;
    if (back) {
        hcdStageKickLocked(hc);
    }
    RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, oldIrql);
    return 1;
}

/*
 * The copy-outs waiting on StageCopyQueue, each tried once, until this
 * pass has copied HCD_STAGE_PASS_BYTES: one that maps goes back to the
 * done list; one that fails, or is left for the next pass, waits again
 * unless it must end (hcdStageCopyWait), when it goes to the done list
 * with its status, its data dropped. IRQL: DISPATCH_LEVEL, from StageDpc
 * or the retry timer's DPC.
 */
VOID hcdStageRetryCopies(PXHCI_CORE hc)
{
    LIST_ENTRY mine;
    LIST_ENTRY done;
    PLIST_ENTRY entry;
    PHCD_XFER x;
    XHCI_LOCK_WORD oldIrql;
    RDCU_TOKEN stageToken;
    ULONG copied;
    ULONG moved;
    ULONG ok;

    InitializeListHead(&mine);
    InitializeListHead(&done);
    stageToken = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
    while (!IsListEmpty(&hc->StageCopyQueue)) {
        entry = RemoveHeadList(&hc->StageCopyQueue);
        x = CONTAINING_RECORD(entry, HCD_XFER, Link);
        x->StageState = HCD_STAGE_S_DRAINING;
        InsertTailList(&mine, entry);
    }
    (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->StageOwners, 1);
    RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, stageToken);
    copied = 0;
    moved = 0;
    while (!IsListEmpty(&mine)) {
        entry = RemoveHeadList(&mine);
        x = CONTAINING_RECORD(entry, HCD_XFER, Link);
        if (copied < HCD_STAGE_PASS_BYTES) {
            x->StageMoved = 0;
            ok = hcdStageCopyResult(hc, x);
            copied += x->StageMoved;
            if (ok) {
                x->StageCopied = 1;
                InsertTailList(&done, entry);
                continue;
            }
            if (!hcdStageCopyWait(hc, x, 1)) {
                InsertTailList(&done, entry);
            }
            continue;
        }
        if (!hcdStageCopyWait(hc, x, 0)) {
            InsertTailList(&done, entry);
        }
    }
    if (!IsListEmpty(&done)) {
        XhciControllerLockAcquire(&hc->Hc, &oldIrql);
        while (!IsListEmpty(&done)) {
            entry = RemoveHeadList(&done);
            x = CONTAINING_RECORD(entry, HCD_XFER, Link);
            x->State = HCD_XFER_DONE;
            InsertTailList(&hc->DoneList, entry);
            moved++;
        }
        XhciControllerLockRelease(&hc->Hc, oldIrql);
    }
    if (moved != 0) {
        HcdIoDeferred(hc->Host);
    }
    (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->StageOwners, -1);
}

/*
 * A cancel, an abort or a drain reaching a record (rdcu_hcd_io.c, from
 * HcdIoWideStop): one waiting for staging, or a copy-out waiting for a
 * window, is taken off its queue - needing neither the controller thread
 * nor staging to come back - and put on the done list with `usbd`, its
 * data dropped; the caller runs the deferred work once it has released
 * the lock. A record whose copy runs is finished by its owner. Controller
 * lock held.
 */
VOID HcdStageCancelLocked(PXHCI_CORE hc, PHCD_XFER x, LONG usbd)
{
    RDCU_TOKEN stageIrql;
    ULONG moved;

    moved = 0;
    stageIrql = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
    if (x->StageState == HCD_STAGE_S_WAITING) {
        RemoveEntryList(&x->Link);
        x->StageState = HCD_STAGE_S_NONE;
        moved = 1;
    } else if (x->StageState == HCD_STAGE_S_COPY_PENDING) {
        RemoveEntryList(&x->Link);
        x->StageState = HCD_STAGE_S_DRAINING;
        x->StageAbandon = 1;
        moved = 1;
    }
    RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, stageIrql);
    if (moved) {
        x->Engine = 0;
        x->Status = usbd;
        x->State = HCD_XFER_DONE;
        InsertTailList(&hc->DoneList, &x->Link);
    }
}

/*
 * Staging's deferred work (record 0047, slice 8): the copy-outs a bound
 * left, and any waiting for a window, first, then a pass, admission closed
 * or not, since a pass with admission closed ends what waits. The
 * pending bit is cleared before the pass so a kick during it survives.
 * Context: serialized deferred entry, no lock held.
 */
VOID XhciStageRun(PXHCI_CORE hc)
{
    RDCU_TOKEN token;

    token = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
    if (!hc->StagePending) {
        RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, token);
        return;
    }
    hc->StagePending = 0;
#if defined(XHCI_FLAVOUR_QEMU)
    if (hcdStageHoldTakeLocked(hc, HCD_STAGE_HOLD_DPC, NULL)) {
        hc->StageHeld = 1;
        RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, token);
        return;
    }
#endif
    hc->StageRunning = 1;
    RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, token);
    hcdStageRetryCopies(hc);
    hcdStagePass(hc);
    token = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
    hc->StageRunning = 0;
    RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, token);
}

#if defined(XHCI_FLAVOUR_QEMU)
/* A pass the hold took ends as hcdStagePass ends one, and a new one runs
 * the queue on. Context: deferred, no lock held. */
VOID hcdStageHoldPassEnd(PXHCI_CORE hc)
{
    RDCU_TOKEN oldIrql;

    oldIrql = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
    hc->StagePassBusy = 0;
    RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, oldIrql);
    (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->StageOwners, -1);
    hcdStagePass(hc);
}
#endif

#if defined(XHCI_FLAVOUR_QEMU)
/*
 * The hold let go (record 0047, slice 8; its poll is the core's logical
 * timer, xhci_ctltimers.c, which took the record and a pass number under
 * the staging lock): what it kept goes on as it would have - an OUT's fill
 * and its publication (FILLING) or the publication alone (READY), the pass
 * then ended and run again; the copy-out, back to the done list as
 * hcdStageRetryCopies puts one (DRAINING); a deferred pass (DPC hold);
 * a pass kicked (WAITING, COPY_PENDING). Its
 * own count in StageOwners last. Context: deferred, no lock held.
 */
VOID hcdStageHoldLetGo(PXHCI_CORE hc, ULONG point, PHCD_XFER x, ULONG closed,
                       ULONG pass)
{
    XHCI_LOCK_WORD oldIrql;
    RDCU_TOKEN token;
    ULONG ended;
    ULONG moved;

    XHCI_DBG_VALUE("stage.hold: let go, state", point);
    XHCI_DBG_VALUE("stage.hold: let go, admission closed", closed);
    XhciLogNote(&hc->Hc, "qemu.stage.hold", (point << 8) | closed);
    switch (point) {
    case HCD_STAGE_HOLD_FILLING:
        if (hcdStageFill(hc, x, pass, &ended, &moved)) {
            HcdIoMapped(hc, x, 1);
        } else if (ended) {
            HcdIoMapped(hc, x, 0);
        }
        hcdStageHoldPassEnd(hc);
        break;
    case HCD_STAGE_HOLD_READY:
        HcdIoMapped(hc, x, 1);
        hcdStageHoldPassEnd(hc);
        break;
    case HCD_STAGE_HOLD_DRAINING:
        x->StageMoved = 0;
        if (hcdStageCopyResult(hc, x)) {
            x->StageCopied = 1;
        } else if (hcdStageCopyWait(hc, x, 1)) {
            break;
        }
        XhciControllerLockAcquire(&hc->Hc, &oldIrql);
        x->State = HCD_XFER_DONE;
        InsertTailList(&hc->DoneList, &x->Link);
        XhciControllerLockRelease(&hc->Hc, oldIrql);
        HcdIoDeferred(hc->Host);
        break;
    case HCD_STAGE_HOLD_DPC:
        hcdStageRetryCopies(hc);
        hcdStagePass(hc);
        token = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
        hc->StageHeld = 0;
        RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, token);
        break;
    default:
        hcdStageRequest(hc);
        break;
    }
    (VOID)RdcuSvcAtomicAdd((volatile RDCU_U32 *)&hc->StageOwners, -1);
}
#endif

/* ----------------------------------------------------------------------- */
/* Pipes                                                                    */
/* ----------------------------------------------------------------------- */

/* The boundary staging's blocks are asked with: the widest power of two the
 * contract's size type holds on every host. Staging cuts each run at a 64 KiB
 * line itself (XhciStageRuns), so it needs none; the contract asks for one
 * (gap D1; design record 0058, step 5, question 1145). */
#define XHCI_STAGE_DMA_BOUNDARY     0x80000000UL

/* A block of staging's given back through the contract's free while the
 * controller cannot reach it; none once the core's retention has pinned
 * the controller (HcdSvcDmaNotStopped), the host keeping every block of
 * this controller from then (RdcuSvcDmaKeep; design record 0058, step 5,
 * question 1146). IRQL: PASSIVE_LEVEL. */
static VOID hcdStageDmaFree(PXHCI_CORE hc, PVOID va, ULONG bytes)
{
    if (!hc->CommonBufferPinned) {
        RdcuSvcDmaFree((RDCU_HOST *)hc->Host, va, (RDCU_SIZE)bytes);
    }
}
/* A slab reserve: one more allocation, else a free slab of the pool
 * moved to it. IRQL: PASSIVE_LEVEL. */
static ULONG hcdStageSlabReserve(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    RDCU_TOKEN oldIrql;
    ULONG i;

    pipe->ReserveSlab = 0xFFFFFFFFUL;
    pipe->ReserveOwnVa = (PUCHAR)RdcuSvcDmaAlloc((RDCU_HOST *)hc->Host,
                                                 XHCI_STAGE_SLAB, RDCU_PAGE_SIZE,
                                                 XHCI_STAGE_DMA_BOUNDARY,
                                                 &pipe->ReserveOwnPa);
    if (pipe->ReserveOwnVa != NULL) {
        pipe->ReserveVa = pipe->ReserveOwnVa;
        pipe->ReservePa = pipe->ReserveOwnPa;
    } else {
        oldIrql = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
        for (i = 0; hc->StageSlabs != NULL && i < hc->StageSlabCount; i++) {
            if (hc->StageSlabs[i].State == HCD_STAGE_SLAB_FREE) {
                hc->StageSlabs[i].State = HCD_STAGE_SLAB_RESERVE;
                hc->StageSlabsFree--;
                pipe->ReserveSlab = i;
                pipe->ReserveVa = hc->StageSlabs[i].Va;
                pipe->ReservePa = hc->StageSlabs[i].Pa;
                break;
            }
        }
        RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, oldIrql);
        if (pipe->ReserveSlab == 0xFFFFFFFFUL) {
            return 0;
        }
    }
    pipe->ReserveKind = HCD_STAGE_RES_SLAB;
    pipe->ReserveBytes = XHCI_STAGE_SLAB;
    return 1;
}

/* The records' small buffers from `va` and `pa`, 1 KiB apart. */
static VOID hcdStageSmalls(PHCD_PIPE pipe, PUCHAR va, ULONG pa)
{
    ULONG i;

    for (i = 0; i < pipe->XferCount; i++) {
        pipe->Xfers[i].SmallVa = va + i * XHCI_STAGE_SMALL;
        pipe->Xfers[i].SmallPa = pa + i * XHCI_STAGE_SMALL;
    }
}

/*
 * A pipe's staging, taken before it is exposed: its
 * records' small buffers and a reserve - a slab for a bulk pipe, a page
 * for an interrupt or control pipe - or an isochronous pipe's shares. A
 * stream endpoint's streams get theirs with the streams
 * (HcdStageStreamsOpen). Returns USBD success, or NO_MEMORY: the pipe
 * does not open (StageNoReserve). IRQL: PASSIVE_LEVEL.
 */
LONG HcdStagePipeOpen(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    ULONG share;
    ULONG bytes;
    ULONG page;

    pipe->StageVa = NULL;
    pipe->StageBytes = 0;
    pipe->StageOwn = 0;
    pipe->ReserveKind = HCD_STAGE_RES_NONE;
    pipe->ReserveVa = NULL;
    pipe->ReserveBytes = 0;
    pipe->ReserveSlab = 0xFFFFFFFFUL;
    pipe->ReserveOwnVa = NULL;
    pipe->ReserveBusy = 0;
    pipe->StageBlockPass = 0;
    pipe->IsoShareBytes = 0;
    if (!hc->Staging) {
        /* RdcUsbDmaStaging 0: the map pump maps the client's buffer. */
        return XHCI_USBD_STATUS_SUCCESS;
    }
    if (pipe->TransferType == XHCI_PIPE_XFER_ISOCH) {
        if (pipe->Ep.MaxEsitPayload == 0) {
            /* A zero-bandwidth endpoint moves nothing (hcdIsoAdmit). */
            return XHCI_USBD_STATUS_SUCCESS;
        }
        share = (pipe->Ep.MaxEsitPayload > RDCU_PAGE_SIZE)
              ? XhciStageIsoSharePacked(pipe->IsoMaxPackets,
                                       pipe->Ep.MaxEsitPayload)
              : XhciStageIsoShare(pipe->IsoMaxPackets, pipe->Ep.MaxEsitPayload);
        if (share == 0) {
            hc->StageNoReserve++;
            return HCD_USBD_NO_MEMORY;
        }
        if (pipe->XferCount > 0xFFFFFFFFUL / share ||
            (bytes = XhciStagePages(pipe->XferCount * share)) == 0) {
            hc->StageNoReserve++;
            return HCD_USBD_NO_MEMORY;
        }
        pipe->StageVa = (PUCHAR)RdcuSvcDmaAlloc((RDCU_HOST *)hc->Host, bytes,
                                                RDCU_PAGE_SIZE,
                                                XHCI_STAGE_DMA_BOUNDARY,
                                                &pipe->StagePa);
        if (pipe->StageVa == NULL) {
            hc->StageNoReserve++;
            return HCD_USBD_NO_MEMORY;
        }
        pipe->StageBytes = bytes;
        pipe->StageOwn = 1;
        pipe->IsoShareBytes = share;
        return XHCI_USBD_STATUS_SUCCESS;
    }
    page = (pipe->TransferType == XHCI_PIPE_XFER_BULK) ? 0UL
                                                        : XHCI_STAGE_PAGE;
    bytes = XhciStagePages(page + pipe->XferCount * XHCI_STAGE_SMALL);
    pipe->StageVa = (PUCHAR)RdcuSvcDmaAlloc((RDCU_HOST *)hc->Host, bytes,
                                            RDCU_PAGE_SIZE, XHCI_STAGE_DMA_BOUNDARY,
                                            &pipe->StagePa);
    if (pipe->StageVa == NULL) {
        hc->StageNoReserve++;
        return HCD_USBD_NO_MEMORY;
    }
    pipe->StageBytes = bytes;
    pipe->StageOwn = 1;
    hcdStageSmalls(pipe, pipe->StageVa + page, pipe->StagePa + page);
    if (page != 0) {
        pipe->ReserveKind = HCD_STAGE_RES_PAGE;
        pipe->ReserveVa = pipe->StageVa;
        pipe->ReservePa = pipe->StagePa;
        pipe->ReserveBytes = XHCI_STAGE_PAGE;
        return XHCI_USBD_STATUS_SUCCESS;
    }
    if (!hcdStageSlabReserve(hc, pipe)) {
        HcdStagePipeClose(hc, pipe);
        hc->StageNoReserve++;
        return HCD_USBD_NO_MEMORY;
    }
    return XHCI_USBD_STATUS_SUCCESS;
}

/* Its staging back, with its pipe, every record free: a slab reserve of
 * the pool to the pool, the rest freed - or kept while the controller may
 * still be mastering (hcdStageDmaFree). IRQL: PASSIVE_LEVEL. */
VOID HcdStagePipeClose(PXHCI_CORE hc, PHCD_PIPE pipe)
{
    RDCU_TOKEN oldIrql;
    ULONG s;
    ULONG i;

    if (pipe->ReserveOwnVa != NULL) {
        hcdStageDmaFree(hc, pipe->ReserveOwnVa, XHCI_STAGE_SLAB);
        pipe->ReserveOwnVa = NULL;
    }
    s = pipe->ReserveSlab;
    if (pipe->ReserveKind == HCD_STAGE_RES_SLAB && s != 0xFFFFFFFFUL) {
        oldIrql = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
        if (hc->StageSlabs != NULL && s < hc->StageSlabCount &&
            hc->StageSlabs[s].State == HCD_STAGE_SLAB_RESERVE) {
            hc->StageSlabs[s].State = HCD_STAGE_SLAB_FREE;
            hc->StageSlabsFree++;
        }
        RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, oldIrql);
        pipe->ReserveSlab = 0xFFFFFFFFUL;
    }
    if (pipe->StageOwn && pipe->StageVa != NULL) {
        hcdStageDmaFree(hc, pipe->StageVa, pipe->StageBytes);
    }
    pipe->StageVa = NULL;
    pipe->StageBytes = 0;
    pipe->StageOwn = 0;
    pipe->ReserveKind = HCD_STAGE_RES_NONE;
    pipe->ReserveVa = NULL;
    pipe->ReserveBytes = 0;
    for (i = 0; i < pipe->XferCount; i++) {
        pipe->Xfers[i].SmallVa = NULL;
        pipe->Xfers[i].SmallPa = 0;
    }
}

/*
 * A stream endpoint's streams' staging, one block:
 * every stream's page reserve, then its records' small buffers. Returns
 * 0 when it cannot be had: the streams do not open. IRQL: PASSIVE_LEVEL.
 */
ULONG HcdStageStreamsOpen(PXHCI_CORE hc, PHCD_STREAMS st)
{
    PHCD_PIPE p;
    ULONG smalls;
    ULONG bytes;
    ULONG id;

    st->StageVa = NULL;
    st->StageBytes = 0;
    if (st->Count == 0 || !hc->Staging) {
        return 1;
    }
    smalls = st->Count * XHCI_STAGE_PAGE;
    bytes = XhciStagePages(smalls +
                           st->Count * HCD_STREAM_XFERS * XHCI_STAGE_SMALL);
    st->StageVa = (PUCHAR)RdcuSvcDmaAlloc((RDCU_HOST *)hc->Host, bytes,
                                          RDCU_PAGE_SIZE, XHCI_STAGE_DMA_BOUNDARY,
                                          &st->StagePa);
    if (st->StageVa == NULL) {
        hc->StageNoReserve++;
        return 0;
    }
    st->StageBytes = bytes;
    for (id = 1; id <= st->Count; id++) {
        p = st->Pipe[id];
        if (p == NULL) {
            continue;
        }
        p->StageVa = NULL;
        p->StageOwn = 0;
        p->ReserveKind = HCD_STAGE_RES_PAGE;
        p->ReserveVa = st->StageVa + (id - 1UL) * XHCI_STAGE_PAGE;
        p->ReservePa = st->StagePa + (id - 1UL) * XHCI_STAGE_PAGE;
        p->ReserveBytes = XHCI_STAGE_PAGE;
        p->ReserveSlab = 0xFFFFFFFFUL;
        p->ReserveOwnVa = NULL;
        p->ReserveBusy = 0;
        hcdStageSmalls(p,
                       st->StageVa + smalls +
                           (id - 1UL) * HCD_STREAM_XFERS * XHCI_STAGE_SMALL,
                       st->StagePa + smalls +
                           (id - 1UL) * HCD_STREAM_XFERS * XHCI_STAGE_SMALL);
    }
    return 1;
}

/* The streams' block back with them (every record free). IRQL:
 * PASSIVE_LEVEL. */
VOID HcdStageStreamsClose(PXHCI_CORE hc, PHCD_STREAMS st)
{
    if (st == NULL || st->StageVa == NULL) {
        return;
    }
    hcdStageDmaFree(hc, st->StageVa, st->StageBytes);
    st->StageVa = NULL;
    st->StageBytes = 0;
}

/* ----------------------------------------------------------------------- */
/* The controller (record 0047, slice 8)                                    */
/* ----------------------------------------------------------------------- */

/*
 * At a start after the host has supplied its copy capacity: staging's
 * words of the last start cleared, the test build's hold
 * set for this start, the queues emptied; with staging off, admission left
 * closed and 0 returned, every transfer going through the host's map pump;
 * else the test build's injected map failures set and 1 returned. Context:
 * work; no lock held; staging's admission closed.
 */
ULONG XhciStageOpen(PXHCI_CORE hc)
{
    hc->StageSlabs = NULL;
    hc->StageSlabCount = 0;
    hc->StageSlabsFree = 0;
    hc->StageCtlVa = NULL;
    hc->StageCtlBusy = 0;
    hc->StagePassBusy = 0;
    hc->StagePassAgain = 0;
    hc->StageTimerArmed = 0;
    hc->StageRetryMs = HCD_STAGE_RETRY_FIRST_MS;
    hc->StageSlabsShort = 0;
    hc->StageSlabsHigh = 0;
    hc->StageNoReserve = 0;
    hc->StageWaits = 0;
    hc->StageControlWaits = 0;
    hc->StageReserveTakes = 0;
    hc->StageSmallTakes = 0;
    hc->StageSharedTakes = 0;
    hc->StageMapFails = 0;
    hc->StageGiveups = 0;
    hc->StageWindowMaps = 0;
    hc->StageCopyBytesLo = 0;
    hc->StageCopyBytesHi = 0;
    hc->StageCopyTicks = 0;
    hc->StageCopyLongest = 0;
    hc->StageTdBytesMax = 0;
    hc->StageTdElementsMax = 0;
    hc->StageForeignAddress = 0;
    hc->IsoStageRefused = 0;
    hc->StageMapInject = 0;
#if defined(XHCI_FLAVOUR_QEMU)
    /* The hold, once this start; a hold of an earlier start was joined at
     * its stop (XhciStageDrain). */
    hc->StageHoldPoint = HCD_STAGE_QEMU_HOLD(hc->StageOptions.QemuFault);
    hc->StageHoldPhase = HCD_STAGE_HOLD_IDLE;
    hc->StageHoldX = NULL;
    hc->StageHoldPolls = 0;
    XhciLogNote(&hc->Hc, "qemu.stage.hold.point", hc->StageHoldPoint);
#endif
    InitializeListHead(&hc->StageQueue);
    InitializeListHead(&hc->StageCopyQueue);
    if (!hc->Staging) {
        /* Staging off: no pool, no window and admission left closed; every
         * transfer goes through the host's map pump. */
        (VOID)RdcuSvcAtomicXchg((volatile RDCU_U32 *)&hc->StageClosed, 1);
        XhciLogNote(&hc->Hc, "stage.pool.slabs", 0);
        return 0;
    }
#if defined(XHCI_FLAVOUR_QEMU)
    hc->StageMapInject = HCD_STAGE_QEMU_MAPFAIL(hc->StageOptions.QemuFault);
#endif
    return 1;
}

/*
 * The second step, with staging on: the shared pool's slabs, one
 * allocation each up to the budget (the test build's limit taken), its
 * capacity what was granted (StageSlabsShort counts the rest); the control
 * slab, mandatory as every reserve is - a control data stage longer than
 * its pipe's page has nowhere else it is sure of. Context: work; no lock
 * held.
 */
VOID XhciStageOpenPool(PXHCI_CORE hc)
{
    RDCU_DEVADDR pa;
    PUCHAR va;
    ULONG wanted;
    ULONG i;

    wanted = XhciStagePoolSlabs(hc->StageOptions.StagePoolFound, hc->StageOptions.StagePoolValue);
#if defined(XHCI_FLAVOUR_QEMU)
    if (hc->StageOptions.QemuPool != HCD_STAGE_QEMU_POOL_NONE &&
        hc->StageOptions.QemuPool < wanted) {
        wanted = hc->StageOptions.QemuPool;
    }
#endif
    if (wanted != 0) {
        hc->StageSlabs = (PHCD_STAGE_SLAB)RdcuSvcMemAlloc(
            wanted * (ULONG)sizeof(HCD_STAGE_SLAB));
        if (hc->StageSlabs == NULL) {
            hc->StageSlabsShort = wanted;
            wanted = 0;
        }
    }
    for (i = 0; i < wanted; i++) {
        va = (PUCHAR)RdcuSvcDmaAlloc((RDCU_HOST *)hc->Host, XHCI_STAGE_SLAB,
                                     RDCU_PAGE_SIZE, XHCI_STAGE_DMA_BOUNDARY, &pa);
        if (va == NULL) {
            hc->StageSlabsShort = wanted - i;
            break;
        }
        hc->StageSlabs[i].Va = va;
        hc->StageSlabs[i].Pa = pa;
        hc->StageSlabs[i].State = HCD_STAGE_SLAB_FREE;
        hc->StageSlabCount++;
    }
    hc->StageSlabsFree = hc->StageSlabCount;
    hc->StageCtlVa = (PUCHAR)RdcuSvcDmaAlloc((RDCU_HOST *)hc->Host,
                                             XHCI_STAGE_SLAB, RDCU_PAGE_SIZE,
                                             XHCI_STAGE_DMA_BOUNDARY,
                                             &hc->StageCtlPa);
}

/*
 * The last step records the pool and opens admission. RDCU_E_NOMEM if
 * there is no control slab or the host provides no copy capacity.
 * Context: work; no lock held.
 */
RDCU_STATUS XhciStageOpenEnd(PXHCI_CORE hc, ULONG capacity)
{
    RDCU_TOKEN token;

    XhciLogNote(&hc->Hc, "stage.pool.value",
                hc->StageOptions.StagePoolFound ? hc->StageOptions.StagePoolValue : 0xFFFFFFFFUL);
    XhciLogNote(&hc->Hc, "stage.pool.slabs", hc->StageSlabCount);
    XhciLogNote(&hc->Hc, "stage.pool.short", hc->StageSlabsShort);
    XhciLogNote(&hc->Hc, "stage.control", hc->StageCtlVa != NULL ? 1UL
                                                                 : 0UL);
    XhciLogNote(&hc->Hc, "stage.windows", capacity);
#if defined(XHCI_FLAVOUR_QEMU)
    XhciLogNote(&hc->Hc, "qemu.stage.pool", hc->StageOptions.QemuPool);
    XhciLogNote(&hc->Hc, "qemu.stage.fault", hc->StageOptions.QemuFault);
#endif
    if (capacity == 0 || hc->StageCtlVa == NULL) {
        return RDCU_E_NOMEM;
    }
    token = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
    hc->StageDeferredClosed = 0;
    (VOID)RdcuSvcAtomicXchg((volatile RDCU_U32 *)&hc->StageClosed, 0);
    RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, token);
    return RDCU_OK;
}

/* No more admission, from a stop that cannot prove the controller
 * stopped (HcdSvcDmaNotStopped, below) or a stop's drain; a pass is
 * kicked so waiting TDs end now. Context: deferred or work, staging lock
 * not held. */
VOID HcdStageCloseAdmission(PXHCI_CORE hc)
{
    RDCU_TOKEN token;

    token = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
    if (RdcuSvcAtomicXchg((volatile RDCU_U32 *)&hc->StageClosed, 1) == 0) {
        hcdStageKickLocked(hc);
    }
    RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, token);
}

/*
 * At a stop, before anything staging uses is freed (record 0039, section
 * 3.2: the end of the stop): admission closed, the retry timer cancelled,
 * then wait for any pending, running or held deferred pass, the retry
 * timer and every owner of a pass, copy or publication. Deferred runs and
 * hold timers continue during the wait. Stop accepting kicks only once
 * they have all discharged.
 * Context: work, the lowest level, no lock held.
 */
VOID XhciStageDrain(PXHCI_CORE hc)
{
    RDCU_TOKEN token;

    token = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
    (VOID)RdcuSvcAtomicXchg((volatile RDCU_U32 *)&hc->StageClosed, 1);
    XhciStageRetryCancelLocked(hc);
    if (!IsListEmpty(&hc->StageQueue) || !IsListEmpty(&hc->StageCopyQueue)) {
        hcdStageKickLocked(hc);
    }
    while (hc->StagePending || hc->StageRunning || hc->StageHeld ||
           hc->StageTimerSet != 0 || hc->StageOwners != 0) {
        RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, token);
        HcdIoWaitTick(hc->Host);
        token = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
    }
    hc->StageDeferredClosed = 1;
    RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, token);
}

/* The readings, at a stop (record 0047, slice 8); the host adds its own.
 * Context: work, no lock held. */
VOID XhciStageNotes(PXHCI_CORE hc)
{
    XhciLogNote(&hc->Hc, "stage.slabs.high", hc->StageSlabsHigh);
    XhciLogNote(&hc->Hc, "stage.takes.small", hc->StageSmallTakes);
    XhciLogNote(&hc->Hc, "stage.takes.shared", hc->StageSharedTakes);
    XhciLogNote(&hc->Hc, "stage.takes.reserve", hc->StageReserveTakes);
    XhciLogNote(&hc->Hc, "stage.waits", hc->StageWaits);
    XhciLogNote(&hc->Hc, "stage.waits.control", hc->StageControlWaits);
    XhciLogNote(&hc->Hc, "stage.noreserve", hc->StageNoReserve);
    XhciLogNote(&hc->Hc, "stage.td.bytes.max", hc->StageTdBytesMax);
    XhciLogNote(&hc->Hc, "stage.td.elements.max", hc->StageTdElementsMax);
    XhciLogNote(&hc->Hc, "stage.copy.bytes.lo", hc->StageCopyBytesLo);
    XhciLogNote(&hc->Hc, "stage.copy.bytes.hi", hc->StageCopyBytesHi);
    XhciLogNote(&hc->Hc, "stage.copy.ticks", hc->StageCopyTicks);
    XhciLogNote(&hc->Hc, "stage.copy.longest", hc->StageCopyLongest);
    XhciLogNote(&hc->Hc, "stage.window.maps", hc->StageWindowMaps);
    XhciLogNote(&hc->Hc, "stage.map.fails", hc->StageMapFails);
    XhciLogNote(&hc->Hc, "stage.giveups", hc->StageGiveups);
    XhciLogNote(&hc->Hc, "stage.iso.refused", hc->IsoStageRefused);
#if defined(XHCI_FLAVOUR_QEMU)
    XhciLogNote(&hc->Hc, "stage.foreign", hc->StageForeignAddress);
    XHCI_DBG_VALUE("stage: window maps", hc->StageWindowMaps);
    XHCI_DBG_VALUE("stage: window map failures", hc->StageMapFails);
#endif
}

/*
 * At a stop, after XhciStageDrain and every device's going (record 0039,
 * section 3.4): the pool's slabs and the control slab freed - or kept for
 * the boot while the controller may still be mastering (hcdStageDmaFree
 * reads the core's pin) - and the slab table freed (record 0047,
 * slice 8). The host can free its mapping resources after release.
 * Context: work, no lock held.
 */
VOID XhciStageClose(PXHCI_CORE hc)
{
    RDCU_TOKEN token;
    PHCD_STAGE_SLAB slabs;
    ULONG count;
    ULONG i;

    token = RdcuSvcStageLock((RDCU_HOST *)hc->Host);
    slabs = hc->StageSlabs;
    count = hc->StageSlabCount;
    hc->StageSlabs = NULL;
    hc->StageSlabCount = 0;
    hc->StageSlabsFree = 0;
    RdcuSvcStageUnlock((RDCU_HOST *)hc->Host, token);
    for (i = 0; slabs != NULL && i < count; i++) {
        hcdStageDmaFree(hc, slabs[i].Va, XHCI_STAGE_SLAB);
    }
    XhciMemFree(slabs);
    if (hc->StageCtlVa != NULL) {
        hcdStageDmaFree(hc, hc->StageCtlVa, XHCI_STAGE_SLAB);
        hc->StageCtlVa = NULL;
    }
}

/*
 * The DMA retention (record 0034, step 5; record 0039, section 5): the one
 * path each proof that fails takes - a stop or a refused start whose halt
 * was not seen (XhciFailClosedDma), the containment without its proof, the
 * terminal release unproven, the test build's unproven stop. The pin first,
 * then staging's admission closed, and only then the host told
 * (RdcuSvcDmaKeep), since the contract has the core close its own
 * admission before that notice; from it the host keeps every block of this
 * controller for the rest of the run. Told at each call, the notice being
 * one the host may take more than once; the kick is made once.
 * Context: deferred or work; the controller lock not held. Never waits.
 */
VOID HcdSvcDmaNotStopped(PXHCI_EXTENSION ext)
{
    PXHCI_CORE hc;

    if (ext == NULL) {
        return;
    }
    hc = XhciCoreFromExt(ext);
    hc->CommonBufferPinned = 1;
    /* No TD is admitted, no staging handed out, from here. */
    HcdStageCloseAdmission(hc);
    RdcuSvcDmaKeep((RDCU_HOST *)hc->Host);
}

