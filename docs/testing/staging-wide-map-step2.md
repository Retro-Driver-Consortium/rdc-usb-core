# Staging and the wide map, record 0081 step 2

Windows reads the staging settings on the first settings pass and provides
the number of windows it actually allocated. The core reapplies that input
after reset, opens the staging pool and withdraws wide promotion. The
Windows mapping probe, direct and detached copy diagnostics and Bulk-Only
window remain on the host. The core releases staging and the wide pool
before Windows accounts for kept buffers and frees its mapping resources.
The staging DPC remains the executor for this pair.

The full QemuStageFault word reaches the core in the test flavour. Bit 20
still selects the late invalidation drain and bit 21 still selects the
gap between reporting and claiming. The Windows caller retains the
relations report, gap trace and drain in that order. No guest ran in
this pair.

The Windows start maps the core's RDCU_E_NOMEM to
STATUS_INSUFFICIENT_RESOURCES. This keeps the existing staging refusal
status and also reports that status for controller-block allocation
failure, which previously returned STATUS_UNSUCCESSFUL.

## Host tests

MSVC 6.0 and Open Watcom 2 each passed these cases.

| Suite | Observed on each compiler |
|---|---|
| test_xhci_stagecontract, release | 52 checks, zero failures |
| test_xhci_stagecontract, test flavour | 62 checks, zero failures |
| test_xhci_adapt | 1635 checks, zero failures. Capacity refusal, release, controller-block refusal and restart with saved options were exercised through RdcuCtlStart. |
| test_xhci_wideopen | 2304 opens and 10 closes, zero failures. One pool freed, eight kept. A second close accounted for each detached pool once. |
| test_xhci_ctl, test_xhci_stageopen, test_xhci_stagecopy, test_xhci_ctltimers and test_xhci_dmakeep | Zero failures |

Across the full run, 292 of 294 legs passed. Both test_xadapt_bot legs
failed to link, as in step 1. Their entry point duplicates main and leaves
RdcuTestMain undefined.

Six altered copies of the test-flavour staging unit failed the boundary
suite. Accepting a short Size caused 2 failures, accepting an invalid
Found word 2, configuring an active lifetime 4, omitting reapplication
1, ignoring bit 21 in the gap predicate 1, and omitting the kept total
from the snapshot 2. Counting each retained wide pool twice caused 40
failures in the wide pool suite. These copies were built with MSVC 6.0.

## Build and comparison checks

| Check | Result |
|---|---|
| Core range comparison | 19 sources, 514 ranges, 1905 edits, zero failures |
| Core whole-file comparison | 107 files, 403156 tokens, 88 regions, zero differences |
| Core build | NT4, Windows 2000, WDK 7.1 and Open Watcom linked the complete xHCI image against 54 contract services, with zero names outside the contract |
| Core rules and part lists | 208 source files, 422 part entries and 715 state rows |
| Windows arrival | 160 files, 579444 tokens, 1539 permitted regions in 79 files, 144 line rules and 280 moved ranges, zero differences |
| Windows arrival hashes | 308 rows across 15 manifests |
| Windows build | All four rdcuxhci.sys images built with the warning counts shown below |
| Windows imports | 12 binaries within their lists in each flavour |
| Windows surface | 353 release names and 447 test-flavour names on both architectures, zero unlisted. The amd64 inventory used a second build with native objects. |
| Windows state | 6024 accesses, 1331 distinct fields by record kind, zero outside the part |
| Windows IRQL | 1162 functions in 34 files, zero gaps |
| Fragments | Core 46 fragments of 13 shared lists. Windows 61 fragments of 12 shared lists. |
| Text | Core 842 files and 16 self-test cases. Windows 1707 files. |

| rdcuxhci.sys | Bytes | Warning lines |
|---|---:|---:|
| x86 release | 574829 | 270 |
| x86 test flavour | 672653 | 272 |
| amd64 release | 629248 | 0 |
| amd64 test flavour | 1220608 | 12 |

The Windows settings check reported the three findings present at step 1:
stale allow rows for RdcUsbUasFastReset and RdcUsbUasNoAtaPassThrough, and
the unmatched RdcUsbPrinterResetOnCancel setting.
