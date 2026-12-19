# Record 0103 host tests for bounded xHCI waits

The host suites held the millisecond sample fixed while fake event waits,
sleeps and controller accesses continued. They observed timeout paths
for first-answer settle, command admission and completion, isolated
command recovery, ordinary recovery with and without a matching rung,
BOT probe commands, EP0 quiet, repeated stale EP0 marks before submission
and during completion, EP0 event waits, hub debounce and resume, suspend
drain, root and hub status polls, bounded detach and adapter drain. The
direct budget suite checked a fixed sample, a sample that advances and
stops, a wrapping deadline and one trace on exhaustion. The off-host
diagnostic tests counted the delays charged on a frozen sample.

A short EP0 probe received 400 early wakes before completion. The sample
advanced once every 300 clock reads, and the transfer completed without
a timeout or reset. The detach fixture joined the worker during the
first wait and paused stop before its device drop. The first wait and a
retry timed out with the request and teardown ownership still pending.
The real HcdEnumDrop published the acknowledgement under the controller
lock, after which another retry succeeded. Other detach cases covered
a signal without acknowledgement and acknowledgement during cancellation.

Adapter drain kept transfer ownership on timeout and continued past
5,000 ms on a moving sample until the host cancelled it. Cancellation
on the last stopped-clock probe won over the cap on that same look.
The device adapter suite checked propagation to close and cycle-reset
with the pipes still open and no cycle or absence notice requested.

- The affected host suites were rebuilt with `scripts/test-usb.ps1
  -Rebuild -Suite`. MSVC 6.0 and Open Watcom each passed all 12 suites
  with zero build warnings.
- `tests/test-xhci-wait-mutations.py` exercised 21 individual cap call
  sites and six additional alterations covering the shared counter,
  stopped-clock verification, detach acknowledgement and drain policy.
  The normal suites passed and rejected all 54 altered builds across
  the two compilers.
- The core built with the Windows 2000 kit, the amd64 WDK 7.1 and Open
  Watcom. The image checks found zero unresolved names outside the
  contract. The NT 4.0 compile probe could not find its kit header.
- The roadmap lists and host suite coverage checks passed. The arrival
  script's atomic replacement self-test was denied by the filesystem
  environment. Its read-only verification body checked all 288 rows
  of the seven manifests after the destination hashes were refreshed.
- Windows host integration, guest and physical hardware readings are
  outside this host test run.

## Amendment: start waits

Plan fixed-sample fixtures with elapsed sleeps and stalls that proceed
for every wait in the amendment's bound set. Cover a poll that never
matches, a late match, firmware settle with halted registers, an
unsettled power state, EHCI BIOS handoff and the failed-start halt.
Check finite exits, existing statuses and cleanup effects, and one
trace on exhaustion. Put completion and both cancellation reasons on
verification looks, including the final look, and check their
precedence and the distinction between `CANCELLED` and `GONE`.
Use an advancing 16 ms clock with many unchanged looks to check the
full nominal wait without exhaustion. Start a wait just before clock
wrap to check its elapsed deadline across the wrap.

Extend `tests/test-start-wait-mutations.py` and
`tests/test-xhci-wait-mutations.py` with altered copies that remove
the cap, enlarge it past the fixture maximum, omit the restart on a
changed sample, omit verification, or check cancellation after the cap.
The list also includes dropping the qualified EHCI BIOS handoff park,
passing zero milliseconds to the qualified xHCI port-power park, and
moving the EHCI BIOS handoff cancellation check after the cap.
Require the affected fixtures to reject each copy with both MSVC 6.0
and Open Watcom.

The host fixtures held one clock sample while sleeps returned elapsed.
The shared poll timed out with one cap trace when the register stayed
unsettled, including when its ordinary stall budget was still available.
A match after the last verification stall returned success. Separate
cases at that same final look returned `RDCU_E_CANCELLED` and
`RDCU_E_GONE` for the corresponding host cancellation reasons. The
cap-first alteration failed all three final-look assertions.

The firmware settle reached the halted-register checks on a fixed sample.
Port power returned the count from its last readback on both the on and
off passes. The off pass preserved GONE in `InitStartCancel` when its
last verification park was cancelled. The firmware wait preserved
CANCELLED in the same field. The qualified firmware and port-off probes
each used 320 stalls of 50 us and 160 one-millisecond parks, with at
most 100 us of consecutive stall between parks.

EHCI start failed at the held halt, reset, and run register polls on
separate fixed-sample cases through its start entry. The cancelled
held-halt start passed a 16 ms clock resolution through `RdcuCtlStart`.
Its failed-start cleanup retained DMA on both clocks. On the fixed
sample it used exactly 661 stalls of 100 us and emitted one
`ehci.op.poll.cap` trace. On the advancing 16 ms clock it used 640
stalls to reach the 64 ms sample, the first past 50 ms, with no cap
trace. The BIOS Owned timeout still forced ownership clear.

The EHCI resume exits were checked by reading the call paths.
`EhciResume` calls `EhciHandoff` before opening operational registers.
A BIOS semaphore held at a fixed sample reaches `ehci.bios.poll.cap`
and takes the forced-clear and SMI-masking path unless completion or
cancellation intervenes. `EhciResume` calls the stall form of
`EhciHalt` when it finds the controller running. The failed-run resume
path reaches that bounded halt only after the preceding `WaitOpGone`
times out. A clock frozen during `WaitOpGone` is outside the start
(resume) wait set, as listed in the design amendment. A held halt at a
fixed sample reaches `ehci.op.poll.cap` and `EhciHalt` returns
`USB_ERR_IO`. Both resume branches retain DMA
and return `USB_ERR_DMAKEPT` for an unproved halt, with the first branch
checking for removal first. The failed-resume stop can also call the
stall form through `EhciStopCore`.

In the xHCI start fixture, the held BIOS semaphore and held HCHalted
transition each returned `RDCU_E_TIMEOUT` from the shared poll on a
fixed sample with elapsed sleeps. Each emitted one
`start.reg.poll.cap` trace. The BIOS timeout masked USB SMI and
continued to reset. The halt timeout returned `MP_STATUS_HW_ERROR`
with Run/Stop clear and no reset or DMA base publication. The fixture
checked that both halves of DCBAAP, CRCR, ERSTBA and ERDP remained clear.
OHCI continued after either ownership wait timed out. UHCI reported a
reset failure and released its start resources.

With an advancing 16 ms sample across wrap, the 220 ms firmware settle
reached 224 ms and the 500 ms shared poll reached 512 ms. Neither path
entered stopped-clock verification on those readings. A separate run
advanced the firmware clock by 16 ms on its tenth verification stall.
That probe ended without an exhaustion trace, and the wait continued
to the 224 ms sample of its 220 ms deadline.

MSVC 6.0 and Open Watcom each rebuilt and passed 24 affected host
suites with zero build warnings. The UHCI suite also passed on both
after adding the fixed-sample stall guard to its fixture.

The amended EHCI and xHCI start fixtures passed on MSVC 6.0 and Open
Watcom with zero build warnings. The start-wait mutation matrix
rejected 73 variants on each compiler, including the altered copy
that dropped the EHCI start's clock resolution assignment. The xHCI
wait mutation matrix rejected 35 variants on each compiler. Each
altered build failed at its expected assertion or guard.
