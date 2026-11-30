# Record 0076: integration after the dev merges

This is a build-host reading of the merged pair, core b4ddf9c9 and Windows
6ce8acfc, with the integration changes below. It reads the working files;
no guest or hardware reading, commit or merge is claimed. The design is
`docs/design/0076-poller-residue-and-finer-timer.md` in rdc-usb-core.

## Consistency and integration changes

Both worktrees began clean, with no unmerged entries. Contract 0.26 already
belongs to record 0076; no renumbering was needed. Both Windows core pins
name the core HEAD b4ddf9c93ffd09f9a2d64b2832423b1de68c9f97.

The initial core build compiled every unit but rejected eight obsolete
names in scripts/rules/xhci-host-names.txt: HcdCtlPollOpen,
HcdPollLineConnected, HcdTmrActiveLocked, HcdTmrBoundaryLocked,
HcdTmrGrantLocked, HcdTmrObsEpoch, HcdTmrObserveLocked and HcdTmrSignalLocked.
Their logic is already core-owned under record 0076. Removing those rows
makes the full build pass.

Windows had two fragments supplying src/wdm/rdcu_hcd_msi86.c's manifest row.
The integration removes the older row from split211-w0076 and refreshes
the surviving winold-msi row's hash to the merged file. No source change
was needed. Direct SHA-256 verification with fragments gathered reads
235 rows in six core manifests and 308 rows in fifteen Windows manifests,
with zero stale hashes.

Windows already contains the sibling move-map fix in arrival.py and its
self-test case: Moves reads hcd-ranges.json with the core root, including
its fragments. That implementation is retained. Its self-test passes.

## Environment and readings

The commands dot-source E:/rdc-usb-scratch/split211/env.ps1; TEMP and TMP
are E:/rdc-usb-scratch/split211/tmp. Both Windows builds use -CoreDir
E:/rdc-usb-wt/split211-c0076. Defaults select all kits and flavours;
test-usb.ps1 uses -Rebuild and both msvc6 and ow.

| Check | Reading |
|---|---|
| Core build-usb.ps1 | 443 unit compiles across nt4, w2k, wdk71 and ow pass (111 rows; types_ntkit is not applicable to ow); 98 compiler warning lines in the unit table; all 12 link checks pass, zero names outside the contract |
| Core hcd-ranges.json | 46 destinations compared, zero differences or failures |
| Core strip_compare.py, src-xhci98.json | 107 files, 403156 code tokens, 88 permitted regions (81 adaptations), zero differences; 50 range destinations left to ranges.py |
| Core strip_compare.py, tests-xhci98.json | 60 files, 718644 code tokens, 273 script lines, 27 permitted regions (25 adaptations), zero differences; 49 range destinations left to ranges.py |
| Core check-rules.py | 202 files under src, no prohibited dependency; existing pending stdarg.h allowance reported |
| Core gather-fragments.py check | 34 fragments of 11 shared lists gather |
| Windows arrival.py check --core CORE | 160 files, 586744 tokens, 1499 permitted regions in 79 files, 143 line rules, zero differences; 17 sources, 3 whole moves, 245 ranges; 239 moved fields at 1380 sites in 20 files |
| Windows build-wdm.ps1 | All four xHCI images and the invoked helper, connection-manager, networking, firewall and mark builds pass |
| Windows build-ehci.ps1 | Both x86 flavours pass: release 230093 bytes, QEMU 231821 bytes; zero compiler or linker warnings |
| Windows check-imports.ps1 | 13 release and 13 QEMU binaries within unchanged lists |
| Windows check-settings.ps1 | Fails only the two stale not-arrived exemptions RdcUsbUasFastReset and RdcUsbUasNoAtaPassThrough; left unchanged as instructed; checker, exemptions and installer source match dev |
| Windows check-irql.py | 33 files, 1194 functions, zero missing IRQL tags, lock statements or gaps |
| Windows gather-fragments.py check | 36 fragments of 11 shared lists gather |

The xHCI images' byte sizes and compiler/linker warning-line counts are:

| Architecture and flavour | Bytes | Warning lines |
|---|---:|---:|
| x86 release | 572893 | 270 |
| x86 QEMU | 670541 | 272 |
| amd64 release | 626688 | 0 |
| amd64 QEMU | 1216512 | 12 |

Existing warnings are reported, not claimed fixed. The core link checks
intentionally leave host services unresolved: per kit, 155 names (96
interim host names), 33 contract services, and 51 xHCI-image contract
services, respectively; none is outside its allowed list.

The optional refresh-arrival-sha.ps1 -Check cannot reach its hash check:
its temporary File.Replace self-test is denied access. The direct gathered
hash verification above is separate evidence, not a passing result for
that helper. Python temporary-directory self-tests initially hit the
sandbox's private-directory ACL issue. Repeating them with exclusive
fixture directories created with ordinary inherited permissions passes;
no tracked checker or assertion was changed.

## Completed host tests and part inventories

The full rebuilt test-usb.ps1 run passes 139 suites with MSVC6 and 139
with Open Watcom, zero build failures and zero nonzero test exits.
MSVC6 reports three build-warning lines; Open Watcom reports 172.

Fresh check-state.py output reads 33 files, 6302 accesses (4848 reads,
1454 writes) and 1393 distinct kind/field pairs. Its 788 core/device/pipe/
transfer rows match the existing part list, including read/write modes.
The two x86 object inventories each read 55 host and 64 core objects;
release takes 370 names and QEMU 462; their union after contract exclusions
matches all 461 part entries exactly. Neither part list needs regeneration.
Both amd64 inventories are unreadable to check-surface.py because the
ordinary WDK build uses /GL; their builds and imports pass, but no amd64
object-surface reading is claimed.

Final check-text.ps1 reads 799 core files (16 self-test cases) and 1626
Windows files, all ASCII with CRLF endings. Final fragment checks still
read 34 core fragments and 36 Windows fragments, each of 11 shared lists.
Both git diff --check runs pass. The additional rdcuqual.json source
comparison passes 37 files, 95375 code tokens and 531 script lines, with
zero permitted regions and zero differences.

The optional helper failure and the known settings failure above remain
explicitly reported; neither is treated as a passing check.
