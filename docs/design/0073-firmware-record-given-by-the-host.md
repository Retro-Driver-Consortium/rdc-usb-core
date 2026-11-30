# 0073: a controller started with the firmware's record given by its host, and the xHCI take-over keeping the SMI on OS ownership change (contract 0.25)

Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). Written before its code; nothing is built and nothing was run for it. Its questions 1488 to 1493 are decided under the maintainers' standing instruction, each by its recommended option, not the maintainers' own choice; [an independent review] agreeing with each. The words in brackets stand in for a name in the instruction as given. Question 1491 carries the maintainers' own answer to question 1285's change (maintainers: "Yes, when built").

**What asks for it.** rdc-usb-function-drivers's design record 0049 (Windows 95, 98, 98 SE and ME started from a USB disk), section 13: on firmware whose INT 13h fails under Windows, a static VxD of that repository, `RDCUMSBV.VXD`, takes this project's controllers at its `Device_Init`, with its own polled build of these cores, serves the boot disk, and hands each controller to rdc-usb-windows's WDM controller driver at that driver's take-over notice, with no hand-back to the firmware between the two owners (its section 13.5, question 1144). The second owner's core then takes a controller the first owner already took. What its hand-back at shutdown (`RdcuCtlBiosReturn`) does then differs by type (section 1.1), and in every type it puts back the PCI Command register as the first owner left it, not as the firmware did. Record 0049, section 13.5, step (4), asks that the first owner's record of what the firmware had travel to the second owner's core. Its section 6 asks, for xHCI, that the take-over keep the SMI on OS ownership change, so that the firmware takes the controller back at the hand-back as WINUSB's does; question 1285 (record 0061, section 11) kept the take-over as it was, and the maintainers answered that the change is to be made with this build.

**Its numbers.** Record 0073 and questions 1488 to 1495 (the next free after core-step11's 1478 to 1487 in every branch read); 1494 and 1495 are not used. Contract minor 0.25, after record 0072's 0.24.

**Its base.** rdc-usb-core `dev` at `24a030a7`, contract 0.24. Line numbers are that commit's.

**What was read.** `src/include/rdcuhost.h`: the version (99), `RDCU_START` (640-666), `RdcuCtlStart`'s rule on a smaller `Size` (1388-1398), the hand-back's outcomes and `RdcuCtlBiosReturn` (1557-1605). `src/include/usbnt.h`: `USB_BIOS_STATE` (619-640), `USB_HC.Bios` (709). `src/common/rdcuctl.c`: the start's `Size` check (102) and its copy of `PciCommand` into `Bios.PciCmd` and `CmdValid` at every start (129-130). The take-overs: `UhciStartUp` (`src/uhci/hcuhci.c` 304-325, `Owed` set only where `LEGSUP` bits 4:0 read set, 320-321), `OhciStartUp` (`src/ohci/hcohci.c` 446-513, `Owed` only where InterruptRouting read set, 512-513), `EhciHandoff` (`src/ehci/hcehci.c` 656-723, `Owed` wherever the capability is found, 681-682, the SMI on OS Ownership Change kept, 707-717), `xhciBiosHandoff` (`src/xhci/xhci_init.c` 616-721, every SMI enable cleared, around 688-713). The xHCI adapter: its start's `Size` check (`src/xhci/xhci_adapt.c` 1349), its copy of `PciCommand` at every start (1378-1379), `BiosOwed`, `BiosCap` and `BiosOpOffset` set where USBLEGSUP reads OS Owned after the take-over (1447-1461), its hand-back (around 3300-3370: from `BiosOwed`, the outcome by the live `USBLEGCTLSTS` bit 13); `src/xhci/xhci_adapt.h` 164-184. `docs/design/0043-bios-hand-back.md`, sections 3 to 5. The roadmap's question 1285.

## 1. What changes, in short

### 1.1 What a second owner does today, by type

| Type | The second owner's take-over finds | Its hand-back today | What is wrong |
|---|---|---|---|
| UHCI | `LEGSUP` bits 4:0 clear (the first owner wrote `8F00h`) | `RDCU_BIOS_NOT_ACQUIRED`, nothing written | the firmware's `USBPIRQDEN` never written back; the controller not reset by the hand-back |
| OHCI | InterruptRouting clear | `RDCU_BIOS_NOT_ACQUIRED` | the firmware never offered the controller again |
| EHCI | the capability (OS Owned set, BIOS Owned clear) | owed: hands back, the outcome by the live SMI enable, which both owners kept | the PCI Command register put back as the first owner left it |
| xHCI | USBLEGSUP with OS Owned set | owed (`BiosOwed`): hands back, the outcome by the live bit 13, which today's take-over cleared | the PCI Command register as the first owner left it; the firmware not notified (bit 13 cleared) |

### 1.2 The changes

- **A record a host can read and give** (section 2): `RDCU_BIOS_RECORD`, `RdcuCtlBiosRecord` (section 3) and one member appended to `RDCU_START`, `Firmware` (section 4).
- **A start given a record** takes its obligation and its PCI Command register in place of what its own take-over and its host's `PciCommand` would give, and keeps them over every later start (section 4).
- **xHCI's take-over keeps the SMI on OS Ownership Change** as the firmware had it, as EHCI's does (section 5); so in both, the live enable at the hand-back is still the firmware's, the first owner and the second having kept it.

Nothing else of the take-over or the hand-back changes.

## 2. The record (question 1488)

```
typedef struct RdcuBiosRecord {
    RDCU_U32    Version;        /* RDCU_CONTRACT_VERSION of the core that filled it */
    RDCU_U32    Size;           /* sizeof(RDCU_BIOS_RECORD) */
    RDCU_PCI_ID Id;             /* the controller it was taken from */
    RDCU_U32    Owed;           /* taken from the firmware and not yet relinquished, 0 or 1 */
    RDCU_U32    Offered;        /* OHCI: OwnershipChangeRequest written, no answer seen, 0 or 1 */
    RDCU_U32    CmdValid;       /* PciCmd read before any write of the first owner's, 0 or 1 */
    RDCU_U32    PciCmd;         /* the PCI Command register as the firmware left it */
    RDCU_U32    Legsup;         /* UHCI: LEGSUP as the firmware had it */
    RDCU_U32    Reserved[3];    /* 0 */
} RDCU_BIOS_RECORD;
```

**(a) Recommended:** this type: the obligation and what the hand-back writes back that the second owner cannot read again. The EHCI and xHCI SMI enable is not in it: both take-overs keep it (section 5), so the hand-back reads the firmware's own value from the controller. `Saved`, `Acquired`, `Returned` and `Outcome` are one core's report and do not travel. **(b)** `USB_BIOS_STATE` itself in the contract: carries the per-start state and `usbnt.h`'s layout into every host, and has no form for the xHCI adapter's own fields. **(c)** No record: UHCI and OHCI never handed back on such a system, and every type's PCI Command register the first owner's.

**Where each core keeps what the record carries.** The shared layer's cores (UHCI, OHCI, EHCI): `USB_HC.Bios` (`Owed`, `Offered`, `CmdValid`, `PciCmd`, `Legsup`), with one member appended, `Given` (section 4). The xHCI adapter: `XHCI_ADAPT_CTL`'s `BiosOwed`, `PciCommand` and `PciCommandValid`, with three members appended, `BiosTaken`, `BiosGiven` and `BiosCmdGiven` (section 4); `Legsup` and `Offered` are 0 for xHCI.

## 3. Reading the record (question 1489)

`RDCU_STATUS RdcuCtlBiosRecord(RDCU_CTL *ctl, RDCU_BIOS_RECORD *out)`: work context; the controller started at least once in this run (else `RDCU_E_REFUSED`, nothing written; a null `out` `RDCU_E_PARAM`); it fills `out` and changes nothing. From the shared layer: `Owed`, `Offered`, `CmdValid`, `PciCmd` and `Legsup` of `USB_HC.Bios`. From the xHCI adapter: `Owed` set where `BiosOwed` or `BiosGiven` is set (a debt taken with a record and not yet relinquished counts, decoded or not), `CmdValid` and `PciCmd` from `PciCommandValid` and `PciCommand`. **(a) Recommended:** read by the first owner after its stop and its release and before its `RdcuCtlDestroy`; the first owner's core instance is then destroyed, and record 0041's removal frees the `USB_HC` (or the adapter's object) and the obligation with it, so the obligation is never held by two cores at once (a removed controller is never handed back, record 0043, section 6). The record says nothing of the controller's memory: what the first owner's schedules held stays its own (record 0049, section 13.5). **(b)** A call that moves the obligation, clearing it in the first core as it fills the record: the destruction already ends it, and a move that fails half-way would leave it in neither. **(c)** Read at any time, the first owner still running: the second owner would start from a record its first owner may still change.

## 4. A start given a record (questions 1490 and 1492)

**The member.** `RDCU_START.Firmware`, a pointer to an `RDCU_BIOS_RECORD`, appended; 0 as every host gives today. The contract's rule stands: a start whose `Size` is smaller than the `RDCU_START` the core was built with is refused, nothing touched (`rdcuhost.h` 1393-1395; `rdcuctl.c` 102; `xhci_adapt.c` 1349). So a host built against 0.24 is refused by a 0.25 core, as by any later one; every host is rebuilt against 0.25 with `Firmware` 0, and only `RDCUMSBV.VXD`'s partner gives one.

**Question 1490, how it is taken.** **(a) Recommended:** at a start whose `Firmware` is not 0 and whose controller has taken no record yet, the core checks the record (question 1492) and, if it holds, takes it, before its take-over:
- the shared layer: `Bios.Owed |= Owed`, `Bios.Offered = Offered`, `Bios.Legsup = Legsup`, `Bios.Noted = 1` (so no later take-over writes `Saved` and `Legsup` again), and, where `CmdValid`, `Bios.PciCmd = PciCmd`, `Bios.CmdValid = 1`; `Bios.Given = 1`;
- the xHCI adapter: `BiosTaken = 1` whatever the record holds (the marker that a record was taken, so a second is refused even when its flags were all 0); where `CmdValid`, `PciCommand = PciCmd`, `PciCommandValid = 1`, `BiosCmdGiven = 1`; `BiosGiven = Owed`, cleared only with `BiosOwed` when the controller is relinquished.

**Kept over every later start.** Today each start copies `RDCU_START.PciCommand` into the controller's state (`rdcuctl.c` 129-130; `xhci_adapt.c` 1378-1379). With `Bios.Given` (shared layer) or `BiosCmdGiven` (xHCI) set, those copies are not made: the firmware's value stays for the hand-back whatever later starts the host makes without one. `Owed` stays as record 0043 has it, cleared only when the controller is relinquished.

**xHCI's obligation and its registers.** The adapter's hand-back writes through `BiosCap` and `BiosOpOffset`, which only a start whose take-over decoded the controller sets (`xhci_adapt.c` 1447-1461). The second owner's take-over finds OS Owned set (the first owner's), so a start that reaches it sets `BiosOwed` and the offsets as today, record or not; `BiosGiven` says the debt is the firmware's and not only the second owner's. A start given a record that fails before its decode leaves the debt in `BiosGiven` with no offsets: the hand-back then answers `RDCU_E_REFUSED` with outcome `RDCU_BIOS_REFUSED`, nothing written, logged at `LOG_ERR` (`bios: owed to the firmware, the controller not decoded; not handed back`), never `RDCU_BIOS_NOT_ACQUIRED`, which would tell the host nothing is owed; a later start that decodes the controller sets the offsets and `BiosOwed`, and the hand-back is made. Nothing is written through offsets no start of this core decoded.

The take-over then runs as now, its `Acquired` as it reads; the hand-back of record 0043 runs from `Owed` with the record's `PciCmd` and `Legsup`. **(b)** A separate call before the start: one more state to order against the start and discovery. **(c)** Taken only at the first start, later starts' `PciCommand` copied as now: a stop and start of the second owner before the shutdown would put the first owner's value back at the hand-back.

**Question 1492, a record that does not hold.** **(a) Recommended:** taken only when its `Size` is at least the 0.25 size, its `Id` is the controller's as `RdcuCtlCreate` was given it (vendor, device, class and revision; the contract carries no bus address, so which controller a record belongs to is the host's to keep, by its own record of the controller's location), its `Reserved` words are 0 and its flags 0 or 1, and, for a class other than UHCI, its `Legsup` 0; otherwise ignored, logged at `LOG_ERR` (`bios: a firmware record malformed or for another kind of controller, ignored`), the start going on as with none. A record whose `Owed` is 0 is taken (the first owner had nothing to give back; its `PciCmd` still counts). A second record, at a start after one was taken (`Bios.Given` in the shared layer, `BiosTaken` in the xHCI adapter, whatever the first record held), is ignored and logged. **(b)** The start refused on a record that does not hold: the controller lost for a mismatch the hand-back can live without. **(c)** Taken unchecked: a record of another kind of controller would write its `PciCmd` and `Legsup` into this one at the hand-back.

## 5. xHCI: the SMI on OS ownership change kept (question 1491)

**(a) Recommended,** the maintainers' answer to question 1285's option (b) (maintainers: "Yes, when built"): `xhciBiosHandoff`'s write of `USBLEGCTLSTS` keeps bit 13 (SMI on OS Ownership Enable, xHCI 1.2, section 7.1.2) as it read it in that same read-modify-write, every other enable in 15:0 cleared and the status bits 31:29 acknowledged as now, as `EhciHandoff` keeps the same enable (`hcehci.c` 707-717). No copy of the enable is made: the bit is left where the firmware set it, so a second owner's take-over, keeping it the same way, leaves the firmware's choice in the controller, and the adapter's hand-back, which reads the live bit after its reset (record 0043, section 5.4: the reset before the offer, nothing written after the OS Owned write), asks the firmware by it (`RDCU_BIOS_NOTIFIED`) exactly as EHCI's does. A firmware that changes the enable while it services the take-over's ownership SMI leaves its own new value, which the hand-back then follows: the firmware's latest choice, not a copy the core would have to keep up to date. **What it costs:** while the controller is the core's, a write of OS Owned raises the firmware's SMI; the core writes it only at the take-over and the hand-back, both already moments the firmware is told of, as on EHCI. **(b)** As now, every enable cleared (question 1285's (a)): the firmware never takes an xHCI controller back without a power-on self-test. **(c)** The enable set by the core whatever the firmware had: asks an SMI of a firmware that did not want one.

## 6. Who uses it

- `RDCUMSBV.VXD` (rdc-usb-function-drivers, record 0049): reads the record of each controller it hands over and passes it through its link; its build of these cores carries section 5's change, so the enable it leaves is the firmware's.
- rdc-usb-windows's controller drivers (`rdcuxhci.sys`, `rdcuehci.sys`) on VMM systems: give the record they are passed as `RDCU_START.Firmware`; elsewhere 0. Their part is that repository's record.
- rdc-usb-dos: rebuilt with `Firmware` 0, otherwise unchanged.

## 7. How it is checked (question 1493)

**(a) Recommended:** host tests in `tests/host` over the fake controllers the hand-back's suites already use (record 0043, section 10), for each controller type:
- **today's second owner, no record:** a first core takes the controller from a fake firmware, is stopped, released and destroyed; a second core started with no record hands back as section 1.1's table says (UHCI and OHCI `RDCU_BIOS_NOT_ACQUIRED`; EHCI and xHCI owed, the PCI Command register the first owner's);
- **with the record:** the first core's record read before its destruction; the second core started with it hands back as if it had taken the controller from the firmware: UHCI reset and `LEGSUP` written `8F00h` then `Legsup & 2000h`, OHCI's re-entry, EHCI and xHCI `RDCU_BIOS_NOTIFIED` where the fake firmware's enable is set and `RDCU_BIOS_SILENT` where not, the PCI Command register put back from the record's `PciCmd`;
- **kept over restarts:** the second core stopped and started again with a different `PciCommand` and no record, then handed back: the record's value is put back;
- **xHCI, a failed decode:** a start given a record that fails before its decode: the hand-back answers `RDCU_E_REFUSED` with `RDCU_BIOS_REFUSED`, nothing written, and `RdcuCtlBiosRecord` still says `Owed`; a later decoding start hands back;
- **a record of all zero flags:** taken (its marker set), and a second record at a later start refused;
- **refused records:** another controller's `Id`, a short `Size`, non-zero `Reserved`, a flag of 2, a non-zero `Legsup` on a non-UHCI controller, and a second record at a later start, each ignored and logged;
- **the start's size:** a 0.24-sized `RDCU_START` refused, nothing touched, as the contract has it;
- **xHCI's take-over:** bit 13 kept as read and every other enable cleared; a fake firmware that changes the enable during the ownership SMI, and the hand-back's outcome following the live value;
- altered copies of each rule caught by the suite; record 0043's models given the second owner.

The Windows USB-boot guest readings belong to release 2 (roadmap questions 1569 and 1570, task 2.12). The guest readings are record 0049's (its R4 to R6, the hand-back at "Restart in MS-DOS mode" and "It's now safe"). **(b)** The guest readings alone: a fake firmware is the only place every outcome is seen.

## 8. Questions

Roadmap questions 1488 to 1493, in `docs/roadmap.md` (by this branch's fragment): 1488 (section 2), 1489 (section 3), 1490 and 1492 (section 4), 1491 (section 5), 1493 (section 7).
