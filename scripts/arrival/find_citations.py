#!/usr/bin/env python3
"""find_citations.py - the comments that cite the source project's own work.

Lists, file by file, every comment that cites the source project's own
documents or work items (its tasks, design records and their sections,
question labels, phases, roadmaps, run records, owner's decisions, files
under its docs/), names the project or its tools, carries a release
number used as history, a date, an old name of the rename map, or names a
review, an audit, a development host or a local path. This is the work
list of the comment-rewriting step: comment text is free (strip_compare.py
compares code tokens only), and each comment listed is rewritten or
removed keeping the technical reason it gives.

Output (JSON, to --out or standard output): one entry per comment with the
file, its first and last line, the comment text and the citations found,
each with its kind and the matched text; then the counts per file and per
kind. A summary is printed to standard error.

Usage:
    find_citations.py [--out FILE.json] [--map renames.json] FILE_OR_DIR [...]
    find_citations.py --self-test

C files (.c, .h) are read with the C tokeniser, so comment delimiters
inside literals are not taken for comments; in a .cmd or .bat file a run of
rem or :: lines is one comment.

Python 3, standard library only.
"""

import argparse
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import arrival_map  # noqa: E402
import ctok         # noqa: E402

TASK_ID = r"\d{1,2}[a-z]?(?:-[A-Z])?\.\d+[a-z]?"
PATTERNS = [
    ("task", r"\b[Tt]asks? " + TASK_ID + r"(?:(?:,| and| to| or) (?:task )?" + TASK_ID + r")*"),
    ("task", r"\b[Tt]asks? \d{1,2}[a-z]?-[A-Z]\b"),
    ("task", r"(?<![\w.])\d{1,2}[ab]?-[A-Z]\.\d+\b"),
    ("task", r"(?<![\w.-])\d{1,2}[ab]?-[A-Z](?![\w.])"),
    ("design-record", r"\b[Dd]esign records? \d+(?:(?:,| and| to) \d+)*"
                      r"(?:'s)?(?: (?:sections?|revision|appendix|decision) [\w.]+(?:(?:,| and| to) [\w.]+)*)?"),
    ("design-record", r"\b[Dd]esign \d{1,2} (?:sections?|revision|appendix) [\w.]+"),
    ("design-record", r"\b[Rr]ecords? \d{1,2}(?:'s)?(?: (?:sections?|revision|appendix|decision) [\w.]+(?:(?:,| and| to) [\w.]+)*)"),
    ("design-record", r"\b[Rr]ecord \d{1,2}'s\b"),
    ("design-record", r"\(record \d{1,2}\)"),
    ("question", r"\bQ-[A-Z]+\.\d+\b"),
    ("question", r"\bQ\d+[a-z]?\b"),
    ("phase", r"\b[Pp]hases? \d+(?:(?:,| and| to) \d+)*\b"),
    ("roadmap", r"\broadmap(?:-[a-z0-9]+)?(?:\.md)?(?: tasks?)?(?: \d+[\w.-]*)?"),
    ("owner", r"\((?:the )?owner(?:[,;][^)]*)?\)"),
    ("owner", r"\b(?:the |its )?owner's (?:answer|word|decision|choice|ruling|call|rule|exception)"),
    ("owner", r"\bowner,? \d{4}-\d{2}-\d{2}"),
    ("run-record", r"\brun records?\b"),
    ("run-record", r"\bruns?/run-\d+(?:\.md)?|\brun-\d+(?:\.md)?\b|\brun \d+\.\d+\b"),
    ("docs-file", r"\bdocs[/\\][\w./\\-]*\w"),
    ("docs-file", r"\b[\w-]+\.md\b"),
    ("work-item", r"\b[Dd]ecisions? [A-Z]?\d+\b"),
    ("work-item", r"\b[Ii]ssues? \d{1,3}\b"),
    ("work-item", r"\b(?:repo )?audit [A-Z]\d+\b"),
    # A release number (d.d.d.d) used as history: one ending in .0, or one
    # after a word of history; not a specification's section number
    # (4.11.2.5) and not a Windows build (5.1.2600.5512).
    ("release", r"(?<![\w.])(?<!section )(?<!sections )\d\.\d{1,2}\.\d\.0(?![\w.])"),
    ("release", r"(?i)\b(?:since|from|until|before|after|in|up to|release|version|v)"
                r" \d\.\d{1,2}\.\d\.\d{1,2}(?![\w.])"),
    ("date", r"\b(?:19|20)\d{2}-\d{2}-\d{2}\b"),
    ("date", r"\b\d{2}-\d{2}-(?:19|20)\d{2}\b"),
    ("date", r"\b(?:January|February|March|April|May|June|July|August|September|"
             r"October|November|December) (?:\d{1,2}, )?(?:19|20)\d{2}\b"),
    # A bare year of the source's own history; "Windows 2000" and numbers
    # such as 2048 are not years.
    ("date", r"(?<!Windows )(?<!Server )\b202\d\b(?![\w.-])"),
    ("project-name", r"(?i)\bxhci98\b"),
    ("project-tool", r"\b(?:XHCITR|XHCIQUAL|XHCIINST|XHCISNAP|XHCICLN|XHCIPERF|XHCIWIZ|XHCIDI|"
                     r"XHCIPFW|XHCIMARK|XHCIIN64|xhcicm|xhciuas|xhcihlpr|xhcimsi|S98VSD|Stor98|stor98)"
                     r"(?:\.(?:sys|exe|EXE|vxd|VXD))?\b"),
    ("review", r"\b(?:[Rr]eview(?:s|ed|er|ers|ing)?|[Aa]udit(?:s|ed)?)\b"),
    ("host", r"\bdevelopment host\b|\bhost [A-Z]\b(?= |,|\.|:)"),
    ("local-path", r"\b[A-Za-z]:\\[\w\\.-]+"),
]
COMPILED = [(k, re.compile(p)) for k, p in PATTERNS]

# A section number cited after a record reference in the same comment,
# when no specification is named just before it.
SECTION = re.compile(r"\bsections? \d+(?:\.\d+)*[a-z]?\b")
SPEC_BEFORE = re.compile(r"(?i)(xhci|usb ?\d?(?:\.\d)?|usb4|specification|spec|pci(?:e| express)?|acpi|"
                         r"ehci|uhci|ohci|table|figure|\brev(?:ision)? [\d.]+|guide|ddk|wdk|msdn|errata|"
                         r"\d\.\d+)[ ,]*(?:\(|,)?\s*$")
RECORD_REF = re.compile(r"\b[Dd]esign records? \d+|\b[Rr]ecords? \d{1,2}\b")


def comments_of(path, text):
    """(first_line, last_line, text) of every comment in the file."""
    kind = arrival_map.file_kind(path)
    if kind == "c":
        _, comments = ctok.tokenize(text)
        return [(c.first_line, c.last_line, c.text) for c in comments]
    out = []
    run = []
    for no, line in enumerate(text.replace("\r\n", "\n").split("\n"), 1):
        if arrival_map.is_text_comment(line, kind, path):
            run.append((no, line))
            continue
        if run:
            out.append((run[0][0], run[-1][0], "\n".join(x[1] for x in run)))
            run = []
    if run:
        out.append((run[0][0], run[-1][0], "\n".join(x[1] for x in run)))
    return out


def old_names(rmap):
    names = set()
    for row in rmap.rows:
        o = row["old"]
        if len(o) >= 6 and re.match(r"^[\w\\&.:-]+$", o) and not o.startswith("0x"):
            names.add(o)
    return names


# A comment line's leading marks: the opener, a continuation star, rem or ::.
LEAD = re.compile(r"^\s*(?:/\*+|//+|@?rem\b|::|\*(?!/))?\s*", re.I)
TAIL = re.compile(r"\s*\*+/\s*$")
# A bare work-item number that begins a comment or a sentence of one:
# "36.24:" or "(38.10):". One dot only, so a specification's section
# (4.6.5) is not taken; not x.0, which is a version (USB 2.0); a hex
# offset (0x20) and a time (12:30) do not have this shape.
BARE_TASK = re.compile(r"^\(?(\d{1,2}[a-z]?\.(?!0\b)\d{1,3}[a-z]?)\)?:(?=\s|$)")


def prose_lines(text):
    """The comment's lines without their comment marks."""
    out = []
    for line in text.split("\n"):
        line = LEAD.sub("", line, count=1)
        out.append(TAIL.sub("", line).strip())
    return out


def bare_tasks(lines):
    """Bare work-item numbers at the start of the comment or of a line that
    follows the end of a sentence or a blank line."""
    found = []
    for i, line in enumerate(lines):
        if i > 0:
            prev = lines[i - 1]
            if prev and not re.search(r"[.:;)]$", prev):
                continue
        m = BARE_TASK.match(line)
        if m:
            found.append(m.group(0))
    return found


def find(text, oldnames_re):
    lines = prose_lines(text)
    flat = re.sub(r"\s+", " ", " ".join(lines)).strip()
    found = []
    taken = []

    def add(kind, m):
        for a, b in taken:
            if m.start() < b and a < m.end() and kind not in ("date", "review", "old-name"):
                return
        taken.append((m.start(), m.end()))
        found.append({"kind": kind, "text": m.group(0)})

    for kind, rx in COMPILED:
        for m in rx.finditer(flat):
            add(kind, m)
    first_ref = RECORD_REF.search(flat)
    if first_ref:
        for m in SECTION.finditer(flat, first_ref.end()):
            if SPEC_BEFORE.search(flat[max(0, m.start() - 30):m.start()]):
                continue
            add("section-of-record", m)
    for b in bare_tasks(lines):
        found.append({"kind": "task", "text": b})
    if oldnames_re is not None:
        for m in oldnames_re.finditer(flat):
            found.append({"kind": "old-name", "text": m.group(0)})
    # one entry per kind and text, in order of first appearance
    seen = set()
    out = []
    for f in found:
        key = (f["kind"], f["text"])
        if key not in seen:
            seen.add(key)
            out.append(f)
    return out


def walk(paths):
    for p in paths:
        if os.path.isdir(p):
            for root, dirs, files in os.walk(p):
                dirs.sort()
                for name in sorted(files):
                    if name.lower().endswith((".c", ".h", ".cmd", ".bat")):
                        yield os.path.join(root, name)
        else:
            yield p


def scan(paths, map_path=None):
    """The citations of the files and directories given (one file, a list,
    or folders walked for .c, .h, .cmd and .bat), with paths relative to
    what they have in common."""
    for p in paths:
        if not os.path.exists(p):
            raise IOError("%s: no such file or directory" % p)
    rmap = arrival_map.RenameMap(map_path)
    names = sorted(old_names(rmap), key=len, reverse=True)
    oldnames_re = re.compile(r"(?<![\w\\])(?:" + "|".join(re.escape(n) for n in names) + r")(?!\w)")
    entries = []
    per_file = {}
    per_kind = {}
    base = os.path.commonpath([os.path.abspath(p) for p in paths]) if paths else ""
    if os.path.isfile(base):
        base = os.path.dirname(base)
    for path in walk(paths):
        with open(path, "rb") as f:
            text = f.read().decode("ascii")
        rel = os.path.relpath(os.path.abspath(path), base).replace("\\", "/")
        n_comments = 0
        n_cites = 0
        for first, last, ctext in comments_of(path, text):
            cites = find(ctext, oldnames_re)
            if not cites:
                continue
            n_comments += 1
            n_cites += len(cites)
            for c in cites:
                per_kind[c["kind"]] = per_kind.get(c["kind"], 0) + 1
            entries.append({"file": rel, "first_line": first, "last_line": last,
                            "comment": ctext, "citations": cites})
        per_file[rel] = {"comments": n_comments, "citations": n_cites}
    return {"comments": entries,
            "per_file": per_file,
            "per_kind": per_kind,
            "total": {"comments": len(entries),
                      "citations": sum(len(e["citations"]) for e in entries)}}


def summary(result):
    """Per file: the comments with citations and the citations, by kind;
    then the totals. One line per file, so progress can be followed."""
    kinds_by_file = {}
    for e in result["comments"]:
        d = kinds_by_file.setdefault(e["file"], {})
        for c in e["citations"]:
            d[c["kind"]] = d.get(c["kind"], 0) + 1
    lines = ["%-36s %8s %9s  %s" % ("file", "comments", "citations", "by kind")]
    for rel in sorted(result["per_file"]):
        v = result["per_file"][rel]
        k = kinds_by_file.get(rel, {})
        lines.append("%-36s %8d %9d  %s" % (rel, v["comments"], v["citations"],
                                            ", ".join("%s %d" % (x, k[x]) for x in sorted(k))))
    lines.append("%-36s %8d %9d" % ("total (%d files)" % len(result["per_file"]),
                                    result["total"]["comments"], result["total"]["citations"]))
    return "\n".join(lines) + "\n"


def run(args):
    result = scan(args.paths, args.map)
    per_kind = result["per_kind"]
    s = json.dumps(result, indent=1, sort_keys=False)
    if args.out:
        with open(args.out, "wb") as f:
            f.write((s + "\n").encode("ascii"))
    elif not args.summary:
        sys.stdout.write(s + "\n")
    if args.summary:
        sys.stdout.write(summary(result))
        return 0
    per_file = result["per_file"]
    sys.stderr.write("find_citations: %d comments with %d citations in %d files\n"
                     % (result["total"]["comments"], result["total"]["citations"], len(per_file)))
    for k in sorted(per_kind, key=lambda k: -per_kind[k]):
        sys.stderr.write("  %-18s %d\n" % (k, per_kind[k]))
    return 0


def self_test():
    rmap = arrival_map.RenameMap()
    names = sorted(old_names(rmap), key=len, reverse=True)
    oldnames_re = re.compile(r"(?<![\w\\])(?:" + "|".join(re.escape(n) for n in names) + r")(?!\w)")
    cases = [
        ("/* task 48.33 keeps it */", {("task", "task 48.33")}),
        ("/* tasks 36.6 to 36.8 */", {("task", "tasks 36.6 to 36.8")}),
        ("/* (35-T.9) */", {("task", "35-T.9")}),
        ("/* design record 04, section 4.2 */", {("design-record", "design record 04"), ("section-of-record", "section 4.2")}),
        ("/* record 15 section 4.3 */", {("design-record", "record 15 section 4.3")}),
        ("/* Q-STG.3 and Q9 */", {("question", "Q-STG.3"), ("question", "Q9")}),
        ("/* since Phase 29 */", {("phase", "Phase 29")}),
        ("/* (owner, 2026-11-10) */", {("owner", "(owner, 2026-11-10)"), ("date", "2026-11-10")}),
        ("/* measured in 2026 on Windows 2000 */", {("date", "2026")}),
        ("/* since 2.4.0.0 */", {("release", "2.4.0.0")}),
        ("/* roadmap-hcd.md */", {("roadmap", "roadmap-hcd.md")}),
        ("/* docs/contributing/lessons.md */", {("docs-file", "docs/contributing/lessons.md")}),
        ("/* xHCI98 reads XhciMsiAvoid */", {("project-name", "xHCI98"), ("old-name", "XhciMsiAvoid")}),
        # bare work-item numbers at the start of a comment or a sentence
        ("/* 36.24: the ring is full */", {("task", "36.24:")}),
        ("// 38.10: no event to repeat", {("task", "38.10:")}),
        ("/*\n * The ring.\n * 47.30: four words first.\n */", {("task", "47.30:")}),
        ("/*\n *\n * (8.7): the window closes.\n */", {("task", "(8.7):")}),
        ("rem 43.29: the V1 interface\nrem and its checks", {("task", "43.29:")}),
        # a reference broken across lines is read whole once the marks go
        ("/* see design record 13\n * section 5.4 */", {("design-record", "design record 13 section 5.4")}),
        ("rem the client contract (task\nrem 43.29)", {("task", "task 43.29")}),
    ]
    clean = [
        "/* xHCI 1.2 section 4.6.5: the Address Device command */",
        "/* the ring owner frees it; owner->Flags is read under the lock */",
        "/* 5.1.2600.5512 is XP SP3's usbport.sys */",
        "/* the Data Stage and the Status Stage of a control transfer */",
        "/* see USB 3.2 section 10.16.2.1, Table 10-10 */",
        "/* a 64-bit field, 8-byte aligned */",
        "/* the event record carries the slot */",
        # numbers at the start of a line that are not work items
        "/* xHCI 1.2 section\n * 4.6: the Address Device command */",
        "/* 4.6.5: Address Device */",
        "/* 2.0: a USB 2.0 hub */",
        "/* 0x20: the first runtime register */",
        "/* 12:30 is not a number of this shape */",
        "/* 1.5 ms: the settle time */",
        "/* the hub's half for USB\n * 3.1: SuperSpeedPlus */",
        "/* 5.1.2600: a Windows build */",
        "rem Windows 98 SE\nrem 4.10.2222: its build",
    ]
    fails = 0
    for text, want in cases:
        got = set((c["kind"], c["text"]) for c in find(text, oldnames_re))
        if not want <= got:
            fails += 1
            print("FAIL %r: found %s, wanted at least %s" % (text, sorted(got), sorted(want)))
    for text in clean:
        got = find(text, oldnames_re)
        if got:
            fails += 1
            print("FAIL %r: flagged %s" % (text, got))
    c = comments_of("x.c", 'char *s = "/* not */"; /* yes */ // also\n')
    if [x[2] for x in c] != ["/* yes */", "// also"]:
        fails += 1
        print("FAIL comments in C: %s" % c)
    c = comments_of("x.cmd", "rem one\nrem two\nset A=1\n:: three\n")
    if [x[2] for x in c] != ["rem one\nrem two", ":: three"]:
        fails += 1
        print("FAIL comments in .cmd: %s" % c)
    # One file, a list of files, and the per-file summary.
    import tempfile
    extra = 0
    d = tempfile.mkdtemp()
    try:
        a = os.path.join(d, "a.c")
        b = os.path.join(d, "b.cmd")
        with open(a, "wb") as f:
            f.write(b"/* 36.24: x */\r\nint a; /* task 48.33 and xHCI98 */\r\n/* clean */\r\n")
        with open(b, "wb") as f:
            f.write(b"@echo off\r\nrem Phase 29\r\necho task 48.33\r\n")
        extra += 1
        r = scan([a])
        if r["per_file"] != {"a.c": {"comments": 2, "citations": 3}}:
            fails += 1
            print("FAIL one file: %s" % r["per_file"])
        extra += 1
        r = scan([a, b])
        if r["per_file"] != {"a.c": {"comments": 2, "citations": 3},
                             "b.cmd": {"comments": 1, "citations": 1}}:
            fails += 1
            print("FAIL a list of files: %s" % r["per_file"])
        extra += 1
        s = summary(r).split("\n")
        if not (s[1].split()[:3] == ["a.c", "2", "3"] and s[2].split()[:3] == ["b.cmd", "1", "1"]
                and "phase 1" in s[2] and s[3].split()[-2:] == ["3", "4"]):
            fails += 1
            print("FAIL summary: %s" % s)
        extra += 1
        try:
            scan([os.path.join(d, "missing.c")])
            fails += 1
            print("FAIL: a missing file was not refused")
        except IOError:
            pass
    finally:
        for n in os.listdir(d):
            os.remove(os.path.join(d, n))
        os.rmdir(d)
    print("find_citations self-test: %d checks, %d failures"
          % (len(cases) + len(clean) + 2 + extra, fails))
    return 1 if fails else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--out")
    ap.add_argument("--map", default=arrival_map.DEFAULT_MAP)
    ap.add_argument("--summary", action="store_true",
                    help="print the counts per file (comments with citations, citations, "
                         "by kind) instead of the JSON; --out still writes the JSON")
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("paths", nargs="*")
    args = ap.parse_args()
    if args.self_test:
        return self_test()
    if not args.paths:
        ap.print_help()
        return 2
    try:
        return run(args)
    except IOError as e:
        sys.stderr.write("find_citations: %s\n" % e)
        return 2


if __name__ == "__main__":
    sys.exit(main())
