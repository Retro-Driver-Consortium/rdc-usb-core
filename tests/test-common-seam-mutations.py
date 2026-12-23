#!/usr/bin/env python3
"""Require each altered copy to fail the shared layer's case moved from the seam.

The interim seam's cases of the shared layer moved onto the fake host of the
contract (release 2, task 2.3-2; docs/testing/seam-cases-common.md) are in
tests/host/test_ct_drain.c, test_ct_hub.c, test_ct_sleep.c,
test_ct_irqthread.c and test_ct_iso.c.
The judge, what it requires and --anchors are in tests/seam_mutations.py.
"""

import seam_mutations

XFER = "src/common/usbxfer.c"
CTL = "src/common/rdcuctl.c"
HUB = "src/common/usbhub.c"
ENUM = "src/common/usbenum.c"
ISO = "src/common/usbiso.c"
DRAIN = "test_ct_drain"
HUBS = "test_ct_hub"
SLEEP = "test_ct_sleep"
IRQ = "test_ct_irqthread"
FRAMES = "test_ct_iso"
COMMON = "test_ctlcommon"
REQUESTS = "src/common/rdcudev.c"
DEVICES = "test_ctdev"
SUITES = (DRAIN, HUBS, SLEEP, IRQ, FRAMES, DEVICES, COMMON)

# (file, suite, anchor, replacement, case or cases whose FAIL line must show)
MUTATIONS = (
    # ---- the drain's epochs and the done lists (test_ct_drain) ----
    # the drain counts the runs of its own epoch
    (XFER, DRAIN,
     "    Hc->DoneEpoch = 0;\n    left = Hc->DoneRuns[1];",
     "    Hc->DoneEpoch = 0;\n    left = Hc->DoneRuns[0];",
     ("a run parked when the drain opened", "a run taken before the drain opened")),
    # the open makes the drain's epoch
    (XFER, DRAIN,
     "    Hc->DoneEpoch = 1;\n",
     "    Hc->DoneEpoch = 0;\n",
     ("a run parked when the drain opened", "a second drain, the epoch opened again")),
    # a run is uncounted in the epoch it was taken in
    (XFER, DRAIN,
     "    Hc->DoneRuns[Epoch]--;",
     "    Hc->DoneRuns[Epoch == 2 ? 1 : 0]--;",
     "a run parked when the drain opened"),
    # the drain waits until the last callback of its run
    (XFER, DRAIN,
     "        HsSleep(Hc, 1);\n        irql = HsLock(Hc);\n        left = Hc->DoneRuns[1];",
     "        HsSleep(Hc, 1);\n        irql = HsLock(Hc);\n        left = Hc->DoneRuns[1] > 1 ? 1 : 0;",
     "a run with the other processor between its two callbacks"),
    # an end goes to the controller that accepted the transfer
    (XFER, DRAIN,
     "    USB_HC *hc = Xfer->Owner;",
     "    USB_HC *hc = (p != NULL && p->Dev != NULL) ? p->Dev->Hc : Xfer->Owner;",
     "a retained transfer's end on its own controller's list"),
    # an end with no owner goes on no controller's list
    (XFER, DRAIN,
     "    head = (hc != NULL) ? &hc->DoneHead : &LooseHead;",
     "    head = (hc != NULL) ? &hc->DoneHead : (Xfer == NULL) ? &LooseHead : &LooseTail;",
     "an end with no owner"),
    # the removal's end waits for a run still going on
    (XFER, DRAIN,
     "    Hc->DoneGone = 1;\n    last = (BOOLEAN)(Hc->DoneRuns[0] == 0 && Hc->DoneRuns[1] == 0);",
     "    Hc->DoneGone = 1;\n    last = (BOOLEAN)(Hc->DoneRuns[1] == 0);",
     ("a controller removed while a run of its own goes on", "a controller removed from its own callback")),
    # a sleeping controller is not polled
    (XFER, DRAIN,
     "    if (Hc->Running && !Hc->Sleeping) {\n        Hc->Ops->Poll(Hc);",
     "    if (Hc->Running) {\n        Hc->Ops->Poll(Hc);",
     "a list of a controller not polled"),
    # the interrupt entry of a closed controller answers FALSE
    (XFER, DRAIN,
     "    if (Hc->Closed || Hc->IrqWindowClosed ||",
     "    if (Hc->IrqWindowClosed ||",
     "the interrupt entry of each controller"),
    # a release the core refuses keeps the memory
    (CTL, DRAIN,
     "        if (released != USB_OK && !Hc->DmaKept) {",
     "        if (released == USB_ERR_DMAKEPT && !Hc->DmaKept) {",
     ("a release answering USB_ERR_IO", "a release answering USB_ERR_BUSY")),
    # the release calls back what the core's release ended
    (CTL, DRAIN,
     "        /* EHCI may have ended held transfers that still name detached state. */\n        UsbXferRunDone(Hc);\n",
     "",
     "a transfer ended by the release"),

    # ---- the multiple-TT setting (test_ct_hub) ----
    # only a hub of protocol 2 has the setting
    (HUB, HUBS,
     "Dev->DevDesc[6] != 2 ||",
     "Dev->DevDesc[6] == 0 ||",
     "a hub of protocol 1 whose configuration has a setting 1"),
    # HubMtt once the setting is answered
    (HUB, HUBS,
     "        *Ep = ep;\n        *Mtt = 1;",
     "        *Ep = ep;",
     "a hub of protocol 2 with setting 1, RdcUsbHubMultiTt 1"),
    # the status pipe on the setting's endpoint
    (HUB, HUBS,
     "        *Ep = ep;\n        *Mtt = 1;",
     "        if (If == NULL) {\n            *Ep = ep;\n        }\n        *Mtt = 1;",
     "a hub of protocol 2 with setting 1, RdcUsbHubMultiTt 1"),
    # an interface descriptor read by its bLength
    (HUB, HUBS,
     "if (d[1] != USB_DT_INTERFACE || d[0] < 9 || d[2] != If[2]",
     "if (d[1] != USB_DT_INTERFACE || d[2] != If[2]",
     "protocol 2, setting 1's interface descriptor of bLength 8"),
    # an endpoint descriptor read by its bLength
    (HUB, HUBS,
     "if (ep[0] >= 7 && (ep[3] & 3) == USB_EP_INTERRUPT",
     "if ((ep[3] & 3) == USB_EP_INTERRUPT",
     "protocol 2, setting 1's endpoint of bLength 6"),
    # a stall leaves setting 0, no second request
    (HUB, HUBS,
     "    if (r != USB_ERR_STALL) {\n        r = UsbSetInterface(Dev, If[2], 0);",
     "    if (r != USB_OK) {\n        r = UsbSetInterface(Dev, If[2], 0);",
     "setting 1 stalled"),
    # setting 0 not answered fails the attach
    (HUB, HUBS,
     "            UsbLog(LOG_ERR, \"device %u: hub setting failed (%d)\\n\", Dev->Index, r);\n            return USB_ERR_IO;",
     "            UsbLog(LOG_ERR, \"device %u: hub setting failed (%d)\\n\", Dev->Index, r);\n            return USB_OK;",
     ("setting 1 and setting 0 not answered", "setting 1 not answered, setting 0 stalled")),
    # RdcUsbHubMultiTt 1 alone selects
    (HUB, HUBS,
     "\"RdcUsbHubMultiTt\", 0) != 1",
     "\"RdcUsbHubMultiTt\", 0) == 0",
     "a hub of protocol 2, RdcUsbHubMultiTt 2"),
    # a high speed hub alone
    (HUB, HUBS,
     "    if (Dev->Speed != USB_SPEED_HIGH || Dev->DevDesc[6] != 2",
     "    if (Dev->DevDesc[6] != 2",
     "a hub at full speed reporting protocol 2"),
    # the log line's suffix
    (HUB, HUBS,
     "           mtt ? \", a TT per port\" : \"\");",
     "           \"\");",
     "a hub of protocol 2 with setting 1, RdcUsbHubMultiTt 1"),

    # ---- Clear TT Buffer (test_ct_hub) ----
    # wIndex the device's port on a hub of a TT per port
    (HUB, HUBS,
     "    return (UCHAR)(d->TtHub->HubMtt ? d->TtPort : 1);",
     "    return (UCHAR)(d->TtHub->HubMtt ? 1 : 1);",
     ("a translator per port", "a request left for address 0 on port 2, a translator per port")),
    # an entry is the TT port's
    (HUB, HUBS,
     "                     t->Port == TtPortOf(Pipe->Dev));",
     "                     t->Port != 0);",
     "reports from ports 2 and 4 not merged, a translator per port"),
    # an entry's end releases its pipe's hold
    (HUB, HUBS,
     "    return (BOOLEAN)(p != NULL && TtRelease(p));",
     "    return (BOOLEAN)(p != NULL && p->Type == USB_EP_CONTROL && TtRelease(p));",
     ("a split bulk IN ended by a transaction error, its callback submitting again", "a report merged with one queued")),
    # a control endpoint is cleared both ways
    (HUB, HUBS,
     "            r2 = TtRequest(h, (USHORT)(value | 0x8000), t->Port);",
     "            r2 = USB_OK;",
     "a split control transfer ended by a transaction error, then retried"),
    # a failed request logged
    (HUB, HUBS,
     "            UsbLog(LOG_ERR, \"device %u: clear TT buffer of address %u endpoint %u failed (%d); released\\n\",\n"
     "                   h->Dev->Index, t->Address, t->Endpoint, r);\n",
     "",
     ("the hub stalls the request", "the hub does not answer the request")),
    # a released device's address given back once its request is sent
    (HUB, HUBS,
     "    if (keep) {\n        TtFreeAddress(h, t->Address);\n    }",
     "    if (keep && h == NULL) {\n        TtFreeAddress(h, t->Address);\n    }",
     "a device released with a request queued"),
    # a full table logged
    (HUB, HUBS,
     "        UsbLog(LOG_ERR, \"device %u: no room to clear a TT buffer of endpoint %u\\n\", d->Index, Pipe->Endpoint);\n",
     "",
     "a full table"),
    # the reopened pipe waits for the request still queued
    (HUB, HUBS,
     "                t->Pipe = Pipe;\n                Pipe->TtHold |= USB_TT_HELD;\n                break;",
     "                t->Pipe = Pipe;\n                break;",
     ("a pipe closed and opened again with its request queued",
      "a request left for address 0 on port 2, a translator per port")),
    # a controller marked removed reports nothing
    (HUB, HUBS,
     "        d->Hc->Removed || d->Hc->Failed) {",
     "        d->Hc->Failed) {",
     "no request for a controller marked removed"),
    # only control and bulk endpoints are held
    (HUB, HUBS,
     "(Pipe->Type != USB_EP_CONTROL && Pipe->Type != USB_EP_BULK)",
     "(Pipe->Type == USB_EP_ISOCH)",
     "no request for a high speed device, an interrupt or isochronous pipe"),
    # the wake taken once
    (HUB, HUBS,
     "    BOOLEAN wake = (BOOLEAN)(Hc->TtWake != 0);\n\n    Hc->TtWake = 0;",
     "    BOOLEAN wake = (BOOLEAN)(Hc->TtWake != 0);\n",
     ("a report merged with one queued", "each controller its own hubs")),
    # the hub detached drops its entries, their holds released
    (HUB, HUBS,
     "        if (t->State != TT_FREE && TtEnd(h, t)) {",
     "        if (t->State != TT_FREE && t->Type == USB_EP_CONTROL && TtEnd(h, t)) {",
     "the hub detached with a request queued"),
    # the synchronous transfer sends the request when held at its submission
    (XFER, HUBS,
     "    if (X->Pipe->TtHold & USB_TT_DEFERRED) {\n        UsbTtClearSend(hc, X->Pipe);\n    }",
     "",
     "a synchronous control transfer held between its test and its submission"),
    # the work pass sends the requests before the hubs' service
    (CTL, HUBS,
     "    if (!Cancelled(Hc)) {\n        UsbTtClearSend(Hc, NULL);\n    }\n    if (!Cancelled(Hc) && Hc->Running) {\n        UsbPortPoll(Hc);\n    }\n"
     "    if (!Cancelled(Hc)) {\n        HubServiceAll(Hc);\n    }",
     "    if (!Cancelled(Hc) && Hc->Running) {\n        UsbPortPoll(Hc);\n    }\n"
     "    if (!Cancelled(Hc)) {\n        HubServiceAll(Hc);\n    }\n    if (!Cancelled(Hc)) {\n        UsbTtClearSend(Hc, NULL);\n    }",
     "the work entry's pass sends the requests first"),

    # ---- the sleep (test_ct_sleep) ----
    # every device of the controller marked
    (CTL, SLEEP,
     "        if (dev->InUse || Mark == 0) {",
     "        if (dev->InUse && Mark == 0) {",
     "the marks and the walks while it sleeps"),
    # an isochronous submit refused while the controller sleeps
    (XFER, SLEEP,
     "    if (p->Type == USB_EP_ISOCH && hc->Sleeping) {",
     "    if (p->Type == USB_EP_ISOCH && hc->Sleeping == USB_SLEEP_STOPPED) {",
     "the marks and the walks while it sleeps"),
    # a UHCI's and an OHCI's submit held while they sleep
    (XFER, SLEEP,
     "    if (r != 0 || (hc->Sleeping && (hc->Type == HC_UHCI || hc->Type == HC_OHCI))) {",
     "    if (r != 0 || (hc->Sleeping && hc->Type == HC_UHCI)) {",
     "an OHCI's bulk submit while it sleeps"),
    # no port of a sleeping controller read
    (ENUM, SLEEP,
     "    if (Hc->Sleeping || (Hc->Ehci != NULL",
     "    if (Hc->Sleeping == USB_SLEEP_STOPPED || (Hc->Ehci != NULL",
     "the marks and the walks while it sleeps"),
    # the hub service passes a sleeping hub over
    (HUB, SLEEP,
     "        if (Hc->Hubs[i] != NULL && !Hc->Hubs[i]->Dev->Sleeping) {",
     "        if (Hc->Hubs[i] != NULL) {",
     "the marks and the walks while it sleeps"),
    # the resume keeps the ports the core keeps
    (CTL, SLEEP,
     "        if (!(Keep & (1UL << (port - 1))) && Hc->RootDev[port] != NULL) {",
     "        if (!(Keep & (1UL << port)) && Hc->RootDev[port] != NULL) {",
     ("resume kept", "clear TT queued before the suspend")),
    # a kept hub reads every port at its next service
    (CTL, SLEEP,
     "            HubResumed(dev);",
     "            (void)dev;",
     "resume kept"),
    # the wake asks for the worker
    (CTL, SLEEP,
     "    UsbCtlSleepMarks(Hc, 0);\n    HsUnlock(Hc, irql);\n    HsKick(Hc);\n    HsWake(Hc);",
     "    UsbCtlSleepMarks(Hc, 0);\n    HsUnlock(Hc, irql);\n    HsKick(Hc);",
     "resume kept"),
    # the stop clears the controller's mark before the detach
    (CTL, SLEEP,
     "        HsDev(Hc, i)->Sleeping = 0;\n    }\n    Hc->Sleeping = 0;",
     "        HsDev(Hc, i)->Sleeping = 0;\n    }",
     ("stop while sleeping", "suspend or resume fails IO")),
    # a lost state with the halt proven answers RDCU_E_LOST
    (CTL, SLEEP,
     "    return (Error == USB_ERR_LOST && proven) ? RDCU_E_LOST : RDCU_E_FAILED;",
     "    return RDCU_E_FAILED;",
     "resume LOST"),
    # a sleeping hub's entries passed over by the sender
    (HUB, SLEEP,
     "        if (h == NULL || h->Dev->Sleeping) {\n            continue;\n        }\n        for (k = 0; k < HUB_TT_CLEARS; k++) {\n"
     "            TT_CLEAR *t = &h->TtClear[k];\n            if (t->State != TT_QUEUED) {",
     "        if (h == NULL) {\n            continue;\n        }\n        for (k = 0; k < HUB_TT_CLEARS; k++) {\n"
     "            TT_CLEAR *t = &h->TtClear[k];\n            if (t->State != TT_QUEUED) {",
     ("clear TT queued before the suspend", "clear TT queued while sleeping")),
    # one pipe's send leaves a sleeping hub's pipe held
    (HUB, SLEEP,
     "            } else if (TtAsleep(Pipe)) {",
     "            } else if (TtAsleep(Pipe) && Pipe->Type == USB_EP_ISOCH) {",
     ("clear TT queued before the suspend", "clear TT queued while sleeping")),

    # ---- the interrupt switch against a second thread (test_ct_irqthread) ----
    # the switch on tests the controller again under the lock after the PCI step
    (XFER, IRQ,
     "    if (r == USB_OK) {\n        r = IrqUsable(Hc);\n        if (r == USB_OK) {\n            Hc->Irq.Armed = 1;",
     "    if (r == USB_OK) {\n        if (r == USB_OK) {\n            Hc->Irq.Armed = 1;",
     ("the switch on, a poll that fails the controller, the PCI line enabled",
      "the switch on, a poll that fails the controller, before lock 2")),
    # each step inside the exclusion of the handler
    (XFER, IRQ,
     "    HsIrqSync(Hc, IrqSyncRun, &s);\n    return s.Answer;",
     "    (void)IrqSyncRun(&s);\n    return s.Answer;",
     ("the switch on, a handler in progress", "the switch off, a handler in progress")),
    # the watchdog's pending read inside the exclusion
    (XFER, IRQ,
     "        pending = IrqSync(Hc, USB_IRQ_PENDING, NULL, FALSE);",
     "        pending = Hc->Ops->IrqStep(Hc, USB_IRQ_PENDING);",
     "the watchdog's read, a handler in progress"),
    # the quiesce writes nothing to a controller marked removed
    (XFER, IRQ,
     "    if (Hc->Removed || Hc->Retired) {\n        return USB_ERR_NODEV;\n    }\n    if (Hc->Ops->IrqStep == NULL) {\n        return USB_OK;",
     "    if (Hc->Ops->IrqStep == NULL) {\n        return USB_OK;",
     ("the switch off, a poll that finds the controller gone, lock 1 taken",
      "the switch off, a poll that finds the controller gone, lock 1 let go")),
    # the PCI step's own test of a removal
    (XFER, IRQ,
     "    HsUnlock(Hc, irql);\n    if (gone) {\n        return USB_ERR_NODEV;\n    }",
     "    HsUnlock(Hc, irql);\n    (void)gone;",
     "the switch off, a poll that finds the controller gone, before lock 2"),
    # a failed enable until the removal is established
    (XFER, IRQ,
     "    if (r == USB_ERR_NODEV && !Hc->Removed && !Hc->Retired) {\n        r = USB_ERR_IO;\n    }\n    if (r == USB_OK) {\n        Hc->IrqCommand.Masked = 0;",
     "    if (r == USB_OK) {\n        Hc->IrqCommand.Masked = 0;",
     ("the switch on, a poll that finds the controller gone, lock 2 taken",
      "the switch on, a poll that finds the controller gone, inside the exclusion, before the step")),
    # the switch on publishes the live mode under the lock with the step
    (XFER, IRQ,
     "        Hc->IrqCommand.Masked = 0;\n        Hc->Irq.Live = 1;\n        Hc->Irq.Fallback = 0;\n        Hc->Irq.MaskReported = 0;\n"
     "        IrqCountsClear(Hc);\n    }\n    HsUnlock(Hc, irql);",
     "        Hc->IrqCommand.Masked = 0;\n        Hc->Irq.Fallback = 0;\n        Hc->Irq.MaskReported = 0;\n"
     "        IrqCountsClear(Hc);\n    }\n    HsUnlock(Hc, irql);\n    if (r == USB_OK) {\n        Hc->Irq.Live = 1;\n    }",
     "the switch on, a poll that finds nothing, lock 2 let go"),

    # ---- the isochronous slice on the frame axis (test_ct_iso) ----
    # the counter read of a controller not running
    (ISO, FRAMES,
     "Hc->Running && !Hc->Sleeping && !Hc->Failed && !Hc->Removed &&",
     "!Hc->Sleeping && !Hc->Failed && !Hc->Removed &&",
     "the axis on the host's clock"),
    # of one asleep
    (ISO, FRAMES,
     "Hc->Running && !Hc->Sleeping && !Hc->Failed && !Hc->Removed &&",
     "Hc->Running && !Hc->Failed && !Hc->Removed &&",
     "the axis on the host's clock"),
    # of a failed one
    (ISO, FRAMES,
     "Hc->Running && !Hc->Sleeping && !Hc->Failed && !Hc->Removed &&",
     "Hc->Running && !Hc->Sleeping && !Hc->Removed &&",
     "the axis on the host's clock"),
    # of a removed one
    (ISO, FRAMES,
     "Hc->Running && !Hc->Sleeping && !Hc->Failed && !Hc->Removed &&",
     "Hc->Running && !Hc->Sleeping && !Hc->Failed &&",
     "the axis on the host's clock"),
    # of a retired one
    (ISO, FRAMES,
     "        !Hc->Retired && Hc->Ops->FrameRead(",
     "        Hc->Ops->FrameRead(",
     "the axis on the host's clock"),
    # the microframe read not given
    (ISO, FRAMES,
     "        *Uf = uf;\n",
     "        *Uf = USB_NO_UFRAME;\n",
     "the axis on the host's clock"),
    # the clock not the host's
    (ISO, FRAMES,
     "mask, OsTimeMs());",
     "mask, 0);",
     "the axis on the host's clock"),
    # the counter's mask not the core's
    (ISO, FRAMES,
     "RdcuIsoAxisRead(&Hc->IsoAxis, raw, mask,",
     "RdcuIsoAxisRead(&Hc->IsoAxis, raw, 0x7FF,",
     "the axis on the host's clock"),
    # an idle answer given a microframe
    (ISO, FRAMES,
     "    *Uf = USB_NO_UFRAME;",
     "    *Uf = 0;",
     "the axis on the host's clock"),
    # the frame not the axis's
    (ISO, FRAMES,
     "        return RdcuIsoAxisRead(&Hc->IsoAxis, raw, mask, OsTimeMs());",
     "        (void)RdcuIsoAxisRead(&Hc->IsoAxis, raw, mask, OsTimeMs());\n        return raw;",
     "the axis on the host's clock"),
    # the counter read without the lock
    (ISO, FRAMES,
     "    irql = HsLock(Hc);\n    f = UsbIsoFrameNow(Hc, &u);",
     "    f = UsbIsoFrameNow(Hc, &u);\n    irql = HsLock(Hc);",
     "the axis on the host's clock"),
    # limits given by a core without FrameRead
    (ISO, FRAMES,
     "    if (hc->Ops->FrameRead == NULL) {\n        return USB_ERR_PARAM;\n    }\n",
     "",
     "a table without FrameRead"),
    # limits of a pipe not open
    (ISO, FRAMES,
     "    if (!Pipe->Opened) {",
     "    if (!Pipe->Opened && Pipe->MaxPacket == 0) {",
     "a pipe's limits"),
    # limits past the absence notice
    (ISO, FRAMES,
     "    if (Pipe->Dev->Absent) {",
     "    if (Pipe->Dev->Absent && !Pipe->Dev->Gone) {",
     "a pipe's limits"),
    # limits refused before it, at Gone
    (ISO, FRAMES,
     "    if (Pipe->Dev->Absent) {",
     "    if (Pipe->Dev->Gone) {",
     "a pipe's limits"),
    # a high-speed pipe's transactions not counted
    (ISO, FRAMES,
     "        bytes *= Pipe->Mult;",
     "        bytes *= 1;",
     "a pipe's limits"),
    # a full-speed packet multiplied
    (ISO, FRAMES,
     "    if (Pipe->Dev->Speed == USB_SPEED_HIGH && Pipe->Mult > 1) {",
     "    if (Pipe->Mult > 1) {",
     "a pipe's limits"),
    # the interval not in microframes
    (ISO, FRAMES,
     "    Info->IntervalUframes = Pipe->IsoSlots;",
     "    Info->IntervalUframes = Pipe->Interval;",
     "a pipe's limits"),
    # the pipe's grant not given
    (ISO, FRAMES,
     "Pipe->IsoMaxPackets ? Pipe->IsoMaxPackets : hc->IsoMaxPackets;",
     "Pipe->IsoMaxPackets;",
     "a pipe's limits"),
    # the window behind not given
    (ISO, FRAMES,
     "    Info->Behind = USB_ISO_BEHIND_FRAMES;",
     "    Info->Behind = USB_ISO_AHEAD_FRAMES;",
     "a pipe's limits"),
    # nor its span
    (ISO, FRAMES,
     "    Info->Span = USB_ISO_SPAN_FRAMES;",
     "    Info->Span = 0;",
     "a pipe's limits"),

    # ==== the altered copies of the interim seam's records ====
    # (docs/testing/seam-altered-copies.md names the record of each)
    # entries: the stop's callbacks not asked of a deferred run
    (CTL, DRAIN,
     "       after the close */\n    HsPollAfter(Hc);\n}",
     "       after the close */\n}",
     "a stop with a transfer outstanding"),
    # switch: no unwind of the PCI enable
    (XFER, IRQ,
     "            (void)UsbIrqQuiesce(Hc);\n        }\n        return r;\n    }\n    /* a completion",
     "            Hc->Irq.Live = 0;\n        }\n        return r;\n    }\n    /* a completion",
     ("the switch on, a poll that fails the controller, lock 1 taken",
      "the switch on, a poll that fails the controller, lock 1 let go")),
    # entries: a start that does not clear Failed
    (CTL, COMMON,
     "    Hc->Failed = 0;\n    Hc->Sleeping = 0;",
     "    Hc->Sleeping = 0;",
     "two starts of one controller"),
    # tt: the direction bit inverted
    (HUB, HUBS,
     "(USHORT)(value | (t->DirIn ? 0x8000 : 0))",
     "(USHORT)(value | (t->DirIn ? 0 : 0x8000))",
     ("a split bulk IN ended by a transaction error, its callback submitting again",
      "a split bulk OUT ended by babble")),
    # tt: the address at bit 3
    (HUB, HUBS,
     "((USHORT)t->Address << 4)",
     "((USHORT)t->Address << 3)",
     ("a split bulk IN ended by a transaction error, its callback submitting again",
      "a split bulk OUT ended by babble")),
    # tt: the type at bit 12
    (HUB, HUBS,
     "((USHORT)t->Type << 11)",
     "((USHORT)t->Type << 12)",
     ("a split bulk IN ended by a transaction error, its callback submitting again",
      "a split bulk OUT ended by babble")),
    # tt: wIndex the device's port on a single translator
    (HUB, HUBS,
     "(UCHAR)(d->TtHub->HubMtt ? d->TtPort : 1)",
     "(UCHAR)d->TtPort",
     ("a split bulk IN ended by a transaction error, its callback submitting again",
      "a split bulk OUT ended by babble")),
    # tt: a failed request keeps the hold
    (HUB, HUBS,
     "                   h->Dev->Index, t->Address, t->Endpoint, r);\n        }",
     "                   h->Dev->Index, t->Address, t->Endpoint, r);\n            return;\n        }",
     ("the hub stalls the request",
      "the hub does not answer the request")),
    # tt: the hold's end submits nothing
    (HUB, HUBS,
     "    return UsbDlFeed(p);",
     "    return FALSE;",
     ("a split bulk IN ended by a transaction error, its callback submitting again",
      "the hub does not answer the request")),
    # tt: no merge
    (HUB, HUBS,
     "        if (t->State == TT_QUEUED && TtMatch(t, Pipe) && (t->Pipe == NULL || t->Pipe == Pipe)) {",
     "        if (t->State == TT_QUEUED && t->Seq == 0 && TtMatch(t, Pipe) && (t->Pipe == NULL || t->Pipe == Pipe)) {",
     ("a report merged with one queued",
      "reports from ports 2 and 4 merged, a single translator")),
    # tt: the newest sent first
    (HUB, HUBS,
     "(LONG)(t->Seq - best->Seq) < 0",
     "(LONG)(t->Seq - best->Seq) > 0",
     ("a report merged with one queued",
      "reports from ports 2 and 4 not merged, a translator per port")),
    # tt: no deferral
    (REQUESTS, HUBS,
     "        p->TtHold |= USB_TT_DEFERRED;\n",
     "",
     ("a split bulk IN ended by a transaction error, its callback submitting again",
      "a cancel of a deferred transfer")),
    # tt: no deferral (the held pipe submits)
    (REQUESTS, HUBS,
     "Pipe->Gate != 0 || Pipe->TtHold != 0 || Pipe->HeldHead",
     "Pipe->Gate != 0 || Pipe->HeldHead",
     ("a split bulk IN ended by a transaction error, its callback submitting again",
      "a cancel of a deferred transfer")),
    # tt: held requests not ended by the cancel
    (XFER, HUBS,
     "    UsbDlEndHeld(Pipe);\n    if (Pipe->Cur",
     "    if (Pipe->Cur",
     "a cancel of a deferred transfer"),
    # tt: neither inline send
    (XFER, HUBS,
     ("    if (X->Pipe->TtHold != 0) {\n        UsbTtClearSend(hc, X->Pipe);\n    }\n",
      "    if (X->Pipe->TtHold & USB_TT_DEFERRED) {\n        UsbTtClearSend(hc, X->Pipe);\n    }\n"),
     ("",
      ""),
     ("a split control transfer ended by a transaction error, then retried",
      "a synchronous control transfer held between its test and its submission")),
    # tt: no wake (the poll)
    (XFER, HUBS,
     "    if (wake) {\n        HsWake(Hc);\n    }\n",
     "    (void)wake;\n",
     ("a split bulk IN ended by a transaction error, its callback submitting again",
      "a cancel of an active split")),
    # tt: no wake (the report)
    (HUB, HUBS,
     "    free->Pipe = Pipe;\n    Pipe->TtHold |= USB_TT_HELD;\n    d->Hc->TtWake = 1;",
     "    free->Pipe = Pipe;\n    Pipe->TtHold |= USB_TT_HELD;",
     ("a split bulk IN ended by a transaction error, its callback submitting again",
      "a cancel of an active split")),
    # tt: no forget at a pipe's close
    (XFER, HUBS,
     "    UsbTtClearForget(Pipe);\n    Pipe->Opened = 0;",
     "    Pipe->Opened = 0;",
     ("a device released with a request queued",
      "a device released from port 3 with a request queued, a translator per port")),
    # tt: the hub's entries not dropped at its detach
    (HUB, HUBS,
     "        if (t->State != TT_FREE && TtEnd(h, t)) {",
     "        if (h == NULL && TtEnd(h, t)) {",
     "the hub detached with a request queued"),
    # tt: an entry keyed by the slot
    (HUB, HUBS,
     "t->Address == Pipe->Dev->Address && t->Endpoint",
     "t->Dev == Pipe->Dev && t->Endpoint",
     ("a request left for address 0 on port 2, a translator per port",
      "a request left for address 0 on port 2, a single translator")),
    # mtt: HubMtt 1 before SET_INTERFACE
    (HUB, HUBS,
     "    r = UsbSetInterface(Dev, If[2], 1);",
     "    Dev->HubMtt = 1;\n    r = UsbSetInterface(Dev, If[2], 1);",
     "a hub of protocol 2 with setting 1, RdcUsbHubMultiTt 1"),
    # mtt: the selection after the ports are powered
    (HUB, HUBS,
     ("    r = HubSelectTt(Dev, If, End, &ep, &mtt);\n    if (r != USB_OK) {\n        OsFree(h);\n"
      "        return r;\n    }\n",
      "        HubPortFeature(h, USB_REQ_SET_FEATURE, HUB_PORT_POWER, port);\n    }\n"),
     ("",
      "        HubPortFeature(h, USB_REQ_SET_FEATURE, HUB_PORT_POWER, port);\n    }\n"
      "    r = HubSelectTt(Dev, If, End, &ep, &mtt);\n    if (r != USB_OK) {\n        return r;\n    }\n"),
     ("a hub of protocol 2 with setting 1, RdcUsbHubMultiTt 1",
      "setting 1 not answered, setting 0 answered")),
    # mtt: the HUB not freed when the selection fails
    (HUB, HUBS,
     "    r = HubSelectTt(Dev, If, End, &ep, &mtt);\n    if (r != USB_OK) {\n        OsFree(h);\n",
     "    r = HubSelectTt(Dev, If, End, &ep, &mtt);\n    if (r != USB_OK) {\n",
     ("setting 1 and setting 0 not answered",
      "setting 1 not answered, setting 0 stalled")),
    # mtt: a failure other than a stall taken as a stall
    (HUB, HUBS,
     "    if (r != USB_ERR_STALL) {",
     "    if (r == USB_OK) {",
     ("setting 1 not answered, setting 0 answered",
      "setting 1 and setting 0 not answered")),
    # mtt: the protocol not checked
    (HUB, HUBS,
     " || Dev->DevDesc[6] != 2 ||",
     " ||",
     ("a hub of protocol 1 with one setting",
      "a hub of protocol 1 whose configuration has a setting 1")),
    # mtt: setting 1's protocol not checked
    (HUB, HUBS,
     " ||\n            d[7] != 2) {",
     ") {",
     "protocol 2, setting 1 of protocol 1"),
    # sleep: the interrupt entry with the window closed
    (XFER, SLEEP,
     "    if (Hc->Closed || Hc->IrqWindowClosed ||\n",
     "    if (Hc->Closed ||\n",
     "the marks and the walks while it sleeps"),
    # sleep: a port kept whatever it reads
    (CTL, SLEEP,
     "        if (!(Keep & (1UL << (port - 1))) && ",
     "        if (Hc == NULL && Keep == 0 && ",
     "resume kept"),
    # sleep: the callbacks not kicked
    (CTL, SLEEP,
     "    HsKick(Hc);\n    HsWake(Hc);\n}\n\n/* Any thread allowed",
     "    HsWake(Hc);\n}\n\n/* Any thread allowed",
     "resume kept"),
    # entries: a stop of a removed controller marks kept after the detach
    (CTL, SLEEP,
     "    if (Hc->Removed) {\n        Hc->DmaKept = 1;\n    }\n    HsUnlock(Hc, irql);\n\n    /* 2:",
     "    HsUnlock(Hc, irql);\n\n    /* 2:",
     "suspend or resume fails NODEV"),
    # entries: a release refused not marked kept
    (CTL, DRAIN,
     "            (void)UsbCtlKeepRelease(Hc, released);\n",
     "",
     ("a release answering USB_ERR_IO",
      "a release answering USB_ERR_BUSY")),
    # cancel: UsbCancelPipe without its return on an empty queue
    (XFER, DRAIN,
     "    if (Pipe->Cur == NULL) {\n        return;\n    }\n    /* a deferred",
     "    /* a deferred",
     "a cancel of a queue that reads empty, from a callback"),
    # cancel: the abort loop ending one transfer
    (XFER, DRAIN,
     "    irql = HsLock(Pipe->Dev->Hc);\n    while (Pipe->Cur != NULL) {\n"
     "        UsbXferDone(Pipe->Cur, USB_ERR_ABORTED, 0);\n    }",
     "    irql = HsLock(Pipe->Dev->Hc);\n    if (Pipe->Cur != NULL) {\n"
     "        UsbXferDone(Pipe->Cur, USB_ERR_ABORTED, 0);\n    }",
     "a cancel of a queue of two"),
    # cancel: the final poll left out
    (XFER, DRAIN,
     "    HsUnlock(Pipe->Dev->Hc, irql);\n    HsPollAfter(Pipe->Dev->Hc);\n}",
     "    HsUnlock(Pipe->Dev->Hc, irql);\n}",
     "a cancel of a queue of two"),
    # drain: runs not counted
    (XFER, DRAIN,
     ("        Hc->DoneRuns[*Epoch]++;",
      "    Hc->DoneRuns[Epoch]--;"),
     ("        ;",
      "    (void)Epoch;"),
     ("a run parked when the drain opened",
      "a second drain, the epoch opened again")),
    # retained: a transfer on client pages ended after a halt not proven
    (CTL, DEVICES,
     "        if (!Proven && x->Pfn != NULL) {",
     "        if (!Proven && x == NULL) {",
     "the unproven halt holds a page list, ends a contiguous buffer"),
    # retained: every transfer held after a halt not proven
    (CTL, DEVICES,
     "        if (!Proven && x->Pfn != NULL) {",
     "        if (!Proven) {",
     "the unproven halt holds a page list, ends a contiguous buffer"),
    # drain: every run waited for, the caller's own included
    (XFER, DRAIN,
     ("    Hc->DoneEpoch = 0;\n    left = Hc->DoneRuns[1];",
      "        irql = HsLock(Hc);\n        left = Hc->DoneRuns[1];"),
     ("    Hc->DoneEpoch = 0;\n    left = Hc->DoneRuns[0] + Hc->DoneRuns[1];",
      "        irql = HsLock(Hc);\n        left = Hc->DoneRuns[0] + Hc->DoneRuns[1];"),
     ("a run taken before the drain opened",
      "a drain called from a callback")),
    # lists: the owner kept after the end
    (XFER, DRAIN,
     "    Xfer->Owner = NULL;\n    Xfer->Busy = 0;\n    Xfer->Status = Status;",
     "    Xfer->Busy = 0;\n    Xfer->Status = Status;",
     "each controller's callbacks in its order"),
    # lists: the owner kept after a refusal
    (XFER, DRAIN,
     "        Xfer->Owner = NULL;\n        Xfer->Busy = 0;\n        Xfer->Status = r;",
     "        Xfer->Busy = 0;\n        Xfer->Status = r;",
     "a refused submit"),
    # lists: an end with no owner dropped
    (XFER, DRAIN,
     "    head = (hc != NULL)",
     "    if (hc == NULL) {\n        return;\n    }\n    head = (hc != NULL)",
     "an end with no owner"),
    # lists: a controller not polled keeps its list
    (XFER, DRAIN,
     "    wake = UsbTtClearTake(Hc);\n    list = DoneTake(Hc, &epoch);",
     "    wake = UsbTtClearTake(Hc);\n"
     "    list = (Hc->Running && !Hc->Sleeping) ? DoneTake(Hc, &epoch) : NULL;",
     "a list of a controller not polled"),
    # removal: freed at once
    (XFER, DRAIN,
     "    Hc->DoneGone = 1;\n    last = (BOOLEAN)(Hc->DoneRuns[0] == 0 && Hc->DoneRuns[1] == 0);",
     "    Hc->DoneGone = 1;\n    last = TRUE;",
     ("a controller removed while a run of its own goes on",
      "a controller removed from its own callback")),
    # removal: never freed by the run
    (XFER, DRAIN,
     "    if (last) {\n        OsFree(Hc);",
     "    if (last && Hc == NULL) {\n        OsFree(Hc);",
     ("a controller removed while a run of its own goes on",
      "a controller removed from its own callback")),
    # removal: marked before its own run
    (XFER, DRAIN,
     ("    /* not yet marked, so this run's end does not free it */\n",
      "    irql = HsLock(Hc);\n    Hc->DoneGone = 1;"),
     ("    Hc->DoneGone = 1;\n",
      "    irql = HsLock(Hc);"),
     "a controller removed with an end still listed"),
    # removal: its list not taken
    (XFER, DRAIN,
     "    list = DoneTake(Hc, &epoch);\n    HsUnlock(Hc, irql);\n    /* not yet",
     "    epoch = 0;\n    list = NULL;\n    HsUnlock(Hc, irql);\n    /* not yet",
     "a controller removed with an end still listed"),
)


if __name__ == "__main__":
    raise SystemExit(seam_mutations.main("common", SUITES, MUTATIONS))
