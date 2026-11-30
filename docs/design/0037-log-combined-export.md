# 0037: the log's combined export (roadmap task 2.11)

Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). Its direction is decided (question 19; maintainers: "Both, one export (Recommended)"). Questions 86 to 94 decided under the maintainers' standing instruction, each by its recommended option with [an independent review] agreeing, not by the maintainers' own choice ("Decided" below). Step 1, the text ring and the export's embedding sections, is built (section 9; questions 985 to 988); the controllers' part waits for the xHCI engine's move (record 0034, and the record its step 6 names) to land; section 4 says what it depends on. Step 2, the controllers' sections and each host's door, is designed in record 0060, which changes sections 3.2, 3.4 and 3.8 and question 987 where its section 2 says.

## Decided

Under the maintainers' standing instruction (maintainers: "If agent raises a question or you need to make a decision, you may take the recommended option and consult [an independent review] with it."): for questions 86 to 94 the recommended option, (a), was taken, and [an independent review] agreed with each, subject to fixes this record now carries (the text ring's read protocol with 64-bit positions, the mode from the oldest held, the cursor's cases and horizon, the empty and busy answers, the limits and padding, the counters sampled word-exact only, the DOS function's code, the NT host's retention change stated, and for question 88 the cut record's counting, the `Untouched` flag, the overwrite seen since the last drain that took a byte, and the two laps between looks stated as the only cases left). The words in brackets stand in for a name in the instruction as given.

- Question 86, where WINUSB 1.4's lines are kept: (a) one ring per embedding in `src/common`, in memory the host gives once.
- Question 87, the export's form: (a) one self-describing image with a directory of sections.
- Question 88, the cursor of xHCI98's notes: (a) record numbers derived without changing `XHCI_LOG`, by section 3.3's rules, every drain through one function of the export's part.
- Question 89, what a clear clears: (a) the text logs only, each clear counted; the counters never.
- Question 90, the counters' versioning: (a) growth carried by the word count, the version moving only when a word changes meaning or place, names the reader's.
- Question 91, the verbosity ladder: (a) as xHCI98's read channel.
- Question 92, each host's door: (a) as section 3.8, the DOS function at `0042h`.
- Question 92, asked whether to approve the DOS export function name `RDCU_FN_LOGX` as it stands, the maintainers answered (maintainers: "Approved as it stands.").
- Question 93, the streams trace: (a) not in version 1, its kind reserved.
- Question 94, `RdcuLogRead`: (a) kept with two forms, DOS's oldest whole lines kept exactly and NT's newest bytes with its retention change stated.


## 1. What it is

The maintainers decided the log's shape: "keep both styles as they came (USBNT's formatter's printf lines for UHCI/OHCI/EHCI and common; xHCI98's ring for xHCI, 16 KB per controller of text notes with error budgets, loss counts and a counter block), and have each host offer one export holding both logs plus the counters" (question 19; roadmap "Decided", "The log"). Task 2.11 adds that what the core gives a host to read the ring and the counters is a change of the contract, with its record. This is that record.

It designs:

- what the core keeps of each log, and where (section 3.1);
- one export, a byte image a host hands to a reader unchanged: its header, its sections, their versions and sizes (section 3.2);
- the records of each text log, the cursor a reader continues from, and what a reader is told it lost (section 3.3);
- the entries of the contract: set up, put, export (as a snapshot or from a cursor) and clear, with their contexts and locks (section 3.4);
- the bounded memory, and what happens when a log overflows (section 3.5);
- how the counter block's layout is versioned so that a reader does not break when it grows (section 3.6);
- how xHCI98's verbosity ladder applies to the export (section 3.7);
- how each host (the Windows WDM driver, the NT driver, the VxD hosts, the DOS driver) offers it (section 3.8);
- the tests (section 7).

It does not change either log's producers or their formats: WINUSB 1.4's lines are formatted by `UsbLog` as they are, xHCI98's notes by `XhciLogAppend` as they are. It does not change the snapshot (`RdcuCtlSnapshot`, schema 6, G16, "Both stay"), which stays the maintainers' raw image for decoding by offset; the export is the log and the counters, for a reader and a fault report. It designs no shared transport (question 19: "a shared transport can be designed later").

## 2. What exists

Read in this repository at `9b5f06c` unless another commit is named; rdc-usb-windows at `61d10c0`; rdc-usb-dos at `e6924f0`; branch `wt/move-6` of this repository at `c2a6bc6`, read only.

### 2.1 WINUSB 1.4's formatter

- `UsbLog(Level, Fmt, ...)` (`src/common/usbutil.c` 220-234) formats one line into a 256-byte local buffer, prefixed `usbnt: `, by `UsbVFormat` (84 onwards), and hands it to the host's `OsLogStr` (`src/include/usbos.h` 125). A line above the level (default `LOG_INFO`; `LOG_ERR` 1 to `LOG_TRACE` 4, `src/include/usbnt.h` 26-32) is not formatted at all (`UsbDebugLevel`, `usbutil.c` 7). `UsbHexDump` (236-256) calls `OsLogStr` once per 16-byte row. These two are the only calls of `OsLogStr` under `src/` (search).
- The callers: `src/common` (`usbclass.c`, `usbdisc.c`, `usbenum.c`, `usbhub.c`, `usbsched.c`), the UHCI, OHCI and EHCI cores and the interim xHCI core (search). The hosts call `UsbLog` for their own lines too (rdc-usb-windows `src/nt/ntos.c`, the clock's line before 985; `src/vxd/rdcuos.c` 340).
- No ring in the core. The ring is the host's: the NT host keeps the last 32 KB (`LOG_RING`, `src/nt/ntos.c` 985) and reads it back with `OsLogRead` (992-1008), the newest `Max` bytes, which may begin inside a line (998-1004), for `IOCTL_USBNT_GET_LOG` (`src/nt/usbntioc.h` 19; `src/nt/ntctl.c` 326-327), which `rdculog.exe` reads (`src/nt/rdculog/rdculog.c` 101). The VxD host writes port `E9h` and keeps nothing (`src/vxd/rdcuos.c` 377-380). The DOS host writes `E9h` or COM1 and keeps nothing yet (rdc-usb-dos record 0012, section 7). Record 0008 reversed the contract's `log_read` for the interim seam: the host keeps the text (its row U11).
- Its lines end in LF; each `OsLogStr` call is one whole line.

### 2.2 xHCI98's note ring

- `XHCI_LOG` (`candidate/xhci98/xhci_log.h` 334-456), one per controller, inside `XHCI_EXTENSION` (`xhci.h` 8587): a 16,384-byte ring (`XHCI_LOG_RING_BYTES`, 176; a power of two so the wrap is a mask), its accounting (`Head`, `Used`, `Appends`, `Truncated`, `BytesDropped`, `Suppressed`), its flush counts, the verbosity ladder's fields (`Verbosity`, `VerbosityRead`, `VerbosityRefused`), the switch reads, and the error budget (`ErrorRecords`, 64 bytes; four records per completion code, `XHCI_LOG_ERROR_BUDGET` 331).
- A record is a label of at most 96 bytes, optionally `=` and eight hex digits, then CR LF, formatted when it is appended (`XhciLogAppend`, `xhci_log.c` 133-198); `Appends` goes up once per record written, after its CR LF (197). A full ring overwrites its oldest byte and counts it in `BytesDropped` (`xhciLogPut`, 113-130), so the oldest record held may be the tail of one.
- `XhciLogDrain` (`xhci_log.c` 284-318; `xhci_log.h` 538) takes the oldest bytes out, FIFO; the Windows host's flush drains the ring to `DbgPrint` when `RdcUsbLogDebugView` is set.
- Recording is gated by the ladder: level 0 shuts the read channel, 1 serves the counters with the ring off, 2 (the default, 318) records, 3 adds the PORTSC array, 4 address records (`xhci_log.h` 224-318). `XhciLogAppend` takes no lock; its callers' discipline is the controller lock (`xhci_log.h` 467-468; the note forms, `XhciLogNote` and `XhciLogNoteLocked`, `xhci_hw.h` 1380-1399).

### 2.3 xHCI98's counter block

- `XHCIHC_COUNTERS` (`candidate/xhci98/xhci_counters.h`), 32-bit words only, so the x86 and amd64 layouts are the same; 326 words on dev (asserted, 620), 366 on `wt/move-6` (its record 0034, section 4.7, appends eight timers' lateness; asserted, 626). Held in the core's state (`xhci_core.h` 550), zeroed at every start. Words are appended, never moved: each group's comment says "appended, so every earlier offset stands".
- Its writers (the header's opening comment): the controller thread plainly, the event deferred routine under the controller lock, a dispatch routine by interlocked operations. A copy under the controller lock is word-exact and not coherent across words written plainly.
- How it is published today: the snapshot's HCD region (`XHCI_SNAPSHOT_REGION_HCD`, `xhci.h` 8982) carries its own version (`XHCI_SNAPSHOT_HCD_VERSION` 1, 9047) and sizes, the counters' word count and offset (`XHCI_SNAPSHOT_HCD_COUNTERS`, `_AT`, 9055-9056); "appending a word to the record or a counter to the block changes the sizes and not the version, and a reader walks by the sizes; the version moves only when a word changes meaning or place" (the region's comment). The maintainers kept its layout ("In the core, layout kept", record 0006, "F, the counter block").

### 2.4 xHCI98's streams trace

A second ring, not the log: 256 entries of four words (`Trace`, `TraceHead`, `xhci_core.h` 623-624), served by the snapshot's trace region (`XHCI_SNAPSHOT_REGION_TRACE`, `xhci.h` 9002). Question 93 asks whether the export carries it.

### 2.5 The contract today

`src/include/rdcuhost.h`: `RdcuSvcLogLine(text)` (817), a host's bounded enqueue for a finished line, any context; `RdcuCtlSnapshot` (1001), the snapshot; `RdcuLogRead(buffer, max)` (1006), "the newest log text for a diagnostic tool", work or deferred, defined by no core yet. Record 0006 says "The formatter, the ring and the read-back for a diagnostic tool are common code (record 0005, sections 4 and 7), with `log_read` among the entry points" ("Log").

### 2.6 How the hosts' readers take a log

- **rdc-usb-windows, the WDM driver and the USB Tree.** The driver answers `IOCTL_RDCU_QUERY` (`src/include/rdcu_qry.h`, `XHQ_IOCTL` 39; version 3, 41): a header at fixed offsets, then the counter block as little-endian words (0 below level 1), the note ring's text oldest first (0 below level 2), PCI configuration, the storage transport records and the ports; flags for recording, a refused level, a drained ring, a cut first record, addresses (`XHQ_F_*`, to 136); a buffer too small answers the header with the size needed. Each version grows the header with the earlier one's words first, and a reader of version 3 takes 1 and 2. rdcucm.sys's log answer (`CM_QL_*`, `src/include/rdcu_cm_query.h` 206-265) has the same framing. The Tree's pure half reads both and the snapshot's windows (`src/tree/rdcu_tr_log.h`; the counter block by its names, `tr_hc_name`, 143, a table generated from `xhci_counters.h`; unknown shapes said, `tr_hcd_counters_text`, 140).
- **The NT driver**: `IOCTL_USBNT_GET_LOG`, the raw text (above); `rdculog.exe` prints it.
- **The VxD hosts**: no copy kept; a reader has nothing to read.
- **rdc-usb-dos**: `RDCU_FN_LOG` (`0030h`, its record 0007), "the log's text kept by the driver", read by the DOS tool's `/L` and the USB Tree. Its question 191, decided under the maintainers' standing instruction by its recommended option (a): "A ring of the host's in the image, 16 KB of extended memory, every character `plat_putc` sends copied into it, the oldest whole lines given up, the shell's lines at loading not in it"; `RDCU_FN_LOG` answers from the oldest whole line, at most `buflen` bytes (its record 0012, section 7). Its option (b) was "rdc-usb-core's bounded log when that repository has one".

## 3. The design

### 3.1 What the core keeps, and where

- **The text log** (question 86): one ring per embedding, in `src/common`, of every line WINUSB 1.4's formatter produces and of the lines a host adds through `RdcuLogPut`. Its memory is the host's, given once by `RdcuLogSetup` (a power of two from 4 KB to 64 KB): the NT host's 32 KB array, the DOS host's 16 KB of extended memory (rdc-usb-dos's question 191), the VxD hosts' choice. A host that gives none has no text section in its export and loses nothing it has now. The ring is fed at the two `OsLogStr` calls of `usbutil.c` (a region of each, with this record), before the line goes to the host's sink, so the sinks (`E9h`, COM1, `DbgPrint`) are unchanged. One embedding has one text ring because `UsbLog` names no controller.
- **xHCI98's note ring and counters**: where they are, per controller, in the core's state; the export reads them, and changes neither `xhci_log.c` nor the extension's layout (question 88).
- **The export's own counts**: lines the text ring refused (too long, contended, before set-up), records lost to a wrap, clears; one small section.

### 3.2 The export's format

One byte image. Every number is a little-endian 32-bit unsigned word at a 4-aligned offset; text is ASCII bytes. A reader takes bytes, never a structure overlay. Its rules are those the HCD region and `IOCTL_RDCU_QUERY` already keep: sizes travel with the data, words are appended, a reader walks by the sizes it is given, and a version moves only when a word changes meaning or place (question 87).

**The header**, 16 words (64 bytes):

| Word | Name | Meaning |
|---|---|---|
| 0 | Magic | `52 44 4C 58`, "RDLX" |
| 1 | Version | 1 |
| 2 | HeaderBytes | 64; a later version appends words, a reader skips what it does not know |
| 3 | TotalBytes | the bytes of this answer |
| 4 | Flags | `HEADER_ONLY` (the buffer could not hold the directory: `Entries` and `NeededBytes` say what a whole answer needs, no entry follows), `NO_TEXT_RING` (no `RdcuLogSetup`), `CUT_BY_MAX` (some section was shortened or left out for `max`) |
| 5 | EntryBytes | one directory entry, 48 |
| 6 | Entries | directory entries |
| 7 | EntriesAt | offset of the first entry |
| 8 | Contract | `RDCU_CONTRACT_VERSION` the core was built with |
| 9 | Core | the core's version (`RdcuCoreVersion`) |
| 10 | ClockMs | `RdcuSvcClockMs` when composed |
| 11 | NeededBytes | the bytes a whole answer would need now |
| 12 | Mode | the mode asked: 0 the newest, 1 from cursors, 2 from the oldest held |
| 13-15 | | 0 |

**The directory**: one entry of 12 words per section, in this order: the text ring, the export's counts, then for each controller the host named, its sections.

| Word | Name | Meaning |
|---|---|---|
| 0 | Kind | below |
| 1 | Instance | 0 for the embedding's sections; for a controller's, the index the host gave it |
| 2 | Version | the section's own layout version |
| 3 | Flags | `CUT` (the oldest held bytes were the tail of a record and were skipped), `CUT_BY_MAX`, `OFF` (served nothing at this verbosity), `BUSY` (the text ring stayed busy; nothing copied), `EMITTED` (the host's sink drains this ring as it fills), `RESTARTED` (the cursor's epoch is not this one), `CLEARED` (a clear lies in the gap), `FUTURE` (the cursor was ahead of the log: served from the oldest held) |
| 4 | Offset | the section's bytes, from the image's start, 4-aligned |
| 5 | Bytes | their count |
| 6 | Epoch | for a controller's sections, its start epoch (`StartEpoch`, `xhci.h` 6090); 0 for the text ring |
| 7 | First | the record number of the first record served |
| 8 | Next | one past the last record served: the cursor to give back |
| 9 | Lost | records between the cursor asked and `First` that are gone (overwritten, drained or cleared) |
| 10 | Units | records served (text), or words served (words sections) |
| 11 | | 0 |

**The kinds:**

| Kind | Name | Holds | Version 1 |
|---|---|---|---|
| 1 | TEXT | the embedding's text ring: whole lines, LF-ended, oldest first | as served |
| 2 | EXPORT_COUNTS | words: ring bytes, records written (its record number), refused too long, refused contended, refused before set-up, lost to wraps, clears | 7 words |
| 3 | CTL_IDENT | words: the core kind (1 xHCI98's core), PCI bus, device and function packed, vendor and device id, revision and class, started, failed, verbosity applied, read and refused | 9 words |
| 4 | XHCI_NOTES | one controller's note ring: whole CR LF records, oldest first | as served |
| 5 | XHCI_LOG_STATE | `XHCI_LOG`'s 22 words from `Enabled` to `FlushFailures` in the structure's order, then `ErrorRecords`' 64 bytes | 38 words |
| 6 | XHCI_COUNTERS | `XHCIHC_COUNTERS`' words in order | section 3.6 |
| 7 | XHCI_TRACE | reserved (question 93) | |

A reader ignores a kind it does not know, by its entry's size. A controller of a core that has no part to give (the UHCI, OHCI and EHCI cores and the interim xHCI core, whose lines are in the text ring) has no controller sections.

**Sizes.** The header and the two embedding entries: 160 bytes; the text ring: at most what was set up (64 KB); each xHCI controller: four entries (192 bytes), its identity (36), its log state (152), its counters (1,464 bytes at 366 words) and its notes (at most 16,384): about 18.2 KB. A whole answer for one embedding with two xHCI controllers and a 32 KB text ring is under 70 KB.

**Limits.** At most 32 controllers in one ask (`RDCU_LOG_CTL_MAX`) and at most one cursor per text section (2 + 4 x 32 entries at most, so the directory is at most 6,240 bytes); an ask beyond them is refused with `RDCU_E_PARAM`. The counters section is at most 4,096 words and the log state 64 words, held by compile-time assertions, so a whole answer is at most 1,129,788 bytes (the header 64, the directory 6,240, the text ring 65,536, the export's counts 28, and 32 controllers of 33,060 each at those caps: identity 36, log state 256, counters 16,384, notes 16,384), and every size fits a 32-bit word; the export still adds each size with a check, and a sum that would pass 2^32 - 1 is refused with `RDCU_E_PARAM`. A `max` above 2^32 - 1 (a 64-bit host) is taken as 2^32 - 1.

**Padding.** Each section starts at a 4-aligned offset; a text section whose byte count is not a multiple of 4 is followed by zero bytes up to the next multiple. The padding is not in the entry's `Bytes`; it is in `TotalBytes` and in `NeededBytes`.

**When `max` is short.**

- Below 64 bytes: `RDCU_E_PARAM`, nothing written, `*bytes` 0.
- From 64 bytes but short of the header and the whole directory (64 + 48 x `Entries`): the header alone, `HEADER_ONLY` set, `Entries` the count a whole answer has, `EntriesAt` 64, `TotalBytes` 64, `NeededBytes` filled; `RDCU_OK`.
- Otherwise the header and the whole directory, then the sections in the directory's order, each whole if it fits after those before it; a section that does not: a text section cut to whole records (in mode 0 the newest that fit, in modes 1 and 2 the oldest from where it starts, so that `Next` continues it), flagged `CUT_BY_MAX`; a words section left out whole, its entry kept with `Offset` and `Bytes` 0 and `CUT_BY_MAX`. A text section with no whole record that fits is served with `Bytes` 0, `First` and `Next` both where it would have started, and `CUT_BY_MAX`.
- `NeededBytes` is always the size of a whole answer at the moment the counts were read, padding included; a log may grow before the next ask, so a reader that wants all of it asks with more, or walks it by cursors. A reader with a small buffer (the DOS tool, a real-mode buffer) walks in pieces: mode 2 first, then mode 1 with each answer's `Next`.

### 3.3 Records and cursors

**A record number.** A log's records are numbered from 0 at its start (the text ring's set-up, a controller's start), modulo 2^32, in the order they were accepted. For a log that has accepted `R` records, the newest is number `R - 1`, and `Next`, one past it, is `R`. If it holds `H` whole records, the first of them is `R - H`. Numbers are compared by unsigned subtraction modulo 2^32.

- **The text ring**: new code, so it keeps `R` itself (one record per put; a line without a final LF is given one, counted). When full it gives up its oldest whole records (rdc-usb-dos's question 191 (a)), so the oldest record held is always whole, and it keeps the number of the oldest held record beside the byte position where it starts (section 3.4, the protocol).
- **xHCI98's notes**: `Appends` goes up after a record's CR LF is written (`xhci_log.c` 197), so `R` is `Appends` and the newest record is `Appends - 1`. An append completes under the controller lock, so the newest held byte is always the LF of a whole record. The export counts `L`, the LF bytes in the held bytes (the labels carry no CR or LF; a test holds the producer sites to that), and decides whether the oldest held byte begins a record (below):
  - it begins one: the held bytes are `L` whole records, the first numbered `Appends - L`;
  - it does not: the first LF ends the tail of record `Appends - L`, which was counted in `Appends` and is only partly held; that tail is skipped up to and through its LF and flagged `CUT`, the whole records are `L - 1`, the first numbered `Appends - L + 1`, and the partial record counts in `Lost` for a cursor at or below it.

  **Whether the oldest held byte begins a record.** Bytes leave the front of the ring in two ways: overwritten by `xhciLogPut` when the ring is full (counted in `BytesDropped`), or taken by `XhciLogDrain`, which only lowers `Used` (`xhci_log.c` 314). Under question 88 (a) every drain goes through one function of the export's part (the Windows host's flush calls it in place of `XhciLogDrain`, and so does a clear), which keeps, in the core's per-controller state outside `XHCI_LOG` and the extension, `Drained` (the bytes it has taken this start), and, at its last call that took at least one byte, the front's position `DrainEnd` (`Drained + BytesDropped` after it) and the last byte it took. Beside them a flag, `Untouched`: set at each start, cleared by the first drain that takes a byte, and cleared by the export whenever, under the controller lock (at a read, a clear or a drain), it finds `BytesDropped` not 0. And `DroppedSeen`, the value of `BytesDropped` at the export's last look under the controller lock (each read, clear and drain is a look), with a flag `DroppedSinceDrain`, set by any look that finds `BytesDropped` different from `DroppedSeen` (which it then updates). A drain is first a look; then, only when it took at least one byte, it sets `DrainEnd` and the last byte, clears `DroppedSinceDrain` and sets `DroppedSeen` to `BytesDropped`. A drain that takes nothing (`XhciLogDrain` returns 0 for a capacity of 0 or an empty ring, `xhci_log.c` 290-292 and 294-316) is a look only: it moves neither `DrainEnd` nor the last byte, and does not clear the flag, since the front did not move. The front's position now is `Drained + BytesDropped`. Then, in order:
  - `Untouched` is set and `BytesDropped` is 0: nothing has ever left; the oldest held byte is the first byte written this start, which begins a record (the flag, not a front position of 0, says so, since the positions are modulo 2^32 and a position of 0 can be reached again by 2^32 bytes drained);
  - `DroppedSinceDrain` is clear and the front's position equals `DrainEnd`: the last bytes to leave were drained, and the oldest held byte begins a record when the last byte drained was LF (the flag, set by any look that saw an overwrite since the drain, keeps an overwritten front that came back to `DrainEnd` modulo 2^32 from being taken as drained, whenever a look came between);
  - otherwise the last bytes to leave were overwritten. With `Used` below the ring's size, the ring position before the oldest held byte still holds the byte written just before it (only bytes written later than it have been written since, and those are the held ones), so it begins a record when that byte is LF. With `Used` at the ring's size that position holds the newest byte instead, and the oldest held record is taken as cut: at most one whole record is skipped where it need not be, and counted.

  The positions are compared modulo 2^32, since `BytesDropped` is a 32-bit word of `XHCI_LOG` that this option does not widen. With that, the export can be wrong about the oldest byte only where it cannot see an overwrite: it sees one only as a change of `BytesDropped` between two of its looks, so the two limits below are the only cases left, each needing exactly a nonzero multiple of 2^32 bytes overwritten between two consecutive looks within one start (a read, a clear or a drain being a look; no other read of the export's changes this): the second rule misled when such a lap falls between the last drain and the next look, so that the front is back at `DrainEnd` and `DroppedSinceDrain` was never set; and the first rule misled when such a lap falls before any look has seen `BytesDropped` nonzero. Either takes 4 GB of notes overwritten between two looks; the record states them and does not detect them. A 64-bit count of the bytes that left the front, kept by the export, would not remove them, since its overwritten part is still read from the 32-bit `BytesDropped`; option (b) of question 88, which counts in `xhciLogPut` itself, removes them.
- **Where a log was cleared, or drained.** `XhciLogDrain` only lowers `Used` (`xhci_log.c` 314): nothing in `XHCI_LOG` says that records left by a drain rather than by a wrap. So the export keeps, for each controller, in the core's own state for that controller and not in `XHCI_LOG` or the extension, the epoch and the record number `Appends` had at its last clear (`ClearAt`) and its count of clears; the text ring keeps the same of its own. A cursor below `ClearAt` in the same epoch is answered with `CLEARED`, and `Lost` counts the records between it and `First` whatever took them. The Windows host's drain to `DbgPrint` is not a clear: records it took are flagged `EMITTED` (the log state's `DebugViewEnabled`), and counted in `Lost`.
- **The epoch.** A controller's start zeroes its notes and counters, so its numbers start again. Each controller section carries the start epoch; a cursor carries the epoch it was read at; a cursor of another epoch is served from the first record held, flagged `RESTARTED`, with `Lost` 0 (the records of the earlier run that the reader missed cannot be counted; the flag says so). The text ring has one epoch, 0, for the life of the image.

**A cursor** is the four words `Kind`, `Instance`, `Epoch`, `Next` from an earlier answer's entry, or one the reader makes for a log it has not read (the `Kind` and `Instance` from a directory, `Next` the entry's `First`). For a text section with `First` = `F` and `Next` = `N` at the moment it is read, a cursor `c` of the same epoch falls in one of three cases, by `d = (N - c) mod 2^32`:

- `d <= N - F`: `c` is held or is `N`; served from `c`, `Lost` 0.
- `N - F < d < 2^31`: `c` is behind the oldest held; served from `F`, `Lost` = `F - c` (with `CLEARED` when `c` is below `ClearAt`).
- `d >= 2^31`: `c` is ahead of the log, a cursor no answer gave in this epoch; served from `F`, `Lost` 0, flagged `FUTURE`.

The horizon: a reader that lets 2^31 records pass between two reads of one log cannot tell a lost cursor from a future one; at the producers' rates this is not reached in the life of a run, and a test holds the arithmetic at the boundary.

**The modes.** Mode 0, the newest: each text section the newest records that fit, for a single look at "what just happened". Mode 2, from the oldest held: each text section from `F`, so that a reader walks a whole log in pieces from its oldest record. Mode 1, from cursors: each text section from its cursor; a text section with no cursor given is served as in mode 2. Words sections are always served whole in every mode: they are small, and a delta is the reader's.

**An empty log, and a busy one.** An empty text section has `Bytes` 0, `Units` 0 and `First` = `Next` = `R`, with `Lost` as above. A text section answered `BUSY` (section 3.4) has `Bytes` 0, `Units` 0 and `Lost` 0. In mode 1 with a cursor given for it, `First` = `Next` = that cursor, and the reader asks again with it, losing nothing by the refusal. With no cursor given for it (modes 0 and 2, or mode 1 with none for that section), `First` = `Next` = 0, which is not a cursor: the reader asks again in the mode it used, and never gives back the `Next` of a `BUSY` entry it did not give itself.

### 3.4 The entries

A change of the contract, by the rule of record 0006 ("How the contract is versioned and changed"): four entries added and one restated, a minor version (0.3 on dev; whichever minor is next when its code lands). Draft declarations, their names and fields open with the record:

```c
/* A cursor: an earlier answer's entry's Kind, Instance, Epoch and Next. */
typedef struct RdcuLogCursor {
    RDCU_U32 Kind;
    RDCU_U32 Instance;
    RDCU_U32 Epoch;
    RDCU_U32 Next;
} RDCU_LOG_CURSOR;

typedef struct RdcuLogAsk {
    RDCU_U32               Size;        /* sizeof(RDCU_LOG_ASK) */
    RDCU_U32               Version;     /* RDCU_LOG_ASK_VERSION */
    RDCU_U32               Mode;        /* RDCU_LOG_NEWEST, _FROM_CURSORS or _FROM_OLDEST */
    RDCU_U32               CtlCount;    /* at most RDCU_LOG_CTL_MAX, 32 */
    RDCU_CTL *const       *Ctls;        /* the controllers this answer covers */
    const RDCU_U32        *Instances;   /* the host's index of each */
    const RDCU_LOG_CURSOR *Cursors;     /* mode 1 only; RDCU_NULL otherwise */
    RDCU_U32               CursorCount;
} RDCU_LOG_ASK;

RDCU_STATUS RdcuLogSetup(void *ring, RDCU_SIZE bytes);
void        RdcuLogPut(const char *text);
RDCU_STATUS RdcuLogExport(const RDCU_LOG_ASK *ask, void *buffer,
                          RDCU_SIZE max, RDCU_SIZE *bytes);
RDCU_STATUS RdcuLogClear(RDCU_CTL *const *ctls, RDCU_U32 count,
                         RDCU_U32 what);
RDCU_SIZE   RdcuLogRead(char *buffer, RDCU_SIZE max, RDCU_U32 form);
```

- **`RdcuLogSetup`**: gives the text ring its memory, once, before the first `RdcuCtlStart` and the first line; the memory stays the host's and is not taken back while any core of the image can run. `bytes` a power of two from 4,096 to 65,536, else `RDCU_E_PARAM`. Not calling it is allowed. Context: work; no contract lock held. Never waits.
- **`RdcuLogPut`**: one line of the host's own into the text ring (the core's own lines go in at `usbutil.c`). Bounded, never waits, may refuse (counted): a line longer than a quarter of the ring, a ring busy with another writer, a ring not set up. Context: any, interrupt included, with any contract lock held or none.
- **`RdcuLogExport`**: composes the image of section 3.2 into `buffer`, at most `max` bytes, `*bytes` the count. Context: work or deferred; no contract lock held. It takes each named controller's lock in turn, never two at once, for the copy of that controller's sections, its notes, log state and counters in one hold. What that hold promises: the notes and the log state agree with each other, since `XhciLogAppend`'s callers hold the controller lock (`xhci_log.h` 467-468); each counter word is a value it held at some moment of the hold (word-exact, no torn word); the counters written under the controller lock (the event deferred routine's) agree among themselves; and the counters the controller thread writes plainly or a dispatch routine writes by interlocked operations (`xhci_counters.h` 19-21) are not coherent with each other or with the rest. No synchronisation is added to their writers. The text ring is read by its own protocol (below). Never waits; no service is called but the lock services, the clock and the atomic exchange. Concurrent exports are allowed. The host names only controllers between their creation and `RdcuCtlDestroy`, as for `RdcuCtlSnapshot`; it may name a stopped one (its sections are what the stop left).
- **`RdcuLogClear`**: `what` bit 0 the text ring, bit 1 the named controllers' notes. The text ring, under its lock, sets its tail to its write position and its `ClearAt` to `R`; each named controller's notes are drained under its lock through `XhciLogDrain` in a small local chunk and discarded, and its `ClearAt` set to `Appends` and its epoch recorded (section 3.3). Each clear is counted, and a later reader whose cursor lies below `ClearAt` sees `CLEARED`. Counters are never cleared (question 89). Same contexts as the export.
- **`RdcuLogRead`** stays, restated with a `form`, so that each plain-text answer a host gives today stays as it is (question 94): `RDCU_LOG_TEXT_OLDEST`, the oldest whole lines held that fit, oldest first, which is `RDCU_FN_LOG`'s answer as rdc-usb-dos's record 0012, section 7, specifies it; `RDCU_LOG_TEXT_NEWEST_BYTES`, the newest `max` bytes held, which may begin inside a line, oldest first, in the form of `OsLogRead`'s answer to `IOCTL_USBNT_GET_LOG` today (`src/nt/ntos.c` 998-1004). Returns the bytes copied. **What changes for the NT host's answer**, stated rather than hidden: its ring today keeps the newest 32 KB byte for byte (a byte ring with a spin lock, 985-1019), while the text ring gives up whole records, so after a wrap it holds between `S` less one record and `S` bytes (`UsbLog`'s lines are at most 255 bytes, so with 32 KB at least 32,513), and a newest-bytes answer for a `max` above what is held begins at a line's start where today it begins mid-line; and a line that meets another writer at the lock is refused and counted where the NT host's spin lock waited. Question 94 offers keeping 32 KB whole by giving a 64 KB ring. Read by the protocol below, its copy validated in the same way. Same contexts as the export.

**The text ring's protocol.** Writers may be in any context, a reader in work or deferred, and the interim seam's global lock cannot be taken at a put (a put can come with it held). So the ring has a lock word of its own, taken by `RdcuSvcAtomicXchg(&lock, 1)` returning 0 and given back by `RdcuSvcAtomicXchg(&lock, 0)` (record 0006, G1: each a full barrier), and it never spins on it.

The ring's state: the buffer and its size `S` (a power of two); `W`, the absolute byte position of the next byte to write (the bytes ever written since set-up; byte `p` lives at `p & (S - 1)`) and `T`, the absolute position of the oldest whole record held, each a 64-bit count kept as two 32-bit words (low and high), changed only under the lock and read only under it; `R`, the records accepted, and `F`, the number of the record at `T`, 32-bit words modulo 2^32 (section 3.3's cursor rules). Beside them `ClearAt`, the clears and the refusal counts.

**Why 64-bit positions.** A reader's two looks (below) may be any time apart: on the NT and WDM hosts the reading thread can be pre-empted between them for as long as the system likes, so no bound of time or bytes between them can be promised. With 32-bit positions a writer that wrote exactly a multiple of 2^32 bytes between the looks would leave `W2` equal to `W1` and the overwrite unseen. A 64-bit count cannot lap in the life of any run (2^64 bytes), so the comparison of step 4 is exact; the cost is two words more and a carry at each put, under the lock. A lap count read under the lock is the same thing by another name; a bound of time is not available on a host whose threads are pre-empted.

- **A put** of a line of `L` bytes (its LF included): `L` above `S / 4`, or no ring set up, is refused. Otherwise the lock is tried once; taken, the oldest records are given up while `W + L - T > S` (64-bit arithmetic) (`T` advanced past the next LF from `T`, `F` and the wrap count increased), the bytes stored at `W` to `W + L - 1`, then `W += L` and `R += 1`, and the lock given back, which publishes the bytes before the words. A put that finds the lock taken refuses its line. Every refusal (too long, no ring, contended) is counted by `RdcuSvcAtomicAdd(&count, 1)`, since a refused writer does not hold the lock; the other counts change under it.
- **A read**, in five steps; positions are 64-bit and their arithmetic exact. (1) Take the lock, trying at most 64 times in a row; read `W1`, `T1`, `R1`, `F1`, the clears `K1`; give it back. Every try failed: the section is answered `BUSY` (section 3.3) and the reader stops. (2) Without the lock, choose the selection: the record to start from by the mode or cursor (the cases of section 3.3, against `F1` and `R1`), its position `a` found by walking the LFs from `T1`, then whole records from `a` up to `b`, at most `W1`, as many as fit the space left. **An empty selection** (`a` = `b`: an empty log, a cursor at `R1`, or no room for one whole record) is answered at once, with no copy and no second look: `Bytes` 0, `First` = `Next` = the start record's number, `Lost` by section 3.3, and `CUT_BY_MAX` when it was the room. That holds when the walk read no byte (the start is `T1` or `W1`). When it did read bytes (a cursor between `F1` and `R1` with no room for its record), the empty selection is checked as a copy is: the second look of step 3 is taken; all its tries failing answers `BUSY`; a clear between the looks or a walked byte below `W2 - S` discards the selection and the read starts again from step 1, as a non-empty copy's does (at most twice, a third discard `BUSY`); otherwise the empty selection is answered as above. Otherwise copy `[a, b)`; the walk and the copy read the ring with no lock. (3) Take the lock again (the same bounded tries; all failed: `BUSY`); read `W2` and `K2`; give it back. (4) Validate: a byte at absolute position `p` is still the byte written there when `W2 - p <= S`, since only a later write to the same ring position replaces it; so the copy's surviving interval is `[max(a, W2 - S), b)`. (5) Keep or discard, for a non-empty copy: when `K2` differs from `K1` (a clear came between), or the walk of step 2 read a byte below `W2 - S` (the start it found cannot be trusted), or the surviving interval is empty (the whole copy overwritten), the copy is discarded whole and the read starts again from step 1, at most twice; a third discard answers `BUSY`. Otherwise, when `W2 - S` is above `a`, the front up to `W2 - S` is dropped and then the rest of the record it cut, up to and through its LF; `First` moves past the records dropped and `Lost` counts them. The answer is the surviving whole records, `First` and `Next` their numbers. Only a selection invalidated by an overwrite or a clear is retried: a non-empty copy, or an empty selection reached by a walk that read bytes; an empty selection reached without reading a byte never is.
- A writer is never held back by a copy; a reader holds the lock only for a few word reads; a reader that interrupted a writer on the same processor (a DOS or VxD deferred run) gives up after its bounded tries. The positions are 64-bit, so no lap between the two looks goes unseen however long they are apart. The hosts that build the WINUSB 1.4 cores define `RdcuSvcAtomicXchg` and `RdcuSvcAtomicAdd` for it (section 3.8).

**How common code reaches xHCI's sections.** `src/common` does not name the xHCI core: each core that defines `RDCU_CTL` gives the export a part function through the controller's state, and the export calls it for each named controller. Version 1 has one, the xHCI core's.

### 3.5 Bounded memory and overflow

- Memory: the text ring is the host's, fixed at set-up; the notes and counters are the controller's, already allocated; the export allocates nothing and uses a small stack (a chunk for the drain, the counts); the image is the caller's buffer.
- The text ring keeps the newest: it gives up its oldest whole records to fit a new one. A line refused (too long, contended, no ring) is counted in the export's counts, never truncated into the ring.
- The notes keep the newest, byte by byte, as they came (`BytesDropped`); the export skips a cut first record (section 3.3). Its own losses are the ring's counts, served in the log state.
- A reader learns every loss that touches it: `Lost` for its cursor, `CUT`, `CLEARED`, `RESTARTED`, `EMITTED`, and the counts.

### 3.6 The counters' layout, versioned

Question 90. The section `XHCI_COUNTERS` carries the words in `XHCIHC_COUNTERS`' order, `Units` their count and `Version` 1:

- **Growth is a count, not a version.** A word appended to the block (as `wt/move-6`'s eight timers' lateness take it from 326 to 366) changes `Units` and `Bytes` only. A reader built for 326 words reads the first 326 by name and shows the rest by index ("word 326 = ..."); a reader built for 366 reading an older core's 326 shows those it has.
- **A version moves only when a word changes meaning or place**, the HCD region's rule; a reader that does not know the version shows the words by index and says it does not know them. The block's layout is the maintainers' ("In the core, layout kept"), so a version 2 needs their decision anyway.
- **The names are the reader's**, from a table generated from `xhci_counters.h`, as the Tree's `tr_hc_name` already is; the export carries no names. A compile-time assertion in the core ties `Units` to `sizeof(XHCIHC_COUNTERS)`, and a host test ties the generated table's count to it.
- `XHCI_LOG_STATE` follows the same rule, its count of words carried.

### 3.7 xHCI98's verbosity ladder

Question 91. The export serves a controller as xHCI98's read channel serves it: at level 0 its identity alone, every other section's entry flagged `OFF`; at 1 its identity, its log state and its counters; from 2 its notes too; at 4 the notes hold address records, as the ring does at that level, and the identity says the level. The ladder's publication line (addresses only at level 4, `xhci_log.h` 224-318) holds for the export because the export serves only what the ring recorded. The text ring has no ladder: what reaches it is what `UsbDebugLevel` let `UsbLog` format, as `OsLogRead` serves it today.

### 3.8 Each host

Question 92. Each host passes the export's bytes to its reader unchanged; a reader parses them with one pure parser, host-tested in each reader's repository.

- **The Windows WDM driver** (rdc-usb-windows `src/wdm`): one controller per device object, so an export asked of a controller's device names that controller, with the image's text ring (where the image has WINUSB 1.4's cores, none today). Served by a new function code on the controller's device, `METHOD_BUFFERED`, no access rights, beside `XHQ_IOCTL`, with `IOCTL_RDCU_QUERY`'s sizing rule (a short buffer answers the header with `NeededBytes`); the input buffer, when given, is the mode and the cursors. `IOCTL_RDCU_QUERY` stays for the Tree's existing nodes until the Tree reads the export. Context: the dispatch routine, `PASSIVE_LEVEL`, the work context of the contract's words.
- **The NT driver** (rdc-usb-windows `src/nt`): `RdcuLogSetup` with its 32 KB array, which `OsLogStr` then no longer copies into; the export by a new function code on its control device `\\.\RdcUsb`, naming every controller; `IOCTL_USBNT_GET_LOG` answered by `RdcuLogRead` in the form `RDCU_LOG_TEXT_NEWEST_BYTES`, so `rdculog.exe` reads the same kind of answer, with the retention change stated in section 3.4 (question 94). It defines `RdcuSvcAtomicXchg` (`InterlockedExchange`) and `RdcuSvcAtomicAdd` (`InterlockedIncrement`).
- **The VxD hosts** (`RDCUHCD.VXD`, `RDCUENH.386`, rdc-usb-dos's Windows 95 driver; the helpers of record 0035): `RdcuLogSetup` with a ring of the host's (16 KB proposed, the DOS host's figure), the line sinks unchanged. On Windows 95, the export by `W32_DEVICEIOCONTROL`, which the USB Tree reaches; in a DOS session of Windows 3.x or 95, by the DOS interface's function below through the VxD's V86 entry. The export runs inside the executor's lock as the host's other entries do (record 0035, section 3.8), in its deferred context. `RdcuSvcAtomicXchg` is `xchg`.
- **The DOS driver** (rdc-usb-dos): question 191's ring becomes the buffer it gives `RdcuLogSetup`; lines the image writes without `UsbLog` go in by `RdcuLogPut`, so the ring still holds every line `plat_putc` sends, as decided there. `RDCU_FN_LOG` stays the text, answered by `RdcuLogRead` in the form `RDCU_LOG_TEXT_OLDEST`, from the oldest whole line, at most `buflen` bytes, as its record 0012, section 7, specifies, so `/L` is unchanged. The export by a new function, `0042h`, the approved name `RDCU_FN_LOGX`, `arg0` the mode, the cursors in `buf` on the way in, a minor version of that interface. The code: rdc-usb-dos's record 0007 gives new functions the ranges `0014h`-`001Fh`, `0026h`-`002Fh` and `0042h`-`004Fh` (its section on the codes); `0014h` and `0015h` are taken, `0016h` is proposed for `RDCU_FN_USBXDESC` (its record 0012, question 192), and no record or branch of that repository names `0042h` (search); `0042h` keeps it apart from the USB functions' range, where that proposal sits. Called from the API's dispatch with the core not running, as `RDCU_FN_USBTREE` is. What changes in rdc-usb-dos's records is that repository's to write.

## 4. What it depends on

- **Record 0034 and the xHCI engine's move.** The export reads the note ring, the counters and the start epoch through the core's own per-controller state reached from `RDCU_CTL` (record 0006, A and G19), under the controller lock through `RdcuSvcCtlLock` (records 0030 and 0032). On dev the counter block and the trace live in `XHCI_CORE` but the controller's state is still built and owned by the Windows host. Record 0034 (on `wt/move-6`) moves the timers, the poller and the teardown pieces and grows the counter block to 366 words; its step 6 is the record of the start, recovery, containment and stop entries, which settles when a controller's state exists and when it may be read. The export's code waits for both to land; its design does not change with them except for the counter block's word count, which it carries.
- **Record 0035** for the VxD hosts' context, and rdc-usb-dos's question 191 for its ring.
- **Not on** the convergence of the interim seam with `rdcuhost.h`: the text ring uses the seam's `OsLogStr` path and one service of the contract.

## 5. What stays

- Both producers and their formats; `UsbDebugLevel` and xHCI98's ladder and its defaults; every host's sinks.
- `XHCI_LOG`, the extension's layout and the snapshot's schema 6; `RdcuCtlSnapshot`; the counter block's layout.
- `IOCTL_RDCU_QUERY`, `IOCTL_USBNT_GET_LOG` and `RDCU_FN_LOG` as their readers take them.
- `RdcuSvcLogLine`, as declared.

## 6. Questions for the maintainers

They are this repository's roadmap questions 86 to 94. Questions 86 to 94 are decided under the maintainers' standing instruction, each by its recommended option, (a), with [an independent review] agreeing, not by the maintainers' own choice ("Decided"). The words in brackets stand in for a name in the instruction as given.

**Question 86: where WINUSB 1.4's lines are kept.**
- (a) One ring per embedding in `src/common`, in memory the host gives once (`RdcuLogSetup`, 4 KB to 64 KB), fed at `usbutil.c`'s two sinks and by `RdcuLogPut` for a host's own lines; the NT host's 32 KB and the DOS host's 16 KB become the memory they give (recommended: one ring, one cursor rule and one set of tests for every host; record 0006 already puts the ring in common code; the host keeps choosing the size and the kind of memory).
- (b) Each host keeps its own ring, as the NT host does and rdc-usb-dos decided, and gives the export its text through a new service with a cursor (four rings to write and test, and the cursor rule in each).
- (c) A fixed 16 KB ring inside the core (no host choice; 16 KB of every image, conventional memory on DOS unless placed by the host).

**Question 87: the export's form.**
- (a) One self-describing image: a header, a directory of sections each with its kind, instance, version, sizes and record numbers, words appended and walked by size (recommended: the rule the HCD region and `IOCTL_RDCU_QUERY` already keep; a section can be added without a new version; one parser for every host).
- (b) A fixed-offset header in the form of `IOCTL_RDCU_QUERY`, extended for several controllers (a new version for every part added; a list of controllers does not fit fixed offsets).
- (c) Separate entries per piece, each host framing them (four framings).

**Question 88: the cursor of xHCI98's notes.**
- (a) Record numbers derived without changing `XHCI_LOG`: `Next` = `Appends`; the first held `Appends - L` when the oldest held byte begins a record and `Appends - L + 1` when it does not (`L` the LF bytes held, the first LF then ending a partial record that is skipped and counted); whether it begins one told by section 3.3's three rules: an `Untouched` flag (set at start, cleared by the first drain and by the export when it sees `BytesDropped` nonzero) for "nothing has ever left", then, with no overwrite seen by any look since the last drain that took a byte (`DroppedSinceDrain`, from `BytesDropped` compared at each read, clear and drain; a drain that takes nothing a look only), the front's position `Drained + BytesDropped` against `DrainEnd` and the last byte drained, then the byte before; every drain (the host's flush and a clear) going through one function of the export's part that keeps `Drained`, `DrainEnd`, the last byte drained, `Untouched` and the clear positions in the core's per-controller state outside the extension (recommended: the extension's layout and the snapshot's offset tables do not move; the costs are at most one record taken as cut after a wrap with the ring full, the Windows host's flush calling the export's function in place of `XhciLogDrain`, and two limits of a 32-bit `BytesDropped` stated: a lap of exactly a multiple of 2^32 overwritten bytes between two consecutive looks of the export is not detected).
- (b) A 64-bit absolute write position and a drained position added to `XHCI_LOG`, kept by `xhciLogPut` and `XhciLogDrain` through an adaptation region of `xhci_log.c`, with the text ring's protocol for the notes too (exact positions and losses, no inference and no limit; but the extension's layout moves, the offset tables are regenerated and every reader by offset is checked, as record 0006's F lists, and the Tree's ring decode with them).
- (c) The same words kept in the core's per-controller state outside the extension, `xhciLogPut` and `XhciLogDrain` reaching them through a pointer added to `XHCI_LOG` (exact; but a pointer in `XHCI_LOG` moves the layout as (b) does, and puts a kernel address in the extension image below level 4).

**Question 89: what a clear clears.**
- (a) The text logs only (the text ring, and each named controller's notes through `XhciLogDrain`), each clear counted and shown to a reader whose cursor spans it; the counters never (recommended: the counters are a run's evidence and the device matrix reads them by difference; a reader with a cursor needs no clear, a person reproducing a fault does).
- (b) No clear; readers keep cursors.
- (c) The counters cleared too (breaks a reader's differences and the "zeroed at every start" meaning).

**Question 90: how the counters' layout is versioned.**
- (a) The section's word count carries growth and its version moves only when a word changes meaning or place; names are the reader's, from a table generated from `xhci_counters.h`; words a reader does not know are shown by index (recommended: the HCD region's rule, which the Tree already reads; no names in the image).
- (b) A names section in the export (a reader needs no table; about 7 KB of strings in every image, DOS's included).
- (c) A fixed reserve of words (a reserve runs out; unused words read as counters).

**Question 91: the verbosity ladder and the export.**
- (a) As xHCI98's read channel: level 0 the identity only, 1 the counters and log state, 2 the notes, 4 their address records (recommended: one meaning of the ladder for every channel; the publication line at level 4 holds).
- (b) Everything at every level (level 0 would no longer mean "this driver carries a diagnostic it was not asked for", `xhci_log.h`).

**Question 92: how each host offers it.**
- (a) Windows WDM: a new function code on the controller's device, `IOCTL_RDCU_QUERY` kept; NT: a new function code on `\\.\RdcUsb`, `IOCTL_USBNT_GET_LOG` kept and answered by `RdcuLogRead`'s newest bytes; VxD hosts: `W32_DEVICEIOCONTROL` on Windows 95 and the DOS interface's function in a DOS session; DOS: a new function `0042h` (approved name `RDCU_FN_LOGX`), in the range rdc-usb-dos's record 0007 gives new functions, `RDCU_FN_LOG` kept as the oldest whole lines (recommended: every existing reader keeps working unchanged, and the export reaches a reader on every host by the door that host already has).
- (b) As (a), with the DOS function at `0017h`, in the USB functions' range beside `0016h` (the same, the code beside the other USB functions; it takes a code that range may want for a later USB function).
- (c) The export carried inside the existing answers: `IOCTL_RDCU_QUERY` version 4 with an export part, `RDCU_FN_LOG` with an `arg0` form, `IOCTL_USBNT_GET_LOG` with an input (fewer codes; each existing answer changes, and the WDM answer mixes the export with PCI and port parts).

**Question 93: xHCI98's streams trace in the export.**
- (a) Not in version 1; its kind reserved; the snapshot keeps serving it (recommended: it is a debugging instrument of the streams path, read with the snapshot's other regions, not the log).
- (b) A section of 256 entries of four words with its header, per controller (about 4 KB more per controller).

**Question 94: `RdcuLogRead`.**
- (a) Kept, with a form: the oldest whole lines that fit (`RDCU_FN_LOG`'s answer, rdc-usb-dos's record 0012, section 7, kept exactly) and the newest bytes held (the form of `IOCTL_USBNT_GET_LOG`'s answer, `src/nt/ntos.c` 998-1004), with the NT host's changes stated in section 3.4: after a wrap up to one line fewer than the ring's 32 KB, an answer larger than what is held beginning at a line's start, a contended line refused and counted (recommended: DOS's answer unchanged; NT's the same kind of answer with a retention at most one line short, said rather than hidden, at no memory cost).
- (b) As (a), the NT host giving a 64 KB ring so that the newest 32 KB are always held whole (NT's retention kept for any `max` up to 32 KB; 32 KB more of non-paged memory; the contended line still refused).
- (c) Kept with one form, the newest whole lines that fit (simpler; DOS's answer changes from the oldest lines to the newest, NT's first partial line dropped).
- (d) Removed; each host composes its plain-text answer from the export's text section (each host parses the image, and keeps the form of its answer itself).

## 7. How it is tested

On the build host, against the fake host (`AGENTS.md`, "New logic comes with host tests"), C89, with the four toolchains' compile checks (`tests/compile`):

- **The image**: golden images for a known state (header, directory, each kind), byte for byte; every offset 4-aligned and inside `TotalBytes`; `NeededBytes` exact; a `max` below 64 refused; the header-only answer's fields; the limits (33 controllers, too many cursors) refused; size sums at their bounds; the padding counted in `TotalBytes` and `NeededBytes` and not in `Bytes`; every `max` from 64 to the whole, each answer valid and its `CUT_BY_MAX` and `HEADER_ONLY` right; a reader of version 1 walking an image with an appended header word and an unknown kind.
- **The text ring**: puts to fill and overflow it with lines of every length up to the limit; the oldest whole records given up and counted; a line without LF; refusals (too long, before set-up, contended: the exchange word held by the test) counted; record numbers across a wrap of 2^32 (the count started near it); `RdcuLogRead` against the same states.
- **The reader's copy**: the 64-bit positions across the 2^32 carry, and a writer injected between the looks that writes exactly 2^32 bytes' worth of position (the counts set near it by the test) seen as an overwrite; empty selections reached without reading a byte (an empty log, a cursor at `R`, no room at the oldest held record) answered at once with no second look, no retry and no `BUSY`; an empty selection reached by a walk (a cursor between `F` and `R`, no room) answered empty after a clean second look, `BUSY` when the second look's tries fail, and retried when a clear or an overwrite of the walked bytes came between; writers injected at each step of the read (by the fake host's exchange): between the two looks, overwriting nothing, part of the copy's front, all of it, and the walk's bytes; a clear between the looks; the front dropped to the next whole record and counted, the whole copy discarded where section 3.4 says, the two retries and the `BUSY` answer with its `First` and `Next`; refusal counts exact under contention.
- **xHCI98's notes**: driven through `XhciLogAppend` itself, and the case of the ring filled to 16,382 bytes, one byte drained, three appended (`Used` 16,384, `BytesDropped` 0, `Head` 1: the oldest byte inside a record, taken as cut, the partial record's LF not counted as a whole record); drains ending on and off a record's end, before and after overwrites; `Untouched` cleared by a drain and by a drop; the named case of a drain that takes nothing (append one record of `a`, drain its three bytes ending in LF, append `a` 5,462 times so that the ring is full with `BytesDropped` 2 and the oldest held byte the LF of a partial record, then a drain with a capacity of 0): `DrainEnd` and the flag unchanged, the flag set by that look, and the oldest record taken as cut, not whole; `DroppedSinceDrain` set by a read that sees overwrites after a drain, the front then brought back to `DrainEnd` by a lap (the counts set near it by the test) and taken as overwritten, not drained; a front position brought back to 0 by 2^32 bytes drained (the counts set near it by the test) with the drain ending inside a record, taken as cut; a ring not wrapped, wrapped by one byte and by many, drained in part and wholly, cleared, at each level; the first record's number, `CUT`, `Lost` and `EMITTED` checked against a model that counts every record; and a check over the candidate's producer sites that no label carries CR or LF.
- **Cursors and modes**: a whole log walked in pieces from mode 2 then mode 1, every record read exactly once across many puts and exports, with buffers of every size from one record up; a cursor behind the first held record (`Lost` exact), at `Next`, one ahead of it and 2^31 ahead (`FUTURE`), across the 2^32 wrap of the numbers; a cursor of another epoch (`RESTARTED`); a clear in the gap (`CLEARED`) and a host drain (`EMITTED`); the empty log.
- **`RdcuLogRead`**: both forms against the states above, the oldest whole lines byte for byte as rdc-usb-dos's record 0012 specifies, the newest bytes against a model of the text ring, and the retention difference from a byte ring of the same size measured and held to at most one line.
- **`BUSY`**: in each mode, with and without a cursor, its `First` and `Next` as section 3.3 says.
- **The counters**: the section against a filled block; a reader table of 326 words reading 366 and the reverse; the assertion of `Units` against `sizeof`; the generated name table's count.
- **Contexts and locks**: the fake host fails an export in interrupt context or with a contract lock held, and records that two controller locks are never held at once and that each controller's sections are copied in one hold.

Each host's change is tested in its repository, and its readings recorded in its `docs/testing/`: the parser in the USB Tree and the DOS tool with the golden images above; on the emulators, an export read on each host with a keyboard and a stick, compared with the host's own sink (`E9h`, COM1 or `DbgPrint`) for the same run; each reading called an emulator's reading, and single where it is single.

## 8. What changes, once agreed and built

- `src/include/rdcuhost.h`: the four entries, `RdcuLogRead` restated, the cursor and the ask, the kinds and flags; a minor version; `tests/compile`'s dummy host and calls.
- `src/common`: the text ring and the export (a file of their own, a proposed name `usblogx.c`); `usbutil.c`'s two sinks, a region each, with this record.
- The xHCI core: its part function, reading the notes, the log state and the counters; no change to `xhci_log.c` under question 88 (a).
- `tests/host`: the suites of section 7.
- rdc-usb-windows and rdc-usb-dos: each host's change of section 3.8, by records of their own.

## 9. Step 1: the text ring and the export's embedding part

Built on branch `wt/next6`, ahead of record 0034's move (question 986). What it holds, and what it leaves.

**Built.**

- `src/include/rdcuhost.h` at 0.9: `RdcuLogSetup`, `RdcuLogPut`, `RdcuLogExport` and `RdcuLogClear` declared, `RdcuLogRead` restated with its `form`, the cursor (`RDCU_LOG_CURSOR`) and the ask (`RDCU_LOG_ASK`) of section 3.4, and the image's numbers of section 3.2 as names: the magic, the header's and an entry's words by index, the header's and an entry's flags, the kinds, the export's counts, the modes, the clear's bits and the two forms. The flags' values are this step's (section 3.2 names them and gives none). `tests/compile/contract_host.c` asserts the minor, the cursor's 16 bytes, the ask's 32 bytes on x86 and 48 on amd64 with two of its offsets, and the image's fixed numbers, and calls each entry.
- `src/common/usblogx.c` (`usblogx.h`), written here: the text ring and its protocol, the export with its two embedding sections (`TEXT`, `EXPORT_COUNTS`), the clear and both forms of `RdcuLogRead`. It calls no service but `RdcuSvcAtomicXchg`, `RdcuSvcAtomicAdd` (a refusal's count, as section 3.4 has it) and `RdcuSvcClockMs`.
- `src/common/usbutil.c`: `UsbLogTap`, 0 as the image loads, and a call of it before each of the two `OsLogStr` calls (three regions of `scripts/arrival-usbnt/permitted-src.json`, the manifest's row brought up to date; question 985).
- `tests/host/test_logx.c` (section 7's cases this step can reach; `docs/testing/log-text-ring.md`).

**How it reads the record where the record leaves a detail open.** A text not ending in LF is given one, which counts in its length and ends its record; each LF inside a text ends a record of its own, so that the records are the LF-ended pieces the walks count. A second `RdcuLogSetup` is refused with `RDCU_E_BUSY`. With no ring the image has no `TEXT` entry, only the counts' entry, and `NO_TEXT_RING`. `Lost` is 0 in an answer given without a cursor. In mode 0 an empty selection is answered at once whatever the walk read, its start being `W1` (section 3.4, "That holds when the walk read no byte (the start is `T1` or `W1`)"). The text's room is the space after the directory rounded down to a multiple of 4, so that its padding fits. `NeededBytes` counts the text from the record a whole answer would start at: all held in modes 0 and 2, from the cursor's record in mode 1; with the text answered `BUSY`, when nothing of it could be read, it takes the whole ring's size for the text, an upper bound. A clear is taken as lying in a cursor's gap (`CLEARED`) only while fewer than 2^31 records have been accepted since it, the horizon of section 3.3, so that an old clear is not read, modulo 2^32, as one after a cursor. The header's `Core` word is written as `RDCU_CONTRACT_VERSION`, which `RdcuCoreVersion` answers (`rdcuhost.h`); the front that defines that entry is record 0056's step 5. "Refused before set-up" counts a host's `RdcuLogPut`; a line of the shared layer's made before the host sets `UsbLogTap` never reaches the ring and is not counted.

**What it leaves.**

- The controllers' sections (`CTL_IDENT`, `XHCI_NOTES`, `XHCI_LOG_STATE`, `XHCI_COUNTERS`), the xHCI core's part function, the notes' drain and its record numbers (question 88), the verbosity ladder (question 91): with record 0034's move, as section 4 says. Until then an ask or a clear of the notes that names a controller is answered `RDCU_E_NOT_SUPPLIED` (question 987).
- Each host's door (section 3.8), by records of rdc-usb-windows and rdc-usb-dos.
- Of section 7: the xHCI98 notes' cases, the counters' cases, and "Contexts and locks", whose fake failure of an export in interrupt context and record of two controller locks need the controller part; `RdcuLogExport` calls only services the fake allows in every context, so the fake cannot see the context the entry was called in.

### 9.1 Questions of step 1

Decided under the maintainers' standing instruction (maintainers: "If agent raises a question or you need to make a decision, you may take the recommended option and consult [an independent review] with it."), the recommended option of each, not the maintainers' own choice; an independent review to check them. The words in brackets stand in for a name in the instruction as given.

- **985. How the shared layer's lines reach the ring** (section 3.1): (a) a pointer of `usbutil.c`, `UsbLogTap`, 0 as the image loads, which a host that has the shared layer sets to `RdcuLogPut` after `RdcuLogSetup` and before its first line; `usbutil.c` and `usblogx.c` name nothing of each other (recommended: an image that does not take the ring links and builds as it does now, needs no atomic service it does not already define, and an image of the contract's cores alone may take the ring without the shared layer); (b) `usbutil.c` calls the ring's put itself (every image that links the shared layer must then link `usblogx.c` and define `RdcuSvcAtomicXchg` and `RdcuSvcAtomicAdd` at once); (c) `RdcuLogSetup` sets the pointer (`usblogx.c` then needs `usbutil.c` in every image). Decided as (a).
- **986. When the code is built** (section 4): (a) the text ring, the export's embedding sections, the clear and `RdcuLogRead` now, as step 1; the controllers' part with or after record 0034's move (recommended: section 4's dependency is the controllers' part's, the text ring depends on neither record, and the DOS and NT hosts' text answers, rdc-usb-dos's question 191 (b) among them, rest on it alone); (b) the whole record after record 0034, as its header said. Decided as (a); the header now says so.
- **987. An ask that names a controller before any core gives a part** (section 3.2): (a) `RdcuLogExport` and a clear of the notes answer `RDCU_E_NOT_SUPPLIED`, nothing written or cleared, until the xHCI core's part lands (recommended: no reader is told that a controller has no sections when it will have some; no host names one yet, the WDM and NT doors coming with that part); (b) the controllers served with no sections, as section 3.2 says of a core with no part. Decided as (a).
- **988. How a read finds its start and keeps what survived** (section 3.4, steps 2, 4 and 5): (a) the start record found walking the LFs back from `W1`, so that the walk reads no byte below the LF before the start (and none at all at `T1` or `W1`); the second look reads `T2` and `F2` with `W2` and the clears; a copy whose front fell below `T2` keeps its records from `T2` on, numbered from `F2`, the records before counted in `Lost` against a cursor held (section 3.3: none with no cursor, a cursor of another epoch or one ahead of the log), and one that ends at or before `T2` is discarded (recommended: the record's step 5 drops the front up to `W2 - S` and then the rest of the record it cut, but the LFs below `W2 - S` were overwritten while they were read, so the number of the first record kept cannot be found from the copy, while `F2` is the ring's own count of the record at `T2`; a walk from `T1` reads the oldest bytes held, so that with a full ring any writer between the looks would discard every read from a cursor past the oldest held record); (b) as section 3.4 is written. Decided as (a). What it keeps of section 3.4: the two looks, the bounded tries, the discards and their limit, the 64-bit positions, the clear's check, and the walk's check against `W2 - S`.
