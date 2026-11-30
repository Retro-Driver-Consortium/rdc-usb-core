# The interim xHCI start's mark for a controller run again, and a removed controller's rings kept (roadmap questions 41 and 42)

What was run for record 0013, question 5 (a controller the firmware runs again during the start's wait marked kept; roadmap question 41, task 3.10) and record 0019, question 4 (the rings and contexts of a removed controller that is not fenced, or of one whose halt was not seen, kept at a pipe's close and a device's release; roadmap question 42, task 3.16), on branch `wt/xhci-q41` from `dev` at `3b77531`, at its commits `de04aab` and `8f2136f`, and what was read. Host tests and compiles on the build host; the harness's `xhci` configuration in QEMU, an emulator reading, single.

## The checks

| Check | Result |
|---|---|
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the fourteen host tests 0 failures each with each compiler, 0 build warnings |
| `test_xhci_halt.c` against the core before question 5, and against an altered copy (Open Watcom 2) | `3b77531`'s `hcxhci.c`: 4 failures; the new line (`Hc->DmaKept = 1;`) dropped, the log line kept: 2 |
| `test_xhci_gaps.c` against the core before question 4, and against five altered copies (Open Watcom 2) | `de04aab`'s `hcxhci.c`: 26 failures; the pipe close's keep dropped (`EpFree` whatever the state): 10; the device release's keep dropped (`SlotFree` whatever the state): 6; the stream open's refusal dropped: 8; the fence not asked at the close: 9; `DmaKept` alone not keeping: 4 |
| `arrival.py check` with `src-usbnt.json` | 97 regions applied, 0 differences |
| `arrival.py make` with `src-usbnt.json` | `src/xhci-interim/hcxhci.c` byte for byte at each commit; the manifest's row for it follows |
| `arrival.py check` (candidate), with `harness-usbnt.json`; `ranges.py check` | 0 differences, 0 differences, 0 failures |
| `arrival.py --self-test`, `ranges.py --self-test` | 0 failures each |
| `scripts/build-usb.ps1` | every unit ok with the NT 4.0 DDK, the Windows 2000 DDK, WDK 7.1 and Open Watcom 2; the link of `src/` 25 unresolved names with each, 0 outside the seam, as before |
| `tests/compile/build-contract.ps1` | the eleven compiles ok |

The altered copies were made in a scratch copy of the tree, run, and removed; they are not tracked.

## The harness

`tests/harness/run_harness.py --only xhci`, built with GCC 15.2.0 and GNU Binutils 2.46 in WSL, run in QEMU 11.1.0 (https://gitlab.com/qemu-project/qemu, commit e470268ff4), QEMU's default accelerator; QEMU ended by the runner by its process id. Emulator reading, single, of `8f2136f`'s `src/`: 71 checks, 70 pass, 0 failed, 1 not read (no BIOS handoff under SeaBIOS), as `docs/testing/xhci-kept-and-fence.md` read before the change. QEMU's `qemu-xhci` halts when asked, is not run again by SeaBIOS during the wait, and is not removed during the run, so the reading shows the usual paths unchanged (ten devices unplugged and released, fifteen pipes opened and closed, the rings freed), not the new ones, which the host tests read.

## Not read

- A controller the firmware runs again during the start's wait, on an emulator or on hardware.
- A removed xHCI controller whose fence is refused, with pipes closed and devices released after it, on an emulator or on hardware; a host's `OsPciBusMasterOff` (none of the hosts' pins defines it yet; record 0018, section 6).
