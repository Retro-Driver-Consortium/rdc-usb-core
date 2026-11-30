# 0008 - WINUSB 1.4's UHCI, OHCI and EHCI code built as cores: the foundation extracted from `usbcore.c`

**Status: Agreed under the maintainers' blanket decision (maintainers: "Existing and future"; roadmap task 2.1). Steps 1 to 7 of section 7 are made (section 10); step 7's runs are recorded in `docs/testing/usbnt-harness-first-reading.md`.**

[Record 0087](0087-snapshot-arrival-provenance.md) gives the live
snapshot and file-hash policy. Source revisions and comparison
commands below describe the historical work.

Record 0085 retired the candidate and mirror-based checks described here.
The source pins, hashes and range evidence are in [legal provenance](../legal-provenance.md).

## Decided

What the maintainers have decided that binds this record:

- **The bases:** WINUSB 1.4's code is the base of `src/uhci`, `src/ohci` and `src/ehci` (maintainers; record 0003), and its transfer, controller-operations, completion-queue and work and deferred execution model is the common foundation of `src/common`, with xHCI98's engine and connection manager behind adapters (maintainers; record 0005).
- **Arrival order:** "Any order, core by core" (maintainers).
- **The hub classes:** WINUSB 1.4's `usbhub.c` came with the foundation's files (maintainers: "Yes, bring it"); xHCI98's hub code sits beside the xHCI code first and the two are merged when the shared hub code is made (maintainers: "Beside xHCI first, shared later").
- **The compiler of the NT 3.1 to 4.0 driver:** "MSVC 6.0 + NT 4.0 DDK" (maintainers); the other kits a core must satisfy are MSVC 6.0 with the Windows 2000 DDK, WDK 7.1 for amd64 and Open Watcom 2 (`docs/roadmap.md`, "Decided").
- **The one change of WINUSB 1.4's text so far:** `ULONG_PTR` defined in `usbos.h` where the NT 4.0 DDK does not define it (maintainers: "A small fix of its own now"; `candidate/usbnt/README.md`).
- **What is left out:** PCI relocation and the SD, Realtek and I2C probes are "Left out of the RDC USB repositories" (maintainers; record 0005, section 5).
- **Waits on a host with no thread:** a parked work stack (maintainers: "Yes, a parked stack is fine"; record 0007), the executor's waits moved as they are first (maintainers: "Move as is, rewrite later").
- **Four of WINUSB 1.4's setting names** (maintainers: "Accept all as proposed"): `UseInterrupts` becomes `RdcUsbUseInterrupts`, `DebugLevel` becomes `RdcUsbDebugLevel`, `UsbVendorConfig` becomes `RdcUsbVendorConfig`, `Usb3Hubs` becomes `RdcUsbUsb3Hubs`. The names not put to them (`IntelRouteToXhci`, the settings of the parts left out, `MaxPciBus` and `DisableControllers`, the trace prefix, the version macros, the header names) stay open: question 5 and the others of section 8.
- **Two more setting names** (maintainers: "Accept as proposed", put to them in rdc-usb-windows with the NT driver's names, its `src/nt/README.md`): `MaxPciBus` becomes `RdcUsbMaxPciBus` and `DisableControllers` becomes `RdcUsbDisableControllers`, the names the NT host already read from the registry; the core asks for them by these names. Question 5 stays open for `IntelRouteToXhci` and the settings of the parts left out.

- **The comparison copy for release 1** (question 9): `candidate/usbnt` stays whole as the comparison base (maintainers: "Keep using the WINUSB source under the grant, and keep the comparison copy for this release.").

## What this record is

The first cut that gets WINUSB 1.4's UHCI, OHCI and EHCI code building as part of this repository's cores: which parts of `candidate/usbnt` go into `src/`, in which files, how what arrives is still compared with WINUSB 1.4's text, what must hold for a first driver image for NT 3.1 to 4.0 to link, and the order of work and its checks. It is the design of roadmap task 2.1 ("the files and line ranges of `usbcore.c`, `usbnt.h`, `dmapool.c` and `usbutil.c` that arrive, and the parts kept out") and of the first steps of tasks 2.2 and 3.1.

**What changes.** Parts of `usbcore.c`, `usbnt.h` and `usbos.h` are extracted into files under `src/`, adapted only as far as the defining rule (`AGENTS.md`) and the parts left out require; `hcuhci.c`, `hcohci.c`, `hcehci.c`, `usbhub.c`, `dmapool.c` and `usbutil.c` move into `src/` unchanged in their code tokens; a source-range map and its check are added to the arrival tooling.

**What stays.** `candidate/usbnt/usbcore.c`, `usbnt.h`, `usbos.h` and `usbntver.h` stay in the candidate unchanged, as the mirror stays, so that the excluded code remains there for comparison. The foundation's behaviour stays WINUSB 1.4's, apart from the changes listed one by one in section 4 with their reasons. Records 0006 and 0007 are not changed by this record; the first cut does not wait for 0006's contract, and does not implement it. The xHCI path (`candidate/xhci98`, rdc-usb-windows's `src/wdm`) is not touched. Every rule of `AGENTS.md`.

**What it does not decide.** Who owns enumeration for xHCI (record 0006, choice 1), the locks (choice 4), who finds controllers (choice 11, on which section 5 proposes an interim placement), the transfer model the embedders see, and the names of section 8.

### What was read

Read in full: `candidate/usbnt/usbcore.c` (2,292 lines), `usbnt.h` (437), `usbos.h` (132), `candidate/usbnt/README.md`, `ARRIVAL.tsv`, `scripts/arrival-usbnt/permitted-differences.json` and `candidate-usbnt.json`; the mirror's `src/ntmain.c` (308) and `harness/build.sh` (13); records 0005 (sections 4 to 9) and 0006 (its "Decided", principles, context vocabulary, services, entry points, the gap table and its proposed services, upcalls and operations, choices 1, 4 and 11 to 15, and its closing sections); `AGENTS.md`, `docs/roadmap.md`, `docs/design/README.md`.

Sampled: the mirror's `src/ntos.c` (its settings table, 60-115; `OsEventWait`, 640-685; the lock and log functions by search), `src/ntdrv.h` (16-62), `src/pcireloc.c` (its head comment and its list of functions), `harness/os.c` (175-305), `harness/stubhc.c`, and `harness/main.c` by its symbols; `hcuhci.c`, `hcohci.c`, `hcehci.c`, `usbhub.c`, `dmapool.c` and `usbutil.c` by searches only (their `Os*` calls, settings, operations tables, local arrays); record 0007's "Decided" and its headings; record 0003's headings; `scripts/arrival-usbnt/arrival.py` and `scripts/arrival/strip_compare.py` by their functions; rdc-usb-windows's `docs/testing/nt31-msvc6-nt4ddk-load.md` (its answer and toolchain) and `tests/guests/README.md`.

Mechanical readings, each a search and named so: a cross-reference of the names each file uses against the files of the mirror's `src/` that define them (a regular-expression search over definitions at column 0; macros and names defined inside other macros are missed); and GCC 15.2 `-fsyntax-only -std=c89 -pedantic -Wall -Wdeclaration-after-statement -ffreestanding -DUSB_HARNESS` over the mirror's `usbcore.c`, `usbhub.c`, `usbutil.c`, `dmapool.c` and the three controller files (section 6). No MSVC compile of a cut was made for this record. All line numbers are of `candidate/usbnt` at WINUSB 1.4 (its NT line, as it stood at 1.3) commit `bf571d257a2d3527edfa154f171f9290072ec799`, which equal the source's for every file but `usbos.h`: there a candidate line is the source's plus 4 for lines 9 to 42 and plus 12 from line 44, because of the two arrival regions.

## 1. The approach, and what was set aside

**Adopted for the work, open to the maintainers** (this is not a maintainers' decision): the USB foundation is extracted out of `usbcore.c` into adapted files under `src/`: the completion and retirement layer (`UsbXferDone` to `UsbPollAll`, 68-159), the transfer and synchronous-transfer plumbing (`UsbSubmit` to `UsbClearHalt`, 195-670, with `XferSync` at 281-324 and its rundown loop at 310-320), the controller-neutral operations table declared in `usbnt.h` (`HCD_OPS`, 253-274), and what enumeration needs (676-1325, less what section 2 keeps out). The excluded subsystem code (NVMe hot plug, Thunderbolt, SD, video, the SCSI glue, the touch pad bus, PCI relocation with its `RL_LOG`) stays in the unchanged candidate and in the mirror, available for comparison.

Three conditions go with it:

1. **Discovery and class-binding policy are kept apart from transfer plumbing.** They go to files of their own (section 5), never into the transfer file.
2. **An HCD-only build omits class services explicitly and never reports success through dummies.** No stub `MscAttach` or `HidService` that returns success is written; a build without class drivers has a class table that holds only the hub, and a device no entry takes is logged "no driver for this device", as WINUSB 1.4 logs it (`BindInterfaces`, 922-925). WINUSB 1.4's own harness does the same for a controller type left out: its placeholder tables start with `USB_ERR_NODEV` (`harness/stubhc.c`).
3. **The worker is separated function by function.** `UsbWorkerIteration` (1301-1325) interleaves USB work (1304-1310) with class services (1311-1313, 1315, 1318) and excluded services (1314, 1316-1317, 1319-1324). It is not cut by a guard around lines; each call is placed by section 2's map, and the same is done for the other functions that interleave (section 2, "The functions that interleave").

**Set aside, so the maintainers can overrule:**

- **(a) One feature macro per excluded part inside `usbcore.c`** (as `#ifdef RDCU_WITH_NVMEHP` around each call). It keeps the file whole and its comparison trivial, but it keeps a configuration matrix in this repository for code this project excludes: every macro is a build that someone must compile on four toolchains, or one that silently rots, and the excluded headers would still be named in `src/`.
- **(c) Replacing the foundation with the contract of record 0006 straight away.** The contract is agreed under the maintainers' blanket decision (maintainers: "Existing and future"), but its choices 1 to 15 are open, so code written to it now would be written to a moving target, and the cores would not build until Phase 1 closes. The first cut keeps WINUSB 1.4's own seam (`usbos.h`, adapted, section 3) and leaves its replacement by the contract to task 2.3.

**Also adopted on the same terms, the bare-metal harness.** WINUSB 1.4's harness (`harness/` in the mirror) comes later, reduced to the USB controllers, as integration test infrastructure beside xHCI98's host suites. The two test different boundaries: xHCI98's suites run the engine against modelled registers and commands on the build host; the harness runs the real controller files against QEMU's emulated controllers on a bare-metal kernel that implements `usbos.h`, with no thread: `build.sh` selects the controllers by `HCS` and `HAVE_*` (lines 3-7), and `os.c` advances transfers while it waits by polling (`PollOnce`, 182-190, called from `OsSleepMs`, 192-200, and from `OsEventWait`'s loop, 287-299). It does not come unchanged: its build also compiles the SD, NVMe, I2C, audio, video, ACPI, GPIO, touch pad, Thunderbolt and SMBus sources and its own audio, I2C, video and PS/2 stand-ins (`build.sh` line 5); `os.c`'s `PollOnce` calls `HidTick` (187); `main.c` drives the class drivers' reset entries (`HidBeginDeviceReset`, `MscRestoreDevice` and their kin), the SCSI slots, audio and Thunderbolt; and `stubhc.c` has no placeholder `XhciOps`, so a build without `hcxhci.c` does not link. Alternatives: not carrying it (the fake host and the NT guests only), or carrying it whole (the excluded sources with it). Question 2.

## 2. The function map of `usbcore.c`

Every function and file-scope object, with its lines. Classes: **F**, USB foundation, comes; **M**, foundation with calls out, comes with those calls placed line by line; **P**, policy (controller discovery, class binding, configuration choice, hot plug, Windows 2000/XP Plug and Play), with its place; **X**, excluded subsystem, stays in the candidate. "Here" is this repository; "class drivers" is rdc-usb-class-drivers; "src/nt" is rdc-usb-windows's `src/nt`; "src/wdm" is rdc-usb-windows's `src/wdm`.

### File-scope objects

| Lines | Object | Class | Touched by | Place |
|---|---|---|---|---|
| 19 | `UsbHcs[USB_MAX_HC]` | F | F (`UsbPollAll` 148, `UsbInterruptAll` 179, `UsbWorkerIteration` 1304), P discovery (1465-1533, 1966-1975, 2032-2043, 2059-2063, 2107-2113, 2153-2163, 2278-2291), P hot plug (1745-1748, 1855-1859, 1899-1915, 1940-1946); hosts: `ntmain.c` 143-144, 199-201, `ntinput.c`, `wdmtree.c`, `harness/main.c` | here, exported |
| 20 | `UsbHcCount` | F | as `UsbHcs` | here |
| 21 | `UsbDevs[USB_MAX_DEVICES]` | F | F (`DevAlloc` 710-731), P (`UsbPnpSettle` 2212-2214); `ntcli.c`, `ntinput.c`, `usbdi.c`, `usbmsc.c`, `wdmbus.c`, `wdmtree.c`, `harness/main.c` | here |
| 23 | `UsbChangeCount` | F | F (`UsbNotifyChange` 737); read by `ntinput.c` | here |
| 25-26 | `DoneHead`, `DoneTail` (static) | F | F only (101-106, 154-156) | here |
| 838-840 | `UsbPdoMode`, `UsbTextSetupHid`, `UsbWinVideo` | P binding | written only by `usbdi.c` (the Windows 2000/XP build); read by `BindInterfaces` 868, 883, 899, 924 | src/wdm, if it takes these cores; zero on NT 3.1 to 4.0, where `usbdi.c` is not built |
| 841 | `UsbDetachHook` | P binding | set by `usbdi.c`; called by `UsbDevDetach` 1220-1222 | src/wdm, through 0006's `dev_absent` (G15); NULL on NT 3.1 to 4.0 |
| 842 | `DevGen` (static) | F | `Enumerate` 1136 | here |
| 1298 | `static void HpService(void);` | P hot plug | `UsbWorkerIteration` 1323 | stays out, task 5.6 |
| 1299, 1573 | `static int NHp;` (one object, two tentative definitions) | P hot plug | written by `HpNote` 1626; read by `UsbWorkerIteration` 1322 and `UsbInit` 2055, 2056 | stays out, task 5.6 |
| 1561, 1563-1570, 1572, 1574, 1639-1648 | `HP_MAX`, `HP_PORT`, `HpPorts`, `HpNext`, `HP_ALLOC` | P hot plug | hot plug only | stays out, task 5.6 |
| 1371-1377 | `RL_CFG32`, `RL_CFGW32`, `RL_MAP`, `RL_UNMAP`, `RL_LOG`; `#include "pcireloc.c"` (505 lines, its statics with it) | X | relocation only | stays out |

### Functions

| Lines | Function | Class | Place, and what it touches beyond its arguments |
|---|---|---|---|
| 32-42 | `UsbNextDesc` | F | here; pure |
| 44-61 | `UsbFindDesc` | F | here; pure |
| 68-107 | `UsbXferDone` | F | here; the done list, the pipe queue; lock held |
| 110-128 | `UsbXferPhys` | F | here; pure |
| 130-139 | `RunCompletions` (static) | F | here |
| 141-159 | `UsbPollAll` | F | here; `UsbHcs`, the done list, the lock |
| 164-172 | `UsbReleaseController` | F | here |
| 174-186 | `UsbInterruptAll` | F | here; `UsbHcs` |
| 188-193 | `UsbTick` | M | here: 190 (`UsbPollAll`); class drivers: 191 `HidTick`, 192 `AudioTick`, through the class table's tick list |
| 195-243 | `UsbSubmit` | F | here |
| 245-261 | `UsbCancelPipe` | F | here |
| 263-266 | `SYNC_CONTEXT` (type) | F | here |
| 268-279 | `SyncDone` (static) | F | here |
| 281-324 | `XferSync` (static) | F | here; the rundown loop 310-320 |
| 333-383 | `UsbTransfer` | F | here |
| 390-430 | `UsbTransferPages` | F | here |
| 432-481 | `UsbControl` | F | here |
| 483-487 | `UsbGetDescriptor` | F | here |
| 489-528 | `UsbOpenPipe` | F | here |
| 530-538 | `UsbClosePipe` | F | here |
| 540-555 | `UsbResetPipeToggle` | F | here |
| 562-621 | `UsbResetDevice` | F | here; calls `HubResetChild` (`usbhub.c`, comes) |
| 623-631 | `UsbOpenStreams` | F | here |
| 637-651 | `UsbIsoSlotUframes` | F | here |
| 653-657 | `UsbSetInterface` | F | here |
| 659-670 | `UsbClearHalt` | F | here |
| 676-684 | `SpeedName` (static) | F | here |
| 686-697 | `AllocAddress` (static) | F | here; `Hc->AddrMap` |
| 699-704 | `FreeAddress` (static) | F | here |
| 706-733 | `DevAlloc` (static) | F | here; `UsbDevs` |
| 735-739 | `UsbNotifyChange` | F | here; `UsbChangeCount`; calls `OsNotifyChange`, a host function `usbos.h` does not declare (section 3, gap U7) |
| 742-782 | `ReadString` (static) | F | here |
| 784-805 | `ReadStrings` (static) | F | here |
| 810-836 | `UsbCheckDeviceStrings` | F | here |
| 845-855 | `MarkClass` (static) | P binding | here, in the class table file, as a flag of a class entry ("claims every interface of its class"), section 5 |
| 857-926 | `BindInterfaces` (static) | P binding | the walk (859-867, 915-925) here, in the class table file; the class switch (871-914) becomes a lookup in the table; the class attach functions (`MscAttach`, `HidAttach`, `AudioAttach`, `UvcAttach`, `RtsxUsbAttach`) class drivers; the Windows 2000/XP tests (868-870, 883-885, 899-901, the suffix at 924) src/wdm |
| 929-957 | `ReadConfig` (static) | F | here |
| 960-968 | `FirstIfClass` (static) | P configuration | here, with `ChooseConfig` |
| 977-1006 | `ChooseConfig` (static) | P configuration | here: enumeration in `src/common`, its rule the setting `RdcUsbVendorConfig` (record 0005, section 5; the name decided, "Decided") |
| 1008-1141 | `Enumerate` (static) | M | here; 1135 `BindInterfaces` becomes the class table's bind; 1138 `CliArrival` (src/nt's `ntcli.c`) becomes the table's arrival list |
| 1143-1163 | `DevRelease` (static) | F | here |
| 1165-1210 | `UsbDevAttach` | M | here; 1201-1205, the detach calls of the failure path, become the table's detach list (on that path no class has been bound: the last failing return of `Enumerate` is at 1123, before 1135) |
| 1212-1233 | `UsbDevDetach` | M | here; 1220-1222 `UsbDetachHook` src/wdm (NULL on NT); 1223 `HubRemoveChildren` and 1230 `HubDetach` stay (the hub comes); 1224-1229 (`AudioDetach`, `HidDetach`, `MscDetach`, `CliDetach`, `RtsxUsbDetach`, `UvcDetach`) become the table's detach list, in this order |
| 1236-1296 | `UsbPortPoll` | F | here; `Hc->Ehci->Removed`, `Hc->Ehci->Sleeping` |
| 1301-1325 | `UsbWorkerIteration` | M | here: 1304-1309 (root ports) and 1310 `HubServiceAll`; class drivers: 1311 `HidService`, 1312 `MscService`, 1313 `AudioService`, 1315 `RtsxUsbService`, 1318 `UvcService`, through the table's service list; stays out: 1314 `SdHostService`, 1316 `I2cHidService`, 1317 `SmbusService`, 1319-1321 `TbtService`, 1322-1324 `HpService` |
| 1347-1369 | `IntelRouteToXhci` (static; its comment 1331-1346) | P discovery | stays out: the routing is xHCI98's (`xhci_psw.c`) in `src/xhci` (record 0005, section 5) |
| 1381-1392 | `CanMapHigh` (static) | X | stays out (relocation) |
| 1396-1407 | `UsbPciRelocateAll` | X | stays out ("Left out of the RDC USB repositories") |
| 1409-1415 | `UsbPciRelocateBar` | X | stays out |
| 1419-1456 | `UsbPciExt` | X | stays out; its only user is `rtsxpci.c` |
| 1458-1539 | `AddControllerAt` (static) | P discovery | here, in the discovery file (section 5), with two cuts: 1496's `&XhciOps` (WINUSB 1.4's `hcxhci.c`, not brought) and 1502-1510's relocation call |
| 1543-1546 | `AddController` (static) | P discovery | here, with it |
| 1576-1592 | `PciCapFind` (static) | P hot plug | stays out, task 5.6 |
| 1594-1608 | `HpSlotPresent` (static) | P hot plug | stays out |
| 1611-1637 | `HpNote` (static) | P hot plug | stays out |
| 1650-1653 | `AlignUp` (static) | P hot plug | stays out |
| 1656-1695 | `HpBars` (static) | P hot plug | stays out |
| 1698-1775 | `HpBus` (static) | P hot plug | stays out |
| 1777-1794 | `HpRemoved` (static) | P hot plug | stays out |
| 1796-1843 | `HpArrived` (static) | P hot plug | stays out |
| 1845-1953 | `HpService` (static) | P hot plug | stays out |
| 1957-1960 | `NoteRouter` (static) | X | stays out (Thunderbolt, `tbt.c`; `src/usb4` starts from xHCI98's, record 0004) |
| 1962-1976 | `StartType` (static) | P discovery | here, in the discovery file |
| 1978-2065 | `UsbInit` | P discovery, with calls out | here, in the discovery file: 1980-2005, 2009, 2024-2049, 2058-2063; stays out: 2006-2008 (Intel routing), 2010-2023 (SD and Realtek probes, `HpNote`, `NoteRouter`, I2C probe), 2050-2057 (`I2cHidInit`, `SmbusInit`, the hot plug count), 2064's `SdHostCount || I2cHidCount` |
| 2073-2101 | `UsbPnpInit` | P Plug and Play | stays out; src/wdm, by 0006's `ctl_start`, if it takes these cores |
| 2103-2114 | `FindHc` (static) | P Plug and Play | stays out, with the Plug and Play entries |
| 2118-2194 | `UsbPnpStart` | P Plug and Play | stays out (src/wdm, as above) |
| 2200-2235 | `UsbPnpSettle` | P Plug and Play | stays out; it counts the SCSI slots (`UsbScsiSlotCount`, `UsbScsiSlotPresent`, `usbmsc.c`) |
| 2238-2267 | `UsbPnpStop` | P Plug and Play | stays out (src/wdm, 0006's `ctl_stop`) |
| 2269-2292 | `UsbShutdown` | P discovery, with calls out | here, in the discovery file: 2271-2272, 2278-2291; stays out: 2274-2277 (`I2cHidShutdown`, `SmbusShutdown`, `NvmeShutdown`, `TbtShutdown`) |

### Totals

| Class | Functions | Lines in them | Objects and types | Place |
|---|---|---|---|---|
| F, foundation | 35 | 835 | 7 objects (19, 20, 21, 23, 25, 26, 842), 1 type (263-266, 4 lines) | here |
| M, foundation with calls out | 5 | 233, of which 32 lines are calls placed elsewhere | | here, with the calls placed by the table above |
| P, configuration choice | 2 | 39 | | here |
| P, class binding | 2 | 81 | 4 objects (838-841) | the walk here; the classes class drivers; the Windows 2000/XP tests src/wdm |
| P, controller discovery | 6 (`AddControllerAt`, `AddController`, `StartType`, `UsbInit`, `UsbShutdown`, `IntelRouteToXhci`) | 236 (`UsbInit` and `UsbShutdown` 112 of them, with calls out) | | here, the USB lines (question 8); the Intel routing `src/xhci` from xHCI98 |
| P, Windows 2000/XP Plug and Play | 5 (with `FindHc`) | 184 | | stays out; src/wdm by 0006's entries |
| P, hot plug | 9 | 356 | 2 types (18 lines), 6 declarations and objects | stays out, task 5.6 |
| X, excluded | 5 | 73 | the macro block 1371-1377 (7 lines) and `pcireloc.c` | stays out |

69 functions; 2,083 of the 2,292 lines are in a function, an object or a type; the other 209 are the head comment, the includes (11-17), section comments and blank lines. Of the function lines, 1,105 come here (F's 835, M's 233 less its 32 placed lines, the configuration choice's 39, and the class table's walk, 31 lines of `BindInterfaces` (859-867, 915-925) and `MarkClass`), and the USB lines of discovery (about 185) come here if question 8 is answered so.

### The functions that interleave

Seven functions mix what comes with what does not, and each is cut call by call as the table says: `UsbTick` (2 of 6 lines out), `Enumerate` (2 of 134), `UsbDevAttach` (5 of 46), `UsbDevDetach` (9 of 22), `UsbWorkerIteration` (14 of 25), `UsbInit` (26 of 88) and `UsbShutdown` (4 of 24). In `AddControllerAt`, two edges into code that does not come are cut, not guarded (section 4).

### Shared state

What each class touches, and what the foundation shares with a part that stays out:

- **The collection of controllers** (`UsbHcs`, `UsbHcCount`) is shared by the foundation (it polls and walks them), discovery (it fills them, under the lock, 1531-1534) and hot plug (it adds, walks and marks them). Discovery comes, hot plug does not; the foundation needs no guard for it, since nothing that stays out runs.
- **`NHp`**, the hot plug ports' count, is read by the foundation's worker (1322) and by discovery (2055), and written only by hot plug (1626). It is shared state between the foundation and an excluded part, and with `TbtHostCount` (below) one of two such counts. The cut drops the reads with the calls they guard; nothing then refers to it. When hot plug comes (task 5.6) it registers its service in the worker's service list rather than reading a count in the worker: no guard is needed then either, but that is a change of the worker's shape, stated here so that task 5.6 does not reintroduce the count.
- **`USB_HC.Removed`** is read by the foundation (`UsbResetDevice` 569, `UsbPortPoll` 1242) and written only by parts that stay out: hot plug (1785), `UsbPnpStart` (2174), `UsbPnpStop` (2264). In the first cut nothing sets it, so on NT 3.1 to 4.0 (no Plug and Play stop) it reads 0, as in WINUSB 1.4 there. **`USB_HC.Hot`** is written and read by hot plug only (1833, 1857). **`USB_HC.Sleeping`** and **`USB_DEV.Sleeping`**, read by `UsbPortPoll` (1242), are written only by WINUSB 1.4's controller sleep (`usbsleep.h`, which did not come). The fields stay in the structures; the first cut has no writer of them.
- **`UsbChangeCount` and `UsbNotifyChange`** are called by the foundation (1139, 1232) and by parts that stay out (1793, 1842, 2177, 2266; `nvmehp.c`, `tbt.c`, `usbmsc.c`, `usbvideo.c`), and read by the host (`ntinput.c`). They stay in the foundation, exported.
- **`UsbDevs`** is the foundation's, read by `UsbPnpSettle` (stays out) and by host and class files.
- **The global lock** (`OsLock`) is taken by the foundation and by parts that stay out (1531, 1783); nothing about its meaning changes with the cut.
- **The device structure's class slots** (`USB_DEV.Hub`, `Msc`, `Hid[4]`, `Audio`, `Function`, `NativeIf`, `usbnt.h` 200, 215-218, 222) are written by class drivers; `NativeIf` also by the binding walk (916-918). They stay in the structure in the first cut, so that class drivers built later against it see the same layout.
- **Two edges from discovery into excluded code:** `AddControllerAt` names `XhciOps` (1496), defined by WINUSB 1.4's `hcxhci.c`, which did not come; and calls `UsbPciRelocateBar` (1503), the relocation that is left out. These are where a temporary guard would be the easy path; section 4 cuts both instead, each as a permitted region with its reason.
- **`UsbPollWantMs`** is declared in `usbnt.h` (429), defined by `i2chid.c` (188) and set there and in `smbtp.c`, and read by the NT host (`ntmain.c` 186). No part that comes sets it. It does not come; the host's read goes with it (section 6).
- **`UsbDebugLevel`** is defined by `usbutil.c` (7), set by discovery (1986) and by the Plug and Play entry (2078) from the setting `DebugLevel` (`RdcUsbDebugLevel`, "Decided"), and by the NT host (`ntmain.c` 221) from the same setting.

- **`TbtHostCount`**, a global of the Thunderbolt code (`tbt.c`), is read by the worker at 1319, in the test that guards `TbtService`; the test and the call are cut together (section 4), so nothing that comes refers to it.

No state is shared that would force a guard once the cuts of section 4 are made. The qualification is that two counts of excluded parts, `NHp` and `TbtHostCount`, are read by the worker; each reader is cut with the call it guards.

## 3. `usbnt.h` and `usbos.h`

### `usbnt.h`

| Lines | What | Place |
|---|---|---|
| 1-11 | Head, guard, `#include "usbos.h"`, `#include "usbntver.h"` | comes; the version include does not (question 3) |
| 13-37 | Utilities of `usbutil.c`, the log levels, byte order | comes |
| 39-100 | USB constants, status codes (`USB_CLASS_*` 85-88 kept: the binding walk uses them) | comes |
| 102-228 | Limits, `USB_ISO_PACKET`, `USB_XFER`, `USB_PIPE`, `USB_DEV` | comes, layout unchanged (its class slots, section 2) |
| 230-237 | `USB_FUNC_*` | comes (`usbhub.c` 179 sets `USB_FUNC_HUB`) |
| 239-251 | `PS_*`, `USB_PORT_HANDOFF` | comes |
| 253-274 | `HCD_OPS` | comes |
| 276-312 | `HC_*`, `USB_HC` | comes |
| 314-363 | The core's interface | comes, less `UsbInit` and `UsbShutdown` (322-323), which move with discovery |
| 365-367 | The DMA sub-pool | comes |
| 369-373 | `UhciOps`, `OhciOps`, `EhciOps`; `XhciOps` (373) | the first three come; `XhciOps` waits for xHCI98's adapter (record 0005, section 6.1) |
| 375-379 | The hub class | comes |
| 381-406 | The storage, HID and audio classes' entries; `CliArrival` to `CliEndDeviceReset` (400-404) | class drivers; the generic client's entries are src/nt's (`ntcli.c`) |
| 408-412 | `UsbPortPoll`, the change counter | comes |
| 414-418, 424-425, 428 | HID over I2C | stays out |
| 419-423 | The Windows 2000/XP Plug and Play entries | stays out (src/wdm) |
| 426-427 | PCI relocation | stays out |
| 429 | `UsbPollWantMs` | stays out (section 2) |
| 430-434 | The Windows 2000/XP binding globals and the detach hook | stays out (src/wdm); the comment on 434 belongs to 429's `UsbPollWantMs` |
| 435 | `OsNotifyChange` | comes, moved into the seam (it is a host function) |

### `usbos.h`: what it asks of a host, and record 0006

What the files that come call (counts by search): every controller file `OsAlloc`, `OsFree`, `OsTimeMs`, `OsSleepMs`, `OsLock`, `OsUnlock`, `OsGetConfig` (the setting `UseInterrupts`, `hcuhci.c` 180, `hcohci.c` 222, `hcehci.c` 362) and `OsStallUs`; `hcuhci.c` the port I/O (`OsIn16`, `OsOut8`, `OsOut16`, `OsOut32`) and `OsPciWrite`; `hcehci.c` `OsPciRead`, `OsPciWrite` and the MMIO macros; `hcohci.c` the MMIO macros; `usbhub.c` `OsWakeWorker` and the setting `Usb3Hubs` (141); `dmapool.c` `OsDmaAlloc` and the lock; `usbutil.c` `OsLogStr`; the foundation's part of `usbcore.c` the events, `OsDmaAlloc`, the allocator, the clock, sleep, the lock, `OsGetConfig` and `OsNotifyChange`; discovery `OsPciRead`, `OsPciWrite`, `OsMapMmio` and `OsUnmapMmio`. Nothing that comes calls `OsIn8`, `OsIn32`, `OsDmaFree`, `OsRaise`, `OsLower`, `OsInWorker`, `OsLogRead`, `OsStoreGet`, `OsStoreSet` or `OsEntropy`.

| `usbos.h` (candidate lines) | Record 0006 service | Match |
|---|---|---|
| 21-31, 57-58: `UCHAR` to `PVOID`, `OS_IRQL`, `USB_UPTR` | principle 6 (types follow the target) | the harness's branch; the NT branch from `ntddk.h` (U17) |
| 41-43, 60-63: `OS_EVENT` | `event_init` to `event_wait` | storage the host defines, inside core objects (U3) |
| 68-69: `OsAlloc`, `OsFree` | `mem_alloc`, `mem_free` | yes, but the size is a `ULONG` (U18) |
| 70-71: `OsDmaAlloc`, `OsDmaFree` | `dma_alloc`, `dma_free` | no host handle, no alignment or boundary argument (page aligned) (U1, U16); `OsDmaFree` never called (U15); sizes `ULONG` (U18) |
| 74: `OsStallUs` | `stall` | yes |
| 75: `OsTimeMs` | `clock_ms` | yes; N's NT form takes a spin lock (0006 notes it) |
| 76: `OsSleepMs` | `sleep` | no host handle, no "cancelled" result (U1, U4) |
| 79-80: `OsPciRead`, `OsPciWrite` | `pci_read`, `pci_write`; `pci_read_at` (G10) | by bus address, and writes to other functions (U5); a failed read answers all ones, a write no status (U19) |
| 83-84: `OsMapMmio`, `OsUnmapMmio` | the register window given at start; `phys_map` (G10) | the core maps (U6) |
| 85-97: port I/O, MMIO macros | `io_in*`, `io_out*`, `reg_read*`, `reg_write*` | yes; inline, choice 13(a) |
| 100-101: `OsLock`, `OsUnlock` | `ctl_lock`, `ctl_unlock` | one global lock, choice 4(c) (U2) |
| 104-105: `OsRaise`, `OsLower` | none (record 0005, 6.3: the context vocabulary) | unused by what comes (U12) |
| 108-111: `OsEvent*` | `event_*` | `OsEventWait` returns signalled or not, no "cancelled" (U4) |
| 114: `OsWakeWorker` | `wake_work` | no host handle (U1) |
| 115: `OsInWorker` | none (G6: no query) | unused (U12) |
| 118: `OsLogStr` | `log_line` | not bounded on NT: it may poll the serial port inside the call (U20) |
| 119: `OsLogRead` | `log_read` is an entry of the core in 0006 | reversed: the host keeps the text (U11) |
| 120: `UsbDebugLevel` | `config_get` at start | data across the seam (U9) |
| 123: `OsGetConfig` | `config_get` | no host handle; names to the table (U1) |
| 126-127: `OsStoreGet`, `OsStoreSet` | `config_put` (G11) in part; 0006 "deliberately left out" | unused (U13) |
| 130: `OsEntropy` | none (left out) | unused (U13) |
| `usbnt.h` 435: `OsNotifyChange` | the upcalls of G15 | coarser (U7) |
| the host's `CliArrival`, `CliDetach` (`ntcli.c`) | `dev_present`, `dev_absent` (G15) | named link-time functions (U8) |
| the host calls `UsbPollAll`, `UsbWorkerIteration`, `UsbTick`, `UsbInit`, `Ops->Interrupt` | `ctl_deferred`, `ctl_work`, `ctl_start`, `ctl_interrupt` | across all controllers, no result form (U10) |

**The gaps**, in the form of record 0006's gap table (U for WINUSB 1.4's seam; none is a proposal to change record 0006 by itself; each is what the first cut keeps and what task 2.3 meets):

| Gap | What | State | Kind | Name | Real trade-off | First cut |
|---|---|---|---|---|---|---|
| U1 | No service takes a host handle | open, in 0006 (its services take `host`; G19) | signature | `host` | No | WINUSB 1.4's form: one host |
| U2 | One lock for every controller | open, choice 4 | lock | `ctl_lock` | Yes, choice 4 | WINUSB 1.4's one lock, 4(c) |
| U3 | `OS_EVENT`'s storage is the host's type (`KEVENT`, `usbos.h` 60-63) inside core objects (`USB_DEV.CtlEvent`, `usbnt.h` 208) and on the stack (`UsbTransfer` 336, `UsbTransferPages` 393) | proposed here | type | opaque storage of a stated capacity and alignment | Yes: question 3 of section 8 | a pointer-aligned union of 32 bytes; the host casts through a wrapper of its own and asserts size and alignment at compile time (section 6, item 4) |
| U4 | `OsSleepMs` and `OsEventWait` have no "cancelled" result; no cancel word | open, 0006 "Waits that end early" | result | `wait_cancel`, `wait_cancelled` | No | as WINUSB 1.4 |
| U5 | PCI configuration by bus address, written for other functions | 0006 `pci_read`; G10 `pci_read_at`, read only | service | `pci_read`, `pci_read_at` | No | only discovery and the controllers' own functions are written; the writes to other functions are all in parts left out (hot plug, relocation, Intel routing) |
| U6 | The core maps register windows | 0006: the host maps at start | service | the register window | No | discovery maps, as WINUSB 1.4 |
| U7 | `OsNotifyChange` and a change count the host reads | G15, proposed | upcall | `dev_present`, `dev_absent` | No | kept; declared in the seam |
| U8 | Class drivers and the generic client reached as link-time names | 0006 leaves device kinds out; choice 1 | table | the class table (section 5) | No | the class table |
| U9 | `UsbDebugLevel`, a data object across the seam | 0006 `config_get` | data | `config_get` | No | kept |
| U10 | Entries across all controllers; the work entry returns nothing | 0006 entries; record 0007's result form (decided) | entry | `ctl_deferred`, `ctl_work` | No | as WINUSB 1.4 |
| U11 | The host keeps the log text (`OsLogRead`) | 0006 `log_read` is the core's | entry | `log_read` | No | not in the seam; the NT host keeps its own |
| U12 | `OsRaise`, `OsLower`, `OsInWorker` | 0006: none (context vocabulary, G6) | none | | No | not in the seam |
| U13 | `OsStoreGet`, `OsStoreSet`, `OsEntropy` | 0006: left out | none | | No | not in the seam |
| U14 | `UsbPollWantMs`, set by excluded parts (`i2chid.c`, `smbtp.c`), which the NT host uses as its worker's wait interval (`ntmain.c` 186): a request of when the work entry runs again, not of timer resolution, which is what 0006's `tick_want` asks | 0006 `ctl_work`'s "call again at or after `not_before`" result (record 0007; maintainers: "Accept all four"), where it applies | work scheduling | `ctl_work`'s `not_before` | No | not defined; the NT host waits its fixed 200 ms |
| U15 | DMA pages are never freed (`OsDmaFree` is never called) | 0006 `dma_free`, choice 8's release | lifetime | `dma_free` | No | as WINUSB 1.4 |
| U16 | `OsDmaAlloc` has no alignment or boundary argument | 0006 `dma_alloc` | signature | `dma_alloc` | No | page-aligned, as WINUSB 1.4 |
| U17 | The types come from `ntddk.h` on NT | principle 6 | type | a types header | Roadmap question 17 | the seam's own, yielding to the kit's (section 6) |
| U18 | Sizes and counts of memory are `ULONG` (`OsAlloc`, `OsDmaAlloc`, `OsDmaFree`, `usbos.h` 68-71; `USB_XFER.Length`, `IsoCount`, `usbnt.h` 142, 156), 32 bits on amd64 as on x86 | 0006 principle 6: a size of memory is pointer-sized | type | pointer-sized sizes | No | as WINUSB 1.4: no allocation or transfer of 4 GiB or more on amd64; the limit is stated, not checked |
| U19 | `OsPciRead` returns all ones when a read fails (`ntos.c` 481-503: on a short `HalGetBusDataByOffset`, and the port route's initial value), and `OsPciWrite` returns no status (505-518) | 0006 `pci_read`: a status, and the buffer zeroed on a failed read | result | `pci_read`'s status | No | as WINUSB 1.4: a failed read is not told from a function that answers all ones, as an absent one does; a failed write is not seen |
| U20 | `OsLogStr` copies the line into a ring and then, with a debug port set, polls the serial transmitter for every character inside the call (`ntos.c` 946-976, up to 100,000 status reads a character) | 0006 `log_line`: a bounded enqueue, the line copied or dropped, the drops counted | service | `log_line` | No | as WINUSB 1.4: a log call may spin on the serial port under the host's log lock, in any context the core logs in; nothing is counted as dropped (the ring overwrites) |

## 4. What changes in the code that comes, one by one

Each is a permitted region of the source-range map (section 5), with its reason:

1. **The includes of other subsystems' headers** (`usbcore.c` 12-17) are not carried: nothing that comes uses them.
2. **The class calls** in `UsbTick` (191-192), `Enumerate` (1135, 1138), `UsbDevAttach` (1201-1205), `UsbDevDetach` (1220-1222, 1224-1229) and `UsbWorkerIteration` (1311-1313, 1315, 1318) become calls of the class table's lists, which keep WINUSB 1.4's order for each list (the bind order of `BindInterfaces`' switch, the detach order of 1224-1229, the failure path's order of 1201-1205, the service order of 1311-1318).
3. **The excluded calls** in `UsbWorkerIteration` (1314, 1316-1317, 1319-1324), `UsbInit` (2006-2008, 2010-2023, 2050-2057, and the `SdHostCount || I2cHidCount` of 2064) and `UsbShutdown` (2274-2277) are not carried. So `UsbInit` returns `USB_ERR_NODEV` when no USB controller runs, where WINUSB 1.4 returns `USB_OK` if an SD host or HID over I2C was found.
4. **`AddControllerAt`, programming interface 0x30 (xHCI)** (1492-1496): not taken; the controller is skipped as the `default:` branch skips an unknown one (1519-1521), with a log line saying it is left to the xHCI core. xHCI comes through xHCI98's adapter (Phase 4).
5. **`AddControllerAt`, a 64-bit register BAR above 4 GB** (1502-1510): WINUSB 1.4 relocates it (`UsbPciRelocateBar`) and skips the controller when that fails; the relocation is left out (maintainers), so the controller is skipped, by the existing failure branch (1505-1508), its message saying the BAR is above 4 GB. A machine whose firmware places a UHCI, OHCI or EHCI register BAR above 4 GB is served by WINUSB 1.4 (its NT line, as it stood at 1.3) and not by the first cut.
6. **The Intel routing** (`UsbInit` 2006-2008) is not done: on an Intel chipset with EHCI and xHCI the first cut leaves the ports where the firmware put them, where WINUSB 1.4 on NT 3.1 to 4.0 routes them to its own xHCI (`IntelRouteToXhci`: mode 1 by default where `USB_WDM` is not defined, 1352). Devices on ports the firmware gave the xHCI are not seen until the xHCI core arrives. The emulator guests have no such chipset (QEMU's xHCI is `1B36:000D`).
7. **The Windows 2000/XP binding tests** (868-870, 883-885, 899-901, 924's suffix) and the detach hook (1220-1222) are not carried. On NT 3.1 to 4.0 they change nothing: the globals they read are set only by `usbdi.c`, which the NT build does not have, so they are 0 and NULL there.
8. **The setting names** of the files that come follow the names decided ("Decided"), by rows of the rename map: `UseInterrupts` (the three controller files), `UsbVendorConfig` (982), `Usb3Hubs` (`usbhub.c` 141), `DebugLevel` (1986). Since, `MaxPciBus` (1981) and `DisableControllers` (1984) in `usbdisc.c` ("Decided", "Two more setting names"). The others wait for question 5.
9. **The trace prefix** (`usbutil.c` 218) waits for question 6.

Nothing else of the code tokens changes. The waits stay WINUSB 1.4's (`OsSleepMs`, `OsEventWait`), as decided for the executor's waits ("Move as is, rewrite later"); on the NT host they wait on a thread, in the harness they stall and poll; the parked stack of record 0007 is for the hosts with no thread and is not part of the first cut.

## 5. The proposed files under `src/`, and how the comparison is kept

### The files

Names proposed, not decided (questions 3 and 4). They follow WINUSB 1.4's own short names, 8.3 and lower case, so that a reader finds the source by the name.

| File | From | Holds |
|---|---|---|
| `src/include/usbos.h` | candidate `usbos.h`, with regions | The interim seam (question 3): the services of section 3 that what comes calls, with no `ntddk.h`; its own types, `OS_IRQL` a 32-bit value on every host, `OS_EVENT` opaque storage (U3); without `OsRaise`, `OsLower`, `OsInWorker`, `OsLogRead`, `OsStoreGet`, `OsStoreSet`, `OsEntropy`; with `OsNotifyChange` |
| `src/include/usbnt.h` | candidate `usbnt.h`, with regions | The objects, `HCD_OPS`, the core's interface and the class table's declarations; without the lines section 3 keeps out |
| `src/common/usbxfer.c` | `usbcore.c` 1-670, less 12-17; `UsbTick`'s class calls through the table | The objects of 19-26, the descriptor walk, retirement and completion, submission and cancel, the synchronous transfers, pipes, device reset, streams |
| `src/common/usbenum.c` | `usbcore.c` 672-1325, less 838-841, 845-926, 1298-1299 and the calls of section 4 | Addresses, device slots, string reads, the configuration read and choice, `Enumerate`, attach and detach, the root-port poll, the worker's USB half |
| `src/common/usbclass.c` | `usbcore.c` 845-926 (the walk), with new code for the table | The class table: entries that bind by interface class (attach, detach), with the "claims every interface of its class" flag of `MarkClass`; device-arrival clients (the generic client); the service and tick lists; registration by the embedder; the hub registered by the foundation. New code, with this repository's copyright line and its host test |
| `src/common/usbdisc.c` | `usbcore.c` 1327-1330, 1458-1546, 1962-2065, 2269-2292, less the lines of section 4 | The PCI scan for UHCI, OHCI and EHCI, a controller's set-up, companion linking, the start order, shutdown (question 8) |
| `src/common/dmapool.c`, `usbutil.c`, `usbhub.c` | moved whole | Unchanged but for the rename rows (section 4, items 8 and 9) |
| `src/uhci/hcuhci.c`, `src/ohci/hcohci.c`, `src/ehci/hcehci.c` | moved whole | Unchanged but for the rename row of `UseInterrupts` |

The files are copied: `candidate/usbnt` stays whole as the comparison base for release 1 (maintainers; question 9), and a manifest names the candidate file each file under `src/` came from; the removal from the candidate is a later commit, each row of `ARRIVAL.tsv` updated then (`candidate/usbnt/README.md`). Each file under `src/` has its row in `docs/legal-provenance.md`. `usbcore.c`, `usbnt.h`, `usbos.h` and `usbntver.h` stay in the candidate as the reference (question 9). Nothing under `src/` includes a file of `candidate/`.

### The source-range map

The arrival tooling compares whole files (`scripts/arrival/strip_compare.py`'s `compare_c`, with `scripts/arrival-usbnt/permitted-differences.json`'s regions applied, each pinned to its source lines by their SHA-1). Proposed, in the same spirit, `scripts/arrival-usbnt/ranges.json` and a `ranges` check in `arrival.py`:

- **One entry per source range:** the source file, its first and last line, the SHA-1 of those lines' LF text at the commit (as a region is pinned), and either the file under `src/` it goes to, or "left out" with its class and its place (the candidate, class drivers, src/nt, src/wdm, `src/xhci`, task 5.6), as section 2 gives them.
- **A partition:** every line of `usbcore.c`, `usbnt.h` and `usbos.h` is in exactly one entry. A line not placed, or placed twice, fails the check; so does an entry whose SHA-1 no longer matches (WINUSB 1.4's next update, task 2.6).
- **Token comparison per file:** for each file under `src/` made from ranges, the ranges are taken in the map's order (source order within a file), the regions of `permitted-differences.json` applied to them, and the result compared with the file by C tokens with comments removed, as `compare_c` does today. Code written new (the class table's registration, in `usbclass.c`) is a region of kind "added", with its reason.
- **A report** per file: its ranges, regions and token counts; and per class of section 2, the lines left out, so that the map is the function map of this record kept in machine-checked form.
- **What a destination may hold beyond its ranges,** each as a pinned entry with its reason, and nothing else: an insertion pinned to the source line it follows (every extracted file needs at least its `#include` of `usbnt.h`, and some a declaration); a deletion inside a range (the class calls of section 4); a change of linkage stated as such (`BindInterfaces` and `MarkClass` are `static` in `usbcore.c`, 857 and 845, and `Enumerate` calls the walk at 1135 from another destination after the cut, so the walk loses `static` and gains a declaration in `usbnt.h`); and a function split across destinations, mapped part by part (`UsbWorkerIteration`'s USB half to `usbenum.c`, its class calls to the table). The class table's registration is one such insertion.
- **Two numberings.** For `usbos.h` the candidate's lines differ from WINUSB 1.4's (section "What was read"); the map pins upstream lines, by the source at the commit, and keeps the candidate's numbers, where it cites them, apart and labelled. For the other files the two are the same.
- **The check in two parts.** The source part (the partition and the pins) runs from the first commit, before any destination exists. Each destination's token comparison switches on when its file arrives: an entry whose destination does not exist yet is checked as placed and pinned only, and reported pending.
- **Self-tests,** as `arrival.py --self-test` has: a line left unplaced, a line placed twice, a changed source line, a token changed outside a region; and the three cases the cut needs: a deletion inside a range, an added `#include`, and a call across destinations to a function whose linkage was changed.

**The interim seam is a second contract.** While it stands, `src/include/usbos.h` and `usbnt.h` are what a host implements and calls, beside record 0006's draft. So its scope is frozen at what the code of section 2 calls (section 3's list): no service is added to it for new code, which waits for 0006's header; and section 3's table (each `usbos.h` item, its 0006 service, its gap) is kept as its migration table to 0006, brought up to date in the same commit as any change of either.

The whole-file comparison of the files that move unchanged stays as it is, with their new paths.

## 6. What must hold for a first image for NT 3.1 to 4.0

The image: the files of section 5 and rdc-usb-windows's `src/nt` (WINUSB 1.4's NT host files, which another task is bringing there), compiled with MSVC 6.0 and the NT 4.0 DDK and linked as one driver. Read from the mirror's `ntmain.c` and `ntos.c` (section "What was read"):

1. **What `src/nt` needs from the foundation** (by the cross-reference): `UsbInit`, `UsbTick`, `UsbPollAll`, `UsbWorkerIteration`, `UsbHcs`, `UsbHcCount` (`ntmain.c` 108, 121, 143-144, 190, 199-201, 237, 295, 298), the fields of `USB_HC` its interrupt connection reads (`Running`, `IrqLine`, `Bus`, `Index`, `Ops->Interrupt`, `Ops->Name`, 128-167), `UsbLog` and `UsbDebugLevel` (`usbutil.c`); `ntos.c` calls `UsbPollAll` from its event wait (653-682) and `UsbLog`. All come.
2. **What `ntmain.c` names that does not come,** to be dropped from an HCD-only image or supplied there: `UsbPciRelocateAll` (231, left out), `UsbScsiInit` (232, `usbmsc.c`), `UsbPollWantMs` (186, `i2chid.c`), `USBNT_VERSION_STR` (222, question 3), and the entries of the other NT files: `NtScsi*` (`ntscsi.c`, which needs the storage class's `UsbScsi*`), `NtInput*` and `NtCtl*` (`ntinput.c`, which needs `I2cHidInfo`, `SmbusInfo`, `TbtInfo`, the `Uvc*` and `Hid*` functions and the SCSI slots), `NtPs2*` (`ntps2.c`, which needs the touch pad files), `NtAudio*` (`ntaudio.c`, the audio class). `ntcli.c`, the generic client, needs only the foundation (`UsbClosePipe`, `UsbControl`, `UsbFindDesc`, `UsbGetDescriptor`, `UsbOpenPipe`, `UsbTransfer`, `UsbDevs`, the utilities), so it can be in the first image, registered in the class table as a device-arrival client. `ntdrv.h` includes `usbscsi.h` and `usbinput.h` (8-9), class headers that are not in either repository yet.
3. **`OsNotifyChange` is defined in `ntinput.c`,** which an HCD-only image cannot link: the host defines it elsewhere for that image.

**The unresolved names predicted** if the mirror's NT host files were linked unchanged with the files of section 5, and the reduction that answers each: `UsbPciRelocateAll` (`ntmain.c` 231): the call is dropped (relocation is left out). `UsbScsiInit` (232): dropped with the storage class. `UsbPollWantMs` (186): the fixed 200 ms kept (gap U14). `OsNotifyChange`: defined in a host file of the image (item 3). `NtScsi*`, `NtInput*` and `NtCtl*`, `NtAudio*`, `NtPs2*` (the dispatch and the entry, `ntmain.c` 34-73, 109, 194-195, 240-270): their files are left out of the HCD-only image and their calls dropped; the dispatch then completes those requests with `STATUS_INVALID_DEVICE_REQUEST`, as its `default:` does, and the entry returns `STATUS_NO_SUCH_DEVICE` where WINUSB 1.4 falls back to PS/2 alone. `NtCli*` (73, 270): kept, with `ntcli.c` in the image (item 2). How `src/nt` makes these reductions is rdc-usb-windows's; this record predicts them.
4. **No `ntddk.h` in `src/`, and no clash where a host file includes both.** `ntos.c` includes the kit's headers and then `usbnt.h`. The seam's own typedefs of `ULONG`, `UCHAR` and the rest must therefore not be made when the kit's `ntdef.h` has made them (a guard on the macro the kit's `ntdef.h` defines, to be read in each kit), since C89 does not allow a typedef twice. `OS_IRQL` becomes a 32-bit value on every host and `ntos.c`'s `OsLock` (597) returns its `KIRQL` widened. `OS_EVENT` becomes opaque storage with a stated capacity and alignment: a union of 32 bytes with a pointer and a `ULONG` in it, so aligned as a pointer. The host never uses the core's view of it: it defines a wrapper of its own (on NT `{ KEVENT Event; volatile LONG Signaled; }`, as `usbos.h` 60-63 has it today and `ntos.c` 623-685 uses it) and casts the storage to it, and asserts at compile time, in every kit, that the wrapper's size is at most the capacity and its alignment at most the storage's. A `KEVENT` is one dispatcher header (two to four bytes of type and size, `SignalState`, `WaitListHead`): 16 bytes aligned to 4 on x86, read in the NT 4.0 DDK's `NTDDK.H` (8660-8667, 8716-8718) and in the NT 3.51 and NT 3.1 kits' (7821-7827, 7876-7878; 5095-5100, 5151-5153), these two from a local extraction of those kits not yet checked against the SHA-256 the media list records (rdc-usb-windows `docs/media-and-kits.md`); 24 bytes aligned to 8 on amd64 with WDK 7.1. With `Signaled` the wrapper needs 20 bytes aligned to 4 on x86 and 32 aligned to 8 on amd64, which the union covers. The NT 3.5 kit is not held, so its layout is not read. Coverage is claimed for a kit only when the assertions have compiled with it (section 7, step 2); for NT 3.1 and 3.51 that waits for a compile with their own kits.
5. **The kernel calls NT 3.1 has.** rdc-usb-windows's load reading (`docs/testing/nt31-msvc6-nt4ddk-load.md`, emulator readings) found that NT 3.1 refuses an image linked with `-align:0x20` (the NT 4.0 DDK's `DRIVER_ALIGNMENT`), and that the DDK's header routes `IoCompleteRequest`, `KeRaiseIrql`, `KeLowerIrql` and `KeAcquireSpinLock` to entry points NT 3.1 does not export. WINUSB 1.4's `ntdrv.h` undefines and redeclares exactly these and the others it needs (16-62). The files of `src/` call no kernel function, so they add no import; the image links with `-align:0x200`, and its import table is checked against NT 3.1's exports (rdc-usb-windows `tests/guests/nt/checkexports.py`).
6. **One calling convention.** The DDK's flags compile with `-Gz` (stdcall by default); `HCD_OPS`'s function pointers and every core function then are stdcall in every unit, and `UsbLog` and `UsbFormat`, being variadic, are cdecl. Every unit of the image is built with the same flags; the host tests on GCC are a separate build.

**Compiler obstacles, by reading** (`grep` over the files that come, and the GCC reading of "What was read"):

| File and line | What | Where it falls |
|---|---|---|
| `usbos.h` 24 | `unsigned long long` (`ULONGLONG`, the harness's branch); MSVC 6.0 has no `long long` (C2632, `candidate/usbnt/README.md`) | the seam: only `OsEntropy` uses `ULONGLONG`, and it does not come, so the type is not carried |
| `usbos.h` 47 | `#include <ntddk.h>` | the seam: removed (item 4 above) |
| `usbos.h` 17 | `#include <stdarg.h>` for `va_list` (`usbnt.h` 20, `usbutil.c`) | a compiler header, not an operating system's; the rule check of task 0.4 lists it as allowed, or the seam is refused there |
| `usbcore.c` 1376 | `RL_LOG(...)`, a variadic macro (C99); MSVC 6.0 has none | left out |
| `usbcore.c` 1377 | `#include "pcireloc.c"`, a C file included as text | left out |
| `usbcore.c` 1387 | GCC extended `__asm__` (`CanMapHigh`, under `USB_WDM`) | left out |
| `usbcore.c` 12-17 | headers of parts that did not come | not carried (section 4) |
| `usbcore.c` 1299, 1573 | `static int NHp;` twice, two tentative definitions (valid C89) | left out |

Not found, by the search and by GCC's C89 reading of the mirror's files: declarations after statements (WINUSB 1.4's harness already builds with `-Wdeclaration-after-statement`, `build.sh` 7), `//` comments, designated initialisers (the operations tables are positional: `hcuhci.c` 914, `hcohci.c` 1024, `hcehci.c` 1236), `inline`, `long long` outside `usbos.h`, 64-bit arithmetic (no compiler helper is called), and calls of `memset`, `memcpy` or `memcmp` (WINUSB 1.4 has its own, `usbutil.c`). The largest local arrays in what comes are 256 bytes (`UsbLog`'s line, `usbutil.c` 211), so no stack probe is emitted. GCC reported only the `long long` (mirror `usbos.h` 20, candidate 24) and the variadic macro. The warnings MSVC 6.0 gives at `/W3` for the extracted files are not known: `usbcore.c` never compiled; each step of section 7 reads them.

## 7. The order of work, and how it is tested

Each step builds and is checked before the next; each is its own commit, with its rows of `ARRIVAL.tsv` and `docs/legal-provenance.md`.

1. **The source-range map and its check** (section 5), with its self-tests, written for the whole first cut. Checked: `arrival.py --self-test`, and the source part of `arrival.py ranges` (every line placed once, every pin matching), every destination reported pending. Each destination's token comparison switches on in the step that brings its file.
2. **The headers:** `src/include/usbos.h` and `src/include/usbnt.h`. Checked: the range check, with their two destinations now compared; the event storage's size and alignment assertions; a unit that includes them alone, and one that includes the kit's `ntddk.h` first, as `ntos.c` does, compile with MSVC 6.0 and the NT 4.0 DDK and with the Windows 2000 DDK, at `/W3` with no warning; the same with WDK 7.1 for amd64 (compile only).
3. **The files that move whole:** `dmapool.c`, `usbutil.c`, `usbhub.c`, then the three controller files, copied unchanged, `candidate/usbnt` kept whole until question 9 is answered; the setting renames follow as their own commit. Checked: the arrival check (whole files); each unit compiled alone with both MSVC kits, as `candidate/usbnt/README.md` records them now.
4. **`usbxfer.c`.** Checked: the range check; the unit with both kits; WINUSB 1.4's `tsyncrundown.py` run against it (`USB_SYNC_SOURCE`), which cuts `SyncDone` and `XferSync` out of the file it is given.
5. **`usbclass.c` and `usbenum.c`.** Checked: the range check; both kits; a host test of the class table: binding by interface class in WINUSB 1.4's order, the "claims its class" flag, the detach and service lists in WINUSB 1.4's orders, and an HCD-only table (the hub alone) under which a mass-storage device is logged "no driver for this device" and nothing claims it.
6. **`usbdisc.c`.** Checked: the range check; both kits; the image's units then link together with a minimal host for the link only (no run), with no unresolved name but the seam's services, which proves nothing of an excluded part is reached.
7. **The reduced harness:** WINUSB 1.4's harness with only `os.c` (its `HidTick` call removed), `boot.S`, `link.ld`, a reduced `main.c`, `stubhc.c` with a placeholder `XhciOps` that does not start, and the files of `src/`. Run in QEMU with a UHCI (`piix3-usb-uhci`), an OHCI (`pci-ohci`), an EHCI with companions (`ich9-usb-ehci1` and `ich9-usb-uhci1` to `3`), a hub and a device on each: start, enumeration, a control transfer, removal. Its runs are emulator readings, recorded in `docs/testing/`. Where it sits (`tests/harness` or beside the guests) is part of question 2.
8. **The first NT image,** in rdc-usb-windows (its `src/nt` with `ntos.c`, a reduced `ntmain.c` and `ntcli.c`): built with MSVC 6.0 and the NT 4.0 DDK, `-align:0x200`, its imports checked against NT 3.1's; loaded on the NT 3.1, 3.5, 3.51 and 4.0 guests in QEMU with a UHCI, an OHCI and an EHCI controller and a hub, keyboard and stick attached; its log compared, line by line with the trace prefix stripped, with the baseline reading of WINUSB 1.4 (its NT line, as it stood at 1.3) as released on the same guests and devices (being made now, in rdc-usb-windows): the same controllers found and started, the same devices enumerated at the same speeds and addresses, and for a device WINUSB 1.4 binds to a class driver, "no driver for this device" in the HCD-only image. Recorded in rdc-usb-windows's `docs/testing/`, as emulator readings, each with the number of times read.

Afterwards, not part of the first cut: the four-toolchain checks of Phase 6 (Open Watcom 2 among them), the fake host's suites of task 2.5 once record 0006 is agreed, and task 2.3's replacement of the seam.

## 8. Questions for the maintainers

Each written to be answered without reading the code; a recommendation is given and is not a decision.

1. **The approach.** WINUSB 1.4 keeps its whole USB layer and many other drivers (SD cards, touch pads, NVMe hot plug, Thunderbolt) in one file, `usbcore.c`. To build its UHCI, OHCI and EHCI code here: (a) cut the USB parts out into files of this repository, leaving the rest in the candidate folder for comparison (adopted for the work); (b) keep the file whole with a switch per excluded part; (c) rewrite the USB layer to record 0006's contract first. Recommended: (a). (b) leaves this repository building and testing code it excludes; (c) waits for a contract whose choices are open, though it is agreed under the maintainers' blanket decision (maintainers: "Existing and future").
2. **WINUSB 1.4's test kernel.** WINUSB 1.4 tests its controller code by booting a small kernel in an emulator. (a) Bring it later, cut down to the USB controllers, beside xHCI98's build-host suites (adopted for the work); (b) do not bring it, and rely on the build-host tests and the NT guests; (c) bring it whole. Recommended: (a); it is the one existing test of these three controller files against emulated hardware, and (c) brings SD, audio, video and touch pad code back in.
3. **The header names, the interim seam's place and the version header.** The first cut needs two headers: the services the code asks of its host, and the USB objects. (a) Keep WINUSB 1.4's names `usbos.h` and `usbnt.h` for now, in `src/include`, marked as WINUSB 1.4's seam carried until the contract replaces it, so that the controller files change in nothing but setting names; and do not carry `usbntver.h` (the core states its contract version, the driver its own); (b) this repository's own names now (as `rdcuos.h`, `rdcuusb.h`), each controller file's include line then a stated change; (c) the seam in `src/common` rather than `src/include`, which keeps `src/include` for the agreed contract but breaks the letter of `AGENTS.md` ("through the services declared in `src/include`"). Recommended: (a). The opaque event storage (gap U3) goes with it: (a) a fixed-size block the host fills and checks; (b) a pointer to an event the host creates. Recommended: (a), which keeps WINUSB 1.4's objects as they are.
4. **The source file names.** (a) WINUSB 1.4-style short names, `usbxfer.c`, `usbenum.c`, `usbclass.c`, `usbdisc.c`; (b) the `rdcu` prefix the outputs take (`rdcuxfer.c` and so on); (c) wait for roadmap question 18 (prefixes) and name them then. Recommended: (a): the outputs carry `rdcu`, these are sources, and a reader finds WINUSB 1.4's text by the name.
5. **The setting names not yet decided.** Under the rule "`RdcUsb` plus the parent's wording": `MaxPciBus` and `DisableControllers`, which come with discovery (question 8), as `RdcUsbMaxPciBus` and `RdcUsbDisableControllers`; `IntelRouteToXhci`, which does not come (the routing is xHCI98's), so (a) no name, or (b) `RdcUsbIntelRouteToXhci` if the NT host is to route before the xHCI core arrives; `PciHotPlug`, `NvmeAtBoot` and `RelocateBars`, in parts that stay out, named only when a part comes. Recommended: the two names as written, (a) for the Intel routing, and none for the rest. The two names are answered ("Decided", "Two more setting names"); the rest stays open.
6. **The trace prefix,** `"usbnt: "` today (`usbutil.c` 218), at the head of every log line. (a) `"rdcu: "`, fixed in the core; (b) the name of the driver that embeds the core, given by the host, as xHCI98's lines carry `"rdcuxhci: "`; (c) keep `"usbnt: "` until the first image has been compared with WINUSB 1.4 (its NT line, as it stood at 1.3). Recommended: (b); the comparison strips the prefix either way.
7. **WINUSB 1.4's own xHCI code (`hcxhci.c`).** It did not come; `src/xhci` starts from xHCI98's. (a) Never read; (b) read once, as interface documentation only, where xHCI98's adapter meets the foundation: it is the one existing code that fills `HCD_OPS` for xHCI (`DevInit`, `DevSetAddress`, `DevUpdate`, `StreamsOpen`), which is the adapter's interface (record 0005, section 6.1), no code taken; (c) carry it as an interim xHCI for NT 3.1 to 4.0 until the adapter exists. Recommended: (b). Answered by the maintainers, put to them as: "xHCI98's logic is the stronger base, but moving it into the core for DOS is about 21,000 lines plus the parked-stack work. USBNT's small xHCI driver (1,814 lines) already passed in the emulator on NT 3.1 to 4.0 and would fit the seam our NT and DOS drivers already use. How should xHCI reach DOS, NT 3.1 to 4.0 and Windows 95?" (maintainers: "xHCI98 move, plus USBNT as a stopgap"): (c), widened to DOS and Windows 95; record 0011 carries it, and withdraws this record's cut of the xHCI arm of discovery (section 4, item 4).
8. **Who finds the controllers for the first image.** NT 3.1 to 4.0 has no Plug and Play, so something must scan the PCI bus. (a) A scan helper here (`usbdisc.c`), for the hosts without Plug and Play (NT 3.1 to 4.0, and DOS later), which a Plug and Play host does not link; this is record 0006's choice 11 (b); (b) the scan in rdc-usb-windows's `src/nt`, which 0006 assumes (choice 11 (a)), the same code moving there. Recommended: (a) for the first cut, as evidence for choice 11; if (b) is chosen, the file moves unchanged.
9. **Move or copy.** (a) The files that come unchanged (the three controllers, the hub, the DMA pool, the utilities) move out of `candidate/usbnt` into `src/`, one copy, as `candidate/xhci98`'s files do; `usbcore.c`, `usbnt.h`, `usbos.h` and `usbntver.h` stay as the reference; (b) copy them, and keep the candidate whole until Phase 3 closes. Recommended: (a), once the copies have been compared and built; the first cut copied (section 5), since the unadapted candidate is the comparison base. Answered: keep the comparison copy for release 1 ("Decided").

## 9. Corrections to line references elsewhere

Found while making the map, for the editors of those documents (the records are proposed, so they are corrected in place; this record changes none of them):

| Where | Says | The lines are |
|---|---|---|
| Record 0005, section 4; record 0006, principle 4, choice 4, "The collection of controllers" | `UsbPollAll` 130-160 or 141-160 | 141-159 |
| Record 0005, section 4; record 0006, choice 4 | `UsbXferDone` 68-106 | 68-107 |
| Record 0005, section 4 | `UsbCancelPipe` 245-260; `XferSync` 281-325; `UsbWorkerIteration` 1301-1320 | 245-261; 281-324; 1301-1325 |
| Record 0006, G14 | `XferSync` 281-322 | 281-324 |
| Record 0006, `ctl_release` | `UsbReleaseController` 162-172 | 164-172 (161-163 is its comment) |
| Record 0005, section 5; `candidate/usbnt/README.md` | `UsbInit` 1978-2071; 1978-2066 | 1978-2065 |
| Record 0006, choice 4, "The collection of controllers" | EHCI companions 2042-2053 | 2031-2043 in `UsbInit`, 2152-2163 in `UsbPnpStart` |
| Record 0005, section 5; `candidate/usbnt/README.md` | `IntelRouteToXhci` 1347-1367 | 1347-1369 |
| Record 0005, section 5; `candidate/usbnt/README.md` | hot plug `Hp*` 1576-1955; 1548-1955 | 1548-1953 (the code from 1561); `NoteRouter` 1957-1960 |
| `candidate/usbnt/README.md` | enumeration and the root-port poll 676-1295; `UsbPnp*` 2067-2268 | 676-1296; 2067-2267 |
| Record 0006, principle 5 and `sleep` | `harness/os.c` 182-204 | `PollOnce` 182-190, `OsSleepMs` 192-200 |

## 10. The work done, and where it differed from this plan

Steps 1 to 7 of section 7 are made, and the decided setting names applied, on the files under `src/`; step 8 (the NT image, rdc-usb-windows's) is not. The readings of steps 1 to 6 below are of the build host, each read once unless it says otherwise; none of them is yet a record of `docs/testing/`, and no roadmap task is ticked by them. Step 7's are emulator readings, recorded in `docs/testing/usbnt-harness-first-reading.md` (its own part below).

**What was made.**

- **The map** (`scripts/arrival-usbnt/ranges.json`, checked by `ranges.py`): 52 ranges over the three source files and 35 edits, each pinned and with its reason. The source part and the six destinations compare with 0 differences. The check found the one change of linkage the cut needs, `BindInterfaces` (static in `usbcore.c`, called from `Enumerate` in another destination), before any destination existed.
- **The headers** in `src/include`: `usbos.h`, the interim seam, as section 6, item 4 specifies it (the event storage a pointer-aligned union of 32 bytes, `OS_ASSERT` and `OS_OFFSET` for the host's checks), and `usbnt.h`, with the class table's declarations inserted after the hub class's. `usbntver.h` is not carried.
- **The copies:** `hcuhci.c`, `hcohci.c`, `hcehci.c` in `src/uhci`, `src/ohci`, `src/ehci`, and `usbhub.c`, `dmapool.c`, `usbutil.c` in `src/common`, by the plan `scripts/arrival-usbnt/src-usbnt.json` and its manifest `src/ARRIVAL-usbnt.tsv`; whole-file comparison, 25,105 tokens, 0 differences with the renames applied. `candidate/usbnt` stays whole (question 9). Changed since, as a change of behaviour of its own: `src/ohci/hcohci.c`, an opt-in OUT packet budget, with none by default the parent's behaviour (record 0009, proposed; the regions of `scripts/arrival-usbnt/permitted-src.json`).
- **The extracted files** in `src/common`: `usbxfer.c` (usbcore.c 1-670), `usbclass.c` (843-926 and the table), `usbenum.c` (671-1325), `usbdisc.c` (1326-1330, 1457-1546, 1961-2065, 2268-2292), each with the edits of section 4.
- **The class table** as built: an entry (`USB_CLASS_DRIVER`) has a name, an interface class and subclass (or any), a flag for taking every interface of its class (audio and video in WINUSB 1.4), and attach, arrival, detach, service and tick entries; the hub class is the table's first entry, always, and binds only (its detach, its children's removal and its service stay where WINUSB 1.4 calls them, in `usbenum.c`); every other entry is registered by the embedder (`UsbClassRegister`), and the lists run in the order registered. WINUSB 1.4's own detach order (audio, HID, storage, generic client, Realtek reader, video) is therefore the embedder's to keep by registering in it. A build that registers nothing binds hubs only, and a device it cannot bind is logged "no driver for this device (no class driver in this build)".
- **xHCI controllers in `usbdisc.c`:** the scan still finds a controller of programming interface 0x30 and hands it to `AddControllerAt`, which logs "xHCI, left to the xHCI core" and frees its slot, as for an unknown interface; it is not added to the controllers, not started, and its ports are not routed (section 4, items 4 and 6).
- **The setting names** decided, by `scripts/arrival-usbnt/renames-src.json`, the rename map of the copies under `src/` (the plan and the range map name it; the candidate keeps the empty map): `RdcUsbUseInterrupts` in the three controller files, `RdcUsbVendorConfig` in `usbenum.c`, `RdcUsbUsb3Hubs` in `usbhub.c`, `RdcUsbDebugLevel` in `usbdisc.c`, and since `RdcUsbMaxPciBus` and `RdcUsbDisableControllers` in `usbdisc.c`. Each row lists where the name occurs in WINUSB 1.4's files that are not here: `ntmain.c` 221 and 272 and `ntos.c` 52, 54, 69 and 115, which rdc-usb-windows's `src/nt` takes (`ntos.c` with the wide strings of its settings table too), and the parts left out.

**The compiles** (`scripts/build-usb.ps1`): each of the ten files under `src/` and the two seam checks compiled alone with MSVC 6.0 and the NT 4.0 DDK, MSVC 6.0 and the Windows 2000 DDK, WDK 7.1's amd64 compiler and Open Watcom 2 (`wcc386`; the seam check with `ntddk.h` not, Open Watcom having no NT kit): every unit compiles with every toolchain, with no warning at `/W3` (`-w3`). The event assertions hold with each kit compiled with (16 bytes and 20 with `Signaled`, aligned to 4, on x86; 24 and 32, aligned to 8, on amd64); compiled outside the script, `seam_ntkit.c` also holds against the NT 3.51 and NT 3.1 kits' headers (the local extraction of section 6, item 4). A deliberately false assertion stops the compile (C2118).

**The first link** (step 6): every object under `src/` linked into one image with no entry point and no library, per toolchain. Each leaves the same 23 names unresolved, and all of them are the interim seam's services: `OsAlloc`, `OsDmaAlloc`, `OsEventInit`, `OsEventReset`, `OsEventSet`, `OsEventWait`, `OsFree`, `OsGetConfig`, `OsIn16`, `OsLock`, `OsLogStr`, `OsMapMmio`, `OsNotifyChange`, `OsOut16`, `OsOut32`, `OsOut8`, `OsPciRead`, `OsPciWrite`, `OsSleepMs`, `OsStallUs`, `OsTimeMs`, `OsUnlock`, `OsWakeWorker`. Nothing of an excluded part is reached, and nothing was stubbed. Four services the seam declares are not referenced by the code that came: `OsDmaFree`, `OsIn8`, `OsIn32`, `OsUnmapMmio`.

**The tests run:**

- `tests/host/tsyncrundown.py`, WINUSB 1.4's test, changed to read `src/common/usbxfer.c` (or the file its argument names): PASS under WSL with GCC 15.2 and the sanitizers, on `usbxfer.c` and on the candidate's `usbcore.c`. An MSVC or Open Watcom build of it is not made: it needs POSIX threads, C11 atomics and the sanitizers.
- `tests/host/test_class.c`, new: the class table with the real `usbxfer.c`, `usbenum.c`, `usbhub.c` and `usbutil.c` on a fake host of the seam (`tests/host/fakeseam.c`): the HCD-only build binding nothing and saying so; binding by class and subclass; alternate settings not offered; the claim flag; the lists in the order registered, reached from the real `UsbTick` and `UsbWorkerIteration`; the table's limit; no PCI, port or MMIO service reached. PASS with MSVC 6.0 and Open Watcom 2 (`scripts/test-usb.ps1`) and with GCC (C89, pedantic, sanitizers). The hub entry's own binding is not exercised: `HubAttach` drives control transfers, which need a controller model (task 2.5's fake host).

**Step 7, the reduced harness.**

- **What came.** The USB part of WINUSB 1.4's `harness/` (`boot.S`, `link.ld`, `harness.h`, `os.c`, `main.c`, `stubhc.c`, `build.sh`) and its QEMU driver and tests of the three controllers (`test/qharn.py`, `tbasic.py`, `tcompan.py`, `thotplug.py`) arrived unadapted in `candidate/usbnt/harness` and `candidate/usbnt/test`, by the candidate's plan, 0 differences (the candidate's folder rather than one of its own: the same source, commit, plan and manifest, and WINUSB 1.4's layout of `harness/` beside `test/` kept, as `test/host/tsyncrundown.py` already is). From them, `tests/harness` (the place proposed by `AGENTS.md`'s layout, tests in `tests`; question 2 stays open): `boot.S`, `link.ld` and `harness.h` unchanged, `os.c`, `main.c` and `stubhc.c` reduced by the plan `scripts/arrival-usbnt/harness-usbnt.json`, its path rule `../src/` and 24 regions and one entry of `scripts/arrival-usbnt/permitted-harness.json`, each with its reason, 0 differences beyond them: `os.c`'s event kept in the seam's opaque `OS_EVENT` through a wrapper of its own (section 6, item 4), `HidTick` replaced by the class table's `UsbClassTick` (section 4, item 2), the host services the interim seam does not carry (U12, U13) and the class drivers' host calls not carried; `main.c` without the storage, HID, reset, Plug and Play, Thunderbolt and stand-in commands and headers, the worker every 100 ms (U14). Not carried: `build.sh` (its flags and link are the runner's) and the audio, I2C, PS/2, SMBus and video stand-ins.
- **What was written new.** `tests/harness/tclass.c`, a test class the harness registers in the class table: a client of every device (GET_DESCRIPTOR compared with enumeration's, GET_STATUS, every pipe closed on detach), the interrupt IN endpoint of every HID interface read, and the bulk endpoints of a bulk-only storage interface (INQUIRY, TEST UNIT READY, READ CAPACITY, WRITE and READ of one block), with its own accounting. It is not a class driver; none of WINUSB 1.4's was brought (condition 2 of section 1). `tests/harness/run_harness.py` builds the images and runs, drives and judges each configuration in QEMU.
- **Built** with GCC 15.2 and GNU Binutils 2.46 (WSL Ubuntu), WINUSB 1.4's flags with the include path made `src/include`, as four images (the three controllers, each alone): no warning from any unit. An Open Watcom build is not made; what it would need is in `tests/harness/README.md`.
- **Read** in QEMU 11.1.0, twice, nine configurations (UHCI; OHCI; EHCI with three UHCI companions; EHCI with an OHCI companion; EHCI alone; and the one-controller images on their own machines and one on the EHCI-and-UHCI machine): 325 checks a run, 319 passed, none failed, 6 not read, the same in both runs. Every controller found, started, its ports counted; every device enumerated at its speed on its controller and port, its descriptors and strings read, a control transfer, the devices behind a hub, an interrupt and a bulk transfer, hot plug, every unplug detected and the device released, and no pipe left open at the end. No fault of `src/` was found. Not read: anything behind a high-speed hub (QEMU's hub is full speed), a full-speed device or hub on EHCI alone and USB 2.0 devices on an EHCI never configured (QEMU refuses or does not present them), low speed, isochronous transfers, interrupts, device and controller reset, and WINUSB 1.4's own emulator tests, which need its class drivers.

**Where it differed from the plan above.**

- The range check is its own script, `ranges.py`, not a command of `arrival.py`; `arrival.py` gained the rename map a plan names and asks the candidate's regions to be in the manifest only with the candidate's plan.
- The files are copied, not moved (question 9).
- The class table's walk keeps WINUSB 1.4's name `BindInterfaces`, made external; section 4's `UsbClassBind` was a label.
- `scripts/test-usb.ps1` and the fake host `tests/host/fakeseam.c` are added; the compile checks of the seam are in `tests/compile`.
- The setting names were applied after step 6, by their own map, as asked, rather than with step 3.
- Step 7's `stubhc.c` needed no placeholder `XhciOps`: `usbdisc.c` no longer names it (section 4, item 4), so the file arrived unchanged in its code.
- Step 7 read EHCI with UHCI companions and with an OHCI companion, and EHCI alone, but a hub only behind a companion: QEMU's `usb-hub` is a full-speed device, which QEMU does not attach to an EHCI with no companion.
- Step 7 reads transfers through a test class of the harness's own, not through WINUSB 1.4's class drivers, which are not in this repository; WINUSB 1.4's own emulator tests are not run.

## What stays

Every rule of `AGENTS.md`. The candidate's `usbcore.c`, `usbnt.h`, `usbos.h` and `usbntver.h`, unchanged, and the mirror. Records 0003 to 0007 as they stand. No code moves because of this record until the maintainers have seen it; the work follows the approach of section 1 meanwhile, step by step as section 7 orders it, and stops where a maintainer's answer changes it.

## How it will be tested

As section 7 gives it, in short: the source-range check and its self-tests; each unit compiled alone with MSVC 6.0 and the NT 4.0 DDK and with MSVC 6.0 and the Windows 2000 DDK, with WDK 7.1 for amd64 as a compile only; WINUSB 1.4's `tsyncrundown.py` against `usbxfer.c`; a host test of the class table and of the HCD-only build; a link of the image's units with nothing of an excluded part reached; the reduced harness in QEMU; and the first NT image on the NT 3.1, 3.5, 3.51 and 4.0 guests, compared with the baseline reading of WINUSB 1.4 (its NT line, as it stood at 1.3) as released. Each reading is recorded in `docs/testing/` (the harness here, the guests in rdc-usb-windows), called an emulator reading where it is one, with how many times it was read.
