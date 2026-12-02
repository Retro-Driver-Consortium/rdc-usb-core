# AGENTS.md

The maintainers' guide for rdc-usb-core. Read it before changing anything here.

## Purpose

rdc-usb-core is the operating-system-independent part of a USB host stack: the logic of each host controller type (UHCI, OHCI, EHCI, xHCI), the USB4 and Thunderbolt connection manager, and the code they share. rdc-usb-windows embeds it and supplies the operating-system side.

It begins from three existing projects, named in `README.md`: xHCI98, WINusb and WINUSB 1.4. Which code each core starts from is decided in its design record (`docs/design/`). Code arrives core by core, in any order (maintainers: "Any order, core by core"): each core takes its base when its comparison is agreed. This replaces the order the maintainers recorded earlier (the layout, then the WINusb code, then the xHCI98 code). What arrives, and on what basis, is recorded in `docs/legal-provenance.md`.

## Status

The layout. The host contract at 0.38 (`src/include/rdcuhost.h`, with `rdcutypes.h`, `rdcustream.h`, `rdcuiso.h` and the front's and the parts' headers `rdcucore.h`, `rdcutbt.h`, `rdcuxhc.h`). The shared layer's `usbnt.h` and the cores' `usbhsvc.h` are on the contract alone since record 0056's step 11, which ended the interim seam (`usbos.h` and `src/common/usbdisc.c` are gone). Under `src/`: WINUSB 1.4's UHCI, OHCI and EHCI cores adapted onto the contract and moved here (`src/uhci`, `src/ohci`, `src/ehci`) with the shared foundation (`src/common`; `docs/legal-provenance.md` for the whole files and the ranges), which holds the contract's front and device layer, the isochronous slice's pure unit (`rdcuiso.c`, record 0063) and the log's text ring, export and sections (`usblogx.c`, `usblogw.c`; records 0037 and 0060); the xHCI core, xHCI98's files moved from `candidate/xhci98` (record 0048, steps 1 to 5; `docs/xhci98-arrival.md`), the orchestration carried into it (record 0050) and its adapter to the contract, `xhci_adapt.c` written here (record 0061), with the image the build's third link makes from every object of `src/xhci` (`scripts/build-usb.ps1`) and the xHCI core's part of the log in `xhci_logx.c` (record 0060); tiers A and P of xHCI98's connection manager with its adapter to the host contract (`src/usb4`; `src/ARRIVAL-xhci98.tsv`, record 0051; `rdcutbt.c`, written here), the view `rdcutbv.c` (record 0064) and the PCI hot plug, `tbt_pcihp.c`, its contract entries `rdcupcihp.c` and the contract's part in `rdcutbt.h` (record 0059; task 5.8). The WINUSB 1.4 candidate was retired under record 0085, and its fingerprints are in `docs/legal-provenance.md`. xHCI98's host suites are in `tests/xhci98`. Outside `src/`, the VxD helpers shared by the VxD hosts in `hostlib/vxd` (record 0035, step 1 of its section 8; no host uses them yet).

## Repository layout

| Path | Holds |
|---|---|
| `src/include` | The contract with the host side: the services a core asks for and the calls made into it |
| `src/common` | Code shared by every controller: enumeration, hubs, descriptors, topology, fault tolerance and recovery, logging |
| `src/uhci`, `src/ohci`, `src/ehci`, `src/xhci` | One controller core each |
| `src/usb4` | USB4 and Thunderbolt connection manager core |
| `tests` | Tests that run on the build host, xHCI98's host suites among them (`tests/xhci98`, records 0048 and 0051), and WINUSB 1.4's bare-metal harness reduced to the USB controllers, run in QEMU (`tests/harness`, record 0008, step 7) |
| `rdcuqual` | RDCUQUAL, a DOS program that checks a machine's USB controller, carried from xHCI98's XHCIQUAL: the one part of this repository that is not independent of an operating system (maintainers; the folder name is proposed) |
| `hostlib/vxd` | The VxD helpers (design record 0035): the executor on a work stack with its one pump, the period, the deadlines, the allocator, the clock with Windows 3.0's source, PCI configuration by mechanism #1, the register windows, the log, and the VMM and VTD wrappers and thunks they call, shared by the VxD hosts of rdc-usb-windows and rdc-usb-dos, which compile them from their pinned checkouts; outside `src/` because they call VMM and use the processor directly (the second exception, below; the folder name decided under the maintainers' standing instruction, question 69). `hostlib/README.md` says what `hostlib/` is |
| `scripts` | Build and check scripts |
| `docs` | Architecture, roadmap, design records, issues, build and test, test records, provenance |
| `external/` | Git-ignored local reference material. Source citations are in `docs/legal-provenance.md` and `docs/references/README.md` |

## The rule that defines this repository

Nothing under `src/` includes an operating system's header or calls an operating system directly. Everything a core needs from its host (memory, locks, timers, PCI configuration access, interrupts, logging) it asks for through the services declared in `src/include`. That is what lets one body of code be built into a DOS program, a VxD, an NT driver and a WDM driver, and be tested on a build host with no controller.

- A change to `src/include` is a change to the contract with rdc-usb-windows (and with any other project that comes to embed the core; see `src/include/README.md`, "Who the contract is for"): it needs a design record, and rdc-usb-windows is updated with it.
- A controller folder does not reach into another controller's folder. What two controllers share goes to `src/common`.
- Every function states the context it may be called in (for example interrupt level, whether a lock is held), in terms of the contract, not of one operating system.
- New logic comes with host tests in `tests/`.
- **The one exception, RDCUQUAL** (maintainers): xHCI98's DOS tool XHCIQUAL is carried here under the name RDCUQUAL, "As the only non OS agnostic part of that repo." It is a DOS program and calls DOS directly, so it sits outside `src/`, in `rdcuqual/` (a proposed folder name), and the rule above holds for `src/` whole. It keeps its source project's toolchain (maintainers); its name follows the prefix `rdcu` that the outputs of the RDC repositories take.
- **The second exception, the VxD helpers** (question 68, decided under the maintainers' standing instruction, its recommended option (a), not the maintainers' own choice; record 0035, section 2): the code every VxD host of the RDC repositories shares sits in a folder of its own at the top of the repository, `hostlib/vxd/`, outside `src/`, as RDCUQUAL does. That folder may call the Virtual Machine Manager and VTD and use port and flag instructions directly; nothing in `src/` includes or calls it, and none of its files includes a header of `src/`; its files that make no VMM call are built and run as host tests against fakes (`tests/host`, record 0035, section 9). The rule above holds for `src/` whole, and the rule check is unchanged. Its own build step is `scripts/build-vxdh.ps1`; what moved into it from rdc-usb-windows and what arrived from WINUSB are held by `scripts/arrival/vxdhost-ranges.json` and `docs/provenance/vxd-ranges.json`.
- **The unadapted xHCI98 candidate** (maintainers: "Core files arrive in rdc-usb-core first"): xHCI98's `xhci_*` files (snapshot xHCI98 3.6.0.0) arrived as they stood in `candidate/xhci98/` (the folder name decided, maintainers: "Accept all three"), so that rdc-usb-windows's `src/wdm` could build its xHCI bus driver against them through the sibling checkout before the xHCI core was adapted. They sat outside `src/` because as they stood they did not meet the rule above: every one of them reached `ntddk.h` through `xhci_compat.h` (`docs/design/0002-comparison-xhci.md`, section 2.3). There is one copy, adapted in place behind the contract and moved into `src/xhci` (records 0030 to 0048), the folder empty and gone since record 0051's step 5; nothing in `src/` includes a file of `candidate/`, and the rule above holds for `src/` whole.
- **What that arrival may change** (maintainers; rdc-usb-windows's design record 0001 is agreed: "Agree, start the arrival"): the names decided there (the `RdcUsb` setting names, ids, device names and pool tags), paths, line endings, and comment text: a comment that cites xHCI98's own tasks, design records or question labels is rewritten or removed, keeping the technical reason it gives ("Rewrite on arrival"). Code outside comments is unchanged apart from those names, and the original arrival comparison checked that rule with comments stripped. The live manifests identify the source and current bytes by SHA-256 and Git blob ID. Added since (maintainers: "Rewrite them"): text in string literals that cites xHCI98's own tasks, records or releases, as the labels of the host suites and an `#error` message, is reworded as the comments are, and a number that counts the length of a renamed name follows the name; each such change is one entry of `scripts/arrival/permitted-differences.json` with its reason, and the former comparison accepted those entries and nothing else.
- **Adapting the candidate in place** (Phase 4; record 0030, section 2; question 56, decided under the maintainers' standing instruction, its recommended option with [an independent review] agreeing): a code change made to a file of xHCI98's, in `candidate/xhci98` and since its move in `src/` or `tests/xhci98`, after its arrival is a region or entry of `scripts/arrival/permitted-adapt.json`, with its reason and its design record, and the arrival list records only the arrival's changes. Keep the destination hashes current in the same change. So adapted, the files make no direct call of the operating system (record 0030) and `xhci_compat.h` brought no kit header (record 0031); the sentence above on `ntddk.h` describes them as they arrived.
- **Message-signalled interrupts** (maintainers: "No MSI4nt. But OS level MSI from Vista onwards is same policy as xhci98"): what rests on the separate MSI4NT project is not carried; the operating system's own message-signalled interrupts on Windows Vista and later are handled as xHCI98 handles them. The files and code this removes are listed in rdc-usb-windows's design record 0001, section 7.1; the removal is a stated arrival change, made as its own step.

## How work is done

This is agreed under the maintainers' blanket decision (maintainers: "Existing and future"; the roadmap, "Decided"); treat every rule here as binding and raise what does not fit.

- **Design before code.** A change of behaviour starts as a numbered record in `docs/design/`, agreed before its code is written. The record says what changes, what stays, and how it will be tested.
- **Agreement under a blanket decision.** Every design record and every `AGENTS.md` draft that exists now, as it stands, and every record written later once an independent review agrees it, is agreed under the maintainers' decision (maintainers: "Existing and future"; the roadmap, "Decided"). A question on which an independent review disagreed is not covered and goes to the maintainers.
- **The roadmap is the plan, in two files.** `docs/roadmap.md` is release 1: its phases and tasks with their state, the open questions and, last, the "Superseded" section (a task that will not be ticked, with one line saying why). `docs/roadmap-release-2.md` holds every task of release 2 or later. A task number is in one of the two files, once, and never changes (`scripts/check-lists.ps1` holds this). A task of release 1 is ticked when its code is done, its host tests are run and recorded, and it is merged into dev, its line saying what is merged and pointing at the record. A guest reading it still owes is its own unticked task, numbered N.M-R and placed right after it, ticked when the reading is recorded; a task whose code ships without any reading says so on its line and points at `docs/testing/untested-release-1.md`; the part of a split task that is release 2 is in the release 2 file as N.M-2. Emulator readings count (question 420; maintainers: "Same rule, all repos (Recommended)"): a task whose full text is met by recorded emulator readings may be ticked, its line saying the readings are emulator readings; a task whose text asks for a real machine or a real device may be ticked the same way (question 491; maintainers: "Yes, for everything"): emulator readings, custom QEMU models and usb4-emu included, may close any hardware exit, each saying so, and a reading on a real machine is extra evidence, not a requirement; the earlier rule, that such a task stays open until one is read, is history.
- **Test records say what was read.** `docs/testing/` holds records: what was run, on what, and what was observed. A reading on an emulator is called that. A single reading is called single. Nothing is described as tested that was not.
- **Issues are evidence.** `docs/issues/` records each field report and known issue with what was observed, on which system and hardware, and its state.
- **Branches edit shared files directly.** Add roadmap questions and notes, README status lines, manifest rows, permitted differences and source ranges in the files that hold them. Record 0085 retires the process described in record 0062.
- **Maintainers decide.** Where a choice belongs to a maintainer (user-visible wording, defaults, what a release contains), ask; record the decision where it applies, with no date: no document in the rdc repositories carries a date (maintainers). Do not change a line that records a maintainer's decision.
- **Dates, and how a source is named** (maintainers: "Don't cite upstream tag anywhere. Just use the repos as-is. Year can keep 2026. Anywhere else no dates."). A copyright notice keeps its year; nothing else carries a date. For arrivals from WINUSB 1.4 (including its NT line), WINUSB 1.2, WINusb and xHCI98, cite the snapshot name and each arrived file's SHA-256 and Git blob ID, with the version in the snapshot name where it has one ("WINUSB 1.2", "WINUSB 1.4 NT line (1.3 snapshot)", "xHCI98 3.6.0.0"). No public upstream commit is pinned for these arrivals (maintainers: "Snapshot + hashes everywhere"). The maintainers scoped this to "Only our own lineage". For files taken from RDC repositories whose dev commits vanish at the squash, record the repository and source path with the SHA-256 and Git blob ID of the file as taken, with no commit ID (maintainers: "Accept (Recommended)"). Keep the published msi4nt pin recorded in `docs/legal-provenance.md`. Preserve third-party source pins, citations and checks as on dev. The copyright line of a file written new here is `Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.`, the same line as rdc-usb-windows (maintainers: "The same line"; the form "Consortium, author named", below); an arrived file keeps the notices it carried.

## Third-party material and provenance

The record is `docs/legal-provenance.md`. These rules bind day-to-day work.

- **How the NT-line source is named** (maintainers: "We don't mention USBNT" and "earlier records should be adjusted to say winusb1.4 which is not wrong as winusb 1.4 history came from both usbnt and original winusb"; roadmap question 445). Prose names it WINUSB 1.4, in every document, earlier records included. In prose where this source snapshot is introduced, it reads "WINUSB 1.4 (its NT line, as it stood at 1.3)"; elsewhere "WINUSB 1.4" alone. Bare WINUSB is the original project (WINUSB 1.2); WINUSB 1.4-pre is the later snapshot. Folder, file and identifier names, URLs, SHA-256 values, commit ids, sizes, line counts, quoted decisions and quoted output are not changed.
- Never track a third-party document or binary: not a specification PDF, not a driver, not a listing. Keep them in a git-ignored folder (`external/`, `tools/`, `docs/references/`) and record where to fetch them: filename, version, SHA-256, URL.
- Check arrivals with `scripts/refresh-arrival-sha.ps1 -Check`. It compares the working files with the tracked SHA-256 and Git blob IDs. Refresh both destination hashes when any listed bytes change. Own-lineage source checkouts and mirrors, including rdc-usb-windows, are archival inputs only.
- A fact may be tracked; the artifact it came from may not. Write facts so a fresh clone can check them: the specification section, the page, the exact command.
- Other open-source stacks are interface documentation, not source. Structure layouts, offsets, constants and observed call order may be taken; function bodies are not copied. An exception is recorded in `docs/legal-provenance.md` with the adapted file's notices kept. ReactOS remains reading only in rdc-usb-core (MPL-2.0), as decided by the maintainers.
- Defeat no protection mechanism and patch no binary.
- Keep the licence statements in `README.md` and `LICENSE` true. Write no legal conclusion into any file.

## Commits and tracked text

- Commit messages are plain statements of what changed. No `Co-Authored-By` or other attribution trailer.
- Never push, tag, sign or cut a release unless a maintainer asks for that action.
- No tracked file or commit message names a review tool, a reviewer or a review round, or a development machine by its host name.
- User documents (`README.md`, `docs/using/`, installer and tool texts) say what the software does. Testing status belongs in `docs/testing/`.
- Source is ASCII with CRLF line endings. No byte of 0x80 or above, and no control byte other than TAB, CR and LF.

## Coding style

- C only. No C++ syntax and no C runtime library in driver or core code.
- Assembly already in arriving code is allowed as it stands (maintainers: "Allowed as it stands"); "C only" rules out C++. New assembly needs a design record. This covers assembly files too, as the NASM files of WINUSB's code (maintainers: "Yes, arriving NASM is allowed"); only assembly written new here needs a record.
- Comment on why, where that is not obvious; not on what the code does.
- Error paths release everything they acquired.
- Do not assume physical addresses above 4 GB are usable.
- Take register layouts, field encodings and state transitions from the specification, not from memory, and cite the section.

## What not to do

- Do not add an operating-system dependency under `src/`.
- Do not copy code in from any source project without recording where it came from in `docs/legal-provenance.md`.
- Do not commit a third-party document, binary or listing.
- Do not write testing status into `README.md`.
