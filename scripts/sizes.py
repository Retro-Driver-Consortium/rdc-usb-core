#!/usr/bin/env python3
"""sizes.py - the sizes of each core under src/ (roadmap task 6.3).

Reads what the build has made and prints, per core (src/common, UHCI, OHCI,
EHCI):

  code, read-only data, data and BSS of its objects, per toolchain:
      MSVC 6.0 with the NT 4.0 DDK's flags (nt4) and WDK 7.1 for amd64
      (wdk71), from the COFF objects of scripts/build-usb.ps1 (out/usb/<kit>,
      every section summed by its characteristics, a communal variable
      counted as BSS); Open Watcom 2 (ow), from its OMF objects (SEGDEF by
      class, COMDEF as BSS)
  the controller's state and the memory a controller takes: the "size"
      lines the host tests print (scripts/test-usb.ps1, out/usb-test/msvc6):
      the controller's structure, what the start and each kind of pipe take
      with OsAlloc and from the DMA pool, each request at its pool class,
      printed by each core's contract suite of task 2.3-2 (design record
      0056; test_uhci_ctsched, test_ohci_ctsched, test_ehci_ctsched)
  the deepest stack, from the assembly listings of the MSVC kits (-FAs,
      written by build-usb.ps1 beside each object): each function's frame
      followed through its control flow (push, pop, sub/add of the stack
      pointer, a stdcall callee popping its arguments as its decorated name
      says), each call adding its callee's deepest and a jump to another
      function (a tail call) its deepest less the return address it reuses;
      a call through an HCD_OPS member reaches the core's function in that
      slot, any other call through a pointer the functions stored into that
      member; the host's services (Os*) count nothing, being the host's. A
      call or jump whose targets are not known is reported as incomplete:
      its callee counted as nothing, and for an x86 call the bytes pushed
      for it taken as its arguments (those pushed since the last call, the
      prologue's saved registers apart; none when the caller pops them).
      Reported per core: the deepest path from any public function of
      src/common or the core, and from UsbInterruptAll (interrupt level).

  python scripts/sizes.py [--usb DIR] [--tests DIR] [--kit nt4,wdk71,ow]
  python scripts/sizes.py --self-test

Run after scripts/build-usb.ps1 and scripts/test-usb.ps1. Python 3,
standard library only. Exit 0 when every figure was read (every host test
exiting 0 with every size line its core must print); 1 otherwise.
"""

import argparse
import os
import re
import shutil
import struct
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))

CORES = [
    ('common', ['dmapool', 'usbutil', 'usbhub', 'usbxfer', 'usbclass', 'usbenum', 'usbsched', 'rdcukept']),
    ('uhci', ['hcuhci']),
    ('ohci', ['hcohci']),
    ('ehci', ['hcehci']),
]
# The suites that printed the memory lines were the interim seam's and went
# with it (design record 0056, step 11); each core's contract suite of task
# 2.3-2 prints them again.
TESTS = {'uhci': 'test_uhci_ctsched', 'ohci': 'test_ohci_ctsched', 'ehci': 'test_ehci_ctsched'}
PIPES = ['mem-pipe-%s' % k for k in ('control', 'bulk', 'interrupt', 'isoch')] + \
        ['dma-pipe-%s' % k for k in ('control', 'bulk', 'interrupt', 'isoch')]
KEYS = {'uhci': ['state', 'mem-start', 'dma-start'] + PIPES,
        'ohci': ['state', 'mem-start', 'dma-start'] + PIPES,
        'ehci': ['state', 'mem-start', 'dma-start'] + PIPES}

# ---------------------------------------------------------------- COFF

SCN_CODE, SCN_IDATA, SCN_UDATA = 0x20, 0x40, 0x80
SCN_LNK_INFO, SCN_LNK_REMOVE, SCN_WRITE = 0x200, 0x800, 0x80000000


def coff_sizes(path):
    """code, rodata, data, bss of a COFF object."""
    b = open(path, 'rb').read()
    machine, nsec, _, symptr, nsym, opt, _ = struct.unpack_from('<HHIIIHH', b, 0)
    out = {'code': 0, 'rodata': 0, 'data': 0, 'bss': 0}
    for i in range(nsec):
        off = 20 + opt + 40 * i
        name = b[off:off + 8].rstrip(b'\0').decode('latin-1')
        size = struct.unpack_from('<I', b, off + 16)[0]
        ch = struct.unpack_from('<I', b, off + 36)[0]
        if ch & (SCN_LNK_INFO | SCN_LNK_REMOVE) or name.startswith('.debug'):
            continue
        if name in ('.pdata', '.xdata'):
            continue                    # amd64 unwind tables
        if ch & SCN_CODE:
            out['code'] += size
        elif ch & SCN_UDATA:
            out['bss'] += size
        elif ch & SCN_IDATA:
            out['data' if ch & SCN_WRITE else 'rodata'] += size
    # a communal variable: external, section 0, its size in Value
    i = 0
    while i < nsym:
        off = symptr + 18 * i
        value, secnum, _, cls, naux = struct.unpack_from('<IhHBB', b, off + 8)
        if cls == 2 and secnum == 0 and value > 0:
            out['bss'] += value
        i += 1 + naux
    return out


# ---------------------------------------------------------------- OMF

def omf_index(b, i):
    if b[i] & 0x80:
        return ((b[i] & 0x7F) << 8) | b[i + 1], i + 2
    return b[i], i + 1


def omf_comlen(b, i):
    v = b[i]
    if v <= 0x80:
        return v, i + 1
    n = {0x81: 2, 0x84: 3, 0x88: 4}[v]
    return int.from_bytes(b[i + 1:i + 1 + n], 'little'), i + 1 + n


def omf_sizes(path):
    """code, rodata, data, bss of an Open Watcom OMF object, by segment class."""
    b = open(path, 'rb').read()
    names = ['']
    out = {'code': 0, 'rodata': 0, 'data': 0, 'bss': 0}
    p = 0
    while p + 3 <= len(b):
        typ = b[p]
        ln = struct.unpack_from('<H', b, p + 1)[0]
        body = b[p + 3:p + 3 + ln - 1]
        if typ == 0x96:                 # LNAMES
            i = 0
            while i < len(body):
                n = body[i]
                names.append(body[i + 1:i + 1 + n].decode('latin-1'))
                i += 1 + n
        elif typ in (0x98, 0x99):       # SEGDEF
            acbp = body[0]
            i = 1
            if (acbp >> 5) == 0:
                i += 3
            if typ == 0x99:
                size = struct.unpack_from('<I', body, i)[0]
                i += 4
            else:
                size = struct.unpack_from('<H', body, i)[0]
                i += 2
            if acbp & 0x02:             # B: a segment of 64 KB (or 4 GB)
                size = 0x10000 if typ == 0x98 else 0x100000000
            _, i = omf_index(body, i)
            cls, i = omf_index(body, i)
            c = names[cls].upper()
            if c == 'CODE':
                out['code'] += size
            elif c == 'BSS':
                out['bss'] += size
            elif c == 'CONST':
                out['rodata'] += size
            elif c == 'DATA':
                out['data'] += size
        elif typ == 0xB0:               # COMDEF
            i = 0
            while i < len(body):
                n = body[i]
                i += 1 + n
                _, i = omf_index(body, i)
                kind = body[i]
                i += 1
                if kind == 0x61:        # FAR: count, element size
                    cnt, i = omf_comlen(body, i)
                    el, i = omf_comlen(body, i)
                    out['bss'] += cnt * el
                else:                   # NEAR: size
                    sz, i = omf_comlen(body, i)
                    out['bss'] += sz
        if typ == 0x8A or typ == 0x8B:  # MODEND
            break
        p += 3 + ln
    return out


# ---------------------------------------------------------------- stack

REG_SP = {'x86': 'esp', 'x64': 'rsp'}
WORD = {'x86': 4, 'x64': 8}
PROC = re.compile(r'^(\S+)\s+PROC\b')
ENDP = re.compile(r'^(\S+)\s+ENDP\b')
LABEL = re.compile(r'^(\$[A-Za-z0-9_@$?]+):')
INSN = re.compile(r'^\t([a-z][a-z0-9]*)\t?(.*?)\s*(?:;.*)?$')
FLAT = re.compile(r'FLAT:([A-Za-z_?@$][A-Za-z0-9_?@$]*)')
PUBLIC = re.compile(r'^PUBLIC\s+(\S+)')
DATA_REF = re.compile(r'\bD[DQ]\s+FLAT:')


def plain(name):
    """the C name of a decorated one: _Name@8 or _Name (x86), Name (amd64)."""
    n = name
    if n.startswith('_'):
        n = n[1:]
    return re.sub(r'@\d+$', '', n)


SOURCE = re.compile(r'^;\s+\d+\s+:(.*)$')
MEMBER = re.compile(r'->\s*([A-Za-z_]\w*)\s*\(')
TABLE = re.compile(r'^(\S+)\s+D[DQ]\s+(\S+)')
TABLE_MORE = re.compile(r'^\tD[DQ]\t(\S+)')
LOCAL_DATA = re.compile(r'^\t(D[BWDQ])\t(\S+)')
CANON = {}
for _r in ('ax', 'bx', 'cx', 'dx', 'si', 'di', 'bp'):
    for _n in ('e' + _r, 'r' + _r, _r):
        CANON[_n] = 'r' + _r
for _r in ('al', 'bl', 'cl', 'dl'):
    CANON[_r] = 'r' + _r[0] + 'x'
REGISTERS = set('eax ebx ecx edx esi edi ebp rax rbx rcx rdx rsi rdi rbp r8 r9 r10 r11 r12 r13 r14 r15 r8d r9d r10d r11d'.split())


def parse_listing(path, arch):
    """functions: name -> dict(insns, labels, public), each instruction
    (op, operands, the member a call through a pointer names in its source
    line, as in hc->Ops->Poll(hc)); the names whose address is taken; and
    the tables of function pointers named ...Ops, slot by slot."""
    funcs = {}
    taken = set()
    publics = set()
    tables = {}
    table = None
    cur = None
    last_label = None
    src = ''
    for raw in open(path, encoding='latin-1'):
        line = raw.rstrip('\n')
        m = PUBLIC.match(line)
        if m:
            publics.add(m.group(1))
            continue
        m = PROC.match(line)
        if m and not line.startswith(';'):
            cur = {'insns': [], 'labels': {}, 'data': {}}
            last_label = None
            funcs[m.group(1)] = cur
            src = ''
            continue
        m = ENDP.match(line)
        if m and cur is not None:
            cur = None
            continue
        m = SOURCE.match(line)
        if m:
            src += m.group(1) + '\n'
            continue
        if line.startswith(';'):
            continue
        for n in FLAT.findall(line):
            if 'OFFSET FLAT:' in line or DATA_REF.search(line):
                taken.add(n)
        m = TABLE.match(line)
        if m and plain(m.group(1)).endswith('Ops'):
            table = tables.setdefault(plain(m.group(1)), [])
            table.append(m.group(2))
            continue
        m = TABLE_MORE.match(line)
        if m and table is not None:
            table.append(m.group(1))
            continue
        table = None
        if cur is None:
            continue
        m = LABEL.match(line)
        if m:
            cur['labels'][m.group(1)] = len(cur['insns'])
            last_label = m.group(1)
            continue
        m = LOCAL_DATA.match(line)
        if m:
            # a local data label's entries (a jump table's DD $L..., its
            # index's DB n), kept by the label they follow
            if last_label is not None:
                cur['data'].setdefault(last_label, []).append(m.group(2))
            continue
        m = INSN.match(line)
        if m:
            last_label = None
            member = None
            target = m.group(2).strip()
            if m.group(1) == 'call' and (not re.match(r'^[A-Za-z_?@$][A-Za-z0-9_?@$]*$', target) or target in REGISTERS):
                # through a pointer: the member the source since the last
                # such call names last (a direct call in the same statement,
                # as in a ? f() : ops->g(), does not end the search)
                found = MEMBER.findall(src)
                member = found[-1] if found else None
                src = ''
            cur['insns'].append((m.group(1), m.group(2).strip(), member))
    for n, f in funcs.items():
        f['public'] = n in publics
    for k in tables:
        tables[k] = [e[len('FLAT:'):] if e.startswith('FLAT:') else None for e in tables[k]]
    return funcs, taken, tables


def ops_members():
    """HCD_OPS's members in order (src/include/usbnt.h), Name first."""
    text = open(os.path.join(ROOT, 'src', 'include', 'usbnt.h'), encoding='latin-1').read()
    body = re.search(r'typedef struct _HCD_OPS \{(.*?)\} HCD_OPS;', text, re.S).group(1)
    body = re.sub(r'/\*.*?\*/', '', body, flags=re.S)
    return ['Name'] + re.findall(r'\(\*\s*(\w+)\s*\)', body)


def assignments(units):
    """the member each function is stored into by an assignment in the C
    sources of the units (x.Complete = SyncDone): function -> members."""
    out = {}
    for u in units:
        for d in ('common', 'uhci', 'ohci', 'ehci'):
            p = os.path.join(ROOT, 'src', d, u + '.c')
            if os.path.exists(p):
                text = open(p, encoding='latin-1').read()
                for mem, fn in re.findall(r'(?:\.|->)\s*(\w+)\s*=\s*([A-Za-z_]\w*)\s*;', text):
                    out.setdefault(fn, set()).add(mem)
    return out


def imm(s):
    s = s.strip()
    m = re.match(r'^(-?)(\d+)$', s)
    if m:
        return int(s)
    m = re.match(r'^(-?)([0-9A-Fa-f]+)H$', s)
    if m:
        return int(m.group(1) + m.group(2), 16)
    return None


class Stack:
    def __init__(self, funcs, arch, indirect, external):
        self.f = funcs
        self.arch = arch
        self.indirect = indirect        # member -> the names a call through it may reach
        self.external = external        # names outside the units read: 0
        self.memo = {}
        self.busy = set()
        self.recursive = set()
        self.unknown = set()
        self.incomplete = set()
        self.notes = []

    def frame(self, name):
        """(deepest bytes from the call's return address down, path)."""
        if name in self.memo:
            return self.memo[name]
        if name not in self.f:
            self.unknown.add(name)
            return (0, [name])
        if name in self.busy:
            self.recursive.add(name)
            return (0, [name + ' (recursion)'])
        self.busy.add(name)
        r = self.walk(name)
        self.busy.discard(name)
        self.memo[name] = r
        return r

    def callees(self, operand, member):
        operand = operand.replace('SHORT ', '').strip()
        if re.match(r'^[A-Za-z_?@$][A-Za-z0-9_?@$]*$', operand) and operand not in REGISTERS:
            return [operand], False
        return self.indirect(member), True

    @staticmethod
    def table_jump(fn, i):
        """TRUE when the jump at instruction i of fn is proven to go through
        a table of fn's own labels; anything else is not proven. The table:
        a local data label of fn whose entries are all labels of fn (DD
        $L...). The jump: through memory naming that table
        (jmp DWORD PTR $L123[eax*4], MSVC's x86 table), or through a
        register whose last writer before the jump, within six
        instructions, is a load (mov, movsxd, movzx) from that table, with
        nothing writing the register in between but an add of a register
        loaded with lea OFFSET FLAT:__ImageBase, the amd64 table's entries
        being image-relative (mov eax, DWORD PTR $LN50@F[rcx+rax*4];
        add rax, rcx; jmp rax). A call in between clobbers it."""
        ins = fn['insns']
        t = ins[i][1].strip()

        def table(arg):
            m = re.search(r'(\$L[A-Za-z0-9_@?$]*)\[', arg)
            if m is None:
                return False
            entries = fn['data'].get(m.group(1))
            return bool(entries) and all(e in fn['labels'] for e in entries)

        if t not in REGISTERS:
            return table(t)
        reg = CANON.get(t, t)
        bases = set()
        for j in range(i - 1, max(-1, i - 7), -1):
            op, arg, member = ins[j]
            a = [x.strip() for x in arg.split(',')] if arg else []
            if op == 'call':
                return False
            if op == 'lea' and len(a) == 2 and a[1] == 'OFFSET FLAT:__ImageBase' and CANON.get(a[0], a[0]) in bases:
                bases.discard(CANON.get(a[0], a[0]))
                continue
            if not a or CANON.get(a[0], a[0]) != reg or op in ('cmp', 'test', 'push'):
                continue
            if op == 'add' and len(a) == 2 and a[1] in REGISTERS:
                bases.add(CANON.get(a[1], a[1]))
                continue
            if op in ('mov', 'movsxd', 'movzx') and len(a) == 2:
                if not table(a[1]):
                    return False
                # each register added to it loaded with __ImageBase before
                for k in range(j - 1, max(-1, j - 7), -1):
                    op2, arg2, member2 = ins[k]
                    b = [x.strip() for x in arg2.split(',')] if arg2 else []
                    if op2 == 'lea' and len(b) == 2 and b[1] == 'OFFSET FLAT:__ImageBase':
                        bases.discard(CANON.get(b[0], b[0]))
                return not bases
            return False
        return False

    def walk(self, name):
        fn = self.f[name]
        ins = fn['insns']
        labels = fn['labels']
        w = WORD[self.arch]
        sp = REG_SP[self.arch]
        best = (w, [name])
        depth_at = {}
        grown = {}
        # the prologue: the leading pushes of callee-saved registers (with a
        # mov ebp, esp and the frame's sub among them) are never arguments
        saved = 0
        for op, arg, member in ins:
            a0 = arg.replace(' ', '')
            if not ((op == 'push' and a0 in ('ebp', 'ebx', 'esi', 'edi', 'rbp', 'rbx', 'rsi', 'rdi'))
                    or (op == 'mov' and a0 == 'ebp,esp') or (op == 'sub' and a0.startswith(sp + ','))):
                break
            saved += 1
        work = [(0, w, 0, None)]       # index, depth, argument bytes pushed since the last call, frame base
        steps = 0
        while work:
            i, d, pushed, base = work.pop()
            while i < len(ins):
                steps += 1
                if steps > 200000:
                    self.notes.append('%s: walk cut short' % name)
                    return best
                if i in depth_at and depth_at[i] >= d:
                    break
                if i in depth_at:
                    grown[i] = grown.get(i, 0) + 1
                    if grown[i] > 8:
                        self.notes.append('%s: the depth grows round a loop; not followed' % name)
                        break
                depth_at[i] = d
                if d > best[0]:
                    best = (d, [name])
                op, arg, member = ins[i]
                a = [x.strip() for x in arg.split(',')] if arg else []
                if op == 'push':
                    d += w
                    if i >= saved:
                        pushed += w
                elif op == 'pop':
                    d -= w
                elif op in ('sub', 'add') and len(a) == 2 and a[0] == sp:
                    v = imm(a[1])
                    if v is None:
                        self.notes.append('%s: %s %s not followed' % (name, op, arg))
                    else:
                        d += v if op == 'sub' else -v
                elif op == 'mov' and len(a) == 2 and a[0] == 'ebp' and a[1] == sp:
                    base = d
                elif op == 'mov' and len(a) == 2 and a[0] == sp and a[1] == 'ebp':
                    d = base if base is not None else d
                elif op == 'lea' and len(a) == 2 and a[0] == sp:
                    m = re.match(r'^(?:DWORD PTR )?\[ebp([+-]\d+)\]$', a[1])
                    if m and base is not None:
                        d = base - int(m.group(1))
                    else:
                        self.notes.append('%s: lea %s not followed' % (name, arg))
                elif op == 'call':
                    targets, ind = self.callees(arg, member)
                    if targets == ['__chkstk']:
                        self.notes.append('%s: __chkstk' % name)
                    if targets is None:
                        self.incomplete.add(name)
                        targets = []
                    deepest = (0, [])
                    for t in targets:
                        if t in self.external:
                            continue
                        r = self.frame(t)
                        if r[0] > deepest[0]:
                            deepest = r
                    if d + deepest[0] > best[0]:
                        best = (d + deepest[0], [name] + deepest[1])
                    if self.arch == 'x86':
                        # a stdcall callee pops what its name says; through
                        # a pointer, what its targets' names say, or else
                        # what was pushed since the last call
                        pops = [int(m.group(1)) for m in (re.search(r'@(\d+)$', t) for t in targets) if m]
                        nxt = ins[i + 1] if i + 1 < len(ins) else ('', '', None)
                        cdecl = nxt[0] == 'add' and nxt[1].replace(' ', '').startswith(sp + ',')
                        if pops:
                            d -= max(pops)
                        elif ind and not cdecl:
                            d -= pushed
                    pushed = 0
                elif op == 'ret':
                    break
                elif op == 'jmp':
                    t = arg.replace('SHORT ', '').strip()
                    if t in labels:
                        i = labels[t]
                        continue
                    if re.match(r'^[A-Za-z_?@$][A-Za-z0-9_?@$]*$', t) and t not in REGISTERS:
                        # a jump to another function, a tail call: it runs
                        # on this frame, reusing the return address
                        if t not in self.external:
                            r = self.frame(t)
                            if d - w + r[0] > best[0]:
                                best = (d - w + r[0], [name] + r[1])
                        break
                    if not self.table_jump(fn, i):
                        # through memory or a register with no table of
                        # this function's labels: its targets not known
                        self.incomplete.add(name)
                        break
                    # through a table of this function's labels: every
                    # label of the function but one at its entry, before
                    # its prologue
                    for j in labels.values():
                        if j > 0:
                            work.append((j, d, pushed, base))
                    break
                elif op.startswith('j'):
                    t = arg.replace('SHORT ', '').strip()
                    if t in labels:
                        work.append((labels[t], d, pushed, base))
                i += 1
        return best


def stack_figures(listdir, arch, units):
    funcs = {}
    taken = set()
    tables = {}
    for u in units:
        f, t, tb = parse_listing(os.path.join(listdir, u + '.asm'), arch)
        funcs.update(f)
        taken |= t
        tables.update(tb)
    members = ops_members()
    by_plain = dict((plain(n), n) for n in funcs)
    # a call through an HCD_OPS member reaches the core's function in that
    # slot; any other, the functions stored into that member by an
    # assignment, or else those whose address is taken and that no
    # assignment names (a class driver's table, as the hub class's)
    ops = {}
    in_ops = set()
    for tb in tables.values():
        for k, e in enumerate(tb):
            if k < len(members) and e is not None and e in funcs:
                ops.setdefault(members[k], set()).add(e)
                in_ops.add(e)
    stored = assignments(units)
    others = set(n for n in taken if n in funcs and n not in in_ops)
    unnamed = set(n for n in others if plain(n) not in stored)

    def indirect(member):
        # None: no member named in the source, the targets not known; an
        # HCD_OPS slot the core leaves NULL is known to reach nothing
        if member is None:
            return None
        if member in members:
            return sorted(ops.get(member, ()))
        named = set(n for n in others if member in stored.get(plain(n), ()))
        return sorted(named if named else unnamed)

    called = set()
    for f in funcs.values():
        for op, arg, member in f['insns']:
            t = arg.strip()
            if op in ('call', 'jmp') and re.match(r'^[A-Za-z_?@$][A-Za-z0-9_?@$]*$', t.replace('SHORT ', '')) \
                    and t not in funcs and t not in REGISTERS and not t.startswith('$') and 'SHORT' not in t:
                called.add(t)
    st = Stack(funcs, arch, indirect, called)
    deepest = (0, [])
    for n, f in funcs.items():
        if f['public']:
            r = st.frame(n)
            if r[0] > deepest[0]:
                deepest = r
    isr = st.frame(by_plain['UsbInterruptAll']) if 'UsbInterruptAll' in by_plain else None
    hosts = sorted(set(plain(n) for n in called))
    return {'deepest': deepest, 'isr': isr, 'recursive': [(n, st.memo.get(n, (0,))[0]) for n in sorted(st.recursive)],
            'others': [h for h in hosts if not h.startswith('Os')], 'notes': sorted(set(st.notes)),
            'incomplete': sorted(st.incomplete)}


# ---------------------------------------------------------------- tests

def test_lines(core, rc, stdout):
    """the figures one host test printed, and what is wrong with them: a
    test that did not exit 0, or a size line its core must print missing"""
    figs = {}
    errors = []
    name = TESTS.get(core, core)
    if rc != 0:
        errors.append('%s exited %d' % (name, rc))
    for line in stdout.splitlines():
        m = re.match(r'^size (\S+) (\S+) (\d+)$', line.strip())
        if m and m.group(1) == core:
            figs[m.group(2)] = int(m.group(3))
    missing = [k for k in KEYS[core] if k not in figs]
    if missing:
        errors.append('%s printed no "size %s" line for %s' % (name, core, ', '.join(missing)))
    return figs, errors


def test_figures(testdir):
    out = {}
    ok = True
    for core, t in TESTS.items():
        exe = os.path.join(testdir, t + '.exe')
        if not os.path.exists(exe):
            print('sizes: %s not found (run scripts/test-usb.ps1 first)' % exe)
            ok = False
            continue
        try:
            r = subprocess.run([exe], capture_output=True, text=True, timeout=120)
        except subprocess.TimeoutExpired:
            print('sizes: %s did not end in 120 s' % exe)
            ok = False
            continue
        figs, errors = test_lines(core, r.returncode, r.stdout)
        out[core] = figs
        for e in errors:
            print('sizes: ' + e)
            ok = False
    return out, ok


# ---------------------------------------------------------------- self-test

SELF_LISTING = """\
_TEXT\tSEGMENT
PUBLIC\t_Saved@0
_Saved@0 PROC NEAR
\tpush\tebp
\tmov\tebp, esp
\tpush\tesi
\tpush\teax
\tcall\tDWORD PTR [ecx]
\tpush\t1
\tpush\t2
\tpush\t3
\tpush\t4
\tpush\t5
\tpush\t6
\tcall\t_Six@24
\tpop\tesi
\tpop\tebp
\tret\t0
_Saved@0 ENDP
_Six@24 PROC NEAR
\tret\t24
_Six@24 ENDP
PUBLIC\t_Tail@0
_Tail@0 PROC NEAR
\tjmp\t_Deep@0
_Tail@0 ENDP
_Deep@0 PROC NEAR
\tsub\tesp, 32
\tadd\tesp, 32
\tret\t0
_Deep@0 ENDP
PUBLIC\t_RegJump@0
_RegJump@0 PROC NEAR
\tmov\teax, DWORD PTR [ecx+8]
\tjmp\teax
$L1:
\tsub\tesp, 64
\tadd\tesp, 64
\tret\t0
_RegJump@0 ENDP
PUBLIC\t_Table@0
_Table@0 PROC NEAR
\tmov\teax, DWORD PTR $L9[ecx*4]
\tjmp\teax
$L2:
\tsub\tesp, 64
\tadd\tesp, 64
\tret\t0
$L9:
\tDD\t$L2
_Table@0 ENDP
PUBLIC\t_Table64@0
_Table64@0 PROC NEAR
\tlea\trcx, OFFSET FLAT:__ImageBase
\tmov\teax, DWORD PTR $LN9@T[rcx+rax*4]
\tadd\trax, rcx
\tjmp\trax
$LN2@T:
\tsub\tesp, 64
\tadd\tesp, 64
\tret\t0
$LN9@T:
\tDD\t$LN2@T
_Table64@0 ENDP
PUBLIC\t_Unrelated@0
_Unrelated@0 PROC NEAR
\tmov\tedx, DWORD PTR $L19[ecx*4]
\tjmp\teax
$L12:
\tret\t0
$L19:
\tDD\t$L12
_Unrelated@0 ENDP
PUBLIC\t_Overwritten@0
_Overwritten@0 PROC NEAR
\tmov\teax, DWORD PTR $L29[ecx*4]
\tmov\teax, DWORD PTR [ebx+4]
\tjmp\teax
$L22:
\tret\t0
$L29:
\tDD\t$L22
_Overwritten@0 ENDP
PUBLIC\t_Compared@0
_Compared@0 PROC NEAR
\tcmp\teax, DWORD PTR $L39[ecx*4]
\tjmp\teax
$L32:
\tret\t0
$L39:
\tDD\t$L32
_Compared@0 ENDP
PUBLIC\t_Foreign@0
_Foreign@0 PROC NEAR
\tmov\teax, DWORD PTR $L49[ecx*4]
\tjmp\teax
$L42:
\tret\t0
$L49:
\tDD\t$L2
_Foreign@0 ENDP
PUBLIC\t_Cdecl@0
_Cdecl@0 PROC NEAR
\tpush\tesi
\tpush\teax
\tcall\tDWORD PTR [ecx]
\tadd\tesp, 4
\tpush\t1
\tcall\t_One@4
\tpop\tesi
\tret\t0
_Cdecl@0 ENDP
_One@4 PROC NEAR
\tret\t4
_One@4 ENDP
_TEXT\tENDS
"""


def self_test():
    import tempfile
    fails = 0

    def check(cond, what):
        nonlocal fails
        if not cond:
            print('FAIL ' + what)
            fails += 1

    d = tempfile.mkdtemp()
    try:
        p = os.path.join(d, 'self.asm')
        open(p, 'w').write(SELF_LISTING)
        funcs, taken, tables = parse_listing(p, 'x86')
        st = Stack(funcs, 'x86', lambda m: None, set())
        # return 4, ebp 4, esi 4, the argument 4: 16 at the call through a
        # pointer, which pops its argument; then six pushes: 12 + 24, and
        # the call's return address: 40
        r = st.frame('_Saved@0')
        check(r[0] == 40, 'saved registers kept across a call through a pointer: 40, got %d' % r[0])
        check('_Saved@0' in st.incomplete, 'the call through a pointer with no known target flagged incomplete')
        # a tail jump runs the target on the caller's frame: 4 + 32
        r = st.frame('_Tail@0')
        check(r[0] == 36, 'a tail jump adds its target: 36, got %d' % r[0])
        # a cdecl call through a pointer (the caller's add esp, 4): 4 + 4 +
        # 4 at it, back to 8, a push and a call: 16
        r = st.frame('_Cdecl@0')
        check(r[0] == 16, 'a call through a pointer whose caller pops: 16, got %d' % r[0])
        # a jump through a register loaded from no table of the function:
        # not taken for one, flagged incomplete
        st.frame('_RegJump@0')
        check('_RegJump@0' in st.incomplete, 'a jump through a register with no table flagged incomplete')
        # one loaded from a table of the function's labels: its labels
        # followed (4 + 64), not flagged
        r = st.frame('_Table@0')
        check(r[0] == 68 and '_Table@0' not in st.incomplete, 'a jump through a table followed: 68, got %d' % r[0])
        r = st.frame('_Table64@0')
        check(r[0] == 68 and '_Table64@0' not in st.incomplete,
              'the amd64 table, image-relative entries added to __ImageBase, followed: 68, got %d' % r[0])
        # not proven, each flagged: the jump's register not the one loaded
        # from the table, loaded from it and then overwritten, only
        # compared with it, and a table whose entries are not the
        # function's labels
        for n in ('_Unrelated@0', '_Overwritten@0', '_Compared@0', '_Foreign@0'):
            st.frame(n)
            check(n in st.incomplete, '%s: not a proven table jump, flagged incomplete' % n)
    finally:
        shutil.rmtree(d)
    good = '\n'.join('size uhci %s 1' % k for k in KEYS['uhci']) + '\nsize ehci state 2\n'
    f, e = test_lines('uhci', 0, good)
    check(not e and f['state'] == 1 and len(f) == len(KEYS['uhci']), 'a complete test output accepted')
    f, e = test_lines('uhci', 1, good)
    check(len(e) == 1 and 'exited 1' in e[0], 'a test that exited 1 refused')
    f, e = test_lines('uhci', 0, 'size uhci state 1080\n')
    check(len(e) == 1 and 'dma-start' in e[0], 'a test that printed one size line refused')
    print('sizes.py self-test: %d failures' % fails)
    return 1 if fails else 0


# ---------------------------------------------------------------- main

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--usb', default=os.path.join(ROOT, 'out', 'usb'))
    ap.add_argument('--tests', default=os.path.join(ROOT, 'out', 'usb-test', 'msvc6'))
    ap.add_argument('--kit', default='nt4,wdk71,ow')
    ap.add_argument('--self-test', action='store_true')
    args = ap.parse_args()
    if args.self_test:
        return self_test()
    kits = [k for k in args.kit.split(',') if k]
    ok = True

    print('code, read-only data, data and BSS, bytes (objects of scripts/build-usb.ps1)')
    print('  %-8s %-14s %8s %8s %8s %8s' % ('kit', 'core', 'code', 'rodata', 'data', 'bss'))
    for k in kits:
        for core, units in CORES:
            tot = {'code': 0, 'rodata': 0, 'data': 0, 'bss': 0}
            for u in units:
                p = os.path.join(args.usb, k, u + '.obj')
                if not os.path.exists(p):
                    print('sizes: %s not found (run scripts/build-usb.ps1 first)' % p)
                    ok = False
                    continue
                s = omf_sizes(p) if k == 'ow' else coff_sizes(p)
                for x in tot:
                    tot[x] += s[x]
            print('  %-8s %-14s %8d %8d %8d %8d' % (k, core, tot['code'], tot['rodata'], tot['data'], tot['bss']))

    figs, tok = test_figures(args.tests)
    ok = ok and tok
    print('')
    print('controller state and memory, bytes (the host tests, MSVC 6.0, 32-bit)')
    if not TESTS:
        print('  not read: no host test prints the memory lines')
    else:
        keys = []
        for core in TESTS:
            for k in figs.get(core, {}):
                if k not in keys:
                    keys.append(k)
        for core in TESTS:
            f = figs.get(core, {})
            print('  %-14s %s' % (core, ', '.join('%s %d' % (k, f[k]) for k in keys if k in f)))

    print('')
    print('deepest stack, bytes (assembly listings of scripts/build-usb.ps1; the host services count nothing)')
    for k in [k for k in kits if k in ('nt4', 'w2k', 'wdk71')]:
        arch = 'x64' if k == 'wdk71' else 'x86'
        common = CORES[0][1]
        for core, units in CORES[1:]:
            if not all(os.path.exists(os.path.join(args.usb, k, u + '.asm')) for u in common + units):
                print('sizes: listings of %s not found in %s (run scripts/build-usb.ps1 first)' % (k, args.usb))
                ok = False
                continue
            r = stack_figures(os.path.join(args.usb, k), arch, common + units)
            d, path = r['deepest']
            print('  %-6s %-14s deepest %5d: %s' % (k, core, d, ' > '.join(plain(n) for n in path)))
            if r['isr'] is not None:
                print('  %-6s %-14s interrupt %4d: %s' % (k, core, r['isr'][0], ' > '.join(plain(n) for n in r['isr'][1])))
            if r['recursive']:
                print('  %-6s %-14s recursion through: %s (one level counted)' % (
                    k, core, ', '.join('%s (at most %d more a level)' % (plain(n), v) for n, v in r['recursive'])))
            if r['others']:
                print('  %-6s %-14s called outside src/ and not a host service: %s' % (k, core, ', '.join(r['others'])))
            if r['incomplete']:
                print('  %-6s %-14s incomplete: a call or jump whose targets are not known in %s' % (
                    k, core, ', '.join(plain(n) for n in r['incomplete'])))
            for n in r['notes']:
                print('  %-6s %-14s note: %s' % (k, core, n))
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
