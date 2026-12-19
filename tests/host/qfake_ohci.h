/* Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng. */

/* Model one general ED on the bulk list. Set Ed and Map first. Command
   observes HcCommandStatus writes. Pass takes at most limit steps across
   the whole ED, with one packet per OUT step. EdPass also serves a
   periodic ED without the bulk latch. Done hands off the current LIFO list for publication to the HCCA. Inject a nonzero Condition (CC)
   and Remaining bytes on the next TD for an error or short IN packet.
   All operations are driven synchronously by the host test.
   OHCI 1.0a, General TD and ED formats, HcCommandStatus and HCCA. */
#ifndef QFAKE_OHCI_H
#define QFAKE_OHCI_H
#include "rdcuhost.h"

typedef struct {
    volatile RDCU_U32 *Ed;
    volatile RDCU_U32 *(*Map)(void *, RDCU_U32);
    void *Context;
    int BulkFilled;
    RDCU_U32 DoneHead;
    RDCU_U32 Condition;
    RDCU_U32 Remaining;
} QFAKE_OHCI;

static __inline void QfakeOhciCommand(QFAKE_OHCI *o, RDCU_U32 status)
{
    if (status & 4)
        o->BulkFilled = 1;
}

static __inline RDCU_U32 QfakeOhciDone(QFAKE_OHCI *o)
{
    RDCU_U32 head = o->DoneHead;

    o->DoneHead = 0;
    return head;
}

static __inline unsigned QfakeOhciEdPass(QFAKE_OHCI *o, unsigned limit)
{
    volatile RDCU_U32 *ed = o->Ed;
    unsigned steps = 0;

    while (steps < limit && !(ed[0] & 0x4000) &&
           !(ed[2] & 1) && (ed[2] & ~15UL) != (ed[1] & ~15UL)) {
        RDCU_U32 address = ed[2] & ~15UL;
        volatile RDCU_U32 *td = o->Map(o->Context, address);
        RDCU_U32 mp = (ed[0] >> 16) & 0x7ff;
        RDCU_U32 dir, cbp, end, first, bytes, cc, packets, carry, toggle;

        if (!td)
            break;
        dir = (ed[0] >> 11) & 3;
        if (!dir)
            dir = (td[0] >> 19) & 3;
        ++steps;
        cbp = td[1];
        end = td[3];
        first = 4096 - (cbp & 4095);
        bytes = 0;
        if (cbp)
            bytes = ((cbp ^ end) & ~4095UL) ? first + (end & 4095) + 1 : end - cbp + 1;
        toggle = (td[0] >> 24) & 3;
        carry = (toggle & 2) ? (toggle & 1) : ((ed[2] >> 1) & 1);
        if (dir == 1 && mp && bytes > mp && !o->Condition) {
            td[1] = mp < first ? cbp + mp : (end & ~4095UL) + mp - first;
            carry ^= 1;
            td[0] = (td[0] & ~0x03000000UL) | ((2 | carry) << 24);
            ed[2] = address | (carry << 1);
            continue;
        }
        cc = o->Condition;
        if (cc == 9 && (td[0] & 0x40000))
            cc = 0;
        if (o->Condition == 9 || !cc) {
            packets = mp ? (bytes - o->Remaining) / mp : 0;
            if (o->Condition == 9 || !bytes || (mp && bytes % mp))
                ++packets;
            carry ^= packets & 1;
        }
        ed[2] = (td[2] & ~15UL) | (carry << 1) | (cc != 0);
        td[0] = (td[0] & 0x0fffffffUL) | (cc << 28);
        if (!o->Remaining)
            td[1] = 0;
        else if (o->Remaining > (end & 4095) + 1)
            td[1] = cbp + bytes - o->Remaining;
        else
            td[1] = end - o->Remaining + 1;
        td[2] = o->DoneHead;
        o->DoneHead = address;
        o->Condition = 0;
        o->Remaining = 0;
    }
    return steps;
}

static __inline unsigned QfakeOhciPass(QFAKE_OHCI *o, unsigned limit)
{
    unsigned steps;

    if (!o->BulkFilled)
        return 0;
    steps = QfakeOhciEdPass(o, limit);
    if (limit && !steps)
        o->BulkFilled = 0;
    return steps;
}
#endif
