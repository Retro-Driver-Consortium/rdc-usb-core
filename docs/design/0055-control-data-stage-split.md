# 0055: a control transfer's data stage in as many descriptors as it needs, EHCI and OHCI (roadmap task 3.35)

Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). Built on branch `wt/ctlsplit` as sections 3, 4 and 5 have it, its readings in `docs/testing/control-data-split.md`, reading (C) of section 8 among them. Questions 450 to 453 and 455 are decided under the maintainers' standing instruction, each by its recommended option, not by the maintainers' own choice; an independent review agrees with them (with 450 once sections 4.2 and 4.3 were corrected, as they now are). Question 454, on which it did not agree, is answered by the maintainers' answer to rdc-usb-windows' question 640: (a).

**Its number.** 0055 and questions 450 to 455 are used by no other branch or worktree (0053, 0054 and 440 to 443 are branch `wt/wu14core`'s; 445 is taken).

**Its base.** Written at rdc-usb-core `d62efb2` (`dev`; since merged to `53d57f0`, which changes none of the files cited), and branch `wt/irqbuild` at `c0eb14b`, whose changes of `hcehci.c`, `hcohci.c` and `usbxfer.c` land first and whose line numbers are cited marked (i); unmarked ones are `dev`'s. `wt/irqbuild` changes no line of `EhciSubmit`, `CheckQh`, `EhciCancel` or `CheckEd`; in `QueueTds` it only renames the flag read for the interrupt bit (`UseIrq` to `IrqBuilt`). rdc-usb-windows `8e2a026`, rdc-usb-dos `55342ab` (each its `dev`), and rdc-usb-class-drivers' `dev`. It is the record task 3.35 asks for (record 0053, entry I1) and replaces 0053's section 4.1 and question 441.

**The specifications.** Cited by section: EHCI 1.0 (2.3.2, 3.5, 3.5.3, 3.5.4, 3.6, 4.10.2, 4.12), OHCI 1.0a (4.3.1, 4.3.1.2, 4.3.1.3, 4.4.2.3, 6.4.4), USB 2.0 (5.5.3, 8.5.3, 9.3.5), UHCI 1.1, xHCI 1.2 (4.11.2.2, 6.4.1). Read again for this record: EHCI 1.0, sections 2.3.2, 3.5.2 to 3.5.4, 3.6.2 and Table 3-19 (DTC), 3.6.3, 4.10.2, 4.10.3, 4.10.6, 4.10.8, 4.12.1 (its introduction, Do Start Split, and Do Complete Split to its IN responses) and 4.15.1.2 and 4.15.1.3 (SHA-256 `c58e21fc633794eaef2832e440ade26fbeaa79b33ca6d081ad28a54b53057f11`); OHCI 1.0a, sections 4.3.1.2 to 4.3.1.3.6, 4.4.2.3, 6.4.4.2 (its general TD part), 6.4.4.5.1 and 6.4.4.6 in part (`588a27e934e3fd17ade596321d482ffb2269db17576293cd646065abd59f2a98`); UHCI 1.1, 3.2.2 (SPD) and 4.1.3 (`ce6e77ffbb03e320a4407424d3f485a6cb450b20fde4185a6c67ef808ec223c2`); xHCI 1.2c, 4.11.2.2 in part (`0b06318005c3e0c8b896f2a002c2a3c78426b5fdacac4ad1cc02ffec15835190`), and xHCI 1.2, the head of 6.4.1. Each says what is cited of it. **Not read again: USB 2.0**, not at hand, whose sections 5.5.3, 8.5.3 and 9.3.5 are cited from knowledge.

## 1. The defect

| Core | Today | What the specification allows | What passes it |
|---|---|---|---|
| EHCI | `EhciSubmit` 2069 to 2077 (2075 to 2083 (i)): SETUP, one data qTD of `X->Length`, STATUS; `FillTd` 2003 writes five page pointers from `X->Phys` | Five page pointers; Total Bytes at most `5000h` (3.5.3, Table 3-16), and enough buffer pointers for it, so less the buffer's offset in its first page (4.10.6: 16 KB at any alignment) | `X->Length` above `5000h - (Phys & FFFh)`: from 16,386 bytes at offset `FFFh`, 20,481 at 0 |
| OHCI | `QueueTds` (1285 to 1296; 1293 to 1301 (i)): one data TD of all that is left, or with an OUT packet budget of one part of it | 0 to 8,192 bytes and one page crossing (the overview's statement of a TD); the upper 20 bits of `BufferEnd` replace those of the pointer at the crossing, and the remaining size is a 13-bit subtraction (4.3.1.3.1, 6.4.4.2): `2000h - (Phys & FFFh)` | From 4,098 bytes at offset `FFFh`, 8,193 at 0. The budget bounds an OUT only where set (never by default), and never an IN |

Found by reading; since read in an emulator: on Windows 98 SE and 2000 SP4 guests with rdc-usb-windows' EHCI driver (its `docs/testing/control-transfer-lengths.md`, on its branch `wt/ctllen`), and in the harness with the cores before the change (`docs/testing/control-data-split.md`, reading (C)). Not read on hardware. What QEMU's emulations do with it, by reading (QEMU commit `7c949c53e936aa3a658d84ab53bae5cadaa5d59c`): EHCI, `ehci_execute` refuses a token above `BUFF_SIZE` ("guest requested more bytes than allowed"); OHCI, `ohci_service_td` takes the length as `(be & FFFh) + 1001h - (cbp & FFFh)`, so a TD of three pages or more is served as a shorter one with no error.

**UHCI and the interim xHCI, checked.**

- **UHCI** (`UhciSubmit`; one TD a packet) has no such overrun: the control pipe has `(USB_DEV_DATA_MAX + 7) / 8 + 2` = 258 TDs (`hcuhci.c` 780 (i)), and a stage above 256 packets is refused `USB_ERR_PARAM` before `Qh[1]` is written (916 (i)). So 2,048 bytes at 8 bytes a packet, 16,384 at 64. The TDs already filled keep their Active bit but are linked from nothing, and `Used` stays 0. Toggle, short packet (`CheckQh` moves the queue to the STATUS TD) and `Actual` are per TD and right. It is a clean refusal, not a defect; question 453 is whether its limit stands.
- **Interim xHCI** (`XhciSubmit`): the stage is one Data Stage TRB and chained Normal TRBs cut at every 64 KB line, at most two pieces for 65,535 bytes; a short event in either gives its length from the piece's offset (`Off`), and the Status TRB's event completes the transfer. Right for every length to 65,535; the ring holds far more. No change.
- xHCI98's core (`candidate/xhci98`) does not serve the interim seam and was not studied here.

**Whether WINUSB 1.4-pre solves them** (maintainers: "If the old winusb has issues, do also check the new winusb has solved that"), by reading its source, nothing run (`src/core/ehci.c` SHA-256 `8d71b68b82491a7781374a94b9e7587572051984fc51e77dac82711789ea95db`, `ohci.c` `f7e1cef445c192ee90d9cf6af77da2657e698ce1fbe44da1dc6028447c6c586b`, `uhci.c` `b44b53fce306bdf3b58877ac10caf2353f2690a9da5d30a38fb90096104c52eb`, `usb.c` `5c6b6aba47a596c7fc3b078a0c3e2af3e218f26d79d6a00df552ca4378ecc879`, `usbwdm.c` `2eed3f050dbd671b47fb30a96bc420a5c0ea89ea3d76510230613de78ea4d6a4`; `src/nt/src/hcehci.c` `9a0a22c8ee2f5b0e652323254fc55ab1405034fbf9d639330f8fd9d3c64940ef`, `hcohci.c` `1738edd9d5021bf3c4e1e355a91210ae00ba3f38e09cf9b4b6d3164e3aec5920`, `hcuhci.c` `69154e16286617c3e8be702e57f138856fe4ebcf4b98b0be556084bd49a7ba13`). Its two lines differ, and neither solves them all:

| Defect or limit | `src/nt` | `src/core` | Is its fix right |
|---|---|---|---|
| EHCI, one qTD | **Not solved.** `EhciSubmit` and `FillTd` build one data qTD of `X->Length`, as here, and its `usbdi.c` (784) submits up to 65,472 bytes | **Solved.** `start_xfer` builds as many qTDs as needed (`qtd_fill`: five pages, cut to whole packets), the toggle flipped by the packets of each, every data qTD's alternate next the STATUS qTD; `check_pipe` passes over the Active qTDs after a short IN packet | Yes: it agrees with sections 3.1 and 3.2 in every point read. Bounds: 62 qTDs (never reached by 65,535 bytes); it allocates at the submit, and answers a failed allocation with everything freed. It counts the bytes of a short packet, and no STATUS. (Its SETUP qTD's alternate next is the queue's dummy; a retired SETUP leaves no bytes, so it is not followed.) |
| OHCI, one TD | **Not solved.** `OhciSubmit`: one data TD of `X->Length`, with no parts and no refusal | **In part.** `start_xfer` queues the stage as several TDs of at most two pages, all with buffer rounding; toggles by the carry after the first | No, in three ways. (1) The cut is at the pages' end, not at a whole packet: a buffer whose offset is no multiple of the packet size ends a TD in the middle of a packet (a data overrun on an IN; on an OUT a short packet, which ends the stage at the device). Its own submitters' buffers are aligned (`usbwdm.c`'s bounce buffer to 64 bytes, `usb.c`'s to a page), so they do not meet it. (2) With rounding on every TD a short packet in the middle retires as good and the controller goes on at once to the next data TD: an IN token to a device that has ended its data, before `check_xfer` sees the short TD and moves the head to STATUS (`ed_flush`). The software recovers the queue, but the device has seen a wrong token and may stall the request, STATUS with it. (3) Each `new_td` after the first is used without a test for no memory. Section 4.2's part avoids the first two by the packet cut and one data TD a part; the third does not arise (no allocation) |
| UHCI, 256 packets | **The same limit:** 258 TDs (596), refused above | **No such limit:** the TDs of a transfer are allocated with it, one a packet, so 65,535 bytes at 8 a packet are 8,194 TDs, refused only for no memory | Yes by reading: the toggles alternate, a short packet moves the queue to STATUS, `actual` is the sum. Its cost is an allocation of up to 260 KB of contiguous pool at the submit, which the lower edge here does not do at that level |

`src/core`'s own `usb_control` refuses above 4,096 bytes (`usb.c` 459), which on these controllers is one qTD and one TD at any offset, so its splits serve only `usbwdm.c`'s clients (the Windows 98 and ME bridge), whose stage is the `wLength` they give. No text of either line is taken; the packet cut, the alternate next and the toggle by packets are the specification's.

## 2. Who submits, and how long

`wLength` is 16 bits: 65,535 at most (USB 2.0, 9.3.5).

| Submitter | Longest | Note |
|---|---|---|
| `UsbControl` (enumeration, hub class, `UsbGetDescriptor`; `ReadConfig` and the enumeration cap the total at `USB_DEV_DATA_MAX`) | 2,048 (`usbxfer.c` 623) | From byte 64 of the device page, contiguous in one page: always one qTD, one TD |
| rdc-usb-class-drivers, all of `src/basic` and `src/adapt` | 2,048 | Through `UsbControl`; `RdcuClDevControl` refuses above `RDCUCL_Q_MAX_CONTROL`, answered 2,048 |
| rdc-usb-windows' `src/wdm/ehci/usbdi.c` | 65,472 (755) | A client's URB, on `Ep0` by `UsbSubmit` (505 to 523), from a contiguous buffer below 4 GB, page aligned (`MmAllocateContiguousMemory` of 4 KB, 64 KB or 256 KB), setup at 0, data at 64. One qTD holds 20,416 bytes there; 20,417 to 65,472 are the defect, reachable by any client driver. High speed and, through a transaction translator, full and low |
| rdc-usb-windows' `src/nt` and `src/vxd` | 2,048 | Neither calls `UsbSubmit`: their control transfers are `UsbControl`'s |
| rdc-usb-windows' Phase 21 (its task 21.1), not written: UHCI and OHCI under WDM | 65,535 | The UHCI and OHCI counterpart of `usbdi.c` |
| rdc-usb-dos `src` | - | No file of its `src` uses the seam's control path (`SetupPhys`, `UsbControl`) |
| `tests/harness` | 2,048 | `UsbControl` |

A host cannot cut a control transfer into several: `wLength` is one request to the device. So there is no work-round above the core but refusing.

## 3. EHCI

### 3.1 Submission

`EHCI_CTL_TDS` from 4 to 6: SETUP, up to four data qTDs, STATUS. (`EQH.Td` is an array of 80 already.)

The data stage is cut as the bulk path cuts it: each qTD but the last the whole packets within `room = 5000h - (phys & FFFh)`, that is `room - room % mp`, with `mp` the `MaxPacket`, or 8 when it is 0. `MaxPacket` of endpoint 0 is 8, 16, 32 or 64 (`usbenum.c` takes no other `bMaxPacketSize0`). `room` is never below `4001h`, so a piece is never 0. By a loop over every offset 0 to 4,095 and packet size 8, 16, 32 and 64, the longest stage, 65,535 bytes, takes at most four; at the WDM host's offset 64: 20,416, 20,480, 20,480 and 4,159.

1. **Counted first, refused before any qTD is written:** a stage the six qTDs cannot hold is `USB_ERR_PARAM`. A `Length` of 65,535 or less never meets it; the shared layer refuses the rest (section 5).
2. **Data toggle.** The queue head's DTC is set (`QhSetEndpoint`, bit 14), so each qTD brings its own toggle (3.6; 4.10.2). First data qTD DATA1; each next is flipped when the one before holds an odd number of packets, `len / mp` (exact, since only the last is not whole packets). STATUS DATA1, SETUP DATA0, as now. No packet crosses two qTDs, which also keeps a short packet's detection unambiguous.
3. **Links.** Next of each to the following one; **Alternate Next of every data qTD the STATUS qTD** (today of the one). STATUS's both T. The interrupt on completion stays on STATUS alone.
4. `DataTd` keeps the first data index; a new `NData` (a byte of `EQH.Pad`) the count.

A stage of one qTD is dword for dword what it is now; a test holds that.

### 3.2 A short packet in the middle

On an IN that ends with bytes left, the controller follows the Alternate Next pointer to STATUS (3.5.2; 4.10.2: Bytes to Transfer not 0 and its T bit 0): the data qTDs after it are never executed and stay Active. It does not halt. A device whose data ends exactly at a qTD's end, with less than `wLength` sent, sends a zero-length packet (USB 2.0, 5.5.3) into the next qTD, which is short by all its bytes and goes the same way. QEMU's `hcd-ehci.c` takes the Alternate Next in the same case, and its `spd` mark keeps a pre-queued IN from following a short one. The single qTD of today uses the same pointer, so this rests on nothing new in the controller. An OUT does not end short: it retires at 0 bytes left, or halts.

`CheckQh`: today, after a short control data qTD, `continue` reads the next qTD, which with a split would read Active for ever. New: for `control` and `i` in `DataTd .. DataTd + NData - 1`, `actual += TdLen - left`; when `left != 0` there, `i` is set to the STATUS's index less one, so the walk goes to STATUS directly. The passed-over qTDs' tokens are written 0 before the transfer is ended, on every path that ends it after such a jump (STATUS retired, or STATUS halted, where `QhIdle` does it): nothing of the controller's reaches them then (the overlay holds STATUS, both links T), and no Active qTD is left under an idle queue head, as `QhIdle` keeps it.

### 3.3 Errors, cancel, halt, timeout

- **A halt in data qTD k** (STALL included): the walk meets k first, since 0 to k-1 are retired and full (a short one would have gone to STATUS). `TokenStatus` as now; `Actual` the bytes of the qTDs before k (with one qTD it is 0, as today: what the halted qTD itself moved is not counted). `QhIdle` clears all six. `UsbTtClearReport` when not a stall, as now.
- **STATUS halts after a short stage:** the same jump meets it; `Actual` the data moved.
- **Cancel, close, reset, keep:** `QhUnlink`, `CheckQh`, `QhIdle`, `QhKeep` and `QhFree` go by `NTd` (6) and `X->Hc[0]`. A cancel mid-stage finds an Active qTD, so `CheckQh` leaves the transfer on the pipe and `UsbCancelPipe` aborts it with `Actual` 0, as now; a transfer whose STATUS retired before the unlink completes. A timeout is `XferSync`'s cancel. A kept queue head keeps its six qTDs. `EhciFail`, `FailPipe` and the host's halt read no qTD. A suspend leaves the queue in memory; the resume goes on from the overlay.
- **USBSTS:** a short packet sets USBINT at once (2.3.2) and the poll finds STATUS still Active; STATUS's interrupt on completion is the one that ends it. A short control IN does that today.

### 3.4 Pool and exhaustion

Two more 64-byte blocks a control pipe: 128 bytes, for at most 64 devices (`USB_MAX_DEVICES`) 8 KB, two of the pool's 512 pages, taken at the open and not at the submit. A failed open frees what it took (`QhAlloc` counts it, record 0003) and answers `USB_ERR_NOMEM`, as now. Nothing is allocated at submit, so no stage fails for memory midway.

### 3.5 Full and low speed through a transaction translator

The queue head's C bit, hub address and port and the split transactions work per packet, not per qTD (4.12): a qTD's end is the end of a packet's complete-split, with no new state. DTC and the Alternate Next hold alike. Clear TT Buffer is reported on a halt that is no stall and at a cancel (record 0023), both unchanged. Only the time differs: 65,535 bytes at low speed are 8,192 packets, seconds, the host's timeout to choose.

## 4. OHCI

### 4.1 Question 441 reconsidered

Record 0053 decided: refuse a stage one TD cannot hold. Judged against the rule (rdc-usb-windows' `AGENTS.md`: "Do not refuse what a client driver sends unless there is evidence the operating system's own USB stack refuses the same input"):

- **For the refusal.** Microsoft's "USB transfer and packet sizes" (the page "USB Bandwidth Allocation" of its Windows driver documentation) gives the system stack's own limits for a control transfer: 64 KB at high speed on EHCI and 4 KB at full and low speed on EHCI, UHCI and OHCI (Windows XP to 7), 4 KB on the default endpoint on Windows 2000. Read since on guests in an emulator (rdc-usb-windows' `docs/testing/control-transfer-lengths.md`): the stacks of Windows 98 SE, ME, 2000 SP3, 2000 SP4 and XP SP3 each took 4,096 bytes and refused every longer length read; the 64 KB at high speed was not found on XP SP3. One OHCI TD takes at least 4,097 bytes at every offset, so on those systems a refusal above it refuses nothing the table says the system accepts.
- **Against it.** The table says nothing of Windows 98 and ME, whose stack serves the same controllers, so there the rule is not met. It was documentation, not a reading (the readings above came after, and include 98 and ME). The limit would depend on the buffer's offset (4,097 to 8,192 bytes), which no contract can give as one figure; a flat 4,096 would take away stages between 4,097 and 8,192 that work today. A device that works behind a high-speed hub on EHCI (section 3) would be refused on an OHCI.
- **The cost 0053 saw** (a short packet halting a TD without buffer rounding, or with it going on to the next data TD) is that of queueing several data TDs at once. With one data TD a part there is no such case, and the part mechanism (record 0009's, in `QueueTds` and `CheckEd`) is there: it sends the next part when the last has retired, its toggle from the ED's carry, for a control OUT with a budget.

**So OHCI splits, in parts of one data TD** (question 450, option (b) of 441). The refusal is arguable on Windows 2000 and later and not on 98 and ME; the split is small.

### 4.2 The part

- **Length.** First selected: `len` the least of what is left, the budget's share (an OUT with `OutPackets`: `(OutPackets - 2) * mp`, as now) and `room = 2000h - ((Phys + done) & FFFh)`. Then, when `len` is less than what is left, **the selected length** rounded down to whole packets: `len -= len % mp`. (Not `room - room % mp`, which would put back what the budget took away: offset 0, `OutPackets` 3, 64 bytes a packet and 4,096 bytes select 64, and stay 64.) `room` is at least `1001h` and the share at least one packet, so no piece is 0.
- **Parts of 65,535 bytes.** IN at any setting, and OUT with no budget (the default): at most 16, at 8, 16, 32 and 64 bytes a packet (16 at offsets 2 and `FFFh`, 15 at 1, 9 at 64, 8 at 0, by a loop over every offset). OUT with a budget: the greater bound is the budget's, the stage over `(OutPackets - 2) * mp`, up to 8,192 parts (`OutPackets` 3, 8 bytes a packet), 1,024 at 64; with 32, 274 at 8 and 35 at 64. Those are the parts of today's budgeted OUT too: the page bound changes none of them while the share is at most 4,097 bytes.
- **Built as now:** SETUP in the first part (DATA0), the part's one data TD with buffer rounding, its toggle DATA1 in the first part and the ED's carry after that (each part but the last ends on a whole packet, and the carry is written as a TD retires, 4.3.1.3.4, 6.4.4.6; the section's convention that control TDs name their toggle covers SETUP, the first data TD and STATUS, which do; a later data TD takes the carry by the rule for every general TD whose toggle field's most significant bit is 0, as a budgeted OUT's does now), STATUS (DATA1) in the part that takes the last of the data. A stage of one TD is TD for TD what it is now. Rounding on a data TD that ends its part is right whether or not it ends the stage, since no data TD of the stage is queued behind it: **a short packet retires with NoError and halts nothing.** Nothing is queued without rounding, so DataUnderrun does not occur.
- **Short in the middle.** `CheckEd` finds the part retired with NoError and the data TD's `CurrentBufferPointer` not 0, the specification's own mark of it (4.3.1.3.6.2; a zero-length packet leaves it at the TD's start: 0 bytes). For an IN with STATUS not yet queued it sets `X->Hc[1] = X->Length`, so that the next part is STATUS alone, which the tail of `QueueTds` builds (no data TD, `DataIdx` FFh). `X->Hc[2]` already sums the parts, so `Actual` is right. A short packet in the last part finds STATUS already queued, as now.
- **`X->Hc[3]`**, for control: 0, 1 SETUP queued, **2 STATUS queued**. `CheckEd`'s continuation becomes, for control, `Hc[3] != 2`, else as now; after a short packet `Hc[1]` equals `Length` with STATUS still owed, which today's test would take for the end.
- **TDs.** SETUP, data, STATUS and the dummy: the four `QueueTds` asks for. `OHCI_MAX_TDS` stays 12 and the pool is untouched. (The whole stage queued at once would need up to 16 data TDs, and the halt.)
- **Budget.** Its two steps kept for SETUP and STATUS are unchanged; a STATUS-only part exists only after a short IN, which no budget touches.

### 4.3 Time, errors, cancel

- **Time.** A part starts when the one before is seen retired: the done queue is written back at the next frame (DelayInterrupt 0) and then polled. With interrupts on the handler wakes the poll (the part's last TD interrupts; record 0052's `DoneHeld` leaves the queue to the handler). The device sees only a pause between packets. **With no budget, and for every IN:** at most 15 gaps of the host's poll period when polled: 150 ms at 10 ms, under a second at 55 ms, beside about 55 ms on the wire at full speed; what `UsbControl` sends is one part. **An OUT with a budget** pays a gap a part, as it does now: 65,535 bytes at 8 bytes a packet with `OutPackets` 3 are 8,192 parts, about 82 s at a 10 ms poll (450 s at 55 ms); `UsbControl`'s 2,048 bytes take 256 parts there (2.6 s at 10 ms, 14 s at 55 ms, past its default 5,000 ms), 32 at 64 bytes a packet, 9 and 2 with `OutPackets` 32. The budget is a setting for an emulator, none by default (record 0009); the record neither shortens nor lengthens this.
- **Timeout and accounting with a budget.** The caller's timeout runs over the whole transfer, not a part: one that ends between parts cancels it as one between polls does (`Used` 0, no TD out, no further part under `Cancelling`), aborted with `Actual` 0 and reported `USB_ERR_TIMEOUT` by `XferSync`, although the device has taken the earlier parts; its control endpoint starts again at the next SETUP. A host that sets a small budget chooses its timeouts with it. `Actual` at an end that is no abort is `Hc[2]`, the sum of the parts retired, and the current part's bytes, whichever bound ended each part; `Hc[1]` counts what was queued, never what was moved, and is not answered.
- **STALL or an error in a part:** as now: `CheckEd` takes the rest back, moves the head past it and clears the halt. `Actual` is `Hc[2]` and what the part moved.
- **Cancel, timeout:** with `Cancelling` set no poll queues a part (as now); a part retired during the cancel leaves the transfer for `UsbCancelPipe` to abort. The STATUS-only part is a part like any other. The toggle a cancel keeps (record 0029) does not matter to control: SETUP's TD names DATA0. `OhciFail`, the close and `DmaKept` go by the ED and `TD_OWN`, unchanged; a transfer between parts has no TD out.
- **Between parts** another submission on the pipe is refused `USB_ERR_BUSY` (`p->Cur` set), as now.

## 5. The shared layer and the contract

`usbnt.h`, at `UsbSubmit` and `USB_XFER`, says of a control transfer (text, no new call):

- `Length` is the length of the data stage, 0 to 65,535, which is the `wLength` of the packet at `SetupPhys` (and `Setup`); no core reads `wLength` or compares the two. 0 is no data stage: SETUP, then STATUS IN, `DirIn` not read. As built.
- `Phys` is physically contiguous; **a control transfer takes no page list.** The cores step through pages from `Phys`, so a buffer whose physical pages are not contiguous is the host's to bounce (the WDM host copies into its own). No core bounces, and physical addresses stay below 4 GB (`AGENTS.md`).
- `UsbSubmit` refuses with `USB_ERR_PARAM`, before any core sees it, a control transfer of `Length` above 65,535 or with `Pfn` set. Today a list is ignored and `Phys` used. No submitter does either (question 452).
- **Per core:** EHCI, OHCI and the interim xHCI take every stage to 65,535 at every offset and packet size. **UHCI takes 256 packets** (2,048 bytes at 8, 16,384 at 64) and answers `USB_ERR_PARAM` above (question 453).
- **Where splitting cannot hold:** nowhere on the two cores for a legal `Length`. The answer for a stage a core cannot build is `USB_ERR_PARAM` from `UsbSubmit`, nothing queued and nothing sent. Beside it stand, as now, `USB_ERR_NOMEM` at the open and OHCI's `USB_ERR_BUSY` at a submit while TDs of an earlier transfer are still out on the done queue past the cancel's 10 ms (record 0024); `CheckEd` queues a later part only once every TD of the part before has come back.

`UsbControl` keeps its 2,048.

## 6. Hosts

**Meanwhile.** rdc-usb-windows' EHCI driver: control requests above 20,416 bytes meet the defect (exact for its buffers; record 0053's 16,384 is the figure for any offset). A client's request cannot be cut, so until the fix is pinned the driver either ends those or leaves them as they are. The maintainers chose the first (question 454, that repository's question 640): its branch `wt/i640` at `1431ac9` ends them, to be taken out when it pins this record's fix. No other host or class needs anything.

**After.** `usbdi.c` drops the meanwhile limit; it may raise 65,472 to 65,535 (a buffer above 64 KB is then its 256 KB class, of which it holds none ready). Phase 21's OHCI host needs no limit; its UHCI host meets 256 packets, and Microsoft's table gives 4 KB on UHCI's default endpoint, so at 8 bytes a packet it would refuse 2,049 to 4,096 that Windows takes: **UHCI's split is needed before that host** (question 453). rdc-usb-class-drivers and rdc-usb-dos: nothing.

## 7. Files and the arrival checks

`src/ehci/hcehci.c`, `src/ohci/hcohci.c`, `src/common/usbxfer.c` (`UsbSubmit`), `src/include/usbnt.h` (comments), their entries of `scripts/arrival-usbnt` (`permitted-src.json`, `ranges.json`, `src-usbnt.json`) and `src/ARRIVAL-usbnt.tsv` with a reason naming this record, the tests of section 8 with `scripts/test-usb.ps1` and `tests/host/README.md`, a record in `docs/testing/`, the roadmap. Not `hcuhci.c` nor `hcxhci.c`. No text of WINUSB: written from the specifications and this repository's own bulk path. Built on `wt/irqbuild`'s merge. `test_sched_ehci.c` uses `EHCI_CTL_TDS` (2060) and follows it; `test_ehci_sleep.c`, `test_hubmtt.c` and `test_ttclear.c` read `DataTd` for stages of one qTD and stand.

## 8. Tests

**Host:** `test_ehci_ctlsplit.c` and `test_ohci_ctlsplit.c` (new, with the device side of a control transfer in `ctldev.h`; each includes its core as `test_zlp_ehci.c` does), with a model that walks the qTDs through the overlay, or the ED and its TDs, as the controller does, the Alternate Next, DTC and the ED's carry among it.

1. EHCI: IN and OUT of 1, 64, 2,048 (dword for dword the parent's), 20,416, 20,417, 20,480, 20,481, 32,768, 65,472 and 65,535 bytes at offsets 0, 1, 64, `FC1h` and `FFFh`, packets of 8, 16, 32 and 64. No Total Bytes above `5000h` less the offset; every page pointer the right page; lengths that sum; every one but the last whole packets; the toggle of each packet alternating across qTDs; the bytes at the right addresses.
2. EHCI: a short packet in each data qTD (1 byte, a packet less one, 0 bytes at its start), then STATUS, `Actual` exact; a stall, a transaction error and babble in each data qTD and in STATUS; STATUS halted after a short packet; a poll between each two retirements leaves the transfer on the pipe; no Active token after the end; a second transfer after each; a cancel at each retirement; full and low speed behind a translator, the report made where today.
3. EHCI: the open failing at each of its seven allocations, all given back.
4. OHCI: 4,096, 4,097, 4,098, 8,192, 8,193, 16,384 and 65,535 bytes at the same offsets, IN and OUT, budgets 0, 3 and 32: no TD over two pages; toggles across parts by the carry; one SETUP, one STATUS; rounding on each data TD; ControlListFilled set at each part.
5. OHCI: a short packet in each part (0, 1, a packet less one byte), then STATUS alone; exactly `wLength`; a stall in each part; a cancel before, in and after each part and before STATUS; `Actual`; a done queue returned late; `OhciFail` between parts.
6. The shared layer: `Pfn` set and 65,536 bytes refused, the core not called; 65,535 given to it. UHCI: 256 packets taken, 257 refused, the pipe good after it. Interim xHCI: 65,535 bytes across a 64 KB line, short in each piece, where its cases do not cover it.

**Altered copies, each to fail a named case.** EHCI: `EHCI_CTL_TDS` 4 and 5; `5000h` as `5001h` and `4000h`; the whole-packet cut left out; the toggle never flipped, always flipped, flipped on even; the Alternate Next on the first or the last data qTD only; `NData` one off; the jump to STATUS left out, or one too far; `Actual` of the first qTD only; the passed-over tokens not cleared; the refusal after a write. OHCI: `2000h` as `2001h` and `1000h`; the cut without the packet multiple; DATA1 in every part; `Hc[3]` never 2 (a second STATUS), 2 too early (no STATUS); a short packet not ending the stage; `Actual` of the last part only; a SETUP in each part; rounding left off. Shared: each refusal left out.

**Existing suites** whole, their expectations unchanged, `test_ohci_parts` among them; `build.ps1`.

**Harness (QEMU).** A large stage **cannot be read on an unaltered QEMU, with any device**: `USBDevice.data_buf` is 4,096 bytes (`include/hw/usb.h` 249) and `hw/usb/core.c` stalls a longer `wLength` (143 and 284), passed-through devices included as far as they go through it; 4,096 bytes is one qTD and one TD at any offset. Read at the commit of section 1: `usb.h` SHA-256 `45a4c5131bf201600a2127fce81d1cc538ab02e5e8245bf564053d94fd362032`, `core.c` `469715cad14010331ec896a9882ebe2f70ced97f61fa148a0d09c2f9587f5547`; the QEMU that runs a reading is checked again. What can be read:

- (A) Every harness configuration as it is: the ordinary control path on the emulated EHCI and OHCI.
- (B) An altered copy of the cores whose piece is one packet (in a local copy, no switch in `src/`; EHCI's count of qTDs raised in it): a `GET_DESCRIPTOR` of the configuration with `wLength` up to 2,048 to a device with a descriptor of a few packets or fewer (`usb-storage`, `usb-audio`, `usb-kbd`), so that the short packet falls in a middle piece; on OHCI also OUT, by `tctlout` on `usb-net`, with no budget. A high-speed device of QEMU with a control OUT data stage was not found, so EHCI's OUT is read by host tests and (C).
- (C) A QEMU built locally with `data_buf` of 65,536 and one test device (a vendor request that returns or takes a pattern, cut short at a byte asked for, at high and full speed): stages of 65,535 on EHCI and OHCI, as question 315's local model was used; no part of it tracked.

Task 3.35's text asks for no real device (question 420).

(A), (B), (C) and the host tests are read (`docs/testing/control-data-split.md`, which says what (B) does not show and (C) does). The harness carries (C) as configurations named `ctl-`, which run only in such a QEMU (`tests/harness/README.md`).

## 9. Questions

450 to 453 and 455 are decided under the maintainers' standing instruction, by the recommended option of each, not by the maintainers' own choice; an independent review agrees with each (450 with its two corrections made). 454 is the maintainers'.

- **450. OHCI's data stage above one TD** (section 4.1; supersedes question 441): (a) refused, 441's decision; (b) split in parts of one data TD (recommended: the mechanism is there, nothing halts, no evidence for a refusal on Windows 98 and ME, and an OHCI WDM host is planned); (c) split, the whole stage queued with rounding off. Decided as (b).
- **451. EHCI's qTDs of a control pipe** (section 3.1): (a) six, taken at the open (recommended); (b) taken at the submit from the pool; (c) the 80 of a bulk pipe. Decided as (a).
- **452. Where an impossible control transfer is refused** (section 5): (a) in `UsbSubmit`, a `Length` above 65,535 or a page list (recommended); (b) in each core; (c) not at all. Decided as (a).
- **453. UHCI's 256 packets** (sections 5 and 6): (a) kept and stated in the contract, its split a task of its own before rdc-usb-windows' task 21.1 gives UHCI a client (recommended: it refuses cleanly and no submitter reaches it); (b) split here, in parts. Decided as (a).
- **454. The WDM EHCI host meanwhile** (section 6): (a) it ends what one qTD cannot hold, above 20,416 bytes, until it pins the fix; (b) it is left as it is until then. Answered as (a) by the maintainers' answer to rdc-usb-windows' question 640 (maintainers: "Refuse above 20,416 (Recommended)"), built on that repository's branch `wt/i640` at `1431ac9` and to be removed when it pins this record. Before the answer: the view for (a): the request is not served now either, the qTD is one the specification does not allow, the client may be given bytes that are not the device's, and a limit of the host taken out by the fix is not a check of the client. The independent review's, against it: at high speed Windows takes 64 KB by Microsoft's documentation, so refusing a valid request conflicts with that repository's rule (`AGENTS.md`), and it is not this record's, nor a standing instruction's, to set the rule aside. Nothing here waits on it.
- **455. The large stage read** (section 8): (a) (A), (B) and (C) before 3.35 is ticked (recommended); (b) (A) and (B); (c) the host tests alone. Decided as (a).

## 10. Order

After `wt/irqbuild` and this record's review: EHCI, OHCI and the shared layer, each a commit with its tests, on one branch; then the readings. Record 0053's section 4.1, question 441 and task 3.35's line say so since this record's merge of `dev`.
