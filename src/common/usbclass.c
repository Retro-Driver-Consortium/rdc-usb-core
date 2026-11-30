/*
 * usbclass.c - the class table: which class driver an interface goes to,
 * the clients offered every device, and the lists of detach, service and
 * tick calls, in place of the names usbcore.c called (design record 0008,
 * section 5). The walk over the interfaces (MarkClass, BindInterfaces) is
 * WINUSB 1.4's src/usbcore.c in the NT-line 1.3 snapshot, lines 843-926,
 * changed as docs/provenance/ranges.json lists; the table around it
 * is new.
 *
 * The hub class is the table's first entry, always. Every other entry is
 * registered by the embedder (UsbClassRegister). A build that registers
 * none binds hubs alone and logs every other device as having no driver
 * in this build: nothing here answers for a class that is not there.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "usbnt.h"

/* The hub's detach, its children's removal and its service are called by
   usbenum.c where USBNT calls them; the table only binds it. */
static const USB_CLASS_DRIVER UsbHubClass = {
    "hub", USB_CLASS_HUB, USB_CLASS_ANY, 0, 0, HubAttach, NULL, NULL, NULL, NULL
};

static const USB_CLASS_DRIVER *UsbClasses[USB_MAX_CLASSES] = { &UsbHubClass };
static int UsbClassCount = 1;

/* Worker context, before the first controller starts. A table already
   registered is answered USB_OK and not added again (design record 0054):
   a second entry would have each of its calls made twice. */
int UsbClassRegister(const USB_CLASS_DRIVER *Driver)
{
    int i;

    if (Driver == NULL) {
        return USB_ERR_PARAM;
    }
    for (i = 0; i < UsbClassCount; i++) {
        if (UsbClasses[i] == Driver) {
            return USB_OK;
        }
    }
    if (UsbClassCount >= USB_MAX_CLASSES) {
        return USB_ERR_PARAM;
    }
    UsbClasses[UsbClassCount++] = Driver;
    return USB_OK;
}

/* The entries the embedder registered, the hub not counted. */
int UsbClassRegistered(void)
{
    return UsbClassCount - 1;
}

/* Worker context: a device is enumerated and bound. */
void UsbClassArrival(USB_DEV *Dev)
{
    int i;

    for (i = 0; i < UsbClassCount; i++) {
        if (UsbClasses[i]->Arrival != NULL) {
            UsbClasses[i]->Arrival(Dev);
        }
    }
    /* the host's presentation of a device the hub class did not take
       (design record 0056, question 1161) */
    UsbDlArrival(Dev);
}

/* Worker context: every entry lets go of the device, in the order
   registered (USBNT's own order is audio, HID, storage, generic client,
   Realtek reader, video: usbcore.c 1224-1229). */
void UsbClassDetach(USB_DEV *Dev)
{
    int i;

    /* the host's absence notice first, then every pipe it left open closed
       (design record 0056, questions 1161 and 1163) */
    UsbDlDetach(Dev);
    for (i = 0; i < UsbClassCount; i++) {
        if (UsbClasses[i]->Detach != NULL) {
            UsbClasses[i]->Detach(Dev);
        }
    }
}

/* Worker context, after the hubs' service. */
void UsbClassService(void)
{
    int i;

    for (i = 0; i < UsbClassCount; i++) {
        if (UsbClasses[i]->Service != NULL) {
            UsbClasses[i]->Service();
        }
    }
}

/* Deferred context, after the poll (UsbTick). */
void UsbClassTick(void)
{
    int i;

    for (i = 0; i < UsbClassCount; i++) {
        if (UsbClasses[i]->Tick != NULL) {
            UsbClasses[i]->Tick();
        }
    }
}

/* every interface of class Class serves the class driver that took the device */
static void MarkClass(USB_DEV *Dev, UCHAR Class)
{
    const UCHAR *end = Dev->Config + Dev->ConfigLen;
    const UCHAR *d = Dev->Config;

    while ((d = UsbNextDesc(d, end)) != NULL) {
        if (d[1] == USB_DT_INTERFACE && d[0] >= 9 && d[5] == Class && d[2] < 32) {
            Dev->NativeIf |= 1UL << d[2];
        }
    }
}

void BindInterfaces(USB_DEV *Dev)
{
    const UCHAR *end = Dev->Config + Dev->ConfigLen;
    const UCHAR *d = Dev->Config;
    int bound = 0;
    int i;

    while ((d = UsbNextDesc(d, end)) != NULL) {
        int before = bound;
        const USB_CLASS_DRIVER *took = NULL;
        if (d[1] != USB_DT_INTERFACE || d[0] < 9 || d[3] != 0) {
            continue;
        }
        for (i = 0; i < UsbClassCount && took == NULL; i++) {
            const USB_CLASS_DRIVER *c = UsbClasses[i];
            if (c->Attach == NULL || c->Class == USB_CLASS_NONE || c->Class != d[5] ||
                (c->SubClass != USB_CLASS_ANY && c->SubClass != d[6])) {
                continue;
            }
            if (c->Attach(Dev, d, end) == USB_OK) {
                took = c;
                bound++;
            }
        }
        if (bound != before && d[2] < 32) {
            Dev->NativeIf |= 1UL << d[2];
            if (took->Flags & USB_CLASS_CLAIMS_ALL) {
                MarkClass(Dev, d[5]);       /* the control interface claimed its streaming interfaces */
            }
        }
    }
    if (!bound) {
        UsbLog(LOG_INFO, "device %u: no driver for this device%s\n", Dev->Index,
               UsbClassCount == 1 ? " (no class driver in this build)" : "");
    }
}
