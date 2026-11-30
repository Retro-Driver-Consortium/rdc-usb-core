# A fatal controller error marks the controller failed; a removed EHCI fenced (record 0018)

What was run for design record 0018 (tasks 3.17 and 3.19), on branch `wt/core-fixes`, and what was read. Host tests and compiles on the build host; the harness in QEMU, emulator readings, single.

## The checks

| Check | Result |
|---|---|
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the eleven host tests 0 failures each, 0 build warnings; `test_irq_uhci`, `test_irq_ohci`, `test_irq_ehci` with four new cases each, `test_ehci_stop` with the fence |
| `test_irq_uhci.c`, `test_irq_ohci.c`, `test_irq_ehci.c` against altered copies, the poll only logging the fatal error as before (Open Watcom 2) | 45, 42 and 43 failures |
| `test_ehci_stop.c` against an altered copy, no fence asked (Open Watcom 2) | 7 failures: the fence not asked, the transfer on client pages not held when the host refuses |
| `arrival.py check` with `src-usbnt.json` | 67 regions applied, 0 differences |
| `arrival.py make` with `src-usbnt.json` | `src/uhci/hcuhci.c`, `src/ohci/hcohci.c`, `src/ehci/hcehci.c` byte for byte |
| `arrival.py check` (candidate), with `harness-usbnt.json` | 0 differences |
| `ranges.py check` | 0 failures (`usbnt.h`, `usbos.h`, `usbxfer.c` with record 0018's edits) |
| `scripts/build-usb.ps1` | every unit ok with the Windows 2000 DDK, WDK 7.1 and Open Watcom 2; the link of `src/` 25 unresolved names (`OsPciBusMasterOff` the new one), 0 outside the seam; the NT 4.0 DDK not among the kits used, its column not built |
| `tests/compile/build-contract.ps1` | every compile ok with MSVC 6.0, WDK 7.1, Open Watcom 2 and the Windows 2000 DDK (`contract_host.c` defining `RdcuSvcBusMasterOff`); the NT 4.0 DDK leg not built, for the same reason |

The altered copies were made outside the repository and are not tracked.

## The halt at the host's request (record 0018, section 7)

| Check | Result |
|---|---|
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the eleven host tests 0 failures each, 0 build warnings; `test_ehci_stop` with five cases of `UsbHaltController`, `test_irq_uhci`, `test_irq_ohci`, `test_xhci_stop` with two each |
| against an altered copy, `UsbHaltController` answering `USB_OK` whatever the core's halt said (Open Watcom 2) | `test_ehci_stop` 2, `test_xhci_stop` 1, `test_irq_uhci` 1, `test_irq_ohci` 1 failures |
| `arrival.py check` with `src-usbnt.json`; `make` | 75 regions applied, 0 differences; the four cores byte for byte |
| `ranges.py check` | 0 failures (`usbnt.h`'s `HCD_OPS.Halt` and `UsbHaltController`, `usbxfer.c`'s entry) |
| `scripts/build-usb.ps1`; `tests/compile/build-contract.ps1` | every unit and compile ok with the Windows 2000 DDK, WDK 7.1 and Open Watcom 2 (`contract_host.c` calling `RdcuCtlHalt`); the NT 4.0 DDK not among the kits used |

The harness was not run again for this section: QEMU's controllers halt, and the entry is not called by the harness.

## The harness

`tests/harness/run_harness.py --only uhci ohci ehci xhci`, built with GCC 15.2.0 and GNU Binutils in WSL (`tests/harness/osfence.c` linked), run in QEMU 11.1.0 (https://gitlab.com/qemu-project/qemu, commit e470268ff4), TCG; each QEMU ended by the runner by its process id. Emulator readings, single.

| Configuration | Checks | Failed | Not read |
|---|---|---|---|
| `uhci` | 36 | 0 | 0 |
| `ohci` | 37 | 0 | 0 |
| `ehci` | 33 | 0 | 1 (no BIOS handoff under SeaBIOS) |
| `xhci` | 71 | 0 | 2 |

QEMU raises none of the fatal errors and its controllers are not removed in these configurations: the readings show the usual paths unchanged, not the new ones, which the host tests read.

## Not read

- A fatal error or a removal on an emulator or on hardware.
- The hosts with the new pin (record 0018, section 6).
