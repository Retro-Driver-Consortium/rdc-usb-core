/*
 * usb4_alone.c - a compile-only check of the connection manager's header
 * of the ring interrupt word, src/usb4/cm_rirqw.h (design record 0051,
 * section 3), as tier A's cm_rirq.h includes it: after the base types, with
 * no operating system header, twice. Nothing is linked or run.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "rdcutypes.h"
#include "cm_rirqw.h"
#include "cm_rirqw.h"

ULONG Usb4AloneWord(ULONG Why, ULONG Kind)
{
    ULONG w;

    w = CM_Q_IRQ_PRESENT | ((Why & 0xFFUL) << 8) | (Kind & 0xFFUL);
    if (CM_Q_IRQ_WHY(w) == CM_Q_IRQ_WHY_TEARDOWN && CM_Q_IRQ_KIND(w) == 0UL) {
        w |= CM_Q_IRQ_IS_IRQ;
    }
    return w + CM_Q_IRQ_NUMBER(w);
}
