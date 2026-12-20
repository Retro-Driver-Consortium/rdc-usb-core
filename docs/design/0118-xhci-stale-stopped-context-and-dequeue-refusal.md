# 0118 - xHCI stale Stopped contexts and dequeue refusals
Proposed. Release 2 task 4.16.

## 1. Evidence and scope

In a field report on an AMD Matisse controller under Windows 7, a Set TR
Dequeue Pointer for an isochronous OUT endpoint completed with Context State
Error. The Output Endpoint Context read Stopped. The whole-controller
recovery dropped the other devices on that controller.

The accompanying diagnosis identifies a restart between cancellations.
In the 0.2.1.0 core, `hcdCfgCancelPipe` rings the endpoint doorbell for
surviving transfers after moving the dequeue. `hcdCfgQuiesce` relies on the
Output Endpoint Context and can skip the Stop on the next cancel, abort, or
`hcdCfgSwitchDetach` during alternate selection. Linux commit
42b7581376015c1bbcbe5831f043cd0ac119d028, "usb: xhci: Limit Stop Endpoint
retries" (`drivers/usb/host/xhci-ring.c`, `xhci_handle_cmd_stop_ep`),
describes a hidden restarting state after a doorbell that reads as Stopped,
and bounds retries while the endpoint still reads Stopped.

## 2. Track doorbells until the endpoint is stopped

Keep a bitmap per slot in the controller extension. Set the DCI bit in
`XhciWriteDoorbell` after the write guards, under the controller lock.
Command doorbells and invalid Targets have no bit. The doorbell index selects
the slot and Target bits 7:0 select the DCI, per xHCI section 5.6. Stream
doorbells for one endpoint share the same bit.

At a matched successful command completion, use the submitted command's
Slot ID and Endpoint ID to clear the bit for Stop Endpoint or Reset Endpoint.
If the same endpoint was rung after submission, retain its bit: the write
could restart it after the command took effect. The command engine has one
outstanding TRB, so a mask reset at submission records the slot's later
doorbells without a wrapping generation counter.
Use the completion event's assigned Slot ID for Enable Slot. Clear the
whole slot for Enable Slot, Disable Slot and Reset Device. A refused or
unmatched command proves no stop. Apply these changes under the controller
lock before publishing the completion to its waiter. Clear the bitmap on
slot forget and controller initialization or HCRST, before new endpoint
doorbells can be issued. A successful Configure Endpoint also clears the
bits for contexts it drops, including when the same DCI is added again
(xHCI 4.6.6). Configuration has already quieted the old pipes and has yet
to publish their replacements. A state-preserving resume keeps its evidence.

A single accessor reads the bit under the controller lock. A pure tolerance
helper maps Stopped with the bit set to Running for Stop decisions. All
other states keep their meaning. Use the effective state in these decisions:

- `hcdCfgQuiesce`, shared by cancel, abort and alternate detach.
- `hcdCfgStreamsPlaced` and the stream pre-check in `hcdCfgSetDequeueOne`.
- `hcdCfgDeqReadBack`, including the resend check and the restart branch
  after a refused resend.
- `HcdCfgQemuStreamResync`, including the state read after a refusal.
- `hcdCfgResetQuietAs`, including its frozen-device check.
- `hcdSuspStop`, retaining SP=1 and its transfer-event watch and rewind.

Retain the QEMU state override before applying the helper. The configuration
dequeue paths start a restart window at the first Context State Error with
a raw Stopped context and outstanding doorbell evidence. They retry while
the contract clock has advanced by at most 100 ms plus one clock resolution
step. The 100-wait cap also bounds the loop if the clock freezes (record
0103). A raw Running read uses the short bound. Both states spend the same
retry count. If the bound ends on Context State Error with a raw Stopped
read, take the endpoint as Stopped and forget that DCI's evidence under the
controller lock. As in Linux, this lets dequeue proceed, with the Set TR
Dequeue retry and device recovery as the backstop. The waits run in work
context with the controller lock released. Cancellation ends the loop
before another Stop and returns Running for failure handling. A stream
read-back that repeatedly loses its Stopped state between samples also has
a finite pass count.

QEMU stream resync keeps its own command cap and adds no waits. Selective
suspend issues one SP=1 Stop per endpoint in each Stop stage, with its
existing event watch and rewind. A Context State Error while the endpoint
still appears active fails suspend through the existing rollback path.
If the refusal read raw Stopped and a second raw read during rollback
still reads Stopped, forget that endpoint's evidence before rollback
can ring a doorbell.

RESET_PORT issues one Stop per active endpoint. A successful Stop permits
drain. A Context State Error permits drain only when the effective state
is no longer Running. If the endpoint may still be active, keep its queue
and ring for the reset-port failure's device-cycle path. An aborted or left
Stop still requests CMD_KEPT before any drain.

## 3. Limit recovery to the device

On Context State Error in `hcdCfgSetDequeueOne`, use the existing
`HCD_CFG_DEQ_RETRIES` bound for every pipe. Send a bounded Stop before each
retry regardless of its context read, except when the endpoint reads Halted.
A Halted read still belongs to the endpoint halt recovery path. Repeat Set
TR Dequeue only if Stop settles at Stopped. Preserve stream-specific
read-back, repair and QEMU counters.

Generalize the device mark and its cycle latch to cover a terminal dequeue
refusal or a Stop given up during the retry. `hcdCfgFault` uses that mark to
queue one device cycle for a presented non-hub device with a PDO group.
Departure takes precedence over the dequeue mark. A zero PDO group
implies the device was not presented. An unpresented non-hub device
fails its enumeration step alone. Frozen devices keep their existing
settlement. Hubs and Stops that were aborted or left outstanding keep
their controller recovery policy.
Keep the retry, refusal and cycle notes, using stream ID zero for a
non-stream pipe where the note carries a stream ID. The host contract
and device presentation order stay as they are.

One alternative is to keep the context as the sole evidence and recover
only after a refusal. It leaves the common cancel and detach sequence
issuing commands the controller can refuse. The proposal adds prevention
at the shared doorbell and command paths, with the retry as a backstop.

## 4. Restart strict-checker logging independently

Move both strict checker de-duplication map clears into
`HcdStrictForgetSlots`, which already runs at start and when a controller
reinitialization takes away its slots. Each controller lifetime can then
report its first refusal and its first predicted violation. Repeated events
within that lifetime remain de-duplicated. Counter ownership and the
strict checker's state tables stay as they are. Keep this change
independent of the dequeue recovery changes.

## 5. Verification

- Replay a cancel with survivors on a non-stream isochronous endpoint.
  Leave the fake context at Stopped. For the next cancel, abort and
  SELECT_INTERFACE detach, verify Stop is issued before Set TR Dequeue
  and neither refusal nor controller reset occurs.
- Script a Context State Error at Set TR Dequeue with a Stopped read.
  Verify a bounded Stop and a successful retry. Exhaust the retry bound
  and separately give up the Stop. Verify one cycle of the presented
  device, including a repeated fault, and no controller reset. Verify
  the hub, Halted, and frozen cases retain their policy and an
  unpresented non-hub device fails alone.
- Exercise the doorbell writer and matched command completion for each
  bitmap transition, including unsuccessful commands, slot and endpoint
  reuse, a doorbell between submission and successful completion, and
  reset. Check the pure decision helper for every endpoint state, the
  short and clocked restop bounds, the frozen-clock cap and cancellation.
  Verify that a truly Stopped endpoint settles and forgets its evidence
  after a doorbell during a pending Stop. Re-run the existing stream cases.
- Verify one SP=1 Stop on selective suspend and check that rollback clears
  stale evidence while preserving the evidence of any new doorbell.
- Check the RESET_PORT drain after a Context State Error with an inactive
  endpoint, and retention when the endpoint can still run or the Stop is
  aborted or left. Verify that departure takes precedence over the
  dequeue mark's cycle latch for a presented device.
- In the strict checker suite, verify refusal and violation de-duplication
  within one lifetime and fresh notes after slot forget, without
  restarting the checker.
- Build the touched host suites with both host test compilers. Exercise
  the QEMU flavour's state override. Build altered
  copies that omit prevention, retry or fault containment and record
  which new checks fail. Record the observed host readings in
  `docs/testing/`.
