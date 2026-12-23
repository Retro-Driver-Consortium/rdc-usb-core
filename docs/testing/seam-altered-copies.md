# The interim seam's altered copies

What this is for: the interim seam's suites were shown to catch planted
faults, copies of a core or of the shared layer altered in one place, and
the records of `docs/testing/` that name those copies stand as they were
written. The suites went with the seam (record 0056, step 11). This table
gives each of those copies the check that catches the same fault now
(release 2, task 2.3-2), or says why there is none.

How to read it: the right column names a suite and the case or cases of it
that fail. The copies are made by the five scripts
`tests/test-common-seam-mutations.py`, `tests/test-uhci-seam-mutations.py`,
`tests/test-ohci-seam-mutations.py`, `tests/test-ehcia-seam-mutations.py` and
`tests/test-ehcib-seam-mutations.py`, whose judge, `tests/seam_mutations.py`,
requires the unaltered tree to pass and each copy to fail in the case named,
with MSVC 6.0 and Open Watcom 2. A fault the code no longer guards in one
place alone is altered in every place that guards it, so that the copy is
the fault and not a second guard's absence. The readings are in the five
seam-cases documents.

Three kinds of copy have no row here:

- copies of code that is no longer under `src/`: the scan and the table of controllers (`usbdisc.c`), the hand-back's walk over it, the interim xHCI core (`src/xhci-interim`), whose successor's copies are those of `tests/test-xhci-doorbell-mutations.py`, `tests/test-xhci-packetalign-mutations.py`, `tests/test-xhci-wait-mutations.py` and the xHCI records;
- copies of `src/common/usbsched.c`: `test_sched` runs that unit alone, was never a seam suite, and still catches each of them as [interrupt-intervals.md](interrupt-intervals.md) and [periodic-bandwidth.md](periodic-bandwidth.md) record;
- copies those records read with a suite that is still here, the contract's own (`test_ctlcommon`, `test_ctdev`, `test_front`, `test_uhci_ct`, `test_ohci_ct`, `test_ohci_ctm`, `test_ehci_ct`): among them the later EHCI copies of [bios-hand-back.md](bios-hand-back.md), from its section "EHCI after a failed ownership write" on.

## Interrupt intervals

[interrupt-intervals.md](interrupt-intervals.md): twenty copies, eight of them of `usbsched.c`.

| Old altered copy | Now caught by |
|---|---|
| UHCI: every frame list entry at the node of period one | `test_uhci_ctsched`: intervals, full and low speed |
| UHCI: the node's chain not unlinked at a close | `test_uhci_ctsched`: closes, a cancel and a reset |
| UHCI: every node linked to the node of period one | `test_uhci_ctsched`: intervals, full and low speed; closes, a cancel and a reset |
| OHCI: every HCCA entry at leaf 0 | `test_ohci_ctsched`: intervals, full and low speed |
| OHCI: the node's chain not unlinked at a close | `test_ohci_ctsched`: closes, a cancel and a reset |
| OHCI: the node of period one not linked to the isochronous head | `test_ohci_ctsched`: intervals, full and low speed; closes, a cancel and a reset |
| EHCI: the tree's S-mask 0 | `test_ehci_ctsched`: intervals, high speed and behind a transaction translator |
| EHCI: Mult left at 1 | `test_ehci_ctsched`: high-bandwidth endpoints |
| EHCI: S-mask 01h for every endpoint | `test_ehci_ctsched`: intervals, high speed and behind a transaction translator; high-bandwidth endpoints |
| EHCI: a split endpoint's start in any microframe | the placement since record 0022 is `usbsched.c`'s (`test_sched`); that the core writes it, `test_ehci_ctsched`: the S-mask and C-mask copies of this table |
| EHCI: a cancel relinking under the node of period one | `test_ehci_ctsched`: a cancel, a reset and closes |
| EHCI: the tree's overlay not halted | `test_ehci_ctsched`: intervals, high speed and behind a transaction translator |

## Periodic bandwidth

[periodic-bandwidth.md](periodic-bandwidth.md): twenty-five copies, thirteen of them of `usbsched.c`.

| Old altered copy | Now caught by |
|---|---|
| UHCI: a hub's status endpoint refused like any other | `test_uhci_ctsched`: a hub's status endpoint |
| UHCI: an isochronous endpoint not charged | `test_uhci_ctsched`: isochronous endpoints charged in every frame |
| UHCI: an isochronous charge not taken back | `test_uhci_ctsched`: isochronous endpoints charged in every frame |
| UHCI: the interrupt weight the packet size | `test_uhci_ctsched`: the frame's budget; a hub's status endpoint |
| OHCI: an isochronous endpoint not charged | `test_ohci_ctsched`: isochronous endpoints charged in every frame |
| OHCI: no host delay | `test_ohci_ctsched`: the frame's budget; a hub's status endpoint |
| EHCI: the C-mask 1Ch for every split endpoint | `test_ehci_ctsched`: intervals, high speed and behind a transaction translator; a translator's budget |
| EHCI: one budget for every translator | `test_ehci_ctsched`: a second translator |
| EHCI: a hub's device freed leaving its budget found | `test_ehci_ctsched`: a hub's device freed; a translator per port: the hub's device freed |
| EHCI: the multiplier left out of a high-speed weight | `test_ehci_ctsched`: the microframe's budget |
| EHCI: a split isochronous endpoint not charged | `test_ehci_ctsched`: a split isochronous stream |
| EHCI: a translator's budget freed while pipes are on it | `test_ehci_ctsched`: a close gives the translator's time back |

## Transfers on the register models

[register-model-transfers.md](register-model-transfers.md): thirty-five copies.

| Old altered copy | Now caught by |
|---|---|
| UHCI: the toggle after a TD not advanced | `test_uhci_ctsched`: a bulk IN ending in a short packet |
| UHCI: the queue left linked during a cancel | `test_uhci_ct`: interrupt part lifetime; interrupt admission during cancel |
| UHCI: a TD counted at its full length | `test_uhci_ctsched`: a control IN answered short |
| UHCI: an isochronous packet's Actual taken as asked | `test_uhci_ctsched`: an isochronous IN of four packets |
| UHCI: the release not checking the halt | `test_uhci_ct`: 0109 release loses halt proof |
| UHCI: the status stage sent as DATA0 | `test_uhci_ctsched`: a control IN with an 18-byte data stage; a control IN answered short |
| UHCI: no redirection to the status TD after a short packet | `test_uhci_ctsched`: a control IN answered short |
| UHCI: isochronous packets two frames apart | `test_uhci_ctsched`: an isochronous IN of four packets |
| UHCI: a stall reported as `USB_ERR_IO` | `test_uhci_ctsched`: a control request stalled, and the next; a bulk IN stalled |
| UHCI: every interrupt endpoint placed at period 1 | `test_uhci_ctsched`: intervals, full and low speed; closes, a cancel and a reset |
| UHCI: the toggle reset to DATA0 at a cancel | `test_uhci_ctsched`: a bulk OUT cancelled part-way |
| UHCI: babble reported as `USB_ERR_IO` | `test_uhci_ctsched`: a bulk IN given a packet longer than its TD |
| OHCI: bulk TDs forced to DATA0 | `test_ohci_ctsched`: a second bulk IN, its toggle from the carry; bulk OUT |
| OHCI: a short packet's length counted as the TD's | `test_ohci_ctsched`: a control IN answered short; a bulk IN ending in a short packet |
| OHCI: the ED not skipped at a cancel | `test_ohci_ctsched`: a bulk OUT cancelled part-way; a bulk OUT cancelled before it moved a packet |
| OHCI: an isochronous IN's length not read from its PSW | `test_ohci_ctsched`: an isochronous IN |
| OHCI: the reset state not checked at the release | `test_ohci_ct`: 0109 release loses halt proof |
| OHCI: the control status stage sent as DATA0 | `test_ohci_ctsched`: a control IN with a data stage; a control IN answered short |
| OHCI: the control list's filled bit never written | `test_ohci_ctsched`: a control IN with a data stage; a control IN answered short |
| OHCI: no `EdCarryFromHead` at a cancel | `test_ohci_ctsched`: a bulk OUT cancelled part-way; a bulk OUT cancelled before it moved a packet |
| OHCI: the carry taken from a TD whose T's MSB is clear | `test_ohci_ctsched`: a bulk OUT cancelled before it moved a packet |
| OHCI: after an error the halted ED's head not moved past | `test_ohci_ctsched`: a control request the device does not support |
| OHCI: DataOverrun not reported as babble | `test_ohci_ctsched`: a bulk IN given a packet longer than its buffer left |
| OHCI: the head TD taken only while it reads NotAccessed | `test_ohci_ctsched`: a bulk OUT cancelled part-way; a bulk OUT cancelled before it moved a packet |
| OHCI: only TDs reading NotAccessed taken back | `test_ohci_ctsched`: a bulk OUT cancelled part-way |
| EHCI: the short-packet path resetting the toggle | `test_ehci_ctsched`: a bulk IN of three packets, the last short; a bulk IN of three qTDs, short in the second |
| EHCI: the overlay's toggle not kept | `test_ehci_ctsched`: a cancel part-way through a bulk OUT of three qTDs |
| EHCI: Actual not taken from Total Bytes left | `test_ehci_ctsched`: a bulk IN of three packets, the last short; a bulk IN of three qTDs, short in the second |
| EHCI: a cancel without `QhIdle` | `test_ehci_ctsched`: a cancel part-way through a bulk OUT of three qTDs |
| EHCI: a cancel without `QhUnlink` | `test_ehci_ctsched`: a cancel part-way through a bulk OUT of three qTDs |
| EHCI: an isochronous IN's Actual taken as asked | `test_ehci_ctsched`: an isochronous IN, a packet every microframe |
| EHCI: an IN qTD's alternate pointer T | `test_ehci_ctsched`: a bulk IN of three qTDs, short in the second |
| EHCI: an iTD's slot ignoring the period | `test_ehci_ctsched`: an isochronous OUT, a packet every frame |
| EHCI: babble reported as `USB_ERR_IO` | `test_ehci_ctsched`: a bulk IN of 100 bytes, the device sending 512 |

## The zero-length packet

[zero-length-packet.md](zero-length-packet.md): forty-five copies, thirteen of them of the interim xHCI core (code gone) and one OHCI copy that passed as equivalent then.

| Old altered copy | Now caught by |
|---|---|
| `UsbXferZlp` without its test of `ZeroPacket` | `test_uhci_ctsched`: the rule; a bulk OUT of whole packets, the flag clear |
| without its test of the direction | `test_uhci_ctsched`: the rule; a bulk IN of whole packets with the flag |
| taking every pipe but isochronous | `test_uhci_ctsched`: the rule |
| taking every pipe but control | `test_uhci_ctsched`: the rule |
| taking bulk pipes only | `test_uhci_ctsched`: the rule; an interrupt OUT of two packets with the flag |
| without its test of a length of 0 | `test_uhci_ctsched`: the rule; a bulk OUT of length 0 with the flag |
| without its test of whole packets | `test_uhci_ctsched`: the rule; a bulk OUT with a short last packet and the flag |
| without its test of a `MaxPacket` of 0 | `test_uhci_ctsched`: the rule |
| taking only a `ZeroPacket` of 1 | `test_uhci_ctsched`: the rule |
| UHCI: an interrupt pipe of two TDs | `test_uhci_ctsched`: an interrupt OUT of two packets with the flag |
| UHCI: its toggle not the next | `test_uhci_ctsched`: a bulk OUT of 2 packets of 64 bytes with the flag; a bulk OUT of 64 packets of 64 bytes with the flag |
| UHCI: an IN | `test_uhci_ctsched`: a bulk OUT of 1 packets of 64 bytes with the flag; a bulk OUT of 2 packets of 64 bytes with the flag |
| UHCI: of 1 byte | `test_uhci_ctsched`: a bulk OUT of 1 packets of 64 bytes with the flag; a bulk OUT of 2 packets of 64 bytes with the flag |
| UHCI: with short packet detect | `test_uhci_ctsched`: a bulk OUT of 1 packets of 64 bytes with the flag; a bulk OUT of 2 packets of 64 bytes with the flag |
| UHCI: no zero-length TD | `test_uhci_ctsched`: a bulk OUT of 1 packets of 64 bytes with the flag; a stall on the zero-length TD |
| UHCI: the room test one TD late | `test_uhci_ct`: full queue and held request |
| OHCI: none appended, marked queued | `test_ohci_ctparts`: the zero-length packet, no budget: a bulk OUT of 4,096 bytes; the zero-length packet, the budget 32: an OUT of 31 packets |
| OHCI: the part of its own appending a second TD of 0 bytes | `test_ohci_ctparts`: the zero-length packet, the budget 32: an OUT of 32 packets |
| OHCI: the OUT packet budget not consulted | `test_ohci_ctparts`: the zero-length packet, the budget 32: an OUT of 32 packets; the zero-length packet, the budget 32: an OUT of 64 packets |
| OHCI: the budget's test one step late | `test_ohci_ctparts`: the zero-length packet, the budget 32: an OUT of 32 packets |
| OHCI: the free TD not consulted | `test_ohci_ctparts`: the zero-length packet, no budget: the data in every free TD |
| OHCI: `CheckEd` queuing no part for it | `test_ohci_ctparts`: the zero-length packet, the budget 32: an OUT of 32 packets; the zero-length packet, the budget 32: an OUT of 64 packets |
| OHCI: its toggle DATA0 from the TD, not the carry | `test_ohci_ctparts`: the zero-length packet, no budget: a bulk OUT of 4,096 bytes; the zero-length packet, the budget 32: an OUT of 31 packets |
| OHCI: an IN | `test_ohci_ctparts`: the zero-length packet, no budget: a bulk OUT of 4,096 bytes; the zero-length packet, the budget 32: an OUT of 31 packets |
| EHCI: an interrupt pipe of two qTDs | `test_ehci_ctsched`: an interrupt OUT of 32,768 bytes from a page boundary with the flag; an interrupt OUT of all the pipe's qTDs with the flag |
| EHCI: built by `FillTdX` from offset `Length` | `test_ehci_ctsched`: a page list whose data ends at a page's end, with the flag |
| EHCI: an IN | `test_ehci_ctsched`: a bulk OUT of 1024 bytes at 512 a packet with the flag; a stall on the zero-length qTD |
| EHCI: the interrupt on completion left on the last data qTD too | `test_ehci_ctsched`: a bulk OUT of 32768 bytes at 512 a packet with the flag; a page list whose data ends inside a page, with the flag |
| EHCI: with a data toggle of its own | `test_ehci_ctsched`: a bulk OUT of 1024 bytes at 512 a packet with the flag |
| EHCI: no zero-length qTD | `test_ehci_ctsched`: a bulk OUT of 1024 bytes at 512 a packet with the flag; a stall on the zero-length qTD |
| EHCI: of 1 byte | `test_ehci_ctsched`: a bulk OUT of 1024 bytes at 512 a packet with the flag |

## The control data stage in parts

[control-data-split.md](control-data-split.md): the thirty-three copies of its host tests. Its harness copies, and those of `tests/test-queue-uhci-mutations.py`, are as they were.

| Old altered copy | Now caught by |
|---|---|
| EHCI: four qTDs a control pipe | `test_ehci_ctsplit`: every length and offset, high speed, packets of 64; a stage the six qTDs cannot hold, at the core |
| EHCI: five | `test_ehci_ctsplit`: every length and offset, high speed, packets of 64; a stage the six qTDs cannot hold, at the core |
| EHCI: a qTD of 5001h less the offset | `test_ehci_ctsplit`: every offset, packets of 8 |
| EHCI: of 4000h | `test_ehci_ctsplit`: a short packet in each data qTD, high speed; every offset, packets of 64 |
| EHCI: no cut at whole packets | `test_ehci_ctsplit`: every offset, packets of 64 |
| EHCI: the toggle never flipped | `test_ehci_ctsplit`: 65,472 bytes at the WDM host's offset; every length and offset, full speed, packets of 64 |
| EHCI: flipped at each qTD | `test_ehci_ctsplit`: every length and offset, full speed, packets of 64 |
| EHCI: flipped after an even number of packets | `test_ehci_ctsplit`: every length and offset, full speed, packets of 64 |
| EHCI: the alternate next on the first data qTD only | `test_ehci_ctsplit`: a short packet in each data qTD, high speed; 65,472 bytes at the WDM host's offset |
| EHCI: on the last only | `test_ehci_ctsplit`: a short packet in each data qTD, high speed; 65,472 bytes at the WDM host's offset |
| EHCI: one data qTD fewer counted | `test_ehci_ctsplit`: a short packet in each data qTD, high speed; every length and offset, full speed, packets of 16 |
| EHCI: no jump to STATUS after a short packet | `test_ehci_ctsplit`: a short packet in each data qTD, high speed |
| EHCI: a jump past STATUS | `test_ehci_ctsplit`: a short packet in each data qTD, high speed; a short packet in each data qTD, full speed |
| EHCI: Actual of the first data qTD | `test_ehci_ctsplit`: every length and offset, high speed, packets of 64; a failure in each data qTD, high speed |
| EHCI: the qTDs passed over left Active | `test_ehci_ctsplit`: a short packet in each data qTD, high speed; a short packet in each data qTD, full speed |
| EHCI: no refusal of a stage too long | `test_ehci_ctsplit`: a stage the six qTDs cannot hold, at the core |
| EHCI: the refusal one qTD late | `test_ehci_ctsplit`: a stage the six qTDs cannot hold, at the core; 65,472 bytes at the WDM host's offset |
| EHCI: DATA0 first | `test_ehci_ctsplit`: 2,048 bytes as before the split; every length and offset, low speed, packets of 8 |
| OHCI: a TD of 2001h less the offset | `test_ohci_ctparts`: every length and offset, budget 0, packets of 8; every length and offset, budget 0, packets of 16 |
| OHCI: of 1000h | `test_ohci_ctparts`: every length and offset, budget 0, packets of 8; every length and offset, budget 0, packets of 16 |
| OHCI: no cut at whole packets | `test_ohci_ctparts`: every length and offset, budget 0, packets of 8; every length and offset, budget 0, packets of 16 |
| OHCI: the rounding from the room | `test_ohci_ctparts`: every length and offset, budget 3, packets of 8; every length and offset, budget 3, packets of 16 |
| OHCI: DATA1 in every part | `test_ohci_ctparts`: a control OUT of 2,048 bytes under the budget 3; every length and offset, budget 0, packets of 32 |
| OHCI: STATUS never marked queued | `test_ohci_ctsched`: a control IN with a data stage; a control IN answered short |
| OHCI: marked with the SETUP | `test_ohci_ctparts`: a control OUT of 2,048 bytes under the budget 32; a control OUT of 2,048 bytes under the budget 9 |
| OHCI: a short packet not ending the data | `test_ohci_ctsched`: a control request the device does not support; a second bulk IN, its toggle from the carry |
| OHCI: Actual of the last part | `test_ohci_ctparts`: a bulk OUT of 64 KB under the budget 32; a bulk OUT of 64 KB not page aligned under the budget 32 |
| OHCI: a SETUP in each part | `test_ohci_ctparts`: a control OUT of 2,048 bytes under the budget 32; a control OUT of 2,048 bytes under the budget 9 |
| OHCI: no buffer rounding | `test_ohci_ctparts`: 2,048 bytes as before the split; every length and offset, budget 0, packets of 8 |
| OHCI: the continuation as before | `test_ohci_ctparts`: a control OUT of 2,048 bytes under the budget 3; every length and offset, budget 0, packets of 32 |
| OHCI: a part queued while a cancel waits | `test_ohci_ctparts`: a deferred run during the cancel's wait, the first part retired; a cancel at each point |
| `usbxfer.c`: no refusal above 65,535 bytes | `test_ehci_ctsplit`: what UsbSubmit refuses |
| `usbxfer.c`: no refusal of a page list | `test_ehci_ctsplit`: what UsbSubmit refuses |

## OHCI's OUT packet budget and done queue

[ohci-out-packet-budget.md](ohci-out-packet-budget.md), thirteen copies; [ohci-done-queue.md](ohci-done-queue.md), two.

| Old altered copy | Now caught by |
|---|---|
| the setting not read | `test_ohci_ctparts`: a bulk OUT of 64 KB under the budget 32 |
| a budget of 1 or 2 not raised to 3 | `test_ohci_ctparts`: the setting 1; the setting 2 |
| a poll during the cancel's wait queues the next part | `test_ohci_ctparts`: a deferred run during the cancel's wait, the first part retired |
| the bytes of the parts retired not carried | `test_ohci_ctparts`: a bulk OUT of 64 KB under the budget 32; a bulk OUT of 64 KB not page aligned under the budget 32 |
| a later control data part queued DATA1 | `test_ohci_ctparts`: a control OUT of 2,048 bytes under the budget 3; every length and offset, budget 0, packets of 32 |
| the STATUS queued in every control part | `test_ohci_ctparts`: a control OUT of 2,048 bytes under the budget 32; a control OUT of 2,048 bytes under the budget 9 |
| no steps kept for the SETUP and the STATUS | `test_ohci_ctparts`: a control OUT of 2,048 bytes under the budget 9 |
| IN transfers split as well | `test_ohci_ctparts`: a bulk IN of 64 KB under the budget 32 |
| a part continued before the done queue returns its TDs | `test_ohci_ctparts`: a part not continued before its TDs come back |
| a part one byte past a multiple of the packet size | `test_ohci_ctparts`: a bulk OUT of 64 KB under the budget 32; a bulk OUT of 64 KB not page aligned under the budget 32 |
| the SETUP queued in every control part | `test_ohci_ctparts`: a control OUT of 2,048 bytes under the budget 32; a control OUT of 2,048 bytes under the budget 9 |
| a cancelled transfer completed with the bytes of the parts retired | `test_ohci_ctparts`: a deferred run during the cancel's wait, the first part retired; a cancel at each point |
| only the first TD of a part waited for | `test_ohci_ctparts`: a part of two TDs, its TDs back at two write-backs |
| the done queue: completion from the ED's head alone | `test_ohci_ctdone`: the ED's head at its tail before the done queue is written |
| the done queue: a TD still out reused | `test_ohci_ctparts`: the zero-length packet, no budget: TDs held out on the done queue |

## The firmware's hand-back

[bios-hand-back.md](bios-hand-back.md). M1 to M25 altered `usbdisc.c`'s walk over the controllers, gone: each host's own order of its controllers now calls `RdcuCtlBiosReturn` for each. X and the xHCI rows of R are the interim xHCI core's.

| Old altered copy | Now caught by |
|---|---|
| U1 no global reset | `test_uhci_ctirq`: the global reset |
| U2 global reset 5 ms | `test_uhci_ctirq`: the global reset |
| U3 global reset before the halt | `test_uhci_ctirq`: the global reset |
| U4 noted after the first write | `test_uhci_ctirq`: the lifecycle: the take-over; the lifecycle: a restart that finds the marks clear |
| U5 Saved and Legsup at every start | `test_uhci_ctirq`: the lifecycle: a restart that finds the marks clear; the lifecycle: the hand-back |
| U6 Owed cleared by a start | `test_uhci_ctirq`: the lifecycle: a restart that finds the marks clear; the lifecycle: a restart refused before its take-over |
| U7 Acquired not cleared by a start | `test_uhci_ctirq`: the lifecycle: a restart that finds the marks clear; the lifecycle: a further start that takes nothing |
| U8 Returned not cleared by a start | `test_uhci_ctirq`: the lifecycle: a further start that takes nothing |
| U9 the enables' mask 0Fh | `test_uhci_ctirq`: a later start finds the firmware's enables |
| U10 no reset at the hand-back | `test_uhci_ctirq`: the lifecycle: the hand-back; HCRESET that never clears |
| U11 the ports not written | `test_uhci_ctirq`: the lifecycle: the hand-back |
| U12 the ports left enabled | `test_uhci_ctirq`: the lifecycle: the hand-back |
| U13 the Command register after LEGSUP | `test_uhci_ctirq`: the lifecycle: the hand-back; all ones from the Command register alone |
| U14 the Command register not put back | `test_uhci_ctirq`: the lifecycle: the hand-back; all ones from the Command register alone |
| U15 bus mastering left on | `test_uhci_ctirq`: the lifecycle: the hand-back |
| U16 the enables written back | `test_uhci_ctirq`: the lifecycle: the hand-back; the lifecycle: a further start that takes nothing |
| U17 no 8F00h first | `test_uhci_ctirq`: the lifecycle: the hand-back |
| U18 a schedule register written | `test_uhci_ctirq`: the lifecycle: the hand-back |
| U19 bus mastering kept at a failed reset | `test_uhci_ctirq`: HCRESET that never clears; HCRESET that never clears: a second call |
| U20 offered after a failed reset | `test_uhci_ctirq`: HCRESET that never clears |
| U21 Owed kept after the hand-back | `test_uhci_ctirq`: the lifecycle: the hand-back; the lifecycle: a second hand-back |
| U22 Returned not set | `test_uhci_ctirq`: the lifecycle: the hand-back |
| U23 the outcome another | `test_uhci_ctirq`: the lifecycle: the hand-back; HCRESET that never clears: a second call |
| U24 a hand-back with nothing owed | `test_uhci_ctirq`: the lifecycle: a second hand-back; the lifecycle: a further start that takes nothing |
| U25 a sleep in the hand-back | `test_uhci_ctirq`: HCRESET that never clears |
| U26 all ones not refused | `test_uhci_ctirq`: all ones at the hand-back |
| U27 the table without BiosReturn | gone: the contract's entry calls the core's hand-back itself, not through the table |
| U28 the helper's failure ignored | `test_uhci_ctirq`: all ones from the Command register alone |
| U29 the helper going on after all ones | `test_uhci_ctirq`: all ones from the Command register alone |
| U30 all ones in the reset's wait not refused | `test_uhci_ctirq`: all ones in the reset's wait |
| O1 Saved not noted | `test_ohci_ctirq`: the lifecycle: the take-over; the lifecycle: a restart with InterruptRouting already clear |
| O2 Saved at every start | `test_ohci_ctirq`: the lifecycle: a restart with InterruptRouting already clear |
| O3 Owed not set by the take-over | `test_ohci_ctirq`: the lifecycle: the take-over |
| O4 Offered not cleared by the take-over | `test_ohci_ctirq`: answered after the call returned, then a start; a start with Offered set, answered just after its first read |
| O5 Acquired not set | `test_ohci_ctirq`: released, OwnershipChange left clear by the firmware; released, OwnershipChange left set by the firmware |
| O6 a start ignores an outstanding request | `test_ohci_ctirq`: answered after the call returned, then a start; a start with Offered set, answered just after its first read |
| O7 the outstanding request waited 100 ms | `test_ohci_ctirq`: a start with Offered set and no answer in 1,000 ms |
| O8 a start masks before the request | `test_ohci_ctirq`: answered after the call returned, then a start; a start with Offered set, answered just after its first read |
| O9 Offered kept after no answer at a start | `test_ohci_ctirq`: a start with Offered set and no answer in 1,000 ms |
| O10 Returned not cleared by a start | `test_ohci_ctirq`: the firmware answering late, then a start takes it again |
| O11 no step 0 | `test_ohci_ctirq`: the firmware answering late, then a retry; the firmware answering late, then a start takes it again |
| O12 a retry repeats every step | `test_ohci_ctirq`: never answering, then a retry |
| O13 HcControl not reset | `test_ohci_ctirq`: the lifecycle: the hand-back, answered within the bound |
| O14 the interrupts not masked | `test_ohci_ctirq`: the lifecycle: the hand-back, answered within the bound |
| O15 the status not cleared | `test_ohci_ctirq`: the lifecycle: the hand-back, answered within the bound |
| O16 MasterInterruptEnable before the masks | `test_ohci_ctirq`: the lifecycle: the hand-back, answered within the bound; all ones from the Command register alone |
| O17 the Command register after the request | `test_ohci_ctirq`: the lifecycle: the hand-back, answered within the bound; all ones from the Command register alone |
| O18 memory decoding not kept | `test_ohci_ctirq`: memory decoding kept on for the polls |
| O19 OwnershipChange not enabled | `test_ohci_ctirq`: the lifecycle: the hand-back, answered within the bound; the firmware answering just after the last poll |
| O20 HceControl written | `test_ohci_ctirq`: the lifecycle: the hand-back, answered within the bound; the firmware answering just after the last poll |
| O21 the masks written again at the timeout | `test_ohci_ctirq`: the firmware answering just after the last poll; the firmware answering late, then a retry |
| O22 a poll of ten | `test_ohci_ctirq`: the firmware answering just after the last poll; the firmware answering late, then a retry |
| O23 a sleep in the poll | `test_ohci_ctirq`: the lifecycle: the hand-back, answered within the bound |
| O24 Offered not set at the offer | `test_ohci_ctirq`: the firmware answering just after the last poll; answered after the call returned, then a retry |
| O25 Owed kept when taken | `test_ohci_ctirq`: the lifecycle: the hand-back, answered within the bound; the firmware answering late, then a retry |
| O26 Returned not set | `test_ohci_ctirq`: the lifecycle: the hand-back, answered within the bound |
| O27 all ones not refused | `test_ohci_ctirq`: all ones at the hand-back |
| O28 a hand-back with nothing owed | `test_ohci_ctirq`: InterruptRouting never set, USBRESET; InterruptRouting never set, USBOPERATIONAL (a BIOS driver) |
| O29 the table without BiosReturn | gone, as U27 |
| O30 a software reset in the hand-back | `test_ohci_ctirq`: the lifecycle: the hand-back, answered within the bound |
| O31 USBRESET not held | `test_ohci_ctirq`: the lifecycle: the hand-back, answered within the bound |
| O32 USBRESET held 10 ms | `test_ohci_ctirq`: the lifecycle: the hand-back, answered within the bound |
| O33 the helper's failure ignored | `test_ohci_ctirq`: all ones from the Command register alone |
| O34 the helper going on after all ones | `test_ohci_ctirq`: all ones from the Command register alone |
| O35 all ones in the poll not refused | `test_ohci_ctirq`: all ones in the poll after the request |
| O36 all ones in the poll taken as routed | `test_ohci_ctirq`: all ones in the poll after the request |
| E1 Saved not noted | `test_ehci_ctchip`: the lifecycle: the take-over; the lifecycle: a restart's take-over |
| E2 Saved at every take-over | `test_ehci_ctchip`: a first take-over ended in the release's wait: the next; a first take-over ended at USBLEGCTLSTS: the next |
| E3 Owed not set by the take-over | `test_ehci_ctchip`: the lifecycle: the take-over; the lifecycle: a restart's take-over |
| E4 Acquired not set | `test_ehci_ctchip`: the lifecycle: the take-over; the lifecycle: a restart's take-over |
| E5 taken only from a BIOS that owned it | `test_ehci_ctchip`: EhciStart on an SB600; EhciStart on a VT6212, started again |
| E6 Noted not set | `test_ehci_ctchip`: a first take-over ended in the release's wait; a first take-over ended in the release's wait: the next |
| E7 Acquired not cleared by a start | `test_ehci_ctchip`: the lifecycle: a restart that fails before its take-over |
| E8 Owed cleared by a start | `test_ehci_ctchip`: the lifecycle: a restart that fails before its take-over; the lifecycle: the hand-back, bit 13 set |
| E9 no capability check | `test_ehci_ctchip`: no capability |
| E10 nothing owed not refused | `test_ehci_ctchip`: the lifecycle: a second hand-back |
| E11 HCRESET without HCHalted | `test_ehci_ctchip`: running at the hand-back; running at the hand-back, the Command register all ones |
| E12 no reset | `test_ehci_ctchip`: the lifecycle: the hand-back, bit 13 set; HCRESET that never clears |
| E13 offered after a failed reset | `test_ehci_ctchip`: HCRESET that never clears; HCRESET that never clears: a second call |
| E14 bus mastering kept at a failed reset | `test_ehci_ctchip`: HCRESET that never clears |
| E15 the Command register after the offer | `test_ehci_ctchip`: the lifecycle: the hand-back, bit 13 set; bit 13 clear |
| E16 the Command register not put back | `test_ehci_ctchip`: the lifecycle: the hand-back, bit 13 set; all ones from the Command register alone |
| E17 OS Owned cleared only with bit 13 | `test_ehci_ctchip`: bit 13 clear |
| E18 OS Owned not cleared | `test_ehci_ctchip`: the lifecycle: the hand-back, bit 13 set; a first take-over ended in the release's wait: the hand-back |
| E19 the outcome ignores bit 13 | `test_ehci_ctchip`: bit 13 clear |
| E20 a write after the offer | `test_ehci_ctchip`: the lifecycle: the hand-back, bit 13 set; bit 13 clear |
| E21 Owed kept | `test_ehci_ctchip`: the lifecycle: the hand-back, bit 13 set |
| E22 Returned not set | `test_ehci_ctchip`: the lifecycle: the hand-back, bit 13 set |
| E23 all ones not refused | `test_ehci_ctchip`: all ones at the hand-back |
| E23 the same, at USBSTS | `test_ehci_ctchip`: all ones from the operational registers only |
| E24 a sleep in the reset's wait | `test_ehci_ctchip`: the lifecycle: the hand-back, bit 13 set |
| E25 the table without BiosReturn | gone, as U27 |
| E26 the reset's wait of one stall | `test_ehci_ctchip`: the lifecycle: the hand-back, bit 13 set; the lifecycle: a second hand-back |
| E27 USBLEGCTLSTS all ones not refused | `test_ehci_ctchip`: all ones from USBLEGCTLSTS alone at the hand-back |
| E28 the helper's failure ignored | `test_ehci_ctchip`: all ones from the Command register alone |
| E29 the helper going on after all ones | `test_ehci_ctchip`: all ones from the Command register alone |
| E30 all ones in the reset's wait not refused | `test_ehci_ctchip`: all ones in the reset's wait |
| R1 EHCI's `Noted` set only at the end of the take-over | `test_ehci_ctchip`: a first take-over ended in the release's wait; a first take-over ended in the release's wait: the next |
| R2 EHCI's CAPLENGTH not refused | `test_ehci_ctchip`: all ones from CAPLENGTH alone |
| R4 EHCI's `Acquired` and `Owed` set only after the release's wait | `test_ehci_ctchip`: a first take-over ended in the release's wait |
| R5 EHCI's Command register at a failed reset passing over all ones | `test_ehci_ctchip`: HCRESET that never clears, the Command register all ones; running at the hand-back, the Command register all ones |
| R7 UHCI's, the same | `test_uhci_ctirq`: HCRESET that never clears, the Command register all ones |

## Interrupts, removals and the switch

[irq-claim-on-dev.md](irq-claim-on-dev.md), fourteen copies, four of them of the interim xHCI core; [interrupt-switch.md](interrupt-switch.md), twenty-two, four of them of the interim xHCI core; [failed-controller-and-removed-fence.md](failed-controller-and-removed-fence.md); [uhci-ohci-removed-kept.md](uhci-ohci-removed-kept.md); [review-fixes-core.md](review-fixes-core.md).

| Old altered copy | Now caught by |
|---|---|
| UHCI's poll on all ones not setting `Removed` | `test_uhci_ctirq`: all ones, on the line; all ones, polled |
| the mark cleared again just after it is set | `test_uhci_ctirq`: all ones, on the line; all ones, polled |
| UHCI's handler claiming with interrupts off | `test_uhci_ctirq`: the transaction causes in USBSTS, polled; a host system error, polled |
| UHCI's handler claiming all ones | `test_uhci_ctirq`: all ones, on the line |
| OHCI's poll on all ones not setting `Removed` | `test_ohci_ctirq`: all ones, on the line; all ones, polled |
| the all-ones test of OHCI's poll removed | `test_ohci_ctirq`: all ones, on the line; all ones, polled |
| EHCI's poll on all ones not setting `Removed` | `test_ehci_ctirq`: all ones, on the line; all ones, polled |
| EHCI's handler claiming causes not enabled | `test_ehci_ctirq`: status bits USBINTR does not enable, on the line |
| EHCI's handler claiming all ones | `test_ehci_ctirq`: all ones, on the line |
| `UsbSubmit` not refusing a removed controller | `test_uhci_ctirq`: all ones once, then the registers back, on the line; all ones once, then the registers back, polled |
| the controller tested before the lock, in line and by the second thread | `test_ct_irqthread`: the switch on, a poll that fails the controller, the PCI line enabled; the switch on, a poll that fails the controller, before lock 2 |
| no unwind of the PIRQ enable, both | `test_ct_irqthread`: the switch on, a poll that fails the controller, lock 1 taken; the switch on, a poll that fails the controller, lock 1 let go |
| the switch on and the switch off outside the interrupt exclusion, both | `test_ct_irqthread`: the switch on, a handler in progress; the switch off, a handler in progress |
| the PCI half of the switch off not tested against a removal, both | `test_ct_irqthread`: the switch off, a poll that finds the controller gone, before lock 2 |
| the pending read outside the exclusion | `test_ct_irqthread`: the watchdog's read, a handler in progress |
| the shared layer live only after the lock is released | `test_ct_irqthread`: the switch on, a poll that finds nothing, lock 2 let go |
| OHCI: the poll walking at first sight, no count | `test_ohci_ctdone`: the watchdog: the line masked, a timer poll every millisecond; the watchdog: the line delivered, every poll ahead of the handler by 5 ms |
| OHCI: the poll counting at first sight | `test_ohci_ctdone`: the watchdog: the line delivered, every poll ahead of the handler by 5 ms; the watchdog: the line delivered, every poll ahead of the handler by 19 ms |
| OHCI: the poll never counting | `test_ohci_ctdone`: the watchdog: the line masked, a timer poll every millisecond; the watchdog: the line delivered, the handler held past the threshold |
| OHCI: a threshold of more than 20 | `test_ohci_ctdone`: the threshold: a 16 ms clock, one step after first sight; the threshold: a 1 ms clock, 35 after first sight |
| OHCI: the note cleared only by the poll | `test_ohci_ctdone`: the note: queue A walked by EdWaitBack, queue B aged from its own sight |
| a look sooner than 100 ms counted | `test_uhci_ctirq`: not delivered: the move and after |
| the interrupt entry in place of the pending step | `test_uhci_ctirq`: not delivered: the move and after; not delivered: a claim between the looks clears the run |
| the storm compared by the quotient | `test_uhci_ctirq`: the watchdog's move against a poll that marks the controller removed; a storm: 20,001 claims in 100 ms |
| the poll only logging a fatal error: UHCI | `test_uhci_ctirq`: a host system error, polled; a host controller process error, polled |
| the same: OHCI | `test_ohci_ctirq`: the causes left for the poll, polled; an UnrecoverableError taken by the handler, logged by the poll |
| the same: EHCI | `test_ehci_ctirq`: a host system error taken by the handler, on the line; a fatal error, on the line |
| no fence asked for a removed controller | `test_ehci_ctirq`: a controller marked removed; a controller marked removed, the host unable to fence it |
| the halt at the host's request answered as proven: UHCI | `test_uhci_ctirq`: a fatal error, on the line, the host's halt not seen first; a fatal error, polled, the host's halt not seen first |
| the same: OHCI | `test_ohci_ctirq`: a fatal error, on the line, the host's halt not seen first; a fatal error, polled, the host's halt not seen first |
| the same: EHCI | `test_ehci_ctirq`: a fatal error, on the line, the halt never seen; a fatal error, polled, the halt never seen |
| a removed controller stopped without its memory kept: UHCI, OHCI | `test_uhci_ctirq`: all ones, on the line |
| all ones at the stop, at the release: UHCI | `test_uhci_ctirq`: all ones at the stop, not marked removed |
| the same: OHCI | `test_ohci_ctirq`: all ones at the release |
| every controller marked kept at the shutdown | gone: the shutdown was `usbdisc.c`; a stop proven frees, `test_uhci_ct` and `test_ohci_ct` |
| memory given back at a close after a halt not seen: UHCI | `test_uhci_ctirq`: all ones once, then the registers back, on the line; all ones once, then the registers back, polled |
| the same: OHCI | `test_ohci_ctdone`: an isochronous pipe closed while its ITD is in the done queue |
| OHCI: an unlink writing after the host's halt | `test_ohci_ctirq`: the host's halt while a bulk endpoint's unlink sleeps |
| EHCI: the doorbell's write of `USBCMD` undoing a halt made between its read and its write | `test_ehci_ctirq`: halted at the host's request between the doorbell's read and write of USBCMD |
| EHCI: beside it, the guard now ahead of that write: a doorbell rung after the host's halt | `test_ehci_ct`: doorbell |
| EHCI: a removed controller's interrupt pipe proven free | `test_ehci_ctirq`: a controller marked removed, a transfer on client pages on an interrupt pipe, fenced |
| OHCI: a closed ED listed only after the unlock | `test_ohci_ctdone`: a close while a poll walks the done queue |
| OHCI: an unknown address held one walk | `test_ohci_ctdone`: a done queue naming no descriptor of ours |
| bus mastering at the reset, at Run/Stop and at a start refused: UHCI | `test_uhci_ctirq`: bus mastering at the start |
| the same: OHCI | `test_ohci_ctirq`: bus mastering at the start |
| the same: EHCI | `test_ehci_ctirq`: a controller found running that halts |

## EHCI: the chips, the companions, the doorbell

[ehci-chip-fixes.md](ehci-chip-fixes.md), eighteen copies, two of them of discovery's rule (gone from `src/`); [ehci-companion-mode.md](ehci-companion-mode.md), [ehci-proposals.md](ehci-proposals.md), [ehci-ownership-smi.md](ehci-ownership-smi.md), [ehci-unanswered-doorbell.md](ehci-unanswered-doorbell.md).

| Old altered copy | Now caught by |
|---|---|
| 1002:4396 fixed whatever the SMBus says | `test_ehci_ctchip`: SB700 1002:4396, SMBus revision 39h; SB700 1002:4396, SMBus revision 3Ch |
| the SMBus scan on bus 0 alone | `test_ehci_ctchip`: SB700 1002:4396, no SMBus function, RdcUsbMaxPciBus at its default; SB700 1002:4396, SMBus on bus 3 |
| the scan reading functions 1 to 7 of every device | `test_ehci_ctchip`: SB700 1002:4396, an alias at function 3 of a single-function device |
| VT6212 at any revision | `test_ehci_ctchip`: VT6212 revision 70h |
| VT6212's 4Bh written when bit 5 is set | `test_ehci_ctchip`: VT6212, bit 5 already set |
| 53h written as 08h, the other bits lost | `test_ehci_ctchip`: SB600 1002:4386 |
| the call moved after the BIOS hand-off | `test_ehci_ctchip`: EhciStart on an SB600; EhciStart on a VT6212, started again |
| the condition: 3Bh alone | `test_ehci_ctchip`: SB700 1002:4396, SMBus revision 3Ah; SB700 1002:4396, SMBus revision 10h |
| the condition: 10h to 1Fh or 3Bh, 3Ah left out | `test_ehci_ctchip`: SB700 1002:4396, SMBus revision 3Ah |
| the condition: 3Ah or 3Bh, 10h to 1Fh left out | `test_ehci_ctchip`: SB700 1002:4396, SMBus revision 10h; SB700 1002:4396, SMBus revision 1Fh |
| the condition: 10h to 20h | `test_ehci_ctchip`: SB700 1002:4396, SMBus revision 20h |
| the condition: 0Fh to 1Fh | `test_ehci_ctchip`: SB700 1002:4396, SMBus revision 0Fh |
| the condition: 30h to 3Fh whole | `test_ehci_ctchip`: SB700 1002:4396, SMBus revision 39h; SB700 1002:4396, SMBus revision 3Ch |
| the condition: 3Ah to 3Ch | `test_ehci_ctchip`: SB700 1002:4396, SMBus revision 3Ch |
| the condition: 39h to 3Bh | `test_ehci_ctchip`: SB700 1002:4396, SMBus revision 39h |
| the condition: SMBus revision 3Ah taken too | gone: 3Ah is fixed since the answer that record gives its question 1; the copies of the condition above |
| `HasCompanions` always FALSE | `test_ehci_ctchip`: an EHCI with companions another driver serves |
| `PORT_OWNER` not set by the release of a port | `test_ehci_ctchip`: an EHCI with companions another driver serves |
| the low speed test left out | `test_ehci_ctchip`: an EHCI with companions another driver serves |
| the full speed reset not written | `test_ehci_ctchip`: an EHCI with companions another driver serves |
| the port status ignoring `PORT_OWNER` | `test_ehci_ctchip`: an EHCI with companions another driver serves |
| another function read at the start | `test_ehci_ctchip`: an EHCI with companions another driver serves; an AMD 1002:4396, the host answering the SMBus revision |
| another function read at the stop | `test_ehci_ctchip`: an EHCI with companions another driver serves; an AMD 1002:4396, the host answering the SMBus revision |
| the host's answer to the SMBus revision never taken | `test_ehci_ctchip`: SB700 1002:4396, SMBus revision 3Bh given by the host; SB700 1002:4396, SMBus revision 40h given by the host |
| the stop writing no `CONFIGFLAG` | `test_ehci_ctchip`: an EHCI with companions another driver serves |
| the stop writing `CONFIGFLAG` 1 | `test_ehci_ctchip`: an EHCI with companions another driver serves |
| `CONFIGFLAG` written 0 at every stop | `test_ehci_ctirq`: CONFIGFLAG at the stop, no companion controller |
| the hand-off's write of 0 to USBLEGCTLSTS | `test_ehci_ctchip`: the BIOS's enables with bit 13 set; the BIOS's enables with bit 13 clear |
| the doorbell's result ignored | `test_ehci_ctirq`: the doorbell not answered at a pipe's close; the doorbell not answered at a cancel, the halt seen |
| the stop's result ignored | `test_ehci_ctchip`: its halt not seen at its stop |
| the start's time-out not stopping the controller | `test_ehci_ctirq`: a controller that does not start; a controller that goes as the start times out |
| the start's halt result ignored | `test_ehci_ctirq`: a controller found running that never halts; a controller found running that goes during the halt's wait |

## Transfers retained, cancels

[retained-transfers.md](retained-transfers.md), [cancel-statements.md](cancel-statements.md). The copies of the interim xHCI core (`XhciFence`, `XhciRelease`, `XhciRetained`) are gone with it.

| Old altered copy | Now caught by |
|---|---|
| the shared layer answering TRUE for any busy transfer of a kept controller | `test_ctdev`: the unproven halt holds a page list, ends a contiguous buffer |
| the shared layer answering FALSE always | `test_ctdev`: the unproven halt holds a page list, ends a contiguous buffer |
| the EHCI core answering FALSE | `test_ehci_ctirq`: a fatal error, on the line, the halt never seen; a fatal error, polled, the halt never seen |
| the EHCI core answering TRUE for any transfer on client pages | `test_ehci_ctirq`: a fatal error, on the line; a fatal error, polled |
| the EHCI table without the member | `test_ehci_ctirq`: a fatal error, on the line, the halt never seen; the doorbell not answered at a cancel, the halt seen |
| `EhciRelease` without its detach of `Priv` | gone: the core's state is the create's and its release resets it (record 0056, section 5.5); the kept memory's release, `test_ehci_ctirq` |
| `UsbCancelPipe` without its return on an empty queue, or calling the core first | `test_ct_drain`: a cancel of a queue that reads empty, from a callback |
| the abort loop ending only the first transfer | `test_ct_drain`: a cancel of a queue of two |
| the abort loop repeated until the queue reads empty | gone: a contract cancel runs no callback, so nothing refills the queue in its loop (record 0056, section 5.2) |
| the cancel's final poll left out | `test_ct_drain`: a cancel of a queue of two |
| `QhKeep` holding every busy transfer | `test_ehci_ctirq`: the doorbell not answered at a cancel, the halt seen; the doorbell not answered at a cancel, the halt never seen |

## Clear TT Buffer

[clear-tt-buffer.md](clear-tt-buffer.md): twenty-three copies and three faults of its review.

| Old altered copy | Now caught by |
|---|---|
| the EHCI halt's report removed | `test_ehci_ct`: EHCI split queue TT hold |
| the EHCI cancel's report removed | `test_ehci_ct`: EHCI split queue TT hold |
| a stall reported too: a queue | `test_ehci_ct`: EHCI split queue TT hold |
| the same: a control endpoint | `test_ehci_ctsplit`: a failure in each data qTD, high speed |
| `CheckQh` reads a deferred queue | equivalent now: a transfer held behind a hold is on the pipe's own held list and never its `Cur` (`rdcudev.c`, `UsbDlHold`), so `CheckQh` finds none; the hold itself, the rows below |
| a control endpoint cleared one way only | `test_ct_hub`: a split control transfer ended by a transaction error, then retried |
| the direction bit inverted | `test_ct_hub`: a split bulk IN ended by a transaction error, its callback submitting again; a split bulk OUT ended by babble |
| the address at bit 3 | `test_ct_hub`: a split bulk IN ended by a transaction error, its callback submitting again; a split bulk OUT ended by babble |
| the type at bit 12 | `test_ct_hub`: a split bulk IN ended by a transaction error, its callback submitting again; a split bulk OUT ended by babble |
| `wIndex` the device's port on a single translator | `test_ct_hub`: a split bulk IN ended by a transaction error, its callback submitting again; a split bulk OUT ended by babble |
| `wIndex` always 1 | `test_ct_hub`: a translator per port; a request left for address 0 on port 2, a translator per port |
| a failed request keeps the hold | `test_ct_hub`: the hub stalls the request; the hub does not answer the request |
| a failed request not logged | `test_ct_hub`: the hub stalls the request; the hub does not answer the request |
| the hold's end submits nothing | `test_ct_hub`: a split bulk IN ended by a transaction error, its callback submitting again; the hub does not answer the request |
| no merge | `test_ct_hub`: a report merged with one queued; reports from ports 2 and 4 merged, a single translator |
| the address not kept | `test_ct_hub`: a device released with a request queued |
| the hub's entries not dropped at its detach | `test_ct_hub`: the hub detached with a request queued |
| the newest sent first | `test_ct_hub`: a report merged with one queued; reports from ports 2 and 4 not merged, a translator per port |
| no deferral | `test_ct_hub`: a split bulk IN ended by a transaction error, its callback submitting again; a cancel of a deferred transfer |
| a deferred queue cancelled through the core | `test_ct_hub`: a cancel of a deferred transfer |
| no inline send | `test_ct_hub`: a split control transfer ended by a transaction error, then retried; a synchronous control transfer held between its test and its submission |
| no wake | `test_ct_hub`: a split bulk IN ended by a transaction error, its callback submitting again; a cancel of an active split |
| no forget at a pipe's close | `test_ct_hub`: a device released with a request queued; a device released from port 3 with a request queued, a translator per port |
| the worker's requests not first in its pass | `test_ct_hub`: the work entry's pass sends the requests first |
| an entry keyed by the device's slot | `test_ct_hub`: a request left for address 0 on port 2, a translator per port; a request left for address 0 on port 2, a single translator |
| a pipe closed and opened again started unheld | `test_ct_hub`: a pipe closed and opened again with its request queued; a request left for address 0 on port 2, a translator per port |
| a transfer held between the test and the submission | `test_ct_hub`: a synchronous control transfer held between its test and its submission |

## Hubs with a translator per port

[multiple-tt.md](multiple-tt.md): twenty-seven copies, five of them of the interim xHCI core.

| Old altered copy | Now caught by |
|---|---|
| `HubMtt` 1 before `SET_INTERFACE` is sent | `test_ct_hub`: a hub of protocol 2 with setting 1, RdcUsbHubMultiTt 1 |
| the selection after the ports are powered | `test_ct_hub`: a hub of protocol 2 with setting 1, RdcUsbHubMultiTt 1; setting 1 not answered, setting 0 answered |
| the status pipe on setting 0's endpoint | `test_ct_hub`: a hub of protocol 2 with setting 1, RdcUsbHubMultiTt 1 |
| a stall followed by `SET_INTERFACE` to setting 0 | `test_ct_hub`: setting 1 stalled |
| a failure other than a stall taken as a stall | `test_ct_hub`: setting 1 not answered, setting 0 answered; setting 1 and setting 0 not answered |
| both requests failing, the attach not failed | `test_ct_hub`: setting 1 and setting 0 not answered; setting 1 not answered, setting 0 stalled |
| the `HUB` not freed when the selection fails | `test_ct_hub`: setting 1 and setting 0 not answered; setting 1 not answered, setting 0 stalled |
| any value of the setting but 0 taken as 1 | `test_ct_hub`: a hub of protocol 2, RdcUsbHubMultiTt 2 |
| the device's protocol not checked | `test_ct_hub`: a hub of protocol 1 with one setting; a hub of protocol 1 whose configuration has a setting 1 |
| setting 1's protocol not checked | `test_ct_hub`: protocol 2, setting 1 of protocol 1 |
| an endpoint descriptor's bLength not checked | `test_ct_hub`: protocol 2, setting 1's endpoint of bLength 6 |
| an interface descriptor's bLength not checked | `test_ct_hub`: protocol 2, setting 1's interface descriptor of bLength 8 |
| the device's speed not checked | `test_ct_hub`: a hub at full speed reporting protocol 2 |
| the log line's suffix dropped | `test_ct_hub`: a hub of protocol 2 with setting 1, RdcUsbHubMultiTt 1 |
| `TtFind` ignoring the port | `test_ehci_ctsched`: a translator per port |
| `TtKey` ignoring `HubMtt` | `test_ehci_ctsched`: one translator for the hub (HubMtt 0) |
| `TtKey` always 0 | `test_ehci_ctsched`: a translator per port; a translator per port: a full-speed hub on port 3 |
| a new `ETT`'s port not stamped at a pipe's open | `test_ehci_ctsched`: a translator per port |
| the same at an isochronous pipe's | `test_ehci_ctsched`: a translator per port: a split isochronous stream |
| `TtMatch` ignoring the port | `test_ct_hub`: reports from ports 2 and 4 not merged, a translator per port |
| `TtPortOf` ignoring `HubMtt` | `test_ct_hub`: a split bulk IN ended by a transaction error, its callback submitting again; a split bulk OUT ended by babble |
| `TtPortOf` always 1 | `test_ct_hub`: a translator per port; a request left for address 0 on port 2, a translator per port |

## The sleep

[ehci-suspend-resume.md](ehci-suspend-resume.md): thirty-two copies of the EHCI core and twelve of the shared layer.

| Old altered copy | Now caught by |
|---|---|
| a suspend that writes `CONFIGFLAG` | `test_ehci_ctsleep`: (1) a device kept across D3hot to D0 |
| a resume that takes the list bases for a loss | `test_ehci_ctsleep`: (1) a device kept across D3hot to D0; (3) the list bases read as a pattern after D3hot to D0: not a loss |
| a resume that does not take `CONFIGFLAG` 0 for a loss | `test_ehci_ctsleep`: (2) the state lost: power lost; (2) the state lost: the firmware's HCRESET |
| Force Port Resume ended before 20 ms | `test_ehci_ctsleep`: (1) a device kept across D3hot to D0 |
| a resume that skips the chip fixes | `test_ehci_ctsleep`: (5) the chip fixes: an SB700 with the revision given by the host; (5) the chip fixes: an SB700, the revision found by the scan |
| `EhciPoll` without its `Asleep` guard | masked now: the shared layer's poll passes a sleeping controller over first, and the stop no longer polls. With both guards taken out, `test_ehci_ctsleep`: (8) while sleeping |
| `UsbPollAll` polling a sleeping controller, read against the core | masked by the core's guard, as then; both out, as above; against the shared layer's model, the row of `UsbPollAll` below |
| a cancel that reads a register while asleep | `test_ehci_ctsleep`: (8) while sleeping |
| a hub service that serves a sleeping hub | `test_ehci_ctsleep`: (10) a hub kept, its poll overdue in the sleep |
| a device whose port reads a change kept | `test_ehci_ctsleep`: (4) a device replugged in the sleep: connected, enabled, its connect change set |
| isochronous transfers not ended | `test_ehci_ctsleep`: (8) while sleeping |
| Run/Stop cleared without `HaltMark` and `Suspending` | `test_ehci_ctsleep`: (14) a cancel entering just after the suspend's marks |
| a return before `RegUsers` is 0 | `test_ehci_ctsleep`: (14) a cancel whose doorbell is rung just before the suspend's marks; (14) a doorbell whose wait outlasts the drain |
| `USBINTR` masked without acknowledging `USBSTS` | `test_ehci_ctsleep`: (16) causes pending at the suspend |
| a request sent to a sleeping hub | `test_ehci_ctsleep`: (17) a Clear TT Buffer request reported during the sleep; (17) a Clear TT Buffer request queued before the suspend |
| all ones checked only at the first read | `test_ehci_ctsleep`: (18) gone at the start's wait; (18) gone at the schedules' wait |
| a fallback that releases the controller itself | gone: the contract's resume answers `RDCU_E_LOST` and the host makes the release (record 0056, section 6) |
| a halt that sets `HaltMark` without `HostHalt` | `test_ehci_ctsleep`: (20 i) the halt entered before the suspend's marks, held in its loop |
| a halt not counted | `test_ehci_ctsleep`: (20 i) the halt entered before the suspend's marks, held in its loop; (20 ii) the halt held past the drain's bound |
| a halt that reads a register while asleep | `test_ehci_ctsleep`: (20 iv) the halt made during the sleep |
| a suspend that skips the drain on a failure | `test_ehci_ctsleep`: (20 i) the halt entered before the suspend's marks, held in its loop |
| a resume that answers after step 4 without its drain | `test_ehci_ctsleep`: (20 vi) the same, held past 100 ms, the controller kept and unmapped |
| a lost state answered over the host's halt | `test_ehci_ctsleep`: (20 v) the halt made during the resume's detection |
| a release that frees with `RegUsers` above 0 | `test_ehci_ctsleep`: (20 ii) the halt held past the drain's bound; (20 vi) the same, held past 100 ms, the controller kept and unmapped |
| a halt that reads without checking `Retired` under the lock | nothing under `src/` sets `Retired` on the contract; the same pass reads `Removed`, whose check taken out fails `test_ehci_ctsleep`: (20 vi) the same, held past 100 ms, the controller kept and unmapped |
| `UsbResumeController` releasing a controller stopped at the suspend | gone: no contract suspend stops a controller it cannot keep; a core without the pair answers `RDCU_E_NOT_SUPPLIED`, and `USB_SLEEP_STOPPED` is set by nothing |
| a drain that sleeps with the lock held | `test_ehci_ct`: the drain of the register users; halt in the first turn of a resume through the table |
| a fatal error a handler kept not read | `test_ehci_ctsleep`: (16) a host system error a handler acknowledged and kept |
| a later host system error acknowledged unhandled | `test_ehci_ctsleep`: (16) a host system error raised after the suspend's first read |
| a port resume that writes `PORTSC` after the halt | `test_ehci_ctsleep`: (20 vi) the same, held past 100 ms, the controller kept and unmapped |
| a hand-off that takes all ones for continued BIOS ownership | `test_ehci_ctsleep`: (6) all ones during the hand-off's wait for the firmware |
| `HubServiceAll` serving a sleeping hub | `test_ct_sleep`: the marks and the walks while it sleeps |
| a pipe released whose entry waits on a sleeping hub | `test_ct_sleep`: clear TT queued before the suspend; clear TT queued while sleeping |
| `UsbPollAll` polling a sleeping controller | `test_ct_drain`: a list of a controller not polled |
| `UsbInterruptController` calling a sleeping controller | `test_ct_sleep`: the marks and the walks while it sleeps |
| an isochronous transfer taken by a sleeping controller | `test_ct_sleep`: the marks and the walks while it sleeps |
| `UsbResumeController` keeping a device whose port reads a change | `test_ct_sleep`: resume kept |
| the marks set after the core's suspend | `test_ehci_ctsleep`: (1) a device kept across D3hot to D0 |
| the marks cleared before the core's resume | `test_ehci_ctsleep`: (1) a device kept across D3hot to D0 |
| the worker not woken | `test_ct_sleep`: resume kept |
| a resume that answers `USB_ERR_LOST` after a halt that ended before its fallback halt | `test_ehci_ctsleep`: (20 viii) the halt made before the fallback's halt of a controller that did not run |
| a suspend that does not wait out a run another processor took | gone: a contract suspend runs no callback and waits for none; they are the host's deferred run's, which the row below reads it asks for |
| `UsbSuspendController` not running the callbacks | `test_ehci_ctsleep`: (9) a held transfer ended by the suspend's halt |

## The seam's controller entries

[interim-seam-controller-entries.md](interim-seam-controller-entries.md). A1 to A11, C, D, F, G1, G2, I, K, L, M, N, O, Q, S and T altered the table of controllers, its add and its removal, gone with `usbdisc.c`: a contract host keeps its own controllers. B is the rows of `uhci-ohci-removed-kept.md` above.

| Old altered copy | Now caught by |
|---|---|
| E a stop without its `UsbPollAll` | `test_ct_drain`: a stop with a transfer outstanding |
| U1 the stop without `UsbXferDrain` | gone: a contract stop waits for no run of callbacks; after it the host closes the controller, drains its delivery and releases it (`rdcuhost.h`). That the stop asks for that run, the row above; the drain itself, the U2, U3 and next rows |
| the drain waiting for every run, the caller's own included | `test_ct_drain`: a run taken before the drain opened; a drain called from a callback |
| H, J a stop that marks a removed controller kept, or removed, only after the detach | `test_ct_sleep`: suspend or resume fails NODEV |
| J the removal marked after the detach | `test_ohci_ctdone`: the shared stop, gone |
| P a start that does not clear `Failed` | `test_ctlcommon`: two starts of one controller |
| R a removal that does not mark kept a controller whose release refused | `test_ct_drain`: a release answering USB_ERR_IO; a release answering USB_ERR_BUSY |
| U2 `DoneTake` and `DoneRun` not counting runs | `test_ct_drain`: a run parked when the drain opened; a second drain, the epoch opened again |
| U3 the drain waiting on the epoch it opens | `test_ct_drain`: a run parked when the drain opened; a run taken before the drain opened |
| U4 `UhciPoll` without its `DmaKept` | `test_uhci_ctirq`: all ones, on the line |
| U5 `OhciPoll` without its `DmaKept` | `test_ohci_ctirq`: all ones, on the line; all ones, polled |

## A list, a drain and the hubs for each controller

[seam-names.md](seam-names.md): seventeen copies of the done lists and the drain, eleven of the hubs' tables. They were read with two controllers of the seam's table (`UsbHcs`); a contract controller is reached by its handle alone, so a copy that takes the first controller's, the other's or every controller's fields has nothing to name now. The epoch and removal rows read `UsbXferDrainOpen`, `UsbXferDrain` and `UsbXferRemoved` called by the test: no contract stop or release calls them ([seam-cases-common.md](seam-cases-common.md), the open points).

| Old altered copy | Now caught by |
|---|---|
| the owner taken from the pipe's device | `test_ct_drain`: a retained transfer's end on its own controller's list |
| the owner kept after the end | `test_ct_drain`: each controller's callbacks in its order |
| the owner kept after a refusal | `test_ct_drain`: a refused submit |
| one list, the other's list taken | gone, as above; an end goes by its owner, the first row |
| one epoch opened, one waited, its own run not waited, the stop's epoch not opened | `test_ct_drain`: a run parked when the drain opened; a second drain, the epoch opened again |
| a removed controller freed at once | `test_ct_drain`: a controller removed while a run of its own goes on; a controller removed from its own callback |
| never freed | `test_ct_drain`: a controller removed while a run of its own goes on; a controller removed from its own callback |
| freed though not removed | no copy: with the controller freed under it `test_ct_drain` ends by an access violation, which the judge takes for no reading |
| marked before its own run | `test_ct_drain`: a controller removed with an end still listed |
| the removal's list not taken | `test_ct_drain`: a controller removed with an end still listed |
| the ends with no owner dropped | `test_ct_drain`: an end with no owner |
| the ends with no owner taken twice | gone: nothing takes them since `UsbPollAll` went (the open points of [seam-cases-common.md](seam-cases-common.md)) |
| a list taken of a polled controller alone | `test_ct_drain`: a list of a controller not polled |
| no wake taken | `test_ct_hub`: a report merged with one queued; each controller its own hubs |
| the ten others of the hubs' tables | gone, as above: each names another controller's or the first one's hubs, wake, numbers or requests, or the seam's one generation count; that two controllers keep their own, `test_ct_hub`: each controller its own hubs |

## The isochronous slice

[contract-isochronous.md](contract-isochronous.md): of its copies, the twenty of `usbiso.c` read with `test_isoseam`.

| Old altered copy | Now caught by |
|---|---|
| a controller sleeping, not running, failed, removed or retired read, five copies | `test_ct_iso`: the axis on the host's clock |
| the microframe given to an idle answer; not given by a read | `test_ct_iso`: the axis on the host's clock |
| the clock not read, the counter's mask not the core's, the frame not the axis's, the counter read without the lock | `test_ct_iso`: the axis on the host's clock |
| limits given by a core without `FrameRead` | `test_ct_iso`: a table without FrameRead |
| a gone device's limits given, `Behind` wrong, the interval in `bInterval`, the transactions not counted, a full-speed packet multiplied, a pipe not open given limits, `Span` not given | `test_ct_iso`: a pipe's limits. Two copies beside the old twenty: refusal at `Gone`, before the absence notice, and the pipe's own packet grant |
| the seam's clock not read | gone: the seam had a clock of its own; the contract's is the host's, the clock row above |
