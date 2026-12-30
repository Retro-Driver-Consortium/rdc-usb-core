#!/usr/bin/env python3
"""Require each altered copy to fail the EHCI case moved from the seam.

The interim seam's EHCI cases of the chip fixes, the take-over, the
companion mode, the hand-back, the interrupt path, the stop and the
doorbell, moved onto the fake host of the contract (release 2, task
2.3-2; docs/testing/seam-cases-ehcia.md), are in
tests/host/test_ehci_ctchip.c and test_ehci_ctirq.c.
The judge, what it requires and --anchors are in tests/seam_mutations.py.
"""

import seam_mutations

CORE = "src/ehci/hcehci.c"
CHIP = "test_ehci_ctchip"
IRQ = "test_ehci_ctirq"
CTL = "src/common/rdcuctl.c"
CONTRACT = "test_ehci_ct"

# (file, suite, anchor, replacement, case or cases whose FAIL line must show);
# an altered copy made in two places gives its anchors and replacements as
# pairs, each anchor found once
MUTATIONS = (

    # ---- the chip fixes ----
    # the SB600's 53h: bit 3 set, the byte's other bits kept
    (CORE, CHIP,
     "EhciPciWrite(Hc, 0x53, (ULONG)(v | 0x08), 1, 0x08, 0x08)",
     "EhciPciWrite(Hc, 0x53, (ULONG)0x08, 1, 0x08, 0x08)",
     "SB600 1002:4386"),
    # Linux's SB600 revisions, 10h to 1Fh
    (CORE, CHIP,
     "(rev >= 0x10 && rev <= 0x1F)",
     "(rev >= 0x10 && rev < 0x1F)",
     "SB700 1002:4396, SMBus revision 1Fh"),
    # Linux's early SB700 revision 3Ah beside WINUSB's 3Bh
    (CORE, CHIP,
     "|| rev == 0x3A || rev == 0x3B);",
     "|| rev == 0x3B);",
     "SB700 1002:4396, SMBus revision 3Ah"),
    # a single-function device's functions 1 to 7 not read
    (CORE, CHIP,
     "                if (fn == 0 && (id == 0xFFFFFFFFUL || id == 0 ||\n"
     "                                !(HsPciReadAt(Hc, (UCHAR)bus, (UCHAR)dev, 0, 0x0E, 1) & 0x80))) {",
     "                if (fn == 0 && (id == 0xFFFFFFFFUL || id == 0)) {",
     "SB700 1002:4396, an alias at function 3 of a single-function device"),
    # an answer above FFh is not an answer
    (CORE, CHIP,
     "    if (given <= 0xFF) {",
     "    if (given <= 0x100) {",
     "SB700 1002:4396, an answer above FFh"),
    # the host's answer of 3Bh spares the scan (the companion mode's exception)
    (CORE, CHIP,
     "    if (given <= 0xFF) {",
     "    if (given < 0x3B) {",
     "an AMD 1002:4396, the host answering the SMBus revision"),
    # RdcUsbMaxPciBus is the last bus scanned
    (CORE, CHIP,
     "    for (bus = 0; bus <= maxBus; bus++) {",
     "    for (bus = 0; bus < maxBus; bus++) {",
     "SB700 1002:4396, SMBus on bus 3"),
    # the VT6212's revisions 6xh alone
    (CORE, CHIP,
     "(HsPciRead(Hc, 8, 1) & 0xF0) == 0x60) {",
     "(HsPciRead(Hc, 8, 1) & 0xF0) >= 0x60) {",
     "VT6212 revision 70h"),
    # the VT6212's bit already set: nothing written
    (CORE, CHIP,
     "        if (v & 0x20) {\n            UsbLog(LOG_INFO, \"ehci: VIA VT6212 fix, configuration 4Bh bit 5 already set",
     "        if ((v & 0x20) && v == 0xFF) {\n            UsbLog(LOG_INFO, \"ehci: VIA VT6212 fix, configuration 4Bh bit 5 already set",
     "VT6212, bit 5 already set"),
    # the fixes before the take-over
    (CORE, CHIP,
     "    EhciChipFixes(Hc);\n\n    e->HandoffResult = EhciHandoff(e, &gone);",
     "    e->HandoffResult = EhciHandoff(e, &gone);\n    EhciChipFixes(Hc);",
     ("EhciStart on an SB600", "EhciStart on a VT6212, started again")),
    # no fix on a controller reading all ones
    (CORE, CHIP,
     "    e->IrqEnable = 0;\n    if (e->HcsParams == 0xFFFFFFFF) {",
     "    e->IrqEnable = 0;\n    EhciChipFixes(Hc);\n    if (e->HcsParams == 0xFFFFFFFF) {",
     "EhciStart on an SB600 reading all ones"),

    # ---- the take-over ----
    # USBLEGCTLSTS: bit 13 kept as the BIOS set it
    (CORE, CHIP,
     "            leg &= LEGCTL_SMI_OS_OWN_EN;",
     "            leg = 0;",
     "the BIOS's enables with bit 13 set"),
    # its R/WC status bits written one
    (CORE, CHIP,
     "leg | LEGCTL_SMI_STATUS, 4,",
     "leg, 4,",
     ("the BIOS's enables with bit 13 set", "the BIOS's enables with bit 13 clear")),
    # BIOS Owned cleared by force
    (CORE, CHIP,
     "                    status = HsPciWrite(hc, off + 2, 0, 1);",
     "                    status = RDCU_OK;",
     "a BIOS that never releases"),
    # the capabilities walked
    (CORE, CHIP,
     "        off = (cap >> 8) & 0xFF;\n    }\n    hc->Bios.Noted = 1;",
     "        off = 0;\n    }\n    hc->Bios.Noted = 1;",
     "a capability of another ID before the legacy one"),
    # no extended capability: configuration space not touched
    (CORE, CHIP,
     "    ULONG off = (e->HccParams >> 8) & 0xFF;\n    int guard = 0;\n    BOOLEAN acquired = FALSE;",
     "    ULONG off = e->HccParams != 0 ? (e->HccParams >> 8) & 0xFF : 0x68;\n    int guard = 0;\n    BOOLEAN acquired = FALSE;",
     "no extended capability"),
    # Saved noted once, at the first take-over
    (CORE, CHIP,
     "            if (!hc->Bios.Noted) {\n                hc->Bios.Saved",
     "            if (1) {\n                hc->Bios.Saved",
     ("a first take-over ended in the release's wait: the next", "a first take-over ended at USBLEGCTLSTS: the next")),
    # owed before OS Owned is written
    (CORE, CHIP,
     "            hc->Bios.Owed = 1;\n            status = EhciPciWrite(hc, off + 3, 1, 1, 1, 1);",
     "            status = EhciPciWrite(hc, off + 3, 1, 1, 1, 1);\n"
     "            hc->Bios.Owed = (UCHAR)(status == RDCU_OK && !(cap & (1UL << 16)));",
     "a first take-over ended in the release's wait"),

    # ---- the companion mode ----
    # a low speed device handed over with no reset
    (CORE, CHIP,
     "    if ((sc & PORT_LS_MASK) == PORT_LS_K) {",
     "    if ((sc & PORT_LS_MASK) == PORT_LS_K && Port > 1) {",
     "an EHCI with companions another driver serves"),
    # handed over by Port Owner
    (CORE, CHIP,
     "    OpWr(e, EOP_PORTSC(Port), (sc & ~PORT_RWC) | PORT_OWNER);",
     "    OpWr(e, EOP_PORTSC(Port), (sc & ~PORT_RWC));",
     "an EHCI with companions another driver serves"),
    # a port the companion owns reported so, passed over
    (CORE, CHIP,
     "    if (sc & PORT_OWNER) {\n        return PS_OTHER_OWNER | ((sc & PORT_CCS) ? PS_CONNECT : 0);\n    }\n",
     "",
     "an EHCI with companions another driver serves"),
    # CONFIGFLAG 0 at the stop where companions are named
    (CORE, CHIP,
     "        if (route && e->HasCompanions) {\n            OpWr(e, EOP_CONFIGFLAG, 0);",
     "        if (route && e->HasCompanions) {\n            OpWr(e, EOP_CONFIGFLAG, 1);",
     "an EHCI with companions another driver serves"),

    # ---- the hand-back ----
    # HCRESET only to a controller read halted
    (CORE, CHIP,
     "    if (sts & STS_HALTED) {\n        MmioWr32(op + EOP_USBCMD, CMD_HCRESET);",
     "    if ((sts & STS_HALTED) || (sts & 0x8000) == 0) {\n        MmioWr32(op + EOP_USBCMD, CMD_HCRESET);",
     "running at the hand-back"),
    # the Command register put back as the firmware had it
    (CORE, CHIP,
     "    want = (c & ~7UL) | (Hc->Bios.PciCmd & 7);",
     "    want = c;",
     "the lifecycle: the hand-back, bit 13 set"),
    # and written only when it differs
    (CORE, CHIP,
     "    if (want != c && EhciWriteCommandLow(Hc, want, 7) != RDCU_OK) {",
     "    if (EhciWriteCommandLow(Hc, want, 7) != RDCU_OK) {",
     "the Command register as the firmware had it"),
    # the outcome follows bit 13
    (CORE, CHIP,
     "                        USB_BIOS_NOTIFIED : USB_BIOS_SILENT;",
     "                        USB_BIOS_NOTIFIED : USB_BIOS_NOTIFIED;",
     "bit 13 clear"),
    # a reset not seen to complete turns bus mastering off
    (CORE, CHIP,
     "        if (EhciWriteCommandLow(Hc, i & ~4UL, 4) != RDCU_OK) {",
     "        if (EhciWriteCommandLow(Hc, i, 4) != RDCU_OK) {",
     "HCRESET that never clears"),
    # all ones in the reset's wait refuses
    (CORE, CHIP,
     "            cmd = MmioRd32(op + EOP_USBCMD);\n            if (cmd == 0xFFFFFFFF) {\n                goto gone;\n            }\n",
     "            cmd = MmioRd32(op + EOP_USBCMD);\n",
     "all ones in the reset's wait"),
    # CAPLENGTH all ones refuses
    (CORE, CHIP,
     "    i = MmioRd8(cap);\n    if (i == 0xFF) {\n        goto gone;\n    }\n",
     "    i = MmioRd8(cap);\n",
     "all ones from CAPLENGTH alone"),
    # the Command register all ones refuses
    (CORE, CHIP,
     "    c = HsPciRead(Hc, 4, 2) & 0xFFFF;\n    if (c == 0xFFFF) {\n        return USB_ERR_NODEV;\n    }\n    want =",
     "    c = HsPciRead(Hc, 4, 2) & 0xFFFF;\n    want =",
     "all ones from the Command register alone"),
    # USBLEGCTLSTS all ones at the offer refuses
    (CORE, CHIP,
     "    leg = HsPciRead(Hc, off + 4, 4);\n    if (leg == 0xFFFFFFFFUL) {\n        goto gone;\n    }\n    if (EhciPciWrite(Hc, off + 3, 0, 1, 1, 0)",
     "    leg = HsPciRead(Hc, off + 4, 4);\n    if (EhciPciWrite(Hc, off + 3, 0, 1, 1, 0)",
     "all ones from USBLEGCTLSTS alone at the hand-back"),
    # a controller whose memory is kept is not handed back
    (CORE, CHIP,
     "    if (hc->DmaKept) {\n        *outcome = RDCU_BIOS_REFUSED;\n        return RDCU_E_FAILED;\n    }\n",
     "",
     "its halt not seen at its stop"),
    # the hand-back owes nothing more
    (CORE, CHIP,
     "    Hc->Bios.Owed = 0;\n    Hc->Bios.Returned = 1;",
     "    Hc->Bios.Returned = 1;",
     "the lifecycle: the hand-back, bit 13 set"),
    # no capability is its own outcome
    (CORE, CHIP,
     "        Hc->Bios.Outcome = USB_BIOS_NO_CAPABILITY;",
     "        Hc->Bios.Outcome = USB_BIOS_NOT_ACQUIRED;",
     "no capability"),

    # ---- the handler ----
    # only the causes USBINTR enables are ours
    (CORE, IRQ,
     "    sts &= e->IrqEnable;\n    if (sts == 0) {\n        return FALSE;\n    }\n    if (sts & STS_IAA) {",
     "    if (sts == 0) {\n        return FALSE;\n    }\n    if (sts & STS_IAA) {",
     "status bits USBINTR does not enable, on the line"),
    # each enabled cause acknowledged, in one write
    (CORE, IRQ,
     "    OpWr(e, EOP_USBSTS, sts);\n    if (sts & STS_HSE) {",
     "    OpWr(e, EOP_USBSTS, sts & ~STS_ERR);\n    if (sts & STS_HSE) {",
     ("USB error interrupt alone", "the three enabled causes together")),
    # a host system error left for the poll
    (CORE, IRQ,
     "        (void)RdcuSvcAtomicXchg(&e->FatalWord, 1);  /* for the poll",
     "        (void)RdcuSvcAtomicXchg(&e->FatalWord, 0);  /* for the poll",
     "a host system error taken by the handler, on the line"),
    # a removed controller's handler reads nothing
    (CORE, IRQ,
     "    if (e == NULL || Hc->Removed || Hc->Retired || !e->IrqEnable ||",
     "    if (e == NULL || Hc->Retired || !e->IrqEnable ||",
     "all ones once, then the registers back, on the line"),

    # ---- the unlink's wait ----
    # the waiter acknowledges the doorbell's answer
    (CORE, IRQ,
     "    OpWr(e, EOP_USBSTS, STS_IAA);\n    UsersDown(e);\n    return (BOOLEAN)(answered ||",
     "    UsersDown(e);\n    return (BOOLEAN)(answered ||",
     ("unlink wait, another device interrupts after the answer, on the line",
      "unlink wait, another device interrupts after the answer, polled")),
    # the wait ends at the answer
    (CORE, IRQ,
     "        if ((value & STS_IAA) || RdcuSvcAtomicXchg(&e->IrqAdvance, 0) != 0) {",
     "        if (RdcuSvcAtomicXchg(&e->IrqAdvance, 0) != 0) {",
     "unlink wait, another device interrupts after the answer, polled"),
    # an idle schedule needs no doorbell
    (CORE, IRQ,
     "    if (!(sts & STS_ASS)) {\n        UsersDown(e);\n        return TRUE;\n    }\n",
     "",
     "a controller halted on its own before the doorbell"),
    # a controller halted in the wait proves the unlink
    (CORE, IRQ,
     "    return (BOOLEAN)(answered || (sts & STS_HALTED) != 0);",
     "    return answered;",
     "a controller that halts during the doorbell's wait"),
    # all ones after the wait: nothing written, not proven
    (CORE, IRQ,
     "    answered = WaitAdvanceSleep(e, 20);\n    sts = OpRd(e, EOP_USBSTS);\n    if (sts == 0xFFFFFFFF) {\n        UsersDown(e);\n        return FALSE;\n    }\n",
     "    answered = WaitAdvanceSleep(e, 20);\n    sts = OpRd(e, EOP_USBSTS);\n",
     "a controller that reads all ones during the doorbell's wait"),

    # ---- all ones, the failure ----
    # all ones: removed and kept in one hold
    (CORE, IRQ,
     "        Hc->Removed = 1;\n        Hc->DmaKept = 1;\n        UsbLog(LOG_ERR, \"ehci: controller gone (status",
     "        Hc->Removed = 1;\n        UsbLog(LOG_ERR, \"ehci: controller gone (status",
     ("all ones, on the line", "all ones, polled")),
    # a removed controller's ports read empty
    (CORE, IRQ,
     "    if (Hc->Removed || Hc->Failed || e->Asleep) {\n        return 0;\n    }\n    sc = OpRd(e, EOP_PORTSC(Port));",
     "    if (Hc->Failed || e->Asleep) {\n        return 0;\n    }\n    sc = OpRd(e, EOP_PORTSC(Port));",
     ("all ones once, then the registers back, on the line", "all ones once, then the registers back, polled")),
    # a failure masks the interrupts
    (CORE, IRQ,
     "    e->CoreHalt = 1;                /* the core's mark, under the lock (design record 0056, section 5.7) */\n"
     "    OpWr(e, EOP_USBINTR, 0);",
     "    e->CoreHalt = 1;                /* the core's mark, under the lock (design record 0056, section 5.7) */",
     "a fatal error, on the line"),
    # a failure ends every transfer with USB_ERR_IO
    (CORE, IRQ,
     "    for (q = e->AsyncHead.Next; q != NULL; q = q->Next) {\n        FailPipe(e, q->Pipe, halted);\n    }\n",
     "",
     ("a fatal error, polled", "a fatal error, on the line")),
    # a failure whose halt is not seen holds the transfers on client pages
    (CORE, IRQ,
     "    for (q = e->AsyncHead.Next; q != NULL; q = q->Next) {\n        FailPipe(e, q->Pipe, halted);\n    }\n",
     "    for (q = e->AsyncHead.Next; q != NULL; q = q->Next) {\n        FailPipe(e, q->Pipe, TRUE);\n    }\n",
     ("a fatal error, polled, the halt never seen", "a fatal error, on the line, the halt never seen")),

    # ---- the interrupt switch ----
    # a controller started polled refuses the line: the table's mode check
    # and the PCI step's, either alone refusing, so both are altered
    (CORE, IRQ,
     ("        return e->IrqBuilt ? USB_OK : USB_ERR_PARAM;",
      "    } else if (mode == hc->IrqMode) {\n        r = UsbControllerInterrupts(hc);"),
     ("        return USB_OK;",
      "    } else if (mode == RDCU_IRQ_LINE || mode == hc->IrqMode) {\n        r = UsbControllerInterrupts(hc);"),
     "the switch refused: polled at the start"),
    # all ones inside the section refuses the switch on
    (CORE, IRQ,
     "    case USB_IRQ_ON:\n        if (OpRd(e, EOP_USBSTS) == 0xFFFFFFFF) {\n            return USB_ERR_NODEV;\n        }\n",
     "    case USB_IRQ_ON:\n",
     "the switch refused: all ones inside the section"),
    # the poll acknowledges the causes while polled
    (CORE, IRQ,
     "        sts &= ~e->IrqEnable & (STS_USBINT | STS_ERR | STS_PCD);",
     "        sts &= ~e->IrqEnable & (STS_USBINT | STS_PCD);",
     "the switch off with causes pending"),

    # ---- the stop and the doorbell ----
    # a doorbell not answered holds the transfers on client pages
    (CORE, IRQ,
     "            if (x->Busy && x->Pfn != NULL) {",
     "            if (x->Busy && x->Pfn == NULL) {",
     ("the doorbell not answered at a cancel, the halt seen",
      "the doorbell not answered at a cancel, the halt never seen")),
    # and is logged
    (CORE, IRQ,
     "        UsbLog(LOG_ERR, \"ehci: no answer to the doorbell; a queue head and %u transfer(s) on client pages kept until the halt\\n\", held);\n",
     "",
     "the doorbell not answered at a pipe's close"),
    # the held transfers ended at the halt, logged
    (CORE, IRQ,
     "            UsbLog(LOG_ERR, \"ehci: halted; %u held transfer(s) ended\\n\", n);",
     "            (void)n;",
     "the doorbell not answered at a cancel, the halt seen"),
    # a halt not seen at the stop keeps the memory
    (CORE, IRQ,
     "    } else {\n        Hc->DmaKept = 1;\n        UsbLog(LOG_ERR, \"ehci: did not halt at the stop",
     "    } else {\n        UsbLog(LOG_ERR, \"ehci: did not halt at the stop",
     ("the doorbell not answered at a cancel, the halt never seen",
      "a controller that goes as the start times out")),
    # the release of a controller kept reads nothing
    (CORE, IRQ,
     "    if (Hc->Removed || Hc->DmaKept) {\n        return UsbCtlKeepRelease(Hc, USB_ERR_DMAKEPT);",
     "    if (Hc->Removed) {\n        return UsbCtlKeepRelease(Hc, USB_ERR_DMAKEPT);",
     "the doorbell not answered at a cancel, the halt never seen"),
    # a removed controller fenced; one the host cannot fence holds
    (CORE, IRQ,
     "        if (HsBusMasterOff(hc)) {\n            e->Fence = 1;",
     "        if (!HsBusMasterOff(hc)) {\n            e->Fence = 1;",
     ("a controller marked removed", "a controller marked removed, the host unable to fence it")),
    # the fence before the transfers end
    (CORE, IRQ,
     "    if (hc->Removed && e->Fence == 0) {",
     "    if (hc->Removed && e->Fence == 0 && !hc->Running) {",
     ("a controller marked removed",
      "a controller marked removed, a transfer on client pages on an interrupt pipe, fenced")),
    # the removal read again after the periodic unlink's wait
    (CORE, IRQ,
     "        return (BOOLEAN)!e->Hc->Removed;",
     "        return TRUE;",
     "a removal marked during an interrupt pipe's unlink"),

    # ---- the start's halt and bus mastering ----
    # a start that fails after bus mastering went on turns it off
    (CORE, IRQ,
     "        if (!hc->DmaKept && e->BmeOn) {\n            EhciBusMaster(hc, FALSE);",
     "        if (!hc->DmaKept && e->BmeOn) {\n            EhciBusMaster(hc, TRUE);",
     "a controller that does not start"),
    # bus mastering off until the reset
    (CORE, IRQ,
     "    EhciBusMaster(Hc, FALSE);\n    /* the host's step after the firmware's hand-off",
     "    EhciBusMaster(Hc, TRUE);\n    /* the host's step after the firmware's hand-off",
     "a controller found running that halts"),
    # and cut only after the halt
    (CORE, IRQ,
     "        if (!(sts & STS_HALTED)) {\n            r = EhciHalt(e, TRUE);",
     "        if (!(sts & STS_HALTED)) {\n            EhciBusMaster(Hc, FALSE);\n            r = EhciHalt(e, TRUE);",
     "a controller found running that halts"),
    # a controller found running that does not halt is not reset
    (CORE, IRQ,
     "            r = EhciHalt(e, TRUE);\n            if (r != USB_OK) {",
     "            r = EhciHalt(e, TRUE);\n            if (r != USB_OK && r != USB_ERR_IO) {",
     "a controller found running that never halts"),
    # all ones at the start's read of USBSTS refuses
    (CORE, IRQ,
     "        if (sts == 0xFFFFFFFF) {\n            UsbLog(LOG_ERR, \"ehci: controller gone at the start (status %08x)\\n\", sts);\n"
     "            return USB_ERR_NODEV;\n        }\n",
     "",
     "a controller that reads all ones at the start's read of USBSTS"),

    # ---- CONFIGFLAG at the stop ----
    # kept at 1 with no companion
    (CORE, IRQ,
     "        if (route && e->HasCompanions) {\n            OpWr(e, EOP_CONFIGFLAG, 0);",
     "        if (route) {\n            OpWr(e, EOP_CONFIGFLAG, 0);",
     "CONFIGFLAG at the stop, no companion controller"),
    # companions read from N_CC
    (CORE, IRQ,
     "    e->HasCompanions = (BOOLEAN)(((e->HcsParams >> 12) & 0xF) != 0);",
     "    e->HasCompanions = TRUE;",
     "CONFIGFLAG at the stop, no companion controller"),

    # ---- the halt at the host's request ----
    # Run/Stop written clear at each pass that reads it set
    (CORE, IRQ,
     "        if (cmd & (CMD_RS | CMD_PSE | CMD_ASE)) {\n            OpWr(e, EOP_USBCMD, cmd & ~(CMD_RS | CMD_PSE | CMD_ASE));\n        }\n        OsStallUs(100);",
     "        if ((cmd & (CMD_RS | CMD_PSE | CMD_ASE)) && i == 0) {\n            OpWr(e, EOP_USBCMD, cmd & ~(CMD_RS | CMD_PSE | CMD_ASE));\n        }\n        OsStallUs(100);",
     "halted at the host's request, Run/Stop set again by a concurrent write"),
    # a removed controller's halt touches no register
    (CORE, IRQ,
     "        if (Hc->Removed) {\n            break;\n        }\n        cmd = OpRd(e, EOP_USBCMD);",
     "        cmd = OpRd(e, EOP_USBCMD);",
     "halted at the host's request, marked removed"),
    # a controller never started is halted
    (CORE, IRQ,
     "    if (e == NULL) {\n        return USB_OK;\n    }\n    (void)RdcuSvcAtomicXchg(&e->HostHalt, 1);",
     "    if (e == NULL) {\n        return USB_ERR_DMAKEPT;\n    }\n    (void)RdcuSvcAtomicXchg(&e->HostHalt, 1);",
     "halted at the host's request, never started"),
    # a halt not seen is logged
    (CORE, IRQ,
     "    UsbLog(LOG_ERR, \"ehci: did not halt at the host's request; its memory kept\\n\");\n",
     "",
     "halted at the host's request, the halt never seen"),

    # ==== the altered copies of the interim seam's records ====
    # (docs/testing/seam-altered-copies.md names the record of each)
    # bios: Saved not noted
    (CORE, CHIP,
     "                hc->Bios.Saved = (UCHAR)((cap & (1UL << 16)) ? 1 : 0);\n",
     "",
     ("the lifecycle: the take-over",
      "the lifecycle: a restart's take-over")),
    # bios: Acquired not set
    (CORE, CHIP,
     "    hc->Bios.Acquired = acquired;\n",
     "",
     ("the lifecycle: the take-over",
      "the lifecycle: a restart's take-over")),
    # bios: Owed not set by the take-over
    (CORE, CHIP,
     "            hc->Bios.Owed = 1;\n",
     "",
     ("the lifecycle: the take-over",
      "the lifecycle: a restart's take-over")),
    # bios: taken only from a BIOS that owned it
    (CORE, CHIP,
     "            hc->Bios.Owed = 1;\n            status = EhciPciWrite(hc, off + 3, 1, 1, 1, 1);",
     "            hc->Bios.Owed = (UCHAR)((cap >> 16) & 1);\n"
     "            status = (cap & (1UL << 16)) ? EhciPciWrite(hc, off + 3, 1, 1, 1, 1) : RDCU_OK;",
     ("EhciStart on an SB600",
      "EhciStart on a VT6212, started again")),
    # bios: Noted not set
    (CORE, CHIP,
     "                hc->Bios.Noted = 1;\n            }",
     "            }",
     ("a first take-over ended in the release's wait",
      "a first take-over ended in the release's wait: the next")),
    # bios: Acquired not cleared by a start
    ((CORE, CORE, CTL), CHIP,
     ("    Hc->Bios.Acquired = 0;\n    Hc->Bios.Returned = 0;\n    Hc->Bios.Outcome = 0;\n    /* made at",
      "    *Gone = FALSE;\n    hc->Bios.Acquired = 0;\n",
      "    Hc->Bios.Acquired = 0;\n"),
     ("    Hc->Bios.Returned = 0;\n    Hc->Bios.Outcome = 0;\n    /* made at",
      "    *Gone = FALSE;\n",
      ""),
     "the lifecycle: a restart that fails before its take-over"),
    # bios: Returned not cleared by a start
    ((CORE, CTL), CHIP,
     ("    Hc->Bios.Acquired = 0;\n    Hc->Bios.Returned = 0;\n",
      "    Hc->Bios.Acquired = 0;\n    Hc->Bios.Returned = 0;\n"),
     ("    Hc->Bios.Acquired = 0;\n",
      "    Hc->Bios.Acquired = 0;\n"),
     "the lifecycle: a restart that fails before its take-over"),
    # bios: Owed cleared by a start
    (CORE, CHIP,
     "    Hc->Bios.Acquired = 0;\n    Hc->Bios.Returned = 0;\n    Hc->Bios.Outcome = 0;\n    /* made at",
     "    Hc->Bios.Acquired = Hc->Bios.Owed = 0;\n    Hc->Bios.Returned = 0;\n"
     "    Hc->Bios.Outcome = 0;\n    /* made at",
     ("the lifecycle: a restart that fails before its take-over",
      "the lifecycle: the hand-back, bit 13 set")),
    # bios: no capability check
    (CORE, CHIP,
     "    if (off < 0x40 || (leg & 0xFF) != 1) {\n        Hc->Bios.Outcome = USB_BIOS_NO_CAPABILITY;\n"
     "        return USB_ERR_NODEV;\n    }\n",
     "",
     "no capability"),
    # bios: nothing owed not refused
    (CORE, CHIP,
     "    if (!Hc->Bios.Owed) {\n        Hc->Bios.Outcome = USB_BIOS_NOT_ACQUIRED;\n"
     "        return USB_ERR_NODEV;\n    }\n    if (!(leg",
     "    if (!(leg",
     "the lifecycle: a second hand-back"),
    # bios: HCRESET without HCHalted
    (CORE, CHIP,
     "    if (sts & STS_HALTED) {\n        MmioWr32(op + EOP_USBCMD, CMD_HCRESET);",
     "    {\n        sts |= STS_HALTED;\n        MmioWr32(op + EOP_USBCMD, CMD_HCRESET);",
     ("running at the hand-back",
      "running at the hand-back, the Command register all ones")),
    # bios: no reset
    (CORE, CHIP,
     "        MmioWr32(op + EOP_USBCMD, CMD_HCRESET);\n",
     "",
     ("the lifecycle: the hand-back, bit 13 set",
      "HCRESET that never clears")),
    # bios: offered after a failed reset
    (CORE, CHIP,
     "        Hc->Bios.Outcome = USB_BIOS_RESET_FAILED;\n",
     "        EhciPciWrite(Hc, off + 3, 0, 1, 1, 0);\n"
     "        Hc->Bios.Outcome = USB_BIOS_RESET_FAILED;\n",
     ("HCRESET that never clears",
      "HCRESET that never clears: a second call")),
    # bios: the Command register after the offer
    (CORE, CHIP,
     "    r = EhciBiosCommand(Hc);\n    if (r == USB_OK) {",
     "    EhciPciWrite(Hc, off + 3, 0, 1, 1, 0);\n    r = EhciBiosCommand(Hc);\n    if (r == USB_OK) {",
     ("the lifecycle: the hand-back, bit 13 set",
      "bit 13 clear")),
    # bios: the Command register not put back
    (CORE, CHIP,
     "    r = EhciBiosCommand(Hc);\n    if (r == USB_OK) {",
     "    r = (cap == NULL) ? EhciBiosCommand(Hc) : USB_OK;\n    if (r == USB_OK) {",
     ("the lifecycle: the hand-back, bit 13 set",
      "all ones from the Command register alone")),
    # bios: OS Owned cleared only with bit 13
    (CORE, CHIP,
     "    if (EhciPciWrite(Hc, off + 3, 0, 1, 1, 0) != RDCU_OK) {",
     "    if ((leg & LEGCTL_SMI_OS_OWN_EN) && EhciPciWrite(Hc, off + 3, 0, 1, 1, 0) != RDCU_OK) {",
     "bit 13 clear"),
    # bios: OS Owned not cleared
    (CORE, CHIP,
     "    if (EhciPciWrite(Hc, off + 3, 0, 1, 1, 0) != RDCU_OK) {",
     "    if (off == 0) {",
     ("the lifecycle: the hand-back, bit 13 set",
      "a first take-over ended in the release's wait: the hand-back")),
    # bios: a write after the offer
    (CORE, CHIP,
     "returned:\n    e->OsOwnedSeen = FALSE;",
     "returned:\n    HsPciWrite(Hc, off + 4, 0, 4);\n    e->OsOwnedSeen = FALSE;",
     ("the lifecycle: the hand-back, bit 13 set",
      "bit 13 clear")),
    # bios: Returned not set
    (CORE, CHIP,
     "    Hc->Bios.Owed = 0;\n    Hc->Bios.Returned = 1;",
     "    Hc->Bios.Owed = 0;",
     "the lifecycle: the hand-back, bit 13 set"),
    # bios: all ones not refused (HCCPARAMS)
    (CORE, CHIP,
     "    if (hcc == 0xFFFFFFFF) {\n        goto gone;\n    }\n",
     "",
     "all ones at the hand-back"),
    # bios: all ones not refused (USBSTS)
    (CORE, CHIP,
     "    sts = MmioRd32(op + EOP_USBSTS);\n    if (sts == 0xFFFFFFFF) {\n        goto gone;\n    }\n"
     "    if (sts & STS_HALTED) {",
     "    sts = MmioRd32(op + EOP_USBSTS);\n    if (sts & STS_HALTED) {",
     "all ones from the operational registers only"),
    # bios: a sleep in the reset's wait
    (CORE, CHIP,
     "            OsStallUs(100);\n        }\n    }\n    if (!(sts & STS_HALTED) || (cmd",
     "            HsSleep(Hc, 1);\n        }\n    }\n    if (!(sts & STS_HALTED) || (cmd",
     "the lifecycle: the hand-back, bit 13 set"),
    # bios: the reset's wait of one stall
    (CORE, CHIP,
     "|| i >= 2500) {",
     "|| i >= 1) {",
     ("the lifecycle: the hand-back, bit 13 set",
      "the lifecycle: a second hand-back")),
    # bios: the Command register's failure ignored
    (CORE, CHIP,
     "    if (r == USB_ERR_NODEV) {\n        goto gone;\n    }\n    if (r != USB_OK) {\n"
     "        goto write_failed;\n    }\n    goto relinquish;",
     "    goto relinquish;",
     "all ones from the Command register alone"),
    # bios: all ones at a failed reset's Command register passed over
    (CORE, CHIP,
     "        if (i == 0xFFFF) {\n            goto gone;\n        }\n",
     "",
     ("HCRESET that never clears, the Command register all ones",
      "running at the hand-back, the Command register all ones")),
    # hand-off: WINUSB's write of 0
    (CORE, CHIP,
     "leg | LEGCTL_SMI_STATUS, 4,\n                             LEGCTL_SMI_ENABLES, leg)",
     "0, 4,\n                             LEGCTL_SMI_ENABLES, leg)",
     ("the BIOS's enables with bit 13 set",
      "the BIOS's enables with bit 13 clear")),
    # chip: 1002:4396 fixed whatever the SMBus says
    (CORE, CHIP,
     "        sb = (BOOLEAN)((rev >= 0x10 && rev <= 0x1F) || rev == 0x3A || rev == 0x3B);",
     "        (void)rev;\n        sb = TRUE;",
     ("SB700 1002:4396, SMBus revision 39h",
      "SB700 1002:4396, SMBus revision 3Ch")),
    # chip: the scan on bus 0 alone
    (CORE, CHIP,
     "    for (bus = 0; bus <= maxBus; bus++) {",
     "    for (bus = 0; bus <= maxBus && bus < 1; bus++) {",
     ("SB700 1002:4396, no SMBus function, RdcUsbMaxPciBus at its default",
      "SB700 1002:4396, SMBus on bus 3")),
    # chip: the answered revision never taken
    (CORE, CHIP,
     "    if (given <= 0xFF) {",
     "    if (given <= 0xFF && Hc == NULL) {",
     ("SB700 1002:4396, SMBus revision 3Bh given by the host",
      "SB700 1002:4396, SMBus revision 40h given by the host")),
    # mode: HasCompanions always FALSE
    (CORE, CHIP,
     "    e->HasCompanions = (BOOLEAN)(((e->HcsParams >> 12) & 0xF) != 0);",
     "    e->HasCompanions = FALSE;",
     "an EHCI with companions another driver serves"),
    # mode: the full speed reset not written
    (CORE, CHIP,
     "    OpWr(e, EOP_PORTSC(Port), ((sc & ~PORT_RWC) & ~PORT_PED) | PORT_PR);\n",
     "",
     "an EHCI with companions another driver serves"),
    # mode: another function read at the start
    (CORE, CHIP,
     "    /* three chips' configuration bits, before the controller is touched */",
     "    (void)HsPciReadAt(Hc, 0, 1, 0, 0, 4);",
     ("an EHCI with companions another driver serves",
      "an AMD 1002:4396, the host answering the SMBus revision")),
    # mode: another function read at the stop
    (CORE, CHIP,
     "    EhciStopCore(Hc, TRUE);\n}",
     "    (void)HsPciReadAt(Hc, 0, 1, 0, 0, 4);\n    EhciStopCore(Hc, TRUE);\n}",
     ("an EHCI with companions another driver serves",
      "an AMD 1002:4396, the host answering the SMBus revision")),
    # mode: the stop writing no CONFIGFLAG
    (CORE, CHIP,
     "        if (route && e->HasCompanions) {\n            OpWr(e, EOP_CONFIGFLAG, 0);\n",
     "        if (route && e->HasCompanions) {\n            (void)e;\n",
     "an EHCI with companions another driver serves"),
    # doorbell: its result ignored
    (CORE, IRQ,
     "    return (BOOLEAN)(answered || (sts & STS_HALTED) != 0);",
     "    return TRUE;",
     ("the doorbell not answered at a pipe's close",
      "the doorbell not answered at a cancel, the halt seen")),
    # doorbell: the stop's result ignored
    (CORE, CHIP,
     "    } else if (EhciHalt(e, FALSE) == USB_OK) {",
     "    } else if (EhciHalt(e, FALSE) != 99) {",
     "its halt not seen at its stop"),
    # doorbell: the start's time-out not stopping the controller
    (CORE, IRQ,
     "        if (e->HandoffResult == USB_OK) {\n            /* The host still",
     "        if (e->HandoffResult != USB_OK) {\n            /* The host still",
     ("a controller that does not start", "a controller that goes as the start times out")),
    # doorbell: the start's halt result ignored
    (CORE, IRQ,
     "            r = EhciHalt(e, TRUE);\n            if (r != USB_OK) {",
     "            r = EhciHalt(e, TRUE);\n            if (e == NULL) {",
     "a controller found running that never halts"),
    # start: the lock given up between the reset and the ports
    (CORE, CONTRACT,
     "    e->PortsTaken = TRUE;\n    OpWr(e, EOP_CONFIGFLAG, 1);",
     "    HsUnlock(Hc, irql);\n    irql = HsLock(Hc);\n    e->PortsTaken = TRUE;\n    OpWr(e, EOP_CONFIGFLAG, 1);",
     "life"),
    # start: a controller whose halt is not seen keeps the ports
    (CORE, CONTRACT,
     "            if (hc->DmaKept && !hc->Removed && e->PortsTaken && e->HasCompanions &&",
     "            if (!hc->DmaKept && !hc->Removed && e->PortsTaken && e->HasCompanions &&",
     "start, the halt never seen"),
    # start: a cancelled one keeps the ports
    (CORE, CONTRACT,
     "(e->PortsTaken && cancel != RDCU_CANCEL_GONE)));",
     "(!e->PortsTaken && cancel != RDCU_CANCEL_GONE)));",
     "start register cancellation"),
    # fence: none asked
    (CORE, IRQ,
     "    if (hc->Removed && e->Fence == 0) {",
     "    if (hc->Removed && e->Fence == 9) {",
     ("a controller marked removed",
      "a controller marked removed, the host unable to fence it")),
    # fence: the halt at the host's request always proven
    (CORE, IRQ,
     "    UsbLog(LOG_ERR, \"ehci: did not halt at the host's request; its memory kept\\n\");\n"
     "    return USB_ERR_DMAKEPT;",
     "    UsbLog(LOG_ERR, \"ehci: did not halt at the host's request; its memory kept\\n\");\n"
     "    return USB_OK;",
     ("a fatal error, on the line, the halt never seen",
      "a fatal error, polled, the halt never seen")),
    # fatal: the poll only logging it
    (CORE, IRQ,
     "        EhciFail(e, sts, NULL);\n        return;",
     "        UsbLog(LOG_ERR, \"ehci: %08x\\n\", sts);",
     ("a host system error taken by the handler, on the line",
      "a fatal error, on the line")),
    # retained: the core answering FALSE
    (CORE, IRQ,
     "        if (h == X) {\n            return TRUE;",
     "        if (h == X) {\n            return FALSE;",
     ("a fatal error, on the line, the halt never seen",
      "a fatal error, polled, the halt never seen")),
    # retained: TRUE for any transfer on client pages
    (CORE, IRQ,
     "    for (h = e->Held; h != NULL; h = h->QNext) {\n        if (h == X)",
     "    if (X->Pfn != NULL) {\n        return TRUE;\n    }\n"
     "    for (h = e->Held; h != NULL; h = h->QNext) {\n        if (h == X)",
     ("a fatal error, on the line",
      "a fatal error, polled")),
    # retained: the table without the member
    (CORE, IRQ,
     ("    EhciRetained,\n",
      "    int r;\n\n    if (hcc == 0xFFFFFFFF) {"),
     ("    NULL,\n",
      "    int r;\n\n    if (hcc == 0xFFFFFFFF || Hc->Ops->Retained == EhciRetained) {"),
     ("a fatal error, on the line, the halt never seen",
      "the doorbell not answered at a cancel, the halt seen")),
    # irq: all ones not marked removed
    (CORE, IRQ,
     "        Hc->Removed = 1;\n        Hc->DmaKept = 1;\n"
     "        UsbLog(LOG_ERR, \"ehci: controller gone (status %08x)\\n\", sts);",
     "        Hc->DmaKept = 1;\n        UsbLog(LOG_ERR, \"ehci: controller gone (status %08x)\\n\", sts);",
     ("all ones, on the line",
      "all ones, polled")),
    # irq: the handler claims all ones
    (CORE, IRQ,
     "    if (sts == 0xFFFFFFFF) {\n        return FALSE;\n    }\n    sts &= e->IrqEnable;",
     "    sts &= e->IrqEnable;",
     "all ones, on the line"),
    # cancel: QhKeep holding every busy transfer
    (CORE, IRQ,
     "            if (x->Busy && x->Pfn != NULL) {",
     "            if (x->Busy) {",
     ("the doorbell not answered at a cancel, the halt seen",
      "the doorbell not answered at a cancel, the halt never seen")),
    # tt: a stall reported (queue)
    (CORE, CONTRACT,
     "            if (status != USB_ERR_STALL) {\n                UsbTtClearReport(q->Pipe);",
     "            {\n                UsbTtClearReport(q->Pipe);",
     "EHCI split queue TT hold"),
    # tt: the queue's halt not reported
    (CORE, CONTRACT,
     "            if (status != USB_ERR_STALL) {\n                UsbTtClearReport(q->Pipe);",
     "            if (q == NULL) {\n                UsbTtClearReport(q->Pipe);",
     "EHCI split queue TT hold"),
    # tt: the cancel's report removed
    (CORE, CONTRACT,
     "    if (Pipe->Cur != NULL) {\n        UsbTtClearReport(Pipe);\n    }",
     "    (void)Pipe;",
     "EHCI split queue TT hold"),
    # chip: the SMBus revisions: 3Bh alone
    (CORE, CHIP,
     "(rev >= 0x10 && rev <= 0x1F) || rev == 0x3A || rev == 0x3B",
     "rev == 0x3B",
     ("SB700 1002:4396, SMBus revision 3Ah",
      "SB700 1002:4396, SMBus revision 10h",
      "SB700 1002:4396, SMBus revision 1Fh")),
    # chip: the SMBus revisions: 10h to 1Fh left out
    (CORE, CHIP,
     "(rev >= 0x10 && rev <= 0x1F) || rev == 0x3A || rev == 0x3B",
     "rev == 0x3A || rev == 0x3B",
     ("SB700 1002:4396, SMBus revision 10h",
      "SB700 1002:4396, SMBus revision 1Fh")),
    # chip: the SMBus revisions: 10h to 20h
    (CORE, CHIP,
     "(rev >= 0x10 && rev <= 0x1F) || rev == 0x3A || rev == 0x3B",
     "(rev >= 0x10 && rev <= 0x20) || rev == 0x3A || rev == 0x3B",
     "SB700 1002:4396, SMBus revision 20h"),
    # chip: the SMBus revisions: 0Fh to 1Fh
    (CORE, CHIP,
     "(rev >= 0x10 && rev <= 0x1F) || rev == 0x3A || rev == 0x3B",
     "(rev >= 0x0F && rev <= 0x1F) || rev == 0x3A || rev == 0x3B",
     "SB700 1002:4396, SMBus revision 0Fh"),
    # chip: the SMBus revisions: 30h to 3Fh whole
    (CORE, CHIP,
     "(rev >= 0x10 && rev <= 0x1F) || rev == 0x3A || rev == 0x3B",
     "(rev >= 0x10 && rev <= 0x1F) || (rev >= 0x30 && rev <= 0x3F)",
     ("SB700 1002:4396, SMBus revision 39h",
      "SB700 1002:4396, SMBus revision 3Ch",
      "SB700 1002:4396, SMBus revision 30h")),
    # chip: the SMBus revisions: 3Ah to 3Ch
    (CORE, CHIP,
     "(rev >= 0x10 && rev <= 0x1F) || rev == 0x3A || rev == 0x3B",
     "(rev >= 0x10 && rev <= 0x1F) || (rev >= 0x3A && rev <= 0x3C)",
     "SB700 1002:4396, SMBus revision 3Ch"),
    # chip: the SMBus revisions: 39h to 3Bh
    (CORE, CHIP,
     "(rev >= 0x10 && rev <= 0x1F) || rev == 0x3A || rev == 0x3B",
     "(rev >= 0x10 && rev <= 0x1F) || (rev >= 0x39 && rev <= 0x3B)",
     "SB700 1002:4396, SMBus revision 39h"),
    # doorbell: written after the host's halt
    (CORE, CONTRACT,
     "    if (e->HostHalt || e->CoreHalt || e->Suspending) {",
     "    if (e->CoreHalt || e->Suspending) {",
     "doorbell"),
    # fence: a removed controller's interrupt pipe proven free
    (CORE, IRQ,
     ("    if (q->Periodic && !e->Hc->Removed) {",
      "        return (BOOLEAN)!e->Hc->Removed;"),
     ("    if (q->Periodic) {",
      "        return TRUE;"),
     "a controller marked removed, a transfer on client pages on an interrupt pipe, fenced"),
    # doorbell: its turn not counted, the halt not waiting for its write
    (CORE, IRQ,
     ("    (void)RdcuSvcAtomicAdd(&e->CtlWriters, 1);\n"
      "    if (e->HostHalt || e->CoreHalt || e->Suspending) {",
      "        suspending = (BOOLEAN)(e->Suspending != 0);\n"
      "        (void)RdcuSvcAtomicAdd(&e->CtlWriters, -1);",
      "| CMD_IAAD);\n    (void)RdcuSvcAtomicAdd(&e->CtlWriters, -1);"),
     ("    (void)e->CtlWriters;\n    if (e->HostHalt || e->CoreHalt || e->Suspending) {",
      "        suspending = (BOOLEAN)(e->Suspending != 0);\n        (void)e->CtlWriters;",
      "| CMD_IAAD);\n    (void)e->CtlWriters;"),
     "halted at the host's request between the doorbell's read and write of USBCMD"),
)


if __name__ == "__main__":
    raise SystemExit(seam_mutations.main("ehcia", (CHIP, IRQ, CONTRACT), MUTATIONS))
