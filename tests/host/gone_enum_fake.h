/*
 * Successful controller and descriptor replies after a scripted port reset.
 * The real state machine handles each reply. The work service still runs
 * debounce, reset and CREATE_PDO, and handles the presentation result.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

/* Context: serialized enumeration work with the controller lock released. */
static ULONG gone_enum_reply(PHCD_PORT port, PHCD_USB_DEVICE arrival,
                             const XHCI_ENUM_EVENT *event,
                             PXHCI_ENUM_ACTION action)
{
    XHCI_ENUM_EVENT reply;
    ULONG result;

    result = XhciEnumStep(&port->Enum, event, action);
    if (event->Kind != XHCI_ENUM_EV_RESET_DONE ||
        action->Kind != XHCI_ENUM_ACT_ENABLE_SLOT) {
        return result;
    }

    memset(&reply, 0, sizeof(reply));
    reply.Ok = 1;
    reply.Kind = XHCI_ENUM_EV_COMMAND_DONE;
    reply.SlotId = 2;
    XhciEnumStep(&port->Enum, &reply, action);
    CHECK(action->Kind == XHCI_ENUM_ACT_ADDRESS, "slot reply leads to address");
    XhciEnumStep(&port->Enum, &reply, action);
    CHECK(action->Kind == XHCI_ENUM_ACT_GET_DEVICE, "address leads to descriptor");
    reply.Kind = XHCI_ENUM_EV_TRANSFER_DONE;
    reply.Bytes = 8;
    reply.Value = 64;
    XhciEnumStep(&port->Enum, &reply, action);
    reply.Bytes = XHCI_ENUM_DEVICE_DESC_BYTES;
    reply.Value = 0x0200;
    XhciEnumStep(&port->Enum, &reply, action);
    CHECK(action->Kind == XHCI_ENUM_ACT_GET_CONFIG, "device leads to configuration");
    reply.Bytes = XHCI_ENUM_CONFIG_HEAD_BYTES;
    reply.Value = reply.Bytes;
    result = XhciEnumStep(&port->Enum, &reply, action);
    CHECK(action->Kind == XHCI_ENUM_ACT_CREATE_PDO, "configuration leads to presentation");
    port->Device = arrival;
    return result;
}
