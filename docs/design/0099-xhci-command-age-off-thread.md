# 0099. Age outstanding xHCI commands off the controller thread and abort before the waiter's reset

## Contracts

The `src/include` interfaces, host services and host implementations
stay as they are. `XHCI_CC_COMMAND_ABORTED` is an internal command
verdict. For an isolated command whose clean abort permits recovery
without a controller reset under `XhciTolAbortKeepsReset`, the waiter
returns that verdict even when it initiated the abort. The
host-visible change is that this path skips the `CMD_NO_VERDICT`
reset and its `RdcuSvcReportFailed` notification. The caller follows its
existing clean-abort handling. Stop Endpoint still keeps its reset.

## Scope

The ordinary command watchdog starts at submission. At timeout T it
attempts Command Abort (CA), then checks Command Ring Running (CRR) and
waits for Command Ring Stopped. It can request a reset on the first
5 s follow-up if CRR is still set. With CRR clear, it allows up to three
5 s intervals for the stop event.

The fallback age ladder is in `XhciControllerHealthPoll`
(`src/xhci/xhci_cmd.c`). It stamps an outstanding generation on
`PollClockMs`, which `XhciPollClockAdvance` derives from MFINDEX
(`src/xhci/xhci_init.c`). At `XhciCommandAgeMs` it attempts CA and
enters ABORTING (`cmd.age.abort`). Another age interval with the ring
still ABORTING leads to `cmd.age.reset` and `XHCI_WHY_HEALTH`.
Today only the age ladder itself re-stamps at its CA attempt.

Two gaps were identified while reading a qemu-flavour emulator run on
Windows XP with T = 60 s and a Stop Endpoint held by the emulator. The
MFINDEX read count stayed flat during the hold. In that reading the
watchdog fired at 60 s, aborted, and the kept reset followed.

1. The health poll runs in `XhciCtlPrePass` on the controller work entry
   (`xhci_ctl.c` and `xhci_adapt.c`). While work waits for a command,
   EP0 or a busy command slot, an event drain can still run. It does
   not run the pre-pass. The poll clock can recover only the remainder
   of the held interval modulo 2,048 frames, or seed a new sample if
   synchronization was lost.
2. Either ordinary waiter's no-answer path can request
   `XHCI_WHY_CMD_NO_VERDICT` without a CA attempt
   (`xhci_enumctl.c:554-602`, `:664-669` and `:779-810`). The
   isolated wait normally reaches its second-phase deadline at
   T + `HCD_COMMAND_VERDICT_MS` (T + 16 s, or 21 s by default and
   76 s at T = 60 s) and gives up there if its watchdog rung is missing,
   refused or stale. An earlier loss can start the second phase sooner.
   A moving rung can carry the wait as far as its absolute bound,
   `submitAt + XhciCommandAgeMs` (T + 27 s, or 32/87 s), which
   applies in either phase. The non-isolated wait can give up after its
   first silent command timeout, about T. Four rounds cap waits with
   intermediate wakes. Its loss path may already follow an abort, and
   invalidation also sets `CmdDoneLost`. xHCI 1.2 section 4.6.1.2
   describes HCRST as escalation after an abort fails to stop the ring.

The fix is made in this release (maintainers).

## xHCI98 comparison

| Gap | xHCI98 HCD |
|---|---|
| Aging while controller work waits | **Same gap.** `hcdPoll` calls the health poll in `src/hcd_ctl.c:4784` and `:4802`, from `hcdThread` at `:5023`. The older miniport's usbport poll belonged to a different host path. |
| Waiter resets after getting no answer | **Same gap.** The isolated no-verdict branch and the non-isolated give-up request `XHCI_WHY_CMD_NO_VERDICT` directly in `src/hcd_enum.c:659-664` and `:779-801`. |

## The options weighed

- **(A) Age commands from the tolerance tick.** Sample the poll clock
  and run the age step from `xhciTolFire` as well as the pre-pass.
- **(B) Abort before the waiter's reset.** Use the synchronous no-answer
  path to start or join an abort, then wait for its verdict on a
  bounded real-time deadline.
- **(C) Both.**

With C and an ordinary-rate MFINDEX, a synchronous waiter with a
missing watchdog normally acts before age rung 1. The first valid
observation of the outstanding generation stamps the logical poll
clock. Rung 1 becomes due after `XhciCommandAgeMs` (T + 27 s of
logical time) has elapsed from that stamp. Any delay between
submission and that observation precedes the age interval. The
isolated wait's initial absolute bound uses the same duration on the
host clock from `submitAt`. A covers the older command while work is
in an EP0 or busy wait, a short BOT probe's command left on the
ring, and the asynchronous start No Op once the tick is admitted.
Regular samples preserve the held interval while successive valid
samples are less than one lap apart. The age ladder remains a guard for an ABORTING
ring after a waiter leaves on a route or returns its own completion
while Ring Stopped is owed. B covers the synchronous give-up even
when MFINDEX is frozen or unreadable, provided work and its real-time
clock can still run.

**Proposed option: (C).** The independent disposition was agreement
subject to changes. This revision addresses those conditions and
awaits agreement under the maintainers' standing instruction
(maintainers).

The core already runs its own logical timers from
`xhciAdaptCtlDeferred`. Its 100 ms tolerance timer runs the
lost-interrupt backstop there. The watchdog already attempts CA
from a deferred callback under the controller lock.

## The change

### 1. One abort origin

`xhciCommandAbortRungLocked` is shared by the watchdog, the age step
and the waiters. Context: deferred or work, controller lock held.
Declare it internally in `src/xhci/xhci_hw.h` for use by
`xhci_cmd.c` and `xhci_enumctl.c`. Each caller supplies or verifies
the matching command identity (start epoch, command generation and
TRB address). Save that identity at submission under the controller
lock, before ringing the doorbell, and retain it through an abort.
The live `CommandTrbPA` can be cleared by an own completion or
Command Aborted while the engine still owes Ring Stopped.

The helper accepts only PENDING, with `ControllerFailed` clear,
INITIALIZED and RUNNING set, `HcInfoStatus == XHCI_HC_OK`, and the
removal and halt gates open. It records the origin and real-time
attempt time, sets ABORTING, sets `CommandAgeGeneration` to the
current generation, re-stamps `CommandAgeStamp` from the poll clock
and clears `CommandAgeEscalated` for every origin. The age rung 2
interval now starts from that stamp even when the watchdog or a
waiter started the abort. The age step also honors the waiter's
real-time abort window so accelerated samples cannot cut it short.
A matching Command Aborted event that transitions PENDING to
ABORTING before any software attempt establishes the event origin,
real-time origin timestamp and fresh age stamp under the same lock.
An event on an existing abort leaves its origin and deadlines intact.
There is at most one software CA attempt per command.

The helper uses `XhciWriteCrcrAbort`. It reads CRCR and writes CA
only with a valid operand and CRR set (xHCI 1.2, section 4.6.1.2
and Table 5-24). If CRR is clear or the operand is invalid, the
helper skips the MMIO write and increments `CommandAbortsNotWritten`
once. In the qemu flavour it calls `XhciTestCmdAbortWritten` after
the CA attempt whether or not it wrote CA. This lets the hook act
on a matching withheld command even with CRR clear. Each caller keeps
its own diagnostics (`cmd.timeout`, `cmd.age.abort` or
`cmd.wait.abort`). The watchdog keeps its CRR checks and ABORT-phase
re-arms when it owns rung 1. Its COMMAND-phase callback is stale if
another origin already moved the engine to ABORTING.

### 2. The age step on the tolerance clock (A)

- `xhciCommandAgeStepLocked` runs in deferred or work context with the
  controller lock held. It uses the shared generation, stamp and
  escalation latch. The first crossing can attempt CA and the second
  can propose a reset if the ring still owes Ring Stopped. The health
  poll continues to call the step after its USBSTS admission and
  existing health checks, and the age step runs only on a valid poll
  clock sample. The health poll samples the clock before its status
  detectors, independently of command-specific admission.
- `XhciCommandAgeTick` enters in deferred context with no lock held
  (DISPATCH_LEVEL on Windows). With the controller lock held, it
  requires the extension signatures, an open controller,
  `HcInfoStatus == XHCI_HC_OK`, `ControllerFailed` and `RemovedLatch`
  clear, the halt gate open, and STARTED, INITIALIZED and RUNNING
  set for the whole age step, with SUSPENDED clear. The pre-pass uses
  the same age admission and skips command aging on a halted USBSTS.
  RUNNING is software intent. The tick also reads USBSTS and skips
  command aging on HCH or an unreadable USBSTS. Both paths drop poll
  clock synchronization on those readings. An all-ones MFINDEX also
  drops sync and skips age evaluation for that pass. The next valid
  reading seeds the clock again. An admitted tick samples MFINDEX
  and uses CRCR at rung 1. The health poll skips register reads after
  explicit halt or removal.
  A committed reset may also mask interrupts through the reset service.
- `xhciTolFire` invokes the tick after `XhciCtlBackstopTick` and
  before re-arming. The timer runner drops the table lock before the
  callback. One run serves both timers. The controller lock serializes
  the shared clock, state, stamp and latch against work and command
  events. Stop shuts and joins the tolerance callback before halting.
  Failed exclusive start has no running tolerance callback before
  its halt. Quiesce for
  suspend or recovery invalidates the command and clears INITIALIZED
  under the controller lock before halting.
- The separate `RdcuCtlHalt` path can clear Run/Stop while software
  still says RUNNING. In work context or on the host's own thread
  beside deferred work, it closes command recovery admission with an
  atomic exchange before the Run/Stop write. As in record 0056,
  section 5.7, shutdown can call halt while work is held inside the
  controller lock. Command submit, sampling, watchdog, waiter abort
  and command reset commit count their turns before checking the gate.
  Halt drains those turns with up to one millisecond of bounded stalls.
  If a turn cannot finish, the halt remains unproven and keeps DMA
  memory. Halt takes no contract lock. The gate stays closed until
  exclusive start. The removal mark
  already uses the controller lock in `xhciAdaptGoneLocked`.

The sizing assertion `command_age_clears_the_watchdog_ladder` retains
the 12 s difference between the T + 27 s age interval and the
T + 15 s watchdog ladder. This compares nominal durations. The age
stamp can follow submission, and callback lateness and the rate of
MFINDEX affect the order in real time.

### 3. Abort before the waiter's reset (B)

The waiter phases run in work context, with the controller lock
released while draining or waiting. Both take a final locked look
before an abort or reset decision, with the captured epoch,
generation and TRB identity. A failed or invalidated lifetime ends
the wait without a new command recovery action. An own completion
that already won the verdict is returned as before.

- **Isolated wait.** Every matching `XHCI_WAIT_NO_VERDICT` enters the
  abort phase, at nominal expiry with a stalled or absent rung or
  at absolute expiry. Attempt CA only if the command is still
  PENDING. If the same abort is already in progress, join it.
  `XhciTolWaitVerdict` still checks own completion first, then a
  matching clean abort if neither failed nor moved, then failure,
  generation change, route leave and expiry. A route leave retains
  its existing debt rules. A clean abort still uses the
  `XhciTolAbortKeepsReset` table. Stop Endpoint keeps its reset.
- **Non-isolated wait.** At first silent timeout or exhaustion of the
  four rounds, recheck genuine loss, own completion and lifetime
  under the lock. Genuine loss of this command still requests
  `CMD_NO_VERDICT` immediately. A loss flag from lifecycle
  invalidation ends the wait as a moved lifetime, and `CmdDoneLost`
  alone proves no CA write. While a matching watchdog rung is moving
  (`XhciTimerRungMoving` with its existing 5 s grace) and the command
  is PENDING, use sliced looks for a verdict or until that COMMAND
  rung goes stale. This gate ends after the fixed published deadline
  plus grace and does not restart the four rounds. A missing or
  stale rung permits the fallback CA if still PENDING. If the command
  is already ABORTING, join that abort and retain the watchdog's own
  follow-ups where applicable. A live rung therefore keeps priority at T. If fallback
  takes over from a late COMMAND callback, the log records
  `cmd.wait.abort` and the stale arrival in place of `cmd.timeout`
  and `CommandsTimedOut`.

Each abort phase uses one absolute end on `RdcuSvcClockMs`. For a
waiter-origin abort, the end is the real-time attempt (the locked
give-up look) plus `HCD_COMMAND_ABORT_WINDOW_MS`. For an existing
abort, use its recorded origin time plus that same interval and
wait only the remainder, if any. Use wrap-safe expiration and
`XhciTimerWaitSlice` against this end, with a final locked verdict.
Wakes and rung publications never move it. `XhciTimerWaitGiveUp` and
the initial wait's bound apply only before this phase.

The window is 15 s, three `XHCI_COMMAND_ABORT_MS` intervals
(`XHCI_COMMAND_ABORT_WAITS + 1`). The separate 16 s verdict interval
allows an extra second for the ordinary watchdog before give-up.
The fallback window adds no CRR polling. An unresponsive ring can
consume all 15 s, including after a refused CA when no event arrives.
The watchdog may still reset at its first 5 s CRR check when it owns
the abort. Nominal isolated deadlines with no rung are 36/91 s
from submission (T + 16 s + 15 s). If the initial wait reaches its
absolute bound, 47/102 s are the nominal deadlines. The full interval
after a late-scheduled fallback attempt takes priority over those
nominal totals.

For an isolated Address Device, Configure Endpoint, Evaluate Context,
Reset Endpoint, Set TR Dequeue Pointer or Reset Device that reaches
the waiter's fallback and aborts cleanly, the waiter now returns
`XHCI_CC_COMMAND_ABORTED` without a controller reset. Today that
no-answer path requests `CMD_NO_VERDICT`.

### 4. Reset claim and handoff

Age, watchdog and waiter command resets use a command claim keyed
to epoch, generation and TRB. The age step or watchdog can nominate
a reset under the controller lock. The waiter can nominate one at a
final no-verdict look, on genuine non-isolated loss or for a kept
clean abort. The proposed reason and evidence travel by value across
the unlocked handoff. The command-aware reset entry takes the lock
again and revalidates the claim and its reason at commit. Context:
deferred or work, no lock held on entry. The check, accepted claim,
failure latch and recovery request share one lock hold. Host
notification follows outside the lock.

For a stuck-ring claim, a matching Ring Stopped before commit cancels
the claim. A waiter that joins during an age reset handoff can still
protect the remainder of its window. The age step can nominate again
when that window expires. An own completion defeats waiter no-verdict but leaves a
stuck-ring claim eligible while the engine still owes Ring Stopped.
A newly published clean abort or a route leave defeats isolated
no-verdict and uses the existing verdict rules. A kept clean abort
or genuine non-isolated loss can still justify a reset after the
ring stops. A moved lifetime, halted or removed controller, or a
failure already committed blocks a stale handoff. If a reset proposal
is refused, take another locked look for the winning verdict. The
waiter makes at most one proposal for each reason and returns no
answer if the same proposal would repeat. Once committed, later
events leave recovery committed. The first eligible commit selects
the reason and records the reset request once. Independent
health and ring-divergence resets keep their existing policy.

A waiter reason deferred behind left-command debt is recorded once
for that command under the same lock, with the existing reason and
place. This records an obligation and leaves recovery uncommitted.
Settlement can deliver the debt, and an eligible age or watchdog
reset can still bypass it. HCRST discharges the debt as today. Log
the abort origin and committed reset reason separately, since a
different path can supply the eligible reset.

### 5. A test aid for the waiter's rung (qemu flavour only)

Add `XHCI_INJ_CMD_TIMER_MUTE` (46, 0x2E) to `xhci_inj.h`,
recognize it explicitly in `XhciInjTake` and dispatch it in the
qemu injection switch. It is a separate latch so a following
`XHCI_INJ_BULK_STOP` can issue a real Stop Endpoint. The qemu
abort simulation acts only on a matching withheld `HeldPA`.
The emulator model must release the real Stop when it receives CA.

Check the latch at `XhciAsyncTimerArm` before `XhciTimerArm`
mutates the slot.
Use one timer-table lock hold for the latch check and any arm table
update. Keep delivery requests outside that lock. The arm entry
runs in deferred or work context without the controller lock held.
A muted COMMAND or ABORT arm increments a dedicated qemu-only muted
arm counter and returns `XHCI_ARM_MADE` to `xhciArmCommandTimer`,
which uses that result only to skip refusal accounting. Update the
internal arm contract in `xhci_hw.h` to include intentional qemu
mute in this result. `XhciAsyncTimerArm` owns `CmdRung` publication
and publishes it only for a real arm. The muted return precedes
creation of a timer entry, successful-arm count, rung publication or
delivery request, and leaves `CommandTimerFailures` unchanged.
Mute leaves a previously armed callback and its published rung in
place. A re-arm from that callback is subject to mute and the old
rung can age out. Clearing mute allows subsequent arms and leaves
missed arms unqueued.

Use one clear operation for `XHCI_INJ_CLEAR`, exclusive start before
any startup command, and in-place recovery before reinitialization
so recovery commands start with watchdogs enabled. Dispatch and
clear run in work context, with no timer lock held on entry.
The latch, recognition, hooks and accounting are qemu-flavour only.

### Implementation notes

The pre-pass and health poll run in work with no controller lock
held on entry. The poll clock sampler runs in work or deferred
with that lock held. The watchdog and tolerance callbacks enter in
deferred context with the timer and controller locks released.
Declare the context of each new or changed entry with its code.

Update the timer and age commentary in `xhci_cmd.c` around lines
300-308, 327-337 and 783-793 and the timeout setter's concurrency
comment around 604-611. Update the non-isolated loss comment in
`xhci_enumctl.c:782-784` and the sampling comments in `xhci_init.c`
around lines 3192-3204 and 3272-3278. Record each
changed xHCI98-derived region in
`scripts/arrival/permitted-adapt.json` with its reason and this
record. Refresh the affected destination SHA-256 and Git blob IDs
in the same change and verify them with
`scripts/refresh-arrival-sha.ps1 -Check`.

## Retained behavior

The pre-pass retains the other health detectors and the existing
interrupt, polling and wait-drain policy. The watchdog retains its
intervals, CRR checks and `cmd.abort.stuck` reason. Command Ring
Stopped still retires an abort even when the command completes first.
The age thresholds, isolated verdict order, kept-reset table and
left-command reset debt rules remain in force. Abort and reset
diagnostics can arrive in a different order or name another eligible
origin or reason under the claim rule.

## Known limit

The age step is independent of the work entry and the watchdog's
timer slot. Both timers share the table, deferred runner and host
deadline delivery. A shared stall or shutdown can stop both. The
tolerance tick rearms from service time. A gap of a lap or more
aliases on the poll clock even with a running MFINDEX, and an
unreadable sample loses synchronization. This HCD's timer slot is
preallocated, unlike the older miniport callback whose allocation
could fail silently. The fallback can cover a missing or late
watchdog when valid age samples still arrive.

The startup No Op bypasses both synchronous waiters and is issued
before STARTED and before the tolerance timer starts. Its watchdog
comes first and the age step can cover it once the tick is admitted.
A busy-slot waiter protects only a command it actually submits. The
BOT probe keeps its short no-reset return and leaves its command to
the age ladder and watchdog.

An un-waited command with no firing watchdog and a frozen age clock
has no time-based guard. The same exposure applies when a waiter
returns its own completion or leaves on a route while the ring still
owes Ring Stopped, if no watchdog abort rung runs and the age clock
then freezes.

## Tests

Write host tests in `tests/` first and commit them failing before
the implementation.

1. With no watchdog and no work pre-pass, drive both age crossings.
   Check one CA attempt, its timestamp, and a reset only if the
   abort still owes Ring Stopped at the second crossing.
2. Interleave both age callers, a watchdog abort and a waiter abort.
   Check one origin and a fresh age interval for each possible
   winner. Drive CA attempts with CRR clear and with an invalid
   operand. Check zero CA writes, one `CommandAbortsNotWritten`
   increment per attempt and invocation of the qemu hook.
   Check the real-time window survives accelerated age crossings.
3. Exercise halted, removed, suspended, closed, failed, unstarted
   and uninitialized admission, bad HcInfo, and all-ones MFINDEX.
   Race the explicit halt with a tick and verify that closing
   admission precedes the R/S write. Verify resynchronization after
   an unreadable sample and the callback join at stop.
4. Drive the isolated nominal expiry with no arm, with a stale
   published rung, and the absolute expiry with a moving rung.
   Freeze MFINDEX for the no-arm case. Verify a single CA attempt
   before any no-verdict reset, clean abort with and without a kept
   reset, and one reset at the window end if still unanswered. Check
   the internal `XHCI_CC_COMMAND_ABORTED` verdict and the absence of
   `RdcuSvcReportFailed` for the clean abort that skips the reset.
   Include wrap, wake, late scheduling and sliced waits past the
   initial bound.
5. Join an already-ABORTING command using the original deadline.
   Deliver a matching Command Aborted event while PENDING. Check
   that it establishes the event origin and both timestamps, keeps
   Ring Stopped owed and makes no software CA attempt. For an event
   on an existing abort, check that its origin, timestamps and
   deadlines stay intact.
   Deliver late own completion, Ring Stopped and route leave before
   and after reset commit. Check that own completion can leave the
   engine ABORTING, that stop cancels a stuck claim before commit,
   and that neither late events nor competing reset paths duplicate
   a committed request. Interleave epoch or generation change and
   quiesce with the unlocked handoff. With left-command debt in
   that handoff, check that a waiter reason is recorded once with
   its place and recovery stays uncommitted. Check that settlement
   delivers the saved request once. In separate cases, commit an
   eligible age or watchdog reset while the debt stands and verify
   that HCRST discharges the debt without a later waiter reset.
6. Drive the non-isolated first silent wait, both with no arm and
   with a moving watchdog due at T. Also exhaust all four rounds
   with intermediate wakes and no matching completion. Check that
   a missing or stale COMMAND rung permits fallback, a live rung
   keeps priority through its deadline and grace, and a matching
   ABORTING command is joined for the remainder of its original
   window without another CA. After fallback wins, deliver the late
   COMMAND callback. Check for `cmd.wait.abort` and a stale callback,
   with no `cmd.timeout` record or `CommandsTimedOut` increment.
   Check the final locked completion or loss, immediate reset for
   genuine loss, and no CA on invalidation's loss.
7. Exercise mute with COMMAND and ABORT arms, an arm already made
   when mute begins, and clearing without replay. Check the muted
   count, absence of a new timer entry, rung or delivery request,
   unchanged successful-arm and refusal counts, and clearing by
   CLEAR, exclusive start and recovery. Arm mute and then
   `XHCI_INJ_BULK_STOP` and verify that the Stop Endpoint TRB is
   doorbelled and mute still applies. Exercise the qemu abort hook
   with zero, mismatching and matching `HeldPA`. Only the match
   consumes the withheld command and runs its simulated outcome.
8. With deferred delivery present, cover the startup No Op after
   admission and the older command while work waits for a busy slot
   or has returned from a short BOT probe.

The [guest readings](../testing/0099-command-recovery.md#emulator-guest-readings)
use the custom QEMU model x98sim-inject on Windows XP and Windows 7 x64.
They record package and driver SHA-256 values, the CA write and origin,
elapsed time, reset reason and count, and the storage checks after
recovery. Both age legs used T = 60 s and `RdcUsbDeviceIsolation = 1`.
The emulated controller was listed, so isolation applied to the bulk
Stop Endpoint during stick I/O. The waiter leg used isolation setting 2.

- **Age ladder, abort works.** Use `x-stop-ep-hold` and scale MFINDEX
  8x. Verify age CA while work waits, followed by the model's Ring
  Stopped and exactly one `CMD_KEPT` reset for Stop Endpoint.
- **Age ladder, abort swallowed.** Also hold the abort with
  `x-abort-hold`. Verify age CA followed by one HEALTH reset at the
  second crossing while work is still held.
- **Waiter's rung, abort swallowed.** Use T = 5 s. Arm
  `XHCI_INJ_CMD_TIMER_MUTE` before `XHCI_INJ_BULK_STOP`, freeze
  MFINDEX and use `x-stop-ep-hold` and `x-abort-hold`. The muted
  watchdog has no rung timed by T. The waiter reaches its nominal
  deadline at T + 16 s. Check that the model holds the real Stop
  Endpoint and sees one CA at about 21 s with `cmd.wait.abort`,
  followed by one `CMD_NO_VERDICT` reset at about 36 s, one window
  after the attempt. The T = 60 s variant (76 s to CA and 91 s to
  reset) and the waiter variant with a released abort were not read.
  For a released abort, the expected sequence is release, Ring
  Stopped and one kept reset for Stop Endpoint. The saved trace
  cannot establish whether the driver's `HeldPA` matched the Stop.

At T = 60 s, each age rung uses `XhciCommandAgeMs` = 87 logical s.
The first crossing is due 87 logical s after the first age stamp.
The second is due another 87 logical s after the CA attempt
re-stamps the age, for a nominal total of 174 logical s. At 8x the
crossings are near 11 and 22 s of real time from the first stamp,
ahead of the 60 s watchdog. The age legs show progress while the
Stop Endpoint is held. The saved samples cannot establish the
individual MFINDEX increments or sample gaps, whether the separate
frame axis reconstructed a lap, or which call site ran the age step.
The frame axis's `XhciFrameaxAdvance` lap guard uses the host clock.
Ordinary-rate precedence and reset arbitration are host test cases.
