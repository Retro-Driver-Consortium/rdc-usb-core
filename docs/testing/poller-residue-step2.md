# Record 0076, step 2: requested finer-timer policy

Host-only readings of the paired step after core `9d64512d` and Windows
`0b692810`. No guest or real-machine reading was made. The implementation
working files were built on those commits; the inventory headers name
that basis, not a claim that the changes are already in those commits.

## The cut

`xhci_tickctl.c/.h` owns reset, normalized Active, Bar, Stop, boundary
generation and requested microseconds. XhciTickGrantLocked,
XhciTickBoundaryLocked, XhciTickActiveLocked and XhciTickReconcileLocked
replace the poller's four host producers. XhciCtlStartReset resets this
state without resetting the poll owner. Core suspend ensures its early
bar before revoke/contain; core stop bars before quiescing. An early host
bar retains its original boundary advance, while the suspend's own bar
avoids advancing that same bar again. Stop is idempotent until reset.

RdcuXhciTickRead returns a coherent request and diagnostic snapshot,
including eligibility for the existing Windows worker-creation rule.
RdcuXhciTickStop and RdcuXhciTickBar take only a brief controller lock.
They neither apply resolution nor wait. All new entries are in the xHCI
part under contract 0.26, established by step 1; no mandatory service or
new version increment is added. Controller lock encloses poll-role reads,
and TickWant is called after poll unlock. The host's routine is no longer
a policy input. ActiveMs is multiplied by 1000 for the request, separately
from the existing 10000 multiplier for 100 ns diagnostics/application.

Windows TickWant publishes and wakes the one existing worker. Requests
above DISPATCH_LEVEL may be ignored; no event operation is attempted
there. The worker uses TickRead, preserves generation across equal numeric
requests, keeps lookup, actual-call counters and system-time bookkeeping,
and releases before reacquiring after a boundary. Early stop also wakes
its independent worker-stop latch. The late join's position is unchanged.
The old observer remains its sole provider until step 3.

The original source cut is 49 timer lines and 9 header lines, at the
pinned xHCI98 commit recorded in legal-provenance.md. The map fully
partitions src/hcd_tmr.c. Windows permitted regions exclude the same
moved lines. The core strip comparison and Windows move-map reader now
both gather map fragments; regression cases cover these omissions.

## Inventories

The image-wide lists are regenerated, 463 entries and 794 state rows.
XhciPollTmrWant loses its entry after the last host use. Poll.Role and
Hc.PollService lose their state rows. The three public Tick entries are
listed. All six timer off hooks remain until step 3, as that pair removes
the old observer. Application diagnostics, observer reads/writes and
remaining lifecycle rows remain where the current inventory requires them.

The state inventory reads 33 files, 6339 accesses (4878 reads, 1461 writes)
and 1407 distinct fields. Its 139 access, 20 list, 6 part-list and 1 header
cases pass. The x86 release/QEMU inventories read 51 driver and 68 core
objects, with 397 and 488 taken names. The lists compare to their inputs.

## Checks

| Check | Reading |
|---|---|
| Core range comparison | 16 sources, 440 ranges, 1797 edits, 0 failures and 0 destination differences |
| Core strip comparison | 107 files, 403156 code tokens, 88 regions (81 adaptations), 0 differences; 50 range destinations left to the range check |
| Core rule check | 202 files, 0 faults; the existing stdarg.h pending allowance remains |
| Complete core host suites, MSVC 6 and Open Watcom 2 | 139 suites per compiler, 278 successful legs, 0 failures |
| Final focused suites, both compilers | Adapter 1544 checks, policy 69 checks, poller all cases passed; 0 failures |
| Altered policy copies, MSVC 6 | Four rejected: wrong units 3 failures, WATCH requesting 1, missing generation 3, missing stop 3 |
| Core strip self-test | 97 checks, 0 failures, including gathered range destinations |
| Windows arrival comparison | 160 files, 586957 code tokens, 1454 regions in 79 files, 143 line rules, 0 differences; 16 sources, 3 moved whole, 237 moved ranges |
| Windows arrival self-test | 0 failures, including a sibling map fragment |
| Windows IRQL check | 33 files, 1196 functions, 0 tag or lock gaps |
| Windows settings | 194 settings pass; 2 not-arrived part names, 31 documented data-name sites |
| Imports | 12 binaries per flavour within their lists, no new static x86 timer-resolution or lookup import |
| Fragments and text | Both trees pass; source and documents are ASCII with CRLF |

Self-tests that create temporary trees use the lane's temporary directory.
The local launcher gives new directories ordinary inherited permissions
because restrictive temporary-directory permissions prevent nested writes
in this environment. It changes no tracked code or test assertions.

## Images

scripts/build-wdm.ps1 builds all four images against this core worktree.

| rdcuxhci.sys | Bytes | Warning lines |
|---|---:|---:|
| x86 release | 569261 | 270 |
| x86 QEMU | 666877 | 272 |
| amd64 release | 625664 | 0 |
| amd64 QEMU | 1214976 | 12 |

## Remaining work

Step 3 moves observer ownership and adds ticketed application reports,
removing the old timer off hooks. Step 4 internalizes poll opening and the
connected interval, finishes the lifecycle inventory and makes the
specified three-system QEMU readings. This step does not claim Windows
scheduling, child-power/completion races or guest timing were exercised.

## Pair handoff

Core `1651ebbc` was committed first. Windows advanced core.commit to that
commit and was committed as `941ac2a3`. Steps 3 and 4 have not begun.
