/*
 * xhci_frameax.c - the lap's guard of the xHCI core's frame axis (design
 * record 0063, section 4.1, rule 5, and step 2x; xhci_frameax.h). Written
 * new.
 *
 * Why a guard: the published frame number advances by MFINDEX's masked
 * delta, which is exact only while two readings are less than a lap
 * (2,048 frames) apart. A host whose deferred runs stall for seconds, or a
 * health poll that does not run, leaves a gap the delta cannot see, and
 * the axis then falls a whole lap or more behind the controller. From half
 * a lap by the host's clock the clock's elapsed time is taken instead and
 * put back on the counter's frame bits, so no lap is lost and the low
 * eleven bits stay MFINDEX's (rule 2's congruence, which an isochronous
 * Frame ID needs).
 *
 * C89, ASCII. Calls nothing.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "xhci_frameax.h"

ULONG XhciFrameaxAdvance(ULONG published, ULONG frame, ULONG last,
                         ULONG elapsedMs)
{
    ULONG e;
    ULONG d;

    if (elapsedMs < XHCI_FRAMEAX_HALF_LAP) {
        return (frame - last) & XHCI_MFINDEX_FRAME_MASK;
    }
    e = (elapsedMs > XHCI_FRAMEAX_MAX_ELAPSED) ? XHCI_FRAMEAX_MAX_ELAPSED
                                               : elapsedMs;
    /* the distance forward from published + e to the next value whose low
       bits are frame: at most half a lap forward, else back to the one
       before; a tie forward. e is at least half a lap, so going back still
       leaves an advance of at least 1. */
    d = (frame - (published + e)) & XHCI_MFINDEX_FRAME_MASK;
    if (d <= XHCI_FRAMEAX_HALF_LAP) {
        return e + d;
    }
    return e - ((XHCI_MFINDEX_FRAME_MASK + 1UL) - d);
}
