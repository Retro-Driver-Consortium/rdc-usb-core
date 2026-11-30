/*
 * xhci_devev.h - the device layer's edge with its host (xhci_devev.c):
 * the functions of the layer the host calls, and the calls the layer makes
 * to the host, the interim seam of this move (rdc-usb-windows's executor
 * note, sections 12.6 and 12.10), each to be replaced by the contract's own
 * form when what it reaches moves. A host function takes the host's own
 * controller structure, an incomplete type here, which the core passes as
 * its handle (XHCI_CORE.Host). Written new.
 */

#ifndef XHCI_DEVEV_H
#define XHCI_DEVEV_H

#include "xhci.h"
#include "xhci_core.h"

/* The layer's functions the host calls. */

/* The soft retry's replay of the TD `token` names on `pipe`'s queue; 1 when
 * an outcome was applied. Context: lock held. */
ULONG HcdDevRetryReplay(PXHCI_CORE hc, PHCD_PIPE pipe, ULONG token);
/* One entry of the stream trace: the Locked form with the controller lock
 * held, the other taking it; the capture copies the ring whole. Context:
 * deferred or work. */
VOID HcdTraceLocked(PXHCI_CORE hc, ULONG kind, ULONG slot, ULONG dci,
                    ULONG stream, ULONG a, ULONG b);
VOID HcdTrace(PXHCI_CORE hc, ULONG kind, ULONG slot, ULONG dci,
              ULONG stream, ULONG a, ULONG b);
VOID HcdTraceCapture(PXHCI_CORE hc, ULONG why);
/* On a Stopped endpoint, the held short-deferred TDs the saved dequeue
 * shows passed settled; returns the verdict. Context: the thread, the pipe
 * paused, lock held. */
ULONG HcdDevStopSettle(PXHCI_CORE hc, PHCD_PIPE pipe, ULONG deqLow,
                       ULONG deqHigh);

/* The calls the layer makes to the host. */

struct _HCD_CONTROLLER;

/* The completion pass over the done list. Context: deferred or work; lock
 * not held. */
VOID HcdIoDeferred(struct _HCD_CONTROLLER *hc);
/* Whether requests of the host wait for a record of `pipe`. Context: lock
 * held. */
ULONG HcdPipeWaiting(PHCD_PIPE pipe);
/* Bulk-Only's medium check retired, to its own path (the executor's
 * file, until it moves). Context: deferred; lock held. */
/* The system time in the 'at' notes' units: no service of the contract
 * gives a system time. Context: any. */
ULONG hcdSysUnitsNow(VOID);
/* A Device Notification decoded, to the suspend executor's latch (the
 * selective suspend unit, built with XHCI_SUSP). Context: deferred; lock
 * held. */

#endif
