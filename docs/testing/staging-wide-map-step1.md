# Record 0081 step 1 - Staging map permission and observation

`RdcuXhciStageWindowPermit` takes the staging lock around the test build's
failure budget. `RdcuXhciStageMapObserved` counts a successful temporary
mapping and resets the retry period under the same lock. The pinned
xHCI98 intervals are `src/hcd_stage.c` lines 521-527 and 556-559. The
Windows Xbuf service reserves and releases the slots and reports the
mapping route. This pair uses contract 0.29 on the merged 0.28 base. Bounce and direct addresses bypass the budget. The Windows
start still opens the pool, and the staging DPC still executes its work.
The revised order is in [record 0081](../design/0081-staging-and-the-wide-map.md#5-buildable-paired-steps).

## Host tests

The full `test-usb.ps1 -Compiler msvc6,ow -Rebuild` attempted 147 suites per
compiler. Of 294 legs, 292 passed. Both inherited `test_xadapt_bot` legs
failed to link. The suite undefines the runner's main remapping, defining
a second main alongside the test wrapper and leaving RdcuTestMain missing.

A fresh selected run through the runner on both compilers passed 10 legs.
`test_xhci_stagecontract` ran 12 release and 19 test-build checks per
compiler, `test_xhci_adapt` ran 1623 checks per compiler, and
`test_xhci_stagecopy` and `test_xhci_stageopen` reported zero failures
on both compilers. The test-build suite lets a competing reservation take
the last finite failure as the lock is acquired and checks that the next
reservation can proceed.

Six altered copies of the new core unit were built with MSVC 6.0 in the
test flavour. Each failed the suite. The failures by altered behavior
were 9 for observing a direct address, 1 for decrementing 255, 2 for
reading the budget before the lock, 1 for resetting retry on an injected
refusal, 3 for missing the retry reset, and 2 for counting a temporary
mapping twice.

## Builds and checks

| Check | Reading |
|---|---|
| Core arrival ranges | 18 sources, 487 ranges and 1888 edits, zero failures. |
| Core whole-file comparison | 107 files, 403156 code tokens and 88 permitted regions, zero differences. Another 56 files were checked as source ranges. |
| Core build | NT4, Windows 2000, WDK 7.1 and Open Watcom passed. Each complete xHCI image link had 54 unresolved contract services, zero other names. Each partial xHCI link had 151 unresolved names, 89 of them listed host names, zero outside the allowed set. |
| Core rules and lists | 208 source files; 425 part entries and 736 state rows. The regenerated inventory matches the lists' entries, fields and access modes. The state list drops StageMapInject, StageRetryMs and StageWindowMaps. Two typed entries are added. |
| Core fragments and text | 46 fragments across 13 shared lists gather. 841 ASCII/CRLF files checked, with 16 checker self-test cases. |
| Windows arrival | 160 files, 579255 code tokens, 1514 regions, 144 line rules and 269 moved ranges, zero differences. All 308 arrival hashes match. |
| Windows build | x86 release, x86 qemu, amd64 release and amd64 qemu all built. The four warning line counts were 270, 272, 0 and 12. |
| Imports | 12 binaries per flavour within their lists. The xHCI images have 76, 77, 66 and 67 imports in build order. |
| Windows surface | 52 driver and 72 core objects in each flavour. 357 names in release and 450 in qemu on each architecture, zero outside the lists. amd64 was also built with native objects for this reading. |
| Windows state and IRQL | 6010 observed accesses and 1334 distinct fields, zero outside the part. IRQL checked 1163 functions across 34 files, zero gaps. |
| Windows fragments and text | 59 fragments across 12 shared lists gather. 1705 ASCII/CRLF files checked. |
| Windows settings | Exit 1 with three inherited findings. Stale exemptions for RdcUsbUasNoAtaPassThrough and RdcUsbUasFastReset, and no reader or INF for RdcUsbPrinterResetOnCancel. |

Guest readings are reserved for the final split regression set.
