#!/usr/bin/env python3
"""xhci-part-lists.py - the xHCI part's lists of entries and state (design
record 0065, step 2; scripts/rules/xhci-part-entries.txt and
xhci-part-state.txt).

The rows of the two lists come from rdc-usb-windows's inventories of what its
bus driver rdcuxhci.sys takes from the xHCI core (its design record 0060,
step W1): check-surface.py's list of the external names the driver's objects
take from the core's objects, and check-state.py's inventory of every access
the driver makes to a field of the core's records. This script writes the
lists from those two outputs, holds the lists to them again, and holds each
row to this repository's source.

    python scripts/xhci-part-lists.py make --state FILE --surface FILE ...
                                         --windows COMMIT --core COMMIT
                                         [--names FILE] [--state-windows COMMIT]
    python scripts/xhci-part-lists.py compare --state FILE --surface FILE ...
                                            --windows COMMIT --core COMMIT
                                            [--names FILE] [--state-windows COMMIT]
    python scripts/xhci-part-lists.py check [--root DIR]
    python scripts/xhci-part-lists.py --self-test

make writes both lists; compare makes them in memory and fails on any byte
that differs from the files, so the rows are what those inventories give and
nothing else. --state is check-state.py's output without a list (lines
"KIND PATH READS WRITES"; its other lines are passed over); each --surface is
check-surface.py's output of "check" without --allow (one name a line; its
other lines are passed over), several taken together (the builds read). A
name of a 32-bit object is read undecorated: one leading underscore and a
trailing "@N" taken off (the 32-bit compiler's C and stdcall forms). --names
FILE (optional) is a list of names a search of the host's source finds that
the builds did not (one a line, "#" comments), each an entry like a taken
name; --state-windows COMMIT (optional) is the commit the state's inventory
was read at when it is not the one --windows names (the entries' builds).
Rows:

- the entries: every taken name that src/include/rdcuhost.h does not name
  (a contract entry is no part entry), sorted, one a line;
- the state: every inventory row of the kinds core, device, pipe and
  transfer, as XHCI_CORE, HCD_USB_DEVICE, HCD_PIPE and HCD_XFER (the
  controller record and the three host parts are the host's own structures,
  not the core's), its path as the inventory gives it, r, w or rw from its
  counts, and the lock "-": not stated yet (record 0065, question 1396).

check (run by scripts/check-rules.py) holds each row to the source: the
form; the rows sorted and each once; an entry a name that a file of
src/xhci or src/common defines with external linkage (a function, or an
object defined at file scope) and that rdcuhost.h does not name; a state
row's record one of the four, its field's first name a member of that
record's structure in src/xhci/xhci_core.h or xhci_rec.h, r, w or rw, and a
lock word of the list's head. An entry the core renames, removes or makes
static, or a path's first name its record no longer has, fails the check
until the list is made again; the nested names after a path's first are not
checked. The definitions are read at file scope from the tokens with the
preprocessor's lines left out, so a file whose conditional branches each
open a brace may hide a definition: a listed name so hidden fails the
check, never passes it.

Exit 0 when nothing is found; 1 otherwise. Python 3, standard library only.
"""

import os
import re
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "arrival"))
import ctok  # noqa: E402

ENTRIES = os.path.join("scripts", "rules", "xhci-part-entries.txt")
STATE = os.path.join("scripts", "rules", "xhci-part-state.txt")

KINDS = (("core", "XHCI_CORE"), ("device", "HCD_USB_DEVICE"),
         ("pipe", "HCD_PIPE"), ("transfer", "HCD_XFER"))
HOST_KINDS = ("controller", "device_host", "pipe_host", "transfer_host")
RECORDS = dict(KINDS)
RECORD_FILES = {"XHCI_CORE": "xhci_core.h", "HCD_USB_DEVICE": "xhci_rec.h",
                "HCD_PIPE": "xhci_rec.h", "HCD_XFER": "xhci_rec.h"}
LOCKS = ("controller", "poll", "staging", "timer", "none", "work", "-")
FEATURES = ("msg4", "susp", "bot", "door", "retry", "stage", "tmr",
            "streams", "cfg", "rkeep", "quirk", "log", "poll", "inj")
NAME = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")
PATH = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*(\.[A-Za-z_][A-Za-z0-9_]*)*$")

ENTRIES_HEAD = """\
# The xHCI part's entries (src/include/rdcuxhc.h, list (b); design record
# 0065, question 1355): the functions of the xHCI core (src/xhci) that a host
# of the part calls for a feature of its own beyond the contract, each under
# its present name, declared in the core's own headers. One name a line,
# then optionally a space and the feature's word (msg4, susp, bot, door,
# retry, stage, tmr, streams, cfg, rkeep, quirk, log, poll, inj). A host of
# the part calls no other function of the core's but the contract's
# entries; a feature that moves into the core behind the contract takes its
# names off this list.
#
# The rows: record 0065's second step, from rdc-usb-windows's inventory of
# what its bus driver takes from the core (its design record 0060, step
# W1), made by scripts/xhci-part-lists.py from the outputs named below and
# held to them by its compare; scripts/check-rules.py holds each row to
# src/ (a name the core no longer defines fails). Every external name the
# driver's objects take from the core's objects that src/include/rdcuhost.h
# does not name, undecorated, sorted.
"""

STATE_HEAD = """\
# The xHCI part's state (src/include/rdcuxhc.h, list (c); design record
# 0065, question 1355): the fields of the xHCI core's records that a host of
# the part reads or writes for a feature of its own, outside the contract.
# One field a line, four words apart by spaces: the record (XHCI_CORE,
# HCD_USB_DEVICE, HCD_PIPE or HCD_XFER, of src/xhci/xhci_core.h and
# xhci_rec.h), the field with its nested names joined by dots, r, w or rw
# for what the host does to it, and the lock its comment names (controller,
# poll, staging, timer, none, or work for a field the work context alone
# touches), or - while the lock is not stated yet (question 1396). A host of
# the part reads and writes no other field of the core's; a feature that
# moves into the core takes its fields off this list.
#
# The rows: record 0065's second step, from rdc-usb-windows's inventory of
# every access its bus driver makes, through any name (its design record
# 0060, step W1), made by scripts/xhci-part-lists.py from the output named
# below and held to it by its compare; scripts/check-rules.py holds each row
# to src/ (a path whose first name the core's record no longer has fails;
# the nested names after it are not checked). The inventory's rows of
# the kinds core, device, pipe and transfer, their paths as it gives them
# (one it cannot tell from a field is kept: more rows, never fewer), r, w or
# rw from its read and write counts, sorted.
"""


def undecorate(name):
    """A 32-bit object's C or stdcall name without its decoration."""
    if name.startswith("_"):
        name = name[1:]
    return re.sub(r"@[0-9]+$", "", name)


def read_surface(path):
    """The names of one check-surface output, undecorated."""
    out = set()
    with open(path, "rb") as f:
        for line in f.read().decode("ascii").replace("\r\n", "\n").split("\n"):
            s = line.strip()
            if not s or s.startswith("check-surface") or " " in s:
                continue
            n = undecorate(s)
            if not NAME.match(n):
                raise ValueError("%s: not a name: %r" % (path, s))
            out.add(n)
    if not out:
        raise ValueError("%s: no taken name in it" % path)
    return out


def read_state(path):
    """{(kind, path): (reads, writes)} of one check-state inventory."""
    out = {}
    with open(path, "rb") as f:
        for line in f.read().decode("ascii").replace("\r\n", "\n").split("\n"):
            p = line.split()
            if len(p) != 4 or not p[2].isdigit() or not p[3].isdigit():
                continue
            if p[0] not in RECORDS and p[0] not in HOST_KINDS:
                raise ValueError("%s: a kind this script does not know: %r" % (path, line))
            if (p[0], p[1]) in out:
                raise ValueError("%s: a row twice: %r" % (path, line))
            out[(p[0], p[1])] = (int(p[2]), int(p[3]))
    if not out:
        raise ValueError("%s: no inventory row in it" % path)
    return out


def code_tokens(path):
    with open(path, "rb") as f:
        text = f.read().decode("latin-1")
    return [t for t in ctok.tokenize(text)[0] if t.directive is None]


def contract_names(root):
    """Every identifier in the code of src/include/rdcuhost.h."""
    return set(t.text for t in code_tokens(os.path.join(root, "src", "include", "rdcuhost.h"))
               if t.kind == "id")


def core_definitions(root):
    """The names the .c files of src/xhci and src/common define with external
    linkage: functions (a name, a balanced parameter list and a brace at
    file scope) and objects (a declarator at file scope with an initialiser
    or none, not static and not extern, outside a typedef)."""
    names = set()
    for sub in ("xhci", "common"):
        d = os.path.join(root, "src", sub)
        if not os.path.isdir(d):
            continue
        for f in sorted(os.listdir(d)):
            if f.lower().endswith(".c"):
                names |= file_definitions(code_tokens(os.path.join(d, f)))
    return names


def file_definitions(code):
    external, internal = set(), set()
    i = 0
    n = len(code)
    while i < n:
        # One declaration or definition at file scope: up to ";" at depth 0
        # or a function body's closing brace.
        start = i
        depth = 0
        par = 0
        body = False
        while i < n:
            t = code[i].text
            if t in ("(", "["):
                par += 1
            elif t in (")", "]"):
                par -= 1
            elif t == "{":
                if depth == 0 and par == 0 and i > start and code[i - 1].text == ")":
                    body = True
                depth += 1
            elif t == "}":
                depth -= 1
                if depth == 0 and body:
                    i += 1
                    break
            elif t == ";" and depth == 0 and par == 0:
                i += 1
                break
            i += 1
        decl = code[start:i]
        if not decl:
            continue
        if body:
            # The header is what stands before the body's brace; only its
            # words at depth 0 are the storage class (a local static in the
            # body is not the function's). The function's name: the
            # identifier before the first "(" at depth 0.
            header = []
            d = 0
            for t in decl:
                if t.text == "{" and d == 0:
                    break
                if t.text in ("(", "["):
                    d += 1
                elif t.text in (")", "]"):
                    d -= 1
                header.append(t)
            top = top_words(header)
            if "typedef" in top:
                continue
            for k, t in enumerate(header):
                if t.text == "(" and k > 0 and header[k - 1].kind == "id":
                    (internal if "static" in top else external).add(header[k - 1].text)
                    break
            continue
        top = top_words(decl)
        if "typedef" in top:
            continue
        # Each declarator's name, the identifier before "=", ",", "[" or the
        # end at depth 0, an initialiser passed over to the next "," or the
        # end, a tag after struct, union or enum not a declarator; and each
        # prototype's name, the identifier before "(" at depth 0, kept for
        # its linkage alone. A name in a parenthesised declarator (a
        # function pointer object) is not taken: a listed name so defined
        # fails the check, never passes it.
        objects, protos, inited = set(), set(), set()
        d = 0
        prev = before = None
        init = False
        cur = None
        for t in decl:
            named = (prev is not None and prev.kind == "id" and not init and
                     (before is None or before.text not in ("struct", "union", "enum")))
            if t.text in ("(", "[", "{"):
                if d == 0 and named and t.text == "[":
                    objects.add(prev.text)
                    cur = prev.text
                elif d == 0 and named and t.text == "(":
                    protos.add(prev.text)
                d += 1
            elif t.text in (")", "]", "}"):
                d -= 1
            elif d == 0 and t.text in ("=", ",", ";"):
                if named and prev.text not in protos:
                    objects.add(prev.text)
                    cur = prev.text
                if t.text == "=" and cur is not None:
                    # This declarator, and it alone, has an initialiser.
                    inited.add(cur)
                if t.text != "=":
                    cur = None
                init = t.text == "="
            before, prev = prev, t
        if "static" in top:
            internal |= objects | protos
        elif "extern" in top:
            # An extern declaration defines nothing; a declarator of it with
            # an initialiser is a definition (C89 3.7.2).
            external |= inited
        else:
            external |= objects
    # A name declared static anywhere at file scope has internal linkage in
    # the whole file (C89 3.1.2.2).
    return external - internal


def top_words(decl):
    """The texts of a declaration's tokens outside any (), [] or {}."""
    out = []
    d = 0
    for t in decl:
        if t.text in ("(", "[", "{"):
            d += 1
        elif t.text in (")", "]", "}"):
            d -= 1
        elif d == 0:
            out.append(t.text)
    return out


def struct_members(root, record):
    """The member names of record's structure (typedef struct _RECORD {...})
    in its header of src/xhci, a nested structure's name as its member."""
    code = code_tokens(os.path.join(root, "src", "xhci", RECORD_FILES[record]))
    tag = "_" + record
    for i in range(len(code) - 2):
        if code[i].text == "struct" and code[i + 1].text == tag and code[i + 2].text == "{":
            break
    else:
        raise ValueError("src/xhci/%s: no struct %s { ... }" % (RECORD_FILES[record], tag))
    i += 3
    members = set()
    decl = []
    depth = 0
    while i < len(code):
        t = code[i]
        if t.text == "{":
            depth += 1
        elif t.text == "}":
            if depth == 0:
                return members
            depth -= 1
        elif depth == 0:
            if t.text == ";":
                members.update(declarator_names(decl))
                decl = []
            else:
                decl.append(t)
        i += 1
    raise ValueError("src/xhci/%s: struct %s has no end" % (RECORD_FILES[record], tag))


def declarator_names(decl):
    """The names a member declaration declares (its tokens at the
    structure's depth, a nested structure's braces left out)."""
    out = []
    groups = [[]]
    par = 0
    for t in decl:
        if t.text in ("(", "["):
            par += 1
        elif t.text in (")", "]"):
            par -= 1
        if t.text == "," and par == 0:
            groups.append([])
        else:
            groups[-1].append(t)
    for g in groups:
        # A bitfield's width goes; a function pointer's name is the first
        # identifier after "(" "*"; else the last identifier outside [].
        cut = [t for t in g]
        for k, t in enumerate(cut):
            if t.text == ":":
                cut = cut[:k]
                break
        name = None
        for k in range(len(cut) - 2):
            if cut[k].text == "(" and cut[k + 1].text == "*" and cut[k + 2].kind == "id":
                name = cut[k + 2].text
                break
        if name is None:
            par = 0
            for t in cut:
                if t.text in ("(", "["):
                    par += 1
                elif t.text in (")", "]"):
                    par -= 1
                elif par == 0 and t.kind == "id":
                    name = t.text
        if name is not None:
            out.append(name)
    return out


def read_names(path):
    """The names of a --names file, one a line, '#' comments."""
    out = set()
    with open(path, "rb") as f:
        for line in f.read().decode("ascii").replace("\r\n", "\n").split("\n"):
            s = line.split("#", 1)[0].strip()
            if not s:
                continue
            if not NAME.match(s):
                raise ValueError("%s: not a name: %r" % (path, s))
            out.add(s)
    return out


def make_rows(state, surfaces, contract, names=()):
    entries = sorted(n for n in set().union(*surfaces, names) if n not in contract)
    rows = []
    for (kind, path), (reads, writes) in state.items():
        if kind not in RECORDS:
            continue
        rw = "rw" if reads and writes else ("w" if writes else "r")
        rows.append((RECORDS[kind], path, rw, "-"))
    rows.sort()
    return entries, rows


def made_text(head, made, rows):
    lines = head.rstrip("\n").split("\n")
    lines += ["#"] + ["# " + m for m in made] + [""]
    lines += rows
    return "\r\n".join(lines) + "\r\n"


def made_lines(args, kind):
    out = ["Made from rdc-usb-windows",
           "  %s" % (args["windows"] if kind == "entries" else (args.get("state_windows") or args["windows"]))]
    if kind == "entries":
        out += ["its src/wdm built by scripts/build-wdm.ps1 against rdc-usb-core",
                "  %s" % args["core"],
                "(its src/wdm/core.commit), then for each build read (%s):" % ", ".join(args["builds"]),
                "  python -I scripts/check-surface.py check --driver D --core C",
                "D the build's objects of src/wdm's files, C those of the core's."]
        if args.get("names"):
            out += ["and the names a search of src/wdm's source finds that no build's objects",
                    "took (--names): a name of a .c file of the core's src/xhci or src/common,",
                    "defined with external linkage, that a .c file of src/wdm names and none",
                    "defines, and that neither rdcuhost.h nor rdcuxhc.h nor the adapter's off",
                    "unit has."]
    else:
        out += ["by its inventory, the check run with no list (its part roots, the",
                "core's records that src/wdm holds a pointer to, as the check reads them):",
                "  python -I scripts/check-state.py"]
    out += ["Then, in this repository, with those outputs:",
            "  python scripts/xhci-part-lists.py make --state FILE",
            "    --surface BUILD FILE ... --windows COMMIT --core COMMIT",
            "    [--names FILE] [--state-windows COMMIT]"]
    return out


def build(root, args):
    state = read_state(args["state"])
    surfaces = [read_surface(p) for p in args["surface"]]
    names = read_names(args["names"]) if args.get("names") else ()
    entries, rows = make_rows(state, surfaces, contract_names(root), names)
    e = made_text(ENTRIES_HEAD, made_lines(args, "entries"), entries)
    s = made_text(STATE_HEAD, made_lines(args, "state"), [" ".join(r) for r in rows])
    return e, s


def list_rows(path):
    out = []
    with open(path, "rb") as f:
        data = f.read().decode("ascii")
    for n, line in enumerate(data.replace("\r\n", "\n").split("\n"), 1):
        s = line.split("#", 1)[0].strip()
        if s:
            out.append((n, s.split()))
    return out


def check(root):
    faults = []
    epath = os.path.join(root, ENTRIES)
    spath = os.path.join(root, STATE)
    for p in (epath, spath):
        if not os.path.isfile(p):
            faults.append("%s: missing" % os.path.relpath(p, root).replace(os.sep, "/"))
    if faults:
        return faults, 0, 0
    contract = contract_names(root)
    defined = core_definitions(root)
    members = {}
    for r in RECORDS.values():
        members[r] = struct_members(root, r)
    rel = ENTRIES.replace(os.sep, "/")
    erows = list_rows(epath)
    prev = None
    seen = set()
    for n, w in erows:
        where = "%s line %d" % (rel, n)
        if len(w) not in (1, 2) or not NAME.match(w[0]) or (len(w) == 2 and w[1] not in FEATURES):
            faults.append("%s: not 'NAME' or 'NAME FEATURE' (%s)" % (where, " ".join(w)))
            continue
        name = w[0]
        if name in seen:
            faults.append("%s: %s listed twice" % (where, name))
        seen.add(name)
        if prev is not None and name < prev:
            faults.append("%s: %s out of order (after %s)" % (where, name, prev))
        prev = name
        if name in contract:
            faults.append("%s: %s is named by src/include/rdcuhost.h, a contract entry" % (where, name))
        if name not in defined:
            faults.append("%s: %s is defined with external linkage by no file of src/xhci or src/common" % (where, name))
    rel = STATE.replace(os.sep, "/")
    srows = list_rows(spath)
    prev = None
    seen = set()
    for n, w in srows:
        where = "%s line %d" % (rel, n)
        if (len(w) != 4 or w[0] not in members or not PATH.match(w[1]) or
                w[2] not in ("r", "w", "rw") or w[3] not in LOCKS):
            faults.append("%s: not 'RECORD FIELD r|w|rw LOCK' (%s)" % (where, " ".join(w)))
            continue
        key = (w[0], w[1])
        if key in seen:
            faults.append("%s: %s %s listed twice" % (where, w[0], w[1]))
        seen.add(key)
        if prev is not None and key < prev:
            faults.append("%s: %s %s out of order" % (where, w[0], w[1]))
        prev = key
        first = w[1].split(".", 1)[0]
        if first not in members[w[0]]:
            faults.append("%s: %s has no member %s (src/xhci/%s)" % (where, w[0], first, RECORD_FILES[w[0]]))
    return faults, len(erows), len(srows)


def run_check(root):
    try:
        faults, ne, ns = check(root)
    except (ValueError, OSError, UnicodeDecodeError) as ex:
        print("ERROR: xHCI part lists: %s" % ex)
        return 1
    if faults:
        print("ERROR: xHCI part lists: %d fault(s):" % len(faults))
        for f in faults:
            print("  " + f)
        return 1
    print("OK: xHCI part lists: %d entries and %d state rows, each held to src/" % (ne, ns))
    return 0


def self_test():
    """Altered copies of a small tree: each must fail as named; the clean
    tree and the lists made from sample inventories must pass."""
    failures = []
    base = tempfile.mkdtemp(prefix="rdcu-xpart-")
    rec_h = ("typedef struct _HCD_XFER { ULONG State; struct _HCD_XFER_SG { ULONG List; } Sg; } HCD_XFER;\n"
             "typedef struct _HCD_PIPE { ULONG Closed, Flags[2]; VOID (*Done)(VOID); ULONG Bit : HCD_BITS; } HCD_PIPE;\n"
             "typedef struct _HCD_USB_DEVICE { struct _HCD_PIPE *Ep0Pipe; ULONG SlotId; } HCD_USB_DEVICE;\n")
    core_h = "typedef struct _XHCI_CORE { ULONG Ports[4]; ULONG UsbCmd; } XHCI_CORE;\n"
    core_c = ("#include \"xhci_core.h\"\nstatic int Hidden(void) { return 0; }\n"
              "int XhciCtlStart(int a) { return a; }\nULONG XhciGlobal = 1, XhciOther[2];\n"
              "extern ULONG XhciExtern;\nint XhciProto(int);\ntypedef int XhciType;\n"
              "ULONG XhciLate;\nULONG XhciInit = XHCI_DEFAULT, XhciNext;\n"
              "static int Hidden2(void);\nint Hidden2(void) { return 0; }\n"
              "struct Bogus;\nstruct XhciTag { int a; } XhciTagged;\n"
              "int XhciLocal(void) { static int n; typedef int T; T m = n; return m; }\n"
              "extern int XhciVisible = 1;\n"
              "extern int XhciDefA = 1, XhciDeclA;\nextern int XhciDeclB[4], XhciDefB = 2;\n")
    host_h = "int RdcuXferSubmit(void *p);\n"
    state_out = ("check-state self-test: ok\ncheck-state: 1 files, 9 access(es)\n"
                 "controller Core 3 0\ncore UsbCmd 2 1\ncore Ports.Speed 1 0\n"
                 "device SlotId 0 2\npipe Closed 4 0\ntransfer Sg.List 1 0\n"
                 "transfer_host Irp 1 0\n")
    surf32 = "check-surface self-test: ok\n_XhciCtlStart@4\n_XhciGlobal\n_RdcuXferSubmit@4\ncheck-surface: 1 driver object(s)\n"
    surf32b = "_XhciLate\n"

    def tree(edit=None):
        d = tempfile.mkdtemp(dir=base)
        files = {"src/xhci/xhci_rec.h": rec_h, "src/xhci/xhci_core.h": core_h,
                 "src/xhci/xhci_core.c": core_c, "src/include/rdcuhost.h": host_h}
        for rel, text in files.items():
            p = os.path.join(d, *rel.split("/"))
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, "wb") as f:
                f.write(text.replace("\n", "\r\n").encode("ascii"))
        for rel, text in (("s.txt", state_out), ("a.txt", surf32), ("b.txt", surf32b)):
            with open(os.path.join(d, rel), "wb") as f:
                f.write(text.replace("\n", "\r\n").encode("ascii"))
        os.makedirs(os.path.join(d, "scripts", "rules"))
        args = {"state": os.path.join(d, "s.txt"),
                "surface": [os.path.join(d, "a.txt"), os.path.join(d, "b.txt")],
                "windows": "w" * 8, "core": "c" * 8, "builds": ["x86 release", "x86 qemu"]}
        e, s = build(d, args)
        for rel, text in ((ENTRIES, e), (STATE, s)):
            with open(os.path.join(d, rel), "wb") as f:
                f.write(text.encode("ascii"))
        if edit is not None:
            edit(d)
        return d, args

    def rewrite(d, rel, fn):
        p = os.path.join(d, rel)
        with open(p, "rb") as f:
            t = f.read().decode("ascii")
        with open(p, "wb") as f:
            f.write(fn(t).encode("ascii"))

    def expect(what, edit, want, text=None):
        d, _ = tree(edit)
        try:
            faults, _, _ = check(d)
        except ValueError as ex:
            faults = ["ValueError: %s" % ex]
        ok = (len(faults) == want) and (text is None or any(text in f for f in faults))
        if not ok:
            failures.append("%s: %d fault(s) %s, %d expected%s" % (what, len(faults), faults, want,
                            "" if text is None else " with %r" % text))

    d, args = tree()
    e, s = build(d, args)
    erows = [w for _, w in list_rows(os.path.join(d, ENTRIES))]
    srows = [w for _, w in list_rows(os.path.join(d, STATE))]
    if erows != [["XhciCtlStart"], ["XhciGlobal"], ["XhciLate"]]:
        failures.append("the entries made: %s" % erows)
    want = [["HCD_PIPE", "Closed", "r", "-"], ["HCD_USB_DEVICE", "SlotId", "w", "-"],
            ["HCD_XFER", "Sg.List", "r", "-"], ["XHCI_CORE", "Ports.Speed", "r", "-"],
            ["XHCI_CORE", "UsbCmd", "rw", "-"]]
    if srows != want:
        failures.append("the state rows made: %s" % srows)
    expect("the lists as made", None, 0)
    expect("a list missing", lambda d: os.remove(os.path.join(d, STATE)), 1, "missing")
    expect("an entry the core does not define",
           lambda d: rewrite(d, ENTRIES, lambda t: t + "XhciZzz\r\n"), 1, "defined with external linkage")
    expect("a static function listed",
           lambda d: rewrite(d, ENTRIES, lambda t: t + "Hidden\r\n"), 2, "defined with external linkage")
    expect("an extern declaration and a prototype define nothing",
           lambda d: rewrite(d, ENTRIES, lambda t: t + "XhciProto\r\nXhciType\r\nXhciZz1\r\n"), 3,
           "defined with external linkage")
    expect("an initialiser's name is no definition",
           lambda d: rewrite(d, ENTRIES, lambda t: t.replace("XhciCtlStart\r\n", "XHCI_DEFAULT\r\nXhciCtlStart\r\n")),
           1, "XHCI_DEFAULT is defined")
    expect("a declarator after an initialiser",
           lambda d: rewrite(d, ENTRIES, lambda t: t + "XhciNext\r\n"), 0)
    expect("an extern declaration defines nothing",
           lambda d: rewrite(d, ENTRIES, lambda t: t.replace("XhciGlobal\r\n", "XhciExtern\r\nXhciGlobal\r\n")),
           1, "XhciExtern is defined")
    expect("a function declared static before its definition",
           lambda d: rewrite(d, ENTRIES, lambda t: t.replace("XhciCtlStart\r\n", "Hidden2\r\nXhciCtlStart\r\n")),
           1, "Hidden2 is defined")
    expect("a structure tag declared alone",
           lambda d: rewrite(d, ENTRIES, lambda t: t.replace("XhciCtlStart\r\n", "Bogus\r\nXhciCtlStart\r\n")),
           1, "Bogus is defined")
    expect("a structure tag with its body",
           lambda d: rewrite(d, ENTRIES, lambda t: t + "XhciTag\r\n"), 1, "XhciTag is defined")
    expect("an object declared after a structure's body",
           lambda d: rewrite(d, ENTRIES, lambda t: t + "XhciTagged\r\n"), 0)
    expect("a function with a local static and a local typedef",
           lambda d: rewrite(d, ENTRIES, lambda t: t.replace("XhciLate\r\n", "XhciLate\r\nXhciLocal\r\n")), 0)
    expect("an extern declaration with an initialiser defines",
           lambda d: rewrite(d, ENTRIES, lambda t: t + "XhciVisible\r\n"), 0)
    for name, want in (("XhciDefA", 0), ("XhciDeclA", 1), ("XhciDeclB", 1), ("XhciDefB", 0)):
        expect("an extern declaration's declarator %s, %s" % (name, "initialised" if want == 0 else "not"),
               lambda d, name=name: rewrite(d, ENTRIES, lambda t: t.replace("XhciGlobal\r\n", name + "\r\nXhciGlobal\r\n")),
               want, None if want == 0 else name + " is defined")
    expect("a field path not of names and dots",
           lambda d: rewrite(d, STATE, lambda t: t.replace("UsbCmd rw -", "UsbCmd..X rw -")), 1, "not 'RECORD")
    expect("a state row of three words",
           lambda d: rewrite(d, STATE, lambda t: t.replace("UsbCmd rw -", "UsbCmd rw")), 1, "not 'RECORD")
    expect("an entry row of three words",
           lambda d: rewrite(d, ENTRIES, lambda t: t.replace("XhciLate\r\n", "XhciLate stage x\r\n")), 1, "not 'NAME'")
    expect("an object of a second declarator",
           lambda d: rewrite(d, ENTRIES, lambda t: t.replace("XhciLate\r\n", "XhciLate\r\nXhciOther\r\n")), 0)
    expect("a contract name listed",
           lambda d: rewrite(d, ENTRIES, lambda t: t.replace("XhciCtlStart\r\n", "RdcuXferSubmit\r\nXhciCtlStart\r\n")),
           2, "contract entry")
    expect("an entry out of order",
           lambda d: rewrite(d, ENTRIES, lambda t: t.replace("XhciCtlStart\r\nXhciGlobal\r\n", "XhciGlobal\r\nXhciCtlStart\r\n")),
           1, "out of order")
    expect("an entry twice",
           lambda d: rewrite(d, ENTRIES, lambda t: t + "XhciLate\r\n"), 1, "twice")
    expect("an unknown feature word",
           lambda d: rewrite(d, ENTRIES, lambda t: t.replace("XhciLate\r\n", "XhciLate zzz\r\n")), 1, "not 'NAME'")
    expect("a known feature word",
           lambda d: rewrite(d, ENTRIES, lambda t: t.replace("XhciLate\r\n", "XhciLate stage\r\n")), 0)
    expect("a field the record does not have",
           lambda d: rewrite(d, STATE, lambda t: t.replace("UsbCmd rw", "UsbSts rw")), 1, "has no member UsbSts")
    expect("a field of another record",
           lambda d: rewrite(d, STATE, lambda t: t.replace("HCD_PIPE Closed", "HCD_PIPE SlotId")), 1, "has no member SlotId")
    expect("a second declarator, an array, a function pointer and a bitfield",
           lambda d: rewrite(d, STATE, lambda t: t.replace("HCD_PIPE Closed r -\r\n",
                                                           "HCD_PIPE Bit r -\r\nHCD_PIPE Closed r -\r\nHCD_PIPE Done r -\r\nHCD_PIPE Flags r -\r\n")), 0)
    expect("a nested structure's member name",
           lambda d: rewrite(d, STATE, lambda t: t.replace("HCD_XFER Sg.List", "HCD_XFER List")), 1, "has no member List")
    expect("a record the part does not hold",
           lambda d: rewrite(d, STATE, lambda t: t + "HCD_CONTROLLER Core r -\r\n"), 1, "not 'RECORD")
    expect("a bad read-write word",
           lambda d: rewrite(d, STATE, lambda t: t.replace("UsbCmd rw", "UsbCmd x")), 1, "not 'RECORD")
    expect("an unknown lock",
           lambda d: rewrite(d, STATE, lambda t: t.replace("UsbCmd rw -", "UsbCmd rw spin")), 1, "not 'RECORD")
    expect("a stated lock",
           lambda d: rewrite(d, STATE, lambda t: t.replace("UsbCmd rw -", "UsbCmd rw controller")), 0)
    expect("a state row out of order",
           lambda d: rewrite(d, STATE, lambda t: t.replace("HCD_PIPE Closed r -\r\n", "") + "HCD_PIPE Closed r -\r\n"),
           1, "out of order")
    expect("a state row twice",
           lambda d: rewrite(d, STATE, lambda t: t + "XHCI_CORE UsbCmd rw -\r\n"), 1, "twice")
    expect("a member renamed in the core",
           lambda d: rewrite(d, os.path.join("src", "xhci", "xhci_core.h"), lambda t: t.replace("UsbCmd", "UsbCommand")),
           1, "has no member UsbCmd")
    expect("a function renamed in the core",
           lambda d: rewrite(d, os.path.join("src", "xhci", "xhci_core.c"), lambda t: t.replace("XhciCtlStart", "XhciCtlBegin")),
           1, "XhciCtlStart is defined")
    expect("a function made static in the core",
           lambda d: rewrite(d, os.path.join("src", "xhci", "xhci_core.c"), lambda t: t.replace("int XhciCtlStart", "static int XhciCtlStart")),
           1, "XhciCtlStart is defined")

    # compare: the lists as made match; an altered row or head does not.
    d, args = tree()
    if compare(d, args) != []:
        failures.append("compare of the lists as made: %s" % compare(d, args))
    rewrite(d, STATE, lambda t: t.replace("UsbCmd rw -", "UsbCmd r -"))
    if not compare(d, args):
        failures.append("compare passed a state row altered")
    d, args = tree()
    rewrite(d, ENTRIES, lambda t: t.replace("XhciLate\r\n", ""))
    if not compare(d, args):
        failures.append("compare passed an entry dropped")
    d, args = tree()
    rewrite(d, ENTRIES, lambda t: t.replace("\r\n", "\n"))
    if not compare(d, args):
        failures.append("compare passed line ends made LF")
    d, args = tree()
    args["windows"] = "x" * 8
    if not compare(d, args):
        failures.append("compare passed another Windows commit")
    for bad in ("", "check-surface: 0 name(s)\n", "not a name!\n"):
        d, args = tree()
        with open(args["surface"][0], "wb") as f:
            f.write(bad.encode("ascii"))
        try:
            build(d, args)
            failures.append("a surface output %r read" % bad)
        except ValueError:
            pass
    for bad in ("", "widget X 1 0\n", "core A 1 0\ncore A 1 0\n"):
        d, args = tree()
        with open(args["state"], "wb") as f:
            f.write(bad.encode("ascii"))
        try:
            build(d, args)
            failures.append("a state output %r read" % bad)
        except ValueError:
            pass
    # --names: extra entries from a source search, and the state's own commit.
    d, args = tree()
    with open(os.path.join(d, "n.txt"), "wb") as f:
        f.write(b"# found by search\r\nXhciExtra\r\nXhciCtlStart\r\n")
    args["names"] = os.path.join(d, "n.txt")
    args["state_windows"] = "s" * 8
    e, s = build(d, args)
    en = [ln for ln in e.split("\r\n") if ln and not ln.startswith("#") and not ln.startswith(" ")]
    if en != ["XhciCtlStart", "XhciExtra", "XhciGlobal", "XhciLate"]:
        failures.append("--names entries: %s" % en)
    if "  " + "s" * 8 + "\r\n" not in s or "  " + "w" * 8 + "\r\n" in s or "  " + "w" * 8 + "\r\n" not in e:
        failures.append("--state-windows not in the state's head alone")
    with open(os.path.join(d, "n.txt"), "wb") as f:
        f.write(b"not a name!\r\n")
    try:
        build(d, args)
        failures.append("a --names file with a bad line read")
    except ValueError:
        pass
    if undecorate("_XhciCtlStart@12") != "XhciCtlStart" or undecorate("HcdIoStart") != "HcdIoStart":
        failures.append("undecorate")

    shutil.rmtree(base, ignore_errors=True)
    for f in failures:
        print("self-test FAILED: " + f)
    print("xhci-part-lists self-test: %d failures" % len(failures))
    return 1 if failures else 0


def compare(root, args):
    """The differences between the lists in root and those made from the
    inventories, as strings; [] when they are the same bytes."""
    e, s = build(root, args)
    out = []
    for rel, want in ((ENTRIES, e), (STATE, s)):
        with open(os.path.join(root, rel), "rb") as f:
            have = f.read().decode("ascii")
        if have != want:
            hl, wl = have.split("\r\n"), want.split("\r\n")
            k = 0
            while k < min(len(hl), len(wl)) and hl[k] == wl[k]:
                k += 1
            out.append("%s differs from what the inventories make, first at line %d: %r against %r"
                       % (rel.replace(os.sep, "/"), k + 1, hl[k] if k < len(hl) else "", wl[k] if k < len(wl) else ""))
    return out


def parse(argv):
    args = {"state": None, "surface": [], "windows": None, "core": None, "builds": [], "root": None,
            "names": None, "state_windows": None}
    i = 0
    while i < len(argv):
        a = argv[i]
        if a in ("--state", "--windows", "--core", "--root", "--names", "--state-windows") and i + 1 < len(argv):
            args[a[2:].replace("-", "_")] = argv[i + 1]
            i += 2
        elif a == "--surface" and i + 2 < len(argv):
            # --surface "BUILD" FILE: the build's name, then its output.
            args["builds"].append(argv[i + 1])
            args["surface"].append(argv[i + 2])
            i += 3
        else:
            raise SystemExit("usage: see the head of scripts/xhci-part-lists.py (%r)" % a)
    return args


def main(argv):
    if argv == ["--self-test"]:
        return self_test()
    if not argv:
        print(__doc__)
        return 1
    cmd = argv[0]
    args = parse(argv[1:])
    root = os.path.abspath(args["root"] or os.path.join(HERE, ".."))
    if cmd == "check":
        return run_check(root)
    if cmd in ("make", "compare"):
        if args["state"] is None or not args["surface"] or args["windows"] is None or args["core"] is None:
            print("xhci-part-lists: %s needs --state, --surface BUILD FILE, --windows and --core" % cmd)
            return 2
        try:
            if cmd == "make":
                e, s = build(root, args)
                for rel, text in ((ENTRIES, e), (STATE, s)):
                    with open(os.path.join(root, rel), "wb") as f:
                        f.write(text.encode("ascii"))
                print("xhci-part-lists: made %s and %s" % (ENTRIES, STATE))
                return run_check(root)
            diffs = compare(root, args)
        except (ValueError, OSError) as ex:
            print("ERROR: xhci-part-lists: %s" % ex)
            return 1
        for x in diffs:
            print("ERROR: " + x)
        if not diffs:
            print("OK: xHCI part lists: the same as the inventories make")
        return 1 if diffs else 0
    print(__doc__)
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
