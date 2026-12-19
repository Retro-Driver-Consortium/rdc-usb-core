/* Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng. */

/* Model a QH and its qTD overlay. Set Qh, Map and Linked first. Fetch
   caches the next qTD, Progress consumes bytes without a memory write,
   and Retire writes the token back and selects the short path if asked.
   Inactive-copy optionally caches an inactive qTD. Halted-writeback
   optionally writes that stale halted overlay over an activated qTD.
   Ring observes an async advance doorbell. Advance consumes it only
   after the QH leaves the schedule, unless the test suppresses the ack.
   All operations are driven synchronously by the host test.
   EHCI 1.0, sections 3.5, 3.6 and 4.8. */
#ifndef QFAKE_EHCI_H
#define QFAKE_EHCI_H
#include "rdcuhost.h"

#define QFAKE_EHCI_INACTIVE_COPY     1
#define QFAKE_EHCI_HALTED_WRITEBACK 2

typedef struct {
    volatile RDCU_U32 *Qh;
    volatile RDCU_U32 *(*Map)(void *, RDCU_U32);
    void *Context;
    int Linked;
    unsigned Quirks;
    int CopiedInactive;
    int Doorbell;
    int SuppressAck;
} QFAKE_EHCI;

static __inline int QfakeEhciFetch(QFAKE_EHCI *e)
{
    volatile RDCU_U32 *qh = e->Qh;
    volatile RDCU_U32 *td;
    unsigned i;
    RDCU_U32 toggle = qh[6] & 0x80000000UL;

    if (!e->Linked)
        return 0;
    if (qh[6] & 0x40) {
        if (e->CopiedInactive && (e->Quirks & QFAKE_EHCI_HALTED_WRITEBACK)) {
            td = e->Map(e->Context, qh[3] & ~31UL);
            if (td && (td[2] & 0x80))
                td[2] = 0x40;
        }
        return 0;
    }
    if (qh[6] & 0x80)
        return 0;
    if (qh[4] & 1)
        return 0;
    td = e->Map(e->Context, qh[4] & ~31UL);
    if (!td || (!(td[2] & 0x80) && !(e->Quirks & QFAKE_EHCI_INACTIVE_COPY)))
        return 0;
    e->CopiedInactive = !(td[2] & 0x80);
    qh[3] = qh[4] & ~31UL;
    for (i = 0; i < 8; ++i)
        qh[4 + i] = td[i];
    if (!(qh[1] & 0x4000))
        qh[6] = (qh[6] & 0x7fffffffUL) | toggle;
    return 1;
}

static __inline RDCU_U32 QfakeEhciProgress(QFAKE_EHCI *e, RDCU_U32 bytes)
{
    RDCU_U32 token = e->Qh[6];
    RDCU_U32 left = (token >> 16) & 0x7fff;

    if (!e->Linked || !(token & 0x80))
        return 0;
    if (bytes > left)
        bytes = left;
    e->Qh[6] = (token & ~0x7fff0000UL) | ((left - bytes) << 16);
    return bytes;
}

static __inline void QfakeEhciRetire(QFAKE_EHCI *e, int short_packet, RDCU_U32 status)
{
    volatile RDCU_U32 *qh = e->Qh;
    volatile RDCU_U32 *td = e->Map(e->Context, qh[3] & ~31UL);

    qh[6] = (qh[6] & ~0xffUL) | status;
    if (td)
        td[2] = qh[6];
    /* EHCI 1.0 section 4.10.2: a terminated Alternate Next leaves Next in use. */
    if (short_packet && !(status & 0x40) && !(qh[5] & 1))
        qh[4] = qh[5];
}

static __inline void QfakeEhciRing(QFAKE_EHCI *e)
{
    e->Doorbell = 1;
}

static __inline int QfakeEhciAdvance(QFAKE_EHCI *e)
{
    if (!e->Doorbell || e->Linked || e->SuppressAck)
        return 0;
    e->Doorbell = 0;
    return 1;
}
#endif
