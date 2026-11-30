# The interim xHCI core's stop when the halt is not seen

What was run for design record 0015 (the interim xHCI core never reports as stopped a controller whose halt it has not seen) on branch `wt/xhci-stop`, from `dev` at `fdc97bd`: the code at `c7c23d8`, the host test at `580202d`. Host tests are register-model readings on the build host. The harness was not run and no guest was started: the build host's processor was saturated by other work. Nothing was read on a physical machine or in an operating system.

## The checks

| What | Result |
|---|---|
| `arrival.py check --plan src-usbnt.json` | 7 files, 38,976 code tokens, 52 permitted regions (record 0012's two regions of `hcxhci.c` in `XhciStop` and `XhciRelease` widened into record 0015's, and its two new ones), 0 differences |
| `arrival.py make --plan src-usbnt.json` | the files written byte for byte as edited; the manifest's row of `hcxhci.c` takes its new SHA-256 and record text |
| `arrival.py check`, the candidate's plan | 2 regions applied, 0 differences beyond them |
| `ranges.py check` | 3 files, 52 ranges, 40 edits (six of record 0015's: three of `usbnt.h`, three of `usbdisc.c`), 0 failures; `usbdisc.c` and `usbnt.h` compared, 0 differences |
| Self-tests: `arrival.py`, `ranges.py`, `strip_compare.py` (51 checks), `apply_renames.py` (33), `find_citations.py` (42) | 0 failures each |
| `scripts/build-usb.ps1`, MSVC 6.0 with the Windows 2000 DDK, WDK 7.1 for amd64, Open Watcom 2 | every unit ok; the link of every object under `src/` 24 names unresolved with each kit, none outside the seam. The NT 4.0 DDK was not on the build host and was not run |
| `hcxhci.c` with Open Watcom 2 at rdc-usb-dos's options for its core image (`-q -bt=windows -mf -s -zl -ox -wx -we -zp4 -ei`) | no message |
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the eight host tests (`test_class`, `test_ohci_handover`, the four `test_irq_*`, `test_xhci_halt`, `test_xhci_stop`) 0 failures each, 0 build warnings |

**After the merge of `dev` at `95985c2`** (its record 0014, discovery past a hidden function, which renumbered this record 0015): `arrival.py check --plan src-usbnt.json` 52 regions, 0 differences; the candidate's plan 0 differences; `ranges.py check` 52 ranges, 42 edits, 0 failures; `scripts/test-usb.ps1` the nine host tests (with `test_disc`) 0 failures each with MSVC 6.0 and Open Watcom 2, 0 build warnings.

## The host test against altered copies

`tests/host/test_xhci_stop.c` built with Open Watcom 2. It needs record 0015's names (`USB_ERR_DMAKEPT`, `USB_HC.DmaKept`), so it was not built against `fdc97bd`'s `src/`.

| Built against | Failures | Where |
|---|---|---|
| this branch's `src/` | 0 | |
| the stop as WINUSB 1.4 had it (Run/Stop cleared, a 50 ms wait, its result discarded) | 18 | a halt that never comes, all ones at the stop and during its wait: not kept, `UsbShutdown` `USB_OK`, not logged, the release reading the controller; all ones at the stop written to; a halt 70 ms late not released (the 50 ms wait ends first and the release, at the same moment, finds it still running) |
| the release not testing the mark | 4 | the release reads the controller after a halt not seen, and frees its memory once the controller has since halted |
| the start's time-out not stopping the controller | 3 | Run/Stop left set after a start that failed; a controller that went as the start timed out not kept |

The altered copies were made outside the repository and are not tracked; each changed only `src/xhci-interim/hcxhci.c`.

## Not read

- The harness (`tests/harness`, QEMU): not run. A controller that does not halt cannot be made in QEMU; what it could read is that a controller that halts is not kept, which the host test reads.
- The hosts with this core: rdc-usb-windows's NT 3.1 to 4.0 image, rdc-usb-dos's image (each when its `core.commit` moves; record 0015, section 6).
- A physical controller whose halt does not come.
