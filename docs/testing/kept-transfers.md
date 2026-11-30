# Kept transfers told over the contract (`RdcuSvcXferKept`, `RdcuSvcKeptDone`)

What was run for design record 0038 (rdc-usb-class-drivers' proposal P14: the transfers a core holds told to the host, contract 0.4) on branch `wt/p14`, from `dev` at `bf7cd2c`, on the tree of the branch's last code commit. Host tests are readings on the build host with a fake host. No core calls the helper yet, so no controller, register model, harness configuration or guest reaches it; nothing was read in an emulator, on a physical machine or in an operating system.

## The checks

`scripts/build.ps1`, whole, with MSVC 6.0, the Windows 2000 DDK, WDK 7.1 and Open Watcom 2 set and the NT 4.0 DDK not set: it was not at hand, so its column of the compiles was not read. The build stops at the per-unit compiles for that kit; the steps after it were run one by one with the same settings.

| What | Result |
|---|---|
| The checks' self-tests, the text check, the rule check, the folders' step | every self-test 0 failures (`tests/test-checks.ps1` 8 cases, 0 failed); text check 449 files, ASCII with CRLF; rule check 19 files under `src/`, nothing found; every file under `src/` built by a step, `rdcukept.h` beside its unit |
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the twenty-three host tests, `test_kept` among them, exit 0 each, 0 build warnings |
| `scripts/build-usb.ps1`, the per-unit compiles and the link | every unit `ok` with the Windows 2000 DDK, WDK 7.1 and Open Watcom 2, `src/common/rdcukept.c` among them; the link 30 names unresolved with each, 0 outside the seam and the contract: the interim seam's 25 and `RdcuSvcCtlLock`, `RdcuSvcCtlUnlock`, `RdcuSvcKick`, `RdcuSvcXferKept`, `RdcuSvcKeptDone`. The step exits 1 because the NT 4.0 DDK's kit is not found |
| `tests/compile/build-contract.ps1` | `contract_host` `ok` with MSVC 6.0, WDK 7.1 and Open Watcom 2 (both packings), with and without the test build; `contract_ntkit` `ok` with WDK 7.1 and the Windows 2000 DDK; `RDCU_E_KEPT` -15 and minor 4 asserted; the NT 4.0 DDK not found |
| The identifier lengths, RDCUQUAL's build | `ok` with each compiler, the longest identifier under `src/` unchanged at 37 characters; RDCUQUAL's `build.cmd` built `rdcuqual.exe` |
| The arrival and range checks | `candidate/xhci98` 154 files, 0 differences; the rename map exit 0; `hcd-ranges.json` 0 failures; `ranges.json` 0 failures; `candidate/usbnt` 0 differences beyond its 2 regions; the copies under `src/` 7 files, 0 differences; `tests/harness` 0 differences; `rdcuqual` 37 files, 0 differences |

## The host test against altered copies

`tests/host/test_kept.c` built with MSVC 6.0 and with Open Watcom 2 against altered copies of `src/common/rdcukept.c`, each made outside the repository with one change.

| Built against | MSVC 6.0 checks failed | Open Watcom 2 checks failed |
|---|---|---|
| this branch's `rdcukept.c` | 0 | 0 |
| the end marked with the queue not empty | 6 | 6 |
| `RdcuSvcKeptDone` before what is left is told | 4 | 4 |
| the end not looping | 2 | 2 |
| the notices made with the lock held | 7 | 7 |
| the queue not detached (told twice; the run of notices stopped) | 2 | 2 |
| the end not guarded | 2 | 2 |
| a hold after the end accepted | 5 | 5 |
| the status not written | 6 | 6 |
| `Actual` not set to 0 | 6 | 6 |
| the link not cleared at the notice | 2 | 2 |
| no deferred run asked at a hold | 5 | 5 |

Every altered copy fails the test, with exit 1, on both compilers.

## What the cases read

- Nothing held: no notice; `RdcuSvcKeptDone` once, with the lock not held; a second end makes no second call.
- Three held: a deferred run asked once, at the first hold; each transfer told once, in the order held, never with the lock held, its `Context` unchanged, its link word cleared, its `Status` `RDCU_E_KEPT` and `Actual` 0 as the notice reads them; a second tell and the end tell nothing again; `RdcuSvcKeptDone` once, after the third notice.
- A tell with nothing queued makes no call.
- Holds between tells: each told by the next tell, once; a deferred run asked again once the queue had been emptied.
- A hold made while a notice of a tell runs, as another processor's deferred run would make it under the lock: accepted, and told by the next tell; one made while a notice of the end runs: accepted and told by the end before `RdcuSvcKeptDone`.
- A hold after the end: refused, counted, no deferred run asked, never told, no second `RdcuSvcKeptDone`.
- A reset and a second start: the counts and the end cleared; the second start's transfer told and its own `RdcuSvcKeptDone` made.
- The lock's takes and releases balanced at the end of every case.

Not read: a transfer held twice and two tells at once, preconditions on the core (record 0038, section 4), to be tested with the cores when they move onto the contract.
