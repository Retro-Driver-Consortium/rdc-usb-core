/*
 * xhci_frameax.h - the xHCI core's frame axis as the contract's isochronous
 * slice states it (design record 0063, section 4.1 and step 2x): the lap's
 * guard of rule 5 that every writer of the published frame number takes,
 * and the frame read with its microframe in one hold, which RdcuCtlFrame
 * and RdcuPipeIsoInfo answer from. Written new.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef XHCI_FRAMEAX_H
#define XHCI_FRAMEAX_H

#include "xhci_core.h"

/* Half a lap of MFINDEX's eleven frame bits, in frames and so in
   milliseconds; and the most one advance takes (record 0063, section 4.1,
   rule 5). */
#define XHCI_FRAMEAX_HALF_LAP       1024UL
#define XHCI_FRAMEAX_MAX_ELAPSED    0x40000000UL

/* The microframe answered where the counter could not be read (rdcuhost.h's
   RDCU_NO_MICROFRAME). */
#define XHCI_FRAMEAX_NO_MICROFRAME  0xFFFFFFFFUL

/*
 * The advance of the published frame number at a reading of MFINDEX's
 * frame bits `frame` (0 to 2047), the last reading `last` and the
 * published number `published`, `elapsedMs` milliseconds of the host's
 * clock after the last reading. Below half a lap the counter's own delta,
 * (frame - last) modulo 2048 (rule 2); from half a lap the elapsed time,
 * at most 2^30, moved to the nearest value whose low eleven bits are
 * `frame`, a tie going forward (rule 5). The advance is never 0 or more
 * than 2^31 - 1 under rule 5, and published + advance has `frame` as its
 * low eleven bits whenever published had `last` (rule 2's congruence).
 * Pure: no state, no service. Context: any.
 */
ULONG XhciFrameaxAdvance(ULONG published, ULONG frame, ULONG last,
                         ULONG elapsedMs);

/*
 * The published frame number, as XhciFrameNumber (xhci_hw.h) answers it,
 * and the microframe of the same reading of MFINDEX (its bits 2:0) in
 * *microframe when microframe is not NULL: XHCI_FRAMEAX_NO_MICROFRAME
 * when the counter was not read (the stall path). Defined in xhci_init.c,
 * whose XhciFrameNumber is this with no microframe. Takes the controller
 * lock. Context: deferred or work, no contract lock held.
 */
ULONG XhciFrameRead(PXHCI_EXTENSION ext, PULONG microframe);

#endif /* XHCI_FRAMEAX_H */
