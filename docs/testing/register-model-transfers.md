# Transfers over the register models, and QhAlloc's partial allocation (roadmap tasks 3.3 and 3.4)

What was run for roadmap tasks 3.3 (host tests over a register model of each controller) and 3.4 (the partial-allocation leak of `QhAlloc` and `QhFree`, record 0003, EHCI), on branch `wt/core-models` from `dev` at `18a3075`, at its commits `094bd1c` (the models execute the schedule), `2ad1cda` (the leak fixed, with its test) and `fd16d7f` (the size lines of task 6.3, `docs/testing/core-sizes.md`), and what was read. Host tests on the build host; no harness, no guest, no physical controller.

## The checks

| Check | Result |
|---|---|
| `scripts/build.ps1`, at `7becbe6` (the code of `fd16d7f` with these records) | BUILD PASSED: every self-test, the text and rule checks, the folders' step, the host tests, the compiles and link on the four toolchains, the contract compiles, the identifier lengths, every arrival and range check |
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the twenty host tests 0 failures each with each compiler, 0 build warnings |
| `arrival.py check` with `src-usbnt.json` | 196 regions applied, 0 differences (one more than on `dev`: the region of task 3.4) |
| `ranges.py check` | 0 failures |
| `test_sched_ehci.c` at `094bd1c` with `2ad1cda`'s test and the core unchanged | 3 failures with each compiler, all `QhAllocPartial`'s, one per pipe type: "every block taken given back to the pool" |
| The same with the fix | 0 failures with each compiler |
| The new cases against altered copies of each core, each made in a copy outside the repository, run with both compilers | below |

## What the models read (task 3.3)

Each of `test_sched_uhci.c`, `test_sched_ohci.c` and `test_sched_ehci.c` keeps its register model and its walker of the periodic schedule (record 0021) and now also executes the schedule as its specification describes, against a device model behind it that answers SETUP, IN and OUT, NAKs and stalls when a case asks and counts every packet whose data toggle it did not expect (USB 2.0, section 8.6). The worker's poll and the completions follow each frame; a sleep of the core's lets the frames of its length run.

- UHCI (UHCI 1.1, chapter 3): from the frame list entry of FRNUM through FLBASEADD, isochronous TDs executed once, each QH's element TD executed and the queue advanced by the TD's link on success (the next TD in the same frame with Vf set), left where it is on a NAK, an error or a short packet with SPD; four transactions a frame, so that transfers span frames.
- OHCI (OHCI 1.0a, sections 4.2, 4.3.1, 4.3.2, 4.4.2.3 and 6.4): the periodic list from the HCCA, then the control and bulk lists with their enables and filled bits; general TDs packet by packet with the toggle from the TD or the ED's toggleCarry, a short IN ending its TD, each retired TD put on the done queue and written to HccaDoneHead when DelayInterrupt has run out and WritebackDoneHead is clear; isochronous TDs a packet a frame by their PSWs.
- EHCI (EHCI 1.0, sections 3.3, 3.5, 3.6, 4.8 and 4.10): each microframe the periodic list of the frame FRINDEX selects (a queue head in the microframes of its S-mask, an iTD's transaction of that microframe), then each queue head of the asynchronous ring; the queue advanced through the overlay's Alternate Next qTD Pointer after a short packet and its Next qTD Pointer otherwise, the toggle kept in the overlay, one transaction a visit with Total Bytes, Current Offset and C_Page moved on; the async advance doorbell answered at once. siTDs are passed over: the new cases are high speed.

The cases, with each core:

| Task 3.3 item | UHCI | OHCI | EHCI |
|---|---|---|---|
| Start | `test_sched_uhci.c` `StartCase`: running, the frame list given, frames over an empty schedule, no transaction; also `test_irq_uhci.c` `Start` | `test_sched_ohci.c` `StartCase`: operational, the four lists enabled, frames with nothing retired; also `test_irq_ohci.c` `Start`, `test_ohci_handover.c` | `test_sched_ehci.c` `StartRunning`: both schedules enabled, the head queue head self-linked, H set, halted overlay, an empty schedule doing nothing; also `test_ehci_stop.c` `StartHalt`, `NotStarted`, `FoundRunning` |
| Control | `Control`, max packet 8: an IN with an 18-byte data stage (setup, three data packets, status; the bytes, Actual, one callback, the toggles); asked 64, answered 18 (the status stage reached through the core's redirection of the queue); SET_CONFIGURATION with no data stage (an IN status stage, DATA1); a stall and the request after it | `Control`, max packet 8: the same four | `Control`, max packet 64: GET_DESCRIPTOR of 18 bytes; asked 64, answered 18 (the status stage through the data qTD's alternate pointer); SET_CONFIGURATION; the close's doorbell answered and the queue head freed |
| Bulk | `Bulk`, max packet 64: an IN of 150 bytes in 512 of room (three packets, the third short, nothing written past the bytes), a second IN taking its toggle from the pipe, OUTs of 200 and 64 bytes, an IN NAKed for 10 frames then answered, a stalled IN halting the pipe | `Bulk`: an IN of 150 bytes in 512 of room ending short, a second from the toggle carry, OUTs of 200 and 64 bytes, a stalled IN | `Bulk`, max packet 512: an IN of three packets ending short, an IN of three qTDs short in the second (the third never reached, the next message left for the next transfer), an OUT in two transfers, the toggle kept by the queue head throughout |
| Interrupt | `Interrupt`, bInterval 4: NAKed in 8 of 32 frames, then three 8-byte reports, the toggle carried, polled 4 frames apart and never closer | `Interrupt`, bInterval 4: reached in 8 of 32 frames, NAKed, then three reports with the toggle carried | `Interrupt`, bInterval 4: NAKed and polled once a frame in the microframe of its S-mask only, then six reports, the toggle alternating |
| Isochronous | `Isochronous`: an IN of four packets (192, 100, 192 and 0 bytes) in consecutive frames, each packet's length and status, each at its offset; an OUT of 100, 50 and 192 bytes | `Isochronous`: an IN of four packets (192, 100, 192, 0) and an OUT of 100, 50 and 192, each packet's length and status from its PSW | `Isoch`: an IN of eight packets a microframe apart in two iTDs, each Actual from its transaction record; an OUT of one packet a frame in microframe 0 |
| Cancel | `Cancel`: a bulk OUT of 16 packets cancelled after the three of its first frame: ended as aborted, one callback, nothing more sent, the pipe's toggle DATA1, the next two transfers with the right toggles and their bytes taken | `Cancel`: a 1,024-byte bulk OUT cancelled after 3 of 16 packets: ended as aborted, one callback, nothing more sent, the next two transfers sent with the toggle the cancelled TD left and taken by the device (design record 0029, below), and one cancelled before its TD moved a packet keeping the carry; also `test_ohci_done.c` `Cancel` | `Cancel`: a bulk OUT of three qTDs cancelled after 51 packets: the doorbell rung and answered, ended as aborted, nothing more sent, the next transfer completed with the toggle carried on; also `test_ehci_stop.c` `UnansweredCancel` |
| Removal, registers reading all ones | `test_irq_uhci.c` `AllOnes`, `Comeback` | `test_irq_ohci.c` `AllOnes`, `Comeback` | `test_irq_ehci.c` `AllOnes`, `Comeback`; `test_ehci_stop.c` `RemovedController`, `RemovedNotFenced`, `RemovedInterrupt`, `RemovedDuringUnlink`, `GoneDuringDoorbell` |
| Release only after the halt is seen | `test_sched_uhci.c` `ReleaseAfterHalt`: a stop whose halt is not seen, the release refused with `USB_ERR_IO` and nothing freed, released once HCHalted reads back, the skeleton, tree and frame list given back; also `test_irq_uhci.c` `FailCase` (stuck), `HaltAtRequest` | `test_sched_ohci.c` `ReleaseAfterHalt`: a stop whose USBRESET is not seen, the release refused and nothing freed until it reads back; also `test_irq_ohci.c` `FailCase` (stuck), `HaltAtRequest` | `test_ehci_stop.c` `UnansweredClose`, `UnansweredCancel`, `HaltedOnItsOwn` (the halt never seen gives `USB_ERR_DMAKEPT` and frees nothing); `test_irq_ehci.c` `FailCase` |

## The altered copies

Each a single change of the core, in a copy of `src/` and `tests/host` outside the repository, the test of its core run with MSVC 6.0 and Open Watcom 2; every one failed with both, the unaltered core passed. The 25 of the first form, eight added with the fixes a code review asked for, and two with the correction of record 0029 (below), read after it: 35 of 35 fail.

| Core | Altered copy | Failures (each compiler) |
|---|---|---|
| UHCI | `CheckQh`: the toggle after a TD not advanced | 8 |
| UHCI | `UhciCancel`: the queue left linked during the cancel | 1 |
| UHCI | `CheckQh`: a TD counted at its full length, a short packet's not read | 20 |
| UHCI | `IsoPoll`: a packet's Actual taken as asked | 2 |
| UHCI | `UhciRelease`: the halt not checked | 1 |
| UHCI | `UhciSubmit`: the status stage sent as DATA0 | 3 |
| UHCI | `CheckQh`: no redirection to the status TD after a short packet | 8 |
| UHCI | `IsoSubmit`: packets two frames apart | 5 |
| UHCI | `TdStatus`: a stall reported as `USB_ERR_IO` | 2 |
| UHCI | `UhciPipeOpen`: every interrupt endpoint placed at period 1 | 68 (record 0021's cases with the new) |
| UHCI | `UhciCancel`: the toggle reset to DATA0 (review item 3; 0 with the case as it was) | 3 |
| UHCI | `TdStatus`: babble reported as `USB_ERR_IO` (review item 4) | 1 |
| OHCI | bulk TDs forced to DATA0, the toggle not carried | 8 |
| OHCI | `CheckEd`: a short packet's length counted as the TD's | 2 |
| OHCI | `OhciCancel`: the ED not skipped | 3 |
| OHCI | an isochronous IN's length not read from its PSW | 3 |
| OHCI | `OhciRelease`: the reset state not checked | 1 |
| OHCI | the control status stage sent as DATA0 | 4 |
| OHCI | the control list's filled bit never written | 17 |
| OHCI | `OhciCancel`: no `EdCarryFromHead` (review item 1, the core before record 0029) | 5 |
| OHCI | `EdCarryFromHead`: the carry taken from a TD whose T's MSB is clear (review item 1) | 1 |
| OHCI | `CheckEd`: after an error the halted ED's head not moved past (review item 5; 1 with the case as it was) | 3 |
| OHCI | `CcStatus`: DataOverrun not reported as babble (review item 4) | 1 |
| OHCI | `EdCarryFromHead`: the head TD taken only while its condition code reads NotAccessed (the first form of record 0029) | 5 |
| OHCI | `EdTakeBack`: only TDs reading NotAccessed taken back (the core before record 0029's correction) | 1 |
| EHCI | `CheckQh`'s short-packet path resetting the toggle | 3 |
| EHCI | `EhciSubmit`: the overlay's toggle not kept | 5 |
| EHCI | Actual not taken from Total Bytes left | 10 |
| EHCI | `EhciCancel` without `QhIdle` | 2 |
| EHCI | `EhciCancel` without `QhUnlink` | 1 (no doorbell) |
| EHCI | an isochronous IN's Actual taken as asked | 1 |
| EHCI | an IN qTD's alternate pointer T in place of the stop qTD | 4 |
| EHCI | an iTD's slot ignoring the period | 1 |
| EHCI | `TokenStatus`: babble reported as `USB_ERR_IO` (review item 4) | 1 |

One alteration cannot be caught by the EHCI model, and is not a gap of the test: the control data qTD's alternate pointer left T. With T there, EHCI 1.0, section 4.10.2, falls back to the Next qTD Pointer, which is the status qTD anyway, so the controller does the same.

## Found in the core, and fixed (design record 0029)

The OHCI cancel of a bulk transfer part-done left the endpoint's toggleCarry where it was before the cancelled packets ran: `OhciCancel` moved the ED past its TDs (`EdSkipRest`, `EdTakeBack`) keeping the ED's toggleCarry, which the controller writes only as it retires a TD; while a TD of several packets is part-done, the toggle of its next packet is in the TD's own T field (OHCI 1.0a, section 4.3.1.3.4). The model's device saw the first packet of the next transfer with a toggle it had already taken, which a device takes as a repeat and drops (USB 2.0, section 8.6.4), so its data were lost. A code review confirmed it against that section; design record 0029 (decided under the maintainers' standing instruction by its recommended option with [an independent review] agreeing) fixes it: with the ED skipped and its frame passed, `EdCarryFromHead` copies the T's LSb of the TD at HeadP into the carry when its T's MSB is set, else keeps the carry, and `EdTakeBack` takes back every TD still on the ED's queue before the head is moved, the TDs the controller has not retired told by their place on the queue (as corrected below). The UHCI core's cancel keeps the toggle of the TDs retired (`CheckQh` before the TDs are made inactive), the EHCI core's the overlay's.

## The fixes a code review asked for

On branch `wt/core-models` after `dev` at `e4b5965` was merged in (`dcd05a3`), at its commits `e9cd2db` (the OHCI cancel, record 0029, and the OHCI model), `0257d2b` (the EHCI model), `a1b2e34` (the UHCI model), `e6325e1` (`sizes.py`, `docs/testing/core-sizes.md`) and `69b48c4` (an OHCI case more):

1. The OHCI cancel's toggle, above. The device model takes an OUT with the wrong toggle as a repeat, ACKed with its data discarded and its toggle not advanced; the cancel case cancels after three packets and holds the next two transfers' toggles and bytes: 3 failures with each compiler on the core before the fix, 0 after; and a cancel before the TD moved a packet keeps the carry.
2. `sizes.py`: below and in `docs/testing/core-sizes.md`.
3. The UHCI cancel case cancels after three packets, so that the right toggle is DATA1: the pipe's toggle and the device's DATA1, then two transfers with the right toggles and their bytes taken. A cancel that resets the toggle to DATA0 passed the case as it was (0 failures) and fails it now (3).
4. Each device model sizes an IN packet from the endpoint's maximum packet size and its own data, never from the room the host's descriptor has left, and each controller model takes a longer packet as its specification says: UHCI babble (Babble Detected and Stalled, UHCI 1.1, section 3.2.2), OHCI DataOverrun (condition code 8, OHCI 1.0a, Table 4-7; an isochronous packet's PSW too), EHCI babble (Babble Detected and Halted, EHCI 1.0, sections 3.5.3 and 4.10.3; an iTD record too); the controller sends no handshake, so the device keeps its toggle and data. A new case in each: a bulk IN given a full packet with less buffer left ends `USB_ERR_BABBLE`, its callback once, nothing written past the buffer.
5. The OHCI device stalls endpoint 0 at a request it does not support until the next SETUP (USB 1.1, section 8.5.2, protocol stall); the case's hand-set and hand-cleared stall removed. The UHCI and EHCI models already did so.
6. `sizes.py` refuses a host test that does not exit 0 or that leaves out a size line its core must print.

After them: the twenty host tests 0 failures and 0 build warnings with each compiler; `arrival.py check` with `src-usbnt.json`, 197 regions applied, 0 differences; `sizes.py --self-test` 0 failures (it fails on the script's first form: 32, 4 and 12 bytes where 40, 36 and 16 are right); `scripts/build.ps1` passed at `bd84bcb` (every self-test, `sizes.py`'s among them, the checks, the forty host test runs, the compiles, the contract compiles, the identifier lengths, every arrival and range check).

## Record 0029 corrected

A check of the fixes found that record 0029's first form rested on a wrong premise: the controller writes a TD's condition code after every transaction, NoError after a good packet, before the TD is retired (OHCI 1.0a, sections 4.3.1.3.3 and 6.4.4.5.1), so a part-done TD does not read NotAccessed. `EdCarryFromHead`'s test of NotAccessed rejected the very TD whose toggle it was for, and `EdTakeBack`, written on the same assumption for record 0024, left that TD the controller's for good. The model had kept NotAccessed until a TD was retired, which hid both. On branch `wt/core-models` at its commits `eaa9695` (the core, the model and the record) and `2b4ece6` (`sizes.py`):

- The model writes NoError and an ErrorCount of 0 after each good packet and leaves the TD as it was on a NAK. On the first form of the fix the cancel case then failed six checks with each compiler (the part-done TD left the controller's, the toggle, the bytes of the next two transfers, and the two checks after the second cancel).
- `EdTakeBack` walks the ED's queue from HeadP by NextTD to TailP and takes back every TD on it, before the head is moved; `EdCarryFromHead` takes the TD at HeadP by its place on the queue. The cancel case also checks that the part-done TD reads NoError and is the controller's before the cancel, and that every TD is software's after it: 0 failures.
- `sizes.py` follows a jump through a register through the function's labels only when the register is loaded from a table of them, and flags any other as incomplete, with a self-test that its previous form fails; the figures read the same.

After it: the twenty host tests 0 failures and 0 build warnings with each compiler; `arrival.py check` with `src-usbnt.json`, 197 regions applied, 0 differences; the 35 altered copies above, each failing; `scripts/build.ps1` passed at `85e61d6` (every self-test, `sizes.py`'s among them, the checks, the forty host test runs, the compiles, the contract compiles, the identifier lengths, every arrival and range check).

## The fix of task 3.4

WINUSB 1.4's `QhAlloc` (`src/ehci/hcehci.c`) set `NTd` only when every qTD was allocated, so a pipe's open that ran out of DMA memory part-way through its qTDs returned `USB_ERR_NOMEM` with the qTDs taken so far unreleased by its caller's `QhFree`. It now sets `NTd` to the number taken before it returns `USB_ERR_NOMEM`, one region of `scripts/arrival-usbnt/permitted-src.json` with its reason (record 0003, EHCI: "fixed in its own change after arrival, with a host test"). `test_sched_ehci.c`'s `QhAllocPartial` makes each DMA request of a bulk (81: the queue head and 80 qTDs), control (5) and interrupt (3) open fail in turn: every open refused with `USB_ERR_NOMEM`, no head left on the pipe, and the core's DMA blocks held after each the same as before it; an open with memory takes them all and its close gives them back. On the core before the fix it fails for each pipe type, the queue head's own failure apart.
