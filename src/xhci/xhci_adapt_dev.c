/*
 * xhci_adapt_dev.c - the xHCI core's adapter to the host contract, its
 * device layer (design record 0061, section 4, step 4; xhci_adapt.h).
 * Linked only by a host of the contract, with xhci_adapt.c. Written new.
 *
 * The members RdcuDevControl, RdcuDevControlData, RdcuDevInfo and
 * RdcuDevPipe0 of the table RdcuCoreXhci (xhci_adapt.c), over the core's
 * thread control transfers (xhci_enumctl.c, HcdThreadControlOutcome and
 * HcdThreadControlSoft) and its device record; the limits the submit holds
 * a transfer to; and the words of a device's host part that the
 * presentation upcalls of xhci_adapt.c set before the host is told.
 *
 * Design record 0071, section 3: the members RdcuPipeOpen, RdcuPipeClose,
 * RdcuDevSelectAlt, RdcuPipeReset, RdcuDevReset and RdcuDevSelectConfig,
 * over the configuration's functions of xhci_cfgctl.c that rdc-usb-
 * windows's rdcuxhci.sys calls (hcdCfgSelectOnce, hcdCfgSelectInterface,
 * hcdCfgReset, hcdCfgResetPort, hcdCfgStreamsClose, HcdCfgCycle) and the
 * enumeration's cycle (HcdEnumCycle); the presentation's configuration for
 * a host that does not select it; the absence told inside a failed port
 * reset or a cycle; and the part's RdcuXhciDevUsbd (rdcuxhc.h).
 *
 * A device's handle is its host part, the record's own being laid out
 * before it (record 0061, section 3; question 1267). Locks: the
 * controller lock, taken here only to write the absence's word and a port
 * reset's gate (record 0071), and never held across a call of the core, a
 * wait or an upcall; the core's control transfer takes it itself.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "xhci_adapt.h"
#include "xhci_hw.h"
#include "xhci_enumctl.h"
#include "xhci_hubctl.h"
#include "xhci_cfgctl.h"
#include "xhci_xferio.h"
#include "rdcuxhc.h"
#include "rdcustream.h"
#include "rdcu_streams.h"

/* The number the next presentation gives (RDCU_DEV_INFO.Generation): one
 * count for every controller of the image, so that no two presentations
 * of one handle's storage share a number until it wraps. */
static volatile RDCU_U32 xhciAdaptDevGen;

/* A device handle's host part and its controller object. Context: any. */
#define xhciAdaptDh(dev)    ((PHCD_DEVICE_HOST)(PVOID)(dev))
#define xhciAdaptDevObj(dh) ((PXHCI_ADAPT_CTL)(PVOID)(dh)->Head.Ctl)

/* ---- The presentation's words (record 0061, "Step 4 as built") ------- */

/*
 * Before RdcuSvcDevPresent: the host may call RdcuDevInfo from inside the
 * upcall, so what it answers is set first. The device is no longer absent;
 * it takes the next generation; and its serial number's string descriptor
 * is made again from the core's serial id, which the core reads once per
 * enumeration before the device's first presentation (HcdDeviceReadSerial):
 * a usable serial id holds only characters 0x21 to 0x7E, each a UTF-16 code
 * unit of the descriptor as read (XhciFuncSerialId), so the descriptor made
 * here has the same characters (question 1265). No usable serial id, no
 * descriptor. Context: work.
 */
VOID XhciAdaptDevPresenting(PHCD_USB_DEVICE dev)
{
    PHCD_DEVICE_HOST dh;
    ULONG n;

    dh = dev->Host;
    n = 0;
    if (dev->SerialState == HCD_SERIAL_OK) {
        while (n < XHCI_SERIAL_ID_CHARS && dev->SerialId[n] != '\0') {
            dh->Serial[2 + 2 * n] = (UCHAR)dev->SerialId[n];
            dh->Serial[3 + 2 * n] = 0;
            n++;
        }
    }
    if (n != 0) {
        dh->Serial[0] = (UCHAR)(2 + 2 * n);
        dh->Serial[1] = 3;
        dh->SerialLength = 2 + 2 * n;
    } else {
        dh->SerialLength = 0;
    }
    /* Never 0: the generation is also the core's PdoGroup for a device the
     * host presented (xhci_adapt.c, HcdDevicePdoCreate), where 0 is no
     * group. The count passes over 0 when it wraps. */
    dh->Generation = (ULONG)RdcuSvcAtomicAdd(&xhciAdaptDevGen, 1);
    if (dh->Generation == 0) {
        dh->Generation = (ULONG)RdcuSvcAtomicAdd(&xhciAdaptDevGen, 1);
    }
    dh->Absent = 0;
    /* Design record 0071: a presentation starts with no selection failed,
     * no reset running and no absence told. */
    dh->Unsettled = 0;
    dh->UnsettledIf = 0;
    dh->Reset = 0;
    dh->Gate = XHCI_ADAPT_GATE_OPEN;
    dh->AbsentTold = 0;
    dh->AbsentTicket = 0;
}

/* Before RdcuSvcDevAbsent: from here RdcuDevInfo answers RDCU_E_GONE,
 * RdcuDevControl RDCU_CTL_NOT_SENT and the submit RDCU_E_GONE, which
 * reads the word under the controller lock it is written under here
 * (design record 0071: the absence a reset or a cycle tells comes before
 * the core's teardown). Context: work; no lock held. */
VOID XhciAdaptDevAbsenting(PHCD_USB_DEVICE dev)
{
    PXHCI_CORE core;
    XHCI_LOCK_WORD w;

    core = xhciAdaptDevObj(dev->Host)->Core;
    XhciControllerLockAcquire(&core->Hc, &w);
    dev->Host->Absent = 1;
    XhciControllerLockRelease(&core->Hc, w);
}

/* ---- The members ---------------------------------------------------- */

/*
 * Whether a control transfer may be sent on the controller: admitted (the
 * core's start opened admission, and its release has not closed it), not
 * shut, with a scratch, between a start that answered RDCU_OK and its stop
 * (the controller object's Started, step 3), not gone (its Gone: the
 * stop's gone or the cancel word's RDCU_CANCEL_GONE as the work entry last
 * read it), and the cancel word clear now: the host sets it on a surprise
 * removal and before a stop, and may do so while the work entry is inside
 * an upcall from which this is called, before Gone is written. Context:
 * work.
 */
static RDCU_BOOL xhciAdaptDevSendable(PXHCI_ADAPT_CTL obj)
{
    PXHCI_CORE core;

    core = obj->Core;
    return (obj->Started && !obj->Gone &&
            RdcuSvcWaitCancelled(obj->Host) == RDCU_CANCEL_NONE &&
            core->CtlAdmitted && !core->ShutLatched &&
            core->ScratchVa != NULL)
               ? RDCU_TRUE
               : RDCU_FALSE;
}

/*
 * RdcuDevControl: the core's thread control transfer on the device's
 * endpoint 0 into the controller's scratch (record 0050, section 4, row
 * G14). The policy "recover" is HcdThreadControlOutcome, whose transfer
 * past its deadline asks the controller's recovery; "withdraw" is the
 * door's form, HcdThreadControlSoft, which withdraws such a transfer from
 * endpoint 0 where that can be done and answers RDCU_CTL_NOT_SENT, for any
 * request (design record 0071, section 3.8; question 1458, superseding
 * question 1264's limit to the door's GET_DESCRIPTOR). Refused
 * with RDCU_CTL_NOT_SENT and nothing sent: a SETUP whose wLength is not
 * length, an OUT with a data stage, a data stage past the scratch's
 * control part (HCD_SCRATCH_CONTROL_BYTES), a policy not RDCU_CTL_POLICY_*,
 * a device whose absence notice has begun, a port reset's gate but in its
 * Restore (record 0071, section 3.5), and a controller on which none
 * may be sent (xhciAdaptDevSendable). The core's outcomes
 * are the contract's (HCD_CTL_*, RDCU_CTL_*). The scratch's count kept for
 * RdcuDevControlData is that of an IN the device took, else 0. Context:
 * work, the controller's work sequence; no lock held. May wait.
 */
RDCU_U32 XhciAdaptDevControl(RDCU_DEV *dev, const RDCU_U8 *setup,
                             RDCU_U32 length, RDCU_U32 policy,
                             RDCU_U32 *bytes)
{
    PHCD_DEVICE_HOST dh;
    PXHCI_ADAPT_CTL obj;
    PXHCI_CORE core;
    UCHAR type;
    UCHAR request;
    USHORT value;
    USHORT index;
    USHORT wlength;
    ULONG got;
    ULONG outcome;

    if (bytes != RDCU_NULL) {
        *bytes = 0;
    }
    if (dev == RDCU_NULL) {
        return RDCU_CTL_NOT_SENT;
    }
    dh = xhciAdaptDh(dev);
    obj = xhciAdaptDevObj(dh);
    core = obj->Core;
    /* Every call, refused or not, leaves nothing of an earlier one to
     * copy. */
    obj->CtlBytes = 0;
    if (setup == RDCU_NULL) {
        return RDCU_CTL_NOT_SENT;
    }
    type = setup[0];
    request = setup[1];
    value = (USHORT)(setup[2] | (setup[3] << 8));
    index = (USHORT)(setup[4] | (setup[5] << 8));
    wlength = (USHORT)(setup[6] | (setup[7] << 8));
    if ((ULONG)wlength != (ULONG)length ||
        length > HCD_SCRATCH_CONTROL_BYTES ||
        ((type & 0x80) == 0 && length != 0) ||
        (policy != RDCU_CTL_POLICY_RECOVER &&
         policy != RDCU_CTL_POLICY_WITHDRAW)) {
        return RDCU_CTL_NOT_SENT;
    }
    if (dh->Absent || !xhciAdaptDevSendable(obj) ||
        (dh->Gate != XHCI_ADAPT_GATE_OPEN &&
         dh->Gate != XHCI_ADAPT_GATE_RESTORE)) {
        return RDCU_CTL_NOT_SENT;
    }
    got = 0;
    if (policy == RDCU_CTL_POLICY_WITHDRAW) {
        outcome = HcdThreadControlSoft(core, dh->Dev, type, request, value,
                                       index, (ULONG)length, &got);
    } else {
        outcome = HcdThreadControlOutcome(core, dh->Dev, type, request,
                                          value, index, (ULONG)length,
                                          &got);
    }
    if (got > (ULONG)length) {
        got = (ULONG)length;
    }
    if (bytes != RDCU_NULL) {
        *bytes = (RDCU_U32)got;
    }
    switch (outcome) {
    case HCD_CTL_DONE:
        /* An OUT has no data stage here, so its count, clipped, is 0. */
        obj->CtlBytes = (RDCU_U32)got;
        return RDCU_CTL_DONE;
    case HCD_CTL_STALLED:
        return RDCU_CTL_STALLED;
    case HCD_CTL_FAILED:
        return RDCU_CTL_FAILED;
    case HCD_CTL_ABANDONED:
        return RDCU_CTL_ABANDONED;
    default:
        return RDCU_CTL_NOT_SENT;
    }
}

/* RdcuDevControlData: at most max bytes of the last IN control transfer's
 * data out of the controller's scratch, which the next control transfer
 * on the controller reuses. Context: work; no lock held. Never waits. */
RDCU_U32 XhciAdaptDevControlData(RDCU_DEV *dev, void *buffer, RDCU_U32 max)
{
    PXHCI_ADAPT_CTL obj;
    const UCHAR *from;
    UCHAR *to;
    RDCU_U32 n;
    RDCU_U32 i;

    if (dev == RDCU_NULL || buffer == RDCU_NULL) {
        return 0;
    }
    obj = xhciAdaptDevObj(xhciAdaptDh(dev));
    from = (const UCHAR *)obj->Core->ScratchVa;
    if (from == NULL) {
        return 0;
    }
    n = obj->CtlBytes;
    if (n > max) {
        n = max;
    }
    to = (UCHAR *)buffer;
    for (i = 0; i < n; i++) {
        to[i] = from[i];
    }
    return n;
}

/* The configuration descriptor a client's endpoints point into (record
 * 0071, section 3.1): the core's copy of the selected one while a
 * configuration is selected, else the one read at enumeration, with its
 * length; NULL and 0 for none. Context: any. */
static const UCHAR *xhciAdaptConfigOf(PHCD_USB_DEVICE d, PULONG length)
{
    if (d->ConfigValue != 0 && d->Selected != NULL) {
        *length = d->SelectedLength;
        return d->Selected;
    }
    *length = (d->Config != NULL) ? d->ConfigLength : 0;
    return d->Config;
}

/* The contract's speed of the core's class (XHCI_SPEED_*), SuperSpeedPlus
 * told by the device's rate; an unknown class, which a device the core
 * presents does not have, read as full speed. Context: any. */
static RDCU_U32 xhciAdaptSpeedOf(ULONG cls, ULONG plus)
{
    switch (cls) {
    case XHCI_SPEED_LOW:
        return RDCU_SPEED_LOW;
    case XHCI_SPEED_HIGH:
        return RDCU_SPEED_HIGH;
    case XHCI_SPEED_SUPER:
        return plus ? RDCU_SPEED_SUPER_PLUS : RDCU_SPEED_SUPER;
    default:
        return RDCU_SPEED_FULL;
    }
}

/*
 * RdcuDevInfo (P1 and P9): the device record's fields and the adapter's
 * limits. Speed from the record's Protocol Speed ID through the core's
 * decoding (HcdDeviceSpeedClass); the device descriptor; the
 * configuration descriptor: the core's copy of the one selected while a
 * configuration is (design record 0071, section 3.1), else the one read at
 * enumeration (xhciAdaptConfigOf); the place: at a root port
 * (its port object no hub's), that port, no parent and route 0; behind a
 * hub, the port on the hub (the port object's Number), the hub's device's
 * handle as Parent and the record's Route String, the Slot Context's
 * (HCD_USB_DEVICE.Route), whose form (each tier's port in four bits, the
 * tier nearest the root port in the lowest) is RDCU_FAIL_PLACE.Route's; the
 * presentation's generation and serial descriptor; and the limits of
 * question 1266: MaxTransfer and SgMax XHCI_ADAPT_MAX_TRANSFER,
 * MaxControl XHCI_ADAPT_MAX_CONTROL, QueueOk (a pipe's transfers wait in
 * order for a record, record 0061, section 6) and IsoOk RDCU_TRUE (an
 * isochronous endpoint is opened as any other, record 0071, section 3.2,
 * ending question 1266's limit). The transaction translators (0.19, record 0066): HubMtt
 * for a hub whose slot the core marked with its multi-TT interface
 * enabled (hcdHubConfigure: the record's HubMtt, set with HubMarked before
 * the hub's presentation), and TtPort the record's Parent (TT) Port
 * Number, given at the device's place behind a high-speed hub
 * (HcdHubPlace) and 0 elsewhere. Context: any. Never waits.
 */
RDCU_STATUS XhciAdaptDevInfo(RDCU_DEV *dev, RDCU_DEV_INFO *info)
{
    PHCD_DEVICE_HOST dh;
    PHCD_USB_DEVICE d;
    PXHCI_CORE core;
    PHCD_PORT port;
    PHCD_USB_DEVICE hub;
    UCHAR *b;
    ULONG i;
    ULONG length;
    ULONG offset;

    if (dev == RDCU_NULL || info == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    dh = xhciAdaptDh(dev);
    if (dh->Absent) {
        return RDCU_E_GONE;
    }
    d = dh->Dev;
    core = xhciAdaptDevObj(dh)->Core;
    b = (UCHAR *)info;
    for (i = 0; i < sizeof(RDCU_DEV_INFO); i++) {
        b[i] = 0;
    }
    info->Speed = xhciAdaptSpeedOf(HcdDeviceSpeedClass(core, d), d->Plus);
    for (i = 0; i < sizeof(info->Device); i++) {
        info->Device[i] = d->DeviceDesc[i];
    }
    info->Config = xhciAdaptConfigOf(d, &length);
    info->ConfigLength = (RDCU_U32)length;
    port = (d->Location != 0 && d->Location <= HCD_PORT_COUNT)
               ? &core->Ports[d->Location - 1]
               : NULL;
    if (port != NULL && port->Hub != NULL) {
        info->Port = (RDCU_U32)port->Number;
        hub = port->Hub->Device;
        info->Parent = (hub != NULL) ? (RDCU_DEV *)(PVOID)hub->Host
                                     : (RDCU_DEV *)RDCU_NULL;
        info->Route = (RDCU_U32)d->Route;
    } else {
        info->Port = (RDCU_U32)d->Port;
        info->Parent = (RDCU_DEV *)RDCU_NULL;
        info->Route = 0;
    }
    info->Serial = (dh->SerialLength != 0) ? (const RDCU_U8 *)dh->Serial
                                           : (const RDCU_U8 *)RDCU_NULL;
    info->SerialLength = (RDCU_U32)dh->SerialLength;
    info->Generation = (RDCU_U32)dh->Generation;
    info->MaxTransfer = XHCI_ADAPT_MAX_TRANSFER;
    info->SgMax = XHCI_ADAPT_MAX_TRANSFER;
    info->IsoOk = RDCU_TRUE;
    info->QueueOk = RDCU_TRUE;
    info->MaxControl = XHCI_ADAPT_MAX_CONTROL;
    info->HubMtt = (d->Hub != NULL && d->HubMarked != 0 && d->HubMtt != 0)
                       ? RDCU_TRUE
                       : RDCU_FALSE;
    info->TtPort = (RDCU_U32)d->TtPort;
    /* 0.51 (record 0127): the controller chose the address, and says it in
     * the Slot Context of the output context (xHCI 1.2, section 6.2.2) */
    if (d->SlotId != 0 && d->SlotId <= XHCI_MAX_SLOTS &&
        XhciSlotContextOffset(&core->Hc.Layout, d->SlotId, &offset) ==
            XHCI_LAYOUT_OK) {
        i = XhciCommonAt(&core->Hc, offset)[3];
        if (XHCI_SLOT_GET_STATE(i) >= XHCI_SLOT_STATE_ADDRESSED) {
            info->Address = XHCI_SLOT_GET_ADDRESS(i);
        }
    }
    return RDCU_OK;
}

/* RdcuDevPipe0: the default pipe's host part, laid out with the device's
 * and set by HcdIoPipeInitEp0 before the record was published. Context:
 * any. Never waits. */
RDCU_PIPE *XhciAdaptDevPipe0(RDCU_DEV *dev)
{
    if (dev == RDCU_NULL) {
        return (RDCU_PIPE *)RDCU_NULL;
    }
    return (RDCU_PIPE *)(PVOID)xhciAdaptDh(dev)->Dev->Ep0Pipe.Host;
}

/* ---- The selections, the pipes and the resets (design record 0071) --- */

/*
 * Each member below is a work-context call on the controller's work
 * sequence, no lock held, waiting as the configuration's functions wait
 * (record 0071, section 3). A device's host part counts the calls running
 * (Calls), nested in a port reset's upcalls, and keeps the USBD status the
 * outermost one ended with (Usbd, rdcuxhc.h's RdcuXhciDevUsbd; section
 * 3.6): the core function's, finalized by hcdCfgSelectAnswer for a select,
 * or the USBD form of a refusal the adapter made before it.
 */

/* A pipe handle's host part. Context: any. */
#define xhciAdaptPh(pipe)   ((PHCD_PIPE_HOST)(PVOID)(pipe))

/* `n` bytes at `p` zeroed (no C runtime here). Context: any. */
static VOID xhciAdaptZero(PVOID p, ULONG n)
{
    PUCHAR b;
    ULONG i;

    b = (PUCHAR)p;
    for (i = 0; i < n; i++) {
        b[i] = 0;
    }
}

/* The USBD form of an answer the adapter gave itself (section 3.6).
 * Context: any. */
static LONG xhciAdaptUsbdOf(RDCU_STATUS st)
{
    switch (st) {
    case RDCU_OK:
        return XHCI_USBD_STATUS_SUCCESS;
    case RDCU_E_PARAM:
    case RDCU_E_NOT_SUPPLIED:
        return HCD_USBD_INVALID_PARAMETER;
    case RDCU_E_BUSY:
        return HCD_USBD_ERROR_BUSY;
    case RDCU_E_GONE:
        return HCD_USBD_DEVICE_GONE;
    case RDCU_E_NOMEM:
        return HCD_USBD_NO_MEMORY;
    case RDCU_E_NOBW:
        return XHCI_USBD_STATUS_NO_BANDWIDTH;
    case RDCU_E_CANCELLED:
        return HCD_USBD_CANCELED;
    default:
        return HCD_USBD_INTERNAL_HC_ERROR;
    }
}

/* The contract's answer of a core function's USBD status once something
 * may have changed (sections 3.1 and 3.3): never RDCU_E_PARAM, which
 * rdc-usb-function-drivers' adapter reads as nothing changed. Context: any. */
static RDCU_STATUS xhciAdaptStatusOf(LONG usbd)
{
    if (usbd == XHCI_USBD_STATUS_SUCCESS) {
        return RDCU_OK;
    }
    if (usbd == XHCI_USBD_STATUS_NO_BANDWIDTH) {
        return RDCU_E_NOBW;
    }
    if (usbd == HCD_USBD_NO_MEMORY) {
        return RDCU_E_NOMEM;
    }
    if (usbd == HCD_USBD_DEVICE_GONE) {
        return RDCU_E_GONE;
    }
    if (usbd == HCD_USBD_CANCELED) {
        return RDCU_E_CANCELLED;
    }
    return RDCU_E_IO;
}

/* A device-layer call begun and ended (section 3.6): the outermost end
 * keeps its USBD status. Context: work. */
static VOID xhciAdaptEnter(PHCD_DEVICE_HOST dh)
{
    dh->Calls++;
}

static RDCU_STATUS xhciAdaptLeave(PHCD_DEVICE_HOST dh, RDCU_STATUS st,
                                  LONG usbd)
{
    if (dh->Calls != 0) {
        dh->Calls--;
    }
    if (dh->Calls == 0) {
        dh->Usbd = (RDCU_U32)usbd;
    }
    return st;
}

/* The adapter's own refusal, nothing done: RDCU_E_GONE once the absence
 * notice has begun or on a controller on which nothing may be sent;
 * RDCU_E_BUSY inside a port reset's gate but at the step `passes` names
 * (XHCI_ADAPT_GATE_OPEN: none). RDCU_OK otherwise. Context: work. */
static RDCU_STATUS xhciAdaptRefused(PHCD_DEVICE_HOST dh, ULONG passes)
{
    if (dh->Absent || !xhciAdaptDevSendable(xhciAdaptDevObj(dh))) {
        return RDCU_E_GONE;
    }
    if (dh->Gate != XHCI_ADAPT_GATE_OPEN && dh->Gate != passes) {
        return RDCU_E_BUSY;
    }
    return RDCU_OK;
}

/* A port reset's gate moved to its next step, under the controller lock,
 * under which the submit and the cancels read it (xhci_adapt.c).
 * Context: work; no lock held. */
static VOID xhciAdaptGateSet(PHCD_DEVICE_HOST dh, ULONG gate)
{
    PXHCI_CORE core;
    XHCI_LOCK_WORD w;

    core = xhciAdaptDevObj(dh)->Core;
    XhciControllerLockAcquire(&core->Hc, &w);
    dh->Gate = gate;
    XhciControllerLockRelease(&core->Hc, w);
}

/* Whether a descriptor of the configuration `c` (`length` bytes) begins at
 * `offset`, is an endpoint descriptor of at least 7 bytes and follows an
 * interface descriptor, whose number and alternate are given (section
 * 3.2). The walk stops at a bLength below 2 or past the end. Context:
 * any. */
static ULONG xhciAdaptEndpointAt(const UCHAR *c, ULONG length, ULONG offset,
                                 PULONG number, PULONG alternate)
{
    ULONG at;
    ULONG len;
    ULONG seen;

    seen = 0;
    at = 0;
    while (at + 2 <= length) {
        len = c[at];
        if (len < 2 || at + len > length) {
            return 0;
        }
        if (at == offset) {
            return (seen && c[at + 1] == 5 && len >= 7) ? 1UL : 0UL;
        }
        if (c[at + 1] == 4 && len >= 9) {
            *number = c[at + 2];
            *alternate = c[at + 3];
            seen = 1;
        }
        if (at > offset) {
            return 0;
        }
        at += len;
    }
    return 0;
}

/*
 * RdcuPipeOpen (section 3.2; question 1451): the endpoint a descriptor of
 * RdcuDevInfo's Config names, of its interface's selected alternate or
 * reserved by the adapter's selection that stands (ResRec, with the pair's
 * interface and alternate), taken at its DCI (bEndpointAddress) as its
 * record stands, with no command: the handle the record's host part
 * (RdcuXhciPipeHandle), its Opened set. RDCU_E_PARAM, nothing done: a
 * pointer outside Config or not at an endpoint descriptor, endpoint 0, an
 * endpoint of another alternate and not reserved, a pipe already open.
 * RDCU_E_IO: no record for the endpoint, or its record paused or closed,
 * or the device or the interface unsettled (section 3.0), until a select
 * of it succeeds. In a port reset's Restore, the record kept through the
 * reset, the same handle. Context: work.
 */
RDCU_STATUS XhciAdaptPipeOpen(RDCU_DEV *dev, const RDCU_U8 *endpoint,
                              RDCU_PIPE **pipe)
{
    PHCD_DEVICE_HOST dh;
    PHCD_USB_DEVICE d;
    PHCD_PIPE rec;
    PHCD_PIPE_HOST ph;
    const UCHAR *config;
    RDCU_STATUS st;
    ULONG length;
    ULONG offset;
    ULONG number;
    ULONG alternate;
    ULONG address;
    ULONG dci;
    ULONG chosen;

    if (pipe != RDCU_NULL) {
        *pipe = (RDCU_PIPE *)RDCU_NULL;
    }
    if (dev == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    dh = xhciAdaptDh(dev);
    d = dh->Dev;
    xhciAdaptEnter(dh);
    if (endpoint == RDCU_NULL || pipe == RDCU_NULL) {
        return xhciAdaptLeave(dh, RDCU_E_PARAM,
                              HCD_USBD_INVALID_PARAMETER);
    }
    st = xhciAdaptRefused(dh, XHCI_ADAPT_GATE_RESTORE);
    if (st != RDCU_OK) {
        return xhciAdaptLeave(dh, st, xhciAdaptUsbdOf(st));
    }
    config = xhciAdaptConfigOf(d, &length);
    number = 0;
    alternate = 0;
    if (config == NULL || (const UCHAR *)endpoint < config ||
        (const UCHAR *)endpoint >= config + length ||
        !xhciAdaptEndpointAt(config, length,
                             (ULONG)((const UCHAR *)endpoint - config),
                             &number, &alternate)) {
        return xhciAdaptLeave(dh, RDCU_E_PARAM,
                              HCD_USBD_INVALID_PARAMETER);
    }
    offset = (ULONG)((const UCHAR *)endpoint - config);
    address = config[offset + 2];
    dci = XhciPipeDci(address);
    if (dci < 2 || number >= 32) {
        return xhciAdaptLeave(dh, RDCU_E_PARAM,
                              HCD_USBD_INVALID_PARAMETER);
    }
    rec = d->Pipes[dci];
    chosen = (d->Alternate[number] == (UCHAR)alternate) ? 1UL : 0UL;
    if (!chosen && rec != NULL && dh->ResRec[dci] == rec &&
        dh->ResIf[dci] == (UCHAR)number &&
        dh->ResAlt[dci] == (UCHAR)alternate) {
        chosen = 1;
    }
    if (!chosen) {
        return xhciAdaptLeave(dh, RDCU_E_PARAM,
                              HCD_USBD_INVALID_PARAMETER);
    }
    if (dh->Unsettled || (dh->UnsettledIf & (1UL << number)) != 0 ||
        rec == NULL || rec->Interface != number ||
        rec->EndpointAddress != address || rec->Paused != 0 ||
        rec->Closed != 0 || rec->Host == NULL) {
        return xhciAdaptLeave(dh, RDCU_E_IO, HCD_USBD_INTERNAL_HC_ERROR);
    }
    ph = rec->Host;
    if (ph->Opened) {
        return xhciAdaptLeave(dh, RDCU_E_PARAM,
                              HCD_USBD_INVALID_PARAMETER);
    }
    ph->Opened = 1;
    ph->Fenced = (rec->Streams != NULL) ? 1UL : 0UL;    /* kept, or rolled back */
    *pipe = (RDCU_PIPE *)(PVOID)ph;
    return xhciAdaptLeave(dh, RDCU_OK, XHCI_USBD_STATUS_SUCCESS);
}

/* The stream entries (record 0123, "What each state answers"). */
#define XHCI_ADAPT_ST_QUERY 0UL
#define XHCI_ADAPT_ST_OPEN  1UL
#define XHCI_ADAPT_ST_CLOSE 2UL

/* What the device's state answers a stream entry: the one place the
 * record's table is applied from. RDCU_OK lets the entry look at the pipe.
 * Context: work; no lock held. */
static RDCU_STATUS xhciAdaptStreamsState(PHCD_PIPE rec, ULONG op)
{
    PHCD_USB_DEVICE d;
    PHCD_DEVICE_HOST dh;
    ULONG passes;

    d = rec->Device;
    dh = d->Host;
    if (dh->Absent || d->Gone || HCD_DEV_FROZEN(d) ||
        !xhciAdaptDevSendable(xhciAdaptDevObj(dh))) {
        return RDCU_E_GONE;
    }
    if (xhciAdaptDevObj(dh)->Suspended) {
        return RDCU_E_BUSY;     /* the controller: no register has power */
    }
    passes = (op == XHCI_ADAPT_ST_CLOSE) ? XHCI_ADAPT_GATE_BEGIN
                                         : XHCI_ADAPT_GATE_RESTORE;
    if (dh->Gate != XHCI_ADAPT_GATE_OPEN && dh->Gate != passes) {
        return RDCU_E_BUSY;
    }
    if (op == XHCI_ADAPT_ST_QUERY) {
        return RDCU_OK;                     /* reads descriptors alone */
    }
    if (d->Susp.State != XHCI_SUSP_ACTIVE) {
        return RDCU_E_BUSY;                 /* suspended: again once resumed */
    }
    if (op == XHCI_ADAPT_ST_OPEN && rec->Interface < 32 &&
        (dh->UnsettledIf & (1UL << rec->Interface)) != 0) {
        return RDCU_E_IO;
    }
    return RDCU_OK;
}

/* The pipe's fence, under the lock the submit reads it under. */
static VOID xhciAdaptFence(PXHCI_CORE core, PHCD_PIPE_HOST ph, ULONG fenced)
{
    XHCI_LOCK_WORD w;

    XhciControllerLockAcquire(&core->Hc, &w);
    ph->Fenced = fenced;
    XhciControllerLockRelease(&core->Hc, w);
}

/*
 * RdcuPipeClose (section 3.2): the cancel's work form on the pipe
 * (XhciAdaptPipeDrain), its streams closed where open (hcdCfgStreamsClose)
 * unless the cancel word ended the drain, then Opened cleared; the record
 * stays the interface's reservation, enabled, until the next select, a
 * reset or the absence. The mark is not read here (the open alone reads
 * it). RDCU_E_PARAM, nothing done: the default pipe. Passes a port
 * reset's Begin; RDCU_E_BUSY at its other steps. Answers RDCU_OK,
 * RDCU_E_KEPT or RDCU_E_CANCELLED as the drain does. A drain timeout
 * leaves the pipe open and its stream state in place. A streams' close
 * that fails RDCU_E_IO, the interface then unsettled, its records left as
 * that close leaves them for the recovery it asked, and no open of it
 * until a select of it succeeds. Inside the absence notice a close is
 * still made. Context: work.
 */
RDCU_STATUS XhciAdaptPipeClose(RDCU_PIPE *pipe)
{
    PHCD_PIPE_HOST ph;
    PHCD_PIPE rec;
    PHCD_USB_DEVICE d;
    PHCD_DEVICE_HOST dh;
    RDCU_STATUS st;
    RDCU_STATUS closing;

    if (pipe == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    ph = xhciAdaptPh(pipe);
    rec = ph->Pipe;
    d = rec->Device;
    dh = d->Host;
    xhciAdaptEnter(dh);
    if (rec == &d->Ep0Pipe || rec->StreamId != 0) {
        return xhciAdaptLeave(dh, RDCU_E_PARAM,
                              HCD_USBD_INVALID_PARAMETER);
    }
    if (dh->Gate != XHCI_ADAPT_GATE_OPEN &&
        dh->Gate != XHCI_ADAPT_GATE_BEGIN) {
        return xhciAdaptLeave(dh, RDCU_E_BUSY, HCD_USBD_ERROR_BUSY);
    }
    /* Record 0123: a pipe with streams on a suspended device is left as it
     * is; on a gone or frozen one the teardown ends the streams. */
    closing = RDCU_E_GONE;
    if (rec->Streams != NULL) {
        closing = xhciAdaptStreamsState(rec, XHCI_ADAPT_ST_CLOSE);
        if (closing == RDCU_E_BUSY) {
            return xhciAdaptLeave(dh, closing, xhciAdaptUsbdOf(closing));
        }
    }
    st = XhciAdaptPipeDrain(pipe);
    if (st == RDCU_E_TIMEOUT) {
        return xhciAdaptLeave(dh, st, xhciAdaptUsbdOf(st));
    }
    /* The drain waits: what was so before it is asked again. */
    if (rec->Streams != NULL) {
        closing = xhciAdaptStreamsState(rec, XHCI_ADAPT_ST_CLOSE);
    }
    if (st != RDCU_E_CANCELLED && rec->Streams != NULL && closing == RDCU_OK &&
        hcdCfgStreamsClose(xhciAdaptDevObj(dh)->Core, d, rec) !=
            RDCU_STREAMS_SUCCESS) {
        if (rec->Interface < 32) {
            dh->UnsettledIf |= 1UL << rec->Interface;
        }
        st = RDCU_E_IO;
    }
    ph->Opened = 0;
    return xhciAdaptLeave(dh, st, xhciAdaptUsbdOf(st));
}

/* Every open pipe of the device (DCIs of `mask`, or all), unmarked
 * (section 3.2); the DCIs it unmarked. Context: work. */
static ULONG xhciAdaptUnopen(PHCD_USB_DEVICE d, ULONG mask)
{
    ULONG dci;
    ULONG was;

    was = 0;
    for (dci = 2; dci < 32; dci++) {
        if ((mask & (1UL << dci)) != 0 && d->Pipes[dci] != NULL &&
            d->Pipes[dci]->Host != NULL && d->Pipes[dci]->Host->Opened) {
            d->Pipes[dci]->Host->Opened = 0;
            was |= 1UL << dci;
        }
    }
    return was;
}

/* The adapter's reservations of one interface, or of every one (number
 * 32), forgotten (section 3.2). Context: work. */
static VOID xhciAdaptForget(PHCD_DEVICE_HOST dh, ULONG number)
{
    ULONG dci;

    for (dci = 0; dci < 32; dci++) {
        if (number >= 32 || dh->ResIf[dci] == (UCHAR)number) {
            dh->ResRec[dci] = NULL;
        }
    }
}

/*
 * RdcuDevSelectAlt (section 3.3; question 1452). Refused with nothing
 * changed, the interface's pipes and handles as they were: an interface of
 * 32 or more RDCU_E_NOT_SUPPLIED; RDCU_E_GONE; RDCU_E_BUSY in a port
 * reset's gate but in its Restore; RDCU_E_IO for an unsettled device (an
 * unsettled interface is selected again, which is how it recovers);
 * RDCU_E_PARAM for an interface or alternate the selected
 * configuration does not have. In a Restore, the interface at the
 * alternate the reset restored: RDCU_OK, nothing sent. Then the request's
 * source asked of the host (HcdCfgSelectSource, section 3.7) and the
 * one-entry carrier given to hcdCfgSelectInterface. Its outcome word: REFUSED,
 * the open marks as they were and RDCU_E_PARAM; any other, the interface's
 * marks cleared (they are cleared before the call, since the records may
 * be freed by it, and set again on REFUSED, when nothing changed); DONE
 * RDCU_OK; ROLLEDBACK the old records again; UNSETTLED or CLEARED the
 * interface unsettled; every failure answered by its USBD status, never
 * RDCU_E_PARAM. Context: work on the device's work sequence, no contract
 * lock held on entry. The selection takes the locks it needs.
 */
RDCU_STATUS XhciAdaptDevSelectAltSource(RDCU_DEV *dev,
                                       RDCU_U32 interface_number,
                                       RDCU_U32 alternate,
                                       const RDCU_XHCI_CFG_OP *op,
                                       const RDCU_XHCI_CFG_PREP *prep)
{
    PHCD_DEVICE_HOST dh;
    PHCD_USB_DEVICE d;
    PXHCI_CORE core;
    XHCI_CFG_SELECT sel;
    XHCI_CFG_ENTRY en;
    XHCI_CFG_PIPE pipes[XHCI_PIPE_MAX_ENDPOINTS];
    XHCI_PIPE_IFACE iface;
    RDCU_U32 function;
    RDCU_U32 mask;
    RDCU_U32 recordLength;
    const RDCU_U8 *record;
    RDCU_STATUS st;
    ULONG which;
    ULONG was;
    ULONG dci;
    LONG usbd;

    if (dev == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    dh = xhciAdaptDh(dev);
    d = dh->Dev;
    core = xhciAdaptDevObj(dh)->Core;
    xhciAdaptEnter(dh);
    if (interface_number >= 32) {
        return xhciAdaptLeave(dh, RDCU_E_NOT_SUPPLIED,
                              HCD_USBD_INVALID_PARAMETER);
    }
    st = xhciAdaptRefused(dh, XHCI_ADAPT_GATE_RESTORE);
    if (st == RDCU_OK && dh->Unsettled) {
        st = RDCU_E_IO;
    }
    if (st == RDCU_OK &&
        (d->ConfigValue == 0 || d->Selected == NULL || alternate > 0xFF ||
         XhciPipeFindInterface(d->Selected, d->SelectedLength,
                               interface_number, alternate,
                               &iface) != XHCI_PIPE_OK)) {
        st = RDCU_E_PARAM;
    }
    if (st != RDCU_OK) {
        return xhciAdaptLeave(dh, st, xhciAdaptUsbdOf(st));
    }
    if (dh->Gate == XHCI_ADAPT_GATE_RESTORE &&
        (dh->UnsettledIf & (1UL << interface_number)) == 0 &&
        d->Alternate[interface_number] == (UCHAR)alternate) {
        return xhciAdaptLeave(dh, RDCU_OK, XHCI_USBD_STATUS_SUCCESS);
    }
    function = 0;
    mask = 0;
    record = (const RDCU_U8 *)RDCU_NULL;
    recordLength = 0;
    if (op == RDCU_NULL) {
        HcdCfgSelectSource((struct _HCD_CONTROLLER *)core->Host, d,
                           &function, &mask, &record, &recordLength);
    } else {
        function = op->Function;
        mask = op->InterfaceMask;
        record = prep->Composite;
        recordLength = prep->CompositeLength;
    }
    xhciAdaptZero(&sel, sizeof(sel));
    xhciAdaptZero(&en, sizeof(en));
    xhciAdaptZero(pipes, sizeof(pipes));
    en.Number = interface_number;
    en.Alternate = alternate;
    en.Capacity = XHCI_PIPE_MAX_ENDPOINTS;
    sel.Config = d->Selected;
    sel.RecBytes = (const UCHAR *)record;
    sel.RecLength = recordLength;
    sel.Function = function;
    sel.InterfaceMask = mask;
    sel.Count = 1;
    sel.Entries = &en;
    sel.Pipes = pipes;
    which = 0;
    for (dci = 2; dci < 32; dci++) {
        if (d->Pipes[dci] != NULL &&
            d->Pipes[dci]->Interface == interface_number) {
            which |= 1UL << dci;
        }
    }
    was = xhciAdaptUnopen(d, which);
    usbd = hcdCfgSelectInterface(core, d, &sel);
    if (sel.Outcome == XHCI_CFG_OUT_REFUSED) {
        /* Refused before anything changed: the records are the ones the
         * marks were taken from. */
        for (dci = 2; dci < 32; dci++) {
            if ((was & (1UL << dci)) != 0) {
                d->Pipes[dci]->Host->Opened = 1;
            }
        }
        usbd = hcdCfgSelectAnswer(core, d, usbd);
        return xhciAdaptLeave(dh, RDCU_E_PARAM, usbd);
    }
    if (sel.Outcome != XHCI_CFG_OUT_ROLLEDBACK) {
        xhciAdaptForget(dh, interface_number);
    }
    if (sel.Outcome == XHCI_CFG_OUT_DONE &&
        usbd == XHCI_USBD_STATUS_SUCCESS) {
        dh->UnsettledIf &= ~(1UL << interface_number);
        return xhciAdaptLeave(dh, RDCU_OK, usbd);
    }
    if (sel.Outcome != XHCI_CFG_OUT_ROLLEDBACK) {
        dh->UnsettledIf |= 1UL << interface_number;
    }
    if (usbd == XHCI_USBD_STATUS_SUCCESS) {
        usbd = HCD_USBD_INTERNAL_HC_ERROR;  /* an outcome not established */
    }
    usbd = hcdCfgSelectAnswer(core, d, usbd);
    return xhciAdaptLeave(dh, xhciAdaptStatusOf(usbd), usbd);
}

/* Context: work with no contract lock, on the device's work sequence. */
RDCU_STATUS XhciAdaptDevSelectAlt(RDCU_DEV *dev, RDCU_U32 interface_number,
                                  RDCU_U32 alternate)
{
    return XhciAdaptDevSelectAltSource(dev, interface_number, alternate,
                                       RDCU_NULL, RDCU_NULL);
}

/* The number of interfaces at alternate 0 in the descriptor `c`, written
 * as pairs into `pairs` (32 pairs' room) in the descriptor's order, each
 * interface once; 0xFFFFFFFF for an interface of 32 or more, or a walk
 * that stops short (section 2: select RDCU_NULL). Context: any. */
static ULONG xhciAdaptFirstAlternates(const UCHAR *c, ULONG length,
                                      PUCHAR pairs)
{
    ULONG at;
    ULONG len;
    ULONG n;
    ULONG seen;

    seen = 0;
    n = 0;
    at = 0;
    while (at < length) {
        if (at + 2 > length) {
            return 0xFFFFFFFFUL;
        }
        len = c[at];
        if (len < 2 || at + len > length) {
            return 0xFFFFFFFFUL;
        }
        if (c[at + 1] == 4 && len >= 9 && c[at + 3] == 0) {
            if (c[at + 2] >= 32) {
                return 0xFFFFFFFFUL;
            }
            if ((seen & (1UL << c[at + 2])) == 0) {
                seen |= 1UL << c[at + 2];
                pairs[2 * n] = c[at + 2];
                pairs[2 * n + 1] = 0;
                n++;
            }
        }
        at += len;
    }
    return n;
}

/* The most pairs a selection's copy is made for: a descriptor of at most
 * 65535 bytes, each pair's entry and at most XHCI_PIPE_MAX_ENDPOINTS
 * answers, stay far below 2^32 bytes at this count. */
#define XHCI_ADAPT_MAX_PAIRS    0xFFFFUL

/*
 * RdcuDevSelectConfig (sections 2 and 3.1; question 1449). Refused, nothing
 * changed: RDCU_E_GONE; RDCU_E_BUSY in a port reset's gate; RDCU_E_PARAM
 * for a descriptor short of its fixed part or whose wTotalLength is not
 * length, a pair's interface of 32 or more or one the descriptor does not
 * have at its alternate (XhciPipeFindInterface); RDCU_E_NOMEM for the
 * copy, and for more pairs than XHCI_ADAPT_MAX_PAIRS, whose copy's size
 * could not be counted in a ULONG on every host. Then the descriptor copied with the core's carrier (one entry a
 * pair, in the caller's order, each with room for its interface's
 * endpoints), every open pipe unmarked, hcdCfgSelectOnce on the copy,
 * which deconfigures, copies the descriptor into dev->Selected, makes one
 * Configure Endpoint, SET_CONFIGURATION and the SET_INTERFACEs, and the
 * copy freed. DONE: the adapter's reservations are the records each pair
 * made, the device settled, RDCU_OK; any other outcome the device
 * unsettled and the answer by its USBD status, never RDCU_E_PARAM.
 * config RDCU_NULL unconfigures. Context: work.
 */
RDCU_STATUS XhciAdaptDevSelectConfig(RDCU_DEV *dev, const RDCU_U8 *config,
                                     RDCU_U32 length, const RDCU_U8 *select,
                                     RDCU_U32 count)
{
    PHCD_DEVICE_HOST dh;
    PHCD_USB_DEVICE d;
    PXHCI_CORE core;
    XHCI_CFG_SELECT sel;
    XHCI_PIPE_IFACE iface;
    PXHCI_CFG_ENTRY en;
    PXHCI_CFG_PIPE pa;
    PHCD_PIPE p;
    UCHAR firsts[64];
    const UCHAR *pairs;
    PUCHAR copy;
    RDCU_STATUS st;
    ULONG total;
    ULONG pipes;
    ULONG bytes;
    ULONG i;
    ULONG e;
    LONG usbd;

    if (dev == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    dh = xhciAdaptDh(dev);
    d = dh->Dev;
    core = xhciAdaptDevObj(dh)->Core;
    xhciAdaptEnter(dh);
    st = xhciAdaptRefused(dh, XHCI_ADAPT_GATE_OPEN);
    if (st != RDCU_OK) {
        return xhciAdaptLeave(dh, st, xhciAdaptUsbdOf(st));
    }
    pairs = (const UCHAR *)select;
    pipes = 0;
    if (config != RDCU_NULL && select != RDCU_NULL &&
        count > XHCI_ADAPT_MAX_PAIRS) {
        return xhciAdaptLeave(dh, RDCU_E_NOMEM, HCD_USBD_NO_MEMORY);
    }
    if (config != RDCU_NULL) {
        total = (length >= 4) ? ((ULONG)config[2] | ((ULONG)config[3] << 8))
                              : 0;
        if (length < 9 || config[0] < 9 || total != (ULONG)length) {
            return xhciAdaptLeave(dh, RDCU_E_PARAM,
                                  HCD_USBD_INVALID_PARAMETER);
        }
        if (select == RDCU_NULL) {
            count = xhciAdaptFirstAlternates(config, length, firsts);
            if (count == 0xFFFFFFFFUL) {
                return xhciAdaptLeave(dh, RDCU_E_PARAM,
                                      HCD_USBD_INVALID_PARAMETER);
            }
            pairs = firsts;
        }
        for (i = 0; i < count; i++) {
            if (pairs[2 * i] >= 32 ||
                XhciPipeFindInterface(config, length, pairs[2 * i],
                                      pairs[2 * i + 1], &iface) !=
                    XHCI_PIPE_OK) {
                return xhciAdaptLeave(dh, RDCU_E_PARAM,
                                      HCD_USBD_INVALID_PARAMETER);
            }
            pipes += iface.EndpointCount;
        }
    } else {
        count = 0;
        length = 0;
    }
    /* The copy and the carrier in one block, the descriptor first. */
    bytes = (ULONG)length + count * (ULONG)sizeof(XHCI_CFG_ENTRY) +
            pipes * (ULONG)sizeof(XHCI_CFG_PIPE) + 8UL;
    copy = (PUCHAR)RdcuSvcMemAlloc(bytes);
    if (copy == NULL) {
        return xhciAdaptLeave(dh, RDCU_E_NOMEM, HCD_USBD_NO_MEMORY);
    }
    xhciAdaptZero(copy, bytes);
    for (i = 0; i < length; i++) {
        copy[i] = config[i];
    }
    i = ((ULONG)length + 7UL) & ~7UL;     /* the carrier's pointers aligned */
    en = (PXHCI_CFG_ENTRY)(PVOID)(copy + i);
    pa = (PXHCI_CFG_PIPE)(PVOID)(en + count);
    xhciAdaptZero(&sel, sizeof(sel));
    sel.Config = (config != RDCU_NULL) ? copy : NULL;
    sel.Count = count;
    sel.Entries = en;
    sel.Pipes = pa;
    pipes = 0;
    for (i = 0; i < count; i++) {
        (VOID)XhciPipeFindInterface(copy, length, pairs[2 * i],
                                    pairs[2 * i + 1], &iface);
        en[i].Length = 0;
        en[i].Number = pairs[2 * i];
        en[i].Alternate = pairs[2 * i + 1];
        en[i].Capacity = iface.EndpointCount;
        en[i].PipeFirst = pipes;
        pipes += iface.EndpointCount;
    }
    (VOID)xhciAdaptUnopen(d, XHCI_PIPE_ENDPOINT_MASK);
    xhciAdaptForget(dh, 32);
    usbd = hcdCfgSelectOnce(core, d, &sel);
    if (sel.Outcome == XHCI_CFG_OUT_DONE &&
        usbd == XHCI_USBD_STATUS_SUCCESS) {
        for (i = 0; i < count; i++) {
            for (e = 0; e < en[i].PipesAnswered; e++) {
                p = pa[en[i].PipeFirst + e].Handle;
                if (p != NULL && p->Dci < 32 && d->Pipes[p->Dci] == p) {
                    dh->ResRec[p->Dci] = p;
                    dh->ResIf[p->Dci] = (UCHAR)en[i].Number;
                    dh->ResAlt[p->Dci] = (UCHAR)en[i].Alternate;
                }
            }
        }
        RdcuSvcMemFree(copy);
        dh->Unsettled = 0;
        dh->UnsettledIf = 0;
        return xhciAdaptLeave(dh, RDCU_OK, usbd);
    }
    RdcuSvcMemFree(copy);
    dh->Unsettled = 1;
    if (usbd == XHCI_USBD_STATUS_SUCCESS) {
        usbd = HCD_USBD_INTERNAL_HC_ERROR;  /* an outcome not established */
    }
    usbd = hcdCfgSelectAnswer(core, d, usbd);
    return xhciAdaptLeave(dh, xhciAdaptStatusOf(usbd), usbd);
}

/*
 * RdcuPipeReset (section 3.4; question 1457): hcdCfgReset with both parts,
 * which aborts what the pipe holds as cancelled, resets the endpoint and
 * its toggle and clears the device's halt (none for an isochronous
 * endpoint), every stream of a stream endpoint. RDCU_E_PARAM: the default
 * pipe, nothing done; RDCU_E_GONE; RDCU_E_BUSY in a port reset's gate. The
 * opened mark is not read (section 3.2): a record a part's entry made is
 * reset as any other. The device's STALL to its clear RDCU_E_STALL; any
 * other failure by its USBD status. Context: work.
 */
RDCU_STATUS XhciAdaptPipeReset(RDCU_PIPE *pipe)
{
    PHCD_PIPE_HOST ph;
    PHCD_PIPE rec;
    PHCD_USB_DEVICE d;
    PHCD_DEVICE_HOST dh;
    RDCU_STATUS st;
    LONG usbd;

    if (pipe == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    ph = xhciAdaptPh(pipe);
    rec = ph->Pipe;
    d = rec->Device;
    dh = d->Host;
    xhciAdaptEnter(dh);
    if (rec == &d->Ep0Pipe) {
        return xhciAdaptLeave(dh, RDCU_E_PARAM,
                              HCD_USBD_INVALID_PARAMETER);
    }
    if (rec->StreamId != 0) {
        rec = rec->Parent;  /* a stream's reset is the endpoint's (G5) */
    }
    st = xhciAdaptRefused(dh, XHCI_ADAPT_GATE_OPEN);
    if (st != RDCU_OK) {
        return xhciAdaptLeave(dh, st, xhciAdaptUsbdOf(st));
    }
    usbd = hcdCfgReset(xhciAdaptDevObj(dh)->Core, d, rec,
                       XHCI_PIPE_RESET_HOST | XHCI_PIPE_RESET_DEVICE);
    st = (usbd == XHCI_USBD_STATUS_STALL_PID) ? RDCU_E_STALL
                                              : xhciAdaptStatusOf(usbd);
    return xhciAdaptLeave(dh, st, usbd);
}

/* The record of a streams entry's pipe, NULL for a pipe it does not take:
 * the default pipe, a stream's handle or a pipe not open. Context: work. */
static PHCD_PIPE xhciAdaptStreamPipe(RDCU_PIPE *pipe, PHCD_DEVICE_HOST *dh)
{
    PHCD_PIPE_HOST ph;
    PHCD_PIPE rec;

    ph = xhciAdaptPh(pipe);
    rec = ph->Pipe;
    *dh = rec->Device->Host;
    return (rec == &rec->Device->Ep0Pipe || rec->StreamId != 0 || !ph->Opened)
               ? NULL
               : rec;
}

/* RdcuPipeStreamsQuery (record 0123). Context: work. */
RDCU_STATUS XhciAdaptStreamsQuery(RDCU_PIPE *pipe, RDCU_U32 *count,
                                  RDCU_U32 *answer)
{
    PHCD_PIPE rec;
    PHCD_DEVICE_HOST dh;
    PXHCI_CORE core;
    RDCU_STATUS st;

    if (pipe == RDCU_NULL || count == RDCU_NULL || answer == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    *count = 0;
    *answer = 0;
    rec = xhciAdaptStreamPipe(pipe, &dh);
    xhciAdaptEnter(dh);
    if (rec == NULL) {
        return xhciAdaptLeave(dh, RDCU_E_PARAM,
                              HCD_USBD_INVALID_PARAMETER);
    }
    st = xhciAdaptStreamsState(rec, XHCI_ADAPT_ST_QUERY);
    if (st != RDCU_OK) {
        return xhciAdaptLeave(dh, st, xhciAdaptUsbdOf(st));
    }
    core = xhciAdaptDevObj(dh)->Core;
    *count = hcdCfgStreamsCount(core, rec->Device, rec,
                                HcdDeviceSpeedClass(core, rec->Device));
    if (*count != 0 && core->StreamSetDeqUntrusted) {
        *answer = RDCU_STREAM_HC_RESTRICTED;
    }
    return xhciAdaptLeave(dh, RDCU_OK, XHCI_USBD_STATUS_SUCCESS);
}

/*
 * RdcuPipeStreamsOpen (record 0123): hcdCfgStreamsOpen, exact. A refusal
 * before anything is sent, or one the core undid, is RDCU_E_NOT_SUPPLIED,
 * RDCU_E_NOMEM or RDCU_E_PARAM; its RDCU_STREAMS_FAILED, after which the
 * endpoint may be paused, retired or waiting for a reset, is RDCU_E_IO,
 * the interface then unsettled as after a failed close. In a port reset's
 * Restore step the streams the core kept are handed out again for the same
 * count and declaration (G7). Context: work.
 */
RDCU_STATUS XhciAdaptStreamsOpen(RDCU_PIPE *pipe, RDCU_U32 count,
                                 RDCU_U32 declaration, RDCU_PIPE **streams,
                                 RDCU_U32 *answer)
{
    RDCU_STREAMS_REQUEST rq;
    PHCD_PIPE rec;
    PHCD_DEVICE_HOST dh;
    PHCD_USB_DEVICE d;
    PXHCI_CORE core;
    RDCU_STATUS st;
    ULONG reason;
    ULONG speed;
    ULONG acked;
    ULONG i;
    PHCD_PIPE_HOST ph;
    XHCI_LOCK_WORD w;

    if (pipe == RDCU_NULL || streams == RDCU_NULL || answer == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    *answer = 0;
    rec = xhciAdaptStreamPipe(pipe, &dh);
    xhciAdaptEnter(dh);
    if (rec == NULL || count == 0 || count > RDCU_STREAMS_MAX ||
        (declaration & ~RDCU_STREAM_DECL_KNOWN) != 0) {
        return xhciAdaptLeave(dh, RDCU_E_PARAM,
                              HCD_USBD_INVALID_PARAMETER);
    }
    st = xhciAdaptStreamsState(rec, XHCI_ADAPT_ST_OPEN);
    if (st != RDCU_OK) {
        return xhciAdaptLeave(dh, st, xhciAdaptUsbdOf(st));
    }
    d = rec->Device;
    core = xhciAdaptDevObj(dh)->Core;
    acked = (declaration & RDCU_STREAM_CLIENT_RECOVERS) != 0 &&
            core->StreamSetDeqUntrusted;
    if (rec->Streams != NULL) {
        if (dh->Gate != XHCI_ADAPT_GATE_RESTORE || !rec->Streams->Live ||
            rec->Streams->Count != count ||
            rec->StreamContract != (acked ? 1UL : 0UL) ||
            xhciAdaptPh(pipe)->Declaration != declaration) {
            return xhciAdaptLeave(dh, RDCU_E_PARAM,
                                  HCD_USBD_INVALID_PARAMETER);
        }
    } else {
        speed = HcdDeviceSpeedClass(core, d);
        i = hcdCfgStreamsCount(core, d, rec, speed);
        if (count > i) {
            st = (i == 0) ? RDCU_E_NOT_SUPPLIED : RDCU_E_PARAM;
            return xhciAdaptLeave(dh, st, xhciAdaptUsbdOf(st));
        }
        rq.StreamsRequested = count;
        rq.StreamsGranted = 0;
        rq.Flags = (declaration & RDCU_STREAM_CLIENT_RECOVERS) != 0
                       ? RDCU_STREAMS_F_CLIENT_RECOVERS
                       : 0UL;
        /* A command of this open that never completes and is aborted
         * cleanly fails this device alone: the controller it is on may be
         * the one the system disk is on (record 0123). */
        /* The pipe fenced with nothing of its own left: a transfer queued
         * behind a cancel would reach the endpoint after the switch. */
        ph = xhciAdaptPh(pipe);
        XhciControllerLockAcquire(&core->Hc, &w);
        i = (!IsListEmpty(&ph->Outstanding) || ph->Gate != 0) ? 1UL : 0UL;
        if (i == 0) {
            ph->Fenced = 1;
        }
        XhciControllerLockRelease(&core->Hc, w);
        if (i != 0) {
            return xhciAdaptLeave(dh, RDCU_E_BUSY, HCD_USBD_ERROR_BUSY);
        }
        core->StreamsOpenAlone = 1;
        reason = hcdCfgStreamsOpen(core, d, rec, speed, &rq, 1UL);
        core->StreamsOpenAlone = 0;
        if (reason == RDCU_STREAMS_SUCCESS) {
            ph->Declaration = declaration;
        } else if (reason != RDCU_STREAMS_FAILED) {
            xhciAdaptFence(core, ph, 0UL);  /* the endpoint as it was */
        }
        if (reason != RDCU_STREAMS_SUCCESS) {
            if (reason == RDCU_STREAMS_NO_RESOURCES) {
                st = RDCU_E_NOMEM;
            } else if (reason == RDCU_STREAMS_NO_CONTROLLER ||
                       reason == RDCU_STREAMS_NO_ENDPOINT) {
                st = RDCU_E_NOT_SUPPLIED;
            } else if (reason == RDCU_STREAMS_INVALID_REQUEST) {
                st = RDCU_E_PARAM;
            } else {
                if (rec->Interface < 32) {
                    dh->UnsettledIf |= 1UL << rec->Interface;
                }
                st = RDCU_E_IO;
            }
            return xhciAdaptLeave(dh, st, xhciAdaptUsbdOf(st));
        }
    }
    for (i = 0; i < count; i++) {
        streams[i] = RdcuXhciPipeHandle(rec->Streams->Pipe[i + 1]);
    }
    if (core->StreamSetDeqUntrusted) {
        *answer = RDCU_STREAM_HC_RESTRICTED;
        if (rec->StreamContract) {
            *answer |= RDCU_STREAM_EP_ACKNOWLEDGED;
        }
    }
    return xhciAdaptLeave(dh, RDCU_OK, XHCI_USBD_STATUS_SUCCESS);
}

/* RdcuPipeStreamsClose (record 0123): hcdCfgStreamsClose, under the gate
 * rules of RdcuPipeClose. Context: work. */
RDCU_STATUS XhciAdaptStreamsClose(RDCU_PIPE *pipe)
{
    PHCD_PIPE rec;
    PHCD_DEVICE_HOST dh;
    RDCU_STATUS st;

    if (pipe == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    rec = xhciAdaptStreamPipe(pipe, &dh);
    xhciAdaptEnter(dh);
    if (rec == NULL || rec->Streams == NULL) {
        return xhciAdaptLeave(dh, RDCU_E_PARAM,
                              HCD_USBD_INVALID_PARAMETER);
    }
    st = xhciAdaptStreamsState(rec, XHCI_ADAPT_ST_CLOSE);
    if (st != RDCU_OK) {
        return xhciAdaptLeave(dh, st, xhciAdaptUsbdOf(st));
    }
    /* Fenced first: the streams are detached before the endpoint is an
     * ordinary one again. */
    xhciAdaptFence(xhciAdaptDevObj(dh)->Core, xhciAdaptPh(pipe), 1UL);
    if (hcdCfgStreamsClose(xhciAdaptDevObj(dh)->Core, rec->Device, rec) !=
        RDCU_STREAMS_SUCCESS) {
        if (rec->Interface < 32) {
            dh->UnsettledIf |= 1UL << rec->Interface;
        }
        return xhciAdaptLeave(dh, RDCU_E_IO, HCD_USBD_INTERNAL_HC_ERROR);
    }
    xhciAdaptFence(xhciAdaptDevObj(dh)->Core, xhciAdaptPh(pipe), 0UL);
    return xhciAdaptLeave(dh, RDCU_OK, XHCI_USBD_STATUS_SUCCESS);
}

/* Whether the device is still its port's (hcdCfgResetPort's own check).
 * Context: work. */
static ULONG xhciAdaptOnPort(PXHCI_CORE core, PHCD_USB_DEVICE d)
{
    return (d->Location != 0 && d->Location <= HCD_PORT_COUNT &&
            core->Ports[d->Location - 1].Device == d)
               ? 1UL
               : 0UL;
}

/* The absence told inside the call (section 2, question 1454): the host
 * told through RdcuSvcDevAbsent without the core's Presented cleared, so
 * that the cycle the core's service runs at its next pass is taken
 * (hcdCycleOwns), and the ticket kept for HcdDevicePdoGone, which answers
 * it once. Told once; a device not presented is told nothing. Context:
 * work. */
static VOID xhciAdaptTellAbsent(PHCD_DEVICE_HOST dh)
{
    PHCD_USB_DEVICE d;

    d = dh->Dev;
    if (dh->AbsentTold || d->Presented == 0) {
        return;
    }
    XhciAdaptDevAbsenting(d);
    dh->AbsentTold = 1;
    dh->AbsentTicket = (ULONG)RdcuSvcDevAbsent(xhciAdaptDevObj(dh)->Host,
                                               (RDCU_DEV *)(PVOID)dh);
}

/*
 * RdcuDevReset (sections 2 and 3.5; questions 1453 and 1454). Refused,
 * nothing done: a kind not RDCU_RESET_PORT or RDCU_RESET_CYCLE
 * RDCU_E_PARAM; a reset of the device running, from inside one of its
 * upcalls too, RDCU_E_BUSY; RDCU_E_GONE once the absence notice has begun
 * or on a controller on which nothing may be sent.
 *
 * RDCU_RESET_PORT: the gate closed at Begin (the host's cancels and closes
 * pass), RdcuSvcDevResetBegin, every open pipe unmarked with its record
 * and streams kept, hcdCfgResetPort (the port reset, the device addressed
 * again, the configuration and the alternates set as they were, every
 * endpoint enabled again with its record, what the pipes held failed
 * cancelled); when that succeeded, the device settled and
 * RdcuSvcDevResetRestore in the gate's Restore step (the host's selects
 * of the restored alternates sending nothing, its opens taking the kept
 * records), its answer the reset's; a record open at Begin and not opened
 * again has its streams closed, a close that fails failing the reset with
 * RDCU_E_IO; a host's Restore failing, or that close, leaves every pipe
 * unopened and paused and asks the cycle (HcdCfgCycle); the gate lifted
 * and RdcuSvcDevResetEnd. The gate's words are written under the
 * controller lock (xhciAdaptGateSet). The hardware's failure (the device not
 * on its port, its restore failing and its cycle asked by the core) is
 * RDCU_E_GONE. Each failure tells the host of the absence inside the call
 * after End (xhciAdaptTellAbsent).
 *
 * RDCU_RESET_CYCLE: every open pipe drained and unmarked, HcdEnumCycle of
 * the device's location with its presentation's group, the absence told
 * inside the call; none of the three upcalls; RDCU_OK, or RDCU_E_GONE for
 * a device no longer on its port. A drain timeout leaves the open marks
 * in place and returns before requesting a cycle or announcing absence.
 *
 * The USBD status kept is the core's (hcdCfgResetPort's), or the USBD form
 * of the host's Restore answer. Context: work.
 */
RDCU_STATUS XhciAdaptDevReset(RDCU_DEV *dev, RDCU_U32 kind)
{
    PHCD_DEVICE_HOST dh;
    PHCD_USB_DEVICE d;
    PXHCI_ADAPT_CTL obj;
    PXHCI_CORE core;
    PHCD_PIPE rec;
    RDCU_STATUS st;
    ULONG told;
    ULONG dci;
    LONG usbd;

    if (dev == RDCU_NULL) {
        return RDCU_E_PARAM;
    }
    dh = xhciAdaptDh(dev);
    d = dh->Dev;
    obj = xhciAdaptDevObj(dh);
    core = obj->Core;
    xhciAdaptEnter(dh);
    if (kind != RDCU_RESET_PORT && kind != RDCU_RESET_CYCLE) {
        return xhciAdaptLeave(dh, RDCU_E_PARAM,
                              HCD_USBD_INVALID_PARAMETER);
    }
    if (dh->Reset) {
        return xhciAdaptLeave(dh, RDCU_E_BUSY, HCD_USBD_ERROR_BUSY);
    }
    st = xhciAdaptRefused(dh, XHCI_ADAPT_GATE_OPEN);
    if (st != RDCU_OK) {
        return xhciAdaptLeave(dh, st, xhciAdaptUsbdOf(st));
    }
    dh->Reset = 1;
    if (kind == RDCU_RESET_CYCLE) {
        for (dci = 2; dci < 32; dci++) {
            rec = d->Pipes[dci];
            if (rec != NULL && rec->Host != NULL && rec->Host->Opened) {
                st = XhciAdaptPipeDrain((RDCU_PIPE *)(PVOID)rec->Host);
                if (st == RDCU_E_TIMEOUT) {
                    dh->Reset = 0;
                    return xhciAdaptLeave(dh, st, xhciAdaptUsbdOf(st));
                }
            }
        }
        (VOID)xhciAdaptUnopen(d, XHCI_PIPE_ENDPOINT_MASK);
        if (xhciAdaptOnPort(core, d)) {
            HcdEnumCycle(core, d->Location, d->PdoGroup);
            st = RDCU_OK;
            usbd = XHCI_USBD_STATUS_SUCCESS;
        } else {
            st = RDCU_E_GONE;
            usbd = HCD_USBD_DEVICE_GONE;
        }
        xhciAdaptTellAbsent(dh);
        dh->Reset = 0;
        return xhciAdaptLeave(dh, st, usbd);
    }
    xhciAdaptGateSet(dh, XHCI_ADAPT_GATE_BEGIN);
    RdcuSvcDevResetBegin(obj->Host, dev);
    dh->Reopen = xhciAdaptUnopen(d, XHCI_PIPE_ENDPOINT_MASK);
    xhciAdaptGateSet(dh, XHCI_ADAPT_GATE_CORE);
    usbd = hcdCfgResetPort(core, d);
    told = 0;
    if (usbd == XHCI_USBD_STATUS_SUCCESS) {
        dh->Unsettled = 0;
        dh->UnsettledIf = 0;
        xhciAdaptGateSet(dh, XHCI_ADAPT_GATE_RESTORE);
        st = RdcuSvcDevResetRestore(obj->Host, dev);
        /* A record open at Begin and not opened again: its streams
         * closed; a close that fails fails the reset as the host's
         * Restore failing does (the streams of a pipe the host no longer
         * names left live otherwise). */
        for (dci = 2; st == RDCU_OK && dci < 32; dci++) {
            rec = d->Pipes[dci];
            if ((dh->Reopen & (1UL << dci)) != 0 && rec != NULL &&
                rec->Host != NULL && !rec->Host->Opened &&
                rec->Streams != NULL &&
                hcdCfgStreamsClose(core, d, rec) != RDCU_STREAMS_SUCCESS) {
                st = RDCU_E_IO;
            }
        }
        if (st != RDCU_OK) {
            /* As hcdCfgRestore's own failure leaves them: unopened and
             * paused, the cycle asked. */
            (VOID)xhciAdaptUnopen(d, XHCI_PIPE_ENDPOINT_MASK);
            for (dci = 2; dci < 32; dci++) {
                if (d->Pipes[dci] != NULL) {
                    HcdIoPipePause(core, d->Pipes[dci]);
                }
            }
            if (xhciAdaptOnPort(core, d) && d->Presented) {
                HcdCfgCycle(core, d);
            }
            usbd = xhciAdaptUsbdOf(st);
            told = 1;
        }
    } else {
        st = RDCU_E_GONE;
        told = 1;
    }
    xhciAdaptGateSet(dh, XHCI_ADAPT_GATE_OPEN);
    RdcuSvcDevResetEnd(obj->Host, dev, st);
    if (told) {
        xhciAdaptTellAbsent(dh);
    }
    dh->Reset = 0;
    return xhciAdaptLeave(dh, st, usbd);
}

/* The presentation's configuration (section 3.1; xhci_adapt.h). The
 * enumerated descriptor's length is its wTotalLength where the copy holds
 * that much. Context: work. */
RDCU_STATUS XhciAdaptDevConfigure(PHCD_USB_DEVICE dev)
{
    PHCD_DEVICE_HOST dh;
    ULONG length;
    ULONG total;

    dh = dev->Host;
    if ((xhciAdaptDevObj(dh)->StartCaps & RDCU_CAP_SELECTS_CONFIG) != 0 ||
        dev->Hub != NULL || dev->Config == NULL || dev->ConfigLength < 4) {
        return RDCU_OK;
    }
    length = dev->ConfigLength;
    total = (ULONG)dev->Config[2] | ((ULONG)dev->Config[3] << 8);
    if (total < length) {
        length = total;
    }
    return XhciAdaptDevSelectConfig((RDCU_DEV *)(PVOID)dh, dev->Config,
                                    (RDCU_U32)length,
                                    (const RDCU_U8 *)RDCU_NULL, 0);
}

/* The xHCI part's exact answer (rdcuxhc.h; section 3.6): the USBD status
 * of the device's last outermost call of the device layer; a call before
 * any, 0, success. Context: work; no lock. */
RDCU_U32 RdcuXhciDevUsbd(RDCU_DEV *dev)
{
    if (dev == RDCU_NULL) {
        return (RDCU_U32)HCD_USBD_INVALID_PARAMETER;
    }
    return xhciAdaptDh(dev)->Usbd;
}
