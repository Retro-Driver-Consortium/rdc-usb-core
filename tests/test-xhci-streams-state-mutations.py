#!/usr/bin/env python3
"""Altered copies for record 0123's table of what each state answers: each
drops one of its rules from a scratch copy of the tree and the suite named
must fail. Open Watcom (WATCOM set).

Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
"""
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEV = "src/xhci/xhci_adapt_dev.c"
ADAPT = "src/xhci/xhci_adapt.c"
CELLS = "test_xadapt_pipes"
SUBMIT = "test_xhci_adapt"

ALTERED = (
    ("a frozen device is served", CELLS, DEV, "d->Gone || HCD_DEV_FROZEN(d) ||", "d->Gone ||"),
    ("a gone device is served", CELLS, DEV, "dh->Absent || d->Gone ||", "dh->Absent ||"),
    ("a suspended device is served", CELLS, DEV,
     "if (d->Susp.State != XHCI_SUSP_ACTIVE) {", "if (0) {"),
    ("an open on an unsettled interface", CELLS, DEV,
     "(dh->UnsettledIf & (1UL << rec->Interface)) != 0) {", "0) {"),
    ("a close passes Restore", CELLS, DEV,
     "passes = (op == XHCI_ADAPT_ST_CLOSE) ? XHCI_ADAPT_GATE_BEGIN",
     "passes = (op == XHCI_ADAPT_ST_CLOSE) ? XHCI_ADAPT_GATE_RESTORE"),
    ("a pipe closed while suspended", CELLS, DEV,
     "if (closing == RDCU_E_BUSY) {", "if (0) {"),
    ("no fence at an open", CELLS, DEV, "ph->Fenced = 1;", ";"),
    ("a controller asleep is served", CELLS, DEV,
     "if (xhciAdaptDevObj(dh)->Suspended) {", "if (xhciAdaptDevObj(dh)->Suspended > 1) {"),
    ("a part owed on a closed pipe", SUBMIT, ADAPT,
     "if (ph->Pipe->Closed || ph->Pipe->Device->Gone) {", "if (ph->Pipe->Device->Gone) {"),
    ("a part owed on a gone device", SUBMIT, ADAPT,
     "if (ph->Pipe->Closed || ph->Pipe->Device->Gone) {", "if (ph->Pipe->Closed) {"),
    ("no fence at a close", CELLS, DEV,
     "xhciAdaptFence(xhciAdaptDevObj(dh)->Core, xhciAdaptPh(pipe), 1UL);", ";"),
    ("a pipe given anew unfenced", CELLS, DEV,
     "ph->Fenced = (rec->Streams != NULL) ? 1UL : 0UL;", "ph->Fenced = 0;"),
    ("an open over a transfer", CELLS, DEV, "|| ph->Gate != 0) ? 1UL : 0UL;", "&& ph->Gate != 0) ? 1UL : 0UL;"),
    ("the fence left after a close", CELLS, DEV,
     "xhciAdaptFence(xhciAdaptDevObj(dh)->Core, xhciAdaptPh(pipe), 0UL);", ";"),
    ("a submit past the fence", SUBMIT, ADAPT, "} else if (ph->Fenced != 0 || p->Streams != NULL) {",
     "} else if (ph->Fenced != 0) {"),
    ("a submit past the set fence", SUBMIT, ADAPT, "} else if (ph->Fenced != 0 || p->Streams != NULL) {",
     "} else if (p->Streams != NULL) {"),
    ("a marked device not cycled", SUBMIT, ADAPT,
     "if (HCD_DEV_FROZEN(dev) && dev->Hub == NULL && !dev->AloneCycled) {",
     "if (HCD_DEV_FROZEN(dev) && dev->Hub != NULL && !dev->AloneCycled) {"),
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
        for what, suite, unit, old, new in ALTERED:
            path = tree / unit
            original = path.read_bytes()
            assert original.count(old.encode()) == 1, what
            path.write_bytes(original.replace(old.encode(), new.encode()))
            run = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                                  str(tree / "scripts" / "test-usb.ps1"), "-Compiler", "ow",
                                  "-Suite", suite], capture_output=True, text=True, errors="replace")
            path.write_bytes(original)
            # caught only by a check of the suite, not by a copy that did not build
            caught = run.returncode != 0 and "FAIL " in run.stdout
            missed += not caught
            print("%s: %s" % (what, "caught" if caught else "NOT CAUGHT"))
    print("%d altered copies, %d not caught" % (len(ALTERED), missed))
    return 1 if missed else 0


if __name__ == "__main__":
    sys.exit(main())
