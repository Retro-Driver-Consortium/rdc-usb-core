#!/usr/bin/env python3
"""Require each altered copy to fail the UHCI case moved from the seam.

The interim seam's UHCI cases moved onto the fake host of the contract
(release 2, task 2.3-2; docs/testing/seam-cases-uhci.md) are in
tests/host/test_uhci_ctirq.c and test_uhci_ctsched.c.
The judge, what it requires and --anchors are in tests/seam_mutations.py.
"""

import seam_mutations

CORE = "src/uhci/hcuhci.c"
SHARED = "src/common/usbxfer.c"
IRQ = "test_uhci_ctirq"
SCHED = "test_uhci_ctsched"
CONTRACT = "test_uhci_ct"
HEADER = "src/include/usbnt.h"
CTL = "src/common/rdcuctl.c"
THREAD = "test_ct_irqthread"

# (file, suite, anchor, replacement, case or cases whose FAIL line must show)
MUTATIONS = (
    # the handler: each cause acknowledged once, in one write
    (CORE, IRQ,
     "    Wr16(u, UR_USBSTS, (USHORT)(sts & mask));\n    /* a fatal error kept",
     "    Wr16(u, UR_USBSTS, (USHORT)(sts & mask & ~STS_RD));\n    /* a fatal error kept",
     "resume detect alone, on the line"),
    # the handler of a polled controller claims nothing
    (CORE, IRQ,
     "    if (!u->LineOpen) {\n        return FALSE;\n    }\n    mask =",
     "    mask =",
     "a host system error, polled"),
    # all ones: removed and kept in one hold
    (CORE, IRQ,
     "        Hc->Removed = 1;\n        Hc->DmaKept = 1;\n        UsbLog(LOG_ERR, \"uhci: controller gone",
     "        Hc->Removed = 1;\n        UsbLog(LOG_ERR, \"uhci: controller gone",
     "all ones, on the line"),
    # a removed controller's ports read empty, whatever its registers read
    (CORE, IRQ,
     "    if (Hc->Removed || Hc->Failed) {\n        return 0;\n    }\n    sc = Rd16(u, UR_PORTSC(Port));",
     "    if (Hc->Failed) {\n        return 0;\n    }\n    sc = Rd16(u, UR_PORTSC(Port));",
     ("all ones once, then the registers back, on the line", "all ones once, then the registers back, polled")),
    # a fatal error ends every transfer with USB_ERR_IO
    (CORE, IRQ,
     "            UhciFailPipe(q->Pipe);\n        }\n    }\n    for (iso = u->IsoList;",
     "        }\n    }\n    for (iso = u->IsoList;",
     "a fatal error, on the line"),
    # a fatal error whose halt is not seen keeps the memory
    (CORE, IRQ,
     "    if (!halted) {\n        hc->DmaKept = 1;\n        UsbLog(LOG_ERR, \"uhci: did not halt after the error",
     "    if (!halted) {\n        UsbLog(LOG_ERR, \"uhci: did not halt after the error",
     ("a fatal error, on the line, the halt not seen at the failure",
      "a fatal error, polled, the halt not seen at the failure")),
    # bus mastering off at the reset
    (CORE, IRQ,
     "    UhciBusMaster(Hc, FALSE);\n    /* the host's step after the firmware's hand-off",
     "    UhciBusMaster(Hc, TRUE);\n    /* the host's step after the firmware's hand-off",
     "bus mastering at the start"),
    # the stop of a removed controller logs its kept memory
    (CORE, IRQ,
     "        UsbLog(LOG_ERR, \"uhci: removed at the stop; its memory kept\\n\");\n",
     "",
     "the stop, gone, with a device"),
    # the release reading all ones keeps the memory
    (CORE, IRQ,
     "    sts = Rd16(u, UR_USBSTS);\n    if (sts == 0xFFFF) {\n        return UsbCtlKeepRelease(Hc, USB_ERR_DMAKEPT);\n    }",
     "    sts = Rd16(u, UR_USBSTS);",
     "all ones at the release"),
    # the switch on opens the line before the PCI write
    (CORE, IRQ,
     "        HsIrqSync(Hc, UhciIrqOpen, u);\n        HsUnlock(Hc, irql);\n        return UhciIrqPci(Hc, TRUE);",
     "        HsUnlock(Hc, irql);\n        r = UhciIrqPci(Hc, TRUE);\n        irql = HsLock(Hc);\n"
     "        HsIrqSync(Hc, UhciIrqOpen, u);\n        HsUnlock(Hc, irql);\n        return r;",
     "the switch on: a fatal cause at the PCI write"),
    # every transaction cause enabled
    (CORE, IRQ,
     "intr = (USHORT)(u->SleepIrqSaved ? u->SleepIrq : 0x000F);",
     "intr = (USHORT)(u->SleepIrqSaved ? u->SleepIrq : 0x000E);",
     ("USB error interrupt alone, on the line", "the switch on")),
    # the switch off masks USBINTR
    (CORE, IRQ,
     "    Wr16(u, UR_USBINTR, 0);\n    intr = Rd16(u, UR_USBINTR);",
     "    Wr16(u, UR_USBINTR, 1);\n    intr = Rd16(u, UR_USBINTR);",
     "the switch off"),
    # the storm compared strictly
    (SHARED, IRQ,
     "if (t <= IRQ_STORM_T_MAX && d > IRQ_STORM_PER_MS * t) {",
     "if (t <= IRQ_STORM_T_MAX && d >= IRQ_STORM_PER_MS * t) {",
     "a storm: 20,000 claims in 100 ms"),
    # the storm's longest T, so that 200 * T fits 32 bits
    (SHARED, IRQ,
     "#define IRQ_STORM_T_MAX     21474836UL",
     "#define IRQ_STORM_T_MAX     21474837UL",
     "a storm: 2^32 - 1 claims in 21,474,837 ms"),
    # the unrouted move logged
    (SHARED, IRQ,
     "            UsbLog(LOG_ERR, \"%s at %02x:%02x.%u: interrupts do not arrive, polling\\n\",\n"
     "                   Hc->Ops->Name, Hc->Bus, Hc->Dev, Hc->Fn);\n",
     "",
     "not delivered: the move and after"),
    # a claim clears the run of stale looks
    (SHARED, IRQ,
     "    if (d != 0) {\n        w->Stale = 0;\n        return 0;\n    }",
     "    if (d != 0) {\n        return 0;\n    }",
     "not delivered: a claim between the looks clears the run"),
    # the hand-back: each port's enable and change bits cleared
    (CORE, IRQ,
     "        OsOut16(io + UR_PORTSC(port), PORT_CSC | PORT_PEDC);",
     "        OsOut16(io + UR_PORTSC(port), PORT_CSC);",
     "the lifecycle: the hand-back"),
    # the global reset held at least 10 ms
    (CORE, IRQ,
     "#define UHCI_GLOBAL_RESET_MS 20",
     "#define UHCI_GLOBAL_RESET_MS 5",
     "the global reset"),
    # the firmware's LEGSUP noted before the first write
    (CORE, IRQ,
     "        if (!Hc->Bios.Noted && leg != 0xFFFF) {\n            Hc->Bios.Noted = 1;",
     "        if (!Hc->Bios.Noted && leg != 0xFFFF) {",
     ("the lifecycle: the take-over", "LEGSUP enables never set")),
    # a reset that does not complete leaves LEGSUP as the take-over left it
    (CORE, IRQ,
     "            UhciWriteBusMaster(Hc, pc, FALSE);\n            Hc->Bios.Outcome = USB_BIOS_RESET_FAILED;",
     "            UhciWriteBusMaster(Hc, pc, FALSE);\n            HsPciWrite(Hc, 0xC0, 0x8F00, 2);\n"
     "            Hc->Bios.Outcome = USB_BIOS_RESET_FAILED;",
     "HCRESET that never clears"),
    # a reset that does not complete writes neither LEGSUP's PIRQ enable nor a port
    (CORE, IRQ,
     "            UhciWriteBusMaster(Hc, pc, FALSE);\n            Hc->Bios.Outcome = USB_BIOS_RESET_FAILED;",
     "            UhciWriteBusMaster(Hc, pc, FALSE);\n            HsPciWrite(Hc, 0xC0, 0x2000, 2);\n"
     "            Hc->Bios.Outcome = USB_BIOS_RESET_FAILED;",
     "HCRESET that never clears"),
    (CORE, IRQ,
     "            UhciWriteBusMaster(Hc, pc, FALSE);\n            Hc->Bios.Outcome = USB_BIOS_RESET_FAILED;",
     "            UhciWriteBusMaster(Hc, pc, FALSE);\n            OsOut16(io + UR_PORTSC(2), PORT_CSC | PORT_PEDC);\n"
     "            Hc->Bios.Outcome = USB_BIOS_RESET_FAILED;",
     "HCRESET that never clears"),
    (CORE, IRQ,
     "            UhciWriteBusMaster(Hc, pc, FALSE);\n            Hc->Bios.Outcome = USB_BIOS_RESET_FAILED;",
     "            UhciWriteBusMaster(Hc, pc, FALSE);\n            OsOut16(io + UR_PORTSC(1), PORT_CSC);\n"
     "            Hc->Bios.Outcome = USB_BIOS_RESET_FAILED;",
     "HCRESET that never clears"),
    # all ones at the stop: kept, not marked removed, nothing given back
    (CORE, IRQ,
     "            if (!seen) {\n                OS_IRQL irql = HsLock(Hc);\n                Hc->DmaKept = 1;",
     "            if (!seen) {\n                OS_IRQL irql = HsLock(Hc);\n                Hc->DmaKept = 1;\n"
     "                Hc->Removed = 1;",
     "all ones at the stop, not marked removed"),
    # all ones at the hand-back: nothing written
    (CORE, IRQ,
     "    if (OsIn16(io + UR_USBCMD) == 0xFFFF) {\n        goto gone;\n    }\n",
     "",
     "all ones at the hand-back"),
    # all ones in the reset's wait: refused, not a reset that timed out
    (CORE, IRQ,
     "        if (cmd == 0xFFFF) {\n            goto gone;\n        }\n        if (i >= 1000) {",
     "        if (i >= 1000) {",
     "all ones in the reset's wait"),
    # the tree: frame list entry i at leaf i mod 32
    (CORE, SCHED,
     "    }\n    for (i = 0; i < 1024; i++) {\n        u->Frames[i] = u->TreePhys[UsbSchedLeaf(i)] | LINK_QH;\n    }\n\n",
     "    }\n    for (i = 0; i < 1024; i++) {\n        u->Frames[i] = u->TreePhys[UsbSchedLeaf(i & ~1UL)] | LINK_QH;\n    }\n\n",
     "intervals, full and low speed"),
    # the control skeleton linked to the bulk skeleton
    (CORE, SCHED,
     "    u->Skel[1].Qh[0] = u->Skel[2].QhPhys | LINK_QH;",
     "    u->Skel[1].Qh[0] = LINK_T;",
     ("intervals, full and low speed", "eight endpoints of 8 ms")),
    # a closed interrupt endpoint taken off the tree
    (CORE, SCHED,
     "            link[0] = q->Qh[0];\n            *pp = q->NodeNext;",
     "            *pp = q->NodeNext;",
     "closes, a cancel and a reset"),
    # a close gives the endpoint's time back
    (CORE, SCHED,
     "        UsbSchedFree(u->Load, 1, q->Node, 1, q->Weight);",
     "        (void)0;",
     ("closes, a cancel and a reset", "a close gives the time back")),
    # an isochronous TD linked in front of the leaf
    (CORE, SCHED,
     "    TD_FRAME(t) = Frame;\n    t[0] = u->Frames[fi];",
     "    TD_FRAME(t) = Frame;\n    t[0] = LINK_T;",
     "isochronous TDs in front of a leaf"),
    # the frame's budget
    (CORE, SCHED,
     "r = UsbSchedPlace(u->Load, 1, per, 1, q->Weight, USB_SCHED_FS_LIMIT, &q->Node, &smask);",
     "r = UsbSchedPlace(u->Load, 1, per, 1, q->Weight, USB_SCHED_NO_LIMIT, &q->Node, &smask);",
     "the frame's budget"),
    # a hub's status endpoint placed over the budget
    (CORE, SCHED,
     "        if (r == USB_ERR_NOBW && Pipe->Dev->IsHub) {",
     "        if (r == USB_ERR_NOBW && Pipe->Dev->IsHub && 0) {",
     "a hub's status endpoint"),
    # the controller's host delay in each charge
    (CORE, SCHED,
     "#define UHCI_HOST_DELAY_NS  1000UL",
     "#define UHCI_HOST_DELAY_NS  0UL",
     ("the frame's budget", "isochronous endpoints charged in every frame")),
    # the data toggle alternates within a queued transfer
    (CORE, SCHED,
     "        toggle ^= 1;\n        done += len;\n    }\n    q->TogQ = toggle;",
     "        done += len;\n    }\n    q->TogQ = toggle;",
     "a bulk IN ending in a short packet"),
    # a short control IN counts what it moved
    (CORE, SCHED,
     "        if (i != q->StatusTd && (i != 0 || X->Hc[2] != 0)) {\n            actual += got;",
     "        if (i != q->StatusTd && (i != 0 || X->Hc[2] != 0)) {\n            actual += q->TdLen[i];",
     "a control IN answered short"),
    # a control IN's status stage is an OUT
    (CORE, SCHED,
     "FillTd(q, p, n, (UCHAR)((X->Length == 0 || !X->DirIn) ? PID_IN : PID_OUT), 0, 0, 1, LINK_T, 0);",
     "FillTd(q, p, n, (UCHAR)PID_IN, 0, 0, 1, LINK_T, 0);",
     "a control IN with an 18-byte data stage"),
    # isochronous packets in consecutive frames
    (CORE, SCHED,
     "        IsoLink(u, t, iso->TdPhys[k], plan.Frame + i * per);",
     "        IsoLink(u, t, iso->TdPhys[k], plan.Frame + i * (per + 1));",
     "an isochronous IN of four packets"),
    # babble answered as babble
    (CORE, SCHED,
     "    if (ctl & TD_BABBLE) {\n        return USB_ERR_BABBLE;\n    }",
     "    if (ctl & TD_BABBLE) {\n        return USB_ERR_IO;\n    }",
     "a bulk IN given a packet longer than its TD"),
    # the zero-length packet queued
    (CORE, SCHED,
     "    total = (X->Length ? 1 + (X->Length - 1) / mp : 1) + zlp;",
     "    total = (X->Length ? 1 + (X->Length - 1) / mp : 1);",
     ("a bulk OUT of 1 packets of 64 bytes with the flag", "a stall on the zero-length TD")),
    # the interrupt on completion on the last TD alone
    (CORE, SCHED,
     "        else if (u->IrqBuilt)\n            flags |= TD_IOC;",
     "        if (u->IrqBuilt)\n            flags |= TD_IOC;",
     "a bulk OUT of 2 packets of 64 bytes with the flag"),
    # the release gives the frame list back
    (CORE, SCHED,
     "    HsDmaFree(Hc, u->Frames, UHCI_FRAME_BYTES);\n",
     "",
     "the release's frees"),

    # ==== the altered copies of the interim seam's records ====
    # (docs/testing/seam-altered-copies.md names the record of each)
    # zlp: the room test one TD late
    (CORE, CONTRACT,
     "    if (n > q->FreeN)\n",
     "    if (n > q->FreeN + 1UL)\n",
     "full queue and held request"),
    # intervals: every node linked to the node of period one
    (CORE, SCHED,
     "u->TreePhys[UsbSchedParent(i)]) | LINK_QH;",
     "u->TreePhys[UsbSchedParent(i) & 0]) | LINK_QH;",
     ("intervals, full and low speed",
      "closes, a cancel and a reset")),
    # budget: an isochronous endpoint not charged
    (CORE, SCHED,
     "    r = UsbSchedPlace(u->Load, 1, 8, 1, iso->Weight, USB_SCHED_FS_LIMIT, &node, &smask);",
     "    r = UsbSchedPlace(u->Load, 1, 8, 1, 0, USB_SCHED_FS_LIMIT, &node, &smask);",
     "isochronous endpoints charged in every frame"),
    # budget: an isochronous charge not taken back
    (CORE, SCHED,
     "iso->Weight);\n    HsUnlock",
     "0);\n    HsUnlock",
     "isochronous endpoints charged in every frame"),
    # budget: the weight the packet size
    (CORE, SCHED,
     "    q->Weight = UsbSchedBusTime(Pipe->Dev->Speed, FALSE, Pipe->DirIn, mp, UHCI_HOST_DELAY_NS, TRUE);",
     "    q->Weight = mp;",
     ("the frame's budget",
      "a hub's status endpoint")),
    # model: the queue left linked during a cancel
    (CORE, CONTRACT,
     "    HsUnlock(hc, irql);\n    QhUnlink(u, q);\n    irql = HsLock(hc);\n    if (UnlinkedFail(q)) {",
     "    HsUnlock(hc, irql);\n    irql = HsLock(hc);\n    if (UnlinkedFail(q)) {",
     ("interrupt part lifetime",
      "interrupt admission during cancel")),
    # model: an isochronous Actual taken as asked
    (CORE, SCHED,
     "    Packet->Actual = (USHORT)(((Ctl & 0x7FF) + 1) & 0x7FF);",
     "    Packet->Actual = Packet->Length;",
     "an isochronous IN of four packets"),
    # model: the release not checking the halt
    (CORE, CONTRACT,
     "    if (!(sts & STS_HALTED)) return UsbCtlKeepRelease(Hc, USB_ERR_IO);\n",
     "",
     "0109 release loses halt proof"),
    # model: the status stage DATA0
    (CORE, SCHED,
     "PID_IN : PID_OUT), 0, 0, 1, LINK_T, 0);",
     "PID_IN : PID_OUT), 0, 0, 0, LINK_T, 0);",
     ("a control IN with an 18-byte data stage",
      "a control IN answered short")),
    # model: no redirection to the status TD
    (CORE, SCHED,
     "                    q->Qh[1] = q->TdPhys[q->StatusTd];\n",
     "                    (void)q;\n",
     "a control IN answered short"),
    # model: a stall reported as USB_ERR_IO
    (CORE, SCHED,
     "        return USB_ERR_STALL;\n    }\n    return USB_ERR_IO;\n}\n\n"
     "/* Controller lock held, control pipe only. */",
     "        return USB_ERR_IO;\n    }\n    return USB_ERR_IO;\n}\n\n"
     "/* Controller lock held, control pipe only. */",
     ("a control request stalled, and the next",
      "a bulk IN stalled")),
    # model: every interrupt endpoint at period 1
    (CORE, SCHED,
     "        ULONG per = UsbSchedPeriod(Pipe->Dev->Speed, Pipe->Interval);",
     "        ULONG per = 8;",
     ("intervals, full and low speed",
      "closes, a cancel and a reset")),
    # model: the toggle reset at a cancel
    (CORE, SCHED,
     "        q->TogQ = toggle;\n    q->Used = kept;",
     "        q->TogQ = q->Pipe->Toggle = 0;\n    q->Used = kept;",
     "a bulk OUT cancelled part-way"),
    # zlp: every pipe but isochronous
    (HEADER, SCHED,
     "((X)->Pipe->Type == USB_EP_BULK || (X)->Pipe->Type == USB_EP_INTERRUPT)",
     "((X)->Pipe->Type != USB_EP_ISOCH)",
     "the rule"),
    # zlp: every pipe but control
    (HEADER, SCHED,
     "((X)->Pipe->Type == USB_EP_BULK || (X)->Pipe->Type == USB_EP_INTERRUPT)",
     "((X)->Pipe->Type != USB_EP_CONTROL)",
     "the rule"),
    # zlp: bulk pipes only
    (HEADER, SCHED,
     "((X)->Pipe->Type == USB_EP_BULK || (X)->Pipe->Type == USB_EP_INTERRUPT)",
     "((X)->Pipe->Type == USB_EP_BULK)",
     ("the rule",
      "an interrupt OUT of two packets with the flag")),
    # zlp: only a ZeroPacket of 1
    (HEADER, SCHED,
     "(X)->ZeroPacket != 0",
     "(X)->ZeroPacket == 1",
     "the rule"),
    # zlp: no test of ZeroPacket
    (HEADER, SCHED,
     "(X)->ZeroPacket != 0",
     "(X)->ZeroPacket != 2",
     ("the rule",
      "a bulk OUT of whole packets, the flag clear")),
    # zlp: no test of the direction
    (HEADER, SCHED,
     "               !(X)->Pipe->DirIn && (X)->Length != 0",
     "               (X)->Length != 0",
     ("the rule",
      "a bulk IN of whole packets with the flag")),
    # zlp: no test of a length of 0
    (HEADER, SCHED,
     "!(X)->Pipe->DirIn && (X)->Length != 0 && ",
     "!(X)->Pipe->DirIn && ",
     ("the rule",
      "a bulk OUT of length 0 with the flag")),
    # zlp: no test of whole packets
    (HEADER, SCHED,
     "               (X)->Length % (X)->Pipe->MaxPacket == 0))",
     "               (X)->Length != 0))",
     ("the rule",
      "a bulk OUT with a short last packet and the flag")),
    # zlp: no test of a MaxPacket of 0
    (HEADER, SCHED,
     " && (X)->Pipe->MaxPacket != 0 && \\\n               (X)->Length % (X)->Pipe->MaxPacket == 0))",
     " && \\\n               (X)->Length % ((X)->Pipe->MaxPacket ? (X)->Pipe->MaxPacket : 1) == 0))",
     "the rule"),
    # zlp: the toggle not the next
    (CORE, SCHED,
     "        FillTd(q, p, slot, pid, X->Phys + done, len, toggle, link, flags);",
     "        FillTd(q, p, slot, pid, X->Phys + done, len, len ? toggle : 0, link, flags);",
     ("a bulk OUT of 2 packets of 64 bytes with the flag",
      "a bulk OUT of 64 packets of 64 bytes with the flag")),
    # zlp: an IN
    (CORE, SCHED,
     "        FillTd(q, p, slot, pid, X->Phys + done, len, toggle, link, flags);",
     "        FillTd(q, p, slot, (UCHAR)(len ? pid : PID_IN), X->Phys + done, len, toggle, link, flags);",
     ("a bulk OUT of 1 packets of 64 bytes with the flag",
      "a bulk OUT of 2 packets of 64 bytes with the flag")),
    # zlp: of 1 byte
    (CORE, SCHED,
     "        FillTd(q, p, slot, pid, X->Phys + done, len, toggle, link, flags);",
     "        FillTd(q, p, slot, pid, X->Phys + done, len ? len : 1, toggle, link, flags);",
     ("a bulk OUT of 1 packets of 64 bytes with the flag",
      "a bulk OUT of 2 packets of 64 bytes with the flag")),
    # zlp: with short packet detect
    (CORE, SCHED,
     "            flags = TD_SPD;\n",
     "            flags = TD_SPD;\n        if (len == 0)\n            flags |= TD_SPD;\n",
     ("a bulk OUT of 1 packets of 64 bytes with the flag",
      "a bulk OUT of 2 packets of 64 bytes with the flag")),
    # zlp: an interrupt pipe of two TDs
    (CORE, SCHED,
     "#define UHCI_INT_TDS   8\n",
     "#define UHCI_INT_TDS   2\n",
     "an interrupt OUT of two packets with the flag"),
    # bios: no global reset
    (CORE, IRQ,
     "    Wr16(u, UR_USBCMD, CMD_GRESET);\n",
     "    Wr16(u, UR_USBCMD, 0);\n",
     "the global reset"),
    # bios: the global reset before the halt
    (CORE, IRQ,
     "    Wr16(u, UR_USBCMD, 0);\n    Wr16(u, UR_USBINTR, 0);\n    /* the start's sleeps",
     "    Wr16(u, UR_USBCMD, CMD_GRESET);\n    Wr16(u, UR_USBINTR, 0);\n    /* the start's sleeps",
     "the global reset"),
    # bios: noted after the first write
    (CORE, IRQ,
     "        USHORT leg = (USHORT)HsPciRead(Hc, 0xC0, 2);\n        BOOLEAN owned",
     "        USHORT leg = (USHORT)(HsPciWrite(Hc, 0xC0, 0x8F00, 2), HsPciRead(Hc, 0xC0, 2));\n"
     "        BOOLEAN owned",
     ("the lifecycle: the take-over",
      "the lifecycle: a restart that finds the marks clear")),
    # bios: Saved and Legsup at every start
    (CORE, IRQ,
     "        if (!Hc->Bios.Noted && leg != 0xFFFF) {",
     "        if (leg != 0xFFFF) {",
     ("the lifecycle: a restart that finds the marks clear",
      "the lifecycle: the hand-back")),
    # bios: Owed cleared by a start
    (CORE, IRQ,
     "    Hc->Bios.Acquired = 0;\n    Hc->Bios.Returned = 0;\n    Hc->Bios.Outcome = 0;\n    /* made at",
     "    Hc->Bios.Acquired = 0;\n    Hc->Bios.Owed = 0;\n    Hc->Bios.Returned = 0;\n"
     "    Hc->Bios.Outcome = 0;\n    /* made at",
     ("the lifecycle: a restart that finds the marks clear",
      "the lifecycle: a restart refused before its take-over")),
    # bios: Acquired not cleared by a start
    ((CORE, CTL), IRQ,
     ("    Hc->Bios.Acquired = 0;\n",
      "    Hc->Bios.Acquired = 0;\n"),
     ("",
      ""),
     ("the lifecycle: a restart that finds the marks clear",
      "the lifecycle: a further start that takes nothing")),
    # bios: Returned not cleared by a start
    ((CORE, CTL), IRQ,
     ("    Hc->Bios.Returned = 0;\n",
      "    Hc->Bios.Returned = 0;\n"),
     ("",
      ""),
     "the lifecycle: a further start that takes nothing"),
    # bios: the enables' mask 0Fh
    (CORE, IRQ,
     "(leg & 0x001F) != 0",
     "(leg & 0x000F) != 0",
     "a later start finds the firmware's enables"),
    # bios: no reset at the hand-back
    (CORE, IRQ,
     "    OsOut16(io + UR_USBCMD, CMD_HCRESET);\n    for (i = 0; ((cmd",
     "    for (i = 0; ((cmd",
     ("the lifecycle: the hand-back",
      "HCRESET that never clears")),
    # bios: the ports not written
    (CORE, IRQ,
     "        OsOut16(io + UR_PORTSC(port), PORT_CSC | PORT_PEDC);",
     "        (void)port;",
     "the lifecycle: the hand-back"),
    # bios: the ports left enabled
    (CORE, IRQ,
     "        OsOut16(io + UR_PORTSC(port), PORT_CSC | PORT_PEDC);",
     "        OsOut16(io + UR_PORTSC(port), PORT_CSC | PORT_PEDC | 4);",
     "the lifecycle: the hand-back"),
    # bios: the Command register after LEGSUP
    (CORE, IRQ,
     "    r = UsbIrqBiosCommand(Hc, 0, TRUE,",
     "    HsPciWrite(Hc, 0xC0, 0x8F00, 2);\n    HsPciWrite(Hc, 0xC0, Hc->Bios.Legsup & 0x2000, 2);\n"
     "    r = UsbIrqBiosCommand(Hc, 0, TRUE,",
     ("the lifecycle: the hand-back",
      "all ones from the Command register alone")),
    # bios: the Command register not put back
    (CORE, IRQ,
     "    r = UsbIrqBiosCommand(Hc, 0, TRUE,",
     "    r = UsbIrqBiosCommand(Hc, 0, FALSE,",
     ("the lifecycle: the hand-back",
      "all ones from the Command register alone")),
    # bios: bus mastering left on
    (SHARED, IRQ,
     "(Hc->Bios.PciCmd & 4) |",
     "((Hc->Bios.PciCmd | command) & 4) |",
     "the lifecycle: the hand-back"),
    # bios: the enables written back
    (CORE, IRQ,
     "    HsPciWrite(Hc, 0xC0, Hc->Bios.Legsup & 0x2000, 2);",
     "    HsPciWrite(Hc, 0xC0, Hc->Bios.Legsup & 0x203F, 2);",
     ("the lifecycle: the hand-back",
      "the lifecycle: a further start that takes nothing")),
    # bios: no 8F00h first
    (CORE, IRQ,
     "    HsPciWrite(Hc, 0xC0, 0x8F00, 2);\n    HsPciWrite(Hc, 0xC0, Hc->",
     "    HsPciWrite(Hc, 0xC0, Hc->",
     "the lifecycle: the hand-back"),
    # bios: a schedule register written
    (CORE, IRQ,
     "    Hc->Bios.Owed = 0;\n    Hc->Bios.Returned = 1;",
     "    OsOut32(io + UR_FRBASE, 0);\n    Hc->Bios.Owed = 0;\n    Hc->Bios.Returned = 1;",
     "the lifecycle: the hand-back"),
    # bios: bus mastering kept at a failed reset
    (CORE, IRQ,
     "            UhciWriteBusMaster(Hc, pc, FALSE);\n",
     "",
     ("HCRESET that never clears",
      "HCRESET that never clears: a second call")),
    # bios: Owed kept after the hand-back
    (CORE, IRQ,
     "    Hc->Bios.Owed = 0;\n    Hc->Bios.Returned = 1;",
     "    Hc->Bios.Returned = 1;",
     ("the lifecycle: the hand-back",
      "the lifecycle: a second hand-back")),
    # bios: Returned not set
    (CORE, IRQ,
     "    Hc->Bios.Owed = 0;\n    Hc->Bios.Returned = 1;",
     "    Hc->Bios.Owed = 0;",
     "the lifecycle: the hand-back"),
    # bios: the outcome another
    (CORE, IRQ,
     "USB_BIOS_NO_PROTOCOL;",
     "USB_BIOS_NOTIFIED;",
     ("the lifecycle: the hand-back",
      "HCRESET that never clears: a second call")),
    # bios: a hand-back with nothing owed
    (CORE, IRQ,
     "    if (!Hc->Bios.Owed) {\n        Hc->Bios.Outcome = USB_BIOS_NOT_ACQUIRED;\n"
     "        return USB_ERR_NODEV;\n    }\n    if (OsIn16",
     "    if (OsIn16",
     ("the lifecycle: a second hand-back",
      "the lifecycle: a further start that takes nothing")),
    # bios: a sleep in the hand-back
    (CORE, IRQ,
     "        OsStallUs(100);\n    }\n    /* the address the core",
     "        HsSleep(Hc, 1);\n    }\n    /* the address the core",
     "HCRESET that never clears"),
    # bios: the Command register's all ones ignored
    (CORE, IRQ,
     "    if (r == USB_ERR_NODEV) {\n        goto gone;\n    }\n    if (r != USB_OK) {\n"
     "        Hc->Bios.Outcome = USB_BIOS_REFUSED;\n",
     "    if (r != USB_OK && r != USB_ERR_NODEV) {\n        Hc->Bios.Outcome = USB_BIOS_REFUSED;\n",
     "all ones from the Command register alone"),
    # bios: a failed reset passing over all ones
    (CORE, IRQ,
     "            if (pc == 0xFFFF) {\n                goto gone;\n            }\n",
     "",
     "HCRESET that never clears, the Command register all ones"),
    # irq: the poll only logging a fatal error
    (CORE, IRQ,
     "        UhciFail(u, fatal, NULL);\n        return;",
     "        UsbLog(LOG_ERR, \"uhci: %04x\\n\", fatal);",
     ("a host system error, polled",
      "a host controller process error, polled")),
    # irq: the halt at the host's request always proven
    (CORE, IRQ,
     "    UsbLog(LOG_ERR, \"uhci: did not halt at the host's request; its memory kept\\n\");\n"
     "    return USB_ERR_DMAKEPT;",
     "    UsbLog(LOG_ERR, \"uhci: did not halt at the host's request; its memory kept\\n\");\n"
     "    return USB_OK;",
     ("a fatal error, on the line, the host's halt not seen first",
      "a fatal error, polled, the host's halt not seen first")),
    # irq: all ones not marked removed
    (CORE, IRQ,
     "        Hc->Removed = 1;\n        Hc->DmaKept = 1;\n"
     "        UsbLog(LOG_ERR, \"uhci: controller gone",
     "        Hc->DmaKept = 1;\n        UsbLog(LOG_ERR, \"uhci: controller gone",
     ("all ones, on the line",
      "all ones, polled")),
    # irq: the handler claims with interrupts off
    (CORE, IRQ,
     "    if (!u->LineOpen) {\n        return FALSE;\n    }\n"
     "    mask = (USHORT)(u->IrqCauses | STS_HSE | STS_HCPE);",
     "    mask = (USHORT)(STS_TRANSACTION | STS_HSE | STS_HCPE);",
     ("the transaction causes in USBSTS, polled",
      "a host system error, polled")),
    # irq: the handler claims all ones
    (CORE, IRQ,
     "    if (sts == 0xFFFF || !(sts & mask)) {\n        return FALSE;\n    }\n    Wr16(",
     "    if (!(sts & mask)) {\n        return FALSE;\n    }\n    Wr16(",
     "all ones, on the line"),
    # irq: a submission to a removed controller
    (SHARED, IRQ,
     "!hc->Running || hc->Removed || hc->Failed || hc->Shut)",
     "!hc->Running || hc->Failed || hc->Shut)",
     ("all ones once, then the registers back, on the line",
      "all ones once, then the registers back, polled")),
    # switch: a look sooner than 100 ms counted
    (SHARED, IRQ,
     "    if (t < IRQ_LOOK_MS) {",
     "    if (t < 10) {",
     "not delivered: the move and after"),
    # switch: the interrupt entry for the pending step
    (SHARED, IRQ,
     "        pending = IrqSync(Hc, USB_IRQ_PENDING, NULL, FALSE);",
     "        pending = Hc->Ops->Interrupt(Hc) ? 1 : 0;",
     ("not delivered: the move and after",
      "not delivered: a claim between the looks clears the run")),
    # switch: the storm compared by the quotient
    (SHARED, IRQ,
     "d > IRQ_STORM_PER_MS * t)",
     "d / t > IRQ_STORM_PER_MS)",
     ("the watchdog's move against a poll that marks the controller removed",
      "a storm: 20,001 claims in 100 ms")),
    # switch: the PCI half not tested against a removal
    (SHARED, THREAD,
     "    HsUnlock(Hc, irql);\n    if (gone) {\n        return USB_ERR_NODEV;\n    }\n    if (Step",
     "    HsUnlock(Hc, irql);\n    (void)gone;\n    if (Step",
     "the switch off, a poll that finds the controller gone, before lock 2"),
    # kept: memory given back at a close after an unseen halt
    ((SHARED, CORE), IRQ,
     ("    if (!Pipe->Dev->Hc->DmaKept)\n    Pipe",
      "    if (!u->Hc->DmaKept) {\n        QhFree("),
     ("    Pipe",
      "    {\n        QhFree("),
     ("all ones once, then the registers back, on the line",
      "all ones once, then the registers back, polled")),
)


if __name__ == "__main__":
    raise SystemExit(seam_mutations.main("uhci", (IRQ, SCHED, CONTRACT, THREAD), MUTATIONS))
