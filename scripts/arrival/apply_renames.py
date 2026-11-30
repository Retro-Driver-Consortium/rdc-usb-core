#!/usr/bin/env python3
"""Apply recorded rename rules to in-memory source text.

Run with --self-test to exercise the rename rules.
"""

import argparse
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import arrival_map  # noqa: E402
import ctok         # noqa: E402

NOTICE = re.compile(r"copyright|spdx-license-identifier|\blicen[cs]e[ds]?\b", re.I)


class Refused(Exception):
    pass


def check_bytes(path, data):
    bad = ctok.check_bytes(data)
    if bad:
        off, b = bad[0]
        raise Refused("%s: byte 0x%02X at offset %d (line %d); %d such bytes in all"
                      % (path, b, off, ctok.line_of_offset(data, off), len(bad)))


def to_lf(path, text):
    text = text.replace("\r\n", "\n")
    if "\r" in text:
        raise Refused("%s: a CR that is not part of CRLF" % path)
    return text


def notices(text):
    """Every comment line, or text line, that carries a notice word."""
    found = []
    for i, line in enumerate(text.split("\n"), 1):
        if NOTICE.search(line) and re.search(r"copyright|spdx", line, re.I):
            found.append("%d: %s" % (i, line.strip()))
    return found


def transform(src_path, dest_path, text, rmap, paths, drops, counts, permitted=None,
              regions=None, comment_syntax=None):
    """The arrived text (LF) of one source file (LF). permitted: the
    destination's entries of the permitted differences (C fragments, or a
    script's whole code lines); regions: its permitted regions (C only),
    applied to the source before the map; comment_syntax: the plan's syntax
    of the file's comments where arrival_map does not know them by its name
    (arrival_map.comment_lines), whose comment lines are left as they are,
    as rem lines are in a .cmd."""
    kind = arrival_map.file_kind(src_path)
    if regions and kind != "c":
        raise Refused("%s: a permitted region names a file that is not C" % dest_path)
    if kind == "c":
        try:
            if regions:
                text = arrival_map.apply_regions(text, regions)
                counts["permitted regions"] = len(regions)
            return arrival_map.rename_c(text, rmap, paths, counts, permitted)
        except ValueError as e:
            raise Refused("%s: %s" % (dest_path, e))
    out = []
    code = []
    lines = text.split("\n")
    try:
        comments = arrival_map.comment_lines(text, comment_syntax) if comment_syntax else set()
    except ValueError as e:
        raise Refused("%s: %s" % (dest_path, e))
    for no, line in enumerate(lines, 1):
        if any(d.search(line) for d in drops):
            counts["drop line"] = counts.get("drop line", 0) + 1
            continue
        if arrival_map.is_text_comment(line, kind, src_path) or no in comments:
            out.append(line)
            continue
        code.append(len(out))
        out.append(arrival_map.rename_text_line(line, kind, rmap, paths, counts))
    if permitted:
        new, found = arrival_map.apply_permitted_lines([out[i] for i in code], permitted)
        errs = arrival_map.permitted_errors(permitted, found)
        if errs:
            raise Refused("%s: %s" % (dest_path, "; ".join(errs)))
        for i, line in zip(code, new):
            out[i] = line
        out = [line for line in out if line is not None]
        for e in permitted:
            key = "permitted difference %d" % e["n"]
            counts[key] = counts.get(key, 0) + found[e["n"]]
    return "\n".join(out)


def describe(counts, renamed_from):
    parts = []
    if renamed_from:
        parts.append("file renamed from %s" % renamed_from)
    names = sorted(k for k in counts if not k.startswith("path ")
                   and not k.startswith("permitted difference ")
                   and k not in ("drop line", "permitted regions"))
    if names:
        parts.append("renames: " + ", ".join("%s x%d" % (k, counts[k]) for k in names))
    perm = sorted((k for k in counts if k.startswith("permitted difference ")),
                  key=lambda k: int(k.split()[-1]))
    if perm:
        parts.append("permitted differences (permitted-differences.json): "
                     + ", ".join("%s x%d" % (k.split()[-1], counts[k]) for k in perm))
    if counts.get("permitted regions"):
        parts.append("permitted code regions (permitted-differences.json): %d"
                     % counts["permitted regions"])
    pathk = sorted(k for k in counts if k.startswith("path "))
    if pathk:
        parts.append("paths: " + ", ".join("%s x%d" % (k[5:], counts[k]) for k in pathk))
    if "drop line" in counts:
        parts.append("lines dropped: %d (the suites that did not arrive)" % counts["drop line"])
    parts.append("line endings LF to CRLF")
    return "; ".join(parts)


def dest_of(it, dest_dir, rmap):
    """The destination path (relative to the destination root) of a plan item."""
    base = it.get("dest") or os.path.basename(it["source"])
    head, name = os.path.split(base)
    new_name, _ = rmap.file_name(name)
    return os.path.join(dest_dir, head, new_name).replace("\\", "/")


def self_test():
    rmap = arrival_map.RenameMap()
    paths = arrival_map.PathRules([{"context": "c-include", "old": "../src/", "new": "../"},
                                   {"context": "text", "old": "..\\src\\", "new": "..\\"}])
    cases = [
        ('#define A X("XhciMsiAvoid") /* XhciMsiAvoid */\n',
         '#define A X("RdcUsbXhciMsiAvoid") /* XhciMsiAvoid */\n'),
        ('w = L"XhciLogVerbosity";\n', 'w = L"RdcUsbLogVerbosity";\n'),
        ('a = "XhciLogVerbosityX";\n', 'a = "XhciLogVerbosityX";\n'),
        ('#define I "USB\\\\XHCI98_HUB"\n#define J "USB\\\\XHCI98_HUB30"\n',
         '#define I "USB\\\\RDCUXHCI_HUB"\n#define J "USB\\\\RDCUXHCI_HUB30"\n'),
        ('#define HCD_MACHINE_KEY L"USB"\nx = L"USB";\n',
         '#define HCD_MACHINE_KEY L"RdcUsb"\nx = L"USB";\n'),
        ('#define T 0x48383958UL\n', '#define T 0x48636452UL\n'),
        ('#include "../src/xhci98_streams.h"\n#include "xhci98_streams.h"\n',
         '#include "../rdcu_streams.h"\n#include "rdcu_streams.h"\n'),
        ('s = "xhci98: "; t = "xhci98:";\n', 's = "rdcuxhci: "; t = "xhci98:";\n'),
        ('s = "xhci98: %s"; t = "on xhci98: left";\n',
         's = "rdcuxhci: %s"; t = "on xhci98: left";\n'),
        ('a = "USB\\\\XHCI98_NOXPORT&VID_1"; b = "USB\\\\XHCI98_NOXPORT";\n'
         'c = "USB\\\\XHCI98_NOXPORTS";\n',
         'a = "USB\\\\RDCUXHCI_NOXPORT&VID_1"; b = "USB\\\\RDCUXHCI_NOXPORT";\n'
         'c = "USB\\\\XHCI98_NOXPORTS";\n'),
        ('// "XhciMsiAvoid"\nc = \'"\'; /* "XhciMsiAvoid" */\n',
         '// "XhciMsiAvoid"\nc = \'"\'; /* "XhciMsiAvoid" */\n'),
    ]
    fails = 0
    for src, want in cases:
        got = arrival_map.rename_c(src, rmap, paths, {})
        if got != want:
            fails += 1
            print("FAIL rename: %r -> %r, wanted %r" % (src, got, want))
    # The permitted differences: made token for token, the comment and the
    # spacing around them kept; an entry found too often, too seldom or not
    # at all refuses the file.
    pd = arrival_map.PermittedDifferences(data={"entries": [
        {"file": "d/t.c", "source": 'CHECK_EQ(n, 8, "8 long")',
         "arrived": 'CHECK_EQ(n, 10, "10 long")', "count": 1, "reason": "r"}]})
    src = 'x = 8; /* 8 */\nCHECK_EQ(n,  8, /* the prefix */ "8 long");\n'
    try:
        got = transform("t.c", "d/t.c", src, rmap, paths, [], {}, pd.for_file("d/t.c"))
    except Refused as e:
        got = str(e)
    extra = 1
    if got != 'x = 8; /* 8 */\nCHECK_EQ(n,  10, /* the prefix */ "10 long");\n':
        fails += 1
        print("FAIL permitted difference: %r" % got)
    for label, text in (("not found", "x = 8;\n"),
                        ("found twice", 'CHECK_EQ(n, 8, "8 long"); CHECK_EQ(n, 8, "8 long");\n')):
        extra += 1
        try:
            transform("t.c", "d/t.c", text, rmap, paths, [], {}, pd.for_file("d/t.c"))
            fails += 1
            print("FAIL permitted difference %s: not refused" % label)
        except Refused:
            pass
    for label, entry in (("different token counts", {"source": "a(8)", "arrived": "a(8, 1)"}),
                         ("no change", {"source": "a(8)", "arrived": "a( 8 )"}),
                         ("a kind changed", {"source": "a(8)", "arrived": "a(b)"}),
                         ("no reason", {"source": "a(8)", "arrived": "a(9)", "reason": " "})):
        extra += 1
        e = {"file": "d/t.c", "count": 1, "reason": "r"}
        e.update(entry)
        try:
            arrival_map.PermittedDifferences(data={"entries": [e]})
            fails += 1
            print("FAIL permitted difference with %s: accepted" % label)
        except ValueError:
            pass
    extra += 1
    if describe({"permitted difference 2": 3}, None) != \
            "permitted differences (permitted-differences.json): 2 x3; line endings LF to CRLF":
        fails += 1
        print("FAIL describe: %r" % describe({"permitted difference 2": 3}, None))
    got = transform("t.cmd", "t.cmd", 'rem ..\\src\\x.c\ncall :run t "t.c ..\\src\\x.c"\ncall :run u "u.c"\n',
                    rmap, paths, [re.compile(r"^call :run u ")], {})
    if got != 'rem ..\\src\\x.c\ncall :run t "t.c ..\\x.c"\n':
        fails += 1
        print("FAIL text: %r" % got)
    # A plan's comment syntax: in a makefile, # lines are left as they are
    # and the path rules reach only the other lines.
    extra += 1
    got = transform("makefile", "d/makefile", "# ..\\src\\x.c\nx.obj : ..\\src\\x.c\n",
                    rmap, paths, [], {}, None, None, "make")
    if got != "# ..\\src\\x.c\nx.obj : ..\\x.c\n":
        fails += 1
        print("FAIL comment syntax: %r" % got)
    # PowerShell: a # line inside a multi-line string is code, so the path
    # rules reach it; a construct left open refuses the file.
    extra += 1
    got = transform("t.ps1", "d/t.ps1", "# ..\\src\\a\n$s = 'x\n# ..\\src\\b\n'\n",
                    rmap, paths, [], {}, None, None, "powershell")
    if got != "# ..\\src\\a\n$s = 'x\n# ..\\b\n'\n":
        fails += 1
        print("FAIL a # line inside a PowerShell string: %r" % got)
    for label, text, syn in (("an unterminated <#", "x\n<# open\n", "powershell"),
                             ("an unterminated string", "$a = 'open\n", "powershell"),
                             ("an unclosed define", "define X\n# y\n", "make"),
                             ("an unclosed COMMENT block", "COMMENT ~\n; y\n", "asm")):
        extra += 1
        try:
            transform("t.x", "d/t.x", text, rmap, paths, [], {}, None, None, syn)
            fails += 1
            print("FAIL %s: not refused" % label)
        except Refused:
            pass
    # A script's permitted difference: the whole line, after the path rules;
    # a comment line that reads the same is not reached.
    extra += 1
    lpd = arrival_map.PermittedDifferences(data={"entries": [
        {"file": "d/t.cmd", "source": "echo see ..\\x.c", "arrived": "echo see x.c",
         "count": 1, "reason": "r"}]})
    try:
        got = transform("t.cmd", "d/t.cmd", "rem echo see ..\\src\\x.c\necho see ..\\src\\x.c\n",
                        rmap, paths, [], {}, lpd.for_file("d/t.cmd"))
    except Refused as e:
        got = str(e)
    if got != "rem echo see ..\\src\\x.c\necho see x.c\n":
        fails += 1
        print("FAIL script permitted difference: %r" % got)
    extra += 1
    try:
        transform("t.cmd", "d/t.cmd", "echo other\n", rmap, paths, [], {}, lpd.for_file("d/t.cmd"))
        fails += 1
        print("FAIL script permitted difference not found: not refused")
    except Refused:
        pass
    # A region: the source's lines replaced before the map, a deletion
    # included; lines whose SHA-1 is not the one recorded refuse the file.
    rsrc = 'int a; /* why */\nint b;\nint c;\nx("XhciLogVerbosity");\n'
    rpd = arrival_map.PermittedDifferences(data={"regions": [
        {"file": "d/t.c", "kind": "code", "lines": [2, 3],
         "source_sha1": arrival_map.sha1_text("int b;\nint c;"), "arrived": "",
         "reason": "r"},
        {"file": "d/t.c", "kind": "code", "lines": [4, 4],
         "source_sha1": arrival_map.sha1_text('x("XhciLogVerbosity");'),
         "arrived": 'y("XhciLogVerbosity");', "reason": "r"}]})
    extra += 1
    counts = {}
    try:
        got = transform("t.c", "d/t.c", rsrc, rmap, paths, [], counts, [],
                        rpd.regions_for("d/t.c"))
    except Refused as e:
        got = str(e)
    if got != 'int a; /* why */\ny("RdcUsbLogVerbosity");\n' or \
            counts.get("permitted regions") != 2:
        fails += 1
        print("FAIL permitted region: %r %r" % (got, counts))
    extra += 1
    try:
        transform("t.c", "d/t.c", rsrc.replace("int c;", "int cc;"), rmap, paths, [], {},
                  [], rpd.regions_for("d/t.c"))
        fails += 1
        print("FAIL permitted region on lines that changed: not refused")
    except Refused:
        pass
    extra += 1
    if "permitted code regions (permitted-differences.json): 2" not in \
            describe({"permitted regions": 2}, None):
        fails += 1
        print("FAIL describe of regions: %r" % describe({"permitted regions": 2}, None))
    for label, reg in (("a script", {"file": "d/t.cmd"}),
                       ("a comment kind", {"kind": "comment"}),
                       ("no SHA-1", {"source_sha1": "x"}),
                       ("lines backwards", {"lines": [3, 2]}),
                       ("no reason", {"reason": " "}),
                       ("no arrived", {"arrived": None})):
        extra += 1
        r = {"file": "d/t.c", "kind": "code", "lines": [2, 3],
             "source_sha1": "0" * 40, "arrived": "", "reason": "r"}
        r.update(reg)
        try:
            arrival_map.PermittedDifferences(data={"regions": [r]})
            fails += 1
            print("FAIL permitted region with %s: accepted" % label)
        except ValueError:
            pass
    extra += 1
    try:
        arrival_map.PermittedDifferences(data={"regions": [
            {"file": "d/t.c", "kind": "code", "lines": [2, 3], "source_sha1": "0" * 40,
             "arrived": "", "reason": "r"},
            {"file": "d/t.c", "kind": "code", "lines": [3, 4], "source_sha1": "0" * 40,
             "arrived": "", "reason": "r"}]})
        fails += 1
        print("FAIL overlapping permitted regions: accepted")
    except ValueError:
        pass
    try:
        check_bytes("x", b"ab\x80")
        fails += 1
        print("FAIL: a byte 0x80 was not refused")
    except Refused:
        pass
    print("apply_renames self-test: %d checks, %d failures" % (len(cases) + 2 + extra, fails))
    return 1 if fails else 0


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--self-test", action="store_true", required=True)
    ap.parse_args()
    sys.exit(self_test())
