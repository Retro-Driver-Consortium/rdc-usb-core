# Mode 4's watchdog in the core, record 0082 M2

M2 moves the mode-4 judge, generation, event baseline and look latch to the
xHCI controller. Windows still owns connection and interrupt readiness,
query-stop, re-arm, removal, loss reporting, the library look and the
interrupt object's stray run. Both off and Windows builds use the same
controller unit, `src/xhci/xhci_msg4ctl.c`.

The range comparison maps 108 pinned lines of xHCI98's `src/hcd_msg4.c`
into the controller unit and five of `src/hcd.h` into `xhci_core.h`.
These ranges cover the judge reset, restart, drain, tick and stranded
operations, the look latch and the PCI clear and presence checks. Windows
calls the core for the stranded count used in its loss diagnostic. Its start
and initial connect call Fresh before delivery is admitted. The initial
connect repeats the look clear before delivery can owe a look. Cancel-stop
reconnect uses the preserving reset.

Record 0082 section 3 records the recovery's use of the existing
`HcdMsg4Live` host predicate. A connection or retained claim can be live
during recovery while watchdog judging and servicing are both off. The
predicate preserves the old restart condition. The off provider returns
zero. The integrated part uses contract 0.33, with its version line covering
M1 and M2.

M2's part lists before integration had 432 entries and 577 state rows.
Eight part entries were added. Windows stopped using `XhciMsg4JudgeDrain`,
`XhciMsg4JudgeReset`, `XhciMsg4JudgeStranded`, `XhciMsg4JudgeTick`,
`Counters.Msg4Stranded` and `Hc.EventsTotal`, so those rows left.
`Counters.Msg4Lost` and `Hc.Msg4NoLine` remain part state. Four off hooks
left with the Windows providers: judge generation, restart, tick and
stranded. Restart, tick and stranded are now core operations.

## Timing and locking checklist

| Item in record 0082 section 3 | Where it holds |
|---|---|
| 1. Normal delivery time | `xhci_ctltimers.c:xhciTolFire` still runs the backstop at the nominal 100 ms tolerance cadence. `xhci_ctl.c:XhciCtlBackstopTick` passes the ring dequeue and cycle, DPC count, start generation and tolerance tick to `XhciTolBackstop`. `xhci_msg4ctl.c` reads that same clock for the judge. The pure judge keeps eight event-bearing drains, one grace tick, claim cancellation before wrap-safe expiry and eight stranded observations within 600 ticks. The host tests check the backstop threshold and deadline wrap. ISR and DPC latency were unmeasured. |
| 2. ISR exclusion and judge locking | Windows `rdcu_hcd_msgnt.c` still uses interrupt-object exclusion for readiness and the borrow stray run. `rdcu_hcd_ctl.c:hcdIsrDpc` has one call to `HcdMsg4DrainLocked` after `HcdCtlDeferredRun` under the controller lock. The core advances the event baseline before consulting the watch predicate. `rdcu_hcd_msg4.c:HcdMsg4NoOpSeen` publishes the pass flag and invokes `HcdMsg4JudgeResetLocked` in the same hold. The test checks that the reset takes no nested hold and that unwatched drains advance the baseline. |
| 3. Recheck after the kick | `XhciCtlBackstopTick` snapshots the private generation while watching under the controller lock, kicks unlocked, and charges stranded only when watching and the generation still match in the second hold. Both loss results are published unlocked. The Windows latch in `HcdMsg4LostLatch` wakes after releasing its lock. The test resets the judge inside the simulated kick and sees no stranded charge. It also checks both loss paths. |
| 4. Temporary polling and interrupt return | Windows `HcdMsg4QueryStop` still proves suppression before clearing readiness and disconnecting. `HcdMsg4ServedLocked` keeps a query-released controller's backstop active with tolerance off, while `HcdMsg4WatchedLocked` excludes it. The test observes the kick without a judge charge. `HcdMsg4CancelStop` reconnects, opens, restarts the judge and enables interrupts in that order. `HcdMsg4Resume` re-arms, restarts and opens. `HcdMsg4LostLatch` bars delivery and `HcdMsg4LostThread` reports NT 5 failure. |
| 5. Teardown order | Windows `rdcu_hcd_ctl.c:hcdRelease` drains timers and closes the poller before disconnect. `HcdMsg4Release` bars re-arm before clearing readiness under ISR exclusion. `HcdMsgNtRelease` attempts a silence-proven or eligible absence disconnect, then calls the core BME helper before quarantine if still connected. `HcdMsg4Gone` asks the core configuration-presence helper only for the existing live nonsurprise route, before the mask/bar hold. Release closes the core and drains DPCs before freeing it and unmapping the BAR. The PCI tests check unlocked access, failed and all-ones reads, and readback after a failed write. The caller conditions were checked in Windows source. |
| 6. Admission to the live msi4nt judge | `HcdMsg4NoOpSeen` retains the 500 ms wait for both the witness and a claim. `HcdMsg4WatchedLocked` still requires live, ready, No Op passed, no query release and no loss. `hcdMsgNtIsr` still queues the DPC for the borrow brake and `HcdMsg4DpcBrake` retains the library claim-brake path. `rdcu_hcd_ctl.c:hcdConnect` routes native MSI and INTx separately. INTx's automatic fallback remains in `xhci_poller.c`. |

`HcdMsg4Look` applies the Windows eligibility checks before consuming a
request. `HcdMsg4TakeLook` tests and clears the latch in one controller
hold. The Windows timestamp and library call follow unlocked. The new
suite posts a stranded event immediately after the hold and verifies that
a second look is still owed.

## Checks read

| Check | Observed result |
|---|---|
| Core controller ranges | 22 sources, 575 ranges and 1951 edits, 0 failures and 0 destination differences |
| Core mode-4 vector ranges | 1 source, 12 ranges and 3 edits, 0 differences |
| Core source and test strip comparisons | 107 source files, 403177 code tokens and 89 permitted regions. 60 test files, 718726 code tokens, 273 script lines and 28 permitted regions. Both 0 differences |
| Core host suites | 153 legs on MSVC 6.0 and 153 on Open Watcom, 0 failures. On each compiler, `test_xhci_msg4ctl` 126 checks, `test_xhci_msg4` 93, `test_xhci_adapt` 1667 and `test_xadapt_bot` 513, all passing. `test_xhci_ctl` reports 0 failures on both |
| Core build and contract matrix | Core images compile and link with the NT 4.0 DDK, Windows 2000 DDK, WDK 7.1 and Open Watcom. All 22 contract compile legs pass |
| Core rules, text and fragments | 217 source files, 0 rule violations, existing `stdarg.h` exception. 877 text files pass. 54 fragments over 15 lists gather |
| Windows arrival and hashes | 153 files, 568146 code tokens, 1749 permitted regions in 76 files and 143 line rules, 0 differences. 311 moved ranges and 3 whole moves excluded from the Windows comparison. All 300 manifest hashes agree |
| Windows builds and imports | All four xHCI images build. Warning lines for x86 release, x86 qemu, amd64 release and amd64 qemu are 268, 270, 0 and 12. Both native amd64 builds pass with 0 and 12 warning lines. 13 binaries per normal flavour meet their import lists. Each xHCI image's exact import set matches the M1 integration baseline |
| Windows surface and state | Per configuration, 52 driver and 75 core objects. 362 release and 457 qemu names taken, 0 unlisted. Generated entries and state match the inventories, and the nine existing entry annotations were restored. 34 files, 5644 accesses and 1183 distinct kind and field pairs, 0 outside the part |
| Windows host suites, IRQL, text and fragments | 123 host legs passed, 0 failed. IRQL and lock check covers 34 files and 1147 functions, 0 gaps. 1765 text files pass. 92 fragments over 12 lists gather |
| Windows settings | Exit 1. The same 20 installer and boot-converter findings as the Windows merge parent |
| Comparator and part-list self-tests | Core strip comparator 97 checks, 0 failures. Windows arrival and core part-list self-tests 0 failures |

Three altered copies of the controller unit were rejected by the MSVC 6.0
suite. A nested No Op reset lock caused 31 failures. Double charging a
drain caused seven. Clearing the look latch after unlock lost the next
notification and caused one. The Windows part-state check rejected a
private generation read in an altered host file. The rules check rejected
an added Windows kit include and system-time call in an altered core file.

The first controller test run applied its backstop kick assertion to other
existing kick callers. The assertion was scoped to the mode-4 backstop
cases before the reported run. The part, state and arrival self-tests used
temporary directories inheriting parent permissions after the sandbox
refused the default private-directory permissions.

The Windows builds used the existing pin for the base of the checked core
working tree. The lane will set the pin to the M2 core commit when it
commits this pair.

No guest or hardware readings were made. The lane's final split
regression and external-host builds remain outstanding. Combined ordering
coverage is pending rebase onto 0080/0083. M2 uses no new interface from
either record and leaves their configuration and selective-suspend
ownership alone.

