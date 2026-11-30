# Record 0082: the readers' pair Q4

Working-tree readings based at core `e78e8bce` and Windows `b64c38bd`.
Contract 0.26 is retained for this record; its version comment now includes
the synchronous sink and host publication services. No guest reading was
made. The owner reserves guests for the final split regression set.

The mixed publication and bounded flush move from Windows's
`rdcu_hcd_log.c` into `src/xhci/xhci_logx.c`: hcdLogTolLocked,
hcdLogCountersLocked and XhciLogFlushRun. The range map places pinned
xHCI98 hcd_log.c 67-113, 120-191, 196-204, 206-211, 213-237, 240-406
and 441-475 here: 361 lines, seven ranges. The retained host words remain
at six explicit append positions. Timer publication finishes before the
first host callback; all emission occurs with both locks released.

Readiness is hcdQuirkReady's private mapping/started/actual-power verdict.
The adapter alone owns mapping and started. HcdQuirkPowerAccess can own
only power permission, ignores unmapped grants, and cannot grant mapping.
A contract-only suspend revokes permission after its quirk/halt; a part
host retains its explicit permission through suspend until actual power
loss. Failed resume and stop/release revoke permission. First-reset setup
also revokes the preceding attempt's facts. FlushBusy is separate,
controller-locked allocation-lifetime state, never reset at start.
The door has no move.

HcdLogEmit and HcdLogHostWordsLocked join list (a), with off answers of
0/no-op and declarations in rdcuxhc.h. HcdQuirkPowerAccess and
XhciLogFlushRun join (b). XhciLogFlushBegin, XhciLogFlushEnd and
XhciLogxDrain leave (b): no host call remains. Regeneration gives 456
entries and 671 state rows; 100 state rows leave and 77 retained rows
change read/write classification. No private permission/busy field is
exposed as a state row.

| Check | Result |
|---|---|
| Pinned range comparison | 15 sources, 440 ranges, 1809 edits, 46 destinations; 0 failures |
| Whole-file arrival comparison | 107 files, 403177 code tokens, 89 regions (82 adaptations), 0 differences; 50 range-made files delegated |
| Rule check | 201 source files, no prohibited OS header/name or cross-controller include; part lists pass |
| build-usb.ps1 | Per-unit and three link checks pass with NT 4.0 DDK, Windows 2000 DDK, WDK 7.1 amd64 and Open Watcom 2; four contract-only xHCI image links pass |
| test-usb.ps1, MSVC 6.0 and Open Watcom 2 | 278 legs exit 0, including reused unchanged programs; 0 failed builds or test legs |
| Final focused rebuild, both compilers | Five suites each, 10 legs exit 0: readers 1988 checks, adapter 1540, quirks 618, log export/flush 69679; controller reports 0 failures |
| Exact publication oracle, both flavours | Pre-move Windows publication versus the new body plus actual host-position provider: 3 byte comparisons each, 6 total, 0 differences |
| Altered flush copies, MSVC 6.0 | Seven built and rejected: busy leaked 7 failures; cursor bypass 1; emission locked 22; missing host position 1; busy ignored 4; per-chunk emits 1; probe refusal ignored 4 |
| Windows ticket bodies, MSVC 6.0 | Actual shutdown-wait/ack bodies on fakes: 8 checks, 0 failures |
| Windows context wrapper, MSVC 6.0 | Actual HcdLogFlush body on fakes: 6 checks, 0 failures |
| Release guard altered copy | Removing the QEMU guard is rejected at compile: QemuDeadClaims is absent from release core state |
| Text and fragments | 791 ASCII/CRLF files, 16 text self-tests; 32 fragments of 10 shared lists gather |
| State and native object surfaces | Windows record below; all four surfaces and state accesses are within the regenerated part |

The focused suites use the existing test-usb.ps1 registrations and their
actual moved bodies. The focused runner is a scratch copy selecting the
five suites, without assertion changes. Its Open Watcom reader/adapter
builds report 5/31 existing warnings; other focused legs report 0.
The final flush suite also checks host-position order and timer-copy-before-
callback. The altered copies ran before these two extra assertions.

Publication and ticket oracles are scratch programs using the actual old
publication, new publication/providers, and retained ticket bodies, with
only platform primitives faked. They are additional readings, not new
production implementations. Temporary self-test directories use inherited
scratch permissions; no self-test assertion is bypassed.

No byte identity of Windows images is claimed. No external embedding
build or guest run is claimed. The lane must commit core Q4, update the
Windows pin to that exact commit, and commit Windows Q4. Q4 completes this
feature's four pairs; the other four features and final regression belong
to their lanes. No design deviation was required.

## State rows removed after their last host use

```
XHCI_CORE CmdEnableRefused r -
XHCI_CORE CmdLeftRefused r -
XHCI_CORE CmdLeftSettled r -
XHCI_CORE CmdSettleCommands r -
XHCI_CORE Counters.CompositeIntervals r -
XHCI_CORE Counters.DevicesAddressed r -
XHCI_CORE Counters.LineMoveMasked r -
XHCI_CORE Counters.LineMoves r -
XHCI_CORE Counters.LineRetireAttempts r -
XHCI_CORE Counters.PollArmsDisplaced r -
XHCI_CORE Counters.PollIntervalMaxMs r -
XHCI_CORE Counters.PollIntervalsDiscarded r -
XHCI_CORE Counters.PollKicks r -
XHCI_CORE Counters.PollParks r -
XHCI_CORE Counters.PollPeekHits r -
XHCI_CORE Counters.PollPeeks r -
XHCI_CORE Counters.PollPeriodLast r -
XHCI_CORE Counters.PollPromotions r -
XHCI_CORE Counters.PollRole r -
XHCI_CORE Counters.PollRuns r -
XHCI_CORE Counters.PollRunsWithEvents r -
XHCI_CORE Counters.PollStateLast r -
XHCI_CORE Counters.SlotsEnabled r -
XHCI_CORE Counters.TopoBehindHubNoSpeed r -
XHCI_CORE Counters.Usb2HubSpeedFallbacks r -
XHCI_CORE Counters.WatchAsserted r -
XHCI_CORE Counters.WatchLooks r -
XHCI_CORE Counters.WatchStalePairs r -
XHCI_CORE EnumCommandsBusy r -
XHCI_CORE EnumCommandsBusyCleared r -
XHCI_CORE EnumCommandsRefused r -
XHCI_CORE EnumCommandsTimedOut r -
XHCI_CORE EnumTransfersDeparted r -
XHCI_CORE EnumTransfersTimedOut r -
XHCI_CORE EnumWaitDrains r -
XHCI_CORE FastPollFallbacks r -
XHCI_CORE FastPollOpened r -
XHCI_CORE Hc.CommandsAbandoned r -
XHCI_CORE Hc.CommandsIssued r -
XHCI_CORE Hc.CommandsTimedOut r -
XHCI_CORE Hc.InitStatus r -
XHCI_CORE Hc.InitStep r -
XHCI_CORE Hc.InterruptCount r -
XHCI_CORE Hc.LineRetireState r -
XHCI_CORE Hc.Log.DebugViewBytes rw -
XHCI_CORE Hc.Log.DebugViewEmits rw -
XHCI_CORE Hc.Log.Publishing w -
XHCI_CORE Hc.LogErrorsOverBudget r -
XHCI_CORE Hc.QuiesceFailures r -
XHCI_CORE Hc.RecoveryCompletions r -
XHCI_CORE Hc.RestoreEventsDiscarded r -
XHCI_CORE Hc.RestoreEventsFatal r -
XHCI_CORE Hc.RestoreFatalCode r -
XHCI_CORE Hc.RestoreFatalKind r -
XHCI_CORE Hc.ResumeReinits r -
XHCI_CORE Hc.SuspendCount r -
XHCI_CORE Hc.Tol.HubLoc r -
XHCI_CORE Hc.Tol.HubLoc.Charges r -
XHCI_CORE Hc.Tol.HubLoc.Rearms r -
XHCI_CORE Hc.Tol.HubLoc.Reenums r -
XHCI_CORE Hc.Tol.HubLoc.Repowers r -
XHCI_CORE Hc.Tol.RootLoc r -
XHCI_CORE Hc.Tol.RootLoc.Charges r -
XHCI_CORE Hc.Tol.RootLoc.Rearms r -
XHCI_CORE Hc.Tol.RootLoc.Reenums r -
XHCI_CORE Hc.Tol.RootLoc.Repowers r -
XHCI_CORE Hc.Tol.Stats r -
XHCI_CORE Hc.Tol.Stats.BackstopDrains r -
XHCI_CORE Hc.Tol.Stats.CapIntervals r -
XHCI_CORE Hc.Tol.Stats.Codes r -
XHCI_CORE Hc.Tol.Stats.Cycles r -
XHCI_CORE Hc.Tol.Stats.CyclesDropped r -
XHCI_CORE Hc.Tol.Stats.CyclesPrePdo r -
XHCI_CORE Hc.Tol.Stats.CyclesRefused r -
XHCI_CORE Hc.Tol.Stats.DeadEpisodes r -
XHCI_CORE Hc.Tol.Stats.HaltReads r -
XHCI_CORE Hc.Tol.Stats.HaltStale r -
XHCI_CORE Hc.Tol.Stats.HchRecoveries r -
XHCI_CORE Hc.Tol.Stats.Holds r -
XHCI_CORE Hc.Tol.Stats.OcFaults r -
XHCI_CORE Hc.Tol.Stats.PedFaults r -
XHCI_CORE Hc.Tol.Stats.QueueBadCodes r -
XHCI_CORE Hc.Tol.Stats.QueueErrors r -
XHCI_CORE Hc.Tol.Stats.QueueForeign r -
XHCI_CORE Hc.Tol.Stats.QueueHalts r -
XHCI_CORE Hc.Tol.Stats.QueueUnmatched r -
XHCI_CORE Hc.Tol.Stats.Repowers r -
XHCI_CORE Hc.Tol.Stats.RetryDiverts r -
XHCI_CORE Hc.Tol.Stats.RetryExhausted r -
XHCI_CORE Hc.Tol.Stats.RetryRecovered r -
XHCI_CORE Hc.Tol.Stats.RetryReplayed r -
XHCI_CORE Hc.Tol.Stats.RetryResetFailed r -
XHCI_CORE Hc.Tol.Stats.RetryResets r -
XHCI_CORE Hc.Tol.Stats.WindowRefused r -
XHCI_CORE SerialDeferFailed r -
XHCI_CORE SerialDeferOk r -
XHCI_CORE SerialDeferrals r -
XHCI_CORE SerialIdsRefused r -
XHCI_CORE SerialIdsTaken r -
XHCI_CORE SerialReadsFailed r -
```
