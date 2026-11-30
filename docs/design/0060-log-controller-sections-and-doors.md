# 0060: the log's controller sections and each host's door, record 0037's step 2 (roadmap task 2.11)

Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). Written as design only; steps 2a, 2b and 2c are built since (section 9, "Steps 2a and 2b as built" and "Step 2c as built"; questions 1242 to 1244 and 1372, decided as they were built). Its questions 1177 to 1182 are decided under the maintainers' standing instruction, each by its recommended option, not by the maintainers' own choice; [an independent review] agreeing with each, 1180 as revised to its finding (the epoch's reset keeps `Clears`), its other findings fixed ("Decided" below). So it is agreed under the maintainers' blanket decision (maintainers: "Existing and future"; the roadmap, "Decided"). It is the record task 2.11 waits for after record 0037's step 1 ("Not yet: the controllers' sections, each host's door"), and it changes record 0037 where section 2 says.

**Its number.** 0060 and questions 1177 to 1182 were set aside for this record; no record numbered 0060 and none of those questions is on any branch of this repository (a search of every branch's `docs/design` and `docs/roadmap.md`).

**Its base.** rdc-usb-core `29ccb07` (`dev`); rdc-usb-windows `a073f54f` (`dev`); rdc-usb-dos `7017949` (`dev`). Line numbers are those commits'. WINUSB 1.4-pre, its author's pre-release archive, read only, nothing taken (section 11).

## Decided

Under the maintainers' standing instruction (maintainers: "If agent raises a question or you need to make a decision, you may take the recommended option and consult [an independent review] with it."): for each of questions 1177 to 1182 the recommended option, (a), was taken; [an independent review] agreeing with each, 1180 as revised. The words in brackets stand in for a name in the instruction as given.

- Question 1177, how the export reaches a controller's part: (a), three members appended to a core's table, read through the controller's head (section 3).
- Question 1178, what a controller of the shared layer's cores serves: (a), its identity alone (section 4).
- Question 1179, the identity's words: (a), the location not the core's, the ladder's words "none" where a core has no ladder (section 4).
- Question 1180, where the notes' drain state lives: (a), appended to `XHCI_CORE`, kept by the start epoch, three of its words served (section 5.1).
- Question 1181, one controller's hold and its sections' order: (a), one hold, words first, the notes selected and copied in it (section 5.4).
- Question 1182, the doors: (a), one function code for every WDM driver's controller device, each door when its host can name its controllers, the retired hosts none (section 8).
- Questions 1242 to 1244, raised as steps 2a and 2b were built (section 9, "Steps 2a and 2b as built"), each its recommended option (a) under the same instruction, an independent review of the branch to check them: the xHCI part given the identity by its caller (1242); the ask's refusals with controllers (1243); the clear's order (1244).
- Question 1372, raised as step 2c was built (section 9, "Step 2c as built"), its recommended option (a) under the same instruction, [an independent review] agreeing: the table's members reach the core's state and the identity through the adapter's controller object.

## 1. Where this stands

**Built by step 1** (record 0037, section 9; roadmap task 2.11, `docs/roadmap.md` 175): the text ring, the export's two embedding sections, the clear and `RdcuLogRead`, in `src/common/usblogx.c`; the contract's entries at 0.9 (`src/include/rdcuhost.h` 1434-1605). An ask that names a controller is answered `RDCU_E_NOT_SUPPLIED` with nothing written (`usblogx.c` 528-530; `rdcuhost.h` 1571-1573, question 987), and so is a clear of notes that names one (`usblogx.c` 636-638).

**What record 0037 waited for, and what has landed since.**

- Record 0034's move and the record of its step 6 (record 0037, section 4): the timers, the poller, the DMA retention and record 0039's start, recovery, containment and stop are built (task 4.6, `docs/roadmap.md` 240); the xHCI engine is in `src/xhci`, its state `XHCI_CORE` (`src/xhci/xhci_core.h` 315-784) holding the counter block (`Counters`, 681) and the extension (`Hc`, 705), which holds the note ring (`XHCI_LOG Log`, `src/xhci/xhci.h` 8587) and the start epoch (`StartEpoch`, 6090). The counter block is 366 words (`src/xhci/xhci_counters.h` 625-626).
- The front of several cores (record 0057, step 4c; record 0056, step 5a): every controller handle begins with its core's table (`RDCU_CTL_HEAD`, `src/include/rdcucore.h` 91-93), and the front reaches a core through it (`rdcuhost.h` 1131-1151). The log's entries are the front's alone, in no core's table (`rdcuhost.h` 1137-1138).
- The UHCI, OHCI and EHCI cores on the contract (record 0056, steps 5b, 5c and 6): each has its table (`RdcuCoreUhci`, `src/uhci/hcuhci.c` 2027-2035; `RdcuCoreOhci`, `src/ohci/hcohci.c` 2695; `RdcuCoreEhci`, `src/ehci/hcehci.c` 4346), its controller state `USB_HC` beginning with the head in the contract build (`src/include/usbnt.h` 515-521), made at the create by `UsbCtlNew` (`src/common/rdcuctl.c` 32-62), which keeps the vendor and device ids (58-59) and not the revision or the class.
- **Not landed:** the xHCI core's table. Record 0057, section 6, places it with record 0050's pair 6 (the head first in `XHCI_CORE`), and pair 6 is not built (`docs/roadmap.md` 239). Until it is, the xHCI core gives out no `RDCU_CTL`, so no host can name an xHCI controller in an ask.

**What changed for the hosts.** rdc-usb-windows's NT 3.1 to 4.0 driver (`src/nt`) and Windows 95 VxD (`src/vxd`, `RDCUHCD.VXD`) are retired and keep their pins (this repository's question 488; rdc-usb-windows's question 493); their doors in record 0037, section 3.8, are not made. NT 3.1 to 4.0 and Windows 95 are served by rdc-usb-windows's WDM drivers on rdc-winwdm instead (its question 493), and `rdcuehci.sys` is to carry the UHCI and OHCI cores beside the EHCI core there (rdc-usb-windows's record 0052, proposed).

## 2. What this record changes in record 0037

- **Section 3.2**, "A controller of a core that has no part to give (the UHCI, OHCI and EHCI cores and the interim xHCI core, whose lines are in the text ring) has no controller sections": the three cores on the contract give a part of one section, the controller's identity (section 4, question 1178). The interim xHCI core has no table (`rdcuhost.h` 1149-1151) and so is never named in an ask.
- **Section 3.2, `CTL_IDENT`'s words**: the core kinds 2 to 4 added, the location word and the ladder's three words given a "none" value (section 4, question 1179). **`XHCI_LOG_STATE`** grows by three words, by section 3.6's rule (section 5.6).
- **Section 3.4, "How common code reaches xHCI's sections"**: through members of the core's table, not "through the controller's state" (section 3, question 1177).
- **Section 3.8**: the NT and VxD doors of rdc-usb-windows not made (section 1); the WDM door one function code for both WDM drivers (section 8, question 1182).
- **Question 987**: an ask naming a controller is answered `RDCU_E_NOT_SUPPLIED` only when that controller's core gives no part (section 3).

Everything else of record 0037 stands: the image, its header, its directory and its flags (section 3.2), the record numbers, the cursors, the epoch and the modes (section 3.3), the text ring and its protocol, the clear's meaning (questions 88 and 89), the counters' versioning (question 90), the ladder (question 91), the streams trace left out (question 93) and `RdcuLogRead` (question 94).

## 3. How the export reaches a controller (question 1177)

**The table's members.** `struct RdcuCore` (`rdcucore.h` 33-77) gains three members at its end:

```c
    /* The log's part (record 0060): LogEntries, the directory entries the
       part writes for one controller, 0 for a core with no part, when the
       two functions are RDCU_NULL. */
    RDCU_U32    LogEntries;
    RDCU_STATUS (*LogPart)(RDCU_CTL *ctl, RDCU_LOG_PART *part);
    RDCU_STATUS (*LogClear)(RDCU_CTL *ctl);
```

`RDCU_LOG_PART`, private to the front, the export and the cores (`rdcucore.h`), carries one controller's ask and answer: the mode; the host's index of the controller; the notes' cursor, when the ask has one for it (its epoch and its `Next`); the image, its `max`, the offset of the controller's first directory entry and the offset where its first section goes (4-aligned); and, out, the offset past its last section (padding included), the bytes its sections would need whole, and whether any was cut or left out for `max`. A part asked with no room (the header-only answer) writes nothing and answers what it needs. A table written before these members, with fewer initializers, has them 0 and `RDCU_NULL` (C89 zeroes the members an initializer leaves out), so a core that gives no part needs no change.

**The export's loop.** `RdcuLogExport` (`usblogx.c` 508-628) keeps its text section and its counts' section as built, and then, for each controller of the ask in the ask's order, reads its core by `RDCU_CTL_CORE` (`rdcucore.h` 99-100) and calls its `LogPart`. The directory's size is known before any copy: 2 entries (1 with no ring) and each named controller's `LogEntries`, 4 at most, so the step-1 limit of 130 entries and 6,240 bytes (record 0037, section 3.2, "Limits") stands. Then:

- a controller whose core has no part (`LogEntries` 0): the whole ask is answered `RDCU_E_NOT_SUPPLIED`, nothing written, as question 987 decided for every controller until now: a reader is not told that a controller has no sections when it may have some;
- one controller named twice, or two named with the same index, is `RDCU_E_PARAM` (a cursor names a section by its kind and index, record 0037, section 3.3);
- in mode 1 a cursor of kind `XHCI_NOTES` whose index names no controller of the ask with notes, or that names one twice, is `RDCU_E_PARAM`, as step 1 refuses a cursor that names no text section (`rdcuhost.h` 1570-1571);
- `NeededBytes` adds each part's need; `CUT_BY_MAX` in the header is set when any part says it cut.

**`RdcuLogClear`** with `RDCU_LOG_CLEAR_NOTES` calls each named controller's `LogClear`, one at a time; a controller whose core has a part but no notes (`LogClear` `RDCU_NULL`, `LogEntries` not 0) has nothing to clear and is passed over; one whose core has no part is answered `RDCU_E_NOT_SUPPLIED` with nothing cleared, before any is.

**Where the code is.** The loop is in the contract build alone (`RDCU_ON_CONTRACT`), as the front and `rdcuctl.c` are (`rdcuctl.c` 14-16, question 1121), since no core of the seam build gives out an `RDCU_CTL`; the seam build of `usblogx.c` keeps step 1's answer. Section 3.3's cursor cases become one function that the text ring and the xHCI part both call, with the word writer and the entry writer, in a pure unit of their own written here (a proposed name `src/common/usblogw.c`, with `usblogw.h`), which calls no service and holds no state: the cores' parts link it, and not `usblogx.c`, so that an image of the contract's cores that never calls `RdcuLogSetup` still need not link `usblogx.c`, as `rdcuhost.h` allows (1443-1446). A core's table naming its part links only that unit beside the core.

## 4. The shared layer's cores: the identity (questions 1178 and 1179)

A controller of the UHCI, OHCI or EHCI core is served one section, `CTL_IDENT`, by one function of `rdcuctl.c` that the three tables name (`LogEntries` 1, `LogClear` `RDCU_NULL`). Its lines are in the text ring, which names no controller (record 0037, section 3.1: "`UsbLog` names no controller"), and it has no note ring and no counter block of its own (`USB_HC`, `usbnt.h` 515-624).

**`CTL_IDENT`'s nine words**, version 1, for every core (record 0037, section 3.2, with this record's values):

| Word | Meaning |
|---|---|
| 0 | the core: 1 xHCI98's core (record 0037), 2 UHCI, 3 OHCI, 4 EHCI (WINUSB 1.4's cores) |
| 1 | the PCI location: `FFFFFFFFh`, "not known to the core" |
| 2 | vendor id (bits 0-15), device id (16-31) |
| 3 | revision (bits 0-7), class word (8-31), `RDCU_PCI_ID.Class` |
| 4 | started: 1 or 0 |
| 5 | failed: 1 or 0 |
| 6 | verbosity applied; `FFFFFFFFh` for a core with no ladder |
| 7 | verbosity read; `FFFFFFFFh` likewise |
| 8 | verbosity refused; `FFFFFFFFh` likewise |

- **The location.** No entry of the contract gives a core its controller's PCI location: `RDCU_PCI_ID` is vendor, device, class and revision (`rdcuhost.h` 419-424), and `RDCU_START` carries that identity and no location (508-532). So the word says "not known", and the entry's `Instance` (the host's index, record 0037, section 3.2) is what ties the controller to the host's own list, where the location is (a WDM door serves the one controller of its device). Question 1179's option (b) adds a location per controller to the ask instead.
- **Vendor, device, revision and class** come from the identity the create was given: `USB_HC` keeps the `RDCU_PCI_ID` whole in the contract build (a member appended, set by `UsbCtlNew`), and the xHCI core keeps it at its own create (section 9, step 2c).
- **Started and failed** for the shared layer's cores: `USB_HC.Running` and `USB_HC.Failed` (`usbnt.h` 530, 549); for the xHCI core: `XHCI_EXT_FLAG_STARTED` in the extension's `Flags` (`xhci.h` 3520), which the stop clears under the controller lock (`src/xhci/xhci_ctl.c` 898-900, through `XhciControllerUpdateFlags`, `xhci_cmd.c` 149-172), and `ControllerFailed` not 0 (`xhci.h` 5980). Not `StartEpoch`: it is taken before the controller's initialization can fail (`xhci_ctl.c` 1079-1084) and no stop clears it, so it says a start was tried, not that the controller runs.
- **The ladder's words** are `XHCI_LOG`'s `Verbosity`, `VerbosityRead` and `VerbosityRefused` for the xHCI core (`src/xhci/xhci_log.h` 334-456); a core with no ladder writes `FFFFFFFFh`, not 0, since 0 is a level of the ladder ("the channel answers 6; ring off", `xhci_log.h` 278).
- The entry's `Epoch` is the start epoch for the xHCI core and 0 for the others, which have none; `First`, `Next` and `Lost` are 0 and `Units` 9.
- Read under the controller's lock (`HsLock`, `RdcuSvcCtlLock` in the contract build, `src/include/usbhsvc.h` 272), one word at a time. That lock does not keep out every writer of `Running`: the shared layer calls a core's start and stop with it let go (`src/common/rdcuctl.c` 148-151 and 287-295), and the UHCI core's start sets `Running` there (`src/uhci/hcuhci.c` 461). So the identity of a controller whose start or stop is running may say either; a door keeps its exports out of its controller's start and stop (section 6), and then the words are those of the controller between them.

## 5. The xHCI core's part

In a file written here, `src/xhci/xhci_logx.c` with `xhci_logx.h`, on `PXHCI_CORE`: the part (`LogEntries` 4), the drain every drain of the notes goes through (record 0037, question 88 (a)) and the clear. Nothing of `xhci_log.c` or of the extension changes.

### 5.1 The drain state, and the epoch (question 1180)

A structure appended at the end of `XHCI_CORE`, outside the extension, as `MapGrant` and `MapGrantRaw` were (`xhci_core.h` 769-783; an insert of `scripts/arrival/hcd-ranges.json` each, 6420-6444): `Epoch`, the start epoch the rest belongs to; record 0037's `Drained`, `DrainEnd`, the last byte drained, `Untouched`, `DroppedSeen` and `DroppedSinceDrain` (its section 3.3); the clear's record number `ClearAt` with step 1's horizon flag (record 0037, section 9: a clear lies in a cursor's gap only while fewer than 2^31 records have been accepted since it); and `Clears`, never reset.

**Kept by the epoch.** Every start clears the whole extension, the note ring with it (`XhciCtlStartReset`, `src/xhci/xhci_ctl.c` 1005-1019), and then takes a new `StartEpoch`, never 0, under the controller lock (`XhciCommandInit`, `src/xhci/xhci_cmd.c` 463-512, the assignment at 504-510). So each look (below) first compares `StartEpoch` with `Epoch`; when they differ the per-start state is the previous start's, and is reset, keeping `Clears`: `Untouched` set, `Drained`, `DrainEnd`, the last byte, `DroppedSeen` and `DroppedSinceDrain` 0, no clear live, and `Epoch` set, before anything else is read. No hook in the start is needed, and a start that a look did not see between two others loses nothing, since the reset depends only on the epoch being another. Question 1180's option (b) resets it from the xHCI start instead.

### 5.2 Looks and drains

A look is made under the controller lock by every export, clear and drain of the controller (record 0037, section 3.3): the epoch's check; `Untouched` cleared when `BytesDropped` is not 0; `DroppedSinceDrain` set and `DroppedSeen` updated when `BytesDropped` differs from it.

`XhciLogxDrain(core, out, capacity)`, called with the controller lock held, is a look, then `XhciLogDrain` (`xhci_log.c` 284-318); only when it took a byte, `Drained` grows, `DrainEnd` becomes `Drained + BytesDropped`, the last byte is kept, `DroppedSinceDrain` is cleared, `DroppedSeen` set to `BytesDropped` and `Untouched` cleared. It answers what `XhciLogDrain` answered.

**Why the host's flush must go through it.** rdc-usb-windows's flush (`HcdLogFlush`, its `src/wdm/rdcu_hcd_log.c` 420-476) drains the ring in chunks of 256 bytes (`HCD_LOG_CHUNK`, 41), letting the controller lock go between chunks (457-467). An export between two chunks finds the front inside a record. Were that drain not seen, `Untouched` would still be set and `BytesDropped` might be 0, and record 0037's first rule would take the oldest held byte as a record's start: the tail of a record served as a whole one, unflagged. So the flush calls `XhciLogxDrain` in place of `XhciLogDrain` from the pin that brings this step (section 8), before its door can name the controller. rdcucm.sys's drain of its own ring (`src/wdm/cm/rdcu_cm_log.c` 327-334) is of the connection manager's state, not a controller of this core's, and is outside the export.

### 5.3 The notes' records

As record 0037, section 3.3, has them: `R` is `Appends`; `L` is the LF bytes held; whether the oldest held byte begins a record is told by its three rules, in its order, the byte before the oldest held at ring position `(Head - Used - 1)` modulo 16,384 (`XHCI_LOG_RING_BYTES`, `xhci_log.h` 176); a cut oldest record is skipped, flagged `CUT` and counted in `Lost` for a cursor at or below it. `Lost`, `CLEARED` (a cursor below `ClearAt` in this epoch), `RESTARTED` (a cursor of another epoch), `FUTURE` and `EMITTED` (`Log.DebugViewEnabled` set) by its sections 3.3 and 3.5. The three cases of a cursor are the function of `usblogw.c` (section 3).

### 5.4 One hold (question 1181)

The part takes the controller lock once (`XhciControllerLockAcquire`, `xhci_cmd.c` 132-146, which takes `RdcuSvcCtlLock`) and, in that hold: the look; the identity; the log state; the counters, word by word; then the notes, the selection made by a walk of the held bytes (at most 16,384, counting LFs and finding the start the mode or cursor asks) and the selected whole records copied from the ring straight into the caller's buffer. Then it lets the lock go. Its sections are written in that order, identity, log state, counters, notes, so that the small words sections are whole before the notes take what room is left; a words section that does not fit is left out whole and a notes section cut to whole records, by record 0037's section 3.2 ("When `max` is short"). What the hold promises is record 0037's (section 3.4, `RdcuLogExport`): notes and log state coherent, each counter word exact, the counters written under the lock coherent among themselves.

The hold reads at most twice the held bytes and the 366 counter words; the snapshot copies under the same lock already (`RdcuCtlSnapshot`, `rdcuhost.h` 1425-1432). Since the copy is made with the controller lock held, the caller's buffer must be memory the host may touch with that lock held: a WDM door's system buffer (`METHOD_BUFFERED`) is non-paged pool; on DOS every buffer is. Each door says so (section 8). Question 1181's option (c), the ring copied whole and selected after the hold, needs room for 16 KB in every answer and a second copy.

### 5.5 The ladder

As record 0037, section 3.7, question 91: at level 0 the identity alone, the three other entries flagged `OFF` with `Bytes` 0; at 1 the identity, the log state and the counters, the notes `OFF`; from 2 all four, the notes holding address records only at level 4, since the export serves only what the ring recorded (`xhci_log.h` 278-318).

### 5.6 What is served

| Section | Version | Units | Bytes at `29ccb07` |
|---|---|---|---|
| `CTL_IDENT` | 1 | 9 | 36 |
| `XHCI_LOG_STATE` | 1 | 41: `XHCI_LOG`'s 22 words from `Enabled` to `FlushFailures`, `ErrorRecords`' 64 bytes as 16 words, then `Drained`, `Clears`, and `ClearAt` (`FFFFFFFFh` with no clear live this start) | 164 |
| `XHCI_COUNTERS` | 1 | 366 | 1,464 |
| `XHCI_NOTES` | 1 | records served | at most 16,384 |

The log state's three words are appended under record 0037's section 3.6 rule ("growth is a count, not a version"), so its version stays 1. One xHCI controller is at most 192 bytes of directory and 18,048 of sections; record 0037's whole-answer bound (section 3.2, "Limits": the log state at most 64 words) stands.

**The clear** (`LogClear`): a look; the notes drained through `XhciLogxDrain` in a 64-byte chunk on the stack, discarded, until it answers 0, all in one hold; `ClearAt` set to `Appends`, the clear live, `Clears` counted. Counters are never cleared (question 89).

## 6. Contexts and locks

- `RdcuLogExport` and `RdcuLogClear` keep their contexts: work or deferred, no contract lock held (`rdcuhost.h` 1579-1581 and 1594). Each takes the lock of one named controller at a time, never two, and calls no service but the text ring's (`RdcuSvcAtomicXchg`, `RdcuSvcClockMs`, `RdcuSvcAtomicAdd` for a refused line's count) and each core's lock (`RdcuSvcCtlLock`, `RdcuSvcCtlUnlock`); `rdcuhost.h`'s text is restated so (section 7).
- The host names only controllers between their create and `RdcuCtlDestroy`, as for `RdcuCtlSnapshot`, and may name a stopped one (record 0037, section 3.4).
- **Not beside a start or a stop.** The shared layer's cores write `Running` in their start and stop with the controller lock let go (section 4), and the xHCI start's reset clears the extension with no lock held (`XhciCtlStartReset`, "Context: work; no contract lock held; the host's power gate held", `src/xhci/xhci_ctl.h` 92-101), so a hold of the controller lock does not keep it out, and an export beside it could copy a ring being cleared. So a door does not run an export or a clear of a controller while that controller's start or stop runs, for every core; how it keeps them apart (its power gate, or what it holds around its start) is the door's record's to say. The next export after the start is of the new epoch, its old cursors answered `RESTARTED`.
- `XhciLogxDrain` is called with the controller lock held, in any context in which the host may hold it; it calls no service.

## 7. The contract's change

A minor of the contract, the next when the code lands (0.11 at `29ccb07`, `rdcuhost.h` 85):

- `rdcuhost.h`: `RdcuLogExport`'s and `RdcuLogClear`'s text restated (section 3: which ask is `RDCU_E_NOT_SUPPLIED`, the duplicates refused, the services called; section 6: not called for a controller while its start or stop runs); the core kinds of `CTL_IDENT` and its "none" value as names; the sentence "At 0.9 no core gives an export part" replaced.
- `rdcucore.h`: the three members and `RDCU_LOG_PART` (no host includes it, `rdcucore.h` 6-8).
- `tests/compile`: the members' offsets and the new names, as `core_table.c` holds the table's form today.

## 8. Each host's door (question 1182)

Each host passes the image to its reader unchanged, and each reader parses it with one pure parser (record 0037, section 3.8). What follows is what this record asks of each host; each is designed and built by a record of that host's repository.

- **One function code for both WDM drivers.** rdc-usb-windows's two WDM controller drivers, `rdcuxhci.sys` (`src/wdm`) and `rdcuehci.sys` (`src/wdm/ehci`), answer the export on their controller device by one function code, `METHOD_BUFFERED`, `FILE_ANY_ACCESS`, so that its USB Tree sends one request to any controller of either. Proposed: `CTL_CODE(FILE_DEVICE_UNKNOWN, 0xA4C, METHOD_BUFFERED, FILE_ANY_ACCESS)`, `00222930h`, after `XHR_IOCTL`'s `0xA4B` (rdc-usb-windows `src/include/rdcu_qry.h` 200, 230); a search of that repository at `a073f54f` and of its `wt/` branches found `0xA4C` named nowhere. The input buffer, when given, is the mode and the cursors; a short output buffer is answered with the header and `NeededBytes` (record 0037, section 3.8); the system buffer is non-paged (section 5.4). `IOCTL_RDCU_QUERY` stays.
- **`rdcuxhci.sys`.** At the pin that brings step 2b: `HcdLogFlush` drains through `XhciLogxDrain` (section 5.2). After record 0050's pair 6 gives the xHCI core its table (step 2c): the door, its ask naming that device's controller. It links no shared layer (a search of `src/wdm`'s `sources` files and of `scripts` names `usbutil.c` only in `src/wdm/ehci/sources` 35), so its answers have no text ring (`NO_TEXT_RING`).
- **`rdcuehci.sys`** (with the UHCI and OHCI cores of its record 0052; on NT 3.1 to 4.0 and Windows 95 over rdc-winwdm). Its lines today go to `DbgPrint` and, in the qemu flavour, to port `E9h` (`src/wdm/ehci/rdcu_ehci_os.c` 824-839); it links `usbutil.c` (`sources` 35) and not `usblogx.c`. The text ring now, on its seam build: `RdcuLogSetup` with a non-paged array of its own (record 0037's 16 KB proposed), `UsbLogTap` set to `RdcuLogPut` before the first line, `usblogx.c` in its sources and the three services it calls defined, and the door on its controller device (rdc-usb-windows's record 0020, section 4.2, gains the row), answering the text ring alone. After its move to the contract (record 0056, step 9): the ask names that device's controller, which then has its identity section.
- **rdc-usb-dos.** As record 0037, section 3.8, has it, and as rdc-usb-dos's record 0007 already notes (its `docs/design/0007-programming-interface.md` 331): its 16 KB ring (`src/dos/rdcuapid.c` 50-60) becomes the memory it gives `RdcuLogSetup`, `RDCU_FN_LOG` (`0030h`, `src/include/rdcuapi.h` 81) is answered by `RdcuLogRead` in the form `RDCU_LOG_TEXT_OLDEST`, and the export is `0042h`, `RDCU_FN_LOGX`. Its build leaves `usblogx.c` out today (`scripts/build.ps1` 552-555). Every line the image writes is put once: `UsbLog`'s by the tap, its own by `RdcuLogPut`, so that a line `OsLogStr` sends is not put again character by character. The controllers' identities after its move to the contract (record 0056, step 10).
- **The retired hosts**, rdc-usb-windows's `src/nt` and `src/vxd`: none (section 1). rdc-usb-dos's Windows-mode drivers (`RDCUENH.386`, its roadmap question 143, and its Windows 95 driver) take the door record 0037's section 3.8 gives the VxD hosts, when that repository builds them.
- **The readers.** rdc-usb-windows's USB Tree (`src/tree`) sends the WDM code to every controller of either driver; record 0020's sentence that the Tree sends its own requests only to a controller whose service is `rdcuxhci` (its section 4.2) changes with it. rdc-usb-dos's `/L` keeps `RDCU_FN_LOG`; its Tree and the DOS tool read `0042h` with the parser.

## 9. The steps

Each step a commit pair (code and tests, then the record's and the roadmap's lines), with its host tests and altered copies.

- **Step 2a** (no wait): `rdcucore.h`'s members and `RDCU_LOG_PART`; the export's loop and the clear's in `usblogx.c`'s contract build; the cursor function, the word writer and the entry writer moved from `usblogx.c` into the pure unit `usblogw.c`, which `usblogx.c` and the parts call; `USB_HC`'s identity kept by `UsbCtlNew` and the identity part in `rdcuctl.c`; the three tables' members; `rdcuhost.h`'s minor. The seam build's objects unchanged (`scripts/objcompare.py`, as record 0056's steps compare them) for every unit but `usblogx.c`, which the helpers leave, and `usblogw.c`, which is new: the comparison is run with those two left out of it (by an option the step adds to the script if it has none), since it compares unit by unit and takes an added unit as a difference (`objcompare.py` 15-16). Step 1's cases of `test_logx.c` pass unchanged in both builds, and an image of the seam's export, `usblogx.c` with `usblogw.c`, links.
- **Step 2b** (no wait): `src/xhci/xhci_logx.c` and `xhci_logx.h`, entries of `scripts/arrival/src-xhci98.json` as files written here (as `xhci_pages.c`'s, 43-48); the drain state appended to `XHCI_CORE` by an insert of `hcd-ranges.json`; the part, the drain and the clear on `PXHCI_CORE`. Reachable from the host's flush, not yet from `RdcuLogExport`.
- **Step 2c** (with record 0050's pair 6): `RdcuCoreXhci`'s members, from `RDCU_CTL` to `PXHCI_CORE` through the head first in `XHCI_CORE`; the identity kept at its create.

### Steps 2a and 2b as built

On branch `wt/logx2`, as sections 3 to 7 have them, at contract 0.15 (the minors 0.12 to 0.14 being other branches'), with these choices and differences:

- **Step 2a.** `rdcucore.h`'s three members and `RDCU_LOG_PART` as section 3 has them, the part's `Image` `RDCU_NULL` for the ask with no room. `usblogx.c`'s contract build checks the ask's controllers and cursors (question 1243), counts each named controller's `LogEntries` into the directory, serves the text and the counts as step 1 did, then calls each part in the ask's order from where the counts ended; `NeededBytes` adds each part's `Needed`, `CUT_BY_MAX` each part's `Cut`. The clear refuses before clearing anything and clears the text before the notes (question 1244). The seam build keeps step 1's answers. The word writer, the entry writer and the cursor's cases are in `src/common/usblogw.c` with `usblogw.h`. `USB_HC.Id` is appended in the contract build, set by `UsbCtlNew`; `UsbCtlLogPart` in `rdcuctl.c` writes the identity, `Running` and `Failed` each read under the controller lock; the three tables name it with `LogEntries` 1 and no `LogClear` (three regions of `scripts/arrival-usbnt/permitted-src.json`, two edits of `ranges.json`'s inserts into `usbnt.h`, the manifest's hashes refreshed). `scripts/objcompare.py` gains `--leave-out` for the two units of section 9; the comparison itself is the batch's whole build's. The link check of section 10 is made by the host suites of the three cores and of `src/common`'s contract build, which link `rdcuctl.c` with `usblogw.c` and not `usblogx.c`; `tests/compile/core_table.c` holds the members' place and the new names.
- **Step 2b.** `src/xhci/xhci_logx.c` and `xhci_logx.h`, `written_new` entries of `scripts/arrival/src-xhci98.json`; `XHCI_CORE.Logx` appended by an insert of `hcd-ranges.json`. The drain state has a word more than section 5.1 lists, `Valid`, so that the zeroed state of a core never started is reset by its first look as another epoch's is. `XhciLogxPart` takes the controller's identity from its caller (question 1242), since `XHCI_CORE` keeps none. A notes section at a level below 2 and the log state and counters below 1 are entries flagged `OFF`, `Offset` and `Bytes` 0. Nothing calls the part or the clear yet; rdc-usb-windows's flush takes `XhciLogxDrain` when its pin moves (section 8).
- **For step 2c** (observed when steps 2a and 2b were built): record 0061's adapter gives an xHCI controller its handle in an object of its own, `XHCI_ADAPT_CTL` (`src/xhci/xhci_adapt.h` 43-49: the head first, the core's state, the identity kept at the create), not in `XHCI_CORE`; `RdcuCoreXhci`'s members would then reach `PXHCI_CORE` and the identity through that object. Decided at step 2c (question 1372, below).

Read on the build host alone (`docs/testing/log-sections.md`): host-only, not visible in a guest, since no host calls the export with a controller yet.

### Step 2c as built

On branch `wt/x60s2c`, after record 0065 (contract 0.18) and record 0061's step 5 had merged. The contract does not change: `rdcuhost.h` and `rdcucore.h` already carry the members and the part's form (step 2a), so no minor is taken.

- **The table.** `RdcuCoreXhci` (`src/xhci/xhci_adapt.c`) names `LogEntries` 4 (`XHCI_LOGX_ENTRIES`), `LogPart` and `LogClear`, two functions of the adapter over `XhciLogxPart` and `XhciLogxClear` (`src/xhci/xhci_logx.c`, step 2b), in place of the 0 and `RDCU_NULL` it carried.
- **The handle** (question 1372). Record 0050's pair 6 was to put the head first in `XHCI_CORE` (section 9); record 0061's adapter gives the handle in its own controller object instead, `XHCI_ADAPT_CTL`, whose first member is the head, `Core` the core's state and `Id` the `RDCU_PCI_ID` its create was given. The two functions take `Core` and `Id` from that object, so the identity kept at the create (section 4) is the adapter's one copy (question 1242's (a)), and `XHCI_CORE`'s layout does not change.
- **Context.** Each function has the context of the entry it serves, `RdcuLogExport`'s or `RdcuLogClear`'s, and takes no lock of its own: `XhciLogxPart` and `XhciLogxClear` take the controller lock once each (section 5.4). Section 6's rule, no export beside the controller's start or stop, is the host's, as before.
- **What links it.** `scripts/build-usb.ps1`'s third link (the xHCI core on the contract) already takes every object of `src/xhci`, `xhci_logx.c` among them, and `usblogw.c`; it is unchanged. The adapter's suite links `xhci_logx.c`, xHCI98's `xhci_log.c` and the export's contract build (`usblogx.c` with `usblogw.c`), and `tests/host/xadapt_life.c` no longer stubs `XhciLogApplySwitches`, which `xhci_log.c` defines.
- **Tests** (section 10, "Step 2c"). `tests/host/test_xhci_adapt.c`'s case of the log: a controller made by its create through the front and named in `RdcuLogExport`: the table's members; at the ladder's level 0 the identity alone, kind 1, no location, the vendor, device, revision and class of the create, not started, the other three entries `OFF`; at the ring's level three notes served from the core's own ring with their cursor's `Next`, and the counters; the header-only answer telling the whole answer's size; `RdcuLogClear` of the notes through the table, the core's drain state cleared and counted, `Clears` and `ClearAt` in the log state; and a controller started by its start (`RdcuCtlStart` over the lifecycle's fakes): started 1, failed 1 when the extension says so, started 0 after its stop. Altered copies of `xhci_adapt.c`, each failing the suite, in `docs/testing/log-sections.md`.

Host-only, not visible in a guest: no host of the contract calls `RdcuLogExport` with an xHCI controller yet (rdc-usb-windows's door, section 8).

## 10. How it is tested

On the build host, against the fake host, C89, with the four toolchains' compile checks (`tests/compile`):

- **Step 2a**, in `tests/host/test_logx.c` with model cores (as `tests/host/test_front.c` makes them) and in `tests/host/test_ctlcommon.c`: an image with the text ring and one, two and 32 controllers of model cores of one and four entries, byte for byte against golden images; every `max` from 64 to the whole, `HEADER_ONLY`, `CUT_BY_MAX` in a controller's sections, `NeededBytes` exact; a core with no part answering `RDCU_E_NOT_SUPPLIED` with nothing written; a controller named twice, two with one index, a notes cursor naming no controller with notes, all `RDCU_E_PARAM`; the clear passing over a core with no notes and refusing one with no part before clearing any; the identity of a UHCI, an OHCI and an EHCI controller made by `UsbCtlNew`, before a start, running, after a failed start, after a stop and failed; the fake host recording that no two controller locks are held at once and that each part is called in one hold; step 1's cases of `test_logx.c` passing unchanged with the helpers moved to `usblogw.c`; and a link check: an image of the three contract cores, the front and `usblogw.c`, without `usblogx.c`, links (in `tests/compile`, beside `core_table.c`).
- **Step 2b**, in a new `tests/host/test_xhci_logx.c`, driving `XhciLogAppend` and `XhciLogxDrain`: record 0037's section 7 cases for the notes, all of them (the ring filled to 16,382 bytes, one drained, three appended; drains on and off a record's end; `Untouched` cleared by a drain and by a drop; the drain that takes nothing; `DroppedSinceDrain` and the lap; the front back at 0 after 2^32 bytes drained), and: a flush in 256-byte chunks with an export between two chunks, the oldest record taken as cut; a start between two looks (the epoch changed, the state reset, `RESTARTED` for an old cursor); the ladder at each level; the counters word for word at 326 and 366 words read by tables of both sizes; the log state's 41 words; a clear between two exports (`CLEARED`, `Lost` exact, `Clears` counted); a clear, a start, then an export (`Clears` kept, no clear live); the identity's started word after a failed start and after a stop (0, though `StartEpoch` is not); every record read once across many appends, drains and exports walked by cursors, against a model that counts every record.
- **Altered copies**, each to be caught: the epoch's check left out; `Untouched` not cleared by a drop; `DroppedSinceDrain` not set by a look; a drain's state moved when it took nothing; the byte before the oldest read at `Head - Used`; the notes before the words sections; a part's `Needed` left out of `NeededBytes`; the shared identity's ladder words written 0; the xHCI started word read from `StartEpoch`; `Clears` reset with the epoch; the loop holding two controllers' locks.
- **Step 2c**: an image of a model host with an xHCI controller made by its create, through the front (built: section 9, "Step 2c as built").

Each host's door is tested in its repository, and its readings recorded in its `docs/testing/` (record 0037, section 7): the parser with the golden images above; that its door keeps an export out of its controller's start and stop (section 6); on the emulators, an export read on each host and compared with that host's own sink for the same run, each reading called an emulator's reading, and single where it is single. None is run for this record.

## 11. What WINUSB 1.4-pre has

Its NT host keeps the same 32 KB byte ring as the arrived NT host (`src/nt/src/ntos.c` 987-1016, SHA-256 `0a1d86b88564e52ea0982d616292ea9a25d8cf0f9835605b3487f0cddd2db714`; `OsLogRead` declared in `src/nt/src/usbos.h` 115, SHA-256 `66adbff25fb1ecfd0a20ebf89b8092a060cfd4476ffd03b21d5010be9c6fe70c`), read by a control request in `src/nt/src/ntinput.c` 1402; a search of its `src` for `OsLogRead` and `LOG_RING` finds these and nothing else; its other files were not read for a log. What was read keeps the host's text alone, with no section per controller and no export, so nothing in it bears on this step, and nothing is taken.

## 12. What stays

- `xhci_log.c`, `XHCI_LOG`, the extension's layout and the snapshot's schema; `RdcuCtlSnapshot`; the counter block's layout (record 0037, section 5).
- The image's version 1, its header, its directory entry and every flag value of step 1; the text ring and its protocol; `RdcuLogSetup`, `RdcuLogPut`, `RdcuLogRead` and the ask's form (`RDCU_LOG_ASK_VERSION` 1).
- `IOCTL_RDCU_QUERY` and `RDCU_FN_LOG` as their readers take them.

## 13. Questions for the maintainers

Questions 1242 to 1244, at the end of this section, were raised and decided as steps 2a and 2b were built, each by its recommended option, (a), under the maintainers' standing instruction, not by the maintainers' own choice; an independent review of the branch checks them. Question 1372, after them, was raised and decided the same way as step 2c was built. They are this repository's roadmap questions 1177 to 1182, each decided under the maintainers' standing instruction by its recommended option, (a), not by the maintainers' own choice ("Decided"); [an independent review] agreeing with each, 1180 as revised. The words in brackets stand in for a name in the instruction as given.

**Question 1177: how the export reaches a controller's part.**
- (a) Three members appended to the core's table, `LogEntries`, `LogPart` and `LogClear`, 0 and `RDCU_NULL` for a core with no part, read by `usblogx.c`'s contract build through the controller's head (recommended: the front's own path to a core, one load, no change to any core's state or to the head; a table that leaves them out has no part with no edit).
- (b) A pointer to the part in each core's state, beside the head (the head grows in every core's state and in the front's).
- (c) `usblogx.c` calls the xHCI core's part by name (`src/common` naming a controller's core; every image that links the export links the xHCI core).

**Question 1178: what a controller of the UHCI, OHCI and EHCI cores serves.**
- (a) Its identity alone, one section, made by one function of `rdcuctl.c`; its lines are in the text ring; a core with no part still answered `RDCU_E_NOT_SUPPLIED` (recommended: a reader of a host with those cores sees each controller, its ids and whether it runs or failed beside the text, and question 987's reason still holds for a core that will have a part).
- (b) No section, as record 0037's section 3.2 wrote (a reader cannot tell a controller named from one left out).
- (c) `RDCU_E_NOT_SUPPLIED` kept for them (no host of those cores could ask its controllers at all).

**Question 1179: the identity's words.**
- (a) The core kinds 1 to 4; the location word `FFFFFFFFh`, the core not being told it, the entry's index the tie to the host's list; vendor, device, revision and class from the `RDCU_PCI_ID` each core keeps at its create; the ladder's three words `FFFFFFFFh` for a core with no ladder (recommended: no new field of the ask, and no word that claims what the core does not know).
- (b) The ask carries a location per controller (`RDCU_LOG_ASK` grows, a version 2 of the ask, every door filling it).
- (c) The location word dropped (a word changes place: `CTL_IDENT` version 2).

**Question 1180: where the notes' drain state lives, and when it resets.**
- (a) A structure appended at the end of `XHCI_CORE`, outside the extension (an insert of `hcd-ranges.json`), reset, `Clears` kept, by the first look that finds `StartEpoch` changed; `Drained`, `Clears` and `ClearAt` served as three words appended to `XHCI_LOG_STATE` (recommended: the extension, which every start clears, and the snapshot's offsets do not move; no hook in the start; a reader sees the export's own losses).
- (b) The same structure, reset by a call in the xHCI start under the controller lock; nothing served (one more call in the start path, and the clears unseen).
- (c) In the extension (its layout and the snapshot's offset tables move, which question 88 (a) avoided).

**Question 1181: one controller's hold, and its sections' order.**
- (a) One hold of the controller lock for the look, the identity, the log state, the counters and the notes, in that order, the notes selected by a walk of the held bytes and copied straight into the caller's buffer, which each door gives in memory it may touch with that lock held (recommended: the coherence record 0037 promises; the small sections whole before the notes are cut; no memory of the export's own).
- (b) The same hold, the notes first (a short buffer then leaves out the counters before it cuts the notes).
- (c) The ring copied whole in the hold and selected after it (16 KB of room in every answer, and a second copy).

**Question 1182: each host's door.**
- (a) One function code for both WDM drivers' controller devices, proposed `0xA4C`; `rdcuehci.sys`'s text ring and door now, its controllers after its move (record 0056, step 9); `rdcuxhci.sys`'s flush through `XhciLogxDrain` at step 2b's pin and its door after record 0050's pair 6; rdc-usb-dos's `0042h` as record 0037 has it, its controllers after its move (step 10); none for the retired NT and Windows 95 hosts (recommended: one request for the Tree to send, each door as soon as its host can serve it, no door for a host that is retired).
- (b) A code of each driver's own (the Tree sends two requests by the service it finds).
- (c) Every door after every host is on the contract (the text ring of `rdcuehci.sys` and rdc-usb-dos waits for nothing it needs).

**Question 1242: the xHCI part's identity before step 2c** (decided at step 2b).
- (a) Given by the part's caller, an argument of `XhciLogxPart`, words 2 and 3 `FFFFFFFFh` when it gives none (recommended: `XHCI_CORE` keeps no identity, and record 0061's adapter keeps it at its create, so the identity stays in one place).
- (b) An `RDCU_PCI_ID` appended to `XHCI_CORE` now, set by the adapter's create (a second copy, and an insert of `hcd-ranges.json` more).
- (c) Words 2 and 3 `FFFFFFFFh` until step 2c (a reader sees no ids for an xHCI controller).

**Question 1243: the ask's refusals with controllers** (decided at step 2a).
- (a) A count of controllers above 0 with `Ctls` or `Instances` `RDCU_NULL`, or a controller `RDCU_NULL`, `RDCU_E_PARAM`; at most one cursor more than the controllers; every `RDCU_E_PARAM` before `RDCU_E_NOT_SUPPLIED`; cursors in modes 0 and 2 passed over, as at step 1 (recommended: an index is what a cursor names a controller's notes by, so it is required; a malformed ask is told as one whatever its cores).
- (b) `Instances` optional, a controller's place in the ask its index (a reader's index changes when its ask does).
- (c) `RDCU_E_NOT_SUPPLIED` checked first (a malformed ask answered as unsupported).

**Question 1244: the clear's order** (decided at step 2a).
- (a) Every refusal before anything is cleared; then the text ring, a ring held through the tries answered `RDCU_E_BUSY` with no notes cleared; then each controller's notes in the ask's order (recommended: a busy answer clears nothing, so the caller asks again for the same).
- (b) The notes first, then the text (a busy ring leaves the notes cleared and the text not).
- (c) The notes cleared whatever the ring answers (a busy answer that still cleared something).

**Question 1372: how the xHCI table reaches the core and the identity** (decided at step 2c).
- (a) Through the adapter's controller object, `XHCI_ADAPT_CTL`, whose head is the `RDCU_CTL`: its `Core` and its `Id` (recommended: record 0061 gives the handle in that object and keeps the identity there once; `XHCI_CORE`'s layout and `hcd-ranges.json` do not change).
- (b) The head and an `RDCU_PCI_ID` moved into `XHCI_CORE`, as record 0050's pair 6 was to place the head (a second copy of the identity, an insert of `hcd-ranges.json`, and the adapter's handle changed).
- (c) Step 2c left until pair 6 puts the head in `XHCI_CORE` (no host can name an xHCI controller in an ask meanwhile).
