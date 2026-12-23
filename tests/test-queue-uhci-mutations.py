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
     "    if (!q->Depth)\n        q->Stopped = 0;\n    QueueRestart(q);",
     "    if (!q->Depth)\n        q->Stopped = 0;",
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
     "        QueueReturn(q, first, end, (BOOLEAN)(shorted || status != USB_OK));\n        first = end;",
     "        if (!shorted && status == USB_OK)\n            *element = LINK_T;\n"
     "        QueueReturn(q, first, end, (BOOLEAN)(shorted || status != USB_OK));\n        first = end;",
     "poll leaves split element writeback alone"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "    q->Qh[1] = q->Stopped ? LINK_T : FirstActive(q);\n    HsOrder();\n    QhLinkLocked(u, q);",
     "    QhLinkLocked(u, q);\n    HsOrder();\n    q->Qh[1] = q->Stopped ? LINK_T : FirstActive(q);",
     "cancel publishes the repaired element before relink"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "return q->TdPhys[slot] | (q->Kind == 2 ? LINK_VF : 0);",
     "return q->TdPhys[slot] | LINK_VF;",
     ("interrupt visit advances one TD", "interrupt parts run one packet per expected visit")),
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
     "        QueueReturn(q, first, end, (BOOLEAN)(shorted || status != USB_OK));\n        first = end;",
     "        QueueReturn(q, first, end, FALSE);\n        first = end;",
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
     "    q->Used = kept;\n    if (!q->Depth)\n        q->Stopped = 0;",
     "    q->Used = kept;\n    q->Stopped = 0;",
     "partial cancellation keeps the pipe stopped"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "    q->Used = kept;\n    if (!q->Depth)\n        q->Stopped = 0;",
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
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "if (q->Kind != 0)\n            return USB_ERR_PARAM;",
     "if (n > q->NTd)\n            return USB_ERR_PARAM;",
     "72-byte interrupt request accepted"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "                    QueueBuild(q, x, n, total, x->Hc[2]);",
     "                    if (!n)\n                        QueueBuild(q, x, n, total, x->Hc[2]);",
     "interrupt parts run one packet per expected visit"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "&& !unlinked && *element != LINK_T)", "&& !unlinked && *element == 0)",
     "split interrupt writeback prevents premature TD reuse"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "ULONG toggle = start ? q->TogQ : p->Toggle;",
     "ULONG toggle = done ? 0 : start ? q->TogQ : p->Toggle;",
     "interrupt toggle follows DATA1 across parts"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "        q->Solo = 1;", "        q->Solo = 0;",
     ("held interrupt stays ordered through the final part",
      "final part refuses a fresh hardware submit")),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "if (p->DirIn && i + 1 < total)",
     "if (p->DirIn && i + 1 < total && i + 1 < n)",
     "nonfinal interrupt result holds the element"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "if (p->DirIn && i + 1 < total)",
     "if (p->DirIn && (i + 1 < total || (q->Solo && i + 1 == total)))",
     "final short advances the element"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "if (!q->Cancelling && !x->Marked && hc->Running",
     "if (!x->Marked && hc->Running",
     "interrupt cancel aborts once without a new part"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "                    QueueBuild(q, x, n, total, x->Hc[2]);",
     "                    ++q->Depth;\n                    QueueBuild(q, x, n, total, x->Hc[2]);",
     "interrupt depth counts the owner once"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "            x->Hc[2] += actual;",
     "            x->Hc[2] += actual;\n            if (x->Hc[2] == x->Length)\n                x->Hc[3] = 0;",
     "interrupt ZLP has its own visit"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "            if (q->Solo) {\n                q->Pipe->Toggle = (UCHAR)toggle;",
     "            if (q->Solo) {\n                q->Pipe->Toggle = 0;",
     ("interrupt cancel preserves the next device toggle",
      "first TD after interrupt cancel uses the next device toggle")),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "if (q->Depth || q->Cancelling)", "if (q->Depth)",
     "cancel wait refuses a new multipart interrupt"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "                    q->Depth = 0;\n                    q->Solo = 0;",
     "                    q->Depth = 0;",
     "proven retire clears interrupt owner and depth"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "if (q != NULL && q->Solo)", "if (q->Solo)",
     "failure leaves the detached interrupt queue alone"),
    # record 0055, section 11: the control chain sized per transfer
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "#define UHCI_CONTROL_TDS (UHCI_MAX_XFER / UHCI_CTL_MIN_PACKET + 2)",
     "#define UHCI_CONTROL_TDS ((USB_DEV_DATA_MAX + 7) / 8 + 2)",
     "the control pipe holds 4,096 bytes of eight-byte packets"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "#define QH_TD_SIZE(q)   ((q)->Kind == 1 ? UHCI_CTL_TD_SIZE : TD_SIZE)",
     "#define QH_TD_SIZE(q)   TD_SIZE",
     "control TDs are 32-byte blocks of the pool"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "UHCI_DMA_PAGES(UHCI_CONTROL_TDS * UHCI_CTL_TD_SIZE)",
     "UHCI_DMA_PAGES(UHCI_CONTROL_TDS * TD_SIZE)",
     "UHCI DMA admission"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "        toggle ^= 1;\n        done += len;\n    }\n    X->Hc[0] = done;",
     "        done += len;\n    }\n    X->Hc[0] = done;",
     "data toggles alternate from DATA1 along the chain"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "        q->Td[i][0] = q->TdPhys[i + 1] | LINK_VF;",
     "        q->Td[i][0] = q->TdPhys[i + 1];",
     "each TD linked depth first to the next"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "               X->DirIn ? TD_SPD : 0);",
     "               0);",
     "SPD keeps the element on the short TD"),
    ("src/uhci/hcuhci.c", "test_uhci_ct",
     "    if (u->IrqBuilt) {\n        q->Td[n][1] |= TD_IOC;\n    }",
     "",
     "IOC on STATUS alone when built"),
    ("src/common/rdcudev.c", "test_uhci_ct",
     "    ULONG m = 65535;\n\n    /* never above",
     "    ULONG m = 65535;\n\n    if (D->Hc->Type == HC_UHCI && D->Ep0.MaxPacket != 0 && 256UL * D->Ep0.MaxPacket < m) {\n"
     "        m = 256UL * D->Ep0.MaxPacket;\n    }\n    /* never above",
     "MaxControl: UHCI's largest transfer at every packet size"),
    ("src/common/rdcudev.c", "test_uhci_ct",
     "    if (hc->DoneHead != NULL) {\n        ended = TRUE;\n    }\n",
     "",
     "the callback of a request ended during its cancel is asked for"),
)


def main():
    build = Path(tempfile.gettempdir())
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
            cases = (expected,) if isinstance(expected, str) else expected
            readings = run.stdout.splitlines()
            start = 0
            both_failed = run.returncode == 1
            for kit in ("msvc6", "ow"):
                summary = f"{kit} {suite}: exit 1, 0 build warnings"
                if summary not in readings[start:]:
                    both_failed = False
                    break
                end = readings.index(summary, start)
                if any(not any(case in line and "FAIL" in line
                               for line in readings[start:end]) for case in cases):
                    both_failed = False
                    break
                start = end + 1
            if not both_failed:
                print(run.stdout, run.stderr)
                raise RuntimeError("Alteration survived or failed outside its case: " + ", ".join(cases))
            print("Rejected in both host builds: " + ", ".join(cases), flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
