# xHCI Normal TD packet alignment

Record 0121, Release 2 task 4.18. Host fixtures and compile checks.

## Placement and retirement

`test_xhci_packetalign` checks the planner's placement order, temporary ring
pressure, and publication on the ordinary transfer ring. The sweep covers
all 63 distances to the Link, 1 through 31 input TRBs, and eight length,
cycle and TD Size combinations. A prefix already on a burst boundary uses
the existing TRB boundary. A split inside the TRB uses one extra slot.
The sweep checks the burst boundary at every
chained Link, data length and residue, IN short-packet reporting, tail IOC,
cycle and Chain bits, and reclaiming leading pads on retirement. Separate
cases check the 511-TRB stream cap, a 512-byte High Speed bulk boundary,
and a 16 KiB SuperSpeed bulk boundary (1024-byte packets, MaxBurst 15).
A prefix already on the boundary needs no split. A split that would
exceed the data cap or the TRB scratch uses pads past the Link. Dedicated
short-packet events on both halves of a split check the reported Actual
length and TD Size in packet-count and legacy KiB forms.

The stop and cancel fixtures check Stopped events on leading pads, including
the interior pad of the head TD during suspend, and a saved dequeue on a
pad. They check cancel and halted-group completion at a surviving
transfer's first pad, DCS and stream ID, and the Link Chain bit both
after a pad and after rewriting a cancelled crossing.

The direct and staged fixtures check the page and slab caps and non-final
chunks ending on MaxPacketSize multiples. With PacketAlign enabled and
SuperSpeed MaxBurst 15, the staged fixture admits a 4096-byte chunk from a
stream page reserve when the slab pool has no room. The direct, wide, BOT,
and hub interrupt fixtures check the settings and endpoint fields passed to
the Normal builder. Enumeration uses the Control builder for its EP0
traffic. Both MSVC 6.0 and Open Watcom 2 passed the placement fixture with
1,558,170 checks per compiler.

Both compilers rejected all 26 placement alterations at their expected
assertions with zero build warnings. The altered copies cover burst
crossing and split TD Size, cap and ring room, staging slab and direct
page limits, the stream page reserve, setting-off placement, stall
completion, stop and suspend on pads, Link Chain, and cancel dequeue
index, cycle and stream ID. Both compilers also rejected the five doorbell
read-back alterations. The altered build outputs were removed after judging.

## Settings: three values on listed and unlisted controllers

`test_xhci_adapt` starts the adapter once per case and reads the latched
`PacketAlign` and `DoorbellReadback` and the log's off notes. Value 0 is off on
a listed controller and on an unlisted one (1b21:1142). Value 1 is on for
1912:0014 and 1912:0015 and off for the unlisted one, for 1033:0014 and for
1912:0016. Value 2 is on for the listed and the unlisted controller. An absent
entry is on for both listed controllers and off for the unlisted one. An
invalid entry, a found value of 3 or 0xFFFFFFFF, a version 5 table, an
eleven-entry table and a version 5 table with twelve entries all read as the
default 1. Each setting is checked apart from the other, and the start's own
`Id` is unlisted (1b21:1142) when the created identity is listed and 1912:0014
when it is not, so only the created identity is judged. A found value above 2
is logged once per setting with its value, also when only one setting is above
2, and no other case logs it. One controller started six times with different
values judges each start afresh, and logs a value above 2 at each of the last
two starts, once per setting. An altered copy that logs it once per image fails
that sequence, and an altered copy that keeps the earlier start's packet
alignment rule for the same controller fails it. `test_ctlcommon` checks that
the shared layer keeps the values 2, 0 and 1, and the default for a value above
2 and for an invalid entry.

Sixteen altered copies in `tests/test-xhci-packetalign-mutations.py` cover
a lost table row, value 1 on every controller, value 2 judged as 1 (on
listed controllers only), a match on device alone or vendor alone, the start's
identity judged in place of the created one for each setting, a default of
2 for each setting, a value above 2 kept, an invalid entry read, an absent
entry read as off, the shared layer keeping a value above 2, and the
log of a value above 2 removed, the rule kept from the start before, and
the log of a value above 2 given once only. Both compilers rejected all
sixteen at their expected assertions with zero
build warnings, and both passed the two fixtures and the other suites that
build the adapter or the shared start (`test_xadapt_bot`,
`test_xhci_isoevent`, `test_xhci_isomap`, the UHCI, OHCI and EHCI contract
suites, `test_ctdev`) with the placement, promote, wide, staging, BOT, hub
and doorbell suites.

Before this change only the adapter's settings case assumed that the
default turned both rules on for any controller; it was rewritten for the
listed controllers. No other fixture reached by these runs depended on it:
the engine fixtures set `PacketAlign` and `DoorbellReadback` directly. The
QEMU harness's controller (`qemu-xhci`) is not listed, so a harness reading
of either rule needs the value 2.

## Stream ring budget

The wide stream ring keeps 1024 TRBs and uses 16 KiB. Its usable capacity
is 1022, so the 511-TRB TD cap keeps worst-case padding within the ring
(2 x 511 - 1 = 1021). The 31-stream block takes 512 KiB, or 528 KiB
(132 pages) with the overfetch ring. This restores the original allocation
and DMA estimate. The wide pool reserves one shared SG slice beside its
TRB scratch only when packet alignment is on. With alignment off, the
allocation uses the legacy size. A split promoted IN request on a
1024-TRB stream ring keeps one TD in flight. An IN stream on the smaller
fallback ring still pipelines two TDs.
The adapter withdraws promotion at start with `XhciXferWideWithdraw` and
no host calls `XhciXferWideFinish`, so both fixes are dormant today, with
coverage from host fixtures only and no guest reading expected.

The host fixtures confirmed that the fallback IN stream submitted two TDs
before either retired. On the 1024-TRB ring, a stall or cancellation with
one IN TD in flight finalized the request with its status and committed byte
count. Neither case submitted a second TD.

The fixture planned, built, placed and retired a 2 MiB request at every
byte offset within a 4 KiB page. All offsets took two TDs and preserved
the complete byte count. The first TD ended on a packet boundary within
a burst. The planner applies burst alignment only at a Link crossed
inside a TD. The disabled fixture placed all 513 data TRBs in one TD
on the same 1024-TRB ring.

## Counterexample and remaining verification

The exact hypothetical scatter/gather list in section 3.1 of record 0121
has no valid placement or legal first chunk at the specified enqueue
position. Its first 31 runs carry 496 bytes. Reaching the first packet
boundary at 512 bytes requires part of run 32, so that chunk exceeds the
31-TRB cap.
Wrapping all 32 runs needs 63 slots, and the ring has 62 usable slots.
The fixture checks the impossible verdict. The normal host contract supplies
a page list or one contiguous device-address range. The direct chunk fixture
checks a request spanning 32 pages, which does have a legal chunk boundary.

The xHCI and connection-manager host runs include 141 distinct suites
per compiler, including `test_tbt_park` and `test_pcihp` with local NASM.

The contract compile fixture passed MSVC 6.0, WDK 7.1, Open Watcom 2, and the
Windows 2000 DDK. The core contract image linked on Windows 2000 DDK,
WDK 7.1, and Open Watcom 2 with zero unresolved names outside the contract.
The NT 4.0 DDK was unavailable. The separate rdc-usb-windows and rdc-usb-dos
images and the controller reading in task 4.18-R remain outstanding.
