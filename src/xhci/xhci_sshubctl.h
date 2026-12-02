/*
 * xhci_sshubctl.h - the SuperSpeed half of a USB 3 hub inside the bus
 * (xhci_sshubctl.c; record 0050, section 5, pair 3): the functions the
 * hub class and the rest of the core call, and, in a section of its own,
 * the calls the moved code makes to the host beyond xhci_hubctl.h's.
 * Written new for the move, but the lines the map places here from the bus
 * driver's header.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef XHCI_SSHUBCTL_H
#define XHCI_SSHUBCTL_H

#include "xhci.h"
#include "xhci_core.h"
#include "xhci_hub.h"

/* Context: any. Decode a link still resetting or training. */
ULONG HcdSsHubTraining(ULONG status);

/* The SuperSpeed half of a USB 3 hub. Context: work, the controller's
 * thread. */
ULONG HcdSsHubConfigure(PXHCI_CORE hc, PHCD_HUB hub);
ULONG HcdSsHubPortReset(PXHCI_CORE hc, PHCD_HUB hub, ULONG n,
                        PULONG speedClass);
ULONG HcdSsHubPortLook(PXHCI_CORE hc, PHCD_HUB hub, ULONG n,
                       ULONG state, PXHCI_HUB_PORT_DECISION d);
ULONG HcdSsHubPortRecover(PXHCI_CORE hc, PHCD_HUB hub, ULONG n);
VOID HcdSsHubAdoptSpeed(PXHCI_CORE hc, PHCD_PORT p,
                        PHCD_USB_DEVICE dev);
ULONG HcdSsHubPsiv(PXHCI_CORE hc, PHCD_PORT p, ULONG rootPort,
                   PULONG psiv);
VOID HcdSsHubCountPair(PXHCI_CORE hc, PHCD_HUB hub);

/* The calls the moved code makes to the host. */

struct _HCD_CONTROLLER;

/* Selective suspend's sample of a SuperSpeed hub port, the host's until
 * its own record. Thread only. */

#endif /* XHCI_SSHUBCTL_H */
