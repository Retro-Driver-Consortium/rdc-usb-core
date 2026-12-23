#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
"""Require each altered copy to fail its EHCI queue case."""

import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent.parent
# The nested suite build alone can take two minutes; override on a slow host.
QUEUE_TIMEOUT = int(os.environ.get("RDCU_QUEUE_TEST_TIMEOUT", "600"))
MUTATIONS = (
    ("qh[6] &= TOK_TOGGLE | ((q->Stopped || q->TtPaused) ? TOK_HALTED : 0);",
     "qh[6] &= TOK_TOGGLE | (q->TtPaused ? TOK_HALTED : 0);",
     "cancel of reused qTD keeps the stalled overlay halted"),
    ("        if (q->TtPaused == EHCI_TT_RETRY) {\n            tog |= TOK_HALTED;\n        } else {",
     "        if (0) {\n        } else {",
     "refilled split queue stays halted while the TT table is full"),
    ("else if (!q->Stopped && ((p->TtHold & USB_TT_HELD) || ttRetry)) {",
     "else if (!q->Stopped && (p->TtHold & USB_TT_HELD)) {",
     "full TT table leaves survivors halted"),
    ("    if (!owed) {\n        return;\n    }\n    if (!QhUnlink(e, q)) {",
     "    if (!owed) {\n        return;\n    }\n    if (!q->TtPaused && !QhUnlink(e, q)) {",
     "only survivor resume needs a second doorbell after TT clear"),
    ("now - q->ProbeAt >= q->ProbeDelay", "now != q->ProbeAt",
     "one service interval does not owe a refresh"),
    ("QueueProbe(q, hc->FrameWatch.Last, FALSE);", "(void)hc;",
     "submit detects terminated overlay without a poll or unlink"),
    ("        prev->Hc[3] = x->Hc[3];\n", "",
     "second cancel skips the freed middle slot"),
    ("        ((volatile ULONG *)q->Td[slot])[2] = 0;\n        q->Free[q->FreeN++] = (UCHAR)slot;",
     "        q->Free[q->FreeN++] = (UCHAR)slot;",
     "cancel frees an inactive qTD"),
    ("                UsbTtClearReport(p);",
     "",
     "split cancel reports TT clear"),
    ("q->Qh[6] = (q->Qh[6] & TOK_TOGGLE) | TOK_HALTED;",
     "q->Qh[6] &= TOK_TOGGLE;",
     "split survivor cannot run before TT clear"),
    ("            q->Qh[6] &= TOK_TOGGLE;\n            HsOrder();",
     "            HsOrder();",
     "split requests run in order after TT clear"),
    ("FillTdX(q, slot, x, off, len, q->TdPhys[q->SlotNext[slot]], alt, token);",
     "(void)off; (void)alt; td[2] = token;",
     "refresh rebuilds the original qTD body"),
    ("            if (q->SlotNext[slot] == x->Hc[3]) {\n                token |= TOK_IOC;\n            }\n",
     "",
     "refresh rebuilds the original qTD body"),
    ("        qh[5] = td[1];",
     "        qh[5] = LINK_T;",
     "refresh restores overlay Alt"),
    ("            actual += q->TdLen[slot] - left;\n            if (tok & TOK_HALTED) {\n"
     "                status = TokenStatus(tok);\n                break;\n            }",
     "            if (tok & TOK_HALTED) {\n                status = TokenStatus(tok);\n"
     "                break;\n            }\n            actual += q->TdLen[slot] - left;",
     "single error counts bytes from the failing qTD"),
    ("    irql = HsLock(hc);\n    CheckQh(q);\n    for (x = p->Cur;",
     "    irql = HsLock(hc);\n    for (x = p->Cur;",
     "cancel harvests an already retired marked request"),
    ("if (n > q->FreeN) {",
     "if (n == 1 && q->FreeN == 0) q->Free[q->FreeN++] = q->Dummy;\n    if (n > q->FreeN) {",
     "full pool refuses next submit"),
    ("if (n > q->FreeN) {",
     "q->Td[q->Dummy][0] = 0;\n    if (n > q->FreeN) {",
     "BUSY preserves every descriptor"),
    ("while (q->Depth && !q->Stopped && (x = q->Pipe->Cur) != NULL",
     "while (q->Depth && !q->Stopped && (x = q->Pipe->Tail) != NULL",
     "queued completions preserve order and bytes"),
    ("HsOrder();\n    td[2] = token;",
     "td[2] = token;\n    HsOrder();",
     "old dummy body complete and Halted before order barrier"),
    ("HsOrder();\n    td[2] = token;",
     "td[3] = 0;\n    HsOrder();\n    td[3] = x->Phys;\n    td[2] = token;",
     "old dummy body complete and Halted before order barrier"),
    ("alt = x->DirIn ? q->TdPhys[q->Dummy] : LINK_T;",
     "alt = x->DirIn ? EHCP(x->Pipe->Dev->Hc)->StopTdPhys : LINK_T;",
     "alternate link reaches both successors"),
    ("if (current) {", "if (current || prev) {",
     "cancel preserves predecessor overlay token"),
    ("td[0] = after;", "(void)after;",
     "predecessor Next repaired"),
    ("td[1] = after;", "(void)after;",
     "predecessor Alt repaired"),
    ("qh[4] = after;\n    }\n    if (qh[5]", "(void)after;\n    }\n    if (qh[5]",
     "cancel repairs cached Next and Alt"),
    ("qh[5] = after;", "(void)after;",
     "cancel repairs cached Next and Alt"),
    ("if (!owed) {", "if (owed || !owed) {",
     "work refreshes a swallowed dummy once"),
    ("TOK_ACTIVE | TOK_HALTED | TOK_CERR3 |", "TOK_ACTIVE | TOK_HALTED |",
     "first-packet STALL completes with STALL"),
    ("if (slot >= 0) {\n        volatile ULONG *td",
     "slot = (int)q->Pipe->Cur->Hc[2];\n    if (slot >= 0) {\n        volatile ULONG *td",
     "re-check preserves hardware progress"),
    ("td[0] = td[1] = LINK_T;\n    td[2] = TOK_HALTED;",
     "td[0] = td[1] = LINK_T;\n    td[2] = 0;",
     "new dummy and alternate link published before order barrier"),
    ("if (!owed) {\n        return;\n    }\n    if (!QhUnlink(e, q)) {",
     "if (!owed) {\n        return;\n    }\n    irql = HsLock(hc);\n    owed = QhUnlink(e, q);"
     "\n    HsUnlock(hc, irql);\n    if (!owed) {",
     "refresh unlink and waits obey the lock contract"),
    ("if (!q->Depth) {\n        QhIdle(q, FALSE);",
     "if (q->Stopped || !q->Depth) {\n        QhIdle(q, FALSE);",
     "partial cancel leaves pipe Stopped"),
    ("q->Stopped = 1;", "q->Stopped = 0;",
     "halt with successors sets Stopped"),
    ("q->Depth = q->Stopped = q->RefreshOwed = 0;",
     "q->Depth = q->RefreshOwed = 0;",
     "empty queue clears Stopped"),
    ("if (UsbXferHold(hc, x)) {\n                    held++;",
     "if (UsbXferHold(hc, x)) {\n                    if (x->Complete) x->Complete(x);\n                    held++;",
     "client pages stay held until halt"),
    ("if (x->Marked && !x->HwOff) {", "if (!x->HwOff) {",
     "cancel survivors complete in order"),
    ("    HsUnlock(hc, irql);\n    /* the callbacks are a deferred run's, which a refresh has no other way\n       to ask for; a cancel's HwPart may ask as well, to no harm */\n    HsKick(hc);\n",
     "    HsUnlock(hc, irql);\n",
     "the callback of a request the refresh ended is asked for"),
)

def main():
    build = ROOT / "out"
    build.mkdir(exist_ok=True)
    env = os.environ.copy()
    for variable, fallback in (("RDCU_MSVC6", "MSVC600"), ("WATCOM", "watcom"),
                               ("RDCU_NASM", "nasm/nasm.exe")):
        env.setdefault(variable, str(ROOT / "tools" / fallback))

    with tempfile.TemporaryDirectory(prefix="queue-ehci-", dir=build) as folder:
        tree = Path(folder)
        scratch = tree / "tmp"
        scratch.mkdir()
        env["TEMP"] = env["TMP"] = str(scratch)
        for subdir in ("scripts", "src", "tests", "hostlib"):
            shutil.copytree(ROOT / subdir, tree / subdir)
        for index, (old, new, expected) in enumerate(MUTATIONS):
            relative, suite = "src/ehci/hcehci.c", "test_ehci_ct"
            path = tree / relative
            clean = path.read_bytes()
            old, new = (part.replace("\n", "\r\n").encode("ascii")
                        for part in (old, new))
            if clean.count(old) != 1:
                raise RuntimeError("Alteration anchor changed in " + relative)
            path.write_bytes(clean.replace(old, new))
            try:
                # Resolve the suite's relative include inside this copy even
                # when the compiler looks in its working directory first.
                run = subprocess.run(
                    ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass",
                     "-File", str(tree / "scripts/test-usb.ps1"), "-Suite", suite,
                     "-Rebuild", "-TestTimeout", "15", "-Out", str(tree / f"build-{index}")],
                    cwd=tree / "tests/host", env=env, capture_output=True, text=True, timeout=QUEUE_TIMEOUT,
                )
            finally:
                path.write_bytes(clean)
            msvc, sep, ow = run.stdout.partition(f"msvc6 {suite}: exit 1, 0 build warnings")
            if (run.returncode != 1 or not sep or
                    f"ow {suite}: exit 1, 0 build warnings" not in ow or
                    not all(any(expected in line and "FAIL" in line
                                for line in output.splitlines()) for output in (msvc, ow))):
                print(run.stdout, run.stderr)
                raise RuntimeError("Alteration survived or failed outside its case: " + expected)
            print("Rejected in both host builds: " + expected)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
