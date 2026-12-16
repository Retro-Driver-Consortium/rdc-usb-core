# 0109 - Host tests for interrupt source quiesce

On the build host, MSVC 6.0 and Open Watcom 2 each passed 21111 UHCI,
480 OHCI and 1689 EHCI checks in the targeted rebuild. The fake host
recorded synchronization calls, callback depth and PCI access counts.
The models recorded mask writes and read-backs inside synchronization
with the controller lock held.

- All three live stops masked the register source before the halt.
  UHCI closed PIRQ before the USBINTR write. A stop entered with
  Running already clear still masked a live EHCI source left by a
  proven halt.
- After the deferred poll failed on UHCI HSE, OHCI UE or EHCI HSE,
  explicit NONE proved the mask. Separate runs stopped each failed
  controller without a preceding NONE and proved the mask there.
  The EHCI model held USBINTR enabled through the poll's initial
  mask to exercise the in-stop mask.
- A suspend entered with a live EHCI source and pending HSE failed.
  The suspend's internal stop masked USBINTR under exclusion without
  a preceding host NONE. A separate resume failed after USBINTR was
  restored and its stop also masked the source. A kept suspend with
  a mask owed answered busy from NONE without register access.
- The real UHCI start entry enabled PIRQ and read a single all-ones
  USBSTS at ON. It attempted PCI_OFF and the register half before
  the failed-start return. When the first unwind's PCI service was
  refused, the direct-stop path retried. A persistent refusal left
  an owed mask and logged the failure, while the direct stop proved
  the halt. OHCI and EHCI each retried an ON and first OFF that read
  all ones, before the failed-start disconnect and release.
- A UHCI PCI service error, a full-count write that did not take
  effect, an actual RDCU_E_SHORT write, and failed and short LEGSUP
  reads were exercised separately. Failed or short reads became
  all ones at the core. The register half still ran, removal was
  not marked, and the owed mask was retried. The short-count and
  unreadable proofs were exercised for PCI_ON and PCI_OFF. An
  uncounted write succeeded after valid read-back in each direction
  and failed when the bit did not match the requested mask.
- UHCI claimed a fatal cause after the publication callback and before
  the register enable. With PCI_OFF refused it acknowledged HSE and
  left the maskable cause pending. The poll failed on the latched HSE.
  It still acknowledged HCPE after halt. Persistent NONE failure
  left the handler connected in the test sequence. After a verified
  stopped retry it declined without touching USBSTS, and the host
  sequence disconnected before close and release.
- A refused UHCI takeover write with firmware PIRQ set left a mask
  owed at polled start. NONE and stop alone each settled it on
  separate runs. A valid PIRQ-clear takeover read-back, including
  after a refused write, retained the no-PCI-at-stop fast path.
- A transient all-ones EHCI status at OFF skipped the mask write and
  left the controller present. A later NONE proved the mask.
  Injecting the same fault in the stop left its halt proof intact
  and allowed a stopped NONE to finish the mask. A fully inaccessible
  OHCI window answered FAILED on NONE without a register write.
  Its independent stop could not prove halt and kept DMA. An
  explicitly gone UHCI stop and NONE made no PCI or register access.
- Each core checked its enable register under exclusion. An ignored
  mask write left an obligation on all three. EHCI also saw an
  all-ones enable read-back after issuing the mask write. OHCI and
  EHCI acknowledged still-enabled causes until a successful retry.
  After proof, OHCI left a pending done cause for the poll.
- The DOS-shaped UHCI sequence started LINE, moved to NONE, stopped,
  closed and released, then returned the controller to firmware.
  The saved firmware LEGSUP bit 13 was restored. EHCI stop before
  start left the register window untouched.

## Altered copies

Each change below failed the corresponding assertions on both build
compilers. The commands and individual assertions are in the run log.

| Change to the copy | Assertions exercised |
|---|---|
| Skip enable unwind on NODEV | UHCI did not complete the retry after the transient ON fault and refused unwind |
| Omit the failed-start retry in each core | UHCI, OHCI and EHCI left the failed-start mask unproven |
| Publish UHCI decline on partial OFF | HSE was left unclaimed during a refused PCI mask |
| Gate interrupt dispatch on Running | UHCI left HCPE unclaimed with a still-connected halted source |
| Accept a short write or trust full-count success | The actual short count and false full-count reports were accepted |
| Accept an unreadable PCI proof | Failed and short LEGSUP reads were accepted at OFF and ON |
| Reject uncounted writes or accept them without verification | Valid read-backs were rejected or a still-set PIRQ was accepted |
| Mark removal at OFF or map its transient NODEV to GONE | The EHCI transient NONE and halt cases failed and the fully inaccessible OHCI case changed disposition |
| Write OHCI's mask after all-ones status | The inaccessible mask touched the register window |
| Forget the takeover's mask obligation or distrust a valid clear read-back | Polled UHCI skipped the owed PCI mask or lost the proven-clear fast path |
| Publish UHCI's claim window outside exclusion | PCI_ON lacked the completed publication callback |
| Bypass each core's enable read-back decision | UHCI, OHCI and EHCI accepted unproven masks and OHCI and EHCI stopped claiming outstanding causes |
| Refuse NONE after poll failure or skip the stop mask after failure | OHCI and EHCI lost the poll-failure mask and EHCI lost the suspend-failure mask |
| Gate the stop mask on Running | EHCI stopped with USBINTR still enabled |
| Omit the saved PIRQ bit from firmware hand-back | The DOS-shaped path returned to firmware with PIRQ clear |

## Mask retries and shared-line claims

The UHCI, OHCI and EHCI host suites passed 21144, 495 and 1697 checks
respectively under both MSVC 6 and Open Watcom.

- A present UHCI's transient all-ones LINE restore answered
  RDCU_E_FAILED when PCI refused the unwind. The still-connected
  handler acknowledged HSE. A later NONE proved the mask.
- A successful LINE restore ended the first reported mask obligation.
  A later persistent PCI refusal at UHCI stop left a proven halt and
  a new owed mask. The final NONE retried the PCI write and still reported
  failure. The core logged the mask once across both calls, and
  close and release made no synchronization call after disconnect.
  A persistent failed start made three retries after the initial
  unwind and logged once before disconnect.
- With PCI refusal and an ignored USBINTR write, UHCI claimed and
  acknowledged pending USBINT. It did the same when an all-ones
  USBSTS prevented the mask write. A verified retry in each case
  published decline without another USBSTS read by the handler.
- EHCI declined a shared-line interrupt with only disabled HSE
  pending, then acknowledged a pending enabled USBINT alone. OHCI
  declined when either WDH's enable or MIE was missing. The deferred
  done walk acknowledged WDH without re-enabling it.

Altered copies failed the matching assertions under both compilers
when they repeated the mask log, suppressed logging after a successful
LINE restore, discarded the obligation at stop,
shortened the failed-start retry, classified a transient ON miss as
gone, cleared UHCI claim eligibility before register proof, ignored
EHCI or OHCI cause enables, ignored OHCI MIE, or reopened OHCI WDH
while a mask remained owed.

These readings used host register models.

## UHCI poll after PIRQ mask proof

The UHCI host suite passed 21162 checks under both MSVC 6 and Open
Watcom. The register model proved PIRQ clear while ignoring the
USBINTR mask write. A shared-line interrupt entry declined without
reading USBSTS with either USBINT or HSE pending. The next deferred
pass acknowledged each cause and failed the controller on HSE. The
USBINTR mask remained owed until another NONE proved it.

Both compilers reported the expected failures on altered copies.
Restoring the old ISR gate failed the shared-line assertion in both
cases. Restoring either old poll condition failed the acknowledgement
assertion for its respective cause. The restored copy passed.

QEMU's PIIX UHCI model does not gate INTx on LEGSUP bit 13. Its
[hcd-uhci.c IRQ update](https://qemu.googlesource.com/qemu/+/35d71fd9cea66b0c66d94b9e29bfb85781ad6e7f/hw/usb/hcd-uhci.c#294)
sets the line from the operational status and enables. PIRQ mask
proof has host-model readings only, with no emulator reading.

## Takeover, failure and release

The MSVC 6 and Open Watcom host runs each passed 21193 UHCI, 511 OHCI
and 1722 EHCI checks. They used the controller register models.

- UHCI polled starts with a refused write, a one-byte write or an
  all-ones LEGSUP read-back claimed and acknowledged HSE. A verified
  NONE or stop then caused the handler to decline without a USBSTS
  read. A live UHCI fault poll masked USBINTR under interrupt
  exclusion with the controller lock held. The handler then declined
  a pending USBINT on a shared line and still acknowledged HCPE.
- For each core a proven halt left a mask owed. After close and
  release, NONE reported busy without register access or interrupt
  synchronization. UHCI also made no PCI write.
- OHCI acknowledged OwnershipChange when a partial OFF left it and
  MIE enabled. OwnershipChange alone still prevented proof when MIE
  was clear. EHCI separately claimed PCD, FLR and IAA after read-back
  showed the corresponding enable, and left the disabled causes
  pending. An ISR-acknowledged IAA completed the unlink wait even
  when the partial mask was read after the doorbell was rung. A stale
  IAA with no new doorbell answer did not complete it. A reserved
  USBINTR bit alone did not prevent EHCI mask proof.

## Work watchdog, release and retained resume

The contract register fakes for UHCI, OHCI and EHCI run the watchdog
through the controller work entry. They exercise a storm across
both the clock and claim count wrap, a fresh pending cause left by
live polling, two looks and a wake at 199 ms, a completed stale move
and deferred acknowledgement, rising claims, cancellation and explicit
NONE. The interrupt fake can insert a claim after the look and before
the OFF callback. UHCI also checks that the first watchdog mask write
runs with PIRQ still live and that a refusal of PCI OFF leaves the
fatal gate and the mask owed until explicit NONE.

The release cases remove the halt proof or leave a private schedule
nonempty after a proven stop. They check retained DMA and detached hubs,
the single keep notice and refusal of a later start. An ordinary
release returns the hub and its DMA. The retained EHCI resume case
raises a cause at USBINTR restore and claims it after the interrupt
exclusion callback, before the work sleep marks are cleared.

Both MSVC 6.0 and Open Watcom 2 passed the three targeted controller
suites. Isolated altered copies failed on a missing work call, claim
increment or delivery notice, ignored cancellation, early stale
thresholds, a notice from explicit NONE, broken clock wrap, a missing
claim veto, PCI-first watchdog order, early hub reap, either skipped
release check and either missing half of the synchronized resume.

## Storm and silent-line decisions, cancellation and release ordering

On the build host, targeted rebuilds with MSVC 6.0 and Open Watcom 2
each passed 61265 UHCI, 40596 OHCI and 41791 EHCI checks. These
readings used host register models.

- All three cores moved to polling after 20001 claims in 100 ms
  across clock and counter wrap, with another real claim immediately
  before excluded OFF. Exactly 20000 claims in 100 ms kept delivery
  live. A claim at the same OFF boundary after silent-line looks
  vetoed the move and left every mask untouched.
- On all three, cancellation after work entry prevented the pending
  look, and cancellation after the pending look prevented register
  OFF. Explicit NONE still proved the mask with cancellation set.
  On UHCI, cancellation after register OFF left PIRQ enabled, the
  fatal claim gate open and the PCI mask owed in Armed. Stop proved
  the remaining mask with cancellation still set.
- On OHCI, the deferred poll left a fresh WDH pending, then aged it
  for 36 ms and acknowledged it. Each of three work looks saw clear
  status and no claims. PollTook supplied the sole stale evidence
  and the third look moved to polling.
- At ordinary release, each controller's first private DMA free
  observed RdcuSvcKeptDone already delivered. A release refusal
  still delivered the kept-transfer end notice and retained DMA
  and detached state with one DMA keep notice.
- An enumerated UHCI model device used a hub status transfer on a
  real interrupt pipe referenced by the periodic schedule. Stop
  detached the hub and queued its status completion. The usual
  deferred pass between stop and close ran the completion and
  reaped the hub after a proven halt. With the halt unproven, it
  ran the completion and kept the hub still named by the schedule.
  Release then retained that hub and the live DMA.

Altered copies failed the matching assertions with both compilers
when they applied the silent-line veto to storms, omitted the
silent-line veto, omitted a cancellation check, let cancellation
block explicit NONE or stop, delayed the kept-transfer end notice
past private DMA free, skipped it on refusal, reaped before the
release proof, treated the storm threshold as inclusive, ignored
PollTook, skipped deferred hub reaping or reaped a kept hub during
the deferred drain. The restored copy passed the three suites with
both compilers.

## Combined watchdog, takeover and EHCI unlink

Targeted MSVC 6 and Open Watcom rebuilds each passed 61336 UHCI,
40619 OHCI and 41837 EHCI checks using the contract register models.

- UHCI continued a polled start without a handler after three refused
  LEGSUP writes and emitted one controller-specific takeover log.
  Armed and LineOpen stayed set. Stop retried the PCI mask, and NONE
  settled it when PCI access returned. A transient refusal cleared
  during takeover. An all-ones USBINTR read in the failure poll
  preserved transaction claims until a later verified mask.
- EHCI observed an ISR-consumed IAA, including when a partial OFF
  enabled IAA during the wait and when the ISR ran at the deadline.
  The fake checked latch publication at the ISR's status write.
  Stale USBSTS and a stale latch alone each failed to prove a fresh
  doorbell. The late reply from a timed-out unlink remains an
  [open issue](../issues/01-ehci-late-iaa-after-timed-out-unlink.md).
- The EHCI and OHCI pending looks followed their enabled claim sets.
  The work watchdog skipped a closed controller. The integrated
  suites also exercised retained resume, release refusal and NONE
  after release.

Altered copies failed the matching EHCI assertion with both compilers
when ISR publication moved after acknowledgement, the final deadline
look was skipped, or the stale latch was left set at the ring. The
restored copy passed with both compilers. Earlier altered MSVC 6
copies also caught a single takeover attempt, an ignored failure-mask
read-back, the old EHCI and OHCI pending masks, and missing close
checks for NONE and the watchdog.

## Held release completions, partial fallback and the suspend mask

MSVC 6.0 and Open Watcom 2 each passed 61337 UHCI and 41862 EHCI
checks in the host register models.

- An EHCI hub's core-owned status transfer was held by QhKeep. The
  fixture reserved it for the release-time halt proof after a proven
  stop. Its completion ran in release work context while the detached
  hub and its device page were still live. The next start and deferred
  run found no old completion.
- On UHCI the stale watchdog proved USBINTR off and the PCI write
  failed. It recorded the fallback, notified the host once and logged
  one controller-specific PCI failure. The fatal-only gate stayed open
  and stop settled the owed PIRQ without another notice.
- At the interrupt-exclusion boundary of an EHCI suspend, the line
  handler claimed a pending USBINT before the kept mark. The fake
  observed the USBINTR mask and its read-back inside exclusion. A mask
  that stayed enabled caused suspend to stop without marking kept sleep.

Each altered copy failed with both compilers. Dropping the second
release drain left the hub completion queued, requiring PCI proof
suppressed the fallback notice, moving the kept mark before the mask
blocked the interrupt claim, and skipping read-back let an unproven
mask reach kept sleep. The restored copy passed both suites.

## Initial PCI Command Interrupt Disable readings

With RDCU_CAP_INTX_OWNED, the UHCI, OHCI and EHCI host models exercise
implemented and reserved Command bit 10. They show LINE clearing a bit
left set, quiesce setting it with read-back, and release restoring the
start sample or the given firmware value. The UHCI hand-back restores
Command bits 0-2 and 10 and the saved PIRQ enable, preserving the other
Command bits. Repeated NONE after a LINE stop attempts a fresh Command
proof. A proven polled takeover makes no high-byte write through
stop, release and hand-back. EHCI retains the Command gate through
suspend and resume; LINE after D0 reopens it.

With the second gate verified, the UHCI handler declines while LEGSUP
remains owed and the OHCI and EHCI handlers decline pending causes with
their register masks still owed. Their polls take those causes. The EHCI
watchdog tells the host after independent containment. The UHCI cases
show containment during a polled takeover, a failed LINE restore while
a source mask is still owed, and a release that retains the gate until
BIOS return can prove reopening it is safe.

A reserved bit reading zero leaves the original mask proof sufficient.
The LINE enable rejects a clear with the wrong read-back and the EHCI
failed-start unwind handles BUSY and TIMEOUT from the Command write.
A Command write failure leaves the legacy and register proofs deciding
NONE. MESSAGE switch-on leaves Command alone, and bit 10 gives no
containment proof for an owed MESSAGE register mask. The UHCI fake
checks the failed proof in the log for a reserved bit or refused write
and checks the once-per-mask limit over retries.

Without the grant, the fake PCI service counts attempted writes that
touch the high Command byte, including refused writes. The UHCI
lifecycle checks zero through LINE start, NONE, reopening, stop,
release and firmware hand-back. Its failed start and owed polled
takeover also leave the high byte alone. A refused LEGSUP mask leaves
NONE failed while the handler can still claim fatal causes. In OHCI
and EHCI, an unproven register mask still fails NONE and the handler
claims an enabled pending cause. On EHCI it also prevents the watchdog
notice. These cases leave a host-set bit unchanged.

The ported MSVC 6 controller suites passed 61422 UHCI, 40634 OHCI
and 41898 EHCI checks. The granted UHCI polled takeover made all
three LEGSUP attempts before setting Command and logged containment
once. The UHCI watchdog closed both claim gates, published one notice
and kept PIRQ owed when LEGSUP failed after register OFF. With the
grant clear, the original fallback notice and fatal-only gate
remained. The EHCI release completion observed the gate still masked,
and release restored it after the completion drained. A retained
suspend from LINE proved USBINTR masked and preserved an open
Command gate through resume.

In the original slice's altered copies built with MSVC 6, the matching assertions failed
when LINE skipped the clear or ignored its read-back, stop skipped the
set, release or BIOS return omitted bit 10 restoration, BIOS return
omitted the low Command bits, release ignored the given firmware value,
a reserved bit prevented success, Command proof did not suffice,
LINE reopened an owed source, the watchdog skipped PCI after a register
mask failure, or the UHCI handler kept claiming. The matching assertions
also failed when a refused Command write counted as proof, release
reopened an owed source, MESSAGE cleared the bit, or polled takeover
skipped Command. The restored copy passed.

On the ported code, all 28 slice variants again failed the matching
assertion with MSVC 6. Five more variants failed when a committed
register mask no longer published fallback with PIRQ owed, the
watchdog skipped Command after a refused LEGSUP write, release
restored Command before draining the held hub completion, a reserved
bit reading zero counted as containment, or retained LINE suspend
wrote Command. The baseline and restored copies passed all three
controller suites.


## PCI Command restore across starts and hand-back

The host suites model a PCI function whose Command bit 10 reads back
set but whose interrupt reaches the handler anyway. In these earlier
cases NONE accepted Command proof with an owed source mask. UHCI
claimed fatal causes after a USBINTR-only proof and claimed a
transaction with both source masks owed. OHCI claimed enabled
OwnershipChange. EHCI claimed enabled USBINT after the watchdog
reported polled delivery. The UHCI polled takeover also claimed
fatal status while PIRQ proof was owed.

The same UHCI controller goes through two starts and releases. Its
first release leaves bit 10 set because PIRQ is owed. The second
release, with both source masks proven, restores the original clear
bit. OHCI restores a saved set bit on hand-back with the source mask
owed. The already-routed and retrying OHCI paths restore bit 10
while leaving the operational registers to firmware, apart from
reissuing the outstanding ownership request on retry. EHCI restores
bit 10 both after OS Owned is already clear and when handing back
with BIOS Owned set. The UHCI and OHCI granted hand-back traces
write decode and bus mastering before bit 10.

With the grant clear, each controller's Command trace matches the
pre-grant source in the MSVC 6.0 host suites. Start writes a pair of
words at offset 4, clearing then setting bus mastering. Stop and
release make no Command write on this ordinary path. The successful
firmware return writes the restored Command word at offset 4. The
UHCI and EHCI reset-failure paths write the original bus-master-clear
word at offset 4. Other Command bits, including a host-set bit 10,
are preserved. UHCI and OHCI log refused bus-master writes.


The altered MSVC 6.0 copies each failed the corresponding assertion
when start discarded the outstanding restore, when Command proof
closed a claim gate, when an owed source blocked a saved set bit,
or when the OHCI and EHCI early hand-back paths skipped restoration.
Byte writes in the legacy path, reversing the granted hand-back
write order, and ignoring bus-master write failures also failed the
matching assertions. The restored copy passed 61442 UHCI, 40659 OHCI
and 41912 EHCI checks.

## Source proof and fatal acknowledgement ownership

MSVC 6.0 host models kept USBINTR enabled while PCI Command bit 10
latched. NONE reported failure and left claims eligible. The UHCI log
recorded the applied bit and owed source mask, and the UHCI and EHCI
handlers acknowledged USBINT. EHCI's watchdog gave no polled notice
in that state. The UHCI watchdog still gave a notice on committed
USBINTR OFF with PIRQ owed.

The fakes inserted a real core ISR after the UHCI HSE or OHCI UE
status snapshot while the respective fatal claim gate was open.
Each counted one acknowledgement and one failure log over two
deferred passes. Companion runs without the ISR exercised the
poll's excluded read and acknowledgement.

A polled OHCI start imported a firmware Command with bit 10 set.
Release left the clear hardware bit alone. The owed hand-back,
with firmware already routed, set the bit with one high-byte
write and no operational register writes. The UHCI timeout cases
kept the original BME-clear word and offered nothing. A refused,
short or unverified uncounted write gave the diagnostic. A verified
uncounted write succeeded without it.

Altered copies each failed the matching assertion when Command-only
proof returned success from NONE or published a watchdog notice,
when either poll acknowledged a stale fatal snapshot, when
hand-back skipped the supplied Command from a polled run, or
when UHCI reset timeout ignored the BME write result. The restored
MSVC 6.0 copies passed 61476 UHCI, 40678 OHCI and 41913 EHCI checks.

## Delivery before start

The MSVC 6.0 host suites created a UHCI, OHCI and EHCI controller
and requested NONE before start. Each returned RDCU_E_BUSY with no
register access, PCI access or interrupt synchronization. EHCI also
accepted NONE after the internal stop on suspend failure, as it did
after the internal stop on resume failure.

Removing the not-started guard from a scratch copy failed the new
BUSY assertion on each core. Restoring the copy passed 61478 UHCI,
40680 OHCI and 41916 EHCI checks.
