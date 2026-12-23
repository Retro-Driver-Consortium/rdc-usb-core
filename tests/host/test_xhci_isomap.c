/* Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng. */
/* Wide pipe records are provisioned by the fixture. The contract submit
 * goes through the adapter, core fill, real transfer engine and real ring. */
#undef main
#define main adapter_main
#define XhciXferIsoBlockAt UnusedXhciXferIsoBlockAt
#define XhciXferQueueRemove UnusedXhciXferQueueRemove
#include "test_xhci_adapt.c"
#undef XhciXferIsoBlockAt
#undef XhciXferQueueRemove
#undef main
#if defined(RDCU_TEST_WRAPPED)
#define main RdcuTestMain
#endif

static ULONG IsoChecks;
#define ISO_CHECK(cond, what) do { IsoChecks++; CHECK(cond, what); } while (0)

static union {
    ULONG Align;
    UCHAR Bytes[65536];
} IsoBlocks;
static XHCI_TRB IsoRing[259];
static RDCU_DEVADDR IsoPages[64];

static void busy_retry(PHCD_PIPE iso)
{
    OWN first;
    OWN second;
    RDCU_ISO_PACKET firstPackets[2];
    XHCI_TRB before[64];
    PHCD_XFER held;
    PXHCI_TRANSFER head;
    ULONG enqueue;
    ULONG i;

    iso->IsoWideRing = 1;
    iso->IsoMaxPackets = 2;
    iso->IsoBlockBytes = hcdIsoRunBlockBytes(2, 65536, 0);
    Core->IsoWideRings = 1;
    ISO_CHECK(XhciRingInit(iso->Ring, IsoRing, 0x10000, 64,
                          XHCI_RING_KIND_ISOCH) == XHCI_RING_OK, "retry ring init");
    XhciXferQueueInit(iso->Queue);
    for (i = 0; i < 64; i++) {
        IsoPages[i] = 0x20000UL + i * 0x2000UL;
    }
    isoOwn(&first, iso, 2, RDCU_ISO_ASAP, 0);
    first.X.Pages = IsoPages;
    first.X.PageCount = 64;
    first.X.PageOffset = 4095;
    first.X.Length = 131072;
    memset(firstPackets, 0, sizeof(firstPackets));
    firstPackets[0].Length = firstPackets[1].Length = 65536;
    firstPackets[1].Offset = 65536;
    first.X.Packets = firstPackets;
    ISO_CHECK(submit(&first) == RDCU_OK && iso->Queue->Count == 1, "first fills 34 slots");
    head = iso->Queue->Head;
    if (head == NULL) {
        return;
    }
    memcpy(before, IsoRing, sizeof(before));
    enqueue = iso->Ring->Enqueue;
    isoOwn(&second, iso, 2, RDCU_ISO_ASAP, 0);
    second.X.Pages = IsoPages;
    second.X.PageCount = 64;
    second.X.PageOffset = 4095;
    second.X.Length = 131072;
    IsoPk[0].Length = IsoPk[1].Length = 65536;
    IsoPk[1].Offset = 65536;
    ISO_CHECK(submit(&second) == RDCU_OK && iso->RingWait && !IsListEmpty(&iso->Held),
              "temporarily busy request waits");
    if (!IsListEmpty(&iso->Held)) {
        held = CONTAINING_RECORD(iso->Held.Flink, HCD_XFER, Link);
        ISO_CHECK(held->Mapped && held->State == HCD_XFER_HELD,
                  "RingWait keeps the request mapped");
    }
    ISO_CHECK(iso->Ring->Enqueue == enqueue && memcmp(before, IsoRing, sizeof(before)) == 0,
              "busy submit preserves the physical ring");
    ISO_CHECK(XhciRingRetireIsoGroup(iso->Ring, head->LastIndex) == XHCI_RING_OK,
              "first group reclaimed");
    HcdIoRetireLocked(Core, HcdIoXferOf(head));
    deferred();
    ISO_CHECK(first.Calls == 1 && second.Calls == 0 && iso->Queue->Count == 1,
              "completion retries the held request in order");
    ISO_CHECK(!iso->RingWait && IsListEmpty(&iso->Held), "retry clears RingWait");
    head = iso->Queue->Head;
    if (head != NULL) {
        HcdIoRetireLocked(Core, HcdIoXferOf(head));
        deferred();
    }
}

static void active_payloads(PHCD_PIPE iso)
{
    static const ULONG payloads[] = { 49152, 65536, 524288, 1024, 1024, 1024 };
    static const ULONG slots[] = { 62, 62, 257, 62, 112, 62 };
    static const ULONG counts[] = { 3, 2, 1, 62, 112, 62 };
    static const ULONG trbs[] = { 5, 2, 8, 62, 112, 32 };
    OWN transfer;
    RDCU_ISO_INFO info;
    ULONG row;
    ULONG i;
    ULONG wide;
    ULONG count;
    ULONG bytes;

    for (row = 0; row < sizeof(payloads) / sizeof(payloads[0]); row++) {
        wide = payloads[row] > RDCU_PAGE_SIZE;
        count = counts[row];
        bytes = wide ? payloads[row] : 64;
        Core->Hc.IsoTbcEnabled = row == 2;
        iso->IsoWideRing = wide;
        iso->Ep.MaxEsitPayload = payloads[row];
        iso->IsoMaxPackets = count;
        iso->IsoBlockBytes = wide ? hcdIsoRunBlockBytes(count, bytes, 0)
                                  : XhciXferIsoBlockBytes(count);
        ISO_CHECK(iso->IsoBlockBytes * HCD_ISO_PIPE_XFERS <= sizeof(IsoBlocks),
                  "record backing covers the admitted count");
        ISO_CHECK(XhciRingInit(iso->Ring, IsoRing, 0x10000, slots[row] + 2,
                              XHCI_RING_KIND_ISOCH) == XHCI_RING_OK,
                  "active pipe ring init");
        XhciXferQueueInit(iso->Queue);
        ISO_CHECK(RdcuPipeIsoInfo((RDCU_PIPE *)(PVOID)iso->Host, &info) == RDCU_OK &&
                  info.MaxPacketBytes == payloads[row] && info.MaxPackets == count,
                  "public limits agree with packet backing");
        isoOwn(&transfer, iso, count + 1, RDCU_ISO_ASAP, 0);
        ISO_CHECK(isoRefused(&transfer) == RDCU_E_PARAM, "over count refused");
        if (row == 5) {
            /* A 32-packet request at the DOS/VxD lower edge of the pool. */
            count = 32;
        }
        isoOwn(&transfer, iso, count, RDCU_ISO_ASAP, 0);
        transfer.X.Length = count * bytes;
        for (i = 0; i < count; i++) {
            IsoPk[i].Offset = i * bytes;
            IsoPk[i].Length = bytes;
        }
        ISO_CHECK(submit(&transfer) == RDCU_OK && iso->Queue->Count == 1,
                  "admitted packet count reaches the real ring");
        if (iso->Queue->Head == NULL) {
            deferred();
            continue;
        }
        ISO_CHECK(iso->Queue->Head->TrbCount == trbs[row],
                  "real ring holds the aligned request");
        if (row == 2) {
            ISO_CHECK(((IsoRing[0].Status >> 17) & 31UL) == 31UL,
                      "512 KiB submit publishes extended TBC");
        }
        HcdIoRetireLocked(Core, HcdIoXferOf(iso->Queue->Head));
        deferred();
    }
}

static void narrow_direct_grant(PHCD_PIPE iso)
{
    enum { Packets = 56 };
    OWN transfer;
    ULONG listed;
    ULONG i;

    Core->IsoQueueMs = 1;
    iso->IsoMaxPackets = Packets;
    iso->IsoBlockBytes = XhciXferIsoBlockBytes(Packets);
    for (listed = 0; listed <= 1; listed++) {
        ISO_CHECK(XhciRingInit(iso->Ring, IsoRing, 0x10000, 114,
                              XHCI_RING_KIND_ISOCH) == XHCI_RING_OK,
                  "opt-in legacy page with 112 positions");
        XhciXferQueueInit(iso->Queue);
        isoOwn(&transfer, iso, Packets, RDCU_ISO_ASAP, 0);
        transfer.X.Length = (Packets - 1) * RDCU_PAGE_SIZE + 4;
        transfer.X.DevAddr = 0x20FFFEUL;
        if (listed) {
            transfer.X.DevAddr = 0;
            transfer.X.Pages = IsoPages;
            transfer.X.PageCount = Packets + 1;
            transfer.X.PageOffset = RDCU_PAGE_SIZE - 2;
            for (i = 0; i <= Packets; i++) {
                IsoPages[i] = 0x20000UL + i * 2UL * RDCU_PAGE_SIZE;
            }
        }
        for (i = 0; i < Packets; i++) {
            IsoPk[i].Offset = i * RDCU_PAGE_SIZE;
            IsoPk[i].Length = 4;
        }
        ISO_CHECK(submit(&transfer) == RDCU_OK && iso->Queue->Count == 1,
                  "contract submits a full legacy grant spanning more than 32 pages");
        if (iso->Queue->Head != NULL) {
            ISO_CHECK(iso->Queue->Head->TrbCount == (listed ? 112UL : 60UL),
                      "contiguous and page-listed DMA split at their actual boundaries");
            HcdIoRetireLocked(Core, HcdIoXferOf(iso->Queue->Head));
        }
        deferred();
    }
    Core->IsoQueueMs = 0;
}

#define FULL_GRANT 512UL
#define MOST_GRANT XHCI_XFER_MAX_ISO_QUEUE_PACKETS
#define DEEP_GRANT 328UL
#define DEEP_RING_TRBS (2UL * DEEP_GRANT + 3UL)

static struct {
    HCD_ISO_ARENA Arena;
    XHCI_ISO_SLOT More[MOST_GRANT - 1];
} DeepArena;
static XHCI_TRB DeepRing[2 * MOST_GRANT + 3];
static RDCU_ISO_PACKET FullPackets[MOST_GRANT + 1];
static OWN DeepRequest[HCD_ISO_DEEP_XFERS];
static RDCU_ISO_PACKET DeepPacket[HCD_ISO_DEEP_XFERS][14];

static void deep_groups(void)
{
    PHCD_PIPE pipe;
    ULONG bytes;
    ULONG i;
    ULONG index;
    RDCU_STATUS status;

    bytes = XhciPipeRecordBytes(HCD_ISO_DEEP_XFERS) +
            HcdPipeHostBytes(HCD_ISO_DEEP_XFERS, 0);
    pipe = (PHCD_PIPE)RdcuSvcMemAlloc(bytes);
    if (pipe == NULL) {
        ISO_CHECK(0, "allocate the deep records");
        return;
    }
    HcdPipeHostInit(pipe, Dev, HCD_ISO_DEEP_XFERS, 0);
    pipe->TransferType = XHCI_PIPE_XFER_ISOCH;
    pipe->Dci = 5;
    pipe->EndpointAddress = 0x03;
    pipe->IsoMaxPackets = DEEP_GRANT;
    pipe->Iso = (PHCD_ISO_BLOCK)(PVOID)&DeepArena.Arena;
    pipe->Ep.Interval = 3;
    pipe->Ep.MaxPacketSize = pipe->Ep.MaxEsitPayload = 1023;
    pipe->Ring = &pipe->OwnRing;
    pipe->Queue = &pipe->OwnQueue;
    Dev->Pipes[5] = pipe;
    Core->IsoQueueMs = 320;
    HcdIsoSlotsInit(&DeepArena.Arena, DEEP_GRANT);
    XhciXferQueueInit(pipe->Queue);
    ISO_CHECK(XhciRingInit(pipe->Ring, DeepRing, 0x10000UL, DEEP_RING_TRBS,
                           XHCI_RING_KIND_ISOCH) == XHCI_RING_OK, "deep segment");
    for (i = 0; i < HCD_ISO_DEEP_XFERS; i++) {
        isoOwn(&DeepRequest[i], pipe, i < 8 ? 13UL : 14UL, RDCU_ISO_ASAP, 0);
        memcpy(DeepPacket[i], IsoPk, DeepRequest[i].X.PacketCount * sizeof(IsoPk[0]));
        DeepRequest[i].X.Packets = DeepPacket[i];
        status = submit(&DeepRequest[i]);
        ISO_CHECK(status == RDCU_OK, "submit a nonempty deep group through the contract");
    }
    ISO_CHECK(pipe->Queue->Count == HCD_ISO_DEEP_XFERS &&
              IsListEmpty(&pipe->Held) && pipe->Exclusive == NULL,
              "24 nonempty requests reach the ring without a completion");
    ISO_CHECK(XhciRingCapacity(pipe->Ring) - XhciRingFree(pipe->Ring) == DEEP_GRANT &&
              DeepArena.Arena.Free == 0, "all packet slots are in use");

    WorkCallbackOk = 1;
    FhSetContext(FH_CTX_WORK);
    ISO_CHECK(RdcuXferCancel((RDCU_PIPE *)(PVOID)pipe->Host) == RDCU_OK,
              "the contract abort cancels the queued groups");
    deferred();
    for (i = 0; i < HCD_ISO_DEEP_XFERS; i++) {
        ISO_CHECK(DeepRequest[i].Calls == 1 && DeepRequest[i].Status == RDCU_E_CANCELLED,
                  "each cancelled group is returned exactly once");
    }
    ISO_CHECK(DeepArena.Arena.Free == DEEP_GRANT && listed(pipe) == 0,
              "completion returns all packet slots and adapter records");
    index = DeepArena.Arena.Head;
    for (i = 0; i < DEEP_GRANT && index < DEEP_GRANT; i++) {
        index = DeepArena.Arena.Slots[index].Next;
    }
    ISO_CHECK(i == DEEP_GRANT && index == XHCI_ISO_SLOT_END,
              "the recovered free chain has exactly 328 distinct slots");
    FhSetContext(FH_CTX_DEFERRED);

    /* Reuse returned records and slots for a maximum-size build. */
    pipe->IsoMaxPackets = FULL_GRANT;
    HcdIsoSlotsInit(&DeepArena.Arena, FULL_GRANT);
    ISO_CHECK(XhciRingInit(pipe->Ring, DeepRing, 0x10000UL, 2 * FULL_GRANT + 3,
                          XHCI_RING_KIND_ISOCH) == XHCI_RING_OK, "512-packet ring");
    for (i = 0; i < FULL_GRANT + 1; i++) {
        FullPackets[i].Offset = i * 100UL;
        FullPackets[i].Length = 100UL;
    }
    {
        OWN request;
        PXHCI_ISO_INDEXED record;
        PHCD_XFER active;

        isoOwn(&request, pipe, FULL_GRANT, RDCU_ISO_ASAP, 0);
        request.X.Packets = FullPackets;
        ISO_CHECK(submit(&request) == RDCU_OK && pipe->Queue->Count == 1,
                  "contract accepts a single 512-packet transfer");
        record = NULL;
        if (pipe->Queue->Head != NULL) {
            active = HcdIoXferOf(pipe->Queue->Head);
            record = HCD_ISO_RECORD(active);
            ISO_CHECK(record->CursorIndex == FULL_GRANT - 1 &&
                      record->CursorSlot == record->Tail &&
                      record->CursorLinkReads >= FULL_GRANT - 1 &&
                      record->CursorLinkReads <= 8 * FULL_GRANT,
                      "512-packet build walks a linear number of links through its own chain");
        }
        FhSetContext(FH_CTX_WORK);
        ISO_CHECK(RdcuXferCancel(request.X.Pipe) == RDCU_OK,
                  "cancel via the contract before reusing the arena");
        deferred();
        ISO_CHECK(request.Calls == 1 && record != NULL &&
                  record->CursorSlot == XHCI_ISO_SLOT_END,
                  "returned record drops its cursor");
        FhSetContext(FH_CTX_DEFERRED);
    }
    {
        OWN extra;

        isoOwn(&extra, pipe, FULL_GRANT + 1, RDCU_ISO_ASAP, 0);
        extra.X.Packets = FullPackets;
        ISO_CHECK(submit(&extra) == RDCU_E_PARAM && extra.Calls == 0 &&
                  pipe->Queue->Count == 0 && DeepArena.Arena.Free == FULL_GRANT,
                  "contract check refuses a 513-packet request");
    }
    {
        static RDCU_DEVADDR pages[511];
        OWN split;

        pipe->IsoMaxPackets = 510;
        pipe->Ep.Interval = 0;
        HcdIsoSlotsInit(&DeepArena.Arena, 510);
        ISO_CHECK(XhciRingInit(pipe->Ring, DeepRing, 0x10000UL, 1023,
                              XHCI_RING_KIND_ISOCH) == XHCI_RING_OK,
                  "initialize the clamped deep segment");
        isoOwn(&split, pipe, 510, RDCU_ISO_ASAP, 0);
        for (i = 0; i < 511; i++) {
            pages[i] = 0x20000UL + i * 8192UL;
            FullPackets[i].Offset = i * 4096UL;
            FullPackets[i].Length = 2;
        }
        split.X.Packets = FullPackets;
        split.X.Pages = pages;
        split.X.PageCount = 511;
        split.X.PageOffset = 4095;
        split.X.Length = FullPackets[509].Offset + 2;
        ISO_CHECK(submit(&split) == RDCU_OK && pipe->Queue->Count == 1 &&
                  XhciRingFree(pipe->Ring) == 1 && DeepArena.Arena.Free == 0,
                  "publish 510 split packets using 1020 TRBs");
        FhSetContext(FH_CTX_WORK);
        ISO_CHECK(RdcuXferCancel(split.X.Pipe) == RDCU_OK,
                  "cancel the transfer at the clamped grant");
        deferred();
        ISO_CHECK(split.Calls == 1 && split.Status == RDCU_E_CANCELLED &&
                  DeepArena.Arena.Free == 510,
                  "release the entire clamped arena after cancellation");
        FhSetContext(FH_CTX_DEFERRED);
    }
    {
        /* 1,024 packets at 125 us: one request of all of them within the
         * adapter's 2 MiB, one past it, and the same depth in requests of 64
         * packets of 3,072 bytes. */
        OWN most;
        ULONG k;

        pipe->IsoMaxPackets = MOST_GRANT;
        pipe->Ep.MaxPacketSize = 1024;
        pipe->Ep.MaxEsitPayload = 3072;
        for (k = 0; k < 3; k++) {
            HcdIsoSlotsInit(&DeepArena.Arena, MOST_GRANT);
            ISO_CHECK(XhciRingInit(pipe->Ring, DeepRing, 0x10000UL,
                                  2 * MOST_GRANT + 3, XHCI_RING_KIND_ISOCH) ==
                          XHCI_RING_OK, "1,024-packet ring");
            for (i = 0; i < MOST_GRANT + 1; i++) {
                FullPackets[i].Offset = i * (k == 2 ? 3072UL : 2048UL);
                FullPackets[i].Length = k == 2 ? 3072UL : 2048UL;
            }
            isoOwn(&most, pipe, MOST_GRANT, RDCU_ISO_ASAP, 0);
            most.X.Packets = FullPackets;
            most.X.Length = 2048UL * 1024UL + (k == 1 ? 1UL : 0UL);
            if (k == 2) {
                for (i = 0; i < 16; i++) {
                    isoOwn(&DeepRequest[i], pipe, 64, RDCU_ISO_ASAP, 0);
                    DeepRequest[i].X.Packets = FullPackets;
                    DeepRequest[i].X.Length = 64UL * 3072UL;
                    ISO_CHECK(submit(&DeepRequest[i]) == RDCU_OK,
                              "a camera's request of 64 packets");
                }
                ISO_CHECK(pipe->Queue->Count == 16 && DeepArena.Arena.Free == 0,
                          "sixteen of them fill the grant");
                most.X.PacketCount = 1;
                most.X.Length = 3072;
                ISO_CHECK(submit(&most) == RDCU_OK && pipe->Queue->Count == 16,
                          "the next waits for packet slots");
            } else {
                ISO_CHECK(submit(&most) == (k ? RDCU_E_PARAM : RDCU_OK) &&
                          pipe->Queue->Count == (k ? 0UL : 1UL),
                          "one request of the whole grant, up to 2 MiB");
            }
            if (k != 1) {
                FhSetContext(FH_CTX_WORK);
                ISO_CHECK(RdcuXferCancel((RDCU_PIPE *)(PVOID)pipe->Host) == RDCU_OK,
                          "cancel the full queue");
                deferred();
                ISO_CHECK(most.Calls == 1 && most.Status == RDCU_E_CANCELLED &&
                          DeepArena.Arena.Free == MOST_GRANT &&
                          pipe->Queue->Count == 0,
                          "every request and packet slot comes back");
                FhSetContext(FH_CTX_DEFERRED);
            }
        }
    }
    {
        OWN held;
        PHCD_XFER active;
        PXHCI_ISO_INDEXED record;

        pipe->Paused = 1;
        isoOwn(&held, pipe, 1, RDCU_ISO_ASAP, 0);
        ISO_CHECK(submit(&held) == RDCU_OK && pipe->Queue->Count == 0,
                  "paused pipe claims a record before mapping");
        active = recOf(pipe, &held);
        if (active != NULL) {
            record = HCD_ISO_RECORD(active);
            ISO_CHECK(record->CursorIndex == 0 && record->CursorSlot == record->Head &&
                      record->Head != XHCI_ISO_SLOT_END && record->CursorLinkReads == 0,
                      "taking another chain resets the cursor before the first lookup");
        } else {
            ISO_CHECK(0, "the paused request owns a packet chain");
        }
        FhSetContext(FH_CTX_WORK);
        ISO_CHECK(RdcuXferCancel(held.X.Pipe) == RDCU_OK, "cancel the held request");
        deferred();
        FhSetContext(FH_CTX_DEFERRED);
    }
    Dev->Pipes[5] = NULL;
    Core->IsoQueueMs = 0;
    XhciMemFree(pipe);
}

/* A camera's plan for a 2,048-byte alternate at 125 us: 29 requests of 32
 * packets in 64 KiB each. The pipe's 32 records and 1,024 packet slots take
 * them all, and what comes after waits in the adapter. */
static void camera_plan(void)
{
    static OWN request[HCD_ISO_DEEP_MOST_XFERS + 1];
    static RDCU_ISO_PACKET packets[HCD_ISO_DEEP_MOST_XFERS + 1][32];
    PHCD_PIPE pipe;
    ULONG i, k, bad;

    pipe = (PHCD_PIPE)RdcuSvcMemAlloc(
        XhciPipeRecordBytes(HCD_ISO_DEEP_MOST_XFERS) +
        HcdPipeHostBytes(HCD_ISO_DEEP_MOST_XFERS, 0));
    ISO_CHECK(pipe != NULL, "allocate 32 records");
    if (pipe == NULL) {
        return;
    }
    HcdPipeHostInit(pipe, Dev, HCD_ISO_DEEP_MOST_XFERS, 0);
    pipe->TransferType = XHCI_PIPE_XFER_ISOCH;
    pipe->Dci = 5;
    pipe->EndpointAddress = 0x03;
    pipe->IsoMaxPackets = MOST_GRANT;
    pipe->Iso = (PHCD_ISO_BLOCK)(PVOID)&DeepArena.Arena;
    pipe->Ep.Interval = 0;
    pipe->Ep.MaxPacketSize = 1024;
    pipe->Ep.MaxEsitPayload = 2048;
    pipe->Ring = &pipe->OwnRing;
    pipe->Queue = &pipe->OwnQueue;
    Dev->Pipes[5] = pipe;
    Core->IsoQueueMs = 320;
    HcdIsoSlotsInit(&DeepArena.Arena, MOST_GRANT);
    XhciXferQueueInit(pipe->Queue);
    ISO_CHECK(XhciRingInit(pipe->Ring, DeepRing, 0x10000UL, 2 * MOST_GRANT + 3,
                          XHCI_RING_KIND_ISOCH) == XHCI_RING_OK, "camera ring");
    for (i = 0; i <= HCD_ISO_DEEP_MOST_XFERS; i++) {
        isoOwn(&request[i], pipe, 32, RDCU_ISO_ASAP, 0);
        for (k = 0; k < 32; k++) {
            packets[i][k].Offset = k * 2048UL;
            packets[i][k].Length = 2048UL;
            packets[i][k].Actual = 0xEEEEUL;
            packets[i][k].Status = RDCU_E_PARAM;
        }
        request[i].X.Packets = packets[i];
        request[i].X.Length = 65536UL;
        ISO_CHECK(submit(&request[i]) == RDCU_OK, "a camera's request of 64 KiB");
        if (i == 28) {
            ISO_CHECK(pipe->Queue->Count == 29 && IsListEmpty(&pipe->Held) &&
                      DeepArena.Arena.Free == 96,
                      "the whole plan of 116 ms is on the ring");
        }
    }
    ISO_CHECK(pipe->Queue->Count == HCD_ISO_DEEP_MOST_XFERS &&
              DeepArena.Arena.Free == 0, "32 requests fill the grant");
    WorkCallbackOk = 1;
    FhSetContext(FH_CTX_WORK);
    ISO_CHECK(RdcuXferCancel((RDCU_PIPE *)(PVOID)pipe->Host) == RDCU_OK,
              "the contract abort takes them all");
    deferred();
    for (i = 0; i <= HCD_ISO_DEEP_MOST_XFERS; i++) {
        ISO_CHECK(request[i].Calls == 1 && request[i].Status == RDCU_E_CANCELLED,
                  "each request comes back once, the waiting one too");
        for (k = bad = 0; k < 32; k++) {
            bad += packets[i][k].Status != RDCU_E_CANCELLED ||
                   packets[i][k].Actual != 0 ||
                   packets[i][k].Offset != k * 2048UL ||
                   packets[i][k].Length != 2048UL;
        }
        ISO_CHECK(bad == 0, "each request's own packets are answered");
    }
    FhSetContext(FH_CTX_DEFERRED);
    Dev->Pipes[5] = NULL;
    Core->IsoQueueMs = 0;
    XhciMemFree(pipe);
}

int main(void)
{
    PHCD_PIPE iso;
    OWN transfer;
    ULONG i, reading;
    RDCU_STATUS status;

    caseStart("wide ISO map and publication");
    rig();
    Obj->AtOnce = 1;
    iso = isoPipe(5);
    iso->Ep.MaxEsitPayload = 65536;
    iso->Ep.MaxPacketSize = 1024;
    iso->Ep.MaxBurstSize = 15;
    iso->Iso = (struct _HCD_ISO_BLOCK *)IsoBlocks.Bytes;
    iso->IsoBlockBytes = hcdIsoRunBlockBytes(5, 65536, 0);
    ISO_CHECK(iso->IsoBlockBytes * HCD_ISO_PIPE_XFERS <= sizeof(IsoBlocks),
              "fixture has room for all records and their tails");
    Core->Hc.HcInfo.HciVersion = XHCI_HCIVERSION_1_0;

    for (reading = 0; reading < 9; reading++) {
        ISO_CHECK(XhciRingInit(iso->Ring, IsoRing, 0x10000UL, 64,
                               XHCI_RING_KIND_ISOCH) == XHCI_RING_OK,
                  "initialize real ring");
        XhciXferQueueInit(iso->Queue);
        isoOwn(&transfer, iso, 4, RDCU_ISO_ASAP, 0);
        for (i = 0; i < 64; i++) {
            IsoPages[i] = 0x20000UL + i * 0x2000UL;
        }
        transfer.X.Length = 180000;
        IsoPk[0].Length = 49152;
        IsoPk[1].Offset = 49152;
        IsoPk[1].Length = 65536;
        IsoPk[2].Offset = 120000;
        IsoPk[2].Length = 4097;
        IsoPk[3].Offset = 126976;
        IsoPk[3].Length = 4098;
        if (reading == 0 || reading == 5 || reading == 6) {
            transfer.X.Pages = IsoPages;
            transfer.X.PageCount = 64;
            transfer.X.PageOffset = 4095;
        } else if (reading == 1) {
            transfer.X.DevAddr = 0x21FFFUL;
        } else if (reading == 2) {
            for (i = 0; i < 4; i++) {
                IsoPk[i].Length = 0;
            }
            transfer.X.DevAddr = 0;
        } else if (reading == 3) {
            transfer.X.DevAddr = 0xFFFF0000UL;
        }
        if (reading == 4) {
            transfer.X.Length = 0x200001UL;
        } else if (reading == 5) {
            transfer.X.Length = 0x200000UL;
            transfer.X.PageCount = 513;
        } else if (reading == 6) {
            transfer.X.PageCount = 10;
        } else if (reading == 7) {
            transfer.X.DevAddr = 0x30000UL;
            IsoPk[0].Length = IsoPk[2].Length = IsoPk[3].Length = 0;
            IsoPk[1].Offset = 65536;
            IsoPk[2].Offset = 140000;
            IsoPk[3].Offset = 170000;
            HcdIoPipePauseLocked(iso);
        } else if (reading == 8) {
            transfer.X.Length = 0;
            transfer.X.DevAddr = 0;
            memset(IsoPk, 0, 4 * sizeof(*IsoPk));
        }
        status = submit(&transfer);
        if (reading == 7) {
            ISO_CHECK(status == RDCU_OK && iso->Queue->Count == 0,
                      "mixed request held without publication");
            HcdIoPipeResume(Core, iso);
        }
        if (reading >= 4 && reading <= 6) {
            ISO_CHECK(status == RDCU_E_PARAM && iso->Queue->Count == 0,
                      "independent transfer span bound");
        } else if (reading == 3) {
            ISO_CHECK(status == RDCU_OK && iso->Queue->Count == 0,
                      "high last byte refuses publication");
            /* Deliver the deferred fill refusal. */
            deferred();
        } else {
            ISO_CHECK(status == RDCU_OK && iso->Queue->Count == 1,
                      "request reached the real ring");
            if (iso->Queue->Count != 1) {
                /* A record that missed the ring is in a state this
                 * fixture's release and teardown do not model: end on the
                 * counted failure rather than run the completion pass on
                 * it. */
                printf("test_xhci_isomap: %lu checks, %d failures\n",
                       IsoChecks, Fails);
                return 1;
            }
            if (iso->Queue->Head != NULL) {
                ISO_CHECK(iso->Queue->Head->TrbCount ==
                          ((reading == 0) ? 35UL : (reading == 1) ? 6UL : 4UL),
                          "published run count");
                if (reading == 7) {
                    ISO_CHECK(IsoRing[1].Param0 == 0x40000UL &&
                              (IsoRing[1].Status & XHCI_TRB_LENGTH_MASK) == 65536,
                              "reused record publishes the wide packet between empty ones");
                }
                ISO_CHECK(IsoRing[0].Param0 ==
                          ((reading == 0) ? 0x20FFFUL :
                           (reading == 1) ? 0x21FFFUL : 0UL),
                          "first run's DMA address");
            }
            /* Release the fixture record after the publication reading. */
            if (iso->Queue->Head != NULL) {
                HcdIoRetireLocked(Core, HcdIoXferOf(iso->Queue->Head));
            }
            deferred();
        }
    }
    busy_retry(iso);
    active_payloads(iso);
    narrow_direct_grant(iso);
    XhciMemFree(iso);
    deep_groups();
    camera_plan();
    unrig();
    caseEnd();
    printf("test_xhci_isomap: %lu checks, %d failures\n", IsoChecks, Fails);
    return Fails != 0;
}
