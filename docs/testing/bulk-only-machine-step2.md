# Record 0079 step 2: Bulk-Only observers

Admission, completion and slow-event decisions now belong to xhci_botctl.c.
The pinned xHCI98 hcd_bot.c ranges are 165-179 (pipe), 187-248 (shape),
250-265 (admission), 267-353 (completion) and 355-434 (slow events):
260 original lines in five moved ranges. The adapter observes accepted
transfers before their callbacks, including adapter-owned refusals and
cancellations. Base carriers keep snapshots in the adapter node; flagged
part carriers use their appended storage. Promotion does not admit again.
Windows retains bounded byte capture, normalized outcomes, the temporary
End callback bridge and all four slow-queue dispatch boundaries.

The contract remains 0.28. The part adds AdmitOutside, End and SlowEnd;
SleepClass and Values remain. No off-unit definition moves in this step.
The entry list loses XhciBotClassRequest, XhciBotClearHalt, XhciBotComplete,
XhciBotInit, XhciBotOther, XhciBotSelected and XhciBotSubmit after their
last Windows use. The state list loses only BotConfigured. The generated
inventory also repairs the existing missing Hc.IoSpaceLength read row
from the unchanged message-interrupt host. Other BOT state and parser
entries remain because Windows still uses them. The lists' BOT changes
were selected from xhci-part-lists.py's regenerated rows, preserving
unrelated rows and existing annotations.

## Checks

- ranges.py: 0 failures; all five pinned ranges compare. strip_compare.py:
  107 files, 403156 code tokens, 88 permitted regions, 0 differences;
  50 range-built files left to their range comparison.
- check-rules.py: 202 source files, 0 violations; the existing stdarg.h
  pending allowance remains. Fragment validation: 27 fragments of nine
  shared lists. Text validation: 785 ASCII/CRLF files, 16 checker self-test cases.
- test-usb.ps1 -Rebuild, MSVC 6 and Open Watcom: 282 passing legs, no
  failed legs. botctl release has 85 checks and QEMU 93, adapter regression
  1517, pipe regression 541, each compiler with zero failures. The full
  run's new adapter suite had 463 checks; after adding bridge, work-pass
  and promotion cases, that suite alone was rebuilt with both compilers:
  491 checks each, zero failures. The protocol, configuration and retry
  suites pass in the full run too.
- Eight MSVC altered botctl copies fail: duplicate end (1 failure), omitted
  latch invalidation (1), omitted admission (6), omitted select (2), omitted
  port reset (1), omitted clear halt (1), omitted completion (5), and stale
  stream shape (1). Baseline: 85 checks, zero failures.
- Two MSVC altered adapter copies fail: completion bytes read after unmap
  (1 failure) and only successful completions observed (3). Baseline:
  491 checks, zero failures. The window fake poisons its storage on unmap.
- build-usb.ps1: NT4, Windows 2000, WDK 7.1 amd64 and Open Watcom compile
  and link checks pass, zero names outside the contract. No new interim
  host name is required. The Windows four-image build and import, state
  and surface evidence are in its matching testing record.

The Windows arrival wrapper now reads the core's map with the core root,
including its fragments. Its added regression cases verify the gathered
source inventory and moved line set. Its comparison accounts for 16
sources and 232 moved ranges, rather than omitting this step's fragment.
No guest reading was made; the owner defers those to the split regression
set. Steps 3 to 5 remain: Flags/Latch, internal transfer and medium checks,
Restore/Reopen/Retired and the final list and integration pass.

Final source checks repeat build-usb.ps1 successfully on all four kits.
The final source comparison still reports zero range failures; no off-unit
definition or host-name row is removed. No unresolved design deviation remains.

The remaining step 1 context wording is clarified: the idle observation
never waits, never retakes the controller lock, never takes another
contract lock and never calls into the core. The resolved input entries
never wait and take the controller lock to publish. These final comment
clarifications change no compiled token. The earlier comparison issue is
resolved and both final comparisons pass; the Windows record accounts
for the remaining pin explanation, build and inventory findings.
