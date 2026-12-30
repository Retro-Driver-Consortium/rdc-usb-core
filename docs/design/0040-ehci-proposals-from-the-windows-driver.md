# 0040: the EHCI core and rdc-usb-windows' EHCI driver: CONFIGFLAG with no companions, the SMBus revision from the host, and four proposals

Agreed under the maintainers' blanket decision (maintainers: "Existing and future"), [an independent review] having found no defect in it. Sections 2 and 3 are built with it on branch `wt/core-ehcip`, merged (roadmap tasks 3.25 and 3.26); sections 4 to 7 are design only, no code (tasks 3.27 to 3.30). Its questions 150 to 156 are decided under the maintainers' standing instruction, each by its recommended option with [an independent review] checking it and agreeing, not by the maintainers' own choice ("Decided" below).

**Its number.** 0039 is left to a record being written on another branch; this record takes 0040.

## Decided

Under the maintainers' standing instruction (maintainers: "If agent raises a question or you need to make a decision, you may take the recommended option and consult [an independent review] with it."): for questions 150 to 156 the recommended option was taken, [an independent review] checking it and agreeing. The words in brackets stand in for a name in the instruction as given.

- Question 150: (a), the stop keeps `CONFIGFLAG` at 1 on a controller with no companions (section 2).
- Question 151: (a), the host may answer the SMBus revision through `OsGetConfig`, the scan kept as the fallback (section 3).
- Question 152: (a), the name `RdcUsbAmdSmbusRev`, a value up to FFh an answer, 0 for none, any other value not one (section 3).
- Question 153: (a), entries of the interim seam that add, start, stop and remove one controller, shaped on the contract's (section 4).
- Question 154: (a), the mode stated as the core already has it, held by host tests, no code change (section 5).
- Question 155: (a), an appended `HCD_OPS` pair and the shared layer's retained devices (section 6).
- Question 156: (a), multiple transaction translators by a record of their own, after sections 4 to 6 (section 7).

## 1. Why, and what was read

rdc-usb-windows' design record 0015 designs `rdcuehci.sys`, a WDM driver for Windows 98 SE, ME and 32-bit 2000 and XP that runs this repository's EHCI core on the interim seam (`usbos.h`, `usbnt.h`) as a third host of it. Its first image, built there and read on ME in QEMU, departs from the record in three places that touch this repository: its questions 187 (the memory it gives for DMA; the host's alone), 188 (`CONFIGFLAG` at the stop of a controller with no companions) and 189 (each controller's start and stop restarts the core over every started controller, until a controller can be added alone). Its section 10 puts proposals P1 to P7 to this repository. This record takes up question 188 (section 2), a gap of its own in the chip fixes for a Plug and Play host (section 3), and the proposals P1, P2, P3 and P7 (sections 4 to 7). P4 and P5 are left to the record of rdc-usb-windows' task 24.5, which says whether the class table's `Arrival` and `Detach` and a host that sets the configuration again are enough; P6 is the issues the readings find.

**Read.** rdc-usb-windows at its branch `wt/ehci1`: `docs/design/0015-rdcuehci-ehci-driver.md` (sections 3.3, 4, 5, 10, 13) and `docs/roadmap.md`, questions 187 to 189. This repository at `42dac30` (`dev`): `src/ehci/hcehci.c` (`EhciStartUp`, `EhciStop`, `EhciSmbusRev`, `EhciChipFixes`, `EhciPortStatus`, `ReleasePort`, `EhciPortReset`, `TtFind`, `TtTake`, the `ETT` record), `src/common/usbdisc.c` (`AddControllerAt`, `UsbInit`, `UsbShutdown`), `src/common/usbenum.c` (`UsbPortPoll`, the transaction translator of a device at 440 to 450), `src/common/usbhub.c` (the hub's attach, `HubMtt`; the Clear TT Buffer request's port), `src/include/usbnt.h` (`HCD_OPS`, `USB_HC`, `USB_DEV`), `src/include/usbos.h` (`OsGetConfig`, `OS_PCI_ID_HIDDEN`), `src/include/rdcuhost.h` at contract 0.4 (`RdcuCtlCreate`, `RdcuCtlStart`, `RdcuCtlSuspend`, `RdcuCtlResume`, `RdcuCtlStop`, `RdcuCtlRelease`, the settings table); records 0014, 0016, 0018, 0020, 0022, 0023.

**The specifications.** EHCI 1.0 is cited by section as this repository's EHCI core cites it: 2.2.3 (`HCSPARAMS`, N_CC in bits 15:12), 2.3.1 (`USBCMD`), 2.3.8 (`CONFIGFLAG`), 2.3.9 (`PORTSC`), 4.2 (port routing), 4.3 (suspend and resume). USB 2.0, sections 11.14.2 and 11.23.1 (a hub's single and multiple transaction translators). The documents are not tracked; a statement below marked "to be checked against the text" is not yet read in them.

## 2. `CONFIGFLAG` at the stop of a controller with no companions (built; question 150)

**Before.** `EhciStop` halts the controller (`EhciHalt`) and, the halt seen, writes `CONFIGFLAG` 0, whatever `HCSPARAMS` says. `CONFIGFLAG` 0 routes every port to the companion controllers (EHCI 1.0, sections 2.3.8 and 4.2). A controller whose `HCSPARAMS` N_CC is 0 has no companions (section 2.2.3): QEMU's `usb-ehci` alone, and the chipsets whose root ports lead to a rate-matching hub. On it the write routes the ports to no controller; a later driver, or the firmware, finds them so (rdc-usb-windows' question 188).

**After.** The write is made only where N_CC is above 0 (`EHC.HasCompanions`, read at the start from `HCSPARAMS`, the field the core's port hand-off already uses in `ReleasePort`). A controller with none keeps `CONFIGFLAG` at 1, its ports with it, and the stop logs one line at `LOG_INFO`: `ehci: halted with no companion controller; CONFIGFLAG kept at 1, its ports unserved until the next start`.

**What it does not do.** Keeping the flag set does not keep the ports served: the controller is halted, its schedules off, so no transfer runs, and every device behind it, keyboards and mice included, is unserved until the controller is started again. A device stays connected to the controller's port rather than to no controller, and a start after the stop finds the ports routed to the EHCI as it left them; nothing else is promised. rdc-usb-windows' record 0015, section 5.3, already says that such a controller's stop, disable and uninstall leave no USB on its ports; this change does not alter that.

**What stays.** A controller with companions: as before, `CONFIGFLAG` 0 after the halt, the ports routed back to them. A halt not seen, or a controller marked removed: nothing written, `CONFIGFLAG` left as it was, the memory kept (records 0012, 0016). The start writes `CONFIGFLAG` 1 as before; a start after a stop that kept it at 1 writes 1 again.

**Where.** `src/ehci/hcehci.c`, `EhciStop`, its region of `scripts/arrival-usbnt/permitted-src.json` (record 0012's, widened by record 0016) widened again with this reason. No change to `src/include`.

**Tested.** `tests/host/test_ehci_stop.c`, its register model now with `HCSPARAMS` and `CONFIGFLAG` (section 8).

## 3. The SMBus revision given by the host (built; questions 151 and 152)

**Before.** For an ATI/AMD EHCI 1002:4396, `EhciChipFixes` sets the "disable async park" bit when the SMBus function 1002:4385 reads revision 10h-1Fh, 3Ah or 3Bh (record 0020, section 3.2). `EhciSmbusRev` finds that function by a scan of configuration space as discovery's, a function the host keeps from the core (`OS_PCI_ID_HIDDEN`, record 0014) passed over (record 0020, section 3.3). A Plug and Play host that hides every function but its own controllers, as rdc-usb-windows' `rdcuehci.sys` does until section 4 is built (its record 0015, section 3.3), hides the SMBus function too: the scan finds none, reads revision 0, and the SB700's fix is not made, the case record 0020, section 4.5, left open.

**The choice (question 151).**

- (a) **A value the host may answer through `OsGetConfig`** (recommended). The start asks one more name, only for a 1002:4396; a host that knows the revision (from its own view of the machine's functions, with which it decides what to hide) answers it, and no scan is made; a host that does not know the name answers the default it is given, and the scan runs as before. No change to `src/include`: `OsGetConfig` is a service every host of the interim seam already gives, and a host that answers no unknown name has nothing to do. Its cost: a name that a host which reads its settings from the registry would also take from a user, a value set wrongly there making or withholding the fix (the same reach as `RdcUsbDisableControllers`, which a user can already set).
- (b) A service of the interim seam, `OsPciFind(Vendor, Device, ...)`, which the host answers from its own list. It changes `usbos.h` (a record, every host of the seam updated: NT 3.1 to 4.0, the Windows 95 VxD, DOS and the WDM driver), for one read of one byte on one chip.
- (c) A service or setting of the contract (`rdcuhost.h`). The EHCI core is not on the contract yet; its move would carry the value as a pushed setting (below), not now.
- (d) No core change: a host that hides functions answers 1002:4385 truly. It works, but it is a rule every such host must know and keep, the core's scan of the whole space still runs, and nothing in the core states it.

**The name and its values (question 152).** `RdcUsbAmdSmbusRev`, in the form of the core's other names (`RdcUsb` and the subject). A value from 0 to FFh is the revision byte (offset 08h) of the first function 1002:4385 the host knows, 0 when the machine has none: taken as given, with no scan, and logged at `LOG_INFO` as `ehci: SMBus revision xx given by the host`. Any value above FFh is not an answer: the default the core passes, FFFFFFFFh, is such a value, so a host that returns the default unchanged leaves the scan as it was, logging nothing new. The name is asked once per start of a 1002:4396 and never for any other controller (1002:4386 is fixed whatever the SMBus says; the VT6212 reads its own revision).

**On the contract, later.** When the EHCI core moves onto `rdcuhost.h`, the value becomes an entry of the pushed settings table (`RDCU_SETTING`, record 0006, choice 15), with the same meaning; no change to the contract is made now.

**What stays.** Every host that does not answer the name: the same scan, the same reads in the same order (`tests/host/test_ehci_chip.c`'s earlier cases, unchanged, run on a host that does not know it). Any controller but a 1002:4396: nothing asked.

**Where.** `src/ehci/hcehci.c`, `EhciSmbusRev`, its region of `permitted-src.json` (record 0020's) widened with this reason. rdc-usb-windows' `rdcuehci.sys` answers the name from the function it reads before it hides it, in a change of its own; until it does, the scan's result there is as before (revision 0, the SB700 not fixed).

## 4. P1: a controller added to the core, and removed from it, by its host (design; question 153)

**Today.** `UsbInit` finds every controller by its scan, links companions, starts them by type and returns; `UsbShutdown` stops them all. `AddControllerAt` (`usbdisc.c`) still carries WINUSB 1.4's Plug and Play replacement (`Replace`: a stopped slot reused, even when the table is full), with no caller in `src/`; `USB_HC.Hot` marks a controller found after the start; `UsbReleaseController` frees one stopped controller. A Plug and Play host is handed one controller at a time and may lose one while the others run. rdc-usb-windows' first image hides every other function (`OS_PCI_ID_HIDDEN`) and restarts the core over the started set at each start and stop: every device behind every other controller is unplugged and enumerated again (its question 189).

**The choice.**

- (a) **Entries of the interim seam now** (recommended), in `usbnt.h`, each work context with no lock held, called by the host where its worker is not running a pass (from the worker itself, or with it held):
  - `USB_HC *UsbAddController(UCHAR Bus, UCHAR Dev, UCHAR Fn)`: the function's class and window read and its registers mapped as `AddControllerAt` does (the host answers `OsMapMmio` for that window from the resource it was given), the AMD-8111's rule of record 0020 applied here as in the scan (its section 3.4 noted that a host's own path must), published under the lock in a free or stopped slot, `Hot` set when the core has already started a controller, companions in the same device linked in both directions; NULL when refused.
  - `int UsbStartController(USB_HC *Hc)`: the controller's own start, as `StartType` makes it.
  - `int UsbStopController(USB_HC *Hc)`: the devices on its root ports detached and its `Stop` called, the part of `UsbShutdown` for one controller; `USB_ERR_DMAKEPT` as `UsbShutdown` answers it.
  - `UsbReleaseController` as it stands, then `UsbRemoveController(USB_HC *Hc)`: the slot unpublished under the lock and the `USB_HC` freed, refused while the controller is running or keeps its memory.
  `UsbInit` and `UsbShutdown` stay for the hosts that scan, written on the same pieces. Each entry maps to one of the contract's (`RdcuCtlCreate` and `RdcuCtlStart`, `RdcuCtlStop`, `RdcuCtlRelease` and `RdcuCtlDestroy`), so that the seams' convergence renames them rather than redesigns them.
- (b) Wait for the EHCI core's move onto `rdcuhost.h`, whose entries are already per controller. It waits for work not yet planned for the EHCI core, and rdc-usb-windows wants P1 before its exit.
- (c) Keep the hiding and the restart, as rdc-usb-windows' first image does, as a stated limit.

**What the record of the work must settle.** The table: today every walk of `UsbHcs` (the poll, the interrupt walk, `UsbXferRetained`, the worker) dereferences each slot below `UsbHcCount`, so a removed controller's slot stays published, stopped and released, until an add reuses it, or every walk learns to skip an empty slot; which, with a host test for each walk. The interrupt: a host that connects one interrupt per controller calls the core's handler for that controller, not `UsbInterruptAll`; whether an entry for one controller is needed. A companion stopped while its EHCI runs, and the reverse, on a host that serves both (DOS, NT 3.1 to 4.0, Windows 95). The device addresses (`USB_HC.AddrMap`, per controller) and the shared device table (`UsbDevs`): a removed controller's devices detached before its slot is given back.

**Tests.** A host test on the fake host: two EHCI controllers added one at a time, the second's start and stop leaving the first's devices attached and their transfers running; a removal refused while running or kept; a slot reused; each walk with a removed slot; the AMD-8111 refused.

## 5. P2: an EHCI whose companions another driver serves (design; question 154)

**What the core already does.** The EHCI core decides its port hand-off by `HCSPARAMS` N_CC alone (`ReleasePort`, `EHC.HasCompanions`), never by the companions in `UsbHcs`: a low-speed device (line state K) is handed over before the reset, a full-speed one after it (the port not enabled), by `PortOwner` (EHCI 1.0, section 4.2.2). `EhciPortStatus` reports a port another controller owns as `PS_OTHER_OWNER`, which `UsbPortPoll` passes over. The start does not wait for a companion; the stop's `CONFIGFLAG` 0 routes the ports to whatever serves the companions (section 2). `USB_HC.Ehci`, the link from a companion to its EHCI, is set only for companions the core itself serves, and only `UsbPortPoll` reads it, on a companion. So an EHCI started with N_CC above 0 and no companion in the core's table is driven correctly today, as rdc-usb-windows' first image read it on ME.

**The choice.**

- (a) **State it as a mode of the core, as it is, and hold it by host tests** (recommended): an EHCI whose `HCSPARAMS` names companions none of which is in `UsbHcs`; the core touches no other function and waits for none; low- and full-speed devices handed over as above, the port then `PS_OTHER_OWNER` and passed over until the device leaves and the port returns (section 4.2.2, to be checked against the text); the stop routes the ports back. No code change; a sentence in `hcehci.c`'s head comment and `src/common/README.md`.
- (b) A flag the host sets for such an EHCI. Nothing in the core would read it differently from (a).
- (c) Leave it unstated.

**Tests.** In `test_ehci_stop.c` or a test of its own: N_CC 2 and nothing else in `UsbHcs`, a low-speed and a full-speed connect handed over (the reset's order), the port then reported as another's and not enumerated, no configuration access but the EHCI's own, the stop's `CONFIGFLAG` 0.

### 5.1 The start beside another driver's companions

**What was read** (rdc-usb-windows, Windows 98 SE in an emulator, Windows' own driver on the UHCI companions, a keyboard and a mouse already set up by it when the EHCI starts). The emulator's HCRESET makes a connect change on the companions' ports. Windows' hub driver starts a port reset 15 to 27 ms later. Where `CONFIGFLAG` was written after that, the port was taken away during or shortly after that reset, and in four of those six starts one or both devices were never set up again: the hub driver retried for some 20 s and gave up. Where `CONFIGFLAG` came first, every start was good. In nine traced starts the time between the two writes was 4 to 259 ms, 7 ms or less in the three where `CONFIGFLAG` came first: memory for the schedules, waits that give the processor away, other threads. Moving `CONFIGFLAG` directly behind the reset, or the memory before it, made the failures fewer and did not end them.

By the text of EHCI 1.0 (section 2.3.8) the reset of a controller whose `CONFIGFLAG` is 0 already changes no routing, so a real controller should show this only where the flag was 1 before, as after a firmware that used the controller, for a device the flag's return to 0 gives to a companion.

**The start now.** The schedules' memory is made first, with the controller halted and its bus mastering off. A start cancelled meanwhile, or a controller gone or running again, ends there with no reset. Bus mastering goes on, directly before the reset and off again when the controller runs or the reset does not end. Then one hold of the controller lock holds a last look that the controller is there and halted, HCRESET, its end (up to 50 stalls of 10 us, none on a host with bounded segments; a slower one is waited for outside the lock, as before), the list bases, Run/Stop and `CONFIGFLAG`. The run is waited for and the host's step asked after that. `CONFIGFLAG` thus comes after Run/Stop, as section 4.1 has it, but before HCHalted is seen clear.

**A start that fails after it took the ports** gives them back: also one that was cancelled, since no stop follows a failed start, and one whose halt is not seen, whose memory is kept as before. Not a controller that is gone.

**Not covered.** The ports are still taken from devices another driver has set up, and each comes back later (0.4 to 1.8 s in nine traced starts) and is set up a second time. A hub driver that is resetting a port at the very moment of the start is still disturbed; the core cannot see it. A reset that takes longer than those stalls is waited for with the lock given up, and the ports are then taken late, as before. The lock keeps other threads away on one processor only, which Windows 95, 98 and ME have.

## 6. P3: suspend and resume of an EHCI controller (design; question 155)

**Today.** `HCD_OPS` has no suspend or resume; `USB_HC.Sleeping` and `USB_DEV.Sleeping` exist in the shared layer (`UsbPortPoll` passes over a sleeping controller and the companions of a sleeping EHCI), but no core sets them. A host answers a sleep state with the stop and a wake with a start: every device is enumerated again (rdc-usb-windows' question 170, its interim answer).

**The choice.**

- (a) **An appended `HCD_OPS` pair and the shared layer's retained devices** (recommended):
  - `int (*Suspend)(USB_HC *Hc)` and `int (*Resume)(USB_HC *Hc)`, appended after `Retained`, so a table without them reads NULL, which the shared layer answers by the stop and the start as today.
  - `UsbSuspendController(Hc)` and `UsbResumeController(Hc)` in `src/common`: the suspend sets `Hc->Sleeping` and each attached device's `Sleeping`, so that the poll neither detaches nor enumerates while it sleeps; the resume reads each root port again and keeps a device found connected and enabled where it was (its addresses, configuration and pipes kept), detaching any other, then clears the marks.
  - The EHCI suspend (EHCI 1.0, section 4.3, to be checked against the text): the schedules disabled and their status seen off, each enabled port suspended (`PORTSC` Suspend), Run/Stop cleared and the halt seen; `CONFIGFLAG` not written, so the ports stay with the EHCI; the frame list, the queue heads and the transfer descriptors kept; a halt not seen answers as the stop's does (`DmaKept`, records 0016, 0018).
  - The EHCI resume: the chip fixes made again (record 0020, section 4.4: the configuration bits may be lost in the sleep state); `CONFIGFLAG` read: 0, or the list base registers reading other than the core wrote, means the controller lost its state (its auxiliary power gone, section 2.3.8), and the resume falls back to the start, every device enumerated again; otherwise the list bases written back, Run/Stop and the schedules set, each suspended port resumed (`PORTSC` Force Port Resume, held for the time the specification gives, then cleared), and the ports read.
  - On the contract later: the same pair as `RdcuCtlSuspend` and `RdcuCtlResume`, which `rdcuhost.h` already declares.
  - UHCI and OHCI the same later (rdc-usb-windows' Phase 21), by their own records.
- (b) The stop and the start only, as a stated limit.

**What the record of the work must settle.** Transfers outstanding at the suspend (ended as cancelled, or held until the resume); a device that remote-wakes the controller; a companion that resumes first and sees a high-speed device at full speed while `CONFIGFLAG` is 0 (rdc-usb-windows' record 0015, section 5.4: the host's matter, read on a guest); how long the port resume is held and where the core sleeps for it.

**Tests.** The register model with port suspend and resume and a controller that keeps or loses its state across the sleep: a device kept with its pipes, a device removed during the sleep detached, a state lost falling back to the start, the chip fixes made at the resume, a halt not seen at the suspend.

## 7. P7: multiple transaction translators (design; question 156)

**Today.** The hub class sets `HubMtt` 0 for every hub (`usbhub.c`, the hub's attach) and never selects a hub's multiple-TT setting; the EHCI core keeps one `ETT` record and budget per hub (`TtFind` matches the hub, not the port). The queue head already carries the device's hub port (`TtPort`), and the Clear TT Buffer request already names the port when `HubMtt` is set (`usbhub.c`, record 0023). A multiple-TT hub is thus driven as a single-TT hub: correct, its periodic capacity for full- and low-speed devices that of one translator rather than one per port.

**The choice.**

- (a) **A record of its own, after sections 4 to 6** (recommended): at the hub's attach, a hub whose device descriptor's protocol is 2 and whose interface has the alternate setting for multiple TTs (USB 2.0, section 11.23.1, to be checked against the text) has that setting selected by `SET_INTERFACE` and `HubMtt` set, the attach falling back to single TT when the request fails; the EHCI core's `TtFind` matching the hub and the port where `HubMtt` is set, one `ETT` per port taken as split pipes are opened there (an `ETT` is about 650 bytes, allocated only for a translator with a split pipe on it, `TtTake`); the budget per translator as record 0022 has it. Whether the rate-matching hubs of Intel's chipsets report multiple TTs is read before it is relied on.
- (b) Single TT kept as a stated limit.

**Tests.** `test_sched_ehci.c`'s model with a hub of two translators: two full-speed interrupt endpoints on two ports placed against two budgets where one budget would refuse the second; the alternate setting selected; a hub whose request fails kept single-TT; Clear TT Buffer naming the port.

## 8. How sections 2 and 3 are tested

`tests/host/test_ehci_stop.c`: the model's `HCSPARAMS` names no companion (as before) or one; `CONFIGFLAG` is modelled with its writes counted. With none: the halt seen, `CONFIGFLAG` not written and still 1, the controller halted with both schedules off, the line logged once; a start and a stop after it the same. With one: `CONFIGFLAG` written 0. A halt not seen, with and without companions, and a controller marked removed: `CONFIGFLAG` left as it was. Reverting the change to an unconditional write fails three checks.

`tests/host/test_ehci_chip.c`: the host answers `RdcUsbAmdSmbusRev` or not. Given 3Bh while the function reads 40h: fixed, no scan, the function never read, asked once and logged once. Given 40h while it reads 3Bh: not fixed, no scan. Given 0 on a machine with none: not fixed, none of the 8,192 identity reads. Given 10h with the function kept by the host: fixed. Given 100h: not an answer, the scan made and the function found. 1002:4386 and the VT6212 never ask. Every earlier case runs on a host that does not know the name, unchanged. Removing the answer's use fails the new cases.

The results are in `docs/testing/ehci-proposals.md`.

## 9. Questions

Each with its options and the recommendation. Each is decided, not by the maintainers' own choice but under their standing instruction (maintainers: "If agent raises a question or you need to make a decision, you may take the recommended option and consult [an independent review] with it."): the recommended option taken, [an independent review] checking it and agreeing.

- **Q150. `CONFIGFLAG` at the stop of a controller with no companions** (section 2). (a) Kept at 1 where `HCSPARAMS` N_CC is 0, logged, the ports stated as unserved until the next start (recommended); (b) written 0 as before; (c) a setting. Decided: (a).
- **Q151. How a host gives the SMBus revision** (section 3). (a) A value the host may answer through `OsGetConfig`, the scan kept as the fallback (recommended); (b) a service of the interim seam that finds a function; (c) the contract, when the EHCI core moves; (d) no core change, the host answering 1002:4385 truly. Decided: (a).
- **Q152. Its name and values** (section 3). (a) `RdcUsbAmdSmbusRev`, 0 to FFh an answer (0: none), any other value not one, FFFFFFFFh the default (recommended); (b) another name the maintainers give. Decided: (a), a name the maintainers may change.
- **Q153. P1, a controller added and removed by its host** (section 4). (a) Entries of the interim seam now, shaped on the contract's per-controller entries (recommended); (b) wait for the EHCI core's move onto the contract; (c) the hiding and restart as a stated limit. Decided: (a), by a record of its own before code.
- **Q154. P2, companions served by another driver** (section 5). (a) Stated as the mode the core already has, held by host tests (recommended); (b) a flag the host sets; (c) left unstated. Decided: (a).
- **Q155. P3, EHCI suspend and resume** (section 6). (a) An appended `HCD_OPS` pair with the shared layer's retained devices, the start as the fallback when the controller lost its state (recommended); (b) the stop and start as a stated limit. Decided: (a), by a record of its own before code.
- **Q156. P7, multiple transaction translators** (section 7). (a) By a record of its own after P1 to P3: the multiple-TT setting selected, one budget per port (recommended); (b) single TT as a stated limit. Decided: (a).
