# Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
"""Check the core package version and the stamps that use it."""

import argparse
from datetime import date
from pathlib import Path
import re
import subprocess
import sys
import unittest


ROOT = Path(__file__).resolve().parent.parent
HEADER = "rdcuqual/rdcu_version.h"
QUAL = "rdcuqual/qual.h"
MAIN = "rdcuqual/main.c"
DOTTED = r"(?:0|[1-9][0-9]*)(?:\.(?:0|[1-9][0-9]*)){3}"
C_STRING = r'"(?:\\.|[^"\\])*"'
C_CHAR = r"'(?:\\.|[^'\\])*'"
C_TOKEN = re.compile(C_STRING + "|" + C_CHAR + r"|/\*.*?\*/|//[^\n]*", re.S)
STRING_RUN = re.compile(r"(" + C_STRING + r"(?:\s*" + C_STRING + r")*)|" + C_CHAR, re.S)
BANNER = re.compile(r"^RDCUQUAL\s+v?(?=[0-9%])", re.I)
BANNER_FORMAT = re.compile(r"^RDCUQUAL\s+%s(?=\s|\\[nrt]|$)")
BANNER_CALL = re.compile(r"\bq?printf\s*\(\s*\Z")
VERSION_ARG = re.compile(r"\s*,\s*TOOL_VERSION\s*(?=[,)])")
MAIN_BANNERS = 5
RESOURCE_FIELDS = re.compile(
    r'^\s*(?:(FILEVERSION|PRODUCTVERSION)\s+|VALUE\s+"(FileVersion|ProductVersion)"\s*,\s*)(.*)$',
    re.I | re.M,
)
DRIVER_VER = re.compile(r"^\s*DriverVer\s*=\s*([^;]*?)(?:;.*)?$", re.I)


def without_comments(text):
    return C_TOKEN.sub(
        lambda m: re.sub(r"[^\n]", " ", m[0]) if m[0].startswith("/") else m[0],
        text,
    )


def definitions(text, name):
    return re.findall(r"^[ \t]*#[ \t]*define[ \t]+" + name + r"\b([^\n]*)",
                      without_comments(text), re.M)


def check_banners(path, source):
    source = without_comments(source)
    faults = []
    banners = 0
    for match in STRING_RUN.finditer(source):
        if match[1] is None:
            continue
        # C joins adjacent string literals before printf reads its format.
        text = "".join(token[1:-1] for token in re.findall(C_STRING, match[0], re.S))
        if not BANNER.match(text):
            continue
        banners += 1
        if (not BANNER_FORMAT.match(text) or
                not BANNER_CALL.search(source, 0, match.start()) or
                not VERSION_ARG.match(source, match.end())):
            line = source.count("\n", 0, match.start()) + 1
            faults.append(f"{path}:{line}: use RDCUQUAL %s with TOOL_VERSION in the banner")
    if path == MAIN and banners < MAIN_BANNERS:
        faults.append(f"{path}: expected at least {MAIN_BANNERS} RDCUQUAL version banners, found {banners}")
    return faults


def check_version(files):
    faults = []
    for path in (HEADER, QUAL, MAIN):
        if path not in files:
            faults.append(f"{path}: missing version source or consumer")
    if faults:
        return faults

    values = definitions(files[HEADER], "XHCI_VER_STR")
    version = re.fullmatch(r'\s*"(' + DOTTED + r')"\s*', values[0]) if len(values) == 1 else None
    if not version or any(int(part) > 65535 for part in version[1].split(".")):
        return [f'{HEADER}: expected one XHCI_VER_STR with four decimal version components']
    dotted = version[1]
    parts = dotted.split(".")

    qual = without_comments(files[QUAL])
    if not re.search(r'^[ \t]*#[ \t]*include[ \t]+"rdcu_version\.h"[ \t]*$', qual, re.M):
        faults.append(f'{QUAL}: include rdcu_version.h for the package version')
    if [value.strip() for value in definitions(qual, "TOOL_VERSION")] != ["XHCI_VER_STR"]:
        faults.append(f"{QUAL}: TOOL_VERSION must take XHCI_VER_STR from {HEADER}")

    for path, source in sorted(files.items()):
        suffix = Path(path).suffix.lower()
        if suffix in (".c", ".h") and path.startswith("rdcuqual/") and path != HEADER:
            faults.extend(check_banners(path, source))
        elif suffix in (".rc", ".rc2"):
            resource = without_comments(source)
            for match in RESOURCE_FIELDS.finditer(resource):
                numeric, string, value = match.groups()
                if numeric:
                    correct = re.split(r"\s*,\s*", value.strip()) == parts
                else:
                    correct = value.strip() in (f'"{dotted}"', f'"{dotted}\\0"')
                if not correct:
                    line = resource.count("\n", 0, match.start(1 if numeric else 2)) + 1
                    faults.append(f"{path}:{line}: {numeric or string} must match {dotted}")
        elif suffix in (".inf", ".inx"):
            for line, text in enumerate(source.splitlines(), 1):
                entry = DRIVER_VER.fullmatch(text)
                if entry:
                    date, comma, value = entry[1].partition(",")
                    if not date.strip() or not comma or value.strip() != dotted:
                        faults.append(f"{path}:{line}: DriverVer must have a date and version {dotted}")
    return faults


class VersionTests(unittest.TestCase):
    def setUp(self):
        self.help_banner = ('printf("RDCUQUAL " /* format */ "%s - help\\n" "Usage",\n'
                            '       TOOL_VERSION);\n')
        self.files = {
            HEADER: '#define XHCI_VER_STR "2.3.4.5"\n',
            QUAL: '#include "rdcu_version.h"\n#define TOOL_VERSION XHCI_VER_STR\n',
            MAIN: self.help_banner + (
                'qprintf("RDCUQUAL %s - usage\\n", TOOL_VERSION);\n'
                'qprintf("RDCUQUAL %s - quick scan\\n", TOOL_VERSION);\n'
                'qprintf("RDCUQUAL %s (build %s) - EDD\\n", TOOL_VERSION, TOOL_BUILD);\n'
                'qprintf("RDCUQUAL %s (build %s) - report\\n", TOOL_VERSION, TOOL_BUILD);\n'
                '/* printf("RDCUQUAL 2.3.4.6"); */\n'
                'printf("RDCUQUAL --help for options\\n");\n'),
            "driver.rc": (' FILEVERSION 2,3,4,5\n PRODUCTVERSION 2, 3, 4, 5\n'
                          ' VALUE "FileVersion", "2.3.4.5\\0"\n'
                          ' VALUE "ProductVersion", "2.3.4.5"\n'),
            "driver.inf": f' [Version]\n DriverVer = {date.today():%m/%d/%Y},2.3.4.5 ; sample\n',
        }

    def test_match(self):
        self.assertEqual(check_version(self.files), [])

    def test_mismatches(self):
        for path, before, after, diagnostic in (
            (HEADER, "2.3.4.5", "2.3.4", HEADER),
            (QUAL, '#include "rdcu_version.h"', '/* #include "rdcu_version.h" */', QUAL),
            (QUAL, "TOOL_VERSION XHCI_VER_STR", 'TOOL_VERSION "2.3.4.6"', QUAL),
            (MAIN, '       TOOL_VERSION);', '       "2.3.4.6");', f"{MAIN}:1"),
            (MAIN, '/* format */ "%s', '/* format */ "2.3.4.6', f"{MAIN}:1"),
            (MAIN, 'RDCUQUAL %s - usage', 'RDCUQUAL 2.3.4.6 - usage', f"{MAIN}:3"),
            ("driver.rc", "2,3,4,5", "2,3,4,6", "driver.rc:1: FILEVERSION"),
            ("driver.rc", "2, 3, 4, 5", "2, 3, 4, 6", "driver.rc:2: PRODUCTVERSION"),
            ("driver.rc", '2.3.4.5\\0', '2.3.4.6\\0', "driver.rc:3: FileVersion"),
            ("driver.rc", '2.3.4.5"', '2.3.4.6"', "driver.rc:4: ProductVersion"),
            ("driver.inf", ",2.3.4.5", ",2.3.4.6", "driver.inf:2: DriverVer"),
        ):
            with self.subTest(path=path, before=before):
                changed = dict(self.files)
                changed[path] = changed[path].replace(before, after)
                self.assertTrue(any(fault.startswith(diagnostic) for fault in check_version(changed)))

    def test_stale_banner_formats(self):
        for banner in (
            'printf("RDCUQUAL " "2.3.4.5" " - help\\n");\n',
            'printf("RDCUQUAL %d.%d.%d.%d - help\\n", 2, 3, 4, 5);\n',
        ):
            with self.subTest(banner=banner):
                changed = dict(self.files)
                changed[HEADER] = '#define XHCI_VER_STR "2.3.4.6"\n'
                changed[MAIN] = changed[MAIN].replace(self.help_banner, banner, 1)
                self.assertTrue(any(fault.startswith(f"{MAIN}:1:") for fault in check_version(changed)))

    def test_missing_banner(self):
        self.files[MAIN] = self.files[MAIN].replace(self.help_banner, "", 1)
        self.assertEqual(check_version(self.files), [
            f"{MAIN}: expected at least {MAIN_BANNERS} RDCUQUAL version banners, found 4",
        ])

    def test_banner_in_another_file(self):
        path = "rdcuqual/extra.h"
        self.files[path] = '#define STALE_BANNER "RDCUQUAL" " 2.3.4.5"\n'
        self.assertTrue(any(fault.startswith(f"{path}:1:") for fault in check_version(self.files)))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        suite = unittest.defaultTestLoader.loadTestsFromTestCase(VersionTests)
        return 0 if unittest.TextTestRunner(verbosity=2).run(suite).wasSuccessful() else 1

    try:
        paths = subprocess.check_output(
            ["git", "ls-files", "-z", "--cached", "--others", "--exclude-standard"],
            cwd=ROOT,
        ).decode("utf-8").split("\0")
        files = {}
        for path in set(paths):
            suffix = Path(path).suffix.lower()
            if suffix in (".rc", ".rc2", ".inf", ".inx") or (
                path.startswith("rdcuqual/") and suffix in (".c", ".h")
            ):
                file = ROOT / path
                if file.is_file():
                    files[path] = file.read_text(encoding="ascii")
        faults = check_version(files)
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        faults = [str(exc)]
    if faults:
        for fault in faults:
            print(f"ERROR: {fault}", file=sys.stderr)
        return 1
    print("OK: package version stamps agree with " + HEADER)
    return 0


if __name__ == "__main__":
    sys.exit(main())
