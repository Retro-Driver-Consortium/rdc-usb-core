#!/usr/bin/env python3
"""Build each record 0103 alteration with the normal host-suite runner.
Run with the kit environment used by scripts/test-usb.ps1.
Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
"""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re
import shutil
import subprocess

ROOT = Path(__file__).resolve().parent.parent
SUITES = {
    "xhci_enumctl.c": {
        "enum.": "test_xhci_enumctl",
        "cmd.": "test_xhci_ep0ctl",
        "ep0.": "test_xhci_ep0ctl",
    },
    "xhci_adapt.c": {"pipe.": "test_xhci_adapt"},
    "xhci_adapt_off.c": {"test.": "test_xhci_adapt"},
    "xhci_hubctl.c": {"hub.": "test_xhci_hubctl"},
    "xhci_suspctl.c": {"susp.": "test_xhci_suspctl"},
}
CAP = re.compile(
    r'XhciWait(PollsSpent|Spent|Charge)\((&\w+),\s*(?:(\w+),\s*)?'
    r'"([\w.]+\.poll\.cap)"\)'
)


def changes(source, name):
    """Return one alteration per cap call, preserving its elapsed check."""
    for match in CAP.finditer(source):
        kind, budget, polls, tag = match.groups()
        suite, = [suite for prefix, suite in SUITES[name].items()
                  if tag.startswith(prefix)]
        if kind == "Spent":
            replacement = "XhciDeadlineDue(" + budget + ")"
        else:
            charge = "0UL * " + polls if polls else "0UL"
            replacement = 'XhciWaitCharge(%s, %s, "%s")' % (budget, charge, tag)
        yield tag, suite, source[:match.start()] + replacement + source[match.end():]


def replaced(source, old, new, count=1):
    assert source.count(old) == count, old
    return source.replace(old, new)


def alterations(name, source):
    """Include policy regressions and both changes to the shared counter."""
    if name in SUITES:
        yield from changes(source, name)
    if name == "xhci_core.c":
        suite = "test_xhci_waitbudget"
        yield "cap never spent", suite, replaced(
            source, "d->PollsLeft -= polls;", "d->PollsLeft -= 0;")
        yield "cap raised", suite, replaced(
            source, "polls * 4UL + 64UL;", "polls * 8UL + 128UL;")
        yield "cap without clock verification", "test_xhci_ep0ctl", replaced(
            source, "d->PollProbeLeft = probe;", "d->PollProbeLeft = probe * 0UL;")
    if name == "xhci_enumctl.c":
        yield "join as detach acknowledgement", "test_xhci_enumctl", replaced(
            source, "done = !hc->EnumTeardownPending;",
            "done = !hc->EnumTeardownPending || !hc->ThreadRunning;", count=2)
    if name == "xhci_adapt.c":
        yield "drain uses elapsed deadline", "test_xhci_adapt", replaced(
            source, 'spent = XhciWaitPollsSpent(&budget, "pipe.drain.poll.cap");',
            'spent = XhciWaitSpent(&budget, "pipe.drain.poll.cap");')
        yield "drain cap before host cancellation", "test_xhci_adapt", replaced(
            source, "        spent = XhciWaitPollsSpent(&budget, \"pipe.drain.poll.cap\");",
            "        spent = XhciWaitPollsSpent(&budget, \"pipe.drain.poll.cap\");\n"
            "        if (spent) {\n            return RDCU_E_TIMEOUT;\n        }")


def write_source(path, source):
    path.write_bytes(source.replace("\n", "\r\n").encode("ascii"))


def run_suite(tree, suite):
    command = ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass",
               "-File", str(tree / "scripts/test-usb.ps1"), "-Suite", suite,
               "-TestTimeout", "10"]
    return subprocess.run(command, cwd=tree, capture_output=True, text=True, timeout=240)


def check_source(job):
    name, work = job
    source_path = ROOT / "src/xhci" / name
    source = source_path.read_text("ascii")
    failures = 0
    runs = 0
    tree = work / source_path.stem
    tree.mkdir(exist_ok=True)
    for part in ("src", "tests", "scripts", "hostlib"):
        shutil.copytree(ROOT / part, tree / part, dirs_exist_ok=True)
    path = tree / source_path.relative_to(ROOT)
    verified = set()
    for tag, suite, altered in alterations(name, source):
        if suite not in verified:
            write_source(path, source)
            baseline = run_suite(tree, suite)
            if baseline.returncode != 0:
                print(name, suite, "BASELINE FAILED", baseline.stdout, baseline.stderr,
                      flush=True)
                return runs, failures + 1
            verified.add(suite)
        write_source(path, altered)
        result = run_suite(tree, suite)
        for kit in ("msvc6", "ow"):
            runs += 1
            rejected = (result.returncode == 1 and
                        f"{kit} {suite}: exit 1, 0 build warnings" in result.stdout)
            print(kit, tag, "rejected" if rejected else "NOT REJECTED", flush=True)
            if not rejected:
                print(result.stdout, result.stderr, flush=True)
                failures += 1
    return runs, failures


def run():
    work = ROOT / "out" / "wm"
    work.mkdir(parents=True, exist_ok=True)
    names = ["xhci_core.c", *SUITES]
    with ThreadPoolExecutor(max_workers=3) as pool:
        results = list(pool.map(check_source, ((name, work) for name in names)))
    runs, failures = map(sum, zip(*results))
    print("xhci wait mutations: %d variants, %d failures" % (runs, failures))
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(run())
