#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
"""Generate or check the DOS pin statement from one commit and retained logs."""
import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tarfile

ROOT = Path(__file__).resolve().parents[1]
TASKS = ("4.12", "4.14", "8.5", "8.4", "3.39")
INVENTORY = "scripts/dos-core-units.txt"
SERVICES = "hostlib/vxd/services.txt"
FENCE = chr(96) * 3
OID = r"(?:[0-9a-f]{40}|[0-9a-f]{64})"
UNIT = r"src/(?:common|include|uhci|ohci|ehci|xhci)/[A-Za-z0-9_]+\.[ch]"


def inventory(text):
    paths = [line.partition("#")[0].strip() for line in text.splitlines()]
    paths = [path for path in paths if path]
    if (not paths or len(set(paths)) != len(paths)
            or any(not re.fullmatch(UNIT, path) for path in paths)):
        raise ValueError("invalid DOS core inventory")
    return paths


def git(root, *args, allow_missing=False):
    result = subprocess.run(
        ["git", "--no-replace-objects", "-C", str(root), *args],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE,
    )
    if result.returncode == 0:
        return result.stdout
    if allow_missing and result.returncode == 1:
        return None
    raise ValueError(f"git {args[0]} failed: {result.stderr.decode(errors='replace').strip()}")


def ancestor(root, earlier, later):
    return git(root, "merge-base", "--is-ancestor", earlier, later, allow_missing=True) is not None


TAG = r"dos-pin-[1-9][0-9]*|v(?:0|[1-9][0-9]*)(?:\.(?:0|[1-9][0-9]*)){3}"


def verify_commit(root, commit, tag, require_tag):
    if not re.fullmatch(OID, commit) or not re.fullmatch(TAG, tag):
        raise ValueError("expected a full pin commit ID and a dos-pin-N or vA.B.C.D tag")
    if git(root, "rev-parse", "--verify", commit + "^{commit}").decode().strip() != commit:
        raise ValueError("pin ID must name a commit")
    ref = "refs/tags/" + tag
    if git(root, "rev-parse", "--verify", "--quiet", ref, allow_missing=True) is not None:
        if git(root, "rev-parse", "--verify", ref + "^{commit}").decode().strip() != commit:
            raise ValueError(f"tag {tag} does not peel to the pin commit")
    elif require_tag or not ancestor(root, commit, "HEAD"):
        raise ValueError(f"tag {tag} is missing and a tag is required or the pin is not an ancestor of HEAD")


def full_commit(root, oid, what):
    if (not re.fullmatch(OID, oid)
            or git(root, "rev-parse", "--verify", oid + "^{commit}").decode().strip() != oid):
        raise ValueError(f"{what} must be a full commit ID")


def blob(root, commit, path):
    out = git(root, "rev-parse", "--verify", "--quiet", f"{commit}:{path}", allow_missing=True)
    return out.decode().strip() if out else None


# Files of a task merge that a release squash folds or rewrites (design records, fragments, notes)
# cannot be compared with the merge; the code, tests and scripts it changed are compared.
FOLDED = ("docs/", "fragments/")


def carried_proof(root, task, merge, squash, commit):
    """A task that reached the pin through an earlier core release squash."""
    full_commit(root, squash, f"carried release squash of task {task}")
    if squash == commit or not ancestor(root, squash, commit):
        raise ValueError(f"task {task}: carried squash is not an ancestor of the pin")
    parents = git(root, "rev-list", "--parents", "-n", "1", merge).decode().split()
    if len(parents) < 2:
        raise ValueError(f"task {task}: merge has no parent")
    names = git(root, "diff-tree", "--no-commit-id", "--name-only", "-r", parents[1], merge).decode().split("\n")
    names = [name for name in names if name and not name.startswith(FOLDED)]
    if not names:
        raise ValueError(f"task {task}: merge changed no code file")
    for name in names:
        if blob(root, commit, name) == blob(root, merge, name):
            continue
        if git(root, "log", "-1", "--format=%H", f"{squash}..{commit}", "--", name).strip():
            continue
        raise ValueError(f"task {task}: {name} of the merge is not in the pin and was not changed after the carried squash")


def release_proof(root, commit, source, tasks, carried):
    if git(root, "rev-parse", commit + "^{tree}") != git(root, "rev-parse", source + "^{tree}"):
        raise ValueError("pin tree differs from the release source tree")
    if not set(carried) <= set(tasks):
        raise ValueError("carried task is not a pin task")
    for task, merge in tasks.items():
        full_commit(root, merge, f"task {task} merge")
        if task in carried:
            carried_proof(root, task, merge, carried[task], commit)
        elif not ancestor(root, merge, source):
            raise ValueError(f"task {task} merge is not reachable from the release source")


def sha(data):
    return hashlib.sha256(data).hexdigest()


def archive_facts(root, commit, tasks, source=None, carried=None):
    carried = carried or {}
    if set(tasks) != set(TASKS):
        raise ValueError("all five pin tasks need merge commits")
    with tarfile.open(fileobj=io.BytesIO(git(root, "archive", "--format=tar", commit))) as tree:
        def read(path):
            member = tree.getmember(path)
            if not member.isfile():
                raise ValueError(f"archive entry is not a regular file: {path}")
            with tree.extractfile(member) as stream:
                return stream.read()

        roadmaps = "\n".join(read(path).decode("ascii")
                             for path in ("docs/roadmap.md", "docs/roadmap-release-2.md")
                             if path in tree.getnames())
        if source is not None:
            full_commit(root, source, "release source")
            release_proof(root, commit, source, tasks, carried)
        elif carried:
            raise ValueError("carried tasks need a release source")
        for task, merge in tasks.items():
            if not re.search(r"(?mi)^\s*-\s+\[x\]\s+" + re.escape(task) + r"\s", roadmaps):
                raise ValueError(f"pin task {task} is open in the archived roadmap")
            if source is None and (not re.fullmatch(OID, merge)
                    or git(root, "rev-parse", "--verify", merge + "^{commit}").decode().strip() != merge
                    or not ancestor(root, merge, commit)):
                raise ValueError(f"task {task} merge is not a commit in the pin's history")

        build = read("scripts/build-vxdh.ps1").decode("ascii")
        filters = re.findall(r'(?mi)^[^#\r\n]*Get-ChildItem\s+-LiteralPath\s+\$vxd\s+-Filter\s+"(\*\.(?:c|asm))"', build)
        if set(filters) != {"*.c", "*.asm"}:
            raise ValueError("could not read the VxD build's C and assembly unit lists")
        # The build also takes its headers through those units.
        suffixes = {pattern[1:] for pattern in filters} | {".h"}
        helpers = [item.name for item in tree if item.name.startswith("hostlib/vxd/")
                   and item.name.count("/") == 2 and Path(item.name).suffix in suffixes]
        if not all(any(path.endswith(suffix) for path in helpers) for suffix in suffixes):
            raise ValueError("archived VxD helper inventory is incomplete")
        units = inventory(read(INVENTORY).decode("ascii"))
        header = read("src/include/rdcuhost.h").decode("ascii")

        def macro(name):
            matches = re.findall(r"(?m)^#define\s+RDCU_CONTRACT_" + name + r"[ \t]+([^\r\n]+)", header)
            if len(matches) != 1:
                raise ValueError(f"expected one RDCU_CONTRACT_{name} definition")
            return matches[0].split("/*", 1)[0].strip()

        def number(value):
            return int(value.rstrip("uUlL"), 0)

        version = macro("VERSION")
        if re.sub(r"\s+", "", version) == "((RDCU_CONTRACT_MAJOR<<16)|RDCU_CONTRACT_MINOR)":
            value = (number(macro("MAJOR")) << 16) | number(macro("MINOR"))
        else:
            value = number(version)
        return {
            "RDCU_CONTRACT_VERSION": f"0x{value:08x}",
            "helper_units": {path: sha(read(path)) for path in sorted(helpers)},
            "controller_units": {path: sha(read(path)) for path in units},
            "services_sha256": sha(read(SERVICES)),
        }


def log_facts(folder, commit):
    manifest = json.loads((folder / "results.json").read_text(encoding="ascii"))
    run = manifest["run"]
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_.-]*", run):
        raise ValueError("invalid retained run name")
    results = []
    names = set()
    paths = set()
    for row in manifest["results"]:
        kind, name, filename, status = (row[key] for key in ("kind", "name", "log", "exit_status"))
        if kind not in {"suite", "altered-copy"} or not name or (kind, name) in names:
            raise ValueError(f"invalid or duplicate gate: {name}")
        if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_.-]*\.log", filename) or filename.lower() in paths:
            raise ValueError(f"invalid or duplicate log name: {filename}")
        if type(status) is not int or status != 0:
            raise ValueError(f"{name}: exit status must be 0")
        path = folder / filename
        if path.is_symlink():
            raise ValueError(f"log must be retained in the run folder: {filename}")
        data = path.read_bytes()
        if data.splitlines()[:2] != [f"Commit: {commit}".encode(), f"Run: {run}".encode()]:
            raise ValueError(f"{filename}: log header must name the pin commit and run")
        names.add((kind, name))
        paths.add(filename.lower())
        results.append(dict(kind=kind, name=name, log=filename, exit_status=status, sha256=sha(data)))
    if {row["kind"] for row in results} != {"suite", "altered-copy"}:
        raise ValueError("retain results for the suites and altered-copy scripts")
    return run, sorted(results, key=lambda row: (row["kind"], row["name"]))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--require-tag", action="store_true", help="require the tag even before squash")
    parser.add_argument("--root", type=Path, default=ROOT)
    parser.add_argument("--statement", type=Path)
    parser.add_argument("--commit", help="full pin commit ID")
    parser.add_argument("--tag", help="tag to request (dos-pin-N or a core release tag vA.B.C.D; default dos-pin-1)")
    parser.add_argument("--task", action="append", default=[], metavar="TASK=MERGE_COMMIT")
    parser.add_argument("--source", help="release branch tip the pin squashes; its tree must equal the pin's")
    parser.add_argument("--carried", action="append", default=[], metavar="TASK=SQUASH",
                        help="task that reached the pin through an earlier release squash on core main")
    parser.add_argument("--logs", type=Path, help="retained run folder containing results.json")
    args = parser.parse_args()
    statement = (args.statement or args.root / "docs/testing/dos-pin.md").resolve()
    if args.check and (args.commit or args.tag or args.task or args.source or args.carried):
        parser.error("--check reads commit, tag and tasks from the statement")
    if not args.check and (not args.commit or not args.logs):
        parser.error("generation requires --commit, --logs and one --task per pin task")

    try:
        if args.check:
            text = statement.read_text(encoding="ascii")
            match = re.search(r"(?ms)^" + FENCE + r"json\n(.*?)\n" + FENCE + r"$", text)
            if not match:
                raise ValueError("no generated pin statement")
            recorded = json.loads(match[1])
            commit, tag, tasks = (recorded[key] for key in ("commit", "tag", "tasks"))
            source, carried = recorded["source"], recorded["carried"]
            location = recorded["log_folder"]
            logs = args.logs or statement.parent / location
            for row in recorded["results"]:
                if type(row["exit_status"]) is not int or row["exit_status"] != 0:
                    raise ValueError(f"{row['name']}: recorded exit status must be 0")
        else:
            commit, tag = args.commit, args.tag or "dos-pin-1"
            tasks = dict(item.split("=", 1) for item in args.task)
            if len(tasks) != len(args.task):
                raise ValueError("duplicate pin task")
            source = args.source
            carried = dict(item.split("=", 1) for item in args.carried)
            if len(carried) != len(args.carried):
                raise ValueError("duplicate carried task")
            logs = args.logs.resolve()
            try:
                location = Path(os.path.relpath(logs, statement.parent)).as_posix()
            except ValueError:
                location = logs.as_posix()

        verify_commit(args.root, commit, tag, args.require_tag)
        facts = archive_facts(args.root, commit, tasks, source, carried)
        run, results = log_facts(logs, commit)
        facts.update(commit=commit, tag=tag, tasks=tasks, source=source, carried=carried, log_folder=location, run=run, results=results)
        if args.check:
            for key in facts:
                actual = recorded.get(key)
                expected = facts[key]
                ordered_units = key in ("helper_units", "controller_units")
                if actual != expected or (ordered_units and list(actual) != list(expected)):
                    label = "retained log digest or result inventory" if key == "results" else key
                    raise ValueError(f"statement mismatch: {label}")
            if recorded.keys() != facts.keys():
                raise ValueError("unexpected statement fields")
        else:
            report = (
                f"# DOS core pin\n\nCreate the tag {tag} on {commit} before rdc-usb-dos adopts it.\n\n"
                f"{FENCE}json\n{json.dumps(facts, indent=2)}\n{FENCE}\n"
            )
            statement.write_bytes(report.replace("\n", "\r\n").encode("ascii"))
        print(f"DOS pin {tag} at {commit}: {'checked' if args.check else 'statement generated'}")
        return 0
    except (OSError, ValueError, TypeError, KeyError, tarfile.TarError) as error:
        print(f"DOS pin: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
