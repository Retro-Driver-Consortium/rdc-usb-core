# 0003 Comparison: the UHCI, OHCI and EHCI cores

Status: Agreed as to the base (maintainers); the open points below remain.

## Decided

Decided by the maintainers, and applied in this record:

- **The base of `src/uhci`, `src/ohci` and `src/ehci` is WINUSB 1.4's code**: `src/hcuhci.c`, `src/hcohci.c`, `src/hcehci.c` (maintainers). Option B of each section below.
- **The shared code:** WINUSB 1.4's transfer, controller-operations, completion-queue and work and deferred execution model is the common foundation of `src/common` and the contract; xHCI98's controller engine and connection manager sit behind explicit adapters; xHCI-specific enumeration states and slot and route logic stay in `src/xhci`; WINUSB's BIOS hand-back and platform-specific strengths are carried separately (maintainers; record 0005). So `HCD_OPS`, `USB_XFER` and the execution model of `usbcore.c` are the first draft of the common layer, adapted to the contract of record 0006.
- **Arrival order:** "Any order, core by core": each core takes its base when its comparison is agreed (maintainers). WINUSB 1.4 is a starting point of this repository beside xHCI98 and WINUSB (`README.md`).
- **16-bit:** "No, 32-bit only" (maintainers), their answer to whether a 16-bit build of the cores is required. Read as: no 16-bit build of the cores; on x86 the cores are 32-bit flat code; the amd64 WDM build (WDK 7.1) is native 64-bit code, its pointers and size types following the target, with device (DMA) addresses still 32-bit, below 4 GB; only thin front ends in the embedders are 16-bit. The reading is confirmed: "Yes, that reading" (maintainers; `docs/roadmap.md`, question 21, answered).
- **Behaviour only WINUSB or WINUSB 1.4 has that the older systems need** (BIOS hand-back at restart, PCI hot plug done by the driver, WINUSB's vendor quirks) arrives "With the older systems' phases", not as improvements after parity (maintainers). WINUSB's global reset, `ubios_restore`, `obios_restore`, `legacy_release` and its EHCI vendor quirks are therefore separate, recorded changes made with those phases.
- **The compilers a core must satisfy:** MSVC 6.0 with the Windows 2000 DDK; MSVC 6.0 with the NT 4.0 DDK ("MSVC 6.0 + NT 4.0 DDK"; whether its output loads on NT 3.1 is read in a guest first); WDK 7.1 for amd64; Open Watcom 2, the installed snapshot pinned (maintainers). NASM serves only the embedders' assembly stubs.
- **Embedding:** the embedders find this repository as a sibling checkout by relative path now, and as a git submodule once it is pushed (maintainers; record 0006).
- **The grant** for WINUSB and WINUSB 1.4 is recorded in `docs/legal-provenance.md` as the maintainers report it; what that record leaves open is listed there.

The maintainers decided "Core by core, comparison recorded first": which code each core of rdc-usb-core starts from is chosen core by core, after a comparison recorded here (rdc-usb-windows `docs/roadmap.md`, "The shared controller cores"). This record is that comparison for `src/uhci`, `src/ohci` and `src/ehci`, and the parts of `src/common` they need. It proposes a starting point for each; it decides nothing.

## What this record is and is not

- It compares two candidate sources by reading them. No code of either is copied into this repository by this record; names, paths, line counts, register and constant names are given as facts.
- The author's grant for both candidates is recorded in `docs/legal-provenance.md` as the maintainers report it, with what it leaves open; what arrives, and on what basis, is recorded there (`AGENTS.md`, "Third-party material and provenance"). This record states no legal conclusion.
- Every statement cites a file and a line range at the commit named below. What was not read is called not read.

## The candidates

| | WINUSB 1.2 | WINUSB 1.4 (its NT line, as it stood at 1.3) |
|---|---|---|
| Mirror | `external/WINUSB` at commit 931b07f | `external/USBNT` at commit bf571d2 |
| Licence file | `LICENSE`, the GNU GPL version 3 text (674 lines) | `LICENSE`, the GNU GPL version 3 text (674 lines) |
| Systems served | DOS, Windows 1 to 3, Windows 95/98/ME (`README.md`, `MANUAL.md`) | Windows NT 3.1 to 4.0, Windows 2000/XP, XP x64 (`README.md`) |
| Toolchain | Open Watcom 2 `wcc386`, NASM, Python (`src/build.sh` 1-165) | A release path with the NT 4.0 DDK and Visual C++ 4.0 (`README.md` 1048-1067, `src/SOURCES`), which built the 1.0 binaries; the 1.1 and 1.2 binaries and the test and 2000/XP builds: MinGW-w64 gcc (`build/ntbuild.sh`, `build/wdmbuild.sh`) |
| History in the mirror | 5 commits, one per release snapshot | 5 commits, one per release snapshot |
| Integrity record | none | `SOURCE-MANIFEST.json`: byte count and SHA-256 per file; for `src/hcuhci.c`, `src/hcohci.c`, `src/hcehci.c` and `src/usbos.h` the recorded hashes are those of the files with CRLF line endings; `src/usbcore.c` and `src/usbnt.h` match as stored |

**xHCI98 has no UHCI, OHCI or EHCI code.** At xHCI98's commit 044021d01, `git ls-files | grep -i -E "uhci|ohci|ehci"` lists no file, and `git grep -n -i -E "\buhci|\bohci|\behci" -- 'src/*'` finds only comments and strings that name EHCI or UHCI as neighbours of the xHCI controller: the Intel EHCI-to-xHCI port switchover (`src/xhci_psw.c`, `src/xhci_psw.h`), the shutdown hand-back of ports to EHCI (`src/hcd_power.c` 432, 884; `src/hcd_ctl.c` 1760), notes on how Windows' usbport and ReactOS treat EHCI (`src/xhci.h` 2555, 2809; `src/xhci_port.c` 510; `src/xhci_xfer.c` 1570, 1745; `src/xhci_xfer.h` 88), and a resource string (`src/xhci98.rc` 15). xHCI98 is therefore not a candidate for these three cores.

## What was read

| Candidate | Read whole | Read in part | Not read |
|---|---|---|---|
| WINUSB | `src/core/uhci.c`, `ohci.c`, `ehci.c`, `usb.h`, `core.h`; `src/core/usb.c` 1-420 and 520-940 | `src/core/usb.c` 420-520 and 940-1084 (function list only); `hub.c`, `pci.c`, `corent.c`, `winlib.c` 280-300, `src/vxd/platvxd.c` 1535-1555, `src/dos/winstor.asm` 5150-5160 and 5480-5496 (by search); `MANUAL.md` 670-690 and 876-930; `README.md` (by search) | `src/core/xhci.c`, the class drivers, `src/dos/platdos.c` beyond its function list, the remaining platform and Windows code |
| WINUSB 1.4 | `src/hcuhci.c`, `hcohci.c`, `hcehci.c`, `usbos.h`, `usbnt.h`; `src/usbcore.c` 1-340, 1236-1575, 1960-2075 | `src/usbcore.c` (function list); `src/ntos.c` 351-363 and 597-621; `src/ntmain.c` 100-165; `src/dmapool.c` 1-40; `src/usbhub.c`, `src/usbsleep.h` (by search); `README.md` 18-26, 1040-1188, 1345-1370; `RELEASE-1.3-STATUS.md` 20-30, 70-100, 180-186; `test/runall.sh`; `test/qemu/README.txt` 1-30; the heads of `test/tcompan.py` and `test/thcrestart.py`; `harness/os.c` (function list); `build/*.sh`; `src/SOURCES` | `src/hcxhci.c`, the class drivers, `src/usbdi.c`, `harness/main.c`, the test scripts beyond their heads, `src/usbcore.c` 340-1235, 1576-1960 and 2075-2292 |

## Points common to all three controller types

### Separation of controller logic from the operating system

| | WINUSB | WINUSB 1.4 |
|---|---|---|
| Abstraction header | `src/core/core.h` (302 lines): "portable 32-bit driver core (DOS PM and VxD builds)"; its "platform services" section, 63-91 | `src/usbos.h` (120 lines): "operating system abstraction used by the portable USB code", 1-8 |
| Services declared | `plat_ms`, `plat_udelay`, `plat_mmio`, `plat_irq_attach`, `plat_irq_detach`, `plat_kick`, `plat_mode` and others for input, sound and screens (63-91); memory from one pool, `pool_init`, `kmalloc`, `kmalloc_align`, `kfree`, `vphys`, `pvirt` (110-117), implemented in the core itself (`src/core/winlib.c` 284-298); PCI configuration through `pci_rd*` / `pci_wr*` (124-146), implemented in the core by port 0CF8h (`src/core/pci.c` 12, 21, 39) | `OsAlloc`, `OsFree`, `OsDmaAlloc`, `OsDmaFree`, `OsStallUs`, `OsTimeMs`, `OsSleepMs`, `OsPciRead`, `OsPciWrite`, `OsMapMmio`, `OsUnmapMmio`, `OsIn8/16/32`, `OsOut8/16/32`, `OsLock`, `OsUnlock`, `OsRaise`, `OsLower`, `OsEvent*`, `OsWakeWorker`, `OsInWorker`, `OsLogStr`, `OsGetConfig`, `OsStoreGet/Set`, `OsEntropy` (55-118) |
| Implementations of the abstraction | `src/dos/platdos.c`, `src/vxd/platvxd.c` (`core.h` 63) | `src/ntos.c` for NT, `harness/os.c` for a bare-metal QEMU test kernel (`usbos.h` 6-7; `harness/os.c` 77-430) |
| Port I/O | inline-assembly functions `inb` ... `outl` in `core.h` 26-37, called directly by controller code | the services `OsIn*` / `OsOut*` |
| Operating-system header reached from controller code | none: `uhci.c`, `ohci.c`, `ehci.c` include `usb.h`, which includes `core.h`, which includes the project's own `src/inc/winapi.h`, which includes nothing | `usbos.h` includes `<stdarg.h>` (13) and, unless `USB_HARNESS` is defined, `<ntddk.h>` (43); `OS_IRQL` is `KIRQL` and `OS_EVENT` holds a `KEVENT` in that case (45-51). Every controller file includes `usbnt.h`, which includes `usbos.h` (`usbnt.h` 9) |
| Direct kernel calls in controller files | none | none (`Ke*`, `Mm*`, `Io*`, `Ex*`, `Rtl*`, `Hal*`, `Zw*` calls: 0 in each `hc*.c`) |
| Other reach outside the controller | `usb.c` reads the ELCR at port 4D0h itself (179-182), tests `plat_mode` for DOS (218, 530) and the option word `cb->opts` of the WINDRV control block (98, 150, 205) | `usbcore.c` includes six headers of other subsystems (11-17), calls SD, Thunderbolt, I2C and SMBus services from the worker (1301-1325), includes `pcireloc.c` as text (1377) and reads CR4 with gcc inline assembly when built for 2000/XP (1381-1392) |

Counts in the controller files, by search (the commands are under "How to check the counts"):

| File | Lines | `#include` | Direct port I/O | PCI configuration calls | Platform timing (`plat_ms`) | Delays (`mdelay`, `udelay`) | Pool allocations and frees |
|---|---|---|---|---|---|---|---|
| WINUSB `src/core/uhci.c` | 675 | 1 | 18 | 10 | 0 | 13 | 25 |
| WINUSB `src/core/ohci.c` | 735 | 1 | 0 | 6 | 2 | 10 | 27 |
| WINUSB `src/core/ehci.c` | 859 | 1 | 0 | 14 | 4 | 11 | 29 |

| File | Lines | `#include` | `Os*` calls, total | of which `OsLock`/`OsUnlock` | `OsSleepMs` | `OsPci*` | `OsIn*`/`OsOut*` | `OsGetConfig` |
|---|---|---|---|---|---|---|---|---|
| WINUSB 1.4 `src/hcuhci.c` | 935 | 1 | 47 | 7/7 | 8 | 2 | 4 | 1 |
| WINUSB 1.4 `src/hcohci.c` | 1045 | 1 | 40 | 7/7 | 11 | 0 | 0 | 1 |
| WINUSB 1.4 `src/hcehci.c` | 1257 | 1 | 48 | 6/6 | 8 | 7 | 0 | 1 |

Measured against rdc-usb-core's rule (`AGENTS.md`, "The rule that defines this repository"): neither candidate meets it as it stands. WINUSB's controller files include no operating-system header but reach hardware and platform state directly (port I/O, PCI configuration through its own 0CF8h code, `plat_ms`). WINUSB 1.4's controller files call only declared services, but the header that declares them includes `<ntddk.h>` in every driver build; its harness build (`USB_HARNESS`) is the configuration that includes no operating-system header.

### Concurrency and context model

| | WINUSB | WINUSB 1.4 |
|---|---|---|
| Model | One context runs the stack: `usb_poll` (`usb.c` 871-885) from the platform's timer or event; the interrupt entry `usb_irq` (`usb.c` 355-372) calls each controller's `irq` operation, which only acknowledges status and sets `hc->pending` (`uhci.c` 246-254, `ohci.c` 265-273, `ehci.c` 295-303) | A worker context runs enumeration, configuration and synchronous transfers; schedules and transfer state are guarded by one global lock; completions are collected under the lock and their callbacks run after it is released (`usbcore.c` 5-9, 68-107, 141-159) |
| Locks in controller code | none (`irq_save` / `irq_restore` exist, `core.h` 38-41, and are not used in `uhci.c`, `ohci.c`, `ehci.c`) | `OsLock` around every schedule link and unlink, cancel and isochronous queue change (counts above); NT implements it as a spin lock (`ntos.c` 597-608) |
| Interrupt path | interrupt status acknowledged in `irq`; all work in `poll` | NT: `Isr` calls the controller's `Interrupt` and queues a DPC that runs `UsbPollAll` (`ntmain.c` 114-136, 161) |
| Waiting inside controller code | busy waits: `udelay(1100)` for a frame (`uhci.c` 290, 329, 333, 634), `wait_frame` up to 5 ms (`ohci.c` 76-82, `ehci.c` 80-85), doorbell up to 50 ms (`ehci.c` 70-78) | `OsSleepMs` (worker only, `usbos.h` 64) after unlinks and cancels; `OsStallUs` polling loops (`hcehci.c` 139-156, 162-179) |
| Context stated per function | no | partly: "lock held" comments on the isochronous functions (3 per file); `usbos.h` 64 and 99 state "worker context only" |
| Interrupt or polling | interrupt when the line is level-triggered (ELCR) and no other PCI function uses it, otherwise polling; a line that keeps firing for others is dropped (`usb.c` 177-251) | polling unless the setting `UseInterrupts` is 1 (`hcuhci.c` 180, `hcohci.c` 222, `hcehci.c` 362; `README.md` 1352-1353) |

What the interrupt entry touches beyond registers: WINUSB's `irq` operations set `hc->pending` (above); WINUSB 1.4's `OhciInterrupt` clears the done-head word of the HCCA, `Hcca[33]`, when the done-head interrupt is pending (`hcohci.c` 927-948). Record 0006 states the interrupt-shared state a core may touch (its choice 10); "registers only" is not what either candidate does.

**Global state behind WINUSB 1.4's one lock.** WINUSB 1.4's lock guards more than each controller's schedule: the completion list `DoneHead`/`DoneTail` that `UsbXferDone` appends to and `UsbPollAll` takes (`usbcore.c` 68-159), the controller array `UsbHcs` that `UsbPollAll` walks under it, and the DMA sub-pool's free lists and page table (`dmapool.c` 24-26; taken under `OsLock` at 64, 83 and 110). A lock per controller does not protect these by itself: the choice is to partition the completion list and the pool by controller, to keep a separate shared lock with a stated order, or to keep the one lock at first; it is record 0006's choice 4, together with the companion controllers' interplay with their EHCI (`usbcore.c` 1240-1242, 2042-2053).

**Cancellation sleeps.** WINUSB 1.4's cancel operations wait for the controller to leave the descriptors they unlink: `UhciCancel` unlinks and calls `OsSleepMs(2)` before retiring (`hcuhci.c` 839-864); `OhciCancel` sets the ED's skip bit and calls `OsSleepMs(2)` (`hcohci.c` 951-973); `EhciCancel` calls `QhUnlink` (`hcehci.c` 1169-1188), which sleeps 2 ms for a periodic QH or waits for the async advance doorbell (`hcehci.c` 205-222). `UsbCancelPipe` calls the operation and then retires every queued transfer as aborted (`usbcore.c` 245-260). Each is therefore a work-context operation as written. Whether the contract's cancel is a work-context operation or a request that does not block and completes later is record 0006's choice 2.

### Memory model

| | WINUSB | WINUSB 1.4 |
|---|---|---|
| DMA memory | one physically contiguous pool given by the platform (`core.h` 110-117; `corent.c` 206); `vphys` is linear offset plus pool base (`winlib.c` 295-298). The VxD allocates it with PageContig and a highest page of 0FFFFFh, that is below 4 GB (`platvxd.c` 1535-1551); the DOS driver places it in its core window (`winstor.asm` 5490-5495; sizes 5155, 5157) | `OsDmaAlloc`: contiguous, page aligned, below 4 GB (`usbos.h` 58; `ntos.c` 351-360); `dmapool.c` carves blocks of 32 to 4096 bytes aligned to their size class (1-40) |
| Descriptors | allocated per transfer from the pool (`uhci.c` 108, `ohci.c` 84-88, `ehci.c` 132-147) | allocated per pipe when it opens, fixed counts (`hcuhci.c` 595-621, `hcohci.c` 86 and 704-710, `hcehci.c` 70-71 and 936-941) |
| Transfer buffers | must be pool memory: controller code takes `vphys` of the caller's buffer (`uhci.c` 134, `ohci.c` 93, `ehci.c` 142); control transfers go through a 4 KB bounce `ctlbuf` (`usb.c` 10, 69); disks through a 64 KB bounce (`blk.c` 8, 34) | the caller gives a physical address (`USB_XFER.Phys`) or a page frame list (`USB_XFER.Pfn`, `usbnt.h` 136-158; `usbcore.c` 110-128); `UsbTransfer` splits at 64 KB boundaries (`usbcore.c` 326-340); pages above 4 GB go through a bounce buffer on the NT side (`ntscsi.c` 321) |
| Pointers in DMA descriptors | host pointers stored in the descriptor's software words, with sizes fixed for 32-bit pointers (`uhci.c` 33-38, `ohci.c` 36-41, `ehci.c` 28-33) | software words placed for 64-bit pointers (`hcuhci.c` 65, 336; `hcehci.c` 115); `USB_UPTR` is a pointer-wide integer (`usbos.h` 27, 46) |
| Registers above 4 GB | BARs moved below 4 GB at start (`core.h` 144; `MANUAL.md` 787-813) | BARs moved below 4 GB when the kernel cannot map them (`usbcore.c` 1371-1415, 1502-1510) |

### What is shared between the three types (candidates for `src/common`)

| | WINUSB | WINUSB 1.4 |
|---|---|---|
| Controller interface | `struct usb_hcops` (`usb.h` 152-171) and, for root ports, `struct usb_hubops` (`usb.h` 106-113) | `HCD_OPS` (`usbnt.h` 253-274), root ports included (`PortStatus`, `PortClearChange`, `PortReset`, `PortDisable`) and `Release` |
| Transfer abstraction | `struct usb_xfer`, `struct usb_pipe` (`usb.h` 54-84); each controller keeps one active transfer and a software queue per pipe (for example `uhci.c` 256-268) | `USB_XFER`, `USB_PIPE` (`usbnt.h` 136-183); the core queues per pipe and refuses a second transfer unless the controller sets `QueueOk` (`usbcore.c` 195-243); none of the three sets it (`QueueOk` is set only in `hcxhci.c` 691) |
| Isochronous abstraction | a stream with `fill` and `done` callbacks, scheduled ahead by `usb_iso_service` from `usb_poll` (`usb.h` 86-104; `usb.c` 520-591) | a transfer with a packet list `USB_ISO_PACKET` (`usbnt.h` 124-134, 155-157) |
| Normalized port status | `PS_*` (`usb.h` 33-44) | `PS_*` (`usbnt.h` 239-251) |
| Root-port state machine | `hub_scan` with states `PST_*`, for root and external hubs alike (`usb.h` 117-131; `usb.c` 801-863) | `UsbPortPoll` for root ports (`usbcore.c` 1236-1296); external hubs in `usbhub.c` |
| Enumeration | `enumerate` (`usb.c` 630-738) | `Enumerate`, `ChooseConfig`, `UsbDevAttach` (`usbcore.c` 977-1210; function list only) |
| Controller discovery and BIOS hand-off order | `usb_start_all`: chipset fixes, every controller's early hand-off, Intel routing, then start in PCI order (`usb.c` 283-318) | `UsbInit`: PCI scan, companion linking, start xHCI, then EHCI, then UHCI, then OHCI (`usbcore.c` 1978-2071) |
| DMA allocator | `winlib.c` pool | `dmapool.c` (114 lines) |
| Shared files, lines | `usb.c` 1084, `hub.c` 176, `usb.h` 349, `core.h` 302 (also declares disk, sound and input services), `winlib.c` 407 | `usbcore.c` 2292 (also holds PCI hot plug, BAR relocation and calls into non-USB subsystems), `usbhub.c` 411, `usbnt.h` 437 (also declares class drivers and 2000/XP items), `usbos.h` 120, `dmapool.c` 114, `usbutil.c` 245 |

A controller core's choice carries the shared layer with it: WINUSB 1.4's controller files call `UsbXferDone`, `UsbXferPhys`, `UsbDmaAlloc`, `UsbLog` and use `USB_XFER.Hc[8]` as private words (`usbnt.h` 152); WINUSB's call `usb_new_hub`, `usb_irq_setup`, `usb_iso_late` and use `hcpriv`. The xHCI core's source is chosen in its own record; whatever `src/common` becomes must also serve it.

### Tests and stated hardware coverage

| | WINUSB | WINUSB 1.4 |
|---|---|---|
| Host tests of controller code | none; the host tests cover touchpads (`src/tests/host/tp`; `MANUAL.md` 884-891) | none of the controller files on the build host; `test/host/*` test class-level reset and rundown (by file names; not read) |
| Emulator tests | whole drivers in QEMU with SeaBIOS: "UHCI / OHCI / EHCI (+ companion) / xHCI enumeration", storage, hot plug, audio on UHCI, OHCI and xHCI, cameras with full- and high-speed isochronous (`MANUAL.md` 893-913) | the portable core run on a bare-metal harness against QEMU's UHCI, OHCI, EHCI and xHCI (`README.md` 1083-1087; `test/runall.sh` 4-18), with companion tests for UHCI and OHCI behind EHCI (`test/tcompan.py`; `runall.sh` 13) and controller restart cycles (`test/thcrestart.py`); audio on every controller including EHCI behind a transaction translator (`README.md` 1088-1094; `runall.sh` 24-36) |
| Emulator changes | none stated | QEMU 8.2.2 patched for "siTD (split isochronous) execution" in `hcd-ehci.c` and a high-speed hub with a transaction translator (`test/qemu/README.txt` 1-12) |
| Real hardware, as stated | "the drivers were verified in QEMU and by code review. The fixes for particular Intel / AMD hardware were written from the Linux drivers and the datasheets" (`MANUAL.md` 916-917). The AMD-8111 EHCI is not used; its ports work through OHCI (`MANUAL.md` 682-683; `usb.c` 99-100) | "Support for every device and OS, and on physical hardware, is not verified" (`README.md` 21-26); "Real hardware: an Intel i7-3770 system", without the controllers named (`README.md` 1186-1187); "Intel's EHCI / xHCI port switching is untested" (`README.md` 1355) |

Neither candidate states a reading of these three controllers on real hardware that names the controller. WINUSB's documents state no test of a full- or low-speed device behind a high-speed hub; WINUSB 1.4 states that stock QEMU could not run that case without its patch.

### Compiler constraints

The core is to build in C with no C run-time library and with no 16-bit build, as 32-bit flat code on x86 and as native 64-bit code for amd64 with device addresses still 32-bit (the reading in "Decided"), with MSVC 6.0 and the Windows 2000 DDK, MSVC 6.0 and the NT 4.0 DDK, WDK 7.1 for amd64, and Open Watcom 2 at its pinned snapshot (DOS protected mode and VxD) (maintainers; `AGENTS.md`, "Coding style"). No build of either candidate with any of these was run for this record.

| Assumption | WINUSB | WINUSB 1.4 controller files | WINUSB 1.4 shared files |
|---|---|---|---|
| Memory model | 32-bit flat (`wcc386 -mf`, `build.sh` 55) | flat 32- or 64-bit pointers | as controller files |
| Inline assembly | Open Watcom `#pragma aux` for port I/O, flags, CPUID, MSR, cache (`core.h` 26-54) | none | gcc `__asm__` reading CR4 under `USB_WDM` (`usbcore.c` 1387) |
| Variadic macros | `DBG`, `DBG2` (`core.h` 121-122) | none | `RL_LOG` (`usbcore.c` 1376), outside any conditional |
| 64-bit integer type | `unsigned long long` (`core.h` 8, 12) | none | `ULONGLONG`: `unsigned long long` in the harness (`usbos.h` 20), the DDK's type otherwise |
| C dialect checks | none stated | `-std=gnu89 -Wdeclaration-after-statement` (`build/ntbuild.sh`) | as controller files |
| C run-time | none: `-zl` (`build.sh` 55); the core defines `memset`, `memcpy`, `memcmp`, `strlen` under the run-time's names (`core.h` 93-100) | none: `UsbMemSet`, `UsbMemCpy` (`usbnt.h` 17-23) | as controller files |
| 64-bit cleanliness | no: pointer-to-`u32` conversion in `vphys`, descriptor layouts sized for 32-bit pointers (above) | yes by layout (above); amd64 built with MinGW, not WDK 7.1 (`build/wdmbuild.sh`) | as controller files |
| MSVC 6.0 with the NT 4.0 DDK | not tried | `README.md` 1064-1067: the 1.0 binaries were built with the NT 4.0 DDK and Visual C++ 4.0; the 1.1 and 1.2 binaries come from MinGW. Whether 1.3 builds with the NT 4.0 DDK under any compiler is not stated | `RL_LOG` is a variadic macro (`usbcore.c` 1376), which MSVC 6.0 does not have; the GCC assembly at 1387 is under `USB_WDM` only |
| 16-bit DOS | not wanted (maintainers: "No, 32-bit only"); WINUSB runs its core in 32-bit protected mode beside a NASM real-mode driver (`src/dos/winstor.asm`) | not wanted | not wanted |

Acceptance on the toolchains, as for the xHCI core (record 0002, section 7): a compile-and-link check of each arriving file on the four toolchains, with code, data and BSS sizes, state sizes, DMA needs and the deepest stack recorded in `docs/testing/` (roadmap, Phase 6). The constructs to watch, found by reading: WINUSB's `long long` types, Watcom assembly and variadic macros (`core.h` 8-12, 26-54, 121-122), its pointer-to-`u32` conversions (`winlib.c` 295-304) and its descriptor software words sized for 32-bit pointers (`uhci.c` 33-40); WINUSB 1.4's variadic macro and GCC assembly (`usbcore.c` 1376-1387).

### Are the two implementations related?

Measured, not assumed:

- Both mirrors' git histories carry the same author name and the same two e-mail identities. Neither project's tracked text names the other (`git grep -i usbnt` in `external/WINUSB` and `git grep -i "winusb\|windrv"` in `external/USBNT` find nothing). The histories are release snapshots and do not show which code came first; this record uses no commit dates.
- Identical lines: none. Comparing each pair after removing comments, strings and white space, no line longer than 20 characters is shared: `uhci.c` / `hcuhci.c` 0 of 242 and 250, `ohci.c` / `hcohci.c` 0 of 268 and 333, `ehci.c` / `hcehci.c` 0 of 299 and 374. The first releases compare the same way (0 shared lines for each pair).
- Naming: different conventions throughout (lower case with underscores and `u32` in WINUSB, mixed case and `ULONG` in WINUSB 1.4). Identifiers shared after folding case and underscores: 22% (UHCI), 20% (OHCI), 18% (EHCI), against 14% between unrelated pairs such as `ehci.c` and `hcuhci.c`.
- Numeric literals above 16: 44% (UHCI), 61% (OHCI), 57% (EHCI) shared, against 22% to 30% for unrelated pairs. Most shared values are register offsets and bit positions fixed by the specifications; the shared choices that are not fixed by them are OHCI's default frame interval 11999, its FSMPS and PeriodicStart formulas and LSThreshold 628h (`ohci.c` 528-546; `hcohci.c` 246-287), which other stacks also use.
- Structure: the same design in each pair. UHCI: one QH per pipe on a skeleton of interrupt, control and bulk QHs with every frame-list entry pointing at the interrupt skeleton (`uhci.c` 479-489; `hcuhci.c` 198-216); the same port count rule (bit 7 reads 1, at least two ports; `uhci.c` 497-504; `hcuhci.c` 234-245). OHCI: four list heads, all 32 HCCA entries on the interrupt head, the isochronous EDs behind it (`ohci.c` 534-540; `hcohci.c` 264-276). EHCI: the same USBLEGSUP walk with a guard of 16 and a forced take-over after 1 s (`ehci.c` 481-509; `hcehci.c` 286-314); an inactive qTD as the alternate next pointer (`ehci.c` 545-548; `hcehci.c` 223-227); hand-over to the companion on a K state or a port not enabled after reset (`ehci.c` 447-472; `hcehci.c` 503-539); one start split and complete splits in microframes 2 to 4 for interrupt endpoints behind a transaction translator (`ehci.c` 125-128; `hcehci.c` 272-277); one start split per 188 bytes, at most six, for isochronous OUT (`ehci.c` 709-712; `hcehci.c` 704-709).
- Divergence: WINUSB's three controller files are unchanged from its first commit to 1.2 (`git diff --stat 5f7f54b 931b07f -- src/core/uhci.c src/core/ohci.c src/core/ehci.c` prints nothing). WINUSB 1.4's grew from 1.0 to 1.3: `hcuhci.c` 648 to 935 lines, `hcohci.c` 723 to 1045, `hcehci.c` 815 to 1257 (`git diff --stat f99b1a7 bf571d2`).

The measurements fit one design written twice, not one text derived from the other. This record does not establish which came first.

## UHCI

### Files

| | WINUSB `src/core/uhci.c` | WINUSB 1.4 `src/hcuhci.c` |
|---|---|---|
| Lines | 675 (isochronous 536-639) | 935 (isochronous 333-555) |
| Entry points | `uhci_early` 650-659, `uhci_attach` 661-675, the operations table `uhci_ops` 643-647 and `uhci_hubops` 641 | `UhciOps` 914-935 |
| Reset and start | `uhci_start` 463-509 | `UhciStart` 166-252 |
| Transfers | `start_xfer` 93-158, `check_xfer` 185-227, `uhci_poll` 229-244 | `UhciSubmit` 666-728, `CheckQh` 744-795, `UhciPoll` 797-821 |
| Largest transfer | as large as the pool allows (TDs allocated per transfer, 105-108) | 4096 bytes per submission (`UHCI_MAX_XFER`, 64, 246); the core splits |

### Coverage against the UHCI design guide (revision 1.1)

| Item | WINUSB | WINUSB 1.4 |
|---|---|---|
| Legacy support (USBLEGSUP, PCI C0h) | present: saved, SMI and trap bits cleared with 8F00h, PIRQ enabled with 2000h (`ubios_save` 430-443, `uhci_start` 469-470, 496); the BIOS's state and register written back at stop so the BIOS keyboard works after Windows (`ubios_restore` 446-461, `uhci_stop` 528) | partial: 8F00h written at start, 2000h only when interrupts are used (183, 229-232); nothing given back at stop (`UhciStop` 254-264) |
| Global reset | present (474-476) | absent: host controller reset only (185-196) |
| Host controller reset | present (477-478) | present, with a 100 ms timeout reported (188-196) |
| Frame list, QH, TD | present: 1024 entries, skeleton QHs (479-489); TDs of 32 bytes (33-38) | present (198-216); TDs of 64 bytes with software words (65) |
| Control, bulk, interrupt | present (93-158) | present (666-728) |
| Isochronous | present: one TD per frame at the head of the frame's list (536-639) | present: a ring of 512 TDs linked ahead of the skeleton (88-98, 336-555) |
| Interrupt polling intervals | absent: every interrupt QH is in every frame (489) | absent: same (214-216) |
| Bandwidth accounting, FSBR | absent (bulk skeleton terminates, 483) | absent (211) |
| Root hub | port operations only, no hub device model (`rh_*` 349-402) | port operations only (270-330) |
| Port reset, enable | present: 50 ms, then up to ten enables (375-395) | present: same sequence (294-323) |
| Port suspend, resume, remote wakeup | absent | absent (`PORT_SUSP` defined, 39, never used) |
| Stall, babble, CRC/timeout, bit stuff | mapped to `XS_STALL`, `XS_BABBLE`, `XS_ERROR` (202-206) | mapped by `TdStatus` (730-742) |
| Host system error, process error | status cleared, not reported (234-235, 249-251) | logged in polling mode, not recovered (812-820) |
| Interrupt or polling | interrupts enabled at start (494); used per the line policy in `usb.c` | polling by default (180, 229-232) |
| Removal of the controller (registers read FFFFh) | not checked in status paths | checked (276-278, 832) |
| Release of controller memory | in `uhci_stop` (521-533) | `UhciRelease` only after DMA is seen halted (896-912) |
| Power management | absent | absent at this level |
| Vendor quirks | none in this file | none |

Error paths: `uhci_attach` uses the result of `kmalloc` without a check (668-669), and `uhci_iso_start` returns without freeing what it allocated (573-577). `UhciStart` returns on a failed allocation leaving earlier allocations to `UhciRelease` (198-206).

### Options, cost and risk

| Option | Cost | Risk |
|---|---|---|
| A. Start from WINUSB's `uhci.c` | replace direct port I/O and PCI access with contract services; add locking for NT and WDM hosts; re-lay the TD software words for 64-bit; write host tests | locking added to code written for one context; no existing test of this file outside whole-driver QEMU runs |
| B. Start from WINUSB 1.4's `hcuhci.c` | move `usbos.h` off `<ntddk.h>`; adapt to the contract in `src/include`; add global reset and the BIOS hand-back as separate changes; check the four toolchains | the shared layer comes with it (`usbnt.h`); interrupts are the less-used path (polling default) |
| C. New code from the design guide, both as references | the most writing | regressions that neither candidate has |

**Decided: B**, WINUSB 1.4's `hcuhci.c` (maintainers). The comparison's reasons: it already calls only declared services, holds a lock discipline, is laid out for 64-bit, and runs on a harness that is not an operating system. WINUSB's global reset and BIOS hand-back (`ubios_restore`) are added as separate, recorded changes with the older systems' phases (maintainers: "With the older systems' phases").

### Questions for the maintainers (UHCI)

The hand-back to the BIOS at stop is answered by the decision above. Still open:

1. Are interrupt intervals and FSBR to be added in the parity work, or recorded as later work? Answered with question 3 of all three (maintainers: "Adopt [an independent review's] split (Recommended)"), `docs/roadmap.md`, question 8: interrupt intervals are parity work under a record of their own (task 3.21); FSBR is later work, storage throughput measured first.

## OHCI

### Files

| | WINUSB `src/core/ohci.c` | WINUSB 1.4 `src/hcohci.c` |
|---|---|---|
| Lines | 735 (isochronous 589-710) | 1045 (isochronous 403-657) |
| Entry points | `ohci_early` 506-517, `ohci_attach` 720-735, `ohci_ops` 714-718 | `OhciOps` 1024-1045 |
| Reset and start | `ohci_start` 519-563 | `OhciStart` 205-322 |
| Transfers | `start_xfer` 102-146, `check_xfer` 199-246, `ohci_poll` 248-263 | `OhciSubmit` 759-829, `CheckEd` 845-894, `OhciPoll` 904-926 |
| Largest transfer | as the pool allows (TDs per transfer, 84-88) | 64 KB, at most 12 TDs per ED (86, 317) |

### Coverage against OHCI 1.0a

| Item | WINUSB | WINUSB 1.4 |
|---|---|---|
| SMM hand-off (InterruptRouting, OwnershipChangeRequest) | present: OwnershipChange interrupt enabled, OCR set, up to 1 s, then taken (`ohci_handoff` 496-504) | present: OCR set, up to 1 s, then InterruptRouting cleared by force (227-240) |
| BIOS driver active without SMM | not distinguished: always reset (530-531) | present: a controller found not in reset is put in reset for 50 ms (241-244) |
| Hand-back to the BIOS at stop | present: the schedule registers, InterruptRouting and the legacy emulation register at 100h written back (`obios_save` 459-475, `obios_restore` 478-493) | absent (`OhciStop` 324-334) |
| Host controller reset, frame interval | present; a zero frame interval replaced by 11999 (528-533, 544-546) | present; a frame interval outside 11000-13000 replaced (246-258, 285-287) |
| HCCA, ED, TD, isochronous TD | present (534-543; 36-45; 590-593) | present (260-281; 89-105; 124-137) |
| Control, bulk, interrupt | present | present |
| Isochronous | present: one isochronous TD per packet (589-710) | present: isochronous TDs of up to eight frames within two pages (510-593) |
| Interrupt polling intervals (the 32-entry tree) | absent: all 32 HCCA entries on one head (540) | absent: same (274-276) |
| Done queue | not used: TDs are scanned per pipe | not used for completion; only acknowledged (5-6, 896-902) |
| Root hub | port operations only (391-434) | port operations only (340-401) |
| Port power | global power set and every port powered (556-558) | powered only when NoPowerSwitching is clear (306-315) |
| Port reset | present (416-428) | present, 200 ms timeout reported (364-394) |
| Port suspend, resume, remote wakeup | absent | absent |
| Stall, data overrun (babble), CRC and others | mapped by `cc_status` (189-197) | mapped by `CcStatus` (831-838) |
| Unrecoverable error | enabled as an interrupt (548) and acknowledged; not recovered | logged in polling mode, not recovered (915-918) |
| Interrupt or polling | interrupts enabled at start (548) | polling by default (222, 294-296) |
| Removal (registers read FFFFFFFFh) | not checked | checked (223-225, 346-348, 937-939) |
| Release of controller memory | in `ohci_stop` (574-586) | `OhciRelease` only after the controller is seen in reset (1007-1022) |
| Vendor quirks | none in this file; AMD and VIA companions named as supported (`MANUAL.md` 682-684) | none |

Error paths: `ohci_start` does not check its allocations (534-538); `ohci_iso_start` returns without freeing (615-620).

### Options, cost and risk

As for UHCI, with these differences: WINUSB's `ohci.c` needs only `plat_ms` and PCI access replaced (no port I/O), so option A costs less here than for UHCI; WINUSB 1.4's fixed 12 TDs per ED limit a submission to 64 KB, which the core's splitting already serves.

**Decided: B**, WINUSB 1.4's `hcohci.c` (maintainers), for the reasons given under UHCI and because it already handles a controller found running without SMM. WINUSB's hand-back to the BIOS, the legacy emulation register included (`obios_restore`), is added as a separate, recorded change with the older systems' phases.

### Questions for the maintainers (OHCI)

1. Which of the two port power rules is wanted: power every port (WINUSB) or honour NoPowerSwitching (WINUSB 1.4)? Answered: honour NoPowerSwitching, as built (maintainers: "Honour NoPowerSwitching (Recommended)"), `docs/roadmap.md`, question 9.

## EHCI

### Files

| | WINUSB `src/core/ehci.c` | WINUSB 1.4 `src/hcehci.c` |
|---|---|---|
| Lines | 859 (isochronous 605-821) | 1257 (isochronous 553-906) |
| Entry points | `ehci_early` 831-842, `ehci_attach` 844-859, `ehci_ops` 825-829 | `EhciOps` 1236-1257 |
| Reset and start | `ehci_start` 530-577 | `EhciStart` 346-442 |
| Transfers | `start_xfer` 160-205, `check_xfer` 239-276, `ehci_poll` 278-293 | `EhciSubmit` 1013-1074, `CheckQh` 1087-1124, `EhciPoll` 1126-1151 |
| Largest transfer | as the pool allows; a qTD carries at most 16 KB (188) | 64 KB contiguous, or a page list of up to 1 MB (427-428); 80 qTDs for bulk (70) |

### Coverage against EHCI 1.0 and its addenda

| Item | WINUSB | WINUSB 1.4 |
|---|---|---|
| USBLEGSUP, BIOS/OS semaphore | present: OS Owned set, up to 1 s, BIOS Owned cleared by force (`legacy_handoff` 481-509) | present: same (`EhciHandoff` 286-314) |
| USBLEGCTLSTS (SMI enables) | SMIs off except the SMI on OS ownership change, kept as the BIOS set it; status bits cleared (502-505) | written 0 (310) |
| Hand-back to the BIOS at stop | present: OS Owned cleared when the BIOS asked for the ownership SMI (`legacy_release` 513-528, `ehci_stop` 589) | absent (`EhciStop` 444-455) |
| Halt, reset | present (539-543) | present, with halt wait and timeouts reported (370-379) |
| Periodic frame list, async list, QH, qTD | present (544-563; 28-39) | present (389-411; 72-73) |
| Control, bulk, interrupt | present | present; IN qTDs point their alternate next at an inactive qTD (223-227, 996) |
| Isochronous high speed (iTD) | present (721-743) | present (778-825) |
| Isochronous full speed behind a TT (siTD) | present (692-719); a full-speed device on a root port is refused as the companion's (665) | present (742-777); refused without a TT (630-632) |
| FSTN | absent (a FSTN link ends the walk, 652) | absent |
| Interrupt polling intervals, periodic tree | absent: one interrupt QH in every frame, S-mask microframe 0 (125-128, 560) | absent: same (272-277, 403-405) |
| Bandwidth accounting, TT budget | absent | absent |
| Split transactions, TT fields in the QH | present: hub address and port (123-124) | present (269-271) |
| Multi-TT | not used here (`mtt` read in `hub.c` 140, used only in `xhci.c`) | not used (`HubMtt` set to 0, `usbhub.c` 182) |
| Clear TT Buffer after an error | absent | absent |
| Async advance doorbell | present, polled up to 50 ms (`doorbell` 70-78) | present, polled up to 20 ms (`AsyncWaitAdvance` 162-179) |
| CONFIGFLAG | set at start, cleared at stop (567, 586) | set at start, cleared at stop (419, 453) |
| Port owner, companions | present: low speed (K state) or not enabled after reset handed over (447-472); the port state waits until the owner bit clears (`usb.c` 828-829, 857-859); `companion_of` declared (`usb.h` 183) and not used | present: the same rules (490-539); companions linked to the EHCI of the same PCI device (`usbcore.c` 2042-2053) and kept from enumerating while the EHCI's children are retained in a controller sleep (`usbcore.c` 1240-1242) |
| Start order with companions | every controller's hand-off first, then start in PCI order (`usb.c` 291-316) | EHCI started before UHCI and OHCI (`usbcore.c` 2055-2058) |
| Root hub | port operations only (412-479) | port operations only (461-547) |
| Port power (PPC) | present (569-571) | present (430-438) |
| Port reset | present, 50 ms (447-472) | present, 50 ms, 20 ms completion timeout reported (503-539) |
| Port suspend, resume, remote wakeup | absent | absent |
| Stall, babble, data buffer error, transaction error | mapped (258-265) | mapped by `TokenStatus`, using the error counter to tell a stall (1076-1085) |
| Host system error | acknowledged, not reported or recovered (284, 298-300) | logged in polling mode, not recovered (1146-1149) |
| 64-bit capable controllers (CTRLDSSEGMENT) | written 0 when HCCPARAMS bit 0 is set; high address words 0 (561; 714-716) | same (407-409; 979-981) |
| Interrupt threshold | 8 microframes (566) | 1 microframe (414) |
| Interrupt or polling | interrupts enabled at start (565) | polling by default (362, 413) |
| Removal (registers read FFFFFFFFh) | not checked | checked (145-147, 363-365, 467-469) |
| Release of controller memory | in `ehci_stop` (590-602) | `EhciRelease` only after the controller is seen halted (1219-1234) |
| Power management | absent | controller sleep is handled on the 2000/XP side (`usbsleep.h`, `usbdi.c`; not read in full); nothing in this file |
| Vendor quirks | in `usb.c`: AMD-8111 EHCI (1022:7463) not used (99-100); ATI/AMD SB600 and SB700 A12 (1002:4386; 1002:4396 when the SMBus function 1002:4385 is revision 3Bh): PCI 53h bit 3 (120-129); VIA VT6212 (1106:3104, rev 6xh): PCI 4Bh bit 5 (130-134); Intel xHCI port routing for 8086:1E31, 8C31, 9C31, 8CB1, 9CB1, 8D31, 0F35 (140-162) | none for EHCI; Intel routing for any Intel xHCI, by a setting (`usbcore.c` 1331-1369, 2018-2020); Intel's rate-matching hub handled as an ordinary TT hub (1-7) |

Error paths: `start_xfer` uses the status qTD without checking its allocation (169-172). `QhAlloc` sets `NTd` only when every qTD was allocated, so a failure part-way leaves the earlier qTDs unreleased by `QhFree` (316-344, 936-941).

### Options, cost and risk

As for UHCI and OHCI, with these differences. Option A brings the vendor quirks and the BIOS hand-back, and carries the untested split-transaction paths (no test behind a high-speed hub is stated). Option B brings page lists for transfers up to 1 MB, the alternate-next guard on IN transfers, and split-transaction isochronous tested on a patched emulator; it lacks the vendor quirks and the hand-back.

**Decided: B**, WINUSB 1.4's `hcehci.c` (maintainers), for the reasons given under UHCI and the split-transaction coverage above. WINUSB's vendor quirks (AMD-8111, SB600/SB700, VT6212) and its hand-back (`legacy_release`) are carried as separate, recorded changes with the older systems' phases (maintainers: "With the older systems' phases"). The partial-allocation leak of `QhAlloc`/`QhFree` (above) is fixed in its own change after arrival, with a host test, not on arrival.

### Questions for the maintainers (EHCI)

1. Which USBLEGCTLSTS rule is wanted: keep the SMI on OS ownership change so the BIOS can take the controller back (WINUSB), or clear every SMI enable (WINUSB 1.4)? Answered first: clear every SMI enable (maintainers: "Clear every enable (Recommended)"); answered again, the answer standing in place of that one: keep the SMI on OS ownership change and clear the others (maintainers: "Keep ownership SMI (Recommended)"), so that WINUSB's hand-back can let the BIOS take the controller back; `docs/roadmap.md`, question 10 and task 3.14, a change of the core's code from today's clear-all.
2. Do WINUSB's vendor quirks live in `src/common` with discovery or in `src/ehci`? Answered: split by kind (maintainers: "Split by kind (Recommended)"), `docs/roadmap.md`, question 11 and task 3.15: AMD-8111's rule (its EHCI not used) in discovery, `src/common`; the SB600/SB700 and VT6212 configuration bits in `src/ehci`, at that controller's start.
3. Which start order with companions is wanted: hand-offs first then PCI order (WINUSB), or EHCI first (WINUSB 1.4)? Answered: EHCI first, as built (maintainers: "EHCI first (Recommended)"), `docs/roadmap.md`, question 12.

## Questions for the maintainers (all three)

Answered and entered in "Decided": the common layer's first draft (WINUSB 1.4's), where WINUSB 1.4's code stands in the order ("Any order, core by core"), and the 16-bit build ("No, 32-bit only"). Still open:

1. Interrupt or polling as the default: is that a choice of the host side (both candidates place it in controller or core code), and which default is wanted? (Record 0006, choice 14.) Answered (maintainers: "Interrupts, host picks (Recommended)"), `docs/roadmap.md`, question 13: interrupts by default; each host may choose polling at start; the core can fall back to polling at run time and tells the host.
2. Is the build of the chosen files on the four toolchains, before any change, the first task after they arrive, so that the toolchain cost is measured rather than estimated? (Roadmap, Phase 6, is placed so; the maintainers may move it.) Answered: yes, as done for the arrived cores (maintainers: "Yes, as done (Recommended)"), `docs/roadmap.md`, question 14.
3. Interrupt intervals, bandwidth, FSBR, FSTN, Clear TT Buffer, port suspend and resume, remote wakeup, recovery from a host system error and controller power management are absent from both. Are they parity work or later design records? Answered (maintainers: "Adopt [an independent review's] split (Recommended)"; the words in brackets stand in for a name in the label as given), `docs/roadmap.md`, question 8: parity work, each under a record of its own: interrupt intervals, basic bandwidth and transaction-translator placement, Clear TT Buffer (tasks 3.21 to 3.23); later, as each host needs it: port suspend and resume, remote wakeup, recovery from a host system error, controller power management, FSBR (storage throughput measured first); not needed: FSTN.
4. Which machines give the first real-hardware readings of these cores, given that neither candidate names one for these controllers? Answered: none for now (maintainers: "None for now (Recommended)"), `docs/roadmap.md`, question 15: emulator readings only, called that; real-hardware readings later if a maintainer offers a machine.

The cancellation context (above, "Cancellation sleeps") and the global state behind the one lock bind these cores, and are settled with record 0006's choices 2 and 4.

## Read again: WINUSB 1.4-pre (roadmap task 2.6)

WINUSB 1.4's code now lives in WINUSB, as `src/nt` of a snapshot the maintainers allowed as a read-only reference, named "WINUSB 1.4-pre" (it is not a git checkout and has no commit); code may arrive from it as it stands (maintainers: "Just get the code from there, no need to cite or commit."), each file's SHA-256 kept for the arrival checks. The files read, their hashes, the method and the full list of deltas with their lines on both sides are in `docs/legal-provenance.md`, "Read again: WINUSB 1.4-pre"; the shared layer's deltas are in record 0005, section 10. This section records what bears on the three cores and on the interim xHCI core, and what WINUSB 1.4-pre's `src/core` changes in the lines records 0043, 0020 and 0046 take from WINUSB 1.2. It changes no choice above: the base stays WINUSB 1.4 (its NT line, as it stood at 1.3) at `bf571d2`, and `candidate/usbnt` is not rebased on WINUSB 1.4-pre (maintainers: "Take 1.4 changes one by one (Recommended)"): each useful change of 1.4 comes in through its own record. Each delta is a candidate follow-up, to be taken, if at all, by its own record (questions 380 and 381); the maintainers' answer is recorded beside the grant, and code whose file states GPL-2.0-only or that is derived from Linux still needs a recorded basis before it enters this MPL-2.0 repository (`docs/legal-provenance.md`, "What the warnings bear on"): of the controller files' deltas none is in such a file; F5's comment names Linux's `ehci-q.c` as its approach. The labels F1 to F12 and W1 to W7 are that table's.

**The controller files against `candidate/usbnt` and `src/`.** WINUSB 1.4-pre changes `hcuhci.c` in 26 lines, `hcohci.c` in 22, `hcehci.c` in 166 and `hcxhci.c` in 20 (line endings set aside). Besides the include of `winusbnt.h` for `usbnt.h` (F9, cosmetic), there are three changes:

1. **Interrupts switched on by the host, after its handler is connected (F1; a fix, with a feature).** Each core's `Start` no longer reads `UseInterrupts` and leaves `UseIrq` clear (`hcuhci.c:180`, `hcohci.c:222`, `hcehci.c:365`, `hcxhci.c:635`, against `candidate/usbnt` the same lines but `hcehci.c:362`); an operation appended to `HCD_OPS` after `Release`, `SetIrq(Hc, On)` (`winusbnt.h:274`), sets `UseIrq` and the controller's enables: UHCI `USBINTR` `000Fh` or 0 (`hcuhci.c:823-832`), OHCI `MasterInterruptEnable`, `WritebackDoneHead` and `UnrecoverableError` through `HcInterruptEnable`, or `MasterInterruptEnable` through `HcInterruptDisable` (`hcohci.c:928-941`), EHCI `USBINTR` USBINT, USBERRINT and Host System Error, or 0 (`hcehci.c:1301-1310`), xHCI `IMAN` 3 or 1 and `USBCMD.INTE` (`hcxhci.c:1612-1623`). Its host, `src/nt/src/ntirq.c`, calls it inside `KeSynchronizeExecution` once `IoConnectInterrupt` has succeeded, and off again when a watchdog finds the status pending three times with no handler run (routing) or more than 200,000 claimed interrupts a second (a storm); its comment gives the reason: "no line is ever left asserted with no handler on it, which would stop the machine" (`ntirq.c:9-11`). Here, with `RdcUsbUseInterrupts` 1, each `Start` sets its enables itself (`src/uhci/hcuhci.c:243, 316-319`, `src/ohci/hcohci.c:341`, `src/ehci/hcehci.c:963`, `src/xhci-interim/hcxhci.c:757`), so whether a cause can reach the line before the host's handler exists depends on each host's order; record 0049 designs the move to polling (`ToPolled`, inside `OsInterruptSync`, section 5.2) and states "Moving a controller back to interrupts is not asked and not designed". The candidate is that opposite move, designed as a record of its own on record 0049's terms. What is not to be taken as it stands: `SetIrq`'s table position (`HCD_OPS` here appends `Halt`, `Retained`, `Suspend` and `Resume` after `Release`, `src/include/usbnt.h:316-332`); xHCI's write of `IMAN` 1 when switching off, which acknowledges a pending `IP` that record 0049 leaves for the poll; and F2. It bears on the first release where a host runs a core with interrupts; `RdcUsbUseInterrupts` defaults to 0 in all four cores.
2. **UHCI's PIRQ enable written at every start (F2; not to be taken).** `hcuhci.c:229-232` writes `LEGSUP` `2000h` whether or not interrupts are used (`candidate/usbnt/hcuhci.c:229-232` and `src/uhci/hcuhci.c:316-319` write it only with interrupts). Record 0049, section 5.1, writes `8F00h` for a polled controller: a fatal cause, which `USBINTR` cannot mask (UHCI 1.1, section 2.1.3), would otherwise reach a line with no handler.
3. **EHCI bulk and interrupt queueing (F5; a feature).** Bulk and interrupt pipes keep their qTDs as a ring behind an inactive dummy qTD, the old dummy activated last so that the controller takes the transfer without being stopped, the alternate next pointers of an IN transfer's qTDs going to the new dummy; several transfers per pipe, ended in order, a halt ending those behind it; `Hc->QueueOk` set (`hcehci.c:85-87, 432, 996-1134, 1150-1152, 1224-1227, 1329-1331, 1350-1352`; `candidate/usbnt/hcehci.c:82-84, 429, 986-1011, 1024-1026, 1095-1098, 1183-1186, 1201-1204`; here `src/ehci/hcehci.c:1089, 2005-2031`, one transfer per pipe by the rule of `src/common/usbxfer.c:349`). WINUSB 1.4-pre's status file reads EHCI writes 51 to 75 MB/s and reads 86 to 95 MB/s in QEMU, with interrupts and queueing together (`src/nt/RELEASE-1.4-STATUS.md`, "Interrupts vs polling"; an emulator reading of WINUSB's, not of this repository). It touches the code record 0045 changes for zero-length packets (one more qTD, a third interrupt qTD; branch `wt/zlp`) and the cancel and doorbell paths of records 0016, 0036 and 0038, so it comes after them, written here; not for the first release.

The EHCI interrupt's claim changed too (F3): WINUSB 1.4-pre claims only a cause enabled in `USBINTR` (`hcehci.c:1292-1297`; `candidate/usbnt/hcehci.c:1162` claimed Port Change, Frame List Rollover and Interrupt on Async Advance). Record 0012 already made that fix here (`src/ehci/hcehci.c:2298-2309`), and acknowledges only the enabled causes, where WINUSB 1.4-pre still acknowledges Port Change and Frame List Rollover when it claims (1297). Nothing to take. `hcxhci.c` changes only by F1 and its include, `dmapool.c` only by its include.

**WINUSB's `src/core` against WINUSB 1.2, for records 0043, 0020 and 0046.** Every line those records take is unchanged (F4): `uhci.c` is the same text (0 lines differ), so `ubios_save`, `ubios_restore`, `uhci_start`'s global reset and `uhci_stop` (407-532) and `uhci_early` (650-659) keep their lines; `ohci.c` differs only by two lines setting a port-change flag at Root Hub Status Change (255, 272; W3), so `obios_*`, `ohci_handoff`, `ohci_early` and `ohci_stop` move by two lines (438-517 to 440-519, 565-587 to 567-589) with their text the same; in `ehci.c`, `legacy_handoff` and `legacy_release` (481-527 to 565-611) and `ehci_stop`'s reset before the release (585-588 to 671-674) are the same, the rest of `ehci_stop` differing only in how it frees its pipes; in `xhci.c`, `bios_handoff` (903-926 to 1174-1197, the mask `C011h` at 921 to 1192) and `bios_release` and `xhci_stop` (1030-1062 to 1302-1334) are the same; in `usb.c`, `usb_skip`, `find_pci` and `usb_quirks` (92-136 to 93-137), `usb_start_all` (280-317 to 285-322), `usb_hotunplug_hc` (333-351 to 338-356) and `usb_shutdown` (887-904 to 933-950) are the same. Records 0043 and 0020 keep their citations of WINUSB 1.2. Record 0046 takes nothing from WINUSB; WINUSB's `qh_setup`, which writes the transaction translator fields, is unchanged (112-130, W7).

What WINUSB 1.4-pre's `src/core` adds is WINUSB's own and bears on rdc-usb-dos, whose base it is, more than on this repository: the queueing of EHCI and xHCI transfers, the interrupt threshold of 1 microframe and moderation of 40 microseconds (the interim cores here already use both), page lists, a root-port scan every 16 ms unless a port changed (W3); an xHCI ring that never crosses 64 KB, which does not apply to the interim core's 4,096-byte segments from the sub-pool (W1); a command refused on a lost controller, which the interim core already does (W2); shared PCI lines used and a line given up after 1,000 unclaimed interrupts within 250 ms (W4, beside record 0049's harness guard of 1,000 in a row); the DOS core keeping its controllers, polled, until the Windows 3.x VxD takes them over, then freed without touching them (W5, a hand-over with no hand-back, beside record 0043's section 4.2). WINUSB's EHCI interrupt still claims Frame List Rollover and Port Change whatever `USBINTR` enables (`ehci.c:361-370`, 1.2 295-303; W6), the defect record 0012 removed from the WINUSB 1.4-based core.

## How to check the counts

From `external/`, at the commits above, with Git Bash and Python 3:

```
grep -c '#include' WINUSB/src/core/uhci.c WINUSB/src/core/ohci.c WINUSB/src/core/ehci.c
grep -o '\b\(inb\|inw\|inl\|outb\|outw\|outl\)(' WINUSB/src/core/uhci.c | wc -l
grep -o '\bpci_[a-z0-9_]*(' WINUSB/src/core/ehci.c | wc -l
grep -o '\bOs[A-Z][A-Za-z0-9]*' USBNT/src/hcuhci.c USBNT/src/hcohci.c USBNT/src/hcehci.c | sort | uniq -c
grep -o '\b\(Ke\|Mm\|Io\|Ex\|Rtl\|Hal\|Zw\)[A-Z][A-Za-z]*(' USBNT/src/hcehci.c | wc -l
git -C WINUSB diff --stat 5f7f54b 931b07f -- src/core/uhci.c src/core/ohci.c src/core/ehci.c
git -C USBNT diff --stat f99b1a7 bf571d2 -- src/hcuhci.c src/hcohci.c src/hcehci.c
```

The shared-line, identifier and literal figures come from a comparison that strips C comments and string literals, then compares the sets of lines (white space removed, longer than 20 characters), of identifiers (case and underscores folded) and of numeric literals above 16. The script is not tracked; the method is stated so it can be repeated.
