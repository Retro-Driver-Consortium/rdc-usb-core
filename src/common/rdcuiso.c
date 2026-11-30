/*
 * rdcuiso.c - the shared layer's pure part of the isochronous slice
 * (design record 0063, section 7): the frame axis (section 4.1) and the
 * placement of a transfer's packets (section 4.4). rdcuiso.h states each
 * function. Calls nothing, keeps no state, takes no lock.
 *
 * Context: any; the caller's lock guards what it gives. Never waits.
 *
 * C89, ASCII.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "rdcuiso.h"

/* The figures a placement takes stay below 2^30, so that a difference of
   two frames read as a signed 32-bit number is never ambiguous. */
#define ISO_RANGE       0x40000000UL
/* The most packets placed at once and the longest interval (2^18
   microframes, full speed's bInterval of 16): Count times Interval stays
   below 2^30. */
#define ISO_COUNT_MAX   4096UL
#define ISO_INTERVAL_MAX 0x40000UL

/* Frame f1, microframe u1, before frame f2, microframe u2, modulo 2^32. */
static int IsoBefore(ULONG f1, ULONG u1, ULONG f2, ULONG u2)
{
    LONG d = (LONG)(f1 - f2);

    return d < 0 || (d == 0 && u1 < u2);
}

void RdcuIsoAxisInit(RDCU_ISO_AXIS *Axis)
{
    Axis->Frame = 0;
    Axis->Raw = 0;
    Axis->Ms = 0;
    Axis->Running = 0;
}

ULONG RdcuIsoAxisRead(RDCU_ISO_AXIS *Axis, ULONG Raw, ULONG Mask, ULONG Ms)
{
    ULONG half = (Mask >> 1) + 1;
    ULONG elapsed;
    ULONG target;
    ULONG d;

    Raw &= Mask;
    if (!Axis->Running) {
        /* rule 4: forward to the next value whose low bits are Raw */
        Axis->Frame += (Raw - Axis->Frame) & Mask;
    } else {
        elapsed = Ms - Axis->Ms;
        if (elapsed >= half) {
            /* rule 5: the clock's elapsed time, set to the nearest value
               whose low bits are Raw; a tie goes forward. elapsed is at
               least half a lap and a step back less than half, so the
               frame still moves forward. An elapsed time of 2^30 ms or
               more is taken as 2^30, which keeps rule 1. */
            if (elapsed > ISO_RANGE) {
                elapsed = ISO_RANGE;
            }
            target = Axis->Frame + elapsed;
            d = (Raw - target) & Mask;
            if (d > half) {
                target -= (Mask + 1) - d;
            } else {
                target += d;
            }
            Axis->Frame = target;
        } else {
            /* rule 2: the counter's delta */
            Axis->Frame += (Raw - Axis->Raw) & Mask;
        }
    }
    Axis->Raw = Raw;
    Axis->Ms = Ms;
    Axis->Running = 1;
    return Axis->Frame;
}

ULONG RdcuIsoAxisIdle(RDCU_ISO_AXIS *Axis)
{
    /* rule 3: a reader waiting for a frame to pass never waits forever */
    Axis->Frame++;
    Axis->Running = 0;
    return Axis->Frame;
}

void RdcuIsoPacketAt(const RDCU_ISO_PLAN *Plan, ULONG Interval, ULONG Index,
                     ULONG *Frame, ULONG *Uf)
{
    ULONG off = Plan->Uf + Index * Interval;

    *Frame = Plan->Frame + (off >> 3);
    *Uf = off & 7;
}

int RdcuIsoPlace(const RDCU_ISO_ASK *Ask, RDCU_ISO_PLAN *Plan)
{
    RDCU_ISO_PLAN p;
    ULONG lead;
    ULONG align;
    ULONG f;
    ULONG u;
    ULONG i;
    LONG d;

    if (Ask->Count == 0 || Ask->Count > ISO_COUNT_MAX || Ask->Interval == 0 ||
        Ask->Interval > ISO_INTERVAL_MAX || (Ask->Interval & (Ask->Interval - 1)) != 0 ||
        Ask->Lead >= ISO_RANGE || Ask->Restart >= ISO_RANGE || Ask->Ahead >= ISO_RANGE ||
        Ask->Behind >= ISO_RANGE || Ask->Span >= ISO_RANGE || Ask->NowUf > 7) {
        return RDCU_ISOP_E_PARAM;
    }
    /* the lead's position: Lead frames on, at now's microframe */
    lead = Ask->Now + Ask->Lead;
    p.Late = 0;
    p.Restarted = 0;
    if (Ask->Policy == RDCU_ISOP_ASAP) {
        if (Ask->Started && !IsoBefore(Ask->NextFrame, Ask->NextUf & 7, lead, Ask->NowUf)) {
            /* the stream continues with no gap */
            p.Frame = Ask->NextFrame;
            p.Uf = Ask->NextUf & 7;
        } else {
            /* the restart lead on at now's microframe, rounded up to the
               interval's boundary, at most a frame (EHCI's rule) */
            align = Ask->Interval < 8 ? Ask->Interval : 8;
            p.Frame = Ask->Now + Ask->Restart;
            p.Uf = (Ask->NowUf + align - 1) & ~(align - 1);
            if (p.Uf >= 8) {
                p.Frame++;
                p.Uf = 0;
            }
            p.Restarted = Ask->Started ? 1UL : 0UL;
        }
    } else if (Ask->Policy == RDCU_ISOP_AT_FRAME) {
        d = (LONG)(Ask->StartFrame - Ask->Now);
        if (d > (LONG)Ask->Ahead || d < -(LONG)Ask->Behind) {
            return RDCU_ISOP_E_FRAME;
        }
        p.Frame = Ask->StartFrame;
        p.Uf = 0;
        /* an overlap: the pipe's last packet queued, one interval before
           its next position, is at or after the lead, and this start is
           before that next position */
        if (Ask->Started) {
            LONG lu = (LONG)(Ask->NextUf & 7) - (LONG)(Ask->Interval & 7);

            f = Ask->NextFrame - (Ask->Interval >> 3);
            if (lu < 0) {
                lu += 8;
                f--;
            }
            if (!IsoBefore(f, (ULONG)lu, lead, Ask->NowUf) &&
                IsoBefore(p.Frame, 0, Ask->NextFrame, Ask->NextUf & 7)) {
                return RDCU_ISOP_E_FRAME;
            }
        }
        for (i = 0; i < Ask->Count; i++) {
            RdcuIsoPacketAt(&p, Ask->Interval, i, &f, &u);
            if (!IsoBefore(f, u, lead, Ask->NowUf)) {
                break;
            }
        }
        if (i == Ask->Count) {
            return RDCU_ISOP_E_FRAME;
        }
        p.Late = i;
    } else {
        return RDCU_ISOP_E_PARAM;
    }
    RdcuIsoPacketAt(&p, Ask->Interval, Ask->Count - 1, &f, &u);
    /* the span is a position too: Span frames on at now's microframe */
    if (Ask->Span != 0 && IsoBefore(Ask->Now + Ask->Span, Ask->NowUf, f, u)) {
        return Ask->Policy == RDCU_ISOP_ASAP ? RDCU_ISOP_E_BUSY : RDCU_ISOP_E_FRAME;
    }
    RdcuIsoPacketAt(&p, Ask->Interval, Ask->Count, &p.NextFrame, &p.NextUf);
    *Plan = p;
    return RDCU_ISOP_OK;
}
