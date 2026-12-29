# 0125 - Time in which nothing was looked at is no evidence

Status: proposed. The contract stays at 0.50.

## Why

A DOS guest whose emulator was suspended for 250 ms lost every device of its
UHCI controller: "frame counter stopped at 57e for 254 ms", and the
controller failed. The frame counter's watch (record 0074, section 3) asks
for the same reading over 250 ms, passes at most 500 ms apart. Two passes
with a standstill of the machine between them meet that. The controller had
stood still with the machine and ran on after it.

A real PC can stand still as well: a long system management interrupt, a
debugger, a loader that keeps interrupts off (there the controller runs on
and its counter moves, unless it moved by a whole lap).

## Every judgement by a clock

The clock is the host's millisecond clock (`RdcuSvcClockMs`) unless said. It
runs on through a standstill.

| Where | How long | After a standstill, before this record | Way back |
|---|---|---|---|
| UHCI, OHCI, EHCI: the frame counter's watch | 250 ms, passes up to 500 ms apart | controller failed at 250 to 500 ms; longer starts afresh | none in the core; the host's stop and start |
| EHCI: the doorbell after an unlink | 20 ms | not answered after one look more: the queue head and its memory kept | the memory is lost until the controller's end |
| EHCI: halt, suspend, register users, BIOS handoff | 2 to 1000 ms | ended too early: memory kept, a suspend refused, a port disabled at the resume | as each says |
| Start: a register's wait (`HsPollRegOn`), all cores | 1 to 1000 ms | the start fails | the host starts again |
| OHCI root port reset, external hub port reset | 200 and 500 ms | time-out after one look | the port is tried again |
| OHCI: transfers back from an endpoint | 10 ms | ended early | looked at again by the poll |
| UHCI, OHCI, EHCI: halts counted in stalls of 100 us | 50 ms | none: looks are counted | |
| The interrupt's watch | 3 looks, 200 ms | none by itself: three looks at least 100 ms apart, each with a cause pending or, on OHCI, a done queue the poll had to take | interrupts tried again at the next start |
| OHCI: the done queue taken by the poll from a handler that does not come | 36 ms | taken once where the handler was about to; the handler finds nothing | |
| A control transfer's wait | the caller's | cancelled though the device answers at once | error to the caller |
| xHCI: the command's watchdog | 5 s, then 5 s to 15 s for the abort | a command under way aborted, or its abort taken as stuck and the controller reset | the core's own reset, up to 3 tries |
| xHCI: a transfer on endpoint 0 made by the work | 5 s | taken as lost: the controller reset | the core's own reset |
| xHCI: the command's age, port and endpoint ages | on MFINDEX | none: a gap counts at most one lap, 2,048 ms | |
| xHCI: the work's own waits for a command | 5 s, then up to 16 s or the watchdog's rung and 5 s; 32 s in all | the command aborted once the rung's 5 s or the 32 s were over | as the watchdog's |
| Any controller taken out | no clock: one status read of all ones | none | |

## The rule

Time counts as far as it was seen. Each look adds the clock's time since the
look before, but at most one step.

- **The frame counter's watch:** a step is at most 50 ms. 250 ms seen with
  the same reading, at least five passes after the first, put the controller
  to a proof: the pass reads the counter over 20 stalls of 100 us, in which
  a running controller counts a frame whatever the clock did before. The
  third pass in a row whose proof finds it standing fails the controller; one
  that finds it moving starts the watch afresh. So standstills one after
  another, with no more than a pass between them, fail no controller.
  A gap over 500 ms adds nothing and keeps what was seen, so that now and then a late pass does not
  hide a dead controller. A new reading, or a pass on which the counter
  should not count, starts the watch afresh, as before. Run/Stop or the functional state, and the status, are
  read at each pass, as before: a halted, suspended or absent controller is
  not judged by its counter.
- **The waits** of the EHCI and OHCI cores, of a hub's port reset and of a
  start's register reads (`HsSeenMs`): a gap of up to 17 ms counts whole, so
  that a clock that moves in steps of 16 ms loses nothing; a longer one
  counts for at most a quarter of the wait's limit, from 1 to 50 ms, and the
  first one that would end the wait does not: a millisecond is left for a
  look after it.
- **A control transfer** whose wait comes back 100 ms or more after its
  limit slept through a standstill: one further wait, of the same length and
  at most 500 ms, then the time-out as before.
- **The xHCI watchdog:** a rung served 1,000 ms or more after its deadline is
  armed again for 1,000 ms, once for the command's wait and once for its
  abort, before it acts. The work's own wait for the command gives the
  command at least the same 1,000 ms before it aborts, and up to the 5 s it
  allows a watchdog that is armed. Whichever of the two looks first begins
  them, and an abort of the watchdog's that the work waits for has its own
  1,000 ms as well. The work's own 15 s for an abort stay counted from the
  abort's write, whatever the watchdog arms after its further wait. Where
  the watchdog is never served, a command can be given up 1,000 ms later
  than before.
- **A transfer on endpoint 0 made by the xHCI core's work:** as the control
  transfer above. Not so the reads that ask a disk for its identity: their
  time is their caller's budget, spent on the clock. One lost to a
  standstill is handled as any of them that timed out.

Limits. The work's own wait begins the 1,000 ms only once the 5 s it allows
an armed watchdog are over, also where its first look after the standstill
was already late. The further wait of a transfer on endpoint 0 can be up to
100 ms longer, the length of one of its slices. The xHCI core's deadlines
compare a 32-bit clock: a pause of more than 24 days is not told from a
short one, as before.

Left as they are: an abort the work itself has begun (15 s on the clock), so
that a standstill of 15 s or more inside one ends in the controller's reset;
and the hosts' own time-outs of their requests, which are not the core's.

A clock set back or on, by a midnight or a suspend, is a gap like any other
for the watch, to which it adds nothing, and for the waits of `HsSeenMs`, which
count a step at most. The contract asks for a clock that does not go back; the xHCI
core's deadlines rest on it, as before.

## How long a dead controller takes to be seen

| Passes of the host | Seen dead after |
|---|---|
| 20 a second (50 ms) | 350 ms |
| 18 a second (55 ms) | 385 ms |
| 5 a second | 1.4 s |
| 2 a second (500 ms) | 3.5 s |
| 490 and 510 ms by turns | 6 s |
| never within 500 ms of one another | not by the counter |

In general: the first pass at which 250 ms are seen, and two passes more; at
most 400 ms with passes 50 ms apart or closer.

In the last case nothing changes against record 0074. Such a host's
transfers do not end by themselves: its classes' own time-outs cancel them,
the devices stay shown, and an error bit in the status still fails the
controller at the next pass. The limit of 500 ms stays, since at a gap of a
whole lap (2,048 ms) a running counter reads the same.

A controller taken out is seen at the next pass, as before. An OHCI port
reset now takes a read of all ones for a port that is gone; before,
two of them in a row passed for a reset done, with a low-speed device.

## A controller that has really failed

These cores do not reset it themselves. A restart in place needs what the
host's stop and start already give: proof that the controller no longer
writes to memory, the transfers ended, and the devices found anew (record
0018; record 0074, section 4). It is the host's to do, once, and to give up
if the controller fails again. The xHCI core keeps its own recovery.

## What a host has to do

Nothing: no entry, structure of the contract or setting changes. A host that
is built against the new core has the change.

A host that wants a failed UHCI, OHCI or EHCI controller back stops and
starts it once at `RdcuSvcReportFailed`, outside the callback, and presents
its devices anew.

## Tests

`tests/host/x98_framewatch.h`, for the three cores: standstills of 250 ms to
10 s, ten of each, a dead controller found after each length, passes at 18 and 5 a second and 600 ms apart, a clock set
back and on by an hour and a day.
`test_hsvc`: the time seen and a start's wait over a standstill.
`test_x98_uhci`: a control transfer over one. `test_x98_ehci`: the doorbell
over one. `test_cmd`: the xHCI watchdog over one, in both phases.
`test_xhci_ep0ctl`: a transfer on endpoint 0 over one,
and one whose every wait is late; a command over 40 s, in both of the work's
waits. `test_x98_ohci`: a controller taken out in a port reset.
`tests/test-held-mutations.py`: twenty-eight altered copies.
