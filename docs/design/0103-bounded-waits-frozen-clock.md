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

## Amendment: start waits

Windows record 0235 lets `RdcuSvcSleep` return `RDCU_WAIT_ELAPSED` on
a verified stopped clock after supplying the remaining minimum in stalls.
`RdcuSvcClockMs` can still return one fixed sample. With a deadline based
only on that sample, `HsPollRegOn` in `src/include/usbhsvc.h` can wait
forever for an unsettled register, and `xhciSettlePortPower` in
`src/xhci/xhci_init.c` can wait forever for an unsettled port.
`xhciFirmwareWait` in the same file makes its first register check after
the delay loop, so even settled registers leave it waiting indefinitely.
The Windows start holds the door and power gates during these waits.

### Bound and precedence

Give each sampled-time-only wait reachable before start returns or in
failed-start cleanup an independent count bound. Round the nominal count
of looks up from `limit_ms / step_ms`, then trigger verification after
four times that count plus 64 consecutive looks at one sample. Saturate
the count and its limit. Any changed sample restarts both the count and
verification. Use the ordinary poll interval as the nominal step, with
the 1 ms sleep as the basis for the shared register poll.

EHCI's stall-only cleanup wait keeps its elapsed deadline, and also
caps accumulated guaranteed stall time at the timeout plus the
declared clock resolution plus one 100 us stall, within the allowance
of records 0115 and 0116. A final halt read precedes either timeout.

At the trigger, verify the same sample through 16 ms of guaranteed
stalls. An unqualified start uses one 50 us stall per look. A
segment-bounded start uses two 50 us stalls per look, then parks
through its own 1 ms sleep. Only the stalls count toward the 16 ms
probe, which takes 160 looks on a fixed sample. If the park is
cancelled, preserve the host's cancel reason. Run the ordinary completion and
cancellation checks on every verification look and after the final
stall before committing exhaustion. Completion and cancellation on
that look win over the cap. Keep the wrap-safe unsigned elapsed
deadlines, the existing cancellation checks and the distinction
between `GONE` and `CANCELLED`. On exhaustion, trace once and take
the existing timeout exit with its existing status and ownership
rules. For firmware settling, the elapsed-limit exit leads to the
existing cancellation and final halted-register checks. Port power
returns the reached count as it does at the elapsed limit. The EHCI
handoff keeps its existing BIOS Owned timeout handling. An unproved
EHCI cleanup halt still keeps the DMA memory.

Put a small inline counter in `usbhsvc.h` for `HsPollRegOn` and the
other cores' sampled waits. Use `XHCI_DEADLINE` with `XhciWaitArm`
and `XhciWaitStartPollsSpent` for the xHCI-only start waits, following this
record's stopped-clock verification. The final verification stall
must leave a look for the caller's checks before reporting the cap.
The xHCI firmware settle and both port-power start passes run in work
context with no contract lock held. Keep the ordinary pacing and the
threadless host's opportunities to park.

### Other hosts

The contract in `rdcuhost.h` bounds the resolution of `RdcuSvcClockMs`
at 16 ms and requires the error in a sample difference to be strictly
less than one resolution step. The guaranteed stalls span at least
16 ms, beyond the time a conforming live clock can hold one sample.
Even a change once per 16 ms restarts the count. Long waits, including
the 220 ms firmware settle and waits of 500 ms or more, therefore keep
their nominal elapsed limits on a moving clock.
The frozen-clock exit applies to hosts whose `RdcuSvcSleep` returns on a
stopped clock (rdc-usb-windows record 0235), while DOS and the msbv VxD
rely on clocks that always advance by reading the TSC or PIT within their
own stall loops, so a frozen clock cannot occur there.

- DOS uses elapsed TSC counts with the rate calibrated against the
  PIT where a TSC is available. The PIT path reads the hardware
  counter with its measured divisor and accounts for IRQ0 edges. Both
  admitted clocks advance during busy waits with interrupts disabled.
  The 55 ms BIOS tick fallback is outside the admitted start paths
  (rdc-usb-dos roadmap task 1.2 and design record 0002, section 4.20).
- VxD keeps the selected VTD or system-time clock path advancing within
  the contract bound across the helper's stalls. The stalls are
  guaranteed busy waits. A clock step during them restarts the count.
- WDM keeps its real millisecond clock advancing during the guaranteed
  busy waits supplied by `RdcuSvcStall`. A clock step restarts the count
  even if the sleep repeatedly returns at the same coarse sample.

### Wait inventory

| Path | Scope and bound |
| --- | --- |
| `HsPollRegOn` | In the bound set. Covers xHCI init and legacy handoff through `xhciInitWait`, UHCI host reset in `hcuhci.c`, both OHCI firmware and SMM handoff polls in `hcohci.c`, and EHCI start halt, reset and run through `WaitOpSleep` and `ReadOpSleep`. |
| `xhciFirmwareWait`, `xhciSettlePortPower` | In the bound set for the sampled start paths, including the on and off port-power passes. The non-start port-power path already charges delay steps, including the path used to unpower ports during cleanup. |
| Other `xhciStartSleep` users | Already count-bounded. Common-buffer zeroing sleeps between chunks of a fixed byte count, reset has one floor sleep, and port power has one minimum sleep before its poll. The port-power poll itself is in the bound set above. The non-start register polls used for cleanup in `XhciWaitForBitsTimed` already count stalls and sleeps. |
| EHCI `WaitOp` | In the bound set. `EhciStopCore` calls `EhciHalt(e, FALSE)` for stop and failed-start cleanup, including after cancellation. `EhciResume` also calls it when the controller is found running. The failed-run resume path reaches this bounded halt only after the preceding `WaitOpGone` times out. On a fixed sample with no halt proof, the counted stalls end with `ehci.op.poll.cap` and `EhciHalt` returns `USB_ERR_IO`. The resume branches retain DMA and return `USB_ERR_DMAKEPT`, with the first branch checking for removal before retaining DMA. The failed-resume stop may also reach this bound through `EhciStopCore`. |
| EHCI `EhciHandoff` | In the bound set. `EhciStartUp` and `EhciResume` wait for BIOS Owned to clear for `EHCI_HANDOFF_MS` in `EHCI_HANDOFF_STEP_MS` slices. On a fixed sample with BIOS Owned still set, verification exhausts the count, emits `ehci.bios.poll.cap`, and takes the existing forced BIOS Owned clear and SMI masking path. Completion or either cancellation reason takes precedence. |
| EHCI `WaitAdvanceSleep` | Outside start. The async doorbell proves unlink for existing endpoint queue heads during pipe or transfer work. Failed start goes through `EhciStopCore` and proves the controller halt instead of ringing that doorbell. The initial 20 stalls only change the pacing. |
| EHCI `WaitOpGone`, `DrainUsers`, `WaitSuspendHalt` | Outside the start (resume) wait set. `WaitOpGone` checks schedule or controller state in suspend and resume. A clock frozen during the failed-run path's preceding `WaitOpGone` is outside this bound set. `DrainUsers` drains register users on those power transitions, including failed resume. `WaitSuspendHalt` is the unlink path when suspend owns the halt. Failed-start cleanup uses `EhciStopCore` without any of these waits. |
| EHCI suspend and resume port loops | Outside start. They check Suspend and Force Port Resume during retained-device power transitions. Start uses its single config settle and port-power sleeps. |
| OHCI port reset waits | Outside start. `OhciPortReset` waits out an earlier reset and waits for the requested reset in root-port enumeration or device reset after start. The controller reset at start has its own counted stalls. |
| OHCI `EdWaitBack` | Outside start. It waits for endpoint ownership on pipe cancel or reset. Failed-start `OhciStop` waits for controller reset with a fixed stall count. |
| OHCI `DoneWait` and done drain | Already count-bounded. The done walk limits links and unknown-address walks. The suspend drain in `OhciDrainWalk` charges up to 16 ms in 2 ms steps and retains its final check. |
| Shared hub reset and `UsbTtClearSend` | Outside start. `HubResetPort` runs in hub enumeration or a device reset. The sampled wait in `UsbTtClearSend` is for an in-flight sender on an existing pipe during transfer work. The work entry's call with a null pipe does not take that wait. |
| `UsbControl` busy retry in `usbxfer.c` | Outside start. The retry in `XferSync` needs an existing device and its default pipe for enumeration or runtime control. Start and its cleanup have no such control request. |
| `rdcuctl.c` halt-admission drain | Already count-bounded by `i < 100` in the power-stop path. |
| Existing xHCI enumeration and runtime waits | Covered above in this record. First BusRelations settle, command admission, completion and recovery, EP0 quiet, submit and completion, hub debounce and resume, suspend drain, status polls, bounded detach, adapter drain and the off-host diagnostics keep their bounds. The existing xHCI root and hub reset delay counts also stay in force. |

### Verification

Use host fixtures with a fixed sample, sleeps returning
`RDCU_WAIT_ELAPSED` and stalls proceeding. Require finite exits for a
shared poll that never matches and one that matches late, firmware
settle with already halted registers, and port power with a port that
never reaches the target state. Exercise every caller and phase in the
bound set, including EHCI handoff with BIOS Owned still set and a
failed-start cleanup halt that remains unproved. Check the existing
status, final register checks and cleanup effects. Put completion and
both cancellation reasons on verification looks, including the final
look. Require completion or the original `CANCELLED` or `GONE`
status to win and one trace only when the cap exhausts.

Run an advancing clock with 16 ms steps and many unchanged looks.
Require the full nominal elapsed wait without exhaustion, including for
the long waits. Step the clock during an active probe and require the
wait to resume until its nominal elapsed deadline. Check the stall
total between parks on a qualified start and the total stall time
for the stall-only EHCI halt. Exercise a wait started just before the
clock wraps and check its unsigned elapsed deadline across the wrap. Extend
`tests/test-start-wait-mutations.py` and
`tests/test-xhci-wait-mutations.py`. Require the affected fixtures to
reject altered copies with the cap removed, the cap enlarged past the
fixture maximum, the restart on a changed sample removed, verification
removed, or cancellation checked after the cap. Run the fixtures and
altered copies with both MSVC 6.0 and Open Watcom.
