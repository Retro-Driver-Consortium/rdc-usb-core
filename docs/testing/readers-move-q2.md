# Record 0082: the readers' pair Q2

Host-only working-tree readings based at core `4d79edd6` and Windows
`a9bf7564`. No guest, emulator or real-controller reading was made. The
owner defers those readings to the combined split regression. Q1 is already
committed; this record covers Q2 alone. Q3 and Q4 remain.

## Ownership and reset order

`HcdQuirkMsiAvoidRun` in `src/xhci/xhci_quirkctl.c` owns normalization,
fresh PCI identity validation, fallback to the supplied identity, avoidance,
mode 3 override, mode 4 refusal and filter-strip accounting. Its in/out
`XHCI_QUIRK_ID_READ` is call-owned. Windows retains raw settings reads,
the sole persistent identity cache, filter caches and connection plumbing.
It refreshes its caches immediately after the portable entry returns.

`HcdCountersStartBegin` in the new `src/xhci/xhci_counters.c` zeros the
counter block and sets the three version sentinels before settlement counts.
Windows retains image-wide start numbering and address diagnostics. The
unit is registered with the core build, Windows sources and the host runner.
Q3 will add the mirror to this unit.

The first `XhciCtlStartReset` invalidates AttemptPrepared, MsiAvoidDecided
and the diagnostic identity. Immediately before the adapter's second reset,
it captures the final live nine MSI-avoid words only for a prepared, decided
attempt. The reset restores defaults, then the adapter restores those nine
words and the diagnostic identity and consumes the markers. Counters remain
outside Hc and are neither captured nor restored. An unprepared off start
initializes counters once after reset; it sets no MSI raw value and restores
no old attempt. Failed attempts retain their observations until the next
first reset. Windows Keep/PutBack, their calls, declarations and nine-word
host array are deleted. HcdCtlStartSettings keeps its signature and does
neither reset nor restore. The common start reader now takes core alone.

Pinned xHCI98 source at `044021d0178de83f8c6b0818bc3aa1ecc10cc2f5`:
`src/hcd_quirk.c` 171-222 (52 lines) and `src/hcd_log.c` 624-634
(11 lines) move into the two core units. The map partitions their former
host ranges and records exact portable replacements. Existing reset/header
edits change in place; new ranges/edits and the counters header adaptation
are in this branch's fragments. No whole-file arrival is claimed.

Contract 0.26 is unchanged from Q1. There is no new host service or host-name
row. The regenerated part lists have 459 entries and 788 state rows.
Entries remove XhciQuirkMsiAvoidDecide and XhciQuirkOutcome and add
HcdQuirkMsiAvoidRun and HcdCountersStartBegin. State removes the eight
Hc.Quirk paths Matched, MsiRefused, Norm, On, Outcome, Overridden, Raw and
Why; Mode remains read-only. Generic Quirk, shutdown and door readers stay.
The list headers name the working-tree bases, not uncommitted results.

## Readings

| Check | Observed result |
|---|---|
| Pinned hcd-ranges comparison | 15 sources, 424 ranges, 1794 edits; all 45 destinations compared, 0 failures |
| Whole-file stripped comparison | 107 files, 403168 code tokens, 89 regions (82 adaptations), 0 differences; 49 range-made files left to range checks |
| Broad runner attempt, both compilers | 278 legs attempted, 277 passed; one quirk test fixture failed to compile while its new cases were being corrected; final focused replacement below passed |
| Final focused runner, MSVC 6.0 and Open Watcom | 8 legs passed: quirkctl 611 checks, readers 371, adapt 1540, ctl 0 failures, each compiler |
| build-usb.ps1 | nt4, w2k, wdk71 and ow passed, including four whole-xHCI image links; no core host name unresolved or outside the contract |
| Text and fragments | ASCII/CRLF pass; 31 fragments of 9 shared lists gather |
| Independently hashed gathered manifests | 6 manifests, 235 rows, 0 stale hashes |
| Rule check | 201 files under src, 0 violations; the existing stdarg exception remains pending |
| Windows arrival comparison | 160 files, 586617 code tokens, 1430 regions in 79 files, 143 line rules, 0 differences; 230 moved ranges |
| Windows native object surface | 51 host and 68 core objects per flavour; 392 release and 484 qemu names, both architectures; 0 outside the allowed surface |
| Windows state check | 33 files, 6290 accesses (4850 read, 1440 write), 1392 distinct pairs, 0 outside the part |

The quirk suite exercises every interrupt mode with NONE/DWORD/OTHER raw
inputs, zero/all-ones and failed PCI identity reads, supplied identity
fallback, fresh changed identity and raw setting, ID_KEPT versus ID_UNREAD,
mode 3 override, mode 4 avoidance, filter-strip accounting and unlocked PCI.
Q1's revision/mismatch/stream vectors remain. The readers suite checks all
367 counter words, every sentinel, the prepared marker and adjacent state.
The adapter checks all nine final live words, prepared counters surviving,
unprepared counters reset, undecided/old attempts ignored, private identity
restored and markers consumed. The controller suite checks that its first
reset clears all attempt facts.

Eight altered copies built and ran with MSVC 6.0 against the 609-check quirk
vectors and adapter vectors: kept reason lost (1 failure), filter strips lost
(9), forced message not overridden (3), stale attempt restored (1), counters
reset late (2), final refusal lost (1), Why lost (1), marker not consumed (3).
Every copy failed. The subsequent two failed-PCI-read checks bring the final
quirk suite to 611; those copies were not rerun against the added checks.

Temporary-directory self-tests use TEMP/TMP in the scratch directory and
inherit parent directory permissions, as in Q1. No assertion is changed.
The optional core hash-refresh script's own file-replacement self-tests
could not run through sandbox access denial even with the scratch temporary
folder. The changed counters header hash was written in the branch's arrival
fragment and all gathered manifest hashes checked independently as above.
No passing refresh-script self-test is claimed. State self-tests passed 139 access, 20 list, 6 part-list and 1 header case;
the four surface self-tests passed. The Windows half's record holds its
image sizes, warning counts and remaining checks.

## Handoff

The source trees remain at the named base commits with Q2 changes pending.
Windows core.commit still identifies the core Q1 commit; the build explicitly
warned about and used the changed core. After the core Q2 commit, the lane
must pin that exact commit before committing Windows Q2. No committed Q2 pin
or guest reading is claimed. Q3 and Q4 are not started.
