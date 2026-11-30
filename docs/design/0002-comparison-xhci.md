# 0002 - The xHCI core: which code it starts from

Status: Agreed as to the base (maintainers); the open points below remain.

[Record 0087](0087-snapshot-arrival-provenance.md) gives the live
snapshot and file-hash policy. Source revisions and comparison
commands below describe the historical work.

## Decided

Decided by the maintainers, and applied in this record:

- **The base of `src/xhci` is xHCI98's core** (maintainers). Section 10 is rewritten to it; option D's interim WINUSB core is not part of the decision.
- **The shared code:** WINUSB 1.4's transfer, controller-operations, completion-queue and work and deferred execution model is the common foundation of `src/common` and the contract; xHCI98's controller engine sits behind an explicit adapter to it; xHCI-specific enumeration states and slot and route logic stay in `src/xhci`; WINUSB's BIOS hand-back and platform-specific strengths are carried separately (maintainers; record 0005). This replaces the blanket placement of xHCI98's twelve "not xHCI-specific" files in `src/common` (section 2.1).
- **Arrival order:** "Any order, core by core": each core takes its base when its comparison is agreed. The fixed order (the layout, then the WINusb code, then the xHCI98 code) is dropped (maintainers).
- **16-bit:** "No, 32-bit only" (maintainers), their answer to whether a 16-bit build of the cores is required. Read as: no 16-bit build of the cores; on x86 the cores are 32-bit flat code; the amd64 WDM build (WDK 7.1) is native 64-bit code, its pointers and size types following the target, with device (DMA) addresses still 32-bit, below 4 GB; only thin front ends in the embedders are 16-bit. The reading is confirmed: "Yes, that reading" (maintainers; `docs/roadmap.md`, question 21, answered).
- **Behaviour only WINUSB or WINUSB 1.4 has that the older systems need** (BIOS hand-back at restart, PCI hot plug done by the driver, WINUSB's vendor quirks) arrives "With the older systems' phases", not as improvements after parity (maintainers).
- **The command timeout:** "A setting, default 5,000 ms": xHCI98's value is the default and the host may set it (maintainers).
- **The compilers a core must satisfy:** MSVC 6.0 with the Windows 2000 DDK; MSVC 6.0 with the NT 4.0 DDK for the NT 3.1 to 4.0 build ("MSVC 6.0 + NT 4.0 DDK"; not Visual C++ 4.0, not MinGW-w64; whether its output loads on NT 3.1 is read in a guest first); WDK 7.1 for amd64; Open Watcom 2, the installed snapshot pinned (maintainers). NASM serves only the embedders' assembly stubs.
- **Embedding:** "Long term as git submodule, but for now [we] have sibling checkout until it's pushed to the remote." (maintainers; record 0006).
- **The grant** for WINUSB and WINUSB 1.4 is recorded in `docs/legal-provenance.md` as the maintainers report it. The questions that record leaves open are listed there; this record draws no conclusion from it. Their code arrives on the grant as recorded: "Proceed under your report" (maintainers; `docs/roadmap.md`, question 1, answered).
- **xHCI98's core files arrive first, unadapted:** "Core files arrive in rdc-usb-core first" (maintainers). xHCI98's `xhci_*` files land here as they stand at commit `044021d0178de83f8c6b0818bc3aa1ecc10cc2f5`, in a folder of their own marked as the unadapted candidate, outside `src/` (`candidate/xhci98/`, the folder name decided, maintainers: "Accept all three"), because as they stand they reach `ntddk.h` through `xhci_compat.h` (section 2.3) and so do not meet this repository's defining rule. rdc-usb-windows's `src/wdm` builds its xHCI bus driver against them through the sibling checkout. There is one copy: Phase 4 adapts it in place behind the contract and moves the files into `src/xhci` and `src/common`. Which files come is the placement of section 2.1 ("Arrival as the unadapted candidate").

This record compares three candidates for `src/xhci` and lists what remains for the maintainers (section 11). The maintainers decided "Core by core, comparison recorded first": the code each controller core starts from is chosen core by core, after a comparison recorded here.

No code of any candidate is in this repository. What arrives, and on what basis, is recorded in `docs/legal-provenance.md`. This record names files, functions, structures, constants and line counts, which are facts; it carries no function body.

## 1. The candidates and what was read

| Candidate | Where | Licence as published | Systems it serves | Toolchain |
|---|---|---|---|---|
| xHCI98 3.6.0.0 | https://github.com/yeokm1/xhci98, commit 044021d01 | GPL-2 | Windows 98 SE to 10 (WDM) | MSVC 6.0 with the Windows 2000 DDK (x86), WDK 7.1 (amd64) |
| WINUSB 1.2 | `external/WINUSB`, commit 931b07f | GPL-3 | DOS, Windows 1 to 3.x, 95, 98, ME | Open Watcom v2, NASM |
| WINUSB 1.4 (its NT line, as it stood at 1.3) | `external/USBNT`, commit bf571d2 | GPL-3 | NT 3.1 to 4.0, 2000, XP, XP x64 | MinGW-w64 (the 1.1 and 1.2 binaries, test and 2000/XP builds); a release path with the NT 4.0 DDK and Visual C++ 4.0 that built its 1.0 binaries (`README.md` 1048-1067) |

What was read for this record:

| Candidate | Read in full | Sampled | Not read |
|---|---|---|---|
| WINUSB | `src/core/xhci.c`, `src/core/core.h`, `src/core/usb.h` | `src/core/usb.c` (`usb_map`, `usb_irq_setup`, `usb_irq`, `usb_route_intel`), `src/core/winlib.c` (`vphys`, `pvirt`), `src/core/pci.c` (MSI comment at line 813), `src/core/hub.c` (line 126), `src/build.sh`, `MANUAL.md` (sections on real hardware, building, tests, known limitations) | the rest of `src/core`, `src/dos`, `src/vxd` |
| WINUSB 1.4 | `src/hcxhci.c`, `src/usbos.h` | `src/usbnt.h` (declarations), `src/usbcore.c` (`UsbPollAll`, `UsbInterruptAll`, `UsbSubmit`, `IntelRouteToXhci`, route string at line 1181), `src/ntos.c` (`OsLock`, `OsDmaAlloc`), `src/ntmain.c` (ISR and DPC), `src/dmapool.c` (head), `src/SOURCES`, `build/ntbuild.sh`, `build/wdmbuild.sh`, `harness/build.sh`, `harness/main.c` (head), `README.md` (testing), `RELEASE-1.3-STATUS.md` (head) | `src/usbhub.c` beyond line 172, `src/usbsleep.h`, the rest of `src/usbcore.c`, the test scripts |
| xHCI98 | `src/hcd_svc.h` (header comment), `src/xhci_compat.h` (to line 140), `src/xhci_quirk.c` (the id tables) | `docs/contributing/source-files.md` (the core's rows), `docs/contributing/architecture.md` (which describes the frozen 1.2.0.0 miniport, not 3.6.0.0), `docs/contributing/target-standing.md` (the machines), `src/xhci.h` (ring sizes, lines 380-430 and 940-1000), `src/xhci_stream.h`, `src/xhci_stream.c` (head), `src/xhci_ring.c` (head), `src/xhci_init.c` (function list), `src/hcd_dma.c` (DMA adapter), the measurements of section 2 | the bodies of `xhci_init.c`, `xhci_xfer.c`, `xhci_cmd.c`, `xhci_evt.c`, `xhci_pipe.c` and most of the 46 core files; every `hcd_*.c` beyond the lines cited |

xHCI98's core is 74,489 lines; it was not read in full. Where a row of section 3 rests on xHCI98's own file map or on a search rather than on reading the function, it says so.

## 2. Size, shape and the operating-system boundary

### 2.1 Files and lines

| | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| xHCI controller code | 46 `src/xhci_*.c`, 43,139 lines; 51 headers (`src/xhci.h`, `src/xhci_*.h`, `src/xhci98_*.h`), 31,350 lines | `src/core/xhci.c`, 1,155 lines | `src/hcxhci.c`, 1,814 lines |
| xHCI code elsewhere | Intel port switchover `src/xhci_psw.c` and PCH interrupt routing `src/xhci_pirq.c` are in the 46 | Intel EHCI-to-xHCI routing in `src/core/usb.c` (`usb_route_intel`, lines 138-160) | Intel routing in `src/usbcore.c` (`IntelRouteToXhci`, lines 1347-1367) |
| Operating-system side of the controller | 32 `src/hcd_*.c`, 66,455 lines; `src/hcd.h` and `src/hcd_svc.h`, 4,653 lines | `src/dos/platdos.c` (939), `src/vxd/platvxd.c` (1,966) and the shared `src/core/usb.c` | `src/ntos.c` (976), `src/ntmain.c` (308), `src/wdm*.c` |
| Host tests that reach the xHCI code | 40 suites over the controller and bus files (`test/test_caps.c` to `test/test_xport.c` and `test/test_cmd.c`, leaving out the connection manager, Thunderbolt, USB4, networking, storage-tool and installer suites), 69,688 lines; 103 suites in all, 153,172 lines | none (`src/tests/host/tp` tests touchpad code) | none in `test/host`; the bare-metal QEMU harness `harness/` runs the portable code with `hcxhci.c` by default (`harness/build.sh`, `HCS=xhci`) |

xHCI98's 46 core files, grouped by the role `docs/contributing/source-files.md` gives each:

| Group | Files | Lines | Destination under this repository's layout |
|---|---|---|---|
| xHCI-specific: `mem ring caps port ctx xfer stream link tol retry quirk psw pirq strict inj poll stage xpipe own xstat init evt cmd pci dbg` | 25 | 29,031 | `src/xhci` |
| Named "not xHCI-specific" by its map: `desc topo log enum pipe func hub sshub xport bot susp snap` | 12 | 10,656 | Not as a block: under the decision (section "Decided") the common foundation is WINUSB 1.4's, and these files are placed one by one by record 0005. The enumeration states (`xhci_enum.c`, named for xHCI commands), the slot, route-string and hub-context logic (`xhci_topo.c`, `xhci_hub.c`, `xhci_sshub.c`) and the pipe half of the URB path (`xhci_pipe.c`) stay in `src/xhci` behind the adapter; what is generic (the descriptor walk of `xhci_desc.c`, the note ring of `xhci_log.c`) is compared against WINUSB 1.4's counterpart there |
| DDK-free but Windows in meaning: `usbdx` (Windows 8 client contract), `msi` (Vista and 7 requirements list), `msg4` (`CM_RESOURCE_LIST` walk), `hlpr` (x86 helper channel), `silent` (98 SE and ME silent install), `regsrc` (registry value source), `dname` (`\DosDevices` name), `qry` (`IOCTL_XHCI98_QUERY` answer), `acpi` (firmware tables request) | 9 | 3,452 | rdc-usb-windows, not this repository (proposed) |

**Arrival as the unadapted candidate** (maintainers: "Core files arrive in rdc-usb-core first"). Before Phase 4, the files of the first two groups, the 25 xHCI-specific and the 12 named "not xHCI-specific", arrive with the headers they include (of the 51 `src/xhci.h`, `src/xhci_*.h` and `src/xhci98_*.h`; `xhci_compat.h` among them) as they stand at commit `044021d0178de83f8c6b0818bc3aa1ecc10cc2f5`, in `candidate/xhci98/` (the folder name decided, maintainers: "Accept all three"), not under `src/`. The nine of the third group come there only as question 2 (section 11) decides. The "Destination" column above is where each file goes when Phase 4 adapts it in place and moves it; until then rdc-usb-windows's `src/wdm` builds against the candidate folder. The arrival's list, file by file, is made with its rows in `docs/legal-provenance.md` (`docs/roadmap.md`, task 0.10), and the list is checked against this table; a file this table does not name does not come.

### 2.2 How each separates controller logic from operating-system glue

| | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| The rule it states | "files in the pure core decide ... and touch no register, no DDK service and no IRQL" (`docs/contributing/source-files.md`, introduction); each pure file builds into the driver and on the build host under `XHCI_HOST_TEST` | one 32-bit core built into a DOS program and a VxD (`MANUAL.md`, "Source tree": `src/core`, "the 32-bit core (all systems)") | "The portable part of the driver ... talks to the outside world only through the functions below" (`src/usbos.h`, head comment) |
| The abstraction header | `src/hcd_svc.h` (202 lines): the services the kept controller files call in place of usbport's | `src/core/core.h` (302 lines), "platform services (platdos.c / platvxd.c)" | `src/usbos.h` (120 lines) |
| Its functions | `HcdSvcWaitMs`, `HcdSvcConfigSpace`, `HcdSvcConfigReadAs`, `HcdSvcConfigBytes`, `HcdSvcArmTimer`, `HcdSvcRequestResetWhy`, `HcdSvcRequestResetPlaced`, `HcdSvcRecordWhyLocked`, `HcdSvcWhyStageLocked`, `HcdSvcWhyPlaceLocked`, `HcdSvcDmaNotStopped`, `HcdSvcControllerLock`, `HcdSvcEventRing`, `HcdSvcDoorbell`, `HcdSvcQemuPsiE460` (15 declarations, lines 103-170, beside thirteen test-build `HcdInj*` hooks, lines 171-199); the core also calls out to `hcd_dev.c` through the call-outs `src/xhci_hw.h` declares | `plat_ms`, `plat_udelay`, `plat_mmio`, `plat_irq_attach`, `plat_irq_detach`, `plat_kick` and about twenty more `plat_*`; the pool `pool_init`, `kmalloc`, `kmalloc_align`, `kfree`, `vphys`, `pvirt`; PCI `pci_rd32` to `pci_wr8`, `pci_bar_mem`, `pci_enable`, `pci_intx`, `pci_find_cap`; library `memset`, `memcpy`, `kprintf`, `mdelay`, `udelay` (`winlib.c`) | `OsAlloc`, `OsFree`, `OsDmaAlloc`, `OsDmaFree`, `OsStallUs`, `OsTimeMs`, `OsSleepMs`, `OsPciRead`, `OsPciWrite`, `OsMapMmio`, `OsUnmapMmio`, `OsIn8` to `OsOut32`, `OsLock`, `OsUnlock`, `OsRaise`, `OsLower`, `OsEventInit`, `OsEventSet`, `OsEventReset`, `OsEventWait`, `OsWakeWorker`, `OsInWorker`, `OsLogStr`, `OsLogRead`, `OsGetConfig`, `OsStoreGet`, `OsStoreSet`, `OsEntropy` |
| Its implementations | `src/hcd_svc.c` (NT kernel) | `src/dos/platdos.c`, `src/vxd/platvxd.c` | `src/ntos.c` (NT), `harness/os.c` (bare-metal QEMU kernel) |
| What the boundary leaves inside | five core files are DDK-side by xHCI98's own map: `xhci_pci.c`, `xhci_init.c`, `xhci_evt.c`, `xhci_cmd.c`, `xhci_dbg.c` (9,792 lines); the core's state is `XHCI_EXTENSION` (`src/xhci.h`, line 5445) and some inputs are usbport-shaped (`src/xhci_usbport.h`, 1,319 lines; `XhciInitController` takes `PUSBPORT_RESOURCES`, `src/xhci_init.c` line 4884) | MMIO through `RD32`/`WR32` macros (`core.h`); port I/O and CPU helpers as Watcom `#pragma aux` inline assembly in `core.h` | MMIO through `MmioRd32`/`MmioWr32` macros (`usbos.h`); NT types (`ULONG`, `UCHAR`, `BOOLEAN`) from `ntddk.h` in the driver build |

### 2.3 Operating-system headers and calls inside the xHCI code

This decides the work of meeting this repository's defining rule (nothing under `src/` includes an operating system's header or calls an operating system directly). The commands that produced each count are in section 10.

| Measure | xHCI98 (`src/xhci_*.c`, `src/xhci*.h`) | WINUSB (`src/core/xhci.c` and the headers it includes) | WINUSB 1.4 (`src/hcxhci.c` and the headers it includes) |
|---|---|---|---|
| Operating-system header included | `<ntddk.h>` in `src/xhci_compat.h` line 115 (driver build) and `src/xhci_hlpr.h` line 44 (helper build only); `src/xhci.h` includes `xhci_compat.h`, so every one of the 46 core files reaches `ntddk.h` in the driver build and none under `XHCI_HOST_TEST` | none: `xhci.c` includes `usb.h`, which includes `core.h`, which includes the project's `winapi.h` | `<ntddk.h>` in `src/usbos.h` line 43 unless `USB_HARNESS` is defined; `hcxhci.c` reaches it through `usbnt.h`; also `<stdarg.h>` (`usbos.h` line 13) |
| Direct operating-system call sites | 17, in 4 files: `xhci_cmd.c` 4 (`KeAcquireSpinLock`, `KeReleaseSpinLock`, `InterlockedIncrement` twice), `xhci_dbg.c` 7 (`KeRaiseIrql`, `KeLowerIrql`, `InterlockedExchange`, `InterlockedIncrement`, `WRITE_PORT_UCHAR`, `DbgPrint`, `KeGetCurrentIrql`), `xhci_init.c` 2 (`KeStallExecutionProcessor`), `xhci_pci.c` 4 (`READ_REGISTER_ULONG`, `WRITE_REGISTER_ULONG`, `KeStallExecutionProcessor` twice) | 0 | 0 |
| Operating-system or usbport types in code | 79 uses of `KSPIN_LOCK`, `KIRQL`, `MPSTATUS`, `USBPORT_*`, `NTSTATUS` and similar, in 12 files (`xhci_init.c` 21, `xhci_xfer.c` 16, `xhci_cmd.c` 13, `xhci_xpipe.c` 9, `xhci_ctx.c` 4, `xhci_dbg.c` 4, `xhci_evt.c` 4, `xhci_port.c` 3, `xhci_pci.c` 2, `xhci_log.c`, `xhci_stage.c`, `xhci_topo.c` 1 each) | 0 | `OS_IRQL` and `OS_EVENT` are abstracted; the scalar types are NT's in the driver build and the harness's own in `USB_HARNESS` |
| Calls through the abstraction | 14 `HcdSvc*` call sites in the core files, plus the `xhci_hw.h` call-outs | 116 calls to 19 functions (`kfree` 28, `vphys` 16, `mdelay` 14, `kmalloc` 11, `kprintf` 11, `kmalloc_align` 9, the rest fewer) | 97 calls: 44 to 14 `Os*` functions, 53 to 8 `Usb*` functions of the portable core |
| Per-function calling context stated | yes, in NT terms: 227 `IRQL` statements in the core headers, 73 of them in `xhci.h` | no | no; `usbos.h` marks `OsSleepMs` and `OsEventWait` "worker context only" |

Reading: WINUSB's `xhci.c` meets the defining rule as it stands. WINUSB 1.4's `hcxhci.c` meets it once its scalar types come from a header of this repository's own instead of `ntddk.h`, which `USB_HARNESS` already shows is possible. xHCI98's core meets it only after its 17 direct calls move behind `src/include` services, its types header stops including `ntddk.h`, and the 79 uses of DDK and usbport types and the `XHCI_EXTENSION` state are replaced by types of the contract.

## 3. Feature coverage by xHCI specification area

Present: the candidate does it. Partial: it does part, said which. Absent: not done. "Search" means the row rests on a search of the source, not on reading the function.

| Area | xHCI98 | WINUSB (`src/core/xhci.c`) | WINUSB 1.4 (`src/hcxhci.c`) |
|---|---|---|---|
| Capability parsing | Present: `xhci_caps.c` (extended-capability walk over a caller-supplied reader, root-port classification by protocol), `XhciDeriveControllerInfo` (`xhci_init.c`) | Present: `xhci_start` (offsets, CSZ, MaxSlots, MaxPorts, MaxPSASize) | Present: `XhciStart` |
| Legacy handoff (USBLEGSUP) | Present: `xhci_init.c` "BIOS handoff" (`source-files.md`) | Present: `bios_handoff` (BIOS semaphore, 1 s wait, forced take, SMIs off) and `bios_release` (gives the controller back at stop), also `xhci_early` before any driver starts | Present: `XhciHandoff` (1 s wait, forced take, SMIs off); no give-back |
| Supported Protocol capability | Present: `xhci_caps.c` | Present: `read_protocols` (major revision per port) | Present: `XhciHandoff` (`PortProto`) |
| PSI (protocol speed IDs) | Present: `xhciProtocolRate` (`xhci_caps.c`), qemu flavour's PSI override | Absent: the PSIV is read from `PORTSC` and reused in the Slot Context (`fill_slot`, `rh_status`) but the PSI table is not read | Partial: PSI read for the link rate only (`XhciHandoff`, `SsGbps`; `XhciLinkRate`) |
| Reset and initialisation | Present: `xhci_init.c` (`XhciInitController`), the 0.96 floor in `xhci_caps.c` | Present: `xhci_start` (CNR wait, halt, HCRST, 1 ms after reset for Intel) | Present: `XhciStart` (CNR wait, halt, HCRST, 2 ms) |
| Scratchpad | Present: `xhci_init.c`, layout in `xhci_mem.c` | Present: `xhci_start` | Present: `XhciStart`; array above a page from `OsDmaAlloc` |
| DCBAA | Present: carved from one common buffer whose layout `xhci_mem.c` computes and checks (design record 04 of xHCI98) | Present: 2,048 bytes from the pool | Present: 2,048 bytes from `UsbDmaAlloc` |
| Command ring | Present: 64 TRBs (`XHCI_CMD_RING_TRBS`, `xhci.h`); one command in flight with a per-command generation (`xhci_cmd.c`) | Present: 256 TRBs, one segment (`RING_TRBS`) | Present: one 256-TRB segment (`RingInit(&x->Cmd, 1)`) |
| Command timeout and abort | Present: timeout 5,000 ms and abort wait 5,000 ms (`XHCI_COMMAND_TIMEOUT_MS`, `XHCI_COMMAND_ABORT_MS`, `xhci_hw.h` lines 1086-1087); the abort ladder Command Abort, then Command Stop, then controller reset (`xhci_cmd.c`; frozen-miniport architecture page); Command Ring Stopped matched to the aborted TRB (`XhciRingStopAbandoned`, `xhci_ring.c`) | Partial: 2,000 ms busy wait (`command`); no abort, the TRB stays on the ring | Partial: 2,000 ms (`CMD_TIMEOUT_MS`) wait on an event (`XhciCommand`); no abort |
| Event ring | Present: one segment of 256 TRBs in the common buffer or 1,024 TRBs in a block of its own (`XHCI_EVENT_RING_TRBS`, `XHCI_EVENT_RING_BIG_TRBS`; the choice `XhciEventRingPick`, `xhci.h` lines 390-420) | Present: one segment of 1,024 TRBs (`EVT_TRBS`); ERDP rewritten at least every 64 polls (`process_events`) | Present: one segment of 256 TRBs (`EVENT_TRBS`) |
| ERST segments, multiple interrupters | Absent: one segment, interrupter 0 (`xhci_init.c` lines 419-442; `xhci.h` line 2989) | Absent: one segment, interrupter 0 | Absent: one segment, interrupter 0 |
| Transfer rings: segments and Link TRBs | Partial: one segment per ring, 64 TRBs pooled (`XHCI_POOL_RING_TRBS`, `XHCI_EP0_RING_TRBS`), a 1,024-TRB ring for streams (`XHCI_STREAM_BIG_RING_TRBS`, `xhci_stream.h` line 158); Link TRB and segment legality (`XhciTrbLink`, `XhciSegmentUsable`, `xhci_ring.c`) | Partial: one segment, 256 TRBs (1,024 for isochronous), Link TRB with toggle (`ring_init_n`, `ring_put`) | Present: up to 4 segments chained by Link TRBs, the last with Toggle Cycle (`RingInit`, `RingPutEx`; `BULK_SEGS`, `ISO_SEGS` = 4) |
| Ring expansion | Absent (search) | Absent | Absent: segments fixed at open |
| Control transfers | Present: `xhci_xfer.c` | Present: `start_xfer` (Setup, Data, Status) | Present: `XhciSubmit` |
| Bulk and interrupt transfers | Present: `xhci_xfer.c`, the wide list up to 513 data TRBs (`XHCI_XFER_MAX_WIDE_DATA_TRBS`, `xhci_xfer.h` line 253) | Partial: one TD in flight per pipe with a software queue (`xhci_submit`, `finish`); at most 15 TRBs per TD (`start_xfer`) | Present: several TDs queued per ring, a TD published by one cycle-bit flip (`RingPutEx` with `Hold`, `RingRelease`); capacity checked (`RingCapacity`) |
| Isochronous transfers | Present: `xhci_xfer.c` (TD builders), `test_iso`; a request larger than an empty 64-TRB ring is refused (frozen-miniport architecture page; not checked against 3.6.0.0) | Present: one Isoch TRB per packet, SIA, scheduled ahead by time, late-packet accounting (`xhci_iso_start`, `xhci_iso_service`, `iso_event`) | Present: one TD per packet, SIA, split at a 64 KB line into Isoch plus Normal TRB, per-packet status (`IsoSubmit`, `IsoEvent`, `IsoFinish`) |
| Streams | Partial: primary arrays only, LSA = 1, 4 to 32 entries, no secondary arrays (`xhci_stream.h` lines 7-8, 45-52; `xhci_stream.c`); controller lists for stream cancel (`XhciStreamDequeueAvoid`) | Partial: a primary array of 4 entries and stream 1 only (`xhci_pipe_open`); off on listed Etron and Fresco Logic controllers (`broken_streams`) | Partial: a primary array up to 32 streams, LSA set, no secondary arrays (`XhciStreamsOpen`); `XHCI_MAX_STREAMS` 32 |
| Halt and stall recovery | Present: RESET_PIPE's steps and verdict (`xhci_pipe.c`), ring ownership across an interface switch (`xhci_own.c`), Reset Endpoint with TSP (`XHCI_TRB_TSP`, `xhci.h` line 98) | Partial: Reset Endpoint then Set TR Dequeue, run at the next submit (`recover_halt`, `xhci_clear_halt`) | Partial: Stop or Reset Endpoint by the endpoint state in the output context (`StopEp`), Set TR Dequeue past everything (`SkipRing`), pipe reset by drop and re-add (`XhciPipeReset`) |
| Stop Endpoint and cancel | Present: `xhci_cmd.c`, `xhci_pipe.c` (`XhciPipeCancelPick`) | Present: `xhci_cancel`, `xhci_iso_stop` | Present: `XhciCancel` |
| Device slots | Present: Enable and Disable Slot (`hcd_enum.c`, `xhci_strict.c` precondition table) | Present: up to 63 slots (`xhci_dev_init`, `xhci_dev_free`) | Present: up to 64 slots (`XhciDevInit`, `XhciDevFree`) |
| Address Device with BSR | Present: BSR and non-BSR (`xhci_ring.c`, `hcd_enum.c`; search) | Absent: no BSR | Absent: `TRB_BSR` defined (line 95), not used |
| Context size 32 and 64 | Present: `xhci_ctx.c`, `XHCI_CONTEXT_SIZE_LARGE` | Present: `csz` | Present: `CtxSize` |
| Evaluate Context | Present: `xhci_ctx.c` | Present: EP0 max packet (`xhci_dev_update`); hub fields through Configure Endpoint with the slot context alone | Present: `XhciDevUpdate` |
| Hubs: TT, MTT, TT think time | Present: `xhci_topo.c`, `xhci_ctx.c`, `hcd_hub.c` | Present: `fill_slot` | Present: `FillSlotCtx` |
| Route strings | Present: `xhci_topo.c` (xHCI98 design record 02) | Present: computed in `usb.c` line 648, written in `fill_slot` | Present: computed in `usbcore.c` line 1181, written in `FillSlotCtx` |
| SuperSpeed hub depth and hub class | Present: `xhci_sshub.c` (0x2A descriptor, port decision, hot or warm hub-port reset), `hcd_sshub.c` | Present: SET_HUB_DEPTH and the 0x2A descriptor in `hub.c` line 126-127 | Present: set hub depth in `usbhub.c` (line 172) |
| USB 3.x speeds, SuperSpeedPlus | Present: PSI-based rates, a downstream SuperSpeedPlus rate's speed ID (`xhci_sshub.c`) | Partial: PSIV above 4 reported as `USB_SSP` (`rh_status`) and reused on the root port | Partial: speed IDs 4 to 7 reported as SuperSpeed (`XhciPortSpeed`); Slot Context written with speed ID 4 for every SuperSpeed device (`XhciSpeedId`) |
| Port state machine and warm reset | Present: `PORTSC` builders (`xhci_port.c`), USB3 link state machine and stuck-link quirk (`xhci_link.c`), per-port enumeration machine (`xhci_enum.c`) | Partial: reset or warm reset with a 500 ms poll (`rh_reset`); an enabled USB3 port is taken as trained | Partial: reset or warm reset, 500 ms, then a PED wait for USB3 (`XhciPortReset`) |
| U1, U2, LPM | Absent: "U1/U2 are never enabled" (`xhci_enum.c` line 43) | Absent | Absent |
| Suspend, resume, Save and Restore State | Present: `xhciSaveState` (`xhci_init.c` line 3157), `XhciSuspendController`, `XhciResumeController` (lines 3719, 3846); selective suspend (`xhci_susp.c`); reinitialise on resume for listed controllers (quirk Q3) | Absent in `xhci.c` | Absent in `hcxhci.c`; device-level sleep handling in `usbsleep.h` not read |
| 64-bit addressing (AC64) | AC64 recorded and unused (`xhci_init.c` line 5089); high halves written as zero (`xhci_pci.c` line 68) | High halves written as zero; AC64 not read | High halves written as zero; stale high halves left by firmware zeroed before reset (`XhciStart`, lines 655-671) |
| MSI, MSI-X, line interrupt, polling | Present: line interrupt, MSI and MSI-X on Vista and 7 (`xhci_msi.c`), mode 4 (`xhci_msg4.c`), polled delivery (`xhci_poll.c`, xHCI98 design record 15) | Partial: line interrupt when the IRQ is unshared and level-triggered, else polling (`usb_irq_setup`, `usb.c` line 202); MSI and MSI-X turned off (`pci.c` line 813) | Partial: polling by default, line interrupt when `UseInterrupts` is set (`XhciStart` line 635; `ntmain.c` `Isr`); MSI not found (search) |
| xHCI 0.96 against 1.0 and later | Present: the 0.96 floor and the forms below 1.0 (`xhci_caps.c` line 1025; `XhciTdSizeFormOf`, `xhci.h`); the event ring held small below 1.0 (`XHCI_EVT_PICK_HELD`) | Absent: TD Size always in packets | Partial: TD Size in KB below 1.0 (`XhciSubmit`, lines 1395-1399) |
| Error recovery (host system error, halt, reset) | Present: in-place recovery (`XhciRecoverController`, `xhci_init.c` line 4110; xHCI98 design record 07), tolerance (`xhci_tol.c`, record 17), retry of a failed controller (`xhci_retry.c`, record 38) | Absent: HSE not read | Partial: HSE acknowledged (`XhciInterrupt`), Host Controller Event logged (`XhciPoll`); no reset in `hcxhci.c`; release only when halted (`XhciRelease`) |
| Debug and logging | Present: log ring (`xhci_log.c`), counters (`xhci_counters.h`), snapshot (`xhci_snap.c`), query answer (`xhci_qry.c`), port 0xE9 trace in the qemu flavour (`xhci_dbg.c`), fault injection (`xhci_inj.c`), strict mode (`xhci_strict.c`) | Partial: `kprintf`, `DBG` | Partial: `UsbLog` with levels |
| Debug Capability (DbC) | Absent (search) | Absent | Absent |

Vendor quirks each handles:

| Controller | xHCI98 (`src/xhci_quirk.c`, values Q1 to Q16 and `XhciStreamDequeueAvoid`) | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| Fresco Logic FL1000, FL1009, FL1400 | MSI avoided (Q1: 1B73:1000, 1400); streams off (Q2: 1000, 1009); slow halt (Q8: 1000) | streams off (1B73:1000, 1009, 1100; `broken_streams`) | - |
| Fresco Logic FL1100 short packet reported as success with a residue | not established by this reading (FL1100 named in `xhci_cmd.c` line 1792 and `xhci_tol.c` line 185 for other behaviour) | the TD ends at the short TRB (`handle_event`, line 356) | turned into Short Packet (`HandleTransferEvent`, lines 1474-1479) |
| Etron EJ168, EJ188 | streams off (Q2), reinit on resume (Q3), Etron host (Q14a, Q14c) | streams off (1B6F:7023, 7052) | - |
| VIA, Zhaoxin, ASMedia, AMD, TI, Renesas, others | VIA 3432, ASMedia 1042 and 17CD:0200 streams off; AMD 15E5, Renesas 1912:0015, 1DB7:DC27, ASMedia 3042, Zhaoxin 9202 reinit on resume; AMD 145C, 15E0, 15E1, 43BB halt delay (Q7); ASM1042A flow control (Q9); TI TUSB73x0 interval cap (Q10); VIA VL805 and Zhaoxin ring pad (Q13); AMD Raven2 (Q16) | Renesas 1912 without firmware: a log line (`xhci_start`) | Renesas uPD720201/202 stale 64-bit bases zeroed (`XhciStart`) |
| Intel | Panther Point, Lynx Point-LP, Wildcat Point-LP shutdown (Q4, Q5); Cherryview, Sunrise Point, Apollo Lake stuck link (Q12); 8086:1E31 stream cancel (`XhciStreamDequeueAvoid`); EHCI-to-xHCI switchover (`xhci_psw.c`); PCH PIRQ routing (`xhci_pirq.c`) | 1 ms after HCRST (`xhci_start`); EHCI-to-xHCI routing (`usb_route_intel`) | EHCI-to-xHCI routing with three modes (`IntelRouteToXhci`) |
| Firmware polling the controller | - | ERDP rewritten every 64 polls for a BIOS that still polls (SeaBIOS) (`process_events`) | - |
| Doorbell after completion | - | - | rung again when a transfer is queued behind a completed one (`HandleTransferEvent`, lines 1538-1541) |

`src/hcd_quirk.c` (778 lines, xHCI98's DDK side) was not read; it may hold more.

## 4. Concurrency and calling context

| | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| Locks | one controller lock per controller, a spin lock word reached by `HcdSvcControllerLock` and taken in `xhci_cmd.c` (lines 134-139); xHCI98 design record 05 | none in `xhci.c`; `irq_save` is used in `pci.c` and elsewhere, not in `xhci.c` | one global lock for every controller (`OsLock`, a spin lock in `ntos.c` line 597) |
| What runs at interrupt time | the ISR proves ownership and carries nothing forward; the DPC drains the event ring (`xhci_evt.c`; `source-files.md`) | `xhci_irq` reads and acknowledges `USBSTS` and `IMAN` and sets `hc->pending` (lines 426-435) | `XhciInterrupt` reads and acknowledges `USBSTS` and `IMAN`, without the lock (lines 1595-1610); the ISR queues a DPC (`ntmain.c`) |
| Deferral | the DPC and a PASSIVE-level controller thread (`hcd_enum.c`); a command is issued and returns, with a software-owned timeout armed by `HcdSvcArmTimer` (`xhci_cmd.c` head comment, line 20) | everything runs from the poll: the timer and DOS idle interrupts in DOS, every 10 ms in the VxD (`MANUAL.md`, architecture); a command busy-waits and drains events inline, completing transfers from inside `command` | `XhciPoll` runs under the global lock from `UsbPollAll` (`usbcore.c` lines 141-158), called from the DPC or the worker; a command blocks the worker on an event (`XhciCommand`) |
| How calling context is stated | in NT terms on each function: "IRQL: any (pure)", "IRQL: <= DISPATCH_LEVEL on entry" (227 statements in the core headers) | not stated | for two services in `usbos.h` ("worker context only"); not on `hcxhci.c`'s functions |

This repository requires every function to state its context in terms of the contract, not of one operating system (`AGENTS.md`). xHCI98's statements are complete but are in NT terms and need restating; the other two need writing.

## 5. Memory model

The rule here: do not assume physical addresses above 4 GB are usable.

| | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| Controller structures | one common buffer whose layout `xhci_mem.c` computes and checks before use, from `IoGetDmaAdapter` with `Dma32BitAddresses` (`hcd_dma.c` line 304), checked whole below 4 GB (`hcd_dma.c` line 156) | one physically contiguous pool; `vphys` and `pvirt` are a fixed offset (`winlib.c` lines 295-303); `kmalloc_align` never crosses 4 KB when the size fits | `UsbDmaAlloc`, a size-class allocator of 32 to 4,096 bytes over contiguous pages, every block aligned to its class and inside one page (`dmapool.c`); pages from `OsDmaAlloc`, "below 4 GB" (`usbos.h`; `MmAllocateContiguousMemory` with the highest address 0xFFFFFFFF, `ntos.c` lines 358-360) |
| Transfer data | staged through buffers the driver owns, copied through 64 KiB window MDLs (`hcd_stage.c`; pure half `xhci_stage.c`) | must already be pool memory: `start_xfer` takes `vphys(t->buf)`; the block layer has a 64 KB bounce buffer (`core.h`, `bounce`) | page lists given to the controller, no copying (`UsbXferPhys`; `README.md` line 291) |
| Physical address width in the code | 32-bit (`ULONG`) | 32-bit (`u32`) | 32-bit (`ULONG`) |
| 64 KB TRB boundary | checked in the builders (`xhci_mem.c`, `xhci_xfer.c`) | `start_xfer` splits at 64 KB lines | `TdTrbCount`, `IsoSubmit` split at 64 KB lines |

None of the three uses an address above 4 GB. All three would meet the rule as written.

## 6. Tests that come with each

| | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| Host tests of the xHCI code | 40 suites, 69,688 lines (section 2.1), run by `test/run-host-tests.cmd` with MSVC 6.0 under `XHCI_HOST_TEST`, and also built for amd64 layouts with WDK 7.1 | none | none |
| Harness or emulator | the qemu flavour (`chk_qemu`) with fault injection (`xhci_inj.c`), PORTSC injection hooks (`xhci_pci.c`) and the port 0xE9 trace | QEMU with SeaBIOS and the user's own disk images; `src/tests/qemu/uredir.py` emulates devices QEMU lacks (`MANUAL.md`, "Tests") | a bare-metal QEMU kernel running the portable core (`harness/`, gcc `-m32 -ffreestanding`, `-DUSB_HARNESS`), driven over COM1 by `test/runall.sh` and the `test/*.py` scripts; QEMU patches in `test/qemu` |
| What its own documents say about real hardware | real machines listed with their controllers: Intel 7-series to 400-series laptops of the owner, community desktops and a VMware guest (`docs/contributing/target-standing.md`, "The machines") | "the drivers were verified in QEMU and by code review"; the fixes for particular hardware "were written from the Linux drivers and the datasheets" (`MANUAL.md`, "Known limitations") | "Support for every device and OS, and on physical hardware, is not verified" (`README.md` line 22-24); "All results below come from QEMU guests and the bare-metal harness" (`RELEASE-1.3-STATUS.md`); for NT, "Real hardware: an Intel i7-3770 system" (`README.md` line 1187) |

## 7. Constraints from this repository's targets

The core must build, in C with no C runtime and with no 16-bit build (maintainers: "No, 32-bit only"), as 32-bit flat code on x86 and as native 64-bit code for amd64 with device addresses still 32-bit (the reading in "Decided"), with MSVC 6.0 and the Windows 2000 DDK, MSVC 6.0 and the NT 4.0 DDK (maintainers: "MSVC 6.0 + NT 4.0 DDK"), WDK 7.1 for amd64, and Open Watcom 2 at its pinned snapshot (DOS protected mode and VxD).

| | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| Builds today with | MSVC 6.0 and the Windows 2000 DDK; WDK 7.1 amd64; MSVC 6.0 for the host suites | Open Watcom v2 `wcc386 -mf` (flat 32-bit), for the DOS core and the VxD; `-bt=nt` for its WDM pieces (`build.sh` lines 55-84, 165) | MinGW-w64 i686 (`build/ntbuild.sh`, `-std=gnu89`) and x86_64 (`build/wdmbuild.sh`), which built the 1.1 and 1.2 binaries; gcc for the harness. A release path with the NT 4.0 DDK and Visual C++ 4.0 is described (`README.md` 1048-1067; `src/SOURCES`) and built the 1.0 binaries; that the 1.3 source builds that way is not established: `src/usbcore.c` line 1376 defines a variadic macro outside any conditional, and line 1387 has GCC inline assembly under `USB_WDM` |
| Not tried with | Open Watcom, MSVC 6.0 with the NT 4.0 DDK | MSVC 6.0 (either DDK), WDK 7.1 | Open Watcom, MSVC 6.0, WDK 7.1 |
| Model | flat 32-bit and amd64 | flat 32-bit only; DOS runs the core in protected mode from an XMS block (`WINUCORE.BIN`, `MANUAL.md`) | flat 32-bit and amd64 |
| 16-bit build of the xHCI code | none; none is wanted (maintainers: "No, 32-bit only") | none | none |
| Compiler extensions on the xHCI path | `__stdcall` (`NTAPI`) and `unsigned __int64` under `_WIN64` in `xhci_compat.h`; four further uses in `xhci_dbg.c`, two in `xhci_hub.h`, one in `xhci_cmnet.h` (search for `__int64`, `__asm`, `#pragma`, `__inline` and similar) | Watcom `#pragma aux` inline assembly for port I/O, `cli`, `cpuid`, `rdmsr`, `wbinvd`, `clflush` (`core.h`); `unsigned long long` typedefs (`core.h`, `u64`, `s64`); variadic macros with `__VA_ARGS__` (`DBG`, `DBG2`, `core.h`), which `xhci.c` uses once | none in `hcxhci.c`; `unsigned long long` for `ULONGLONG` in the harness branch of `usbos.h` |
| 64-bit integer types in the xHCI code | 64-bit sums carried by hand in `xhci_xstat.c` (`source-files.md`) | none in `xhci.c` | none in `hcxhci.c` |
| C runtime | none: no `memset`, `memcpy` or `Rtl*Memory` call in the core (search) | the core's own `memset` and `memcpy` (`winlib.c`), named as the C library's | the core's own `UsbMemSet`, `UsbMemCpy` |
| Language | C89, stated in the file heads | C; `__VA_ARGS__` is C99 | C89 style; `-std=gnu89` |

Notes on the toolchains, which this reading did not test: MSVC 6.0 has no `long long` and no variadic macros, so WINUSB's `core.h` as written does not serve it; `#pragma aux` is Watcom's alone. xHCI98's core has not been compiled by Open Watcom or with the NT 4.0 DDK.

A source search does not settle any of this; calling conventions, compiler-generated runtime helpers and pointer and layout differences show only in a build. The acceptance of a core on the toolchains is therefore:

- **A compile-and-link check** of the files that arrive, on each of the four toolchains above, recorded in `docs/testing/` with the compiler versions (roadmap, Phase 6).
- **Sizes recorded:** code, data and BSS of each object; the size of the controller state; the DMA memory a controller needs; and the deepest stack, since the DOS embedder runs the core on a small private stack (record 0005, section 3). Source line counts do not establish fit in DOS.
- **The constructs to watch,** found by reading: xHCI98's `ULONG_PTR`, `unsigned __int64` under `_WIN64` (`xhci_compat.h` lines 45-48); the 71 layout assertions of `xhci_usbport.h` (lines 1009-1239), written for x86 and amd64 layouts; four `__asm` blocks in `xhci_dbg.c` (lines 166-207), relevant only if that diagnostic flavour is kept; and the identifier lengths each compiler treats as significant, checked with the compilers rather than assumed.

## 8. What each has that the others lack

Each is a candidate to carry: as a fact now, or as code on the basis recorded in `docs/legal-provenance.md`. Those the older systems need come with the older systems' phases (maintainers: "With the older systems' phases"); the rest are improvements after the parity release.

| Candidate | Unique strengths |
|---|---|
| xHCI98 | the decide-and-act split with every pure file built on the build host; 69,688 lines of host tests over the controller code; the command abort ladder and the Command Ring Stopped match; in-place controller recovery, tolerance and the failed-controller retry; Save and Restore State and selective suspend; the 0.96 floor and its forms; MSI and MSI-X, mode 4 and polled delivery with its watcher; fifteen Linux-derived quirk values with id lists; Intel switchover and PCH PIRQ routing over caller-supplied accessors; Address Device with BSR; strict mode's command precondition table; fault injection; the log ring, counters and snapshot; readings on real machines |
| WINUSB | an xHCI core that already has no operating-system dependency and already runs in DOS, in Windows 3.x enhanced mode and as a Windows 9x VxD; a single-threaded polled execution model; BIOS give-back at stop (`bios_release`) and handoff before any driver starts (`xhci_early`); the ERDP rewrite against a BIOS that still polls; the register window sized to reach the extended capabilities (`map_len`); isochronous scheduling by time with late-packet accounting; the Renesas firmware-less diagnosis |
| WINUSB 1.4 | an abstraction (`usbos.h`) with a second, bare-metal implementation (`harness/os.c`) that runs the xHCI code on QEMU without an operating system; a release path with the NT 4.0 DDK and Visual C++ 4.0 that built its 1.0 binaries (section 7); multi-segment transfer rings and several queued TDs with a single cycle-bit publish; zeroing of stale 64-bit base registers before reset (Renesas); streams up to 32 with per-stream pipes; isochronous packets split at 64 KB lines; the doorbell rung again behind a completion |

## 9. Options

| Option | What it means | Cost | Risk |
|---|---|---|---|
| A. Start from xHCI98's core | `src/xhci` and, as first drafted, `src/common` are xHCI98's 25 and 12 files (the decision places the 12 one by one instead), made to meet the defining rule; the 9 Windows-meaning files go to rdc-usb-windows | the 17 direct calls in `xhci_cmd.c`, `xhci_dbg.c`, `xhci_init.c`, `xhci_pci.c` move behind `src/include`; `xhci_compat.h` becomes a types header with no `ntddk.h`; `XHCI_EXTENSION`, the 79 uses of DDK and usbport types and the usbport-shaped inputs (`xhci_usbport.h`) are replaced by contract types; 227 context statements are restated in contract terms; Open Watcom and NT 4.0 DDK builds are made to work | the largest body to move (about 40,000 lines of `.c` into this repository); the core's design assumes a lock taken at raised level, a DPC and a thread, which the DOS and VxD hosts must supply in the contract's terms; size of the image in DOS; nothing of it has run outside Windows |
| B. Start from WINUSB's `xhci.c` | the 1,155 lines are the xHCI core; xHCI98's behaviour is added to it for parity | small to move; already meets the rule; already builds with Watcom | parity needs almost every row of section 3 that xHCI98 has and WINUSB lacks, written again; that is not "xHCI98's code across as it stands" (rdc-usb-windows roadmap, "No behaviour beyond xHCI98's"); no host tests; `core.h`'s Watcom pragmas, `long long` and `__VA_ARGS__` do not build with MSVC 6.0 |
| C. Start from WINUSB 1.4's `hcxhci.c` | the 1,814 lines are the xHCI core; xHCI98's behaviour is added to it | small to move; types header only to meet the rule; its 1.0 binaries were built with the NT 4.0 DDK and Visual C++ 4.0 (section 7) | the same parity gap as B; one global lock and a blocking command wait shape every caller; no host tests of the xHCI code |
| D. xHCI98's core as the base, in an order | A, with the fixed arrival order kept: WINUSB's `xhci.c` serves DOS and Windows 9x until xHCI98's core builds and runs there | A's cost, plus keeping two xHCI cores for a time | two cores for a time, which the layout (one folder per controller) does not foresee. The fixed order it served is dropped (maintainers: "Any order, core by core") |

## 10. The decision, and what it asks

**Decided: xHCI98's core is the base of `src/xhci`** (maintainers), which is option A without the blanket placement of its "not xHCI-specific" files in `src/common`: the common foundation is WINUSB 1.4's (section "Decided"; record 0005), and xHCI98's engine reaches it through an adapter.

The reasons the comparison gave, kept as the record of why:

1. Parity. rdc-usb-windows's roadmap measures parity against xHCI98 3.6.0.0 and says the parity phases bring xHCI98's code across as it stands, with no behaviour beyond xHCI98's. Only xHCI98's core does that without writing its behaviour again.
2. Coverage. Of the areas in section 3, xHCI98 is present or partial in every one except ERST segments and multiple interrupters, ring expansion, U1/U2/LPM and DbC, which none of the three has; its partial rows are transfer-ring segments (one per ring, where WINUSB 1.4 chains four) and streams (primary arrays only, as in the other two). WINUSB and WINUSB 1.4 are partial or absent in command abort, error recovery, Save and Restore State, BSR, MSI and most quirks.
3. Tests. xHCI98 brings host suites for the files that would come; this repository requires host tests for new logic, and neither other candidate has any for its xHCI code.
4. Shape. xHCI98 already separates deciding from acting and builds its pure files without the DDK. Its command engine issues and returns, with the timeout owned by software (`xhci_cmd.c` head comment), which does not need a blocking wait. This is reasoning, not a test.

**What the base brings that is not in its 46 core files.** xHCI98's controller behaviour lives partly on its operating-system side, and preserving it means accounting for that side, not only moving `src/xhci_*`:

| Behaviour | Where it is in xHCI98 | What the adapter or the contract must carry |
|---|---|---|
| Driving enumeration: the port's state machine fed connect and disconnect, each action carried out and waited for, its outcome fed back | `hcd_enum.c` (8,844 lines) on the controller thread, over the pure machine of `xhci_enum.c` (`hcd_enum.c` lines 1-25) | the work-context driver of the machine, on the common foundation's work entry (record 0006, choice 1) |
| The hub class inside the bus: bring-up order, port power, status-change pipe, teardown | `hcd_hub.c` (2,013), and the SuperSpeed half `hcd_sshub.c` (827), over the pure `xhci_hub.c` and `xhci_sshub.c` | the same, with the hub's slot context kept in `src/xhci` |
| SELECT_CONFIGURATION, ABORT_PIPE and RESET_PIPE with their command steps (Configure Endpoint, Stop Endpoint, Set TR Dequeue, Reset Endpoint) | `hcd_cfg.c` (7,760), served by the thread | the pipe open, close, abort and reset operations of the common ops table, implemented in `src/xhci` |
| The command watchdog's one-shot timer: copied context, a superseding arm, refusal reported, callback at deferred level, drained at stop | `HcdSvcArmTimer` (`hcd_svc.c` 500-585), `HcdTimersDrain` (587) | record 0006, choice 5 |
| Polled delivery: after each doorbell, the poller's promotion and a peek | `HcdSvcDoorbell` (`hcd_poll.c` 488-530) | record 0006, choice 5 and the service table |
| Failure: interrupts masked, the controller declared failed, deferred reset debt, the reason, slot, port and place recorded, the thread woken | `HcdSvcRequestResetWhy` and kin (`hcd_svc.c` 745-807) | record 0006, choice 7 |
| DMA that could not be stopped: the block kept, and staging admission closed | `HcdSvcDmaNotStopped` (`hcd_svc.c` 849-862) | record 0006, choices 6 and 8 |
| Staging of every client transfer through driver-owned memory, where the setting turns it on (off by default) | `hcd_stage.c` and the pure `xhci_stage.c` | record 0006, choice 6 |

The adapter between xHCI98's engine and the common foundation is named as work in record 0005 ("The adapters"), with the files on each side.

**The risks that remain,** for record 0006 and the roadmap:

- Whether xHCI98's lock, timer and deferral model can be written in contract terms that a single-threaded polled DOS host and a VxD host can implement (record 0006, choices 3, 4 and 5).
- Whether xHCI98's core builds with Open Watcom 2 and with MSVC 6.0 and the NT 4.0 DDK; it has not been tried (section 7; roadmap, Phase 6).
- The image size of xHCI98's core in DOS and in the VxD (section 7).

## 11. Questions for the maintainers

Answered and entered in "Decided": which candidate is the base, whether a 16-bit build is required and the reading of the answer, when the older systems' behaviour arrives, the command timeout, and that xHCI98's core files arrive here first as the unadapted candidate. Still open:

1. Does WINUSB's `xhci.c` serve the older systems for a time, until xHCI98's core runs there? With the fixed order dropped, nothing requires it; if it does, does it sit in `src/xhci` beside xHCI98's core or in a place of its own until it is retired? Answered: no (maintainers: "No, interim core covers it (Recommended)"), `docs/roadmap.md`, question 5: the interim xHCI core (record 0011, `src/xhci-interim`) serves DOS and the Windows 95 driver until xHCI98's engine reaches them.
2. Do the nine files that are free of the DDK but Windows in meaning (`xhci_usbdx.c`, `xhci_msi.c`, `xhci_msg4.c`, `xhci_hlpr.c`, `xhci_silent.c`, `xhci_regsrc.c`, `xhci_dname.c`, `xhci_qry.c`, `xhci_acpi.c`) stay in rdc-usb-windows, or come here? Answered: they stay in rdc-usb-windows (maintainers: "Stay in rdc-usb-windows (Recommended)"), `docs/roadmap.md`, question 6: they mean nothing to DOS; the engine move takes `xhci_hlpr` and `xhci_msi` out of `candidate/xhci98` or marks them unused there.
3. Do WINUSB 1.4's multi-segment rings and stale 64-bit base zeroing, and WINUSB's isochronous scheduling, enter the improvements after parity as candidates? (BIOS hand-back and the ERDP rewrite against a polling BIOS, if the older systems need them, come with the older systems' phases by the decision.) Answered: yes, as candidates (maintainers: "Yes, as candidates (Recommended)"), `docs/roadmap.md`, question 7 and task 4.11: each needs a design record of its own before any work; none is committed.

## 12. How the counts were taken

From the root of each tree, with a POSIX shell (xHCI98 at commit 044021d01, `external/WINUSB` at 931b07f, `external/USBNT` at bf571d2).

- Lines: `wc -l` over the files named.
- xHCI98 operating-system headers: `grep -nE '#\s*include\s*<(ntddk|wdm)\.h>' src/xhci_*.c src/xhci_*.h src/xhci.h src/xhci98_*.h`.
- xHCI98 direct calls: `grep -nE '\b(Ke[A-Z]|Ex[A-Z]|Io[A-Z]|Mm[A-Z]|Hal[A-Z]|Rtl[A-Z]|Zw[A-Z]|Ob[A-Z]|Ps[A-Z]|Po[A-Z]|Dbg[A-Z]|READ_REGISTER_|WRITE_REGISTER_|READ_PORT_|WRITE_PORT_|Interlocked[A-Z])\w*\s*\(' src/xhci_*.c`, with lines inside comments removed by reading.
- xHCI98 DDK and usbport types: `grep -cE '\b(KSPIN_LOCK|KIRQL|MPSTATUS|PUSBPORT_\w+|USBPORT_\w+|NTSTATUS|PDEVICE_OBJECT|PIRP|PMDL)\b' src/xhci_*.c`.
- xHCI98 service calls: `grep -oE '\bHcdSvc\w+\(' src/xhci_*.c`.
- xHCI98 context statements: `grep -c IRQL src/xhci_*.h src/xhci.h`.
- WINUSB calls: `grep -oE '\b(plat_\w+|mdelay|udelay|kprintf|DBG|kmalloc_align|kmalloc|kfree|vphys|pvirt|cpu_pause|usb_map|usb_irq_setup|usb_new_hub|usb_add_hc|usb_iso_late|pci_\w+|memset|memcpy)\(' src/core/xhci.c | sort | uniq -c`.
- WINUSB 1.4 calls: `grep -oE '\b(Os|Usb)[A-Z]\w*\(' src/hcxhci.c | sort | uniq -c`.
- The same direct-call pattern over `src/core/xhci.c` and `src/hcxhci.c` finds none.
