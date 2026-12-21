/* Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng. */
#undef main
#define main legacy_adapter_main
#include "test_xhci_adapt.c"
#undef main
#if defined(RDCU_TEST_WRAPPED)
#define main RdcuTestMain
#endif

static void event_grant(ULONG mode)
{
    RDCU_CTL *ctl;
    PXHCI_CORE core;
    PXHCI_EXTENSION ext;
    struct _HCD_CONTROLLER *host;
    volatile XHCI_TRB *va;
    volatile XHCI_TRB *again;
    ULONG pa;
    ULONG againPa;
    ULONG trbs;
    ULONG expected;
    int live;

    caseStart("contract event segment");
    ctl = create(&HostA);
    core = ((PXHCI_ADAPT_CTL)(PVOID)ctl)->Core;
    host = (struct _HCD_CONTROLLER *)(PVOID)&HostA;
    ext = &core->Hc;
    ext->Layout.EventRingTrbs = 256;
    ext->HcInfoStatus = XHCI_HC_OK;
    ext->HcInfo.HciVersion = mode == 4 ? 0x0096 : XHCI_HCIVERSION_1_0;
    core->IsoWideRings = mode != 5;
    live = FhDmaLive;
    FhDmaNext = 0x10F000;
    if (mode == 1) {
        FhDmaForceNext = 0x10F000;
    } else if (mode == 2) {
        FhDmaFailAt = 1;
    }
    expected = (mode == 0 || mode == 3) ? 1024 : 256;
    trbs = HcdSvcEventRing(ext, &va, &pa);
    CHECK(trbs == expected, "selected count");
    CHECK(HcdSvcEventRing(ext, &again, &againPa) == trbs &&
          again == va && againPa == pa, "selection held for the start");
    CHECK(FhDmaLive == live + (expected == 1024), "one grant or clean fallback");
    if (expected == 1024 && trbs == expected && va != NULL) {
        CHECK(pa == 0x110000, "arena passes over the crossing extent");
        CHECK(FhDmaNext - pa == 16384, "four-page allocation");
        CHECK(va[0].Control == 0 && va[1023].Control == 0, "zeroed segment");
    }
    core->CommonBufferPinned = mode == 3;
    HcdDmaClose(host);
    CHECK(core->IsoEventVa == NULL && core->IsoEventPa == 0, "selection cleared");
    CHECK(FhDmaLive == live + (mode == 3), "stop respects the DMA pin");
    if (mode == 3 && trbs == 1024) {
        RdcuSvcDmaFree(&HostA, (PVOID)va, 16384);
    }
    core->CommonBufferPinned = 0;
    RdcuCtlDestroy(ctl);
    caseEnd();
}

/* Work context. Start through the contract and let the register model
 * use the real adapter's ERST segment selection. */
static void event_start(ULONG version, ULONG ms, ULONG fail,
                         RDCU_DMA_NEED *need)
{
    RDCU_CTL *ctl;
    PXHCI_CORE core;
    PXHCI_EVENT_RING ring;
    volatile ULONG *erst;
    RDCU_DMA_NEED before, after;
    ULONG address;
    ULONG trbs;

    caseStart("contract event segment at start");
    ctl = create(&HostA);
    lifeStartInit(RDCU_IRQ_LINE);
    LSettings[RDCU_SET_ISO_QUEUE_MS].State = RDCU_SET_FOUND;
    LSettings[RDCU_SET_ISO_QUEUE_MS].Value = ms;
    LifeEventVersion = version;
    LifeEventFail = fail;
    CHECK(RdcuCtlDmaNeed(ctl, &before) == RDCU_OK && !before.Exact,
          "pre-start estimate");
    CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "controller starts");
    core = RdcuXhciCore(ctl);
    ring = &core->Hc.EventRing;
    trbs = fail ? 256UL : ms != 0 ? 2048UL :
           version == XHCI_HCIVERSION_0_96 ? 256UL : 1024UL;
    CHECK(ring->Trbs == trbs, "startup chose the expected ERST count");
    CHECK((core->IsoEventVa != NULL) == (trbs > 256) &&
          (core->IsoEventTried != 0) == (ms != 0 || trbs > 256),
          "allocation holds the private segment or leaves only the common ring");
    CHECK((LifeEventLogged != 0) == (fail != 0), "only failed opt-in allocation logs fallback");
    erst = XhciCommonAt(&core->Hc, core->Hc.Layout.ErstOffset);
    address = trbs > 256 ? core->IsoEventPa :
        XhciCommonPA(&core->Hc, core->Hc.Layout.EventRingOffset);
    CHECK(erst[0] == address && erst[1] == 0 && erst[2] == trbs &&
          erst[3] == 0 && ring->BasePA == address && LifeRegBad == 0,
          "production ERST and ERDP publish the selected address and size");
    CHECK(LifeEventDmaDelta == (trbs > 256 ? 1 : 0),
          "a rejected allocation is already freed with the matching size");
    if (trbs > 256 && ring->Trbs == trbs && ring->Base != NULL) {
        CHECK((ring->BasePA & 4095UL) == 0 &&
              (ring->BasePA & 65535UL) + trbs * 16UL <= 65536UL &&
              FhDmaNext - ring->BasePA == trbs * 16UL,
              "full event segment fits one 64 KiB window");
    }
    CHECK(RdcuCtlDmaNeed(ctl, need) == RDCU_OK && need->Exact,
          "DMA estimate after start");
    CHECK(RdcuCtlStop(ctl, RDCU_FALSE), "controller stops");
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    CHECK(RdcuCtlDmaNeed(ctl, &after) == RDCU_OK && !after.Exact &&
          after.Base == before.Base && after.PerIntPipe == before.PerIntPipe &&
          after.Margin == before.Margin, "released controller answers pre-start figures");
    RdcuCtlDestroy(ctl);
    caseEnd();
}

int main(void)
{
    ULONG mode;
    RDCU_DMA_NEED baseline, opted, unused;

    event_start(XHCI_HCIVERSION_0_96, 0, 0, &baseline);
    event_start(XHCI_HCIVERSION_0_96, 320, 0, &opted);
    CHECK(opted.Base == baseline.Base + 15 &&
          opted.Margin == baseline.Margin + 8 +
                          (opted.PerIntPipe - baseline.PerIntPipe + 1) / 2,
          "DMA estimate includes all eight event segment pages");
    event_start(XHCI_HCIVERSION_0_96, 320, 1, &unused);
    event_start(XHCI_HCIVERSION_1_0, 320, 1, &unused);
    event_start(XHCI_HCIVERSION_0_96, 320, 2, &unused);
    event_start(XHCI_HCIVERSION_0_96, 320, 3, &unused);
    for (mode = 0; mode < 6; mode++) {
        event_grant(mode);
    }
    printf("test_xhci_isoevent: %lu checks, %lu failures\n",
           (ULONG)Checks, (ULONG)Fails);
    return Fails != 0;
}
