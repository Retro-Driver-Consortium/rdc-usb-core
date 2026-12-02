# 0034: the xHCI core's timers, its poller and its teardown pieces (roadmap task 4.6, choices 5 to 8)

Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). Its four questions (64 to 67) decided under the maintainers' standing instruction, each by its recommended option with [an independent review] agreeing, on the condition that the design gaps it found are closed first; they are, in section 4. Not by the maintainers' own choice ("Decided" below). Written before any of its code.

## Decided

Under the maintainers' standing instruction (maintainers: "If agent raises a question or you need to make a decision, you may take the recommended option and consult [an independent review] with it."): for each question the recommended option was taken, and [an independent review] agreed, each on the condition that the gaps it named be specified before code (section 4). The words in brackets stand in for a name in the instruction as given.

- Question 64, the interim deferred run: (a) one host timer per controller through `RdcuSvcDeferAt`, its deferred routine calling `XhciTimersRun`, the core keeping every deadline and serializing its runs.
- Question 65, the order: (a) as section 2.
- Question 66, issue 0012: (a) folded in as step 2, as section 4.6 specifies.
- Question 67, the lateness: (a) per-timer counters, as section 4.7 specifies. Roadmap task 4.6: "The one-shot timer, polled delivery after a doorbell, the failure path and the DMA retention carried as choices 5 to 8 say (record 0002, section 10)."

## 1. Where choices 5 to 8 stand

Record 0006 has them adopted for the work, with G9 decided (maintainers: "One deadline service"):

- **Choice 5, the watchdog and the doorbell.** A logical watchdog owned by the core and served through `RdcuSvcDeferAt`; the doorbell's promotion of the poll period owned by the core; xHCI98's rules kept in the core (the timeout context copied at the arm, the order that tells a stale arm, the counts of stale and refused arms); a callback runs from the deferred entry, serialized with it, in deferred context, the controller lock not held on entry; the number of logical timers and what a refused arm returns stated; the lateness achieved under load measured before timing equivalence with xHCI98 is claimed. G9 extends it to every timer of the core: each a deadline the core keeps, the host keeping only the earliest run asked (`RdcuSvcDeferAt`), and a resolution hint (`RdcuSvcTickWant`).
- **Choice 6, DMA and client buffers.** Direct client pages and staging both; xHCI98's selection and default kept.
- **Choice 7, recovery.** The core makes the failure transition and calls `report_failed`; the host schedules the recovery at a pass boundary. The transition is in the core already (`candidate/xhci98/xhci_reset.c`, the executor's move); the recovery's orchestration is not.
- **Choice 8, teardown.** `RdcuCtlStop`, then the host's close and drain (steps 4 and 5), then `RdcuCtlRelease`; DMA that could not be stopped kept (`RdcuSvcDmaKeep`).

What is still the Windows host's, read on rdc-usb-windows's `src/wdm` at its development branch:

| Piece | Where | What it does |
|---|---|---|
| The one-shot timer | `rdcu_hcd_svc.c`, `HcdSvcArmTimer`, `hcdArmIsOlder`, `hcdTimerDpc`, `HcdTimersDrain`, `HcdTimersOpen` | four kernel timers with DPCs, each holding a 32-byte copy of the arm's context; a newer arm of the same callback supersedes a pending one, an older one is refused as stale; counts of stale, superseded and refused arms; drained at the stop. Its one user is the command engine's watchdog (`xhci_cmd.c`, `xhciArmCommandTimer`) |
| The poller | `rdcu_hcd_poll.c` (26 functions, 888 lines) | its own kernel timer and DPC (`PollTimer`, armed with the period the poller decides, brought earlier and never later by a doorbell, `HcdSvcDoorbell` and `HcdPollPromoteLocked`), the poll lock, the containment, the bus sample, the move to polled delivery (`hcdPollMove`) |
| The fine timer | `rdcu_hcd_tmr.c` | a thread that asks the system for a finer timer while a polled controller is active, since that call can wait on the power manager |
| Staging's two timers | `rdcu_hcd_stage.c`, `HcdStageTimerArm`, `HcdStageHoldArm` | the copy retry (doubling to a limit) and the test build's hold poll (20 ms) |
| The frame sampler and the tolerance clock | `rdcu_hcd_svc.c`, `hcdFrameDpc` (500 ms), `hcdTolDpc` | the frame counter's sample and the tolerance's clock with the lost-interrupt backstop |
| The DMA retention | `rdcu_hcd_svc.c`, `HcdSvcDmaNotStopped` | the controller block kept and staging's admission closed when the halt is not proven |
| Start, recovery, containment and stop | `rdcu_hcd_ctl.c` (60 functions, 1,908 lines, 141 fields not yet the core's; rdc-usb-windows's executor note, section 13.3) | `hcdStartBody`, `hcdRecover`, `hcdStopBody`, `hcdRelease` |

The waits the controller thread makes on kernel timers (`rdcu_hcd_enum.c`, `rdcu_hcd_hub.c`, `rdcu_hcd_susp.c`, the link-recover and hub re-arm timers) are work-context waits, `RdcuSvcSleep`'s and `RdcuSvcEventWait`'s interim forms, and go with the executor's step 5 and record 0007; a PDO's refusal timer (`rdcu_hcd_io.c`) is the host's own IRP handling and stays.

## 2. The plan, in steps

Each step a commit pair as before, with its checks; a Windows 98 SE reading after each that changes behaviour (the reading in polled delivery, `RdcUsbInterruptMode` 2, for the poller's).

1. **The core's logical timers and the watchdog** (choice 5). A table of logical timers in the core's state, each a deadline on `RdcuSvcClockMs` and the callback's identity; an arm sets the deadline and asks `RdcuSvcDeferAt` for the earliest; the interim deferred entry `XhciTimersRun(core)` serves every due timer, its callbacks in deferred context with the controller lock not held, and computes the next deadline; runs of it serialized among themselves; a close flag and an in-flight count for the stop's step 5. The watchdog moves first: `HcdSvcArmTimer`'s rules (the copied context, supersession, the stale order of `hcdArmIsOlder`, the three counts) become the core's own around one logical timer, replacing four kernel timers. The Windows host gives `RdcuSvcDeferAt` (one kernel timer and DPC per controller, brought earlier, never later) and, in that DPC, calls the core's entry; `RdcuSvcClockMs` from the kernel's tick count. The number of logical timers and a refused arm's result are stated in the core's header (`xhci_hw.h` beside the timeout's constants).
2. **Issue 0012**, as question 66 decides.
3. **The other deferred timers**: staging's retry and hold, the frame sampler, the tolerance clock, each a logical timer of step 1's table, its period and its rule kept; the kernel timers and DPCs they had go.
4. **The poller** (choice 5's doorbell, choice 14's move): the poller's decisions (admission, look, bus sample, containment's core part, the promotion on a doorbell, the move to polled delivery, told to the host by `RdcuSvcDeliveryPolled`) into the core, its timer a logical timer whose rule stays "earlier, never later", its lock `RdcuSvcPollLock` with `RDCU_TOKEN` locals as record 0032 did for staging's. The core asks for resolution through `RdcuSvcTickWant` when the poller wants its fine period; the Windows host applies it from its thread (`rdcu_hcd_tmr.c` stays the host's). The interrupt's connection, the ISR's DPC and the DPC rundown stay the host's until `RdcuCtlInterrupt` and `RdcuCtlDeferred`.
5. **The DMA retention** (choices 6 and 8): `HcdSvcDmaNotStopped` becomes the core's: staging's admission closed in the core and the host told through `RdcuSvcDmaKeep`.
6. **Start, recovery, containment and stop** (choices 7 and 8): a record of their own, next, since they are the forms of `RdcuCtlStart`, `RdcuCtlStop`, `RdcuCtlClose` and `RdcuCtlRelease` and meet the power gate's boundary detail (record 0006, "What must be fixed", item 13 (a)), with rdc-usb-windows's executor note, section 13.3, as its inventory.

What stays across every step: each period, bound and rule; the order of events the trace shows; the default delivery.

## 3. Questions for the maintainers

**Question 64: the interim deferred run for the core's timers, before `RdcuCtlDeferred` exists.**
- (a) One host timer per controller, armed through `RdcuSvcDeferAt`, whose deferred routine calls the core's interim entry `XhciTimersRun`; the core serializes its own runs and keeps every logical timer's deadline (recommended: this is G9's form already, so nothing is written twice when `RdcuCtlDeferred` comes; every host can give one timer).
- (b) A host timer per logical timer, as today, the core taking only the rules (supersession, the stale order, the counts) until `RdcuCtlDeferred` exists.
- (c) No timer moves until `RdcuCtlDeferred` exists, then all with the poller and the interrupt's deferred routine.

**Question 65: the order of the steps.**
- (a) As section 2: the timer table with the watchdog, then issue 0012, the other timers, the poller, the DMA retention, then the orchestration under its own record (recommended: the smallest behaviour first; the poller needs the table; the orchestration needs the stop's close and drain).
- (b) The poller first, since its period drives the deferred run; the timers after.
- (c) All timers and the poller in one step.

**Question 66: issue 0012 (the synchronous waiter's margin against delayed abort callbacks).** It fits step 1: once the watchdog's rungs are the core's deadlines, the ladder's progress (the rung reached and its deadline) is the core's state under the controller lock, and delayed callbacks are what a build-host suite can make, the suite driving `XhciTimersRun` itself.
- (a) Folded in as step 2, its own commit pair after the watchdog's move: the engine publishes the ladder's rung and deadline under the controller lock; the waiter keeps waiting while the ladder has a rung armed and moving, bounded by the backstop (`XhciCommandAgeMs`), and gives up only on a ladder that stopped; host tests with callbacks delivered late by more than the one-second margin (recommended).
- (b) A separate step after this record's steps.
- (c) Left open, as recorded.

**Question 67: measuring the lateness choice 5 asks to be measured.**
- (a) The core counts, per logical timer, how late each run served it against its deadline (the largest, and the runs in four bins: on time, up to one tick, up to 50 ms, later), in the counter block that the snapshot shows; each Windows 98 SE reading of the steps records them (recommended).
- (b) A trace line for each run later than a bound, in the test build only.
- (c) Not measured in these steps.

## 4. The design details, specified before code

The conditions [an independent review] set on questions 64 to 67. Each is binding on the step named.

### 4.1 Rundown of the host's delivery (step 1)

- **What the host counts.** A delivery is counted from the moment the host arms its kernel timer for the controller, not from the deferred routine's entry: one count covers the armed timer, the DPC queued and the routine running. The count is taken and dropped under the host's delivery lock (a spin lock of its own, innermost on the host's side, never held while the core is called).
- **Close is atomic against scheduling and re-arming.** `RdcuCtlClose`'s interim form sets the closed flag under the delivery lock; a `RdcuSvcDeferAt` that finds the flag set arms nothing and counts nothing; the deferred routine checks the flag under the same lock before it calls the core and, on its way out, re-arms only when the flag is clear.
- **Cancelling never releases what it did not stop.** When the host cancels its timer to bring it earlier or at the close, `KeCancelTimer` returning TRUE ends that delivery (its count dropped there); returning FALSE means the DPC is queued or running and still owns its count, which only the routine's own epilogue drops.
- **The drain proves the end.** The stop's step 5 waits, on an event set under the delivery lock when the count reaches 0, until no delivery is armed, queued or running, the routine's last act being to drop its count and release the lock; nothing of the routine touches the controller after that release, so the core's state and the host's may be freed once the wait returns. This is the rule `HcdSvcArmTimer` and `HcdTimersDrain` keep today for their four timers (`TimersInFlight`, `TimersIdle`, `TimersClosed`, the decision and the event change made together under `TimerLock`), carried to the one timer.
- **The core's side.** `XhciTimersRun` checks the core's own closed word at entry and returns at once once it is set; the in-flight count of section 2's step 1 is the core's runs, so the close waits for a run already inside the core.

### 4.2 Locking of the timer table (step 1)

- **The table lock** is a lock of the core's own, the innermost of the core: taken by an arm, a cancel and `XhciTimersRun`, never held while a callback runs, while `RdcuSvcDeferAt` is called is allowed (the contract lets `RdcuSvcDeferAt` be called with any lock held). On the Windows host it is the staging-like interim form, a spin lock through the contract's lock services; `RdcuSvcPollLock`'s rank is not reused for it.
- **A due timer is claimed atomically.** Under the table lock a run finds each due timer, copies its context (the 32 bytes the watchdog's arm stored), records its identity (the arm's sequence number, which every arm advances) and marks it not armed, all in one hold; then it releases the lock and calls the callback with the copy. An arm that comes while the callback runs sets a new deadline and identity; nothing of the running callback can overwrite it.
- **Stale arms.** For the watchdog the order of `hcdArmIsOlder` (epoch, generation, phase, attempt) is applied under the table lock at the arm: an older context than the one armed is counted stale and refused; a newer one supersedes; this is the same order as today, not a new one.
- **Concurrent and re-entrant runs.** A run that finds another inside the core (its running word set) records owed work (an owed word set under the table lock) and returns; the run inside, before it leaves, takes the table lock, and if work is owed clears it and passes again. No run is lost and none runs twice at once.
- **The earliest deadline** is computed under the table lock at the end of every run, after the callbacks returned and after every arm that came meanwhile, and asked of the host through `RdcuSvcDeferAt`, even when the run served nothing.

### 4.3 The clock and its wrap (steps 1, 3, 4)

- `RdcuSvcClockMs` is a 32-bit millisecond count that wraps (about 49.7 days). Deadlines are kept as clock values and compared modularly: a deadline is due when `(LONG)(now - deadline) >= 0`.
- **The bound:** every interval armed, and every deadline outstanding, is less than half the range, 2^31 ms (the longest interval armed today is the backstop, at most 87 s with the 60 s timeout); an arm of a longer interval is refused as the caller's error, counted.
- **Requests to the host:** the delay asked is the earliest deadline less now, clamped to 0 when overdue; every run, even one serving nothing (an early wake, a wake after a supersession), recomputes the earliest and asks again.
- **Tests** on the build host with a modelled clock: deadlines across the wrap; an earlier arm while a later one is outstanding; a supersession; a run that comes early (serves nothing, asks again); a run that comes late (serves every due timer once, in deadline order).

### 4.4 The handshake of `RdcuSvcDeferAt` (step 1), and what each host must do

The rule every host keeps: the host holds at most one outstanding request per controller, the earliest asked; a new request earlier than the outstanding one replaces it, a later one is ignored; the core's run never relies on a request's having been kept, since it asks again at the end of every run (4.2), so an old wake after a supersession serves nothing and leaves the replacement in force. The host never calls the core inside `RdcuSvcDeferAt`.

- **Windows (the WDM driver).** One kernel timer and DPC per controller. `RdcuSvcDeferAt` takes the delivery lock, compares the asked time with the timer's due time, and when earlier cancels and re-arms (4.1's ownership rule for a cancel that returns FALSE: the queued DPC runs, serves what is due and asks again, so the earlier request is not lost); the DPC, at entry under the lock, consumes the outstanding request (clears it) before calling the core, so a request the core makes from inside the run is a new one and arms the timer again from the DPC's own epilogue, never from inside the core's call. `RdcuSvcClockMs` from the kernel's interrupt time (`KeQueryInterruptTime`, monotonic, in 100 ns units) divided to milliseconds in 16-bit steps, so no 64-bit division is made: one import more on x86 (present on 98 FE, 98 SE and ME and on NT 5 and later; `src/wdm`'s import list says so), none on amd64, where it is an inline read.
  The combined-delivery bookkeeping reports at least 1 ms for any
  native timer arm, including initial asks of zero, earlier replacements
  that are already due when cancelled, and overdue requests at DPC exit.
  A zero due time would be absolute in the Windows relative-time helper.
  The logical table still asks for zero when already due. Its deadline and
  ordering rules are unchanged. The delivery host case checks each arm
  path, including an earlier deadline that expires across clock wrap.
- **DOS.** The request is a deadline in the host's tick (channel 0, about 55 ms); the timer interrupt only notes that a deadline is due, and the run happens outside hardware-interrupt context (at the work loop's next turn or at the host's deferred point), never re-entered (a running flag); the conversion from milliseconds to ticks rounds up and is wrap-safe (ticks compared modularly); during a cooperative wait (`RdcuSvcSleep`'s polling form, record 0007) the host pumps due runs between its stalls; at shutdown it stops pumping and drains the one run in progress.
- **The Windows 95 VxD.** A global time-out (`Set_Global_Time_Out`) per controller, its callback scheduling an event (`Schedule_Global_Event`) so the run happens out of hardware-interrupt context and is not re-entered; the same rounding up and wrap-safe conversion; a cooperative wait pumps as on DOS; at the stop the time-out is cancelled and an event already scheduled is waited out before the state is freed.

### 4.5 The poller's promotion (step 4)

The poller's deadline handling keeps the merge of `XhciPollPromote`, its `Owed` word (the earliest promotion asked while the poller is firing) and `XhciPollEnd` (which merges `Owed` with the period the finishing run chose, the earlier winning), as logical-deadline handling on the timer table: a doorbell's promotion while the poll's callback runs is recorded as owed and taken by that run's end, so a finishing callback can never overwrite a doorbell's earlier request with its later period. The poller's clock, today `KeQuerySystemTime` in 100 ns units truncated to 32 bits (`rdcu_hcd_poll.c`, `hcdPollNow`), becomes `RdcuSvcClockMs`; the conversion is checked where the poller compares intervals (milliseconds, the poll-clock sizing rule of `xhci_hw.h`). Tests: a promotion before the poll's run, during it and after it, each ending with the earliest deadline asked.

### 4.6 Issue 0012 folded in (step 2)

- **Identity:** the ladder's progress is identified by the command's start epoch, the command generation and the rung (the watchdog context's epoch, generation and phase); a successful arm of a rung publishes, under the controller lock, the rung and its deadline on the clock; a refused arm publishes nothing and counts the refusal.
- **The order of publication:** the arm and its publication are two steps (the table lock, then the controller lock), so an older arm's publisher can resume after a newer arm has published. The rung held is never replaced by an older one: the publication (`XhciTimerRungPublish`) compares in the watchdog's order of arms (epoch, then generation, both modular, then phase, then attempt, the order of `XhciCmdTimerOlder`), and two arms of the same rung by the table's arm number, which the table gives each made arm under its lock (modular). The deadline published is the one the table armed, handed back by the arm (`XHCI_TIMER_ARMED`), not the publisher's clock plus the interval.
- **Progress and stall:** the waiter, at the end of its first phase and at each slice of its second, reads under the controller lock: the ladder is progressing while the published identity is the waiter's command's and a rung's deadline is in the future or was reached within one abort interval; it is stalled when no rung is published for the command, or the last rung's deadline passed by more than one abort interval with no newer rung.
- **The absolute bound:** the waiter fixes, at its submit, an absolute deadline on the clock, the submit's time (the clock read just before the submit that rang the doorbell) plus `XhciCommandAgeMs` (a duration), and does not wait on past it, whatever the ladder publishes: the bound is checked at every look, in the first phase as in the second (only the ladder's stall waits for the nominal wait to end), and each wait's length is read on the clock immediately before it, never more than one slice and never more than the time then left to the bound, none begun once the bound is reached (`XhciTimerWaitSlice`). The wait is relative, so the thread can still be delayed between that read and the wait's start: a wait begins at most one scheduling delay after the bound and ends at most that delay past it, and the give-up comes at the next look. The waiter's overshoot of the bound is so bounded by one slice, the work between a look and its wait, and one scheduling delay, not zero. A later option, not taken: a kernel timer set once at the submit for the bound and waited on with the completion event, which would end a wait at the bound whatever the delay, if every target's kernel, Windows 98 SE's included, offers that wait (not yet checked). The health poll's re-stamping of its own age origin does not move the waiter's bound.
- **Refusal:** a rung refused by the timer table (closed, or an interval past the bound) leaves the ladder stalled, so the waiter gives up as it does today.
- **Tests** against the real waiter's logic (its decision factored into a function the build host runs with a modelled clock): callbacks delivered late by more than the one-second margin (the waiter waits, the ladder ends it); a missing callback (the waiter gives up at the stall); a refused arm (gives up); a stale callback of an earlier command (ignored by identity); two arms whose publications interleave (the older arm's publisher paused while a newer arm publishes, then resuming), the older kept out and the armed deadline held, with mutants of the order and of the deadline caught; a model of the waiter's loop: a submit returning past the bound (given up at the first look, in the first phase, no wait begun) and work between a look and its wait that uses up the time left (no wait begun at or after the bound), with mutants of both caught; and a delay between the slice's read and the wait, swept with the work (each wait begun and ended within the delay of the bound, the give-up within one slice, the work and the delay), the mutants of the slice and of the loop caught by it.

### 4.7 The lateness counters (step 1 onwards)

- **The tick source:** `RdcuSvcClockMs` at the run's start, against each served timer's deadline.
- **Bins, disjoint:** 0 ms (on time); 1 ms up to the host's tick period (`RDCU_START.TickMs`, 16 ms on the Windows host's default); more than the tick up to 50 ms; more than 50 ms. And the largest lateness seen.
- **Overflow and reset:** each a 32-bit count saturating at its largest value; all zeroed at each start, as the counter block is.
- **Coherent reads:** written under the table lock; the snapshot reads them under the controller lock as one copy, so a read never mixes two runs' updates of one timer.
- **Export:** an explicit schema change of the counter block (`xhci_counters.h`, whose layout the maintainers keep, "In the core, layout kept"): the new words are appended after its last field, no existing offset moves, the device matrix's offset table is regenerated from the header as it already is, and the snapshot's reader is told by the block's size; the change is named in the step's commit and its test record.

## 5. How it is tested

For each step: the candidate's checks (`strip_compare.py`, `ranges.py check`, citations, every file compiled alone with no kit header), its host suites with new cases (the timer table: arm, supersede, stale, refuse, close; deadlines served in order; delayed runs; the watchdog's ladder driven by the suite's clock), `scripts/build.ps1`; rdc-usb-windows's arrival check, its build and host suites, the four images and their imports, and the Windows 98 SE reading named in section 2.

## 6. Where the steps stand

| Step | State | Where |
|---|---|---|
| 1. The logical timers and the watchdog | Built | branch `wt/move-6`, merged |
| 2. Issue 0012 | Built | branch `wt/move-6`, merged |
| 3. The other deferred timers | Built | branch `wt/move-7`, merged; question 96, decided |
| 4. The poller | Built | branch `wt/xmove-46`; section 8; questions 840 to 844, decided |
| 5. The DMA retention | Built | branch `wt/dmakeep`; section 7 |
| 6. Start, recovery, containment and stop | Built | record 0039; branch `wt/move-8`, its section 13 |

Step 3 as built: staging's retry (its doubling period from 10 ms to 1,000 ms kept by `xhci_staging.c`), the test build's hold poll (20 ms, up to 500 polls), the frame sampler (500 ms) and the tolerance clock (`XHCI_TOL_TICK_MS`, the backstop's step first and the count advanced only with an arm made) are timers 1 to 4 of the table (`xhci_ctltimers.c`), each armed again from its own callback for its period measured from its run, as the kernel timers were; their lateness fills the counter block's words for those indexes, no word added (section 4.7). The table gains a timer shut on its own while it stays open for the others (`XhciTimersShut`, returning the timers whose callbacks still run) and the cancel of a timer's latest arm (`XhciTimerCancel`, 1 when the arm will never be served, 0 when a run claimed it: a kernel timer's cancel's answer), which staging's drain uses. A refused arm takes back what its caller counted (the retry's `StageTimerSet`, the hold's owner count), so no drain waits on an arm that cannot run.

A run serves its due timers in the order of their deadlines, the lower index on a tie, compared modularly as section 4.3 asks (every due deadline lies less than half the clock's range behind the run's clock, so the order holds across the wrap); each timer is served at most once in a pass, so one armed again from a callback, even already due, is left for the next pass or run, which the run's end asks for at once. As first built the run went through the timers in index order, which section 4.3 does not allow; the fix came before the step's merge, with host tests where deadline and index order disagree, on equal deadlines and across the wrap.

**Question 96, the stop's order.** The Windows host's release drained the timers before staging's drain, and staging's drain waits for its timers' counts; with those timers on the core's table, a table closed first would leave them unserved and the hold's owner count would never drop. Decided, not by the maintainers' own choice but under their standing instruction (maintainers: "If agent raises a question or you need to make a decision, you may take the recommended option and consult [an independent review] with it."): option (a), the recommended one, carried on with and then agreed by [an independent review] of step 3 (`docs/roadmap.md`, question 96). The words in brackets stand in for a name in the instruction as given. Where the timers' drain stood, the watchdog, the sampler and the clock are shut and any of their callbacks still running is waited out (`HcdTimersDrain`), so nothing of theirs touches the controller after it, as before; staging's timers and the one delivery serve on until staging's drain has joined them, and then the table and the delivery are closed and drained (`HcdTimersEnd`, section 4.1's rundown unchanged). The release's steps keep their order. The DOS and Windows 95 hosts (section 4.4) take the same two steps when their staging comes.

## 7. Step 5 as built

Built on branch `wt/dmakeep` (this repository's `572ac55`, from `8090c86`; rdc-usb-windows's `3666273`, from `7008cbe`), beside step 3's branch: `HcdSvcDmaNotStopped` moved from the bus driver's `rdcu_hcd_svc.c` into `candidate/xhci98/xhci_staging.c`, beside staging's admission close (`hcd-ranges.json`, `hcd_svc.c` lines 848 to 861, three edits), its name and its callers kept. It sets the core's pin (`CommonBufferPinned`), closes staging's admission and kicks its pass once, and then tells the host through `RdcuSvcDmaKeep`, at each call: the contract has the core close its own admission before that notice ("The core has closed its own admission first"), and record 0039, section 5, has the retention made before any kept hold that follows it, which the order keeps. Its context is deferred or work with the controller lock not held, since `RdcuSvcDmaKeep` is not among the services the contract lets the core call under that lock; its callers meet it (`XhciFailClosedDma`, the containment without its proof, the terminal release unproven, the test build's unproven stop). The Windows host answers the notice with a word of its own (`DmaKept`), cleared at its DMA's open, which its frees read in place of the core's pin; the transfer layer's other readers of the pin stay on it until step 6 and task 4.4. The kept transfers of record 0038 are not held here: their holds are record 0039's commit 2, after this step.

Tested by `tests/host/test_xhci_dmakeep.c` (the first retention and its order, a second retention, admission closed earlier by a drain, no controller), five mutants each caught; and by one emulator reading of Windows 98 SE with a stop reported not proven by the test build's fault, its blocks kept (rdc-usb-windows's `docs/testing/executor-move-dma-retention.md`).

## 8. Step 4 as built

Built on branch `wt/xmove-46` of this repository, cut from `wt/xmove`, and of rdc-usb-windows, cut from its development branch (the commits in section 8.5). Guest readings are deferred to the round over the finished `wt/xmove`, as that push has it; this section records host checks only.

### 8.1 What moved

The poller's executor, xHCI98's `src/hcd_poll.c` lines 25 to 65 and 75 to 888, is the core's `src/xhci/xhci_poller.c`, made from those ranges with 110 edits (`scripts/arrival/hcd-ranges.json`); `src/xhci/xhci_poller.h` is written new (a `new_files` entry). Lines 1 to 24 (the head and the includes) and 66 to 74 (`HcdPollInitObjects`) stay with rdc-usb-windows's `rdcu_hcd_poll.c`. The entries keep their names (`HcdPollOpen`, `HcdPollGrant`, `HcdPollRevoke`, `HcdPollClose`, `HcdPollContain`, `HcdPollThreadPass`, `HcdPollPeekLocked`, `HcdPollPromoteLocked`, `HcdPollPortsBusy`, `HcdSvcDoorbell`), each now taking the core's state (`PXHCI_CORE`; `HcdSvcDoorbell` still the extension). The fields the poller keeps move from the bus driver's controller into `XHCI_CORE` (xHCI98's `src/hcd.h` lines 2324, 2332 to 2339 and 2548 to 2551: `PollValues`, `Poll`, `PollObs`, `PollPortsBusy`, `PollLastEvents`, `PollLastEventTime`, `PollEventSeen`, `PollContainAsked`, `PollOwedState`, and the test build's `QemuDeadLine`, `QemuDeadLatched`, `QemuDeadAt` and `QemuDeadClaims`, the last four under `XHCI_FLAVOUR_QEMU`).

What each part of the executor now uses, against section 2's step 4:

- **The timer.** The poller's kernel timer and its deferred routine are gone; its timer is the table's sixth, `XHCI_TIMER_POLL` (`xhci_timers.h`, `XHCI_TIMER_COUNT` 6, inside the counter block's room of eight, so no word is added, section 4.7). The owner machine of `xhci_poll.c` is unchanged: the arm the kernel timer's `KeSetTimer` made is `XhciTimerArm` (an arm pending replaced, as `KeSetTimer` replaced it), and the answer `XhciTimerCancel` gives (1 when the arm will never be served, 0 when a run claimed it) is the answer `KeCancelTimer` gave, which the promotion and the close hand to the machine as before. The callback (`hcdPollFire`) runs from `XhciTimersRun` in deferred context with no lock held, as the deferred routine did. The rule "earlier, never later" and the owed promotion merged by the run's end (section 4.5) are the machine's, unchanged.
- **The lock.** The poll lock is the contract's (`RdcuSvcPollLock`, `RDCU_TOKEN` locals); of the contract's services, inside it the core calls only `RdcuSvcKick` and `RdcuSvcDeferAt` (through the table's arm), which the contract's list allows; besides them, the table's own lock (innermost, section 4.2) and the seam's `HcdTmrObserveLocked`, the finer timer's observation, which the bus driver made under the same lock.
- **The clock.** `RdcuSvcClockMs`, in the pure half's 100 ns unit (question 840).
- **The peek.** The deferred drain is asked by `RdcuSvcKick`, which on the Windows host is the same admission the poller's insertion of the ISR's DPC made (its `hcdQueueDrain`).
- **The retirement and the containment.** Under `RdcuSvcIrqSync`, never with the poll lock held; whether an interrupt is connected is the host's word (question 843); the host's started and powered words through the seam (`HcdCtlStarted`, beside `HcdCtlPowered`).
- **The move.** The core moves and tells the host through `RdcuSvcDeliveryPolled`, under the controller lock; the Windows host's answer sets its own words of the delivery, its reason and the routing quirk's delivery, which the move wrote before.
- **The finer timer.** The host's, whole (question 841): `RdcuSvcTickWant` is not called in this step.
- **A refused arm.** The poller parks (question 842).
- **The close's wait.** `HcdIoWaitTick`, the seam's one-tick wait (question 844).

The calls the poller makes to the host outside the contract are the seam's, in `xhci_poller.h` and listed in `scripts/rules/xhci-host-names.txt`: the finer timer's `HcdTmrGrantLocked`, `HcdTmrBoundaryLocked`, `HcdTmrActiveLocked`, `HcdTmrSignalLocked`, `HcdTmrObsEpoch` and `HcdTmrObserveLocked`, and `HcdPollLineConnected` and `HcdCtlStarted`; and, already listed, `HcdCtlDrainAdmitted`, `HcdCtlPowered`, `HcdThreadWake` and `HcdIoWaitTick`. The poller's entries leave that list, `xhci_ctl.c` calling them on the core's state and `xhci_ctltimers.c` the peek.

### 8.2 Questions the build met

Numbered from 840. Each decided, not by the maintainers' own choice but under their standing instruction (maintainers: "If agent raises a question or you need to make a decision, you may take the recommended option and consult [an independent review] with it."): its recommended option, (a), taken. The words in brackets stand in for a name in the instruction as given.

**Question 840: the poller's clock.** Section 4.5 has it become `RdcuSvcClockMs`; the pure half (`xhci_poll.c`) and its suite compare in 100 ns units (`XHCI_POLL_TICKS_PER_MS`), and the Windows host's finer timer asks its resolution in the same unit (rdc-usb-windows's `rdcu_hcd_ctl.c`, `Tmr.Desired`).
- (a) `RdcuSvcClockMs` times `XHCI_POLL_TICKS_PER_MS`, at the one place the executor reads the time (`hcdPollNow`); the product is continuous across the millisecond count's wrap, since 2^32 x 10,000 is 0 in a 32-bit word, and timer and promotion intervals are at most 5,000 ms, and the test build's delayed dead-line latch is at most 100,000 ms; both bounds are inside the 100 ns word's half range (recommended: the pure half, its suite and the host's value unchanged; the conversion is made at that one place, and the suite checks it across the wrap).
- (b) The pure half restated in milliseconds, its suite and the host's value with it.

**Question 841: the finer timer in this step.** Section 2's step 4 has the core ask its resolution through `RdcuSvcTickWant`. The host's machine (`rdcu_hcd_tmr.c`) takes four inputs from the poller, among them a boundary (a park or a revoke) that gives back a request held across it whatever is wanted after it, and the poll run feeds its phase observer an epoch read at the run's entry; `RdcuSvcTickWant` carries neither.
- (a) The finer timer stays the host's whole in this step: the poller tells it through the seam's calls as it did, and reads the observer's epoch and makes its observation through two more (`HcdTmrObsEpoch`, `HcdTmrObserveLocked`); `RdcuSvcTickWant` is left to the step that restates the finer timer's machine over the contract (recommended: no change of behaviour, and nothing of the machine written twice).
- (b) `RdcuSvcTickWant` now, the host mapping a request and its release onto its inputs, the boundary's forced release lost.

**Question 842: an arm the table refuses.** The kernel timer's arm could not fail; `XhciTimerArm` refuses when the table is closed or the timer shut, and then leaves no arm to serve or to take back, so the owner machine would read ARMED for ever and the close would wait on a run that cannot come.
- (a) The poller parks at a refused arm (no arm pending, as a kick finds it), the table counting the refusal (`XHCI_TIMER.Refused`); a close then finds it parked and ends at once, and the next grant arms again (recommended).
- (b) The arm taken as made.

**Question 843: the retirement where no interrupt is connected.** The bus driver tried no retirement without an interrupt object, and published a containment's proof directly; `RdcuSvcIrqSync` calls its function directly where none is connected, and is not to be called from step 4 of the stop order on.
- (a) Whether an interrupt is connected read through the seam (`HcdPollLineConnected`), keeping both rules, `RdcuSvcIrqSync` called only when one is (recommended: no change of behaviour).
- (b) `RdcuSvcIrqSync` alone, a retirement then tried with no interrupt to exclude.

**Question 844: the close's wait.** The bus driver waited 1 ms between its looks at a closing poller (`KeDelayExecutionThread`).
- (a) `HcdIoWaitTick`, the seam's one-tick wait, which staging's drain makes already and which on the Windows host is that same 1 ms wait (recommended).
- (b) `RdcuSvcSleep(1)`, which returns at once with the controller's cancel word set, so the close would spin.

### 8.3 How it was tested

- `tests/host/test_xhci_poller.c` includes `xhci_poller.c` and links `xhci_poll.c` and `xhci_timers.c` (the real table), on a fake host of the contract's poll lock, clock, deferred run's asks, kick, interrupt exclusion and delivery notice, the seam's words and the finer timer's calls, with a register model of IMAN and USBCMD; its cases are listed in `tests/host/README.md`, among them section 4.5's promotion before the poll's run, during it and after it, each ending with the earliest deadline asked of the host. It passed with MSVC 6.0 and Open Watcom 2 (`scripts/test-usb.ps1`) and with GCC while iterating.
- Nine altered copies of `xhci_poller.c`, each built against it with GCC through `XHCI_POLLER_SRC`, each failed it: the promotion's cancel ignored; the owed promotion's state not kept; a refused arm not parked; the clock not scaled; the host not told of the move; the peek past the poller's admission; the close not taking the arm back; the retirement under the poll lock; the observation given another epoch than the one read at the entry.
- `test_xhci_ctl.c`'s stubs of the poller's entries take the core's state; with them every suite of `scripts/test-usb.ps1` passed with both compilers.
- The checks: `ranges.py check --map scripts/arrival/hcd-ranges.json` 0 failures; `strip_compare.py` 0 differences; the rule check; the text check; `scripts/build-usb.ps1`, every unit compiling with the four kits, and the link of `src` leaving nothing unresolved outside the seam, 78 of its names the xHCI core's listed host names; rdc-usb-windows's arrival check 0 differences. `scripts/objcompare.py` is not run: the step changes the objects it touches. The whole build is left to the batch over `wt/xmove`.

### 8.4 On the Windows host

rdc-usb-windows's `rdcu_hcd_poll.c` keeps `HcdPollInitObjects` (the poll lock and the core's owner state, the kernel timer and its DPC gone) and gives the contract's `RdcuSvcPollLock` and `RdcuSvcPollUnlock` (the controller's `PollLock`), `RdcuSvcIrqSync` (`KeSynchronizeExecution` on the controller's interrupt object, or a direct call where there is none) and `RdcuSvcDeliveryPolled`, and the seam's `HcdPollLineConnected`, `HcdCtlStarted`, `HcdTmrObsEpoch` and `HcdTmrObserveLocked`; its callers of the poller's entries pass the core's state; its arrival check holds the fields' move as a field-move group and the rest as regions.

### 8.5 The commits

| What | This repository | rdc-usb-windows |
|---|---|---|
| The poller as the core's, the tests, the map, this section's first four parts | `fed1225` | |
| `wt/xmove` merged in (task 4.3) | `b944f73` | |
| The host's part, `core.commit` pinning `b944f73` | | `b81b246` |
