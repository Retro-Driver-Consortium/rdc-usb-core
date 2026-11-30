# 0025: the xHCI quirks' remaining pieces: a configuration write with a wait, the shutdown entry, and two contract sentences

Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). The blanket agreement for existing records applies (roadmap, "Decided"). Written before its code.

## 1. Why

rdc-usb-windows's roadmap question 103 was answered (maintainers: "In the engine move (Recommended)"): the services xHCI98's last controller quirks need, a configuration write with a wait between reads and a shutdown entry, are added in the engine move's later steps, and the quirk pieces move with them; DOS gets the quirks when it switches to the moved core. The pieces still in the Windows driver's `rdcu_hcd_quirk.c` (rdc-usb-windows `src/wdm`), as `candidate/xhci98/xhci_quirkctl.c`'s header lists them:

- the ASMedia ASM1042A's flow-control write (Q9), made through configuration space with a 50 us stall between reads of its control byte, after every path that leaves the controller reset or restored;
- the AMD Raven2 bit cleared before each suspend (Q16);
- the two shutdown quirks, the Intel routing handed back to the EHCI (Q4) and the reset after the halt (Q5), and the shutdown's log flush;
- the stuck-link arming after a resume that restored (Q12);
- the control link's no-op test (Q14a), which needs a device's speed.

The message-interrupt decision (Q1) and the reading of the settings and of the controller's identity stay with the host by design (question 103's text).

The same record carries two sentences of `src/include/rdcuhost.h` that the executor's move owes: the transfer's ownership comment (rdc-usb-windows's executor note, section 12.4) and the atomic add's narrowing (section 6 below).

## 2. What the contract already gives

No new service is needed for the configuration write with a wait. The contract (record 0006, choice 12 (a), G10) declares `RdcuSvcPciRead` and `RdcuSvcPciWrite` on the controller's own configuration space, in work context, and `RdcuSvcStall`, a short busy-wait callable in any context. Q9's write is a sequence of these: read the control byte until its write bit clears, at most 1,000 reads 50 us apart (`XhciQuirkAsmWait`, the pure loop already in `xhci_quirk.c`); two dword writes and a byte write; the wait again; two dword writes and a byte write. Each stall is one call of 50 us; each of the two waits is bounded at 50 ms of busy time, the whole write at about 100 ms, in work context with no lock of the contract held, which is where the source ran it (PASSIVE_LEVEL, in D0, under the power gate or at the start before the thread exists).

The shutdown entry is record 0006's G13, `RdcuCtlShutdown` (declared optional in `rdcuhost.h`): work context, no other entry of the controller running, not a stop, returns whether it did anything; the flush's coordination stays with the host.

## 3. What changes

In the interim seam of the executor's move (rdc-usb-windows's executor note, section 12.10), where the core's functions still take `XHCI_CORE` and are called by the Windows host directly, the pieces move into `candidate/xhci98/xhci_quirkctl.c` from xHCI98's `src/hcd_quirk.c` by `scripts/arrival/hcd-ranges.json`, as the earlier quirk entries did:

1. **Q9, the configuration write with a wait** (`HcdQuirkAsmFlow` with its helpers: the window test, the byte read, the write, the control byte's read, the stall, the wait; the quirk's note and its publication to the counter block). The configuration access is the core's existing seam call `HcdSvcConfigSpace` (`hcd_svc.h`, the interim form of `RdcuSvcPciRead` and `RdcuSvcPciWrite`), and the stall the kit's stall the core's files already make (the interim form of `RdcuSvcStall`). Called by the host at the start, after the recovery and after a resume, as now.
2. **Q16, the AMD bit before a suspend** (`HcdQuirkSuspend`). The test of the host's own state (a started lifetime with its BAR mapped, the device in D0) is the host's: it passes its verdict as an argument (none, not started, not in D0), the interim form of `RdcuCtlSuspend`'s precondition. The window, size and all-ones tests and the read-modify-write are the core's.
3. **Q4 and Q5, the shutdown entry** (`HcdQuirkShutdown` and Q4's one-register write). The host passes the same readiness verdict and whether the port switchover's lifetime allows the routing write (`XhciPswShutdownAllowed` on the switchover's state, the host's until the switchover moves). The test build's stand-in for a listed controller (the modelled registers written 0) stays with the host, before the call, and the host marks the switchover model's moment around the call, so the model's accesses are labelled as before. Returns whether either quirk was attempted, as now; the host then flushes the log. This is `RdcuCtlShutdown`'s body for xHCI98's core, without the host's preconditions, which the contract form states as the caller's (a controller started and in D0).
4. **The shutdown's log flush stays with the host** (G13): the ticket, the thread's wake and the bounded wait for the thread's acknowledgement (`HcdQuirkShutdownFlush`, `HcdQuirkFlushAck`) are the host's thread's.
5. **Q12, the stuck-link arming after a resume** (`HcdQuirkResumed`): it writes the core's port records (`XHCI_CORE.Ports`), then makes Q9's write; it moves whole.
6. **Q14a, the link no-op test** (`HcdQuirkLinkNoOp`): the quirk's test is the core's; a device's speed class is asked of the host through the seam (`HcdDeviceSpeedClass`, which reads the core's port map and device record and moves with the hub's files). The transfer path's call of it (`xhci_xferio.c`) becomes a call within the core.

What stays: Q1's decision and its identity cache, the reading of the quirk values and of the controller's identity, the quirk start's reading (`HcdQuirkStart` reads the host's settings; it calls the moved Q9), the shutdown's flush, and the order of every call in the host's start, recovery, suspend, resume and shutdown paths. No quirk's behaviour, default or setting changes.

## 4. Context of each moved piece

| Piece | Context, in the contract's terms |
|---|---|
| Q9's write and its waits | work; no contract lock held; may busy-wait up to 50 ms in 50 us steps in each of its two waits, about 100 ms in all |
| Q16 | work; the host's suspend path (its power gate held); no contract lock held |
| Q4 and Q5 | work; no other entry of the controller running (the host's shutdown path, its power gate held) |
| Q12 | work; the host's resume path |
| Q14a | any; controller lock held or not |

## 5. The transfer's ownership comment

The completion pass (rdc-usb-windows's executor note, section 12.4) hands the host's callback a copy of the transfer, taken under the controller lock before the record's release, because the record's host part, where the owner's transfer lives, is given to the next waiting request at the release. The ownership comment of `RDCU_XFER` in `rdcuhost.h` gains the sentence: "While the executor's move is in its interim (rdc-usb-windows's executor note, section 12.4), the callback may be given a copy of the transfer, taken before the owner's storage is reused for its next request; its Status, Actual, Context and Core[1] are the transfer's, and Core[2] to Core[5] carry this interim's words for the host's callback (the park's handle and parent, the containment, whether the ring had it)."

## 6. The atomic add, narrowed to one step

`RdcuSvcAtomicAdd` is narrowed to a delta of +1 or -1 (decided for the work, open to the maintainers). It stays one indivisible step, a full barrier, and returns the new value. Every caller in `candidate/xhci98` (`xhci_staging.c`) adds exactly +1 or -1. Why: a true add of any delta needs `LOCK XADD` or `CMPXCHG`, both of the 486 and later, which a DOS host on a 386 cannot give; Windows 98's kernel exports only `InterlockedIncrement` and `InterlockedDecrement` (with the exchange). Keeping any delta would leave the contract promising what Windows 98 cannot deliver. A delta other than +1 or -1 is the caller's error: a debug build of the Windows host reports it (a print: the kit's assertion is not among Windows 98's exports), and the Windows 98 host's implementation keeps only the two interlocked calls. The contract's minor version goes from 2 to 3 with this sentence (record 0006, "How the contract is versioned and changed").

The options weighed: (a) accept a run of single steps for another delta, which the contract's one-step statement does not allow; (b) narrow the add to +1 and -1, chosen; (c) require an indivisible add of any delta through new assembly (a design record of its own), which a 386 cannot run.

## 7. How it is tested

- `scripts/arrival-usbnt/ranges.py check --map scripts/arrival/hcd-ranges.json` and `strip_compare.py`: 0 differences; `find_citations.py` over the changed files: 0.
- `xhci_quirkctl.c` and the files that include its header compiled alone as host units in the four variants of the executor's move; the candidate's host suites, which already test `XhciQuirkAsmWait`, `XhciQuirkOutcome` and the packed words.
- rdc-usb-windows: the arrival check, its self-tests, the four images built with their imports as before, the text, import and settings checks, its host suites; one emulator reading of Windows 98 SE (no listed quirk is on in that machine, so the reading shows the paths around the calls, not the quirks' own writes).
- Not testable on an emulator: Q9, Q16, Q4 and Q5 on their hardware; the test build's switchover model covers Q4's writes on the modelled registers.

## 8. The log line for a Renesas controller with no firmware, and the xHCI 0.96 TD Size check

Windows task 18.6 (rdc-usb-windows's design record 0067, sections 4.1 and 5.3) leaves two items to this core. Adopted for the work, open to the maintainers; questions 1474 to 1476.

### 8.1 The log line

WINUSB's start logs, when Controller Not Ready (USBSTS bit 11) stays set after its wait and the controller's vendor is 1912, that the controller has no firmware ROM and needs a firmware loader (`external/WINUSB/src/core/xhci.c`, lines 962 to 964; `external/WINUSB/MANUAL.md`, line 680). WINUSB's note asks for that line and nothing more: the card is refused as any controller whose Controller Not Ready never clears is, and no loader is carried (the firmware is a third-party file, never tracked; record 0067, section 4.1).

What changes: `xhciReset` (`src/xhci/xhci_init.c`), at its first wait, for Controller Not Ready to clear before the reset, when that wait runs out, makes one note, `start.renesas.nofirmware`, whose value is the controller's identity, when the start is at PASSIVE_LEVEL (not the in-place recovery), USBSTS did not read all ones (a controller that does not answer says nothing about firmware) (the wait runs out otherwise only with Controller Not Ready still set) and the identity read at init (`PciVendorDevice`) is 1912:0014 (uPD720201) or 1912:0015 (uPD720202), the two devices record 0067 names. The identity test is `xhciRenesasNoRomId`, a small function of `xhci_init.c` beside it (not in `xhci_quirk.c`: the suites that include `xhci_init.c` do not all link that file, and the test is no quirk). The start is refused exactly as before.

What stays: no setting, no table entry in the quirk list (`XHCI_QK_*`), no register of the controller written. It is a quirk only in being a fact about two identities; it changes no behaviour, so it has no mode and no counter.

The limit, stated: the note says what a Renesas card whose Controller Not Ready never clears is most likely missing. A card with its firmware whose Controller Not Ready is stuck for another reason makes the same note. The card's own firmware status registers (configuration space, in its data sheet) tell the two apart; they are not read here (no data sheet is tracked, and `AGENTS.md` takes register layouts from the specification, not from memory), so the symptom WINUSB uses is the test. Not read in a guest: no card without firmware is available.

The options weighed (question 1474): (a) the line for the two devices, as above (recommended: record 0067's wording; the vendor-wide test of WINUSB would name a firmware loader for the uPD720200's relatives it was never written for); (b) the line and a quirk setting that turns it off (nothing to turn off); (c) the line for the whole vendor, as WINUSB. Question 1476: how the missing firmware is told: (a) the symptom, as above (recommended); (b) the firmware status registers, after a data sheet is read.

### 8.2 The xHCI 0.96 TD Size

Record 0067 (section 4.1) lists `XhciTdSizeFormOf` as not yet checked against the xHCI 0.96 specification. The core's rule below 1.0 (`src/xhci/xhci_xfer.c`, `xhciXferTdSize`, with the form chosen by `XhciTdSizeFormOf`, `src/xhci/xhci_caps.c`): the bytes of the TD from the TRB's first byte to the TD's end, in units of 1 KB rounded down, held to 31 (the field is five bits, xHCI 0.96, section 6.4.1.1), and no zeroing on the last TRB, which carries its own length in KB.

The check: the 0.96 specification's text is not on this machine and is third party, so it is not tracked; the rule is read from its two witnesses. Linux's `xhci_td_remainder` (`drivers/usb/host/xhci-ring.c`) for a controller below 0x100 returns `(td_total_len - transferred) >> 10` before its last-TRB test, with `transferred` the bytes before this TRB; and the discussion that cites section 4.11.2.4 on the linux-usb list states it as the bytes remaining in the TD including this TRB, an estimate, shifted right by 10, the last TRB's example being its own 100 bytes giving 0. The core's code is the same on every point: `(totalLength - (lengthSum - length)) >> 10` is the bytes from this TRB to the end, the cap is `XHCI_TRB_TD_SIZE_MAX`, and the last TRB is not cleared in this form. So no change to the code.

Tested (`tests/host/test_xhci_quirk96.c`, beside `tests/xhci98/test_xfer.c`'s cases of record 0030): the form chosen at 0x0000, 0x0090, 0x0095, 0x0096, 0x0099, 0x00FE and 0x00FF (KB) and at 0x0100, 0x0110, 0x0120 and 0x0200 (packets); one TRB of 1, 511, 512, 1023, 1024, 1025, 2047, 2048, 31743, 31744, 32767 and 32768 bytes (0, 0, 0, 0, 1, 1, 1, 2, 30, 31, 31, 31); the zero-length TD; TDs of two TRBs cut at 1 KB and inside it, both TRBs of each.

Not done: the reading against the specification's own page, and a read of a 0.96 controller (the emulator's override of HCIVERSION, `qemu.hciversion`, is the only 0.96 the project has met). Question 1475: (a) the code stays, checked against the two witnesses and tested at the boundaries, task 18.6's check closed on that (recommended: the witnesses agree with each other and with the code, and the field is a hint the controller may ignore); (b) task 18.6's check stays open until the specification's page is read; (c) change the form.

### 8.3 How it is tested

`tests/host/test_xhci_quirk96.c`, registered in `scripts/test-usb.ps1` beside `test_xhci_zero64`, which includes `xhci_init.c` as that suite does: the note for 1912:0014 and 1912:0015 with Controller Not Ready stuck (value the identity, no write, the start refused), none for the two devices' neighbours, the identity's words reversed, 1033:0194, an Intel controller and an identity never read, none for a USBSTS that reads all ones, none on the in-place recovery, none for a Renesas controller that is ready, whose reset completes; the identity test's eight neighbours; and section 8.2's cases. Altered copies (of `xhci_init.c`, `xhci_xfer.c`, `xhci.h` and `xhci_caps.c`), each failing the suite: the first identity changed, the device test widened to the vendor, the recovery test dropped, the note removed, the cap of 31 lowered to 30 (`xhci.h`), the shift changed from 10 to 9 and the TRB's own bytes left out of the remainder (`xhci_xfer.c`), the form's boundary moved from below 1.0 to at or below it (`xhci_caps.c`), and the all-ones test dropped. The two regions of `xhci_init.c` are in `fragments/quirk96/scripts/arrival/permitted-adapt.json`. `docs/testing/xhci-quirk96.md` records the run.
