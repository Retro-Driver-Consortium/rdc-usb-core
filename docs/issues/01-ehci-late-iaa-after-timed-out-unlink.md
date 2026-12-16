# EHCI late IAA after a timed-out unlink

Known issue, open. Source review of the EHCI core.

## What was observed

An asynchronous unlink A can time out with its Interrupt on Async
Advance doorbell still outstanding. The close retains A's queue head
(QH). A later unlink B clears USBSTS.IAA and the software latch and
rings the doorbell. A's reply can arrive after that clear, even before
B's command write. The wait can accept A's reply through USBSTS or
through the ISR latch when a partial mask leaves IAA enabled. The close
can then free B's QH and qTDs without proof that B's unlink completed.

## Evidence

In [hcehci.c](../../src/ehci/hcehci.c), `EhciPipeClose` keeps the QH
when `QhUnlink` returns false and frees it and its qTDs on success.
`QhUnlink` calls `AsyncWaitAdvance` for a running asynchronous schedule.
`AsyncWaitAdvance` clears the old status and latch before it writes
IAAD. The exclusion orders that clear against `EhciInterrupt`.
An earlier request can still be outstanding in hardware. This
ambiguity in the USBSTS path predates record 0109. The evidence is
from reading the source. No system or controller was observed.

## Why the first fix was withdrawn

Tracking the outstanding doorbell across unlinks could strand it.
Retained suspend could erase the reply before the worker saw it. A
transient all-ones read after the worker consumed the ISR latch
could also leave the obligation set after the only reply was lost.

## State

Open, for after Windows release 0.1.8.0. Track the outstanding
doorbell, retire it at every proven halt and on resume, and preserve
observed reply evidence separately from register accessibility reads.
