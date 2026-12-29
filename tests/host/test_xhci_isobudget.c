/* Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng. */
#include "xhci.h"
#include "xhci_pipe.h"
static ULONG fixtureIsoMaxRuns(ULONG payload, ULONG staged);

#define HcdIsoMaxRuns fixtureIsoMaxRuns
#undef main
#define main legacy_config_main
static void fixtureIsoCapCheck(ULONG condition);
#define HCD_CFG_ISO_ASSERT(hc, condition) fixtureIsoCapCheck(condition)
#include "test_xhci_cfgctl.c"
#undef HcdIsoMaxRuns
#undef main
#include "xhci_adapt.h"
#if defined(RDCU_TEST_WRAPPED)
#define main RdcuTestMain
#endif

static ULONG Checks;
/* Both halves of the event ledger, and of one pipe's charge. */
#define ISO_OUT() (Core.IsoCapOut + Core.IsoOptionalOut)
/* What the opt-in segment adds to the setting-zero event ring. */
#define ISO_OPT_CAP() (Core.Hc.EventRing.Trbs - hcdCfgIsoLegacyTrbs(&Core))
#define PIPE_OUT(pipe) ((pipe)->IsoCount + (pipe)->IsoOptional)
#define BUDGET_CHECK(cond, what) do { Checks++; CHECK(cond, what); } while (0)

static void fixtureIsoCapCheck(ULONG condition)
{
    BUDGET_CHECK(condition && LockDepth, "optional credits fit what the opt-in segment adds");
}

static ULONG RunBound;
/* Refuse the next private ring's DMA, told from a page by its credits. */
static ULONG DeepDmaFail, DeepDmaBase, DeepDmaFailed;
static ULONG DmaBytes;
static ULONG DmaBoundary;
static ULONG DmaAddress;
static ULONG DmaLive;
static ULONG DmaFail;
static ULONG DmaLimit, DmaSizes[2], DmaRequests;
static ULONG DmaOptional[2], DmaCredits[2], DmaPending[2];
static ULONG DmaNested;
static ULONG DmaSeenCredits;
static ULONG DmaSeenWideCredits;
/* The largest private ring with the ring-pad quirk's page, 40 KiB. */
#define BACKING_WORDS 10240
static ULONG Backing[BACKING_WORDS];
static ULONG OtherBacking[BACKING_WORDS];
static ULONG OtherLive;
static ULONG UseOther;
#define REPLAY_DMA_SLOTS 48
static ULONG ReplayDma;
static ULONG ReplayBacking[REPLAY_DMA_SLOTS][BACKING_WORDS];
static ULONG ReplayBytes[REPLAY_DMA_SLOTS];

static ULONG fixtureIsoMaxRuns(ULONG payload, ULONG staged)
{
    return RunBound && payload != 512UL * 1024UL ? RunBound : HcdIsoMaxRuns(payload, staged);
}

ULONG hcdIsoRunBlockBytes(ULONG packets, ULONG payload, ULONG staged)
{
    ULONG runs = fixtureIsoMaxRuns(payload, staged);

    return 32 + packets * 48 + packets * (runs > 2 ? runs - 2 : 0) *
           sizeof(XHCI_ISO_RUN);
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
    ULONG i;

    (void)host;
    OPEN_TRACE(bytes);
    OPEN_TRACE(align);
    OPEN_TRACE(boundary);
    DmaBytes = bytes;
    DmaBoundary = boundary;
    DmaSeenCredits = ISO_OUT();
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
        charged = ISO_OUT();
        runs = RunBound;
        RunBound = 129;
        BUDGET_CHECK(LockDepth == 0, "allocation can interleave with another open");
        BUDGET_CHECK(hcdCfgIsoPage(&Core, &Dev, &second, &ep, 0) == 0 &&
                     second.IsoCount == 0 && ISO_OUT() == charged,
                     "second open sees the first open's provisional reservation");
        hcdCfgIsoCountReturn(&Core, &second);
        hcdCfgIsoPageRelease(&Core, &Dev, &second, 1);
        RunBound = runs;
    }
    if (DmaLimit && DmaRequests < 2) {
        DmaSizes[DmaRequests] = bytes;
        DmaOptional[DmaRequests] = Core.IsoOptionalOut;
        DmaCredits[DmaRequests] = ISO_OUT();
        DmaPending[DmaRequests] = Core.IsoOptionalPending;
    }
    if (DmaLimit) {
        DmaRequests++;
    }
    if (DeepDmaFail && Core.IsoOptionalOut > DeepDmaBase) {
        DeepDmaFail = 0;
        DeepDmaFailed++;
        return NULL;
    }
    if (DmaFail || bytes > sizeof(Backing) || (DmaLimit && bytes > DmaLimit)) {
        return NULL;
    }
    if (ReplayDma) {
        for (i = 0; i < REPLAY_DMA_SLOTS; i++) {
            if (!ReplayBytes[i]) {
                ReplayBytes[i] = bytes;
                *address = DmaAddress + i * 65536UL;
                return ReplayBacking[i];
            }
        }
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
    ULONG i;

    (void)host;
    if (ReplayDma) {
        for (i = 0; i < REPLAY_DMA_SLOTS; i++) {
            if (va == ReplayBacking[i]) {
                BUDGET_CHECK(bytes == ReplayBytes[i] &&
                             pa == DmaAddress + i * 65536UL,
                             "free matches replay DMA allocation");
                ReplayBytes[i] = 0;
                return;
            }
        }
        BUDGET_CHECK(0, "unknown replay DMA allocation");
        return;
    }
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
            BUDGET_CHECK(ISO_OUT() == (page ? 192UL : 142UL),
                         "two narrow producers fit together");
        }
    }
    BUDGET_CHECK(ISO_OUT() == (page ? 263UL : 213UL), "three narrow pipes charged");
    ep.Interval = 3;
    before = ISO_OUT();
    RunBound = 17;
    ep.MaxEsitPayload = 65536;
    pipe[3].Device = &Dev;
    pipe[3].Ep = ep;
    BUDGET_CHECK(hcdCfgIsoPage(&Core, &Dev, &pipe[3], &ep, 213) == 0,
                 "long interval stays on the pool");
    BUDGET_CHECK(ISO_OUT() == before + (entries == 256 ? 0 : 71),
                 "wide admission uses real outstanding credits");
    for (i = 0; i < 4; i++) {
        hcdCfgIsoCountReturn(&Core, &pipe[i]);
        hcdCfgIsoPageRelease(&Core, &Dev, &pipe[i], 1);
    }
    BUDGET_CHECK(ISO_OUT() == 0, "all credit returned once");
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
    Core.Hc.Layout.PoolRingCount = 4;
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
        BUDGET_CHECK(DmaLive == 0 && PoolHeld == 0 && ISO_OUT() == baseline,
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
    BUDGET_CHECK(ISO_OUT() == baseline + charged, "actual ledger on return");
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
        BUDGET_CHECK(DmaBytes == 0 && PIPE_OUT(pipe) == 133,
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
        BUDGET_CHECK(ISO_OUT() == 661, "full wide page and two pools charged");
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
    BUDGET_CHECK(ISO_OUT() == baseline && DmaLive == 0 && PoolHeld == 0,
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
    Core.Hc.Layout.PoolRingCount = 4;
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
                         ISO_OUT() == (page ? 121UL : 192UL),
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
    Core.Hc.Layout.PoolRingCount = 4;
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
    BUDGET_CHECK(PoolHeld == 0 && DmaLive == 0 && ISO_OUT() == 0,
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
    Core.Hc.Layout.PoolRingCount = 4;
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
                 ISO_OUT() == 0, "pool backing and credits returned");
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
    Core.Hc.Layout.PoolRingCount = 4;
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
        BUDGET_CHECK(ISO_OUT() == 263 && DmaLive == 4096,
                     "default event charge and DMA allocation");
        hcdCfgPipeFreeEx(&Core, &Dev, pipe, 1);
    }
    BUDGET_CHECK(DmaLive == 0 && PoolHeld == 0 && ISO_OUT() == 0,
                 "default page backing and credits returned");
}

/* Work context. Open through the same allocator used at Configure
 * Endpoint, and check every reversible reservation. */
static void open_deep(ULONG interval, ULONG ms, ULONG payload, ULONG events, ULONG staging,
                      ULONG memFailAt, ULONG dmaFail, ULONG used, ULONG grant)
{
    XHCI_PIPE_EP ep;
    PHCD_PIPE pipe;
    ULONG live;
    ULONG trbs, optional, pending;
    LONG status;
    RDCU_XFER xfer;
    static RDCU_ISO_PACKET packets[XHCI_XFER_MAX_ISO_QUEUE_PACKETS + 1];

    Case = "deep grant and unwind";
    reset_fake();
    open_reset();
    memset(&ep, 0, sizeof(ep));
    Core.IsoWideRings = 1;
    Core.IsoQueueMs = ms;
    Core.Hc.IsoFenceEnabled = 1;
    Core.IsoCapOut = used;
    Core.Hc.EventRing.Trbs = events;
    Core.Hc.Layout.PoolRingTrbs = 64;
    Core.Hc.Layout.PoolRingCount = 4;
    Core.Staging = staging;
    DmaAddress = 0x110000;
    DmaLive = DmaBytes = 0;
    DmaFail = dmaFail;
    MemAttempts = 0;
    MemFailAt = memFailAt;
    ep.TransferType = XHCI_PIPE_XFER_ISOCH;
    ep.Dci = 2;
    ep.Interval = interval;
    ep.MaxPacketSize = payload;
    ep.MaxEsitPayload = payload;
    live = Allocs - Frees;

    optional = Core.IsoOptionalOut;
    pending = Core.IsoOptionalPending;
    pipe = hcdCfgPipeNew(&Core, &Dev, &ep, 0, 0, &status);
    if (memFailAt != 0 || dmaFail) {
        BUDGET_CHECK(Core.IsoOptionalOut == optional && Core.IsoOptionalPending == pending,
                     "failed attempt returns its optional ledger reservation");
        BUDGET_CHECK(PoolTakes == (memFailAt == 1 ? 1UL :
                                  dmaFail && memFailAt == 2 ? 1UL : 2UL),
                     "deep resource failure makes one legacy attempt");
    }
    MemFailAt = 0;
    BUDGET_CHECK((pipe != NULL) == (grant != 0), "open with the expected grant or report a resource failure");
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
        if (ms != 0 && grant > 62) {
            trbs = payload == 1 ? grant + 2UL : 2UL * grant + 3UL;
            BUDGET_CHECK(pipe->XferCount == 24 && Core.IsoDeepPipes == 1, "24 records");
            BUDGET_CHECK(pipe->Ring->Trbs == trbs &&
                         DmaBoundary == 65536 &&
                         DmaLive == ((trbs * 16UL + 4095UL) & ~4095UL),
                         "one page-rounded segment in one 64 KiB window");
            BUDGET_CHECK(ISO_OUT() == used + trbs - 2 + 25 &&
                         DmaSeenCredits == ISO_OUT() &&
                         HCD_ISO_ARENA_OF(pipe)->Free == grant,
                         "event reservation precedes allocation and the arena has P slots");
        } else {
            BUDGET_CHECK(pipe->XferCount == 8 && pipe->Ring->Trbs == 64 &&
                         Core.IsoDeepPipes == 0,
                         "ordinary pool has eight records and no deep allocations");
        }
        hcdCfgPipeFreeEx(&Core, &Dev, pipe, 1);
    } else {
        BUDGET_CHECK(status == HCD_USBD_NO_MEMORY, "shortage returns no memory");
    }
    BUDGET_CHECK(Allocs - Frees == live && DmaLive == 0 &&
                 ISO_OUT() == used && Core.IsoOptionalOut == optional &&
                 Core.IsoOptionalPending == pending && Core.IsoDeepPipes == 0 && PoolHeld == 0 &&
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
    Case = "grant after legacy page allocation";
    memset(&ep, 0, sizeof(ep));
    Core.IsoQueueMs = ms;
    Core.Hc.EventRing.Trbs = ms ? 2048UL : 1024UL;
    Core.Hc.Layout.PoolRingTrbs = 64;
    Core.Hc.Layout.PoolRingCount = 1;
    DmaAddress = 0x110000;
    DmaFail = fail;
    ep.TransferType = XHCI_PIPE_XFER_ISOCH;
    ep.Dci = 2;
    ep.Interval = 2;
    ep.MaxPacketSize = ep.MaxEsitPayload = 1023;
    live = Allocs - Frees;
    pipe = hcdCfgPipeNew(&Core, &Dev, &ep, 0, 0, &status);
    if (fail) {
        BUDGET_CHECK(!Core.IsoOptionalOut && !Core.IsoOptionalPending,
                     "failed legacy page returns its optional debit");
    }
    if (pipe != NULL) {
        BUDGET_CHECK(expected != 0 && pipe->IsoMaxPackets == expected &&
                     pipe->XferCount == HCD_ISO_PIPE_XFERS, "actual legacy grant");
        hcdCfgPipeFreeEx(&Core, &Dev, pipe, 1);
    } else {
        BUDGET_CHECK(expected == 0 && status == HCD_USBD_NO_MEMORY,
                     "resource shortage with no legacy grant");
    }
    BUDGET_CHECK(Allocs - Frees == live && !PoolHeld && !Dev.PoolRings &&
                 !DmaLive && !ISO_OUT() && !Core.IsoOptionalOut &&
                 !Core.IsoOptionalPending, "returned all provisional resources");
}

static void concurrent_deep(void)
{
    XHCI_PIPE_EP ep;
    PHCD_PIPE first;
    PHCD_PIPE second;
    HCD_PIPE legacy[3];
    HCD_CFG_SWITCH sw;
    LONG status;
    ULONG live;
    ULONG i;

    reset_fake();
    open_reset();
    Case = "deep producers share the ledger";
    Core.IsoWideRings = 1;
    Core.Hc.HcInfo.HciVersion = XHCI_HCIVERSION_1_0;
    Core.IsoQueueMs = 320;
    Core.Hc.IsoFenceEnabled = 1;
    Core.Hc.EventRing.Trbs = 2048;
    Core.Hc.Layout.PoolRingTrbs = 64;
    Core.Hc.Layout.PoolRingCount = XHCI_MAX_POOL_RINGS;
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
    BUDGET_CHECK(first != NULL && ISO_OUT() == 682, "first producer charged");
    if (first == NULL) {
        UseOther = 0;
        return;
    }
    ep.Dci = 3;
    second = hcdCfgPipeNew(&Core, &Dev, &ep, 1, first->IsoCount, &status);
    BUDGET_CHECK(second != NULL && second->IsoMaxPackets == 229 && second->Ring->Trbs == 461 &&
                 PIPE_OUT(second) == 484 && ISO_OUT() == 1166 &&
                 Core.IsoOptionalOut == 1024 &&
                 Dev.PoolRings == 2,
                 "second 1 ms producer uses the rest of the optional cap");
    if (second != NULL) {
        hcdCfgPipeFreeEx(&Core, &Dev, second, 1);
    }
    ep.Interval = 4;
    ep.MaxPacketSize = ep.MaxEsitPayload = 1;
    second = hcdCfgPipeNew(&Core, &Dev, &ep, 0, 0, &status);
    BUDGET_CHECK(second != NULL && Core.IsoDeepPipes == 2 &&
                 ISO_OUT() == 875, "smaller producer uses its full grant");
    if (second != NULL) {
        hcdCfgPipeFreeEx(&Core, &Dev, second, 1);
        BUDGET_CHECK(Core.IsoDeepPipes == 1, "closing one producer leaves the other");
    }
    Core.IsoCapOut += 1302;
    memset(legacy, 0, sizeof(legacy));
    ep.Interval = 2;
    for (i = 0; i < 3; i++) {
        legacy[i].Device = &Dev;
        (void)hcdCfgIsoPage(&Core, &Dev, &legacy[i], &ep, first->IsoCount);
    }
    BUDGET_CHECK(legacy[0].IsoCount == 71 && legacy[0].IsoPageVa == NULL &&
                 legacy[1].IsoCount == 71 && legacy[2].IsoCount == 71 &&
                 ISO_OUT() == 2197,
                 "narrow legacy attempts get only the baseline even over budget");
    for (i = 0; i < 3; i++) {
        hcdCfgIsoCountReturn(&Core, &legacy[i]);
        hcdCfgIsoPageRelease(&Core, &Dev, &legacy[i], 1);
    }

    Core.IsoCapOut -= 1302;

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
                 ISO_OUT() == 0 &&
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
    BUDGET_CHECK(DmaLive == 0 && Allocs - Frees == live && ISO_OUT() == 0,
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
    Core.IsoQueueMs = failed ? 0UL : 320UL;
    Core.IsoQueueFallback = failed;
    Core.IsoEventTried = 1;
    Core.IsoEventVa = failed ? NULL : Backing;
    Core.Hc.HcInfo.HciVersion = XHCI_HCIVERSION_0_96;
    Core.Hc.EventRing.Trbs = failed ? XHCI_EVENT_RING_TRBS : XHCI_EVENT_RING_ISO_TRBS;
    Core.Hc.Layout.PoolRingTrbs = 64;
    Core.Hc.Layout.PoolRingCount = 4;
    Core.Hc.Quirk.On[XHCI_QK_ISOCH_SUCCESS] = (UCHAR)quirk;
    DmaAddress = 0x110000;
    DmaFail = DmaLive = OtherLive = 0;
    UseOther = 1;
    PipeSpeedOverride = XHCI_PIPE_SPEED_FULL;
    live = Allocs - Frees;
    cfg_begin(1);
    cfg_iface(0, 0, 3, 1);
    cfg_ep(0x01, 1, 1023, 1);
    cfg_ep(0x81, 1, 1023, 1);
    cfg_ep(0x82, 1, 1023, 5);
    cfg_end();
    sel_begin(Cfg);
    sel_entry(0, 0, 3, 0);
    status = hcdCfgSelectOnce(&Core, &Dev, &Sel);
    out = Dev.Pipes[2];
    in = Dev.Pipes[3];
    if (failed) {
        BUDGET_CHECK(status == XHCI_USBD_STATUS_SUCCESS && out != NULL &&
                     out->IsoMaxPackets == 62 && in != NULL &&
                     in->IsoMaxPackets == 62 && Dev.Pipes[5] != NULL &&
                     Dev.PoolRings == 3 && ISO_OUT() == 3 * (quirk ? 133UL : 71UL),
                     "all three narrow pipes open at setting-zero grants");
        BUDGET_CHECK(HcdCfgResumeReplay(&Core, &Dev, 0) &&
                     out->IsoMaxPackets == 62 && Dev.PoolRings == 3,
                     "degraded replay keeps the setting-zero grants");
    } else {
        BUDGET_CHECK(status == XHCI_USBD_STATUS_SUCCESS && out != NULL &&
                     in != NULL && out->IsoMaxPackets == 328 &&
                     in->IsoMaxPackets == 328 && Dev.Pipes[5] != NULL,
                     "0.96 adds 1,792 entries to its 256, enough for both");
        BUDGET_CHECK(ISO_OUT() == 682 + 682 + 71 &&
                     Dev.PoolRings == 3 && PoolTakes == 3 && PoolHeld == 7,
                     "all three pipes hold a pool entitlement and charge once");
        if (out != NULL && in != NULL) {
            snapshot = out->Ring->BasePA;
            BUDGET_CHECK(HcdCfgResumeReplay(&Core, &Dev, 0) &&
                         out->Ring->BasePA == snapshot && Dev.PoolRings == 3,
                         "replay keeps the private rings and the pool count");
        }
    }
    sel_begin(NULL);
    BUDGET_CHECK(hcdCfgSelectOnce(&Core, &Dev, &Sel) == XHCI_USBD_STATUS_SUCCESS,
                 "unconfigure through the production transaction");
    BUDGET_CHECK(!PoolHeld && !Dev.PoolRings && !PoolBadGives &&
                 PoolTakes == PoolGives && !ISO_OUT() &&
                 !DmaLive && !OtherLive && Allocs - Frees == live,
                 "configuration teardown returns precisely the acquired resources");
    PipeSpeedOverride = UseOther = 0;
}

/* Work context. A wide page has the setting-zero size and admission at both
 * settings, whatever optional credits are out. */
static void configured_legacy_page(ULONG second, ULONG setting)
{
    static const UCHAR companion[] = {
        6, 0x30, 15, 0x80, 0, 0,
        8, 0x31, 0, 0, 1, 0, 1, 0
    };
    ULONG optional = setting ? 600UL : 0UL;
    ULONG i;
    ULONG live;
    LONG status;

    Case = "wide legacy page with outstanding baseline credits";
    reset_fake();
    open_reset();
    Core.IsoWideRings = Core.Hc.IsoFenceEnabled = 1;
    Core.IsoQueueMs = setting;
    Core.IsoEventTried = 1;
    Core.IsoEventVa = Backing;
    Core.Hc.HcInfo.HciVersion = XHCI_HCIVERSION_1_0;
    Core.Hc.HcInfo.Lec = 1;
    Core.Hc.HcInfo.Etc = 1;
    Core.Hc.IsoTbcEnabled = 1;
    Core.Hc.EventRing.Trbs = setting ? XHCI_EVENT_RING_ISO_TRBS :
                                          XHCI_EVENT_RING_BIG_TRBS;
    Core.Hc.Layout.PoolRingTrbs = 64;
    Core.Hc.Layout.PoolRingCount = 4;
    Core.IsoCapOut = 300;
    Core.IsoOptionalOut = optional;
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
                     Dev.Pipes[5] == NULL && Core.IsoCapOut == 300 &&
                     Core.IsoOptionalOut == optional,
                     "141 setting-zero credits offer no second mandatory page");
    } else {
        BUDGET_CHECK(status == XHCI_USBD_STATUS_SUCCESS && Dev.Pipes[3] != NULL &&
                     Dev.Pipes[3]->IsoPageVa != NULL && Core.IsoCapOut == 819 &&
                     Dev.Pipes[3]->IsoOptional == 0 &&
                     Core.IsoOptionalOut == optional,
                     "the page has its setting-zero size and no optional credits");
    }
    sel_begin(NULL);
    BUDGET_CHECK(hcdCfgSelectOnce(&Core, &Dev, &Sel) == XHCI_USBD_STATUS_SUCCESS,
                 "unconfigure the legacy pages");
    BUDGET_CHECK(Core.IsoCapOut == 300 && Core.IsoOptionalOut == optional && !DmaLive && !OtherLive &&
                 !PoolHeld && !PoolBadGives && Allocs - Frees == live,
                 "prior producers' credits survive open or rollback");
    PipeSpeedOverride = UseOther = 0;
}

/* Work context. Existing producers leave no setting-zero page for a narrow,
 * page-eligible high-speed endpoint, so its target needs a private ring. */
static void configured_narrow_page(void)
{
    LONG status;
    ULONG live;
    PHCD_PIPE pipe;

    Case = "narrow private ring with outstanding wide credits";
    reset_fake();
    open_reset();
    Core.IsoWideRings = Core.Hc.IsoFenceEnabled = 1;
    Core.IsoQueueMs = 20;
    PipeSpeedOverride = XHCI_PIPE_SPEED_HIGH;
    Core.IsoEventTried = 1;
    Core.IsoEventVa = Backing;
    Core.Hc.EventRing.Trbs = XHCI_EVENT_RING_ISO_TRBS;
    Core.Hc.Layout.PoolRingTrbs = 64;
    Core.Hc.Layout.PoolRingCount = 4;
    Core.IsoWideCapOut = 386;
    Core.IsoCapOut = 796 + Core.IsoWideCapOut;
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
    BUDGET_CHECK(status == XHCI_USBD_STATUS_SUCCESS && pipe != NULL &&
                 !pipe->IsoWideRing && HCD_ISO_DEEP(pipe) &&
                 pipe->IsoMaxPackets == 88 && pipe->Ring->Trbs == 179 &&
                 pipe->IsoCount == 71,
                 "the private ring has the exact target after wide credits");
    BUDGET_CHECK(ISO_OUT() == 1384 && Core.IsoWideCapOut == 386,
                 "the new 202-credit reservation is charged once");
    sel_begin(NULL);
    BUDGET_CHECK(hcdCfgSelectOnce(&Core, &Dev, &Sel) == XHCI_USBD_STATUS_SUCCESS &&
                 ISO_OUT() == 1182 && Core.IsoWideCapOut == 386 &&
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
    Core.Hc.Layout.PoolRingCount = 4;
    DmaAddress = 0x110000;
    DmaFail = DmaLive = OtherLive = 0;
    UseOther = 1;
    PipeSpeedOverride = XHCI_PIPE_SPEED_FULL;
    live = Allocs - Frees;
    cfg_begin(1);
    cfg_iface(0, 0, 2, 1);
    cfg_ep(0x01, 1, 1023, 1);
    cfg_ep(0x81, 2, 64, 0);
    cfg_iface(0, 1, 4, 1);
    cfg_ep(0x01, 2, 64, 0);
    cfg_ep(0x81, 2, 64, 0);
    cfg_ep(0x8E, 2, 64, 0);
    cfg_ep(0x8F, 2, 64, 0);
    cfg_iface(0, 2, 1, 1);
    cfg_ep(0x81, 2, 64, 0);
    cfg_iface(1, 0, 14, 1);
    cfg_ep(0x02, 1, 1023, 1);
    for (i = 1; i <= 13; i++) {
        cfg_ep((UCHAR)(i <= 13 ? i + 2 : 0x80 + i - 12), 2, 64, 0);
    }
    cfg_end();
    sel_begin(Cfg);
    sel_entry(0, 0, 2, 0);
    sel_entry(1, 0, 14, 0);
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
    sel_entry(0, 1, 4, 0);
    status = hcdCfgSelectInterface(&Core, &Dev, &Sel);
    BUDGET_CHECK(status == HCD_USBD_NO_MEMORY &&
                 PoolLastReserved == 3 && PoolCapRejects == 1 &&
                 Dev.PoolRings == XHCI_POOL_DEVICE_RINGS &&
                 Dev.Alternate[0] == 0 && Dev.Retained == stale,
                 "the fourth replacement exceeds the three released entitlements");
    sel_begin(NULL);
    sel_entry(0, 2, 1, 0);
    status = hcdCfgSelectInterface(&Core, &Dev, &Sel);
    BUDGET_CHECK(status == XHCI_USBD_STATUS_SUCCESS &&
                 PoolLastReserved == 3 && Dev.Alternate[0] == 2 &&
                 Dev.PoolRings == XHCI_POOL_DEVICE_RINGS - 2 && Dev.Retained == NULL,
                 "the reserved rings permit the single replacement");
    sel_begin(NULL);
    BUDGET_CHECK(hcdCfgSelectOnce(&Core, &Dev, &Sel) == XHCI_USBD_STATUS_SUCCESS,
                 "unconfigure the new alternate");
    HcdCfgIsoReap(&Core, 1);
    BUDGET_CHECK(!DmaLive && !OtherLive && !PoolHeld && !PoolBadGives &&
                 Allocs - Frees == live, "release all old and new backing");
    PipeSpeedOverride = UseOther = 0;
}

/* Work context. Open with a programmed event-ring size and verify both
 * submit limits, the reservation and its release. */
static void clamp_open(ULONG interval, ULONG payload, ULONG runs, ULONG ms,
                       ULONG events, ULONG used, ULONG target, ULONG grant,
                       ULONG trbs, ULONG charge)
{
    static RDCU_ISO_PACKET packets[XHCI_XFER_MAX_ISO_QUEUE_PACKETS + 1];
    XHCI_PIPE_EP ep;
    RDCU_XFER xfer;
    PHCD_PIPE pipe;
    LONG status;
    ULONG live;

    Case = "queue clamp boundary";
    reset_fake();
    open_reset();
    Core.IsoWideRings = Core.Hc.IsoFenceEnabled = 1;
    Core.IsoEventTried = 1;
    Core.IsoEventVa = Backing;
    Core.IsoQueueMs = ms;
    Core.Hc.HcInfo.HciVersion = XHCI_HCIVERSION_1_0;
    Core.Hc.EventRing.Trbs = events;
    Core.Hc.Layout.PoolRingTrbs = 64;
    Core.Hc.Layout.PoolRingCount = XHCI_MAX_POOL_RINGS;
    Core.IsoCapOut = used;
    DmaAddress = 0x110000;
    DmaFail = DmaLive = DmaBytes = 0;
    IsoClampNotes = IsoClampValue = 0;
    RunBound = runs;
    live = Allocs - Frees;
    memset(&ep, 0, sizeof(ep));
    ep.TransferType = XHCI_PIPE_XFER_ISOCH;
    ep.Dci = 2;
    ep.Interval = interval;
    ep.MaxEsitPayload = payload;
    ep.MaxPacketSize = payload > 1024 ? 1024 : payload;
    ep.MaxBurstSize = payload == 9216 ? 2 : 0;
    ep.Mult = payload == 9216 ? 2 : 0;

    pipe = hcdCfgPipeNew(&Core, &Dev, &ep, 0, 0, &status);
    BUDGET_CHECK(pipe != NULL && status == XHCI_USBD_STATUS_SUCCESS,
                 "queue setting does not refuse a usable endpoint");
    if (pipe != NULL) {
        BUDGET_CHECK(pipe->IsoMaxPackets == grant, "exact packet grant");
        BUDGET_CHECK(pipe->Ring->Trbs == trbs && trbs <= 2051,
                     "exact physical ring count within one segment");
        BUDGET_CHECK(PIPE_OUT(pipe) == charge && ISO_OUT() == used + charge &&
                     ISO_OUT() + 64 <= events &&
                     Core.IsoWideCapOut == (runs != 0 ? charge : 0),
                     "exact event ledger charge");
        memset(&xfer, 0, sizeof(xfer));
        xfer.StartPolicy = RDCU_ISO_ASAP;
        xfer.Packets = packets;
        xfer.PacketCount = grant;
        BUDGET_CHECK(XhciAdaptXferLimits(pipe, &xfer) == RDCU_OK,
                     "adapter accepts the reported packet count");
        xfer.PacketCount++;
        BUDGET_CHECK(XhciAdaptXferLimits(pipe, &xfer) == RDCU_E_PARAM,
                     "adapter refuses the packet count above the grant");
        BUDGET_CHECK(IsoClampNotes == 0 && hcdCfgIsoTarget(&Core, &ep) == target,
                     "a provisional open computes the target without logging");
        hcdCfgPipeFreeEx(&Core, &Dev, pipe, 1);
    }
    BUDGET_CHECK(Allocs - Frees == live && !DmaLive && !PoolHeld &&
                 !Dev.PoolRings && ISO_OUT() == used && !Core.IsoWideCapOut &&
                 !Core.IsoDeepPipes,
                 "close returns the ring, pool, memory and credits");
}

static void clamp_boundaries(void)
{
    static const ULONG target20[] = {168, 88, 48, 28};
    static const ULONG narrow20[] = {168, 112, 112, 62};
    static const ULONG narrowTrbs20[] = {339, 114, 114, 64};
    static const ULONG narrowCharge20[] = {362, 121, 121, 71};
    ULONG interval, payload, target320, wideTrbs, wideCharge;

    /* Only an interval of one microframe asks for more than 512. */
    clamp_open(0, 2, 0, 320, 4096, 0, 1024, 1024, 2051, 2082);
    clamp_open(0, 1, 0, 320, 4096, 0, 1024, 1024, 1026, 1057);
    clamp_open(1, 2, 0, 320, 4096, 0, 512, 510, 1023, 1046);
    clamp_open(3, 1023, 0, 320, 4096, 0, 328, 328, 659, 682);
    clamp_open(3, 1023, 0, 320, 4096, 3350, 328, 328, 659, 682);
    clamp_open(3, 1023, 0, 320, 4096, 3352, 328, 327, 657, 680);
    clamp_open(0, 4097, 2, 320, 4096, 0, 1024, 128, 512, 519);
    /* The target around the two caps, 8 packets above the asked time. */
    clamp_open(0, 2, 0, 62, 4096, 0, 504, 504, 1011, 1034);
    clamp_open(0, 2, 0, 63, 4096, 0, 512, 510, 1023, 1046);
    clamp_open(0, 2, 0, 64, 4096, 0, 520, 520, 1043, 1074);
    clamp_open(0, 2, 0, 126, 4096, 0, 1016, 1016, 2035, 2066);
    clamp_open(0, 2, 0, 127, 4096, 0, 1024, 1024, 2051, 2082);
    clamp_open(0, 2, 0, 0xFFFFFFFFUL, 4096, 0, 1024, 1024, 2051, 2082);
    clamp_open(1, 2, 0, 0xFFFFFFFFUL, 4096, 0, 512, 510, 1023, 1046);
    for (interval = 0; interval < 4; interval++) {
        target320 = interval == 0 ? 1024 : interval < 3 ? 512 : 328;
        for (payload = 2; payload <= 4096; payload += 4094) {
            clamp_open(interval, payload, 0, 320, 2048, 0, target320,
                       interval == 0 ? 555 : interval < 3 ? 510 : 328,
                       interval == 0 ? 1113 : interval < 3 ? 1023 : 659,
                       interval == 0 ? 1144 : interval < 3 ? 1046 : 682);
            clamp_open(interval, payload, 0, 20, 2048, 0, target20[interval],
                       narrow20[interval], narrowTrbs20[interval],
                       narrowCharge20[interval]);
        }
        wideTrbs = interval < 3 ? 512 : 64;
        wideCharge = interval < 3 ? 519 : 71;
        clamp_open(interval, 4097, 2, 320, 2048, 0, target320,
                   interval < 3 ? 128 : 30, wideTrbs, wideCharge);
        clamp_open(interval, 4097, 2, 20, 2048, 0, target20[interval],
                   interval < 3 ? 128 : 30, wideTrbs, wideCharge);
        clamp_open(interval, 9216, 4, 320, 2048, 0, target320,
                   interval < 3 ? 126 : 14, wideTrbs, wideCharge);
        clamp_open(interval, 9216, 4, 20, 2048, 0, target20[interval],
                   interval < 3 ? 126 : 14, wideTrbs, wideCharge);
    }
    clamp_open(3, 1023, 0, 320, 2048, 0, 328, 328, 659, 682);
    clamp_open(3, 1023, 0, 20, 2048, 0, 28, 62, 64, 71);
    clamp_open(0, 2, 0, 320, 2048, 1592, 1024, 183, 369, 392);
    /* A private ring only from the first packet above setting zero's 62. */
    clamp_open(3, 2, 0, 320, 2048, 1896, 328, 62, 64, 71);
    clamp_open(3, 2, 0, 320, 2048, 1833, 328, 62, 64, 71);
    clamp_open(3, 2, 0, 320, 2048, 1832, 328, 63, 129, 152);
    clamp_open(0, 2, 0, 320, 2048, 1913, 1024, 62, 64, 71);
    clamp_open(3, 1023, 0, 0, 1024, 0, 0, 62, 64, 71);
    clamp_open(0, 9216, 4, 0, 1024, 0, 0, 126, 512, 519);
}

/* Work context. Set up the event segment and fake allocation state. */
static ULONG clamp_config(ULONG speed, ULONG events, ULONG used, ULONG ms)
{
    reset_fake();
    open_reset();
    Core.IsoWideRings = Core.Hc.IsoFenceEnabled = 1;
    Core.IsoQueueMs = ms;
    Core.IsoEventTried = 1;
    Core.IsoEventVa = Backing;
    Core.Hc.EventRing.Trbs = events;
    Core.Hc.Layout.PoolRingTrbs = 64;
    Core.Hc.Layout.PoolRingCount = 4;
    Core.Hc.HcInfo.HciVersion = XHCI_HCIVERSION_1_0;
    Core.IsoCapOut = used;
    DmaAddress = 0x110000;
    DmaFail = DmaLive = 0;
    IsoClampNotes = IsoClampValue = 0;
    RunBound = 0;
    PipeSpeedOverride = speed;
    return Allocs - Frees;
}

static void clamp_drop(ULONG live, ULONG used)
{
    Dev.Gone = 1;
    HcdCfgDeviceGone(&Core, &Dev);
    XhciMemFree(Dev.Selected);
    Dev.Selected = NULL;
    HcdCfgIsoReap(&Core, 1);
    BUDGET_CHECK(ISO_OUT() == used && Core.IsoWideCapOut == 0 &&
                 Core.IsoOptionalOut == 0 && Core.IsoOptionalPending == 0 &&
                 !DmaLive && !PoolHeld && !Dev.PoolRings &&
                 !Core.IsoDeepPipes &&
                 Allocs - Frees == live, "drop returns the open's resources");
    HcdCfgIsoReap(&Core, 1);
    BUDGET_CHECK(ISO_OUT() == used && Allocs - Frees == live,
                 "second reap cannot return the charge or memory again");
    PipeSpeedOverride = 0;
}

static void clamp_descriptor(ULONG payload, UCHAR burst, UCHAR mult,
                             ULONG grant, ULONG trbs, ULONG charge)
{
    ULONG live, used, target, base;
    PHCD_PIPE pipe;
    UCHAR *comp;

    Case = "descriptor-driven queue grant";
    used = payload == 1023 ? 1742UL : 0UL;
    target = payload == 1023 ? 328UL : 1024UL;
    live = clamp_config(payload == 1023 ? XHCI_PIPE_SPEED_FULL :
                        XHCI_PIPE_SPEED_SUPER, 2048,
                        used, 320);
    cfg_begin(1);
    cfg_iface(0, 0, 1, 1);
    cfg_ep(0x01, 1, (USHORT)(used ? payload : 1024UL), 1);
    if (!used) {
        comp = Cfg + CfgLen;
        comp[0] = 6;
        comp[1] = XHCI_PIPE_DT_SS_COMPANION;
        comp[2] = burst;
        comp[3] = mult;
        comp[4] = (UCHAR)(payload & 0xFFUL);
        comp[5] = (UCHAR)(payload >> 8);
        CfgLen += 6;
    }
    cfg_end();
    sel_begin(Cfg);
    sel_entry(0, 0, 1, 0);
    if (used) {
        CommandCode = XHCI_CC_RESOURCE_ERROR;
        BUDGET_CHECK(hcdCfgSelectOnce(&Core, &Dev, &Sel) !=
                         XHCI_USBD_STATUS_SUCCESS &&
                     !IsoClampNotes && Dev.Pipes[2] == NULL &&
                     ISO_OUT() == used && !Core.IsoOptionalOut &&
                     !Core.IsoOptionalPending && !DmaLive && Allocs - Frees == live,
                     "failed Configure Endpoint unwinds without a clamp note");
        CommandCode = XHCI_CC_SUCCESS;
        sel_begin(Cfg);
        sel_entry(0, 0, 1, 0);
    }
    BUDGET_CHECK(hcdCfgSelectOnce(&Core, &Dev, &Sel) == XHCI_USBD_STATUS_SUCCESS,
                 "descriptor opens through configuration");
    pipe = Dev.Pipes[2];
    BUDGET_CHECK(pipe != NULL && pipe->Ep.MaxEsitPayload == payload &&
                 pipe->Ep.Interval == (used ? 3UL : 0UL) &&
                 pipe->IsoMaxPackets == grant && pipe->Ring->Trbs == trbs &&
                 PIPE_OUT(pipe) == charge && ISO_OUT() == used + charge,
                 "decoded interval and payload determine the grant and charge");
    BUDGET_CHECK(IsoClampNotes == 1 && IsoClampValue == ((target << 16) | grant),
                 "commit emits one note with target and grant");
    if (used && pipe != NULL) {
        base = pipe->Ring->BasePA;
        BUDGET_CHECK(HcdCfgResumeReplay(&Core, &Dev, 0) &&
                     pipe->Ring->BasePA == base && pipe->Ring->Trbs == trbs &&
                     pipe->IsoMaxPackets == grant && PIPE_OUT(pipe) == charge &&
                     ISO_OUT() == used + charge && IsoClampNotes == 1,
                     "replay reuses the clamped grant, ring and charge");
        CommandCode = XHCI_CC_RESOURCE_ERROR;
        BUDGET_CHECK(!HcdCfgResumeReplay(&Core, &Dev, 0) &&
                     Dev.Pipes[2] == pipe && pipe->Ring->Trbs == trbs &&
                     pipe->IsoMaxPackets == grant && PIPE_OUT(pipe) == charge &&
                     ISO_OUT() == used + charge && IsoClampNotes == 1 &&
                     Core.IsoOptionalOut == charge - 71 && !Core.IsoOptionalPending,
                     "failed replay leaves the same charge for device drop");
        /* Model publication before a failed restore ends in device drop. */
        pipe->IsoPublished = 1;
    }
    clamp_drop(live, used);
}

static void clamp_pool_exhausted(void)
{
    ULONG live;
    PHCD_PIPE pipe;

    Case = "queue grant with the common pool exhausted";
    live = clamp_config(XHCI_PIPE_SPEED_FULL, 2048, 1902, 20);
    PoolOtherHeld = 0xFFFFFFFFUL;
    cfg_begin(1);
    cfg_iface(0, 0, 1, 1);
    cfg_ep(0x01, 1, 1023, 1);
    cfg_end();
    sel_begin(Cfg);
    sel_entry(0, 0, 1, 0);
    BUDGET_CHECK(hcdCfgSelectOnce(&Core, &Dev, &Sel) == HCD_USBD_NO_MEMORY,
                 "a private ring needs the same pool entitlement as setting zero");
    pipe = Dev.Pipes[2];
    BUDGET_CHECK(pipe == NULL && ISO_OUT() == 1902 &&
                 !Core.IsoOptionalOut && !Dev.PoolRings && !PoolHeld,
                 "pool refusal leaves the ledgers and ownership unchanged");
    PoolOtherHeld = 0;
    clamp_drop(live, 1902);
}

static void clamp_alternate(void)
{
    ULONG live;

    Case = "alternate rollback and clamp note";
    live = clamp_config(XHCI_PIPE_SPEED_FULL, 2048, 1742, 320);
    cfg_begin(1);
    cfg_iface(0, 0, 1, 1);
    cfg_ep(0x82, 1, 0, 1);
    cfg_iface(0, 1, 1, 1);
    cfg_ep(0x01, 1, 1023, 1);
    cfg_end();
    sel_begin(Cfg);
    sel_entry(0, 0, 1, 0);
    BUDGET_CHECK(hcdCfgSelectOnce(&Core, &Dev, &Sel) == XHCI_USBD_STATUS_SUCCESS &&
                 Dev.Pipes[5] != NULL, "install the old alternate before switching");
    sel_begin(NULL);
    sel_entry(0, 1, 1, 0);
    ControlFailAt = Reqs + 1;
    ControlStalls = 1;
    BUDGET_CHECK(hcdCfgSelectInterface(&Core, &Dev, &Sel) !=
                     XHCI_USBD_STATUS_SUCCESS &&
                 Sel.Outcome == XHCI_CFG_OUT_ROLLEDBACK && !IsoClampNotes &&
                 Dev.Pipes[2] == NULL && Dev.Pipes[5] != NULL &&
                 ISO_OUT() == 1742 && !Core.IsoOptionalOut &&
                 !Core.IsoOptionalPending && !DmaLive,
                 "failed SET_INTERFACE rolls back without a clamp note");
    ControlFailAt = 0;
    sel_begin(NULL);
    sel_entry(0, 1, 1, 0);
    BUDGET_CHECK(hcdCfgSelectInterface(&Core, &Dev, &Sel) ==
                     XHCI_USBD_STATUS_SUCCESS && Dev.Pipes[2] != NULL &&
                 IsoClampNotes == 1 && IsoClampValue == ((328UL << 16) | 108UL),
                 "successful retry logs the committed alternate once");
    clamp_drop(live, 1742);
}

static void clamp_config_ep(UCHAR address, UCHAR interval, ULONG wide)
{
    static const UCHAR narrow[] = { 6, 0x30, 0, 0, 2, 0 };
    static const UCHAR twoRuns[] = { 6, 0x30, 4, 0, 1, 16 };

    cfg_ep(address, 1, (USHORT)(wide ? 1024 : 2), interval);
    memcpy(Cfg + CfgLen, wide ? twoRuns : narrow, sizeof(narrow));
    CfgLen += sizeof(narrow);
}

static void clamp_siblings(ULONG reverse, ULONG wide, ULONG both1ms)
{
    ULONG live, used = 700;
    PHCD_PIPE first, sibling;

    Case = "selected configuration keeps sibling credits";
    live = clamp_config(XHCI_PIPE_SPEED_SUPER, 2048, used, 320);
    UseOther = 1;
    cfg_begin(1);
    cfg_iface(0, 0, 2, 1);
    if (reverse) {
        clamp_config_ep(0x02, 4, wide);
    }
    clamp_config_ep(0x01, (UCHAR)(both1ms ? 4 : 2), 0);
    if (!reverse) {
        clamp_config_ep(0x02, 4, wide);
    }
    cfg_end();
    sel_begin(Cfg);
    sel_entry(0, 0, 2, 0);
    BUDGET_CHECK(hcdCfgSelectOnce(&Core, &Dev, &Sel) == XHCI_USBD_STATUS_SUCCESS,
                 "publish both endpoints");
    first = Dev.Pipes[2];
    sibling = Dev.Pipes[4];
    BUDGET_CHECK(first != NULL && sibling != NULL && first->IsoCount == 71 &&
                 sibling->IsoCount == 71 && sibling->IsoWideRing == wide &&
                 Core.IsoCapOut == used + 142 &&
                 Core.IsoOptionalOut == (wide || (!reverse && !both1ms) ? 975UL : 1024UL),
                 "in either order the sibling keeps its setting-zero charge");
    clamp_drop(live, used);
    BUDGET_CHECK(!OtherLive, "release the second DMA extent");
    UseOther = 0;
}

static void clamp_later_device(ULONG wide, ULONG mandatory)
{
    HCD_USB_DEVICE later;
    ULONG live;

    Case = "a later device fits beside optional depth";
    live = clamp_config(XHCI_PIPE_SPEED_SUPER, 2048, 0, 320);
    later = Dev;
    later.SlotId = 2;
    cfg_begin(1);
    cfg_iface(0, 0, 1, 1);
    clamp_config_ep(0x01, 2, 0);
    cfg_end();
    sel_begin(Cfg);
    sel_entry(0, 0, 1, 0);
    BUDGET_CHECK(hcdCfgSelectOnce(&Core, &Dev, &Sel) == XHCI_USBD_STATUS_SUCCESS &&
                 Dev.Pipes[2] != NULL && ISO_OUT() == 1046,
                 "first device publishes a clamped private ring");
    RunBound = mandatory ? 129UL : 0UL;
    cfg_begin(1);
    cfg_iface(0, 0, (UCHAR)(mandatory ? 1 : 2), 1);
    clamp_config_ep(0x02, 4, wide);
    if (!mandatory) {
        clamp_config_ep(0x03, 4, wide);
    }
    cfg_end();
    sel_begin(Cfg);
    sel_entry(0, 0, mandatory ? 1 : 2, 0);
    UseOther = 1;
    BUDGET_CHECK(hcdCfgSelectOnce(&Core, &later, &Sel) == XHCI_USBD_STATUS_SUCCESS &&
                 later.Pipes[4] != NULL &&
                 PIPE_OUT(later.Pipes[4]) == (mandatory ? 519UL : wide ? 71UL : 170UL) &&
                 (mandatory ? later.Pipes[4]->IsoPageVa != NULL :
                  later.Pipes[6] != NULL && PIPE_OUT(later.Pipes[6]) == 71) &&
                 ISO_OUT() == (mandatory ? 1565UL : wide ? 1188UL : 1287UL) &&
                 Core.IsoOptionalOut == (wide ? 925UL : 1024UL),
                 "the later select gets all baseline rings within the envelope");
    UseOther = 0;
    later.Gone = 1;
    HcdCfgDeviceGone(&Core, &later);
    XhciMemFree(later.Selected);
    clamp_drop(live, 0);
}

static void production_pool_opens(ULONG events, ULONG setting, ULONG deep)
{
    static HCD_USB_DEVICE devices[3];
    XHCI_PIPE_EP ep;
    PHCD_PIPE pipe;
    ULONG live, i, count, charge;
    LONG status;

    Case = deep ? "production pool after an idle deep grant" :
                  "production pool baseline beyond usable event credits";
    live = clamp_config(XHCI_PIPE_SPEED_FULL, events, 0, setting);
    Core.Hc.Layout.PoolRingCount = XHCI_MAX_POOL_RINGS;
    for (i = 0; i < 3; i++) {
        devices[i] = Dev;
        devices[i].SlotId = i + 1;
    }
    memset(&ep, 0, sizeof(ep));
    ep.TransferType = XHCI_PIPE_XFER_ISOCH;
    ep.Dci = 2;
    charge = 0;
    if (deep) {
        ep.Interval = 3;
        ep.MaxPacketSize = ep.MaxEsitPayload = 1023;
        pipe = hcdCfgPipeNew(&Core, &devices[2], &ep, 0, 0, &status);
        devices[2].Pipes[ep.Dci] = pipe;
        BUDGET_CHECK(pipe != NULL && status == XHCI_USBD_STATUS_SUCCESS &&
                     HCD_ISO_DEEP(pipe) && pipe->IsoMaxPackets == 328 &&
                     pipe->Ring->Trbs == 659 && PIPE_OUT(pipe) == 682 &&
                     Core.IsoOptionalOut == 611 &&
                     ISO_OUT() == 682 && devices[2].PoolRings == 1,
                     "idle 2048-entry segment gives all 328 packets");
        charge = 682;
    }
    ep.Interval = 15;
    ep.MaxPacketSize = ep.MaxEsitPayload = 2;
    count = events == 2048 ? 28UL : 14UL;
    for (i = 0; i < count; i++) {
        ep.Dci = 2 + i % 14UL;
        pipe = hcdCfgPipeNew(&Core, &devices[i / 14UL], &ep, 0, 0, &status);
        devices[i / 14UL].Pipes[ep.Dci] = pipe;
        BUDGET_CHECK(pipe != NULL && status == XHCI_USBD_STATUS_SUCCESS &&
                     pipe->PoolIndex != 0xFFFFFFFFUL && pipe->IsoPageVa == NULL &&
                     pipe->IsoMaxPackets == 62 &&
                     PIPE_OUT(pipe) == 71 &&
                     ISO_OUT() == charge + (i + 1UL) * 71UL &&
                     Core.IsoOptionalOut == (deep ? 611UL : 0UL),
                     "each narrow pool open succeeds and carries its baseline debit");
    }
    BUDGET_CHECK(devices[0].PoolRings == 14 &&
                 devices[1].PoolRings == count - 14 && PoolTakes == count + deep,
                 "all 14 rings per device fit within the production pool");
    for (i = 0; i < 3; i++) {
        devices[i].Gone = 1;
        HcdCfgDeviceGone(&Core, &devices[i]);
    }
    clamp_drop(live, 0);
}

static PHCD_PIPE ledger_open(PHCD_USB_DEVICE dev, ULONG dci, ULONG interval,
                             ULONG payload)
{
    XHCI_PIPE_EP ep;
    LONG status;
    PHCD_PIPE pipe;

    memset(&ep, 0, sizeof(ep));
    ep.TransferType = XHCI_PIPE_XFER_ISOCH;
    ep.Dci = dci;
    ep.Interval = interval;
    ep.MaxPacketSize = payload > 1024 ? 1024 : payload;
    ep.MaxEsitPayload = payload;
    pipe = hcdCfgPipeNew(&Core, dev, &ep, 0, 0, &status);
    BUDGET_CHECK((pipe != NULL) == (status == XHCI_USBD_STATUS_SUCCESS),
                 "open status agrees with the returned pipe");
    return pipe;
}

static void private_ring_dma_failure(void)
{
    PHCD_PIPE pipe;
    ULONG live;

    Case = "setting-zero open after private DMA fails";
    live = clamp_config(XHCI_PIPE_SPEED_FULL, 2048, 0, 320);
    DmaRequests = 0;
    DmaLimit = 4096;
    pipe = ledger_open(&Dev, 2, 3, 1023);
    BUDGET_CHECK(DmaRequests == 1 && DmaSizes[0] == 12288UL &&
                 DmaCredits[0] == 682 && DmaOptional[0] == 611 && !DmaPending[0],
                 "the private ring is charged before its allocation");
    BUDGET_CHECK(pipe != NULL && pipe->Ring->Trbs == 64 && pipe->IsoCount == 71 &&
                 Core.IsoCapOut == 71 && !Core.IsoWideCapOut &&
                 !Core.IsoOptionalOut && !Core.IsoOptionalPending,
                 "the pipe left has only the setting-zero charge");
    if (pipe != NULL) {
        hcdCfgPipeFreeEx(&Core, &Dev, pipe, 1);
    }
    DmaLimit = 0;
    clamp_drop(live, 0);
}

/* A private ring whose endpoint is still enabled is held, but its pool entry
 * goes back when the setting-zero pipe's would. */
static void deep_held_pool_entry(void)
{
    PHCD_PIPE pipe;
    ULONG live;

    Case = "held private ring returns its pool entry";
    live = clamp_config(XHCI_PIPE_SPEED_FULL, 2048, 0, 320);
    pipe = ledger_open(&Dev, 2, 3, 1023);
    BUDGET_CHECK(pipe != NULL && HCD_ISO_DEEP(pipe) && Dev.PoolRings == 1,
                 "private ring holds one pool entry");
    if (pipe != NULL) {
        pipe->IsoPublished = 1;
        Common[(COMMON_DEVICE + 32UL * 2UL) / 4UL] = XHCI_EP_STATE_RUNNING;
        hcdCfgPipeFree(&Core, &Dev, pipe);
        BUDGET_CHECK(Dev.Retained == pipe && !Dev.PoolRings && !PoolHeld &&
                     hcdCfgRetainedCount(&Dev) == 0 && Core.IsoCapOut == 71 &&
                     Core.IsoOptionalOut == 611 && DmaLive,
                     "the ring and its credits stay, the entry does not");
        Common[(COMMON_DEVICE + 32UL * 2UL) / 4UL] = 0;
    }
    clamp_drop(live, 0);
    BUDGET_CHECK(!PoolBadGives, "the entry is returned once");
}

/* A stop clears the ledger while a published private ring still exists. */
static void deep_free_after_stop(void)
{
    PHCD_PIPE pipe;
    ULONG live;

    Case = "free of a private ring after stop";
    live = clamp_config(XHCI_PIPE_SPEED_FULL, 2048, 0, 320);
    pipe = ledger_open(&Dev, 2, 3, 1023);
    Core.IsoCapOut = Core.IsoOptionalOut = 0;
    if (pipe != NULL) {
        pipe->IsoPublished = 1;
        hcdCfgPipeFreeEx(&Core, &Dev, pipe, 1);
    }
    HcdCfgIsoReap(&Core, 1);
    BUDGET_CHECK(!ISO_OUT() && !Core.IsoOptionalOut && !Core.IsoOptionalPending,
                 "a late return cannot underflow either counter");
    pipe = ledger_open(&Dev, 2, 3, 1023);
    BUDGET_CHECK(pipe != NULL && pipe->IsoMaxPackets == 328,
                 "the next start has its full optional room");
    if (pipe != NULL) {
        hcdCfgPipeFreeEx(&Core, &Dev, pipe, 1);
    }
    clamp_drop(live, 0);
}

static void degraded_wide_order(ULONG reverse)
{
    XHCI_PIPE_EP ep;
    PHCD_PIPE first, second;
    ULONG live;
    LONG status;

    Case = "degraded 256-entry wide open orders";
    live = clamp_config(XHCI_PIPE_SPEED_SUPER, 256, 0, 0);
    Core.IsoQueueFallback = 1;
    Core.IsoEventVa = NULL;
    memset(&ep, 0, sizeof(ep));
    ep.TransferType = XHCI_PIPE_XFER_ISOCH;
    ep.Dci = 2;
    ep.MaxPacketSize = 1024;
    ep.MaxEsitPayload = 4097;
    ep.Interval = reverse ? 3 : 0;
    first = hcdCfgPipeNew(&Core, &Dev, &ep, 0, 0, &status);
    ep.Dci = 4;
    ep.Interval = reverse ? 0 : 3;
    second = hcdCfgPipeNew(&Core, &Dev, &ep, 0, 0, &status);
    BUDGET_CHECK(first != NULL && second != NULL &&
                 PIPE_OUT(first) == (reverse ? 71UL : 121UL) &&
                 PIPE_OUT(second) == 71 && ISO_OUT() == (reverse ? 142UL : 192UL) &&
                 !Core.IsoOptionalOut && !Core.IsoOptionalPending,
                 "both wide pipes fit using legacy optional allowance");
    if (second != NULL) {
        hcdCfgPipeFreeEx(&Core, &Dev, second, 1);
    }
    if (first != NULL) {
        hcdCfgPipeFreeEx(&Core, &Dev, first, 1);
    }
    clamp_drop(live, 0);
}

static void degraded_wide(void)
{
    ULONG live;

    Case = "wide page after event DMA failure";
    live = clamp_config(XHCI_PIPE_SPEED_SUPER, 256, 0, 0);
    Core.IsoQueueFallback = 1;
    Core.IsoEventVa = NULL;
    RunBound = 33;
    cfg_begin(1);
    cfg_iface(0, 0, 2, 1);
    clamp_config_ep(0x01, 4, 0);
    clamp_config_ep(0x02, 4, 1);
    cfg_end();
    sel_begin(Cfg);
    sel_entry(0, 0, 2, 0);
    BUDGET_CHECK(hcdCfgSelectOnce(&Core, &Dev, &Sel) == HCD_USBD_NO_MEMORY &&
                 Dev.Pipes[2] == NULL && Dev.Pipes[4] == NULL &&
                 ISO_OUT() == 0,
                 "121 available credits cannot offer a mandatory wide page");
    clamp_drop(live, 0);
}

static PHCD_PIPE ledger_bulk(PHCD_USB_DEVICE dev, ULONG dci)
{
    XHCI_PIPE_EP ep;
    LONG status;

    memset(&ep, 0, sizeof(ep));
    ep.TransferType = XHCI_PIPE_XFER_BULK;
    ep.Dci = dci;
    ep.MaxPacketSize = 512;
    return hcdCfgPipeNew(&Core, dev, &ep, 0, 0, &status);
}

static void ledger_dma_done(void)
{
    ULONG i;

    for (i = 0; i < REPLAY_DMA_SLOTS; i++) {
        BUDGET_CHECK(!ReplayBytes[i], "each replay DMA extent was returned");
    }
    ReplayDma = 0;
}

static void paired_pool_pressure(ULONG setting, ULONG entries)
{
    ULONG optional = !setting ? 0UL : entries == 4096 ? 1222UL : 1024UL;
    static ULONG zero[15];
    HCD_USB_DEVICE later, pool;
    PHCD_PIPE pipes[16];
    PHCD_PIPE wide, nextWide;
    ULONG live, i, usable, payload;

    Case = "paired production pool and wide admissions";
    live = clamp_config(XHCI_PIPE_SPEED_FULL, entries, 0, setting);
    Core.Hc.Layout.PoolRingCount = XHCI_MAX_POOL_RINGS;
    ReplayDma = 1;
    usable = Core.Hc.EventRing.Trbs - 64;
    later = pool = Dev;
    later.SlotId = 2;
    pool.SlotId = 3;
    pipes[0] = ledger_open(&Dev, 2, 3, 1023);
    pipes[1] = ledger_open(&Dev, 3, 3, 1023);
    BUDGET_CHECK(pipes[0] != NULL && pipes[1] != NULL, "both 1 ms pipes open");
    if (setting && pipes[0] != NULL && pipes[1] != NULL) {
        hcdCfgIsoClampNote(&Core, pipes[1]);
        if (entries == 4096) {
            BUDGET_CHECK(pipes[0]->IsoMaxPackets == 328 &&
                         pipes[1]->IsoMaxPackets == 328 &&
                         PIPE_OUT(pipes[1]) == 682 && Core.IsoOptionalOut == 1222 &&
                         !IsoClampNotes, "both pipes get the full 320 ms");
        } else
        BUDGET_CHECK(pipes[0]->IsoMaxPackets == 328 && pipes[1]->IsoMaxPackets == 229 &&
                     PIPE_OUT(pipes[1]) == 484 && pipes[1]->Ring->Trbs == 461 &&
                     Core.IsoOptionalOut == 1024 && IsoClampNotes == 1 &&
                     IsoClampValue == ((328UL << 16) | 229UL),
                     "second pipe spends the remaining cap and reports 229 packets");
    }

    for (i = 0; i <= 14; i++) {
        if (i != 0) {
            pipes[i + 1] = ledger_open(&pool, i + 1, 15, 2);
            BUDGET_CHECK(pipes[i + 1] != NULL, "production pool admits each narrow pipe");
        }
        BUDGET_CHECK(ISO_OUT() == (i + 2) * 71 + optional,
                     "each additional narrow pipe carries its full baseline");
        if (!setting) {
            zero[i] = ISO_OUT();
        } else {
            BUDGET_CHECK(ISO_OUT() <= zero[i] + usable - 960,
                         "each additional pool open preserves the paired bound");
        }
        if (i == 8) {
            for (payload = 4097; payload <= 9216; payload += 5119) {
                wide = ledger_open(&later, 2, 3, payload);
                BUDGET_CHECK(wide != NULL && PIPE_OUT(wide) == 71,
                             "later device gets the two-run and four-run wide pool baselines");
                if (wide != NULL) {
                    hcdCfgPipeFreeEx(&Core, &later, wide, 1);
                }
            }
            RunBound = 33;
            wide = ledger_open(&later, 2, 3, 9216);
            BUDGET_CHECK(wide != NULL && wide->IsoPageVa != NULL &&
                         PIPE_OUT(wide) == 179 &&
                         Core.IsoOptionalOut == optional,
                         "later mandatory page fits with optional credits out");
            nextWide = ledger_open(&later, 3, 3, 9216);
            BUDGET_CHECK(nextWide == NULL,
                         "the first page's legacy allowance leaves too little for a second");
            if (nextWide != NULL) {
                hcdCfgPipeFreeEx(&Core, &later, nextWide, 1);
            }
            if (wide != NULL) {
                hcdCfgPipeFreeEx(&Core, &later, wide, 1);
            }
            RunBound = 0;
            if (setting) {
                PoolOtherHeld = 0xFFFFFFFFUL;
                wide = ledger_open(&later, 2, 3, 1023);
                BUDGET_CHECK(wide == NULL && Core.IsoOptionalOut == optional,
                             "no private ring with the pool exhausted");
                if (wide != NULL) {
                    hcdCfgPipeFreeEx(&Core, &later, wide, 1);
                }
                PoolOtherHeld = 0;
            }
        }
    }
    for (i = 0; i < 16; i++) {
        if (pipes[i] != NULL) {
            hcdCfgPipeFreeEx(&Core, i < 2 ? &Dev : &pool, pipes[i], 1);
        }
    }
    clamp_drop(live, 0);
    ledger_dma_done();
}

/* A headset's two 320 ms directions, its feedback endpoint, then a camera
 * that plans 32 packets of 500 us. The microphone direction takes twenty
 * requests of sixteen packets, so its grant must be 320 or more. */
static void headset_then_camera(ULONG entries)
{
    HCD_USB_DEVICE camera;
    PHCD_PIPE pipes[5];
    ULONG live, i;

    Case = "a headset at full depth, then a camera";
    live = clamp_config(XHCI_PIPE_SPEED_FULL, entries, 0, 320);
    Core.Hc.Layout.PoolRingCount = XHCI_MAX_POOL_RINGS;
    ReplayDma = 1;
    camera = Dev;
    camera.SlotId = 2;
    pipes[0] = ledger_open(&Dev, 2, 3, 192);
    pipes[1] = ledger_open(&Dev, 3, 3, 96);
    pipes[2] = ledger_open(&Dev, 5, 3, 3);
    pipes[3] = ledger_open(&camera, 3, 2, 3072);
    pipes[4] = ledger_open(&camera, 5, 3, 3072);
    for (i = 0; i < 5; i++) {
        BUDGET_CHECK(pipes[i] != NULL && pipes[i]->IsoMaxPackets >= 62,
                     "every pipe reports setting zero's packets or more");
    }
    BUDGET_CHECK(pipes[0] != NULL && pipes[0]->IsoMaxPackets == 328 &&
                 pipes[1] != NULL && pipes[2] != NULL &&
                 pipes[1]->IsoMaxPackets == (entries == 4096 ? 328UL : 229UL) &&
                 pipes[2]->IsoMaxPackets == (entries == 4096 ? 328UL : 62UL),
                 "the full segment holds both directions and the feedback");
    for (i = 0; i < 5; i++) {
        if (pipes[i] != NULL) {
            hcdCfgPipeFreeEx(&Core, i < 3 ? &Dev : &camera, pipes[i], 1);
        }
    }
    clamp_drop(live, 0);
    ledger_dma_done();
}

/* The full segment's 3,072 optional credits hold `count` pipes at their
 * full depth and leave `left` over. The next pipe gets `next` packets. */
static void optional_room(ULONG speed, ULONG interval, ULONG count, ULONG left,
                          ULONG next)
{
    PHCD_PIPE pipes[8];
    ULONG live, i;

    Case = "how many full private rings the 4,096-entry segment holds";
    live = clamp_config(speed, 4096, 0, 320);
    Core.Hc.Layout.PoolRingCount = XHCI_MAX_POOL_RINGS;
    ReplayDma = 1;
    for (i = 0; i <= count; i++) {
        pipes[i] = ledger_open(&Dev, i + 2, interval, 1023);
        BUDGET_CHECK(pipes[i] != NULL &&
                     (pipes[i]->IsoMaxPackets == (interval == 3 ? 328UL :
                                                interval ? 510UL : 1024UL)) ==
                         (i < count),
                     "full depth for the counted pipes and not for the next");
        if (i == count) {
            BUDGET_CHECK(pipes[i] != NULL && pipes[i]->IsoMaxPackets == next,
                         "the next pipe's own grant");
        }
        if (i + 1 == count) {
            BUDGET_CHECK(ISO_OPT_CAP() == 3072 &&
                         ISO_OPT_CAP() - Core.IsoOptionalOut == left,
                         "the optional credits left");
        }
    }
    for (i = 0; i <= count; i++) {
        if (pipes[i] != NULL) {
            hcdCfgPipeFreeEx(&Core, &Dev, pipes[i], 1);
        }
    }
    clamp_drop(live, 0);
    ledger_dma_done();
}

/* A switch at the device's pool cap lends the old pipe's pool entry to the
 * private ring that replaces it. */
static void alternate_private_at_cap(void)
{
    ULONG live, i;
    PHCD_PIPE pipe;

    Case = "private ring over a switch at the pool cap";
    live = clamp_config(XHCI_PIPE_SPEED_FULL, 4096, 0, 320);
    Core.Hc.Layout.PoolRingCount = XHCI_MAX_POOL_RINGS;
    ReplayDma = 1;
    SleepDrains = 1;
    cfg_begin(1);
    for (i = 0; i < 2; i++) {
        cfg_iface(0, (UCHAR)i, 1, 1);
        cfg_ep(0x01, 1, 1023, 1);
    }
    cfg_iface(1, 0, 15, 1);
    for (i = 0; i < 15; i++) {
        cfg_ep((UCHAR)(i < 14 ? i + 2 : 0x81), 2, 64, 0);
    }
    cfg_end();
    sel_begin(Cfg);
    sel_entry(0, 0, 1, 0);
    sel_entry(1, 0, 15, 0);
    BUDGET_CHECK(hcdCfgSelectOnce(&Core, &Dev, &Sel) == XHCI_USBD_STATUS_SUCCESS &&
                 Dev.PoolRings == XHCI_POOL_DEVICE_RINGS && Dev.Pipes[2] != NULL,
                 "sixteen endpoints fill the device's pool share");
    for (i = 0; i < 2; i++) {
        if (Dev.Pipes[2] != NULL) {
            Dev.Pipes[2]->IsoPublished = 1;
        }
        sel_begin(NULL);
        sel_entry(0, 1 - i, 1, 0);
        BUDGET_CHECK(hcdCfgSelectInterface(&Core, &Dev, &Sel) ==
                         XHCI_USBD_STATUS_SUCCESS, "the switch succeeds");
        pipe = Dev.Pipes[2];
        BUDGET_CHECK(pipe != NULL && HCD_ISO_DEEP(pipe) &&
                     pipe->IsoMaxPackets == 328 &&
                     Dev.PoolRings == XHCI_POOL_DEVICE_RINGS,
                     "the replacement is a private ring on the lent entry");
    }
    SleepDrains = 0;
    clamp_drop(live, 0);
    ledger_dma_done();
}

/* A published pool-ring pipe closed while its endpoint may still produce
 * keeps its charge out of the fence at either setting. */
static void unproven_close(void)
{
    PHCD_PIPE pipe;
    ULONG live, setting;

    Case = "close without a proof";
    for (setting = 0; setting <= 20; setting += 20) {
        live = clamp_config(XHCI_PIPE_SPEED_FULL, setting ? 4096UL : 1024UL, 0,
                            setting);
        pipe = ledger_open(&Dev, 2, 3, 1023);
        BUDGET_CHECK(pipe != NULL && !HCD_ISO_DEEP(pipe) && ISO_OUT() == 71,
                     "20 ms fits the pool ring");
        if (pipe != NULL) {
            pipe->IsoPublished = 1;
            Common[(COMMON_DEVICE + 32UL * 2UL) / 4UL] = XHCI_EP_STATE_RUNNING;
            hcdCfgPipeFree(&Core, &Dev, pipe);
            Common[(COMMON_DEVICE + 32UL * 2UL) / 4UL] = 0;
        }
        HcdCfgIsoReap(&Core, 1);
        BUDGET_CHECK(Core.IsoCapOut == 71 && !Core.IsoCreditsPending,
                     "no drain returns the charge of an uncertain producer");
        Core.IsoCapOut = 0;
        clamp_drop(live, 0);
    }
}

static void paired_admission(ULONG setting, ULONG fallback, ULONG atCap)
{
    HCD_USB_DEVICE other, later;
    PHCD_PIPE bulk[15], narrow[13], deep[2], attempt;
    ULONG live, i, count, delta;

    Case = atCap ? "paired device pool cap" : "paired mandatory page threshold";
    delta = setting && !fallback ? 1024UL : 0UL;
    live = clamp_config(XHCI_PIPE_SPEED_FULL, 1024UL + delta, 0,
                        delta ? setting : 0);
    Core.IsoQueueFallback = setting && fallback;
    Core.Hc.Layout.PoolRingCount = XHCI_MAX_POOL_RINGS;
    ReplayDma = 1;
    other = later = Dev;
    other.SlotId = 2;
    later.SlotId = 3;
    if (atCap) {
        for (i = 0; i < 15; i++) {
            bulk[i] = ledger_bulk(&Dev, i + 2);
            BUDGET_CHECK(bulk[i] != NULL, "bulk endpoint reserves a device pool entry");
        }
    }
    deep[0] = ledger_open(&Dev, 17, 3, 1023);
    deep[1] = ledger_open(&other, 2, 3, 1023);
    BUDGET_CHECK(deep[0] != NULL && deep[1] != NULL &&
                 (!delta || (HCD_ISO_DEEP(deep[0]) && HCD_ISO_DEEP(deep[1]))),
                 "both deep candidates open");
    count = atCap ? 11UL : 10UL;
    for (i = 0; i < count; i++) {
        narrow[i] = ledger_open(&other, i + 3, 15, 2);
        BUDGET_CHECK(narrow[i] != NULL, "common narrow producer opens");
    }
    BUDGET_CHECK(ISO_OUT() == (count + 2UL) * 71UL + delta,
                 "paired setup has the same headroom");
    if (atCap) {
        attempt = ledger_open(&Dev, 18, 15, 2);
        BUDGET_CHECK(attempt == NULL && Dev.PoolRings == 16 &&
                     ISO_OUT() == 923UL + delta,
                     "the deep ring holds the sixteenth entitlement");
    } else {
        RunBound = 33;
        attempt = ledger_open(&later, 2, 15, 9216);
        RunBound = 0;
        BUDGET_CHECK(attempt == NULL && ISO_OUT() == 852UL + delta,
                     "108 available credits cannot offer a mandatory page");
        if (attempt != NULL) {
            hcdCfgPipeFreeEx(&Core, &later, attempt, 1);
        }
        attempt = ledger_open(&later, 3, 15, 2);
        BUDGET_CHECK(attempt != NULL && ISO_OUT() == 923UL + delta,
                     "next narrow open preserves the paired bound");
    }
    if (attempt != NULL) {
        hcdCfgPipeFreeEx(&Core, atCap ? &Dev : &later, attempt, 1);
    }
    for (i = 0; i < count; i++) {
        if (narrow[i] != NULL) {
            hcdCfgPipeFreeEx(&Core, &other, narrow[i], 1);
        }
    }
    for (i = 0; i < 2; i++) {
        if (deep[i] != NULL) {
            hcdCfgPipeFreeEx(&Core, i == 0 ? &Dev : &other, deep[i], 1);
        }
    }
    if (atCap) {
        for (i = 0; i < 15; i++) {
            if (bulk[i] != NULL) {
                hcdCfgPipeFreeEx(&Core, &Dev, bulk[i], 1);
            }
        }
    }
    clamp_drop(live, 0);
    ledger_dma_done();
}

static void ledger_fence_and_hs(void)
{
    PHCD_PIPE first, next;
    ULONG live;

    Case = "fenced optional credit and the high-speed boundary";
    live = clamp_config(XHCI_PIPE_SPEED_HIGH, 2048, 0, 320);
    UseOther = 1;
    first = ledger_open(&Dev, 2, 1, 1024);
    next = ledger_open(&Dev, 3, 1, 1024);
    BUDGET_CHECK(first != NULL && first->IsoMaxPackets == 510 &&
                 PIPE_OUT(first) == 1046 && first->IsoOptional == 925 &&
                 next != NULL && next->IsoCount == 71 &&
                 next->IsoOptional == 99 && next->IsoMaxPackets == 72,
                 "second high-speed pipe gets the optional credits left");
    if (next != NULL) {
        hcdCfgPipeFreeEx(&Core, &Dev, next, 1);
    }
    if (first != NULL) {
        first->IsoPublished = 1;
        hcdCfgPipeFreeEx(&Core, &Dev, first, 1);
    }
    HcdCfgIsoReap(&Core, 0);
    BUDGET_CHECK(Core.IsoOptionalPending == 925 && Core.IsoOptionalOut == 925,
                 "unconfirmed drain leaves the fenced charge outstanding");
    next = ledger_open(&Dev, 3, 3, 1023);
    BUDGET_CHECK(next != NULL && next->IsoMaxPackets == 72 &&
                 Core.IsoOptionalOut == 1024,
                 "pending charge clamps a new deep pipe");
    if (next != NULL) {
        next->IsoPublished = 1;
        Dev.Pipes[3] = next;
    }
    HcdCfgIsoReap(&Core, 1);
    BUDGET_CHECK(next != NULL && next->IsoMaxPackets == 72 &&
                 !Core.IsoOptionalPending && Core.IsoOptionalOut == 99,
                 "clean drain returns only the retired pipe's credits");
    if (next != NULL) {
        Dev.Pipes[3] = NULL;
        hcdCfgPipeFreeEx(&Core, &Dev, next, 1);
        HcdCfgIsoReap(&Core, 1);
    }
    next = ledger_open(&Dev, 3, 3, 1023);
    BUDGET_CHECK(next != NULL && next->IsoMaxPackets == 328,
                 "the next open gets full depth after reap");
    if (next != NULL) {
        hcdCfgPipeFreeEx(&Core, &Dev, next, 1);
    }
    clamp_drop(live, 0);
    UseOther = 0;
}

#define LEDGER_PIPES 14
#define LEDGER_REPLAY_RANDOM_END 395
#define LEDGER_REPLAY_STEPS (LEDGER_REPLAY_RANDOM_END + LEDGER_PIPES + 1)
typedef struct _LEDGER_STEP {
    ULONG Accepted;
    ULONG Outstanding;
    ULONG Wide;
    ULONG Pending;
    ULONG Rings;
    ULONG Alternate;
} LEDGER_STEP;
static ULONG ReplayAtCap, ReplayWidePages, ReplayWideRefused, ReplayOver,
             ReplayDeep;

/* Work context. The setting-zero run records each step. The opt-in run must
 * make the same admissions and keep the same setting-zero ledger and pool
 * count, with its optional credits inside what the segment adds. */
static void ledger_replay(ULONG setting, ULONG entries, ULONG seed, ULONG bulks)
{
    static LEDGER_STEP zero[LEDGER_REPLAY_STEPS];
    static ULONG packets[LEDGER_REPLAY_STEPS][LEDGER_PIPES];
    static const ULONG payloads[] = { 0, 2, 1023, 4097, 9216, 1024 };
    PHCD_PIPE pipes[LEDGER_PIPES], bulk[15];
    HCD_USB_DEVICE direct;
    LEDGER_STEP now;
    ULONG live, i, operation, slot, payload, interval, configured, added, granted;
    LONG status;

    Case = "seeded setting-zero and setting-nine ledger replay";
    live = clamp_config(XHCI_PIPE_SPEED_SUPER, entries, 0, setting);
    Core.Hc.Layout.PoolRingCount = XHCI_MAX_POOL_RINGS;
    added = Core.Hc.EventRing.Trbs - 1024UL;
    ReplayDma = 1;
    direct = Dev;
    direct.SlotId = 2;
    memset(pipes, 0, sizeof(pipes));
    for (i = 0; i < bulks; i++) {
        bulk[i] = ledger_bulk(&direct, i + 17);
        BUDGET_CHECK(bulk[i] != NULL && ISO_OUT() == 0,
                     "each bulk open reserves a pool entry with zero isoch credits");
    }
    configured = 0;
    for (i = 0; i < LEDGER_REPLAY_STEPS; i++) {
        seed = seed * 1664525UL + 1013904223UL;
        /* Opens come three times as often as closes and drains. */
        operation = (seed >> 24) % 12;
        slot = (seed >> 16) % LEDGER_PIPES;
        payload = payloads[(seed >> 8) % 6];
        interval = payload == 1024 ? 0UL : (seed >> 13) % 4 == 0 ? 15UL : 3UL;
        if (i < 11) {
            /* Each prefix sequence opens, reaches the device cap, closes,
             * and drains. The second sequence starts with a mandatory page. */
            static const ULONG ops[] = { 4, 4, 1, 0, 6, 4, 1, 0, 4, 1, 0 };
            static const ULONG slots[] = { 0, 1, 0, 0, 2, 3, 2, 2, 4, 4, 4 };

            operation = ops[i];
            slot = slots[i];
            payload = 1023;
            interval = 3;
        }
        if (i >= LEDGER_REPLAY_RANDOM_END) {
            slot = i - LEDGER_REPLAY_RANDOM_END;
            operation = slot < LEDGER_PIPES ? 1UL : 0UL;
        }
        now.Accepted = 0;
        if (operation == 0) {
            HcdCfgIsoReap(&Core, 1);
        } else if (operation == 1) {
            if (pipes[slot] != NULL) {
                hcdCfgPipeFreeEx(&Core, &direct, pipes[slot], 1);
                pipes[slot] = NULL;
            }
        } else if (operation == 2 || operation == 3) {
            cfg_begin(1);
            cfg_iface(0, 0, 1, 1);
            clamp_config_ep(0x01, 4, 0);
            cfg_iface(0, 1, 1, 1);
            clamp_config_ep(0x02, 4, 1);
            cfg_end();
            sel_begin(operation == 2 ? Cfg : NULL);
            RunBound = slot < 4 ? 33UL : 0UL;
            if (operation == 2) {
                sel_entry(0, 0, 1, 0);
                status = hcdCfgSelectOnce(&Core, &Dev, &Sel);
                configured = status == XHCI_USBD_STATUS_SUCCESS;
            } else if (configured) {
                sel_entry(0, (UCHAR)(Dev.Alternate[0] == 0), 1, 0);
                status = hcdCfgSelectInterface(&Core, &Dev, &Sel);
            } else {
                status = HCD_USBD_NO_MEMORY;
            }
            RunBound = 0;
            now.Accepted = status == XHCI_USBD_STATUS_SUCCESS;
        } else if (pipes[slot] == NULL) {
            if (operation == 6) {
                RunBound = 33;
                payload = 9216;
            }
            if (setting && direct.PoolRings == XHCI_POOL_DEVICE_RINGS) {
                ReplayAtCap++;
            }
            pipes[slot] = ledger_open(&direct, slot + 2, interval, payload);
            RunBound = 0;
            now.Accepted = pipes[slot] != NULL;
            if (now.Accepted) {
                pipes[slot]->IsoPublished = 1;
            }
            if (setting && operation == 6) {
                if (!now.Accepted) {
                    ReplayWideRefused++;
                } else {
                    ReplayWidePages++;
                }
            }
            if (setting && now.Accepted && HCD_ISO_DEEP(pipes[slot])) {
                ReplayDeep++;
            }
        }
        now.Outstanding = Core.IsoCapOut;
        now.Wide = Core.IsoWideCapOut;
        now.Pending = Core.IsoCreditsPending;
        now.Rings = direct.PoolRings + Dev.PoolRings * 256UL;
        now.Alternate = 0;
        for (slot = 0; slot < LEDGER_PIPES; slot++) {
            granted = pipes[slot] != NULL ? pipes[slot]->IsoMaxPackets : 0UL;
            if (!setting) {
                packets[i][slot] = granted;
            } else {
                BUDGET_CHECK(granted >= packets[i][slot],
                             "no pipe reports fewer packets than setting zero");
            }
        }
        if (!setting) {
            BUDGET_CHECK(!Core.IsoOptionalOut, "setting zero has no optional credits");
            zero[i] = now;
        } else {
            BUDGET_CHECK(memcmp(&now, &zero[i], sizeof(now)) == 0,
                         "same admission, setting-zero ledger, fence and pool count");
            BUDGET_CHECK(ISO_OUT() <= zero[i].Outstanding + added,
                         "each step obeys S9 <= S0 + (U9 - U0)");
            BUDGET_CHECK(ISO_OUT() <= entries - 64UL || zero[i].Outstanding > 960,
                         "over the ring only where setting zero is over its own");
            if (zero[i].Outstanding > 960) {
                ReplayOver++;
            }
        }
        BUDGET_CHECK(Core.IsoOptionalPending <= Core.IsoOptionalOut &&
                     Core.IsoOptionalOut <= added,
                     "live and pending optional credits fit the added entries");
    }
    for (i = 0; i < bulks; i++) {
        if (bulk[i] != NULL) {
            hcdCfgPipeFreeEx(&Core, &direct, bulk[i], 1);
        }
    }
    clamp_drop(live, 0);
    BUDGET_CHECK(!Core.IsoCreditsPending && !Core.IsoWideCreditsPending &&
                 Core.IsoDeepRetiring == NULL && !direct.PoolRings,
                 "the final clean drain returns pending credits and storage");
    ledger_dma_done();
}

static void ledger_replays(void)
{
    static const ULONG bulks[] = { 15, 8, 2, 0 };
    ULONG n, seed;

    for (n = 0; n < 48; n++) {
        seed = 0x63UL + n * 0x71B11UL;
        ledger_replay(0, 1024, seed, bulks[n % 4]);
        ledger_replay(320, 2048, seed, bulks[n % 4]);
        ledger_replay(320, 4096, seed, bulks[n % 4]);
    }
    BUDGET_CHECK(ReplayAtCap && ReplayWidePages && ReplayWideRefused &&
                 ReplayOver && ReplayDeep,
                 "the seeds reach the pool cap, both page outcomes and overcommit");
}

#define ALT_PIPES 12
#define ALT_STEPS 240
static ULONG AltSeed;
static ULONG AltDeep, AltSwitched, AltRefused, AltRolledBack, AltOver, AltLentPage;

static ULONG alt_random(ULONG n)
{
    AltSeed = AltSeed * 1664525UL + 1013904223UL;
    return (AltSeed >> 12) % n;
}

static ULONG alt_rings(ULONG slot)
{
    ULONG i, n = 0;

    for (i = 0; i < POOL_RINGS; i++) {
        if ((PoolHeld & (1UL << i)) != 0 && PoolOwners[i] == slot) {
            n++;
        }
    }
    return n;
}

/* Work context. The first replay's single alternate of one long-interval
 * endpoint never asks for a page, so nothing depends on the counts a switch
 * lends. Here three alternates of one to three endpoints at 125 us to 1 ms do,
 * and commands fail, SET_INTERFACE stalls and private rings lose their
 * memory. Each step must match the setting-zero run. */
static void alternate_replay(ULONG setting, ULONG entries, ULONG old, ULONG seed)
{
    static LEDGER_STEP zero[ALT_STEPS];
    static ULONG packets[ALT_STEPS][ALT_PIPES], devPackets[ALT_STEPS][32];
    static const ULONG payloads[] = { 2, 1023, 4097, 9216, 1024, 1, 0 };
    HCD_USB_DEVICE direct;
    PHCD_PIPE pipes[ALT_PIPES], held;
    LEDGER_STEP now;
    ULONG live, i, k, e, n, operation, slot, payload, interval, fault, value;
    ULONG configured = 0, shape, usable, added, cap, optional;
    LONG status;

    Case = "seeded alternate switches at both settings";
    AltSeed = seed;
    usable = old ? 192UL : 960UL;
    live = clamp_config(XHCI_PIPE_SPEED_SUPER,
                        setting ? entries : old ? 256UL : 1024UL, 0, setting);
    added = setting ? entries - 64UL - usable : 0UL;
    Core.Hc.Layout.PoolRingCount = XHCI_MAX_POOL_RINGS;
    if (old) {
        Core.Hc.HcInfo.HciVersion = XHCI_HCIVERSION_0_96;
        if (!setting) {
            Core.IsoEventVa = NULL;
        }
    }
    ReplayDma = 1;
    SleepDrains = 1;
    direct = Dev;
    direct.SlotId = 2;
    memset(pipes, 0, sizeof(pipes));
    for (i = 0; i < ALT_STEPS; i++) {
        /* The same draws at both settings, whatever each run does. */
        operation = alt_random(16);
        slot = alt_random(ALT_PIPES);
        payload = payloads[alt_random(7)];
        interval = alt_random(5);
        fault = alt_random(8);
        value = alt_random(6);
        RunBound = alt_random(5) == 0 ? 33UL : 0UL;
        DeepDmaBase = Core.IsoOptionalOut;
        DeepDmaFail = setting && value == 0;
        now.Accepted = 0;
        if (operation < 6) {
            if (pipes[slot] == NULL) {
                pipes[slot] = ledger_open(&direct, slot + 2,
                                          interval == 4 ? 15UL : interval, payload);
                if (pipes[slot] != NULL) {
                    now.Accepted = 1;
                    pipes[slot]->IsoPublished = fault != 0;
                    AltDeep += HCD_ISO_DEEP(pipes[slot]);
                }
            }
        } else if (operation < 8) {
            if (pipes[slot] != NULL) {
                hcdCfgPipeFreeEx(&Core, &direct, pipes[slot], 1);
                pipes[slot] = NULL;
            }
        } else if (operation == 8) {
            HcdCfgIsoReap(&Core, 1);
        } else {
            if (fault == 1) {
                CommandCode = XHCI_CC_RESOURCE_ERROR;
            }
            if (operation < 11 || !configured) {
                cfg_begin(1);
                for (k = 0; k < 3; k++) {
                    shape = alt_random(4096);
                    n = 1 + shape % 3;
                    cfg_iface(0, (UCHAR)k, (UCHAR)n, 1);
                    for (e = 0; e < n; e++) {
                        clamp_config_ep((UCHAR)(e + 1),
                                        (UCHAR)(1 + ((shape >> (2 + 2 * e)) & 3)),
                                        ((shape >> (9 + e)) & 3) == 0);
                    }
                }
                cfg_end();
                sel_begin(Cfg);
                sel_entry(0, 0, 3, 0);
                status = hcdCfgSelectOnce(&Core, &Dev, &Sel);
                configured = status == XHCI_USBD_STATUS_SUCCESS;
            } else {
                if (fault == 2 || fault == 3) {
                    ControlFailAt = Reqs + 1;
                    ControlStalls = 1;
                }
                sel_begin(NULL);
                sel_entry(0, value % 3, 3, 0);
                status = hcdCfgSelectInterface(&Core, &Dev, &Sel);
                ControlFailAt = ControlStalls = 0;
                if (setting) {
                    if (status == XHCI_USBD_STATUS_SUCCESS) {
                        AltSwitched++;
                        for (k = 2; k < 32; k++) {
                            AltLentPage += Dev.Pipes[k] != NULL &&
                                           Dev.Pipes[k]->IsoCount > 71;
                        }
                    } else {
                        AltRefused++;
                    }
                    AltRolledBack += Sel.Outcome == XHCI_CFG_OUT_ROLLEDBACK;
                }
            }
            CommandCode = XHCI_CC_SUCCESS;
            now.Accepted = status == XHCI_USBD_STATUS_SUCCESS;
        }
        RunBound = DeepDmaFail = 0;
        /* Every configured endpoint is in use before the next step. */
        for (k = 2; k < 32; k++) {
            if (Dev.Pipes[k] != NULL) {
                Dev.Pipes[k]->IsoPublished = 1;
            }
        }
        now.Outstanding = Core.IsoCapOut;
        now.Wide = Core.IsoWideCapOut;
        now.Pending = Core.IsoCreditsPending;
        now.Rings = alt_rings(2) + alt_rings(Dev.SlotId) * 256UL;
        now.Alternate = Dev.Alternate[0];
        if (!setting) {
            zero[i] = now;
        } else {
            BUDGET_CHECK(memcmp(&now, &zero[i], sizeof(now)) == 0,
                         "same admission, setting-zero ledger, fence, pool and alternate");
            BUDGET_CHECK(ISO_OUT() <= zero[i].Outstanding + added,
                         "each switch obeys S9 <= S0 + (U9 - U0)");
            BUDGET_CHECK(ISO_OUT() <= entries - 64UL || zero[i].Outstanding > usable,
                         "over the ring only where setting zero is over its own");
            AltOver += zero[i].Outstanding > usable;
        }
        for (k = 0; k < ALT_PIPES; k++) {
            n = pipes[k] != NULL ? pipes[k]->IsoMaxPackets : 0UL;
            if (!setting) {
                packets[i][k] = n;
            } else {
                BUDGET_CHECK(n >= packets[i][k],
                             "no direct pipe reports fewer packets than setting zero");
            }
        }
        for (k = 2; k < 32; k++) {
            n = Dev.Pipes[k] != NULL ? Dev.Pipes[k]->IsoMaxPackets : 0UL;
            if (!setting) {
                devPackets[i][k] = n;
            } else {
                BUDGET_CHECK(n >= devPackets[i][k],
                             "no configured pipe reports fewer packets than setting zero");
            }
        }
        /* What the pipes hold and the fence owes is what the counters say. */
        cap = Core.IsoCreditsPending;
        optional = Core.IsoOptionalPending;
        for (k = 0; k < ALT_PIPES; k++) {
            if (pipes[k] != NULL) {
                cap += pipes[k]->IsoCount;
                optional += pipes[k]->IsoOptional;
            }
        }
        for (k = 2; k < 32; k++) {
            if (Dev.Pipes[k] != NULL) {
                cap += Dev.Pipes[k]->IsoCount;
                optional += Dev.Pipes[k]->IsoOptional;
            }
        }
        for (held = Dev.Retained; held != NULL; held = held->RetainNext) {
            cap += held->IsoCount;
            optional += held->IsoOptional;
        }
        BUDGET_CHECK(cap == Core.IsoCapOut && optional == Core.IsoOptionalOut &&
                     optional <= added, "both counters equal the charges they count");
    }
    for (k = 0; k < ALT_PIPES; k++) {
        if (pipes[k] != NULL) {
            hcdCfgPipeFreeEx(&Core, &direct, pipes[k], 1);
        }
    }
    SleepDrains = 0;
    clamp_drop(live, 0);
    ledger_dma_done();
}

static void alternate_replays(void)
{
    ULONG n, seed;

    DeepDmaFailed = 0;
    for (n = 0; n < 40; n++) {
        seed = 0x1234567UL + n * 0x9E3779B1UL;
        alternate_replay(0, 1024, 0, seed);
        alternate_replay(320, 4096, 0, seed);
        alternate_replay(320, 2048, 0, seed);
        alternate_replay(0, 256, 1, seed);
        alternate_replay(320, 4096, 1, seed);
        alternate_replay(320, 2048, 1, seed);
    }
    BUDGET_CHECK(AltDeep && AltSwitched && AltRefused && AltRolledBack &&
                 AltOver && AltLentPage && DeepDmaFailed,
                 "the seeds reach private rings, switches onto pages, refusals, "
                 "rollbacks, overcommit and lost ring memory");
}

static void ledger_fallback(ULONG entries, ULONG quirk, ULONG fallback, ULONG wide)
{
    static ULONG zero[8];
    ULONG live, actual[8];
    PHCD_PIPE pipe;

    Case = "fallback and setting-zero ledger snapshots";
    live = clamp_config(XHCI_PIPE_SPEED_SUPER, entries, 0, 0);
    Core.IsoQueueFallback = fallback;
    Core.IsoEventVa = NULL;
    if (quirk) {
        Core.Hc.Quirk.On[XHCI_QK_ISOCH_SUCCESS] = 1;
    }
    RunBound = wide ? 33UL : 0UL;
    pipe = ledger_open(&Dev, 2, 3, wide ? 9216UL : 1023UL);
    BUDGET_CHECK(pipe != NULL && ISO_OPT_CAP() == 0 &&
                 (!wide || (pipe->IsoPageVa != NULL && PIPE_OUT(pipe) == 519)),
                 "fallback has no optional credits");
    if (pipe != NULL) {
        actual[0] = pipe->IsoMaxPackets;
        actual[1] = pipe->IsoCount;
        actual[2] = pipe->Ring->Trbs;
        actual[3] = pipe->IsoOptional;
        pipe->IsoPublished = 1;
        hcdCfgPipeFreeEx(&Core, &Dev, pipe, 1);
        actual[4] = ISO_OUT();
        actual[5] = Core.IsoCreditsPending;
        actual[6] = Core.IsoOptionalOut;
        actual[7] = Core.IsoOptionalPending;
        if (fallback) {
            BUDGET_CHECK(memcmp(actual, zero, sizeof(actual)) == 0,
                         "fallback matches setting-zero grant and fence debit byte for byte");
        } else {
            memcpy(zero, actual, sizeof(actual));
        }
    }
    clamp_drop(live, 0);
}

/* The memory of record 0063, section 15.7, for a pipe of `packets` at
 * `interval`, with and without the ring-pad quirk, and what is tried when
 * the DMA allocator has no run longer than `limit` bytes. */
static void most_memory(ULONG interval, ULONG payload, ULONG pad, ULONG limit, ULONG events,
                        ULONG packets, ULONG trbs, ULONG dma, ULONG retries)
{
    PHCD_PIPE pipe;
    ULONG live, retried;

    Case = "the memory of a private ring, and the retry";
    live = clamp_config(XHCI_PIPE_SPEED_HIGH, events, 0, 320);
    Core.Hc.Quirk.On[XHCI_QK_RING_PAD] = pad;
    IsoRetryNotes = IsoRetryValue = 0;
    retried = (ULONG)Core.IsoDeepRetried;
    DmaRequests = 0;
    DmaLimit = limit;
    pipe = ledger_open(&Dev, 2, interval, payload);
    DmaLimit = 0;
    BUDGET_CHECK(pipe != NULL && pipe->IsoMaxPackets == packets &&
                 pipe->Ring->Trbs == trbs && DmaLive == dma &&
                 pipe->IsoPageBytes == dma && dma <= 65536UL,
                 "the grant, its ring and its whole pages");
    if (trbs > 128) {
        BUDGET_CHECK(DmaBoundary == 65536UL && MemBytes ==
                         XHCI_OFFSET_OF(HCD_ISO_ARENA, Slots) + packets * 24UL &&
                     HCD_ISO_ARENA_OF(pipe)->Free == packets,
                     "one block of 24-byte packet slots and no workspace");
        BUDGET_CHECK(pipe->XferCount == (packets > 512 ? 32UL : 24UL) &&
                     PIPE_OUT(pipe) == trbs + pipe->XferCount - 1UL &&
                     ISO_OUT() == PIPE_OUT(pipe),
                     "a refused ring gives its credits back");
    }
    BUDGET_CHECK(IsoRetryNotes == retries &&
                 (ULONG)Core.IsoDeepRetried == retried + retries &&
                 PoolTakes == (trbs > 128 ? 1UL : 2UL) + retries &&
                 Dev.PoolRings == 1,
                 "one retry at most, noted, with one pool entry held");
    if (retries) {
        BUDGET_CHECK(IsoRetryValue == (events != 4096 ? (555UL << 16) | 5UL :
                                       (1024UL << 16) |
                                       (payload == 1 ? 5UL : pad ? 10UL : 9UL)),
                     "the note has the packets and pages given up");
    }
    if (pipe != NULL) {
        hcdCfgPipeFreeEx(&Core, &Dev, pipe, 1);
    }
    Core.Hc.Quirk.On[XHCI_QK_RING_PAD] = 0;
    clamp_drop(live, 0);
}

/* One refused allocation for a pipe with 32 records on one side of the old
 * size alone: 520 one-byte packets in 522 TRBs, or 512 packets of two TRBs in
 * 1,027. The record count makes both try again. */
static void boundary_retry(ULONG payload, ULONG ms, ULONG used, ULONG note,
                           ULONG packets, ULONG trbs)
{
    PHCD_PIPE pipe;
    ULONG live;

    Case = "the retry of a pipe with 32 records at the old size's edge";
    live = clamp_config(XHCI_PIPE_SPEED_HIGH, 4096, used, ms);
    IsoRetryNotes = IsoRetryValue = 0;
    DeepDmaBase = 0;
    DeepDmaFailed = 0;
    DeepDmaFail = 1;
    pipe = ledger_open(&Dev, 2, 0, payload);
    DeepDmaFail = 0;
    BUDGET_CHECK(DeepDmaFailed == 1 && pipe != NULL &&
                 pipe->IsoMaxPackets == packets && pipe->Ring->Trbs == trbs &&
                 pipe->XferCount == 24 && ISO_OUT() == used + trbs + 23 &&
                 IsoRetryNotes == 1 && IsoRetryValue == note,
                 "one refusal leads to the pipe of the smaller target");
    if (pipe != NULL) {
        hcdCfgPipeFreeEx(&Core, &Dev, pipe, 1);
    }
    clamp_drop(live, used);
}

/* Setting zero is what it was before private rings of 1,024 packets (record
 * 0063, section 15.7). The value is the trace of the tree before that change:
 * the size and order of every allocation, the DMA limits, each pipe's grant,
 * ring, records and charges, and the sizes of the records themselves. Of
 * those, XHCI_CORE grew since, by one member (StreamsOpenAlone, record 0123)
 * and by 27 words (record 0125: four for a command's further wait, one in
 * each of 6 timers and 17 deadlines), the one value of the trace that
 * moved. */
#define ZERO_OPEN_TRACE 0x9ECC24ADUL
static void setting_zero_opens(void)
{
    static const ULONG payloads[] = { 1, 192, 1023, 1024, 3072, 4096, 4097, 9216 };
    PHCD_PIPE pipe[2];
    ULONG live, variant, interval, i, k;

    Case = "setting zero opens as before";
    OpenTrace = 2166136261UL;
    OPEN_TRACE(sizeof(XHCI_CORE));
    OPEN_TRACE(sizeof(HCD_PIPE));
    OPEN_TRACE(sizeof(HCD_XFER));
    OPEN_TRACE(XhciPipeRecordBytes(HCD_ISO_PIPE_XFERS));
    for (variant = 0; variant < 16; variant++) {
        for (interval = 0; interval < 5; interval++) {
            for (i = 0; i < sizeof(payloads) / sizeof(payloads[0]); i++) {
                live = clamp_config(XHCI_PIPE_SPEED_SUPER, variant & 1 ? 256 : 1024,
                                    variant & 4 ? 700 : 0, 0);
                if (variant & 1) {
                    Core.Hc.HcInfo.HciVersion = 0x96;
                }
                Core.Staging = (variant >> 1) & 1;
                Core.IsoWideRings = !(variant & 8);
                if (variant & 8) {
                    Core.IsoEventVa = NULL;
                }
                UseOther = 1;
                for (k = 0; k < 2; k++) {
                    pipe[k] = ledger_open(&Dev, k + 2, interval, payloads[i]);
                    OPEN_TRACE(pipe[k] != NULL);
                    if (pipe[k] != NULL) {
                        OPEN_TRACE(pipe[k]->IsoMaxPackets);
                        OPEN_TRACE(pipe[k]->XferCount);
                        OPEN_TRACE(pipe[k]->IsoBlockBytes);
                        OPEN_TRACE(pipe[k]->IsoCount);
                        OPEN_TRACE(pipe[k]->IsoOptional);
                        OPEN_TRACE(pipe[k]->IsoPageBytes);
                        OPEN_TRACE(pipe[k]->Ring->Trbs);
                        OPEN_TRACE(Core.IsoCapOut);
                    }
                }
                for (k = 0; k < 2; k++) {
                    if (pipe[k] != NULL) {
                        hcdCfgPipeFreeEx(&Core, &Dev, pipe[k], 1);
                    }
                }
                clamp_drop(live, variant & 4 ? 700 : 0);
                UseOther = 0;
            }
        }
    }
    BUDGET_CHECK(!Core.IsoDeepPipes, "no private ring at setting zero");
    if (OpenTrace != ZERO_OPEN_TRACE) {
        printf("setting-zero open trace 0x%08lX\n", OpenTrace);
    }
    BUDGET_CHECK(OpenTrace == ZERO_OPEN_TRACE, "the trace of the tree before");
}

int main(void)
{
    setting_zero_opens();
    boundary_retry(1, 64, 0, (520UL << 16) | 3UL, 512, 514);
    boundary_retry(2, 320, 2974, (512UL << 16) | 5UL, 510, 1023);
    most_memory(0, 3072, 0, 0, 4096, 1024, 2051, 36864, 0);
    most_memory(0, 3072, 1, 0, 4096, 1024, 2051, 40960, 0);
    most_memory(0, 3072, 0, 36864, 4096, 1024, 2051, 36864, 0);
    most_memory(0, 3072, 0, 32768, 4096, 510, 1023, 16384, 1);
    most_memory(0, 3072, 1, 36864, 4096, 510, 1023, 20480, 1);
    most_memory(0, 3072, 0, 12288, 4096, 112, 114, 4096, 1);
    most_memory(0, 3072, 0, 16384, 2048, 510, 1023, 16384, 1);
    /* One TRB a packet: only the packet limit keeps the retry at 512. */
    most_memory(0, 1, 0, 0, 4096, 1024, 1026, 20480, 0);
    most_memory(0, 1, 0, 16384, 4096, 512, 514, 12288, 1);
    most_memory(1, 3072, 0, 0, 4096, 510, 1023, 16384, 0);
    most_memory(1, 3072, 0, 12288, 4096, 112, 114, 4096, 0);
    most_memory(3, 3072, 0, 0, 4096, 328, 659, 12288, 0);
    most_memory(3, 3072, 1, 0, 4096, 328, 659, 16384, 0);
    paired_pool_pressure(0, 1024);
    paired_pool_pressure(320, 2048);
    paired_pool_pressure(320, 4096);
    headset_then_camera(2048);
    headset_then_camera(4096);
    optional_room(XHCI_PIPE_SPEED_FULL, 3, 5, 17, 62);
    optional_room(XHCI_PIPE_SPEED_HIGH, 1, 3, 197, 121);
    optional_room(XHCI_PIPE_SPEED_HIGH, 0, 1, 1111, 574);
    /* At 125 us, the credits left choose between the two sizes. */
    clamp_open(0, 2, 0, 320, 4096, 2974, 1024, 512, 1027, 1058);
    clamp_open(0, 2, 0, 320, 4096, 2977, 1024, 510, 1023, 1046);
    clamp_open(0, 1, 0, 320, 4096, 3487, 1024, 512, 514, 537);
    clamp_open(0, 1, 0, 320, 4096, 3500, 1024, 507, 509, 532);
    alternate_private_at_cap();
    unproven_close();
    paired_admission(0, 0, 1);
    paired_admission(320, 0, 1);
    paired_admission(0, 0, 0);
    paired_admission(320, 0, 0);
    paired_admission(0, 1, 0);
    paired_admission(320, 1, 0);
    ledger_fence_and_hs();
    ledger_replays();
    alternate_replays();
    ledger_fallback(1024, 0, 0, 0);
    ledger_fallback(1024, 0, 1, 0);
    ledger_fallback(256, 0, 0, 0);
    ledger_fallback(256, 0, 1, 0);
    ledger_fallback(1024, 1, 0, 0);
    ledger_fallback(1024, 1, 1, 0);
    ledger_fallback(256, 1, 0, 0);
    ledger_fallback(256, 1, 1, 0);
    ledger_fallback(1024, 0, 0, 1);
    ledger_fallback(1024, 0, 1, 1);
    alternate_at_pool_cap();
    configured_narrow_page();
    configured_legacy_page(0, 0);
    configured_legacy_page(0, 320);
    configured_legacy_page(1, 0);
    configured_legacy_page(1, 320);
    configured_deep(0, 0);
    configured_deep(1, 0);
    configured_deep(1, 1);
    concurrent_deep();
    legacy_page_failure(13, 0, 112);
    legacy_page_failure(40, 0, 112);
    legacy_page_failure(13, 1, 62);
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
    clamp_boundaries();
    clamp_descriptor(1023, 0, 0, 108, 219, 242);
    clamp_descriptor(4096, 3, 0, 555, 1113, 1144);
    clamp_descriptor(4097, 4, 0, 128, 512, 519);
    clamp_descriptor(9216, 2, 2, 126, 512, 519);
    clamp_pool_exhausted();
    clamp_alternate();
    clamp_siblings(0, 0, 0);
    clamp_siblings(1, 0, 0);
    clamp_siblings(0, 1, 0);
    clamp_siblings(1, 1, 0);
    clamp_siblings(0, 0, 1);
    clamp_later_device(0, 0);
    clamp_later_device(1, 0);
    clamp_later_device(1, 1);
    production_pool_opens(2048, 0, 0);
    production_pool_opens(2048, 320, 0);
    production_pool_opens(2048, 320, 1);
    production_pool_opens(1024, 0, 0);
    private_ring_dma_failure();
    deep_held_pool_entry();
    deep_free_after_stop();
    degraded_wide_order(0);
    degraded_wide_order(1);
    degraded_wide();
    open_deep(3, 0, 1023, 1024, 0, 0, 0, 0, 62);
    open_deep(3, 40, 1023, 2048, 0, 0, 0, 0, 62);
    open_deep(3, 60, 1023, 2048, 0, 0, 0, 0, 68);
    open_deep(3, 320, 1023, 2048, 0, 0, 0, 0, 328);
    open_deep(3, 0xFFFFFFFFUL, 1, 2048, 0, 0, 0, 0, 512);
    open_deep(3, 320, 1023, 2048, 0, 1, 0, 0, 62);
    open_deep(3, 320, 1023, 2048, 0, 2, 0, 0, 62);
    open_deep(3, 320, 1023, 2048, 0, 0, 1, 0, 62);
    open_deep(3, 320, 1023, 2048, 0, 2, 1, 0, 0);
    open_deep(3, 320, 1023, 256, 0, 0, 0, 0, 62);
    open_deep(3, 320, 1023, 1024, 1, 0, 0, 0, 62);
    open_deep(3, 320, 1023, 2048, 0, 0, 0, 1833, 62);
    open_deep(3, 320, 1023, 2048, 0, 0, 0, 1832, 63);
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
