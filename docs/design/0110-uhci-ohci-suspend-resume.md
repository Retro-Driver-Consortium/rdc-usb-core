# 0110 - UHCI and OHCI suspend and resume with devices kept

## 1. What changes

Contract 0.42 supplies the two power entries for UHCI and OHCI. Successful
suspend keeps device handles and schedule memory, proves interrupt containment
and stops schedule processing before the host lowers device power. The host
restores D0 and PCI configuration before resume. The power entries run in
serialized work context and may wait.

## 2. What stays

The host owns the power transition and delivery selection. Resume leaves
delivery masked. A later delivery LINE call restores the interrupt enables
saved from live IRQ delivery through the existing switch. Polled operation
keeps the source masked on resume. EHCI and xHCI keep their
existing power paths. The controller stays running in the shared layer
through a retained sleep. Ordinary requests that pass normal admission
stay on the software held queue, including requests from completion
callbacks. Deferred feeding resumes after register restoration and port
revalidation. Isochronous submissions return BUSY during sleep.
Device reset (port and cycle), alternate or configuration selection, pipe
open and pipe reset return RDCU_E_BUSY during retained sleep, before any
upcall, device or pipe change, or register access. Synchronous
RdcuDevControl returns RDCU_CTL_NOT_SENT with zero bytes before reading
the caller's setup, changing the scratch setup packet or waiting for a
transfer. Asynchronous RdcuXferSubmit still uses the software held queue.

Deferred polling stays gated through the halt or fence of a failed
transition. An independent register-access gate is published under
interrupt exclusion before the host can remove power. When the host
restores D0, the excluded mask step reopens the window and reconciles
claim eligibility with the sources that remain enabled. If a halt arrives
after suspend closes the window, the powered failure stop reopens it
under interrupt exclusion after the halt drains. The ISR still claims
eligible causes whose mask was unproven.

The out-of-band halt registers as a window user before publishing its
halt request. The failed-power stop atomically closes admission and
waits in work context for the admitted user. It gates deferred polling
under the controller lock before waiting, then drops the lock and checks
admission between one-millisecond host sleeps. It stops waiting at the
first observation of at least 100 ms elapsed or after 100 iterations.
A cancelled sleep uses one millisecond of busy waiting because the halt
must still be drained during shutdown. An already cancelled wait can therefore
consume up to 100 ms of CPU time. If the user has not left, the stop
retires with DMA kept. Delivery NONE returns RDCU_E_FAILED without
register or PCI access while the halt is active. A later delivery NONE
can reopen the powered window and retry the mask after the user exits. A halt refused by the closed gate can return
the stop's proof once the controller is no longer running and DMA has
not been kept. A halt with the window asleep leaves DMA kept
without accessing registers. A present UHCI or OHCI stop with the
register window still closed retires software-held requests and keeps
active DMA, including client pages, which are told kept in place of a
completion. It returns false through the existing stop contract. A
register-free stop leaves the mask owed, so final delivery NONE answers
FAILED without register or PCI access. Restoring D0 can reopen an
interrupt source. A stop of a present controller after D0 restoration
and before RdcuCtlResume is outside the contract. The host must call
RdcuCtlResume first. The stop as gone masks nothing and is for a
controller that really is gone. In rdcuehci.sys, WakeHandle
(rdc-usb-windows, src/wdm/ehci/rdcu_ehci_pnp.c) validates the header at
D0 in one power work item holding CoreMutex. It calls RdcuCtlResume to
re-mask the sources or, where its header check fails, takes the gone plan
under that same mutex. That check also fails for a function that answers
but does not keep the Command bits written back. Such a function is
present, and the host owes it the mask before the stop. The
powered internal failure stop retains its halt and mask proofs, as in
the EHCI suspend failure path.

## 3. Register sequence

UHCI 1.1 sections 2.1.1 through 2.1.7 define the command, halt proof,
frame number, frame-list base, SOF timing and port fields. Clear Run/Stop,
wait for HCHalted and save the halted frame number, frame-list base, SOF
timing and command. Set Enter Global Suspend for the whole bus without
selectively suspending individual ports (sections 2.1.1 and 2.1.7.1).
At resume require retained configuration and a stopped controller.
Restore the schedule registers, hold Force Global Resume for 20 ms and
clear it with Enter Global Suspend. An enabled port's remote wake is
reported in USBSTS Resume Detect and sets Force Global Resume in global
suspend. Port disconnect and enable changes remain available in PORTSC
for revalidation.

OpenHCI 1.0a sections 5.1.1, 5.1.2, 6.2 and 7.1 through 7.4 define the
schedule registers and the HCFS transitions. Clear the list enables and
observe a frame boundary. While still operational, walk HCCA handoffs
and require HcDoneHead, HccaDoneHead and WDH to be empty. Then set
PortSuspendStatus for enabled ports and enter USBSUSPEND
(OpenHCI 1.0a sections 4.4.2.3, 6.4.5 and 7.2.7). Allow delayed
handoffs 16 ms of requested sleep (the clock's bound is below). Build a temporary index of hardware-owned TDs and
ITDs by physical address and use it across all handoffs. Bound each
insertion and lookup to 32 hash probes, regardless of table size, and
each handoff to 4,096 done links. Allocation refusal or probe exhaustion
fails the drain and takes the failure stop. An unknown address or a
descriptor already returned to software invalidates the chain. After
acknowledging the final handoff, check
the three empty indicators again without waiting or walking another
batch. A chain that never hands off, such as one containing
only DI=7 completions, requires the failure stop. A retired ITD is
queued even with DI=7, but DI=7 leaves the done-queue interrupt counter
unchanged (OpenHCI 1.0a sections 4.3.2.2, 4.3.2.3.4, 6.4.4.6 and
6.4.5.1). Use DI=6
on intermediate ITDs and on the final ITD in polled mode so a cancelled
stream still hands off its retired descriptors. The final ITD in IRQ
mode uses DI=0. The done walk uses WDH and descriptor ownership for
both delivery modes. Retire remaining isochronous reservations and reuse
ITDs only after the drain proof. Require retained HcHCCA and a suspended
or resuming HcControl at wake. Keep
USBSUSPEND for at least 5 ms before requesting USBRESUME, let USBRESUME
drive 20 ms, and then enter USBOPERATIONAL. When restoring the frame interval, write FIT opposite the active FRT
in HcFmRemaining and verify both registers after a frame boundary with
the lists disabled (sections 7.3.1 and 7.3.2). Global USBRESUME clears PSS.
If a port still reads PSS after global resume, write ClearSuspendStatus
(the POCI write alias) and wait for port resume. PRS reads as a reset
indication and starts reset on write. Acknowledge only PSSC from the
resume, keeping connection, enable, overcurrent and reset changes for
revalidation.
Restart SOFs promptly after resume. For the 10 ms recovery interval,
UHCI uses terminated frame entries and OHCI leaves its list enables off
(USB 2.0 section 7.1.7.7). Revalidate ports before giving hardware
the schedules. UHCI checks the command, halt status and fatal latches
again immediately before restoring the frame entries. During retained
sleep, OHCI cancel uses the list-disable and drain proof to take back
descriptors without waiting for frames or reading the interrupt status.
Closing a pipe during sleep unlinks its ED in memory. Resume clears
HcControlCurrentED and HcBulkCurrentED before re-enabling the lists
so the controller cannot follow an ED removed during sleep
(OpenHCI 1.0a sections 7.2.4 and 7.2.6).
The drain ends at the first observation after 16 ms of requested sleep,
or after the host's clock has advanced 16 ms and the coarsest step the
contract allows it, 16 ms more, since the drain began, its index
allocation included. A clock that moves in such steps can show a whole
step after a shorter sleep, so the step has to be added.
What a late sleep's return already shows is still walked.
Isochronous frame reservations end at suspend. With the schedule proven
stopped, the packets the controller completed keep their own status and
byte count, read as the poll reads them, and only a packet it never sent
takes the request's cancelled end. A request whose every packet has a
result ends OK. EHCI's suspend, a cancel and a stop do not read such
packets, as before. The frame axis loses its running sample with the
sleep marks, so the first reading after wake realigns to the counter
and does not add the time asleep. That holds for EHCI too. After the final suspend
wait, verify the powered controller still answers, retains its quiescent
state and source mask, and reports no fatal condition. Allow UHCI FGR
or OHCI USBRESUME caused by hardware wake detection.

Keep a root device when its port is connected, enabled and unchanged.
Detach other root devices, then call HubResumed for surviving hubs.
Clear the sleep marks, kick deferred service and wake the worker.

## 4. Interrupt masks

Reuse record 0109's quiesce for PCI Command, UHCI LEGSUP and the synchronized
controller source write and read-back. Publish sleep marks after all
applicable masks are proven. An owned PCI Command mask is required for
a line controller where Interrupt Disable is implemented. Pre-2.3 PCI
can read that bit back clear after an accepted write. The existing Command
probe treats this result as unsupported until a set has read back set.
Its available source masks still have to be proven, including UHCI PIRQ
and USBINTR. On UHCI resume a fresh open or unreadable LEGSUP sample
requires an accepted mask write and a closed-route read-back in every
delivery mode. A refused
write or an unreadable register leaves a proof owed through stop and
delivery NONE. MESSAGE resume and its internal failure stop leave PCI
Command bit 10 alone. Track the OHCI interrupt handler's temporary WDH
mask separately from the poll's aging flag so suspend saves the configured
enable policy. Source proof includes OHCI HcInterruptDisable and HcInterruptEnable (OpenHCI 1.0a sections 7.1.4
and 7.1.5) and UHCI USBINTR and LEGSUP (UHCI 1.1 sections 2.1.3 and 5.2.1).

### 4.1 Claims while a mask sample is missing

A mask step that reopens the interrupt window runs under interrupt
exclusion, and the handler can enter as soon as it ends. The step
therefore decides which causes the handler may claim before its first
register access, so that every way out of the step leaves a correct
answer.

The rule is the same for UHCI and OHCI. Causes stay eligible until a
valid sample, taken since the window last closed, proves them masked. A
register that reads all ones is not a sample. It neither clears nor
narrows the eligible causes.

For OHCI the eligible causes are the claim mask:

| Point | Claim mask |
| --- | --- |
| Delivery switched on | Every cause |
| Suspend, mask proven, then the window closed | Empty. The closed window declines before any register access |
| A step about to reopen the window (the D0 mask at resume, or a source mask step run with the window still closed), interrupt-mode start | Every cause, set before the first register read |
| Status or enable register all ones in that step | Unchanged, so every cause |
| Valid read-back of HcInterruptEnable after the disable write | The causes it shows enabled, or none when MasterInterruptEnable reads clear |
| A later failed or unreadable retry with the window open | Unchanged until its own valid read-back |

The resume step takes no separate sample before its disable write. The
handler cannot run between the two, so only the read-back matters. A
polled start has no handler to serve, and its claim mask is set from the
read-back alone.

Every cause in the claim mask does not mean that every cause is claimed.
The OHCI handler reads HcInterruptStatus and HcInterruptEnable at each
entry and claims only a cause that is pending, enabled and eligible with
MasterInterruptEnable set. While it waits for a sample with its own
sources in fact masked, an entry for another device on a shared line
costs it at most two reads and is declined.

UHCI decides from the PIRQ route in PCI configuration space rather than
from a sampled enable register. The resume step opens its claims before
its first I/O read unless a configuration read in this D0 showed the
route closed. An unreadable LEGSUP value counts as open. An unreadable
USBSTS or USBINTR leaves the claims as they are, and a valid USBINTR
read-back narrows them to the causes its set bits can raise (UHCI 1.1,
sections 2.1.2 and 2.1.3). Delivery ON sets them the same way from the
mask it writes, which after a sleep is the saved one. HSE and HCPE, which USBINTR does not mask,
stay eligible while the route is open. A closed route keeps
every cause, the fatal ones included, away from the line. UHCI therefore
already follows the rule. EHCI does not use this window. Its claim mask
is the one set at delivery ON, or by the last valid USBINTR read-back,
and its step leaves the mask alone when the read-back is all ones.

A controller that no longer answers cannot turn this into a storm of
claims. Either handler declines when its status register reads all ones,
and the OHCI handler also when its enable register does. It declines
without a register write, a claim count or a deferred run. Claiming
instead would hide the interrupt from the other drivers on a shared
line. Once the controller is marked removed, at the resume's own answer
or at a poll, the handler declines before any register access. An absent
function drives no line. A function that is present but whose registers
do not answer can still drive one. The resume step follows its register
attempt with PCI Command Interrupt Disable, where the host granted it
and the delivery is LINE, which silences the function without its
registers. Where that bit is not granted or not implemented, the core
has no means to silence such a function. It leaves the mask owed and
answers FAILED, or GONE when the status still reads all ones.

## 5. Answers

OK means sleep or wake completed. BUSY means the entry's running or sleep
precondition was not met. GONE means the controller was marked removed or
its registers no longer answered. A failed transition runs the internal
stop, which proves DMA safety independently of the mask. Resume reports
LOST for a reset or replaced schedule state only when that stop proves the
halt. An unproven halt answers FAILED and preserves DMA ownership.
A host's own halt that reaches the registers while resume runs also
reads as lost state. The halt publishes its mark before its first
register write, so resume reads the mark after its samples and answers
FAILED for a halt the host asked for. It reads the mark again just
before it clears the sleep marks and once more after. A halt marked before that read fails the
resume, wherever it landed, and one marked later is a halt of a running
controller. A halt marked between those two reads can leave a moment in
which a deferred pass hands a held request to the stopped schedule, as a
halt of a running controller does. The failure stop that follows retires
it.

The stop's RDCU_STEP_HALTED step runs in every stop, the register-free
one included. It marks the point in the order and proves no halt. The
proof is the stop's return, with RdcuSvcDmaKeep for memory kept. A host
halt that outlasts the stop's bounded wait can still use the registers
after that step. The host keeps the window until its RdcuCtlHalt returns
and does not take the controller for halted before.

## 6. Tests

The UHCI and OHCI contract suites exercise retained sleep and wake,
powered read-back after the suspend wait, PCI mask retries, and halt
admission and timeout. They submit and feed ordinary requests during
sleep and verify the callback and public request paths after wake,
including same-pipe FIFO, cancellation and exactly-once retirement on
failed resume and stop with active DMA kept. The resume kick is measured
from immediately before resume and drives the deferred pass.
The interrupt fixtures enter before the OHCI mask write, while asleep,
after a failed D0 mask, and after resume before delivery ON. OHCI also
resumes with the enable register, or the first status read, unreadable
inside the mask step and readable again when the handler enters, and
with a window that never answers. Both suites
inject a halt at the end of suspend after the window closes and check
that an unproven mask still allows a claim. They check the NONE result
and access counts while halt admission is still active, and verify that
synchronous control leaves the setup packet, clock and registers alone
during sleep. OHCI tests
delayed, cyclic, oversized and undeliverable done batches, a large valid
batch behind idle EDs, index allocation refusal and probe exhaustion,
a handoff at the deadline, ordinary and isochronous cancellation and
stop with the register window disabled,
ITD ownership, WDH policy, frame-interval latching, and selective port
resume. UHCI tests the restart register values, command and fatal faults
during SOF-only recovery, and frame fetch, including a PCI function
without Interrupt Disable and a PIRQ route reopened before core resume.
Both suites check kept notices and callbacks for client pages and
software-held requests at a register-free stop and the final delivery
NONE answer after removal. See [the host test record](../testing/uhci-ohci-suspend-resume.md).
