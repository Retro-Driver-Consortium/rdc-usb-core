#!/usr/bin/env python3
"""Compare C tokens and script lines with the recorded rename rules.

Run with --self-test to exercise the shared comparison functions.
"""

import argparse
import difflib
import json
import os
import re
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import arrival_map  # noqa: E402
import ctok         # noqa: E402

REPO_ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
MAX_REPORTED = 10


def compare_c(name, src_text, dst_text, rmap, paths, permitted=None):
    """Return a list of difference messages (empty when equal). permitted:
    the file's entries of the permitted differences."""
    try:
        s_toks, _ = ctok.tokenize(src_text)
    except ValueError as e:
        return ["%s: source: %s" % (name, e)]
    try:
        d_toks, _ = ctok.tokenize(dst_text)
    except ValueError as e:
        return ["%s: arrived: %s" % (name, e)]
    s_new = arrival_map.rename_tokens(s_toks, rmap, paths, {})
    errs = []
    if permitted:
        s_new, found = arrival_map.apply_permitted(s_toks, s_new, permitted)
        errs = ["%s: %s" % (name, e) for e in arrival_map.permitted_errors(permitted, found)]
    a = [(t.kind, txt) for t, txt in zip(s_toks, s_new)]
    b = [(t.kind, t.text) for t in d_toks]
    if a == b:
        return errs
    out = errs
    sm = difflib.SequenceMatcher(None, a, b, autojunk=False)
    for op, i1, i2, j1, j2 in sm.get_opcodes():
        if op == "equal":
            continue

        def show(toks, texts, i, j):
            if i == j:
                return "(nothing)"
            return " ".join(_shown(toks[k].kind, texts[k]) for k in range(i, min(j, i + 6))) + \
                (" ..." if j - i > 6 else "")

        s_line = s_toks[i1].line if i1 < len(s_toks) else (s_toks[-1].line if s_toks else 0)
        d_line = d_toks[j1].line if j1 < len(d_toks) else (d_toks[-1].line if d_toks else 0)
        out.append("%s: %s at source line %d (after the map: %s) and arrived line %d (%s)"
                   % (name, op, s_line, show(s_toks, s_new, i1, i2), d_line,
                      show(d_toks, [t.text for t in d_toks], j1, j2)))
        if len(out) >= MAX_REPORTED:
            out.append("%s: further differences not listed" % name)
            break
    return out


def _shown(kind, text):
    return "<end of directive>" if kind == "eol" else text


def text_lines(path, text, rmap, paths, drops, renamed, comment_syntax=None):
    """The code lines of a text file. comment_syntax: the plan's syntax of
    the file's comments where arrival_map does not know them by its name (a
    makefile, an assembly file, a PowerShell script)."""
    kind = arrival_map.file_kind(path)
    comments = arrival_map.comment_lines(text, comment_syntax) if comment_syntax else set()
    out = []
    for no, line in enumerate(text.split("\n"), 1):
        if renamed and any(d.search(line) for d in drops):
            continue
        if not line.strip() or arrival_map.is_text_comment(line, kind, path):
            continue
        if no in comments:
            continue
        if renamed:
            line = arrival_map.rename_text_line(line, kind, rmap, paths, {})
        out.append((no, line))
    return out


def compare_text(name, src_path, src_text, dst_text, rmap, paths, drops, permitted=None,
                 comment_syntax=None):
    """Return a list of difference messages (empty when equal). permitted:
    the file's entries of the permitted differences, whole code lines."""
    try:
        a = text_lines(src_path, src_text, rmap, paths, drops, True, comment_syntax)
    except ValueError as e:
        return ["%s: source: %s" % (name, e)]
    try:
        b = text_lines(src_path, dst_text, rmap, paths, drops, False, comment_syntax)
    except ValueError as e:
        return ["%s: arrived: %s" % (name, e)]
    errs = []
    if permitted:
        new, found = arrival_map.apply_permitted_lines([x[1] for x in a], permitted)
        a = [(x[0], line) for x, line in zip(a, new) if line is not None]
        errs = ["%s: %s" % (name, e) for e in arrival_map.permitted_errors(permitted, found)]
    if [x[1] for x in a] == [x[1] for x in b]:
        return errs
    out = errs
    sm = difflib.SequenceMatcher(None, [x[1] for x in a], [x[1] for x in b], autojunk=False)
    for op, i1, i2, j1, j2 in sm.get_opcodes():
        if op == "equal":
            continue
        sl = a[i1][0] if i1 < len(a) else 0
        dl = b[j1][0] if j1 < len(b) else 0
        out.append("%s: %s at source line %d (%s) and arrived line %d (%s)"
                   % (name, op, sl, a[i1][1] if i1 < i2 else "(nothing)",
                      dl, b[j1][1] if j1 < j2 else "(nothing)"))
        if len(out) >= MAX_REPORTED:
            break
    return out


def read_manifest(path):
    """An arrival manifest's rows."""
    with open(path, "rb") as f:
        lines = f.read().decode("ascii").split("\r\n")
    head = lines[0].split("\t")
    rows = []
    for line in lines[1:]:
        if line:
            rows.append(dict(zip(head, line.split("\t"))))
    return rows


def unlisted(present, listed, range_dests):
    """The files present in the plan's folders (repository-relative paths)
    that are neither a row of the manifest nor a destination of a range
    map."""
    return sorted(f for f in present if f not in listed and f not in range_dests)


def range_destinations(plan):
    out = set()
    for m in plan.get("range_maps", []):
        data = read_json(os.path.join(HERE, m))
        for r in data["ranges"]:
            if r.get("dest"):
                out.add(r["dest"])
        for f in data.get("new_files", []):
            out.add(f["dest"])
    return out


def written_new(plan, root):
    """The files the plan names as written new ("new_files", each a path
    with its reason; "written_new", each a path with its record) as a set of
    repository-relative paths, and the failures: an entry with no path or
    no record, a listed file that is absent."""
    out = set()
    errs = []
    for n in plan.get("new_files", []):
        out.add(n["path"])
        if not os.path.isfile(os.path.join(root, n["path"])):
            errs.append("%s: a file the plan names as written new is missing" % n["path"])
    for k, n in enumerate(plan.get("written_new", []), 1):
        path = str(n.get("path") or "").replace("\\", "/")
        if not path:
            errs.append("written_new %d: no path" % k)
            continue
        out.add(path)
        if not str(n.get("record") or "").strip():
            errs.append("%s: written_new names no record" % path)
        if not os.path.isfile(os.path.join(root, path)):
            errs.append("%s: a file the plan names as written new is missing" % path)
    return out, errs


def plan_folders(plan):
    """The folders a plan names beyond its manifest's rows: its "folders"
    and the folders of its written-new files (repository-relative)."""
    out = set(str(f).replace("\\", "/").rstrip("/") for f in plan.get("folders", []))
    for n in plan.get("new_files", []) + plan.get("written_new", []):
        if n.get("path"):
            out.add(os.path.dirname(str(n["path"]).replace("\\", "/")))
    return out


def sibling_files(plan, root):
    """The files of the manifests of the plan's sibling plans ("sibling_plans",
    file names beside this script), repository-relative."""
    out = set()
    for name in plan.get("sibling_plans", []):
        with open(os.path.join(HERE, name), "rb") as f:
            other = json.loads(f.read().decode("ascii"))
        out |= set(r["file_here"] for r in read_manifest(os.path.join(root, other["manifest"])))
    return out


def present_files(root, rows, folders=()):
    """Every file in the folders the manifest's rows are in, and in the
    other folders given, but the manifest and README.md."""
    dirs = sorted(set(os.path.dirname(r["file_here"]) for r in rows) | set(folders))
    out = set()
    for d in dirs:
        full = os.path.join(root, d)
        if not os.path.isdir(full):
            continue
        for name in os.listdir(full):
            if os.path.isfile(os.path.join(full, name)) and name not in ("ARRIVAL.tsv", "README.md"):
                out.add((d + "/" + name).replace("\\", "/"))
    return out


def form_errors(name, text):
    """The arrived file's form: CRLF line endings, no byte the rules refuse."""
    out = []
    bad = ctok.check_bytes(text.encode("ascii"))
    if bad:
        out.append("%s: byte 0x%02X at offset %d; %d such bytes in all"
                   % (name, bad[0][1], bad[0][0], len(bad)))
    lf = text.count("\n")
    crlf = text.count("\r\n")
    if lf != crlf or text.count("\r") != crlf:
        out.append("%s: line endings are not all CRLF (%d LF, %d CRLF)" % (name, lf, crlf))
    return out


def merge_permitted(pd_data, pa_data):
    """The permitted differences and the permitted adaptations as one
    PermittedDifferences, and the set of (file, first line) of the
    adaptations' regions. Every adaptation, entry or region, names its
    design record; a region of one list overlapping a region of the other
    raises ValueError, as two regions of one list do."""
    pd_data = pd_data or {}
    pa_data = pa_data or {}
    for kind in ("entries", "regions"):
        for n, e in enumerate(pa_data.get(kind, []), 1):
            if not str(e.get("record") or "").strip():
                raise ValueError("permitted adaptation (%s %d, %s): no record"
                                 % (kind, n, e.get("file", "?")))
    merged = {"entries": list(pd_data.get("entries", [])) + list(pa_data.get("entries", [])),
              "regions": list(pd_data.get("regions", [])) + list(pa_data.get("regions", []))}
    adapted = set((str(r.get("file", "")).replace("\\", "/"), r["lines"][0])
                  for r in pa_data.get("regions", [])
                  if isinstance(r.get("lines"), list) and r["lines"])
    return arrival_map.PermittedDifferences(data=merged), adapted


def read_json(path):
    with open(path, "rb") as f:
        return json.loads(f.read().decode("ascii"))


# ---------------------------------------------------------------- self-test

def self_test():
    rmap = arrival_map.RenameMap()
    paths = arrival_map.PathRules([{"context": "c-include", "old": "../src/", "new": "../"}])
    base = (
        '/* head comment, with "quotes" and // inside */\n'
        '#include "xhci.h" // trailing comment\n'
        '#define NAME(X) X("XhciMsiAvoid") \\\n'
        '    X("XhciStreamsOff") /* a comment inside a macro */\n'
        'static const char *s = "not /* a comment */ and not // either";\n'
        "static const char q = '\"'; /* a quote char then a comment */\n"
        "static const char a = '\\''; // an escaped apostrophe\n"
        'int f(int x) { return x /2 /* half */ + 1; }\n'
        '#if 0 /* block\n'
        '   spanning lines */\n'
        '#endif\n'
        'int g = 1; /* // nested looking */ int h = 2;\n'
    )
    renamed = base.replace('"XhciMsiAvoid"', '"RdcUsbXhciMsiAvoid"').replace(
        '"XhciStreamsOff"', '"RdcUsbXhciStreamsOff"')
    cases = []

    def case(label, src, dst, want_pass, p=paths):
        cases.append((label, src, dst, want_pass, p))

    case("identical after the map", base, renamed, True)
    case("only comment text changed",
         base, renamed.replace("head comment", "a different head")
         .replace("trailing comment", "rewritten")
         .replace("/* half */", "/* one half of it, rewritten */")
         .replace("a comment inside a macro", "other words"), True)
    case("a comment removed, the code kept",
         base, renamed.replace(" // trailing comment", "").replace(" /* half */", ""), True)
    case("a block comment made into line comments",
         base, renamed.replace("/* a quote char then a comment */", "// a quote char"), True)
    case("a code token changed", base, renamed.replace("x /2", "x /4"), False)
    case("an identifier changed", base, renamed.replace("int g = 1", "int gg = 1"), False)
    case("text inside a string changed",
         base, renamed.replace("not /* a comment */", "not /* a remark */"), False)
    case("a string with // inside cut short",
         base, renamed.replace(" and not // either", ""), False)
    case("the rename not applied", base, base, False)
    case("a rename applied where the map has none",
         base, renamed.replace('"xhci.h"', '"rdcu.h"'), False)
    case("a continuation removed, the directive ending earlier",
         base, renamed.replace('X("RdcUsbXhciMsiAvoid") \\\n', 'X("RdcUsbXhciMsiAvoid")\n'), False)
    case("a continuation added inside a token-free run",
         base, renamed.replace("int f(int x) {", "int f(int x) \\\n{"), True)
    case("a comment opened inside a comment-like string",
         base, renamed.replace("'\"';", "'\"' ;"), True)
    case("a comment merging two tokens",
         'int a/**/b;\n', 'int ab;\n', False)
    case("a comment kept as a separator",
         'int a/**/b;\n', 'int a b;\n', True)
    case("an include path rewritten by the path rule",
         '#include "../src/xhci_hub.h"\n', '#include "../xhci_hub.h"\n', True)
    case("an include path left as it was",
         '#include "../src/xhci_hub.h"\n', '#include "../src/xhci_hub.h"\n', False)
    case("a wide setting name renamed",
         'w = L"XhciLogVerbosity";\n', 'w = L"RdcUsbLogVerbosity";\n', True)
    case("a directive's end moved by a // comment's continuation",
         '#define A 1 // note\nint b;\n', '#define A 1 // note \\\nint b;\n', False)
    fails = 0
    for label, src, dst, want_pass, p in cases:
        diffs = compare_c("case", src, dst, rmap, p)
        ok = (not diffs) == want_pass
        if not ok:
            fails += 1
            print("FAIL %s: %s" % (label, diffs or "no difference found"))
    # the tokeniser on its own
    toks, comments = ctok.tokenize('a = "/*" ; // c1\n/* c2 */ b = \'*\' / 2;\n')
    kinds = [(t.kind, t.text) for t in toks]
    want = [("id", "a"), ("punct", "="), ("str", '"/*"'), ("punct", ";"),
            ("id", "b"), ("punct", "="), ("chr", "'*'"), ("punct", "/"),
            ("num", "2"), ("punct", ";")]
    extra = 1
    if kinds != want or [c.text for c in comments] != ["// c1", "/* c2 */"]:
        fails += 1
        print("FAIL tokeniser: %s %s" % (kinds, [c.text for c in comments]))
    extra += 1
    try:
        ctok.tokenize("int a; /* never closed\n")
        fails += 1
        print("FAIL: an unterminated comment was accepted")
    except ValueError:
        pass
    extra += 1
    toks, _ = ctok.tokenize("#define X 1 \\\r\n  + 2\r\nint y;\r\n")
    lines = [(t.text, t.line) for t in toks if t.kind != "eol"]
    if lines != [("#", 1), ("define", 1), ("X", 1), ("1", 1), ("+", 2), ("2", 2),
                 ("int", 3), ("y", 3), (";", 3)]:
        fails += 1
        print("FAIL line numbers across a CRLF continuation: %s" % lines)
    extra += 1
    t = compare_text("t", "t.cmd", "rem a\ncall :run x \"x.c ..\\src\\x.c\"\n",
                     "rem rewritten\ncall :run x \"x.c ..\\x.c\"\n", rmap,
                     arrival_map.PathRules([{"context": "text", "old": "..\\src\\", "new": "..\\"}]), [])
    if t:
        fails += 1
        print("FAIL text compare: %s" % t)
    # A script's code lines are compared exactly: what it prints is code.
    cmd_src = "@echo off\nrem why\necho Host tests  PASSED.\n\nset A=1\n"
    for label, dst, want_pass in (
            ("a comment rewritten, a blank line added", "@echo off\nrem the reason\n\necho Host tests  PASSED.\nset A=1\n", True),
            ("a comment deleted", "@echo off\necho Host tests  PASSED.\nset A=1\n", True),
            ("printed text changed", "@echo off\nrem why\necho Host tests PASSED.\nset A=1\n", False),
            ("indentation changed", "@echo off\nrem why\n  echo Host tests  PASSED.\nset A=1\n", False),
            ("a code line made into a comment", "@echo off\nrem why\nrem echo Host tests  PASSED.\nset A=1\n", False)):
        extra += 1
        t = compare_text("t", "t.cmd", cmd_src, dst, rmap, arrival_map.PathRules(), [])
        if (not t) != want_pass:
            fails += 1
            print("FAIL text compare, %s: %s" % (label, t or "no difference found"))
    # The permitted differences: exactly the listed change is accepted, and
    # an entry not found as often as it says is a failure of its own.
    pd = arrival_map.PermittedDifferences(data={"entries": [
        {"file": "t.c", "source": 'f(s, "pfx: ", 8);', "arrived": 'f(s, "pfx: ", 10);',
         "count": 1, "reason": "the prefix's length"}]})
    ents = pd.for_file("t.c")
    psrc = 'f(s, "pfx: ", 8); g(8);\n'
    for label, src, dst, want_pass in (
            ("a permitted difference made", psrc, 'f(s, "pfx: ", 10); /* why */ g(8);\n', True),
            ("a permitted difference not made", psrc, psrc, False),
            ("a change beside the permitted one", psrc, 'f(s, "pfx: ", 10); g(10);\n', False),
            ("a permitted difference made otherwise", psrc, 'f(s, "pfx: ", 9); g(8);\n', False),
            ("an entry that is not used", 'g(8);\n', 'g(8);\n', False),
            ("an entry found more often than it says",
             psrc + 'f(s, "pfx: ", 8);\n', 'f(s, "pfx: ", 10); g(8);\nf(s, "pfx: ", 10);\n', False)):
        extra += 1
        diffs = compare_c("t.c", src, dst, rmap, paths, ents)
        if (not diffs) != want_pass:
            fails += 1
            print("FAIL %s: %s" % (label, diffs or "no difference found"))
    extra += 1
    if not pd.for_file("u.c") == [] or compare_c("u.c", psrc, psrc, rmap, paths, pd.for_file("u.c")):
        fails += 1
        print("FAIL: an entry reached a file it does not name")
    # In a script, a permitted difference is one whole code line.
    lpd = arrival_map.PermittedDifferences(data={"entries": [
        {"file": "t.cmd", "source": "echo Run setup.ps1.", "arrived": "echo Set MSVC6.",
         "count": 1, "reason": "a script that is not here"}]})
    lsrc = "@echo off\nrem why\necho Run setup.ps1.\n"
    for label, src, dst, want_pass in (
            ("a permitted line made", lsrc, "@echo off\nrem the reason\necho Set MSVC6.\n", True),
            ("a permitted line not made", lsrc, lsrc, False),
            ("a permitted line made otherwise", lsrc, "@echo off\necho Set MSVC6 now.\n", False),
            ("a line entry that is not used", "@echo off\n", "@echo off\n", False)):
        extra += 1
        t = compare_text("t", "t.cmd", src, dst, rmap, arrival_map.PathRules(), [],
                         lpd.for_file("t.cmd"))
        if (not t) != want_pass:
            fails += 1
            print("FAIL script line, %s: %s" % (label, t or "no difference found"))
    # A script line deleted by an entry whose arrived is empty (record 0048,
    # step 1): the line gone passes; the line kept, or another line gone,
    # fails; an empty source is refused.
    dpd = arrival_map.PermittedDifferences(data={"entries": [
        {"file": "t.cmd", "source": "call :run b", "arrived": "", "count": 1, "reason": "r"}]})
    dsrc = "@echo off\ncall :run a\ncall :run b\ncall :run c\n"
    for label, dst, want_pass in (
            ("a deleted line gone", "@echo off\nrem b went elsewhere\ncall :run a\ncall :run c\n", True),
            ("a deleted line kept", dsrc, False),
            ("another line gone instead", "@echo off\ncall :run a\ncall :run b\n", False)):
        extra += 1
        t = compare_text("t", "t.cmd", dsrc, dst, rmap, arrival_map.PathRules(), [],
                         dpd.for_file("t.cmd"))
        if (not t) != want_pass:
            fails += 1
            print("FAIL script line deletion, %s: %s" % (label, t or "no difference found"))
    extra += 1
    try:
        arrival_map.PermittedDifferences(data={"entries": [
            {"file": "t.cmd", "source": "", "arrived": "", "count": 1, "reason": "r"}]})
        fails += 1
        print("FAIL a script line entry with an empty source: accepted")
    except ValueError:
        pass
    extra += 1
    try:
        arrival_map.PermittedDifferences(data={"entries": [
            {"file": "t.c", "source": "int a;", "arrived": "", "count": 1, "reason": "r"}]})
        fails += 1
        print("FAIL a C entry with an empty arrived: accepted")
    except ValueError:
        pass
    for label, entry in (("a comment line", {"source": "rem a", "arrived": "rem b"}),
                         ("two lines", {"source": "echo a", "arrived": "echo b\necho c"}),
                         ("no change", {"source": "echo a", "arrived": "echo a"})):
        extra += 1
        e = {"file": "t.cmd", "count": 1, "reason": "r"}
        e.update(entry)
        try:
            arrival_map.PermittedDifferences(data={"entries": [e]})
            fails += 1
            print("FAIL script line entry with %s: accepted" % label)
        except ValueError:
            pass
    # A region: source lines replaced before the map (a deletion here), the
    # rest compared as before; lines that no longer have the SHA-1 recorded
    # are a failure, and so is a change beside the region.
    rsrc = 'int a;\nint b; /* gone */\nint c;\n'
    rpd = arrival_map.PermittedDifferences(data={"regions": [
        {"file": "t.c", "kind": "code", "lines": [2, 2],
         "source_sha1": arrival_map.sha1_text("int b; /* gone */"), "arrived": "",
         "reason": "r"}]})
    for label, src, dst, want_pass in (
            ("a region's deletion made", rsrc, "int a; /* kept */\nint c;\n", True),
            ("a region's deletion not made", rsrc, rsrc, False),
            ("a change beside the region", rsrc, "int a;\nint d;\n", False),
            ("a region on lines that changed", rsrc.replace("int b;", "int bb;"),
             "int a;\nint c;\n", False)):
        extra += 1
        try:
            s = arrival_map.apply_regions(src, rpd.regions_for("t.c"))
            diffs = compare_c("t.c", s, dst, rmap, paths)
        except ValueError as e:
            diffs = [str(e)]
        if (not diffs) != want_pass:
            fails += 1
            print("FAIL %s: %s" % (label, diffs or "no difference found"))
    extra += 1
    if rpd.files() != ["t.c"] or rpd.regions_for("u.c") != []:
        fails += 1
        print("FAIL: a region's file is not listed, or reaches a file it does not name")
    # The permitted adaptations (record 0030): applied with the arrival's
    # list, each naming its record, never overlapping an arrival region.
    areg = {"file": "t.c", "kind": "code", "lines": [3, 3],
            "source_sha1": arrival_map.sha1_text("int c;"), "arrived": "long c;",
            "reason": "r", "record": "record 0030"}
    pd_data = {"regions": [{"file": "t.c", "kind": "code", "lines": [2, 2],
                            "source_sha1": arrival_map.sha1_text("int b; /* gone */"),
                            "arrived": "", "reason": "r"}]}
    for label, pa, dst, want_pass in (
            ("an adaptation made with the arrival's region", {"regions": [areg]},
             "int a;\nlong c;\n", True),
            ("an adaptation not made", {"regions": [areg]}, "int a;\nint c;\n", False),
            ("an adaptation with no record",
             {"regions": [dict(areg, record="")]}, "int a;\nlong c;\n", False),
            ("an adaptation entry with no record",
             {"entries": [{"file": "t.c", "source": "int c;", "arrived": "int d;",
                           "count": 1, "reason": "r"}]}, "int a;\nint d;\n", False),
            ("an adaptation overlapping an arrival region",
             {"regions": [dict(areg, lines=[2, 3], source_sha1=arrival_map.sha1_text(
                 "int b; /* gone */\nint c;"))]}, "int a;\nlong c;\n", False)):
        extra += 1
        try:
            mpd, adapted = merge_permitted(pd_data, pa)
            got = arrival_map.apply_regions(rsrc, mpd.regions_for("t.c"))
            diffs = compare_c("t.c", got, dst, rmap, paths, mpd.for_file("t.c"))
            if not diffs and adapted != set([("t.c", 3)]):
                diffs = ["the adaptations' regions miscounted: %r" % (adapted,)]
        except ValueError as e:
            diffs = [str(e)]
        if (not diffs) != want_pass:
            fails += 1
            print("FAIL %s: %s" % (label, diffs or "no difference found"))
    # A plan's comment syntax: comment lines rewritten freely, code lines
    # (a makefile's rule, a recipe line, an instruction, a PowerShell
    # #requires line and a here-string's lines) still compared whole.
    PS = '#requires -Version 2.0\n# why: 2026-10-29\n$h = @"\n# kept\n"@\n$s = \'a\n# in single\nb\'\n$d = "a\n# in double\nb"\n$x = 1 <# opened mid-line\n# in block\n#>\nexit 0\n'
    syn_cases = (
        ("make", "# why: task 1\nx.obj : x.c\n\t$(CC) x.c\nOBJS = a.obj &\n# b.obj\nY = 1 \\\n# z\ndefine X\n# in define\nendef\nr : s\n\tcl @<<\n# in inline\n<<\n", (
            ("a # line rewritten", "# the reason\nx.obj : x.c\n\t$(CC) x.c\nOBJS = a.obj &\n# b.obj\nY = 1 \\\n# z\ndefine X\n# in define\nendef\nr : s\n\tcl @<<\n# in inline\n<<\n", True),
            ("a rule changed", "# why: task 1\nx.obj : y.c\n\t$(CC) x.c\nOBJS = a.obj &\n# b.obj\nY = 1 \\\n# z\ndefine X\n# in define\nendef\nr : s\n\tcl @<<\n# in inline\n<<\n", False),
            ("a rule made a comment", "# why: task 1\n# x.obj : x.c\n\t$(CC) x.c\nOBJS = a.obj &\n# b.obj\nY = 1 \\\n# z\ndefine X\n# in define\nendef\nr : s\n\tcl @<<\n# in inline\n<<\n", False),
            ("a command line made a # line", "# why: task 1\nx.obj : x.c\n\t# $(CC) x.c\nOBJS = a.obj &\n# b.obj\nY = 1 \\\n# z\ndefine X\n# in define\nendef\nr : s\n\tcl @<<\n# in inline\n<<\n", False),
            ("a # line after an & continuation changed", "# why: task 1\nx.obj : x.c\n\t$(CC) x.c\nOBJS = a.obj &\n# c.obj\nY = 1 \\\n# z\ndefine X\n# in define\nendef\nr : s\n\tcl @<<\n# in inline\n<<\n", False),
            ("a # line after a \\ continuation changed", "# why: task 1\nx.obj : x.c\n\t$(CC) x.c\nOBJS = a.obj &\n# b.obj\nY = 1 \\\n# w\ndefine X\n# in define\nendef\nr : s\n\tcl @<<\n# in inline\n<<\n", False),
            ("a # line in a define body changed", "# why: task 1\nx.obj : x.c\n\t$(CC) x.c\nOBJS = a.obj &\n# b.obj\nY = 1 \\\n# z\ndefine X\n# other\nendef\nr : s\n\tcl @<<\n# in inline\n<<\n", False),
            ("a # line in an inline file changed", "# why: task 1\nx.obj : x.c\n\t$(CC) x.c\nOBJS = a.obj &\n# b.obj\nY = 1 \\\n# z\ndefine X\n# in define\nendef\nr : s\n\tcl @<<\n# other\n<<\n", False),
            ("an inline file left open", "# why: task 1\nx.obj : x.c\n\t$(CC) x.c\nOBJS = a.obj &\n# b.obj\nY = 1 \\\n# z\ndefine X\n# in define\nendef\nr : s\n\tcl @<<\n# in inline\n", False))),
        ("asm", "; why: task 1\n  mov eax,1 ; one\nCOMMENT ~\n; in block\n~\n  db 1, \\\n; continued\n", (
            ("a ; line rewritten", "; the reason\n  mov eax,1 ; one\nCOMMENT ~\n; in block\n~\n  db 1, \\\n; continued\n", True),
            ("an instruction's trailing comment changed", "; why\n  mov eax,1 ; uno\nCOMMENT ~\n; in block\n~\n  db 1, \\\n; continued\n", False),
            ("an instruction made a comment", "; why\n; mov eax,1 ; one\nCOMMENT ~\n; in block\n~\n  db 1, \\\n; continued\n", False),
            ("a ; line in a COMMENT block changed", "; why\n  mov eax,1 ; one\nCOMMENT ~\n; other\n~\n  db 1, \\\n; continued\n", False),
            ("a ; line after a continuation changed", "; why\n  mov eax,1 ; one\nCOMMENT ~\n; in block\n~\n  db 1, \\\n; other\n", False),
            ("a COMMENT block left open", "; why\n  mov eax,1 ; one\nCOMMENT ~\n; in block\n", False))),
        ("powershell", PS, (
            ("a # line rewritten", PS.replace("# why: 2026-10-29", "# the reason"), True),
            ("#requires changed", PS.replace("-Version 2.0", "-Version 99.0"), False),
            ("#requires made a plain comment", PS.replace("#requires", "# requires"), False),
            ("a here-string's # line changed", PS.replace("# kept", "# changed"), False),
            ("a # line in a multi-line '...' string changed", PS.replace("# in single", "# other"), False),
            ("a # line in a multi-line \"...\" string changed", PS.replace("# in double", "# other"), False),
            ("a # line in a block comment opened mid-line changed", PS.replace("# in block", "# other"), False),
            ("an unterminated <# appended", PS + "<# never closed\n", False),
            ("an unterminated '...' appended", PS + "$t = 'never closed\n", False),
            ("an unterminated \"...\" appended", PS + "$t = \"never `\" closed\n", False),
            ("a '' inside a string does not close it", PS.replace("$s = 'a\n", "$s = 'it''s\n").replace("# in single", "# other"), False))),
    )
    for syn, src, variants in syn_cases:
        for label, dst, want_pass in variants:
            extra += 1
            name = {"make": "makefile", "asm": "t.asm", "powershell": "t.ps1"}[syn]
            t = compare_text("t", name, src, dst, rmap, arrival_map.PathRules(), [], None, syn)
            if (not t) != want_pass:
                fails += 1
                print("FAIL comment syntax %s, %s: %s" % (syn, label, t or "no difference found"))
    extra += 1
    if not compare_text("t", "makefile", "# why\nx.obj : x.c\n", "# the reason\nx.obj : x.c\n", rmap,
                        arrival_map.PathRules(), []):
        fails += 1
        print("FAIL a makefile's # line rewritten passed with no comment syntax")
    extra += 1
    try:
        arrival_map.comment_lines("x\n", "cobol")
        fails += 1
        print("FAIL an unknown comment syntax was accepted")
    except ValueError:
        pass
    # Every file of the folder is a manifest row or a range map's destination.
    for label, present, want in (
            ("every file listed", {"c/a.c", "c/b.c"}, []),
            ("a file written new, as a range destination is passed", {"c/a.c", "c/n.h"}, []),
            ("a file made from ranges", {"c/a.c", "c/r.c"}, []),
            ("a file nobody lists", {"c/a.c", "c/x.c"}, ["c/x.c"])):
        extra += 1
        got = unlisted(present, {"c/a.c", "c/b.c"}, {"c/r.c", "c/n.h"})
        if got != want:
            fails += 1
            print("FAIL unlisted files, %s: %s" % (label, got))
    # The written-new list (record 0048, section 5): a listed file present
    # passes; listed and absent, listed with no record, and present and
    # unlisted each fail; a plan's own folder is read when no row is in it.
    tmp = tempfile.mkdtemp(prefix="rdcu-sc-")
    try:
        os.makedirs(os.path.join(tmp, "src", "xhci"))
        with open(os.path.join(tmp, "src", "xhci", "xhci_types.h"), "wb") as f:
            f.write(b"int x;\r\n")
        with open(os.path.join(tmp, "src", "xhci", "README.md"), "wb") as f:
            f.write(b"r\r\n")
        good = {"folders": ["src/xhci"],
                "written_new": [{"path": "src/xhci/xhci_types.h", "record": "record 0048"}]}
        for label, plan, extra_file, want in (
                ("a written-new file listed and present", good, None, 0),
                ("a written-new file listed and absent",
                 dict(good, written_new=good["written_new"] + [{"path": "src/xhci/gone.h", "record": "r"}]),
                 None, 1),
                ("a written-new file with no record",
                 dict(good, written_new=[{"path": "src/xhci/xhci_types.h", "record": ""}]), None, 1),
                ("a file present that no list names", good, "stray.c", 1),
                ("the plan's folder read with no row in it",
                 {"folders": ["src/xhci"]}, None, 1)):
            extra += 1
            if extra_file:
                with open(os.path.join(tmp, "src", "xhci", extra_file), "wb") as f:
                    f.write(b"int y;\r\n")
            listed, errs = written_new(plan, tmp)
            errs = errs + unlisted(present_files(tmp, [], plan_folders(plan)), set(), listed)
            if extra_file:
                os.remove(os.path.join(tmp, "src", "xhci", extra_file))
            if len(errs) != want:
                fails += 1
                print("FAIL %s: %d failures %s, %d expected" % (label, len(errs), errs, want))
        # Range destinations come from the shared map.
        extra += 1
        mp = os.path.join(tmp, "scripts", "map.json")
        os.makedirs(os.path.dirname(mp))
        with open(mp, "wb") as f:
            f.write(json.dumps({"ranges": [{"dest": "c/base.c"}, {"dest": "c/moved.c"}]}).encode("ascii"))
        got = range_destinations({"range_maps": [mp]})
        if got != {"c/base.c", "c/moved.c"}:
            fails += 1
            print("FAIL a range map's destinations: %s" % got)
        # A sibling plan's manifest: its files are known to the shared lists.
        extra += 1
        os.makedirs(os.path.join(tmp, "c"))
        with open(os.path.join(tmp, "c", "M.tsv"), "wb") as f:
            f.write(b"file_here\tsource_path\r\nc/a.c\tsrc/a.c\r\n")
        sib = os.path.join(tmp, "sibling.json")
        with open(sib, "wb") as f:
            f.write(json.dumps({"manifest": "c/M.tsv"}).encode("ascii"))
        got = sibling_files({"sibling_plans": [sib]}, tmp)
        if got != set(["c/a.c"]):
            fails += 1
            print("FAIL a sibling plan's manifest: %s" % (got,))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    extra += 1
    if form_errors("t", "a\r\nb\n") == [] or form_errors("t", "a\r\nb\r\n") != []:
        fails += 1
        print("FAIL: the CRLF form check")
    print("strip_compare self-test: %d checks, %d failures" % (len(cases) + extra, fails))
    return 1 if fails else 0


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--self-test", action="store_true", required=True)
    ap.parse_args()
    sys.exit(self_test())
