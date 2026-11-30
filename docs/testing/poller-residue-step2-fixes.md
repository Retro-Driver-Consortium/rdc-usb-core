# Record 0076, step 2 fixes: preserve the first bar boundary

This pair follows committed step 3, core `af5d73f7` and Windows
`c65d33a1`. No new source range moves, part-list row removals or contract
change are needed. Contract remains 0.26.

## Findings answered

RdcuXhciTickBar now calls XhciTickBarLocked under the controller lock.
The first bar advances the generation and clears Active; a repeated bar
keeps that generation. testTickInput requires generation + 1 after both
calls, replacing the former incorrect + 2 assertion. This also shares
the guarded operation used by core suspend.

The step 2 handoff already names core `1651ebbc` followed by Windows
`941ac2a3`; step 1 fixes corrected it. The stray context comment above
RdcuXhciPollInput is already absent. Neither needs another code edit.
The step 3 handoff now names its actual committed pair as well.

HCD_TMR.Switch is retained as a diagnostic echo, not a policy input.
Its sole reader is hcdLogDelivery, before RdcuCtlStart and the post-reset
HcdCtlStartSettings push. Reading Counters.TmrSwitch there could log the
previous start's settings. The echo comes from the current cached raw
read and found flag. HcdTmrCreate and the apply worker use TickRead's
Enabled and WantUs; they do not use this echo. Removing it can accompany
the later diagnostic reader boundary without changing this move's log.

The required core build-usb reading is included below. No guest reading
is made: the maintainers defer guests to the split regression set.

## Checks

| Check | Observed result |
|---|---|
| Core ranges | 16 sources, 453 ranges, 1804 edits; 0 failures, 0 destination differences |
| Core strip comparison | 107 files, 403156 tokens, 88 regions (81 adaptations); 0 differences; 50 range files delegated |
| Core build-usb | nt4, w2k, wdk71, ow pass; each contract xHCI link has 51 unresolved contract services, 0 interim names, 0 outside contract |
| Full core host tests | 139 suites per compiler, 278 passing legs, 0 failures; adapter 1547 and timer 99 checks per compiler |
| Core rules | 202 files, 0 faults; existing stdarg.h pending allowance retained |
| Windows arrival | 160 files, 586706 tokens, 1476 regions in 79 files, 143 line rules; 0 differences; 16 sources, 3 whole moves, 244 moved ranges |
| Windows build-wdm | All four xHCI images built against the core working files; exit 0 |
| Windows imports | Release and QEMU each 12 binaries within their lists |
| Windows settings | 194 settings pass with explicit core path; 2 not-arrived names, 31 data-name sites |
| Windows IRQL | 33 files, 1194 functions, 0 tag or lock gaps |
| Fragments | Core 19 of 9 lists; Windows 25 of 10; both gather |
| Text | Core 775 files, 16 checker self-test cases; Windows 1575 files; ASCII and CRLF pass |

| rdcuxhci.sys | Bytes | Warning lines |
|---|---:|---:|
| x86 release | 569517 | 270 |
| x86 QEMU | 667165 | 272 |
| amd64 release | 626176 | 0 |
| amd64 QEMU | 1215488 | 12 |

The initial host-test invocation passed a comma-separated compiler string
to a child shell and was refused by parameter validation. The complete
successful run invoked test-usb.ps1 with an array in the current shell.
The settings check is repeated with this worktree explicitly selected.
Existing build warnings are reported, not claimed fixed.

## Pair handoff

Core `b626564f` was committed first, followed by Windows `5f30e40d`,
whose core.commit pins that core commit. Step 4 was the remaining move.
There is no design deviation in this fix pair.
