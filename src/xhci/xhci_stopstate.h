/*
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef XHCI_STOPSTATE_H
#define XHCI_STOPSTATE_H

#include "xhci_hw.h"
#include "xhci_tol.h"

/* Context: powered work, controller lock not held. Takes the lock. */
static ULONG xhciEndpointRung(PXHCI_EXTENSION ext, ULONG slot, ULONG dci)
{
    XHCI_LOCK_WORD word;
    ULONG rung;

    if (slot == 0 || slot > XHCI_MAX_SLOTS || dci == 0 || dci >= 32) {
        return 0;
    }
    XhciControllerLockAcquire(ext, &word);
    rung = ext->EndpointDoorbells[slot] & (1UL << dci);
    XhciControllerLockRelease(ext, word);
    return rung;
}

/* Context: powered work, controller lock not held. Takes the lock. */
static VOID xhciEndpointForget(PXHCI_EXTENSION ext, ULONG slot, ULONG dci)
{
    XHCI_LOCK_WORD word;

    if (slot == 0 || slot > XHCI_MAX_SLOTS || dci == 0 || dci >= 32) {
        return;
    }
    XhciControllerLockAcquire(ext, &word);
    ext->EndpointDoorbells[slot] &= ~(1UL << dci);
    XhciControllerLockRelease(ext, word);
}

#endif
