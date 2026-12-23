# The interim seam's cases of the shared layer on the fake host of the contract

Release 2's task 2.3-2, the shared layer's part. Record 0056's step 11
deleted the interim seam's fake (`tests/host/fakeseam.c`) and the suites
over it; section 13.4 named, for the shared layer, `test_class`,
`test_ctlseam`, `test_sleep`, `test_stopdrain` and `test_twohc` (the drain's
wait for another processor's run, the hand-back's order and the hub's model
not covered), `test_bios_order` (the walk of the hand-back across the
types), `test_ttclear` and `test_hubmtt` (the hub's answering model),
`test_irq_thread` (the interrupt switch and the watchdog against a second
thread) and `test_disc` (discovery); `test_isoseam` (the isochronous slice), which
section 14 names, is read here too. Each old suite was read as it stood
before that step (`git show 3180b982^:tests/host/<suite>.c`) and every case
was checked against today's suites of the shared layer (`test_ctlcommon.c`,
`test_ctdev.c`, `test_front.c`, `test_hsvc.c`) and the cores' contract
suites (`test_uhci_ct.c`, `test_ohci_ct.c`, `test_ehci_ct.c` with
`irq_watch_cases.h` and `firmware_record_cases.h`), and against the cores'
own seam-case suites on their branches (`test_uhci_ctirq.c`,
`test_ehci_ctchip.c`, `test_ehci_ctirq.c`), whose per-core take-over,
hand-back, interrupt path and suspend entries are theirs.

The base is the core at `0d9d07bc` with task 2.3-2's removal of the shared
layer's functions no host calls (`UsbOpenStreams`, the class registration
with its service and tick lists, `UsbDmaRemoved` with the spare pools,
`UsbCheckDeviceStrings`; record 0056, section 15) applied; the cases that
read only what that removal took are (c), with that reason.

The cases not covered are in five new suites, four of them over one model
core:

- `tests/host/ct_model.h`: a model core of two controllers over the shared
  layer's contract build, each with its own host (`RDCU_HOST`), as
  `test_ctlcommon.c`'s model is for one: a table of operations that counts
  what it is asked, root ports whose status the case sets, a poll in
  deferred context that answers each control transfer in flight, a cancel
  that reports a split in flight behind a high speed hub for a Clear TT
  Buffer as the EHCI core's cancel does, and a device model: a hub whose
  device protocol and configuration each case gives, with its hub
  descriptor, port status, `SET_INTERFACE` and `CLEAR_TT_BUFFER` answered
  as the case says (answered, stalled, not answered, or a split's
  transaction error), and plain full and high speed devices. Every setup
  packet is kept in order, with its device, and every line of the shared
  layer's log (through `UsbLogTap`). Each host's wait hook makes its own
  controller's deferred run at each virtual millisecond. Every device is
  enumerated through the work entry's pass (`UsbCtlWork`): a hub on a root
  port by the port poll and the hub class (`HubAttach`), its children by
  the hub's service.
- `tests/host/test_ct_drain.c`: the drain's epochs (`UsbXferDrainOpen`,
  `UsbXferDrain`), two controllers' done lists, the removal's end
  (`UsbXferRemoved`), a transfer the core's release ends, the pools, one
  controller stopped while the other runs on, a release that refuses, the
  interrupt entry of each controller, a cancel from a callback of a queue
  that reads empty, the start's PCI Command register. It includes
  `src/common/usbxfer.c` and `dmapool.c`, as the seam's `test_stopdrain.c`
  and `test_twohc.c` did, to play another processor's run with the code
  the deferred run uses (`DoneTake`, `DoneRun`) and to read a pool's
  pages. Built with `FH_DMA_MAX=600`, so that one controller's pool can be
  exhausted at its 512 pages.
- `tests/host/test_ct_hub.c`: the hub class's multiple-TT setting
  (`HubSelectTt`, `HubMttEndpoint`), its Clear TT Buffer service
  (`UsbTtClearReport`, `UsbTtClearSend`, `UsbTtClearForget`,
  `UsbTtClearOpen`, `UsbTtClearKeepAddress`, `UsbTtClearTake`, the hub's
  detach) with the shared layer's hold (`UsbSubmit`, `UsbCancelPipe`, the
  synchronous transfer), the class table of the hub class alone, and two
  controllers' own hubs. It includes `src/common/usbhub.c` to read a hub's
  entries.
- `tests/host/test_ct_sleep.c`: the shared layer's part of a suspend and
  resume with the devices kept: the marks (`UsbCtlSleepMarks`), the walks
  that pass a sleeping controller and a sleeping hub over, the resume's
  detach and wake (`UsbCtlResumeDevices`, `UsbCtlWakeDevices`), the failed
  sleep's stop (`UsbCtlSleepFailed`) and the stop of a sleeping
  controller. It includes `src/common/usbhub.c`. The host's upcall at a
  device's absence records whether the device or its controller was still
  marked.
- `tests/host/test_ct_irqthread.c`: the interrupt switch
  (`UsbControllerInterrupts`, `UsbControllerPolled`) and the watchdog's
  pending read (`UsbIrqWatch`) against a second thread, over a model core
  of its own with one transaction cause, one fatal cause, an enable
  register and a PCI line enable, giving the steps (`HCD_OPS.IrqStep`), the
  handler and the poll. It includes `src/common/usbxfer.c` with the
  controller lock and `RdcuSvcIrqSync` led through its own functions, which
  call the fake's and mark the points of the entry. The second thread (the
  deferred run or the host's handler) is a fiber of the build host's own (a
  ucontext elsewhere), as `test_ehci_ct.c` runs its own: started at the
  point a case names, it runs until it ends or must wait, for the lock
  while the entry's thread holds it, or, as the handler, while the entry's
  thread is inside the exclusion; the waiting thread runs as soon as what
  kept it out is let go. So each case reads one interleaving, and a thread
  kept out is seen not to have ended when the point is left.
- `tests/host/test_ct_iso.c`: the isochronous slice on the frame axis
  (`src/common/usbiso.c`: `UsbFrame`, `UsbIsoInfo`), on a controller and a
  pipe made by hand with a modelled frame counter. Section 13.4 does not
  name its old suite, `test_isoseam`, which section 14 lists among those
  deleted.

Each suite's checks print `FAIL [case] check` with the case's whole name.
No file under `src/` was changed for these cases. The fake host has one
addition for them, `FhMemHold` with `FhMemDrop` (`tests/host/fakehost.c`): a
block given back is counted, its storage kept, so that a controller freed
too early fails a check of the removal's cases in place of the program.

## Readings

Host readings, on this machine, of the five suites as committed:

| Suite | MSVC 6.0 | Open Watcom 2 |
|---|---|---|
| `test_ct_drain` | 358 checks passed, exit 0, 0 build warnings | 358 checks passed, exit 0, 0 build warnings |
| `test_ct_hub` | 885 checks passed, exit 0, 0 build warnings | 885 checks passed, exit 0, 0 build warnings |
| `test_ct_sleep` | 183 checks passed, exit 0, 0 build warnings | 183 checks passed, exit 0, 0 build warnings |
| `test_ct_irqthread` | 533 checks passed, exit 0, 0 build warnings | 533 checks passed, exit 0, 0 build warnings |
| `test_ct_iso` | 30 checks passed, exit 0, 0 build warnings | 30 checks passed, exit 0, 0 build warnings |

Run as `scripts\test-usb.ps1 -Compiler msvc6 -Suite test_ct_drain,test_ct_hub,test_ct_sleep,test_ct_irqthread,test_ct_iso`
and with `-Compiler ow`. Nothing here was read on a controller or in an
emulator.

## The cases

(a) covered already, where; (b) moved, the new suite and case; (c) not
moved, why. A case of an old suite is one call of its `main` (or one of its
named sub-cases) unless a row splits it. drain, hub, sleep, irqthread
and iso stand for the five new suites.

### test_class

| Old case | | Where, or why |
|---|---|---|
| an HCD-only build: nothing claimed, the build note | b | hub "the class table, the hub class alone": a storage, a vendor and a hub interface of setting 1 bound by nothing, nothing sent, "no driver for this device (no class driver in this build)" logged; `UsbClassRegistered` (c), gone with task 2.3-2 |
| the lists call nothing with no class registered (`UsbClassDetach`, `UsbClassArrival`, `UsbTick`) | c | `UsbTick` and the service and tick lists went with the seam and task 2.3-2; the table's one entry, the hub class, has no arrival or detach call; the device layer's calls at the arrival and the detach (`UsbDlArrival`, `UsbDlDetach`) are `test_ctdev`'s |
| the registrations, a null entry refused, the count | c | `UsbClassRegister` and `UsbClassRegistered` went with task 2.3-2 (record 0056, section 15) |
| a table registered again (record 0054) | c | the same |
| binding by class and subclass, the first entry that accepts, alternate settings other than 0 not offered, `CLAIMS_ALL` | b/c | an alternate setting other than 0 and an interface of another class offered to no entry, a hub interface of setting 0 offered to the hub class (b) hub "the class table, the hub class alone"; the hub's own binding through enumeration (b) every hub of hub; binding among several entries and `CLAIMS_ALL` (c): the table holds the hub class alone since task 2.3-2, whose entry has no subclass rule and no flag, so `MarkClass` is reached by no entry |
| the arrival, detach, service and tick lists in the order registered | c | gone with the registration (task 2.3-2) |
| an unbound device with classes registered: no build note | c | the table is never more than the hub class |
| the table's limit | c | no registration |
| `UsbCancelPipe`'s return at once on a queue that reads empty, from a callback | b | drain "a cancel of a queue that reads empty, from a callback", the callback made by a deferred run |

### test_stopdrain

| Old case | | Where, or why |
|---|---|---|
| (a) a run parked at the detach, waited out | b | drain "a run parked when the drain opened": the drain's functions, which the seam's stop called, called themselves; on the contract the stop calls neither (record 0056, section 5.5: the callbacks are the deferred run's and the release's, after the close), so the cases read `UsbXferDrainOpen` and `UsbXferDrain` as they stand |
| (b) a second stop, the epoch opened again | b | drain "a second drain, the epoch opened again" |
| (c) nothing parked, no wait | b | drain "nothing parked", called back by the controller's own deferred run |
| (d) a run taken before the stop began not waited for | b | drain "a run taken before the drain opened" |
| (e) the other processor between a run's two callbacks | b | drain "a run with the other processor between its two callbacks" |
| (f) a stop called from a callback of a run taken before it | b | drain "a drain called from a callback", the run the callback is part of of the same controller, the drain in work context as the seam's work-context callback had it |
| (g) the same, a run taken during it | b | drain "a drain called from a callback, a run taken during it" |
| (h) a suspend whose ended transfer another processor took | c | `UsbSuspendController` went with `usbdisc.c`; no suspend of the contract (the cores' `RdcuCtlSuspend`) opens a drain |

### test_twohc

| Old case | | Where, or why |
|---|---|---|
| `OwnOrder` | b | drain "each controller's callbacks in its order", each list made by its own controller's deferred run |
| `NotPolled` | b | drain "a list of a controller not polled" (`UsbPollOne`) |
| `StopOther` | b | drain "a drain waits for its own runs only" |
| `StopOwn` | b | drain "a run parked when the drain opened" |
| `Retained` | b | drain "a retained transfer's end on its own controller's list" |
| `Refused` | b | drain "a refused submit" |
| `Loose` | b/c | on no controller's list, on the list of none (b) drain "an end with no owner"; called back once by the next poll (c): the list of no controller had one reader, `UsbPollAll`, gone with the seam, and nothing reads it now (an open point of this record) |
| `StopFromOther` | c | a callback is made in deferred context and the stop is a work entry (rdcuhost.h); a stop from a callback has no path on the contract |
| `RemoveFromOther` | c | the same, and `UsbRemoveController` went with `usbdisc.c` |
| `RemovedInRun` | b | drain "a controller removed while a run of its own goes on", on `UsbXferRemoved` |
| `RemovedByOwn` | b | drain "a controller removed from its own callback" |
| `EndedAtRelease` | b | drain "a transfer ended by the release" (`UsbCtlRelease`'s run after the core's release) |
| `Pools` | b/c | each controller's pool, its pages, a block given back, one exhausted at 512 pages and the other not, a class with no free block, none above a page, a free before the first block, a kept controller's pool and pages kept (b) drain "a pool for each controller"; the pool of no controller (`UsbDmaAlloc`, question 1480) and a removed controller's pool taken by the next (`DmaSpare`, task 2.3-2) (c), both gone |
| `HubsOwn` | b | hub "each controller its own hubs", each controller's work pass sending its own requests (the seam's one worker for every controller is the host's on the contract) |
| `Generations` | a/c | a device's generation new at each attach (a) `test_ctlcommon` `TestTwoStarts`, "attached, its generation new"; one slot shared by two controllers (c): each controller has its own slots on the contract (`USB_HC.Devs`, design record 0056, section 5.1) |

### test_ctlseam

| Old case | | Where, or why |
|---|---|---|
| (1) two controllers, the second stopped, released and removed while the first runs on | b/c | drain "the second stopped, released and destroyed while the first runs on"; the table's slots, `UsbHcCount` and the removal's log line (c), the host's (record 0056, G-a) |
| (2) the add's refusals | c/a | `UsbAddController` went with `usbdisc.c`; discovery is the host's (G-a); the AMD-8111's EHCI refused at the create (a) `test_ehci_ct` `CaseCreate` |
| (3) each walk with a NULL slot | c | the walks over every controller (`UsbPollAll`, `UsbInterruptAll`, `UsbWorkerIteration`, `UsbInit`, `UsbShutdown`) went with the seam; each entry of the contract is one controller's |
| (4) an added controller not started | c | the same walks |
| (5) the lowest free slot reused | c | the table of controllers went with the seam |
| (6) the removal refused | c | `UsbRemoveController` went with the seam; the destroy's order is the host's |
| (7) a kept controller retired | a/b/c | the stop and the release keeping the memory, the start refused (a) `test_ctlcommon` `TestStopUnproven`; a release answering `USB_ERR_IO` or `USB_ERR_BUSY` keeping it (b) drain "a release answering USB_ERR_IO" and "a release answering USB_ERR_BUSY"; `Retired`, the slot and the walks (c): `Retired` is set by nothing under `src/` and the table is the host's |
| (8) gone, each type, by the stop or by the poll, the fence refused | a | `test_ctlcommon` `TestStopGone(TRUE)`, `TestStopGone(FALSE)` (removed and kept, the fence asked, the transfers ended after it or held when it is refused, nothing of the core's freed) and `TestNotices`, "removed by a poll"; the stop's marks are the shared layer's for every type |
| (9) a transfer the stop ends called back | a | `test_ctlcommon` `TestStopProven` ("both called back, by the release") and `TestKick` (by the deferred run): on the contract the callbacks follow the stop (record 0056, section 5.5) |
| (10) companions linked | c | the companion link (`USB_HC.Ehci`) is set by nothing under `src/` on the contract; its one reader left, `UsbPortPoll`'s test of a sleeping EHCI, is read by `test_ehci_ctsleep`'s companion cases with the link made by hand |
| (10a) a card put back | c | the same, and the table |
| (10b) the debug level at each add | c/a | read at the add by `usbdisc.c`, gone; the level latched at each start (a) `test_ctlcommon` `TestStartChecks`, "the log's level the start's" |
| (11) the interrupt entry | b | drain "the interrupt entry of each controller"; a controller not running answering FALSE, not asked, is a closed controller's on the contract (`UsbInterruptController` tests `Closed` and the window, not `Running`) |
| (12) a start after a stop | a/c | refused while running, kept or removed, a start that fails (a) `test_ctlcommon` `TestStartChecks`; `Failed` and the retry counts cleared (a) `TestTwoStarts` (`Reset`); a start before the release refused (c): the contract's start does not test the release, the host's order (rdcuhost.h) |
| (13) `Hot` | c | set by nothing under `src/` on the contract; the host knows a hot plug |

### test_sleep

| Old case | | Where, or why |
|---|---|---|
| (1) a suspend that keeps the devices, and the walks while it sleeps | b/c | the marks on every device of the controller and on no other's, no stop and no release, the deferred run passing it over and taking its done list, no port read, no hub request, the hub's due service left, an isochronous submit refused, a bulk one taken (b) sleep "the marks and the walks while it sleeps"; on a UHCI or OHCI the bulk submit held until the marks are cleared (b, added: `UsbSubmit`'s rule) sleep "a UHCI's bulk submit while it sleeps" and "an OHCI's ..."; the interrupt entry answering FALSE unasked, in the contract's form: the window the core closes at its suspend (`UsbIrqCloseWindow`) (b) same case; a transfer the core's Suspend ends (c): `UsbSuspendController` went with the seam, the core's entry is its suite's; the companion's ports (c): no companion link on the contract |
| (2) the resume | b/c | the devices on the ports the core keeps kept, the others detached and told absent, the kept hub told to read every port and read at its next service, the marks cleared, the deferred run asked and the worker woken, the other controller untouched (b) sleep "resume kept"; which ports the core keeps, from its port status, and a transfer its Resume ends (c): the cores' (`UhciCtlResume`, `OhciCtlResume`), their suites' |
| (3) a suspend that fails, each answer | b | sleep "suspend or resume fails IO", "... DMAKEPT", "... NODEV": `UsbCtlSleepFailed`, the stop once, the marks cleared before the detach (the contract's stop clears them after the core's stop and before the retirement and the detach), every device detached, not released, the other controller untouched |
| (4) a resume that fails or finds the state lost | b | the same cases, and sleep "resume LOST" |
| (5) a table without the pair | c | `USB_SLEEP_STOPPED` is set by nothing under `src/`; every core of the contract has its own suspend and resume entries |
| (6) the refusals | a/c | the cores' entries refuse (`test_uhci_ct`, "idle power entries busy", "second suspend busy"); the shared layer has no suspend entry of its own to refuse |
| (7) Clear TT Buffer requests on a sleeping hub, queued before and during the sleep | b | sleep "clear TT queued before the suspend" and "clear TT queued while sleeping" |
| (8) a stop and a shutdown of a sleeping controller | b/c | the stop (b) sleep "stop while sleeping"; `UsbShutdown` (c), gone with the seam |

### test_bios_order

| Old case | | Where, or why |
|---|---|---|
| the walk's order: the releases first, then OHCI, UHCI, EHCI, xHCI, each in the table's order, a NULL slot and a retired controller passed over, the log line | c | `UsbBiosReturnAll` went with `usbdisc.c`; which functions of a PCI device go back together and in what order is the host's (rdcuhost.h, `RdcuCtlBiosReturn`; record 0056, G-f) |
| a second walk | c | the same |
| a refusal does not stop the walk | c | the same |
| nothing to relinquish is not a failure | c/a | the walk (c); a core answering `RDCU_OK` with nothing owed (a) `test_uhci_ct` ("nothing owed after"), `test_ohci_ct` ("nothing to give back") |
| a removed controller in the walk | c/a | the walk (c); a core refusing a controller gone (a) `test_ehci_ct` (`RDCU_E_REFUSED`), `test_uhci_ct` |
| running, nothing owed | a | each core's `CtlBiosReturn` refuses a running controller first (`RDCU_E_BUSY`): `test_uhci_ct`, `test_ohci_ct` ("refused while running") |
| a device attached, nothing owed | c | the contract's hand-back follows the release (rdcuhost.h), after which no device is attached |
| memory kept, nothing owed | a | each core refuses a controller whose memory is kept first (`RDCU_E_FAILED`): `test_uhci_ct`, `test_ohci_ct` ("refused") |
| removed | a | `test_ehci_ct`, `test_uhci_ct` (`RDCU_E_REFUSED`) |
| running | a | as above |
| a device attached | c | as above |
| released first | c | the release is the host's step before the hand-back, not the hand-back's |
| a release that keeps the state | c | the same |
| a release that keeps the memory | a | a controller kept refused (`RDCU_E_FAILED`), as above |
| memory kept | a | as above |
| already relinquished | a | each core's second call, in the contract's form: `RDCU_OK` with nothing owed, `RDCU_BIOS_NOT_ACQUIRED`, nothing written (`test_uhci_ct` "nothing owed after", `test_ohci_ct` "nothing to give back", `test_ehci_ct`) |
| a table without `BiosReturn` | c | every core's table of the contract has `CtlBiosReturn` (rdcucore.h) |
| nothing owed: no preflight | c | the preflight of a PCI device's group went with `usbdisc.c`; the group is the host's |
| no capability before nothing owed | a | the EHCI core's: `test_ehci_ctchip` (`RDCU_BIOS_NO_CAPABILITY`, branch `wt/core-seam-ehcia`) |
| the groups (ten cases: an EHCI whose stop failed its halt blocking its companions, a companion blocking its EHCI, retired and removed members, a member added and never started, a member not released, a running member, a member with a device attached, a group of another device, kept before busy) | c | the group preflight went with `usbdisc.c` (G-f) |
| the Command register captured before discovery's write | a | on the contract the host gives it (`RDCU_START.PciCommand`): `test_ctlcommon` `TestStartChecks`, "the Command register noted" |
| a UHCI's | a | the same, and drain "the Command register of the start, valid and not" |
| all ones is not captured | b | drain "the Command register of the start, valid and not": the host says it is not valid (`PciCommandValid`), the shared layer notes it not valid |

### test_ttclear

| Old case | | Where, or why |
|---|---|---|
| a split bulk IN ended by a transaction error, its callback submitting again | b | hub, the same name; the new transfer held on the pipe's held list (the contract's form, `UsbDlHold`), deferred, never given to the core until the request is sent |
| a split bulk OUT ended by babble | b | hub, the same name |
| a split bulk IN stalled | c | which errors are reported is the EHCI core's (`CheckQh`), not the shared layer's; `test_ehci_ct` reads the split error that is reported ("split error reports one TT clear"); the stall not reported is owed to the EHCI core's inventory |
| a split control transfer ended by a transaction error, then retried | b | hub, the same name |
| a cancel of an active split | b | hub, the same name; the doorbell (c), the EHCI core's (`test_ehci_ct` "split cancel reports TT clear", "split cancel rings one doorbell") |
| a cancel with nothing active | c | the EHCI core's: its cancel reports only a split still active |
| a synchronous split bulk IN timed out, then retried | c | `UsbTransfer` went with the seam (step 11); the synchronous transfer's inline send before its request is read on the control path, hub "a split control transfer ended by a transaction error, then retried" |
| a cancel of a deferred transfer | b | hub, the same name |
| the hub stalls the request, the hub does not answer the request | b | hub, the same names |
| a control endpoint's two requests both stalled | b | hub, the same name |
| a report merged with one queued | b | hub, the same name |
| a device released with a request queued | b | hub, the same name |
| a device released with nothing queued | b | hub, the same name |
| the hub detached with a request queued | b | hub, the same name, in the contract's form: the hub unplugged from its root port and detached by the port poll, its children first (`UsbDevDetach`, `HubDetach`), so the transfer deferred behind the hold ends with `USB_ERR_NODEV`, its device gone, and is never given to the core (`TtRelease`'s statement) |
| the worker's pass sends the requests first | b | hub "the work entry's pass sends the requests first" (`UsbCtlWork`) |
| a translator per port | b | hub, the same name |
| a request left for address 0 on port 2, both translator kinds | b | hub, the same names |
| a device released from port 3 with a request queued, a translator per port | b | hub, the same name, sent by the work entry's pass |
| reports from ports 2 and 4, both translator kinds | b | hub, the same names |
| a full table | b | hub, the same name |
| no request for a high speed device, an interrupt or isochronous pipe | b | hub, the same name |
| no request for a controller marked removed | b | hub, the same name |
| a device's slot taken again with a request still queued for the first | b | hub, the same name |
| a pipe closed and opened again with its request queued | b | hub, the same name |
| a synchronous control transfer deferred while it waited | b/c | the hold that comes between the synchronous transfer's test and its submission, the transfer held behind it and the caller sending the two requests itself (record 0023, section 8) (b) hub "a synchronous control transfer held between its test and its submission", the other context's report made at the first free of the lock (`FhCtlUnlockHook`); the busy retry (c): on the contract a control transfer behind another is held, not refused busy (`UsbDlAdmit`), so the old path's `USB_ERR_BUSY` retry is not reached by it |

### test_hubmtt

| Old case | | Where, or why |
|---|---|---|
| a hub of protocol 2 with setting 1, RdcUsbHubMultiTt 1 | b | hub, the same name: one `SET_INTERFACE` (interface 0, setting 1) after the hub descriptor and before the first `PORT_POWER`, sent with `HubMtt` 0, the hub not published, no status pipe open and no port powered; `HubMtt` 1 after, the status pipe on 82h, four ports powered, the log line with its suffix; `HubMtt` read through `RdcuDevInfo` also (a) `test_ctdev` `TtCase` |
| a hub of protocol 1, with one setting and with a setting 1 | b | hub, the same names |
| a hub of protocol 2 with no usable setting 1 (none, protocol 1, another interface, no interrupt IN endpoint, an endpoint of bLength 2 as the last bytes, of bLength 6, an interface descriptor of bLength 8) | b | hub, seven cases "protocol 2, ..." |
| setting 1 stalled | b | hub, the same name; also (a) `test_ctdev` `TtCase`, "record 0066: setting 1 stalled" |
| setting 1 not answered, setting 0 answered | b | hub, the same name |
| setting 1 not answered, setting 0 not answered or stalled | b | hub, the same names |
| RdcUsbHubMultiTt 0, not set, or 2 | b | hub, three cases "a hub of protocol 2, RdcUsbHubMultiTt ..."; the 0 also (a) `test_ctdev` `TtCase` |
| a hub at full speed behind a high speed hub's TT, of protocol 0 and of protocol 2 | b | hub "a hub at full speed of protocol 0" and "... reporting protocol 2", the hub at full speed on a root port: the rule reads the hub's own speed alone |

### test_irq_thread

| Old case | | Where, or why |
|---|---|---|
| the switch on with the second thread's poll at each point: a poll that finds nothing, one that fails the controller, one that finds it gone | b | irqthread "the switch on, a poll that ..., <point>", 30 cases, at each of the entry's ten points as the contract's switch has them (lock 1, the test before the PCI step; the PCI step; lock 2, the section with the exclusion). In the contract's form: a poll that fails the controller before lock 1's test leaves nothing written; a poll that finds the controller gone inside lock 2's hold before the step is a failed enable, `USB_ERR_IO` (usbxfer.c: "Inaccessibility during ON is a failed enable until removal is established"), with no unwind's write once the poll kept out has marked it at the lock's release |
| the switch off at each point | b | irqthread "the switch off, a poll that ..., <point>", 26 cases, at each of the thirteen points of the contract's order (lock 1, `IrqToPolled`'s test; lock 2, `IrqPciOff`'s test of a removal; the PCI step with no lock; lock 3, the section): the PCI line disabled before the register mask (record 0109). The gap of record 0052, section 4.3, a write to a function that no longer answers, is now between lock 2's test and the PCI write (three points), answered `USB_ERR_NODEV` |
| a handler in progress when the switch on's, the switch off's and the watchdog's section begins | b | irqthread "the switch on, a handler in progress", "the switch off, a handler in progress", "the watchdog's read, a handler in progress" |
| a handler that starts inside the section | b | irqthread "the switch on, a handler that starts inside the section" |
| both threads running freely | b | irqthread "both threads running, a switch of thread at every point": 500 switches on and off, the second thread's handler and poll let run at every point of each |

### test_disc

| Old case | | Where, or why |
|---|---|---|
| each of its 23 cases (single- and multi-function devices, functions kept by the host and its rule, identities beside the value, the rule broken, absent devices, buses and RdcUsbMaxPciBus, RdcUsbDisableControllers, the AMD-8111's EHCI and its companions) | c | discovery went with `src/common/usbdisc.c`; it is the host's (record 0056, section 6.1, G-a). What of its rules lives on under `src/` is the EHCI core's: the AMD-8111's EHCI refused at the create (`test_ehci_ct` `CaseCreate`) and the hidden function's identity in the EHCI core's companion scan (`test_ehci_ctchip`) |

### test_isoseam

| Old case | | Where, or why |
|---|---|---|
| a table without FrameRead | b | iso, the same name. `test_ctdev` reads the refusal through the device layer's entries |
| the axis on the seam's clock | b | iso "the axis on the host's clock": the 16-bit wrap, seventy seconds unread, stopped, not running, asleep, failed, removed, retired, running again, the counter read with the controller lock held |
| a pipe's limits | b | iso, the same name. In the contract's form the boundary is the absence notice: a device gone whose absence has not been told is still answered, one told is refused |

Counts, by the rows above (a row may hold several cases): 61 rows moved
(b), 8 more moved in part (b/c, the part not moved said in the row), 1 with
parts of each kind, 12 covered already (a), 7 covered in part (a/c), and 31
not moved (c), each naming what left `src/`.

## The altered copies

`tests/test-common-seam-mutations.py` makes 75 altered copies of
`src/common` (`usbxfer.c`, `rdcuctl.c`, `usbhub.c`, `usbenum.c`,
`usbiso.c`), each in a temporary copy of the tree, and requires each to
fail its suite with both kits in the case or cases it names, after the
unaltered tree passes the five suites with both kits: the drain and the
done lists 11, the hub class and its Clear TT Buffer service 24, the sleep
12, the interrupt switch 7, the frame axis 21.
After them the script makes 46 more, 121 in all: the copies the interim
seam's own records name, made again against the suites that took their
cases ([seam-altered-copies.md](seam-altered-copies.md) sets each old
copy beside its successor). Three of them fail in `test_ctdev` or
`test_ctlcommon`, where the fault is checked. A copy is rejected only
when both kits built it without a warning and its named case failed
(`tests/seam_mutations.py`).

Readings, on the second build machine: of `e8b999c2`, 114 of the 121
altered copies rejected in both host builds; the other seven were not
built without a warning by Open Watcom 2, no reading. Their alterations
written again, the seven, and an eighth written again with them, are
rejected in both host builds at `81981f80`. Single readings.

The whole of `scripts/test-usb.ps1 -Rebuild`, on the same machine at
`e8b999c2`, once with `-Compiler msvc6` and once with `-Compiler ow`:
190 suites with each, every one exit 0 with 0 build warnings. What
changed after it is the judge, the altered copies, `scripts/sizes.py`
and documents.

## Open points

- `UsbXferDrainOpen`, `UsbXferDrain` and `UsbXferRemoved` (`src/common/usbxfer.c`) are called by nothing under `src/` or `hostlib/`, nor by the four repositories that build the core (record 0056, section 15): the seam's stop, suspend and removal called them. They are read here as they stand; whether they go, as record 0056, section 15's audit did for the names it lists, is a decision of its own, since the bookkeeping they read (`DoneRuns`, `DoneEpoch`, `DoneGone`) is written by the done list's own functions. If they go, the drain's cases of this record go with them, (c).
- The list of the transfers ended with no owner (`LooseHead`, `usbxfer.c`) is written by `UsbXferDone` and read by nothing since `UsbPollAll` went: such a transfer is never called back.
- `USB_HC.Ehci`, `Hot` and `Retired`, and the sleep mark `USB_SLEEP_STOPPED`, are set by nothing under `src/`; `UsbPortPoll`'s test of a sleeping EHCI through the companion link is never true on a host of the contract (`test_ehci_ctsleep`'s companion cases make the link by hand to read it).
- `test_ttclear`'s cases of which errors the EHCI core reports are the EHCI core's: a stall not reported, on a queue `test_ehci_ct` "EHCI split queue TT hold", on a control endpoint `test_ehci_ctsplit` "a failure in each data qTD, high speed"; a cancel, the same suites.
