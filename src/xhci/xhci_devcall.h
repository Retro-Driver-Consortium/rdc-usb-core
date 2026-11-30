/*
 * xhci_devcall.h - the declaration of hcdTolSumQueue (xhci_devcall.c),
 * which the host's Transfer Event match and retry replay call
 * (rdc-usb-windows's rdcu_hcd_dev.c). Written new for the move: the
 * function was static where it was, and had no declaration. Its name is
 * kept. The call-outs xhci_devcall.c answers are declared by xhci_hw.h.
 */

#ifndef XHCI_DEVCALL_H
#define XHCI_DEVCALL_H

#include "xhci.h"

/* Context: deferred; lock held. */
VOID hcdTolSumQueue(PXHCI_EXTENSION ext,
                    const XHCI_TRANSFER_QUEUE *queue, ULONG errors,
                    ULONG badCodes, ULONG unmatched, ULONG foreign);

#endif
