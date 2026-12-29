# 0124 - A host refuses the attention button's stop

Status: proposed, contract 0.50.

## Why

A press of a hot plug slot's attention button makes the handle ask the host
to stop each function it drives below the port (record 0059, section 5.6).
The host has one answer, `RdcuPciHpStopped`. A host that cannot stop a
function safely, a disk whose cache flush failed or a disk that is in use,
can only answer anyway, and the slot is powered off with data unwritten, or
not answer, and the port stays in stopping: the indicator blinks and the
button has no effect until the card is pulled.

## The contract

    RdcuPciHpStopRefused(hp, location, generation, reason)

The answer to a STOP event that the function cannot be stopped. `reason` is
`RDCU_PCIHP_STOP_UNWRITTEN` (1, data not written to a device),
`RDCU_PCIHP_STOP_IN_USE` (2, a device cannot be removed now) or
`RDCU_PCIHP_STOP_OTHER` (3). The core logs it and passes it back.

A new event, `RDCU_PCIHP_EV_KEPT` (5): the stop asked of this function is
withdrawn. Its `Why` is the smallest reason given on the port; its
`Generation` is new. Each refusal is logged with its function and reason,
and the withdrawal with the port's.

No structure and no grant changes. A grant of an earlier minor is served as
before, nothing of this record reaching its host (the refusal answered
`RDCU_E_PARAM`); a host is built against one
contract version for its controllers' start, as ever, and is rebuilt for
0.50. `RdcuPciHpStopped`, `RdcuPciHpClaim` and
every other entry stay as they were.

## What the handle does

- Each stop asked takes one answer. The port stays in stopping until all are
  in; nothing is decided by the first.
- With no refusal: as before, the slot powered off.
- With a refusal: the power controller is not written; the power indicator is
  set from blinking to on by a Slot Control command (the PCI Express Base
  Specification, section 6.7.1.5: a cancelled request leaves the slot as it
  was); each function asked, those answered as stopped among them, is given a
  new generation and told KEPT with it; the port is placed again. A command that does not
  hold is made again at a later look, the port staying in stopping.
- A second press within the five seconds cancels as before, nothing asked. A
  press while answers are owed is dropped. A press after KEPT is a new
  request. The button's latch carries no time: whether a second press cancels
  follows the state at the look that reads it.
- From the press to the decision, the card: taken out, every function is
  told GONE and none KEPT; taken out and put back between two looks, seen by
  Presence Detect Changed, the same, and the slot's card arrives anew.
- No power is taken while a stop is owed an answer, and every function asked
  is read before the decision.
- From the press to the decision, a function behind a port that stays found
  gone or another (told GONE, no KEPT), answering Configuration Request Retry
  Status, or not read: what was lost cannot be asked. The request is refused
  (`RDCU_PCIHP_STOP_OTHER` where no other reason was given), and the button
  takes no power off that card again, until the card is out or the host's
  handle is made anew (a restart of the computer): a later press does
  nothing but a log line, the indicator on. A second press or a loss in the
  five seconds cancels the request with nothing asked. Answers already owed
  are waited for before KEPT, as ever. Outside a request a function that
  leaves or changes is told as before, and one answering Retry Status is not
  taken as gone.
- A press while the port is stopping is dropped; one latched only as the
  request is being ended is the next request.
- The command that writes the power or ends the request, the second press's
  among them, reads Slot Status
  itself, before and after: a card changed since the look's first read is
  left for the next look. A change whose clear failed earlier is taken as an
  old one.
- What polling cannot see: a card exchanged between the command's read of
  Slot Status and its write is written to all the same (the read back then
  ends nothing: no GONE, KEPT or placement is made from it); a change latched
  again after a clear that took effect and was reported as failed, before the
  next read, reads as the old one; and a card exchanged outside a request for
  one with the same identities is not told apart, as before this record.
- Below a port that stays present a function is told by its location and its
  vendor and device ID alone: another with the same two at the same place,
  put in between two looks, is not seen as another.
- Where the indicator's or the power's command never holds, the port stays
  where it is with the slot powered, until the card is taken out. A power-off
  write that took effect and could not be read back is seen at the next look,
  the power off, and ends as a power off.
- A second answer to one stop, an answer with another generation, and a
  reason not listed: `RDCU_E_PARAM`. Since KEPT renews the generation, an
  answer to a withdrawn request is never taken for a later one. A host that
  claims keeps its claim; it names the function by the new generation.
- A host that never answers: as before, the slot powered, the indicator
  blinking, the button without effect.
- A host that stops calling the work entry (a suspend) keeps the request; its
  answers are taken when it calls again. A destroy writes nothing, as before.
  The deadlines compare a 32-bit millisecond clock: a pause of more than
  24 days is not told from a short one.
- Each port is its own: one refused does not hold another.
- A kick for a port that is stopping is kept, and looked at if the port is
  kept on.
- Limit: a function that left during a request is looked for again only where
  another was found in its place, and once; the slot stays powered and the
  button refused.
- Limit: a card exchanged between two looks after such a refusal, with no
  press, is not told apart and stays refused until it is seen out; the power
  stays on.
- Limit: where the blinking indicator's command took effect and could not be
  read back, and a function is then lost before the press is taken, the press
  is refused with the indicator left blinking; the slot stays powered.
- Limit: a kick read in the same look as a refused press is not looked at;
  the slot stays powered.
- Limit: a port refused after such a loss keeps refusing the button where a
  card is exchanged and pressed in one look; the slot stays powered.
- Limit: a function answered as stopped that cannot be read when the request
  is withdrawn is told KEPT all the same; a host that cannot start it then
  has no second KEPT, and it stays stopped with the slot powered.
- Limit: a look again can announce a function found in another's place before
  that one's GONE is told (as before this record); no request is made of it
  and the slot stays powered.


## What a host owes

A host answers every STOP event, one way or the other: a path that cannot
stop the function, or cannot do it in the time it allows itself, refuses.

A host starts again, on KEPT, every function it had stopped: on a port with
several functions, the ones stopped before another one refused are stopped
still, the slot is powered and no PLACED event follows. A function stays the
host's between the STOP and the KEPT as after PLACED (Memory Space, Bus
Master and Interrupt Disable as the host's own stop left them). A host that
does not do this leaves those devices unused until the card is taken out.

## rdc-usb-windows

Its one use of the hot plug is the connection manager's host on NT 3.1 to
4.0, src/wdm/cm/rdcu_cm_hp.c. It grants no slot with a Power Controller and
so answers no STOP event (its record 0066, section 5.2): with no power
controller the button is not acted on, and neither a STOP nor a KEPT comes.
It calls neither answer and compiles as before; its build takes the
contract's minor from the header.

To grant a slot with a Power Controller and use the refusal it would have to:
answer every STOP on every path, with `RdcuPciHpStopped` once the function's
driver is withdrawn and with `RdcuPciHpStopRefused` where the system refuses
the removal (a query remove answered no) or the withdrawal is not done in the
time it allows; take the KEPT event and publish again each function it had
withdrawn; and say to the user that the slot stays on.

## Tests

tests/host/test_pcihp.c over the modelled configuration space: a refusal
keeps the power and sets the indicator on, a later press asks again, the
second press, answers late, twice and wrong, a removal during the request,
two functions with one stopped and one refused, two ports, a command that
does not hold, a kick while stopping, a long pause in the calls.
tests/host/test_pcihp_ct.c: the entry and the event through the contract.
