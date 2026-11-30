/*
 * xhci_suspctl.h - selective suspend lifecycle (record 0083).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef XHCI_SUSPCTL_H
#define XHCI_SUSPCTL_H

#include "xhci_core.h"

/* Work, unpublished device, no lock. */
VOID XhciSuspDeviceInit(PHCD_USB_DEVICE dev, PHCD_PORT port);
/* Controller lock held or serialized work with records stable. */
ULONG XhciSuspLinkActive(PHCD_USB_DEVICE dev);
/* Work, controller lock held. */
VOID XhciSuspDeviceGone(PXHCI_CORE hc, PHCD_USB_DEVICE dev);
/* Serialized work, no lock on entry. Takes the controller lock. */
VOID XhciSuspCfgEnter(PXHCI_CORE hc, PHCD_USB_DEVICE dev);
/* Lifecycle context, controller lock held. */
VOID XhciSuspControllerDownLocked(PXHCI_CORE hc);
/* Powered work with no lock. Takes the controller lock if admission is down. */
VOID XhciSuspControllerUp(PXHCI_CORE hc);

/* Start/work, no lock on entry. Takes the controller lock. */
void XhciSuspConfigure(PXHCI_CORE hc, RDCU_U32 found, RDCU_U32 value,
                       RDCU_BOOL hostReady);
/* Controller lock held or serialized work with stable records. */
RDCU_BOOL XhciSuspDefers(PHCD_USB_DEVICE dev, RDCU_BOOL abortOnly);

/* Serialized powered work, no lock on entry. */
VOID XhciSuspService(PXHCI_CORE hc);
ULONG XhciSuspOwnsPort(PXHCI_CORE hc, PHCD_PORT q);
VOID XhciSuspRootSample(PXHCI_CORE hc, PHCD_PORT q, ULONG portsc, ULONG acked);
VOID XhciSuspHubSample(PXHCI_CORE hc, PHCD_PORT q, ULONG status,
                       ULONG acked, ULONG lost);
VOID XhciSuspSsHubSample(PXHCI_CORE hc, PHCD_PORT q, ULONG status,
                         ULONG acked, ULONG lost);
VOID XhciSuspCfgExit(PXHCI_CORE hc, PHCD_USB_DEVICE dev,
                     const UCHAR *config, ULONG length, ULONG ok);
/* Deferred, controller lock held. */
VOID XhciSuspNotificationLocked(PXHCI_CORE hc, ULONG slotId, ULONG type,
                                 ULONG iface);
/* Work or deferred, no lock on entry. Takes the controller lock. */
VOID XhciSuspNote(PXHCI_CORE hc, const char *label, ULONG value);

#endif
