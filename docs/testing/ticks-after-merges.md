# Task states read on dev after their branches merged

What was run to tick roadmap tasks 3.24, 3.25, 3.26 and 3.31 (and to bring the roadmap's wording of reviews and of task 3.10 up to date): `dev` at `c14f4fa`, on the tree of a branch made from it with no change of code. Host tests are register-model readings on the build host. No harness, no guest and no machine was read here.

## The runs

| What | Result |
|---|---|
| `scripts/test-usb.ps1` (RDCU_REBUILD=1, every test built again), MSVC 6.0 and Open Watcom 2 | 59 host tests with each compiler, every one exit 0 and 0 failures; MSVC 6.0 0 build warnings; Open Watcom 2 0 build warnings except the connection manager's suites in `candidate/xhci98/test` (`test_tbt_ring` 3, `test_u4xd` 3, `test_tbt_select` 4, `test_tbt_icm` 6, `test_tbt_hw` 2, `test_u4v2` 4, `test_u4cm` 3: 25, the count `cm-suites.md` records) |
| `strip_compare.py` (`candidate/xhci98`) | 170 files, 1,135,620 code tokens and 276 script lines, 59 permitted regions (50 adaptations), 0 differences |
| `strip_compare.py --plan src-xhci98.json` | 0 files, 0 differences (the plan holds no file yet) |
| `strip_compare.py --plan rdcuqual.json` | 37 files, 95,375 code tokens and 531 script lines, 0 differences |
| `ranges.py check --map hcd-ranges.json` | 9 files, 258 ranges, 431 edits, 0 failures |
| `ranges.py check` (the source ranges of `src/`) | 3 files, 52 ranges, 114 edits, 0 failures |
| `check-rules.py` | 19 files under `src/`, nothing found |
| `check-text.ps1` | 538 files, ASCII with CRLF endings |

The sources were xHCI98's checkout beside this repository and the WINUSB 1.4 mirror under `external/`. The per-unit compiles, the contract compiles and the other arrival and range checks of `scripts/build.ps1` were not run for this record.

## What each task reads

| Task | Branch, merge | Suites read on `dev` | Result |
|---|---|---|---|
| 3.24 | `wt/p15`, merged as `a277948` | `test_irq_uhci`, `test_irq_ohci`, `test_irq_ehci`, `test_ehci_stop`, `test_xhci_gaps` (`docs/testing/retained-transfers.md`) | 0 failures with each compiler |
| 3.25 | `wt/core-ehcip`, merged as `9d85f66` | `test_ehci_stop` (`docs/testing/ehci-proposals.md`) | 0 failures with each compiler |
| 3.26 | `wt/core-ehcip`, merged as `9d85f66` | `test_ehci_chip` (`docs/testing/ehci-proposals.md`) | 0 failures with each compiler |
| 3.31 | `wt/shutgap`, merged as `126a56d` | `test_gone_uhci`, `test_gone_ohci`, `test_irq_uhci`, `test_irq_ohci` (`docs/testing/uhci-ohci-removed-kept.md`) | 0 failures with each compiler |

Each task line's own condition was read first: 3.24 to 3.26 were left unticked until the branch was merged and its tests read on `dev`, which this record is; 3.31 names no other condition. The altered copies of each branch's record were not built again here.

## Task 3.10

The roadmap's "Not yet" for the DOS image is replaced by a pointer to rdc-usb-dos's `docs/testing/dos-host-xhci-core-halt.md`, which reads the image with the core's wait and without the host's own halt on the xHCI configurations of QEMU, including `-cpu 486` with the PIT clock (40 of 40 checks), on MS-DOS 6.22 and FreeDOS 1.4. Those are emulator readings; a physical machine stays "not yet" and the task stays unticked.

## Reviews

The wording of questions 164, 167, 169, 171, 175, 202, 203, 222 to 224, 252, 255, 260 to 263, 274 and 280 to 291, of the "Decided" entries and tasks that cite them, and of the design records that repeat them (0035, 0041, 0042, 0047, 0048 and the design index), now says an independent review agreed, where the commit message of the merge of their branch (`dc0e5ae`, `02b5c98`, `b999a79`, `66f34e9`, `a28c180`, `bfe3e30`, `8ce8962`, `c14f4fa`) says so. Questions 230 to 239 and task 3.30 were not touched.

## Tasks 4.9 and 5.7

A later sweep, read in the tree cut from `dev` with no run of its own. `wt/xadapt5` was merged as `a9f83486` and `wt/p10c1` as `da567bb9`, both in core batch 19 (`85fbb291`); the readings are the records their branches wrote.

| Task | Branch, merge | What it reads | Result |
|---|---|---|---|
| 4.9 | `wt/xadapt5`, merged as `a9f83486`; `cdaf3d8` | the 36 xHCI98 host suites (`docs/testing/xhci98-host-suites.md`) and the adapter's tests step by step (`docs/testing/xhci-adapt-steps.md`); `scripts/build-usb.ps1`'s third link and `tests/compile/xhci_image.c` | host-only; the suites 0 failures with MSVC 6.0 and Open Watcom 2, and with WDK 7.1's amd64 compiler by direct commands; step 5's link leaves no name of `scripts/rules/xhci-host-names.txt` unresolved, and the image's `RdcuCoreList` lists `RdcuCoreXhci` |
| 5.7 | `wt/p10c1`, merged as `da567bb9`; `6c62f27` | `docs/testing/tier-b-dos.md`: `test_cm_status` 149 checks, `test_cm_oscs` and `test_cm_oscs_rel` 38 each, `test_tbt_adapt` 1,772 with a host GCC, 25 altered copies caught | host-only; no guest. rdc-usb-windows's copies leave in its pair change (`win-pair64`, `944d8606`) and rdc-usb-dos calls the view (`p10d0b`), those branches named and not read here |

The tasks left unticked are noted in the roadmap with what each awaits: 2.11 each host's door, 4.2, 4.5 and 4.6 the final round's guest readings, 3.5 the embedders and a BIOS's hand-back through SMM, 4.10 the first host of the contract, 5.4 rdc-usb-dos's Phase 10, 5.8 an emulator reading and the batch build. No test was run for those notes.
