"""The judge of the altered copies of the cases moved from the interim seam.

tests/test-common-seam-mutations.py, tests/test-uhci-seam-mutations.py,
tests/test-ohci-seam-mutations.py, tests/test-ehcia-seam-mutations.py and
tests/test-ehcib-seam-mutations.py each give their suites and their altered
copies to main() here (release 2, task 2.3-2). The unaltered tree must pass
the suites with both host kits; then each altered copy of src/, made in a
temporary copy of the tree and never in the working tree, must make its
suite fail with both kits, built without a warning, in each case named, its
whole name read from the suite's "FAIL [case]" lines (a contract suite's
"FAIL case:" ones). Other cases may fail as well: the unaltered tree having
passed, they fail of the same fault, and their number is printed. A copy
that ends its suite with no summary of its own, killed at the time-out or by
an access violation, is not rejected; a suite's own bound on a wait that the
core should end is a check of the case it names like any other. Each copy's build output is deleted once judged; the readings are
printed and kept in out/test-<area>-seam-mutations.log. Standard library
only; the kits are found as scripts/test-usb.ps1 finds them (RDCU_MSVC6,
WATCOM). With --anchors, a script only checks that each anchor is found
once in the working tree; with --only 3,7, it judges those copies alone, by
their place in its list from 1, and the suites they name, and its log is
out/test-<area>-seam-mutations-only.log.

An altered copy is (file, suite, anchor, replacement, case or cases). One
made in several places gives its anchors and its replacements as tuples of
one length, and its file as a tuple too where the places are in more than
one file.
"""

import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent.parent
# A suite's two builds can take minutes each on a slow host.
TIMEOUT = int(os.environ.get("RDCU_SEAM_TEST_TIMEOUT", "900"))
KITS = ("msvc6", "ow")
# The contract's own suites, whose form the other scripts of altered copies
# read, print "FAIL case: check"; the moved suites "FAIL [case] check".
CONTRACT_SUITES = ("test_uhci_ct", "test_ohci_ct", "test_ohci_ctm", "test_ehci_ct", "test_ctlcommon", "test_ctdev")
LOG = []


def say(text):
    print(text, flush=True)
    LOG.append(text)


def places(relative, old, new):
    """An altered copy's places: (file, anchor, replacement) each."""
    if isinstance(old, str):
        return ((relative, old, new),)
    if len(old) != len(new) or (not isinstance(relative, str) and len(relative) != len(old)):
        raise RuntimeError("An altered copy's anchors and replacements differ in number")
    files = (relative,) * len(old) if isinstance(relative, str) else relative
    return tuple(zip(files, old, new))


def alter(root, relative, old, new):
    """{path: (clean bytes, altered bytes)}, or None where an anchor is not found once."""
    files = {}
    for name, anchor, replacement in places(relative, old, new):
        path = root / name
        clean, altered = files.get(path) or (path.read_bytes(),) * 2
        newline = "\r\n" if b"\r\n" in clean else "\n"
        anchor, replacement = (value.replace("\n", newline).encode("ascii") for value in (anchor, replacement))
        if altered.count(anchor) != 1 or anchor == replacement:
            return None
        files[path] = (clean, altered.replace(anchor, replacement))
    return files


def anchors(root, mutations):
    """Each anchor found once in its file, each replacement a change."""
    bad = 0
    for relative, suite, old, new, expected in mutations:
        if alter(root, relative, old, new) is None:
            bad += 1
            say("Anchor not found once: %s: %s" % (suite, places(relative, old, new)[0][1][:70]))
    say("%d altered copies, %d anchors not found once" % (len(mutations), bad))
    return 1 if bad else 0


def run_suite(tree, env, area, suite):
    """Both kits' builds and runs of one suite in the copy; its output gone."""
    out = tree / "out" / ("seam-" + area)
    command = ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass",
               "-File", str(tree / "scripts/test-usb.ps1"), "-Suite", suite,
               "-TestTimeout", "120", "-Rebuild", "-Out", str(out)]
    # To a file, no pipe: a process the runner left holds no end the
    # judge would wait for past the time-out.
    with tempfile.TemporaryFile() as output:
        try:
            # The contract suites include src via ../../src.
            code = subprocess.run(command, cwd=tree / "tests/host", env=env, stdin=subprocess.DEVNULL,
                                  stdout=output, stderr=subprocess.STDOUT, timeout=TIMEOUT).returncode
        except subprocess.TimeoutExpired:
            code = None
        output.seek(0)
        text = output.read().decode(errors="replace").replace("\r\n", "\n")
    run = subprocess.CompletedProcess(command, code, text, "")
    # one past its time-out left as it is: a process of it may still write there
    if code is not None:
        shutil.rmtree(out, ignore_errors=True)
    return run


def case_line(suite, case):
    """The start of a failed check's line, the whole case name in it."""
    return "FAIL " + case + ": " if suite in CONTRACT_SUITES else "FAIL [" + case + "] "


def others(run, cases):
    """How many cases failed beside those named, in either kit."""
    failed = set()
    for line in run.stdout.splitlines():
        line = line.strip()
        if line.startswith("FAIL "):
            failed.add(line[6:].split("] ")[0] if line.startswith("FAIL [") else line[5:].split(": ")[0])
    return len([name for name in failed if name not in cases])


def failed_in(run, suite, cases):
    """True when both kits built without a warning, ran, and failed in each case."""
    readings = run.stdout.splitlines()
    start = 0
    if run.returncode != 1:
        return False
    for kit in KITS:
        summary = f"{kit} {suite}: exit 1, 0 build warnings"
        if summary not in readings[start:]:
            return False
        end = readings.index(summary, start)
        if any(not any(line.strip().startswith(case_line(suite, case)) for line in readings[start:end])
               for case in cases):
            return False
        start = end + 1
    return True


def passed(run, suite):
    readings = run.stdout.splitlines()
    return run.returncode == 0 and all(f"{kit} {suite}: exit 0, 0 build warnings" in readings for kit in KITS)


def reason(run, suite):
    """Why a copy is not rejected, in one line: its build and run, then its cases."""
    readings = [line.strip() for line in run.stdout.splitlines()]
    if run.returncode is None:
        return "not ended in %d s, no reading" % TIMEOUT
    for at, line in enumerate(readings):
        if "BUILD FAILED" in line:
            # the runner prints the build's warnings under it
            return "the build failed or warned, no reading: " + (readings[at + 1:] or [""])[0].split(": ", 1)[-1]
    warned = [line for line in readings if "compiler warning for" in line]
    if warned:
        return "the build warned, no reading: " + warned[0]
    ends = [line for line in readings if any(line.startswith(f"{kit} {suite}: ") for kit in KITS)]
    if len(ends) != len(KITS):
        return "no summary of every kit: " + "; ".join(ends or [line for line in readings if line][-1:])
    if any(": exit 1," not in line for line in ends):
        return "not a failed check with every kit: " + "; ".join(ends)
    if run.returncode != 1:
        return "the runner ended with %d" % run.returncode
    return "failed, but not in every case named"


def judge(area, suites, mutations, numbers):
    env = os.environ.copy()
    # The runner looks in its own tree's tools/, which the copy has not.
    for variable, places_in in (("RDCU_MSVC6", ("MSVC600", "msvc6")), ("WATCOM", ("watcom",)),
                                ("RDCU_NASM", ("nasm/nasm.exe",))):
        kits = [ROOT / "tools" / name for name in places_in]
        found = [kit for kit in kits if (kit / "VC98/BIN/CL.EXE" if variable == "RDCU_MSVC6" else kit).exists()]
        env.setdefault(variable, str((found or kits)[0]))
    bad = []
    judged = 0
    tree = Path(tempfile.mkdtemp(prefix="seam-" + area + "-"))
    ended = True
    try:
        for subdir in ("scripts", "src", "tests", "hostlib"):
            shutil.copytree(ROOT / subdir, tree / subdir)
        if anchors(tree, mutations):
            return 1
        for suite in suites:
            run = run_suite(tree, env, area, suite)
            ended = run.returncode is not None
            if not passed(run, suite):
                say(run.stdout + run.stderr)
                say("The unaltered tree does not pass " + suite + ": " + reason(run, suite))
                return 1
            say("Unaltered tree passes in both host builds: " + suite)
        for number, (relative, suite, old, new, expected) in zip(numbers, mutations):
            judged += 1
            files = alter(tree, relative, old, new)
            cases = (expected,) if isinstance(expected, str) else expected
            for path, (clean, altered) in files.items():
                path.write_bytes(altered)
            run = run_suite(tree, env, area, suite)
            # past the time-out the copy is left as it is: what the run left
            # may still hold its files, and nothing after it is judged there
            ended = run.returncode is not None
            if ended:
                for path, (clean, altered) in files.items():
                    path.write_bytes(clean)
            if failed_in(run, suite, cases):
                more = others(run, cases)
                say("Rejected in both host builds: " + suite + ": " + ", ".join(cases) +
                    (" (and %d more)" % more if more else ""))
            else:
                # the readings but the long lists of failed checks, whole in no log
                say("\n".join(line for line in run.stdout.splitlines() if not line.strip().startswith("FAIL ")))
                say(run.stderr)
                bad.append("Not rejected: copy %d: %s: %s: %s" %
                           (number, suite, ", ".join(cases), reason(run, suite)))
                say(bad[-1])
                if not ended:
                    say("Stopped there: the copies after it are not judged")
                    break
    finally:
        if ended:
            shutil.rmtree(tree, ignore_errors=True)
        else:
            say("Its tree is left as it is, for whatever the run left in it: " + str(tree))
    say("%d altered copies judged, %d not rejected as required" % (judged, len(bad)))
    for line in bad:
        say(line)
    return 1 if bad else 0


def options(mutations):
    """The command line: --anchors, or --only with the copies' places, from 1."""
    def listed(given):
        if not re.fullmatch("[0-9]+(,[0-9]+)*", given):
            raise ValueError(given)
        numbers = sorted(set(int(place) for place in given.split(",")))
        if numbers[0] < 1 or numbers[-1] > len(mutations):
            raise ValueError(given)
        return numbers
    parser = argparse.ArgumentParser(allow_abbrev=False)
    only = parser.add_mutually_exclusive_group()
    only.add_argument("--anchors", action="store_true", help="only check that each anchor is found once")
    only.add_argument("--only", type=listed, metavar="PLACES",
                      help="judge these copies alone: places from 1 to %d, with commas between" % len(mutations))
    return parser.parse_args()


def main(area, suites, mutations):
    if any(copy[1] not in suites for copy in mutations):
        raise RuntimeError("An altered copy names a suite the script does not run")
    given = options(mutations)
    if given.anchors:
        return anchors(ROOT, mutations)
    numbers, part = range(1, len(mutations) + 1), ""
    if given.only:
        numbers, part = given.only, "-only"
        say("Only the altered copies %s of %d" % (", ".join(str(number) for number in numbers), len(mutations)))
        mutations = tuple(mutations[number - 1] for number in numbers)
        suites = tuple(suite for suite in suites if any(copy[1] == suite for copy in mutations))
    result = judge(area, suites, mutations, numbers)
    log = ROOT / "out" / ("test-" + area + "-seam-mutations" + part + ".log")
    log.parent.mkdir(parents=True, exist_ok=True)
    log.write_text("\n".join(LOG) + "\n", encoding="ascii", errors="replace")
    return result
