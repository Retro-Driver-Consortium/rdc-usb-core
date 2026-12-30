# 0130 - The queue heads of one node stand in the order of their start-splits

Status: agreed. The contract does not change. Record 0129 needs it.

## Why

A transaction translator is to be asked for the results of a microframe in the order it was given the transactions, and one asked for a later result first drops those before it (USB 2.0, section 11.18.8, case 3). An interrupt IN dropped so was acknowledged to the device already: its report is lost.

`QhLink` puts a new queue head at the front of its node of the periodic tree (record 0021). Two pipes of one period behind one hub, a keyboard and a mouse of 8 ms, are often in one node and one frame, with their start-splits in microframes 0 and 1. The one opened last then comes first in every microframe, whichever starts earlier. Both have complete-splits in microframes 3 and 4. When a control or bulk transaction delays the first into the bus microframe of the second, both results stand there together, the second is asked for first and the first is lost. This is read from the code and the specification; it was not seen.

A queue head that is taken off and linked again, at a halt or a reset, changed its place as well.

## What changes

`QhLink` puts a periodic queue head behind those of its node whose start-splits come in an earlier microframe. In one microframe the newest stays first, as before, start-splits and complete-splits being in the same order then. A high-speed queue head counts as one of microframe 0.

It reaches every interrupt pipe behind a USB 2.0 hub, with sound or without. The nodes, masks and budgets stay as they were; only the place in the node's list can differ. The queue head is linked as before: its own link first, then the one that points to it.

## What stays

Two pipes of different periods, the one with the shorter period starting first: the controller goes from the longer periods to the shorter, and their order cannot be changed in the tree. Record 0129 looks at it where an isochronous IN makes it matter more.

## Tests

- `test_ehci_ctsched`: 8,000 steps of opens and closes of twelve full- and low-speed interrupt pipes with no isochronous IN. After each, every node and mask and all three budgets are those of the plain search of record 0022, and in every node the list and the controller's links are in the order of the start-splits.
- Altered copies: the order left out, a queue head linked under another node.
- Guests: rdc-usb-windows, `docs/testing/ehci-audio-behind-hub.md`, rows without sound.
