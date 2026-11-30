# Interrupts switched on after the handler, and the watchdog

The readings of design record 0052 with record 0049's sections 5.2 and 5.3 (roadmap task 3.34), on branch `wt/irqbuild` from dev `86e0fd7`, the code as committed at `59bf60f`, and then with the removal tested again before the PCI half of the switch off ("Again", below). Host tests and compiles on the build host; **the harness in QEMU, emulator readings, each configuration single.** No physical controller was read.

## Answer

| Reading | Result |
|---|---|
| `scripts/build.ps1` with its self-tests, at `59bf60f`, again with dev `81593b1` merged (`bb2b145`), and again with the test of a removal before the PCI half and `test_irq_thread.c` | `BUILD PASSED` each time: every host test with MSVC 6.0 and Open Watcom 2 (each program exit 0 with 0 failures), the compiles and links on the four toolchains, the text and rule checks, every arrival and range check 0 differences and 0 failures |
| Twenty-two altered copies of the code (MSVC 6.0) | each fails its program |
| Every harness configuration in one run | 1,124 checks: 1,106 pass, 0 fail, 18 not read |
| `--plant-irq masked`, the watchdog off | `uhci-irq`, `ohci-irq`, `ehci-irq` and `xhci-irq` each fail |
| `--plant-irq noack` | `uhci-irq`, `ehci-irq` and `xhci-irq` each fail |
| `--plant-irq masked --irq-watch` | the same four as with the mask alone: 217 checks: 214 pass, 0 fail, 3 not read; each controller moved to polling by the watchdog, its transfers passing by polling |

## The host tests

What each program covers is in record 0052, section 13 ("The host tests"). The altered copies, each built and run with the program named:

| Alteration | Program | Failures |
|---|---|---|
| the controller tested before the lock | `test_irq_uhci` | 5 |
| no unwind of the PIRQ enable | `test_irq_uhci` | 2 |
| no last poll at the switch on | `test_irq_xhci` | 2 |
| xHCI switch off writes IMAN 1 | `test_irq_xhci` | 1 |
| the switch on outside OsInterruptSync | `test_irq_xhci` | 2 |
| the switch off outside OsInterruptSync | `test_irq_xhci` | 2 |
| OHCI poll walks at first sight, no count | `test_ohci_done` | 21 |
| OHCI poll counts at first sight | `test_ohci_done` | 22 |
| OHCI poll never counts | `test_ohci_done` | 9 |
| OHCI threshold more than 20 | `test_ohci_done` | 6 |
| the note cleared only by the poll | `test_ohci_done` | 11 |
| a look sooner than 100 ms counted | `test_irq_uhci` | 4 |
| the interrupt entry in place of the pending step | `test_irq_uhci` | 9 |
| the storm compared by the quotient | `test_irq_uhci` | 12 |
| the PCI half of the switch off not tested against a removal | `test_irq_uhci` | 4 |
| the same, against the second thread | `test_irq_thread` | 1 |
| the controller tested before the lock, second thread | `test_irq_thread` | 2 |
| no unwind of the PIRQ enable, second thread | `test_irq_thread` | 2 |
| the switch on outside OsInterruptSync, second thread | `test_irq_thread` | 11 |
| the switch off outside OsInterruptSync, second thread | `test_irq_thread` | 9 |
| the pending read outside OsInterruptSync, second thread | `test_irq_thread` | 4 |
| the shared layer live only after the lock is released, second thread | `test_irq_thread` | 1 |

The fake seam runs on one thread and places the exclusion and another processor's poll by hooks. `test_irq_thread.c` makes them on a second thread of the build host's own (record 0052, section 13), UHCI's core alone. Against the code before `IrqPciOff`, `test_irq_uhci` fails at four checks and `test_irq_thread` at one: the PCI half of the switch off written to a controller a poll had marked removed.

## The harness

GCC 15.2.0 in WSL; QEMU 11.1.0 (https://gitlab.com/qemu-project/qemu, commit e470268ff4), `qemu-system-i386` for Windows, TCG, one QEMU of the run at a time. The planted readings were in part made with dev `81593b1` merged, which changes no file the harness builds.

```
python tests/harness/run_harness.py --cc "wsl -e gcc" --ld "wsl -e ld" --qemu <qemu-system-i386> --work <folder> --vm <folder>
python tests/harness/run_harness.py ... --plant-irq masked --only uhci-irq ohci-irq ehci-irq xhci-irq
python tests/harness/run_harness.py ... --plant-irq noack --only uhci-irq ehci-irq xhci-irq
python tests/harness/run_harness.py ... --plant-irq masked --irq-watch --only uhci-irq ohci-irq ehci-irq xhci-irq
```

**Every configuration.** The fourteen polled: 603 pass, 12 not read, as before this record (`harness-interrupt-delivery.md`). The eight interrupt ones: 503 pass, 6 not read, the rows of before and one more each, "each controller switched on after its start (record 0052)". The deferred runs equalled the claims in each: 193 (`uhci-irq`), 158 (`ohci-irq`), 79 (`ehci-irq`), 228 (`ehci-uhci-irq`), 211 (`ehci-ohci-irq`), 880 (`xhci-irq`), 767 (`xhci-nec-irq`) and 683 (`xhci-ehci-uhci-irq`), the counts before within one each.

**The planted faults** (pass / fail / not read):

| Configuration | `masked` | `noack` | `masked` with `--irq-watch` |
|---|---|---|---|
| `uhci-irq` | 15 / 10 / 0 | 14 / 11 / 0 | 47 / 0 / 0 |
| `ohci-irq` | 18 / 6 / 0 | not run | 48 / 0 / 0 |
| `ehci-irq` | 29 / 8 / 2 | 28 / 9 / 2 | 42 / 0 / 2 |
| `xhci-irq` | 15 / 13 / 1 | 14 / 14 / 1 | 77 / 0 / 1 |

Without the watchdog each `masked` configuration fails "the harness's polls ran only after a claim", and each `noack` one the storm guard's row as well. With it each controller logs `interrupts do not arrive, polling` once and the harness logs `watchdog moved <controller> (1)`, and the configuration's enumeration, transfers, hot plugs and removals pass by polling. With the watchdog on, the rows "delivered and claimed" and "the harness's polls ran only after a claim" are replaced by one, "the watchdog moved each controller to polling, logged". An earlier run of `--plant-irq masked --irq-watch` on the same code gave the same counts.

## Again, with the removal tested before the PCI half

With `IrqPciOff` and `test_irq_thread.c`: `scripts/build.ps1` with its self-tests `BUILD PASSED`, `test_irq_thread` 0 failures with each compiler; every harness configuration 1,124 checks, 0 fail; `--plant-irq masked --irq-watch` on the four configurations 217 checks, 0 fail; `--plant-irq masked` on `uhci-irq`, the one configuration of that plant run again, 10 checks failing as before. `--plant-irq noack` was not run again. The altered copies above were built from this code.

## Not read

A physical controller; a line routed elsewhere on real hardware; a claimed storm, read on the host tests only; MSI or MSI-X; any host's use of the entries (rdc-usb-windows and rdc-usb-dos, each by its own repository); a real `OsInterruptSync` (`KeSynchronizeExecution`) against a handler on a second processor, the build host's threads standing for one.
