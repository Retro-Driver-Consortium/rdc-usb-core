# The build and its checks

What was run for roadmap tasks 0.2 to 0.6, 0.9, 6.1, 6.2 and 6.4 (`docs/build-and-test.md`): `scripts/build.ps1`, the one command, on branch `wt/core-phase0` at `e9cbe90a2131d1ddbd1cbbf0e6ddea0621f2baf7`, from a fresh clone of that commit (checked out with CRLF endings by `.gitattributes`), with the kits named as `docs/build-and-test.md` says: MSVC 6.0 (`cl` 12.00.8804), the Windows 2000 DDK (5.00.2195), the NT 4.0 DDK (4.00.1381), WDK 7.1 (7600.16385) and Open Watcom 2 at its pinned snapshot; Python 3.14.4; Windows PowerShell 5.1; xHCI98 at `044021d0178de83f8c6b0818bc3aa1ecc10cc2f5` and WINUSB 1.4 (its NT line, as it stood at 1.3) at `bf571d257a2d3527edfa154f171f9290072ec799`. Read on the build host, once from the fresh clone (a single reading of the whole build; the steps had each been run on the branch's worktree before). Nothing here runs on an emulator or a physical machine.

## The build, step by step

`BUILD PASSED`, exit 0, in about two minutes.

| Step | Result |
|---|---|
| Self-test: `scripts/check-rules.py --self-test` | 0 failures (21 cases: each fault planted in a scratch tree and found, the clean cases passed) |
| Self-test: `scripts/check-embed.ps1 -SelfTest` | 9 cases, 0 failures |
| Self-tests: `strip_compare.py` (51 checks), `apply_renames.py` (33), `find_citations.py` (42), `ranges.py`, `arrival.py` | 0 failures each |
| Self-test: `tests/test-checks.ps1` | 8 cases, 0 failed (below) |
| Text check | 319 files, ASCII with CRLF endings; 16 detector cases |
| Rule check | 15 files under `src/`, 0 faults; one pending exception printed: `src/include/usbos.h` line 21, `#include <stdarg.h>` (roadmap question 46) |
| The folders' step | every file under `src/` built by a step |
| `scripts/test-usb.ps1` | 19 host tests, each with MSVC 6.0 and Open Watcom 2: 38 runs, each exit 0 with 0 build warnings |
| `scripts/build-usb.ps1` | 12 units of `src/` and the seam's 2 checks, each ok with no warning on the NT 4.0 DDK, the Windows 2000 DDK, WDK 7.1 and Open Watcom 2 (`seam_ntkit.c` not for Open Watcom 2, which has no NT kit); the link of every object under `src/`: 25 names unresolved with each kit, 0 outside the seam |
| `tests/compile/build-contract.ps1` | the 11 compiles ok |
| `scripts/check-idlen.ps1` | below |
| `strip_compare.py`, `candidate/xhci98` | 121 files, 619,324 code tokens and 260 script lines, 7 permitted regions, 0 differences |
| `apply_renames.py --check-map` | exit 0 |
| `ranges.py check --map scripts/arrival/hcd-ranges.json` | 7 files, 139 ranges, 108 edits, 0 failures |
| `ranges.py check` (`ranges.json`) | 3 files, 52 ranges, 67 edits, 0 failures |
| `arrival.py check`, the candidate's plan | 22 files, 63,095 code tokens and 443 script lines, 0 differences; 2 regions applied |
| `arrival.py check --plan src-usbnt.json` | 7 files, 47,964 code tokens, 145 permitted regions, 0 differences |
| `arrival.py check --plan harness-usbnt.json` | 6 files, 3,401 code tokens and 30 script lines, 24 permitted regions, 0 differences |

## The stop

`tests/test-checks.ps1`, run by the build above, made a scratch copy of the tree for each case, planted the fault, ran that copy's `scripts/build.ps1 -SkipSelfTests`, and read its exit and the steps it began:

| Planted | Stopped at | Exit | The next step begun |
|---|---|---|---|
| Nothing: the text check and the rule check run alone on the copy | (both passed) | 0, 0 | |
| A byte of 0x80 in a comment of `src/common/usbutil.c` | the text check | non-zero | no (the rule check) |
| `#include <ntddk.h>` at the head of `src/common/usbhub.c` | the rule check | non-zero | no (the folders' step) |
| A function calling `KeStallExecutionProcessor` added to `src/common/usbutil.c` | the rule check | non-zero | no |
| `#include "../ohci/hcohci.c"` added to `src/ehci/hcehci.c` | the rule check | non-zero | no |
| `src/usb4/tbt.c`, one line, in a folder with no build step | the folders' step | non-zero | no (the host tests) |
| `tests/host/test_class.c` with its `main` renamed and a `main` added that runs it and returns 1 | the host tests | non-zero | no (the compiles) |

The failing host test was also read in a kept scratch tree of the same cases, on the branch before `dev` was merged into it: `test_class` ran its cases (`PASS: test_class, 0 failures`) and exited 1 with each compiler, and the build printed `ERROR: host tests (scripts\test-usb.ps1) failed (exit 1). The build stops here.`

## The identifier lengths

`scripts/check-idlen.ps1`: two external functions whose names differ only in the last character, at each length of the ladder 31, 32, 63, 64, 127, 128, 200, 247, 248, 251 to 256, 511, 512, 1,024, compiled and linked as the core is.

| Toolchain | Names kept apart up to | First length lost |
|---|---|---|
| MSVC 6.0, x86, `-Gz` | 1,024, the top of the ladder | none |
| WDK 7.1, amd64 | 1,024, the top of the ladder | none |
| Open Watcom 2, `wcc386` | 254 | 255: the compiler warns W133, "Symbol name truncated", and goes on |

The longest identifier in the code under `src/`, comments and strings taken out: 37 characters (`RDCU_SET_XHCI_COMMAND_TIMEOUT_DEFAULT`, `src/include/rdcuhost.h`). Every toolchain keeps it whole. Open Watcom 2's limit is the one a future identifier could meet; the step fails the build if one does.

## The embedding check against a record of rdc-usb-windows

`scripts/check-embed.ps1 -Record src/nt/core.commit -Folders src/include,src/common,src/uhci,src/ohci,src/ehci,src/xhci-interim`, with rdc-usb-windows's record and a checkout of rdc-usb-core at a later `dev`: exit 1, "rdc-usb-core is at ..., whose files under src/include, src/common, src/uhci, src/ohci, src/ehci, src/xhci-interim differ from those of the recorded commit 89881157a776eccbed19fb650da6a9d0164028a3", as that record and those folders give. Read on the branch's worktree, single.

## Found on the way

The rule check's first list took every C runtime name for a fault wherever it stood. After `dev` was merged into the branch it found 14 uses of `free` in `src/common/usbhub.c`, all of a local pointer of that name; a function entry is now a fault only where it is called, a type wherever it stands, and two self-test cases hold that (a variable named `free` passes, a call of `free` is found).

## Every folder under `src/` on the four toolchains (task 6.2)

`scripts/build-usb.ps1`, alone, with its default kits, on `dev` at `2794b8d0a9bc2d5a0abfa49f06263ffeed0844eb` (a clone of a bundle of that commit), on a build host with the kits `docs/build-and-test.md` names: MSVC 6.0 (`cl` 12.00.8804, `link` 6.00.8447) with the NT 4.0 DDK and with the Windows 2000 DDK, WDK 7.1 for amd64 (`cl` 15.00.30729.207, `link` 9.00.30729.207), and Open Watcom 2 (`binnt64/wcc386.exe` with the SHA-256 `docs/build-and-test.md` gives for the pinned snapshot, `593d8963...c9d9`). Exit 0. A single reading, host-only; nothing here runs on an emulator or a physical machine. The whole build (`scripts/build.ps1`, which runs this script as its step 6) was not run here.

Every C file under `src/` is a unit of the script: 84 files (`src/common` 10, `src/uhci`, `src/ohci`, `src/ehci` and `src/xhci-interim` one each, `src/xhci` 53, `src/usb4` 17), with the 8 compile checks of `tests/compile`.

| Kit | Units | Result |
|---|---|---|
| NT 4.0 DDK | 92 | each ok, no warning |
| Windows 2000 DDK | 92 | each ok, no warning |
| WDK 7.1 | 92 | each ok, no warning |
| Open Watcom 2 | 90 (`seam_ntkit.c` and `types_ntkit.c` are not for it, which has no NT kit) | each ok; warnings in 8 files of `src/xhci` (`xhci_cmd.c`, `xhci_core.c`, `xhci_ctl.c`, `xhci_ctltimers.c`, `xhci_quirkctl.c`, `xhci_reset.c` five each, `xhci_devev.c` four, `xhci_xferio.c` one) and in `tests/compile/xhci_alone.c` (five), all W202 on the static list operations of `src/xhci/xhci_list.h` (lines 39 to 82) that a unit does not use, as `docs/testing/xhci-move-steps.md` reads for `xhci_alone.c` |

The link of every object under `src/` into one image per kit (no entry, no library, nothing stubbed): 135 names unresolved with each kit, the same 135 with each, of them 26 of the interim seam (`src/include/usbos.h`), 32 of the contract (`RdcuSvc` names of `src/include/rdcuhost.h`) and 77 the xHCI core's host names (`scripts/rules/xhci-host-names.txt`, question 294), 0 outside them, and no listed host name left unasked; no other link error. The link of the contract form's check alone (`tests/compile/hsvc_contract.c`): 33 unresolved with each kit, all the contract's, 0 outside it.

Each core linked with `src/common` alone, the same objects and the same linker arguments as the script's link, one image per folder and kit (a reading made for this task with a script outside the repository; `scripts/build-usb.ps1` has no such link). With each of the four kits the same names:

| Image | Unresolved | The interim seam | The contract | The xHCI core's host names | Other |
|---|---|---|---|---|---|
| `src/common` and `src/uhci` | 35 | 24 | 8 | 0 | 3 |
| `src/common` and `src/ohci` | 31 | 20 | 8 | 0 | 3 |
| `src/common` and `src/ehci` | 32 | 21 | 8 | 0 | 3 |
| `src/common` and `src/xhci-interim` | 33 | 22 | 8 | 0 | 3 |
| `src/common` and `src/xhci` | 120 | 19 | 20 | 77 | 4 |
| `src/common` and `src/usb4` | 47 | 19 | 24 | 0 | 4 |

The other names are the controllers' `HCD_OPS` tables, `UhciOps`, `OhciOps`, `EhciOps` and `XhciOps`, less the one the image's core defines: `src/common/usbdisc.c` names all four (lines 128 and 140) to choose a controller's operations by its programming interface (`ProgIf` 00h, 10h, 20h, 30h), and each is defined by its own core (`src/uhci/hcuhci.c`, `src/ohci/hcohci.c`, `src/ehci/hcehci.c`, `src/xhci-interim/hcxhci.c`). `src/xhci` and `src/usb4` define none of them, so both leave all four. No core leaves a name of another core but these tables.
