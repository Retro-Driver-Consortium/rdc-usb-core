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
    UCHAR Bytes[16384];
} IsoBlocks;
static XHCI_TRB IsoRing[64];
static RDCU_DEVADDR IsoPages[64];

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
    XhciMemFree(iso);
    unrig();
    caseEnd();
    printf("test_xhci_isomap: %lu checks, %d failures\n", IsoChecks, Fails);
    return Fails != 0;
}
