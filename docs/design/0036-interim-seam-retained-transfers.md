# 0036: the interim seam's retained transfers, answered (`UsbXferRetained`)

Proposed; its questions 80 to 83 decided under the maintainers' standing instruction, each by its recommended option with [an independent review] agreeing, not by the maintainers' own choice ("Decided" below). Its code is written with it on branch `wt/p15`. Roadmap task 3.24. It answers rdc-usb-class-drivers' proposal P15 (that repository's design record 0008, sections 4.1 and 7); its proposal P14, the same over contract 0.3, is a planned roadmap entry only (task 1.8, section 8).

## Decided

Under the maintainers' standing instruction (maintainers: "If agent raises a question or you need to make a decision, you may take the recommended option and consult [an independent review] with it."): for questions 80 to 83 the recommended option was taken, and [an independent review] agreed. The words in brackets stand in for a name in the instruction as given.

- Question 80: (a), TRUE only for a transfer a core holds off its pipe; `DmaKept` alone retains no transfer.
- Question 81: (a), the UHCI and OHCI cores' entry left NULL.
- Question 82: (a), every controller of `UsbHcs` asked, never through the transfer's device.
- Question 83: (a), an `HCD_OPS` member, each core walking its own `Held` list.

With the review's finding fixed (section 3, "A controller being released"): since every controller is asked, stopped ones among them, a query could reach a controller's state while its release frees it, outside the lock; each release now clears `Priv` under the lock before it frees anything.

## 1. Why

rdc-usb-class-drivers' adapter, written over this repository's interim seam (`src/include/usbnt.h`), counts each pipe's outstanding transfers and drains a pipe by cancelling and waiting for that count to reach 0. A transfer that a controller core holds off its pipe, its callback deferred to a halt that may never come, never brings the count down, and a cancel does not reach it: the drain waits for ever. Its record 0008, section 4.1, names the states it found (the EHCI core's `Held` list after an unanswered doorbell, a controller with `DmaKept`, a removed controller whose bus mastering could not be turned off) and asks the seam for one answer covering all of them, so that it reads none of a core's private state (P15):

- a query, `UsbXferRetained(X)`, called with the seam's lock held, TRUE when a core holds the transfer in such a state; the drain asks it of each transfer still outstanding after a cancel round, in the same hold of the lock in which it reads `Busy` and claims the transfer kept, and runs its kept completion after releasing the lock;
- `USB_XFER.Busy` stated in `usbnt.h` as the seam's mark that a transfer's end has been taken, which the adapter's arbitration reads.

Until the seam answers, that drain logs once and waits (its section 4.1): it calls nothing kept on a guess.

## 2. The retention states, core by core

Read at commit `ea06612` of this repository; line numbers are that commit's.

**The EHCI core (`src/ehci/hcehci.c`).** One list per controller, `EHC.Held` (136), linked through `QNext`. A transfer goes on it, with its `Busy` left 1 and its callback not run, in three ways, each only for a transfer that gave the controller client pages (`Pfn` set):

- `QhKeep` (528-570), when a queue head's unlink is not proven: `EhciCancel` (2019-2034, its call at 2032-2034) and `EhciPipeClose` call it when the controller does not answer the async advance doorbell (record 0016); the pipe is left with no queue head, so a later `UsbCancelPipe` finds an empty pipe and returns.
- `QhKeep` on a controller marked removed whose host could not turn its bus mastering off (`Fence` 2, record 0018): the same list. With the fence done (`Fence` 1) nothing is held; the transfers end as aborted.
- `FailPipe` (1868-1883), from `EhciFail` (1895-1945), on a fatal error whose halt is not seen (record 0018): the controller is marked `DmaKept` and failed, and the transfers on client pages are held while the others end with `USB_ERR_IO`.

A held transfer never returns to its pipe. It ends only once the controller's halt is seen: `EndHeld` (579-595, at `EhciStop` 882-905 and `EhciRelease` 2101-2132) ends it as aborted, and `EhciFail` with the halt seen ends it with `USB_ERR_IO` (1936-1944); on a controller whose halt is never seen, never.

**The interim xHCI core (`src/xhci-interim/hcxhci.c`).** The same form: `XHC.Held` (218), linked through `QNext`, transfers on client pages, never ended (records 0018 and 0019):

- `XhciFailPipe` (1899-1917), from `XhciFail` (1930-1984), on a fatal error or a command ring that does not stop, whose halt is not seen (the controller marked `DmaKept`);
- `XhciFence` (1997-2020), from `XhciCancel` (2166-2192), on a controller marked removed whose host refused to turn its bus mastering off (`Fence` 2); the controller is marked kept at its stop.

**The UHCI and OHCI cores.** No such state. Neither takes client pages (neither sets `USB_HC.SgMax`, so no transfer reaches them with `Pfn`); `UhciFail` (986) and `OhciFail` (1529) end every transfer on their schedules with `USB_ERR_IO` whether or not the halt is seen, and their cancels (`UhciCancel` 1104, `OhciCancel` 1637) leave the shared layer to end what remains. What a controller whose halt is not seen may still reach is the memory the core took from the DMA pool, kept by `DmaKept` (records 0015 and 0018), not a transfer.

**`DmaKept` on its own.** It is a mark on the controller's memory: the host frees no block it gave the core for DMA and no client buffer given to a transfer of the controller, for the rest of the run (`usbnt.h`, `UsbShutdown`). It does not hold a transfer by itself. A controller whose halt at the host's request is not seen (`UsbHaltController`, record 0018, section 7) is marked `DmaKept` with its transfers still on their pipes; `UsbCancelPipe` (`src/common/usbxfer.c`, 274-305) then runs the core's cancel and ends whatever is left on the pipe as aborted, so their callbacks run. Where the core cannot prove at that cancel that the controller has let a transfer on client pages go (an EHCI queue head whose unlink is not proven: once the core has asked the halt it rings no doorbell, and the queue head is free only if the asynchronous schedule reads stopped or the halt reads so, `AsyncWaitAdvance` 259-292), the transfer goes on `Held` as above and is answered there. So every transfer whose callback a `DmaKept` controller defers is on a `Held` list, and every other transfer of such a controller is ended by the cancel (question 80).

**A removed controller.** Fenced (`Fence` 1): its transfers end as aborted after the fence (record 0018). Not fenced (`Fence` 2): on `Held`, both cores, as above. UHCI and OHCI: marked removed, their transfers end through the shared layer's cancel.

## 3. The contract

Declared in `usbnt.h` beside `UsbXferDone`:

- **What it answers.** TRUE when the transfer's current submission is still `Busy` and a controller core holds it off its pipe with memory the controller may still reach, its callback deferred to a halt that may never come: in the states of section 2, a transfer on the EHCI core's or the interim xHCI core's `Held` list. FALSE for every other transfer: one not `Busy`; one on its pipe, on any controller, a `DmaKept`, removed or failed one among them; one the shared layer keeps queued for a Clear TT Buffer (record 0023), which the cancel ends.
- **Final for that submission.** A retained transfer never returns to its pipe and is never completed with data. It ends, if ever, only through `UsbXferDone` as aborted or failed after a halt is seen, its callback then run by the next `UsbPollAll`. So a TRUE stays TRUE while that submission's `Busy` is 1, and once the end is taken (`Busy` 0) the answer is FALSE. A caller that claims the transfer on a TRUE treats such a later callback as late: rdc-usb-class-drivers' adapter returns at once from it (its section 4.1, "A late callback of a kept transfer"), and keeps the transfer's memory for the run, which is no less than the core needs.
- **Its context.** Called with the seam's lock held (`OsLock`), in any context that may hold it; the answer is a fact only for that hold, which is why the caller reads `Busy` and claims in the same hold. It takes no lock, waits for nothing, stalls for nothing, touches no register and changes nothing: it walks each controller's `Held` list, which the cores change only under the same lock (`QhKeep`, `FailPipe`, `EndHeld`, `XhciFailPipe`, `XhciFence`), so its length is bounded by the transfers outstanding.
- **How the shared layer finds the core.** It asks each controller of `UsbHcs` that has the new entry, the first TRUE being the answer, and never goes through the transfer's pipe and device (question 82): a device's slot in `UsbDevs` is reused after its detach, and a retained transfer outlives its device, so `X->Pipe->Dev->Hc` may name another controller by then. A transfer is on one list at most. One limit follows: a controller whose slot of `UsbHcs` a host has replaced (`AddControllerAt` with `Replace`, a stopped controller's slot) is no longer asked. A controller that still has a held transfer after its stop is always marked `DmaKept` (section 2), so its memory is the host's to keep; the answer for its transfers then falls to FALSE, the direction in which a caller waits rather than takes a buffer back.
- **A controller being released.** The query asks every controller, a stopped one among them, and `UsbReleaseController` lets the lock go before it calls the core's release, which frees the controller's state outside the lock. So `EhciRelease` and `XhciRelease`, once they have decided to free (the halt seen, nothing outstanding; on EHCI after `EndHeld` has ended what `Held` held, so that a held transfer's TRUE lasts as long as its `Busy`), clear `Priv` under the lock before they free anything, and no longer clear it again after their frees, outside the lock, so that every write of `Priv` at the release is made under the lock; `EhciRetained` and `XhciRetained` read `Priv` under the lock and answer FALSE when it is NULL. A query then either finds the state whole or finds none. A release that refuses (kept, removed, busy) frees nothing and detaches nothing. Skipping a controller that is not running was not taken: a stopped controller marked `DmaKept` keeps its held transfers, whose TRUE must last.
- **The entry.** `HCD_OPS.Retained`, a member appended after `Halt` so that no member moves, `BOOLEAN (*Retained)(USB_HC *Hc, USB_XFER *X)`, with the same context; a table without it reads NULL, which answers FALSE (question 83). The EHCI core's `EhciRetained` and the interim xHCI core's `XhciRetained` fill it; the UHCI and OHCI cores leave it NULL, since they hold none (question 81).

**`Busy`, stated** (P15's second half), at the member in `usbnt.h`: the seam's mark that the transfer's end is not yet taken. `UsbSubmit` sets it to 1 under the lock (and back to 0 in the same hold when the submit is refused); `UsbXferDone` sets it to 0 under the lock when it takes the end, before the callback, which runs later, outside the lock, from `UsbPollAll` (`RunCompletions`). It is read under the lock. 0 means ended, not called back: the callback may still be waiting in another processor's detached done list or running. A transfer a core retains keeps 1. Nothing else in `src/` writes it (`usbxfer.c` 71-74, 238 and 267 at the commit read; the cores only read it).

## 4. What changes

- `src/include/usbnt.h`: `Busy`'s statement (a comment; no layout change), the member `HCD_OPS.Retained`, and `UsbXferRetained`'s declaration with its contract. In `scripts/arrival-usbnt/ranges.json`: the edit that appended `Halt` widened to append `Retained` after it, and one insert after source line 330 for the declaration.
- `src/common/usbxfer.c`: `UsbXferRetained`, after `UsbXferDone`; one insert of `ranges.json` after source line 107.
- `src/ehci/hcehci.c`: `EhciRetained`, a walk of `Held`, after `EhciHalt`; the operations table's last entry; and `EhciRelease`'s detach of `Priv` under the lock before its frees. In `scripts/arrival-usbnt/permitted-src.json`: three regions (source lines 345, 1227 and 1231 to 1232) and the table's region of record 0018 widened.
- `src/xhci-interim/hcxhci.c`: `XhciRetained`, the same walk of its `Held`, before `XhciRelease`; the table's last entry; and `XhciRelease`'s detach of `Priv` under the lock before its frees: three regions (source lines 1766, 1777 and 1788 to 1789) and the table's region of record 0018 widened. Kept to those four hunks. The work of record 0034 on branch `wt/move-6` (the xHCI core's timers and poller) is in `candidate/xhci98`, not on the interim seam, and touches none of these files.
- `src/uhci/hcuhci.c`, `src/ohci/hcohci.c`: nothing (question 81).

## 5. What stays

No core ends, holds or frees anything differently: the query reads the lists the cores already keep, and a release clears `Priv` earlier, under the lock, than it did, freeing the same things. The seam's other services and entries, and every host, are unchanged; the change to `src/include` is an addition that no host implements and no host calls, and no host of rdc-usb-windows or rdc-usb-dos defines an `HCD_OPS` table, so neither needs a change with it (`AGENTS.md`, "A change to `src/include`"). `candidate/xhci98` is not on the interim seam; what it retains after an unproven halt is contract 0.3's (`rdcuhost.h`, "Ownership"), which P14 addresses (section 8).

## 6. Questions for the maintainers

Numbered after roadmap question 79. Each was decided under the maintainers' standing instruction, its recommended option, (a), taken with [an independent review] agreeing ("Decided" above).

**Question 80: what `DmaKept` contributes to the answer.**
- (a) TRUE only for a transfer a core holds off its pipe (the `Held` lists); a transfer still on its pipe of a controller marked `DmaKept` answers FALSE, since the cancel ends it and its callback runs; the memory rule of a kept controller stays at the controller (`USB_HC.DmaKept`, `UsbShutdown`) (recommended: "final for that submission" holds only for a transfer that cannot return to its pipe, and every transfer whose callback a kept controller defers is already on a `Held` list).
- (b) TRUE for every busy transfer of a controller marked `DmaKept`: a TRUE that the cancel then contradicts by running the callback; a caller asking after its cancel round, as the adapter does, would never see it.
- (c) As (b), and the shared layer's `UsbCancelPipe` changed to hold such transfers instead of ending them: a change of behaviour of every core, for memory the host keeps already.

**Question 81: the UHCI and OHCI cores' entry.**
- (a) None: their `Retained` left NULL, which the shared layer answers FALSE, since neither takes client pages nor holds a transfer (recommended: no code where there is no state; should either come to hold one, its entry comes with it, and until then the answer errs only towards FALSE).
- (b) An entry in each that answers FALSE, so that every table names one.

**Question 82: how the shared layer finds the controller.**
- (a) Every controller of `UsbHcs` asked, at most `USB_MAX_HC`, never through the transfer's device (recommended: a retained transfer outlives its device, whose slot is reused).
- (b) Through `X->Pipe->Dev->Hc`, one controller asked; wrong once the device's slot is reused for a device of another controller.

**Question 83: where each core's answer lives.**
- (a) An `HCD_OPS` member appended after `Halt`, each core walking its own `Held` list (recommended: the lists stay the cores' own, as records 0016 and 0018 placed them; the walk is short and under the lock already held).
- (b) A mark in `USB_XFER` (a byte of its padding) that each core sets when it holds a transfer and clears when it ends it, read by the shared layer: no walk, but one more field each core must keep true in every path that holds or ends.
- (c) One shared held list in `USB_HC`, the cores' lists moved into `src/common`: a change of the cores' records, larger than the query needs.

## 7. How it is tested

Host tests in the suites that already create each state, each asking `UsbXferRetained` with the lock held, as its caller must:

- `test_ehci_stop.c`: neither transfer retained while on its pipe; the doorbell not answered at a cancel (the held transfer retained, the one ended as aborted not; still retained after a poll; with the halt seen at the stop, ended and no longer retained; with the halt never seen, still retained after the stop and the refused release); a controller that reads all ones during the doorbell's wait (retained); a removed controller fenced (not retained, and its other transfer, still on its pipe, not retained) and not fenced (retained, still after the stop); a removed controller's interrupt pipe, fenced and not; a removal during the periodic unlink (retained); and the halt at the host's request not seen with both transfers outstanding (`DmaKept` set, neither retained while on its pipe; the cancels end both as aborted, their callbacks run, the model's asynchronous schedule reading stopped, and neither is retained after).
- `test_irq_ehci.c`: a fatal error with the halt seen (neither retained) and not seen (the transfer on client pages held and retained, the other ended and not; still retained after the stop and the release), the halt at the host's request failing first in the second (`DmaKept`, both on their pipes, neither retained).
- `test_xhci_gaps.c`: the same for the interim xHCI core's `XhciFail`; a removed controller with the host's fence done and refused (retained only when refused, still after the stop and the release); the rings' case in which the fence was refused at a cancel (retained).
- A query racing a release: in `test_ehci_stop.c` (the release after the halt was seen, with a held transfer ended by it) and `test_xhci_gaps.c` (a release after a clean stop), the query is made at every free of the release, of a busy transfer on no list, so that it reaches the core's walk: FALSE each time, and `Priv` already NULL when the controller's state block is freed.
- `test_irq_uhci.c`, `test_irq_ohci.c`: the fatal error with the halt seen and not seen, with the halt at the host's request failing first in the second: no transfer retained, before or after; these are the cases in which a transfer completes.

The suites must fail against altered copies: the shared layer answering TRUE for any busy transfer of a kept controller (option (b) of question 80), or FALSE always; the EHCI core answering FALSE, or TRUE for any transfer on client pages, or its table without the entry; the interim xHCI core answering FALSE, or TRUE on a removed or kept controller; each release without its detach. The checks (`scripts/build.ps1`: the arrival and range checks, the per-unit compiles, the host suites with MSVC 6.0 and Open Watcom 2) are recorded in `docs/testing/retained-transfers.md`. No harness configuration reaches these states (QEMU's controllers answer the doorbell and halt), so no emulator reading is taken.

## 8. P14, planned

rdc-usb-class-drivers' P14 asks the same of contract 0.3: `RdcuSvcXferKept(host, xfer)` once for each transfer the core holds in any retention state, in place of its callback, and `RdcuSvcKeptDone(host)` after the last for the controller, with the alternatives it names (the callback run once with a kept status, or a query of the held set after the stop). It changes `rdcuhost.h` and needs a record of its own with the cores moved onto the contract; it is entered in the roadmap as planned (task 1.8) and nothing of it is designed or built here.
