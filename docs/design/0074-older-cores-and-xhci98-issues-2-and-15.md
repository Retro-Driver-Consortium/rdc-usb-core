# 0074: the UHCI, OHCI and EHCI cores and xHCI98's issues 2 and 15: a port reset found running, a frame counter that stops, a root port whose change bit stands

Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). Written with its code on its branch (section 6; `docs/testing/x98-core-gaps.md`). Its questions 1496 to 1501 are decided under the maintainers' standing instruction, each by its recommended option, not the maintainers' own choice; [an independent review] agreeing with each. The words in brackets stand in for a name in the instruction as given. No change to `src/include/rdcuhost.h`: the contract stays at 0.25.

**What asks for it.** The host replays of xHCI98's issues on the four cores' fakes (`docs/testing/x98-core-gaps.md`) left three causes that the xHCI core answers and the older cores did not:

- **Issue 15** (xHCI98 `docs/issues/15-xp64-setup-usb-stick-running-port-reset.md`): the firmware's port reset was still running when the driver took the controller, and the driver gave the port up. The xHCI core waits a running reset out (`hcdAwaitRunningReset`, `src/xhci/xhci_enumctl.c`). `EhciPortReset`, `UhciPortReset` and `OhciPortReset` start their own reset without looking.
- **Issue 2** (`docs/issues/02-bare-metal-wedge-and-portsc-watchdog.md`), the controller that stopped: the xHCI core's health poll sees a controller that stops answering (`XhciControllerHealthPoll`, `src/xhci/xhci_cmd.c`). The older cores fail a controller only on the error bits it raises (record 0018); one that simply stops, its frame counter standing, raises none.
- **Issue 2's port** (its section 5, Finding R): `PORTSC 00020AE1`, a port powered and connected, not enabled, its connect change standing because nothing acknowledged it. No line of the core says when a port is seen that way.

**Its numbers.** Record 0074 and questions 1496 to 1503 (the next free after record 0073's 1488 to 1495 in every branch read); 1502 and 1503 are not used.

**Its base.** rdc-usb-core `dev` at `a8ff0f37`, contract 0.25.

**What was read.** `src/ehci/hcehci.c`: `EhciStartUp`'s reset (HCRESET), `EhciPortReset`, `EhciPoll`, `EhciFail`. `src/uhci/hcuhci.c`: `UhciStartUp`'s global reset and HCRESET, `UhciPortReset`, `UhciFrameRead`, `UhciPoll`, `UhciFail`. `src/ohci/hcohci.c`: `OhciStartUp`'s ownership change and HCR, `OhciPortClearChange` (which leaves PortResetStatusChange alone), `OhciPortReset`, `OhciPoll`, `OhciFail`. `src/common/usbenum.c` `UsbPortPoll`, `src/common/usbxfer.c` `UsbPollOne`, `src/common/rdcuctl.c` the start's inventory and `UsbCtlTell`. `src/include/usbnt.h` `USB_HC`. `src/xhci/xhci_enumctl.c` `hcdAwaitRunningReset` and `hcdResetPort`; `src/xhci/xhci_init.c` `XhciPollClockAdvance`. rdc-usb-windows `src/wdm/ehci/rdcu_ehci_os.c`, `RdcuSvcReportFailed` (these cores have no recovery: the notice is logged and the FDO's next stop stops the controller). xHCI98 issues 2 and 15. No guest.

## 1. What changes, in short

| Cause | UHCI | OHCI | EHCI |
|---|---|---|---|
| A port reset found running (section 2) | unchanged | waited out, a standing reset change cleared first | unchanged |
| A frame counter that stops (sections 3 and 4) | watched; the controller failed | watched; the controller failed | watched; the controller failed |
| A port whose change bit stands (section 5) | logged by the shared root port poll, for every core that uses it | | |

## 2. A port reset found running (questions 1496 and 1497)

**OHCI.** PortResetStatus is ended by the controller, which then sets PortResetStatusChange (OHCI 1.0a, section 7.4.4); the core takes that change bit as its own reset's end. A reset the firmware left running, or a PortResetStatusChange left standing (by the firmware, or by a reset whose port the core then abandoned), ends the core's wait at its first look, while its own reset may still run. `OhciPortReset` now reads the port first: a PortResetStatus set is waited out in steps of 10 ms up to the bound of its own reset, 200 ms, a budget of sleeps rather than an exact time (`USB_ERR_TIMEOUT` and a line at `LOG_ERR` past it; the cancel word abandons the wait as it abandons the reset, record 0056's class B; which the root port poll counts as a failed try, as now); a PortResetStatusChange standing is cleared; then it writes its own reset. Whether the start's resets (the ownership change, HCR, UsbReset) end a reset the firmware started is not relied on. **(a) Recommended** (question 1496). (b) As now.

**EHCI and UHCI.** Their reset is ended by software: the core sets Port Reset, waits 50 ms and writes it 0, and the controller then ends it (EHCI 1.0, section 2.3.9; UHCI 1.1, section 2.1.7). A Port Reset found set at entry is part of the core's own 50 ms, not a collision, and their starts reset the ports before any port reset (EHCI's HCRESET returns every port register to its default, EHCI 1.0, section 2.3.1; UHCI's global reset resets the root hub, UHCI 1.1, section 2.1.1). **(a) Recommended** (question 1497): unchanged, with host tests that pin it (section 6). (b) The OHCI wait added to both.

## 3. The frame counter's watch (question 1498)

A controller that stops without an error bit stands its frame counter: UHCI's FRNUM, OHCI's FrameNumber and EHCI's FRINDEX each count while the controller runs (UHCI 1.1, sections 2.1.1 and 2.1.4; OHCI 1.0a, sections 6.2 and 7.3.3; EHCI 1.0, sections 2.3.1 and 2.3.4). Each core's poll (deferred context, the lock held) now reads its counter and whether it should be counting, and gives both to one shared helper, `UsbFrameWatch` (`src/common/usbutil.c`), with `OsTimeMs`; its state is `USB_HC.FrameWatch`, appended, cleared by each start.

- **Should count:** UHCI: Run/Stop set, Enter Global Suspend Mode and Force Global Resume clear, HCHalted clear. OHCI: the functional state UsbOperational. EHCI: Run/Stop set, HCHalted clear (a controller marked asleep is not polled).
- **Stopped** (how the time is counted: record 0125): the same reading over 250 ms (`USB_FRAME_STALL_MS`) of passes on which it should count, none more than 500 ms (`USB_FRAME_GAP_MS`) after the one before. A pass on which it should not count, a new reading or a longer gap starts the watch afresh, so that a time no pass saw is not counted, as the xHCI core's poll clock drops its sync (`XhciPollClockAdvance`). The time is the host clock's as sampled at the passes, whose reading of an elapsed time may be short by less than its resolution (`RdcuSvcClockMs`, at most 16 ms), so 250 ms means at least about 234 ms; a host whose polls all come more than 500 ms apart is never watched, which the watch accepts rather than count a time it did not see. 250 ms is 250 frames, far past any controller's step, and a few ticks of the coarsest host clock; 500 ms is under a quarter of the smallest counter's lap (UHCI's and EHCI's 2,048 frames), so a counter that moved a whole lap between two passes is not taken for one that stood.
- A sleeping controller is not polled (`UsbPollOne`), so the watch would see no pass in a sleep: the EHCI core's sleep marks, at the suspend and at the resume, start the watch afresh (`EhciCtlMarks`), and the ports' change runs of section 5 with it.

**(a) Recommended**: as above. (b) A count of polls instead of a time: the poll's rate differs by host by a factor of ten or more (the issue's own lesson, its section 6). (c) No watch.

## 4. What a stopped counter does (question 1499)

The poll logs `frame counter stopped at <value> for <ms> ms` with the command or control register, and fails the controller as a fatal error fails it (record 0018): `UhciFail`, `OhciFail` and `EhciFail` take the cause (`Why`; NULL for the error bits, whose line is as before): masked, halted or its memory kept, its transfers ended with `USB_ERR_IO` but those its record 0016 or 0038 keeps while the halt is not proven (EHCI's held transfers and client pages), marked failed, its ports then read empty so that the worker removes every device behind it, and the host told once (`RdcuSvcReportFailed`, `USB_FAIL_FATAL`). These cores have no recovery of their own (record 0018); a failed controller is the host's to stop and start, as for the error bits. **(a) Recommended.** A transfer that would otherwise wait forever on a controller that will not finish it ends, where it is safe to end, and the failure is named. This adds a detector; it is not issue 2's command ageing or recovery ownership, which are the xHCI core's. (b) Log only: a wedged controller keeps its devices presented and their transfers waiting. (c) A recovery in the core (reset and restart in place): the larger change xHCI98's issue 2 needed, for these cores a task of its own if a reading ever asks for it.

## 5. A root port whose change bit stands (question 1500)

The shared root port poll (`UsbPortPoll`, work context) clears a port's change on every pass that sees it, so the issue's stranded change, which nothing acknowledged because the xHCI98 driver's sweep was gated off, cannot arise here while the worker runs. What can arise is its shape on a pass after pass: a port read connected, not enabled and its change set, after the change was cleared on the pass before, which means the controller is not taking the port's writes or the connection bounces every pass. The poll now counts such passes per port (`USB_HC.PortStand`, appended, cleared by each start; companion-owned and SuperSpeed ports not counted) and on the third in a row logs, once for the run of passes, at `LOG_ERR`: `<core> port <n>: change set on 3 polls in a row, cleared on each (status ...)`. Nothing else changes: the poll goes on resetting the port as it does (up to its three tries). **(a) Recommended**: a diagnosis, not a cure, which is the issue's own conclusion (its section 5: the sweep that cleared the bit hid the fault). (b) Fail the controller on it: a bouncing connection would fail a working controller; a controller that is wedged is caught by section 3. (c) No line.

## 6. How it is checked (question 1501)

**(a) Recommended:** host tests on the fake controllers the replays already use (`test_x98_uhci`, `test_x98_ohci`, `test_x98_ehci`, over the models of `test_uhci_ct.c`, `test_ohci_ctm.c` and `test_ehci_ct.c`), on MSVC 6.0 and Open Watcom 2, each fake's frame counter made to run with the fake clock while its controller runs (with a switch to stand it):

- **OHCI:** a PortResetStatus set at the reset's entry and ended by the model later: waited out, its change cleared before the core's own reset, the device enumerated at its speed; a PortResetStatusChange alone standing, cleared before the core's reset; a PortResetStatus that never ends: `USB_ERR_TIMEOUT` at the bound, the port tried again by the poll.
- **EHCI and UHCI:** Port Reset found set at the reset's entry: the core's reset still lasts its 50 ms and ends with Port Reset written 0; the device enumerated.
- **Each core's watch:** a standing counter on a running controller not failed at 249 ms and failed at 250 ms, logged, the host told once, a queued transfer ended; a moving counter never failed; a standing counter where it should not count (UHCI global suspend, Run/Stop clear or HCHalted; OHCI UsbSuspend; EHCI Run/Stop clear or HCHalted) not failed; passes 600 ms apart not failed and 400 ms apart failed; a stop and start clearing the watch. `UsbFrameWatch` alone at its boundaries and across the clock's wrap.
- **The standing change:** one line on the third pass, none on the fourth and fifth, one again after the shape breaks and returns; none for an ordinary connect.
- **Lifecycle and clock:** the EHCI core's retained suspend and resume starting the watch and the ports' change runs afresh; all-ones frame or command reads not counted; a coarse host clock's sampled threshold; the cancel word abandoning OHCI's wait for a running reset with nothing more written; an EHCI controller failed by the watch that will not halt, its client-page transfers kept and told once.
- Altered copies of each rule caught; every suite that links the shared layer still passing.

What the host tests cannot give: a firmware that leaves a reset running and a controller that stands its counter are not modelled by stock QEMU, and no physical machine was read; `docs/testing/untested-release-1.md` says so. **(b)** A guest model of each: a model switch per controller, for the full-coverage work, not this record.

## 7. Questions

Roadmap questions 1496 to 1501, in `docs/roadmap.md` (by this branch's fragment): 1496 and 1497 (section 2), 1498 (section 3), 1499 (section 4), 1500 (section 5), 1501 (section 6).
