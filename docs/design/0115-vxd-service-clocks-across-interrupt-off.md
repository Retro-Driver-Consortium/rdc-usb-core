# 0115 - VxD service clocks across interrupt-off time
Agreed under the maintainers' standing decision after an independent design review, before its code was written. This amends [record 0035](0035-shared-vxd-helpers.md), section 13, for the Windows 3.x DOS host's service clocks and waits, and extends its section 3.3 interface. Release 2 tasks 8.5 and 8.4.

## 1. Scope and evidence

The DOS enhanced-mode host needs service clocks that account for elapsed
time while IRQ0 cannot run, and waits that meet their requested minimum.
The acceptance requirements are in rdc-usb-dos record 0010, sections
20.3 and 20.5. This record sets the clock portion of the DOS pin.
The pump's single ownership and the host's controller stop and fence
protocol still apply. Controller ownership, delivery policy, allocation
and release inventory are outside this record. Hosts that do not opt
into the qualified Windows 3.x path keep their existing helper entry
points and behavior.

The code references below are to rdc-usb-core 0.2.0.0 as checked out for
task 8.5 at 4e47f1d4.

- In `hostlib/vxd/rdcvclk.c`, `rdcv_ms`, `rdcv_fine` and
  `rdcv_clock_read` return raw `vmm_system_time()` on
  `RDCV_CLK_SYSTIME`. In [the Windows 3.0 emulator reading](../testing/vxd-waits.md#windows-30s-path-questions-1302-to-1304)
  the current images read 11 to 70 ms for a 120 ms hold, losing 50 to
  109 ms by the first read after it. `rdcv_clock_stands` is used for
  wait accounting in `rdcvexec.c`'s span path. It cannot repair the
  service clocks. `rdcv_fine_per_ms` describes the raw rate and the
  baseline helper exposes no corresponding ClockUnits reading.
- On VTD, `vtd_ms` filters backward steps and carries a remainder at
  1,193 counts/ms, while `rdcv_fine` returns the raw low word.
  [Record 0035, section 13](0035-shared-vxd-helpers.md#13-step-1-as-built)
  and the [Windows 3.1 readings](../testing/vxd-waits.md#the-start-on-windows-31-read-further-and-the-fix-questions-1258-to-1260)
  document a 20 ms sleep ending after 7.085 ms. A 61.05 ms VTD jump
  arrived over about 7.06 ms after IRQ0's request cleared. The readings
  support late catch-up beyond the first IRQ0 service. A clear request
  alone cannot establish that a count is current.
- `rdcvexec.c`'s `span_start`, `span_read` and `span_confirmed`
  use separate wait accounting and TSC confirmation. `sys_rate` and
  `rdcv_tsc_take` in `rdcvclk.c` take padded rates for minimum waits.
  The 3.0 windows subtract three timer counts and the VTD calibration
  uses a short interrupt-off stall. These rates are unsuitable as
  elapsed conversion factors. The comment above `rdcv_tsc_take`
  identifies the short-stall risk if the TSC speeds up below VMM 030Ah.
  A slowdown can undercount elapsed time. `rdcvcpu.h` provides the ID
  bit probe, CPUID feature read, TSC read and saved-flags exclusion.
  Availability of RDTSC establishes neither invariant rate nor sleep
  continuity.
- `src/include/rdcuhost.h`, `RdcuSvcClockMs` and
  `RdcuSvcClockUnits` (lines 1046-1063), requires interrupt-off
  progress and a wrapping monotonic millisecond reading whose pairwise
  elapsed error is strictly less than one advertised resolution step
  of at most 16 ms. ClockUnits is the low 32 bits of elapsed complete
  units of exactly 2^20 times 100 ns, with a lifetime-stable epoch and
  permissible corrections either way. `RdcuSvcClockFine` gives a
  two-word count at the rate stated in `RDCU_START.FineRate`.

## 2. Sources, epoch and publication

Use the platform timer base as the elapsed reference, with the PIT
counted at its nominal 1,193,182 Hz on Windows 3.x. Qualify the relation
of Get_System_Time and VTD real time to that base. The PIT crystal's
tolerance of about 100 ppm would consume 7 ms in about 70 s if
charged against an external standard. Here the phase proof uses
platform timer time. Include any rate conversion or timer-base
mismatch over the span it affects. An unbounded mismatch prevents
admission.

On Windows 3.0 use qualified TSC between phase anchors. At entry, after
each hold or other unverified gap, and periodically during clean service,
derive the cumulative serviced tick count from Get_System_Time using
its qualified per-tick increment and any VMM fractional carry. Qualify
the increment, carry and epoch state across wraps. Express both
serviced ticks and credited lost periods in the platform base. The
anchor phase relative to the original epoch is (serviced ticks +
credited periods) x exact P, where P is the qualified PIT reload divided
by 1,193,182 Hz. At reload 1193 each serviced tick contributes
about 0.9998475 ms even if Get_System_Time advances by exactly 1 ms.
Use endpoint phase to align the bridge observations to
the corresponding tick boundaries.

Bracket the last verified pre-gap and first verified post-service
samples and account for any pending tick that will still be delivered.
Use tick-synchronous sampling or a qualified PIT counter-0 latch at
both endpoints when P = 1 ms. For tick-synchronous sampling, bracket
the corresponding tick boundary and bound the differential service
latency. For the latch, establish the counter's phase and its association
with the serviced tick at each endpoint. A 1 ms-quantized raw
Get_System_Time difference cannot on its own prove skew below P/2
when P = 1 ms.

Reconstruct the new lost periods as round((dTSC_elapsed - dServiced) / P),
where dServiced is the serviced tick delta times exact P and dTSC_elapsed
is aligned to the same tick boundaries. Accept a nonnegative integer
only if the sum of the maximum bridge error, differential endpoint
skew and any serviced-delta uncertainty is strictly less than P/2 and
the residual fits that bound. A verified clean interval has zero lost
periods and can renew phase from the same credited timer. Accumulate
credits at exact P and apply only the signed phase difference to the
bridged position. Close if a unique anchor cannot be proved.

If the Get_System_Time increment and carry cannot be proved exact,
qualify a bound on the remaining conversion mismatch and carry it from
the epoch through every anchor. Admission still requires unique
lost-period reconstruction within the differential bound above. Publish
and enforce a finite lifetime when a nonzero rate mismatch accumulates,
with safe stop complete inside that limit. Keep the profile closed if
the mismatch or the reconstruction uncertainty cannot be bounded.

On Windows 3.1 (VMM 030Ah) and Windows for Workgroups 3.11 (030Bh),
qualified VTD real time is authoritative after validated catch-up.
Use qualified TSC during interrupt-off time, pending IRQ0, missed
service and late catch-up.

Start one elapsed epoch in preflight and keep it for the running
lifetime, including park, wait, sleep, source change and recalibration.
Keep extended counters and an elapsed estimate with fractional
conversion internally. Use bounded integer quotient and remainder
arithmetic, with wide intermediates made of words where needed. Carry
remainders between reads, including across rebasing to a common
fractional epoch, with any discarded fraction charged to the error
budget. Convert VTD using its qualified rational rate (nominally
1,193,182 counts/s in the platform base, with rounding accounted for)
and TSC using the qualified rate interval and its nominal conversion
rate. Keep the minimum-wait upper frequency bound separate.

On 3.1x, retain a paired VTD and elapsed anchor from the last validated
sample. Compare a recovered VTD position projected from that anchor
against the bridge's position at the same instant. Adopt it only after
verified IRQ0 service and a qualified convergence interval with the
expected progression, no pending catch-up and phase agreement within
the combined uncertainty. A clear IRQ0 request, a single plausible
increment or monotone raw counts alone cannot validate recovery. Bound
the endpoint read skew and the length of this interval in the profile.
Apply only the signed difference between the two elapsed positions,
then re-anchor both sources at that sample. Never add the full VTD
delta to the elapsed time already credited to the bridge. If VTD
cannot recover an unambiguous position, continue bridging only within
the existing allowance, then close and stop as in section 3. A fresh
raw VTD offset alone cannot establish absolute phase.

Extend known wraps with unsigned modular differences within a proved
sample gap (less than half the raw modulus of the counter used for
signed ordering). Treat a raw backstep or implausible jump as suspect.
Do not count a backstep as a wrap or count a return to the previous
position as new progress. Invalidate the affected timer window and
use the bridge while resolving ambiguity. Treat TSC reset, unexpected
backstep, stopped TSC or loss of its qualified configuration as loss
of that source. Test a real wrap alongside backsteps.

All outputs use one snapshot of the epoch on the one processor with
short saved-flags exclusion. Reads are bounded in any contract context,
including IF clear and a controller lock held. They never wait, acquire a
contract lock, run calibration or invoke a stop callback. The host VPICD handler increments an interrupt depth flag at entry
and decrements it on every exit. With nonzero depth or IF clear,
reads use the published anchor and qualified bridge and never call
VTD or VPICD. Get_System_Time is documented asynchronous.
VTD_Get_Real_Time has no such guarantee (see the wrappers in
`hostlib/vxd/rdcvlib.h`). A read under a contract lock also uses
the bridge.
Only control or pump work qualifies timer samples and publishes rate or
anchor changes, atomically with the applicable bounds.

- `ClockMs` floors a monotone presentation of the elapsed estimate to
  integer milliseconds and returns the low 32 bits. On a downward
  correction keep the last published extended value until the corrected
  estimate reaches it, or absorb the correction with a bounded
  nonnegative slew. Validate the resulting hold or slew against the
  error and progress budgets before accepting the correction. A forward
  correction is subject to the same error budget. Compare the extended
  presentation before truncation so ordinary wrap is preserved.
- `ClockFine` returns the extended elapsed estimate at a
  fixed 1,000 counts/ms (two words, CPU 0). Declare and test the rate
  and allowed reconciliation error. It shares the epoch before the
  ClockMs presentation hold and can step back or run fast during
  reconciliation. It serves statistics only, including xHCI stamps.
  USB4 under Windows 3.x enhanced mode is outside release 2. Set
  `RDCU_TBT_START.FineRate = 0` for this host and have preflight enforce
  it and refuse USB4 manager startup. The real-mode DOS publisher in
  `src/dos/rdcutb.c` has separate timing. The manager's fine-clock
  contract forbids a fast count (`rdcutbt.h`). Its elapsed calculation
  (`rdcutbt.c`) can interpret a backstep as nearly 2^32 counts and
  clamp the resulting wait credit to 4,000,000 ms.
- `ClockUnits` floors the corrected elapsed estimate in 100 ns units
  divided by 2^20, then returns its low 32 bits. It advances over
  interrupt-off time and sleep at its own resolution. A validated
  correction can decrease or increase it. Keep unsigned modular
  subtraction valid across wrap and either correction. Do not apply
  the ClockMs monotonic presentation to this output.

## 3. Qualification, bounds and failure

| State | Authoritative reading and check | Transition |
|---|---|---|
| Closed / calibrating | No live service. Collect paired, bracketed samples with interrupts enabled and verified timer service. | Publish the qualification and epoch only when source, rate, phase and admitted spans pass. Otherwise remain closed. |
| Live / timer current | On 3.0 use TSC. On 3.1x use validated VTD and maintain a paired TSC anchor. Check rate on clean windows. | Invalidate the window on an unserviced period, backstep, ambiguity or pending catch-up. On 3.1x start or continue the bounded bridge from the last good anchor. |
| Live / gap or catch-up | Use qualified elapsed TSC on both targets. The last proved bounds and expiry still apply. | On 3.0 reconstruct lost periods and renew the phase anchor after verified service. On 3.1x validate catch-up and replace the elapsed position as in section 2. Close before exhausting the bridge or phase budget. |
| Closing / draining | Latch clock fault and revoke live admission. Use the reserved qualified clock interval or a qualified continuity source for outstanding work. | Run DOS's stop and fence path at the first safe work boundary. Failed proof retains DMA and follows its containment path. |
| Closed / requalifying | Verify the source and reconstruct elapsed phase including the closed interval. | Reopen only after qualified recalibration or handover to a qualified continuity source proves the same epoch and pending deadlines. An unproved interval cannot be spliced into that lifetime. |

Each calibration and periodic rate check requires a contiguous window
of verified timer progress. Prove every expected timer service at the
measured period, with bounded latency and clean endpoints. Exclude
IF-off holds that interrupt service, missed periods, unresolved wraps,
catch-up and windows containing SMIs. Complete BIOS legacy USB
handoff before admission. Require a supported way to identify and
reject SMI-contaminated windows, or evidence that SMIs are absent
in the qualified configuration. If SMI exposure or its effect cannot be
bounded for live and stop spans, keep the profile closed. A smooth
trace or a clear PIC request alone cannot certify service.

Bracket TSC and timer endpoints and derive lower and upper TSC rates
from their tick and reference-duration intervals. For a per-endpoint
quantization bound q and relative limit L, use W >= 2q/L plus margin.
Budget endpoint skew, rate conversion and uncertainty in both the
calibration and live samples before accepting a deviation interval
wholly within +/-0.5% (or the profile's tighter limit). On 3.0,
q = 1 ms for Get_System_Time gives 2% at 100 ms and a 400 ms floor
at L = 0.005 for quantization alone. With half the limit allotted
to quantization in each rate sample, the floor for each window is
800 ms before other margins, and the profile must still leave room
for the deviation being checked. A qualified PIT counter 0 latch
under saved-flags exclusion can refine the endpoints if its wrap
and relation to the serviced timer are proved. For 3.1 and WfW 3.11
use q = one VTD count (about 0.838 us) in a verified current window.
The same floors are about 0.335 ms and 0.671 ms respectively.
Retain 100 ms as a starting minimum for those two profiles and
lengthen it if the full bracket and uncertainty require it.

Check rate repeatedly. Include dispatch, recovery and time to collect
a clean window in the maximum interval between checks. Rate checks
and phase anchors have separate deadlines. A window's average cannot
bound a transient. Require independent proof of transient rate,
sampling gaps and sleep continuity for the running configuration.

Classify a TSC as constant-rate only for the exact machine profile,
including CPU stepping, firmware, enabled power states, and operating
configuration. Use documented evidence covering that profile and its
permitted transitions, and section 5's qualification on physical
machines. Read CPUID leaf 80000007h for EDX bit 8 only after leaf
80000000h returns EAX >= 80000007h. Check continuity separately.
Account for legacy SpeedStep on Pentium III-M and AMD PowerNow! and
Cool'n'Quiet where present, including on machines without the Intel
enhanced SpeedStep feature bit.

In a later record, not in this pin: read MSRs only if CPUID.1 EDX bit 5 (MSR) is set. For the only
permitted MSRs, 1A0h (IA32_MISC_ENABLE), 198h (IA32_PERF_STATUS)
and 199h (IA32_PERF_CTL), also require the GenuineIntel vendor and
CPUID.1 ECX bit 7. Test those prerequisites before any MSR read
and require documented availability of each register on the processor.
Never probe any other MSR. When IA32_MISC_ENABLE bit 16 is set,
classify the profile as variable-rate unless the constant-TSC proof
covers its transitions. A missing or clear feature or enable bit
leaves constancy to be proved. Where supported, use IA32_PERF_STATUS
and IA32_PERF_CTL with documented platform limits to establish the
allowed ratios. A current or requested ratio alone cannot bound a
transition. If the TSC follows the core ratio, bound e by the larger
of 1 - r_min/r_ref and r_max/r_ref - 1, widened for calibration,
skew and any transition behavior outside those ratios. Use the fastest
proved rate for minimum waits and the slowest for maximum duration
and progress.

Physical-CPU profiles stay closed for this pin until the real-hardware
leg in section 5 passes for the exact profile. Refuse the Pentium M
D800 on Windows 3.0. On 3.1x admit it only after that leg proves its
transient bounds fit all budgets. For example, a verified 6x to 16x
range with 11x elapsed conversion gives e >= 5/11, about 45.5%, even
before other errors. With 1 ms charged to anchor and presentation,
the +/-7 ms budget then allows at most 6 / (5/11) = 13.2 ms of
bridge time including recovery and stop. A 20 ms bridge would cost
about 9.1 ms by itself and fails. Qualify the actual ratios and
transition times. A constant emulator TSC qualifies only its own
configuration.

For ClockMs, prove a common pre-floor presentation error interval
of width D ms across all live sources and corrections. Integer
publication adds strictly less than 1 ms to pairwise error. Set
ClockResolutionMs to the smallest whole millisecond strictly above
D + 1 ms, with 16 ms as the ceiling. Refuse a profile whose proof
requires more than 16 ms. A symmetric +/-7 ms envelope gives
D = 14 ms and a 16 ms resolution. A proved +/-1 ms envelope gives
D = 2 ms and a 4 ms resolution.

Account for anchor uncertainty B, presentation and arithmetic error
C (including holds or slew), and e times U for the longest bridged
or otherwise unverified span U, including safe-stop reserve. On 3.0
include in U the maximum periodic anchor renewal interval plus the
longest hold and the stop reserve. Include recovery and time to
verify the new anchor in the hold allowance. Publish the maximum
periodic anchor renewal interval for each profile using periodic
anchors. The symmetric ceiling requires B + C + e times U plus
any cumulative mismatch to be at most 7 ms. A validated phase anchor
renews the local bound against the platform timer base. Carry forward
any uncertainty the anchor does not remove. Rate recalibration alone
cannot renew phase. Publish the bridge expiry from the remaining
budget and renew it only with a proved anchor.

With bounded anchors and no accumulating mismatch, the clock supports
the running lifetime while continuity and rate checks pass. For a
nonzero bounded relative mismatch m, use the minimum remaining phase
headroom H within the advertised phase envelope over the admitted
bounds, including safe stop, to limit
time from the epoch to H / m. For example, at reload 1193, exact P
is about 0.9998475 ms. Treating a 1 ms Get_System_Time increment as
elapsed time for every serviced tick gives m = (1 ms / P) - 1,
about 153 ppm. That spends 7 ms in about 46 s. In the +/-7 ms
envelope with 1.25 ms reserved for local phase error, 5.75 ms
remains and expiry is about
37.7 s from the epoch. Base the published limit on the qualified
worst case and round it down. Use exact tick conversion where proved
to avoid this mismatch. The following figures are illustrative
qualification budgets.

- Windows 3.0: with P = 1 ms, differential endpoint skew <= 0.15 ms
  and e = 0.005, a 50 ms reconstruction span costs
  0.15 + 0.005 x 50 = 0.40 ms, below P/2 = 0.50 ms, assuming
  exact serviced-tick conversion. The reconstruction limit is
  strictly below 70 ms at those bounds. For example, a 10 ms maximum
  periodic anchor renewal interval, a 35 ms maximum hold including
  recovery, and the stop reserve give U. Section 7.6 requires the
  reserve to be at least DetectUs + HandoffUs + DosStopCapUs, and
  DetectUs alone is at least the 10 ms heartbeat, so U is at least
  55 ms plus HandoffUs and DosStopCapUs. Any DOS stop cap above
  15 ms less HandoffUs takes U past the 70 ms reconstruction limit,
  one reason the profile is closed in this pin (section 7.2). For the
  arithmetic alone, at U = 50 ms with B + C <= 1 ms and no cumulative
  mismatch the cost is at most 1.25 ms in the phase budget, which
  would support a 4 ms ClockResolutionMs (D + 1 <= 3.5 ms). If the clean-service anchor or post-hold
  reconstruction cannot be renewed, close within the admitted
  allowance. The long diagnostic hold needs tighter bounds.

- Windows 3.1: with B + C <= 1 ms and e = 0.005, each 1,000 ms
  bridge including reserve costs 1 + 5 = 6 ms. The phase budget
  alone expires at (7 - 1) / 0.005 = 1,200 ms from the last anchor.
  Validated VTD returns renew it without cumulative crystal drift.
- WfW 3.11: the same illustrative bounds give 6 ms at 1,000 ms and
  1,200 ms to phase expiry. Establish the VTD and recovery bounds
  independently on 030Bh. Each 3.1x profile may impose a shorter
  expiry for service, rate checks or span enforcement.

Set the close threshold early enough to finish the admitted in-flight
span and safe stop under the qualified envelope. Check the remaining
allowance before entering controller work, stall and lock/IRQ-off
spans, and service it at bounded pump boundaries. Use an independently
enforced bound or conservative enforcement from a proved minimum rate
and bounded scheduling. A stalled or unqualified source cannot enforce
its own expiry. On rate failure, an expired check, or inability to
prove the next span, atomically close admission and disallow elapsed
success without proof. Abort/cancel and drain through the existing DOS
stop path (record 0010, sections 4.5 and 20.3). The stop's clock reserve
or alternate qualified source must itself be demonstrated before
admission. An arbitrary unseen TSC step outside the qualified envelope
can violate the clock bound before software observes it. A timer check
after the hold cannot retroactively fix a reading or a short stall.
Configurations with that exposure need a lossless independent source
or must be refused at preflight.

Preserve absolute due values and elapsed proofs for outstanding waits
and deadlines across anchor changes and resume. Leave a deadline
pending until its required minimum is proved, or resolve it via the
existing cancellation/stop path. Dormant or sleep intervals must be
covered by a continuity proof, including where TSC stops. A lifetime
with unknown elapsed time can end fenced and start a distinct new
lifetime, with no old deadlines carried over.

## 4. Helper interface and DOS pin

Add opt-in qualification and status entries in `hostlib/vxd/rdcvlib.h`
(names as built), with no change to `src/include/rdcuhost.h`.
`rdcv_clock_qualify` takes a versioned profile for the exact VMM,
CPU/timekeeping configuration and controller inventory/delivery mode
and runs in interrupt-enabled control context. The periodic
`rdcv_clock_check_live` runs in pump/control context with interrupts
enabled and no contract lock held. `rdcv_clock_get_limits` copies
versioned qualification and fault status under saved-flags exclusion.
A bounded `rdcv_elapsed_read` snapshot supplies the three service values
in the contract's formats and context. DOS maps it to the three
`RdcuSvcClock*` entries and supplies ClockResolutionMs, TickMs and
FineRate from the profile. Set TickMs to the admitted deadline scheduling
resolution of RdcuSvcDeferAt and publish the effective timer period P
separately. Apply record 0010 section 20.3's 10 ms + 2P heartbeat
gap and 2 ms cooperative slice checks to the internal fractional
elapsed estimate. Prove the short-interval error of differences for
both checks, including any crossed anchor or correction. Use the
upper elapsed bound to enforce the limits and reserve time for
dispatch or the next indivisible step. Close admission if that
proof cannot support the limits. For waits and timeouts use the
internal lower elapsed bound, including endpoint uncertainty.

Publish the admitted source and configuration identity, status and
refusal reason, rational calibrated rate and fast/slow bounds,
calibration/measurement uncertainty, deviation limit (at most 5,000
ppm), profile minimum clean window, maximum unchecked time, maximum
catch-up and sampling gaps, maximum periodic anchor renewal interval
where used, lifetime phase bound or expiry, and stop reserve. Publish
integer microsecond limits for each controller's longest contract-lock
hold and longest contiguous IF-off span, and
the corresponding maxima for the entire admitted set. Include nested
locks, helper overhead, IRQ/synchronization paths and back-to-back
work that prevents timer service. Per-controller and set limits can
differ. Profile entries bind the actual inventory and modes, including
shared IRQ dispatch or polling as applicable. Reject unlisted sets,
modes, or missing bounds before controller access.

Set profile ceilings from TSC-bracketed maxima in instrumented
guest workloads and a static worst-path bound for the pinned code
and delivery mode. Cover controller, shared dispatch, nested locks,
stall and fault paths, including restore and service latency.
Convert ticks conservatively through the admitted TSC envelope.
Take the greater of the measurement with the qualification margin
in section 5 and the static worst-path bound. Round up to whole
microseconds. Prove the resulting ceiling fits the clock,
pump and stop budgets. On profiles using clean windows, require
the contiguous effective IF-off ceiling to be strictly below
P minus the worst timer-service latency. At DOS's requested
P = 1 ms and a proved 100 us latency, the ceiling must be below
900 us. Merge back-to-back intervals for this purpose when there
is no proved opportunity for IRQ0 service between them. Also
prove the schedule yields the required contiguous clean windows
before their rate-check expiry.

Bracket each outermost lock hold and effective IF-off span,
including nested work, and check the elapsed upper bound at span
exit. An overrun increments a counter and latches a clock fault
before further admission, then the safe boundary runs stop and
fence. The static bound and pre-entry allowance protect the
current span. The exit check detects violations for subsequent
work. A diagnostic hold uses its own qualified allowance.

Inside the qualified path, drive pump time, budget accounting and
deadlines from the shared elapsed epoch. Park on the same work stack
and keep the existing single pump guard. Round scheduling hints up
and recheck elapsed proof at wake. Keep cancellation before signal
before timeout, consume only synchronization signals, and preserve
wrap-safe deadline comparisons and long-span accumulation.
`rdcv_wait` times out only when the lower bound on real time since
entry reaches the requested minimum. `rdcv_sleep` has the same
ordinary-path minimum. The DOS adapter uses the qualified wait and
pump outcome for the contract's elapsed or cancelled result, including
on clock fault. For `rdcv_udelay` on the qualified path, use the
profile's one stall source (section 7.1) at its fastest qualified rate
for the minimum and its slowest for the maximum, with endpoint and
partial-tick allowance: the TSC on the 3.1x profiles, while the 3.0
profile is closed (section 7.2). The legacy path keeps the short
VTD-count pieces. Prove both minimum duration and maximum piece time. A void
stall cannot report loss of timing proof, so entering or continuing
live work requires a source that remains qualified for that call.
The stall runs on the profile's one stall source (section 7.1); no
other source replaces it during a call. Future implementation must
raise a numbered contract question if existing lifetime gating and stop/fence cannot make the infallible
service calls safe. Neither an early return from a void stall nor a
false elapsed result is an acceptable failure path, except the refusal
at entry of section 7.1, which happens only on a host defect, after
the containment fence and with admission closed.

Under DOS question 1182(a), keep 386/486 and other no-TSC targets
closed for live admission. Diagnostic Prepared is allowed without
controller access. A later profile would need a qualified lossless
elapsed source through holds and sleep and a bounded minimum-wait and
stall proof, including stale entry and late catch-up. The old port 80h
calibration and timer alone do not supply those proofs.

Deliver to DOS the eventual accepted core commit, profile table and
units, initialization and refusal rules, service mappings and the
clock/wait evidence in section 5. The DOS preflight checks those
limits before controller access and takes its existing unwind on
failure. Allocation and the other task 8.4 evidence remain separate
requirements of the same pin.

## 5. Tests and readings

Host tests use independent fake elapsed time, modeled VMM/VTD and a
piecewise TSC whose value stays continuous when its rate changes.
They prove the behavior of the clock, wait and failure logic for the
modeled inputs and bounds.

- `test_vxd_clock` checks both VMM profiles, fraction carry over
  many short reads, timer and output wraps, backsteps, missed IRQ0
  periods and time covered once through late catch-up. On 3.0 check
  reload 1193 with a 1 ms system-time increment, modeled VMM fractional
  carry, and closure before the expiry for a bounded residual mismatch.
  Check all three
  outputs against the reference epoch, including ClockUnits corrections
  of both signs, and pairwise ClockMs error and monotonicity across
  downward reconciliation and rollover. Check progress inside holds
  longer than a timer period and across sleep, including refusal where
  continuity is unavailable.
- Change TSC rate in both directions after calibration with IF on and
  again inside a hold, including a transient step that a later average
  could hide. Test accepted deviations, just-over-limit deviations
  including uncertainty, verified and rejected windows, check expiry
  and phase-budget exhaustion despite passing rate checks. Exercise
  refusal of an unbounded profile and bounded closing or recovery
  within the clock and minimum-wait budgets when the fake supplies the
  required envelope or independent source. Check that recovery
  preserves epoch, fractions and due values and never admits an
  unproved gap.
- `test_vxd_exec` checks inline and real-stack parked sleep/wait,
  sub-tick starts including 1 ms, stale entry and a late catch-up with
  IRQ0 clear, and signal/cancellation precedence. `test_vxd_defer`
  checks an expiring one-shot across a hold, wrap and reconciliation.
  `test_vxd_pump` checks deadline/cancellation during inline pumping,
  no premature timeout and closure/drain before the reserve expires.
  `test_vxd_vmm` checks qualification, preflight refusal and unwind,
  including no TSC, unavailable timer proof, and an unqualified
  controller set. Exercise the upper and lower stall bounds with
  `test_vxd_clock`, including rate changes and IF-off timer wraps.
- Run altered copies that stall an elapsed output past one timer
  period, add the VTD catch-up delta twice, report a wait or deadline
  early, or ignore the live rate result and continue at the old TSC
  rate. Also validate VTD recovery on IRQ0-clear alone (reproduce
  the late catch-up in the Windows 3.1 reading in
  `docs/testing/vxd-waits.md`), drop the ClockMs hold so a downward
  correction steps back, count a VTD backstep as a wrap, and use
  the padded minimum-wait rate (`sys_rate` or `tsc_pm`) for elapsed
  conversion. Require a targeted failure for each alteration. Include the
  corresponding passing outcome with the ordinary implementation.

- Section 7 is tested on the host against fakes of VMM, VPICD, the PIC, PCI configuration
  mechanism #1, CPUID and the TSC. Reservations: a refused begin pushes nothing and the fake core
  is not entered; nested IRQ reservations push and pop in order; parking ends a reservation and
  resuming pushes a new one; an overrun at end counts SpanOverruns and latches a fault; a ninth
  reservation is refused; a due scan and its callback at every IRQ0 phase run within the stated lateness; two locks of one long segment separated by a gap whose L less EdgeUs reaches IrqLatencyUs + ForeignRateUs, with U within 1,000 and no IRQ0 advance, form two spans; the same gap without its EdgeUs keeps one span; two locks separated by a shorter gap with no advance form one span, charged their sum and the gap; an exclusion past SetIfOffUs inside an admitted entry latches at its exit; a gap whose foreign IF-off reaches its whole length keeps the span open. With Irq0Serviced supplied: an advance of one with Irq0Advance 2 does not end a span by rule (a); a word that wraps between the two reads is read correctly; an Evidence sample whose ServicedTicks[0] differs from the word, after one retry, latches RDCV_CLOCK_NO_TIMER_PROOF.
- Stalls and locks: a stall with no reservation, and one whose maximum exceeds the remainder,
  runs no piece, latches RDCV_CLOCK_UNRESERVED, fences once and returns; a stall inside a
  reservation counts only stall-source ticks, so a reference that steps forward or stops neither
  ends nor extends a piece, and a disagreement outside both envelopes latches
  RDCV_CLOCK_STALL_SOURCE while the stall still meets its minimum and maximum on its source; a
  reserved lock is never refused; a lock with no reservation takes the exclusion, latches and
  fences.
- Witness: a 3.1 fake asserts that ContinuityRead is never called with IF clear, a nonzero
  InterruptDepth or a helper lock held; a pair wider than AnchorErrorUs is retaken at most three
  times; after primary loss the position is the pair plus the witness advance, the lower bound is
  zero inside the endpoint uncertainty, and the stop window ends at the earliest original hard
  expiry however old the last endpoint is; RecoveryProof receives the pair's endpoint; a profile
  with no witness, the 3.0 profile among them, is refused with RDCV_CLOCK_NO_WITNESS. The witness
  advance converted at FastRateNum is the lower bound and at SlowRateNum the upper bound; an
  altered copy that swaps them fails. A profile with StallSource or WitnessSource TSC that also
  supplies StopRead or StallPiece is refused.
- Containment: on a modeled configuration space every inventory controller's Command register
  has bit 2 cleared by a 16-bit write that leaves Status alone; a stuck bit gives RDCV_ERR_FENCE
  with its mask and FFFFh gives GONE; a second call of the same generation writes only the
  UNVERIFIED controllers; another generation touches no port; CF8h is restored; logf, VMM and
  VPICD fakes are never called; a call made by a fake interrupt between two controllers leaves
  each controller written once.
- Deadlines: `rdcv_defer_record` with IF clear and a lock held calls no VMM fake; an earlier request
  replaces and a later one is ignored; a request while closing is kept and arms nothing; arming
  happens at the pump end and at the heartbeat callback; due is tested on the bound since the
  request's stamp, so a 10 ms request made late in a lifetime at ReferencePpm 100, with its due test on the request's own interval, runs within the stated lateness; and on an exact-reference profile (ReferencePpm 0, no lifetime expiry), after an hour of verified renewals, a 10 ms request runs within the same lateness, its margin not grown with the lifetime; a request with no proved due point is never run and is discarded at close;
  `rdcv_defer_service` runs only due slots within its budget; `rdcv_defer_close` never waits and a
  later request for that slot is counted and dropped. A request stamped with IF clear from a bridge
  whose TSC runs at the slow edge of its envelope, tested later with IF enabled, never runs before
  ms x 1000 of reference time; an altered copy that bounds it with ReferenceErrorUs alone runs
  early and fails. A TSC at the slow edge of its envelope runs the request within the stated
  lateness.
- Binding: a clear hypervisor bit is physical and refused with the empty table; a matching
  emulated entry with the calibration inside its range is admitted; the same CPUID values with
  the TSC rate outside the range, or a different period, close with RDCV_CLOCK_BAD_CONFIGURATION;
  two matching entries close; CpuLeg, CpuModel, CpuProof and Configuration change nothing; the
  D800 on 3.0 is refused; the helper objects contain no RDMSR (0Fh 32h).
- Handoff: a host_size other than sizeof(RDCV_HOST), or a NULL stop_request, refuses qualification
  before the opt-in and leaves the legacy path unchanged; a max_us above CallbackUs is refused; a fault latched
  inside nested helper entries calls stop_request once, at the outermost exit, with the current generation, and a second fault in that generation does not
  call it again; the heartbeat callback detects an expiry crossing within one period; a zero
  handle is latched; qualification refuses StopReserveUs below DetectUs + HandoffUs + DosStopCapUs,
  and a phase envelope that cannot hold e x (MaxSampleGapUs + StopReserveUs); a fault found after
  the earliest hard expiry fences before the handoff.
- Stop entries: a fault in the heartbeat callback with the worker parked is unwound by
  `rdcv_stop_unwind`, whose wait completes on the stop witness; `rdcv_close_admission` on a healthy clock
  reaches closing, calls no stop_request and admits STOP reservations; `rdcv_stop_pump` runs only
  while closing and never nests or parks; `rdcv_pump_until` is refused once closing. A wait resumed
  by `rdcv_stop_unwind` ends on the witness's lower bound and returns RDCV_WAIT_FAULT only when the
  stop window cannot prove it; a normal exit proves an xHCI halt whose wait outlasts CallbackUs; an
  altered copy that returns RDCV_WAIT_FAULT from every resumed wait leaves the halt unproven and
  fails; a wait off the work stack latches RDCV_CLOCK_UNRESERVED, contains and returns
  RDCV_WAIT_FAULT; with the worker idle at a normal exit, rdcv_wake then `rdcv_stop_unwind` runs
  RdcuCtlStop on the work stack to a proved halt. An event scheduled before `rdcv_close_admission`
  runs no pump pass afterwards; a kick while closing schedules nothing; a stop entry called with
  the guard held returns RDCV_ERR_BUSY; a fault boundary leaves a parked worker parked for
  `rdcv_stop_unwind`; after rdcv_work_end, `rdcv_stop_unwind` returns RDCV_OK and a later rdcv_wake
  does not restart the worker.
  rdcv_pump_until once closing runs no pass and no expire, returns RDCV_ERR_STATE and leaves the
  guard free; rdcv_sync_end after a refused SYNC reservation leaves the guard free with no pass
  run; a synchronous entry that returns while holding the guard fails the test.
  a STOP reservation up to StopSegmentUs is admitted and one above it is refused; a normal exit
  runs a modeled UHCI halt loop of 500 stalls of 100 us under rdcv_stop_unwind to a proved halt. An xHCI controller that never halts runs the whole rounded path under the cancel word and is retained; one that halts at 12 ms is proved halted.
- Edges and retries: the fakes model time from the end sample through the restore and from the CLI to the origin. An
  exclusion whose sampled length plus EdgeUs is within its maximum passes, and one past it latches; a modeled suffix within
  EdgeUs is covered, and an altered copy that drops the EdgeUs charge misses an overrun made by the suffix alone. A merged
  span is charged EdgeUs once however many exclusions it joins. A gap that meets rule (b) only before EdgeUs is taken off
  keeps the span open. A scan and a callback at BoundaryUs and IfOffUs exactly, on a profile with BoundaryUs + IfOffUs equal
  to SetIfOffUs, run with no fault, the slice check and slot bookkeeping inside the scan. A profile with EdgeUs zero or
  below 2 x TscReadUs is refused. Qualification computes RetryUs for Irq0Advance 0, 1 and 2 alike, and refuses a profile with
  no k up to 2, among them the near-1,000 us latency-plus-foreign case with the word supplied. A poll whose rule (b) test
  fails at the PIC goes on and ends on a later rule (a) advance; with ForeignRateUs of foreign service placed at the worst
  point of the window, a poll still proves within RetryUs; an admitted IRQ span that proves at its begin ends the poll, and
  one that joins restarts the window, with no fault; a window with no exclusion and no proof latches a span fault in the
  synchronous pump and refuses any other entry. A primary read in a longer in-budget bracket after a short one, on a steady
  primary and TSC, is accepted for the scalar, stamp and periodic samples. A TSC-source stall piece interrupted at its
  restore by admitted IRQ service, with agreeing clocks, latches no RDCV_CLOCK_STALL_SOURCE. A deadline recorded on the
  live-to-closing threshold, into an empty slot and as an earlier replacement, is stamped on the witness and runs in the
  stop's drain. A closing latched before a scan's dispatch section leaves the request in its slot for rdcv_defer_service,
  and one latched after it lets the reserved callback run, never neither. On xHCI, a reset settle and a port delay under the
  cancel word return at once and stall nothing, while the halt wait under the cancel word runs whole.
- Fence identity: a PciAddress whose vendor, device or class differs from the hand-over identity,
  a duplicate address or a header type other than 0 refuses qualification.
- Altered copies, each needing a targeted failure: a stall that ends on the reference, a fence
  without the generation check, a deadline request that calls VMM, a ContinuityRead with IF clear,
  a handoff made twice, and a due test on the epoch bound.

Each guest leg also measures TimeoutLateUs, DispatchUs, ContainUs, MapUs, ArmSetupUs and EdgeUs (7.1), EdgeUs from both the edge code and one retry poll iteration for its
VMM version, verifies the time-out, event and VPICD callback contexts the helper relies on, including
Cancel_Time_Out and Cancel_Global_Event called from the closing latch at interrupt time, with IF
clear and under a contract lock, on Windows 3.1 and Windows for Workgroups 3.11, and
records the CPUID values, period and TSC rate range of section 7.5 with the hypervisor bit
exposed. Each lab host that runs a leg is recorded as its own entry, or the TSC rate is confirmed
the same across those hosts, since under TCG the guest TSC follows the host's. The Windows 3.1
and Windows for Workgroups 3.11 legs also qualify the TSC as the stop
witness and stall source, including its advance through the guest's idle intervals. The Windows
3.0 leg is diagnostic only while that profile has no witness.

The Windows 3.1 and Windows for Workgroups 3.11 legs record, for the pinned helper: startup through publication (7.7);
a stop window after a primary loss and after rdcv_close_admission, ending at the earliest original hard expiry; a stop
entry refused with RDCV_ERR_BUSY while the pump's guard is held; and a halt wait that parks on the work stack under
rdcv_stop_unwind and ends on the witness's lower bound. The Windows 3.0 leg records the refusal with
RDCV_CLOCK_NO_WITNESS before any controller access. The 3.1 and WfW 3.11 legs check Irq0Serviced against the debugcon reference, through ServicedTicks, and record which Irq0Advance DOS's mechanism proves.

The emulator qualification consists of three no-hardware diagnostic
guest legs in the existing `tests/vxdwait` scope. Windows 3.0 must
demonstrate the lossy system timer, lost-period reconstruction and
TSC path. Windows 3.1 and Windows for Workgroups 3.11 (030Bh, using
the existing base) must each demonstrate the VTD bridge and validated
return to VTD, including late catch-up after IRQ0 clears. Qualify
each exact configuration separately. The existing Windows 95 and
98 SE wait readings owed by 8.5 remain due for that task.

In each leg use debugcon markers timestamped at the port writes
in QEMU's virtual clock, independently of guest TSC and VMM/VTD.
Bracket each guest sample with markers. Bound each reference
endpoint by its measured bracket expanded at both ends by the
timestamp quantization and any proved timestamping offset.
Use both endpoint intervals to bound each difference and report
the largest bracket and resulting uncertainty. Reject readings
whose reference uncertainty consumes the margin being tested. Establish effective period P,
reference accuracy and verified timer service. Under the no-hardware
diagnostic hold IF clear for at least max(120 ms, 3P, the admitted
set's maximum lock or IRQ-off span plus P), with a qualified diagnostic
allowance including recovery. Sample entry, during the hold, at
release and through timer service and late catch-up. Check all
three clocks at their declared resolution/rate, complete units from
the reference epoch, wraps and backsteps, no double counting, no
early expiring deadline, and waits and stalls started inside and
after the hold. Use controlled boundary cases for wraps or backsteps
where necessary and identify those separately from naturally observed
timer movements. On 3.0 check reconstruction on both sides of the
half-period ambiguity boundary, including refusal and stop reserve.
Exercise the internal slice and heartbeat bounds and the span-exit
fault latch. Repeat with stale starts and parked/inline outcomes
within the same legs. Record the bounds for each proposed admitted
controller set separately from the diagnostic hold, using measured
and justified execution bounds for its inventory and delivery mode
before live admission.

Guest readings establish the observed timer-service and catch-up
behavior, service context, clock progress and wait outcomes of the
actual VMM/emulator configurations.

### Physical-machine qualification

The DOS first release waits on Phase 7. Use one instrumented run
sequence per proposed physical machine profile to keep the additional
leg small. Run the same clock and wait diagnostics on its exact VMM with
the pinned code and proposed controller set and delivery mode. Cover
stable rate states, allowed transitions, the maximum admitted spans,
timer recovery and safe stop. Physical profiles stay closed until this
leg passes. Emulator and host results apply to their own configurations
and models.

Use paired PIT counter-0 latch brackets as the elapsed reference.
With interrupts off at each bracket, read TSC before and after the
latch command, and read the latched count. Qualify the PIT mode,
reload, count-to-phase mapping and latch access time. Assign each
latch an interval including one PIT count of quantization and the
worst offset from the sampled event, including port access and any
intervening work. Form elapsed lower and upper bounds from the two
endpoint intervals at the exact PIT rate. Include the outer TSC read
skew in the rate and phase bounds. Take intermediate latches with
independently bounded spacing strictly below P to unwrap the down
counter through long observations, including IF-off holds. Verify
reload and wrap accounting with the same reference and reject ambiguous
counts or missing brackets. At IRQ0 service, bracket the expected PIT
expiry and observed handler entry to bound service latency.
Bracket the Get_System_Time or VTD observations as well to bound
their endpoint skew and the time to a validated anchor.

Measure local ratios from bracketed TSC deltas over PIT elapsed
intervals, normalized to the qualified reference rate or, for TSC
tracking the core ratio, divided by the qualified base frequency.
Record lower and upper rates at every allowed steady state and through
each allowed direction of transition, under idle and admitted work.
Exercise transitions with timer service and during IF-off exposure.
With guarded ratio status where available, bracket the last confirmed
old state, the first deviation and the first confirmed settled state.
Report onset delay from the request where observable and a duration
upper bound from the last confirmed old state to confirmed settling,
including polling gaps and endpoint uncertainty. Include any transition
overshoot, undershoot or discontinuity in the rate and continuity
proof. Use documented limits to cover short transients between brackets
and any permitted transition the run cannot induce or observe. Reject
the profile if those limits or the trace leave a gap in the proof.

For each measured quantity, margin is its propagated measurement
uncertainty plus a fixed 10% of the magnitude being bounded. For the
rate envelope, apply the percentage to the deviation from the reference
rate. Charge the uncertainty once, widen upper and lower limits outwards, and use
any wider documented limit or static worst-path bound. Publish the
resulting constants for e, B, C, differential endpoint skew, worst
IRQ0 service latency and the maximum transition, recovery, anchor
renewal and unchecked intervals that apply. Derive B from the
reference and anchor uncertainty, C from the arithmetic and worst
presentation correction, and e from the full qualified rate envelope
relative to the chosen conversion rate. Record both the observations
and the supporting bounds for each constant.

Pass only if the widened constants prove the applicable P/2 test,
ClockMs resolution and phase envelope including any lifetime expiry,
minimum waits and bounded stalls, and the section 4 span, heartbeat
and slice limits. Verify clock progress and reconciliation across the
longest admitted hold and recovery, and demonstrate close, drain and
fence within the stop reserve. The guest examples above and in
section 3 serve as starting budgets. Admission uses the constants
established for the physical profile.

Record future results in `docs/testing/vxd-waits.md`, with build/pin
identity, target and inventory, host suite counts and altered-copy
verdicts, and guest kind and number of readings. Include the physical
profile and leg results where applicable. Record the reference and
uncertainty, P, source/rate/calibration limits, unchecked and
admitted spans, phase and stop budgets, per-clock error and progress,
minimum waits, deadline and reconciliation outcomes, and refusals.
Identify missing evidence explicitly. No reading for this
design has been run.

## 6. Questions for the maintainers

1686. **Which elapsed sources establish the Windows 3.x clocks?** (a) Qualified TSC with Get_System_Time anchors and reconstructed lost periods on 3.0, and qualified VTD on 3.1x with a bounded TSC bridge and validated catch-up. (b) Use the current timer reads and extend only the waits. **Recommended: (a)**. The clocks need elapsed progress and a renewable phase bound through timer loss and lag.

1687. **What qualifies the path for live admission?** (a) Require the published rate, phase, span and stop bounds, BIOS legacy USB handoff, and separate qualification for no-TSC targets. Keep physical-CPU profiles closed for this pin until the real-hardware leg passes for the exact profile. Refuse the Pentium M D800 on 3.0 and admit it on 3.1x only after that leg proves its transient bounds fit. (b) Admit after startup calibration and periodic average-rate checks alone. **Recommended: (a)**. Phase renewal and bounds on transient rates are needed through holds.

1688. **How should the pin expose and verify clock qualification?** (a) Use the opt-in helper interface, host suites and three guest legs for Windows 3.0, Windows 3.1 and Windows for Workgroups 3.11 (030Bh), plus the real-hardware leg for each physical profile proposed for admission. (b) Put clock qualification in the portable contract and rely on guest results for logic checks. **Recommended: (a)**. The VxD host owns qualification, and fakes exercise faults outside the guest's TSC behavior.

1689. **What ClockMs resolution and live span ceilings should the first profiles use?** (a) Use whole-millisecond publication and the smallest whole resolution strictly above the proved error width plus 1 ms, with a 16 ms ceiling. Use the internal short-interval bound for the pump and prove and enforce per-profile span ceilings. (b) Use fixed timing limits across profiles. **Recommended: (a)**. Each profile derives its limits from its clock and service proofs.

1690. **How are the infallible stall and lock services kept safe on the qualified Windows 3.x path?** (a) Reserve each indivisible core entry's static maximum before entry and refuse the entry when it does not fit. Run every stall on the profile's one stall source inside its reservation, and refuse at entry a stall outside a reservation or beyond its remainder. Let a lock taken inside a reservation always succeed (section 7.1). (b) Add fallible stall and lock services to the contract. **Recommended: (a)**. The contract and the cores stay unchanged, every entry is bounded before it starts, and a stall that misses its bounds is attributed to its one source. Taken under the maintainers' standing instruction, its recommended option (a); the maintainers' answer is pending.

1691. **What does the Windows 3.0 enhanced-mode image do while its profile has no stop witness?** (a) Keep Windows 3.0 enhanced mode closed in this pin as an explicit limit: the 3.0 image is refused with RDCV_CLOCK_NO_WITNESS before any controller is touched, with no fallback to the legacy Get_System_Time clock, and USB stays served by DOS in real and standard mode (section 7.2). (b) Qualify a Windows 3.0 clock in this pin. **Recommended: (a)**. A lossless 3.0 source needs its own record and reopens question 1686, and the 3.0 budgets of section 3 do not fit section 7.6. Taken under the maintainers' standing instruction, its recommended option (a); the maintainers' answer is pending.

1692. **May a Windows 3.x lifetime that entered closing restart USB within the same Windows session?** (a) No, not in this pin. DOS supplies no RecoveryProof, so after a clock fault USB stays off until Windows exits, and DOS starts the controllers afresh at 1606h. (b) A new lifetime: after the stop proves every halt, or fences and retains, the helper qualifies again from Closed with a new epoch and containment generation. No deadline or wait carries over, and DOS starts the halted controllers afresh, as at 1606h. Retained controllers stay out. (c) The same epoch reopened: DOS supplies a RecoveryProof that certifies drained delivery and witness coverage of the closed interval. **Recommended: (a)** for this pin. (b) needs a second arm path and its own guest leg; (c) needs continuity evidence across the closed interval, which no leg qualifies. The user-visible cost of (a), no USB keyboard or mouse for the rest of the session after a fault, is the maintainers' to weigh. Decided by the maintainers: (a).

## 7. Helper contracts on the qualified path

This section states what the helper itself proves on the qualified Windows 3.x path: reservations and the stall rule (7.1),
the handover from the primary reference to the stop witness (7.2), a containment fence that any context can run (7.3), the
recording of deadline requests (7.4), the binding of a machine to a qualified profile (7.5), the host table's size and the
bound from a fault to its handoff (7.6), and startup (7.7). The stop and fence sequence belongs to rdc-usb-dos record 0010,
sections 4.5 and 20.3: cancellation, unwinding and close, the durable IRQ mask, the deadline service during close, the
reservation of the pool at System_Exit and the stamps of foreign interrupts. Section 7.8 lists what moves there and states the
interface the helper offers DOS for it. The Windows 3.0 recovery uniqueness over the reconstructed span, the phase gate over
the published envelope, and VTD progress between adjacent samples follow sections 2 and 3 unchanged.

Interface changes, all in `hostlib/vxd`. RDCV_CLOCK_VERSION becomes 3. RDCV_CLOCK_SPAN gains PciAddress (bus in bits 15-8, device in bits 7-3, function in bits 2-0) and PciVendor, PciDevice and PciClass, the identity (RDCU_PCI_ID, Class in its form) that DOS hands the core at RdcuCtlCreate for that controller. PciClass holds base class, subclass and programming interface in bits 23-16, 15-8 and 7-0, as RDCU_PCI_ID's Class; qualification compares all three bytes. RDCV_CLOCK_PROFILE gains, appended: StallSource, WitnessSource, TimeoutLateUs,
DispatchUs, StopRequestUs, DosStopCapUs, ContainUs, VpicdEntryUs, VpicdExitUs, ForeignUs, IrqArrivals, IrqDepth, MapUs,
ArmSetupUs, TscReadUs (the measured bound on one bracketed TSC read), StopSegmentUs, ForeignRateUs, Irq0ServiceUs, Irq0Serviced, Irq0Advance and EdgeUs (7.1). Qualification refuses an Irq0Advance other than 0, 1 or 2 (a NULL Irq0Serviced requires 0), a StopSegmentUs below CallbackUs, and an EdgeUs that is zero or below 2 x TscReadUs, or a StallOverheadUs below EdgeUs plus one iteration of the piece's TSC loop. RDCV_HOST gains, appended in this order: stop_request and host_size (7.6). The new error RDCV_ERR_FENCE is -7. The
new refusal and fault reasons are RDCV_CLOCK_STALL_SOURCE (8), RDCV_CLOCK_BAD_CONFIGURATION (9), RDCV_CLOCK_UNRESERVED (10)
and RDCV_CLOCK_NO_WITNESS (11). The private entries of 7.8 are declared in `rdcvtime.h`; rdcv_irq_span_begin and rdcv_irq_span_end move there from `rdcvlib.h` in two-argument forms. The one-argument
measurement they replace, kept in the working tree as rdcv_irq_measure_begin and rdcv_irq_measure_end, has no caller
on the qualified path and is not part of DOS's interface. DOS calls only the reserved IRQ spans. The measurement is
removed, or kept only as an internal function of `rdcvexec.c` and not declared in `rdcvtime.h`. The helper has no fence or PIC mask hook of DOS's: that work is DOS's (7.8). It reads one DOS word, Irq0Serviced (7.1).
DOS supplies Evidence on every profile. Its contract is that of `rdcvlib.h`: called only in IF-enabled control or pump
context with no contract lock. It brackets IRQ0 service. It reports in ServicedTicks the cumulative IRQ0 services it
has verified, and in ServiceGeneration a value that changes on any break in clean service. PhaseUs is the PIT phase
from the last boundary, and PhaseUncertaintyUs its bound. Zero refuses proof. The helper adds its own
VPICD_Get_IRQ_Complete_Status reads around each sample. The mechanism by which DOS verifies IRQ0 service on 3.1 and
WfW 3.11 is DOS's design, stated in rdc-usb-dos record 0010. A raw VTD or Get_System_Time count alone does not verify
service (section 2). Each guest leg checks Evidence's ServicedTicks against the debugcon reference. A profile whose
Evidence cannot be qualified stays closed.

Sources and callbacks. StallSource and WitnessSource take RDCV_SOURCE_NONE (0), RDCV_SOURCE_TSC (1) or RDCV_SOURCE_VTD (2).
When either is RDCV_SOURCE_TSC, the helper reads the TSC itself after the guarded CPUID check of section 3 and converts it at
its calibrated SlowRateNum and FastRateNum; StopRead and StallPiece must then be NULL, and qualification refuses a profile
that supplies them. ContinuityRead returns two words of microseconds in the reference epoch. On 3.1x it is DOS's
VTD_Get_Real_Time read, extended across low-word wraps to two words of microseconds at the qualified rational rate. It
returns zero on loss of proof and is called only as 7.2 states. DOS supplies ContinuityRead; the helper supplies the TSC
reads. rdcv_defer_close stays declared in `rdcvlib.h`, its comment changing to 7.4's, and rdcv_defer_at remains the legacy
hosts' entry. The `rdcvlib.h` comments that change with this section are those of rdcv_stop (which no longer resumes a
parked worker, 7.8), rdcv_pump_until (refused once closing; DOS uses rdcv_stop_pump), rdcv_defer_close, and the StopRead,
StallPiece and ContinuityRead callbacks.

### 7.1 Reservations, locks and the stall rule

A reservation covers one non-parking execution segment: a pump callback from its entry to its park or return, a resumed
segment from its resume to its next park or return, a synchronous entry, an IRQ span, or a step of DOS's stop that enters the
core. Reservations form a stack in the helper, at most RDCV_RESERVE_DEPTH (8) deep. `rdcv_reserve_begin` pushes one only
after checking, under saved flags, that its maximum plus BoundaryUs ends before the earliest hard expiry less StopReserveUs
while live (on the stop witness once closing, 7.2), and for an IRQ span that its maximum is at most that controller's
Inventory IfOffUs. If a check fails it pushes nothing, returns RDCV_ERR_CLOCK, and the caller does not enter the core: the
entry is refused, never shortened. `rdcv_reserve_end` pops the reservation, takes the elapsed upper bound since its begin,
and on an overrun counts SpanOverruns and latches a span fault (7.6). It never waits. Parking ends a reservation; resuming
pushes a new one. A hardware interrupt taken inside a reservation pushes its own IRQ-span reservation on top.

Every reservation's maximum is at most CallbackUs, except a STOP reservation, whose maximum is at most StopSegmentUs.
StopSegmentUs is a profile field: the static maximum of the longest non-parking stop segment of the admitted set,
including the halt loops of 7.9. `rdcv_reserve_begin` returns RDCV_ERR_STATE for a max_us above the applicable cap.
HandoffUs is unaffected: a STOP reservation exists only while closing, after the generation's handoff was claimed (7.6).
DosStopCapUs includes every STOP segment. A STOP segment's maximum charges interrupt service by rate and sums stall retries over its calls.
A segment of length L can hold ceil(L / P) + 1 IRQ0 services, depending on where the PIT boundary falls, and L
includes the service it charges, so StopSegmentUs is the least L satisfying this inequality.

```text
L >= S0 + (ceil(L / P) + 1) x Irq0ServiceUs + ceil(L / 1000) x ForeignRateUs
        + W x RetryUs
```

S0 is the segment's static maximum before interrupt service and stall retries. W sums the wait charges of the
segment's stall calls. For a call of n pieces with maximum m per piece, charge
1 + ceil(n / floor((SetIfOffUs - EdgeUs) / (m + EdgeUs))) waits. The extra wait allows for a span already open at entry.
Qualification checks that the service and retry charges alone fit StopSegmentUs, using the same wait count for a
single call of ceil(StopSegmentUs / m) pieces at the full-piece maximum m. The host uses the actual call counts
and includes S0 when sizing the cap. Stop unwind reserves the resulting cap and charges BoundaryUs and any
separate admission retry at entry. Irq0ServiceUs is the IRQ0 service time and ForeignRateUs the foreign and VMM service
per millisecond of segment, both measured in the guest legs. The admitted set's lines are masked during
the stop (request item 4), so they add no IRQ span. Irq0ServiceUs and ForeignRateUs are profile fields DOS supplies. An
IRQ span's maximum is its controller's IfOffUs, which qualification requires to be at most CallbackUs. A SYNC reservation
covers one direct core call made by the synchronous entry. It ends before rdcv_pump_until, whose callbacks reserve their own
segments, and a new one begins for the next direct call.

A core call that may wait (work context, such as RdcuCtlStop or RdcuXferCancel) runs on the work stack. Each of its waits
parks and so ends its reservation, and the stop drives it with rdcv_stop_pump and rdcv_stop_unwind until it returns. No
STOP reservation covers a wait. On the qualified path a wait is served only on the work stack, where it parks. A wait called
on any other stack is a host defect: it waits for nothing, latches a span fault with reason RDCV_CLOCK_UNRESERVED, runs the
containment fence of 7.3 for the current generation and returns RDCV_WAIT_FAULT, which the adapter maps to cancelled.

Each segment's static maximum under section 4 includes bookkeeping, every stall piece at its maximum, RetryUs for
each possible stall wait, every lock hold and the interrupt service the segment can contain. The contract's locks
(controller, poll, staging and timer, `rdcuhost.h`) nest in the order the contract states. That service is IrqArrivals IRQ spans of the admitted set at a nesting depth
of up to IrqDepth (both published, both at least 1), each charged its IfOffUs plus VpicdEntryUs and VpicdExitUs, plus
ForeignUs, DOS's aggregate bound on wholly foreign and VMM interrupt service inside one segment (7.8).

Locks. The host maps the contract's lock services only to `rdcv_lock_reserved` and `rdcv_unlock_reserved`. Inside a
reservation the lock always succeeds: it saves flags, clears IF, counts the depth and returns the saved flags. The outermost
hold is measured at unlock against min(SetLockUs, SetIfOffUs) - BoundaryUs, and an overrun latches a span fault.
Qualification requires each controller's Inventory LockUs to be at most that ceiling. The exclusion is held through
unlock even if clock proof fails during the hold. Called with no reservation on the stack, the lock still takes the exclusion, latches a span fault with reason RDCV_CLOCK_UNRESERVED and runs the containment
fence of 7.3 for the current generation before it returns. The fallible `rdcv_lock` with RDCV_LOCK_REFUSED is for host-own
code only.

One stall source per profile. Each profile names exactly one stall source in StallSource, and every stall piece runs on it.
A stall's minimum and maximum rest on that source alone, so a stall that misses either is attributed to it. For the Windows
3.1 and Windows for Workgroups 3.11 emulator profiles StallSource is the TSC. A piece of p us ends when the TSC, read after
the piece's saved flags are taken, has advanced by at least ceil(p x FastRateNum / RateDen) ticks. Its maximum is that tick
count converted at SlowRateNum, rounded up, plus StallOverheadUs. The Windows 3.0 profile is closed (7.2) and has no stall
source in this pin. The stall source is never exchanged during a call, and no other source ends a piece early or extends
it. After each piece the helper compares the stall source's advance with the primary reference only to attribute a
disagreement outside both envelopes: it latches a fault with reason RDCV_CLOCK_STALL_SOURCE and lets the stall finish on its
source within its reserved maximum. The comparison takes both advances between the same instants: the reference's between its
two reads around the piece, and the TSC's between TSC reads taken beside those two reference reads, each pair's bracket width
in the margin. The piece's own maximum is checked on the piece's own bracket alone. Interrupt service taken with IF set
between the piece's restore and a reference read then lies in both intervals and is never attributed to the stall source. A failure of the stall source beyond its qualified envelope is outside the profile's
model: section 3 requires a configuration exposed to an unseen step to have a lossless independent source or to be refused
at preflight. The 3.1x emulator profiles are admitted on their guest legs' evidence that the TSC is lossless and monotone
within its envelope, and a profile whose stall source has no qualified envelope is refused.

Bounded before entry, with no exception. `rdcv_stall_reserved(us)` is the only entry the host maps RdcuSvcStall to. Before
its first piece it computes the stall's maximum (pieces of at most 50 us, each at its maximum). With IF set and no
outer exclusion or lock, it checks the remaining merged-span capacity. If the maximum does not fit, it charges
1 + ceil(n / floor((SetIfOffUs - EdgeUs) / (m + EdgeUs))) waits at RetryUs each, where n counts the pieces
and m is their largest maximum. A divisor below one refuses admission or fails qualification. After a wait
fails, the call still runs its pieces for their minimum durations and skips all remaining waits in that call.
It checks the resulting entry bound against the remainder of the reservation on top
of the stack. A stall with no reservation on the stack, or whose bound exceeds that remainder, is refused at entry: it runs no piece, latches a span fault with reason RDCV_CLOCK_UNRESERVED, runs the
containment fence of 7.3 for the current generation and returns. It is never run unbounded. This is the one return of a void
stall before its minimum (section 4). It occurs only on a host defect, after containment and with admission closed.

Merged spans. An exclusion is an interval with IF clear that the helper brackets: a lock hold, an IRQ span, a stall piece, a
helper time-out callback or a helper scan, each from its saved-flags CLI to its flags restore, with the TSC stamps of 7.2 at
both edges. A gap between two exclusions is a proved opportunity for IRQ0 when either holds:
(a) Irq0Serviced (below) has advanced by at least Irq0Advance from the end of the earlier exclusion to the start of the later
one; or
(b) with L the gap's tick count converted at FastRateNum (not widened) and U its tick count converted at SlowRateNum, rounded up, plus EdgeUs: L - EdgeUs is at least IrqLatencyUs + ceil(U / 1000) x ForeignRateUs, and port 21h bit 0 reads clear at both
edges. ForeignRateUs bounds the foreign and VMM IF-off time in any window of 1 ms, so such a gap holds an instant with IF set,
and a pending IRQ0, the highest-priority line, is accepted at it.
Exclusions joined by gaps that are not proved opportunities form one merged span. Its charge is the sum of those exclusions and
gaps, and it must not exceed SetIfOffUs (section 4).
Admission. An entry that can run with IF enabled is charged at its begin not its whole maximum, but the largest contiguous
IF-off it can contribute before its first proved opportunity: its controller's Inventory IfOffUs, or the largest of the
controllers a pump pass serves. A helper scan and the callback it selects are admitted together at the scan: BoundaryUs plus the largest Inventory IfOffUs of the admitted set, against SetIfOffUs less the open span's charge. The scan makes its choice inside the exclusion, so the callback is known only after the admission and no narrower charge is taken from a slot or controller; the host binds no slot to a controller for this purpose. The scan's exclusion runs through its choice: the slice
check, the consumption of the selected slot and the push of the callback's reservation are made inside it, before its end,
in the saved-flags section that also checks that dispatch is still allowed (running, for a live scan). A closing latched
before that section leaves the request in its slot for the stop's drain (7.4). One latched after it finds the callback's
segment already reserved, and that segment runs to its end as any reservation does. From the scan's restore only the
dispatch runs before the callback, and the callback's IfOffUs, at most the largest Inventory IfOffUs, covers it (Exclusion edges, below). Each controller's Inventory IfOffUs is therefore measured and statically bounded from the end sample of the scan that dispatches its callback. When an entry does not fit, a caller with IF set leaves it
set for one proved opportunity and tries once more; any other caller is refused. Before each stall piece entered
with IF set and no outer exclusion or lock, test its maximum against the remaining merged-span capacity. If it does not fit, restore IF and poll for one proved opportunity, charged at RetryUs. Then run the
piece on its stall source. If the opportunity fails, the piece still runs and latches a span fault at its exit. A stall
under a lock or with IF clear does not wait. An exclusion that takes the merged span past SetIfOffUs breaks the
entry's static bound and latches a span fault at its exit (section 4).
Irq0Serviced is optional. When DOS supplies it, it is a pointer to a u32 in DOS's locked data, changed only by DOS's IRQ0
observation through an aligned 32-bit increment once per IRQ0 pass, and Evidence's ServicedTicks[0] is its value at the sample.
With Irq0Advance 1, DOS proves each increment is made at the acceptance of an IRQ0 before interrupts can be enabled again. With
Irq0Advance 2, each increment comes from a distinct IRQ0 pass. Advances are taken modulo 2^32, as (u32)(now - then) from
Irq0Advance to below 2^31. At each Evidence sample the word must equal ServicedTicks[0] read in the same saved-flags section,
after one retry for a service accepted at the sample's edge. A disagreement latches RDCV_CLOCK_NO_TIMER_PROOF. A NULL
Irq0Serviced leaves only rule (b). Question 1690.

Exclusion edges. Each exclusion takes its origin, its first TSC sample, as the first timing operation after its saved-flags CLI, after the reservation match checks,
and takes its closing TSC sample after the callback stamp and the port and IRQ0 reads, and after it has converted both applicable ceilings to tick limits. It tests the closing sample against those limits and retains that sample as the end. For a passing check the bounded integer comparisons, retained-end stores, return and flags restore are the suffix. A failed ceiling check latches the fault before restore and leaves any selected slot pending. It may take a later end sample after latching the fault for stop accounting. A fault accepted after restore finds a valid reserved segment and does not retract it. That unsampled code, from the CLI to
the origin and from the end through the restore, with the uncertainty of the two TSC reads, is bounded by EdgeUs, a profile
field: the most one exclusion's unsampled prefix and another's unsampled suffix can take together. EdgeUs also bounds one
iteration of the retry poll (below). Each guest leg publishes it as section 4 sets ceilings, as the greater of two bounds: that of the pinned edge code (the unsampled prefix and the suffix, the ceiling comparisons, retained-end stores, return and restore included, with the two reads' uncertainty) and that of one retry poll iteration (from one poll's TSC sample to the next with no interruption, its Irq0Serviced and port 21h reads, conversions and comparisons included). Each is the greater of its margin-widened measurement, bracketed by added TSC reads in an instrumented copy, and its static worst-path bound. A profile without it, or with EdgeUs below 2 x TscReadUs, is refused.
The helper charges an exclusion its sampled length (the tick difference from origin to end at SlowRateNum) plus EdgeUs. It
charges a merged span its sampled length from the first exclusion's origin to the last one's end, plus EdgeUs once: the
suffixes and prefixes inside a merged span lie in its sampled gaps. EdgeUs takes the place of the 2 x TscReadUs that the
interval stamps of 7.2 add, at exclusion edges only. Every IF-off maximum the helper checks (an exclusion's maximum,
IfOffUs, BoundaryUs, SetLockUs and SetIfOffUs) bounds that charge, and a static worst-path maximum counts its own unsampled
edges at EdgeUs. A charge within its maximum therefore bounds the real interval from CLI to restore, and a schedule within
its static maxima is never charged past them. In rule (b), the IF-set part of a gap is at least its sampled lower bound
less EdgeUs, which covers the earlier exclusion's suffix and the later one's prefix. The gap is a proved opportunity only
when that part meets (b)'s requirement.
The admission inequalities gain no term. In a scan's joint admission, BoundaryUs bounds the scan's charge, and the callback's
IfOffUs bounds what the callback adds to the merged span after the scan's end: the scan's suffix, the dispatch, the
callback's first prefix and its exclusions and gaps up to its last end before its first proved opportunity. The pair's
charge is therefore at most BoundaryUs + IfOffUs, which 7.6 already requires to be at most SetIfOffUs. The real interval
is at most the charge, so the section 4 rule that SetIfOffUs lies strictly below P less the worst service latency also
holds unchanged.

Retry window. A caller that leaves IF set for one proved opportunity polls with IF set. Each poll takes a TSC sample and
tests rule (a), and rule (b) in full, port 21h read at the poll included, with that sample as the later edge, against the
retained end of the latest exclusion. A rule (b) test that fails at the PIC ends nothing: the poll goes on, and rule (a) may
still prove. Qualification computes RetryUs, the bound within which rule (b) alone proves an opportunity, whatever
Irq0Advance is. Rule (a) may only end a poll earlier and the bound never relies on it. For k = 1 or 2, let
G(k) = IrqLatencyUs + EdgeUs + k x ForeignRateUs, and let U(k) be the outward upper bound of a gap whose lower bound is
G(k): the least TSC tick count whose lower bound at FastRateNum reaches G(k), converted at SlowRateNum and rounded up, plus
EdgeUs. Let D be ForeignRateUs + EdgeUs widened by the envelope, (ForeignRateUs + EdgeUs) x FastRateNum / SlowRateNum
rounded up. RetryUs is U(k) + D for the least k with U(k) + D <= 1,000 x k. A profile with no such k is refused with reason
RDCV_CLOCK_BAD_INVENTORY, so one window never outlasts the 2 ms cooperative slice of section 4. The bound holds because in any window of 1 ms foreign and VMM service holds IF clear for at most
ForeignRateUs, and one poll iteration takes at most EdgeUs. Some poll therefore runs while the gap's upper bound lies
between U(k) and U(k) + D, at most 1,000 x k. At that poll the gap's lower bound is at least G(k) and its window count at most k, so rule (b) holds.
An exclusion that begins in the window, such as an admitted IRQ span, tests its gap at its begin as any exclusion does. If
that proves the opportunity, the waited span is closed and the poll ends. If not, the exclusion joins the span and the
window starts again from its retained end. Each join is admitted only while the merged span's charge stays within
SetIfOffUs, so a poll ends within SetIfOffUs + RetryUs of the waited span's start. VPICD's dispatch around an admitted
line and DOS's handler time outside its IRQ span, a refused rdcv_irq_span_begin included, are IF-off time outside any
exclusion and count in ForeignRateUs (7.8). Each poll tests rule (b) before it tests the window's end. The window ends at the first poll whose U exceeds RetryUs. A window of RetryUs after the
latest retained end that ends with no proof is outside the profile: the entry is refused, and the synchronous pump's
rdcv_clock_gap latches a span fault (7.8).

### 7.2 Stop witness handover

Roles. The primary reference is the profile's ContinuityRead, the source on which the expiry gate measures. The stop witness
is its StopRead. The TSC drives the published clocks between anchors (section 2). A witness must be an in-guest source,
independent of the primary reference, readable with IF clear and at any InterruptDepth without a VMM or VPICD call, with a
bracket cost and differential skew against the primary that the profile publishes. It must cover its own wraps across
MaxSampleGapUs plus StopReserveUs and across the longest admitted hold, without ambiguity. A profile without a witness that
meets all of these is refused at qualification with reason RDCV_CLOCK_NO_WITNESS.

The emulator profiles, for the `tests/vxdwait` legs (QEMU's pc machine under TCG, `-cpu pentium`):

| Profile | Primary reference (ContinuityRead) | Stop witness (StopRead) | Stall source | In this pin |
|---|---|---|---|---|
| Windows 3.0, VMM 0300h | The qualified TSC (section 2) | None: Get_System_Time is a VMM call and loses periods with IF clear, and PIT counter 0 wraps every P, so it cannot cover a hold | None | Closed |
| Windows 3.1, VMM 030Ah | VTD real time, extended to two words and converted to us at its qualified rational rate | The TSC, paired with VTD at each verified endpoint | The TSC | Closed until its guest leg qualifies the witness |
| Windows for Workgroups 3.11, VMM 030Bh | As Windows 3.1 | As Windows 3.1 | The TSC | Closed until its own guest leg qualifies the witness |

Windows 3.0 stays closed as an explicit limit of this pin (question 1691). A lossless platform timer, such as the ACPI PM
timer, could later serve the 3.0 profile, as its primary reference rather than only a witness; that needs its own record and
reopens question 1686. Its guest leg remains a diagnostic leg. On Windows 3.1x VTD is a VMM call, and section 2 forbids it with IF clear, a nonzero InterruptDepth or a
contract lock held. The helper therefore calls the 3.1x ContinuityRead only with IF enabled, InterruptDepth zero and no
contract lock held (rdcv_lock_reserved depth zero). Elsewhere it reads the witness from the last verified pair within the bridge allowance of section 3, which
is not a loss of primary proof. The 3.1x legs verify that the TSC advances at its qualified rate through the guest's idle
intervals (section 5).

Pair and handover. At every verified primary endpoint the helper records the pair (primary, witness): a witness read, the
primary read and a second witness read. The pair's differential uncertainty is the width between the two witness reads at
the slow rate plus ReferenceErrorUs. A pair whose uncertainty exceeds AnchorErrorUs is taken again, at most three times, and
then the sample fails. Loss of primary proof is: ContinuityRead returning zero where the helper may call it, a primary
backstep, or a disagreement with the witness outside both envelopes. A primary read is compared as an interval, never at one TSC sample. Its value, widened by its own pair's uncertainty, must meet the earlier pair's projection over the read's bracket: from the bracket's first TSC sample converted at FastRateNum to its last converted at SlowRateNum, widened by the earlier pair's uncertainty and by the reference's margin over the span since the earlier pair (section 3). A disagreement is an empty intersection, so a longer bracket within AnchorErrorUs on a steady primary and TSC never disagrees. At that loss the helper latches the fault (7.6). From
then on the position is the pair's primary value plus the witness's advance since the pair. Converted at the fast rate
(FastRateNum) it gives the lower bound, and at the slow rate (SlowRateNum) the upper bound, each widened by the pair's
uncertainty. The upper bound measures
stop spans and reservations. The lower bound measures waits and stalls, and an interval whose lower bound does not exceed the
endpoint uncertainty reports zero elapsed. The stop window ends at the earliest original hard expiry of 7.6, each expiry from
its own origin, measured on the witness's upper bound. It does not end at the last verified endpoint plus StopReserveUs.
After the window ends, `rdcv_clock_stop_window`, `rdcv_clock_stop_stamp` and `rdcv_clock_stop_bounds` return
RDCV_ERR_CLOCK. After the stop window ends, the scalar ClockMs and ClockUnits do not freeze: they keep advancing on the TSC's lower bound (converted at FastRateNum) from the last published value. The section 3 error bound is no longer claimed. Waits and stall admissions still fail as above. A register loop timed by ClockMs, such as EHCI's WaitOp, therefore ends within its nominal bound of TSC lower-bound time, and returns its halt unproved. Its controller is then retained. Requalification (section 3) submits to RecoveryProof the interval from the retained pair's primary endpoint,
not from detection.

Interval stamps. Every interval stamp the helper takes (rdcv_clock_stamp, rdcv_clock_stop_stamp, a reservation's begin and
end, a lock hold, a deadline request and the heartbeat gate) records the raw count of the profile's TSC, read under the same
saved flags as the position. Stamps from the bridge or the witness position are not used for intervals.
`rdcv_clock_bounds` and `rdcv_clock_stop_bounds` take the difference of the two counts, convert it at FastRateNum for the
lower bound and at SlowRateNum for the upper bound, and widen each by 2 x TscReadUs. An exclusion's own charge and the gaps between exclusions use EdgeUs in place of 2 x TscReadUs (7.1, Exclusion edges). The published clocks and the hard
expiries keep using the primary and the bridge as sections 2 and 3 state. No interval bound mixes a primary-read endpoint
with a bridge-derived one.

### 7.3 Containment fence

`rdcv_contain(generation, &unverified)` clears PCI Bus Master Enable for every controller of the admitted inventory and does
nothing else. It calls no VMM or VPICD service and no logf, never waits, and may be called in any context. That includes IF
set or clear, any InterruptDepth, a contract lock held or not, inside or outside a reservation, and a time-out, event,
VPICD, control or System_Exit context.

Generation. Each `rdcv_arm` gives its lifetime a containment generation one above the previous, skipping zero, through the
helper-internal rdcv_contain_new_generation, called by rdcv_arm alone in the same saved-flags section that starts
delivery. DOS never calls it.
`rdcv_contain_generation` returns it in any context (zero before the first arm). A call whose generation differs from the
current one returns RDCV_ERR_STATE and touches no device.

Mechanism. For each inventory entry in order, in one saved-flags section per controller, the fence saves the address
register at CF8h and uses PCI configuration mechanism #1 at the entry's PciAddress. It reads the Command register (offset
04h, 16 bits). A value of FFFFh marks the controller GONE. Otherwise it writes the value with bit 2 clear as a 16-bit write,
which leaves the Status register's write-one-to-clear bits alone, and reads the Command register back: bit 2 clear marks
it VERIFIED and bit 2 set UNVERIFIED. It then restores CF8h. The per-controller marks are kept for the generation. Qualification reads each
inventory entry's vendor, device and class at its PciAddress and refuses a mismatch with the hand-over identity, a duplicate
address or a header type other than 0, so the fence never writes another function's Command register.

Idempotence. A call with the current generation skips every controller already VERIFIED or GONE and attempts again only an
UNVERIFIED one, so a stale or repeated handoff cannot run a second fence with effect. An interrupt between two controllers'
sections may run its own call; because each controller's mark is set inside one section, the calls together write each
controller at most until it is verified.

Result. RDCV_OK when every controller is VERIFIED or GONE; RDCV_ERR_FENCE otherwise, with unverified set to the bit mask of
the inventory indexes still UNVERIFIED. `rdcv_contain_status(generation, &verified, &unverified)` reports the marks in any
context without touching a device. The fence's bound is the profile's ContainUs: InventoryCount sections of three
configuration accesses each, measured in the guest legs and statically bounded as in section 4. The fence masks no IRQ,
releases or retains no memory, cancels no delivery and touches no controller register. Those are DOS's (7.8). The helper
calls it itself only on the host-defect paths of 7.1 and when a fault is detected after the earliest original hard expiry
(7.6).

### 7.4 Deadline requests

The host maps RdcuSvcDeferAt to `rdcv_defer_record(slot, ms)`. Like the contract's service it is void, cannot fail, and may
be called in any context with any contract lock held or none.

Recording. Under saved flags it takes the interval stamp of 7.2: `rdcv_clock_stamp` while live, `rdcv_clock_stop_stamp`
once closing. When the live stamp is refused because its own expiry check latches closing, the same call takes
`rdcv_clock_stop_stamp` at once, so a request made on the live-to-closing threshold keeps a proved due point whenever the
witness can stamp it. The request's due point is the TSC count at which the lower bound reaches ms x 1000: the stamp's count +
ceil(ms x 1000 x FastRateNum / RateDen) + the ticks of 2 x TscReadUs at FastRateNum. The slot keeps the request if it holds
none or if the new due point is earlier; two requests are compared on that count under signed modular comparison. Otherwise the request is ignored, so a later request never delays
an earlier one. It calls no VMM service with IF clear, a nonzero InterruptDepth or a contract lock held. While live with IF
enabled, InterruptDepth zero and no contract lock, the stamp may read VTD through ContinuityRead (7.2); its due test uses
only the TSC count. It refuses nothing: a request that arrives while delivery is closing is recorded the
same way. When no stamp can be taken, the request is kept with no proved due point. It is never run as due, since a run
before its time breaks the contract, and it stays until the slot's close (below). A request for a slot already closed by
`rdcv_defer_close` is counted as a core defect and dropped. The contract has the core ask for none after RdcuCtlClose.

Arming. Recording sets an arm-owed flag and nothing else. The flag is served only in a legal context: at the end of a pump
pass (`defer_arm`, interrupts excluded as now), and in the heartbeat time-out callback, which schedules the global event
on every period as now. Arming therefore follows a request within ArmUs, the larger of the pump tail of section 4 and
period_ms x 1000 + TimeoutLateUs. DispatchUs is the measured bound, from the guest legs and widened by the section 5
margin, from a scheduled global event to the start of the pump pass that runs the request. The profile's BoundaryUs covers the heartbeat and pump tail's slot scan: each production leg publishes a fixed worst-case tail cost, including the maximum of each callout and pump registration path (VMM cancels and schedules), and a per-slot allowance covering slot selection, one interval bound and the timer-delay arithmetic, and a fixed part covering the slice check, the consumption of the selected slot and the push of the callback's reservation (7.1), with fixed + RDCV_DEFER_SLOTS x per-slot <= BoundaryUs; an absent measurement refuses production qualification. A stop scan charges each slot it does not run its scan allowance and each run its full CallbackUs + BoundaryUs. The leg also records the effective deadline timer resolution and the complete measured pump tail used for ArmUs, and a profile that advertises a finer TickMs or a smaller tail than those proofs is refused.

Due test and lateness. A slot is due when the elapsed lower bound since its stamp (`rdcv_clock_bounds` with that stamp as
start, on the TSC counts of 7.2) reaches ms x 1000. It is never tested on the bound from the epoch, whose margin grows with
the lifetime. A run comes no earlier than the due point and no later than the due point plus ProofUs + TickMs x 1000 +
ArmUs + DispatchUs us. ProofUs is 2 x TscReadUs + 1 + ceil(ms x 1000 x (FastRateNum - SlowRateNum) / SlowRateNum), the
lower-bound margin of the interval stamps of 7.2 for the request's own span when the TSC runs at the slow edge of its
envelope; `el_bounds` is to compute exactly this margin. The limits publish the fixed part and the envelope width
(FastRateNum - SlowRateNum) / SlowRateNum in ppm, so the lateness of any request can be computed.

Closing and close. Once closing, the helper arms no time-out or event, and the closing latch cancels those already armed
(7.8). A request that a scan took from its slot before closing latched (7.1) is no longer pending: its reserved segment
runs to its end. Recorded requests stay pending with their due points
unchanged and are run only by `rdcv_defer_service`, which DOS calls during its stop (7.8). Owed delivery for a slot is drained
until its controller's RdcuCtlClose returns. DOS then calls `rdcv_defer_close(slot)`, which discards the slot's request under
saved flags and closes the slot. The drain bound: each run is one reserved segment of at most CallbackUs, a slot holds one
request, and a run is never nested or parked, so one `rdcv_defer_service` pass over the slots costs at most
RDCV_DEFER_SLOTS x (CallbackUs + BoundaryUs). `rdcv_defer_close` returns within BoundaryUs and never waits: runs are never
nested and never park, and RdcuCtlClose's own contexts (deferred, work) exclude a concurrent run.

### 7.5 Profile binding

The helper decides which recorded leg a machine is on from what it reads itself; the caller's CpuLeg, CpuModel, CpuProof and
Configuration never select one. The helper holds a table of recorded legs. Each entry holds: emulated or physical; the VMM
version; CPUID leaf 0 (maximum leaf and vendor string) and leaf 1 EAX, ECX and EDX; for an emulated entry, the hypervisor
vendor string of leaf 40000000h; the accelerator and timer configuration the leg was calibrated under, that is, the
accelerator by name (recorded, not compared), the PIT reload and effective period P, and the inclusive range of the TSC rate
the leg measured against its reference; StallSource and WitnessSource; and the constants of section 5.

Identification. With the guards of section 3 the helper reads leaf 0 and leaf 1. Only when leaf 1 ECX bit 31 (hypervisor
present) is set does it read leaf 40000000h, and it takes a vendor string from it only when that leaf's EAX is at least
40000000h. An emulated entry is matched only when the hypervisor bit is set and the vendor string, the CPUID values and the
VMM version from `vmm_version` all equal the entry's. An entry is never added without a recorded vendor string, so the legs
run with the hypervisor bit exposed (`-cpu pentium,+hypervisor` where QEMU does not set it). Each accelerator is its own
entry with its own legs. A machine with the hypervisor bit clear is physical.

Timer and accelerator configuration. After the qualification calibration of section 3, the effective period the calibration
measures must equal the entry's P within the calibration's uncertainty, and the calibrated TSC rate with its uncertainty must
lie inside the entry's range. A mismatch closes the profile with reason RDCV_CLOCK_BAD_CONFIGURATION. Exactly one entry must
match. None, or more than one, closes it with the same reason, so entries whose observables overlap are both unusable until
one is withdrawn.

Physical entries. A physical entry is added only after section 5's physical-machine leg, referenced to paired PIT counter-0
latch brackets, passes for that exact profile. Its recorded firmware, power and transition coverage must cover every
configuration that matches its observables. This pin ships no physical entry, so every physical machine is refused. The
Pentium M D800 is refused on Windows 3.0 whatever the table holds. No MSR is read in this pin; the MSR guards of section 3
describe a later record's prerequisites and give no permission here.

Limit. The binding is to the recorded observables. It does not prove the accelerator or the host. A configuration that
differs from the leg's but shows the same CPUID values, period and TSC rate range is admitted on the leg's constants, and the
live rate checks of section 3 still apply to it.

### 7.6 Host table size, fault detection and handoff

Size field. RDCV_HOST gains `u32 host_size`, appended last. A qualified host sets it to sizeof(RDCV_HOST). A legacy host
leaves it zero: in a static table whose initializer omits trailing members C makes them zero, and a host that fills its table
at run time zeroes it first. `rdcv_prepare_qualified` and `rdcv_clock_qualify` return RDCV_ERR_STATE unless host_size equals
sizeof(RDCV_HOST), so a table built for another layout never enters the qualified path. `rdcv_prepare` ignores the field and
the members appended before it. The host_size check precedes the opt-in, so a mismatch leaves rdcv_clock_opted_in false;
qualification also refuses a NULL stop_request. Because host_size is appended last, a shorter table is read past its end;
the field guards only because each host compiles the helpers from its own pinned header, so header and objects agree.

Stop request hook. RDCV_HOST also gains `void (*stop_request)(u32 generation, u32 reason)`, supplied by DOS. It may be called
in any context, including IF clear, a nonzero InterruptDepth and a contract lock held. It returns within StopRequestUs, calls
no logf, and calls no helper entry other than `rdcv_contain`, `rdcv_contain_status`, `rdcv_contain_generation` and
`rdcv_clock_get_limits`.
On the 3.1x profiles stop_request may also read the TSC itself (RDTSC, any context) and bound an interval from two of
its own reads as 7.2 does: the tick difference converted at FastRateNum over RateDen for the lower bound and at
SlowRateNum over RateDen for the upper bound, each widened by 2 x TscReadUs, with RateDen, SlowRateNum and FastRateNum
from `rdcv_clock_get_limits` and TscReadUs from the profile. Such a bound is valid only against another read of the
same TSC, never against a helper stamp of another source. The converted bound is an interval, not a position. Each
TSC read DOS makes in stop_request counts toward StopRequestUs, at TscReadUs per read.

Hard expiries and their origins. Unchecked rate time runs from the last accepted rate-check stamp, the sample gap from the
last verified endpoint, Windows 3.0 anchor renewal from the last anchor, service dispatch from the last timer callout stamp,
catch-up from the first pending-service observation (a diagnostic hold's from its end), and the lifetime from the epoch.
Live admission closes at each hard expiry less StopReserveUs, as `el_expiry` does.

Detection. A fault is latched by the helper code that detects it: a clock read, a reservation's begin or end, an unlock, a
stall piece, or the heartbeat time-out callback. The time-out callback runs the expiry gate on every period. A hard expiry's
crossing is therefore detected within DetectUs = period_ms x 1000 + TimeoutLateUs while VMM delivers the time-out within
TimeoutLateUs, which the guest legs measure for each VMM version (section 5). A zero handle on re-registration is latched
when it is returned. A VMM version without that measurement stays closed. A time-out that VMM never delivers despite a valid
handle is outside this bound; DOS's containment for that case is in 7.8. If a delivered heartbeat has consumed its one-shot handle and cannot admit its exclusion while the helper is live, it latches RDCV_CLOCK_NO_TIMER_PROOF and closes delivery. The refused exclusion runs no expiry gate, timer registration, deadline arming or event scheduling. The counted callback exit claims any owed handoff. If the helper is already closing, the callback leaves the existing fault and handoff alone. The refusal does not count as a measured span overrun.

Handoff. The latch also marks a handoff owed for the current generation. The helper counts its public entries in progress: the
clock reads and gates, rdcv_reserve_begin and rdcv_reserve_end, the IRQ span entries, rdcv_lock_reserved and
rdcv_unlock_reserved, rdcv_stall_reserved, rdcv_defer_record, and the heartbeat and deadline time-out callbacks. The public
entry that brings that count back to zero with a handoff owed claims it by a compare-and-set under saved flags,
restores the caller's flags, and calls stop_request(generation, reason) once. A handoff claimed once is never repeated for
its generation; a later fault in the same generation only updates the reason in the limits. The fault-to-handoff dispatch
bound is the latching entry's remaining maximum plus StopRequestUs. Each of the listed entries returns within BoundaryUs,
except a stall, which is bounded by its reservation and so by CallbackUs (7.1), so HandoffUs = CallbackUs + BoundaryUs +
StopRequestUs.

Admission. DOS caps its stop at DosStopCapUs, a profile field: from stop_request, or from rdcv_close_admission on a normal
exit, its stop either completes or, at the
cap, fences with `rdcv_contain` and retains, abandoning any wait it has not finished, including a core command time-out.
`rdcv_clock_qualify` refuses a profile unless StopReserveUs >= DetectUs + HandoffUs + DosStopCapUs. It also refuses one
unless B + C + e x (MaxSampleGapUs + StopReserveUs) fits the phase envelope of section 3, where e is the witness's
qualified envelope. A fault latched at most DetectUs after a closing threshold then leaves at least HandoffUs + DosStopCapUs
before the earliest original hard expiry, measured on the witness after a primary loss (7.2). A fault detected with less
than HandoffUs + DosStopCapUs left, possible only outside
the measured delivery bound, runs `rdcv_contain` for the current generation before the handoff. `rdcv_clock_qualify` also refuses a profile unless BoundaryUs plus the largest Inventory IfOffUs is at most SetIfOffUs, ForeignRateUs + IrqLatencyUs is below 1,000, and Irq0Advance is 0 (no word), 1 or 2. It computes RetryUs (7.1) for every
Irq0Advance, the word supplied or not, and refuses a profile with no qualifying k.

### 7.7 Startup and register windows

Before any irreversible operation, prove a bound for the remaining mappings and logging, initial timer registration,
publication and the first dispatch. The time-out is registered after the last irreversible mapping, with expiry excluded
until publication: setup enables neither interrupts nor event processing. A gated callback that fires anyway records that
its handle was consumed, and publication then registers once more if the remaining bound still fits, or refuses.
Publication requires a still-valid handle and a first-dispatch proof taken after the last fallible setup step. Recheck the
complete remaining bound before each irreversible mapping. On failure keep delivery closed, cancel installed delivery, and
return the pool only if no work could have started. An irreversible mapping already made stays as startup residue with no
access from a failed lifetime. The profile carries the measured static maxima MapUs (per window) and ArmSetupUs (timer
registration and publication). Logging inside the startup window goes to port E9h only. A residue window is kept in the
window table and reused by a later lifetime for the same physical range; it is never mapped twice. This is consistent with
record 0035, question 79 (a): no window is made before the check passes.

### 7.8 What DOS owns, and the interface the helper offers it

Moved to rdc-usb-dos record 0010 (sections 4.5 and 20.3), each with what DOS must state and test, as requested in that
repository: the former stop sequence's cancellation, worker unwinding and close, with the ownership of each step and the
release of a caller only after its transfers retire and the last callback returns; the IRQ mask that survives VPICD EOI,
later VMM mask updates and the return to DOS, recorded apart from the PCI fence; the deadline service during close, through
`rdcv_defer_service` and `rdcv_defer_close`; the reservation of the pool's memory at System_Exit when a fence is unverified,
past the return to DOS; the stamps and aggregate bounds of foreign interrupts (VpicdEntryUs, VpicdExitUs, ForeignUs,
IrqArrivals, IrqDepth); ForeignRateUs, the sliding bound on IF-off time outside the helper's exclusions in any 1 ms, which includes VTD's IRQ0 service, VPICD's dispatch around the admitted set's lines, and DOS's handler time outside its IRQ spans, refused rdcv_irq_span_begin calls included; the rule that keeps DMA safe if no helper entry ever runs again; the stop's trigger from
stop_request to an IF-enabled unlocked context and its fallback when that trigger cannot be registered; and DOS's containment when VMM delivers no time-out. The helper performs none of these.
Closing, whether latched by a fault or by `rdcv_close_admission`, closes the helper's own delivery in the same saved-flags
section: running is cleared, the heartbeat time-out, the deadline time-out and a scheduled event are cancelled, and
`rdcv_kick`, `rdcv_wake` and `rdcv_defer_record` only record from then on. `vxd_timer`, `vxd_defer` and `vxd_event` do
nothing while closing, apart from the counted entry and the handoff of 7.6. The fault boundary latches and returns; it no
longer resumes the worker (`drain_worker` leaves it), and the unwind is DOS's through `rdcv_stop_unwind`.
`rdcv_stop_unwind`, `rdcv_stop_pump` and `rdcv_defer_service` take the pump's guard (busy) for their whole call and return
RDCV_ERR_BUSY, running nothing, when the guard is held, so none of them nests in a pump or in another. While closing they
are the only entries that run the worker, a deferred pass or a deadline slot. Work run by a stop entry calls no stop
entry; deadline and deferred draining is done by DOS between `rdcv_stop_unwind` calls, never from inside the worker. Dropping the heartbeat loses no detection:
once closing, the stop entries check the stop window themselves (7.2).

The helper offers three entries for the stop, all with the closing state of section 3 and the stop witness of 7.2:
`rdcv_close_admission(reason)` latches closing as a fault does but with no handoff, so a normal System_Exit enters closing.
It marks the generation's handoff claimed: a later fault in that generation only updates the reason, which DOS's running
stop reads from `rdcv_clock_get_limits`. When the clock is already closing it changes nothing and returns RDCV_OK;
`rdcv_stop_unwind` resumes a parked worker, or runs one pass of an idle worker that rdcv_wake has marked, or the first pass of a worker not yet started that rdcv_wake has marked (which initializes the work stack under the pump's guard and the STOP reservation as a pump's first pass does, after which the worker counts as started), once, under a STOP reservation of StopSegmentUs, and the worker runs until it parks, ends its pass or calls rdcv_work_end. DOS's work_body
runs the stop steps that may wait: DOS queues them, calls rdcv_wake, and drives them with rdcv_stop_unwind and
rdcv_stop_pump, so a normal exit starts RdcuCtlStop on the work stack. Its wait completes on the stop witness, as 7.2 measures waits during the stop:
signalled or cancelled by its event or cancel word as usual, elapsed when the witness's lower bound since the wait's stamp
reaches its minimum, and RDCV_WAIT_FAULT (mapped to cancelled) only when the stop window cannot prove that minimum. A wait
not yet due parks again and rdcv_stop_unwind returns RDCV_ERR_ACTIVE. So a normal exit, which enters closing through
rdcv_close_admission with a healthy clock, lets RdcuCtlStop's halt waits run to their proof, and DOS can report the halt
proved and free the DMA block at 1606h. Finally,
`rdcv_stop_pump(budget_us)` runs one deferred pass and the due deadline slots (rdcv_defer_service's rule) inside STOP
reservations, never nested and never parked. Once closing, `rdcv_pump_until` runs no pass and calls no expire: it gives back the pump's guard and the synchronous
reference taken by `rdcv_sync_begin`, and returns RDCV_ERR_STATE. The cancellation of the synchronous request is DOS's
stop's. DOS drives the inline pump at System_Exit with rdcv_stop_pump.
`rdcv_sync_end` gives back the guard and the synchronous reference without a pass, in any helper state. DOS calls it
when it will not enter rdcv_pump_until, for example after a refused SYNC reservation while live. It then publishes its
own cancellation of the request. Every SYNC reservation of the entry is ended before rdcv_sync_end; while one is still
on the stack rdcv_sync_end returns RDCV_ERR_STATE and gives back nothing. A guard taken by `rdcv_sync_begin` is
therefore always given back, by rdcv_pump_until or by rdcv_sync_end, before the synchronous entry returns.
rdcv_pump_until returns RDCV_ERR_STATE when entered while closing. It returns 0 when closing latches during its passes,
or while live when its SYNC reservation for expire is refused. In both of those cases expire is not called. DOS's
expire records that it ran. When it did not, DOS treats the request as owed cancellation and publishes its own, as
after rdcv_sync_end. After its tail exclusion the synchronous pump polls as 7.1's retry window states. Its next exclusion follows a proved
opportunity within RetryUs of the latest retained end, and within SetIfOffUs + RetryUs of its tail's end when admitted IRQ
spans join the waited span. Its deadline bound is ArmUs + SetIfOffUs + RetryUs + DispatchUs + ProofUs. A window of RetryUs
after the latest retained end with no proof latches a span fault through rdcv_clock_gap. `rdcv_stop` is called after these and only closes the helper's own delivery (its
time-outs and event) in IF-enabled control, returning RDCV_ERR_ACTIVE while a helper callback is active; it does not cancel,
unwind, fence or release.

In this pin a lifetime that has entered closing after a clock fault does not restart USB within the same Windows
session. DOS supplies RecoveryProof as NULL, and rdcv_clock_qualify refuses a recovery. The controllers stay stopped or
retained until Windows exits, and DOS starts them afresh at 1606h under its usual proofs. A new lifetime or a reopened
epoch within the session (section 3, Closed / requalifying) is left to a later record (question 1692).

DOS's VPICD handler raises InterruptDepth, calls `rdcv_irq_span_begin(controller, &r)` before any controller access and
`rdcv_irq_span_end(controller, &r)` after the last, issues EOI and lowers InterruptDepth on every exit path. When begin
refuses, the handler does not touch the controller (its disposition of the line is DOS's). DOS's V86 and protected-mode API
entry is a synchronous entry: `rdcv_sync_begin`, then each direct core call in its own SYNC reservation of at most
CallbackUs, ended before any rdcv_pump_until. The DOS adapter always uses `rdcv_wait_ex` and maps RDCV_WAIT_FAULT to the cancelled result.

The profile's InterruptDepth points at DOS's own VPICD nesting counter: a u32 in DOS's locked data, raised at its
handler's entry before its first helper call and lowered on every exit. The helper only reads it. Interrupts that do
not reach DOS's handler, foreign ones among them, do not raise it, so the helper never takes a zero depth as proof of
IF-enabled task context: it also reads IF, and its contract-lock depth, as 7.2 states.

The private entries in `rdcvtime.h`. "Any" means any context: IF set or clear, any InterruptDepth, a contract lock held or
not.

| Entry | Context | Returns |
|---|---|---|
| `int rdcv_reserve_begin(u32 kind, u32 controller, u32 max_us, RDCV_RESERVATION *r)`; kind SYNC, IRQ or STOP | Any; for STOP only while closing | RDCV_OK, pushed; RDCV_ERR_CLOCK, refused and nothing pushed, the core not to be entered; RDCV_ERR_STATE for a full stack, an unknown kind or a max_us above the applicable cap (CallbackUs; StopSegmentUs for STOP) |
| `int rdcv_close_admission(u32 reason)` | IF-enabled control, no contract lock | RDCV_OK, closing latched and the generation's handoff marked claimed, or nothing changed when already closing; RDCV_ERR_STATE when not armed |
| `int rdcv_stop_unwind(void)` | IF enabled, InterruptDepth zero, no contract lock, not inside a pump, only while closing | RDCV_OK when the worker is idle and unmarked afterwards, or has called rdcv_work_end (a later rdcv_wake does not restart an ended worker while closing); RDCV_ERR_BUSY when the pump's guard is held, nothing run; RDCV_ERR_ACTIVE when it parked or is still marked by rdcv_wake (DOS may call again); RDCV_ERR_CLOCK when the stop window cannot cover StopSegmentUs + BoundaryUs, nothing resumed; RDCV_ERR_STATE when not closing |
| `int rdcv_stop_pump(u32 budget_us)` | As rdcv_stop_unwind | The number of deadline slots run (0 or more), the deferred pass having run, when the stop window covers CallbackUs + BoundaryUs, and the slots already run when a deferred pass that ran is followed by a window that refuses a deadline scan or slot; RDCV_ERR_CLOCK otherwise, and also when budget_us is below CallbackUs + BoundaryUs, nothing run then; RDCV_ERR_BUSY when the pump's guard is held, nothing run; RDCV_ERR_STATE when not closing |
| `int rdcv_sync_end(void)` | The context of its rdcv_sync_begin: IF enabled, InterruptDepth zero, no contract lock | RDCV_OK, guard and reference given back, no pass run; RDCV_ERR_STATE when no synchronous guard is held or a SYNC reservation of the entry is still on the stack, nothing given back |
| `void rdcv_reserve_end(RDCV_RESERVATION *r)` | The context and stack of its begin | Nothing. An overrun or ending a split IRQ span with IF clear latches a span fault. |
| `int rdcv_irq_span_begin(u32 controller, RDCV_RESERVATION *r)`, `void rdcv_irq_span_end(u32 controller, RDCV_RESERVATION *r)` | DOS's VPICD handler, InterruptDepth raised; a reservation of kind IRQ with that controller's IfOffUs | As `rdcv_reserve_begin` and `rdcv_reserve_end` |
| `void rdcv_stall_reserved(u32 us)` | Any, inside a reservation | Nothing; refused at entry as in 7.1 |
| `u32 rdcv_lock_reserved(void)`, `void rdcv_unlock_reserved(u32 flags)` | Any, inside a reservation; never refuses | The saved flags; nothing |
| `void rdcv_defer_record(u32 slot, u32 ms)` | Any | Nothing |
| `int rdcv_defer_service(u32 budget_us)` | IF enabled, InterruptDepth zero, no contract lock, not inside a pump, only while closing | Number of slots run (0 or more); RDCV_ERR_BUSY when the pump's guard is held, nothing run; RDCV_ERR_STATE when not closing; RDCV_ERR_CLOCK when the stop window cannot cover one more run, nothing run then |
| `void rdcv_defer_close(u32 slot)`, declared in `rdcvlib.h` | Any | Nothing, within BoundaryUs |
| `u32 rdcv_contain_generation(void)` | Any | The current generation; 0 before the first arm |
| `int rdcv_contain(u32 generation, u32 *unverified)` | Any | RDCV_OK; RDCV_ERR_FENCE with the mask; RDCV_ERR_STATE for another generation |
| `int rdcv_contain_status(u32 generation, u32 *verified, u32 *unverified)` | Any; touches no device | RDCV_OK; RDCV_ERR_STATE for another generation |
| `void *rdcv_map_stop(u32 phys, u32 len)` | Any, while closing with a STOP reservation on the stack; no VMM call, no log | The window mapped in this lifetime; NULL otherwise |
| `rdcv_clock_stop_window`, `rdcv_clock_stop_stamp`, `rdcv_clock_stop_bounds` | Any, during DOS's stop | RDCV_OK; RDCV_ERR_CLOCK after the stop window (7.2) |
| `rdcv_clock_window`, `rdcv_clock_stamp`, `rdcv_clock_bounds`, `rdcv_clock_span_fault`, `rdcv_clock_opted_in` | Any | As declared now |

DOS supplies ContinuityRead, the profile fields PciAddress, StopRequestUs, DosStopCapUs, VpicdEntryUs, VpicdExitUs,
ForeignUs, IrqArrivals, IrqDepth, StopSegmentUs, ForeignRateUs, Irq0ServiceUs, Irq0Serviced and Irq0Advance, StallSource and WitnessSource (RDCV_SOURCE_TSC on the 3.1x profiles) with StopRead and
StallPiece NULL, and the host fields stop_request and host_size. The guest legs supply TimeoutLateUs, DispatchUs, ContainUs,
MapUs, ArmSetupUs, TscReadUs and EdgeUs.

### 7.9 Controller steps with Bus Master Enable clear

When Bus Master Enable is clear (a helper-run rdcv_contain, or DOS's System_Exit fence first), a controller can fetch
no schedule, ring or context and write no completion. A core step then progresses only if it waits on registers alone.
From the pinned core sources:

| Step | UHCI | OHCI | EHCI | xHCI |
|---|---|---|---|---|
| RdcuCtlStop | Register only: Run/Stop clear, HCHalted read, at most 500 stalls of 100 us and a last read (UhciStop) | Register only: HCFS set to USBRESET and read back, at most 500 stalls of 100 us (OhciStop) | Register only: Run/Stop, PSE and ASE clear, HCHalted read within 50 ms in 100 us stalls (EhciHalt, WaitOp); CONFIGFLAG written | Register only: ports unpowered, interrupts masked, Run/Stop clear and HCHalted read over the rounded 40 ms path of the bound below (XHCI_HALT_TIMEOUT_MS is 32 ms); no command ring use (XhciCtlStop, XhciStopController, xhciQuiesceBounded) |
| RdcuCtlStop, Windows xHCI WDM host | | | | In the host's stop and release (`StopWaits`), only GONE cancels sleeps. STOPPING preserves the ordinary halt sleeps. On surprise removal a decoding controller that never halts adds at most 30 ms of 100 us stalls after the 500 polls spaced by 20 us stalls. An all-ones first read skips the halt wait. The marker is clear after stop, and a later suspend under GONE adds no 100 us pieces. |
| RdcuXferCancel, cancel word set (DOS's stop) | No hardware part and no wait: returns RDCU_E_CANCELLED at once, no drain; marked transfers end at RdcuCtlStop and RdcuCtlRelease (HwPart, CancelWork, rdcudev.c) | As UHCI | As UHCI | Record 0095's rule; not traced here |
| RdcuXferCancel, cancel word clear, bit clear | No DMA wait: QH terminated, 2 ms wait, TDs inactive (UhciCancel); transfers end ABORTED in software; the callbacks need a deferred run (rdcv_stop_pump while closing) | No DMA wait: ED skipped, 2 ms wait, done-queue poll at most 10 ms by OsTimeMs; TDs not returned keep their ED as a zombie, never freed while DmaKept (OhciCancel, EdWaitBack, ZombieReap) | No DMA wait: periodic 2 ms; async doorbell at most 20 ms by OsTimeMs, ended by IAA or HCHalted; neither, and the transfers are held as kept (QhUnlink, AsyncWaitAdvance, QhKeep) | Command ring: ends by the command time-out with RDCU_E_IO and no drain (record 0095) |
| RdcuXferCancel after a proved halt | No wait on the controller. With the cancel word set: RDCU_E_CANCELLED at once, as above. Clear: the marked transfers end ABORTED in software, and their callbacks need a deferred run (rdcv_stop_pump), so it is made before RdcuCtlClose | As UHCI | As UHCI | As UHCI (the stop completes transfers after the quiesce) |
| RdcuCtlClose | Never waits (contract) | Never waits | Never waits | Never waits (xhciAdaptCtlClose) |
| RdcuCtlRelease | Never waits (contract); frees DMA memory only when safe | As UHCI | As UHCI | As UHCI |
| RdcuCtlBiosReturn | Not called by the qualified VxD: a stall of up to 100 ms in one segment (record 0043), above any StopSegmentUs | As UHCI, up to 100 ms | Not called: up to 250 ms | Not called: up to 2,000 ms (HCRST 1,000 ms plus CNR 1,000 ms) |

Under DOS's stop the cancel word is set, so RdcuXferCancel returns RDCU_E_CANCELLED at once on UHCI, OHCI and EHCI.
Their marked transfers are retired or told kept by RdcuCtlStop and RdcuCtlRelease, and DOS frees no caller storage on
that result (rdcuhost.h, RdcuXferCancel). With the cancel word clear and the bit clear, the three cancels are bounded
and wait on time and registers only; transfers ended ABORTED need a deferred run for their callbacks, which
rdcv_stop_pump gives while closing. On xHCI, DOS does not issue RdcuXferCancel with the bit clear, since its command
ring cannot run. A controller whose stop is not proved is retained. A halt proved with the bit clear is a halt: the
controller masters nothing either way, and the core keeps any memory it cannot prove released.
RdcuCtlBiosReturn is not called by the qualified VxD. The hand-back to firmware is made by the DOS driver after 1606h,
in real mode, under its own proofs.
The stop's static bounds, each as stall time before the stall source's overhead: UHCI and OHCI at most 50.1 ms, EHCI
at most 50 ms + ClockResolutionMs + 100 us, and xHCI at most 40 ms of stall time for the halt: 500 stalls of 20 us, then XHCI_HALT_TIMEOUT_MS less 10 ms rounded up to three 10 ms waits, each made whole in 100 us stalls when the stop's cancel word ends it (HcdSvcWaitMs, as HsSleepWholeOn). Add 500 + 3 register reads and the port pass of xhciUnpowerPorts.
For each path, S0 includes all stall piece maxima and bookkeeping. Apply the 7.1 StopSegmentUs formula to S0,
charging RetryUs for 1 + ceil(n / floor((SetIfOffUs - EdgeUs) / (m + EdgeUs))) waits for each stall call of
n pieces with maximum m per piece. DosStopCapUs includes the resulting stop budgets.
The whole-stall fallback belongs to this path alone: HcdSvcWaitMs makes a cancelled sleep whole only inside the halt wait of RdcuCtlStop's quiesce (xhciQuiesceBounded at XHCI_HALT_TIMEOUT_MS, under XhciStopController). The quiesce marks the extension for the duration of its first halt wait only when its caller is XhciCtlStop's XhciStopController (a flag set and cleared around that wait, a permitted adaptation of xhci_init.c recorded with its reason). HcdSvcWaitMs makes a cancelled sleep whole only while that mark is set. The start-failure and suspend calls of the same functions keep the earlier rule. Every other caller keeps the earlier rule, among them the settling of a reset left running (xhciCtlRecoverSettle), the port and power delays of XhciDelayMs, the port pass of xhciUnpowerPorts and the register waits of start and reset: under a cancel word its sleep returns cancelled at once, never parks and stalls nothing, and the caller reads the register state as it stands. Loops bounded by OsTimeMs (EhciHalt's WaitOp, WaitOpSleep, EdWaitBack) end at most
ClockResolutionMs + one step after their nominal bound, because ClockMs differences err by less than one resolution
step (rdcuhost.h, RdcuSvcClockMs). UHCI's and OHCI's halt loops count stalls and are as stated.
