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

int main(void)
{
    ULONG mode;

    for (mode = 0; mode < 6; mode++) {
        event_grant(mode);
    }
    printf("test_xhci_isoevent: %lu checks, %lu failures\n",
           (ULONG)Checks, (ULONG)Fails);
    return Fails != 0;
}
