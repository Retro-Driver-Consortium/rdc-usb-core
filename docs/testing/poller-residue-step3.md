# Record 0076, step 3: ticketed application and core observation

These are host-only readings of the step 3 working files over core
`17994166` and Windows `ed40b627`. No guest or real-machine reading was
made. Step 1, step 2 and step 1 fixes are already committed.

## The cut

`xhci_tickctl.c/.h` owns observer reset, atomic-width epoch, phase,
observer start serial, baseline and all seven TmrObs publications.
XhciTickEpoch precedes the poll timestamp; XhciTickObserveLocked runs
under controller and poll locks. Create and start reset seed RELEASED,
even epoch and no baseline, without reinitializing the poll owner.

RdcuXhciTickReport takes the controller lock briefly and makes no
resolution request. BEGIN returns a unique nonzero ticket and makes epoch
odd. END validates the kind and ticket, stores the raw returned 100 ns
value and publishes the completed phase independently of that value.
Invalid, nested, duplicate and stale reports change nothing. Reset
invalidates a pending ticket without reusing it. Exhaustion permanently
disables observation for that object and invalidates its baseline.

Windows deletes HcdTmrObsEpoch and HcdTmrObserveLocked and their observer
storage/reset. Its one apply worker reports BEGIN before the QEMU delay
and actual call, END after return, with no lock spanning either. Report
refusal never suppresses application, release or cleanup. Actual-call
counts, returned resolution, elapsed-duration arithmetic, call-trace
serial and late join remain the host's. All six timer off hooks and their
private declarations are gone. The off image links the real core observer.

Additional pinned original source is src/hcd_tmr.c lines 55, 88-89, 93,
262, 293-294 (7 lines) and src/hcd.h lines 1637-1638, 1643 (3 lines).
The former Windows observer insertion has no invented original range;
its permitted insertion is removed and its core adaptation recorded.
Provenance and range pins identify the original repository and commit.

Contract stays 0.26, introduced in step 1 for this whole record. The new
part entry and four event constants complete its application reports;
there is no new mandatory host service.

## Inventory

The regenerated lists compare exactly to their inputs: 462 entries and
788 state rows. Removed entries: XhciPollTmrObsReset, XhciPollTmrObserve.
Added: RdcuXhciTickReport. All seven Counters.TmrObs rows change rw to r;
the host's log readers still need them. No state row is deleted.
Other lifecycle, actual-call and helper diagnostics remain as used.

Windows state inventory: 33 files, 6308 accesses (4854 reads, 1454 writes),
1393 distinct fields. Its 139 access, 20 list, 6 part-list and 1 header
self-test cases pass. Surface inventories read 51 driver and 68 core
objects per x86 flavour: 396 release and 487 QEMU names, 0 unlisted
against the contract plus the regenerated part entries. Headers explicitly
name working files over the committed basis.

## Checks

| Check | Observed result |
|---|---|
| Core range comparison | 16 sources, 453 ranges, 1804 edits; 0 failures and 0 destination differences |
| Core strip comparison | 107 files, 403156 tokens, 88 regions (81 adaptations); 0 differences; 50 range files delegated to ranges.py |
| Core build-usb | nt4, w2k, wdk71 and ow pass; contract xHCI image has 51 unresolved contract services per leg, 0 interim host names and 0 outside the contract |
| Full core host suites, MSVC 6 and Open Watcom 2 | 139 suites per compiler, 278 passing legs, 0 failures; adapter 1547 and timer 98 checks per compiler |
| Final focused suites after strengthening the phase/order assertions | Adapter 1547 checks, timer 99 checks, poller all cases passed, each with both compilers; 0 failures |
| Altered copies, MSVC 6 | Eight rejected; counts below |
| Core rules | 202 files, 0 faults; existing stdarg.h pending allowance remains |
| Windows arrival | 160 files, 586706 tokens, 1476 regions in 79 files, 143 line rules; 0 differences; 16 sources, 3 whole moves, 244 moved ranges |
| Windows IRQL | 33 files, 1194 functions, 0 tag/lock gaps |
| Windows settings | 194 settings pass, 2 not-arrived names and 31 documented data-name sites |
| Imports | 12 binaries per flavour pass; no new static x86 timer-resolution or lookup import |
| Fragments | Core 19 fragments of 9 lists; Windows 25 of 10; both gather |
| Text | Both trees pass ASCII and CRLF checks |

The first surface/state attempts used an unsuitable temporary directory
and failed before producing inventories. The successful runs use the
lane's temporary directory and its existing untracked runtime launcher,
which gives temporary directories ordinary inherited permissions. No
tracked checker or assertion is changed.

The altered copies fail with these counts: phase changed at request time
1; stale ticket accepted 2; wrong report kind accepted 6; exhaustion
omitted 3; phase inferred from actual resolution 3; ticket reset/reuse 1;
epoch read after timestamp 11; odd/crossed rejection removed 4. The first
phase-at-request trial exposed a missing assertion; the final timer suite
checks that an ignoring host remains RELEASED and rejects that copy.

## Images

All four rdcuxhci.sys images built against these core working files.
Existing warning lines are retained, not claimed fixed.

| Image | Bytes | Warning lines |
|---|---:|---:|
| x86 release | 569517 | 270 |
| x86 QEMU | 667197 | 272 |
| amd64 release | 626176 | 0 |
| amd64 QEMU | 1215488 | 12 |

## Pair handoff and remaining work

Core `af5d73f7` was committed first. Windows advanced core.commit to that
commit and was committed as `c65d33a1`. The readings above describe the
step 3 files that became that pair.

No design deviation was found. Step 4 remains: internal role/open and
connected interval, explicit NONE and retirement, final lifecycle/access
inventory and final lifecycle inventory. Guest readings are deferred by the
maintainers to the split regression set. No guest reading or final
lifecycle conversion is claimed here.
