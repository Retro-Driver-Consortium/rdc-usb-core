# 0128 - An isochronous cancel on EHCI waits only for what it took off the schedule

Status: proposed. The contract stays at 0.50.

## Why

`IsoCancel` slept two frames after every cancel and every close of an isochronous pipe, also when the pipe had nothing on the schedule. The host holds the core's gate meanwhile, and on Windows XP a sleep of 2 ms lasts two timer ticks, 31 ms.

`usbaudio.sys` on Windows XP resets the pipe after every request of an asynchronous stream: read in a guest, the requests it sent in turn were a transfer, a reset, a transfer of the feedback pipe, an abort and a reset. A reset of an isochronous pipe closes and opens it. So each 10 ms of sound took 62 ms, and the device ran empty all the time.

## What changes

The cancel waits only when the pipe had a descriptor on the schedule. The wait is there for the controller, which may still hold a descriptor taken off in its own frame (EHCI 1.0, section 2.2.4, Isochronous Scheduling Threshold). With none taken off, the pipe's last descriptors were unlinked by `IsoPoll`, which does it two frames after a transfer's last one, so the controller is done with them and their memory can be given back at once. One case is kept apart: a poll more than 1,022 frames late unlinks a descriptor whose slot the controller may have reached again, and the next cancel then waits (`EISO.Lapped`).

## What stays

A cancel or close with a transfer on the schedule, and the UHCI and OHCI cores.

## Tests

`test_ehci_ctsched`: no time passes in a cancel and a close after the last request has ended; two frames pass in a cancel with a request on the schedule, and in the close after a poll a lap late.
