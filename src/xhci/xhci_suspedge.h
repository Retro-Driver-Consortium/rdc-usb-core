/*
 * xhci_suspedge.h - selective suspend's edge in the transfer and device
 * layers (rdc-usb-windows's executor note, section 14.3). Selective suspend
 * is a build option of the core (maintainers), never built by a monolithic
 * host:
 * with XHCI_SUSP defined the unit is built and this header declares the
 * entries the layers call; without it each entry is an expression that
 * evaluates its arguments and does nothing, so a layer compiles and links
 * with the unit absent and holds no test of its own. The records keep the
 * unit's words, inert without it. Written new.
 */

#ifndef XHCI_SUSPEDGE_H
#define XHCI_SUSPEDGE_H

#include "xhci.h"
#include "xhci_core.h"

#ifdef XHCI_SUSP

/* A Device Notification Event, handed over whole: nothing while the
 * unit's switch is off at run time (SuspOn), else decoded and given to the
 * suspend executor's latch. Context: deferred; lock held. */
VOID XhciSuspEdgeNotification(PXHCI_CORE hc, const XHCI_TRB *event);
/* A Stop Endpoint's event on `pipe`: whether its head TD moved nothing,
 * kept for the suspend's rewind while the suspend watches the pipe.
 * Context: deferred; lock held. */
VOID XhciSuspEdgeStopSeen(PHCD_PIPE pipe, const XHCI_TRB *event, ULONG cc);
/* A device's departure: its suspend state closed. Context: controller
 * lock held. */
VOID XhciSuspEdgeDeviceGone(PXHCI_CORE hc, PHCD_USB_DEVICE dev);

#else

#define XhciSuspEdgeNotification(hc, event) ((VOID)(hc), (VOID)(event))
#define XhciSuspEdgeStopSeen(pipe, event, cc)                               \
    ((VOID)(pipe), (VOID)(event), (VOID)(cc))
#define XhciSuspEdgeDeviceGone(hc, dev) ((VOID)(hc), (VOID)(dev))

#endif

#endif
