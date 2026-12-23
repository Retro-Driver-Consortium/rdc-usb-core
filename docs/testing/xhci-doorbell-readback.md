# xHCI settings and endpoint doorbell read-back

[Design record 0121](../design/0121-xhci-packet-aligned-link-crossing-and-doorbell-readback.md), release 2 task 4.18, settings and endpoint doorbell read-back.

## Host fixtures

The adapter start fixture used absent, invalid, off, on and out-of-range
settings. It also passed a ten-entry version 5 table, an eleven-entry
version 6 table and a twelve-entry array declared as version 5. It checked
the latched settings and the start notes for disabled options. The shared
controller start fixture checked that version 5 retained both defaults.

The removal-latch fixture used the production doorbell helper on a modelled
BAR. It observed one read of the written register under the controller lock,
after the endpoint write and before poll promotion. It observed no read
for a command doorbell, disabled read-back, an out-of-range slot or a write
withheld by the removal latch. Both the normal and QEMU-flavour host fixtures
passed on MSVC 6.0 and Open Watcom 2. These were host executable runs.

The doorbell mutation suite ran the unchanged fixture and then compiled
five altered copies of the helper. On both compilers the fixture rejected
the missing read-back, a read on slot 0, a repeated read, an ignored setting,
and a read moved after poll promotion. Each failed its expected assertion
with zero build warnings, and its build output was removed after judging.

All 119 xHCI host suites selected through scripts/test-usb.ps1 passed on
both compilers with zero build warnings.

The targeted shared, fake-host and controller suites also passed on both
compilers. Contract compile checks passed with MSVC 6.0, WDK 7.1, Open
Watcom 2 and the Windows 2000 DDK. The NT 4.0 DDK was unavailable.

The text, core rules, roadmap lists, suite coverage and arrival hash checks
passed. The placement work and the controller reading belong to the rest
of task 4.18 and to 4.18-R.
