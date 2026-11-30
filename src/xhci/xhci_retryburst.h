/* Retry burst orchestration, record 0078.
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#ifndef XHCI_RETRYBURST_H
#define XHCI_RETRYBURST_H
#include "xhci_core.h"
/* Work, start serialized before work begins; no lock held. */
VOID XhciRetryStart(PXHCI_CORE hc, ULONG found, ULONG raw, ULONG scale);
/* Work, lifecycle exclusion held, no controller lock on entry. */
VOID XhciRetryBreakAll(PXHCI_CORE hc, ULONG now);
ULONG XhciRetrySweep(PXHCI_CORE hc, ULONG now);
/* Work or deferred, controller lock held; no wait or re-lock. */
ULONG XhciRetryStatusLocked(PXHCI_CORE core, PULONG value,
                           PULONG tries, PULONG nextS);
/* Work, lifecycle exclusion held, no controller lock on entry. */
VOID XhciRetryThreadStep(PXHCI_CORE hc);
/* Work, lifecycle exclusion and controller lock held; no wait or re-lock. */
ULONG XhciRetryCommitLocked(PXHCI_CORE hc, PULONG usbsts);
VOID XhciRetryRecoverEndLocked(PXHCI_CORE hc, ULONG recovered, ULONG latched);
/* Work, serialized resume; lifecycle exclusion then controller lock held;
 * no wait or acquisition. Commit follows successful Admit and host re-arm. */
ULONG XhciRetryResumeAdmitLocked(PXHCI_CORE hc);
VOID XhciRetryResumeCommitLocked(PXHCI_CORE hc);
#endif
