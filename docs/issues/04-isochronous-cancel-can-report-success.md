# An isochronous request marked for a cancel can end with success

Known issue, open. Present in 0.1.6.0 and unchanged by the release after it. Source review of the UHCI, OHCI and EHCI cores.

## What was observed

A cancel marks the requests of a pipe, then the core's hardware part runs without the controller lock for two milliseconds. A poll in that time does not look at the mark.

- **OHCI, during the wait.** The controller can finish a packet it was in when SKIP was set. If that retires the request's last ITD, the poll completes the request with its own status, RDCU_OK for the request and each packet's status in its list. `rdcuhost.h` allows this for a completion already collected when the cancel came. This one is later.
- **OHCI, after the take-back.** The take-back moves HeadP to the tail. A host that can run a poll between that step and the cancel's end can see a request whose frames have passed as retired, and ends it with RDCU_OK and its packets failed, though the controller did not touch it.
- **UHCI and EHCI.** The cancel unlinks the descriptors and clears their active bits first. A poll during the wait can then end a request whose frames have passed with RDCU_OK. With the active bit clear, a packet that never ran reads as a good one: with 0 bytes on UHCI and on EHCI behind a hub's transaction translator, and with the whole length asked on EHCI for a high-speed device.

Each request ends exactly once in all of these.

## Who can meet it

An ordinary full-speed isochronous device is enough. In rdc-usb-windows, `rdcuehci.sys` runs deferred work inside the cancel's wait. A request of a pipe that is aborted can then report success. A request whose own IRP was cancelled still reports cancelled, because the driver records that itself. The second OHCI case was not found to be reachable there, because the driver runs its polls and its worker one after the other. No field report names any of this, and no reading shows it.

## Where

`IsoCancel` and `IsoPoll` in [hcohci.c](../../src/ohci/hcohci.c) and [hcuhci.c](../../src/uhci/hcuhci.c), their counterparts in [hcehci.c](../../src/ehci/hcehci.c), and `Mark` and `HwPart` in [rdcudev.c](../../src/common/rdcudev.c). Design record 0024, section 6, states the OHCI behaviour.
