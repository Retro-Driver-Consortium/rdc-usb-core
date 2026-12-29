#!/usr/bin/env python3
"""Altered copies for test_xhci_streams_e2e (design record 0123): each breaks
one step of the cancel, the command timeout or the teardown of a streams
endpoint in a scratch copy of the tree, and a check of the suite must fail.
A fifth word of an entry is a line the run must also show, the
controller model's rule or the watchdog that is to catch it. -v shows the
first failing checks. Open Watcom (WATCOM set).

Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
"""
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CFG = "src/xhci/xhci_cfgctl.c"
ENUM = "src/xhci/xhci_enumctl.c"
XFER = "src/xhci/xhci_xfer.c"
RESET = "src/xhci/xhci_reset.c"
ADAPT = "src/xhci/xhci_adapt.c"
SUITE = "test_xhci_streams_e2e"

# The two request forms take two paths of xhci_cfgctl.c: RdcuXferCancelRequest
# the abort of the stream's pipe (hcdCfgAbortPaused), RdcuXferCancelOne the
# cancel service (hcdCfgCancelPipe); each is altered apart.
ABORT_REST = ("    marked = HcdIoPipeCancelAll(hc, pipe, usbd);\n"
              "    state = hcdCfgQuiesce(hc, dev, pipe, kind);\n")
ABORT_DEQ = "    if (state != XHCI_EP_STATE_DISABLED && !hcdCfgSetDequeue(hc, dev, pipe)) {\n"
ONE_REST = ("    state = hcdCfgQuiesce(hc, dev, pipe, XHCI_STREAM_KIND_KEEP);\n"
            "    if (state == XHCI_EP_STATE_RUNNING) {\n"
            "        return;                 /* left paused, as hcdCfgAbort */\n"
            "    }\n"
            "    if (!hcdCfgIsoFence(hc, pipe)) {")
ONE_DEQ = ("    if (move && state != XHCI_EP_STATE_DISABLED &&\n"
           "        !hcdCfgSetDequeue(hc, dev, pipe)) {")

ALTERED = (
    ("a cancel request that does not stop the endpoint", CFG, ABORT_REST,
     ABORT_REST.replace("hcdCfgQuiesce(hc, dev, pipe, kind)", "XHCI_EP_STATE_STOPPED")),
    ("a cancel of one that does not stop the endpoint", CFG, ONE_REST,
     ONE_REST.replace("hcdCfgQuiesce(hc, dev, pipe, XHCI_STREAM_KIND_KEEP)",
                      "XHCI_EP_STATE_STOPPED")),
    ("a cancel request with no Set TR Dequeue", CFG, ABORT_DEQ,
     ABORT_DEQ.replace("!= XHCI_EP_STATE_DISABLED", "== 99UL")),
    ("a cancel of one with no Set TR Dequeue", CFG, ONE_DEQ,
     ONE_DEQ.replace("state != XHCI_EP_STATE_DISABLED", "state == 99UL")),
    ("a cancel request's Set TR Dequeue for every stream", CFG, ABORT_DEQ,
     ABORT_DEQ.replace("(hc, dev, pipe)", "(hc, dev, hcdCfgEndpointOf(pipe))")),
    ("a cancel of one's Set TR Dequeue for every stream", CFG, ONE_DEQ,
     ONE_DEQ.replace("(hc, dev, pipe)", "(hc, dev, hcdCfgEndpointOf(pipe))")),
    ("the other stream not rung again", CFG,
     "if (p->Queue->Count != 0 && !p->Paused && !p->Closed &&",
     "if (p->Queue->Count == 0xFFFFUL && !p->Paused && !p->Closed &&"),
    ("a late event credited to the head transfer", XFER,
     "        ahead++;\n    }\n    if (owner == NULL) {\n        /* The trailing",
     "        ahead++;\n    }\n    if (owner == NULL) {\n        owner = queue->Head;\n"
     "        if (owner != NULL) {\n            reportedIndex = owner->LastIndex;\n        }\n"
     "    }\n    if (owner == NULL) {\n        /* The trailing"),
    ("a command timeout that asks no reset", RESET,
     "return claim->Reason == XHCI_WHY_CMD_NO_VERDICT &&",
     "return claim->Reason == 99UL && claim->Reason == XHCI_WHY_CMD_NO_VERDICT &&"),
    ("no Stop Endpoint before Disable Slot", ENUM,
     "    queued = hcdDciQueued(hc, dev, dci);\n",
     "    queued = hcdDciQueued(hc, dev, dci) & 0UL;\n"),
    ("the streams freed before Disable Slot", ENUM,
     "    done = hcdDisableSlotId(hc, slotId);\n    if (done == HCD_DISABLE_LEFT) {",
     "    HcdCfgDeviceGone(hc, dev);\n    done = hcdDisableSlotId(hc, slotId);\n"
     "    if (done == HCD_DISABLE_LEFT) {"),
    ("the stream memory never given back", CFG,
     "        XhciMemFree(st->Pipe[id]);\n    }\n    HcdStageStreamsClose(hc, st);\n"
     "    HcdDmaStreamFree(hc->Host, st->Layout.TotalBytes, st->Pa, st->Va);\n    XhciMemFree(st);\n}",
     "        XhciMemFree(st->Pipe[id]);\n    }\n    HcdStageStreamsClose(hc, st);\n"
     "    XhciMemFree(st);\n}"),
    ("a query answering seven streams more", CFG,
     "XHCI_STREAM_MAX_ENTRIES, &plan) != XHCI_STREAM_OK) {\n        return 0;\n    }\n"
     "    return plan.Streams;",
     "XHCI_STREAM_MAX_ENTRIES, &plan) != XHCI_STREAM_OK) {\n        return 0;\n    }\n"
     "    return plan.Streams + 7UL;"),
    ("a timed-out or aborted open freeing the block", CFG,
     "            st->Next = dev->StreamsRetired;\n            dev->StreamsRetired = st;\n"
     "            if (code != 0) {",
     "            hcdCfgStreamsFree(hc, st);\n            if (code != 0) {"),
    ("a failed close freeing the block", CFG,
     "        pipe->Streams = st;\n        XhciControllerLockRelease(&hc->Hc, oldIrql);\n"
     "        (VOID)hcdCfgFault(hc, dev);",
     "        XhciControllerLockRelease(&hc->Hc, oldIrql);\n        hcdCfgStreamsFree(hc, st);\n"
     "        (VOID)hcdCfgFault(hc, dev);"),
    ("an aborted close freeing the block", CFG,
     "        st->Dci = pipe->Dci;\n        st->Next = dev->StreamsRetired;\n"
     "        dev->StreamsRetired = st;\n        (VOID)hcdCfgFault(hc, dev);",
     "        hcdCfgStreamsFree(hc, st);\n        (VOID)hcdCfgFault(hc, dev);"),
    ("an open that does not pause the endpoint", CFG,
     "    HcdIoPipePause(hc, pipe);\n    if (hcdCfgAbortPaused(hc, dev, pipe, HCD_USBD_CANCELED,\n"
     "                          XHCI_STREAM_KIND_KEEP) !=",
     "    if (hcdCfgAbortPaused(hc, dev, pipe, HCD_USBD_CANCELED,\n"
     "                          XHCI_STREAM_KIND_KEEP) !="),
    ("an open that configures over a running endpoint", CFG,
     "    if (hcdCfgAbortPaused(hc, dev, pipe, HCD_USBD_CANCELED,\n"
     "                          XHCI_STREAM_KIND_KEEP) !=",
     "    if (dev == NULL && hcdCfgAbortPaused(hc, dev, pipe, HCD_USBD_CANCELED,\n"
     "                          XHCI_STREAM_KIND_KEEP) !=",
     "Configure Endpoint drops a running endpoint"),
    ("a teardown that does not look at the stream rings", ENUM,
     "        if (pipe->Streams->Pipe[sid]->Queue->Count != 0) {\n            queued = 1;",
     "        if (pipe->Streams->Pipe[sid]->Queue->Count != 0) {\n            queued |= 0;",
     "Disable Slot with work on a running endpoint"),
    ("a cancel on a closed pipe owed to the work entry", ADAPT,
     "    if (ph->Pipe->Closed || ph->Pipe->Device->Gone) {",
     "    if (ph->Pipe->Device->Gone) {",
     "a wait of the core's never ends"),
)


def main():
    listed = subprocess.run(["git", "-C", str(ROOT), "ls-files", "-co", "--exclude-standard", "-z"],
                            check=True, capture_output=True).stdout.decode().split("\0")
    missed = 0
    with tempfile.TemporaryDirectory() as scratch:
        tree = Path(scratch)
        for name in filter(None, listed):
            target = tree / name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(ROOT / name, target)
        for what, unit, old, new, *need in ALTERED:
            path = tree / unit
            original = path.read_bytes()
            was = old.replace("\n", "\r\n").encode()
            assert original.count(was) == 1, what
            path.write_bytes(original.replace(was, new.replace("\n", "\r\n").encode()))
            run = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                                  str(tree / "scripts" / "test-usb.ps1"), "-Compiler", "ow",
                                  "-Suite", SUITE], capture_output=True, text=True, errors="replace")
            path.write_bytes(original)
            # caught only by a check of the suite, not by a copy that did not build
            fails = [line.strip() for line in run.stdout.splitlines() if line.strip().startswith("FAIL ")]
            caught = (run.returncode != 0 and bool(fails) and "BUILD FAILED" not in run.stdout
                      and all(text in run.stdout for text in need))
            missed += not caught
            print("%s: %s" % (what, "caught" if caught else "NOT CAUGHT"), flush=True)
            if "-v" in sys.argv:
                for line in fails[:4] or run.stdout.splitlines()[:8]:
                    print("    " + line)
    print("%d altered copies, %d not caught" % (len(ALTERED), missed))
    return 1 if missed else 0


if __name__ == "__main__":
    sys.exit(main())
