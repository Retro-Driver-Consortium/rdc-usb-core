# One controller added, started, stopped and removed on the interim seam

What was run for design record 0041 (roadmap task 3.27; questions 157 to 164, each its option (a), 164 as revised), on branch `wt/ctlcode`, from `dev` at `5bb3de5`. Host tests are model readings on the build host. The fixes made after the review of the code (questions 202 and 203) and the harness's configurations are in the last sections. No guest was run.

## What was built

- `src/include/usbnt.h`: `UsbAddController(Bus, Dev, Fn, &Hc)`, `UsbStartController`, `UsbStopController(Hc, Gone)`, `UsbRemoveController` and `UsbInterruptController` declared with their contexts and the order of a host's calls; `UsbReleaseController` unchanged, given its place and context; beside `UsbHcs`, that a free slot is NULL; `USB_HC.Retired` appended after `Priv`.
- `src/common/usbdisc.c`: `ControllerWanted`, the scan's rules (a USB host controller, a type `RdcUsbDisableControllers` leaves on, not an AMD-8111's EHCI, logged as before), shared by the scan and the add; `AddControllerAt` without `Replace`, answering a status and the controller through a pointer, refusing a function a current controller holds (a retired one not counted), taking the lowest free slot or the next, logging a seventeenth, publishing the whole controller under the lock and linking it with its companions both ways (`LinkCompanions`, a retired controller passed over); `AddController` gone; the five entries; `StartType`, `UsbInit`'s companion link and answer, and both loops of `UsbShutdown` skipping NULL slots, the companion link also passing over retired controllers.
- `src/common/usbxfer.c`: `UsbPollAll` and `UsbInterruptAll` skipping NULL slots; `UsbInterruptController`. `src/common/usbenum.c`: `UsbWorkerIteration` skipping NULL slots. No controller core, `HCD_OPS` table, `usbos.h` or `rdcuhost.h` changed.
- `scripts/arrival-usbnt/ranges.json`: 32 edits added, each with its reason and record 0041's section; two edits changed in place, with their reasons extended: the one of record 0020 for the AMD-8111 (now lines 2000 to 2005, the scan's call of `ControllerWanted`) and the one for a register BAR above 4 GB (its refusal answering `USB_ERR_PARAM`). `permitted-src.json` needed no entry: no file it covers changed.
- `src/common/README.md`, `tests/host/README.md`, `scripts/test-usb.ps1`.

Where the record leaves a detail open, the code takes the following, none of which changes what the record says:

- `Hot` is set for a controller added after a start that succeeded (by `UsbInit` or `UsbStartController`); a start that failed does not count.
- `UsbStartController` asks in this order: running (`USB_ERR_BUSY`), kept (`USB_ERR_DMAKEPT`), marked removed (`USB_ERR_NODEV`), private state left (`USB_ERR_BUSY`). Kept comes before the private state, since a retired controller keeps its state and section 6.2 says its start answers `USB_ERR_DMAKEPT`.
- The seventeenth controller's line (section 6.2, "logged") is logged by the shared path, so a scan that finds more than 16 controllers now logs one line for each it cannot take; before, it took none and said nothing.
- `UsbInit`'s own companion link is kept, beside the add's: both set the same links for a scan.
- `UsbRemoveController`'s declaration stands after `UsbHaltController`'s, so that the map's inserts after `usbnt.h` line 325 keep the order of the edit list.
- The duplicate rule is in the shared path, so a `UsbInit` made on a table that is not empty no longer adds a second controller for a function already held. No host in the RDC repositories does that: `rdcuehci.sys` empties the table before its restart.

## The checks

| What | Result |
|---|---|
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the 29 host tests with each, 58 runs, every one exit 0 with 0 build warnings; `test_ctlseam` 0 failures with each; `test_ehci_stop`, `test_irq_uhci` and `test_ohci_done` 0 failures with their new cases; `test_disc` (the scan, with its four ordered traces of every configuration access) unchanged and 0 failures |
| `scripts/build-usb.ps1`, the NT 4.0 DDK, the Windows 2000 DDK, WDK 7.1 and Open Watcom 2 | every unit under `src/` and the seam's checks compiled alone with each, no warning; the link of each toolchain, 30 unresolved names, none outside the seam |
| `arrival.py check`, the three plans (`src-usbnt.json`, `candidate-usbnt.json`, `harness-usbnt.json`) | 7 files, 51,913 code tokens, 203 permitted regions, 0 differences; the other two, 0 differences each |
| `ranges.py check` | 3 files, 52 ranges, 101 edits, 0 failures; `usbxfer.c`, `usbenum.c`, `usbdisc.c` and `usbnt.h` compared, 0 differences |
| `ranges.py --self-test` | 0 failures |
| The rule check | 19 files under `src/`, no fault |
| The text check | 485 files, ASCII with CRLF endings |

## The cases

`tests/host/test_ctlseam.c` includes `usbdisc.c` over a model of configuration space, as `test_disc.c` does, with controller tables of its own (its head comment says what each entry models); `usbxfer.c`, `usbenum.c` and the rest are linked as they are. Its cases follow record 0041, section 9: (1) one at a time, (2) the add's refusals, (3) each walk with a NULL slot, and `UsbInit`'s answer with the NULL slot first, (4) an added controller not started, (5) a slot reused, (6) the removal refused, (7) a kept controller retired, (8) `Gone` for each of the four types and for a controller its poll marked removed, the fence done and refused, (9) the stop's callbacks, (10) companions, (10a) a card put back, in both orders of the adds, (10b) the debug level, (11) the interrupt entry, (12) a start after a stop, (13) `Hot`. Case 14, the scanning hosts unchanged, is every other suite.

Case 8 on the real cores: `test_irq_uhci.c` and `test_ohci_done.c` stop a controller marked removed (with `Gone`, and marked before the stop: by the UHCI core's own poll reading all ones; by the test for OHCI, whose model has no removal) through `UsbStopController`, with a device whose endpoints a class driver of the test closes at the detach: `USB_ERR_DMAKEPT`, both transfers ended and called back, no `UsbDmaFree` at the closes (the UHCI test also no register written), the removal retiring the controller. The second part in `test_ehci_stop.c`: a second controller with a register model of its own, started, stopped, released and removed through the entries while the first runs; no register of the first written by any of them, the first running and polled after.

## The host tests against altered copies

Each altered copy changed one place (two for H and J, a move) in a copy of `src/` and `tests/` outside the repository, built and run with MSVC 6.0; the tree was never altered. "Crashed" is an access violation (exit C0000005h) at the NULL slot, which the build's run counts as a failure.

| | Altered | Result |
|---|---|---|
| A1 | `UsbPollAll` without its NULL check | `test_ctlseam` crashed |
| A2 | `UsbInterruptAll` without its NULL check | crashed |
| A3 | `UsbWorkerIteration` without its NULL check | crashed |
| A4 | `StartType` without its NULL check | crashed |
| A5 | `UsbShutdown`'s detach without its NULL check | crashed |
| A6 | `UsbShutdown`'s stops without their NULL check | crashed |
| A7 | `UsbInit`'s companion link without its NULL check | crashed |
| A8 | `UsbInit`'s answer without its NULL check | crashed (first passed: the case had a running controller before the NULL slot; the sub-case with the NULL slot first was added) |
| A9 | the add's companion link without its NULL check | crashed |
| A10 | `UsbXferRetained` without its NULL check | crashed |
| A11 | the removal's unlinking without its NULL check | crashed |
| B | a removal that frees a kept controller | 24 failures (cases 7, 8, 10a) |
| C | an EHCI's removal that leaves its companions' links | 2 (case 10) |
| D | an add without the AMD-8111's rule (the scan's kept) | 18 (cases 2, 10b) |
| E | a stop without its `UsbPollAll` | 2 (cases 1, 9) |
| F | a start that does not refuse a kept controller | 1 (case 7) |
| G1 | a duplicate rule that counts retired controllers | 2 (case 10a) |
| G2 | an add's companion link that counts retired controllers | 3 (case 10a, both orders) |
| H | a stop that marks a removed controller kept after the core's stop, not before the detach | `test_ctlseam` 10 (case 8, every type), `test_irq_uhci` 2 and `test_ohci_done` 2 (memory given back to the pool at the closes) |
| I | an add that does not read `RdcUsbDebugLevel` | 6 (case 10b) |
| J | a stop that sets `Removed` after the detach | 25 (cases 8, 10a) |
| K | an add that does not read `RdcUsbDisableControllers` | 25 (case 2) |
| L | an add that always takes a new slot | 6 (cases 3, 5) |
| M | a stop that stops the table's first controller, not its own | `test_ctlseam` 24, `test_ehci_stop` 6 (the two-controller case) |
| N | an add that never marks `Hot` | 2 (case 13) |
| O | an interrupt entry that asks every controller | 4 (case 11) |
| P | a start that does not clear `Failed` | 1 (case 12) |
| Q | a removal that does not make the release | 13 (cases 3, 6, 7, 10) |
| R | a removal that does not mark kept a controller whose release refused | 4 (case 7) |
| S | a removal that does not set `Retired` | 16 (cases 7, 8, 10a) |
| T | a start that does not refuse one not released | 4 (case 12) |

## After the review of the code: questions 202 and 203

An independent review of the code found two faults and one fault of this record; each is fixed on the branch.

- **A removal a poll finds during the stop** (question 202, its option (a)). The stop read `Removed` once under the lock and let the lock go before the detach; a `UsbPollAll` on another processor could then set `Removed` without `DmaKept`, and the detach's UHCI and OHCI closes gave descriptors back to the shared pool. Each poll that finds its controller reading all ones now sets `DmaKept` with `Removed` in the same hold: `UhciPoll`, `OhciPoll`, `EhciPoll` (each in its record 0012 region of `permitted-src.json`, its reason extended; the manifest's rows of the three files brought to their SHA-256 by hand, no `make` run). The interim xHCI core is left as it is: its closes ask `Removed` at the time and fence, freeing a fenced controller's rings (record 0019, question 4); a mark at its poll, tried first, made `test_xhci_gaps` fail 10 checks on exactly that path, and was taken back.
- **The stop's callbacks** (question 203, its option (a)). One `UsbPollAll` does not make sure the stop's callbacks have run: another processor may have taken them. `usbxfer.c` counts each run of callbacks under the lock by the epoch it was taken in (`DoneTake`, `DoneRun`, `UsbPollAll` made on them); `UsbXferDrain`, declared in `usbnt.h` among the services hosts do not call, turns the epoch and waits by `OsSleepMs` until no run of the closed epoch is left; the stop calls it after its `UsbPollAll`. `ranges.json`: four edits added (the counters, the three functions, the two lines of `UsbPollAll`), three extended (`UsbPollAll`'s declarations, the stop's text in `usbdisc.c` and `usbnt.h`, the declarations after `UsbTtClearTake`).
- **The harness's configurations**, which the record asks for once and which were not run: run, below.

New and changed cases: `tests/host/test_stopdrain.c` (record 0041, section 9, case 9; its head comment says how it plays the other processor); `test_irq_uhci.c` and `test_ohci_done.c`, a poll made at the detach by the test's class driver finding the controller reading all ones (case 9a): marked removed and kept, `USB_ERR_DMAKEPT`, no `UsbDmaFree` at the closes; `test_irq_uhci.c`'s case of a controller marked removed by its poll before the stop now reads it kept too; `test_irq_uhci.c`, `test_irq_ohci.c` and `test_irq_ehci.c`'s all-ones case reads `DmaKept` set by the poll.

Altered copies (a copy of `src/`, `tests/` and `scripts/` outside the repository, each built and run with MSVC 6.0 by `scripts/test-usb.ps1`; the copy has no `candidate/`, so `test_xhci_timers` does not build there, which is not a reading):

| | Altered | Result |
|---|---|---|
| U1 | the stop without `UsbXferDrain` | `test_stopdrain` fails (a), (b) and (e): the callbacks not made when the stop returns |
| U2 | `DoneTake` and `DoneRun` not counting runs | `test_stopdrain` fails (a), (b) and (e) |
| U3 | `UsbXferDrain` waiting on the epoch it opens, not the one it closes | `test_stopdrain` fails (a), (b) and (e) |
| U4 | `UhciPoll` without its `DmaKept` | `test_irq_uhci` fails: the poll's mark, and the removal found at the detach (marked kept, `USB_ERR_DMAKEPT`, queue heads and TDs given back to the pool) |
| U5 | `OhciPoll` without its `DmaKept` | `test_ohci_done` fails: the removal found at the detach (marked kept, `USB_ERR_DMAKEPT`, TDs and an ED given back to the pool) |

The harness's configurations: `tests/harness/run_harness.py`, all fourteen of `--list`, built with GCC 15.2.0 and GNU Binutils 2.46 in WSL, run in QEMU 11.1.0 (https://gitlab.com/qemu-project/qemu, commit e470268ff4), TCG; each QEMU ended by the runner by its process id. Emulator readings, single, of the branch with both fixes: 615 checks, 0 failed, 603 passed, 12 not read, each for the emulator's limit the earlier readings name (a hub removed with devices behind it on a UHCI companion, QEMU aborting; a USB 2.0 device on an EHCI never configured; a full-speed device and a hub refused on EHCI alone; the 64 KB write with no OHCI budget; no BIOS handoff under SeaBIOS for the three xHCI configurations). The harness scans with `UsbInit` and stops with `UsbShutdown`; it does not call the new entries, so these readings say that the shared layer's changes regressed nothing on the four cores, not that the entries were read in an emulator.

The checks after the fixes, by `scripts/build.ps1` (every step in order, stopping at the first failure):

| What | Result |
|---|---|
| The checks' self-tests and `tests/test-checks.ps1` | every self-test 0 failures; test-checks 8 cases, 0 failed |
| The text check | 487 files, ASCII with CRLF endings |
| The rule check | 19 files under `src/`, no fault |
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the 30 host tests with each, 60 runs, every one exit 0 with 0 build warnings; `test_stopdrain` 0 failures with each; `test_ctlseam`, `test_irq_uhci`, `test_irq_ohci`, `test_irq_ehci`, `test_ohci_done` and `test_xhci_gaps` 0 failures |
| `scripts/build-usb.ps1`, the NT 4.0 DDK, the Windows 2000 DDK, WDK 7.1 and Open Watcom 2 | every unit compiled alone with each, no warning; the link of each, 30 unresolved names, none outside the seam |
| The contract's compiles, the identifier lengths, RDCUQUAL's build, the VxD helpers' compile check | each ok |
| `ranges.py check` (`ranges.json`) | 3 files, 52 ranges, 105 edits, 0 failures; `usbxfer.c`, `usbenum.c`, `usbclass.c`, `usbdisc.c`, `usbnt.h`, `usbos.h` compared, 0 differences |
| `arrival.py check`, the three plans | the copies under `src/`: 7 files, 51,931 code tokens, 203 permitted regions, 0 differences; `candidate/usbnt` and `tests/harness`, 0 differences each |
| The other arrival and range checks (`candidate/xhci98`, the rename map, `hcd-ranges.json`, RDCUQUAL, the VxD helpers' two maps) | 0 differences, 0 failures |


## A stop called from a callback (question 203, revised)

A second independent review agreed with question 202, the interim xHCI core left as it is included, and with question 203's epochs, and found one fault: `UsbXferDrain` turned the epoch at the stop's end and waited for every run taken before it, so a stop called from a work-context transfer callback waited for the run it is part of, uncounted only after that callback returns, and never returned. Fixed by the revised option (a): the stop opens epoch 1 at its start (`UsbXferDrainOpen`, before it marks or detaches anything) and `UsbXferDrain` closes it and waits for its runs alone; a run taken before the stop began, the caller's among them, is not waited for, and holds no transfer the stop ended. `usbnt.h` states the guarantee beside `UsbStopController` and declares `UsbXferDrainOpen` beside `UsbXferDrain`; five edit texts of `ranges.json` brought to the code.

New cases of `test_stopdrain.c`: (f) a second controller's transfer, its run taken by a cancel's `UsbPollAll`, whose callback calls `UsbStopController` on the first: it returns `USB_OK` without sleeping, its own transfer called back; (g) the same while the other processor holds a run taken during the stop: that run made in the stop's wait before it returns. Case (d) now reads a run taken before the stop began, not waited for. An altered copy whose `UsbXferDrain` waits for every run, the caller's own included (the fault as found), fails (d) and (f): the wait does not end, caught by the test's bound of 1,000 sleeps, and (g)'s count. The host tests with MSVC 6.0 and Open Watcom 2: 30 each, 60 runs, every one exit 0 with 0 build warnings; `test_stopdrain` 0 failures with each. `ranges.py check`: 0 failures; `arrival.py check`, the three plans: 0 differences; the text check passes. The harness was not run again: the change is in `usbxfer.c` and `usbdisc.c` alone, which it reaches only through `UsbInit`, `UsbPollAll` and `UsbShutdown`, none of which opens a stop's epoch.

## Not read

No guest. The new entries are read by the host tests alone; the harness does not call them. rdc-usb-windows is not changed here: `rdcuehci.sys` moves onto the entries in a change of its own there (record 0041, section 8), and until then it runs as before, its `CoreStop` emptying the table as today.
