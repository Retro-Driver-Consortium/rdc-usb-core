/*
 * xhci_tickctl.h - requested finer-timer policy (design record 0076).
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#ifndef XHCI_TICKCTL_H
#define XHCI_TICKCTL_H
struct _XHCI_CORE;
/* Controller lock protects all fields; create/reset precede producers.
 * The poll owner and logical deadlines are independent of this request. */
typedef struct _XHCI_TICK_CTL {
    ULONG Stop;
    ULONG Bar;
    ULONG Active;
    ULONG Generation;
    ULONG WantUs;
    volatile ULONG Epoch;          /* atomic width, read before time */
    ULONG Phase;
    ULONG StartSerial;
    ULONG LastTicket;              /* never reset during object life */
    ULONG PendingTicket;
    ULONG PendingEvent;
    ULONG Actual100ns;
    ULONG ObsDisabled;             /* ticket exhaustion is permanent */
    XHCI_POLL_TMR_OBS Obs;
} XHCI_TICK_CTL;
/* Work, before producers and after the previous apply worker joined;
 * no lock held. Does not reset the poll owner. */
VOID XhciTickReset(struct _XHCI_CORE *hc);
/* Deferred or work, controller lock held, poll lock not held. Never wait. */
VOID XhciTickReconcileLocked(struct _XHCI_CORE *hc);
VOID XhciTickGrantLocked(struct _XHCI_CORE *hc);
VOID XhciTickBoundaryLocked(struct _XHCI_CORE *hc);
VOID XhciTickActiveLocked(struct _XHCI_CORE *hc, ULONG active);
VOID XhciTickBarLocked(struct _XHCI_CORE *hc);
VOID XhciTickStopLocked(struct _XHCI_CORE *hc);
/* Work, controller lock held, no poll lock; no services or wait. */
ULONG XhciTickReportLocked(struct _XHCI_CORE *hc, ULONG ticket,
                           ULONG event, ULONG actual100ns);
/* Deferred, no lock held: atomic-width read before the poll timestamp. */
ULONG XhciTickEpoch(struct _XHCI_CORE *hc);
/* Deferred, controller and poll locks held; no service or wait. */
VOID XhciTickObserveLocked(struct _XHCI_CORE *hc, ULONG now,
                           ULONG epoch, ULONG armedMs);
#endif
