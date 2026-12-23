#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
"""Require each altered copy to fail its queue, halt or withdrawal case."""

import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent.parent
# The nested suite build alone can take two minutes; override on a slow host.
QUEUE_TIMEOUT = int(os.environ.get("RDCU_QUEUE_TEST_TIMEOUT", "600"))
MUTATIONS = (
    ("src/xhci/xhci_adapt.c", "test_xhci_adapt",
     "== RDCU_WAIT_CANCELLED &&\n        ext->StopHaltWait == XHCI_STOP_HALT_ACTIVE",
     ">= RDCU_WAIT_ELAPSED &&\n        ext->StopHaltWait == XHCI_STOP_HALT_ACTIVE",
     "WDM orderly stop preserves the halt sleeps"),
    ("src/xhci/xhci_init.c", "test_xhci_adapt",
     "ext->StopHaltWait = XHCI_STOP_HALT_ACTIVE;",
     "ext->StopHaltWait = XHCI_STOP_HALT_NONE;",
     "WDM surprise removal makes exactly three cancelled halt sleeps whole"),
    ("src/xhci/xhci_init.c", "test_xhci_adapt",
     "if (wholeHalt)\n        ext->StopHaltWait = XHCI_STOP_HALT_NONE;",
     "/* leave the halt marker set */",
     "WDM suspend under GONE adds no whole-sleep stalls"),
    ("src/xhci/xhci_adapt_off.c", "test_xhci_adapt",
     "obj->RemovalNotSignalled = 1;",
     "obj->RemovalNotSignalled = 0;",
     "RDCUMSBV.VXD polls Gone withdrawal tickets"),
    ("src/common/rdcudev.c", "test_ctdev",
     "if (queued && r == USB_ERR_BUSY && P->Cur != x)",
     "if (queued && r == USB_ERR_BUSY && P->Cur == x)",
     "BUSY request stays at the head of the held list"),
    ("src/common/rdcudev.c", "test_ctdev",
     "(!marked || x->HwOff || (!canCancel && !hc->DmaKept))",
     "TRUE",
     "late mark requires a second hardware pass"),
    ("src/common/rdcudev.c", "test_ctdev",
     "(!marked || x->HwOff || (!canCancel && !hc->DmaKept))",
     "(!marked || x->HwOff)",
     "queued cancel without hardware ends the marked request"),
    ("src/common/rdcudev.c", "test_ctdev",
     "if (hc->DoneHead != NULL) {\n        ended",
     "if (hc->DoneHead != NULL && hc->Closed) {\n        ended",
     "a deferred run is asked for the transfer the cancel found ended"),
    ("src/common/rdcudev.c", "test_ctdev",
     "x->Gated = 1;", "/* leave the request ungated */",
     "cancel of a BUSY re-held request needs no hardware pass"),
    ("src/common/rdcudev.c", "test_ctdev",
     "P->HeldTail = x;", "/* leave the tail empty */",
     "a later hold follows the sole BUSY request"),
    ("src/common/usbxfer.c", "test_ctdev",
     "Xfer->HwOff = 0;", "/* retain the previous hardware detach flag */",
     "submit clears the previous hardware detach flag"),
    ("src/include/usbhsvc.h", "test_qfake",
     "(void)RdcuSvcAtomicXchg(&word, 0);", "(void)word;",
     "capture.Hits == 1"),
    ("tests/host/qfake_uhci.h", "test_qfake",
     "u->Qh[1] = u->Link;", "u->Qh[1] = u->Qh[1] == 1 ? 1 : u->Link;",
     "qh[1] == 0x40"),
    ("tests/host/qfake_ohci.h", "test_qfake",
     "td[2] = o->DoneHead;", "td[2] = address;",
     "Td[1][2] == 0x20"),
    ("tests/host/qfake_ehci.h", "test_qfake",
     "qh[4] = qh[5];", "qh[4] = td[1];",
     "qh[4] == 0x60 && (Td[0][2] >> 16) == 6"),
    ("tests/host/qfake_ehci.h", "test_qfake",
     "short_packet && !(status & 0x40) && !(qh[5] & 1)",
     "short_packet && !(status & 0x40)",
     "qh[4] == 0x40 && QfakeEhciFetch(&e) && qh[3] == 0x40"),
    ("src/common/rdcudev.c", "test_ctdev",
     "    if (hc->DoneHead != NULL) {\n        ended = TRUE;\n    }\n",
     "",
     "a request ended inside the core's cancel asks for its callback"),
    ("src/common/usbxfer.c", "test_ctdev",
     "    Pipe->Dev->Hc->Ops->PipeClose(Pipe);\n    DoneAsk(Pipe->Dev->Hc);\n",
     "    Pipe->Dev->Hc->Ops->PipeClose(Pipe);\n",
     "a request another pipe's close ended asks for its callback"),
    ("src/common/usbxfer.c", "test_ctdev",
     "        r = Pipe->Dev->Hc->Ops->PipeReset(Pipe);\n        DoneAsk(Pipe->Dev->Hc);\n",
     "        r = Pipe->Dev->Hc->Ops->PipeReset(Pipe);\n",
     "a request another pipe's reset ended asks for its callback"),
)


def main():
    build = ROOT / "out"
    build.mkdir(exist_ok=True)
    env = os.environ.copy()
    for variable, fallback in (("RDCU_MSVC6", "MSVC600"), ("WATCOM", "watcom"),
                               ("RDCU_NASM", "nasm/nasm.exe")):
        env.setdefault(variable, str(ROOT / "tools" / fallback))

    with tempfile.TemporaryDirectory(prefix="queue-shared-", dir=build) as folder:
        tree = Path(folder)
        for subdir in ("scripts", "src", "tests", "hostlib"):
            shutil.copytree(ROOT / subdir, tree / subdir)
        for relative, suite, old, new, expected in MUTATIONS:
            path = tree / relative
            clean = path.read_bytes()
            eol = "\r\n" if b"\r\n" in clean else "\n"
            old, new = (value.replace("\n", eol).encode("ascii") for value in (old, new))
            if clean.count(old) != 1:
                raise RuntimeError("Alteration anchor changed in " + relative)
            path.write_bytes(clean.replace(old, new))
            try:
                run = subprocess.run(
                    ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass",
                     "-File", str(tree / "scripts/test-usb.ps1"), "-Suite", suite],
                    # Watcom checks relative includes from the working directory first.
                    cwd=tree / "tests" / "host", env=env, capture_output=True, text=True, timeout=QUEUE_TIMEOUT,
                )
            finally:
                path.write_bytes(clean)
            # each build's own lines come before its summary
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
