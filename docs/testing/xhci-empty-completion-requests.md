# xHCI deferred entries during a submit

The x86 MSVC 6.0 adapter fixture paused the submitter with
Submitting set and ran the deferred entry on the same modeled processor.
The modeled drain retired a transfer on the first entry and asked for
a slot completion pass on every entry, including empty ones. The
production adapter ran the completion and its kicks drove subsequent
entries, with an eight-entry bound.

At core 622b111018dabfe81b90ab7063fbe5a3281bed01, with only the fixture
changed, the transfer completed once and the empty-entry bound failed.
With design record 0090 applied, the transfer completed once and the
next empty entry let the submitter resume. The adapter passed 1,717
checks. The companion BOT adapter suite passed 513 checks.

## A completion blocked by a kept notice

The same x86 fixture retained the empty-drain case and added two cases.
A request cancel ends a gated transfer while counted in Submitting.
At the unlock, with DoneList empty, HcdIoDeferred requests a deferred
pass for the Ended entry. The pass reports one cancelled completion.

In the other case a work-context pass runs a callback that submits a
transfer. The fixture pauses the submit at its unlock while a kept
transfer is waiting for its notice. One deferred entry records the
notice debt. A modeled event then retires another transfer, and any
kick from that drain runs another entry, up to eight. With the original
empty-drain guard the bounded-requeue assertion failed. With the debt
guard the first refused entry queues nothing. The last work pass out
kicks once, and the next deferred entry tells the kept transfer and
completes the retired transfer once. The nested submission also
completes once when cancelled.

With the debt guard the adapter passed 1,744 checks and the companion
BOT adapter passed 513 checks, with zero build warnings in both suites.

## Serialized drains and admission during a kept notice

The serialized-host case retires a transfer on the first modeled drain
and asks for a completion pass on both that drain and the next empty
one. On 5de701d8, the transfer completed once and the empty drain
queued another entry. With the guard, the real completion got its pass
and the empty drain left the kick count unchanged. A request with a
queued completion while the serialized gate was held also left
service to the gate owner without a kick.

In the at-once case, the kept notice callback submits a transfer.
The model retires another transfer and requests service while that
submit is paused. The requests set PassOwed without kicking, and
the same deferred entry completes the retired transfer once after
TellBusy clears. Removing only the TellBusy check from the previous
adapter failed the debt, kick and same-entry completion checks.

Both request cancels end a gated transfer during a kept notice.
On 5de701d8 each queued another entry and left its callback pending
after the notice returned. With the guard, both leave a pass owed
without another kick and complete the cancelled transfer once in the
same deferred entry. The request-all form still wakes hardware work.

The MSVC 6.0 x86 adapter passed 1,796 checks. The BOT and pipe adapter
companions passed 513 and 541 checks, and the device adapter companion
passed. All four built without warnings.

## Completion already covered by a serialized drain

With the revised MSVC 6.0 x86 fixture and the adapter from d0e5c0da,
the single-completion serialized drain completed once but kicked the
host. That was the fixture's only failure. With the drain marked, it
completed without a kick, as did the next empty drain. A work-context
request with a queued completion outside the drain kicked once, and
the requested entry completed the transfer.

A separate case starts a real deferred gate hold. During its kept
notice, the fixture switches to work context, retires a transfer and
asks for a pass. On 5de701d8 the request kicked instead of leaving
GateOwed, and the owner did not finish the transfer in that hold.
On d0e5c0da and with this change, the owner saw GateOwed and completed
the transfer in the same hold without a kick. A later entry delivered
no duplicate callback.

The submit-during-notice case was also built against the unmodified
xhci_adapt.c from 7f5e9f0f in a scratch copy. With a real completion
queued while TellBusy alone blocked admission, the first and repeated
requests kicked instead of leaving a debt. The debt at notice return
and the same-entry completion checks also failed. All four checks
passed with 5de701d8, d0e5c0da and this change.

The changed adapter passed 1,811 checks. The BOT and pipe companions
passed 513 and 541 checks, and the device adapter companion passed.
All four MSVC 6.0 x86 builds reported zero warnings.

## Completion already covered by serialized staging

The adapter fixture starts serialized deferred service with an empty
event drain and an IN transfer waiting on StageCopyQueue. Its staging
hook models the handoff to DoneList and calls the adapter's real
completion request. The same gate delivers one successful callback.
With production sources from 685c3924, the fixture saw one extra kick.
With the drain marked through staging it saw zero.

The fixture's staging hook models a full budget and calls the host's
kick service directly while InDeferredDrain is set. The adapter
preserves that kick and returns with StagePending set. The next entry
delivers the callback and clears StagePending. The fixture checks that
the drain mark clears after each entry, including the copy-out and
cancellation cases.

In tests/host/test_xhci_stagecopy.c, "copy-out requeued at the pass
budget" gives HcdStageComplete a full budget, so hcdStageCopyWait calls
the production hcdStageKickLocked. The test sees one kick before any
copy and one publication on the retry. "kick during deferred copy"
also calls the production helper during mapping and checks that the
kick remains pending after the pass.

A staging hook also switches to work context and requests cancellation
of a gated transfer. Both adapters deliver one cancelled callback from
the same deferred gate. The old adapter kicks once during the request
and the changed adapter needs no extra kick. A later entry delivers no
duplicate callback.

The MSVC 6.0 x86 adapter passed 1,862 checks. The BOT and pipe adapter
companions passed 513 and 541 checks. The device adapter and staging
copy suites also passed. All five builds reported zero warnings.
