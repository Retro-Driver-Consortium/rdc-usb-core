/*
 * xhci_retryctl.h - the retry's entries that reach the extension alone
 * (xhci_retryctl.c), called by the core burst and host lifecycle paths.
 * Admission, work, recovery, resume commit and status are core-owned
 * (record 0078); host power and leave paths retain delivery plumbing.
 * Made from the bus driver's private header, rdc-usb-windows's rdcu_hcd.h
 * (six declarations), by scripts/arrival/hcd-ranges.json; the names are
 * kept, and each takes the core's XHCI_EXTENSION in place of the host's
 * controller structure. Each function states its context where it is
 * defined.
 */

#ifndef XHCI_RETRYCTL_H
#define XHCI_RETRYCTL_H

#include "xhci.h"

ULONG HcdRetryDefersLocked(PXHCI_EXTENSION ext);
VOID HcdRetryAttemptLocked(PXHCI_EXTENSION ext);
VOID HcdRetryStop(PXHCI_EXTENSION ext);
VOID HcdRetryLeave(PXHCI_EXTENSION ext, ULONG path, ULONG phase,
                   ULONG outcome);
VOID HcdRetryPowerLocked(PXHCI_EXTENSION ext, ULONG suspend);
VOID HcdRetryReleaseProved(PXHCI_EXTENSION ext);
/* Work, controller lock held; no wait or acquisition. The core sweep and
 * commit revalidate without changing the lifetime decode. */
ULONG hcdRetryRevalLocked(PXHCI_EXTENSION ext);

#endif
