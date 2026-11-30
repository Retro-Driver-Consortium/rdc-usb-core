# 0007 - The executor's waits made resumable

**Status: Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). The maintainers agreed the parked work stack and the other answers in "Decided". The blanket agreement for existing records applies to the rest (roadmap, "Decided"). Figures awaiting measurement are provisional.**

## Decided

What the maintainers have decided that binds this record:

- **The DOS host's requirement** (rdc-usb-dos, its roadmap D34 and its record 0002, section 9; maintainers: "Return and resume"): on DOS a work entry never waits long; it does one step, returns, and is called again. Record 0006 carries it as a requirement on its choice 3.
- **A parked stack meets it** (this record's question 1; maintainers: "Yes, a parked stack is fine"): a work entry parked on a stack of its own, the core call returning to the host at a wait and a later call continuing it, meets "Return and resume". rdc-usb-dos record 0002 words that decision as resumable states ("every wait longer than one step becomes a state the core resumes in a later work or deferred run", its section 9, item 1) and is to be brought into line by its editor; the lines and the proposed text are in section 5a.
- **A stated time budget per call** (question 2; maintainers: "A stated time budget"): on a host with no thread every wait, stall and the work between waits counts against a budget per call, and the work entry parks at the first wait after it is spent (section 4.4). Its value is open, to be set with rdc-usb-dos record 0002's open point 10, the longest step with interrupts off.
- **Power transitions wait** (question 5; maintainers: "The transition waits"): suspend, resume and recovery wait for the pass boundary, the host's gate held across the whole parked sequence; no reversible abort (section 4.2).
- **The other four** (questions 3, 4, 6 and 7; maintainers: "Accept all four"): the result form of `ctl_work` (**idle**, **pass done**, **parked** with its time) on every host; one sequence at a time per controller; behaviour compared with host tests and emulator guests both; the stack switch is each host's own assembly, with its own record in that host's repository, and `src/` stays C.
- **The executor's waits move as they are** (rdc-usb-windows, `docs/design/notes-wdm-split-survey.md`, section 9, Q2; maintainers: "Move as is, rewrite later"): mapped to the contract's `sleep` and wait services; "their rewrite into resumable steps is a later design record". This is that record.
- **Hub and descriptor code beside the xHCI code first** (the same section, Q1; maintainers: "Beside xHCI first, shared later").
- **A hook table for the test build** (Q3; maintainers: "A hook table in the core").
- **The power gate is a host rule** (Q6; maintainers: "The host guarantees it"): the contract states that a host runs no work entry during suspend, resume, stop or recovery; no mutex service.
- **One deadline service** (record 0006, G9; maintainers: "One deadline service"): `defer_at`, the earliest asked run kept, for deadlines of the deferred entry.
- **The aim** (maintainers): "as much xHCI logic as makes sense is in the core so the DOS side can use it". Until the executor's waits are resumable, the DOS host can use the lower layers of the xHCI core (rings, commands issued and found complete later, transfers) but not enumeration or hubs.

## What this record is

xHCI98 drives enumeration, hubs, configuration, selective suspend and the Bulk-Only resume keep on one controller thread that sleeps: about 14,000 lines of functions over six files that the survey says must move as one step (its section 8.2, step 10), plus the thread loop and the recovery in a seventh. This record measures how that code waits, sets out the ways to make it resumable so that a host with no thread (DOS, a VxD without one) can run it under "Return and resume", recommends one, says what it asks of record 0006, and gives the order of work and the tests.

It decides nothing about where the files go (record 0006, choice 1; the survey's Q1), about the cancellation entry (0006, choice 2) or about the longest step DOS accepts (rdc-usb-dos record 0002, open point 10), to which section 4.4 ties.

## 1. What changes, and what stays

**Changes.**

- The work entry `ctl_work` returns a result that says whether a sequence is parked, whether a pass ended, and the earliest time it is to be called again (section 4.1). Every host calls it the same way; the host owns the scheduling.
- A wait inside the executor no longer needs a thread. Under the recommendation (section 4) a host with no thread runs the work entry on a stack of its own and returns to its caller at a wait once the entry's execution budget is spent; under the options that rewrite the code, the waits become states.
- Two kinds of ending are kept apart: a **reversible quiesce** to a pass boundary, for suspend, resume and recovery, which cancels nothing (4.2); and the **terminal cancel word** of record 0006 ("stopping", "gone"), for stop and removal only, which the executor's loops and failure paths are changed to obey (4.3). The second is needed on every host as soon as the moved waits return 0006's "cancelled" result, so it is a cost of the move, not of the technique.

**Stays.**

- Behaviour on the Windows hosts, observably: the same requests on the wire in the same order (PORTSC writes, command TRBs and their fields, doorbells, SETUP packets), the same fixed delays and the same timeouts (5,000 ms per command, 5,000 ms per EP0 transfer, the reset and debounce bounds of section 2), the same outcomes (devices presented, notes and counters). On WDM and NT the work entry still runs on the controller thread and its waits are still thread waits; the loop that calls it is the loop of `hcdThread` today (section 4.7). Behaviour after a stop or a removal is asked changes: the work entry ends its sequence sooner and sends less (4.3).
- One sequence at a time per controller. The thread today serves one port, one command and one EP0 transfer at a time, into one scratch buffer per controller (`hc->ScratchVa`, `hc->ScratchHeld`; `hcdThreadControlAny`, `rdcu_hcd_enum.c` 2021-2091). Running ports concurrently would change the order on the wire; it is not proposed (question 4).
- The power gate's exclusion: no suspend, resume or recovery while a sequence is parked (4.2).
- xHCI98's pure machines and decision functions (`XhciEnumStep`, `XhciHubPortDecide`, `XhciSsHubPortDecide`, `XhciEnumBusyStep`, `XhciTolWaitStep`, `XhciTolWaitResolved`, `XhciLeftDebtStep` and their kin in `candidate/xhci98/`), unchanged.

**How "the same" is checked:** section 7. In short: a trace of controller-visible actions with times, recorded on a modelled controller in host tests and from the emulator's own xHCI trace on the guests, compared between the build before and after each change.

## 2. The measured picture

### 2.1 Sources and method

Read at rdc-usb-windows, branch `dev`, commit `c885799` (the `.c` files of `src/wdm` had no uncommitted change), the seven files of the executor: `rdcu_hcd_enum.c` (8,844 lines), `rdcu_hcd_cfg.c` (7,760), `rdcu_hcd_ctl.c` (5,481), `rdcu_hcd_susp.c` (4,339), `rdcu_hcd_hub.c` (2,013), `rdcu_hcd_bot.c` (842), `rdcu_hcd_sshub.c` (827). Their content is xHCI98 3.6.0.0's (https://github.com/yeokm1/xhci98, commit `044021d0178de83f8c6b0818bc3aa1ecc10cc2f5`) with record 0001's arrival changes.

A scan, not tracked, as the survey's (its section 2.2): comments, strings and character literals removed; the first branch of every `#if` kept (so the qemu flavour's code is in); a function is a top-level name with a parameter list and a body opened at column 0. It found 688 functions in the seven files, the survey's counts file by file. Call sites are counted by name followed by `(`, definitions excluded. "Waits transitively" is the closure over the call graph of the seven files and thirteen others of `src/wdm` (`io`, `svc`, `power`, `retry`, `poll`, `door`, `quirk`, `stage`, `dev`, `pdo`, `urb`, `rh`, `tmr`), with `rdcu_hcd_inj.c` (test flavour) left out; calls through function pointers and macros are not seen, so the graph misses indirect calls (the core's callbacks among them) and is no bound on depth or stack. A path in it may not be taken at run time. A loop is a `for` or `while` with a braced body.

Read in full for this record: `hcdThread` and `HcdThreadWake` (`rdcu_hcd_ctl.c` 4661-4716, 3486-3489); `HcdDrainPending` and `HcdCommandDrain` (`rdcu_hcd_ctl.c` 4102-4133); the wait primitives and command waits of `rdcu_hcd_enum.c` (60-340); the synchronous EP0 path, `hcdEp0Quiet` to the end of `hcdThreadControlQuiet` (1903-2331); `hcdPerform`'s first three cases (3696-3800); `hcdRun` and `hcdFeed` (4146-4360); `HcdEnumService` (8237-8514); `hcdResetPort` (2429-2507); `HcdHubPortReset` (`rdcu_hcd_hub.c` 790-861); `hcdSuspHold` and the step `switch` of `hcdSuspRun` (`rdcu_hcd_susp.c` 115-126, 2040-2116); the Bulk-Only transfer's wait loop (`rdcu_hcd_bot.c` 572-583). Read in part: `hcdAddress`'s end, `hcdRkeepRestore`'s link wait, `hcdSuspPoll`'s loop, `hcdCfgStopWait`, the suspend and configuration structures named in 3 (c), the delay constants of every file. Every other function was classified by the scan with its name and callees only.

### 2.2 Wait primitives and the synchronous operations, by call site

Call sites in the seven files (definitions excluded):

| Primitive or wrapper | Sites | Where |
|---|---|---|
| `KeDelayExecutionThread` | 31 | enum 10, susp 12, ctl 4, bot 2, hub 1, sshub 1, cfg 1 |
| `KeWaitForSingleObject` | 24 | enum 10, susp 8, hub 3, ctl 3 |
| `KeStallExecutionProcessor` | 1 | susp: `hcdSuspHold`, a loop of 50 us stalls for a whole wait of tens of milliseconds, called at 5 sites of `hcdSuspRun` |
| `hcdWaitEvent` (enum's event wait) | 4 | enum |
| `HcdWaitEvent` | 4 | ctl 3, enum 1 |
| `HcdSvcWaitMs` | 1 | ctl (`hcdSettleSleep`, a callback handed to the core) |
| `hcdHubDelay`, `hcdSsHubDelay`, `hcdBotSleep` (fixed sleeps) | 9, 3, 2 | hub, sshub, bot |
| `hcdTimerFired` (a deadline read, no wait) | 3 | enum |
| `HcdPowerGateEnter` | 5 | ctl |
| Synchronous commands: `hcdCommand`, `hcdCommandEx`, `HcdThreadCommand`, `HcdThreadCommandRaw` | 17, 2, 3, 2 (24) | enum 19, cfg 3, hub 1, susp 1 |
| Synchronous EP0 transfers: `HcdThreadControl`, `...Ex`, `...Outcome`, `...Door` | 16, 7, 8, 1 (32) | cfg 11, enum 11, hub 5, sshub 3, susp 2 |

Of the 24 `KeWaitForSingleObject` sites, 14 are zero-time reads (`&zero` or `&now` as the timeout): 13 of a local `KTIMER` used as a deadline and one the late look at the command event after its deadline (`hcdCommandWaitDone`); a deadline read is a `clock_ms` comparison, not a wait. 6 are in the suspend executor's own threads (their wake events and joins), which stay on the Windows side; 3 in `rdcu_hcd_ctl.c` are the thread loop's wait, the power gate's try and the thread's join; 1 is the wait inside `hcdWaitEvent`.

### 2.3 How far the waiting reaches

| Measure | Value |
|---|---|
| Functions in the seven files that wait, directly or through a callee | 260 of 688 (enum 75, cfg 72, susp 43, ctl 30, hub 24, sshub 10, bot 6), 13,722 function lines |
| Call sites in the seven files of a function that waits (each a point where a resumable form must be able to stop and resume) | 664 (enum 205, cfg 180, susp 89, hub 75, ctl 73, sshub 29, bot 13) |
| Loops in the seven files | 410 |
| Loops whose body waits directly (a primitive, a wrapper, a deadline read or the stall) | 39, in 35 functions, of which 21 are the executor's and 14 the Windows side's threads, joins and PDO rundowns |
| Loops whose body calls a function that waits, but does not wait itself | 98, in 63 functions (cfg 23, enum 18, susp 11, hub 8, ctl 2, sshub 1) |
| Waiting functions with a waiting call inside a `switch` | 8 (`hcdPerform`, 341 lines; `HcdCfgService`; `hcdCycleService`; `hcdHubFlapOutcome`; `hcdSuspRun`; `hcdSuspFinish`; `hcdSuspFinishT`; `HcdSuspCbStop`) |
| Waiting functions reachable from `HcdEnumService` | 220 |
| Depth of each directly waiting function below `hcdThread`, by the shortest call path (depth: functions) | 0: 1, 1: 3, 2: 7, 3: 3, 4: 8, 5: 20, 6: 11, 7: 1 |
| Longest static path from `hcdThread` to a wait | 24 calls (below) |

The longest path, and the hard case: `hcdThread` -> `HcdEnumService` -> `hcdHubService` -> `hcdHubPortChanged` -> `hcdLinkKeep` -> `HcdCfgLinkKeep` -> `hcdCfgRestore` -> `HcdThreadReaddress` -> `hcdPortReset` -> `HcdHubPortReset` -> `HcdSsHubPortReset` -> `hcdSsHubClear` -> `hcdSsHubFeature` -> `HcdHubClassRequest` -> `hcdHubRequest` -> `HcdThreadControlEx` -> `HcdThreadControlOutcome` -> `hcdThreadControlAny` -> `hcdThreadControlQuiet` -> `hcdEp0Late` -> `hcdEp0Retire` -> `hcdCommand` -> `hcdCommandEx` -> `hcdCommandBusy` -> `hcdWaitEvent`. Whether every link is taken together at run time was not checked; each link is real: a hub port reset (`HcdHubPortReset`, 790-861) polls the port in a loop, each turn a GET_STATUS control transfer (`HcdHubPortStatus`), and a control transfer that runs out of time stops its endpoint with a command and waits for that command (`hcdEp0Late`, `hcdEp0Retire`). A wait in a helper (the command wait) called from a failure path of a wait (the EP0 transfer) called from a loop (the reset's poll) inside a per-port routine is the common shape, not an exception.

### 2.4 The kinds of wait

Executor waits only; the suspend executor's own threads and the thread start and stop of `rdcu_hcd_ctl.c` stay on the Windows side and are not counted here.

| Kind | Sites (functions) | Length and bound | Source of the figure | State live across the wait |
|---|---|---|---|---|
| Fixed delay at the end of a step | `hcdAddress` and `HcdThreadReaddress` 2 ms after Address Device; `hcdResetPort` 10 ms after a reset; `HcdHubPortReset` 10 ms; `HcdSsHubPortReset` 10 ms; `HcdHubPortLook` and `hcdHubPortResume` 10 ms | 2 to 10 ms | SetAddress recovery, USB 2.0 9.2.6.3; TRSTRCY, USB 2.0 7.1.7.5; TRSMRCY, USB 2.0 7.1.7.7; the SuperSpeed 10 ms is kept as margin (the code's comment, citing USB 3.2 9.2.6.2) | Nothing beyond the caller's frame: the delay is the step's last act |
| Fixed delay inside a sequence | `hcdPerform` debounce 100 ms; `HcdHubPortReset` 20 ms after SET_FEATURE(PORT_RESET); `hcdSsHubResetWait` 20 ms; `hcdHubPortResume` 20 ms; `HcdHubStart` power-on to power-good | 20 to 100 ms; power good 2 ms times `bPwrOn2PwrGood` | TATTDB, USB 2.0 7.1.7.3; TDRST and TDRSMDN, USB 2.0 7.1.7.5 and 7.1.7.7 (marked "to transcribe" in the code's comments); `bPwrOn2PwrGood`, USB 2.0 11.23.2.1 | The hub, the port number, the out pointer for the speed, the counters of the sequence |
| Minimum held by stalling | `hcdSuspHold` at 5 steps of `hcdSuspRun` (signal, U0, recovery, disarm, restart) | tens of milliseconds as a loop of 50 us stalls, so that the minimum never ends early (its comment, `rdcu_hcd_susp.c` 115-118) | The suspend and resume timings the machine of `xhci_susp.c` asks for | The device, the port, the step and its result; nothing is given up during it on any host |
| Bus-policy delays | `HcdDeviceReadSerial` 100 then 400 ms between serial reads; `HcdDeviceSerialDefer` 1,000 ms | as stated | Policy numbers of the code, no specification | The device record, the try count |
| Wait for a command completion | `hcdCommandBusy`, `hcdCommandWaitDone`, `hcdCommandWaitIsolated` (two phases), reached from 24 call sites | 5,000 ms (`HCD_COMMAND_WAIT_MS`; the maintainers' setting), in 10 ms slices (`XHCI_ENUM_BUSY_SLICE_MS`), plus a verdict phase (`HCD_COMMAND_VERDICT_MS`) | The command interface, xHCI 1.2 section 4.6; the timeout a setting (record 0006, "Decided") | The TRB (a caller's local), its device address, the start generation (`TolStartGen`), the round and look counts, the deadline, the phase; `hcdCommandEx`'s rounds, admission and strict snapshot; the caller's own locals |
| Wait for an EP0 transfer | `hcdThreadControlQuiet`, preceded by `hcdEp0Quiet` (1 ms sleeps until EP0 is free), reached from 32 call sites; `hcdBotXfer` (5 ms polls) | 5,000 ms (`HCD_TRANSFER_WAIT_MS`) in 100 ms slices (`HCD_WAIT_SLICE_MS`); Bulk-Only 5,000 ms a transfer, 15,000 ms a check | Policy bounds of the code | The request and its scatter list, the TRB array (34 TRBs, 544 bytes), the deadline, the done, abandoned and expired marks, the out pointer for the byte count into the caller's frame; the data itself is in the controller's one scratch buffer |
| Wait for a port state change, by polling | `hcdResetPort` and `hcdAwaitRunningReset` (PORTSC every 10 ms to 500 ms, 1,000 ms warm); `HcdHubPortReset` (GET_STATUS every 10 ms to 500 ms); `hcdSsHubResetWait` (to 500 or 1,000 ms); `HcdHubPortDebounce` (every 25 ms, to 1,500 ms); `hcdHubPortResume` (to 100 ms); `hcdRkeepRestore` (link, every 10 ms); `hcdSuspPoll` (1 ms at a root port, 10 ms at a hub's) | as stated; the loops count nominal steps (`waited += step`), so the real time is longer than the bound | Reset signalling, USB 2.0 7.1.7.5 and 11.24.2.7; warm reset, USB 3.2 Table 6-30 (cited in the code); the bounds are policy | The port, the last status and change read, the time waited, the attempt, the USB 3 and warm flags; for a hub port, each poll is itself an EP0 transfer (the row above) |
| Other polling loops | `hcdSuspArmDrain`, `hcdSuspReportEnter` (1 ms); `hcdBotMediumCheck` (500 ms steps to 10,000 ms); the Stop Endpoint poll through `hcdCfgStopWait`, a 1 ms callback the core's code calls | as stated | Policy; the Stop Endpoint figure is taken from another stack's comment | The loop's counters and the object waited on |
| Deadline reads (no wait) | `hcdTimerFired` in `hcdRun` (the per-port budget), `hcdPortChanged` (the link recovery's 2,000 ms), `HcdEnumSettleStep`; the hub's `RearmTimer` | as stated | Policy | Already fields or a local `KTIMER`; a `clock_ms` comparison under the contract |
| Waits with cancellation or exclusion | The power gate around each pass (`hcdThread`) and around recovery, containment and stop; the cycle marks read at each look of the EP0 wait (`XhciTolWaitStep`); `hcdHalted` read between steps | The gate: the whole pass | The power gate is a host rule (maintainers) | The gate held for the whole pass; the marks are fields of the device |

**How the loops end today.** None of the waits' own loops reads a cancel word, and several do not read `hcdHalted` either: the command wait goes on to its own deadline whatever a slice's wait returned (`hcdCommandWaitDone`, `rdcu_hcd_enum.c` 313-328; `hcdCommandBusy`, 226-256); `hcdEp0Quiet` ignores its delay's result and reads EP0's own state, not `hcdHalted` (1922-1954); the EP0 wait goes on through its looks (2219-2264) and at its deadline enters the timeout's recovery, which withdraws or stops the endpoint with a command or asks for a controller reset (2283-2321). A wait that returned "cancelled" at once would make each of these spin to its deadline and then send recovery traffic.

**What a wait asks of the deferred side.** The waits that slice do not consume completions themselves: between slices they ask for a drain (`hcdThreadWaitDrain`, `HcdCommandDrain`, `HcdDrainPending`, `rdcu_hcd_ctl.c` 4102-4133), which queues the deferred processing and returns; the completion is taken by the deferred entry and published under the controller lock, which every sampled wait releases before it waits (`hcdCommandArm`, `rdcu_hcd_enum.c` 184; `hcdEp0Quiet`, 1930; `hcdThreadControlQuiet`, 2234; `hcdBotXfer`, `rdcu_hcd_bot.c` 575-582).

What the counts mean for the options: a form that keeps no locals across a stop (options (a), (b) and (d) of section 3) must turn every live local of the 260 functions, at each of the 664 call sites, into a field of a context that outlives the call, and every out pointer into a caller's frame (`PULONG speed`, `bytes`, `stalled`, `speedClass` and their kin) into a field of the caller's context. The live locals were not counted function by function; on the path of 2.3 they are 2 to 10 per frame.

### 2.5 How the code that already runs without a thread does it

- **WINUSB** (`external/WINUSB`, commit `931b07f`, WINUSB 1.2; also in rdc-usb-dos's `candidate/winusb`) runs enumeration inside the poll, without a thread, but not without waiting. Two of its patterns fit this record: the debounce is an explicit deadline in the port's state (`hub_scan`, `src/core/usb.c` 815-837: `PST_DEBOUNCE`, `pt->deadline = now + 120`, and `now + 500` before a retry), served by returning and looking again on a later poll; and a synchronous wait polls the controller itself for its completion (`usb_wait`, 403-419: `hc->ops->poll` inside the loop). Neither solves the long waits: from the reset on it blocks, in `enumerate` (630-738), with `mdelay` and a control transfer that spins up to 3,000 ms (`usb_control`, 442). Its DOS entry refuses every nested core call by one busy byte (`callcore`, `src/dos/winstor.asm` 474-481; `do_poll`, 2052-2057).
- **WINUSB 1.4 (its NT line, as it stood at 1.3)** (`external/USBNT`, commit `bf571d2`) is work-deferred, with a thread: `UsbWorkerIteration` (`src/usbcore.c` 1301-1320) is a service pass over the controllers and the class services, run from a worker thread that waits on its event with a timeout (`WorkerThread`, `src/ntmain.c` 175-200), as xHCI98's `hcdThread` does. Inside the pass it sleeps: `UsbPortPoll` (1236-1295) sleeps 100 ms before and 20 ms after the reset, and `XferSync` (280-320) waits for the transfer's event. On the bare-metal harness `OsSleepMs` is a stall that polls (`harness/os.c` 182-204). Neither resumes: both block inside the call.
- **xHCI98's own split**, the candidate technique: its core already holds the decisions as pure functions and the host half carries them out. `xhci_poll.c` ("polled event delivery, its pure half") is called by `rdcu_hcd_poll.c`; `XhciEnumStep` takes an event and returns an action that `hcdPerform` carries out; the waits themselves are already partly decided by pure steps (`XhciEnumBusyStep` in `hcdCommandBusy`, `XhciTolWaitStep` and `XhciTolWaitResolved` in `hcdThreadControlQuiet`, `XhciHubPortDecide`), each looking at what was observed and returning what to do next; only the loop around it sleeps. And two core functions already take a wait as a callback (`hcdSettleSleep`, `hcdCfgStopWait`), which keeps the wait out of the core's text but not out of its call.
- **The top of the executor is already a pass.** `HcdEnumService` (8237-8514) takes the published change bits under the lock and serves what they say, so it can be called again at any time; the waits are below it, in the actions.

## 3. The options

Each judged against the counts of section 2.

### (a) Explicit state machines per operation, written by hand

Each operation that waits (a command, an EP0 transfer, a root port reset, a hub port reset, a debounce, a hub start, each enumeration action, each configuration request, each suspend step) becomes a context in the controller's or the device's state and a step function that runs until it must wait, records where it is and returns. xHCI98's pure decision functions and WINUSB's debounce deadline (2.5) are the pattern: the step function holds the sequence; the decisions stay pure.

- **Costs:** for the whole executor, the 260 functions and 664 call sites of 2.3 rewritten, every live local and every out pointer into a frame moved into a context; a context per operation per level of nesting (the hard case has a command machine inside a transfer machine inside a reset machine inside a port machine). The 8 waits inside a `switch` and the waits inside loops each become states of their own. For one operation, much less: the command wait is 5 functions, the EP0 transfer 6 (section 6).
- **Risks:** behaviour on Windows changes by mistake in a rewrite of the whole: an order of two requests, a delay skipped on one path, a timeout counted from a different instant. Every converted operation needs the comparison of section 7. Out pointers into frames that no longer exist are a failure no compiler reports.
- **Gains:** the form rdc-usb-dos's record names ("a state the core resumes"), in the core's own data; nothing asked of a host beyond calling the entry again; the longest step is visible in the code.
- **Against the counts:** they argue against converting all 260 functions at once; they do not argue against converting selected operations, which is how this record uses (a).

### (b) A protothread layer in C89 (switch-based local continuations)

A macro layer where a function's resume point is a `case __LINE__:` label inside one `switch` over a saved line number (the form that needs no compiler extension).

- **What the compilers accept:** case labels inside nested blocks of a `switch` body are C89, so MSVC 6.0, the WDK 7.1 compiler and Open Watcom accept the form in principle; it was not compiled for this record. Two limits are known: under MSVC's edit-and-continue option `/ZI`, `__LINE__` is not a constant expression and the form does not compile (the host tests build with `/W3 /WX /Za`, `candidate/xhci98/test/run-host-tests.cmd` 469-480; the driver builds' options were not checked); the faster form, labels as values (`&&label`), is a GCC extension that none of the three accepts.
- **Its own limits, against this code:** no local survives a yield, so it moves the same locals into contexts as (a) does; a yield cannot sit inside a nested `switch`, because the label would belong to the inner `switch` (8 functions, `hcdPerform` the largest); a wait inside a called function needs the callee to be a protothread with its own context, spawned at the call site (all 664 sites); nothing checks that a local is not read after a yield, and such a read compiles and is wrong.
- **Costs and risks:** those of (a), less the hand-written state numbering; plus a macro layer to maintain and debug through (a debugger shows the `switch`, not the sequence). The counts are what rule (b) out for the whole executor.

### (c) The host supplies a second stack: the work entry as a coroutine

The work entry runs on a stack of its own per controller. On a host with a thread that stack is the thread's, as today. On a host with no thread, at a wait (`sleep`, `event_wait`) once the entry's execution budget is spent (4.4), the host saves the work entry's machine state, switches back to the stack the current host call entered on, and returns from `ctl_work` with "parked, not before t"; a later call switches back and the wait returns "elapsed", "signalled" or "cancelled". The core's code is unchanged but for the cancellation of 4.3, which every option needs.

- **What each host can supply:** WDM and NT 3.1 to 4.0 have system threads (today's `PsCreateSystemThread`, `rdcu_hcd_ctl.c` 4824; WINUSB 1.4 the same, `ntmain.c` 251), so they need nothing new. DOS enters the cores as 32-bit flat code by a raw protected-mode switch in real mode or a VCPI switch in V86 mode, with interrupts off for the whole call, on the core's own stack in its XMS block (rdc-usb-dos record 0002, section 4, 145-151); the core is not a 16-bit build and the driver is not a DPMI client (the same record, 206-212). A second stack there is an allocation in the same block; the yield must go through the mode wrapper as 4.6 states. Windows 1.x and 2.x and Windows 3.x in real and standard mode run on the DOS driver and take the same path; Windows/386 and 3.x enhanced mode hand the hardware to the enhanced-mode driver (the same record, 209-215). A VxD (Windows 3.x enhanced mode, Windows 95) runs 32-bit flat ring 0 code from a serialized global event (4.7). Whether Windows 95 gives a VxD a thread of its own that would make the switch unneeded was not read. The amd64 build has no inline assembly in WDK 7.1, but it is a WDM build with a thread and needs no switch.
- **The stack the present code needs:** not measured with a compiler, and the static path of 2.3 is no bound, since indirect calls are outside the graph. Read from the declarations: the path of 2.3 has about 1.9 KB of declared locals on x86 (`hcdThreadControlQuiet` with its 34-TRB array, about 750 bytes; `HcdEnumService` with five port bitmaps, about 360; `hcdCfgRestore` with 32 pipe pointers, about 170), about 3 KB with return addresses, saved registers and arguments. Other paths carry larger frames: `hcdSuspRun` and the function that calls it at `rdcu_hcd_susp.c` 2354 each hold an `HCD_SUSP_TAKEN` and an `HCD_SUSP_ITAKEN` (580 and 436 bytes on x86, 469-474 and 1017-1024), 1,016 bytes of tables in each of two nested frames (2042-2043, 2222-2223); `keep[XHCI_MAX_ROOT_PORTS]`, 1,020 bytes, in `hcdResumeInvalidate` (`rdcu_hcd_enum.c` 6837); 34-TRB arrays of 544 bytes in `HcdHubRearm` (`rdcu_hcd_hub.c` 1480) and `hcdBotXfer` (`rdcu_hcd_bot.c` 520); an `HCD_CFG_SWITCH` of 436 bytes (`rdcu_hcd_cfg.c` 2496-2506); a 256-byte configuration copy in `hcdMsgCapability` (`rdcu_hcd_ctl.c` 3103); on amd64 the pointers double. Today the code runs on a system thread's kernel stack, 12 KB on the NT family on x86 (a fact of the platform, not measured here); Windows 98's was not read. 16 KB per controller is a provisional figure only, to be replaced by the compiler's frame sizes and a measured high-water mark that includes failure paths, the deferred and interrupt use nested on the same stack during an inline wait, and several controllers.
- **Costs:** a stack per controller on each host with no thread; the switch with its stated ABI (4.6), which is new assembly and needs a record in that host's repository (`AGENTS.md`, "New assembly needs a design record"); the scheduling of 4.5; the fake host's own form of it (on the build host a Win32 fiber or a thread).
- **Risks:** a stack overflow is not caught by hardware on DOS (the pattern check finds it after the fact); a debugger on DOS sees two stacks; between two waits the work entry still runs as long as the code between them runs (4.4); while it is parked, the state it holds (the scratch buffer, a sequence half done, the power gate) is held across host calls, as it is held across thread waits today. rdc-usb-dos record 0002 weighed and did not take a different mechanism, (B), in which the host left the core in the middle of a wait with the core still busy and returned to DOS with interrupts enabled; (c) differs from (B) in that the core call returns, the busy byte is clear and no later call resumes into the interrupted DOS frame (4.6). It differs from the decided wording in that the state is on a stack, not in the core's data (question 1).

### (d) The core returns "call me again"; the host schedules

The work entry is one re-entrant step per controller that returns what is left and the earliest time to call again; a wait for an event is woken sooner by the event. The host keeps the time and calls again.

- **Against the code:** the top already fits: `HcdEnumService` is a pass over published bits, and `hcdThread`'s loop is "wait for the wake event or 100 ms, then run a pass" (`rdcu_hcd_ctl.c` 4669-4672), which is what a host does with such a result. Below the pass, (d) is only an interface: something has to make the actions return in the middle, which is (a), (b) or (c).
- **Granularity:** "one step function per device or port" would let ports progress in parallel. That changes the order on the wire and breaks the one-scratch rule of section 1; kept equal only if the per-port steps are run one at a time in today's order, which is one step function per controller in effect (question 4).
- **Costs and risks:** of the interface alone, small: one result type and the host's loop; the rest is the cost of whichever option fills it.

### (e) Keep the sleeping code for Windows; write a separate enumeration for DOS

- **Rejected.** It is contrary to the aim (maintainers: "as much xHCI logic as makes sense is in the core so the DOS side can use it"): the DOS host would not get xHCI98's tolerance, quirk, hold, serial deferral, hub TT and link recovery logic, which is what the executor holds, and two enumerators would drift apart, each tested alone. WINUSB's `enumerate` and `hub_scan` (2.5) show what a separate one would start from: smaller, and blocking from the reset on.

### Which combine

(d) is the interface and combines with (a), (b) or (c) inside it. (a) and (b) can be mixed operation by operation. (c) combines with (a) over time: each operation converted to an explicit step stops parking the stack at that wait, and the stack's use shrinks. (e) excludes the aim and combines with nothing here.

## 4. Recommendation, and what is decided of it

Decided as recommended (maintainers; "Decided", above), but for the values that are still open (section 8).

**(d) as the contract's form of the work entry on every host, filled by (c) on the hosts with no thread, with an execution budget per call; (a) for selected operations where a measurement or a later need asks for it; and, on every host, the executor's loops and failure paths changed to obey the terminal cancel word.** The maintainers have answered that a parked stack meets "Return and resume" (maintainers: "Yes, a parked stack is fine"), so the alternative, (d) filled by (a) for the whole executor, is not taken.

Reasons, from the counts:

- It meets "Return and resume" at the host's boundary without rewriting the 260 functions' sequences: the work entry returns to the host at a wait once its budget is spent, with interrupts back on in between, and is called again.
- It keeps behaviour on Windows: on WDM and NT the work entry runs on its thread and its waits are the thread waits they are today; the host's loop reads the result (4.7).
- It makes enumeration and hubs usable on DOS once the executor has moved and the cancellation of 4.3 is done, which the aim asks for, instead of after a rewrite of 13,722 lines.
- It keeps (a) for what it suits: an operation whose waits must become states (if the longest step on DOS between two waits proves too long, or when hub code is made shared with UHCI, OHCI and EHCI, maintainers: "Beside xHCI first, shared later") is converted on its own, behind a wrapper that keeps the old signature.
- (b) is not recommended: it costs what (a) costs in contexts and fields and adds a layer whose errors the compilers do not report.

### 4.1 The step entry and its scheduling

`ctl_work(controller, out not_before)` returns one of:

- **idle:** nothing owed and no sequence parked; the host calls again on `wake_work`, and at the latest after the period the core stated at start (today's `HCD_POLL_MS`);
- **pass done:** a pass ended at a pass boundary, more is owed; `not_before` is when the next pass is wanted;
- **parked:** a sequence is parked at a wait; `not_before` is the earliest the wait can end (a minimum delay's end, or the deadline of an event wait).

Three times are kept apart. `not_before` is a minimum resume time: a sleep the core asked for is not reported "elapsed" before it. The deadline of an event wait is the latest the core wants to be called to read a timeout. The actual latency is the host's: on DOS the call comes at the first admitted chance at or after the time asked, which is not bounded (rdc-usb-dos record 0002, section 3, "What survives prolonged unsafe DOS activity"); on WDM it is the thread's wake latency. The host may call earlier on `wake_work` or an `event_set` for the parked wait; a sleep woken early is not "elapsed": the core reads `clock_ms`, finds its minimum not passed and parks again with the same `not_before`. Deadlines of the deferred entry are not the work entry's: they stay with `defer_at` (maintainers: "One deadline service").

### 4.2 Quiescing for power, which is reversible

Suspend, resume and recovery do not use the cancel word. 0006's cancel word is terminal: "stopping" or "gone", "cleared only when the controller is released" (0006, `wait_cancel`); read as halted, it would keep the executor from enumerating after an ordinary power transition.

- **The gate held across the whole parked sequence.** Today the power gate is held for a whole pass (`hcdThread`, `rdcu_hcd_ctl.c` 4680-4684) and a power path waits for it. Under the step entry the host takes its gate at the call that starts a pass and holds it until a call returns **pass done** or **idle**, across every **parked** return in between. A suspend, a resume or a recovery the host starts waits for that boundary, then holds the gate so that no pass starts, then releases it. Nothing is cancelled; the sequence in progress ends as it does today, by its own outcome or its own timeout.
- **Admission and restart.** While a power transition holds the gate the host calls `ctl_work` only after it has released the gate. A pass after a resume reads the controller's state as today (`HcdEnumService`'s `powered` argument and the invalidation it takes, 8237-8300). Recovery that the core asks for (`report_failed`) is run by the host in work context at a pass boundary under the same rule; the in-place recovery the work entry itself starts (`hcdRecover`, from `hcdPoll` at the top of the pass) is part of its pass.
- **The bound** is the length of the longest sequence by its own timeouts (seconds: a 5,000 ms command and its verdict, a 5,000 ms transfer, a 1,500 ms debounce), as on WDM today.

### 4.3 Terminal cancellation: stop and removal

When the cancel word is "stopping" or "gone":

- **A distinct outcome.** `sleep` and `event_wait` return "cancelled" at once and never park. The executor carries that outcome up as its own result, not as a failure or a timeout: a loop that waits stops iterating; a failure path does not retry, does not withdraw or stop an endpoint, does not issue a command and does not ask for a reset; nothing more is sent to the controller from the work entry. `hcdHalted` and `hcdSuspHalted` read the cancel word too, so the checks between steps that exist already take it.
- **Ownership kept.** What the controller may still own when the work entry backs out (a TD on EP0's ring, the scratch buffer, a command on the ring) is left owned: the record stays queued and the scratch held, as the timeout path keeps them today (`hcdThreadControlQuiet`, 2300-2321), until the stop's halt or fence proof (0006, choice 8, steps 2 and 3) releases them.
- **The stop's own waits.** 0006's exception holds: the waits of `ctl_stop` and the release step are ended by "gone" but not by "stopping".
- **What changes.** The 21 executor functions whose loops wait directly change (the command, EP0, port, hub, suspend and Bulk-Only loops of 2.4); the 63 functions with 98 loops around waiting calls are each read and changed where they do not already stop on `hcdHalted` (`HcdEnumService` does, between ports); failure paths that send traffic after a failed wait are changed where found (the EP0 timeout's, `hcdRun`'s port disable and retry, the hub resets' clears). The static scan finds the first two sets; the third is found by the host test of section 7 that asserts no controller-visible action after the word is set.
- **The bound** on the unwind (from the word set to **idle**) is measured, in calls and in time, at every wait of the scenarios of section 7, and stated by the core; the aim is one call.
- **Teardown.** Before step 1 of 0006's stop order the host sets "stopping" and calls `ctl_work` until it returns **idle**; on a host with no thread this also leaves the work stack empty. On removal, "gone" and the same. A hand-over of the hardware (DOS's `1605h` to the enhanced-mode driver) is a stop.

### 4.4 The execution budget per call

A bound on each wait served inline is no bound on a call: the command wait sleeps 10 ms slices up to 5,000 ms (`rdcu_hcd_enum.c` 226-256), `hcdEp0Quiet` 1 ms up to 5,000 ms (1917-1954), and `hcdSuspHold` stalls in 50 us steps for tens of milliseconds without any wait (`rdcu_hcd_susp.c` 119-126, five sites in 2084-2114). So, on a host with no thread:

- **A budget per call,** stated by the host, measured from the call's entry with `clock_ms` and the stall's own count: every inline wait, every stall and the work between waits counts against it.
- **Parking at a safe wait once it is spent,** even a short one: at the first `sleep` or `event_wait` after the budget is spent, the work entry parks. A wait is a safe point: no contract lock is held there (4.5).
- **No stall as a wait.** `hcdSuspHold` becomes a `sleep` with the guarantee it stalls for, that the minimum never ends early (4.1), so it can park; a `stall` of the contract stays short.
- **What it does not bound:** the work between two waits (a pass over 479 ports with nothing to do, a long decode). That is the longest step, measured (section 7) and stated by the core (0006, choice 3), and compared with rdc-usb-dos's accepted maximum for one step with interrupts off (its open point 10). Where it is too long, the operation responsible is converted to explicit steps (a).

### 4.5 Running, parked, idle; deferred service while parked

- **Three states per controller,** kept by the host: running (inside `ctl_work`), parked (returned **parked**), idle (returned **idle** or **pass done**). `ctl_work` is never called while running; called while parked it resumes the parked sequence; the DOS host's busy byte guards each core call, is clear while the work entry is parked, and is never kept across a park, so other entries are admitted then.
- **Deferred processing goes on while parked.** The host keeps calling `ctl_deferred` at its admitted chances, on its period, its kicks and its `defer_at` deadlines, also under polled delivery and with interrupts lost; a drain the parked sequence asked for (2.4) is a kick and is served by those runs, not inside the parked wait.
- **Wakes are published, not lost.** An `event_set` for the parked wait, or a `wake_work`, made while parked or between the wait's last look and the park, is recorded with the controller and brings the next call forward; `sleep` and `event_wait` read the event and the cancel word before they park.
- **No recursive resume.** An inline wait (stall and poll) runs `ctl_deferred` of the same controller between stalls, never a deferred run already in progress and never `ctl_work`.
- **No lock at a park.** The host's `sleep` and `event_wait` assert that no contract lock is held, in the test build and the fake host; the sampled waits release the controller lock before they wait (2.4).

### 4.6 The yield on DOS, and on Windows 1.x, 2.x and 3.x in real and standard mode

- **Entry.** A hook admitted by its own rule calls the core through the mode wrapper: the background entries only when DOS is safe (InDOS and the critical-error flag clear, no BIOS disk call in progress; WINUSB's `dos_safe`, `src/dos/winstor.asm` 2027-2044), INT 28h by its own rule (1647-1655), a synchronous request by its own (rdc-usb-dos record 0002, section 5). A private stack does not make any entry safe; admission is unchanged.
- **Into the work stack.** Inside the 32-bit body, on the core stack the wrapper installed for this call (WINUSB: flat DS and SS, ESP from `core_stack`, `pm32` 656-673), the host's work glue saves the core stack's ESP for this call and switches to the controller's work stack, starting the work entry or returning into its parked wait.
- **The park.** At a wait that parks, the host's `sleep` or `event_wait` saves the work entry's state on the work stack and switches ESP back to the value saved for this call; the glue returns to the wrapper, which restores the 16-bit caller's stack, registers and mode as for any return and goes back to the interrupted code. Nothing of this call's core-stack frame or of the interrupted DOS or BIOS frame is kept.
- **The resume** comes in a later core call, from whatever admitted hook comes next, on that call's own core stack; the glue switches to the work stack and the wait returns. The work stack holds only the core's own frames and no pointer to a 16-bit stack or to an earlier call's core stack, so it never returns into an old interrupted frame.
- **Interrupts stay off** throughout, on the core stack and on the work stack: the core still makes no DOS or BIOS call (rdc-usb-dos record 0002, section 5); enabling interrupts in the body would need interrupt reflection and real locks, which that record does not take (section 9, option (d)).
- **Windows 1.x and 2.x, and 3.x in real and standard mode,** run on the DOS driver and take the same path; Windows/386 2.x in V86 mode with no VCPI server has the core disabled; enhanced mode hands the hardware over at `1605h` (4.3, teardown) and the enhanced-mode driver starts afresh.

**The switch's ABI** (for Open Watcom, which builds the DOS and VxD bodies; WINUSB compiles with `-s`, `src/build.sh` 55):

- The switch and the glue have one stated calling convention, declared on both sides (`__cdecl` pinned, not Open Watcom's register default).
- It saves and restores EBX, ESI, EDI, EBP, ESP and EFLAGS of the side it leaves, and the other general registers that the convention in force does not let the callee change; DS, ES, FS, GS and SS are the flat selectors on both sides and are not changed by it; DF is clear on both sides; IF stays clear.
- Stack checking is off (`-s`), since Open Watcom's `__STK` checks against one stack's bottom and would be wrong on the work stack; or a per-stack check is supplied by the host. The test build fills each work stack with a pattern and checks its base at each park and resume.

### 4.7 How the resume is delivered on each host

| Host | Who calls `ctl_work`, and when | The waits inside it |
|---|---|---|
| WDM, Windows 98 to 10 | The controller thread, as `hcdThread` today: call, then wait on the wake event until `not_before` (or for the period when **idle**), then call again; the gate taken at a pass's start and released at its end | Thread waits, unchanged ("Move as is") |
| NT 3.1 to 4.0 | A system thread, the same loop | Thread waits |
| VxD, Windows 3.x enhanced mode and Windows 95 | A time-out (`Set_Global_Time_Out`) at `not_before` schedules a global event, and so does `wake_work`; the global event, serialized with every other entry of the driver, calls `ctl_deferred` and `ctl_work`; the work entry resumes on its work stack there, never inside the time-out callback (as WINUSB's time-out only schedules the event that runs its poll, `src/vxd/platvxd.c` 378-416). A ring 0 thread on Windows 95 instead is an alternative to be documented and validated in that host's record; not read here | (c), as on DOS |
| DOS | The timer tick, the RTC tick when a controller's time is due, INT 28h and INT 16h at admitted chances, and a synchronous request into the driver, which serves what is owed after its own (rdc-usb-dos record 0002, section 3); the host records `not_before` with the controller and calls at the first admitted chance at or after it, or sooner on the wake flag | (c) and 4.6; delays are "at least": a 10 ms step waits for the next admitted chance, about 55 ms at the BIOS tick unless the RTC is on |
| Host test | The test's loop, in virtual time | (c) on a fiber, or a thread; or served inline |

## 5. What it requires of record 0006

Proposed text for 0006's editor (0006 is not edited by this record). Labels follow 0006's. Items 1 to 8 are the changes in the body; items 9 to 11 are what 0006's "Decided" and its choice 3 gain now that the maintainers have answered this record's questions.

1. **In "The entry points into a core", the row of `ctl_work`,** to read: "`ctl_work(controller, out not_before)` | Port and hub service, enumeration, recovery, cancellation: everything that waits. Returns **idle** (nothing owed, nothing parked: call again on `wake_work`, and at the latest after the period stated at start), **pass done** (a pass ended; call again at or after `not_before`, or sooner on `wake_work`) or **parked** (a sequence waits; `not_before` is the earliest its wait can end; call again at or after it, or sooner on `wake_work` or an `event_set` for that wait). A call made before a minimum delay has passed finds it not passed and returns **parked** again. | work | N `UsbWorkerIteration`; X the host's thread loop (`hcdThread`, `HcdEnumService`); W inside the poll".
2. **A paragraph after that table, "Passes, parking and the power gate":** "From the call that starts a pass to the call that returns **pass done** or **idle**, the host holds its power gate, across every **parked** return between. It starts no `ctl_suspend`, `ctl_resume` or recovery while it holds it, and calls no `ctl_work` while a power transition holds it (maintainers: "The host guarantees it"). This is reversible and cancels nothing. The host never calls `ctl_work` of a controller while it is running; called while parked, it resumes. While a controller's work entry is parked the host goes on calling its `ctl_deferred` on the period, kicks and `defer_at` deadlines."
3. **In choice 3, a closing paragraph, "How a wait in the work entry is served"** (decided; maintainers: "Yes, a parked stack is fine", "A stated time budget"): "On a host with a thread for work context, `sleep` and `event_wait` give up the processor, as written above. On a host with none, the host runs `ctl_work` on a stack of its own per controller and states an execution budget per call; every wait, stall and the work between waits counts against it. A wait before the budget is spent stalls and runs the deferred entry of the same controller, never `ctl_work` and never a deferred run in progress; the first wait after it is spent parks: the host returns from `ctl_work` with **parked** and `not_before`, and the wait returns in a later call. No contract lock is held at a wait, and the host asserts it. Each core states the work stack it needs, in bytes, from its compiler's frame sizes and a measured high-water mark."
4. **In "Waits that end early", a sentence:** "With the cancel word set, `sleep` and `event_wait` return "cancelled" at once and never park. The work entry carries "cancelled" up as its own outcome: it retries nothing, sends nothing more to the controller, leaves owned what the controller may still own until the stop's proof, and returns **idle** within a bound in calls and time the core states. The cancel word is for stop and removal only; suspend, resume and recovery quiesce at a pass boundary instead."
5. **In choice 8, step 1,** to read: "Before it, the host has set the cancel word to "stopping" and called `ctl_work` until it returned **idle**, and runs no work entry of the controller from here."
6. **In choice 3, "What is to be stated whatever the option",** add: "the bound on the unwind from the cancel word to **idle**, and the execution budget per call on a host with no thread".
7. **In "How a host test fakes the services",** add to the row of `stall`, `sleep`, `clock_ms`: "and a mode in which `ctl_work` runs on a second stack (a fiber on the build host) under an execution budget, a wait after the budget parking it; the fake checks that a minimum delay is never reported elapsed early, that no `ctl_work` is called while running, that the deferred entry keeps running while the work entry is parked, that no lock is held at a park, and records each call's length in virtual time".
8. **No new service.** The work stack is the host's (it is how the host implements `sleep` and `event_wait`), not a service the core calls.

9. **In 0006's "Decided", four entries,** to read:
   - "**The work entry's result** (record 0007; maintainers: "Accept all four"): `ctl_work` returns **idle**, **pass done** or **parked** with its time, on every host; a host with a thread waits for that time in its own loop."
   - "**A parked stack meets the DOS host's requirement** (record 0007; maintainers: "Yes, a parked stack is fine"): on a host with no thread the host runs the work entry on a stack of its own per controller and returns from `ctl_work` at a wait; a later call continues it. The switch is each host's own assembly (maintainers: "Accept all four")."
   - "**A stated time budget per call** (record 0007; maintainers: "A stated time budget"), on a host with no thread; its value is set with rdc-usb-dos's longest step with interrupts off, and is open."
   - "**Power transitions wait for the pass boundary** (record 0007; maintainers: "The transition waits"): no suspend, resume or recovery starts while a sequence is parked; the cancel word stays for stop and removal only."
10. **In choice 3, the paragraph "Requirement on this choice from the DOS host",** replace the sentence beginning "What is still open in this choice:" with: "Answered by record 0007: the result form is required of every host, a thread host keeping its waits; on a host with no thread a wait parks the work entry on its own stack once the stated time budget of the call is spent, and a wait before that stalls and polls. Still open: the budget's value and the longest single step a core may take, both with rdc-usb-dos record 0002's open point 10." And in its bullet on xHCI98, replace "must be written as resumable states from the start, not carried as thread waits" with "is carried as it is, with thread waits; on a host with no thread its waits park the work entry (record 0007); single operations are made explicit states only where a measurement or sharing calls for it".
11. **In choice 3's options,** after (c), add: "Taken (record 0007): (a) for waits within the call's time budget, the parked stack beyond it, and (b) for single operations where measured. The cancel word's precedence and its exception for the stop's own waits are unchanged."

The contract's version, under 0006's rule, takes a major change for item 1 (a result added to an entry).

## 5a. What rdc-usb-dos record 0002 needs

Proposed text for the editor of rdc-usb-dos's `docs/design/0002-dos-driver.md` (that repository is not edited by this record), at its commit `94bbca0`, line by line:

- **Line 192**, the bullet "*A wait is the only nesting.*": replace its first two sentences with "A long wait is not made inside a call: the work entry parks on its own stack and the call returns, and a later call continues it (D34; maintainers: "Yes, a parked stack is fine", rdc-usb-core record 0007; section 9). What remains inside a call is a wait made before the call's stated time budget is spent: `sleep` and `event_wait`, called in work context of `c`, stall in short steps and between steps run `ctl_deferred(c)` when `in_deferred[c]` is clear, as 0006 choice 3 (a) states." The rest of the bullet stands.
- **Line 198**, "*xHCI98's waiting thread on this host.*": replace "one step per call, and its sleeps are returned and resumed in later calls (D34; section 9): a wait inside a call is only a short stall-and-poll wait, within the maximum for one step, under the rules above and nowhere else." with "run on a work stack of its own per controller, and its sleeps park it once the call's time budget is spent and are continued in later calls (D34; rdc-usb-core record 0007; section 9): a wait inside a call is only a stall-and-poll wait within the budget, under the rules above and nowhere else."
- **Line 300**, the row of `sleep`: replace "the work entry returns "more to do" with its time and is resumed" with "the work entry parks on its own stack and `ctl_work` returns **parked** with its time; a later call continues it", and "Within the maximum for one step" with "Within the call's time budget".
- **Line 305**, the row of `event_*`: replace "returned and resumed when long" with "parked once the call's time budget is spent".
- **Line 336**, the row "A thread at the lowest level for enumeration and waits": replace "the entry returns "more to do" with the time it is to be called again, and is resumed in a later call with interrupts back on in between (D34; item 1 below). xHCI98's thread waits are on its operating-system side and are rewritten as such steps (rdc-usb-core 0006, choice 3)" with "the entry parks on its own stack and returns **parked** with the time it is to be called again, and is continued in a later call with interrupts back on in between (D34; item 1 below). xHCI98's thread waits move as they are and park the work entry here (rdc-usb-core record 0007)".
- **Line 343**, item 1: after "(A) is chosen;" add "rdc-usb-core record 0007 carries it out with a work stack per controller, the parked state kept on it (maintainers: "Yes, a parked stack is fine");". Replace "the accepted maximum for one step and the measurement it is accepted by" with "the accepted maximum for one step, the value of the call's time budget (maintainers: "A stated time budget"), and the measurement they are accepted by".
- **Line 349**, the bullet "(A), work returns and resumes later": replace "every wait longer than one step becomes a state the core resumes in a later work or deferred run, as 0006 choice 3 (b) states and as xHCI98's command engine already does" with "a wait made after the call's time budget is spent parks the work entry on its own stack, the call returns, and a later work run continues it (rdc-usb-core record 0007); single operations may still be written as explicit states, as xHCI98's command engine already is". Replace its sentence beginning "Cost: a change to each core that waits" with "Cost: in this driver, the work stacks, the switch (its own assembly, with its record) and the scheduling of a parked work entry; in the cores, the obedience to the terminal cancel word that record 0007 lists. The bound holds by the budget and the longest step between two waits, and is checked by measurement."
- **Line 350**, the bullet "`sleep` and `event_wait`": replace it with "- **`sleep` and `event_wait`:** within the call's time budget, the stall-and-poll form of section 5; once it is spent, the work entry parks at its next wait, however short; a minimum is never reported elapsed early (rdc-usb-core record 0007, section 4.4). The test build halts with a message on a call that outlasts the budget by more than the core's stated longest step."
- **Open point 10** (line 423): add "The budget per call is decided as a stated time (maintainers: "A stated time budget", rdc-usb-core record 0007); its value is set with the maximum for one step." 

## 6. The order of work

The executor moves first, as decided ("Move as is, rewrite later"); this record's steps follow or go with it.

1. **The result form with the move.** When the executor moves (the survey's 8.2, step 10), `ctl_work` is the body of `hcdThread`'s loop between its waits (`hcdPoll`, the pass under the gate, the log flush), returning **pass done** or **idle**; the WDM host's thread keeps the loop, the gate and the wait. 1 new entry, 1 loop changed. No behaviour change on Windows.
2. **The wait wrappers as services:** `hcdWaitEvent`, `hcdHubDelay`, `hcdSsHubDelay`, `hcdBotSleep`, `hcdSuspPause`, `hcdTimerFired` (a `clock_ms` read), `hcdCfgStopWait`, `hcdSettleSleep`, and `hcdSuspHold` turned from a stall loop into a `sleep` that never ends early: 9 functions.
3. **Terminal cancellation (4.3), on every host.** `hcdHalted` and `hcdSuspHalted` (2 functions); the 21 executor functions whose loops wait directly (certain); of the 63 functions with loops around waiting calls, those that do not already stop on `hcdHalted` (up to 63, each read); the failure paths that send traffic after a failed wait, found by the test of section 7. Needed as soon as the moved waits can return "cancelled", whatever the technique.
4. **The fake host's second-stack mode and a modelled controller** in `tests/` (below, and section 7). New test files; no core change.
5. **The work stack on the hosts with no thread:** rdc-usb-dos's own record and code (the switch and its ABI, the work stack, the budget, the three states, the scheduling and the yield of 4.5 and 4.6); the VxD host when it exists, by 4.7. From here DOS can run enumeration and hubs.
6. **Explicit steps for selected operations** (option (a)), where measurement or sharing calls for one, smallest and most independent first, each behind a wrapper of its old signature that drives it to completion with `sleep` and `event_wait`, so that its unconverted callers are unchanged and the Windows build can be made both ways for the comparison:
   1. Fixed tail delays (2.4, first row): no live state; `hcdAddress`, `HcdThreadReaddress`, `hcdResetPort`'s recovery, the hub's recoveries. About 6 functions.
   2. The command wait: `hcdCommandEx`, `hcdCommandBusy`, `hcdCommandWaitDone`, `hcdCommandWaitIsolated`, `hcdCommandArm`, around the pure `XhciEnumBusyStep` and `XhciLeftDebtStep`. 5 functions; 24 call sites keep the wrapper until their callers convert.
   3. The EP0 transfer: `hcdThreadControlAny`, `hcdThreadControlQuiet`, `hcdEp0Quiet`, `hcdEp0Late`, `hcdEp0Retire`, `hcdEp0Withdraw`, around `XhciTolWaitStep`; it contains a command wait, so after 2. 6 functions; 32 call sites.
   4. The root port reset: `hcdResetPort`, `hcdAwaitRunningReset`. 2 functions.
   5. Hub ports: `hcdHubRequest`, `HcdHubPortStatus`, `HcdHubPortReset`, `HcdHubPortDebounce` (as WINUSB's debounce deadline), `hcdHubPortResume`, `HcdHubPortLook`, `HcdSsHubPortReset`, `hcdSsHubResetWait`, around `XhciHubPortDecide` and `XhciSsHubPortDecide`; after 3. 8 functions.
   6. The enumeration actions: `hcdPerform` (its `switch` split per action), `hcdRun`, `hcdFeed`, the serial reads, around `XhciEnumStep`, which already takes an event and returns an action. About 12 functions.
   7. Hub bring-up, then `rdcu_hcd_cfg.c`, `rdcu_hcd_susp.c` and `rdcu_hcd_bot.c`, only if a measurement asks.

**The change count under the recommendation,** in the seven files: 2 (step 1) + 9 (step 2) + 2 + 21 certain and up to 63 more (step 3), about 34 functions certain and up to about 97, of the 260 that wait, all 260 read for step 3's failure paths; plus the host's code in rdc-usb-dos and the tests. Under (a) for everything: the 260 functions and 664 call sites. Step 6 adds its own counts per operation.

**What the host test harness can and cannot simulate.** The candidate's harness (`candidate/xhci98/test`, 38 suites, C89, one program per suite, built with `cl /W3 /WX /Za` by `run-host-tests.cmd`) drives the pure machines with events (`test_enum.c` over `XhciEnumStep`), checks decision functions against vectors (`hub_port_vectors.h`), and runs the command engine against a modelled controller behind the register accessors (`test_cmd.c`). It cannot run the executor: the `rdcu_hcd_*` files are not in the core and reach the kernel; and it has no model of a port's PORTSC over time, of a device answering SETUP packets, of a hub's class requests, of a deferred run between two looks, or of time. What step 4 adds: a port model (connect, reset in progress for a set time, enabled with a speed, unplug), a device model answering EP0 requests from a descriptor table (with stalls, NAK for a set time, no answer), a hub model answering the class requests of USB 2.0 chapter 11, a command completion delay, virtual time, and a trace recorder.

## 7. How it will be tested

**What counts as the same behaviour.** For one scenario (a device on a root port; a hub with devices; a USB 3 hub; a reset that fails and is retried; a device unplugged in the middle of an enumeration; a command that never completes; a control transfer that times out; a suspend and resume of the controller in the middle of an enumeration), the build before and the build after give:

- the same sequence of controller-visible actions: PORTSC writes with their values, command TRBs with their type and fields, doorbell writes, SETUP packets (bmRequestType, bRequest, wValue, wIndex, wLength), in the same order;
- each delay no shorter than before, and on WDM and NT no longer than before beyond the thread's wake latency; the same timeouts;
- the same outcome: the same devices presented, the same notes in the note ring and the same counters (`hc->Counters`); after a suspend and resume, enumeration goes on as before.

**Host tests** (step 4 of the order, on the fake host):

- Each scenario run through the moved executor in two modes, thread and second stack with a budget; the traces equal, the virtual times equal (second stack: no delay shorter).
- For each converted operation (step 6), the old function and the new step driven by its wrapper, the traces equal.
- Terminal cancellation at every wait: "stopping", and separately "gone", set at the k-th wait of a scenario, for every k; no controller-visible action is recorded after it but the stop's; what the controller owned stays owned until the stop's proof; the calls and time to **idle** are recorded against the stated bound; the work stack is empty at the end.
- Quiescing at every wait: a suspend asked at the k-th wait waits for the pass boundary, nothing is cancelled, and enumeration after the resume matches the scenario run without it.
- The budget: no call longer than the budget plus the longest step; the command, EP0-quiet and suspend-hold loops park; a minimum delay woken early parks again.
- Parking and wakes: an `event_set` and a `wake_work` made at each point around a park (before the wait's last look, between the look and the park, after the park) are never lost; `ctl_deferred` runs while parked, also with interrupts withheld and under polled delivery; no `ctl_work` while running; no lock held at a park.
- The stack: the high-water mark per scenario in the second-stack mode, failure paths and nested deferred runs included, several controllers at once.

**Emulator guests.** Windows 98 SE, ME, 2000, XP, Vista, 7, 8.1 and 10 in the emulator, with its xHCI controller, a USB 2 and a USB 3 hub, a Bulk-Only disk, a keyboard and a mouse: the scenarios above where the emulator can make them (plug and unplug from its monitor; a system suspend where the guest has one), with the emulator's own xHCI trace events and the driver's note ring captured, compared between the driver built before and after each step. The DOS driver, when it exists, runs the same scenarios on the same emulator, with the comparison limited to order and outcome (its delays are "at least", 4.7), its longest call and step, its work stack and its unwind measured, under each entry path (real mode, a VCPI server, Windows 3.x standard mode). A reading on an emulator is called that, and a single reading single; the records go in `docs/testing/` of the repository whose build was read.

## 8. The maintainers' answers, and what remains open

The questions as they were put, with the answers (entered in "Decided"):

1. **Does a work entry parked on a stack of its own meet "Return and resume"?** Options were: (a) yes; (b) no, the place in the sequence must be in the core's data, the executor rewritten as explicit states; (c) yes for now, explicit states required later. Answered (a) (maintainers: "Yes, a parked stack is fine").
2. **The execution budget per call on DOS:** (a) a budget the host states, every wait, stall and the work between them counted, parking at the first wait after it is spent; (b) every wait parks; (c) only long waits park, with no budget. Answered (a) (maintainers: "A stated time budget").
3. **The result form for every host, or for DOS alone.** Answered: every host (maintainers: "Accept all four").
4. **One sequence at a time, or ports in parallel.** Answered: one sequence at a time per controller (maintainers: "Accept all four").
5. **Power transitions while a sequence is in progress:** (a) wait for the pass boundary; (b) a reversible abort word. Answered (a) (maintainers: "The transition waits").
6. **How the comparison of behaviour is made.** Answered: host tests on a modelled controller and the emulator guests, both (maintainers: "Accept all four").
7. **Where the stack switch lives.** Answered: in each host with no thread, as its own assembly with its own record (maintainers: "Accept all four").

**What remains open:**

- The value of the time budget per call, and the longest step a core may take between two waits, both with rdc-usb-dos record 0002's open point 10.
- The work stack's size: 16 KB is provisional, to be replaced by the compiler's frame sizes and a measured high-water mark (section 3 (c)).
- The bound on the unwind from the cancel word to **idle**, measured and then stated by the core (4.3).
- Which of the 63 functions with loops around waiting calls change, and the failure paths that send traffic after a failed wait: read one by one and found by the host test of section 7.
- On Windows 95, whether a ring 0 thread replaces the work stack: for the VxD host's own record.
- Which single operations become explicit states (section 6, step 6), decided by measurement or by sharing with other controllers.
- The protothread form's and the switch's acceptance by the compilers: not compiled yet.
- 0006's editor takes in section 5, and rdc-usb-dos record 0002's editor section 5a.
- How the open points above are worked is adopted for the work, open to the maintainers, in section 9.

## 9. Adopted for the work, open to the maintainers

Choices adopted so that the executor's move can start; none is a maintainers' decision, and "Decided" stands as recorded. Each was checked against the code at the commits record 0006 names in its section of the same name (rdc-usb-windows `b816297`, this repository `8ab4bca`, rdc-usb-dos `e186501`); line numbers are those commits'. Record 0006's "What must be fixed before the executor move" lists what of the contract must be settled first; this section is this record's part.

### 9.1 The figures

- **The budget and the step, two limits.** 2 ms, the DOS host's figure (`WORK_BUDGET_MS`, rdc-usb-dos `src/dos/rdcuusb.c` 22: "a test figure, not a decision"), stays an experimental figure. This record specifies two limits separately: the total length of one admitted call (the budget, plus what the call may run past it before it reaches a wait), and the longest step that cannot park (the work between two waits, every stall in it included). Both are set by measurement, on a slow processor, with the PIT clock and with the counter clock (rdc-usb-dos D35 and D44), with deferred processing served inside inline waits, with logging inside the call and with the mode wrapper's overhead counted.
- **The work stack.** 16 KB stays provisional. The DOS host's highest reading, 692 bytes (rdc-usb-dos `docs/testing/dos-host-third-milestone.md`), is of another executor: the WINUSB 1.4-derived cores on record 0008's interim seam, not xHCI98's executor, whose declared frames alone come to about 3 KB on one path (3 (c)).

### 9.2 Cancellation, checkpoints and Windows 95

- **Cancellation.** The distinct outcome of 4.3 is implemented first; then every injected cancellation point (each wait of the scenarios of section 7, with "stopping" and with "gone") is measured to **idle**, in calls and in time, before the core states its bound.
- **Checkpoints.** The definite long stalls are converted first (9.3, its first row); further park points are chosen by profiling, not by reading.
- **Windows 95.** The parked-event approach of 4.7 first (the global event resuming the work stack); whether switching the stack is legal there (the ring 0 stack rules for a switched stack, not read, "What was not done") is validated before it is enabled on that host.

### 9.3 What will not fit a short slice unchanged

Each row read at the place cited.

| Place | Today | What it becomes |
|---|---|---|
| Suspend minimum holds: `hcdSuspHold` (`rdcu_hcd_susp.c` 112-126), at five sites of `hcdSuspRun` (2085, 2089, 2096, 2103, 2113) | Repeated 50 us stalls for the whole minimum, 10 to 20 ms (`XHCI_SUSP_U3_DWELL_MS` and `XHCI_SUSP_TRSMRCY_MS` 10, `XHCI_SUSP_TDRSMDN_MS` 20, `xhci_susp.h` 60-64; chosen in `xhci_susp.c` 468-479), so that a minimum never ends early | A parkable minimum-delay wait that never ends early (`sleep` with 4.1's guarantee) |
| Command waits: `hcdCommandBusy` (`rdcu_hcd_enum.c` 205; its loop 232-256) and `hcdCommandWaitDone` (301; its loop 313-328) | 10 ms event waits (`XHCI_ENUM_BUSY_SLICE_MS`) to a 5,000 ms deadline; after the deadline one more look at the completion event (319-323) | The remaining budget checked inside the 10 ms event wait, so that it parks within a slice; the final look after the deadline kept |
| EP0 quiet and transfer: `hcdEp0Quiet` (1904; its loop 1923-1956) and `hcdThreadControlQuiet` (2094; its looks 2220-2264) | 1 ms sleeps, and looks in 100 ms slices, each to 5,000 ms; at the deadline a withdraw, a Stop Endpoint or a reset request (2271-2321) | Parking keeps the scratch and the TD owned as a thread wait does today (`ScratchHeld`, the record left queued); terminal cancellation leaves by its own outcome and bypasses that recovery traffic |
| Hub subtree walks: `hcdHubQuiesceBelow` (`rdcu_hcd_hub.c` 552-608) | Every slot, and every pipe of each device below the hub paused, in one step | Measurement candidate |
| Port sweeps: `HcdEnumService` (`rdcu_hcd_enum.c` 8238; its sweep from 8440 over `HCD_PORT_COUNT` ports, root and hub ports). Stream sweeps: `hcdCfgStreamsBuild` (`rdcu_hcd_cfg.c` 6534; the context zeroed and a pipe allocated per stream, 6606-6618) | One step each, their length set by the ports or streams present | Measurement candidates |
| Bulk-Only checking: `hcdBotXfer` (`rdcu_hcd_bot.c` 513; its loop 572-583) and `hcdBotMediumCheck` (665; its loop from 693) | 5 ms polls to a transfer's budget; TEST UNIT READY repeated to the check's 10,000 ms | Each wait parks as it stands; the steps between, measured |
| Lower-layer recovery stalls: `XhciWaitForBits` (`candidate/xhci98/xhci_pci.c` 313; its stall phase 330-336) and `XhciDelayMs` (399) | Stalls, up to 10 ms in the first phase, and every delay a stall in recovery mode (G7's check in record 0006: minimum delays) | Cannot park: counted in the longest step that cannot park, or made `sleep` where the recovery runs in the work entry |
| Logging and deferred work inside waits, on DOS: `wait_until` (rdc-usb-dos `src/dos/rdcuos.c` 226-261) and `OsLogStr` (333-336) | The deferred run between stalls (249) and once more after a deadline (256); each log line written out inside the call | Counted against the call in both limits of 9.1 |

### 9.4 Where this record and the code differ

- **The gate's scope.** 4.2 reads that today the power gate is held for a whole pass (`hcdThread`, `rdcu_hcd_ctl.c` 4680-4684). The code holds it around `HcdEnumService` only; `hcdPoll`, and the recovery it may run, come before it (4676), and the recovery takes the gate itself (`hcdRecover`, 3684). Record 0006's boundary detail (a) states the consequence.
- **No bound on a power transition's wait is established.** 4.2 bounds it by the longest sequence's own timeouts, but `HcdIoPipeWaitCancelled` (`rdcu_hcd_io.c` 2734-2743) passes no round limit (2739, 2741) to `hcdWaitCancelledOne`, whose loop (2691-2730) waits in 1 ms steps until no mark is left. Its callers (`hcdCfgRecoverDequeue`, `hcdCfgAbortPaused`, `HcdCfgResumeSettle`; `rdcu_hcd_cfg.c` 4702, 5221, 6392) run on the controller thread. A bounded form, `HcdIoPipeWaitCancelledFor` (2751), is beside it.
- **Cancellation as record 0006 describes it is proposed, not present.** `hcdHalted` (`rdcu_hcd_enum.c` 148-151) reads the controller's failure and the scratch's taint, no cancel word; the EP0 wait's deadline leads to recovery traffic (2271-2321).
- **"Parks at the first wait after the budget is spent"** (4.4) differs from the DOS host: `wait_until` returns for an event already set, and ends for a deadline already passed, before it reads the budget (`rdcuos.c` 239-241), so a wait that need not wait never parks; and a wait off the work stack or with the lock held is served inline and counted as a breach (228-236). Read as: the first wait that would wait.
- **Future tense on the DOS switch.** 3 (c), 4.6, section 6 step 5, section 7 ("The DOS driver, when it exists") and section 8 ("the switch's acceptance by the compilers: not compiled yet") speak of it as to come; rdc-usb-dos has it (`src/dos/rdcuswt.asm`, `rdcu_switch`; its record 0002, section 4.2) with readings in its `docs/testing/`, for the cores it runs today, WINUSB 1.4's, not this executor.
- **The harness is no evidence for resumability.** `tests/harness/os.c`'s `OsSleepMs` (208-216) and `OsEventWait` (289 on) stall and poll inside the call and never park.

## What was not done

- No compiler was run for this record: the protothread form's acceptance by the three compilers, and the frame sizes of 3 (c), are read from the code and the compilers' known behaviour, not compiled; the stack figures are from declarations.
- The live locals were not counted function by function; the figures given are from the path of 2.3.
- Whether every link of the longest path is taken together at run time was not checked; indirect calls are not in the graph.
- Of the 63 functions with loops around waiting calls, which already stop on `hcdHalted` was not read one by one; the failure paths that send traffic after a failed wait were sampled, not counted.
- The bodies of `rdcu_hcd_cfg.c`, `rdcu_hcd_susp.c` and `rdcu_hcd_bot.c` were classified by the scan, not read, but for the parts named in 2.1.
- A VxD host's means (threads on Windows 95, the ring 0 stack rules for a switched stack) and Windows 98's thread stack size were not read.
- The specification sections cited are those the code's comments cite; TDRST and TDRSMDN are marked "to transcribe" there and were not checked against the text for this record.

## What stays

Every rule of `AGENTS.md`, and record 0006 as it stands until its editor takes in section 5. The decided move of the executor as it is goes first.
