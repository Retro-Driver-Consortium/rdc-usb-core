# OHCI refuses an isochronous request with a zero-length packet

Known issue, open. Present in 0.1.6.0 and unchanged by the release after it. Source review of the UHCI, OHCI and EHCI cores.

## What was observed

`IsoSubmit` in [hcohci.c](../../src/ohci/hcohci.c) refuses a request with `USB_ERR_PARAM` when a packet it can still schedule has Length 0. Nothing is queued. A leading packet that is already too late to schedule is dropped before this check, whatever its Length. OHCI 1.0a, section 4.3.2.3.2, allows such a packet, written as two equal offsets in the ITD, and `rdcuhost.h` states no smallest Length. The UHCI and EHCI cores and the shared checks in [rdcudev.c](../../src/common/rdcudev.c) accept one.

## Who can meet it

A client that sends isochronous data to a full-speed device on an OHCI controller and leaves one frame empty between others. In rdc-usb-windows, `rdcuehci.sys` accepts a URB in which two packets have the same offset and passes the empty packet on. The request, or the piece of it with that packet, then fails as an invalid parameter. No field report names it, and no reading shows it.
