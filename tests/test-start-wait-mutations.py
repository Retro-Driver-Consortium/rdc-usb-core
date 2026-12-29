#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
"""Check altered copies of the shared start wait with the host-suite runner."""

import argparse
import re
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]
WAIT = "src/include/usbhsvc.h"
FRONT = "src/common/rdcufront.c"
EHCI = "src/ehci/hcehci.c"
POLL_BOUND = "fixed shared poll reaches its count bound"
MUTATIONS = (
    (EHCI, "test_ehci_ct", "qualified BIOS handoff probe parks within the stall segment",
     "                        if (probe_stalls == 2)\n"
     "                            HsSleepB(hc, 1, return HsAbandon(hc));\n",
     ""),
    (EHCI, "test_ehci_ct", "fixed BIOS handoff preserves cancellation on its final look",
     "                    if (RdcuSvcWaitCancelled(hc->Host) != RDCU_CANCEL_NONE)\n"
     "                        return HsAbandon(hc);\n"
     "                    cap = HsPciRead(hc, off, 4);",
     "                    if (bound.Left == 0 && bound.ProbeLeft == 0 &&\n"
     '                        HsWaitBoundSpent(&bound, OsTimeMs(), probe_stalls, "ehci.bios.poll.cap") == HS_WAIT_SPENT)\n'
     "                        break;\n"
     "                    if (RdcuSvcWaitCancelled(hc->Host) != RDCU_CANCEL_NONE)\n"
     "                        return HsAbandon(hc);\n"
     "                    cap = HsPciRead(hc, off, 4);"),
    (WAIT, "test_ehci_ct", POLL_BOUND,
     "        if (--bound->Left != 0)", "        if (bound->Left != 0)"),
    (WAIT, "test_ehci_ct", POLL_BOUND,
     "0xFFFFFFFFUL : polls * 4UL + 64UL;",
     "0xFFFFFFFFUL : polls * 8UL + 128UL;"),
    (WAIT, "test_ehci_ct", "coarse poll reaches its elapsed deadline",
     "        bound->Left = bound->Limit;\n        bound->ProbeLeft = 0;",
     "        bound->ProbeLeft = 0;"),
    (WAIT, "test_ehci_ct", POLL_BOUND,
     "        bound->ProbeLeft = 16000UL / (50UL * probe_stalls);",
     "        bound->ProbeLeft = 0;"),
    (WAIT, "test_ehci_ct",
     ("shared poll accepts a match on its final look",
      "shared poll preserves CANCELLED on its final look",
      "shared poll preserves GONE on its final look"),
     "    for (;;) {\n        if (RdcuSvcWaitCancelled(host) != RDCU_CANCEL_NONE)",
     "    for (;;) {\n"
     "        if (bound.Left == 0 && bound.ProbeLeft == 0 &&\n"
     '            HsWaitBoundSpent(&bound, OsTimeMs(), probe_stalls, "start.reg.poll.cap") == HS_WAIT_SPENT)\n'
     "            return RDCU_E_TIMEOUT;\n"
     "        if (RdcuSvcWaitCancelled(host) != RDCU_CANCEL_NONE)"),
    ("src/ehci/hcehci.c", "test_ehci_ct", "fixed cleanup halt reaches its count bound",
     "        if (stalls == 0) {",
     "        if (stalls == 0 && TimeoutMs == 0) {"),
    (WAIT, "test_ehci_ct", "qualified shared probe parks within the stall segment",
     "        if (count == HS_WAIT_PROBE && probe_stalls == 1)",
     "        if (count == HS_WAIT_PROBE)"),
    ("src/ehci/hcehci.c", "test_ehci_ct", "fixed BIOS handoff reaches its count bound",
     '                    count = HsWaitBoundSpent(&bound, now, probe_stalls, "ehci.bios.poll.cap");',
     "                    count = HS_WAIT_PACE;"),
    ("src/common/rdcuctl.c", "test_ehci_ct", "EHCI rejects a short start before waiting",
     "Start == NULL || Start->Size < sizeof(RDCU_START) || Start->Settings == NULL",
     "Start == NULL || Start->Settings == NULL"),
    ("src/common/rdcuctl.c", "test_ohci_ct", "OHCI rejects a short start before waiting",
     "Start == NULL || Start->Size < sizeof(RDCU_START) || Start->Settings == NULL",
     "Start == NULL || Start->Settings == NULL"),
    ("src/common/rdcuctl.c", "test_uhci_ct", "UHCI rejects a short start before waiting",
     "Start == NULL || Start->Size < sizeof(RDCU_START) || Start->Settings == NULL",
     "Start == NULL || Start->Settings == NULL"),
    ("src/common/rdcuctl.c", "test_ohci_ct",
     "OHCI Windows handoff uses the bounded stall before sleeping",
     "    Hc->StartPollStallUs = HsStartPollStallUs(Start->Caps);",
     "    Hc->StartPollStallUs = 0;"),
    ("src/common/rdcuctl.c", "test_ehci_ct", "EHCI fast Windows start avoids parking",
     "    Hc->StartPollStallUs = HsStartPollStallUs(Start->Caps);",
     "    Hc->StartPollStallUs = 0;"),
    (WAIT, "test_ehci_ct", "partial stall budget parks after four polls",
     "            stall_us = stall_us > HS_POLL_STEP_US ? stall_us - HS_POLL_STEP_US : 0;",
     "            stall_us -= HS_POLL_STEP_US;"),
    ("tests/host/test_xhci_fwhalt.c", "test_xhci_fwhalt",
     "WDM sleep waits for the guarded clock advance",
     "        end = startClock + ((need + WDM_CLOCK_STEP_MS - 1) / WDM_CLOCK_STEP_MS) * WDM_CLOCK_STEP_MS;\n"
     "        end += sleepDispatchMs;",
     "        end = nowMs + need + sleepDispatchMs;"),
    ("tests/host/fakehost.c", "test_xhci_adapt",
     "WDM orderly stop preserves the halt sleeps",
     "    return host->Cancel != RDCU_CANCEL_NONE &&\n"
     "           (!host->StopWaits || host->Cancel == RDCU_CANCEL_GONE);",
     "    return host->Cancel != RDCU_CANCEL_NONE;"),
    ("tests/host/fakehost.c", "test_ehci_ct",
     "EHCI slow Windows start parks after the stall budget",
     "        done = guard ? RdcuSvcClockMs() - start : done + 1;",
     "        (void)start;\n        done++;"),
    (WAIT, "test_ehci_ct", "EHCI fast Windows start avoids parking",
     "        if (stall_us != 0) {",
     "        if (stall_us != 0 && timeout_ms == 0) {"),
    (WAIT, "test_ehci_ct", "EHCI qualified register wait still parks",
     "    return (caps & RDCU_CAP_SEGMENT_BOUNDED) ? 0 : HS_START_POLL_STALL_US;",
     "    (void)caps;\n    return HS_START_POLL_STALL_US;"),
    (WAIT, "test_ohci_ct", "OHCI Windows handoff uses the bounded stall before sleeping",
     "        if (stall_us != 0) {",
     "        if (stall_us != 0 && timeout_ms == 0) {"),
    (WAIT, "test_xhci_fwhalt", "WDM xHCI handoff and halt settle without a sleep",
     "        if (stall_us != 0) {",
     "        if (stall_us != 0 && timeout_ms == 0) {"),
    (WAIT, "test_hsvc", "late wake crosses deadline and clock wrap without stalls",
     "        if (HsSeenMs(&seen, now, timeout_ms) >= timeout_ms)",
     "        if (HsSeenMs(&seen, now, timeout_ms) >= timeout_ms + 10)"),
    (WAIT, "test_hsvc", "wait lasts the full timeout on an exact clock",
     "        if (HsSeenMs(&seen, now, timeout_ms) >= timeout_ms)",
     "        if (HsSeenMs(&seen, now, timeout_ms) + 1 >= timeout_ms)"),
    (WAIT, "test_hsvc", "a later match needs a sleep",
     "        if (HsCancelled(RdcuSvcSleep(host, 1)))",
     "        RdcuSvcStall(1000);\n        if (host == RDCU_NULL)"),
    (WAIT, "test_hsvc", "cancelled sleep abandons without parking",
     "        if (HsCancelled(RdcuSvcSleep(host, 1)))\n            return HsAbandonOn(host);",
     "        if (HsCancelled(RdcuSvcSleep(host, 1)))\n            return RDCU_E_TIMEOUT;"),
    ("tests/host/fakehost.c", "test_hsvc", "fresh DMA counts one slot visit and one update",
     "    FhRecordStartWork(0, (RDCU_U32)(i + (i < FH_DMA_MAX)));",
     "    FhRecordStartWork(0, 0);"),
    (FRONT, "test_front", "front passes DMA query to owning core",
     "    if (core->CtlDmaNeed != RDCU_NULL)",
     "    if (core->CtlDmaNeed != RDCU_NULL && core->Class == RDCU_PCI_CLASS_XHCI)"),
)


MUTATIONS += (
    (EHCI, "test_ehci_ct", "coarse cleanup halt waits through its elapsed deadline",
     "        e->ClockResolutionMs = start->ClockResolutionMs;",
     "        (void)start->ClockResolutionMs;"),
    (EHCI, "test_ehci_ct", "EHCI halts before clearing BME on enable refusal",
     "        if (e->HandoffResult == USB_OK) {\n"
     "            /* The host still supplies exclusion until this start returns. */",
     "        if (e->BmeOn) {\n"
     "            EhciBusMaster(hc, FALSE);\n"
     "            e->BmeOn = 0;\n"
     "        }\n"
     "        if (e->HandoffResult == USB_OK) {\n"
     "            /* The host still supplies exclusion until this start returns. */"),
    (EHCI, "test_ehci_ct", "start wait parks",
     "    r = WaitOpSleep(e, EOP_USBCMD, CMD_HCRESET, 0, EHCI_START_RESET_MS);",
     "    r = WaitOp(e, EOP_USBCMD, CMD_HCRESET, 0, EHCI_START_RESET_MS) ? USB_OK : USB_ERR_IO;"),
    (EHCI, "test_ehci_ct", "start wait elapsed bound",
     "    r = WaitOpSleep(e, EOP_USBCMD, CMD_HCRESET, 0, EHCI_START_RESET_MS);",
     "    r = WaitOpSleep(e, EOP_USBCMD, CMD_HCRESET, 0, EHCI_START_RESET_MS - 1);"),
    (EHCI, "test_ehci_ct", "start wait elapsed bound",
     "    r = WaitOpSleep(e, EOP_USBCMD, CMD_HCRESET, 0, EHCI_START_RESET_MS);",
     "    r = WaitOpSleep(e, EOP_USBCMD, CMD_HCRESET, 0, EHCI_START_RESET_MS + 1);"),
    (EHCI, "test_ehci_ct", "failed start cleanup retains the stall bound",
     "    } else if (EhciHalt(e, FALSE) == USB_OK) {",
     "    } else if (EhciHalt(e, TRUE) == USB_OK) {"),
    (EHCI, "test_ehci_ct", "start poll returns the cancel word",
     "        UsbLog(LOG_ERR, \"ehci: reset failed\\n\");\n"
     "        return r == RDCU_E_TIMEOUT ? USB_ERR_IO : r;",
     "        UsbLog(LOG_ERR, \"ehci: reset failed\\n\");\n"
     "        return r == RDCU_E_TIMEOUT || r == RDCU_E_CANCELLED ? USB_ERR_IO : r;"),
    (EHCI, "test_ehci_ct", "handoff timeout still starts",
     "                if (cap & (1UL << 16)) {",
     "                if (cap & (1UL << 16)) {\n                    if (guard == 1) return USB_ERR_IO;"),
    (EHCI, "test_ehci_ct", "base counts the four DMA runs",
     "    need->Base = EHCI_DMA_BASE;",
     "    need->Base = EHCI_DMA_BASE + 1;"),
    (EHCI, "test_ehci_ct", "cancelled stop stalls then keeps the owner",
     "        Hc->DmaKept = 1;\n        UsbLog(LOG_ERR, \"ehci: did not halt at the stop",
     "        Hc->DmaKept = 0;\n        UsbLog(LOG_ERR, \"ehci: did not halt at the stop"),
)


# xHCI start waits and DMA publication.
MUTATIONS += (
    ("src/xhci/xhci_init.c", "test_xhci_fwhalt",
     "xHCI unqualified start clears in one pass without extra sleeps",
     "                              startWait && ext->SegmentCommonZero)) {",
     "                              startWait)) {"),
    ("src/xhci/xhci_init.c", "test_xhci_fwhalt",
     "xHCI cancelled reset sleep still protects the register access floor",
     "            RdcuSvcStall(1000);\n            xhciInitDelayEvidence(evidence, 1000);",
     "            xhciInitDelayEvidence(evidence, 0);"),
    ("src/xhci/xhci_adapt.c", "test_xhci_adapt",
     "xHCI DMA sizing skips MMIO during retained sleep",
     "        (obj->Mapped && obj->Started && !obj->Suspended &&",
     "        (obj->Mapped && obj->Started &&"),
    ("src/xhci/xhci_adapt.c", "test_xhci_adapt",
     "xHCI DMA sizing skips MMIO after stop",
     "        (obj->Mapped && obj->Started && !obj->Suspended &&",
     "        (obj->Mapped && !obj->Suspended &&"),
    ("src/xhci/xhci_init.c", "test_xhci_fwhalt",
     "xHCI busy start wait parks with a late wake",
     "    if (startWait) {\n        XHCI_START_POLL poll;",
     "    if (startWait && ext->InitBelowPassive) {\n        XHCI_START_POLL poll;"),
    ("src/xhci/xhci_init.c", "test_xhci_fwhalt",
     "xHCI start sleeps through the post-HCRST floor",
     "    if (startWait) {\n        if (!xhciStartSleep(ext, XHCI_RESET_FLOOR_MS))",
     "    if (startWait && ext->InitBelowPassive) {\n"
     "        if (!xhciStartSleep(ext, XHCI_RESET_FLOOR_MS))"),
    ("src/xhci/xhci_adapt.c", "test_xhci_adapt",
     "xHCI DMA sizing after start reflects the mapped controller",
     "    need->Exact = obj->Started != 0;",
     "    need->Exact = RDCU_FALSE;"),
    ("src/xhci/xhci_init.c", "test_xhci_fwhalt",
     "xHCI start clears the common block in bounded pieces",
     "        if (startWait && piece > RDCU_ZERO_PIECE_PAGES * XHCI_PAGE_SIZE) {",
     "        if (startWait && piece == 0) {"),
    ("src/xhci/xhci_init.c", "test_xhci_fwhalt",
     "xHCI prezeroed fresh common block needs no zeroing parks",
     "    if (!(startWait && freshZeroed) &&",
     "    if (!(startWait && freshZeroed && ext->InitBelowPassive) &&"),
    ("src/xhci/xhci_init.c", "test_xhci_fwhalt",
     "xHCI start waits use the full bound on an exact clock",
     "                             1, 1, timeoutMs, ext->StartPollStallUs);",
     "                             1, 1, timeoutMs - 1, ext->StartPollStallUs);"),
    ("src/xhci/xhci_init.c", "test_xhci_fwhalt",
     "xHCI start waits use the full bound on an exact clock",
     "                             1, 1, timeoutMs, ext->StartPollStallUs);",
     "                             1, 1, timeoutMs + 1, ext->StartPollStallUs);"),
    ("src/xhci/xhci_init.c", "test_xhci_fwhalt",
     "xHCI cancelled start abandons its register wait",
     "            ext->InitStartCancel = status;",
     "            ext->InitStartCancel = RDCU_OK;"),
    ("src/xhci/xhci_init.c", "test_xhci_fwhalt",
     "xHCI legacy handoff timeout still reaches reset",
     '            XhciLogNote(ext, "handoff.bios.held", dw0);',
     '            XhciLogNote(ext, "handoff.bios.held", dw0);\n'
     '            return XHCI_CAPS_NOT_DECODING;'),
    ("src/xhci/xhci_init.c", "test_xhci_adapt",
     "cancelled halt spends the rounded forty milliseconds and keeps DMA",
     "    halted = XhciWaitForBits(ext,\n"
     "                             ext->HcInfo.OperationalOffset + XHCI_OP_USBSTS,\n"
     "                             XHCI_USBSTS_HCH, XHCI_USBSTS_HCH,\n"
     "                             XHCI_HALT_TIMEOUT_MS, &usbsts);",
     "    halted = xhciInitWait(ext, NULL,\n"
     "                          ext->HcInfo.OperationalOffset + XHCI_OP_USBSTS,\n"
     "                          XHCI_USBSTS_HCH, XHCI_USBSTS_HCH,\n"
     "                          XHCI_HALT_TIMEOUT_MS, &usbsts, 0, 1);"),
    ("src/xhci/xhci_staging.c", "test_xhci_dmakeep",
     "the notice names the host's handle",
     "    RdcuSvcDmaKeep((RDCU_HOST *)hc->Host);",
     "    (void)hc;"),
)


# UHCI start and stop.
MUTATIONS += (
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "UHCI fast Windows HCRESET avoids a sleep",
     "                        UHCI_RESET_WAIT_MS, Hc->StartPollStallUs);",
     "                        UHCI_RESET_WAIT_MS, 0);"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "UHCI qualified HCRESET parks on the first unsettled read",
     "                        UHCI_RESET_WAIT_MS, Hc->StartPollStallUs);",
     "                        UHCI_RESET_WAIT_MS, HS_START_POLL_STALL_US);"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "UHCI reset polls park and the three fixed sleeps keep their places",
     "    poll = HsPollRegOn(Hc->Host, UhciReadPollReg, u, UR_USBCMD, CMD_HCRESET, 0,\n"
     "                        UHCI_RESET_WAIT_MS, Hc->StartPollStallUs);",
     "    {\n"
     "        ULONG start = OsTimeMs();\n"
     "        poll = RDCU_OK;\n"
     "        while (UhciReadPollReg(u, UR_USBCMD) & CMD_HCRESET) {\n"
     "            if (OsTimeMs() - start >= UHCI_RESET_WAIT_MS) {\n"
     "                poll = RDCU_E_TIMEOUT;\n"
     "                break;\n"
     "            }\n"
     "            OsStallUs(100);\n"
     "        }\n"
     "    }"),
    ("src/uhci/hcuhci.c", "test_uhci_ct", "UHCI reset poll ends at its deadline",
     "                        UHCI_RESET_WAIT_MS, Hc->StartPollStallUs);",
     "                        UHCI_RESET_WAIT_MS + 20, Hc->StartPollStallUs);"),
    ("src/uhci/hcuhci.c", "test_uhci_ct", "UHCI reset poll ends at its deadline",
     "                        UHCI_RESET_WAIT_MS, Hc->StartPollStallUs);",
     "                        UHCI_RESET_WAIT_MS - 20, Hc->StartPollStallUs);"),
    ("src/uhci/hcuhci.c", "test_uhci_ct", "UHCI reset obeys the cancel word",
     "        return (int)poll;", "        return USB_ERR_IO;"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "UHCI cleanup uses the bounded stop stalls without parking",
     "                OsStallUs(100);\n            }\n            if (!seen)",
     "                (void)HsSleep(Hc, 1);\n            }\n            if (!seen)"),
    ("src/common/rdcuctl.c", "test_uhci_ct", "UHCI retention reaches the DMA owner",
     "        RdcuSvcDmaKeep(Hc->Host);", "        (void)Hc;"),
    ("src/uhci/hcuhci.c", "test_uhci_ct", "UHCI publishes its class DMA sizes before mapping",
     "    need->Base = UHCI_DMA_BASE_PAGES;", "    need->Base = UHCI_DMA_BASE_PAGES - 1;"),
)

OHCI = "src/ohci/hcohci.c"
OHCI_RESET_REGION = (
    "    /* PCI configuration may wait. Prove that the firmware's schedule\n"
    "       cannot run before re-enabling bus mastering ahead of HCR. */\n"
    "    ctl = Rd(o, OR_CONTROL);\n"
    "    if ((ctl & CTL_HCFS_MASK) != CTL_HCFS_RESET) {\n"
    "        Wr(o, OR_CONTROL, CTL_HCFS_RESET);\n"
    "        ctl = Rd(o, OR_CONTROL);\n"
    "        if (ctl == 0xFFFFFFFFUL)\n"
    "            return USB_ERR_NODEV;\n"
    "        if ((ctl & CTL_HCFS_MASK) != CTL_HCFS_RESET)\n"
    "            return USB_ERR_IO;\n"
    "    }\n"
    "    if (RdcuSvcWaitCancelled(Hc->Host) != RDCU_CANCEL_NONE)\n"
    "        return HsAbandon(Hc);\n"
    "    OhciBusMaster(Hc, TRUE);\n"
    "    o->BmeOn = 1;\n"
    "    if (RdcuSvcWaitCancelled(Hc->Host) != RDCU_CANCEL_NONE)\n"
    "        return HsAbandon(Hc);\n"
    "\n"
    "    /* OpenHCI 1.0a, section 5.1.1.4: HCR normally clears within 10 us.\n"
    "       Once it clears, only MMIO is allowed until USBOPERATIONAL. */\n"
    "#define OHCI_HCR_STALL_US 10UL\n"
    "#define OHCI_HCR_WAIT_US  RDCU_START_SEG_STALL_US\n"
    "    Wr(o, OR_CMDSTATUS, CS_HCR);\n"
    "    for (i = 0;; i += OHCI_HCR_STALL_US) {\n"
    "        if (RdcuSvcWaitCancelled(Hc->Host) != RDCU_CANCEL_NONE)\n"
    "            return HsAbandon(Hc);\n"
    "        if (!(Rd(o, OR_CMDSTATUS) & CS_HCR))\n"
    "            break;\n"
    "        if (i >= OHCI_HCR_WAIT_US) {\n"
    "            UsbLog(LOG_ERR, \"ohci: reset failed\\n\");\n"
    "            return USB_ERR_IO;\n"
    "        }\n"
    "        OsStallUs(OHCI_HCR_STALL_US);\n"
    "    }\n"
    "\n"
)
MUTATIONS += (
    (OHCI, "test_ohci_ct", "OHCI DMA sizing skips MMIO during retained sleep",
     "    if (hc->Removed || (mapped && hc->Running && !hc->Sleeping &&",
     "    if (hc->Removed || (mapped && hc->Running &&"),
    (OHCI, "test_ohci_ct", "OHCI DMA sizing skips MMIO after stop",
     "    if (hc->Removed || (mapped && hc->Running && !hc->Sleeping &&",
     "    if (hc->Removed || (mapped && !hc->Sleeping &&"),
    (OHCI, "test_ohci_ct", "OHCI HCR poll never parks",
     "        OsStallUs(OHCI_HCR_STALL_US);",
     "        wait = HsPollReg(Hc, OhciPollRead, o, OR_CMDSTATUS, CS_HCR, 0, 1);\n"
     "        if (wait != RDCU_OK) return USB_ERR_IO;"),
    (OHCI, "test_ohci_ct",
     "OHCI HCR allocations precede reset and its operational window is register only",
     "    if (OhciMakeSchedule(o) != USB_OK)\n"
     "        return USB_ERR_NOMEM;\n\n" + OHCI_RESET_REGION,
     OHCI_RESET_REGION + "    if (OhciMakeSchedule(o) != USB_OK)\n"
     "        return USB_ERR_NOMEM;\n\n"),
    (OHCI, "test_ohci_ct", "OHCI firmware request reaches its declared deadline",
     "                           OHCI_FIRMWARE_WAIT_MS, Hc->StartPollStallUs);",
     "                           OHCI_FIRMWARE_WAIT_MS + 20, Hc->StartPollStallUs);"),
    (OHCI, "test_ohci_ct", "OHCI SMM handoff reaches its declared deadline",
     "                           OHCI_SMM_WAIT_MS, Hc->StartPollStallUs);",
     "                           OHCI_SMM_WAIT_MS - 20, Hc->StartPollStallUs);"),
    (OHCI, "test_ohci_ct", "OHCI firmware request parks between reads",
     "        wait = HsPollRegOn(Hc->Host, OhciPollRead, o, OR_CONTROL, CTL_IR, CTL_IR,\n"
     "                           OHCI_FIRMWARE_WAIT_MS, Hc->StartPollStallUs);",
     "        for (i = 0; i < OHCI_FIRMWARE_WAIT_MS; i++)\n"
     "            OsStallUs(1000);\n"
     "        wait = RDCU_E_TIMEOUT;"),
    (OHCI, "test_ohci_ct", "OHCI firmware timeout continues",
     "        if (wait == RDCU_E_TIMEOUT) {\n            Hc->Bios.Offered = 0;",
     "        if (wait == RDCU_E_TIMEOUT) {\n"
     "            if (!Hc->Bios.Acquired) return USB_ERR_IO;\n"
     "            Hc->Bios.Offered = 0;"),
    (OHCI, "test_ohci_ct", "OHCI SMM cancel permits only cleanup writes",
     "        if (wait == RDCU_E_CANCELLED || wait == RDCU_E_GONE)\n"
     "            return (int)wait;\n"
     "        /* masked before",
     "        /* masked before"),
    (OHCI, "test_ohci_ct", "OHCI failed start masks and reads back before the halt",
     "        (void)Rd(o, OR_INTENABLE);\n        Wr(o, OR_CONTROL, CTL_HCFS_RESET);",
     "        Wr(o, OR_CONTROL, CTL_HCFS_RESET);"),
    (OHCI, "test_ohci_ct", "OHCI failed start cleanup uses the bounded stop stalls",
     "                OsStallUs(100);\n            }\n            if (ctl",
     "                (void)HsSleep(Hc, 1);\n            }\n            if (ctl"),
    ("src/common/rdcuctl.c", "test_ohci_ct",
     "OHCI failed start retention reaches the DMA owner",
     "        RdcuSvcDmaKeep(Hc->Host);", "        (void)Hc;"),
)


def check_batch(tree, mutations):
    for part in ("scripts", "src", "hostlib", "tests"):
        shutil.copytree(ROOT / part, tree / part)
    for index, (file, suite, assertion, old, new) in mutations:
        path = tree / file
        original = path.read_bytes()
        ending = b"\r\n" if b"\r\n" in original else b"\n"
        before = old.encode("ascii").replace(b"\n", ending)
        after = new.encode("ascii").replace(b"\n", ending)
        if original.count(before) != 1:
            raise SystemExit(f"{file}: expected one alteration site for {assertion}")
        path.write_bytes(original.replace(before, after, 1))
        result = subprocess.run(
            ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
             "scripts/test-usb.ps1", "-Suite", suite, "-Rebuild",
             "-Out", str(tree / f"out-{index}")],
            cwd=tree, capture_output=True, text=True, check=False,
        )
        path.write_bytes(original)
        outputs = re.findall(
            rf"((?:^   [^\n]*\n)*)^(msvc6|ow) {re.escape(suite)}: exit 1, 0 build warnings$",
            result.stdout, re.MULTILINE)
        expected = (assertion,) if isinstance(assertion, str) else assertion
        rejected = {kit for output, kit in outputs
                    if all(message in output for message in expected)}
        if (result.returncode != 1 or rejected != {"msvc6", "ow"} or
                "BUILD FAILED" in result.stdout):
            print(result.stdout + result.stderr, flush=True)
            raise SystemExit(f"{suite}: expected assertion on both kits: {assertion}")
        sys.stdout.write(f"PASS {suite}: {assertion}\n")
        sys.stdout.flush()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work", required=True, type=Path)
    parser.add_argument("--jobs", type=int, default=1)
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    mutations = list(enumerate(MUTATIONS))
    jobs = min(args.jobs, len(mutations))
    args.work.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="start-waits-", dir=args.work.resolve()) as work:
        with ThreadPoolExecutor(max_workers=jobs) as executor:
            batches = [executor.submit(check_batch, Path(work) / str(index),
                                       mutations[index::jobs])
                       for index in range(jobs)]
            for batch in batches:
                batch.result()
    print(f"start wait mutations: {len(mutations) * 2} variants, 0 failures")

if __name__ == "__main__":
    main()
