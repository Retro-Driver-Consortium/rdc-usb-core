# 0118 - Stale Stopped contexts and dequeue refusal host readings

The scripted isochronous endpoint kept its Output Endpoint Context at
Stopped when a cancel rang the survivor doorbell. The next cancel,
abort and SELECT_INTERFACE detach each issued Stop Endpoint before Set
TR Dequeue. The fixture would refuse a dequeue while the endpoint was
restarting. None was refused and no reset or device cycle was requested.

A Context State Error on a non-stream dequeue was retried after Stop
and succeeded. Persistent refusal and a Stop that kept reporting
Context State Error with an outstanding doorbell both reached their
bounds. Each marked failure queued one cycle of the affected device
even when the fault was reported again. Neither requested a controller
reset. The hub and missing PDO cases requested a controller reset.
Halted suppressed the retry. The frozen case kept its existing
settlement, and an aborted Stop requested a controller reset without
marking the dequeue.

The command and register fixtures checked Target selection, stream
doorbells sharing a bit, withholding, matched Stop and Reset Endpoint
success, slot enable, disable and device reset, and matched refusals
and unmatched successes. The initialization fixture cleared evidence
through HCRST and the state-preserving restore fixture kept it. The
pure decision covered all eight endpoint state encodings. The
fault-injection flavour checked that the overridden endpoint state is
used before the doorbell decision.

The dequeue suite reported 101 checks in the ordinary build and 104 in
the fault-injection build. The suspend fixture reported 7,006 checks.
All passed. The existing stream cases passed in both dequeue builds.

## Altered copies

Each copy was selected with `X98_CFGCTL_C_PATH` and built with the same
fixture and sources as the ordinary dequeue suite. Each built and
exited 1 when run.

| Alteration | Checks that failed |
|---|---|
| Read the context directly in `hcdCfgQuiesce` | The next cancel, abort and detach did not Stop before their first dequeue and the controller fixture refused it. |
| Limit the retry loop to nonzero stream IDs | The non-stream retry did not succeed and the refusal paths did not send the expected bounded command sequences. |
| Record a terminal refusal only for nonzero stream IDs | The non-stream device was unmarked and the failure did not settle through one device cycle without a controller reset. |

These are host fixture readings.


## Strict checker

The strict checker fixture reported 186 checks and no failures. It
logged both the first predicted violation and the first refusal again
after slot forget, without restarting the checker. In each lifetime
the repeated pair added no notes. The violation counter counted all
four occurrences through both lifetimes.

## Build coverage

The affected host suites were selected by their compiled sources and
included controller units. For the strict C89 host run, the isochronous
mapping fixture needed a scratch copy with its typed declarations
renamed away from the existing unprototyped counting stubs. The
fixture passed with that adjustment. The Windows host builds used the
tracked fixture.

An amd64 core build found no symbols outside the host contract. The
nine changed controller translation units compiled in both the DOS
and Windows x86 target modes.

All 44 selected host suites passed in the 32-bit C89 host build and
in both Windows host builds.

## Stop settlement and command ordering

RESET_PORT's quiet step drained the pipe when the last bounded Stop
answered Context State Error. An aborted or left Stop kept the transfer
queue for recovery and requested CMD_KEPT. A TRB error kept the queue
and requested CFG_FAULT. The missing PDO group case with a disappeared
hub path reached the location cycle service without requesting a
controller reset. That service does not queue a cycle for group zero.

The doorbell writer recorded a write to the command's slot between
submission and completion. The command fixture verified that a successful
Stop Endpoint or Reset Endpoint kept the affected DCI's evidence in that
case and that the next submission started with an empty witness.
Configure Endpoint kept all evidence on refusal and cleared just the
dropped DCI on successful replacement. Successful deconfigure cleared
the remaining endpoints' evidence and kept EP0's.

The pure policy spent 100 waits on a Stopped context with an outstanding
doorbell and repeated Context State Error, and three waits on a true
Running context even with a doorbell. The cancel fixture
modeled hardware restarting independently of the software doorbell
bitmap. Its ordinary and fault-injection builds passed 125 and 128 checks.
The suspend fixture passed 7,585 checks and the pure tolerance fixture
passed 4,274 checks.

All 44 selected suites passed under 32-bit C89 GCC in WSL, including the
isochronous mapping fixture with the scratch adjustment described above.
The three altered copies built and exited 1 again, each with eight
failed checks. Three further copies also built and exited 1. Rejecting a
Stop that ended in Context State Error failed the RESET_PORT drain
checks. Consulting the dequeue mark before departure failed the zero
PDO group case. Retaining evidence when Configure Endpoint dropped a
context failed the replacement and deconfigure checks.

The WDK 7.1 amd64 build found no symbols outside the host contract. Open Watcom compiled all nine affected controller units in
both the DOS and Windows x86 target modes.

All 44 selected suites passed with MSVC 6.0 and Open Watcom, with zero
build warnings. The final dequeue fixture passed again on both compilers.

## Active endpoints during reset and suspend

The isochronous replay began with an endpoint reporting Running. Its
first cancel stopped it, moved the dequeue and rang the survivor
doorbell. The next cancel, abort and SELECT_INTERFACE detach each
stopped it again while the context still read Stopped. Every path was
also run with persistent Context State Error on Set TR Dequeue after
the new Stop. Each queued one cycle for the audio device's location
and PDO group and recorded zero controller-reset requests.

RESET_PORT issued one Stop with no retry waits. A refusal followed by
Stopped without doorbell evidence allowed drain. Running and Stopped
with doorbell evidence both kept their queues for teardown. The
suspend fixture issued one SP=1 Stop with no retry waits and dropped
its watch on success and refusal. The fault-injection dequeue fixture
spent its read-back pass budget when the context changed between
samples without issuing any commands or waiting.

The ordinary dequeue fixture passed 165 checks and the fault-injection
fixture passed 169. The suspend fixture passed 6,979. All 44 selected
suites passed under 32-bit C89 GCC in WSL with the isochronous mapping
scratch adjustment described above.

Eight altered copies of the configuration unit built and exited 1.
Removing the Stop decision's doorbell evidence, limiting retry to
streams and limiting the refusal mark to streams each failed the
isochronous checks. The departure and Configure Endpoint alterations
still failed their targeted checks. Always draining or always keeping
the queue on RESET_PORT Context State Error each failed the drain
checks. Removing the read-back pass bound failed the oscillation check.

All 44 selected suites also passed with MSVC 6.0 and Open Watcom,
with zero build warnings on both.


## Selective suspend rollback

The suspend executor replay ran the full sequence from gate close through
rollback after one SP=1 Stop returned Context State Error while Stopped
still had doorbell evidence. It returned the link to Active with no device
cycle and released its Stop watch and pipe pause. With queued work and no
other pause it rang the endpoint once. With another pause already held it
kept that pause and issued no doorbell.

The 32-bit C89 GCC run in WSL passed 7,880 suspend fixture checks. A copy
with the restart step's gate reopen removed built and exited 1 with three
failures in the rollback checks.


## QEMU stream resync

The resync replay began with a held stream on an endpoint reporting
Stopped with doorbell evidence. Resync issued Stop before Set TR Dequeue
and placed stream 1 after success. With Context State Error on that Stop,
resync issued no retry waits or Set TR Dequeue and requested STREAMS
recovery. The ordinary and fault-injection dequeue fixtures passed 173
and 177 checks under 32-bit C89 GCC in WSL. An altered copy using the
raw state for the first resync decision built and exited 1 with four
failures in the resync checks.

The suspend and both dequeue fixtures also passed with MSVC 6.0 and Open
Watcom at the same check counts, with zero build warnings.


## Clocked Stop settlement and stale suspend evidence

The ordinary dequeue fixture passed 175 checks and the fault-injection
fixture passed 179. A Context State Error on a raw Stopped endpoint
with stale evidence settled at the frozen-clock cap. The next Set TR
Dequeue succeeded. A doorbell issued while a Stop was pending retained
its evidence through the successful completion. The next quiesce
settled at Stopped, cleared the evidence for that DCI and moved the
dequeue without cycling the device or resetting the controller.

A presented, marked device with a departed hub path requested a location
cycle even when the dequeue cycle latch was set. Persistent refusal for
an unpresented non-hub device called fail-alone once. A hub's refusal
still requested controller recovery.

The tolerance fixture passed 4,289 checks. A frozen clock spent all
100 waits. The clock advancing by 18 ms per wait spent six waits
at 1 ms resolution and seven waits at 16 ms resolution. A cancelled
wait returned GIVEUP with state Running, retained evidence and issued
no further Stop.

The suspend fixture passed 8,354 checks. A refusal on a raw Stopped
endpoint rolled back after one SP=1 Stop. A second Stopped read before
rollback could ring the endpoint cleared the evidence. A rollback
doorbell for queued work recorded fresh evidence. With no rollback
doorbell, the next Stop stage skipped the endpoint.

The nine configuration alterations and the suspend gate-open alteration
above built and failed their targeted checks. The departure alteration
failed the presented-device latch check. Six further altered copies built
and failed as follows.

| Alteration | Failed checks |
|---|---:|
| Ignore the clock window | 4 |
| Ignore the clock resolution allowance | 1 |
| Ignore wait cancellation | 6 |
| Keep the expired Stop evidence | 2 |
| Reset on an unpresented non-hub dequeue refusal | 1 |
| Keep stale evidence during suspend rollback | 4 |

All 44 selected suites passed with 32-bit C89 GCC in WSL, MSVC 6.0
and Open Watcom. Both Windows builds had zero build warnings and the
same check counts for the four changed fixtures. The GCC isochronous
mapping fixture used the same scratch adjustment described above.
The WDK 7.1 amd64 build found zero symbols outside the host contract.
Open Watcom compiled the ten affected controller units in both DOS
and Windows x86 target modes.

## Integration with the deep isochronous queue

The replay ran on the recovery branch rebased onto coreisoring
`214d673c`, with rebased head `68b6c168`. The deep fence fixture modeled
the DCI bit at the transfer doorbell and cleared it on successful Stop
Endpoint or Reset Endpoint. Disable Slot cleared the slot's bits. The
cancel and RESET_PORT cases held the Output Endpoint Context at Stopped
after a doorbell. Cancel, abort after a new publication, and RESET_PORT
each issued Stop before the fence and released their cancelled records.
The separate ERDP fixture shared this controller model.

The rebased RESET_PORT code used effective state for its first Stop
decision, its Context State Error check and its deep pre-fence guard.
Cancel, abort and deconfigure obtained effective state through
`hcdCfgQuiesce`. The fence itself waited on the next clean ERDP
publication. The old-slot close and re-add fence followed slot teardown.

All 44 selected suites passed with GCC in WSL using
`-m32 -std=c89 -pedantic`, MSVC 6.0 and Open Watcom. Both Windows
builds reported zero build warnings. The selection included
`test_iso` and the deep publication, event, mapping, budget, wrap, fence
and ERDP suites. The mapping fixture used the scratch adjustment
described above for GCC. The final fence and ERDP fixtures passed
2,487 and 140 checks respectively.

Sixteen earlier altered copies built and failed their targeted checks.
Two further copies used raw state at the deep cancel and abort decision
or the RESET_PORT Stop decision. They exited 1 with four and three
failures respectively.

The WDK 7.1 amd64 contract build reported zero symbols outside the
contract. All ten controller units compiled with Open Watcom under
both `-bt=dos` and `-bt=windows`. The list, rule, text, suite coverage and
arrival hash checks passed. The arrival check covered 288 rows in seven
manifests.

## Doorbell racing a successful Stop at the retry cap

The tolerance fixture held the raw context at Stopped and kept doorbell
evidence through each successful Stop. Before the correction GCC
reported two failures because the policy returned REST and Stopped.
With the correction the policy returned GIVEUP and Running, retained
the evidence and observed the ordinary retry cap. The 32-bit C89 GCC
fixture passed all 4,293 checks.
