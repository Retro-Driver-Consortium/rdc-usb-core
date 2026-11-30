# Interrupts switched on after the handler, read on dev

What was run to tick roadmap task 3.34 (design record 0052 with record 0049's sections 5.2 and 5.3), whose line left it unticked "until the branch is merged and its tests are read on `dev`": `wt/irqbuild` is merged into `dev` as `87209ae`; the readings below are of `dev` at `7b54ca0`, on the tree of a branch merged from it with no change of code, and were made first, in full, at `dev` `9d4b8b8` ("The first run", below). Host tests are register-model readings on the build host; **the harness readings are emulator readings in QEMU, each configuration single.** No physical controller was read. The branch's own readings are `interrupt-switch.md`.

## The host tests

`scripts/test-usb.ps1 -Rebuild` (every test built again), MSVC 6.0 and Open Watcom 2: 85 programs with each compiler, every one exit 0 and 0 failures. MSVC 6.0 reported 0 build warnings for each program. Open Watcom 2 reported 0 build warnings for 76 programs and 2 to 8 for the other 9, the connection manager's suites in `tests/xhci98` (`test_tbt_ring` 3, `test_tbt_icm` 6, `test_u4xd` 3, `test_u4cm` 3, `test_u4v2` 4, `test_tbt_select` 4, `test_tbt_hw` 2) and its adapter's in `tests/host` (`test_tbt_adapt` 8, `test_tbt_park` 4).

The programs record 0052, section 13 names, each exit 0 with 0 failures with both compilers:

| Program | What it holds of record 0052 |
|---|---|
| `test_irq_uhci` | the switch, its refusals, the concurrent poll, the switch off, the restart, the watchdog's rules and storm boundaries |
| `test_irq_ohci`, `test_irq_ehci` | each core's switch on its register model |
| `test_irq_xhci` | the interim xHCI core: IP kept, the handler held across each switch, the entry's last poll |
| `test_ohci_done` | OHCI's evidence on its done-queue model: the masked line beside a timer poll, the poll ahead of the handler, the clocks |
| `test_xhci_gaps` | the xHCI start's `IMAN` and `USBCMD` |
| `test_irq_thread` | the switch on, the switch off and the pending read against a second thread of the build host |
| `test_ehci_sleep`, `test_bios_ohci`, `test_zlp_uhci` | tests that started with interrupts on, switching the controller on after the start (or setting `IrqBuilt`) |

The altered copies of `interrupt-switch.md` were not built again here.

## The checks

| What | Result |
|---|---|
| `check-rules.py` | 161 files under `src/`, nothing found (one pending line let through, `src/include/usbhsvc.h` line 107, roadmap question 510) |
| `check-text.ps1` | 607 files, ASCII with CRLF endings |
| `ranges.py check` (the source ranges of `src/`, against the WINUSB 1.4 mirror under `external/`) | 3 files, 52 ranges, 182 edits, 0 failures |

Run as `python scripts/check-rules.py --root .`, `scripts/check-text.ps1 -Root .` and `python scripts/arrival-usbnt/ranges.py check --source-repo external/USBNT`, on the tree this record is committed on. The other arrival and range checks, the per-unit compiles and the contract compiles of `scripts/build.ps1` were not run for this record.

## The harness

GCC 15.2.0 and GNU Binutils 2.46 in WSL; QEMU 11.1.0 (https://gitlab.com/qemu-project/qemu, commit e470268ff4), `qemu-system-i386` for Windows, TCG, one QEMU of the run at a time.

```
python tests/harness/run_harness.py --cc "wsl -e gcc" --ld "wsl -e ld" --qemu <qemu-system-i386> --work <folder> --vm <folder>
python tests/harness/run_harness.py ... --plant-irq masked --only uhci-irq ohci-irq ehci-irq xhci-irq
python tests/harness/run_harness.py ... --plant-irq noack --only uhci-irq ehci-irq xhci-irq
python tests/harness/run_harness.py ... --plant-irq masked --irq-watch --only uhci-irq ohci-irq ehci-irq xhci-irq
```

**Every configuration** the runner has without `--ctl-qemu` (the `ctl-` configurations of record 0055 need the QEMU with `usb-ctlsplit` and were left out): 35 configurations, 1,838 checks, 0 failed, 18 not read. The eight interrupt configurations: 509 checks, 503 pass, 0 fail, 6 not read, the counts `interrupt-switch.md` records; each passes "each controller switched on after its start (record 0052)", and in each the deferred runs equalled the claims: 192 (`uhci-irq`), 158 (`ohci-irq`), 79 (`ehci-irq`), 228 (`ehci-uhci-irq`), 211 (`ehci-ohci-irq`), 880 (`xhci-irq`), 767 (`xhci-nec-irq`) and 683 (`xhci-ehci-uhci-irq`).

**The planted faults** (pass / fail / not read):

| Configuration | `masked` | `noack` | `masked` with `--irq-watch` |
|---|---|---|---|
| `uhci-irq` | 15 / 10 / 0 | 14 / 11 / 0 | 47 / 0 / 0 |
| `ohci-irq` | 18 / 6 / 0 | not run | 48 / 0 / 0 |
| `ehci-irq` | 29 / 8 / 2 | 27 / 10 / 2 | 42 / 0 / 2 |
| `xhci-irq` | 15 / 13 / 1 | 14 / 14 / 1 | 77 / 0 / 1 |

These are the counts of `interrupt-switch.md` but one: `ehci-irq` with `noack` failed one row more than there, "no error line from the core" (`usbnt: device 1: set configuration failed (-3)`), in a configuration the plant must fail; in the first run (below) it gave 28 / 9 / 2, as `interrupt-switch.md` records. Without the watchdog each `masked` configuration fails "the harness's polls ran only after a claim" and each `noack` one also fails the storm guard's row; with it each controller logs `interrupts do not arrive, polling` once and each configuration passes "the watchdog moved each controller to polling, logged (record 0052)".

## The first run

At `dev` `9d4b8b8`, before `dev` was merged: the same host tests and harness runs, with the same results but these. With Open Watcom 2 the ten programs above and 30 others each gave three build warnings more, W303 (a parameter `Hc` not referenced) at `src/common/usbenum.c` line 46 and `src/common/dmapool.c` lines 95 and 144, and `test_class` the first of them, which `dev` marks `(void)Hc` since; `uhci-irq` made 196 deferred runs and 196 claims; `ehci-irq` with `noack` gave 28 / 9 / 2.

## What the task reads

The task's text is met on `dev` by these readings and those of `interrupt-switch.md`: the cores' start masked, the appended `IrqStep`, `UsbControllerInterrupts` and `UsbIrqWatch` in the host tests above, the harness's interrupt configurations and planted faults in QEMU. Each host's order (NT, WDM, VxD, DOS) is by its own repository in the task's text, and is not read here.

## Not read

A physical controller; MSI or MSI-X; any host's use of the entries (rdc-usb-windows and rdc-usb-dos); a real `OsInterruptSync` against a handler on a second processor, the build host's threads standing for one; the `ctl-` harness configurations.
