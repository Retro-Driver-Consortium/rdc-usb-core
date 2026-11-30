#!/usr/bin/env python3
"""vxdh-services.py - hostlib/vxd/services.txt: the placeholder include of this
repository's compile check, and the check of its numbers against the Windows 3.0
and 3.1 kits (design record 0035, sections 5.2, 5.4 and 6; question 73).

services.txt lists every VxD service the helpers call, with the number the
records state for it as a check value and whether each Windows release has it.
The numbers an image executes are never this file's: each host generates its
include from its own kit at each build and checks it against this file.

    python scripts/vxdh-services.py gen <out.inc>
        writes the NASM include the compile check assembles hostlib/vxd's assembly
        against: every symbol of services.txt defined with a placeholder value
        (0FFFFh in the high word, the row's index in the low), so that nothing
        assembled against it can pass for an image's operand
    python scripts/vxdh-services.py kits --win31 <dir> --win30 <dir>
        reads each kit's VMM.INC, VTD.INC and VPICD.INC, each held to its
        SHA-256 below, and checks every row: a release marked "yes" has the
        service at the row's number in its device's table, and the device's id
        is the one the number is called with (VMM 1, VPICD 3, VTD 5); a release
        marked "no" has no service of that name. <dir> is the folder holding the
        three files: the
        Windows 3.1 DDK's 386/INCLUDE, the Windows 3.0 DDK's first virtual device
        disk's INCLUDE, expanded from its compressed files. The Windows 95 column
        is rdc-usb-windows's build's to check, against the Windows 98 SE DDK
    python scripts/vxdh-services.py kitinc --win31 <dir> <out.inc>
        writes the NASM include of the test images of tests/vxdwait (design
        record 0035, section 13, question 1218), which are not a host's: every
        row first checked against the Windows 3.1 kit as kits checks it, the kit
        held to its SHA-256, then each symbol defined with its device's id in the
        high word and its number in the kit's table in the low; a failure writes
        nothing
    python scripts/vxdh-services.py --self-test

What a number is (as rdc-usb-windows's scripts/vxdsvc.py reads a table): a
table opens with "Begin_Service_Table <Dev>" and ends with "End_Service_Table";
each "<Dev>_Service <name>" row inside it is the next service, numbered from 0.
These kits' tables hold no conditional; one found inside a table stops the
check rather than be numbered by a guess. Python 3, standard library only.
"""

import hashlib
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
SERVICES = os.path.join(ROOT, "hostlib", "vxd", "services.txt")
DEVICE_IDS = {"VMM": 1, "VPICD": 3, "VTD": 5}
RELEASES = ("3.0", "3.1x", "95")

# (kit, file, SHA-256 of the file as the kit holds it)
KIT_FILES = {
    "win31": {"VMM.INC": "37a636e5a3591cd7e29359a3606bf752236eea2eb930928d1fdafc6bc1c4d23b",
              "VTD.INC": "aa6f4ee931cdcd113c47d17ed3cf4f4ad218f0832d016a05d85baf477f6c1f4b",
              "VPICD.INC": "71dc75cc9511c57a8cf298ac1eda70d1fbfbe462b18f46ab7e3841184257e968"},
    "win30": {"VMM.INC": "28bd6edaba10434dfcad26bfcdab8dbd1a3cc28100cd6910c67397d8c05f92e9",
              "VTD.INC": "c9de8d18f2dc8529b9ea64e9f974aefdac3c4af6792ce60d958adff3414a695f",
              "VPICD.INC": "2727ec5678b3a6085958d95542764526b25e518070473dccd580334044db5661"},
}
KIT_RELEASE = {"win31": "3.1x", "win30": "3.0"}


def parse_services(text):
    """The rows of services.txt: dicts of device, name, symbol, number and the
    releases, in order. A malformed row raises ValueError."""
    rows = []
    for n, line in enumerate(text.replace("\r\n", "\n").split("\n"), 1):
        s = line.strip()
        if not s or s.startswith("#"):
            continue
        f = s.split(None, 7)
        if len(f) < 8:
            raise ValueError("services.txt line %d: %d fields, 8 wanted" % (n, len(f)))
        dev, name, sym, num = f[0], f[1], f[2], f[3]
        if dev not in DEVICE_IDS:
            raise ValueError("services.txt line %d: device %s unknown" % (n, dev))
        if sym != "SVC_%s_%s" % (dev, name.lstrip("_")):
            raise ValueError("services.txt line %d: symbol %s is not SVC_%s_%s" % (n, sym, dev, name.lstrip("_")))
        m = re.match(r"^([0-9A-Fa-f]+)h$", num)
        if not m:
            raise ValueError("services.txt line %d: number %s is not hexadecimal with h" % (n, num))
        have = {}
        for rel, v in zip(RELEASES, f[4:7]):
            if v not in ("yes", "no"):
                raise ValueError("services.txt line %d: %s column %r" % (n, rel, v))
            have[rel] = v == "yes"
        rows.append({"dev": dev, "name": name, "sym": sym, "num": int(m.group(1), 16), "have": have,
                     "line": n})
    if len(set(r["sym"] for r in rows)) != len(rows):
        raise ValueError("services.txt: a symbol listed twice")
    return rows


def read_services():
    with open(SERVICES, "rb") as f:
        return parse_services(f.read().decode("ascii"))


def placeholder(rows):
    out = ["; Generated by scripts\\vxdh-services.py from hostlib\\vxd\\services.txt; not tracked.",
           "; Placeholder values (0FFFFh in the high word): a compile check only, never an image's operand."]
    for i, r in enumerate(rows):
        out.append("%%define %s 0x%08X" % (r["sym"], 0xFFFF0000 | i))
    return out


def table(text, dev):
    """[(number, name)] of the device's service table."""
    out = []
    inside = False
    for line in text.replace("\r\n", "\n").split("\n"):
        s = line.split(";", 1)[0].strip()
        if re.match(r"Begin_Service_Table\s+(\w+)", s, re.I):
            inside = re.match(r"Begin_Service_Table\s+(\w+)", s, re.I).group(1).upper() == dev
            continue
        if re.match(r"End_Service_Table", s, re.I):
            inside = False
            continue
        if not inside:
            continue
        if re.match(r"(if\w*|else\w*|endif)(\s|$|<)", s, re.I):
            raise ValueError("a conditional inside the %s table: %r" % (dev, s))
        m = re.match(r"(\w+?)_Service\s+(\w+)", s)
        if m and m.group(1).upper() == dev:
            out.append((len(out), m.group(2)))
    return out


def device_ids(text):
    ids = {}
    for m in re.finditer(r"^\s*(\w+)_Device_ID\s+EQU\s+([0-9A-Fa-f]+)h", text, re.M | re.I):
        ids[m.group(1).upper()] = int(m.group(2), 16)
    return ids


def check_kit(rows, release, vmm_text, vtd_text, vpicd_text=""):
    """The failures of one kit against the rows' column for its release."""
    errs = []
    ids = device_ids(vmm_text)
    tables = {"VMM": dict((name, n) for n, name in table(vmm_text, "VMM")),
              "VTD": dict((name, n) for n, name in table(vtd_text, "VTD")),
              "VPICD": dict((name, n) for n, name in table(vpicd_text, "VPICD"))}
    for dev, want in DEVICE_IDS.items():
        if ids.get(dev) != want:
            errs.append("%s: %s_Device_ID is %r, %d wanted" % (release, dev, ids.get(dev), want))
    for r in rows:
        got = tables[r["dev"]].get(r["name"])
        if r["have"][release]:
            if got is None:
                errs.append("%s: %s %s marked yes, not in the kit's table" % (release, r["dev"], r["name"]))
            elif got != r["num"]:
                errs.append("%s: %s %s is number %02Xh in the kit, %02Xh in services.txt"
                            % (release, r["dev"], r["name"], got, r["num"]))
        elif got is not None:
            errs.append("%s: %s %s marked no, in the kit's table as %02Xh" % (release, r["dev"], r["name"], got))
    return errs


def kit_include(rows, vmm_text, vtd_text, vpicd_text):
    """The include's lines from one kit's texts (the Windows 3.1 kit's): every row
    checked as check_kit checks it, then each symbol defined from the kit's own
    table and device ids. A failure raises ValueError with the failures."""
    errs = check_kit(rows, "3.1x", vmm_text, vtd_text, vpicd_text)
    if errs:
        raise ValueError("; ".join(errs))
    ids = device_ids(vmm_text)
    tables = {"VMM": dict((name, n) for n, name in table(vmm_text, "VMM")),
              "VTD": dict((name, n) for n, name in table(vtd_text, "VTD")),
              "VPICD": dict((name, n) for n, name in table(vpicd_text, "VPICD"))}
    out = ["; Generated by scripts\\vxdh-services.py kitinc from the Windows 3.1 kit's tables; not tracked.",
           "; For the test images of tests\\vxdwait only (question 1218)."]
    for r in rows:
        out.append("%%define %s 0x%08X" % (r["sym"], (ids[r["dev"]] << 16) | tables[r["dev"]][r["name"]]))
    return out


def read_kit(kit, folder):
    texts = {}
    for name, want in KIT_FILES[kit].items():
        p = None
        for cand in os.listdir(folder):
            if cand.upper() == name:
                p = os.path.join(folder, cand)
        if p is None:
            raise SystemExit("vxdh-services.py: no %s in %s" % (name, folder))
        raw = open(p, "rb").read()
        got = hashlib.sha256(raw).hexdigest()
        if got != want:
            raise SystemExit("vxdh-services.py: %s is not the recorded file (SHA-256 %s, recorded %s)" % (p, got, want))
        texts[name] = raw.decode("latin-1")
    return texts


def run_kits(args):
    rows = read_services()
    kits = {}
    i = 0
    while i < len(args):
        if args[i] in ("--win31", "--win30") and i + 1 < len(args):
            kits[args[i][2:]] = args[i + 1]
            i += 2
        else:
            print(__doc__)
            return 2
    if set(kits) != {"win31", "win30"}:
        print("vxdh-services.py kits: both --win31 and --win30 are needed")
        return 2
    fails = 0
    for kit in ("win30", "win31"):
        t = read_kit(kit, kits[kit])
        errs = check_kit(rows, KIT_RELEASE[kit], t["VMM.INC"], t["VTD.INC"], t["VPICD.INC"])
        for e in errs:
            print("FAIL " + e)
        fails += len(errs)
        print("%s kit (Windows %s): %d services checked, %d failures"
              % (kit, KIT_RELEASE[kit], len(rows), len(errs)))
    print("services check: %d failures" % fails)
    return 1 if fails else 0


def self_test():
    fails = [0]

    def expect(label, cond):
        if not cond:
            print("FAIL self-test: " + label)
            fails[0] += 1

    good = ("# head\nVMM  Get_VMM_Version  SVC_VMM_Get_VMM_Version  00h  yes yes yes  why\n"
            "VTD  VTD_Get_Real_Time  SVC_VTD_VTD_Get_Real_Time  01h  no yes yes  the clock\n")
    rows = parse_services(good)
    expect("two rows read", len(rows) == 2 and rows[1]["num"] == 1 and not rows[1]["have"]["3.0"])
    for bad, label in ((good.replace("SVC_VMM_Get", "SVC_Get"), "a symbol not in the generator's form"),
                       (good.replace("00h", "00"), "a number without h"),
                       (good.replace("yes yes yes", "yes maybe yes"), "a column neither yes nor no"),
                       (good + "VMM Get_VMM_Version SVC_VMM_Get_VMM_Version 00h yes yes yes again\n",
                        "a symbol twice"),
                       ("VXD A SVC_VXD_A 00h yes yes yes x\n", "an unknown device")):
        try:
            parse_services(bad)
            expect(label + " refused", False)
        except ValueError:
            pass
    vmm = ("VMM_Device_ID EQU 00001h\nVPICD_Device_ID EQU 00003h\nVTD_Device_ID EQU 00005h\n"
           "Begin_Service_Table VMM, VMM\n"
           "VMM_Service Get_VMM_Version, LOCAL ; comment\n\nEnd_Service_Table VMM, VMM\n")
    vtd31 = "Begin_Service_Table VTD\nVTD_Service VTD_Get_Version\nVTD_Service VTD_Get_Real_Time\nEnd_Service_Table VTD\n"
    vtd30 = "Begin_Service_Table VTD\nVTD_Service VTD_Get_Version\nEnd_Service_Table VTD\n"
    expect("a kit that agrees passes", not check_kit(rows, "3.1x", vmm, vtd31))
    expect("a release marked no that lacks it passes", not check_kit(rows, "3.0", vmm, vtd30))
    expect("a service marked no but present fails", check_kit(rows, "3.0", vmm, vtd31))
    expect("a service marked yes but absent fails", check_kit(rows, "3.1x", vmm, vtd30))
    expect("a number that differs fails",
           check_kit(rows, "3.1x", vmm, vtd31.replace("Get_Version\n", "Get_Version\nVTD_Service X\n")))
    expect("a device id that differs fails", check_kit(rows, "3.1x", vmm.replace("00005h", "00006h"), vtd31))
    pic = parse_services("VPICD VPICD_Get_IRQ_Complete_Status SVC_VPICD_VPICD_Get_IRQ_Complete_Status "
                         "01h yes yes yes x\n")
    pict = ("Begin_Service_Table VPICD\nVPICD_Service VPICD_Get_Version\n"
            "VPICD_Service VPICD_Get_IRQ_Complete_Status\nEnd_Service_Table VPICD\n")
    expect("a VPICD row read against VPICD's table passes", not check_kit(pic, "3.0", vmm, vtd30, pict))
    expect("a VPICD row not in VPICD's table fails", check_kit(pic, "3.0", vmm, vtd30, vtd30))
    expect("VPICD's id that differs fails", check_kit(pic, "3.0", vmm.replace("00003h", "00004h"), vtd30, pict))
    try:
        table(vmm.replace("VMM_Service Get", "IFDEF X\nVMM_Service Get"), "VMM")
        expect("a conditional inside a table refused", False)
    except ValueError:
        pass
    inc = kit_include(pic + parse_services(good), vmm, vtd31, pict)
    expect("the kit's include gives each id and number",
           "%define SVC_VPICD_VPICD_Get_IRQ_Complete_Status 0x00030001" in inc
           and "%define SVC_VTD_VTD_Get_Real_Time 0x00050001" in inc
           and "%define SVC_VMM_Get_VMM_Version 0x00010000" in inc)
    try:
        kit_include(rows, vmm, vtd30, pict)
        expect("the kit's include refused where a row disagrees with the kit", False)
    except ValueError:
        pass
    ph = placeholder(rows)
    expect("the placeholder include defines every symbol", len([l for l in ph if l.startswith("%define")]) == 2)
    expect("a placeholder carries 0FFFFh in the high word", "0xFFFF0001" in ph[-1])
    try:
        read_services()
    except (OSError, ValueError) as e:
        print("FAIL self-test: services.txt: %s" % e)
        fails[0] += 1
    print("vxdh-services.py self-test: %d failures" % fails[0])
    return 1 if fails[0] else 0


def main():
    a = sys.argv[1:]
    if a == ["--self-test"]:
        return self_test()
    if len(a) == 2 and a[0] == "gen":
        lines = placeholder(read_services())
        with open(a[1], "wb") as f:
            f.write(("\r\n".join(lines) + "\r\n").encode("ascii"))
        print("vxdh-services.py: %d placeholder symbols written to %s" % (len(lines) - 2, a[1]))
        return 0
    if a and a[0] == "kits":
        return run_kits(a[1:])
    if len(a) == 4 and a[0] == "kitinc" and a[1] == "--win31":
        k = read_kit("win31", a[2])
        try:
            lines = kit_include(read_services(), k["VMM.INC"], k["VTD.INC"], k["VPICD.INC"])
        except ValueError as e:
            print("vxdh-services.py kitinc: the kit disagrees with services.txt: %s" % e)
            return 1
        with open(a[3], "wb") as f:
            f.write(("\r\n".join(lines) + "\r\n").encode("ascii"))
        print("vxdh-services.py: %d symbols from the Windows 3.1 kit written to %s" % (len(lines) - 2, a[3]))
        return 0
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main())
