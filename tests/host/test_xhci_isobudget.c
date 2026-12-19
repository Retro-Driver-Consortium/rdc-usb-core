/* Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng. */
#undef main
#define main legacy_config_main
#include "test_xhci_cfgctl.c"
#undef main
#if defined(RDCU_TEST_WRAPPED)
#define main RdcuTestMain
#endif

static ULONG Checks;
#define BUDGET_CHECK(cond, what) do { Checks++; CHECK(cond, what); } while (0)

static ULONG RunBound;
static ULONG DmaBytes;
static ULONG DmaBoundary;
static ULONG DmaAddress;
static ULONG DmaLive;
static ULONG DmaFail;
static ULONG DmaNested;
static ULONG DmaSeenCredits;
static ULONG DmaSeenWideCredits;
static ULONG Backing[4096];

ULONG HcdIsoMaxRuns(ULONG payload, ULONG staged)
{
    (void)payload;
    (void)staged;
    return RunBound;
}

ULONG hcdIsoRunBlockBytes(ULONG packets, ULONG payload, ULONG staged)
{
    (void)payload;
    (void)staged;
    return 32 + packets * 48 + packets * (RunBound - 2) * sizeof(XHCI_ISO_RUN);
}

ULONG XhciRingCapacity(const XHCI_RING *ring)
{
    return ring->Trbs - 2;
}

void *RdcuSvcDmaAlloc(RDCU_HOST *host, RDCU_SIZE bytes, RDCU_SIZE align,
                     RDCU_SIZE boundary, RDCU_DEVADDR *address)
{
    HCD_PIPE second;
    XHCI_PIPE_EP ep;
    ULONG runs;
    ULONG charged;

    (void)host;
    DmaBytes = bytes;
    DmaBoundary = boundary;
    DmaSeenCredits = Core.IsoCapOut;
    DmaSeenWideCredits = Core.IsoWideCapOut;
    BUDGET_CHECK(align == 4096, "page aligned grant requested");
    if (DmaNested) {
        DmaNested = 0;
        memset(&second, 0, sizeof(second));
        memset(&ep, 0, sizeof(ep));
        ep.TransferType = XHCI_PIPE_XFER_ISOCH;
        ep.MaxPacketSize = 1024;
        ep.MaxEsitPayload = 524288;
        ep.Interval = 4;
        second.Device = &Dev;
        second.Ep = ep;
        charged = Core.IsoCapOut;
        runs = RunBound;
        RunBound = 129;
        BUDGET_CHECK(LockDepth == 0, "allocation can interleave with another open");
        BUDGET_CHECK(hcdCfgIsoPage(&Core, &Dev, &second, &ep, 0) == 0 &&
                     second.IsoCount == 0 && Core.IsoCapOut == charged,
                     "second open sees the first open's provisional reservation");
        hcdCfgIsoCountReturn(&Core, &second);
        hcdCfgIsoPageRelease(&Core, &Dev, &second, 1);
        RunBound = runs;
    }
    if (DmaFail || DmaLive || bytes > sizeof(Backing)) {
        return NULL;
    }
    *address = DmaAddress;
    DmaLive = bytes;
    return Backing;
}

PVOID HcdDmaStreamAlloc(struct _HCD_CONTROLLER *host, ULONG bytes,
                        RDCU_DEVADDR *pa)
{
    return RdcuSvcDmaAlloc((RDCU_HOST *)host, bytes, 4096, 0x80000000UL, pa);
}

VOID HcdDmaStreamFree(struct _HCD_CONTROLLER *host, ULONG bytes,
                      RDCU_DEVADDR pa, PVOID va)
{
    (void)host;
    BUDGET_CHECK(va == Backing && bytes == DmaLive && pa == DmaAddress,
                 "free matches backing grant");
    DmaLive = 0;
}

static void budget(ULONG entries, ULONG page)
{
    HCD_PIPE pipe[4];
    XHCI_PIPE_EP ep;
    ULONG i;
    ULONG before;
    ULONG charge;

    reset_fake();
    memset(pipe, 0, sizeof(pipe));
    memset(&ep, 0, sizeof(ep));
    Core.IsoWideRings = 1;
    Core.Hc.EventRing.Trbs = entries;
    ep.TransferType = XHCI_PIPE_XFER_ISOCH;
    ep.Interval = 3;
    ep.MaxPacketSize = 1024;
    ep.MaxEsitPayload = 4096;
    DmaLive = DmaFail = 0;
    DmaAddress = 0x110000;
    if (entries == 1024) {
        Core.IsoEventVa = Backing;
    }
    for (i = 0; i < 3; i++) {
        pipe[i].Device = &Dev;
        ep.Interval = page && i == 0 ? 0 : 3;
        pipe[i].Ep = ep;
        charge = page && i == 0 ? 121 : 71;
        BUDGET_CHECK(hcdCfgIsoPage(&Core, &Dev, &pipe[i], &ep, 0) ==
                     (page && i == 0 ? 1UL : 0UL), "legacy ring selection");
        BUDGET_CHECK(pipe[i].IsoCount == charge, "legacy reservation");
        if (i == 1) {
            BUDGET_CHECK(Core.IsoCapOut == (page ? 192UL : 142UL),
                         "two narrow producers fit together");
        }
    }
    BUDGET_CHECK(Core.IsoCapOut == (page ? 263UL : 213UL), "three narrow pipes charged");
    ep.Interval = 3;
    before = Core.IsoCapOut;
    RunBound = 17;
    ep.MaxEsitPayload = 65536;
    pipe[3].Device = &Dev;
    pipe[3].Ep = ep;
    BUDGET_CHECK(hcdCfgIsoPage(&Core, &Dev, &pipe[3], &ep, 213) == 0,
                 "long interval stays on the pool");
    BUDGET_CHECK(Core.IsoCapOut == before + (entries == 256 ? 0 : 71),
                 "wide admission uses real outstanding credits");
    for (i = 0; i < 4; i++) {
        hcdCfgIsoCountReturn(&Core, &pipe[i]);
        hcdCfgIsoPageRelease(&Core, &Dev, &pipe[i], 1);
    }
    BUDGET_CHECK(Core.IsoCapOut == 0, "all credit returned once");
}

static void open_page(ULONG mode, ULONG staged)
{
    XHCI_PIPE_EP ep;
    PHCD_PIPE pipe;
    HCD_PIPE pool[2];
    ULONG i;
    ULONG wide;
    ULONG capacity;
    ULONG packets;
    ULONG charged;
    ULONG baseline;
    LONG status;

    reset_fake();
    open_reset();
    Core.Hc.Layout.PoolRingTrbs = 64;
    memset(&ep, 0, sizeof(ep));
    Core.IsoWideRings = 1;
    Core.Staging = staged;
    Core.Hc.EventRing.Trbs = mode == 0 ? 256 : 1024;
    if (mode != 0) {
        Core.IsoEventVa = Backing;   /* keep narrow page policy at 256 */
    }
    ep.TransferType = XHCI_PIPE_XFER_ISOCH;
    ep.MaxPacketSize = 1024;
    ep.Interval = mode == 2 || mode == 3 ? 4 : 0;
    ep.MaxEsitPayload = mode == 0 ? 4096 :
                       (mode == 2 || mode == 3 ? 524288 : 65536);
    wide = mode != 0;
    RunBound = ep.MaxEsitPayload == 524288 ? (staged ? 9 : 129)
                                         : (staged ? 2 : 17);
    DmaBytes = DmaLive = 0;
    DmaAddress = mode == 4 ? 0x10F000 : 0x110000;
    DmaFail = mode == 5;
    if (mode == 7) {
        Core.Hc.Quirk.On[XHCI_QK_RING_PAD] = 1;
        DmaAddress = 0x10D000;
    } else if (mode == 8) {
        Core.Hc.Quirk.On[XHCI_QK_ISOCH_SUCCESS] = 1;
    }
    if (mode == 6) {
        StageOpenStatus = HCD_USBD_NO_MEMORY;
    }
    /* Reserve the pool allowance plus the page charge at the 257 edge. */
    baseline = mode == 2 ? 624 : mode == 3 ? 623 : mode == 9 ? 190 : 0;
    DmaNested = mode == 9;
    Core.IsoCapOut = baseline;
    pipe = hcdCfgPipeNew(&Core, &Dev, &ep, 0, 0, &status);
    if (mode == 2 || mode == 6) {
        BUDGET_CHECK(pipe == NULL && status == HCD_USBD_NO_MEMORY,
                     "insufficient grant or later open failure");
        BUDGET_CHECK(DmaLive == 0 && PoolHeld == 0 && Core.IsoCapOut == baseline,
                     "failed open leaves no DMA backing, pool or credit");
        BUDGET_CHECK(DmaBytes == (mode == 6 ? 8192UL : 0UL),
                     "only later failure allocated a ring");
        return;
    }
    BUDGET_CHECK(pipe != NULL && status == (LONG)XHCI_USBD_STATUS_SUCCESS, "open succeeds");
    if (pipe == NULL) {
        return;
    }
    capacity = (mode == 0 ? 112 : mode == 3 ? 257 :
                (mode >= 4 && mode <= 8 ? 62 : 510));
    packets = !wide ? 112 :
              (staged ? 5 : (capacity - (RunBound - 1)) / RunBound);
    charged = capacity + 9 + (mode == 8 ? 62UL : 0UL);
    BUDGET_CHECK(XhciRingCapacity(pipe->Ring) == capacity, "granted ring capacity");
    BUDGET_CHECK(pipe->IsoMaxPackets == packets, "guaranteed request depth");
    BUDGET_CHECK(Core.IsoCapOut == baseline + charged, "actual ledger on return");
    if (mode != 8) {
        BUDGET_CHECK(DmaSeenCredits == baseline + (mode >= 4 ? 519 : charged),
                     "allocator observes reservation");
        BUDGET_CHECK(DmaBoundary == (wide ? 65536 : 0x80000000UL),
                     "64 KiB DMA boundary is specific to wide rings");
        BUDGET_CHECK(DmaSeenWideCredits == (wide ? (mode >= 4 ? 519 : charged) : 0),
                     "wide ledger tracks provisional grants");
    }
    if (mode == 7) {
        BUDGET_CHECK(DmaBytes == 16384, "boundary covers the padded backing");
    } else if (mode == 8) {
        BUDGET_CHECK(DmaBytes == 0 && pipe->IsoCount == 133,
                     "success quirk stays on the pool with doubled data-slot charge");
    }
    if (mode == 1) {
        memset(pool, 0, sizeof(pool));
        ep.MaxEsitPayload = 4096;
        ep.Interval = 4;
        for (i = 0; i < 2; i++) {
            pool[i].Device = &Dev;
            pool[i].Ep = ep;
            BUDGET_CHECK(hcdCfgIsoPage(&Core, &Dev, &pool[i], &ep, 0) == 0 &&
                         pool[i].IsoCount == 71, "narrow pool beside full wide page");
        }
        BUDGET_CHECK(Core.IsoCapOut == 661, "full wide page and two pools charged");
        for (i = 0; i < 2; i++) {
            hcdCfgIsoCountReturn(&Core, &pool[i]);
        }
    }
    hcdCfgPipeFreeEx(&Core, &Dev, pipe, 1);
    BUDGET_CHECK(Core.IsoCapOut == baseline && DmaLive == 0 && PoolHeld == 0,
                 "unpublished reservation and exact backing roll back");
}

static void maximum_td(ULONG page, ULONG above)
{
    XHCI_PIPE_EP ep;
    PHCD_PIPE pipe;
    LONG status;

    reset_fake();
    open_reset();
    memset(&ep, 0, sizeof(ep));
    Core.Hc.Layout.PoolRingTrbs = 64;
    Core.IsoWideRings = 1;
    Core.Hc.EventRing.Trbs = 256;
    Core.IsoCapOut = page ? 0 : 121;
    ep.TransferType = XHCI_PIPE_XFER_ISOCH;
    ep.MaxPacketSize = 1024;
    ep.Interval = page ? 0 : 4;
    ep.MaxEsitPayload = (page ? 225281UL : 122881UL) + above;
    RunBound = (page ? 56UL : 31UL) + above;
    DmaLive = DmaFail = DmaBytes = 0;
    DmaAddress = 0x110000;
    pipe = hcdCfgPipeNew(&Core, &Dev, &ep, 0, 0, &status);
    if (above) {
        BUDGET_CHECK(pipe == NULL && status == HCD_USBD_NO_MEMORY,
                     "one more byte cannot be guaranteed by available credits");
        BUDGET_CHECK(DmaBytes == 0, "unfit grant refused before allocating DMA");
    } else {
        BUDGET_CHECK(pipe != NULL, "largest guaranteed TD opens");
        if (pipe != NULL) {
            BUDGET_CHECK(pipe->IsoMaxPackets == 1, "one packet at any enqueue");
            pipe->IsoPublished = 1;
            hcdCfgPipeFreeEx(&Core, &Dev, pipe, 1);
            BUDGET_CHECK(Core.IsoCreditsPending == (page ? 121UL : 71UL) &&
                         Core.IsoCapOut == (page ? 121UL : 192UL),
                         "closed producer keeps its credits until an ERDP fence");
        }
    }
}

int main(void)
{
    budget(256, 0);
    budget(256, 1);
    budget(1024, 0);
    budget(1024, 1);
    open_page(0, 0);
    open_page(1, 0);
    open_page(1, 1);
    open_page(2, 0);
    open_page(3, 0);
    open_page(4, 0);
    open_page(5, 1);
    open_page(6, 0);
    open_page(7, 0);
    open_page(8, 0);
    open_page(9, 0);
    maximum_td(0, 0);
    maximum_td(0, 1);
    maximum_td(1, 0);
    maximum_td(1, 1);
    printf("test_xhci_isobudget: %lu checks, %d failures\n", Checks, Fails);
    return Fails != 0;
}
