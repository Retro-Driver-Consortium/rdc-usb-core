"""ctok - a C tokeniser for the arrival scripts.

It reads C source the way translation phases 1 to 3 do, as far as the
arrival check needs them: CRLF is read as LF, a backslash at the end of a
line joins it to the next, and the text is cut into preprocessing tokens
with every comment taken out and kept aside. Whitespace is not a token.
The end of a preprocessor directive is a token of its own ("eol"), so that
a change of which line a directive ends on is seen.

Kinds of token:
    id     identifier or keyword
    num    preprocessing number
    str    string literal, its L prefix included
    chr    character literal, its L prefix included
    punct  punctuator
    eol    the end of a preprocessor directive
    other  any other single character

Each token carries its text, the line it starts on (1-based, physical
lines of the input) and its span (start, end) as offsets into the input
text as given, so that a caller can replace a token in place.

Each comment carries its text (delimiters included), its first and last
line and its span.

Python 3, standard library only.
"""

import re

PUNCTUATORS = [
    "...", "<<=", ">>=",
    "->", "++", "--", "<<", ">>", "<=", ">=", "==", "!=", "&&", "||",
    "*=", "/=", "%=", "+=", "-=", "&=", "^=", "|=", "##",
]
SINGLE_PUNCT = set("[](){}.&*+-~!/%<>^|?:;=,#")

_ID_START = re.compile(r"[A-Za-z_]")
_ID_BODY = re.compile(r"[A-Za-z0-9_]*")


class Token(object):
    __slots__ = ("kind", "text", "line", "start", "end", "directive")

    def __init__(self, kind, text, line, start, end, directive):
        self.kind = kind
        self.text = text
        self.line = line
        self.start = start
        self.end = end
        self.directive = directive  # name of the directive it is in, or None

    def __repr__(self):
        return "Token(%s, %r, line %d)" % (self.kind, self.text, self.line)


class Comment(object):
    __slots__ = ("text", "first_line", "last_line", "start", "end", "style")

    def __init__(self, text, first_line, last_line, start, end, style):
        self.text = text
        self.first_line = first_line
        self.last_line = last_line
        self.start = start
        self.end = end
        self.style = style  # "line" for //, "block" for /* */


class _Source(object):
    """The input after line splicing, with a map back to the input."""

    def __init__(self, text):
        chars = []
        offs = []
        lines = []
        line = 1
        i = 0
        n = len(text)
        while i < n:
            c = text[i]
            if c == "\r" and i + 1 < n and text[i + 1] == "\n":
                # CRLF read as LF; the LF is mapped to the CR's offset so a
                # span ending at the newline covers both bytes.
                chars.append("\n")
                offs.append(i)
                lines.append(line)
                line += 1
                i += 2
                continue
            if c == "\\":
                j = i + 1
                if j < n and text[j] == "\n":
                    line += 1
                    i = j + 1
                    continue
                if j + 1 < n and text[j] == "\r" and text[j + 1] == "\n":
                    line += 1
                    i = j + 2
                    continue
            chars.append(c)
            offs.append(i)
            lines.append(line)
            if c == "\n":
                line += 1
            i += 1
        self.s = "".join(chars)
        self.offs = offs
        self.lines = lines
        self.raw_len = n

    def raw_start(self, k):
        return self.offs[k] if k < len(self.offs) else self.raw_len

    def raw_end(self, k_end):
        """Raw offset one past the spliced character k_end - 1."""
        if k_end <= 0:
            return 0
        last = self.offs[k_end - 1]
        # one past the last character; a CRLF mapped to its CR spans two
        return last + 1

    def line_at(self, k):
        if k < len(self.lines):
            return self.lines[k]
        return self.lines[-1] if self.lines else 1


def _scan_quoted(s, k, quote):
    """From s[k] == quote, return the index one past the closing quote, or
    None when the line ends first (an unterminated literal)."""
    n = len(s)
    j = k + 1
    while j < n:
        c = s[j]
        if c == "\\":
            j += 2
            continue
        if c == quote:
            return j + 1
        if c == "\n":
            return None
        j += 1
    return None


def tokenize(text):
    """Return (tokens, comments) for the C text given."""
    src = _Source(text)
    s = src.s
    n = len(s)
    tokens = []
    comments = []
    k = 0
    at_line_start = True
    directive = None        # None outside a directive, else its name ("" until read)
    expect_directive_name = False

    def emit(kind, a, b):
        tok = Token(kind, s[a:b], src.line_at(a), src.raw_start(a),
                    src.raw_end(b), directive)
        tokens.append(tok)
        return tok

    while k < n:
        c = s[k]
        if c == "\n":
            if directive is not None:
                t = Token("eol", "", src.line_at(k), src.raw_start(k),
                          src.raw_start(k), directive)
                tokens.append(t)
                directive = None
                expect_directive_name = False
            at_line_start = True
            k += 1
            continue
        if c in " \t\f\v\r":
            k += 1
            continue
        if c == "/" and k + 1 < n and s[k + 1] == "/":
            j = s.find("\n", k)
            if j < 0:
                j = n
            comments.append(Comment(s[k:j], src.line_at(k), src.line_at(j - 1),
                                    src.raw_start(k), src.raw_end(j), "line"))
            k = j
            continue
        if c == "/" and k + 1 < n and s[k + 1] == "*":
            j = s.find("*/", k + 2)
            if j < 0:
                raise ValueError("unterminated /* comment starting at line %d"
                                 % src.line_at(k))
            j += 2
            comments.append(Comment(s[k:j], src.line_at(k), src.line_at(j - 1),
                                    src.raw_start(k), src.raw_end(j), "block"))
            k = j
            continue
        if c == "#" and at_line_start and directive is None:
            directive = ""
            expect_directive_name = True
            at_line_start = False
            emit("punct", k, k + 1)
            k += 1
            continue
        at_line_start = False
        # literals, with an optional L prefix
        if c == "L" and k + 1 < n and s[k + 1] in "\"'":
            q = s[k + 1]
            j = _scan_quoted(s, k + 1, q)
            if j is not None:
                emit("str" if q == '"' else "chr", k, j)
                k = j
                continue
        if c in "\"'":
            j = _scan_quoted(s, k, c)
            if j is not None:
                emit("str" if c == '"' else "chr", k, j)
                k = j
                continue
            # an unmatched quote (possible in #error text): one character
            emit("other", k, k + 1)
            k += 1
            continue
        if _ID_START.match(c):
            m = _ID_BODY.match(s, k + 1)
            j = m.end()
            emit("id", k, j)
            if expect_directive_name:
                directive = s[k:j]
                tokens[-1].directive = directive
                expect_directive_name = False
            k = j
            continue
        if c.isdigit() or (c == "." and k + 1 < n and s[k + 1].isdigit()):
            j = k + 1
            while j < n:
                d = s[j]
                if d in "eEpP" and j + 1 < n and s[j + 1] in "+-":
                    j += 2
                    continue
                if d.isalnum() or d in "_.":
                    j += 1
                    continue
                break
            emit("num", k, j)
            expect_directive_name = False
            k = j
            continue
        matched = None
        for p in PUNCTUATORS:
            if s.startswith(p, k):
                matched = p
                break
        if matched is not None:
            emit("punct", k, k + len(matched))
            k += len(matched)
        elif c in SINGLE_PUNCT:
            emit("punct", k, k + 1)
            k += 1
        else:
            emit("other", k, k + 1)
            k += 1
        expect_directive_name = False
    if directive is not None:
        tokens.append(Token("eol", "", src.line_at(n - 1) if n else 1,
                            src.raw_len, src.raw_len, directive))
    return tokens, comments


def check_bytes(data):
    """Return a list of (offset, byte) for every byte of 0x80 or above and
    every control byte other than TAB, LF and CR."""
    bad = []
    for i, b in enumerate(bytearray(data)):
        if b >= 0x80 or (b < 0x20 and b not in (0x09, 0x0A, 0x0D)) or b == 0x7F:
            bad.append((i, b))
    return bad


def line_of_offset(data, offset):
    return data.count(b"\n", 0, offset) + 1
