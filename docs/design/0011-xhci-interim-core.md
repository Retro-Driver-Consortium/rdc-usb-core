# 0011 - An interim xHCI core: WINUSB 1.4's hcxhci.c on the interim seam

**Status: Proposed; its five questions answered for the work, open to the maintainers ("Answers adopted for the work", at the end); the rule for what the interim core receives (section 5) adopted for the work, open to the maintainers.** The direction is the maintainers' (quoted in "Decided"); the folder, the arrival's details, the known gaps and the retirement are proposed here and open to them. Nothing in this record is a maintainers' decision unless it is quoted as one in "Decided". The interim core is removed by task 4.10: `src/xhci-interim` is gone, and this record is kept as its history.

## Decided

What the maintainers have decided that binds this record:

- **How xHCI reaches DOS, NT 3.1 to 4.0 and Windows 95** (put to them as: "xHCI98's logic is the stronger base, but moving it into the core for DOS is about 21,000 lines plus the parked-stack work. USBNT's small xHCI driver (1,814 lines) already passed in the emulator on NT 3.1 to 4.0 and would fit the seam our NT and DOS drivers already use. How should xHCI reach DOS, NT 3.1 to 4.0 and Windows 95?"; maintainers: "xHCI98 move, plus USBNT as a stopgap"). Read as: the move of xHCI98's engine into the core (record 0002, "Decided"; roadmap Phase 4) stays the destination; in parallel WINUSB 1.4's xHCI driver arrives on the interim seam, so that NT 3.1 to 4.0, DOS and Windows 95 get xHCI soon; it is marked as interim, and it is retired when the xHCI98 engine reaches those hosts.
- This answers record 0008's question 7 with its option (c), "carry it as an interim xHCI for NT 3.1 to 4.0 until the adapter exists", widened to DOS and Windows 95.

## What this record is

The arrival of WINUSB 1.4's `src/hcxhci.c` as an interim xHCI core on the interim seam (`src/include/usbos.h` and `usbnt.h`, record 0008), by the repository's arrival method: what arrives, where it lives and how it is told apart from the xHCI core proper (`src/xhci`), the settings it reads, its known gaps, how the parity rule applies to it, how it is retired, what a host must add to use it, and how it is tested.

**What changes.** `hcxhci.c` comes into `candidate/usbnt` unadapted, then is copied into `src/xhci-interim/hcxhci.c` (the folder name proposed, section 2) with the decided setting name `RdcUsbUseInterrupts` as its one change. Two cuts that record 0008 made for want of an xHCI core are withdrawn: the declaration of `XhciOps` (`usbnt.h` 373) comes into `src/include/usbnt.h`, and `AddControllerAt` in `src/common/usbdisc.c` takes programming interface 0x30 again as WINUSB 1.4 does (`usbcore.c` 1494-1496 and 1519). The harness gains machines with xHCI controllers.

**What stays.** The interim seam: no service is added to it (record 0008, section 5, "The interim seam is a second contract"); `hcxhci.c` calls only services it already declares. `src/xhci`, `candidate/xhci98` and rdc-usb-windows's `src/wdm`, which builds xHCI98's driver: untouched. Records 0002 and 0005 as decided: xHCI98's core is the base of `src/xhci`, the destination. The Intel port routing (`IntelRouteToXhci`) and the BAR relocation stay out, as record 0008 placed them. `candidate/usbnt`'s other files and the mirror.

**What it does not decide.** When the xHCI98 engine reaches each host; record 0006's contract; any fix of the known gaps (section 4: each is a candidate follow-up with a record of its own); the names of record 0008's section 8 still open.

### What was read

Read in full: the mirror's `src/hcxhci.c` (1,814 lines) at WINUSB 1.4 (its NT line, as it stood at 1.3) commit `bf571d257a2d3527edfa154f171f9290072ec799`; `src/include/usbnt.h` and `usbos.h`, `src/common/usbdisc.c`; `scripts/arrival-usbnt/ranges.json`'s ranges of `usbnt.h` and its edits of `usbdisc.c`; records 0008 and 0009; `tests/harness/README.md`, `run_harness.py`, `stubhc.c`; `scripts/README.md`; `AGENTS.md`.

Sampled: record 0002 (its "Decided", sections 2.3, 3, 9 and 10 by search for WINUSB 1.4 and `hcxhci.c`); the mirror's `src/usbcore.c` 1331-1369 (`IntelRouteToXhci`) and 1458-1539 (`AddControllerAt`); `src/common/usbxfer.c` 489-629 (`UsbOpenPipe`, `UsbOpenStreams`); `tests/harness/tclass.c`; rdc-usb-windows's `src/nt/SOURCES`, `src/nt/ntos.c` (`OsDmaFree`, `OsEventWait`) and `scripts/build-nt.ps1` (its list of the core's folders); rdc-usb-dos's `docs/design/0002-dos-driver.md` (the placeholders and `RdcUsbDisableControllers`) and `docs/build-and-test.md` (the Open Watcom options of its core image). Those two repositories are read, not changed.

The xHCI specification's sections are cited below as for the records before this one; they were not reread for this record (no copy is held in this repository, `AGENTS.md`).

## 1. What arrives

| What | From WINUSB 1.4 (its NT line, as it stood at 1.3) | Lines | To |
|---|---|---|---|
| The xHCI controller file | `src/hcxhci.c`, whole | 1,814 | `candidate/usbnt/hcxhci.c` unadapted (the candidate's plan); `src/xhci-interim/hcxhci.c`, its copy, with the rename row of `UseInterrupts` (line 635) |
| The declaration of its operations table | `src/usbnt.h` 373, `extern const HCD_OPS XhciOps;` | 1 | `src/include/usbnt.h`, by `ranges.json` (that range's destination changes from "left out" to the header) |
| The xHCI arm of discovery | `src/usbcore.c` 1494-1496 (`case 0x30:` and the type and table chosen for it) and 1519 (`default:` with no log line) | 4 | `src/common/usbdisc.c`, by withdrawing the two edits of `ranges.json` that cut them (record 0008, section 4, item 4) |

**What 0008 left out for xHCI, and what is already here.** Read in `src/include/usbnt.h` and `src/common/usbxfer.c` at this record's base: the fields `hcxhci.c` uses are all present, because record 0008 brought `usbnt.h` 1-372 whole: `USB_HC.SgMax`, `QueueOk`, `MaxStreams`, `IsoOk`, `PortGbps`; `USB_PIPE.Stream`, `NumStreams`, `Parent`, `Mult`, `IsoLate`, `MaxBurst`; `USB_DEV.Route`, `TtHub`, `TtPort`, `HubTtt`, `HubMtt`, `LinkGbps`; `HCD_OPS.StreamsOpen` and `Release`; and `UsbOpenStreams` (`usbcore.c` 623-631, class F, in `usbxfer.c`), with the SuperSpeed endpoint companion's `MaxBurst` read by `UsbOpenPipe`. So streams support and the controller fields need no extraction: what 0008 left out for xHCI is only the two cuts above, the Intel routing (`usbcore.c` 1331-1369 and 2006-2008) and the relocation of a BAR above 4 GB (1502-1510), and the last two stay out (section 4, gaps G9 and G10).

**Nothing else of WINUSB 1.4 comes.** `hcxhci.c` includes `usbnt.h` alone and calls, beyond the seam's services, only functions of `src/common`: `UsbDmaAlloc`, `UsbDmaFree`, `UsbXferDone`, `UsbXferPhys`, `UsbPollAll`, `UsbLog`, `UsbMemSet`, `UsbMemCpy` (a search of the file for `\bUsb[A-Z]\w*\(`).

**Permitted regions.** None in `hcxhci.c`: it arrives as the parent wrote it, its one change the decided setting name, by the existing row of `scripts/arrival-usbnt/renames-src.json`. Its being interim is said by its folder and its folder's README, not by an edit of the file.

## 2. Where it lives, and how it is told apart from the xHCI core proper

**Proposed: `src/xhci-interim`.** `AGENTS.md`'s layout gives one folder per controller core and a row for `src/xhci`, the xHCI core that starts from xHCI98's (records 0002 and 0005). The interim core is not that core, and must not be mistaken for it:

| | `src/xhci` (the xHCI core proper) | `src/xhci-interim` (this record) |
|---|---|---|
| Base | xHCI98 3.6.0.0's engine (record 0002, "Decided") | WINUSB 1.4's `hcxhci.c` |
| Seam | record 0006's contract (`src/include/rdcuhost.h`) and the adapter of record 0005, section 6.1 | the interim seam (`usbos.h`, `usbnt.h`), as the UHCI, OHCI and EHCI cores today |
| Files | xHCI98's `xhci_*` names | one file, WINUSB 1.4's name `hcxhci.c` |
| Hosts | every host, rdc-usb-windows's WDM driver first | DOS, NT 3.1 to 4.0 and Windows 95 only, until the engine reaches them |
| Parity | measured against xHCI98 (section 5) | not measured; its gaps listed (section 4) |
| Life | permanent | retired (below) |

A host builds one of the two, never both: both fill `HCD_OPS` for xHCI, and whichever is linked defines `XhciOps`, the name discovery takes (section 6), so a build that linked both would stop on a duplicate definition.

**The alternatives:** (a) `src/xhci-interim` (proposed: the name says what it is, and sorts beside `src/xhci`); (b) `src/xhcint` (short, no hyphen; says less); (c) `src/usbnt-xhci` (names the source, not the role); (d) `candidate/usbnt` only, built from there (keeps `src/` for the cores that stay, but a host would build from `candidate/`, which `AGENTS.md` keeps outside the rule's reach). `AGENTS.md`'s layout table gains a row for the folder once the maintainers name it.

**Retirement.** For each of DOS, NT 3.1 to 4.0 and Windows 95: when the xHCI98 engine, through `src/xhci`, runs on that host and passes there at least the harness configurations this record adds (section 8), the host drops `src/xhci-interim` from its build in the same change that takes `src/xhci`. When no host builds it, one commit removes `src/xhci-interim`, its row of `src/ARRIVAL-usbnt.tsv` and of `scripts/arrival-usbnt/src-usbnt.json`, and states the removal in `docs/legal-provenance.md`; `candidate/usbnt/hcxhci.c` stays as long as the candidate does (record 0008, question 9). Discovery's xHCI arm and the declaration of `XhciOps` stay, since the adapter of record 0005, section 6.1 fills the same table. What the interim core receives until then is section 5's rule.

## 3. The settings it reads

| Setting | Where | Name | State |
|---|---|---|---|
| Interrupts or polling | `hcxhci.c` 635, `OsGetConfig("UseInterrupts", 0)` | `RdcUsbUseInterrupts` | decided (record 0008, "Decided"); the existing rename row, applied here as in the three other controller files |
| Which controller types discovery takes | `usbdisc.c`, `RdcUsbDisableControllers`, bit 3 (value 8): leave xHCI functions alone | already read | decided name; with this record bit 3 starts to matter, since discovery now takes xHCI |
| The highest PCI bus scanned | `usbdisc.c`, `RdcUsbMaxPciBus` | already read | decided name |

No new setting. Two that one might expect are not added, and are stated so that no one assumes them: the command timeout (fixed at 2,000 ms, `CMD_TIMEOUT_MS`, 123; the maintainers' "A setting, default 5,000 ms" is for the xHCI core proper, roadmap task 4.7) and the Intel routing (`IntelRouteToXhci`, which stays out; gap G9; record 0008, question 5).

## 4. Known gaps, inherited and not fixed here

None is fixed by this arrival, and by section 5's rule ("What the interim core receives") none is closed in the interim core later; each is a point for `src/xhci`. Line numbers are of `hcxhci.c`.

| Gap | What | Where |
|---|---|---|
| G1 | **No command abort after a timeout.** When `OsEventWait` times out the command's TRB stays queued and the ring is not aborted (no Command Abort through CRCR, xHCI 1.2, section 4.6.1.2); only `CmdBusy` is cleared. A late completion is ignored, since its TRB address no longer matches `CmdTrbPhys`; a command ring that has stopped stays stopped | `XhciCommand`, 376-407 |
| G2 | **A host system error is not checked when polling, and nothing resets.** `XhciPoll` never reads USBSTS; `XhciInterrupt` acknowledges HSE (USBSTS bit 2, section 5.4.2) in interrupt mode only; no path resets the controller after HSE or a Host Controller Error, and a Host Controller Event is only logged | `XhciPoll`, 1547-1593; `XhciInterrupt`, 1595-1610 |
| G3 | **ERDP is written only after the whole drain.** The event ring's dequeue pointer (section 5.5.2.3.3) is advanced once, after every pending event of the pass has been handled; with one segment of 256 TRBs a burst longer than the ring before a poll is a ring-full condition | `XhciPoll`, 1589-1592; `EVENT_TRBS`, 120 |
| G4 | **Every SuperSpeedPlus device is written as speed id 4.** `XhciPortSpeed` folds port speeds 4 to 7 into `USB_SPEED_SUPER`, and `XhciSpeedId` writes 4 into the slot context for it (section 7.2.2.1.1 for the default speed ids); the link rate is kept separately (`PortGbps`, `XhciLinkRate`) | 419-427, 798-809, 811-825 |
| G5 | **PAGESIZE is not read.** `XOP_PAGESIZE` (24) is defined and never read (section 5.4.3); every scratchpad buffer is one `USB_PAGE_SIZE` (4 KB) page | 703-727 |
| G6 | **BSR is never used.** `TRB_BSR` (95) is defined and never set: Address Device is sent once with BSR 0 (section 4.6.5), so the SET_ADDRESS happens before the first GET_DESCRIPTOR of 8 bytes that some devices expect first | `XhciDevSetAddress`, 1030-1048 |
| G7 | **A control data stage is not split at a 64 KB line.** One Data Stage TRB of the whole length from `X->Phys` (a TRB's buffer may not cross a 64 KB boundary, section 6.4.1); bulk and interrupt TDs are split (`TdTrbCount`), control ones not. The shared layer's control buffers are within the device's DMA page, so this is reached only by a caller's own buffer | `XhciSubmit`, 1355-1368 |
| G8 | **No Save and Restore State, no suspend and resume.** USBCMD's CSS and CRS (section 4.23.2) are never used; the controller is stopped and nothing is saved | the whole file |
| G9 | **No Intel port routing.** On an Intel chipset with EHCI and xHCI (7 series and later) the ports stay where the firmware put them: USB 2.0 devices may be on the EHCI and SuperSpeed may be off, so a SuperSpeed device is seen at high speed by the EHCI core. WINUSB 1.4 on NT 3.1 to 4.0 routes them (`IntelRouteToXhci`, `usbcore.c` 1347-1369, mode 1); record 0008 placed the routing with xHCI98's in `src/xhci` | `usbdisc.c` (the deleted call, `usbcore.c` 2006-2008) |
| G10 | **A register BAR above 4 GB skips the controller,** as for the other controller types (record 0008, section 4, item 5) | `usbdisc.c`, `AddControllerAt` |
| G11 | **The command timeout is 2,000 ms, fixed,** where the maintainers decided a setting, default 5,000 ms, for the xHCI core (roadmap task 4.7) | 123 |

## 5. The parity rule, and how an interim core squares with it

Record 0002 chose xHCI98's core because rdc-usb-windows's roadmap measures parity against xHCI98 3.6.0.0 and brings its code across with "no behaviour beyond xHCI98's" (record 0002, section 10, reason 1). That rule governs the xHCI core proper, `src/xhci`, and the hosts on which xHCI98 runs today (Windows 98 SE and ME, and Windows 2000 and later through rdc-usb-windows's WDM driver). The interim core squares with it as follows, proposed:

1. **It is not the xHCI core.** It is not built into a host where xHCI98's driver runs, so it cannot put behaviour beyond xHCI98's, or short of it, in front of a user of xHCI98's. On DOS, NT 3.1 to 4.0 and Windows 95 xHCI98 does not run at all; there is nothing to be at parity with until the engine arrives, and the interim core is what those hosts have until then.
2. **What it has that xHCI98 lacks sets no precedent.** Its rings of four segments, its up to 32 streams with a pipe each, its zeroing of stale 64-bit base registers (Renesas), its doorbell rung again behind a completion and its reading of a success with bytes left as a short packet (record 0002, section 9) stay candidates of record 0002's question 3 (roadmap question 7) for `src/xhci`, and come there only by that route.
   Task 4.11 later took the stale-base zeroing into release 1 in [record 0069](0069-xhci-stale-64-bit-bases.md) and both the Success-with-residue handling and the completion doorbell into release 1 in [record 0070](0070-xhci-success-short-and-doorbell.md). Four-segment rings and 32 streams with a pipe each remain in task 4.11-2.
3. **What it lacks is listed, not hidden:** section 4. None is closed by this arrival, and none is closed later (below, "What the interim core receives").
4. **No feature is added to it.** It carries WINUSB 1.4's behaviour, the decided setting name, and the fixes its own records later make, and nothing else; work on xHCI behaviour goes to `src/xhci`.

**What the interim core receives** (adopted for the work, open to the maintainers; not a maintainers' decision): fixes only for hangs, interrupt storms or data loss found by work already happening, each by a record of its own with its regions and their reasons (record 0012, the interrupt claim and a controller that reads all ones; record 0013, the halt of a controller the firmware left running); no features, and no closing of its recorded gaps (section 4); it is retired on each host when xHCI98's engine, through `src/xhci`, passes there at least this record's harness configurations (section 2, "Retirement"; answer 5).

## 6. The changes, one by one

1. **`candidate/usbnt/hcxhci.c`:** WINUSB 1.4's file, LF to CRLF, by a new row of `scripts/arrival-usbnt/candidate-usbnt.json` and of `candidate/usbnt/ARRIVAL.tsv`, compared by `arrival.py check` (0 differences, no region).
2. **`src/xhci-interim/hcxhci.c`:** a copy of it by a new row of `scripts/arrival-usbnt/src-usbnt.json` and of `src/ARRIVAL-usbnt.tsv`, the rename row of `UseInterrupts` applied (its "here" and "also in" columns follow), compared by `arrival.py check --plan scripts/arrival-usbnt/src-usbnt.json`.
3. **`src/include/usbnt.h`:** the range `usbnt.h` 373 comes (its class `P-disc`, its destination the header), so `XhciOps` is declared beside the other three tables.
4. **`src/common/usbdisc.c`:** the edit that replaced `usbcore.c` 1494-1496 and the edit that replaced 1519 are withdrawn from `ranges.json`, so the arm is WINUSB 1.4's: an xHCI function is set up, its 64 KB register window mapped (`MmioLen`, already 0x10000 for 0x30), added to the controllers, and started first (`StartType(HC_XHCI)`, already there). The file's head comment says so. The edits that delete the Intel routing (2006-2008) and replace the relocation (1502-1510) stay, with their reasons.

**A consequence for every host of the interim seam.** Once `usbdisc.c` names `XhciOps`, an image that links `usbdisc.c` must also link either `src/xhci-interim/hcxhci.c` or a placeholder table whose `Start` returns `USB_ERR_NODEV`, as the harness's `stubhc.c` holds for the other three and rdc-usb-dos's `rdcuusb.c` held for OHCI and EHCI before its third milestone. A host that moves its pin past this change without one of the two does not link.

## 7. What a host must add to use it

Beyond what the UHCI, OHCI and EHCI cores already need from the seam (record 0008, section 10, "The first link": 23 services):

- **No new service name.** `hcxhci.c` calls `OsAlloc`, `OsFree`, `OsDmaAlloc`, `OsDmaFree`, `OsTimeMs`, `OsStallUs`, `OsSleepMs`, `OsLock`, `OsUnlock`, `OsEventInit`, `OsEventReset`, `OsEventSet`, `OsEventWait`, `OsGetConfig`, and the MMIO macros `MmioRd8`, `MmioRd32`, `MmioWr8`, `MmioWr32`. Of these only **`OsDmaFree`** is new to the link (the 23 left it unreferenced): it is reached from `XhciRelease` (1769-1791), when a host releases a stopped controller (`UsbReleaseController`). `MmioRd8` and `MmioWr8` are macros of `usbos.h`, not host functions.
- **`OsMapMmio` of a 64 KB window** (discovery's `MmioLen` for programming interface 0x30), where the other controllers map 4 KB.
- **`OsDmaAlloc` called often and for whole pages.** Each scratchpad buffer the controller asks for (HCSPARAMS2) is one `OsDmaAlloc` of 4 KB, and the scratchpad array one more if it exceeds a page (709-724); every ring segment is 4 KB from the DMA sub-pool (`UsbDmaAlloc`), four per bulk endpoint, so a bulk endpoint holds 16 KB of DMA memory and 8 KB of `OsAlloc` memory for its owner and offset tables (`RingInit`, 260-297). A host with a small DMA budget (DOS) sizes its pool by this.
- **`OsEventWait` must make progress on its own.** Every command (`XhciCommand`) waits in worker context, up to 2,000 ms, for a completion that only `XhciPoll` delivers; the wait must therefore poll (`UsbPollAll`, as the harness's and rdc-usb-windows's `ntos.c` do) or take the controller's interrupt while it waits. A host whose wait does neither never sees a command complete. On a host with no thread this is a long wait inside a work call, as for the EHCI and the hubs today (record 0007).
- **The worker's context for `UsbPollAll`.** `StopEp` (1612-1622) calls `UsbPollAll` from the worker, inside cancel and pipe reset; the host's `UsbPollAll` must be callable there, as it already is from its event wait.
- **The controller's INTx line, or polling; not MSI or MSI-X.** Its interrupt handler, as record 0012 changes it, claims on Interrupter 0's Interrupt Pending with its Interrupt Enable, the condition that holds the INTx line asserted (xHCI 1.2, sections 4.17.3 and 5.5.2.1). With MSI or MSI-X enabled the controller clears Interrupt Pending itself once the message is written (section 4.17.5), and the handler would answer "not ours" to every message. A host that builds this core connects the xHCI function's INTx line or polls it, and leaves MSI and MSI-X disabled in the function's capabilities. None enables them today: the NT 3.1 to 4.0 host connects the line (rdc-usb-windows `src/nt/ntmain.c`, `ConnectInterrupts`), and the DOS host polls.
- **The USB-layer functions** it calls are all in `src/common` already: `UsbDmaAlloc`, `UsbDmaFree`, `UsbXferDone`, `UsbXferPhys`, `UsbPollAll`, `UsbLog`, `UsbMemSet`, `UsbMemCpy`. A host that builds `src/common` has them.
- **In its build:** `src/xhci-interim/hcxhci.c` among the core's files, and the folder among those its commit check compares.
- **A host where xHCI98's driver may also run** (a Windows 95 host on a machine with Windows 98 SE in another boot, say) needs nothing: the two never run in one system. A host that must leave the xHCI to another driver sets `RdcUsbDisableControllers` bit 3.

**The pins that must move,** in the repositories that embed the core (named here, not changed by this work):

- **rdc-usb-windows, `src/nt`:** `src/nt/core.commit` to the commit that brings this record's code; `src/xhci-interim` added to the core's folders in `scripts/build-nt.ps1` (today `src/include`, `src/common`, `src/uhci`, `src/ohci`, `src/ehci`) and `hcxhci.c` to `src/nt/SOURCES`; nothing more in `ntos.c`, which already defines `OsDmaFree` and polls in `OsEventWait`. Its `src/wdm/core.commit` need not move for this: the WDM driver builds xHCI98's candidate, not these files.
- **rdc-usb-dos, `src/dos`:** `src/dos/core.commit` to the same commit; either `src/xhci-interim/hcxhci.c` built into `RDCUCORE.BIN` with `RdcUsbDisableControllers` no longer setting bit 3, or a placeholder `XhciOps` in `rdcuusb.c` with bit 3 kept (its record 0002, sections 4.3 and 4.4). Its `OsDmaFree`, if it has none, is needed for the link.
- **A Windows 95 host** (rdc-usb-windows's `src/vxd`, not built yet): as the NT host, when it is made.

## 8. How it is tested

- **The arrival checks:** `arrival.py check` with the candidate's plan and with `src-usbnt.json`, `ranges.py check`, and the self-tests: 0 differences beyond the permitted ones, none added.
- **The compiles:** `hcxhci.c` alone with the four kits of `scripts/build-usb.ps1` (MSVC 6.0 with the NT 4.0 DDK and with the Windows 2000 DDK at `/W3`, WDK 7.1 for amd64, Open Watcom 2 at `-w3`), with MSVC 6.0 at `/Za` if the other cores are compiled so, and with Open Watcom 2 at rdc-usb-dos's options for its core image (`-q -bt=windows -mf -s -zl -ox -wx -we -zp4 -ei`); the link of every object under `src/`, its unresolved names all the seam's.
- **The harness** (`tests/harness`, emulator readings in QEMU): machines with `qemu-xhci`, with `nec-usb-xhci`, and one with an xHCI beside an EHCI with UHCI companions. On each: the controller found and started (with SeaBIOS's BIOS handoff, whatever it leaves), a keyboard, a full-speed hub (QEMU has no high-speed or SuperSpeed hub) with devices behind it, a storage device at high speed and one at SuperSpeed (`usb-storage` on a USB 2.0 port and on a USB 3.0 port), enumeration, a control transfer, interrupt IN, hot plug and unplug, a bulk write and read of 64 KB and of 8 MB in one command each through the harness's raw CBW test, and `usb-uas` through streams. Every check of the existing configurations passes as before. Recorded in `docs/testing/` with counts, as emulator readings.
- **Not tested by this record:** a physical controller, interrupt mode, isochronous transfers, the hosts (rdc-usb-windows's NT image and rdc-usb-dos's DOS image with this core), and every gap of section 4.

## 10. The work done

The steps of section 6 are made, on the branch of this record, each its own commit; no roadmap task is ticked. The branch is merged into `dev` after record 0010's, and the checks and the whole harness were run there again (`docs/testing/merge-budget-xhci-interim.md`: 565 checks, 553 pass, 0 fail, 12 not read, the two more not read being record 0010's hub on a UHCI companion); rdc-usb-windows's `src/nt` and rdc-usb-dos's `src/dos` build the core (their own records).

- **The arrival.** `candidate/usbnt/hcxhci.c` by the candidate's plan (`arrival.py check`, 23 files, 0 differences); `src/xhci-interim/hcxhci.c` by `src-usbnt.json` (7 files, 37,965 code tokens, 0 differences beyond the regions already there, none added for it); `ranges.py check`, 52 ranges and 33 edits (two fewer than record 0008's 35), 0 differences; the self-tests of `arrival.py` and `ranges.py` 0 failures. Permitted regions added: none.
- **What section 1 assumed and the reading confirmed.** Streams and the controller fields were already in `src/include/usbnt.h` and `src/common/usbxfer.c`: `hcxhci.c` compiled against them unchanged.
- **The compiles** (`scripts/build-usb.ps1`, `hcxhci.c` added to its units): MSVC 6.0 with the NT 4.0 DDK and with the Windows 2000 DDK, WDK 7.1 for amd64 and Open Watcom 2 at `-w3`: every unit ok, no warning. The link of every object under `src/`: 24 names unresolved with each toolchain, all the seam's (`OsDmaFree` the new one), none outside it; the same link with `hcxhci.c` left out stops on `XhciOps`, as section 6 says a host's would. Outside the script, `hcxhci.c` and `usbdisc.c` with MSVC 6.0 at `-Za -W3` and `-Za -W4` (with `-Gz -Zp8 -Zl -Oxs`): no warning from `hcxhci.c` at either level; `usbdisc.c` gives two C4244 warnings at `-W4` (lines 38 and 57; the same two at the base, lines 36 and 54: not from this change). With Open Watcom 2 at rdc-usb-dos's options for its core image (`-q -bt=windows -mf -s -zl -ox -wx -we -zp4 -ei`): `hcxhci.c`, `usbdisc.c`, `hcuhci.c`, `hcehci.c` compile with no message. With the harness's GCC flags: no warning. No obstacle was found in any compiler. The host tests (`scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2): `test_class` passes.
- **The harness:** `tests/harness/stubxhci.c` (a placeholder `XhciOps` for images without the core), the images `all` and `xhci` with `hcxhci.c`, three configurations, and `tclass.c`'s `thuge` (8 MB in one command) and UAS through streams (`tuas`). Read in QEMU 11.1.0: `docs/testing/xhci-interim-first-reading.md` (emulator readings): 563 checks, 553 pass, 0 fail, 10 not read; the eleven configurations of before as their baseline (381, 374, 0, 7); the three xHCI configurations read twice.

**Where it differed from the plan above.** QEMU has no high-speed hub, so "a USB 2.0 hub behind xHCI" is QEMU's full-speed hub on a USB 2.0 root port; the BIOS handoff is not read (no capability owned by the BIOS was found under SeaBIOS); `AGENTS.md`'s layout table is not changed until the folder's name is decided (question 1); the root `README.md` lists the folder as proposed.

## 9. Questions for the maintainers

1. **The folder:** (a) `src/xhci-interim` (proposed); (b) `src/xhcint`; (c) `src/usbnt-xhci`; (d) leave it in `candidate/usbnt` and build it from there.
2. **The Intel routing (gap G9):** (a) leave it out, as record 0008 placed it (proposed for this arrival: the routing is xHCI98's in `src/xhci`); (b) carry `IntelRouteToXhci` with the interim core under a setting (`RdcUsbIntelRouteToXhci`, record 0008, question 5 (b)), so that on Intel 7 series and later the interim core sees the ports WINUSB 1.4 (its NT line, as it stood at 1.3) sees on NT; (c) carry it only on the hosts that ask, by the setting defaulting to 0. Answered: (a) (maintainers: "Leave out (Recommended)"), `docs/roadmap.md`, question 25.
3. **The command timeout (gap G11):** (a) keep WINUSB 1.4's 2,000 ms in the interim core (proposed: no change beyond the parent's); (b) the decided setting, default 5,000 ms, in the interim core as well, by a record of its own. Answered: (a) (maintainers: "Keep 2,000 ms (Recommended)"), `docs/roadmap.md`, question 25.
4. **Which gaps of section 4 must close before a host ships the interim core,** each by its own record: (a) none (proposed: readings on hardware decide); (b) G1 and G2, the two that leave a controller stuck; (c) another list. Answered: (c), G1, G2, G5 and G7 (maintainers: "Fix G1, G2, G5, G7 (Recommended)"), `docs/roadmap.md`, question 25 and task 3.16. Questions 1 and 5 were not asked and stay open.
5. **The retirement test:** (a) the engine passes on that host at least this record's harness configurations (proposed); (b) the engine passes rdc-usb-windows's parity readings on that host; (c) the maintainers' word per host.

### Answers adopted for the work

**Adopted for the work, open to the maintainers** (none of these is a maintainers' decision; the direction above is theirs):

1. **(a), `src/xhci-interim`.** The hosts that build it (rdc-usb-windows's `src/nt`, rdc-usb-dos's `src/dos`) name that folder; `AGENTS.md`'s layout table is not changed until the maintainers name it.
2. **(a): the Intel routing left out** (gap G9), as record 0008 placed it; it comes with xHCI98's in `src/xhci`.
3. **(a): the command timeout kept at WINUSB 1.4's 2,000 ms** (gap G11); the decided setting, default 5,000 ms, stays the xHCI core proper's (roadmap task 4.7).
4. **(a), with a condition on the hosts' documents:** no gap of section 4 must close before a host builds the interim core, and each host that builds it lists the gaps of section 4 in its own documents (its driver's README or design record), so that what the interim core does not do is stated where that host is described. The maintainers' answer beside question 4 stands in place of this one.
5. **(a), per host:** the interim core is retired on a host when xHCI98's engine, through `src/xhci`, passes there at least this record's harness configurations (`xhci`, `xhci-nec`, `xhci-ehci-uhci`); the host drops `src/xhci-interim` in the change that takes `src/xhci`.
