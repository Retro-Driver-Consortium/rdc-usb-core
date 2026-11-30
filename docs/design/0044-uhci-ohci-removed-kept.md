# 0044: a UHCI or OHCI controller whose halt cannot be read is kept at its stop and its release, and `UsbShutdown` counts a removed controller as kept

Built with it. It is the task of its own that record 0041, section 11 ("Found, left to a task of its own"), leaves for the gap between `UsbShutdown`'s declaration and the UHCI and OHCI cores. Its questions 200 and 201 are decided under the maintainers' standing instruction, each by its recommended option, not by the maintainers' own choice; [an independent review] agreed with both, on the condition that a poll marking a controller removed marks it kept in the same hold, which record 0041's question 202 has since put in ("Decided" below). Agreed under the maintainers' blanket decision (maintainers: "Existing and future"), the review having agreed it.

## Decided

Under the maintainers' standing instruction (maintainers: "If agent raises a question or you need to make a decision, you may take the recommended option and consult [an independent review] with it."): for questions 200 and 201 the recommended option was taken, and [an independent review] agreed with both, conditional on the poll-side mark of record 0041, question 202 (section 4), which is now in. This is not the maintainers' own choice. The words in brackets stand in for a name in the instruction as given.

- Question 200: (a), the UHCI and OHCI stops and releases keep a controller marked removed or reading all ones, as the EHCI and interim xHCI cores do; a controller still readable and not yet halted is refused as before (section 3).
- Question 201: (a), `UsbShutdown` marks every controller marked removed kept, under the lock, before it detaches any device (section 4).

## 1. The gap

Read at `e7e276e` (`dev`).

- **The declaration.** `UsbShutdown` (`src/include/usbnt.h`, the comment above its declaration) answers `USB_ERR_DMAKEPT` "when the halt of any controller was not proven ... (its DmaKept set; a controller that reads all ones or was marked removed counts as not proven)", and says that `UsbReleaseController` then "answers USB_ERR_DMAKEPT for such a controller at every call".
- **The code.** `UsbShutdown` (`src/common/usbdisc.c` 212-238) detaches every device, then stops each running controller from the last slot to the first, and answers `USB_ERR_DMAKEPT` only when a controller's `DmaKept` is set.
- **The EHCI and interim xHCI cores** meet the declaration: `EhciStop` (`src/ehci/hcehci.c` 929-966) and `XhciStop` (`src/xhci-interim/hcxhci.c` 1011-1028) set `DmaKept` for a controller marked removed and log it, and set it when the halt is not seen (all ones included, since all ones never reads halted); `EhciRelease` (2158-2173) and `XhciRelease` (2346-2360) answer `USB_ERR_DMAKEPT`, `DmaKept` set and nothing freed, for a controller marked removed or already kept, and for one whose status reads all ones or not halted.
- **The UHCI and OHCI cores** do not: `UhciStop` (`src/uhci/hcuhci.c` 359-371) and `OhciStop` (`src/ohci/hcohci.c` 506-519) only skip their writes for a controller marked removed and leave `DmaKept` clear; `UhciRelease` (1163-1170) and `OhciRelease` (1708-1715) answer `USB_ERR_IO` for it, and for one reading all ones, and never read `DmaKept`, so a controller kept by a halt at the host's request not seen (`UhciHalt`, `OhciHalt`) and halted later has its memory freed by a later release.
- **The order.** `UhciPipeClose` gives a queue head and its TDs back to the shared pool only while `DmaKept` is clear (`hcuhci.c` 813, its `IsoClose` 584), and `OhciPipeClose` and the OHCI `IsoClose` take TDs back only while it is clear (`hcohci.c` 1154, 727 to 740). `UsbShutdown` closes every pipe at its detach, before any stop. Even with the stops setting the mark, a removed controller's descriptors would already be back in the pool the other controllers share. Record 0041 found the same order for its `UsbStopController` and sets the mark at its step 1, before the detach (its section 3.3).

So a scanning host's shutdown after a UHCI or OHCI controller was marked removed (by its poll on reading all ones, record 0012, or by the host) answers `USB_OK`; the host may free memory the controller can still reach, and the pool has had that controller's descriptors back already.

**What the records on retained and kept transfers say of it.** The UHCI and OHCI cores hold no transfer off its pipe and leave `HCD_OPS.Retained` NULL (record 0036, question 81); their transfers end through the shared layer's cancel, and `UsbXferRetained` answers FALSE for a transfer on its pipe on a kept controller (`usbnt.h`). Kept transfers (record 0038) are a notion of the contract, which no core on the interim seam uses. Neither is changed: `DmaKept` keeps memory, not transfers. Record 0040 does not touch the UHCI or OHCI cores.

## 2. What changes, in short

- `UhciStop` and `OhciStop` set `DmaKept` for a controller marked removed, and log it, as `EhciStop` and `XhciStop` do; for one not marked they read the status once after their writes (`USBSTS`, `HcControl`) and set it when the read is all ones.
- `UhciRelease` and `OhciRelease` answer `USB_ERR_DMAKEPT`, `DmaKept` set and nothing freed, for a controller marked removed, one already kept, and one whose status reads all ones. One still running, or readable and not yet halted, is refused with `USB_ERR_IO`, nothing freed, as before.
- `UsbShutdown` sets `DmaKept`, under the lock, on every controller marked removed before it detaches any device; its answer then follows from `DmaKept` as before.
- No change to `src/include`, to any `HCD_OPS` table or to the EHCI and interim xHCI cores.

## 3. The two cores (question 200)

**The stop.** A controller marked removed: `DmaKept` set, `<core>: removed at the stop; its memory kept` logged at `LOG_ERR`, no register touched (record 0012). One not marked: the writes as before, then one read of `USBSTS` (UHCI) or `HcControl` (OHCI); all ones sets `DmaKept` and logs `<core>: reads all ones at the stop; its memory kept`. The read adds no wait. The stop does not wait for the halt: `UhciStop` writes Run/Stop clear and the controller halts at the end of its frame (UHCI 1.1, section 2.1.1), and the release reads it.

**The release.** In the order of `EhciRelease`: marked removed or `DmaKept` set, `USB_ERR_DMAKEPT` with `DmaKept` set, no register read; running, `USB_ERR_IO`; the status read once, all ones `USB_ERR_DMAKEPT` with `DmaKept` set; not halted (UHCI `HCHalted` clear) or not in USBRESET (OHCI), `USB_ERR_IO` with nothing freed; then the checks and frees as before. `DmaKept` is final, as the declaration says ("at every call"): a controller kept by a halt at the host's request not seen is not freed by a later release that finds it halted.

**What stays:** the `USB_ERR_IO` of a release that finds a readable controller not yet halted, with nothing freed, so that a later call, after the halt, frees it (`test_sched_uhci.c` and `test_sched_ohci.c`, `ReleaseAfterHalt`, hold it; rdc-usb-dos sleeps 2 ms after `UsbShutdown` before its releases for this reason). Every pipe close. The poll's mark is record 0041's: since its question 202, `UhciPoll` and `OhciPoll` set `DmaKept` with `Removed`, in the same hold, when they read all ones.

**The options.**

- (a) The two cores aligned with the EHCI and interim xHCI cores for a controller whose halt cannot be read (removed, all ones, already kept); a readable controller not yet halted refused and retried as today (recommended): the declaration holds for every controller it names, and nothing changes for a controller that answers.
- (b) As (a), and the stops also wait for the halt with a bound, as `UhciHalt` and `OhciHalt` do, marking kept when it is not seen: closes the case of a controller that answers but never halts at `UsbShutdown`, at the cost of a wait of up to 50 ms in every stop and of the retry `ReleaseAfterHalt` holds; a change of every stop's timing, which wants readings on hardware first. Left to a record of its own should a controller that answers and never halts be met.
- (c) The cores unchanged, `UsbShutdown` alone counting `Removed`: its answer right, but `UsbReleaseController` still `USB_ERR_IO` for a removed controller against the declaration, a controller kept by the halt at the host's request still freed by a later release, and `UsbStopController` (record 0041) relying on its own mark alone.

## 4. `UsbShutdown` (question 201)

Before its detach, under the lock (`OsLock`), every controller of the table marked removed has `DmaKept` set; a free slot (NULL, record 0041) is passed over. The detach's closes then keep a removed controller's descriptors, its stop logs it kept, and the answer is `USB_ERR_DMAKEPT`, as the declaration says. Its order (every device first, then the stops from the last slot to the first) and its answer for every other controller are unchanged. The mark is the one record 0041 sets at `UsbStopController`'s step 1, so that the two shutdown paths of the interim seam keep the same memory.

**A poll during the shutdown.** The pass reads `Removed` once under the lock and lets it go before the detach; a `UsbPollAll` on another processor may find a controller reading all ones after it. Record 0041's question 202 closes that: the UHCI, OHCI and EHCI polls set `DmaKept` with `Removed` in the same hold, so the detach's closes keep the descriptors of a controller its poll marked removed at any time. The review of questions 200 and 201 agreed with them on that condition. The pass is then for a controller the host marked removed (`Removed` set by the host, `Gone`, without a poll), which no poll marks kept.

**The options.**

- (a) The mark before the detach (recommended): the closes see it, as record 0041 found they must.
- (b) The cores' stops alone: the answer right, but a removed UHCI or OHCI controller's queue heads, EDs and TDs back in the shared pool at the detach, before the stop marks it.
- (c) The stops moved before the detach: changes the order every scanning host relies on (rdc-usb-windows' `src/nt/ntmain.c` holds its device tree and its blocks across the call on it, as the comment beside the call says) and the order record 0041 keeps.

For the EHCI and interim xHCI cores the earlier mark only keeps at the detach what their stops would have kept: their stops set it for a removed controller anyway, and the host then keeps every block it gave the core.

## 5. The hosts

None changes. Each treats `USB_ERR_DMAKEPT` from `UsbShutdown` and any status but `USB_OK` from `UsbReleaseController` as memory kept (rdc-usb-windows' `src/nt/ntmain.c` and `src/vxd/rdcuvxd.c`, rdc-usb-dos' `src/dos/rdcuusb.c`, read at their `dev`); they now meet it for a removed UHCI or OHCI controller as they already met it for an EHCI or xHCI one. `rdcuehci.sys` drives EHCI only.

## 6. How it is tested

- `tests/host/test_gone_uhci.c` and `test_gone_ohci.c`, new: each core's source in a register model (status and control registers as UHCI 1.1, sections 2.1.1 to 2.1.3, and OHCI 1.0a, section 7.1.2, describe them; a controller that ignores the halt; one that reads all ones), linked with `usbdisc.c`, blocks given back to the DMA pool counted. Cases: a controller marked removed stopped by its core (kept, logged, no register touched, the release `USB_ERR_DMAKEPT` at two calls, nothing freed); one kept by the halt at the host's request not seen and halted after (the release `USB_ERR_DMAKEPT`); one reading all ones at the stop, not marked (kept at the stop); one reading all ones only at the release (kept there); `UsbShutdown` with a device on a controller marked removed by the host and by its poll (the poll marking it kept as well, record 0041, question 202; `USB_ERR_DMAKEPT`, endpoint 0's descriptors not given back at the detach); and, as the control, `UsbShutdown` on a healthy controller (`USB_OK`, the descriptors given back, the release frees). Every case but the control fails against `dev` at `e7e276e`, before record 0041's code; with only the cores changed the two `UsbShutdown` cases still fail (the descriptors given back), and with only `UsbShutdown` changed every case of the cores fails. Composed on `dev` with record 0041's code, the case of a host's mark still needs `UsbShutdown`'s pass, and the poll's case is held by the poll's own mark.
- `test_irq_uhci.c` and `test_irq_ohci.c`: the case of a controller that reads all ones once and then answers again expects `DmaKept` set by the stop and `USB_ERR_DMAKEPT` from the release, where it expected `USB_ERR_IO`.
- Every other suite as it is (`test_sched_uhci.c` and `test_sched_ohci.c`'s release retried after a late halt among them), with MSVC 6.0 and Open Watcom 2; the per-unit compiles, the rule, text, range and arrival checks. The results are in `docs/testing/uhci-ohci-removed-kept.md`.

## 7. Where the code goes

- `src/uhci/hcuhci.c` and `src/ohci/hcohci.c`: the stops and releases, regions of `scripts/arrival-usbnt/permitted-src.json` (the stop's region and the release's, the latter widened by one line for the status variable), with this record as their reason; their rows of `src/ARRIVAL-usbnt.tsv` brought to the files by `arrival.py make`.
- `src/common/usbdisc.c`: `UsbShutdown`'s mark, an insert of `scripts/arrival-usbnt/ranges.json` after WINUSB 1.4's line 2273, and its comment, the replace of line 2269.
- `scripts/test-usb.ps1`: the two suites.

It is composed with record 0041's code on `dev`: it touches no entry of that record, `UsbShutdown` keeps that record's NULL checks in its two loops with this record's pass before them, and the regions of `permitted-src.json` and the edits of `ranges.json` of both records stand together, the manifest's rows of `hcuhci.c` and `hcohci.c` the files' hashes as the check reads them.

## 8. Questions

Each with its options and the recommendation. Each is decided, not by the maintainers' own choice but under their standing instruction (maintainers: "If agent raises a question or you need to make a decision, you may take the recommended option and consult [an independent review] with it."): the recommended option taken, [an independent review] agreeing, conditional on record 0041's question 202, which is in.

- **Q200. The UHCI and OHCI stops and releases for a controller whose halt cannot be read** (section 3). (a) Kept as the EHCI and interim xHCI cores keep it: the stop marks a removed controller, or one reading all ones, kept; the release answers `USB_ERR_DMAKEPT`, nothing freed, for one removed, kept or reading all ones; a readable controller not yet halted refused with `USB_ERR_IO` and retried as today (recommended); (b) as (a), and the stops wait for the halt with a bound; (c) the cores unchanged, `UsbShutdown` alone counting `Removed`. Decided: (a).
- **Q201. `UsbShutdown` and a removed controller** (section 4). (a) Every controller marked removed marked kept under the lock before the detach (recommended); (b) the cores' stops alone; (c) the stops moved before the detach. Decided: (a).
