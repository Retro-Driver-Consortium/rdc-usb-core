# UHCI queued transfers

The host contract suite drives the UHCI queue head and TDs through the
hardware model. The bulk IN, bulk OUT and interrupt IN pipes each reach
three outstanding transfers and report that depth in the pipe state.
The full interrupt pipe holds eight one-packet requests. The next
request is refused without changing the QH, TD pool or slot records.
A request held at the gate stays held while the pool is full and enters
the hardware queue after a slot returns.

For a 4,096-byte OUT transfer followed by its zero-length packet, the
suite checks each descriptor's four words, completes the batch in the
hardware model and compares the returned slot count with the pool.

| Packet bytes | Bulk pool TDs | Batch TDs retired | Words in the built TDs |
|---:|---:|---:|---:|
| 8 | 513 | 513 | 2,052 |
| 16 | 257 | 257 | 1,028 |
| 64 | 128 | 65 | 260 |

Cancellation uses one retirement sleep. The model writes back a
prefetched TD during that sleep and observes that the unlinked QH
cannot fetch again. An append after a fetched terminate resumes on the
poll. A poll between the last TD's status and element writes leaves
the element for the controller. A short packet before the final TD
retoggles the successors. A short on the final TD lets them continue
directly. A periodic visit consumes one TD both within a transfer and
across transfers.

The suite also checks cancellation at each queue position, a mark made
during the unlink wait, a mark made during suspend, ordered feed after
resume, queued stop, and partial cancellation of a stopped queue. The
DMA need uses the pool sizes exercised by these cases.

Cancel-one cases also cover the middle transfer cancelled while the
oldest is part done, and the youngest cancelled with the oldest part
done and with the oldest already harvested by a poll. In these cases
the surviving tail ends at terminate, the element names the first
active TD, the transfer ranges follow the poll's compaction, and the
queue depth counts the survivors. A transfer appended after the
survivors complete runs. An interior short makes the rest of its
transfer inactive. An error retoggles the stopped successors from the
device toggle.

A controller failure during the 2 ms unlink of a cancel ends the
pipe's transfers once with an I/O error and leaves the queue head off
the schedule. This is checked for a marked cancel, a whole-pipe cancel
and the bounced control read.

Cases configured as the rdc-usb-windows hosts are (`QueueOk` 0, one
request on the pipe) check that a two-packet interrupt request takes
one packet per service interval, and that an abort and a cancelled
request of a bulk pipe unlink the queue head for exactly 2 ms.

Two altered copies are accepted as equivalent for the queue cases.
Each passes the UHCI contract suite in both host builds. The code
retains both defensive checks.

- U4b removes the cancellation guard from the queue restart. The
  cancellation harvest runs with the queue head unlinked, and
  cancellation publishes the repaired element under the lock before
  relinking. A restart write during that harvest cannot expose the old
  queue to hardware or replace the repaired element.
- U10 removes the break after harvesting an interior short. The short
  terminates the element before the harvest advances. Any successor
  still has an active first TD, so the next iteration stops without
  harvesting it. The same restart then publishes the first active TD.

## Task 3.40 interrupt parts

Host readings from `scripts/test-usb.ps1` in MSVC 6 and Open Watcom.
The final fixtures against the original core compiled without warnings
and failed 44 checks in each build, including the 72-byte admission.
All five suites exited 0 and built without warnings. The queue model
suite reports only its exit status. Its check count is from the source.

| Host suite | MSVC 6 checks passed | Open Watcom checks passed |
|---|---:|---:|
| test_uhci_ct | 76,120 | 76,120 |
| test_qfake | 41 | 41 |
| test_ctdev | 1,082 | 1,082 |
| test_fakehost | 2,664 | 2,664 |
| test_x98_uhci | 108 | 108 |

The interrupt model advanced one fake frame per visit at interval one,
with a transaction bound of three. IN and OUT at packet size eight
completed 64, 72, 100 and 4096 bytes in 8, 9, 13 and 512 visits in both
queue configurations. Each case checked packet length and DMA offset,
toggle starting at DATA1, one callback and aggregate Actual. The
reported maximum was 4096. Maximum plus one returned PARAM with all
TD words preserved. An OUT ZLP took its own ninth visit after 64
bytes and shared the final part after 72 bytes. The ordinary zero
length and the existing maximum bulk ZLP cases also passed.

Two polls before the controller's element writeback preserved the
part and counted its bytes once. The model checked a short inside the
second part, a short at its nonfinal tail and split writeback for a
short on the logical last TD. Later IO and STALL reported the bytes
already accepted and preserved the device's next toggle. STALL also
halted the pipe.

Fresh hardware admission refused a long request behind a short one
and refused a successor during the first part, an empty boundary and
the final part. A software-held request kept its place across the
parts and ran after the owner. Whole-pipe cancel and cancel-one
aborted active parts and requests at boundaries with one callback
and zero Actual. Cancellation at an eight-packet boundary preserved
DATA1, and cancellation after three packets preserved DATA0. The next
transfer's first TD carried the saved toggle. The suspend fixtures
checked the empty boundary, kept resume at the carried offset and
toggle, a cancel-one racing suspend, failure during unlink, stop and
lost resume.

A submit during the unlink wait queued a fitting transfer, which
whole-pipe cancellation then aborted once. The same wait on an empty
queue rejected a multipart request with BUSY. After a proven halt,
retirement cleared Solo and Depth. After an unproven retirement,
failure handling completed the pending request with IO and left the
detached queue state intact.

The altered-copy script's 40 cases were rejected at their named
assertions in both host builds. The breadth-first alteration failed
the existing interrupt visit assertion and the visits for parts.
