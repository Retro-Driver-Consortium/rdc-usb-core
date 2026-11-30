# Tasks ticked on recorded readings under question 420

What was run and read to tick roadmap tasks 2.10, 3.8, 3.10, 3.12 to 3.21 and 6.5 under question 420 (maintainers: "Same rule, all repos (Recommended)"): a task whose full text is met by recorded emulator readings may be ticked, its line saying the readings are emulator readings. `dev` at `86e0fd7`, on the tree of a branch made from it with no change of code. The host tests below are register-model readings on the build host. No harness, no guest and no machine was read for this record; the emulator readings each task line names are those of the records it cites, in this repository, rdc-usb-windows and rdc-usb-dos.

## The run

| What | Result |
|---|---|
| `scripts/test-usb.ps1 -Rebuild` (every test built again), MSVC 6.0 and Open Watcom 2 | 75 host tests with each compiler, every one exit 0 and 0 failures; MSVC 6.0 0 build warnings; Open Watcom 2 0 build warnings except the connection manager's suites in `candidate/xhci98/test` (25, the count `cm-suites.md` and `ticks-after-merges.md` record) |

Among them the suites the ticked lines cite: `test_ehci_handoff` (task 3.14), `test_ehci_chip` (3.15), `test_xhci_halt` (3.10), `test_xhci_stop` (3.12), `test_ehci_stop` (3.13, 3.19, 3.20), `test_xhci_gaps` (3.16), `test_irq_uhci`, `test_irq_ohci` and `test_irq_ehci` (3.17), `test_ohci_done` (3.18), `test_sched`, `test_sched_uhci`, `test_sched_ohci` and `test_sched_ehci` (3.21). The altered copies of each branch's record were not built again here, and the arrival, range, rule and compile checks of `scripts/build.ps1` were not run for this record.

## What each task reads

| Task | Records | Kind |
|---|---|---|
| 2.10 | rdc-usb-windows `rdcu-nt-first-image.md`, `rdcu-nt-trimmed-image.md`, `usbnt-1.3-baseline.md` | emulator readings |
| 3.8 | `xhci-interim-first-reading.md`; rdc-usb-windows `rdcu-nt-xhci-interim.md`; rdc-usb-dos `dos-host-xhci-interim.md` | emulator readings |
| 3.10 | `xhci-firmware-halt.md`, `xhci-kept-and-fence.md`, `xhci-rerun-kept-and-rings.md`; rdc-usb-dos `dos-host-xhci-core-halt.md` | host tests, emulator readings |
| 3.12 | `xhci-unproven-stop.md`, `failed-controller-and-removed-fence.md`; rdc-usb-dos `dos-host-unproven-stop.md`; rdc-usb-windows `rdcuhcd-core-b3b7c8e.md` | host tests, emulator readings |
| 3.13 | `ehci-unanswered-doorbell.md`, `review-fixes-core.md`; rdc-usb-windows `rdcu-nt-shut-readings.md`, `rdcuhcd-core-b3b7c8e.md`; rdc-usb-dos `dos-host-contract-0.2.md` | host tests, emulator readings |
| 3.14 | `ehci-ownership-smi.md` | host tests; no emulator reading possible |
| 3.15 | `ehci-chip-fixes.md` | host tests; no emulator reading possible |
| 3.16 | `xhci-interim-gaps.md`, `xhci-kept-and-fence.md`, `xhci-rerun-kept-and-rings.md`; rdc-usb-windows `rdcu-nt-halt-readings.md`, `rdcuhcd-core-b3b7c8e.md`; rdc-usb-dos `dos-host-contract-0.2.md` | host tests, emulator readings |
| 3.17 | `failed-controller-and-removed-fence.md`; rdc-usb-windows `rdcu-nt-halt-readings.md`, `rdcuhcd-core-b3b7c8e.md`; rdc-usb-dos `dos-host-contract-0.2.md` | host tests, emulator readings |
| 3.18 | `ohci-done-queue.md` | host tests, emulator readings |
| 3.19 | as 3.17 | host tests, emulator readings |
| 3.20 | `ehci-unanswered-doorbell.md` | host tests |
| 3.21 | `interrupt-intervals.md` | host tests, emulator readings |
| 6.5 | rdc-usb-windows `nt31-msvc6-nt4ddk-load.md`, `rdcu-nt-first-image.md` | emulator readings |

What no task here reads, and why each line says so: a physical controller or machine (none was read); a controller that does not halt, a fatal controller error, a removal, an unanswered doorbell or the four gaps of task 3.16 (QEMU makes none of them); the EHCI legacy capability and the chips of task 3.15 (QEMU models neither).
