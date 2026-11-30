# The interim xHCI core's halt of a controller the firmware left running

What was run for design record 0013 (the interim xHCI core halts a controller the firmware left running, never resets one that has not halted, and gives the firmware 220 ms before every reset) on branch `wt/xhci-halt`, from `dev` at `3daf9d1`: the code at `b525e6a`, the host test at `7d41072`. Host tests are register-model readings on the build host; the harness readings are **emulator readings**, in QEMU, each configuration read **once** (a single reading). Nothing was read on a physical machine or in an operating system.

The branch's first form (`59d448a`, `1d51a5f`) waited only for a controller found running and reset a controller whose halt was not seen; its readings are replaced by those below.

## The checks

| What | Result |
|---|---|
| `arrival.py check`, the candidate's plan | 22 files, 63,095 code tokens and 443 script lines, 2 regions applied, 0 differences beyond them |
| `arrival.py check --plan src-usbnt.json` | 7 files, 38,827 code tokens, 50 permitted regions (48 and record 0013's two), 0 differences |
| `arrival.py check --plan harness-usbnt.json` | 6 files, 3,401 code tokens and 30 script lines, 24 permitted regions, 0 differences |
| `arrival.py make` with each of the three plans | the files and manifests written byte for byte as committed |
| `strip_compare.py` (`candidate/xhci98`) | 121 files, 619,324 code tokens and 260 script lines, 7 permitted regions, 0 differences; 16 files made from ranges left to `ranges.py` |
| `ranges.py check`, with `ranges.json` and with `arrival/hcd-ranges.json` | 0 failures each |
| Self-tests: `strip_compare.py` (51 checks), `apply_renames.py` (33), `find_citations.py` (42), `ranges.py`, `arrival.py` | 0 failures each |
| `scripts/build-usb.ps1`, MSVC 6.0 with the NT 4.0 DDK and with the Windows 2000 DDK, WDK 7.1 for amd64, Open Watcom 2 | every unit ok, no warning; the link of every object under `src/` 24 names unresolved with each kit, none outside the seam |
| `hcxhci.c` with Open Watcom 2 at rdc-usb-dos's options for its core image (`-q -bt=windows -mf -s -zl -ox -wx -we -zp4 -ei`) | no message |
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the seven host tests (`test_class`, `test_ohci_handover`, the four `test_irq_*`, `test_xhci_halt`) 0 failures each, 0 build warnings |

## The host test against the parent and against altered copies

`tests/host/test_xhci_halt.c` built with Open Watcom 2:

| Built against | Failures | Where |
|---|---|---|
| this branch's `src/` | 0 | |
| `3daf9d1`'s `src/` (the core before record 0013) | 74 | every case but a controller that reads all ones at the start and Controller Not Ready for good: no wait, the firmware's ring not empty at the reset; at phases 20, 40 and 54 ms of the firmware's timer, and with a capability whose firmware leaves the controller running, the command after the firmware's `ERDP` write times out; a halt that never comes is reset; removal at the start's read of `USBCMD` and during the wait, and Run/Stop set again, are not refused |
| the branch with the wait before the halt | 24 | the 220 ms from the halt seen to the reset, and the three timer interrupts with the controller halted, in the cases found running |
| the branch with a constant of 150 ms | 11 | the 220 ms from the halt seen, in each case that waits; at phase 54 ms also the three timer interrupts |
| the branch with no reads after the wait | 8 | removal during the wait (reset, written while removed, not logged as gone) and Run/Stop set again (reset) |
| the branch waiting only when found running | 8 | the controller found halted with an event in the firmware's ring, and the capability whose firmware halts the controller on release: no wait, the firmware's ring not empty at the reset, the command timing out |

The altered copies were made outside the repository and are not tracked; each changed only `src/xhci-interim/hcxhci.c`.

## The harness

Built with GCC and GNU Binutils in WSL, the five images with no warning from any unit or link; run in QEMU 11.1.0 (https://gitlab.com/qemu-project/qemu, commit e470268ff4), TCG, the harness's defaults; each QEMU killed by its process id at the end of its configuration.

| | Checks | Pass | Fail | Not read |
|---|---|---|---|---|
| This branch | 568 | 556 | 0 | 12 |
| `dev` at `3daf9d1` (`docs/testing/merge-irq-move-1.md`) | 565 | 553 | 0 | 12 |

The three more are the row of `xhci_extra`, "halted, the firmware given 220 ms before the reset", one per xHCI configuration, all pass: in `xhci`, `xhci-nec` and `xhci-ehci-uhci` the core found the controller as SeaBIOS left it, `USBCMD` `00000001h` (running) and `USBSTS` `00000008h` (EINT), halted it, and logged 220 to 222 ms before the reset. The other 565 rows are those of `3daf9d1`, the same 12 not read. (An earlier run of the row's last form failed the three xHCI configurations at their end: the row's variable had taken the name of one of the runner's own; corrected, and the whole harness run again for the counts above.)

**Whether the harness reproduces the collision: it does not, and cannot.** SeaBIOS leaves the xHCI running at the kernel's start in all three configurations, two of which (`xhci`, `xhci-nec`) have a keyboard on the xHCI at boot, so SeaBIOS has a keyboard to poll. But the harness's kernel disables interrupts at its first instruction (`boot.S`, `cli`) and never loads an interrupt table, so SeaBIOS's timer handler never runs once the multiboot loader has jumped to it; nothing writes `ERDP` behind the core, and `3daf9d1`'s core, which only halts and resets, already passed these configurations. A configuration with a keyboard on the xHCI at boot was therefore not added: it exists, and it shows nothing on the parent. The collision rests on rdc-usb-dos's readings (record 0013, section 1) and on the host test.

## The boot cost

The wait is made at every start of every xHCI, found running or not: 220 ms per xHCI on every host that builds the interim core (220 to 222 ms in the harness), beyond the start's own time. Not timed on the NT 3.1 to 4.0 or the DOS driver.

## Not read

- The DOS image with the core's wait in place of its own halt (rdc-usb-dos's step when its pin moves; `-cpu 486` with the PIT clock among its configurations, where a fixed 150 ms failed once). Owed before rdc-usb-dos removes its own halt.
- The NT 3.1 to 4.0 image with this core.
- A physical machine whose firmware polls an xHCI outside SMM; a firmware with a USB Legacy Support capability (QEMU has none).
