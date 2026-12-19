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
