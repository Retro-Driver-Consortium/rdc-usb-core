# Release notes

This repository is the operating-system-independent core that the USB host drivers of rdc-usb-windows and rdc-usb-dos are built from (the DOS release is release 2); what a user of those drivers sees is described in those repositories' release notes. This file says what this release of the core is, what it brings, what it does not yet do, and what is left for release 2.

The maintainers approved its wording (maintainers: "Approved as it stands."). Its form follows rdc-usb-windows' release notes. What was read on which system belongs in `docs/testing/`, not here.

The maintainers also approved the edits made since to this file's wording, and allowed corrections of fact without asking again.

## This release

The version of the contract, 0.47 in this tree, and the commit of this repository from which each package was built; each embedding records the commit it expects. Filled in at the cut.

Release 1 ships rdc-usb-core, rdc-usb-windows and rdc-usb-function-drivers for Windows 98 SE, Me, 2000, XP, Server 2003, Vista, 7, 8, 8.1 and 10, including the 32-bit editions and every x64 target supported by the kit. Windows 95 retail and OSR2, Windows NT 3.1, 3.50, 3.51 and 4.0, Windows 98 first edition, and rdc-winwdm support move to release 2. Existing work is kept.

## What this is

The parts of a USB host stack that do not depend on an operating system: the logic of each host controller type (UHCI, OHCI, EHCI and xHCI), the USB4 and Thunderbolt connection manager, and the code they share. A core asks its host for memory, locks, timers, PCI configuration, interrupts and logging through one narrow set of services, so the same code builds into a DOS program, a VxD, an NT driver and a WDM driver, and is tested on a build host with no controller at all. RDCUQUAL, the DOS program that checks a machine's USB controller, is the one part that is not independent of an operating system. The drivers, their installers and their tools are in the repositories that embed the core.

## The hosts

The core is built into the USB drivers of rdc-usb-windows and of rdc-usb-dos, whose release is release 2. Its base types are also used by the class cores of rdc-usb-function-drivers. What each host runs on, and what its user sees, is in that host's release notes.

## What's new

This list covers release 1 as a whole, the versions of it before this one included. What release 1 brings:

- **One contract for the hosts.** One set of services a core asks its host for and one set of calls a host makes into a core, with the base types, the meanings of streams, and the xHCI and connection-manager parts beside it. It is at version 0.47, marked unstable and written for this project's own drivers.
- **The shared layer.** From WINUSB 1.4: transfers, the controller operations, the completion queue, and the work and deferred execution model, with enumeration, hubs and their descriptors, topology, fault tolerance and recovery, and logging. A work entry can return "more to do" with a time to be called again, so a host with no thread, as on DOS or in a VxD, can run a controller a step at a time.
- **UHCI, OHCI and EHCI.** WINUSB 1.4's three controller cores, adapted behind the contract: start, stop, halt and removal; control, bulk, interrupt and isochronous transfers, with cancel; the firmware hand-back and the EHCI chip quirks; suspend and resume of a UHCI, OHCI or EHCI controller with its devices kept; zero-length packets; one static periodic tree of 32 places for all three; periodic bandwidth that refuses a pipe which does not fit; a transaction-translator budget kept per hub, with multiple-TT hubs as an opt-in setting that keeps a budget per port; Clear TT Buffer; the OHCI done queue; and the EHCI control data stage in as many qTDs as it needs.
- **xHCI.** xHCI98's engine, adapted in place and behind its adapter: start, stop and recovery; the command time-out as a setting, 5,000 ms unless the host says otherwise; a start that zeroes the stale high halves of the 64-bit base registers a firmware may leave; a controller that reports a short packet as a success with bytes left read as a short packet; an endpoint's doorbell rung again behind a completion, for a controller that looks at the next queued transfer only then; a controller that asks for up to 1,023 scratchpad buffers; Supported Protocol port ranges split across several capabilities, as on AMD Matisse, accepted, and paired where their layout allows; the register values the core read kept as evidence when its initialization of the controller refuses a start, but not when a start is refused before that initialization begins, as for a register window too short, a scratchpad count that cannot be read or memory the host does not supply; and, on a host that grants it, Bus Master Enable set by the core, when it reads clear, at the start and again at resume.
- **xHCI isochronous transfers.** RdcUsbXhciExtendedTbc enables Extended TBC for isochronous endpoints above four bursts on controllers that report it. Default 0.
- **USB4 and Thunderbolt.** xHCI98's connection manager (its tiers A and P) with its part of the contract and an adapter, and PCI hot plug done by the driver.
- **Interrupts or polling.** The host chooses between them. The UHCI, OHCI and EHCI cores watch a controller whose interrupts are on: when they arrive in a storm, or when a cause stays pending and none arrives, the core moves the controller to polling itself and tells the host. At a stop, and when a host moves a controller to polling, the core masks the controller's interrupt and checks that the mask took. A host that allows it may also have the core set the PCI Interrupt Disable bit as a second mask. A register-free stop of a sleeping UHCI or OHCI controller leaves its mask unproven. For a controller still present, the final delivery NONE returns RDCU_E_FAILED without accessing hardware, so the host reports the unproven mask before disconnecting. xHCI98's engine has a watcher of its own, which the host opens for a line in the automatic mode it chooses. The xHCI core on the contract path opens no watcher while a line or a message delivers its events, so a host that delivers its events that way gets no automatic fallback: it must choose polling at the start, or move the controller to polling itself if delivery stops.
- **The log.** A text ring for the UHCI, OHCI, EHCI and shared code, xHCI98's notes ring for xHCI, and one export image with a section for each controller's identity, counters and a clear.
- **RDCUQUAL.** xHCI98's controller checker, carried as a DOS program with its own build, that reports what a machine's USB controller can do.
- **The VxD helpers.** The executor on a work stack, the period and deadlines, the allocator, the clock, PCI configuration by mechanism 1, the register windows, the log and the VMM and VTD wrappers that the VxD hosts share.

## Known limitations

These are the core's own limits as it ships. What has not been seen working in a running system is in `docs/testing/untested-release-1.md`; this file carries no testing status of its own.

- **The contract is early.** Version 0.x for this project's own drivers only; a minor version may change it.
- **Isochronous queues.** RdcUsbIsoQueueMs requests a queue duration per isochronous pipe. Default 0 keeps each controller's usual queue. On xHCI, a pipe served every 125 us can queue up to 1,024 packets (128 ms), and any other pipe up to 512. High-speed EHCI pipes can reserve up to 2,048 packets and report the deep flag for requests up to 256 KiB. EHCI split pipes and high-speed feedback IN keep 128 packets.
- **Some transfers are refused on the contract path for now.** A transfer that names a bulk stream or a control pipe other than a device's default pipe is answered "not supplied"; an interface numbered 32 or above cannot have an alternate setting selected.
- **UHCI control data stage.** A contract client can submit at most 256 data packets per UHCI control transfer (design record 0055, question 453). The default pipe's `MaxControl` is 256 times its maximum packet size, capped by UHCI's `MaxTransfer` of 4,096 bytes. That gives 4,096 bytes at full speed with 64-byte packets and 2,048 bytes at low speed with 8-byte packets. The contract refuses longer asynchronous data stages with `RDCU_E_PARAM` and logs the request length and limit. Enumeration reads the full configuration descriptor using successive batches of TDs within one request (design record 0089). Release 1's Windows drivers leave UHCI controllers to their existing drivers, so release 1 Windows users do not encounter this limit. A later release will remove the client packet limit.
- **The xHCI core on the contract path has no interrupt watchdog yet.** Its adapter opens a poller only for a controller the host starts in polling: under a line or a message nothing watches for lost interrupts, and a host must move the controller to polling itself when delivery stops. The UHCI, OHCI and EHCI cores watch their own.
- **Two known issues in the controller cores are open.** An EHCI controller can take a late answer to an unlink that timed out as the answer to a later one, and a poll can, in narrow cases, read or acknowledge a fatal error a step late; both are in `docs/issues/`.
- **The connection manager's first form is polled.** It has no upcall service, does not call tier P, and no driver of this release runs it: only the DOS driver does, which is release 2.
- **PCI hot plug is built but no host uses it yet.**
- **The log's per-host doors are built.** The core gives the ring, the export and each controller's section, and the door a user's tool reads them through is each host's: the Windows one is in this release and the DOS one ships in release 2.
- **An isochronous success with bytes left is not read as a short packet.** It waits for the remaining event, a later group's sweep, or the client's cancel; the new reading covers bulk, interrupt and control transfers.
- **An isochronous pipe's capacity in this release is a conservative figure from its descriptors.** A ring of the host's own size is not in this release.
- **After a D3 sleep the resume writes the SB600 and SB700 configuration bytes again.** It reads each once and writes it at most once.
- **RDCUQUAL keeps the limits its own documents state.** It needs real-mode DOS with no EMM386 or other V86 monitor, and a PS/2 keyboard; the bare and quick runs cannot qualify a controller; the interrupt proof is the PIC path only; the OHCI interrupt check is a warning only; two of its checks use an xHCI controller's USB 2.0 ports only; the routing it reads is the $PIR table only; and --set-intel-ports leaves the port routing changed. The full list is in `docs/issues/rdcuqual-stated-limits.md`.

## Untested parts

The parts of the core not seen working in a running system when the release was made are listed in `docs/testing/untested-release-1.md`; the release notes carry no testing status of their own.

## Release 2

USB-disk boot on Windows 98 first edition and the USB-boot controller handoff on Windows 98 SE and Me are release 2.

In release 2 a contract client can submit a UHCI control transfer with a data stage of up to 4,096 bytes, UHCI's `MaxTransfer`, at every maximum packet size of the default pipe (design record 0055, section 11): the default pipe's `MaxControl` is 4,096 bytes, and each such transfer is one chain of transfer descriptors sized for it, the setup stage, one descriptor a packet and the status stage. Enumeration then reads a configuration descriptor of more than 512 packets (above 4,096 bytes at 8-byte packets) in successive batches of descriptors within one request (design record 0089).

The roadmap records these for release 2, after this one: the rest of the improvement candidates after parity, that is WINUSB 1.4's rings of four segments and up to 32 streams with a pipe each, and WINUSB's isochronous scheduling of streams across transfers. Two other candidates, a success with bytes left read as a short packet and the doorbell rung again behind a completion, were taken into this release. The VxD helpers' use by rdc-usb-dos's `RDCUENH.386` and the sleep service's timing are release 2 too. On a 386 or 486, which has no time-stamp counter, a wait or a stall can end early by up to a timer period.

## Licensing

The files of this repository are under the Mozilla Public License 2.0 (`LICENSE`). Code that arrived from xHCI98, WINUSB and WINUSB 1.4 is recorded, with the licence each source states and with what arrived from where, in `docs/legal-provenance.md`.
