# Interrupt endpoints polled at their own intervals (record 0021)

What was run for design record 0021 (task 3.21), on branch `wt/intervals` from `dev` at `3b77531`, at its commits `55a5add` (the code and host tests) and `c1ef06c` (the harness's `tsched`), and what was read. Host tests and compiles on the build host; the harness in QEMU, emulator readings, single. No physical reading (roadmap question 15).

## The checks

| Check | Result |
|---|---|
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the eighteen host tests (with `test_sched`, `test_sched_uhci`, `test_sched_ohci`, `test_sched_ehci`) 0 failures each with each compiler, 0 build warnings; every test links `src/common/usbsched.c` |
| `test_sched.c` with GCC 15.2.0 in WSL (`-std=c89 -pedantic -Wall -Wextra`, address and undefined-behaviour sanitizers) | 0 failures, 0 warnings |
| `test_sched_uhci.c`, `test_sched_ohci.c`, `test_sched_ehci.c` against the cores before the change (`dev`'s `hcuhci.c`, `hcohci.c`, `hcehci.c`, built with `SCHED_BEFORE`; Open Watcom 2) | 66, 64 and 113 failures: every interrupt endpoint reached in every frame (EHCI: in microframe 0 of every frame whatever its period), so eight endpoints of 8 ms share one phase; on EHCI the interrupt head's zero S-mask, and Mult 1 for the endpoints of 2 and 3 transactions |
| The host tests against twenty altered copies (Open Watcom 2), each made in a copy outside the repository and run, the tests named run | below |
| `arrival.py check` with `src-usbnt.json` | 134 regions applied, 0 differences |
| `arrival.py make` with `src-usbnt.json` | `src/uhci/hcuhci.c`, `src/ohci/hcohci.c` and `src/ehci/hcehci.c` byte for byte; the manifest's rows for them follow |
| `arrival.py check` (candidate), with `harness-usbnt.json`; `ranges.py check` | 0 differences, 0 differences, 0 failures |
| `arrival.py --self-test`, `ranges.py --self-test` | 0 failures each |
| `scripts/build-usb.ps1` | every unit ok, `src/common/usbsched.c` among them, with the NT 4.0 DDK, the Windows 2000 DDK, WDK 7.1 and Open Watcom 2, 0 warnings; the link of `src/` 25 unresolved names with each, 0 outside the seam |
| `tests/compile/build-contract.ps1` | the eleven compiles ok |

The altered copies, and the failures each gave:

| Altered copy | Tests run: failures |
|---|---|
| `usbsched.c`: periods capped at 64 frames | `test_sched` 3 |
| `usbsched.c`: full speed rounded up to a power of two | `test_sched` 8, `test_sched_uhci` 13, `test_sched_ohci` 13, `test_sched_ehci` 4 |
| `usbsched.c`: high speed not capped at 256 microframes | `test_sched` 5 |
| `usbsched.c`: the highest phase on a tie | `test_sched` 24, `test_sched_ehci` 0 |
| `usbsched.c`: the load of a phase the sum of its slots, not the heaviest | `test_sched` 1 |
| `usbsched.c`: the parent (n - 1) / 2, a heap's | `test_sched` 3,166, `test_sched_uhci` 48, `test_sched_ohci` 46, `test_sched_ehci` 18 |
| `usbsched.c`: the charge not taken back | `test_sched` 6, each core's test 1 |
| `usbsched.c`: 4 microframes placed as 2 | `test_sched` 260, `test_sched_ehci` 9 |
| UHCI: every frame list entry at the node of period one | `test_sched_uhci` 66 |
| UHCI: the node's chain not unlinked at a close | `test_sched_uhci` 57 |
| UHCI: every node linked to the node of period one | `test_sched_uhci` 48 |
| OHCI: every HCCA entry at leaf 0 | `test_sched_ohci` 64 |
| OHCI: the node's chain not unlinked at a close | `test_sched_ohci` 7 |
| OHCI: the node of period one not linked to the isochronous head | `test_sched_ohci` 19 |
| EHCI: the tree's S-mask 0 | `test_sched_ehci` 56 |
| EHCI: Mult left at 1 | `test_sched_ehci` 2 |
| EHCI: S-mask 01h for every endpoint, as before | `test_sched_ehci` 19 |
| EHCI: a split endpoint's start in any microframe | `test_sched_ehci` 11 |
| EHCI: a cancel relinking under the node of period one | `test_sched_ehci` 2 |
| EHCI: the tree's overlay not halted | `test_sched_ehci` 28 |

## The harness

`tests/harness/run_harness.py --only <configuration>`, one configuration at a time, built with GCC 15.2.0 and GNU Binutils 2.46 in WSL, run in QEMU 11.1.0 (https://gitlab.com/qemu-project/qemu, commit e470268ff4), QEMU's default accelerator (TCG); each QEMU ended by the runner by its process id. Emulator readings, single, of `c1ef06c`'s `src/` and `tests/harness` (a comment of `tclass.c` corrected since). Each configuration was first read once at `55a5add`, before `tsched` was added, with the same results less the `tsched` rows (`uhci` 36, `ohci` 37, `ehci` 33, `ehci-uhci` 58, `ehci-ohci` 52, `ohci-parts` 17 checks, 0 failed).

| Configuration | Checks | Failed | Not read | What `tsched` read |
|---|---|---|---|---|
| `uhci` | 39 | 0 | 0 | 32 frames to their end; the keyboard and the mouse behind the hub (`bInterval` 10) each in 4 of frames 0 to 31, 8 apart, at phases 0 and 2 |
| `ohci` | 40 | 0 | 0 | the same, on the HCCA |
| `ehci` | 36 | 0 | 2 (a full-speed device and a hub on EHCI alone, which QEMU refuses) | 32 frames to their end, no queue head with S-mask 0; the high-speed keyboard and mouse (`bInterval` 7, 64 microframes) each in 4 of the 256 microframes, in microframes 0 and 1 of their frames |
| `ehci-uhci` | 64 | 0 | 1 (a hub's removal on a UHCI companion, at which QEMU 11.1.0 aborts) | the EHCI and its three UHCI companions, each 32 frames to their end; the keyboard on the EHCI and the mouse on a companion each every 8 ms |
| `ehci-ohci` | 56 | 0 | 0 | the EHCI and its OHCI companion; the keyboard and the mouse each every 8 ms |
| `ohci-parts` | 17 | 0 | 0 | (no HID device; the interrupt OUT of 4,096 bytes, 64 packets to `u2f-emulated`, completed: `send 0 len 4096`) |

Since, the runner's `tsched` check fails unless every UHCI, OHCI and EHCI controller the image runs answers with its frames and the keyboard and mouse found on one each with a pipe record; read on `uhci` at the branch's next commit: 40 checks, 0 failed (the new row: controllers UHCI of UHCI, HID devices 0 3 of 0 3), and with the command renamed in `tclass.c` so that `tsched` goes unanswered, put back after: 37 checks, 1 failed (controllers none, HID devices none), where before the change of the runner such a run would have passed.

With the cores before the change (`dev`'s three core files in a copy of the branch, its `tsched` and runner unchanged), `uhci`: 39 checks, 2 failed, each HID endpoint reached in 32 of 32 frames; `ehci`: 36 checks, 3 failed, the interrupt head with S-mask 0 and each HID endpoint in microframe 0 of every frame.

Every interrupt row of the harness, the key and mouse reports, the hub's changes that find the devices behind it and the hot-plugged keyboard, and the interrupt OUT, passes with the endpoints polled at their intervals. `tsched` reads the core's layout in the emulator's memory, from the base the controller's own register holds; it does not show what QEMU's controllers visit.

## After merging `dev` at `7b095e2`

`dev`'s interim xHCI change (record 0013, question 5; record 0019, question 4) merged into the branch, `permitted-src.json` holding both sides' regions, the manifest and the three core files made again by `arrival.py make` (byte for byte as merged). `arrival.py check` with `src-usbnt.json`: 138 regions applied, 0 differences; the candidate and harness checks, `ranges.py check` and the self-tests: 0 differences, 0 failures. `scripts/test-usb.ps1`: the eighteen host tests 0 failures each with MSVC 6.0 and Open Watcom 2, 0 build warnings. The harness's `ehci-uhci` once, as above: 65 checks, 0 failed, 1 not read (the hub's removal on a UHCI companion); the `tsched` rows: the four controllers and both HID devices answered, the keyboard on the EHCI and the mouse on a companion each every 8 ms. Emulator reading, single.

## Not read

- Whether QEMU's UHCI, OHCI and EHCI emulations visit the tree as hardware would, and whether its EHCI honours the S-mask by microframe: their sources were not read (record 0021, section 8).
- A high-speed hub's status endpoint, a high-bandwidth interrupt endpoint and a split endpoint behind a transaction translator in QEMU: none is reachable there; read on the host models only.
- A physical controller.
