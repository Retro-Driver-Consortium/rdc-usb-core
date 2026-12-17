# xHCI split Supported Protocol ranges

Commit ids in this record name the development history before the release
squash, and folders under E:/rdc-usb-scratch were working folders. Neither
is published. The xHCI sources of each state can be rebuilt from release
0.1.6.0 with the regions of `scripts/arrival/permitted-adapt.json`
applied in order up to that change. The suites run with
`scripts/test-usb.ps1` on the kits `docs/build-and-test.md` names.

Design record [0111](../design/0111-xhci-split-protocol-ranges.md). These
include host readings on synthetic chains and replays of the AMD Matisse
Supported Protocol registers read on hardware. A start on the changed core
still awaits a hardware reading.

## Supported Protocol payload bounds

With the new cases and the original parser, both MSVC 6 and Open Watcom
reported nine failures. The parser accepted NEXT over the name or range
and all-ones reads of either DWORD. It also consumed the following
capability's header as Slot Type or PSI. With the fix, both compilers
passed all 2,549 checks, including the three AMD 1022:149C replays.

## Caps suite

Run from the repository root in WSL Ubuntu with GCC 15.2.0. The
before build takes the new test file and copies of the original
xhci_caps.c and xhci.h. The limit-only build takes the same copies
with only XHCI_MAX_PROTOCOLS set to 16.

```sh
base=/mnt/e/rdc-usb-scratch/amd149c-port-map
export TMPDIR="$base/temp"
gcc -m32 -std=c89 -pedantic -Wall -Wextra -DXHCI_HOST_TEST \
    -I"$base/original" -Isrc/xhci -Isrc/include -Isrc/common \
    tests/xhci98/test_caps.c "$base/original/xhci_caps.c" -o "$base/caps-before"
"$base/caps-before"
gcc -m32 -std=c89 -pedantic -Wall -Wextra -DXHCI_HOST_TEST \
    -I"$base/limit-only" -Isrc/xhci -Isrc/include -Isrc/common \
    tests/xhci98/test_caps.c "$base/limit-only/xhci_caps.c" -o "$base/caps-limit-only"
"$base/caps-limit-only"
gcc -m32 -std=c89 -pedantic -Wall -Wextra -DXHCI_HOST_TEST \
    -Isrc/xhci -Isrc/include -Isrc/common \
    tests/xhci98/test_caps.c src/xhci/xhci_caps.c -o "$base/caps-after"
"$base/caps-after"
```

The original parser failed at the old ceiling. The failure output was:

```text
FAIL tests/xhci98/test_caps.c:522: a fifth protocol group is accepted (got 5 / 0x5, want 0 / 0x0)
FAIL tests/xhci98/test_caps.c:530: sixteen protocol groups are accepted (got 5 / 0x5, want 0 / 0x0)
FAIL tests/xhci98/test_caps.c:532: port 16 keeps the last protocol index (got 255 / 0xFF, want 15 / 0xF)
FAIL tests/xhci98/test_caps.c:605: five-group AMD-like map parses (got 5 / 0x5, want 0 / 0x0)
FAIL tests/xhci98/test_caps.c:605: eight one-port groups parse (got 5 / 0x5, want 0 / 0x0)

1319 checks, 5 failures
```

With the limit alone raised, the two chains parsed. The resulting classes
and companions differed from those of the two-group chain. One of the
failures was:

```text
FAIL tests/xhci98/test_caps.c:615: same companion as unsplit (got 0 / 0x0, want 5 / 0x5)
```

That run ended with 1361 checks, 26 failures. The changed parser ended
with 1361 checks, 0 failures. Both split layouts manage all eight ports
and pair ports 5-8 with 1-4 in both directions. Each split map equals
its replay in XhciPortMapEqual. The split layouts have different raw
capability counts and indices, which the exact comparison includes.

## Windows host suites

Run from the repository root in PowerShell:

```powershell
$base = 'E:\rdc-usb-scratch\amd149c-port-map'
$kits = 'E:\rdc-usb-scratch\kits'
$env:TEMP = "$base\temp"
$env:TMP = $env:TEMP
$env:RDCU_MSVC6 = "$kits\MSVC600"
$env:WATCOM = "$kits\watcom"
$env:RDCU_NASM = "$kits\nasm\nasm.exe"
$suites = @(Get-ChildItem -LiteralPath tests\xhci98 -Filter test_*.c |
    ForEach-Object { $_.BaseName }) + 'test_cm_oscs_rel'
& .\scripts\test-usb.ps1 -Suite $suites -Rebuild -Out "$base\host" *> "$base\host.log"
```

All 56 suite runs passed on MSVC 6.0 and all 56 passed on Open
Watcom 2, with zero build warnings. The command exited 0. Each
compiler's caps run reported 1361 checks, 0 failures, including
the Intel, QEMU, VL805, E460, P14s and B490 cases.

## Repository checks

Run from the repository root in PowerShell:

```powershell
& .\scripts\check-text.ps1
python -B scripts/check-rules.py
& .\scripts\check-lists.ps1 -Check
& .\scripts\check-lists.ps1 -Lint
& .\scripts\refresh-arrival-sha.ps1 -Check
git diff --check
```

All passed. The rule check still reports the listed pending
stdarg.h exception in src/include/usbhsvc.h.

## Earlier free span pairing, overflow and start-failure evidence

The follow-up compares ba5cf521 with the revised parser. The new
caps suite was compiled with GCC 15.2.0 in WSL, as above, with
the scratch copies of ba5cf521's xhci_caps.c and xhci.h. The scratch
test file leaves out the evidence-only function and its call because
the earlier header lacks those fields and macros. The pairing and
overflow checks are the same in both builds.

The earlier parser gave 1602 checks, 100 failures (exit 100).
Selected failures from caps-before.out:

```text
L1: a seventeenth group is skipped (got 5 / 0x5, want 0 / 0x0)
M1: oversized span, different minors (got 0 / 0x0, want 5 / 0x5)
C: interleaved ranges (got 0 / 0x0, want 7 / 0x7)
H: use the rest of the USB 2 span after a gap (got 0 / 0x0, want 8 / 0x8)
N: interleaved one-port capabilities (got 0 / 0x0, want 4 / 0x4)
```

The revised parser gave 1675 checks, 0 failures (exit 0), including
the Intel, QEMU, VL805, E460, P14s and B490 cases. The scratch
adv.c readings are in adv-before.out and adv-after.out under
E:/rdc-usb-scratch/amd149c-r2. The program labels M1 as B and the
same-minor B as B2.

| Case | USB 3 port companions after the change |
| --- | --- |
| M1 and B | 5-8 pair with 1-4. Ports 9-10 stay orphans. |
| C | 3-4 pair with 1-2 and 7-8 with 5-6. |
| D | 9-12 pair with 5-8, the tail of the merged USB 2 span. Before spans, the same ports paired with 1-4. |
| H | 5-6 pair with 3-4 and 8-9 with 1-2. Port 7 is unmanaged. |
| N | 2, 4, 6 and 8 pair with 1, 3, 5 and 7. |

Each span uses the tail of the first USB 2 span with enough free
ports. An oversized span tries its capabilities in list order. A
capability that still cannot fit pairs its first ports with the tail
of the span with the most free ports, with ties resolved in list
order. Its remaining ports are orphans. The single oversized USB 3
group in a one-group-per-revision layout remains entirely orphaned.

The mixed-minor test pairs 3.0 ports 5-6 and 3.1 ports 7-8 as one
span. The two ranges report SS and SSP respectively from their own
PSI tables. Each port reads its own capability's slot type.

The 17- and 20-capability chains retain sixteen groups and leave
the skipped ports unmanaged. An invalid or overlapping range still
refuses the chain after the table fills, including overlap with a
skipped group. An identical replay compares equal. Equality compares
SkippedProtocolCount, UsbCapabilityCount and every word of
UsbCapabilityEvidence. The evidence retains the first sixteen raw
USB-named capabilities in list order. It includes unknown revisions,
empty ranges and the capability that causes a refusal when its
revision and range fields can be read. Preflight leaves that evidence
in PreflightPortMap and the post-reset parse leaves it in PortMap.

An x86 GCC host program printed both sizes using sizeof:

| Header | XHCI_PORT_MAP (bytes) | XHCI_EXTENSION (bytes) |
| --- | ---: | ---: |
| e2e4f52f | 1124 | 117824 |
| ba5cf521 | 2132 | 119840 |
| Revised | 2204 | 119984 |

### Follow-up host commands

Run from the repository root. The Windows invocation uses the same
kit and suite setup as above, with amd149c-r2 as the scratch directory.

```powershell
& .\scripts\test-usb.ps1 -Suite $suites -Rebuild -Out "$base\host-final" *> "$base\host-final.log"
```

All 56 runs passed on MSVC 6.0 and all 56 passed on Open Watcom 2
with zero build warnings. Each caps run gave 1675 checks, 0 failures.

The WSL runner used the mounted paths. Its GCC wrapper under the
scratch directory supplies the x86 calling convention, maps
test_pipe's guard-page calls to mmap, mprotect and munmap, and uses
-fno-asm for test_u4xd's identifier named asm.

```sh
base=/mnt/e/rdc-usb-scratch/amd149c-r2
export PATH="$base:$PATH"
bash /mnt/e/rdc-usb-scratch/amd149c-review/runall.sh \
    /mnt/e/rdc-usb-wt/amd149c-core "$base/wsl-pass" | tee "$base/wsl-pass.log"
```

All 54 invocations printed PASS (exit 0). The supplied runner used
-m32 for every invocation, including the two amd64-named entries
that its filter retained from the CRLF batch file.

Apart from these suites, the scratch verify-wsl.sh records the
commands for the before and after caps builds, the adv.c reading
and the three size builds.

The repository checks above passed again. The arrival comparison
self-test ran with `python -B scripts/arrival/strip_compare.py --self-test`
and gave 97 checks, 0 failures. The rename and citation self-tests
gave 39 and 42 checks, respectively, with zero failures. Record 0087
retired checkout comparison. A scratch replay of the new adaptation
fragments reproduced the four changed code and test files from
ba5cf521. The live manifest check matched all 288 rows.

## Tolerant range and PSI parsing

The maintainers require start compatibility with USBWIN 1.3's
XhciHandoff. The reference clips ranges to its port array, lets
the last capability write the port's major revision, has no
protocol-count limit and makes no companion pairs. The core
uses the USB name, clips to MaxPorts and keeps the first
claim on each port. A later record describes only its first
maximal run of free ports. A later capability can name ports
beyond that run. Overlap leaves the map unpaired. The parser
also keeps the PSI DWORDs that fit within the mapping and
defaults Slot Type to zero if its DWORD is missing.
TrimmedProtocolCount counts each affected USB 2 or USB 3
capability once, including an empty range. SkippedProtocolCount
records overflow of the protocol record table.

The remaining refusals are an unreadable header or name or range
DWORD, a looping or overlong chain, and a map with no managed
port. The last refusal is raised by the start code.

The tests replay the offset-zero, clipped-end, wholly outside,
duplicate, partial-overlap, middle-overlap, truncated-PSI and
case E maps. The comparison uses USBWIN's last-claim tags. In
the middle-overlap case, port 3 is USB 3 by last claim and USB 2
by first claim. The next capability claims ports 4-5, beyond
the first retained run. The I2 test uses MaxPorts 10 and retains
USB 3.0 on port 8 and USB 3.1 on ports 9-10. Case E pairs
3-4 with 1-2 and 5-6 with 7-8. After partial pairing the same
choice of USB 2 span is applied to the remaining ports.

Before editing the parser, the new regression tests ran against
a saved copy of the starting working tree's xhci_caps.c and
xhci.h. GCC used the x86 C89 flags above. That run gave 1880
checks and 85 failures (exit 85). The old parser returned 6
for clipped ranges, 7 for overlaps and 3 for truncated PSI.
Case E left ports 5-6 and 7-8 unpaired. The final caps run,
including the new counter and missing-slot checks, gave 1891
checks and zero failures (exit 0).

The scratch programs and logs are under
E:/rdc-usb-scratch/amd149c-r2. The adv.c reading is in
r2-adv-after.out. All its cases returned status 0. Case I
retained two groups and left its eight ports unpaired. The
runner's I2 fixture retained three groups, managed ports 1-9
without pairing and left port 10 unmanaged. The caps suite
covers the I2 range ending at port 10.

| x86 header | XHCI_PORT_MAP (bytes) | XHCI_EXTENSION (bytes) |
| --- | ---: | ---: |
| e2e4f52f | 1124 | 117824 |
| Starting working tree | 2204 | 119984 |
| With trimming | 2208 | 119992 |

At the next rdc-usb-dos core re-pin, refresh its poolsplit.py
XHCI_CORE=434920 and the pool model. The growth against e2e4f52f
is 1084 bytes per map and 2168 bytes per extension.

The before and after commands are in r2-start/before-r2.sh and
r2-start/after-r2.sh in the scratch directory. The Windows suite
command above ran all 56 suites on MSVC 6.0 and all 56 on Open
Watcom 2 (exit 0, zero build warnings on either compiler). Both
caps runs gave 1891 checks and zero failures. The WSL runner
printed PASS for all 54 invocations with the same GCC wrapper
(exit 0).

The repository checks exited 0. The text check covered 874 files
and 16 self-test cases. The rule check covered 225 source files
and reported the existing pending stdarg.h exception. The list
check found 97 ticked tasks and the lint pass gave zero findings.
The arrival check matched 288 rows across seven manifests and
passed 33 self-test checks. The comparison, rename and citation
self-tests gave 97, 39 and 42 checks, respectively, with zero
failures. The adaptation fragments replayed all four code and
test files exactly, and git diff --check exited 0.

## Span selection and wholly dropped groups

The x86 WSL GCC caps suite ran against the saved parser and header
from bd908dc6 and against the current parser. The baseline ran 2048
checks with 48 failures. The current parser passed all 2048 checks.
W already left USB 3 ports 3-8 orphaned on the baseline. The W/W2
split-span check reported eight baseline failures, P4 eight, I
sixteen and R1 sixteen. The saved sources and outputs are under
E:/rdc-usb-scratch/amd149c-r4.

The existing suite's 104 successful parse maps were compared port
by port for class and companion. Only I's map and its repeat parse
changed. Intel, QEMU, VL805, E460, P14s, B490 and the other maps
kept their classes and companions. The smallest-span change alone
matched all 104 baseline maps and every adv.c outcome. It changed
only P4 in adv2.c.

| Case | Companions with bd908dc6 | Companions with this change |
| --- | --- | --- |
| I, R1, U | None | 5-8 with 1-4 |
| P4 | 9-10 with 3-4, 12-13 with 1-2, 14-15 with 6-7 | 9-10 with 6-7, 12-15 with 1-4 |
| W2 | 3-4 with 1-2 | None, matching W |

These are all the changes in the adv.c and adv2.c readings. Both
programs returned exit 0 before and after. In R1, ports 9-10
remained unmanaged. In W and W2, ports 1-2 are USB 2-only and
ports 3-8 are USB 3 orphans. A partly retained overlap still
leaves the ports unpaired.

## AMD Matisse register replays

Three AMD Matisse 1022:149C functions on one ASRock X570M Pro4 supplied
the Linux debugfs Supported Protocol register readings, the files
/sys/kernel/debug/usb/xhci/<device>/reg-ext-protocol:*. The capability
after the fifth was outside the dump. Both host fixtures use a synthetic
ID 0xFF capability with NEXT 0 at that offset. The Windows driver's
root-port counts supplied MaxPorts (10, 10 and 8).

Each caps replay parsed twice and compared equal with XhciPortMapEqual.
Each parse returned status 0, kept five USB protocol ranges with their
advertised PSIC and slot type 0, skipped and trimmed zero, and managed
every port. Every USB 2 port used default PSIV 1 (Full Speed, 12 Mb/s),
2 (Low Speed, 1.5 Mb/s) and 3 (High Speed, 480 Mb/s).

| PCI function | Companion pairs (USB 3 with USB 2) | USB 2-only ports | Listed USB 3 speeds and top |
| --- | --- | --- | --- |
| 07:00.1 | 7 with 3, 8 with 4, 9 with 5, 10 with 6 | 1, 2 | PSIV 4 at 5 Gb/s and PSIV 5 at 10 Gb/s. Top SuperSpeedPlus. |
| 07:00.3 | 7 with 3, 8 with 4, 9 with 5, 10 with 6 | 1, 2 | PSIV 4 at 5 Gb/s alone. Top SuperSpeed. |
| 0f:00.3 | 5 with 1, 6 with 2, 7 with 3, 8 with 4 | None | PSIV 4 at 5 Gb/s alone. Top SuperSpeed. |

On the single-entry groups, the PSIV 5 decode uses the existing USB 3
fallback. XhciPortTop reflects the advertised PSI entries.

### Old parser

The reduced GCC replay used the same capability words and MaxPorts with
xhci_caps.c and xhci.h from e2e4f52f. The fifth capability starts at
BAR+0xA50. The last read in each replay was its slot-type DWORD. Each
returned XHCI_CAPS_TOO_MANY_PROTOCOLS (5) with four protocols retained,
matching the 0.1.8.0 start failure, "initialisation step 6, code 5".
The probe verified those outcomes and exited 0. Its output is in
E:/rdc-usb-scratch/amd149c-r5/caps-before.out:

```text
amd149c_0701: status 5, protocols retained 4, last read BAR+0xA5C
amd149c_0703: status 5, protocols retained 4, last read BAR+0xA5C
amd149c_0f03: status 5, protocols retained 4, last read BAR+0xA5C
```

The WSL GCC 15.2.0 caps suite passed 2536 checks with zero failures.
The x86 C89 replay commands and outputs are under
E:/rdc-usb-scratch/amd149c-r5.

### Modelled controller start

The 0f:00.3 chain in test_xhci_zero64 reached XHCI_INIT_STEP_RUN (18),
where the model keeps HCHalted set. The preflight and post-reset port
maps both accepted the chain. At the post-reset comparison, InitEvidence
had all four port-map words valid, with status 0, protocols 5, skipped 0
and trimmed 0. The authoritative map managed eight ports. The WSL GCC
suite passed 301 checks with zero failures.

### Repository gates for the register replays

The text check passed for 876 files and 16 self-test cases. The rule
check passed for 225 source files and reported the existing pending
stdarg.h exception. The list check found 97 ticked tasks and lint
reported zero findings. The arrival check matched all 288 rows across
seven manifests and passed its 33 self-test checks. The new adaptation
regions reproduce the caps test from 5b045b5d. git diff --check passed.

The full host run, with the kit variables of the Windows host suites
section above and the output under E:/rdc-usb-scratch/amd149c-r5,
ran all 162 suites on MSVC 6.0 and all 162 on Open Watcom 2. Every
run exited 0 with zero build warnings, test_caps and test_xhci_zero64
included.

## Unreadable optional protocol words

The USB 2 fixtures return all ones for the first of one advertised PSI
word, the second of three PSI words, or the Slot Type word with readable
PSI. An empty prefix uses the default Full Speed, Low Speed and High
Speed entries for PSIV 1, 2 and 3. A partial prefix retains its first
word and stops reading at the unreadable word. An unreadable Slot Type
word yields slot type zero and leaves the readable PSI intact. The
detail words preserve the advertised PSIC and report PSI truncation.

A partly overlapped group with an unreadable slot word and PSI counts
once in TrimmedProtocolCount and reports truncation. A wholly overlapped
group makes no optional reads. Read counts confirm that each optional
word up to the PSI gap was read once. Two parses of the same partial
prefix compare equal.

The new caps fixtures built with the parser and header as they stood
before unreadable optional words were treated as missing in a
separate tree reported 26 failures out of 2,601 checks on each compiler.
The old parser retained all-ones words as data, read past the PSI gap
and reported slot type 31 for an unreadable slot word.

MSVC 6.0 and Open Watcom 2 passed the following checks with the change.
Both runs had zero build warnings.

| Suite | Checks passed on each compiler |
|---|---:|
| test_caps | 2,601 |
| test_xhci_adapt | 2,311 |
| test_xhci_zero64 | 333 |
| test_xhci_fwhalt | 3,909 |
