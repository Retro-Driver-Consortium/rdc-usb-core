# A cancelled transfer whose callback nothing asked for

What was run for the fix of a lost wake-up in the cancel of a transfer (design record 0117, section 2.3), on branch `wt/core-cancelkick` from `0d9d07bc`. Emulator readings and host tests; nothing was read on a real controller.

## The fault

Read in the source and reproduced in the host tests.

`CancelWork` waits until the marked requests have been called back. A request the controller finished during its own cancel is ended by the core's cancel in work context, after a wait in which its queue is off the schedule. A deferred run in that wait can spend the request's interrupt without seeing the queue. `HwPart` then found nothing marked on the pipe and asked for no deferred run. On a host that runs one only after an interrupt or when asked, the callback never came and `CancelWork` waited for ever.

## The guest loop

The harness's configuration `ehci-uhci-irq-ct` (devices behind UHCI companions unplugged with interrupts on; `tests/harness`), run again and again, three guests at a time, each run ended after its time. QEMU 11.1.0 (`v11.1.0-12130-ge470268ff4`), `qemu-system-i386`, `ich9-usb-ehci1` with its UHCI companions, TCG. One harness for all, that of branch `wt/core-uhcirig` at `a5aac4ca`; for `adb32626` without the two settings that core does not have.

| `src/` | Runs | Silent guests |
|---|---|---|
| `adb32626` | 60 | 4 |
| `1703a411` | 60 | 4 |
| `0d9d07bc` | 60 | 2 |
| this fix, `2c64a549` | 120 | 0 |

In each of the ten silent guests the stack held `CancelWork`: the drain of the cancelled requests had not ended. The dumps do not record where the request was or whether a deferred run was owed, so they do not by themselves show that each stall was this fault; what the loop shows is ten stalls in 180 runs without the fix and none in 120 with it. `HwPart`, `CancelWork`, UHCI's `CancelQueue` and `QhUnlink` are the same text in the three revisions without the fix.

## The host tests

New cases, with MSVC 6.0 and Open Watcom 2:

- `test_ctdev`: the core's `Cancel` and `CancelMarked` end the request themselves; a pipe's close, and its reset, end another pipe's request. Each asks for one deferred run and calls nothing back itself. The operations are the model core's, so these cases read the shared layer only, not a controller's isochronous close or reset.
- `test_uhci_ct`: an interrupt and a bulk request whose TD ends in the cancel's wait, the deferred run of its interrupt passing the unlinked queue.
- `test_ehci_ct`: the same on an interrupt queue head; and a queue refresh whose unlink is not proven, which ends the pipe's request.

Five altered copies of the correction on its own, in `tests/test-queue-shared-mutations.py`, `tests/test-queue-uhci-mutations.py` and `tests/test-queue-ehci-mutations.py`, each leave out one of the places that ask and fail the suite named for them with both compilers: the line in `HwPart` fails `test_ctdev` and, separately, `test_uhci_ct`; the ask after a close and the one after a reset fail `test_ctdev`; the kick after EHCI's refresh fails `test_ehci_ct`. No altered copy runs `test_ehci_ct`'s interrupt queue head case without the line in `HwPart`, so that case is not shown to fail without it.

## The build

`scripts/test-usb.ps1 -Rebuild`, once with MSVC 6.0 and once with Open Watcom 2, at `2c64a549`: each exit 0, with 174 test programs each exit 0 (the same 174 names counted in each log) and every script of altered copies exit 0. The commits after `2c64a549` on the correction's own branch change this record, its line in the index, record 0117, two rows of the arrival manifests and comments of `src/common/usbxfer.c` only. These counts are that branch's; a tree that also holds other work has more programs and copies, among them a second case and altered copy for the line in `HwPart`.

## Not shown

The loop unplugs devices behind UHCI companions only. EHCI's paths are read by the host tests alone; the isochronous close and reset paths of the three controllers have no case of their own for this fault. OHCI's cancels go through the same `HwPart`, with no case of their own in `test_ohci_ct`. The loop's count is a rate on one emulator under load, not a hardware rate.
