/*
 * Private worker entries for the xHCI configuration queue (record 0080).
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef XHCI_CFGQUEUE_H
#define XHCI_CFGQUEUE_H

#include "xhci_core.h"

/* Context: serialized powered work, no lock. */
void XhciCfgQueueRun(PXHCI_CORE hc);

/* Context: deferred or work, controller lock held. */
ULONG XhciCfgQueueRetryContended(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                                PHCD_PIPE pipe);

/* Context: work with the controller lock held. */
RDCU_BOOL XhciCfgQueueIdleLocked(PHCD_USB_DEVICE dev);

/* Context: serialized work, no lock. The device is marked gone. */
void XhciCfgQueueFlushDevice(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                             RDCU_U32 reason);

#endif
