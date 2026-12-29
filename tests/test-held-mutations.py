#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
"""Require each altered copy of design record 0125 to fail its case."""
import argparse
import re
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent.parent
UTIL = "src/common/usbutil.c"
WAIT = "src/include/usbhsvc.h"
XFER = "src/common/usbxfer.c"
EHCI = "src/ehci/hcehci.c"
CMD = "src/xhci/xhci_cmd.c"
ENUM = "src/xhci/xhci_enumctl.c"
TIMERS = "src/xhci/xhci_timers.c"
TIMER = "src/xhci/xhci_cmdtimer.c"
OHCI = "src/ohci/hcohci.c"
CORE = "src/xhci/xhci_core.c"
WATCHES = ("test_x98_uhci", "test_x98_ohci", "test_x98_ehci")
MUTATIONS = (
    (UTIL, "W->Seen += gone < HS_SEEN_STEP_MS ? gone : HS_SEEN_STEP_MS;", "W->Seen += gone;",
     WATCHES, "a standstill of the machine fails no controller"),
    (UTIL, "if (gone <= USB_FRAME_GAP_MS) {", "if (1) {",
     WATCHES, "passes 600 ms apart never fail a controller"),
    (UTIL, "if (gone <= USB_FRAME_GAP_MS) {", "if (gone <= 100) {",
     WATCHES, "slow passes: found at the seventh, 385 ms and 1.4 s"),
    (UTIL, "return (BOOLEAN)(W->Seen >= USB_FRAME_STALL_MS);", "return FALSE;",
     WATCHES, "a dead controller found after a standstill"),
    (UTIL, "if (!W->Synced || Frame != W->Frame) {", "if (!W->Synced || Frame != W->Frame || gone > USB_FRAME_GAP_MS) {",
     WATCHES, "gaps by turns: found at the sixth short one"),
    (UTIL, "        W->Synced = 0;\n        return FALSE;\n    }\n    W->Proved++;", "        return TRUE;\n    }\n    W->Proved++;",
     WATCHES, "standstills one after another fail no controller"),
    (UTIL, "W->Proved >= USB_FRAME_PROOFS", "W->Proved >= 1",
     WATCHES, "250 ms: two proofs are not enough"),
    (TIMER, "armed = ext->CommandAbortAt + XHCI_COMMAND_ABORT_MS;", "armed = due;",
     ("test_xhci_ep0ctl",), "an abort joined before its rung has its time after a standstill"),
    (EHCI, "        if (again == 0xFFFFFFFF) {", "        if (again == 0xFFFFFFFE) {",
     ("test_x98_ehci",), "a removal in the proof is no stopped counter"),
    (EHCI, "    if (gone) {\n        return;\n    }\n", "    (void)gone;\n",
     ("test_x98_ehci",), "nothing written after a removal in the proof"),
    (ENUM, "XHCI_COMMAND_ABORT_MS) ? phase2.Due : bound;", "XHCI_COMMAND_ABORT_MS) ? bound : bound;",
     ("test_xhci_ep0ctl",), "a command with no watchdog has its time after a standstill"),
    (TIMERS, "            tm->ClaimedDue = tm->Deadline;\n", "",
     ("test_xhci_timers",), "the claimed arm's deadline kept, whatever is armed after it"),
    (ENUM, "                       XhciCommandHeldLocked(ext, key, due);", "                       XhciCommandHeldLocked(ext, key, now);",
     ("test_xhci_ep0ctl",), "a command with no watchdog has its time after a standstill"),
    (WAIT, "        seen->Held = 1;\n        seen->Spent = limit - 1;", "        seen->Held = 1;\n        seen->Spent += step;",
     ("test_hsvc",), "a standstill near the limit leaves a look after it"),
    (WAIT, "    if (gone < step)\n        step = gone;\n    if (!seen->Held", "    step = gone;\n    if (seen->Held > 1",
     ("test_hsvc",), "a standstill in the wait leaves the register its time"),
    (WAIT, "if (gone <= HS_SEEN_LEAST_MS) {", "if (gone < step) {",
     ("test_hsvc",), "a clock of 16 ms loses no time at 20 ms"),
    (OHCI, "        if (sc == 0xFFFFFFFF) {\n            return USB_ERR_NODEV;   /* gone in the reset */\n        }\n", "",
     ("test_x98_ohci",), "a controller taken out in a port reset is no port"),
    (TIMER, "        core->CmdHeldUntil = now + XHCI_COMMAND_HELD_MS;", "        core->CmdHeldUntil = now;",
     ("test_xhci_ep0ctl",), "the waiter leaves a command its time after a standstill"),
    (EHCI, "        if (HsSeenMs(&seen, OsTimeMs(), TimeoutMs + 1) > TimeoutMs) {\n            /* An ISR",
     "        if (OsTimeMs() - seen.Last > TimeoutMs) {\n            /* An ISR",
     ("test_x98_ehci",), "a standstill leaves the doorbell its time"),
    (XFER, "t - TimeoutMs < SYNC_LATE_MS) {", "t - TimeoutMs < 0x7FFFFFFFUL) {",
     ("test_x98_uhci",), "the transfer has its time after the standstill, once"),
    (TIMER, "    return (LONG)(core->CmdHeldUntil - now) > 0 ? core->CmdHeldUntil - now : 0UL;", "    return 0UL;",
     ("test_cmd",), "a held rung writes no CA"),
    (TIMER, "        core->CmdHeldPhase = phase;\n", "",
     ("test_cmd",), "held once only: the rung acts"),
    (CMD, "due = timer->Firing ?", "due = timer->Firing == 2 ?",
     ("test_cmd",), "a rung served before it was published is held too"),
    (ENUM, "            if ((LONG)(now - end) >= 0 &&\n                (held", "            if (hc == NULL &&\n                (held",
     ("test_xhci_ep0ctl",), "a joined abort has its time after a standstill"),
    (ENUM, "        if (!reset && aborting && (LONG)(now - end) >= 0 &&", "        if (hc == NULL &&",
     ("test_xhci_ep0ctl",), "a joined abort has its time after a standstill"),
    (CMD, "        armMs = held;\n", "",
     ("test_cmd",), "for its one further wait"),
    (CORE, "(LONG)XHCI_WAIT_LATE_MS) {", "(LONG)0x7FFFFFFFL) {",
     ("test_xhci_ep0ctl",), "no reset of the controller for a standstill"),
    (CORE, "    if (!d->Fired || d->Held ||\n", "    if (!d->Fired ||\n",
     ("test_xhci_ep0ctl",), "one further wait, bounded"),
)


def run_suite(tree, suite):
    shell = shutil.which("powershell") or shutil.which("pwsh")
    return subprocess.run(
        [shell, "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
         str(tree / "scripts/test-usb.ps1"), "-Suite", suite, "-Rebuild"],
        cwd=tree, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
        errors="replace", timeout=600, check=False,
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work-dir", type=Path)
    parser.add_argument("--first", type=int, default=1, help="the place in the list to begin at, from 1")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="held-mutations-", dir=args.work_dir) as directory:
        tree = Path(directory)
        for part in ("hostlib", "scripts", "src", "tests"):
            shutil.copytree(ROOT / part, tree / part)
        for suite in sorted({name for row in MUTATIONS for name in row[3]}):
            baseline = run_suite(tree, suite)
            if baseline.returncode:
                print(baseline.stdout)
                raise SystemExit(f"ordinary {suite} suite must pass")
        for file, old, new, suites, target in MUTATIONS[args.first - 1:]:
            path = tree / file
            original = path.read_bytes()
            source = original.decode("ascii").replace("\r\n", "\n")
            if source.count(old) != 1:
                raise SystemExit(f"{file}: expected one match for {old!r}")
            for suite in suites:
                try:
                    path.write_bytes(source.replace(old, new).replace("\n", "\r\n").encode("ascii"))
                    result = run_suite(tree, suite)
                finally:
                    path.write_bytes(original)
                # each kit's own lines, which come before its exit line; a
                # suite of tests/xhci98 exits with its number of failures
                reached = {kit for lines, kit in re.findall(
                    rf"((?:^   [^\n]*\n)*)^(msvc6|ow) {suite}: exit [1-9]\d*, 0 build warnings", result.stdout, re.M)
                    if any("FAIL" in line and target in line for line in lines.splitlines())}
                if result.returncode != 1 or reached != {"msvc6", "ow"}:
                    print(result.stdout)
                    raise SystemExit(f"altered copy did not reach its assertion: {suite}: {target}")
                print(f"Rejected: {suite}: {target}", flush=True)
    print(f"test-held-mutations: {len(MUTATIONS) - args.first + 1} altered copies rejected")


if __name__ == "__main__":
    main()
