# 0004 - Comparison: the USB4 and Thunderbolt connection manager core

**Status:** Agreed as to the base (maintainers); the open points below remain.

## Decided

Decided by the maintainers, and applied in this record:

- **The base of `src/usb4` is xHCI98's connection manager** (maintainers): option 4 of section 9, xHCI98's code first and WINUSB's and WINUSB 1.4's as later sources, each by design record.
- **The shared code:** WINUSB 1.4's transfer, controller-operations, completion-queue and work and deferred execution model is the common foundation of `src/common` and the contract; xHCI98's controller engine and connection manager sit behind explicit adapters (maintainers; record 0005). The connection manager keeps its own execution contract behind its adapter (section 5a).
- **Arrival order:** "Any order, core by core": each core takes its base when its comparison is agreed (maintainers).
- **16-bit:** "No, 32-bit only" (maintainers), their answer to whether a 16-bit build of the cores is required. Read as: no 16-bit build of the cores; on x86 the cores are 32-bit flat code; the amd64 WDM build (WDK 7.1) is native 64-bit code, its pointers and size types following the target, with device (DMA) addresses still 32-bit, below 4 GB; only thin front ends in the embedders are 16-bit. The reading is confirmed: "Yes, that reading" (maintainers; `docs/roadmap.md`, question 21, answered).
- **Behaviour only WINUSB or WINUSB 1.4 has that the older systems need,** PCI hot plug done by the driver among it, arrives "With the older systems' phases", not as improvements after parity (maintainers). That is rdc-usb-windows's Phase 18 need (section 1).
- **The Stor98 parts** of xHCI98's connection manager, its carried interface header `stor98cm.h` and the link-state channel (`cm_nvlink.*`, with its driver half `cm_nvlinkos.c`): "Not carried" (maintainers). `cm_noirq.*` (an NVMe function on 98 SE or ME started with no interrupt) is not one of them and stays with tier B's question.
- **The compilers a core must satisfy:** MSVC 6.0 with the Windows 2000 DDK; MSVC 6.0 with the NT 4.0 DDK ("MSVC 6.0 + NT 4.0 DDK"; whether its output loads on NT 3.1 is read in a guest first); WDK 7.1 for amd64; Open Watcom 2, the installed snapshot pinned (maintainers).
- **Embedding:** a sibling checkout by relative path now, a git submodule once this repository is pushed (maintainers; record 0006).
- **The grant** for WINUSB and WINUSB 1.4 is recorded in `docs/legal-provenance.md` as the maintainers report it; what that record leaves open is listed there.

**Scope:** which of three existing code bases the core in `src/usb4` starts from. The maintainers decided "Core by core, comparison recorded first"; this is the comparison for `src/usb4`. No code is copied into this repository by this record. Names of files, functions, constants and line ranges are cited; no function body is reproduced.

## 1. The candidates

| | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| Where | https://github.com/yeokm1/xhci98, release 3.6.0.0, commit `044021d01` | `external/WINUSB` at commit `931b07f` (version 1.2) | `external/USBNT` at commit `bf571d2` (version 1.3) |
| Licence file | `LICENSE`: `SPDX-License-Identifier: GPL-2.0-or-later` (line 20) | `LICENSE`: GNU GPL version 3 | `LICENSE`: GNU GPL version 3 |
| Thunderbolt and USB4 code | `src/cm` (the driver `xhcicm.sys`), `src/net` (USB4 networking), `src/pfw` (XHCIPFW) | `src/core/tbt.c`, `tbt.h`, `icm.c`, `nhi.c`, `pcihp.c` | `src/tbt.c`, `tbt.h`; PCI hot plug in `src/usbcore.c` |
| Targets of that code | Windows 98 SE and ME, 2000 to 10 (`docs/contributing/source-files.md`, "The Thunderbolt 3 connection manager - `src\cm\`") | DOS, Windows 3.x and 95, 98, ME through one 32-bit core (`MANUAL.md` section 4b; `src/build.sh`) | NT 3.1 to 4.0, and 2000 and XP on x86 and x64 (`README.md`, opening lines) |
| Basis on which its code would arrive | Recorded in `docs/legal-provenance.md` | The author's grant, as recorded in `docs/legal-provenance.md`, with what it leaves open | As WINUSB |

The parity rule of rdc-usb-windows binds the first use of this core: its roadmap's Phase 9 brings "xHCI98's connection manager (`xhcicm.sys`), its operating-system side here and its core in rdc-usb-core", and "No behaviour beyond xHCI98's" holds for the parity phases (rdc-usb-windows `docs/roadmap.md`, "What parity does not mean" and Phase 9). The later need is Phase 18, task 18.5: the connection manager on Windows 95 and NT 3.1 to 4.0, "as WINUSB does for PCI hot plug under DOS" where the system has no service for it.

## 2. What was read

Read in full or by every function's name and range:

- xHCI98: every file of `src/cm` and `src/net` counted and classified; the file headers of `tbt_ring.h`, `tbt_u4cm.h`, `tbt_icm.h`; the host accessor `TBT_HOST` (`tbt_ring.h` 47-80); the function list with line ranges of `tbt_u4cm.c`, `tbt_ring.c`, `tbt_icm.c`, `tbt_xdp.c`, `tbt_hw.c`, `tbt_topo.c`, `tbt_brnum.c`, `cm_netr.c`, `cm_live.c`, `cm_osc.c`, `cm_nhi.c`, `net/net_frame.c`, extracted by a script and spot-checked; the quirk table (`tbt_u4cm.c` 573-597) and the hardware table (`tbt_hw.c` 20-125, AMD rows 95-112); `docs/contributing/source-files.md` sections on `src\cm\`, `src\net\`, `src\pfw\` and the host suites; `docs/contributing/test-equipment.md`, "Machines with Thunderbolt 3"; `docs/contributing/target-standing.md` lines 76-86 and the AMD row; the status, decisions and selected task lines of `docs/contributing/roadmap-usb4.md`; `test/run-host-tests.cmd` lines 1-30 and 518-575; `src/cm/sources` header.
- WINUSB: `MANUAL.md` section 4b and "Known limitations"; `src/core/tbt.h` registers and limits; every function's range in `tbt.c`, `icm.c`, `nhi.c`, `pcihp.c`; `nhi.c` 269-286 (`tb_ctl_request`) and 386-432 (the id table and generation); `tbt.c` 130-145 and 972-1004 (`tbt_start`); `core.h` lines 1-130; `corent.c` 540-575; the poll entries of `dos/platdos.c` and `vxd/platvxd.c`; `build.sh` compiler lines; the file list of `src/tests`.
- WINUSB 1.4: `src/tbt.c` header (lines 1-43) and every function's range; `tbt.c` 693-750 (`Cfg`); `src/usbos.h` whole; the `Hp*` functions of `usbcore.c` (1594-1953) by name and service calls; `usbcore.c` 1310-1322; `README.md` 134-180, 1010-1017, 1040-1075, 1095-1125, 1170-1200; `RELEASE-1.3-STATUS.md` 92-102 and 288-300; `test/ttbt.py` docstring; `test/qemu/README.txt`; the `usb4-nhi.c` part of `test/qemu/usbnt-qemu-test.patch` by its extent only; `build/ntbuild.sh`, `build/wdmbuild.sh`, `src/SOURCES`.

Not read: the bodies of most functions (sampled only where a line range is cited below); xHCI98's design records 21, 22, 32, 34 and 35; its run records other than a search of `runs/run-46.md`; the sibling emulator project usb4-emu; xHCI98's driver half beyond file headers and call counts; WINUSB's `nvme.c`, `pci.c` and platform layers beyond the lines named; WINUSB 1.4's `nvmehp.c`, `ntos.c`, `wdm*.c`, `harness/` and the QEMU model's code. Counts of operating-system calls are by a pattern search (the NT kernel prefixes `Ke`, `Ex`, `Io`, `Mm`, `Rtl`, `Zw`, `Ob`, `Ps`, `Hal`, `DbgPrint` and the register and port macros); a call made through a pointer or under another name is not counted.

## 3. Files, line counts and the split between logic and operating-system glue

### 3.1 Totals

| | Files (`.c`, `.h`) | Lines | Of which logic free of OS calls | Of which OS glue |
|---|---|---|---|---|
| xHCI98 `src/cm` + `src/net` (top level) | 106 | 113,124 | 62,119 in 74 files (tiers A, P, B below); with `stor98cm.h` (635), 62,754 in 75 | 50,370 in 31 files |
| xHCI98 `src/net/ndis5`, `ndis6` | 9 | 4,617 | none | all (NDIS miniports) |
| xHCI98 `src/pfw` + `src/pfw/nt` | 12 | 1,986 | `pfw_scan.c`, `pfw_line.c`, `pfw_ids.c`, `pfw_ntdec.c` (`source-files.md`, XHCIPFW) | the VxD and `pfw_nt.c` |
| WINUSB Thunderbolt files | 5 | 2,907 (`tbt.c` 1,118, `tbt.h` 400, `icm.c` 278, `nhi.c` 485, `pcihp.c` 626) | all five | none in these files; the platform layers (`dos/platdos.c` 939, `vxd/platvxd.c` 1,966, `vxd/pnpusb.c` 539) serve the whole core |
| WINUSB 1.4 Thunderbolt code | 2 + part of 1 | 2,416 (`tbt.c` 2,398, `tbt.h` 18) + about 360 of `usbcore.c` (`Hp*`, 1594-1953) | all of it | none in these files; `ntos.c` (976) and `harness/os.c` (443) implement `usbos.h` for the whole driver |

### 3.2 xHCI98: the tiers of `src/cm` and `src/net`

`source-files.md` separates "`src\cm\`'s pure core" (DDK-free) from the driver half. Measured here, with the pure files split by what they are about:

| Tier | Files | Lines | OS calls counted | What it is |
|---|---|---|---|---|
| A: protocol | `tbt_regs.h`, `tbt_ring.*`, `tbt_icm.*`, `tbt_u4cm.*`, `tbt_xdp.*`, `tbt_hw.*`, `cm_netr.*`, `net/net_frame.*`, `cm_live.*`, `cm_rirq.*`, `cm_vals.*`, `cm_osc.*`, `cm_oscc.c`, `cm_dsd.*` (26) | 35,450 | 0 | Ring 0, control packets, the firmware connection manager's client, the USB4 software connection manager, XDomain and USB4NET, hardware profiles, liveness, the ring interrupt's decisions, the ACPI handover parser |
| P: PCI side of tunnels | `tbt_topo.*`, `tbt_brnum.*`, `tbt_chain.*` (6) | 7,124 | 0 | Tunnel-port sets over caller-supplied configuration accessors; the 98 SE and ME bridge numbering; chained tunnels |
| B: free of OS calls, about Windows | `cm_tagid.*`, `cm_eject.*`, `cm_ejask.h`, `cm_noirq.*`, `cm_breq.*`, `cm_irq.*`, `cm_oscp.*`, `cm_nvlink.*`, `cm_call.*`, `cm_marks.*`, `cm_ports.*`, `cm_status.*`, `cm_statb.h`, `cm_query.*`, `cm_qryb.h`, `cm_snap.*`, `cm_snapb.h`, `cm_snapf.c`, `cm_qnet.*`, `cm_qnetb.h`, `cm_qacpi.c`, `cm_qpci.c`, `cm_iso.*`, `cm_pwrr.*`, `net/net_upq.*` (42) | 19,545 | 0 | Windows 98 devnode id lists, the 9x eject transaction, Windows 2000 requirement lists and HAL interrupt rules, the WMI SMBIOS decode, the Stor98 link-state channel, the tools' answer layouts, NDIS deferral on 98 SE (`source-files.md` rows of each file) |
| Third party | `stor98cm.h` | 635 | 0 | Stor98's interface, carried byte for byte under its own notice (`source-files.md`, `stor98cm.h` row) |
| G: driver half | `cm.h`, `cm_entry.c`, `cm_nhi.c`, `cm_thr.c`, `cm_power.c`, `cm_reenum.*`, `cm_filt.c`, `cm_cfgwk.c`, `cm_cfgmg.*`, `cm_callwk.c`, `cm_ejectos.c`, `cm_nvlinkos.c`, `cm_oscnt.c`, `cm_oscos.c`, `cm_dsdos.c`, `cm_rirqos.*`, `cm_rirqnt.c`, `cm_qryos.c`, `cm_statos.c`, `cm_snapos.c`, `cm_snapn.h`, `cm_net.*`, `cm_pool.c`, `cm_reg.c`, `cm_log.c`, `net/net_cmif.*` (31) | 50,370 | 1,625 | WDM, PnP, power, CONFIGMG on 98 SE and ME, registry, pool and DMA, ACPI evaluation, the query device |

- The OS side is separated by file, not mixed into the logic: tiers A, P and B contain no counted OS call (the three matches are in comments: `cm_oscp.h` 216 and 250, `cm_pwrr.h` 49).
- Headers: 30 of the 74 files of tiers A, P and B include `../xhci_compat.h`; the rest reach it through other headers. `xhci_compat.h` includes `<ntddk.h>` (line 115) unless `XHCI_HOST_TEST` is defined, when it defines the NT type names itself (lines 25-111). In a driver build every pure file therefore sees `ntddk.h`; under rdc-usb-core's rule that include has to be replaced by a header of this repository's own. The pure files use NT type names (`ULONG`, `BOOLEAN`, `PVOID`); `NTSTATUS` or `STATUS_` appears in `tbt_topo.c` and `tbt_xdp.c` only.
- `acpiioct.h` is included by `cm_dsdos.c`, a driver-half file.
- The core's contract with its host: `TBT_HOST` (`tbt_ring.h` 65-80): `Read32`, `Write32` (BAR0), `Stall`, `Sleep`, `NowMs`, `Log`, `ClockUs` with `TickUs`, and `Cancelled`; configuration-space accessors passed to `tbt_topo.c`, `tbt_brnum.c` and `cm_qpci.c`; an action queue the driver drains (`TbtU4NextAction`, `tbt_u4cm.c` 11244-11253; `TbtIcmNextAction`, `tbt_icm.c` 861-879); and upcalls (`tbt_u4cm.h` 20-25).

### 3.3 WINUSB

- Every Thunderbolt file includes only `tbt.h`, which includes `core.h`. `core.h` includes `winapi.h`, WINUSB's own header of structures shared with its DOS drivers, VxDs and tools (its line 1), which carries INT 2Fh multiplex ids and VxD ids (lines 12-17). No operating-system header is included.
- Host services used by the Thunderbolt files, by count of call lines: `tbt.c` 33, `icm.c` 9, `nhi.c` 25, `pcihp.c` 42, among them `plat_ms` (20), `plat_udelay` (3), `plat_mmio` (1), `plat_kick` (1), `kmalloc_align` and `vphys` (`nhi.c` ring start), `pci_rd32` and `pci_wr32` (59 lines in `pcihp.c`), and the log `kprintf`. These are link-time functions declared in `core.h` (lines 64-131), not a table.
- `pcihp.c` calls the NVMe driver and the USB core directly (`nvme_probe_hot`, `nvme_remove`, `usb_hotplug_hc`, `usb_hotunplug_hc`, declared at its lines 7-10).
- The connection manager is entered from `core_poll` (`corent.c` 546-560) and from the platform entries (`dos/platdos.c` 876-890; `vxd/platvxd.c` 375-386 and 503).

### 3.4 WINUSB 1.4

- `tbt.c` includes `usbnt.h` and `tbt.h`; `usbnt.h` includes `usbos.h`, which includes `<ntddk.h>` (line 43) unless `USB_HARNESS` is defined (lines 15-41), and `<stdarg.h>` always (line 13). The same pattern as xHCI98's `xhci_compat.h`.
- `tbt.c` makes 0 counted NT calls and 71 calls of the `usbos.h` services: `OsTimeMs` 24, `OsSleepMs` 10, `OsPciRead` 9, `OsGetConfig` 9, `OsPciWrite` 4, `OsStallUs` 4, `OsDmaAlloc`/`OsDmaFree` 2 each, `OsAlloc`/`OsFree`, `OsMapMmio`/`OsUnmapMmio`, `OsEntropy`, `OsStoreGet`, `OsStoreSet` 1 or 2 each. The `Hp*` functions of `usbcore.c` call `OsPciRead` 24, `OsPciWrite` 22, `OsLock`/`OsUnlock` once each.
- `usbos.h` declares about 40 services as link-time functions, among them a persistent store for Thunderbolt device keys (`OsStoreGet`, `OsStoreSet`) and an entropy source (`OsEntropy`).

## 4. Coverage

Present, partial or absent, with where. "Absent" means not found by reading the file list, the function names and a search of the Thunderbolt files for the feature's terms.

| Feature | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| Firmware connection manager (ICM): messages, driver ready | Present: per-generation encoders for Falcon, Alpine, Titan and Maple Ridge and Ice Lake to Meteor Lake (`tbt_icm.h` 29-35); `tbtIcmCommand` `tbt_icm.c` 1297-1485, `tbtIcmBringUpEx` 2214-2255. Only Alpine Ridge's frames captured on a wire (`tbt_icm.h` 32-37) | Present: `driver_ready` `icm.c` 60-76, `icm_event` 196-225; generations FR and TR, Ice Lake on in the TR format (`nhi.c` `nhi_icm_generation` 406-422) | Present: `IcmSend` `tbt.c` 783-795, `IcmReply` 1004-1071, `DriverReady` 2047-2060, `IcmService` 2168-2262 |
| Device approval | Present, behind a policy value and a hook: `tbtIcmApprove` 1712-1766, `tbtIcmPolicy` 1800-1848, `TbtIcmSetApprovePolicy` 609-612 | Present: `approve_device` `icm.c` 98-120, `device_connected` 122-177 | Present: `IcmConnected` `tbt.c` 867-963; setting `TbtApprove` (`README.md` 1012) |
| Security levels | None and user; secure connect (keys, challenges) and boot ACL left out (`tbt_icm.h` 44-46) | None and user; secure refused with a message (`icm.c` 161-170); level names `slevel_name` 47-58 | None, user and secure: a 256-bit key kept by `OsStoreSet`, checked by HMAC-SHA-256 (`HmacSha256` `tbt.c` 420-446, `Sha256` 411-418; `README.md` 139-146) |
| USB4 software connection manager: router enumeration | Present: `tbtU4HostRouter` `tbt_u4cm.c` 2780-2976, `tbtU4Router` 4095-4274, `tbtU4Enumerate` 2592-2617, DROM `tbtU4ReadDrom` 1297-1379, router operations `tbtU4RouterOp` 1005-1080 | Present: `switch_enum` `tbt.c` 124-186, `add_device` 772-824, `usb4_switch_setup` 237-282 | Present: `Enumerate` `tbt.c` 1611-1739, `ScanRouter` 1591-1609, `SwStart` 1831-1889 |
| Config space by control packets: CRC | Present: `TbtCrc32c` `tbt_ring.c` 119-133, tested against the specification's Appendix A.2 vectors (`source-files.md`, `test_tbt_ring.c`) | Present: `tb_crc` `nhi.c` 58-63; checked on receive in `tb_ctl_poll` 205-236 | Present: `Crc32c` `tbt.c` 315-327; checked in `Rx` 576-610 |
| Sequence numbers | Present: `TbtRingCtlTransfer` `tbt_ring.c` 978-1134 (`source-files.md`, `tbt_ring.c` row: "sequence numbers, timeouts and retries") | Absent: no sequence field found in `nhi.c`; replies matched by `cfg_match` 290-306 | Present: two-bit sequence in `Cfg` `tbt.c` 693-750, matched in `Poll` 633-690 |
| Retries | Present: in the control transport (as above) and in the ICM client (`tbt_icm.h` 12-14) | Partial: three tries of driver ready (`icm.c` 63-76); a configuration access is sent once and waits up to `tb_cfg_timeout`, 2000 ms (`nhi.c` 33, 269-286) | Partial: ICM commands retried (`IcmTries`, `tbt.c` 783-795, 2200); a configuration access is sent once with a timeout (`Cfg` 693-750) |
| Topology ids, route strings | Present: `TbtRouteLevel`, `TbtRouteDepth`, `TbtRouteChild` `tbt_ring.c` 264-331 | Present: `child_route` `tbt.c` 114-121 | Present: 32-bit route, "depth <= 4" (`tbt.c` 225) |
| Lane bonding | Present, with a verified fallback: `tbtU4Bond` `tbt_u4cm.c` 3629-3737, `tbtU4BondSingle` 3530-3613, `tbtU4KidBond` 8167-8366 | Absent: "Not supported: ... link bonding (one lane is used)" (`MANUAL.md` 4b); constants only (`tbt.h` 177, 188) | Present: `Bond` `tbt.c` 1497-1562, `SetWidth` 1487-1494; setting `TbtLaneBonding` |
| Link speeds Gen 2, Gen 3 | Present: `tbtU4LinkKind` `tbt_u4cm.c` 390-414 | Partial: the router's version recorded (`tbt.c` 137-139); no speed handling found | Present: `LinkState` `tbt.c` 1451-1466 |
| Gen 4 and USB4 version 2 | Present: CM USB4 version 2 (`tbtU4CmuvFound` 434-447), Gen 4 symmetric and asymmetric links (`tbt_u4cm.c` 385-387), Gen 4 link recovery (`tbtU4ElrSet` 10737-10801 to `tbtU4ElrTick` 11012-11051), Extended Encapsulation cleared or checked (`tbtU4EeSet`, `tbtU4EeClear` 4528-4579) | Partial: version 2 routers recognised by their version field (`tbt.c` 137); Barlow Ridge ids listed (`nhi.c` 401) | Present: CMUV 2 announced (`tbt.c` 1586), PCIe Extended Encapsulation between two version 2 routers on a Gen 4 link (`tbt.c` 1433; setting `TbtPcieExtEncap`) |
| Time management (TMU) | Present: `tbtU4TmuEnable` 3999-4065, `tbtU4TmuHiFiBi` 3886-3917, `tbtU4TmuEnhancedOn` 3933-3982, `tbtU4HostTmu` 3009-3053 | Absent: the TMU capability is located (`tbt.c` 89) and not programmed | Absent: no TMU term in `tbt.c` |
| PCIe tunnels | Present: `tbtU4PcieTunnel` 4773-4869, `tbtU4Paths` 4610-4746, HopID allocation around reserved and quarantined entries (`tbtU4AllocHop` 2100-2113, `tbtU4Quarantine` 1889-1937) | Present: `tunnel_pcie` `tbt.c` 624-662, `tunnel_build` 448-485, `path_activate` 415-433 | Present: `TunnelPcie` `tbt.c` 1408-1448, `Paths` 1294-1309, `WriteHop` 1253-1271 |
| USB3 tunnels and bandwidth | Present: `tbtU4Usb3Tunnel` 5160-5242, `tbtU4BwRequest` 4926-4957, `tbtU4Usb3Budget` 5127-5148, `tbtU4ReleaseBw` 5058-5085 | Present: `tunnel_usb3` `tbt.c` 664-705, `usb3_allocate_bandwidth` 533-562, `usb3_cm_request` 516-530 | Present: `TunnelUsb3` `tbt.c` 1355-1389, `Usb3Bandwidth` 1329-1353 |
| DisplayPort tunnels | Partial: a DisplayPort tunnel found at the start is preserved (`tbt_u4cm.h` 380, `DpPreserved`; `tbtU4DpClear` 6417-6442); none is set up | Absent: "Not supported: DisplayPort tunnels" (`MANUAL.md` 4b); adapter types named only (`tbt.c` 193-194) | Absent: no DisplayPort adapter handling found in `tbt.c` |
| DMA paths, XDomain discovery, properties | Present: `tbt_xdp.c` (`TbtXdpPropsBuild` 529-605, `TbtXdpPropsParse` 639-804, `TbtXdpPeerOnPacket` 2013-2073); inter-domain links in `tbt_u4cm.c` 14111-15333 and in the ICM client (`tbtIcmFrXdConnected` 410-423 and the rows after) | Absent: "Not supported: host-to-host (XDomain) links" (`MANUAL.md` 4b); ICM XDomain events ignored (`icm.c` 215-216) | Absent: packet types defined (`tbt.c` 94-95), no handler found |
| ThunderboltIP login, frame format | Present: `TbtNetBuildLogin` `tbt_xdp.c` 266-275 and the logout and response builders 284-316; data rings `cm_netr.c` 30-181; frames `net/net_frame.c` `NetTxFrames` 115-131, `NetRxFrame` 223-320, segmentation `NetSegBegin` 504-639 | Absent | Absent |
| Hot plug and unplug events | Present: `tbtCtlHotPlug` `tbt_ring.c` 1259-1297, `tbtU4Connect` 5812-6035, `tbtU4Teardown` 5623-5632, removal inside every wait (`tbt_u4cm.h` 17-18) | Present: `handle_plug` `tbt.c` 870-891, `tbt_event` 893-928, `remove_device` 839-858 | Present: `PlugEvent` `tbt.c` 1795-1829, `Remove` 1742-1793 |
| Daisy chains and docks | Partial under the software connection manager: one router per host port at depth 1 and chained USB4 routers at depth 2, PCIe only, at most 4 (`tbt_u4cm.h` 18-22, 76); chained tunnels on the PCI side (`tbt_chain.c`); under the ICM the firmware's chain, 16 devices (`tbt_icm.h` 165) | Present: chains followed to depth 6 (`tbt.h` 279), 8 switches, 16 tunnels (`tbt.h` 276-277) | Present: 10 routers per host, chained routers (`tbt.c` 50; `README.md` 150-156) |
| NHI rings: TX and RX | Present: `TbtRingStartEx` `tbt_ring.c` 506-652, `TbtRingSendUs` 728-811, `TbtRingReceive` 817-906; 10 or 16 entries (`tbt_ring.h` 108-114) | Present: `ring_start` `nhi.c` 126-160, `tb_ctl_tx` 175-202, `tb_ctl_poll` 205-236; 16 entries (`tbt.h` 58) | Present: `RingsStart` `tbt.c` 507-538, `Tx` 540-573, `Rx` 576-610; 16 entries (`tbt.c` 48) |
| Interrupts, polling | Both: the ring interrupt's decisions in `cm_rirq.c`, its connection in `cm_rirqos.c` and by message on 2000 to XP x64 in `cm_rirqnt.c`; polling otherwise (`source-files.md` rows) | Polling only (`MANUAL.md` 4b, "drives its ring-0 control channel by polling") | Polling only (`tbt.c` 39-40) |
| Sleep and wake, router sleep, save and restore | Present: `TbtU4Suspend` 12062-12146, `TbtU4Resume` 12400-12668, `tbtU4SleepEnter` 11699-11837, `tbtU4SleepWake` 11498-11580; the ICM's resume refresh (`tbt_icm.h` 10-12); the controller's liveness after an unreported power loss (`cm_live.c` 145-241) | Absent; a restart after Windows returns to DOS (`nhi_restart` `nhi.c` 482-485) | Absent: no suspend or resume found in `tbt.c` |
| Retimers | Absent | Absent | Absent |
| NVM | Partial: the firmware's NVM authentication waited for in the selection (`TbtHwSelect` `tbt_hw.c` 429-619, lines 553-559); NVM upgrade left out (`tbt_icm.h` 46) | Absent: "Not supported: ... NVM upgrades" (`MANUAL.md` 4b) | Partial: the wait for NVM authentication and a safe-mode message (`tbt.c` 2138-2148) |
| Intel integrated (Ice Lake to Panther Lake) | Present: force power, firmware-ready poll and LTR (`TbtHwPlatformInit` `tbt_hw.c` 237-281); ids to Panther Lake (`tbt_hw.c` 82-88) | Partial: ids to Panther Lake and Wildcat Lake (`nhi.c` 395-400); no force power found | Present: Ice Lake force power (`IsIcl` `tbt.c` 1965-1968; `VS_CAP_22` line 86); ids to Wildcat Lake (`Generation` 1896-1918) |
| Alpine, Titan, Maple Ridge discrete | Present (`tbt_hw.c` table; Maple Ridge NVM poll `tbt_hw.c` 587) | Present by id (`nhi.c` 391-394) | Present (`tbt.c` header 9-15) |
| Thunderbolt 1 and 2 | Falcon Ridge under its ICM; Light Ridge and Cactus Ridge on Apple machines only (`tbt_hw.c` 110-125) | Claimed through the software path on Apple machines (`MANUAL.md` 4b); ids listed (`nhi.c` 391) | Present: on Macs the driver is the connection manager; on PCs left to the BIOS (`tbt.c` header 23-24 and 29-32; `IsApple` 1958-1963; setting `TbtDriverCm`) |
| Barlow Ridge (Thunderbolt 5) | Ids listed (`tbt_hw.c` 90-93); quirks (`tbt_u4cm.c` 589-590) | Ids listed (`nhi.c` 401) | Present (`ChipName` `tbt.c` 1951-1952) |
| ASMedia ASM4242 | Present: tunnel-port family, credit switch `tbtU4Asm7` 2202-2216, ACPI handover (below) | By class code 0C/03/40 only (`is_nhi` `nhi.c` 424-432) | By class code only; no ASMedia id found |
| AMD | Present: router quirks with CLx off (`tbt_u4cm.c` 593-596), NHI ids (`tbt_hw.c` 95-112), `_DSD` tunnel ports (`cm_dsd.c`) | By class code only | Present by vendor (`ChipName` `tbt.c` 1927-1928) |
| PCI resources for hot-plugged bridges | 2000 to 10: the operating system assigns, with Windows 2000 and XP requirement lists rewritten (`cm_breq.c`) and the bridge filter (`cm_filt.c`); 98 SE and ME: the driver itself (`XhciTbtNumberBridgesAt` `tbt_brnum.c` 1500-1779); windows above 4 GB closed before Windows reads them (XHCIPFW, `src/pfw`) | The driver itself, from the BIOS's reserved ranges (`assign_buses` `pcihp.c` 195-226, `assign_bridge` 308-338, `assign_function` 286-306, `pcihp_poll` 601-626), on DOS and Windows 9x | The driver itself on NT 3.1 to 4.0 (`HpBus` `usbcore.c` 1698-1775, `HpBars` 1656-1695, `HpService` 1845-1953); BARs above 4 GB moved below (`pcireloc.c`); 2000 and XP not read |
| Firmware handover: ACPI `_OSC`, `_DSD` | Present: the ASM4242's `_OSC` command sent where the system never runs `_OSC` (`cm_osc.c`, `CmOscAmlWalk` 825-877, `CmOscDecide` 960-983; driver halves `cm_oscos.c`, `cm_oscnt.c`); `_DSD` on AMD (`cm_dsd.c`, `cm_dsdos.c`) | Absent from the Thunderbolt files | Absent from `tbt.c` |
| Tunnels found at the start | Present: discovered, preserved, held or cleaned (`tbt_u4cm.h` 16-17; `tbtU4DiscoverRead` 6639-6921) | Present: left alone (`discover_tunnels` `tbt.c` 722-765) | Present: routers there at boot enumerated (`README.md` 150-151) |

## 5. Concurrency, memory and timing

| | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| Context | One connection-manager thread per NHI; every function taking the core's state at PASSIVE_LEVEL on that thread with no lock held; the thread alone touches the rings (`tbt_ring.h` 28-34; `tbt_u4cm.h` 51-55). Exceptions callable from any thread: `TbtCrc32c`, `TbtCtlClassify`, the route helpers, `TbtU4QuirkMatch`, `TbtU4LaneClass`, `TbtU4PortIsolated` (one aligned word; `tbt_u4cm.h` 994, 1204) | Single-threaded: `tbt_poll` from `core_poll` (`corent.c` 546-560), called by the DOS poll entry at most every 40 ms (`dos/platdos.c` 876-890) and by the VxD's event (`vxd/platvxd.c` 375-386); no lock in the Thunderbolt files | One worker: `TbtService` from the worker's service loop (`usbcore.c` 1310-1322); `OsSleepMs` "worker context only" (`usbos.h`); no lock in `tbt.c`; the hot-plug code takes the global lock once |
| Waits | `TBT_HOST.Stall` (10 to 20 us at a time) and `Sleep` (a thread wait); every wait bounded and ended at once by `Cancelled` (`tbt_ring.h` 47-79); safe points for hot plug inside waits (`TbtCtlSafePoint` `tbt_ring.c` 1542-1551) | Busy waits inside the poll: `tb_ctl_request` loops with `plat_udelay(50)` up to 2000 ms (`nhi.c` 269-286); `mdelay` in `tbt.c` | Busy wait with `OsStallUs(20)` up to a timeout in `Cfg` (`tbt.c` 693-750); `OsSleepMs` elsewhere |
| Clock | `NowMs` wrap-safe, possibly coarse; `ClockUs` 32-bit microseconds with the tick period `TickUs` (`tbt_ring.h` 55-61) | `plat_ms` | `OsTimeMs` |
| Memory | No allocation in the core; state in caller-owned structures (`TbtU4Init` `tbt_u4cm.c` 10099-10118); the ring block a common buffer below 4 GB from the driver (`tbt_ring.h` 236; `cm_pool.c`); fixed limits (`tbt_u4cm.h` 73-80) | Global state for one NHI (`nhi.c` 30), switch and tunnel arrays (`tbt.c` 8-9); rings from `kmalloc_align` with 32-bit physical addresses by `vphys` (`nhi.c` 126-160) | Per-host structures, at most 2 hosts (`tbt.c` 47, 308); rings from `OsDmaAlloc`, below 4 GB (`usbos.h`) |
| Arithmetic | C89, no 64-bit arithmetic, no floating point (`tbt_u4cm.h` 57-58) | No 64-bit type in the Thunderbolt files; `core.h` defines `u64` as `unsigned long long` (lines 8, 12) | `ULONGLONG` on two lines of `tbt.c` (214, 454) |

## 5a. The connection manager's execution contract

xHCI98's connection manager has a contract of its own, separate from the controller cores', and the adapter of the decision keeps it. Stated from its headers, so that record 0006 can carry it (its choice 9):

| Property | What xHCI98 states | Where |
|---|---|---|
| One serialized context | Every function that takes a `TBT_RING`, `TBT_CTL`, `TBT_HOST` or `TBT_U4CM` runs on the connection-manager thread only, at PASSIVE_LEVEL, because its waits are thread waits; that thread alone touches the rings | `tbt_ring.h` 28-34; `tbt_u4cm.h` 51-55 |
| No lock | No lock is taken by the core and none may be held by the caller | `tbt_ring.h` 31-32 |
| Not reentrant | None of the host's accessors may call back into the core; the upcalls run on the same thread, possibly inside a teardown nested at a safe point, and must not call back into `tbt_u4cm.c` | `tbt_ring.h` 53-54; `tbt_u4cm.h` 53-55 |
| Exceptions | `TbtCrc32c`, `TbtCtlClassify`, the route helpers, `TbtU4QuirkMatch`, `TbtU4LaneClass`, `TbtU4PortIsolated`: callable from any context | `tbt_ring.h` 33-34; `tbt_u4cm.h` 54, 994, 1204 |
| The host, as a table of function pointers | `TBT_HOST`: `Context`, `Read32`, `Write32` (BAR0), `Stall` (asked for 10 to 20 us at a time), `Sleep` (a thread wait), `NowMs` (monotonic, wrap-safe, may be coarse), `Log` (may be NULL), `ClockUs` with `TickUs` (a 32-bit microsecond counter and its tick; NULL and 0 allowed), and `Cancelled` | `tbt_ring.h` 47-80 |
| Cancellation | Once `Cancelled` answers TRUE, every deadline and wait of the core ends at once | `tbt_ring.h` 72-76 |
| Deadlines | Every wait is a clock deadline with a backstop: the sum of the waits asked for ends it even if the clock never moves, and never early, since every wait takes at least what it asked for; limits held to 60 s | `tbt_ring.c` 139-246 (from `TbtDeadlineStart`, 139) |
| Safe points | Hot plug and removal are served inside waits, at stated safe points | `TbtCtlSafePoint`, `tbt_ring.c` 1542-1551; `tbt_u4cm.h` 17-18 |
| Work handed out | An action queue the host drains (`TbtU4NextAction`, `tbt_u4cm.c` 11244-11253; `TbtIcmNextAction`, `tbt_icm.c` 861-879) and upcalls (`tbt_u4cm.h` 20-25) | as cited |

What this means for the contract, as facts: the connection manager asks for a context that may wait for seconds, is serialized and is never reentered, with a host table of function pointers and a microsecond clock, none of which the controller cores' contract (record 0006) otherwise has. A DOS program and a VxD have no thread to give it (section 5, WINUSB column); how they supply it is record 0006's choice 9.

## 6. Tests and hardware coverage

| | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| Host tests | 39 files, 56,020 lines: `test_cm*.c`, `test_net*.c`, `test_tbt*.c`, `test_u4cm.c` (8,408), `test_u4v2.c`, `test_u4xd.c`, `test_trnet.c`, the fake fabric `u4_fakefab.c` (2,802), written "independently of `tbt_u4cm.c` (decision U11)", `tbt_fake.h`, `tbt_topo_p14s.h` (`source-files.md`, "`src\cm\`'s host suites") | None for the Thunderbolt files: `src/tests/host` holds touchpad, I2C, SMBus and ACPI tests; `src/tests/qemu` holds `uredir.py` | None found for `tbt.c` in `test/host` |
| Emulator | The sibling project usb4-emu (a QEMU fork with Thunderbolt 3 and USB4 models; `scripts/usb4/run-usb4-guest.ps1`); its models and captures not read here. A cross-check runs `tbt_ring.c` and `tbt_u4cm.c` as strict C89 against usb4-emu's fabric model (`source-files.md`, "Scripts for the Thunderbolt and USB4 work") | "QEMU has no Thunderbolt emulation, so only the PCIe hot-plug / NVMe path ... was verified in the emulator" (`MANUAL.md` 4b) | A `usb4-nhi` device in its own QEMU patch, "model for the USBNT tbt.c driver" (`test/qemu/usbnt-qemu-test.patch`, about 1,930 lines from line 4447); `test/ttbt.py` (327 lines) on the bare-metal harness, with the model counting protocol errors; `test/ntnvme.py` on NT 4.0 and NT 3.1 guests (`README.md` 1176-1185) |
| Real hardware | A ThinkPad P14s Gen 1 with an Alpine Ridge LP `8086:15BF`, Windows 98 SE, an ORICO ASM2464 NVMe enclosure at power-on and plugged in after the start (`test-equipment.md`, "Machines with Thunderbolt 3"); "only the Thunderbolt 3 half has run on real hardware" (`target-standing.md` 80-83); "Every real USB4 host is untested" (`tbt_u4cm.h` 38-40). The roadmap records a bench on an ASM4242 board under 98 SE, ticked for a drive attached at power-on (`roadmap-usb4.md`, task 46-E.1); the documents differ in how much of the USB4 path that reading covered, and the run record was not read beyond a search. AMD hosts read on no hardware (`target-standing.md`, AMD row). Networking read against Linux, "the bench owed" (`roadmap-usb4.md`, task 45.59) | "The drivers were verified in QEMU and by code review" (`MANUAL.md`, "Known limitations") | "Current QEMU coverage does not certify ... SuperSpeed/Thunderbolt/USB4 hardware" (`RELEASE-1.3-STATUS.md` 294-295); the real hardware named is an Intel i7-3770 system (`README.md` 1187-1188) |

## 7. Compiler constraints

The core must build in C with no C runtime and with no 16-bit build, as 32-bit flat code on x86 and as native 64-bit code for amd64 with device addresses still 32-bit (the reading in "Decided"), with MSVC 6.0 and the Windows 2000 DDK, MSVC 6.0 and the NT 4.0 DDK, WDK 7.1 for amd64, and Open Watcom 2 at its pinned snapshot (DOS protected mode and VxD) (maintainers).

| | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| Built with | Windows 2000 DDK (x86) and WDK 7.1 (amd64) (`src/cm/sources` 1-3); host suites with MSVC 6.0 under `/Za` and WDK 7.1's amd64 cl (`test/run-host-tests.cmd` 518-561) | Open Watcom `wcc386` (`src/build.sh` 57, 80) | MinGW-w64 GCC (`build/ntbuild.sh` 8; `build/wdmbuild.sh` 18-22); a release path with the NT 4.0 DDK and Visual C++ 4.0 whose `SOURCES` lists `tbt.c` (`README.md` 1048-1063; `src/SOURCES` 44); the 1.1 and 1.2 binaries came from MinGW (`README.md` 1061-1063) |
| Not shown | Open Watcom (only XHCIPFW's pure half is built with it, `source-files.md`, XHCIPFW) and the NT 4.0 DDK | MSVC 6.0 (either DDK), WDK 7.1 | Open Watcom; MSVC 6.0; WDK 7.1 (x64 is built with MinGW) |
| Features found (pattern search over the Thunderbolt files) | No `//` comment, no `long long`, no `inline`, no designated initializer, no pragma, no C runtime call, no floating point; identifiers longer than 31 characters, counted with comments and string and character literals removed: 2 in tier A (`TBT_ICL_VS_CAP_22_DMA_DELAY_MASK`, `TBT_ICL_VS_CAP_22_DMA_DELAY_SHIFT`), none in tiers P and B (an earlier count of 13 stated neither its file set nor its filtering, and is withdrawn) | None in the five files; `core.h`, which they include, has `#pragma aux` inline assembly (Open Watcom only) and `unsigned long long`; `memcpy` and the like are WINUSB's own (`core.h` 93-101) | None in `tbt.c` beyond `ULONGLONG`; `pcireloc.c` has GCC `__asm__` (4 lines) |

Whether Open Watcom and MSVC 6.0 with the NT 4.0 DDK accept xHCI98's pure files unchanged is not known; no build was made for this record. A pattern search does not settle it: the acceptance is a compile-and-link check on the four toolchains with sizes and stack depth recorded, as for the controller cores (record 0002, section 7; roadmap, Phase 6).

## 8. What each has that the others lack

| xHCI98 alone | WINUSB alone | WINUSB 1.4 alone |
|---|---|---|
| TMU; sleep and wake with router sleep; Gen 4 link recovery and asymmetric links; XDomain, ThunderboltIP and the USB4NET frame format; the ring interrupt; liveness after an unreported power loss; HopID quarantine; the ASM4242 `_OSC` handover and AMD's `_DSD`; the quirk table; Windows 2000 and XP requirement-list rewriting and 98 SE bridge numbering; status and snapshot answers for the tools; host tests over an independent fake fabric | Chains followed to depth 6; PCI hot plug and resource assignment under DOS and Windows 9x with the NVMe and xHCI starts tied in (`pcihp.c`); a core already built with Open Watcom for DOS and a VxD | Secure connect with stored keys and HMAC-SHA-256; PCIe Extended Encapsulation set up on version 2 routers; Thunderbolt 1 and 2 on Macs as connection manager; PCI hot plug on NT 3.1 to 4.0, where the system has no Plug and Play; BARs above 4 GB relocated; the attention button (`README.md` 170-177); two hosts |

## 9. Options

| Option | What | Cost | Risk |
|---|---|---|---|
| 1. xHCI98 alone | Tiers A and P (42,574 lines) into `src/usb4`, tests to `tests/`; tier B placed by question 2 | A types header to replace `xhci_compat.h`; `TBT_HOST`, the action queue and the upcalls written into `src/include` with a design record; build checks on Open Watcom and MSVC 6.0 with the NT 4.0 DDK | Size; the core assumes a context that may sleep; Phase 18's needs (PCI hot plug on Windows 95 and NT 3.1 to 4.0) not met by it beyond the 98 SE bridge numbering |
| 2. WINUSB first, then xHCI98 | The arrival order of `AGENTS.md` applied to this core | Two arrivals for one core; WINUSB's 2,907 lines replaced by xHCI98's later; the fixed order it served is dropped (maintainers) | Lacks bonding, TMU, sleep, XDomain and networking, so it does not reach parity; read on no Thunderbolt hardware and no Thunderbolt emulator |
| 3. WINUSB 1.4 as the base | `tbt.c` and its hot-plug code | Smaller (about 2,800 lines) | Lacks TMU, sleep, XDomain, networking, the ASM4242 handover; its secure connect and Extended Encapsulation set-up are behaviour beyond xHCI98's in the parity phases; tested against a model by the same author |
| 4. xHCI98 as the base, the others as later sources | Option 1 now; WINUSB's and WINUSB 1.4's PCI hot plug with the older systems' phases (rdc-usb-windows Phase 18), and their other features as improvements (rdc-usb-windows Phase 22), each by design record | Option 1's, then one record per adopted part | As option 1; a second comparison owed for the hot-plug code |

## 10. The decision

**Decided: option 4** (maintainers). The comparison's reasons, kept as the record of why:

- Parity is xHCI98's behaviour (rdc-usb-windows `docs/roadmap.md`, "No behaviour beyond xHCI98's"), and only xHCI98's code has that behaviour.
- xHCI98's logic is already separated from its OS side by file: 0 counted OS calls in 62,119 lines of tiers A, P and B, against 1,625 in the driver half (a pattern search, which does not establish the absence of indirect dependencies); the remaining OS dependence found is the `ntddk.h` include through `xhci_compat.h` and the NT type names.
- It is the only one of the three with host tests for this code (56,020 lines) and with readings on Thunderbolt hardware, though those are Thunderbolt 3 under its firmware on one machine.
- WINUSB's and WINUSB 1.4's PCI hot plug answers Phase 18's need where xHCI98's does not; it arrives with the older systems' phases (maintainers) and is compared then against `tbt_brnum.c`.

What the decision leaves out: the Stor98 parts, "Not carried" (section "Decided"): `stor98cm.h` (635 lines) and `cm_nvlink.*` (1,798 lines of tier B), with the driver half `cm_nvlinkos.c`. Tier B without them is 17,747 lines in 40 files.

## 11. Questions for the maintainers

Answered and entered in "Decided": the order ("Any order, core by core") and the Stor98 parts ("Not carried"). Still open:

1. Tier B (17,747 lines without the Stor98 channel, free of OS calls but about Windows: 98 devnode ids, the 9x eject, 2000 requirement lists, the tools' answer layouts, the start of an NVMe function with no interrupt on 98 SE and ME (`cm_noirq.*`), NDIS deferral on 98 SE): `src/usb4`, or rdc-usb-windows beside the driver half? `README.md` already places `net_upq.*` in `src/usb4`. Answered: rdc-usb-windows, the generic pieces to the core (maintainers: "Windows, generic bits to core (Recommended)"), `docs/roadmap.md`, question 16 and task 5.7: a piece DOS also needs (likely the start of an NVMe function with no interrupt and the network upcall queue) moves into `src/usb4` under a small record when DOS's USB4 phase starts. The maintainers want DOS to have USB4 and Thunderbolt ("I would like DOS to have USB4/TB as well.").
2. The types: does the core keep the NT type names (`ULONG`, `BOOLEAN`, `PVOID`) in a header of its own, or take names of its own? Answered: the NT names kept (maintainers: "Keep NT names (Recommended)"), `docs/roadmap.md`, question 17.
3. The contract: is `TBT_HOST`, with the action queue and the upcalls, kept as the connection manager's own interface behind its adapter, or restated in the services of `src/include`? (Record 0006, choice 9.) Answered in part with record 0006's choices (maintainers: "Keep as 0.x, confirm later (Recommended)"), `docs/roadmap.md`, question 3: choice 9's first form stays adopted for the work under 0.x and is confirmed after the engine move.
4. The waiting context: xHCI98's connection manager waits on a thread. What supplies that context in a DOS program and a Windows 95 VxD, where WINUSB polls from a timer? (Record 0006, choice 9.) Answered in part as question 3 above (maintainers: "Keep as 0.x, confirm later (Recommended)"), `docs/roadmap.md`, question 3.
5. Identifiers: do the `Tbt`, `Cm` and `Xhci` prefixes stay in the core's source, or take the core's own prefix (no change of behaviour)? Answered: the source prefixes stay (maintainers: "Keep source prefixes (Recommended)"), `docs/roadmap.md`, question 18; new interface names in `src/include` take `Rdcu`.

The build check of tiers A and P on the four toolchains before the code lands is placed in the roadmap (Phase 6).

## 12. How it would be tested

Not designed here. The test of whichever option is agreed starts from xHCI98's host suites run in `tests/` on this repository's build hosts, with the counts and the compilers recorded in `docs/testing/`.
