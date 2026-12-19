#!/usr/bin/env python3
"""Host tests of scripts/check-suite-coverage.py: the check on this tree,
and the planted cases it is built for in a scratch tree of their own - a
unit no suite names is caught, an exempt unit passes, a mention in a
comment line is not counted.

    python tests/test-suite-coverage.py

Exit 0 when every case passes. Each planted case works in a scratch folder
of its own, deleted after it.
"""

import importlib.util
import os
import shutil
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
spec = importlib.util.spec_from_file_location("check_suite_coverage",
                                              os.path.join(ROOT, "scripts", "check-suite-coverage.py"))
cs = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cs)

CR = "\r\n"


class Tree(object):
    def __init__(self):
        self.root = tempfile.mkdtemp(prefix="suitecov-")

    def write(self, rel, text):
        p = os.path.join(self.root, *rel.split("/"))
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "wb") as f:
            f.write(text.replace("\n", CR).encode("ascii"))

    def faults(self):
        return cs.scan(self.root)[3]

    def close(self):
        shutil.rmtree(self.root, ignore_errors=True)


class Planted(unittest.TestCase):
    """A scratch tree with one suite, one exercised unit and one orphan."""

    def setUp(self):
        self.t = Tree()
        self.t.write("scripts/test-usb.ps1", "\n".join([
            "# the host tests",
            '$Tests["suite"] = @("tests\\host\\suite.c", "src\\common\\kept.c")']) + "\n")
        self.t.write("tests/xhci98/run-host-tests.cmd", "\n".join([
            "@echo off", "rem the host suites",
            'call :run suite "suite.c ..\\..\\src\\common\\kept.c"']) + "\n")
        self.t.write("src/common/kept.c", "int kept;\n")
        self.t.write("tests/host/suite.c", "int main(void) { return 0; }\n")

    def tearDown(self):
        self.t.close()

    def test_a_missing_unit_caught(self):
        self.t.write("src/common/orphan.c", "int orphan;\n")
        faults = self.t.faults()
        self.assertEqual(len(faults), 1, faults)
        self.assertIn("src/common/orphan.c", faults[0])

    def test_an_exempt_unit_passed(self):
        self.t.write("src/common/orphan.c", "int orphan;\n")
        self.t.write("scripts/rules/untested-units.txt",
                     "src/common/orphan.c | its suite has not landed\n")
        self.assertEqual(self.t.faults(), [])

    def test_a_comment_only_mention_not_counted(self):
        self.t.write("src/common/orphan.c", "int orphan;\n")
        self.t.write("scripts/test-usb.ps1", "\n".join([
            "# the host tests",
            '$Tests["suite"] = @("tests\\host\\suite.c", "src\\common\\kept.c")',
            "# src\\common\\orphan.c is a source"]) + "\n")
        self.t.write("tests/xhci98/run-host-tests.cmd", "\n".join([
            "@echo off", "rem the host suites",
            'call :run suite "suite.c ..\\..\\src\\common\\kept.c"',
            "rem src\\common\\orphan.c is a source"]) + "\n")
        faults = self.t.faults()
        self.assertEqual(len(faults), 1, faults)
        self.assertIn("src/common/orphan.c", faults[0])

    def test_a_removed_suite_registration_uncovers_its_unit(self):
        """The test file stays on disk; only the runner's registration goes."""
        self.t.write("src/common/included.c", "int included;\n")
        self.t.write("tests/host/test_inc.c",
                     '#include "../../src/common/included.c"\nint main(void) { return 0; }\n')
        self.t.write("scripts/test-usb.ps1", "\n".join([
            "# the host tests",
            '$Tests["suite"] = @("tests\\host\\suite.c", "src\\common\\kept.c")',
            '$Tests["inc"] = @("tests\\host\\test_inc.c")']) + "\n")
        self.assertEqual(self.t.faults(), [])
        self.t.write("scripts/test-usb.ps1", "\n".join([
            "# the host tests",
            '$Tests["suite"] = @("tests\\host\\suite.c", "src\\common\\kept.c")']) + "\n")
        self.assertTrue(os.path.isfile(os.path.join(self.t.root, "tests", "host", "test_inc.c")))
        faults = self.t.faults()
        self.assertEqual(len(faults), 1, faults)
        self.assertIn("src/common/included.c", faults[0])

    def test_a_removed_command_suite_registration_uncovers_its_unit(self):
        self.t.write("src/common/included.c", "int included;\n")
        self.t.write("tests/xhci98/test_inc.c",
                     '#include "../../src/common/included.c"\nint main(void) { return 0; }\n')
        self.t.write("tests/xhci98/run-host-tests.cmd", "\n".join([
            "@echo off", "rem the host suites",
            'call :run suite "suite.c ..\\..\\src\\common\\kept.c"',
            'call :run test_inc "test_inc.c"']) + "\n")
        self.assertEqual(self.t.faults(), [])
        self.t.write("tests/xhci98/run-host-tests.cmd", "\n".join([
            "@echo off", "rem the host suites",
            'call :run suite "suite.c ..\\..\\src\\common\\kept.c"']) + "\n")
        self.assertTrue(os.path.isfile(os.path.join(self.t.root, "tests", "xhci98", "test_inc.c")))
        faults = self.t.faults()
        self.assertEqual(len(faults), 1, faults)
        self.assertIn("src/common/included.c", faults[0])

    def test_a_block_commented_registration_uncovers_its_unit(self):
        """A <# ... #> comment hides the registration; the test file stays."""
        self.t.write("src/common/included.c", "int included;\n")
        self.t.write("tests/host/test_inc.c",
                     '#include "../../src/common/included.c"\nint main(void) { return 0; }\n')
        self.t.write("scripts/test-usb.ps1", "\n".join([
            "# the host tests",
            '$Tests["suite"] = @("tests\\host\\suite.c", "src\\common\\kept.c")',
            '$Tests["inc"] = @("tests\\host\\test_inc.c")']) + "\n")
        self.assertEqual(self.t.faults(), [])
        self.t.write("scripts/test-usb.ps1", "\n".join([
            "# the host tests",
            '$Tests["suite"] = @("tests\\host\\suite.c", "src\\common\\kept.c")',
            "<#",
            '$Tests["inc"] = @("tests\\host\\test_inc.c")',
            "#>"]) + "\n")
        self.assertTrue(os.path.isfile(os.path.join(self.t.root, "tests", "host", "test_inc.c")))
        faults = self.t.faults()
        self.assertEqual(len(faults), 1, faults)
        self.assertIn("src/common/included.c", faults[0])

    def test_a_block_comment_marker_in_a_string_is_not_a_comment(self):
        self.t.write("src/common/included.c", "int included;\n")
        self.t.write("tests/host/test_inc.c",
                     '#include "../../src/common/included.c"\nint main(void) { return 0; }\n')
        self.t.write("scripts/test-usb.ps1", "\n".join([
            'Write-Output "<# not a comment"',
            "# the host tests",
            '$Tests["suite"] = @("tests\\host\\suite.c", "src\\common\\kept.c")',
            '$Tests["inc"] = @("tests\\host\\test_inc.c")']) + "\n")
        self.assertEqual(self.t.faults(), [])

    def test_a_batch_registration_after_at_rem_uncovers_its_unit(self):
        """'@rem', 'rem.' and '@::' comment a batch line out as 'rem' does."""
        self.t.write("src/common/included.c", "int included;\n")
        self.t.write("tests/xhci98/test_inc.c",
                     '#include "../../src/common/included.c"\nint main(void) { return 0; }\n')
        for remark in ("@rem ", "REM.", "@:: ", "  @ rem "):
            self.t.write("tests/xhci98/run-host-tests.cmd", "\n".join([
                "@echo off",
                'call :run suite "suite.c ..\\..\\src\\common\\kept.c"',
                remark + 'call :run test_inc "test_inc.c"']) + "\n")
            faults = self.t.faults()
            self.assertEqual(len(faults), 1, (remark, faults))
            self.assertIn("src/common/included.c", faults[0])

    def test_a_batch_registration_after_a_separator_in_a_rem_uncovers_its_unit(self):
        self.t.write("src/common/included.c", "int included;\n")
        self.t.write("tests/xhci98/test_inc.c",
                     '#include "../../src/common/included.c"\nint main(void) { return 0; }\n')
        for line in ('echo skipped & rem call :run test_inc "test_inc.c"',
                     'echo skipped && REM call :run test_inc "test_inc.c"',
                     '(rem call :run test_inc "test_inc.c")'):
            self.t.write("tests/xhci98/run-host-tests.cmd", "\n".join([
                "@echo off",
                'call :run suite "suite.c ..\\..\\src\\common\\kept.c"', line]) + "\n")
            faults = self.t.faults()
            self.assertEqual(len(faults), 1, (line, faults))
        self.t.write("tests/xhci98/run-host-tests.cmd", "\n".join([
            "@echo off", 'call :run suite "suite.c ..\\..\\src\\common\\kept.c"',
            'echo "a & rem b" & call :run test_inc "test_inc.c"']) + "\n")
        self.assertEqual(self.t.faults(), [])

    def test_a_test_helper_that_shares_a_units_name_hides_the_unit(self):
        self.t.write("src/common/orphan.c", "int orphan;\n")
        self.t.write("tests/host/orphan.c", "int helper;\n")
        self.t.write("tests/host/suite.c", '#include "orphan.c"\nint main(void) { return 0; }\n')
        faults = self.t.faults()
        self.assertEqual(len(faults), 1, faults)
        self.assertIn("src/common/orphan.c", faults[0])

    def test_a_here_string_is_not_a_source_list(self):
        self.t.write("src/common/orphan.c", "int orphan;\n")
        self.t.write("scripts/test-usb.ps1", "\n".join([
            '$Tests["suite"] = @("tests\\host\\suite.c", "src\\common\\kept.c")',
            "$old = @'", '$Tests["old"] = @("src\\common\\orphan.c")', "'@"]) + "\n")
        faults = self.t.faults()
        self.assertEqual(len(faults), 1, faults)
        self.assertIn("src/common/orphan.c", faults[0])

    @unittest.skipUnless(cs.find_powershell(), "PowerShell is not on PATH")
    def test_a_script_powershell_rejects_is_an_error(self):
        self.t.write("scripts/test-usb.ps1", '$Tests["suite"] = @("tests\\host\\suite.c")\n<# never closed\n')
        self.assertRaises(ValueError, self.t.faults)


class Parsers(unittest.TestCase):
    """The scanner that stands in for PowerShell's parser reads this tree's
    script as the parser does, where PowerShell is there."""

    @unittest.skipUnless(cs.find_powershell(), "PowerShell is not on PATH")
    def test_the_scanner_and_the_parser_read_the_suite_script_alike(self):
        text = cs.read_text(os.path.join(ROOT, "scripts", "test-usb.ps1"))
        parsed = cs.ps_kept_parser(text)
        scanned = cs.ps_kept_scanner(text)
        self.assertEqual(cs.quoted(parsed), cs.quoted(scanned))


class ThisTree(unittest.TestCase):
    def test_every_unit_is_exercised_or_exempt(self):
        units, covered, exempt, faults = cs.scan(ROOT)
        self.assertEqual(faults, [])
        self.assertGreater(len(units), 0)

    def test_every_exemption_names_a_unit_and_carries_a_reason(self):
        units, covered, exempt, faults = cs.scan(ROOT)
        for u, reason in exempt.items():
            self.assertIn(u, units)
            self.assertTrue(reason)

    def test_dos_pin_suites_are_registered(self):
        runner = cs.read_text(os.path.join(ROOT, "scripts", "test-usb.ps1"))
        active = cs.ps_kept_scanner(runner)
        for script in ("test-dos-units.py", "test-vxd-pin.py"):
            suite = script[:-3].replace("-", "_")
            registration = f'"{suite}" = @("tests\\{script}"'
            self.assertIn(registration, active)
            self.assertTrue(os.path.isfile(os.path.join(HERE, script)))

    def test_heap_mutations_are_registered(self):
        runner = cs.ps_kept_scanner(cs.read_text(os.path.join(ROOT, "scripts", "test-usb.ps1")))
        self.assertIn(r'"test_heap_mutations" = @("tests\test-heap-mutations.py")', runner)
        checks = cs.ps_kept_scanner(cs.read_text(os.path.join(HERE, "test-checks.ps1")))
        self.assertIn('"test_heap_mutations"', checks)

    def test_queue_suites_are_registered(self):
        runner = cs.ps_kept_scanner(cs.read_text(os.path.join(ROOT, "scripts", "test-usb.ps1")))
        self.assertIn(r'"test_queue_shared_mutations" = @("tests\test-queue-shared-mutations.py")',
                      runner)
        self.assertIn(r'"test_queue_ohci_mutations" = @("tests\test-queue-ohci-mutations.py")',
                      runner)
        self.assertIn(r'"test_queue_ehci_mutations" = @("tests\test-queue-ehci-mutations.py")', runner)
        self.assertIn(r'$Tests["test_ehci_ct"] = @("tests\host\test_ehci_ct.c"', runner)
        self.assertIn(r'"test_queue_uhci_mutations" = @("tests\test-queue-uhci-mutations.py")', runner)
        self.assertIn(r'$Tests["test_uhci_ct"] = @("tests\host\test_uhci_ct.c"', runner)
        for suite in ("test_ctdev", "test_qfake", "test_ohci_ct", "test_ohci_ctm"):
            self.assertIn(f'$Tests["{suite}"] = @("tests\\host\\{suite}.c"', runner)

    def test_the_planted_cases_pass(self):
        self.assertEqual(cs.self_test(), [])


if __name__ == "__main__":
    r = unittest.main(exit=False, verbosity=1, testRunner=unittest.TextTestRunner(stream=sys.stdout)).result
    sys.exit(0 if r.wasSuccessful() else 1)
