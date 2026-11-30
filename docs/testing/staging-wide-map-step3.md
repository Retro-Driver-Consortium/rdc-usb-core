# Staging and the wide map, record 0081 step 3

The core's serialized deferred entry serves pending staging work before
its completion pass. A pending request coalesces with another pending
request. A request made during a pass owes another pass. The test
flavour's parked deferred pass keeps its obligation through the hold
continuation. The staging drain closes admission, cancels the retry
under the staging lock and asks for a pass if transfers are waiting.
It joins pending, running and held passes, retry timers and transfer
owners before closing the staging gate.

Windows uses its existing serialized deferred gate and keeps delivery
open through the drain. Its separate staging DPC, queued routine count
and hold discharge callback are gone. Window mapping and the staging
lock remain host services. Contract 0.30 required no change in this pair.

## Host tests

The staging open and copy suites, including the test-flavour staging
open suite, passed with MSVC 6.0 and Open Watcom 2. The fake compares the
old DPC's insertion count with the pending pass after a duplicate kick
and a host insertion refusal. It services a kick made during a real
copy, checks that unmap precedes publication outside the locks and
exercises cancellation on both sides of publication. The drain tests
join a running pass and separate copy or publication owners, and pump a
queued waiter after cancelling retry. The test-flavour suite discharges
all six hold points during drain, including a held deferred pass with
its own later kick and a hold whose timer refuses the arm.

The real logical timer suite ran 2226 checks per compiler, including
the retry cancel before claim and after claim. The adapter suite ran
1635 checks per compiler, including the call from RdcuCtlDeferred into
staging. Both suites and the DMA retention suite passed on both compilers.
Across the full run, 294 of 296 legs passed. Both test_xadapt_bot legs
failed to link, as in step 2, with duplicate main and undefined RdcuTestMain.

Eight altered copies run with MSVC 6.0 each failed the targeted tests.

| Alteration | Failures |
|---|---:|
| Drop a kick during copy | 2 |
| Ask twice for one pending pass | 1 |
| Lose the running obligation | 2 |
| Ignore pending work during stop | 2 |
| Omit the retry cancellation | 2 |
| Omit the drain's kick | 2 |
| End the drain without pumping | 6 |
| Discharge the deferred hold before its continuation | 1 |

## Build and comparison checks

| Check | Result |
|---|---|
| Core range comparison | 19 sources, 517 ranges, 1913 edits, zero failures |
| Core whole-file comparison | 107 files, 403156 tokens, 88 regions, zero differences |
| Core build | NT4, Windows 2000, WDK 7.1 and Open Watcom linked the complete xHCI image against 54 contract services, zero names outside the contract |
| Core rules and part lists | 208 source files, 422 part entries, 715 state rows |
| Windows arrival | 160 files, 579228 tokens, 1538 permitted regions in 79 files, 144 line rules and 283 moved ranges, zero differences |
| Windows arrival hashes | 308 rows across 15 manifests |
| Windows imports | 12 binaries within their lists in each flavour |
| Windows surface | 352 release names and 446 test-flavour names on both architectures, zero unlisted. The amd64 inventory used a second build with native objects. |
| Windows state | 6015 accesses, 1329 distinct fields by record kind, zero outside the part |
| Windows IRQL | 1158 functions in 34 files, zero gaps |
| Fragments | Core 46 fragments of 13 lists. Windows 61 fragments of 12 lists. |
| Text | Core 843 files and 16 self-test cases. Windows 1707 files. |

| Standard WDM build | Bytes | Warning lines |
|---|---:|---:|
| x86 release | 574861 | 270 |
| x86 test flavour | 672717 | 272 |
| amd64 release | 629248 | 0 |
| amd64 test flavour | 1220608 | 12 |

The Windows builds used the core's step 3 working tree over pin 7d0d2f8f.
The paired Windows commit pins the core after the core commit exists.

The Windows settings check reported the three findings present in step 2.
The allow rows for RdcUsbUasFastReset and RdcUsbUasNoAtaPassThrough are
stale, and the check found no match for RdcUsbPrinterResetOnCancel.
No guest ran for this pair. Guest readings are part of the final split
regression.
