"""arrival_map - the rename map and the path rules, applied.

Shared by apply_renames.py (which writes the arrived files) and
strip_compare.py (which checks them), so that both read the map the same
way. The map is renames.json beside this file; its "contexts" and "match"
entries say what each row's fields mean.

Python 3, standard library only.
"""

import hashlib
import json
import os
import re

import ctok

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_MAP = os.path.join(HERE, "renames.json")
DEFAULT_PERMITTED = os.path.join(HERE, "permitted-differences.json")

C_SUFFIXES = (".c", ".h")
INF_SUFFIXES = (".inf", ".oem", ".rc")


def _is_word_char(c):
    return c.isalnum() or c == "_"


def file_kind(path):
    p = path.lower()
    if p.endswith(C_SUFFIXES):
        return "c"
    if p.endswith(INF_SUFFIXES):
        return "inf"
    return "text"


class Rule(object):
    def __init__(self, row, pattern):
        self.row = row
        self.kind = row["kind"]
        self.old = row["old"]
        self.new = row["new"]
        self.match = row["match"]
        self.preceded_by = row.get("preceded_by")
        self.pattern = pattern          # the old text as it is spelled where matched
        self.replacement = None

    def key(self):
        return "%s %s" % (self.kind, self.old)


def _c_spelling(value):
    """A value as it is written inside a C literal: backslash doubled."""
    return value.replace("\\", "\\\\")


class RenameMap(object):
    def __init__(self, path=None):
        self.path = path or DEFAULT_MAP
        with open(self.path, "rb") as f:
            data = f.read()
        self.data = json.loads(data.decode("ascii"))
        self.rows = self.data["rows"]
        self.by_context = {}
        for row in self.rows:
            for ctx in row["contexts"]:
                if ctx in ("c-string",):
                    r = Rule(row, _c_spelling(row["old"]))
                    r.replacement = _c_spelling(row["new"])
                else:
                    r = Rule(row, row["old"])
                    r.replacement = row["new"]
                self.by_context.setdefault(ctx, []).append(r)
        for ctx in self.by_context:
            self.by_context[ctx].sort(key=lambda r: -len(r.pattern))

    def rules(self, context):
        return self.by_context.get(context, [])

    def file_name(self, name):
        """The renamed base name of a file, and the rule that renamed it."""
        for r in self.rules("file"):
            if name == r.pattern:
                return r.replacement, r
        return name, None


def substitute(text, rules, counts, exact_whole=False, prev_id=None):
    """Apply rules to text by the match kinds of the map. Each place in the
    text is taken by one rule at most, the longest first. Returns the new
    text; counts (a dict) gains one per replacement, keyed by rule."""
    if not rules:
        return text
    out = []
    i = 0
    n = len(text)
    changed = False
    while i < n:
        hit = None
        for r in rules:
            if r.preceded_by is not None and r.preceded_by != prev_id:
                continue
            p = r.pattern
            if not text.startswith(p, i):
                continue
            if r.match == "exact":
                if not (exact_whole and i == 0 and len(p) == n):
                    continue
            elif r.match == "start":
                # exact_whole: text is the whole content of one literal,
                # so position 0 is where the literal begins.
                if not (exact_whole and i == 0):
                    continue
            else:
                if i > 0 and _is_word_char(text[i - 1]):
                    continue
                if r.match == "word":
                    j = i + len(p)
                    if j < n and _is_word_char(text[j]):
                        continue
            hit = r
            break
        if hit is None:
            out.append(text[i])
            i += 1
            continue
        out.append(hit.replacement)
        counts[hit.key()] = counts.get(hit.key(), 0) + 1
        i += len(hit.pattern)
        changed = True
    return "".join(out) if changed else text


def _split_literal(text):
    """(prefix, quote, body) of a string or character literal token."""
    prefix = ""
    if text.startswith("L"):
        prefix = "L"
        text = text[1:]
    return prefix, text[0], text[1:-1]


class PathRules(object):
    """The path rules of one arrival: prefix replacements in #include file
    names (context "c-include") and plain replacements in the lines of a
    text file (context "text")."""

    def __init__(self, rules=None):
        self.rules = []
        for r in rules or []:
            self.rules.append((r["context"], r["old"], r["new"]))

    def include(self, name, counts):
        for ctx, old, new in self.rules:
            if ctx == "c-include" and name.startswith(old):
                key = "path %s" % old
                counts[key] = counts.get(key, 0) + 1
                return new + name[len(old):]
        return name

    def text_line(self, line, counts):
        for ctx, old, new in self.rules:
            if ctx == "text" and old in line:
                k = line.count(old)
                key = "path %s" % old
                counts[key] = counts.get(key, 0) + k
                line = line.replace(old, new)
        return line


def rename_include(body, rmap, paths, counts):
    """An #include file name: the path rules on its directory, the file-name
    rules on its base name."""
    body = paths.include(body, counts)
    slash = max(body.rfind("/"), body.rfind("\\"))
    head, base = body[:slash + 1], body[slash + 1:]
    for r in rmap.rules("c-include"):
        if base == r.pattern:
            counts[r.key()] = counts.get(r.key(), 0) + 1
            base = r.replacement
            break
    return head + base


def rename_tokens(tokens, rmap, paths, counts):
    """For each token, its text after the map: a list of strings, one per
    token, in order."""
    out = []
    prev_id = None
    str_rules = rmap.rules("c-string")
    num_rules = rmap.rules("c-number")
    id_rules = rmap.rules("c-identifier")
    for t in tokens:
        text = t.text
        if t.kind in ("str", "chr"):
            prefix, q, body = _split_literal(text)
            if t.directive == "include" and t.kind == "str":
                nb = rename_include(body, rmap, paths, counts)
            else:
                nb = substitute(body, str_rules, counts, exact_whole=True,
                                prev_id=prev_id)
            text = prefix + q + nb + q
        elif t.kind == "num":
            text = substitute(text, num_rules, counts, exact_whole=True)
        elif t.kind == "id":
            text = substitute(text, id_rules, counts, exact_whole=True)
        out.append(text)
        if t.kind == "id":
            prev_id = t.text
        elif t.kind != "eol":
            prev_id = None
    return out


class PermittedDifferences(object):
    """The code changes an arrival makes beyond the map, each listed with
    its file and its reason (permitted-differences.json): numbers a suite
    derives from an old name's length, which no rename can make, and text
    that cites the source project's own work outside a comment (a check's
    label, an #error message, a line a script prints), which is reworded.

    Each entry names the arrived file, the code as the source reads after
    the map ("source"), the code as it arrives ("arrived"), the number of
    places the source must be found ("count") and the reason. In a C file
    both are fragments that cut into the same number of tokens of the same
    kinds, so the change is token for token and the fragment around the
    changed tokens pins down where it applies. In a script (.cmd, .bat)
    both are one whole line that is not a comment, matched exactly. A
    source found a different number of times than its count, or not at
    all, is an error, so an entry cannot outlive the code it was written
    for or reach further than it says.

    A region ("regions") is the other kind, for a change no token swap can
    make, a deletion above all: in a C file, source lines (1-based,
    inclusive, of the source's LF text before the map) pinned by the SHA-1
    of their text, replaced by the text that arrives ("arrived", empty for
    lines that do not arrive), with its kind ("code") and reason. It is
    applied to the source before the map, so the map reaches the text that
    replaces the lines as it reaches every other line, and lines whose text
    no longer has the SHA-1 recorded are an error: a region cannot move to
    other lines unseen. Comment text needs no region, since it is free."""

    def __init__(self, path=None, data=None):
        self.path = path
        if data is None:
            data = {"entries": []}
            if path:
                with open(path, "rb") as f:
                    data = json.loads(f.read().decode("ascii"))
        self.entries = []
        for n, e in enumerate(data.get("entries", []), 1):
            for k in ("file", "source", "arrived", "count", "reason"):
                if k not in e or e[k] is None or (e[k] == "" and not (k == "arrived" and is_script(e.get("file", "")))):
                    raise ValueError("permitted difference %d: no %s" % (n, k))
            if not str(e["reason"]).strip():
                raise ValueError("permitted difference %d: no reason" % n)
            if not isinstance(e["count"], int) or e["count"] < 1:
                raise ValueError("permitted difference %d: count must be a "
                                 "whole number of 1 or more" % n)
            if is_script(e["file"]):
                self.entries.append(self._line_entry(n, e))
                continue
            if file_kind(e["file"]) != "c":
                raise ValueError("permitted difference %d: %s is neither C nor "
                                 "a script; only the code of those is listed "
                                 "here" % (n, e["file"]))
            s = self._fragment(n, "source", e["source"])
            a = self._fragment(n, "arrived", e["arrived"])
            if len(s) != len(a):
                raise ValueError("permitted difference %d: source and arrived "
                                 "cut into %d and %d tokens; they must be the "
                                 "same number" % (n, len(s), len(a)))
            if [x[1] for x in s] == [x[1] for x in a]:
                raise ValueError("permitted difference %d: source and arrived "
                                 "are the same" % n)
            for (sk, _), (ak, _) in zip(s, a):
                if sk != ak:
                    raise ValueError("permitted difference %d: a %s token "
                                     "would become a %s token" % (n, sk, ak))
            self.entries.append({"n": n, "file": e["file"].replace("\\", "/"),
                                 "source": s, "arrived": a, "lines": False,
                                 "count": e["count"], "reason": e["reason"]})
        self.regions = []
        for n, r in enumerate(data.get("regions", []), 1):
            self.regions.append(self._region(n, r))
        by_file = {}
        for r in self.regions:
            by_file.setdefault(r["file"], []).append(r)
        for f, regs in by_file.items():
            regs.sort(key=lambda r: r["lines"][0])
            for a, b in zip(regs, regs[1:]):
                if b["lines"][0] <= a["lines"][1]:
                    raise ValueError("permitted region %d: lines %d-%d of %s overlap "
                                     "region %d" % (b["n"], b["lines"][0], b["lines"][1],
                                                    f, a["n"]))

    @staticmethod
    def _region(n, r):
        for k in ("file", "kind", "lines", "source_sha1", "arrived", "reason"):
            if k not in r or r[k] is None or (k != "arrived" and r[k] == ""):
                raise ValueError("permitted region %d: no %s" % (n, k))
        if file_kind(r["file"]) != "c":
            raise ValueError("permitted region %d: %s is not C; only a C file's "
                             "lines are listed as a region" % (n, r["file"]))
        if r["kind"] != "code":
            raise ValueError("permitted region %d: kind %r; a region changes code "
                             "(comment text is free and needs none)" % (n, r["kind"]))
        ln = r["lines"]
        if (not isinstance(ln, list) or len(ln) != 2 or
                not all(isinstance(x, int) for x in ln) or not 1 <= ln[0] <= ln[1]):
            raise ValueError("permitted region %d: lines must be [first, last], "
                             "1-based, first <= last" % n)
        if not re.match(r"^[0-9a-f]{40}$", str(r["source_sha1"])):
            raise ValueError("permitted region %d: source_sha1 is not a SHA-1" % n)
        if not str(r["reason"]).strip():
            raise ValueError("permitted region %d: no reason" % n)
        if "\r" in r["arrived"]:
            raise ValueError("permitted region %d: arrived holds a CR; LF only" % n)
        return {"n": n, "file": r["file"].replace("\\", "/"), "lines": list(ln),
                "source_sha1": r["source_sha1"], "arrived": r["arrived"],
                "reason": r["reason"]}

    @staticmethod
    def _line_entry(n, e):
        # An empty "arrived" deletes the line: in a script a line can be
        # taken out only whole, as a region's empty text takes C lines out
        # (rdc-usb-core record 0048, step 1; question 291).
        for which in ("source", "arrived"):
            v = e[which]
            if which == "arrived" and v == "":
                continue
            if "\r" in v or "\n" in v:
                raise ValueError("permitted difference %d: in a script, %s is "
                                 "one line" % (n, which))
            if not v.strip() or is_text_comment(v, "text", e["file"]):
                raise ValueError("permitted difference %d: %s is blank or a "
                                 "comment line, which the comparison leaves "
                                 "out; list only code lines" % (n, which))
        if e["source"] == e["arrived"]:
            raise ValueError("permitted difference %d: source and arrived "
                             "are the same" % n)
        return {"n": n, "file": e["file"].replace("\\", "/"),
                "source": e["source"], "arrived": e["arrived"], "lines": True,
                "count": e["count"], "reason": e["reason"]}

    @staticmethod
    def _fragment(n, which, text):
        try:
            toks, comments = ctok.tokenize(text)
        except ValueError as ex:
            raise ValueError("permitted difference %d: %s: %s" % (n, which, ex))
        toks = [t for t in toks if t.kind != "eol"]
        if comments or not toks:
            raise ValueError("permitted difference %d: %s must be code, with "
                             "no comment" % (n, which))
        return [(t.kind, t.text) for t in toks]

    def for_file(self, file_here):
        f = file_here.replace("\\", "/")
        return [e for e in self.entries if e["file"] == f]

    def regions_for(self, file_here):
        f = file_here.replace("\\", "/")
        return [r for r in self.regions if r["file"] == f]

    def files(self):
        return sorted(set(e["file"] for e in self.entries) |
                      set(r["file"] for r in self.regions))


def sha1_text(text):
    return hashlib.sha1(text.encode("ascii")).hexdigest()


def apply_regions(text, regions):
    """The source text (LF) with its permitted regions applied: each
    region's lines replaced by its arrived text, from the bottom up so the
    line numbers of the others hold. A region whose lines are past the end
    or no longer have the SHA-1 recorded raises ValueError."""
    lines = text.split("\n")
    for r in sorted(regions, key=lambda r: -r["lines"][0]):
        a, b = r["lines"]
        if b > len(lines):
            raise ValueError("permitted region %d: lines %d-%d are past the "
                             "source's end (%d lines)" % (r["n"], a, b, len(lines)))
        old = "\n".join(lines[a - 1:b])
        if sha1_text(old) != r["source_sha1"]:
            raise ValueError("permitted region %d: source lines %d-%d are not the "
                             "region recorded (SHA-1 %s, recorded %s)"
                             % (r["n"], a, b, sha1_text(old), r["source_sha1"]))
        lines[a - 1:b] = r["arrived"].split("\n") if r["arrived"] != "" else []
    return "\n".join(lines)


def apply_permitted(tokens, texts, entries):
    """Apply a file's permitted differences to its source tokens after the
    map (texts, one per token). Returns the new texts and, per entry, the
    number of places its source fragment was found. Matching skips the
    end-of-directive tokens, so a fragment is matched on code alone."""
    texts = list(texts)
    idx = [i for i, t in enumerate(tokens) if t.kind != "eol"]
    seq = [(tokens[i].kind, texts[i]) for i in idx]
    found = {}
    for e in entries:
        src = e["source"]
        m = len(src)
        hits = 0
        k = 0
        while k + m <= len(seq):
            if seq[k:k + m] == src:
                for j, (_, new) in enumerate(e["arrived"]):
                    texts[idx[k + j]] = new
                    seq[k + j] = (seq[k + j][0], new)
                hits += 1
                k += m
            else:
                k += 1
        found[e["n"]] = hits
    return texts, found


def apply_permitted_lines(lines, entries):
    """Apply a script's permitted differences to its code lines (the lines
    that are not comments, after the map and the path rules). Returns the
    new lines and, per entry, the number of lines its source equalled. A
    line an entry deletes (an empty "arrived") comes back as None, in its
    place, so the caller's line numbers stay paired; the caller drops it."""
    out = list(lines)
    found = {}
    for e in entries:
        hits = 0
        for i, line in enumerate(out):
            if line is not None and line == e["source"]:
                out[i] = e["arrived"] if e["arrived"] != "" else None
                hits += 1
        found[e["n"]] = hits
    return out, found


def permitted_errors(entries, found):
    """The entries whose source fragment was not found as often as their
    count says."""
    out = []
    for e in entries:
        got = found.get(e["n"], 0)
        if got != e["count"]:
            out.append("permitted difference %d (%s): its source fragment was "
                       "found %d times, the entry says %d%s"
                       % (e["n"], e["file"], got, e["count"],
                          "; an entry that is not used is an error" if got == 0 else ""))
    return out


def rename_c(text, rmap, paths, counts, permitted=None):
    """The C text with the map applied to its code tokens; comments and
    whitespace untouched. With permitted (the file's entries of
    PermittedDifferences), those token changes are made too, and counts
    gains "permitted difference N" for each; an entry not found as often as
    its count says raises ValueError."""
    tokens, _ = ctok.tokenize(text)
    new = rename_tokens(tokens, rmap, paths, counts)
    if permitted:
        new, found = apply_permitted(tokens, new, permitted)
        errs = permitted_errors(permitted, found)
        if errs:
            raise ValueError("; ".join(errs))
        for e in permitted:
            key = "permitted difference %d" % e["n"]
            counts[key] = counts.get(key, 0) + found[e["n"]]
    pieces = []
    last = 0
    for t, nt in zip(tokens, new):
        if nt == t.text:
            continue
        raw = text[t.start:t.end]
        if raw != t.text:
            raise ValueError("line %d: a token to rename is split by a line "
                             "continuation; rename it by hand" % t.line)
        pieces.append(text[last:t.start])
        pieces.append(nt)
        last = t.end
    pieces.append(text[last:])
    return "".join(pieces)


CMD_COMMENT = re.compile(r"^\s*(@?rem(\s|$)|::)", re.I)
INF_COMMENT = re.compile(r"^\s*;")


def is_script(path):
    return path.lower().endswith((".cmd", ".bat"))


def is_text_comment(line, kind, path):
    if path.lower().endswith((".cmd", ".bat")):
        return bool(CMD_COMMENT.match(line))
    if kind == "inf":
        return bool(INF_COMMENT.match(line))
    return False


COMMENT_SYNTAXES = ("make", "asm", "powershell")
PS_REQUIRES = re.compile(r"(?i)^\s*#requires\b")


def comment_lines(text, syntax):
    """The 1-based numbers of the whole-line comments of a text file (LF) in
    a syntax the arrival tools do not otherwise know, named by a plan file's
    "comment_syntax". Conservative: a line is a comment only when it surely
    is one; every other line is code, compared whole. A construct left open
    at the end of the file raises ValueError, which the tools report as a
    failure of the file, never a pass.

      make        Open Watcom's wmake, the dialect of the arrived makefile:
                  a line whose first character is #, that is not the
                  continuation of a logical line (the line before it ended
                  with & or a backslash, wmake's continuations), does not
                  itself end
                  with a continuation, and does not lie in an inline file
                  (from a line with << to the line that starts with <<) or
                  in a define ... endef body; a # line that is indented, as
                  a command line may be, is kept.
      asm         a line whose first character that is not a blank is ;, not
                  inside a COMMENT block (COMMENT delim ... delim) and not
                  the continuation of a line ending with a backslash.
      powershell  a line that starts outside every string, here-string and
                  block comment, and whose first character that is not a
                  blank is #, but a #requires line, which PowerShell obeys.
                  Strings are followed across lines: '...' (with '' inside),
                  "..." (with a backtick escaping the next character, and
                  ""), here-strings (@" or @' at the end of a line, closed by
                  "@ or '@ at the start of one), and block comments <# ... #>
                  opened anywhere a token may start; the lines of a block
                  comment are code here, compared whole. A # starts a line
                  comment where a token may start (at the start of the line
                  or after a blank or ; | & ( { ), and nowhere else."""
    if syntax not in COMMENT_SYNTAXES:
        raise ValueError("unknown comment_syntax %r" % syntax)
    lines = text.split("\n")
    out = set()
    if syntax == "make":
        cont = False
        inline = False
        define = False
        for no, line in enumerate(lines, 1):
            body = line.rstrip(" \t")
            ends_cont = body.endswith("&") or body.endswith("\\")
            word = line.strip(" \t").split(" ")[0].lower() if line.strip() else ""
            if inline:
                if line.startswith("<<"):
                    inline = False
            elif define:
                if word == "endef":
                    define = False
            elif not cont and line.startswith("#") and not ends_cont:
                out.add(no)
            elif not cont:
                if word == "define":
                    define = True
                elif "<<" in line:
                    inline = True
            cont = ends_cont
        if inline:
            raise ValueError("an inline file (<<) is not closed")
        if define:
            raise ValueError("a define is not closed by endef")
        if cont:
            raise ValueError("the last line ends with a continuation")
        return out
    if syntax == "asm":
        block = None
        cont = False
        for no, line in enumerate(lines, 1):
            st = line.strip(" \t")
            if block is not None:
                if block in line:
                    block = None
            elif not cont and st.startswith(";"):
                out.add(no)
            else:
                parts = st.split(None, 1)
                if parts and parts[0].lower() == "comment":
                    rest = parts[1].lstrip(" \t") if len(parts) > 1 else ""
                    if not rest:
                        raise ValueError("line %d: COMMENT without its delimiter" % no)
                    if rest[0] not in rest[1:]:
                        block = rest[0]
            cont = line.rstrip(" \t").endswith("\\") and not st.startswith(";")
        if block is not None:
            raise ValueError("a COMMENT block is not closed")
        return out
    # PowerShell
    NORMAL, SQ, DQ, HSQ, HDQ, BLOCK = range(6)
    state = NORMAL
    opened = 0
    for no, line in enumerate(lines, 1):
        at_start = state
        st = line.lstrip(" \t")
        if at_start == NORMAL and st.startswith("#") and not PS_REQUIRES.match(line):
            out.add(no)
            continue
        if state in (HSQ, HDQ):
            close = "'@" if state == HSQ else '"@'
            if line.startswith(close):
                state = NORMAL
                i = 2
            else:
                continue
        else:
            i = 0
        n = len(line)
        while i < n:
            c = line[i]
            if state == NORMAL:
                tokstart = i == 0 or line[i - 1] in " \t;|&({"
                if c == "<" and line.startswith("<#", i):
                    state, opened = BLOCK, no
                    i += 2
                    continue
                if c == "#" and tokstart:
                    break
                if c == "@" and line.startswith('@"', i) and line[i + 2:].strip(" \t") == "":
                    state, opened = HDQ, no
                    break
                if c == "@" and line.startswith("@'", i) and line[i + 2:].strip(" \t") == "":
                    state, opened = HSQ, no
                    break
                if c == "'":
                    state, opened = SQ, no
                elif c == '"':
                    state, opened = DQ, no
                elif c == "`":
                    i += 1
                i += 1
            elif state == SQ:
                if c == "'":
                    if line.startswith("''", i):
                        i += 2
                        continue
                    state = NORMAL
                i += 1
            elif state == DQ:
                if c == "`":
                    i += 2
                    continue
                if c == '"':
                    if line.startswith('""', i):
                        i += 2
                        continue
                    state = NORMAL
                i += 1
            elif state == BLOCK:
                if line.startswith("#>", i):
                    state = NORMAL
                    i += 2
                    continue
                i += 1
    if state != NORMAL:
        what = {SQ: "a '...' string", DQ: 'a "..." string', HSQ: "a @'...'@ here-string",
                HDQ: 'a @"..."@ here-string', BLOCK: "a <# ... #> block comment"}[state]
        raise ValueError("%s opened at line %d is not closed" % (what, opened))
    return out


def rename_text_line(line, kind, rmap, paths, counts):
    ctx = "inf" if kind == "inf" else "text"
    line = paths.text_line(line, counts)
    return substitute(line, rmap.rules(ctx), counts)
