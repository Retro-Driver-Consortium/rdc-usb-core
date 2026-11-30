# The budget and interim xHCI branches merged: the checks and the whole harness

What was run on `dev` after it merged `wt/budget` (design record 0010: the EHCI waits that sleep after their first millisecond, the corrected OHCI hand-over order, `tests/host/test_ohci_handover.c`, the harness's `--timing`) and `wt/xhci-interim` (design record 0011: the interim xHCI core in `src/xhci-interim`, three harness configurations), and changed the harness so that a hub on a UHCI companion loses its devices before it is removed (record 0010, question 7 (a)). **The harness readings are emulator readings**, in QEMU; the whole harness was read once (single).

## Answer

Every check passed; nothing in `src/` changed after the merges.

| What | Result |
|---|---|
| `arrival.py check`, the candidate's plan | 23 files, 2 regions applied, 0 differences beyond them |
| `arrival.py check --plan src-usbnt.json` | 7 files, 38,050 code tokens, 15 permitted regions, 0 differences |
| `arrival.py check --plan harness-usbnt.json` | 6 files, 3,401 code tokens and 30 script lines, 24 permitted regions, 0 differences |
| `arrival.py make` with each of the three plans | the files and manifests (`candidate/usbnt/ARRIVAL.tsv`, `src/ARRIVAL-usbnt.tsv`, `tests/harness/ARRIVAL-usbnt.tsv`) written again byte for byte as merged |
| `strip_compare.py` (`candidate/xhci98`) | 121 files, 619,324 code tokens and 260 script lines, 7 permitted regions, 0 differences; 12 files made from ranges left to `ranges.py` |
| `ranges.py check`, with `ranges.json` and with `arrival/hcd-ranges.json` | 0 failures each |
| `apply_renames.py --check-map` | passes |
| Self-tests: `strip_compare.py` (51 checks), `apply_renames.py` (33), `find_citations.py`, `ranges.py`, `arrival.py` | 0 failures each |
| `scripts/build-usb.ps1`, kits nt4, w2k, wdk71, ow | every unit ok, `src/xhci-interim/hcxhci.c` among them, no warning; the link of every object under `src/` 24 names unresolved with each kit, all the seam's |
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | `test_class` and `test_ohci_handover` 0 failures, 0 build warnings, each with both |
| The same two tests and `tsyncrundown.py` with GCC in WSL (`tests/host/README.md`) | 0 failures; `tsyncrundown.py` passes |
| `tests/compile/build-contract.ps1` | the eleven compiles ok |
| The whole harness (`tests/harness/run_harness.py`), once | 14 configurations, 565 checks, 553 pass, 0 fail, 12 not read |

## The merges

`wt/budget` merged with no conflict. `wt/xhci-interim` (which had merged `dev` before) conflicted in two files, each resolved by keeping both sides: `docs/design/README.md` lists records 0010 and 0011; `tests/harness/run_harness.py` takes record 0010's timing phases and record 0011's configuration checks, the latter run after the `steady` phase and timed as a phase of their own, `extra`, so that the phases record 0010 measured keep their content. `src/ARRIVAL-usbnt.tsv` and `scripts/arrival-usbnt/src-usbnt.json` merged without a conflict (record 0010's regions and record 0011's row); the three manifests were then written again by `arrival.py make` and came out byte for byte as merged.

## The harness

Built with GCC 15.2.0 and GNU Binutils 2.46 in WSL, the five images with no warning from any unit or link; run in QEMU 11.1.0 (https://gitlab.com/qemu-project/qemu, commit e470268ff4), TCG, the harness's defaults; each QEMU killed by its process id at the end of its configuration.

| Configuration | Checks | Pass | Not read |
|---|---|---|---|
| `uhci` | 36 | 36 | 0 |
| `uhci-only-image` | 36 | 36 | 0 |
| `ohci` | 37 | 37 | 0 |
| `ohci-only-image` | 37 | 37 | 0 |
| `ehci-uhci` | 58 | 57 | 1 |
| `ehci-uhci-uhci-only-image` | 39 | 36 | 3 |
| `ehci-ohci` | 52 | 52 | 0 |
| `ehci` | 33 | 31 | 2 |
| `ehci-only-image` | 33 | 31 | 2 |
| `ohci-parts` | 17 | 17 | 0 |
| `ohci-out-unlimited` | 5 | 4 | 1 |
| `xhci` | 70 | 69 | 1 |
| `xhci-nec` | 54 | 53 | 1 |
| `xhci-ehci-uhci` | 58 | 57 | 1 |
| All | 565 | 553 | 12 |

**What differs from `xhci-interim-first-reading.md`'s 563 checks, 553 pass, 10 not read:** two rows more, both not read, one each in `ehci-uhci` and `ehci-uhci-uhci-only-image`: "unplug: hub with devices behind it on a UHCI companion", recorded not read because QEMU 11.1.0 aborts at that removal (record 0010, section C). The two configurations already removed the one device behind such a hub (the full-speed stick) before the hub, so their pass count is unchanged; the runner now removes every device behind a hub on a UHCI companion first, whatever their number, and says so in a row. The other ten rows not read are those of before: QEMU's refusals of a full-speed device and a hub on an EHCI alone (four), the two `ehci-uhci-uhci-only-image` devices QEMU does not show a companion, the OHCI 64 KB write QEMU 11.1.0 stops (record 0009), and the BIOS handoff on the three xHCI machines.

The timing phases were not printed (`--timing` not given); the run with `--timing` is record 0010's.

## Not read

- The harness with `--timing` after the merge, and a second reading of the whole harness.
- `candidate/xhci98`'s host suites (`test/run-host-tests.cmd`): the merged branches did not change that folder.
- Anything on a physical controller.
