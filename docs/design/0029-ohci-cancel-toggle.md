# 0029: the OHCI cancel keeps the toggle of a part-done TD, and takes the TD back

Decided under the maintainers' standing instruction, by its recommended option with [an independent review] agreeing, not by the maintainers' own choice ("Decided" below).

## Decided

Under the maintainers' standing instruction (maintainers: "If agent raises a question or you need to make a decision, you may take the recommended option and consult [an independent review] with it."): the fix of section 3 (the TDs the controller has not retired told by their place on the ED's queue; the toggle of a part-done TD at HeadP taken into the ED's toggleCarry; every TD on the queue taken back before the head is moved) was taken as the recommended option, and [an independent review] agreed with it as written. This is not the maintainers' own choice. The words in brackets stand in for a name in the instruction as given.

## 1. The defect

`OhciCancel` (`src/ohci/hcohci.c`) skips the ED, waits a frame, then drops the ED's TDs by setting HeadP to TailP and keeping the ED's toggleCarry (`EdSkipRest`), and takes back the TDs the controller never retired (`EdTakeBack`, record 0024). When the cancel comes part-way through a TD of several packets, two things go wrong.

- **The toggle is lost.** The controller writes toggleCarry only as it retires a TD, so the carry still holds the toggle the TD started with, while the device has taken every packet the TD moved and is at the toggle after them. The next transfer's first packet then goes with a toggle the device has already accepted; the device ACKs it and discards its data as a repeat (USB 2.0, section 8.6.4), so those bytes are lost without an error. Found by the register model of roadmap task 3.3 (`docs/testing/register-model-transfers.md`): a 1,024-byte bulk OUT, 16 packets in one TD, cancelled after three; the next transfer's packet went as DATA0 where the device expected DATA1.
- **The part-done TD is never taken back.** `EdTakeBack` told a TD the controller had not retired by its condition code still reading NotAccessed. The controller writes the condition code after every transaction, NoError after a good packet, before the TD is retired (section 2), so a part-done TD reads NoError: `EdTakeBack` left it the controller's, the done queue never returns it (the controller never retires it), `EdWaitBack` waited its 10 ms for nothing, and the TD stayed out of use for the life of the pipe.

The first form of this record's fix found the TD at HeadP with the same test of the condition code, and so missed the very TD it was for; the model of task 3.3 kept NotAccessed until a TD was retired, which hid it. A check of the fix found both; the model now writes NoError after each good packet, as the controller does.

## 2. The specification

OHCI 1.0a, section 4.3.1.3.4 (data toggle): a general TD's T field (dword 0, bits 25:24) gives the toggle of its next packet when its MSB is set, and the ED's toggleCarry (dword 2, bit 1) when it is clear; after each packet the controller writes T with its MSB set and the next toggle in its LSb; when it retires the TD, it copies that toggle into the ED's toggleCarry (section 4.2.1). So while a TD is part-done the endpoint's toggle is in the TD's T, and once it is retired it is in the carry.

Sections 4.3.1.3.3 and 6.4.4.5.1: after each transaction the controller writes the TD's ConditionCode and ErrorCount; a successful transaction writes NoError and an ErrorCount of 0, whether or not the TD is then retired. A TD is retired by being taken off the ED's queue (HeadP moved to its NextTD) and put on the done queue (sections 4.4.2.3 and 6.4.4.5). So whether a TD has been retired is told by where it is, not by its condition code: with the ED skipped and its frame passed, every TD on the ED's queue, from HeadP by NextTD to TailP, is one the controller has not retired.

## 3. The fix

- **`EdTakeBack`** walks the ED's queue from HeadP by NextTD to TailP and makes each TD on it software's again; it no longer reads a condition code. It is called before the head is moved past the TDs: every caller (`CheckEd`'s three drops, `OhciCancel`, `OhciPipeReset`; `OhciPipeClose` unlinks the ED and leaves its head) takes back first and then moves HeadP. On the drops after an error the TDs behind the halting one were never attempted, so nothing changes for them; on a cancel or a reset the part-done TD is now taken back.
- **`EdCarryFromHead`**, in `OhciCancel` after the ED is skipped and its frame has passed and after `CheckEd`, before the TDs are taken back and the head moved: when HeadP is not TailP, the TD at HeadP is one of the ED's own on its queue, so the controller has not retired it; when its T's MSB is set, its T's LSb is copied into the ED's toggleCarry; otherwise the carry is kept (no packet of the TD moved). A TD the controller has retired is never read: it has left the queue and its toggle is already in the carry.

It is one new region (`EdCarryFromHead`) and four widened regions of `scripts/arrival-usbnt/permitted-src.json` (record 0024's `EdTakeBack`, its regions in `CheckEd` and `OhciPipeReset`, and its region in `OhciCancel`).

What it does not change: `OhciPipeReset` sets the toggle to DATA0 as before, which is what a reset asks; a stalled TD retires through the done queue and its carry is the controller's; isochronous TDs have no toggle, and their own take-back is not changed here.

## 4. The test

`tests/host/test_sched_ohci.c`: the controller model writes NoError and an ErrorCount of 0 after each good packet and leaves the TD as it was on a NAK; the device model takes an OUT whose toggle is not the one it expects as a repeat, ACKed with its data discarded and its toggle not advanced (USB 2.0, section 8.6.4), and counts it in `ToggleBad`. The `Cancel` case cancels a 1,024-byte bulk OUT after three packets (one a frame), checks that the part-done TD reads NoError and is still the controller's before the cancel and that every TD of the ED is software's after it, then sends a 64-byte transfer and another, each with the right toggle (`ToggleBad` 0, the first DATA1) and its bytes taken by the device; then cancels a transfer before its TD moved a packet, the carry kept. On the first form of the fix the case fails six checks with each compiler (the TD left owned, the toggle, the bytes of both transfers, and the two checks after the second cancel); after this fix, none. Altered copies of the fix: the condition-code test put back into `EdCarryFromHead`, `EdCarryFromHead` left out, the carry taken from a TD whose T's MSB is clear, `EdTakeBack` by condition code again; each fails the case.
