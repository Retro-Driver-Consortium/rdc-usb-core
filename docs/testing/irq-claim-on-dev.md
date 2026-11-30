# The interrupt a core claims, and a controller that reads all ones: read on dev

What was run and read to tick roadmap task 3.9 (design record 0012) under question 1045: the four cores' interrupt claims and their answer to a controller that reads all ones, read again on `dev`: first at `0e245d2`, then with `dev` at `2794b8d` merged in (which changes `src/xhci-interim/hcxhci.c`, the take-over's reads of all ones), on the tree of branch `wt/corenext`, which changes no code. Every reading below was made on both trees with the same counts, but for two named where they differ. **The host tests and the altered copies are register models on the build host; the harness and the removal readings are emulator readings in QEMU, each single.** No physical controller was read (question 491: emulator readings may close a hardware exit, each saying so).

## Answer

| Reading | Result |
|---|---|
| `scripts/test-usb.ps1 -Rebuild`, MSVC 6.0 and Open Watcom 2 | 86 host tests with each compiler, every one exit 0 and 0 failures; MSVC 6.0 0 build warnings; Open Watcom 2 0 build warnings except nine of the connection manager's suites in `tests/xhci98` (37 in all: `test_tbt_ring` 3, `test_tbt_icm` 6, `test_u4xd` 3, `test_u4cm` 3, `test_tbt_hw` 2, `test_tbt_adapt` 8, `test_tbt_park` 4, `test_tbt_select` 4, `test_u4v2` 4) |
| Among them `test_irq_uhci`, `test_irq_ohci`, `test_irq_ehci`, `test_irq_xhci`, `test_irq_thread`, `test_class`, `test_ohci_handover` | 0 failures each, with each compiler |
| Fourteen altered copies of the claims, the all-ones mark and `UsbSubmit`'s refusal | thirteen fail their core's test, one passes and is equivalent in every state the code reaches (below) |
| The harness, every configuration the runner has without `--ctl-qemu` | 35 configurations, 1,838 checks: 1,820 pass, 0 fail, 18 not read |
| The harness's eight interrupt configurations | 509 checks, 0 fail, 6 not read; on every line every interrupt claimed, none unclaimed, no storm |
| UHCI with its decoding disabled, in QEMU | "uhci: controller gone (status ffff)" once, then "device 0: removed"; the status register read `ffff` through the monitor |
| OHCI, EHCI and xHCI with their decoding disabled | no core logged the controller gone, and the monitor's read of the registers answered "Cannot access memory": an MMIO controller reading all ones was not read |

## What was built

| | |
|---|---|
| Source | rdc-usb-core `dev` at `0e245d2`, then `dev` at `2794b8d` merged into branch `wt/corenext` (`817b678`), the branch's change only this record and its entries |
| Host tests | `scripts/test-usb.ps1 -Rebuild`: MSVC 6.0 and Open Watcom 2, console programs |
| Altered copies | a script outside the repository: for each, a copy of one core's source (or `src/common/usbxfer.c`) with one line changed, built with that core's `test_irq_*` test, `fakeseam.c` and the shared layer by GCC 15.2.0 in WSL (`-m32 -std=gnu89`) and run; the unaltered tree built the same way first, each of the four tests 0 failures |
| Harness images | `tests/harness/run_harness.py`: GCC 15.2.0 and GNU Binutils 2.46 in WSL; eight images (`all`, `all-bios`, `all-irq`, `ehci`, `ohci`, `uhci`, `xhci`, `xhci-irq`), every unit with no output |
| Checks | `scripts/check-text.ps1` (614 files, this record among them, ASCII with CRLF, 16 self-test cases) and `scripts/check-rules.py` (163 files under `src/`, one header let through as pending under question 510): both exit 0 |

## What it ran on

QEMU 11.1.0 (https://gitlab.com/qemu-project/qemu, commit e470268ff4), `qemu-system-i386` for Windows, TCG, the harness's defaults.

## The altered copies

Each copy changes the one line named and is read by its core's `test_irq_*`:

| Copy | Change | Failures |
|---|---|---|
| `uhci-gone-not-marked` | UHCI's poll on a status of `FFFFh` no longer sets `Removed` | 29 |
| `uhci-gone-logged-as-error` | the mark cleared again just after it is set | 29 |
| `uhci-claims-when-off` | the handler claims the transaction causes with interrupts off too | 5 |
| `uhci-claims-all-ones` | the handler claims a status of `FFFFh` | 4 |
| `ohci-gone-not-marked` | OHCI's poll on `HcInterruptStatus` all ones no longer sets `Removed` | 17 |
| `ohci-gone-not-checked` | the all-ones test of OHCI's poll removed | 19 |
| `ehci-gone-not-marked` | EHCI's poll on `USBSTS` all ones no longer sets `Removed` | 17 |
| `ehci-claims-disabled` | the handler claims any status but 0, not only the causes `USBINTR` enables | 16 |
| `ehci-claims-all-ones` | the handler claims a status of all ones | 2 |
| `xhci-gone-not-marked` | the interim xHCI core's poll on `USBSTS` all ones no longer sets `Removed` | 25 |
| `xhci-gone-cmd-not-woken` | the poll's all-ones branch no longer wakes a command already waiting | 2 (woken at once, not after its 2,000 ms; nothing outstanding, no time-out logged) |
| `xhci-claims-ie-alone` | the handler claims on `IMAN`'s `IE` alone | 9 |
| `xhci-claims-ip-alone` | the handler claims on `IMAN`'s `IP` alone | 0 |
| `submit-not-refused-removed` | `UsbSubmit` no longer refuses a submission to a removed controller (read by `test_irq_uhci`) | 4 |

`xhci-claims-ip-alone` passes because the copy differs from the code only where `IP` is set with `IE` clear while `UseIrq` is set, and no state the code reaches has that: the handler returns at once unless `UseIrq` is set (`src/xhci-interim/hcxhci.c:2196` at `2794b8d`); `UseIrq` is set only by the switch on, after it has written `IE` 1 (2696 to 2699); the switch off clears `IE` and then `UseIrq` (2708 to 2710), inside `OsInterruptSync` (`src/common/usbxfer.c:559`), so no handler runs between them. It is not a gap of the test: the code's test of both bits is kept as record 0012 has it.

## The harness

Every configuration once on each tree: 35 configurations, 1,838 checks, 1,820 pass, 0 fail, 18 not read, the counts `interrupt-switch-on-dev.md` and `seam-names.md` record for the same configurations: the fourteen polled configurations 615 checks (12 not read), the eight interrupt configurations 509 (6 not read), the thirteen BIOS hand-back configurations 714 (0 not read). Each row not read gives its reason in the log, as in the records that added it (the six xHCI BIOS hand-off rows, SeaBIOS owning none; the six full-speed devices and hubs QEMU refuses on EHCI alone; the 64 KB write with no OHCI budget, QEMU's limit; a device QEMU keeps at 480 Mb/s on an EHCI never configured, and one plugged on such a port; the three hub removals on a UHCI companion, at which QEMU 11.1.0 aborts). The `ctl-` configurations of record 0055, which need a QEMU with `usb-ctlsplit`, were not run.

In the eight interrupt configurations each core's handler claimed every interrupt of its line: claims UHCI 193 and 194 (`uhci-irq`, on `0e245d2` and on the merge), OHCI 158 (`ohci-irq`), EHCI 79 (`ehci-irq`), xHCI 880 (`xhci-irq`) and 766 and 767 (`xhci-nec-irq`); on every line of every configuration, the shared ones included, the line's count equal to its claims, 0 unclaimed, no storm.

## A controller removed under the harness

The procedure of `irq-claim-and-dead-controller.md`, by the same script outside the repository, on the kernel `all` of this tree, interrupts off; each QEMU was ended by its own process id. Per controller one device behind it (a keyboard; a stick on EHCI); once it had enumerated, QMP `device_del` of the controller, then, the controller still present, its PCI command register written 0 through the monitor's port writes to `CF8h` and `CFCh`, and the log of the next 6 s read:

| | UHCI (`piix3-usb-uhci`) | OHCI (`pci-ohci`) | EHCI (`usb-ehci`) | xHCI (`qemu-xhci`) |
|---|---|---|---|---|
| `device_del` | accepted; still present 6 s later, none of the cores' lines logged | refused: "Device 'pci-ohci' does not support hotplugging" | accepted; still present, none logged | accepted; still present, none logged |
| The status register read by the monitor after the write | `portw[0xc002] = 0xffff` | "Cannot access memory" | as OHCI | as OHCI |
| The log after the write | "uhci: controller gone (status ffff)", "device 0: removed" | on `0e245d2` "ohci: unrecoverable error; controller failed", "device 0: removed"; on the merge "device 0: removed" alone | "device 0: removed" | "device 0: removed", "xhci: command 15 timed out", "xhci: command 10 timed out" |

UHCI reads the change: one line, the controller marked removed, the device removed, as on record 0012's branch. The MMIO controllers did not read all ones to the guest, so none of them read the change. OHCI's "unrecoverable error; controller failed", in one of the two runs, is the fatal-error path of task 3.17 (record 0018), which this reading does not test; that QEMU's OHCI raised it because the write also cleared bus mastering, and that whether it did depends on where the controller was in its frame, is inferred, not read. On xHCI each command of the removal waited its time-out, as in the first reading.

## Not read

A physical controller; an MMIO controller (OHCI, EHCI, xHCI) reading all ones, which its decoding disabled did not give the guest in stock QEMU; the hot removal of a host controller in QEMU (the `pc` machine keeps a controller after `device_del` until the guest's ACPI eject, which the harness does not make); a controller whose decoding is disabled while it asserts its line; the hosts' own images (NT, WDM, VxD, DOS) with these cores, each read by its own repository; the arrival, range and per-unit compile checks of `scripts/build.ps1` (no source changed); the host tests under GCC other than the altered copies' four.
