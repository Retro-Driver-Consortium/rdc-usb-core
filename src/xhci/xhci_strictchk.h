/*
 * xhci_strictchk.h - strict mode's check of each command (xhci_strictchk.c):
 * its state and its four entries, which the host calls. Made from the bus
 * driver's private header, rdc-usb-windows's rdcu_hcd.h (the three map
 * fields of its controller structure, HCD_STRICT_SNAP and the
 * declarations), by scripts/arrival/hcd-ranges.json; the names are kept.
 */

#ifndef XHCI_STRICTCHK_H
#define XHCI_STRICTCHK_H

#include "xhci.h"
#include "xhci_counters.h"

/*
 * One controller's strict mode, kept by the host and handed to every call.
 * Hc and Counters are the extension and the counter block the checks read
 * and count into, bound by HcdStrictStart at each start; the counter block
 * stays in the host's structure, its layout unchanged, until it moves into
 * the core with the rest of the block. StrictSlotEnabled is the half of
 * the slot state the Output Slot Context cannot say (Disabled and Enabled
 * are both 0). The Seen maps hold one note per (command with DW3 bit 9,
 * slot and EP state) and per (command, refusal code). Written only in
 * work context, by the controller's thread and the start.
 */
typedef struct _XHCI_STRICT_RUN {
    PXHCI_EXTENSION Hc;
    PXHCIHC_COUNTERS Counters;
    ULONG StrictSlotEnabled[(XHCI_MAX_SLOTS + 1 + 31) / 32];
    ULONG StrictSeen[64][2];
    ULONG StrictRefusalSeen[64];
} XHCI_STRICT_RUN, *PXHCI_STRICT_RUN;

/* What HcdStrictBefore read and decided for one command, kept by the
 * caller across the command for HcdStrictAfter. In every build; the
 * checks run unless RdcUsbXhciCommandCheck is 0. */
typedef struct _HCD_STRICT_SNAP {
    ULONG Type;
    ULONG Key;                      /* Type, plus 32 when DW3 bit 9 is set */
    ULONG SlotId;
    ULONG Dci;
    ULONG SlotState;                /* XHCI_STRICT_SLOT_*                 */
    ULONG EpState;
    ULONG Verdict;                  /* XHCI_STRICT_*                      */
} HCD_STRICT_SNAP, *PHCD_STRICT_SNAP;

/* Each: context work, lock not held (xhci_strictchk.c states each). */
VOID HcdStrictBefore(PXHCI_STRICT_RUN hc, const XHCI_TRB *trb,
                     PHCD_STRICT_SNAP snap);
VOID HcdStrictAfter(PXHCI_STRICT_RUN hc, const HCD_STRICT_SNAP *snap,
                    ULONG code, ULONG control);
VOID HcdStrictForgetSlots(PXHCI_STRICT_RUN hc);
VOID HcdStrictStart(PXHCI_STRICT_RUN hc, PXHCI_EXTENSION ext,
                    PXHCIHC_COUNTERS counters);

#endif
