# XDomain local property generation

Design record [0101](../design/0101-xdomain-local-generation-monotonic.md).
Windows build-host readings with MSVC 6.0 and Open Watcom 2.

`test_tbt_xdp` requests the local property block, reassembles and
parses the responses, and checks the generation and network
directory. It covers an unchanged retransmission, identical
and changed peer rebuilds, a lower clock reading, network enable
and withdrawal, two independent UUIDs, and table replacement
with both retained and evicted UUIDs.

The focused runs used `powershell -NoProfile -File scripts/test-usb.ps1 -Rebuild`
in a scratch copy with the runner's suite list narrowed to
`test_tbt_xdp`. After the passing run, only `src/usb4/tbt_xdp.c`
was changed to its contents at base `16101467`. The source was
restored after the mutation run.

## Image table before the boot clock change

```text
XDomain generation sequence: 5a5a008c 5a5a008d 5a5a008e 5a5a008f
test_tbt_xdp: 448 checks, 0 failures
msvc6 test_tbt_xdp: exit 0, 0 build warnings
ow test_tbt_xdp: exit 0, 0 build warnings
```

## Original source with the image-table regression cases

```text
FAIL test_tbt_xdp.c:652: identical re-init advances the local generation
XDomain generation sequence: 5a5a008c 5a5a008c 5a5a007d 5a5a007e
FAIL test_tbt_xdp.c:661: lower clock on re-init advances the local generation
FAIL test_tbt_xdp.c:663: network generation supersedes the cached root
test_tbt_xdp: 448 checks, 8 failures
msvc6 test_tbt_xdp: exit 1, 0 build warnings
ow test_tbt_xdp: exit 1, 0 build warnings
```

The other failures cover a different block on re-init, advancement
of the second UUID, both recently inserted UUIDs, and the return
of an evicted UUID.

## Image-table integration checks

The full `powershell -NoProfile -File scripts/test-usb.ps1` run
with `RDCU_REBUILD=1` exited 0. MSVC 6.0 and Open Watcom 2
each passed all 159 suites with zero build warnings.

`powershell -NoProfile -File scripts/build-usb.ps1` exited 0.
The core compiled and its link checks passed with the NT 4 DDK,
Windows 2000 DDK, WDK 7.1 and Open Watcom 2, with zero warnings.

The text, roadmap check, strict roadmap lint, suite coverage,
source rules and arrival hash checks exited 0.

The X28.3v1 Alpine guest baseline remains to be read with the fixed
XP image.

## Image restart with the boot clock

The host test clears the image table between two initializations
with the same local UUID. It resets the elapsed clock and advances
the boot clock across the boundary at 0x200000 ms. The first image
publishes a network block before the simulated restart. The second
image's root block must have a generation above that network block.
Without a boot clock, the two initializations use the elapsed clock
and produce `0x5a5a0009` and `0x5a5a0008` after the table resets.

The firmware and software CM tests supply the boot clock through
`TBT_HOST` and check the resulting peer generation. The Tier A
adapter's field check exercises the absent callback.

Both MSVC 6.0 and Open Watcom 2 reported:

```text
XDomain generation sequence: 5a5a0008 5a5a0009 5a5a000a 5a5a000b
XDomain image restart: 5a5bfffd -> 5a5c0008 (old seed 5a5a009c -> 5a5a008c)
test_tbt_xdp: 494 checks, 0 failures
```

Each compiler also built the same suite against two separate
scratch copies of `src/usb4/tbt_xdp.c`. With clock selection
changed to always use `NowMs`, the restart went backwards from
`5a5a000a` to `5a5a0008` (3 failures). With only addition
changed to XOR, the restart went backwards from `5a5bfffd` to
`5a580008` (2 failures). Both mutations failed the strict
advancement assertion and exited 1 on each compiler. The fixed
runs exited 0. All six focused builds had zero warnings.
Each compiler passed all 159 suites in `scripts/test-usb.ps1`
with zero build warnings. The rerun rebuilt the four changed
suites after adding the caller and fallback coverage. The text,
roadmap and strict lint, kit fallback, arrival hash, source
rules, suite coverage and version checks exited 0.

The X28.3v2 guest proof with a Windows CM that supplies the boot
clock remains pending.
