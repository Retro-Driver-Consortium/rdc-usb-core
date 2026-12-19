/* Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng. */

/* Single scheduled UHCI QH. Map resolves a TD bus address to its words.
   Set Qh, Map and Linked before use. Fetch, Status and Element split a
   transaction at both controller writes. Element returns true for a
   depth-first link, allowing another transaction on this visit. Fetch
   refuses an unlinked QH, but a fetched TD can still write back. Visit
   runs successful full packets with a caller-supplied transaction bound.
   All operations are driven synchronously by the host test.
   UHCI 1.1, sections 3.2.2 and 3.3. */
#ifndef QFAKE_UHCI_H
#define QFAKE_UHCI_H
#include "rdcuhost.h"

typedef struct {
    volatile RDCU_U32 *Qh;
    volatile RDCU_U32 *(*Map)(void *, RDCU_U32);
    void *Context;
    int Linked;
    volatile RDCU_U32 *Fetched;
    RDCU_U32 Link;
    int Advance;
} QFAKE_UHCI;

static __inline int QfakeUhciFetch(QFAKE_UHCI *u)
{
    volatile RDCU_U32 *td;
    RDCU_U32 link = u->Qh[1];

    if (!u->Linked || u->Fetched || (link & 3))
        return 0;
    td = u->Map(u->Context, link & ~15UL);
    if (!td || !(td[1] & 0x00800000UL))
        return 0;
    u->Fetched = td;
    u->Link = td[0];
    u->Advance = 0;
    return 1;
}

static __inline void QfakeUhciStatus(QFAKE_UHCI *u, RDCU_U32 bytes, RDCU_U32 errors)
{
    volatile RDCU_U32 *td = u->Fetched;
    RDCU_U32 status = td[1];
    RDCU_U32 token = td[2];
    RDCU_U32 requested = (((token >> 21) + 1) & 0x7ff);

    td[1] = (status & ~0x00ff07ffUL) | ((bytes - 1) & 0x7ff) | errors;
    u->Advance = !errors &&
                 !((status & 0x20000000UL) && (token & 0xff) == 0x69 && bytes < requested);
}

static __inline int QfakeUhciElement(QFAKE_UHCI *u)
{
    int depth = 0;

    if (u->Fetched && u->Advance) {
        u->Qh[1] = u->Link;
        depth = (u->Link & 7) == 4;
    }
    u->Fetched = 0;
    return depth;
}

static __inline unsigned QfakeUhciVisit(QFAKE_UHCI *u, unsigned limit)
{
    unsigned count = 0;

    while (count < limit && QfakeUhciFetch(u)) {
        QfakeUhciStatus(u, ((u->Fetched[2] >> 21) + 1) & 0x7ff, 0);
        ++count;
        if (!QfakeUhciElement(u))
            break;
    }
    return count;
}
#endif
