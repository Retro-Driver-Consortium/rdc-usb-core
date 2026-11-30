# The interrupt a core claims, and a controller that reads all ones: first reading

The reading of design record 0012: the four cores' interrupt handlers and their response to a controller that reads all ones, as changed on branch `wt/irq` (commits `6751709`, the cores and `UsbSubmit`, and `b567024`, the host tests), against their parent `41a6d82` and against the record's first form (`582ade4`). **The host tests are register models on the build host; the harness and the removal readings are emulator readings in QEMU, each single.** No physical controller was read.

## Answer

| Reading | This branch (`b567024`) | The first form (`582ade4`) | `41a6d82` |
|---|---|---|---|
| `test_irq_uhci` | 0 failures (MSVC 6.0, Open Watcom 2) | 20 failures (Open Watcom 2) | 35 failures (Open Watcom 2) |
| `test_irq_ohci` | 0 failures | 21 | 31 |
| `test_irq_ehci` | 0 failures | 20 | 56, among them the storm during the unlink wait, interrupts on and off |
| `test_irq_xhci` | 0 failures | 15 | 42 |
| `test_class`, `test_ohci_handover` | 0 failures each | | |
| The harness, every configuration | 565 checks, 553 pass, 0 fail, 12 not read | 565, 553, 0, 12 | the same 565 rows |
| UHCI with its decoding disabled, in QEMU | "uhci: controller gone (status ffff)" once; the device removed | the same | 10,145 lines "uhci: controller error ffff" in about 6 s; the device removed |

## What was built

| | |
|---|---|
| Source | rdc-usb-core, branch `wt/irq`: `src/` as at `6751709`, `tests/host` as at `b567024`; for the comparisons the same test files against the `src/` of `582ade4` and of `41a6d82` (dev) |
| Host tests | `scripts/test-usb.ps1`: MSVC 6.0 and Open Watcom 2, console programs, each test with `fakeseam.c` and the shared layer; 0 build warnings with either. The comparisons built with Open Watcom 2 |
| Harness images | as `usbnt-harness-first-reading.md` and `xhci-interim-first-reading.md` record them: GCC 15.2.0 and GNU Binutils 2.46 in WSL; five images; no warning from any unit or link |
| Per-unit compiles | `scripts/build-usb.ps1`: every unit of `src/` and the seam's checks with MSVC 6.0 and the NT 4.0 DDK, MSVC 6.0 and the Windows 2000 DDK, WDK 7.1's amd64 compiler and Open Watcom 2: every unit "ok" (no warning); the link of every object, 24 names unresolved with each kit, none outside the seam |
| Arrival | `arrival.py check` with `src-usbnt.json` (7 files, 48 permitted regions applied, 0 differences), `candidate-usbnt.json` (0 differences) and `harness-usbnt.json` (0 differences); `arrival.py make` with `src-usbnt.json` writes the seven files byte for byte as committed; `ranges.py check` with `ranges.json` (34 edits; `src/common/usbxfer.c` compared, 0 differences) and with `hcd-ranges.json`, 0 failures; `strip_compare.py` with `candidate-xhci98.json`, 0 differences; the self-tests of `apply_renames.py`, `strip_compare.py`, `find_citations.py`, `arrival.py` and `ranges.py`, 0 failures |

## What it ran on

QEMU 11.1.0 (https://gitlab.com/qemu-project/qemu, commit e470268ff4), `qemu-system-i386` for Windows, TCG, `-machine pc -m 256`, the harness's defaults (`RdcUsbUseInterrupts` 0) and `RdcUsbOhciOutPackets=32`.

## The host tests

What each case checks is in `tests/host/README.md` and record 0012, section C. On this branch every case passed with both compilers.

**On `41a6d82`:**

- **EHCI:** with interrupts on and off, Port Change Detect, Frame List Rollover and Interrupt on Async Advance claimed and the first two acknowledged; with each enabled cause, the two that raise nothing acknowledged as well; in the unlink wait, with the controller's answer to the doorbell set and another device interrupting, the handler claimed the line 200 times without serving the other device (the model's storm), with interrupts on and with them off; the all-ones poll logged "ehci: host system error" at every call (interrupts off) or nothing (on), and did not mark the controller removed; and every case of the come-back sequence.
- **UHCI:** with interrupts off, the transaction causes claimed and acknowledged; the all-ones poll logged "uhci: controller error ffff" at every call (off) or nothing (on); the host system error the handler took not logged; every case of the come-back sequence. With interrupts on, the handler's claims were right.
- **OHCI:** the all-ones cases ("ohci: unrecoverable error" at every call with interrupts off, nothing with them on, the controller not marked removed), the unrecoverable error the handler took not logged, and the come-back sequence. The handler's claims were right.
- **xHCI:** `EINT`, `PCD` and `HSE` with `IP` clear claimed (on), `IP` raised with `IE` clear claimed (off); `HSE` and `PCD` acknowledged by the handler; no read-back of `IMAN`; the poll neither logged nor acknowledged a host system error; the all-ones poll did not mark the controller removed, and a command then waited its 2,000 ms, including one already waiting; the come-back sequence. `EINT` was cleared before `IP`, as section 5.4.2 requires.

**On `582ade4`** (the first form: the handlers changed, the poll marking the controller removed), every failure was in what the second form adds: the come-back sequence (after the mark, with the registers answering again and the port connected, the port read connected, the device stayed, a new submission was accepted, the outstanding transfer was not ended, and stop and release wrote and read registers, the release freeing the memory of a controller that answered again), the fatal error taken by the handler not logged (EHCI, UHCI, OHCI; OHCI's handler also read a marked controller), and for xHCI the doorbell rung after the mark when the poll ran as the command took the lock, the waiting command left to its 2,000 ms, and no read-back of `IMAN`.

## The harness

Every configuration, once on `b567024` (and once each on `582ade4` and `41a6d82`): the same 565 rows, 553 pass, 0 fail, 12 not read (the three BIOS hand-off rows of the xHCI configurations, SeaBIOS owning none; the two full-speed devices and two hubs QEMU refuses on EHCI alone; the 64 KB write with no OHCI budget, QEMU's limit; a device QEMU keeps at 480 Mb/s on an EHCI never configured, and one plugged on such a port; the two hub removals on a UHCI companion, record 0010, section C). The harness has no interrupt (`tests/harness/README.md`), so no configuration with `RdcUsbUseInterrupts` 1 was run; the handlers are read in the host tests only. In `ohci-out-unlimited` the OHCI core logged "ohci: unrecoverable error" once when QEMU stopped the controller: a halted controller does not read all ones.

## A controller removed under the harness

A script outside the repository drove the harness's `Guest`, the kernel `all` of each tree, interrupts off; each QEMU was killed by its own process id. Per controller, one device behind it (a keyboard; a stick on EHCI); once enumerated:

| | UHCI (`piix3-usb-uhci`) | OHCI (`pci-ohci`) | EHCI (`usb-ehci`) | xHCI (`qemu-xhci`) |
|---|---|---|---|---|
| QMP `device_del` of the controller | accepted; still present 6 s later | refused: "Device 'pci-ohci' does not support hotplugging" | accepted; still present | accepted; still present |
| The command register written 0 through the monitor's port writes to CF8h and CFCh; the status register then read by the monitor | `portw[0xc002] = 0xffff` | "Cannot access memory" | as OHCI | as OHCI |
| The log in the next 6 s, `b567024` and `582ade4` | "uhci: controller gone (status ffff)" once, "device 0: removed" | "device 0: removed" | "device 0: removed" | "device 0: removed", "xhci: command 15 timed out", "xhci: command 10 timed out" |
| The same, `41a6d82` | 10,145 lines "uhci: controller error ffff", "device 0: removed" | "device 0: removed" | "device 0: removed" | as above |

QEMU's `pc` machine accepted the removal of a hot-pluggable controller and kept it, waiting for the guest's ACPI eject, which the harness does not make. With its memory decoding off, an MMIO controller did not read all ones to the guest: no core logged the controller gone, and the ports read empty, so each device was removed by the port poll as before, and on xHCI each command of the removal waited its 2,000 ms. So only the UHCI case reads the change in QEMU.

## Not read

A physical controller; a shared interrupt line with another device, on NT or any host; interrupt mode in the harness; the NT 3.1 to 4.0 and DOS images with these cores, the NT host's unload among them; the cause of the NT 4.0 hang with WINUSB 1.4's xHCI core (record 0012, A.5); an MMIO controller reading all ones in QEMU; the hot removal of a host controller in QEMU; a controller whose decoding is disabled while it asserts its line; the xHCI cancel and pipe reset after removal with a slot; the host tests under GCC.
