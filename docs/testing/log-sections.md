# The log's controller sections (design record 0060, steps 2a, 2b and 2c)

What was run for record 0060's steps 2a and 2b (section 9, "Steps 2a and 2b as built"; section 10): `src/common/usblogx.c`'s contract build, `src/common/usblogw.c`, the identity part in `src/common/rdcuctl.c` and the three tables that name it, `src/include/rdcucore.h`'s members and the contract's 0.15 text, and `src/xhci/xhci_logx.c` with `XHCI_CORE.Logx`. Host tests only: no host calls the export with a controller, and nothing calls the xHCI part, its drain or its clear yet, so nothing of it runs in a guest, and no guest or emulator was read; host-only, not visible in a guest.

## The host tests

Each built with the units and defines `scripts/test-usb.ps1` lists for it, from a script of the same command lines outside the repository.

- `tests/host/test_logx_ct.c`: `test_logx.c` in the contract build. Step 1's cases as they stand, but that in its ask naming a controller the controller is a model whose core gives no part, with its index given (the contract build reads a named controller's core); and the controllers' sections with model cores, listed in its head comment and in `tests/host/README.md`.
- `tests/host/test_logx.c`, the seam build, unchanged but for its sink and the helpers' header: step 1's cases.
- `tests/host/test_ctlcommon.c`: the identity of a UHCI, an OHCI and an EHCI controller made by `UsbCtlNew`, before a start, running, running and failed, stopped and failed, after a failed start; its entry whole, cut and with no room.
- `tests/host/test_uhci_ct.c`, `test_ohci_ct.c`, `test_ehci_ct.c`: one check each that the core's table names the identity part; with `test_ohci_ctm.c` and `test_ctdev.c`, the link check of section 10: each links `rdcuctl.c` and the core's table with `usblogw.c` and not `usblogx.c`.
- `tests/host/test_xhci_logx.c`: the xHCI part against a model of every byte appended, its cases listed in its head comment and in `tests/host/README.md`.

| Test | MSVC 6.0 (`cl -nologo -W3`) | Open Watcom 2 (`wcl386 -zq -w3 -bt=nt`) | GCC under WSL (`-std=gnu89 -m32 -O1 -Wall`, the unused and pointer-sign warnings off) |
|---|---|---|---|
| `test_logx_ct` | all 834199 checks passed | the same | the same |
| `test_logx` | all 54854 checks passed | the same | the same |
| `test_ctlcommon` | all 627 checks passed | the same | the same |
| `test_uhci_ct` | all 347 checks passed | the same | the same |
| `test_ohci_ct` | all 242 checks passed | the same | the same |
| `test_ehci_ct` | 553 checks, 0 failure(s) | the same | the same |
| `test_ohci_ctm` | all 228 checks passed | the same | the same |
| `test_ctdev` | all 376 checks passed | the same | the same |
| `test_front` | all 109 checks passed | the same | the same |
| `test_xhci_logx` | all 69524 checks passed | the same | the same |
| `test_fakehost` | all 2463 checks passed | the same | the same |

Every MSVC 6.0 and Open Watcom 2 build gave no warning and every run exit 0. The GCC builds warn, in xHCI98's headers that `test_xhci_logx.c` reaches, that their compile-time assertions are variably modified at file scope; nothing else.

`tests/compile/core_table.c`, compiled alone: MSVC 6.0 with `build-contract.ps1`'s flags (`-Za -W4 -WX -Gz -Zp8 -Zl`), Open Watcom 2 (`wcc386 -zq -w3 -we -bt=nt`) and GCC (`-std=c89 -pedantic -Wall`, `-m32` and `-m64`): no diagnostic. `usblogw.c`, `usblogx.c` (both builds) and `xhci_logx.c`, compiled alone with MSVC 6.0 (`-W3 -WX -Gz -Zp8 -Zl`): no diagnostic.

## Altered copies

Twenty-eight copies of `usblogx.c`, `usblogw.c`, `rdcuctl.c` or `xhci_logx.c`, each with one change, made in a copy of `src/` and `tests/host/` outside the repository and built with the tests named, with MSVC 6.0, Open Watcom 2 and GCC under WSL. Each was caught by each compiler: a test exited other than 0. The three compilers' counts of failed checks agreed.

| Change | Test | Failed checks |
|---|---|---|
| the epoch's check left out | `test_xhci_logx` | 1 |
| `Untouched` not cleared by a drop | `test_xhci_logx` | 1 |
| `DroppedSinceDrain` not set by a look | `test_xhci_logx` | 9 |
| a drain's state moved when it took nothing | `test_xhci_logx` | 19 |
| the byte before the oldest read at `Head - Used` | `test_xhci_logx` | 28 |
| the notes before the words sections | `test_xhci_logx` | 18,631 |
| the xHCI started word read from `StartEpoch` | `test_xhci_logx` | 2 |
| `Clears` reset with the epoch | `test_xhci_logx` | 2 |
| a cut first record's number not moved | `test_xhci_logx` | 3,827 |
| no `EMITTED` | `test_xhci_logx` | 1 |
| the log state's `ClearAt` with no clear live | `test_xhci_logx` | 2 |
| the notes served at level 1 | `test_xhci_logx` | 2 |
| a clear not made live | `test_xhci_logx` | 5 |
| mode 0's `CUT_BY_MAX` left out | `test_xhci_logx` | 828 |
| a part's `Needed` left out of `NeededBytes` | `test_logx_ct` | 13,893 |
| a part's `Cut` not flagged in the header | `test_logx_ct` | 1,712 |
| a core with no part served | `test_logx_ct` | the program ended abnormally |
| two controllers with one index taken | `test_logx_ct` | 2 |
| a notes cursor naming a controller with no notes taken | `test_logx_ct` | 1 |
| the parts' entries not counted in the directory | `test_logx_ct` | 149,833 |
| a controller with no part refused after one is cleared | `test_logx_ct` | 3 |
| the notes of the first controller alone cleared | `test_logx_ct` | 4 |
| the parts' need not added to a header alone | `test_logx_ct` | 7,248 |
| a cursor at `ClearAt` taken as cleared | `test_xhci_logx` (`test_logx` and `test_logx_ct` passed) | 2 |
| the shared identity's ladder words written 0 | `test_ctlcommon` | 15 |
| vendor and device swapped | `test_ctlcommon` | 15 |
| a part leaving its controller's lock held, so that the next nests | `test_ctlcommon` | 24 |
| the identity written where it does not fit | `test_ctlcommon` | 6 |

Record 0060's section 10 lists "the loop holding two controllers' locks": the export's loop takes no lock of its own, each part taking its own controller's, so the copy made is a part that leaves its lock held; the model parts of `test_logx_ct` count each part entered with a controller lock held, and none was.

## The checks

Run from the worktree on this machine:

- `scripts/arrival-usbnt/ranges.py check` against WINUSB 1.4's mirror: 0 failures, `src/include/usbnt.h` 0 differences; `scripts/arrival-usbnt/arrival.py check` with `src-usbnt.json`: 459 permitted regions applied, 0 differences; with the candidate's plan: 0 differences.
- `scripts/arrival-usbnt/ranges.py check --map scripts/arrival/hcd-ranges.json` against xHCI98: 0 failures, `src/xhci/xhci_core.h` 0 differences; `scripts/arrival/strip_compare.py --plan scripts/arrival/src-xhci98.json`: 0 differences.
- `scripts/refresh-arrival-sha.ps1`: three rows of `src/ARRIVAL-usbnt.tsv` refreshed (the three cores' files).
- `scripts/objcompare.py --self-test`: 46 cases, 0 failed, among them `--leave-out`'s two.
- `scripts/check-lists.ps1` and `scripts/check-text.ps1`: their results are in the branch's report.
- The seam build's objects (record 0060, section 9, step 2a): each unit of `scripts/build-usb.ps1`'s list compiled alone with its `nt4` flags (MSVC 6.0 with the NT 4.0 DDK's includes) and its `ow` flags (Open Watcom 2's `wcc386`), by a script of the same command lines outside the repository, at `dev` and at step 2a's commit, then compared by `scripts/objcompare.py` in its folder form with `--kit nt4,ow --leave-out usblogx,usblogw,xhci_logx` (the last a unit of step 2b, not yet in either tree): 92 units, 184 objects the same, 0 differences. Step 2a's commit against step 2b's, `xhci_logx` left out: 186 objects the same, 2 differences, `xhci_core.obj` on both kits, its code's bytes at three offsets (inferred, not read in a listing: `XhciCoreCreate`'s and `XhciCoreFree`'s `sizeof(XHCI_CORE)`, which the appended `Logx` changes). The `w2k` and `wdk71` kits were not compared.

Not run here, the batch's whole build's: `scripts/build-usb.ps1` on the four kits, `scripts/objcompare.py --base-rev` on all four, `tests/compile/build-contract.ps1`, and `scripts/test-usb.ps1` whole.

## Step 2c

What was run for record 0060's step 2c (section 9, "Step 2c as built"): `RdcuCoreXhci`'s three members of the log's part in `src/xhci/xhci_adapt.c`, and `tests/host/test_xhci_adapt.c`'s case of the log, which links `src/xhci/xhci_logx.c`, `xhci_log.c`, `src/common/usblogx.c` (its contract build) and `usblogw.c`. Host-only, not visible in a guest: no host of the contract calls `RdcuLogExport` with an xHCI controller yet.

`scripts/test-usb.ps1 -Rebuild`, run whole on this machine with MSVC 6.0 and Open Watcom 2 at the branch's code commit: 151 test programs a compiler, each exit 0. `test_xhci_adapt`: 0 failures with each; MSVC 6.0 gave no warning; Open Watcom 2 gave 26 warnings, each W202 (a static function of `src/xhci/xhci_list.h` defined but not used), 16 of them as before the step and ten from the two units the suite now links, `xhci_logx.c` and `xhci_log.c`. `test_xhci_logx`: all 69524 checks passed with each. `test_isoslice` (MSVC 6.0, C4307) and `test_xhci_hubctl` (MSVC 6.0, C4101) each gave one warning in a file the step does not touch. The same suite built with GCC under WSL (`-m32 -std=c89`, `__stdcall` and `__cdecl` defined empty): 0 failures.

Five altered copies of `xhci_adapt.c`, each with one change, built in the suite's place by `XHCI_ADAPT_SRC` with GCC under WSL alone, each failing the suite (exit 1):

| Change | Failed checks |
|---|---|
| `LogEntries` 0 | 48 |
| the part given no identity | 2 |
| `LogClear` `RDCU_NULL` | 4 |
| the clear answering `RDCU_OK` with nothing cleared | 3 |
| `LogEntries` 1 | 18 |

The checks of the step: `scripts/arrival/strip_compare.py` with `src-xhci98.json` and `scripts/arrival-usbnt/ranges.py check --map scripts/arrival/hcd-ranges.json`, against xHCI98's checkout: 0 differences, 0 failures (the adapter is a file written new, in neither list's ranges); `check-text`, `check-lists` and `check-rules`: their results are in the branch's report.
