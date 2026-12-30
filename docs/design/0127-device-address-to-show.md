# 0127 - The device's address, for a host to show

Status: proposed, contract 0.51.

## 1. Why

rdc-usb-dos's USB Tree has a line for each device's address, and showed 0 for
every one: the contract gave none. The other hosts can show it too.

## 2. What is added

`RDCU_DEV_INFO` gains `Address` (`RDCU_U32`), appended after `TtPort`: the
device's address on its bus, 1 to 127, or 0 where it is not known. It is there
to be shown. It may change over a reset, and no call takes one, so a host
identifies a device by its handle and `Generation` as before.

- The shared layer (`UsbDlDevInfo`; UHCI, OHCI, EHCI): `USB_DEV.Address`, which
  the core gave.
- The xHCI core (`XhciAdaptDevInfo`): the USB Device Address of the Slot Context
  in the device's output context, where the controller writes the one it chose
  (xHCI 1.2, section 6.2.2). It is read when the host asks; nothing is sent to
  the controller. 0 for a device with no slot, or one not addressed yet. While a
  controller recovers and its devices get new slots, it may be the one the slot
  had before for a moment.

A minor change, as record 0066's: every field before it keeps its offset, and a
host is compiled against the contract of the core it calls.

## 3. Tests

`tests/compile/contract_host.c`: the version, the offset and the size on both
layouts. `tests/host/test_ctdev.c`: the shared layer's answer.
`tests/host/test_xadapt_dev.c`: no slot, the device's own slot beside others, a
slot with no context.
