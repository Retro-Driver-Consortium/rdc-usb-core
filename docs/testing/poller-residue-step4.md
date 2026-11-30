# Record 0076, step 4: core poll role and connected interval

Host-only readings over core `b626564f` and Windows `5f30e40d`.
The available findings for steps 1 and 2 are already answered by their
committed fixes pairs. No guest or real-machine reading was made.

## The cut

HcdCtlPollOpen now takes XHCI_CORE in xhci_ctl.c and selects SERVE for
settled polled delivery, WATCH for AUTO line delivery, and no role for
message or other modes. The Windows and off-provider bodies are deleted.
Original xHCI98 src/hcd_ctl.c lines 5563-5568 (6 lines) are pinned in the
core range map. Its 5866 original lines are fully partitioned. The prior
whole-file lifecycle adaptation is retained, now anchored by those lines.

HcdPollLineConnected and its off provider are deleted. Its Windows body
was an insertion rather than original source, so no original coordinates
are invented. PollConnected is a core fact: LINE and MESSAGE start its
interval; explicit NONE ends it even after an automatic move to polling.
An owed retirement is contained before permission to disconnect; refusal
keeps the connection and returns busy. A failed quiet move retains it.
Reconnection is guaranteed before enable; close clears the fact after
the host's disconnection and drain. Retirement and containment keep their
existing controller/poll exclusion rules, with no poll lock over IrqSync.

Contract remains 0.26, introduced in step 1 for the entire record.
No mandatory host service is added. Windows still calls HcdPollGrant
from its PnP/power publication sites and HcdPollClose before interrupt
disconnection, so those rows stay. Their ordering is deliberately retained.

## Inventory

The image-wide state inventory reads 33 files: 6302 accesses, 4848 reads
and 1454 writes, 1393 distinct fields. Its 139 access, 20 list, 6 part-list
and 1 header self-test cases pass; 0 accesses are outside the part.
The part lists regenerate exactly:
461 entries, 788 state rows. Only HcdPollOpen is removed from list (b);
no state row is removed. PollValues.Mode still has message-path readers.
List (a) loses HcdCtlPollOpen and HcdPollLineConnected by deleting their
off bodies and host providers together. Core-only connection state adds
no host permission. The list generator's self-tests have 0 failures.

Surface inventories read 51 driver and 68 core objects per x86 flavour:
395 release and 486 QEMU names, 0 unlisted. The generated lists describe these working
files over their committed basis. Existing diagnostic readers stay listed.

## Checks

| Check | Observed result |
|---|---|
| Core ranges | 17 sources, 456 ranges, 1805 edits; 0 failures, 0 destination differences |
| Core strip comparison | 107 files, 403156 tokens, 88 regions (81 adaptations); 0 differences; 50 range files delegated |
| Core build-usb | nt4, w2k, wdk71 and ow pass; xHCI contract link: 51 unresolved contract services per leg, 0 interim names, 0 outside contract |
| Final focused host tests | Five suites with MSVC 6 and Open Watcom 2, 10 passing legs, 0 failures; adapter 1551 and timer 99 checks per compiler |
| Altered copies, MSVC 6 | Four rejected: message watching 2 failures, nonautomatic watching 2, retained NONE connection 3, skipped containment 1 |
| Core rules | 202 files, 0 faults; existing stdarg.h pending allowance retained |
| Windows arrival | 160 files, 586628 tokens, 1476 regions in 79 files, 143 line rules; 0 differences; 17 sources, 3 whole moves, 245 moved ranges |
| Windows build-wdm | All four xHCI images build against the core working files |
| Imports | Release and QEMU: 12 binaries each within their lists |
| Settings | 194 settings pass, 2 not-arrived names and 31 data-name sites |
| IRQL | 33 files, 1192 functions, 0 tag/lock gaps |
| Fragments | Core 19 fragments of 9 lists; Windows 25 of 10; both gather |
| Text | ASCII and CRLF pass in both trees |

The focused suites are test_xhci_ctl, test_xhci_adapt, test_xhci_tickctl,
test_xhci_poller and test_xhci_hubctl. An initial broad host run had build
failures during implementation and a temporary compiler-file failure;
the final focused runs replace those affected legs, without claiming a
clean full run. One initial altered copy exposed that the role assertions
were not called; the suite now calls them and rejects both role copies.
The core manifest-refresh helper's optional self-test was refused at its
temporary File.Replace operation by access permissions and changed no
manifest. The required comparisons pass without a stale core manifest.
The Windows refresh updates its two changed rows, and its comparison
then passes. Temporary-directory Python self-tests run with ordinary
inherited permissions; no tracked assertion or checker is weakened.

| rdcuxhci.sys | Bytes | Warning lines |
|---|---:|---:|
| x86 release | 569597 | 270 |
| x86 QEMU | 667309 | 272 |
| amd64 release | 626176 | 0 |
| amd64 QEMU | 1216000 | 12 |

Existing build warnings are reported, not claimed fixed.

## Pair handoff

Prepared for the lane to commit core first, advance Windows core.commit
to that commit, then commit Windows. The current pin is the committed
basis b626564f; these builds read the step 4 working files. No commit
refusal is claimed. The lane requested a stop after each pair.

No design deviation was found. This completes section 5's implementation
steps. The maintainers defer every guest reading to the split regression
set; the final regression readings and pair commits are not claimed here.
