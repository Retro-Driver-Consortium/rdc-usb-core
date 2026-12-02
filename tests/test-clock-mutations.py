#!/usr/bin/env python3
"""Record 0082 E1: altered accumulator bodies must fail the actual host suite.
Run with the MSVC and Open Watcom environment used by scripts/test-usb.ps1.
Build artifacts use out/clock-mutations. No source file is changed.
Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
"""
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent
SOURCE = (ROOT / "src/common/rdcuclock.c").read_text("ascii")
MUTATIONS = {
    "signed delta": [("RDCU_U32 delta =", "signed long delta ="),
                     ("while (delta != 0)", "while (delta > 0)")],
    "lost carry": [("Clock->Frac +=", "Clock->Frac =")],
    "unsafe bound": [("4294957UL", "4294966UL")],
    "mutable Step": [("    return (Clock->Increment + 9999UL)",
                      "    ((RDCU_CLOCK *)Clock)->Ms++;\n    return (Clock->Increment + 9999UL)")],
}


def run():
    failures = 0
    for kit in ("msvc6", "ow"):
        env = os.environ.copy()
        if kit == "msvc6":
            base = Path(env["RDCU_MSVC6"])
            compiler = base / "VC98/BIN/CL.EXE"
            env["PATH"] = str(base / "VC98/BIN") + os.pathsep + str(base / "Common/MSDev98/Bin") + os.pathsep + env["PATH"]
            env["INCLUDE"] = str(base / "VC98/INCLUDE")
            env["LIB"] = str(base / "VC98/LIB")
        else:
            base = Path(env["WATCOM"])
            bindir = base / "binnt64"
            if not (bindir / "wcl386.exe").exists():
                bindir = base / "binnt"
            compiler = bindir / "wcl386.exe"
            env["PATH"] = str(bindir) + os.pathsep + env["PATH"]
            env["INCLUDE"] = str(base / "h") + os.pathsep + str(base / "h/nt")
        work = ROOT / "out/clock-mutations" / kit
        work.mkdir(parents=True, exist_ok=True)
        scripts = ROOT / "scripts"
        rc = scripts / "host-test.rc"
        res = work / "host-test.res"
        if kit == "msvc6":
            command = [str(base / "Common/MSDev98/Bin/RC.EXE"), "/i" + str(scripts), "/fo" + str(res), str(rc)]
        else:
            command = [str(bindir / "wrc.exe"), "-q", "-r", "-bt=nt", "-i=" + str(scripts),
                       "-fo=" + str(res), str(rc)]
        subprocess.run(command, cwd=work, env=env, check=True)
        for name, edits in MUTATIONS.items():
            text = SOURCE
            for old, new in edits:
                assert old in text, old
                text = text.replace(old, new)
            src = work / "rdcuclock.c"
            src.write_bytes(text.replace("\n", "\r\n").encode("ascii"))
            exe = work / "clock.exe"
            incs = [ROOT / "src/include", ROOT / "src/common"]
            if kit == "msvc6":
                args = ["/nologo", "/W3", "/Za", "/Fe" + str(exe)] + ["/I" + str(i) for i in incs]
            else:
                args = ["-zq", "-w3", "-bt=nt", "-fe=" + str(exe)] + ["-i=" + str(i) for i in incs]
            build = subprocess.run([str(compiler)] + args + [str(ROOT / "tests/host/test_clock.c"), str(src), str(res)], cwd=work, env=env, capture_output=True, text=True)
            if build.returncode:
                print(kit, name, "BUILD FAILED", build.stdout, build.stderr)
                failures += 1
                continue
            subprocess.run([sys.executable, "-I", "-B",
                            str(scripts / "check_host_manifest.py"), str(exe)], check=True)
            result = subprocess.run([str(exe)], cwd=work, capture_output=True, text=True, timeout=30)
            print(kit, name, result.stdout.splitlines()[-1], "rejected" if result.returncode == 1 else "NOT REJECTED")
            failures += result.returncode != 1
    print("clock mutations: 8 variants, %d failures" % failures)
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(run())
