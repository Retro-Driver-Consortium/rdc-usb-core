# The EHCI core when the doorbell is not answered or the halt is not seen

What was run for design record 0016 (the EHCI core keeps what a controller may still reach until it sees the halt) on branch `wt/ehci-stop`, from `dev` at `8988115`: the code at `6b31501`, the host test at `9ceb5fa`. Host tests are register-model readings on the build host. The harness was not run and no guest was started: QEMU's EHCI answers the doorbell, so the hold cannot be made there, and the build host's processor was saturated by other work. Nothing was read on a physical machine or in an operating system.

## The checks

| What | Result |
|---|---|
| `arrival.py check --plan src-usbnt.json` | 7 files, 39,555 code tokens, 60 permitted regions (record 0016's twelve of `hcehci.c`, four of them widening records 0010's and 0012's), 0 differences |
| `arrival.py make --plan src-usbnt.json` | the files written byte for byte as edited; the manifest's row of `hcehci.c` takes its new SHA-256, region count and record text |
| `arrival.py check`, the candidate's plan | 2 regions applied, 0 differences beyond them |
| `ranges.py check` | 0 failures |
| Self-tests: `arrival.py`, `ranges.py` | 0 failures each |
| `hcehci.c` with Open Watcom 2 at rdc-usb-dos's options for its core image (`-q -bt=windows -mf -s -zl -ox -wx -we -zp4 -ei`) | no message |
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the ten host tests (with `test_ehci_stop`) 0 failures each, 0 build warnings |

`scripts/build-usb.ps1` was not run.

## The host test against altered copies

`tests/host/test_ehci_stop.c` built with Open Watcom 2. It needs record 0016's fields (`EHC.Kept`), so it was not built against `8988115`'s `src/`.

| Built against | Failures | Where |
|---|---|---|
| this branch's `src/` | 0 | |
| the doorbell's result ignored (every unlink taken as proven) | 25 | queue heads freed after an unanswered doorbell, on a controller that went during the wait and on one marked removed; the transfer on client pages ended and its callback run, not held; a later transfer on the pipe accepted; nothing logged |
| the stop's result ignored (every stop taken as halted) | 6 | a halt never seen: `UsbShutdown` `USB_OK`, not logged, more than the halt written, the held transfer ended, the release reading the controller |
| the start's time-out not stopping the controller | 3 | Run/Stop left set after a start that failed; a controller that went as the start timed out not kept |

The altered copies were made outside the repository and are not tracked; each changed only `src/ehci/hcehci.c`.

## The start's halt before its reset (record 0016, section 9)

On branch `wt/core-fixes`. Emulator readings: none; these are host tests and compiles on the build host.

| Check | Result |
|---|---|
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the ten host tests 0 failures each, 0 build warnings; `test_ehci_stop` with its four new cases |
| `test_ehci_stop.c` against an altered copy, the start's halt result ignored again (Open Watcom 2) | 7 failures: HCRESET written to a running controller, the start succeeding, nothing kept, nothing logged |
| `arrival.py check` with `src-usbnt.json` | 61 regions applied, 0 differences |
| `arrival.py make` with `src-usbnt.json` | `src/ehci/hcehci.c` byte for byte |
| `arrival.py check` (candidate), with `harness-usbnt.json`; `ranges.py check` | 0 differences, 0 failures |
| `scripts/build-usb.ps1` | every unit ok with the Windows 2000 DDK, WDK 7.1 and Open Watcom 2; the link of `src/` 24 unresolved names, 0 outside the seam; the NT 4.0 DDK not among the kits used, its column not built |

## Not read

- The harness (`tests/harness`, QEMU): not run. QEMU's EHCI answers the doorbell and halts; what the harness could read is that the usual path is unchanged, which the host test reads in its first case.
- The hosts with this core: rdc-usb-windows's NT 3.1 to 4.0 image, rdc-usb-dos's image (each when its `core.commit` moves; record 0016, section 6).
- A physical controller that does not answer the doorbell or does not halt.
