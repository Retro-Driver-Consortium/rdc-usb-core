/*
 * test_xhci_stagecopy.c - host test of the xHCI core's staging copies
 * (src/xhci/xhci_staging.c, hcdStageBytes, hcdStageMove,
 * hcdStageCopy and hcdStageCopyOut; design record 0047, slice 4), on a
 * fake host:
 *
 * - the core's C byte mover against a byte loop, and on x86 against the
 *   string-move routine from rdc-usb-windows's src/wdm/rdcu_hcd_stage.c
 *   (hcdStageBytes, x86 leg, fingerprinted in
 *   docs/provenance/range-sources.tsv under record 0047, slice 4), over
 *   random lengths and alignments, guard bytes on both sides;
 * - a copy into and out of staging through the host's mapping
 *   (RdcuSvcXbufMap): the bytes at their places across staging segments,
 *   at most XHCI_STAGE_XBUF_BYTES a mapping, each mapping given back once,
 *   the staging lock not held while the host maps; a mapping refused part
 *   way (0 returned, what moved counted, the failure counted);
 * - a copy-out: a bulk IN's bytes capped at its chunk; nothing copied, and
 *   none reported, when the controller may still be mastering and the TD
 *   did not retire through its event; an isochronous IN's good packets
 *   copied from the transfer's offsets, a failed packet's bytes dropped;
 *   the owners' count back to zero.
 *
 * xhci_staging.c is built in this unit with its pure half xhci_stage.c, as
 * test_xhci_dmakeep.c builds it, with that test's stubs for the rest.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif
#if defined(XHCI_STAGING_C_PATH)
#include XHCI_STAGING_C_PATH
#else
#include "../../src/xhci/xhci_staging.c"
#endif
#include "../../src/xhci/xhci_stage.c"
#include "../../src/xhci/hcd_svc.h"

static int Fails;
static const char *Case = "";

#define CHECK(cond, what) \
    do { if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

/* ---- The fake host ------------------------------------------------- */

static XHCI_CORE Core;
static int HostToken;
static ULONG Kicks;
static ULONG Keeps;
static ULONG KeepHost;
static ULONG KeepSawPin;
static ULONG KeepSawClosed;
static ULONG KeepAfterKick;
static ULONG LockHeld;
static ULONG KeepUnderLock;
static ULONG Stray;

static UCHAR Client[0x30000];
static UCHAR Seg0[0x10000];
static UCHAR Seg1[0x10000];
static UCHAR Seg2[0x10000];
static RDCU_XFER Xfer;
static RDCU_ISO_PACKET Packets[8];
static HCD_PIPE Pipe;
static HCD_USB_DEVICE Device;
static ULONG KickDuringMap;
static ULONG CallsDuringPass;
static ULONG ExpectPublication;
static ULONG Publications;
static UCHAR Blocks[HCD_ISO_PIPE_XFERS * 1024];
static ULONG StageLocked;
static ULONG Maps;
static ULONG Unmaps;
static ULONG MapsUnderLock;
static ULONG MapBiggest;
static ULONG MapRefuseAt;       /* the mapping (1-based) refused; 0 none */
static ULONG MapUnbalanced;
static PVOID Mapped;

RDCU_TOKEN RdcuSvcStageLock(RDCU_HOST *host)
{
    CHECK(host == (RDCU_HOST *)&HostToken && !StageLocked,
          "the staging lock names the host and is not recursive");
    StageLocked++;
    return 0;
}

void RdcuSvcStageUnlock(RDCU_HOST *host, RDCU_TOKEN token)
{
    (void)host;
    (void)token;
    StageLocked--;
}

RDCU_STATUS RdcuSvcXbufMap(RDCU_HOST *host, RDCU_XFER *xfer,
                           RDCU_SIZE offset, RDCU_SIZE length, void **va)
{
    CHECK(host == (RDCU_HOST *)&HostToken, "the mapping names the host");
    CHECK(xfer == &Xfer, "the mapping names the record's transfer");
    Maps++;
    if (KickDuringMap) {
        RDCU_TOKEN token;

        KickDuringMap = 0;
        CHECK(Core.StageRunning && !Core.StagePending && Core.StageOwners != 0,
              "copy is inside the running pass");
        token = RdcuSvcStageLock(host);
        hcdStageKickLocked(&Core);
        RdcuSvcStageUnlock(host, token);
        CallsDuringPass++;
    }
    if (StageLocked != 0 || LockHeld) {
        MapsUnderLock++;
    }
    if (length > MapBiggest) {
        MapBiggest = length;
    }
    if (Mapped != NULL) {
        MapUnbalanced++;
    }
    if (MapRefuseAt != 0 && Maps == MapRefuseAt) {
        *va = NULL;
        return RDCU_E_BUSY;
    }
    *va = Client + offset;
    Mapped = *va;
    return RDCU_OK;
}

void RdcuSvcXbufUnmap(RDCU_HOST *host, RDCU_XFER *xfer, void *va)
{
    (void)host;
    (void)xfer;
    Unmaps++;
    if (va != Mapped) {
        MapUnbalanced++;
    }
    Mapped = NULL;
}

VOID HcdTscRead(PULONG lo, PULONG hi)
{
    *lo = 0;
    *hi = 0;
}

PUSBPORT_ISO_TRANSFER XhciXferIsoBlockAt(PVOID base, ULONG index,
                                         ULONG stride)
{
    return (PUSBPORT_ISO_TRANSFER)((PUCHAR)base + index * stride);
}

VOID XhciXferIsoFinalise(PXHCI_TRANSFER transfer)
{
    (void)transfer;
}

void RdcuSvcDmaKeep(RDCU_HOST *host)
{
    Keeps++;
    if (host == (RDCU_HOST *)&HostToken) {
        KeepHost++;
    }
    if (Core.CommonBufferPinned == 1) {
        KeepSawPin++;
    }
    if (Core.StageClosed == 1) {
        KeepSawClosed++;
    }
    if (Kicks != 0) {
        KeepAfterKick++;
    }
    if (LockHeld) {
        KeepUnderLock++;
    }
}

/* Staging's open, drain and close (record 0047, slice 8): not reached
 * here, each call counted. */
static ULONG OpenStray;
void *RdcuSvcMemAlloc(RDCU_SIZE bytes) { (VOID)bytes; OpenStray++; return NULL; }
VOID XhciMemFree(PVOID p) { (VOID)p; OpenStray++; }
VOID HcdIoWaitTick(struct _HCD_CONTROLLER *hc) { (VOID)hc; OpenStray++; }
VOID XhciStageRetryCancelLocked(PXHCI_CORE hc) { (VOID)hc; OpenStray++; }

void RdcuSvcKick(RDCU_HOST *host)
{
    CHECK(host == (RDCU_HOST *)&HostToken, "the kick names the host");
    Kicks++;
}

RDCU_U32 RdcuSvcAtomicXchg(volatile RDCU_U32 *p, RDCU_U32 value)
{
    RDCU_U32 old;

    old = *p;
    *p = value;
    return old;
}

RDCU_U32 RdcuSvcAtomicAdd(volatile RDCU_U32 *p, RDCU_I32 delta)
{
    *p += (RDCU_U32)delta;
    return *p;
}

/* ---- The rest of staging's calls: never reached by a retention ------ */

VOID XhciLogNote(PXHCI_EXTENSION ext, const char *label, ULONG value)
{
    (void)ext;
    (void)label;
    (void)value;
    Stray++;
}

VOID XhciControllerLockAcquire(PXHCI_EXTENSION ext, XHCI_LOCK_WORD *oldIrql)
{
    (void)ext;
    *oldIrql = 0;
    CHECK(!LockHeld && !StageLocked, "lock order is controller before staging");
    LockHeld = 1;
}

VOID XhciControllerLockRelease(PXHCI_EXTENSION ext, XHCI_LOCK_WORD oldIrql)
{
    (void)ext;
    (void)oldIrql;
    LockHeld = 0;
}

VOID XhciStageRetryArmLocked(PXHCI_CORE hc, ULONG ms)
{
    (void)hc;
    (void)ms;
    Stray++;
}

ULONG HcdTolNow(struct _HCD_CONTROLLER *hc)
{
    (void)hc;
    Stray++;
    return 0;
}

VOID HcdIoMapped(PXHCI_CORE hc, PHCD_XFER x, ULONG ok)
{
    (void)hc;
    (void)x;
    (void)ok;
    Stray++;
}

VOID HcdIoDeferred(struct _HCD_CONTROLLER *hc)
{
    (void)hc;
    if (!ExpectPublication) {
        Stray++;
        return;
    }
    Publications++;
    CHECK(Core.StageRunning && Core.StageOwners != 0,
          "copy remains owned through publication");
    CHECK(!StageLocked && !LockHeld && Mapped == NULL,
          "publication follows unmap and lock release");
}

/* The contract's DMA blocks, staging's since design record 0058, step 5. */
void *RdcuSvcDmaAlloc(RDCU_HOST *host, RDCU_SIZE size, RDCU_SIZE align,
                      RDCU_SIZE boundary, RDCU_DEVADDR *devaddr)
{
    (void)host;
    (void)size;
    (void)align;
    (void)boundary;
    *devaddr = 0;
    Stray++;
    return NULL;
}

void RdcuSvcDmaFree(RDCU_HOST *host, void *p, RDCU_SIZE size)
{
    (void)host;
    (void)p;
    (void)size;
    Stray++;
}

/* ---- The cases ------------------------------------------------------ */


/* ---- The x86 string-move routine of the host, for the comparison ---- */

#if defined(_M_IX86) || defined(__386__)
#define HAVE_HOST_MOVER 1
static VOID hostBytes(PUCHAR dst, const UCHAR *src, ULONG n)
{
    __asm {
        push esi
        push edi
        mov esi, src
        mov edi, dst
        mov ecx, n
        mov edx, ecx
        shr ecx, 2
        cld
        rep movsd
        mov ecx, edx
        and ecx, 3
        rep movsb
        pop edi
        pop esi
    }
}
#endif

static ULONG Seed = 2026;
static ULONG Rand(ULONG n)
{
    Seed = Seed * 1103515245UL + 12345UL;
    return (Seed >> 8) % n;
}

static VOID TestMover(VOID)
{
    static UCHAR src[512];
    static UCHAR a[600];
    static UCHAR b[600];
    static UCHAR c[600];
    ULONG round;
    ULONG n;
    ULONG so;
    ULONG doff;
    ULONG i;
    ULONG bad;

    Case = "the C mover";
    bad = 0;
    for (round = 0; round < 20000; round++) {
        n = Rand(300);
        so = Rand(8);
        doff = Rand(8);
        for (i = 0; i < sizeof(src); i++) {
            src[i] = (UCHAR)Rand(256);
        }
        memset(a, 0xA5, sizeof(a));
        memset(b, 0xA5, sizeof(b));
        memset(c, 0xA5, sizeof(c));
        hcdStageBytes(a + 16 + doff, src + so, n);
        for (i = 0; i < n; i++) {
            b[16 + doff + i] = src[so + i];
        }
#if defined(HAVE_HOST_MOVER)
        hostBytes(c + 16 + doff, src + so, n);
#else
        memcpy(c, b, sizeof(c));
#endif
        if (memcmp(a, b, sizeof(a)) != 0 || memcmp(a, c, sizeof(a)) != 0) {
            bad++;
        }
    }
    CHECK(bad == 0, "the same bytes as a byte loop and as the host's routine, guards untouched");
}

static PHCD_XFER Record(ULONG in, ULONG segBytes)
{
    PHCD_XFER x;
    ULONG i;

    memset(&Core, 0, sizeof(Core));
    Core.Host = &HostToken;
    memset(&Pipe, 0, sizeof(Pipe));
    memset(&Device, 0, sizeof(Device));
    Pipe.Device = &Device;
    InitializeListHead(&Core.StageQueue);
    InitializeListHead(&Core.StageCopyQueue);
    InitializeListHead(&Core.DoneList);
    memset(&Xfer, 0, sizeof(Xfer));
    memset(Packets, 0, sizeof(Packets));
    memset(Blocks, 0, sizeof(Blocks));
    memset(Seg0, 0, sizeof(Seg0));
    memset(Seg1, 0, sizeof(Seg1));
    memset(Seg2, 0, sizeof(Seg2));
    for (i = 0; i < sizeof(Client); i++) {
        Client[i] = (UCHAR)(i * 7 + (i >> 9));
    }
    Pipe.Iso = (struct _HCD_ISO_BLOCK *)Blocks;
    Pipe.IsoBlockBytes = 1024;
    Pipe.XferCount = HCD_ISO_PIPE_XFERS;
    x = &Pipe.Xfers[1];
    memset(x, 0, sizeof(*x));
    x->Pipe = &Pipe;
    x->Client = &Xfer;
    x->In = in;
    x->StageSegBytes = segBytes;
    x->StageSeg[0] = Seg0;
    x->StageSeg[1] = Seg1;
    x->StageSeg[2] = Seg2;
    Xfer.Packets = Packets;
    StageLocked = 0;
    Maps = 0;
    Unmaps = 0;
    MapsUnderLock = 0;
    MapBiggest = 0;
    MapRefuseAt = 0;
    MapUnbalanced = 0;
    Mapped = NULL;
    Stray = 0;
    Kicks = KickDuringMap = CallsDuringPass = Publications = ExpectPublication = 0;
    return x;
}

static ULONG StagedAt(ULONG off, ULONG segBytes)
{
    PUCHAR seg[3];

    seg[0] = Seg0;
    seg[1] = Seg1;
    seg[2] = Seg2;
    return seg[off / segBytes][off % segBytes];
}

static VOID TestCopy(VOID)
{
    PHCD_XFER x;
    ULONG i;
    ULONG bad;

    Case = "a fill across segments";
    x = Record(0, 0x1000);
    CHECK(hcdStageCopy(&Core, x, 1, 100, 50, 0x2345) == 1, "copied");
    bad = 0;
    for (i = 0; i < 0x2345; i++) {
        if (StagedAt(50 + i, 0x1000) != Client[100 + i]) {
            bad++;
        }
    }
    CHECK(bad == 0, "the client's bytes at their places in staging");
    CHECK(Maps == 1 && Unmaps == 1 && MapUnbalanced == 0, "one mapping, given back");
    CHECK(MapsUnderLock == 0 && StageLocked == 0, "the staging lock not held while the host maps");
    CHECK(Core.StageCopyBytesLo == 0x2345 && x->StageMoved == 0x2345, "the bytes counted");
    CHECK(Core.StageMapFails == 0, "no failure");

    Case = "a copy-out past one mapping's bound";
    x = Record(1, 0x10000);
    for (i = 0; i < 0x18000; i++) {
        ((i < 0x10000) ? Seg0 : Seg1)[i & 0xFFFF] = (UCHAR)(i ^ 0x5A);
    }
    CHECK(hcdStageCopy(&Core, x, 0, 0x100, 0, 0x18000) == 1, "copied");
    bad = 0;
    for (i = 0; i < 0x18000; i++) {
        if (Client[0x100 + i] != (UCHAR)(i ^ 0x5A)) {
            bad++;
        }
    }
    CHECK(bad == 0, "staging's bytes back at the client's places");
    CHECK(Maps == 2 && Unmaps == 2 && MapUnbalanced == 0, "two mappings, each given back");
    CHECK(MapBiggest == XHCI_STAGE_XBUF_BYTES, "none past the contract's bound");

    Case = "a mapping refused part way";
    x = Record(0, 0x10000);
    MapRefuseAt = 2;
    CHECK(hcdStageCopy(&Core, x, 1, 0, 0, 0x18000) == 0, "0: retried later");
    CHECK(Maps == 2 && Unmaps == 1 && MapUnbalanced == 0, "the refused one not given back");
    CHECK(x->StageMoved == 0x10000 && Core.StageCopyBytesLo == 0x10000, "what moved counted");
    CHECK(Core.StageMapFails == 1, "the failure counted");

    Case = "nothing to copy";
    x = Record(0, 0x1000);
    CHECK(hcdStageCopy(&Core, x, 1, 0, 0, 0) == 1 && Maps == 0, "no mapping");
}

static VOID TestCopyOut(VOID)
{
    PHCD_XFER x;
    PUSBPORT_ISO_TRANSFER blk;

    Case = "a bulk IN's copy-out";
    x = Record(1, 0x1000);
    x->Chunk = 300;
    x->Offset = 1000;
    x->Xfer.BytesTransferred = 500;
    Seg0[0] = 0x11;
    Seg0[299] = 0x22;
    CHECK(hcdStageCopyOut(&Core, x) == 1, "copied");
    CHECK(Client[1000] == 0x11 && Client[1299] == 0x22, "its chunk at its offset");
    CHECK(Client[1300] == (UCHAR)(1300 * 7 + (1300 >> 9)), "no byte past its chunk");
    CHECK(Core.StageOwners == 0, "the owners' count back");

    Case = "a copy-out the controller may still master";
    x = Record(1, 0x1000);
    Core.CommonBufferPinned = 1;
    x->StageEvent = 0;
    x->Chunk = 300;
    x->Xfer.BytesTransferred = 300;
    CHECK(hcdStageCopyOut(&Core, x) == 1, "nothing to do");
    CHECK(Maps == 0 && x->Xfer.BytesTransferred == 0, "nothing copied and none reported");

    Case = "a copy-out after its event, the controller pinned";
    x = Record(1, 0x1000);
    Core.CommonBufferPinned = 1;
    x->StageEvent = 1;
    x->Chunk = 10;
    x->Xfer.BytesTransferred = 10;
    CHECK(hcdStageCopyOut(&Core, x) == 1 && Maps == 1, "copied");

    Case = "an isochronous IN's copy-out";
    x = Record(1, 0x1000);
    x->Isoch = 1;
    x->Length = 600;
    x->StageIsoBase = 100;
    Xfer.PacketCount = 2;
    Packets[0].Offset = 100;
    Packets[1].Offset = 400;
    blk = XhciXferIsoBlockAt(Pipe.Iso, 1, Pipe.IsoBlockBytes);
    blk->Packet[0].Status = XHCI_USBD_STATUS_DATA_UNDERRUN;
    blk->Packet[0].LengthTransferred = 4;
    blk->Packet[1].Status = (XHCI_USBD_STATUS)0xC0000011L;
    blk->Packet[1].LengthTransferred = 9;
    Seg0[0] = 0x77;
    Seg0[300] = 0x88;
    CHECK(hcdStageCopyOut(&Core, x) == 1, "copied");
    CHECK(Client[100] == 0x77, "a good packet from its share's place to its offset");
    CHECK(Client[400] != 0x88, "a failed packet's bytes not copied");
    CHECK(blk->Packet[1].LengthTransferred == 0, "a failed packet reports none");
    CHECK(Maps == 1, "one mapping, for the good packet");

    Case = "an isochronous IN invalidated before copy-out";
    x->Xfer.Flags = XHCI_XFER_FLAG_ISO_LOST;
    x->StageEvent = 1;
    Seg0[0] = 0x99;
    CHECK(hcdStageCopyOut(&Core, x) == 1, "no copy owed");
    CHECK(Maps == 1 && Client[100] == 0x77 &&
          blk->Packet[0].LengthTransferred == 0,
          "even a pending copy with old bytes must discard them");
}

static VOID TestDeferredCopy(VOID)
{
    PHCD_XFER x;
    XHCI_LOCK_WORD token;

    Case = "kick during deferred copy";
    x = Record(1, 0x1000);
    x->Chunk = 4;
    x->Xfer.BytesTransferred = 4;
    x->Engine = 1;
    Seg0[0] = 0x6A;
    CHECK(hcdStageCopyWait(&Core, x, 0) == 1, "bounded copy queues a pass");
    KickDuringMap = ExpectPublication = 1;
    XhciStageRun(&Core);
    CHECK(CallsDuringPass == 1 && Kicks == 2 && Core.StagePending,
          "a new kick survives the copy pass");
    CHECK(Publications == 1 && Maps == 1 && Unmaps == 1 && !MapsUnderLock &&
          Client[0] == 0x6A, "one copied result published");
    CHECK(!Core.StageRunning && !Core.StageOwners && Core.StagePassNo == 1,
          "the first pass returns its owners");
    XhciStageRun(&Core);
    CHECK(Core.StagePassNo == 2 && !Core.StagePending && Publications == 1,
          "one further pass without publishing the result twice");
    XhciControllerLockAcquire(&Core.Hc, &token);
    HcdStageCancelLocked(&Core, x, HCD_USBD_CANCELED);
    XhciControllerLockRelease(&Core.Hc, token);
    CHECK(Core.DoneList.Flink == &x->Link && x->Link.Flink == &Core.DoneList &&
          !x->StageAbandon && Publications == 1,
          "cancel after publication does not publish the record again");

    Case = "cancel a copy before publication";
    x = Record(1, 0x1000);
    x->Chunk = 4;
    x->Xfer.BytesTransferred = 4;
    x->Engine = 1;
    CHECK(hcdStageCopyWait(&Core, x, 0) == 1, "bounded copy queues a pass");
    XhciControllerLockAcquire(&Core.Hc, &token);
    HcdStageCancelLocked(&Core, x, HCD_USBD_CANCELED);
    XhciControllerLockRelease(&Core.Hc, token);
    XhciStageRun(&Core);
    CHECK(!Maps && !Publications && Core.DoneList.Flink == &x->Link &&
          x->StageAbandon && !Core.StagePending && !Core.StageOwners,
          "cancelled record is published once by the cancel path");
}

static VOID TestBudgetRequeue(VOID)
{
    PHCD_XFER x;
    ULONG budget;

    Case = "copy-out requeued at the pass budget";
    x = Record(1, 0x1000);
    x->StageKind = HCD_STAGE_K_SMALL;
    x->Chunk = 4;
    x->Xfer.BytesTransferred = 4;
    x->Engine = 1;
    Seg0[0] = 0x6A;
    budget = HCD_STAGE_PASS_BYTES;
    CHECK(HcdStageComplete(&Core, x, &budget) == 0,
          "a full budget defers the copy-out");
    CHECK(Kicks == 1 && Core.StagePending && !Maps &&
          Core.StageCopyQueue.Flink == &x->Link &&
          x->StageState == HCD_STAGE_S_COPY_PENDING,
          "the production requeue kicks once before any copy");
    ExpectPublication = 1;
    XhciStageRun(&Core);
    CHECK(Kicks == 1 && !Core.StagePending && IsListEmpty(&Core.StageCopyQueue),
          "the retry consumes the queued copy without another kick");
    CHECK(Publications == 1 && Maps == 1 && Unmaps == 1 &&
          Core.DoneList.Flink == &x->Link && x->StageCopied && Client[0] == 0x6A,
          "the retry copies and publishes the result once");
}

/* Single-threaded model of a staged bulk or interrupt TD admission. */
static VOID TestStageChunk(VOID)
{
    HCD_STAGE_SLAB slabs[16];
    XHCI_RING ring;
    PHCD_XFER x;
    ULONG i;
    ULONG pass;

    x = Record(1, 0x1000);
    ring.Trbs = 64;
    Pipe.Ring = &ring;
    Pipe.Exclusive = x;
    Pipe.MaxPacketSize = 1024;
    Pipe.Ep.MaxBurstSize = 2;
    x->Length = 17UL * XHCI_STAGE_SLAB;
    x->Offset = 0;
    Core.Hc.PacketAlign = 1;
    Core.StageSlabs = slabs;
    Case = "staging cap and packet cut";
    for (pass = 0; pass < 2; pass++) {
        memset(slabs, 0, sizeof(slabs));
        Core.StageSlabCount = Core.StageSlabsFree = pass ? 14 : 16;
        for (i = 0; i < Core.StageSlabCount; i++) {
            slabs[i].State = HCD_STAGE_SLAB_FREE;
            slabs[i].Pa = 0x101000UL + i * 2UL * XHCI_STAGE_SLAB;
            slabs[i].Va = Seg0;
        }
        CHECK(hcdStageTake(&Core, x), "staged chunk fits");
        CHECK(x->StageCount == (pass ? 14UL : 15UL) &&
              x->Sg.List.SgElementCount <= 31, "stage accounts for two TRBs per slab");
        CHECK(x->Chunk == x->StageCount * XHCI_STAGE_SLAB,
              "non-final staged chunk uses whole packets");
    }
    Core.StageSlabs = NULL;
}

static VOID TestStreamPageReserve(VOID)
{
    XHCI_RING ring;
    PHCD_XFER x;

    Case = "SuperSpeed stream reserve";
    x = Record(1, 0x1000);
    ring.Trbs = 1024;
    Pipe.Ring = &ring;
    Pipe.StreamId = 1;
    Pipe.Exclusive = x;
    Pipe.MaxPacketSize = 1024;
    Pipe.Ep.MaxBurstSize = 15;
    Pipe.ReserveKind = HCD_STAGE_RES_PAGE;
    Pipe.ReserveVa = Seg0;
    Pipe.ReservePa = 0x101000UL;
    Pipe.ReserveBytes = XHCI_STAGE_PAGE;
    x->Length = 2UL * XHCI_STAGE_PAGE;
    x->Offset = 0;
    Core.Hc.PacketAlign = 1;
    CHECK(hcdStageTake(&Core, x) && x->StageKind == HCD_STAGE_K_RESERVE &&
          x->Chunk == 4096, "stream page reserve guarantees progress");
}

int main(void)
{
    TestMover();
    TestCopy();
    TestCopyOut();
    TestDeferredCopy();
    TestBudgetRequeue();
    TestStageChunk();
    TestStreamPageReserve();
    CHECK(Stray == 0, "nothing else of staging reached");
    CHECK(OpenStray == 0, "staging's open, drain and close not reached");
    if (Fails != 0) {
        printf("test_xhci_stagecopy: %d failures\n", Fails);
        return 1;
    }
    printf("test_xhci_stagecopy: 0 failures\n");
    return 0;
}
