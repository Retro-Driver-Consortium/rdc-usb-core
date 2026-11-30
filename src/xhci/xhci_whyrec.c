/*
 * xhci_whyrec.c - a reset request's reason record: counted, and kept in
 * the why ring when it begins a recovery (xhci_tol.c's XhciTolWhyRecord).
 * It moved here from the bus driver's own files, rdc-usb-windows's
 * src/wdm (rdcu_hcd_svc.c, where it was static), by
 * scripts/arrival/hcd-ranges.json; its code is unchanged.
 *
 * What stays with the host: reading the device's place from the slot's
 * record (the host's device structure), and the reset request itself,
 * which masks the interrupts, marks the controller failed and wakes the
 * recovery. Both call this with the place already read.
 */

#include "xhci_hw.h"
#include "xhci_whyrec.h"

/*
 * The request's record counted, and kept in the ring when it begins a
 * recovery; `place` gives the slot, root port, route and VID:PID, already
 * read. Context: deferred or work; lock held (the ring and the
 * extension's clock and recovery count are read and written under it).
 */
VOID hcdSvcRecordRecLocked(PXHCI_EXTENSION ext, ULONG reason,
                           ULONG extra, const XHCI_RESET_REC *place,
                           ULONG begins)
{
    XHCI_RESET_REC rec;
    ULONG note;

    rec.Reason = reason;
    rec.Extra = extra & 0xFFUL;
    rec.Slot = place->Slot;
    rec.RootPort = place->RootPort & 0xFFUL;
    rec.Route = place->Route;
    rec.VidPid = place->VidPid;
    rec.Clock = ext->Tol.Clock;
    rec.Recoveries = ext->RecoveryAttempts;
    note = XhciTolWhyRecord(&ext->Why, &rec, begins);
    if (begins) {
        XhciLogNoteLocked(ext, "ctrl.failed.why", note);
    }
}
