# Record 0076: connected interval and timer comment fixes

This pair completes the contract restatement required by record 0076,
section 2.4, and clarifies two timer comments. It follows core 6e2dac07
and Windows d5a3c846. The lane commits the core first, then advances the
Windows core pin and commits the Windows half.

## Changes

The RdcuSvcDeliveryPolled comment now scopes the disconnect permission:
xHCI requires an explicit NONE/disconnect or close sequence; the other
cores keep their permission. The xHCI part states connection before a
LINE or MESSAGE start, NONE even after automatic polling, disconnect only
after return and interrupt drain, connection before re-entry, and the
connection retained through automatic retirement/containment until that
explicit sequence or close. Close follows disconnect/drain and clears the
connection fact. IrqSync remains the actual exclusion service.

The TickBar comment states that a repeated bar preserves the first
boundary advance. Windows HCD_TMR.WantUs is documented as a publication
mirror with no reader yet; its worker reads RdcuXhciTickRead. This keeps
the asynchronous publication without implying a second policy owner.
The Windows header's arrival hash is refreshed in its existing fragment.

No function body or source range moves in this pair: zero moved lines,
zero part-list rows removed. Contract 0.26 and its existing version line
already name this record and connected interval; neither changes. No new
host service or behavior is introduced, so no new test is needed. The
existing real-glue host suites are rebuilt below. Both supplied findings
and the repeated-bar comment nit are answered. No design deviation.

## Readings

The core build uses all four kits: nt4, w2k, wdk71 and ow. The test run
rebuilds all suites on both MSVC6 and Open Watcom. Windows builds all four
x86/amd64 release/QEMU images against the changed core working files.
These readings precede the lane's commits; they do not claim to build a
future pin. Guest readings are skipped by the owner's instruction and
remain with the final split regression set.

| Check | Reading |
|---|---|
| Core build-usb.ps1 | 443 successful unit compiles across four kits, 98 warning lines in the unit table; 12 link checks pass, zero names outside the contract |
| Core hcd-ranges comparison | 17 sources, 456 ranges, 1805 edits, zero failures; 46 destinations with zero differences |
| Core strip_compare.py (default src-xhci98 plan) | 107 files, 403156 code tokens, 88 permitted regions (81 adaptations), zero differences; 50 range files left to ranges.py |
| Core check-rules.py | 202 files, zero prohibited dependencies; existing pending stdarg.h allowance reported |
| Windows arrival comparison | 160 files, 586744 code tokens, 1499 permitted regions in 79 files, 143 line rules, zero differences; 17 sources, 3 whole moves, 245 ranges, 239 fields at 1380 sites in 20 files |
| Windows build-wdm.ps1 | Four xHCI images and all invoked auxiliary builds pass |
| Windows check-imports.ps1 | 13 release and 13 QEMU binaries within unchanged lists (including existing EHCI images, not rebuilt in this pair) |
| Windows check-irql.py | 33 files, 1194 functions, zero missing IRQL or lock statements and zero gaps |
| Windows check-settings.ps1 | Exit 1, the same two stale not-arrived exemptions recorded by integration: RdcUsbUasFastReset and RdcUsbUasNoAtaPassThrough; unchanged by this pair |
| Fragment checks | 34 core and 36 Windows fragments of 11 shared lists each gather |

The four rdcuxhci.sys images retain the integration sizes and warning-line
counts: x86 release 572893 bytes / 270, x86 QEMU 670541 / 272, amd64
release 626688 / 0, amd64 QEMU 1216512 / 12. Existing warnings remain.
The first Windows comparison found only the header's stale hash after its
comment edit; the comparison above is the successful rerun after refresh.

Text checks pass: 800 core files (16 self-test cases), 1627 Windows files,
all ASCII with CRLF. Both git diff --check runs pass. The known settings
failure is reported as a failure, not a passing check or a design deviation.

The full rebuilt test-usb.ps1 run completes successfully: 139 suites on
MSVC6 and 139 on Open Watcom, zero build failures and zero nonzero test
exits. Their build-warning line counts are 3 and 172. Each compiler runs
test_xhci_tickctl (99 checks, zero failures), test_xhci_adapt (1551 checks,
zero failures), and test_xhci_poller (all cases pass).

## Pair handoff

The requested messages are c0076-steprfix-core.msg and
c0076-steprfix-win.msg in the lane's scratch area. No commit is attempted:
the owner instructed this job to stop for the lane to commit each pair.
Windows core pins still name the parent core 6e2dac07; the lane must
advance them to this pair's core commit before committing Windows. Steps
1 through 4 and integration were already committed; no new move step
remains. The final split guest regression readings remain separate.
