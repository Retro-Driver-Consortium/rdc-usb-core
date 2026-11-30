# The OHCI core reuses a TD only after the done queue returns it (record 0024)

What was run for design record 0024 (task 3.18), on branch `wt/core-fixes`, and what was read. Host tests and compiles on the build host; the harness in QEMU, emulator readings, single. No physical reading (roadmap question 15).

## The checks

| Check | Result |
|---|---|
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the thirteen host tests (with `test_ohci_done`) 0 failures each, 0 build warnings; `test_irq_ohci` with WritebackDoneHead masked by the handler and acknowledged by the poll; `fakeseam.c`'s `OsDmaAlloc` now page-aligned, every test passing with it |
| `test_ohci_done.c` against altered copies (Open Watcom 2) | completion from the ED's head alone, as before: 2 failures; a TD still out on the done queue reused: 1 |
| `arrival.py check` with `src-usbnt.json` | 91 regions applied, 0 differences |
| `arrival.py make` with `src-usbnt.json` | `src/ohci/hcohci.c` byte for byte |
| `arrival.py check` (candidate), with `harness-usbnt.json`; `ranges.py check` | 0 differences, 0 failures |
| `scripts/build-usb.ps1` | every unit ok with the Windows 2000 DDK, WDK 7.1 and Open Watcom 2; the link of `src/` 25 unresolved names, 0 outside the seam; the NT 4.0 DDK not among the kits used |

The altered copies were made outside the repository and are not tracked.

## The harness

`tests/harness/run_harness.py --only ohci ohci-parts ohci-out-unlimited ehci-ohci uhci ehci xhci`, built with GCC 15.2.0 and GNU Binutils in WSL, run in QEMU 11.1.0 (https://gitlab.com/qemu-project/qemu, commit e470268ff4), TCG; each QEMU ended by the runner by its process id. Emulator readings, single, of the branch with records 0016 to 0019 and 0024.

| Configuration | Checks | Failed | Not read |
|---|---|---|---|
| `ohci` | 37 | 0 | 0 |
| `ohci-parts` | 17 | 0 | 0 |
| `ohci-out-unlimited` | 5 | 0 | 1 (the 64 KB write with no budget, as before) |
| `ehci-ohci` | 52 | 0 | 2 (a device on EHCI alone, as before) |
| `uhci` | 36 | 0 | 0 |
| `ehci` | 33 | 0 | 0 |
| `xhci` | 71 | 0 | 1 (no BIOS handoff under SeaBIOS) |

In the OHCI configurations every transfer, bulk, interrupt and control, now completes only after QEMU's done queue has returned its TDs, so they read the new path in its ordinary case; QEMU writes its done queue each frame and never retires a TD late, so the late cases are the host test's.

## Not read

- A controller that writes its done queue late, on an emulator or on hardware.
