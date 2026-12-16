# 0109 - Interrupt source quiesce before the controller halt

## 1. Problem

A halted EHCI can still assert a pending enabled cause (EHCI 1.0,
sections 2.3.2 and 2.3.3). UHCI fatal causes bypass USBINTR and can
assert INTx while PCI LEGSUP bit 13 permits PIRQ (UHCI 1.1, sections
4.2.2, 4.2.3 and 5.2.1). A failed poll or an EHCI resume failure
can reach the stop with part of the source still open.

## 2. R1 - Quiesce before halt

Contract 0.41 puts the mask in step 2 of the common stop, before
the core halts. This also covers the stops inside EHCI suspend and
resume failure. The stop still answers whether the halt was proven.
The host keeps interrupt exclusion available until it disconnects
the handler. An explicitly gone controller takes the existing fence
path without accessing its registers or LEGSUP. A single all-ones
status at OFF skips the register write for that attempt and leaves the
mask owed. Quiesce makes no removal or DMA retention decision. A
later mask attempt checks accessibility again, and the core stop
checks the halt independently. A window that remains unreadable
cannot prove the halt. If an EHCI resume fails its PCI hand-off, the
operational window stays closed to the mask and halt (record 0086).

The PCI step runs in work context without the controller lock.
UHCI closes PIRQ first, so a successfully closed line cannot assert
through its fatal causes while the register step publishes decline.
This reverses the disable order in record 0049, section 5.2, and
record 0052. The register step takes the controller lock and runs
inside interrupt exclusion. The started marks guard the register
windows. The halt's redundant UHCI and OHCI register writes remain.

## 3. R2 - Verify the mask

Armed records an interrupt mask owed. The common start clears it
before entering the core's startup. UHCI writes LEGSUP and reads back
bit 13 up to three times without sleeping between attempts. A valid
read showing PIRQ clear preserves the polled stop's no-PCI fast path. An unreadable or set bit leaves
Armed set and publishes the fatal claim gate under interrupt exclusion
before the controller starts running, even for a polled start. The poll can
still handle a fatal cause itself in polled mode. The switch also sets
Armed before touching PCI or enabling register causes. UHCI always reads back its PCI write, including when
the host answers RDCU_E_PCI_UNCOUNTED. A failed or short counted
write, a wrong bit, or an all-ones read gives USB_ERR_IO. The register
half still runs while the controller is marked present.

The register step reads back the enable register under exclusion to
complete the write and verify the mask. UHCI requires USBINTR zero.
EHCI checks USBINTR bits 5:0. OHCI checks INTENABLE's MIE and cause
bits 6:0 and 30 (UHCI 1.1, section 4.2.3; EHCI 1.0, section 2.3.3;
OpenHCI 1.0a, sections 7.1.4 and 7.1.5). A mismatch or an all-ones read leaves Armed set,
as does an all-ones status before the write. The quiesce logs the
first failure of each outstanding mask with the controller name and
PCI address, and clears Armed only after both halves succeed.

A move to NONE accepts failed or stopped present controllers and
returns RDCU_E_FAILED when a source mask is unproven. An all-ones OFF
reading alone does not give RDCU_E_GONE. Without the Command ownership grant, a present controller with no
owed source mask needs no further PCI writes for NONE. A kept suspend still answers busy when a
mask is owed to avoid accessing the suspended window. Stop can mask
after clearing the sleep marks. A running present controller gets a
poll kick after a mask attempt. After RdcuCtlClose, including after
RdcuCtlRelease, a present controller answers RDCU_E_BUSY to NONE
without touching either window or changing the mask obligation. A
present, not-started controller (created and never started, or
released) also answers RDCU_E_BUSY without register or PCI access
or interrupt exclusion. The explicit move distinguishes this state
from a stopped controller by the kept start, including one stopped
internally after an EHCI suspend or resume failure. The final mask
retry must precede disconnect. Enable and watchdog moves still
require a usable controller. An all-ones register read at ON is an
enable failure on a present controller. Delivery reserves GONE for a
controller marked removed or retired and keeps any failed unwind owed.

## 4. R3 - Decline after proof

Before PCI_ON, UHCI publishes LineOpen in an interrupt-excluded
callback with the controller lock held so the poll's claim ownership
cannot change across its status read and write. The host makes stores in the
callback visible to every interrupt entry starting after the service
returns. This lets the handler service fatal causes before USBINTR
is enabled. An OFF attempt clears UseIrq only when USBINTR reads
zero and LineOpen only when PCI_OFF proved PIRQ clear. Both changes
are published under interrupt exclusion. While PIRQ is open or
unproven, the handler uses UseIrq to select all supported causes or
fatal causes alone. Once PIRQ is proven clear, the handler declines
without reading USBSTS, and the poll acknowledges pending causes
even if USBINTR verification is still owed. The Command proof never
changes the handler's claim gates. Some PCI functions latch bit 10
without gating INTx, so a connected handler remains eligible for the
causes allowed by the last register and LEGSUP proofs.

The UHCI failure poll masks USBINTR and publishes the fatal-only mode
in the same exclusion callback once the register mask is verified.
It calls with only the controller lock held. The PCI proof stays owed.
While LineOpen, the poll takes the ISR's fatal latches and acknowledges
a fatal status of its own only after re-reading USBSTS under interrupt
exclusion. With LineOpen clear the poll owns all pending causes.
OHCI likewise re-reads and acknowledges UE under exclusion when the
non-live poll sees it. Both steps run from deferred context with the
controller lock held and neither the poll nor staging lock held.
OHCI's ISR still masks WDH and the done walk acknowledges it after
consuming the queue.

EHCI saves the defined enables from the last valid OFF read-back for
its ISR. The normal live handler still claims USBINT, USBERRINT and
HSE. A failed OFF can leave other causes enabled, including IAA. The
ISR publishes an atomic latch before acknowledging an enabled IAA,
so an unlink wait reading cleared USBSTS can still see the answer.
The wait observes both sources again after the deadline and rejects an
all-ones status read. The worker
clears stale IAA and the latch before each ring, under interrupt
exclusion when the ISR can acknowledge IAA (EHCI 1.0, section 4.8.2).
The wait also checks the latch if a partial OFF reveals the IAA enable
after the doorbell. OHCI requires MIE as well as a pending enabled
cause, and includes OwnershipChange when a partial OFF leaves it enabled. An inaccessible read-back cannot prove
the mask. OHCI's deferred done walk re-enables WDH only while
delivery is live. After a verified mask the handlers decline and leave pending
causes for the poll. A connected handler can still acknowledge owed
causes after halt, without kicking a stopped controller.

Known limit: [EHCI late IAA after a timed-out unlink](../issues/01-ehci-late-iaa-after-timed-out-unlink.md).

## 5. Host pairing

Enable failure unwinds both halves before returning, except a mode
refusal that wrote nothing or a controller already marked gone. In
particular, an all-ones register read at ON still allows an attempt
at PCI_OFF. Before the direct core stop in a failed start the core
retries an owed mask. UHCI makes up to three retry attempts, stopping
early on proof or removal. Delivery is outside the failed-start
handshake because it could call interrupt synchronization after the
failed start returns. The host follows the failed-start disconnect
and drain sequence.

For explicit NONE on a present controller, keep the handler
connected after RDCU_E_FAILED unless teardown requires disconnect.
Every subsequent NONE and the stop retry an owed mask. The stop
result reports halt proof. The power entries use the same rules if
they stop the controller. PCI services can wait in work context.
Delivery takes no sleep of its own.

rdcuehci uses KeSynchronizeExecution on the interrupt object's lock.
Its watchdog retains the handler on FAILED or BUSY. This record
asks rdcuehci to keep the handler through present teardown and
attempt the final NONE after stop and before close, even without an
interrupt object. When one is present, NONE precedes disconnect.
rdc-usb-dos serializes execution and calls the synchronization
callback directly. In ordinary hand-back it gives up the line before
the core stop. It masks an exclusive line at the PIC and attempts
PCI Command Interrupt Disable for admitted functions on a shared
line. Its NONE after line start and before stop does not change the
firmware's saved LEGSUP for BIOS return. The xHCI adapter has its own
interrupt and stop paths.

### Consumer impact of the work watchdog

For UHCI, OHCI and EHCI on this core, its work watchdog is the single
authority for runtime fallback. Any host detector retained for observation leaves
the runtime move to the core. An
unconditional RdcuCtlDelivery(NONE) from a host detector can mask the
source after a fresh claim because the core offers no conditional
host move. rdcuehci consumes the core's polled notice and retires the
host's line participation only after NONE proves all source masks. Explicit NONE
still serves host policy and teardown.

## Ownership of the Interrupt Disable bit

PCI Local Bus 2.3, section 6.2.2, defines Command bit 10 as the
function's INTx disable. RDCU_CAP_INTX_OWNED gives the UHCI, OHCI
and EHCI cores ownership of bit 10. The host never writes that bit
while the controller is created and preserves it as read during its
own PCI header repair. Without the grant these cores leave bit 10
alone throughout the lifecycle and use the slice 2 source proofs.
xHCI ignores the grant.

With the grant, switch-on reads and clears bit 10 with read-back before
register ON for LINE. UHCI first publishes its claim gate and sets
PIRQ. MESSAGE skips the Command step at switch-on. Bit 10 masks
INTx during quiesce but is no proof of MSI containment. Resume leaves
bit 10 alone. A host that moved to NONE before Dx requests LINE after D0.

A fresh start saves bit 10 from the first valid Command read before
a write, reusing the bus-master read. A restart carries forward a
valid saved bit with a change still owed, including a pending write.
This keeps the next start from saving the core's own residual mask.
A given firmware record with CmdValid takes precedence. The host
discovery sample supplies the original decode and bus-master bits
for BIOS return when no valid firmware value was given.
The work sequence serializes core PCI steps, including start,
stop, resume, release and BIOS return. Command Interrupt Disable
writes only the high byte. With the grant, bus mastering and the
hand-back's decode and bus-master restoration write the low byte.
A delayed 9x configuration write then cannot overwrite the other
byte. Without the grant the legacy read-modify-write writes the
original Command word with only the intended bits changed.

With the grant, each quiesce of a controller started in LINE or
MESSAGE mode, or with a mask owed in Armed, attempts to set bit 10
and reads it back. This covers explicit NONE, stop, watchdog moves and
failed-start unwind. A polled start whose takeover proved PIRQ clear
and owes no mask makes no bit 10 write. An accepted
write and a set read-back establish both implementation for this
start and the second mask for this attempt. An uncounted write
requires the same read-back. A reserved bit that reads zero gives
no proof. A failed or short write, BUSY, TIMEOUT or an all-ones
read gives no proof. The legacy and register steps still run.
Failed-start quiesce covers an attempted switch-on and retries
owed source masks. An early cancelled startup with no source
mask owed takes the existing stop path.
For a watchdog move the PCI step follows the excluded register
attempt, including a failed register mask. A veto or cancellation
before the PCI step makes no Command write. A UHCI takeover that
cannot show PIRQ closed also attempts the Command mask before
proceeding with a polled start.

Armed records unproven register or LEGSUP masks even when
bit 10 reads back set. Bit 10 adds a mask. NONE answers RDCU_OK
only after all applicable source masks are proven, including UHCI
LEGSUP. RDCU_E_FAILED means a source mask is owed. If only Command
is proven, the core keeps bit 10 applied, logs that it is applied
with a source mask owed, and leaves the claim gates governed by the
source proofs. The connected handler can still service enabled causes.
Once a source mask is proven the handler declines those causes and
the poll or EHCI unlink wait can take them. The core logs each owed
mask once with the controller identity and failed proofs, including
an unimplemented bit or a refused write where applicable. NONE
answers RDCU_E_GONE only for a marked removed or retired controller,
and RDCU_E_BUSY after RdcuCtlClose or when not started. Later NONE
and stop retry the owed source masks. Command proof alone never triggers a watchdog
polled notice. See R4 and R7 for UHCI's register-only notice.
Switching back to LINE first completes those masks if Command
contains INTx. This keeps enabled causes from asserting between
the PCI clear and the excluded register ON. If proof is still owed
the switch fails.

With the grant, release restores the changed bit 10 to its saved
value as the last step of release, after disconnect, the delivery
drain, the backend DMA release check and the drain of any completions
it queued. The restore requires safe DMA. Reopening INTx also
requires proven register and applicable LEGSUP masks. If reopening
is unsafe, release leaves the applied mask in place and logs it.
With DMA safe, restoring a saved set bit also masks INTx and is
allowed even with a source mask owed. BIOS return restores decode
and bus mastering first, then bit 10 before the offer. At an owed
hand-back, a valid supplied firmware Command is eligible for restore
even after a polled run that made no bit 10 write. Release alone still
requires a changed bit. A saved
clear bit can reopen INTx only after source proof by reset or a
verified source mask. If the proof is still owed, the applied
mask stays in place and the hand-back refuses the offer. The next
driver must take ownership and program the source before enabling
it. BIOS return preserves
other Command bits and applies its existing rules to bits 0-2.
A failed restore is logged at release and refuses the firmware
offer on the path that requires it. OHCI already routed to firmware
and OHCI retrying an outstanding offer restore only bit 10 using the
existing source proof. They can encounter firmware live in the
window, so they do not change decode or reset to obtain new proof.
The EHCI relinquish-only paths apply the same rule, including when
OS Owned already reads clear and its assertion was previously seen.
UHCI has one relinquish path, after a successful reset. A failed
reset still only attempts to turn bus mastering off and offers
nothing. A refused or short write, or an uncounted write without
read-back proof, is logged without changing the reset outcome. An
inaccessible function or a call with nothing owed makes no offer.

### Consumers of the ownership grant

rdcuehci sets RDCU_CAP_INTX_OWNED and never writes bit 10. Before Dx
it calls NONE and retries once if needed. On RDCU_OK it fences, closes
its gate and keeps the interrupt object through Dx. On a non-OK result
it logs, fences, closes its gate, keeps the interrupt object and
records the residual. Its D0 header repair preserves bit 10 as read.
After D0 it calls RdcuCtlDelivery(LINE).

rdc-usb-dos leaves the capability clear and keeps its existing
shared-line policy. If DOS later adopts the grant, the following
changes are needed. Establish the shared handler and its dispatch
eligibility before the start's BEFORE_ENABLE step returns. The
core can open a host gate inside LINE start before DOS calls NONE.
After that NONE, rdcu_irq_pass can see a set bit on an admitted
function that the core itself masked. Select that function by the host's
admission and gate ownership records and let the core's LINE
switch open it. Keep firmware and interrupt-stub gates distinct
from the core's polled gate. In recover, the host currently
expects bit 10 to remain set across c->on and opens it separately.
For these three cores, successful c->on includes opening and
verifying the gate. Hold interrupt exclusion through the group
switch and source checks, then publish LIVE or roll the group
back through NONE. A set bit after a successful LINE switch is
not the recovery invariant for these cores.

DOS must serialize its own Command changes, including the
shared-line stub's temporary gate, with the core's Command
transitions. While the core owns the function, route reopen
through the core and keep its verified mask in force. The host's
teardown quiet precedes stop and release. If DOS still needs a host
gate after release, it waits until the core's ownership ends at destroy,
then verifies and reapplies that gate before relying on it.
rdcu_irq_stopped must leave a retained mask alone on halt proof alone.
The core supplies the final Command value at firmware hand-back. DOS
gives up its gate before granting ownership and keeps it relinquished
through hand-back. DOS may still mask an exclusive line at the PIC.

The 9x rdcuehci PCI service can return BUSY or TIMEOUT for a
pending IRP. These replies confer no mask proof and fail a LINE
enable that needed the write. The existing start unwind still runs.

## 6. Containment the core cannot prove

UHCI logs "PIRQ unproven after LEGSUP takeover" once with the
controller name and PCI address if all three attempts leave PIRQ
unproven. An opted-in polled start then tries the Command mask and
includes its outcome in the same log. LineOpen and Armed stay
set. A host starting polled without a handler cannot rely on
Command read-back alone to prevent assertion. The poll can
acknowledge a fatal cause when scheduled.

A host that must tear down retries RdcuCtlDelivery(NONE) once more
after stop and before disconnect or close. RDCU_OK proves all source
masks. RDCU_E_FAILED means a source mask remains owed. If the register half is
already masked and the PCI configuration service still refuses the
write, the host logs that residual state and disconnects. For UHCI
in that case only HSE and HCPE, the fatal causes that halt the
controller, can still assert through PIRQ. The halted controller
raises no new transaction cause (UHCI 1.1, sections 4.2.2, 4.2.3 and
5.2.1). A register mask that also remains unproven is reported as
such. A refusal gives no containment proof even if a write can
complete later. After a failed start, the core's bounded retries
and log precede the host's disconnect. An applied Command mask stays
in effect with either source half still owed.

## 7. Verification

Each of the UHCI, OHCI and EHCI host suites requests NONE after
create and before start and checks for RDCU_E_BUSY and no register,
PCI or interrupt synchronization access. The EHCI power failure
cases check that NONE still accepts the controller after their internal
stop. The host suites exercise failed starts, poll and power failures,
stopped controllers, short and failed PCI transactions, uncounted
writes, transient and persistent inaccessible registers, read-back
mismatches, interrupt exclusion and the DOS hand-back order. The suites also
exercise persistent PCI refusal through teardown and failed start,
transient LINE restore failure, simultaneous UHCI mask failures and
shared-line interrupts after partial UHCI, OHCI and EHCI masks. The
UHCI poll acknowledges transaction and fatal status after PIRQ proof
while the register mask is still owed. The tests cover fatal claims
after a refused or short polled takeover, post-release NONE with a
mask owed on all three cores, the UHCI poll failure's excluded mask,
and OHCI and EHCI causes left enabled outside their live claim sets.
The UHCI no-handler case checks bounded retries, one log and the stop
retry. The poll failure case checks a refused USBINTR mask read-back.
The EHCI cases cover stale status, a stale latch, publication before
acknowledgement and an ISR at the deadline. Altered copies exercise
the latch and deadline assertions. The compile probes check the
contract minor and grant bit. Paired Command cases verify the granted
second mask and that legacy word writes preserve bit 10 without
the grant. Regression cases cover restart with a residual mask,
claims on a function that accepts bit 10 without gating its line,
safe-direction restores and retry paths at hand-back, Command
write order, and the legacy Command write trace. Cases also cover
stuck USBINTR with bit 10 applied, a fatal ISR between the poll's
status read and acknowledgement on UHCI and OHCI, a supplied firmware
Command restored after a polled start, and the UHCI reset-timeout
bus-master write diagnostic. The
[host test record](../testing/0109-irq-source-quiesce.md)
lists the readings.

## R4 - Run the interrupt watchdog from work

The shared ISR counts each claim with a +1 atomic add to a 32-bit
word in the controller. The word lives across starts and stops, outside
the interrupt state they clear. The watchdog takes a fresh baseline at
each switch on. Clock and counter differences wrap modulo 2^32.

The common work pass looks while live and uncancelled, before close. The host's power
gate serializes work with delivery and power changes. Work holds no
contract lock at entry. With the cancel word set the core sends nothing more to the controller,
except that one watchdog look or register mask admitted before
cancellation became visible may still complete. The watchdog reads
cancellation just before taking the controller lock for each of these
steps. Both use interrupt exclusion before step 4 of stop, with neither
poll nor staging lock held. The admitted mask is the stop's own first
register step. A move so completed may tell the host polled delivery
while it stops. The core checks cancellation again in work context
before the PCI masks. Cancellation there leaves Live clear, the PCI half owed
in Armed and UHCI's fatal-only gate open, with no notice and no kick.
The stop that follows settles the mask. The nominal 100 ms period and shorter wake intervals
use the existing elapsed-time thresholds.

After the register mask commits, the watchdog publishes Fallback
and calls RdcuSvcDeliveryPolled before kicking deferred work. If UHCI
PCI OFF fails after a committed register mask, the move is still
published. UHCI's fatal-only gate stays open until PIRQ proof.
On the notice the host continues polling and may request NONE in work
context. It keeps handler dispatch and interrupt exclusion available
until NONE answers RDCU_OK or the separate power or teardown sequence
fences the controller and closes the host gate.
Armed stays set
and the mask failure log names the controller and the failed proof.
Explicit NONE has no such notice. While live the poll leaves enabled
causes pending so the stale look can see them. EHCI and OHCI use
their ISR claim masks for the pending look. OHCI also retains its
aged done-queue walk and reports that evidence through PollTook.
Once polled, the deferred path acknowledges pending causes, including
USBINT and USBERRINT, and ends the misrouted assertion.

The contract stays at 0.41. rdc-usb-dos's rdcu_hcc_irq_watch already
reads polled_told. rdcuehci's RdcuSvcDeliveryPolled sets an interlocked
flag. The xHCI core uses its own poller.

Host cases cover storm, stale pending causes and their deferred
acknowledge, healthy delivery, early and short stale runs, cancellation,
explicit NONE, and wrap of the claim word and clock.

## R5 - Retain DMA after a release refusal

The backend rechecks that DMA is stopped and its live schedules are
empty before it returns their storage. Any refusal marks DMA kept under
the controller lock and uses the common once-only keep notice outside
it. Common release runs queued completions and kept-transfer end
notices before the backend can reclaim private DMA. The backend answer
gates detached-state reaping and pool release. A successful backend
release can end EHCI core-owned transfers held past stop. The common
release drains these completions in the same work context before
reaping hubs or freeing device pages. A later start refuses
kept state. The host reports failure and starts nothing again.

Host cases lose the UHCI HCHalted, OHCI USBRESET and EHCI HCHalted
proofs after a successful stop and inject a nonempty schedule at
release. They check the single keep notice and retained DMA and hubs,
with an ordinary release as a control. An EHCI hub status transfer
held until release completes before its hub and device page are freed,
and another start sees no completion from the previous run.

## R7 - Recheck the claims before masking

For a silent-line move (USB_IRQ_UNROUTED), the watchdog passes the
sampled generation into the excluded register OFF step. A different
generation vetoes all mask writes and restarts the looks. A storm
move commits from a sample strictly over 200 claims per millisecond.
An intervening claim leaves that decision in force. A watchdog attempt
first attempts register OFF with read-back, then rechecks cancellation
in work context without the controller lock before the PCI step.
Cancellation there leaves the PCI half owed in Armed for stop. UHCI
continues fatal-only claims while PIRQ is unproven. On proof it closes
the remaining claim gate under exclusion with the controller lock held,
without another register write. Command containment leaves claim eligibility to the source
proofs. Failed source masks remain owed in Armed for explicit
NONE or stop. A failed register mask emits no notice, including when
bit 10 reads back set. Explicit NONE and stop keep their PCI-first order.

Host cases insert a real claim just before excluded storm and
silent-line OFF, exercise the exact storm threshold and OHCI's aged
done evidence alone, and inject cancellation before hardware steps
and a failed UHCI PCI half followed by a retry.

## Retained EHCI suspend and resume

Suspend masks USBINTR and verifies its read-back under interrupt
exclusion before marking the controller and devices kept. If the mask
cannot be proved, suspend follows its failure stop path. Retained
suspend masks only USBINTR and leaves Command bit 10 as read. Its
failure stop follows ordinary quiesce rules, including the Command
mask when eligible. The saved enables are available for retained
resume.

The retained resume restores USBINTR and opens the interrupt gate in
one interrupt-excluded callback with the controller lock held. The
restored mask uses the saved enables within the normal live set. Shared
sleep marks still hold deferred polling and device work until resume
finishes. The interrupt handler can claim a cause as soon as the
restore completes.

The EHCI fake checks that the handler cannot see the kept sleep mark
with USBINTR still enabled when suspend masks the source. It also
observes the restore inside exclusion and supplies a
pending cause that the interrupt entry claims at the end of the
callback.
