#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
"""Compile the DOS inventory and check the files reached by preprocessing."""
import argparse
import os
from pathlib import Path
import re
import runpy
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
INVENTORY = "scripts/dos-core-units.txt"
KITS = ("nt4", "w2k", "wdk71", "ow")


def altered_copies(work, tool):
    root = work / "fixture"
    (root / "src/common").mkdir(parents=True, exist_ok=True)
    (root / "scripts").mkdir(exist_ok=True)
    inventory = root / INVENTORY
    unit = "src/common/example.c"
    header = "src/common/reached.h"
    (root / unit).write_text('#include "reached.h"\nint example;\n', encoding="ascii")
    (root / header).write_text("extern int example;\n", encoding="ascii")
    for names, expected in (
        ([unit, header], None),
        ([unit, header, "src/common/missing.h"], "missing inventory file"),
        ([unit], "reached unnamed file"),
    ):
        inventory.write_text("\n".join(names) + "\n", encoding="ascii")
        try:
            compile_inventory(root, work, tool)
        except ValueError as error:
            if expected is None or expected not in str(error):
                raise
        else:
            if expected is not None:
                raise ValueError(f"altered inventory passed without {expected}")


def kit_dir(variable, local):
    path = Path(os.environ.get(variable) or ROOT / "tools" / local)
    if not path.is_dir():
        raise ValueError(f"{variable} does not identify an installed kit")
    return path.resolve()


def compiler(kit):
    if kit == "ow":
        watcom = kit_dir("WATCOM", "watcom")
        binaries = watcom / "binnt64"
        if not (binaries / "wcc386.exe").is_file():
            binaries = watcom / "binnt"
        return (binaries / "wcc386.exe", [binaries], [watcom / "h"],
                ["-zq", "-w3", "-bt=nt", "-zl", "-s", "-ox"])
    if kit == "wdk71":
        wdk = kit_dir("RDCU_WDK71", "WinDDK71")
        binaries = wdk / "bin/x86"
        return (binaries / "amd64/cl.exe", [binaries / "amd64", binaries],
                [wdk / "inc" / part for part in ("ddk", "api", "crt")],
                ["-nologo", "-W3", "-Zl", "-GS-", "-D_AMD64_", "-D_WIN64", "-DNDEBUG"])
    msvc = kit_dir("RDCU_MSVC6", "MSVC600")
    variable, local = ("RDCU_NT4DDK", "nt4ddk") if kit == "nt4" else ("RDCU_W2KDDK", "ntddk")
    ddk = kit_dir(variable, local) / "inc"
    includes = [ddk] if kit == "nt4" else [ddk / "ddk", ddk]
    return (msvc / "VC98/BIN/CL.EXE", [msvc / "VC98/BIN", msvc / "Common/MSDev98/Bin"],
            includes + [msvc / "VC98/INCLUDE"],
            ["-nologo", "-W3", "-Gz", "-Zp8", "-Zl", "-D_X86_=1", "-Di386=1",
             "-DSTD_CALL", "-DWIN32=100", "-DWINNT=1", "-D_WIN32_WINNT=0x0400", "-DNDEBUG"])


def compile_inventory(root, work, kit):
    read_inventory = runpy.run_path(str(ROOT / "scripts/vxd-pin-report.py"))["inventory"]
    paths = read_inventory((root / INVENTORY).read_text(encoding="ascii"))
    listed = set(paths)
    for path in paths:
        if not (root / path).is_file():
            raise ValueError(f"missing inventory file: {path}")

    exe, binaries, system_includes, flags = compiler(kit)
    include_dirs = [root / "src" / part for part in ("include", "xhci", "common")] + system_includes
    include_flag = "-i=" if kit == "ow" else "-I"
    base = [str(exe), *flags, *(include_flag + str(path) for path in include_dirs)]
    env = os.environ.copy()
    env.update(PATH=os.pathsep.join([*map(str, binaries), env.get("PATH", "")]),
               INCLUDE="", TMP=str(work), TEMP=str(work))
    for unit in (path for path in paths if path.endswith(".c")):
        source = str(root / unit)

        def invoke(flags):
            result = subprocess.run(base + flags + [source], cwd=work, env=env,
                                    stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            if result.returncode:
                detail = (result.stdout + result.stderr).decode(errors="replace")
                raise ValueError(f"{kit} {unit}: compiler exit {result.returncode}\n{detail}")
            return result.stdout.decode(errors="replace")

        preprocessed = invoke(["-pl"] if kit == "ow" else ["-E"])
        reached = re.findall(r'(?m)^#\s*(?:line\s+)?\d+\s+"([^"\r\n]+)"', preprocessed)
        if not reached:
            raise ValueError(f"{kit} {unit}: compiler emitted no source paths")
        for name in reached:
            path = (work / name.replace("\\\\", "\\")).resolve()
            if path.is_relative_to(root / "src"):
                relative = path.relative_to(root).as_posix()
                if relative not in listed:
                    raise ValueError(f"{kit} {unit}: reached unnamed file {relative}")
        obj = work / "unit.obj"
        obj.unlink(missing_ok=True)
        invoke(["-fo=" + str(obj)] if kit == "ow" else ["-c", "-Fo" + str(obj)])
        if not obj.is_file():
            raise ValueError(f"{kit} {unit}: compiler produced no object")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path)
    parser.add_argument("--kit", choices=KITS, action="append")
    parser.add_argument("--altered-only", action="store_true")
    args = parser.parse_args()
    try:
        with tempfile.TemporaryDirectory(prefix="dos-units-", dir=args.out) as folder:
            work = Path(folder).resolve()
            for kit in args.kit or KITS:
                altered_copies(work, kit)
                if not args.altered_only:
                    compile_inventory(ROOT, work, kit)
                print(f"DOS inventory {kit}: passed")
    except (OSError, ValueError) as error:
        print(f"DOS units: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
