/*
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 * Record 0121: Normal TD placement and the transfer ring's saved position.
 */
#include <stdio.h>
#include <string.h>
#include "xhci_xfer.h"
#include "xhci_stream.h"
#include "xhci_xpipe.h"
#define XHCI_TEST_EQ_ONLY
#include "../xhci98/test_harness.h"

#define BASE_PA 0x100000UL

static XHCI_RING Ring;
static XHCI_TRB Mem[XHCI_STREAM_BIG_RING_TRBS];
static XHCI_TRB Scratch[XHCI_XFER_MAX_WIDE_DATA_TRBS + 2];
static XHCI_TRANSFER_QUEUE Queue;
static XHCI_TRANSFER Transfer;
static XHCI_TRANSFER Earlier;
static XHCI_NORMAL_REQUEST Request;
static struct {
    USBPORT_SCATTER_GATHER_LIST List;
    USBPORT_SCATTER_GATHER_ELEMENT More[513];
} Sg;

/* The host fixture owns both sides of the ring, with no controller running. */
static void start(ULONG slots, ULONG distance, ULONG cycle)
{
    CHECK_EQ(XhciRingInit(&Ring, Mem, BASE_PA, slots, XHCI_RING_KIND_ENDPOINT),
             XHCI_RING_OK, "initialize transfer ring");
    Ring.Enqueue = Ring.Dequeue = slots - 1 - distance;
    Ring.Cycle = cycle;
    XhciXferQueueInit(&Queue);
    memset(&Request, 0, sizeof(Request));
    Request.SgList = &Sg.List;
    Request.DirectionIn = 1;
    Request.MaxPacketSize = 512;
    Request.MaxBurstSize = 1;
    Request.PacketAlign = 1;
    Request.TdSizeForm = XHCI_TD_SIZE_FORM_PACKETS;
}

static void run_at(ULONG i, ULONG bytes)
{
    PUSBPORT_SCATTER_GATHER_ELEMENT e;

    e = &Sg.List.SgElement[i];
    e->SgPhysicalAddressLo = 0x200000UL + 0x2000UL * i;
    e->SgOffset = Request.TransferLength;
    e->SgTransferLength = bytes;
    Request.TransferLength += bytes;
    Sg.List.SgElementCount = i + 1;
}

static ULONG submit(PXHCI_TRANSFER t)
{
    return XhciXferSubmitNormal(&Queue, &Ring, &Request, 1, t, NULL,
                                Scratch, sizeof(Scratch) / sizeof(Scratch[0]));
}

static void table(void)
{
    static const struct {
        ULONG d, count, cap, room, answer, pads, split, placed;
    } cases[] = {
        {4, 4, 4, 4, XHCI_XFER_OK, 0, 0, 4},
        {2, 4, 5, 5, XHCI_XFER_OK, 0, 324, 5},
        {3, 4, 5, 6, XHCI_XFER_OK, 1, 324, 5},
        {3, 4, 4, 7, XHCI_XFER_OK, 3, 0, 4},
        {3, 4, 4, 6, XHCI_XFER_BUSY, 3, 0, 4},
        {1, 4, 4, 5, XHCI_XFER_OK, 1, 0, 4},
        {1, 4, 4, 4, XHCI_XFER_BUSY, 1, 0, 4}
    };
    XHCI_NORMAL_PLACEMENT plan;
    ULONG i;

    Scratch[0].Status = 700;
    Scratch[1].Status = 400;
    Scratch[2].Status = 3;
    Scratch[3].Status = 32;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CHECK_EQ(XhciXferPlanNormal(cases[i].d, Scratch, cases[i].count, 1024,
                    cases[i].cap, cases[i].room, 62, &plan),
                 cases[i].answer, "placement status");
        CHECK_EQ(plan.Pads, cases[i].pads, "planned pad count");
        CHECK_EQ(plan.SplitLength, cases[i].split, "split at burst boundary");
        CHECK_EQ(plan.TrbCount, cases[i].placed, "planned data count");
    }

    for (i = 0; i < 32; i++) {
        Scratch[i].Status = (i == 31) ? 32 : 16;
    }
    CHECK_EQ(XhciXferPlanNormal(31, Scratch, 32, 512, 32, 62, 62, &plan),
             XHCI_XFER_TOO_MANY_TRBS, "32-run counterexample exceeds ring room");
    /* The first burst ends in run 32. It cannot be a 31-TRB chunk. */
}

static void sweep(void)
{
    ULONG d, n, shape, form, i, index, cycle, length, sum, size, crossed;
    ULONG group, offset, flags, before, bytes;
    XHCI_TD_COMPLETION completion;
    int priorFailures;

    for (d = 1; d <= 63; d++) {
        for (n = 1; n <= 31; n++) {
            for (shape = 0; shape < 8; shape++) {
                priorFailures = failures;
                cycle = shape & 1;
                form = shape & 2;
                start(64, d, cycle);
                if (form) {
                    Request.TdSizeForm = XHCI_TD_SIZE_FORM_KIB;
                }
                for (i = 0; i < n; i++) {
                    run_at(i, 1UL + (i * 389UL + shape * 511UL) % 1700UL);
                }
                before = Ring.Enqueue;
                if (submit(&Transfer) != XHCI_XFER_OK) {
                    CHECK_EQ(0, 1, "bounded placement always fits empty ring");
                    return;
                }
                group = Transfer.PadCount + Transfer.TrbCount;
                CHECK_EQ(Transfer.FirstIndex, (before + Transfer.PadCount) % 63,
                         "data starts after pads");
                CHECK_EQ(Transfer.DataFirstIndex, Transfer.FirstIndex,
                         "data ownership excludes pads");
                CHECK_EQ(Transfer.TrbCount, Transfer.DataTrbCount, "TD is all data");
                CHECK_EQ((Transfer.TrbCount <= 31), 1, "data cap after split");
                sum = crossed = 0;
                index = before;
                for (i = 0; i < group; i++) {
                    flags = Mem[index].Control;
                    length = XHCI_TRB_GET_LENGTH(Mem[index].Status);
                    CHECK_EQ(flags & XHCI_TRB_CYCLE, cycle, "slot cycle");
                    if (i < Transfer.PadCount) {
                        CHECK_EQ(flags & ~XHCI_TRB_CYCLE, XHCI_TRB_TYPE(XHCI_TRB_TYPE_NOOP),
                                 "pad is standalone");
                        CHECK_EQ(length, 0, "padding contains no bytes");
                    } else {
                        CHECK_EQ(flags & XHCI_TRB_ISP, XHCI_TRB_ISP, "IN short event enabled");
                        CHECK_EQ(flags & XHCI_TRB_CH, i + 1 == group ? 0 : XHCI_TRB_CH,
                                 "data chains through last predecessor");
                        CHECK_EQ(flags & XHCI_TRB_IOC, i + 1 == group ? XHCI_TRB_IOC : 0,
                                 "IOC only on tail");
                        offset = sum;
                        sum += length;
                        size = form ? (Request.TransferLength - offset) / 1024 :
                            (Request.TransferLength + 511) / 512 - sum / 512;
                        if (size > 31) {
                            size = 31;
                        }
                        if (!form && i + 1 == group) {
                            size = 0;
                        }
                        CHECK_EQ((Mem[index].Status >> 17) & 31, size, "TD Size");
                    }
                    if (index == 62) {
                        CHECK_EQ(Mem[63].Control & XHCI_TRB_CH, flags & XHCI_TRB_CH,
                                 "Link CH follows predecessor");
                        CHECK_EQ(Mem[63].Control & XHCI_TRB_CYCLE, cycle, "Link cycle");
                        cycle ^= 1;
                        if (flags & XHCI_TRB_CH) {
                            crossed++;
                            CHECK_EQ(sum % 1024, 0, "Link follows whole bursts");
                        }
                    }
                    index = XhciRingNextIndex(&Ring, index);
                }
                CHECK_EQ(sum, Request.TransferLength, "TD preserves requested bytes");
                CHECK_EQ(XhciRingSumTrbLengths(&Ring, Transfer.FirstIndex,
                                                Transfer.LastIndex, &bytes),
                         XHCI_RING_OK, "sum the residue range");
                CHECK_EQ(bytes, sum, "residue range preserves requested bytes");
                CHECK_EQ((crossed <= 1), 1, "single Link at most");
                CHECK_EQ(Ring.Cycle, cycle, "producer cycle");
                memset(&completion, 0, sizeof(completion));
                completion.CanRetire = 1;
                completion.TailIndex = Transfer.LastIndex;
                CHECK_EQ(XhciRingRetireTd(&Ring, &completion), XHCI_RING_OK, "retire TD");
                CHECK_EQ(Ring.Dequeue, Ring.Enqueue, "retire reclaims all pads");
                if (failures != priorFailures) {
                    return;
                }
            }
        }
    }
}

static void pressure(void)
{
    start(64, 1, 1);
    Ring.Dequeue = 2;
    run_at(0, 600);
    run_at(1, 300);
    CHECK_EQ(submit(&Transfer), XHCI_XFER_BUSY, "whole group waits for room");
    CHECK_EQ(Ring.Enqueue, 62, "BUSY preserves enqueue");
    CHECK_EQ(Ring.Cycle, 1, "BUSY preserves producer cycle");
    CHECK_EQ(Queue.Count, 0, "BUSY leaves queue untouched");
    CHECK_EQ(Mem[62].Control, 0, "BUSY publishes no standalone pad");
}

static void stop_and_cancel(void)
{
    XHCI_XFER_STOP_PLACE place;
    XHCI_TRB command;
    PXHCI_TRANSFER cancelled[1];
    ULONG index, pa, dcs, at;

    start(64, 2, 1);
    run_at(0, 48);
    CHECK_EQ(submit(&Earlier), XHCI_XFER_OK, "earlier TD");
    Request.TransferLength = 0;
    run_at(0, 600);
    run_at(1, 300);
    CHECK_EQ(submit(&Transfer), XHCI_XFER_OK, "padded survivor");
    CHECK_EQ(Transfer.PadIndex, 62, "pad precedes Link");
    CHECK_EQ(Transfer.FirstIndex, 0, "survivor starts after Link");
    CHECK_EQ(Mem[63].Control & XHCI_TRB_CH, 0, "pad leaves Link Chain clear");
    pa = BASE_PA + 62 * 16;
    CHECK_EQ(XhciXferStopPosition(&Ring, pa | 1, 0, &index, &at),
             XHCI_XFER_STOP_POS_HOLDABLE, "saved dequeue on pad");
    CHECK_EQ(XhciXferStopPosition(&Ring, pa, 0, &index, &at),
             XHCI_XFER_STOP_POS_INVALID, "reject wrong saved DCS");
    CHECK_EQ(XhciXferStopPlace(&Queue, &Ring, pa | 1, 0, &place),
             XHCI_XFER_OK, "stop on pad");
    CHECK_EQ(place.Stopped == &Transfer, 1, "stop locates survivor");
    CHECK_EQ(XhciXferQueueStopped(&Queue, &Ring, pa,
                 (XHCI_CC_STOPPED_SHORT_PACKET << 24) | 23), 1,
             "pad stop event uses position");
    CHECK_EQ(Transfer.BytesTransferred, 0, "pad stop event is never bytes");
    cancelled[0] = &Earlier;
    index = XhciXferCancelPlace(&Queue, &Ring, cancelled, 1, 0);
    CHECK_EQ(index, 62, "cancel resumes at survivor's first pad");
    CHECK_EQ(XhciRingSetDequeue(&Ring, XhciRingTrbPA(&Ring, index)),
              XHCI_RING_OK, "place software dequeue");
    dcs = XhciRingDequeueCycle(&Ring);
    CHECK_EQ(dcs, 1, "Set TR Dequeue keeps pad cycle");
    CHECK_EQ(XhciStreamSetDequeueTrb(&command, 2, 3, 7,
                XhciRingDequeuePA(&Ring), dcs, XHCI_STREAM_SCT_PRIMARY_TR),
             XHCI_STREAM_OK, "build stream dequeue command");
    CHECK_EQ(command.Param0, pa | 3, "stream dequeue address and DCS");
    CHECK_EQ(command.Status >> 16, 7, "Set TR Dequeue stream ID");

    start(64, 1, 1);
    run_at(0, 1300);
    run_at(1, 300);
    CHECK_EQ(submit(&Transfer), XHCI_XFER_OK, "split across Link");
    CHECK_EQ(Mem[63].Control & XHCI_TRB_CH, XHCI_TRB_CH, "split Link chained");
    CHECK_EQ(XhciRingNoOpAt(&Ring, 62), XHCI_RING_OK, "rewrite cancelled TRB");
    CHECK_EQ(Mem[63].Control & XHCI_TRB_CH, 0, "rewrite clears Link chain");
}

static void settle_before_later_pad(void)
{
    static XHCI_TRANSFER held[2];
    XHCI_XFER_EVENT_RESULT result;
    XHCI_XFER_STOP_PLACE place;
    ULONG i, pa;

    start(64, 6, 1);
    run_at(0, 48);
    run_at(1, 48);
    for (i = 0; i < 2; i++) {
        CHECK_EQ(submit(&held[i]), XHCI_XFER_OK, "submit held TD");
        held[i].Flags |= XHCI_XFER_FLAG_SHORT_DEFERRED;
        held[i].ShortTrbPA = XhciRingTrbPA(&Ring, held[i].FirstIndex);
    }
    Request.TransferLength = 0;
    run_at(0, 48);
    CHECK_EQ(submit(&Earlier), XHCI_XFER_OK, "submit unanswered TD");
    Request.TransferLength = 0;
    run_at(0, 600);
    run_at(1, 300);
    CHECK_EQ(submit(&Transfer), XHCI_XFER_OK, "submit later padded TD");
    CHECK_EQ(Transfer.PadCount, 1, "later TD has one pad");
    pa = XhciRingTrbPA(&Ring, Transfer.PadIndex);
    CHECK_EQ(XhciXferStopPlace(&Queue, &Ring, pa | 1, 0, &place),
             XHCI_XFER_OK, "read stop on later pad");
    CHECK_EQ(place.Verdict, XHCI_XFER_STOP_IN_TD, "stop is in later TD");
    CHECK_EQ(place.Stopped == &Transfer, 1, "stop locates later padded TD");
    CHECK_EQ(place.Passed, 2, "later pad preserves passed TD count");

    for (i = 0; i < place.Passed; i++) {
        CHECK_EQ(XhciXferDrainSettledPassed(&Queue, &Ring, &result),
                 XHCI_XFER_OK, "drain passed TD");
        CHECK_EQ(result.Action, XHCI_XFER_ACTION_COMPLETE, "complete passed TD");
        CHECK_EQ(result.CompletedCount, 1, "settle one passed TD at a time");
        CHECK_EQ(result.Completed == (i == 0 ? &held[0] : &held[1]), 1,
                 "settle passed TDs in order");
    }
    CHECK_EQ(Queue.Head == &Earlier && Earlier.Next == &Transfer, 1,
             "unanswered and stopped TDs remain queued");
    CHECK_EQ(Ring.Dequeue, Earlier.FirstIndex, "dequeue stays at unanswered TD");
}

static void finish_before_pad(void)
{
    XHCI_XFER_EVENT_RESULT result;
    XHCI_XFER_STOP_PLACE place;
    ULONG pa;

    start(64, 3, 1);
    run_at(0, 48);
    run_at(1, 48);
    CHECK_EQ(submit(&Earlier), XHCI_XFER_OK, "earlier TD spans two TRBs");
    Request.TransferLength = 0;
    run_at(0, 600);
    run_at(1, 300);
    CHECK_EQ(submit(&Transfer), XHCI_XFER_OK, "successor TD has a pad");
    pa = XhciRingTrbPA(&Ring, Transfer.PadIndex);
    CHECK_EQ(XhciXferEvent(&Queue, &Ring, 1, 2,
                XhciRingTrbPA(&Ring, Earlier.FirstIndex),
                XHCI_CC_STALL << 24,
                (1UL << 24) | (2UL << 16) | (32UL << 10), &result),
             XHCI_XFER_OK, "stall before earlier TD tail");
    CHECK_EQ(result.Completed == &Earlier && Queue.Head == &Transfer, 1,
             "stall detaches only earlier TD");
    CHECK_EQ(XhciRingDequeuePA(&Ring), pa, "finish group resumes at successor pad");
    CHECK_EQ(XhciXferStopPlace(&Queue, &Ring, pa | 1, 0, &place),
             XHCI_XFER_OK, "stop on head pad");
    CHECK_EQ(place.Stopped == &Transfer, 1, "stop locates head at its pad");
}

static void split_sizes(void)
{
    XHCI_XFER_EVENT_RESULT result;
    ULONG form, sizeFirst, sizeSecond, part;

    for (form = 0; form < 2; form++) {
        for (part = 0; part < 2; part++) {
            start(64, 1, 1);
            Request.TdSizeForm = form ? XHCI_TD_SIZE_FORM_KIB
                                      : XHCI_TD_SIZE_FORM_PACKETS;
            run_at(0, 2700);
            run_at(1, 1240);
            CHECK_EQ(submit(&Transfer), XHCI_XFER_OK, "submit split for TD Size");
            CHECK_EQ(XHCI_TRB_GET_LENGTH(Mem[62].Status), 2048, "split first length");
            CHECK_EQ(XHCI_TRB_GET_LENGTH(Mem[0].Status), 652, "split second length");
            sizeFirst = (Mem[62].Status >> 17) & 31;
            sizeSecond = (Mem[0].Status >> 17) & 31;
            CHECK_EQ(sizeFirst, form ? 3 : 4, "split TD Size first half");
            CHECK_EQ(sizeSecond, form ? 1 : 3, "split TD Size second half");
            CHECK_EQ(XhciXferEvent(&Queue, &Ring, 1, 2,
                        XhciRingTrbPA(&Ring, part ? 0 : 62),
                        (XHCI_CC_SHORT_PACKET << 24) | 17,
                        (1UL << 24) | (2UL << 16) | (32UL << 10), &result),
                     XHCI_XFER_OK, "split short event uses data range");
            CHECK_EQ(Transfer.BytesTransferred, part ? 2683 : 2031,
                     "split short Actual uses new TRB prefix");
        }
    }
}

static void stream_chunks(void)
{
    static USBPORT_SCATTER_GATHER_ELEMENT wide[XHCI_XPIPE_WIDE_ELEMENTS];
    XHCI_XPIPE_CURSOR cursor;
    XHCI_XPIPE_TD td;
    XHCI_TD_COMPLETION completion;
    ULONG alignment, count, bytes, planned, tds, sum;

    bytes = 2UL * 1024 * 1024;
    for (alignment = 0; alignment < 4096; alignment++) {
        start(XHCI_STREAM_BIG_RING_TRBS, 510, 1);
        Request.MaxPacketSize = 1024;
        Request.MaxBurstSize = 15;
        Request.MaxDataTrbs = XHCI_XPIPE_STREAM_ELEMENTS;
        count = 0;
        CHECK_EQ(XhciXpipeAppendRun(wide, &count, XHCI_XPIPE_WIDE_ELEMENTS,
                     0x400000UL + alignment, bytes, 0), 1, "build wide page list");
        CHECK_EQ(count, alignment ? 513 : 512, "wide page span");
        memset(&cursor, 0, sizeof(cursor));
        planned = tds = 0;
        while (planned < bytes) {
            if (XhciXpipePlan(wide, count, bytes, planned, Request.MaxPacketSize,
                            XHCI_XPIPE_STREAM_ELEMENTS, &cursor, &td) != XHCI_XPIPE_OK) {
                CHECK_EQ(0, 1, "plan stream chunk");
                return;
            }
            CHECK_EQ(td.Count <= 511, 1, "stream planner respects 511 TRBs");
            if (td.Bytes < bytes - planned) {
                CHECK_EQ(td.Bytes % 1024, 0, "non-final stream TD ends on a packet");
                CHECK_EQ(td.Bytes % 16384 != 0, 1, "TD ends within a burst");
            }
            CHECK_EQ(XhciXpipeBuild(wide, count, &td, &Sg.List,
                         XHCI_XPIPE_STREAM_ELEMENTS), td.Count, "build stream chunk");
            Request.TransferLength = td.Bytes;
            if (submit(&Transfer) != XHCI_XFER_OK) {
                CHECK_EQ(0, 1, "stream chunk placement succeeds");
                return;
            }
            CHECK_EQ(Transfer.DataTrbCount <= 511, 1, "stream placed TD respects 511 TRBs");
            CHECK_EQ(XhciRingSumTrbLengths(&Ring, Transfer.FirstIndex,
                         Transfer.LastIndex, &sum), XHCI_RING_OK, "sum stream chunk");
            CHECK_EQ(sum, td.Bytes, "stream chunk preserves bytes");
            if (Transfer.FirstIndex > Transfer.LastIndex) {
                CHECK_EQ(XhciRingSumTrbLengths(&Ring, Transfer.FirstIndex,
                             Ring.Trbs - 2, &sum), XHCI_RING_OK, "sum to stream Link");
                CHECK_EQ(sum % 16384, 0, "stream Link follows whole bursts");
            }
            memset(&completion, 0, sizeof(completion));
            completion.CanRetire = 1;
            completion.TailIndex = Transfer.LastIndex;
            CHECK_EQ(XhciRingRetireTd(&Ring, &completion), XHCI_RING_OK, "retire stream chunk");
            XhciXferQueueInit(&Queue);
            planned += td.Bytes;
            tds++;
        }
        CHECK_EQ(planned, bytes, "stream chunks preserve URB length");
        CHECK_EQ(tds, 2, "two stream TDs at every alignment");
    }
    start(XHCI_STREAM_BIG_RING_TRBS, 510, 1);
    Request.PacketAlign = 0;
    Request.MaxDataTrbs = XHCI_XFER_MAX_WIDE_DATA_TRBS;
    for (count = 0; count < 513; count++) {
        run_at(count, 1);
    }
    CHECK_EQ(submit(&Transfer), XHCI_XFER_OK, "disabled wide TD accepted");
    CHECK_EQ(Transfer.DataTrbCount, 513, "disabled retains one 513-TRB TD");
    CHECK_EQ(Transfer.PadCount, 0, "disabled wide TD has no pads");
}

static void caps(void)
{
    ULONG i;
    ULONG bytes;

    CHECK_EQ(XhciStreamBigBytesPad(32, 31, 1, &bytes),
             XHCI_STREAM_OK, "stream block with overfetch ring");
    CHECK_EQ(bytes, 540672, "stream budget remains 528 KiB");

    start(64, 31, 0);
    CHECK_EQ(XhciXferNormalCap(&Ring), 31, "ordinary cap is 31");
    for (i = 0; i < 31; i++) {
        run_at(i, 16);
    }
    CHECK_EQ(submit(&Transfer), XHCI_XFER_OK, "31 data TRBs accepted");
    start(64, 31, 0);
    for (i = 0; i < 32; i++) {
        run_at(i, i == 31 ? 32 : 16);
    }
    CHECK_EQ(submit(&Transfer), XHCI_XFER_TOO_MANY_TRBS, "32 data TRBs exceed cap");
    Request.PacketAlign = 0;
    CHECK_EQ(submit(&Transfer), XHCI_XFER_OK, "disabled accepts old layout");
    CHECK_EQ(Transfer.PadCount, 0, "disabled inserts no pads");
    CHECK_EQ(Transfer.TrbCount, 32, "disabled retains 32 data TRBs");
    CHECK_EQ(Mem[62].Control & XHCI_TRB_CH, XHCI_TRB_CH, "disabled crosses mid-burst");

    start(64, 1, 1);
    Request.MaxPacketSize = 1024;
    Request.MaxBurstSize = 15;
    run_at(0, 18000);
    run_at(1, 300);
    CHECK_EQ(submit(&Transfer), XHCI_XFER_OK, "SuperSpeed burst crossing");
    CHECK_EQ(XHCI_TRB_GET_LENGTH(Mem[62].Status), 16384,
             "SuperSpeed split on sixteen programmed packets");

    start(64, 1, 1);
    Request.MaxBurstSize = 0;
    run_at(0, 512);
    run_at(1, 300);
    CHECK_EQ(submit(&Transfer), XHCI_XFER_OK, "HS bulk crossing");
    CHECK_EQ(Transfer.TrbCount, 2, "whole packet prefix uses existing boundary");
    CHECK_EQ(Transfer.PadCount, 0, "whole packet prefix needs no pads");

    start(64, 1, 1);
    run_at(0, 1300);
    run_at(1, 300);
    Request.MaxDataTrbs = 2;
    CHECK_EQ(submit(&Transfer), XHCI_XFER_OK, "split over cap pads past Link");
    CHECK_EQ(Transfer.PadCount, 1, "over cap uses leading pad");
    Request.MaxDataTrbs = 0;
    start(64, 1, 1);
    run_at(0, 1300);
    run_at(1, 300);
    CHECK_EQ(XhciXferSubmitNormal(&Queue, &Ring, &Request, 1, &Transfer,
                     NULL, Scratch, 2), XHCI_XFER_OK, "split over scratch pads past Link");
    CHECK_EQ(Transfer.PadCount, 1, "scratch limit uses leading pad");

    start(1024, 511, 1);
    CHECK_EQ(XhciXferNormalCap(&Ring), 511, "1024-TRB cap");
}

int main(void)
{
    table();
    sweep();
    pressure();
    stop_and_cancel();
    settle_before_later_pad();
    finish_before_pad();
    caps();
    split_sizes();
    stream_chunks();
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
