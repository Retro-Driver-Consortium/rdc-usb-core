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
