# OHCI reuses an isochronous descriptor still on the controller's done queue

Known issue in releases 0.1.1.0 to 0.1.6.0. Fixed after 0.1.6.0 (design record 0024, section 6).

## What happens

The OHCI core gives an isochronous request's descriptors back to its ring of 64 when the request's frames have passed. The controller may still hold them in its done queue, linked one to the next. When the ring wraps, a new request overwrites such a descriptor and its link. The next walk of the done queue then follows the new link into descriptors that are still scheduled and marks them as returned.

In these releases every isochronous descriptor asks for no hand-over (DelayInterrupt 7), except a request's last one when the controller delivers interrupts. With delivery polled, isochronous traffic alone never makes the controller hand its done queue over. Descriptors then stay on it until another kind of transfer finishes on the same controller, and a stream wraps the ring well before that can be relied on.

## What it can do

This was found by reading the code and reproduced on the host model. No field report names it, and no guest or hardware reading shows it. From the code, the possible effects are:

- the walk goes round the ring up to its bound of 4,096 links in one poll;
- a descriptor marked as returned too early lets the close of the pipe free a ring that the done queue still names. A later walk then loses the queue at that address, and transfers of other pipes queued behind it can stay unfinished.

## Who can meet it

A user with a full-speed isochronous device, such as USB audio (headsets, speakers, sound adapters) or a webcam, on a USB 1.1 port that an OHCI controller serves, with that controller run by a driver built from this core. In rdc-usb-windows that is `rdcuehci.sys`. A device behind a USB 2.0 hub that runs at high speed on an EHCI or xHCI controller does not meet it, but one behind a hub on an OHCI port does, whatever the hub's version, because the hub then runs at full speed. Devices on EHCI, UHCI and xHCI controllers do not meet it, and neither do keyboards, mice, storage or network adapters, which have no isochronous pipes.
