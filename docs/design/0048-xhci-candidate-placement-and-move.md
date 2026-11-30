# 0048: the xHCI candidate placed and moved into `src/xhci`, and its types header (roadmap tasks 4.1 to 4.3)

Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). Its questions 280 to 289 decided under the maintainers' standing instruction, each by its recommended option; [an independent review] agreeing ("Decided" below). Not by the maintainers' own choice. Written before its code; design only: nothing of it is built with this record.

[Record 0087](0087-snapshot-arrival-provenance.md) gives the live
snapshot and file-hash policy. Source revisions and comparison
commands below describe the historical work.

**Its number.** 0047 is held by record 0047 on branch `wt/move-4b` (the xHCI transfer layer's split); no branch or worktree holds 0048 or questions 280 to 289.

## Decided

Under the maintainers' standing instruction (maintainers: "If agent raises a question or you need to make a decision, you may take the recommended option and consult [an independent review] with it."): for each of questions 280 to 289 the recommended option was taken, [an independent review] checking it and agreeing. The words in brackets stand in for a name in the instruction as given.

- Question 280, where each file goes: (a), every xHCI file of the candidate to `src/xhci`, `xhci_msi` and `xhci_hlpr` to rdc-usb-windows, nothing of xHCI98's to `src/common` by this record (section 3).
- Question 281, how the arrival maps follow a move: (a), a second plan and manifest for `src`, rows moved between them in the move's commit (section 5).
- Question 282, the types header: (a), `src/xhci/xhci_types.h` written new; `xhci_compat.h` left in the candidate for the connection manager's files over it (section 6).
- Question 283, the controller lock's `KIRQL` placeholder: (a), the core's own name `XHCI_LOCK_WORD`, the host's callers unchanged (section 6.3).
- Question 284, `NTAPI` and `xhci_usbport.h`: (a), the header moves as a layout header, `NTAPI` given by the types header where no kit header gave it (section 6.4).
- Question 285, the order of the moves: (a), the eight steps of section 4, a file that an open branch edits moving only after that branch is merged; step 0 including rdc-usb-windows's shared staging of the core's files for every build that takes them (the driver's, the controller programs' and the installer's).
- Question 286, the suites: (a), bare-name includes from step 0, the xHCI suites moved last to `tests/xhci98` (section 8).
- Question 287, a controller folder's include of a header of `src/common`: (a), the rule check widened to let it (section 7).
- Question 288, the interim names at the move: (a), renamed in a step of their own after the last move, not in a move's commit (section 4, step 7).
- Question 289, the tests and readings of each step: (a), as section 9, rdc-usb-windows's installer and program builds among each step's checks.

## 1. Where this stands

Read at this repository's `dev`, commit `48c434c`, and on the two open branches of the executor's move named below; rdc-usb-windows read at its `dev` (its `src/wdm/core.commit` pins this repository's `90f20c1`).

- **Task 4.3's second half is done.** The 17 direct calls of the operating system that record 0002, section 2.3 counts are behind the contract or the interim seam: nine (with the stall of `xhci_quirkctl.c`) by record 0030 (branch `wt/move-3`, merged at `d686859`), the controller lock and `xhci_dbg.c`'s seven by record 0030, section 8 (branch `wt/move-4`, merged at `f5e2bcd`). Section 2 is the call-by-call table as it stands.
- **Task 4.3's first half is done in the form question 59 chose.** `xhci_compat.h` includes no operating-system header (record 0031, `f5e2bcd`); it is still the candidate's thin header over `src/include/rdcutypes.h`, holding kit-named words (`KIRQL`, `PKIRQL`, `NTAPI`, `ULONG_PTR` and the rest) until their uses go. Task 4.3 asks for a types header of this repository's own: section 6.
- **No file has moved.** `src/xhci` holds only its `README.md`. `candidate/xhci98` holds 54 C files and 54 headers at its top level: 77 arrived whole (rows of `ARRIVAL.tsv`: 39 C files, 38 headers) and 31 made from the bus driver's ranges or written new (`scripts/arrival/hcd-ranges.json`); `cm/` and `net/` (the connection manager's tiers A, P and the one tier B header, Phase 5's); and `test/`, 62 files, the xHCI suites with their harness, vectors and runner and the connection manager's 21 suites and fakes.
- **What `src/` would refuse today.** Every top-level file of the candidate copied into a scratch `src/xhci`, beside this repository's `src/`, and `scripts/check-rules.py --root` run over it (a reading of the rule check, not a build): 52 faults, 51 of them `KIRQL` (49 uses in 11 files, two typedefs) and one `#include <ntddk.h>` in `xhci_hlpr.h`. No include fault (every include is by bare name, of a file of the same folder or of `src/include`), no name of `src/xhci-interim` or another controller reached, no other kit name. So the move needs the lock word renamed (section 6.3) and the helper's files out (section 3), and nothing else, for the rule check.
- **The consumers of the candidate's paths.** In this repository: `scripts/build.ps1` (the arrival check), `scripts/test-usb.ps1` (the timers' and the retention's tests, the connection manager's suites), `scripts/build-rdcuqual.ps1` (RDCUQUAL reads `xhci_pirq.c`, `xhci_pirq.h` and `xhci_compat.h`, record 0028, section 3), `tests/host/test_xhci_timers.c` and `test_xhci_dmakeep.c` (each includes candidate files by a relative path), `candidate/xhci98/test/run-host-tests.cmd`. In rdc-usb-windows: `scripts/build-wdm.ps1` (stages the folder flat from one `-CoreDir`), `scripts/build-programs.psm1` (the staging that `scripts/build-installer.ps1` and `scripts/build-tree.ps1` share: the top-level `.c` and `.h` files of `-CoreDir` and `rdcutypes.h` two folders up, staged flat as `include`; the installer and the Tree compile `xhci_psw.c` and `xhci_pirq.c` from there with `XHCI_HOST_TEST`), `scripts/build-ehci.ps1` (`xhci_func.c`, `xhci_func.h`, `xhci_hub.h`, `xhci_compat.h`), `scripts/build-installer.ps1` and `scripts/build.ps1` (`cm/`, which stays), `src/wdm/hlpr/sources`, and the reasons of its arrival lists. rdc-usb-class-drivers' UAS arrival loads this repository's `ranges.py` and `strip_compare.py` by path; their interfaces must stay.

**The open branches** (the executor's move, record 0034's steps 4 and 6):

- `wt/move-4b`: record 0047 committed (`34b9c1e`); its slice 1 in its working tree: `xhci_xferio.c`, `xhci_xferio.h`, `hcd-ranges.json`, `scripts/test-usb.ps1`, `tests/host/README.md`, a new `tests/host/test_xhci_xfermark.c`. Its slices 2 to 5 name `xhci_xferio.*`, `xhci_staging.*` and the records of `xhci_rec.h`; slices 6 to 8 come after record 0039's code.
- `wt/move-8`: record 0039's commit 1 committed (`24121ce`: the contract at 0.5, `rdcuhost.h`, the fake host and the compile checks); in its working tree `xhci_core.h`, `xhci_rec.h`, `hcd-ranges.json`, `scripts/test-usb.ps1` and a new `xhci_ctl.h` and `xhci_ctl.c`. Its commits 2 to 5 name the kept helper's calls, `xhci_init.c`'s start, the stop, the close and the release, and `hcd_svc.h`'s `HcdSvcCtlStep`.

What must wait for them is said at each step of section 4.

## 2. The 17 calls, call by call

As each stands at `48c434c`, line numbers of that commit.

| # | File | The call as it arrived | What it is now | Line | By | What is left for the move |
|---|---|---|---|---|---|---|
| 1 | `xhci_cmd.c` | `KeAcquireSpinLock` on `HcdSvcControllerLock(ext)` | `XhciControllerLockAcquire` calls `RdcuSvcCtlLock` on the core's host handle, the token in `XHCI_CORE.CtlLockToken` | 132-138 | record 0030, section 8 (question 57); `f5e2bcd` | the caller's `KIRQL` placeholder: `XHCI_LOCK_WORD` (step 2) |
| 2 | `xhci_cmd.c` | `KeReleaseSpinLock` | `XhciControllerLockRelease` calls `RdcuSvcCtlUnlock` with the kept token | 140-146 | the same | the same |
| 3 | `xhci_cmd.c` | `InterlockedIncrement(&xhciStartEpoch)` | `RdcuSvcAtomicAdd(&xhciStartEpoch, 1)`, the counter an `RDCU_U32` | 504 | record 0030, section 3; `d686859` | none |
| 4 | `xhci_cmd.c` | `InterlockedIncrement`, the skip of 0 | `RdcuSvcAtomicAdd(&xhciStartEpoch, 1)` | 508 | the same | none |
| 5 | `xhci_dbg.c` | `KeRaiseIrql(HIGH_LEVEL)` around the line flag | the port line with its mask moved to rdc-usb-windows's `rdcu_hcd_log.c`; the core calls `HcdDbgEmit` | 104 | record 0030, section 8 (question 58); `f5e2bcd` | none: `HcdDbgEmit` is a call of the interim seam (`xhci_dbg.h` 127) until the log's export (task 2.11) |
| 6 | `xhci_dbg.c` | `KeLowerIrql` | the same, with the host | 104 | the same | the same |
| 7 | `xhci_dbg.c` | `InterlockedExchange` (the line flag) | the same, with the host | 104 | the same | the same |
| 8 | `xhci_dbg.c` | `InterlockedIncrement` (the line flag) | the same, with the host | 104 | the same | the same |
| 9 | `xhci_dbg.c` | `WRITE_PORT_UCHAR` (port 0xE9) | the same, with the host; the two `#error` checks of the defines stay, as text | 104 | the same | the same |
| 10 | `xhci_dbg.c` | `DbgPrint` | `HcdDbgEmit(line, len)` | 104 | the same | the same |
| 11 | `xhci_dbg.c` | `KeGetCurrentIrql` | `HcdDbgContext()` | 169 | the same | `HcdDbgContext` is a call of the interim seam (`xhci_dbg.h` 128) |
| 12 | `xhci_init.c` | `KeStallExecutionProcessor(1000)` after HCRST | `RdcuSvcStall(1000)` | 1111 | record 0030, section 3; `d686859` | none |
| 13 | `xhci_init.c` | `KeStallExecutionProcessor(XHCI_HALT_DELAY_US)` | `RdcuSvcStall(XHCI_HALT_DELAY_US)` | 3727 | the same | none |
| 14 | `xhci_pci.c` | `READ_REGISTER_ULONG` | `RdcuSvcRegRead32((volatile void *)ext->ResourceBase, barOffset)` | 43 | the same | none |
| 15 | `xhci_pci.c` | `WRITE_REGISTER_ULONG` | `RdcuSvcRegWrite32(..., barOffset, value)` | 49 | the same | none |
| 16 | `xhci_pci.c` | `KeStallExecutionProcessor(XHCI_STALL_STEP_US)`, `XhciWaitForBits` | `RdcuSvcStall(XHCI_STALL_STEP_US)` | 334 | the same | none |
| 17 | `xhci_pci.c` | `KeStallExecutionProcessor(XHCI_STALL_STEP_US)`, `XhciDelayMs` | `RdcuSvcStall(XHCI_STALL_STEP_US)` | 421 | the same | none |
| (18) | `xhci_quirkctl.c` | the kit's stall between the ASMedia write's reads | `RdcuSvcStall(HCD_QK_ASM_WAIT_US)`, an edit of `hcd-ranges.json` | | the same | none |

So no call is left to move. What this record adds for the calls is only the lock word of rows 1 and 2 (section 6.3); the two calls of the interim seam in rows 5 to 11 are not operating-system calls (the rule check passes them) and are replaced by the log's own record, not here.

## 3. Where each file goes (task 4.1; question 280)

- **`src/xhci`, every xHCI file of the candidate's top level** but those below: the 25 xHCI-specific files of record 0002, section 2.1; the twelve of record 0005, section 7, all twelve (`xhci_enum`, `xhci_topo`, `xhci_hub`, `xhci_sshub`, `xhci_pipe` as that section places them; `xhci_snap`, `xhci_func`, `xhci_xport`, `xhci_bot` and `xhci_susp` by question 20, "Core for now, decide later"; `xhci_desc` and `xhci_log` too, below); their headers; and the 31 files made from the bus driver's ranges or written new, with record 0039's `xhci_ctl.c` and `xhci_ctl.h` once merged. The flat layout is kept: every include stays a bare name.
- **`xhci_desc.c` and `xhci_log.c` stay in `src/xhci`** until the comparison record 0005 asks for (`UsbNextDesc` and `UsbFindDesc`; WINUSB 1.4's `UsbLog`, which record 0037 keeps beside xHCI98's ring, "each as it came") decides otherwise. They include `xhci_compat.h` (to be `xhci_types.h`) and are written in xHCI98's names: in `src/common` they would include a header of `src/xhci`, which the rule check refuses. Moving either into `src/common` is that comparison's own record.
- **To rdc-usb-windows: `xhci_msi.c`, `xhci_msi.h`, `xhci_hlpr.c`, `xhci_hlpr.h` and the suite `test/test_msi.c`** (question 6: the nine Windows-meaning files "Stay in rdc-usb-windows"; the engine move "takes `xhci_hlpr` and `xhci_msi` out of the core's candidate copy"). `xhci_hlpr.h` includes `<ntddk.h>`; no other file of the candidate includes either header. rdc-usb-windows takes them by its own arrival from xHCI98 at the same commit, as it holds the other seven, in its own record.
- **Stays in `candidate/xhci98` until Phase 5:** `cm/`, `net/`, their suites and fakes in `test/`, and `xhci_compat.h`, which the fifteen files of `cm/` include (`#include "../xhci_compat.h"`). Task 4.2's "`candidate/xhci98/` empty when the last file has moved" is read as the xHCI files: the folder empties when Phase 5 moves the connection manager (tasks 5.2 to 5.5), with `ARRIVAL.tsv` and its `README.md`.
- **To `src/common`: nothing of xHCI98's by this record.** What the xHCI core shares with the others there already (`rdcukept.c`, which record 0039's commit 2 links) stays; task 4.2's "and `src/common`" is met by those later records.

## 4. The order of the moves (task 4.2; question 285)

Each step is a commit pair, this repository then rdc-usb-windows pinning it (`src/wdm/core.commit`), each buildable on its own and checked as section 9 says. A file moves with `git mv`, its content unchanged in the move's commit but for the edits the step names. **The rule for a file's step:** a file moves only when no open branch edits it, and only with every file it includes already in `src/xhci` or `src/include` after the step (nothing under `src/` includes a file of `candidate/`); a file of the candidate may include one of `src/xhci` by the builds' include path, as it includes `rdcutypes.h` now. The lists below are read at `48c434c` with the two open branches as section 1 gives them, and each step reads them again before it is built.

**Step 0, the tools, no file moved, no code changed.** In this repository: `scripts/arrival/src-xhci98.json`, the second plan (section 5), with no file yet; `strip_compare.py` run over both plans by `scripts/build.ps1`; the plan's written-new list (section 5) with a self-test case; the suites' path rule changed so that a suite includes by bare name (section 8); the include paths of `run-host-tests.cmd`, `scripts/test-usb.ps1` and the compile-alone runs gaining `src\xhci` after the candidate's folder; the rule check's include rule (question 287, section 7). In rdc-usb-windows, by its own record: one staging of the core's files that every build taking them uses, the driver's (`build-wdm.ps1`), the EHCI driver's (`build-ehci.ps1`) and the programs' (`build-programs.psm1`, for `build-installer.ps1` and `build-tree.ps1`): `-CoreDir` the core's root, the staging taking `src\xhci`, then `candidate\xhci98`, then `src\include` (`rdcutypes.h`), flat, a file found in two places a stop, `cm\` staged as now. Without it step 3 breaks the programs' build (`xhci_compat.h` includes `xhci_types.h`, which the programs' staging, reading only the candidate's top level and `rdcutypes.h`, does not take) and step 4 takes away two of their inputs (`xhci_psw.c`, `xhci_pirq.c`). Touches `scripts/test-usb.ps1`, which both open branches edit (different lines); may be built now.

**Step 1, the Windows-meaning files leave.** `xhci_msi.*`, `xhci_hlpr.*` and `test/test_msi.c` deleted here, their rows out of `ARRIVAL.tsv` and the plan, the runner's line for `test_msi` out (an entry of `permitted-adapt.json`); rdc-usb-windows takes them in the same pair. No open branch edits them; may be built after step 0.

**Step 2, the lock word.** `KIRQL` and `PKIRQL` become `XHCI_LOCK_WORD` and `XHCI_LOCK_WORD *` in every use (49 in 11 files: `xhci_cmd.c`, `xhci_ctltimers.c`, `xhci_devev.c`, `xhci_evt.c`, `xhci_init.c`, `xhci_quirkctl.c`, `xhci_reset.c`, `xhci_retryctl.c`, `xhci_staging.c`, `xhci_xferio.c`, and `xhci_hw.h`'s two declarations), `XHCI_LOCK_WORD` defined in `xhci_compat.h` for now and `KIRQL` and `PKIRQL` removed from it (section 6.3). With them the suites' uses, which the removal would otherwise break: `test/test_cmd.c` line 277 (`KIRQL irql;`, an entry of `permitted-adapt.json`) and `tests/host/test_xhci_dmakeep.c` lines 111 and 119 (its stand-ins for the lock pair, `PKIRQL` and `KIRQL`, this repository's own test, edited directly). Every change to an arrived file an entry of `permitted-adapt.json`, to a moved one an edit of `hcd-ranges.json`. **Waits** for `wt/move-4b`'s slice 1 and `wt/move-8`'s open commit to be merged, since it edits `xhci_xferio.c`, `xhci_cmd.c`, `xhci_init.c`, `xhci_staging.c`, `xhci_devev.c` and the range map; each open branch takes it by merging `dev` before its next commit, and a `KIRQL` a branch writes afterwards is found by the compile (the name no longer exists) and by the rule check once its file is in `src/`.

**Step 3, the types header and the headers.** `src/xhci/xhci_types.h` written new (section 6); every `#include "xhci_compat.h"` of an xHCI file (33 headers and two C files, `xhci_log.c` and `xhci_quirk.c`, once step 1 has taken `xhci_msi.h` and `xhci_hlpr.h`) becomes `#include "xhci_types.h"`; `xhci_compat.h` reduced to the connection manager's header over it (section 6.2). Then the 41 headers that reach no file an open branch edits move: `rdcu_streams.h`, `xhci.h`, `xhci_bot.h`, `xhci_cntrace.h`, `xhci_counters.h`, `xhci_dbg.h`, `xhci_desc.h`, `xhci_devcall.h`, `xhci_enum.h`, `xhci_func.h`, `xhci_hub.h`, `xhci_hw.h`, `xhci_inj.h`, `xhci_link.h`, `xhci_list.h`, `xhci_log.h`, `xhci_own.h`, `xhci_pipe.h`, `xhci_pirq.h`, `xhci_poll.h`, `xhci_probe.h`, `xhci_psw.h`, `xhci_quirk.h`, `xhci_regsrc.h`, `xhci_retry.h`, `xhci_retryctl.h`, `xhci_sshub.h`, `xhci_stage.h`, `xhci_stream.h`, `xhci_strict.h`, `xhci_strictchk.h`, `xhci_susp.h`, `xhci_timers.h`, `xhci_tol.h`, `xhci_topo.h`, `xhci_usbport.h`, `xhci_whyrec.h`, `xhci_xfer.h`, `xhci_xpipe.h`, `xhci_xport.h`, `xhci_xstat.h`. RDCUQUAL's build copies `xhci_pirq.h` and `xhci_types.h` from `src/xhci` (two entries of `permitted-adapt-rdcuqual.json` and an edit of `build-rdcuqual.ps1`). After step 2.

(Built so, with two things the list above leaves out: `test/test_log.c` and `test/test_quirk.c` include `xhci_types.h` too, and `tests/compile/xhci_alone.c` builds the headers on the four kits, question 293; RDCUQUAL's include of `xhci_pirq.h` and its makefile's prerequisites follow by path rules of its plan.)

**Step 4, the C files that reach no open branch's file.** 38: `xhci_bot.c`, `xhci_caps.c`, `xhci_cntrace.c`, `xhci_ctx.c`, `xhci_dbg.c`, `xhci_desc.c`, `xhci_devcall.c`, `xhci_enum.c`, `xhci_func.c`, `xhci_hub.c`, `xhci_inj.c`, `xhci_link.c`, `xhci_log.c`, `xhci_mem.c`, `xhci_own.c`, `xhci_pipe.c`, `xhci_pirq.c`, `xhci_poll.c`, `xhci_port.c`, `xhci_psw.c`, `xhci_quirk.c`, `xhci_retry.c`, `xhci_retryctl.c`, `xhci_ring.c`, `xhci_snap.c`, `xhci_sshub.c`, `xhci_stage.c`, `xhci_stream.c`, `xhci_strict.c`, `xhci_strictchk.c`, `xhci_susp.c`, `xhci_tol.c`, `xhci_topo.c`, `xhci_whyrec.c`, `xhci_xfer.c`, `xhci_xpipe.c`, `xhci_xport.c`, `xhci_xstat.c`. `tests/host/test_xhci_dmakeep.c` follows `xhci_stage.c`'s path. RDCUQUAL's build copies `xhci_pirq.c` from `src/xhci`. After step 3. (Built so; the files are units of `scripts/build-usb.ps1`, question 294, and RDCUQUAL's plan names `src/xhci` in its path rules.)

**Step 5, the rest, after the executor's move.** The 24 files the open branches edit or that include one: `xhci_core.c`, `xhci_core.h`, `xhci_rec.h`, `xhci_xferio.c`, `xhci_xferio.h`, `xhci_staging.c`, `xhci_staging.h`, `xhci_devev.c`, `xhci_devev.h`, `xhci_ctltimers.c`, `xhci_ctltimers.h`, `xhci_suspedge.c`, `xhci_suspedge.h`, `xhci_reset.c`, `xhci_reset.h`, `xhci_quirkctl.c`, `xhci_quirkctl.h`, `xhci_init.c`, `xhci_cmd.c`, `xhci_timers.c`, `xhci_cmdtimer.c`, `hcd_svc.h`, and `xhci_evt.c` and `xhci_pci.c` (they include `hcd_svc.h`); with `xhci_ctl.c` and `xhci_ctl.h` from record 0039. **Waits** for `wt/move-8` (record 0039's commits 2 to 5) and `wt/move-4b` (record 0047's slices 1 to 5) to be merged. Record 0047's slices 6 to 8 are then written against `src/xhci`. `tests/host/test_xhci_timers.c` follows `xhci_timers.c`'s path. (Built so, after record 0047's slices 6 to 8, which were built in the candidate before it; the tests of `tests/host` that include or link one of the files follow; question 294.)

**Step 6, the xHCI suites.** The 35 xHCI suite files left after step 1, `test_harness.h`, `hub_port_vectors.h` and the runner move to `tests/xhci98` (section 8). After step 5. (Built with record 0051's step 3, so every file of `candidate/xhci98/test` moves at once, `test_list.c` among them; held by a third plan, `scripts/arrival/tests-xhci98.json`, question 520, its text rules making the runner's paths, question 521.)

**Step 7, the interim names** (question 288). The interim names that records 0034 and 0039 tie to task 4.2 take their contract names in a commit pair of their own: `XhciCtlStart`, `XhciCtlStop`, `XhciCtlClose`, `XhciCtlRelease` to `RdcuCtlStart` and the rest, `XhciTimersRun` to `RdcuCtlDeferred`, `HcdSvcCtlStep` to `RdcuSvcCtlStep` (record 0039, section 8), each an adaptation with this record, rdc-usb-windows's callers with it. After step 5. Kept out of the moves so that every move's commit is a pure move, checked by unchanged hashes (section 9).

(Not built: question 530, section 12. As written it does not compile against `rdcuhost.h` for `XhciCtlStart` and `XhciTimersRun`, and record 0056's question 487, agreed after this record, gives the contract's entry names to a front in `src/common` whose table holds the xHCI core's `XhciCtl*`. `HcdSvcCtlStep` needs nothing: no code has it, `xhci_ctl.c` calls `RdcuSvcCtlStep` since record 0039's code.)

## 5. How the arrival maps follow each move (question 281)

- **A second plan:** `scripts/arrival/src-xhci98.json`, in the form of `candidate-xhci98.json` and of WINUSB 1.4's `scripts/arrival-usbnt/src-usbnt.json`: `dest` `src`, manifest `src/ARRIVAL-xhci98.tsv` (the columns of `ARRIVAL.tsv`), the same `source_commit`, the same `permitted_differences`, `permitted_adaptations` and `range_maps`, its files each with `dest` `xhci/<name>`, no path rule but the suites' (section 8), and a list `written_new` of the files the plan's folders hold that come from no source (`src/xhci/xhci_types.h`), each with its record; `strip_compare.py` accepts a listed file and fails one that is listed and absent or present and unlisted (self-test cases).
- **In a move's commit,** for each file moved: its entry leaves `candidate-xhci98.json`'s `files` and enters `src-xhci98.json`'s; its row leaves `ARRIVAL.tsv` and enters `src/ARRIVAL-xhci98.tsv` with `file_here` the new path, `sha256_here` the same (a pure move), and the design-record column gaining "moved to src/xhci by record 0048, step N"; every entry and region of `permitted-differences.json` and `permitted-adapt.json` whose `file` names it takes the new path (its pins, the SHA-1 of the source's lines, do not change); every `dest` of `hcd-ranges.json` (ranges, edits, `new_files`) that names it takes the new path. A file made from ranges has no row; its `dest` entries are its whole map.
- **`apply_renames.py --plan`** makes each plan's files again, and `--check-map` is unchanged. `ranges.py check` is unchanged (it reads `dest` as given). The checks' summary lines count each plan apart.
- **Why not the alternatives.** One plan whose `dest` is the repository's root with a `dest` per file would keep the candidate's manifest (`candidate/xhci98/ARRIVAL.tsv`) naming files under `src/` and leave that folder's manifest behind when it empties; copies under `src/` with the candidate kept as the comparison base, as WINUSB 1.4's are (record 0008, question 9), break "There is one copy" (`AGENTS.md`).
- **rdc-usb-windows** reads `hcd-ranges.json` for its own comparison (`arrival.py check --core`) by its sources, not by the core's paths; only the reasons of its lists that name `candidate/xhci98` are reworded, in its record.

## 6. The types header (task 4.3; questions 282 to 284)

### 6.1 `src/xhci/xhci_types.h`

Written new here, with this repository's copyright line, and two definitions carried from xHCI98's `xhci_compat.h` (section 10). It includes `rdcutypes.h` and gives what the xHCI files use beyond it, read by counting each name in code (comments left out) across the top-level files but `xhci_compat.h` and `xhci_usbport.h`:

| Name | Uses | Given |
|---|---|---|
| `ULONG_PTR` | 23 in 5 files (`xhci.h`, `xhci_dbg.h`, `xhci_list.h`, `xhci_mem.c`; `xhci_hlpr.h` leaves) and in `xhci_usbport.h` | where `_NTDEF_` is not defined, as now |
| `PUSHORT` | 3 in `xhci_pirq.h`, `xhci_psw.h` | the same |
| `WCHAR` | 8 in `xhci_func.c`, `xhci_func.h` | not given: in `rdcutypes.h` since record 0051, step 1 |
| `NTAPI` | `xhci_usbport.h` only (section 6.4) | the same |
| `UNREFERENCED_PARAMETER` | 23 in 6 files | where not defined, as now |
| `XHCI_LOCK_WORD` | the controller lock's 49 uses and two declarations (section 6.3) | always: `#define XHCI_LOCK_WORD UCHAR` (question 292, raised building step 2; first written here as a typedef, which changed one of rdc-usb-windows's images) |
| `XHCI_C_ASSERT` | 91 in 17 files | carried |
| `XHCI_FIELD_OFFSET` | 11 in `xhci_core.h`, `xhci_snap.c` | carried |
| `PCHAR` | two typedefs of `xhci_usbport.h` (found building step 3; the count below leaves that header out) | where `_NTDEF_` is not defined, as now |

Not given, since no xHCI file uses them in code: `PWSTR`, `PCWSTR`, `IN`, `OUT`, `KSPIN_LOCK` (gone with record 0032), `KIRQL` and `PKIRQL` (section 6.3). The guards are the kit's own macros (`_NTDEF_`), not names the rule check lists, so a Windows host file that includes `<ntddk.h>` first (rdc-usb-windows's `rdcu_hcd.h`, record 0031, section 3, item 4) keeps the kit's types and the core's give way. The header's first job in `xhci_compat.h` (undoing the Windows 2000 kit's `ExAllocatePool` rewrite) is the host's already (`rdcu_hcd.h`, record 0031) and is not carried.

### 6.2 `xhci_compat.h` after step 3

It stays in `candidate/xhci98` as the header of the files over it that stay until Phase 5 (`cm/` and its suites): it includes `xhci_types.h` (a candidate file may reach `src/xhci` by the include path) and gives only what those use beyond it, `PCWSTR` (in `rdcutypes.h` since record 0051, step 1), `IN` and `OUT`, under its present guards; every other definition leaves it, each a region of `permitted-adapt.json`, so that no name is defined in two files. Nothing under `src/` includes it. Where the connection manager's types go when tier A and P move to `src/usb4`, which may not include a header of `src/xhci`, is Phase 5's question (task 5.2); the likely answer, the scalar NT names into `rdcutypes.h` under question 17, is not taken here.

### 6.3 The controller lock's word (question 283)

`XhciControllerLockAcquire(ext, &oldIrql)` and `XhciControllerLockRelease(ext, oldIrql)` keep their form (record 0030, section 8: the token is kept in the core's state; the caller's word is written 0 at the acquire and not read at the release). Their parameter and every caller's local become `XHCI_LOCK_WORD`, the core's own name, a `UCHAR` as `KIRQL` is in both kits (a macro for it, question 292). rdc-usb-windows's callers, which declare `KIRQL` locals and pass `&oldIrql` (some hundreds of sites, record 0030, section 8), are unchanged: both are `unsigned char` there, so the pointer types are the same type and no warning arises. No generated code changes: the type is the same.

The alternatives: the parameter removed from the pair, every caller in both repositories edited (the end form, the largest edit, and the host's half of it touches every function of `src/wdm` that takes the lock); or every caller given an `RDCU_TOKEN` local (record 0030's option (b)). Either can follow later, when the host's callers move into the core (tasks 4.4 and 4.5) and there are few left.

### 6.4 `NTAPI` and `xhci_usbport.h` (question 284)

`xhci_usbport.h` (1,217 lines) gives the layouts of the miniport interface, included by 15 of the candidate's files for its descriptor and endpoint layouts; its 53 function-pointer typedefs carry `NTAPI` (the calling convention of the layout described, `__stdcall`), and no code calls through them (each named only where declared, and `USBPORT_REGISTRATION_PACKET` only in `test_packet` and `test_membuf`, which assert its size). It moves to `src/xhci` as a header of layouts, and `xhci_types.h` gives `NTAPI` where no kit header has. `NTAPI` is not a name the rule check lists, and declaring a layout calls nothing. Retyping the 53 typedefs to a core name, or sending the header to rdc-usb-windows, would edit 15 includes or 53 lines for no change of what the core does.

## 7. A controller folder's include of `src/common` (question 287)

The rule check lets a file of `src/` include, by bare name, only a file of its own folder or of `src/include`. Record 0039's commit 2 makes the xHCI core call `src/common/rdcukept.c` through `rdcukept.h`, which is in `src/common`: once those files are in `src/xhci` (step 5), that include is a fault. The decided form: the rule check also lets a file of a controller folder include a header of `src/common`; a file of `src/common` still includes only its own folder's and `src/include`'s (it may not include a controller's header), and no controller folder another's. The builds' include path gains `src/common` after the controller's folder (it has it already in `scripts/test-usb.ps1`). `check-rules.py`'s self-test gains a case each way: a controller including a header of `src/common` passes; `src/common` including a controller's header fails. Built in step 0.

The alternatives: `rdcukept.h` moved to `src/include` (a change of the contract's folder, with rdc-usb-windows updated, for a header the host never includes); or its declarations repeated in the core (two copies of one declaration).

## 8. The suites (question 286)

The suites include the files they test by `"../<name>"` (the arrival's path rule turned `"../src/"` into `"../"`), so a file's move breaks every suite that includes it. From step 0 the rule turns `"../src/"` into `""`: a suite includes `"xhci.h"` and `"xhci_cmd.c"` by bare name and the runner passes the folders (`src\xhci`, `candidate\xhci98`, `src\include`, `src\common`); `"../src/cm/"` becomes `"cm/"` likewise, found under `candidate\xhci98`. Each line so changed is the path rule's, not an adaptation. The suites then build wherever each file is, and move in step 6 to `tests/xhci98` (the folder name proposed) with `test_harness.h`, `hub_port_vectors.h` and `run-host-tests.cmd`. The connection manager's 21 suites and fakes stay in `candidate/xhci98/test` until Phase 5, reaching `test_harness.h` by the include path; the runner keeps their legs, its paths naming `candidate\xhci98\test`. `scripts/test-usb.ps1`'s entries follow each file's path in the step that moves it.

## 9. How each step is tested (question 289)

At every step, in this repository: `strip_compare.py --self-test` and both plans; `apply_renames.py --check-map`; `ranges.py --self-test` and `check --map scripts/arrival/hcd-ranges.json`; `find_citations.py` over the moved files; `check-rules.py` and its self-test, over `src/` with the moved files (from step 3, the first files under `src/xhci`); the text check; every xHCI file compiled alone at `/W3 /WX /Za` with no kit header, as a host unit and with the test build's and the debug build's defines, wherever it lies; the candidate's suites by their runner (MSVC 6.0 and WDK 7.1's amd64 compiler), today 58 suites with 0 failures, the count that runs after each step recorded (fewer by `test_msi`'s runs after step 1); `scripts/test-usb.ps1` with MSVC 6.0 and Open Watcom 2. At steps 3 and 4, RDCUQUAL's build and its suites with Open Watcom. In rdc-usb-windows: the pin moved, `arrival.py check --core` at the pin and its self-test, the four images built with the core's worktree, each image's imports and size against the image before, the installer's and the Tree's builds (`build-installer.ps1`, `build-tree.ps1`, over the shared staging) and their host suites, the EHCI driver's build (`build-ehci.ps1`), and **each image's code and data sections compared byte for byte with the build before the step**.

| Step | What changes in code | Reading |
|---|---|---|
| 0 | nothing (tools, include paths, the suites' include spelling) | none; the images' sections the same |
| 1 | nothing in the core's images (the helper and the message-signalled interrupt files built from rdc-usb-windows's copy, the same text at the same commit) | none if the sections are the same |
| 2 | a type's name, the same type | none if the sections are the same |
| 3 | an include and a header's guards, the same types | none if the sections are the same |
| 4 | none (moves) | none if the sections are the same |
| 5 | none (moves) | one Windows 98 SE emulator reading after it, single: start, a stick's arrival and copies, the unplug, as record 0030's |
| 6 | none (suites) | none |
| 7 | names only; not built (question 530) | one Windows 98 SE emulator reading, single; none under question 530, (a) |

A step whose sections differ from the build before is not a pure step: it stops, the difference is read, and the step gets a guest reading. The QEMU harness (`tests/harness`) builds WINUSB 1.4's cores and the interim xHCI core, not this one, so it gives no reading here; it is run at step 5 only to show that `src/xhci-interim` and the shared layer still build beside `src/xhci`. No mutant applies to a move; the self-tests of the changed checks (the second plan, the written-new list, the widened include rule) each plant the fault they refuse. The readings are recorded in rdc-usb-windows's `docs/testing/`, the checks in this repository's.

## 10. The provenance rows

`docs/legal-provenance.md`, "Code that has arrived", in the commit of each step:

| Step | Row | Change |
|---|---|---|
| 0 | a new row, `src/xhci/*`, "one row each in `src/ARRIVAL-xhci98.tsv`" | written with no file, its source, commit and licence those of the candidate's row; `README.md`'s paragraph on the candidate's manifest says the rows move between the two manifests |
| 1 | `candidate/xhci98/*`, 116 files | the count less the five files; the row says they went to rdc-usb-windows, which records them (a file that went to another RDC repository is recorded there) |
| 3 | the new row; `candidate/xhci98/*` | counts follow the 41 headers; a row for `src/xhci/xhci_types.h`: written new here, with xHCI98's `XHCI_C_ASSERT` and `XHCI_FIELD_OFFSET` from `src/xhci_compat.h` at `044021d0178de83f8c6b0818bc3aa1ecc10cc2f5`, GPL-2.0-or-later as quoted under "The sources", no notice in the source; the rows of the moved range files (`xhci_strictchk.h`, `xhci_whyrec.h`, `xhci_cntrace.h`, `xhci_retryctl.h`, `xhci_devcall.h`, `xhci_list.h`, `xhci_timers.h`) name their new paths |
| 4 | the same rows | counts follow the 38 C files; the range files' rows (`xhci_strictchk.c`, `xhci_whyrec.c`, `xhci_cntrace.c`, `xhci_retryctl.c`, `xhci_devcall.c`) name their new paths |
| 5 | the same, and the rows of `xhci_core`, `xhci_rec.h`, `xhci_reset`, `xhci_devev`, `xhci_suspedge`, `xhci_staging`, `xhci_xferio`, `xhci_quirkctl`, `xhci_cmdtimer` | new paths; the candidate's row then holds only the connection manager's files, `xhci_compat.h` and their suites |
| 6 | the suites' rows | new paths under `tests/xhci98` |

Each moved file keeps its notices: none of xHCI98's carries one (`ARRIVAL.tsv`, "notices_in_source"); the head comments of the range files that say where they came from are kept.

## 11. What stays

Every line of code but those the steps name: no value, bound, order, setting, log line or layout changes; the contract does not change (no line of `src/include`). The candidate's adaptations (`permitted-adapt.json`) stay pinned as they are and only their paths follow. The interim seam between the core and rdc-usb-windows stays as records 0034, 0039 and 0047 leave it. The connection manager's files and their place stay Phase 5's.

## 12. Questions for the maintainers

**Question 280: where each file goes.**
- (a) Every xHCI file of the candidate to `src/xhci`, the twelve of record 0005, section 7 among them (`xhci_desc` and `xhci_log` until their comparison records); `xhci_msi` and `xhci_hlpr` with `test_msi` to rdc-usb-windows by question 6; nothing of xHCI98's to `src/common` here; `cm/`, `net/` and `xhci_compat.h` left for Phase 5 (recommended: in `src/common` either of the two would include a header of `src/xhci`; question 20 keeps the five pieces here).
- (b) `xhci_desc` and `xhci_log` into `src/common` now, their xHCI headers into `src/include`.
- (c) `xhci_msi` and `xhci_hlpr` left in the candidate, marked unused.

**Question 281: how the arrival maps follow a move.**
- (a) A second plan and manifest for `src` (`src-xhci98.json`, `src/ARRIVAL-xhci98.tsv`), each file's entry and row moved between them in its move's commit, the permitted lists' and the range map's paths following (recommended: WINUSB 1.4's form for `src`, one copy, each manifest naming files of its own tree).
- (b) One plan with its `dest` at the root and a `dest` per file.
- (c) Copies under `src/`, the candidate kept until the end.

**Question 282: the types header.**
- (a) `src/xhci/xhci_types.h` written new, the names the xHCI files use (section 6.1); `xhci_compat.h` left in the candidate over it for `cm/`, holding only `PCWSTR`, `IN` and `OUT` (recommended: no name defined twice; the connection manager's types are Phase 5's).
- (b) `xhci_compat.h` moved and renamed, the fifteen includes of `cm/` edited to a header of their own.
- (c) The extra names put in `src/include/rdcutypes.h` and `xhci_compat.h` removed.

**Question 283: the controller lock's `KIRQL` placeholder.**
- (a) `XHCI_LOCK_WORD`, a `UCHAR`, in its 49 uses and two declarations, rdc-usb-windows's callers unchanged (recommended: no code changes, no host edit).
- (b) The parameter removed from the pair, every caller in both repositories edited.
- (c) Every caller given an `RDCU_TOKEN` local.

**Question 284: `NTAPI` and `xhci_usbport.h`.**
- (a) The header moves to `src/xhci` as a header of layouts, `NTAPI` given by `xhci_types.h` where no kit header has (recommended: nothing calls through the typedefs).
- (b) The 53 typedefs retyped to a core name.
- (c) The header to rdc-usb-windows.

**Question 285: the order of the moves.**
- (a) Section 4's steps 0 to 7, a file moving only when no open branch edits it and with its includes already in `src/`; step 0 including rdc-usb-windows's one staging of the core's files for the driver's, the EHCI driver's and the programs' builds (recommended: every step buildable and pure in both repositories; the executor's move goes on beside it).
- (b) One move of every file after the executor's move ends.
- (c) Every file now, the open branches merging the moves.

**Question 286: the suites.**
- (a) Bare-name includes from step 0, the runner passing the folders; the xHCI suites to `tests/xhci98` in step 6, the connection manager's left with it (recommended: no suite edited at each move).
- (b) Each suite's includes edited in the step that moves what it includes.

**Question 287: a controller folder's include of a header of `src/common`.**
- (a) The rule check widened: a controller's file may include a header of `src/common` by bare name; `src/common` still includes no controller's header (recommended: `src/common` is what controllers share).
- (b) `rdcukept.h` moved to `src/include`.
- (c) Its declarations repeated in the core.

**Question 288: the interim names at the move.**
- (a) Renamed in a step of their own after the last move (recommended: every move's commit stays a pure move, checked by unchanged hashes).
- (b) Renamed in the commit that moves each file.

**Question 289: the tests and readings of each step.**
- (a) Section 9: the checks of both repositories at every step, rdc-usb-windows's installer, Tree and EHCI builds and their suites among them, the images' sections compared byte for byte with the build before, a guest reading only where code changed or a section differs, one Windows 98 SE emulator reading after step 5 and one after step 7 (recommended).
- (b) A Windows 98 SE reading after every step.

**Question 530: step 7's names against the contract's declarations and record 0056's front** (raised building step 7; an independent review agreeing). What was read at `46435a5`:

- `xhci_core.h` includes `rdcuhost.h`, which declares the five contract entries. The renamed files do not compile: `XhciCtlStart(hc, res)` takes two parameters where `RdcuCtlStart(ctl, start, started)` takes three, and its bodies read the settings from the extension, which `RDCU_START` will carry once the settings move (`xhci_ctl.h`, at `XhciCtlStartReset`); `XhciTimersRun(t)` takes the timer table where `RdcuCtlDeferred(ctl)` takes the controller; `XhciCtlStop`, `XhciCtlClose` and `XhciCtlRelease` take `PXHCI_CORE` where the contract has `RDCU_CTL *`, and compile with the structure's tag made `RdcuCtl`.
- `XhciTimersRun` is a part of `RdcuCtlDeferred`, not its whole: the contract's entry also drains events and retires transfers, which is the core's part of the host's interrupt DPC until it moves.
- Record 0056, section 6.1, G-b (question 487, (a)): an image may link several cores and an entry is one link-time name, so one front in `src/common` defines `RdcuCtl*` and dispatches on a table held first in `RDCU_CTL`; "the xHCI core's `XhciCtl*` become members of its table". The front is its step 4's record and is not built. A core that defines `RdcuCtlStop` itself is a second definition beside that front, and in `scripts/build-usb.ps1`'s one link.

The choices:
- (a) Step 7 builds nothing: `XhciCtlStart`, `XhciCtlStop`, `XhciCtlClose` and `XhciCtlRelease` keep their names, which are the names record 0056's table takes; `XhciTimersRun` keeps its name as the timers' part of the deferred entry; `HcdSvcCtlStep` is already `RdcuSvcCtlStep`. The contract's entries come to `src/xhci` with the front and with tasks 4.4 and 4.6, with the signatures the contract then has, and the Windows 98 SE reading of section 9's step 7 is taken with that code (recommended: the later, agreed decision is kept, nothing is renamed twice, and no entry has a contract name without the contract's meaning). Question 288's answer is replaced so far as it names the five.
- (b) `XhciCtlStop`, `XhciCtlClose` and `XhciCtlRelease` renamed now, with the structure's tag made `RdcuCtl`, the other two left; undone when the front comes.
- (c) All five renamed, `rdcuhost.h`'s declarations changed or hidden from the xHCI core: a contract name with another signature, or a change of the contract.
