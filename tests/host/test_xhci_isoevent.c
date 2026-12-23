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
 * use the real adapter's ERST segment selection. `trbs` is the count the
 * start must end with: 1,024 or fewer is a setting-zero start. */
static void event_start(ULONG version, ULONG ms, ULONG fail, ULONG trbs,
                         RDCU_DMA_NEED *need)
{
    RDCU_CTL *ctl;
    PXHCI_CORE core;
    PXHCI_EVENT_RING ring;
    volatile XHCI_TRB *again;
    volatile ULONG *erst;
    RDCU_DMA_NEED before, after;
    ULONG address;
    ULONG againPa;
    ULONG fallback = ms != 0 && trbs <= 1024;
    ULONG size;
    int i;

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
    /* Each size is asked for once, 64 KiB first when opted in. */
    CHECK(LifeEventAsks == (ms == 0 ? trbs > 256 : trbs == 4096 ? 1 :
                            trbs == 2048 ? 2 :
                            version == XHCI_HCIVERSION_0_96 ? 2 : 3),
          "one DMA request for each segment tried");
    size = ms != 0 ? 65536UL : 16384UL;
    for (i = 0; i < LifeEventAsks; i++, size /= 2) {
        CHECK(FhDmaAsk[i].Size == size && FhDmaAsk[i].Boundary == 65536 &&
              FhDmaAsk[i].Align == (size == 65536 ? 65536UL : 4096UL),
              "64 KiB asked on a 64 KiB line, less on a page within one");
    }
    ring = &core->Hc.EventRing;
    CHECK(core->IsoQueueMs == (fallback ? 0UL : ms) &&
          (core->IsoQueueFallback != 0) == (fallback != 0),
          "only the loss of both opt-in segments selects setting-zero admission");
    CHECK(ring->Trbs == trbs, "startup chose the expected ERST count");
    CHECK((core->IsoEventVa != NULL) == (trbs > 256) &&
          (core->IsoEventTried != 0) == (ms != 0 || trbs > 256),
          "allocation holds the private segment or leaves only the common ring");
    CHECK((LifeEventLogged != 0) == (fallback != 0),
          "only the setting-zero fallback logs its line");
    CHECK(core->IsoEventTrbs == (trbs > 256 ? trbs : 0UL) &&
          HcdSvcEventRing(&core->Hc, &again, &againPa) == trbs &&
          again == ring->Base && againPa == ring->BasePA,
          "a later reinitialization gets the same segment and count");
    erst = XhciCommonAt(&core->Hc, core->Hc.Layout.ErstOffset);
    address = trbs > 256 ? core->IsoEventPa :
        XhciCommonPA(&core->Hc, core->Hc.Layout.EventRingOffset);
    CHECK(erst[0] == address && erst[1] == 0 && erst[2] == trbs &&
          erst[3] == 0 && ring->BasePA == address && LifeRegBad == 0,
          "production ERST and ERDP publish the selected address and size");
    CHECK(LifeEventDmaDelta == (trbs > 256 ? 1 : 0),
          "a rejected allocation is already freed with the matching size");
    if (trbs > 256 && ring->Trbs == trbs && ring->Base != NULL) {
        CHECK((ring->BasePA & (trbs == 4096 ? 65535UL : 4095UL)) == 0 &&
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

/* Work context. Credits still out when the controller is released must not
 * reach the next start, whether its stop was proven or its memory stays
 * kept. The counters are seeded as two open private rings, one more fenced
 * and a fenced wide pipe leave them. */
static void event_restart(ULONG ms, ULONG proven)
{
    RDCU_CTL *ctl;
    PXHCI_CORE core;
    ULONG pass;

    caseStart(proven ? "credits after a proven stop and a restart" :
                       "credits after an unproven stop and a restart");
    ctl = create(&HostA);
    lifeStartInit(RDCU_IRQ_LINE);
    LSettings[RDCU_SET_ISO_QUEUE_MS].State = RDCU_SET_FOUND;
    LSettings[RDCU_SET_ISO_QUEUE_MS].Value = ms;
    LifeEventVersion = XHCI_HCIVERSION_1_0;
    core = RdcuXhciCore(ctl);
    for (pass = 0; pass < 2; pass++) {
        CHECK(RdcuCtlStart(ctl, &LStart, &LStarted) == RDCU_OK, "starts");
        CHECK(!core->CommonBufferPinned && core->IsoQueueMs == ms &&
              core->Hc.EventRing.Trbs == (ms ? 4096UL : 1024UL) &&
              !core->IsoCapOut && !core->IsoWideCapOut &&
              !core->IsoOptionalOut && !core->IsoCreditsPending &&
              !core->IsoWideCreditsPending && !core->IsoOptionalPending,
              "every start begins with no credit out");
        core->IsoCapOut = 284;
        core->IsoWideCapOut = 71;
        core->IsoCreditsPending = 142;
        core->IsoWideCreditsPending = 71;
        core->IsoOptionalOut = ms ? 1833UL : 0UL;
        core->IsoOptionalPending = ms ? 611UL : 0UL;
        LifeStopProven = proven;
        CHECK((RdcuCtlStop(ctl, RDCU_FALSE) != 0) == (proven != 0),
              "the stop answers its proof");
        CHECK((core->CommonBufferPinned != 0) == (proven == 0),
              "only an unproven stop keeps the memory");
        RdcuCtlClose(ctl);
        RdcuCtlRelease(ctl);
        CHECK(!core->IsoCapOut && !core->IsoWideCapOut &&
              !core->IsoOptionalOut && !core->IsoCreditsPending &&
              !core->IsoWideCreditsPending && !core->IsoOptionalPending,
              "the release clears all six counters at either setting");
        CHECK(core->IsoEventVa == NULL && !core->IsoEventTrbs,
              "and names no event segment");
    }
    LifeStopProven = 1;
    RdcuCtlDestroy(ctl);
    caseEnd();
}

int main(void)
{
    ULONG mode;
    RDCU_DMA_NEED baseline, opted, less, unused;

    event_start(XHCI_HCIVERSION_0_96, 0, 0, 256, &baseline);
    event_start(XHCI_HCIVERSION_1_0, 0, 0, 1024, &unused);
    event_start(XHCI_HCIVERSION_1_0, 320, 0, 4096, &unused);
    event_start(XHCI_HCIVERSION_0_96, 320, 0, 4096, &opted);
    CHECK(opted.Base == baseline.Base + 31 &&
          opted.Margin == baseline.Margin + 16 +
                          (opted.PerIntPipe - baseline.PerIntPipe + 1) / 2,
          "DMA estimate includes all sixteen event segment pages");
    /* The 64 KiB block absent, at address zero or across a line. */
    event_start(XHCI_HCIVERSION_0_96, 320, 1, 2048, &less);
    CHECK(less.Base == opted.Base && less.Margin == opted.Margin,
          "the smaller segment still reports the full segment's need");
    event_start(XHCI_HCIVERSION_1_0, 320, 1, 2048, &unused);
    event_start(XHCI_HCIVERSION_0_96, 320, 2, 2048, &unused);
    event_start(XHCI_HCIVERSION_0_96, 320, 3, 2048, &unused);
    event_start(XHCI_HCIVERSION_1_0, 320, 6, 2048, &unused);
    /* Neither opt-in segment. */
    event_start(XHCI_HCIVERSION_1_0, 320, 4, 1024, &unused);
    event_start(XHCI_HCIVERSION_0_96, 320, 4, 256, &unused);
    event_start(XHCI_HCIVERSION_1_0, 320, 5, 256, &unused);
    event_start(XHCI_HCIVERSION_1_0, 320, 7, 1024, &unused);
    event_start(XHCI_HCIVERSION_0_96, 320, 7, 256, &unused);
    event_start(XHCI_HCIVERSION_0_96, 320, 8, 256, &unused);
    event_restart(0, 1);
    event_restart(0, 0);
    event_restart(320, 1);
    event_restart(320, 0);
    for (mode = 0; mode < 6; mode++) {
        event_grant(mode);
    }
    printf("test_xhci_isoevent: %lu checks, %lu failures\n",
           (ULONG)Checks, (ULONG)Fails);
    return Fails != 0;
}
