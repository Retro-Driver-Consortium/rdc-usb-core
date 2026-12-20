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
    XhciMemFree(iso);
    unrig();
    caseEnd();
    printf("test_xhci_isomap: %lu checks, %d failures\n", IsoChecks, Fails);
    return Fails != 0;
}
