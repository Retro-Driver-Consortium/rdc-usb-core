/*
 * xhci_msg4ctl.h - controller entries for the mode-4 watchdog (record 0082).
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#ifndef XHCI_MSG4CTL_H
#define XHCI_MSG4CTL_H

#include "xhci_core.h"

/* Exclusive start or initial connect work; no lock held or taken. */
VOID HcdMsg4JudgeFresh(PXHCI_CORE core);

/* Work/deferred; controller lock held, takes no lock. */
VOID HcdMsg4JudgeResetLocked(PXHCI_CORE core);
VOID HcdMsg4DrainLocked(PXHCI_CORE core, PULONG lost);
VOID HcdMsg4TickLocked(PXHCI_CORE core, PULONG lost);
VOID HcdMsg4StrandedLocked(PXHCI_CORE core, PULONG lost);

/* Work/deferred; no lock on entry, takes the controller lock. Caller has
 * established mode-4 lifetime admission. */
VOID HcdMsg4JudgeRestart(PXHCI_CORE core);

/* Work; no lock on entry, takes the controller lock. TakeLook is only
 * called after the host's look admission. */
ULONG HcdMsg4StrandedCount(PXHCI_CORE core);
ULONG HcdMsg4TakeLook(PXHCI_CORE core, ULONG due);

/* Work; no lock held or taken across PCI accesses. May wait. */
VOID HcdMsg4ClearBusMaster(PXHCI_CORE core);
ULONG XhciMsg4ConfigGone(PXHCI_CORE core);

#endif
