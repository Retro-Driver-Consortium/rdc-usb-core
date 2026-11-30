# The harness with real interrupt delivery: first reading

The reading of design record 0049: the harness's eight interrupt configurations, in which the bare-metal kernel takes each controller's interrupt through the 8259s on its vector with `RdcUsbUseInterrupts=1` and polls only after a claimed interrupt, for UHCI, OHCI, EHCI and the interim xHCI core; the two planted faults; and every configuration, polled and interrupt, in one run. Branch `wt/irqh`, from `c14f4fa`, the harness as committed at `25820e3`. **Emulator readings in QEMU; each configuration's reading is single, but for the eight interrupt configurations, read twice (the first run and the whole run).** No physical controller was read.

## Answer

| Reading | Result |
|---|---|
| The five polled kernels, this branch against `c14f4fa` | byte for byte the same (`cmp`) |
| The eight interrupt configurations, first run | 454 + 47 = 501 checks: 495 pass, 0 fail, 6 not read (the rows the polled configurations have "not read") |
| `--plant-irq masked` on `uhci-irq`, `ehci-irq`, `xhci-irq` | each fails: 10, 8 and 13 checks fail, among them "the harness's polls ran only after a claim" (0 deferred runs, 0 claims) on all three |
| `--plant-irq noack` on the same three | each fails: 11, 9 and 14 checks fail, among them "no line masked by the storm guard" (line 10 masked after 1,000 unclaimed interrupts) on all three |
| Every configuration in one run | 1,116 checks: 1,098 pass, 0 fail, 18 not read; the fourteen polled configurations 615 checks (603 pass, 12 not read), the eight interrupt ones 501 (495 pass, 6 not read) |

## What was built

| | |
|---|---|
| Source | rdc-usb-core, branch `wt/irqh`: `src/` as at `c14f4fa`, unchanged; `tests/harness` as at `25820e3` |
| Images | GCC 15.2.0 and GNU Binutils 2.46 in WSL (`gcc`, `ld`, `objcopy`); the five polled images (19 units for `all`, 16 for each other) and the five interrupt images (21 and 18 units, `irq.c` and `irqstub.S` added, `os.o` and `main.o` renamed by `objcopy --redefine-sym`); no output from any unit, `objcopy` run or link |
| Polled kernels | `kernel-<image>.elf` of the five polled images built on this branch and from `c14f4fa` by the same runner command: `cmp` finds them the same |

## What it ran on

QEMU 11.1.0 (https://gitlab.com/qemu-project/qemu, commit e470268ff4), `qemu-system-i386` for Windows, TCG, `-machine pc -m 256 -nodefaults`, SeaBIOS as QEMU ships it. One QEMU at a time.

```
python tests/harness/run_harness.py --cc "wsl -e gcc" --ld "wsl -e ld" --qemu <qemu-system-i386> --work <folder> --only <configurations>
python tests/harness/run_harness.py ... --plant-irq masked --only uhci-irq ehci-irq xhci-irq
python tests/harness/run_harness.py ... --plant-irq noack --only uhci-irq ehci-irq xhci-irq
```

## The interrupt configurations

As QEMU routes them (each controller function's line as `harness: irq:` logs it): every line level-triggered (`elcr 0c00`: lines 10 and 11), MSI and MSI-X off on every function. The counts are `tirq`'s at the end of the first run, after every device's removal.

| Configuration | Checks (pass / fail / not read) | Controllers: line, claims | Lines: interrupts, unclaimed | Deferred runs |
|---|---|---|---|---|
| `uhci-irq` | 47 / 0 / 0 | UHCI 00:02.0: 10, 193 | 10: 193, 0 | 193 |
| `ohci-irq` | 48 / 0 / 0 | OHCI 00:02.0: 10, 158 | 10: 158, 0 | 158 |
| `ehci-irq` | 42 / 0 / 2 | EHCI 00:02.0: 10, 79 | 10: 79, 0 | 79 |
| `ehci-uhci-irq` | 77 / 0 / 1 | UHCI 00:1d.0: 10, 19; UHCI 00:1d.1: 10, 127; UHCI 00:1d.2: 11, 17; EHCI 00:1d.7: 11, 65 | 10: 146, 0; 11: 82, 0 | 228 |
| `ehci-ohci-irq` | 66 / 0 / 0 | OHCI 00:05.0: 10, 146; EHCI 00:05.1: 11, 65 | 10: 146, 0; 11: 65, 0 | 211 |
| `xhci-irq` | 77 / 0 / 1 | xHCI 00:02.0: 10, 880 | 10: 880, 0 | 880 |
| `xhci-nec-irq` | 61 / 0 / 1 | xHCI 00:02.0: 10, 766 | 10: 766, 0 | 766 |
| `xhci-ehci-uhci-irq` | 77 / 0 / 1 | UHCI 00:1d.0: 10, 19; UHCI 00:1d.1: 10, 0 (no device); UHCI 00:1d.2: 11, 0 (no device); EHCI 00:1d.7: 11, 314; xHCI 00:1e.0: 10, 350 | 10: 369, 0; 11: 314, 0 | 683 |

Every check of the polled configuration of the same name passed in each, the 8 MB writes and reads and the UAS streams on the xHCI ones among them; the rows "not read" are the polled ones' (QEMU's refusals on EHCI alone, the hub's removal on a UHCI companion, the BIOS handoff with no legacy capability). Two lines were each shared by two controllers in `ehci-uhci-irq` (10: UHCI 1d.0 and 1d.1; 11: UHCI 1d.2 and the EHCI) and line 10 by three in `xhci-ehci-uhci-irq`; on every line every interrupt was claimed by a controller of it. No spurious interrupt on line 7 or 15 was counted, no line was masked by the storm guard, no processor exception was logged, QEMU logged no guest error. In each configuration the deferred runs equalled the claims: each claim was followed by its own run before the next claim.

## The planted faults

**`--plant-irq masked`** (every line left masked; `masks ff ff` in the set-up line):

| Configuration | Checks (pass / fail / not read) | What failed |
|---|---|---|
| `uhci-irq` | 14 / 10 / 0 | every device's enumeration (the hub's descriptor read failed, -3), the hot plug, "delivered and claimed" (0 claims), "the harness's polls ran only after a claim" (0 deferred runs), the accounting, a device left, an error line |
| `ehci-irq` | 28 / 8 / 2 | the bulk transfers, both interrupt reports, the periodic tree, the hot plug, "delivered and claimed", "the harness's polls ran only after a claim" |
| `xhci-irq` | 14 / 13 / 1 | every device's enumeration (Enable Slot failed), the UAS device, the three hot plugs, "the harness's polls ran only after a claim", an error line |

With no interrupt delivered the run is not stopped at the first transfer: the shared layer's `UsbTransfer` cancels at its time-out and the cancel's own poll, which the gate does not cover, collects what the controller had finished (record 0049, section 3.5), so on `ehci-irq` the devices were still enumerated, by time-outs, and the transfers of the test class failed. On `xhci-irq` no device was served, so its row "delivered and claimed" has no controller to read; its polls' row failed. QEMU logged three DMA failures on `xhci-irq`, all inside the window of the start of a controller found running (record 0018), which the guest error check accepts, so that check passed.

**`--plant-irq noack`** (the lines unmasked, no core asked):

| Configuration | Checks (pass / fail / not read) | What failed |
|---|---|---|
| `uhci-irq` | 13 / 11 / 0 | as with the mask, and "no line masked by the storm guard": line 10, 1,000 interrupts, 0 claimed, masked |
| `ehci-irq` | 27 / 9 / 2 | as with the mask, and the storm guard's row, line 10 masked after 1,000 |
| `xhci-irq` | 13 / 14 / 1 | as with the mask, and the storm guard's row, line 10 masked after 1,000 |

The first cause each controller raised held its line; the kernel took 1,000 unclaimed interrupts on it, masked it, logged nothing else and went on, polled by time-outs as with the mask.

## Every configuration in one run

The whole runner with no `--only`: the five polled images and the two interrupt images it names built, then the 22 configurations one after another, each QEMU ended by its process id.

| Configurations | Checks | Pass | Fail | Not read |
|---|---|---|---|---|
| The fourteen polled | 615 | 603 | 0 | 12 |
| The eight interrupt | 501 | 495 | 0 | 6 |

Each interrupt configuration has the rows of the polled configuration of the same name, all with the same result, and the rows of record 0049, section 4.2 (seven on a machine with one controller, thirteen on `ehci-uhci-irq`). Its counts were within a few of the first run's: claims UHCI 194, OHCI 158, EHCI 79 (`ehci-irq`), xHCI 879 and 767 (`xhci-irq`, `xhci-nec-irq`), those of the shared machines the same as the first run's; on every line every interrupt claimed, none unclaimed, no storm, the deferred runs equal to the claims.

## Again, after the stub's alignment and the merge of dev

After `irqstub.S` was changed to call into C with ESP aligned to 16 (commit `52504f2`) and dev (`30bc4d2`) was merged into the branch (`330070f`; `src/` then dev's), the eight interrupt configurations and both planted faults were run again with the same command, one QEMU at a time.

| Reading | Result |
|---|---|
| The eight interrupt configurations | 501 checks: 495 pass, 0 fail, 6 not read, row for row as the first run; claims UHCI 193, OHCI 158, EHCI 79 (`ehci-irq`), xHCI 879 and 767, those of the shared machines as the first run's; every line's interrupts all claimed, no storm, no exception, the deferred runs equal to the claims |
| `--plant-irq masked` | `uhci-irq` 14 / 10 / 0, `ehci-irq` 36 / 6 / 2, `xhci-irq` 14 / 13 / 1 (pass / fail / not read): each fails, "the harness's polls ran only after a claim" failing on all three and "delivered and claimed" on the two that served a device |
| `--plant-irq noack` | `uhci-irq` 13 / 11 / 0, `ehci-irq` 27 / 9 / 2, `xhci-irq` 13 / 14 / 1: each fails, the storm guard's row on all three (line 10 masked after 1,000 unclaimed interrupts) |

`ehci-irq` with the mask failed six checks where the first planted run failed eight: which of the test class's transfers complete by the shared layer's time-out and cancel, and which fail, depends on timing (record 0049, section 3.5); the two interrupt rows failed in both.

## Not read

A physical controller; another device's interrupt on a controller's line (QEMU's `pc` machine with `-nodefaults` puts nothing else on lines 10 and 11); an edge-triggered line; MSI or MSI-X; a spurious interrupt (none counted); the I/O APIC; `--timing` with the interrupt configurations; `ohci-parts` and `ohci-out-unlimited` with interrupts; rdc-usb-dos's requests 1 to 3, designed in record 0049, section 5, not built.
