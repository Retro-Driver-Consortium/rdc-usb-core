#!/usr/bin/env python3
"""check-rules.py - the rule check (roadmap task 0.4).

AGENTS.md, "The rule that defines this repository": nothing under src/
includes an operating system's header or calls an operating system
directly, and a controller folder does not reach into another controller's
folder. This script holds every .c and .h file under src/ to that, from
their C tokens (scripts/arrival/ctok.py: comments and string literals are
not code):

Includes. "#include <...>" is a fault, every header so named being a kit's
or a compiler's, unless scripts/rules/exceptions.txt lists it for that
file. "#include "..."" must name, by its bare name with no folder, a file
that is in the including file's own folder or in src/include, the one
folder every build puts on the include path; a file of a controller folder
may also name a header (.h) of src/common, which the builds put on the
include path after the controller's folder (design record 0048, section
7; question 287). So a file of one controller folder cannot include a file
of another, a file of src/common cannot include a controller's header, and
nothing includes a file outside src/. An include whose name is a macro
is a fault.

Names. Every identifier in code is looked up in scripts/rules/os-names.txt,
the list of names the check looks for, kept beside it: a plain entry is a
fault wherever the identifier stands (the types only a kit defines); a
call entry ("free()") is a fault where the identifier is called ("(" next,
and not reached through "." or "->"), so that a variable of the same name
is not taken for it; a prefix entry ("Ke*") is a fault where an identifier
with that prefix is called. exceptions.txt may list a name for a file.

Controllers. The controller folders are src/uhci, src/ohci, src/ehci,
src/xhci and src/usb4. A function defined with external
linkage in a file of one of them may not be named in a file of another:
what two controllers share goes to src/common (AGENTS.md).

Folders. A folder under src/ that is not one of the above, src/common or
src/include is a fault, so that a new folder is placed in this list (and
in the rule it falls under) before it holds code.

Exceptions. Each entry of exceptions.txt is "file | kind | name | state,
reason", its state "listed" (agreed by a maintainer) or "pending" (until a
question is answered; printed by every run). An entry that no file needs is
a fault.

The xHCI part's lists. scripts/rules/xhci-part-entries.txt and
xhci-part-state.txt (design record 0065, step 2) are held to src/ by
scripts/xhci-part-lists.py's check: each entry a name a file of src/xhci or
src/common defines with external linkage and rdcuhost.h does not name, each
state row's first field name a member of its record in the core's headers
(the nested names after it are not checked), the rows in
their form, sorted and each once. --self-test runs that script's altered
copies too.

    python scripts/check-rules.py [--root DIR]
    python scripts/check-rules.py --self-test

Exit 0 when nothing is found; 1 otherwise. Python 3, standard library only.
"""

import argparse
import os
import re
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "arrival"))
import ctok  # noqa: E402

CONTROLLERS = ("uhci", "ohci", "ehci", "xhci", "usb4")
SHARED = ("common", "include")


def read_list(path):
    """The entries of a list file, comments and blank lines dropped, each
    as (line number, text)."""
    out = []
    with open(path, "rb") as f:
        data = f.read().decode("ascii")
    for n, line in enumerate(data.replace("\r\n", "\n").split("\n"), 1):
        line = line.split("#", 1)[0].strip()
        if line:
            out.append((n, line))
    return out


def read_names(path):
    """(exact, calls, prefixes): names found anywhere, names found where
    called, and prefixes found where called."""
    exact, calls, prefixes = set(), set(), []
    for _, e in read_list(path):
        if not re.match(r"^[A-Za-z_][A-Za-z0-9_]*(\*|\(\))?$", e):
            raise ValueError("%s: not a name, a call or a prefix: %r" % (path, e))
        if e.endswith("*"):
            prefixes.append(e[:-1])
        elif e.endswith("()"):
            calls.add(e[:-2])
        else:
            exact.add(e)
    return exact, calls, prefixes


def read_exceptions(path):
    out = []
    if not os.path.exists(path):
        return out
    for n, e in read_list(path):
        parts = [p.strip() for p in e.split("|")]
        if len(parts) != 4 or parts[1] not in ("include", "name"):
            raise ValueError("%s line %d: not 'file | include or name | name | state, reason'" % (path, n))
        state = parts[3].split(",", 1)[0].strip()
        if state not in ("listed", "pending"):
            raise ValueError("%s line %d: state %r is neither listed nor pending" % (path, n, state))
        out.append({"file": parts[0], "kind": parts[1], "name": parts[2],
                    "state": state, "text": parts[3], "line": n, "used": False})
    return out


def prefix_hit(ident, prefixes):
    for p in prefixes:
        if ident.startswith(p) and len(ident) > len(p):
            nxt = ident[len(p)]
            if p[-1].isalpha():
                if nxt.isupper() or nxt.isdigit():
                    return p
            else:
                return p
    return None


def defined_functions(tokens):
    """(external, every): the names of the functions a file defines with
    external linkage, and of all it defines. A definition is, at brace
    depth 0, an identifier followed by a parenthesised list and then "{";
    it is static when "static" stands since the last ";" or "}" at depth
    0."""
    names = set()
    every = set()
    depth = 0
    static = False
    code = [t for t in tokens if t.directive is None]
    i = 0
    while i < len(code):
        t = code[i]
        if t.text == "{":
            depth += 1
        elif t.text == "}":
            depth -= 1
            if depth == 0:
                static = False
        elif depth == 0:
            if t.text == ";":
                static = False
            elif t.text == "static":
                static = True
            elif t.kind == "id" and i + 1 < len(code) and code[i + 1].text == "(":
                j, par = i + 1, 0
                while j < len(code):
                    if code[j].text == "(":
                        par += 1
                    elif code[j].text == ")":
                        par -= 1
                        if par == 0:
                            break
                    j += 1
                # K&R parameter declarations are not in this code; the body
                # follows the list at once.
                if j + 1 < len(code) and code[j + 1].text == "{":
                    every.add(t.text)
                    if not static:
                        names.add(t.text)
        i += 1
    return names, every


def scan(root):
    """Return (faults, notes): lists of strings."""
    rules = os.path.join(root, "scripts", "rules")
    exact, calls, prefixes = read_names(os.path.join(rules, "os-names.txt"))
    exceptions = read_exceptions(os.path.join(rules, "exceptions.txt"))
    faults, notes = [], []
    src = os.path.join(root, "src")

    def excepted(rel, kind, name):
        for e in exceptions:
            if e["file"] == rel and e["kind"] == kind and e["name"] == name:
                e["used"] = True
                return e
        return None

    files = []
    if os.path.isdir(src):
        for entry in sorted(os.listdir(src)):
            full = os.path.join(src, entry)
            if os.path.isdir(full) and entry not in CONTROLLERS + SHARED:
                faults.append("src/%s: a folder the rule check does not place; add it to CONTROLLERS or SHARED in scripts/check-rules.py" % entry)
        for d, dirs, fs in os.walk(src):
            dirs.sort()
            for f in sorted(fs):
                if f.lower().endswith((".c", ".h")):
                    files.append(os.path.relpath(os.path.join(d, f), root).replace(os.sep, "/"))

    parsed = {}
    for rel in files:
        with open(os.path.join(root, rel), "rb") as fh:
            text = fh.read().decode("latin-1")
        parsed[rel] = ctok.tokenize(text)[0]

    def folder_of(rel):
        parts = rel.split("/")
        return parts[1] if len(parts) > 2 else ""

    # Includes and names.
    for rel in files:
        tokens = parsed[rel]
        here = os.path.dirname(rel)
        i = 0
        while i < len(tokens):
            t = tokens[i]
            if t.directive == "include" and t.kind == "id" and t.text == "include":
                j = i + 1
                body = []
                while j < len(tokens) and tokens[j].kind != "eol":
                    body.append(tokens[j])
                    j += 1
                if body and body[0].kind == "str" and body[0].text.startswith('"'):
                    name = body[0].text[1:-1]
                    if "/" in name or "\\" in name:
                        faults.append('%s line %d: #include "%s" names a folder; include by bare name, from this folder or src/include' % (rel, t.line, name))
                    elif not (os.path.isfile(os.path.join(root, here, name)) or
                              os.path.isfile(os.path.join(root, "src", "include", name)) or
                              (folder_of(rel) in CONTROLLERS and name.lower().endswith(".h") and
                               os.path.isfile(os.path.join(root, "src", "common", name)))):
                        where = "%s nor src/include" % here
                        if folder_of(rel) in CONTROLLERS:
                            where = "%s, src/include nor (a header) src/common" % here
                        faults.append('%s line %d: #include "%s" is in neither %s' % (rel, t.line, name, where))
                elif body and body[0].text == "<":
                    name = "".join(b.text for b in body[1:-1]) if body[-1].text == ">" else "".join(b.text for b in body[1:])
                    e = excepted(rel, "include", name)
                    if e is None:
                        faults.append("%s line %d: #include <%s>: a kit's or a compiler's header" % (rel, t.line, name))
                    elif e["state"] == "pending":
                        notes.append("%s line %d: #include <%s> let through (%s)" % (rel, t.line, name, e["text"]))
                else:
                    faults.append("%s line %d: an #include the check cannot read (a macro?)" % (rel, t.line))
                i = j
                continue
            if t.kind == "id":
                hit = None
                called = (i + 1 < len(tokens) and tokens[i + 1].text == "(" and
                          (i == 0 or tokens[i - 1].text not in (".", "->")))
                if t.text in exact:
                    hit = t.text
                elif called and (t.text in calls or prefix_hit(t.text, prefixes) is not None):
                    hit = t.text
                if hit is not None:
                    e = excepted(rel, "name", hit)
                    if e is None:
                        faults.append("%s line %d: %s, a name of an operating system or its runtime (scripts/rules/os-names.txt)" % (rel, t.line, hit))
                    elif e["state"] == "pending":
                        notes.append("%s line %d: %s let through (%s)" % (rel, t.line, hit, e["text"]))
            i += 1

    # Controllers.
    defined = {}
    own = {}
    for rel in files:
        f = folder_of(rel)
        if f in CONTROLLERS:
            ext, own[rel] = defined_functions(parsed[rel])
            for name in ext:
                defined.setdefault(name, set()).add(f)
    for rel in files:
        f = folder_of(rel)
        if f not in CONTROLLERS:
            continue
        seen = set()
        for t in parsed[rel]:
            if t.kind != "id" or t.text in seen or t.text not in defined or t.text in own[rel]:
                continue
            owners = defined[t.text]
            if f not in owners:
                seen.add(t.text)
                faults.append("%s line %d: %s is defined in src/%s; a controller folder does not reach into another's (shared code goes to src/common)"
                              % (rel, t.line, t.text, ", src/".join(sorted(owners))))

    for e in exceptions:
        if not e["used"]:
            faults.append("scripts/rules/exceptions.txt line %d: %s %s in %s is not needed by any file; remove the entry" % (e["line"], e["kind"], e["name"], e["file"]))
    return files, faults, notes


def part_lists():
    """scripts/xhci-part-lists.py, loaded by its path (its name holds
    hyphens)."""
    import importlib.util
    spec = importlib.util.spec_from_file_location("xhci_part_lists", os.path.join(HERE, "xhci-part-lists.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def run(root):
    try:
        files, faults, notes = scan(root)
        # The xHCI part's lists of entries and state (design record 0065,
        # step 2): each row held to src/.
        lists, _, _ = part_lists().check(root)
        faults.extend(lists)
    except (ValueError, OSError) as ex:
        print("ERROR: rule check: %s" % ex)
        return 1
    for n in notes:
        print("PENDING: " + n)
    if faults:
        print("ERROR: rule check: %d fault(s) under src/ (AGENTS.md, \"The rule that defines this repository\"):" % len(faults))
        for f in faults:
            print("  " + f)
        return 1
    print("OK: rule check: %d files under src/, no operating-system header or name, no controller reaching into another; the xHCI part's lists held to src/" % len(files))
    return 0


def self_test():
    """Plant each fault in a scratch tree and see it found; see clean trees
    pass."""
    failures = []
    base = tempfile.mkdtemp(prefix="rdcu-rules-")
    names = os.path.join(HERE, "rules", "os-names.txt")

    def tree(files, exceptions=""):
        d = tempfile.mkdtemp(dir=base)
        os.makedirs(os.path.join(d, "scripts", "rules"))
        shutil.copy(names, os.path.join(d, "scripts", "rules", "os-names.txt"))
        with open(os.path.join(d, "scripts", "rules", "exceptions.txt"), "wb") as f:
            f.write(exceptions.encode("ascii"))
        for rel, text in files.items():
            p = os.path.join(d, *rel.split("/"))
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, "wb") as f:
                f.write(text.replace("\n", "\r\n").encode("ascii"))
        return d

    good = {
        "src/include/usbnt.h": "typedef unsigned long ULONG;\nvoid OsStallUs(ULONG Us);\n",
        "src/common/usbutil.c": '#include "usbnt.h"\nvoid UsbStall(void) { OsStallUs(1); }\n',
        "src/ohci/hcohci.c": '#include "usbnt.h"\n#include "hcohci.h"\n/* KeStallExecutionProcessor(1); #include <ntddk.h> */\n'
                             'static const char *s = "free(KeFoo())";\nint OhciPoll(struct x *p) { return p->IoBase + p->IoRead(1) + Keep(); }\n',
        "src/ohci/hcohci.h": "int OhciPoll(struct x *p);\n",
        "src/ehci/hcehci.c": '#include "usbnt.h"\nint EhciStart(void) { return OhciPollLike(); }\n',
    }

    def expect(what, files, want, exceptions="", text=None):
        d = tree(files, exceptions)
        _, faults, notes = scan(d)
        ok = (len(faults) == want) and (text is None or any(text in f for f in faults + notes))
        if not ok:
            failures.append("%s: %d fault(s) %s, %d expected%s" % (what, len(faults), faults, want,
                            "" if text is None else " with %r" % text))

    expect("a clean tree, comments and strings with names, a field IoBase, a call through a field, Keep()", good, 0)
    bad = dict(good)
    bad["src/common/usbutil.c"] = "#include <ntddk.h>\n" + good["src/common/usbutil.c"]
    expect("an OS header planted", bad, 1, text="<ntddk.h>")
    bad = dict(good)
    bad["src/common/usbutil.c"] = "#  include   <windows.h>\n"
    expect("an OS header with spaces in the directive", bad, 1, text="<windows.h>")
    bad = dict(good)
    bad["src/common/usbutil.c"] = "#include <stdarg.h>\n"
    expect("a compiler header not listed", bad, 1, text="<stdarg.h>")
    expect("a compiler header listed, pending", bad, 0,
           exceptions="src/common/usbutil.c | include | stdarg.h | pending, a question\n", text="pending")
    expect("an exception no file needs", good, 1,
           exceptions="src/common/usbutil.c | include | stdarg.h | listed, agreed\n", text="not needed")
    bad = dict(good)
    bad["src/common/usbutil.c"] = "void f(void) { KeStallExecutionProcessor(1); }\n"
    expect("a kernel call by prefix", bad, 1, text="KeStallExecutionProcessor")
    bad = dict(good)
    bad["src/common/usbutil.c"] = "void f(void) { KIRQL l; (void)l; }\n"
    expect("an NT type", bad, 1, text="KIRQL")
    bad = dict(good)
    bad["src/common/usbutil.c"] = "#define STALL(x) KeStallExecutionProcessor(x)\n"
    expect("a kernel call in a macro", bad, 1, text="KeStallExecutionProcessor")
    bad = dict(good)
    bad["src/common/usbutil.c"] = "void *f(void) { return malloc(4); }\n"
    expect("a C runtime call", bad, 1, text="malloc")
    bad = dict(good)
    bad["src/common/usbutil.c"] = "struct t { int x; };\nvoid f(void) { struct t *free = 0; if (free) free->x = 1; }\n"
    expect("a variable named free", bad, 0)
    bad = dict(good)
    bad["src/common/usbutil.c"] = "void f(void *p) { free(p); }\n"
    expect("a call of free", bad, 1, text="free")
    bad = dict(good)
    bad["src/common/usbutil.c"] = "void f(void) { _disable(); outp(0x80, 1); }\n"
    expect("port I/O and the interrupt flag reached directly", bad, 2)
    bad = dict(good)
    bad["src/ehci/hcehci.c"] = '#include "../ohci/hcohci.h"\n'
    expect("an include of another controller's header by path", bad, 1, text="names a folder")
    bad = dict(good)
    bad["src/ehci/hcehci.c"] = '#include "hcohci.h"\n'
    expect("an include of another controller's header by name", bad, 1, text="neither")
    bad = dict(good)
    bad["src/ehci/hcehci.c"] = '#include "xhci_compat.h"\n'
    expect("an include of rdc-usb-windows's xhci_compat.h", bad, 1, text="neither")
    bad = dict(good)
    bad["src/common/rdcukept.h"] = "int RdcuKeptCount(void);\n"
    bad["src/xhci/xhci_core.c"] = '#include "usbnt.h"\n#include "rdcukept.h"\nint XhciKept(void) { return RdcuKeptCount(); }\n'
    expect("a controller including a header of src/common (question 287)", bad, 0)
    bad = dict(good)
    bad["src/common/rdcukept.c"] = "int RdcuKeptCount(void) { return 0; }\n"
    bad["src/xhci/xhci_core.c"] = '#include "rdcukept.c"\n'
    expect("a controller including a C file of src/common", bad, 1, text="neither")
    bad = dict(good)
    bad["src/common/usbutil.c"] = '#include "usbnt.h"\n#include "hcohci.h"\nvoid UsbStall(void) { OsStallUs(1); }\n'
    expect("src/common including a controller's header", bad, 1, text="neither")
    bad = dict(good)
    bad["src/ehci/hcehci.c"] = '#include "usbnt.h"\nint EhciStart(void) { return OhciPoll(0); }\n'
    expect("a controller calling another controller's function", bad, 1, text="defined in src/ohci")
    bad = dict(good)
    bad["src/common/usbutil.c"] = '#include "usbnt.h"\nint UsbPollAll(void) { return OhciPoll(0); }\n'
    expect("src/common naming a controller's function", bad, 0)
    bad = dict(good)
    bad["src/ehci/hcehci.c"] = '#include "usbnt.h"\nstatic int OhciPoll(void) { return 0; }\nint EhciStart(void) { return OhciPoll(); }\n'
    bad["src/ohci/hcohci.c"] = "int OhciPoll(void) { return 1; }\n"
    expect("a static function of the same name in the calling file", bad, 0)
    bad = dict(good)
    bad["src/hid/hid.c"] = "int x;\n"
    expect("a folder under src/ not placed", bad, 1, text="src/hid")
    bad = dict(good)
    bad["src/common/usbutil.c"] = "#define H <ntddk.h>\n#include H\n"
    expect("an include through a macro", bad, 1, text="cannot read")

    shutil.rmtree(base, ignore_errors=True)
    # The xHCI part's lists: their own altered copies (xhci-part-lists.py).
    if part_lists().self_test() != 0:
        failures.append("the xHCI part's lists' self-test (above)")
    for f in failures:
        print("self-test FAILED: " + f)
    print("check-rules self-test: %d failures" % len(failures))
    return 1 if failures else 0


def main():
    ap = argparse.ArgumentParser(description="The rule check of src/ (roadmap task 0.4).")
    ap.add_argument("--root", default=os.path.normpath(os.path.join(HERE, "..")))
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args()
    if args.self_test:
        return self_test()
    return run(os.path.abspath(args.root))


if __name__ == "__main__":
    sys.exit(main())
