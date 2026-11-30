# Retry burst, record 0078 step 1

Host-only readings. No guest or controller reading was made.

The contract is 0.27: ClockUnits and RetryFacts, their controller-lock
whitelist, and the Setup and StatusLocked handle entries. The handle
entries forward to the existing host bodies while the burst remains there.
The resume entries wait for step 4, as the lane decision states in the
record. No arrived function or evidence field moves in this step, and no
part list row is removed. The off providers retain the disabled behavior.

The retryburst unit and header are in the core build and range plans. The
Windows build links the unit and its two service providers. Compile fakes
provide controlled retry facts and time. test_xhci_retryburst holds the
handle, host, setup arguments and all status outputs over the forwarding
seam: 2 checks, 0 failures on each compiler.

| Check | Reading |
|---|---|
| test-usb, MSVC 6.0 and Open Watcom 2 | 139 legs each, 278 total, exit 0, no failing leg; test_xhci_adapt included |
| Contract compile matrix | 22 compiles, all passed |
| Core range comparison | 15 sources, 419 ranges, 1787 edits, 0 failures |
| Core source arrival comparison | 107 files, 403156 code tokens, 88 permitted regions, 0 differences |
| Arrived test comparison | 60 files, 718726 code tokens, 273 script lines, 28 permitted regions, 0 differences |
| Rule check | 202 source files, no violation; the existing stdarg allowance remains |
| Fragments | 22 fragments of 11 shared lists, all gather |

The source comparator's plan and range-map reads now gather fragments,
as its other shared-list reads do; otherwise the written-new burst files
were incorrectly reported as unlisted. The source and test comparisons
above use the gathered plans.

The manifest refresh self-test could not replace its temporary files:
access was denied. The changed arrived test's hash was refreshed directly
into this lane's manifest fragment. This is a check-environment limitation,
not a passing self-test reading. The comparator self-test likewise could
not create its temporary source subdirectory, including when temporary
storage was placed under scratch. No guest claim follows from these runs.
