# Intel port switchover helper host tests

Build-host record for [design 0106](../design/0106-intel-port-switchover-helper.md)
on the working tree based on `d3d0edf6`. The new suite models PCI
configuration space for each function with transfer status, byte count,
readback values and access order. The model has no controller MMIO.

## Repository host suites

`powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test-usb.ps1 -Rebuild`
with `-Out` in the scratch directory passed 161 runs each on MSVC 6.0 and
Open Watcom 2. Both compilers reported zero build warnings. The runs
included the new helper, the private switchover suite, and the UHCI, OHCI,
EHCI and xHCI controller suites.

## Core build and repository checks

`powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build-usb.ps1`
with `-Out` in the scratch directory compiled and passed its link checks
on MSVC 6.0 with the NT 4.0 and Windows 2000 kits, WDK 7.1 amd64 and
Open Watcom 2. All four columns had zero build warnings and zero
unresolved names outside the allowed lists.

The text, roadmap list, strict list lint, source rule, host suite coverage,
xHCI part list and arrival hash checks passed. Suite coverage registered
all 118 core units with zero exemptions.

## Standalone suite

With GCC 15.2.0 in WSL, the suite passed with warnings treated as errors.
From the repository root, with output directed to the scratch directory:

```
gcc -std=c89 -pedantic -Wall -Wextra -Werror -Isrc/include tests/host/test_rdcupsw.c src/common/rdcupsw.c -o /mnt/e/rdc-usb-scratch/core15/test_rdcupsw
/mnt/e/rdc-usb-scratch/core15/test_rdcupsw
```

The same flags and test source were used with one altered helper source
at a time. Each altered source compiled and the test exited 1 at the
assertion shown below.

| Alteration | First rejecting assertion |
|---|---|
| Remove the device gate | Unlisted Intel device gate |
| Remove the subsystem gate | Refused subsystem gate |
| Restore zero to the masked bits | Restore merges nonzero baseline into fresh unrelated bits |
| Replace the full DWORD with the mask | Apply preserves bits outside both masks |
| Reverse the route order | D8h precedes D0h on apply |
| Accept a two-byte write | Bad write count, status or readback fails apply |
| Accept an unverified write | Bad write count, status or readback fails apply |
| Omit rollback | Bad write count, status or readback fails apply |
| Use one restore baseline for all instances | Independent baselines survive resume and restore |

Omitting the helper from the link produced undefined references to the
helper entries. Placement relative to Run and the shutdown writer are
checked by the lifecycle suites below. No guest or hardware
reading was made.


## Private xHCI lifecycle

`test_xhci_fwhalt` ran the actual initialization sequence on a fake BAR.
The callback observed the firmware semaphore released, HCHalted set
and no HCRST or Run write yet. The suite also checked an unanswered
firmware handoff, hook refusal and a reinitialization with no fresh
Apply. MSVC 6.0 and Open Watcom 2 each passed 133 checks.

`test_xhci_adapt` ran the controller entries with the same-function fake
PCI host and the real routing helper. It checked halt-only operation,
stop and BIOS hand-back ordering, preservation of the original error
after verified rollback, release and BIOS retry, retirement on proven
loss, repeat stop, shutdown then stop, skipped and absent bindings,
reapply before resume, and teardown with and without halt proof.
A second PCI function, seeded as EHCI, registered no PCI writes.
Two concurrently started xHCIs restored their own baselines. MSVC 6.0
and Open Watcom 2 each passed 2082 checks.

The commands for those three targeted suites, including the controller
regression, were run in PowerShell with the local kits:

```
./scripts/test-usb.ps1 -Suite test_xhci_fwhalt,test_xhci_adapt,test_xhci_ctl -Out <scratch> -Rebuild
```

The alterations ran on scratch copies using
`test-usb.ps1 -Compiler msvc6 -Suite <suite> -Out <scratch> -Rebuild`.
Each built with zero warnings and failed the indicated assertion.

| Alteration | Suite | First rejecting assertion |
|---|---|---|
| Remove the hook before reset | `test_xhci_fwhalt` | Start invokes routing once before reset and reaches Run |
| Move the hook after Run | `test_xhci_fwhalt` | Routing precedes HCRST and Run |
| Restore zero to the masked bits | `test_xhci_adapt` | Stop restores nonzero baseline and preserves fresh unrelated bits |
| Drop rollback after a later start failure | `test_xhci_adapt` | Later start refusal rolls back both routes and preserves the error |
| Restore unconditional shutdown routing allow | `test_xhci_adapt` | Helper shutdown restores and disallows the zero-both quirk |
| Share the saved values between xHCIs | `test_xhci_adapt` | Two routed controllers restore their own baselines |

## Lifecycle repository checks

The text, roadmap lists, strict list lint, source rules, xHCI part
lists, suite coverage, arrival hashes and diff whitespace checks passed.
Suite coverage registered all 118 core units with zero exemptions.
The arrival check matched all 288 rows across seven manifests after
refreshing the three changed files.

The rule and part-list, suite-coverage, package-version, kit-fallback,
arrival-comparison, size, object-comparison, VxD-service and qualification
output-refusal self-tests passed individually. The embedding and
build-stop self-tests require Git staging in their fixtures. The embedding
self-test also commits fixture changes. Both were omitted. No guest or
hardware reading was made for the lifecycle change.

`powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build.ps1 -SkipSelfTests`
exited 0. The host runner passed 161 runs each on MSVC 6.0 and Open Watcom 2
with zero build warnings, including the shared controller suites and
the private xHCI switchover and shutdown-quirk suites. The NT 4.0,
Windows 2000, WDK 7.1 amd64 and Open Watcom core compiles and links passed
with zero unresolved names outside the allowed lists. The contract
compiles, identifier lengths, RDCUQUAL build and host suites, both VxD
helper builds and the three VxD wait image builds also passed.


## Routing and lifecycle edge cases

- The subsystem gate is correct. The private predicate checks low word 104Dh and high word 90A8h, and both encodings are PCI bytes 4D 10 A8 90.
- The post-init legacy-capability guard is reachable. The entry gate checks PswGone before start, and Apply inside XhciCtlStart can set it before the later guard.
- Shutdown of a failed resume does not need resume power permission. The stop clears both quirk power fields and proves halt or fence without them.
- XhciCtlStop initializes proven to 1 before the mapped-window branch and overwrites it on failed quiesce or reported removal.
- RemovedLatch represents explicit host removal by a GONE cancel or stop, or the hook proving loss on Reapply. A failed PCI access or unreadable MMIO alone does not set it.
- The start-value reset zeros XHCI_EXTENSION, not XHCI_CORE. The lifecycle host test verifies that the hook, context, obligation and retained halt proof survive while a restore is owed.
- XhciQuiesceController is declared by xhci_hw.h and XhciCoreFromExt is defined by xhci_core.h. The affected translation units compile against those declarations.
- HcdQuirkShutdownRun uses its second argument only in the route branch. The reset-only host case calls it with zero and observes the reset.
- The adapter is the sole production caller of HcdQuirkShutdownRun in this tree. It passes zero for a bound hook. The Windows private shutdown caller passes its own routing verdict. Neither inspected host checkout binds this hook.
- The helper and private core fields are per instance. The adapter host suite binds separate state to two owned xHCIs and checks independent restores. Windows binding migration remains outside this record.
- The helper trace checks D8h before D0h in both directions, full readback after dispatch, and a D0h attempt after a recoverable D8h restore failure.
- The helper trace checks identity between route registers and immediately before restore dispatch, refusal on changed Reapply masks, and preservation of each instance's original snapshot.
- The helper and adapter suites exercise the implementation in the same tree as record 0106, including PCI loss, resume teardown, release and BIOS hand-back.

Proven loss now reaches Apply's caller at every dispatch point. The
helper verifies exact route readbacks, including all ones, and checks
identity after a fresh restore read. Reapply reports an identity failure
before dispatch. The hook retains halt proof across start-value reset,
retries an unproved resume through teardown, and hands connectors back
once. Routing restoration checks a live fence before trusting the
bus-master latch. Start respects mapped-handle BUSY precedence after
routing proves loss. Shutdown reports routing cleanup attempts. On BIOS
hand-back, a GONE restore returns RDCU_E_REFUSED. TIMEOUT, BUSY, IO and
PARAM restores return RDCU_E_FAILED. All five set the outcome to
RDCU_BIOS_REFUSED.
Initialization has a distinct routing step.

The targeted test_xhci_adapt suite and the full host suites returned 0
with zero build warnings on both compilers.

| Compiler | Full host runs passed | Adapter checks passed | Initialization checks passed | Shutdown-quirk checks passed |
|---|---|---|---|---|
| MSVC 6.0 | 161 of 161 | 2082 | 133 | 618 |
| Open Watcom 2 | 161 of 161 | 2082 | 133 | 618 |

MSVC 6.0 built the six lifecycle alterations above and the eighteen below
with zero warnings. Host assertions rejected all 24. The host runner
returned 1 for each copy, and the altered-copy check returned 0.

| Alteration | Rejecting assertion |
|---|---|
| Hide loss while reading the first identity | All-ones vendor proves loss while other preflight reads skip |
| Hide loss during masks or route preflight | Explicit loss during any preflight read is returned |
| Hide loss before the first dispatch | Proven loss immediately before first dispatch is returned |
| Restore without confirming identity after the fresh read | Identity change during fresh restore read prevents all writes |
| Reject exact all-ones route readback | Exact all-ones route readback verifies |
| Label all Reapply failures as mutations | Pre-dispatch Reapply reports identity failure |
| Skip readback after a failed or short dispatch | Readback follows even a failed or short dispatch |
| Label Apply refusal as a halt failure | Routing refusal has its own init step |
| Discard retained halt proof on start-value reset | Start-value reset preserves binding, obligation and halt proof |
| Run the full stop and connector hand-back twice | Stop twice restores and hands connectors back once |
| Clear suspended state on unproved resume teardown | Resume retry stays in teardown and rejects stale fence proof |
| Treat the bus-master latch as sufficient proof | Resume retry stays in teardown and rejects stale fence proof |
| Answer GONE before checking the mapping | Mapped binding reports busy before gone |
| Omit shutdown reporting for gone routing cleanup | Shutdown reports the gone routing cleanup |
| Propagate the hook status from BIOS hand-back | Unresolved restore refuses hand-back without a legacy capability |
| Return FAILED for a GONE restore on BIOS hand-back | BIOS hand-back answers REFUSED for a GONE restore |
| Propagate a TIMEOUT restore status from BIOS hand-back | BIOS hand-back answers FAILED for a TIMEOUT restore |
| Propagate a BUSY restore status from BIOS hand-back | BIOS hand-back answers FAILED for a BUSY restore |

The earlier full build with `scripts/build.ps1 -SkipSelfTests` returned 0.
All four core compile and link columns, the
contract compiles, identifier lengths, RDCUQUAL, both VxD helper builds
and the three VxD wait images passed. The separate repository checks
passed, including strict list lint, the permitted checker self-tests,
and all 288 SHA-256 and Git blob rows across seven manifests. Four rows
were refreshed. The embedding and build-stop self-tests were omitted
because their fixtures stage changes in Git. No guest or hardware
reading was made.
