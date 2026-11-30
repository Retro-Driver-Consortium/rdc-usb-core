# Retry burst, record 0078 step 4

Host-only readings; no guest or physical-controller reading. The lane owner
runs the split guest regression set once at the end.

The latched-resume admission and core commit now live in xhci_retryburst.c
as XhciRetryResumeAdmitLocked and XhciRetryResumeCommitLocked, behind the
handle entries in xhci_retryentry.c and rdcuxhc.h. The status calculation
also lives in retryburst behind RdcuXhciRetryStatusLocked. Windows retains
HcdRetryResumeLatched, including its power gate, short controller-lock
holds, unlocked message re-arm, loss latch, bar clearing and halt proof.
The door calls the status handle entry inside its existing reply hold.

The map adds 30 pinned source lines of src/hcd_retry.c: 657-661, 682-693
and 708-720. These are pinned-source coordinates, not Windows coordinates.
The core keeps the admission's terminal note value privately across re-arm
in RetryResumeTerminal, under the serialized lifecycle operation and
controller lock. Commit completes that admission without a new check.
The host's old system-time helper is deleted; the existing ClockUnits
provider is the sole query implementation. Permitted host regions account
for each deleted declaration and calculation and each new call.

Contract minor 26 is completed with RdcuXhciRetryResumeAdmitLocked and
RdcuXhciRetryResumeCommitLocked, as staged by step 1. Setup/Status and both
services keep their existing signatures. No settings or imports change.

List (a) and the host-name link list lose HcdRetryStatusLocked. The five
named injection providers remain. The temporary input and break setters
leave list (b); the input calculation becomes file-private. The full source
search retains every still-used old entry, including XhciTolRetryScale.
The regenerated lists contain 441 entries and 770 state rows. The only
remaining direct retry-state access is the injection's LeaveGen writer;
other retry statistics named in Tol.Stats remain separate fields.

List (b) removes these 26 rows:

- `HcdTolLocObserve`
- `XhciPortIsManaged`
- `XhciRetryInputsLocked`
- `XhciRetrySetBreakLocked`
- `XhciTolResetRunning`
- `XhciTolRetryAdmit`
- `XhciTolRetryArm`
- `XhciTolRetryBurstEnd`
- `XhciTolRetryCleanBreak`
- `XhciTolRetryCleanPass`
- `XhciTolRetryCommitAdmit`
- `XhciTolRetryCommitFinish`
- `XhciTolRetryDueStep`
- `XhciTolRetryHealthy`
- `XhciTolRetryInit`
- `XhciTolRetryNoteOnce`
- `XhciTolRetryObserve`
- `XhciTolRetryPortBreak`
- `XhciTolRetryReleaseBits`
- `XhciTolRetryResumeEnd`
- `XhciTolRetrySampleGap`
- `XhciTolRetryStatusWords`
- `XhciTolRetrySweepEnd`
- `XhciTolRetrySweepHold`
- `XhciTolRetrySweepMissed`
- `hcdRetryRevalLocked`

It adds the four handle entries:

- `RdcuXhciRetryResumeAdmitLocked`
- `RdcuXhciRetryResumeCommitLocked`
- `RdcuXhciRetrySetup`
- `RdcuXhciRetryStatusLocked`

List (c) removes or replaces these 32 exact rows:

- `XHCI_CORE Hc.HcInfoStatus rw -`
- `XHCI_CORE Hc.RecoveryFailuresConsecutive rw -`
- `XHCI_CORE Hc.Retry r -`
- `XHCI_CORE Hc.Retry.Armed r -`
- `XHCI_CORE Hc.Retry.BackoffEnds r -`
- `XHCI_CORE Hc.Retry.Burst r -`
- `XHCI_CORE Hc.Retry.Episodes rw -`
- `XHCI_CORE Hc.Retry.LastBurstAttempts r -`
- `XHCI_CORE Hc.Retry.LastCause r -`
- `XHCI_CORE Hc.Retry.LastEpisodePort rw -`
- `XHCI_CORE Hc.Retry.LastWait r -`
- `XHCI_CORE Hc.Retry.LatchWait r -`
- `XHCI_CORE Hc.Retry.Leave r -`
- `XHCI_CORE Hc.Retry.LeaveGen rw -`
- `XHCI_CORE Hc.Retry.Level r -`
- `XHCI_CORE Hc.Retry.ReleaseProved r -`
- `XHCI_CORE Hc.Retry.ReleaseState w -`
- `XHCI_CORE Hc.Retry.ResumeFailed rw -`
- `XHCI_CORE Hc.Retry.SampleOff r -`
- `XHCI_CORE Hc.Retry.State r -`
- `XHCI_CORE Hc.Retry.StormRefused r -`
- `XHCI_CORE Hc.Retry.Tries r -`
- `XHCI_CORE Hc.Retry.Value r -`
- `XHCI_CORE Hc.SavedStateValid w -`
- `XHCI_CORE Hc.Tol.Window r -`
- `XHCI_CORE ResumeInvalidating w -`
- `XHCI_CORE ResumeKeepPending rw -`
- `XHCI_CORE ResumeKeepReady w -`
- `XHCI_CORE ResumeSlotsInvalidated w -`
- `XHCI_CORE SlotsInvalidated r -`
- `XHCI_CORE SlotsUnproven r -`
- `XHCI_CORE TerminalReleased rw -`

It adds these 5 exact rows (read/write narrowing is represented by a
removed row and a new row). IoSpaceLength is an existing host access found
by the full inventory:

- `XHCI_CORE Hc.HcInfoStatus r -`
- `XHCI_CORE Hc.IoSpaceLength r -`
- `XHCI_CORE Hc.RecoveryFailuresConsecutive r -`
- `XHCI_CORE Hc.Retry.LeaveGen w -`
- `XHCI_CORE ResumeKeepPending r -`

The inventories cover the full Windows host: 34 files, 6213 accesses,
4781 reads and 1432 writes, 1368 distinct (kind, field) pairs. The scanner's
139 access, 20 list, 6 part-list and 1 header self-test cases pass using
a scratch launcher that inherits the temporary directory ACL rather than
requesting a private 0700 ACL, which the restricted token cannot use.
No tracked scanner was changed. Surface self-tests use the same launcher.
Native amd64 objects were rebuilt from the staged image compile arguments
with whole-program optimization disabled, solely for the symbol inventory;
the shipped image builds keep their original flags. Both architectures and
both flavours each provide 52 host and 69 core objects: 375 names in release
and 466 in QEMU. Source-only uses supplement the union of the four builds.

The 119-check test_xhci_retryresume suite runs the real core entries. Its
19 admission refusals cover query release/removal, lifecycle, window,
release proofs, slots, pinned memory and terminal state. It checks unchanged
resumed state before Commit, power/bar exceptions for resume, successful
release proof, one MarkGen advance, the saved terminal note, clean/evidence
breaks, no recursive lock, and status rounding, two-clock precedence,
wrap and backward correction. A scratch harness also compiles the actual
Windows bridge with recording providers: 24 checks cover no delivery,
successful re-arm, both re-arm failures and query/removal refusal. It
checks re-arm outside the lock, no commit after failure and host bookkeeping.

Eleven altered copies fail with both compilers: missing evidence break
(1 failure), clean break (1), MarkGen (2), admitted note (1), query refusal
(1), removal refusal (1), or elapsed service (4); ignored host re-arm
failure (4), re-arm under the controller lock (3), omitted bar clearing (1)
and omitted halt-proof clearing (2). The core copies run 119 checks each;
the host copies run the actual 24-check bridge harness.

Final checks and the companion Windows image readings are recorded below.

| Check | Result |
|---|---|
| Pinned ranges | 15 files, 428 ranges, 1854 edits; 0 failures, every destination 0 differences |
| Whole-file arrival | 107 files, 403156 tokens, 88 regions (81 adaptations), 0 differences; 51 range-built files delegated |
| Rules | 203 source files; 441 part entries and 770 state rows pass; existing stdarg exception remains pending |
| build-usb.ps1 | nt4, w2k, wdk71 and ow pass; 0 failed compiles |
| First link, each kit | 161 unresolved, 101 host names, 0 outside the contract; no unused listed names |
| Service-header link, each kit | 33 unresolved, 0 outside the contract |
| Full xHCI image link, each kit | 52 unresolved contract services, 0 host names, 0 outside the contract |
| Full test-usb.ps1, rebuilt | 141 suites on each of MSVC 6.0 and Open Watcom 2; 282 legs, 0 failures |
| Selected checks per compiler | retryresume 119, retryburst 406, retryburst QEMU 417, retry 592, retryctl 69, adapter 1581; controller suite 0 failures |
| Actual host bridge, each compiler | 24 checks, 0 failures |
| Deliberately altered copies | 11 per compiler, 22 legs; every copy fails its suite |
| Part lists | Regenerated from four native object inventories and the complete host state inventory; compare agrees; 0 surface/state accesses outside the part |
| Fragments | 24 fragments of 11 lists gather |
| Text | 783 files, ASCII/CRLF, 16 self-test cases |

The full final host run follows correction of the new status fixture's
expectation: the countdown takes the greater of the nominal and elapsed
remaining intervals, including the extra elapsed unit in the existing
floor. An earlier full run and an intermediate selected run failed those
fixture assertions; the final rebuilt full run above passes.

The Windows build pins b4231744 while building the step 4 working-tree
sources. The companion record gives all four image and host results.
The lane commits the core first, then replaces that pin for the Windows
commit; no step 4 commit is claimed here. There is no further code step of
record 0078 left. No new design deviation is needed; the approved staging
and temporary input entry are retired. Guest readings remain deferred by
the lane owner's instruction.

The arrival hash refresher's self-test cannot replace its temporary manifest
under this restricted token, so it makes no core write. The two changed
arrived comment files have their SHA-256 rows refreshed directly in this
lane's manifest fragment. The complete source comparisons remain enabled.
