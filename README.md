# rdc-usb-core
USB UHCI, OHCI, EHCI, xHCI and TB/USB4 core library primarily for rdc-usb-windows but can be adopted by other platforms.

This repository takes elements from:

* https://github.com/yeokm1/xhci98/
* https://github.com/ages2001/WINUSB/
* https://github.com/ages2001/USBNT/

## Windows release scope

Release 1 ships rdc-usb-core, rdc-usb-windows and rdc-usb-function-drivers for Windows 98 SE, Me, 2000, XP, Server 2003, Vista, 7, 8, 8.1 and 10, including the 32-bit editions and every x64 target supported by the kit. Windows 95 retail and OSR2, Windows NT 3.1, 3.50, 3.51 and 4.0, Windows 98 first edition, and rdc-winwdm support move to release 2. Existing work is kept.

## Status

The host contract at 0.37 in `src/include`, with the UHCI, OHCI and EHCI cores and the shared foundation written against it in `src/uhci`, `src/ohci`, `src/ehci` and `src/common`; the xHCI core in `src/xhci`, with its adapter to the contract, `src/xhci/xhci_adapt.c`; the Thunderbolt and USB4 connection manager in `src/usb4`, with its adapter to the contract, its view and the PCI hot plug; the isochronous slice in the contract, the shared layer and the UHCI, OHCI, EHCI and xHCI cores; and the log's export and controller sections in `src/common` and `src/xhci`. The design records in `docs/design/` give the detail.

Code arrives core by core, in any order: each core takes its base when its comparison in `docs/design/` is agreed (maintainers: "Any order, core by core").

## What this repository holds

The parts of a USB host stack that do not depend on an operating system: the logic of each host controller type, and the code every controller shares. It calls its host through one narrow set of services (memory, locks, timers, PCI configuration, interrupts) declared in `src/include`, so the same code can be built into a DOS program, a VxD, an NT driver or a WDM driver, and can be tested on a build host with no controller at all.

The drivers themselves, their installers and tools are in rdc-usb-windows, which embeds this repository; the one tool here is RDCUQUAL (the layout below).

## Layout

| Folder | Holds |
|---|---|
| `src/include` | The contract with the host side: the services a core asks for and the calls made into it |
| `src/common` | Code shared by every controller: enumeration, hubs, descriptors, topology, fault tolerance and recovery, logging |
| `src/uhci` | UHCI controller core |
| `src/ohci` | OHCI controller core |
| `src/ehci` | EHCI controller core |
| `src/xhci` | xHCI controller core, with its adapter to the host contract |
| `src/usb4` | USB4 and Thunderbolt connection manager core, with its adapter to the host contract and the PCI hot plug |
| `tests` | Tests that run on the build host, the xHCI host suites (`tests/xhci98`) and the bare-metal harness in QEMU (`tests/harness`) among them |
| `rdcuqual` | RDCUQUAL, a DOS program that checks a machine's USB controller: the one part of this repository that is not independent of an operating system (maintainers; the folder name is proposed) |
| `hostlib/vxd` | The VxD helpers shared by the VxD hosts of rdc-usb-windows and rdc-usb-dos (the executor on a work stack, the period, the deadlines, the allocator, the clock, PCI configuration, the register windows, the log, and the VMM wrappers they call), which those hosts compile from their pinned checkouts; outside `src/` because they call the Virtual Machine Manager directly (design record 0035) |
| `scripts` | Build and check scripts |
| `docs` | Architecture, roadmap, design records, issues, build and test, test records, provenance |

## Documentation

The source snapshots and each arrived file's SHA-256 and Git blob ID are recorded in [legal provenance](docs/legal-provenance.md). No public upstream commit is pinned for these arrivals (maintainers: "Snapshot + hashes everywhere").

See [docs/README.md](docs/README.md). The rules for working here are in [AGENTS.md](AGENTS.md).

## Credits

- **Yeo Kheng Meng** ([@yeokm1](https://github.com/yeokm1)): co-developer
- **Atakan Gesmeli** ([@ages2001](https://github.com/ages2001)): co-developer
