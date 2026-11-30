# 0090. Completion requests during an xHCI submit

Status: Agreed.

The event drain calls HcdIoDeferred after it releases the controller
lock, including when it took nothing off the event ring. With
RDCU_CAP_PASS_AT_ONCE and a submit in progress, that call queues a
deferred entry. An interrupt can preempt the Windows 98 SE controller
worker before the submit decrements Submitting. The deferred entry can
deliver the transfer callback, but the next empty drain queues another
entry on the same CPU. Repeating that insertion prevents the worker
from reaching the decrement.

Under the controller lock, the Submitting branch inspects DoneList and
the adapter's Ended list. An empty request needs no kick. If a kept
notice blocks a completion pass, a request with queued completions sets
PassOwed. Repeated drains can leave that same debt while the interrupted
pass is paused.

When TellOwed is set and a pass is active, the last pass out kicks the
deferred entry. When TellBusy is set, the deferred entry that owns the
notice checks PassOwed after it clears TellBusy. If the last pass has
already left with TellOwed set, its kick is already queued or the
deferred entry is servicing the debt. The controller lock serializes
publication of the debt with those checks. A queued completion with no
notice blocking admission still requests a deferred run while Submitting
is set. The deferred entry can make the pass even if the submitter is
still paused.

Exercise an interrupted submit with an empty drain, a waiting transfer
ended by a request cancel, and repeated drains refused behind a kept
notice. Verify that the last pass out kicks once and the next entry makes
the notice and drains the owed completions. Read the baseline and changed
bodies with the same fixture. Then build the x86 Windows driver against
the new core pin and read the 98 SE and XP Tree save paths and topology
controls.

## Hosts using the serialized gate and request cancels

A request for deferred completion service checks DoneList and Ended
under the controller lock for both host modes. The serialized gate
records GateOwed when its owner is already running, so that owner
repeats the pass before letting the gate go. When the gate is idle, a
queued completion still kicks the host. The first held transfer
requests its notice through RdcuKeptHold. The interrupt, work and
timer entries keep their own requests for service.

Both request cancels use the same admission checks for local ends.
A hardware cancel still wakes the work entry. A kept notice running
or owed leaves PassOwed for the notice owner or the last pass out.
The stop and release entries retain their own completion passes.

Read an empty event drain and a real completion with a serialized
host. With an at-once host, submit inside a kept notice and retire a
transfer during that submit. Exercise both request cancels from the
notice and verify the deferred loop services the debt after the
notice returns. Compare with the previous adapter in the same host
model before building the Windows candidate.

## Serialized requests from the deferred drain

A serialized host marks the event drain under the controller lock.
The same deferred entry reaches the completion gate after the drain,
so a queued completion needs no kick while that mark is set. If the
gate already has an owner, the request still sets GateOwed. The entry
keeps the mark through staging and clears it before gate admission.
A staging copy-out can publish a completion for that same gate. A
staging budget retry still kicks through its own pending bit. Each
entry uses its initial host mode to pair the mark's set and clear.
Requests in at-once mode bypass the mark even if start changed the mode
while a serialized entry was active. The controller lock
serializes the mark and the request's decision, and the host contract
serializes deferred runs of the same controller. Requests outside the
drain, at-once admission and the separate notice and host wakeups keep
their existing service paths.

Read a single completion batch and the following empty drain with a
serialized host, then request another pass from work while a real
deferred gate owner is delivering a kept notice. Check that the work
request leaves debt with that owner, which completes the transfer in
the same hold. Compare the batch with the previous adapter. Read the submit
during a kept notice against the original empty-drain guard and the
current adapter, checking the debt, kick count and same-entry callback.

In the serialized adapter fixture, read a modeled staging copy-out with
an empty event drain and a work-context cancellation while staging runs.
Compare kick counts and callback delivery on the previous and changed
adapters. Check that the changed adapter preserves a modeled staging retry
kick while the drain mark is set and clears the mark at the end of each
entry. In the staging-copy suite, exercise the production budget requeue
and its retry kick.
