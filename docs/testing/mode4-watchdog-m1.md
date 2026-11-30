# Record 0082, mode 4, pair M1

Host-only readings of the neutral partition. No guest or real-machine
reading was made. Pair M2 has not been implemented.

## The move

The core now owns `XhciMsg4Window`, `XhciMsg4ShareValue`,
`XhciMsg4MaxMembers`, `XhciMsg4Bdf`, `XhciMsg4Refused`,
`XhciMsg4RefusalAdd`, `XhciMsg4RefusalCount`, `XhciMsg4StrayStep`,
`XhciMsg4JudgeReset`, `XhciMsg4JudgeStranded`, `XhciMsg4JudgeDrain`,
`XhciMsg4JudgeTick` and `XhciMsg4PackReasons`, in
`src/xhci/xhci_msg4.c` and `.h`. Windows includes the new core header
from its residual `rdcu_msg4.h` and links the new unit. The decision,
resource decoder, platform gates, record serialization, library lifetime
and judge storage remain in Windows. There is one definition of each
moved helper; the raw judge is still host-called, as M1 requires.

The original source is https://github.com/yeokm1/xhci98 at
`044021d0178de83f8c6b0818bc3aa1ecc10cc2f5`. The controller map moves
`src/xhci_msg4.c` 118-137 and 245-416 (192 lines), and
`src/xhci_msg4.h` 49-54, 104-111 and 161-266 (120 lines).
Window and its declaration are explicit insertions, carried from the
Windows implementation added for record 0009, rather than invented
upstream ranges. Every original line is placed once with the core or host.

The test map `scripts/arrival/msg4-test-ranges.json` partitions
`test/test_msg4.c`: 157-185, 187-223, 457-474, 476-570, 572-585 and
714-728, 208 source lines. It is separate from the controller map because
the Windows driver arrival plan does not hold the test manifest. The
Window vectors are an explicit insertion. The two suites have separate
entry points. A source date in one assertion label is removed by a pinned
edit; its assertion is unchanged.

Contract 0.30 is assigned to record 0082, feature M, after 0.29 for
feature E. The original M1 readings below used the branch's earlier
contract assignment.
The version comment and compile assertion follow it. No service, setting,
layout, default, OS format or host state moves in this pair. Both hosts
and the off image link the same pure unit; no new host name is requested.

The regenerated part lists contain 474 entries and 798 state rows:
13 new helper rows, zero removed entry/state/off rows. The state inventory
also exposes the existing host read of `Hc.IoSpaceLength`, adding its row;
M1 adds no new host state access. All host judge and counter readers remain.
The inventories name the base commits with the M1 working changes present,
not a claim that the base commits already contain this pair.

## Checks read

| Check | Observed result |
|---|---|
| Core controller ranges | 17 sources, 431 ranges, 1790 edits; 0 failures, every destination 0 differences |
| Core neutral test ranges | 1 source, 12 ranges, 3 edits; 0 failures, 0 differences |
| Core source comparison | 107 files, 403156 code tokens, 88 regions (81 adaptations); 0 differences |
| Core test comparison | 60 files, 718644 code tokens, 273 script lines, 27 regions (25 adaptations); 0 differences |
| Core full host suites, MSVC 6.0 and Open Watcom | 139 legs each, 278 successful, 0 failed; neutral suite 93 checks per compiler, 0 failures; adapter 1513 checks per compiler, 0 failures |
| Core contract matrix | 22 successful legs, 0 failed |
| Core build-usb | NT 4.0 DDK, Windows 2000 DDK, WDK 7.1 and Open Watcom compile and link checks pass, including all four xHCI contract images |
| Core rule check | 202 source files, 0 violations; existing stdarg.h pending exception retained |
| Windows arrival | 160 files, 586139 code tokens, 1447 regions in 79 files, 143 line rules; 0 differences; 17 moved sources, 3 moved whole, 232 moved ranges |
| Windows full host suites | 114 successful legs, 0 failed; residual test_msg4 237 checks, 0 failures |
| Windows normal images | x86/amd64, release/qemu: all four built; warning lines 270, 272, 0, 12 |
| Windows native amd64 images | FORCENATIVEOBJECT=1, release/qemu: both built; warning lines 0, 12 |
| Windows imports, normal and native | release and qemu each 12 binaries within their lists; no unlisted import |
| All four surface inventories | each 51 driver and 68 core objects; release 408 names, qemu 499 names; 0 not listed |
| Part lists regenerated and compared | 474 entries, 798 state rows; 0 inventory differences |
| Windows IRQL/lock check | 33 files, 1202 functions, 0 missing tags, 0 missing lock statements, 0 gaps |
| Windows settings | 194 settings, 0 failures |
| Comparator self-tests | core 96 checks, 0 failures; Windows 0 failures |

The core source comparator takes the plan/range fragment fix from commit
6371e909. The Windows move reader likewise gathers fragments against the
core root, rather than the Windows root. Without that correction it read
15 sources and missed this pair. Neither change relaxes token comparison.

Temporary test directories use the scratch TEMP/TMP directory. Python's
restrictive temporary-directory permissions caused access failures in the
source comparator and inventory self-tests. Repeating those checks with
directory creation inheriting parent permissions passed; test logic and
source under comparison were unchanged.

Six altered copies of the actual core body were compiled and run on both
compilers. All twelve were rejected: exact Window size refused (3 failures),
share default zero (2), refusal latch ignored (4), brake saturation late
(1), deadline equality delayed (3), packing shift halved (3). The counts
are the same on both compilers. These are deliberately failing copies,
not failures of the final body.

The first build attempt caught an omitted closing brace at the range end;
the pinned boundary was corrected from 415 to 416 before the passing runs.
An in-process PowerShell build invocation also stopped on routine native
stderr; the prescribed separate powershell -File invocation completed.
Normal amd64 objects use intermediate language, so their surface cannot
be read; the additional native builds supply both amd64 inventories.

No object-identity claim is made. External pinned DOS, VxD/9x-boot and
function-driver builds were not run from these two assigned worktrees;
their validation is outstanding. Final guests remain the lane's one final
regression set, as section 6 requires.

## Remaining work and deviation

M2 remains: private judge/generation/baseline/look state, all reset and
notification wrappers, the backstop/DPC/lifecycle/PCI cutover and tests.
Section 6 orders M1-M2 after the poller, BOT, queue/staging and resume
prerequisites. M1's pure partition uses none of their new seams. M2 is
stopped at that boundary rather than designing an alternative order.
This base still has `HcdBotFlags`, `HcdBotLatch` and `HcdBotReopen` in
`xhci_enumctl.c`, `HcdPdoRkeepFlags` at its resume observation, and no
`RdcuSvcRetryFacts` service of record 0078. The predecessor branches and
R1 are not present. No predecessor feature is implemented by this job.

## M1 integration with dev

The merge integrates the readers, staging and EHCI helper pairs and keeps
M1's 13 helpers and Windows' existing watchdog execution. After integration
with dev through 0.32, the core contract and its compile assertion use 0.33
for mode 4. The core test runner retains the mode-4 and test-flavour staging
suites. The Windows runner links the mode-4 helper unit and the shared EHCI
helpers in their respective suites.

The regenerated part lists have 428 entries and 579 state rows. Relative
to the first parent, the dev integrations remove 19 entry names and 160
state paths and add 11 entry names. All 13 M1 helper entries and the
existing mode-4 off definitions and state paths remain. The four surface
inventories agree with the generated entry names. The existing BOT and
staging annotations are retained on those names. The state gate found
0 accesses outside the part.

The Windows builds used a scratch copy of the merge working tree with
both pins pointing at the core's first parent. The build consumed the
core merge's working files. The tracked Windows pins are left for the
lane to update to the actual core merge commit.

### Timing and locking checklist at the integration

This is a source reading of the integrated M1 behavior. The judge
arithmetic is in the core. The Windows wrappers named below are the
sites for M2.

| Item in record 0082 section 3 | Evidence |
|---|---|
| 1. Normal delivery time | In the core, xhciTolFire in xhci_ctltimers.c runs on XHCI_TOL_TICK_MS (100 ms nominal). XhciTolBackstop in xhci_tol.c compares dequeue, cycle, DPC count and start generation over four elapsed tolerance ticks before a kick. XhciMsg4JudgeDrain/Tick/Stranded in xhci_msg4.c keep the eight event-bearing drains, one-tick grace, claim cancellation before wrap-safe expiry, and eight stranded observations within 600 ticks. These are algorithm and source readings. ISR and DPC latency were not measured. |
| 2. Separate ISR and judge exclusion | In Windows, hcdMsgNtIsr and hcdMsgNtSetReady in rdcu_hcd_msgnt.c use interrupt-object exclusion for the borrow stray run and readiness. hcdIsrDpc in rdcu_hcd_ctl.c calls HcdMsg4DrainLocked once after RdcuCtlDeferred, for a live mode-4 lifetime, under the controller hold. In that call the event baseline is updated before testing whether judging is watched. HcdMsg4NoOpSeen in rdcu_hcd_msg4.c publishes the pass flag, claim snapshot, generation and event baseline in one controller hold. |
| 3. Recheck after the kick | XhciCtlBackstopTick in xhci_ctl.c samples the watched generation under the controller lock, kicks unlocked, then charges the stranded observation under a second hold only if still watching that generation. It publishes either loss unlocked. Windows HcdMsg4LostLatch drops its controller hold before HcdThreadWake. |
| 4. Temporary polling and interrupt return | Windows HcdMsg4QueryStop proves suppression before clearing readiness and disconnecting. HcdMsg4ServedLocked keeps the core backstop draining through the query-released interval even with tolerance off, while HcdMsg4WatchedLocked excludes that interval. HcdMsg4CancelStop reconnects, opens, resets the judge, then enables interrupts. HcdMsg4Resume re-arms and resets before opening. HcdMsg4LostLatch bars delivery and HcdMsg4Failed reports the NT 5 failure. |
| 5. Teardown order | Windows hcdRelease in rdcu_hcd_ctl.c drains timers and closes the poller before disconnect, then closes the core and drains DPCs before release and BAR unmap. HcdMsg4Release closes readiness after barring re-arm. HcdMsgNtRelease tries the silent or eligible absence disconnect, then ClearBusMaster before quarantine if still connected. HcdMsg4Gone's separate configuration check is limited to the eligible nonsurprise path. Both PCI helpers run in work with no spin lock held. |
| 6. Judge admission | Windows HcdMsg4NoOpSeen requires both witness and claim within the 500 ms wait. HcdMsg4WatchedLocked requires live, ready, No Op passed, no query release and no latched loss. hcdMsgNtIsr queues deferred work for the borrow brake and HcdMsg4DpcBrake uses the library check for a claim. hcdConnect routes native MSI and the line away from that judge in rdcu_hcd_ctl.c. The line fallback remains in xhci_poller.c. |

### Integration checks

| Check | Observed result |
|---|---|
| Core controller ranges | 21 sources, 550 ranges, 1938 edits, 0 failures and 0 differences |
| Core mode-4 test ranges | 1 source, 12 ranges, 3 edits, 0 failures and 0 differences |
| Core source and test comparisons | 107 source files, 403177 code tokens, 89 permitted regions. 60 test files, 718726 code tokens, 273 script lines, 28 permitted regions. Both 0 differences. Comparator self-test 97 checks, 0 failures |
| Core host suites | 152 legs each on MSVC 6.0 and Open Watcom, 304 passed, 0 failed. Mode 4 93 checks, adapter 1666 and BOT adapter 513 per compiler, all passing |
| Core contract builds and rules | 22 compile legs passed. Core image compiles and links on all four kits, with 0 unresolved names outside the contract. Rule check 215 files, 0 violations, with the existing stdarg.h exception. Part-list self-test 0 failures |
| Core text, fragments and hashes | Text passes. 54 fragments over 15 lists gather. 235 hashes agree with their files. The stock hash check's scratch replacement self-test hit an access denial. The check repeated with a scratch copy that used overwrite for that operation, and all 38 self-test checks passed |
| Windows arrival and hashes | 153 files, 568780 code tokens, 1736 permitted regions in 76 files, 143 line rules, 0 differences. The core map leaves 299 moved ranges and 3 whole files out of the Windows comparison. Arrival self-test 0 failures. 300 manifest hashes agree with their files |
| Windows host suites and IRQL | 123 host legs passed, 0 failed. Residual mode 4 237 checks and EHCI 2418 checks, all passing. IRQL check 34 files, 1154 functions, 0 gaps |
| Windows images and imports | All four xHCI images built, with 270, 272, 0 and 12 warning lines for x86 release, x86 qemu, amd64 release and amd64 qemu, respectively. Both extra native amd64 images and both x86 EHCI images built. 13 binaries per normal flavour and 5 per native flavour met their import lists. The four xHCI images have identical import sets to the preceding pair |
| Windows surface and state | 52 driver and 74 core objects per configuration, 358 release names and 453 qemu names, 0 unlisted. State inventory 34 files, 5681 accesses, 1192 distinct kind and field pairs, 0 outside the part |
| Windows text and fragments | 1765 files pass text. 92 fragments over 12 lists gather |
| Windows settings | Exit 1 with 20 findings. The same check on the Windows dev merge parent reported the identical 20 findings in the installer and boot converter |

No guest readings were made. M2 still owns the judge state, wrapper, PCI
and watchdog call-site moves. The lane's final split regression and
external-host validation remain outstanding.
