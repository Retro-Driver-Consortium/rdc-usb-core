# Architecture

How the code is divided, what each part owns, and the interfaces between the parts. This page is the map: each folder's README and each design record in [design/](design/README.md) carry the detail, and the sections below say where. How everything is built and checked is [build-and-test.md](build-and-test.md); what was read in a test is [testing/](testing/README.md), and no testing status is here.

## What the repository is

The operating-system-independent part of a USB host stack: the UHCI, OHCI, EHCI and xHCI controller cores, the USB4 and Thunderbolt connection manager, and the code they share (`README.md`). It calls its host through one narrow set of services, so the same body of code builds into a DOS program, a VxD, an NT driver or a WDM driver, and runs on a build host with no controller at all.

rdc-usb-windows embeds it and supplies the operating-system side, its host controller drivers, installers and tools. rdc-usb-dos embeds it in its monolithic drivers. rdc-usb-function-drivers holds the device class cores, which are written against the shared layer's headers; a host registers the class cores it links in the shared layer's class table before its first controller starts (`src/common/usbclass.c`). The two drivers take this repository as a sibling checkout at a commit they record (`docs/build-and-test.md`, "Embedding").

The code begins from three projects, named in `README.md`: xHCI98 (the xHCI core and the connection manager), WINUSB 1.4 (the UHCI, OHCI and EHCI cores and the shared layer), and WINUSB (parts of the VxD helpers). Which file comes from which, and under what licence, is [legal-provenance.md](legal-provenance.md); the arrival of xHCI98's files has its own page, [xhci98-arrival.md](xhci98-arrival.md). The comparisons that chose each base are records 0002 to 0005.

## The rule that defines `src/`

Nothing under `src/` includes an operating system's header or calls an operating system directly. Memory, locks, timers, PCI configuration access, interrupts and logging are asked for through the services declared in `src/include`. A controller folder does not reach into another controller's folder; what two controllers share goes to `src/common`. New logic comes with a host test in `tests/` (`AGENTS.md`, "The rule that defines this repository").

The rule is held by the build, not by review alone: `scripts/check-rules.py` reads every `.c` and `.h` file under `src/` as C tokens and refuses an unlisted system include, a name on its operating-system list, and a function of one controller folder named in another; the build's folders' step refuses a file under `src/` that no later build step builds (`docs/build-and-test.md`, "The checks").

Two folders are outside the rule because they are not independent of an operating system: `hostlib/vxd` and `rdcuqual/` (below). `AGENTS.md` records both exceptions.

## The contract, `src/include`

The interface between every core and the host that embeds it. `src/include/README.md` lists each header and each change made to it; the design records carry the reasoning.

| Header | What it states |
|---|---|
| `rdcuhost.h` | The host contract, version 0.41 and marked unstable: the types that cross the boundary, the services a core asks of its host (prefixed `RdcuSvc`, defined by the host and bound at link time), and the entries a host calls into a core (prefixed `Rdcu`). It also names the contexts an entry may be called in (any, interrupt, deferred, work and, since 0.18, request) and the lock order (the serial hold, the controller lock, the poll or staging lock, the timer lock innermost). Record 0006 is the contract's design; record 0056 moves every core onto it. |
| `rdcutypes.h` | The base types the cores and the class cores use, with no operating system header; it yields to a kit's `ntdef.h` where a host includes one (record 0026). |
| `rdcustream.h` | What bulk streams mean to a host: the declarations, the answers, the refusal reasons and the guarantees of cancel, reset and a stream's identity. It carries no request code and no handle; a host maps its own (record 0027). |
| `rdcutbt.h` | The USB4 and Thunderbolt connection manager's part, and the separate handle of PCI Express hot plug done by the driver (records 0051, 0059 and 0064). |
| `rdcuxhc.h` | The xHCI part, included after `rdcuhost.h` by a host that runs the xHCI core through its adapter: the handles' records, the exact statuses of isochronous packets, and the three lists of what a host with xHCI features beyond the contract reaches (record 0065), plus the optional port-switch binding (record 0107). |
| `rdcucore.h` | Private to the front and the cores: the form of a core's table, `RDCU_CORE`, and the head each handle begins with. A host names a table and does not read it (record 0057). |
| `usbhsvc.h` | Private to the cores: the names the cores call their host by, mapped to the contract's services, its one form since record 0056, step 11 (the seam half went with the interim seam). |
| `usbnt.h` | The shared layer's declarations, on the contract alone. `usbos.h`, WINUSB 1.4's host services (`Os*`), went with the interim seam at record 0056, step 11, so one host interface remains. |

Since contract version 0.10 a host does not link one core's entry names directly. One image may link several cores: the image defines `RdcuCoreList`, the tables of the cores it links; `RdcuCtlCreate`, given the controller's PCI identity, picks the core by its class; and every entry given a controller, a device or a pipe is defined once, by the front in `src/common/rdcufront.c`, which calls the member of the making core's table. A core's table states the contract version it was built for, and the front takes a table of another version as no table. So adding a core to an image is a table in its list, and changing the contract is a version number every host and core states.

## `src/common`, the shared layer

Everything two controllers share lives here, and every controller core is written against it. `src/common/README.md` holds the detail.

The WINUSB 1.4 layer, in both builds:

| Unit | Owns |
|---|---|
| `usbxfer.c` | The transfer engine: submit, cancel, the done list and the completion pass, the poll, the query for retained transfers, and the drain a stop waits out. |
| `usbenum.c` | Enumeration and topology: device states, descriptors, a hub's ports, the device slots and the worker's pass. |
| `usbhub.c` | The hub class: attach and detach, the status pipe, Clear TT Buffer, and the selection of a high-speed hub's multiple-TT setting. The hub is the class table's first entry. |
| `usbdisc.c` (gone) | Gone at record 0056, step 11, with the interim seam: its scan, class rules and lifecycle entries are no host's of the contract, and the hosts' own discovery replaces it. |
| `usbclass.c` | The class table: which class core an interface goes to, the clients offered every device, and the register call an embedder makes for each of its class cores (record 0054). |
| `usbsched.c` | The periodic schedule every interrupt endpoint hangs under: its period from `bInterval`, the static tree of 63 heads with 32 leaves, the bus-time budget and the placement against a transaction translator (records 0021 and 0022). |
| `dmapool.c`, `usbutil.c` | The DMA pool and its blocks; memory, byte order, formatting and the log text. |

The contract front and layers, and the kept-transfer, isochronous and log helpers:

| Unit | Owns |
|---|---|
| `rdcufront.c` | The front: the one definition of every entry given a handle, and the choice of the core at `RdcuCtlCreate` (record 0057). |
| `rdcuctl.c` | The shared layer's part of the controller entries: the state's creation and destruction, the start's checks and settings, the deferred run and work entry, the stop's order, the close and release, the notices of the marks that keep or remove a controller, and the one status mapping. |
| `rdcudev.c` | The device layer's entries: a client's submit and cancel over the transfer engine, a pipe's open, close and reset, a select's reservations, a device's reset cycle, its information and its default pipe, and the presentation upcalls. |
| `rdcukept.c` | The transfers a core holds in place of their callbacks, and the two notices that tell the host (record 0038). |
| `rdcuiso.c`, `usbiso.c` | The isochronous slice: the frame axis's rules and a transfer's placement (pure), and each controller's axis under the lock (record 0063). |
| `usblogx.c`, `usblogw.c` | The log's text ring and its export, with the controllers' sections read through each core's part of the export (records 0037 and 0060). |

The units build in one form, the contract's: every conditional on `RDCU_ON_CONTRACT` under `src/` was resolved as defined at record 0056, step 11, the contract build's branch kept.

## The controller cores

### UHCI, OHCI and EHCI

`src/uhci`, `src/ohci` and `src/ehci` each hold one file, WINUSB 1.4's `hcuhci.c`, `hcohci.c` and `hcehci.c`, which arrived whole. Each change made after the arrival is a region of `docs/provenance/permitted-src.json` with its record; `docs/provenance/ARRIVAL-nt-source.tsv` holds the arrival. Each core owns its controller's registers and schedule: the frame list and the schedule's own structures, the interrupt handler and the poll's answer to a controller that reads all ones, the start's take-over from the firmware and the hand-back, and the stop and release that keep memory the controller may still reach. The periodic tree the interrupt endpoints hang under is `usbsched.c`'s, shared with the other two. Each core defines its controller's operations table for the shared layer, and in its contract build its `RdcuCore*` table for the front; the folder's README says what is particular to it.

### xHCI

`src/xhci` holds xHCI98's engine, moved out of the unadapted candidate and adapted in place behind the contract (records 0048 and 0051; [xhci98-arrival.md](xhci98-arrival.md)). Its areas are the rings and contexts, commands and events, ports, transfers and streams, capabilities and controller quirks, enumeration and topology, hubs, the log and counters, the snapshot, and the logical timers and poller (records 0034, 0047, 0058). Written here rather than arrived are `xhci_types.h`, the types beyond `rdcutypes.h`; `xhci_pages.c` with its header, a page list converted to the engine's scatter/gather list; `xhci_logx.c`, the core's part of the log's export (record 0060); and the adapter below. `xhci_core.h` holds `XHCI_CORE`, the controller's own state, allocated apart from the host's structures (record 0050).

## The xHCI adapter and the units from the bus driver

`src/xhci/xhci_adapt.c` is the engine's adapter to the host contract (record 0061): the table `RdcuCoreXhci` and every entry given a controller, a pipe or a device, over the engine's own functions. `xhci_adapt_dev.c` holds the adapter's device layer, including the presentation upcalls and the presence word (record 0061, step 5); `xhci_adapt_off.c` holds the features the adapter answered before record 0065 moved them, and is linked by a host of the contract that does not supply them. The adapter is linked by a host of the contract; rdc-usb-windows's bus driver as it stands does not link it (`src/xhci/README.md`). The latest change to it is record 0068: the deferred entry re-arms the interrupter only when the host's own check agrees, and the resume's terminal takes the host's mode 4 loss.

The interface between the engine and its host is one direction only: the engine asks its host through xHCI98's call-outs, the adapter answers them over the contract's services, and no engine file names a host's function. The names the core still asks outside the contract are listed in `scripts/rules/xhci-host-names.txt`; the contract's part for them is `rdcuxhc.h` (record 0065).

Beside the engine sit the units moved out of rdc-usb-windows's bus driver. The split of that driver (rdc-usb-windows's roadmap task 2.11) took controller logic out of xHCI98's `hcd_*.c` files and put it here, next to the xHCI code: strict mode, the retry's entries, the controller quirks, the device layer's call-outs, the reset transition and its reason record, staging, the transfer path's pipe engine, the transfer layer's records and the controller's state. The host's halves stay in rdc-usb-windows's `src/wdm/rdcu_hcd_*.c`. `scripts/arrival/hcd-ranges.json` places every line of every source file the move touches once, here or with the host, with each edit a moved file makes and its reason; the moved units keep their names (`HcdStrict*`, `HCD_XFER`) and take `XHCI_CORE` in place of the bus driver's `HCD_CONTROLLER`. No unit moved is part of the contract: the host reaches it through the core's own headers, and the adapter and the contract sit above both.

## `src/usb4`, the connection manager

The USB4 and Thunderbolt connection manager, in four parts (record 0051, `src/usb4/README.md`):

- Tiers A and P of xHCI98's connection manager, its protocol core and the PCI side of its tunnels, with `net_frame.c` and `net_frame.h` from xHCI98's `src/net`: 30 files of its `src/cm`, flat, their content unchanged by the move (record 0051, step 2).
- `rdcutbt.c`, the connection manager's adapter: it fills tier A's host interface and configuration structure from the contract's services and defines the entries of `rdcutbt.h`, the start, suspend, resume and stop as passes of one resumable work entry, the liveness monitor, the recovery of a lost host interface, and the tunnel changes handed out one by one (record 0051, step 6). `rdcutbv.c` builds the view a host reads, `RdcuTbtView`, from tier A's state and the status record (record 0064).
- `cm_status.c` with its headers, xHCI98's status record and its builder (record 0064); `cm_oscs.c`, the SMBIOS half of the ASM4242 handover's known-board route (record 0064, section 4).
- `tbt_pcihp.c`, PCI Express hot plug done by the driver over the caller's configuration accessors, and `rdcupcihp.c`, its part of the contract (record 0059). The harness hosts that part in its hot plug configurations (`tests/harness/README.md`).

The interface is the same shape as the xHCI adapter's: the tiers are xHCI98's code, written against a host interface of its own; the adapter is the only file that knows the contract, and a host that runs the connection manager includes `rdcutbt.h`. The tiers' files are held to xHCI98 by their manifest rows and permitted adaptations; a file the move writes new is listed in its plan.

## Outside `src/`

- `hostlib/vxd`: the VxD helpers every VxD host of the RDC repositories shares (design record 0035). A host gives one `RDCV_HOST` table, calls the prepare and arm at the messages its record names, and implements the core's services on the helpers' functions. It sits outside `src/` because it calls the Virtual Machine Manager and uses the processor directly; no core includes or calls it, and nothing here includes a header of `src/`. Each host compiles the files from its pinned checkout of this repository, and this repository's build compiles them as a check (`scripts/build-vxdh.ps1`), with the helpers' host tests in `tests/host`.
- `rdcuqual`: RDCUQUAL, a DOS program that checks a machine's USB host controllers before a driver is installed, carried from xHCI98's XHCIQUAL (design record 0028). It is the one part of this repository that is not independent of an operating system, which is why it sits outside `src/`; it keeps its own toolchain, Open Watcom 2, and its own build. It reads the routing quirk's three files from `src/xhci` rather than copying them. `rdcuqual/README.md` and `rdcuqual/hardware-testing.md` hold the detail.

## The tests

- `tests/host`: the host tests of the shared layer and the cores, console programs for the build host. They build the real unit, or include its source with the controller's register and configuration access redirected to a model, over a fake host, `fakehost.c`. The suites on `fakeseam.c` went with the interim seam at record 0056, step 11; their uncovered cases are release 2's task 2.3-2. `tests/host/README.md` lists each suite, what it holds and the altered copies its record cites; `scripts/test-usb.ps1` builds and runs them with MSVC 6.0 and Open Watcom 2, and the suites that need GCC, POSIX threads or the sanitizers run under WSL.
- `tests/compile`: compile-only checks of the contract and of the one form of the cores' host names: a dummy host that defines every service and calls every entry, the headers beside a kit's `ntddk.h`, a core's table with and without the members a core may leave `RDCU_NULL`, and the image's core list. `tests/compile/build-contract.ps1` builds them with the four toolchains; `scripts/build-usb.ps1`'s third link builds the xHCI core with the adapter and the image's `RdcuCoreList`, and no unresolved name but a contract service may remain.
- `tests/xhci98`: xHCI98's host suites of the xHCI engine and of the connection manager's tiers A and P, arrived with the code and run by `run-host-tests.cmd` and by `scripts/test-usb.ps1` (`tests/xhci98/README.md`).
- `tests/harness`: WINUSB 1.4's bare-metal test kernel, reduced to the USB controllers, built against `src/` and run in QEMU. It builds the contract images alone (the seam images went with the seam at record 0056, step 11), and drives the real UHCI, OHCI and EHCI files against QEMU's controllers; a test class written here reads and logs, and answers for no class (`tests/harness/README.md`).
- `tests/vxdwait`: the test VxD that reads the VxD helpers' waits and stalls, run in QEMU guests, and the verdict of its readings (design record 0035, section 13).
- `tests/test-checks.ps1`: the build's own self-test. It plants a text fault, three rule faults, a source file with no build step, a host test that fails on purpose and a stale arrival manifest row in scratch copies, and sees the build stop at its own step.

## The build and the toolchains

One command runs everything the build host can run: `scripts/build.ps1`. It runs the checks' self-tests, the text check, the rule check, the folders' step, the host tests, the per-unit compiles and the links, the contract's compile-only checks, the identifier lengths, RDCUQUAL's build, the VxD helpers' compile check, the arrival hash check and the VxD waits' test images, each in a process of its own, stopping at the first failure (`docs/build-and-test.md`).

The cores build as 32-bit flat x86 code and as native amd64 code with four toolchains: MSVC 6.0 with the Windows 2000 DDK, MSVC 6.0 with the NT 4.0 DDK, WDK 7.1 for amd64, and Open Watcom 2 at its pinned snapshot. Open Watcom 2 is also the compiler of the DOS and VxD hosts, and NASM assembles the VxD helpers' assembly. The host tests are console programs built with MSVC 6.0 and Open Watcom 2. No toolchain is tracked: each is named by an environment variable or found linked under `tools/`, and `scripts/check-kits.ps1` holds every script that reads one to a fallback (`docs/build-and-test.md`, "The toolchains").

`scripts/build-usb.ps1` compiles each file under `src/` alone with each toolchain and links every object once with no entry and no library, so that the image's only unresolved names are the contract's services and `RdcuCoreList`. It makes two further links: the check of the form of the cores' host names, and the xHCI core on the contract with its adapter and the image's core list. `scripts/README.md` says what every other script does.

## Shared lists

Branches edit roadmap entries, README status lines, arrival manifests and JSON policy lists directly (record 0085).

## Provenance and the arrival checks

The manifests record source snapshots, paths, SHA-256 values and Git blob IDs. The range maps preserve line coordinates and adaptations. The build checks the working-file SHA-256 and Git blob ID in each live manifest with `scripts/refresh-arrival-sha.ps1 -Check`. See [legal provenance](legal-provenance.md).

## Where to read next

- The contract and each change to it: `src/include/README.md`, records 0006, 0038, 0039, 0056, 0057, 0061, 0063 and 0065.
- The shared layer and a core: `src/common/README.md` and the README of the controller's folder; for xHCI, records 0048, 0050, 0058 and 0061.
- The connection manager: `src/usb4/README.md`; records 0004, 0051, 0059 and 0064.
- The VxD helpers and RDCUQUAL: `hostlib/README.md`, `hostlib/vxd/README.md`, `rdcuqual/README.md`; records 0035 and 0028.
- The tests, the build and the checks: `tests/README.md`, `scripts/README.md`, `docs/build-and-test.md`.
- The plan and the decisions behind it: [roadmap.md](roadmap.md), `AGENTS.md`, and the comparisons in records 0002 to 0005.
