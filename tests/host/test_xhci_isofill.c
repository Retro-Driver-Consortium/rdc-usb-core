/* Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng. */
#undef main
#define main narrow_iso_main
#include "test_xhci_iso.c"
#undef main
#if defined(RDCU_TEST_WRAPPED)
#define main RdcuTestMain
#endif

static RDCU_DEVADDR Pages[129];
static ULONG LargeBlock[2048];
static ULONG Checks;
#define ISO_CHECK(cond, what) do { Checks++; CHECK(cond, what); } while (0)

int main(void)
{
    PHCD_XFER x;
    PUSBPORT_ISO_TRANSFER blk;
    ULONG i;
    ULONG n;

    Case = "exact run sizing at open";
    ISO_CHECK(hcdIsoRunBlockBytes(1, 4097, 0) == hcdIsoPacketBytes(1),
              "two runs fit inline at 4097 bytes");
    ISO_CHECK(hcdIsoRunBlockBytes(1, 4098, 0) ==
              hcdIsoPacketBytes(1) + sizeof(XHCI_ISO_RUN),
              "4098 bytes needs the third run");
    ISO_CHECK(hcdIsoRunBlockBytes(1, 524288, 1) ==
              hcdIsoPacketBytes(1) + 7 * sizeof(XHCI_ISO_RUN),
              "512 KiB packed source needs up to nine runs");

    Case = "discontiguous Pages beyond the legacy chunk";
    x = Reset(4, 180000, 1, 0);
    Pipe.Ep.MaxEsitPayload = 65536;
    Pipe.IsoMaxPackets = 5;
    Pipe.Ep.MaxBurstSize = 15;
    Xfer.Pages = Pages;
    Xfer.PageCount = 48;
    Xfer.PageOffset = 4095;
    for (i = 0; i < 48; i++) {
        Pages[i] = 0x20000UL + i * 0x2000UL;
    }
    Packets[0].Length = 49152;
    Packets[1].Offset = 49152;
    Packets[1].Length = 65536;
    Packets[2].Offset = 120000;
    Packets[2].Length = 4097;
    Packets[3].Offset = 126976;
    Packets[3].Length = 4098;
    n = hcdIsoFill(x);
    ISO_CHECK(n, "wide fill uses Pages without a capped SG list");
    if (n) {
        blk = hcdIsoBlock(x);
        ISO_CHECK(blk->Packet[0].FragmentCount == 13, "48 KiB needs 13 runs");
        ISO_CHECK(blk->Packet[1].FragmentCount == 17, "64 KiB needs 17 runs");
        ISO_CHECK(blk->Packet[2].FragmentCount == 2, "4097 needs two runs");
        ISO_CHECK(blk->Packet[3].FragmentCount == 3, "4098 needs three runs");
    }

    Case = "512 KiB worst-offset Pages and contiguous DMA";
    for (i = 0; i < 129; i++) {
        Pages[i] = 0x20000UL + i * 0x2000UL;
    }
    x = Reset(1, 524288, 1, 0);
    Pipe.Ep.MaxEsitPayload = 524288;
    Pipe.IsoMaxPackets = 1;
    Pipe.Iso = (PHCD_ISO_BLOCK)LargeBlock;
    Pipe.IsoBlockBytes = hcdIsoRunBlockBytes(1, 524288, 0);
    Xfer.Pages = Pages;
    Xfer.PageCount = 129;
    Xfer.PageOffset = 2031;
    Packets[0].Length = 524288;
    ISO_CHECK(hcdIsoFill(x), "one maximum payload fills from arbitrary-offset Pages");
    blk = hcdIsoBlock(x);
    ISO_CHECK(blk->Packet[0].FragmentCount == 129 && x->IsoRunCount == 127,
              "all 129 discontiguous page runs retained");
    Core.Staging = 1;
    Pipe.IsoShareBytes = 524288;
    Pipe.IsoBlockBytes = hcdIsoRunBlockBytes(1, 524288, 1);
    x->StageSegPa[0] = 0x2ABCD;
    x->StageKind = HCD_STAGE_K_ISO;
    ISO_CHECK(hcdIsoFill(x), "one maximum payload fills from a packed share");
    blk = hcdIsoBlock(x);
    ISO_CHECK(blk->Packet[0].FragmentCount == 9 && x->IsoRunCount == 7,
              "all nine contiguous DMA runs retained");

    Case = "sparse empty intervals";
    x = Reset(2, 180000, 1, 0);
    Pipe.Ep.MaxEsitPayload = 65536;
    Pipe.IsoMaxPackets = 5;
    Packets[0].Length = Packets[1].Length = 0;
    ISO_CHECK(hcdIsoFill(x), "empty intervals need no DMA lookup");
    Case = "adjacency and 64 KiB windows";
    x = Reset(1, 65536, 1, 0);
    Pipe.Ep.MaxEsitPayload = 65536;
    Pipe.IsoMaxPackets = 5;
    Xfer.Pages = Pages;
    Xfer.PageCount = 17;
    Xfer.PageOffset = 1;
    for (i = 0; i < 17; i++) {
        Pages[i] = 0x20000UL + i * RDCU_PAGE_SIZE;
    }
    ISO_CHECK(hcdIsoFill(x), "adjacent pages normalize");
    blk = hcdIsoBlock(x);
    ISO_CHECK(blk->Packet[0].FragmentCount == 2 &&
              blk->Packet[0].Fragment0Length == 65535 &&
              blk->Packet[0].Fragment1Length == 1 &&
              blk->Packet[0].Fragment1AddressLo == 0x30000UL,
              "merge within a window and split at its edge");
    Xfer.PageCount = 16;
    ISO_CHECK(!hcdIsoFill(x) && x->IsoRunCount == 0, "insufficient Pages");
    Xfer.PageCount = 17;
    Pages[16]++;
    ISO_CHECK(!hcdIsoFill(x), "unaligned last page");
    Xfer.Pages = NULL;
    Xfer.DevAddr = 0x2FFFFUL;
    ISO_CHECK(hcdIsoFill(x) && blk->Packet[0].FragmentCount == 2 &&
              blk->Packet[0].Fragment0Length == 1 &&
              blk->Packet[0].Fragment1AddressLo == 0x30000UL &&
              blk->Packet[0].Fragment1Length == 65535,
              "contiguous DMA splits at the 64 KiB window");
    Xfer.DevAddr = 0xFFFF0000UL;
    ISO_CHECK(hcdIsoFill(x) && blk->Packet[0].FragmentCount == 1 &&
              blk->Packet[0].Fragment0Length == 65536,
              "aligned last 64 KiB in the address space fits");
    Xfer.DevAddr++;
    ISO_CHECK(!hcdIsoFill(x), "last byte above 4 GiB");
    Xfer.DevAddr = 0x10000UL;
    Packets[0].Offset = 1;
    ISO_CHECK(!hcdIsoFill(x), "packet extends past logical buffer");

    Case = "staged span gate uses packed coverage";
    Core.Staging = 1;
    Pipe.IsoShareBytes = 32;
    ISO_CHECK(hcdIoFillStaged(&Core, x) == XHCI_USBD_STATUS_SUCCESS,
              "wide preflight leaves byte coverage to the staging fill");
    printf("test_xhci_isofill: %lu checks, %d failures\n", Checks, Fails);
    return Fails != 0;
}
