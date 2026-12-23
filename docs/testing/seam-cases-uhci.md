# The interim seam's UHCI cases on the fake host of the contract

Release 2's task 2.3-2, UHCI's part. Record 0056's step 11 deleted the
interim seam's fake (`tests/host/fakeseam.c`) and the suites over it;
section 13.4 named, for UHCI, `test_irq_uhci`, `test_gone_uhci`,
`test_sched_uhci`, `test_zlp_uhci` and `test_bios_uhci` (its UHCI
firmware model; the walk across the types is the shared layer's part of
the task) as having cases `test_uhci_ct` did not cover. Each old suite was
read as it stood before that step (`git show 3180b982^:tests/host/<suite>.c`)
and every case was checked against today's contract suites of the core
(`test_uhci_ct.c` with `irq_watch_cases.h` and `firmware_record_cases.h`,
`test_x98_uhci.c`, `test_sched.c`, `test_qfake.c`).

The cases not covered are in two new suites, both including `test_uhci_ct.c`
for its register model, its runner and its helpers, as `test_x98_uhci.c`
does, and driving the core through its table and the front:

- `tests/host/test_uhci_ctirq.c`: the handler (`RdcuCtlInterrupt`) and the
  poll (`RdcuCtlDeferred`), a controller reading all ones or failing, the
  stop and release whose halt is not proven, the interrupt switch
  (`RdcuCtlDelivery`), the watchdog (`RdcuCtlWork`), the take-over and the
  hand-back (`RdcuCtlBiosReturn`). Its wrappers of the model's port hooks
  count reads, writes, the handler's writes and each USBSTS cause a write
  acknowledges, and log every I/O and PCI write in order with the clock.
- `tests/host/test_uhci_ctsched.c`: the tree of interrupt QHs walked frame
  by frame, the periodic budget, a frame-by-frame controller with a
  full-speed device behind it (control, bulk, interrupt and isochronous
  transfers, a cancel), the zero-length packet, the release's frees, and
  the figures of roadmap task 6.3. The fake's device addresses are not the
  processor's, so the walker and the controller find each address in the
  core's own lists and in the test's buffer.

No file under `src/` and neither `tests/host/fakehost.c` nor `fakehost.h`
was changed. The figures count the core's own allocations by leading its
two allocators, in the suite's unit alone, through counting functions of the
suite (`RdcuSvcMemAlloc` and `HsDmaAlloc` defined to them before the
include).

## Readings

Host readings, on this machine, of the branch rebased on `0d9d07bc` (the UHCI
control chain merged into `src/uhci`):

| Suite | MSVC 6.0 | Open Watcom 2 |
|---|---|---|
| `test_uhci_ctirq` | 687 checks passed, exit 0, 0 build warnings | 687 checks passed, exit 0, 0 build warnings |
| `test_uhci_ctsched` | 540 checks passed, exit 0, 0 build warnings | 540 checks passed, exit 0, 0 build warnings |

Run as `scripts\test-usb.ps1 -Compiler msvc6 -Rebuild -Suite test_uhci_ctirq,test_uhci_ctsched`
and the same with `-Compiler ow`. GCC 32-bit under WSL was used to iterate
and is not a reading.

The figures `test_uhci_ctsched` prints, the same with both kits, one line
each in the form `size uhci KEY VALUE`:

| Key | Value | What it is |
|---|---|---|
| `state` | 1196 | `sizeof(UHC)` |
| `mem-start` | 5292 | plain memory the core asks at the create and the start: `UHC` and `IsoFirst`'s 1,024 pointers, both made at the create on the contract (record 0056, section 5.6); the start asks none |
| `dma-start` | 6176 | the start's DMA requests at their pool classes: the frame list (4,096), the two skeleton QHs and the tree's 63 (32 each) |
| `mem-pipe-control` | 5220 | opening a control pipe of max packet 64 |
| `mem-pipe-bulk` | 1872 | a bulk pipe of 64 |
| `mem-pipe-interrupt` | 192 | an interrupt pipe of 64 |
| `mem-pipe-isoch` | 4120 | an isochronous pipe of 1,023 |
| `dma-pipe-control` | 16480 | the same pipes' DMA requests at their classes |
| `dma-pipe-bulk` | 8224 | |
| `dma-pipe-interrupt` | 544 | |
| `dma-pipe-isoch` | 32768 | |

The seam's suite counted `OsAlloc` from the start, which then made `UHC`;
on the contract `UHC` is made at the create, so `mem-start` counts the
create and the start together. The pipes are opened through `UsbOpenPipe`
on an enumerated device; only the core's calls are counted.

## The cases

(a) covered already, where; (b) moved, the new suite and case; (c) not
moved, why. A case of an old suite is one call of its `main` unless a row
splits it.

### test_irq_uhci

| Old case | | Where, or why |
|---|---|---|
| `NotOurs(1)`, another device's interrupt on the line | b | ctirq `NotOurs`, "another device's interrupt, nothing of ours pending, on the line" |
| `NotOurs(0)`, the transaction causes left for the poll | b | ctirq `NotOurs`, "the transaction causes in USBSTS, polled" (the poll's one acknowledgement of each added) |
| `Cause(1, ...)`, each cause alone and all five together | b | ctirq `Cause`, six cases "... alone, on the line", "every cause together, on the line"; the fatal two also (a) `test_uhci_ct` `TestPending` |
| `Cause(0, HSE)`, `Cause(0, HCPE)`, a polled controller's handler claiming the fatal causes | b | ctirq `PolledFatal`, in the contract's form: the handler of a polled controller claims nothing, its fatal causes included (`UhciInterrupt`: once PIRQ is closed every cause is the poll's), and the poll fails the controller, logged once |
| `FatalLogged` | b | ctirq `FatalLogged`; the failure and its log also (a) `TestPending` |
| `AllOnes(1)`, `AllOnes(0)` | b | ctirq `AllOnes` |
| `Comeback(1)`, `Comeback(0)` | b | ctirq `Comeback`, in the contract's form: the removal is told to the host by the cancel word (`UsbCtlTell`, `RDCU_CANCEL_GONE`), the work pass stops at it, and the host's stop, gone, removes the device and ends its transfer; the registers are not touched after the removal |
| `FailCase(irq, 0)` | b | ctirq `FailCase`, "a fatal error, on the line" and "..., polled" |
| `FailCase(irq, 1)`, the host's halt not seen first | b | ctirq `FailCase`, "..., the host's halt not seen first"; and, added, "..., the halt not seen at the failure" (the failure's own halt, without the host's first) |
| `FailCase`'s `UsbXferRetained` checks | c | `UsbXferRetained` is the EHCI core's alone (`src/ehci/hcehci.c`); the UHCI core holds no transfer, and on the contract a transfer kept is told by `RdcuSvcXferKept` (`test_uhci_ct` `TestPowerPublicRetire`) |
| `HaltAtRequest(0)`, `HaltAtRequest(1)` | a | `test_uhci_ct` `TestHalt`, "the halt with the lock held elsewhere" and "the halt not seen"; the log line and Running unchanged (b) in ctirq `FailCase`, "the host's halt not seen first" |
| `FailAfterReset`, bus mastering after a start that fails after its reset | b | ctirq `BusMasterOrder`, "a start that fails after its reset"; and the order at a start, "bus mastering at the start" |
| `RemovedStop(0)`, the stop of a controller gone | a/b | (a) `test_uhci_ct` `TestStopGone`; with a device, its transfers and the log line (b) ctirq `RemovedStop`, "the stop, gone, with a device" |
| `RemovedStop(1)`, its poll marked it removed before the stop | b | ctirq `RemovedStop`, "the stop of a controller its poll marked removed" |
| `RemovedStop(2)`, a poll during the stop's detach finds it removed | b | ctirq `RemovedStop`, "the stop, a deferred run during its detach", in the contract's form: the stop's halt is proven before its detach and the deferred run polls only a running controller (`UsbPollOne`), so the run reads no register and marks nothing, and the seam's race has no window |
| `MaskedStart(1)`, `MaskedStart(0)` | a/b | (a) `test_uhci_ct` `TestStart`: the start enables nothing, LEGSUP 8F00h, `IrqBuilt` as the mode says; on the contract a start on the line makes the delivery live inside the start (record 0056, section 6.1), so there is no masked interval to read on it; the descriptors' IOC bits (b) ctirq `IocBits`; the transaction causes left to the poll (b) ctirq `NotOurs` |
| `SwitchOn` | b | ctirq `SwitchOn`, "the switch on" and "the switch on: a fatal cause at the PCI write" (the poll's log of the fatal cause read by a deferred run: the contract's switch asks for one, `HsPollAfter`) |
| `Refusals` | b | ctirq `Refusals`: a table without `IrqStep`, started polled (the contract's form of the setting 0), not running, failed, sleeping, removed, all ones inside the section, a poll that fails the controller, with a process error, and a poll that marks it removed |
| `SwitchOff`'s switch off, a fatal cause before the PCI write | b | ctirq `SwitchOff`, "the switch off", in the contract's order (record 0109): PIRQ off first, then USBINTR 0 inside the section; a fatal cause raised between them reaches no handler and is the poll's |
| `SwitchOff` against a poll that marks the controller removed, the watchdog's move against one, the poll failing it after | b | ctirq `SwitchOff`, "the switch off against a poll that marks the controller removed", "the watchdog's move against a poll that marks the controller removed", "the switch off against a poll that fails the controller" |
| `SwitchOff`, the unwind of a switch on against a poll that marks the controller removed after failing it | c | a failed controller is not polled again (`UhciPoll` returns at once for it), so no poll marks it removed after its failure; the switch on refused for a failed controller is ctirq `Refusals` |
| `SwitchOff` of a controller not live | b | ctirq `SwitchOff`, "the switch off of a controller not live" |
| `Restart` | b | ctirq `Restart` |
| `Unrouted` | a/b | (a) `irq_watch_cases.h`, "0109 watchdog stale pending and early wake"; the log line, the watchdog never switching on again, the host's switch on clearing the fall-back, a look sooner than 100 ms (b) ctirq `Unrouted` |
| `RunCleared` | a/b | (a) `irq_watch_cases.h`, "0109 watchdog healthy claims with pending status"; the run cleared by a claim, by nothing pending, by a sleep, and the first look afresh after it (b) ctirq `RunCleared` (the sleep's look made by `UsbIrqWatch` itself, which the work entry does not call while sleeping) |
| `Storms` | a/b | (a) `irq_watch_cases.h`, "0109 watchdog storm across count and clock wrap" and "0109 watchdog exact storm threshold"; the other boundaries and the log line (b) ctirq `Storms` |

### test_gone_uhci

| Old case | | Where, or why |
|---|---|---|
| `RemovedStop` | a/b | (a) `test_uhci_ct` `TestStopGone`; the log line and the release giving nothing back (b) ctirq `RemovedStop`, "the stop, gone, with a device" |
| `KeptThenHalted` | b | ctirq `KeptThenHalted` |
| `AllOnesAtStop` | a/b | (a) `test_uhci_ct` `TestStopLate`, "the stop, dead" (not proven, kept, told); that the controller is not marked removed, the log line and the release giving nothing back (b) ctirq `AllOnesAtStop` |
| `AllOnesAtRelease` | b | ctirq `AllOnesAtRelease` |
| `ShutdownRemoved(0)`, `ShutdownRemoved(1)` | c/b | `UsbShutdown` was the seam's, in `src/common/usbdisc.c`, gone with it; UHCI's `RdcuCtlShutdown` answers FALSE. The behaviour it read, the stop of a removed controller with a device whose endpoint 0's queue head is not given back, (b) ctirq `RemovedStop(0)` and `RemovedStop(1)` |
| `ShutdownHealthy` | a/c | the old entry, `UsbShutdown`, is gone with `src/common/usbdisc.c` (c); what it read, a healthy controller's stop proven with a device detached, its queue heads given back and a release that frees the rest, (a) `test_uhci_ct` `TestStopProven` |

### test_sched_uhci

| Old case | | Where, or why |
|---|---|---|
| `Intervals` | b | ctsched `Intervals`, "intervals, full and low speed" and "closes, a cancel and a reset" |
| `Spread` | b | ctsched `Spread` |
| `Budget` | b | ctsched `Budget`, "the frame's budget", "a hub's status endpoint", "a close gives the time back", "isochronous endpoints charged in every frame" |
| `Iso` | b | ctsched `Iso`, the TDs linked by a submission rather than by the core's `IsoLink` called directly, unlinked by the cancel |
| `StartCase`, `Control`, `Bulk`, `Interrupt`, `Isochronous`, `Cancel` | b | ctsched, the same names |
| `ReleaseAfterHalt`, the release refused until the halt reads back, then freeing | c/b | on the contract a stop whose halt is not proven keeps the memory for the run and the release frees nothing (record 0056, section 5.5; `test_uhci_ct` `TestStopUnproven`), so a release after a late halt has no path; the count of what a release gives back (b) ctsched `ReleaseFrees` |
| `Sizes` | b | ctsched `Sizes` |
| the build with `SCHED_BEFORE` | c | a build against the core before record 0021, which no longer exists |

### test_zlp_uhci

| Old case | | Where, or why |
|---|---|---|
| `TheRule` | b | ctsched `TheRule`; of its layout checks, Status at 36 and ZeroPacket after Busy are moved; the size of 116 bytes is not: it was the size when record 0045 was written, and members appended since (records 0056, 0063 and later) make it 144; the 64-bit figures are not read, the contract's types being 32-bit (`rdcutypes.h`) |
| `Bulk(64, 64)`, `Bulk(64, 128)`, `Bulk(64, 4096)`, `Bulk(8, 4096)`, `Bulk(32, 64)` | b | ctsched `ZBulk`, the TDs read in the order the queue holds them (`Chain`) |
| `Interrupt`, two packets with the flag | b | ctsched `ZInterrupt`; on interrupt parts also (a) `test_uhci_ct` `TestInterruptParts` with its zero-length packet |
| `Interrupt`, three packets refused | c | the contract core takes a longer interrupt transfer in parts (`UhciSubmit`, `q->Solo`), so the refusal no longer exists; (a) `TestInterruptParts` |
| `NoCase` | b | ctsched `ZNoCase` |
| `Stall` | b | ctsched `ZStall` |
| `ControlMost(8)`, `ControlMost(64)`, 256 packets and one byte more refused | c | the contract core batches a control stage (`QueueControl`, design record 0089) and a client's control stage is limited to 2,048 bytes; (a) `test_uhci_ct` `TestLargeConfig` and `TestClientControlLimit` |

### test_bios_uhci (UHCI's firmware model)

The model keeps LEGSUP as written (the fake's configuration space), not its
write-one-to-clear and read-only bits; the cases read what the core writes.

| Old case | | Where, or why |
|---|---|---|
| `Lifecycle`, the take-over | b | ctirq `Lifecycle`, "the lifecycle: the take-over" |
| `Lifecycle`, the global reset | a/b | (a) `test_uhci_ct` `TestStart`, the global reset after the step before the reset; its order and length (b) "the global reset" |
| `Lifecycle`, a restart that finds the marks clear | b | "the lifecycle: a restart that finds the marks clear" |
| `Lifecycle`, a restart that fails before its take-over | b | "the lifecycle: a restart refused before its take-over", the contract's form: `UHC` is made at the create, so the start's allocation that failed before the take-over has no counterpart; a start refused before its bring-up writes nothing |
| `Lifecycle`, the hand-back | a/b | (a) `test_uhci_ct` `TestBiosReturn` (given back, LEGSUP 2000h); the order, the ports, the Command register, no schedule register, no sleep (b) "the lifecycle: the hand-back" |
| `Lifecycle`, a second hand-back | b | "the lifecycle: a second hand-back", the contract's answer: nothing owed, `RDCU_BIOS_NOT_ACQUIRED`, nothing written |
| `Lifecycle`, a further start that takes nothing | b | "the lifecycle: a further start that takes nothing" |
| `ResetFails` | a/b | (a) `test_uhci_ct` `TestBiosTimeoutBusMaster`; LEGSUP untouched, no port written, the second call, the Command register all ones (b) ctirq `ResetFails`; its log line "BIOS hand-back: the reset did not complete" (c): the contract core logs only a failed bus-master write there |
| `NeverOwned` | b | ctirq `NeverOwned` |
| `Gone` | b | ctirq `Gone`, its three cases |

Counted by row, 57 rows: 38 (b), 10 (a/b), 1 (a), 1 (a/c), 5 (c) and 2 (c/b). No case
was judged (c) for anything but behaviour that no longer exists under
`src/`.

## The altered copies

`tests/test-uhci-seam-mutations.py` first requires the unaltered tree to
pass both suites with both kits, then makes each of 42 altered copies of
`src/uhci/hcuhci.c` or `src/common/usbxfer.c` in a temporary copy of the
tree and requires its suite to fail with both kits, each in the case named,
matched whole (the suites print `FAIL [case] check`);
each copy's output is deleted once judged and the readings are kept in
`out/test-uhci-seam-mutations.log`. The copies, by group: the handler's
acknowledgement, a polled handler's claim, all ones marked removed and
kept, a removed controller's ports, the failure's ending of transfers and
its kept memory, bus mastering at the reset, the gone stop's log, the
release reading all ones, the switch on's order and its enables, the switch
off's mask, the storm's comparison and its longest interval, the unrouted
log, a claim clearing the run, the hand-back's ports, the global reset's
length, the take-over's note, a timed-out reset's writes of LEGSUP (8F00h or
2000h) and of each port, all ones at the stop, all ones at and
in the hand-back; the tree's leaves, the skeleton's link, a close's unlink
and its charge, an isochronous TD's link, the budget's limit, a hub's
placement, the host delay, the toggle, a short control IN's count and its
status stage's direction, the isochronous frames, babble, the zero-length
packet, its IOC, and the release's frames.

Reading, on the second build machine, of `f114d715` (rebased on `0d9d07bc`):
the unaltered tree passes both suites with both kits, and all 42 altered
copies are rejected in both host builds, each in its case matched whole
("42 altered copies, 0 not rejected as required"). A single reading.

After them the script makes 63 more, 105 in all: the copies the interim
seam's own records name, made again against the suites that took their
cases ([seam-altered-copies.md](seam-altered-copies.md) sets each old
copy beside its successor). Four of them fail in `test_uhci_ct` or
`test_ct_irqthread`, where the fault is checked. A copy is rejected only
when both kits built it without a warning and its named case failed
(`tests/seam_mutations.py`).

Reading, on the second build machine, of `832c1a80`: all 105 altered
copies rejected in both host builds. A single reading.
