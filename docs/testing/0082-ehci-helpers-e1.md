# Record 0082 E1: the shared clock accumulator

This is host-only evidence for E1. No guest or real-machine reading was made.
The core base is `27ddb7da7b4482f722ec2cb8e46470887c4941dd`; the paired
Windows base held the EHCI clock source files recorded in
[range-sources.tsv](../provenance/range-sources.tsv).
During the pre-integration E1 run, both Windows pins named the core
base HEAD while the scripts built the uncommitted source and warned
about the dirty tree.

## The move

Windows `src/wdm/ehci/rdcu_ehci_pure.c` Init/At at 63-87 and Step at
1963-1966 become `src/common/rdcuclock.c`'s RdcuClockInit/At/Step.
Its header's clock type at 69-74, Init/At declarations at 79-84 and Step
at 1522 become `src/common/rdcuclock.h`, with RDCU_U32 scalars. The old
Windows type, declarations and bodies are removed (33 source lines and
31 header lines, including their comments/spacing, before header prose
cleanup). The copyright notice is retained; provenance is a lane fragment.

At and Step bodies were compared against the preceding Windows source:
identical after the scalar rename and whitespace removal. Init differs
only by the checked 4294957 bound and success return, besides its types
and name. Invalid init leaves all four fields unchanged. Windows OsInit
returns the init result; DriverEntry refuses failure before publication.
KeTickCount, KeQueryTimeIncrement, TimeLock and controller->TimeLock order
remain in Windows. Resolution and both wait consumers call shared Step;
Step reads only immutable Increment and takes no lock. Existing start
resolution refusal remains. Section 5 records the lane's decision that
clock-source interrupts-off conformance is an unchanged host question.

Integration assigns contract minor 0.29 to this record and updates the
version comment and compile assertion. The step readings below used the
feature branch before integration. No service, part entry, off provider or part-state row changes;
zero rows removed from all three xHCI lists. Build-usb registers the new
unit; test-usb registers its actual-body host suite. Windows EHCI sources
link it, existing common-folder staging supplies it, and the host runner
stages its C/header and links test_ehci with the contract include path.
The source comparator also receives the two plan/range-map fragment reads
from the requested comparator change.

## Pre-integration readings

See [the E2 record](0082-ehci-helpers-e2.md) for the merged-tree readings.

Commands below use the assigned paired core checkout as <core> and the
pinned xHCI98 mirror as <source>. The compiler environment was loaded and
TEMP/TMP pointed at the lane's scratch temporary folder.

| Check | Observed result |
|---|---|
| `scripts/test-usb.ps1 -Compiler msvc6,ow -Rebuild` | 139 legs each, 278 passed, zero failures; test_clock 47 checks each; test_xhci_adapt 1513 checks each |
| `python tests/test-clock-mutations.py` | 8 compiled/running variants, all rejected: signed delta 2, lost carry 9, unsafe bound 4, mutable Step 6 failures, each on both compilers |
| `scripts/build-usb.ps1` | all four kits passed, all three link checks per kit passed; zero names outside the contract |
| `tests/compile/build-contract.ps1` | 22 compile legs passed |
| `python scripts/arrival-usbnt/ranges.py check --map scripts/arrival/hcd-ranges.json --source-repo <source>` | 15 sources, 419 ranges, 1787 edits, zero failures; all destination comparisons zero differences |
| `python scripts/arrival/strip_compare.py --source-repo <source>` and explicit `--plan scripts/arrival/src-xhci98.json` | each 107 files, 403156 code tokens, 88 regions (81 adaptations), zero differences; 48 range-built files delegated to ranges.py |
| `python scripts/check-rules.py` | 202 source files, zero violations; existing stdarg.h pending exception retained |
| `python scripts/check-suite-coverage.py` | 105 units, zero exempt, covered |
| `python scripts/gather-fragments.py check` | 29 fragments across 9 lists, all gather |
| Text | 787 files, ASCII and CRLF; 16 self-test cases |
| Paired Windows host run | 114 legs passed; test_ehci 2327 checks, zero failures |
| Paired Windows arrivals | 160 files, 587314 tokens, 1428 regions in 79 files, 143 line rules, zero differences |

The first core host run failed only the new test's missing common include;
the final full rebuild above uses its corrected relative include. The
first Windows run failed only the source-string oracle for OsInit's now
checked call; the final full rebuild above checks the refusal branch.

Python temporary directories created with restrictive mode could not be
written in this environment even under TEMP. Suite coverage and Windows
surface/state checks were rerun through an untracked launcher that creates
those directories with inherited access; checker sources were unchanged.
The mutation runner keeps build artifacts under ignored out/clock-mutations.
DDK builds were launched with native output redirection to avoid PowerShell
treating ordinary BUILD stderr as a terminating error.

## Deviations and scope left

DEVIATION: the prescribed object comparison against the base, excluding
only rdcuclock, exits 1: 104 units across four kits, 388 objects identical,
28 different. The seven units per kit are usblogx, rdcufront, rdcuctl,
hcuhci, hcohci, hcehci and xhci_adapt. Every reported first byte difference
is 19 -> 1a, the required contract minor bump. No wider exclusion or claim
of object identity is substituted. Command:
`python scripts/objcompare.py --base-rev 27ddb7da7b4482f722ec2cb8e46470887c4941dd --leave-out rdcuclock`.

DEVIATION: the paired Windows state check reports one pre-existing missing
part row, core Hc.IoSpaceLength, used by unchanged rdcu_hcd_msg4.c:320.
That Windows source and the core state list are unchanged from their bases.
The inventory reads 33 files, 6347 accesses (4884 read, 1463 write), 1403
distinct pairs, one outside the part. No unrelated row is added here.

E2 (window decode and its consumer cutover) remains. The other four features
of the combined record are outside this job. External pinned DOS, VxD,
boot and function-driver builds were not run or changed outside the two
assigned worktrees; the lane retains those and the final guest regression.
