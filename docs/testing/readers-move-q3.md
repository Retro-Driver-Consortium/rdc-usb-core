# Record 0082: the readers' pair Q3

Host-only readings of the Q3 working trees, based at core `5b153b06` and
Windows `50c8a14e`. No guest or controller reading was made; the owner
reserves guest regression for the final split set. Q4 remains.

## The move

`XhciCountersPoll` in `src/xhci/xhci_counters.c` replaces both the Windows
`HcdCountersPoll` and the adapter's off provider. It takes the controller
lock, copies fatal status, mask failures and line retirement, publishes
timer lateness under controller then timer, publishes quirk words and
pool-ring occupancy, and unlocks before the portable scalar traces.
It neither resets counters nor alters their layout. The Q2 initializer
and its three sentinels remain unchanged.

The core pre-pass and adapter release call it directly. Windows failure
and final stop call it explicitly. Windows retains `HcdCountersHostTrace`
for ghost-PDO and short-header URB diagnostics, called after Work and gate
release, and immediately after failure/stop polls. These unlocked diagnostic
reads can occur later in the work pass, as the record allows. There is no
new host service. The door stays Windows-owned.

Pinned xHCI98 `044021d0178de83f8c6b0818bc3aa1ecc10cc2f5`,
`src/hcd_log.c` 659-691 (33 lines), moves to the counter unit. The range
replacement records portable types, timer publication and the split tail.
Windows retains 692-698 and compares its wrapper and the changed calls
through explicit permitted regions. No whole-file arrival is claimed.

Contract 0.26 remains unchanged. The host-name list loses HcdCountersPoll;
the off body and interim declaration are deleted. Regenerated part lists
have 457 entries and 771 state rows. Entries remove XhciPoolFree,
XhciTimersPublish and hcdCountersTrace, adding XhciCountersPoll. State
removes these XHCI_CORE paths after their last host access:

- Counters.FatalStatus, Counters.InterruptMaskFailures,
  Counters.LineRetireState, Counters.PoolRingsInUse,
  Counters.TimerLate and Counters.TimerLateMax;
- Hc.FatalStatusDetected, Hc.InterruptMaskFailures and Hc.RingPool;
- IsoBeiTds, IsoCapOut, IsoPageLargestPackets, IsoPageLargestTrbs,
  IsoPagesBuilt, IsoPagesRefusedBudget, IsoPagesRefusedMemory and
  IsoPagesRetiredCount.

Other door, quirk, shutdown and counter readers keep their rows.
The inventory headers identify the committed bases of the working trees.

## Readings

| Check | Result |
|---|---|
| Pinned hcd-ranges | 15 sources, 426 ranges, 1795 edits; all 45 destinations, 0 failures |
| Whole-file stripped comparison | 107 files, 403177 code tokens, 89 regions (82 adaptations), 0 differences; 49 range-made files left to range checks |
| Broad host runner, both compilers | 278 legs attempted, 277 passed; the first readers fixture failed compilation before its final correction |
| Final focused runner, MSVC 6.0 and Open Watcom | 8 legs passed: readers 1988 checks, adapt 1540, quirkctl 611, ctl 0 failures, each compiler |
| build-usb.ps1 | nt4, w2k, wdk71 and ow passed, including four complete xHCI contract links; 0 unresolved host names and 0 names outside contract in those links |
| Rules | 201 files under src, 0 violations; existing stdarg exception remains pending |
| Suite coverage | 105 units, 0 exempt, all covered |
| Text and fragments | 790 ASCII/CRLF files, 16 text self-test cases; 32 fragments of 10 shared lists gather |
| Part-list generator | 457 entries, 771 state rows, each held to src |
| Windows arrival | 160 files, 586405 code tokens, 1434 regions in 79 files, 143 line rules, 0 differences; 231 moved ranges |
| Windows native-object surfaces | 51 host and 68 core objects per flavour; 390 release and 482 qemu names, both architectures, 0 not listed |
| Windows state | 33 files, 6268 accesses (4832 read, 1436 write), 1375 distinct pairs, 0 outside the part |

The actual reader body is exercised across all 33 free-ring counts,
checking lock ownership, timer-before-quirk publication, each copied scalar,
all 40 timer values, balanced holds and preservation of unrelated counters
and version sentinels. The controller suite checks the pre-pass placement;
the adapter suite links the actual new unit and reaches release.

Seven altered copies built with MSVC 6.0 and each failed the 1988-check
suite: fatal copy removed (33 failures), mask copy removed (33), retirement
copy removed (33), quirk publication removed (33), timer publication removed
(1386), occupancy removed (32), unlock removed (33).

Self-tests needing temporary directories use the scratch TEMP/TMP with
ordinary inherited directory permissions; assertions are unchanged.
Validation deviation: no external DOS, VxD/9x-boot or function-driver
embedding build was run within the two assigned worktrees.
The core's four toolchain links are the embedding evidence for this pair.

## Handoff

Q3 changes are uncommitted for the lane. Windows core.commit still names
the committed Q2 core base; builds warn about and use the Q3 working tree.
The lane must commit core first, pin that exact commit, then commit Windows.
Q4 readiness, power permission, publication and flush are not started.
