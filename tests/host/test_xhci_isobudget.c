/* Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng. */
#undef main
#define main legacy_config_main
#include "test_xhci_cfgctl.c"
#undef main
#include "xhci_adapt.h"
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
static ULONG OtherBacking[4096];
static ULONG OtherLive;
static ULONG UseOther;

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
    if (DmaFail || bytes > sizeof(Backing)) {
        return NULL;
    }
    if (DmaLive) {
        if (!UseOther || OtherLive) {
            return NULL;
        }
        *address = DmaAddress + 65536UL;
        OtherLive = bytes;
        return OtherBacking;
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
    if (va == OtherBacking) {
        BUDGET_CHECK(bytes == OtherLive && pa == DmaAddress + 65536UL,
                     "free matches second backing grant");
        OtherLive = 0;
        return;
    }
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

static void open_page(ULONG mode, ULONG staged, ULONG stopped)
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
    BUDGET_CHECK(pipe->XferCount == 8, "default page keeps eight records");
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
    if (stopped) {
        /* Model HcdDmaClose after stop while the published pipe still exists. */
        pipe->IsoPublished = 1;
        Core.IsoCapOut = Core.IsoWideCapOut = 0;
        Core.IsoCreditsPending = Core.IsoWideCreditsPending = 0;
        Case = "free of a published wide pipe after stop";
    }
    hcdCfgPipeFreeEx(&Core, &Dev, pipe, 1);
    if (stopped) {
        BUDGET_CHECK(Core.IsoCreditsPending == charged &&
                     Core.IsoWideCreditsPending == charged,
                     "late free queues the formerly reserved credits");
    }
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

static void configure_wide_iso(ULONG staged, ULONG mode)
{
    static const UCHAR companion[] = {
        6, 0x30, 15, 0x80, 0, 0,
        8, 0x31, 0, 0, 1, 0, 1, 0
    };
    LONG status;

    Case = "Configure Endpoint for a five-burst SSP interval";
    reset_fake();
    open_reset();
    Core.Hc.Layout.PoolRingTrbs = 64;
    Core.Hc.HcInfo.HciVersion = XHCI_HCIVERSION_1_0;
    Core.Hc.HcInfo.Lec = 1;
    Core.Hc.HcInfo.Etc = 1;
    Core.Hc.IsoTbcEnabled = mode != 0;
    Core.IsoWideRings = 1;
    Core.Staging = staged;
    Core.Hc.EventRing.Trbs = 1024;
    Core.IsoEventVa = Backing;
    RunBound = staged ? 2 : 18;
    DmaAddress = 0x110000;
    DmaBytes = DmaLive = DmaFail = 0;
    PipeSpeedOverride = XHCI_PIPE_SPEED_SUPER_PLUS;
    cfg_begin(1);
    cfg_iface(0, 0, 1, 1);
    cfg_ep(0x81, 1, 1024, 1);
    memcpy(Cfg + CfgLen, companion, sizeof(companion));
    CfgLen += sizeof(companion);
    cfg_end();
    sel_begin(Cfg);
    sel_entry(0, 0, 1, 0);
    if (mode == 1) {
        CommandCode = XHCI_CC_RESOURCE_ERROR;
    }
    status = hcdCfgSelectOnce(&Core, &Dev, &Sel);
    if (!mode) {
        BUDGET_CHECK(status != XHCI_USBD_STATUS_SUCCESS &&
                     Core.Counters.SsEndpointsEsitRefused == 1 &&
                     Commands == 0 && Reqs == 0,
                     "ETC with default mode refuses before Configure Endpoint");
    } else {
        BUDGET_CHECK(Commands == 1 && LastAdd == ((1UL << 0) | (1UL << 3)) &&
                     LastDrop == 0, "Configure Endpoint adds the slot and endpoint");
        BUDGET_CHECK(LastEndpoint.MaxEsitPayload == 65537 &&
                     LastEndpoint.Mult == 0 && LastEndpoint.AverageTrbLength == 3072,
                     "configuration preserves wide payload, reserved Mult and average");
        if (mode == 1) {
            BUDGET_CHECK(status == (LONG)XhciPipeConfigureUsbdStatus(XHCI_CC_RESOURCE_ERROR) &&
                         Reqs == 0 && Dev.Pipes[3] == NULL, "failed command publishes nothing");
        } else {
            BUDGET_CHECK(status == XHCI_USBD_STATUS_SUCCESS && Reqs == 1 &&
                         Dev.Pipes[3] != NULL, "successful Configure Endpoint publishes");
            sel_begin(NULL);
            BUDGET_CHECK(hcdCfgSelectOnce(&Core, &Dev, &Sel) == XHCI_USBD_STATUS_SUCCESS,
                         "unconfigure succeeds");
        }
    }
    BUDGET_CHECK(PoolHeld == 0 && DmaLive == 0 && Core.IsoCapOut == 0,
                 "ring and reservations returned");
    PipeSpeedOverride = 0;
}

static void legacy_pool_open(void)
{
    XHCI_PIPE_EP ep;
    PHCD_PIPE pipe;
    LONG status;

    Case = "narrow pool open at the 32-packet host edge";
    reset_fake();
    open_reset();
    Core.IsoWideRings = 1;
    Core.Hc.HcInfo.HciVersion = XHCI_HCIVERSION_1_0;
    Core.Hc.Layout.PoolRingTrbs = 64;
    Core.Hc.EventRing.Trbs = 256;
    DmaLive = DmaBytes = 0;
    DmaFail = 1;
    memset(&ep, 0, sizeof(ep));
    ep.TransferType = XHCI_PIPE_XFER_ISOCH;
    ep.MaxPacketSize = ep.MaxEsitPayload = 1024;
    ep.Interval = 3;
    pipe = hcdCfgPipeNew(&Core, &Dev, &ep, 0, 0, &status);
    BUDGET_CHECK(pipe != NULL && status == XHCI_USBD_STATUS_SUCCESS,
                 "narrow pipe opens with pool memory");
    if (pipe != NULL) {
        BUDGET_CHECK(pipe->IsoMaxPackets == 62 &&
                     XhciRingCapacity(pipe->Ring) == 62 && pipe->XferCount == 8,
                     "default pool keeps the 62-packet and eight-record grants");
        hcdCfgPipeFreeEx(&Core, &Dev, pipe, 1);
    }
    BUDGET_CHECK(DmaBytes == 0 && DmaLive == 0 && PoolHeld == 0 &&
                 Core.IsoCapOut == 0, "pool backing and credits returned");
}

static void legacy_large_event_page_open(void)
{
    XHCI_PIPE_EP ep;
    PHCD_PIPE pipe;
    LONG status;

    Case = "default narrow page with a native 1024-entry event ring";
    reset_fake();
    open_reset();
    Core.Hc.Layout.PoolRingTrbs = 64;
    Core.Hc.EventRing.Trbs = 1024;
    DmaLive = DmaBytes = DmaFail = 0;
    DmaAddress = 0x110000;
    memset(&ep, 0, sizeof(ep));
    ep.TransferType = XHCI_PIPE_XFER_ISOCH;
    ep.MaxPacketSize = ep.MaxEsitPayload = 1024;
    pipe = hcdCfgPipeNew(&Core, &Dev, &ep, 0, 0, &status);
    BUDGET_CHECK(pipe != NULL && status == XHCI_USBD_STATUS_SUCCESS,
                 "default narrow page opens");
    if (pipe != NULL) {
        BUDGET_CHECK(pipe->IsoMaxPackets == 128 &&
                     XhciRingCapacity(pipe->Ring) == 254 &&
                     pipe->XferCount == 8,
                     "request cap, physical allowance and record count");
        BUDGET_CHECK(Core.IsoCapOut == 263 && DmaLive == 4096,
                     "default event charge and DMA allocation");
        hcdCfgPipeFreeEx(&Core, &Dev, pipe, 1);
    }
    BUDGET_CHECK(DmaLive == 0 && PoolHeld == 0 && Core.IsoCapOut == 0,
                 "default page backing and credits returned");
}

/* Work context. Open through the same allocator used at Configure
 * Endpoint, and check every reversible reservation. */
static void open_deep(ULONG ms, ULONG payload, ULONG events, ULONG staging,
                      ULONG memFailAt, ULONG dmaFail, ULONG used, ULONG grant)
{
    XHCI_PIPE_EP ep;
    PHCD_PIPE pipe;
    ULONG live;
    ULONG trbs;
    LONG status;
    RDCU_XFER xfer;
    static RDCU_ISO_PACKET packets[XHCI_XFER_MAX_ISO_QUEUE_PACKETS + 1];

    reset_fake();
    open_reset();
    memset(&ep, 0, sizeof(ep));
    Core.IsoWideRings = 1;
    Core.IsoQueueMs = ms;
    Core.Hc.IsoFenceEnabled = 1;
    Core.IsoCapOut = used;
    Core.Hc.EventRing.Trbs = events;
    Core.Hc.Layout.PoolRingTrbs = 64;
    Core.Staging = staging;
    DmaAddress = 0x110000;
    DmaLive = DmaBytes = 0;
    DmaFail = dmaFail;
    MemAttempts = 0;
    MemFailAt = memFailAt;
    ep.TransferType = XHCI_PIPE_XFER_ISOCH;
    ep.Dci = 2;
    ep.Interval = 3;
    ep.MaxPacketSize = payload;
    ep.MaxEsitPayload = payload;
    live = Allocs - Frees;

    pipe = hcdCfgPipeNew(&Core, &Dev, &ep, 0, 0, &status);
    MemFailAt = 0;
    BUDGET_CHECK((pipe != NULL) == (grant != 0), "open or refuse the full grant");
    if (pipe != NULL) {
        BUDGET_CHECK(status == (LONG)XHCI_USBD_STATUS_SUCCESS &&
                     pipe->IsoMaxPackets == grant, "real pipe's packet bound");
        memset(&xfer, 0, sizeof(xfer));
        xfer.StartPolicy = RDCU_ISO_ASAP;
        xfer.Packets = packets;
        xfer.PacketCount = grant;
        BUDGET_CHECK(XhciAdaptXferLimits(pipe, &xfer) == RDCU_OK,
                     "submit validation accepts the real open's full grant");
        xfer.PacketCount++;
        BUDGET_CHECK(XhciAdaptXferLimits(pipe, &xfer) == RDCU_E_PARAM,
                     "submit validation refuses P + 1 before acceptance");
        if (ms != 0 && grant != 31) {
            trbs = payload == 1 ? grant + 2UL : 2UL * grant + 3UL;
            BUDGET_CHECK(pipe->XferCount == 24 && Core.IsoDeepPipes == 1 &&
                         Core.IsoDeepScratch != NULL, "24 records and scratch");
            BUDGET_CHECK(pipe->Ring->Trbs == trbs &&
                         DmaBoundary == 65536 &&
                         DmaLive == ((trbs * 16UL + 4095UL) & ~4095UL),
                         "one page-rounded segment in one 64 KiB window");
            BUDGET_CHECK(Core.IsoCapOut == used + trbs - 2 + 25 &&
                         DmaSeenCredits == Core.IsoCapOut &&
                         HCD_ISO_ARENA_OF(pipe)->Free == grant,
                         "event reservation precedes allocation and the arena has P slots");
        } else {
            BUDGET_CHECK(pipe->XferCount == 8 && pipe->Ring->Trbs == 64 &&
                         Core.IsoDeepScratch == NULL,
                         "ordinary pool has eight records and no deep allocations");
        }
        hcdCfgPipeFreeEx(&Core, &Dev, pipe, 1);
    } else {
        BUDGET_CHECK(status == HCD_USBD_NO_MEMORY, "shortage returns no memory");
    }
    BUDGET_CHECK(Allocs - Frees == live && DmaLive == 0 &&
                 Core.IsoCapOut == used && Core.IsoDeepPipes == 0 &&
                 Core.IsoDeepScratch == NULL && PoolHeld == 0 &&
                 Dev.PoolRings == 0, "rollback or close returns every resource");
}

static void legacy_page_failure(ULONG ms, ULONG fail, ULONG expected)
{
    XHCI_PIPE_EP ep;
    PHCD_PIPE pipe;
    LONG status;
    ULONG live;

    reset_fake();
    open_reset();
    Case = "requested minimum after legacy page allocation";
    memset(&ep, 0, sizeof(ep));
    Core.IsoQueueMs = ms;
    Core.Hc.EventRing.Trbs = 256;
    Core.Hc.Layout.PoolRingTrbs = 64;
    DmaAddress = 0x110000;
    DmaFail = fail;
    ep.TransferType = XHCI_PIPE_XFER_ISOCH;
    ep.Dci = 2;
    ep.Interval = 2;
    ep.MaxPacketSize = ep.MaxEsitPayload = 1023;
    live = Allocs - Frees;
    pipe = hcdCfgPipeNew(&Core, &Dev, &ep, 0, 0, &status);
    if (pipe != NULL) {
        BUDGET_CHECK(expected != 0 && pipe->IsoMaxPackets == expected &&
                     pipe->XferCount == HCD_ISO_PIPE_XFERS, "actual legacy grant");
        hcdCfgPipeFreeEx(&Core, &Dev, pipe, 1);
    } else {
        BUDGET_CHECK(expected == 0 && status == HCD_USBD_NO_MEMORY,
                     "an undersized pool fallback is refused");
    }
    BUDGET_CHECK(Allocs - Frees == live && !PoolHeld && !Dev.PoolRings &&
                 !DmaLive && !Core.IsoCapOut, "returned all provisional resources");
}

static void concurrent_deep(void)
{
    XHCI_PIPE_EP ep;
    PHCD_PIPE first;
    PHCD_PIPE second;
    PHCD_ISO_SCRATCH scratch;
    HCD_PIPE legacy[3];
    HCD_CFG_SWITCH sw;
    LONG status;
    ULONG live;
    ULONG i;

    reset_fake();
    open_reset();
    Case = "deep producers share ledger and scratch";
    Core.IsoQueueMs = 320;
    Core.Hc.IsoFenceEnabled = 1;
    Core.Hc.EventRing.Trbs = 1024;
    Core.Hc.Layout.PoolRingTrbs = 64;
    DmaAddress = 0x110000;
    DmaFail = 0;
    UseOther = 1;
    live = Allocs - Frees;
    memset(&ep, 0, sizeof(ep));
    ep.TransferType = XHCI_PIPE_XFER_ISOCH;
    ep.Dci = 2;
    ep.Interval = 3;
    ep.MaxPacketSize = ep.MaxEsitPayload = 1023;
    first = hcdCfgPipeNew(&Core, &Dev, &ep, 0, 0, &status);
    BUDGET_CHECK(first != NULL && Core.IsoCapOut == 682, "first producer charged");
    if (first == NULL) {
        UseOther = 0;
        return;
    }
    scratch = Core.IsoDeepScratch;
    ep.Dci = 3;
    second = hcdCfgPipeNew(&Core, &Dev, &ep, 1, first->IsoCount, &status);
    BUDGET_CHECK(second == NULL && status == HCD_USBD_NO_MEMORY &&
                 Core.IsoCapOut == 682 && Dev.PoolRings == 0,
                 "alternate replacement cannot borrow deep credits");
    ep.Interval = 4;
    ep.MaxPacketSize = ep.MaxEsitPayload = 1;
    second = hcdCfgPipeNew(&Core, &Dev, &ep, 0, 0, &status);
    BUDGET_CHECK(second != NULL && Core.IsoDeepPipes == 2 &&
                 Core.IsoDeepScratch == scratch && Core.IsoCapOut == 875,
                 "smaller producer uses its full grant and shares scratch");
    if (second != NULL) {
        memset(legacy, 0, sizeof(legacy));
        ep.Interval = 2;
        legacy[0].Device = legacy[1].Device = &Dev;
        (void)hcdCfgIsoPage(&Core, &Dev, &legacy[0], &ep, 682);
        BUDGET_CHECK(legacy[0].IsoCount == 71 && Core.IsoCapOut == 946,
                     "only remaining actual credits grant a legacy pool ring");
        (void)hcdCfgIsoPage(&Core, &Dev, &legacy[1], &ep, 682);
        BUDGET_CHECK(legacy[1].IsoCount == 0 && Core.IsoCapOut == 946,
                     "another legacy pipe cannot spend the reserved credits");
        hcdCfgIsoCountReturn(&Core, &legacy[0]);
        hcdCfgPipeFreeEx(&Core, &Dev, second, 1);
        BUDGET_CHECK(Core.IsoDeepPipes == 1 && Core.IsoDeepScratch == scratch,
                     "closing one producer leaves the other's workspace");
    }
    memset(legacy, 0, sizeof(legacy));
    ep.Interval = 2;
    for (i = 0; i < 3; i++) {
        legacy[i].Device = &Dev;
        (void)hcdCfgIsoPage(&Core, &Dev, &legacy[i], &ep, first->IsoCount);
    }
    BUDGET_CHECK(legacy[0].IsoCount == 207 && legacy[0].IsoPageVa != NULL &&
                 legacy[1].IsoCount == 71 && legacy[2].IsoCount == 0 &&
                 Core.IsoCapOut == 960,
                 "the third legacy attempt cannot reuse the deep credits");
    for (i = 0; i < 3; i++) {
        hcdCfgIsoCountReturn(&Core, &legacy[i]);
        hcdCfgIsoPageRelease(&Core, &Dev, &legacy[i], 1);
    }

    /* A record completed during the switch's final detached drain. */
    memset(&sw, 0, sizeof(sw));
    for (i = 0; i < first->XferCount; i++) {
        first->Xfers[i].Pipe = first;
    }
    HcdIsoSlotsTakeLocked(&first->Xfers[0], 2);
    first->Closed = 1;
    hcdCfgSwitchReattach(&Core, &Dev, &sw, first);
    BUDGET_CHECK(HCD_ISO_ARENA_OF(first)->Free == 328 &&
                 Dev.Pipes[2] == first && !first->Closed,
                 "alternate rollback returns fenced chains before reopening");
    Dev.Gone = 1;
    HcdCfgDeviceGone(&Core, &Dev);
    BUDGET_CHECK(DmaLive == 0 && OtherLive == 0 && Allocs - Frees == live &&
                 Core.IsoCapOut == 0 && Core.IsoDeepScratch == NULL &&
                 Core.IsoDeepPipes == 0 && Dev.PoolRings == 0 && PoolHeld == 0,
                 "closing an unpublished producer restores the baseline");
    Dev.Gone = 0;
    ep.Interval = 3;
    ep.MaxPacketSize = ep.MaxEsitPayload = 1023;
    first = hcdCfgPipeNew(&Core, &Dev, &ep, 0, 0, &status);
    BUDGET_CHECK(first != NULL && first->Ring->BasePA == DmaAddress &&
                 HCD_ISO_ARENA_OF(first)->Free == 328,
                 "reopen may reuse the unpublished producer address");
    if (first != NULL) {
        hcdCfgPipeFreeEx(&Core, &Dev, first, 1);
    }
    BUDGET_CHECK(DmaLive == 0 && Allocs - Frees == live && Core.IsoCapOut == 0,
                 "closing the reopened pipe returns to baseline");
    UseOther = 0;
}

/* Work context. The Configure Endpoint transaction sees the event
 * count programmed by start. Test both sides of the startup allocation. */
static void configured_deep(ULONG failed, ULONG quirk)
{
    LONG status;
    ULONG snapshot;
    ULONG live;
    PHCD_PIPE out;
    PHCD_PIPE in;

    Case = "0.96 Configure Endpoint with an opted-in event ring";
    reset_fake();
    open_reset();
    Core.IsoWideRings = Core.Hc.IsoFenceEnabled = 1;
    Core.IsoQueueMs = 320;
    Core.IsoEventTried = 1;
    Core.IsoEventVa = failed ? NULL : Backing;
    Core.Hc.HcInfo.HciVersion = XHCI_HCIVERSION_0_96;
    Core.Hc.EventRing.Trbs = failed ? XHCI_EVENT_RING_TRBS : XHCI_EVENT_RING_ISO_TRBS;
    Core.Hc.Layout.PoolRingTrbs = 64;
    Core.Hc.Quirk.On[XHCI_QK_ISOCH_SUCCESS] = (UCHAR)quirk;
    DmaAddress = 0x110000;
    DmaFail = DmaLive = OtherLive = 0;
    UseOther = 1;
    PipeSpeedOverride = XHCI_PIPE_SPEED_FULL;
    live = Allocs - Frees;
    cfg_begin(1);
    cfg_iface(0, 0, (UCHAR)(failed ? 1 : 3), 1);
    cfg_ep(0x01, 1, 1023, 1);
    if (!failed) {
        cfg_ep(0x81, 1, 1023, 1);
        cfg_ep(0x82, 1, 1023, 5);
    }
    cfg_end();
    sel_begin(Cfg);
    sel_entry(0, 0, failed ? 1 : 3, 0);
    status = hcdCfgSelectOnce(&Core, &Dev, &Sel);
    out = Dev.Pipes[2];
    in = Dev.Pipes[3];
    if (quirk) {
        BUDGET_CHECK(status == HCD_USBD_NO_MEMORY && out == NULL,
                     "duplicate success quirk still refuses deep admission");
    } else if (failed) {
        BUDGET_CHECK(status == XHCI_USBD_STATUS_SUCCESS && out != NULL &&
                     out->IsoMaxPackets == 62 && Dev.PoolRings == 1 &&
                     Core.IsoCapOut == 71,
                     "segment failure keeps the legacy pool grant available");
    } else {
        BUDGET_CHECK(status == XHCI_USBD_STATUS_SUCCESS && out != NULL &&
                     in != NULL && out->IsoMaxPackets == 328 &&
                     in->IsoMaxPackets == 328 && Dev.Pipes[5] != NULL,
                     "playback and capture both get 328 packets beside a legacy pipe");
        BUDGET_CHECK(Core.IsoCapOut == 2 * 682 + 71 &&
                     Dev.PoolRings == 1 && PoolTakes == 1 && PoolHeld == 1,
                     "only the legacy pipe acquires a pool ring and all pipes charge once");
        if (out != NULL && in != NULL) {
            snapshot = out->Ring->BasePA;
            BUDGET_CHECK(HcdCfgResumeReplay(&Core, &Dev, 0) &&
                         out->Ring->BasePA == snapshot && Dev.PoolRings == 1,
                         "replay keeps the private rings and the pool count");
        }
    }
    sel_begin(NULL);
    BUDGET_CHECK(hcdCfgSelectOnce(&Core, &Dev, &Sel) == XHCI_USBD_STATUS_SUCCESS,
                 "unconfigure through the production transaction");
    BUDGET_CHECK(!PoolHeld && !Dev.PoolRings && !PoolBadGives &&
                 PoolTakes == PoolGives && !Core.IsoCapOut &&
                 !DmaLive && !OtherLive && Allocs - Frees == live,
                 "configuration teardown returns precisely the acquired resources");
    PipeSpeedOverride = UseOther = 0;
}

/* Work context. Two existing full-speed deep producers leave room for
 * one wide legacy page. The next endpoint cannot reuse that reservation. */
static void configured_legacy_page(ULONG second)
{
    static const UCHAR companion[] = {
        6, 0x30, 15, 0x80, 0, 0,
        8, 0x31, 0, 0, 1, 0, 1, 0
    };
    ULONG i;
    ULONG live;
    LONG status;

    Case = "wide legacy page beside two deep producers";
    reset_fake();
    open_reset();
    Core.IsoWideRings = Core.Hc.IsoFenceEnabled = 1;
    Core.IsoQueueMs = 320;
    Core.IsoEventTried = 1;
    Core.IsoEventVa = Backing;
    Core.Hc.HcInfo.HciVersion = XHCI_HCIVERSION_1_0;
    Core.Hc.HcInfo.Lec = 1;
    Core.Hc.HcInfo.Etc = 1;
    Core.Hc.IsoTbcEnabled = 1;
    Core.Hc.EventRing.Trbs = XHCI_EVENT_RING_ISO_TRBS;
    Core.Hc.Layout.PoolRingTrbs = 64;
    Core.IsoCapOut = 2 * 682;
    RunBound = 33;
    DmaAddress = 0x110000;
    DmaFail = DmaLive = DmaBytes = 0;
    UseOther = 1;
    PipeSpeedOverride = XHCI_PIPE_SPEED_SUPER_PLUS;
    live = Allocs - Frees;
    cfg_begin(1);
    cfg_iface(0, 0, (UCHAR)(1 + second), 1);
    for (i = 0; i <= second; i++) {
        cfg_ep((UCHAR)(0x81 + i), 1, 1024, 12);
        memcpy(Cfg + CfgLen, companion, sizeof(companion));
        CfgLen += sizeof(companion);
    }
    cfg_end();
    sel_begin(Cfg);
    sel_entry(0, 0, 1 + second, 0);
    status = hcdCfgSelectOnce(&Core, &Dev, &Sel);
    if (second) {
        BUDGET_CHECK(status == HCD_USBD_NO_MEMORY && Dev.Pipes[3] == NULL &&
                     Dev.Pipes[5] == NULL && Core.IsoCapOut == 2 * 682,
                     "second page cannot spend the first page's reservation");
    } else {
        BUDGET_CHECK(status == XHCI_USBD_STATUS_SUCCESS && Dev.Pipes[3] != NULL &&
                     Dev.Pipes[3]->IsoPageVa != NULL && Core.IsoCapOut == 1883,
                     "third producer can reserve a 519-credit legacy page");
        sel_begin(NULL);
        BUDGET_CHECK(hcdCfgSelectOnce(&Core, &Dev, &Sel) == XHCI_USBD_STATUS_SUCCESS,
                     "unconfigure the legacy page");
    }
    BUDGET_CHECK(Core.IsoCapOut == 2 * 682 && !DmaLive && !OtherLive &&
                 !PoolHeld && !PoolBadGives && Allocs - Frees == live,
                 "prior producers' credits survive open or rollback");
    PipeSpeedOverride = UseOther = 0;
}

/* Work context. Existing wide and deep producers share the event ledger
 * with a narrow, page-eligible high-speed endpoint. */
static void configured_narrow_page(void)
{
    LONG status;
    ULONG live;
    PHCD_PIPE pipe;

    Case = "narrow legacy page with outstanding wide credits";
    reset_fake();
    open_reset();
    Core.IsoWideRings = Core.Hc.IsoFenceEnabled = 1;
    Core.IsoQueueMs = 12;
    PipeSpeedOverride = XHCI_PIPE_SPEED_HIGH;
    Core.IsoEventTried = 1;
    Core.IsoEventVa = Backing;
    Core.Hc.EventRing.Trbs = XHCI_EVENT_RING_ISO_TRBS;
    Core.Hc.Layout.PoolRingTrbs = 64;
    Core.IsoWideCapOut = 386;
    Core.IsoCapOut = 2 * 682 + Core.IsoWideCapOut;
    DmaAddress = 0x110000;
    DmaFail = DmaLive = 0;
    live = Allocs - Frees;
    cfg_begin(1);
    cfg_iface(0, 0, 1, 1);
    cfg_ep(0x81, 1, 1024, 2);
    cfg_end();
    sel_begin(Cfg);
    sel_entry(0, 0, 1, 0);
    status = hcdCfgSelectOnce(&Core, &Dev, &Sel);
    pipe = Dev.Pipes[3];
    /* 1984 credits less 1750 outstanding and two 71-credit pool
     * allowances leaves 92 extra positions, for 77 split packets. */
    BUDGET_CHECK(status == XHCI_USBD_STATUS_SUCCESS && pipe != NULL &&
                 !pipe->IsoWideRing && !HCD_ISO_DEEP(pipe) &&
                 pipe->IsoPageVa != NULL && pipe->IsoMaxPackets == 77 &&
                 XhciRingCapacity(pipe->Ring) == 154,
                 "narrow page has the exact grant after wide credits");
    BUDGET_CHECK(Core.IsoCapOut == 1913 && Core.IsoWideCapOut == 386,
                 "the new 163-credit reservation is charged once");
    sel_begin(NULL);
    BUDGET_CHECK(hcdCfgSelectOnce(&Core, &Dev, &Sel) == XHCI_USBD_STATUS_SUCCESS &&
                 Core.IsoCapOut == 1750 && Core.IsoWideCapOut == 386 &&
                 !DmaLive && !PoolHeld && Allocs - Frees == live,
                 "close returns the page and preserves prior reservations");
    PipeSpeedOverride = 0;
}

/* Work context. One producer on the old alternate has a pool ring.
 * A detached deep producer and a stale retained deep producer have none. */
static void alternate_at_pool_cap(void)
{
    ULONG i;
    ULONG live;
    LONG status;
    PHCD_PIPE stale;

    Case = "alternate switch at the per-device pool cap";
    reset_fake();
    open_reset();
    Core.IsoWideRings = Core.Hc.IsoFenceEnabled = 1;
    Core.IsoQueueMs = 320;
    Core.IsoEventTried = 1;
    Core.IsoEventVa = Backing;
    Core.Hc.HcInfo.HciVersion = XHCI_HCIVERSION_0_96;
    Core.Hc.EventRing.Trbs = XHCI_EVENT_RING_ISO_TRBS;
    Core.Hc.Layout.PoolRingTrbs = 64;
    DmaAddress = 0x110000;
    DmaFail = DmaLive = OtherLive = 0;
    UseOther = 1;
    PipeSpeedOverride = XHCI_PIPE_SPEED_FULL;
    live = Allocs - Frees;
    cfg_begin(1);
    cfg_iface(0, 0, 2, 1);
    cfg_ep(0x01, 1, 1023, 1);
    cfg_ep(0x81, 2, 64, 0);
    cfg_iface(0, 1, 2, 1);
    cfg_ep(0x01, 2, 64, 0);
    cfg_ep(0x81, 2, 64, 0);
    cfg_iface(0, 2, 1, 1);
    cfg_ep(0x81, 2, 64, 0);
    cfg_iface(1, 0, 16, 1);
    cfg_ep(0x02, 1, 1023, 1);
    for (i = 1; i <= 15; i++) {
        cfg_ep((UCHAR)(i <= 13 ? i + 2 : 0x80 + i - 12), 2, 64, 0);
    }
    cfg_end();
    sel_begin(Cfg);
    sel_entry(0, 0, 2, 0);
    sel_entry(1, 0, 16, 0);
    status = hcdCfgSelectOnce(&Core, &Dev, &Sel);
    stale = Dev.Pipes[4];
    BUDGET_CHECK(status == XHCI_USBD_STATUS_SUCCESS &&
                 Dev.PoolRings == XHCI_POOL_DEVICE_RINGS &&
                 Dev.Pipes[2] != NULL && HCD_ISO_DEEP(Dev.Pipes[2]) &&
                 stale != NULL && HCD_ISO_DEEP(stale),
                 "open the two deep pipes and fill the device pool cap");
    if (status != XHCI_USBD_STATUS_SUCCESS || stale == NULL) {
        return;
    }
    /* Model a closed pipe whose context still awaits a drop proof. */
    Dev.Pipes[4] = NULL;
    stale->Closed = 1;
    Dev.Stale = 1UL << 4;
    Dev.Retained = stale;

    sel_begin(NULL);
    sel_entry(0, 1, 2, 0);
    status = hcdCfgSelectInterface(&Core, &Dev, &Sel);
    BUDGET_CHECK(status == HCD_USBD_NO_MEMORY &&
                 PoolLastReserved == 1 && PoolCapRejects == 1 &&
                 Dev.PoolRings == XHCI_POOL_DEVICE_RINGS &&
                 Dev.Alternate[0] == 0 && Dev.Retained == stale,
                 "one replacement allowed, second refused at the cap");
    sel_begin(NULL);
    sel_entry(0, 2, 1, 0);
    status = hcdCfgSelectInterface(&Core, &Dev, &Sel);
    BUDGET_CHECK(status == XHCI_USBD_STATUS_SUCCESS &&
                 PoolLastReserved == 1 && Dev.Alternate[0] == 2 &&
                 Dev.PoolRings == XHCI_POOL_DEVICE_RINGS && Dev.Retained == NULL,
                 "one reserved pool ring permits the single replacement");
    sel_begin(NULL);
    BUDGET_CHECK(hcdCfgSelectOnce(&Core, &Dev, &Sel) == XHCI_USBD_STATUS_SUCCESS,
                 "unconfigure the new alternate");
    HcdCfgIsoReap(&Core, 1);
    BUDGET_CHECK(!DmaLive && !OtherLive && !PoolHeld && !PoolBadGives &&
                 Allocs - Frees == live, "release all old and new backing");
    PipeSpeedOverride = UseOther = 0;
}

int main(void)
{
    alternate_at_pool_cap();
    configured_narrow_page();
    configured_legacy_page(0);
    configured_legacy_page(1);
    configured_deep(0, 0);
    configured_deep(1, 0);
    configured_deep(1, 1);
    concurrent_deep();
    legacy_page_failure(13, 0, 56);
    legacy_page_failure(40, 0, 0);
    legacy_page_failure(13, 1, 0);
    legacy_page_failure(0, 1, 62);
    legacy_pool_open();
    legacy_large_event_page_open();
    configure_wide_iso(0, 0);
    configure_wide_iso(0, 1);
    configure_wide_iso(1, 1);
    configure_wide_iso(1, 2);
    budget(256, 0);
    budget(256, 1);
    budget(1024, 0);
    budget(1024, 1);
    open_deep(0, 1023, 1024, 0, 0, 0, 0, 62);
    open_deep(40, 1023, 1024, 0, 0, 0, 0, 48);
    open_deep(320, 1023, 1024, 0, 0, 0, 0, 328);
    open_deep(0xFFFFFFFFUL, 1, 1024, 0, 0, 0, 0, 512);
    open_deep(320, 1023, 1024, 0, 1, 0, 0, 0);
    open_deep(320, 1023, 1024, 0, 2, 0, 0, 0);
    open_deep(320, 1023, 1024, 0, 3, 0, 0, 0);
    open_deep(320, 1023, 1024, 0, 0, 1, 0, 0);
    open_deep(320, 1023, 256, 0, 0, 0, 0, 0);
    open_deep(320, 1023, 1024, 1, 0, 0, 0, 0);
    open_deep(320, 1023, 1024, 0, 0, 0, 279, 0);
    open_deep(320, 1023, 1024, 0, 0, 0, 278, 328);
    open_page(0, 0, 0);
    open_page(1, 0, 0);
    open_page(1, 1, 0);
    open_page(2, 0, 0);
    open_page(3, 0, 0);
    open_page(4, 0, 0);
    open_page(5, 1, 0);
    open_page(6, 0, 0);
    open_page(7, 0, 0);
    open_page(8, 0, 0);
    open_page(9, 0, 0);
    open_page(1, 0, 1);
    maximum_td(0, 0);
    maximum_td(0, 1);
    maximum_td(1, 0);
    maximum_td(1, 1);
    printf("test_xhci_isobudget: %lu checks, %d failures\n", Checks, Fails);
    return Fails != 0;
}
