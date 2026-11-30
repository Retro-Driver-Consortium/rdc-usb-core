# 0038: kept transfers told over the contract (`RdcuSvcXferKept`, `RdcuSvcKeptDone`, contract 0.4)

Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). Its questions 115 to 121 decided under the maintainers' standing instruction, each by its recommended option with [an independent review] checking it and agreeing ("Decided" below), not by the maintainers' own choice; the review's findings fixed. Roadmap task 1.8. It answers rdc-usb-class-drivers' proposal P14 (that repository's design record 0008, sections 4.1 and 7), the counterpart over `src/include/rdcuhost.h` of P15, which record 0036 answered on the interim seam. Its code is written with it on branch `wt/p14`.

## Decided

Under the maintainers' standing instruction (maintainers: "If agent raises a question or you need to make a decision, you may take the recommended option and consult [an independent review] with it."): for questions 115 to 121 the recommended option was taken, [an independent review] checking it and agreeing. The words in brackets stand in for a name in the instruction as given.

- Question 115: (a), two notices of the host's, `RdcuSvcXferKept` for each kept transfer and `RdcuSvcKeptDone` once after the last.
- Question 116: (a), the contract's minor version to 0.4.
- Question 117: (a), `RdcuSvcKeptDone` once for each start, from `RdcuCtlRelease`, also when nothing was kept.
- Question 118: (a), each kept transfer queued under the controller lock where the core holds it and told from the places a completion callback runs, outside every lock.
- Question 119: (a), a status of the contract's own, `RDCU_E_KEPT` (-15), with `Actual` 0, written before the notice.
- Question 120: (a), one helper in `src/common` (`rdcukept.c`, `rdcukept.h`) that every core on the contract uses.
- Question 121: (a), a told transfer is final: it is never called back, also when a halt is seen later.

With the review's findings fixed: the transfer the owner submitted stays retained with the storage it is part of when the notice is given a copy in the executor's interim, the copy valid for the call only (section 3); a hold asks a deferred run (`RdcuSvcKick`), so that a hold made by a cancel in work context or by the stop is told without waiting on some later run (sections 3 and 4); the notices are made from a deferred run or from `RdcuCtlRelease`, never from `RdcuCtlStop` itself, so that none can run beside a deferred run's callbacks (section 3); `RdcuCtlHalt`'s leave to the host to end what it holds, and `RdcuCtlDestroy`'s retention "until safe", exclude a told transfer (section 3); the helper's preconditions stated, one hold of a transfer for one submission and its tells serialized with one another, with its end and with the callbacks (section 4).

## 1. Why

Contract 0.3 says that after an unproven halt "a transfer that gave the controller client pages directly is held: its callback does not run and its pages stay pinned and mapped for the rest of the run" (`rdcuhost.h` 276-279, at commit `bf7cd2c`, the commit read for every line number of this record). The host is not told which transfers. A host or a layer above it that counts a pipe's outstanding transfers, as rdc-usb-class-drivers' adapter does (its record 0008, section 4.1), drains a pipe by cancelling and waiting for that count to reach 0; a held transfer never brings it down, so the drain waits for ever, and the owner does not know which of its buffers it may never reuse.

P14 asks rdc-usb-core to tell the host, once for each transfer the core holds in any retention state, `RdcuSvcXferKept(host, xfer)`, in place of its callback, the transfer found by its `Context`, with no contract lock held; and `RdcuSvcKeptDone(host)` once for the controller after the last of them. It names two alternatives for this repository to weigh: the callback run once with a kept status, which changes the ownership rule, and a query of the held set after the stop (question 115).

## 2. The retention states over the contract

No core defines the contract's entries yet (`rdcuhost.h` 22-23; `src/include/README.md`). What a core will hold is set by the contract and by the records of the cores that move onto it:

- **After an unproven halt, at the stop's step 3** (record 0006, choice 6 and choice 8, "The order", step 3): a transfer that gave the controller client pages directly is not put on the completion queue; it is held, its pages pinned and mapped for the rest of the run. The xHCI core holds these when it is moved onto the contract (record 0034, choice 8, "teardown", and the record of its own that start, recovery and stop take, record 0034, section 2); today xHCI98's host side keeps the requests parked (record 0006, choice 8, evidence: `hcd_ctl.c` 5799-5803).
- **Outside a stop**, in the cores that come from WINUSB 1.4 when they move onto the contract (record 0036, section 2): the EHCI core's `Held` list (a queue head whose unlink the controller did not answer at a cancel, record 0016; a removed controller the host could not fence, record 0018; a fatal error whose halt is not seen, record 0018) and the interim xHCI core's (a fatal error whose halt is not seen; a removed controller not fenced, records 0018 and 0019). On the interim seam these are answered by `UsbXferRetained` (record 0036); over the contract they are told.

So a core may hold a transfer in deferred context (a fatal error found by the deferred entry), in work context (a cancel, the stop), and in the stop's step 3. The UHCI and OHCI cores take no client pages and hold none (record 0036, question 81); a core that holds none still makes the end-of-start notice (question 117).

## 3. The contract (version 0.4)

**`RdcuSvcXferKept(host, xfer)`**, a service the host defines. The core calls it once for each transfer it holds, in place of the transfer's callback, never for a transfer whose callback has run or will run. Before the call the core sets the transfer's `Status` to `RDCU_E_KEPT` and its `Actual` to 0 (question 119), and, when it held the transfer, it asked a deferred run (`RdcuSvcKick`, which the controller lock allows) so that the notice follows wherever the hold was made. The transfer given is the transfer itself or, in the executor's interim, a copy (`rdcuhost.h` 279-285) valid for the call only: the host finds its own request by `Context`, as it does in a callback. The copy exists in the interim so that the owner's storage can be reused for its next request; that reuse does not apply to a kept transfer, whose submitted transfer and the storage it is part of stay retained whether the notice is given it or a copy. From the call on, nothing comes back to the owner: the transfer's storage, its buffer, its page list and every page the list names stay the controller's for the rest of the run; the owner frees, reuses and changes none of them, nor the memory they are part of, and the core neither completes nor tells the transfer again (question 121). The call is the transfer's one end: "exactly once" (`rdcuhost.h` 250-253, 1013-1014) becomes "its callback runs exactly once, or it is told kept exactly once, never both".

Context: deferred, from a deferred run, or work, from `RdcuCtlRelease` (the stop's step 6, when no deferred run can be running), the places a completion callback of the controller runs (question 118; record 0006, choice 8, "Where the callbacks of a stop run"); never from `RdcuCtlStop` itself, which may return while a deferred run runs callbacks; no contract lock held; never nested in a callback or another notice of the same controller, nor at the same time as one. It may not wait and may not call into the controller except to read a status, the rules of a callback (`rdcuhost.h` 250-253). Cannot fail.

**`RdcuSvcKeptDone(host)`**, a service the host defines. The core calls it once for each start that reached `RdcuCtlRelease`, from `RdcuCtlRelease`, after the last `RdcuSvcXferKept` of that start, also when nothing was kept (question 117). From it on, the host knows the set of that start's kept transfers whole. Context: work, from `RdcuCtlRelease`; no contract lock held. Never waits. Cannot fail. A start that fails accepted no transfer and makes neither call.

**`RDCU_E_KEPT`** (-15), a status: "held by the controller for the rest of the run". -15, not -14, so that it has the value of rdc-usb-class-drivers' `RDCUCL_E_KEPT` (that repository's `rdcuclle.h`, where -14 is `RDCUCL_E_NOBW`); -14 is left unassigned here.

**What changes in the rest of the header**, each a comment:

- The callback (`rdcuhost.h` 250-254): it runs exactly once per accepted transfer unless the transfer is told kept.
- Ownership (273-285): a held transfer is told through `RdcuSvcXferKept`, in place of its callback; what is the owner's, as above.
- `RdcuCtlStop` (937-947): when the halt is not proven, the transfers held at step 3 are told, by the deferred run or by `RdcuCtlRelease`.
- `RdcuCtlRelease` (973-980): it tells any kept transfer still queued, after running the completions still queued, then calls `RdcuSvcKeptDone`.
- `RdcuCtlHalt` (949-961): a transfer told kept is never the host's to end, the halt seen or not.
- `RdcuCtlDestroy` (982-990): what a told transfer needs is retained for the rest of the run, not only "until safe".
- `RdcuXferSubmit` (1013-1017): "its callback runs exactly once, or it is told kept once".
- `RdcuXferCancelRequest` and `RdcuXferCancel` (1019-1031): a marked transfer that the core holds instead of ending is told kept instead of completing as cancelled; the work form's wait ends for it once it is held.
- The version (79): minor 4, "0.4: RdcuSvcXferKept, RdcuSvcKeptDone, RDCU_E_KEPT (record 0038)" (question 116).

**For the hosts.** A host defines the two services when it links a core that calls them: the binding is at link time (principle 1), and no core on the contract is linked by a host yet. rdc-usb-windows's `src/wdm` builds the xHCI candidate, which does not call them until its teardown moves (record 0034); the host's definitions come with that move, in that host's own record. What a host does in them is its own; rdc-usb-class-drivers' adapter claims the transfer kept under its own lock and puts it on its pipe's kept list, and its drain dispatches the kept completion (its record 0008, section 4.1).

## 4. The helper, `src/common/rdcukept.c`

A core on the contract keeps its kept transfers with a helper of `src/common` (question 120), so that the rules above are written and tested once:

- `RDCU_KEPT`, a queue in the core's controller state: the transfers held and not yet told, linked through one word of each transfer's `Core[]` (`RDCU_KEPT_LINK`, word 7, which a core using the helper gives to it), with counts of the transfers held and told in the start, whether the start's end was told, and the holds refused after it.
- `RdcuKeptReset(k)`: at the start, before admission opens; work context, before the queue is reachable. The counts and the end go back to zero; a transfer held in an earlier start was told then.
- `RdcuKeptHold(k, host, xfer)`: where the core holds the transfer, the controller lock held, any context the lock is taken in; never waits. Writes `Status` (`RDCU_E_KEPT`) and `Actual` (0), appends, and asks a deferred run (`RdcuSvcKick`) when the queue was empty, so that a hold with no tell after it in the same entry (a cancel's in work context, the stop's at its step 3) is told by the next deferred run. A core holds a transfer at most once for one submission, deciding under the controller lock between holding it and completing it; a second hold would corrupt the queue or tell the transfer twice, and the helper does not detect it. Never after `RdcuCtlClose`, from which the core asks no `RdcuSvcKick`. After the start's end it refuses (`RDCU_FALSE`), counts the refusal and leaves the transfer untold and held: a core that holds after its release has a fault the count shows.
- `RdcuKeptTell(k, host)`: from a deferred run, after the core has run its completions, no contract lock held; never at the same time as another tell, the end or a callback of the controller, which the deferred entry's own serialization gives (`rdcuhost.h`, `RdcuCtlDeferred`). Detaches the queue under the controller lock (`RdcuSvcCtlLock`), lets the lock go, and calls `RdcuSvcXferKept` for each in the order held, reading each link before the call.
- `RdcuKeptEnd(k, host)`: from `RdcuCtlRelease`, work context, no contract lock held, after the completions still queued, when no deferred run can be running (so no tell). Tells what is left, until the queue reads empty under the lock, marks the end in the same hold, lets the lock go and calls `RdcuSvcKeptDone` once; a second call in the same start does nothing.

It includes `rdcuhost.h` and no other header; it calls `RdcuSvcCtlLock`, `RdcuSvcCtlUnlock`, `RdcuSvcKick`, `RdcuSvcXferKept` and `RdcuSvcKeptDone`, nothing else. It is the first file under `src/` that calls the contract's services, so the first link of `scripts/build-usb.ps1`, which lists every name the objects under `src/` leave unresolved and expects only the interim seam's services, expects the contract's services too (`rdcuhost.h`'s `RdcuSvc` names); a name outside both still fails it.

## 5. What stays

No core changes behaviour: none is on the contract yet, and the cores on the interim seam keep record 0036's query. The interim seam (`usbos.h`, `usbnt.h`) is unchanged. `candidate/xhci98` is unchanged: its teardown moves with record 0034 (branch `wt/move-7`, the engine's move), and it takes the helper then; nothing of this record touches the files that move changes, nor `hostlib/vxd` (record 0035, branch `wt/vxdh`). Every other service and entry of the contract keeps its meaning; a held transfer's pages stay pinned as before (choice 6).

## 6. Questions for the maintainers

Numbered from 115. Each was decided under the maintainers' standing instruction, its recommended option, (a), taken, [an independent review] checking it and agreeing ("Decided" above).

**Question 115: how the core tells the host what it keeps.**
- (a) Two notices of the host's: `RdcuSvcXferKept(host, xfer)` once for each kept transfer, in place of its callback, and `RdcuSvcKeptDone(host)` once after the last (recommended: P14's own form, which rdc-usb-class-drivers' record 0008 is written against; it keeps the callback's ownership rule, "the buffer is the owner's again when the callback has returned", without an exception, and tells each transfer when it is held, so a drain ends at once rather than at the stop).
- (b) The callback run once with a kept status: no new service, but the callback's return no longer gives the buffer back, an exception every owner must test in every callback, and a callback that does not know the new status frees retained memory.
- (c) A query of the held set after the stop: tells nothing before the stop, so a drain on a transfer held by a cancel (the EHCI core's unanswered doorbell) still waits for the stop; and the host must walk the core's state at a time it chooses.

**Question 116: the version.**
- (a) Minor to 0.4 (recommended: two services and a status added, as 0.2 added `RdcuSvcBusMasterOff` and `RdcuCtlHalt` and 0.3 changed `RdcuSvcAtomicAdd`; a host that states 0.3 is told by the number that it lacks them).
- (b) Kept at 0.3, as an unstable draft may change between drafts without counting as a change (`rdcuhost.h` 9-11).

**Question 117: when `RdcuSvcKeptDone` is made.**
- (a) Once for each start that reaches `RdcuCtlRelease`, from it, after the last notice and the last completion of the start, also when nothing was kept (recommended: the release is the one point at which no deferred run can be running and admission is closed, so nothing can be held later; a call made always gives the host one fixed point to close its own account, with no case for "none").
- (b) Only when at least one transfer was kept: a host cannot tell "none" from "not yet".
- (c) At the end of `RdcuCtlStop`: a transfer held at step 3 may still be told by a deferred run after the stop returns, so the notice could come before the last of them.

**Question 118: where a kept transfer is told.**
- (a) Queued under the controller lock where the core holds it, and told from a deferred run or from `RdcuCtlRelease` (the stop's step 6, when no deferred run can be running), never from `RdcuCtlStop` itself, outside every lock, serialized with the controller's callbacks (recommended: P14 asks for no contract lock held, and this is the path completions already take, so a host's handler meets the same context as its callbacks).
- (b) Called where the core holds the transfer, under the controller lock: against P14, and a host's handler would run inside the core's locked path, able to do nothing but queue.

**Question 119: the transfer's status when told.**
- (a) `Status` `RDCU_E_KEPT` (-15, the value of rdc-usb-class-drivers' `RDCUCL_E_KEPT`) and `Actual` 0, written by the core before the notice (recommended: a host that logs or maps the status sees a stated value, and no byte is claimed moved for a transfer whose data the controller may still be moving).
- (b) `Status` and `Actual` left as they were: a host reading them sees whatever the core last wrote, or the owner's initial values.

**Question 120: where the core's side lives.**
- (a) One helper in `src/common` (`rdcukept.c` and `rdcukept.h`), the queue, the hold, the telling and the end, which every core on the contract uses, tested now with a fake host (recommended: what two controllers share goes to `src/common`, `AGENTS.md`; the rules of section 3 are written once and the cores, when moved, only call it).
- (b) Each core writes its own when it moves: the same rules written and tested several times.
- (c) The contract's change only, nothing of the core's side until a core moves.

**Question 121: a halt seen after a transfer was told.**
- (a) Final: a told transfer is never called back and never told again, also when the core later sees the controller halt (the EHCI core's `EndHeld` at a stop that sees the halt); its memory stays retained for the run (recommended: P14's "a transfer so told is never also called back"; the owner has already ended its count by the notice, and the rest of the run is no more than the controller needs).
- (b) Called back after a later halt: a second end of one transfer, against "exactly once".

## 7. How it is tested

- `tests/host/test_kept.c`, linked with `src/common/rdcukept.c` and a fake host that defines the controller lock, `RdcuSvcKick`, `RdcuSvcXferKept` and `RdcuSvcKeptDone` and records each call with whether the lock was held: nothing held (no notice, `RdcuSvcKeptDone` once, a second end silent); three held (a deferred run asked once, at the first hold; told once each, in the order held, the lock never held at a notice, each link cleared, each `Status` `RDCU_E_KEPT` and `Actual` 0 as the notice reads them); a tell with nothing queued (no call); holds between tells; a hold made while a notice runs, as another processor's deferred run would (told by the next tell, or by the end before `RdcuSvcKeptDone`); a hold after the end (refused, counted, no deferred run asked, not told, no second `RdcuSvcKeptDone`); a reset and a second start (its own `RdcuSvcKeptDone`); the lock's takes and releases balanced; a run of notices that does not end stops the test as a failure. Not tested, being preconditions on the core rather than behaviour of the helper: a transfer held twice, and two tells at once; they are the moved cores' to keep, and tested with them.
- The suite must fail against altered copies of the helper: `RdcuSvcKeptDone` called before what is left is told; the end not looping when a hold comes during its tell; a notice made with the lock held; the queue not detached (told twice); the end not guarded (a second `RdcuSvcKeptDone`); a hold after the end accepted; the status not written; `Actual` not set to 0; the link not cleared at the notice; no deferred run asked at a hold.
- `tests/compile/contract_host.c` defines the two services and asserts `RDCU_E_KEPT`; `tests/compile/build-contract.ps1` on the toolchains found.
- `scripts/build.ps1`'s steps: the text and rule checks, the per-unit compiles with `rdcukept.c` a unit and the first link expecting the contract's services, the host suites with MSVC 6.0 and Open Watcom 2.

Recorded in `docs/testing/kept-transfers.md`. No emulator reading is possible: no core on the contract runs yet.
