# Retry burst, record 0078 step 2

Host-only readings; no guest or physical controller was exercised.

The core owns the seven evidence fields and the managed map, observer feed,
evidence break, short-hold sweep and setup. The pinned xHCI98 ranges are
`src/hcd_retry.c` 127-357 and `src/hcd.h` 2237-2243: 238 source lines.
Windows settings call `RdcuXhciRetrySetup` with the controller handle and
unchanged value categories. Its step calls the core sweep and break.

Intermediate forwarding keeps the admission-input calculation in Windows
until step 3. Two lock-held forwarders publish and consume RetryBreak
without exposing evidence fields to the host. Step 3 absorbs consumption;
step 4 absorbs publication. Setup no longer has a host or off body.
The five named injection seams keep host providers and have neutral off
answers. No contract change beyond step 1's 0.27.

## Readings

The five suites below were rebuilt with MSVC 6.0 and Open Watcom 2 using the
suite definitions of `scripts/test-usb.ps1`, selecting these suites in a
scratch copy of the runner. Ten legs passed, zero failures.

| Suite | Checks per compiler |
|---|---:|
| test_xhci_retryburst | 282 |
| test_xhci_retryburst_qemu | 282 |
| test_retry | 592 |
| test_xhci_retryctl | 69 |
| test_xhci_adapt | 1517 |

The new suite checks setup/default/off/scaled values, all evidence entries
reset, managed/unmanaged ports, per-port admission changes, a generation
change after the first port, all-ones status and port, reset in progress,
gap handling, break-before-sample ordering, discarded-whole sweeps and lock
boundaries. The QEMU leg checks the live named reset/port/between-hold
providers; the adapter suite checks all five neutral off answers.

Four altered copies failed with both compilers: missing generation checks
(1 failure each), cached per-port admission (2), partial observer feed after
discard (1), and omitted break feed (2). Each ran 279 checks.

An earlier broad run found one incorrect test input: Run/Stop was used to
model reset in progress. The input was corrected to HCRST; the selected
suites above are the final readings. No final all-suites pass is claimed.

| Check | Result |
|---|---|
| Source ranges | 15 source files, 421 ranges, 1815 edits, 0 failures; all destinations 0 differences |
| Whole-file arrival comparison | 107 files, 403156 code tokens, 88 permitted regions (81 adaptations), 0 differences; 50 range-built files delegated |
| Core rules | 202 files under src, no forbidden dependency; part lists pass |
| Fragments | 22 fragments of 11 shared lists gather |

No legacy entry or state row was retired: host uses remain. List (a) loses
HcdRetryStart's forwarding provider. List (b) temporarily gains the sweep,
break and two lock-held evidence forwarding entries. No evidence field is
added to list (c). Full surface regeneration belongs to step 4.

The Windows surface and state scans could not run their self-tests:
subfolder creation under the requested scratch TEMP was denied. Neither
scan is claimed as passing. Full regeneration remains step 4's work.

Host-unused legacy entries awaiting step 4 regeneration: XhciTolRetryInit,
XhciTolRetryPortBreak, XhciTolRetrySampleGap, XhciTolRetrySweepEnd,
XhciTolRetrySweepHold and XhciTolRetrySweepMissed.
