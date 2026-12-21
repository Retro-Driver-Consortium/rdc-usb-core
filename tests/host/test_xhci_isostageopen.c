/* Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng. */
#undef main
#define main narrow_stage_open_main
#include "test_xhci_stageopen.c"
#undef main
#if defined(RDCU_TEST_WRAPPED)
#define main RdcuTestMain
#endif

static HCD_PIPE Wide[4];

static ULONG Checks;
#define ISO_CHECK(cond, what) do { Checks++; CHECK(cond, what); } while (0)

int main(void)
{
    ULONG i;
    ULONG live;
    ULONG charge;

    Case = "eight rounded shares in one grant";
    frees_reset(0);
    pipe_init(&Wide[0], XHCI_PIPE_XFER_ISOCH, HCD_ISO_PIPE_XFERS);
    Wide[0].Ep.MaxEsitPayload = 49153;
    ISO_CHECK(HcdStagePipeOpen(&Core, &Wide[0]) == XHCI_USBD_STATUS_SUCCESS,
          "wide grant succeeds");
    ISO_CHECK(Wide[0].IsoShareBytes == 245765 && DmaAllocs == 1 &&
          BlockBytes[0] == 1970176 && Wide[0].StageBytes == BlockBytes[0],
          "round after multiplying each share by eight");
    HcdStagePipeClose(&Core, &Wide[0]);
    ISO_CHECK(DmaFrees == 1 && all_freed(), "rollback frees the exact rounded grant");

    Case = "wide grants fit within the host boot ledger";
    frees_reset(0);
    charge = 20UL * 1024 * 1024;
    live = 0;
    for (i = 0; i < 4; i++) {
        pipe_init(&Wide[i], XHCI_PIPE_XFER_ISOCH, HCD_ISO_PIPE_XFERS);
        Wide[i].Ep.MaxEsitPayload = 524288;
        DmaAllocLeft = XhciStageLedgerFits(live, 0, charge,
                                         XHCI_STAGE_LEDGER_CAP);
        if (i < 3) {
            ISO_CHECK(HcdStagePipeOpen(&Core, &Wide[i]) == XHCI_USBD_STATUS_SUCCESS &&
                  BlockBytes[i] == charge, "20 MiB grant charged once");
            live += BlockBytes[i];
        } else {
            ISO_CHECK(HcdStagePipeOpen(&Core, &Wide[i]) == HCD_USBD_NO_MEMORY &&
                  DmaAllocs == 3 && Wide[i].StageVa == NULL &&
                  Wide[i].StageBytes == 0 && Wide[i].IsoShareBytes == 0,
                  "allocator refusal leaves no partial grant");
        }
    }
    ISO_CHECK(!XhciStageLedgerFits(2 * charge, charge, charge, XHCI_STAGE_LEDGER_CAP),
          "kept and live allocations count against the same cap");
    HcdStagePipeClose(&Core, &Wide[0]);
    live -= BlockBytes[0];
    DmaAllocLeft = XhciStageLedgerFits(live, 0, charge, XHCI_STAGE_LEDGER_CAP);
    ISO_CHECK(HcdStagePipeOpen(&Core, &Wide[3]) == XHCI_USBD_STATUS_SUCCESS,
          "returned charge makes room for another pipe");
    for (i = 1; i < 4; i++) {
        HcdStagePipeClose(&Core, &Wide[i]);
    }
    ISO_CHECK(DmaAllocs == 4 && DmaFrees == 4 && all_freed() && !DmaArgFaults,
          "all rounded grants returned once");
    printf("test_xhci_isostageopen: %lu checks, %d failures\n", Checks, Fails);
    return Fails != 0;
}
