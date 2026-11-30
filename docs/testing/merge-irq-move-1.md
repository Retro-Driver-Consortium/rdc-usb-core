# The interrupt and first move branches merged: the checks and the whole harness

What was run on `dev` after it merged `wt/irq` (design record 0012: the interrupt a core claims, a controller that reads all ones marked removed and that mark authoritative, the register-model host tests `test_irq_uhci`, `test_irq_ohci`, `test_irq_ehci` and `test_irq_xhci`) and `wt/move-1` (the xHCI98 engine's own state `XHCI_CORE` in `candidate/xhci98/xhci_core.h` and `xhci_core.c`, and the reset transition in `xhci_reset.c` and `xhci_reset.h`, moved by `scripts/arrival/hcd-ranges.json`). The build read is the merge of `wt/move-1`, `d68b7a4`. **The harness readings are emulator readings**, in QEMU; the whole harness was read once (single).

## Answer

Every check passed; nothing was changed after the merges.

| What | Result |
|---|---|
| `arrival.py check`, the candidate's plan | 22 files, 63,095 code tokens and 443 script lines, 2 regions applied, 0 differences beyond them |
| `arrival.py check --plan src-usbnt.json` | 7 files, 38,608 code tokens, 48 permitted regions, 0 differences |
| `arrival.py check --plan harness-usbnt.json` | 6 files, 3,401 code tokens and 30 script lines, 24 permitted regions, 0 differences |
| `arrival.py make` with each of the three plans | the files and manifests (`candidate/usbnt/ARRIVAL.tsv`, `src/ARRIVAL-usbnt.tsv`, `tests/harness/ARRIVAL-usbnt.tsv`) written again byte for byte as merged |
| `strip_compare.py` (`candidate/xhci98`) | 121 files, 619,324 code tokens and 260 script lines, 7 permitted regions, 0 differences; 16 files made from ranges left to `ranges.py` |
| `ranges.py check`, with `ranges.json` and with `arrival/hcd-ranges.json` | 0 failures each |
| `apply_renames.py --check-map` | passes |
| Self-tests: `strip_compare.py` (51 checks), `apply_renames.py` (33), `find_citations.py` (42), `ranges.py`, `arrival.py` | 0 failures each |
| `scripts/build-usb.ps1`, kits nt4, w2k, wdk71, ow | every unit ok, no warning; the link of every object under `src/` 24 names unresolved with each kit, all the seam's |
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | `test_class`, `test_ohci_handover`, `test_irq_uhci`, `test_irq_ohci`, `test_irq_ehci` and `test_irq_xhci` 0 failures, 0 build warnings, each with both |
| `tests/compile/build-contract.ps1` | the eleven compiles ok |
| `candidate/xhci98/test/run-host-tests.cmd` (MSVC 6.0, and WDK 7.1's amd64 compiler for the two amd64 suites) | 40 suites, 382,177 checks, 0 failures; "Host tests PASSED." |
| The whole harness (`tests/harness/run_harness.py`), once | 14 configurations, 565 checks, 553 pass, 0 fail, 12 not read |

## The merges

`wt/irq` was made on `dev`'s head and merged with no conflict. `wt/move-1` (made on `dev` before records 0010 and 0011 were merged) merged with no conflict: `scripts/README.md` and `docs/legal-provenance.md` took both sides' lines by themselves. The two branches touch different trees, `src/` and `tests/host` the first, `candidate/xhci98` and `scripts/arrival/hcd-ranges.json` the second.

## The harness

Built with GCC and GNU Binutils in WSL, the five images with no warning from any unit or link; run in QEMU 11.1.0 (https://gitlab.com/qemu-project/qemu, commit e470268ff4), TCG, the harness's defaults; each QEMU killed by its process id at the end of its configuration.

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

The same rows and counts as `merge-budget-xhci-interim.md` and as record 0012's reading on its branch (`irq-claim-and-dead-controller.md`); the twelve rows not read are those named there.

## Not read

- The host tests with GCC in WSL, and `tsyncrundown.py`.
- The harness with `--timing` after the merge, and a second reading of the whole harness.
- Anything on a physical controller.
