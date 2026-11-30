# The interim xHCI start's kept mark and a removed controller's fence (roadmap questions 37 and 39 (3))

What was run for record 0013, section 8 (a controller found running that does not halt marked kept; roadmap question 37, task 3.10) and record 0019, question 3 (a removed interim xHCI controller fenced as record 0018 fences an EHCI; roadmap question 39, task 3.16), on branch `wt/xhci-kept-fence` from `dev` at `514840a`, at its commits `99de5b6` and `6e277f7`, and what was read. Host tests and compiles on the build host; the harness's `xhci` configuration in QEMU, an emulator reading, single.

## The checks

| Check | Result |
|---|---|
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the fourteen host tests 0 failures each with each compiler, 0 build warnings |
| `test_xhci_halt.c` against the core before the change, and against an altered copy (Open Watcom 2) | `514840a`'s `hcxhci.c`: 4 failures; the mark dropped, the log lines kept: 2 |
| `test_xhci_gaps.c` against the core before the change, and against two altered copies (Open Watcom 2) | `99de5b6`'s `hcxhci.c`: 11 failures; `XhciCancel` not calling the fence: 11; a refusal not holding the transfer on client pages: 3 |
| `arrival.py check` with `src-usbnt.json` | 93 regions applied, 0 differences |
| `arrival.py make` with `src-usbnt.json` | `src/xhci-interim/hcxhci.c` byte for byte; the manifest's row for it follows |
| `arrival.py check` (candidate), with `harness-usbnt.json`; `ranges.py check` | 0 differences, 0 differences, 0 failures |
| `arrival.py --self-test`, `ranges.py --self-test` | 0 failures each |
| `scripts/build-usb.ps1` | every unit ok with the NT 4.0 DDK, the Windows 2000 DDK, WDK 7.1 and Open Watcom 2; the link of `src/` 25 unresolved names with each, 0 outside the seam (`OsPciBusMasterOff` among them, as before) |
| `tests/compile/build-contract.ps1` | the eleven compiles ok |

The altered copies were made in the working tree, run, and put back; they are not tracked.

## The harness

`tests/harness/run_harness.py --only xhci`, built with GCC 15.2.0 and GNU Binutils 2.46 in WSL, run in QEMU 11.1.0 (https://gitlab.com/qemu-project/qemu, commit e470268ff4), QEMU's default accelerator; QEMU ended by the runner by its process id. Emulator reading, single, of `6e277f7`'s `src/`: 71 checks, 70 pass, 0 failed, 1 not read (no BIOS handoff under SeaBIOS), as `docs/testing/xhci-interim-gaps.md` read before the change. QEMU's `qemu-xhci` halts when asked and is not removed during the run, so the reading shows the usual paths unchanged (devices unplugged and released among them), not the new ones, which the host tests read.

## Not read

- A controller found running that does not halt, on an emulator or on hardware.
- A removed xHCI controller with a transfer on client pages outstanding, on an emulator or on hardware; a host's `OsPciBusMasterOff` (none of the hosts' pins defines it yet; record 0018, section 6).
