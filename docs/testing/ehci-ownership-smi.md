# The EHCI core keeps the SMI on OS ownership change (record 0017)

What was run for design record 0017 (task 3.14), on branch `wt/core-fixes`, and what was read. Emulator readings: none here. Single readings on the build host.

## The checks

| Check | Result |
|---|---|
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the eleven host tests (with `test_ehci_handoff`) 0 failures each, 0 build warnings |
| `test_ehci_handoff.c` against an altered copy, WINUSB 1.4's write of 0 (Open Watcom 2) | 7 failures: the SMI on OS Ownership Enable cleared, the status bits not cleared |
| `arrival.py check` with `src-usbnt.json` | 63 regions applied, 0 differences |
| `arrival.py make` with `src-usbnt.json` | `src/ehci/hcehci.c` byte for byte |
| `arrival.py check` (candidate), with `harness-usbnt.json`; `ranges.py check` | 0 differences, 0 failures |

The altered copy was made outside the repository and is not tracked; it changed only `src/ehci/hcehci.c`.

## Not read

- The harness (`tests/harness`, QEMU): QEMU's EHCI has no USB Legacy Support capability (its `HCCPARAMS` EECP is 0), so the change is not reached there. (Read otherwise since: QEMU 11.1.0's `HCCPARAMS` reads `00006880`, EECP 68h, and the capability is there, BIOS Owned 0; `bios-hand-back.md`, "The hand-back in the harness".)
- A physical controller with a BIOS that serves the SMI; the hand-back itself (task 3.5).
