# xHCI initialization evidence host tests

Commit ids in this record name the development history before the release
squash, and folders under E:/rdc-usb-scratch were working folders. Neither
is published. The xHCI sources of each state can be rebuilt from release
0.1.6.0 with the regions of `scripts/arrival/permitted-adapt.json`
applied in order up to that change. The suites run with
`scripts/test-usb.ps1` on the kits `docs/build-and-test.md` names.

[Design record 0112](../design/0112-xhci-init-evidence.md).

The x86 WSL GCC build ran the extended test_xhci_fwhalt fixture
against the starting xhci_init.c with the evidence type available to
the assertions. It ran 294 checks with 88 failures. The same fixture
with capture enabled ran 294 checks with zero failures. It checks
the evidence step, valid mask, every step word, elapsed wait and raw
capability identity. It also checks the early layout grant refusal,
the later identity from a refused post-reset recheck, and the absence
of valid step words for a routing refusal. test_xhci_zero64 checks the PCI
Command read-back and Interrupt Pin at a refused BME restore.

The fixture supplies its own wait, one millisecond after each read that
neither matched nor was the last, so its
waits and read counts describe the fixture. The core's wait asks for
stalls first and 10 ms sleeps after them. No reading here covers a sleep
the host ended early.

The fixture's read counts matched the baseline for every measured
failure. These are fake-controller totals, including access already
made by the failure cleanup.

| Failure | MMIO reads, each build | PCI reads, each build |
| --- | ---: | ---: |
| Handoff | 1024 | 3 |
| Reset (CNR stays set) | 1029 | 3 |
| PAGESIZE | 44 | 3 |
| Layout | 44 | 3 |
| Port map | 14 | 3 |
| Bus master | 0 | 3 |
| No Op submit | 61 | 3 |
| Halt | 54 | 3 |

An x86 GCC host build measured XHCI_INIT_EVIDENCE at 60 bytes,
XHCI_EXTENSION at 120052 bytes and XHCI_PORT_MAP at 2208 bytes.
Record 0111 carries the resulting rdc-usb-dos pool-size note.

## Gates

- `scripts/test-usb.ps1 -Rebuild` passed all 161 suites on MSVC 6.0
  and all 161 on Open Watcom 2, with zero build warnings. Both
  compilers passed all 294 checks in test_xhci_fwhalt and all 290
  in test_xhci_zero64.
- The supplied WSL runall.sh with the existing x86 GCC wrapper
  reported 54 passes, exit 0.
- `scripts/build-usb.ps1 -Kit ow` passed its unit and link checks.
- `check-text.ps1`, `check-rules.py`, `check-lists.ps1 -Check` and
  `-Lint`, `refresh-arrival-sha.ps1 -Check` and `git diff --check`
  passed. The manifest gate checked all 288 rows.

## Handoff with live tracing

The test_xhci_legctl model returns changed values at the later trace
reads. With bd908dc6, the quiet x86 WSL GCC build passed all 45
checks and the live trace build failed 9 of 45. Both builds now
pass all 45, as do both forms under MSVC 6.0 and Open Watcom 2.
The ownership poll and first post-mask read supply evidence in
both forms. When ownership is already held, the after-ownership
word stays unset. The baseline MMIO read counts held for each form.

The No Op submit refusal in test_xhci_fwhalt has valid mask 0x0D00
for the step words. That leaves reserved word 1 at zero with
validity clear. The Windows Tree host fixture also verifies that
a record marking that word valid does not print it.

## Record 0113 rebase

The old fixture attempted to encode 1024 scratchpads. The 10-bit
HCSPARAMS2 count decoded as zero, and the run reached the No Op refusal.
On the rebased tree with the old fixture, MSVC 6.0 reported 3909 checks,
7 failures. The layout assertion saw step 18 instead of step 13.

The replacement layout row models 1023 scratchpads and a 0x425000-byte
grant that crosses 4 GB. It checks the full count and grant in the
step words, the PAGESIZE word, and the three refusal flags. The 44 MMIO
reads and 3 PCI reads include the existing refusal cleanup.

    .\scripts\test-usb.ps1 -Suite test_xhci_fwhalt -Rebuild -Out $out

With the new layout row and unchanged core source from bd908dc6,
MSVC 6.0 and Open Watcom 2 each reported 294 checks, 4 failures.
The old count ceiling caused a refusal after 8 MMIO reads instead of
44. PAGESIZE was unset and the flags were 0xC instead of 0xE because
the scratchpad range had yet to be formed. The same layout row on the
rebased core passed on both compilers with 3909 checks, 0 failures
and no build warnings. The rebased suite also includes record 0113's
scratchpad array and DCBAA checks.

## Handoff stopped at the control word

In `test_xhci_legctl` the first USBLEGCTLSTS read is readable and the
second, just before the SMI mask write, is all ones. The handoff refuses
with no write. Word 2 holds the first value and word 3 holds all ones,
both valid. A second fixture gives the legacy capability a NEXT pointer
of one DWORD. The handoff refuses it before an ownership write or a
control read, and the neighbouring header keeps its value. In
`test_caps` the same chain is refused for an eight-byte request and
accepted for a four-byte one.

| Suite | Failures before the change | Checks passed with it |
| --- | ---: | ---: |
| test_xhci_legctl | 5 of 54 | 54 |
| test_xhci_legctl_trace | 5 of 54 | 54 |
| test_caps | 2 of 2,605 | 2,605 |

MSVC 6.0 and Open Watcom 2 gave the same figures. The handoff row of
`test_xhci_fwhalt`, whose control word always reads all ones, now expects
word 3 valid with that value. Its register read count did not change.

## The sample that refused

In `test_xhci_fwhalt` USBSTS reads halted and ready only at the status
read that follows a refused reset or halt. The evidence keeps the sample
that refused the step and InitStatus holds the later one. With the
earlier source two of the suite's 3,919 checks failed on MSVC 6.0 and on
Open Watcom 2. With the change both passed all of them.

With every USBCMD read all ones the halt refuses before its wait. Word 0
holds all ones and word 1 the status read after it. The earlier source
failed one of 3,923 checks on each compiler and the changed source none.
