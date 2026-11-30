# The zero-length packet made by each controller core (record 0045, section 2)

What was run for design record 0045, section 2 (roadmap task 3.32; rdc-usb-class-drivers' proposal P7) on branch `wt/zlp`, from `dev` at `30bc4d2`, and what was read. Host tests, compiles and checks on the build host. No harness configuration, no guest and no physical machine were run: what a reading in QEMU would need is under "Not read".

Record 0045 is agreed under the maintainers' blanket decision (maintainers: "Existing and future"): its questions 210 to 221 were decided under the maintainers' standing instruction, the independent review agreeing, 213, 218 and 220 as revised to its findings and the revisions agreed by its second reading, and the review at its merge found no remaining defect. Its code was written on that basis.

## What changed

- `src/include/usbnt.h`: `USB_XFER.ZeroPacket` in the place of the first byte of `Pad` (`Pad[2]` now `Pad[1]`), and `UsbXferZlp(X)`, a macro: TRUE when `ZeroPacket` is set on a bulk or interrupt pipe of direction OUT, `Length` not 0 and a whole number of `MaxPacket`; FALSE elsewhere, a `MaxPacket` of 0 included (questions 370 and 371). Two edits of `scripts/arrival-usbnt/ranges.json`.
- UHCI (`UhciSubmit`): one more TD of no data after the data TDs, OUT, Maximum Length 7FFh (UHCI 1.1, section 3.2.3), the toggle after the last data TD's; the links and the interrupt on completion fall on it. An interrupt pipe has three TDs (`UhciPipeOpen`). `CheckQh` unchanged.
- OHCI (`QueueTds`, `CheckEd`): one more general TD of CurrentBufferPointer 0 (OHCI 1.0a, section 4.3.1.2, Table 4-2), its toggle from toggleCarry, in the part that moves the last of the data when a free TD is left beside the new dummy and the OUT packet budget has a step left; else `CheckEd`'s continuation queues a part of its own, whose loop's one TD of 0 bytes is that packet. `X->Hc[3]` marks it queued.
- EHCI (`EhciSubmit`): one more qTD of Total Bytes to Transfer 0 (EHCI 1.0, section 3.5.3), built by `FillTd`, which reads no page list, the interrupt on completion moved to it. An interrupt pipe has three qTDs (`EhciPipeOpen`). `CheckQh` unchanged.
- The interim xHCI core (`XhciSubmit`): a TD of its own after the data TD, one Normal TRB of TRB Transfer Length 0 with Interrupt On Completion, the data TD's last TRB with neither Chain nor Interrupt On Completion (xHCI 1.2, sections 4.9.1 and 6.4.1.1); owned by the transfer at the offset of its length, the TRB that ends it (`X->Hc[2]`), counted in the ring's capacity check, `X->Hc[6]` and `r->Used`. `HandleTransferEvent` unchanged.
- Each changed line of the four arrived files is a region of `scripts/arrival-usbnt/permitted-src.json` with its reason and record (UHCI 2, OHCI record 0009's 2 widened, EHCI 2, xHCI 3); the manifest rows of the four files take their SHA-256 and record 0045's note.

## The checks

| Check | Result |
|---|---|
| `scripts/build.ps1` (the checks' self-tests, the text and rule checks, the folders' step, the host tests rebuilt, the compiles and the link, the contract's compiles, the identifier lengths, RDCUQUAL's build, the VxD helpers' compile check, the arrival and range checks), its kits named by `RDCU_MSVC6`, `RDCU_W2KDDK`, `RDCU_NT4DDK`, `RDCU_WDK71`, `WATCOM` and `RDCU_NASM`, on the branch's last code commit | `BUILD PASSED`, exit 0 |
| Its host tests, MSVC 6.0 and Open Watcom 2 | 64 test programs with each compiler, every one exit 0 (`test_zlp_uhci` and `test_zlp_ehci` with them); 0 build warnings with MSVC 6.0; with Open Watcom 0 build warnings but in seven of the connection manager's candidate suites (`test_tbt_ring`, `test_tbt_icm`, `test_tbt_hw`, `test_tbt_select`, `test_u4cm`, `test_u4v2`, `test_u4xd`), which this change does not touch |
| The existing host tests | unchanged but `test_ohci_parts.c` and `test_xhci_gaps.c`, which gain cases at their ends, and `test_sched_ehci.c`, whose partial-open case counts an interrupt pipe's third qTD; every existing case passes as before. Before that count was changed it failed with both compilers, as it should |
| The link of `src/` (`build-usb.ps1`) | 30 unresolved names with the NT 4.0 DDK, the Windows 2000 DDK, WDK 7.1 and Open Watcom 2, 0 outside the seam |
| `arrival.py check` with `src-usbnt.json` | 7 files, 233 regions applied, 0 differences; the manifest rows of the four cores with their SHA-256 |
| `ranges.py check` (`ranges.json`) | 3 sources, 52 ranges, 116 edits (the two of this change among them), 0 failures; `src/include/usbnt.h` 0 differences |
| The other arrival and range checks, the rule check, the text check | 0 differences, 0 failures; OK |
| After the independent review's case of the running controller's cancel and `dev` at `76d3c8e` merged: `scripts/test-usb.ps1 -Rebuild`, MSVC 6.0 and Open Watcom 2, and the arrival, range, rule and text checks | 64 test programs with each compiler, every one exit 0, the warnings as above; the copies under `src/` 233 regions applied, 0 differences; `ranges.py` 0 failures; the rule and text checks OK. The full `scripts/build.ps1` was not run again after the merge |
| The altered copies (below) | 45, built and run with MSVC 6.0 only (not Open Watcom); 44 failing their test, one equivalent |

## The host tests

**`tests/host/test_zlp_uhci.c`** (new): the rule as a pure function, and the UHCI core with its source included on `test_sched_uhci.c`'s register model; the TDs read as the controller reads them and written back as it retires them, then a poll.

- The rule: TRUE for a bulk OUT of one, two and 1,024 packets and an interrupt OUT of two, with any non-zero flag; FALSE on a bulk and an interrupt IN, a control and an isochronous pipe, for a length of 0, 63, 65 and 100 at 64 bytes a packet, with the flag clear, and for a `MaxPacket` of 0; a transfer's own `DirIn` not read. `USB_XFER` 104 bytes with `Status` at 36 in the 32-bit builds, `ZeroPacket` right after `Busy`.
- A bulk OUT with the flag of one, two and 64 packets of 64 bytes, 512 packets of 8 bytes (4,096 bytes, the bulk pipe's 513th TD) and two of 32: one TD more than the data's, OUT, Maximum Length 7FFh, no buffer, `TdLen` 0, active, short packet detect off, its toggle the one after the last data TD's (the pipe's toggle 1 before); each data TD OUT, its toggle alternating, linked to the next with depth first, the last to the zero-length TD; the interrupt on completion on the zero-length TD alone, and it the last. Retired: completed once, `USB_OK`, the whole length; the pipe's toggle the one after the zero-length TD's.
- An interrupt OUT of two packets of 8 bytes: the pipe's three TDs, the zero-length TD the third; 16 bytes, the toggle 1 after. One of three packets refused `USB_ERR_PARAM`.
- No case: a bulk IN of two packets (two TDs, the second an IN of 64), a short last packet (two TDs, the last 36 bytes), a length of 0 (its one TD of no data, no second), the flag clear (two TDs), a control OUT of two packets (SETUP, two data TDs, STATUS).
- A stall on the zero-length TD: `USB_ERR_STALL`, `Actual` 128 (the whole length), the pipe marked halted, the queue head's element emptied. A stall on the last data TD: `USB_ERR_STALL`, `Actual` 64.

**`tests/host/test_ohci_parts.c`**, five cases at its end, on its model (each TD from the ED's head to its tail retired whole as one part, toggleCarry kept, the service steps counted, every TD logged with its direction, toggle, buffer, length and part):

- No budget, a bulk OUT of 4,096 bytes at 64: two TDs queued, `X->Hc[3]` 1; the rounding bit on the zero-length TD and not the data TD; the zero-length TD's word 0 OUT, toggle from the carry, rounding, not accessed, its buffer pointer and buffer end 0, its next the dummy. One part; completed once, 4,096 bytes; exactly one TD of 0 bytes, the last serviced, in part 0, its toggle from the carry and the one after the data's, its buffer 0; the data contiguous, its toggles alternating.
- The budget 32: an OUT of 31 packets in one part of 32 steps, the zero-length TD in it; an OUT of 32 packets, `X->Hc[3]` 0 after the first part, then a part of its own (two parts, the most steps 32); an OUT of 64 packets in three parts, the zero-length TD alone in the third. An interrupt OUT of two packets of 8 bytes, no budget: one part.
- Data in eleven TDs of 8 KB from a page boundary (90,112 bytes, a direct submission longer than `UsbTransfer` makes): eleven TDs, no TD left beside the dummy, the zero-length TD in a part of its own. Nine of the free TDs held out (their word 7 set, as the done queue's write-back not yet come): two data TDs, no free TD for it, a part of its own. In each, exactly one TD of 0 bytes, last, its toggle the one after the data's.
- No case: a bulk IN of 4,096 bytes (one TD, none of 0 bytes), an OUT of 2,047 bytes under the budget 32 (no TD of 0 bytes), an OUT of length 0 (its one TD of 0 bytes, no second).
- A stall on the zero-length TD in the last part (the data TD retired first): `USB_ERR_STALL`, `Actual` 128, every TD back. In its own part (the first part retired, written back and polled: `X->Hc[3]` 1, 2,048 bytes moved, one TD queued): `USB_ERR_STALL`, `Actual` 2,048.
- A cancel after the data's part retired and was written back, before a poll: one completion, aborted, length 0; no TD left the controller's, the ED's head at its tail; no TD of 0 bytes serviced.

**`tests/host/test_zlp_ehci.c`** (new): the EHCI core with its source included on `test_sched_ehci.c`'s register model; the qTDs read and retired as the controller would, `CheckQh` asked under the lock as the poll asks it.

- A bulk OUT of 512 bytes, 1,024, 32,768 and 20,480 at 512 a packet with the flag: `X->Hc[0]` the data qTDs and one; the zero-length qTD of Total Bytes 0, `TdLen` 0, OUT, active, the interrupt on completion set on it, no data toggle of its own, its next and alternate next T; each data qTD OUT with data and no interrupt, linked to the next, the last to it. Retired: completed once, `USB_OK`, the whole length.
- An interrupt OUT of 32,768 bytes from a page boundary at 1,024 a packet: the pipe's three qTDs; data qTDs of 20,480 and 12,288 bytes, the zero-length qTD the third; 32,768 bytes. One of 49,152 bytes refused `USB_ERR_PARAM`.
- A page list of two pages not contiguous (100h, 300h), the entry after the list a guard (DEADh), 8,192 bytes from offset 0: the data qTD on the two pages, its third pointer 0; the zero-length qTD holding no pointer of the guard's page; 8,192 bytes. 4,096 bytes from offset 800h: the data qTD from the first page's middle onto the second; 4,096 bytes.
- No case: a bulk IN of two packets, a short last packet (1,000 bytes), a length of 0, the flag clear: one qTD each, the interrupt on it.
- A stall on the zero-length qTD: `USB_ERR_STALL`, `Actual` 1,024, the pipe marked halted.

**`tests/host/test_xhci_gaps.c`**, `Zlp` (after `BulkTdSize`), a slot with a bulk endpoint of 512-byte packets on a fresh ring:

- A bulk OUT of 1,024 bytes with the flag: the data TD one Normal TRB of 1,024 bytes, TD Size 0, with neither Chain nor Interrupt On Completion; then one Normal TRB of length 0, TD Size 0, no buffer, Interrupt On Completion, no Chain, owned by the transfer at offset 1,024; `X->Hc[2]` its address, `X->Hc[6]` 2, the ring's `Used` 2. A success event at the data TRB ignored (the transfer busy, no completion); at the zero-length TRB completed once, `USB_OK`, 1,024 bytes; `Used` 0.
- Across a 64 KB line (1FF00h, 400h bytes): the first data TRB of 100h chained, the last of 300h with neither, the zero-length TRB; three TRBs, its offset 400h; completed with 400h bytes.
- A stall at the last data TRB: `USB_ERR_STALL`, `Actual` 100h (the TRB's offset). A stall at the zero-length TRB: `USB_ERR_STALL`, `Actual` 1,024.
- No case: a short last packet (1,000 bytes), a length of 0, the flag clear and a bulk IN with the flag: one TRB each, with Interrupt On Completion.
- The ring's capacity less one TRB used: refused `USB_ERR_BUSY`; the same transfer without the flag accepted; with two TRBs free, accepted with two TRBs.
- A cancel after the data TRB's success, on the controller marked removed by the poll: one completion, aborted, length 0, nothing left on the pipe.
- The same on a running controller (question 372), the model given the slot's output device context (DCI 3 Running), a Stop Endpoint answered moving it to Stopped and a Set TR Dequeue Pointer answered noting its pointer (xHCI 1.2, sections 4.6.9, 4.6.10 and 6.2.3): one Stop Endpoint and one Set TR Dequeue Pointer; its pointer the enqueue pointer, past both TDs (the ring's third TRB), with the ring's cycle state; the ring's `Used` 0, neither TRB owned; one completion, aborted, length 0, nothing on the pipe; a late event at the zero-length TRB completing nothing; the next transfer queued at that pointer, two TRBs counted, completed once with 1,024 bytes.
- No case reads a short packet on the data TD of an OUT. A short packet is an IN's condition: the device takes each OUT packet whole or not at all (a NAK, a STALL or an error), and Short Packet is the completion of an IN TD that received less than it asked for (xHCI 1.2, section 4.10.1.1; USB 2.0, section 5.8.3); so the data TD of an OUT never ends short at a TRB before the zero-length TRB. The core's reading of a success with bytes left as a short packet (the FL1100 workaround in `HandleTransferEvent`) applies to an event a controller posts, and a controller posts no event for the data TD's last TRB, which has neither Interrupt On Completion nor, for an OUT, a short packet to report; an event so injected would complete the transfer at the data TRB with the zero-length TD still on the ring, as it would complete any OUT of several TRBs today.

**`tests/host/test_sched_ehci.c`**, `QhAllocPartial`: an interrupt pipe's open now makes four DMA requests (the queue head and three qTDs), each failed in turn as before.

The figures of roadmap task 6.3 that change: a UHCI interrupt pipe 82 bytes of `OsAlloc` and 224 of DMA (72 and 160 in `docs/testing/core-sizes.md`), an EHCI interrupt pipe 320 of DMA (256 there); one TD of 64 bytes more each.

## Altered copies

Each copy of `src/` and `tests/host/` was changed in one place, outside the repository, and the test named built and run with MSVC 6.0; the unaltered tree passes each.

| Alteration | Test | Result |
|---|---|---|
| `UsbXferZlp` without its test of `ZeroPacket` | `test_zlp_uhci` | 2 failures |
| `UsbXferZlp` without its test of the direction | `test_zlp_uhci` | 4 failures |
| `UsbXferZlp` taking every pipe but isochronous | `test_zlp_uhci` | 1 failure |
| `UsbXferZlp` taking every pipe but control | `test_zlp_uhci` | 1 failure |
| `UsbXferZlp` taking bulk pipes only | `test_zlp_uhci` | 10 failures |
| `UsbXferZlp` without its test of a length of 0 | `test_zlp_uhci` | 4 failures |
| `UsbXferZlp` without its test of whole packets | `test_zlp_uhci` | 8 failures |
| `UsbXferZlp` without its test of a `MaxPacket` of 0 | `test_zlp_uhci` | stopped by a division by 0 |
| `UsbXferZlp` taking only a `ZeroPacket` of 1 | `test_zlp_uhci` | 1 failure |
| UHCI: an interrupt pipe of two TDs | `test_zlp_uhci` | stopped by an access violation |
| UHCI: the zero-length TD's toggle not the next | `test_zlp_uhci` | 13 failures |
| UHCI: the zero-length TD an IN | `test_zlp_uhci` | 7 failures |
| UHCI: the zero-length TD of 1 byte | `test_zlp_uhci` | 20 failures |
| UHCI: the zero-length TD with short packet detect | `test_zlp_uhci` | 7 failures |
| UHCI: no zero-length TD | `test_zlp_uhci` | 62 failures |
| UHCI: the room test one TD late | `test_zlp_uhci` | stopped by an access violation |
| OHCI: no zero-length TD appended, marked queued | `test_ohci_parts` | 11 failures |
| OHCI: the part of its own appending a second TD of 0 bytes | `test_ohci_parts` | 9 failures |
| OHCI: the OUT packet budget not consulted | `test_ohci_parts` | 8 failures |
| OHCI: the budget's test one step late | `test_ohci_parts` | 8 failures |
| OHCI: the free TD not consulted | `test_ohci_parts` | 8 failures |
| OHCI: `CheckEd` queuing no part for the zero-length TD | `test_ohci_parts` | 14 failures |
| OHCI: the zero-length TD's toggle DATA0 from the TD, not the carry | `test_ohci_parts` | 4 failures |
| OHCI: the zero-length TD an IN | `test_ohci_parts` | 7 failures |
| OHCI: the append without its test that the part ends the data | `test_ohci_parts` | 0 failures, passes (equivalent) |
| EHCI: an interrupt pipe of two qTDs | `test_zlp_ehci`, `test_sched_ehci` | `test_zlp_ehci`: stopped by an access violation; `test_sched_ehci`: 5 failures |
| EHCI: the zero-length qTD built by `FillTdX` from offset `Length` | `test_zlp_ehci` | 1 failure |
| EHCI: the zero-length qTD an IN | `test_zlp_ehci` | 8 failures |
| EHCI: the interrupt on completion left on the last data qTD too | `test_zlp_ehci` | 8 failures |
| EHCI: the zero-length qTD with a data toggle of its own | `test_zlp_ehci` | 8 failures |
| EHCI: no zero-length qTD | `test_zlp_ehci` | 43 failures |
| EHCI: the zero-length qTD of 1 byte | `test_zlp_ehci` | 15 failures |
| xHCI: no zero-length TD | `test_xhci_gaps` | 16 failures |
| xHCI: the data TD's last TRB keeping Interrupt On Completion | `test_xhci_gaps` | 2 failures |
| xHCI: the data TD's last TRB chained to the zero-length TRB | `test_xhci_gaps` | 2 failures |
| xHCI: the zero-length TRB's offset 0 | `test_xhci_gaps` | 5 failures |
| xHCI: the capacity check not counting the zero-length TRB | `test_xhci_gaps` | 2 failures |
| xHCI: the zero-length TRB not counted in `X->Hc[6]` and `Used` | `test_xhci_gaps` | 3 failures |
| xHCI: the zero-length TRB without Interrupt On Completion | `test_xhci_gaps` | 2 failures |
| xHCI: `X->Hc[2]` left at the data TRB | `test_xhci_gaps` | 5 failures |
| xHCI: the zero-length TRB owned by no transfer | `test_xhci_gaps` | 5 failures |
| xHCI: the zero-length TRB of 1 byte | `test_xhci_gaps` | 2 failures |
| xHCI: `SkipRing`'s dequeue pointer one TRB short of the enqueue pointer, the zero-length TD left queued | `test_xhci_gaps` | 1 failure |
| xHCI: `SkipRing` leaving a TRB counted in `Used` | `test_xhci_gaps` | 3 failures |
| xHCI: `XhciCancel` sending no Set TR Dequeue Pointer after the stop | `test_xhci_gaps` | 6 failures |

Forty-five copies: 44 fail their test, four of them by stopping it: the UHCI and EHCI interrupt pipes left with no room for the zero-length descriptor that the case then reads (the EHCI copy also failing `test_sched_ehci`'s partial-open case), UHCI's room test letting the core write past its TDs, and a division by a `MaxPacket` of 0. One passes and is equivalent: `QueueTds`' test that the part moved the last of the data (`done == X->Length`) is implied by the others, since with no budget a part that returns has queued all the data, and under a budget a part that leaves data has used every step, which the budget's own test refuses. It is kept for the reader. An earlier copy that dropped the test of `OHCI_MAX_TDS` beside the free TD's also passed: `idx`, which counts the dummy and the free TDs, never exceeds `OHCI_MAX_TDS`, so the redundant test was taken out of the code before the commits.

## Not read

- No reading in QEMU (question 373). The harness's test class submits through `UsbTransfer`, which takes no flag, and the bulk OUT endpoints of its configurations are QEMU's usb-storage, whose bulk-only transport must not be sent a zero-length packet after the data, and usb-net's. A reading needs a test-class command that submits a bulk OUT of whole packets with `ZeroPacket` to a device that takes a packet of no data harmlessly (usb-net's or a usb-serial device's bulk OUT), with QEMU's USB trace showing the zero-length OUT after the data on each controller; it is to be read.
- No reading on a bus, and none of a device that needs the packet to see the end of a transfer.
- The contract's counterpart, `RDCU_XFER_ZERO_PACKET` (task 1.9), and xHCI98's engine, which takes it when it moves (Phase 4).
