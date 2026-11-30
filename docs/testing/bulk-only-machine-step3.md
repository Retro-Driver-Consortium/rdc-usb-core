# Record 0079 step 3: Bulk-Only keep flags and latch

XhciBotFlags and XhciBotLatch in src/xhci/xhci_botctl.c replace the
Windows bodies and the two definitions in xhci_adapt_off.c. Both enumctl
callers now pass the core controller. The original pinned hcd_bot.c
ranges are 460-478 and 480-502: 42 lines in two ranges. The header declares
the internal entries with deferred/work context, no lock held on entry,
controller lock taken and no wait. The private port bitmap test uses the
core controller; the Windows helper remains for Reopen until step 4.
The Windows sleep-mask decision body is deleted; the resolved values and
sleep-class inputs already published in step 1 are the only inputs.

Flags reads the mask, enable and machine under the controller lock.
Latch holds that lock across shape, keepability, core device-idle,
RdcuSvcDevRequestsIdle and port-cycle/re-presentation checks, and across
latch, keeping and capacity publication. The existing core device-idle
check includes adapter outstanding and waiting work; gated nodes remain
outstanding. Failed checks leave an unlatched device unlatched.
The contract stays at 0.28; no new entry or host-name row is needed.

Regeneration with xhci-part-lists.py from the paired native x86 surfaces
and state inventory removes XhciBotKeepable from list (b). List (c) loses
five rows: HCD_USB_DEVICE Bot.Cap, Bot.LastUnknown, Bot.State,
BotRecorded.LastLbaLo and BotShape. Other BOT rows still have Windows
users, including the internal medium check and Reopen. Only these BOT
removals are taken from regeneration; unrelated rows and annotations stay.

## Checks

- ranges.py: 16 sources, 434 ranges, 1795 edits, zero failures;
  every destination compares with zero differences. strip_compare.py:
  107 files, 403156 code tokens, 88 permitted regions, zero differences;
  50 range-built files left to ranges.py.
- check-rules.py: 202 source files, zero violations, both part lists
  held to their definitions; the existing stdarg.h pending allowance stays.
- Final targeted test-usb.ps1 suites with MSVC 6 and Open Watcom:
  24 legs, zero failed legs. The selected suites are test_xhci_botctl,
  test_xhci_botctl_qemu, test_xadapt_bot, test_xhci_adapt,
  test_xhci_enumctl, test_xhci_ep0ctl, test_x98_speedroot,
  test_x98_enumport, test_xadapt_pipes, test_xhci_cfgctl,
  test_xhci_retryctl and test_bot. The scratch runner selects these from
  the repository runner's unchanged definitions and build/run machinery.
  Botctl has 123 release and 131 QEMU checks; xadapt_bot 513,
  xhci_adapt 1517 and xadapt_pipes 541, each compiler with zero failures.
  The initial broad run exposed stale test boundary names; those stubs
  and the adapter's old off-body assertions are updated in this step.
- Nine MSVC altered botctl copies fail: omitted shape (2 failures),
  keepability (2), core idle (2), host idle (3), port cycle (2),
  re-presentation (2), capacity copy (2), capacity after unlock (2),
  and sleep-mask test (8). Baseline: 123 checks, zero failures.
  The unlock hook changes live capacity at the first unlock and requires
  the recorded capacity to be complete already. Adapter cases exercise
  real outstanding, waiting and gated work against the real idle check.
- build-usb.ps1: NT4, Windows 2000, WDK 7.1 amd64 and Open Watcom
  compilation and complete contract-image link checks pass. The partial
  link failed on RdcuXhciDevHandle and stale HcdBotFlags/HcdBotLatch
  host-name rows; step 5 reconciles that list and repeats the build.
- Fragment validation: 27 fragments of nine shared lists gather.
  Final text validation: 786 ASCII/CRLF files, 16 self-test cases.

The paired Windows record holds its arrival, image, import, settings,
IRQL and state/surface checks. Its comparison has zero differences.
No unresolved design deviation remains. The optional core manifest
refresh self-test encountered a restricted file replacement; no changed
core destination has a whole-file manifest row to refresh, and both
required core source comparisons pass. Windows refreshes its two changed
manifest rows and its required arrival comparison passes.

The lane commits this pair and updates Windows' pin after the core commit.
No guest reading was made, under the owner's split regression instruction.
Steps 4 and 5 remain: internal transfer/medium check, Restore/Reopen/Retired,
completion bridge removal, then the final list and integration pass.
