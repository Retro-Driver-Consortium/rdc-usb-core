# 0012 - The interrupt a core claims, and a controller that reads all ones

**Status: Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). The blanket agreement for existing records applies (roadmap, "Decided").** It changes the behaviour of `src/ehci/hcehci.c`, `src/uhci/hcuhci.c`, `src/ohci/hcohci.c` and `src/xhci-interim/hcxhci.c`, each as regions of `scripts/arrival-usbnt/permitted-src.json` with their reasons, following records 0009 and 0010, and of `src/common/usbxfer.c` by one edit of `scripts/arrival-usbnt/ranges.json`. `candidate/usbnt` keeps WINUSB 1.4's text unchanged.

## What this record is

Two faults inherited from WINUSB 1.4 (its NT line, as it stood at 1.3), raised by other work, read here against the code and the specifications:

- **A. Which interrupt a core claims.** Each core's `Interrupt` operation (`src/include/usbnt.h` 275) tells its host whether the controller raised the interrupt ("ours") and acknowledges it. On a level-triggered line shared with another device, a core that claims an interrupt that is not its own can keep the other device from being served, and one that does not acknowledge what holds its line asserted keeps the line asserted. EHCI's handler was reported to claim status bits that `USBINTR` does not enable and never to acknowledge Interrupt on Async Advance; the other three are read the same way.
- **B. A controller that reads all ones.** When a controller is removed, powered off or has its decoding disabled, its registers read all ones. The UHCI core was reported to log "uhci: controller error ffff" at every poll for as long as that lasts and never to conclude that the controller is gone; the other three are read the same way.

**What changes.**

- **The handlers.** EHCI: claims and acknowledges only the causes enabled in `USBINTR` (named once, `STS_INTR`, for the start and the handler), and never touches Interrupt on Async Advance, which the unlink wait owns. UHCI: claims the transaction causes only with interrupts on, and the two fatal errors always. xHCI: claims on Interrupter 0's Interrupt Pending with its Interrupt Enable, not on `USBSTS.EINT` or `HSE`, and reads `IMAN` back after clearing `IP`; the poll logs and acknowledges a host system error. OHCI: its claim is right and kept; a controller marked removed is no longer read. A fatal error an EHCI, UHCI or OHCI handler acknowledges is kept for the poll to log.
- **A controller that reads all ones.** In all four, the poll reads the controller's status register first and takes all ones for a controller that is gone: it sets `Hc->Removed`, as a removal sets it, logs one line, and reads the controller no more. From then on the mark is authoritative, whatever the registers read later: each core's root ports read empty without a register read, so the worker removes every device behind the controller; `UsbSubmit` refuses a transfer to it; its stop, release, unlinks, cancels and pipe resets touch no register of it, the release keeping its memory; an xHCI command tests the mark under the lock the poll sets it with, and a command already waiting is woken to fail.

**What stays.** The interface of the controller operations, the seam (`src/include/usbos.h`), the contract's header text, the shared layer but for `UsbSubmit`'s test, the unlink wait of record 0010, `candidate/usbnt` and the mirror.

Line numbers are those of `src/` at rdc-usb-core `41a6d82` unless WINUSB 1.4's are named ("USBNT", `src/` of WINUSB 1.4 (its NT line, as it stood at 1.3) at `bf571d257a2d3527edfa154f171f9290072ec799`, as `candidate/usbnt` holds it).

## The specifications read

Fetched to a folder outside the repository and read for this record; none is tracked:

- EHCI 1.0: `ehci-r10.pdf`, Revision 1.0, 1,108,693 bytes, SHA-256 `c58e21fc633794eaef2832e440ade26fbeaa79b33ca6d081ad28a54b53057f11` (the copy record 0010 names).
- UHCI 1.1: `uhci11d.pdf`, Revision 1.1, 524,648 bytes, SHA-256 `ce6e77ffbb03e320a4407424d3f485a6cb450b20fde4185a6c67ef808ec223c2` (record 0010's).
- OHCI 1.0a: `hcir1_0a.pdf`, Release 1.0a, 686,057 bytes, SHA-256 `588a27e934e3fd17ade596321d482ffb2269db17576293cd646065abd59f2a98` (record 0010's).
- xHCI 1.2: `extensible-host-controller-interface-usb-xhci.pdf`, Revision 1.2, 6,075,633 bytes, SHA-256 `9257ca24f34bff08e6020623f707c788ca0f0df657aa713309ff489a68b1731e`, Intel's copy of that revision (Intel no longer serves it; the revision record 0011 cites). Page numbers are those it prints.

## A. The interrupt each core claims

### A.1 What a handler owes a shared line

The host calls the operation from its interrupt handler. The NT host (rdc-usb-windows `src/nt/ntmain.c` at its commit `b09f9f7`, `Isr` 100-111) calls it for the controller whose line was raised, queues its deferred call to `UsbPollAll` when the answer is "ours" and returns that answer to NT; it connects each controller's line level-sensitive and shared (`ConnectInterrupts` 113-144, `IoConnectInterrupt` with `LevelSensitive`, `TRUE`), and only when `RdcUsbUseInterrupts` is set (218-219). `UsbInterruptAll` (`src/common/usbxfer.c` 173-185) asks every running controller, for a host with one handler for all.

So, for each core: "ours" exactly when the controller is asserting its line, that is, when a status bit that raises the interrupt by its specification, with the enables the core has set, is set; that cause acknowledged, so that the line deasserts; and nothing else written, since a status bit that raises no interrupt belongs to whatever polls it. Two ways to fail on a shared level-triggered line:

- **"Ours" for a cause that is not acknowledged:** the line stays asserted by the other device, and a host whose dispatch of a level-triggered shared line stops at the first handler that claims (NT's, by its documented behaviour for level-sensitive shared vectors; NT's source was not read) calls the core's handler again and again and never the other device's: an interrupt storm. If the cause is acknowledged, the cost is one more pass of the dispatch.
- **"Not ours" while the controller asserts its line:** nothing acknowledges it, and the line stays asserted: a storm.

On a host with one processor, a storm at the device's level also keeps the worker, at the lowest level, from running at all.

**The removal mark and the handler.** `Hc->Removed` is written by the poll, which runs under the seam's lock (`UsbPollAll`, `usbxfer.c` 140-158); the handlers read it without the lock, and on NT the lock is a spin lock taken at DISPATCH_LEVEL, which does not exclude the interrupt handler. So a handler running as the poll sets the mark can read it clear and read the controller's registers once more: it reads all ones and answers "not ours", or, if the registers answer again, claims and acknowledges an enabled cause once. Nothing is freed on the paths this record adds (a removed controller's release keeps its memory, B.4), so a stale read touches only registers, never freed memory. `XhciCommand`'s test of the mark is made under the lock (B.4).

### A.2 EHCI

**What the specification says.** EHCI 1.0, section 2.3.3 (`USBINTR`, pages 22-23): "When a bit is set and the corresponding interrupt is active, an interrupt is generated to the host. Interrupt sources that are disabled in this register still appear in the USBSTS to allow the software to poll for events." Sections 4.15.2.1 to 4.15.2.3 (pages 117-118): Port Change Detect, Frame List Rollover and Interrupt on Async Advance raise a hardware interrupt only if their enable is set; a Frame List Rollover is set every 1,024 ms with a 1,024-entry frame list (4.15.2.2). Section 4.15 (page 115): the handler reads `USBSTS` and acknowledges by writing ones to the status bits; "The only reliable method software should use for acknowledging an interrupt is by transitioning the appropriate status bits in the USBSTS register ... from a one to a zero." Section 4.8.2 (page 73): software may reuse a removed queue head "after it observes the Interrupt on Async Advance status bit is set to a one, following assertion of the doorbell", and "should acknowledge the Interrupt on Async Advance status ... before using the doorbell handshake again".

**What the core enables.** `EhciStart` writes `USBINTR` 0 before the reset (392) and `STS_USBINT | STS_ERR | STS_HSE` with interrupts on, 0 with them off (435; WINUSB 1.4 413).

**What the handler did** (`EhciInterrupt`, 1172-1186; WINUSB 1.4 1153-1167): "ours" when any of `USBINT`, `USBERRINT`, `HSE`, `PCD`, `IAA` or `FLR` is set; it then acknowledged all of them but `IAA`. Three of the six raise nothing (`PCD`, `FLR`, `IAA` are never enabled), and `IAA` is never acknowledged there:

- `IAA` is set from the controller's answer to the doorbell until `AsyncWaitAdvance` acknowledges it (190-201: the doorbell rung at 196, the wait polling `USBSTS.IAA` at 199, the acknowledgement at 200; WINUSB 1.4 162-179). The wait runs in the worker, which stalls and, since record 0010, sleeps, while it waits; `QhUnlink` releases the lock before it (220-243). After a wait that timed out, the acknowledgement at 200 comes before the answer, and a late answer leaves `IAA` set until the next unlink clears it before ringing (195). In that time the handler claims every interrupt of the line: on a shared line another device's request is never served, and on one processor the worker that would clear `IAA` does not run. This is the storm of A.1.
- `PCD` and `FLR` are claimed although they raise nothing; they are acknowledged, so the cost is one more pass of the dispatch per event (an `FLR` a second), and the acknowledgement takes them from the poll, which with interrupts off reads and acknowledges `PCD` itself (1160-1164).

With interrupts off the handler claimed whatever of `USBINT`, `USBERRINT`, `PCD`, `FLR`, `IAA` or `HSE` was set, all raising nothing; the NT host connects no handler then, so this is reached only on a host that does.

**The options.**

- **E1. Claim and acknowledge only the causes enabled in `USBINTR`; `IAA` left to the unlink wait (adopted for the work).** No change to the doorbell's handshake: the waiter polls and acknowledges `IAA` as before. `PCD` and `FLR` stay set with interrupts on, read by nothing; the root ports are polled by their `PORTSC` change bits (`EhciPortStatus` 483-502), not by `PCD`.
- **E2. Enable `IAA` and have the waiter wait for the interrupt:** the handler acknowledges `IAA` and signals the waiter. The wait of record 0010 becomes a wait on an event set at interrupt level, which the seam does not provide (`OsEventSet` is not stated to be callable at interrupt level), and with interrupts off it must still poll.
- **E3. The handler acknowledges `IAA` and records it in the controller's state, the waiter reading the record or the register:** a second path to one handshake, with its own race at the acknowledgement before the next doorbell.

**The change (E1).** `STS_INTR`, the three enabled causes, defined beside `STS_ACK_MASK`; `EhciStart` writes `USBINTR` from it; `EhciInterrupt` returns "not ours" with no register access when interrupts are off or the controller is marked removed, and otherwise claims `USBSTS & STS_INTR` and acknowledges exactly that, in one write. A host system error it acknowledges is kept in the controller's state (`EHC.Fatal`) and logged by the next poll (question 2); nothing restarts the controller, which halts on it (section 4.15.2.4). Regions: `hcehci.c` WINUSB 1.4 38, 100, 413, 1130-1142 (the poll's log) and 1158-1165.

### A.3 UHCI

**What the specification says.** UHCI 1.1, section 2.1.3 (`USBINTR`, page 14): four enables (Timeout/CRC, Resume, IOC, Short Packet); "Fatal errors (Host Controller Processor Error-bit 4, USBSTS Register) cannot be disabled by the host controller. Interrupt sources that are disabled in this register still appear in the Status Register to allow the software to poll for events." Section 4 (page 35): "All transaction-based sources are maskable"; sections 4.2.2 and 4.2.3 (page 37): the host controller process error and the host system error each signal a hardware interrupt that "cannot be disabled through the Interrupt Enable register". Section 2.1.2 (pages 13-14): `USBSTS` bits 0 to 4 are those causes, bit 5 `HCHalted` a state, bits 15:6 reserved.

**What the core enables.** `UhciStart` writes `USBINTR` 0 (186, 218) and, with interrupts on, `000Fh` (229-232; WINUSB 1.4 230): all four.

**What the handler did** (`UhciInterrupt`, 823-837; WINUSB 1.4 the same lines): "ours" for any of `USBSTS` 4:0, all acknowledged. With interrupts on that is exactly the set that can raise the line: right. With interrupts off (`USBINTR` 0) the three transaction and resume causes raise nothing but were claimed and acknowledged: one more pass per event on a host that connects the handler then (the NT host does not).

**The change.** "Ours" for `USBSTS` 4:0 with interrupts on, for the two fatal errors alone with them off; exactly those acknowledged; a fatal one kept (`UHC.Fatal`) for the poll to log (question 2); a controller marked removed not read. Regions: `hcuhci.c` WINUSB 1.4 110, 802-813 (the poll's log) and 827-835.

**A transient false claim, inherited.** `UhciStop` (254-264) writes `USBINTR` 0 before it clears `Running`, while the mode stays "interrupts on": a handler running in that window claims and acknowledges a transaction cause that no longer raises the line. It is acknowledged, so it costs one pass; not changed.

### A.4 OHCI

**What the specification says.** OHCI 1.0a, section 6.5 (page 105) and 7.1.5 (page 115): an interrupt is requested on the host bus when `MasterInterruptEnable` is set and a bit of `HcInterruptStatus` is set with its enable. Section 7.1.4 (pages 113-114): a 1 written to a status bit clears it. Section 4.4.2.3 (page 35): after writing its done head to `HccaDoneHead` the controller sets `WritebackDoneHead` and does not write the next list "until the Host Controller Driver has cleared the WD bit".

**What the core enables.** With interrupts on, `MasterInterruptEnable`, `WritebackDoneHead` and `UnrecoverableError` (334-336; WINUSB 1.4 295); none with them off, every enable and status having been cleared at 323-324.

**What the handler does** (`OhciInterrupt`, 1023-1044; WINUSB 1.4 928-949): reads `HcInterruptStatus` and returns "not ours" on all ones; reads `HcInterruptEnable` and masks the status with it; "ours" for any of bits 6:0 that remain; on `WritebackDoneHead` writes 0 to `HccaDoneHead`; acknowledges exactly the bits it claimed. The claim is right: every enabled cause is acknowledged once and nothing not enabled is claimed or written. With interrupts off nothing is enabled, so it never claims, but it still reads the two registers (unlike the EHCI and xHCI handlers, which read nothing then). The done head is discarded rather than processed because the core takes completion from each ED's head and its TDs (`CheckEd`), not from the done queue (record 0009, question 6).

**A transient false claim, inherited.** `MasterInterruptEnable` itself is not tested. `OhciStop` (367-377) disables it (374) before it clears `Running` (376): a handler running in that window claims and acknowledges an enabled cause that no longer raises the line. It is acknowledged, so it costs one pass; not changed.

**The change.** The handler reads nothing of a controller marked removed and answers "not ours"; an `UnrecoverableError` it acknowledges is kept (`OHC.Fatal`) for the poll to log (question 2). Regions: `hcohci.c` WINUSB 1.4 113, 910-911 (the poll's log), 933 and 947.

### A.5 The interim xHCI core

**What the specification says.** xHCI 1.2, section 5.4.2 (`USBSTS`, pages 397-398): `EINT` "The xHC sets this bit to '1' when the Interrupt Pending (IP) bit of any Interrupter transitions from '0' to '1'"; "Software that uses EINT shall clear it prior to clearing any IP flags"; "The EINT flag does not generate an interrupt, it is simply a logical OR of the IMAN register IP flag '0' to '1' transitions. As such, it does not need to be cleared to clear an xHC interrupt." `HSE`: the controller clears Run/Stop and, "If the HSEE bit in the USBCMD register is a '1', the xHC shall also assert out-of-band error signaling to the host": not the interrupt line. Section 4.17.3 (pages 293-294): with pin interrupts, once INTx# is asserted "it remains asserted until the device driver clears the Interrupt Pending (IP) flag". Section 5.5.2.1 (`IMAN`, page 425): `IP` is written 1 to clear; `IE` "specifies whether the Interrupter is capable of generating an interrupt"; a note that a read may be needed to guarantee that the write has been flushed from posted buffers. Section 4.17.5 (pages 295-296): `IP` rises only while Event Handler Busy is 0; "If MSI or MSI-X interrupts are enabled, IP shall be cleared to '0' automatically when the PCI Dword write generated by the Interrupt assertion is complete"; "If PCI Pin Interrupts are enabled then, IP shall be cleared to '0' by software." Section 5.5.2.3.3 (`ERDP`, page 428): `EHB` is set with `IP` and cleared by software when it writes the dequeue pointer.

**What the core enables.** `XhciStart`: `IMOD` 160 (756), `IMAN` 3 (`IP` cleared, `IE` set) with interrupts on and 1 with them off (757; WINUSB 1.4 the same), `USBSTS.EINT`, `PCD` and `HSE` cleared (759), `INTE` with interrupts on (760).

**What the handler did** (`XhciInterrupt`, 1595-1610; WINUSB 1.4 the same lines): "ours" when `EINT` or `HSE` is set; it acknowledged `EINT`, `HSE` and `PCD`, then cleared `IP` by writing `IMAN` read back with bit 0 set. The order is right (`EINT` before `IP`, section 5.4.2), and `IE` is kept. The claim rests on the wrong bits: `HSE` raises nothing on the line; `EINT` is set by `IP`'s rise whatever `IE` and `INTE` are, so with interrupts off it is set at every event (a host that connects the handler then would have every interrupt of the line claimed), and with them on an `EINT` set again after the handler cleared it, before it cleared `IP`, is claimed once more with `IP` clear. Each of these is acknowledged, so each costs one more pass, not a storm. No path was found on which `IP` and `IE` are set and `EINT` is clear, which would be the storm of a wrong "not ours": the two rise together (section 5.4.2) and only the handler and the start clear `EINT`.

**A pin interrupt only.** Claiming on `IP` with `IE` is right for the INTx line, which `IP` holds asserted. With MSI or MSI-X the controller clears `IP` itself once the message is written (section 4.17.5), so this handler would answer "not ours" to every message. The interim core is therefore for a host that connects the controller's INTx line or polls it; a host that builds it must leave MSI and MSI-X disabled in the xHCI function's capabilities. None enables them today: the NT 3.1 to 4.0 host connects the line by `HalGetInterruptVector` and `IoConnectInterrupt` (rdc-usb-windows `src/nt/ntmain.c` 113-144), and the DOS host polls (rdc-usb-dos `docs/design/0002-dos-driver.md`, "interrupts and MSI" absent). Record 0011, section 7, says the same.

**The one hang read with this core.** rdc-usb-windows `docs/testing/usbnt-1.3-baseline.md` ("NT 4.0, qemu-xhci, `UseInterrupts = 1`"): in one of three readings all keyboard input stopped and the guest's clock ran slowly; over about 25 s QEMU counted IRQ 0 +373, IRQ 8 +14,159, IRQ 11 +48 and IRQ 1 not once; which IRQ the xHCI had in that run was not read (12 in the other two). Nothing in this reading of the core shows its handler holding its line; neither path of this record is shown to be that hang's cause, and the cause was not read.

**Also read, not changed.** `XhciPoll` clears `EHB` only when it has taken an event (1589-1592). An interrupt whose events the timer's poll had already taken would leave `EHB` set, and with it no further `IP`, until the next event is taken; by section 4.17.5 `IP` rises only while events wait (the internal Interrupt Pending Enable is cleared when the ring empties), so a controller that follows the text does not raise it, and the effect would be later interrupts, not a held line. No unconditional clearing of `EHB` is added (question 5).

**The change.** With interrupts on and the controller not marked removed: `USBSTS` read (all ones: "not ours"), then `IMAN`; "ours" only when `IP` and `IE` are both set; then `EINT` cleared, then `IP`, by writing `IMAN` back as read, and `IMAN` read back so that the write leaves the posted buffers before the handler returns (the note of section 5.5.2.1; question 5). `HSE` and `PCD` are no longer touched by the handler; with interrupts off it reads nothing. A host system error, which raises nothing on the line, is read by the poll in both modes (B.4). Region: `hcxhci.c` WINUSB 1.4 1599-1608.

## B. A controller that reads all ones

### B.1 What each core did

A status register reading all ones is the conventional sign of a controller that no longer answers; the specifications make it impossible on a live controller to different degrees. xHCI 1.2, section 5.4.2: `USBSTS` bits 31:13 are RsvdZ (reserved, read as zero). OHCI 1.0a, section 7.1.4: `HcInterruptStatus` bit 31 is reserved. UHCI 1.1, section 2.1.2: `USBSTS` bits 15:6 are labelled "Reserved", with no value stated. EHCI 1.0, section 2.3.2: `USBSTS` bits 31:16 and 11:6 are "reserved and should be set to zero".

- **UHCI** (`UhciPoll`, 797-821; WINUSB 1.4 the same): with interrupts off it read `USBSTS` after the schedule; `FFFFh & 1Fh` is non-zero, so it wrote `USBSTS` and, `HSE` and `HCPE` appearing set, logged "uhci: controller error ffff", at every poll. Read in QEMU (B.5): 10,145 such lines in about 6 s.
- **OHCI** (`OhciPoll`, 999-1021, with `AckDone`, 991-997): with interrupts off, `AckDone` took the all-ones read for `WritebackDoneHead`, wrote the HCCA and the register, and the poll logged "ohci: unrecoverable error" at every poll; with interrupts on it read no register and never noticed.
- **EHCI** (`EhciPoll`, 1145-1170): with interrupts off, "ehci: host system error" at every poll; with interrupts on, nothing.
- **xHCI** (`XhciPoll`, 1547-1593): never read `USBSTS`. The devices' removal then issues commands (Stop Endpoint, Disable Slot), and `XhciCommand` (376-407) waits 2,000 ms for each, unless `Hc->Removed` is set (381).
- **The handlers** each return "not ours" on all ones (1181, 832, 1032, 1604): right, a controller that is gone asserts nothing.
- **The devices behind it** were reported gone only while the registers kept reading all ones: each core's `PortStatus` returns 0 on an all-ones read (`UhciPortStatus` 276, `OhciPortStatus` 389, `EhciPortStatus` 489, `XhciPortStatus` 833), so the worker's `UsbPortPoll` (`src/common/usbenum.c` 477-537) detaches each root device (`UsbDevDetach`, 461-474), whose pipes' `UsbCancelPipe` (`usbxfer.c` 243-259) ends every outstanding transfer with `USB_ERR_ABORTED`, and calls `UsbNotifyChange`.

### B.2 How the code already handles a removal

`USB_HC.Removed` ("the PCI function went away", `src/include/usbnt.h` 305) is set by WINUSB 1.4's controller hot-plug code (WINUSB 1.4 `src/usbcore.c`, `HpRemoved`, 1777-1793: under the lock `Running` 0 and `Removed` 1, then each root device detached and `UsbNotifyChange`), which record 0008 left out of `src/`; it is read by `XhciCommand` (381), `UsbResetDevice` (`usbxfer.c` 567) and `UsbPortPoll` for a companion's EHCI (`usbenum.c` 483). A failed start is logged by `StartType` (`usbdisc.c` 106-120), which leaves `Running` 0.

### B.3 The options

- **G1. The core's poll marks the controller removed, and the mark is authoritative (adopted for the work).** The poll runs under the lock in the deferred context, where nothing can be detached; it sets `Hc->Removed`, logs one line and returns, and returns at once from then on. `Running` stays set, so that the worker's port poll (`UsbWorkerIteration`, `usbenum.c` 539-550, which polls only running controllers) runs; it removes the devices because each core's `PortStatus` answers empty for a marked controller without reading it, so a later reading cannot bring a device back. Without that, a controller whose decoding or power returned after the all-ones read, its ports reading connected with no change bit, would keep its devices, accept transfers and, since its poll returns at once, never complete them. A core now writes `Removed`, which only a host's hot-plug code wrote: question 3.
- **G2. As WINUSB 1.4's `HpRemoved`:** `Running` cleared and the root devices detached by the shared layer, from the worker. It needs a step of the worker that looks for controllers the poll marked, an edit of `usbenum.c`'s ranges, and the same result by another way.
- **G3. A flag of each core's own:** no use of `Removed`, but `XhciCommand` and `UsbSubmit` would test the core's flag as well.

### B.4 The change (G1)

- **The poll.** First: the controller marked removed, return; the status register read (`USBSTS`, `HcInterruptStatus`), and on all ones `Hc->Removed` set, one line logged ("uhci: controller gone (status ffff)", "ohci: ...", "ehci: ...", "xhci: ..."), return. UHCI and EHCI reuse that read for the acknowledgement they make with interrupts off, as before; with interrupts on each of the four polls makes one register read a poll that it did not make before (OHCI's and xHCI's in both modes). The xHCI poll also logs and acknowledges a host system error, in both modes, now that its handler does not (record 0011, gap G2, its check; nothing resets the controller).
- **The ports.** Each `PortStatus` returns 0 for a marked controller before any register read. Regions: `hcuhci.c` WINUSB 1.4 273-275, `hcohci.c` 343-345, `hcehci.c` 464-466, `hcxhci.c` 830-832.
- **Submissions.** `UsbSubmit` refuses a transfer to a marked controller with `USB_ERR_NODEV`, as it refuses one to a stopped controller (`src/common/usbxfer.c`, one edit of `ranges.json` on WINUSB 1.4 `usbcore.c` 202).
- **Teardown.** Nothing that a removal reaches touches a register of a marked controller; what it does in memory is kept. EHCI `QhUnlink` does not ring the doorbell or wait for its answer (`AsyncWaitAdvance` reads `USBSTS`, writes it and `USBCMD`, and an all-ones read would satisfy its wait at once with no handshake): the async QH leaves the list in memory and the call waits 2 ms, as for a periodic QH (WINUSB 1.4 218-219). OHCI `EdUnlink` does not stop or restart the control and bulk lists (WINUSB 1.4 176, 190). The xHCI `XhciCancel` and `XhciPipeReset` issue no command and ring no doorbell (1654, 1680); its `XhciDevFree` and `XhciPipeClose` reach `XhciCommand`, which fails at once. Each `Stop` clears `Running` and writes nothing (`hcuhci.c` 261-262, `hcohci.c` 331-332, `hcehci.c` 451-453, `hcxhci.c` 789-790). Each `Release` reads nothing and keeps the controller's memory (`USB_ERR_IO`), since its halt cannot be read: the release already keeps it on uncertainty (`hcuhci.c` 902, `hcohci.c` 1013, `hcehci.c` 1224, `hcxhci.c` 1773). The NT host's unload (rdc-usb-windows branch `wt/nt-2`, `StopAll` in `src/nt/ntmain.c`) calls `UsbShutdown`, which stops each running controller, before it disconnects the interrupts; these paths are what it reaches.
- **xHCI commands.** `XhciCommand` tests the mark under the lock, after taking it and before queuing the command and ringing the doorbell (WINUSB 1.4 381-385): WINUSB 1.4 tested it before the lock, so a poll could mark the controller between the test and the doorbell. When the poll marks the controller with a command waiting (`CmdBusy`), it clears `CmdBusy` and sets the command's event, and `XhciCommand`, finding the mark after its wait, fails the command (WINUSB 1.4 397): the NT host's `OsEventWait` (rdc-usb-windows `src/nt/ntos.c`) waits for the event or its time-out and reads no flag, so without the wake the command waited its 2,000 ms.

**Not covered.** A controller whose decoding the system disables while it asserts its line: disabling the memory or I/O decoding does not stop a PCI function's INTx (the command register's Interrupt Disable bit does), and the handler, reading all ones or, once the controller is marked, reading nothing, returns "not ours": the storm of A.1. Question 4 leaves it to the host. A controller that answers again after it was marked stays removed until a host's start of it again, which no code here makes.

### B.5 Read in QEMU

Not a harness configuration: a script outside the repository driving the harness's `Guest` (`tests/harness/run_harness.py`), each QEMU killed by its process id; QEMU 11.1.0, `qemu-system-i386 -machine pc`, TCG, the harness kernel `all` built from this branch and from `41a6d82`, interrupts off. Each controller with one device (a keyboard; a stick on EHCI), once enumerated:

| Step | UHCI (`piix3-usb-uhci`) | OHCI (`pci-ohci`) | EHCI (`usb-ehci`) | xHCI (`qemu-xhci`) |
|---|---|---|---|---|
| QMP `device_del` of the controller | accepted; the controller still present 6 s later | refused: "Device 'pci-ohci' does not support hotplugging" | accepted; still present | accepted; still present |
| Its PCI command register written 0 (the monitor's port writes to CF8h and CFCh) | the status port reads `FFFFh` | the register block reads "Cannot access memory" in the monitor | as OHCI | as OHCI |
| The log in the next 6 s, `41a6d82` | 10,145 lines "uhci: controller error ffff"; "device 0: removed" | "device 0: removed" | "device 0: removed" | "device 0: removed"; "xhci: command 15 timed out", "xhci: command 10 timed out" |
| The log in the next 6 s, this branch | "uhci: controller gone (status ffff)" once; "device 0: removed" | "device 0: removed" | "device 0: removed" | as `41a6d82` |

So QEMU's `pc` machine accepts `device_del` of a hot-pluggable controller but keeps it until the guest ejects it through ACPI, which the harness does not do; and a memory BAR whose decoding is off does not read all ones to the guest in QEMU (no "gone" line, and the ports read empty), so only the UHCI case reads the change in QEMU. The MMIO cores' all-ones path is read in the register models only.

## C. How it is tested

**Register-model host tests** (`tests/host/test_irq_uhci.c`, `test_irq_ohci.c`, `test_irq_ehci.c`, `test_irq_xhci.c`, in the pattern of `test_ohci_handover.c`: the core's source included with its register access redirected to a model of the registers named in A; the shared line dispatched as a host dispatches a level-triggered line, a handler's claim ending the pass, 200 passes with the line asserted a storm). Cases, with interrupts on and off:

- another device's interrupt with nothing of ours pending (not ours, nothing written, no storm); status that raises nothing set (not ours, nothing written, the bits left); each cause that can raise the line alone and together (ours, each acknowledged exactly once in one write, the others left, the line deasserted, a second call not ours);
- for EHCI the unlink wait with another device interrupting just after the controller answers the doorbell (no storm, the handler never claims or writes `IAA`, the waiter sees and acknowledges it once, before its bound); for xHCI `EINT` cleared before `IP`, `IE` kept and `IMAN` read back after the write, and the poll's host system error; for EHCI, UHCI and OHCI a fatal error taken by the handler logged once by the poll;
- a controller that reads all ones (not ours, nothing written; the poll marks it removed and logs once, then reads nothing; its ports read empty);
- a controller that reads all ones once and then answers again with its port connected and a cause pending: its port still reads empty and the handler reads nothing; a new submission is refused; the worker's port poll removes the device behind it and ends its outstanding transfer as aborted, for UHCI, OHCI and EHCI on a real endpoint 0 opened and submitted through the core, the abort going through the core's own cancel and close; stop and release then touch no register, and release keeps the memory;
- for xHCI, the removal found as a command takes the lock (no doorbell rung, the command fails at once) and while it waits (woken, it fails at once, not after 2,000 ms).

Built and run by `scripts/test-usb.ps1` with MSVC 6.0 and Open Watcom 2. Counts in section D.

**The harness** (`tests/harness`): it has no interrupt (its host of the seam polls, `tests/harness/README.md`), so no configuration with `RdcUsbUseInterrupts` 1 was added; the interrupt paths rest on the host tests. Every configuration run once on this branch, to show that nothing else moved.

**The arrival checks, the compiles:** `arrival.py check` and `make` with the three plans, `ranges.py check` with both maps, the self-tests; `scripts/build-usb.ps1` with the four kits.

The readings are recorded in `docs/testing/irq-claim-and-dead-controller.md`. Read again on `dev` at `0e245d2` and with `dev` at `2794b8d` merged, where roadmap task 3.9 is ticked on them under question 1045, in `docs/testing/irq-claim-on-dev.md`; an MMIO controller reading all ones is still not read there.

**Not read:** a physical controller of any type; a shared line with another device on NT or on any host; the NT and DOS images with these cores, the NT host's unload among them; the cause of the NT 4.0 hang of A.5; an MMIO controller reading all ones in QEMU (B.5); the hot removal of a host controller in QEMU; a controller whose decoding is disabled while it asserts its line; the xHCI cancel and pipe reset after removal with a slot (the model has no slot; their guards are read, not run).

## D. The work done

On branch `wt/irq`, from `41a6d82`: this record (`e91fb12`, corrected in place since); the first form of the cores' change, nine regions (`dbfc258`); the four host tests, `scripts/test-usb.ps1` and `tests/host/README.md` (`bc2fe89`); the first readings (`582ade4`); then the removal made authoritative, the teardown made removal-aware, the xHCI command's two races closed, the fatal errors kept for the poll and the xHCI read-back, the regions recomputed against `41a6d82` (33) and the `ranges.json` edit (`6751709`); the tests' new sequences (`b567024`). Readings (`docs/testing/irq-claim-and-dead-controller.md`):

- **Host tests:** with MSVC 6.0 and Open Watcom 2, all six tests 0 failures, 0 build warnings. With Open Watcom 2 against `41a6d82`'s `src/`: `test_irq_uhci` 35 failures, `test_irq_ohci` 31, `test_irq_ehci` 56, `test_irq_xhci` 42; against `582ade4`'s (the first form): 20, 21, 20 and 15, every one in the sequences of the second form (the registers back after the mark, the latched fatal error, the xHCI command races and read-back).
- **The harness,** every configuration on this branch: 565 checks, 553 pass, 0 fail, 12 not read, the rows of `41a6d82`.
- **A controller removed in QEMU** (B.5): UHCI, on `41a6d82` 10,145 lines "uhci: controller error ffff" in about 6 s, on this branch one line "uhci: controller gone (status ffff)"; the MMIO controllers do not read all ones there.
- **The arrival checks:** `arrival.py check` with `src-usbnt.json` (48 regions applied, 0 differences), `candidate-usbnt.json` and `harness-usbnt.json` (0 differences); `arrival.py make` with `src-usbnt.json` writes the seven files byte for byte; `ranges.py check` with `ranges.json` (34 edits, `usbxfer.c` among the destinations compared, 0 differences) and with `hcd-ranges.json`, and `strip_compare.py` with `candidate-xhci98.json`, 0 differences; every self-test 0 failures.
- **The compiles:** `scripts/build-usb.ps1`, every unit with the four kits with no warning; 24 names unresolved with each kit, none outside the seam.

## Questions for the maintainers

1. **The EHCI handler and the doorbell (A.2):** (a) E1, the handler claims only the enabled causes and leaves `IAA` to the unlink wait; (b) E2, `IAA` enabled and the waiter woken by the interrupt; (c) E3, the handler records `IAA` for the waiter. Answered: as adopted for the work (maintainers: "Accept all (Recommended)"), `docs/roadmap.md`, question 26.
2. **Fatal errors taken by a handler** (EHCI's host system error, UHCI's host system and process errors, OHCI's unrecoverable error, with interrupts on): (a) acknowledged and not logged, as inherited; (b) the handler keeps them and the poll logs them, as the xHCI poll does for its own; (c) as (b), and the controller restarted or marked failed (a recovery of its own). Answered: as (c), the error logged and the controller marked failed, its transfers ended with an error, no automatic recovery yet (maintainers: "Log and mark failed (Recommended)"), `docs/roadmap.md`, question 26 and task 3.17.
3. **A controller that reads all ones (B.3):** (a) G1, the core's poll sets `Removed`, and the mark is authoritative: ports empty, submissions refused, teardown with no register access, whatever the registers read later; `Removed` then also meaning "the core found the controller gone", to be stated in the contract (record 0006) when it next changes; (b) G2, the shared layer detaches as WINUSB 1.4's `HpRemoved` did; (c) G3, a flag of each core's own. Answered: as adopted for the work (maintainers: "Accept all (Recommended)"), `docs/roadmap.md`, question 26.
4. **A controller whose decoding is disabled while it asserts its line (B.4):** (a) not handled by the cores; (b) the core sets the command register's Interrupt Disable bit when it marks the controller removed (a PCI configuration write from the deferred context, whose rule the seam would have to state); (c) the host's matter. Answered: as adopted for the work (maintainers: "Accept all (Recommended)"), `docs/roadmap.md`, question 26.
5. **The xHCI handler's flush and `EHB` (A.5):** (a) left as inherited; (b) `IMAN` read back after the write that clears `IP`; (c) as (b), and the poll writing the dequeue pointer with `EHB` after every interrupt, events taken or not. Answered: as adopted for the work (maintainers: "Accept all (Recommended)"), `docs/roadmap.md`, question 26.
6. **The handlers with interrupts off (A.2 to A.5):** (a) as changed: EHCI's and xHCI's read nothing and answer not ours; UHCI's reads `USBSTS` and claims only the two fatal errors; OHCI's reads its status and enables and, nothing being enabled, never claims; (b) as inherited. Answered: as adopted for the work (maintainers: "Accept all (Recommended)"), `docs/roadmap.md`, question 26.

### Answers adopted for the work

**Adopted for the work, open to the maintainers** (none of these is a maintainers' decision):

1. **(a), E1.** It removes the storm without touching the handshake that record 0010 changed.
2. **(b).** A fatal cause a handler acknowledges is kept for the poll to log; nothing restarts the controller here. The maintainers' answer beside question 2 stands in place of this one.
3. **(a), G1, with the mark authoritative** as B.4 describes, to be stated in the contract (record 0006) at its next change.
4. **(c).** A controller whose decoding is gone while its line is still asserted is the host's matter; no PCI configuration write is added to the cores.
5. **(b).** `IMAN` is read back after the write that clears `IP`, as section 5.5.2.1 says may be needed to flush the posted write; no unconditional clearing of `EHB`.
6. **(a),** with the qualifications of A.3 and A.4: OHCI's handler still reads its registers with interrupts off, and the inherited windows of `UhciStop` and `OhciStop` can claim, and acknowledge, one cause that no longer raises the line.
