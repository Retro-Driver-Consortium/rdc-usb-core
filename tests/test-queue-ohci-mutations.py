#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
"""Require each altered copy to fail its OHCI queue case."""

import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent.parent
# The nested suite build alone can take two minutes; override on a slow host.
QUEUE_TIMEOUT = int(os.environ.get("RDCU_QUEUE_TEST_TIMEOUT", "600"))
CORE = "src/ohci/hcohci.c"
MUTATIONS = (
    (CORE, "(head > first || (head == first && prev == NULL))",
     "(head >= first)",
     "predecessor's boundary halt without a condition code fails with I/O error"),
    (CORE, "    if (!q->Used && q->Stopped) {\n",
     "    if (q->Used > q->NTd && q->Stopped) {\n",
     "last stopped handoff leaves an idle ED with carry preserved"),
    (CORE, "            if (k == pos || k == end)\n                status = USB_ERR_IO;",
     "", "halt without a condition code ends the first request with I/O error"),
    (CORE, "start != done && n + 1 < idx",
     "start != done && n + 2 < idx",
     "exact room admits data and a ZLP with a dummy reserved"),
    (CORE, "if (n >= idx)\n            return USB_ERR_BUSY;",
     "if (n >= idx)\n            order[n] = q->Dummy;",
     "full queue refuses with no callback"),
    (CORE, "if (n >= idx)\n            return USB_ERR_BUSY;",
     "if (n >= idx) {\n            q->Td[q->Dummy][0] = TD_CC_NOTACC;\n            return USB_ERR_BUSY;\n        }",
     "refusal leaves every TD unchanged"),
    (CORE, "        UsbXferDone(X, status, actual);",
     "        UsbXferDone(next != NULL && pos > end ? next : X, status, actual);",
     "poll takes crossed boundaries in order"),
    (CORE, "EdTakeBack(q, pos, end);", "EdTakeBack(q, pos, q->Used);",
     "short preserves ownership of later TDs"),
    (CORE, "ed[2] = X->Hc[0] | (head & ED_CARRY)",
     "ed[2] = ed[1] | (head & ED_CARRY)", "bulk list continues after the short"),
    (CORE, "(q->Stopped ? ED_HALTED : 0);", "0;",
     "fault leaves successors halted"),
    (CORE, "        if (pos < end && !halted)",
     "        if ((head & ~0xFUL) != X->Hc[0] && !halted)",
     "poll takes crossed boundaries in order"),
    (CORE, "if (!q->Stopped && end < q->Used)\n                EdRefill(o, q);",
     "if (!q->Stopped && end < q->Used)\n                (void)o;",
     "bulk list continues after the short"),
    (CORE, "        q->Ed[0] &= ~ED_SKIP;\n        EdRefill(o, q);",
     "        q->Ed[0] &= ~ED_SKIP;",
     "bulk list resumes across cancel repair"),
    (CORE, "} else if (head < first) {\n                q->Td[q->Chain[first - 1]][2] = x->Hc[0];",
     "} else if (head < first) {\n                (void)first;",
     "bulk list resumes across cancel repair"),
    (CORE, "if (first <= head && head < end) {",
     "if (prev == NULL && first <= head && head < end) {",
     "bulk list resumes across cancel repair"),
    (CORE, "            if (prev != NULL)\n                prev->Hc[0] = x->Hc[0];",
     "            (void)prev;", "short skips the cancelled middle request"),
    (CORE, "    if (q->Used && q->Solo)\n        return USB_ERR_BUSY;\n",
     "", "retired solo part still bars a successor before handoff"),
    (CORE, "if (q->Used && (done < X->Length || (zlp && !addZlp) ||",
     "if (q->Used && ((zlp && !addZlp) ||", "parts-needing OUT waits for a nonempty queue"),
    (CORE, "            if (td[TD_OWN]) {\n                returned = FALSE;",
     "            if (td[TD_OWN] > 1) {\n                returned = FALSE;",
     "poll waits for ownership to return through the done queue"),
    (CORE, "ed[2] = X->Hc[0] | (head & ED_CARRY) | (q->Stopped ? ED_HALTED : 0);",
     "ed[2] = X->Hc[0] | (q->Stopped ? ED_HALTED : 0);",
     "short repair preserves the ED toggle carry"),
    (CORE, "q->Ed[2] = x->Hc[0] | (q->Ed[2] & (ED_CARRY | ED_HALTED));",
     "q->Ed[2] = x->Hc[0] | (q->Ed[2] & ED_CARRY);",
     "cancel repair preserves the hardware halt"),
    (CORE, "    if (!q->Used)\n        return;\n    head = ed[2];",
     "    if (!q->Used || q->Stopped)\n        return;\n    head = ed[2];",
     "stopped queue still harvests a retired predecessor"),
    (CORE, "HsOrder();\n    ed[1] = q->TdPhys[newDummy];",
     "ed[1] = q->TdPhys[newDummy];\n    HsOrder();",
     "append orders descriptors before publishing TailP"),
    (CORE, "budget && EdOutSteps(q, mp) +",
     "budget && (EdOutSteps(q, mp) & 0) +",
     "OUT budget applies across the ED"),
    (CORE, "    if (!q->Stopped) {\n        q->Ed[0] &= ~ED_SKIP;",
     "    if (q->Stopped) {\n        q->Stopped = 0;\n        q->Ed[2] &= ~ED_HALTED;\n    }\n"
     "    if (!q->Stopped) {\n        q->Ed[0] &= ~ED_SKIP;",
     "partial cancel leaves the queue stopped"),
    (CORE, "q->Stopped = (UCHAR)(status != USB_OK && end < q->Used);",
     "q->Stopped = (UCHAR)(status != USB_OK && end < q->Used && q->Kind == 0);",
     "fault leaves successors halted"),
    (CORE, "    if (!q->Used) {\n        EdSkipRest(q);\n        q->Stopped = 0;",
     "    if (!q->Used) {\n        EdSkipRest(q);\n        q->Ed[2] |= q->Stopped ? ED_HALTED : 0;",
     "empty cancel leaves an idle ED"),
    (CORE, "            if (!x->Marked) {",
     "            x->Marked = 1;\n            if (!x->Marked) {",
     "cancel ends only its marked request"),
    (CORE, "            if (Proven) {\n                EdTakeBack(",
     "            if (Proven) {\n"
     "                if (q->Pipe->Cur != NULL && q->Pipe->Cur->Req != NULL)\n"
     "                    RdcuSvcXferKept(Hc->Host, q->Pipe->Cur->Req);\n"
     "                EdTakeBack(",
     "stop completes each queued request once"),
)


def main():
    build = ROOT / "out"
    build.mkdir(exist_ok=True)
    env = os.environ.copy()
    for variable, fallback in (("RDCU_MSVC6", "MSVC600"), ("WATCOM", "watcom"),
                               ("RDCU_NASM", "nasm/nasm.exe")):
        env.setdefault(variable, str(ROOT / "tools" / fallback))

    with tempfile.TemporaryDirectory(prefix="queue-ohci-", dir=build) as folder:
        tree = Path(folder)
        for subdir in ("scripts", "src", "tests", "hostlib"):
            shutil.copytree(ROOT / subdir, tree / subdir)
        for relative, old, new, expected in MUTATIONS:
            suite = "test_ohci_ct"
            path = tree / relative
            clean = path.read_bytes()
            ending = "\r\n" if b"\r\n" in clean else "\n"
            old, new = (part.replace("\n", ending).encode("ascii")
                        for part in (old, new))
            if clean.count(old) != 1:
                raise RuntimeError("Alteration anchor changed in " + relative)
            path.write_bytes(clean.replace(old, new))
            try:
                run = subprocess.run(
                    ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass",
                     "-File", str(tree / "scripts/test-usb.ps1"), "-Suite", suite, "-TestTimeout", "10"],
                    cwd=tree / "tests" / "host", env=env, capture_output=True, text=True, timeout=QUEUE_TIMEOUT,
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
