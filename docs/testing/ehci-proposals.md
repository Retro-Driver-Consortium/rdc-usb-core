# The EHCI stop's CONFIGFLAG with no companions, and the SMBus revision given by the host

What was run for design record 0040, sections 2 and 3, on branch `wt/core-ehcip`, from `dev` at `42dac30`: the code and host tests at `9a50d79`, read at `50c2ca1` (the documents beside them). Host tests are model readings on the build host. No harness configuration and no guest were run; QEMU has no SB700, and the stop on QEMU's `usb-ehci` alone (no companions) is left to rdc-usb-windows' readings.

## The checks

| What | Result |
|---|---|
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the 23 host tests with each, 46 runs, every one exit 0 with 0 build warnings; `test_ehci_stop` and `test_ehci_chip` 0 failures with each |
| `scripts/build-usb.ps1`, the four kits (MSVC 6.0 with the NT 4.0 DDK and with the Windows 2000 DDK, WDK 7.1's amd64 compiler, Open Watcom 2) | every unit "ok" with each kit, `src/ehci/hcehci.c` among them; the link per toolchain: 30 unresolved names, 0 outside the seam and the contract |
| `arrival.py check --plan src-usbnt.json` | 7 files, 51,913 code tokens, 203 permitted regions, 0 differences |
| `arrival.py check`, the candidate's and the harness's plans | 0 differences each |
| `ranges.py check`, with `ranges.json` | 3 sources, 52 ranges, 69 edits, 0 failures; six destinations 0 differences |
| `ranges.py check --map scripts/arrival/hcd-ranges.json` | 9 files, 256 ranges, 428 edits, 0 failures |
| `strip_compare.py`, `candidate/xhci98`; `apply_renames.py --check-map` | 154 files, 0 differences; the map checked |
| `strip_compare.py`, `rdcuqual/` | 37 files, 0 differences |
| The rule check | 19 files under `src/`, no fault |
| The text check | 451 files, ASCII with CRLF endings |

## The host tests against altered copies

Each altered copy changed one place of `src/ehci/hcehci.c` and was built and run with MSVC 6.0; the copy was restored after.

| Altered | Failures | Where |
|---|---|---|
| `CONFIGFLAG` written 0 at every stop whose halt is seen, as at `42dac30` | `test_ehci_stop` 3 | with no companion: `CONFIGFLAG` written and 0, the line not logged, and again at the second stop |
| The host's answer to `RdcUsbAmdSmbusRev` never taken | `test_ehci_chip` 7 | 3Bh given: not fixed, the scan made, not logged; 40h given: fixed by the scan, the scan made; 0 given: the scan made; 10h given with the function kept: not fixed |

## Not read

A host that answers `RdcUsbAmdSmbusRev`: none does yet (rdc-usb-windows' `rdcuehci.sys` to answer it in a change of its own). A machine with an SB700 or a controller with no companions.
