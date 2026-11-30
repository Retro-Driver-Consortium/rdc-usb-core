/*
 * xhci_poller.h - polled event delivery's executor (xhci_poller.c; record
 * 0034, step 4): the entries the host and the core call, and the calls the
 * poller makes to the host through the interim seam. Written new for the
 * move: the entries' names are the bus driver's (rdc-usb-windows's
 * rdcu_hcd.h declared them over its own controller), each now taking the
 * core's state.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef XHCI_POLLER_H
#define XHCI_POLLER_H

#include "xhci_core.h"

/* ---- The poller's entries ------------------------------------------ */

/* At a start whose delivery is a poll (XHCI_POLL_ROLE_SERVE) or whose
 * effective mode is 0 under a line (XHCI_POLL_ROLE_WATCH): CLOSED becomes
 * PARKED. Context: work; no lock held. */
VOID HcdPollOpen(PXHCI_CORE hc, ULONG role);
/* The grant: the poller admitted and kicked. Context: work; no lock held;
 * the host's power gate held. */
VOID HcdPollGrant(PXHCI_CORE hc);
/* The early revocation. Context: deferred or work; no lock held. */
VOID HcdPollRevoke(PXHCI_CORE hc);
/* The close, first in the release: waits until the poller is CLOSED.
 * Context: work; no lock held. May wait. */
VOID HcdPollClose(PXHCI_CORE hc);
/* The containment of an owed retirement: 1 retired or nothing owed, 0
 * still owed, 2 not started in D0. Context: work; no lock held; the
 * host's power gate held. */
ULONG HcdPollContain(PXHCI_CORE hc);
/* The peek under a poll delivery. Context: deferred or work; the
 * controller lock held. */
VOID HcdPollPeekLocked(PXHCI_CORE hc);
/* A promotion of the next poll to `needMs` from now, never later.
 * Context: deferred or work; the controller lock held. */
VOID HcdPollPromoteLocked(PXHCI_CORE hc, ULONG needMs);
/* The thread's count of ports in reset or enumeration. Context: work; no
 * lock held. */
VOID HcdPollPortsBusy(PXHCI_CORE hc, ULONG busy);
/* The controller thread's share, once per pass. Context: work; no lock
 * held; the host's power gate held. */
VOID HcdPollThreadPass(PXHCI_CORE hc);

/* ---- The calls to the host (the interim seam) ---------------------- */

struct _HCD_CONTROLLER;

/* Whether the host reports the controller started (its own word, beside
 * HcdCtlPowered). Context: any; the controller lock held or not. */
ULONG HcdCtlStarted(struct _HCD_CONTROLLER *hc);

#endif
