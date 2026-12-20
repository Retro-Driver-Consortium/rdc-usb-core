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
suspend fixture retained SP=1 and its event watch during retry, and
gave up at the bound if a refusal left the evidence outstanding.
The pure decision covered all eight endpoint state encodings. The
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
