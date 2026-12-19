#!/usr/bin/env python3
"""Build each record 0103 alteration with the normal host-suite runner.
Run with the kit environment used by scripts/test-usb.ps1.
Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
"""
import argparse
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
COMMAND_GUARD = ": frozen clock retry limit exceeded"
EXPECTED = {
    "cap never spent": 'XhciWaitSpent(&wait, "frozen")',
    "cap raised": 'XhciWaitSpent(&wait, "frozen")',
    "cap without clock verification": "busy retry stops at its poll cap",
    "start cap raised": "start wait exceeded its count bound",
    "start counter kept on a changed sample": "coarse firmware settle reaches its wrapped elapsed deadline",
    "start cap without verification": "fixed firmware settle checks cancellation and halted registers",
    "fw.settle.poll.cap": "start wait exceeded its count bound",
    "port.power.poll.cap": "start wait exceeded its count bound",
    "firmware cap before cancellation": "fixed firmware settle checks cancellation and halted registers",
    "port power cap before cancellation": "fixed port power returns the final reached count or cancellation",
    "qualified firmware probe skips the park": "qualified firmware verification parks within the stall segment",
    "qualified port power probe skips the park": "fixed port power-off returns the final reached count or gone status",
    "join as detach acknowledgement": "join alone leaves the caller owning PDOs",
    "cmd.busy.poll.cap": "frozen: command ring busy" + COMMAND_GUARD,
    "cmd.done.poll.cap": "frozen: command completion" + COMMAND_GUARD,
    "cmd.phase1.poll.cap": "frozen: isolated command recovery" + COMMAND_GUARD,
    "cmd.abort.poll.cap": "frozen: isolated command recovery" + COMMAND_GUARD,
    "cmd.verdict.poll.cap": "frozen: isolated command recovery" + COMMAND_GUARD,
    "cmd.recovery.poll.cap": "frozen: ordinary command recovery with matching rung" + COMMAND_GUARD,
    "cmd.recovery.abort.poll.cap": "frozen: ordinary command recovery" + COMMAND_GUARD,
    "cmd.budget.poll.cap": "frozen: budgeted probe command" + COMMAND_GUARD,
    "ep0.quiet.poll.cap": "frozen: EP0 queue never quiet" + COMMAND_GUARD,
    "ep0.submit.poll.cap": "frozen: repeated stale marks before EP0 submission" + COMMAND_GUARD,
    "ep0.transfer.poll.cap": "frozen: repeated stale marks after EP0 submission" + COMMAND_GUARD,
    "ep0.slice.poll.cap": "frozen: no EP0 completion" + COMMAND_GUARD,
    "enum.detach.cancel.poll.cap": "bounded detach with cancelled waits and frozen clock: frozen detach retry limit exceeded",
    "enum.detach.event.poll.cap": "bounded detach with no event and frozen clock: frozen detach retry limit exceeded",
    "pipe.drain.poll.cap": "the drain leaves transfer ownership intact",
    "drain uses elapsed deadline": "only a frozen sample without cancellation times out",
    "drain cap before host cancellation": "only a frozen sample without cancellation times out",
    "test.turn.poll.cap": "the diagnostic turn charges each completed 100 ms sleep",
    "test.delivery.poll.cap": "delivery times out with no acknowledgement",
    "hub.debounce.poll.cap": "frozen hub clock retry limit exceeded",
    "hub.resume.poll.cap": "frozen hub clock retry limit exceeded",
    "susp.arm.poll.cap": "frozen suspend clock retry limit exceeded",
    "susp.port.poll.cap": "frozen suspend clock retry limit exceeded",
}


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
            source, "d->PollProbeLeft = probe + (probe != 0 && d->PollFinalLook);",
            "d->PollProbeLeft = probe * 0UL;")
        suite = "test_xhci_fwhalt"
        yield "start cap raised", suite, replaced(
            source, "polls * 4UL + 64UL;", "polls * 8UL + 128UL;")
        yield "start counter kept on a changed sample", suite, replaced(
            source, "        d->PollsLeft = d->PollLimit;\n        d->PollProbeLeft = 0;",
            "        d->PollProbeLeft = 0;")
        yield "start cap without verification", suite, replaced(
            source, "d->PollProbeLeft = probe + (probe != 0 && d->PollFinalLook);",
            "d->PollProbeLeft = probe * 0UL + d->PollFinalLook;")
    if name == "xhci_init.c":
        suite = "test_xhci_fwhalt"
        for tag in ("fw.settle.poll.cap", "port.power.poll.cap"):
            yield tag, suite, replaced(
                source, f'XhciWaitStartPollsSpent(&bound, ext->StartPollStallUs, "{tag}")',
                f'XhciWaitCharge(&bound, 0UL, "{tag}")')
        # Report the cap on the final verification look before checking cancel.
        firmware_cancel = ('        if (RdcuSvcWaitCancelled(host) != RDCU_CANCEL_NONE) {\n'
                           '            (VOID)XhciControllerUpdateFlags')
        yield "firmware cap before cancellation", suite, replaced(
            source, firmware_cancel,
            '        if (bound.PollProbeLeft == 1 &&\n'
            '            XhciWaitStartPollsSpent(&bound, ext->StartPollStallUs, "fw.settle.poll.cap"))\n'
            '            break;\n' + firmware_cancel)
        port_cancel = '        if (startWait && RdcuSvcWaitCancelled(host) != RDCU_CANCEL_NONE) {'
        yield "port power cap before cancellation", suite, replaced(
            source, port_cancel,
            '        if (startWait && bound.PollProbeLeft == 1 &&\n'
            '            XhciWaitStartPollsSpent(&bound, ext->StartPollStallUs, "port.power.poll.cap"))\n'
            '            break;\n' + port_cancel)
        yield "qualified firmware probe skips the park", suite, replaced(
            source, '        } else if (ext->StartPollStallUs == 0 && !xhciStartSleep(ext, 1)) {\n'
                    '            (VOID)XhciControllerUpdateFlags',
            '        } else if (ext->StartPollStallUs == 0 && !xhciStartSleep(ext, 0)) {\n'
            '            (VOID)XhciControllerUpdateFlags')
        yield "qualified port power probe skips the park", suite, replaced(
            source, '            } else if (ext->StartPollStallUs == 0 && !xhciStartSleep(ext, 1)) {\n'
                    '                return reached;',
            '            } else if (ext->StartPollStallUs == 0 && !xhciStartSleep(ext, 0)) {\n'
            '                return reached;')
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
        outputs = re.findall(
            rf"((?:^   [^\n]*\n)*)^(msvc6|ow) {re.escape(suite)}: exit 1, 0 build warnings$",
            result.stdout, re.MULTILINE)
        expected = EXPECTED[tag]
        matches = {kit for output, kit in outputs if expected in output}
        for kit in ("msvc6", "ow"):
            runs += 1
            rejected = result.returncode == 1 and kit in matches
            print(kit, tag, "rejected" if rejected else "NOT REJECTED", flush=True)
            if not rejected:
                failures += 1
        if matches != {"msvc6", "ow"} or result.returncode != 1:
            print("Expected:", expected, result.stdout, result.stderr, flush=True)
    return runs, failures


def run():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work", type=Path, default=ROOT / "out" / "wm")
    work = parser.parse_args().work.resolve()
    work.mkdir(parents=True, exist_ok=True)
    names = ["xhci_core.c", "xhci_init.c", *SUITES]
    with ThreadPoolExecutor(max_workers=3) as pool:
        results = list(pool.map(check_source, ((name, work) for name in names)))
    runs, failures = map(sum, zip(*results))
    print("xhci wait mutations: %d variants, %d failures" % (runs, failures))
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(run())
