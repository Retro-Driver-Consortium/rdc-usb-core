# Retry burst, record 0078 step 3

Host-only readings; no guest or physical-controller reading.

The input calculation, work step, lock-held recovery commit and recovery-end
accounting move from rdcu_hcd_retry.c to xhci_retryburst.c, with seconds
rounding. The source map pins 282 additional source lines: src/hcd_retry.c
39-48, 60-109, 358-539 and 554-593 at its recorded source commit. The new
names are XhciRetryInputsLocked, XhciRetryThreadStep,
XhciRetryCommitLocked and XhciRetryRecoverEndLocked. The first reads fresh
RdcuSvcRetryFacts inside every admission hold; elapsed reads use
RdcuSvcClockUnits and the work wake uses RdcuSvcWakeWork.

xhci_ctl.c calls Step after containment and Commit/End at the existing
recovery sites, with the existing controller-lock holds. HcdCtlStartSettings
in the adapter initializes absent retry values through XhciRetryStart, with
raw 0 and scale 1. Windows keeps its settings reader and setup entry.

List (a) and the host-name link list lose HcdRetryThreadStep,
HcdRetryCommitLocked, HcdRetryRecoverEndLocked and hcdRetryInputsLocked.
List (b) loses XhciRetryBreakAll, XhciRetrySweep and
XhciRetryTakeBreakLocked. XhciRetryInputsLocked is the lane-approved
replacement seam for the remaining host resume caller, retired in step 4;
there is one implementation. XhciRetrySetBreakLocked remains until that
step. No state row is removed. Minor 26 and its service signatures remain.
The mapped new-file entries for the controller sequence and headers follow
the changed calls; no new whole-file arrival adaptation is needed for
these written-new, range-map-owned files. Stale retryctl comments follow
the ownership change.

| Check | Result |
|---|---|
| Source ranges | 15 files, 424 ranges, 1847 edits; 0 failures, all destinations 0 differences |
| Whole-file arrival | 107 files, 403156 tokens, 88 regions (81 adaptations), 0 differences; 51 range-built files delegated |
| Rules | 203 source files, part lists pass; existing stdarg exception remains pending |
| build-usb.ps1 | nt4, w2k, wdk71 and ow pass; 0 failed compiles |
| First link, each kit | 162 unresolved, 102 host names, 0 outside the contract; no unused listed names |
| Service-header link, each kit | 33 unresolved, 0 outside the contract |
| Full xHCI image link, each kit | 52 unresolved contract services, 0 host names, 0 outside the contract |
| Selected host suites, rebuilt on MSVC 6.0 and Open Watcom 2 | 12 legs, 0 failures |
| Checks per compiler | retryburst 407, retryburst QEMU 418, retry 592, retryctl 69, adapter 1583; controller suite 0 failures |
| Fragments | 23 fragments of 11 lists gather |
| Text | 780 files, ASCII and CRLF, 16 self-test cases |

Final host validation uses six selected suites from test-usb.ps1 through a
scratch copy of its runner. An earlier full run exposed the admission
fixture and adapter-link omissions fixed before these final selected runs;
no full final suite pass is claimed. The adapter suite checks absent setup
at every settings call. The burst suite now uses the real input calculation:
19 refusal cases stop before register reads; per-port facts change between
holds; DevicesLeft persists without rescanning; Started and WindowLive stay
separate for the healthy predicate. Work tests hold the two-clock floor,
arm and wake, exclusion and clean reset. Commit tests retain the caller's
continuous hold, refresh admission, keep capability reads behind the
all-ones guard, refuse a failed or unequal guarded decode, and verify the
request and successful/exhausted accounting. Successful failed-resume
completion advances MarkGen once before presentation.

Six altered copies fail on both compilers, each running the 418-check QEMU
leg: power admission forced on (4 failures), slot proof ignored (2),
capability revalidation after all-ones status (2), recovery request dropped
(1), wake dropped (9), and MarkGen advance dropped (2).

Windows built all four images against these step 3 working-tree sources;
its build-time pin named e20a2a54. This describes the sources actually
built, rather than claiming a build of the pin's unchanged sources. The
Windows companion record gives image sizes, imports and host checks. The
lane commits the core half first and updates Windows' pin for its half.

The state scanner's normal command still stops in its self-test when a
subfolder cannot be created under the requested scratch TEMP. No passing
state-scanner self-test is claimed. Step 4 must regenerate the final lists,
split resume, convert status and run the final guest jobs. This step has
no further design deviation beyond the approved temporary resume input
entry, recorded in section 5 and question 1531's fragment.

Surface evidence was also read by calling check-surface.py's run_check
on the actual x86 objects, separated by their core source ownership:
52 driver and 69 core objects in each flavour, 377 names taken in release
and 468 in QEMU, 0 unlisted against the contract and part. This direct
scan does not run the blocked self-test. The amd64 objects use /GL and
have no readable native symbol table; their surface is not claimed as
checked. The normal surface self-test fails at the same scratch-subfolder
creation as the state scanner. Step 4's final scans still owe their
self-tests and native amd64 objects.

A supplemental direct state inventory was stopped before it produced a
result; no successful state inventory is claimed for this step.
