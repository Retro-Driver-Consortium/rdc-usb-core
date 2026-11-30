# 0005 - The common code: its foundation, and the adapters to it

**Status: Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). The maintainers agreed the foundation and the explicit xHCI adapter placement ("Decided").** The remaining open points are listed below.

## Decided

Decided by the maintainers, and the base of this record:

- **The foundation of `src/common` and the contract** is WINUSB 1.4's transfer, controller-operations, completion-queue and work and deferred execution model (maintainers).
- **xHCI98's controller engine and its connection manager** sit behind explicit adapters to that foundation; xHCI-specific enumeration states and slot and route logic are kept in `src/xhci` (maintainers).
- **WINUSB's BIOS hand-back and its platform-specific strengths** are carried separately, not as part of the foundation (maintainers).
- **The bases of the cores:** xHCI98's core for `src/xhci` (record 0002), WINUSB 1.4's code for `src/uhci`, `src/ohci` and `src/ehci` (record 0003), xHCI98's connection manager for `src/usb4` (record 0004) (maintainers).
- **Arrival order:** "Any order, core by core": each core takes its base when its comparison is agreed (maintainers). The fixed order (the layout, then the WINusb code, then the xHCI98 code) is dropped.
- **16-bit:** "No, 32-bit only" (maintainers), their answer to whether a 16-bit build of the cores is required. Read as: no 16-bit build of the cores or of `src/common`; on x86 they are 32-bit flat code; the amd64 WDM build (WDK 7.1) is native 64-bit code, its pointers and size types following the target, with device (DMA) addresses still 32-bit, below 4 GB; only thin front ends in the embedders are 16-bit. The reading is confirmed: "Yes, that reading" (maintainers; `docs/roadmap.md`, question 21, answered).
- **Behaviour only WINUSB or WINUSB 1.4 has that the older systems need** (BIOS hand-back at restart, PCI hot plug done by the driver, WINUSB's vendor quirks) arrives "With the older systems' phases" (maintainers).
- **The compilers:** MSVC 6.0 with the Windows 2000 DDK; MSVC 6.0 with the NT 4.0 DDK ("MSVC 6.0 + NT 4.0 DDK"; whether its output loads on NT 3.1 is read in a guest first); WDK 7.1 for amd64; Open Watcom 2, the installed snapshot pinned (maintainers).
- **The grant** for WINUSB and WINUSB 1.4 is recorded in `docs/legal-provenance.md` as the maintainers report it; what that record leaves open is listed there.

## What this record is

The comparison of how the three projects' cores meet their hosts and what shared code each has (sections 1 to 3), kept as the evidence; then, under the decision, what the foundation is taken from (section 4), what is kept out of it (section 5), and the adapters that connect xHCI98's engine and connection manager and WINUSB's strengths to it (section 6), each named as work with the files on each side. Record 0006 states the contract the foundation and the adapters meet.

It changes no code and no rule. Nothing of any project's code is copied here. Function, type and file names, signatures described in prose, line ranges and line counts are given as facts so that a reader with the same commit can check each claim.

## The projects, as read

| Project | Where | Commit | Licence, as it states it | Its own seam |
|---|---|---|---|---|
| xHCI98 3.6.0.0 | https://github.com/yeokm1/xhci98 | `044021d01` | GPL-2.0-or-later | `src/hcd_svc.h`, `src/xhci_hw.h`, `src/xhci_compat.h` |
| WINUSB 1.2 | `external/WINUSB` | `931b07f` | GPL-3.0 | `src/core/core.h` (the `plat_*` declarations) |
| WINUSB 1.4 (its NT line, as it stood at 1.3) | `external/USBNT` | `bf571d2` | GPL-3.0 | `src/usbos.h` |

What arrives from each, and on what basis, is recorded in `docs/legal-provenance.md`.

Line numbers below are of the commit named. "Read" means the lines were read; "outline" means only the function list was read; "grep" means only a search was made. What a row does not name was not read.

**xHCI98, read:** `src/hcd_svc.h` (202 lines, whole); `src/xhci_compat.h` (175, whole); `src/xhci_hw.h` lines 1-30, 216-248, 750-1000 and its prototype list; `src/xhci_cmd.c` lines 100-145, 240-265, 360-385; `src/xhci_pci.c` outline; `src/xhci_mem.c` lines 1-60 and outline; `src/hcd_svc.c` lines 60-84, 176-246, 383-428, 500-590, 745-871 and outline; `src/hcd_dma.c` lines 1-40; `src/sources` lines 14-123; the opening comments of `src/xhci_topo.c`, `xhci_desc.c`, `xhci_enum.c`, `xhci_hub.c`, `xhci_sshub.c`, `xhci_tol.c`, `xhci_retry.c`, `xhci_log.c`, `xhci_snap.c`, `xhci_xfer.c`, `xhci_pipe.c`, `xhci_regsrc.c`, `src/xhci_xfer.h` lines 1-40, `src/xhci_usbport.h` lines 1-80; `test/test_harness.h` lines 1-60, `test/test_cmd.c` lines 51-100 and 430-530 and outline, `test/run-host-tests.cmd` lines 1-40. Grep only: the kernel calls of every `src/xhci_*.c` and `src/hcd_*.c`. Not read: `src/cm`, `src/net`, `src/uas`, the bodies of `hcd_enum.c`, `hcd_hub.c`, `hcd_io.c`, `hcd_urb.c`, `hcd_cfg.c`, `hcd_ctl.c` (beyond the grep hits cited), `hcd_dev.c`, and the other host test files.

**WINUSB, read:** `src/core/core.h` (302, whole), `src/core/usb.h` (349, whole), `src/core/hub.c` (176, whole), `src/dos/dosent.asm` (50, whole), `src/vxd/w4gplat.c` (56, whole), `src/inc/wdmbr.h` (128, whole), `src/tests/host/tp/tp.h` and `run.sh` (whole); most of `src/core/usb.c` and `src/dos/platdos.c`; `src/vxd/platvxd.c` lines 1-600, 1250-1650, 1855-1966; parts of `corent.c`, `winlib.c`, `pci.c`, `xhci.c`, `uhci.c`, `pnp.c`, `vxdent.asm`, `usbwdm.c`, `src/dos/winstor.asm`. Grep only: `ohci.c`, `ehci.c`, `hid.c`, `msc.c`, `nhi.c`, `tbt.c`, `ptp.c`. Not read: `uaudio.c`, `uvc.c`, `icm.c`, `ps2.c`, `dsvxd.c`, `pnpblk.c`, the bodies of `winusbw.c`, `usbd.c`, `winpdr.c`, `win4g.asm` and of the host tests.

**WINUSB 1.4, read:** `src/usbos.h` (120, whole), `src/usbnt.h` (437, whole), `src/ntos.c` (976, whole), `src/ntmain.c` (308, whole), `src/ntdrv.h` (149, whole), `src/dmapool.c` (114, whole), `src/SOURCES`, `build/ntbuild.sh`, `build/wdmbuild.sh`, every file of `harness/` but `main.c` (read around `kmain`); parts of `usbcore.c`, `wdmmain.c`, `wdm.h`, `usbsleep.h`, `usbdi.c`, `ntscsi.c`, `ntinput.c`, the `hc*.c` files, two host tests and `test/qharn.py`. Not read: the function bodies of `usbhub.c`, `usbmsc.c`, `usbhid.c`, `tbt.c`, the class drivers, `wdmbus.c`, `wdmtree.c`, `wdmflt.c`.

## 1. The seam as it is

### xHCI98

xHCI98's core is not behind one header. Three layers meet in it (`src/sources` lines 17-38):

- **The pure core:** ring, context, capability, port, memory carve, topology, descriptor, log, transfer engine and the pure halves of hub, enumeration, tolerance and retry (`xhci_mem.c`, `xhci_ring.c`, `xhci_caps.c`, `xhci_port.c`, `xhci_ctx.c`, `xhci_topo.c`, `xhci_desc.c`, `xhci_log.c`, `xhci_xfer.c` and others). They include no DDK header: under `XHCI_HOST_TEST` `src/xhci_compat.h` (lines 25-111) gives them the DDK's type names, `KSPIN_LOCK` and `KIRQL` among them, without `ntddk.h`. Each file's opening comment says "IRQL: any".
- **The adapted files:** `xhci_init.c`, `xhci_cmd.c`, `xhci_evt.c`, `xhci_pci.c` and `xhci_dbg.c`, once a usbport miniport, whose usbport services were replaced by the `HcdSvc*` functions of `src/hcd_svc.h` (its comment, lines 1-37). They still make a few kernel calls directly (below).
- **The HCD:** the `hcd_*.c` files, a WDM host controller driver that plays usbport's part (`src/hcd_svc.h` lines 39-67, the key to the kept files' comments). It owns enumeration, hubs, the URB path, DMA, PnP and power.

So the seam a core sees is the union of:

- `src/hcd_svc.h`: `HcdSvcWaitMs`, `HcdSvcConfigSpace` (and `HcdSvcConfigBytes`), `HcdSvcArmTimer`, `HcdSvcRequestResetWhy`, `HcdSvcRequestResetPlaced`, `HcdSvcRecordWhyLocked`, `HcdSvcWhyStageLocked`, `HcdSvcWhyPlaceLocked`, `HcdSvcDmaNotStopped`, `HcdSvcControllerLock`, `HcdSvcEventRing`, `HcdSvcDoorbell` (lines 103-161), plus the test-build-only `HcdInj*` hooks (lines 163-200).
- `src/xhci_hw.h`, "The core's call-outs to the device layer" (lines 882-1000): `XhciRootHubInit`, `XhciRootHubPortEvent`, `XhciRootHubDeferredWork`, `XhciSlotInit`, `XhciSlotTransferEvent`, `XhciSlotCommandEvent`, `XhciSlotCommandLost`, `XhciSlotDeferredWork` and others, implemented in `src/hcd_dev.c`. These are upcalls from the controller core into the host's device layer.
- Direct kernel calls in the adapted files (grep over `src/xhci_*.c`): `KeAcquireSpinLock`/`KeReleaseSpinLock` on the lock `HcdSvcControllerLock` returns (`xhci_cmd.c` 134-139, `XhciControllerLockAcquire`/`Release`); `KeStallExecutionProcessor` (`xhci_init.c` 1115 and 3771, `xhci_pci.c` 331 and 419); `READ_REGISTER_ULONG`/`WRITE_REGISTER_ULONG` (`xhci_pci.c` 41 and 47, `XhciRead32`/`XhciWrite32`); `InterlockedIncrement` (`xhci_cmd.c` 477-481); `KeRaiseIrql(HIGH_LEVEL)`, `DbgPrint` and a port 0xE9 write in the test flavour's trace (`xhci_dbg.c` 218-301).

The register accessors, configuration access and bounded waits are functions, not macros (`src/xhci_hw.h` lines 1-15: "this layer is the only place that dereferences BAR0"), which is what lets a host test model the controller (`test/test_cmd.c` 312-447 defines `XhciRead32` and the rest over a model).

### WINUSB

One 32-bit core in `src/core` is linked, unchanged, into each front end: once into a flat binary for DOS with `src/dos/platdos.c` and `dosent.asm`, once into the VxD with `src/vxd/platvxd.c` and `vxdent.asm` (`src/build.sh` 55-104). The seam is the set of extern `plat_*` functions declared in `src/core/core.h` lines 63-90, bound at link time; there is no table of function pointers. Two more channels carry shared state: the 2048-byte control block `struct wincb *cb` (`core.h` 271; declared in `src/inc/winapi.h` 161-213), which the core reads and writes directly (for example `usb.c` 98, 249, 257-260), and `struct core_params` passed to `core_init` (`winapi.h` 382-391).

Port I/O, `irq_save`/`irq_restore` and the CPU helpers are Open Watcom `#pragma aux` inline assembly in `core.h` lines 25-54, so the seam as written is tied to that compiler. PCI configuration access is not a host service: `src/core/pci.c` lines 4-62 drive mechanism #1 on ports 0CF8h/0CFCh itself, inside `irq_save`, on every front end.

### WINUSB 1.4

`src/usbos.h` (120 lines) is the whole seam; its comment (lines 4-7) says the portable code talks to the outside world only through it, and names two implementations, `src/ntos.c` for NT and `harness/os.c` for a bare-metal test kernel. The services are extern functions bound at link time. Two hooks more are declared beside it: `OsNotifyChange` (`usbnt.h` 410-435) and the class drivers' `OsKbdInput`, `OsMouseInput`, `OsMousePan` (`usbinput.h` 49-51) and `OsScsiMediaChange` (`usbscsi.h` 101).

Without `USB_HARNESS`, `usbos.h` includes `ntddk.h` (lines 41-53), so every core file sees the DDK in the driver build, although a grep over `hc*.c`, `usbhub.c`, `usbcore.c`, `usbutil.c` and `dmapool.c` finds no kernel call in them. One `ntos.c` serves NT 3.1 to 4.0 and 2000/XP alike (`build/wdmbuild.sh` line 7 lists it, compiled with `USB_WDM`); its only `USB_WDM` branches are `NtSetCancelRoutine` (538-545), the import resolution (687-846) and the clock check (848-910).

### Service by service

"Same" means the three agree in substance; "differs" says how; "absent" means that project's core does not ask for it.

**Memory (general)**

| | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| Asked of the host | Absent from the core: the core allocates nothing; its state is the `XHCI_EXTENSION` (`xhci.h` 5445-9082) the host allocates and passes in. The HCD's pool is `ExAllocatePoolWithTag` in `hcd_pool.c` alone (`xhci_compat.h` 1-15). | Absent as a service: `kmalloc`, `kmalloc_align`, `kfree` are the core's own first-fit allocator over one pool the front end hands in (`winlib.c` 284-407). | `OsAlloc`/`OsFree` (`usbos.h` 56-57): zeroed, non-paged, no alignment promise; `ExAllocatePool(NonPagedPool)` (`ntos.c` 334-349); a bump allocator in the harness (`harness/os.c` 125-141). |
| Context | n/a | Any: the free list is guarded by `irq_save`; never blocks, NULL on exhaustion. | Not stated in the header; non-paged pool on NT is callable at or below DISPATCH_LEVEL. |

**DMA memory and physical addresses**

| | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| Shape | One common buffer per controller, allocated by the host (`hcd_dma.c` lines 1-26: one `AllocateCommonBuffer` from an adapter got with `IoGetDmaAdapter`, `Dma32BitAddresses`) and carved by the core (`xhci_mem.c`, `XhciComputeLayout` line 61, `XhciCheckResourceBase` 641). Later allocations (event ring window, staging, stream blocks) are the host's too (`hcd_dma.c` 10-24; `HcdSvcEventRing`, `hcd_svc.c` 832-847). | One physically contiguous pool for the whole core, from the front end: an XMS block in DOS (`winstor.asm` 5017-5039, 5154-5157), `vmm_page_alloc` with PageContig, below 4 GB, 64K aligned in the VxD (`platvxd.c` `core_start` 1534-1547). `vphys`/`pvirt` are offset arithmetic within it (`winlib.c` 295-304). | `OsDmaAlloc(Size, &Phys)`/`OsDmaFree` (`usbos.h` 58-59): zeroed, contiguous, page-aligned, below 4 GB, physical address returned as 32 bits; `MmAllocateContiguousMemory` with highest address 0xFFFFFFFF and `MmGetPhysicalAddress` (`ntos.c` 351-377). The core sub-allocates 32 B to 4 KB blocks that do not cross a page (`dmapool.c` 52-114). |
| Address limit | Below 4 GB (`hcd_dma.c` 167-170 refuses a common buffer with a high part). | Below 4 GB, 32-bit. | Below 4 GB, 32-bit. |
| Client buffers | With the setting `XhciDmaStaging` at 1 the HCD stages every transfer's data through common buffer; at 0, its default (`xhci98.inf`; `xhci_stage.c`, `XhciStagingOn`), the controller is given the client's own memory. Every allocation the controller can name is common buffer, and no map register is asked for a transfer (`hcd_dma.c` 10-24). The pure transfer engine takes a scatter/gather list and splits at 64 KB (`xhci_xfer.h` 19-24). | Every DMA buffer must be pool memory; others are bounced (`usb.c` 10, 69, 437-443; `usbwdm.c` 384-385). | A transfer carries one 32-bit physical address or a list of 32-bit page frames (`USB_XFER`, `usbnt.h` 136-158); the host translates and bounces pages above 4 GB (`ntscsi.c` `SrbPages` 301-339). |
| Bus address | Through the DMA adapter. | CPU physical address taken as the bus address. | CPU physical address taken as the bus address; no adapter object anywhere (grep for `IoGetDmaAdapter`, `HalGetAdapter`, `AllocateCommonBuffer` finds none). |

**Locks**

| | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| Shape | One spin lock per controller, created once by the host outside the zeroed extension, reached by `HcdSvcControllerLock` (`hcd_svc.h` 30-32; `hcd_svc.c` 868-871); taken with `KeAcquireSpinLock` in `XhciControllerLockAcquire` (`xhci_cmd.c` 112-139). Innermost: nothing that calls out of the driver is called under it. | None: `irq_save`/`irq_restore` (pushfd/cli, popfd; `core.h` 38-41) for short sections; the front ends serialize the rest (section 3). | One global lock for every controller's schedules and transfer state, `OsLock`/`OsUnlock` (`usbos.h` 88-89): `KeAcquireSpinLock` on one lock (`ntos.c` 597-608); no-ops in the harness (`harness/os.c` 248-256). |
| Context | Entry at or below DISPATCH_LEVEL, DISPATCH_LEVEL while held (`xhci_cmd.c` 128-130). | Any. | DISPATCH_LEVEL while held on NT. |
| Completions under it | No: completion is `XhciSlotDeferredWork` with the lock released (`xhci_hw.h` 985-993). | n/a | No: `UsbXferDone` queues with the lock held, `UsbPollAll` runs callbacks after releasing it (`usbcore.c` 68-106, 141-160). |

**Interrupt masking and synchronization with the interrupt path**

| | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| Asked of the host | Absent from the core; the HCD uses `KeSynchronizeExecution` itself (grep: `hcd_ctl.c`, `hcd_msgnt.c`, `hcd_poll.c`). | `irq_save`/`irq_restore` in the core (`core.h` 38-41). | Absent: `OsRaise`/`OsLower` (`usbos.h` 92-93) raise to DISPATCH_LEVEL for "no thread switches" in short timed sequences (`ntos.c` 610-621), which does not mask the device interrupt. |
| What the interrupt entry touches | `XhciIsr` acknowledges USBSTS.EINT and IMAN.IP and touches no software state beyond counters (`xhci_hw.h` 793-799). | The `irq` op acknowledges and sets `hc->pending` (`uhci.c` 246-254, `xhci.c` 426-435). | `XhciInterrupt` acknowledges USBSTS and IMAN only (`hcxhci.c` 1595-1610), called without `OsLock` (`ntmain.c` `Isr` 126-137). |

The three acknowledge the controller in the interrupt entry and defer the rest of the work, but not all touch registers and counters alone: WINUSB's `irq` operations set `hc->pending`, and WINUSB 1.4's `OhciInterrupt` clears the HCCA's done-head word `Hcca[33]` (`hcohci.c` 927-948). The state an interrupt entry may share with the other contexts is stated in record 0006 (its choice 10).

**Delays**

| | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| Busy wait | `KeStallExecutionProcessor`, called directly (`xhci_init.c` 1115, 3771; `xhci_pci.c` 331, 419). | `plat_udelay` (`core.h` 74): TSC busy-wait (`platdos.c` 119-123; `platvxd.c` 120-128 with a port 80h fallback; `w4gplat.c` 25-29). `udelay`/`mdelay` wrap it (`winlib.c` 242-270). | `OsStallUs` (`usbos.h` 62), "any IRQL": `KeStallExecutionProcessor` in 50 us pieces (`ntos.c` 379-388). |
| Waiting that gives up the processor | `HcdSvcWaitMs`, PASSIVE_LEVEL only (`hcd_svc.h` 11-13; `KeDelayExecutionThread`, `hcd_svc.c` 70-78); below PASSIVE the callers stall instead, by `ext->InitBelowPassive` (`xhci_hw.h` 230-233; `XhciDelayMs`, `xhci_pci.c` 400). | Absent: every delay is a busy wait, and may run with interrupts disabled. | `OsSleepMs` (`usbos.h` 64), "worker context only": `KeDelayExecutionThread`, falling back to a stall above PASSIVE (`ntos.c` 414-424); in the harness it spins while calling `UsbPollAll` (`harness/os.c` 182-200). |

**Time**

| | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| Clock | Absent as a service: the tolerance clock is a tick count the host advances from a timer DPC (`hcd_svc.c` `hcdTolDpc` 383-404, `HcdTolNow` 423-426); the HCD reads `KeQuerySystemTime` itself (grep: 14 `hcd_*.c` files). The pure files take time as an argument. | `plat_ms` (`core.h` 73): milliseconds from the TSC calibrated against the PIT (`platdos.c` 114-117, `calibrate` 666-698) or against `vmm_system_time` (`platvxd.c` 114-118, 579-593). | `OsTimeMs` (`usbos.h` 63), monotonic milliseconds: tick count times the time increment under a spin lock, re-measured against the real-time clock once on NT 3.1 to 4.0 (`ntos.c` 390-412, 868-909); the TSC in the harness (`harness/os.c` 98-123). |

**Timers and deferred work**

| | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| One-shot timer | `HcdSvcArmTimer(ext, ms, context, length, callback)` (`hcd_svc.h` 18-26, 118-119): the callback runs once at DISPATCH_LEVEL from a timer DPC, on a private copy of up to 32 bytes of context; it cannot be cancelled; a refusal is reported; an arm of the same callback supersedes a pending one (`hcd_svc.c` 500-585). Its one user is the command watchdog (`xhci_cmd.c` 240-262). | Absent. | Absent. |
| "Call me soon" | `HcdSvcRequestResetWhy` and kin wake the host's controller thread for recovery (`hcd_svc.c` 745-807, `HcdThreadWake`). | `plat_kick` (`core.h` 83): DOS sets a flag that bypasses the 40 ms poll throttle (`platdos.c` 644-647, 876-890); the VxD schedules a global event that runs `core_poll` (`platvxd.c` 332-338, 378-385). | `OsWakeWorker` (`usbos.h` 102): `KeSetEvent` on the worker's event (`ntos.c` 912-923). |
| Periodic tick | The host's: a frame timer and the tolerance clock (`hcd_svc.c` 327-426), the controller thread's 100 ms health poll (`hcd_svc.h` 56). | The front end's: INT 08h and the RTC at 256 Hz in DOS (`winstor.asm` 1114-1138, 1430-1444); `vmm_set_timeout` every 10 or 16 ms in the VxD (`platvxd.c` 405-417). | The host's: a 1 ms periodic timer DPC calls `UsbTick` (`ntmain.c` 90-113; `wdmmain.c` 878-896). |
| A thread of its own | The host's controller thread (`PsCreateSystemThread`, `hcd_ctl.c` 5171). | None. | One worker (`ntmain.c` `WorkerThread` 176-206; `wdmmain.c` 902-932); `OsInWorker` answers whether the caller is it, and is true before it exists and always in the harness (`ntos.c` 912-923; `harness/os.c` 302-310). |
| Waiting for an event | The host's. | Absent: synchronous transfers spin on the controller's `poll` op (`usb.c` `usb_wait` 403-420). | `OsEventInit/Set/Reset/Wait` (`usbos.h` 96-99); the wait is worker-only, polls `UsbPollAll` for a short time and then waits in 50 ms slices, or polls and stalls above PASSIVE (`ntos.c` 623-685). |

**PCI configuration access**

| | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| Shape | Per controller, no bus address: `HcdSvcConfigSpace(ext, read, buffer, offset, length)` (`hcd_svc.h` 104-105), an IRP_MN_READ_CONFIG or IRP_MN_WRITE_CONFIG to the PCI PDO (`hcd_svc.c` 176-246). | In the core: mechanism #1 ports (`pci.c` 4-62). | By bus, device, function: `OsPciRead`/`OsPciWrite`, size 1, 2 or 4 (`usbos.h` 67-68); `HalGetBusDataByOffset` resolved at run time, or ports 0CF8h/0CFCh under a spin lock where NT 3.1 lacks it (`ntos.c` 428-519). |
| Context | PASSIVE_LEVEL only; refuses above it rather than blocking (`hcd_svc.h` 14-17; `hcd_svc.c` 188-191). | Any (inside `irq_save`). | Not stated in the header; the port path takes a spin lock. |

**MMIO and port I/O**

| | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| Mapping | The host maps the register window (`MmMapIoSpace`, grep: `hcd_ctl.c`) and hands it in the resources to `XhciInitController` (`xhci_hw.h` 219-240). | `plat_mmio(phys, len)` (`core.h` 75): uncached mapping, by page-table edits in DOS (`platdos.c` 131-164), `vmm_map_phys` in the VxD (`platvxd.c` 130-138); `usb_map` keeps each mapping for good (`usb.c` 76-90). | `OsMapMmio(Bus, Phys, Len)`/`OsUnmapMmio` (`usbos.h` 71-72): `HalTranslateBusAddress` then `MmMapIoSpace` (`ntos.c` 563-586); identity in the harness. |
| Access | Functions: `XhciRead32`, `XhciWrite32`, `XhciReadOp`, `XhciWritePortsc`, `XhciWriteDoorbell` and the rest, "IRQL: any" (`xhci_pci.c` 34-212). | Volatile pointer macros `RD32`/`WR32` and inline `inb`/`outb` (`core.h` 26-61). | Volatile macros `MmioRd32`/`MmioWr32` (`usbos.h` 80-85); port I/O through `OsIn*`/`OsOut*` (73-78). |

**Interrupt connection**

| | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| Who connects | The host (`IoConnectInterrupt` and message-signalled connection, `hcd_ctl.c` 3092-3252, 3547-3553). | The core asks: `plat_irq_attach`/`plat_irq_detach` (`core.h` 71, 82); the DOS side only records bits in `cb->irqmask` (`platdos.c` 629-642), the VxD virtualizes the line with VPICD (`platvxd.c` 294-320). The core chooses interrupt or polling itself and reads the ELCR ports (`usb.c` 179-225). | The host, and only on NT 3.1 to 4.0 with `UseInterrupts=1`, default 0 (`ntmain.c` 139-170); 2000/XP connects none and polls (grep: no `IoConnectInterrupt` in `wdm*.c`). |

**Logging**

| | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| Shape | The core keeps an in-memory note ring (`xhci_log.c`, 430 lines; recording separate from emission, `xhci_log.h` 1-25); the host flushes it at PASSIVE_LEVEL from its thread (`hcd_log.c` `HcdLogFlush` 419). | The core formats (`ksnprintf`/`kprintf`) into a 16K ring and calls `plat_putc` per character when `dbg_level` is set (`winlib.c` 205-240); the sink is port E9h or COM1, and the text screen in DOS (`platdos.c` 34-105). | The core formats (`UsbVFormat`, `UsbLog`, `usbutil.c` 84-223) and calls `OsLogStr` with a line; the host keeps a 32 KB ring and sends it to a COM port or `DbgPrint` (`ntos.c` 925-976); `OsLogRead` reads the ring back. |

**Configuration values**

| | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| Shape | Pushed: the host reads the registry (`RtlQueryRegistryValues`, `hcd_ctl.c` 310-335, 1288) and stores values and their read status in the extension; the core takes them as fields (for example `XhciImodIntervalChoose`, `xhci_init.c` 1369-1380). | Pushed: bit flags `cb->opts`/`opts2` set from the DOS command line, `SYSTEM.INI` or the registry (`platvxd.c` 1257-1363; `pnp.c` from 82). | Pulled: `OsGetConfig(name, default)` (`usbos.h` 111), a named DWORD from a fixed table of 66 names read once from the registry (`ntos.c` 51-118, 155-211); the build fails if code names a value missing from the table (`build/ntbuild.sh` 13-15). |

**Other services**

| Service | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| Report a controller failed, ask for recovery | `HcdSvcRequestResetWhy`/`Placed` and the `Why` recorders (`hcd_svc.h` 120-149); the host masks interrupts, marks it failed and wakes its thread (`hcd_svc.c` 745-807). | Absent; the core falls back to polling after an interrupt storm (`usb.c` 239-251, 370). | Absent from the seam. |
| DMA could not be stopped | `HcdSvcDmaNotStopped`: the host keeps the block for the rest of the boot (`hcd_svc.h` 33-37; `hcd_svc.c` 849-862). | Absent. | Absent. |
| A doorbell notice | `HcdSvcDoorbell`, for the host's poll delivery (`hcd_svc.h` 158-161). | Absent. | Absent. |
| Small values kept across boots | Not read (`src/cm`). | Not read. | `OsStoreGet`/`OsStoreSet`, for Thunderbolt keys, worker context (`usbos.h` 114-115; `ntos.c` 253-285). |
| Entropy | Not read. | Not read. | `OsEntropy` (`usbos.h` 118). |
| Device-kind upcalls | None in the core (the HCD presents devices to Windows). | `plat_key`, `plat_mouse`, `plat_mouse_abs`, `plat_kbd_leds`, `plat_unit_changed` and the sound bridge (`core.h` 63-87). | `OsKbdInput`, `OsMouseInput`, `OsMousePan`, `OsScsiMediaChange`, `OsNotifyChange` (above). |
| Ownership policy | The host's (PnP). | `plat_pnp_ours` (`platvxd.c` 1466-1496). | The host's. |
| Real-mode address translation | n/a | `plat_rm`, `plat_sysrm` (`core.h` 76, 81; `platvxd.c` 140-149). | n/a |

### The calls the host makes into the core

| Purpose | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| Find controllers | The host, by PnP. | `core_init` scans PCI itself (`corent.c` 200-333); under PnP `core_pnp_start(bdfs, n)` takes them from the host (364-463). | `UsbInit` scans PCI itself on NT 3.1 to 4.0 (`usbcore.c` 1978-2066); `UsbPnpStart(Bus, Dev, Fn)` takes one from PnP on 2000/XP (2118-). |
| Start one controller | `XhciInitController(ext, resources)`, PASSIVE_LEVEL, or DISPATCH_LEVEL for the in-place recovery (`xhci_hw.h` 219-240; called at `hcd_ctl.c` 5575); then `XhciEnableInterrupts`. | Inside `core_init`/`core_pnp_start`, through the ops' `start` (`usb.h` 152-171). | `Ops->Start` from `StartType` or `UsbPnpStart` (`usbcore.c` 1962-1976, 2118-), on the worker under PnP (`wdmmain.c` 88-119). |
| Interrupt | `XhciIsr(ext)`, DIRQL (`xhci_hw.h` 793-799; `hcd_ctl.c` 3092-3099). | `core_irq(irq)` (`corent.c` 564-575), which calls each controller's `irq` op (`usb.c` 355-372). | `hc->Ops->Interrupt(hc)` from the host's ISR (`ntmain.c` 126-137); `UsbInterruptAll` exists (`usbcore.c` 174-186), its caller not found. |
| Deferred processing | `XhciEventDpc(ext, enableInterrupts)`, DISPATCH_LEVEL: drains the event ring (`xhci_hw.h` 801-811; `hcd_ctl.c` 3624-3646). | `core_poll` (`corent.c` 546-562): `usb_poll` and the other subsystems' polls. | `UsbPollAll` (`usbcore.c` 141-160) or `UsbTick` (188-193), from the DPC. |
| Work that may wait | The host's own thread (enumeration in `hcd_enum.c`). | None: inside `core_poll`. | `UsbWorkerIteration` (`usbcore.c` 1301-1320): root ports, hubs and every class's service. |
| Submit, cancel | The host builds TDs with the pure engine (`XhciXferSubmitControl` and kin, `xhci_xfer.h` 19-31) and rings the doorbell itself; commands through `XhciCommandSubmit` (`xhci_hw.h` 1328). | Core-internal `usb_submit`/`usb_cancel` (`usb.c` 375-401); the only outside submitter is the WDM bridge, which queues and kicks (`usbwdm.c` 640-659). | `UsbSubmit`, `UsbCancelPipe`, and the synchronous `UsbTransfer`, `UsbControl` (`usbcore.c` 195-481). |
| Port events | `XhciRootHubPortEvent` is an upcall to the host from the drain (`xhci_hw.h` 905-910); the host's thread reads the port. | Polled in `hub_scan` every poll (`usb.c` 801-863). | Polled in `UsbPortPoll` (`usbcore.c` 1236-1295) and the hub service. |
| Power | `XhciSuspendController`, `XhciResumeController` (`xhci_hw.h` 388-389; `hcd_power.c` 143, 187). | `core_shutdown(how)`, `core_resume` (`corent.c` 578-628), used for the DOS-to-Windows handover; no suspend. | `UsbdiControllerPower` on 2000/XP (`usbsleep.h` 218-240), which is WDM code; none on NT 3.1 to 4.0. |
| Stop, teardown | `XhciStopController` (`xhci_hw.h` 585; `hcd_ctl.c` 5582, 5769). | `core_pnp_stop(bdf)` (`corent.c` 465-485), `core_shutdown`. | `UsbPnpStop(Bus, Dev, Fn, Gone)`, `UsbReleaseController`, `UsbShutdown` (`usbcore.c` 164-172, 2238-2292). |

### What the comparison shows

- **All three bind their USB controller services at link time,** with no table of function pointers between the controller code and its host. Two exceptions inside the projects: WINUSB 1.4's and WINUSB's controller operations are tables of function pointers the core calls (`HCD_OPS`, `struct usb_hcops`), and xHCI98's connection manager reaches its host through `TBT_HOST`, a table of function pointers (`src/cm/tbt_ring.h` 65-80; record 0004, section 5a).
- **All three take DMA memory below 4 GB with a 32-bit physical address,** and none uses physical addresses above 4 GB for the controller's own structures.
- **All three acknowledge in the interrupt entry and do the rest later,** with the interrupt-shared state noted above.
- **All three busy-wait in microseconds** and have a millisecond clock somewhere; only two let a wait give up the processor, and each of those two falls back to a stall where it cannot (`ntos.c` 414-424; `xhci_hw.h` 230-233).
- **They disagree on the lock** (per controller, global, or none), **on who finds controllers** (the core by a PCI scan, or the host), **on PCI configuration access** (in the core, by bus address, or per controller at PASSIVE_LEVEL only), **on register access** (functions or macros), **on timers** (a one-shot service, or a kick and a poll), **on configuration** (pushed or pulled), and most of all **on where enumeration and the hub driver live**: in the core for WINUSB and WINUSB 1.4, in the WDM host side for xHCI98 (`hcd_enum.c`, 8,844 lines; `hcd_hub.c`, 2,013), with only pure state machines in its core.

## 2. The shared code each project has

Line counts are `wc -l` at the commit named.

### xHCI98

The pure files are DDK-free and host-tested (103 test programs in `test/`, `test_*.c`, beside the fake fabric `u4_fakefab.c`), but they are written for xHCI and for one host:

| Part | Pure core (could go to `src/common` or `src/xhci`) | Host side (stays a driver's) | How tied |
|---|---|---|---|
| Enumeration | `xhci_enum.c` (929): the state machine, Empty to Debounce, Reset, EnableSlot, Address, Desc8 and on (its comment, lines 1-14) | `hcd_enum.c` (8,844) | The states name xHCI commands (Enable Slot, Evaluate Context); the driving is the WDM host's. |
| Hub driver | `xhci_hub.c` (778), `xhci_sshub.c` (610), "the hub class inside the bus, its pure half" | `hcd_hub.c` (2,013), `hcd_sshub.c` (827), `hcd_hubfdo.c` (622) | Pure halves take no extension; the hub's slot context is xHCI's. |
| Topology | `xhci_topo.c` (1,245): the hub topology graph; "it decides nothing itself" (lines 1-14) | the hub layer feeds it | Route strings and slot numbers: xHCI's model of a tree. |
| Descriptors | `xhci_desc.c` (756): a configuration-descriptor parser, kept under host tests only; the driver uses two helpers of it (lines 1-14) | `hcd_cfg.c` (7,760) reads descriptors itself | Pure, USB chapter 9; little xHCI in it. |
| Transfer abstraction | `xhci_xfer.c` (4,760) and `xhci_pipe.c` (2,277): TD building and the pure half of URB dispatch | `HCD_XFER` (`hcd.h` 301-400), `hcd_io.c` (4,262), `hcd_urb.c` (4,009) | The engine speaks the usbport transfer ABI (`xhci_xfer.h` 1-9); the record of a transfer is the WDM URB's. |
| Fault tolerance, recovery | `xhci_tol.c` (1,844), `xhci_retry.c` (719), "pure half" | `hcd_retry.c` (720), the reset service in `hcd_svc.c` | Tolerance quirks are vendors' xHCI controllers (`xhci_tol.c` 11-14); the retry policy is a counter machine with no register (`xhci_retry.c` 1-7). |
| Logging | `xhci_log.c` (430), the note ring; `xhci_snap.c` (343), the snapshot layout | `hcd_log.c` (698), the flush | The ring is generic; the record codes and snapshot are xHCI98's. |

### WINUSB

| Part | Where | Lines | How tied |
|---|---|---|---|
| Transfer core | `usb.c` 374-517 | about 144 | `plat_ms`, `cpu_pause`, the pool's `ctlbuf`; synchronous waits spin on the controller's poll. |
| Isochronous core | `usb.c` 519-591 | about 73 | `plat_mode` chooses 150 ms or 40 ms ahead (530). |
| Enumeration | `usb.c` 593-738 (`get_string`, `bind_classes`, `enumerate`) | about 146 | `mdelay` and the ops; class binding is a static list (`usb.c` 12). |
| Port state machine | `usb.c` 801-863 (`hub_scan`) | about 63 | Debounce 120 ms, 3 tries at 500 ms. |
| Poll, shutdown, settle | `usb.c` 865-942 | about 78 | `usb_poll` calls the HID, storage, audio and WDM bridge ticks by name. |
| Hub class driver | `hub.c` | 176 | `usb_control`, `plat_ms`, `mdelay` only. |
| Descriptor helpers | `usb.c` 467-511 (`usb_find_desc`, `usb_pipe_open`) | about 45 | None. |
| Library and log | `winlib.c` | 407 | C library subset, `ksnprintf`/`kprintf`, the log ring, crc32, the pool; `irq_save` and `plat_putc`; `mouse_speed` (249-265) reads `cb`. |
| Controller start and interrupt policy | `usb.c` 92-372 | about 280 | PCI quirks, Intel port routing, ELCR, `cb` fields: not portable as it stands. |
| Transfer object | `struct usb_xfer` (`usb.h` 54-69), `struct usb_pipe` (71-84), `struct usb_iso` (88-104); ops tables `struct usb_hcops` (152-171) and `struct usb_hubops` (106-113) | | Completion by callback from the poll, never from the interrupt (`uhci.c` 229-244; `xhci.c` 210-219, 415-424). One transfer per pipe at a time. |

The controller files call almost nothing of the host: `uhci.c` (675) none; `ohci.c` (735) and `ehci.c` (859) `plat_ms` only; `xhci.c` (1,155) `plat_ms`, `usb_map`, the PCI helpers, `kmalloc_align`, `vphys`/`pvirt` and delays (grep counts).

### WINUSB 1.4

| Part | Where | Lines | How tied |
|---|---|---|---|
| Utilities and log | `usbutil.c` | 245 | Own memory and formatting routines, `UsbLog` through `OsLogStr`; nothing else. |
| DMA sub-pool | `dmapool.c` | 114 | `OsDmaAlloc` and `OsLock`; 32-bit addresses. |
| Descriptors | `usbcore.c` `UsbNextDesc` 32-42, `UsbFindDesc` 44-61, `ReadConfig` 929-958, `ChooseConfig` 977-1006 | about 90 | Only `UsbNextDesc` and `UsbFindDesc` are pure. `ReadConfig` reads the descriptor with control transfers and allocates with `OsAlloc`; `ChooseConfig` applies the vendor-configuration policy behind `OsGetConfig("UsbVendorConfig")` (section 4). |
| Transfer layer | `usbcore.c` 68-674 | about 600 | The seam only; one global lock over the completion list, the controller array and the DMA pool as well as the schedules (section 4); `XferSync` waits for the callback to have run, not only for the busy flag (281-325). |
| Enumeration and topology | `usbcore.c` 686-1295 (`Enumerate` 1008-1141, `UsbDevAttach` 1165-1210 with route string and TT hub, `UsbPortPoll` 1236-1295 with 3 retries) | about 610 | The seam only, but `BindInterfaces` (857-926) calls each class driver's attach by name and reads WDM globals; there is no class registry. |
| Hub driver | `usbhub.c` | 411 | `OsAlloc`, `OsSleepMs`, `OsTimeMs`, `OsWakeWorker`, `OsGetConfig` and the core API only. |
| Recovery | `UsbResetDevice` (`usbcore.c` 562-621) with each class's begin, restore and end hooks (`usbnt.h` 384-404); the controller sleep transaction (`usbsleep.h`, 240) | | `usbsleep.h` uses `KeAcquireSpinLock` and WDM types: host code, not core. |
| Not USB, in the same file | PCI relocation (`pcireloc.c`, 505, included at `usbcore.c` 1377), PCIe hot plug (1576-1955), SD, Realtek and I2C probes in `UsbInit` | | Platform policy mixed into the core. |
| Transfer object | `USB_XFER` (`usbnt.h` 136-158), `USB_PIPE` (160-183), `USB_DEV` (185-228); ops table `HCD_OPS` (253-274) | | Completion by callback outside the lock, at the poll's context (DISPATCH_LEVEL on NT). Static tables: 64 devices, 16 controllers (318-320). |

Of `usbcore.c`'s 2,292 lines, about lines 1-1340 and 2073-2292 are USB-only and independent of a controller and of NT. The controller files (`hcuhci.c` 935, `hcohci.c` 1,045, `hcehci.c` 1,257, `hcxhci.c` 1,814) make no kernel call (grep) and assume `OsSleepMs` in start and port reset, so work context.

### The transfer abstraction, side by side

| | xHCI98 | WINUSB | WINUSB 1.4 |
|---|---|---|---|
| Object | The WDM URB, held in `HCD_XFER` on the host side; the core has per-kind request blocks (`XHCI_CONTROL_REQUEST`, `XHCI_NORMAL_REQUEST`, `XHCI_ISO_REQUEST`, `xhci_xfer.h` 261-1047) | `struct usb_xfer` | `USB_XFER` |
| Buffer | A scatter/gather list | Pool memory only | One physical address or a list of page frames, 32-bit |
| Completion | Retired in the drain, completed by the host with the lock released (`XhciSlotDeferredWork`) | Callback from the poll | Callback from the poll, outside the lock |
| Synchronous form | The host's | Spins on the poll, up to 3 s for control (`usb.c` 403-446) | Waits on an event in the worker (`usbcore.c` 281-481) |
| Controller dispatch | One controller type: direct calls | `struct usb_hcops` | `HCD_OPS` |

WINUSB's and WINUSB 1.4's ops tables are close in shape: start, stop, device init and update and free, pipe open and close, submit, cancel, poll, interrupt; both normalize port status to `PS_*` bits (`usb.h` 106-113; `usbnt.h` 240-274).

## 3. What each embedder needs that the others do not

| Embedder | What it needs or imposes | Evidence |
|---|---|---|
| **DOS, real and protected mode** (rdc-usb-dos) | No threads and no blocking: every core call runs with interrupts disabled on a private 24K stack, entered by a raw switch to protected mode or VCPI. Reentry refused by a busy byte. Poll and interrupt work only when DOS is safe (not InDOS, not in INT 13h); otherwise deferred to the next poll. Memory from XMS, physical addresses known at load. Real-mode seg:off translation. A 386 with PCI and XMS; timing from the frame counter and the PIT, the TSC only where present (rdc-usb-dos `docs/roadmap.md`, D9). | `winstor.asm` 474-578, 2031-2098, 2252-2361; `dosent.asm` 46; `platdos.c` 1-5, 166-174, 873-890 |
| **VxD: Windows 3.x enhanced mode and Windows 95** (rdc-usb-dos; rdc-usb-windows's Windows 95 shim also runs on VMM) | Three contexts: hardware interrupt (VPICD), global event, and calls from 16-bit clients (V86 and protected-mode callbacks with real-mode addresses), both inside a critical section; the interrupt can run during a poll. Profile services only during init. Configuration Manager devnodes and batched starts on Windows 95. | `platvxd.c` 346-577, 1257-1363, 1858-1944; `pnp.c` 166-313; `vxdent.asm` 246-255 |
| **NT 3.1 to 4.0** (rdc-usb-windows) | IRQL rules; one binary for 3.1 to 4.0, so no kernel call later than 3.1 is imported, and later ones are found at run time by walking the export tables; no `HalGetBusDataByOffset` on 3.1, so configuration by ports; no PCI bus handler in the 3.1 HAL. No Plug and Play or power. | WINUSB 1.4 `ntdrv.h` 72-113; `ntos.c` 428-519, 563-586, 748-830; `build/fixpe.py` with `build/nt31rtm` and the other export lists |
| **WDM, Windows 98 to 10** (rdc-usb-windows) | IRQL rules; configuration space only by IRP at PASSIVE_LEVEL; DMA through an adapter object; 64-bit builds (amd64) with the controller still at 32-bit addresses; PnP start and stop per function and power IRPs; message-signalled interrupts. | xHCI98 `hcd_svc.h` 14-17, `hcd_dma.c` 1-26, `xhci_usbport.h` 32-40; WINUSB 1.4 `wdmbuild.sh` 14-25, `wdmmain.c` 88-203, 470-545 |
| **Build-host tests** (here, `tests/`) | A fake of every service with no operating system; a model of controller registers; control over time and interleaving. | Section below |

### How each project tests on the build host

- **xHCI98:** 103 test programs in `test/` (`test_*.c`; the 104th `.c` file is the fake fabric `u4_fakefab.c`), built with `XHCI_HOST_TEST` so the core takes its types from `xhci_compat.h` (`test/run-host-tests.cmd` 1-40). A test includes the production `.c` files after defining its own static `KeAcquireSpinLock`, `KeReleaseSpinLock`, `InterlockedIncrement` and `KeStallExecutionProcessor` (`test/test_cmd.c` 67-100), defines the register accessors over a modelled controller (312-447), and counts the `HcdSvc*` and device-layer calls (450-630). Checks through `test/test_harness.h`.
- **WINUSB:** the host tests in `src/tests/host/tp` cover the touchpad and ACPI code only, not the USB core; `tp.h` suppresses the real headers and stubs `plat_ms`, `plat_udelay`, `kmalloc`, `irq_save`, `kprintf` and a minimal `wincb`.
- **WINUSB 1.4:** two kinds. `harness/` is a bare-metal kernel booted in QEMU with its emulated controllers, implementing `usbos.h` on flat identity-mapped memory with no interrupts and no threads (`harness/os.c`; driven by `test/qharn.py`). `test/host` includes a production `.c` and defines the `Os*` functions in the test file (a pthread mutex for `OsLock`, a counting `calloc` for `OsAlloc`, a barrier in `OsSleepMs` to force interleavings; for example `thidrundown.c`), or cuts single functions out of `usbcore.c` with a script (`tselectconfig.py`, `tsyncrundown.py`).

The three agree on the mechanism: the services are resolved at link time, and a test supplies its own definitions. WINUSB 1.4's harness shows the same core running with no threads, no interrupts and polling only, which is the shape of the DOS embedder.

## 4. The foundation: what is taken from WINUSB 1.4

Under the decision, `src/common` starts from these parts of WINUSB 1.4 (its NT line, as it stood at 1.3), adapted to the contract of record 0006 on arrival only as far as the defining rule needs (no operating-system header, no direct call):

| Part | WINUSB 1.4 file and lines | What it is |
|---|---|---|
| The transfer object, pipe and device | `USB_XFER`, `USB_ISO_PACKET` (`usbnt.h` 124-158), `USB_PIPE` (160-183), `USB_DEV` (185-228) | One physical address or a list of 32-bit page frames per transfer, eight private words for the controller (`Hc[8]`), a packet list for isochronous transfers; a pipe with its queue (`Cur`, `Tail`) and stream fields |
| The controller operations | `HCD_OPS` (`usbnt.h` 253-274): `Start`, `Stop`, `PortStatus`, `PortClearChange`, `PortReset`, `PortDisable`, `DevInit`, `DevSetAddress`, `DevUpdate`, `DevFree`, `PipeOpen`, `PipeClose`, `Submit`, `Cancel`, `PipeReset`, `Poll`, `Interrupt`, `StreamsOpen`, `Release` | The table every controller core fills; root ports included; port status normalized to `PS_*` (`usbnt.h` 239-251) |
| The completion queue | `UsbXferDone` (`usbcore.c` 68-106), `RunCompletions` and `UsbPollAll` (130-160) | A controller retires a transfer with the lock held onto one done list; the poll takes the list under the lock and runs the callbacks after releasing it |
| Submission and cancellation | `UsbSubmit` (`usbcore.c` 195-243), `UsbCancelPipe` (245-260), `UsbXferPhys` (108-128) | Per-pipe queueing, refused beyond one transfer unless the controller sets `QueueOk`; cancel calls the controller's `Cancel` and retires the queue as aborted |
| Synchronous transfers | `XferSync` (`usbcore.c` 281-325), `UsbTransfer` and `UsbControl` (to 481) | Waits in work context until the callback has run, not only until the busy flag clears, so that the owner of the event and the buffer outlives a completion racing a cancel (its comment, 310-312) |
| Work and deferred execution | `UsbPollAll` (deferred), `UsbWorkerIteration` (`usbcore.c` 1301-1320, work), `UsbTick` (188-193) | The deferred run drains and completes; the work run serves root ports, hubs and the classes and may wait |
| The DMA sub-pool | `dmapool.c` (114 lines) | Blocks of 32 to 4,096 bytes aligned to their size class, inside one page, carved from pages the host gives |
| Utilities and the log formatter | `usbutil.c` (245 lines) | Own memory and formatting routines; `UsbLog` formats a line for the host's sink |

**Corrections to the reading of these parts,** checked against the source:

- **Only the descriptor walk is pure.** `UsbNextDesc` (`usbcore.c` 32-42) and `UsbFindDesc` (44-61) are pure helpers. `ReadConfig` (929-958) is not: it reads the configuration descriptor with control transfers and allocates the copy with `OsAlloc`. `ChooseConfig` (977-1006) is not: it applies a vendor-configuration policy behind the setting `UsbVendorConfig` (`OsGetConfig`). Both belong to enumeration, in work context.
- **The one lock guards global state, not only schedules.** `DoneHead` and `DoneTail`, the controller array `UsbHcs` that `UsbPollAll` walks, and the DMA sub-pool's free lists and page table (`dmapool.c` 24-26; `OsLock` at 64, 83, 110) are shared by every controller. A lock per controller does not protect them by itself (record 0006, choice 4).
- **Cancellation sleeps in the controllers.** `UhciCancel`, `OhciCancel` and `EhciCancel` (through `QhUnlink`) each wait for the controller to leave the unlinked descriptors with `OsSleepMs` or the async advance doorbell (`hcuhci.c` 839-864; `hcohci.c` 951-973; `hcehci.c` 1169-1188 and 205-222). The foundation's cancel is therefore a work-context operation as written (record 0006, choice 2).
- **Release has a protocol.** `UsbReleaseController` serializes with a running `UsbPollAll` and refuses while the controller runs; its comment requires a host with hardware interrupts to disconnect and drain them separately (`usbcore.c` 162-172). Record 0006, choice 8, states the whole sequence.
- **The variadic macro** `RL_LOG` (`usbcore.c` 1376) sits with the PCI relocation code, which is left out (section 5); none of the parts above uses it.
- **The formatter's `%p`** (`usbutil.c`, `UsbVFormat`; a code review found it after the copy into `src/common`): it read its argument as a `ULONG` and printed 8 digits. On a 64-bit build (WDK 7.1's amd64 compiler, which `scripts/build-usb.ps1` uses) a pointer is 64 bits, so `va_arg` took half of it and every later argument of the line was misread. The copy in `src/common/usbutil.c` now reads it as a pointer and prints it at the pointer's full width, 8 digits on a 32-bit build as before and 16 on a 64-bit one; the other conversions are unchanged (a region of `scripts/arrival-usbnt/permitted-src.json`; `tests/host/test_format.c`, built with the host tests and once by hand with WDK 7.1's amd64 compiler, `docs/testing/review-fixes-core.md`). `candidate/usbnt` keeps WINUSB 1.4's text.

## 5. What is kept out of the foundation

Controller-specific policy, platform policy and the parts that are not USB are separated from the foundation, each with its place:

| What | Where it is | Its place |
|---|---|---|
| Class binding by name, reading WDM globals | WINUSB 1.4 `BindInterfaces` (`usbcore.c` 857-926) | The embedder and rdc-usb-class-drivers: a registry of classes in place of the names (record 0006, choice 1) |
| The vendor-configuration choice | WINUSB 1.4 `ChooseConfig` (`usbcore.c` 977-1006) | Enumeration in `src/common`, its rule stated as a setting of the contract's table (record 0006, configuration) |
| PCI relocation, SD, Realtek and I2C probes | `pcireloc.c` (included at `usbcore.c` 1377), `UsbInit` | Left out: "Left out of the RDC USB repositories" (maintainers, for every RDC repository) |
| PCI hot plug done by the driver | WINUSB 1.4 `Hp*` (`usbcore.c` 1576-1955); WINUSB `pcihp.c` | With the older systems' phases (maintainers), by its own record, beside the connection manager (record 0004) |
| Controller discovery, companion linking, start order | WINUSB 1.4 `UsbInit` (`usbcore.c` 1978-2071); WINUSB `usb_start_all` (`usb.c` 283-318) | The host's or a common helper (record 0006, choice 11); the start order with companions is record 0003's EHCI question 3 |
| Intel EHCI-to-xHCI port routing | WINUSB 1.4 `IntelRouteToXhci` (`usbcore.c` 1347-1367); WINUSB `usb_route_intel` (`usb.c` 138-160); xHCI98 `xhci_psw.c` | `src/xhci`, from xHCI98 (record 0002) |
| Chipset quirks of EHCI and its companions | WINUSB `usb.c` 92-162 | Carried separately with the older systems' phases (maintainers); `src/common` or `src/ehci` is record 0003's EHCI question 2 |
| The interrupt-or-poll policy and the storm fallback | WINUSB `usb_irq_setup` (`usb.c` 177-251); WINUSB 1.4 `UseInterrupts` | The host's, or a core request (record 0006, choice 14) |
| The controller sleep transaction | WINUSB 1.4 `usbsleep.h` (240 lines; `KeAcquireSpinLock`, WDM types) | Host code: rdc-usb-windows |
| xHCI-specific enumeration states, slot, route string and hub context logic | xHCI98 `xhci_enum.c`, `xhci_topo.c`, `xhci_hub.c`, `xhci_sshub.c` | `src/xhci` (maintainers) |

## 6. The adapters

Each adapter is work to be designed and tested; none exists in any of the three projects. Named here with the files on each side.

### 6.1 xHCI98's controller engine to the foundation

| | xHCI98 side | Foundation side |
|---|---|---|
| Files | The engine: `xhci_xfer.c`/`.h` (request blocks `XHCI_CONTROL_REQUEST`, `XHCI_NORMAL_REQUEST`, `XHCI_ISO_REQUEST`, speaking the usbport transfer ABI, `xhci_xfer.h` 1-32), `xhci_pipe.c`, `xhci_xpipe.c`, `xhci_cmd.c`, `xhci_evt.c`, `xhci_stage.c`, `xhci_stream.c`; the call-outs of `xhci_hw.h` 882-1000 (`XhciRootHubInit`, `XhciRootHubPortEvent`, `XhciRootHubDeferredWork`, `XhciSlotInit`, `XhciSlotTransferEvent`, `XhciSlotCommandEvent`, `XhciSlotCommandLost`, `XhciSlotDeferredWork` and the rest), implemented today by `hcd_dev.c`; the services of `hcd_svc.h` | `HCD_OPS`, `USB_XFER`, `USB_PIPE`, `USB_DEV`, `UsbXferDone`, `UsbXferPhys`, the deferred and work entries |
| The orchestration it needs, today on xHCI98's operating-system side | `hcd_enum.c` (8,844 lines: root ports and enumeration on the controller thread, over `xhci_enum.c`), `hcd_hub.c` (2,013) and `hcd_sshub.c` (827: the hub class inside the bus), `hcd_cfg.c` (7,760: SELECT_CONFIGURATION, ABORT_PIPE, RESET_PIPE with their commands), `hcd_io.c` and `hcd_urb.c` (the URB path and its cancel), `hcd_stage.c` (staging) | The work entry; the foundation's enumeration, or xHCI98's driver of its machine hosted in it (record 0006, choice 1) |
| The work | Fill `HCD_OPS` from xHCI98's functions; convert a `USB_XFER`'s address or page list into the engine's scatter/gather input; retire through `XhciSlotDeferredWork` into `UsbXferDone`; host the commands and enumeration the thread drives in the work entry; carry the one-shot timer, the polled delivery after a doorbell, the failure path and the DMA retention (record 0002, section 10) through the contract | |

The behaviour to preserve is xHCI98's (parity): the adapter's host tests run xHCI98's suites for the files that arrive, and the tests of the orchestration files are written for their counterparts here, since `hcd_*.c` does not arrive.

### 6.2 xHCI98's connection manager to the foundation

| | xHCI98 side | Foundation side |
|---|---|---|
| Files | Tiers A and P of record 0004 (`tbt_ring.*`, `tbt_icm.*`, `tbt_u4cm.*`, `tbt_xdp.*`, `tbt_hw.*`, `tbt_topo.*`, `tbt_brnum.*`, `tbt_chain.*`, `cm_*` pure files, `net/net_frame.*`); its host today: `cm_thr.c`, `cm_nhi.c`, `cm_pool.c`, `cm_log.c` | The contract's services and a serialized work context of its own (record 0006, choice 9) |
| The work | Fill `TBT_HOST` (`tbt_ring.h` 65-80) from the contract: `Read32` and `Write32` from the register accessors, `Stall` from `stall`, `Sleep` from `sleep`, `NowMs` from `clock_ms`, `ClockUs` and `TickUs` from a microsecond clock the contract does not yet have, `Log` from `log_line`, `Cancelled` from the host's gate; drain the action queue and serve the upcalls in that context; keep the rule that none of them calls back into the core | |

### 6.3 WINUSB 1.4's seam to the contract

| | WINUSB 1.4 side | Contract side |
|---|---|---|
| Files | `usbos.h` (120 lines) and its users | `src/include`, record 0006 |
| The work | `usbos.h` no longer includes `ntddk.h` (it already need not, under `USB_HARNESS`); each `Os*` service maps to a contract service (record 0006, "The services", evidence column); `OsGetConfig`'s names go to the contract's one table; `OsRaise`/`OsLower` and `OsInWorker` are replaced by the context vocabulary | |

### 6.4 WINUSB's strengths, carried separately

Not an adapter of the foundation: per-controller changes, each its own record, with the older systems' phases where those systems need them (maintainers).

| What | WINUSB file and lines | Goes to |
|---|---|---|
| BIOS hand-back at stop | `ubios_save`/`ubios_restore` (`uhci.c` 430-461), `obios_save`/`obios_restore` (`ohci.c` 459-493), `legacy_release` (`ehci.c` 513-528), `bios_release` (`xhci.c` from 1032) | `src/uhci`, `src/ohci`, `src/ehci`, `src/xhci` |
| UHCI global reset | `uhci_start` 474-476 | `src/uhci` |
| EHCI chipset quirks (AMD-8111, SB600 and SB700, VT6212) | `usb.c` 92-134 | `src/common` or `src/ehci` (record 0003) |
| The ERDP rewrite against a BIOS that still polls | `xhci.c`, `process_events` | `src/xhci`, if an older system needs it |
| Handoff before any driver starts | `xhci_early` and the `*_early` of each controller | the host's start order (record 0006, choice 11) |
| The execution model of the most constrained hosts | `usb_poll` from a timer, `plat_kick` | evidence for record 0006, choices 3 and 5 |

## 7. xHCI98's twelve files called "not xHCI-specific"

Placed one by one under the decision, in place of the blanket placement in `src/common` that `README.md` first planned:

| File | Lines | What it is (xHCI98's `source-files.md`) | Placement proposed |
|---|---|---|---|
| `xhci_enum.c` | 929 | The per-port enumeration machine; its states name xHCI commands | `src/xhci` (maintainers) |
| `xhci_topo.c` | 1,245 | The hub topology graph: route strings and slot numbers | `src/xhci` (maintainers) |
| `xhci_hub.c` | 778 | The hub class's pure half; the hub's slot context | `src/xhci` |
| `xhci_sshub.c` | 610 | The SuperSpeed hub's pure half | `src/xhci` |
| `xhci_pipe.c` | 2,277 | The pure half of URB dispatch: Configure Endpoint plans, RESET_PIPE's steps, the USBD status table | `src/xhci` (its USBD status table is the embedder's vocabulary and is compared with rdc-usb-windows) |
| `xhci_desc.c` | 756 | A configuration-descriptor walk and power helpers | compared with WINUSB 1.4's `UsbNextDesc`/`UsbFindDesc` for `src/common` |
| `xhci_log.c` | 430 | The in-memory note ring, recording separate from emission | compared with WINUSB 1.4's `UsbLog` for `src/common` (record 0006, log) |
| `xhci_snap.c` | 343 | The snapshot layout of the HCD region | `src/xhci`, or rdc-usb-windows with the query device |
| `xhci_func.c` | 1,046 | Composite splitting and instance-id rules | rdc-usb-windows (Windows' device ids), unless the maintainers place it here |
| `xhci_xport.c` | 336 | Bulk-Only or UAS for an interface offering both, and the ids that follow | rdc-usb-windows or rdc-usb-class-drivers |
| `xhci_bot.c` | 616 | The Bulk-Only transport as the bus sees it, for the resume keep | rdc-usb-class-drivers or rdc-usb-windows |
| `xhci_susp.c` | 1,290 | Selective suspend | `src/xhci` for the link machine; the idle notification is rdc-usb-windows's |

Which repository takes the last five is question 3 below.

## 8. Tests

- **xHCI98:** 103 test programs (`test/test_*.c`), and the fake fabric `test/u4_fakefab.c` that the USB4 suites link (104 `.c` files in `test/`). The suites of the files that arrive come with them; the suites of `hcd_*.c` do not, and the adapters' tests are written here on the fake host of record 0006.
- **WINUSB 1.4:** no host test of the controller files or of the foundation's parts; `test/host` tests class-level reset and rundown by including a production `.c` with its own `Os*` definitions. The foundation arrives with host tests written here on the fake host (`AGENTS.md`, "New logic comes with host tests"), and the bare-metal harness's run against QEMU is the evidence of behaviour until then.
- **WINUSB:** none of the USB core.

## 9. Questions for the maintainers

1. The device layer above the foundation: does enumeration and the hub class start from WINUSB 1.4's (`usbcore.c` 1008-1295, `usbhub.c`), with xHCI98's machine driven inside `src/xhci`, or does xHCI98's enumeration driver (`hcd_enum.c`, `hcd_hub.c`, `hcd_sshub.c`, `hcd_cfg.c`) become the common one? (Record 0006, choice 1, lays out the options.) Answered in part (maintainers): WINUSB 1.4's `usbhub.c` arrives with the foundation's files ("Yes, bring it"; `candidate/usbnt`), and xHCI98's hub code sits beside the xHCI code first, the two merged when the shared hub code is made ("Beside xHCI first, shared later"). The rest of the question stays open.
2. The log: WINUSB 1.4's formatter with xHCI98's note ring, or one of them alone? Answered: both, with one export (maintainers: "Both, one export (Recommended)"), `docs/roadmap.md`, question 19 and task 2.11: WINUSB 1.4's formatter for UHCI, OHCI, EHCI and `src/common`, xHCI98's ring for xHCI, each as it came; each host offers one export holding both logs and the counters. xHCI98's ring holds text labels and hex values formatted when a note is appended, not binary codes.
3. xHCI98's `xhci_func.c`, `xhci_xport.c`, `xhci_bot.c`, `xhci_snap.c` and the idle half of `xhci_susp.c`: this repository, rdc-usb-windows, or rdc-usb-class-drivers? Answered: here for now, decided later (maintainers: "Core for now, decide later (Recommended)"), `docs/roadmap.md`, question 20: they stay here while the engine move runs; when the class drivers' storage core and xHCI98's BOT are compared, a later record decides whether `xhci_bot` and `xhci_func` go to rdc-usb-class-drivers.
4. Does the foundation arrive with WINUSB 1.4's names (`USB_XFER`, `HCD_OPS`, `UsbSubmit`) or take this repository's own on arrival (no change of behaviour)? Answered: WINUSB 1.4's names stay (maintainers: "Keep source prefixes (Recommended)"), `docs/roadmap.md`, question 18; new interface names in `src/include` take `Rdcu`.

## 10. Read again: WINUSB 1.4-pre (roadmap task 2.6)

WINUSB 1.4's code now lives in WINUSB, as `src/nt` of a snapshot the maintainers allowed as a read-only reference, named "WINUSB 1.4-pre"; code may arrive from it as it stands (maintainers: "Just get the code from there, no need to cite or commit."), each file's SHA-256 kept for the arrival checks. The files, their hashes, the method and every delta with its lines on both sides are in `docs/legal-provenance.md`, "Read again: WINUSB 1.4-pre"; the controller files are in record 0003, "Read again: WINUSB 1.4-pre". This section records what changed in the shared layer that section 4 takes as the foundation, against `candidate/usbnt` (WINUSB 1.4 (its NT line, as it stood at 1.3), `bf571d2`) and against what has arrived in `src/common` and `src/include`. Sections 4 to 6 stand: nothing here changes the foundation's choice or its base, and each delta is a candidate follow-up, taken, if at all, by its own record (questions 380 and 381). Code whose file states GPL-2.0-only or that is derived from Linux still needs a recorded basis before it enters this MPL-2.0 repository (`docs/legal-provenance.md`, "What the warnings bear on"): here that bears on F6, whose `UsbRegisterBuiltins` is in `usbcls.c` (GPL-2.0-only) and whose quirk attach serves Linux-derived audio quirks, and on F12. The labels are that table's.

**The transfer layer, the completion queue and the work and deferred execution are unchanged.** In `usbcore.c` (317 lines differ, line endings set aside) no line of `UsbXferDone`, `UsbXferPhys`, `RunCompletions`, `UsbPollAll`, `UsbSubmit`, `UsbCancelPipe`, `XferSync`, `UsbTransfer` or `UsbControl` changes; `dmapool.c` changes only its include and `usbutil.c` its include and the log's prefix, `winusbnt: ` for `usbnt: ` (`usbutil.c:218`; F9, cosmetic). What changes:

- **The operations table gains `SetIrq`** (`winusbnt.h:274`; F1), the host's switch of a controller's interrupts once its handler is connected (record 0003). Here `HCD_OPS` already appends `Halt`, `Retained`, `Suspend` and `Resume` after `Release` (`src/include/usbnt.h:316-332`), so WINUSB 1.4-pre's position does not fit: an operation of that kind is appended after `Resume` by its own record, with record 0049's `ToPolled` beside it.
- **The class table** (F6; a feature): a versioned `WU_CLASS` with a ranked `Match`, a quirk attach tried before it, device-reset hooks, `Service` and `Tick`, a flag for classes whose control interface claims the others and one for the hub, registered by `UsbRegisterClass`; `BindInterfaces` tries the matching classes by rank; `UsbTick` and the worker call each class's `Tick` and `Service`; detaches run through the table, hubs last (`winusbnt.h:377-422`, `usbcore.c:870-1103, 196-206, 1376-1378, 1397-1399, 1479-1483`, `usbhub.c:412-424`; `candidate/usbnt/usbcore.c:188-193, 857-926, 1201-1205, 1224-1230, 1310-1318`). Record 0008 has already replaced the named calls here with a table of its own form (`src/include/usbnt.h:716-732`, `src/common/usbclass.c`): one class and subclass per entry, tried in table order, the first that attaches taking the interface (`src/common/usbclass.c:121-131`). The two converge; WINUSB 1.4-pre's ranking, quirk attach and reset hooks are what rdc-usb-class-drivers could ask for (record 0045), each by its record.
- **Host controller drivers registered at run time** (F7; a feature): `UsbRegisterHcd`, and a controller whose type has no driver given a table whose start refuses it (`winusbnt.h:410-411`, `usbcore.c:903-961, 1652, 1664`; `candidate/usbnt/usbcore.c:1484, 1496`; `src/common/usbdisc.c:125, 137` name the four tables). It serves WINUSB's split driver set; nothing here asks for it.
- **After a failed enumeration the hubs are detached last**, as at a removal (`usbcore.c:1376-1378`; `candidate/usbnt/usbcore.c:1201-1205`; `src/common/usbenum.c:461-462`; F8, cosmetic: `BindInterfaces` runs only after `Enumerate` has succeeded, `src/common/usbenum.c:391`).
- **The seam** (`usbos.h`; F10): `WU_DATA` for data a split driver imports, empty in every other build (`usbos.h:15-21, 116`), and `OsReadFile`, a firmware file read in work context for a class driver (128-130). Neither is needed by the cores. WINUSB 1.4-pre still lacks the `ULONG_PTR` typedef that this repository's arrival added for the NT 4.0 DDK (`candidate/usbnt/usbos.h:9-11, 49-55`), so that change stays needed if the seam is ever taken again.
- **Host-side and naming changes** (F9, F11): the header and version header renamed, data the class drivers use defined in `usbcore.c` (25-31), `UsbPnpHc` (2292-2297), a log line of the registered drivers and a build-time log level (944-956, 2155-2158, 2251-2254). Cosmetic for the foundation; the renames are not taken (question 18 keeps WINUSB 1.4's names, and the arrival checks pin `bf571d2`).
- **The harness and the scripts** (F12): the harness gains stubs of `OsReadFile` and of a serial class and calls `UsbRegisterBuiltins` (`harness/os.c:421-427`, `main.c:609`, `stubhc.c:25-30`, `build.sh:5`); `boot.S`, `link.ld`, `harness.h`, `qharn.py`, `tbasic.py` and `tcompan.py` are the same text; `thotplug.py` and `tsyncrundown.py` differ only in a temporary folder's prefix. Nothing for `tests/harness` to take.

**What it means for the foundation.** No fix of the shared layer is found that the first release needs; the one fix of the read, interrupts switched on by the host only once its handler is connected, sits in the controller files and the operations table (record 0003, F1). The rest are features (the class and controller registration) or cosmetic.

## What stays

Every rule of `AGENTS.md`. Nothing arrives from any project because of this record; each part's arrival is its own change, with its row in `docs/legal-provenance.md`.

## How this record is checked

Each claim names a file and a function or line range at a stated commit; a reader with those commits checks it by reading the lines. A claim made from a grep says so. When WINUSB or WINUSB 1.4 is read again after its next update, the rows citing it are read again against the new commit.
