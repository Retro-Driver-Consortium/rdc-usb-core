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
    printf("test_xhci_isowrap: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
