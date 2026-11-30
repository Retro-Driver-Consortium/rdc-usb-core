# The interim xHCI core on the contract: record 0056, step 7x

The readings of design record 0056's step 7x (section 7, "Step 7x as built"; questions 1248 to 1252; roadmap tasks 2.3 to 2.5) on branch `wt/step7x`: the contract build of `src/xhci-interim/hcxhci.c` and its table `RdcuCoreXhci`, and its host test `tests/host/test_xhci_ct.c`, the core through its table on the fake host of the contract with a register model of the controller and of its command and event rings, the host's halt on a second thread. The code is that of `a04dc9b` and the test that of `2bb1810`, after batch 17's staging (`b10cc7f`, with step 7's rest and record 0060's steps 2a and 2b) was merged in. Every reading below was made on the build host: GCC 32-bit under WSL, MSVC 6.0 and Open Watcom 2 from local copies of the kits, each compiler called by its path with the flags `scripts/test-usb.ps1` gives a contract suite (`-nologo -W3`; `-zq -w3 -bt=nt`; `RDCU_ON_CONTRACT`). `scripts/test-usb.ps1`, `scripts/build-usb.ps1`, `tests/compile/build-contract.ps1` and a whole `scripts/objcompare.py --base-rev` were not run here: they are the batch's whole build. No host runs the core on the contract yet: host-only, not visible in a guest.

| Reading | Result |
|---|---|
| `test_xhci_ct` with GCC 32-bit, the form `tests/host/README.md` gives (`-m32 -std=c89 -pedantic -Wall -Wextra`, `RDCU_ON_CONTRACT`) | `382 checks, 0 failures`; no warning |
| `test_xhci_ct` with MSVC 6.0 and with Open Watcom 2 | each: compiled with 0 warnings, linked, `382 checks, 0 failures`; `test_fakehost` with each, `all 2578 checks passed` |
| The seam build's preprocessed text of `hcxhci.c` (`gcc -E -P`, empty lines dropped), 32-bit and 64-bit, against `5ebca1e` | the same: 2,519 lines each way at each width |
| The seam build's object of `hcxhci.c` with the four kits of section 7 (nt4: MSVC 6.0 with the NT 4.0 DDK; w2k: MSVC 6.0 with the Windows 2000 DDK; wdk71: WDK 7.1 for amd64; ow: Open Watcom 2), each with `scripts/build-usb.ps1`'s flags and include order, at `5ebca1e` and at `a04dc9b`, compared by `scripts/objcompare.py`'s own comparison (`compare_dirs`), the one unit under `src/` the branch changes | `1 units, 4 kits (nt4 w2k wdk71 ow): 4 objects the same, 0 differences`; each compile 0 warnings |
| The same comparison planted with a difference: `hcxhci.c` of `abbc7c9`, two changes of its own before `5ebca1e`, against the branch | `0 objects the same, 4 differences`: the comparison sees a change of code on each kit |
| Forty-three altered copies of `hcxhci.c` (below), each with `test_xhci_ct.c` as committed with this record, with GCC 32-bit, MSVC 6.0 and Open Watcom 2 | each fails with each compiler: thirty-eight with a count of failed checks, three by the test's own stop at a wait the cancel word ended that never ends (exit 2), two by a fault of the program |
| `scripts/arrival-usbnt/arrival.py check --plan scripts/arrival-usbnt/src-usbnt.json` | 7 files, 76,261 code tokens and 485 permitted regions applied (this lane's three new regions in its fragment, gathered by the check), 0 differences; `hcxhci.c`'s regions 124 (99 at `5ebca1e`), its row's count of regions and its records brought up to it, its row of `src/ARRIVAL-usbnt.tsv` refreshed by `scripts/refresh-arrival-sha.ps1` |
| `scripts/arrival-usbnt/ranges.py check` | source part: 3 files, 52 ranges, 229 edits, 0 failures; `usbxfer.c`, `usbenum.c`, `usbclass.c`, `usbdisc.c`, `usbnt.h`, `usbos.h` 0 differences |
| `scripts/check-rules.py` | 181 files under `src/`, no operating-system header or name, no controller reaching into another; `<stdarg.h>` in `usbhsvc.h` pending, as before (question 510) |
| `scripts/check-text.ps1`, `scripts/check-lists.ps1` | ASCII with CRLF endings, 673 files; 74 ticked tasks, every summary sentence agrees |

## The cases

`test_xhci_ct.c`'s 382 checks, by case; each ends with no call the contract forbids recorded by the fake host, but the last part of the halt's case, a turn past the halt's bound, where the halt's one notice of memory kept, made by a call nested in the test's thread while it holds the controller lock, reads as made with it held, and that one alone:

- **The create and the destroy.** `XHC` made, not started, `XHCP` reading no state; the table named by the head, its device layer's members the shared layer's, `DevSelectAlt` and `DevReset` among them (step 7's rest); nothing written, no DMA memory; the destroy frees all; a create whose Nth allocation is refused, for each N up to the first that succeeds, leaves nothing.
- **Two starts.** The host's steps in order, HCRST written after the first, Run/Stop set before the second, the ports powered after it; the stop proven; the release gives back every page and keeps `XHC`; a second start with `CmdLeft`, `Fence`, `Abandon`, `HciVersion`, `ScratchSize`, `PollWant` and `BmeOn` poisoned: the poison in `CmdLeft`, `Fence`, `Abandon`, `HciVersion` and `ScratchSize` still read at the reset's first exchange, both of `HostHalt` and `CtlWriters` exchanged with the lock held, no second hold before the started word, the row reset.
- **A step refused.** Before the reset: the host's status answered, no HCRST, Run/Stop never set, halted, not kept. Before the enable: the host's status, Run/Stop set once and cleared again before bus mastering went off, off at the end, not kept.
- **A start refused at the capability registers** reading all ones: answered as gone, nothing written, not started, not entered, not kept.
- **The start's class B sleeps** with the cancel word set as one begins: the firmware's wait, the wait after HCRST and the ports' power-on wait (stopping), each answered `USB_ERR_ABORTED`'s status, no sleep after it, nothing written after the cancel but the failed start's halt, halted and not kept; the take-over's wait, gone and stopping, the take-over's answer kept and returned, OS Owned written once and the firmware's semaphore never forced, no further write of the take-over or the start after the cancel, the failed start's stop then halting the controller.
- **A port's reset** whose first sleep the cancel word ends: `USB_ERR_ABORTED`, the port written once, nothing after the cancel; the stop's halt proven.
- **A command's wait cancelled** after 50 ms: -1, sooner than the 2,000 ms time-out, `CmdLeft` set, `CmdBusy` kept and the command still queued, no abort written; the next command refused with no doorbell; the late completion taken by the poll; a command after it still refused; the stop proven and the release giving back every page and all memory. A wait cancelled after 3 ms on Enable Slot: -1, `CmdLeft`, `CmdBusy`; the stop with it still queued, the release giving back everything.
- **The abort's class P sleeps** with the cancel word set as Command Abort is written: a ring that never stops: the controller failed after the time-out and the abort's whole bound of 5,000 ms, in at least 45,000 stalls of 100 us; a ring that stops after 30 ms: not failed, between 290 and 999 stalls of 100 us.
- **The endpoint's stop** of a bulk pipe with a transfer in flight: one Stop Endpoint and one Set TR Dequeue Pointer, a deferred run made after the run that took the stop's completion and before the second command, a kick asked, no USBSTS read from work, the wait ended before its bound; the transfer ended by the stop as aborted, once.
- **The retirement, proven,** with a contiguous transfer and a client's request on client pages in flight: the ring's owners cleared and its count 0, the pipe still naming it, nothing held; both ended as aborted at the release; every page given back, all freed.
- **The retirement, not proven** (the halt never seen): the memory kept and told once, the ring kept and named by no pipe, the slot still in the table; the client's request held kept, not on `Held`, told kept at the release; the contiguous one ended as aborted; nothing freed by the closes, the release or the destroy.
- **The core's fence**, a removed controller cancelled with the host refusing to turn its bus mastering off: the host asked once; the client's request held kept, the core's own transfer on pages on `Held`, the contiguous one left on the pipe; no register written; then the stop of a controller gone, its fence done: not proven, the stop's fence asked; the contiguous one and the core's own ended as aborted, the latter by the fenced retirement, `Held` empty; the client's request told kept.
- **A host system error whose halt is not seen:** failed and kept; the contiguous transfer ended with `USB_ERR_IO`, the client's request held kept, the core's own on `Held`; the stop not proven; the client's request told kept, the core's own never ended.
- **The halt and the turns.** Each started with interrupts switched on, the halt beside the delivery's switches after the start, never beside the start (`rdcuhost.h`). Halted: Run/Stop and Interrupter Enable clear, the mark set; the switch off with Interrupter Enable left set: one write that clears it with Run/Stop, Run/Stop never set again; the switch on refused, nothing written. The switch moved to polling, then the halt begun on the second thread inside the switch-on turn, at its read of USBCMD: it waits for the turn (a stall of 10 us at least), is proven, and Run/Stop reads clear at the end, not kept. The halt run before the switch-on turn's count: proven, the switch refused, no write of Run/Stop or Interrupter Enable after the halt began. A turn past the halt's bound (the halt run inside the switch-on turn): not proven after 100 stalls of 10 us, the memory kept and told once for the run, the stop not proven.
- **An endpoint's stop left to the ring** (Stop Endpoint's wait ended by the cancel word after 5 ms), a contiguous transfer, a client's request on client pages and the core's own on pages in flight: `CmdLeft` set, one doorbell and no Set TR Dequeue Pointer; the client's request held kept, the core's own on `Held`, both still busy, the contiguous one left on the pipe; a deferred run ends neither of those on pages; the pipe's reset refused with `USB_ERR_NODEV`; at a stop not proven the contiguous one ends as aborted, the two on pages never end, the client's is told kept.
- **What a command left to the ring keeps.** Address Device left, a bulk pipe opened before it: an update and a second open refused (`USB_ERR_IO`, `USB_ERR_NODEV`) before either writes, the input context the left command may read unchanged through them and the close; the pipe's close keeps its endpoint in the slot naming no pipe, the device's release keeps the slot in the table, the device gone from it; Configure Endpoint left at a pipe's open: the open fails, the endpoint kept naming no pipe and the pipe naming none, its storage then overwritten and freed by the caller, the device's release keeping the slot and the endpoint; the stop proven, the release frees every page and all memory; the stop not proven, pages still held and the slot still in the table after the release.
- **A start refused at the capability registers after a whole run:** nothing written, the PCI Command register as the earlier run left it.
- **An isochronous pipe's stop left to the ring**, a client's request and the core's own on pages in flight: both held (the client's kept, the core's own on `Held`); a Transfer Event at each one's last TRB, taken by a deferred run, ends neither; at a stop not proven, never ended.
- **A stream open whose Configure Endpoint wait the cancel word ends:** `USB_ERR_IO`, the stream array and both stream rings kept on the endpoint, the two child pipes named by none and naming none; the stop proven, the release frees every page and all memory.
- **A pipe's close whose own drop (Configure Endpoint) is left to the ring**, the pipe open and empty: the endpoint and its ring kept in the slot, naming no pipe; the stop proven, the release frees every page and all memory; the stop not proven, the slot, the endpoint and its ring kept after the release.
- **Set TR Dequeue Pointer left to the ring** after an answered Stop Endpoint (the model leaves that command alone queued): a bulk pipe's cancel holds the client's request and leaves the contiguous one on the pipe, the ring's count of TRBs held unchanged, the contiguous transfer still owning its TRBs and the held one owning none; a stream's cancel rings no slot's doorbell; the default pipe's reset answers `USB_ERR_NODEV`; in each, Stop Endpoint answered once and the command left; the stop proven, every page given back.
- **A bandwidth refusal of Configure Endpoint** (the model answering it with the completion code set): Bandwidth Error (8) and Secondary Bandwidth Error (35) answered `USB_ERR_NOBW`, any other refusal (17) `USB_ERR_IO`, the endpoint orphaned each time, the open after them succeeding; the contract names `RDCU_E_NOBW` for a periodic endpoint that does not fit (`rdcuhost.h`, `RdcuPipeOpen`), and the select's reservations take the same answer from the open.
- **The table's log members**: `LogEntries` 0, `LogPart` and `LogClear` `RDCU_NULL`, the core having no part of the log's export.

## The altered copies

Each a change of one place of `hcxhci.c`, built with `test_xhci_ct.c` in place of the file (the test's `XHCI_CT_SRC`); the same result with each of the three compilers:

| Altered copy | Result |
|---|---|
| the cancelled wait read as a completion (its return dropped, the code read) | 8 failed checks |
| the poll kept: `UsbPollOne` from work in place of `XhciPollWait` | 3 failed checks |
| the next command not refused | 3 failed checks |
| `CmdLeft` not set | a fault of the program |
| the release refusing a busy command ring | 5 failed checks |
| a kick without the wait | 1 failed check |
| the deferred member not setting the event | 1 failed check |
| the firmware's wait not abandoned | a cancelled sleep that never ends (exit 2) |
| the port reset's first sleep not abandoned | a cancelled sleep that never ends (exit 2) |
| the take-over's answer dropped by the start | 1 failed check |
| the abort's class P sleep returning | 4 failed checks |
| the abort's class P sleep with no stall | a cancelled sleep that never ends (exit 2) |
| the row reset before the lock | 2 failed checks |
| `CmdLeft` left out of the row | 1 failed check |
| `XHCP` with no started word | 3 failed checks |
| the step before the enable refused with no halt first | 1 failed check |
| the proven retirement keeping the ring's owners | 1 failed check |
| the proven retirement not ending `Held` | 1 failed check |
| `XhciFailPipe` holding a client's request on `Held` | 2 failed checks |
| `XhciFence` holding a client's request on `Held` | 2 failed checks |
| the halt not waiting for the turns | 8 failed checks |
| the halt's mark not published | 4 failed checks |
| the switch-on turn not counted | 10 failed checks |
| the mark read before the count | 2 failed checks |
| an endpoint's stop left: its transfers on pages not held | 5 failed checks |
| a reset after a stop left not refused | 1 failed check |
| a device's release freeing its slot with a command left | 5 failed checks |
| a pipe's close freeing its endpoint when its own drop is left | 3 failed checks |
| a failed open leaving its endpoint naming the pipe | 2 failed checks |
| the release refusing the slots a command left kept | 4 failed checks |
| the release leaving the start's claim on bus mastering | 1 failed check |
| held transfers still named by the ring's owners | 3 failed checks |
| an update writing the input context with a command left | 1 failed check |
| an open making a ring again with a command left | 1 failed check |
| a stream open whose command is left freeing its array and rings | a fault of the program |
| Set TR Dequeue Pointer left: the ring's owners cleared | 2 failed checks |
| Set TR Dequeue Pointer left: the ring's count alone set to 0 | 1 failed check |
| Set TR Dequeue Pointer left: the ring's owners alone cleared | 1 failed check |
| Set TR Dequeue Pointer left: the cancel going on to the streams' doorbells | 3 failed checks |
| Set TR Dequeue Pointer left: the default pipe's reset answering success | 1 failed check |
| a bandwidth refusal (35) answered `USB_ERR_IO` | 1 failed check |
| the switch off, refused, writing nothing | 1 failed check |
| the switch off, refused, setting Run/Stop | 2 failed checks |
| the table's `DevSelectAlt` left `RDCU_NULL` (step 7's rest; GCC 32-bit alone) | 1 failed check |

The cancel's first test of `CmdLeft` (after the stop) alone removed is no altered copy either, for the same reason: the test after `SkipRing` holds the same transfers. The close's first test of `CmdLeft` alone removed is no altered copy here: `ConfigureEp` then refuses before it writes and the test after it keeps the endpoint, so that no case can fail it; with the test after it removed the copy is caught (above).

The seam's suites of the interim core, `test_xhci_gaps.c` and `test_xhci_stop.c`, are unchanged (question 1252); the seam build's text and objects being the same, they were not run again for this step.
