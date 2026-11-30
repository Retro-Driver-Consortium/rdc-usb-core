# Record 0079 step 1: portable Bulk-Only inputs

This records the first pair, under the lane decision in
record 0079 section 5. No existing Windows protocol helper or observer
body moves in this step. The helper moves follow their callers.

## Changes

The contract is 0.28: RdcuSvcDevRequestsIdle, the portable SleepClass and
Values entries, and the flagged 80-byte BOT snapshot appended after Usbd
in RDCU_XHCI_XFER. No observer consumes the snapshot yet and no caller sets
its flag in this step. The adapter resolves the public controller handle;
xhci_botctl.c publishes resolved values and the portable sleep mask under
the controller lock. The new state is BotSleepMask. The record's section 5
carries the lane decision. No list row is removed: two part entries are
added, RdcuXhciBotSleepClass and RdcuXhciBotValues. The off definitions and
all Windows helper bodies remain.

## Readings

- Full test-usb.ps1 run: 280 legs, 140 with MSVC 6 and 140 with Open Watcom,
  every leg exit 0. botctl: 65 release checks and 73 QEMU checks with each
  compiler; adapter: 1517 checks with each; fake host: 2621 with each.
- build-usb.ps1: all four kits passed. First link: 162 unresolved names,
  104 host names, 0 outside the contract; second: 33, 0, 0; third: 50, 0,
  0, respectively, in every kit.
- Range comparison: 15 sources, 419 ranges, 1787 edits, 0 failures;
  the two new-file destinations compare with 0 differences too.
- Rule check: 202 files, 0 violations. The existing stdarg.h pending note
  remains. Fragment validation: 27 fragments of 9 shared lists pass.
- Final text check: 783 files, ASCII with CRLF endings.
- MSVC altered copies of botctl: zeroed enabled (14 failures), zeroed
  keep mask (17), zeroed sleep class (6), omitted publication holds (2),
  and publication after unlock (3). All five fail; baseline 65 checks,
  0 failures. The unlock hook observes values before another holder could
  change them; an absent unlock also fails the suite.

## Fragment visibility and final-source checks

The lane directed the same two read_json substitutions used by record
0078: run reads the gathered plan, and range_destinations reads gathered
range maps. No other comparator change is made. This resolves the earlier
2 unlisted-file differences without changing a range or exception.

- Whole-file comparison: 107 files, 403156 code tokens, 88 permitted
  regions (81 adaptations), 50 range destinations, 0 differences.
- Range comparison repeated: 15 sources, 419 ranges, 1787 edits,
  0 failures; both botctl destinations compare with 0 differences.
- build-usb.ps1 repeated: all four kits pass; unresolved/host/outside
  counts are 162/104/0, 33/0/0 and 50/0/0 for the three links in each kit.
- Full test-usb.ps1 -Rebuild repeated: 280 legs, 140 with MSVC 6 and
  140 with Open Watcom, all exit 0, 0 failed legs.
- Final text check repeated: 783 files, ASCII with CRLF endings.
- Rule check repeated: 202 files, 0 violations; the existing stdarg.h
  pending note remains. Fragments: 27 across 9 shared lists pass.
- The comparator self-test cannot complete: creation of its nested src
  directory returns WinError 5 with TEMP and TMP set to the lane scratch
  directory. The real-source comparison above completes successfully.

No function or source range moves in this correction; no part row is
removed, and the contract stays 0.28. Steps 2 to 5 have not started.

No guest, emulator or real-device reading was made. Windows readings are
in that repository's docs/testing/bulk-only-machine-step1.md.
