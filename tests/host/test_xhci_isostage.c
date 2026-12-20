/* Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng. */
#undef main
#define main narrow_stage_main
#include "test_xhci_stagecopy.c"
#undef main
#if defined(RDCU_TEST_WRAPPED)
#define main RdcuTestMain
#endif

static ULONG Checks;
#define ISO_CHECK(cond, what) do { Checks++; CHECK(cond, what); } while (0)

int main(void)
{
    PHCD_XFER x;
    PUSBPORT_ISO_TRANSFER blk;
    ULONG i;

    Case = "wide staging share";
    ISO_CHECK(XhciStageIsoShare(62, 4096) == 131072, "legacy byte cap");
    ISO_CHECK(XhciStageIsoSharePacked(62, 49152) == 245760, "five 48 KiB packets");
    ISO_CHECK(XhciStageIsoSharePacked(62, 65536) == 327680, "five 64 KiB packets");
    ISO_CHECK(XhciStageIsoSharePacked(2, 65536) == 131072, "smaller ring limit");
    ISO_CHECK(XhciStageIsoSharePacked(128, 524288) * HCD_ISO_PIPE_XFERS ==
          20UL * 1024 * 1024, "eight record charges");

    Case = "packed OUT";
    x = Record(0, 64);
    x->Isoch = 1;
    x->Length = sizeof(Client);
    Pipe.Ep.MaxEsitPayload = 49152;
    Pipe.IsoShareBytes = 64;
    Pipe.StageBytes = 512;
    Pipe.StageVa = Seg0;
    Pipe.StagePa = 0x10000;
    Xfer.PacketCount = 3;
    Packets[0].Offset = 100;
    Packets[0].Length = 4;
    Packets[1].Offset = 300;
    Packets[2].Offset = 600;
    Packets[2].Length = 7;
    ISO_CHECK(HcdStageIsoFill(&Core, x), "a sparse span fits as 11 packed bytes");
    ISO_CHECK(!memcmp(Seg0 + 64, Client + 100, 4) &&
          !memcmp(Seg0 + 68, Client + 600, 7) && Seg0[75] == 0,
          "only packet bytes copied");
    Case = "packed short and failed IN";
    x->In = 1;
    Xfer.PacketCount = 4;
    Packets[1].Length = 5;
    Packets[2].Length = 0;
    Packets[3].Offset = 900;
    Packets[3].Length = 7;
    ISO_CHECK(HcdStageIsoFill(&Core, x), "share prepared without mapping");
    blk = XhciXferIsoBlockAt(Pipe.Iso, 1, Pipe.IsoBlockBytes);
    blk->Packet[0].Status = XHCI_USBD_STATUS_DATA_UNDERRUN;
    blk->Packet[0].LengthTransferred = 2;
    blk->Packet[1].Status = XHCI_USBD_STATUS_INTERNAL_HC_ERROR;
    blk->Packet[1].LengthTransferred = 5;
    blk->Packet[3].Status = XHCI_USBD_STATUS_SUCCESS;
    blk->Packet[3].LengthTransferred = 3;
    memset(Client, 0xA5, sizeof(Client));
    for (i = 0; i < 16; i++) {
        Seg0[64 + i] = (UCHAR)(i + 1);
    }
    ISO_CHECK(hcdStageCopyResult(&Core, x), "copy-back succeeds");
    ISO_CHECK(Client[100] == 1 && Client[101] == 2 && Client[102] == 0xA5,
          "short copies only Actual");
    ISO_CHECK(Client[300] == 0xA5 && blk->Packet[1].LengthTransferred == 0,
          "failed packet copies and reports zero");
    ISO_CHECK(Client[900] == 10 && Client[902] == 12 && Client[903] == 0xA5 &&
          Client[600] == 0xA5 && Client[sizeof(Client) - 1] == 0xA5,
          "requested-length stride leaves holes and tail intact");

    Case = "cancelled and untrusted IN";
    for (i = 0; i < 3; i++) {
        x->CancelRequested = i == 0;
        x->Xfer.Flags = (i == 1) ? XHCI_XFER_FLAG_ISO_LOST : 0;
        Core.CommonBufferPinned = i == 2;
        blk->Packet[0].LengthTransferred = 2;
        Client[100] = 0xA5;
        ISO_CHECK(hcdStageCopyResult(&Core, x) &&
              blk->Packet[0].LengthTransferred == 0 && Client[100] == 0xA5,
              "suppressed result leaves caller's bytes untouched");
    }
    ISO_CHECK(Core.StageOwners == 0, "no copy owner leaked");
    Case = "all-empty sparse OUT";
    x->In = 0;
    Maps = 0;
    for (i = 0; i < Xfer.PacketCount; i++) {
        Packets[i].Length = 0;
    }
    ISO_CHECK(HcdStageIsoFill(&Core, x) && x->Chunk == 0 && Maps == 0,
          "empty intervals consume no share bytes or maps");
    printf("test_xhci_isostage: %lu checks, %d failures\n", Checks, Fails);
    return Fails != 0;
}
