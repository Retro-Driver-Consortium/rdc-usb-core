#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
"""Build altered copies and require each one to fail its placement fixture."""

import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent.parent
ALIGN = "test_xhci_packetalign"
ADAPT = "test_xhci_adapt"
MUTATIONS = (
    ("stream cap 512", ALIGN, "xhci_xpipe.h", "XHCI_XPIPE_STREAM_ELEMENTS 511UL",
     "XHCI_XPIPE_STREAM_ELEMENTS 512UL", "stream planner respects 511 TRBs"),
    ("copied first TD Size", ALIGN, "xhci_xfer.c",
     "first->Status = (first->Status & ~(XHCI_TRB_LENGTH_MASK | sizeMask)) |\n"
     "        plan->SplitLength |\n"
     "        XHCI_TRB_TD_SIZE(xhciXferTdSize(request->TdSizeForm,\n"
     "                                        request->TransferLength,\n"
     "                                        plan->Prefix, plan->SplitLength,\n"
     "                                        request->MaxPacketSize));",
     "first->Status = (first->Status & ~XHCI_TRB_LENGTH_MASK) | plan->SplitLength;",
     "split TD Size first half"),
    ("copied second TD Size", ALIGN, "xhci_xfer.c",
     "second->Status = (second->Status & ~(XHCI_TRB_LENGTH_MASK | sizeMask)) |\n"
     "        length |\n"
     "        XHCI_TRB_TD_SIZE(xhciXferTdSize(request->TdSizeForm,\n"
     "                                        request->TransferLength,\n"
     "                                        plan->Prefix + length, length,\n"
     "                                        request->MaxPacketSize));",
     "second->Status = (second->Status & ~XHCI_TRB_LENGTH_MASK) | length;",
     "split TD Size second half"),
    ("packet-only placement", ALIGN, "xhci_xfer.c",
     "request->MaxPacketSize * (request->MaxBurstSize + 1UL),",
     "request->MaxPacketSize,", "SuperSpeed split on sixteen programmed packets"),
    ("pad chains Link", ALIGN, "xhci_ring.c", "if (source->Control & XHCI_TRB_CH) {",
     "if ((source->Control & XHCI_TRB_CH) ||\n"
     "            XHCI_TRB_GET_TYPE(source->Control) == XHCI_TRB_TYPE_NOOP) {",
     "pad leaves Link Chain clear"),
    ("cancel leaves Link chained", ALIGN, "xhci_ring.c",
     "ring->Base[ring->Trbs - 1].Control &= ~XHCI_TRB_CH;",
     "ring->Base[ring->Trbs - 1].Control |= XHCI_TRB_CH;", "rewrite clears Link chain"),
    ("mid-burst crossing", ALIGN, "xhci_xfer.c", "boundary = end - end % mbp;",
     "boundary = end;", "split at burst boundary"),
    ("pad count", ALIGN, "xhci_xfer.c", "transfer->PadCount = placement.PadCount;",
     "transfer->PadCount = 0;", "over cap uses leading pad"),
    ("pad bytes", ALIGN, "xhci_xfer.c",
     "return 1;           /* position evidence without a data residue */",
     "walk->BytesTransferred = XHCI_TRB_GET_RESIDUAL(eventDw2);\n            return 1;",
     "pad stop event is never bytes"),
    ("cap plus one", ALIGN, "xhci_xfer.h", "(XhciRingCapacity(ring) + 1UL)",
     "(XhciRingCapacity(ring) + 3UL)", "ordinary cap is 31"),
    ("cap minus one", ALIGN, "xhci_xfer.h", "(XhciRingCapacity(ring) + 1UL)",
     "(XhciRingCapacity(ring) - 1UL)", "ordinary cap is 31"),
    ("burst-sized stream reserve chunk", "test_xhci_stagecopy", "xhci_staging.c",
     "    mps = pipe->MaxPacketSize;",
     "    mps = pipe->MaxPacketSize * (pipe->Ep.MaxBurstSize + 1UL);",
     "stream page reserve guarantees progress"),
    ("suspend ignores head pads", "test_xhci_suspedge", "xhci_suspedge.c",
     "(index != head->FirstIndex && !XhciXferNormalPadAt(head, index))",
     "index != head->FirstIndex", "interior head pad is untouched"),
    ("stage counts one TRB per slab", "test_xhci_stagecopy", "xhci_staging.c",
     "cap = XhciXferNormalCap(pipe->Ring) / 2UL;",
     "cap = XhciXferNormalCap(pipe->Ring);", "stage accounts for two TRBs per slab"),
    ("direct chunk ignores page cap", "test_xhci_plan", "xhci_xferio.c",
     "if (pages > cap) {\n            pages = cap;",
     "if (pages > cap) {\n            pages = hc->MapGrant;",
     "page cap and packet boundary at the end of the TD"),
    ("split exceeds cap", ALIGN, "xhci_xfer.c",
     "boundary > prefix && count + split <= cap &&",
     "boundary > prefix &&", "over cap uses leading pad"),
    ("planner ignores available room", ALIGN, "xhci_xfer.c",
     "plan->Pads + plan->TrbCount > room",
     "plan->Pads + plan->TrbCount > usable || room == 0", "placement status"),
    ("stop misses head pad", ALIGN, "xhci_xfer.c",
     "XhciXferNormalPadAt(walk, index) ||\n            xhciXferRangeContains",
     "xhciXferRangeContains", "stop locates head at its pad"),
    ("stop misses pad after earlier TD", ALIGN, "xhci_xfer.c",
     "XhciXferNormalPadAt(walk, index) ||\n                    xhciXferIsoPadAt",
     "xhciXferIsoPadAt", "stop locates survivor"),
    ("stop drops passed count on later pad", ALIGN, "xhci_xfer.c",
     "                    place->Passed = passed;\n"
     "                    place->Stopped = walk;",
     "                    place->Stopped = walk;", "later pad preserves passed TD count"),
    ("finish group skips successor pad", ALIGN, "xhci_xfer.c",
     "XhciXferHeadIndex(queue->Head)", "queue->Head->FirstIndex",
     "finish group resumes at successor pad"),
    ("wide pump ignores stream count", "test_xhci_promote", "xhci_xferio.c",
     "(!hc->Hc.PacketAlign || w->Count <= cap)", "w->Count != 0",
     "expected number of wide TDs"),
    ("wide pump omits explicit cap", "test_xhci_promote", "xhci_xferio.c",
     "nreq.MaxDataTrbs = pipe->BigRing ? cap : 0;", "nreq.MaxDataTrbs = 0;",
     "wide submission passes the data cap to the engine"),
    ("pipeline IN stream TDs", "test_xhci_promote", "xhci_xferio.c",
     "limit = (x->In && pipe->BigRing) ? 1UL : 2UL;\n"
     "    while (!x->Rec.NoMore && XhciXpipeOnRing(&x->Rec) < limit &&",
     "limit = 2UL;\n"
     "    while (!x->Rec.NoMore && XhciXpipeOnRing(&x->Rec) < limit &&",
     "IN stream keeps one TD in flight"),
    ("serialize fallback IN stream TDs", "test_xhci_promote", "xhci_xferio.c",
     "limit = (x->In && pipe->BigRing) ? 1UL : 2UL;",
     "limit = x->In ? 1UL : 2UL;", "fallback IN stream pipelines two TDs"),
    ("discard wide TD status", "test_xhci_promote", "xhci_xferio.c",
     "t->BytesTransferred, t->UsbdStatus, removed);",
     "t->BytesTransferred, XHCI_USBD_STATUS_SUCCESS, removed);",
     "stall IN stream keeps the stall status"),
    ("refill after short", "test_xhci_promote", "xhci_xpipe.c",
     "flags |= XHCI_XPIPE_F_SEALED;",
     "flags |= XHCI_XPIPE_F_SEALED | XHCI_XPIPE_F_REFILL;",
     "short IN stream queues no refill"),
    ("allocate slice with alignment off", "test_xhci_wideopen", "xhci_xferio.c",
     "(hc->Hc.PacketAlign ? (ULONG)sizeof(struct _HCD_WIDE_LIST) : 0UL));",
     "(ULONG)sizeof(struct _HCD_WIDE_LIST));", "alignment off requests the legacy pool size"),
    ("placement forced on", ALIGN, "xhci_xfer.c",
     "if (request->PacketAlign) {\n        ULONG usable;",
     "if (1) {\n        ULONG usable;", "disabled accepts old layout"),
    ("cancel skips pad", ALIGN, "xhci_xfer.c", "XhciXferHeadIndex(survivor)",
     "survivor->FirstIndex", "cancel resumes at survivor's first pad"),
    ("dequeue cycle", ALIGN, "xhci_ring.c",
     "if (ring->Dequeue > ring->Enqueue) {\n        return ring->Cycle ^ 1UL;",
     "if (ring->Dequeue > ring->Enqueue) {\n        return ring->Cycle;",
     "Set TR Dequeue keeps pad cycle"),
    ("dequeue stream", "test_x98_cfgdeq", "xhci_cfgctl.c",
     "pipe->StreamId, pa, dcs,", "pipe->StreamId + 1UL, pa, dcs,",
     "pad stream ID transmitted"),
    ("listed table loses uPD720202", ADAPT, "xhci_adapt.c",
     "{ 0x1912, 0x0015 }      /* Renesas uPD720202 */",
     "{ 0x1912, 0x0016 }      /* Renesas uPD720202 */", "packet align latched"),
    ("value 1 on every controller", ADAPT, "xhci_adapt.c",
     "if (mode == RDCU_START_XHCI_RULE_ALL) {",
     "if (mode != RDCU_START_XHCI_RULE_OFF) {", "packet align latched"),
    ("value 2 on listed controllers only", ADAPT, "xhci_adapt.c",
     "    if (mode == RDCU_START_XHCI_RULE_ALL) {\n"
     "        return 1;\n    }\n"
     "    if (mode != RDCU_START_XHCI_RULE_LISTED) {",
     "    if (mode != RDCU_START_XHCI_RULE_LISTED &&\n"
     "        mode != RDCU_START_XHCI_RULE_ALL) {", "packet align latched"),
    ("listed match ignores vendor", ADAPT, "xhci_adapt.c",
     "if (id->Vendor == xhciAdaptRuleListed[i].Vendor &&\n"
     "            id->Device",
     "if (id->Device", "packet align latched"),
    ("listed match ignores device", ADAPT, "xhci_adapt.c",
     " &&\n            id->Device == xhciAdaptRuleListed[i].Device) {", ") {",
     "packet align latched"),
    ("packet align judges the start's identity", ADAPT, "xhci_adapt.c",
     "RDCU_SET_XHCI_PACKET_ALIGN_DEFAULT),\n        &obj->Id);",
     "RDCU_SET_XHCI_PACKET_ALIGN_DEFAULT),\n        &start->Id);",
     "packet align latched"),
    ("doorbell judges the start's identity", ADAPT, "xhci_adapt.c",
     "RDCU_SET_XHCI_DOORBELL_READBACK_DEFAULT),\n        &obj->Id);",
     "RDCU_SET_XHCI_DOORBELL_READBACK_DEFAULT),\n        &start->Id);",
     "doorbell readback latched"),
    ("packet align default on every controller", ADAPT, "xhci_adapt.c",
     "RDCU_SET_XHCI_PACKET_ALIGN_DEFAULT),\n        &obj->Id);",
     "RDCU_START_XHCI_RULE_ALL),\n        &obj->Id);",
     "packet align latched"),
    ("doorbell default on every controller", ADAPT, "xhci_adapt.c",
     "RDCU_SET_XHCI_DOORBELL_READBACK_DEFAULT),\n        &obj->Id);",
     "RDCU_START_XHCI_RULE_ALL),\n        &obj->Id);",
     "doorbell readback latched"),
    ("value above 2 kept", ADAPT, "../common/rdcustart.h",
     "start->Settings[index].Value <= RDCU_START_XHCI_RULE_ALL) {",
     "start->Settings[index].Value != 0UL - 1UL) {", "packet align latched"),
    ("invalid value read", ADAPT, "../common/rdcustart.h",
     "State == RDCU_SET_FOUND &&\n        start->Settings[index].Value <=",
     "State != RDCU_SET_ABSENT &&\n        start->Settings[index].Value <=",
     "packet align latched"),
    ("absent reads as off", ADAPT, "../common/rdcustart.h",
     "    return defaultValue;",
     "    return defaultValue & RDCU_START_XHCI_RULE_OFF;",
     "packet align latched"),
    ("shared layer keeps a value above 2", "test_ctlcommon",
     "../common/rdcustart.h",
     "start->Settings[index].Value <= RDCU_START_XHCI_RULE_ALL) {",
     "start->Settings[index].Value != 0UL - 1UL) {",
     "a rule's value above 2 is the default"),
    ("value above 2 not logged", ADAPT, "xhci_adapt.c",
     "                     start->Settings[index].Value);\n"
     "        RdcuLogPut(line);",
     "                     start->Settings[index].Value);",
     "packet align above 2 logged once"),
    ("packet align kept from the start before", ADAPT, "xhci_adapt.c",
     "    ext->PacketAlign = xhciAdaptRuleOn(\n"
     "        RdcuStartXhciSetting(start, RDCU_SET_XHCI_PACKET_ALIGN,\n"
     "                             RDCU_SET_XHCI_PACKET_ALIGN_DEFAULT),\n"
     "        &obj->Id);\n",
     "    {\n"
     "        static PVOID keptFor;\n"
     "        static ULONG kept;\n"
     "        ext->PacketAlign = keptFor == (PVOID)obj ? kept : "
     "xhciAdaptRuleOn(\n"
     "            RdcuStartXhciSetting(start, RDCU_SET_XHCI_PACKET_ALIGN,\n"
     "                                 RDCU_SET_XHCI_PACKET_ALIGN_DEFAULT),\n"
     "            &obj->Id);\n"
     "        keptFor = (PVOID)obj;\n"
     "        kept = ext->PacketAlign;\n"
     "    }\n",
     "each start judges its settings afresh: packet align latched"),
    ("value above 2 logged once only", ADAPT, "xhci_adapt.c",
     "                                   char *line, ULONG bytes)\n"
     "{\n"
     "    if (RdcuStartHasXhciSettings(start) &&\n",
     "                                   char *line, ULONG bytes)\n"
     "{\n"
     "    static ULONG noted;\n"
     "\n"
     "    if (RdcuStartHasXhciSettings(start) &&\n"
     "        (noted & (1UL << index)) != 0) {\n"
     "        return;\n"
     "    }\n"
     "    if (RdcuStartHasXhciSettings(start) &&\n"
     "        start->Settings[index].Value > RDCU_START_XHCI_RULE_ALL) {\n"
     "        noted |= 1UL << index;\n"
     "    }\n"
     "    if (RdcuStartHasXhciSettings(start) &&\n",
     "each start judges its settings afresh: packet align above 2 logged once"),
)


def run(tree, env, suite):
    return subprocess.run(
        ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass",
         "-File", str(tree / "scripts/test-usb.ps1"), "-Suite", suite,
         "-Rebuild", "-TestTimeout", "20"],
        cwd=tree, env=env, capture_output=True, text=True, timeout=240,
    )


def main(mutations=MUTATIONS):
    out = ROOT / "out"
    out.mkdir(exist_ok=True)
    env = os.environ.copy()
    env.setdefault("RDCU_MSVC6", str(ROOT / "tools/MSVC600"))
    env.setdefault("WATCOM", str(ROOT / "tools/watcom"))
    with tempfile.TemporaryDirectory(prefix="xhci-packetalign-", dir=out) as folder:
        tree = Path(folder)
        scratch = tree / "tmp"
        scratch.mkdir()
        env["TEMP"] = env["TMP"] = str(scratch)
        for subdir in ("scripts", "src", "tests", "hostlib"):
            shutil.copytree(ROOT / subdir, tree / subdir)
        for suite in dict.fromkeys(case[1] for case in mutations):
            result = run(tree, env, suite)
            if result.returncode != 0 or not all(
                f"{kit} {suite}: exit 0, 0 build warnings" in result.stdout
                for kit in ("msvc6", "ow")
            ):
                print(result.stdout, result.stderr)
                raise RuntimeError("Baseline failed: " + suite)
        for name, suite, file, old, new, assertion in mutations:
            path = tree / "src/xhci" / file
            clean = path.read_bytes()
            old, new = (s.replace("\n", "\r\n").encode("ascii") for s in (old, new))
            if clean.count(old) != 1:
                raise RuntimeError("Alteration anchor changed: " + name)
            path.write_bytes(clean.replace(old, new))
            result = run(tree, env, suite)
            path.write_bytes(clean)
            msvc, marker, ow = result.stdout.partition(f"msvc6 {suite}: exit 1, 0 build warnings")
            if (result.returncode != 1 or not marker or
                    f"ow {suite}: exit 1, 0 build warnings" not in ow or
                    not all(any(assertion in line and "FAIL" in line
                                for line in output.splitlines())
                            for output in (msvc, ow))):
                print(result.stdout[-12000:], result.stderr)
                raise RuntimeError("Alteration survived or failed outside its fixture: " + name)
            shutil.rmtree(tree / "out" / "usb-test")
            print("Rejected in both host builds: " + name, flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
