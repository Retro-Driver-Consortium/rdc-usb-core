# Record 0076 step 1 fixes

These host-only readings start from the committed step 2 pair: core
`1651ebbc` and Windows `941ac2a3`, with Windows core.commit at that core.
No guest or real-controller reading was made for this pair.

## Settings order and ownership

The premature input push in hcdSettleDelivery is removed. Its delivery
choice, raw/found counters and fine-timer diagnostic mirrors now use the
locally normalized cached values. hcdConnect and the early hcdStartBody
mode test use PollInput.EffectiveMode. hcdLogDelivery normalizes the cache
for its notes, including a refusal before the core has started. None of
these paths depends on an unchecked early push or a preceding start's
PollValues. The only Windows push is in HcdCtlStartSettings after reset,
before poll opening, with the valid cache and no live start. Its lock
statement names the controller-then-poll acquisition.

No function or pinned source range moves in this pair. The core input's
comment is already above the start's own comment after step 2; the
redundant context comment is removed and the flagged lines are wrapped.
The off-provider test seeds non-default settings before start and checks
that the absent push replaces them. Invalid and busy input tests also
hold TmrSwitch and TmrDesired unchanged.

The unrelated Windows arrival reasons now identify the four-byte binary
settings change `414151bb` and the IRQL/lock statement change `0eca0462`.
The step 1 and step 2 test records name their actual committed pairs.
The regenerated lists identify working files based on the step 2 pair.
Contract 0.26 remains the single minor for all of record 0076, so its
version comment continues to describe the complete record.

## Checks

| Check | Observed result |
|---|---|
| Core hcd range comparison | 46 destinations compared, 0 failures |
| Core strip comparison | 107 files, 403156 code tokens, 88 permitted regions, 0 differences; 50 range-made files delegated to their range checks |
| Core build-usb.ps1 | nt4, w2k, wdk71 and ow compile and link columns pass, including the contract-only xHCI image |
| Full test-usb.ps1 -Rebuild | 139 legs per compiler, MSVC 6 and Open Watcom, 278 successful legs, 0 failed legs |
| Adapter suite within that run | 1544 checks per compiler, 0 failures |
| Tick policy suite within that run | 69 checks per compiler, 0 failures |
| Poller suite within that run | All cases pass on both compilers |
| Altered off provider with the absent input push removed, MSVC 6 | Exit 1, 3 failures; both seeded stale-state checks fail |
| Core rules | 202 files, no OS dependency or cross-controller access; existing stdarg.h pending allowance unchanged |
| Windows arrival | 160 files, 586933 code tokens, 1468 permitted regions in 79 files, 143 line rules, 0 differences |
| Windows move inventory | 16 sources, 3 whole-file moves, 237 moved ranges; 12 field-move entries, 239 fields, 1379 sites |
| Windows build-wdm.ps1 | Four xHCI images built, x86/amd64 and release/QEMU |
| Imports | 12 binaries in each flavour within their lists, no new static x86 resolution or lookup import |
| Settings | 194 settings pass |
| IRQL and locks | 33 files, 1196 functions, 0 gaps |
| State inventory | 6328 accesses, 4867 reads, 1461 writes, 1401 distinct kind/field pairs |
| Surface inventory | 51 driver and 68 core objects per x86 build; 397 names in release, 488 in QEMU, 0 unlisted |
| Part-list regeneration and compare | 463 entries, 788 state rows; exact inventory match |
| Fragments | Core 19 fragments of 9 lists; Windows 25 fragments of 10 lists; each gathers |

The inventory removes only PollValues.ActiveMs, ActiveRead, Found, IdleMs,
IdleRead and ModeRead from the state list. PollValues.Mode remains read by
the host, and every entry row remains. Windows field-move counts for
hcd_ctl.c become 50 for the counter group and 11 for the poll group.

| rdcuxhci.sys | Bytes | Warning lines |
|---|---:|---:|
| x86 release | 569229 | 270 |
| x86 QEMU | 666845 | 272 |
| amd64 release | 625664 | 0 |
| amd64 QEMU | 1214976 | 12 |

The state and surface checks use the ordinary temporary-directory mode
wrapper needed by this environment's self-test folders. Their tracked
implementations are unchanged. Final text checks cover both trees.

## Remaining work

There is no design deviation in this fix pair. Record 0076 steps 3 and 4
remain: ticketed reports and observer ownership, then internal poll role
and connected-interval ownership and the specified final QEMU readings.
