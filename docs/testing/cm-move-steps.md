# The connection manager's move into `src/usb4`, step by step

Design record 0051, section 8: the checks of this repository at each step of section 6, read on the build host. The images' sections compared under masks with the build before each step, and the other builds of rdc-usb-windows, are that repository's checks and are recorded there (its `docs/testing/cm-move-steps.md`). The kits: MSVC 6.0 with the NT 4.0 DDK and with the Windows 2000 DDK, WDK 7.1's amd64 compiler and Open Watcom 2 (`docs/build-and-test.md`); xHCI98 3.6.0.0 at `044021d0178de83f8c6b0818bc3aa1ecc10cc2f5` for the arrival checks.

The files of tiers A and P compiled alone are read by `docs/testing/cm-tiers-arrival.md`'s method: each of the 32 files, a header through a one-line unit that includes it, with each of the four kits and `scripts/build-usb.ps1`'s flags for it, twice (as the driver builds it, and with `XHCI_HOST_TEST`), the include path the candidate's folder, its `cm` and `net`, `src/usb4` and `src/include`: 256 compiles at each step.

## Step 0: the tools (branch `wt/cmstep01`, from `dev` at `e9f0adc`)

What changed: both plans' path rules turn xHCI98's `"../src/cm/"` and `"../src/net/"` into nothing, placed before the rule for `"../src/"`, and the 26 include lines of `candidate/xhci98/test` they reach (the connection manager's suites, `tbt_fake.h` and `u4_fakefab.h`) follow; `src-xhci98.json`'s `folders` gain `src/usb4`; the runner's include paths gain `cm` and `net` after the candidate's folder and `src/usb4` after `src/xhci` (the two entries of `permitted-adapt.json`), and `scripts/test-usb.ps1` builds the xHCI tests with the same folders. No file moved; no line of a file the drivers build changed.

| Check | Read |
|---|---|
| `scripts/build.ps1` (the self-tests, `tests/test-checks.ps1` among them, the text, rule and folder checks, `scripts/test-usb.ps1`, `scripts/build-usb.ps1`, the contract's compile checks, the identifier lengths, RDCUQUAL, the VxD helpers, every arrival and range check) | BUILD PASSED; the text check 555 files; the rule check 19 files under `src/`, no fault |
| `strip_compare.py`, the candidate's plan | 170 files, 1,135,620 code tokens and 276 script lines compared, 59 permitted regions applied (50 of them adaptations), 0 differences; 32 files made from source ranges left to `ranges.py`. With the rule for `"../src/cm/"` taken out of a copy of the plan: 25 differences, the suites' includes it exists for |
| `strip_compare.py --plan scripts/arrival/src-xhci98.json` | 0 files, 0 differences; `src/usb4` holds only its `README.md` |
| `strip_compare.py --self-test`; `apply_renames.py --self-test`, `--check-map`; `find_citations.py --self-test` | 96, 39 and 42 checks, 0 failures; the map checked against xHCI98 |
| `find_citations.py` over the 20 changed C files | 8 citations, the same as before the step (usb4-emu's `ICM-PROTOCOL.md`, kept as interface documentation) |
| `ranges.py --self-test`; `check --map scripts/arrival/hcd-ranges.json` | 0 failures each |
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | 132 test programs (66 per compiler), every one exit 0; the connection manager's seventeen suites 13,550 checks with each compiler, as before; MSVC 6.0 with no build warning, Open Watcom 2 with the same 25 warnings in seven of the connection manager's suites as at `dev` |
| `candidate/xhci98/test/run-host-tests.cmd`, MSVC 6.0 and WDK 7.1's amd64 compiler, `RDCU_HOST_AMD64_REQUIRED=1` | 57 suites, the two amd64 legs among them, each with 0 failures; "Host tests PASSED."; every suite's count of checks the same as at `dev` |
| The 32 files of tiers A and P compiled alone | 256 compiles, 0 failures, 0 warnings |

## Step 1: the includes and the types (branch `wt/cmstep01`, after step 0)

What changed: `src/include/rdcutypes.h` gains `WCHAR` and `PCWSTR` under its `_NTDEF_` guard, with the width assertion `WcharIs16` inside the guard (question 401: written after it, as the record has it, the assertion was one name more in every unit with a kit header first, and rdc-usb-windows's x86 release images of `rdcuxhci.sys` and `rdcucm.sys` differed under the masks, read there, its cause in the compiler a hypothesis); record 0051, section 4.1 now says so; `candidate/xhci98/xhci_compat.h` loses its own two (record 0031's region of `permitted-adapt.json` widened): record 0048's step 3 is not built, so by record 0051, section 4.1 this step makes the change, and when that step comes `xhci_types.h` carries no `WCHAR`. The 13 headers of tiers A and P include `"rdcutypes.h"` in place of `"../xhci_compat.h"`, and `cm_rirq.h` includes `"cm_rirqw.h"` in place of `"cm_query.h"`: fourteen entries of `permitted-adapt.json`. `src/usb4/cm_rirqw.h` made by the new range map `scripts/arrival/cm-ranges.json` (named in both plans' `range_maps`) from xHCI98's `src/cm/cm_query.h`, lines 155 to 189 there (the record's 151 to 185 are those of the candidate's copy, whose arrival shortened its head comment), the include guard as the map's two insertions, the head comment written here; `build.ps1` runs its check. Its compile check `tests/compile/usb4_alone.c`, a unit of `scripts/build-usb.ps1` on the four kits with `src/usb4` on the include path, and the folders' step accepting a header that such a compile check includes (question 400); `types_alone.c` and `types_ntkit.c` use `WCHAR` and `PCWSTR`, without and with the kit. The contract's change is entered in `src/include/README.md`; `rdcuhost.h` and its version are unchanged.

| Check | Read |
|---|---|
| `scripts/build.ps1` | BUILD PASSED; the text check 559 files; the rule check 20 files under `src/`, no fault; every file under `src/` built by a step; the per-unit compiles `types_alone.c`, `types_ntkit.c` and `usb4_alone.c` ok on every kit (the NT kit's unit not on Open Watcom), the link 30 unresolved names on each kit, all the seam's, as before |
| The folders' step with `usb4_alone.c` taken out of `build-usb.ps1`'s units | the build stops there, naming `src\usb4\cm_rirqw.h` |
| The folders' step resolving each include of a compile check as the compiler finds it (the unit's folder, then `build-usb.ps1`'s include folders in their order) and comparing full paths; a copy of `rdcutypes.h` planted in `src/xhci` | the build stops there, naming `src\xhci\rdcutypes.h`; `tests/test-checks.ps1` gains the case (10 cases, 0 failed), and `build.ps1` passes on the branch |
| `strip_compare.py`, the candidate's plan | 170 files, 1,135,609 code tokens and 276 script lines compared, 59 permitted regions applied (50 of them adaptations), 0 differences; 33 files made from source ranges left to `ranges.py` (`cm_rirqw.h` the 33rd) |
| `strip_compare.py --plan scripts/arrival/src-xhci98.json` | 0 files, 0 differences |
| `ranges.py check --map scripts/arrival/cm-ranges.json` | source part 1 file, 3 ranges, 2 edits, 0 failures; `src/usb4/cm_rirqw.h` 0 differences |
| `ranges.py check --map scripts/arrival/hcd-ranges.json` | 0 failures |
| Every `CM_Q_` name in code of tiers A and P and of their suites and fakes | 19 names, each defined by `cm_rirqw.h` (28 definitions) |
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | 132 test programs, every one exit 0; the connection manager's seventeen suites 13,550 checks with each compiler, as before; the warnings as at step 0 |
| `candidate/xhci98/test/run-host-tests.cmd`, MSVC 6.0 and WDK 7.1's amd64 compiler | 57 suites, each with 0 failures, every suite's count of checks as at `dev`; "Host tests PASSED." |
| The 32 files of tiers A and P and `cm_rirqw.h` compiled alone | 264 compiles, 0 failures, 0 warnings |
| rdc-usb-class-drivers at its `dev` (`7da4061`) over this step's core: `test-contract.ps1`, `test-uas.ps1`, `test-cdrom.ps1`, `test-adapt.ps1`, `test-hid.ps1`, `test-storage.ps1` (mutants left out) | each exit 0, no build warning, no redefinition reported |
| A search of rdc-usb-windows's, rdc-usb-dos's (`6444c70`) and rdc-usb-class-drivers's `dev` for a definition of `WCHAR` or `PCWSTR` | none |

## Step 2: the move (branch `wt/cmstep01`, after step 1)

What changed: the 32 files of tiers A and P moved by `git mv` from `candidate/xhci98/cm` and `net` into `src/usb4`, flat, each with its content unchanged (git reads each as a rename at 100 per cent); their rows left `candidate/xhci98/ARRIVAL.tsv` for `src/ARRIVAL-xhci98.tsv` and their entries `candidate-xhci98.json` for `src-xhci98.json` (`dest` `usb4/<name>`); the paths of their entries in `permitted-adapt.json` followed; the runner's 17 lines that link them name them in `src/usb4` from `test/`, an entry of `permitted-adapt.json` each; `scripts/test-usb.ps1` builds the suites over `src\usb4`; their 16 C files are units of `scripts/build-usb.ps1` (question 402). `candidate/xhci98/cm` keeps tier B's four files and `cm_query.h`; `candidate/xhci98/net` is gone.

| Check | Read |
|---|---|
| `scripts/build.ps1` | BUILD PASSED; the rule check 52 files under `src/`, no fault; every file under `src/` built by a step |
| `scripts/build-usb.ps1` | the 16 files of `src/usb4` ok on each of the four kits with no warning; the link of every object under `src/` 30 unresolved names on each kit, all the seam's, as before: tiers A and P reach nothing outside themselves |
| `scripts/check-idlen.ps1` | the longest identifier under `src/` 37 characters, as before; each compiler's limit holds |
| `strip_compare.py`, the candidate's plan | 138 files, 919,979 code tokens and 276 script lines compared, 0 differences |
| `strip_compare.py --plan scripts/arrival/src-xhci98.json` | 32 files, 215,630 code tokens compared, 0 differences (the two plans 170 files between them, as before) |
| `ranges.py check` over `cm-ranges.json` and `hcd-ranges.json` | 0 failures each |
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | 132 test programs, every one exit 0; the connection manager's seventeen suites 13,550 checks with each compiler, as before; the warnings as at step 0 |
| `candidate/xhci98/test/run-host-tests.cmd`, MSVC 6.0 and WDK 7.1's amd64 compiler | 57 suites, each with 0 failures, every suite's count of checks as at `dev`; "Host tests PASSED." |
| The 32 files of tiers A and P and `cm_rirqw.h`, in `src/usb4`, compiled alone | 264 compiles, 0 failures, 0 warnings |

## After the merge of `dev` at `5339dbb` (executor move step 6)

The merge `9e5fe2a`: the roadmap's questions kept from both sides, the rest merged without conflict.

| Check | Read |
|---|---|
| `scripts/build.ps1` | BUILD PASSED; `tests/test-checks.ps1` 10 cases, 0 failed; the text check 572 files; the rule check 52 files under `src/`, no fault; the link of `src/` 30 unresolved names on each kit, all the seam's |
| `strip_compare.py`, the two plans | 138 and 32 files, 0 differences each; 35 files made from source ranges left to `ranges.py` |
| Every range check (`cm-ranges.json`, `hcd-ranges.json`, WINUSB 1.4's, the VxD helpers' two) | 0 failures each |
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | 150 test programs (75 per compiler), every one exit 0; the connection manager's seventeen suites 13,550 checks with each compiler, as before; Open Watcom 2's 25 warnings in seven of them, as before |

## Step 4: tier B leaves (branch `wt/cmstep35`, from `dev` at `89a0caa`)

What changed: `candidate/xhci98/cm/cm_oscp.c`, `cm_oscp.h`, `cm_ports.c`, `cm_ports.h`, `cm_query.h` and `candidate/xhci98/test/test_cm_oscp.c` deleted (record 0051, sections 2 and 6, step 4); their six rows out of `candidate/xhci98/ARRIVAL.tsv`, their six entries out of `candidate-xhci98.json`, and `CM_TID_ID_CHARS`'s entry out of `permitted-differences.json`; the runner's two lines that built `test_cm_oscp` and `test_cm_oscp_rel` and the line that set `CM_OSCP_RELEASE` for the second deleted by three entries of `permitted-adapt.json` whose `arrived` is empty (question 291), their comments with them. `candidate/xhci98/cm` is gone. rdc-usb-windows takes `cm_oscp.*`, `cm_ports.*` and the suite by its own arrival from the same commit, their text as it stood here; `cm_query.h` has its one copy there, `src/include/rdcu_cm_query.h`, and `src/usb4/cm_rirqw.h` keeps the ring interrupt word's block (`cm-ranges.json` unchanged). No file of `src/`, no file of tiers A and P and no header they include changed.

| Check | Read |
|---|---|
| `scripts/build.ps1` | BUILD PASSED; the self-tests (`strip_compare.py` 96 checks, `apply_renames.py` 39, `find_citations.py` 42, `tests/test-checks.ps1` 10 cases), 0 failures each; the text check 566 files; the rule check 52 files under `src/`, no fault; every file under `src/` built by a step; the link of `src/` 30 unresolved names on each kit, all the seam's, as before |
| `strip_compare.py`, the candidate's plan | 132 files, 891,914 code tokens and 273 script lines compared, 59 permitted regions applied (50 of them adaptations), 0 differences; 35 files made from source ranges left to `ranges.py` |
| `strip_compare.py --plan scripts/arrival/src-xhci98.json` | 32 files, 215,630 code tokens compared, 0 differences |
| `apply_renames.py --check-map` | the same report as at `dev`, read by a comparison of the two outputs: the map's rows for the tunnel id and the two settings of `cm_query.h` kept, as the names rdc-usb-windows's copies carry |
| Every range check (`cm-ranges.json`, `hcd-ranges.json`, WINUSB 1.4's, the VxD helpers' two) | 0 failures each; `cm-ranges.json` 1 source file, 3 ranges, 2 edits |
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | 150 test programs, every one exit 0, as at `dev` (it never built `test_cm_oscp`); the connection manager's seventeen suites 13,550 checks with each compiler, as before |
| `candidate/xhci98/test/run-host-tests.cmd`, MSVC 6.0 and WDK 7.1's amd64 compiler, `RDCU_HOST_AMD64_REQUIRED=1` | 55 suites, the two amd64 legs among them, each with 0 failures, "Host tests PASSED."; at `dev` 57, the two gone `test_cm_oscp` and `test_cm_oscp_rel`; every other suite's count of checks the same as at `dev` |
| The files of tiers A and P compiled alone | not run again as its own pass: no file of tiers A and P and no header they include changed; `scripts/build-usb.ps1`'s per-unit compiles of the 16 C files of `src/usb4` pass on the four kits with no warning, in the build above |

**Steps 3 and 5 not built.** Step 3 (the suites to `tests/xhci98`) comes with record 0048's step 6 or after it (section 7), and that step waits for record 0048's steps 2 to 5, none of them built: `xhci_compat.h` still defines `KIRQL` (step 2) and 36 xHCI files still include it (step 3). Step 5 (`xhci_compat.h` to rdc-usb-windows) needs record 0048's step 3 first, since every xHCI file of the candidate still includes it; the candidate empties only after record 0048's step 6 and steps 3 to 5 here.

## Step 3: the suites (branch `wt/suites`, with record 0048's step 6)

What changed and what was read: `xhci-move-steps.md`, "Step 6, with record 0051's step 3": the 17 suites and four fakes of tiers A and P in `tests/xhci98` with the xHCI suites, their content unchanged; 0 differences in each arrival check, every host test and the runner's 55 suites as before.

## Step 5: `xhci_compat.h` leaves and the candidate empties (branch `wt/suites`, after step 3)

What changed: `xhci_compat.h` deleted here, its row and its region of `permitted-adapt.json` out; `candidate/xhci98/ARRIVAL.tsv`, then empty of rows, and `scripts/arrival/candidate-xhci98.json` deleted, `strip_compare.py`'s default plan the one of `src/`, the two plans left each other's sibling; `candidate/xhci98/README.md` moved to `docs/xhci98-arrival.md` (question 522); the documents that named the folder say what it was. No file under `src/` or `tests/` but `src/xhci/README.md` changed.

| Check | Read |
|---|---|
| `scripts/build.ps1` | BUILD PASSED; `tests/test-checks.ps1` 10 cases, 0 failed; the text check 587 files; the rule check 158 files under `src/`, no fault; every self-test 0 failures; every host test with MSVC 6.0 and Open Watcom 2 exit 0; RDCUQUAL's build among its steps |
| `strip_compare.py`, the plan of `src/`; `--plan tests-xhci98.json` | 104 and 59 files, 163 and 83 permitted regions between them (164 and 84 less `xhci_compat.h` and its one), 0 differences each |
| `apply_renames.py --check-map`; `ranges.py check` over `hcd-ranges.json` and `cm-ranges.json` | 0 failures each |
| `tests/xhci98/run-host-tests.cmd` | 55 suites, each with 0 failures, every suite's line as at `dev`; "Host tests PASSED." |

rdc-usb-windows takes the header by its own arrival and is checked in its `docs/testing/cm-move-steps.md`.
