/*
 * usbiso.c - the shared layer's isochronous slice on the frame axis
 * (design record 0063, sections 4.1, 4.2 and 5, step 2; questions 1331
 * and 1335): the axis read under the lock, the controller's frame and an
 * isochronous pipe's limits, for a core whose HCD_OPS has
 * FrameRead. Declared in usbnt.h. The axis's rules are src/common/
 * rdcuiso.c's, which this unit calls; the device layer's entries
 * RdcuCtlFrame and RdcuPipeIsoInfo (src/common/rdcudev.c) and a core's own
 * submit (steps 3u, 3o and 3e) call it.
 *
 * Context: each function's own, as usbnt.h states it.
 *
 * C89, ASCII.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "usbnt.h"

/* lock held */
ULONG UsbIsoFrameNow(USB_HC *Hc, ULONG *Uf)
{
    ULONG raw;
    ULONG mask;
    ULONG uf;

    if (Hc->Ops->FrameRead != NULL && Hc->Running && !Hc->Sleeping && !Hc->Failed && !Hc->Removed &&
        !Hc->Retired && Hc->Ops->FrameRead(Hc, &raw, &mask, &uf)) {
        *Uf = uf;
        /* RdcuSvcClockMs under the seam's spelling (usbhsvc.h; question
           1332) */
        return RdcuIsoAxisRead(&Hc->IsoAxis, raw, mask, OsTimeMs());
    }
    /* the counter does not run: rule 3, so that a reader waiting for a
       frame to pass never waits forever on a stopped bus */
    *Uf = USB_NO_UFRAME;
    return RdcuIsoAxisIdle(&Hc->IsoAxis);
}

int UsbFrame(USB_HC *Hc, ULONG *Frame, ULONG *Uf)
{
    OS_IRQL irql;
    ULONG f;
    ULONG u;

    if (Hc == NULL || Frame == NULL || Uf == NULL || Hc->Ops->FrameRead == NULL) {
        return USB_ERR_PARAM;
    }
    irql = HsLock(Hc);
    f = UsbIsoFrameNow(Hc, &u);
    HsUnlock(Hc, irql);
    *Frame = f;
    *Uf = u;
    return USB_OK;
}

int UsbIsoInfo(USB_PIPE *Pipe, USB_ISO_INFO *Info)
{
    USB_HC *hc;
    OS_IRQL irql;
    ULONG f;
    ULONG u;
    ULONG bytes;

    if (Pipe == NULL || Info == NULL || Pipe->Type != USB_EP_ISOCH || Pipe->Dev == NULL) {
        return USB_ERR_PARAM;
    }
    hc = Pipe->Dev->Hc;
    if (hc->Ops->FrameRead == NULL) {
        return USB_ERR_PARAM;
    }
    irql = HsLock(hc);
    if (!Pipe->Opened) {
        HsUnlock(hc, irql);
        return USB_ERR_PARAM;
    }
    /* the boundary is the absence notice (RdcuPipeIsoInfo, as
       RdcuDevInfo), which comes after Gone */
    if (Pipe->Dev->Absent) {
        HsUnlock(hc, irql);
        return USB_ERR_NODEV;
    }
    f = UsbIsoFrameNow(hc, &u);
    HsUnlock(hc, irql);
    /* a high-speed endpoint's packet holds up to Mult transactions in its
       microframe (USB 2.0, section 5.9) */
    bytes = Pipe->MaxPacket;
    if (Pipe->Dev->Speed == USB_SPEED_HIGH && Pipe->Mult > 1) {
        bytes *= Pipe->Mult;
    }
    Info->Frame = f;
    Info->Microframe = u;
    Info->IntervalUframes = Pipe->IsoSlots;
    Info->MaxPackets = Pipe->IsoMaxPackets ? Pipe->IsoMaxPackets : hc->IsoMaxPackets;
    Info->MaxPacketBytes = bytes;
    Info->Lead = USB_ISO_LEAD_FRAMES;
    Info->Ahead = USB_ISO_AHEAD_FRAMES;
    Info->Behind = USB_ISO_BEHIND_FRAMES;
    Info->Span = USB_ISO_SPAN_FRAMES;
    Info->Flags = Pipe->IsoFlags;
    return USB_OK;
}
