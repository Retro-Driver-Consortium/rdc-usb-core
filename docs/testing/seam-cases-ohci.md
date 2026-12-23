# The interim seam's OHCI cases on the fake host of the contract

Release 2's task 2.3-2, OHCI's part. Record 0056's step 11 deleted the
interim seam's fake (`tests/host/fakeseam.c`) and the suites over it;
section 13.4 named, for OHCI, `test_ohci_handover`, `test_irq_ohci`,
`test_gone_ohci`, `test_ohci_done`, `test_ohci_parts`, `test_sched_ohci`,
`test_ohci_ctlsplit` and `test_bios_ohci` (its OHCI firmware model; the
walk across the types is the shared layer's part of the task) as having
cases `test_ohci_ct` and `test_ohci_ctm` did not cover. Each old suite was
read as it stood before that step (`git show 3180b982^:tests/host/<suite>.c`)
and every case was checked against today's contract suites of the core
(`test_ohci_ct.c` with `irq_watch_cases.h` and `firmware_record_cases.h`,
`test_ohci_ctm.c`, `test_x98_ohci.c`, `test_sched.c`, `test_qfake.c` with
`qfake_ohci.h`).

The cases not covered are in four new suites, two including
`test_ohci_ct.c` and two `test_ohci_ctm.c` for their register models, their
runners and their helpers, as `test_x98_ohci.c` does, each driving the core
through its table and the front. Four rather than the two of UHCI's part:
the done queue and the OUT budget each have a controller model of their
own, and the four suites build and run alone.

- `tests/host/test_ohci_ctirq.c` (includes `test_ohci_ct.c`): the
  take-over from an SMM driver and the hand-back to the firmware, against a
  model of the firmware and its SMI (OpenHCI 1.0a, sections 5.1.1.3, 6.5
  and 7.1; design record 0043, section 10) that logs every register and
  configuration space write in order; the handler (`RdcuCtlInterrupt`) and
  the poll (`RdcuCtlDeferred`), a controller reading all ones or failing,
  the stop and release whose halt is not proven, the host's halt inside an
  unlink's sleep, bus mastering at the start, the interrupt switch
  (`RdcuCtlDelivery`) and its pending step.
- `tests/host/test_ohci_ctsched.c` (includes `test_ohci_ctm.c`): the tree of
  interrupt EDs walked entry by entry, the periodic budget, a frame-by-frame
  controller with a full-speed device behind it (control, bulk, interrupt
  and isochronous transfers), the isochronous slice's placement, a cancel
  part-way and its data toggle, and the figures of roadmap task 6.3.
- `tests/host/test_ohci_ctdone.c` (includes `test_ohci_ct.c`, whose model
  keeps the interrupt status and enables and a counting HcFmNumber, which
  the watchdog's cases need, and does not answer the control list at every
  wait as `test_ohci_ctm.c`'s does): the done queue (a transfer completed
  only once its TDs are back, the Zombie lists, an address of no descriptor
  of ours, the transfers submitted around a cancel), the stop of a removed
  controller, and the live poll's evidence for the watchdog.
- `tests/host/test_ohci_ctparts.c` (includes `test_ohci_ctm.c` and
  `ctldev.h`): the OUT packet budget (`RDCU_SET_OHCI_OUT_PACKETS`), the
  zero-length packet in parts, and the control data stage in parts of one
  data TD (design record 0055).

The fake's device addresses are not the processor's: every model reaches a
descriptor through the core's own tables (`OED.Td` and `TdPhys`,
`OISO_TD` and `OISO_PHYS`, the HCCA, the head EDs, the tree) and the data
through the test's own buffer, or follows addresses only (`ctldev.h`).

No file under `src/` and neither `tests/host/fakehost.c` nor `fakehost.h`
was changed. The figures count the core's own allocations by leading its
two allocators, in the suite's unit alone, through counting functions of
the suite (`RdcuSvcMemAlloc` and `HsDmaAlloc` defined to them before the
include).

## Readings

Host readings, on this machine, of `6c126801` (the suites are the same at
`a47dee81`, which changes only three altered copies and this record):

| Suite | MSVC 6.0 | Open Watcom 2 |
|---|---|---|
| `test_ohci_ctirq` | 606 checks passed, exit 0, 0 build warnings | 606 checks passed, exit 0, 0 build warnings |
| `test_ohci_ctsched` | 380 checks passed, exit 0, 0 build warnings | 380 checks passed, exit 0, 0 build warnings |
| `test_ohci_ctdone` | 294 checks passed, exit 0, 0 build warnings | 294 checks passed, exit 0, 0 build warnings |
| `test_ohci_ctparts` | 9,323 checks passed, exit 0, 0 build warnings | 9,323 checks passed, exit 0, 0 build warnings |

Run as `scripts\test-usb.ps1 -Compiler msvc6 -Rebuild -Suite test_ohci_ctirq,test_ohci_ctsched,test_ohci_ctdone,test_ohci_ctparts`
and the same with `-Compiler ow`. GCC 32-bit under WSL was used to iterate
and to try the altered copies first, and is not a reading.

The figures `test_ohci_ctsched` prints, the same with both kits, one line
each in the form `size ohci KEY VALUE`:

| Key | Value | What it is |
|---|---|---|
| `state` | 3328 | `sizeof(OHC)` |
| `mem-start` | 3328 | plain memory the core asks at the create and the start: `OHC` alone, made at the create on the contract (record 0056, section 5.6); the start asks none |
| `dma-start` | 2368 | the start's DMA requests at their pool classes: the HCCA (256), the three head EDs and the tree's 63 (32 each) |
| `mem-pipe-control` | 584 | opening a control pipe of max packet 64: its `OED` |
| `mem-pipe-bulk` | 584 | a bulk pipe of 64 |
| `mem-pipe-interrupt` | 584 | an interrupt pipe of 64 |
| `mem-pipe-isoch` | 1308 | an isochronous pipe of 1,023: its `OISO` and the ring's arrays |
| `dma-pipe-control` | 416 | the same pipes' DMA requests at their classes: the ED and 12 TDs |
| `dma-pipe-bulk` | 1056 | the ED and 32 TDs |
| `dma-pipe-interrupt` | 1056 | the ED and 32 TDs |
| `dma-pipe-isoch` | 2080 | the ED and the ring's 64 ITDs |

The seam's suite counted `OsAlloc` from the start, which then made `OHC`;
on the contract `OHC` is made at the create, so `mem-start` counts the
create and the start together. The pipes are opened through `UsbOpenPipe`
on a device made by hand; only the core's calls are counted.

## The cases

(a) covered already, where; (b) moved, the new suite and case; (c) not
moved, why. A case of an old suite is one call of its `main` unless a row
splits it.

### test_ohci_handover

| Old case | | Where, or why |
|---|---|---|
| `Released`, OwnershipChange left clear by the firmware | b | ctirq "released, OwnershipChange left clear by the firmware": OwnershipChange enabled before the request, MasterInterruptEnable still set at it, the SMI raised, no forced take-over, no host interrupt; the deadlines and parks of the wait are (a) `test_ohci_ct` `TestStartOwnership` |
| `Released`, OwnershipChange left set by the firmware | b | ctirq "released, OwnershipChange left set by the firmware" |
| MasterInterruptEnable left clear (forced after 1,000 ms) | a/b | (a) `test_ohci_ct` `TestStartOwnership`, "OHCI SMM handoff reaches its declared deadline" and its log; no SMI, masked and read back before the routing is cleared and logged, no host interrupt (b) ctirq "MasterInterruptEnable left clear by the firmware" |
| a dead SMM driver, an enabled event pending | b | ctirq "dead SMM driver, an enabled event pending" |
| no SMM driver, a BIOS driver active | b | ctirq "no SMM driver, a BIOS driver active"; the model counts the host's line from the core's first write, the firmware's own pending line before it being no act of the core's |

### test_irq_ohci

| Old case | | Where, or why |
|---|---|---|
| `Start`'s checks: the start enables nothing, built for interrupts as the setting says | a | `test_ohci_ct` `TestStart` (every cause masked at the second step, the mode's switch inside the start); on the contract a start on the line makes the delivery live inside the start (record 0056, section 6.1), so there is no masked interval to read; the enables the switch writes (b) ctirq `Cause`, "HcInterruptEnable as the switch writes it" |
| `Start`'s bus mastering after the reset, before the operational state | b | ctirq "bus mastering at the start", in the contract's order: off once the core owns the controller, at the USBRESET that stops a BIOS driver's schedule, on again before HostControllerReset once USBRESET reads back (`OhciStartUp`) |
| `NotOurs(1)` | b | ctirq "another device's interrupt, nothing of ours pending, on the line" and "events not enabled, on the line" |
| `NotOurs(0)` | b | ctirq "the causes left for the poll, polled", in the contract's form: a polled controller's handler reads and writes nothing (`OhciInterrupt`, `IrqCauses` 0) and the poll takes the UnrecoverableError, once, and fails the controller |
| `Cause(WDH)`, `Cause(UE)`, `Cause(WDH \| UE)` | b | ctirq "WritebackDoneHead alone, on the line", "UnrecoverableError alone, on the line", "both enabled causes together, on the line"; the word published for the poll also (a) `test_ohci_ct` `TestPending` |
| `FatalLogged` | b | ctirq "an UnrecoverableError taken by the handler, logged by the poll"; the failure also (a) `TestPending` |
| `AllOnes(1)`, `AllOnes(0)` | b | ctirq "all ones, on the line", "all ones, polled", with the contract's notices: the cancel word gone and the memory told kept |
| `Comeback(1)`, `Comeback(0)` | b | ctirq "all ones once, then the registers back, on the line" and "..., polled", in the contract's form: the removal is told to the host by the cancel word (`UsbCtlTell`, `RDCU_CANCEL_GONE`), the work pass stops at it, and the host's stop, gone, removes the device and ends its transfer; no register is touched after the removal. The device is made by hand, never told present, so no absence is told |
| `FailCase(irq, 0)`, both modes | b | ctirq "a fatal error, on the line", "a fatal error, polled" |
| `FailCase(irq, 1)`, both modes | b | ctirq "a fatal error, on the line, the host's halt not seen first" and "..., polled"; and, added, "a fatal error, on the line, the halt not seen at the failure" (the failure's own halt, without the host's first) |
| `FailCase`'s `UsbXferRetained` checks | c | `UsbXferRetained` is the EHCI core's alone (`src/ehci/hcehci.c`); the OHCI core holds no transfer, and on the contract a transfer kept is told by `RdcuSvcXferKept` (`test_ohci_ct` `TestPowerPublicRetire`) |
| `HaltAtRequest(0)`, `HaltAtRequest(1)` | a | `test_ohci_ct` `TestHalt`, "the halt with no turn" and "the halt ignored" (500 stalls of 100 us, kept, told); the log line and Running unchanged (b) ctirq "a fatal error, on the line, the host's halt not seen first" |
| `HaltDuringUnlink(0)`, the halt while the unlink sleeps | b | ctirq "the host's halt while a bulk endpoint's unlink sleeps": seen, USBRESET after the unlink, the second turn writing nothing |
| `HaltDuringUnlink(1)`, the halt between the unlink's read and write | a | `test_ohci_ct` `TestHalt`, "the halt inside a list unlink's turn", in the contract's form: the halt takes no lock and waits on the turns' count (design record 0056, section 5.7), so a halt made inside the turn is not proven and the second half writes nothing; the seam's form, the halt run as the lock is let go and seen, has no counterpart |
| `FailAfterReset` | b | ctirq "a start that fails after its reset", in the contract's form: the start's allocations precede its reset (`test_ohci_ct` `TestStartResetWindow`), so the failure after it is a HostControllerReset that never ends; bus mastering off again, the decoding left on. Both `OhciStart` and `OhciCtlStart`'s failed start turn it off, so no single altered copy of either is rejected; the copy that leaves it off before the reset is |
| `SwitchOnDone`, the switch on with a done queue pending | b | ctirq "the switch on with a done queue pending" |
| `SwitchOnDone`, the switch off with a done queue pending | b | ctirq "the switch off with a done queue pending", in the contract's form: the switch off leaves the queue to the next deferred run, which walks and acknowledges it, enabling nothing |
| `SwitchOnDone`, refused: all ones inside the section | b | ctirq "the switch refused: all ones inside the section": `RDCU_E_FAILED`, the contract's answer for a controller unreadable but not marked gone (`rdcuhost.h`, `RdcuCtlDelivery`) |
| `SwitchOnDone`, refused: the setting 0 | b | ctirq "the switch refused: a polled start": `RDCU_E_PARAM`, nothing written |
| `Pending` | b | ctirq "the pending step", the step made inside `HsIrqSync` with the lock held as the watchdog makes it |

### test_gone_ohci

| Old case | | Where, or why |
|---|---|---|
| `RemovedStop` | b | ctirq "the stop of a controller marked removed, with a device": not proven, kept, logged once, told once, no register touched, nothing given back by the detach, the closes, the release or the destroy |
| `KeptThenHalted` | b | ctirq "kept by a halt not seen, in USBRESET after" |
| `AllOnesAtStop` | a/b | (a) `test_ohci_ct` `TestStop`, "the stop not proven: all ones"; its log line, "its halt not seen at the stop", once (b) ctirq "all ones at the stop, not marked removed" |
| `AllOnesAtRelease` | b | ctirq "all ones at the release" |
| `ShutdownRemoved(0)`, `ShutdownRemoved(1)` | c/b | `UsbShutdown` was the seam's, in `src/common/usbdisc.c`, gone with it; OHCI's `RdcuCtlShutdown` answers FALSE. The behaviour it read, the stop of a removed controller with a device whose descriptors are not given back, (b) ctirq "the stop of a controller marked removed, with a device" and "the stop of a controller its poll marked removed, with a device" |
| `ShutdownHealthy` | a | `test_ohci_ct` `TestStop` "the stop proven after the state lags" and `TestRetire` "the retirement after a halt proven" (every block given back) |

### test_bios_ohci (OHCI's firmware model)

| Old case | | Where, or why |
|---|---|---|
| `Lifecycle`, the take-over | a/b | (a) `test_ohci_ct` `TestBios`, "taken from the firmware"; Saved, Noted, the firmware's release (b) ctirq "the lifecycle: the take-over" |
| `Lifecycle`, a restart with InterruptRouting already clear | b | ctirq "the lifecycle: a restart with InterruptRouting already clear" |
| `Lifecycle`, a restart that fails before its take-over | b | ctirq "the lifecycle: a restart refused before its take-over", the contract's form: `OHC` is made at the create, so the start's allocation that failed before the take-over has no counterpart; a start refused before its bring-up writes nothing and Owed is kept |
| `Lifecycle`, the hand-back answered within the bound | a/b | (a) `TestBios`, "given back"; the order (HcControl 0, every interrupt masked, every status cleared, the Command register put back, OwnershipChange, MasterInterruptEnable, the request last), an event latched at every write and the host's line asserted at no point, no schedule register written, no sleep, USBRESET held 50 ms before the request (b) ctirq "the lifecycle: the hand-back, answered within the bound". HceControl and A20State are not read: the window the case gives the core is 256 bytes, HceControl at 100h outside it; every write of the hand-back is listed and none is past the root ports |
| `LatePoll`, then a retry, then a start | b | ctirq "the firmware answering just after the last poll", "the firmware answering late, then a retry", "the firmware answering late, then a start takes it again" |
| `AfterReturn`, two cases | b | ctirq "answered after the call returned, then a retry" and "..., then a start" |
| `StartOutstanding`, answered just after its first read; no answer in 1,000 ms | b | ctirq "a start with Offered set, answered just after its first read", "a start with Offered set and no answer in 1,000 ms" |
| `StartOutstanding`, a start that fails before its take-over | b | ctirq "a start with Offered set refused before its take-over", the contract's form as in `Lifecycle` |
| `Retries`, two cases | a/b | (a) `test_ohci_ct` `TestIntxBiosRetry` (the retry reissuing only an outstanding offer); only HcCommandStatus 00000008h written, then a retry answered (b) ctirq "never answering, then a retry" and "never answering, then a retry answered" |
| `NeverOwned`, two cases | a/b | (a) `TestBios`, "the hand-back with nothing owed"; nothing written, in USBRESET and in USBOPERATIONAL (b) ctirq "InterruptRouting never set, USBRESET" and "..., USBOPERATIONAL (a BIOS driver)"; `RDCU_BIOS_NOT_ACQUIRED` answers `RDCU_OK` on the contract |
| `Command`, five cases | b | ctirq "the Command register as the firmware had it", "memory decoding kept on for the polls", "all ones at the hand-back", "all ones from the Command register alone" (the fake's `PciReadFail`), "all ones in the poll after the request"; a refusal answers `RDCU_E_REFUSED` |

### test_sched_ohci

| Old case | | Where, or why |
|---|---|---|
| `Intervals` | b | ctsched "intervals, full and low speed" and "closes, a cancel and a reset" |
| `Spread` | b | ctsched "eight endpoints of 8 ms" |
| `Budget` | b | ctsched "the frame's budget", "a hub's status endpoint", "a close gives the time back", "isochronous endpoints charged in every frame" |
| `StartCase` | b | ctsched "the start" |
| `Control`, four cases | b | ctsched "a control IN with a data stage", "a control IN answered short", "a control OUT with no data stage", "a control request the device does not support"; the control pipe opened from a descriptor through `UsbOpenPipe`, not endpoint 0 |
| `Bulk`, five cases | b | ctsched, the same names; before "a bulk IN stalled" the pipe is reset after the DataOverrun that halted it |
| `Interrupt` | b | ctsched "an interrupt IN polled" |
| `Isochronous`, two cases | b | ctsched "an isochronous IN" (each packet's frame read, consecutive from the transfer's) and "an isochronous OUT" |
| `IsoSlice`, three cases | b | ctsched "an explicit start, its frame and StartFrame", "late packets not linked", "a start outside the window" |
| `Cancel` | b | ctsched "a bulk OUT cancelled part-way" and "a bulk OUT cancelled before it moved a packet" |
| `ReleaseAfterHalt`, the release refused until the halt reads back, then freeing | c/a | on the contract a stop whose halt is not proven keeps the memory for the run and the release frees nothing (record 0056, section 5.5), so a release after a late halt has no path; (a) `test_ohci_ct` `TestStop`, "the stop not proven: the halt ignored", "the release gave nothing back" |
| `Sizes` | b | ctsched "sizes" |
| the build with `SCHED_BEFORE` | c | a build against the core before record 0021, which no longer exists |

### test_ohci_done

| Old case | | Where, or why |
|---|---|---|
| `AfterWriteBack` | b | ctdone "the ED's head at its tail before the done queue is written" |
| `ShortPacket` | b | ctdone "a short packet on the first of two TDs" |
| `Cancel(1)` | b | ctdone "a cancel, the queue written during its wait" |
| `Cancel(0)` | b | ctdone "a cancel, the queue never written" |
| `Close` | b | ctdone "a close with a TD out" (the Zombie list, freed by the next close) |
| `CloseDuringPoll` | b | ctdone "a close while a poll walks the done queue", in the contract's form: the write of ControlListFilled and BulkListFilled is made under the lock, so the other processor's deferred run is made as that lock is let go, after the ED has left its list |
| `UnknownThenKnown` | b | ctdone "a done queue address of an ED on no list at one walk, back at the next" |
| `IsoCloseDuringQueue` | b | ctdone "an isochronous pipe closed while its ITD is in the done queue"; the ITD is submitted through `UsbSubmit`, not `IsoSubmit` |
| `Stranger` | b | ctdone "a done queue naming no descriptor of ours" (held DONE_WAIT_WALKS - 1 walks, then logged once) |
| `SubmitDuringCancel` | b | ctdone "a transfer submitted during the core's cancel", in the contract's form: the aborted transfer's callback runs in the deferred run the cancel asks for (`HsPollAfter`), not in the cancel's own `UsbPollAll` |
| `SubmitFromCancelPoll` | b | ctdone "a transfer submitted from a callback after the cancel", the same form |
| `RemovedStop(0)`, the shared stop, gone | b | ctdone "the shared stop, gone": `RdcuCtlStop` with gone; the device detached, the transfer aborted and called back, not proven, kept, told once, no register written, the close and the release freeing nothing. In the contract's form the host fences a removed controller, so the retirement takes the TDs back and the ED stays its pipe's |
| `RemovedStop(1)`, marked removed before the stop | b | ctdone "the shared stop of a controller marked removed" |
| `RemovedStop(2)`, a poll during the detach finds it removed | b | ctdone "the shared stop, a deferred run during its detach reading all ones", in the contract's form: the stop has ended Running before the detach and `UsbPollOne` polls only a running controller (record 0110), so the run reads no register and marks nothing; the halt is proven and endpoint 0's ED given back, and the seam's race has no window |
| `RemovedStop`, the pipe closed by a class driver's detach | b | the close made by the client with `UsbClosePipe` after the stop, its taking nothing back read in the three cases above; not by a class driver's detach, the class table's registration being removed by the same task, and on the contract the stop's detach closes only endpoint 0 |
| `RemovedStop`, `UsbRemoveController`'s retirement | c | `UsbRemoveController` was the seam's and is gone; the release's refusal is (b) ctdone "the release frees nothing of a removed controller" |
| `MaskedWithTimer` | a/b | (a) `test_ohci_ct` `TestWatchPollTook`, "three PollTook-only looks switch OHCI to polling"; with completions every 10 ms and looks every 200 ms through `RdcuCtlWork`, moved by 801 ms with no claim (b) ctdone "the watchdog: the line masked, a timer poll every millisecond" |
| `Interleaved(5, 0)`, `Interleaved(19, 0)` | b | ctdone "the watchdog: the line delivered, every poll ahead of the handler by 5 ms" and "... by 19 ms" (the handler `RdcuCtlInterrupt`, the claims `USB_HC.IrqClaims`) |
| `Interleaved(40, 1)` | b | ctdone "the watchdog: the line delivered, the handler held past the threshold" |
| `HeldAt(1600, 1632, 0)`, `HeldAt(1600, 1648, 1)`, `HeldAt(1000, 1035, 0)` | b | ctdone "the threshold: a 16 ms clock, one step after first sight", "... two steps after first sight", "the threshold: a 1 ms clock, 35 after first sight" |
| `HeldAt(1000, 1036, 1)` | a/b | (a) `TestWatchPollTook`, "aged deferred walk acknowledged WDH without an ISR claim" (at 36); the note cleared after the walk (b) ctdone "the threshold: a 1 ms clock, 36 after first sight" |
| `Clocks`, its three kinds | b | ctdone "the threshold: a clock of 16 ms steps, floored", "... rounded to the nearest 16 ms", "... whose readings jitter within one step"; each sight is 128 ms after the last, a whole number of steps, so that the fake's clock never moves back |
| `NotePerQueue` | b | ctdone "the note: queue A walked by EdWaitBack, queue B aged from its own sight" |

### test_ohci_parts

| Old case | | Where, or why |
|---|---|---|
| `Setting`, 0: no budget, nothing logged | b | ctparts "the setting 0" |
| `Setting`, the setting asked once | c | the core no longer asks for a setting by name: `UsbCtlStart` latches `RDCU_START.Settings` into `USB_HC.Set` (`src/common/rdcuctl.c`) and `HsGetConfig` reads it (`src/include/usbhsvc.h`), so there is no read to count |
| `Setting`, 1 and 2 raised to 3 | b | ctparts "the setting 1", "the setting 2" |
| `Setting`, 32 taken and logged | b | ctparts "the setting 32" (logged once) |
| `NoBudget`, a bulk OUT of 64 KB | b | ctparts "no budget: a bulk OUT of 64 KB" |
| `NoBudget`, not page aligned | b | ctparts "no budget: a bulk OUT of 48 KB not page aligned" (the old case submitted 0xC000 bytes) |
| `NoBudget`, a control OUT of 2,048 bytes | b | ctparts "no budget: a control OUT of 2,048 bytes" |
| `InNotSplit` | b | ctparts "a bulk IN of 64 KB under the budget 32" |
| `BulkParts`, three cases | b | ctparts "a bulk OUT of 64 KB under the budget 32", "a bulk OUT of 64 KB not page aligned under the budget 32", "an interrupt OUT of 4,096 bytes under the budget 32" |
| `ControlParts(32)`, `(9)`, `(3)`, `(1)` | b | ctparts "a control OUT of 2,048 bytes under the budget 32", "... 9", "... 3", "... 1" |
| `SecondPartError` | b | ctparts "a stall on the second part" |
| `CancelAtBoundary`, three cases | b | ctparts "a cancel at a part boundary", "a deferred run during the cancel's wait, the first part retired", "a cancel before the first part retired"; on the contract the completions come at the next deferred run, so each cancel is followed by one |
| `WaitsForDoneQueue`, two cases | b | ctparts "a part not continued before its TDs come back", "a part of two TDs, its TDs back at two write-backs" |
| `ZlpLastPart`, three cases | b | ctparts, the same names |
| `ZlpOwnPart`, 32 and 64 packets | b | ctparts, the same names |
| `ZlpOwnPart`, the data in eleven TDs | b | ctparts "the zero-length packet, no budget: the data in every free TD", in the contract's form: a bulk ED has 32 TDs now (`OhciPipeOpen`), so the data takes 31 TDs of 8 KB |
| `ZlpOwnPart`, TDs held out on the done queue | b | ctparts "the zero-length packet, no budget: TDs held out on the done queue", 29 of the 31 free TDs held, two left; related (a) `test_ohci_ct` `TestQueue` mode 26, "one free work slot cannot hold data and a ZLP" |
| `ZlpNoCase`, three cases | b | ctparts, the same names |
| `ZlpStall`, two cases | b | ctparts, the same names |
| `ZlpCancel` | b | ctparts, the same name |

Related, (a): `test_ohci_ct` `TestQueue` modes 15, 21 and 6 hold the budget's parts on a queued ED ("oversized OUT budget starts a solo transfer", "parts-needing OUT waits for a nonempty queue", "OUT budget applies across the ED").

### test_ohci_ctlsplit

| Old case | | Where, or why |
|---|---|---|
| `Lengthwise`, every length, offset and budget | b | ctparts "every length and offset, budget B, packets of M", twelve cases (B 0, 3 and 32; M 8, 16, 32 and 64) |
| `Lengthwise`, the parts of 65,535 bytes | b | ctparts "the parts of 65,535 bytes" and "..., budget 3" (the suite's own count of parts, against which every case is read) |
| `Lengthwise`, the budget not undone by the rounding | b | ctparts, the same name |
| `AsBefore` | b | ctparts "2,048 bytes as before the split" |
| `Shorts`, a short packet in each part, the done queue on time and late | b | ctparts "a short packet in each part" and "a short packet in each part, its done queue late" |
| `Shorts`, ending at a page's end | b | ctparts "a short packet that ends at a page's end" |
| `Failures`, a failure in each part | b | ctparts, the same name |
| `Failures`, STATUS failing | b | ctparts, the same name |
| `Cancels` | b | ctparts "a cancel at each point" |
| `Fatal` | b | ctparts "a fatal error after 0 parts" to "... after 3 parts": UnrecoverableError, then a deferred run; failed, the transfer ended once with `USB_ERR_IO` |
| `Fatal`'s `UsbXferRetained` | c | `UsbXferRetained` is the EHCI core's alone; the OHCI core holds no transfer |

Counted by row, 109 rows (a row may hold several calls of an old suite's
`main`, each named in it): 90 (b), 8 (a/b), 4 (a), 5 (c), 1 (c/b) and 1
(c/a); the two notes of related coverage are not rows. No case was judged
(c) for anything but behaviour that no longer exists under `src/`.

## The altered copies

`tests/test-ohci-seam-mutations.py` first requires the unaltered tree to
pass the four suites with both kits, then makes each of 79 altered copies
of `src/ohci/hcohci.c`, `src/common/usbxfer.c` or `src/common/rdcuctl.c` in
a temporary copy of the tree and requires its suite to fail with both
kits, each in the case named; each copy's output is deleted once judged
and the readings are kept in `out/test-ohci-seam-mutations.log`. The
copies, by group:

- ctirq (29): the handler's acknowledgement and its mask of
  WritebackDoneHead, a polled handler's reads, all ones marked removed and
  kept, a removed controller's ports, the failure's ending of transfers and
  its kept memory, bus mastering at the start and before the reset, the
  removed stop's log, the release reading all ones, the switch on's enables
  and its refusal, the switch off's mask, the pending step, OwnershipChange
  before the request, the mask before a forced take-over, the first write
  with no SMM driver, Owed at the take-over, the hand-back's order and its
  50 ms, a retry's one write, all ones after the request, the poll's bound,
  the request first at a start with Offered set, Offered cleared at its
  bound, the unlink's second turn after the host's halt, the Command
  register written only when it differs and refused unreadable;
- ctsched (17): the tree's leaves, an interrupt ED's link and unlink in its
  node's chain, the budget's limit, a hub's placement, a close's charge
  given back, the host delay, an isochronous charge given back, the status
  stage's direction, DataOverrun as babble, the cancel's toggle carry and
  the carry kept, isochronous packets in consecutive frames, an
  isochronous packet's length, the late packets, an interrupt ED's period,
  the start's figures;
- ctdone (18): a transfer completed only once its TDs are back, the Zombie
  lists and the walk through them, an unknown address held, kept and
  logged once, `EdWaitBack`'s walk, the cancel's take-back, the note per
  queue, the age of 36 ms both ways, the poll's walk counted, a masked
  WritebackDoneHead the poll's at once, the stop gone marking removed, a
  removed controller's stop, no poll of a stopped controller;
- ctparts (15): the setting raised and logged, the budget on a bulk OUT
  and never on an IN, a control part's two steps for SETUP and STATUS, the
  next part only once the TDs are back, no part in the cancel, only
  returned TDs reused, the zero-length packet within the budget, rounding
  on a part's last TD and on every control data TD, a control data TD of
  two pages at most, ControlListFilled per part, later control data TDs
  from the carry, a short control IN ending the stage.

Under GCC 32-bit (WSL, `-Wall -Wextra`, not a reading) the unaltered tree
passes the four suites and each of the 79 altered copies fails its suite in
its case with no build warning. At `6c126801` three copies written as
`if (0)` left code Open Watcom 2 reports unreachable (W201), a build
warning that fails the copy's build before its case can be read; at
`a47dee81` they take a condition that is false at run time instead.

Reading, on the second build machine, of `a47dee81`: the unaltered tree
passes the four suites with both kits, and all 79 altered copies are
rejected in both host builds in their cases ("79 altered copies, 0 not
rejected as required"). A single reading.

After them the script makes 75 more, 154 in all: the copies the interim
seam's own records name, made again against the suites that took their
cases ([seam-altered-copies.md](seam-altered-copies.md) sets each old
copy beside its successor). A copy is rejected only when both kits built
it without a warning and its named case failed
(`tests/seam_mutations.py`).

Readings, on the second build machine: of `832c1a80`, 151 of the 154
altered copies rejected in both host builds; two of the other three were
not built without a warning by Open Watcom 2 and the third ended by an
access violation with MSVC 6.0, no reading. Their alterations written
again, the three are rejected in both host builds at `81981f80`. That
third one, the free TD not consulted, was written once more after it, to
read no entry past the free ones, and is rejected in both host builds at
`a15f483c` on the development machine, not read on the second. Single
readings.
