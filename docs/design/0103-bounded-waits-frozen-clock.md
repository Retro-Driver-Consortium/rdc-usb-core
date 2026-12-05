# 0103. Bounded xHCI waits when the host clock stops

Windows 98 Second Edition guest diagnostics recorded a millisecond sample
that stopped advancing during a hang. A wait held by this mechanism has
yet to be observed in a guest. The Windows host work is in rdc-usb-windows
record 0235.
[Host test record](../testing/0103-bounded-waits-frozen-clock.md).

## Scope and behavior

Keep the elapsed deadlines, their wrap handling, completion and
cancellation precedence, and the command abort and reset handoffs.
A synchronous wait starts checking for a stopped clock after
four times the rounded-up nominal poll count plus 64 consecutive looks
at one sample. An event wait can wake early and some retries do no
waiting. Before reporting exhaustion, verify that the sample stays
fixed through 16 ms of short, guaranteed stalls, one 50 us stall per
look with the wait's ordinary completion and cancellation checks still
running. The trigger retains the original formula. Unqualified waits
can take up to 319 more looks on a fixed sample. Each stall fits the
controller lock's context rules. A changed sample restarts the count
and verification. Off-host diagnostic waits already charge guaranteed
time and use their direct poll budget.
Trace exhaustion once at the call site and take the existing timeout
path. A separately armed phase gets its own budget. Distinguish clocks
used to time a synchronous retry from clocks that schedule later work
and let the service entry return normally.

- First BusRelations settle uses the configured settle cap and
  XHCI_ENUM_SETTLE_STEP_MS. Exhaustion retires the generation and
  increments the existing timeout count. Late PDOs are reported through
  the usual invalidation. The existing elapsed-time diagnostic may
  read zero if the sample froze before the wait began.
- Command ring admission and completion use the command timeout and
  10 ms slices. The isolated command verdict and abort phases retain
  their respective deadlines and get independent caps. The ordinary
  command caps the wait for a moving rung at the command age and gives
  the abort ladder its own cap. The budgeted command uses its supplied
  limit and 5 ms slices. The last completion look and the reset claim
  stay in place.
- EP0 quiet uses a 1 ms basis. EP0 submit and completion share the
  transfer deadline and a cap with a 1 ms basis for stale cycle marks.
  Event waits also maintain a cap with a 100 ms nominal basis and use
  the stopped-clock verification even for short probes and early wakes.
- USB 2 hub debounce and hub resume use their existing poll intervals.
  Selective-suspend EP0 drain and root or hub status poll use their
  existing 1 ms and 10 ms intervals.
- The adapter transfer drain has no elapsed deadline. Its stopped-clock
  check uses a 5,000 ms nominal budget and a 10 ms slice. Before
  returning RDCU_E_TIMEOUT, issue a zero-time host event wait so a
  cancellation observable on that look takes precedence. A timeout
  leaves transfers owned by the core. Close and cycle-reset propagate it.
- Root-hub detach is a lifetime fence. HcdEnumAttach opens the fence
  under the controller lock. The worker also opens it before servicing
  a root hub that stayed attached across a restart. The end of the worker
  detach walk or HcdEnumDrop closes it, clears the request and signals
  the notification event in the same lock hold. A worker join can precede
  HcdEnumDrop and leaves the fence open. HcdEnumDetachBounded is the
  Windows-callable work entry for a caller that retains its PDOs on
  RDCU_E_TIMEOUT and retries before releasing them or attaching again.
  Its caller supplies the elapsed limit. Failed event slices and
  cancelled waits have independent stopped-clock checks, with nominal
  bases of 100 ms and 1 ms. Timeout leaves the request and leave mark
  in force. The waiter checks teardown acknowledgement after every
  wake, including cancellation, before testing its limit. The void
  entry waits for the same acknowledgement without a deadline.
  Pending forwarded START and dispatch power-gate waits belong to
  Windows record 0235.
- The off-host QEMU diagnostic waits charge the requested sleep or a
  50 us fallback stall. Delivery still requires the acknowledged word.
  These interfaces return void and retain their existing checks after
  a capped wait.

## Existing bounds

The core already ends these waits without reading an advancing clock.

| Path | Existing bound |
| --- | --- |
| Root debounce, reset recovery, Set Address settling | One sleep each of 100 ms, 10 ms and 2 ms respectively |
| Root reset and warm reset | 500 ms and 1,000 ms respectively, charged in 10 ms steps. The separate warm-reset continuation requests recovery by 600 service passes |
| Per-port enumeration and descriptors | At most 64 action turns. A root port has one additional attempt and a hub port has three attempts total. Serial descriptor reads and serial deferral each have three attempts |
| Hub reset and SuperSpeed reset | Charged delays, up to 500 ms for USB 2 and the selected reset or warm-reset limit for SuperSpeed |
| BOT transfer and readiness | Successful sleeps charge the budget. A cancelled sleep stops the wait |
| Configuration Stop Endpoint retry | XhciTolStopRest counts attempts. The underlying command wait uses the bounded command path |
| Controller init register and power polls | Existing pass and delay counters |

Timer delivery, interrupt polling and the connection-manager adapter's
scheduled work return to the host between passes. Poll close, timer
shutdown, staging drain, kept completion, pipe rundown and device
rundown wait for ownership to leave. Returning early from these fences
would require an explicit transfer of ownership to a surviving caller.

## Verification

Exercise each changed timeout path on a clock that stays fixed and
check the failure, the cap, and the ownership effects. Make test stubs
stop the test with a failure if a retry runs past the expected cap.
Build altered copies with a cap removed or enlarged and require the
affected cases to fail. Run the existing advancing-clock cases and
build with MSVC 6.0 and Open Watcom. Read host behavior separately from
guest behavior.
