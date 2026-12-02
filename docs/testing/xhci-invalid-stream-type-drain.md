# xHCI Invalid Stream Type endpoint drain

Design record [0098](../design/0098-xhci-invalid-stream-type-drain.md),
finding X24.1. Windows 11 Pro build-host readings with MSVC 6.0 and
Open Watcom 2. Ran
`powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test-usb.ps1`
with `RDCU_REBUILD=1` for both readings.

`test_xhci_devev` enables tolerance and places a TD on a fake stream
ring. It delivers a Transfer Event pointing to a different TRB on that
ring. It checks that the event is accepted and unattributed, the endpoint
queues its drain and wakes the worker, the stream TD stays queued, and
no device cycle is marked. The controls deliver code 34 with the same
ring pointer and code 10 with pointer zero. This suite observes drain
scheduling on the build host.

## Before the fix

Base `ed16e65f` with the new `test_xhci_devev` case and the original
`xhci_xfer.c`. Both compilers produced the same four diagnostics:

```text
FAIL streams: code 10 off TD: decoded as a nonfatal host controller error with byte residual (line 1732)
FAIL streams: code 10 off TD: no refusal and an unmatched event only for the ring pointer (line 1737)
FAIL streams: code 10 off TD: endpoint drain scheduled (line 1739)
FAIL streams: code 10 off TD: no device cycle (line 1742)
test_xhci_devev: 547 checks, 4 failures
msvc6 test_xhci_devev: exit 1, 0 build warnings
ow test_xhci_devev: exit 1, 0 build warnings
```

The two controls passed. The command exited 1 with those two failing
suite runs, 316 passing runs and zero build warnings.

A separate MSVC 6.0 run of the new `test_xfer` decoder assertion
against the original `xhci_xfer.c` also failed:

```text
FAIL test_xfer.c:373 "Invalid Stream Type is decoded for recovery (got 0, want 1)"
```

## After the fix

The implementation that carries this record passed all three stream
cases with both compilers:

```text
test_xhci_devev: 547 checks, 0 failures
msvc6 test_xhci_devev: exit 0, 0 build warnings
ow test_xhci_devev: exit 0, 0 build warnings
```

The shared decoder accepts code 10 for recovery and the endpoint ring
still rejects it for TD retirement. The comparison of all 256 codes
in `test_xfer` reported 4,919 checks and zero failures on each compiler.
The command exited 0 with 159 passing suites on each compiler and zero
build warnings.

## Live TD recovery before the follow-up

With the new live-TD case and the transfer code from `36fb0d0c`,
both compilers confirmed that code 10 completed the matched TD with
`INTERNAL_HC_ERROR`, requested recovery, and moved the dequeue to the
next TD. The code 34 control passed every check. Code 10 failed the
counter checks on both compilers:

```text
FAIL test_xfer.c:3458: code 10 leaves OrphanedGroups unchanged (got 1 / 0x1, want 0 / 0x0)
FAIL test_xfer.c:3459: stream halt recovery counted (got 0 / 0x0, want 1 / 0x1)
4947 checks, 2 failures
msvc6 test_xfer: exit 2, 0 build warnings
ow test_xfer: exit 2, 0 build warnings
```

## Live TD recovery after the follow-up

Both codes complete the matched TD with `INTERNAL_HC_ERROR`, set
`NeedsRecovery`, place the dequeue at the next queued TD, and count
one recovery while leaving `OrphanedGroups` unchanged.

```text
4947 checks, 0 failures
msvc6 test_xfer: exit 0, 0 build warnings
ow test_xfer: exit 0, 0 build warnings
```
