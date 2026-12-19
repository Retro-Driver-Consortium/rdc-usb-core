# EHCI queued transfers

The EHCI host contract suite reaches 80 outstanding requests on bulk IN
and bulk OUT and eight on interrupt IN. The next one-qTD request is
refused with the pool, overlay and counters intact. A request held at a
closed gate stays held until a slot returns.

| Pipe | Transfer qTDs | Dummy qTDs | Pool slots |
|---|---:|---:|---:|
| Bulk IN and OUT | 80 | 1 | 81 |
| Interrupt IN | 8 | 1 | 9 |

The publication check walks an 80-qTD bulk transfer and its dummy at the
barrier. It checks the alternate pointers, buffer addresses, token
lengths and interrupt-on-completion bit. The same pool constants supply
the pipe DMA bounds. The model completes queues in order and walks short
paths from the first, middle and last qTD. It observes the overlay's
cached links and partial progress during cancellation.

The cancel tests exercise one unlink for a periodic queue, adjacent and
nonadjacent marks, a mark made after the first unlink's removal, and an
unacknowledged asynchronous unlink that retains client pages. They also
exercise STALL, a split transaction error and its Clear TT Buffer
request, a partial cancel of a stopped queue, and a cancel or reset that
empties it. A stop with the cancel word set retires the queued requests.
Transfers appended while suspended run after resume.

The model overlays the inactive dummy at the publication barrier, with
and without stale halted write-back. With an active qTD behind the
swallowed overlay, a second poll one service interval later leaves the
request pending and work performs no unlink. At two intervals the poll
owes a refresh. A separate submit case observes the cached terminated
Next and owes a refresh before any poll or clock advance. Work refreshes
the overlay once after unlinking. An overlay that advances while the
unlink waits keeps its progress at the re-check.

The cancel-one cases remove the middle request and then its predecessor,
checking that the overlay skips the freed slot. They check that a freed
slot is inactive and that a completed request marked for cancellation
still reports its successful completion and full byte count.

On a split bulk pipe, cancelling the oldest request with a qTD in
progress keeps the queue head halted and the queued survivor cannot
fetch. The controller work pass sends Clear TT Buffer and the survivor
runs before a later submission held by the translator. The case with
all eight hub table slots occupied checks that the survivors stay halted
when the report fails and while work drains the table and queues the
missing clear. It counts the hub requests and the doorbells for the
affected queue head. Cancellation rings once. Resuming the survivors
after the clear rings once more. At Windows-style depth one, the
cancelled request ends and the next submission waits for the same clear
before running, with only the cancellation's doorbell.

The halted write-back cases overwrite the first buffer pointer and check
all thirteen restored qTD words, plus the overlay's alternate pointer.
Both a single-qTD request with interrupt on completion and a multi-qTD
request are covered at Windows-style depth one. The single-request error
case reads 20,480 bytes from the first qTD and 512 from the failing qTD.
The completion reports USB_ERR_IO and 20,992 bytes. The next request
completes successfully.

The EHCI host suite passed 43,617 checks under both host compilers. The
altered copies that drop the table-full halt or the second unlink,
shorten the persistence delay, or remove the submit probe fail their
corresponding cases under both compilers.
