#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
"""Require each altered xHCI doorbell implementation to fail its fixture."""

import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent.parent
SUITE = "test_xhci_gonelatch"
READ = "        (VOID)XhciRead32(ext, offset);\n"
FLUSH = "    if (slot != 0 && ext->DoorbellReadback) {\n" + READ + "    }\n"
PROMOTE = "    HcdSvcDoorbell(ext, slot, value);\n"
MUTATIONS = (
    ("setting ignored", "if (slot != 0 && ext->DoorbellReadback)",
     "if (slot != 0)", "disabled read-back does not read"),
    ("read after promotion", FLUSH, "", "read-back before poll promotion"),
    ("missing read-back", FLUSH, "", "endpoint doorbell has exactly one read-back"),
    ("command read-back", "if (slot != 0 && ext->DoorbellReadback)",
     "if (ext->DoorbellReadback)", "command doorbell has no read-back"),
    ("double read-back", READ, READ + READ, "endpoint doorbell has exactly one read-back"),
)


def suite_result(tree, env):
    return subprocess.run(
        ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass",
         "-File", str(tree / "scripts/test-usb.ps1"), "-Suite", SUITE,
         "-Rebuild", "-TestTimeout", "15"],
        cwd=tree, env=env, capture_output=True, text=True, timeout=240,
    )


def main():
    build = ROOT / "out"
    build.mkdir(exist_ok=True)
    env = os.environ.copy()
    for variable, fallback in (("RDCU_MSVC6", "MSVC600"), ("WATCOM", "watcom")):
        env.setdefault(variable, str(ROOT / "tools" / fallback))

    with tempfile.TemporaryDirectory(prefix="xhci-doorbell-", dir=build) as folder:
        tree = Path(folder)
        scratch = tree / "tmp"
        scratch.mkdir()
        env["TEMP"] = env["TMP"] = str(scratch)
        for subdir in ("scripts", "src", "tests", "hostlib"):
            shutil.copytree(ROOT / subdir, tree / subdir)

        kits = ("msvc6", "ow")
        baseline = suite_result(tree, env)
        if baseline.returncode != 0 or not all(
            f"{kit} {SUITE}: exit 0, 0 build warnings" in baseline.stdout for kit in kits
        ):
            print(baseline.stdout, baseline.stderr)
            raise RuntimeError("Baseline did not pass both host builds")

        path = tree / "src/xhci/xhci_pci.c"
        clean = path.read_bytes()
        for name, old, new, expected in MUTATIONS:
            old, new = (part.replace("\n", "\r\n").encode("ascii") for part in (old, new))
            if clean.count(old) != 1:
                raise RuntimeError("Alteration anchor changed: " + name)
            altered = clean.replace(old, new)
            if name == "read after promotion":
                promote = PROMOTE.replace("\n", "\r\n").encode("ascii")
                if altered.count(promote) != 1:
                    raise RuntimeError("Poll promotion anchor changed")
                altered = altered.replace(promote, promote + old)
            path.write_bytes(altered)
            result = suite_result(tree, env)
            msvc, separator, ow = result.stdout.partition(f"msvc6 {SUITE}: exit 1, 0 build warnings")
            if (result.returncode != 1 or not separator or
                    f"ow {SUITE}: exit 1, 0 build warnings" not in ow or
                    not all(any(expected in line and "FAIL" in line
                                for line in output.splitlines()) for output in (msvc, ow))):
                print(result.stdout, result.stderr)
                raise RuntimeError("Alteration survived or failed outside its case: " + name)
            shutil.rmtree(tree / "out" / "usb-test")
            print("Rejected in both host builds: " + name)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
