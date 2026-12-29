# 0123 - Bulk streams as entries of the contract

Status: proposed, contract 0.49.

## Why

rdc-usb-dos drives USB Attached SCSI at SuperSpeed (its record 0046,
section 9). The xHCI core already opens and closes streams (rdcuxhc.h,
queued configuration work), but a host of the contract's device layer that
links no configuration queue has no call for it.

## The entries

    RdcuPipeStreamsQuery(pipe, &count, &answer)
    RdcuPipeStreamsOpen(pipe, count, declaration, handles, &answer)
    RdcuPipeStreamsClose(pipe)

The words are rdcustream.h's. `pipe` is an open SuperSpeed bulk pipe of the
device layer. Query answers the streams an open may ask for: 0 where the
controller (the broken-streams list included) or the endpoint has none.
Open is exact: `count` handles in `handles`, the one of Stream ID n at
index n - 1, each a pipe for RdcuXferSubmit, RdcuXferCancelRequest,
RdcuXferCancelOne and RdcuXferCancel. StreamId stays 0 in every transfer.
No handle is given to RdcuPipeClose or to Open. RdcuPipeReset on the pipe or
on a handle is the endpoint's (G5). Close ends what the streams hold as
cancelled and makes the handles invalid; a host cancels its handles first.
RdcuPipeClose of the pipe closes its streams, as before.

The handles are device-layer pipe handles, as RdcuPipeOpen's are.

The answer of an open says what a host may do next. Clean, with the endpoint
as it was and nothing of the streams reachable by the controller:
RDCU_E_NOT_SUPPLIED (no streams here), RDCU_E_NOMEM (memory or the
controller's Resource Error), RDCU_E_PARAM (a count of 0 or above the
query's, or a pipe with streams open), RDCU_E_BUSY (a reset's gate),
RDCU_E_GONE. RDCU_E_IO: a command or the device failed and the endpoint's
state is not established; the host selects and binds nothing on it until a
port reset or the device's departure. A close that does not answer RDCU_OK
leaves the same unknown state, and the controller may still reach the
streams' memory.

One exception to RDCU_E_PARAM: in a port reset's Restore step, where the core
has kept the pipe's streams (rdcuhost.h, RdcuDevReset), an open with the same
count and declaration answers the handles they have (G7).

Context: work, on the controller's work sequence; lock not held; may wait.

## A command of an open that does not complete

Elsewhere on a controller that is not listed for isolation, a command that
never completes resets the controller (xhci_enumctl.c,
hcdCommandWaitOrdinary). An open may be made while another device of that
controller is the system disk, so its commands wait as on a listed
controller (hcdCommandWaitIsolated): where the abort of the command ring is
answered, the open's Configure Endpoint fails this device alone and the
controller is not reset. A Stop Endpoint keeps the reset, as everywhere
(XhciTolAbortKeepsReset). The device's teardown then stops the endpoints of
what the open left before Disable Slot, as on a listed controller. The reset
also stays for an abort that is not answered: the
command ring is then dead and only a reset brings it back. The recovery
past an aborted Configure Endpoint is so far run in models only.

## What each state answers

A pipe is fenced from the start of an open until the endpoint is an ordinary
one again: after an open refused with the endpoint as it was, after a close
that answers RDCU_OK, or when RdcuPipeOpen gives the pipe anew. While it is
fenced RdcuXferSubmit on the pipe itself answers RDCU_E_REFUSED, so it does
while the streams are open, while an open or a close is under way (a
completion callback or the deferred entry may run then) and after either has
failed with the endpoint's state unknown.

The stream entries and the pipe's close, by the device's state. PARAM, BUSY,
IO and GONE are the RDCU_E_ codes; "handles" is the G7 answer above.

| State | Query | Open | Close | RdcuPipeClose |
|---|---|---|---|---|
| running, no streams | OK | OK | PARAM | OK |
| running, streams open | OK | PARAM | OK | OK, streams closed |
| running, after a failed close, streams still attached | OK | IO | OK where the retry succeeds | OK |
| running, after a failed close, streams detached | OK | IO | PARAM | OK |
| interface unsettled, no streams | OK | IO | PARAM | OK |
| interface unsettled, this pipe's streams open | OK | IO | OK | OK, streams closed |
| controller failed, its recovery not yet run | OK | IO | IO | IO with streams attached, else as for any pipe |
| alternate setting rolled back, the pipe opened again | OK | PARAM until a close | OK | OK, streams closed |
| port reset, in Begin | BUSY | BUSY | OK | OK |
| port reset, running (the reset has taken the pipe's open mark) | PARAM | PARAM | PARAM | BUSY |
| port reset, in Restore | OK | OK, or handles for kept streams | BUSY | BUSY |
| frozen (failed alone) | GONE | GONE | GONE | OK, streams left to the teardown |
| gone (removal, or told absent) | GONE | GONE | GONE | OK, streams left to the teardown |
| device suspended | OK | BUSY | BUSY | BUSY with streams, else OK |
| controller suspended | BUSY | BUSY | BUSY | BUSY with streams, else OK |
| controller stopped or removed | GONE | GONE | GONE | as for any pipe |

The order of the checks: the arguments and the pipe first, then the device.
So a Close of a pipe with no streams answers PARAM in every state of the
device. An Open of a pipe with a transfer of its own still outstanding, or a
cancel of it still owed, answers BUSY with nothing done. Where the table has
OK for RdcuPipeClose, what its drain or its close of the streams answers
(TIMEOUT, CANCELLED, KEPT, IO) is answered as before. After RdcuCtlDestroy no
handle is left to ask with.

The default pipe and a stream's handle answer PARAM to the three stream
entries and to RdcuPipeClose in every state, and so does a pipe that is not
open to the three stream entries.
xhci_adapt_dev.c applies the device's rows from one place
(xhciAdaptStreamsState).

The entries of the transfers, on the pipe and on a stream's handle:

| Entry | streams open or between, on the pipe | on a stream's handle |
|---|---|---|
| RdcuXferSubmit | REFUSED (GONE first, for a gone device) | as on any pipe: GONE, REFUSED in a reset's gate |
| the three cancels | every stream's transfers (below) | that stream's alone |
| RdcuPipeReset | the endpoint's (G5) | the endpoint's (G5) |

A cancel on the pipe itself while its streams are open is the endpoint's: it
ends the transfers of every stream, those submitted until it is through
among them. The request form marks only the pipe's own, of which there are
none, and so answers 0 and ends them all the same; RdcuXferCancelOne finds no
stream's transfer on it. The work form waits for the pipe's own list alone:
its return does not say that the streams' callbacks have run. A host that
means one stream cancels on that stream's handle.

A request cancel on a pipe already closed, as a stream's is while a close
runs, or of a device gone, marks and owes no hardware part: whoever closed
the pipe drains it.

In the walked states the reset's, the rolled-back and the unsettled rows are
set in the records by hand; no real reset, cycle or failed reset runs them,
and the failed controller's row and a gone device whose pipe a cycle has
unmarked (PARAM) are not walked.

RdcuDevSelectAlt, RdcuDevSelectConfig and a cycle close the pipe with its
streams, as they close any pipe; a port reset keeps both. A suspend and a
resume of the controller change nothing of the streams. A removal and
RdcuCtlDestroy free them with the device's teardown, after its Disable Slot.

Inside upcalls. RdcuSvcDevPresent: every entry as in the running state; an
open whose command is aborted there marks a device not yet published, which
is cycled as soon as the presentation succeeds. A reset's Begin and Restore:
the rows above. RdcuSvcDevAbsent: the gone row. A completion callback is
deferred context, where the three stream entries are not called.

The host tests walk the rows of the first table but the last
(test_xadapt_pipes.c), and the submit's and the presentation's
(test_xhci_adapt.c); tests/test-xhci-streams-state-mutations.py runs them on
altered copies. The controller commands below the entries are stubbed there.

## Through the controller's rings

test_xhci_streams_e2e links every file of src/xhci and the units of
src/common the core's image takes, with no stub, on the fake host and against
a model of the controller and of one SuperSpeed device (tests/host/
xhci_model.c): registers, one port, the command and event rings, the device
and stream contexts and the transfer rings. It starts the controller, lets
the core enumerate the device, opens two streams on a bulk IN pipe and puts
one 512-byte transfer on each. It runs, with both request forms of the cancel
(RdcuXferCancelRequest, the abort of that stream; RdcuXferCancelOne, the
core's cancel service):

- stream 1's cancelled with the controller executing stream 1 or stream 2:
  Stop Endpoint, one Set TR Dequeue for stream 1 alone, stream 1's ended
  once as cancelled with its endpoint stopped and its buffer untouched,
  stream 2 rung again and completed once with its data, stream 1 used again;
- a late Stopped or Success event for the cancelled TD, before the Set TR
  Dequeue completes and after stream 1 is in use again: it ends nothing;
- a Stop Endpoint or a Set TR Dequeue that never completes (and, once, an
  abort that is not answered): after the command timeout the command ring is
  aborted, the controller reset and reported failed, the device told absent
  and each transfer ended once, the stream memory held until the reset; the
  recovery starts the controller again, the device is enumerated anew and
  its stream 1 carries data. The cancelled transfer ends as gone where the
  Stop Endpoint hung, as cancelled where the Set TR Dequeue did;
- the device leaving with both outstanding, with and without a cancel: the
  endpoint stopped, Disable Slot, the stream memory held at it and given back
  after; the same with a Stop Endpoint or a Disable Slot that never
  completes, the memory then held until the controller reset.

The query, the open and the close run the core's own functions there:

- the count a query answers, for four sizes of the controller's array or the
  companion's MaxStreams and for either having none, and an open of one more
  refused with nothing sent;
- an open whose Configure Endpoint succeeds, is refused, ends Resource Error,
  is never answered or is aborted, the first three also after the pipe has
  carried a transfer, and one whose CLEAR_FEATURE is stalled: the answer, and
  the stream memory held where the command succeeded, given back at once where
  it was refused or never sent, held until the controller reset where it was
  never answered, and until the cycled device's Disable Slot where it was
  aborted;
- a close, with a transfer out on each stream, whose Configure Endpoint
  succeeds, is refused, is never answered or is aborted (on a controller
  listed for isolation and on one that is not), and one whose CLEAR_FEATURE is
  stalled, then closed again: the stream memory given back by a successful
  close alone, and after a failed one held until the reset or the cycled
  device's Disable Slot.

And a transfer's callback that submits again on its stream and then asks the
stream's cancel (at once, or first from the callback of the transfer it
submitted), with and without RDCU_CAP_PASS_AT_ONCE: during
RdcuPipeStreamsClose, during RdcuPipeClose, and as the device leaves (alone,
where the submits are refused, and with both streams' cancels asked as it
does). Every accepted transfer ends exactly once, no wait of the core's runs
without end and the stream memory is given back.

That the endpoint is held while its context is replaced is read in the core's
own record at the command: the fence refuses a host's submit there, so no
entry of the contract shows it.

tests/test-xhci-streams-e2e-mutations.py breaks a step of these in copies of
the tree, and a check of the suite fails on each.

## What stays unproved

The model is not a controller. It executes a stream's TD when the test says
so and only after a doorbell for that stream since the last stop, posts a
Stopped event only for the stream the test names and with nothing moved, and
a command that hangs is never carried out, so a Configure Endpoint that was
carried out and not reported is not run. Of what software owes the controller
before a command it holds the core to two things, as the command is taken:
a Configure Endpoint drops no Running endpoint, a deconfigure's included
(xHCI 4.6.6 also allows a Running one that is idle; the model is stricter),
and at a Disable Slot no endpoint is Running with a TD on a ring of its (a
Running one that is idle is allowed, 4.6.4). It does not look for transfer
events still unread at either, nor for a command for the slot still
outstanding.

Not run: a TD stopped part way or completing between the cancel's mark and the
Stop Endpoint, a transfer of several TRBs or to the device, a late command
completion, a Stop Endpoint or Set TR Dequeue refused, a transfer's halt or
stall, the work form RdcuXferCancel called by the host, an open or a close in
a port reset, the endpoints held to the stream contract of a flagged
controller, and the QEMU flavour. A controller listed for isolation runs one
close alone. No suspend of a controller or of a device with streams open, no
removal inside an open or a close, and no real drive or controller is read.

## Scope

The xHCI core fills the three members at the end of its table. The other
cores leave them RDCU_NULL, and the front answers RDCU_E_NOT_SUPPLIED. No
existing entry changes for a pipe that never had streams. The contract's
version moves to 0.49, which every host states at its start, so each is rebuilt
whether it calls the entries or not; rdc-usb-windows' hosts open streams
through the queued configuration work as before. No Windows host is built or
read with this change.
