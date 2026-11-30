# 0039: the xHCI core's start, recovery, containment and stop over the contract (`RdcuCtlStart`, `RdcuCtlStop`, `RdcuCtlClose`, `RdcuCtlRelease`; roadmap task 4.6, record 0034 step 6, choices 7 and 8)

Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). Its questions 140 to 147 decided under the maintainers' standing instruction, each by its recommended option with [an independent review] checking it and agreeing ("Decided" below), question 146 as revised after the review; the review's findings fixed; not by the maintainers' own choice. Written before any of its code. It is the record of its own that record 0034, section 2, step 6 calls for. Built on branch `wt/move-8`, its commits 1 to 5 in the order of section 9 (section 13); questions 240 to 244, which the build met, each decided under the maintainers' standing instruction, its recommended option (the design index records independent agreement).

## Decided

Under the maintainers' standing instruction (maintainers: "If agent raises a question or you need to make a decision, you may take the recommended option and consult [an independent review] with it."): for each of questions 140 to 147 the recommended option was taken, [an independent review] checking it and agreeing; for question 146 it agreed with the order once commit 2 carries the guard of section 9. The words in brackets stand in for a name in the instruction as given.

- Question 140, the power gate and the recovery: (a), the host holds its power gate across every `RdcuCtlWork` call, the pre-pass included; the core's recovery, terminal release and containment take no gate.
- Question 141, the recovery's raised level: (a), the recovery runs in work context with its stall-only mark kept and no raise.
- Question 142, the host's steps inside the start and the stop: (a), one upcall, `RdcuSvcCtlStep(host, step)`, at three named points; the contract's minor version to 0.5.
- Question 143, the containment's proof: (a), the core's own Command register through `RdcuSvcPciRead` and `RdcuSvcPciWrite`, the stricter rule kept.
- Question 144, staging's drain: (a), at the end of `RdcuCtlStop`, before the table's close.
- Question 145, the kept helper in the interim: (a), a shadow `RDCU_XFER` in each record the core may hold, the helper of record 0038 used unchanged.
- Question 146, the order of the commits: (a), as section 9, commit 2 calling `RdcuKeptEnd` only for a start that succeeded.
- Question 147, a start after a start whose stop was not proven: (a), allowed, the kept blocks kept for the run and never reused.

With the review's findings fixed: `XhciEnableInterrupts` and `XhciDisableInterrupts` called with no lock held, since each takes the controller lock itself, and staging's open split into its allocation at work context and its publication under the locks (section 3.1, step 3; section 3.2, step 2); a failed start cleaned up by a handshake of its own that keeps today's order (the poller closed and the controller stopped by the core, the connectors handed back and the interrupt disconnected and drained by the host, then `RdcuCtlClose` and `RdcuCtlRelease` in their failed-start form, never `RdcuCtlStop`; section 3.5); the WDM stop joining its thread before it takes the power gate (section 3.2 and section 6); `ControllerStarted` cleared inside the gate before the halted step lets it go (section 3.2, step 3); commit 2's guard (section 9); the timers' split described as `wt/move-7`'s pending change (section 1).

## 1. Where this stands

Record 0034 moves the xHCI core's timers (steps 1 to 3), its poller (step 4) and its DMA retention (step 5) out of rdc-usb-windows's `src/wdm`. Steps 1 and 2 are merged; step 3 is built on branch `wt/move-7` (this repository's `8090c86`, rdc-usb-windows's `3489594`), step 4 is that branch's next. What step 6 leaves is the orchestration that calls all of it: rdc-usb-windows's executor note, section 13.3, lists it ("The orchestration to move: `hcdStartBody` and `hcdStopBody` ..., `hcdRecover` ..., the containment's entry. The power gate is the host's").

What it is today, read on rdc-usb-windows `src/wdm` at its commit `fa5c0a5` (line numbers that commit's) and on this repository's `candidate/xhci98` at `42dac30`:

| Piece | Where | What it does |
|---|---|---|
| The start | `rdcu_hcd_ctl.c`, `hcdStartBody` (5380-5708) | zeroes the extension; quirks, counters, the fine timer's block, the enumeration's start, the statistics; resources, the delivery, the BAR, the DMA adapter and common buffer, the settings, staging's pool; the timers opened, the interrupt connected, the poller opened, the port switchover's route; `XhciInitController` (`xhci_init.c` 4825); on its refusal `XhciStopController` (4615) and, unproven, `XhciFailClosedDma` (2647-2684); then the tolerance, firmware and quirk values, the route repair (`hcdPirqStart`), the start generation, `STARTED`, INTx enabled or mode 4's readiness, `XhciEnableInterrupts`; the idle callback thread, the isochronous interface, mode 4's No Op, the controller thread, the frame sampler and the tolerance clock |
| The work pass's pre-pass | `hcdPoll` (4800-4847) | the health poll and its escalation, the counters, mode 4's thread half, `hcdRecover`, `hcdTerminalRelease`, the poller's thread pass, `hcdContain`, the retry's step |
| Recovery | `hcdRecover` (3946-4216) | under the power gate and the controller lock: the try's commit, the admission (requested, failed, readable, not refused, not suspended, D0, mode 4 not barred, attempts left, no leave), the all-ones deferral, the pacing, the window; the poller revoked and its owed retirement contained; `XhciRecoverController` (`xhci_init.c` 4064) raised to DISPATCH_LEVEL with `InitBelowPassive`; up to three continuations (a reset settled at PASSIVE_LEVEL, Bus Master Enable put back); the charge, the latch, the poller granted again |
| The terminal release | `hcdTerminalRelease` (4235-4274) | a failed controller no recovery will act on: every slot invalidated once, the halt read for its proof |
| The containment | `hcdContain` (4705-4771), `hcdContainAdmitted` (3797-3811), `hcdContainProveBme`, `hcdContainProof` and `hcdContainProve` (4505, 4544, 4576) | all-ones standing for the interval: latched failed and unreadable; Bus Master Enable cleared and read back; with the proof every device dropped, without it the common buffer pinned (`HcdSvcDmaNotStopped`) and every transfer kept |
| A failed resume | `HcdControllerFail` (4779-4797) | the failure recorded and a recovery asked |
| The stop | `hcdStopBody` (5715-5845) | the fine timer stopped early; the suspend epoch; the leave raised and the thread joined (`hcdThreadStop`, 5217-5242); the retry's end; the isochronous interface; under the power gate: the poller revoked, closed and contained, `ControllerStarted` cleared, interrupts disabled, `XhciStopController`, unproven `XhciFailClosedDma`; the port switchover's hand-back; the gate left; the devices dropped (`HcdEnumDrop`), parked requests released with staging on; the idle callbacks, the deferred completions, the fine timer joined; flags; `hcdRelease` |
| The release | `hcdRelease` (5249-5317) | the poller closed; the interrupt disconnected; the ISR's DPC closed and its count waited to 0; the timers drained; the DMA maps, staging's drain, notes and close, the wide window, the adapter; the BAR unmapped |

The timers' end is split as this record needs it by rdc-usb-windows's commit `7008cbe` on its branch `wt/move-7` (before it, at `3489594`, `HcdTimersDrain` was the combined drain); record 0034's question 96 decided that order. In it `HcdTimersDrain` shuts the watchdog, the frame sampler and the tolerance clock (`XHCI_TIMERS_CONTROLLER`, `xhci_ctltimers.h`, this repository's `8090c86`) and waits out a callback still running, and a new `HcdTimersEnd` closes the core's table after staging's drain and waits out the one delivery. The lost-interrupt backstop's step stays on the interim seam (`HcdCtlBackstopTick`, `xhci_ctltimers.h`: "the start and stop's record, step 6"): it moves here, section 4.

## 2. What goes where

The rule is choice 7 and choice 8 as record 0006 adopts them, with record 0006's "The order" for the stop and choice A for the state's lifetime. A piece moves into the core when it decides about the controller; it stays with the host when it is the host's resource, thread, gate or presentation.

| Moves into the core | Stays with the Windows host |
|---|---|
| The start's controller sequence: the extension's reset by the stated inventory (record 0006, choice A), the quirks' defaults, the counters, the enumeration's start, the statistics, `XhciCommandInit`, `XhciInitController`, the tolerance, firmware and quirk values, the stream rule, the start generation, `STARTED`, `XhciEnableInterrupts`, the frame sampler's and the tolerance clock's first arms, the timer table's open, the kept queue's reset, admission opened last | The resources, the delivery's decision (given to the core as `RDCU_START.IrqMode`), the BAR's mapping, the DMA adapter, the interrupt's connection and disconnection, mode 4's readiness, the line's route repair, INTx's enable, the port switchover, the threads (the controller thread, the idle callback thread, the completion workers, the fine timer's), the isochronous interface, the injection, the door, the power gate |
| The pre-pass: the health poll and its escalation, the recovery with its admission, deferral, pacing, window, continuations, charge and latch, the terminal release, the containment with its proof, the retry's step | Running the pre-pass: waking the work entry on `RdcuSvcReportFailed`, holding the gate across the call (question 140) |
| The stop's steps 1 to 3, staging's drain (question 144), the poller's close and containment, the halt or the fence, the retention and the kept holds | The cancel word, the work entry run to idle, the joins of its own threads and workers, steps 4 and 5 |
| The close and the release: the table closed, the deferred entry closed, the completions still queued, the kept transfers told and the end, staging's close, the DMA freed or left kept, the backstop | The ISR's DPC rundown (until `RdcuCtlDeferred`), the one delivery (`XHCI_DEFER`), the resolution given back, the DMA maps, the BAR's unmapping |

Until the candidate moves into `src/xhci` (task 4.2) the four entries have interim names in the candidate, `XhciCtlStart`, `XhciCtlStop`, `XhciCtlClose` and `XhciCtlRelease`, in a file written new, `candidate/xhci98/xhci_ctl.c`, each with its entry's statement in the contract's words, as `XhciTimersRun` is `RdcuCtlDeferred`'s interim form (record 0034, question 64); the calls they still make to the host go through the interim seam, each named in section 8's inventory with the move that removes it. The pre-pass is `XhciCtlPrePass`, called by the host's work loop until `RdcuCtlWork` exists.

## 3. The four entries

Common to all four: the core's state is the one `RdcuCtlCreate` made (record 0006, choice A); none allocates or frees it. The host calls none of them while a work entry of the controller runs or is parked, nor two of them at once (G4, decided: "The host guarantees it"). The locks are the contract's (record 0006, "The lock hierarchy"); the timer table's lock is the core's own, innermost (record 0034, 4.2). "Waits" means `RdcuSvcSleep` or `RdcuSvcEventWait`, each ended early by the cancel word as `rdcuhost.h` says; a stall is not a wait.

### 3.1 `RdcuCtlStart(ctl, start, started)`

**Context:** work; no contract lock held on entry; the host holds its power gate (it is a power entry for G4). **May wait.**

**Before it, the host** has created the controller, poll and staging locks, cleared the cancel word, mapped the windows, connected the interrupt (or decided on polled delivery) and set up what `RDCU_START` names.

**Steps, in order:**

1. The extension reset by the stated inventory (record 0006, choice A, "What each start resets and keeps"), never the whole state; the quirks at their defaults; the counter block started (its "not read" words; the start number stays the host's); the enumeration's start; the statistics; the poll's start decision unknown.
2. The settings read from `start` (`RDCU_START.Settings`, the command timeout among them, record 0033); an omitted entry fails the start with `RDCU_E_PARAM` before anything is acquired.
3. The core's DMA: the event ring and the controller block through `RdcuSvcDmaAlloc` (in the interim, the host's common buffer handed in by the seam, section 8); staging's pool opened in two parts: its slabs, control slab and windows allocated at work context with no lock held, as `HcdStageOpen` allocates today (rdc-usb-windows `rdcu_hcd_stage.c` 762-770 at `fa5c0a5`, PASSIVE_LEVEL), then the pool published (its admission words, capacity and counts) under the controller lock with the staging lock inside it, in one hold with no allocation in it.
4. The timer table opened (`XhciTimersOpen`), the kept queue reset (`RdcuKeptReset`, record 0038), the poller opened in its role (record 0034, step 4).
5. **Step point `RDCU_STEP_BEFORE_RESET`** (question 142): the host routes the connectors to the xHCI (the port switchover) and answers `RDCU_OK` or a refusal.
6. `XhciCommandInit`, then `XhciInitController`: its waits bounded as xHCI98 has them (the firmware handoff, the halt, HCRST and CNR, the port power settle), each a stall or a `RdcuSvcSleep`.
7. The tolerance, firmware, quirk and stream values applied, the start generation advanced, `STARTED` set under the controller lock.
8. **Step point `RDCU_STEP_BEFORE_ENABLE`**: the host repairs the line's route, enables INTx for a line, or makes mode 4's readiness and lifts its bar; a refusal fails the start here.
9. `XhciEnableInterrupts`, unless the delivery is polled, called with no lock held: it takes the controller lock itself for its decision and its writes (`candidate/xhci98/xhci_evt.c` 1151 at `42dac30`), so a caller holding it would wait on itself.
10. The frame sampler and the tolerance clock armed (`XhciFrameTimerStart`, `XhciTolClockStart`).
11. Admission opened under the controller lock; `started` filled (the deferred period, the work period, `XHCI_TIMER_COUNT`, the work stack wanted).

**Locks:** the controller lock for steps 7 and 11 and for staging's publication in step 3, the staging lock inside it for that publication alone (no allocation under either); in step 9 the controller lock is taken by `XhciEnableInterrupts` itself, never by its caller; the table lock inside the arms; none across a wait, an allocation or a step point.

**What it waits for:** the controller, within `XhciInitController`'s bounds; nothing of the host's.

**How it fails:** a status, `RDCU_E_PARAM` (step 2), `RDCU_E_NOMEM` (step 3), the host's refusal at a step point, or `RDCU_E_FAILED` with the init's step and status recorded (`InitStep`, `InitStatus`). What a failed start leaves, and the order in which the rest is undone, is the failed-start handshake of section 3.5: inside the entry the core stops what may touch the controller or the interrupt (the controller, the poller, the controller's timers) and frees nothing of its DMA; the host then hands the connectors back and disconnects and drains the interrupt; then `RdcuCtlClose`, the host's drain of its delivery, and `RdcuCtlRelease`, which frees or keeps. A failed start opened no admission, so it accepted no transfer and makes neither `RdcuSvcXferKept` nor `RdcuSvcKeptDone` (record 0038). It leaves `ctl` valid for `RdcuCtlDestroy` or another start (question 147). The host makes no `RdcuCtlStop` after a failed start. After `RDCU_OK`, a step of the host's own that fails later (the controller thread not made, mode 4's No Op not seen) is undone by the whole stop order: `RdcuCtlStop`, steps 4 and 5, `RdcuCtlRelease`, as `hcdStartBody` calls `hcdStopBody` today.

### 3.2 `RdcuCtlStop(ctl, gone)`

**Context:** work; no contract lock held on entry; the host holds its power gate from just before the call until its handler of `RDCU_STEP_HALTED` lets it go (below). **May wait;** its own waits are ended by gone only.

**Before it, the host,** in this order: has stopped its fine timer early and moved the suspend epoch (`HcdSuspControllerDownLocked`, which stays with the suspend executor); set the cancel word to stopping (or gone); called the work entry until it returned idle and, on a host with a thread, joined that thread (today `hcdThreadStop`); and only then entered its power gate. The gate is never taken before the join: the work thread holds the gate across each call of the work entry (question 140), so a thread already committed to a pass may be waiting for the gate, and a stop that held it while waiting for that thread to exit would wait for ever. This is today's order (`hcdStopBody`: the thread joined at rdc-usb-windows `rdcu_hcd_ctl.c` 5743, the gate entered at 5761, at `fa5c0a5`).

**Steps** (record 0006, "The order", steps 1 to 3):

1. **Admission closed**, under the controller lock: `RdcuXferSubmit` refuses, staging hands out nothing, no command is issued but the stop's own. The watchdog, the frame sampler and the tolerance clock shut (`XhciTimersShut(XHCI_TIMERS_CONTROLLER)`), called again after a `RdcuSvcSleep(1)` until no callback of theirs runs. The retry's burst ended (`HcdRetryStop`'s body). The poller revoked, closed (waiting until no poll run is active, then the poll lock taken and dropped once) and its owed retirement contained, or recorded uncontained (`LineRetireState`). From here the core calls no `RdcuSvcIrqSync`.
2. **The hardware stopped or fenced.** With the windows mapped, `XhciDisableInterrupts`, called with no lock held since it takes the controller lock itself (`xhci_evt.c` 1246 at `42dac30`), then `XhciStopController` with its bound. Proven: the halt read. Not proven (the bound passed, all ones read, the wait ended gone, or `gone` given): the retention of section 5. With `gone`, the core also asks `RdcuSvcBusMasterOff` once (record 0018's "fence, then abort"): `RDCU_OK` is a fence, and transfers on client pages end as cancelled at step 3 rather than held; the memory stays kept, as a fence is not a halt (`rdcuhost.h`, `RdcuCtlStop`).
3. **Step point `RDCU_STEP_HALTED`**: the host, still inside its power gate, first marks its lifetime not started (on WDM `ControllerStarted` cleared, which its power paths read under the gate, `rdcu_hcd_power.c` 429 at `fa5c0a5`, and which `hcdStopBody` clears inside the gate today, `rdcu_hcd_ctl.c` 5767), then hands the connectors back (the port switchover's end), and then lets its power gate go, as `hcdStopBody` leaves it before the devices go today; a power request that waited for the gate finds nothing started and touches no hardware. The core's own started word, which the poller's containment at step 1 reads, is cleared by the core at the end of step 1, after that containment. Its answer is ignored: the stop does not fail.
4. **The transfers retired.** Every device dropped (in the interim, the host's `HcdEnumDrop` through the seam, until the enumeration moves, task 4.5): each transfer taken off the rings and pipes once and queued as cancelled, its callback run later outside every lock (section 3.4; record 0006, "Where the callbacks of a stop run"). Unproven and not fenced: a transfer that gave the controller client pages is held (`RdcuKeptHold`, record 0038), a transfer staged through the core's own memory completes as cancelled from that memory (today's `HcdIoParkCloseAll` with staging on).
5. **Staging drained** (question 144): its admission closed at step 1; its copies in flight and its two timers' callbacks waited out (owners to 0), the retry and hold still served by deferred runs, since the table stays open for them; then those two timers shut.

**Returns** `RDCU_TRUE` when the halt was proven, `RDCU_FALSE` otherwise, the core having called `RdcuSvcDmaKeep`. It cannot otherwise fail.

**What it waits for:** callbacks of the shut timers; the poll run; the halt, within its bound; staging's owners. Never the host's threads, which the host joined before.

**After it**, deferred runs may still come (the host's ISR DPC, the one delivery): they find admission closed, run the queued callbacks and tell kept transfers (record 0038, question 118). No kept transfer is told from `RdcuCtlStop` itself.

### 3.3 `RdcuCtlClose(ctl)`

**Context:** any; never waits; cannot fail. **Before it**, the host has done step 4: the interrupt disconnected and every `RdcuCtlInterrupt` waited out.

**Steps:** the timer table closed (`XhciTimersClose`: no arm made, no run serves anything); the core's closed word set by `RdcuSvcAtomicXchg`, so that the deferred entry (in the interim, the core's part of the host's ISR DPC, and `XhciTimersRun`) returns at once from here; no `RdcuSvcKick`, `RdcuSvcWakeWork` or `RdcuSvcDeferAt` asked after it, and no kept hold made (`RdcuKeptHold` is never called after the close, record 0038, section 4).

**After it**, the host does step 5: closes its own delivery (`XhciDeferClose`, and in the interim its ISR DPC's `DpcClosed`), discards a kick or wake owed, waits until no run is queued or running (record 0034, 4.1), and gives back a resolution held by `RdcuSvcTickWant`.

### 3.4 `RdcuCtlRelease(ctl)`

**Context:** work; no contract lock held; no deferred run can be running (step 5 done). **May wait** (`RdcuSvcDmaFree`). Cannot fail.

**Steps:**

1. Every completion still queued run, from this work context, outside every lock (record 0006, "Where the callbacks of a stop run").
2. `RdcuKeptEnd`: every kept transfer still queued told through `RdcuSvcXferKept`, then `RdcuSvcKeptDone` once (record 0038, question 117).
3. Staging's close; the event ring, the controller block and every other block of the core's freed by `RdcuSvcDmaFree` when the halt was proven, left to `RdcuSvcDmaKeep` otherwise (never freed).
4. The start's other resources released; the lateness and counter words kept for the snapshot.
5. No service of the controller called after it returns, until a later `RdcuCtlStart` or `RdcuCtlDestroy`. `ctl` stays valid.

**After it**, the host drains its DMA maps and unmaps the windows.

After a failed start (section 3.5) it runs no completion and makes no `RdcuKeptEnd`, so neither `RdcuSvcXferKept` nor `RdcuSvcKeptDone`: the core knows the start failed (admission was never opened) and its release frees, or leaves kept, only what that start acquired.

### 3.5 The failed start's handshake

A failed `RdcuCtlStart` keeps today's order (rdc-usb-windows `hcdStartBody` 5595-5622 and `hcdRelease` 5249-5317 at `fa5c0a5`: the controller stopped, the connectors handed back at 5602, then the poller closed at 5256, the interrupt disconnected from 5258, the ISR's DPC closed and drained at 5294, the timers drained, and only then the DMA freed from 5306 and the BAR unmapped), and never calls the normal stop:

1. **Inside the entry, the core:** from step 6 on, `XhciStopController`, unproven the retention of section 5; the poller closed, waiting until no poll run is active (it must be closed before the host disconnects the interrupt, which its move to polling reaches through `RdcuSvcIrqSync`); the watchdog, the frame sampler and the tolerance clock shut, called again until no callback of theirs runs (`XhciTimersShut`; closing the table would not wait out a run already inside it, `xhci_timers.c` `XhciTimersClose` on `8090c86`); staging's admission closed. It frees no DMA block and does not close the table; it returns the failure. From its return it calls no `RdcuSvcIrqSync`.
2. **The host:** hands back the connectors it routed at `RDCU_STEP_BEFORE_RESET`, when it routed them (on WDM `hcdPswEnd`, before any release); disconnects the interrupt and waits out every `RdcuCtlInterrupt` (step 4).
3. **`RdcuCtlClose`**, then the host's step 5: its delivery closed and drained, its ISR's DPC count waited to 0, a resolution given back.
4. **`RdcuCtlRelease`**, in its failed-start form (section 3.4): staging drained and closed, the core's DMA freed when the controller was never started or its stop was proven, left kept otherwise; no completion, no kept notice.
5. **The host** drains its DMA maps, closes its adapter and unmaps the windows.

A start that failed before it acquired anything (step 2) leaves the handshake nothing to do but the calls, which the host still makes, so that it has one path. The contract states the handshake (section 7).

## 4. Recovery and containment

**The failure transition** stays where it is: in the core (`xhci_reset.c`), which masks, declares once, records the reason and place, holds a left command's debt and calls `RdcuSvcReportFailed` (record 0006, choice 7). `HcdControllerFail`, the host's answer to a failed resume, becomes the core's: `RdcuCtlResume` makes the transition itself when its reinitialization fails.

**The host's part** is to wake the work entry (`HcdThreadWake`) and nothing else.

**The pre-pass.** At a call of `RdcuCtlWork` that begins a pass (no sequence parked), before the pass, the core runs in this order, as `hcdPoll` does: the health poll and its escalation (a request through the transition), the counters' poll, the recovery, the terminal release, the poller's thread pass, the containment, the retry's step. It runs in work context with the host's power gate held by the host for the whole call (question 140): none of the bodies takes a gate, and the re-entry that record 0006, "What must be fixed", item 13 (a), warns of cannot arise. The checks the bodies made on host state under the gate become the core's or the host's guarantee:

| Read today | Becomes |
|---|---|
| `DevicePower == PowerDeviceD0`, `!SuspendedInD0` | no work entry runs while suspended (G4; record 0007, "The transition waits"), and the core's own `XHCI_EXT_FLAG_SUSPENDED` |
| `PnpState` not surprise removed or removed | the cancel word: with it set no work entry runs a pre-pass |
| `Msg4Barred`, `Msg4Lost` (mode 4) | a host word given to the core through the seam until mode 4 is settled for the contract; mode 4 stays in rdc-usb-windows (record 0006, "Decided": `xhci_msg4.c` stays) |
| `HcdTolNow` | the tolerance clock's count, the core's (record 0034, step 3) |

**The recovery's body** is `hcdRecover`'s, gate-free: the admission, the deferral, the pacing, the window, the poller revoked and contained, `XhciRecoverController`, the continuations (the reset settled with `RdcuSvcSleep` steps, Bus Master Enable put back through `RdcuSvcPciRead` and `RdcuSvcPciWrite`), the charge, the latch, the poller granted. `XhciRecoverController` keeps its stall-only waits by its own mark, `InitBelowPassive`, set for its length as today, and is no longer raised (question 141): work context may not raise, and the mark, not the level, is what keeps its waits stalls and its configuration access out (`xhci_hw.h`, `XhciRecoverController`). `XhciFailClosedDma`'s rule for the recovery stays: inside it nothing is reclaimed, so an unproven stop there is counted (`DmaFailClosedDeferred`), not kept.

**The terminal release** (`hcdTerminalRelease`'s body) invalidates every slot once with the halt read for its proof; unproven, the invalidation's drain takes the containment's proof below first and, failing it, keeps.

**The containment** (`hcdContain`'s body): the admission (tolerance on, readable, started, not suspended, the cancel word clear), the all-ones step, then: latched failed and unreadable under the controller lock; the proof, by the core's own configuration access (question 143): the Command register read, Bus Master Enable cleared and read back clear, a read of all ones no proof; the tunnel proof as `hcdContainProof` has it. With a proof every device dropped and its transfers ended. Without one: the retention of section 5 first, then every device drained with every transfer on client pages held (`RdcuKeptHold`) and told by the next deferred run, the hold having asked one (record 0038, section 4).

**The backstop** (`HcdCtlBackstopTick`) becomes the core's, called by the tolerance clock's callback before it re-arms; it queues the deferred run through `RdcuSvcKick` in place of the host's DPC insertion. Mode 4's watchdog inside it is reached through the seam, as above.

## 5. Where record 0034's DMA retention and record 0038's kept transfers plug in

**The retention** (record 0034, step 5: `HcdSvcDmaNotStopped` made the core's, staging's admission closed in the core, the host told through `RdcuSvcDmaKeep`) is the one path for every proof that fails:

| Where | Today | Here |
|---|---|---|
| A refused start's stop | `XhciFailClosedDma`, `HcdSvcDmaNotStopped` | section 3.1, the unwind |
| `RdcuCtlStop`, step 2 | the same | section 3.2 |
| The containment without a proof | `HcdSvcDmaNotStopped`, `CommonBufferPinned` | section 4 |
| The terminal release, unproven | `HcdEnumService`'s proof, then the pin | section 4 |
| `RdcuCtlHalt` not seen (record 0018) | the same | unchanged, through the same path |
| The in-place recovery | counted, not kept | unchanged (section 4) |

The retention is made before any hold that follows it, so a host told of a kept transfer has already been told that the memory is kept.

**The kept transfers** (record 0038; the helper `src/common/rdcukept.c`):

- `RdcuKeptReset` in `RdcuCtlStart`, step 4, before admission opens.
- `RdcuKeptHold`, the controller lock held, wherever a transfer on client pages is held: `RdcuCtlStop` step 4 when unproven and not fenced; the containment without a proof; the terminal release's drain without a proof; an invalidation of `HcdEnumService` without a proof (the enumeration's, through the seam until task 4.5).
- `RdcuKeptTell` from the deferred run after its completions (in the interim, the core's part of the host's ISR DPC; `XhciTimersRun` does not tell, since the tell is the completions' path, record 0038, question 118).
- `RdcuKeptEnd` in `RdcuCtlRelease`, step 2.

A held transfer is held once for its submission (the helper's precondition): each of the places above decides under the controller lock between holding and completing.

**In the interim** the core's records are not `RDCU_XFER`s, so each record the core may hold (the transfer record of `xhci_rec.h`) carries a shadow `RDCU_XFER` (question 145): filled under the controller lock at the hold (its `Context` the host's request, `Status` and `Actual` written by the helper, `Core[7]` the helper's link), given to `RdcuSvcXferKept` as record 0038 allows ("a copy valid for the call only"), the record and the request it stands for retained for the run. 112 bytes more per record on x86, 176 on amd64, bounded by the records outstanding.

## 6. What each host must do

| Host | Start | Recovery | Stop, close, release | Kept and retained |
|---|---|---|---|---|
| rdc-usb-windows, WDM (`src/wdm`) | `hcdStartBody` keeps its own steps (resources, delivery, BAR, adapter, connect) and calls `RdcuCtlStart`; `RdcuSvcCtlStep` defined: before the reset the port switchover's route, before the enable the route repair, INTx or mode 4's readiness; after `RDCU_OK` its threads, the isochronous interface and mode 4's No Op, a failure there undone by the whole stop order; a failed `RdcuCtlStart` undone by section 3.5's handshake (`hcdPswEnd`, the disconnect and the DPC drain, `RdcuCtlClose`, the delivery's drain, `RdcuCtlRelease`, the adapter and the BAR) | `RdcuSvcReportFailed` wakes the thread; the thread holds its power gate across each call of the pre-pass and the pass (question 140); `hcdRecover`, `hcdTerminalRelease`, `hcdContain` and `HcdControllerFail` go | the fine timer stopped early, the suspend epoch, the cancel word, the work entry run to idle and the thread joined, then the gate entered, `RdcuCtlStop`; at `RDCU_STEP_HALTED` `ControllerStarted` cleared, the port switchover's end and the gate left; the idle callbacks, the completion workers and the fine timer joined; the interrupt disconnected and its DPCs out (step 4); `RdcuCtlClose`; `DpcClosed` and the count, `HcdTimersEnd`'s delivery part, the resolution given back (step 5); `RdcuCtlRelease`; the DMA maps, the adapter, the BAR | `RdcuSvcXferKept` ends the request's count and keeps it with its IRP and maps for the run; `RdcuSvcKeptDone` closes the start's account; `RdcuSvcDmaKeep` keeps the common buffer and adapter, and the extension at removal (record 0006, choice A) |
| rdc-usb-windows, NT 3.1 to 4.0 (`src/nt`) | when the xHCI core on the contract reaches it (task 4.10): the same shape as WDM, a system thread, a DPC, `KeSynchronizeExecution` for `RdcuSvcIrqSync`; the step points answered with nothing to do (no port switchover, a line connected by the host) | as WDM | as WDM, with its own gate | as WDM; its memory is not given back at unload while kept (record 0015) |
| rdc-usb-windows, the Windows 95 VxD (`src/vxd`, with record 0035's helpers) | no thread: the work entry on the helpers' parked stack (record 0007), the start a work call from it; step points as NT | a wake schedules the work entry after the deferred run unwinds (`rdcuhost.h`, `RdcuSvcWakeWork`); the gate is the executor's running and parked guard | the cancel word ends a parked sequence; the work entry run to idle on the stack; step 4 unhooks the IRQ (VPICD); `RdcuCtlClose`; the global time-out cancelled and a scheduled event waited out (record 0034, 4.4); `RdcuCtlRelease` | as NT; a VxD that is unloaded with memory kept keeps it allocated or fences, and logs which (record 0015) |
| rdc-usb-dos | no thread: as the VxD, its own switch (record 0007); `RDCU_START` with its tick | the same, at the work loop's next turn | as the VxD; the timer hook stops pumping at step 5 and drains the run in progress | a resident driver keeps kept memory resident; one that exits fences through `RdcuSvcBusMasterOff` and logs it (record 0015) |
| The build host's fake (`tests/host`) | records each call and its context; answers each step point as the test asks | drives the pre-pass with a modelled clock | records the order of every call and asserts it | records each notice with the lock state |

What every host must keep, whichever it is: no work entry while one of the four entries runs; the stop order's steps 4 and 5 between `RdcuCtlStop` and `RdcuCtlRelease`; no `RdcuCtlStop` after a failed start; the whole stop order after an `RDCU_OK`; never freeing what `RdcuSvcDmaKeep` or `RdcuSvcXferKept` keeps.

## 7. The contract's change (version 0.5)

`RdcuSvcCtlStep(host, step)`, a service the host defines (question 142):

- `step`: `RDCU_STEP_BEFORE_RESET` (1), `RDCU_STEP_BEFORE_ENABLE` (2), `RDCU_STEP_HALTED` (3); other values reserved.
- Called by `RdcuCtlStart` at the first two and by `RdcuCtlStop` at the third, once each per call that reaches it, in that order.
- Context: work, from inside the entry; no contract lock held; may wait. The host may not call into the controller from it but to read a status, and may not run the work entry.
- Returns `RDCU_OK`, or an error that fails the start at the point (its unwind as section 3.1); at `RDCU_STEP_HALTED` the value is ignored.
- A host with nothing to do at a point returns `RDCU_OK`.

With it, the statements of `RdcuCtlStart` and `RdcuCtlRelease` (comments only) take the failed-start handshake of section 3.5: a failed start leaves its DMA and its staging to `RdcuCtlRelease`, having stopped the controller, closed the poller and shut the controller's timers; the host then disconnects and drains the interrupt and calls `RdcuCtlClose`, drains its delivery and calls `RdcuCtlRelease`, never `RdcuCtlStop`; that release runs no completion and makes no kept notice (record 0038: "A start that failed makes neither call").

`RDCU_CONTRACT_MINOR` to 5, "0.5: RdcuSvcCtlStep, the failed start's handshake (record 0039)"; `tests/compile/contract_host.c` defines it; record 0006's entries' table gains a line. rdc-usb-windows is updated with it (`AGENTS.md`, "A change to `src/include`"): its definition in `src/wdm`, and in no other host until that host links a core that calls it.

## 8. The interim seam's inventory

The calls the four entries and the pre-pass still make to the Windows host through the seam, each with what removes it:

| Call | Removed by |
|---|---|
| The common buffer handed in, `HcdDmaOpen`'s | choice 6's move of the core's allocations to `RdcuSvcDmaAlloc` |
| `HcdEnumDrop`, `HcdEnumContain`, `HcdEnumService`'s invalidation drain | task 4.5, the enumeration's move |
| `HcdIoParkCloseAll` | task 4.4, the transfer model |
| Mode 4's words and watchdog (`Msg4Barred`, `Msg4Lost`, `HcdMsg4*Locked`) | a decision on mode 4 for the contract; it stays in rdc-usb-windows meanwhile |
| The injection's hooks (`HcdInj*`) | the hook table (G17) |
| `HcdSvcCtlStep` until the candidate moves; then `RdcuSvcCtlStep` | task 4.2 |

## 9. The order of the code commits

Each a commit pair as before (this repository, then rdc-usb-windows), after record 0034's steps 4 (the poller) and 5 (the retention) are merged, since the stop calls both; each with the checks of section 10; a Windows 98 SE reading after each that changes behaviour.

1. **The contract at 0.5** (question 142): `rdcuhost.h`, `contract_host.c`, the eleven compiles; rdc-usb-windows's `RdcuSvcCtlStep` defined and not yet called.
2. **The kept helper in the candidate** (question 145): the shadow in the record, `RdcuKeptReset` at the host's start, `RdcuKeptTell` from the deferred run, `RdcuKeptEnd` in the host's release, no hold yet; `src/common/rdcukept.c` linked by `src/wdm`; rdc-usb-windows's `RdcuSvcXferKept` and `RdcuSvcKeptDone`. Until commit 5 moves the start, the host's release (`hcdRelease`) also undoes a failed initialization (`hcdStartBody`'s refusal path calls it, `rdcu_hcd_ctl.c` 5603 at `fa5c0a5`); so `RdcuKeptEnd` is called there only for a start that succeeded, by a word the host sets when `hcdStartBody` returns success and clears at the release, and a failed start makes neither `RdcuSvcXferKept` nor `RdcuSvcKeptDone` (record 0038, section 3). Its test: a start failed at that stage (the init refused) and released, with no `RdcuSvcKeptDone`; a start that succeeded and stopped, with one.
3. **The pre-pass** (questions 140, 141, 143): `XhciCtlPrePass` with the recovery, the terminal release, the containment and the backstop; the holds of the containment and the terminal release; rdc-usb-windows's thread holding its gate across the call, `hcdRecover`, `hcdTerminalRelease`, `hcdContain`, `HcdControllerFail` and `HcdCtlBackstopTick` gone.
4. **The stop, the close and the release** (question 144): `XhciCtlStop`, `XhciCtlClose`, `XhciCtlRelease`, the stop's holds; rdc-usb-windows's `hcdStopBody` and `hcdRelease` reduced to the host's steps around them.
5. **The start** (question 147): `XhciCtlStart` with its two step points and section 3.5's handshake, which replaces commit 2's guard; rdc-usb-windows's `hcdStartBody` reduced to its own steps.

The record's own entries and rows (this record, the index, the roadmap) are committed before the first.

## 10. How it is tested

**On the build host** (`tests/host`, a fake host that records every service call with its context and the locks held; a modelled clock):

- The start: each failure point in turn (a setting omitted, an allocation refused, each step point refused, the init refused with the stop proven and unproven), each followed by the handshake of section 3.5: the poller closed and the controller's timers shut before the entry returns, no DMA freed before the host's disconnect is recorded, the connectors handed back before any release, no `RdcuCtlStop`, no `RdcuSvcIrqSync` after the entry returns; then nothing left acquired but what is kept, `RdcuSvcDmaKeep` exactly when unproven, no `RdcuSvcXferKept` or `RdcuSvcKeptDone`, the state valid for destroy and for another start; a success: the step points once each in order, admission opened last, the interrupts enabled only after `RDCU_STEP_BEFORE_ENABLE`; the fake host's lock check fails a call of `XhciEnableInterrupts` or `XhciDisableInterrupts` made with the controller lock held, and an allocation made with any contract lock held.
- The pre-pass: the recovery's admission, deferral, pacing, window and latch decisions; the continuations; no gate taken; the containment's proof (Bus Master Enable read back clear; a read of all ones no proof) and, without it, `RdcuSvcDmaKeep` before the first hold and the hold telling by the next deferred run.
- The stop's entry and the gate, on a model of the WDM host's thread and gate run on the build host: a work thread that has committed to a pass and waits for the gate while the stop begins; the stop sets the cancel word, runs the work entry to idle and joins the thread before it takes the gate, and both finish; with the order altered (the gate before the join) the model reports the wait that never ends, caught by a bound. And `ControllerStarted` read by a modelled power request that waits for the gate: clear when it gets the gate.
- The stop: the order of record 0006's steps 1 to 3 as recorded calls (the controller timers shut before the poller's close, the poller closed before the disable, no `RdcuSvcIrqSync` after step 1, `RDCU_STEP_HALTED` after the halt and before the first drop, staging's drain last); proven, unproven, gone with the fence done and refused; no `RdcuSvcXferKept` from inside `RdcuCtlStop`; a deferred run between the stop and the close running the callbacks and the tells.
- The close: no `RdcuSvcKick`, `RdcuSvcWakeWork` or `RdcuSvcDeferAt` after it; a deferred run after it returning at once.
- The release: the completions before the tells, the tells before `RdcuSvcKeptDone`, `RdcuSvcKeptDone` once, `RdcuSvcDmaFree` only when proven, no service after it returns.
- Mutants, each to be caught: the gate taken before the join; `ControllerStarted` cleared after the gate is let go; the interrupt enable or disable called under the controller lock; a failed start freeing DMA before the disconnect, or skipping the connectors' hand-back; commit 2's guard removed (a failed start making `RdcuSvcKeptDone`); the retention after a hold; a tell from the stop; the table closed before staging's drain; admission opened before the enable; a step point skipped; `RdcuSvcKeptDone` from a failed start; the gate taken inside the recovery; a read of all ones taken as a proof; a free after an unproven halt.

**The checks:** the candidate's (`strip_compare.py`, `ranges.py check`, citations, every file compiled alone with no kit header), its host suites, `scripts/build.ps1`, the contract's eleven compiles at 0.5; rdc-usb-windows's arrival check, its build and host suites, the four images and their imports.

**Readings,** each called by what it was read on (an emulator reading so called, a single reading so called): Windows 98 SE after commits 3, 4 and 5: a start and a stop in Device Manager, in line and in polled delivery (`RdcUsbInterruptMode` 2); a recovery and a containment driven by the test build's faults; an unproven stop (`XhciQemuStageFault` bit 0) with a kept transfer told; a surprise removal. Each reading records the order of the stop's notes and the counters it changed.

## 11. What stays

Every bound, rule and order of xHCI98's sequences: the init's steps, the recovery's admission, pacing, window and continuations, the containment's interval and proof, the stop's halt and its bound. The default delivery. The Windows host's power gate, threads and presentation. The failure transition's place. The meaning of every existing service and entry of the contract. What changes, stated: the recovery is no longer raised (question 141); the port switchover's end and the device drop keep their order through the step point; a removed controller is fenced at its stop (record 0018) where the host says gone.

## 12. Questions for the maintainers

Numbered from 140. Each decided under the maintainers' standing instruction, its recommended option, (a), taken, [an independent review] checking it and agreeing ("Decided" above); question 146 as revised.

**Question 140: the power gate and the recovery (record 0006, "What must be fixed", item 13 (a)).**
- (a) The host holds its gate across every `RdcuCtlWork` call; the pre-pass (recovery, terminal release, containment) runs inside it, its bodies split from the gate's acquisition and taking none; the host-state checks made under the gate become the work entry's guarantees (no work entry while suspended, the cancel word) (recommended: one rule for every host, no gate service in the contract, and the re-entry cannot arise).
- (b) The work entry keeps a pre-pass outside the gate, the core taking the host's gate through a new service: a host gate in the contract, and the core waiting on a host lock.
- (c) A separate entry, `RdcuCtlRecover`, the host calls under its gate at a pass boundary: a fifth entry, and the containment and the terminal release with it.

**Question 141: the recovery's raised level.**
- (a) The recovery runs in work context with `InitBelowPassive` set for its length as today, its waits stalls by that mark, no raise (recommended: work context may not raise, and the mark is what keeps the sequence bounded; the deferred entry may run beside it on another processor today already).
- (b) Its waits rewritten as sleeps: a change of timing, for a record of its own.

**Question 142: the host's steps inside the start and the stop.**
- (a) One upcall, `RdcuSvcCtlStep(host, step)`, at three points (before the reset, before the enable, after the halt), contract 0.5 (recommended: today's order kept exactly, the steps that are the host's stay the host's, and a host with nothing to do returns `RDCU_OK`).
- (b) The start split into two entries (to before the enable; then the enable and admission): a fifth entry, a failure between them a full stop, and the stop's point still unmet.
- (c) The host's steps moved before the start and after the stop: no contract change, but the route repair before the init and the hand-back after the drop, an order today's does not have.

**Question 143: the containment's proof.**
- (a) The core's own Command register, through `RdcuSvcPciRead` and `RdcuSvcPciWrite`, a read of all ones no proof, as `hcdContainProveBme` (recommended: the stricter rule kept, no service added).
- (b) `RdcuSvcBusMasterOff`, whose "gone from the bus" answers `RDCU_OK`: weaker than today's.

**Question 144: where staging's drain goes.**
- (a) At the end of `RdcuCtlStop`, the table still open for staging's two timers, which deferred runs serve while the stop waits (recommended: `wt/move-7` closes the table only after staging's drain; the stop may wait, and the close may not).
- (b) In `RdcuCtlClose`: it may not wait.
- (c) In `RdcuCtlRelease`, the table kept open past the close: against the close's statement.

**Question 145: record 0038's helper in the interim xHCI core.**
- (a) A shadow `RDCU_XFER` in each record the core may hold, the helper unchanged, the notice given the shadow (recommended: the rules written once, as record 0038's question 120 chose; the cost is bounded).
- (b) A queue of the core's own records in the candidate, the helper's rules written again.
- (c) Nothing until the transfer model moves (task 4.4), held requests staying parked host-side as today, told by the host at its release: a drain on a kept transfer waits for the stop.

**Question 146: the order of the commits.**
- (a) As section 9: the contract, the helper (its `RdcuKeptEnd` in the host's release guarded to a start that succeeded, since that release also undoes a failed initialization until the start moves, with a test of a failed start at that stage), the pre-pass, the stop with the close and the release, the start (recommended: the smallest behaviour first; the stop needs the helper's tell; the start is the most entangled with the host).
- (b) The start first, as the order of a controller's life.
- (c) All in one pair.

**Question 147: a start after a start or stop that was not proven.**
- (a) Allowed: the kept blocks stay kept for the run and are never reused, the new start allocating its own; its HCRST ends the old mastering, which is not taken as a proof (recommended: `RdcuSvcDmaKeep` already keeps them for the run, so another start leaves the obligation safe, as record 0006, choice A, asks).
- (b) Refused for the rest of the run (`RDCU_E_REFUSED`): a controller lost until the next boot for one unproven stop.

## 13. As built

Built on branch `wt/move-8` of this repository and of rdc-usb-windows, commit pairs in section 9's order, each pair with the checks of section 10:

| Commit | This repository | rdc-usb-windows |
|---|---|---|
| 1. The contract at 0.5 | `24121ce` | `5b1878f` |
| 2. The kept helper in the candidate | `0f9d394` | `f83d7f0` |
| 3. The pre-pass | `423bec4`, its test `35e09f3` | `af63e2a` |
| 4. The stop, the close and the release | `48762d7` | `7c5445a` |
| 5. The start | `ece801b` | `ce9f8d8` |
| Both branches with their dev merged | `87a9e2f` | the merge, pinning `87a9e2f` |
| Corrections after the build | `042e2dd` | `6ca6eab` |
| Both branches with their dev merged again | `3b6b884` | the merge, pinning `3b6b884` |

The four entries are `XhciCtlStart`, `XhciCtlStop`, `XhciCtlClose` and `XhciCtlRelease` in `candidate/xhci98/xhci_ctl.c` (written new, a `new_files` entry of `hcd-ranges.json`), with `XhciCtlStartReset`, the start's first step, and `XhciCtlPrePass`, `XhciCtlBackstopTick`, `XhciCtlResumeFailed`, `XhciCtlProof`, `XhciCtlHoldLocked` and `XhciCtlHoldDevice`; `xhci_ctl.h` declares them and the interim seam's calls to the host (section 8's inventory, with the host's words and steps the bodies still reach). What the interim build does where the record leaves it to the interim, each a question below:

- The pre-pass reads the host's power and presence words through the seam where the bodies read them under the gate (question 241), and runs the health poll with no raise (question 240). The host holds its gate across the pre-pass and the pass (question 140); the bodies the host keeps that took the gate themselves (the poller's thread pass, the retry's step, mode 4's thread half and look) no longer take it, and the test build's hooks run before the host takes the gate.
- The holds are made in one place, the drain of a device on kept memory with staging off (`HcdIoDeviceDrain`, which the containment, the terminal release, the stop and an unproven invalidation all reach), each record of the device's pipes once for its submission, after the retention its caller made first. Who owns a record is decided under the controller lock: a record already retired to the done list is left to its completion; any other is held, and from the hold the host's completion pass skips it should it reach the done list later (`XhciCtlKeptLocked`), so a transfer is told kept or completed, never both. The kept queue's end is the host's to make (`HcdCtlKeptEnd`, from the release), so that it, like the host's tells, runs beside no completion pass of the host's, which runs completions from more than one place. The shadow's use is that one function (`XhciCtlHoldLocked`), so that record 0047's slice 6 can drop it for a record whose `Client` is the contract's transfer already (record 0047, question 256).
- The start's first step is made at the host's top, before the host reads its settings into the extension (question 243); `XhciCtlStart` runs from the poller's open to admission, the host keeping its resources, DMA, staging's pool and the timers' delivery before it (question 242).
- The backstop counts a drain whenever it asks a deferred run, `RdcuSvcKick` returning nothing (question 244).
- A stop given gone retains first, then asks `RdcuSvcBusMasterOff` once, whose `RDCU_OK` sets `StopFenced`, which the device drain reads to end transfers on client pages rather than hold them; the Windows host never says gone (its question 341).

Its host tests are `tests/host/test_xhci_ctl.c` (with the hold and a completion pass interleaved) and `tests/host/test_xhci_gate.c`, section 10's third item: the stop's entry and the power gate on a model of the WDM host's thread, gate and power requests, every interleaving explored, its two altered orders (the gate taken before the join; `ControllerStarted` cleared after the gate is let go) each caught; and the WDM host's gate between its completion passes and its kept notices, owed passes made in steps that may enter again, a tell arriving at any step, the kept queue's end. The model shows that no wait goes on for ever and that no owed pass is lost or made twice; it does not bound how long a completion waits behind tells asked one after another without end, each tell deferring the passes that meet it. That is acceptable because tells come only from transfers the core holds, at a stop or a containment, once each, so they are few and finite. The start's two entries are called inside the host's power gate, as their context says. The checks, images and readings are in rdc-usb-windows's `docs/testing/executor-move-start-stop.md`.

**Questions the build met.** Numbered from 240.

**Question 240: the health poll's level in the pre-pass.**
- (a) Work context with no raise: the poll takes the controller lock for every read and write it makes, which is what serialized it against the drain and the stop (recommended: work context may not raise; question 141's reading for the recovery).
- (b) The raise kept through a host service.

**Question 241: the host's power and presence words in the interim pre-pass.**
- (a) Read through the interim seam (`HcdCtlPowered`, `HcdCtlPresent`) where the bodies read them under the gate today, until the work entry's guarantees of section 4's table hold on the host (recommended: no change of behaviour).
- (b) The host gating the whole pre-pass on them, which would stop the health poll, the counters and mode 4's thread half while powered down.

**Question 242: the interim start's boundary.**
- (a) The host keeps, before `XhciCtlStart`, its resources, delivery, window, DMA and adapter with the common buffer, the wide pool, staging's pool and the timers' delivery with the table's open, and passes the resource packet; the core's start runs from the poller's open to admission (recommended: those allocations move with choice 6, the settings with `RDCU_START`).
- (b) Staging's open and the table's open split into the core now.

**Question 243: the start's first step in the interim.**
- (a) `XhciCtlStartReset` at the host's top, before the host reads its settings into the extension (recommended: the settings are not yet carried by `RDCU_START`, so the extension's reset must come before them).
- (b) The host's reads of its settings moved after the core's start.

**Question 244: the backstop's count of drains asked.**
- (a) Counted whenever the backstop asks a deferred run (`RdcuSvcKick`, which returns nothing), a kick the host finds queued already counted too (recommended: the contract's kick as it is).
- (b) A return value added to `RdcuSvcKick`.
