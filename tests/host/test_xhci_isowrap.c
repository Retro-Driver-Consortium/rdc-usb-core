/* Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng. */
#include <string.h>

#undef main
#define main legacy_iso_main
#include "../xhci98/test_iso.c"
#undef main
#if defined(RDCU_TEST_WRAPPED)
#define main RdcuTestMain
#endif

static void padded_group(ULONG lead)
{
    ISO_FIXTURE fix;
    XHCI_XFER_EVENT_RESULT result;
    ULONG start;
    ULONG pad;
    ULONG status;
    ULONG i;

    iso_fixture_init(&fix, 8);
    pad = 6;
    start = lead ? pad : pad - 1;
    fix.ring.Enqueue = start;
    fix.ring.Dequeue = start;
    iso_init(&fix.iso[0]);
    if (!lead) {
        iso_add(&fix.iso[0], 0x10000, 1024, 700);
    }
    iso_add_split(&fix.iso[0], 0x20000, 4096, 4096, lead ? 700 : 701);
    iso_add(&fix.iso[0], 0x30000, 1024, lead ? 701 : 702);
    iso_request(&fix.req, &fix.iso[0], 1, 1024, 15);
    fix.req.WrapPadding = 1;

    status = XhciXferSubmitIso(&fix.queue, &fix.ring, &fix.req, 1,
                             &fix.transfers[0], NULL, fix.scratch,
                             XHCI_XFER_MAX_ISO_TRBS, &fix.layout);
    CHECK_EQ(status, XHCI_XFER_OK, "group submitted");
    if (status != XHCI_XFER_OK) {
        return;
    }
    CHECK_EQ(fix.transfers[0].FirstIndex, start, "physical head");
    CHECK_EQ(fix.transfers[0].LastIndex, 2, "physical tail");
    CHECK_EQ(fix.transfers[0].TrbCount, lead ? 4 : 5, "padding occupies space");
    CHECK_EQ(fix.mem[pad].Control,
             XHCI_TRB_TYPE(XHCI_TRB_TYPE_NOOP) | XHCI_TRB_CYCLE,
             "standalone pad with the old cycle");
    CHECK_EQ(fix.mem[7].Control & XHCI_TRB_CH, 0, "Link not chained");
    CHECK_EQ(fix.ring.Cycle, 0, "post-wrap producer cycle");
    CHECK_EQ(iso_event(&fix, pad, WANT_CC_TRB_ERROR, 0, &result),
             XHCI_XFER_OK, "error naming padding consumed");
    CHECK_EQ(result.NeedsRecovery, 1, "padding error requests recovery");
    CHECK_EQ(fix.transfers[0].IsoPacketsAnswered, 0, "padding has no packet");
    CHECK_EQ(iso_event(&fix, 0, WANT_CC_SHORT_PACKET, 128, &result),
             XHCI_XFER_OK, "short names first post-wrap packet");
    i = lead ? 0 : 1;
    CHECK_EQ(fix.iso[0].Block.Packet[i].LengthTransferred, 3968,
             "short attributed after skipping padding");
    if (!lead) {
        CHECK_EQ((ULONG)fix.iso[0].Block.Packet[0].Status,
                 WANT_USBD_NOT_ACCESSED, "skipped service before the wrap");
    }
    CHECK_EQ(iso_event(&fix, 2, WANT_CC_SUCCESS, 0, &result),
             XHCI_XFER_OK, "final tail consumed");
    CHECK_EQ(result.Action, XHCI_XFER_ACTION_COMPLETE, "retired once");
    CHECK_EQ(fix.ring.Dequeue, fix.ring.Enqueue, "physical slots reclaimed");
    CHECK_EQ(iso_event(&fix, 2, WANT_CC_SUCCESS, 0, &result),
             XHCI_XFER_OK, "duplicate consumed");
    CHECK_EQ(result.Action, XHCI_XFER_ACTION_NONE, "no double retirement");
}

static void cancel_and_retry(void)
{
    ISO_FIXTURE fix;
    XHCI_TRB snapshot[8];
    PXHCI_TRANSFER cancelled[1];
    XHCI_XFER_STOP_PLACE stop;
    ULONG status;
    XHCI_XFER_EVENT_RESULT result;
    ULONG i;

    iso_fixture_init(&fix, 8);
    fix.ring.Dequeue = fix.ring.Enqueue = 4;
    CHECK_EQ(iso_fixture_submit(&fix, 0, 2, 1024), XHCI_XFER_OK, "neighbour queued");
    iso_init(&fix.iso[1]);
    iso_add_split(&fix.iso[1], 0x20000, 4096, 4096, 700);
    iso_request(&fix.req, &fix.iso[1], 1, 1024, 15);
    fix.req.WrapPadding = 1;
    CHECK_EQ(XhciXferSubmitIso(&fix.queue, &fix.ring, &fix.req, 1,
                              &fix.transfers[1], NULL, fix.scratch,
                              XHCI_XFER_MAX_ISO_TRBS, &fix.layout),
             XHCI_XFER_OK, "second group wraps");
    CHECK_EQ(XhciXferStopPlace(&fix.queue, &fix.ring, RING_PA + 6 * 16 + 1,
                              0, &stop), XHCI_XFER_OK, "stop names padding");
    CHECK_EQ(stop.Verdict, XHCI_XFER_STOP_IN_TD, "physical stop is owned");
    CHECK(stop.Stopped == &fix.transfers[1], "stop belongs to second group");

    iso_init(&fix.iso[2]);
    iso_add_split(&fix.iso[2], 0x30000, 4096, 4096, 700);
    iso_request(&fix.req, &fix.iso[2], 1, 1024, 15);
    fix.req.WrapPadding = 1;
    memcpy(snapshot, fix.mem, sizeof(snapshot));
    status = XhciXferSubmitIso(&fix.queue, &fix.ring, &fix.req, 1,
                               &fix.transfers[2], NULL, fix.scratch,
                               XHCI_XFER_MAX_ISO_TRBS, &fix.layout);
    CHECK_EQ(status, XHCI_XFER_BUSY, "temporary room exhausted");
    CHECK_EQ(memcmp(snapshot, fix.mem, sizeof(snapshot)), 0, "busy preserves slots and Link");
    CHECK_EQ(fix.ring.Enqueue, 2, "busy keeps enqueue");
    CHECK_EQ(fix.ring.Cycle, 0, "busy keeps cycle");
    if (status != XHCI_XFER_BUSY) {
        return;                 /* never resubmit an owned record */
    }

    cancelled[0] = &fix.transfers[1];
    CHECK_EQ(XhciXferCancelPlace(&fix.queue, &fix.ring, cancelled, 1, 0),
             XHCI_XFER_NO_INDEX, "keep the surviving head");
    for (i = cancelled[0]->FirstIndex;; i = XhciRingNextIndex(&fix.ring, i)) {
        CHECK_EQ(XhciRingNoOpAt(&fix.ring, i), XHCI_RING_OK, "cancel's entire physical range");
        CHECK_EQ(fix.mem[i].Control, XHCI_TRB_TYPE(XHCI_TRB_TYPE_NOOP) |
                                    (i == 6 ? XHCI_TRB_CYCLE : 0),
                 "cancellation retains the cycle of each slot");
        if (i == cancelled[0]->LastIndex) {
            break;
        }
    }
    XhciXferQueueRemove(&fix.queue, cancelled[0]);
    CHECK_EQ(XhciXferCancelPlace(&fix.queue, &fix.ring, NULL, 0, 1),
             4, "recovery restarts at surviving physical head");
    CHECK_EQ(XhciRingDequeueCycle(&fix.ring), 1, "restart DCS before wrap");
    CHECK_EQ(iso_event(&fix, 5, WANT_CC_SUCCESS, 0, &result), XHCI_XFER_OK,
             "surviving group tail");
    CHECK_EQ(result.Action, XHCI_XFER_ACTION_COMPLETE, "survivor completes");
    CHECK_EQ(XhciXferCancelPlace(&fix.queue, &fix.ring, NULL, 0, 1),
             2, "empty queue restart uses producer position");
    CHECK_EQ(XhciRingSetDequeue(&fix.ring, XhciRingTrbPA(&fix.ring, 2)),
             XHCI_RING_OK, "stop fence discards cancelled slots");
    CHECK_EQ(XhciRingDequeueCycle(&fix.ring), 0, "empty restart uses producer cycle");

    CHECK_EQ(XhciXferSubmitIso(&fix.queue, &fix.ring, &fix.req, 1,
                              &fix.transfers[2], NULL, fix.scratch,
                              XHCI_XFER_MAX_ISO_TRBS, &fix.layout),
             XHCI_XFER_OK, "retry publishes intact request");
    CHECK_EQ(iso_event(&fix, 2, WANT_CC_SHORT_PACKET, 128, &result),
             XHCI_XFER_OK, "final TD short precedes tail");
    CHECK_EQ(result.Action, XHCI_XFER_ACTION_NONE, "short awaits tail");
    CHECK_EQ(XhciXferDrainSettledPassed(&fix.queue, &fix.ring, &result),
             XHCI_XFER_OK, "dry event supplies passed proof");
    CHECK_EQ(result.Action, XHCI_XFER_ACTION_COMPLETE, "dry settlement retires");
    CHECK_EQ(fix.ring.Dequeue, fix.ring.Enqueue, "dry settlement reclaims");
}

static void padding_pressure(void)
{
    ISO_FIXTURE fix;
    XHCI_TRB before[8];

    iso_fixture_init(&fix, 8);
    fix.ring.Dequeue = 2;
    fix.ring.Enqueue = 6;
    iso_init(&fix.iso[0]);
    iso_add_split(&fix.iso[0], 0x20000, 4096, 4096, 700);
    iso_request(&fix.req, &fix.iso[0], 1, 1024, 15);
    fix.req.WrapPadding = 1;
    memcpy(before, fix.mem, sizeof(before));
    CHECK_EQ(XhciRingFree(&fix.ring), 2, "room for both data slots alone");
    CHECK_EQ(XhciXferSubmitIso(&fix.queue, &fix.ring, &fix.req, 1,
                             &fix.transfers[0], NULL, fix.scratch,
                             XHCI_XFER_MAX_ISO_TRBS, &fix.layout),
             XHCI_XFER_BUSY, "padding is the only slot in excess of room");
    CHECK_EQ(memcmp(before, fix.mem, sizeof(before)), 0, "busy left slots and Link intact");
    CHECK_EQ(fix.ring.Enqueue, 6, "producer index untouched");
    CHECK_EQ(fix.ring.Cycle, 1, "producer cycle untouched");
}

static void restart_at_padding(void)
{
    ISO_FIXTURE fix;
    PXHCI_TRANSFER cancelled[1];
    ULONG head;

    iso_fixture_init(&fix, 8);
    fix.ring.Dequeue = fix.ring.Enqueue = 5;
    CHECK_EQ(iso_fixture_submit(&fix, 0, 1, 1024), XHCI_XFER_OK, "old head");
    iso_init(&fix.iso[1]);
    iso_add_split(&fix.iso[1], 0x20000, 4096, 4096, 700);
    iso_request(&fix.req, &fix.iso[1], 1, 1024, 15);
    fix.req.WrapPadding = 1;
    CHECK_EQ(XhciXferSubmitIso(&fix.queue, &fix.ring, &fix.req, 1,
                              &fix.transfers[1], NULL, fix.scratch,
                              XHCI_XFER_MAX_ISO_TRBS, &fix.layout),
             XHCI_XFER_OK, "survivor starts with padding");
    CHECK_EQ(XhciXferQueueStopped(&fix.queue, &fix.ring, RING_PA + 6 * 16,
                                 event_dw2(XHCI_CC_STOPPED, 512)),
             0, "stop in padding yields zero packet bytes");
    cancelled[0] = &fix.transfers[0];
    head = XhciXferCancelPlace(&fix.queue, &fix.ring, cancelled, 1, 0);
    CHECK_EQ(head, 6, "restart points to leading padding");
    CHECK_EQ(XhciRingSetDequeue(&fix.ring, XhciRingTrbPA(&fix.ring, head)),
             XHCI_RING_OK, "padding is a standalone TD");
    CHECK_EQ(XhciRingDequeueCycle(&fix.ring), 1, "restart uses leading padding's cycle");
    CHECK_EQ(fix.mem[6].Control & XHCI_TRB_CYCLE, 1, "leading padding has its published cycle");
    CHECK_EQ(fix.mem[0].Control & XHCI_TRB_CYCLE, 0, "packet has the next cycle");
}

static XHCI_TRB LargeRing[512];
static XHCI_ISO_RUN Overflow[29 * 15];

static void full_packets(ULONG capacity, ULONG count, ULONG staged)
{
    PAGE_FIXTURE *fix;
    USBPORT_ISO_PACKET *packet;
    XHCI_ISO_RUN *run;
    ULONG i;
    ULONG j;
    ULONG address;
    ULONG runs;

    fix = &page_fix;
    runs = staged ? 2 : 17;
    CHECK_EQ(XhciRingInit(&fix->ring, LargeRing, RING_PA, capacity + 2,
                          XHCI_RING_KIND_ISOCH), XHCI_RING_OK, "large test ring");
    XhciXferQueueInit(&fix->queue);
    fix->ring.Enqueue = fix->ring.Dequeue = capacity + 2 - runs;
    page_fill(&fix->iso[0], 0x10000, count + 1, 65536, 0);
    for (i = 0; i <= count; i++) {
        address = 0x100000 + i * 0x40000;
        packet = &fix->iso[0].Block.Packet[i];
        packet->FragmentCount = (UCHAR)runs;
        packet->Fragment0Length = 1;
        packet->Fragment0AddressLo = address + (staged ? 65535 : 4095);
        packet->Fragment1Length = staged ? 65535 : 4096;
        packet->Fragment1AddressLo = address + (staged ? 65536 : 8192);
        if (!staged) {
            packet->Reserved0 = (USHORT)(i * 15);
            if (i < 29) {
                for (j = 0; j < 15; j++) {
                    run = &Overflow[i * 15 + j];
                    run->AddressLo = address + 0x4000 + j * 8192;
                    run->AddressHi = 0;
                    run->Length = j == 14 ? 4095 : 4096;
                }
            }
        }
    }
    page_request(fix, 0, count, 1, 0);
    fix->req.MaxBurstSize = 15;
    fix->req.MaxEsitPayload = 65536;
    fix->req.MaxRuns = runs;
    fix->req.OverflowRuns = Overflow;
    fix->req.OverflowRunCount = 29 * 15;
    fix->req.WrapPadding = 1;
    CHECK_EQ(XhciXferSubmitIso(&fix->queue, &fix->ring, &fix->req, 1,
                              &fix->transfers[0], NULL, fix->scratch,
                              XHCI_XFER_MAX_ISO_PAGE_TRBS, &fix->layout),
             XHCI_XFER_ISO_TOO_LARGE, "one packet above the limit");
    fix->iso[0].Block.NumberOfPackets = count;
    CHECK_EQ(XhciXferSubmitIso(&fix->queue, &fix->ring, &fix->req, 1,
                              &fix->transfers[0], NULL, fix->scratch,
                              XHCI_XFER_MAX_ISO_PAGE_TRBS, &fix->layout),
             XHCI_XFER_OK, "guaranteed count at worst wrap");
    CHECK_EQ(fix->layout.TrbCount, runs * count, "all split runs");
    CHECK_EQ(fix->transfers[0].TrbCount, runs * count + runs - 1,
             "maximal wrap padding charged");
}

/* Exercise the ring with normalized TD lengths beyond the legacy four-burst
 * builder limit. The companion fill suite checks the actual 129/9 runs. */
static void large_td(ULONG runs, ULONG capacity, ULONG beforeLink, ULONG fits)
{
    static XHCI_TRB td[129];
    XHCI_TD_GROUP_PLACEMENT place;
    XHCI_RING ring;
    ULONG i;
    ULONG answer;

    CHECK_EQ(XhciRingInit(&ring, LargeRing, RING_PA, capacity + 2,
                          XHCI_RING_KIND_ISOCH), XHCI_RING_OK, "large TD ring");
    ring.Enqueue = ring.Dequeue = capacity + 1 - beforeLink;
    for (i = 0; i < runs; i++) {
        td[i].Control = XHCI_TRB_TYPE(i == 0 ? XHCI_TRB_TYPE_ISOCH
                                            : XHCI_TRB_TYPE_NORMAL);
        td[i].Control |= i + 1 == runs ? XHCI_TRB_IOC : XHCI_TRB_CH;
    }
    answer = XhciRingEnqueueIsoGroup(&ring, td, runs, &runs, 1, &place);
    CHECK_EQ(answer, fits ? XHCI_RING_OK : XHCI_RING_FULL,
             "maximum TD fits only with its physical padding");
    if (answer == XHCI_RING_OK) {
        CHECK_EQ(place.PadCount, beforeLink, "whole suffix before Link is padding");
        CHECK_EQ(place.TrbCount, runs + beforeLink, "occupied slots match plan");
        CHECK_EQ(place.LastIndex, runs - 1, "whole packet lands after Link");
    }
}

/* ------------------------------------------------------------------ */
/* Private rings: the direct writer (record 0063, section 15.7)        */
/* ------------------------------------------------------------------ */

#define MOST_PACKETS    XHCI_XFER_MAX_ISO_QUEUE_PACKETS
#define MOST_TRBS       (2UL * MOST_PACKETS + 3UL)
#define DIRECT_PA       0x00400000UL

typedef struct _DIRECT_SIDE {
    XHCI_RING Ring;
    XHCI_TRANSFER_QUEUE Queue;
    XHCI_TRANSFER Transfer[24];
    XHCI_ISO_LAYOUT Layout;
} DIRECT_SIDE;

static XHCI_TRB DirectMem[2][MOST_TRBS];
static XHCI_TRB DirectScratch[2UL * MOST_PACKETS];
static ULONG DirectLengths[MOST_PACKETS];
static DIRECT_SIDE DirectSide[2];
static XHCI_ISO_SLOT DirectSlots[24][MOST_PACKETS + 1];
static XHCI_ISO_INDEXED DirectIso[24];

static void direct_iso(ULONG which, ULONG packets, ULONG first, ULONG length,
                       ULONG split, ULONG perFrame)
{
    PXHCI_ISO_INDEXED iso = &DirectIso[which];
    XHCI_ISO_SLOT *slot;
    ULONG two, i;

    memset(iso, 0, sizeof(*iso));
    iso->Block.Signature = XHCI_ISO_INDEXED_SIGNATURE;
    iso->Block.NumberOfPackets = packets;
    iso->Slots = DirectSlots[which];
    iso->Tail = (USHORT)(packets - 1);
    for (i = 0; i < packets; i++) {
        slot = &DirectSlots[which][i];
        memset(slot, 0xEE, sizeof(*slot));
        /* 0 no packet splits, 1 every one, 2 every third and one is empty. */
        two = split == 1 || (split == 2 && i % 3 == 1);
        slot->FrameNumber = first + i / perFrame;
        slot->Length = (USHORT)(split == 2 && i % 7 == 3 && !two ? 0 : length);
        slot->FirstPA = 0x01000000UL + i * 0x2000UL + (two ? 0xFFFUL : 0UL);
        slot->SecondPA = two ? 0x02000000UL + i * 0x3000UL : 0UL;
        slot->FirstLength = (USHORT)(two ? 1 : slot->Length);
        slot->Next = (USHORT)(i + 1 == packets ? XHCI_ISO_SLOT_END : i + 1);
    }
}

static void direct_request(XHCI_ISO_REQUEST *req, ULONG which, ULONG in,
                           ULONG length, ULONG direct, ULONG pad)
{
    memset(req, 0, sizeof(*req));
    req->Iso = &DirectIso[which].Block;
    req->DirectionIn = in;
    req->MaxPacketSize = 1024;
    req->MaxBurstSize = 3;
    req->MaxEsitPayload = length > 4096 ? length : 4096;
    req->PacketsPerFrame = 8;
    req->TdSizeForm = XHCI_TD_SIZE_FORM_PACKETS;
    req->MaxPackets = MOST_PACKETS;
    req->TdLengths = direct ? NULL : DirectLengths;
    req->BeiInterval = 8;
    req->WrapPadding = pad;
    req->Direct = direct;
}

/* A ring whose producer stands at `at` in a lap of `cycle`, nothing
 * outstanding: what it wrote this lap lies before it, last lap's after it,
 * and none of it is owned. */
static void direct_ring(ULONG side, ULONG trbs, ULONG at, ULONG cycle)
{
    PXHCI_RING ring = &DirectSide[side].Ring;
    ULONG i;

    memset(&DirectSide[side], 0, sizeof(DirectSide[side]));
    CHECK_EQ(XhciRingInit(ring, DirectMem[side], DIRECT_PA, trbs,
                          XHCI_RING_KIND_ISOCH), XHCI_RING_OK, "direct ring");
    for (i = 0; i + 1 < trbs; i++) {
        DirectMem[side][i].Param0 = 0xDEAD0000UL + i;
        DirectMem[side][i].Param1 = 0;
        DirectMem[side][i].Status = 0x5A5A;
        DirectMem[side][i].Control = XHCI_TRB_TYPE(XHCI_TRB_TYPE_NORMAL) |
                                     XHCI_TRB_CH |
                                     ((i < at) == (cycle != 0) ? 1UL : 0UL);
    }
    DirectMem[side][trbs - 1].Control =
        (DirectMem[side][trbs - 1].Control & ~XHCI_TRB_CYCLE) | (cycle ^ 1);
    ring->Enqueue = ring->Dequeue = at;
    ring->Cycle = cycle;
    XhciXferQueueInit(&DirectSide[side].Queue);
}

/* The TRBs a controller starting at `at` with `cycle` would run. */
static ULONG direct_walk(ULONG side, ULONG at, ULONG cycle)
{
    const XHCI_RING *ring = &DirectSide[side].Ring;
    ULONG n;

    for (n = 0; n <= ring->Trbs; n++) {
        if ((DirectMem[side][at].Control & XHCI_TRB_CYCLE) != cycle) {
            break;
        }
        at++;
        if (at == ring->Trbs - 1) {
            if ((DirectMem[side][at].Control & XHCI_TRB_CYCLE) != cycle) {
                return n + 1;
            }
            at = 0;
            cycle ^= 1;
        }
    }
    return n;
}

/* The same request on both sides, one through the copying path. */
static ULONG direct_both(ULONG which, ULONG in, ULONG length, ULONG pad,
                         ULONG frames, ULONG now)
{
    XHCI_ISO_REQUEST req;
    PXHCI_TRANSFER t[2];
    ULONG answer[2], side, same;

    for (side = 0; side < 2; side++) {
        direct_request(&req, which, in, length, side, pad);
        req.Frames.Allowed = frames != 0;
        req.Frames.FirstOnly = frames == 2;
        req.Frames.CurrentFrame = now;
        req.Frames.IstFrames = 1;
        t[side] = &DirectSide[side].Transfer[which];
        answer[side] = side
            ? XhciXferSubmitIsoDirect(&DirectSide[1].Queue, &DirectSide[1].Ring,
                                      &req, in, t[1], &req, &DirectSide[1].Layout)
            : XhciXferSubmitIso(&DirectSide[0].Queue, &DirectSide[0].Ring,
                                &req, in, t[0], &req, DirectScratch,
                                2UL * MOST_PACKETS, &DirectSide[0].Layout);
    }
    same = answer[0] == answer[1] &&
           memcmp(DirectMem[0], DirectMem[1],
                  DirectSide[0].Ring.Trbs * sizeof(XHCI_TRB)) == 0 &&
           DirectSide[0].Ring.Enqueue == DirectSide[1].Ring.Enqueue &&
           DirectSide[0].Ring.Cycle == DirectSide[1].Ring.Cycle &&
           DirectSide[0].Queue.Count == DirectSide[1].Queue.Count &&
           DirectSide[0].Queue.IsoPackets == DirectSide[1].Queue.IsoPackets;
    if (same && answer[0] == XHCI_XFER_OK) {
        same = t[0]->FirstIndex == t[1]->FirstIndex &&
               t[0]->LastIndex == t[1]->LastIndex &&
               t[0]->TrbCount == t[1]->TrbCount &&
               t[0]->IsoWideGroup == t[1]->IsoWideGroup &&
               t[0]->IsoPadIndex == t[1]->IsoPadIndex &&
               t[0]->IsoPadCount == t[1]->IsoPadCount &&
               t[0]->DataFirstIndex == t[1]->DataFirstIndex &&
               t[0]->DataTrbCount == t[1]->DataTrbCount &&
               t[0]->RequestedLength == t[1]->RequestedLength &&
               t[0]->IsoPacketCount == t[1]->IsoPacketCount &&
               t[0]->Token == t[1]->Token &&
               DirectSide[0].Layout.TrbCount == DirectSide[1].Layout.TrbCount &&
               DirectSide[0].Layout.TdCount == DirectSide[1].Layout.TdCount &&
               DirectSide[0].Layout.FrameIdsUsed ==
                   DirectSide[1].Layout.FrameIdsUsed &&
               DirectSide[0].Layout.CadenceMismatch ==
                   DirectSide[1].Layout.CadenceMismatch;
    }
    if (answer[1] == XHCI_XFER_OK) {
        CHECK_EQ(DirectMem[1][t[1]->LastIndex].Control & XHCI_TRB_BEI, 0,
                 "the request's last packet interrupts");
    }
    CHECK(same, "the direct writer leaves the copying path's ring and record");
    return answer[1];
}

/* Every enqueue position and cycle of a small ring, with groups that end
 * before the Link, on it, over it and beyond the ring. */
static void direct_matches(void)
{
    ULONG at, cycle, packets, split, pad, frames, count;

    for (at = 0; at < 14; at++) {
        for (cycle = 0; cycle < 2; cycle++) {
            for (packets = 1; packets < 16; packets++) {
                for (split = 0; split < 3; split++) {
                    pad = split != 0;
                    frames = (at + packets) % 3;
                    direct_ring(0, 15, at, cycle);
                    direct_ring(1, 15, at, cycle);
                    direct_iso(0, packets, 2046, 1024, split, 8);
                    if (direct_both(0, packets & 1, 1024, pad, frames, 2040) ==
                        XHCI_XFER_OK) {
                        count = DirectSide[1].Transfer[0].TrbCount;
                        CHECK_EQ(direct_walk(1, at, cycle), count,
                                 "a controller runs the group and stops");
                    }
                }
            }
        }
    }
}

/* Full-speed sound: 328 packets in 659 TRBs, requests of sixteen packets of
 * varying length kept queued over several laps, the oldest completed and
 * its record used again. */
static void direct_sound(ULONG in, ULONG split)
{
    XHCI_XFER_EVENT_RESULT result;
    PXHCI_TRANSFER t;
    ULONG step, side, which, i, frame, done, index;

    direct_ring(0, 659, 657, 1);
    direct_ring(1, 659, 657, 1);
    frame = 5000;
    done = 0;
    for (step = 0; step < 160; step++) {
        which = step % 20;
        if (step >= 20) {
            for (side = 0; side < 2; side++) {
                t = DirectSide[side].Queue.Head;
                index = t->DataFirstIndex;
                for (i = 0; i < 16; i++) {
                    if (split) {
                        if (index == t->IsoPadIndex && t->IsoPadCount) {
                            index = 0;
                        }
                        index = XhciRingNextIndex(&DirectSide[side].Ring, index);
                    }
                    (void)XhciXferIsoEvent(&DirectSide[side].Queue,
                        &DirectSide[side].Ring, ISO_FIX_SLOT, ISO_FIX_DCI,
                        XhciRingTrbPA(&DirectSide[side].Ring, index),
                        event_dw2(WANT_CC_SUCCESS, 0),
                        event_dw3(ISO_FIX_SLOT, ISO_FIX_DCI), &result);
                    index = XhciRingNextIndex(&DirectSide[side].Ring, index);
                }
                done += result.Action == XHCI_XFER_ACTION_COMPLETE;
            }
        }
        direct_iso(which, 16, frame, 180 + step % 13, split, 1);
        frame += 16;
        CHECK_EQ(direct_both(which, in, 192, 1, 0, 0), XHCI_XFER_OK,
                 "a sound queue of 320 packets never waits for room");
        CHECK_EQ(DirectSide[1].Queue.Count, step < 20 ? step + 1 : 20,
                 "twenty requests queued");
    }
    CHECK_EQ(done, 280, "every request completes once on both rings");
}

/* A group given up part way leaves no TRB a later group could lead to. */
static void direct_abandoned(void)
{
    XHCI_RING_WRITER writer;
    XHCI_TRB trb, before;
    ULONG at, cycle, count, i;

    memset(&trb, 0, sizeof(trb));
    trb.Control = XHCI_TRB_TYPE(XHCI_TRB_TYPE_ISOCH) | XHCI_TRB_IOC;
    for (at = 0; at < 14; at++) {
        for (cycle = 0; cycle < 2; cycle++) {
            for (count = 0; count < 14; count++) {
                direct_ring(1, 15, at, cycle);
                before = DirectMem[1][14];
                XhciRingWriteBegin(&DirectSide[1].Ring, &writer);
                for (i = 0; i < count; i++) {
                    XhciRingWritePut(&writer, &trb);
                }
                XhciRingWriteAbort(&writer);
                CHECK(DirectSide[1].Ring.Enqueue == at &&
                      DirectSide[1].Ring.Cycle == cycle &&
                      DirectMem[1][14].Control == before.Control &&
                      DirectMem[1][14].Param0 == before.Param0,
                      "the producer and the Link are where they were");
                CHECK_EQ(direct_walk(1, at, cycle), 0, "nothing is published");
                direct_iso(0, 2, 700, 1024, 0, 8);
                direct_ring(0, 15, at, cycle);
                CHECK_EQ(XhciRingEnqueueTd(&DirectSide[1].Ring, &trb, 1, NULL),
                         XHCI_RING_OK, "a shorter group follows");
                CHECK_EQ(direct_walk(1, at, cycle), 1,
                         "the controller stops at the shorter group's end");
            }
        }
    }
}

/* Requests of one, two and three packets on side 1 after a refusal, each with
 * its own record and slots, all queued at once from `at`. */
static void direct_shorter(ULONG at, ULONG cycle)
{
    XHCI_ISO_REQUEST req;
    DIRECT_SIDE *s = &DirectSide[1];
    ULONG i;

    for (i = 1; i < 4; i++) {
        direct_iso(i, i, 700, 1024, 0, 8);
        direct_request(&req, i, 1, 1024, 1, 1);
        CHECK_EQ(XhciXferSubmitIsoDirect(&s->Queue, &s->Ring, &req, 1,
                                         &s->Transfer[i], NULL, &s->Layout),
                 XHCI_XFER_OK, "a shorter request on the same ring");
        CHECK_EQ(direct_walk(1, at, cycle), i * (i + 1) / 2,
                 "the controller stops at the shorter requests' end");
    }
    CHECK(s->Queue.Count == 3 && s->Queue.Head == &s->Transfer[1] &&
          s->Transfer[1].Next == &s->Transfer[2] &&
          s->Transfer[2].Next == &s->Transfer[3] &&
          s->Transfer[3].Next == NULL && s->Queue.Tail == &s->Transfer[3],
          "only the shorter requests are queued, in order");
}

/* The same refusal with TRBs on both sides of the Link, then a shorter
 * request on the same ring. Packets take slots 14 up, apart from packet 4 in
 * slot 0, whose length lies where packet 2's TRB is written. */
static void direct_refused_over_link(ULONG cycle)
{
    XHCI_ISO_REQUEST req;
    DIRECT_SIDE *s = &DirectSide[1];
    PXHCI_ISO_SLOT slots;
    XHCI_TRB link;
    ULONG i, at;

    direct_ring(1, 64, 62, cycle);
    link = DirectMem[1][63];
    direct_iso(0, 8, 700, 1024, 0, 8);
    slots = (PXHCI_ISO_SLOT)(PVOID)DirectMem[1];
    for (i = 0; i < 8; i++) {
        at = i == 4 ? 0 : 14 + i;
        slots[at] = DirectSlots[0][i];
        slots[at].Next = (USHORT)(i == 7 ? XHCI_ISO_SLOT_END :
                                  i == 3 ? 0 : 15 + i);
    }
    slots[16].FirstPA = 0x01001800UL;
    DirectIso[0].Slots = slots;
    DirectIso[0].Head = DirectIso[0].CursorSlot = 14;
    direct_request(&req, 0, 1, 1024, 1, 1);
    CHECK_EQ(XhciXferSubmitIsoDirect(&s->Queue, &s->Ring, &req, 1,
                                     &s->Transfer[0], NULL, &s->Layout),
             XHCI_XFER_ISO_MALFORMED, "refused after the Link was crossed");
    CHECK(DirectMem[1][1].Param0 == 0x01001800UL && s->Ring.Enqueue == 62 &&
          s->Ring.Cycle == cycle && DirectMem[1][63].Control == link.Control &&
          DirectMem[1][63].Param0 == link.Param0 && s->Queue.Count == 0,
          "the Link and the producer are where they were");
    direct_shorter(62, cycle);
}

/* The error path of the second pass, reached by laying the slots over ring
 * positions the first TRBs land on: writing TRB 1 makes packet 4's length
 * the page address of packet 1. */
static void direct_refused(ULONG cycle)
{
    XHCI_ISO_REQUEST req;
    DIRECT_SIDE *s = &DirectSide[1];

    direct_ring(1, 64, 6, cycle);
    direct_iso(0, 8, 700, 1024, 0, 8);
    DirectSlots[0][1].FirstPA = 0x01001800UL;
    memcpy(DirectMem[1], DirectSlots[0], 8 * sizeof(XHCI_ISO_SLOT));
    DirectIso[0].Slots = (PXHCI_ISO_SLOT)(PVOID)DirectMem[1];
    direct_request(&req, 0, 1, 1024, 1, 1);
    CHECK_EQ(XhciXferSubmitIsoDirect(&s->Queue, &s->Ring, &req, 1,
                                     &s->Transfer[0], NULL, &s->Layout),
             XHCI_XFER_ISO_MALFORMED, "a slot changed under the build refuses it");
    CHECK(s->Ring.Enqueue == 6 && s->Ring.Cycle == cycle &&
          s->Queue.Count == 0 && s->Queue.Head == NULL &&
          s->Layout.TdCount == 0 && s->Layout.TrbCount == 0,
          "the refusal leaves the ring and the queue");
    CHECK(DirectMem[1][7].Param0 == 0x01001800UL &&
          (DirectMem[1][7].Control & XHCI_TRB_CYCLE) != cycle &&
          (DirectMem[1][8].Control & XHCI_TRB_CYCLE) != cycle &&
          (DirectMem[1][9].Control & XHCI_TRB_CYCLE) != cycle,
          "the TRBs already written are not owned by the controller");
    direct_shorter(6, cycle);
}

/* 1,024 packets that all need two TRBs, at every enqueue position. */
static void direct_most(void)
{
    XHCI_ISO_REQUEST req;
    XHCI_XFER_EVENT_RESULT result;
    DIRECT_SIDE *s = &DirectSide[1];
    PXHCI_TRANSFER cancelled[1];
    ULONG at, bad, i, index, packets, now;

    direct_iso(0, MOST_PACKETS, 5000, 3072, 1, 8);
    direct_request(&req, 0, 1, 3072, 1, 1);
    bad = 0;
    for (at = 0; at < MOST_TRBS - 1; at++) {
        direct_ring(1, MOST_TRBS, at, at & 1);
        if (XhciXferSubmitIsoDirect(&s->Queue, &s->Ring, &req, 1,
                                    &s->Transfer[0], NULL, &s->Layout) !=
                XHCI_XFER_OK ||
            s->Transfer[0].DataTrbCount != 2UL * MOST_PACKETS ||
            s->Transfer[0].IsoPadCount !=
                (at > 2 ? (MOST_TRBS - 1UL - at) & 1UL : 0UL) ||
            (DirectMem[1][MOST_TRBS - 1].Control & XHCI_TRB_CH) != 0 ||
            direct_walk(1, at, at & 1) != s->Transfer[0].TrbCount) {
            bad++;
        }
    }
    CHECK_EQ(bad, 0, "the whole grant fits at every position, no TD on the Link");

    /* One more packet than the bound, and a ring one packet short. */
    DirectIso[0].Block.NumberOfPackets = MOST_PACKETS + 1;
    direct_ring(1, MOST_TRBS, 0, 1);
    CHECK_EQ(XhciXferSubmitIsoDirect(&s->Queue, &s->Ring, &req, 1,
                                     &s->Transfer[0], NULL, &s->Layout),
             XHCI_XFER_ISO_TOO_LARGE, "1,025 packets refused");
    DirectIso[0].Block.NumberOfPackets = MOST_PACKETS;
    direct_ring(1, MOST_TRBS - 3, 0, 1);
    CHECK_EQ(XhciXferSubmitIsoDirect(&s->Queue, &s->Ring, &req, 1,
                                     &s->Transfer[0], NULL, &s->Layout),
             XHCI_XFER_ISO_TOO_LARGE, "a ring that could never hold it");
    CHECK_EQ(direct_walk(1, 0, 1), 0, "refusals publish nothing");
    req.Direct = 0;
    direct_ring(1, MOST_TRBS, 0, 1);
    CHECK_EQ(XhciXferSubmitIsoDirect(&s->Queue, &s->Ring, &req, 1,
                                     &s->Transfer[0], NULL, &s->Layout),
             XHCI_XFER_BAD_PARAM, "the entry needs Direct");
    req.Direct = 1;

    /* The Frame ID window: 128 frames, the last 895 ahead. */
    for (i = 0; i < 4; i++) {
        now = i & 1 ? 5000UL - 769UL : 5000UL - 768UL;
        direct_ring(1, MOST_TRBS, 0, 1);
        req.Frames.Allowed = 1;
        req.Frames.FirstOnly = i >> 1;
        req.Frames.CurrentFrame = now;
        CHECK_EQ(XhciXferSubmitIsoDirect(&s->Queue, &s->Ring, &req, 1,
                                         &s->Transfer[0], NULL, &s->Layout),
                 XHCI_XFER_OK, "a request at the window's end goes out");
        CHECK_EQ(s->Layout.FrameIdsUsed, i != 1, "Frame IDs up to 768 frames ahead");
        CHECK_EQ(DirectMem[1][2].Control & ISO_SIA, i == 0 ? 0UL : ISO_SIA,
                 "only a controller with CFC names every frame");
    }
    CHECK_EQ(DirectMem[1][0].Control & (0x7FFUL << 20), ISO_FRAME_ID(5000),
             "the first TD names its frame");
    req.Frames.Allowed = 0;

    /* Completed packet by packet, over the wrap, two of them short. */
    direct_iso(0, MOST_PACKETS, 5000, 3072, 1, 8);
    direct_ring(1, MOST_TRBS, 1500, 0);
    CHECK_EQ(XhciXferSubmitIsoDirect(&s->Queue, &s->Ring, &req, 1,
                                     &s->Transfer[0], NULL, &s->Layout),
             XHCI_XFER_OK, "a full request over the wrap");
    CHECK(DirectMem[1][1500].Param0 == DirectSlots[0][0].FirstPA &&
          DirectMem[1][1501].Param0 == DirectSlots[0][0].SecondPA &&
          (DirectMem[1][1501].Status & XHCI_TRB_LENGTH_MASK) == 3071,
          "the second run has its own address and length");
    index = 1500;
    for (i = 0; i < MOST_PACKETS; i++) {
        index = XhciRingNextIndex(&s->Ring, index);
        (void)XhciXferIsoEvent(&s->Queue, &s->Ring, ISO_FIX_SLOT, ISO_FIX_DCI,
                               XhciRingTrbPA(&s->Ring, index),
                               event_dw2(i % 1000 == 7 ? WANT_CC_SHORT_PACKET
                                                       : WANT_CC_SUCCESS,
                                         i % 1000 == 7 ? 72UL : 0UL),
                               event_dw3(ISO_FIX_SLOT, ISO_FIX_DCI), &result);
        if (i + 1 < MOST_PACKETS && result.Action != XHCI_XFER_ACTION_NONE) {
            bad++;
        }
        index = XhciRingNextIndex(&s->Ring, index);
    }
    CHECK_EQ(bad, 0, "no early completion");
    CHECK_EQ(result.Action, XHCI_XFER_ACTION_COMPLETE, "one completion at the end");
    CHECK_EQ(s->Transfer[0].BytesTransferred,
             MOST_PACKETS * 3072UL - 2UL * 72UL, "bytes of every packet");
    CHECK(DirectSlots[0][7].LengthTransferred == 3000 &&
          (ULONG)DirectSlots[0][7].Status == XHCI_USBD_STATUS_DATA_UNDERRUN &&
          DirectSlots[0][1007].LengthTransferred == 3000 &&
          DirectSlots[0][8].LengthTransferred == 3072 &&
          DirectSlots[0][8].Status == XHCI_USBD_STATUS_SUCCESS &&
          DirectSlots[0][MOST_PACKETS - 1].LengthTransferred == 3072,
          "each slot keeps its own packet's answer");
    CHECK_EQ(s->Ring.Dequeue, s->Ring.Enqueue, "the ring is empty again");

    /* Two halves over the wrap, the second cancelled, the first kept. */
    packets = MOST_PACKETS / 2;
    direct_iso(0, packets, 5000, 3072, 1, 8);
    direct_iso(1, packets, 5064, 3072, 1, 8);
    direct_ring(1, MOST_TRBS, 1001, 1);
    for (i = 0; i < 2; i++) {
        direct_request(&req, i, 1, 3072, 1, 1);
        CHECK_EQ(XhciXferSubmitIsoDirect(&s->Queue, &s->Ring, &req, 1,
                                         &s->Transfer[i], NULL, &s->Layout),
                 XHCI_XFER_OK, "two halves of the grant");
    }
    CHECK_EQ(s->Transfer[1].IsoPadCount, 1, "the second half pads the wrap");
    cancelled[0] = &s->Transfer[1];
    CHECK_EQ(XhciXferCancelPlace(&s->Queue, &s->Ring, cancelled, 1, 0),
             XHCI_XFER_NO_INDEX, "the kept head stays where it is");
    for (index = s->Transfer[1].FirstIndex, i = 1;;
         index = XhciRingNextIndex(&s->Ring, index), i++) {
        if (XhciRingNoOpAt(&s->Ring, index) != XHCI_RING_OK) {
            bad++;
        }
        if (index == s->Transfer[1].LastIndex) {
            break;
        }
    }
    CHECK_EQ(bad, 0, "every TRB of the cancelled half becomes a No Op");
    CHECK_EQ(i, 2UL * packets + 1UL, "its padding included");
    CHECK_EQ(direct_walk(1, 1001, 1), 4UL * packets + 1UL,
             "the No Ops keep their cycle for the controller");
    XhciXferQueueRemove(&s->Queue, cancelled[0]);
    CHECK_EQ(DirectMem[1][1001].Param0, DirectSlots[0][0].FirstPA,
             "the kept half is untouched");
}

int main(void)
{
    padded_group(1);
    padded_group(0);
    cancel_and_retry();
    restart_at_padding();
    padding_pressure();
    full_packets(62, 2, 0);
    full_packets(112, 5, 0);
    full_packets(510, 29, 0);
    full_packets(62, 5, 1);
    full_packets(112, 5, 1);
    full_packets(510, 5, 1);
    large_td(129, 256, 128, 0);
    large_td(129, 257, 128, 1);
    large_td(129, 257, 81, 1);
    large_td(9, 62, 8, 1);
    large_td(9, 62, 3, 1);
    direct_matches();
    direct_sound(0, 0);
    direct_sound(1, 0);
    direct_sound(0, 1);
    direct_sound(1, 1);
    direct_abandoned();
    direct_refused(0);
    direct_refused(1);
    direct_refused_over_link(0);
    direct_refused_over_link(1);
    direct_most();
    printf("test_xhci_isowrap: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
