# UHCI and OHCI retained suspend and resume

Host readings for [design record 0110](../design/0110-uhci-ohci-suspend-resume.md).
The table below is the first, historical reading, of a worktree based on
`9c407d0c` before its changes were committed. The later sections replace
its counts. Commit ids here name the development history before the
release squash, which is not published. Each later section names the
change its before and after figures compare, and the last one gives the
suites' present counts.

The host runner used 32-bit GCC 15.2.0 in WSL and the register models in
`tests/host/test_uhci_ct.c` and `tests/host/test_ohci_ct.c`.

| Reading | Result |
|---|---|
| WSL GCC runner | 151 of 151 programs passed |
| UHCI contract suite | 61,856 checks, 0 failures |
| OHCI contract suite | 40,993 checks, 0 failures |
| Suspend and resume mutation spot-check | 22 of 22 triggered their expected assertions |
| Contract compile | Passed |
| Text, roadmap lists, source rules and Git whitespace | Passed |
| Arrival SHA-256 and Git blob IDs | 288 rows across 7 manifests matched |

## Device-layer admission during retained sleep

With the new fixtures and the original device layer, the port reset
made upcalls, touched registers and changed device state on both
controllers. The cycle changed device state on both. In the UHCI
fixture, pipe open and configuration selection also failed the
refusal checks. Alternate selection and pipe reset waited before
returning busy.

After the fix, MSVC 6 and Open Watcom each passed 61,940 UHCI and
41,089 OHCI checks, including the two reset kinds against unavailable
register windows.

## Earlier mutation readings

The mutation spot-check altered copies of the cores and shared code.
The assertions caught missing LEGSUP proof and acceptance checks,
register access or a frame wait during sleep, missing resume command or
fatal proof, repeated TDs, missing or per-handoff lookup bounds, and a
missing final emptiness check. Each controller's queue cases caught a
missing resume kick, reversed held order, a missing held cancel and a
lost held completion with DMA kept.

Both models exercise request and completion-callback submission during
sleep, deferred feeding after port revalidation, shared-line entry
before delivery ON, residual sources after a failed D0 mask, PCI Command
proof through delivery NONE, MESSAGE resume, and a halt paused before
publishing its request. The failed-power stop keeps deferred polling
out of the window. If the halt does not leave within the stop's bound,
the models observe DMA kept and a register-mask retry after the halt
leaves. Faults raised during the final suspend wait exercise missing
registers, lost controller state and fatal status. The models also
accept the UHCI Force Global Resume bit and the OHCI USBRESUME state
appearing during that wait. No reading here drives a wake from a device
on a port and follows that device through the resume.

The public transfer entries exercise same-pipe FIFO and cancellation of
the middle request during sleep. The fixture uses a closed cancel gate
to admit multiple requests on the single-request backends. It opens the
gate while the controller is still asleep. The deferred pass after
resume runs only when the model sees a new kick from resume. The models
count one completion per public request through powered stop, failed
resume and stop with the register window unavailable. In the DMA-kept
cases, release leaves the controller's DMA allocations in place.

The OHCI work-form cancel and the request-form cancel processed by
RdcuCtlWork both take back active descriptors with the register model
disabled. A present stop during retained sleep returns false and keeps
DMA. Stop and its delivery NONE query make no register or PCI calls in
that case.

UHCI checks FRNUM and FRBASEADD at Run/Stop, uses the selected frame
entry in the fake fetch, and observes retirement of a live isochronous
reservation. The polled resume cases exercise PIRQ reopened at D0,
unreadable LEGSUP, a refused mask write despite a closed read-back, and
proof retried through delivery NONE. During the 10 ms recovery wait the
model injects HSE, HCPE, an acknowledged fatal latch, lost command bits
and halted status. Each fault stops resume before the frame entries are
restored.

OHCI starts with one done batch in HCCA and one in HcDoneHead and
observes ITD ownership returned before USBSUSPEND. The model exercises
an undeliverable DI=7 batch, a repeated TD, one oversized handoff, two
handoffs that together exhaust the lookup budget, and a handoff on the
final permitted observation. The budget across handoffs was later
replaced by a limit of 32 probes for each lookup and 4,096 links for each
handoff, read in the sections on indexed drain and on bounded probes
below. The last handoff succeeds when its
acknowledgement leaves all three done indicators empty. Its interrupt
entry masks WDH immediately before the sleep snapshot. The model starts one interval
restore with FIT and FRT different, rejects a missing latch, and
delays selective port resume effects until the modeled signal ends.

The interleavings were run by host models. Controller behavior in a
guest or on physical hardware, and simultaneous execution on separate
processors, have no reading here.


## Register-free stop and indexed drain

On the uncommitted tree based on `8adf7434`, the WSL GCC host runner passed
all 151 programs and the separate contract compile passed. The UHCI suite
passed 61,876 checks and the OHCI suite passed 41,011 checks.

The UHCI fixture reopens LEGSUP after suspend, as D0 restoration can do.
Stop keeps DMA and repeated delivery NONE calls report the mask owed
without touching registers or PCI configuration. Both suites submit the
active request with a single client page. The fixtures admit that page
list for the shared ownership test while providing the same contiguous
device address to the controller backend. The models observe one kept
notice and zero completion callbacks for the active request, normal
cancellation for every software-held request, and one kept-done notice
at release.

The OHCI fixture drains 120 completed TDs behind 64 idle EDs, in a single
handoff and split across two handoffs. It observes rejection of the first
cycle revisit and of link 4,097 in a handoff. The deadline fixture checks
the final empty observation. An isochronous cancel with the register
window disabled leaves the fake clock and register access counts
unchanged. All nine altered-source runs hit their expected assertions.

The four changed C units compiled with MSVC 6.0 (12.00.8804) using the
Windows 98 DDK include path and /W3 /WX. At /W4 they emitted no C4761 or
narrow register-write argument warnings.

## Bounded OHCI index probes and final delivery answers

On the uncommitted tree based on `d384e946`, a single run of the WSL GCC
host runner passed all 151 programs and the separate contract compile.
The UHCI suite passed 61,877 checks and the OHCI suite passed 41,034.

The OHCI fixture observed the temporary index allocation and drained
the owned TD even with an unowned descriptor of the same address earlier
in the fixture's idle list. It drained 32 colliding addresses and rejected
the 33rd before acknowledging WDH. Refusing the index allocation took the
powered failure stop before entering USBSUSPEND. The asleep cancel took
back a live ITD chain without advancing the clock or touching registers.
Both power-retirement fixtures observed RDCU_E_GONE on final delivery
NONE after a gone resume, with no register or PCI configuration access.
Six altered-source runs hit the assertions for these regressions.

The four core units, hcuhci.c, hcohci.c, usbxfer.c and rdcuctl.c,
compiled without warnings with MSVC 6.0, the Windows 98 DDK include
path and /W3 /WX.

## Suspend and resume regression fixtures

The uncommitted worktree based on `e6cd8631` ran the new fixtures on
32-bit GCC in WSL. Each fixture ran before the corresponding core change
and again after it. The before runs included earlier fixes in this section.
The deadline fixture first ran with the host sleep in place and before
the elapsed-time check.

| Fixture | Before the corresponding fix | After the fix |
|---|---|---|
| OHCI `TestPowerCancelledIso` | Both modes failed "suspend drains the cancelled stream and returns OK". Polled mode also failed "final ITD requests the delivery mode's handoff delay". | 41,052 OHCI checks passed. |
| UHCI `TestPowerRetained` | Each of the three cases failed "global suspend requires no PORTSC writes" and "global resume requires no PORTSC writes". | 61,883 UHCI checks passed. |
| UHCI and OHCI `TestPowerHaltAfterStop` | Both failed "late halt returns the existing proof" and "late halt needs neither DMA retention nor register access". | 61,889 UHCI and 41,058 OHCI checks passed. |
| UHCI `TestPowerHaltDrainSleep` | Failed "host sleep lets the halt leave before the proven stop". | 61,895 UHCI and 41,058 OHCI checks passed, including the cancelled halt-drain timeout in both cores. |
| UHCI `TestPowerHaltDrainDeadline` | Failed "drain ends on the first late wake past its time budget". | 61,901 UHCI checks passed. |
| OHCI `TestPowerClosePipe` | Failed "pipe close unlinks in memory without accessing registers" and "resume clears both current EDs before restarting the lists". | 41,067 OHCI checks passed. |

OHCI fills ITDs under the controller lock. Suspend's work context
quiesces delivery under interrupt exclusion and then walks WDH handoffs
under the controller lock. The walker follows physical addresses and
ownership. It reads no DI bits. The final ITD still requests DI=0 in an
IRQ build. In a polled build WDH can advance while interrupt delivery is
masked.

UHCI's global command writes run in serialized work and count against
the out-of-band halt. Interrupt masking and publication of the closed
window use interrupt exclusion. Port revalidation still samples PORTSC
after resume. With enabled ports in global suspend, the resume event
appears via USBSTS and USBCMD as described in UHCI 1.1 section 2.1.7.1.

A refused halt entry uses only the atomic admission count and the
existing stopped and DMA-kept state on the host halt thread. The failed
power transition runs on the work sequence. It sets the deferred gate
under the controller lock and releases the lock before each host wait.
The fake host runs a deferred pass during that wait and observes no
controller accesses.

OHCI pipe close tests Asleep inside both controller-locked, counted
register turns. The ED still leaves the software list. During resume,
after interrupt exclusion reopens the register window, clearing the
current EDs and restoring the list enables run in one counted write
turn, so the host halt observes the entire turn before using the
registers.

The final WSL GCC run passed all 159 programs built there. The UHCI,
OHCI and EHCI contract suites passed 61,901, 41,067 and 41,916 checks
respectively. The native runner passed all 161 programs with MSVC 6.0
and all 161 with Open Watcom 2, with zero build warnings. That includes
the two suites that require the native runner,
`test_pipe` with its Windows guard-page calls and `test_vxd_switch`
with its compiler-specific inline assembly.

## Failed suspend interrupt window and synchronous control

The fixtures ran in the worktree based on `45783a9d` with the native
host runner. With the original core code, MSVC 6 reported five failed
checks out of 61,954 for UHCI and five out of 41,104 for OHCI.

| Fixture on each controller | Failed checks with the original core |
|---|---|
| Halt arrives immediately after suspend closes the interrupt window | 2. The powered stop left the window closed and the ISR declined the pending cause. |
| Halt outlasts the powered stop's drain bound | 1. Delivery NONE returned RDCU_E_BUSY. |
| Synchronous device control during retained sleep | 2. The wait advanced the host clock and the call changed the scratch setup packet. |

The IRQ fixtures keep the window closed while the admitted halt drains,
then enter the ISR immediately after the powered mask attempt. UHCI
models PIRQ reopened with its PCI mask refused and HSE pending. OHCI
models an unreadable first interrupt-status sample, interrupt enables
that will not clear, and UE pending. Both ISRs claim and acknowledge
the owed cause. Once the fault clears, delivery NONE proves the mask.
In the drain timeout fixtures, NONE returns RDCU_E_FAILED while the halt
is active. Neither the register nor the PCI access count changes, and
NONE can retry the mask once the halt has left.

The synchronous-control fixtures use a valid default pipe and GET_STATUS
packet with the register model unavailable during sleep. The calls
return RDCU_CTL_NOT_SENT with zero bytes and leave the scratch setup,
host clock and register counts unchanged. The retained queue fixtures
still exercise asynchronous submissions and completion after resume.

After the fixes, `scripts/test-usb.ps1 -Suite` passed the following nine
programs on both MSVC 6 and Open Watcom 2 with zero build warnings.
The compilers used separate output directories.

| Suite | Checks passed on each compiler |
|---|---:|
| `test_uhci_ct` | 61,954 |
| `test_ohci_ct` | 41,104 |
| `test_ehci_ct` | 41,916 |
| `test_ohci_ctm` | 229 |
| `test_x98_ohci` | 160 |
| `test_ctlcommon` | 1,503 |
| `test_ctdev` | 1,025 |
| `test_x98_uhci` | 108 |
| `test_x98_ehci` | 223 |

The text, source-rule and Git whitespace checks passed. The arrival
script's file-replacement self-test hit access denied. After a direct
hash refresh, its read-only manifest check matched all 288 rows in
seven manifests.

## Unreadable samples in the resume mask step

The OHCI LINE and MESSAGE fixtures restore MasterInterruptEnable and
UE in HcInterruptEnable with UE pending. The synchronized disable
write is refused and HcInterruptEnable reads all ones under interrupt
exclusion. A separate LINE fixture returns all ones for the first
HcInterruptStatus read in the resume mask step. The ISR enters just
after exclusion ends, when the registers are readable. It claims and
acknowledges UE after both the resume and powered-stop mask attempts.
Resume returns RDCU_E_FAILED with the mask owed. Delivery NONE proves
the mask once the faults are cleared, zeros IrqCauses and leaves the
ISR declining.

With the OHCI register window permanently unreadable, the ISR declines
after the mask step with no register write, claim count change or host
kick. Resume returns RDCU_E_GONE. A subsequent interrupt entry also
declines with no register access.

The UHCI fixture reopens PIRQ with its PCI mask refused and returns
all ones for USBSTS during the resume mask step. At interrupt entry,
USBSTS is readable and the ISR claims and acknowledges HSE. The fixture
passed with the original core and with the OHCI change in place.

MSVC 6.0 and Open Watcom 2 reported the same results with zero build
warnings. The original OHCI and UHCI sources were those before the claim
mask change of record 0110, section 4.1, built with the new fixtures in a separate copy of the tree.

| Suite | Failures with original core | Checks passed with the change |
|---|---:|---:|
| test_ohci_ct | 8 of 41,147 | 41,147 |
| test_uhci_ct | 0 of 61,960 | 61,960 |

The eight OHCI failures were six missed claims across the LINE enable,
LINE status and MESSAGE enable cases, and one extra enable read in
each enable case. The permanently unreadable case passed on both runs.

## Host halt during resume and the drain's deadline

Both suites run RdcuCtlHalt to its proof from the read of HcControl or
USBCMD that resume uses to check the retained state. Resume answers
RDCU_E_FAILED with DMA released. The existing fixtures with a really lost
state still answer RDCU_E_LOST.

In the OHCI drain a 2 ms sleep returned after 20 ms (the fixture now takes
40 ms, see "The drain on a coarse clock"). With HcDoneHead
pending and no WDH the drain fails without another sleep. With the
handoff made meanwhile it is walked, and the empty queues end the drain
with success.

| Suite | Failures before the change | Checks passed with it |
|---|---:|---:|
| test_ohci_ct | 3 of 41,166 | 41,166 |
| test_uhci_ct | 1 of 61,967 | 61,967 |

MSVC 6.0 and Open Watcom 2 gave the same figures with zero build
warnings.

## Isochronous results and the frame axis over a sleep

Public requests of several packets are suspended part way. In UHCI the
first packets have retired, one short and one with an error, and the
rest are active. In OHCI the first ITD has come back and the second is
partly sent and still the controller's. Each sent packet keeps its own
status and byte count, each unsent one answers RDCU_E_CANCELLED, and the
request answers RDCU_E_CANCELLED with the bytes that moved, in one
callback. A UHCI request whose packets have all retired before any poll
answers RDCU_OK.

Each of the three cores reads the public frame, sleeps for more than half
a lap of its counter with no frame read, and resumes with a known counter
value. The next reading is the next frame whose low bits match it.

| Suite | Failures before the change | Checks passed with it |
|---|---:|---:|
| test_ohci_ct | 12 of 41,205 | 41,205 |
| test_uhci_ct | 9 of 62,015 | 62,015 |
| test_ehci_ct | 1 of 41,924 | 41,924 |

MSVC 6.0 and Open Watcom 2 gave the same figures with zero build
warnings.

## Ring slots, a late halt and a partial interrupt mask

`TestIsoRing` submits 63 one-packet requests on one polled OHCI pipe. The
first two ITDs retire onto HcDoneHead with no hand-over, and the poll
completes their requests. A submit that reaches slot 63 is accepted. The
next needs slot 0, answers busy and leaves the descriptor, its done link
and the packet results as they were. After the hand-over and a poll it is
accepted. A refused request of two ITDs marks no slot. After a cancel the
ring takes 63 new requests.

Both suites run RdcuCtlHalt to its proof after resume's last power wait,
before the sleep marks clear. Resume answers RDCU_E_FAILED after one
failure stop, with DMA released.

In UHCI, D0 reopens PIRQ with its mask refused and USBINTR keeps only
Timeout/CRC. The handler leaves a pending Resume Detect alone and claims
USB Error Interrupt and HSE.

| Suite | Failures with the earlier core | Checks passed with the change |
|---|---:|---:|
| test_ohci_ct | 9 of 41,429 | 41,433 |
| test_uhci_ct | 7 of 62,040 | 62,040 |

MSVC 6.0 and Open Watcom 2 gave the same figures with zero build
warnings. The table counts checks on a take-back by the poll that the core
no longer makes (the last section).

## The drain on a coarse clock

With the fake host's clock moving in 16 ms steps, the OHCI drain starts
1 ms before a step and the done queue is handed over 3 ms later. The
drain succeeds. With the earlier deadline it failed at its first look,
one of 41,438 checks on MSVC 6.0 and on Open Watcom 2. With the change
both passed all 41,438. The late wake of the earlier deadline fixture now
takes 40 ms, past the deadline and one clock step.

## An ED that is not served, and the restored mask

`TestIsoUnserved` leaves an isochronous ED unserved with two requests on
it. Polls up to a thousand frames late, and polls with HcFmNumber
unreadable, change nothing: both requests stay busy, their slots owned,
HeadP where it was and the ED without SKIP. A full ring answers busy and
writes nothing. Then one of three things ends it. The controller retires
the ITDs late, with DataOverrun: the requests complete with failed
packets, and the ring goes on after the hand-over. Or a cancel ends every
request as cancelled, and the ring takes 63 new requests. A request that
the controller retires during the cancel's wait ends with its own status.
Or the pipe is cancelled, closed and opened again. The requests are the
shared layer's, with no public callback to count.

A closed ring whose ITD was still on the done queue is freed by the next
close, an isochronous pipe's included.

A request whose first slot is free and second still owned is refused with
the first slot's descriptor unchanged.

In the UHCI suite delivery ON after a sleep restores a mask without
Resume Interrupt Enable. The handler leaves Resume Detect alone and claims
USB Error Interrupt.

| Suite | Failures before the change | Checks passed with it |
|---|---:|---:|
| test_ohci_ct | 19 of 41,861 | 41,861 |
| test_uhci_ct | 4 of 62,044 | 62,044 |

MSVC 6.0 and Open Watcom 2 gave the same figures with zero build
warnings. Resume also looks for a host halt just before it clears the
sleep marks. No fixture stops exactly between the last register wait and
that look.
