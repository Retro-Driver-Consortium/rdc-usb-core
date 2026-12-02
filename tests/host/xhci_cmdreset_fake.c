/*
 * Reset sink for command-engine and waiter suites with modeled hardware.
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#include "xhci_hw.h"
#include "xhci_reset.h"
#include "hcd_svc.h"

/* Context: work or deferred; controller lock held. */
VOID HcdSvcWhyPlaceLocked(PXHCI_EXTENSION ext, ULONG slot, XHCI_RESET_REC *place)
{
    (void)ext;
    place->Slot = slot;
    place->RootPort = 0;
    place->Route = 0;
    place->VidPid = 0;
}

/* Context: work or deferred; controller lock released. */
ULONG HcdSvcRequestCommandReset(PXHCI_EXTENSION ext,
                                 const XHCI_COMMAND_RESET *claim)
{
    if (claim->Reason == XHCI_WHY_HEALTH) {
        ext->CommandAgeResets++;
    } else if (claim->Reason == XHCI_WHY_ENGINE_ABORT_STUCK) {
        ext->CommandResetRequests++;
    }
    HcdSvcRequestResetWhy(ext, claim->Reason, claim->Place.Slot, 0, claim->Extra);
    return 1;
}

/* Context: work; controller lock released. */
VOID HcdSvcRequestSettledCommandReset(PXHCI_EXTENSION ext, ULONG reason,
                                      ULONG extra, const XHCI_RESET_REC *place)
{
    HcdSvcRequestResetWhy(ext, reason, place->Slot, place->RootPort, extra);
}
