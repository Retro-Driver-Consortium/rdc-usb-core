/*
 * rdcuiso.h - the shared layer's pure part of the isochronous slice
 * (design record 0063, section 7): the frame axis of section 4.1 and the
 * placement of a transfer's packets of section 4.4, defined by
 * src/common/rdcuiso.c. Private to the cores, as rdcucore.h is; it sits in
 * src/include so that every build that compiles src/common finds it. A
 * host includes none of it.
 *
 * Pure: no service is called, no state is kept here, nothing waits. The
 * caller's lock guards what it gives (a core's controller lock for its
 * axis and its pipe's position). It includes rdcutypes.h alone (written so
 * that the interim seam's build and the contract's both took it, until the
 * seam's end, record 0056, step 11); its answers are codes of its own,
 * which the caller maps to the shared layer's or the contract's.
 *
 * Context: any; no lock taken. Never waits.
 *
 * C89, ASCII.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef RDCUISO_H
#define RDCUISO_H

#include "rdcutypes.h"

/* ---- The frame axis (record 0063, section 4.1) -------------------- */

/* One controller's axis. Frame: the last answer. Raw: the counter's frame
   bits at the last reading, while Running. Ms: the host's clock at that
   reading (RdcuSvcClockMs, or the seam's own millisecond clock), while
   Running. Running: nonzero when the last answer came from a reading of a
   running counter. Zeroed by RdcuIsoAxisInit; the caller never writes
   it. */
typedef struct RdcuIsoAxis {
    ULONG   Frame;
    ULONG   Raw;
    ULONG   Ms;
    ULONG   Running;
} RDCU_ISO_AXIS;

/* Frame 0, not running. Once, when the controller's state is made: an
   axis is never set back, so that it never goes back across a start, a
   suspend or a reset. */
void    RdcuIsoAxisInit(RDCU_ISO_AXIS *Axis);

/* A reading of a running counter: Raw its frame bits (more bits are
   masked off), Mask the frame bits' mask (0x7FF for an 11-bit frame
   counter, 0xFFFF for OHCI's 16 bits; one less than a power of two, at
   least 3), Ms the host's clock now. Returns the frame: the first reading
   after RdcuIsoAxisInit or RdcuIsoAxisIdle moves forward to the next
   value whose low bits are Raw (rule 4); a reading less than half a lap
   after the one before advances by the counter's delta (rule 2); one half
   a lap or more after it, by the clock, advances by the elapsed time set
   to the nearest value whose low bits are Raw (rule 5). Never goes back. */
ULONG   RdcuIsoAxisRead(RDCU_ISO_AXIS *Axis, ULONG Raw, ULONG Mask, ULONG Ms);

/* An answer with no reading (the counter does not run): one more than the
   last answer (rule 3); the next reading moves forward by rule 4. */
ULONG   RdcuIsoAxisIdle(RDCU_ISO_AXIS *Axis);

/* ---- The placement (record 0063, section 4.4) --------------------- */

/* The start policies, the values of the contract's RDCU_ISO_ASAP and
   RDCU_ISO_AT_FRAME. */
#define RDCU_ISOP_ASAP          0UL
#define RDCU_ISOP_AT_FRAME      1UL

/* RdcuIsoPlace's answers. */
#define RDCU_ISOP_OK            0
#define RDCU_ISOP_E_FRAME       1   /* the contract's RDCU_E_FRAME */
#define RDCU_ISOP_E_BUSY        2   /* RDCU_E_BUSY: the pipe's queue reaches its span */
#define RDCU_ISOP_E_PARAM       3   /* RDCU_E_PARAM */

/* What the placement is asked. Policy: RDCU_ISOP_*. StartFrame: for
   RDCU_ISOP_AT_FRAME. Count: the packets, 1 to 4,096. Interval: the
   microframes between two packets, a power of two (1 to 2^18). Now and
   NowUf: the axis's frame at the submit and the microframe of the same
   reading where the controller counts microframes (EHCI), else 0. Lead,
   Restart, Ahead, Behind, Span: the pipe's figures in frames (record
   0063, section 5), each below 2^30; Restart the restart lead of an ASAP
   stream, Span 0 for no bound. Now + n frames is the position n frames
   on at NowUf, so that a lead is counted in microframes where the
   controller counts them. Started: nonzero when the pipe has queued a
   packet since it was opened (or reset), NextFrame and NextUf then the
   position after its last packet queued. */
typedef struct RdcuIsoAsk {
    ULONG   Policy;
    ULONG   StartFrame;
    ULONG   Count;
    ULONG   Interval;
    ULONG   Now;
    ULONG   NowUf;
    ULONG   Lead;
    ULONG   Restart;
    ULONG   Ahead;
    ULONG   Behind;
    ULONG   Span;
    ULONG   Started;
    ULONG   NextFrame;
    ULONG   NextUf;
} RDCU_ISO_ASK;

/* The answer, written only on RDCU_ISOP_OK. Frame and Uf: packet 0's
   frame and microframe (0 to 7). Late: the leading packets not to send,
   each answered RDCU_E_FRAME (an RDCU_ISOP_AT_FRAME transfer's alone).
   Restarted: an ASAP transfer started again after its pipe's stream ran
   dry (a pipe that had started). NextFrame and NextUf: the position after
   the last packet, the pipe's next. */
typedef struct RdcuIsoPlan {
    ULONG   Frame;
    ULONG   Uf;
    ULONG   Late;
    ULONG   Restarted;
    ULONG   NextFrame;
    ULONG   NextUf;
} RDCU_ISO_PLAN;

/* Places a transfer by record 0063's section 4.4, the rules of the UHCI,
   OHCI and EHCI cores (the xHCI core applies its window alone). An ASAP
   transfer continues at the pipe's next position while that is not before
   Now + Lead, else starts at Now + Restart rounded up to the interval's
   boundary, at most a frame (Restarted set when the pipe had started). An
   RDCU_ISOP_AT_FRAME transfer starts at microframe 0 of StartFrame; its
   leading packets whose positions are before Now + Lead are Late.
   RDCU_ISOP_OK with *Plan written; RDCU_ISOP_E_FRAME (an RDCU_ISOP_AT_FRAME
   transfer whose start is after Now + Ahead or before Now - Behind, whose
   last packet's position is after Now + Span, whose every packet is late,
   or which starts before the pipe's next position while the pipe's last
   packet queued, one Interval before that position, is at or after Now +
   Lead), RDCU_ISOP_E_BUSY (an ASAP transfer whose last packet's position
   is after Now + Span), RDCU_ISOP_E_PARAM (a policy not
   listed, a Count of 0 or above 4,096, an Interval of 0, above 2^18 or not
   a power of two, a figure of 2^30 or more, a NowUf above 7), *Plan not
   written. */
int     RdcuIsoPlace(const RDCU_ISO_ASK *Ask, RDCU_ISO_PLAN *Plan);

/* Packet Index's frame and microframe under Plan, Interval as asked;
   Index Count gives the position after the last packet. */
void    RdcuIsoPacketAt(const RDCU_ISO_PLAN *Plan, ULONG Interval, ULONG Index,
                        ULONG *Frame, ULONG *Uf);

#endif /* RDCUISO_H */
