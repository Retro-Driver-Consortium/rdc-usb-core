/*
 * xhci_hubctl.h - the USB 2.0 hub class inside the bus (xhci_hubctl.c;
 * record 0050, section 5, pair 3): the functions the host and the rest of
 * the core call, a hub's port object, and, in a section of its own, the
 * calls the moved code makes to the host. A host function takes the
 * host's own controller structure, an incomplete type here, which the core
 * passes as its handle (XHCI_CORE.Host). Written new for the move, but the
 * lines the map places here from the bus driver's header.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef XHCI_HUBCTL_H
#define XHCI_HUBCTL_H

#include "xhci.h"
#include "xhci_core.h"
#include "xhci_hub.h"

/* A hub's port object, n from 1. */
#define HcdHubPort(hc, hub, n)                                               \
    (&(hc)->Ports[XHCI_MAX_ROOT_PORTS +                                      \
                  (hub)->Index * HCD_HUB_MAX_PORTS + (n) - 1UL])

/* The hub class. Context: work, the controller's thread, unless the
 * function says otherwise in xhci_hubctl.c. */
VOID HcdDeviceSlotParams(PHCD_USB_DEVICE dev, ULONG withHub,
                         PXHCI_SLOT_PARAMS sp);
ULONG HcdDevicePipeSpeed(PXHCI_CORE hc, PHCD_USB_DEVICE dev);
ULONG HcdDeviceSpeedClass(PXHCI_CORE hc, PHCD_USB_DEVICE dev);
ULONG HcdDeviceSpeedClassOf(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                            ULONG psiv);
ULONG HcdHubPlace(PXHCI_CORE hc, PHCD_PORT p, ULONG speedClass,
                  PHCD_USB_DEVICE dev);
ULONG HcdHubStart(PXHCI_CORE hc, PHCD_PORT p, PHCD_USB_DEVICE dev);
VOID HcdHubForget(PXHCI_CORE hc, PHCD_HUB hub);
VOID HcdHubFree(PXHCI_CORE hc, PHCD_HUB hub);
ULONG HcdHubPortFeature(PXHCI_CORE hc, PHCD_HUB hub, ULONG n,
                        ULONG set, ULONG selector);
ULONG HcdHubPortStatus(PXHCI_CORE hc, PHCD_HUB hub, ULONG n,
                       PULONG status, PULONG change);
ULONG HcdHubPortDebounce(PXHCI_CORE hc, PHCD_HUB hub, ULONG n);
ULONG HcdHubPortReset(PXHCI_CORE hc, PHCD_HUB hub, ULONG n,
                      PULONG speedClass);
ULONG HcdHubPortLook(PXHCI_CORE hc, PHCD_HUB hub, ULONG n,
                     ULONG state, PXHCI_HUB_PORT_DECISION d);
VOID HcdHubCollect(PXHCI_CORE hc, PHCD_HUB hub);
VOID HcdHubRearm(PXHCI_CORE hc, PHCD_HUB hub);
VOID HcdHubXferRetired(PXHCI_CORE hc, PHCD_USB_DEVICE dev);
ULONG HcdHubPortDisable(PXHCI_CORE hc, PHCD_HUB hub, ULONG n);
VOID HcdHubFlapCancel(PHCD_HUB hub, PHCD_PORT q, ULONG n);
VOID HcdHubFlapSend(PXHCI_CORE hc, PHCD_HUB hub, ULONG n, ULONG training);
ULONG HcdHubPathPresent(PXHCI_CORE hc, PHCD_PORT q);
VOID HcdHubClearTt(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                   ULONG endpointAddress, ULONG type, ULONG addressZero);
VOID HcdHubSilence(PXHCI_CORE hc, PHCD_HUB hub, ULONG n);
ULONG HcdHubClassRequest(PXHCI_CORE hc, PHCD_HUB hub, UCHAR type,
                         UCHAR request, USHORT value, USHORT index,
                         ULONG length, PULONG bytes, PULONG stalled);

/* The calls the moved code makes to the host. */

struct _HCD_CONTROLLER;
struct _HCD_PIPE;

/* Selective suspend's, the host's until its own record: whether it owns a
 * hub port, and a hub port's sample. Thread only. */

#if defined(XHCI_FLAVOUR_QEMU)
/* The test build's injection hook on an endpoint's state (until the hook
 * table, G17). Thread only. */
#endif

#endif /* XHCI_HUBCTL_H */
