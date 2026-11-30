/*
 * xhci_whyrec.h - a reset request's reason record (xhci_whyrec.c), which
 * the host's reset request and its recorders call (rdc-usb-windows's
 * rdcu_hcd_svc.c). Written new for the move: the function was static
 * where it was, and had no declaration. Its name is kept.
 */

#ifndef XHCI_WHYREC_H
#define XHCI_WHYREC_H

#include "xhci.h"

/* Context: deferred or work; lock held. */
VOID hcdSvcRecordRecLocked(PXHCI_EXTENSION ext, ULONG reason,
                           ULONG extra, const XHCI_RESET_REC *place,
                           ULONG begins);

#endif
