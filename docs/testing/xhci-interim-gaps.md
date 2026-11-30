# The interim xHCI core's gaps G1, G2, G5 and G7 (record 0019)

What was run for design record 0019 (task 3.16), on branch `wt/core-fixes`, and what was read. Host tests and compiles on the build host; the harness's `xhci` configuration in QEMU, an emulator reading, single.

## The checks

| Check | Result |
|---|---|
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the twelve host tests (with `test_xhci_gaps`) 0 failures each, 0 build warnings |
| `test_xhci_gaps.c` against altered copies (Open Watcom 2) | no abort after the time-out: 10 failures; the Command Ring Stopped completion taken as an answer: 1; the poll only acknowledging HSE: 41; PAGESIZE not read: 4; the data stage not split: 6 |
| `arrival.py check` with `src-usbnt.json` | 0 differences |
| `arrival.py make` with `src-usbnt.json` | `src/xhci-interim/hcxhci.c` byte for byte |
| `arrival.py check` (candidate), with `harness-usbnt.json`; `ranges.py check` | 0 differences, 0 failures |
| `scripts/build-usb.ps1` | every unit ok with the Windows 2000 DDK, WDK 7.1 and Open Watcom 2; the link of `src/` 25 unresolved names, 0 outside the seam; the NT 4.0 DDK not among the kits used |

The altered copies were made outside the repository and are not tracked.

## The harness

`tests/harness/run_harness.py --only xhci`, built with GCC 15.2.0 and GNU Binutils in WSL, run in QEMU 11.1.0 (https://gitlab.com/qemu-project/qemu, commit e470268ff4), TCG; QEMU ended by the runner by its process id. Emulator reading, single: 71 checks, 70 pass, 0 failed, 1 not read (no BIOS handoff under SeaBIOS). QEMU's `qemu-xhci` reports PAGESIZE 4 KB and no scratchpad, answers its commands and raises no host system error: the reading shows the usual paths unchanged (control transfers through the new data stage among them), not the new ones, which the host test reads.

## Not read

- A command the controller never answers, a host system or controller error, a PAGESIZE over 4 KB, a control buffer across a 64 KB line, on an emulator or on hardware.
