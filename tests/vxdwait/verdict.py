#!/usr/bin/env python3
"""verdict.py - the verdict of one reading of the VxD helpers' waits and stalls
(tests/vxdwait; design record 0035, section 13, questions 1218 to 1221; roadmap
task 8.5).

Test code, written new. It reads the port E9h log of one or two starts of a
guest with the test VxD loaded (RDCVWT.386, the clock the helpers choose;
RDCVWS.386, Get_System_Time on every system; RDCVWN.386, the clock the helpers
choose with the time-stamp counter dropped by the host), recomputes every length from the
log's raw counts of the processor's time-stamp counter, and gives the leg's
verdict. Python 3, standard library only.

    python tests/vxdwait/verdict.py --leg LEG LOG [LOG ...] [--json OUT]
    python tests/vxdwait/verdict.py --self-test

The legs (the GUESTJOBS of task 8.5) and the starts each needs:

    s1-w30    Windows 3.0 (VMM 3.00): RDCVWT.386, which takes Get_System_Time,
              and RDCVWN.386, the same with no counter, one log each
    s2-w31    Windows 3.1 (VMM 3.0Ah to 3.0Fh): RDCVWT.386 on VTD and
              RDCVWS.386 on Get_System_Time, one log each
    s3-w95    Windows 95 (VMM 4.00): RDCVWT.386 on VTD
    s4-w98se  Windows 98 SE (VMM 4.0Ah): RDCVWT.386 on VTD

A start passes when every check below holds; the leg passes when each start it
needs is given and passes. Exit 0 on a pass, 1 on a fail, 2 on a usage error.

  - the begin, prepare, arm and run lines: the image, the VMM version and the
    clock the leg needs, the helpers prepared and armed (rc 0);
  - the counter's rate: the log's raw counts over its CMOS seconds give the
    rate the VxD used, to within one tick a millisecond, and Get_System_Time
    passed within 2 per cent of the same seconds;
  - VPICD's status of IRQ 0 read 1,000 times with interrupts on, no other
    count: the request found standing at no more than 10 of them (a request that arrives inside a
    read's own section with interrupts off is seen there);
  - every trial present once: each of 20 indices of each length, each way,
    and the end line's count of trials the same; each hold at least 120 ms by
    the rate the VxD used;
  - each trial: its length by the counter at least the length asked (a sleep or
    a wait of N ms, N x 1,000 us; a stall of N us), a wait not ended by its
    event; the timer's request standing at the hold's end (VPICD_Stat_Phys_Req,
    question 940's rule rests on it); and not standing at the first read once
    interrupts were on again;
  - on Get_System_Time: its steps across the hold no more than the hold's time
    and two; VMM brings it up through VTD at each call, and it was read moving
    with interrupts off on Windows 3.1 and on Windows 3.0 (questions 1259 and
    1302);
  - below VMM 3.0Ah (question 1302): on RDCVWT.386 the helpers' line that the
    counter makes the stalls, and no stall of port 80h reads; on RDCVWN.386 the
    host's drop of the counter, and the helpers' line of a stall of port 80h
    reads at the rate taken (not 1,000 a millisecond). Its sleeps and waits made
    after a hold read the clock alone, which can end them early by a timer period
    caught up (question 1258's stated limit): they are observed, not judged;
  - where VTD is read (VMM 3.0Ah on): inside each hold the forward steps of
    VTD's count summed no more than the hold's time in counts (1,193,181.67 a
    second) and a tenth of a per cent of it, and two, so that the count did not
    run ahead of the time while interrupts were off (question 1209's stall rests
    on it). The tenth of a per cent is the counter's rate's own error, its
    seconds' edges read by polling the CMOS clock (QEMU moves those edges by
    its host's timer); a count catching up on a timer interrupt it missed
    moves by far more.

Observations, printed and not judged: each kind's shortest and longest length
over its length asked, Get_System_Time's catching up after each hold, VTD's
steps back and standing reads, and the helpers' figures lines.
"""

import json
import re
import sys

VTD_PER_MS = 1193.18167
RATE_ERROR = 0.001
TRIALS = 20
KINDS = (("sleep", 1000), ("sleep", 5000), ("sleep", 20000), ("wait", 5000),
         ("udelay", 1000), ("udelay", 3000), ("udelay", 5000))
VARIANTS = ("in", "after")
IRQON_MAX = 10
IRQON_READS = 1000
HOLD_MS = 120
GST_TOLERANCE = 0.02

# leg: [(image, the lowest VMM version, the highest, the clock)]
LEGS = {
    "s1-w30": [("RDCVWT", 0x0300, 0x0300, "systime"), ("RDCVWN", 0x0300, 0x0300, "systime")],
    "s2-w31": [("RDCVWT", 0x030A, 0x030F, "vtd"), ("RDCVWS", 0x030A, 0x030F, "systime")],
    "s3-w95": [("RDCVWT", 0x0400, 0x0400, "vtd")],
    "s4-w98se": [("RDCVWT", 0x040A, 0x040A, "vtd")],
}


def fields(text):
    """key=value pairs of a log line"""
    return dict(m.group(1, 2) for m in re.finditer(r"(\w+)=(\S+)", text))


def parse(text):
    """the RDCVWT lines of a log: dicts of the line's kind and its fields, and the
    helpers' figures lines"""
    runs, figures = [], []
    for raw in text.replace("\r", "").split("\n"):
        i = raw.find("RDCVWT ")
        if i >= 0:
            body = raw[i + 7:].strip()
            word = body.split(" ", 1)[0]
            runs.append((word, fields(body)))
        elif "vxd: figures" in raw:
            figures.append(raw.strip())
    return runs, figures


def num(f, k, base=10):
    return int(f[k], base)


def check_start(text, image, vmin, vmax, clock):
    """the checks of one start: (checks, observations), each check a (name, passed,
    detail)"""
    lines, figures = parse(text)
    ck, ob = [], []
    helpers = [l for l in text.split("\n") if l.startswith("vxd: clock: ")]

    def c(name, ok, detail=""):
        ck.append((name, bool(ok), detail))

    def first(word):
        for w, f in lines:
            if w == word:
                return f
        return None

    b = first("begin")
    c("the begin line", b is not None)
    if b is None:
        return ck, ob
    c("the image " + image, b.get("image") == image, b.get("image"))
    vmm = int(b.get("vmm", "0"), 16)
    c("VMM %04x to %04x" % (vmin, vmax), vmin <= vmm <= vmax, "%04x" % vmm)
    p = first("prepare")
    c("the helpers prepared", p is not None and p.get("rc") == "0", p and p.get("rc"))
    a = first("arm")
    c("the helpers armed", a is not None and a.get("rc") == "0", a and a.get("rc"))
    r = first("run")
    c("the clock " + clock, r is not None and r.get("clock") == clock, r and r.get("clock"))
    cal = first("cal")
    c("the counter's rate taken", cal is not None)
    if cal is None or r is None:
        return ck, ob
    secs = num(cal, "secs")
    t0 = (num(cal, "t0h", 16) << 32) | num(cal, "t0l", 16)
    t1 = (num(cal, "t1h", 16) << 32) | num(cal, "t1l", 16)
    rate = (t1 - t0) / (secs * 1000.0)
    tpm = num(cal, "tpm")
    c("the rate the VxD used is the log's counts' (within a tick a millisecond)", rate > 0 and abs(tpm - rate) < 1,
      "%d against %.3f" % (tpm, rate))
    gst = (num(cal, "g1") - num(cal, "g0")) & 0xFFFFFFFF
    c("Get_System_Time over the same seconds within 2 per cent", abs(gst - secs * 1000) <= secs * 1000 * GST_TOLERANCE,
      "%d ms over %d s" % (gst, secs))
    ob.append("the counter: %.0f ticks a millisecond" % rate)
    irq = first("irqon")
    c("VPICD's request found standing at no more than %d of %d reads with interrupts on" % (IRQON_MAX, IRQON_READS),
      irq is not None and num(irq, "reads") == IRQON_READS and 0 <= num(irq, "set") <= IRQON_MAX,
      irq and "%s of %s" % (irq.get("set"), irq.get("reads")))
    trials = [f for w, f in lines if w == "trial"]
    seen, once = {}, {}
    short_hold = []
    short, stood, served, gst_moved, vtd_ahead, signalled = [], [], [], [], [], []
    limit_short = []
    margin = {}
    for f in trials:
        key = (f["kind"], num(f, "len"), f["var"])
        seen[key] = seen.get(key, 0) + 1
        once[key + (f["i"],)] = once.get(key + (f["i"],), 0) + 1
        if num(f, "hold") < HOLD_MS * tpm:
            short_hold.append("%s #%s: %s ticks" % (f["kind"], f["i"], f.get("hold")))
        ticks, length = num(f, "ticks"), num(f, "len")
        need = length * rate / 1000.0
        name = "%s %d us %s #%s" % (f["kind"], length, f["var"], f["i"])
        alone = image == "RDCVWN" and f["var"] == "after" and f["kind"] != "udelay"
        if ticks < need and alone:
            # read on the clock alone: question 1258's stated limit, observed
            limit_short.append("%s: %.1f us" % (name, ticks * 1000.0 / rate))
        elif ticks < need:
            short.append("%s: %.1f us" % (name, ticks * 1000.0 / rate))
        if f.get("r") != "0":
            signalled.append(name)
        if f.get("s1") != "1":
            stood.append(name)
        if f.get("s2") != "0":
            served.append(name)
        if (clock == "systime"
                and ((num(f, "g1") - num(f, "g0")) & 0xFFFFFFFF) > num(f, "hold") / rate + 2):
            gst_moved.append("%s: %s to %s in %.1f ms" % (name, f.get("g0"), f.get("g1"), num(f, "hold") / rate))
        if vmm >= 0x030A:
            limit = num(f, "hold") * VTD_PER_MS / rate * (1 + RATE_ERROR) + 2
            if num(f, "vr") == 0 or num(f, "vf") > limit:
                vtd_ahead.append("%s: %s forward in %s reads, limit %.1f" % (name, f.get("vf"), f.get("vr"), limit))
        m = ticks / need if need else 0
        lo, hi = margin.get(key[:2] + (f["var"],), (m, m))
        margin[key[:2] + (f["var"],)] = (min(lo, m), max(hi, m))
    missing = ["%s %d us %s #%d: %d" % (k[0], k[1], v, i, once.get((k[0], k[1], v, str(i)), 0))
               for k in KINDS for v in VARIANTS for i in range(TRIALS) if once.get((k[0], k[1], v, str(i)), 0) != 1]
    c("every trial present (%d of each length, each way)" % TRIALS, not missing and len(trials) == len(KINDS) * 2 * TRIALS,
      "; ".join(missing))
    e = first("end")
    c("the end line, its count of trials the log's", e is not None and num(e, "trials") == len(trials),
      e and e.get("trials"))
    c("each hold at least %d ms by the VxD's rate" % HOLD_MS, trials and not short_hold, "; ".join(short_hold[:5]))
    c("no wait or stall shorter than its length by the counter", not short, "; ".join(short[:5]))
    c("no wait ended by its event", not signalled, "; ".join(signalled[:5]))
    c("the timer's request standing at each hold's end", not stood, "; ".join(stood[:5]))
    c("the request not standing at the first read with interrupts on", not served, "; ".join(served[:5]))
    if clock == "systime":
        c("Get_System_Time not ahead of the time across each hold", not gst_moved, "; ".join(gst_moved[:5]))
    if vmm < 0x030A:
        made = [l for l in helpers if "a stall made of port 80h reads, " in l]
        if image == "RDCVWN":
            d = first("drop")
            c("the counter dropped by the host", d is not None and d.get("counter") == "0", d and d.get("counter"))
            rate80 = [int(m.group(1)) for m in (re.search(r"port 80h reads, (\d+) a millisecond", l) for l in made) if m]
            c("the stalls port 80h reads at the rate taken", rate80 and rate80[0] != 1000, "; ".join(made[:1]))
            ob.append("sleeps and waits after a hold short on the clock alone (the stated limit): %d%s"
                      % (len(limit_short), (" (" + "; ".join(limit_short[:5]) + ")") if limit_short else ""))
        else:
            c("the counter makes the stalls", any("confirms the waits and makes the stalls" in l for l in helpers)
              and not made, "; ".join(helpers[:4]))
    if vmm >= 0x030A:
        c("VTD's count not ahead of the time inside each hold", not vtd_ahead, "; ".join(vtd_ahead[:5]))
    for (kind, length, var), (lo, hi) in sorted(margin.items()):
        ob.append("%s %d us %s: %.4f to %.4f of the length asked" % (kind, length, var, lo, hi))
    if trials:
        caught = [((num(f, "g2") - num(f, "g0")) & 0xFFFFFFFF) for f in trials if f["var"] == "after"]
        if caught:
            ob.append("Get_System_Time from a hold's start to the first read after it: %d to %d ms (holds of %.1f ms)"
                      % (min(caught), max(caught), num(trials[0], "hold") / rate))
        if vmm >= 0x030A:
            ob.append("VTD inside the holds: steps back %d to %d, standing reads %d to %d"
                      % (min(num(f, "vb") for f in trials), max(num(f, "vb") for f in trials),
                         min(num(f, "vs") for f in trials), max(num(f, "vs") for f in trials)))
    ob.extend(figures)
    return ck, ob


def verdict(leg, texts):
    """(passed, report lines, summary) of a leg from its logs' texts"""
    out, summary, ok = [], {"leg": leg, "starts": []}, True
    starts = {}
    for t in texts:
        lines, _ = parse(t)
        img = next((f.get("image") for w, f in lines if w == "begin"), None)
        if img in starts:
            out.append("FAIL two logs of the image %s" % img)
            ok = False
        starts[img] = t
    for image, vmin, vmax, clock in LEGS[leg]:
        if image not in starts:
            out.append("FAIL %s: no log of this image" % image)
            ok = False
            summary["starts"].append({"image": image, "passed": False, "failed": ["no log"]})
            continue
        ck, ob = check_start(starts[image], image, vmin, vmax, clock)
        failed = [n for n, p, _ in ck if not p]
        for n, p, d in ck:
            out.append("%s %s: %s%s" % ("PASS" if p else "FAIL", image, n, (" (%s)" % d) if d else ""))
        for o in ob:
            out.append("  %s: %s" % (image, o))
        ok = ok and not failed
        summary["starts"].append({"image": image, "passed": not failed, "failed": failed, "checks": len(ck)})
    out.append("verdict %s: %s" % (leg, "pass" if ok else "fail"))
    summary["passed"] = ok
    return ok, out, summary


# ---- the self-test ------------------------------------------------------------------

def make_log(image="RDCVWT", vmm=0x030A, clock="vtd", tpm=3000000, drop=None, edit=None, end=True, extra=None,
             helpers=True):
    """a log as the VxD writes it, its numbers made to pass; drop names a line to
    leave out, edit(word, fields) may change a line's fields; helpers False leaves
    out the helpers' lines of the counter and the stalls below VMM 3.0Ah"""
    out = ["vxd: clock: VMM %x.%02x" % (vmm >> 8, vmm & 0xFF)]

    def put(word, f):
        if drop == word:
            return
        if edit:
            edit(word, f)
        out.append("RDCVWT " + word + " " + " ".join("%s=%s" % kv for kv in f))

    put("begin", [("image", image), ("vmm", "%04x" % vmm), ("hold", "120"), ("trials", "20")])
    if vmm < 0x030A and helpers:
        out.append("vxd: clock: over 100 counts of Get_System_Time, the time-stamp counter, %d ticks a millisecond, "
                   "confirms the waits and makes the stalls" % (tpm + tpm // 32))
    put("prepare", [("rc", "0"), ("clock", "systime" if vmm < 0x030A else "vtd")])
    put("arm", [("rc", "0"), ("clock", clock)])
    if image == "RDCVWN":
        put("drop", [("counter", "0")])
        if helpers:
            out.append("vxd: clock: a stall made of port 80h reads, 31234 a millisecond")
    put("run", [("clock", clock)])
    t0 = 0x1_2345_6789
    t1 = t0 + tpm * 3000
    put("cal", [("secs", "3"), ("t0h", "%x" % (t0 >> 32)), ("t0l", "%x" % (t0 & 0xFFFFFFFF)), ("t1h", "%x" % (t1 >> 32)),
                ("t1l", "%x" % (t1 & 0xFFFFFFFF)), ("g0", "5000"), ("g1", "8000"), ("tpm", str(tpm)),
                ("tpus", str((tpm + 999) // 1000))])
    put("irqon", [("reads", "1000"), ("set", "0")])
    n = 0
    hold = 120 * tpm
    for i in range(TRIALS):
        for kind, length in KINDS:
            for var in VARIANTS:
                need = length * tpm // 1000
                fl = [("i", str(i)), ("kind", kind), ("len", str(length)), ("var", var), ("ticks", str(need + 3000)),
                      ("need", str(need)), ("ok", "1"), ("r", "0"), ("hold", str(hold)), ("g0", "9000"),
                      ("g1", "9000" if clock == "systime" else "9001"), ("g2", "9120"), ("s0", "0"), ("s1", "1"),
                      ("s2", "0"), ("vr", "0" if vmm < 0x030A else "5000"), ("vb", "2"), ("vs", "10"),
                      ("vf", "0" if vmm < 0x030A else str(int(120 * VTD_PER_MS) - 100)), ("vn", "-300")]
                n += 1
                put("trial", fl)
    out.append("vxd: figures end: events 10")
    if extra:
        out.extend(extra)
    if end:
        put("end", [("trials", str(n)), ("fails", "0")])
    return "\n".join(out) + "\n"


def self_test():
    fails = [0]

    def expect(label, cond):
        if not cond:
            print("FAIL self-test: " + label)
            fails[0] += 1

    def run(leg, texts):
        return verdict(leg, texts)

    def failed_checks(leg, texts):
        ok, out, s = run(leg, texts)
        return ok, [n for st in s["starts"] for n in st["failed"]]

    good = {
        "s1-w30": [make_log("RDCVWT", 0x0300, "systime"), make_log("RDCVWN", 0x0300, "systime")],
        "s2-w31": [make_log("RDCVWT", 0x030A, "vtd"), make_log("RDCVWS", 0x030A, "systime")],
        "s3-w95": [make_log("RDCVWT", 0x0400, "vtd")],
        "s4-w98se": [make_log("RDCVWT", 0x040A, "vtd")],
    }
    for leg, texts in good.items():
        ok, out, s = run(leg, texts)
        expect("a good %s passes (%s)" % (leg, "; ".join(l for l in out if l.startswith("FAIL"))), ok)
    ok, _, _ = run("s2-w31", list(reversed(good["s2-w31"])))
    expect("s2-w31's logs in either order", ok)

    def one(word, key, value, which=0, var=None, kind=None):
        """an edit of the which-th line of word (a trial's of var and kind when given)"""
        count = [0]

        def ed(w, f):
            if w != word:
                return
            d = dict(f)
            if var and d.get("var") != var:
                return
            if kind and (d.get("kind"), d.get("len")) != kind:
                return
            if count[0] == which:
                for j, (k, v) in enumerate(f):
                    if k == key:
                        f[j] = (k, value(v) if callable(value) else value)
            count[0] += 1
        return ed

    vtd = dict(image="RDCVWT", vmm=0x040A, clock="vtd")
    sys_ = dict(image="RDCVWS", vmm=0x030A, clock="systime")
    cases = [
        # (label, leg, logs, the check that must fail)
        ("a sleep one tick short", "s4-w98se",
         [make_log(edit=one("trial", "ticks", lambda v: str(1000 * 3000 - 1), kind=("sleep", "1000")), **vtd)],
         "no wait or stall shorter than its length by the counter"),
        ("a stall one tick short, after", "s4-w98se",
         [make_log(edit=one("trial", "ticks", lambda v: str(5000 * 3000 - 1), var="after", kind=("udelay", "5000")),
                   **vtd)], "no wait or stall shorter than its length by the counter"),
        ("a wait ended by its event", "s4-w98se", [make_log(edit=one("trial", "r", "1", kind=("wait", "5000")), **vtd)],
         "no wait ended by its event"),
        ("the request not standing at a hold's end", "s4-w98se", [make_log(edit=one("trial", "s1", "0", 7), **vtd)],
         "the timer's request standing at each hold's end"),
        ("the request still standing after a hold", "s4-w98se", [make_log(edit=one("trial", "s2", "1", 9), **vtd)],
         "the request not standing at the first read with interrupts on"),
        ("Get_System_Time ahead of a hold on 3.0", "s1-w30",
         [make_log("RDCVWT", 0x0300, "systime", edit=one("trial", "g1", "9123", 3)), good["s1-w30"][1]],
         "Get_System_Time not ahead of the time across each hold"),
        ("3.0: the counter not making the stalls", "s1-w30",
         [make_log("RDCVWT", 0x0300, "systime", helpers=False), good["s1-w30"][1]], "the counter makes the stalls"),
        ("3.0: a stall of port 80h reads with the counter there", "s1-w30",
         [make_log("RDCVWT", 0x0300, "systime", extra=["vxd: clock: a stall made of port 80h reads, 31234 a millisecond"]),
          good["s1-w30"][1]], "the counter makes the stalls"),
        ("3.0: the counter not dropped", "s1-w30",
         [good["s1-w30"][0], make_log("RDCVWN", 0x0300, "systime", drop="drop")], "the counter dropped by the host"),
        ("3.0: the stalls port 80h reads at 1,000 a millisecond", "s1-w30",
         [good["s1-w30"][0], make_log("RDCVWN", 0x0300, "systime", helpers=False,
                                      extra=["vxd: clock: a stall made of port 80h reads, 1000 a millisecond"])],
         "the stalls port 80h reads at the rate taken"),
        ("3.0 without the counter: a stall after a hold short", "s1-w30",
         [good["s1-w30"][0], make_log("RDCVWN", 0x0300, "systime", edit=one(
             "trial", "ticks", lambda v: str(3000 * 3000 - 1), var="after", kind=("udelay", "3000")))],
         "no wait or stall shorter than its length by the counter"),
        ("3.0 without the counter: a sleep inside a hold short", "s1-w30",
         [good["s1-w30"][0], make_log("RDCVWN", 0x0300, "systime", edit=one(
             "trial", "ticks", lambda v: str(5000 * 3000 - 1), var="in", kind=("sleep", "5000")))],
         "no wait or stall shorter than its length by the counter"),
        ("s1-w30 with one log", "s1-w30", [good["s1-w30"][0]], None),
        ("Get_System_Time ahead of a hold on 3.1", "s2-w31",
         [good["s2-w31"][0], make_log(edit=one("trial", "g1", "9123", 3), **sys_)],
         "Get_System_Time not ahead of the time across each hold"),
        ("VTD's count ahead of the time in a hold", "s4-w98se",
         [make_log(edit=one("trial", "vf", "143327", 5), **vtd)],
         "VTD's count not ahead of the time inside each hold"),
        ("VTD never read in a hold", "s4-w98se", [make_log(edit=one("trial", "vr", "0", 5), **vtd)],
         "VTD's count not ahead of the time inside each hold"),
        ("no reads with interrupts on", "s4-w98se", [make_log(edit=one("irqon", "reads", "0"), **vtd)],
         "VPICD's request found standing at no more than 10 of 1000 reads with interrupts on"),
        ("a hold one tick short", "s4-w98se", [make_log(edit=one("trial", "hold", str(120 * 3000000 - 1), 4), **vtd)],
         "each hold at least 120 ms by the VxD's rate"),
        ("one index twice, another missing", "s4-w98se",
         [make_log(edit=one("trial", "i", "0", 14, var="in", kind=("sleep", "1000")), **vtd)],
         "every trial present (20 of each length, each way)"),
        ("no end line", "s4-w98se", [make_log(end=False, **vtd)], "the end line, its count of trials the log's"),
        ("the end line's count not the log's", "s4-w98se", [make_log(edit=one("end", "trials", "279"), **vtd)],
         "the end line, its count of trials the log's"),
        ("a trial missing", "s4-w98se", [make_log(edit=one("trial", "len", "4000", 11), **vtd)],
         "every trial present (20 of each length, each way)"),
        ("the VxD's rate two ticks off the counts'", "s4-w98se", [make_log(edit=one("cal", "tpm", "3000002"), **vtd)],
         "the rate the VxD used is the log's counts' (within a tick a millisecond)"),
        ("Get_System_Time 61 ms off over the seconds", "s4-w98se", [make_log(edit=one("cal", "g1", "8061"), **vtd)],
         "Get_System_Time over the same seconds within 2 per cent"),
        ("eleven of the reads with interrupts on standing", "s4-w98se",
         [make_log(edit=one("irqon", "set", "11"), **vtd)],
         "VPICD's request found standing at no more than 10 of 1000 reads with interrupts on"),
        ("the wrong VMM for the leg", "s3-w95", [make_log(**vtd)], "VMM 0400 to 0400"),
        ("the wrong clock for the leg", "s4-w98se", [make_log(image="RDCVWT", vmm=0x040A, clock="systime")],
         "the clock vtd"),
        ("the helpers not prepared", "s4-w98se", [make_log(edit=one("prepare", "rc", "-2"), **vtd)],
         "the helpers prepared"),
        ("the helpers not armed", "s4-w98se", [make_log(edit=one("arm", "rc", "-4"), **vtd)], "the helpers armed"),
        ("no calibration", "s4-w98se", [make_log(drop="cal", **vtd)], "the counter's rate taken"),
        ("no begin line", "s4-w98se", [make_log(drop="begin", **vtd)], None),
        ("the wrong image", "s4-w98se", [make_log(image="RDCVWS", vmm=0x040A, clock="vtd")], None),
        ("s2-w31 with one log", "s2-w31", [good["s2-w31"][0]], None),
        ("s2-w31 with one image twice", "s2-w31", [good["s2-w31"][0], good["s2-w31"][0]], None),
        ("s4-w98se with its image twice", "s4-w98se", [make_log(**vtd), make_log(**vtd)], None),
    ]
    for label, leg, texts, check in cases:
        ok, failed = failed_checks(leg, texts)
        expect("%s fails the leg" % label, not ok)
        if check is not None:
            expect("%s fails its check (%s; got %s)" % (label, check, failed), check in failed)
    # the edges that pass: a trial exactly its length, VTD's sum exactly its limit,
    # ten reads standing, Get_System_Time 60 ms off over three seconds
    edges = [
        ("a sleep exactly its length", make_log(edit=one("trial", "ticks", str(1000 * 3000), kind=("sleep", "1000")),
                                                **vtd)),
        ("VTD's sum exactly its limit", make_log(edit=one("trial", "vf", "143326", 5), **vtd)),
        ("ten reads standing", make_log(edit=one("irqon", "set", "10"), **vtd)),
        ("Get_System_Time 60 ms off", make_log(edit=one("cal", "g1", "8060"), **vtd)),
    ]
    ok, out, _ = run("s1-w30", [good["s1-w30"][0], make_log("RDCVWN", 0x0300, "systime", edit=one(
        "trial", "ticks", lambda v: str(20000 * 3000 - 1), var="after", kind=("sleep", "20000")))])
    expect("3.0 without the counter: a sleep after a hold short is observed, not failed (%s)"
           % "; ".join(l for l in out if l.startswith("FAIL")), ok)
    expect("and its count observed", any("the stated limit): 1 (" in l for l in out))
    ok, out, _ = run("s1-w30", [make_log("RDCVWT", 0x0300, "systime", edit=one("trial", "g1", "9122", 3)),
                                good["s1-w30"][1]])
    expect("Get_System_Time on 3.0 the hold's time and two across it passes (%s)"
           % "; ".join(l for l in out if l.startswith("FAIL")), ok)
    ok, out, _ = run("s2-w31", [good["s2-w31"][0], make_log(edit=one("trial", "g1", "9122", 3), **sys_)])
    expect("Get_System_Time on 3.1 the hold's time and two across it passes (%s)"
           % "; ".join(l for l in out if l.startswith("FAIL")), ok)
    for label, text in edges:
        ok, out, _ = run("s4-w98se", [text])
        expect("%s passes (%s)" % (label, "; ".join(l for l in out if l.startswith("FAIL"))), ok)
    print("verdict.py self-test: %d failures" % fails[0])
    return 1 if fails[0] else 0


def main():
    a = sys.argv[1:]
    if a == ["--self-test"]:
        return self_test()
    leg, logs, jout = None, [], None
    i = 0
    while i < len(a):
        if a[i] == "--leg" and i + 1 < len(a):
            leg = a[i + 1]
            i += 2
        elif a[i] == "--json" and i + 1 < len(a):
            jout = a[i + 1]
            i += 2
        else:
            logs.append(a[i])
            i += 1
    if leg not in LEGS or not logs:
        print(__doc__)
        return 2
    texts = []
    for p in logs:
        with open(p, "rb") as f:
            texts.append(f.read().decode("latin-1"))
    ok, out, summary = verdict(leg, texts)
    for line in out:
        print(line)
    if jout:
        with open(jout, "w") as f:
            json.dump(summary, f, indent=1)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
