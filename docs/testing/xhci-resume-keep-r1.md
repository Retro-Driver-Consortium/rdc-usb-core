# Resume keep client observation

Design record 0082, section 2, pair R1. The build used the paired working
trees with the Windows pin at core 612c4094, the base of the draft. This
record describes the draft at contract 0.35. The lane pins the paired
Windows commit to the new core commit.

The core's enumctl unit already owns classification, invalidation and
replay. In hcdRkeepFlags, the core observes RdcuSvcDevClientState after
its controller and serial holds, then maps STARTED, SUSPENDED and BUSY
for both keep verdicts. The Windows provider retains its record-keyed
scan of every PDO sibling. The pinned Windows body at xHCI98
src/hcd_enum.c lines 6488-6508 stays on that side. The old seam entry
HcdPdoRkeepFlags leaves the host-name list, the private header and the
off provider. The generated part inventories retain all 415 entries and
579 state rows. ResumeKeepReady is private to the core.

## Host readings

Text check passed on 866 files.

| Scope | Result |
|---|---|
| Core build | All four kits built. The partial link names 148 undefined symbols per kit, including 85 in the xHCI host-name list, with zero unexpected names. |
| Contract compile | 22 legs passed across MSVC 6.0, WDK 7.1, Open Watcom 2 at both packings, NT 4 and Windows 2000. |
| Full core host suites | 151 passed with MSVC 6.0 and 151 with Open Watcom 2, zero failing legs. The enumctl suite reports 246 checks per compiler, fakehost 2664, and test_xhci_adapt 1665. |
| Pinned source | Range comparison 19 source files, 538 ranges, 1935 edits and zero failures. Whole-file comparison 107 files, 403177 tokens, 89 permitted regions and zero differences. Its self-test passed 97 checks. |
| Rules and fragments | 213 source files within the rules. All 51 fragments across 14 shared lists gather. |
| Altered copies | Fourteen changed core copies failed at run time. Removing or duplicating the client provider failed at link time. |

The enumctl suite drives every client word through the real mapping and
observes the two keep consumers. It checks the independent suspend and
function-wake facts, preserves busy non-storage resume and busy UAS
link keep, and refuses eligible busy BOT and UAS on resume. The walk
fixture exercises two initially kept roots, one refused root and one
departing slot record. It observes old-slot unlink, drains across
devices before settle, claims for both ring sets attempted before the
first restore looks at the link, release of a partial claim, 1000 ms absent-link
timeout, a withdrawal ticket, and Pending retirement after invalidation.
A separate case exercises the unproven DMA path before Pending retires.
The existing BOT and adapter suites run alongside these checks.

The altered cores exercise raw, swapped and missing bits, independent
suspend facts, a missing observation from each consumer, a blanket BUSY
veto, early settle, missed claim cleanup, DMA proof bypass and early
Pending retirement. The fakehost grid checks the allowed context and
lock combinations. Its lifetime cases reject the wrong host, a retired
handle and a lookup without protected presentation.

## Polled host follow-up

The Windows 9x boot Own build against core f2076371 stopped at link
with four unresolved services. The host already lacked ClockUnits,
RetryFacts and DevRequestsIdle, and R1 added DevClientState. After
adding the providers in Windows, the build linked 110 objects. The
map names exactly one definition of each service, all in rdcumsbh.obj.
The function-driver probe also linked from its pinned sources without
a core link. The probe and boot Own images each have zero imported
modules. The 9x host model passed 30162 checks in each of four
legs and caught 57 altered copies.

The core follow-up clarifies the work-only service's contract and
restores the request-idle context comments on the two compile and
harness providers. Contract 0.35 and the 415 entry and 579 state rows
carry through. The four kit builds and all 22 contract compile legs
passed. The full host run passed 151 legs on each of MSVC 6.0 and
Open Watcom 2, including 246 enumctl checks per compiler. The range
check covered 19 sources, 538 ranges and 1935 edits. The whole-file
comparison covered 107 files, 403177 tokens and 89 regions. Both gave
zero differences. Rules passed on 213 source files and all 51 fragments
gathered across 14 shared lists.

## Restore-path follow-up

The EP0 host suite drives hcdRkeepRestore and hcdRkeepDrop using the
core's link and PORTSC helpers. It scripts a connection on the last
link poll and a connection one poll too late. It exercises the same
boundary for USB2 reset and SuperSpeed hot and warm reset. The
controller model raises change bits independently of the driver's
writes. It checks acknowledgement before Enable Slot and reserves the
post-acknowledgement bits for ordinary inspection.

The suite checks a speed mismatch before Enable Slot, a root link rank
mismatch after Address Device, and changes to the last byte of either
the device or configuration descriptor. After matching identity and
replay it refuses CSC, PEC, loss of enable and an unreadable PORTSC.
A failed Disable Slot stays in the slot table with its DCBAA context
and requests recovery. A terminal controller takes the slotless drop
and gives up its ring claim. An outstanding withdrawal keeps the port
in Gone. After withdrawal and recovery, ordinary inspection starts
debouncing a newly connected device, which the fixture disconnects
during debounce.

| Scope | Result |
|---|---|
| Host suites | 151 legs per compiler, 302 total. The EP0 suite passes 1699 checks on each compiler, enumctl 246 and test_xhci_adapt 1665. |
| Altered copies | All 12 altered restore copies failed at run time. They shorten the link or reset bound, skip acknowledgement, bypass speed, rank or identity checks, ignore final PORTSC conditions, or bypass the withdrawal ticket. |
| Core build and contract compile | Four kits built. The partial link reports 148 expected names per kit, including 85 xHCI host names, with zero outside the contract. All 22 contract compile legs passed. |
| Pinned source | 19 sources, 538 ranges and 1935 edits, zero range failures. Whole-file comparison covered 107 files, 403177 tokens and 89 regions, zero differences. |
| Rules and fragments | 213 source files passed, with 415 entries and 579 state rows. All 51 fragments across 14 lists gathered. |
| Text | 866 files passed, including 16 checker self-test cases. |

## Integration with the configuration queue and selective suspend

Contract 0.35 follows 0.32, 0.33 and 0.34 in the header. The core's
Bulk-Only latch and reopen check the configuration queue under the
controller hold, alongside core pipe work and the host's request-idle
observation. The real queue suite checks that a parked request blocks
its device while another device remains idle, and that draining the
queue makes the first device idle again.

The restore fixture uses the new core-to-core selective-suspend hooks.
It checks one device-gone call under the controller hold for both the
quarantined-slot and slotless drops, and one unlocked root-port sample
during ordinary inspection. The enumctl fixture retains its DMA-proof
observation for the unproven path. ResumeKeepOn, ResumeKeepBot and
ResumeKeepPending remain in the part state list. ResumeKeepReady stays
private to the core.

| Scope | Result |
|---|---|
| Core build and contract compile | All four kits and 22 contract compile legs passed. The partial link reports 143 expected names per kit, including 73 xHCI host names. The adapter link has 55 contract names per kit. |
| Core host suites | A full rebuild passed 157 legs on each of MSVC 6.0 and Open Watcom 2. Per compiler, EP0 restore passed 1702 checks, enumctl 246, and the configuration queue 504. |
| Pinned source | 27 sources, 707 ranges and 2235 edits passed. The whole-file comparisons passed for 105 core files, 60 inherited host-suite files and 37 RDCUQUAL files. The 233 arrival hashes matched. |
| Rules, lists and text | 221 source files passed the rule check. The regenerated lists hold 389 entries and 500 state rows. All 57 fragments across 15 shared lists gathered. ASCII and CRLF check passed on 897 files. |

## Evidence still owed

The scripted multi-port walk proves drain and claim order on its failure
path. Success after full replay on multiple ports and a new presentation
after ordinary debounce remain for the split regression.

The release 2 DOS host advances its separate 0.25 core pin on its own
schedule. With the advanced core it supplies RdcuSvcDevClientState
from its live clients, or zero if it presents none. It also supplies
RdcuSvcClockUnits and RdcuSvcRetryFacts for retry, and
RdcuSvcDevRequestsIdle for any requests it owns outside the core.
A host without an additional request queue answers true. A host
using serial identity supplies the existing serial uniqueness hold
across presentations. No DOS build was run against the advanced pin.

The final split regression includes the guest readings.
