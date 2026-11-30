#!/usr/bin/env python3
"""check-suite-coverage.py - every unit under src/ is exercised by a host suite.

AGENTS.md, "New logic comes with host tests in tests/": this check holds
every .c file under src/ to that promise. A unit is exercised when a host
suite names it in its source list (it is linked into the suite) or a suite's
test source includes it (it is compiled into the suite). A unit no suite
exercises is listed in scripts/rules/untested-units.txt with the reason it
has none; an entry there that is no longer needed is a fault too, so the
list cannot hide a suite that has since landed.

The suites are the two scripts that build and run the host tests:
scripts/test-usb.ps1 and tests/xhci98/run-host-tests.cmd. Each is read with
its comments removed - a '#' line comment and a PowerShell '<# ... #>'
block comment - so a unit a comment names is not exercised, and the quoted
paths of its source lists are taken. Two forms the scripts build their
lists with are expanded:

  - the ForEach-Object lists "src\\xhci\\$_.c" and "src\\usb4\\$_.c", from
    the quoted stems of the list just before them;
  - the connection manager's table, whose "cm\\name.c" and "net\\name.c"
    values the script prefixes with src\\usb4\\.

The #include directives of the test sources the two scripts register are
read with comments removed, and a bare file name is resolved to the one
unit that has it. A quoted path, relative or bare, is resolved the same way.
A test file another registered test file includes is read too; a test file
no runner registers is not, so removing a suite's registration uncovers the
units it alone exercised even while its test file stays on disk.

    python scripts/check-suite-coverage.py [--root DIR]
    python scripts/check-suite-coverage.py --self-test

Exit 0 when every unit is exercised or exempt; 1 otherwise. Python 3,
standard library only.
"""

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SUITES = (("scripts/test-usb.ps1", "ps"), ("tests/xhci98/run-host-tests.cmd", "cmd"))
EXEMPTS = "scripts/rules/untested-units.txt"
INCLUDE_DIRS = ("tests/host", "tests/xhci98")
SRC_TAIL = re.compile(r"(?:^|/)src/(.+\.c)$")
CM_PATH = re.compile(r"^(?:cm|net)/[A-Za-z0-9_]+\.c$")
TEMPLATE = re.compile(r'@\(((?:\s*"[^"\n]*"\s*,?)+)\s*\|\s*ForEach-Object\s*\{\s*"src\\([A-Za-z0-9_]+)\\\$_\.c"\s*\}\s*\)')
DEFINE = re.compile(r'#\s*define\s+([A-Za-z_][A-Za-z0-9_]*)\s+"([^"\r\n]+)"')
INCLUDE = re.compile(r'#\s*include\s+(?:"([^"\r\n]+)"|([A-Za-z_][A-Za-z0-9_]*))')


def read_text(path):
    with open(path, "rb") as f:
        return f.read().decode("latin-1").replace("\r\n", "\n")


TOKEN_ENDS = " \t\n\r(){}[];,|&=\"'"


def token_start(text, i):
    """True when i begins a PowerShell token: the text's start, or after a
    character that ends the one before. A '#' or '<#' inside a token, as in
    a path, is not a comment (Windows PowerShell keeps 'hi#there' whole)."""
    return i == 0 or text[i - 1] in TOKEN_ENDS


PS_CACHE = {}
PS_MODE = "auto"   # "auto" (parser when PowerShell is found), "scanner", "parser"

PS_HELPER = (
    '$ErrorActionPreference = "Stop"\r\n'
    'try {\r\n'
    '$e = $null; $t = $null\r\n'
    '[void][System.Management.Automation.Language.Parser]::ParseFile($args[0], [ref]$t, [ref]$e)\r\n'
    'if ($null -eq $t -or $null -eq $e) { throw "the parser gave no answer" }\r\n'
    'if ($e.Count -gt 0) { Write-Output ("error: " + $e[0].Message); exit 3 }\r\n'
    'foreach ($k in $t) { if ($k.Kind -eq "Comment" -or $k.Kind -eq "HereStringLiteral" -or $k.Kind -eq "HereStringExpandable") { Write-Output ("{0} {1}" -f $k.Extent.StartOffset, $k.Extent.EndOffset) } }\r\n'
    'Write-Output "done"\r\n'
    '} catch { Write-Output ("error: " + $_.Exception.Message); exit 3 }\r\n')


def find_powershell():
    for name in ("powershell", "powershell.exe", "pwsh", "pwsh.exe"):
        found = shutil.which(name)
        if found:
            return found
    return None


def ps_kept_parser(text):
    """The script's text with the comments PowerShell's own parser finds
    blanked (each character but a newline becomes a space). Raises
    ValueError when the script does not parse or PowerShell cannot be run."""
    ps = find_powershell()
    if ps is None:
        raise ValueError("PowerShell is not on PATH")
    d = tempfile.mkdtemp(prefix="rdcu-pskept-")
    try:
        helper = os.path.join(d, "comments.ps1")
        target = os.path.join(d, "target.ps1")
        with open(helper, "wb") as f:
            f.write(PS_HELPER.encode("ascii"))
        with open(target, "wb") as f:
            f.write(text.replace("\n", "\r\n").encode("latin-1"))
        r = subprocess.run([ps, "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", helper, target],
                           stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=120)
    finally:
        shutil.rmtree(d, ignore_errors=True)
    out = r.stdout.decode("latin-1")
    if r.returncode != 0:
        raise ValueError("PowerShell could not read the script: " + (out + r.stderr.decode("latin-1")).strip()[:300])
    # The helper ends with a line "done": an answer without it is no answer
    # (a parser that failed quietly must not leave every comment in place).
    if "done" not in [ln.strip() for ln in out.split("\n")]:
        raise ValueError("PowerShell gave no answer for the suite script: " + (out + r.stderr.decode("latin-1")).strip()[:300])
    # Offsets are in the CRLF text; map them to the LF text.
    crlf = text.replace("\n", "\r\n")
    chars = list(text)
    # position in crlf -> position in text
    back, j = [], 0
    for i, c in enumerate(text):
        back.append(i)
        if c == "\n":
            back.append(i)
    for line in out.split("\n"):
        parts = line.split()
        if len(parts) != 2 or not (parts[0].isdigit() and parts[1].isdigit()):
            continue
        a, b = int(parts[0]), int(parts[1])
        for k in range(a, min(b, len(crlf))):
            i = back[k]
            if chars[i] != "\n":
                chars[i] = " "
    return "".join(chars)


def ps_kept(text):
    """The PowerShell script's text with its comments removed. PowerShell's
    own parser is asked where the comments are when PowerShell is on PATH, and a
    script it rejects, or a PowerShell that cannot be run, is an error of the
    check (ValueError), never a fallback; the scanner below, which the self-test
    holds to the parser's answer on this repository's script, is used only
    when PowerShell is not on PATH."""
    if PS_MODE != "scanner" and (PS_MODE == "parser" or find_powershell()):
        if text not in PS_CACHE:
            try:
                PS_CACHE[text] = ps_kept_parser(text)
            except (OSError, subprocess.SubprocessError) as ex:
                raise ValueError("PowerShell could not be run to read the suite script: %s" % ex)
        return PS_CACHE[text]
    return ps_kept_scanner(text)


def ps_kept_scanner(text):
    """The PowerShell script's text with its comments removed: a '<# ... #>'
    block comment, which the first '#>' ends as Windows PowerShell does,
    and a '#' that starts a token through the end of its line, whole line
    included when that '#' is the line's first non-space character. Quoted
    strings, here-strings and a '#' inside a token are kept as they are, so
    a quoted '<#' does not hide the script and a path containing '#' is
    still a path. A removed comment keeps its newlines."""
    out = []
    i, n = 0, len(text)
    quote = None       # the quote of the string being read
    here = None        # the quote of the here-string being read
    in_block = False
    line_start = True
    while i < n:
        c = text[i]
        if in_block:
            if text.startswith("#>", i):
                in_block = False
                line_start = False
                i += 2
                continue
            if c == "\n":
                out.append(c)
                line_start = True
            else:
                line_start = False
            i += 1
            continue
        if here:
            # A here-string is text, not a source list: removed whole.
            if line_start and text.startswith(here + "@", i):
                here = None
                line_start = False
                i += 2
                continue
            if c == "\n":
                out.append(c)
            line_start = c == "\n"
            i += 1
            continue
        if quote:
            out.append(c)
            if c == "`" and quote == '"' and i + 1 < n:
                out.append(text[i + 1])
                line_start = False
                i += 2
                continue
            if c == quote:
                if i + 1 < n and text[i + 1] == quote:
                    out.append(quote)
                    line_start = False
                    i += 2
                    continue
                quote = None
            line_start = c == "\n"
            i += 1
            continue
        if text.startswith("<#", i) and token_start(text, i):
            in_block = True
            line_start = False
            i += 2
            continue
        if c == "#" and token_start(text, i):
            j = text.find("\n", i)
            if j < 0:
                break
            out.append("\n")
            line_start = True
            i = j + 1
            continue
        if c == "@" and i + 2 < n and text[i + 1] in "'\"" and text[i + 2] == "\n":
            here = text[i + 1]
            out.append("\n")
            line_start = True
            i += 3
            continue
        if c == "`" and i + 1 < n:
            # An escape outside a string keeps the character it escapes.
            out.append(c)
            out.append(text[i + 1])
            line_start = False
            i += 2
            continue
        if c == "'" or c == '"':
            quote = c
        out.append(c)
        line_start = c == "\n"
        i += 1
    return "".join(out)


CMD_REM = re.compile(r"(?:@\s*)*rem(?![A-Za-z0-9_])", re.IGNORECASE)
CMD_LABEL_REM = re.compile(r"(?:@\s*)*::")


def cmd_comment_start(line):
    """The index where a comment begins in a batch line, or -1. 'rem' (any
    case, any '@' before it, then anything but a letter, digit or underscore,
    so 'rem.' and 'rem/' count as cmd.exe reads them) starts a comment where
    a command starts: the line's first non-blank character and after an
    unquoted '&', '&&', '|', '||' or '('; '::' only at the line's start. A
    comment runs to the end of the line. A '^' escapes the next character and a
    double quote hides the separators inside it."""
    n = len(line)
    i = 0
    starts = [0]
    quote = False
    while i < n:
        c = line[i]
        if c == "^" and not quote:
            i += 2
            continue
        if c == '"':
            quote = not quote
        elif not quote and c in "&|(":
            starts.append(i + 1)
        i += 1
    for s in starts:
        rest = line[s:].lstrip(" \t")
        at = n - len(rest)
        if CMD_REM.match(rest):
            return at
        if s == 0 and CMD_LABEL_REM.match(rest):
            return at
    return -1


def cmd_kept(text):
    """The batch file's text with its comments removed (see
    cmd_comment_start); a removed comment keeps its line."""
    out = []
    for line in text.split("\n"):
        k = cmd_comment_start(line)
        out.append(line if k < 0 else line[:k])
    return "\n".join(out)


def unit_path(token):
    """The unit a quoted token names, when it names one. A token with a
    variable in it is not a path the scripts can resolve here."""
    if "$" in token or "%" in token or "`" in token:
        return None
    p = token.replace("\\", "/")
    m = SRC_TAIL.search(p)
    return "src/" + m.group(1) if m else None


def quoted(text):
    return re.findall(r'"([^"\r\n]*)"', text)


def ps_sources(text):
    """unit -> the suite script, for scripts/test-usb.ps1."""
    kept = ps_kept(text)
    out = {}
    for q in quoted(kept):
        for tok in q.split():
            u = unit_path(tok)
            if u:
                out.setdefault(u, "scripts/test-usb.ps1")
            elif CM_PATH.match(tok.replace("\\", "/")):
                # $cmSuites' "cm\name.c" and "net\name.c", which the loop
                # below the table prefixes with src\usb4\.
                out.setdefault("src/usb4/" + tok.replace("\\", "/").rsplit("/", 1)[-1],
                               "scripts/test-usb.ps1")
    for m in TEMPLATE.finditer(kept):
        folder = m.group(2)
        for stem in re.findall(r'"([^"]*)"', m.group(1)):
            if re.match(r"^[A-Za-z0-9_]+$", stem):
                out.setdefault("src/%s/%s.c" % (folder, stem), "scripts/test-usb.ps1")
    return out


def cmd_sources(text):
    """unit -> the suite script, for tests/xhci98/run-host-tests.cmd."""
    out = {}
    for q in quoted(cmd_kept(text)):
        for tok in q.split():
            u = unit_path(tok)
            if u:
                out.setdefault(u, "tests/xhci98/run-host-tests.cmd")
    return out


def table_keys(text, name):
    """The keys of the hashtable $name builds, in scripts/test-usb.ps1."""
    m = re.search(r"\$" + name + r"\s*=\s*(?:\[ordered\])?@\{", text)
    if not m:
        return set()
    depth, i = 0, text.find("{", m.end() - 1)
    j = i
    while j < len(text):
        if text[j] == "{":
            depth += 1
        elif text[j] == "}":
            depth -= 1
            if depth == 0:
                break
        j += 1
    return set(re.findall(r'"([A-Za-z0-9_]+)"\s*=', text[i:j]))


FOREACH = re.compile(r"foreach\s*\(\s*\$(\w+)\s+in\s+(@\([^)]*\)|\$[\w.]+)\s*\)")


def block_body(text, start):
    """The text of the braced block that opens after start, or None."""
    i = text.find("{", start)
    if i < 0:
        return None
    depth, j = 0, i
    while j < len(text):
        if text[j] == "{":
            depth += 1
        elif text[j] == "}":
            depth -= 1
            if depth == 0:
                return text[i + 1:j]
        j += 1
    return None


def ps_loop_names(spec, text):
    """The names a foreach header iterates, or [] when the script computes
    them (a loop that adds no test source)."""
    spec = spec.strip()
    if spec.startswith("@"):
        return re.findall(r'"([A-Za-z0-9_]+)"', spec)
    m = re.match(r"\$(xcoreSuites|cmSuites)\.Keys$", spec)
    if m:
        return sorted(table_keys(text, m.group(1)))
    if spec == "$vxdTests":
        m = re.search(r"\$vxdTests\s*=\s*@\(([^)]*)\)", text)
        return re.findall(r'"([A-Za-z0-9_]+)"', m.group(1)) if m else []
    return []


def ps_tests(text):
    r"""The test sources scripts/test-usb.ps1 registers: a quoted path under
    tests/, and the "tests\host\$t.c" and "tests\xhci98\$t.c" forms of its
    loops, each expanded with the names the loop iterates (the connection
    manager's loop builds "tests\xhci98\<name>.c", _rel suites included)."""
    kept = ps_kept(text)
    out = set()
    for q in quoted(kept):
        for tok in q.split():
            p = tok.replace("\\", "/")
            m = re.search(r"(?:^|/)tests/(.+\.c)$", p)
            if m and "$" not in p:
                out.add("tests/" + m.group(1))
    for m in FOREACH.finditer(kept):
        var = m.group(1)
        names = ps_loop_names(m.group(2), kept)
        body = block_body(kept, m.end())
        if not names or body is None:
            continue
        tm = re.search(r'"tests\\(host|xhci98)\\\$' + var + r'\.c"', body)
        if tm:
            for n in names:
                out.add("tests/%s/%s.c" % (tm.group(1), n))
        rel = re.search(r'"tests\\xhci98\\"\s*\+\s*\(\$' + var + r"\s+-replace\s+'_rel\$'", body)
        if rel:
            for n in names:
                out.add("tests/xhci98/%s.c" % (n[:-4] if n.endswith("_rel") else n))
    return out


def cmd_tests(text):
    """The test sources tests/xhci98/run-host-tests.cmd registers: the .c
    files of its call :run source lists that are not under src/, relative
    to the runner's own folder."""
    out = set()
    for q in quoted(cmd_kept(text)):
        for tok in q.split():
            p = tok.replace("\\", "/")
            if "$" in p or "%" in p or not p.endswith(".c"):
                continue
            if p.startswith("src/") or "/src/" in p:
                continue
            out.add(os.path.normpath("tests/xhci98/" + p).replace(os.sep, "/"))
    return out


def c_without_comments(text):
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    return re.sub(r"//[^\n]*", " ", text)


def unit_from_include(name, by_base):
    """The unit an included name resolves to: a path with src/ in it, or a
    bare .c name (no folder) that one unit has."""
    p = name.replace("\\", "/")
    m = SRC_TAIL.search(p)
    if m:
        return "src/" + m.group(1)
    base = p.rsplit("/", 1)[-1]
    if "/" not in p and base.endswith(".c"):
        hits = by_base.get(base, [])
        if len(hits) == 1:
            return hits[0]
    return None


def test_file_from_include(holder, name, root):
    """The test-side file a #include names, when it is under tests/host or
    tests/xhci98: relative to the including file, else by bare name in
    those folders."""
    p = name.replace("\\", "/")
    cands = []
    if p.startswith("tests/"):
        cands.append(os.path.normpath(p).replace(os.sep, "/"))
    else:
        cands.append(os.path.normpath(os.path.join(os.path.dirname(holder), p)).replace(os.sep, "/"))
        if "/" not in p:
            cands.extend(sub + "/" + p for sub in INCLUDE_DIRS)
    for c in cands:
        if not any(c.startswith(sub + "/") for sub in INCLUDE_DIRS):
            continue
        if os.path.isfile(os.path.join(root, *c.split("/"))):
            return c
    return None


def included_sources(root, by_base, sources):
    """unit -> "included by tests/...", for the test sources the runners
    register and the test files those include. A macro defined in the same
    file as a quoted path is followed through #include NAME."""
    out = {}
    seen = set()
    queue = sorted(sources)
    while queue:
        rel = queue.pop(0)
        if rel in seen:
            continue
        seen.add(rel)
        full = os.path.join(root, *rel.split("/"))
        if not os.path.isfile(full):
            continue
        text = c_without_comments(read_text(full))
        macros = dict(DEFINE.findall(text))
        for m in INCLUDE.finditer(text):
            name = m.group(1) or macros.get(m.group(2))
            if not name:
                continue
            # A file next to the including one is the one the compiler takes
            # first: a test helper that shares a unit's name hides the unit.
            near = os.path.normpath(os.path.join(os.path.dirname(rel), name.replace("\\", "/"))).replace(os.sep, "/")
            if os.path.isfile(os.path.join(root, *near.split("/"))):
                if near.startswith("src/"):
                    out.setdefault(near, "included by " + rel)
                elif any(near.startswith(sub + "/") for sub in INCLUDE_DIRS):
                    queue.append(near)
                continue
            u = unit_from_include(name, by_base)
            if u:
                out.setdefault(u, "included by " + rel)
                continue
            t = test_file_from_include(rel, name, root)
            if t:
                queue.append(t)
    return out


def read_exemptions(path):
    """(line, unit, reason) entries and the faults of their form."""
    entries, faults = [], []
    if not os.path.exists(path):
        return entries, faults
    for n, raw in enumerate(read_text(path).split("\n"), 1):
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        if "|" not in line:
            faults.append('%s line %d: not "path | reason"' % (EXEMPTS, n))
            continue
        unit, reason = [p.strip() for p in line.split("|", 1)]
        if not reason:
            faults.append("%s line %d: %s has no reason" % (EXEMPTS, n, unit))
            continue
        entries.append((n, unit, reason))
    return entries, faults


def scan(root):
    """(units, covered, exempt, faults): every .c under src/, a dict of the
    ones a suite exercises and how, a dict of the exempt ones with their
    reasons, and the faults."""
    faults = []
    src = os.path.join(root, "src")
    if not os.path.isdir(src):
        return [], {}, {}, ["src: not a folder"]
    units = []
    by_base = {}
    for dirpath, dirs, files in os.walk(src):
        dirs.sort()
        for f in sorted(files):
            if f.endswith(".c"):
                u = "src/" + os.path.relpath(os.path.join(dirpath, f), src).replace(os.sep, "/")
                units.append(u)
                by_base.setdefault(f, []).append(u)
    units.sort()

    covered = {}
    tests = set()
    for rel, kind in SUITES:
        path = os.path.join(root, *rel.split("/"))
        if not os.path.isfile(path):
            faults.append("%s: the suite script is missing" % rel)
            continue
        text = read_text(path)
        if kind == "ps":
            got = ps_sources(text)
            tests |= ps_tests(text)
        else:
            got = cmd_sources(text)
            tests |= cmd_tests(text)
        for u, ev in got.items():
            covered.setdefault(u, ev)
    for u, ev in included_sources(root, by_base, tests).items():
        covered.setdefault(u, ev)

    entries, form = read_exemptions(os.path.join(root, *EXEMPTS.split("/")))
    faults.extend(form)
    exempt = {}
    known = set(units)
    for n, u, reason in entries:
        if u not in known:
            faults.append("%s line %d: %s is not a .c file under src/" % (EXEMPTS, n, u))
        elif u in exempt:
            faults.append("%s line %d: %s is listed twice" % (EXEMPTS, n, u))
        else:
            exempt[u] = reason

    for u in units:
        if u not in covered and u not in exempt:
            faults.append("%s: no host suite names it in its source list or includes it; add it to a suite, or to %s with its reason" % (u, EXEMPTS))
    for u in sorted(exempt):
        if u in covered:
            faults.append("%s: %s is exercised (%s); remove the entry" % (EXEMPTS, u, covered[u]))
    return units, covered, exempt, faults


def run(root):
    try:
        units, covered, exempt, faults = scan(root)
    except (OSError, ValueError) as ex:
        print("ERROR: suite coverage: %s" % ex)
        return 1
    if faults:
        print("ERROR: suite coverage: %d fault(s):" % len(faults))
        for f in faults:
            print("  " + f)
        return 1
    print("OK: suite coverage: %d units under src/, each named by a host suite, included by one, or listed in %s (%d exempt)"
          % (len(units), EXEMPTS, len(exempt)))
    return 0


def self_test():
    """The planted cases: a unit no suite names is caught, an exempt unit
    passes, a mention in a comment line does not count; and the ways a
    suite exercises a unit, the ways an entry is refused."""
    failures = []
    base = tempfile.mkdtemp(prefix="rdcu-suitecoverage-")

    def tree(files):
        d = tempfile.mkdtemp(dir=base)
        for rel, text in files.items():
            p = os.path.join(d, *rel.split("/"))
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, "wb") as f:
                f.write(text.replace("\n", "\r\n").encode("ascii"))
        return d

    ps = "\n".join(["# the host tests",
                    '$Tests["suite"] = @("tests\\host\\suite.c", "src\\common\\kept.c")'])
    cmd = "\n".join(["@echo off", "rem the host suites",
                     'call :run suite "suite.c ..\\..\\src\\common\\kept.c"'])
    seed = {
        "scripts/test-usb.ps1": ps,
        "tests/xhci98/run-host-tests.cmd": cmd,
        "src/common/kept.c": "int kept;\n",
        "tests/host/suite.c": "int main(void) { return 0; }\n",
    }

    def case(what, files, want, text=None):
        d = tree(files)
        _, _, _, faults = scan(d)
        ok = len(faults) == want and (text is None or any(text in f for f in faults))
        if not ok:
            failures.append("%s: %d fault(s) %s, %d expected%s"
                            % (what, len(faults), faults, want,
                               "" if text is None else " with %r" % text))

    missing = dict(seed)
    missing["src/common/orphan.c"] = "int orphan;\n"
    case("a missing unit caught", missing, 1, "src/common/orphan.c")
    exempt = dict(missing)
    exempt[EXEMPTS] = "src/common/orphan.c | its suite has not landed\n"
    case("an exempt unit passed", exempt, 0)
    commented = dict(missing)
    commented["scripts/test-usb.ps1"] = ps + '\n# $Tests["old"] = @("src\\common\\orphan.c")\n'
    commented["tests/xhci98/run-host-tests.cmd"] = cmd + '\nrem call :run old "..\\..\\src\\common\\orphan.c"\n'
    case("a comment-only mention not counted", commented, 1, "src/common/orphan.c")

    included = dict(missing)
    included["tests/host/suite.c"] = '#include "../../src/common/orphan.c"\nint main(void) { return 0; }\n'
    case("a unit a suite includes passed", included, 0)
    macro = dict(missing)
    macro["tests/host/suite.c"] = ('#define ORPHAN_C "../../src/common/orphan.c"\n#include ORPHAN_C\n'
                                   'int main(void) { return 0; }\n')
    case("a unit a suite includes through a macro passed", macro, 0)
    in_comment = dict(missing)
    in_comment["tests/host/suite.c"] = ('/* #include "../../src/common/orphan.c" */\n'
                                        'int main(void) { return 0; }\n')
    case("an include only in a test's comment not counted", in_comment, 1, "src/common/orphan.c")
    # A test file the runners do not register is not read: removing a
    # registration while its file stays on disk must uncover the unit that
    # file alone included.
    reg = dict(missing)
    reg["tests/host/inc.c"] = '#include "../../src/common/orphan.c"\nint main(void) { return 0; }\n'
    reg["scripts/test-usb.ps1"] = ps + '\n$Tests["inc"] = @("tests\\host\\inc.c")\n'
    case("a unit a registered suite includes passed", reg, 0)
    unreg = dict(reg)
    unreg["scripts/test-usb.ps1"] = ps
    case("a unit only an unregistered suite includes caught", unreg, 1, "src/common/orphan.c")
    # The same removal written as a PowerShell block comment registers
    # nothing either, so the unit its test file alone included is uncovered.
    blocked = dict(reg)
    blocked["scripts/test-usb.ps1"] = (ps + '\n<#\n$Tests["inc"] = @("tests\\host\\inc.c")\n#>\n')
    case("a block-commented registration not counted", blocked, 1, "src/common/orphan.c")
    # A '<#' inside a quoted string opens no block comment.
    quoted_marker = dict(reg)
    quoted_marker["scripts/test-usb.ps1"] = ('Write-Output "<# not a comment"\n' + ps
                                             + '\n$Tests["inc"] = @("tests\\host\\inc.c")\n')
    case("a '<#' inside a quoted string not a comment", quoted_marker, 0)
    chained = dict(missing)
    chained["tests/host/inc.c"] = '#include "inc2.c"\nint main(void) { return 0; }\n'
    chained["tests/host/inc2.c"] = '#include "../../src/common/orphan.c"\n'
    chained["scripts/test-usb.ps1"] = ps + '\n$Tests["inc"] = @("tests\\host\\inc.c")\n'
    case("a unit a suite includes through another test file passed", chained, 0)
    cmdreg = dict(missing)
    cmdreg["tests/xhci98/inc.c"] = '#include "../../src/common/orphan.c"\nint main(void) { return 0; }\n'
    cmdreg["tests/xhci98/run-host-tests.cmd"] = cmd + '\ncall :run inc "inc.c"\n'
    case("a unit a registered command suite includes passed", cmdreg, 0)
    cmdunreg = dict(cmdreg)
    cmdunreg["tests/xhci98/run-host-tests.cmd"] = cmd
    case("a command suite's removal caught", cmdunreg, 1, "src/common/orphan.c")
    templated = dict(seed)
    templated["scripts/test-usb.ps1"] = ps + '\n$Tests["hub"] = @("units_a", "units_b" | ForEach-Object { "src\\common\\$_.c" })\n'
    templated["src/common/units_a.c"] = "int a;\n"
    templated["src/common/units_b.c"] = "int b;\n"
    case("a templated source list expanded", templated, 0)
    table = dict(seed)
    table["scripts/test-usb.ps1"] = ps + '\n$cmSuites = @{ "s" = @("cm\\cm_x.c") }\n'
    table["src/usb4/cm_x.c"] = "int x;\n"
    case("a connection manager table row expanded", table, 0)

    stale = dict(seed)
    stale[EXEMPTS] = "src/common/kept.c | no longer needed\n"
    case("an entry for an exercised unit refused", stale, 1, "is exercised")
    unknown = dict(seed)
    unknown[EXEMPTS] = "src/common/nothere.c | no such unit\n"
    case("an entry for no unit refused", unknown, 1, "not a .c file")
    no_reason = dict(missing)
    no_reason[EXEMPTS] = "src/common/orphan.c |\n"
    case("an entry with no reason refused", no_reason, 2, "has no reason")

    # A batch comment may carry an '@' before the 'rem', and 'rem.' or
    # 'rem/' is one too: a registration written so registers nothing.
    for what, remark in (("@rem", "@rem "), ("REM with a dot", "REM."), ("@:: ", "@:: "),
                         ("an indented @ rem", "  @ rem ")):
        off = dict(cmdreg)
        off["tests/xhci98/run-host-tests.cmd"] = cmd + "\n" + remark + 'call :run inc "inc.c"\n'
        case("a command registration after " + what + " not counted", off, 1, "src/common/orphan.c")
    for what, line in (("after an ampersand", 'echo skipped & rem call :run inc "inc.c"'),
                       ("after a double ampersand", 'echo skipped && REM call :run inc "inc.c"'),
                       ("after a pipe", 'echo skipped | rem call :run inc "inc.c"'),
                       ("in a parenthesized block", '(rem call :run inc "inc.c")'),
                       ("after an if", 'if exist x.txt ( @rem call :run inc "inc.c" )')):
        off = dict(cmdreg)
        off["tests/xhci98/run-host-tests.cmd"] = cmd + "\n" + line + "\n"
        case("a command registration " + what + " in a rem not counted", off, 1, "src/common/orphan.c")
    keep = dict(cmdreg)
    keep["tests/xhci98/run-host-tests.cmd"] = cmd + '\necho "a & rem b" & call :run inc "inc.c"\n'
    case("a separator inside quotes hides no registration", keep, 0)
    word = dict(cmdreg)
    word["tests/xhci98/run-host-tests.cmd"] = cmd + '\nremove call :run inc "inc.c"\n'
    case("a line that only starts with the letters rem is not a comment", word, 0)

    # An include finds the file next to the including one first, and a
    # folder that is not there gives no unit.
    shadow = dict(missing)
    shadow["tests/host/orphan.c"] = "int helper;\n"
    shadow["tests/host/suite.c"] = '#include "orphan.c"\nint main(void) { return 0; }\n'
    case("a test helper that shares a unit's name hides the unit", shadow, 1, "src/common/orphan.c")
    nodir = dict(missing)
    nodir["tests/host/suite.c"] = '#include "nodir/orphan.c"\nint main(void) { return 0; }\n'
    case("an include through a folder that is not there gives no unit", nodir, 1, "src/common/orphan.c")
    # A here-string is text, not a source list.
    heredoc = dict(missing)
    heredoc["scripts/test-usb.ps1"] = ps + "\n$old = @'\n$Tests[\"old\"] = @(\"src\\common\\orphan.c\")\n'@\n"
    case("a here-string's text is not a source list", heredoc, 1, "src/common/orphan.c")
    # A script PowerShell rejects is an error, not something to read anyway.
    if find_powershell():
        broken = dict(seed)
        broken["scripts/test-usb.ps1"] = ps + "\n<# never closed\n"
        d = tree(broken)
        try:
            scan(d)
            failures.append("a script PowerShell rejects was read anyway")
        except ValueError:
            pass

    # A helper that fails quietly (exit 0, no answer) is an error too.
    if find_powershell():
        saved = globals()["PS_HELPER"]
        globals()["PS_HELPER"] = '[void]$null\r\n'
        try:
            ps_kept_parser(ps)
            failures.append("a parser helper that gave no answer was believed")
        except ValueError:
            pass
        finally:
            globals()["PS_HELPER"] = saved

    # The scanner stands in for PowerShell's parser where PowerShell is not
    # there: where it is, both must read this tree's script the same way,
    # and every comment sample above the same way, or the scanner is wrong.
    if find_powershell():
        real = os.path.join(os.path.dirname(HERE), "scripts", "test-usb.ps1")
        samples = [ps, blocked["scripts/test-usb.ps1"], quoted_marker["scripts/test-usb.ps1"],
                   'Write-Output hi#there # c\n<# a <# b #> c #> $x = "src\\common\\kept.c"\n']
        if os.path.isfile(real):
            samples.append(read_text(real))
        for n, sample in enumerate(samples):
            sample = sample.replace("\r\n", "\n")
            try:
                a = ps_kept_parser(sample)
            except ValueError as ex:
                failures.append("sample %d: the parser could not read it: %s" % (n, ex))
                continue
            b = ps_kept_scanner(sample)
            if (quoted(a) != quoted(b)
                    or [ln.strip() for ln in a.split("\n") if ln.strip()] != [ln.strip() for ln in b.split("\n") if ln.strip()]):
                failures.append("sample %d: the scanner and the parser read it differently" % n)

    shutil.rmtree(base, ignore_errors=True)
    for f in failures:
        print("self-test FAILED: " + f)
    print("check-suite-coverage self-test: %d failures" % len(failures))
    return failures


def main():
    ap = argparse.ArgumentParser(description="Every unit under src/ exercised by a host suite.")
    ap.add_argument("--root", default=os.path.normpath(os.path.join(HERE, "..")))
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args()
    if args.self_test:
        return 1 if self_test() else 0
    return run(os.path.abspath(args.root))


if __name__ == "__main__":
    sys.exit(main())
