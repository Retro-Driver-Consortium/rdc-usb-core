# OHCI queued transfers

Record 0117, section 5. The host contract suites drive general endpoint
descriptors through the fake host and the OHCI descriptor model. The
model overwrites retired NextTD links with done-queue links, advances
HeadP across transfer boundaries, and clears BulkListFilled when the
bulk list offers no work.

The queue reached 31 active one-TD requests with one dummy in the
32-slot pool. The next submit changed neither the endpoint descriptor
nor the software state or any TD. One retirement admitted the held
request. The model then serviced all 31 queued requests in one pass.
The bulk and interrupt DMA estimates each allow one page for the ED and
the 32 TD slots. The control pipe still uses 12 slots.

One append initializes at most 31 work TDs and one dummy before storing
TailP. A harvest samples HeadP once, visits at most 31 queued slots to
locate it, and examines each completion TD at most once in that pass.
The contract cases read the peak queue depth and check publication at
the ordering barrier.

The readings cover bulk IN, bulk OUT and interrupt IN, completion
across boundaries, short packets in the first, middle and last TD,
aggregate OUT packet budget, solo parts, cancellation at each queue
position, delayed done handoff, a second cancellation during the wait,
halt and reset, suspend and resume, and stop. The active cancel with a
late mark observed three sleeps: one frame wait, one done handoff wait,
and the frame wait for the later cancellation. A separate delayed
handoff ran to the wait bound, left the retired TD owned, and then
released it when the done list arrived.

With a stalled TD still awaiting done handoff, cancelling its request
kept the ED halted and skipped with successors queued until pipe reset.
This held with HeadP inside the cancelled request and at its end. A
cancel behind an unharvested stall preserved the predecessor's stall
completion. The stopped ED also harvested an earlier successful request
when its done handoff arrived. The Windows-style host used the public
submit path with one active request per pipe and deferred callbacks.
Cancelling its only request after a stall gave one cancelled completion,
left the ED idle, and allowed the next request to complete normally.

When the cancelled stall left only a retired predecessor in the software
queue, the predecessor's delayed handoff completed it successfully. The
empty ED cleared Stopped, skip and halt, kept the DATA1 carry, and ran a
fresh transfer without a pipe reset.

The cases also checked a short after middle-request cancellation, the
DATA1 carry across that short, ownership before done handoff, and both
directions of the solo-parts rule with HeadP already advanced. A halt
without a condition code ended the first request with an I/O error and
kept its successor stopped. A bulk OUT request with a zero-length packet
was refused with one work slot free and accepted with exactly two work
slots and room for the dummy. Its completion followed the zero-length
packet and counted only the data bytes.

Both host builds passed 42,502 contract checks, 229 hardware-register
contract checks, and 160 xHCI98 OHCI checks. Both rejected all 28 altered
copies in the corresponding contract cases. All readings are build-host
readings.
