# 0126 - A split isochronous pipe takes a microframe with room

Status: proposed. The contract stays at 0.50. It changes section 2.5 of record 0022 for EHCI's split isochronous pipes and takes one part of task 4.11's isochronous scheduling.

## Why

Record 0022 charges every isochronous pipe behind a transaction translator from the first microframe of the frame and refuses it, `USB_ERR_NOBW`, when that microframe is taken. A full-speed OUT whose packet and overhead pass 188 bytes takes all of it. So behind a high-speed hub:

- a playback stream and its feedback endpoint, or a playback stream and a microphone, could not be open together: the second was refused, and with it the audio interface's setting;
- a keyboard or mouse polled every millisecond behind the same hub refused the playback stream itself.

The rest of the frame was free. This is issue 0117 of rdc-usb-windows.

## What changes

`UsbSchedPlaceSplit` with period 0 takes the masks for the frame's first microframe, as before, and tries them there and in later microframes. A place counts when every frame slot has room, by the same three tables as before (the high-speed time of each microframe, the translator's time in the frame, its bytes in each bus microframe). The caller gets the placed S-mask, C-mask and first bus microframe back.

- An IN takes the first place with room. Its complete-splits must follow in the same frame, so it cannot go late.
- An OUT has no complete-splits and can go late. It takes the last place from which its bytes end by bus microframe Y5, then an earlier one, then one that ends in the short Y6. This keeps the first microframes for the INs and the interrupt pipes, which have no others. A stream of 392 bytes each way (96 kHz, 16 bit, stereo) fits this way and would not with both from the front.

Two limits bound the search:

- no start-split past microframe 6 of the schedule's frame, which is bus microframe Y5: none is issued in Y6 (USB 2.0, section 11.18.4, rule 1);
- no complete-split past microframe 7: one in the next frame needs the siTD's back pointer (EHCI 1.0, section 4.12.3.3.2), which the core does not use.

`IsoSubmit` writes the placed masks into the siTDs. An OUT packet shorter than the largest has fewer start-splits, from the same first microframe.

A long pipe may also start in a microframe that isochronous pipes already use, and take what is left of it: a feedback endpoint of 16 bytes in the first microframe would otherwise refuse a recording stream of 392 bytes. The pipes there are sent before it, so it delays none of them. It may not where an interrupt pipe starts, whose queue head comes after every siTD. Nothing starts in that microframe after it, also when a close has given room there: it would be sent after the long pipe and wait for all of it. The bytes it took there are kept (`USB_SPLIT.First`), so that its close gives back what its open charged, and an IN that needs one microframe more for it gets one complete-split more.

A pipe may now begin in the microframe that holds the last start-split of an OUT placed before it. A translator takes the start-splits of an isochronous OUT, from its beginning to its end, with no other OUT's between them, and counts one in between as an error (USB 2.0, section 11.21.2, Figure 11-87). So `IsoLink` keeps the siTDs of a frame in the order of their first start-splits, and those of one microframe in the order their pipes were admitted, whatever order they were submitted in, and the controller, which follows the list in every microframe, sends the last start-split of the first OUT before the first of the next pipe. The interrupt queue heads stay after every siTD.

A translator is also to get the complete-splits of a microframe in the order of their start-splits (USB 2.0, section 11.18.8). The controller runs a frame's siTDs before its queue heads, so an isochronous IN that starts after an interrupt pipe would have its complete-splits first where the two share a microframe. The last complete-split of an interrupt pipe is four microframes after its start-split and the first of an IN two after its own, so on one translator an isochronous IN does not start one or two microframes after an interrupt pipe, and an interrupt pipe does not start one or two before an isochronous IN. `ETT` counts the pipes that start in each microframe, the core gives the microframes to keep out of in `USB_SPLIT.Avoid`, and `UsbSchedPlaceSplit` passes over them, for a hub's status endpoint too, which then goes over the budget in a later microframe. This holds whatever frames the interrupt pipe is polled in. An IN in the frame's first microframe, the only place before this record, is never affected.

## What stays

- What was admitted before is admitted still. An IN that was admitted keeps its place and masks. An OUT of up to 940 best-case bytes moves later in the frame than before, a longer one stays.
- An interrupt pipe, and an isochronous one where an interrupt pipe starts, larger than what is left in its first microframe needs that microframe empty, so that it delays nothing placed before it (record 0022, section 9: bytes counted in pieces of 188).
- Nothing placed is moved, and what does not fit is refused (record 0022, questions 1 and 6).
- Interrupt pipes are placed as before while no isochronous IN stands later than the first microframe. The order of two interrupt pipes' complete-splits is not looked at, as before.

## What it does not reach

An IN of n budgeted microframes can start in microframe 4 - n at the latest. So one interrupt endpoint behind the translator, a keyboard's at any polling period, is enough to refuse a stereo microphone at 48 kHz (192 bytes, two microframes): the interrupt pipe stands in the first microframe, the long IN may not start there beside it, the two after it are kept free for the order, and the next is too late. The stream, its feedback endpoint and a mono microphone (part of a microframe) open beside it. Record 0129 places it.

## Beside it

A submit refused for want of descriptors took one descriptor too many off the schedule: on a full ring the oldest one, still to be sent. It takes back its own alone (`IsoSubmit`, a high-speed pipe).

## Tests

- `test_sched`: a second and a third stream placed later, one refused with its masks as given, a small one in what is left of a used microframe, `Force`, all given back.
- `test_ehci_ctsched`: a stream of 392 bytes with its feedback endpoint; a stream, a microphone and a feedback endpoint beside two keyboards; a short packet of a stream placed later; the order of three streams' siTDs in one frame, linked in three orders; an IN and an interrupt endpoint kept in order whichever opens first; a long IN after a feedback endpoint; 4,000 opens and closes of ten pipes with the budget and the orders checked after each; what still does not fit. The masks are read from the charge and from the siTDs. With the placement as it was, the first of these cases fails.
- `test_ehci_ctsched`: a submit refused on a full ring, every packet before it sent.
- A guest with a full-speed audio device behind a high-speed hub: rdc-usb-windows, `docs/testing/ehci-audio-behind-hub.md`.
