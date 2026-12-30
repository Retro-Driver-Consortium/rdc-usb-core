/*
 * usbsched.c - the periodic schedule's shape shared by the UHCI, OHCI and
 * EHCI cores (design record 0021): the polling period of an interrupt
 * endpoint from its bInterval, the static tree of 63 periodic heads with
 * 32 leaves that each core builds, and the choice of the node (and, for
 * EHCI, the microframes) an endpoint is linked under.
 *
 * The tree. Node (P, k), P a period of 1, 2, 4, 8, 16 or 32 frames and k
 * its phase, 0 to P - 1, is node P - 1 + k: node 0 the one of period 1,
 * nodes 31 to 62 the leaves. Node (P, k) is reached in the frames f with
 * f mod P = k: frame list entry f (UHCI, EHCI) or HCCA entry f (OHCI)
 * points at leaf (32, f mod 32), and each node links on to its parent
 * (P/2, k mod P/2), whose frames hold its own; node 0 links on to what
 * follows the periodic part of the schedule. It is the structure of OHCI
 * 1.0a, section 5.2.7.2 (Figures 5-4 and 5-5: 32 HCCA heads, 63 static
 * EDs) and of EHCI 1.0, section 4.6 (Figure 4-8: longer poll rates nearer
 * the frame list, the poll rate of one last). 32 ms is the longest period
 * on all three controllers (record 0021, question 2): USB 2.0, section
 * 5.7.4 lets the host poll more often than an endpoint asks.
 *
 * The load. A core keeps a table of 32 frame slots (UHCI, OHCI) or 32 x 8
 * microframe slots (EHCI, slot s * 8 + u for microframe u of frame slot
 * s), and each placed endpoint's bus time in nanoseconds is added to every
 * slot it is polled in (record 0022): UsbSchedBusTime gives the time from
 * USB 2.0, section 5.11.3, and UsbSchedPlace refuses, USB_ERR_NOBW, an
 * endpoint that fits under its limit in no placement (90% of a frame at
 * full and low speed, 80% of a microframe at high speed; USB 2.0, section
 * 5.7.4). An EHCI core keeps beside it, for each transaction translator
 * (one per hub, the single-TT operation of record 0022, question 5, unless
 * the hub class selected a hub's multiple-TT setting, and then one for each
 * port of that hub, record 0046), the full-speed time of each frame slot and the best-case full-speed bytes of each bus
 * microframe (USB 2.0, section 11.18.1), against which UsbSchedPlaceSplit
 * places a split endpoint's start-split and complete-splits. Nothing
 * placed is ever moved (record 0022, question 6).
 *
 * Pure functions on what the caller passes: no lock, no service of the
 * host, any context; a caller serializes its own table.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "usbnt.h"

/*
 * The polling period of an interrupt endpoint in microframes, from its
 * bInterval as USB 2.0, section 9.6.6 defines it. Full and low speed: 1 to
 * 255 frames, 0 read as 1; the largest power of two not above it, at most
 * 32 frames. High speed (and SuperSpeed's same encoding): 2^(bInterval-1)
 * microframes, bInterval read within 1 to 16, at most 256 microframes (32
 * frames). Never longer than the endpoint asks. Any context.
 */
ULONG UsbSchedPeriod(UCHAR Speed, UCHAR Interval)
{
    ULONG b = Interval;
    ULONG p;

    if (b < 1) {
        b = 1;
    }
    if (Speed == USB_SPEED_HIGH || Speed == USB_SPEED_SUPER) {
        if (b > 16) {
            b = 16;
        }
        p = 1UL << (b - 1);
        return (p > USB_SCHED_FRAMES * 8) ? USB_SCHED_FRAMES * 8 : p;
    }
    p = 1;
    while (p * 2 <= b && p * 2 <= USB_SCHED_FRAMES) {
        p *= 2;
    }
    return p * 8;
}

/* the period in frames of node Node */
static ULONG NodePeriod(ULONG Node)
{
    ULONG p = 1;

    while (p * 2 <= Node + 1) {
        p *= 2;
    }
    return p;
}

/*
 * The node a node of the tree links on to: (P/2, k mod P/2) for node (P,
 * k). Node 0, the period of one frame, has none: USB_SCHED_NODES. Any
 * context.
 */
ULONG UsbSchedParent(ULONG Node)
{
    ULONG p;
    ULONG k;

    if (Node == 0 || Node >= USB_SCHED_NODES) {
        return USB_SCHED_NODES;
    }
    p = NodePeriod(Node);
    k = Node + 1 - p;
    p /= 2;
    return p - 1 + (k & (p - 1));
}

/* the leaf frame list entry Frame points at: (32, Frame mod 32). Any context. */
ULONG UsbSchedLeaf(ULONG Frame)
{
    return USB_SCHED_FRAMES - 1 + (Frame & (USB_SCHED_FRAMES - 1));
}

/* the heaviest slot the placement (frame period P, phase K, microframes
   Mask) reaches */
static ULONG Cost(const ULONG *Load, ULONG Uframes, ULONG P, ULONG K, ULONG Mask)
{
    ULONG worst = 0;
    ULONG s;
    ULONG u;

    for (s = K; s < USB_SCHED_FRAMES; s += P) {
        for (u = 0; u < Uframes; u++) {
            if ((Mask & (1UL << u)) && Load[s * Uframes + u] > worst) {
                worst = Load[s * Uframes + u];
            }
        }
    }
    return worst;
}

static void Charge(ULONG *Load, ULONG Uframes, ULONG P, ULONG K, ULONG Mask, ULONG Weight, BOOLEAN Add)
{
    ULONG s;
    ULONG u;

    for (s = K; s < USB_SCHED_FRAMES; s += P) {
        for (u = 0; u < Uframes; u++) {
            if (Mask & (1UL << u)) {
                ULONG *l = &Load[s * Uframes + u];
                if (Add) {
                    *l += Weight;
                } else {
                    *l = (*l >= Weight) ? *l - Weight : 0;
                }
            }
        }
    }
}

/*
 * Places an interrupt endpoint of Period microframes (UsbSchedPeriod) on
 * the tree and charges Load, the core's table of 32 x Uframes slots
 * (Uframes 1 for UHCI and OHCI, 8 for EHCI), with Weight in every slot it
 * is polled in. Answers the node in *Node and the microframes of each of
 * its frames in *Smask (EHCI 1.0, section 3.6.2, the queue head's S-mask;
 * 01h where Uframes is 1).
 *
 * A period of 8 microframes or more takes the node of its period in frames
 * and one microframe, phase k (0 to P - 1) and microframe u among those
 * Allowed (a bit per microframe) chosen together. Below 8, with Uframes 8,
 * node 0 and every frame: an S-mask of FFh (1 microframe), 55h shifted by
 * its phase 0 or 1 (2), or 11h shifted by its phase 0 to 3 (4), the phase
 * among those Allowed (record 0021, section 3). The choice is the one whose
 * heaviest slot is lightest, the lowest phase, then the lowest microframe,
 * on a tie (record 0021, section 4.1). It fits when that slot plus Weight
 * is within Limit (USB_SCHED_FS_LIMIT or USB_SCHED_HS_LIMIT; record 0022,
 * section 3.1); USB_SCHED_NO_LIMIT places it whatever the load, as a hub's
 * status endpoint is (record 0022, section 4).
 *
 * USB_OK; USB_ERR_NOBW, nothing charged, when it fits in no placement;
 * USB_ERR_PARAM for a table shape or period it cannot place, or no
 * microframe allowed. Any context; the caller serializes its table.
 */
int UsbSchedPlace(ULONG *Load, ULONG Uframes, ULONG Period, ULONG Allowed, ULONG Weight, ULONG Limit,
                  UCHAR *Node, UCHAR *Smask)
{
    ULONG p;
    ULONG k;
    ULONG u;
    ULONG best = 0;
    ULONG bestK = 0;
    ULONG bestMask = 0;
    BOOLEAN found = FALSE;

    if (Load == NULL || (Uframes != 1 && Uframes != 8) || Period == 0) {
        return USB_ERR_PARAM;
    }
    if (Uframes == 1) {
        Allowed = 1;
        if (Period < 8) {
            Period = 8;
        }
    }
    Allowed &= (1UL << Uframes) - 1;
    if (Period < 8) {
        ULONG pattern;
        ULONG phases;
        switch (Period) {
        case 1:  pattern = 0xFF; phases = 1; break;
        case 2:  pattern = 0x55; phases = 2; break;
        case 4:  pattern = 0x11; phases = 4; break;
        default: return USB_ERR_PARAM;
        }
        for (u = 0; u < phases; u++) {
            ULONG c;
            if (!(Allowed & (1UL << u))) {
                continue;
            }
            c = Cost(Load, Uframes, 1, 0, pattern << u);
            if (!found || c < best) {
                found = TRUE;
                best = c;
                bestMask = pattern << u;
            }
        }
        p = 1;
    } else {
        p = Period / 8;
        if (p > USB_SCHED_FRAMES) {
            p = USB_SCHED_FRAMES;
        }
        if (p & (p - 1)) {
            return USB_ERR_PARAM;
        }
        for (k = 0; k < p; k++) {
            for (u = 0; u < Uframes; u++) {
                ULONG c;
                if (!(Allowed & (1UL << u))) {
                    continue;
                }
                c = Cost(Load, Uframes, p, k, 1UL << u);
                if (!found || c < best) {
                    found = TRUE;
                    best = c;
                    bestK = k;
                    bestMask = 1UL << u;
                }
            }
        }
    }
    if (!found) {
        return USB_ERR_PARAM;
    }
    if (Weight > Limit || best > Limit - Weight) {
        return USB_ERR_NOBW;
    }
    Charge(Load, Uframes, p, bestK, bestMask, Weight, TRUE);
    *Node = (UCHAR)(p - 1 + bestK);
    *Smask = (UCHAR)bestMask;
    return USB_OK;
}

/*
 * Takes back what UsbSchedPlace charged for a placement at Node with Smask
 * and Weight, at the endpoint's close. Any context; the caller serializes
 * its table.
 */
void UsbSchedFree(ULONG *Load, ULONG Uframes, ULONG Node, ULONG Smask, ULONG Weight)
{
    ULONG p;

    if (Load == NULL || (Uframes != 1 && Uframes != 8) || Node >= USB_SCHED_NODES) {
        return;
    }
    p = NodePeriod(Node);
    Charge(Load, Uframes, p, Node + 1 - p, (Uframes == 1) ? 1 : Smask, Weight, FALSE);
}

/*
 * The bus time of one transaction in nanoseconds, by the formulas of USB
 * 2.0, section 5.11.3: Speed (USB_SPEED_HIGH, _FULL or _LOW), Iso for an
 * isochronous transaction (no handshake), DirIn its direction, Bytes its
 * data payload (MaxPacket), HostDelay the controller's Host_Delay term,
 * which the specification leaves to the implementation (record 0022,
 * question 4: a figure per controller type stated in that core). Stuff
 * takes the worst-case bit stuffing of the formulas, BitStuffTime(n) =
 * 7/6 * 8 * n bit times; without it the bits are 8 * n, the "no bit
 * stuffing" of the best-case full-speed budget (section 11.18.1). Low speed
 * carries two Hub_LS_Setup terms (USB_SCHED_HUB_LS_SETUP, the
 * specification's minimum of four full-speed bit times) and is given as
 * the time it takes on the bus, the full-speed-equivalent time that a
 * frame or a translator is charged (record 0022, section 2.4). Rounded up
 * to the nanosecond, so as not to over-admit. Any context.
 *
 * Worked in picoseconds: Floor(3.167 + BitStuffTime(n)) is
 * (9,501 + 28,000 n) / 3,000 with stuffing (3.167 + 28 n / 3, times
 * 3,000), (3,167 + 8,000 n) / 1,000 without; then high speed (55 * 8, or
 * 38 * 8 isochronous, plus those bits) * 2,083 ps; full speed 9,107,000
 * (isochronous IN 7,268,000, OUT 6,265,000) plus the bits * 83,540 ps; low
 * speed IN 64,060,000 plus the bits * 676,670 ps, OUT 64,107,000 plus the
 * bits * 667,000 ps. Bytes are capped at 3,072 (three high-speed packets
 * of 1,024) and, at low speed, at 64, so that no product passes 32 bits.
 */
ULONG UsbSchedBusTime(UCHAR Speed, BOOLEAN Iso, BOOLEAN DirIn, ULONG Bytes, ULONG HostDelay, BOOLEAN Stuff)
{
    ULONG bits;
    ULONG ps;

    if (Bytes > 3072) {
        Bytes = 3072;
    }
    if (Speed == USB_SPEED_LOW && Bytes > 64) {
        Bytes = 64;
    }
    bits = Stuff ? (9501UL + 28000UL * Bytes) / 3000UL : (3167UL + 8000UL * Bytes) / 1000UL;
    switch (Speed) {
    case USB_SPEED_HIGH:
        ps = ((Iso ? 38UL : 55UL) * 8 + bits) * 2083UL;
        break;
    case USB_SPEED_LOW:
        ps = (DirIn ? 64060000UL + 676670UL * bits : 64107000UL + 667000UL * bits) +
             2 * USB_SCHED_HUB_LS_SETUP * 1000UL;
        break;
    default:
        ps = (Iso ? (DirIn ? 7268000UL : 6265000UL) : 9107000UL) + 83540UL * bits;
        break;
    }
    return (ps + 999) / 1000 + HostDelay;
}

/*
 * The high-speed time of one split transaction (a start-split or a
 * complete-split) carrying Bytes of data: the high-speed transaction of
 * section 5.11.3 (Iso: no handshake) plus the split token and the
 * host-to-host gap before the token, 76 + 88 bit times (EHCI 1.0, section
 * 4.4.1.1, Table 4-5), 342 ns. Any context.
 */
ULONG UsbSchedSplitTime(BOOLEAN Iso, ULONG Bytes, ULONG HostDelay)
{
    return UsbSchedBusTime(USB_SPEED_HIGH, Iso, FALSE, Bytes, HostDelay, TRUE) + 342;
}

/* a translator's best-case budget of full-speed bytes in each bus
   microframe Y0 to Y7: 188, the last two 29 and 0, 1,157 in all (USB 2.0,
   section 11.18.1, Figure 11-60) */
static const USHORT TtCap[8] = { 188, 188, 188, 188, 188, 188, 29, 0 };

/* Whether a split placement fits in frame slot Slot (Add 0), or its charge
   added there (Add 1) or taken back (Add -1): the high-speed time of each
   start-split and complete-split in the microframes of their masks, the
   translator's frame time, and its bytes from bus microframe Start on, at
   most 188 a microframe (First in the first, when it is not 0), in as many
   microframes as they need (record 0022, sections 2.3, 2.4 and 3.3; record
   0126) */
static BOOLEAN SplitSlot(ULONG *Load, ULONG *TtTime, USHORT *TtBytes, const USB_SPLIT *S, ULONG Slot,
                         int Add)
{
    ULONG u;
    ULONG rem = S->FsBytes;

    for (u = 0; u < 8; u++) {
        ULONG t = ((S->Smask & (1UL << u)) ? S->SsTime : 0) + ((S->Cmask & (1UL << u)) ? S->CsTime : 0);
        ULONG *l = &Load[Slot * 8 + u];
        if (t == 0) {
            continue;
        }
        if (Add > 0) {
            *l += t;
        } else if (Add < 0) {
            *l = (*l >= t) ? *l - t : 0;
        } else if (*l > USB_SCHED_HS_LIMIT || t > USB_SCHED_HS_LIMIT - *l) {
            return FALSE;
        }
    }
    if (Add > 0) {
        TtTime[Slot] += S->FsTime;
    } else if (Add < 0) {
        TtTime[Slot] = (TtTime[Slot] >= S->FsTime) ? TtTime[Slot] - S->FsTime : 0;
    } else if (TtTime[Slot] > USB_SCHED_FS_LIMIT || S->FsTime > USB_SCHED_FS_LIMIT - TtTime[Slot]) {
        return FALSE;
    }
    for (u = S->Start; rem > 0 && u < 8; u++) {
        ULONG room = (u == S->Start && S->First != 0) ? S->First : 188;
        ULONG c = (rem > room) ? room : rem;
        USHORT *b = &TtBytes[Slot * 8 + u];
        if (Add > 0) {
            *b = (USHORT)(*b + c);
        } else if (Add < 0) {
            *b = (USHORT)((*b >= c) ? *b - c : 0);
        } else if ((ULONG)*b + c > TtCap[u]) {
            return FALSE;
        }
        rem -= c;
    }
    return (BOOLEAN)(rem == 0 || Add != 0);
}

/*
 * The bytes a long isochronous endpoint at S's Start may put in that
 * microframe beside those already there (record 0126): First is set when
 * S's Share allows the microframe, and the C-mask grows by a microframe when
 * the shorter first piece makes one piece more. FALSE when it may not or
 * cannot. An endpoint that needs no more than there is, or finds the
 * microframe empty, is left as it is. Any context.
 */
static BOOLEAN ShareFirst(const USHORT *TtBytes, USB_SPLIT *S)
{
    ULONG u = S->Start;
    ULONG room = 188;
    ULONG want = (S->FsBytes > 188) ? 188 : S->FsBytes;
    ULONG s;

    S->First = 0;
    for (s = 0; s < USB_SCHED_FRAMES; s++) {
        ULONG used = TtBytes[s * 8 + u];
        ULONG left = (used < TtCap[u]) ? TtCap[u] - used : 0;
        if (left < room) {
            room = left;
        }
    }
    if (room >= want || TtCap[u] < 188 || S->FsBytes <= 188) {
        return TRUE;
    }
    if (room == 0 || (S->Share & (1UL << u)) == 0) {
        return FALSE;
    }
    S->First = (USHORT)room;
    if (S->Cmask != 0 && (S->FsBytes - room + 187) / 188 + 1 > (S->FsBytes + 187) / 188) {
        if (S->Cmask & 0x80) {
            return FALSE;
        }
        S->Cmask = (UCHAR)(S->Cmask | (S->Cmask << 1));
    }
    return TRUE;
}

/*
 * Places a full- or low-speed endpoint behind a transaction translator on
 * an EHCI core's microframe table Load (32 x 8) and the translator's
 * tables TtTime (32 frame slots, full-speed ns) and TtBytes (32 x 8 bus
 * microframes, best-case bytes), and charges all three. S gives the
 * high-speed time of each start-split and complete-split and the
 * transaction's full-speed time and best-case bytes, and receives the node,
 * the S-mask and C-mask (EHCI 1.0, sections 3.4 and 3.6.2) and the bus
 * microframe its budget starts in.
 *
 * Period, the polling period in microframes (8 or more), places an
 * interrupt endpoint: the start-split in microframe Y of 0 to 3 of the
 * periodic schedule's frame and the complete-splits in Y + 2 to Y + 4
 * (C-mask 1Ch shifted by Y), so that all of them lie in one frame and no
 * FSTN is needed (EHCI 1.0, section 4.12.2.1: the complete-splits cross
 * the frame from a start-split in microframe 4 on). The schedule's frame
 * leads the bus's by one microframe (section 4.5), so the transaction is
 * budgeted from bus microframe Y, the one after the start-split's, and
 * the complete-splits fall in the three after it (USB 2.0, section
 * 11.18.4, rules 2b and 3b). Of the phases and the values of Y in which
 * every charge fits in every frame slot reached, the one with the most
 * bytes left in its first budgeted microframe; the lowest phase, then the
 * lowest Y, on a tie (record 0022, section 3.3).
 *
 * Period 0 places an isochronous endpoint, in every frame slot (record
 * 0022, question 3). S gives its masks and Start for the frame's first
 * microframe and receives those of a later one, all shifted together, in
 * which every charge fits (record 0126): the first such for an IN; for an
 * OUT, which alone can go late in the frame, the last from which its bytes
 * end by bus microframe Y5, then any other. There is no start-split past
 * microframe 6 of the schedule's frame (none in bus microframe Y6: USB
 * 2.0, section 11.18.4, rule 1) and no complete-split past microframe 7
 * (the next frame's would need the siTD's back pointer: EHCI 1.0, section
 * 4.12.3.3.2). Its submissions use the masks chosen; it is not moved
 * after.
 *
 * An isochronous endpoint of more than 188 bytes otherwise needs its first
 * microframe empty, so as to delay nothing there. In the microframes S's
 * Share names, whose other endpoints are all sent before it, it takes what
 * is left (First).
 *
 * S's Avoid names microframes the first start-split is not put in, an
 * interrupt endpoint's with Force neither (an isochronous one forced stays
 * where it was given): those in which its complete-splits would be out of order
 * with another endpoint's (record 0126), and those of a stream that shares
 * its first microframe. With Force the caller leaves microframe 3 out of
 * it, so that a place is always found, unless Clear refuses each.
 *
 * S's Clear, when given, is asked before a place is taken, and one it
 * answers FALSE for is passed over (record 0129), with Force too.
 *
 * Force places the endpoint where most bytes are left even when nothing
 * fits (a hub's status endpoint, record 0022, section 4).
 *
 * USB_OK; USB_ERR_NOBW, nothing charged, when nothing fits; USB_ERR_PARAM
 * for a missing table or a period below 8 that is not 0. Any context; the
 * caller serializes its tables.
 */
int UsbSchedPlaceSplit(ULONG *Load, ULONG *TtTime, USHORT *TtBytes, ULONG Period, BOOLEAN Force,
                       USB_SPLIT *S)
{
    ULONG p;
    ULONG k;
    ULONG y;
    ULONG s;
    LONG best = 0;
    ULONG bestK = 0;
    ULONG bestY = 0;
    BOOLEAN found = FALSE;
    BOOLEAN fits = FALSE;

    if (Load == NULL || TtTime == NULL || TtBytes == NULL || S == NULL || (Period != 0 && Period < 8)) {
        return USB_ERR_PARAM;
    }
    if (Period == 0) {
        USB_SPLIT given = *S;
        /* the last start of a stream whose bytes then end in Y5 */
        ULONG late = (given.FsBytes < 6 * 188) ? 6 - (given.FsBytes + 187) / 188 : 0;
        ULONG n;
        given.First = 0;
        for (n = 0; n < 8 && !fits; n++) {
            y = (given.Cmask == 0 && n <= late) ? late - n : n;
            if (y != 0 && (((ULONG)given.Smask << y) > 0x7F || ((ULONG)given.Cmask << y) > 0xFF)) {
                continue;
            }
            S->Smask = (UCHAR)(given.Smask << y);
            S->Cmask = (UCHAR)(given.Cmask << y);
            S->Start = (UCHAR)(given.Start + y);
            if (S->Avoid & (1UL << y)) {
                continue;
            }
            if (!ShareFirst(TtBytes, S)) {
                continue;
            }
            for (s = 0; s < USB_SCHED_FRAMES; s++) {
                if (!SplitSlot(Load, TtTime, TtBytes, S, s, 0)) {
                    break;
                }
            }
            S->Node = 0;
            fits = (BOOLEAN)(s == USB_SCHED_FRAMES && (S->Clear == NULL || S->Clear(S, S->ClearContext)));
        }
        if (!fits) {
            *S = given;
            if (!Force || S->Clear != NULL) {
                return USB_ERR_NOBW;
            }
        }
        for (s = 0; s < USB_SCHED_FRAMES; s++) {
            SplitSlot(Load, TtTime, TtBytes, S, s, 1);
        }
        S->Node = 0;
        return USB_OK;
    }
    S->First = 0;
    p = Period / 8;
    if (p > USB_SCHED_FRAMES) {
        p = USB_SCHED_FRAMES;
    }
    if (p & (p - 1)) {
        return USB_ERR_PARAM;
    }
    for (k = 0; k < p; k++) {
        for (y = 0; y < 4; y++) {
            BOOLEAN ok = TRUE;
            LONG room = 188;
            if (S->Avoid & (1UL << y)) {
                continue;
            }
            S->Smask = (UCHAR)(1U << y);
            S->Cmask = (UCHAR)(0x1CU << y);
            S->Start = (UCHAR)y;
            for (s = k; s < USB_SCHED_FRAMES; s += p) {
                LONG r = (LONG)TtCap[y] - (LONG)TtBytes[s * 8 + y];
                if (!SplitSlot(Load, TtTime, TtBytes, S, s, 0)) {
                    ok = FALSE;
                }
                if (r < room) {
                    room = r;
                }
            }
            /* one that fits before any that does not; among those, the
               most room */
            if ((ok && (!fits || room > best)) || (!ok && !fits && Force && (!found || room > best))) {
                S->Node = (UCHAR)(p - 1 + k);
                if (S->Clear != NULL && !S->Clear(S, S->ClearContext)) {
                    continue;
                }
                found = TRUE;
                fits = ok;
                best = room;
                bestK = k;
                bestY = y;
            }
        }
    }
    if (!found) {
        return USB_ERR_NOBW;
    }
    S->Smask = (UCHAR)(1U << bestY);
    S->Cmask = (UCHAR)(0x1CU << bestY);
    S->Start = (UCHAR)bestY;
    S->Node = (UCHAR)(p - 1 + bestK);
    for (s = bestK; s < USB_SCHED_FRAMES; s += p) {
        SplitSlot(Load, TtTime, TtBytes, S, s, 1);
    }
    return USB_OK;
}

/*
 * Takes back what UsbSchedPlaceSplit charged for S, at the endpoint's
 * close. Any context; the caller serializes its tables.
 */
void UsbSchedFreeSplit(ULONG *Load, ULONG *TtTime, USHORT *TtBytes, const USB_SPLIT *S)
{
    ULONG p;
    ULONG s;

    if (Load == NULL || TtTime == NULL || TtBytes == NULL || S == NULL || S->Node >= USB_SCHED_NODES) {
        return;
    }
    p = NodePeriod(S->Node);
    for (s = S->Node + 1 - p; s < USB_SCHED_FRAMES; s += p) {
        SplitSlot(Load, TtTime, TtBytes, S, s, -1);
    }
}

/*
 * One line for a periodic endpoint that did not fit (record 0022, section
 * 4): refused, or placed over the budget (Forced: a hub's status
 * endpoint, logged only then, so that every overcommit is in the log; its
 * charge stays, and endpoints opened after it are refused until time is
 * given back, record 0022, section 9), with the controller, the device and
 * the endpoint. Any context
 * but the interrupt handler's; no lock needed.
 */
void UsbSchedLogNoBw(const USB_PIPE *Pipe, BOOLEAN Forced)
{
    UsbLog(LOG_ERR, "%s: device %u endpoint %02x: no periodic bandwidth; %s\n", Pipe->Dev->Hc->Ops->Name,
           Pipe->Dev->Index, Pipe->Endpoint | (Pipe->DirIn ? 0x80 : 0),
           Forced ? "a hub's status endpoint, placed over the budget; periodic transfers in its frames may run late"
                  : "refused");
}
