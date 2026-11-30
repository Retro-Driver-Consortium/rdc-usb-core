#!/usr/bin/env python3
"""objcompare.py - whether two builds of src/ are the same code (design
record 0056, section 7, "Same"): every object of scripts/build-usb.ps1, unit
by unit and kit by kit, compared section by section, relocations included,
time stamps and debug records aside.

    python scripts/objcompare.py --base-rev REV [--work DIR] [--kit K,K]
        builds REV (its scripts, src and tests, out of git) and this tree
        with their own scripts/build-usb.ps1, then compares. The kits are
        found as build-usb.ps1 finds them; one not found fails the build.
    python scripts/objcompare.py BASE NEW [--kit K,K]
        compares two output folders of build-usb.ps1 made before (-Out)
    python scripts/objcompare.py --self-test

The units compared are the ones under src/ that build-usb.ps1 names, in both
trees: a unit of one tree alone is a difference. Units of tests/compile are
not compared. --leave-out U,U leaves the units named (by their names less
.c) out of both trees' lists, each named in the output: for a change that
moves code out of one unit into a new one, whose two objects differ by
design (design record 0060, step 2a: usblogx and usblogw). Exit 0 when every object of every kit is the same; 1
otherwise.

What is compared, and what is not:

  COFF (nt4, w2k, wdk71). The machine. Every section in order but .debug*: its name, its
  characteristics, its size, its bytes, its relocations (offset, type and
  target), and its COMDAT selection with the section it goes with. A
  target that is external is its name; any other is the section and the
  offset it lies at, since the compilers number their private names ($SG
  and the like) by a counter that a declaration moves and an object's code
  does not depend on. The external symbols, defined and undefined, as a
  set: name, section, offset, type. Not compared: the header's time stamp,
  the .file symbol, the order and names of private symbols, a COMDAT's
  checksum (a function of the bytes).

  OMF (ow). Every segment in order: its names, attributes, length, its
  bytes as laid at their offsets (however the records cut them), and its
  fixups by absolute offset, with their frame and target by name. The
  groups, externals and publics by name. COMENT records as they stand. Not
  compared: THEADR (the source's path), the dependency COMENT (class E9:
  each header's path and time stamp), line numbers, the numbering of the
  externals.

  A record or a form this file does not know is an error, never passed over.

Python 3, standard library only.
"""

import argparse
import io
import os
import re
import struct
import subprocess
import sys
import tarfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.normpath(os.path.join(HERE, ".."))
KITS = ("nt4", "w2k", "wdk71", "ow")
MAX_SHOWN = 6


class ObjError(Exception):
    pass


# ---- COFF ---------------------------------------------------------------

MACHINES = (0x14C, 0x8664)
SCN_LNK_COMDAT = 0x1000
SCN_NRELOC_OVFL = 0x01000000
SCN_UNINIT = 0x80
C_EXT, C_STAT, C_FILE, C_WEAK = 2, 3, 103, 105


def coff_parse(b):
    """(sections, externals): each section a dict of what is compared."""
    try:
        return coff_parse_checked(b)
    except struct.error:
        raise ObjError("a COFF structure runs past the end of the object")


def coff_parse_checked(b):
    mach, nsec, _, psym, nsym, optsz, _ = struct.unpack_from("<HHIIIHH", b, 0)
    if mach not in MACHINES:
        raise ObjError("not a COFF object of a known machine (%04x)" % mach)
    strtab = psym + nsym * 18

    def name_of(raw):
        if raw[:4] == b"\0\0\0\0":
            off = strtab + struct.unpack("<I", raw[4:])[0]
            return b[off:b.index(b"\0", off)].decode("latin-1")
        return raw.rstrip(b"\0").decode("latin-1")

    heads = []
    for i in range(nsec):
        raw = b[20 + optsz + i * 40:20 + optsz + i * 40 + 40]
        nm = raw[:8].rstrip(b"\0").decode("latin-1")
        if nm.startswith("/"):
            off = strtab + int(nm[1:])
            nm = b[off:b.index(b"\0", off)].decode("latin-1")
        vsize, va, size, pdata, preloc, _, nreloc, _, chars = struct.unpack_from("<IIIIIIHHI", raw, 8)
        if chars & SCN_NRELOC_OVFL:
            raise ObjError("section %s: more relocations than a header counts" % nm)
        heads.append((nm, vsize, va, size, pdata, preloc, nreloc, chars))
    kept = {}                           # section number (1-based) -> index among the compared
    for i, h in enumerate(heads, 1):
        if not h[0].startswith(".debug"):
            kept[i] = len(kept)

    syms = {}
    externals = []
    comdat = {}
    i = 0
    while i < nsym:
        off = psym + i * 18
        nm = name_of(b[off:off + 8])
        val, sec, typ, cls, naux = struct.unpack_from("<IhHBB", b, off + 8)
        syms[i] = (nm, val, sec, typ, cls)
        if cls == C_STAT and naux >= 1 and sec > 0 and val == 0 and nm == heads[sec - 1][0]:
            _, _, _, _, num, sel = struct.unpack_from("<IHHIHB", b, off + 18)
            comdat.setdefault(sec, (sel, num if sel == 5 else 0))
        if cls == C_WEAK:
            externals.append((nm, "weak", val, typ, b[off + 18:off + 18 + 8].hex()))
        elif cls == C_EXT:
            externals.append((nm, kept.get(sec, sec) if sec > 0 else "s%d" % sec, val, typ, ""))
        elif cls == C_FILE:
            pass
        i += 1 + naux

    def target(k):
        if k not in syms:
            raise ObjError("a relocation names a symbol that is not there")
        nm, val, sec, typ, cls = syms[k]
        if cls in (C_EXT, C_WEAK):
            return ("external", nm)
        if sec > 0:
            if sec not in kept:
                raise ObjError("a relocation into a debug section")
            return ("section", kept[sec], val)
        return ("absolute", sec, val)

    sections = []
    for i, (nm, vsize, va, size, pdata, preloc, nreloc, chars) in enumerate(heads, 1):
        if i not in kept:
            continue
        data = b""
        if size and not chars & SCN_UNINIT:
            data = b[pdata:pdata + size]
            if len(data) != size:
                raise ObjError("section %s: its bytes run past the end" % nm)
        rel = []
        for k in range(nreloc):
            at, sym, typ = struct.unpack_from("<IIH", b, preloc + k * 10)
            rel.append((at, typ, target(sym)))
        sel = comdat.get(i, (0, 0)) if chars & SCN_LNK_COMDAT else (0, 0)
        if sel[1]:
            sel = (sel[0], kept.get(sel[1], "debug"))
        sections.append({"name": nm, "characteristics": chars, "size": size, "bytes": data,
                         "relocations": sorted(rel, key=repr), "comdat": sel})
    return sections, sorted(externals, key=repr)


# ---- OMF ----------------------------------------------------------------

class Omf:
    def __init__(self, b):
        self.b = b
        self.lnames = [None]
        self.segs = [None]
        self.groups = [None]
        self.exts = [None]
        self.publics = []
        self.coments = []
        self.other = []
        self.data = {}                  # segment or comdat key -> list of (offset, bytes)
        self.fixups = {}                # key -> list
        self.threads = {}
        self.last = None
        self.parse()

    @staticmethod
    def index(p, i):
        if i >= len(p):
            raise ObjError("an index runs past its record")
        if p[i] & 0x80:
            return ((p[i] & 0x7F) << 8) | p[i + 1], i + 2
        return p[i], i + 1

    @staticmethod
    def name(p, i):
        n = p[i]
        return p[i + 1:i + 1 + n].decode("latin-1"), i + 1 + n

    def entry(self, table, k, what):
        if k <= 0 or k >= len(table):
            raise ObjError("%s index %d is not there" % (what, k))
        return table[k]

    def seg_key(self, k):
        self.entry(self.segs, k, "segment")
        return ("segment", k)

    def parse(self):
        b, i, ended = self.b, 0, False
        while i < len(b) and not ended:
            if i + 3 > len(b):
                raise ObjError("a record runs past the end")
            t = b[i]
            n = struct.unpack_from("<H", b, i + 1)[0]
            if n < 1 or i + 3 + n > len(b):
                raise ObjError("a record runs past the end")
            p = b[i + 3:i + 3 + n - 1]
            i += 3 + n
            try:
                ended = self.record(t, p)
            except (IndexError, struct.error):
                raise ObjError("a record of type %02x is cut short" % t)
        if not ended:
            raise ObjError("no MODEND")

    def record(self, t, p):
        wide = t & 1
        w, fmt = (4, "<I") if wide else (2, "<H")
        k = t & 0xFE
        if k in (0x80, 0x82, 0x94):     # THEADR, LHEADR, LINNUM
            return False
        if k == 0x88:                   # COMENT
            if p[1] != 0xE9:
                self.coments.append(bytes(p))
            return False
        if k in (0x96, 0xCA):           # LNAMES, LLNAMES
            i = 0
            while i < len(p):
                nm, i = self.name(p, i)
                self.lnames.append(nm)
            return False
        if k == 0x98:                   # SEGDEF
            acbp, i = p[0], 1
            frame = b""
            if acbp >> 5 == 0:
                frame, i = bytes(p[1:4]), 4
            length = struct.unpack_from(fmt, p, i)[0]
            i += w
            names = []
            for _ in range(3):
                x, i = self.index(p, i)
                names.append(self.lnames[x] if x else "")
            self.segs.append((tuple(names), acbp, wide, frame, length))
            return False
        if k == 0x9A:                   # GRPDEF
            x, i = self.index(p, 0)
            parts = []
            while i < len(p):
                kind = p[i]
                y, i = self.index(p, i + 1)
                parts.append((kind, y))
            self.groups.append((self.lnames[x], tuple(parts)))
            return False
        if k in (0x8C, 0xB4):           # EXTDEF, LEXTDEF
            i = 0
            while i < len(p):
                nm, i = self.name(p, i)
                _, i = self.index(p, i)
                self.exts.append(("local" if k == 0xB4 else "external", nm))
            return False
        if k == 0xBC:                   # CEXTDEF
            i = 0
            while i < len(p):
                x, i = self.index(p, i)
                _, i = self.index(p, i)
                self.exts.append(("comdat", self.entry(self.lnames, x, "name")))
            return False
        if k in (0xB0, 0xB8):           # COMDEF, LCOMDEF
            raise ObjError("a communal variable (COMDEF), which no unit of src/ has")
        if k in (0x90, 0xB6):           # PUBDEF, LPUBDEF
            g, i = self.index(p, 0)
            s, i = self.index(p, i)
            frame = 0
            if s == 0:
                frame = struct.unpack_from("<H", p, i)[0]
                i += 2
            while i < len(p):
                nm, i = self.name(p, i)
                off = struct.unpack_from(fmt, p, i)[0]
                _, i = self.index(p, i + w)
                self.publics.append((nm, "local" if k == 0xB6 else "public", g, s, frame, off))
            return False
        if k in (0xA0, 0xA2):           # LEDATA, LIDATA
            s, i = self.index(p, 0)
            off = struct.unpack_from(fmt, p, i)[0]
            key = self.seg_key(s)
            if k == 0xA0:
                self.data.setdefault(key, []).append((off, bytes(p[i + w:])))
                self.last = (key, off)
            else:
                key = ("iterated", s, off, bytes(p[i + w:]))
                self.data.setdefault(key, [])
                self.last = (key, 0)
            return False
        if k == 0xC2:                   # COMDAT
            flags, attr, align = p[0], p[1], p[2]
            off = struct.unpack_from(fmt, p, 3)[0]
            _, i = self.index(p, 3 + w)
            base = ()
            if attr & 0x0F == 0:
                g, i = self.index(p, i)
                s, i = self.index(p, i)
                if s == 0:
                    i += 2
                base = (g, s)
            x, i = self.index(p, i)
            key = ("comdat", self.entry(self.lnames, x, "name"), flags & ~1, attr, align, base, wide)
            if flags & 2:
                key = key + (off, bytes(p[i:]))
                self.data.setdefault(key, [])
                self.last = (key, 0)
            else:
                self.data.setdefault(key, []).append((off, bytes(p[i:])))
                self.last = (key, off)
            return False
        if k == 0x9C:                   # FIXUPP
            self.fixupp(p, w, fmt)
            return False
        if k == 0x8A:                   # MODEND
            if p[0] & 0x40:
                self.other.append(("start", bytes(p)))
            return True
        raise ObjError("a record of type %02x, which this comparison does not know" % t)

    def datum(self, method, x):
        """What a frame or target method and its index name."""
        if method == 0:
            return ("segment", x, self.entry(self.segs, x, "segment")[0])
        if method == 1:
            return ("group", self.entry(self.groups, x, "group")[0])
        if method == 2:
            return self.entry(self.exts, x, "external")
        return ("method", method, x)

    def fixupp(self, p, w, fmt):
        i = 0
        while i < len(p):
            c = p[i]
            if not c & 0x80:            # THREAD
                method = (c >> 2) & 7
                i += 1
                x = None
                if c & 0x40:
                    if method < 3:
                        x, i = self.index(p, i)
                else:
                    method &= 3
                    x, i = self.index(p, i)
                self.threads[(bool(c & 0x40), c & 3)] = (method, x)
                continue
            if self.last is None:
                raise ObjError("a fixup before any data")
            at = ((c & 3) << 8) | p[i + 1]
            fix = p[i + 2]
            i += 3
            if fix & 0x80:
                fm, fx = self.threads[(True, (fix >> 4) & 3)]
            else:
                fm, fx = (fix >> 4) & 7, None
                if fm < 3:
                    fx, i = self.index(p, i)
            if fix & 8:
                tm, tx = self.threads[(False, fix & 3)]
            else:
                tm = fix & 3
                tx, i = self.index(p, i)
            disp = 0
            if not fix & 4:
                disp = struct.unpack_from(fmt, p, i)[0]
                i += w
            frame = self.datum(fm, fx) if fm < 3 else ("method", fm)
            key, base = self.last
            self.fixups.setdefault(key, []).append(
                (base + at, (c >> 2) & 0x1F, frame, self.datum(tm, tx), disp))

    def laid(self, key):
        """The bytes of a segment as runs at their offsets."""
        runs = []
        for off, d in sorted(self.data.get(key, []), key=lambda r: r[0]):
            if not d:
                continue
            if runs and off < runs[-1][0] + len(runs[-1][1]):
                raise ObjError("data laid twice at one offset")
            if runs and off == runs[-1][0] + len(runs[-1][1]):
                runs[-1] = (runs[-1][0], runs[-1][1] + d)
            else:
                runs.append((off, d))
        return runs


def omf_parse(b):
    o = Omf(b)
    sections = []
    for k in range(1, len(o.segs)):
        names, acbp, wide, frame, length = o.segs[k]
        key = ("segment", k)
        sections.append({"name": "/".join(names), "characteristics": (acbp, wide, frame), "size": length,
                         "bytes": o.laid(key),
                         "relocations": sorted(o.fixups.get(key, []), key=repr), "comdat": ()})
    for key in sorted([k for k in o.data if k[0] != "segment"], key=repr):
        sections.append({"name": repr(key[:2]), "characteristics": key, "size": 0, "bytes": o.laid(key),
                         "relocations": sorted(o.fixups.get(key, []), key=repr), "comdat": ()})
    externals = sorted([("ext",) + e for e in o.exts[1:]] + [("pub",) + x for x in o.publics]
                       + [("grp",) + g for g in o.groups[1:]] + o.other, key=repr)
    return sections, externals + [("coment", c) for c in o.coments]


# ---- the comparison -----------------------------------------------------

def parse(b):
    if len(b) >= 2 and b[0] == 0x80:
        return ("OMF",) + omf_parse(b)
    if len(b) >= 20:
        return ("COFF of machine %04x" % struct.unpack_from("<H", b, 0)[0],) + coff_parse(b)
    raise ObjError("not an object")


def first_byte(a, b):
    if isinstance(a, bytes):
        for i in range(min(len(a), len(b))):
            if a[i] != b[i]:
                return "at offset %x, %02x and %02x" % (i, a[i], b[i])
        return "%d bytes and %d" % (len(a), len(b))
    for (oa, da), (ob, db) in zip(a, b):
        if oa != ob:
            return "a run at %x and at %x" % (oa, ob)
        if da != db:
            return first_byte(da, db)
    return "%d runs and %d" % (len(a), len(b))


def differences(a, b):
    """What differs between two objects' bytes, as lines; [] when the same."""
    fa, sa, xa = parse(a)
    fb, sb, xb = parse(b)
    if fa != fb:
        return ["%s and %s" % (fa, fb)]
    out = []
    if [s["name"] for s in sa] != [s["name"] for s in sb]:
        out.append("sections: %s and %s" % (" ".join(s["name"] for s in sa), " ".join(s["name"] for s in sb)))
        return out
    for i, (x, y) in enumerate(zip(sa, sb)):
        where = "section %d %s" % (i, x["name"])
        for f in ("characteristics", "size", "comdat"):
            if x[f] != y[f]:
                out.append("%s: %s %r and %r" % (where, f, x[f], y[f]))
        if x["bytes"] != y["bytes"]:
            out.append("%s: bytes differ, %s" % (where, first_byte(x["bytes"], y["bytes"])))
        if x["relocations"] != y["relocations"]:
            only = [r for r in x["relocations"] if r not in y["relocations"]]
            new = [r for r in y["relocations"] if r not in x["relocations"]]
            out.append("%s: relocations, %d and %d; first only %r and %r"
                       % (where, len(x["relocations"]), len(y["relocations"]), only[:1], new[:1]))
    if xa != xb:
        only = [e for e in xa if e not in xb]
        new = [e for e in xb if e not in xa]
        out.append("symbols, %d and %d; first only %r and %r" % (len(xa), len(xb), only[:1], new[:1]))
    return out


def units_of(tree):
    with open(os.path.join(tree, "scripts", "build-usb.ps1"), "r", encoding="ascii") as f:
        text = f.read()
    m = re.search(r"\$Units\s*=\s*@\((.*?)\n\)", text, re.S)
    if not m:
        raise ObjError("no $Units in %s's build-usb.ps1" % tree)
    return re.findall(r'"src\\[^"]*?([^"\\]+)\.c"', m.group(1))


def leave_out(units, names):
    """units less the names given, in their order."""
    return [u for u in units if u not in names]


def compare_dirs(base, new, base_units, new_units, kits, left=()):
    bad = 0
    same = 0
    for u in sorted(left):
        print("LEFT OUT: %s.c, by --leave-out" % u)
    base_units = leave_out(base_units, left)
    new_units = leave_out(new_units, left)
    for u in sorted(set(base_units) ^ set(new_units)):
        print("DIFFERENT: %s.c is a unit of one tree alone" % u)
        bad += 1
    units = [u for u in new_units if u in base_units]
    if not units:
        print("FAIL: no unit to compare")
        return 1
    for k in kits:
        for u in units:
            pa, pb = os.path.join(base, k, u + ".obj"), os.path.join(new, k, u + ".obj")
            try:
                with open(pa, "rb") as f:
                    a = f.read()
                with open(pb, "rb") as f:
                    b = f.read()
                diff = differences(a, b)
            except (OSError, ObjError) as e:
                diff = ["not compared: %s" % e]
            if diff:
                bad += 1
                print("DIFFERENT: %s %s.obj" % (k, u))
                for d in diff[:MAX_SHOWN]:
                    print("    " + d)
            else:
                same += 1
    print("objcompare: %d units, %d kits (%s): %d objects the same, %d differences"
          % (len(units), len(kits), " ".join(kits), same, bad))
    return 1 if bad else 0


# The kits as build-usb.ps1 finds them: the environment variable, else the kit linked
# into this tree's tools folder (docs/build-and-test.md). A tree built from an earlier
# commit has no such fallback of its own, so the answer is given to it in its environment.
KIT_TOOLS = (("RDCU_MSVC6", ("MSVC600", "msvc6"), ("VC98", "BIN", "CL.EXE")),
             ("WATCOM", ("watcom",), ()),
             ("RDCU_NT4DDK", ("nt4ddk",), ("inc",)),
             ("RDCU_W2KDDK", ("ntddk",), ("inc", "ddk")),
             ("RDCU_WDK71", ("WinDDK71",), ("bin", "x86", "amd64", "cl.exe")))


def kit_env():
    env = dict(os.environ)
    for var, names, probe in KIT_TOOLS:
        if env.get(var):
            continue
        for n in names:
            d = os.path.join(REPO_ROOT, "tools", n)
            if os.path.exists(os.path.join(d, *probe)):
                env[var] = d
                break
    return env


def build(tree, out, kits):
    script = os.path.join(tree, "scripts", "build-usb.ps1")
    # -Command, not -File: an array parameter takes one value from -File.
    # A script that throws or does not parse leaves no exit code of its own.
    cmd = "$global:LASTEXITCODE = 1; try { & '%s' -Kit %s -Out '%s' } catch { $_; exit 1 }; exit $LASTEXITCODE" % (script.replace("'", "''"), ",".join(kits),
                                                          out.replace("'", "''"))
    p = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-Command", cmd],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=kit_env())
    if p.returncode != 0:
        sys.stdout.write(p.stdout.decode("latin-1"))
        raise ObjError("build-usb.ps1 of %s failed (exit %d)" % (tree, p.returncode))


def run_base_rev(args, kits):
    work = os.path.abspath(args.work or os.path.join(REPO_ROOT, "out", "objcompare"))
    commit = subprocess.run(["git", "-C", REPO_ROOT, "rev-parse", "--verify", args.base_rev + "^{commit}"],
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE).stdout.decode().strip()
    if not commit:
        raise ObjError("no commit %s" % args.base_rev)
    work = os.path.join(work, commit[:12])
    tree = os.path.join(work, "tree")
    tar = subprocess.run(["git", "-C", REPO_ROOT, "archive", "--format=tar", commit, "scripts", "src", "tests"],
                         stdout=subprocess.PIPE, check=True).stdout
    os.makedirs(tree, exist_ok=True)
    with tarfile.open(fileobj=io.BytesIO(tar)) as t:
        if hasattr(tarfile, "data_filter"):
            t.extractall(tree, filter="data")
        else:
            t.extractall(tree)
    base, new = os.path.join(work, "base"), os.path.join(work, "new")
    # What an earlier run left is never compared.
    for d in (base, new):
        for k in KITS:
            for u in set(units_of(tree)) | set(units_of(REPO_ROOT)):
                p = os.path.join(d, k, u + ".obj")
                if os.path.exists(p):
                    os.remove(p)
    print("building the base, %s" % commit)
    build(tree, base, kits)
    print("building this tree")
    build(REPO_ROOT, new, kits)
    return compare_dirs(base, new, units_of(tree), units_of(REPO_ROOT), kits, args.leave_out)


# ---- the self-test ------------------------------------------------------

def mk_coff(text=b"\xe8\0\0\0\0\xc3", rel=((1, 0x14, 2),), ext=b"_OsLock@0", priv=b"$SG10", stamp=1, sdata=b"abcd",
            pval=0, flags=0x60000020, debug=b"path one", order=False, comdat=None):
    """A small x86 object: .text, .data, .debug$S; symbols 0 .text's, 2 the
    undefined external, 3 a private name in .data, 4 the public function."""
    secs = [(b".text", text, rel, flags), (b".data", sdata, (), 0xC0000040), (b".debug$S", debug, (), 0x42000040)]
    if order:
        secs = [secs[2], secs[0], secs[1]]
    num = {s[0]: i for i, s in enumerate(secs, 1)}
    body, heads = b"", b""
    pos = 20 + 40 * len(secs)
    for nm, d, r, c in secs:
        pd = pos + len(body)
        body += d
        pr = pos + len(body)
        for at, t, s in r:
            body += struct.pack("<IIH", at, s, t)
        heads += nm.ljust(8, b"\0") + struct.pack("<IIIIIIHHI", 0, 0, len(d), pd, pr if r else 0, 0, len(r), 0, c)
    names = b""

    def sym(n, val, sec, typ, cls, aux=b""):
        nonlocal names
        if len(n) > 8:
            raw = struct.pack("<II", 0, 4 + len(names))
            names += n + b"\0"
        else:
            raw = n.ljust(8, b"\0")
        return raw + struct.pack("<IhHBB", val, sec, typ, cls, len(aux) // 18) + aux
    aux = struct.pack("<IHHIHB", len(text), len(rel), 0, 0, 0, comdat or 0).ljust(18, b"\0")
    st = sym(b".text", 0, num[b".text"], 0, C_STAT, aux) + sym(ext, 0, 0, 0x20, C_EXT)
    st += sym(priv, pval, num[b".data"], 0, C_STAT) + sym(b"_Fn@0", 0, num[b".text"], 0x20, C_EXT)
    return (struct.pack("<HHIIIHH", 0x14C, len(secs), stamp, pos + len(body), 5, 0, 0) + heads + body + st
            + struct.pack("<I", 4 + len(names)) + names)


def rec(t, p):
    r = struct.pack("<BH", t, len(p) + 1) + p
    return r + bytes([(-sum(r)) & 0xFF])


def pstr(s):
    return bytes([len(s)]) + s


def mk_omf(code=b"\xe8\0\0\0\0\xc3\x90\x90", cut=8, exts=(b"OsLock_", b"OsUnlock_"), fix=((1, b"OsLock_"),),
           path=b"a.c", stamp=b"1234", pub=0, disp=0, tail=b"", kind=0x21):
    """A 32-bit object: one code segment, its bytes in records cut at cut."""
    b = rec(0x80, pstr(path)) + rec(0x88, b"\x80\x9b3fOpd") + rec(0x88, b"\x80\xe9" + stamp + pstr(path))
    b += rec(0x96, pstr(b"") + pstr(b"_TEXT") + pstr(b"CODE"))
    b += rec(0x99, bytes([0xA9]) + struct.pack("<I", len(code)) + b"\x02\x03\x01")
    b += rec(0x8C, b"".join(pstr(e) + b"\0" for e in exts))
    b += rec(0x91, b"\0\x01" + pstr(b"Fn_") + struct.pack("<I", pub) + b"\0")
    for at in range(0, len(code), cut):
        part = code[at:at + cut]
        b += rec(0xA1, b"\x01" + struct.pack("<I", at) + part)
        fs = b""
        for off, nm in fix:
            if at <= off < at + cut:
                # self relative 32-bit offset (location 9); frame by target, target an external
                fs += bytes([0x80 | (9 << 2) | ((off - at) >> 8), (off - at) & 0xFF])
                fs += bytes([0x52 if disp else 0x56, exts.index(nm) + 1])
                if disp:
                    fs += struct.pack("<I", disp)
        if fs:
            b += rec(0x9D, fs)
    return b + tail + rec(0x8A, b"\0")


def self_test():
    cases = []

    def case(what, a, b, same):
        cases.append((what, a, b, same))
    c = mk_coff()
    case("COFF, itself", c, c, True)
    case("COFF, another time stamp", c, mk_coff(stamp=99), True)
    case("COFF, another debug section", c, mk_coff(debug=b"a path of another length"), True)
    case("COFF, the debug section first, the others renumbered", c, mk_coff(order=True), True)
    case("COFF, a private symbol renumbered", c, mk_coff(priv=b"$SG11"), True)
    case("COFF, a changed byte in the code", c, mk_coff(text=b"\xe8\0\0\0\0\xc2"), False)
    case("COFF, a changed byte in the data", c, mk_coff(sdata=b"abce"), False)
    case("COFF, a byte more in the code", c, mk_coff(text=b"\xe8\0\0\0\0\xc3\x90"), False)
    case("COFF, an added relocation", c, mk_coff(rel=((1, 0x14, 2), (2, 6, 2))), False)
    case("COFF, a relocation removed", c, mk_coff(rel=()), False)
    case("COFF, a relocation moved", c, mk_coff(rel=((2, 0x14, 2),)), False)
    case("COFF, a relocation of another type", c, mk_coff(rel=((1, 6, 2),)), False)
    case("COFF, a relocation to another symbol", c, mk_coff(rel=((1, 0x14, 3),)), False)
    case("COFF, another external called", c, mk_coff(ext=b"_OsUnlock@4"), False)
    p = mk_coff(rel=((1, 0x14, 3),))
    case("COFF, a private target's name alone", p, mk_coff(rel=((1, 0x14, 3),), priv=b"$SG77"), True)
    case("COFF, a private target's offset", p, mk_coff(rel=((1, 0x14, 3),), pval=2), False)
    case("COFF, the other known machine", c, bytes([0x64, 0x86]) + c[2:], False)
    case("COFF, a section's characteristics", c, mk_coff(flags=0x60100020), False)
    d = mk_coff(flags=0x60001020, comdat=1)
    case("COFF, a COMDAT's selection", d, mk_coff(flags=0x60001020, comdat=2), False)
    o = mk_omf()
    case("OMF, itself", o, o, True)
    case("OMF, another source path and header time", o, mk_omf(path=b"e:\\x\\a.c", stamp=b"5678"), True)
    case("OMF, its data cut into other records", o, mk_omf(cut=5), True)
    case("OMF, its externals in another order", o, mk_omf(exts=(b"OsUnlock_", b"OsLock_")), True)
    case("OMF, a changed byte", o, mk_omf(code=b"\xe8\0\0\0\0\xc2\x90\x90"), False)
    case("OMF, a byte more", o, mk_omf(code=b"\xe8\0\0\0\0\xc3\x90\x90\x90", cut=9), False)
    case("OMF, an added fixup", o, mk_omf(fix=((1, b"OsLock_"), (2, b"OsLock_"))), False)
    case("OMF, a fixup removed", o, mk_omf(fix=()), False)
    case("OMF, a fixup moved", o, mk_omf(fix=((2, b"OsLock_"),)), False)
    case("OMF, a fixup to another external", o, mk_omf(fix=((1, b"OsUnlock_"),)), False)
    case("OMF, a fixup's displacement", o, mk_omf(disp=4), False)
    case("OMF, an external more", o, mk_omf(exts=(b"OsLock_", b"OsUnlock_", b"OsTimeMs_")), False)
    case("OMF, a public moved", o, mk_omf(pub=1), False)
    case("OMF, a COMENT more", o, mk_omf(tail=rec(0x88, b"\x80\xfeX")), False)
    case("COFF against OMF", c, o, False)
    failed = 0
    for what, a, b, same in cases:
        got = differences(a, b)
        if (not got) != same or (not differences(b, a)) != same:
            print("FAILED: %s: %s" % (what, got or "no difference found"))
            failed += 1
    refused = [("OMF, a record not known", mk_omf(tail=rec(0xC6, b"\x01a\x01b"))),
               ("OMF, no MODEND", mk_omf()[:-5]),
               ("OMF, a record past the end", mk_omf()[:-1]),
               ("OMF, data laid twice", mk_omf(tail=rec(0xA1, b"\x01" + struct.pack("<I", 0) + b"\x90"))),
               ("COFF, another machine", b"\x00\x02" + c[2:]),
               ("COFF, cut short", c[:40]),
               ("COFF, a relocation to no symbol", mk_coff(rel=((1, 0x14, 40),))),
               ("an empty file", b"")]
    for what, b in refused:
        try:
            parse(b)
            print("FAILED: %s: not refused" % what)
            failed += 1
        except ObjError:
            pass
    # The units, and a folder with an object missing.
    n = len(cases) + len(refused)
    units = units_of(REPO_ROOT)
    n += 2
    if "usbxfer" not in units or "seam_alone" in units:
        print("FAILED: the units of build-usb.ps1: %s" % " ".join(units))
        failed += 1
    out, sys.stdout = sys.stdout, io.StringIO()
    try:
        rc = compare_dirs(os.path.join(HERE, "none"), os.path.join(HERE, "none"), units, units, ["ow"])
    finally:
        sys.stdout = out
    if rc == 0:
        print("FAILED: objects that are not there taken as the same")
        failed += 1
    # --leave-out: a unit of one tree alone, left out, is no difference
    n += 2
    if leave_out(["usblogx", "usblogw", "usbxfer"], ["usblogw", "usblogx"]) != ["usbxfer"]:
        print("FAILED: leave_out")
        failed += 1
    out, sys.stdout = sys.stdout, io.StringIO()
    try:
        compare_dirs(os.path.join(HERE, "none"), os.path.join(HERE, "none"), units, units + ["usblogw"], ["ow"],
                     ["usblogw"])
        said = sys.stdout.getvalue()
    finally:
        sys.stdout = out
    if "unit of one tree alone" in said or "LEFT OUT: usblogw.c" not in said:
        print("FAILED: a unit left out still compared")
        failed += 1
    print("objcompare self-test: %d cases, %d failed" % (n, failed))
    return 1 if failed else 0


def main():
    ap = argparse.ArgumentParser(description="two builds of src/ compared object by object")
    ap.add_argument("base", nargs="?")
    ap.add_argument("new", nargs="?")
    ap.add_argument("--base-rev")
    ap.add_argument("--work")
    ap.add_argument("--kit", default=",".join(KITS))
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("--leave-out", default="")
    args = ap.parse_args()
    args.leave_out = [u for u in args.leave_out.split(",") if u]
    if args.self_test:
        return self_test()
    kits = args.kit.split(",")
    for k in kits:
        if k not in KITS:
            ap.error("no kit %s" % k)
    try:
        if args.base_rev:
            return run_base_rev(args, kits)
        if not args.base or not args.new:
            ap.error("BASE and NEW, or --base-rev, or --self-test")
        u = units_of(REPO_ROOT)
        return compare_dirs(args.base, args.new, u, u, kits, args.leave_out)
    except ObjError as e:
        print("FAIL: %s" % e)
        return 1


if __name__ == "__main__":
    sys.exit(main())
