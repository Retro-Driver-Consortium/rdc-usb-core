#!/usr/bin/env python3
"""Require each altered copy to fail the EHCI case moved from the seam.

The interim seam's EHCI cases of the schedule, the zero-length packet, the
control split and the sleep, moved onto the fake host of the contract
(release 2, task 2.3-2; docs/testing/seam-cases-ehcib.md), are in
tests/host/test_ehci_ctsched.c, test_ehci_ctsplit.c and
test_ehci_ctsleep.c.
The judge, what it requires and --anchors are in tests/seam_mutations.py.
"""

import seam_mutations

CORE = "src/ehci/hcehci.c"
SCHED = "test_ehci_ctsched"
SPLIT = "test_ehci_ctsplit"
SLEEP = "test_ehci_ctsleep"
SHARED = "src/common/usbxfer.c"
CONTRACT = "test_ehci_ct"

# (file, suite, anchor, replacement, case or cases whose FAIL line must show);
# an altered copy made in two places gives its anchors and replacements as
# pairs, each anchor found once
MUTATIONS = (

    # ==== test_ehci_ctsched ====

    # ---- the tree and its endpoints (record 0021) ----
    # the tree's queue heads with S-mask 01h
    (CORE, SCHED,
     "        e->Tree[i][2] = (1UL << 30) | 0x01;",
     "        e->Tree[i][2] = (1UL << 30);",
     "intervals, high speed and behind a transaction translator"),
    # their overlays halted
    (CORE, SCHED,
     "        e->Tree[i][6] = TOK_HALTED;",
     "        e->Tree[i][6] = 0;",
     "intervals, high speed and behind a transaction translator"),
    # each frame list entry its leaf
    (CORE, SCHED,
     "        e->Frames[i] = e->TreePhys[UsbSchedLeaf(i)] | LINK_QH;",
     "        e->Frames[i] = e->TreePhys[UsbSchedLeaf(i & 15)] | LINK_QH;",
     "intervals, high speed and behind a transaction translator"),
    # the transactions a microframe from wMaxPacketSize
    (CORE, SCHED,
     "caps = (caps & ~(3UL << 30)) | ((ULONG)p->Mult << 30);",
     "caps = (caps & ~(3UL << 30)) | (1UL << 30);",
     "high-bandwidth endpoints"),
    # each endpoint the S-mask of its placement
    (CORE, SCHED,
     "        caps |= q->Smask;",
     "        caps |= q->Smask ? 0x01 : 0;",
     ("intervals, high speed and behind a transaction translator", "high-bandwidth endpoints",
      "eight endpoints of 8 microframes, four of 4")),
    # a queue head linked again under its own node
    (CORE, SCHED,
     "        ULONG *link = e->Tree[q->Node];\n        EQH **pp = &e->TreeFirst[q->Node];\n        while (*pp != NULL && QhOrder",
     "        ULONG *link = e->Tree[q->Pipe->Opened ? (q->Node = 0) : q->Node];\n        EQH **pp = &e->TreeFirst[q->Node];\n        while (*pp != NULL && QhOrder",
     "a cancel, a reset and closes"),
    # the QHs after a closed one kept in the chain
    (CORE, SCHED,
     "            link[0] = q->Qh[0];\n            *pp = q->NodeNext;",
     "            link[0] = e->Tree[0][0];\n            *pp = q->NodeNext;",
     "a cancel, a reset and closes"),
    # an iTD in front of the leaf, the tree behind it
    (CORE, SCHED,
     "    t[0] = e->Frames[fi];",
     "    t[0] = LINK_T;",
     "an iTD in front of a leaf"),
    # and the leaf in its place again
    (CORE, SCHED,
     "        e->Frames[fi] = t[0];",
     "        e->Frames[fi] = e->TreePhys[0] | LINK_QH;",
     "an iTD in front of a leaf"),

    # ---- the budgets (records 0022 and 0046) ----
    # the multiplier in a high-speed interrupt endpoint's weight
    (CORE, SCHED,
     "TRUE) * ((Pipe->Mult > 1) ? Pipe->Mult : 1);",
     "TRUE);",
     "the microframe's budget"),
    # and in an isochronous one's
    (CORE, SCHED,
     "EHCI_HOST_DELAY_NS, TRUE) * (Pipe->Mult ? Pipe->Mult : 1);",
     "EHCI_HOST_DELAY_NS, TRUE);",
     "high-speed isochronous"),
    # a hub's status endpoint placed over the budget
    (CORE, SCHED,
     "                r = UsbSchedPlace(e->Load, 8, per, 0xFF, q->Weight, USB_SCHED_NO_LIMIT, &q->Node, &q->Smask);",
     "                r = USB_ERR_NOBW;",
     "the microframe's budget"),
    # the refusal and the overcommit logged
    (CORE, SCHED,
     "        if (r == USB_ERR_NOBW || forced) {\n            UsbSchedLogNoBw(Pipe, forced);",
     "        if (r == USB_ERR_NOBW && forced) {\n            UsbSchedLogNoBw(Pipe, forced);",
     ("the microframe's budget", "a translator's budget")),
    # the charge given back at the close
    (CORE, SCHED,
     "            UsbSchedFree(e->Load, 8, q->Node, q->Smask, q->Weight);",
     "            UsbSchedFree(e->Load, 8, q->Node, q->Smask, q->Weight / 2);",
     ("a cancel, a reset and closes", "the microframe's budget")),
    # the C-mask of the placement
    (CORE, SCHED,
     "            caps |= (ULONG)q->Split.Cmask << 8;",
     "            caps |= 0x1CUL << 8;",
     ("intervals, high speed and behind a transaction translator", "a translator's budget")),
    # one budget a hub
    (CORE, SCHED,
     "        if (t->Hub == Hub && t->Port == Port) {",
     "        if (Hub != NULL && t->Port == Port) {",
     "a second translator"),
    # one a port on a hub with a translator per port
    (CORE, SCHED,
     "        if (t->Hub == Hub && t->Port == Port) {",
     "        if (t->Hub == Hub && (t->Port == Port || Hub != NULL)) {",
     "a translator per port"),
    (CORE, SCHED,
     "    return (UCHAR)(d->TtHub->HubMtt ? d->TtPort : 0);",
     "    return (UCHAR)(d->TtPort);",
     "one translator for the hub (HubMtt 0)"),
    (CORE, SCHED,
     "    return (UCHAR)(d->TtHub->HubMtt ? d->TtPort : 0);",
     "    return (UCHAR)(d->TtHub->HubMtt ? 0 : 0);",
     ("a translator per port", "a translator per port: a full-speed hub on port 3")),
    # a new budget's port noted at an interrupt pipe's open, and at an
    # isochronous one's
    (CORE, SCHED,
     "                tt->Hub = Pipe->Dev->TtHub;\n                tt->Port = TtKey(Pipe->Dev);\n",
     "                tt->Hub = Pipe->Dev->TtHub;\n",
     "a translator per port"),
    (CORE, SCHED,
     "            tt->Hub = Pipe->Dev->TtHub;\n            tt->Port = TtKey(Pipe->Dev);\n        }\n        r = (tt",
     "            tt->Hub = Pipe->Dev->TtHub;\n        }\n        r = (tt",
     "a translator per port: a split isochronous stream"),
    # the budgets of a hub freed no longer found for its slot
    (CORE, SCHED,
     "        if (t->Hub == Dev) {\n            t->Hub = NULL;",
     "        if (t->Hub == Dev) {\n            t->Pipes += 0;",
     ("a hub's device freed", "a translator per port: the hub's device freed")),
    # a budget kept to its last pipe's close
    (CORE, SCHED,
     ("    if (T == NULL || --T->Pipes != 0) {",
      "            *pp = T->Next;\n            break;\n        }\n    }\n    return T;"),
     ("    if (T == NULL || --T->Pipes > 0xFFFF) {",
      "            *pp = T->Next;\n            break;\n        }\n    }\n    return T->Pipes ? NULL : T;"),
     "a close gives the translator's time back"),
    # and given back at it
    (CORE, SCHED,
     "    if (T == NULL || --T->Pipes != 0) {",
     "    if (T == NULL || --T->Pipes != 0 || e != NULL) {",
     ("a hub's device freed", "a translator per port: a close")),
    # a split isochronous endpoint charged to its translator
    (CORE, SCHED,
     "TtPlace(e, tt, 0, Pipe->DirIn, FALSE, &iso->Sp, NULL);",
     "USB_OK;",
     "a split isochronous stream"),
    # its complete-splits from its budget, not its payload
    (CORE, SCHED,
     "    ULONG n = (SplitBytes(p, TRUE) + 187) / 188;",
     "    ULONG n = SplitCount(p->MaxPacket);",
     "a split isochronous IN's complete-splits"),
    # the siTD's the same
    (CORE, SCHED,
     "                mask = iso->Sp.Smask | ((ULONG)iso->Sp.Cmask << 8);",
     "                mask = iso->Sp.Smask | (0x1CUL << (sc + 7));",
     "a split isochronous IN's complete-splits"),
    # an OUT's start-splits where it was placed (record 0126)
    (CORE, SCHED,
     "                mask = (ULONG)sm[sc - 1] << iso->Sp.Start;",
     "                mask = (ULONG)sm[sc - 1];",
     "split isochronous pipes side by side: a headset beside keyboards"),
    # a frame's siTDs in the order of their first start-splits
    (CORE, SCHED,
     "            if (SW_SLOT(p) >= SLOT_SPLIT && SW_SLOT(p) < SW_SLOT(t)) {",
     "            if (SW_SLOT(p) > 0xFF) {",
     "split isochronous pipes side by side: the order in a frame"),
    # a long stream shares a microframe with isochronous pipes alone
    (CORE, SCHED,
     "        if (T->IntAt[u] == 0) {\n            share |= 1UL << u;",
     "        if (T->IntAt[u] != 0xFFFF) {\n            share |= 1UL << u;",
     "split pipes opened and closed in many orders"),
    # nothing starts there after it
    (CORE, SCHED,
     "            shared |= 1UL << u;",
     "            shared |= 0UL << u;",
     "split pipes opened and closed in many orders"),
    # and is sent after those there
    (CORE, SCHED,
     "                    iso->Rank = other->Rank + 1;",
     "                    iso->Rank = other->Rank;",
     ("split pipes opened and closed in many orders",
      "split isochronous pipes side by side: a stream and its feedback")),
    # an isochronous IN and an interrupt pipe kept in order
    (CORE, SCHED,
     "            avoid |= 6UL << u;",
     "            avoid |= 0UL << u;",
     "split isochronous pipes side by side: the order of complete-splits"),
    (CORE, SCHED,
     "            avoid |= (3UL << u) >> 2;",
     "            avoid |= 0UL << u;",
     "split isochronous pipes side by side: a hub's status endpoint"),
    # an IN after an interrupt pipe that has surely ended (record 0129): the
    # interrupt before the IN
    (CORE, SCHED,
     "(iso.In[v] || (n.Time[v] != 0",
     "((iso.In[v] && v > 8) || (n.Time[v] != 0",
     ("a microphone beside interrupt pipes behind one hub", "split pipes opened and closed in many orders")),
    # and before another of a longer period
    (CORE, SCHED,
     "n.Short[u] < n.Long[v])",
     "n.Short[u] < n.Long[v] && v > 8)",
     ("a microphone beside interrupt pipes behind one hub", "split pipes opened and closed in many orders")),
    # and in time
    (CORE, SCHED,
     "            if (end > (u + 3) * TT_UFRAME_NS) {",
     "            if (end > (u + 30) * TT_UFRAME_NS) {",
     ("split pipes opened and closed in many orders", "the limits of an order by times")),
    # the IN before its last complete-split
    (CORE, SCHED,
     "            if (iso.Last[u] != 0 && end > ((ULONG)iso.Last[u] - 1) * TT_UFRAME_NS) {",
     "            if (iso.Last[u] != 0 && end > ((ULONG)iso.Last[u] + 9) * TT_UFRAME_NS) {",
     "the limits of an order by times"),
    # with a control transaction in front
    (CORE, SCHED,
     "                end = u * TT_UFRAME_NS + other;",
     "                end = u * TT_UFRAME_NS;",
     ("a microphone beside interrupt pipes behind one hub", "split pipes opened and closed in many orders")),
    # every interrupt pipe of the translator looked at
    (CORE, SCHED,
     "                tt->Ints = q;",
     "                tt->Ints = NULL;",
     ("a microphone beside interrupt pipes behind one hub", "split pipes opened and closed in many orders")),
    # every pipe opened beside one ordered so
    (CORE, SCHED,
     "        T->Timed = Add ? T->Timed + 1 : T->Timed - 1;",
     "        T->Timed = 0;",
     ("a microphone beside interrupt pipes behind one hub", "split pipes opened and closed in many orders")),
    # before an interrupt pipe where there is no other place
    (CORE, SCHED,
     "            S->Share = 0xFF;",
     "            S->Share = TtShare(T);",
     "a microphone beside interrupt pipes behind one hub"),
    # and only with the setting on
    (CORE, SCHED,
     'HsGetConfig(e->Hc, RDCU_SET_ISO_BEFORE_INTERRUPT, "RdcUsbIsoBeforeInterrupt", 1)) {',
     'HsGetConfig(e->Hc, RDCU_SET_ISO_BEFORE_INTERRUPT, "RdcUsbIsoBeforeInterrupt", 1) < 2) {',
     "a microphone before an interrupt pipe, off"),
    # what failed meanwhile counted
    (CORE, SCHED,
     "            q->Tt->Errors += errors;",
     "            q->Tt->Errors += 0;",
     "a microphone before an interrupt pipe, on"),
    (CORE, SCHED,
     "iso->Tt->Errors + TtOpenErrors(iso->Tt);",
     "iso->Tt->Errors + 0 * TtOpenErrors(iso->Tt);",
     "a microphone before an interrupt pipe, on"),
    # a node's queue heads in the order of their start-splits
    (CORE, SCHED,
     "QhOrder(*pp) < QhOrder(q)",
     "QhOrder(*pp) < QhOrder(q) && e == NULL",
     "interrupt pipes with no isochronous IN placed as before"),
    # the newest first in one microframe
    (CORE, SCHED,
     "QhOrder(*pp) < QhOrder(q)",
     "QhOrder(*pp) <= QhOrder(q)",
     "interrupt pipes with no isochronous IN placed as before"),

    # ---- the controller running the schedules ----
    # both schedules handed over
    (CORE, SCHED,
     "    OpWr(e, EOP_PERIODICBASE, e->FramesPhys);\n    OpWr(e, EOP_ASYNCLISTADDR, e->AsyncHead.QhPhys);\n    OpWr(e, EOP_USBSTS, STS_ACK_MASK);\n    OpWr(e, EOP_USBINTR, 0);",
     "    OpWr(e, EOP_ASYNCLISTADDR, e->AsyncHead.QhPhys);\n    OpWr(e, EOP_USBSTS, STS_ACK_MASK);\n    OpWr(e, EOP_USBINTR, 0);",
     ("the start, the schedules handed to the controller", "an interrupt IN polled through the periodic schedule")),
    # Actual the bytes moved, not those asked
    (CORE, SCHED,
     "            actual += q->TdLen[slot] - left;",
     "            actual += q->TdLen[slot];",
     ("a bulk IN of three packets, the last short", "a bulk IN of three qTDs, short in the second")),
    # a short IN packet passes the transfer's other qTDs over
    (CORE, SCHED,
     "    alt = x->DirIn ? q->TdPhys[q->Dummy] : LINK_T;",
     "    alt = LINK_T;",
     "a bulk IN of three qTDs, short in the second"),
    # babble its own status
    (CORE, SCHED,
     "    if (tok & TOK_BABBLE) {\n        return USB_ERR_BABBLE;",
     "    if (tok & TOK_BABBLE) {\n        return USB_ERR_IO;",
     "a bulk IN of 100 bytes, the device sending 512"),
    # the toggle kept over a cancel
    (CORE, SCHED,
     "    ULONG tog = ResetToggle ? 0 : (qh[6] & TOK_TOGGLE);",
     "    ULONG tog = ResetToggle ? 0 : 0;",
     "a cancel part-way through a bulk OUT of three qTDs"),
    # nothing of a cancelled transfer left to the controller
    (CORE, SCHED,
     "    CancelOff(Pipe);\n    QhIdle(q, FALSE);",
     "    CancelOff(Pipe);",
     "a cancel part-way through a bulk OUT of three qTDs"),
    # the queue head out of the ring, the doorbell rung, before it is touched
    (CORE, SCHED,
     "    if (!QhUnlink(e, q)) {\n        QhKeep(e, q);\n        if (Pipe->Type != USB_EP_CONTROL) {",
     "    if (q->NTd == 0) {\n        QhKeep(e, q);\n        if (Pipe->Type != USB_EP_CONTROL) {",
     "a cancel part-way through a bulk OUT of three qTDs"),
    # an isochronous IN's Actual its transaction record's
    (CORE, SCHED,
     "                            pk->Status = USB_OK;\n                            pk->Actual = (USHORT)(p->DirIn ? ((st >> 16) & 0xFFF) : pk->Length);",
     "                            pk->Status = USB_OK;\n                            pk->Actual = pk->Length;",
     "an isochronous IN, a packet every microframe"),
    # each packet in the microframe of its period
    (CORE, SCHED,
     "                ULONG slot = (start + i * per) & 7;",
     "                ULONG slot = (start + i) & 7;",
     "an isochronous OUT, a packet every frame"),
    # a pipe's next position a frame on the axis
    (CORE, SCHED,
     "    iso->NextFrame = plan.NextFrame;",
     "    iso->NextFrame = plan.NextFrame & 0x1FFFFFFFUL;",
     "an isochronous stream across the microframe count's lap"),
    # a transfer passed by the count's own lap
    (CORE, SCHED,
     "            if ((LONG)((((e->UfExt >> 3) - (lastFrame + 2)) & 0x1FFFFFFFUL) << 3) < 0) {",
     "            if ((e->UfExt >> 3) < lastFrame + 2) {",
     "an isochronous stream whose frames straddle the microframe count's lap"),
    # a refused submit takes back its own descriptors alone
    (CORE, SCHED,
     "    for (i = 0; i < ndesc; i++) {\n        IsoUnlink(",
     "    for (i = 0; i <= ndesc; i++) {\n        IsoUnlink(",
     "an isochronous submit refused on a full ring"),
    (CORE, SCHED,
     "                iso->Lapped = TRUE;",
     "                iso->Lapped = FALSE;",
     "an isochronous pipe closed after a poll a lap late"),
    # a cancel waits only for what it took off the schedule (record 0128)
    (CORE, SCHED,
     "    if (any) {\n        HsSleepWhole(e->Hc, 2);",
     "    if (any || iso != NULL) {\n        HsSleepWhole(e->Hc, 2);",
     "an isochronous pipe closed with nothing on the schedule"),
    (CORE, SCHED,
     ("    any = (BOOLEAN)(iso->Used != 0 || iso->Lapped);", "    any |= IsoUnlinkAll(e, iso);"),
     ("    any = iso->Lapped;", "    (void)IsoUnlinkAll(e, iso);"),
     "an isochronous pipe closed with a request on the schedule"),

    # ---- the open out of memory ----
    (CORE, SCHED,
     "            q->NTd = (UCHAR)i;\n            return USB_ERR_NOMEM;",
     "            q->NTd = 0;\n            return USB_ERR_NOMEM;",
     "a pipe's open out of DMA memory part-way"),

    # ---- the zero-length packet (record 0045, section 2.4) ----
    # queued where the transfer asks for it
    (CORE, SCHED,
     "    BOOLEAN zlp = UsbXferZlp(x);",
     "    BOOLEAN zlp = (BOOLEAN)(UsbXferZlp(x) && x->Length > 512);",
     "a bulk OUT of 512 bytes at 512 a packet with the flag"),
    (CORE, SCHED,
     "    BOOLEAN zlp = UsbXferZlp(x);",
     "    BOOLEAN zlp = FALSE;",
     ("a bulk OUT of 1024 bytes at 512 a packet with the flag", "a stall on the zero-length qTD",
      "an interrupt OUT of 32,768 bytes from a page boundary with the flag",
      "a page list whose data ends at a page's end, with the flag")),
    # of no data
    (CORE, SCHED,
     "        token = pid | (lengths[i] << 16) | TOK_ACTIVE | TOK_CERR3;",
     "        token = pid | ((lengths[i] ? lengths[i] : 1) << 16) | TOK_ACTIVE | TOK_CERR3;",
     "a bulk OUT of 1024 bytes at 512 a packet with the flag"),
    # its toggle the queue head's
    (CORE, SCHED,
     "        token = pid | (lengths[i] << 16) | TOK_ACTIVE | TOK_CERR3;",
     "        token = pid | (lengths[i] << 16) | TOK_ACTIVE | TOK_CERR3 | (lengths[i] ? 0 : TOK_TOGGLE);",
     "a bulk OUT of 1024 bytes at 512 a packet with the flag"),
    # its room counted beside the data qTDs'
    (CORE, SCHED,
     "    if (zlp) {\n        if (n == q->NTd - 1U) {",
     "    if (zlp) {\n        if (n == q->NTd + 1U) {",
     "an interrupt OUT of one qTD too many with the flag"),
    # an interrupt pipe with room for it
    (CORE, SCHED,
     "q->Periodic ? EHCI_QUEUE_INT + 1 :",
     "q->Periodic ? 2 :",
     ("an interrupt OUT of 32,768 bytes from a page boundary with the flag",
      "an interrupt OUT of all the pipe's qTDs with the flag")),
    # a qTD of no data looks no page up
    (CORE, SCHED,
     "    ULONG phys = Len ? UsbXferPhys(X, Off, &run) : 0;",
     "    ULONG phys = UsbXferPhys(X, Off, &run);",
     "a page list whose data ends at a page's end, with the flag"),
    # an OUT as the data's
    (CORE, SCHED,
     "        token = pid | (lengths[i] << 16) | TOK_ACTIVE | TOK_CERR3;",
     "        token = (lengths[i] ? pid : TOK_PID_IN) | (lengths[i] << 16) | TOK_ACTIVE | TOK_CERR3;",
     ("a bulk OUT of 1024 bytes at 512 a packet with the flag", "a stall on the zero-length qTD")),
    # the interrupt on completion on the last qTD alone
    (CORE, SCHED,
     "        if (i + 1 == n) {\n            token |= TOK_IOC;",
     "        if (lengths[i]) {\n            token |= TOK_IOC;",
     ("a bulk OUT of 32768 bytes at 512 a packet with the flag",
      "a page list whose data ends inside a page, with the flag")),
    # none for an IN, a short last packet, no data or no flag
    ("src/include/usbnt.h", SCHED,
     "               !(X)->Pipe->DirIn && (X)->Length != 0 &&",
     "               (X)->Length != 0 &&",
     "a bulk IN of whole packets with the flag"),
    ("src/include/usbnt.h", SCHED,
     "               (X)->Length % (X)->Pipe->MaxPacket == 0))",
     "               (X)->Length != 0))",
     "a bulk OUT with a short last packet and the flag"),
    ("src/include/usbnt.h", SCHED,
     "!(X)->Pipe->DirIn && (X)->Length != 0 && (X)->Pipe->MaxPacket != 0",
     "!(X)->Pipe->DirIn && (X)->Pipe->MaxPacket != 0",
     "a bulk OUT of length 0 with the flag"),
    ("src/include/usbnt.h", SCHED,
     "    ((BOOLEAN)((X)->ZeroPacket != 0 && \\\n",
     "    ((BOOLEAN)((X)->ZeroPacket != 2 && \\\n",
     "a bulk OUT of whole packets, the flag clear"),

    # ==== test_ehci_ctsplit ====

    # ---- the data stage in qTDs ----
    # no packet across two qTDs: whole packets within five pages
    (CORE, SPLIT,
     "    if (len > room) {\n        len = room - room % Mp;\n    }",
     "    if (len > room) {\n        len = room - (room % Mp) / 2;\n    }",
     ("every offset, packets of 16", "every length and offset, full speed, packets of 16")),
    # five buffer pointers a qTD: four data qTDs hold 81,920 bytes from a page, no more
    (CORE, SPLIT,
     "    ULONG room = 0x5000 - ((X->Phys + Off) & 0xFFF);",
     "    ULONG room = 0x6000 - ((X->Phys + Off) & 0xFFF);",
     ("a stage the six qTDs cannot hold, at the core", "every offset, packets of 64")),
    # each data qTD's toggle flipped after an odd number of packets
    (CORE, SPLIT,
     "            if ((len / mp) & 1) {",
     "            if (len & 1) {",
     ("65,472 bytes at the WDM host's offset", "every length and offset, high speed, packets of 64")),
    # the status stage IN for an OUT or no data stage
    (CORE, SPLIT,
     "((X->Length == 0 || !X->DirIn) ? TOK_PID_IN : TOK_PID_OUT)",
     "((!X->DirIn) ? TOK_PID_IN : TOK_PID_OUT)",
     "every length and offset, low speed, packets of 8"),
    # the buffer pointers the pages after the first
    (CORE, SPLIT,
     "        t[3 + k] = page + 0x1000UL * k;",
     "        t[3 + k] = page + 0x1000UL * (k + 1);",
     ("2,048 bytes as before the split", "every length and offset, full speed, packets of 8")),

    # four data qTDs a control pipe, no fewer
    (CORE, SPLIT,
     "#define EHCI_CTL_TDS        6 ",
     "#define EHCI_CTL_TDS        5 ",
     ("every length and offset, high speed, packets of 64", "a stage the six qTDs cannot hold, at the core")),
    (CORE, SPLIT,
     "#define EHCI_CTL_TDS        6 ",
     "#define EHCI_CTL_TDS        4 ",
     ("every length and offset, high speed, packets of 64", "a stage the six qTDs cannot hold, at the core")),
    # five pages a qTD, no fewer
    (CORE, SPLIT,
     "    ULONG room = 0x5000 - ((X->Phys + Off) & 0xFFF);",
     "    ULONG room = 0x4000 - ((X->Phys + Off) & 0xFFF);",
     ("a short packet in each data qTD, high speed", "every offset, packets of 64")),
    (CORE, SPLIT,
     "    ULONG room = 0x5000 - ((X->Phys + Off) & 0xFFF);",
     "    ULONG room = 0x5001 - ((X->Phys + Off) & 0xFFF);",
     "every offset, packets of 8"),
    # the cut at whole packets
    (CORE, SPLIT,
     "    if (len > room) {\n        len = room - room % Mp;\n    }",
     "    if (len > room) {\n        len = room - (Mp == 0 ? 1 : 0);\n    }",
     "every offset, packets of 64"),
    # a stage too long refused, at the qTD after the last
    (CORE, SPLIT,
     "            if (nd + 2 >= q->NTd) {\n                return USB_ERR_PARAM;",
     "            if (nd + 2 >= q->NTd) {\n                return USB_OK;",
     "a stage the six qTDs cannot hold, at the core"),
    (CORE, SPLIT,
     "            if (nd + 2 >= q->NTd) {",
     "            if (nd + 3 >= q->NTd) {",
     ("a stage the six qTDs cannot hold, at the core", "65,472 bytes at the WDM host's offset")),
    # DATA1 first; the toggle flipped, and only after an odd number
    (CORE, SPLIT,
     "        ULONG tog = TOK_TOGGLE;",
     "        ULONG tog = 0;",
     ("2,048 bytes as before the split", "every length and offset, low speed, packets of 8")),
    (CORE, SPLIT,
     "            if ((len / mp) & 1) {",
     "            if (((len / mp) & 1) && mp == 0) {",
     ("65,472 bytes at the WDM host's offset", "every length and offset, full speed, packets of 64")),
    (CORE, SPLIT,
     "            if ((len / mp) & 1) {",
     "            if (!((len / mp) & 1)) {",
     "every length and offset, full speed, packets of 64"),
    (CORE, SPLIT,
     "            if ((len / mp) & 1) {",
     "            if (len != 0) {",
     "every length and offset, full speed, packets of 64"),

    # ---- a short packet ----
    # every data qTD's alternate next the STATUS qTD
    (CORE, SPLIT,
     "            q->Td[q->DataTd + i][1] = q->TdPhys[n - 1];",
     "            q->Td[q->DataTd + i][1] = LINK_T;",
     ("a short packet in each data qTD, high speed", "a short packet in each data qTD, full speed",
      "65,472 bytes at the WDM host's offset")),
    (CORE, SPLIT,
     "        for (i = 0; i < nd; i++) {\n            q->Td[q->DataTd + i][1] = q->TdPhys[n - 1];",
     "        for (i = 0; i < nd && i < 1; i++) {\n            q->Td[q->DataTd + i][1] = q->TdPhys[n - 1];",
     ("a short packet in each data qTD, high speed", "65,472 bytes at the WDM host's offset")),
    (CORE, SPLIT,
     "        for (i = 0; i < nd; i++) {\n            q->Td[q->DataTd + i][1] = q->TdPhys[n - 1];",
     "        for (i = nd ? nd - 1 : 0; i < nd; i++) {\n            q->Td[q->DataTd + i][1] = q->TdPhys[n - 1];",
     ("a short packet in each data qTD, high speed", "65,472 bytes at the WDM host's offset")),
    # the poll goes to STATUS after it, no further
    (CORE, SPLIT,
     "                i = n - 2;\n                continue;",
     "                continue;",
     "a short packet in each data qTD, high speed"),
    (CORE, SPLIT,
     "                i = n - 2;\n                continue;",
     "                i = n - 1;\n                continue;",
     ("a short packet in each data qTD, high speed", "a short packet in each data qTD, full speed")),
    # the data qTDs passed over left inactive
    (CORE, SPLIT,
     "    for (i = passed; i < n - 1; i++) {\n        q->Td[i][2] = 0;\n    }",
     "    for (i = passed; i < n - 1; i++) {\n        q->Td[i][2] |= 0;\n    }",
     ("a short packet in each data qTD, high speed", "a short packet in each data qTD, full speed")),
    # Actual the data qTDs' bytes alone
    (CORE, SPLIT,
     "        if (!control || data) {\n            actual += q->TdLen[i] - left;",
     "        if (!control || data || i == 0) {\n            actual += q->TdLen[i] - left;",
     ("every length and offset, high speed, packets of 64", "a short packet in each data qTD, high speed")),
    # and all of them
    (CORE, SPLIT,
     "BOOLEAN data = (BOOLEAN)(control && i >= q->DataTd && i < q->DataTd + q->NData);",
     "BOOLEAN data = (BOOLEAN)(control && i == q->DataTd);",
     ("every length and offset, high speed, packets of 64", "a failure in each data qTD, high speed")),

    # ---- a failure, a cancel ----
    # Clear TT Buffer reported at a halt that is not a stall
    (CORE, SPLIT,
     "            if (TokenStatus(tok) != USB_ERR_STALL) {\n                UsbTtClearReport(q->Pipe);",
     "            if (TokenStatus(tok) == USB_ERR_IO) {\n                UsbTtClearReport(q->Pipe);",
     ("a failure in each data qTD, high speed", "a failure in each data qTD, full speed")),
    # the cancel reads what retired before it
    (CORE, SPLIT,
     "    irql = HsLock(Pipe->Dev->Hc);\n    CheckQh(q);\n    /* CheckQh leaves",
     "    irql = HsLock(Pipe->Dev->Hc);\n    /* CheckQh leaves",
     ("a cancel at each retirement, high speed", "a cancel at each retirement, full speed")),
    # Clear TT Buffer reported by a cancel with a qTD Active
    (CORE, SPLIT,
     "    if (Pipe->Cur != NULL) {\n        UsbTtClearReport(Pipe);\n    }\n    CancelOff(Pipe);",
     "    CancelOff(Pipe);",
     ("a cancel at each retirement, high speed", "a cancel at each retirement, full speed")),

    # ---- the open out of memory ----
    # the qTDs taken before the failure given back
    (CORE, SPLIT,
     "            q->NTd = (UCHAR)i;\n            return USB_ERR_NOMEM;",
     "            q->NTd = 0;\n            return USB_ERR_NOMEM;",
     "the open with the pool at its end"),

    # ---- what UsbSubmit refuses ----
    # a control stage longer than wLength can say, or on a page list
    ("src/common/usbxfer.c", SPLIT,
     "(Xfer->Length > 0xFFFF || Xfer->Pfn != NULL)",
     "(Xfer->Length > 0x10000 || Xfer->Pfn != NULL)",
     "what UsbSubmit refuses"),
    ("src/common/usbxfer.c", SPLIT,
     "(Xfer->Length > 0xFFFF || Xfer->Pfn != NULL)",
     "(Xfer->Length > 0xFFFF)",
     "what UsbSubmit refuses"),

    # ---- each controller's inactive qTD ----
    # its ends
    (CORE, SPLIT,
     "    e->StopTd[0] = LINK_T;\n    e->StopTd[1] = LINK_T;",
     "    e->StopTd[0] = LINK_T;\n    e->StopTd[1] = 0;",
     "two controllers' inactive qTDs"),
    # given back at its release
    (CORE, SPLIT,
     "    HsDmaFree(Hc, e->StopTd, TD_SIZE);\n    HsDmaFree(Hc, e->Frames, EHCI_FRAME_BYTES);",
     "    HsDmaFree(Hc, e->Frames, EHCI_FRAME_BYTES);",
     "two controllers' inactive qTDs"),

    # ==== test_ehci_ctsleep ====

    # ---- (1) a device kept: the suspend's and the resume's orders ----
    # the suspend leaves CONFIGFLAG as it is
    (CORE, SLEEP,
     "    e->SuspendAt = OsTimeMs();",
     "    e->SuspendAt = OsTimeMs();\n    OpWr(e, EOP_CONFIGFLAG, 1);",
     "(1) a device kept across D3hot to D0"),
    # Force Port Resume held 20 ms (USB 2.0, 7.1.7.7)
    (CORE, SLEEP,
     "        HsSleepB(Hc, 20, r = HsAbandon(Hc); goto out);",
     "        HsSleepB(Hc, 2, r = HsAbandon(Hc); goto out);",
     "(1) a device kept across D3hot to D0"),
    # 10 ms of recovery before the schedules
    (CORE, SLEEP,
     "        HsSleepB(Hc, 10, r = HsAbandon(Hc); goto out);\n    }\n    /* 6: the schedules on",
     "    }\n    /* 6: the schedules on",
     "(1) a device kept across D3hot to D0"),

    # ---- (2), (3) and (19) the lost states ----
    # CONFIGFLAG 0 a loss
    (CORE, SLEEP,
     "        if (!(sc & 1)) {\n            lost = \"CONFIGFLAG 0\";",
     "        if (!(sc & 1) && hcs != e->HcsParams) {\n            lost = \"CONFIGFLAG 0\";",
     ("(2) the state lost: power lost", "(2) the state lost: the firmware's HCRESET")),
    # HCSPARAMS other than at the start a loss
    (CORE, SLEEP,
     "        } else if (hcs != e->HcsParams) {",
     "        } else if (hcs != e->HcsParams && hcs == 0) {",
     "(2) the state lost: HCSPARAMS altered"),
    # a controller found running a loss
    (CORE, SLEEP,
     "        lost = \"found running\";",
     "        lost = NULL;",
     "(2) the state lost: found running with another list base"),
    # found running and not halting: not taken for a lost state
    (CORE, SLEEP,
     "        if (EhciHalt(e, FALSE) != USB_OK) {\n            if (OpRd(e, EOP_USBSTS) == 0xFFFFFFFF) {",
     "        if (EhciHalt(e, FALSE) == USB_ERR_NODEV) {\n            if (OpRd(e, EOP_USBSTS) == 0xFFFFFFFF) {",
     "(2) found running, does not halt"),
    # the list bases are no sign of a loss
    (CORE, SLEEP,
     "            lost = \"HCSPARAMS changed\";\n        }",
     "            lost = \"HCSPARAMS changed\";\n        } else if (OpRd(e, EOP_PERIODICBASE) != e->FramesPhys) {\n"
     "            lost = \"a list base\";\n        }",
     ("(1) a device kept across D3hot to D0",
      "(3) the list bases read as a pattern after D3hot to D0: not a loss")),

    # ---- (4) per port ----
    # a device whose port reads a change not kept
    (CORE, SLEEP,
     "            if (!(st & PS_CONNECT) || !(st & PS_ENABLE) || (st & PS_CHANGE) || (st & PS_OTHER_OWNER)) {\n"
     "                UsbDevDetach(dev);",
     "            if (!(st & PS_CONNECT) || !(st & PS_ENABLE) || (st & PS_OTHER_OWNER)) {\n"
     "                UsbDevDetach(dev);",
     "(4) a device replugged in the sleep: connected, enabled, its connect change set"),
    # a port that does not leave suspend disabled
    (CORE, SLEEP,
     "                if (!SleepPortWr(e, port, (sc & ~PORT_RWC) & ~PORT_PED)) {",
     "                if (!SleepPortWr(e, port, sc & ~PORT_RWC)) {",
     "(4) a port whose Suspend does not clear at the resume"),

    # ---- (5) the chip fixes at the resume ----
    # made again at the resume
    (CORE, SLEEP,
     "    EhciChipFixes(Hc);\n    r = EhciHandoff(e, &gone);",
     "    r = EhciHandoff(e, &gone);",
     ("(5) the chip fixes: an SB700 with the revision given by the host",
      "(5) the chip fixes: an SB700, the revision found by the scan", "(5) the chip fixes: a VT6212")),
    # with the start's SMBus revision kept, not asked or scanned again
    (CORE, SLEEP,
     "        if (e != NULL && e->SmbusRevRead) {",
     "        if (e != NULL && e->SmbusRevRead && !e->Started) {",
     "(5) the chip fixes: an SB700, the revision found by the scan"),

    # ---- (6) the take-over at the resume ----
    # made again at the resume
    (CORE, SLEEP,
     "    r = EhciHandoff(e, &gone);\n    e->HandoffResult = r;",
     "    gone = FALSE;\n    r = USB_OK;\n    e->HandoffResult = r;",
     ("(6) the firmware took the controller back in the sleep: the hand-off made again",
      "(6) all ones during the hand-off's wait for the firmware")),
    # all ones in the wait for the firmware a removal
    (CORE, SLEEP,
     "                    cap = HsPciRead(hc, off, 4);\n                    if (cap == 0xFFFFFFFFUL) {\n"
     "                        goto gone;",
     "                    cap = HsPciRead(hc, off, 4);\n                    if (cap == 0xFFFFFFFFUL && guard > 9) {\n"
     "                        goto gone;",
     "(6) all ones during the hand-off's wait for the firmware"),

    # ---- (7) and (18) a halt not seen, all ones ----
    # a halt not seen at the suspend refuses it, the memory kept
    (CORE, SLEEP,
     "        Hc->DmaKept = 1;\n        UsbLog(LOG_ERR, \"ehci: did not halt at the suspend (status %08x); its memory kept\\n\", OpRd(e, EOP_USBSTS));\n"
     "        r = USB_ERR_DMAKEPT;",
     "        UsbLog(LOG_ERR, \"ehci: did not halt at the suspend (status %08x); its memory kept\\n\", OpRd(e, EOP_USBSTS));\n"
     "        r = USB_OK;",
     "(7) a halt not seen at the suspend"),
    # the waits take all ones for a removal
    (CORE, SLEEP,
     "        ULONG v = OpRd(e, Reg);\n        if (v == 0xFFFFFFFF) {\n            return -1;",
     "        ULONG v = OpRd(e, Reg);\n        if (v == 0xFFFFFFFF && Reg != EOP_USBSTS) {\n            return -1;",
     ("(18) gone at the start's wait", "(18) gone at the schedules' wait")),
    # the Command register read as FFFFh before and after the take-over
    (CORE, SLEEP,
     ("    if ((HsPciRead(Hc, 4, 2) & 0xFFFF) == 0xFFFF) {\n        return SleepGone(e, 0xFFFFFFFF);\n    }\n    EhciChipFixes(Hc);",
      "    if ((HsPciRead(Hc, 4, 2) & 0xFFFF) == 0xFFFF) {\n        return SleepGone(e, 0xFFFFFFFF);\n    }\n"
      "    /* Open the register path"),
     ("    EhciChipFixes(Hc);",
      "    /* Open the register path"),
     "(18) gone at the resume's first read of configuration space"),

    # ---- (8) while sleeping ----
    # a doorbell's wait reads no register while asleep
    (CORE, SLEEP,
     "    irql = HsLock(e->Hc);\n    if (e->Asleep) {\n        HsUnlock(e->Hc, irql);\n        return TRUE;\n    }\n"
     "    (void)RdcuSvcAtomicAdd(&e->RegUsers, 1);",
     "    irql = HsLock(e->Hc);\n    (void)RdcuSvcAtomicAdd(&e->RegUsers, 1);",
     "(8) while sleeping"),
    # the suspend ends the isochronous transfers
    (CORE, SLEEP,
     "        IsoUnlinkAll(e, iso);\n        while ((x = iso->Pipe->Cur) != NULL && x->Busy) {\n"
     "            UsbXferDone(x, USB_ERR_ABORTED, 0);\n        }",
     "        IsoUnlinkAll(e, iso);\n        x = iso->Pipe->Cur;\n        (void)x;",
     "(8) while sleeping"),

    # ---- (9) a held transfer ----
    (CORE, SLEEP,
     "    EndHeldLocked(e);\n    /* by an exchange before the drain",
     "    /* by an exchange before the drain",
     "(9) a held transfer ended by the suspend's halt"),

    # ---- (10) and (17) a hub kept ----
    # a sleeping hub not served
    ("src/common/usbhub.c", SLEEP,
     "        if (Hc->Hubs[i] != NULL && !Hc->Hubs[i]->Dev->Sleeping) {",
     "        if (Hc->Hubs[i] != NULL) {",
     "(10) a hub kept, its poll overdue in the sleep"),
    # every port of a kept hub read at its next service
    (CORE, SLEEP,
     "            if (d->InUse && !d->Gone && d->IsHub) {\n                HubResumed(d);",
     "            if (d->InUse && !d->Gone && d->IsHub) {\n                (void)d;",
     "(10) a hub kept, a child unplugged in the sleep unreported"),
    # no Clear TT Buffer request sent to a sleeping hub
    ("src/common/usbhub.c", SLEEP,
     "        if (h == NULL || h->Dev->Sleeping) {",
     "        if (h == NULL) {",
     ("(17) a Clear TT Buffer request reported during the sleep",
      "(17) a Clear TT Buffer request queued before the suspend")),

    # ---- (11) companions ----
    ("src/common/usbenum.c", SLEEP,
     "    if (Hc->Sleeping || (Hc->Ehci != NULL && !Hc->Ehci->Removed && Hc->Ehci->Sleeping)) return;",
     "    if (Hc->Sleeping) return;",
     "(11) companions, the companion polled first"),

    # ---- (12) the refusals ----
    (CORE, SLEEP,
     "    if (hc->Failed || hc->DmaKept) {\n        return RDCU_E_FAILED;\n    }\n"
     "    if (!hc->Running || hc->Sleeping || EHCP(hc) == NULL) {",
     "    if (hc->Failed) {\n        return RDCU_E_FAILED;\n    }\n"
     "    if (!hc->Running || hc->Sleeping || EHCP(hc) == NULL) {",
     "(12) the refusals"),

    # ---- (14) a cancel racing the suspend ----
    # the suspend drains the counted users before it answers
    (CORE, SLEEP,
     "    if (!DrainUsers(e)) {\n        r = USB_ERR_DMAKEPT;\n    }\n    irql = HsLock(Hc);\n    if (r == USB_OK) {\n"
     "        r = SleepRefused(e);\n    }\n    HsUnlock(Hc, irql);\n    if (r == USB_OK) {\n"
     "        UsbLog(LOG_INFO, \"ehci: suspended",
     "    irql = HsLock(Hc);\n    if (r == USB_OK) {\n"
     "        r = SleepRefused(e);\n    }\n    HsUnlock(Hc, irql);\n    if (r == USB_OK) {\n"
     "        UsbLog(LOG_INFO, \"ehci: suspended",
     ("(14) a cancel whose doorbell is rung just before the suspend's marks",
      "(14) a doorbell whose wait outlasts the drain",
      "(20 i) the halt entered before the suspend's marks, held in its loop")),
    # a doorbell refused by the suspend's mark
    (CORE, SLEEP,
     "    if (e->HostHalt || e->CoreHalt || e->Suspending) {\n        suspending",
     "    if (e->HostHalt || e->CoreHalt) {\n        suspending",
     "(14) a cancel entering just after the suspend's marks"),

    # ---- (16) causes pending ----
    # the causes acknowledged at both steps
    (CORE, SLEEP,
     ("    e->Suspending = 1;\n    OpWr(e, EOP_USBSTS, sts & STS_ACK_MASK);",
      "    OpWr(e, EOP_USBSTS, sts & STS_ACK_MASK);\n    /* a host system error raised since step 1"),
     ("    e->Suspending = 1;",
      "    /* a host system error raised since step 1"),
     "(16) causes pending at the suspend"),
    # a host system error pending at step 1 fails the controller
    (CORE, SLEEP,
     "    if (RdcuSvcAtomicXchg(&e->FatalWord, 0) != 0 || (sts & STS_HSE)) {\n        EhciFail(e, sts, NULL);\n"
     "        HsUnlock(Hc, irql);",
     "    if (RdcuSvcAtomicXchg(&e->FatalWord, 0) != 0) {\n        EhciFail(e, sts, NULL);\n"
     "        HsUnlock(Hc, irql);",
     "(16) a host system error pending at the suspend"),
    # one raised after the first read fails it at step 4
    (CORE, SLEEP,
     "    if (RdcuSvcAtomicXchg(&e->FatalWord, 0) != 0 || (sts & STS_HSE)) {\n        irql = HsLock(Hc);",
     "    if (RdcuSvcAtomicXchg(&e->FatalWord, 0) != 0) {\n        irql = HsLock(Hc);",
     "(16) a host system error raised after the suspend's first read"),

    # ---- (20) the host's halt interleaved ----
    # the halt's mark published at its entry
    (CORE, SLEEP,
     "    (void)RdcuSvcAtomicXchg(&e->HostHalt, 1);\n    (void)RdcuSvcAtomicAdd(&e->RegUsers, 1);",
     "    (void)RdcuSvcAtomicAdd(&e->RegUsers, 1);",
     "(20 i) the halt entered before the suspend's marks, held in its loop"),
    # the halt reads no register while asleep
    (CORE, SLEEP,
     "    if (e->Asleep) {\n        /* no register touched, and no proof",
     "    if (e->Asleep && Hc->Removed) {\n        /* no register touched, and no proof",
     "(20 iv) the halt made during the sleep"),
    # a resume never answers a lost state over the host's halt
    (CORE, SLEEP,
     ("    irql = HsLock(Hc);\n    r = SleepRefused(e);\n    HsUnlock(Hc, irql);\n    if (r != USB_OK) {\n        return r;\n"
      "    }\n    if (!(sts & STS_HALTED)) {",
      "        r = TurnRefused(e);\n        if (r == USB_OK) {\n            (void)RdcuSvcAtomicXchg(&e->Asleep, 0);\n"
      "            e->Suspending = 0;"),
     ("    if (!(sts & STS_HALTED)) {",
      "        r = e->Hc->Failed ? USB_ERR_IO : USB_OK;\n        if (r == USB_OK) {\n            (void)RdcuSvcAtomicXchg(&e->Asleep, 0);\n"
      "            e->Suspending = 0;"),
     "(20 v) the halt made during the resume's detection"),
    # the resume waits out the counted users after its Run/Stop write
    (CORE, SLEEP,
     "    if (r != USB_OK && running && !DrainUsers(e)) {",
     "    if (r != USB_OK && !running && !DrainUsers(e)) {",
     "(20 vi) the same, held past 100 ms, the controller kept and unmapped"),
    # no Force Port Resume ended once the host's halt is marked
    (CORE, SLEEP,
     "    if (e->HostHalt) {\n        HsUnlock(e->Hc, irql);\n        return FALSE;\n    }\n"
     "    OpWr(e, EOP_PORTSC(Port), Val);",
     "    OpWr(e, EOP_PORTSC(Port), Val);",
     "(20 vi) the same, held past 100 ms, the controller kept and unmapped"),
    # nothing freed while the halt is counted
    (CORE, SLEEP,
     "        if (users != 0) return UsbCtlKeepRelease(Hc, USB_ERR_BUSY);",
     "        if (users > 1) return UsbCtlKeepRelease(Hc, USB_ERR_BUSY);",
     ("(20 ii) the halt held past the drain's bound",
      "(20 vi) the same, held past 100 ms, the controller kept and unmapped")),
    # each pass of the halt reads Removed first
    (CORE, SLEEP,
     "        if (Hc->Removed) {\n            break;\n        }\n        cmd = OpRd(e, EOP_USBCMD);",
     "        cmd = OpRd(e, EOP_USBCMD);",
     "(20 vi) the same, held past 100 ms, the controller kept and unmapped"),

    # ==== the altered copies of the interim seam's records ====
    # (docs/testing/seam-altered-copies.md names the record of each)
    # sleep: the marks not set by the suspend
    (CORE, SLEEP,
     "    EhciSleepMarks(Hc, USB_SLEEP_KEPT);\n    e->Suspending = 1;",
     "    e->Suspending = 1;",
     ("(1) a device kept across D3hot to D0",
      "(2) the state lost: power lost")),
    # tt: a stall reported (control)
    (CORE, SPLIT,
     "            if (TokenStatus(tok) != USB_ERR_STALL) {",
     "            {",
     "a failure in each data qTD, high speed"),
    # sleep: neither poll guard of a sleeping controller
    ((CORE, SHARED), SLEEP,
     ("    if (e == NULL || Hc->Removed || Hc->Failed || e->Asleep) {",
      "    if (Hc->Running && !Hc->Sleeping) {\n        Hc->Ops->Poll(Hc);"),
     ("    if (e == NULL || Hc->Removed || Hc->Failed) {",
      "    if (Hc->Running) {\n        Hc->Ops->Poll(Hc);"),
     "(8) while sleeping"),
    # sleep: the halt not counted
    (CORE, SLEEP,
     "    (void)RdcuSvcAtomicXchg(&e->HostHalt, 1);\n    (void)RdcuSvcAtomicAdd(&e->RegUsers, 1);",
     "    (void)RdcuSvcAtomicXchg(&e->HostHalt, 1);\n    (void)RdcuSvcAtomicAdd(&e->RegUsers, 0);",
     ("(20 i) the halt entered before the suspend's marks, held in its loop",
      "(20 ii) the halt held past the drain's bound")),
    # sleep: a drain that sleeps with the lock held
    (CORE, CONTRACT,
     "        irql = HsLock(e->Hc);\n        left = e->RegUsers;\n        HsUnlock(e->Hc, irql);\n"
     "        if (left == 0) {\n            return TRUE;\n        }",
     "        irql = HsLock(e->Hc);\n        left = e->RegUsers;\n        if (left != 0) {\n"
     "            SleepP(e->Hc);\n        }\n        HsUnlock(e->Hc, irql);\n        if (left == 0) {\n"
     "            return TRUE;\n        }",
     ("the drain of the register users",
      "halt in the first turn of a resume through the table")),
    # sleep: the resume's marks cleared with the halt set
    (CORE, SLEEP,
     "    if (e->HostHalt || e->Hc->Failed || e->Hc->DmaKept) {",
     "    if (e->Hc->Failed || e->Hc->DmaKept) {",
     ("(20 i) the halt entered before the suspend's marks, held in its loop",
      "(20 iii) the halt seen between the suspend's steps 4 and 6")),
    # sleep: a release that frees with RegUsers above 0
    (CORE, SLEEP,
     "        if (users != 0) return UsbCtlKeepRelease(Hc, USB_ERR_BUSY);",
     "        (void)users;",
     ("(20 ii) the halt held past the drain's bound",
      "(20 vi) the same, held past 100 ms, the controller kept and unmapped")),
    # split: one data qTD fewer counted
    (CORE, SPLIT,
     "            q->NData = (UCHAR)nd;",
     "            q->NData = (UCHAR)(nd - 1);",
     ("a short packet in each data qTD, high speed",
      "every length and offset, full speed, packets of 16")),
    # sleep: a fatal error a handler kept not read
    (CORE, SLEEP,
     ("    if (RdcuSvcAtomicXchg(&e->FatalWord, 0) != 0 || (sts & STS_HSE)) {\n"
      "        EhciFail(e, sts, NULL);",
      "    if (RdcuSvcAtomicXchg(&e->FatalWord, 0) != 0 || (sts & STS_HSE)) {\n"
      "        irql = HsLock(Hc);",
      "    if (r == USB_OK && RdcuSvcAtomicXchg(&e->FatalWord, 0) != 0) {"),
     ("    if (sts & STS_HSE) {\n        EhciFail(e, sts, NULL);",
      "    if (sts & STS_HSE) {\n        irql = HsLock(Hc);",
      "    if (r == USB_OK && Hc == NULL) {"),
     "(16) a host system error a handler acknowledged and kept"),
    # model: the short packet's end resetting the toggle
    (CORE, SCHED,
     "            if (left) {\n                break;\n            }\n            slot",
     "            if (left) {\n                ((volatile ULONG *)q->Qh)[6] &= ~TOK_TOGGLE;\n"
     "                break;\n            }\n            slot",
     ("a bulk IN of three packets, the last short",
      "a bulk IN of three qTDs, short in the second")),
    # sleep: LOST after a halt that ended before the fallback's
    (CORE, SLEEP,
     "        if (h != USB_OK) {\n            r = h;",
     "        if (h != USB_OK && r != USB_ERR_LOST) {\n            r = h;",
     "(20 viii) the halt made before the fallback's halt of a controller that did not run"),
    # sleep: the suspend's callbacks not asked of a deferred run
    (CORE, SLEEP,
     "        /* the callbacks of the transfers the suspend ended */\n        HsPollAfter(hc);\n",
     "",
     "(9) a held transfer ended by the suspend's halt"),
    # sleep: the marks set after the suspend's work
    (CORE, SLEEP,
     ("    EhciSleepMarks(Hc, USB_SLEEP_KEPT);\n    e->Suspending = 1;",
      "        r = SleepRefused(e);\n    }\n    HsUnlock(Hc, irql);\n    if (r == USB_OK) {\n"
      "        UsbLog(LOG_INFO, \"ehci: suspended"),
     ("    e->Suspending = 1;",
      "        r = SleepRefused(e);\n        EhciSleepMarks(Hc, USB_SLEEP_KEPT);\n    }\n"
      "    HsUnlock(Hc, irql);\n    if (r == USB_OK) {\n        UsbLog(LOG_INFO, \"ehci: suspended"),
     "(1) a device kept across D3hot to D0"),
    # sleep: the marks cleared before the resume's work
    (CORE, SLEEP,
     "    r = EhciResume(hc);\n",
     "    EhciCtlClearMarks(hc);\n    r = EhciResume(hc);\n",
     "(1) a device kept across D3hot to D0"),
)


if __name__ == "__main__":
    raise SystemExit(seam_mutations.main("ehcib", (SCHED, SPLIT, SLEEP, CONTRACT), MUTATIONS))
