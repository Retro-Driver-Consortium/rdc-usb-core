/*
 * xhci_reset.h - the two calls the core's reset transition (xhci_reset.c)
 * makes to the host: the interim seam of this move (record 0006, choice B
 * as adopted for the work), each to be replaced by the contract's own form
 * when what it reads moves. The transition itself is declared where the
 * bus driver's controller files call it (hcd_svc.h: HcdSvcRequestResetWhy,
 * HcdSvcRequestResetPlaced). Written new.
 */

#ifndef XHCI_RESET_H
#define XHCI_RESET_H

#include "xhci.h"
#include "xhci_core.h"

/* The vendor and product of a device (vendor in the high word), read by
 * the enumeration (xhci_enumctl.c) from the device's descriptor, for the
 * place the transition records. Context: deferred or work; lock held. */
ULONG HcdDeviceVidPid(PHCD_USB_DEVICE dev);

/* report_failed: the core has made the failure transition for the
 * controller whose host handle is host; the host schedules the recovery
 * and returns. Context: deferred or work; lock not held; never waits. */
VOID HcdSvcReportFailed(PVOID host, ULONG reason,
                        const XHCI_RESET_REC *place);

#endif
