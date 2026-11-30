/*
 * xhci_reset.c - the reset transition: a request to reset the controller,
 * which masks its interrupt enables, latches the first failure, records the
 * request's reason and place (xhci_whyrec.c) and notifies the host, which
 * only schedules the recovery (record 0006, choice 7 as adopted for the
 * work: report_failed). It moved here from the bus driver's own files,
 * rdc-usb-windows's src/wdm (rdcu_hcd_svc.c), by
 * scripts/arrival/hcd-ranges.json; its code is unchanged but for the core's
 * state in place of the host's controller structure and the two calls it
 * makes to the host (xhci_reset.h). With it the place of a slot's device,
 * read from the device record (HCD_USB_DEVICE, the core's: xhci_rec.h),
 * and the three entries that record, stage or hand that place.
 *
 * What stays with the host: a device's vendor and product, which the
 * enumeration layer reads from its descriptor, and the recovery itself,
 * which the host's work entry runs when it is woken.
 */

#include "xhci_hw.h"
#include "xhci_dbg.h"
#include "xhci_core.h"
#include "xhci_whyrec.h"
#include "xhci_reset.h"

/*
 * The place of a slot's device, read from the slot's
 * record while the lock keeps it valid; slot 0 or a free slot names only
 * `port`. The caller vouches that the slot is the device it means (a slot
 * it holds, or one an event was matched to); an unmatched event's Slot ID
 * is never passed here. The vendor and product are the enumeration
 * layer's to read (HcdDeviceVidPid, xhci_enumctl.c).
 *
 * Context: deferred or work; lock held.
 */
static VOID hcdSvcWhyPlaceLocked(PXHCI_CORE hc, ULONG slot, ULONG port,
                                 PXHCI_RESET_REC rec)
{
    PHCD_USB_DEVICE dev;

    rec->Slot = 0;
    rec->RootPort = port & 0xFFUL;
    rec->Route = 0;
    rec->VidPid = 0;
    if (slot != 0 && slot <= XHCI_MAX_SLOTS) {
        rec->Slot = slot;
        dev = hc->SlotDevice[slot];
        if (dev != NULL) {
            rec->RootPort = dev->Port & 0xFFUL;
            rec->Route = dev->Route;
            rec->VidPid = HcdDeviceVidPid(dev);
        }
    }
}

/* The request's record - its place and device read from the slot's record
 * while the lock keeps it valid - counted, and kept in the ring when it
 * begins a recovery. Context: deferred or work; lock held. */
VOID HcdSvcRecordWhyLocked(PXHCI_EXTENSION ext, ULONG reason, ULONG slot,
                           ULONG port, ULONG extra, ULONG begins)
{
    XHCI_RESET_REC place;

    hcdSvcWhyPlaceLocked(XhciCoreFromExt(ext), slot, port, &place);
    hcdSvcRecordRecLocked(ext, reason, extra, &place, begins);
}

/*
 * An engine escalation's reason staged for the drain's
 * request, with the device of `slot` copied now, while the lock keeps its
 * record valid, so the request the drain makes after letting the lock go
 * names the device the event was matched to and never a later holder of
 * the slot. `slot` is 0 unless the caller matched the event.
 *
 * Context: deferred; lock held.
 */
VOID HcdSvcWhyStageLocked(PXHCI_EXTENSION ext, ULONG reason, ULONG slot,
                          ULONG extra)
{
    XHCI_RESET_REC place;

    hcdSvcWhyPlaceLocked(XhciCoreFromExt(ext), slot, 0, &place);
    XhciTolWhyStage(&ext->Why, reason, extra, &place);
}

/* Context: deferred or work; lock held. */
VOID HcdSvcWhyPlaceLocked(PXHCI_EXTENSION ext, ULONG slot,
                          PXHCI_RESET_REC place)
{
    hcdSvcWhyPlaceLocked(XhciCoreFromExt(ext), slot, 0, place);
}

/*
 * What the miniport's ResetController callback did when usbport delivered
 * the request: mask the interrupt enables, mark the controller failed and
 * raise the recovery request - and then, since the bus driver has no
 * usbport to route the request through, tell the host, which wakes the
 * work that performs the recovery. A request made while a left command's
 * debt stands is deferred instead. `place` NULL: read from `slot` and
 * `port` under the lock; otherwise the place a staging site copied
 * (HcdSvcWhyStageLocked).
 *
 * Context: deferred or work; lock not held (taken here).
 */
static VOID hcdSvcRequestReset(PXHCI_EXTENSION ext, ULONG reason, ULONG slot,
                               ULONG port, ULONG extra,
                               const XHCI_RESET_REC *place)
{
    PXHCI_CORE hc;
    XHCI_RESET_REC read;
    XHCI_RESET_REC at;
    XHCI_LOCK_WORD oldIrql;
    ULONG begins;

    if (ext == NULL) {
        return;
    }
    hc = XhciCoreFromExt(ext);
    XhciControllerLockAcquire(ext, &oldIrql);
    if (hc->Left.Owed != XHCI_LEFT_CLEAR) {
        if (place == NULL) {
            hcdSvcWhyPlaceLocked(hc, slot, port, &at);
        } else {
            at = *place;
        }
    }
    if (XhciLeftDebtDefer(&hc->Left, reason, extra,
                          hc->Left.Owed != XHCI_LEFT_CLEAR ? &at : NULL)) {
        /* The thread's own sites request nothing while a left command's debt
         * stands. The request is deferred, never discarded - a mandatory
         * reset (a failed or left Stop Endpoint, a failed Disable Slot, a
         * tainted scratch) is still owed - with its place read now, and
         * the settlement pass requests it once the debt has cleared
         * (hcdLeftService), unless an HCRST has made it unnecessary. */
        ext->Tol.Stats.ResetLeftSuppressed++;
        if (ext->Tol.Stats.ResetLeftSuppressed <= XHCI_NOTE_ESCALATIONS) {
            XhciLogNoteLocked(ext, "ctrl.reset.left",
                              (reason << 24) | ((slot & 0xFFUL) << 16) |
                                  (extra & 0xFFUL));
        }
        XhciControllerLockRelease(ext, oldIrql);
        return;
    }
    XhciControllerLockRelease(ext, oldIrql);
    ext->ResetControllerCalls++;
    XHCI_DBG_VALUE("hcd: controller reset requested, calls",
                   ext->ResetControllerCalls);
    XhciControllerLockAcquire(ext, &oldIrql);
    begins = ext->ControllerFailed ? 0UL : 1UL;
    if (!ext->ControllerFailed) {
        if ((ext->Flags & XHCI_EXT_FLAG_INITIALIZED) != 0) {
            XhciMaskInterrupts(ext);
        }
        ext->ControllerFailed = 1;
        XhciLogNoteLocked(ext, "ctrl.failed.here", ext->ResetControllerCalls);
        ext->RecoveryRequested = 1;
    }
    if (place == NULL) {
        hcdSvcWhyPlaceLocked(hc, slot, port, &read);
        place = &read;
    }
    hcdSvcRecordRecLocked(ext, reason, extra, place, begins);
    XhciControllerLockRelease(ext, oldIrql);
    HcdSvcReportFailed(hc->Host, reason, place);
}

/* Context: deferred or work; lock not held. */
VOID HcdSvcRequestResetWhy(PXHCI_EXTENSION ext, ULONG reason, ULONG slot,
                           ULONG port, ULONG extra)
{
    hcdSvcRequestReset(ext, reason, slot, port, extra, NULL);
}

/* Context: deferred or work; lock not held. */
VOID HcdSvcRequestResetPlaced(PXHCI_EXTENSION ext, ULONG reason, ULONG extra,
                              const XHCI_RESET_REC *place)
{
    XHCI_RESET_REC none;

    if (place == NULL) {
        none.Slot = 0;
        none.RootPort = 0;
        none.Route = 0;
        none.VidPid = 0;
        place = &none;
    }
    hcdSvcRequestReset(ext, reason, 0, 0, extra, place);
}
