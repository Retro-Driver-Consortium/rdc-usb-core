#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
"""Altered copies for private isochronous rings of up to 1,024 packets.

Each copy must build and fail its named check on both host compilers. An
argument runs only the copies whose name contains it. The runner is the
packet alignment suite's.
"""

import importlib.util
from pathlib import Path
import sys

SPEC = importlib.util.spec_from_file_location(
    "packetalign", Path(__file__).with_name("test-xhci-packetalign-mutations.py"))
RUNNER = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(RUNNER)

BUDGET = "test_xhci_isobudget"
WRAP = "test_xhci_isowrap"
FENCE = "test_xhci_fencestop"
ADAPT = "test_xhci_adapt"
MAP = "test_xhci_isomap"
SAME = "the direct writer leaves the copying path's ring and record"
GRANT = "exact packet grant"
MEMORY = "the grant, its ring and its whole pages"
RETRY = "one retry at most, noted, with one pool entry held"
MUTATIONS = (
    # The target, the ring and the memory.
    ("long target at every interval", BUDGET, "xhci_cfgctl.c",
     "    most = interval == 1UL ? XHCI_XFER_MAX_ISO_QUEUE_PACKETS\n"
     "                           : HCD_ISO_DEEP_PACKETS;",
     "    most = XHCI_XFER_MAX_ISO_QUEUE_PACKETS;", GRANT),
    ("old target at 125 us", BUDGET, "xhci_cfgctl.c",
     "    most = interval == 1UL ? XHCI_XFER_MAX_ISO_QUEUE_PACKETS\n"
     "                           : HCD_ISO_DEEP_PACKETS;",
     "    most = HCD_ISO_DEEP_PACKETS;", GRANT),
    ("target reached a millisecond early", BUDGET, "xhci_cfgctl.c",
     "if (hc->IsoQueueMs >= interval * (most / 8UL)) {",
     "if (hc->IsoQueueMs >= interval * (most / 8UL) / 2UL) {",
     "a provisional open computes the target without logging"),
    ("old TRB limit on the long ring", BUDGET, "xhci_cfgctl.c",
     "                         ? HCD_ISO_DEEP_TRBS : HCD_ISO_DEEP_MOST_TRBS;",
     "                         ? HCD_ISO_DEEP_TRBS : HCD_ISO_DEEP_TRBS;", GRANT),
    ("new TRB limit on every ring", BUDGET, "xhci_cfgctl.c",
     "                         ? HCD_ISO_DEEP_TRBS : HCD_ISO_DEEP_MOST_TRBS;",
     "                         ? HCD_ISO_DEEP_MOST_TRBS : HCD_ISO_DEEP_MOST_TRBS;",
     GRANT),
    ("records of the longer interval at 125 us", BUDGET, "xhci_cfgctl.c",
     "    deep->Records = target > HCD_ISO_DEEP_PACKETS ? HCD_ISO_DEEP_MOST_XFERS\n"
     "                                                  : HCD_ISO_DEEP_XFERS;",
     "    deep->Records = HCD_ISO_DEEP_XFERS;", GRANT),
    ("more records without their credits", BUDGET, "xhci_cfgctl.c",
     "        eventOverhead = deep->Records + 1UL - 2UL;",
     "        eventOverhead = HCD_ISO_DEEP_XFERS + 1UL - 2UL;",
     "exact event ledger charge"),
    ("more records on a ring of the old size", BUDGET, "xhci_cfgctl.c",
     "            deep->Trbs > HCD_ISO_DEEP_TRBS ||\n"
     "            deep->Packets > HCD_ISO_DEEP_PACKETS) {",
     "            deep->Trbs != 0) {", "exact event ledger charge"),
    ("cancel takes the old record count", FENCE, "xhci_cfgctl.c",
     "            if (count < HCD_ISO_DEEP_MOST_XFERS) {",
     "            if (count < HCD_ISO_DEEP_XFERS) {",
     "one cancel takes every marked record"),
    ("no wrap padding in the long ring", BUDGET, "xhci_rec.h",
     "(2UL * XHCI_XFER_MAX_ISO_QUEUE_PACKETS + 3UL)",
     "(2UL * XHCI_XFER_MAX_ISO_QUEUE_PACKETS + 2UL)", GRANT),
    ("no page after the ring", BUDGET, "xhci_rec.h",
     "+ (pad ? RDCU_PAGE_SIZE : 0UL);", "+ (pad ? 0UL : 0UL);", MEMORY),
    ("a page after every ring", BUDGET, "xhci_rec.h",
     "+ (pad ? RDCU_PAGE_SIZE : 0UL);", "+ (pad ? RDCU_PAGE_SIZE : RDCU_PAGE_SIZE);",
     MEMORY),
    ("no retry", BUDGET, "xhci_cfgctl.c",
     "        if (deep.Records == HCD_ISO_DEEP_XFERS) {\n            break;",
     "        if (deep.Trbs != 0) {\n            break;", RETRY),
    ("retry at the old size too", BUDGET, "xhci_cfgctl.c",
     "        if (deep.Records == HCD_ISO_DEEP_XFERS) {\n            break;",
     "        if (most == HCD_ISO_DEEP_PACKETS) {\n            break;", RETRY),
    ("retry judged by packets", BUDGET, "xhci_cfgctl.c",
     "        if (deep.Records == HCD_ISO_DEEP_XFERS) {\n            break;",
     "        if (deep.Packets <= HCD_ISO_DEEP_PACKETS) {\n            break;",
     "one refusal leads to the pipe of the smaller target"),
    ("retry noted without the quirk's page", BUDGET, "xhci_cfgctl.c",
     "                        (HcdIsoDeepBytes(deep.Trbs,\n"
     "                                         XhciQuirkOn(&hc->Hc.Quirk,\n"
     "                                                     XHCI_QK_RING_PAD)) /",
     "                        (HcdIsoDeepBytes(deep.Trbs, 0) /",
     "the note has the packets and pages given up"),
    ("retry judged by TRBs", BUDGET, "xhci_cfgctl.c",
     "        if (deep.Records == HCD_ISO_DEEP_XFERS) {\n            break;",
     "        if (deep.Trbs <= HCD_ISO_DEEP_TRBS) {\n            break;",
     "one refusal leads to the pipe of the smaller target"),
    ("retry not noted", BUDGET, "xhci_cfgctl.c",
     '        XhciLogNote(&hc->Hc, "iso.retry",',
     '        XhciLogNote(&hc->Hc, "iso.again",', RETRY),
    ("need query keeps the old ring", ADAPT, "xhci_adapt.c",
     "HcdIsoDeepBytes(HCD_ISO_DEEP_MOST_TRBS, 1)",
     "2UL * HCD_ISO_DEEP_TRBS * XHCI_TRB_BYTES",
     "event and padded transfer backing"),
    # The ring writer and the direct path.
    ("head published first", WRAP, "xhci_ring.c",
     "        writer->FirstControl = control;\n"
     "        control = control ^ XHCI_TRB_CYCLE;",
     "        writer->FirstControl = control;",
     "nothing is published"),
    ("Link cycle not turned", WRAP, "xhci_ring.c",
     "        writer->Cycle = writer->Cycle ^ 1;",
     "        writer->Cycle = writer->Cycle;", "post-wrap producer cycle"),
    ("abandoned TRBs stay valid", WRAP, "xhci_ring.c",
     "        if (n != 0) {               /* the head never became valid */",
     "        if (n > writer->Count) {",
     "the controller stops at the shorter group's end"),
    ("abandoned Link stays turned", WRAP, "xhci_ring.c",
     "            ring->Base[index].Control ^= XHCI_TRB_CYCLE;\n"
     "            index = 0;",
     "            index = 0;", "the producer and the Link are where they were"),
    ("refused build not abandoned", WRAP, "xhci_xfer.c",
     "            XhciRingWriteAbort(&writer);\n", "",
     "the TRBs already written are not owned by the controller"),
    ("room checked without the padding", WRAP, "xhci_xfer.c",
     "    if (!XhciRingHasRoom(ring, total + wrap.Count)) {",
     "    if (!XhciRingHasRoom(ring, total)) {", SAME),
    ("padding placed one packet late", WRAP, "xhci_xfer.c",
     "        if (wrap.Count != 0 && count == wrap.Before) {",
     "        if (wrap.Count != 0 && count == wrap.Before + 1UL) {", SAME),
    ("padding also where a TD just fits", WRAP, "xhci_xfer.c",
     "            count > wrap->Distance - before) {",
     "            count >= wrap->Distance - before) {", SAME),
    ("interrupts blocked on every packet", WRAP, "xhci_xfer.c",
     "        XhciXferIsoBei(i, layout->TdCount, request->BeiInterval), tdLength);",
     "        XhciXferIsoBei(i, layout->TdCount + 1UL, request->BeiInterval), tdLength);",
     "the request's last packet interrupts"),
    ("second run at the first's address", WRAP, "xhci_xfer.c",
     "    copy->Fragment1AddressLo = slot->SecondPA;",
     "    copy->Fragment1AddressLo = slot->FirstPA;", "the second run has its own address and length"),
    ("one run whatever the slot says", MAP, "xhci_xferio.c",
     "            entry->FirstLength = (USHORT)first;",
     "            entry->FirstLength = (USHORT)len;",
     "publish 510 split packets using 1020 TRBs"),
    ("completion keeps the engine's status", FENCE, "xhci_xferio.c",
     "            entry->Status = s;",
     "            entry->Status = entry->Status;", "the slot has the reported status, a short being a success"),
    # Setting zero.
    ("a pool pipe reports one packet fewer", BUDGET, "xhci_cfgctl.c",
     "        pipe->IsoMaxPackets = XHCI_XFER_MAX_ISO_PACKETS;",
     "        pipe->IsoMaxPackets = XHCI_XFER_MAX_ISO_PACKETS - 1UL;",
     "the trace of the tree before"),
    ("setting-zero answers lose their bytes", FENCE, "xhci_xfer.h",
     "        iso->Packet[index].LengthTransferred = bytes;",
     "        iso->Packet[index].LengthTransferred = 0;",
     "the trace of the tree before"),
)

if __name__ == "__main__":
    ONLY = sys.argv[1:]
    raise SystemExit(RUNNER.main(tuple(
        case for case in MUTATIONS
        if not ONLY or any(word in case[0] for word in ONLY))))
