# The interim seam's EHCI cases on the fake host of the contract: schedule, zero-length packet, control split, sleep

Release 2's task 2.3-2, the other of EHCI's two parts (the first:
[seam-cases-ehcia.md](seam-cases-ehcia.md)). Record 0056's step 11 deleted
the interim seam's fake (`tests/host/fakeseam.c`) and the suites over it;
section 13.4 named, for EHCI, `test_sched_ehci` (the schedule and its
execution), `test_zlp_ehci` (the zero-length packet), `test_ehci_ctlsplit`
(the control data stage in several qTDs) and `test_ehci_sleep` (the suspend
and the resume) beside the first part's six. Each old suite was read as it
stood before that step (`git show 3180b982^:tests/host/<suite>.c`), and
every case was checked against today's contract suites of the core
(`test_ehci_ct.c`, `test_x98_ehci.c`).

The cases are in three new suites, each including `test_ehci_ct.c` for its
register model, its fake host and its helpers, as `test_x98_ehci.c` does,
and driving the core through its table `RdcuCoreEhci`:

- `tests/host/test_ehci_ctsched.c`: the schedule (design records 0021, 0022
  and 0046), the controller's execution of it, and the zero-length packet
  (record 0045, section 2.4). Every DMA block the core takes is noted at its
  request with both its addresses, and the client's buffers have device
  addresses of their own, so that the walker and the controller follow the
  device addresses the core wrote, where the seam's suites, on a fake whose
  two addresses were one, followed pointers; an address of nothing is
  counted and fails the case. The controller executes, in each microframe,
  the periodic list of FRINDEX's frame and each queue head of the
  asynchronous ring once (EHCI 1.0, sections 3.3, 3.5, 4.8 and 4.10), 125 us
  of the fake's clock each, against a high-speed device that holds every
  toggle against its own; the host's deferred run (`CtlDeferred`) follows.
  The suite prints the core's figures for `scripts/sizes.py` ("size ehci"
  lines), counted at the core's own requests.
- `tests/host/test_ehci_ctsleep.c`: the suspend and the resume with the
  devices kept (design record 0042, section 11), through the table
  `RdcuCoreEhci` (`CtlSuspend`, `CtlResume`, `CtlHalt`, `CtlInterrupt`,
  `CtlWork`, `CtlStop`, `CtlClose`, `CtlRelease`, `CtlDestroy`) and,
  where the old case read the core's own entry, `EhciSuspend`,
  `EhciResume` and `EhciRelease`. It includes `test_ehci_ct.c` for its
  fake host, its runner, its second thread (the host's halt, `HaltFn`, on
  a fiber) and its helpers, and leads the fake's register hooks, its
  configuration write hook, its wait hook and its device hook to models
  of its own once a case has created the controller. Its models: the
  controller with three ports (EHCI 1.0, sections 2.3, 4.1, 4.2, 4.3 and
  4.8.2): Run/Stop, HCRESET, the schedule enables and the doorbell (which
  a case may leave unanswered), HCHalted (which a case may never set, or
  never clear), the schedules' status after a lag a case may set, the
  causes cleared by a write of 1, USBINTR, FRINDEX, the list bases,
  CTRLDSSEGMENT, CONFIGFLAG routing the ports (section 4.2.1), each port's
  Current Connect, Connect Change, Port Enabled, Suspend (in effect a
  millisecond after its write, only while enabled and owned), Force Port
  Resume (its 0 write in effect only while running), Port Reset and Port
  Owner; every register access counted in order with configuration
  writes; D3hot to D0, power lost and the firmware's events between a
  suspend and a resume; a controller gone reading all ones in its
  registers and, through the fake's `PciFail`, its configuration space.
  Configuration space is the fake's: 4Bh and 53h, the USB Legacy Support
  capability at 68h with a firmware that lets go at the write of OS Owned
  or never (the fake's write hook), and the SMBus function at 00:14.0
  through the host's read of another function (`ReadAtCfg`). Devices
  answer control transfers while the controller runs its asynchronous
  schedule, at each virtual millisecond of a wait, before the deferred
  run (`test_ehci_ct.c`'s `Hook`): high-speed functions, a high-speed hub
  of four ports and full-speed children behind its translator, enumerated
  through the work entry's port poll and the hub class; the host closes
  the pipes a case opened on a device at its absence (`DevHook`), as a
  client would. The second thread is the host's halt or a cancel, held at
  a stall where a case asks (`StallHook`), and a cancel's sleeps are
  switch points too (the wait hook, on the second thread, switching back
  in work context). A companion controller is a table of the test's whose
  port reads are counted.
- `tests/host/test_ehci_ctsplit.c`: the control data stage in as many
  qTDs as it needs (design record 0055, sections 3 and 8): `EhciPipeOpen`,
  `EhciSubmit`, `CheckQh` and `EhciCancel` under `UsbSubmit`,
  `UsbCancelPipe` and the deferred run (`RdcuCtlDeferred`), on a
  controller made and started through the table and a device made by hand
  (`MkDev`) behind a high-speed hub's port 2 at full and low speed. Its
  models: the queue head's execution, one qTD retired a step (the overlay
  advanced by Alternate Next when Total Bytes is not 0 and its T bit is 0,
  else by Next, EHCI 1.0, 4.10.2; the toggle from the qTD, DTC being set;
  packets of Maximum Packet Length, a packet across a page taken through
  the next buffer pointer and C_Page, a C_Page past 4 an error; the qTD
  retired at 0 bytes left, a short IN packet or halted, its token written
  back), each qTD found by its device address among the pipe's own, since
  the fake's device addresses are not the processor's; `ctldev.h`'s
  device behind it, which follows buffer addresses only (SETUP, data and
  status packets, their toggles, a stall, an error or a babble at a data
  packet or the status); the core's DMA requests answered and given back
  counted where `test_ehci_ct.c`'s `CountDmaAlloc` and `CountDmaFree`
  record them, and refused from the Nth on (`DmaBlockFailAt`); Clear TT
  Buffer reports counted in place of the hub class's (`UsbTtClearReport`
  led to the suite's function); a second controller with registers of its
  own and a host of its own.

Each suite prints a check as `FAIL [case] check` and the altered copies'
judge matches the whole case name. Neither `src/` nor
`tests/host/fakehost.c` nor `fakehost.h` was changed; no existing suite was
edited.

## Readings

Host readings of the three suites:

| Suite | MSVC 6.0 | Open Watcom 2 |
|---|---|---|
| `test_ehci_ctsched` | 932 checks passed, exit 0, 0 build warnings | 932 checks passed, exit 0, 0 build warnings |
| `test_ehci_ctsplit` | 79,805 checks passed, exit 0, 0 build warnings | 79,805 checks passed, exit 0, 0 build warnings |
| `test_ehci_ctsleep` | 711 checks passed, exit 0, 0 build warnings | 711 checks passed, exit 0, 0 build warnings |

Run as `scripts\test-usb.ps1 -Compiler msvc6 -Suite test_ehci_ctsched,test_ehci_ctsplit,test_ehci_ctsleep`
and with `-Compiler ow`. The suites are registered with `RDCU_ON_CONTRACT`
and `FH_DMA_MAX=256`, as `test_ehci_ct` is. Nothing here was read on a
controller or in an emulator.

## The altered copies

`tests/test-ehcib-seam-mutations.py` makes 121 altered copies of `src/`
(52 for `test_ehci_ctsched`, 32 for `test_ehci_ctsplit`, 37 for
`test_ehci_ctsleep`), each in a temporary copy of the tree, and requires
each to fail its suite with both kits in the case or cases it names,
after the unaltered tree passes the three suites with both kits. Most of
the copies the old suites' records name are among them.

After them the script makes 14 more, 135 in all: the copies the interim
seam's own records name, made again against the suites that took their
cases ([seam-altered-copies.md](seam-altered-copies.md) sets each old
copy beside its successor). The poll's guard while asleep is taken out
in both places that make it, the core's (`EhciPoll`'s `Asleep`) and the
shared layer's (`UsbPollOne`'s `Sleeping`), either alone hiding the
other's absence. A copy is rejected only when both kits built it without
a warning and its named case failed (`tests/seam_mutations.py`).

Readings, on the second build machine: of `7099bbb6`, 126 of the 128
copies there were then rejected in both host builds; the other two were
not built without a warning by Open Watcom 2, no reading. Their
alterations written again, the two, the copy of the sleeping hub under
its new case, and the five copies added after them, are rejected in both
host builds at `832c1a80`, and the last two at `81981f80`. Single
readings.

## The cases

(a) covered already, where; (b) moved, the new suite and case; (c) not
moved, why. A case of an old suite is one `Case` of its `main` unless a row
splits it. Where a moved case asserts what the contract changed, the row
says so.

### test_sched_ehci

| Case | | Where, or why |
|---|---|---|
| intervals, high speed and behind a transaction translator | b | `test_ehci_ctsched`, the same name: bInterval 0 to 17 and 1 to 255 and 0, every frame walked |
| a cancel, a reset and closes | b | the same name; the cancel keeps its node, the load table empty after the last close |
| high-bandwidth endpoints | b | the same name |
| eight endpoints of 8 microframes, four of 4 | b | the same name |
| an iTD in front of a leaf | b | the same name; added: the leaf in its place again once unlinked |
| the release frees the tree; "released" at every case's end | b | every case's end: the stop's halt seen, the release (the started word clear, nothing kept), the destroy, every block and page given back to the host. `Hc.Priv` NULL at the release is (c): on the contract `EHC` is made at the create and freed at the destroy (record 0056, section 5.6) |
| the microframe's budget; high-speed isochronous | b | the same names, the two log lines read through `UsbLogTap` |
| a translator's budget; a second translator; a close gives the translator's time back; a hub's device freed; a split isochronous stream | b | the same names |
| a split isochronous IN's complete-splits | b | the same name, the pipe's charge and the siTD |
| a translator per port, its cases of a full-speed hub on port 3, a close, the hub's device freed, the microframe table shared and a split isochronous stream; one translator for the hub (HubMtt 0) | b | the same names. `test_ehci_ct`'s `CaseMtt` reads the budgets' keys alone |
| the start, the schedules handed to the controller | b | the same name |
| a control transfer IN with a data stage; answered shorter than asked; OUT with no data stage | b | the same names, executed from the queue head the ring reaches |
| a bulk IN of three packets, the last short; of three qTDs, short in the second; a bulk OUT | b | the same names. Since record 0117 an IN qTD's Alternate Next is the queue's inactive last qTD, where the next transfer begins, no longer the controller's stop qTD |
| a bulk IN of 100 bytes, the device sending 512 | b | the same name |
| an interrupt IN polled through the periodic schedule | b | the same name |
| an isochronous IN, a packet every microframe; an isochronous OUT, a packet every frame | b | the same names |
| an isochronous stream across the microframe count's lap; whose frames straddle it; across the frame axis's wrap | b | the same names, executed. `test_ehci_ct`'s "a stream across the microframe count's lap" reads the placement alone |
| a cancel part-way through a bulk OUT of three qTDs | b | the same name; the callback is the deferred run's after the cancel |
| sizes | b | the same name: the eleven "size ehci" lines, and what the create and the start take at least |
| a pipe's open out of DMA memory part-way | b | the same name: each of a bulk (82), a control (7) and an interrupt (10) open's requests failed in turn, record 0117's queue having 80 and 8 qTDs for transfers and one inactive |
| `SCHED_BEFORE`, the suite built against the core before record 0021 | c | a way to build the suite over a core that is no longer in the tree |

### test_zlp_ehci

| Case | | Where, or why |
|---|---|---|
| a bulk OUT of 512, 1,024, 32,768 and 20,480 bytes with the flag | b | `test_ehci_ctsched`, the same names: the qTDs read before the controller runs, then executed against the device, which gets the data's packets and one of no data last, every toggle its own. The seam's suite wrote the retired tokens by hand. The last qTD's Next is the queue's inactive last qTD (record 0117), not T |
| an interrupt OUT of 32,768 bytes from a page boundary with the flag | b | the same name. An interrupt pipe has eight qTDs beside the inactive one (record 0117), where it had three |
| an interrupt OUT of 49,152 bytes with the flag, refused | b | "an interrupt OUT of all the pipe's qTDs with the flag" and "an interrupt OUT of one qTD too many with the flag": with eight qTDs 49,152 bytes now fit, so the room is read at the new edge: 143,360 bytes taken in seven data qTDs and the zero-length one, 163,840 refused with nothing queued and taken without the flag |
| a page list whose data ends at a page's end; inside a page, with the flag | b | the same names, the bytes at the device in the list's order, the guard page after the list never reached |
| a bulk IN of whole packets; a short last packet; length 0; the flag clear | b | the same names, executed: no zero-length packet |
| a stall on the zero-length qTD | b | the same name, the device stalling it |

### test_ehci_ctlsplit

| Case | | Where, or why |
|---|---|---|
| every length and offset (five offsets, 21 lengths, IN and OUT; full speed at 8, 16 and 32 bytes a packet, high speed at 64, low speed at 8) | b | `test_ehci_ctsplit`, "every length and offset, full speed, packets of 8", "..., packets of 16", "..., packets of 32", "every length and offset, high speed, packets of 64", "every length and offset, low speed, packets of 8": six qTDs at the open, each stage completed once with USB_OK and Actual its length, every byte at its address, the toggles, one STATUS, no C_Page past 4, no qTD beyond five pages, at most six steps, no qTD left Active. `test_ehci_ct`'s `CaseLargeConfig` reads one stage of 65,535 bytes in four data qTDs through enumeration, not this matrix |
| full speed at 64 bytes, 65,535 bytes at offset 64, IN and OUT | b | "every length and offset, full speed, packets of 64" |
| every offset (4,096 offsets, 8 to 64 bytes a packet): 65,535 bytes in three or four data qTDs of whole packets within five pages; the most one qTD holds in one, one byte more in two | b | "every offset, packets of 8", "..., 16", "..., 32", "..., 64" |
| 2,048 bytes as before the split, dword for dword, IN and OUT | b | "2,048 bytes as before the split" |
| 65,472 bytes at the WDM host's offset: links, toggles, the interrupt on STATUS alone | b | "65,472 bytes at the WDM host's offset" |
| a short packet in each data qTD, high and full speed | b | "a short packet in each data qTD, high speed" and "..., full speed": USB_OK, Actual what the device sent, STATUS after it, no data qTD between executed, then the pipe idle and the next transfer good |
| a failure (stall, error, babble) in each data qTD, IN and OUT, at its first packet or later, high and full speed | b | "a failure in each data qTD, high speed" and "..., full speed": its status, Actual the qTDs before it, no STATUS, Clear TT Buffer reported once unless a stall |
| STATUS failing (stall, error), with all the data and with a short stage, high and full speed | b | "STATUS failing, high speed" and "..., full speed" |
| a cancel at each retirement, the whole stage and a short one, high and full speed | b | "a cancel at each retirement, high speed" and "..., full speed": aborted with Actual 0, or completed when all retired before it; Clear TT Buffer reported by a cancel with a qTD Active. The cancel and its callback are `UsbCancelPipe` and a deferred run |
| the open with the pool at its end, each of its seven requests failed in turn | b | "the open with the pool at its end": refused USB_ERR_NOMEM, every block given back (counted as the core's requests answered and its frees, the first case's one free of the absent queue head's block giving nothing back), no queue head; then seven blocks and a good transfer |
| a stage the six qTDs cannot hold, at the core | b | "a stage the six qTDs cannot hold, at the core": 81,921 bytes refused with nothing written, 81,920 in six qTDs, the core's `EhciSubmit` under the lock as its callers hold it |
| what UsbSubmit refuses: 65,536 bytes, FFFFFFFFh bytes, a page list; 65,535 bytes given to the core | b | "what UsbSubmit refuses": the core's submit counted through a copy of `EhciOps` on the controller, as the old case did; the transfer given to the core ended by `UsbXferDone` and its callback run by a deferred run |
| two controllers' inactive qTDs: one each, inactive with its ends, the second's given back at its release with every block, the first's untouched | b | "two controllers' inactive qTDs": the second created on a host of its own and started, stopped, released and destroyed through the table, its blocks counted back and its pages, the first's qTD as it was, the first's pipe then opened and a transfer good |
| two controllers' inactive qTDs: each IN qTD's alternate next its own controller's inactive qTD, an OUT's none (`FillTdX`) | c | no longer in `src/`: a control stage's data qTDs name their own STATUS qTD as Alternate Next (`EhciSubmit`, read in "65,472 bytes at the WDM host's offset" and "2,048 bytes as before the split"), and a bulk or interrupt queue its own dummy qTD (record 0117); `FillTdX` takes Next and Alternate Next from its caller, and `EHC.StopTd` is made and freed but named by no qTD |
| `UsbDmaAlloc(32, &Cd.Base)` in `main`, the pool's first page before any count | c | the seam's pool of no controller, gone at step 11 (question 1480); each count here is of the controller's own requests |

### test_ehci_sleep

| Case | | Where, or why |
|---|---|---|
| (1) a device kept across D3hot to D0 | b | `test_ehci_ctsleep`, the same name: the device enumerated through the port poll, its bulk and interrupt transfers outstanding; the schedules off before any Suspend write, every Suspend write before Run/Stop cleared, CONFIGFLAG never written, logged; resumed with the same device, address and queue heads, no absence or presence told (`Host.Absents`, `Host.Presents`), the list bases written back before Run/Stop, Force Port Resume 20 ms and ended while running, 10 ms after the port read suspended, the schedules 10 ms after the resume; both transfers completed by the deferred run after the resume. The old "USBINTR written before Run/Stop" is read as the contract's order: USBINTR written back next to Run/Stop, in its hold (`EhciResumeIrq` inside `HsIrqSync`) |
| (2) the state lost: power lost; the firmware's HCRESET; found running with another list base; HCSPARAMS altered | b | the same names: `RDCU_E_LOST` (the seam's `USB_ERR_LOST`), logged, its device detached once and its transfers ended. (19), "stopped, not released": stopped with its schedule's DMA memory held (`FhDmaLive`, `E->Frames`), released only by the host's `CtlClose` and `CtlRelease`, then started again by the host (`CtlStart`), CONFIGFLAG 1, the device enumerated again by a work pass. The seam's `Hc.Priv` freed at the release is (c): on the contract `EHC` is made at the create and freed at the destroy (record 0056, section 5.6); the DMA memory is read instead |
| (2) found running, does not halt | b | the same name: `RDCU_E_FAILED` (the seam's `USB_ERR_DMAKEPT`), stopped, kept, the marks cleared, its device detached; and logged as not halting, not as a lost state |
| (3) the list bases read as a pattern after D3hot to D0: not a loss | b | the same name |
| (4) one of two devices unplugged; a port whose Suspend does not clear; a device replugged with its connect change set | b | the same names: the other device kept, that one detached once (`Host.Absents`), the stuck port logged and disabled |
| (5) the chip fixes: an SB700 with the revision given by the host; found by the scan; a VT6212; another controller | b | the same names: 53h bit 3 or 4Bh bit 5 set at the start and again at the resume, before any register write; neither offset touched on another controller. The old "the host asked once in the run, not at the resume" (`SmbusAsks`) is (c) as an ask: the setting is latched at the start on the contract (`HsGetConfig` reads `USB_HC.Set`), never asked; read instead as the start's revision kept: the other function's revision and the setting changed to 00h before the resume, the fix made all the same with no scan's answer used |
| (6) the firmware took the controller back in the sleep: the hand-off made again | b | the same name: OS Owned again, BIOS Owned released, logged, before any operational register write |
| (6) all ones during the hand-off's wait for the firmware | b | the same name: `RDCU_E_GONE`, removed, kept, stopped, nothing written to registers or configuration space after, not forced |
| (7) a halt not seen at the suspend | b | the same name: `RDCU_E_FAILED`, stopped, kept, the marks cleared, its device detached, logged |
| (7) all ones at the suspend; all ones at the resume | b | the same names: `RDCU_E_GONE`, removed and kept, stopped, the device detached, nothing written after the first read of all ones |
| (8) while sleeping | b | the same name: the isochronous transfer ended as aborted by the suspend and called back by the deferred run after it (callbacks on the contract are the deferred run's, `HsPollAfter`); with power lowered the deferred run, the interrupt entry (`CtlInterrupt`, FALSE) and a work pass reach no register; a control transfer queued and run after the resume, an isochronous submit refused `USB_ERR_BUSY`, bulk and interrupt cancels proven free at once, a pipe reset, the pipes closed, no queue head kept. The seam's `UsbPollAll` and `UsbInterruptAll` are the deferred run and the interrupt entry |
| (9) a held transfer ended by the suspend's halt | b | the same name: a transfer of the core's own on client pages (a client's request is held kept by the shared layer, not on `Held`; `test_ehci_ct`'s `CaseKept`) retained after a doorbell not answered (`HCD_OPS.Retained` with the lock held, the seam's `UsbXferRetained`), ended as aborted by the suspend, called back by the deferred run after it, no longer retained |
| (10) a hub kept, a child unplugged in the sleep unreported | b | the same name: no request given to the sleeping hub by a work pass; after the resume, within two seconds of the hub's last poll, its next service reads every port and detaches the unplugged child, the other child and the hub kept. The old case set its clock back between the two; the contract's clock never goes back, so the pass over a hub whose own poll is overdue is a second run, "(10) a hub kept, its poll overdue in the sleep" |
| (11) companions, the companion polled first; the EHCI resumed first | b | the same names: the companion's port not written by the suspend, its port poll reading nothing while the EHCI sleeps, reading once the EHCI's resume answered `RDCU_E_LOST`. The companion is a table of the test's beside the host's controller (`USB_HC.Ehci`), the seam's `UsbHcs` being gone |
| (12) the refusals | b | the same name, through the table: not running and not sleeping `RDCU_E_BUSY`, removed `RDCU_E_GONE`, failed `RDCU_E_FAILED`, nothing changed, sleeping `RDCU_E_BUSY`. The seam's "retired" refusal is read as "kept" (`DmaKept`, `RDCU_E_FAILED`): `USB_HC.Retired` is not one of the table's refusals |
| (13) a stop while sleeping | b | the same name: through `CtlStop`, proven, the device detached, the first register reached the stop's own read of USBSTS (the seam's was USBCMD) and none from the detach on, the marks cleared, CONFIGFLAG 0 with a companion named, released |
| (14) a cancel whose doorbell is rung just before the suspend's marks; a cancel entering just after them | b | the same names: the cancel on the second thread, counted, the suspend returning only after its count is lowered, no Run/Stop or schedule write after the halt, the queue head proven free, the transfer aborted, no doorbell rung after the marks; the cancel's sleeps switch points |
| (14) a doorbell whose wait outlasts the drain | b | the same name, through `EhciSuspend`: `USB_ERR_DMAKEPT`, kept, logged |
| (15) an interrupt in flight at the suspend | b, in part | "(15) an interrupt entered after the suspend": on the line, a cause pending, the suspend returns; with power lowered a handler entered after it answers FALSE and reads no register. The handler held inside its read of USBSTS across the suspend is (c): on the contract the suspend masks USBINTR inside `RdcuSvcIrqSync`, which the host serializes with its handler, so no handler is in flight across the mask; that exclusion is the host's |
| (16) causes pending; a host system error pending; one a handler acknowledged and kept; one raised after the suspend's first read | b | the same names, on the line: no cause left, the line deasserted, the interrupts masked, the transfer completed called back by the deferred run; each error `RDCU_E_FAILED` (the seam's `USB_ERR_IO`), failed and stopped, logged once. The handler's kept error is `FatalWord` on the contract (the seam's `Fatal`) |
| (17) a Clear TT Buffer request reported during the sleep; its hub detached at the resume; queued before the suspend | b | the same names: not sent during the sleep and no request given to the hub, the pipe held and its address taken; sent by the first work pass after the resume and the pipe released, or the hub detached and the entry ended unsent |
| (18) gone at the chip fixes' read | b | "(18) gone at the resume's first read of configuration space": the configuration space alone reading all ones (the fake's `PciFail`) at the resume's read of the Command register, which on the contract comes before the chip fixes: `RDCU_E_GONE`, removed and kept, nothing written to its registers or its configuration space |
| (18) gone at the start's wait; during the port resume's 20 ms; at the read-back of Force Port Resume; at the schedules' wait | b | the same names: `RDCU_E_GONE`, never `RDCU_OK`, removed and kept, stopped, its device detached, nothing written after the first read of all ones (the USBINTR write in Run/Stop's hold comes before any read) |
| (19) the fallback's order | b | with (2) above |
| (20 i) the halt entered before the suspend's marks, held in its loop | b | the same name: `HaltFn` on the second thread held at its first stall, counted, `HostHalt` set; let go during the drain, seen; the suspend refused `RDCU_E_FAILED`, stopped, the device detached, no Asleep, no register access in a deferred run after |
| (20 ii) the halt held past the drain's bound | b | the same name, through `EhciSuspend`: `USB_ERR_DMAKEPT`, kept, the halt still counted, `EhciRelease` refused `USB_ERR_BUSY` with nothing freed, the count lowered when the halt ends |
| (20 iii) the halt seen between the suspend's steps 4 and 6 | b | the same name: begun at the read that sees the suspend's halt; seen; `RDCU_E_FAILED`, stopped, detached. `test_ehci_ct`'s `SuspendRace` ("after the turn") reads the core's answer alone |
| (20 iv) the halt made during the sleep | b | the same name: with power lowered `CtlHalt` answers not proven (question 1143; the seam answered `USB_OK`) with no register touched, not counted; the resume refused, Run/Stop never written, stopped. `test_ehci_ct`'s "halt while asleep" reads the same without the lowered power and the Run/Stop count |
| (20 v) the halt made during the resume's detection | b | the same name: after a power loss, the halt at the resume's read of USBSTS; refused `RDCU_E_FAILED`, never `RDCU_E_LOST`, Run/Stop never written |
| (20 vi) the halt after the resume's Run/Stop write, held across its answer | b | the same name: the halt begun at the resume's first millisecond of Force Port Resume, held 30 ms; no Run/Stop or schedule write after it, no Force Port Resume ended on the halted controller, the resume answering only after the halt ended, `RDCU_E_FAILED`, stopped, released by the host after the halt's last access |
| (20 vi) the same, held past 100 ms, the controller retired and unmapped | b | "(20 vi) the same, held past 100 ms, the controller kept and unmapped", through `EhciResume`: `USB_ERR_DMAKEPT`, the halt still counted, `EhciRelease` refused with nothing freed; the controller marked removed and its window unmapped (the seam's `UsbRemoveController` and `Retired`; the halt's loop reads `Removed` on the contract), the halt answering not proven with no access, its count lowered |
| (20 vii) no host halt: the marks told apart | b | the same name: `Suspending` and `Asleep` set, `HostHalt` and `CoreHalt` clear; the resume restarts it with its device kept and clears them. The seam's `HaltMark` is gone with the contract's marks (record 0056, section 5.7) |
| (20 viii) the halt made before the fallback's halt of a controller that did not run | b | the same name: the halt at the fallback's read of USBCMD; `RDCU_E_FAILED`, never `RDCU_E_LOST`, stopped |
| `T2Stuck` (a second thread that never ends) | a | `test_ehci_ct.c`'s `Join`, which this suite uses, prints a failure for it |
| `UsbClassRegister(&TestClass)` (the test's class driver closing its pipes at a detach) | c | the seam's class table is gone; on the contract the host is told the absence (`RdcuSvcDevAbsent`) and closes its own pipes, which the suite's device hook does |

Counts: `test_sched_ehci`, every one of its 37 cases moved (b), the
suite's own build switch not (c); `test_zlp_ehci`, all 13 moved (b);
`test_ehci_ctlsplit`, 14 rows moved (b) with every case of its `main`, two
not (c), the alternate next pointers of a second controller's qTDs and the
seam pool's first page; `test_ehci_sleep`, 51 cases moved (b), one of them,
(15), in part, one line covered already (a) and one not moved (c). The parts
of moved cases marked (c) in their rows: the state freed at the release,
the SMBus setting's ask, and the handler in flight across the suspend's
mask.
