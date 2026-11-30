# Record 0082 E2: the shared controller window decoder

This is host-only evidence for E2. No guest or real-machine reading was
made; the lane owns the final split regression and external pinned-host
builds. Core base: `5996785c039c4b55fd9811d2572929475e895659`.
The Windows base was the E1 pair, which held the EHCI window source files
recorded in [range-sources.tsv](../provenance/range-sources.tsv). The lane
owned committing E2.
During the pre-integration E2 run, both Windows pins named the E1 core
HEAD while the scripts built the uncommitted E2 sources and warned about
the dirty tree.

## The move

Windows `src/wdm/ehci/rdcu_ehci_pure.c` lines 1190-1213 (24 lines,
including context comment and spacing) move into
`src/common/rdcuhcwin.c` as RdcuHcWindow. The old header's decoder block
at 957-967 and its three RDCU_EHCI_WIN_* definitions are removed;
`src/common/rdcuhcwin.h` supplies the private shared declaration.
The actual function body was compared against the preceding Windows
commit: zero differences after the eight substitutions of scalar type,
function name, three class constants and three window constants, with
whitespace removed. The notice is retained and the origin and hashes
are recorded in the lane's legal-provenance fragment. This Windows-owned
helper has no xHCI98 source range or permitted-region change.

The specifications were read before code and their sections/pages and
URLs recorded in design record 0082 section 5. The masks preserve the old
behavior for attributes as supplied, including OHCI FEBF1008 -> FEBF1000
and UHCI C05D -> C040. No sizing or 64-bit discovery was added.

HcIsOwned calls the shared decoder. Actual FindHc -> FindWalk ->
HcIsOwned discovery remains in Windows and is exercised by test_ehci.
OwnedAddKind, FindController, HeaderCheckKind, HeaderBar, PickWindow,
WindowType, PortInWindow, PnP resource/start/power paths, tests and comments
use RDCU_WINDOW_NONE/MEMORY/IO. PortInWindow still consumes supplied rows.
No old decoder name or RDCU_EHCI_WIN_* name remains in Windows src/tests.
Class-to-type mapping, owned tables, port admission, resources and power
restore stay host-owned. Divergent strings/settings are unchanged.

Build-usb and test-usb register the unit and actual-body suite. Windows
EHCI sources link the unit; existing common-folder staging includes it.
The Windows host runner stages its source/header and links test_ehci.
E2 uses the same minor as E1 (0.29 at integration), with no src/include,
service or part change.
Zero rows removed from xhci_adapt_off.c, xhci-part-entries.txt and
xhci-part-state.txt; all three are byte-unchanged from E1. No new host
name, setting, default, INF or import permission is added.

## Pre-integration readings

Commands use <core> for the paired checkout and <source> for the pinned
xHCI98 mirror. The compiler environment was loaded; TEMP/TMP use the
lane's scratch temporary folder. The inherited-access launcher for
Python temporary directories and native DDK output redirection are the
same untracked workarounds documented for E1.

| Check | Observed result |
|---|---|
| `scripts/test-usb.ps1 -Compiler msvc6,ow -Rebuild` | 140 legs each, 280 passed, zero failures; test_hcwin 44 checks each; test_xhci_adapt 1513 checks each |
| `python tests/test-hcwin-mutations.py` | six compiled/running variants rejected: wrong BAR 8, wrong mask 4, wrong kind 3 failures, each on both compilers |
| `scripts/build-usb.ps1` | all four kits and their three link checks passed |
| `tests/compile/build-contract.ps1` | 22 compile legs passed |
| `python scripts/objcompare.py --base-rev 5996785c --leave-out rdcuclock,rdcuhcwin` | 104 unaffected units, four kits, 416 objects identical, zero differences; excluded both helpers as specified |
| `python scripts/arrival-usbnt/ranges.py check --map scripts/arrival/hcd-ranges.json --source-repo <source>` | 15 sources, 419 ranges, 1787 edits, zero failures; every destination zero differences |
| `python scripts/arrival/strip_compare.py --source-repo <source>` and explicit `--plan scripts/arrival/src-xhci98.json` | each 107 files, 403156 tokens, 88 regions (81 adaptations), zero differences; 48 range-built files delegated |
| `python scripts/check-rules.py` | 204 source files, zero violations; existing stdarg.h pending exception |
| `python scripts/check-suite-coverage.py` | 106 units covered, zero exempt |
| `python scripts/gather-fragments.py check` | 29 fragments across nine shared lists, all gather |
| Windows host suites, full rebuild | 114 legs passed; test_ehci 2327 checks, zero failures |
| Windows arrival comparison | 160 files, 587314 tokens, 1428 regions in 79 files, 143 line rules, zero differences; 15 sources/227 moved ranges, 12 field entries/239 fields/1421 sites |
| Four xHCI images | x86 release/qemu 571725/669277 bytes, 270/272 warnings; amd64 release/qemu 643072/1214464 bytes, 0/12 warnings; all built with native objects |
| Both x86 EHCI images | release/qemu 228477/230237 bytes, zero warnings |
| Imports, both flavours | 13 binaries each within unchanged lists, zero violations |
| Settings | 194 settings pass |
| IRQL/locks | 33 files, 1202 functions, zero gaps |
| Windows fragments | 33 fragments across 11 shared lists, all gather |
| Four xHCI surfaces | 51 host/67 core objects each, release 395 names/qemu 486, zero unlisted; four self-tests passed |

The decoder suite covers all three classes, revision bytes, other classes
including xHCI, both space indicators, zero and masked-zero addresses,
wrong-BAR selection, the two attribute examples and upper UHCI bits.
The Windows suite retains discovery, ownership, port-window, resource
pick and header-restore integration. Changed/new helper objects and Windows
images are not claimed identical to E1. The final text counts and the
unchanged state-check deviation are recorded below.

Final text: core 792 files (16 self-test cases), Windows 1593 files,
all ASCII with CRLF. Lists: core 97 ticked tasks; Windows 164 ticked tasks
and 207 task numbers, each once. Windows path check: 24 images, zero
build paths and zero exemptions; its self-test passed.

DEVIATION: the Windows state check still reports core Hc.IoSpaceLength at
unchanged rdcu_hcd_msg4.c:320 missing from the unchanged part-state list:
33 files, 6347 accesses (4884 read/1463 write), 1403 distinct pairs, one
outside the part. Its self-test passed 139 access, 20 list, six part-list
and one header case. This is the same E1/base deviation; no unrelated row
is added or removed. E2 introduces no new deviation.

E1 and E2 complete this job's helper moves. The other four features of
record 0082 remain outside this job. The lane still owns paired commits,
repinning both Windows pins, external pinned-host builds and final guests.

## Earlier integration with record 0078

Core ed535b7f includes records 0076 (0.26) and 0078 (0.27). Windows
69cf21b4 includes record 0078's Windows half and pins both host builds
to ed535b7f.
The Windows integration readings are in its paired E2 test record.

| Check | Observed result |
|---|---|
| Core build | Four kits and 12 link checks passed, with zero names outside the contract |
| Host tests | 144 MSVC 6.0 and 144 Open Watcom legs passed. Each compiler ran 47 clock checks and 44 window checks |
| Contract compilation | 22 legs passed |
| HCD arrival ranges | 17 source files, 465 ranges, 1872 edits, and 49 destination comparisons. Zero failures |
| xHCI98 arrival comparisons | 107 source-plan files and 60 test-plan files. Zero differences in both |
| Source rules and xHCI part lists | 209 source files, 441 part entries and 760 state rows. Zero violations |
| Fragments and lists | 43 fragments across 14 shared lists gathered. 97 ticked tasks checked |
| Text | 832 files and 16 self-test cases passed |
| Arrival hashes | All 235 rows in six manifests matched, including five gathered fragments |

The arrival hash script's self-test hit an access error replacing a
scratch file. The script's read-only manifest audit ran separately and
checked every row. The integration readings are host-only.
