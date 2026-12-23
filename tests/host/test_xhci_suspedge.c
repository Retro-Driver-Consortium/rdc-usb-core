/*
 * test_xhci_suspedge.c - host test of selective suspend's edge in the xHCI
 * core's device layer (src/xhci/xhci_suspedge.c, built only with
 * XHCI_SUSP; rdc-usb-windows's executor note, section 14.3), on a model
 * pipe, queue and ring and a fake suspend executor:
 *
 * - the Stop Endpoint completion's evidence (XhciSuspEdgeStopSeen): nothing
 *   read while the suspend does not watch the pipe, and the earlier answer
 *   left as it was; with the watch, the head TD untouched when it is a bulk
 *   or interrupt TD with nothing latched, the event at its first TRB, and
 *   either the invalid-length code or the plain Stopped code with that TRB's
 *   whole length left; touched or not first-TRB, a short-packet stop, a
 *   latched or isochronous TD, a control or isochronous pipe, an empty
 *   queue, a pointer off the ring and a residual that is not the whole
 *   length each answer 0, and an answer is written over an earlier one;
 * - the Device Notification Event's hook (XhciSuspEdgeNotification):
 *   nothing with the switch off (SuspOn 0), whatever the event; with it on,
 *   the event decoded (slot, notification type, interface) and handed to
 *   the executor's latch with the core controller, for a Function Wake and
 *   for any other type alike;
 * - a device's departure (XhciSuspEdgeDeviceGone): the executor's close
 *   called once with that device.
 *
 * xhci_suspedge.c is built in this unit with XHCI_SUSP defined
 * (XHCI_SUSPEDGE_C_PATH, so that an altered copy can be built in its
 * place), with the rings (xhci_ring.c), the transfer engine
 * (xhci_xfer.c), the tolerance rules (xhci_tol.c), the pipe's packet
 * rules (xhci_xpipe.c) and the suspend's pure rules (xhci_susp.c) linked;
 * the executor's two entries are fakes below that record what they were
 * given. Without XHCI_SUSP the file is empty and the layers' calls are
 * empty expressions: test_xhci_devev.c checks the hook does nothing then.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__WATCOMC__)
#pragma disable_message(202, 300)
#endif

#ifndef XHCI_SUSP
#define XHCI_SUSP 1
#endif

#ifndef XHCI_SUSPEDGE_C_PATH
#define XHCI_SUSPEDGE_C_PATH "../../src/xhci/xhci_suspedge.c"
#endif
#include XHCI_SUSPEDGE_C_PATH

static int Fails;
static int Checks;
static const char *Case = "";

#define CHECK(cond, what) \
    do { Checks++; if (!(cond)) { printf("FAIL %s: %s (line %d)\n", Case, what, __LINE__); Fails++; } } while (0)

#define RING_PA  0x0F001000UL
#define SLOT_A   5UL
#define DCI      2UL

/* ---- The fake executor -------------------------------------------- */

static int HostToken;
#define HOST ((struct _HCD_CONTROLLER *)&HostToken)

static ULONG NotifyCalls, NotifySlot, NotifyType, NotifyIface;
static PXHCI_CORE NotifyHost;
static ULONG GoneCalls;
static PHCD_USB_DEVICE GoneDev;

VOID XhciSuspNotificationLocked(PXHCI_CORE hc, ULONG slotId,
                               ULONG type, ULONG iface)
{
    NotifyCalls++;
    NotifyHost = hc;
    NotifySlot = slotId;
    NotifyType = type;
    NotifyIface = iface;
}

VOID XhciSuspDeviceGone(PXHCI_CORE hc, PHCD_USB_DEVICE dev)
{
    (void)hc;
    GoneCalls++;
    GoneDev = dev;
}

/* ---- The model ----------------------------------------------------- */

typedef struct _SG_BUFFER {
    USBPORT_SCATTER_GATHER_LIST List;
    USBPORT_SCATTER_GATHER_ELEMENT More[XHCI_XFER_MAX_DATA_TRBS];
} SG_BUFFER;

static XHCI_CORE Core;
static HCD_PIPE Pipe;
static XHCI_TRB Mem[32];
static XHCI_TRANSFER Xfers[8];
static SG_BUFFER Sg;
static XHCI_TRB Scratch[XHCI_XFER_MAX_CONTROL_TRBS];
static HCD_USB_DEVICE Dev;

static void reset_fake(void)
{
    memset(&Core, 0, sizeof(Core));
    memset(&Pipe, 0, sizeof(Pipe));
    memset(Xfers, 0, sizeof(Xfers));
    memset(&Dev, 0, sizeof(Dev));
    Core.Host = HOST;
    Dev.SlotId = SLOT_A;
    Pipe.Device = &Dev;
    Pipe.Dci = DCI;
    Pipe.TransferType = XHCI_PIPE_XFER_BULK;
    Pipe.MaxPacketSize = 64;
    Pipe.Queue = &Pipe.OwnQueue;
    Pipe.Ring = &Pipe.OwnRing;
    XhciRingInit(Pipe.Ring, Mem, RING_PA, 32, XHCI_RING_KIND_ENDPOINT);
    XhciXferQueueInit(Pipe.Queue);
    NotifyCalls = NotifySlot = NotifyType = NotifyIface = 0;
    NotifyHost = NULL;
    GoneCalls = 0;
    GoneDev = NULL;
}

/* A TD of `length` bytes in `nfrag` fragments; the record `which`. */
static PXHCI_TRANSFER td(ULONG which, ULONG length, ULONG nfrag)
{
    XHCI_NORMAL_REQUEST req;
    ULONG i, each, off;

    memset(&Sg, 0, sizeof(Sg));
    each = length / nfrag;
    for (i = 0, off = 0; i < nfrag; i++) {
        ULONG n = (i + 1 == nfrag) ? length - off : each;
        USBPORT_SCATTER_GATHER_ELEMENT *e =
            &Sg.List.SgElement[Sg.List.SgElementCount++];

        e->SgPhysicalAddressLo = 0x0C000000UL + 0x400000UL * i;
        e->SgTransferLength = n;
        e->SgOffset = off;
        off += n;
    }
    req.TransferLength = length;
    req.DirectionIn = 1;
    req.MaxPacketSize = 64;
    req.SgList = &Sg.List;
    req.TdSizeForm = XHCI_TD_SIZE_FORM_PACKETS;
    req.MaxDataTrbs = 0;
    req.PacketAlign = Core.Hc.PacketAlign;
    req.MaxBurstSize = 0;
    if (XhciXferSubmitNormal(Pipe.Queue, Pipe.Ring, &req, 1, &Xfers[which],
                             (PVOID)&Xfers[which], Scratch,
                             XHCI_XFER_MAX_CONTROL_TRBS) != XHCI_XFER_OK)
        return NULL;
    return &Xfers[which];
}

static void stop_event(XHCI_TRB *ev, ULONG pa, ULONG cc, ULONG residual)
{
    ev->Param0 = pa;
    ev->Param1 = 0;
    ev->Status = (residual & 0x00FFFFFFUL) | ((cc & 0xFFUL) << 24);
    ev->Control = (32UL << 10) | (DCI << 16) | (SLOT_A << 24);
}

/* The evidence for `cc` and `residual` at the TRB `index` of the ring. */
static ULONG evidence(ULONG index, ULONG cc, ULONG residual)
{
    XHCI_TRB ev;

    stop_event(&ev, XhciRingTrbPA(Pipe.Ring, index), cc, residual);
    Pipe.SuspStopWatch = 1;
    Pipe.SuspStopUntouched = 0xAAUL;
    XhciSuspEdgeStopSeen(&Pipe, &ev, cc);
    return Pipe.SuspStopUntouched;
}

/* ---- The Stop Endpoint's evidence ----------------------------------- */

static void case_not_watched(void)
{
    XHCI_TRB ev;
    PXHCI_TRANSFER t;

    Case = "stop: not watched";
    reset_fake();
    t = td(0, 8, 1);
    stop_event(&ev, XhciRingTrbPA(Pipe.Ring, t->FirstIndex),
               XHCI_CC_STOPPED_LENGTH_INVALID, 0);
    Pipe.SuspStopWatch = 0;
    Pipe.SuspStopUntouched = 0;
    XhciSuspEdgeStopSeen(&Pipe, &ev, XHCI_CC_STOPPED_LENGTH_INVALID);
    CHECK(Pipe.SuspStopUntouched == 0, "no watch: no evidence read");
    Pipe.SuspStopUntouched = 1;
    stop_event(&ev, 0, XHCI_CC_STOPPED, 0);
    XhciSuspEdgeStopSeen(&Pipe, &ev, XHCI_CC_STOPPED);
    CHECK(Pipe.SuspStopUntouched == 1, "no watch: the earlier answer kept");
}

static void case_head_padding(void)
{
    PXHCI_TRANSFER t;

    Case = "stop: leading pads";
    reset_fake();
    Pipe.Ring->Enqueue = Pipe.Ring->Dequeue = 29;
    Core.Hc.PacketAlign = 1;
    t = td(0, 90, 3);
    CHECK(t != NULL && t->PadCount == 2, "head TD has two leading pads");
    if (t == NULL || t->PadCount != 2)
        return;
    CHECK(evidence(t->PadIndex, XHCI_CC_STOPPED_LENGTH_INVALID, 0) == 1,
          "head pad is untouched with invalid length");
    CHECK(evidence(t->PadIndex + 1, XHCI_CC_STOPPED, 0) == 1,
          "interior head pad is untouched");
    CHECK(evidence(t->PadIndex + 1, XHCI_CC_STOPPED, 1) == 0,
          "pad cannot have a nonzero residue");
}

static void case_untouched(void)
{
    PXHCI_TRANSFER t;

    Case = "stop: untouched head";
    reset_fake();
    t = td(0, 8, 1);
    CHECK(t != NULL, "TD queued");
    CHECK(evidence(t->FirstIndex, XHCI_CC_STOPPED_LENGTH_INVALID, 0) == 1,
          "the invalid-length code at the first TRB: untouched");
    CHECK(evidence(t->FirstIndex, XHCI_CC_STOPPED_LENGTH_INVALID, 3) == 1,
          "the invalid length answers 1 whatever the residual says");
    CHECK(evidence(t->FirstIndex, XHCI_CC_STOPPED, 8) == 1,
          "Stopped with the whole 8 bytes left: untouched");
    CHECK(evidence(t->FirstIndex, XHCI_CC_STOPPED, 7) == 0,
          "Stopped with one byte moved: touched");
    CHECK(evidence(t->FirstIndex, XHCI_CC_STOPPED, 0) == 0,
          "Stopped with nothing left: touched");
    CHECK(evidence(t->FirstIndex, XHCI_CC_STOPPED, 9) == 0,
          "Stopped with more left than the TRB held: not the whole length");
    CHECK(evidence(t->FirstIndex, XHCI_CC_STOPPED_SHORT_PACKET, 8) == 0,
          "Stopped - Short Packet: never untouched");
    CHECK(evidence(t->FirstIndex, XHCI_CC_SUCCESS, 8) == 0,
          "a code that is no stop: 0");
    CHECK(evidence(t->FirstIndex, XHCI_CC_STALL, 8) == 0, "another code: 0");

    /* the pointer's low bits are not part of the address */
    {
        XHCI_TRB ev;

        stop_event(&ev, XhciRingTrbPA(Pipe.Ring, t->FirstIndex) | 0x5UL,
                   XHCI_CC_STOPPED, 8);
        Pipe.SuspStopWatch = 1;
        Pipe.SuspStopUntouched = 0;
        XhciSuspEdgeStopSeen(&Pipe, &ev, XHCI_CC_STOPPED);
        CHECK(Pipe.SuspStopUntouched == 1,
              "the pointer's four low bits masked before the lookup");
    }

    /* an interrupt TD is as a bulk one */
    Pipe.TransferType = XHCI_PIPE_XFER_INTERRUPT;
    CHECK(evidence(t->FirstIndex, XHCI_CC_STOPPED, 8) == 1,
          "an interrupt pipe's TD: untouched");
}

static void case_not_head_first_trb(void)
{
    PXHCI_TRANSFER a, b;

    Case = "stop: where the event is";
    reset_fake();
    a = td(0, 160, 3);
    b = td(1, 8, 1);
    CHECK(a != NULL && b != NULL && a->TrbCount == 3, "a three-TRB TD and one behind");
    /* TRB 0 is 53 bytes, the first of the head */
    CHECK(evidence(a->FirstIndex, XHCI_CC_STOPPED, 53) == 1,
          "the first TRB's whole length left (53 of 160): untouched");
    CHECK(evidence(a->FirstIndex, XHCI_CC_STOPPED, 160) == 0,
          "the whole TD's length is not the first TRB's");
    CHECK(evidence(a->FirstIndex, XHCI_CC_STOPPED, 52) == 0,
          "a byte of the first TRB moved");
    CHECK(evidence(a->FirstIndex + 1, XHCI_CC_STOPPED, 53) == 0,
          "the second TRB of the head: the first was passed");
    CHECK(evidence(a->FirstIndex + 1, XHCI_CC_STOPPED_LENGTH_INVALID, 0) == 0,
          "the invalid-length code on the second TRB: not untouched either");
    CHECK(evidence(b->FirstIndex, XHCI_CC_STOPPED, 8) == 0,
          "the event on the next TD's first TRB: not the head's");
    CHECK(evidence(b->FirstIndex, XHCI_CC_STOPPED_LENGTH_INVALID, 0) == 0,
          "and the same with the invalid-length code");
    CHECK(evidence(20, XHCI_CC_STOPPED, 8) == 0,
          "a TRB inside no TD: no evidence");
}

static void case_pointer_off_ring(void)
{
    XHCI_TRB ev;
    PXHCI_TRANSFER t;

    Case = "stop: a pointer that is not the ring's";
    reset_fake();
    t = td(0, 8, 1);
    (void)t;
    Pipe.SuspStopWatch = 1;
    Pipe.SuspStopUntouched = 1;
    stop_event(&ev, 0, XHCI_CC_STOPPED_LENGTH_INVALID, 0);
    XhciSuspEdgeStopSeen(&Pipe, &ev, XHCI_CC_STOPPED_LENGTH_INVALID);
    CHECK(Pipe.SuspStopUntouched == 0, "a zero pointer: 0, written over the earlier 1");
    Pipe.SuspStopUntouched = 1;
    stop_event(&ev, 0x0E000000UL, XHCI_CC_STOPPED_LENGTH_INVALID, 0);
    XhciSuspEdgeStopSeen(&Pipe, &ev, XHCI_CC_STOPPED_LENGTH_INVALID);
    CHECK(Pipe.SuspStopUntouched == 0, "another ring's address: 0");
    Pipe.SuspStopUntouched = 1;
    stop_event(&ev, RING_PA + 32UL * XHCI_TRB_BYTES,
               XHCI_CC_STOPPED_LENGTH_INVALID, 0);
    XhciSuspEdgeStopSeen(&Pipe, &ev, XHCI_CC_STOPPED_LENGTH_INVALID);
    CHECK(Pipe.SuspStopUntouched == 0, "the address just past the ring: 0");
}

static void case_head_kinds(void)
{
    PXHCI_TRANSFER t;

    Case = "stop: the head's kind";
    reset_fake();
    /* no TD at all */
    CHECK(evidence(0, XHCI_CC_STOPPED_LENGTH_INVALID, 0) == 0,
          "an empty queue: no evidence");

    /* a latched length: the head moved data */
    reset_fake();
    t = td(0, 8, 1);
    t->Flags |= XHCI_XFER_FLAG_LENGTH_FIXED;
    CHECK(evidence(t->FirstIndex, XHCI_CC_STOPPED, 8) == 0,
          "a TD whose length is latched: touched");
    CHECK(evidence(t->FirstIndex, XHCI_CC_STOPPED_LENGTH_INVALID, 0) == 0,
          "latched, with the invalid-length code: touched");

    /* an isochronous TD */
    reset_fake();
    t = td(0, 8, 1);
    t->Flags |= XHCI_XFER_FLAG_ISOCH;
    CHECK(evidence(t->FirstIndex, XHCI_CC_STOPPED, 8) == 0,
          "an isochronous TD: no evidence");
    CHECK(evidence(t->FirstIndex, XHCI_CC_STOPPED_LENGTH_INVALID, 0) == 0,
          "isochronous, invalid-length code: no evidence");

    /* both flags at once and one of them with others */
    reset_fake();
    t = td(0, 8, 1);
    t->Flags |= XHCI_XFER_FLAG_FAILED | XHCI_XFER_FLAG_SHORT_DEFERRED;
    CHECK(evidence(t->FirstIndex, XHCI_CC_STOPPED, 8) == 1,
          "flags that are not the length's or the isochronous one do not count");

    /* the pipe's type */
    reset_fake();
    t = td(0, 8, 1);
    Pipe.TransferType = XHCI_PIPE_XFER_CONTROL;
    CHECK(evidence(t->FirstIndex, XHCI_CC_STOPPED, 8) == 0, "a control pipe: no evidence");
    Pipe.TransferType = XHCI_PIPE_XFER_ISOCH;
    CHECK(evidence(t->FirstIndex, XHCI_CC_STOPPED, 8) == 0, "an isochronous pipe: no evidence");
    CHECK(evidence(t->FirstIndex, XHCI_CC_STOPPED_LENGTH_INVALID, 0) == 0,
          "an isochronous pipe, invalid-length code: no evidence");
    Pipe.TransferType = XHCI_PIPE_XFER_BULK;
    CHECK(evidence(t->FirstIndex, XHCI_CC_STOPPED, 8) == 1, "bulk again: untouched");
}

static void case_zero_length(void)
{
    PXHCI_TRANSFER t;

    Case = "stop: a zero-length TD";
    reset_fake();
    t = td(0, 0, 1);
    CHECK(t != NULL && t->TrbCount == 1, "one zero-length TRB");
    CHECK(evidence(t->FirstIndex, XHCI_CC_STOPPED, 0) == 1,
          "nothing asked, nothing left: untouched, the whole zero length");
    CHECK(evidence(t->FirstIndex, XHCI_CC_STOPPED, 1) == 0,
          "any residual is not the TRB's length");
}

/* ---- The Device Notification Event's hook -------------------------- */

static void dn_event(XHCI_TRB *ev, ULONG slot, ULONG type, ULONG iface)
{
    ev->Param0 = (type << 4) | (iface << 8);
    ev->Param1 = 0;
    ev->Status = 0;
    ev->Control = (XHCI_TRB_TYPE_DEVICE_NOTIFICATION << 10) | (slot << 24);
}

static void case_notification(void)
{
    XHCI_TRB ev;

    Case = "notification";
    reset_fake();
    Core.SuspOn = 0;
    dn_event(&ev, 3, XHCI_DN_TYPE_FUNCTION_WAKE, 2);
    XhciSuspEdgeNotification(&Core, &ev);
    CHECK(NotifyCalls == 0, "RdcUsbSelectiveSuspend 0: the event kept to its count");

    Core.SuspOn = 1;
    XhciSuspEdgeNotification(&Core, &ev);
    CHECK(NotifyCalls == 1, "the hook on: handed to the latch once");
    CHECK(NotifyHost == &Core, "with the core controller");
    CHECK(NotifySlot == 3, "the slot decoded from the control");
    CHECK(NotifyType == XHCI_DN_TYPE_FUNCTION_WAKE, "the type decoded");
    CHECK(NotifyIface == 2, "the interface decoded");

    dn_event(&ev, 31, 5, 0x7F);
    XhciSuspEdgeNotification(&Core, &ev);
    CHECK(NotifyCalls == 2 && NotifySlot == 31 && NotifyType == 5 &&
              NotifyIface == 0x7F,
          "another type is handed over too, the executor to decide");
    dn_event(&ev, 0, 0, 0);
    XhciSuspEdgeNotification(&Core, &ev);
    CHECK(NotifyCalls == 3 && NotifySlot == 0 && NotifyType == 0 && NotifyIface == 0,
          "a zero event handed over as zeros");

    Core.SuspOn = 0;
    XhciSuspEdgeNotification(&Core, &ev);
    CHECK(NotifyCalls == 3, "switched off again: nothing");
}

static void case_device_gone(void)
{
    Case = "device gone";
    reset_fake();
    XhciSuspEdgeDeviceGone(&Core, &Dev);
    CHECK(GoneCalls == 1 && GoneDev == &Dev,
          "the executor's close called once with the device");
    XhciSuspEdgeDeviceGone(&Core, NULL);
    CHECK(GoneCalls == 2 && GoneDev == NULL, "and with whatever it is given");
}

int main(int argc, char **argv)
{
    (void)argv;
    if (argc > 1)
        puts("test_xhci_suspedge");
    case_not_watched();
    case_untouched();
    case_head_padding();
    case_not_head_first_trb();
    case_pointer_off_ring();
    case_head_kinds();
    case_zero_length();
    case_notification();
    case_device_gone();
    printf("test_xhci_suspedge: %d checks, %d failures\n", Checks, Fails);
    return Fails != 0;
}
