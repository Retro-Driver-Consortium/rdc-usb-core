# 0101. Keep XDomain local property generations increasing

Status: Agreed under the overnight rule (maintainers' standing decision).

The choice of allocator was taken under the overnight rule
(maintainers). The optional boot clock was also taken under the
overnight rule (maintainers' standing decision).

## 1. Observation and cause

The X28.3v1 XP-to-Alpine usb4-emu baseline (dx28d report) sent the
same local UUID, `44332211 88776655 ccbbaa99 00ffeedd` in wire DW
order, through three firmware CM starts. The near
`baseline-debugcon.log` has `cm.xdp.begin=01010001` at 89, 418
and 764, with the first two records ended and their CM stopped
before the next start. The connection announcements and responses
are in `baseline-trace.log` at 79/107, 124/152 and 169/197.

In `tbt_icm.c`, a direct connected event goes through
`tbtIcmXdApply` to `tbtIcmXdBegin` for a new record. A same-place
announcement for an existing remote keeps the record. The
unannounced-request adoption path can also call `tbtIcmXdBegin`,
with an initial root-only block. All three observed records followed
announcements. The software CM likewise calls `TbtXdpPeerInit`
from `tbtU4XdBegin` for a new port peer, with the local UUID kept
by the CM. Restarting discovery on an existing peer through
`TbtXdpPeerStart` does not initialize it again.

Before the image table was added, `TbtXdpPeerInit` cleared the peer
and set its generation to
`NowMs ^ 0x5A5A0000`. On this Windows ICM path `tbtIcmXdNow`
uses the host's clock. The Windows WDM CM's `CmThrAccessors`
binds `cmNowMs` in `rdcu_cm_thr.c`, which accumulates ticks
against the NHI's own clock origin. `CmNhiAddDevice` zeroes the
per-NHI clock and start count. All three starts logged
`cm.start=00000001` at 2, 331 and 677. Inverting the seed yields
samples of 140, 140 and 125 ms at the three initializations.
The two equal generations came from different peer creations
with equal samples. The third sample is lower. These low samples
are unchanged by XOR apart from the fixed high bits. The trace
identifies new CM starts. It does not establish whether Windows
unloaded the driver image at either stop.

The three initial blocks are root-only with networking not yet
wanted. `tbtBuildLocal` builds the bytes and length and leaves the
generation alone. A Properties Read Request returns the peer's
stored generation unchanged. On the third record, `cm.net.open`
and `cm.net.wanted` at 805 and 806 lead through
`tbtIcmXdOffer` to `TbtXdpPeerSetNetWanted`. That increments
`0x5a5a007d` to `0x5a5a007e` and rebuilds with the network
directory. The response at offset 0 and the continuation at offset
45 (trace lines 233 and 243) both carry `0x5a5a007e`.

### X28.3v2

In the XP firmware CM emulator reading, `baseline-trace.log:107`,
`:152`, `:197` and `:229` carry generations `0x5a5a009c`,
`0x5a5a008c`, `0x5a5a008d` and `0x5a5a008e` from the same
XP UUID to the same Alpine peer. Line 239 repeats the last
generation for a continuation. The report (`dx28g-report.txt`)
records that Alpine did not create the network service `0-1.0`.
The backward step indicates the image table did not retain its
entry or floor between the first and second replies.

Windows source line numbers below refer to the CM checkout that
includes the shared x86 and amd64 atomic exchange.

The v2 `baseline-debugcon.log` has `cm.start=00000001` at 2,
330 and 674, `cm.stop=00000002` at 324 and 669, and
`cm.xdp.begin=01010001` at 89, 416 and 761. Windows
`src/wdm/cm/rdcu_cm_nhi.c:4592-4593` logs the per-NHI start
count and `:4785` logs the stop. `cm.driver-ready` at 73, 401
and 746 reports a successful firmware CM bind and readiness
(`rdcu_cm_nhi.c:4410-4419`). The markers show CM and XDomain
restarts, with the start count reset. The log has no image load
or unload marker to distinguish a reload from another reset of
the table. Log line numbers count LF-delimited records.

The firmware CM's `tbtIcmXdNow` forwards to `tbtIcmXdNowMs`
(`src/usb4/tbt_icm.c:3012`, `:2737`), which reads
`Host->NowMs`. On Windows, `src/wdm/cm/rdcu_cm_thr.c:652-670`
accumulates `KeQueryTickCount` deltas in the NHI, clamping large
gaps. `:712` binds it and `:728-730` takes the starting tick
sample. `rdcu_cm_nhi.c:283` clears the AddDevice extension,
including the accumulated time. A replacement NHI therefore starts
near zero. XOR with the fixed seed can also send an increasing
clock backwards when a bit set in the constant flips on.

The software CM's `tbtU4XdNow` reads `tbtU4XdMs`
(`src/usb4/tbt_u4cm.c:14268`, `:14032`), a per-CM millisecond
accumulator from successive `TbtClockUs` readings. The first
reading sets the accumulator to zero. `TbtClockUs`
(`src/usb4/tbt_ring.c:176-182`) uses the host's microsecond clock
when supplied, otherwise `Host->NowMs * 1000`. Windows binds
`cmClockUs` at `src/wdm/cm/rdcu_cm_thr.c:724`, which returns
the low tick count times the tick period in microseconds
(`:682-689`). The software CM uses differences between those
readings, so its XDomain clock still starts at zero.

## 2. Protocol and interoperation

USB4 Inter-Domain Service Specification 2.0, section 2.5 (Figure
2-5), requires the response generation to increment on every local
block modification and recommends a fresh pseudo-random value on
discovery-state reset. Section 3.2 requires one generation across
the fragments of a read, with a changed generation causing a
restart. Section 3.3 requires incrementing for a changed block.
The local copy is identified by the Inter-Domain Service row in
xHCI98's `docs/references/README.md`. Keep generations increasing
under the same UUID across peer rebuilds and use boot time to
advance the seed across image restarts within a boot.

No local copy of Linux 6.18.52's `drivers/thunderbolt/xdomain.c`
was found. In the stable source, `tb_xdomain_get_properties`
discards the received block when remote properties exist and the
incoming generation is less than or equal to the cached generation.
On the sending side `update_property_block` refreshes the per-peer
local block from the global generation when it advances. Thus the
first root-only `0x5a5a008c` can stay cached through the two lower
generations, leaving `thunderbolt_net` with no service to probe.

[Linux receive cache](https://github.com/gregkh/linux/blob/v6.18.52/drivers/thunderbolt/xdomain.c#L1343)
and [local block publication](https://github.com/gregkh/linux/blob/v6.18.52/drivers/thunderbolt/xdomain.c#L611).

xHCI98: same gap. Its `src/cm/tbt_xdp.c:1190` uses the
per-peer XOR seed and `:2102` increments only that peer's
generation. `docs/issues/28-tbnet-windows11-login-and-replug.md:104`
covers a missing firmware XDomain event on replug. No issue in
`docs/issues` records a fix for generation retention.

## 3. Allocation

Use a driver-image static table with eight local UUID entries. On
init take the greater of the clock seed and the next recorded value
for that UUID. On a property change allocate above both the peer's
current value and the UUID entry. A new allocation records its
generation before building the block. Both root-only and network
blocks use this allocator. Rebuilding on init always gets a fresh
generation, even if the content is identical. Requests and
fragments of a peer's unchanged block retain its generation.

Replace entries in insertion order once full. Keep the maximum
generation of replaced entries as a floor for table misses, so a
returning UUID advances even after eviction. Fresh UUIDs also use
this floor once eviction begins. Resident UUIDs advance
independently. Serialize allocations across connection-manager
threads with the existing host atomic exchange service. Hold the
flag only for the table lookup and update, with no callbacks or
other locks in that region. Single-threaded host suites exercise
the allocation logic directly.

The Windows WDM CM supplies the atomic exchange as a leaf spin
lock on x86 and amd64 (`src/wdm/cm/rdcu_cm_hp.c:113-128`).
The XDomain allocator calls it on the CM thread with no lock held.

The generation is an unsigned 32-bit wire field. The image table
covers CM and peer stop/start cycles, including returning UUIDs
after eviction. A fresh image begins with an empty table. Its seed
is `0x5A5A0000UL + (clock >> 4)`, where `clock` is the optional
boot-relative millisecond clock or, if absent, the existing peer
clock. Firmware and software CM pass through the boot clock when
their host supplies one. The clock is only sampled for allocation
on peer creation. Deadlines keep their existing clocks.

The addition preserves clock order in 16 ms units up to input
wrap. Across an image restart the new seed must exceed the last
generation published by the previous image, including any extra
increments beyond its clock seed. Each 16 ms adds one to the seed.
A burst of changes before image unload can leave the old generation
ahead of the new seed if the image restarts before the clock catches up.
The boot clock wraps after 2^32 ms, about 49.7 days. Its seed then
returns to the base, and a loaded image's table still supplies its
floor. Across input wrap, OS reboot, or image restart without
the boot clock, a peer with a surviving cache may have a higher
generation. A peer may also retain a higher generation sent by an
older build using the XOR seed. The allocator's own 32-bit
generation eventually wraps as well.

The Tier A adapter's `tbtNowMs` reads `RdcuSvcClockMs`
(`src/usb4/rdcutbt.c:361-364`). The contract at
`src/include/rdcuhost.h:1012-1022` specifies elapsed-time
properties and leaves the origin open. For example, the Windows
CM image's x86 service reads its log clock, initialized in
DriverEntry (`src/wdm/cm/rdcu_cm_hp.c:158-161`,
`rdcu_cm_log.c:79-98`); its amd64 PCI hot-plug stub returns zero
(`rdcu_cm_hp.c:200-203`). Tier A leaves `BootMs` NULL.
The fake hosts and standalone peer fixtures also leave it NULL
through positional initialization, zeroing or copying the fake
host, except the boot-clock regression fixtures. No hostlib
initializer fills these tables. Both fields are trailing in private
CM tables under `src/usb4`. The public contract and its version are unchanged.

## 4. Verification

Read the block through the request/response path. Replay clock
samples 0x8c and 0x7d for the same UUID and enable networking after
the lower sample. Check response order, the unchanged generation
on repeat reads and between fragments, and the parsed network
directory. Check generation continuity after an identical rebuild,
after withdrawing the service, across two independent UUIDs, and
across table replacement including a returning evicted UUID.
For the image restart case, clear the image table between builds
for the same UUID. Reset the elapsed clock while advancing the boot
clock across a boundary where XOR would decrease. Check the
published generations and compare with the former XOR seed from
the elapsed clock alone. With the boot clock absent, verify that
the elapsed clock still supplies the seed. Exercise the boot clock
through both CM callers and check that Tier A leaves it absent.
Run the host suites with both compilers and check that ignoring
the boot clock or using XOR with it fails the restart case.

Before the boot clock change, the focused image-table run on MSVC
6.0 and Open Watcom 2 produced the same output on each compiler:

```text
XDomain generation sequence: 5a5a008c 5a5a008d 5a5a008e 5a5a008f
test_tbt_xdp: 448 checks, 0 failures
```

With only `tbt_xdp.c` reverted in the scratch copy, both compilers
reproduced the original wire sequence. Excerpts:

```text
XDomain generation sequence: 5a5a008c 5a5a008c 5a5a007d 5a5a007e
FAIL test_tbt_xdp.c:661: lower clock on re-init advances the local generation
FAIL test_tbt_xdp.c:663: network generation supersedes the cached root
test_tbt_xdp: 448 checks, 8 failures
```

The fixed and reverted runs exited 0 and 1, respectively, with zero
build warnings. The source fix was restored in the scratch copy.
See the [host reading](../testing/xdomain-local-generation-monotonic.md).

The follow-up guest proof requires a Windows CM image whose
`CmThrAccessors` supplies `BootMs`. Rerun X28.3v2 on Alpine with
that image and record the generations after restart, creation
of `0-1.0`, and a successful networking login.
