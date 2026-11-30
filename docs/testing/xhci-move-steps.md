# The xHCI candidate's move into `src/xhci`, step by step

Design record 0048, section 9: the checks of this repository at each step of the move (section 4), read on the build host. The images' sections compared byte for byte with the build before each step, and the installer's, the Tree's and the EHCI driver's builds, are rdc-usb-windows's checks and are recorded there (its `docs/testing/xhci-move-staging.md`). No step here changes a line of code the drivers build, and no guest reading is taken for steps 0 to 4 (section 9's table).

## Step 0: the tools (branch `wt/xstep01`, from `dev` at `8ce8962`)

What changed: the second plan `scripts/arrival/src-xhci98.json` and its manifest `src/ARRIVAL-xhci98.tsv` (the header row, no file), `strip_compare.py`'s written-new list, plan folders and sibling plans (question 290) with their self-test cases, the build's check with the second plan, the suites' path rule (xHCI98's `"../src/"` to nothing) and the 101 include lines it reaches in `candidate/xhci98/test` and the one of `test_list.c` in the range map, the runner's and `scripts/test-usb.ps1`'s include paths, and the rule check's include of a header of `src/common` (question 287) with three self-test cases. No file moved; no line of a file the drivers build changed.

| Check | Read |
|---|---|
| `strip_compare.py --self-test` | 91 checks, 0 failures; the written-new list's cases (listed and present passes; listed and absent, listed with no record, present and unlisted, and the plan's folder read with no row in it each fail) and the sibling plan's manifest among them |
| `strip_compare.py`, the candidate's plan | 175 files, 1,154,295 code tokens and 277 script lines compared, 59 permitted regions applied (50 of them adaptations), 0 differences; 32 files made from source ranges left to `ranges.py` |
| `strip_compare.py --plan scripts/arrival/src-xhci98.json` | 0 files, 0 differences: the plan holds no file before step 3, and `src/xhci` holds only its `README.md` |
| `strip_compare.py --plan scripts/arrival/rdcuqual.json` | 37 files, 0 differences |
| `apply_renames.py --self-test`, `--check-map` | 39 checks, 0 failures; the map checked against xHCI98 |
| `find_citations.py --self-test` | 42 checks, 0 failures |
| `ranges.py --self-test`; `check --map scripts/arrival/hcd-ranges.json`; `check` (WINUSB 1.4's ranges) | 0 failures each; before the range map's `test_list.c` followed the path rule, the second read one difference, its `"../xhci_list.h"`, which is what the check exists to find |
| `check-rules.py --self-test`; `check-rules.py` | 0 failures; 19 files under `src/`, no fault. Each new self-test case was seen to fail with the widened rule taken out (the controller's include of `rdcukept.h` reported) and with it applied to every folder (the controller's include of a C file of `src/common` passed) |
| `scripts/check-text.ps1` | 537 files, ASCII with CRLF endings |
| `scripts/test-usb.ps1 -Rebuild`, MSVC 6.0 and Open Watcom 2 | 112 test programs (56 per compiler), every one exit 0; MSVC 6.0 with no build warning; Open Watcom 2 with the same warnings as `dev` at `8ce8962` read the same way, in seven of the connection manager's suites (`test_tbt_ring` 3, `test_u4xd` 3, `test_tbt_select` 4, `test_tbt_icm` 6, `test_tbt_hw` 2, `test_u4v2` 4, `test_u4cm` 3: unused symbols of the fakes and suites) |
| `candidate/xhci98/test/run-host-tests.cmd`, MSVC 6.0 and WDK 7.1's amd64 compiler, `RDCU_HOST_AMD64_REQUIRED=1` | 58 suites, the two amd64 legs among them, each with 0 failures; 382,893 checks; "Host tests PASSED." |

Not run at this step: `tests/test-checks.ps1` (which runs the whole build on scratch trees) and the QEMU harness, which builds no file of the candidate.

## Step 1: the Windows-meaning files leave (branch `wt/xstep01`, after step 0)

What changed: `xhci_msi.c`, `xhci_msi.h`, `xhci_hlpr.c`, `xhci_hlpr.h` and `test/test_msi.c` deleted, their five rows out of `ARRIVAL.tsv` and their entries out of `candidate-xhci98.json`; the runner's line for `test_msi` taken out by an entry of `permitted-adapt.json` whose `arrived` is empty, which `arrival_map.py` now reads as the line's deletion in a script (question 291), `strip_compare.py` and `apply_renames.py` dropping the line, with five self-test cases. rdc-usb-windows takes the five files in the same pair (its design record 0018).

| Check | Read |
|---|---|
| `strip_compare.py --self-test` | 96 checks, 0 failures; the deletion's cases (the line gone passes; the line kept, or another line gone, fails; an empty source, and an empty `arrived` in a C entry, refused) among them |
| `strip_compare.py`, the candidate's plan | 170 files, 1,135,620 code tokens and 276 script lines compared, 59 permitted regions applied (50 of them adaptations), 0 differences; 32 files made from source ranges left to `ranges.py` |
| `strip_compare.py --plan scripts/arrival/src-xhci98.json` | 0 files, 0 differences |
| `apply_renames.py --self-test`, `--check-map`; `apply_renames.py --plan` making the runner again in a scratch folder | 39 checks, 0 failures; the map checked; the runner made with the line for `test_msi` gone and every other code line as here |
| `find_citations.py --self-test`; `ranges.py --self-test`, `check --map scripts/arrival/hcd-ranges.json`; `arrival-usbnt/arrival.py --self-test` | 42 checks, 0 failures; 0 failures each |
| `check-rules.py --self-test`; `check-rules.py` | 0 failures; 19 files under `src/`, no fault |
| `scripts/check-text.ps1` | 533 files, ASCII with CRLF endings |
| `scripts/test-usb.ps1 -Rebuild`, MSVC 6.0 and Open Watcom 2 | 112 test programs, every one exit 0; the warnings as at step 0 |
| `candidate/xhci98/test/run-host-tests.cmd`, MSVC 6.0 and WDK 7.1's amd64 compiler, `RDCU_HOST_AMD64_REQUIRED=1` | 57 suites, each with 0 failures (one fewer, `test_msi`); 382,453 checks (440 fewer, `test_msi`'s, which rdc-usb-windows now runs); "Host tests PASSED." |

## Step 2: the lock word (branch `wt/rec48`, from `dev` at `d62efb2`)

What changed: `KIRQL` and `PKIRQL` are `XHCI_LOCK_WORD` and `XHCI_LOCK_WORD *` in the twelve files that name the controller lock's saved word: 60 uses and `xhci_hw.h`'s two declarations, where the record counted 49 uses in 11 files before records 0039 and 0047 (`xhci_ctl.c`, `xhci_retryctl.c`'s and the transfer layer's further uses came with them). `xhci_compat.h` defines `XHCI_LOCK_WORD` and no longer `KIRQL` and `PKIRQL`. `test/test_cmd.c`'s local and the stand-ins of ten tests of `tests/host` (`test_xhci_claim`, `ctl`, `dmakeep`, `done`, `fill`, `gone`, `iso`, `stagecopy`, `stageopen`, `xfermark`) follow. 25 one-line regions of `permitted-adapt.json` and record 0031's region of `xhci_compat.h`; in `hcd-ranges.json` 27 replacements, the text of three edits and of two written-new files.

**What was read before the step settled.** With `typedef UCHAR XHCI_LOCK_WORD;`, as the record first had it, rdc-usb-windows's x86 qemu image of `rdcuxhci.sys` differed under its masked comparison (425,694 bytes of `.text`, 4,089 of `.reloc`, the size the same) and its other nine images did not; with `#define XHCI_LOCK_WORD UCHAR` the ten are the same (question 292).

| Check | Read |
|---|---|
| `scripts/build.ps1` (the self-tests, `tests/test-checks.ps1` among them, the text, rule and folder checks, `scripts/test-usb.ps1`, `scripts/build-usb.ps1`, the contract's compile checks, the identifier lengths, RDCUQUAL, the VxD helpers, every arrival and range check) | BUILD PASSED; `tests/test-checks.ps1` 10 cases, 0 failed; the rule check 52 files under `src/`, no fault; the link of `src/` 30 unresolved names on each kit, all the seam's, as before |
| `strip_compare.py`, the candidate's plan | 132 files, 891,901 code tokens and 273 script lines compared, 84 permitted regions applied (75 of them adaptations), 0 differences; 35 files made from source ranges left to `ranges.py` |
| `strip_compare.py --plan scripts/arrival/src-xhci98.json` | 32 files, 215,630 code tokens compared, 0 differences |
| `ranges.py check` over `hcd-ranges.json` and `cm-ranges.json` | 0 failures each |
| A search for `KIRQL` and `PKIRQL` in code of `candidate/xhci98`, `src/xhci` and `tests/host` | none; two comments name `KIRQL` (`xhci_compat.h`, `xhci_usbport.h`) |
| Every `xhci_*.c` (53 files) compiled alone, MSVC 6.0 `/W3 /WX /Za`, as a host unit and with the test and debug builds' defines | 106 compiles, 0 failures |
| `scripts/test-usb.ps1 -Rebuild`, MSVC 6.0 and Open Watcom 2 | 156 test programs (78 per compiler), every one exit 0 |
| `candidate/xhci98/test/run-host-tests.cmd`, MSVC 6.0 and WDK 7.1's amd64 compiler, `RDCU_HOST_AMD64_REQUIRED=1` | 55 suites, the two amd64 legs among them, each with 0 failures, 381,471 checks, every suite's count as at `dev`; "Host tests PASSED." |

## Step 3: the types header and the headers (branch `wt/rec48`, after step 2)

What changed: `src/xhci/xhci_types.h` written new (the second plan's `written_new` entry), with `XHCI_C_ASSERT` and `XHCI_FIELD_OFFSET` from xHCI98's `xhci_compat.h`; it gives `PCHAR` too, which two typedefs of `xhci_usbport.h` use and the record's count left out with that header. The 33 headers, two C files and two suites (`test_log.c`, `test_quirk.c`, not in the record's list) that included `xhci_compat.h` include `xhci_types.h`: 35 entries of `permitted-adapt.json` and the text of `xhci_list.h` and `xhci_timers.h` in the map. `xhci_compat.h` is `IN` and `OUT` over `xhci_types.h`. The 41 headers of the step's list moved by `git mv`: 34 rows from `ARRIVAL.tsv` to `src/ARRIVAL-xhci98.tsv`, 34 entries between the plans, the paths of 8 entries of `permitted-differences.json`, 41 entries and regions of `permitted-adapt.json` and, in the range map, 5 ranges, 15 edits and 5 written-new files following. One comment of `xhci_xstat.h` reworded (`*lo/*hi`, which Open Watcom reads as a comment opened inside one). `tests/compile/xhci_alone.c`, a unit of `scripts/build-usb.ps1`, builds the headers on the four kits (question 293), and that script no longer takes a compiler's message on standard error for a failure of its own. `tests/host/test_xhci_timers.c` includes its header by bare name. RDCUQUAL reads `xhci_pirq.h` and `xhci_types.h` from `src/xhci`: its two include paths (entries of `permitted-adapt-rdcuqual.json`), and `route.c`'s include and the makefile's prerequisites by path rules of `rdcuqual.json`.

| Check | Read |
|---|---|
| `scripts/build.ps1` | BUILD PASSED; `tests/test-checks.ps1` 10 cases, 0 failed; every file under `src/` built by a step; the longest identifier under `src/` 45 characters (`USBPORT_INVALIDATE_CONTROLLER_SURPRISE_REMOVE` of `xhci_usbport.h`; before, 37), each compiler's limit holds |
| `strip_compare.py`, the candidate's plan | 98 files, 847,500 code tokens and 273 script lines compared, 67 permitted regions applied, 0 differences; 35 files made from source ranges left to `ranges.py` |
| `strip_compare.py --plan scripts/arrival/src-xhci98.json` | 66 files, 259,899 code tokens compared, 17 permitted regions applied, 0 differences (the two plans 164 files between them, as before) |
| `strip_compare.py --plan scripts/arrival/rdcuqual.json` | 37 files, 95,375 code tokens and 531 script lines, 0 differences |
| `ranges.py check` over `hcd-ranges.json` and `cm-ranges.json` | 0 failures each |
| `check-rules.py` | 94 files under `src/`, no fault |
| `scripts/build-usb.ps1` | `xhci_alone.c` ok on the three Microsoft kits with no warning, on Open Watcom 2 with five W202 (the list operations of `xhci_list.h`, static functions not all used in one unit); the link 30 unresolved names on each kit, all the seam's, as before |
| `find_citations.py` over `src/xhci` | 13 citations in 7 comments, those the headers carried in the candidate |
| Every `xhci_*.c` (53 files) compiled alone, as at step 2 | 106 compiles, 0 failures |
| `scripts/build-rdcuqual.ps1`, Open Watcom 2 | its batch-file guard, its seven suites and the program: passed, 178,494 bytes |
| `scripts/test-usb.ps1 -Rebuild`, MSVC 6.0 and Open Watcom 2 | 156 test programs, every one exit 0 |
| `candidate/xhci98/test/run-host-tests.cmd`, MSVC 6.0 and WDK 7.1's amd64 compiler | 55 suites, each with 0 failures, every suite's count as at `dev`; "Host tests PASSED." |

**What was read in rdc-usb-windows before the step settled.** With that repository's files unchanged, the x86 qemu image of `rdcuxhci.sys` differed as in step 2's first build (one function of `rdcu_hcd_ctl.c`, 2 bytes shorter), because a unit there reads one included file more (`xhci_compat.h`, then `xhci_types.h`); with the eleven headers of its `src/wdm` that stand beside the xHCI files including `xhci_types.h` as these do, every image is the same (its question 620).

## Step 4: 38 C files (branch `wt/rec48`, after step 3)

What changed: the 38 C files of the step's list moved by `git mv`, each with its content unchanged (git reads each as a rename at 100 per cent): 33 rows and 33 plan entries, the paths of 2 entries of `permitted-differences.json`, 5 of `permitted-adapt.json` and, in the range map, 14 ranges and 57 edits following. The runner's 34 lines that link one of them name it in `src/xhci`, an entry of `permitted-adapt.json` each (record 0034's of `test_cmd` changed). They are units of `scripts/build-usb.ps1`, `xhci_pirq.c` with Open Watcom's `-za`, and not in its link before step 5 (question 294). `scripts/test-usb.ps1` and three tests of `tests/host` name `xhci_pipe.c`, `xhci_tol.c` and `xhci_stage.c` in `src/xhci`; `tests/test-checks.ps1` plants its header of the same name in `src/xhci/sub`, since a header of `src/xhci` is now beside units. RDCUQUAL reads all three files of the routing quirk from `src/xhci`, by its plan's path rules.

| Check | Read |
|---|---|
| `scripts/build.ps1` | BUILD PASSED; `tests/test-checks.ps1` 10 cases, 0 failed; every file under `src/` built by a step |
| `strip_compare.py`, the candidate's plan | 65 files, 729,392 code tokens and 273 script lines compared, 64 permitted regions applied, 0 differences; 35 files made from source ranges left to `ranges.py` |
| `strip_compare.py --plan scripts/arrival/src-xhci98.json` | 99 files, 378,007 code tokens compared, 20 permitted regions applied, 0 differences (164 between the two plans, 84 regions, as before) |
| `strip_compare.py --plan scripts/arrival/rdcuqual.json` | 37 files, 0 differences |
| `ranges.py check` over `hcd-ranges.json` and `cm-ranges.json` | 0 failures each |
| `check-rules.py` | 132 files under `src/`, no fault |
| `scripts/build-usb.ps1` | the 38 files ok on each of the four kits with no warning; the link of the rest of `src/` 30 unresolved names on each kit, as before |
| Every `xhci_*.c` (53 files, wherever it lies) compiled alone, as at step 2 | 106 compiles, 0 failures |
| `scripts/build-rdcuqual.ps1`, Open Watcom 2 | passed, 178,494 bytes |
| `scripts/test-usb.ps1 -Rebuild`, MSVC 6.0 and Open Watcom 2 | 156 test programs, every one exit 0 |
| `candidate/xhci98/test/run-host-tests.cmd`, MSVC 6.0 and WDK 7.1's amd64 compiler | 55 suites, each with 0 failures, every suite's count as at `dev`; "Host tests PASSED." |

## Step 5: the rest (branch `wt/rec48`, after step 4)

What changed: the 26 files left at the candidate's top level but `xhci_compat.h` (the record's 24 with `xhci_ctl.c` and `xhci_ctl.h`) moved by `git mv`, each with its content unchanged but `xhci_staging.c`, one of whose comments was opened twice (`/*` on two lines, which Open Watcom warns of; the second line is ` *`, no line added or removed): 5 rows and 5 plan entries (the other 21 are made from source ranges), the paths of 49 entries and regions of `permitted-adapt.json` and, in the range map, 146 ranges, 525 edits and 10 written-new files following. The runner's line for `test_cmd` names `xhci_cmdtimer.c` in `src/xhci`; `scripts/test-usb.ps1` and eleven tests of `tests/host` name the files there. The 15 C files are units of `scripts/build-usb.ps1`, with `src/common` last on its include path (`rdcukept.h`, question 287), and the one link holds the xHCI core, its host names outside the contract listed in `scripts/rules/xhci-host-names.txt` (question 294); `tests/compile/xhci_alone.c` includes the new headers. No open branch edits one of the 26 files (read before the step).

| Check | Read |
|---|---|
| `scripts/build.ps1` | BUILD PASSED; `tests/test-checks.ps1` 10 cases, 0 failed; every file under `src/` built by a step |
| `strip_compare.py`, the candidate's plan | 60 files, 709,753 code tokens and 273 script lines compared, 15 permitted regions applied, 0 differences; 35 files made from source ranges left to `ranges.py` |
| `strip_compare.py --plan scripts/arrival/src-xhci98.json` | 104 files, 397,646 code tokens compared, 69 permitted regions applied, 0 differences (164 between the two plans, 84 regions, as before) |
| `ranges.py check` over `hcd-ranges.json` and `cm-ranges.json` | 0 failures each |
| `check-rules.py` | 158 files under `src/`, no fault; `rdcukept.h` of `src/common` included by `src/xhci`, the widened rule's first use |
| `scripts/build-usb.ps1` | the 15 files ok on each of the four kits, Open Watcom 2 with W202 warnings in eight of them (the static list operations of `xhci_list.h` a unit does not use; 35 in all, and five in `xhci_alone.c`); the link of everything under `src/` 122 unresolved names on each kit: the 30 as before, 15 more of the contract's services, and the 77 listed names, none outside; no name defined twice beside `src/xhci-interim` |
| The same with `HcdPollGrant` taken out of the list, and with a name nothing asks put in | exit 1, "OUTSIDE THE SEAM: HcdPollGrant"; exit 1, "LISTED IN xhci-host-names.txt AND NOT ASKED: HcdNotAsked" |
| Every `xhci_*.c` (53 files, all in `src/xhci`) compiled alone, as at step 2 | 106 compiles, 0 failures |
| `scripts/test-usb.ps1 -Rebuild`, MSVC 6.0 and Open Watcom 2 | 156 test programs, every one exit 0 |
| `candidate/xhci98/test/run-host-tests.cmd`, MSVC 6.0 and WDK 7.1's amd64 compiler | 55 suites, each with 0 failures, 381,471 checks, every suite's count as at `dev`; "Host tests PASSED." |
| `tests/harness/run_harness.py`, so that `src/xhci-interim` and the shared layer are seen to build beside `src/xhci` | `--build-only`, with GCC and GNU ld: the ten kernels built, 0 units with output; not run in QEMU, no file they build from having changed |
| The Windows 98 SE emulator reading of section 9 | rdc-usb-windows, `docs/testing/xhci-move-staging.md` |

**What record 0051 still waits for.** Its step 3 (the connection manager's suites to `tests/xhci98`) waits for record 0048's step 6, or comes with it: the runner, `test_harness.h` and the 35 xHCI suites are still in `candidate/xhci98/test`, and no open branch edits them. Its step 5 (`xhci_compat.h` to rdc-usb-windows) waits for nothing more: no file of the core includes it. The candidate then empties with record 0048's step 6 and record 0051's step 3.

## After the merge of `dev` at `db9d53b` (record 0052's code and the contract's amendments)

The merge `6e13f16`: `docs/legal-provenance.md` and `scripts/README.md` keep both sides' words, the rest merged without conflict; `dev` changed no file of `candidate/xhci98` and none that moved.

| Check | Read |
|---|---|
| `scripts/build.ps1` | BUILD PASSED; `tests/test-checks.ps1` 10 cases, 0 failed; the text check 580 files; the rule check 158 files under `src/`, no fault; the link 123 unresolved names on each kit, the 77 listed and the rest the seam's and the contract's; `scripts/test-usb.ps1` 158 programs (79 per compiler), every one exit 0; every arrival and range check 0 differences |
| `candidate/xhci98/test/run-host-tests.cmd` | "Host tests PASSED." |
| The images of rdc-usb-windows | the same as its `dev` over this `dev` (its `docs/testing/xhci-move-staging.md`) |

## Step 6, with record 0051's step 3: the suites (branch `wt/suites`, from `dev` at `46435a5`)

What changed: the 60 files of `candidate/xhci98/test` moved by `git mv` to `tests/xhci98`, 59 of them with their content unchanged (git reads each as a rename at 100 per cent), the runner's paths by the text rules of the third plan and three of its head comments; the 59 rows of `ARRIVAL.tsv` to `tests/xhci98/ARRIVAL.tsv` (`sha256_here` unchanged, the arrival's), 59 entries from `candidate-xhci98.json` to `scripts/arrival/tests-xhci98.json` (question 520), the paths of the permitted lists' entries and regions and of `test_list.c` in the range map following; 50 of the runner's 57 entries of `permitted-adapt.json` gone, their lines made by the plan's text rules (question 521). `scripts/test-usb.ps1` builds the connection manager's suites from `tests/xhci98`, and its include path and the runner's no longer name the candidate's folders; `scripts/build.ps1` checks the third plan. No file any image is built from changed.

| Check | Read |
|---|---|
| `scripts/build.ps1` | BUILD PASSED; `tests/test-checks.ps1` 10 cases, 0 failed; the text check 590 files; the rule check 158 files under `src/`, no fault; every host test of `scripts/test-usb.ps1` exit 0 with MSVC 6.0 and Open Watcom 2; RDCUQUAL's build among its steps; every self-test 0 failures |
| `strip_compare.py`, the candidate's plan; `--plan src-xhci98.json`; `--plan tests-xhci98.json` | 1 file (`xhci_compat.h`), 104 files and 59 files (709,716 code tokens and 273 script lines), 164 between the three and 84 permitted regions, as before; 0 differences each; the script lines equal to those before the step by the same comparison |
| `apply_renames.py --check-map`; `ranges.py check` over `hcd-ranges.json` and `cm-ranges.json` | 0 failures each |
| `CM_Q_` names in code of `src/usb4` and the suites | 19, each defined by `cm_rirqw.h` |
| Every `xhci_*.c` of `src/xhci` (53 files) and C file of `src/usb4` (16) compiled alone with MSVC 6.0, as at step 2, `src/usb4` in place of the candidate on the path | 138 compiles, 0 failures |
| `tests/xhci98/run-host-tests.cmd`, MSVC 6.0 and WDK 7.1's amd64 compiler | 55 suites, each with 0 failures, every suite's line as at `dev`, read from `candidate/xhci98/test` just before the move; "Host tests PASSED." |

Not run: the QEMU harness, which builds no file that moved; the connection manager's files alone on the other three toolchains apart from `scripts/build-usb.ps1`'s build of them.

## Step 7: the interim names, tried and not built (branch `wt/names48`, from `dev` at `46435a5`)

The five renames of the record's step 7 made in a scratch copy of `src` alone (`XhciCtlStart`, `XhciCtlStop`, `XhciCtlClose`, `XhciCtlRelease` to `RdcuCtl*`, `XhciTimersRun` to `RdcuCtlDeferred`), `xhci_ctl.c` and `xhci_timers.c` compiled alone, MSVC 6.0 `/W3 /WX /Za`, as host units. No file of `src` changed; question 530.

| Reading | Read |
|---|---|
| The two files as they are at `dev` | compile |
| With the five renames | do not compile: seven errors in `xhci_ctl.c`, one in `xhci_timers.c`, at `xhci_timers.h` 145 (C2192) and `xhci_ctl.h` 126 (C2190, C2192), 156, 165 and 178 (C2192): the declarations of `rdcuhost.h` |
| With them, the tag of `XHCI_CORE` made `RdcuCtl` and the stop's `ULONG`s `RDCU_BOOL` | three errors in `xhci_ctl.c` and one in `xhci_timers.c` left: `RdcuCtlDeferred`'s parameter, `RdcuCtlStart`'s parameter count and second parameter |
| A search for `HcdSvcCtlStep` in code, this repository | none |

Not run: the builds of rdc-usb-windows, the images' comparison, the suites and the Windows 98 SE reading, no code having changed.
