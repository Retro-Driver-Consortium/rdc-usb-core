# Selective suspend move (record 0083)

## Step 1

The core now owns device link initialization, active and deferral
predicates, departure, configuration entry and eligibility, the discarded
Function Wake count and the controller power epoch. The source range map
places all 4339 lines of xHCI98's hcd_susp.c, including 99 lines in five
ranges carried into xhci_suspctl.c. The Windows executor still owns the
suspend pass and uses the shared configuration predicate and notification
drain.

The typed Configure and Defers entries, the host facts, actions and
receipts, and the Read, Commit and Publish services were added in this
step. The integrated part uses contract 0.34.
The host reads the requested switch before worker provisioning and reuses
the provisioning outcome on its second settings read.

| Check | Reading |
|---|---|
| Core host suites | 152 suites each under MSVC 6.0 and Open Watcom 2, 0 failures. Per compiler, test_xhci_suspctl 64 checks, test_xhci_suspedge 50, test_susp 671 and test_xhci_adapt 1668. |
| Altered copies of the lifecycle unit under MSVC 6.0 | All four failed the suite as expected. Allowing enable after worker provisioning fails gave 5 failures, deferring abort-only requests gave 1, omitting the departure drain gave 2, and retaining stale configuration capability gave 2. |
| Core build | NT 4.0 DDK, Windows 2000 DDK, WDK 7.1 amd64 and Open Watcom 2. The complete xHCI image link left 54 contract names and 0 outside the contract on each kit. |
| Core range and whole-file arrival | 20 source files, 549 ranges and 1956 edits with 0 failures. Whole-file comparison 107 files, 403177 code tokens and 89 permitted regions, 0 differences. |
| Core rules and xHCI part lists | 215 source files, 0 violations. Regenerated inventories confirm 420 entry rows and 576 state rows. Text, roadmap lists and fragments pass. |

The part's off unit loses six replaced functions. The entry list loses
XhciSuspGone and XhciSuspLinkInit and gains seven entries. The state list
loses Susp.FwDropped, Counters.SuspSwitch and Counters.SuspSwitchRead.
PowerDown, PowerEpoch and SuspOn are read-only for the host.

Guest readings belong to the final split regression run.

## Step 1 follow-up

The lifecycle suite checks that each non-null Configure call acquires
and releases the controller lock, including when it disables the switch.
An altered copy with both lock calls omitted fails seven checks under
MSVC 6.0.

## Step 2

The common executor now runs at the enumeration pass's existing
suspend position. It owns the pipe gate, endpoint stop and rewind,
link polling and recovery, the Function Wake latch, and configuration
capability reads. It reads ordered client facts, commits slot actions
under the controller lock, and publishes the returned receipt after
unlock. The Windows side continues to own the slots and workers.

The timer loops test the sample before checking the original elapsed
bound on the wrapping work clock. HcdSuspDelay preserves the host's
relative sample delay. Only the 50 us stalls advance the minimum-wait
clock. An active report for START without a pending request still runs
synchronously after unlock. APPLY_DECISION carries the report and
completion flags in client order.

| Check | Reading |
|---|---|
| Core host suites | 155 suite executions per compiler with MSVC 6.0 and Open Watcom 2, 0 failures. The 16 suites exercising the changed units or call sites were also rebuilt per compiler with 0 failures. Per compiler, test_xhci_suspctl had 284 checks, test_xhci_suspedge 50, test_susp 671 and test_xhci_adapt 1662. |
| Executor suite | Covers sample-first deadline order, clock wrap and early delay, minimum stalls, closed and open Function Wake windows, no-client admission, partial arm and disarm, actual wake claims, capability loss and publication after unlock, and lost hub evidence using the presentation generation. |
| Altered copies | Seven altered copies built with MSVC 6.0 and failed as expected. Accepting a closed notification failed 2 checks, reading facts before taking the latch 1, counting an unclaimed wake 2, publishing with the lock held 1, clearing all armed bits at once 1, advancing dwell before the stalls 40, and expiring before the EP0 sample 1. |
| Core images | Four kit legs pass. The complete xHCI image leaves 54 host contract names and 0 outside the contract per kit. The unstubbed link holds 77 listed xHCI host names per kit. |
| Arrival and rules | 24 pinned sources, 670 ranges, 2219 edits and 0 range failures. The whole-file comparison has 105 files, 400519 tokens and 89 permitted regions, with 0 differences. The rule scan covers 217 source files with 0 violations. |
| xHCI part lists | Six replaced off functions removed and HcdSuspDelay added. The entry list drops 41 rows with no Windows caller and adds XhciSuspNote, for 372 rows. The state inventory drops 69 rows with no Windows access, for 502 rows. Surface, state, text, fragments and roadmap checks pass. |

Guest readings belong to the final split regression run. The Windows
receipt lifetime through removal and stop is part of step 3's audit.

## Step 3 and step 2 follow-up

The executor accepts Low, Full, High, SuperSpeed and SuperSpeedPlus.
A latched wake runs with the suspended episode's protocol even if the
host supplies no new vote. The tests drive this path for the USB 2
speeds, and drive an uncertain SuperSpeedPlus sequence with a changing
presentation generation. It keeps the pipe gate shut and cycles the
generation captured at the start. The work-pass test runs the real
enumeration service unpowered and powered. The powered pass forgets
the invalidated slots, releases the resume waiter and reaches the
resume terminal before selective suspend runs.

The selective suspend configuration predicate and Function Wake drop
counter drain are private to xhci_suspctl.c. Neither had a part-list
row after step 2. The regenerated lists name the step 2 pair and
have the same 372 entry and 502 state rows. The off unit has no change
in this step. Integration assigns contract 0.34 after record 0082
section 3.

The sample delay and sample-before-deadline order are unchanged. The
deadline uses the original threshold on the elapsed work clock, whose
reading can differ from real elapsed time by less than one advertised
clock step. Windows floors its interrupt-time reading to milliseconds.

| Check | Reading |
|---|---|
| Core host suites | 155 suite executions each with MSVC 6.0 and Open Watcom 2, 0 failures. Each compiler ran 2861 checks in test_xhci_suspctl, 48 in test_x98_enumport and 1662 in test_xhci_adapt. |
| Altered copies under MSVC 6.0 | All six core variants failed as expected. Restricting votes to High and SuperSpeed failed 9 checks, requiring a fresh vote for a latched wake 6, opening the gate on uncertainty 1, cycling the replacement generation 1, advancing dwell on a sample delay 41, and running link service before invalidation 1. |
| Core build | NT 4.0 DDK, Windows 2000 DDK, WDK 7.1 amd64 and Open Watcom 2 pass. The xHCI image's 54 unresolved contract names and the unstubbed link's 77 listed xHCI host names each have 0 outside the contract. |
| Arrival | The range comparison covers 24 sources, 670 ranges and 2219 edits with 0 failures. Whole-file arrival covers 105 files, 400519 tokens and 89 permitted regions with 0 differences. |
| Rules, text, lists and fragments | 217 source files and 0 rule violations. The part lists match the inventories and their self-test has 0 failures. The text check covers 883 files. The roadmap lists and all 54 fragments pass. |

Guest readings belong to the final split regression set.
