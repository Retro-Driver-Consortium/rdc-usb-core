# 0030: the xHCI candidate's direct calls behind the contract, and how an adaptation of an arrived file is checked

Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). Its three questions (56 to 58) decided under the maintainers' standing instruction, each by its recommended option with [an independent review] agreeing, not by the maintainers' own choice ("Decided" below). Written before its code. Roadmap task 4.3, its second half (the 17 direct calls); its first half, `xhci_compat.h` replaced by a types header of this repository's own, is record 0026's header and a later step.

## Decided

Under the maintainers' standing instruction (maintainers: "If agent raises a question or you need to make a decision, you may take the recommended option and consult [an independent review] with it."): for each question the recommended option was taken, and [an independent review] agreed. The words in brackets stand in for a name in the instruction as given.

- Question 56, how an adaptation of an arrived file is checked: (a) the second list, `scripts/arrival/permitted-adapt.json` (section 2).
- Question 57, the controller lock: (a) `RdcuSvcCtlLock` and `RdcuSvcCtlUnlock` on the core's host handle, the token kept in the core's state while the lock is held (section 4). The review's condition for building it: the `KIRQL` output the acquire keeps for its callers is initialised by the acquire, since each caller passes it by value to the release.
- Question 58, the test build's live channel: (a) split, the line builder in the core, the emission and the context word through two calls to the host (section 5).

## 1. Why

Record 0002, section 2.3 counts 17 direct calls of the operating system in xHCI98's core files, in four files: `xhci_cmd.c` 4 (`KeAcquireSpinLock`, `KeReleaseSpinLock`, `InterlockedIncrement` twice), `xhci_dbg.c` 7 (`KeRaiseIrql`, `KeLowerIrql`, `InterlockedExchange`, `InterlockedIncrement`, `WRITE_PORT_UCHAR`, `DbgPrint`, `KeGetCurrentIrql`), `xhci_init.c` 2 (`KeStallExecutionProcessor`), `xhci_pci.c` 4 (`READ_REGISTER_ULONG`, `WRITE_REGISTER_ULONG`, `KeStallExecutionProcessor` twice). Task 4.3 moves them behind the contract (`src/include/rdcuhost.h`). One more came in with the quirks' move: `xhci_quirkctl.c` stalls 50 us between the ASMedia write's reads through the kit's stall, "`RdcuSvcStall`'s interim form" (record 0025, section 3, item 1).

These are the first changes of code, beyond the arrival's names, to files that arrived whole in `candidate/xhci98` (task 0.10). Until now every change there was either an arrival change (`scripts/arrival/permitted-differences.json`, which `AGENTS.md` reserves for the arrival: "the comparison accepts those entries and nothing else") or a move from the bus driver's files (`scripts/arrival/hcd-ranges.json`). Phase 4 adapts the arrived files in place, so the check needs a place for an adaptation that is neither.

## 2. How an adaptation of an arrived file is checked

**Decided (question 56):** a second file of permitted changes, `scripts/arrival/permitted-adapt.json`, named by the plan (`candidate-xhci98.json`, key `permitted_adaptations`), in the form of `permitted-differences.json`: regions (a C file's source lines pinned by the SHA-1 of their text and the text that replaces them, applied before the map) and entries (a token-for-token swap in C, one whole code line in a script), each with its reason and, in addition, its design record (`record`, required). `strip_compare.py` reads both files and applies them as one list: a region of one may not overlap a region of the other, and an entry of either is held to its count. Its summary line counts the adaptations apart from the arrival's changes. Its self-test plants an adaptation without a record and one overlapping an arrival region, each of which must fail, and one made as listed, which must pass.

Why apart: the arrival's list says what the arrival changed and stays that; the adaptations' list is Phase 4's record of every code change made to the arrived text, file by file, each tied to the record that decided it, and it grows until the files move into `src/xhci` (task 4.2), where `scripts/arrival-usbnt/ranges.py`'s form or a plan of `src/`'s copies takes over, as `permitted-src.json` holds the changes made to WINUSB 1.4's copies under `src/`.

The options weighed (question 56, decided: (a)): (a) the second file, chosen; (b) the adaptations as further regions of `permitted-differences.json`, their reasons naming the record, with `AGENTS.md`'s sentence widened; (c) each adapted file taken out of `ARRIVAL.tsv` and made from source ranges by a map, as the bus driver's moved files are.

A file a move made from ranges (`xhci_quirkctl.c` here) is changed as before, by an edit of `hcd-ranges.json` with its reason.

## 3. What each call becomes

| Site | Today | Becomes | Note |
|---|---|---|---|
| `xhci_init.c`, after the HCRST write | `KeStallExecutionProcessor(1000)` | `RdcuSvcStall(1000)` | Any context; the hard 1 ms floor of the Intel erratum stays a busy-wait |
| `xhci_init.c`, the AMD halt delay | `KeStallExecutionProcessor(XHCI_HALT_DELAY_US)` | `RdcuSvcStall(XHCI_HALT_DELAY_US)` | 1,500 us |
| `xhci_pci.c`, `XhciWaitForBits` and `XhciDelayMs` | `KeStallExecutionProcessor(XHCI_STALL_STEP_US)`, twice | `RdcuSvcStall(XHCI_STALL_STEP_US)` | 20 us steps: at most 500 in the register wait; in the delay, the form taken below passive level (the in-place recovery's deferred run) |
| `xhci_pci.c`, `XhciRead32` | `READ_REGISTER_ULONG` on `ResourceBase + barOffset` | `RdcuSvcRegRead32((volatile void *)ext->ResourceBase, barOffset)` | The BAR's mapping, an address held as an integer (`ULONG_PTR`), is the contract's register window |
| `xhci_pci.c`, `XhciWrite32` | `WRITE_REGISTER_ULONG` | `RdcuSvcRegWrite32((volatile void *)ext->ResourceBase, barOffset, value)` | |
| `xhci_cmd.c`, the start epoch | `InterlockedIncrement(&xhciStartEpoch)`, twice, on a `LONG` | `RdcuSvcAtomicAdd(&xhciStartEpoch, 1)`, the counter an `RDCU_U32`, the local `epoch` too | The add of +1 returns the new value, as the increment did (record 0025, section 6); the skip of 0 at the wrap is unchanged |
| `xhci_quirkctl.c`, the ASMedia stall | `KeStallExecutionProcessor(HCD_QK_ASM_WAIT_US)` and its declaration for the build host | `RdcuSvcStall(HCD_QK_ASM_WAIT_US)`, the declaration gone | Edits of `hcd-ranges.json` |
| `xhci_cmd.c`, the controller lock | `KeAcquireSpinLock` and `KeReleaseSpinLock` on `HcdSvcControllerLock(ext)` | Not in this step: question 57 | |
| `xhci_dbg.c`, the test build's live channel | the seven calls | Not in this step: question 58 | |

Each changed arrived file includes `rdcuhost.h` (`xhci_core.h` already does). The calls the contract states for any context (the stall, the register accessors, the atomic add) are called where the source called the kit's, so no context changes.

**The Windows host's side** (rdc-usb-windows `src/wdm`): `rdcu_hcd_svc.c` gives `RdcuSvcStall` (the kit's `KeStallExecutionProcessor`) and `RdcuSvcRegRead32` and `RdcuSvcRegWrite32` as functions, the form the contract takes when `RDCU_REG_INLINE` is not defined, their bodies the kit's `READ_REGISTER_ULONG` and `WRITE_REGISTER_ULONG`. So the driver's imports stay the same, and the accessors keep the kit's ordering (on amd64 the kit's accessors carry a barrier that a plain volatile access does not); the cost is one call more per register access. The NT 3.1 to 4.0 driver and the Windows 95 VxD do not build `candidate/xhci98` and are not touched.

**The build host's suites:** `test/test_cmd.c` includes `xhci_cmd.c` and `xhci_init.c` and answers their outward calls; its stand-ins for the increment and the stall become stand-ins for `RdcuSvcAtomicAdd` and `RdcuSvcStall` (adaptations of the suite, with this record), and the runner's include path gains `src/include` (an adaptation of `test/run-host-tests.cmd`). No suite compiles `xhci_pci.c`.

## 4. The controller lock (question 57)

`XhciControllerLockAcquire(ext, &oldIrql)` and `XhciControllerLockRelease(ext, oldIrql)` are the lock's one spelling for the arrived files and for every moved file (the interim form the executor's move kept, rdc-usb-windows's executor note, section 13.1, "Staging"); their callers hold a `KIRQL` local. The contract's lock is `RdcuSvcCtlLock(host)`, returning an `RDCU_TOKEN` for `RdcuSvcCtlUnlock`. Options:

- (a) The two functions call the contract's lock on the core's host handle (`XhciCoreFromExt(ext)->Host`) and keep the token in the core's state while the lock is held: written after the acquire, read before the release, which the lock itself makes safe, since it is never taken twice at once (rdcuhost.h: never two controller locks, never nested). The callers' `KIRQL` locals stay as dead values until the types step retires them. Few edits; any host's token fits.
- (b) Every caller takes an `RDCU_TOKEN` local now (some hundreds of sites in arrived and moved files), the functions' parameters changing with them: the end form at once, the largest edit.
- (c) The lock stays the kit's spin lock through the interim seam until the types step (`xhci_compat.h` replaced) retires `KIRQL`, then (b).

Recommended: (a). Decided: (a) (question 57; "Decided" above).

## 5. The test build's live channel (question 58)

`xhci_dbg.c` is built only with `DBG` and `XHCI_DBG_LIVE` (the qemu flavour): it builds the trace lines and writes each to port 0xE9 (with `XHCI_DBG_E9`) and to the kernel debugger (`DbgPrint`), with the line flag taken under interrupts masked (`KeRaiseIrql(HIGH_LEVEL)` and the interlocked exchange and increment on amd64; on x86, arrived inline assembly: `pushfd` and `cli`, `xchg` and `lock xadd`) and the current IRQL printed in each line. Options:

- (a) Split: the line builder stays in the core; the emission (the port line with its mask and flag, the debugger print) and the IRQL query become two calls to the host (a line sink and a context word), which the Windows host gives from this code, moved to rdc-usb-windows by ranges as the bus driver's moves were. Another host gives its own sink (DOS: its log; the build host: the suite's sink, as today).
- (b) Mapped onto the contract as it stands: the debugger print as `RdcuSvcLogLine`, the port writes as `RdcuSvcIoOut8(0xE9, ...)`, the IRQL left out (record 0006's G6, no context query, is agreed under the maintainers' blanket decision (maintainers: "Existing and future")); the mask has no contract service, so the line flag would spin unmasked.
- (c) `xhci_dbg.c` left out of the core's build on every host but the Windows test build, as the Vista message-interrupt files are carried (`candidate/xhci98/README.md`), until the log's single export (task 2.11) replaces it.

Recommended: (a). Decided: (a) (question 58; "Decided" above).

## 6. What stays

Every value, bound and order: the 1 ms after HCRST, the 1,500 us halt delay, the 20 us steps of the waits, the 50 us ASMedia stall, the epoch's skip of 0. No setting, default or log line changes. The register accessors are called with the same window and offsets. The contract (`src/include`) does not change: every service used here is declared in it already (version 0.3).

## 7. How it is tested

- `strip_compare.py --self-test` with the new cases; `strip_compare.py`, `ranges.py check --map scripts/arrival/hcd-ranges.json`, `find_citations.py` over the changed files: 0 differences, 0 failures, 0 citations.
- The changed files and `xhci_quirkctl.c` compiled alone as host units in the four variants of the executor's move; the candidate's host suites (MSVC 6.0 and the WDK 7.1 amd64 legs), `test_cmd` among them; `scripts/build.ps1`, the whole build.
- rdc-usb-windows: the arrival check and its self-tests, the four images built, their imports the same as before, the text, import and settings checks, its host suites; one emulator reading of Windows 98 SE (the start, a stick's arrival and copies, the unplug), single.

## 8. The second step: the controller lock and the live channel, as decided

Written before its code, from questions 57 and 58 as decided. The values, bounds and orders of section 6 stay.

**The controller lock** (question 57 (a)). `XhciControllerLockAcquire(ext, &oldIrql)` finds the core's state from the extension it is given (`XhciCoreFromExt`; every extension the lock is taken for is the one embedded in `XHCI_CORE`), calls `RdcuSvcCtlLock` on the core's host handle (`XHCI_CORE.Host`) and keeps the token it returns in a new field of the core's state, `CtlLockToken`, written after the acquire; it then writes 0 to the caller's `KIRQL`, the placeholder the review asked to be initialised, since each caller still passes it by value to the release. `XhciControllerLockRelease(ext, oldIrql)` reads the token from the core's state and calls `RdcuSvcCtlUnlock` with it; the placeholder is not used. The token is safe in shared state because the lock is never taken twice at once: the field is written only by the holder after the acquire and read only by the holder before the release. Every one of the 322 functions that take the lock (rdc-usb-core's candidate and rdc-usb-windows's `src/wdm`) was read for its `KIRQL`: none uses it but to pass it to the release, directly or through a helper that releases (`hcdLeftClearRelease`), so the placeholder changes nothing they do. The field is an edit of `XHCI_CORE`'s opening in `hcd-ranges.json`.

The Windows host gives `RdcuSvcCtlLock` and `RdcuSvcCtlUnlock` on the controller's spin lock (`HCD_CONTROLLER.ControllerLock`, the host handle being the controller): the kit's acquire, its old IRQL returned as the token, and the kit's release with it. So the IRQL each release returns to is the one its acquire found, as before.

The build host's suite `test_cmd` keeps its extension inside an `XHCI_CORE` (an adaptation of the suite), and its stand-ins for the kit's spin lock become stand-ins for `RdcuSvcCtlLock` and `RdcuSvcCtlUnlock`, counting acquires and nesting as before.

**The live channel** (question 58 (a)). `xhci_dbg.c` keeps the line builder: the prefix, the continuation, the hexadecimal fields, the four entries. Its emission and its context word become two calls to the host, declared in `xhci_dbg.h` under `XHCI_DBG_TRACE`: `HcdDbgEmit(line, len)`, one finished line, and `HcdDbgContext()`, the word the line shows as its IRQL. The build host's suite keeps its own sink as before, and `XHCI_DBG_NO_IRQL` keeps 0xFF. What goes to the host, as regions of `permitted-adapt.json` that delete it here: the port 0xE9 machinery whole (the `#error` checks of the two defines, `XHCI_DBG_E9_NOEXEC`'s gate, the line flag with its mask, exchange and increment on x86 and amd64, the port byte and line writers) and the debugger print. The Windows host carries that text into `rdcu_hcd_log.c`, the log's host file, as one region of its arrival check whose reason names its source (xHCI98's `src/xhci_dbg.c`, the commit above), with the two calls: the port line under `XHCI_DBG_E9` followed by the debugger print, in that order, and the current IRQL. So the Windows test build's lines, its imports (`WRITE_PORT_UCHAR`, `DbgPrint`, `KeGetCurrentIrql`) and its port output stay as they were; a host without the channel gives its own sink.

**How it is tested**, as section 7, with: the core's files that take the lock compiled alone where they compile as host units; `test_cmd` and `test_dbg` among the host suites; the Windows test build's trace read on Windows 98 SE (the debug console carries the port lines).
