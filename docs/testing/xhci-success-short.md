# The xHCI core reads a Success with bytes left as a short packet, and rings the doorbell again behind a completion (design record 0070)

Host-only: a guest shows it only on a controller that reports a short packet as Success with bytes left, which none of this project's rigs is known to do (not read). No Fresco Logic controller has been read.

## What was run

- Before the change, the new vectors against `src/xhci/xhci_xfer.c` of the base (`wt/batch24` at `f14f61e8`), built with GCC under WSL (`-m32`, `XHCI_HOST_TEST`, the include folders and the files `scripts/test-usb.ps1` gives each suite): `tests/xhci98/test_xfer.c` 4917 checks, 19 failures, each a check of the new behaviour (a deferral not armed, a settle with nothing to settle, a sweep failing the deferred transfer as a dropped event, a refused retire not reported); `tests/xhci98/test_td.c` 67792 checks, 1 failure, its new sweep (62 of its 64 cases: the 31 TRBs before the last, by tail and by settle).
- After the change, the same build: `test_xfer` 4917 checks, 0 failures; `test_td` 67792 checks, 0 failures; `test_iso` 1550 checks, 0 failures; `test_cmd` 1156 checks, 0 failures. `xhci_xfer.c`, `test_xfer.c` and `test_td.c` compiled with `-std=c89 -pedantic -Wall -Wextra`: no warning in their own lines (the 54 each are the headers' calling-convention attribute under GCC).
- Nine altered copies of `src/xhci/xhci_xfer.c`, each built into `test_xfer` and `test_td` in the place of the file, each failing at least one: the effective code not set (both); the measurement's gate dropped; the residue's gate dropped; the deferral on the raw code (both); the end-of-transfer test on the raw class; the end-of-transfer test without the shape; the strict resolution on the effective code; the spurious resolution on the effective code; `ShortSuccesses` not counted (both).
- `scripts/arrival/strip_compare.py` with xHCI98's repository as the source: `src-xhci98.json` 107 files, 0 differences; `tests-xhci98.json` 60 files, 0 differences; the regions of `xhci_xfer.c`, `test_xfer.c` and `test_td.c` among those applied. `scripts/refresh-arrival-sha.ps1 -Lane shortdb`: the three files' rows refreshed into the branch's fragments.

## The doorbell rung again (record 0070, section 5)

- `tests/host/test_xhci_ringagain.c` built with GCC under WSL (`-m32`, the include folders and the files `scripts/test-usb.ps1` gives it): 116 checks, 0 failures. Rung once, under the lock, with the slot and the DCI, for a bulk pipe, an interrupt pipe, a pass that completed two TDs with three left, and stream 2 of an endpoint (the value's bits 31:16 the stream, the trace taken at site 4); withheld for each gate alone (the record's section 5 lists them); another stream owing a cancel not withholding it.
- Thirty altered copies of `src/xhci/xhci_xferio.c`, each built into the test in the place of the file (`XHCI_XFERIO_C_PATH`), each failing it: each of the gates removed in turn (the completion's four, the pipe's type both ways, the queued TD, the device's two, the controller's four, the pipe's and the endpoint's withholding, each of the seven fields that withhold, the streams' walk and each of its three fields), a cancel of another stream made to withhold, the stream's ID dropped from the value, the trace removed, the write removed.
- `test_xhci_done`, `test_xhci_claim`, `test_xhci_gone`, `test_xhci_fill`, `test_xhci_iso`, `test_xhci_xfermark`, `test_xhci_isopub`, `test_xhci_plan`, `test_xhci_promote`, `test_xhci_wideopen` and `test_xhci_ctl`, which include or link `xhci_xferio.c`, the same build: each exit 0. `xhci_devev.c` and `xhci_xferio.c` compiled with `-std=c89 -pedantic -Wall -Wextra`: no error and no warning in their changed lines.
- `scripts/arrival-usbnt/ranges.py check --map scripts/arrival/hcd-ranges.json` with xHCI98's repository as the source: 1759 edits, every destination 0 differences, `xhci_xferio.c`, `xhci_devev.c` and `xhci_xferio.h` among them.

## MSVC 6.0

- `scripts/test-usb.ps1 -Compiler msvc6` at the branch's head (`fdd92bb3`, both steps): 154 programs, each exit 0; `test_xfer` 4917 checks, `test_td` 67792, `test_iso` 1550, `test_cmd` 1156 and `test_xhci_ringagain` 116, 0 failures each, none with a build warning. Two programs report one build warning each in files this branch does not change: `test_isoslice` (`tests/host/test_isoslice.c`, line 467, C4307) and `test_xhci_hubctl`.

## The removed latch (record 0070, section 5.1)

- Built with GCC under WSL (`-m32`, the include folders and the files `scripts/test-usb.ps1` gives each suite): `tests/host/test_xhci_gonelatch.c` 74 checks, 0 failures; its test-build flavour, `test_xhci_gonelatch_qemu`, 79 checks, 0 failures; `test_xhci_ringagain` 128 checks, 0 failures; `test_xhci_adapt` and `test_xhci_done`, 0 failures.
- Twenty-one altered copies of the sources the latch touches, each built into the suites in the place of its file, each failing at least one: all 21 caught.
- `scripts/arrival/strip_compare.py` with xHCI98's repository as the source: `src-xhci98.json` 107 files and `tests-xhci98.json` 60 files, 0 differences. `scripts/arrival-usbnt/ranges.py check --map scripts/arrival/hcd-ranges.json`: 0 failures.
- MSVC 6.0 and Open Watcom 2, `scripts/test-usb.ps1` as part of `scripts/build.ps1` (the whole build, which passed): 168 programs on each compiler, each exit 0. `test_xhci_gonelatch` 74 checks, `test_xhci_gonelatch_qemu` 79 and `test_xhci_ringagain` 128, 0 failures each and no build warning, on both compilers; `test_xhci_adapt` and `test_xhci_done`, 0 failures on both.

## Not read

`hcdPipeResult`'s call of `HcdIoRingAgainLocked`: `xhci_devev.c` is built by the whole build alone. No guest; no controller known to need the doorbell. The Open Watcom 2 run of `scripts/test-usb.ps1`, left to the batch's whole build.
