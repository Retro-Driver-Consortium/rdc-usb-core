# Fatal status reads in the controller polls

Known issue, open. Source review of the UHCI, OHCI and EHCI cores.

## What was observed

Three narrow cases remain in how a poll reads and acknowledges a
fatal cause that the interrupt handler may also claim (design record
0109).

- UHCI and OHCI: the poll's fresh read of a fatal cause inside
  interrupt exclusion answers zero both for a register that reads all
  ones and for no pending cause. If the controller stops answering
  between the poll's first read and the excluded read, and the
  handler left no latch, the poll goes on to its frame and schedule
  walk with the older snapshot instead of taking the removal path at
  once. The next poll reads all ones and takes it then.
- UHCI: the polled take-over's log line, written when PIRQ cannot be
  proven off and the Interrupt Disable bit was applied, says INTx is
  contained by that bit. A function can latch the bit without gating
  INTx, so the line should say the bit was applied while PIRQ stays
  unproven. The claim gates already treat the bit as an addition only.
- EHCI: the poll can write back a stale Host System Error bit when the
  handler acknowledges it and sets its latch between the poll's status
  read and its latch exchange. This predates record 0109; the UHCI and
  OHCI polls were given one owner for their fatal causes, EHCI's was not.

## Evidence

In [hcuhci.c](../../src/uhci/hcuhci.c) and [hcohci.c](../../src/ohci/hcohci.c),
the excluded fatal re-read and its caller in the poll; the take-over's
log line in `UhciStartUp`. In [hcehci.c](../../src/ehci/hcehci.c),
`EhciPoll`'s reading of USBSTS and `FatalWord`. The evidence is from
reading the source. No system or controller was observed.

## State

Open, for after Windows release 0.1.8.0. Return a distinct
inaccessible answer from the excluded re-read and take the removal
path before further polling; reword the take-over's log line; give
EHCI's Host System Error one owner, with an excluded re-read where the
poll must service a cause the handler can still claim.
