/*
 * xhci_suspedge.c - selective suspend's edge in the device layer
 * (xhci_suspedge.h; rdc-usb-windows's executor note, section 14.3): the
 * Device Notification Event's hook and the Stop Endpoint completion's
 * evidence for the suspend's rewind, moved from the bus driver's own file,
 * rdc-usb-windows's src/wdm (rdcu_hcd_dev.c), by
 * scripts/arrival/hcd-ranges.json. Built only with the unit's switch,
 * XHCI_SUSP; without it the file is empty and the device layer's calls are
 * the header's empty expressions.
 */

#ifdef XHCI_SUSP

#include "xhci_hw.h"
#include "xhci_xfer.h"
#include "xhci_core.h"
#include "xhci_susp.h"
#include "xhci_devev.h"
#include "xhci_suspedge.h"
#include "xhci_suspctl.h"

/* Whether a Stopped event shows the pipe's head TD untouched: a bulk or
 * interrupt TD with nothing latched, the event on a leading pad or on
 * its first TRB, with the whole TRB length left or the length invalid.
 * Controller lock held. */
static ULONG hcdDevStopUntouched(PHCD_PIPE pipe, const XHCI_TRB *event,
                                 ULONG cc)
{
    PXHCI_TRANSFER head;
    ULONG index;
    ULONG length;

    head = pipe->Queue->Head;
    if (head == NULL ||
        (pipe->TransferType != XHCI_PIPE_XFER_BULK &&
         pipe->TransferType != XHCI_PIPE_XFER_INTERRUPT) ||
        (head->Flags & (XHCI_XFER_FLAG_LENGTH_FIXED |
                        XHCI_XFER_FLAG_ISOCH)) != 0 ||
        XhciRingIndexFromPA(pipe->Ring, event->Param0 & ~0xFUL, &index) !=
            XHCI_RING_OK ||
        (index != head->FirstIndex && !XhciXferNormalPadAt(head, index))) {
        return 0;
    }
    if (cc == XHCI_CC_STOPPED_LENGTH_INVALID) {
        return 1;
    }
    return (cc == XHCI_CC_STOPPED &&
            XhciRingSumTrbLengths(pipe->Ring, index, index, &length) ==
                XHCI_RING_OK &&
            XHCI_TRB_GET_RESIDUAL(event->Status) == length) ? 1UL : 0UL;
}

VOID XhciSuspEdgeStopSeen(PHCD_PIPE pipe, const XHCI_TRB *event, ULONG cc)
{
    if (pipe->SuspStopWatch) {
        pipe->SuspStopUntouched = hcdDevStopUntouched(pipe, event, cc);
    }
}

/*
 * The Device Notification Event's hook: with RdcUsbSelectiveSuspend 0
 * nothing - DNCTRL enables no type then, and an event a controller raised anyway stays only
 * in its per-type count, as before. Otherwise decoded and handed to the
 * suspend machine's latch (XhciSuspNotificationLocked). Deferred context,
 * controller lock held.
 */
VOID XhciSuspEdgeNotification(PXHCI_CORE hc, const XHCI_TRB *event)
{
    ULONG slotId;
    ULONG type;
    ULONG iface;

    if (!hc->SuspOn) {
        return;
    }
    (VOID)XhciSuspDnDecode(event->Param0, event->Control, &slotId, &type,
                           &iface);
    XhciSuspNotificationLocked(hc, slotId, type, iface);
}

/* A device departing during transfer drain. Context: work, controller lock held. */
VOID XhciSuspEdgeDeviceGone(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    XhciSuspDeviceGone(hc, dev);
}

#else

/* Standard C allows no empty translation unit. */
typedef int XHCI_SUSPEDGE_ABSENT;

#endif
