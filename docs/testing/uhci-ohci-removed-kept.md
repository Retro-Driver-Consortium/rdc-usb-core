# A UHCI or OHCI controller whose halt cannot be read, kept; `UsbShutdown` counting a removed controller

What was run for design record 0044 (roadmap task 3.31) on branch `wt/shutgap`: first from `dev` at `e7e276e` (the change alone, the first two sections below), then composed on `dev` at `6d26cb2` with record 0041's code (wt/ctlcode, its question 202 among it) and the later merges ("Composed on dev", below). Host tests are model readings on the build host. No harness configuration and no guest were run: the change is to a stop, a release and a shutdown that a running harness reaches only at its end, and the removal of a controller in QEMU is left to the hosts' readings.

## The checks

| What | Result |
|---|---|
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the 31 host tests with each, 62 runs, every one exit 0 with 0 build warnings; `test_gone_uhci`, `test_gone_ohci`, `test_irq_uhci`, `test_irq_ohci`, `test_sched_uhci`, `test_sched_ohci`, `test_ehci_stop` and `test_xhci_stop` 0 failures with each |
| `scripts/build-usb.ps1`: MSVC 6.0 with the Windows 2000 DDK, WDK 7.1's amd64 compiler, Open Watcom 2, and the column for the NT 4.0 DDK | every unit of `src/` "ok" with each, `hcuhci.c`, `hcohci.c` and `usbdisc.c` among them; the link per toolchain: 30 unresolved names, 0 outside the seam and the contract. The NT 4.0 DDK was not at hand: its variable named a Windows 2000 DDK, so `tests/compile/seam_ntkit.c` and `types_ntkit.c` did not find `ntddk.h` where that column looks for it (an absence of the kit, not of this change; neither file is touched) |
| `ranges.py check`, with `ranges.json` | 3 sources, 52 ranges, 70 edits, 0 failures; six destinations 0 differences |
| `arrival.py check --plan src-usbnt.json` | 7 files, 52,059 code tokens, 203 permitted regions, 0 differences; the manifest's rows of `hcuhci.c` and `hcohci.c` brought to the files by `arrival.py make`. One failure not of this change: the row of `src/ehci/hcehci.c` does not match the file on `dev` at `e7e276e`, whose head comment (record 0040, section 5, task 3.28) is in no region of `permitted-src.json`, so `make` writes the file without it; left to a change of its own |
| `arrival.py check`, the candidate's and the harness's plans | 0 differences each |
| `ranges.py` and `arrival.py`, `--self-test` | 0 failures each |
| `arrival.py citations` | as before: one document name in `usbos.h`'s arrival note; WINUSB 1.4's own patterns 6 comments, 10 citations |
| The rule check | 19 files under `src/`, no fault |
| The text check | every tracked and new file ASCII with CRLF endings |

## The host tests against the code before

`test_gone_uhci.c` and `test_gone_ohci.c` were built with MSVC 6.0 against copies of the tree with the change taken back in part or whole; the copies were removed after.

| Copy | `test_gone_uhci` | `test_gone_ohci` |
|---|---|---|
| `hcuhci.c`, `hcohci.c` and `usbdisc.c` as on `dev` | 17 failures: every case but the control (removed stop 4, kept then halted 1, all ones at the stop 3, all ones at the release 1, each shutdown of a removed controller 4) | 17 failures, the same cases |
| `usbdisc.c` as on `dev`, the cores changed | 2 failures: each shutdown of a removed controller, its endpoint 0's descriptors given back at the detach | 2 failures, the same |
| The cores as on `dev`, `usbdisc.c` changed | 11 failures: every case of the cores, and the release after each shutdown of a removed controller | 11 failures, the same |
| `UsbShutdown` marking every controller kept, removed or not | 3 failures: the control (kept, its queue head not given back, its release refused) | 3 failures, the same |

`test_irq_uhci.c` and `test_irq_ohci.c`, brought to the change, fail against the cores as on `dev` at their all-ones case (4 failures each, two per interrupt mode: `DmaKept` clear after the stop, and the release answering `USB_ERR_IO`).

## Not read

- A controller that answers and never halts at `UsbShutdown`: its stop does not wait for the halt (record 0044, question 200 (b), not taken); the release still refuses it with `USB_ERR_IO`, as before.
- Any host's own shutdown on hardware or in a guest, and the hosts' answer to the new statuses: they treat any status but `USB_OK` as memory kept (record 0044, section 5), read in their source only.

## Composed on dev

`dev` merged into the branch at `6d26cb2`. `UsbShutdown` keeps record 0041's NULL checks in its two loops with record 0044's marking pass before them; the regions of `permitted-src.json` and the edits of `ranges.json` of both records stand together; the manifest's rows of `hcuhci.c` and `hcohci.c` take the files' SHA-256 as `arrival.py check` reads them (not made by `make`; a `make` run on a scratch copy of the tree, only to compare, wrote every file and the manifest byte for byte as they stand). `test_gone_uhci.c` and `test_gone_ohci.c` expect `DmaKept` set by the poll with `Removed` (record 0041, question 202).

| What | Result |
|---|---|
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | 51 host tests with each, 102 runs, every one exit 0; `test_gone_uhci`, `test_gone_ohci`, `test_ctlseam`, `test_stopdrain`, `test_irq_uhci` and `test_irq_ohci` 0 failures with each; 0 build warnings with MSVC 6.0, and with Open Watcom 2 but in seven connection-manager suites (`test_tbt_ring`, `test_u4xd`, `test_tbt_select`, `test_tbt_icm`, `test_tbt_hw`, `test_u4v2`, `test_u4cm`, 2 to 6 each), which build `candidate/xhci98` files this change does not touch |
| `ranges.py check`, with `ranges.json` | 3 sources, 52 ranges, 106 edits, 0 failures |
| `arrival.py check`, each of its three plans | 0 differences each; the src plan 7 files, 52,077 code tokens, 203 permitted regions, every manifest row matching its file |
| `ranges.py` and `arrival.py`, `--self-test` | 0 failures each |
| The rule check | 19 files under `src/`, no fault |
| The text check | 526 files, ASCII with CRLF endings |

The `hcehci.c` row the first reading found stale is right on `dev` at `6d26cb2`.
