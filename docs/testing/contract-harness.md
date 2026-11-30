# The harness on the host contract (design record 0056, step 8)

Design record 0056, section 7, step 8 (roadmap tasks 2.4 and 2.5; questions 1272 to 1279): the harness on the contract, its seam build kept. `tests/harness/cthost.c` and `cttclass.c` (with `cthost.h`) are a host of `rdcuhost.h` and its test class, built with `RDCU_ON_CONTRACT` into images of their own; `run_harness.py` runs nineteen configurations named `-ct` on them. Nothing of `src/` changed.

Every reading below is an emulator reading, in QEMU 11.1.0 for Windows, TCG, the kernels built with WSL's GCC and GNU ld; each configuration read once (single).

## The seam build's objects

`scripts/objcompare.py --base-rev dev`, the four kits given to its `build-usb.ps1` runs by environment: against the parent, `5ebca1e`, `93 units, 4 kits (nt4 w2k wdk71 ow): 372 objects the same, 0 differences`; after `dev` was merged in, against `7ebfbb6`, `95 units, 4 kits (nt4 w2k wdk71 ow): 380 objects the same, 0 differences`. Same, as section 7 asks.

## Every configuration in one run

`run_harness.py` with no `--only` (the `ctl-` configurations left out, no QEMU with their device being given), on the tree with `dev` merged in: 59 configurations, 3,317 checks, 0 failed, 41 not read.

- The seam's 40 configurations (the hot plug's two of record 0059 among them): 2,197 checks, 2,179 pass, 0 failed, 18 not read, the rows each such configuration states it does not read (QEMU's refusals, its abort at a hub's removal on a UHCI companion, the 64 KB write with no budget, and the like).
- The nineteen contract twins (`uhci`, `uhci-only-image`, `ohci`, `ohci-only-image`, `ehci-uhci`, `ehci-uhci-uhci-only-image`, `ehci-ohci`, `ehci`, `ehci-only-image`, `ohci-parts`, `ohci-out-unlimited`, `uhci-irq`, `ohci-irq`, `ehci-irq`, `ehci-uhci-irq`, `ehci-ohci-irq`, `ehci-sleep`, `ehci-uhci-sleep` and `ehci-ohci-sleep`, each with `-ct`): 1,120 checks, 1,097 pass, 0 failed, 23 not read. Of the 23, twelve are the rows the seam's configurations of the same machines do not read either (QEMU's refusals and abort, a device QEMU shows no companion, the emulator's limit on the 64 KB write) and eleven the control transfer of a hub, which the contract never presents (question 1161).

What the twins read besides the seam's checks: the host's steps at each start in order (`RDCU_STEP_BEFORE_RESET`, then `RDCU_STEP_BEFORE_ENABLE`); a function left out of an image refused by `RdcuCtlCreate` with `RDCU_E_NOT_SUPPLIED` (-11); at the end, every controller stopped by `tstop` in the contract's order, its halt proven, the steps 1, 2 and 3, one `RdcuSvcKeptDone`, no transfer kept; in `ohci-out-unlimited-ct` the one failure notice of the controller QEMU stopped; in the sleep twins `RdcuCtlResume`'s `RDCU_E_LOST` (-16) after each lost state, the resume's steps 1, 2 and 3 and the release's one notice before the start again; no line of a breach of the contract seen by the host (a wait with a controller lock held, an unlock with none held, a wait or a work entry inside a deferred run, a kick, wake or deadline after the close).

Logs and `results.json`: the run's work folder (not tracked).

## Record 0049's planted faults on the interrupt twins

The five interrupt twins with each planted fault (section 9, step 8's row), read before and again after the review's fixes and the merge of `dev`, the same counts each time:

| Fault | Checks | Failed |
|---|---|---|
| `--plant-irq masked` (every line left masked) | 193 | 72; each of the five configurations fails |
| `--plant-irq noack` (no core asked) | 193 | 72; each of the five configurations fails |

## Altered copies of the host

Each a scratch copy of `src/` and `tests/harness/` with one change to `cthost.c` or `cttclass.c`, run on the configurations named; caught means the run failed. Made on the branch before `dev` was merged in and before an independent review's fixes to the host (the handler connected from the step before the enable, a resume that failed stopped, the stop's work entry to idle, a sleep cancelled at its end, the timer lock); they were not run again after those.

| Copy | Configurations | Result |
|---|---|---|
| an event wait that runs no deferred entry | `uhci-ct` | caught: no `harness: ready` |
| a kick that asks nothing | `ehci-irq-ct` | caught, 8 checks failed |
| the step before the enable not recorded | `uhci-ct` | caught, 2 checks failed |
| a lock never let go | `ohci-ct` | caught: a wait with the controller lock held |
| no `RdcuCtlStop` at `tstop` | `uhci-ct` | caught |
| a companion's work entry called while its EHCI sleeps | `ehci-uhci-sleep-ct` | caught, 4 checks failed |
| no start after a lost state | `ehci-sleep-ct` | caught, 26 checks failed |
| a transfer not split at `MaxTransfer` | `uhci-ct` | caught: the 64 KB write refused (-7) |
| no pipe closed at an absence | `ehci-ct` | caught: the accounting |
| the request form of the cancel, not waited | `ohci-parts-ct` | caught, 2 checks failed |
| a sleep that runs no deferred entry | `uhci-ct` | not caught |
| a sleep a quarter as long | `uhci-ct`, `ehci-uhci-ct` | not caught |
| a deferred run at every poll point of a live controller, counted as skipped | `ohci-irq-ct` | not caught |

Not caught: QEMU's devices answer at once, so no reading depends on a sleep's length or on a deferred run inside it (the event waits still run it); and the last changes the counts its own check reads, a timer poll that the record 0049 checks cannot tell from a skipped poll point when the host counts it so.

## The contract's host suites

The suites the twins rest on (record 0056, steps 5 to 7), built from this tree with `RDCU_ON_CONTRACT` with GCC (32-bit, WSL), MSVC 6.0 and Open Watcom 2: `test_fakehost` 2,463 checks, `test_front` 109, `test_ctlcommon` 360, `test_ctdev` 376, `test_ohci_ct` 241, `test_ohci_ctm` 228, `test_uhci_ct` 346, `test_ehci_ct` 552; 0 failures with each compiler, before `dev` was merged in; after it, with GCC, the same counts but `test_fakehost`'s 2,578, 0 failures. They test nothing this branch changed.

## Checks

On the tree with `dev` merged in: `scripts/check-text.ps1`, 698 files, ASCII with CRLF endings; `scripts/check-lists.ps1`, the two fragments of `fragments/step8` each gather, 77 ticked tasks, every summary sentence agrees.
