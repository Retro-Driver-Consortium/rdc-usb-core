/* Detached hub fixture for the contract release suites.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
#include "../../src/common/usbhub.c"

/* Work context after stop, with delivery drained and no lock held. */
struct _HUB *FhSpentHub(USB_HC *Hc)
{
    HUB *h = (HUB *)OsAlloc(sizeof(HUB));

    if (h != NULL) {
        h->Hc = Hc;
        h->SpentNext = Hc->HubsSpent;
        Hc->HubsSpent = h;
    }
    return h;
}

/* Work context after a kept controller is destroyed. The fake has no DMA. */
void FhFreeSpentHub(struct _HUB *Hub)
{
    OsFree(Hub);
}

/* Work context, on an enumerated model device with no lock held.
   The fixture supplies the hub descriptor's result and uses the real
   periodic pipe, status transfer and completion from then on. */
USB_XFER *FhArmHub(USB_DEV *Dev, struct _HUB **Hub)
{
    static const UCHAR ep[] = { 7, USB_DT_ENDPOINT, 0x81, USB_EP_INTERRUPT, 8, 0, 8 };
    HUB *h = (HUB *)OsAlloc(sizeof(HUB));

    *Hub = NULL;
    if (h == NULL) {
        return NULL;
    }
    h->Dev = Dev;
    h->Hc = Dev->Hc;
    h->Ports = 1;
    if (UsbOpenPipe(Dev, &h->Intr, ep) != USB_OK) {
        OsFree(h);
        return NULL;
    }
    Dev->IsHub = 1;
    Dev->Hub = h;
    Dev->Hc->Hubs[Dev->Index] = h;
    *Hub = h;
    HubArm(h);
    return &h->Xfer;
}

/* Work context on a retained hub, before its worker service. */
int FhHubNeedsPoll(const struct _HUB *Hub)
{
    return Hub->PollAll != 0;
}

/* Work context after the deferred drain, for a still-kept hub. */
int FhHubStatusEnded(const struct _HUB *Hub)
{
    return !Hub->IntrActive && Hub->Xfer.Status == USB_ERR_ABORTED;
}
