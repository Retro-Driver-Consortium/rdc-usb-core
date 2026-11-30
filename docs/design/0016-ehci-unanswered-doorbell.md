# 0016 - The EHCI core keeps what a controller may still reach until it sees the halt

**Status: Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). The maintainers agreed that the core holds everything ("Decided"). The blanket agreement for existing records applies (roadmap, "Decided").** It changes the behaviour of `src/ehci/hcehci.c` by regions of `scripts/arrival-usbnt/permitted-src.json` with their reasons, as records 0010 and 0012 do; `candidate/usbnt` keeps WINUSB 1.4's text unchanged. No change to `src/include`: it uses the status and the mark record 0015 added to the interim seam (`USB_ERR_DMAKEPT`, `USB_HC.DmaKept`) and `UsbShutdown`'s result, unchanged. It is a fix within the rule for the interim cores (record 0011, section 5, "What the interim core receives": hangs, interrupt storms or data loss found by work already happening), found by work on rdc-usb-windows's NT 3.1 to 4.0 driver (its design record 0006, section 11.7). Section 9 adds the start's halt before its reset, as the maintainers chose (question 4; `docs/roadmap.md`, task 3.20).

## Decided

- **What keeps memory safe when the controller never answers the doorbell** (rdc-usb-windows's roadmap question 96, its design record 0006, section 10, question 10; maintainers: "Core holds everything (Recommended)"), put to them as: "NT 3.1-4.0 driver, EHCI stop: if the controller never answers the 'remove from schedule' doorbell, what keeps memory safe until the halt is seen?" The option chosen reads: rdc-usb-core's EHCI core keeps the queue heads, transfer descriptors and transfers with client pages until it sees the halt (the same idea as the xHCI fix, rdc-usb-core record 0015). The other options were the core and the class cores' DMA buffers both, and that driver's hold during the stop only.

## Why a record of its own

Record 0015 is the interim xHCI core's, and its question 4 asked whether the EHCI core's stop, which discards its halt wait the same way, should be taken into it; the answer adopted there was a record of its own. The EHCI change is wider than 0015's: besides the stop, it reaches the doorbell's handshake, which has no xHCI counterpart, and the transfers on a pipe whose queue head was not released. It reuses 0015's seam and adds nothing to it.

## What this record is

**What changes** (`src/ehci/hcehci.c`):

- **The doorbell's answer is read.** `AsyncWaitAdvance` returns whether the unlinked queue head is proven out of the controller's reach: the asynchronous schedule was idle, the controller answered (Interrupt on Async Advance set), or it reads halted. Not within the 20 ms bound, or the controller reading all ones: not proven. `QhUnlink` returns that result; for a controller marked removed (record 0012), which is not touched, it returns not proven.
- **A queue head not proven free is kept.** `EhciPipeClose`, `EhciCancel` and `EhciPipeReset` put such a queue head, with its transfer descriptors, on the controller's kept list instead of giving it back to the pool or linking it again; the pipe is left without one (`HcPriv` NULL), so its later transfers fail with `USB_ERR_NODEV` until it is opened again. One line is logged.
- **Transfers on client pages are held.** On that list's way, the pipe's transfers that gave the controller client pages (`USB_XFER.Pfn` set) are taken off the pipe and held: not completed, their callbacks not run, their pages still the controller's. The pipe's other transfers (on a contiguous buffer, `Phys`) end as they end now, aborted by the shared layer (`UsbCancelPipe`): their buffers are the class cores', which the maintainers' decision leaves out. On a controller marked removed nothing is held (question 1).
- **The halt ends the hold.** The stop (`EhciStop`) clears Run/Stop and both schedule enables and waits for HCHalted, up to 50 ms as before. Seen: the held transfers end as aborted (their callbacks run at the next `UsbPollAll`), and the release (`EhciRelease`) gives the kept queue heads back to the pool with the rest. Not seen, or the controller reading all ones, or marked removed: the controller's memory is marked kept (`Hc->DmaKept`), one line is logged, nothing more is written to it (not CONFIGFLAG), and the held transfers stay held for the rest of the run.
- **The start's failure with Run/Stop set** ("ehci: controller did not start"): Run/Stop is cleared and the halt waited for as at the stop, with the same mark when it is not seen. WINUSB 1.4 returned with Run/Stop set and the controller holding the core's frame list and schedule heads.
- **The release** refuses a controller marked removed or kept with `USB_ERR_DMAKEPT` (it answered `USB_ERR_IO`), and marks it kept when its own read of `USBSTS` does not show HCHalted, as record 0015's release does.

**What stays.** The doorbell's 20 ms bound and its wait in sleeps (record 0010); the stop's 50 ms bound; the periodic queue heads' unlink (a 2 ms sleep); the isochronous paths; the interrupt claim and the removal mark (record 0012); `HCD_OPS` (`Stop` stays `void`); the interim seam (`usbnt.h`, `usbos.h`); `src/common`; the other cores; `candidate/usbnt`.

**What it does not decide.** A class core's own DMA buffers (option not chosen); a host's wait for a held transfer (question 2 and section 6); the contract proper (`src/include/rdcuhost.h`), whose step 3 of record 0006, choice 8 already says the same of a stop whose halt is not proven.

Line numbers are those of `src/` at rdc-usb-core `8988115` unless WINUSB 1.4's are named ("USBNT", `candidate/usbnt/hcehci.c`).

### What was read

- rdc-usb-core at `8988115`: `src/ehci/hcehci.c`, `WaitOp` (143-160), `WaitOpSleep` (175-192), `AsyncWaitAdvance` (194-205), `QhUnlink` (224-251), `QhAlloc` and `QhFree` (347-375), `EhciStart` (377-473), `EhciStop` (475-489), `EhciPipeClose` (986-1002), `EhciSubmit` (1050-1111), `CheckQh` (1124-1161), `EhciPoll` (1163-1204), `EhciCancel` (1233-1252), `EhciPipeReset` (1254-1270), `EhciRelease` (1285-1301); `src/common/usbxfer.c` (`UsbXferDone`, 67-106; `UsbPollAll`, 140-158; `UsbReleaseController`, 163-171; `UsbCancelPipe`, 243-259; `XferSync`, 279-323; `UsbTransferPages`, 388-428; `UsbClosePipe`, 528-536); `src/common/usbdisc.c` (`UsbShutdown`, 201-225); `src/include/usbnt.h` (`USB_XFER`, `USB_HC`, `UsbShutdown`'s comment); records 0006 (choice 8), 0010, 0012, 0013 and 0015.
- rdc-usb-windows at `fed3aa6`: its design record 0006, sections 6 ("Shutdown"), 10 (question 10) and 11.7; `src/nt/ntmain.c` (`StopAll`, `ShutdownStop`: the shutdown waits for the worker thread with no bound); `src/nt/ntos.c` (`NtDmaHold`). rdc-usb-class-drivers at its checkout: `src/storage/usbmsc.c`, `MscMove` and `DataDirect` (the storage core's data on client pages through `UsbTransferPages` when the controller takes page lists, `SgMax`). rdc-usb-dos at `8614655`: `src/dos/rdcuusb.c` and `src/dos/rdcutest.c`, which test `UsbShutdown`'s result already (its roadmap question 92).
- EHCI 1.0 (the copy record 0012 names, SHA-256 `c58e21fc633794eaef2832e440ade26fbeaa79b33ca6d081ad28a54b53057f11`): section 2.3.1, `USBCMD` (pages 18-20): Run/Stop, "The Host Controller must halt within 16 micro-frames after software clears the Run bit"; Interrupt on Async Advance Doorbell, "When the host controller has evicted all appropriate cached schedule state, it sets the Interrupt on Async Advance status bit in the USBSTS register", "The host controller sets this bit to a zero after it has set the Interrupt on Async Advance status bit", "Software should not write a one to this bit when the asynchronous schedule is disabled". Section 2.3.2, `USBSTS` (page 21): HCHalted, "The Host Controller sets this bit to one after it has stopped executing as a result of the Run/Stop bit being set to 0". Section 4.8.2 (pages 72-73): "it is unknown whether the host controller has a cached pointer to them ... It cannot disturb the removed queue heads until it knows that the host controller does not have a local copy of a pointer to any of the removed data structures"; "Software may re-use the memory associated with the removed queue heads after it observes the Interrupt on Async Advance status bit is set to a one, following assertion of the doorbell"; "Software can determine when the list is idle when the Asynchronous Schedule Status bit in the USBSTS register is a zero".

## 1. The finding, verified

**The doorbell.** `QhUnlink` (224-251) takes an asynchronous queue head out of the list and calls `AsyncWaitAdvance` (194-205), which rings the doorbell, waits up to 20 ms for Interrupt on Async Advance (`WaitOpSleep`) and discards the result. Its callers then treat the queue head as free: `EhciPipeClose` gives it and its transfer descriptors back to the pool (`QhFree`, `OsFree`); `EhciCancel` reads its descriptors, idles it and links it again, and the shared layer completes the pipe's transfers as aborted (`UsbCancelPipe`), so the client may reuse their pages; `EhciPipeReset` idles it and links it again. By section 4.8.2 none of this may be done before the answer: the controller may still hold a cached pointer to the queue head and go on executing its descriptors, writing their tokens back into memory now another pipe's, and the data of a descriptor still active into pages the client has reused. The finding holds as rdc-usb-windows's record 0006, section 11.7 states it. It needs a controller that does not answer to show; none has been read.

**An all-ones read during the wait.** `WaitOpSleep` tests no all-ones read: a controller that goes during the wait reads Interrupt on Async Advance set and the wait ends at once as answered, with no handshake. Record 0012 kept a controller already marked removed out of the wait; one that goes during it was not.

**The stop.** `EhciStop` (475-489) clears Run/Stop and the schedule enables, waits up to 50 ms for HCHalted, discards the result, writes CONFIGFLAG 0 and clears `Running`. A controller still running is reported as stopped, as record 0015 found for the interim xHCI core. `EhciRelease` re-reads HCHalted before it frees (`USB_ERR_IO` otherwise), so the core's own frames and heads are guarded; the queue heads given back to the pool during running are not.

**The start's failure with Run/Stop set.** `EhciStart` sets Run/Stop (445) and returns `USB_ERR_IO` with it still set when HCHalted does not clear in 100 ms (446-449); the controller then holds the frame list and the two schedule heads.

**Which hosts reach it.** rdc-usb-windows's NT 3.1 to 4.0 driver builds `hcehci.c`; at shutdown `UsbShutdown` detaches every device (each pipe closed, each with an asynchronous queue head's doorbell) before the controllers' `Stop`, and the driver then frees every contiguous block when every release returned `USB_OK`. rdc-usb-dos builds it; its `UsbShutdown` comes only at a failed load. The Windows 95 VxD builds UHCI only (`EhciOps` a placeholder that refuses to start). WDM does not build it.

## 2. What the core can and cannot prove

- **The answer is the proof** (section 4.8.2): Interrupt on Async Advance read set after the doorbell. An idle schedule (Asynchronous Schedule Status 0) holds no cached pointer, which is why the doorbell is not rung then (section 2.3.1). A halted controller executes nothing (section 2.3.2).
- **The doorbell bit read clear is not taken as an answer** (question 3): the controller clears it after it sets the status bit, but section 4.8.2 permits reuse only once the status bit is observed.
- **There is no escalation during running.** Halting the controller to end the hold would stop every device on it; that is a choice beyond the decision (question 2).
- **The class cores' contiguous buffers are not held** (the option not chosen). A transfer on `Phys` ends aborted as now; a controller that did not answer may still write into that buffer. rdc-usb-windows's NT driver keeps such buffers during its stop (`NtDmaHold`); during running they stay exposed.

## 3. The change

### 3.1 Regions of `src/ehci/hcehci.c`

Each a region of `permitted-src.json` with this record and its reason; where a region of record 0010 or 0012 covers the same lines, it is widened to hold both records (as record 0015 widened 0012's).

1. **`EHC`** (after WINUSB 1.4's `struct _EISO *IsoList;`): `Kept`, the kept queue heads, linked by their `Next`; `Held`, the held transfers, linked by their `QNext`.
2. **`AsyncWaitAdvance`** (record 0010's region widened): returns `BOOLEAN`. An all-ones read at its start: `FALSE`, nothing written. The schedule idle: `TRUE`, as before with nothing written. Else the doorbell as before; after the wait one more read of `USBSTS`: all ones, `FALSE`, nothing more written; else the status acknowledged as before, and `TRUE` when the wait saw the answer or the controller reads halted. Since a code review found that its read-modify-write of `USBCMD` could undo a halt reported by the host's request, the doorbell is written under the lock and not at all once the core has halted the controller (record 0018, section 7.2: then `TRUE` only if the controller reads halted).
3. **`QhUnlink`** (its first line, and record 0012's region widened): returns `BOOLEAN`: `TRUE` for a queue head not linked, for a periodic one after its 2 ms, and as `AsyncWaitAdvance` answers for an asynchronous one; `FALSE` for a controller marked removed, after its 2 ms, a periodic queue head included (the mark read first since a code review found the periodic branch answered before it: record 0018, section 3.3).
4. **`QhKeep`** (new, after `QhFree`): under the lock, on a controller not marked removed, every transfer of the pipe that is busy and has `Pfn` set is taken off the pipe's queue (`Cur`, `Tail`) onto `Held`; the queue head goes on `Kept` and the pipe's `HcPriv` is cleared. Then one line, on a controller not marked removed: `ehci: no answer to the doorbell; a queue head and %u transfer(s) on client pages kept until the halt`. Worker context, no lock held at entry.
5. **`EhciHalt`** (new, before `EhciStart`): `USBCMD` read; all ones, `FALSE`; else Run/Stop and both schedule enables cleared and HCHalted waited for, 50 ms (`WaitOp`, which ends `FALSE` on an all-ones read). Work context, no lock held.
6. **`EndHeld`** (new, beside `QhKeep`): under the lock, each held transfer completed as aborted (`UsbXferDone`, with its `Pipe` set to NULL for the call so that the shared layer does not read a pipe that may be gone, and restored after), the list emptied. Called only once the halt is seen.
7. **`EhciStart`'s time-out** (after `ehci: controller did not start`): `EhciHalt`; not seen, `DmaKept` set and `ehci: did not halt after it did not start; its memory kept` logged. The start still fails with `USB_ERR_IO`.
8. **`EhciStop`** (record 0012's region widened): marked removed: `DmaKept` set, `ehci: removed at the stop; its memory kept`, no register touched. Else `EhciHalt`: seen, CONFIGFLAG 0 as before and `EndHeld`, with `ehci: halted; %u held transfer(s) ended` when there were any; not seen, `DmaKept` set, `ehci: did not halt at the stop (status %08x); its memory kept`, nothing written. `Running` cleared in every case, as before.
9. **`EhciPipeClose`, `EhciCancel`, `EhciPipeReset`:** `QhUnlink` not proven: `QhKeep`, and return (`EhciPipeReset` with `USB_ERR_NODEV`, its answer for a pipe with no queue head). Proven: as before.
10. **`EhciRelease`** (record 0012's region widened): marked removed or kept: `DmaKept` set, `USB_ERR_DMAKEPT`, nothing read or freed. `Running`: `USB_ERR_IO`, as before. `USBSTS` all ones or HCHalted clear: `DmaKept` set, `USB_ERR_DMAKEPT`. Then, as before, `USB_ERR_BUSY` while a schedule list is not empty; any transfer still held ended (`EndHeld`: the halt has just been read); the kept queue heads freed with the rest.

Context: each function runs where its caller already runs it: `QhUnlink`'s callers in the worker with no lock held (record 0010), the stop, the start and the release in work context with no lock held.

### 3.2 Not changed, and why

- **`HCD_OPS.Stop` stays `void`**, as record 0015 kept it: the mark on `USB_HC` carries the result.
- **The start's halt before its reset** (`EhciStart`, 402-406) discards its 50 ms wait's result and then sets HCRESET, which section 2.3.1 says software should not set while HCHalted is clear. That is record 0013's subject for xHCI, not this decision's (question 4). The maintainers' answer to question 4 took it into this record: section 9.
- **`IsoClose` and `IsoCancel`**: the isochronous descriptors leave the periodic schedule with no doorbell; unchanged.
- **A transfer held while a synchronous caller waits** (`XferSync`) keeps that caller waiting until the halt (section 5).

## 4. What a host must do (the contract)

Nothing new in the seam: `UsbShutdown` already returns `USB_ERR_DMAKEPT` when any controller's `DmaKept` is set, and `UsbReleaseController` returns the release's answer (record 0015, section 4). An EHCI controller kept by this record is kept as an xHCI one: the host frees nothing it gave the core for DMA, and no client page it gave a transfer of a kept controller, for the rest of the system's run. A transfer held during running is one whose callback has not run: its pages are the controller's until the callback runs, as for any transfer in flight.

## 5. What holding costs: a caller that waits

A held transfer's callback runs only at the halt. `XferSync` (`UsbTransfer`, `UsbTransferPages`, `UsbControl`) waits for its callback after a time-out with no bound of its own, as it must: the transfer lives on its stack. So a synchronous caller of a held transfer waits until the stop sees the halt, and for ever if it never does. In rdc-usb-windows's NT driver that caller is the worker thread (the storage core's `MscMove` on client pages), and the shutdown waits for the worker with no bound before it stops the controllers: on a controller that never answers the doorbell during running, the system's shutdown would wait for ever (section 6). Before this change the same controller would have had the transfer's pages handed back to the client while it might still write into them. The decision chose the hold; question 2 asks what ends the wait.

## 6. The hosts' changes

Each in its own repository, when its `core.commit` moves to the commit that brings this change; none is made here.

| Host | Builds `hcehci.c`? | Must change |
|---|---|---|
| rdc-usb-windows `src/nt` (NT 3.1 to 4.0) | Yes | Nothing for the memory: `StopAll` keeps every block when any release is not `USB_OK`, and `NtDmaHold` keeps the class cores' buffers during the stop. For the wait of section 5 (question 2, (a)): the shutdown's wait for the worker thread bounded, the controllers then left running as when the worker's object could not be referenced, and logged. Its log line "its memory kept (%d)" names the status (-10). |
| rdc-usb-dos `src/dos` | Yes | Nothing for the stop: it already tests `UsbShutdown`'s result and keeps its block and switches bus mastering off on `USB_ERR_DMAKEPT` (its roadmap question 92); an EHCI whose start timed out and did not halt now reaches that path. A held transfer leaves its request waiting in the worker, as section 5. |
| rdc-usb-windows `src/vxd` (Windows 95) | No: `EhciOps` is a placeholder that refuses to start | Nothing now. When it builds the EHCI core: the same as record 0015, section 6 asks of it for xHCI (`UsbShutdown`'s result tested, bus mastering stopped for a kept controller, since its pages go back with Windows). |
| rdc-usb-windows `src/wdm` | No | Nothing. |

## 7. How it is tested

- **A register-model host test, `tests/host/test_ehci_stop.c`,** in the pattern of `test_irq_ehci.c` and `test_xhci_stop.c`: the core's source included; `MmioRd32`, `MmioWr32`, `OsStallUs` redirected to a model of `USBCMD`, `USBSTS` (HCHalted, Asynchronous Schedule Status following the enable while running, Interrupt on Async Advance set by the doorbell or never) and the ports; `UsbDmaFree` and `OsFree` redirected to counters in front of the real ones; linked with `src/common/usbdisc.c` for `UsbShutdown`. Cases: the doorbell answered (the queue head freed, nothing kept, the stop and the release clean); not answered at a pipe's close (the queue head not freed, logged once; the halt seen at the stop, `UsbShutdown` `USB_OK`, the release frees it); not answered at a cancel with a transfer on client pages and one on a contiguous buffer outstanding (the first held: still busy, no callback, off its pipe; the second ended aborted; the pipe's next transfer refused; the halt seen: the held transfer ends aborted and its callback runs, everything freed); the same with a halt never seen (`UsbShutdown` and the release `USB_ERR_DMAKEPT`, the transfer still held, nothing freed, the release touching no register); a controller that halted on its own before the doorbell (proven, freed); one that reads all ones during the doorbell's wait (kept); one marked removed (kept, nothing held, no register touched); the start whose controller does not start (Run/Stop cleared; halted: not kept; never halting: kept, `UsbShutdown` says so). Built against altered copies of the change (the doorbell's result ignored; the stop's result ignored; the start's time-out not stopping the controller), each of which must fail it.
- **`tests/host/test_irq_ehci.c`:** its release of a removed controller expects `USB_ERR_DMAKEPT` and the mark, in place of `USB_ERR_IO`.
- **The other host tests, the arrival checks and the compiles** as record 0015: `scripts/test-usb.ps1` with MSVC 6.0 and Open Watcom 2; `arrival.py check` with `src-usbnt.json` and with the candidate's plan; `ranges.py check`.
- **Not read here:** the harness (QEMU's EHCI answers the doorbell, so the hold cannot be made there; the build host's processor is saturated by other work); a guest; a physical controller that does not answer.

## 8. The work done

On branch `wt/ehci-stop`, from `dev` at `8988115`: this record (`7ff8e16`); the code, its regions, the manifest row and `test_irq_ehci.c`'s expectation of the new status (`6b31501`); the host test `test_ehci_stop.c` (`9ceb5fa`). No roadmap task is ticked. Readings (`docs/testing/ehci-unanswered-doorbell.md`):

- **The host test:** `test_ehci_stop` 0 failures with MSVC 6.0 and Open Watcom 2; against three altered copies of the change (the doorbell's result ignored, the stop's result ignored, the start's time-out not stopping the controller), 25, 6 and 3 failures. The nine other host tests 0 failures.
- **The arrival checks:** `arrival.py check` with `src-usbnt.json` (60 regions applied, 0 differences) and with the candidate's plan; `make` byte for byte; `ranges.py check` 0 failures.
- **Owed:** the harness; the hosts' changes and their images (section 6); a physical controller.

## 9. The start's halt before its reset (task 3.20)

**Decided** (question 4, with `docs/roadmap.md`, question 22; maintainers: "Length 0; fix start halt here (Recommended)"): the start's halt before its reset is fixed in this record, as record 0013 fixed the interim xHCI core's (task 3.20). The details below are **adopted for the work, open to the maintainers**.

### 9.1 The finding

`EhciStart` writes `USBINTR` 0 and, when `USBSTS` does not read HCHalted, clears Run/Stop and both schedule enables and waits up to 50 ms for HCHalted (`WaitOp`); it discards the wait's result and writes HCRESET. EHCI 1.0, section 2.3.1 (`USBCMD`, HCRESET): "Software should not set this bit to a one when the HCHalted bit in the USBSTS register is a zero. Attempting to reset an actively running host controller will result in undefined behavior." A controller the firmware left running and that does not halt in the bound is reset while it runs; the reset's own wait (250 ms for HCRESET to read 0) may then pass, and the core goes on to give the controller its frame list and schedule heads. A controller that reads all ones at that read is taken as halted (`0xFFFFFFFF` has HCHalted set) and given HCRESET; the reset's wait then fails on the all-ones read.

### 9.2 The change

One region of `src/ehci/hcehci.c` (WINUSB 1.4's lines of the halt and the reset, `OpWr(e, EOP_USBINTR, 0)` to `OpWr(e, EOP_USBCMD, CMD_HCRESET)`), with this record and its reason:

- `USBSTS` read once after `USBINTR` is written. All ones: `ehci: controller gone at the start (status ffffffff)` logged, `USB_ERR_NODEV`, nothing more written: a controller gone before the core gave it anything (record 0012's sign; the interim xHCI core answers the same, record 0013).
- HCHalted clear: `EhciHalt` (section 3.1, item 5: Run/Stop and both schedule enables cleared, HCHalted waited for up to 50 ms, `FALSE` on an all-ones read). Seen: `ehci: running as found (status %08x), halted` logged and the start goes on to the reset as before. Not seen, or all ones during the wait: no HCRESET written, `Hc->DmaKept` set (the maintainers' direction for this task: a halt not seen goes to `DmaKept` as record 0015's does), `ehci: running as found (status %08x), did not halt; not reset, its memory kept` logged, the start fails with `USB_ERR_IO`.
- HCHalted set: the reset as before.

Why `DmaKept` though the core has given the controller no memory yet: the controller still runs, on the firmware's schedule, and may master memory the system now uses; the mark is what makes `UsbShutdown` and the release answer `USB_ERR_DMAKEPT`, and a host that gets that answer keeps its blocks and, where it has a means, switches the controller's bus mastering off (record 0015, section 4; rdc-usb-dos does, its roadmap question 92). The core's memory it keeps is the `EHC` alone (`OsAlloc`, not DMA). Unlike the interim xHCI core's start (record 0013), which refuses such a controller with `USB_ERR_IO` and no mark, this one is marked, as the maintainers directed for this task; whether the xHCI start should be brought in line is question 5.

Context: work, no lock held, as the start already is (`StartType`).

**What stays.** The 50 ms bound (section 2.3.1: 16 microframes); the reset's 250 ms wait; `USBINTR` written 0 first; the start's later failures; the handoff (record 0003 and task 3.14).

### 9.3 How it is tested

`tests/host/test_ehci_stop.c` gains cases, its model gaining a controller found running (Run/Stop and the asynchronous schedule enable set before the start, HCHalted clear) and a count of HCRESET writes: found running and halting (the halt written, HCRESET written after HCHalted is read, the start succeeds, not kept); found running and never halting (no HCRESET, `USB_ERR_IO`, `DmaKept` set, logged once, `UsbShutdown` and the release `USB_ERR_DMAKEPT`, nothing freed); found running and reading all ones during the wait (no HCRESET, nothing written after it went, kept); reading all ones at the start's read of `USBSTS` after the capability registers answered (`USB_ERR_NODEV`, no HCRESET, nothing written after it went). Built against an altered copy of the change (the halt's result ignored again), the test must fail. The other host tests, the arrival checks and the compiles as section 7.

## Questions for the maintainers

1. **A controller marked removed** (it reads all ones, or a host said so): its queue heads are kept either way. Its transfers on client pages: (a) ended as aborted, as now (record 0012), since no halt will ever be seen and a held caller would wait for ever; (b) held as for an unanswered doorbell. Answered: fenced, then aborted (maintainers: "Fence, then abort (Recommended)"), `docs/roadmap.md`, question 30 and task 3.19: the driver turns off the controller's bus mastering, then the transfers end as aborted; a change of the code.
2. **What ends a held transfer's wait** (section 5): (a) the halt only, as decided; each host bounds its own wait where a held caller would block its stop (the NT driver's shutdown: a bounded wait for its worker, the controllers then left running); (b) the core halts the controller at the first unanswered doorbell, so the hold ends at once with the halt seen, and the controller's devices are lost; (c) the halt only, and no host change. Answered for rdc-usb-windows's NT driver by its roadmap question 102 (maintainers: "Bound the shutdown wait (Recommended)"): it waits a limited time for its worker and, the worker not done, logs it, leaves the controllers running with their memory kept and lets the shutdown continue, which is (a) for that host. Open for the other hosts.
3. **What counts as the doorbell's answer:** (a) Interrupt on Async Advance read set, the asynchronous schedule idle, or the controller halted; (b) also the doorbell bit read clear, which a controller that fails to set the status bit may still show.
4. **The start's halt before its reset,** whose result is discarded before HCRESET: (a) left as it is here; (b) taken into this record, as record 0013 did for xHCI. Answered: (b), taken into this record (maintainers: "Length 0; fix start halt here (Recommended)"), `docs/roadmap.md`, questions 22 and 30 and task 3.20; a change of the code.

5. **The interim xHCI core's start and a controller found running that does not halt** (section 9.2): record 0013 refuses it with `USB_ERR_IO` and no mark; this record's EHCI start marks it kept. (a) Leave the two as they are; (b) bring the xHCI start in line, marking it kept (a region of `src/xhci-interim/hcxhci.c`, record 0013 widened); (c) take the mark out of the EHCI start. Recommended: (b), one behaviour for both cores, and the host learns that a controller was left running.
   Answered: (b) (maintainers: "Give xHCI the mark too (Recommended)"; `roadmap.md`, question 37), put to them as: "Interim xHCI core, at start: a controller found running that won't halt. The EHCI start now marks such a controller 'memory kept' (as you directed); the interim xHCI start refuses it without the mark." Built: record 0013, section 8 (branch `wt/xhci-kept-fence`, `99de5b6`; `docs/testing/xhci-kept-and-fence.md`).

### Answers adopted for the work

**Adopted for the work, open to the maintainers** (none of these is a maintainers' decision):

1. **(a).** The decision is about the doorbell, which a removed controller does not receive; record 0012 has the shared layer end its transfers. The maintainers' answer beside question 1 stands in place of this one.
2. **(a).** The decision chose the hold; the host's own stop is where a wait without bound would hang, and each host knows what it may leave running.
3. **(a).** Section 4.8.2 grants reuse only on the status bit.
4. **(a).** Not part of the decision; a record of its own if wanted. The maintainers' answer beside question 4 stands in place of this one.
5. **(a).** Each core keeps its own record's answer until the maintainers choose; the EHCI start follows the maintainers' direction for task 3.20.
