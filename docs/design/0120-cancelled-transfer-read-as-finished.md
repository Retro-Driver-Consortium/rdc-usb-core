# 0120 - A cancelled transfer read as finished by a poll

Built, with host tests.

## 1. The defect

A cancel takes a pipe's transfers off the hardware in one hold of the
controller lock and its caller ends them as aborted in a later hold. Between
the two holds the transfers are still on the pipe, and on three paths their
descriptors have already been cleared to a state that a deferred poll reads
as finished.

| Core and type | What the poll saw | What it reported | The gap |
|---|---|---|---|
| EHCI isochronous, high-speed and split | Active cleared by `IsoUnlinkAll` | `USB_OK`. High-speed packets with their full length, split packets with 0 | the 2 ms wait of `IsoCancel` and the return to the caller |
| EHCI control | tokens zeroed by `QhIdle` on a queue head linked again | `USB_OK` with the full data length, on IN with nothing received | the return from `EhciCancel` to the caller |
| UHCI isochronous | Active cleared by `IsoUnlinkAll` | `USB_OK` with 0 bytes | as EHCI isochronous |
| OHCI isochronous | the ED's head moved off the ITDs by `IsoTakeBack` | `USB_OK` with 0 bytes, each packet in error | the return from `IsoCancel` to the caller |

For isochronous pipes the poll also had to find the last frame passed. The
other paths do not have it. EHCI bulk and interrupt cancels empty the
queue's depth, which `CheckQueue` tests first. UHCI control, bulk and
interrupt cancels and OHCI control, bulk and interrupt cancels empty
`Used` or take the transfer out of the chain in the same hold. xHCI
reports a transfer from its Transfer Event only, and `HcdIoDrainPipe` takes
the cancelled ones off the queue in the hold that ends them.

## 2. The change

`USB_XFER.HwOff` already says that a cancel has taken a transfer off the
hardware. Set it on every transfer of the pipe in the hold that clears the
descriptors, and have `IsoPoll` of the three cores and the control part of
EHCI's `CheckQh` leave such a transfer to the caller. `UsbSubmit` clears the
mark, so a request used again starts without it. Each caller of these cancels
ends every marked transfer: an isochronous transfer is cancelled alone only
when it is the pipe's one transfer, and a control pipe has one at a time.

A flag on the transfer is used and not the ring's `Started`, which a submit
during the wait would set again.

What finished before the cancel must keep its own status and count. Such a
transfer could be told from the others only by the poll that the mark now
stops, so the isochronous cancel runs `IsoPoll` itself before it marks. OHCI
does this after its wait, when the controller has left the ED. EHCI's control
cancel already reads the queue head after the unlink. An EHCI or UHCI
isochronous transfer is taken as finished two frames or one frame after its
last frame, as in any poll. A cancel before that ends it as aborted.

## 3. What a host sees

A cancelled transfer ends as `RDCU_E_CANCELLED` with 0 bytes. Before this it
could end as `RDCU_OK` with a length that was never sent or received. A
Windows host reports `USBD_STATUS_CANCELED` and `TransferBufferLength` 0
where it could report success and the full length. Bulk and interrupt
requests, which carry storage data, commands and status, were not affected.
A storage driver's control requests on EHCI (Clear Feature, Get Max LUN, the
bulk-only reset) were: one that timed out could look successful, and the
driver would go on without the retry or reset it needs. It now sees the
cancel.

## 4. Host tests

`test_ehci_ct`, `test_uhci_ct` and `test_ohci_ct` run a deferred poll at every
unlock and in every wait of a cancel. They cover IN and OUT, with two queued
requests on isochronous, bulk and interrupt pipes and one on control, high
speed and split on EHCI. On EHCI they use both the core's cancel and the
contract's. The first request is unfinished, or finished in full or short
before the cancel and not yet polled, with polls inside the cancel and with
none. Afterwards the EHCI and UHCI tests submit the same request again and it
completes.

On the code before the change they failed 28 checks on EHCI, 12 on UHCI and
12 on OHCI. Of these, 20, 8 and 8 are cancelled transfers reported as
finished. The other 8, 4 and 4 are finished isochronous transfers that no
poll had read before the cancel, ended as aborted. Altered copies of each
core without the mark's test in the poll, and without the read of finished
transfers, fail, as do EHCI copies that do not set the mark. No guest or
hardware run was made.

MSVC 6.0 and Open Watcom 2 each passed the 149 host suites for xHCI, OHCI,
UHCI, EHCI and the shared contract fixtures with zero build warnings. 28 WDM
compiles passed on MSVC 6.0 x86 and WDK 7.1 amd64, Release and QEMU, with
warnings treated as errors.
