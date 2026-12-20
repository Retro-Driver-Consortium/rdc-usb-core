#!/usr/bin/env python3
"""Require each altered copy to fail its UHCI queue case."""

import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent.parent
# The nested suite build alone can take two minutes; override on a slow host.
QUEUE_TIMEOUT = int(os.environ.get("RDCU_QUEUE_TEST_TIMEOUT", "600"))
MUTATIONS = (
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "if (n > q->FreeN)\n        return USB_ERR_BUSY;",
     "if (n > q->FreeN) {\n        q->Td[0][1] ^= TD_IOC;\n        return USB_OK;\n    }",
     "full pool refuses a fresh submit without callback"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "if (n > q->FreeN)\n        return USB_ERR_BUSY;",
     "if (n > q->FreeN) {\n        q->Td[0][0] = LINK_T;\n        return USB_ERR_BUSY;\n    }",
     "BUSY leaves every descriptor unchanged"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "        UsbXferDone(x, status, actual);\n        x = next;",
     "        if (next != NULL && !(q->Td[q->Chain[end]][1] & TD_ACTIVE))\n"
     "            UsbXferDone(next, status, actual);\n"
     "        UsbXferDone(x, status, actual);\n        x = next;",
     "one successful callback per request in order"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "    if (!q->Used)\n        q->Stopped = 0;\n    QueueRestart(q);",
     "    if (!q->Used)\n        q->Stopped = 0;",
     "poll restarts a lost append"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "q->TogQ = QueueRetoggle(q, end, q->Used, p->Toggle);",
     "q->TogQ = p->Toggle;",
     "successor toggle follows the short packet"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "toggle = QueueRetoggle(q, first, end, toggle);",
     "toggle ^= (end - first) & 1;",
     "first survivor has the device toggle"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "len, toggle, link, flags);", "len, toggle, link, flags | (p->DirIn ? TD_SPD : 0));",
     "SPD stops only an interior short"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "    QhUnlink(u, q);\n    irql = HsLock(hc);\n    if (UnlinkedFail",
     "    if (marked) {\n        q->Qh[1] = LINK_T;\n        HsSleepWhole(hc, 2);\n"
     "    } else {\n        QhUnlink(u, q);\n    }\n"
     "    irql = HsLock(hc);\n    if (UnlinkedFail",
     "cancel unlinks during its single retirement wait"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "    QhUnlink(u, q);\n    irql = HsLock(hc);\n    if (UnlinkedFail",
     "    if (!marked) {\n        q->Qh[1] = LINK_T;\n        HsSleepWhole(hc, 2);\n"
     "    } else {\n        QhUnlink(u, q);\n    }\n"
     "    irql = HsLock(hc);\n    if (UnlinkedFail",
     "cancel unlinks during its single retirement wait"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "        QueueReturn(q, first, end, (BOOLEAN)(shorted || status != USB_OK));",
     "        if (!shorted && status == USB_OK)\n            *element = LINK_T;\n"
     "        QueueReturn(q, first, end, (BOOLEAN)(shorted || status != USB_OK));",
     "poll leaves split element writeback alone"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "    q->Qh[1] = q->Stopped ? LINK_T : FirstActive(q);\n    HsOrder();\n    QhLinkLocked(u, q);",
     "    QhLinkLocked(u, q);\n    HsOrder();\n    q->Qh[1] = q->Stopped ? LINK_T : FirstActive(q);",
     "cancel publishes the repaired element before relink"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "return q->TdPhys[slot] | (q->Kind == 2 ? LINK_VF : 0);",
     "return q->TdPhys[slot] | LINK_VF;",
     "interrupt visit advances one TD"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "    HsOrder();\n    if (start) {\n        volatile ULONG *prev = q->Td[q->Chain[start - 1]];\n"
     "        prev[0] = QueueLink(q, q->Chain[start]);\n    }",
     "    if (start) {\n        volatile ULONG *prev = q->Td[q->Chain[start - 1]];\n"
     "        prev[0] = QueueLink(q, q->Chain[start]);\n    }\n    HsOrder();",
     "append leaves the old link untouched until the order barrier"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "            if (gap && kept)\n                q->Td[q->Chain[kept - 1]][0] = QueueLink(q, q->Chain[first]);",
     "",
     "remaining links bypass cancelled transfer"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "    if (gap && kept)\n        q->Td[q->Chain[kept - 1]][0] = LINK_T;\n",
     "",
     "cancelling the youngest terminates the surviving tail"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "            if (!x->HwOff)\n                x->Hc[0] -= first;",
     "            (void)x;",
     "poll rebases surviving transfer ranges"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "    q->Qh[1] = q->Stopped ? LINK_T : FirstActive(q);",
     "    q->Qh[1] = q->Stopped || !kept ? LINK_T : q->TdPhys[q->Chain[0]];",
     "survivor reachable after cancellation"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "        QueueReturn(q, first, end, (BOOLEAN)(shorted || status != USB_OK));",
     "        QueueReturn(q, first, end, FALSE);",
     "an interior short makes the transfer's unrun TDs inactive"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "            q->TogQ = QueueRetoggle(q, end, q->Used, p->Toggle);",
     "            if (shorted)\n                q->TogQ = QueueRetoggle(q, end, q->Used, p->Toggle);",
     "error retoggles the stopped successors from the device toggle"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "            x->HwOff = 1;\n            --q->Depth;",
     "            x->HwOff = 1;",
     "queue depth counts the surviving transfers"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "    if (UnlinkedFail(q)) {\n        HsUnlock(hc, irql);\n        return;\n    }\n",
     "",
     "cancel leaves the queue head unlinked after failure"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "    if (bounced && UnlinkedFail(q)) {\n        HsUnlock(d->Hc, irql);\n        return;\n    }\n",
     "",
     "a failure inside the unlink ends the read and leaves its queue head off the schedule"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "        return FALSE;\n    UhciFailPipe(q->Pipe);\n",
     "        return FALSE;\n",
     "failure ends the cancelled request once with IO"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "return q->TdPhys[slot] | (q->Kind == 2 ? LINK_VF : 0);",
     "return q->TdPhys[slot] | LINK_VF;",
     "Windows multi-packet interrupt: one TD per visit within an interrupt transfer"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "    QhUnlink(u, q);\n    irql = HsLock(hc);\n    if (UnlinkedFail",
     "    q->Qh[1] = LINK_T;\n    HsSleepWhole(hc, 2);\n    irql = HsLock(hc);\n    if (UnlinkedFail",
     "Windows bulk cancel: cancel unlinks during its single retirement wait"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "q->Stopped = (UCHAR)(status != USB_OK && end < q->Used);",
     "q->Stopped = 0;",
     "error leaves younger requests stopped"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "    q->Used = kept;\n    if (!kept)\n        q->Stopped = 0;",
     "    q->Used = kept;\n    q->Stopped = 0;",
     "partial cancellation keeps the pipe stopped"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "    q->Used = kept;\n    if (!kept)\n        q->Stopped = 0;",
     "    q->Used = kept;",
     "cancel that empties the queue clears Stopped"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "CancelQueue(UHCP(hc), (UQH *)Pipe->HcPriv, TRUE);",
     "CancelQueue(UHCP(hc), (UQH *)Pipe->HcPriv, FALSE);",
     "survivor reachable after cancellation"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "    HsUnlock(Hc, irql);\n}\n\nconst HCD_OPS UhciOps",
     "    HsUnlock(Hc, irql);\n"
     "    for (q = u->Skel[2].Next; q != NULL; q = q->Next) {\n"
     "        USB_XFER *x;\n"
     "        for (x = q->Pipe->Cur; x != NULL; x = x->QNext) {\n"
     "            if (x->Req != NULL)\n"
     "                RdcuSvcXferKept(Hc->Host, x->Req);\n"
     "        }\n"
     "    }\n}\n\nconst HCD_OPS UhciOps",
     "queued stop does not send a kept notice as well as a callback"),
)


def main():
    build = ROOT / "out"
    build.mkdir(exist_ok=True)
    env = os.environ.copy()
    for variable, fallback in (("RDCU_MSVC6", "MSVC600"), ("WATCOM", "watcom"),
                               ("RDCU_NASM", "nasm/nasm.exe")):
        env.setdefault(variable, str(ROOT / "tools" / fallback))

    with tempfile.TemporaryDirectory(prefix="queue-uhci-", dir=build) as folder:
        tree = Path(folder)
        for subdir in ("scripts", "src", "tests", "hostlib"):
            shutil.copytree(ROOT / subdir, tree / subdir)
        for relative, suite, old, new, expected in MUTATIONS:
            path = tree / relative
            clean = path.read_bytes()
            newline = "\r\n" if b"\r\n" in clean else "\n"
            old, new = (value.replace("\n", newline).encode("ascii")
                        for value in (old, new))
            if clean.count(old) != 1:
                raise RuntimeError("Alteration anchor changed in " + relative)
            path.write_bytes(clean.replace(old, new))
            try:
                run = subprocess.run(
                    ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass",
                     "-File", str(tree / "scripts/test-usb.ps1"), "-Suite", suite,
                     "-TestTimeout", "20", "-Rebuild"],
                    # The contract suite includes the core via ../../src.
                    cwd=tree / "tests/host", env=env, capture_output=True, text=True, timeout=QUEUE_TIMEOUT,
                )
            finally:
                path.write_bytes(clean)
            both_failed = all(f"{kit} {suite}: exit 1, 0 build warnings" in run.stdout
                              for kit in ("msvc6", "ow"))
            if (run.returncode != 1 or not both_failed or
                    sum(expected in line and "FAIL" in line
                        for line in run.stdout.splitlines()) < 2):
                print(run.stdout, run.stderr)
                raise RuntimeError("Alteration survived or failed outside its case: " + expected)
            print("Rejected in both host builds: " + expected)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
