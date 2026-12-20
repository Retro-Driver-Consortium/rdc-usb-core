#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
"""Check pin generation and altered statements in a disposable repository."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
TASKS = ("4.12", "4.14", "8.5", "8.4", "3.39")
IDENTITY = "Fixture <fixture@example.invalid> 0 +0000"


class Repository:
    # Build fixture objects directly so all Git invocations are read-only.
    def __init__(self, root):
        self.git = root / ".git"
        (self.git / "objects").mkdir(parents=True)
        (self.git / "refs/heads").mkdir(parents=True)
        (self.git / "refs/tags").mkdir()
        (self.git / "HEAD").write_text("ref: refs/heads/fixture\n", encoding="ascii")

    def object(self, kind, data):
        raw = f"{kind} {len(data)}\0".encode("ascii") + data
        oid = hashlib.sha1(raw).hexdigest()
        path = self.git / "objects" / oid[:2] / oid[2:]
        path.parent.mkdir(exist_ok=True)
        path.write_bytes(zlib.compress(raw))
        return oid

    def tree(self, files):
        entries = []
        for name in sorted(files, key=lambda name: name + ("/" if isinstance(files[name], dict) else "")):
            value = files[name]
            if isinstance(value, dict):
                mode, oid = "40000", self.tree(value)
            else:
                mode, oid = "100644", self.object("blob", value.encode("ascii"))
            entries.append(f"{mode} {name}\0".encode("ascii") + bytes.fromhex(oid))
        return self.object("tree", b"".join(entries))

    def commit(self, files, parent=None):
        ancestry = f"parent {parent}\n" if parent else ""
        body = f"tree {self.tree(files)}\n{ancestry}author {IDENTITY}\ncommitter {IDENTITY}\n\nFixture\n"
        oid = self.object("commit", body.encode("ascii"))
        self.ref("heads/fixture", oid)
        return oid

    def ref(self, name, oid):
        (self.git / "refs" / name).write_text(oid + "\n", encoding="ascii")

    def tag(self, commit):
        body = f"object {commit}\ntype commit\ntag dos-pin-1\ntagger {IDENTITY}\n\nFixture\n"
        return self.object("tag", body.encode("ascii"))


def exercise(root):
    repo = Repository(root)
    files = {
        "docs": {"roadmap-release-2.md": "".join(f"- [x] {task} Fixture\n" for task in TASKS)},
        "hostlib": {"vxd": {"helper.c": "int helper;\n", "helper.h": "int helper;\n",
                           "helper.asm": "; fixture\n", "services.txt": "services\n"}},
        "scripts": {
            "build-vxdh.ps1": 'Get-ChildItem -LiteralPath $vxd -Filter "*.c"\n'
                              'Get-ChildItem -LiteralPath $vxd -Filter "*.asm"\n',
            "dos-core-units.txt": "src/include/rdcuhost.h\nsrc/uhci/hcuhci.c\n",
        },
        "src": {"include": {"rdcuhost.h": "#define RDCU_CONTRACT_VERSION 42\n"},
                "uhci": {"hcuhci.c": "int controller;\n"}},
    }
    merged = repo.commit({"README.md": "Fixture\n"})
    pin = repo.commit(files, merged)
    logs = root / "retained"
    logs.mkdir()
    run = {"run": "fixture-run", "results": [
        {"kind": "suite", "name": "suite", "log": "suite.log", "exit_status": 0},
        {"kind": "altered-copy", "name": "mutation", "log": "mutation.log", "exit_status": 0},
    ]}
    (logs / "results.json").write_text(json.dumps(run), encoding="ascii")
    for row in run["results"]:
        (logs / row["log"]).write_text(f"Commit: {pin}\nRun: fixture-run\npassed\n", encoding="ascii")
    statement = root / "dos-pin.md"
    common = [sys.executable, "-B", str(ROOT / "scripts/vxd-pin-report.py"),
              "--root", str(root), "--statement", str(statement)]

    def invoke(args, status=0, message=""):
        proc = subprocess.run(common + args, capture_output=True, text=True)
        if proc.returncode != status or message not in proc.stdout + proc.stderr:
            raise AssertionError(f"expected exit {status} and {message!r}, got {proc.returncode}\n"
                                 f"{proc.stdout}{proc.stderr}")

    invoke(["--commit", pin, "--logs", str(logs),
            *[arg for task in TASKS for arg in ("--task", f"{task}={merged}")]])
    invoke(["--check"])
    invoke(["--check", "--require-tag"], 1, "tag")
    files["src"]["uhci"]["hcuhci.c"] = "int later;\n"
    files["hostlib"]["vxd"]["later.c"] = "int later_helper;\n"
    files["scripts"]["dos-core-units.txt"] = "src/include/rdcuhost.h\n"
    later = repo.commit(files, pin)
    repo.ref("tags/dos-pin-1", repo.tag(pin))
    invoke(["--check", "--require-tag"])
    repo.ref("tags/dos-pin-1", later)
    invoke(["--check"], 1, "tag")
    (repo.git / "refs/tags/dos-pin-1").unlink()
    repo.commit({"README.md": "Squash fixture\n"}, merged)
    invoke(["--check"], 1, "ancestor")
    repo.ref("tags/dos-pin-1", pin)
    invoke(["--check"])

    original = statement.read_text(encoding="ascii")
    fence = chr(96) * 3
    payload = json.loads(original.split(fence + "json\n")[1].split("\n" + fence)[0])
    source = payload["controller_units"]["src/uhci/hcuhci.c"]
    log_digest = payload["results"][0]["sha256"]
    for text, reason in (
        (original.replace(source, "0" * 64), "controller_units"),
        (original.replace(log_digest, "0" * 64), "digest"),
        (original.replace('"exit_status": 0', '"exit_status": 1', 1), "exit status"),
    ):
        assert text != original
        statement.write_text(text, encoding="ascii")
        invoke(["--check"], 1, reason)
    statement.write_text(original, encoding="ascii")
    log = logs / "suite.log"
    saved_log = log.read_bytes()
    log.write_bytes(saved_log + b"extra\n")
    invoke(["--check"], 1, "digest")
    log.write_bytes(saved_log.replace(pin.encode(), later.encode()))
    invoke(["--check"], 1, "log header")

    # A core release tag vA.B.C.D is accepted beside dos-pin-N, in generation and in --check.
    log.write_bytes(saved_log)
    release = ["--statement", str(root / "release-pin.md")]
    generate = ["--commit", pin, "--logs", str(logs),
                *[arg for task in TASKS for arg in ("--task", f"{task}={merged}")]]
    repo.ref("tags/v0.2.0.0", pin)
    invoke(generate + ["--tag", "v0.2.0.0"] + release)
    invoke(["--check", "--require-tag"] + release)
    assert "v0.2.0.0" in (root / "release-pin.md").read_text(encoding="ascii")
    for bad in ("v0.2.0", "v0.2.0.0.1", "v01.2.0.0", "v0.2.0.x", "V0.2.0.0", "dos-pin-0", "dos-pin-01", "dos-pin-"):
        invoke(generate + ["--tag", bad] + release, 1, "tag")
    repo.ref("tags/v0.3.0.0", later)
    invoke(generate + ["--tag", "v0.3.0.0"] + release, 1, "peel")
    release_text = (root / "release-pin.md").read_text(encoding="ascii")
    (root / "release-pin.md").write_text(release_text.replace("v0.2.0.0", "v0.2.0"), encoding="ascii")
    invoke(["--check"] + release, 1, "tag")


def release_fixture(controller):
    return {
        "docs": {"roadmap-release-2.md": "".join(f"- [x] {task} Fixture\n" for task in TASKS)},
        "hostlib": {"vxd": {"helper.c": "int helper;\n", "helper.h": "int helper;\n",
                           "helper.asm": "; fixture\n", "services.txt": "services\n"}},
        "scripts": {
            "build-vxdh.ps1": 'Get-ChildItem -LiteralPath $vxd -Filter "*.c"\n'
                              'Get-ChildItem -LiteralPath $vxd -Filter "*.asm"\n',
            "dos-core-units.txt": "src/include/rdcuhost.h\nsrc/uhci/hcuhci.c\n",
        },
        "src": {"include": {"rdcuhost.h": "#define RDCU_CONTRACT_VERSION 42\n"},
                "uhci": {"hcuhci.c": controller}},
    }


def exercise_release(root):
    """The release-branch proof: a squash pin, tasks on the release source or carried by an earlier squash."""
    repo = Repository(root)
    merged_code, other_code = "int merged;\n", "int other;\n"
    dev_root = repo.commit({"README.md": "dev\n"})
    base = repo.commit(release_fixture("int old;\n"), dev_root)
    task_merge = repo.commit(release_fixture(merged_code), base)          # 4.12 on the old line
    main_root = repo.commit({"README.md": "main\n"})
    carried_squash = repo.commit(release_fixture(merged_code), main_root)  # earlier core release
    source_root = repo.commit({"README.md": "source\n"})
    source_merge = repo.commit(release_fixture("int source;\n"), source_root)
    source_tip = repo.commit(release_fixture(other_code), source_merge)
    pin = repo.commit(release_fixture(other_code), carried_squash)         # squash with the source's tree
    unequal = repo.commit(release_fixture("int unequal;\n"), source_merge)
    # the pin keeps other_code, which the task merge did not write: changed after the carried squash
    logs = root / "retained"
    logs.mkdir()
    run = {"run": "fixture-run", "results": [
        {"kind": "suite", "name": "suite", "log": "suite.log", "exit_status": 0},
        {"kind": "altered-copy", "name": "mutation", "log": "mutation.log", "exit_status": 0},
    ]}
    (logs / "results.json").write_text(json.dumps(run), encoding="ascii")
    for row in run["results"]:
        (logs / row["log"]).write_text(f"Commit: {pin}\nRun: fixture-run\npassed\n", encoding="ascii")
    statement = root / "dos-pin.md"
    common = [sys.executable, "-B", str(ROOT / "scripts/vxd-pin-report.py"),
              "--root", str(root), "--statement", str(statement)]

    def invoke(args, status=0, message=""):
        proc = subprocess.run(common + args, capture_output=True, text=True)
        if proc.returncode != status or message not in proc.stdout + proc.stderr:
            raise AssertionError(f"expected exit {status} and {message!r}, got {proc.returncode}\n"
                                 f"{proc.stdout}{proc.stderr}")

    def generate(merges, source, carried, commit=pin, tag="v0.2.0.0"):
        args = ["--commit", commit, "--logs", str(logs), "--tag", tag, "--source", source]
        for task in TASKS:
            args += ["--task", f"{task}={merges.get(task, source_merge)}"]
        for task, squash in carried.items():
            args += ["--carried", f"{task}={squash}"]
        return args

    repo.ref("tags/v0.2.0.0", pin)
    merges = {"4.12": task_merge}
    # both paths: tasks reachable from the source, and one carried by an earlier squash
    invoke(generate(merges, source_tip, {"4.12": carried_squash}))
    invoke(["--check", "--require-tag"])
    assert carried_squash in statement.read_text(encoding="ascii")
    saved = statement.read_text(encoding="ascii")
    # a tree that differs from the source's
    invoke(generate(merges, unequal, {"4.12": carried_squash}), 1, "tree")
    # a task merge that is not reachable from the source, and not carried
    invoke(generate(merges, source_tip, {}), 1, "reachable")
    invoke(generate({"4.14": dev_root, "4.12": task_merge}, source_tip, {"4.12": carried_squash}), 1, "reachable")
    # a wrong carried squash: not an ancestor of the pin
    invoke(generate(merges, source_tip, {"4.12": source_merge}), 1, "ancestor")
    invoke(generate(merges, source_tip, {"4.12": dev_root}), 1, "ancestor")
    # carried tasks need the source
    proc = subprocess.run(common + ["--commit", pin, "--logs", str(logs), "--tag", "v0.2.0.0",
                                    *[a for t in TASKS for a in ("--task", f"{t}={task_merge}")],
                                    "--carried", f"4.12={carried_squash}"], capture_output=True, text=True)
    assert proc.returncode == 1 and "source" in proc.stdout + proc.stderr, proc.stdout + proc.stderr
    # a statement edited to name another source or squash fails --check
    statement.write_text(saved.replace(carried_squash, source_merge), encoding="ascii")
    invoke(["--check"], 1, "carried")
    statement.write_text(saved.replace(f'"source": "{source_tip}"', f'"source": "{unequal}"'), encoding="ascii")
    invoke(["--check"], 1, "tree")
    statement.write_text(saved, encoding="ascii")
    invoke(["--check"])

    # content of the task merge missing from the pin and unchanged since the carried squash
    stale_squash = repo.commit(release_fixture(other_code), main_root)
    stale_pin = repo.commit(release_fixture(other_code), stale_squash)
    for row in run["results"]:
        (logs / row["log"]).write_text(f"Commit: {stale_pin}\nRun: fixture-run\npassed\n", encoding="ascii")
    repo.ref("tags/v0.2.0.0", stale_pin)
    invoke(generate(merges, source_tip, {"4.12": stale_squash}, stale_pin), 1, "not in the pin")


if __name__ == "__main__":
    # RDCU_TEST_SCRATCH names the folder; otherwise the maintainers' scratch
    # folder when this host has one, else the system temporary folder.
    scratch = os.environ.get("RDCU_TEST_SCRATCH") or (
        "E:/rdc-usb-scratch" if Path("E:/rdc-usb-scratch").is_dir() else tempfile.gettempdir())
    with tempfile.TemporaryDirectory(prefix="dos-pin-", dir=scratch) as work:
        exercise(Path(work))
        release = Path(work) / "release"
        release.mkdir()
        exercise_release(release)
    print("DOS pin checks passed")
