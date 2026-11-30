# Record 0076, step 1: poll initialization and settings input

Host-only readings for the paired step. No emulator or physical-device
reading was made. Steps 2 to 4 have not started.

The core create is the sole poll-owner initializer. Windows retains the
poll lock, caches the existing delivery-settings reads and platform-adjusted
mode, and pushes them after adapter reset before poll open. The unknown
start-decision diagnostic is kept in the host cache. No pinned source range
changes destination: the duplicate initialization is deleted in the host's
permitted adaptation. Contract 0.26 adds RDCU_XHCI_POLL_INPUT and
RdcuXhciPollInput; its off provider pushes absent values.

The input refuses invalid flags, unnormalized modes, null input, another
core and a live start or poll owner, without changing state. A closed owner
may retain its previous role. The core owns fine-switch normalization and
the requested-period diagnostic in 100 ns units; the apply worker and
observer are unchanged at this step.

## Host suites

The full scripts/test-usb.ps1 run with MSVC 6 and Open Watcom completed:
138 suites per compiler, 276 legs, every exit 0. Build warnings: 3 and 162
respectively. After the final test additions, a focused rerun of
test_xhci_adapt, test_xhci_poller and test_poll passed on both compilers:
1,535 adapter checks, all poller cases and 562 pure polling checks, zero
failures. The adapter has 0 build warnings with MSVC 6 and 26 with Open
Watcom; the other two suites have 0 with each compiler.

Two altered copies of the real adapter were built with MSVC 6 and run
against the final adapter suite. Reinitializing Poll before start settings
fails 2 checks. Discarding the raw/found settings fails 1 check. Both exit 1.

## Comparisons and checks

The core range comparison reads 15 sources, 419 ranges and 1,787 edits:
0 failures and 0 differences in every destination. The strip comparison
reads 107 files, 403,156 code tokens and 88 permitted regions (81
adaptations): 0 differences; 48 range-based files are checked separately.
The core rule check reads 200 files, with no fault; its existing stdarg.h
exception remains pending under question 510.

The Windows comparison reads 160 files, 587,217 code tokens, 1,418
permitted regions in 79 files and 143 line rules: 0 differences. Its moved
ranges remain 227 from 15 sources, with 3 sources moved whole. Field-path
rules account for 1,409 sites in 20 files, 12 groups and 239 fields.
Windows settings: 194 settings, all written and documented. IRQL and lock
statements: 33 files, 1,200 functions, 0 gaps.

The regenerated part lists have 461 entries and 796 state rows, matching
scripts/xhci-part-lists.py compare. The entry XhciPollInit is removed and
RdcuXhciPollInput added. State rows Poll and PollValues are removed;
Counters.TmrDesired, Counters.TmrSwitch, Counters.TmrSwitchRead and
PollValues.Mode lose write permission. The current image-wide inventory
also adds the existing host read of Hc.IoSpaceLength. All other timer,
observer and lifecycle entries remain. The state inventory reads 33
files, 6,350 accesses (4,884 reads and 1,466 writes), 1,411 distinct fields;
its 139 access, 20 list, 6 part-list and 1 header self-test cases pass.
The x86 release/QEMU surface inventories read 51 driver and 67 core objects,
with 395 and 486 taken names; every name is within the contract and part.
The inventory inputs are working files on the commits named by the lists,
not a claim that the uncommitted changes exist in those commits.

## Windows images

scripts/build-wdm.ps1 completed all four images, exit 0. Warning counts for
rdcuxhci.sys are 270, 272, 0 and 12 in the order below.

| Image | Bytes |
|---|---:|
| x86 release | 568765 |
| x86 QEMU | 666381 |
| amd64 release | 625152 |
| amd64 QEMU | 1214464 |

The import checks pass for 12 binaries in each flavour, with no static
x86 timer-resolution or routine-lookup import. Fragment checks pass in
both trees. Final text checks cover the records and lists as well.

## Pair handoff

Core `9d64512d` was committed first. Windows advanced core.commit to that
commit and was committed as `0b692810`.
