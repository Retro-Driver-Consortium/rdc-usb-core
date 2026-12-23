#!/usr/bin/env python3
"""Require each altered copy to fail the OHCI case moved from the seam.

The interim seam's OHCI cases moved onto the fake host of the contract
(release 2, task 2.3-2; docs/testing/seam-cases-ohci.md) are in
tests/host/test_ohci_ctirq.c, test_ohci_ctsched.c, test_ohci_ctdone.c and
test_ohci_ctparts.c.
The judge, what it requires and --anchors are in tests/seam_mutations.py.
"""

import seam_mutations

CORE = "src/ohci/hcohci.c"
SHARED = "src/common/usbxfer.c"
CTL = "src/common/rdcuctl.c"
IRQ = "test_ohci_ctirq"
SCHED = "test_ohci_ctsched"
DONE = "test_ohci_ctdone"
PARTS = "test_ohci_ctparts"
CONTRACT = "test_ohci_ct"

# (file, suite, anchor, replacement, case or cases whose FAIL line must show)
MUTATIONS = (

    # the handler: each enabled cause acknowledged once, in one write
    (CORE, IRQ, "    Wr(o, OR_INTSTATUS, sts & ~INT_WDH);\n", "    Wr(o, OR_INTSTATUS, sts & ~INT_WDH & ~INT_UE);\n",
     "UnrecoverableError alone, on the line"),
    # WritebackDoneHead masked for the poll, not acknowledged
    (CORE, IRQ, "        Wr(o, OR_INTDISABLE, INT_WDH);\n        o->WdhMasked = TRUE;", "        o->WdhMasked = TRUE;",
     "WritebackDoneHead alone, on the line"),
    # a polled controller's handler reads nothing
    (CORE, IRQ, "    if (o == NULL || Hc->Removed || Hc->Retired || !o->IrqCauses) {\n        return FALSE;",
     "    if (o == NULL || Hc->Removed || Hc->Retired) {\n        return FALSE;", "the causes left for the poll, polled"),
    # all ones: removed and kept in one hold
    (CORE, IRQ, "        Hc->Removed = 1;\n        Hc->DmaKept = 1;\n        UsbLog(LOG_ERR, \"ohci: controller gone",
     "        Hc->Removed = 1;\n        UsbLog(LOG_ERR, \"ohci: controller gone", ("all ones, on the line", "all ones, polled")),
    # a removed controller's ports read empty
    (CORE, IRQ, "    if (Hc->Removed || Hc->Failed) {\n        return 0;\n    }\n    sc = Rd(o, OR_RHPORT(Port));",
     "    if (Hc->Failed) {\n        return 0;\n    }\n    sc = Rd(o, OR_RHPORT(Port));", "all ones once, then the registers back, on the line"),
    # a failure ends every transfer with USB_ERR_IO
    (CORE, IRQ, "            OhciFailPipe(q->Pipe);\n        }\n    }\n    for (iso = o->IsoList;", "        }\n    }\n    for (iso = o->IsoList;",
     "a fatal error, on the line"),
    # a failure whose halt is not seen keeps the memory
    (CORE, IRQ, "    if (!halted) {\n        hc->DmaKept = 1;", "    if (!halted) {", "a fatal error, on the line, the halt not seen at the failure"),
    # bus mastering off once the core owns the controller
    (CORE, IRQ, "    OhciBusMaster(Hc, FALSE);\n    /* the host's step after the firmware's hand-off",
     "    OhciBusMaster(Hc, TRUE);\n    /* the host's step after the firmware's hand-off", "bus mastering at the start"),
    # a start failing after it turned bus mastering on turns it off
    (CORE, IRQ, "    OhciBusMaster(Hc, TRUE);\n    o->BmeOn = 1;", "    o->BmeOn = 1;",
     ("bus mastering at the start", "a start that fails after its reset")),
    # the stop of a removed controller logged
    (CORE, IRQ, "        UsbLog(LOG_ERR, \"ohci: removed at the stop; its memory kept\\n\");\n", "",
     ("the stop of a controller marked removed, with a device", "the stop of a controller its poll marked removed, with a device")),
    # the release reading all ones keeps the memory
    (CORE, IRQ, "    ctl = Rd(o, OR_CONTROL);\n    if (ctl == 0xFFFFFFFF) {\n        return UsbCtlKeepRelease(Hc, USB_ERR_DMAKEPT);\n    }",
     "    ctl = Rd(o, OR_CONTROL);\n    if (ctl == 0xFFFFFFFF) {\n        ctl = 0;\n    }", "all ones at the release"),
    # the switch on enables UnrecoverableError
    (CORE, IRQ, "o->SleepIrqSaved ? o->SleepIrq : INT_MIE | INT_WDH | INT_UE);", "o->SleepIrqSaved ? o->SleepIrq : INT_MIE | INT_WDH);",
     ("UnrecoverableError alone, on the line", "the switch on with a done queue pending")),
    # the switch on refused when the controller reads all ones
    (CORE, IRQ, "    case USB_IRQ_ON:\n        if (Rd(o, OR_INTSTATUS) == 0xFFFFFFFF) {\n            return USB_ERR_NODEV;\n        }",
     "    case USB_IRQ_ON:", "the switch refused: all ones inside the section"),
    # the switch off masks every cause
    (CORE, IRQ, "        Wr(o, OR_INTDISABLE, INT_MIE | INT_CAUSES);", "        Wr(o, OR_INTDISABLE, INT_MIE);",
     "the switch off with a done queue pending"),
    # pending only for an enabled cause
    (CORE, IRQ, "(en & INT_MIE) && (sts & en & o->IrqCauses)) ? 1 : 0;", "(en & INT_MIE) && (sts & o->IrqCauses)) ? 1 : 0;",
     "the pending step"),
    # OwnershipChange enabled before the request
    (CORE, IRQ, "        Wr(o, OR_INTENABLE, INT_OC);\n        Wr(o, OR_CMDSTATUS, CS_OCR);",
     "        Wr(o, OR_CMDSTATUS, CS_OCR);\n        Wr(o, OR_INTENABLE, INT_OC);",
     ("released, OwnershipChange left clear by the firmware", "released, OwnershipChange left set by the firmware")),
    # masked before a forced routing change
    (CORE, IRQ, "        Wr(o, OR_INTDISABLE, INT_MIE);\n        (void)Rd(o, OR_INTENABLE);\n        if (Rd(o, OR_CONTROL) & CTL_IR) {",
     "        if (Rd(o, OR_CONTROL) & CTL_IR) {", "dead SMM driver, an enabled event pending"),
    # no SMM driver: MasterInterruptEnable the first write
    (CORE, IRQ, "    if (!(ctl & CTL_IR)) {\n        Wr(o, OR_INTDISABLE, INT_MIE);\n    }", "",
     "no SMM driver, a BIOS driver active"),
    # the take-over owes the controller back
    (CORE, IRQ, "        Hc->Bios.Acquired = 1;\n        Hc->Bios.Owed = 1;", "        Hc->Bios.Acquired = 1;",
     "the lifecycle: the take-over"),
    # the hand-back: OwnershipChange, then MasterInterruptEnable
    (CORE, IRQ, "            MmioWr32(r + OR_INTENABLE, INT_OC);\n            MmioWr32(r + OR_INTENABLE, INT_MIE);",
     "            MmioWr32(r + OR_INTENABLE, INT_MIE);\n            MmioWr32(r + OR_INTENABLE, INT_OC);",
     "the lifecycle: the hand-back, answered within the bound"),
    # USBRESET held 50 ms before the request
    (CORE, IRQ, "            for (i = 0; i < 500; i++) {\n                OsStallUs(100);", "            for (i = 0; i < 400; i++) {\n                OsStallUs(100);",
     "the lifecycle: the hand-back, answered within the bound"),
    # a retry writes the request alone
    (CORE, IRQ, "        if (!Hc->Bios.Offered) {\n            MmioWr32(r + OR_CONTROL, 0);", "        if (1) {\n            MmioWr32(r + OR_CONTROL, 0);",
     "never answering, then a retry"),
    # all ones in the poll after the request refuses
    (CORE, IRQ, "            if (ctl == 0xFFFFFFFF) {\n                goto gone;\n            }\n            if (i >= 1000) {", "            if (i >= 1000) {",
     "all ones in the poll after the request"),
    # the poll's bound of 1,000
    (CORE, IRQ, "            if (i >= 1000) {\n                Hc->Bios.Outcome = USB_BIOS_NO_ANSWER;", "            if (i >= 1001) {\n                Hc->Bios.Outcome = USB_BIOS_NO_ANSWER;",
     "the firmware answering just after the last poll"),
    # a start with Offered set writes the request first
    (CORE, IRQ, "#define OHCI_FIRMWARE_WAIT_MS 1000UL\n        Wr(o, OR_CMDSTATUS, CS_OCR);", "#define OHCI_FIRMWARE_WAIT_MS 1000UL",
     "answered after the call returned, then a start"),
    # the unanswered request no longer outstanding after the start's bound
    (CORE, IRQ, "            Hc->Bios.Offered = 0;\n            UsbLog(LOG_ERR, \"ohci: the firmware did not answer", "            UsbLog(LOG_ERR, \"ohci: the firmware did not answer",
     "a start with Offered set and no answer in 1,000 ms"),
    # the unlink's second turn writes nothing after the host's halt
    (CORE, IRQ, "        if (!o->HostHalt && !o->CoreHalt && !o->Asleep) {\n            Wr(o, OR_CTRLCUR, 0);",
     "        if (!o->CoreHalt && !o->Asleep) {\n            Wr(o, OR_CTRLCUR, 0);", "the host's halt while a bulk endpoint's unlink sleeps"),
    # the Command register written only when it differs
    (SHARED, IRQ, "        if (decode != command) {\n            if (Hc->IrqCommand.Owned) {", "        if (1) {\n            if (Hc->IrqCommand.Owned) {",
     "the Command register as the firmware had it"),
    # an unreadable Command register refuses the hand-back
    (SHARED, IRQ, "    command = HsPciRead(Hc, 4, 2) & 0xFFFF;\n    if (command == 0xFFFF) {\n        return USB_ERR_NODEV;\n    }\n    want =",
     "    command = HsPciRead(Hc, 4, 2) & 0xFFFF;\n    want =", "all ones from the Command register alone"),

    # the tree's leaves
    (CORE, SCHED, "        o->Hcca[i] = o->TreePhys[UsbSchedLeaf(i)];", "        o->Hcca[i] = o->TreePhys[UsbSchedLeaf(0)];",
     "intervals, full and low speed"),
    # the node of period one leads to the isochronous head
    (CORE, SCHED, "        q->Ed[3] = o->Tree[q->Node][3];", "        q->Ed[3] = 0;",
     "intervals, full and low speed"),
    # an interrupt ED's unlink out of its node's chain
    (CORE, SCHED, "            link[3] = q->Ed[3];\n            *pp = q->NodeNext;", "            link[3] = q->EdPhys;\n            *pp = q->NodeNext;",
     "closes, a cancel and a reset"),
    # the full-speed budget
    (CORE, SCHED, "        r = UsbSchedPlace(o->Load, 1, per, 1, q->Weight, USB_SCHED_FS_LIMIT, &q->Node, &smask);",
     "        r = UsbSchedPlace(o->Load, 1, per, 1, q->Weight, USB_SCHED_FS_LIMIT + 70000UL, &q->Node, &smask);",
     "the frame's budget"),
    # a hub's status endpoint placed over the budget
    (CORE, SCHED, "        if (r == USB_ERR_NOBW && Pipe->Dev->IsHub) {", "        if (r == USB_ERR_NOBW && 0) {",
     "a hub's status endpoint"),
    # a close gives the time back
    (CORE, SCHED, "        UsbSchedFree(o->Load, 1, q->Node, 1, q->Weight);", "",
     ("closes, a cancel and a reset", "a close gives the time back")),
    # the host delay
    (CORE, SCHED, "#define OHCI_HOST_DELAY_NS  1000UL", "#define OHCI_HOST_DELAY_NS  999UL", "the frame's budget"),
    # an isochronous endpoint charged
    (CORE, SCHED, "    UsbSchedFree(o->Load, 1, iso->Q.Node, 1, iso->Q.Weight);\n", "",
     "isochronous endpoints charged in every frame"),
    # the status stage's direction
    (CORE, SCHED, "((X->Length == 0 || !X->DirIn) ? TD_DP_IN : TD_DP_OUT)", "((X->Length == 0 || !X->DirIn) ? TD_DP_OUT : TD_DP_IN)",
     ("a control IN with a data stage", "a control OUT with no data stage")),
    # DataOverrun answered as babble
    (CORE, SCHED, "    case CC_DATAOVERRUN:  return USB_ERR_BABBLE;", "    case CC_DATAOVERRUN:  return USB_ERR_IO;",
     "a bulk IN given a packet longer than its buffer left"),
    # the toggle of a part-done TD carried by the cancel
    (CORE, SCHED, "        q->Ed[2] = (q->Ed[2] & ~(ULONG)ED_CARRY) | (((q->Td[k][0] >> 24) & 1) ? ED_CARRY : 0);", "",
     "a bulk OUT cancelled part-way"),
    # the carry kept when no packet moved
    (CORE, SCHED, "if (k >= 0 && q->Td[k][TD_OWN] != 0 && (q->Td[k][0] & 0x02000000UL)) {", "if (k >= 0 && q->Td[k][TD_OWN] != 0) {",
     "a bulk OUT cancelled before it moved a packet"),
    # isochronous packets in consecutive frames
    (CORE, SCHED, "        t[0] = ((start + i * per) & 0xFFFF)", "        t[0] = ((start + i * (per + 1)) & 0xFFFF)",
     "late packets not linked"),
    # an isochronous IN packet's length from its PSW
    (CORE, SCHED, "            pk->Actual = (USHORT)(X->Pipe->DirIn ? (psw & 0x7FF) : pk->Length);",
     "            pk->Actual = (USHORT)pk->Length;", "an isochronous IN"),
    # the late packets not linked
    (CORE, SCHED, "        X->Iso[i].Status = (i < plan.Late) ? USB_ERR_FRAME : USB_ERR_BUSY;",
     "        X->Iso[i].Status = USB_ERR_BUSY;", "late packets not linked"),
    # an interrupt ED's period
    (CORE, SCHED, "        r = UsbSchedPlace(o->Load, 1, per, 1, q->Weight, USB_SCHED_FS_LIMIT, &q->Node, &smask);",
     "        r = UsbSchedPlace(o->Load, 1, per > 1 ? per / 2 : 1, 1, q->Weight, USB_SCHED_FS_LIMIT, &q->Node, &smask);",
     ("intervals, full and low speed", "an interrupt IN polled")),
    # the start's figures
    (CORE, SCHED, "    for (i = 0; i < USB_SCHED_NODES; i++) {\n        o->Tree[i] = (ULONG *)HsDmaAlloc(Hc, OHCI_ED_SIZE, &o->TreePhys[i]);",
     "    for (i = 0; i < USB_SCHED_NODES; i++) {\n        o->Tree[i] = (ULONG *)HsDmaAlloc(Hc, OHCI_ED_SIZE + 1, &o->TreePhys[i]);", "sizes"),
    # the setting raised to 3
    (CORE, PARTS, "        o->OutPackets = OHCI_OUT_MIN;\n",
     "        o->OutPackets = 2;\n",
     "the setting 1"),
    # the budget logged
    (CORE, PARTS, "    if (o->OutPackets != 0) {\n        UsbLog(LOG_INFO",
     "    if (o->OutPackets == 0xFFFFFFFFUL) {\n        UsbLog(LOG_INFO",
     "the setting 32"),
    # the budget applied to a bulk OUT
    (CORE, PARTS, "ULONG budget = p->DirIn ? 0 : o->OutPackets;",
     "ULONG budget = 0;",
     "a bulk OUT of 64 KB under the budget 32"),
    # an IN never split
    (CORE, PARTS, "ULONG budget = p->DirIn ? 0 : o->OutPackets;",
     "ULONG budget = o->OutPackets;",
     "a bulk IN of 64 KB under the budget 32"),
    # a control part keeps two steps for SETUP and STATUS
    (CORE, PARTS, "            end = done + (o->OutPackets - 2) * (ULONG)p->MaxPacket;",
     "            end = done + (o->OutPackets - 1) * (ULONG)p->MaxPacket;",
     "a control OUT of 2,048 bytes under the budget 9"),
    # a next part only once the done queue returned the TDs
    (CORE, PARTS, "            if (td[TD_OWN]) {\n                returned = FALSE;\n                break;\n            }",
     "",
     "a part not continued before its TDs come back"),
    # no part queued while the cancel runs
    (CORE, PARTS, "            if (!q->Cancelling) {\n                X->Hc[2] = actual;",
     "            if (1) {\n                X->Hc[2] = actual;",
     "a deferred run during the cancel's wait, the first part retired"),
    # only TDs the done queue returned are reused
    (CORE, PARTS, "if (k != q->Dummy && !inChain[k] && q->Td[k][TD_OWN] == 0) {",
     "if (k != q->Dummy && !inChain[k]) {",
     "the zero-length packet, no budget: TDs held out on the done queue"),
    # the zero-length packet within the part's budget
    (CORE, PARTS, "(!budget || (done - start) / mp < budget)",
     "(!budget || (done - start) / mp <= budget)",
     "the zero-length packet, the budget 32: an OUT of 32 packets"),
    # rounding on a part's last TD
    (CORE, PARTS, "        td[0] |= TD_ROUNDING;\n",
     "",
     "the zero-length packet, no budget: a bulk OUT of 4,096 bytes"),
    # a control data TD of at most two pages
    (CORE, PARTS, "            if (end - done > room) {\n                end = done + room;\n            }",
     "            if (end - done > room + 0x10000UL) {\n                end = done + room;\n            }",
     "every length and offset, budget 0, packets of 64"),
    # rounding on every control data TD
    (CORE, PARTS, "TD_NOINT | TD_ROUNDING,",
     "TD_NOINT,",
     ("2,048 bytes as before the split", "every length and offset, budget 0, packets of 8")),
    # ControlListFilled written for each part
    (CORE, PARTS, "    if (q->Kind == 1) {\n        Wr(o, OR_CMDSTATUS, CS_CLF);",
     "    if (q->Kind == 9) {\n        Wr(o, OR_CMDSTATUS, CS_CLF);",
     "every length and offset, budget 32, packets of 16"),
    # later control data TDs take their toggle from the carry
    (CORE, PARTS, "(done == 0 ? TD_T_DATA1 : 0)",
     "TD_T_DATA1",
     ("a control OUT of 2,048 bytes under the budget 3", "every length and offset, budget 0, packets of 32")),
    # a short control IN ends the data stage
    (CORE, PARTS, "        if (controlShort)\n            X->Hc[1] = X->Length;\n",
     "        if (controlShort && X->Length == 0)\n            X->Hc[1] = X->Length;\n",
     "a short packet in each part"),
    # a transfer completed only once its TDs are back
    (CORE, DONE, "            if (td[TD_OWN]) {\n                returned = FALSE;\n                break;\n            }\n",
     "",
     "the ED's head at its tail before the done queue is written"),
    # a closed ED kept on the Zombie list
    (CORE, DONE, "    EdUnlink(o, q, TRUE);\n    if (q->Kind == 0) {",
     "    EdUnlink(o, q, FALSE);\n    if (q->Kind == 0) {",
     "a close with a TD out"),
    # the walk finds the TDs of the Zombie list
    (CORE, DONE, "    for (k = 0; k < 4; k++) {\n        for (q = (k < 3) ? o->Head[k].Next : o->Zombie; q != NULL; q = q->Next) {\n            for (i = 0; i < q->NTd; i++) {\n                if (q->TdPhys[i] == Phys) {",
     "    for (k = 0; k < 3; k++) {\n        for (q = (k < 3) ? o->Head[k].Next : o->Zombie; q != NULL; q = q->Next) {\n            for (i = 0; i < q->NTd; i++) {\n                if (q->TdPhys[i] == Phys) {",
     "a close while a poll walks the done queue"),
    # the walk finds the ITDs of a closed ring
    (CORE, DONE, "    for (k = 0; k < 2; k++) {\n        for (iso = (k == 0) ? o->IsoList : o->IsoZombie; iso != NULL; iso = iso->IsoNext) {\n            for (i = 0; i < iso->Tds; i++) {\n                if (OISO_PHYS(iso)[i] == Phys) {",
     "    for (k = 0; k < 1; k++) {\n        for (iso = (k == 0) ? o->IsoList : o->IsoZombie; iso != NULL; iso = iso->IsoNext) {\n            for (i = 0; i < iso->Tds; i++) {\n                if (OISO_PHYS(iso)[i] == Phys) {",
     "an isochronous pipe closed while its ITD is in the done queue"),
    # a closed ring kept while an ITD is out
    (CORE, DONE, "    if (out && !o->Hc->DmaKept) {\n        iso->IsoNext = o->IsoZombie;",
     "    if (out && o->Hc->DmaKept == 2) {\n        iso->IsoNext = o->IsoZombie;",
     "an isochronous pipe closed while its ITD is in the done queue"),
    # an unknown address held DONE_WAIT_WALKS walks
    (CORE, DONE, "            if (Index != NULL || ++o->DoneWait < DONE_WAIT_WALKS) {",
     "            if (Index != NULL || ++o->DoneWait < 2) {",
     "a done queue naming no descriptor of ours"),
    # the rest of the queue kept from the unknown address
    (CORE, DONE, "                o->Hcca[33] = p;\n                return FALSE;\n            }\n            if (!o->DoneBad) {",
     "                o->Hcca[33] = 0;\n                return FALSE;\n            }\n            if (!o->DoneBad) {",
     "a done queue address of an ED on no list at one walk, back at the next"),
    # the unknown address logged once
    (CORE, DONE, "            if (!o->DoneBad) {\n                o->DoneBad = 1;",
     "            {\n                o->DoneBad = 1;",
     "a done queue naming no descriptor of ours"),
    # EdWaitBack walks the queue in its wait
    (CORE, DONE, "        (void)DoneWalk(o, NULL);\n        {\n            UCHAR queued",
     "        {\n            UCHAR queued",
     "a cancel, the queue written during its wait"),
    # the cancel takes back a transfer queued in its wait
    (CORE, DONE, "        EdCarryFromHead(q);\n        EdTakeBack(q, EdHeadPos(q, q->Ed[2]), q->Used);\n        q->Used = 0;",
     "        EdCarryFromHead(q);\n        q->Used = 0;",
     "a transfer submitted during the core's cancel"),
    # the note cleared with the queue it belongs to
    (CORE, DONE, "    o->WdhSeen = 0;\n    /* An OFF attempt",
     "    /* An OFF attempt",
     "the note: queue A walked by EdWaitBack, queue B aged from its own sight"),
    # the age of 36 ms
    (CORE, DONE, "#define WDH_AGE_MS      36",
     "#define WDH_AGE_MS      35",
     "the threshold: a 1 ms clock, 35 after first sight"),
    # the age of 36 ms, compared strictly
    (CORE, DONE, "    if (OsTimeMs() - o->WdhSince < WDH_AGE_MS) {",
     "    if (OsTimeMs() - o->WdhSince <= WDH_AGE_MS) {",
     "the threshold: a 1 ms clock, 36 after first sight"),
    # the poll's own walk counted as evidence
    (CORE, DONE, "    o->PollTook++;\n    return FALSE;",
     "    return FALSE;",
     ("the watchdog: the line masked, a timer poll every millisecond", "the watchdog: the line delivered, the handler held past the threshold")),
    # a WritebackDoneHead the handler masked is the poll's at once
    (CORE, DONE, "    if (!(Rd(o, OR_INTSTATUS) & INT_WDH) || !(Rd(o, OR_INTENABLE) & INT_WDH)) {",
     "    if (!(Rd(o, OR_INTSTATUS) & INT_WDH)) {",
     "the watchdog: the line delivered, every poll ahead of the handler by 5 ms"),
    # the stop, gone, marks the controller removed
    (CTL, DONE, "    if (Gone) {\n        Hc->Removed = 1;\n    }\n    if (Hc->Removed) {",
     "    if (Hc->Removed) {",
     "the shared stop, gone"),
    # a removed controller's stop touches no register
    (CORE, DONE, "    if (Hc->Removed) {\n        Hc->DmaKept = 1;\n        UsbLog(LOG_ERR, \"ohci: removed at the stop",
     "    if (Hc->Removed == 2) {\n        Hc->DmaKept = 1;\n        UsbLog(LOG_ERR, \"ohci: removed at the stop",
     ("the shared stop, gone", "the shared stop of a controller marked removed")),
    # no poll of a stopped controller
    (SHARED, DONE, "    if (Hc->Running && !Hc->Sleeping) {\n        Hc->Ops->Poll(Hc);",
     "    if (!Hc->Sleeping) {\n        Hc->Ops->Poll(Hc);",
     "the shared stop, a deferred run during its detach reading all ones"),

    # ==== the altered copies of the interim seam's records ====
    # (docs/testing/seam-altered-copies.md names the record of each)
    # intervals: the node of period one not linked to the isochronous head
    (CORE, SCHED,
     "(i == 0) ? o->Head[3].EdPhys :",
     "(i == 0) ? 0 :",
     ("intervals, full and low speed",
      "closes, a cancel and a reset")),
    # budget: an isochronous endpoint not charged
    (CORE, SCHED,
     "1, 8, 1, iso->Q.Weight, USB_SCHED_FS_LIMIT",
     "1, 8, 1, 0, USB_SCHED_FS_LIMIT",
     "isochronous endpoints charged in every frame"),
    # budget: no host delay
    (CORE, SCHED,
     "OHCI_HOST_DELAY_NS  1000UL",
     "OHCI_HOST_DELAY_NS  0UL",
     ("the frame's budget",
      "a hub's status endpoint")),
    # model: bulk TDs forced to DATA0
    (CORE, SCHED,
     "            FillTd(q, order[k], dp | TD_NOINT, X->Phys + done, lengths[k]);",
     "            FillTd(q, order[k], dp | TD_NOINT | TD_T_DATA0, X->Phys + done, lengths[k]);",
     ("a second bulk IN, its toggle from the carry",
      "bulk OUT")),
    # model: a short packet's length counted as the TD's
    (CORE, SCHED,
     "actual += bp ? bp - q->TdStart[slot] : q->TdLen[slot];",
     "actual += q->TdLen[slot];",
     ("a control IN answered short",
      "a bulk IN ending in a short packet")),
    # model: the ED not skipped at a cancel
    (CORE, SCHED,
     "    q->Cancelling = 1;\n    q->Ed[0] |= ED_SKIP;",
     "    q->Cancelling = 1;",
     ("a bulk OUT cancelled part-way",
      "a bulk OUT cancelled before it moved a packet")),
    # model: the release not checking the reset state
    (CORE, CONTRACT,
     "    if ((ctl & CTL_HCFS_MASK) != CTL_HCFS_RESET) return UsbCtlKeepRelease(Hc, USB_ERR_IO);\n",
     "",
     "0109 release loses halt proof"),
    # model: the control status stage DATA0
    (CORE, SCHED,
     "TD_DP_IN : TD_DP_OUT) | TD_T_DATA1 |",
     "TD_DP_IN : TD_DP_OUT) | TD_T_DATA0 |",
     ("a control IN with a data stage",
      "a control IN answered short")),
    # model: the control list's filled bit never written
    (CORE, SCHED,
     "        Wr(o, OR_CMDSTATUS, CS_CLF);\n    } else if",
     "        (void)o;\n    } else if",
     ("a control IN with a data stage",
      "a control IN answered short")),
    # model: no carry taken at a cancel
    (CORE, SCHED,
     "    } else {\n        EdCarryFromHead(q);\n        EdTakeBack(",
     "    } else {\n        EdTakeBack(",
     ("a bulk OUT cancelled part-way",
      "a bulk OUT cancelled before it moved a packet")),
    # model: a halted ED's head not moved past the transfer
    (CORE, SCHED,
     "            ed[2] = X->Hc[0] | (head & ED_CARRY) |",
     "            ed[2] = (head & ~0xFUL) | (head & ED_CARRY) |",
     "a control request the device does not support"),
    # model: the head TD taken only while it reads NotAccessed (EdCarryFromHead)
    (CORE, SCHED,
     "q->Td[k][TD_OWN] != 0 && (q->Td[k][0] & 0x02000000UL)",
     "q->Td[k][TD_OWN] != 0 && (q->Td[k][0] >> 28) >= 0xE && (q->Td[k][0] & 0x02000000UL)",
     ("a bulk OUT cancelled part-way",
      "a bulk OUT cancelled before it moved a packet")),
    # model: only TDs reading NotAccessed taken back (EdTakeBack)
    (CORE, SCHED,
     "    for (k = head; k < end; k++)\n        q->Td[q->Chain[k]][TD_OWN] = 0;",
     "    for (k = head; k < end; k++)\n        if ((q->Td[q->Chain[k]][0] >> 28) >= 0xE)\n"
     "            q->Td[q->Chain[k]][TD_OWN] = 0;",
     "a bulk OUT cancelled part-way"),
    # bios: Saved not noted
    (CORE, IRQ,
     "        Hc->Bios.Saved = (UCHAR)((ctl & CTL_IR) ? 1 : 0);\n",
     "",
     ("the lifecycle: the take-over",
      "the lifecycle: a restart with InterruptRouting already clear")),
    # bios: Saved at every start
    (CORE, IRQ,
     "    if (!Hc->Bios.Noted) {\n        Hc->Bios.Noted = 1;",
     "    {\n        Hc->Bios.Noted = 1;",
     "the lifecycle: a restart with InterruptRouting already clear"),
    # bios: Offered not cleared by the take-over
    (CORE, IRQ,
     "        Hc->Bios.Owed = 1;\n        Hc->Bios.Offered = 0;",
     "        Hc->Bios.Owed = 1;",
     ("answered after the call returned, then a start",
      "a start with Offered set, answered just after its first read")),
    # bios: Acquired not set
    (CORE, IRQ,
     "        Hc->Bios.Acquired = 1;\n",
     "",
     ("released, OwnershipChange left clear by the firmware",
      "released, OwnershipChange left set by the firmware")),
    # bios: a start ignores an outstanding request
    (CORE, IRQ,
     "    if (Hc->Bios.Offered) {\n#define",
     "    if (Hc->Bios.Offered && Hc == NULL) {\n#define",
     ("answered after the call returned, then a start",
      "a start with Offered set, answered just after its first read")),
    # bios: the outstanding request waited 100 ms
    (CORE, IRQ,
     "#define OHCI_FIRMWARE_WAIT_MS 1000UL",
     "#define OHCI_FIRMWARE_WAIT_MS 100UL",
     "a start with Offered set and no answer in 1,000 ms"),
    # bios: a start masks before the request
    (CORE, IRQ,
     "        Wr(o, OR_CMDSTATUS, CS_OCR);\n"
     "        wait = HsPollRegOn(Hc->Host, OhciPollRead, o, OR_CONTROL, CTL_IR, CTL_IR,",
     "        Wr(o, OR_INTDISABLE, INT_MIE);\n        Wr(o, OR_CMDSTATUS, CS_OCR);\n"
     "        wait = HsPollRegOn(Hc->Host, OhciPollRead, o, OR_CONTROL, CTL_IR, CTL_IR,",
     ("answered after the call returned, then a start",
      "a start with Offered set, answered just after its first read")),
    # bios: Returned not cleared by a start
    ((CORE, CTL), IRQ,
     ("    Hc->Bios.Returned = 0;\n",
      "    Hc->Bios.Returned = 0;\n"),
     ("",
      ""),
     "the firmware answering late, then a start takes it again"),
    # bios: Acquired not cleared by a start
    ((CORE, CTL), IRQ,
     ("    Hc->Bios.Acquired = 0;\n",
      "    Hc->Bios.Acquired = 0;\n"),
     ("",
      ""),
     ("the lifecycle: a restart with InterruptRouting already clear",
      "a start with Offered set and no answer in 1,000 ms")),
    # bios: no step 0
    (CORE, IRQ,
     "    if (!(ctl & CTL_IR)) {\n        if (!Hc->Bios.Offered) {",
     "    {\n        if (!Hc->Bios.Offered) {",
     ("the firmware answering late, then a retry",
      "the firmware answering late, then a start takes it again")),
    # bios: HcControl not reset
    (CORE, IRQ,
     "            MmioWr32(r + OR_CONTROL, 0);\n            for",
     "            for",
     "the lifecycle: the hand-back, answered within the bound"),
    # bios: the interrupts not masked
    (CORE, IRQ,
     "            MmioWr32(r + OR_INTDISABLE, 0xC000007F);\n",
     "",
     "the lifecycle: the hand-back, answered within the bound"),
    # bios: the status not cleared
    (CORE, IRQ,
     "            MmioWr32(r + OR_INTSTATUS, 0x4000007F);\n",
     "",
     "the lifecycle: the hand-back, answered within the bound"),
    # bios: MasterInterruptEnable before the masks
    (CORE, IRQ,
     "            MmioWr32(r + OR_INTDISABLE, 0xC000007F);\n",
     "            MmioWr32(r + OR_INTENABLE, INT_MIE);\n"
     "            MmioWr32(r + OR_INTDISABLE, 0xC000007F);\n",
     ("the lifecycle: the hand-back, answered within the bound",
      "all ones from the Command register alone")),
    # bios: the Command register after the request
    (CORE, IRQ,
     "            rc = UsbIrqBiosCommand(Hc, 0x0002, TRUE,",
     "            MmioWr32(r + OR_CMDSTATUS, CS_OCR);\n"
     "            rc = UsbIrqBiosCommand(Hc, 0x0002, TRUE,",
     ("the lifecycle: the hand-back, answered within the bound",
      "all ones from the Command register alone")),
    # bios: memory decoding not kept
    (CORE, IRQ,
     "UsbIrqBiosCommand(Hc, 0x0002, TRUE,",
     "UsbIrqBiosCommand(Hc, 0, TRUE,",
     "memory decoding kept on for the polls"),
    # bios: OwnershipChange not enabled
    (CORE, IRQ,
     "            MmioWr32(r + OR_INTENABLE, INT_OC);\n",
     "",
     ("the lifecycle: the hand-back, answered within the bound",
      "the firmware answering just after the last poll")),
    # bios: HceControl written
    (CORE, IRQ,
     "        Hc->Bios.Offered = 1;\n        for",
     "        MmioWr32(r + 0x100, 0);\n        Hc->Bios.Offered = 1;\n        for",
     ("the lifecycle: the hand-back, answered within the bound",
      "the firmware answering just after the last poll")),
    # bios: the masks written again at the timeout
    (CORE, IRQ,
     "                Hc->Bios.Outcome = USB_BIOS_NO_ANSWER;",
     "                MmioWr32(r + OR_INTDISABLE, 0xC000007F);\n"
     "                Hc->Bios.Outcome = USB_BIOS_NO_ANSWER;",
     ("the firmware answering just after the last poll",
      "the firmware answering late, then a retry")),
    # bios: a poll of ten
    (CORE, IRQ,
     "            if (i >= 1000) {",
     "            if (i >= 10) {",
     ("the firmware answering just after the last poll",
      "the firmware answering late, then a retry")),
    # bios: a sleep in the poll
    (CORE, IRQ,
     "            OsStallUs(100);\n        }\n    }\n    Hc->Bios.Owed = 0;",
     "            HsSleep(Hc, 1);\n        }\n    }\n    Hc->Bios.Owed = 0;",
     "the lifecycle: the hand-back, answered within the bound"),
    # bios: Offered not set at the offer
    (CORE, IRQ,
     "        Hc->Bios.Offered = 1;\n",
     "",
     ("the firmware answering just after the last poll",
      "answered after the call returned, then a retry")),
    # bios: Owed kept when taken
    (CORE, IRQ,
     "    Hc->Bios.Owed = 0;\n    Hc->Bios.Offered = 0;\n    Hc->Bios.Returned = 1;\n"
     "    Hc->Bios.Outcome = USB_BIOS_TAKEN;",
     "    Hc->Bios.Offered = 0;\n    Hc->Bios.Returned = 1;\n    Hc->Bios.Outcome = USB_BIOS_TAKEN;",
     ("the lifecycle: the hand-back, answered within the bound",
      "the firmware answering late, then a retry")),
    # bios: Returned not set
    (CORE, IRQ,
     "    Hc->Bios.Owed = 0;\n    Hc->Bios.Offered = 0;\n    Hc->Bios.Returned = 1;\n"
     "    Hc->Bios.Outcome = USB_BIOS_TAKEN;",
     "    Hc->Bios.Owed = 0;\n    Hc->Bios.Offered = 0;\n    Hc->Bios.Outcome = USB_BIOS_TAKEN;",
     "the lifecycle: the hand-back, answered within the bound"),
    # bios: all ones not refused
    (CORE, IRQ,
     "    ctl = MmioRd32(r + OR_CONTROL);\n    if (ctl == 0xFFFFFFFF) {\n        goto gone;\n    }\n",
     "    ctl = MmioRd32(r + OR_CONTROL);\n",
     "all ones at the hand-back"),
    # bios: a hand-back with nothing owed
    (CORE, IRQ,
     "    if (!Hc->Bios.Owed) {\n        Hc->Bios.Outcome = USB_BIOS_NOT_ACQUIRED;\n"
     "        return USB_ERR_NODEV;\n    }\n    ctl",
     "    ctl",
     ("InterruptRouting never set, USBRESET",
      "InterruptRouting never set, USBOPERATIONAL (a BIOS driver)")),
    # bios: a software reset in the hand-back
    (CORE, IRQ,
     "            MmioWr32(r + OR_CONTROL, 0);\n            for",
     "            MmioWr32(r + OR_CONTROL, 0);\n            MmioWr32(r + OR_CMDSTATUS, CS_HCR);\n"
     "            for",
     "the lifecycle: the hand-back, answered within the bound"),
    # bios: USBRESET not held
    (CORE, IRQ,
     "            for (i = 0; i < 500; i++) {\n                OsStallUs(100);",
     "            for (i = 0; i < 1; i++) {\n                OsStallUs(100);",
     "the lifecycle: the hand-back, answered within the bound"),
    # bios: USBRESET held 10 ms
    (CORE, IRQ,
     "            for (i = 0; i < 500; i++) {\n                OsStallUs(100);",
     "            for (i = 0; i < 100; i++) {\n                OsStallUs(100);",
     "the lifecycle: the hand-back, answered within the bound"),
    # bios: the helper's failure ignored
    (CORE, IRQ,
     "            if (rc != USB_OK) {\n                goto command_failed;\n            }\n",
     "",
     "all ones from the Command register alone"),
    # bios: all ones in the poll taken as routed
    (CORE, IRQ,
     "!((ctl = MmioRd32(r + OR_CONTROL)) & CTL_IR) || ctl == 0xFFFFFFFF; i++",
     "!((ctl = MmioRd32(r + OR_CONTROL)) & CTL_IR); i++",
     "all ones in the poll after the request"),
    # irq: all ones not marked removed
    (CORE, IRQ,
     "        Hc->Removed = 1;\n        Hc->DmaKept = 1;\n"
     "        UsbLog(LOG_ERR, \"ohci: controller gone",
     "        Hc->DmaKept = 1;\n        UsbLog(LOG_ERR, \"ohci: controller gone",
     ("all ones, on the line",
      "all ones, polled")),
    # irq: the all-ones test of the poll removed
    (CORE, IRQ,
     "        Hc->Removed = 1;\n        Hc->DmaKept = 1;\n"
     "        UsbLog(LOG_ERR, \"ohci: controller gone (status ffffffff)\\n\");\n        return;",
     "        sts = 0;",
     ("all ones, on the line",
      "all ones, polled")),
    # irq: the poll only logging a fatal error
    (CORE, IRQ,
     "        OhciFail(o, NULL);\n        return;",
     "        UsbLog(LOG_ERR, \"ohci: unrecoverable error\\n\");",
     ("the causes left for the poll, polled",
      "an UnrecoverableError taken by the handler, logged by the poll")),
    # irq: the halt at the host's request always proven
    (CORE, IRQ,
     "    UsbLog(LOG_ERR, \"ohci: did not halt at the host's request; its memory kept\\n\");\n"
     "    return USB_ERR_DMAKEPT;",
     "    UsbLog(LOG_ERR, \"ohci: did not halt at the host's request; its memory kept\\n\");\n"
     "    return USB_OK;",
     ("a fatal error, on the line, the host's halt not seen first",
      "a fatal error, polled, the host's halt not seen first")),
    # switch: the poll walks at first sight, no count
    (CORE, DONE,
     "    if (!DoneHeld(o)) {",
     "    if (o != NULL || !DoneHeld(o)) {",
     ("the watchdog: the line masked, a timer poll every millisecond",
      "the watchdog: the line delivered, every poll ahead of the handler by 5 ms")),
    # switch: the poll counts at first sight
    (CORE, DONE,
     "        o->WdhSince = OsTimeMs();\n        return TRUE;",
     "        o->WdhSince = OsTimeMs();\n        o->PollTook++;\n        return FALSE;",
     ("the watchdog: the line delivered, every poll ahead of the handler by 5 ms",
      "the watchdog: the line delivered, every poll ahead of the handler by 19 ms")),
    # switch: the threshold more than 20
    (CORE, DONE,
     "#define WDH_AGE_MS      36",
     "#define WDH_AGE_MS      21",
     ("the threshold: a 16 ms clock, one step after first sight",
      "the threshold: a 1 ms clock, 35 after first sight")),
    # parts: a budget of 1 or 2 not raised to 3
    (CORE, PARTS,
     "    if (o->OutPackets != 0 && o->OutPackets < OHCI_OUT_MIN) {\n"
     "        o->OutPackets = OHCI_OUT_MIN;\n    }\n",
     "",
     ("the setting 1",
      "the setting 2")),
    # parts: the bytes of the parts retired not carried
    (CORE, PARTS,
     "                X->Hc[2] = actual;\n",
     "",
     ("a bulk OUT of 64 KB under the budget 32",
      "a bulk OUT of 64 KB not page aligned under the budget 32")),
    # parts: the STATUS queued in every control part
    (CORE, PARTS,
     "        if (end == X->Length) {\n            FillTd(q, order[n++], ((X->Length == 0",
     "        if (end != 0 || X->Length == 0) {\n            FillTd(q, order[n++], ((X->Length == 0",
     ("a control OUT of 2,048 bytes under the budget 32",
      "a control OUT of 2,048 bytes under the budget 9")),
    # parts: a part one byte past a multiple of the packet size
    (CORE, PARTS,
     "            end = done + budget * mp;\n",
     "            end = done + budget * mp + 1;\n",
     ("a bulk OUT of 64 KB under the budget 32",
      "a bulk OUT of 64 KB not page aligned under the budget 32")),
    # parts: the SETUP queued in every control part
    (CORE, PARTS,
     "        if (X->Hc[3] == 0) {\n            FillTd",
     "        if (X->Hc[3] != 2) {\n            FillTd",
     ("a control OUT of 2,048 bytes under the budget 32",
      "a control OUT of 2,048 bytes under the budget 9")),
    # parts: a cancelled transfer completed with the parts' bytes
    (CORE, PARTS,
     "            EdRemove(q, 0, end, next);\n            if (!q->Cancelling) {",
     "            EdRemove(q, 0, end, next);\n            if (q->Cancelling) {\n"
     "                q->Solo = 0;\n                q->Depth--;\n"
     "                UsbXferDone(X, USB_OK, actual);\n            } else if (!q->Cancelling) {",
     ("a deferred run during the cancel's wait, the first part retired",
      "a cancel at each point")),
    # parts: no zero-length TD, marked queued
    (CORE, PARTS,
     "        if (addZlp)\n            FillTd(q, order[n++], dp | TD_NOINT, 0, 0);\n",
     "",
     ("the zero-length packet, no budget: a bulk OUT of 4,096 bytes",
      "the zero-length packet, the budget 32: an OUT of 31 packets")),
    # parts: the budget not consulted by the zero-length TD
    (CORE, PARTS,
     "            (!budget || (done - start) / mp < budget)) {",
     "            1) {",
     ("the zero-length packet, the budget 32: an OUT of 32 packets",
      "the zero-length packet, the budget 32: an OUT of 64 packets")),
    # parts: CheckEd queuing no part for the zero-length TD
    (CORE, PARTS,
     "        q->Solo = (UCHAR)(done < X->Length || (zlp && !X->Hc[3]));",
     "        q->Solo = (UCHAR)(done < X->Length);",
     ("the zero-length packet, the budget 32: an OUT of 32 packets",
      "the zero-length packet, the budget 32: an OUT of 64 packets")),
    # parts: the zero-length TD DATA0 from the TD
    (CORE, PARTS,
     "            FillTd(q, order[n++], dp | TD_NOINT, 0, 0);\n        if",
     "            FillTd(q, order[n++], dp | TD_NOINT | TD_T_DATA0, 0, 0);\n        if",
     ("the zero-length packet, no budget: a bulk OUT of 4,096 bytes",
      "the zero-length packet, the budget 32: an OUT of 31 packets")),
    # parts: the zero-length TD an IN
    (CORE, PARTS,
     "            FillTd(q, order[n++], dp | TD_NOINT, 0, 0);\n        if",
     "            FillTd(q, order[n++], TD_DP_IN | TD_NOINT, 0, 0);\n        if",
     ("the zero-length packet, no budget: a bulk OUT of 4,096 bytes",
      "the zero-length packet, the budget 32: an OUT of 31 packets")),
    # split: a TD of 2001h less the offset
    (CORE, PARTS,
     "            ULONG room = 0x2000 - ((X->Phys + done) & 0xFFF);\n            if (end",
     "            ULONG room = 0x2001 - ((X->Phys + done) & 0xFFF);\n            if (end",
     ("every length and offset, budget 0, packets of 8",
      "every length and offset, budget 0, packets of 16")),
    # split: a TD of 1000h
    (CORE, PARTS,
     "            ULONG room = 0x2000 - ((X->Phys + done) & 0xFFF);\n            if (end",
     "            ULONG room = 0x1000 - ((X->Phys + done) & 0xFFF);\n            if (end",
     ("every length and offset, budget 0, packets of 8",
      "every length and offset, budget 0, packets of 16")),
    # split: no cut at whole packets
    (CORE, PARTS,
     "                end -= (end - done) % mp;",
     "                end -= ((end - done) % mp == mp) ? 1 : 0;",
     ("every length and offset, budget 0, packets of 8",
      "every length and offset, budget 0, packets of 16")),
    # split: the rounding from the room
    (CORE, PARTS,
     "                end -= (end - done) % mp;",
     "                end -= room % mp;",
     ("every length and offset, budget 3, packets of 8",
      "every length and offset, budget 3, packets of 16")),
    # split: STATUS never marked queued
    (CORE, SCHED,
     "                   (o->IrqBuilt ? 0 : TD_NOINT), 0, 0);\n            X->Hc[3] = 2;",
     "                   (o->IrqBuilt ? 0 : TD_NOINT), 0, 0);",
     ("a control IN with a data stage",
      "a control IN answered short")),
    # split: marked with the SETUP
    (CORE, PARTS,
     "X->SetupPhys, 8);\n            X->Hc[3] = 1;",
     "X->SetupPhys, 8);\n            X->Hc[3] = 2;",
     ("a control OUT of 2,048 bytes under the budget 32",
      "a control OUT of 2,048 bytes under the budget 9")),
    # split: a short packet not ending the data
    (CORE, SCHED,
     "            X->Hc[1] = X->Length;\n",
     "",
     ("a control request the device does not support",
      "a second bulk IN, its toggle from the carry")),
    # split: Actual of the last part
    (CORE, PARTS,
     "        ULONG actual = X->Hc[2];",
     "        ULONG actual = 0;",
     ("a bulk OUT of 64 KB under the budget 32",
      "a bulk OUT of 64 KB not page aligned under the budget 32")),
    # split: a part queued while a cancel waits
    (CORE, PARTS,
     "            if (!q->Cancelling) {\n                X->Hc[2]",
     "            if (q != NULL) {\n                X->Hc[2]",
     ("a deferred run during the cancel's wait, the first part retired",
      "a cancel at each point")),
    # kept: descriptors back at a close after an unseen halt
    (CORE, DONE,
     "    if (out && !o->Hc->DmaKept) {",
     "    if (out && o == NULL) {",
     "an isochronous pipe closed while its ITD is in the done queue"),
    # parts: a second zero-length TD in a part of its own
    (CORE, PARTS,
     "done == X->Length && start != done && n",
     "done == X->Length && n",
     "the zero-length packet, the budget 32: an OUT of 32 packets"),
    # parts: the free TD not consulted for the zero-length TD
    (CORE, PARTS,
     (" && start != done && n + 1 < idx &&",
      "    newDummy = order[n];",
      "q->TdPhys[order[k + 1]];"),
     (" && start != done &&",
      "    newDummy = order[n < idx ? n : 0];",
      "q->TdPhys[order[k + 1 < idx ? k + 1 : 0]];"),
     "the zero-length packet, no budget: the data in every free TD"),
    # parts: only the first TD of a part waited for
    (CORE, PARTS,
     "            if (td[TD_OWN]) {\n                returned = FALSE;",
     "            if (td[TD_OWN] && k == first) {\n                returned = FALSE;",
     "a part of two TDs, its TDs back at two write-backs"),
)


if __name__ == "__main__":
    raise SystemExit(seam_mutations.main("ohci", (IRQ, SCHED, DONE, PARTS, CONTRACT), MUTATIONS))
