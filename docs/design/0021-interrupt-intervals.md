# 0021 - Interrupt-transfer intervals in the UHCI, OHCI and EHCI cores

**Status: Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). Roadmap question 31 records the maintainers' five answers.** Section 9 records what was settled in the building and the host readings in `docs/testing/interrupt-intervals.md`. It changes the behaviour of `src/uhci/hcuhci.c`, `src/ohci/hcohci.c` and `src/ehci/hcehci.c` by regions of `scripts/arrival-usbnt/permitted-src.json` with their reasons, as records 0010, 0012 and 0016 do, and adds a small file written new to `src/common`; `candidate/usbnt` keeps WINUSB 1.4's text unchanged. Record 0022 (bandwidth and transaction-translator placement) builds on the layout chosen here; record 0023 (Clear TT Buffer) does not depend on it.

## Decided

- **Interrupt intervals are parity work** (question 8; the maintainers adopted the split of the parity work put to them, as `docs/roadmap.md`, "Decided", records it): "interrupt-transfer intervals (today every interrupt endpoint is polled every frame, and EHCI uses microframe 0 only)", each parity item under a design record of its own (task 3.21). Entered in record 0003, UHCI question 1 and question 3 of all three.
- **The questions of this record** (`docs/roadmap.md`, question 31): answered one by one by the maintainers, each as adopted for the work and entered beside its question; the maintainers first declined to accept all of them at once.

## What this record is

**What changes.** Each of the three cores builds, at its start, a static tree of periodic heads with 32 leaves (one per frame modulo 32), and links each interrupt endpoint's queue head (UHCI, EHCI) or endpoint descriptor (OHCI) under the node of its polling period instead of under one head every frame visits. The period comes from `bInterval` by one shared rule (section 3). The EHCI core sets each periodic queue head's S-mask from the endpoint's period and phase, so that a high-speed endpoint with an interval below one frame is polled in more than microframe 0, and one of a longer interval in the microframe chosen for it. The EHCI core's interrupt queue heads take the endpoint's high-bandwidth multiplier (`USB_PIPE.Mult`) in place of a fixed 1 (question 4).

**What stays.** Control and bulk schedules; isochronous placement (the transfer descriptors linked straight into the frame list in front of the periodic heads, `IsoLink` in the UHCI and EHCI cores, the isochronous ED list behind the interrupt EDs in the OHCI core); the split S-mask and C-mask of full- and low-speed interrupt endpoints behind a transaction translator, start-split in microframe 0 and complete-splits in 2 to 4, until record 0022 places them; the unlink waits (2 ms after a periodic unlink in all three cores); the interrupt claim and the removal mark (record 0012); the doorbell's handshake and its keep (record 0016); `HCD_OPS`; `candidate/usbnt`.

**What it does not decide.** Bandwidth budgets and refusal, and the start-split microframe behind a transaction translator (record 0022); isochronous scheduling (an improvement candidate after parity, task 4.11); the xHCI cores, whose controller schedules from the endpoint context's Interval field.

Line numbers are those of `src/` at rdc-usb-core `d50c455`.

### What was read

- `src/uhci/hcuhci.c`: the file's head comment (1-8); `UQH` and `UHC` (67-114); `QhLink` (125-140); `QhUnlink` (142-161); `UhciStart` (167-253, the skeleton 204-217); `IsoLink` (358-367); `UhciPipeOpen` (591-637, the interrupt queue head's two TDs 608, its kind 615); `UhciSubmit` (676-738); `CheckQh` (754-805); `UhciPoll` (807-848, the walk of the three skeleton lists 834-838); `UhciCancel` (876-900).
- `src/ohci/hcohci.c`: `OED` and `OHC` (108-139); `EdLink` (170-185); `EdUnlink` (187-226); `OhciStart` (232-371, the periodic list 318-322, `HcPeriodicStart` 332); `EdSetEndpoint` (721-729); `OhciPipeOpen` (742-776, its kind 756); `OhciPoll` (1014-1052, the walk of three lists from 1046).
- `src/ehci/hcehci.c`: `EQH` and `EHC` (78-111); `QhLink` (229-245); `QhUnlink` (247-276, the periodic branch's 2 ms sleep); `QhSetEndpoint` (303-337, the fixed S-mask 330 and C-mask 332, the fixed Mult 325); `EhciStart` (490-592, the interrupt head and the frame list 540-549); `IsoLink` (743-754); `IsoSubmit` (879-1012, its microframe alignment); `EhciPipeOpen` (1089-1114, `Periodic` 1102); `EhciPoll` (1296-1337, the walk of the two lists 1321-1326, the interrupt list from 1324).
- `src/common/usbxfer.c`: `UsbOpenPipe` (487-526, `Interval` stored raw 497, `Mult` 499-504); `UsbIsoSlotUframes` (635-650). `src/include/usbnt.h`: `USB_PIPE` (167-191). `src/common/usbhub.c`: `HubAttach` (119-212), `HubArm` (98-117), `HubService` (366-398).
- Record 0003, the rows "Interrupt polling intervals" of the UHCI, OHCI and EHCI tables (lines 183, 237 and 287 of that record).
- Specifications, by section; no passage is quoted at length, and each section number marked "to be checked" is to be confirmed against the document before the code's comments cite it:
  - USB 2.0: section 5.7.4 (interrupt transfer bus access constraints: the period the host provides may be shorter than the one the endpoint asks for); section 9.6.6 with its table of endpoint descriptor fields (`bInterval`: 1 to 255 frames at full and low speed; 1 to 16 at high speed, a period of 2^(bInterval-1) microframes; `wMaxPacketSize` bits 12:11, additional transactions per microframe).
  - UHCI 1.1: chapter 3 (3.1 the frame list pointer, 3.2 the transfer descriptor, 3.3 the queue head); the example schedule of chapter 1 with its skeleton of interrupt queue heads (figure and section number to be checked).
  - OHCI 1.0a: section 3.3.2 and its figure of the interrupt ED structure (32 HCCA heads, a tree of 1, 2, 4, 8, 16 and 32 ms nodes; figure number to be checked); section 4.4 (the HCCA, `HccaInterruptTable` at offset 0); section 5.2.7 (adding and removing EDs on the periodic list; the subsection number to be checked).
  - EHCI 1.0: section 3.1 (the periodic frame list); section 3.6 and 3.6.2 (the queue head's endpoint capabilities: S-mask bits 7:0, C-mask bits 15:8, Mult bits 31:30, and the statement that a zero S-mask in a queue head reached from the periodic frame list has undefined results; to be checked); section 4.6 (the periodic schedule, its example tree of polling rates); section 4.10.7 or nearby (the S-mask's role in a periodic queue head; the subsection to be checked).

## 1. What the code does now

**UHCI.** `UhciStart` makes three skeleton queue heads, interrupt, control and bulk, chained in that order (212-214), and points every one of the 1,024 frame list entries at the interrupt skeleton (215-217). `UhciPipeOpen` gives an interrupt pipe kind 0 (615) and `QhLink` inserts its queue head right after the skeleton of its kind (125-140). Every frame's walk therefore passes every interrupt queue head, so an endpoint with a transfer queued is polled once a frame whatever its `bInterval`. Isochronous TDs are linked in front of the skeleton per frame slot (`IsoLink`, 358-367), their link saved from the slot's current value.

**OHCI.** `OhciStart` points all 32 `HccaInterruptTable` entries at one head ED (318-322), which links to the isochronous head. `OhciPipeOpen` gives an interrupt pipe kind 0 (756), and `EdLink` puts its ED after that head (170-185): every interrupt ED is in every frame.

**EHCI.** `EhciStart` points all 1,024 frame list entries at one interrupt head queue head (540-549); `EhciPipeOpen` marks an interrupt pipe periodic (1102) and `QhLink` puts its queue head after the head (229-245). `QhSetEndpoint` gives every periodic queue head the S-mask 01h, microframe 0 (330), and, for a full- or low-speed endpoint, the C-mask 1Ch, complete-splits in microframes 2 to 4 (332); the multiplier field is always 1 (325). So:
- a high-speed endpoint whose `bInterval` asks for 1, 2 or 4 microframes is polled once a frame, eight, four or two times less often than it asks; USB 2.0, section 5.7.4 lets a host poll more often than asked, not less;
- a high-speed endpoint with a longer interval is polled every frame, in microframe 0, as is every full- or low-speed endpoint behind a transaction translator;
- a high-bandwidth interrupt endpoint (`wMaxPacketSize` bits 12:11 nonzero) gets one transaction a microframe, not two or three;
- the interrupt head itself is a queue head with S-mask 0 reached from the frame list (its endpoint capabilities word 1 << 30, 544), which section 3.6.2 calls undefined (to be checked); it works on QEMU's emulation and on the controllers WINUSB 1.4 was read on, and is kept in mind here because the tree multiplies such heads (section 4.3).

**The shared layer.** `UsbOpenPipe` stores `bInterval` raw in `USB_PIPE.Interval` (497) and computes `Mult` for high-speed periodic endpoints (499-504); only `UsbIsoSlotUframes` (635-650) turns an interval into a period, for isochronous pipes. Nothing reads `Interval` for an interrupt pipe.

**Effect today.** At full and low speed the behaviour is within the specification (more frequent polling is allowed) but spends bus time: every queued interrupt IN costs one transaction a frame, NAKed by an idle device, and record 0022's budget cannot be computed honestly against it. At high speed an endpoint asking for less than 1 ms is underserved; a device that relies on it (a high-speed HID with `bInterval` 1 to 3, some audio and video control endpoints) can drop reports.

## 2. Options

**A. A static tree of periodic heads, 32 leaves** (recommended; adopted for the work, open to the maintainers). At the start each core allocates 63 dummy heads: one node of period 1, two of period 2, and so on to 32 of period 32. Node (P, k), k in 0 to P-1, is visited in the frames f with f mod P = k; it links to its parent (P/2, k mod P/2); the period-1 node links on to what the interrupt head links to today (UHCI: the control skeleton; OHCI: the isochronous head; EHCI: the end of the periodic list). Frame list entry f (UHCI, EHCI) or HCCA entry f (OHCI) points at leaf (32, f mod 32), behind any isochronous descriptors linked in front of it. An endpoint of period P is linked after node (P, k) for the phase k chosen for it (section 4). This is the structure the OHCI specification describes for its HCCA (section 3.3.2) and that the UHCI and EHCI example schedules show (sections to be checked); `QhLink`, `QhUnlink`, `EdLink` and `EdUnlink` keep their insertion after a head and their walk from it, the head being the node instead of the one interrupt head. Costs: 63 heads per controller (UHCI 32 bytes each, about 2 KB; OHCI 16-byte EDs in 32-byte blocks, about 2 KB; EHCI 128-byte queue heads in this core's layout, about 8 KB of DMA memory), and a walk of up to six dummy heads a frame.

**B. No dummy heads: each frame slot's list built from the endpoints, longest period first.** An endpoint's head is linked into every frame slot of its phase, after the endpoints of longer period and before those of shorter, so the lists share tails. Less memory; the insertion and removal walk every slot of the period and the code is larger. It is what some stacks do; it is not needed at these sizes.

**C. Keep every endpoint in every frame and hold the transfer in software** (the core submits the TD only in its frames). Needs a timer per frame or a poll every frame; no host of this project polls that often (the DOS host's worker every 100 ms in the harness). Not proposed.

**D. Leave it, and fix only the high-speed underservice** (S-mask from the interval, all queue heads still every frame). Fixes the shortfall that breaks the specification; leaves the bus time spent and record 0022 without a period to count. A fallback if the tree is refused.

**The longest period.** 32 ms on all three: OHCI's HCCA has 32 entries (section 4.4), and one rule for three cores keeps the shared code and the tests one. An endpoint asking for more (a full-speed hub's 255 ms, a high-speed hub's `bInterval` 12, 2,048 microframes) is polled every 32 ms, which section 5.7.4 permits. A UHCI tree to 128 ms, as its example schedule shows, saves nothing that matters at these loads (question 2).

## 3. From `bInterval` to a period

One function in `src/common` (section 5), used by the three cores:

- **Full and low speed** (UHCI, OHCI, and EHCI behind a transaction translator): `bInterval` in frames; 0 is read as 1 (it is not a valid value for an interrupt endpoint, USB 2.0, section 9.6.6); the period is the largest power of two not above it, capped at 32. A keyboard's 10 ms becomes 8, a mouse's 10 becomes 8, its 4 stays 4, a hub's 255 becomes 32.
- **High speed** (EHCI): `bInterval` 1 to 16 (0 read as 1, above 16 read as 16), a period of 2^(bInterval-1) microframes. At 1, 2 and 4 microframes the endpoint sits on the period-1 node with an S-mask of FFh, 55h shifted by its phase (0 or 1), or 11h shifted by its phase (0 to 3). At 8 microframes or more it sits on the node of 2^(bInterval-4) frames, capped at 32, with one bit of S-mask, its microframe phase. A high-speed hub's status endpoint (`bInterval` 12) is polled every 32 ms.
- **The value is the core's own.** The period and phase are kept in the core's private head (`UQH`, `OED`, `EQH`), not in `USB_PIPE`, so `usbnt.h`'s structures do not change; the function's declaration is the one addition there (question 5).

## 4. Placement

**4.1 Which phase.** For period P the core chooses the phase k (and, at high speed, the microframe) whose frames carry the least load, the lowest k on a tie; the load is counted per frame slot (32 slots) and, for EHCI, per microframe (32 x 8). Until record 0022 is built the load is the number of interrupt endpoints placed there, weighted by `MaxPacket`; record 0022 replaces it with bus time and adds the budget check. Placement is made once, at `PipeOpen`, and freed at `PipeClose`; a cancel or a reset (`UhciCancel`, `EhciCancel`, `EhciPipeReset`) relinks the head under the same node.

**4.2 Full- and low-speed endpoints behind a transaction translator.** Placed on the tree like the others, with S-mask 01h and C-mask 1Ch in their frames as today, so that this record changes only which frames they are polled in; record 0022 moves the start-split microframe.

**4.3 The EHCI dummy heads.** Each is a queue head with its overlay halted (as the interrupt head now), so that the controller performs no transaction for it. Two options for its S-mask: (a) 0, as the interrupt head now, reached from the frame list; (b) a nonzero S-mask (01h) with the overlay halted, which section 3.6.2 defines (to be checked). Recommended: (b), adopted for the work, open to the maintainers (question 3).

**4.4 Unlink.** A periodic head removed from the tree is out of the controller's reach after the frame in which it was removed ends (UHCI chapter 3, OHCI section 5.2.7, EHCI section 4.6 or nearby; sections to be checked); the 2 ms sleep of today's periodic unlink in all three cores covers it whatever the node.

## 5. What changes, by folder

- **`src/common`:** a new file written new here (`usbsched.c`, the name proposed): the period from `bInterval` by speed (section 3), the phase choice over a load table the core passes in (section 4.1), the tree's parent rule. Its declarations in `usbnt.h`, beside `UsbIsoSlotUframes`. Its row in `docs/legal-provenance.md` as a file written new. No change to `usbxfer.c`, `usbenum.c` or `usbhub.c`.
- **`src/uhci/hcuhci.c`:** `UHC` gains the 63 tree heads and a load table in place of `Skel[0]`; `UhciStart` builds the tree and points frame entry f at leaf f mod 32; `UQH` gains its node; `QhLink` and `QhUnlink` take the node for kind 0; `UhciPoll` walks the endpoints by a list of its own instead of the interrupt skeleton's chain (the chain now has dummies in it); `UhciRelease` frees the tree; the iso path is unchanged.
- **`src/ohci/hcohci.c`:** `OHC` gains the 63 tree EDs (skip set) in place of `Head[0]`; `OhciStart` builds the tree and points HCCA entry f at leaf f; the period-1 node links to the isochronous head; `EdLink` and `EdUnlink` take the node; `OhciPoll` walks the endpoints by its own list; `OhciRelease` frees the tree.
- **`src/ehci/hcehci.c`:** `EHC` gains the 63 tree queue heads in place of `IntHead`; `EhciStart` builds the tree and points frame entry f at leaf f mod 32; `QhSetEndpoint` writes the S-mask from the placement and Mult from `USB_PIPE.Mult`; `QhLink` and `QhUnlink` take the node; `EhciPoll` walks the interrupt endpoints by its own list; the release frees the tree, and the keep of record 0016 is unchanged (periodic heads are not kept: their unlink does not use the doorbell).
- **`scripts/arrival-usbnt/permitted-src.json`:** a region for each changed range with this record and its reason; where a region of records 0010, 0012 or 0016 covers the same lines it is widened to hold both, as record 0015 widened 0012's.

## 6. Effect on HID, hubs and the existing tests

- **HID.** A keyboard or mouse at `bInterval` 10 is polled every 8 ms instead of every 1 ms: the latency of a report rises by at most 7 ms, which is what the device asked for. A high-speed HID with a sub-frame interval is polled as often as it asks. Nothing in the shared layer or the test class depends on a report arriving in the next frame.
- **Hubs.** A hub's status-change endpoint is polled every 32 ms instead of every 1 ms. `HubService` still polls every port every 2 s and on every change report (`usbhub.c`, 366-398); a connect is seen up to 31 ms later than now, well inside the debounce that follows it. Port resets and status reads are control transfers and do not change.
- **Interrupt OUT** (the harness's `tintout`): the transfer goes out in the endpoint's next frame of its phase, at most 31 ms later.
- **Host tests.** `test_irq_uhci.c`, `test_irq_ohci.c`, `test_irq_ehci.c` and `test_ehci_stop.c` include the core's source and drive starts, pipes and teardown; they keep passing with the tree (their frame list checks are of all-ones reads, not of the layout). `test_class.c` does not reach a core.
- **The harness.** Every row that reads HID reports, hub changes, storage and interrupt OUT on UHCI, OHCI and EHCI in QEMU is run again and must pass unchanged.

## 7. Risks

- **A device that misbehaves when polled at its own interval** rather than every frame: none known; it is how the stacks of the systems these devices were made for poll them.
- **Unlink from the wrong node** (a head relinked after a cancel under a different node than the one it is unlinked from) would corrupt the tree; the host test walks the tree after every open, cancel, reset and close.
- **Memory on the smaller hosts.** About 2 KB more DMA memory for UHCI and OHCI, about 8 KB for EHCI, taken at the controller's start; what the smaller hosts can spare (the DOS host's pool, the Windows 95 VxD's heap, which rdc-usb-windows keeps at 64 KB, its roadmap question 111) is to be checked before the code.
- **EHCI dummy heads with S-mask 0** if (a) of section 4.3 is chosen: undefined by the specification, 63 of them instead of one.
- **High-speed endpoints now polled more often** (several microframes a frame): more bus time at high speed, within the 80% periodic limit for any plausible set; record 0022 counts it.
- **A high-bandwidth multiplier now honoured** (question 4): an endpoint that declares 2 or 3 transactions and whose transfers the core splits into TDs no longer than `MaxPacket` sees more data per microframe; the interrupt queue head's two TDs (`EhciPipeOpen`, 1103) bound a transfer as now.

## 8. How it will be tested

**Host tests on register and memory models** (a new `tests/host/test_sched.c`, in the pattern of `test_irq_*.c`: the core's source included, its register access redirected, `scripts/test-usb.ps1` building it with MSVC 6.0 and Open Watcom 2):
- a schedule walker per controller, written from the specification (UHCI chapter 3's link pointers with their QH and T bits; OHCI's HCCA and `NextED`; EHCI's frame list, queue head horizontal links and S-mask), run from each of the 1,024 frame entries (32 for OHCI) and, for EHCI, each microframe: for each endpoint the frames and microframes it is reached in;
- cases: `bInterval` 1, 2, 3, 4, 7, 8, 10, 16, 31, 32, 33, 255 and 0 at full and low speed; 1 to 16 and 0 and 17 at high speed; the period found equal to the rule of section 3 and never longer than asked; the phases of several endpoints of one period spread over the slots; open, cancel, reset and close in every order with the tree walked after each step and found whole; isochronous descriptors linked in front of a leaf and unlinked, the tree still reached behind them; a high-bandwidth endpoint's Mult; the dummy heads' S-mask (question 3);
- built against the core before the change, the walker's interval cases fail (every endpoint every frame); the record of the run in `docs/testing/`.

**QEMU readings** (the harness, `tests/harness/run_harness.py`; emulator readings, called that):
- every existing row on UHCI, OHCI and EHCI passes unchanged: HID reports from QEMU's `usb-kbd` and `usb-tablet`, a hub with a device behind it, storage, interrupt OUT;
- a harness command written new (`tsched`, the name proposed) prints the core's own tree and each endpoint's node and S-mask as read from memory in the emulator: a reading of the core's layout on QEMU, not of the emulated bus;
- whether QEMU's emulations visit the tree as the hardware would, and whether its EHCI honours the S-mask by microframe, is not read here: QEMU's `hw/usb/hcd-uhci.c`, `hcd-ohci.c` and `hcd-ehci.c` are to be read at a stated commit before any reading is described as showing an interval on the wire. QEMU's `usb-hub` is a full-speed hub, so no high-speed hub's status endpoint is read.

No physical controller is planned (question 15 of the roadmap; maintainers: "None for now (Recommended)").

## 9. As built

Built on branch `wt/intervals` from `dev` at `3b77531`: the code at `55a5add`, the harness's reading of the tree at `c1ef06c`. What was run and read is `docs/testing/interrupt-intervals.md`.

**Where.**
- `src/common/usbsched.c`, written new (question 5): `UsbSchedPeriod` (section 3), `UsbSchedParent` and `UsbSchedLeaf` (the tree's rules: node (P, k) is node P - 1 + k, reached in the frames f with f mod P = k; its parent (P/2, k mod P/2); frame f's leaf (32, f mod 32)), `UsbSchedPlace` and `UsbSchedFree` (section 4.1). Pure functions on the table the core passes. Their declarations, with `USB_SCHED_FRAMES` (32) and `USB_SCHED_NODES` (63), in `usbnt.h` after `UsbIsoSlotUframes`, an edit of `scripts/arrival-usbnt/ranges.json`; no structure of `usbnt.h` changes.
- `src/uhci/hcuhci.c`, `src/ohci/hcohci.c`, `src/ehci/hcehci.c`: 43 regions of `scripts/arrival-usbnt/permitted-src.json`, each with its reason; one region of record 0009 (the ED's padding, `OED.Cancelling`) and one of record 0016 (`EhciPipeClose`) widened to hold both. Each core's start allocates the 63 heads one by one from the sub-pool (UHCI and OHCI 32-byte blocks, EHCI `QH_SIZE`, 128 bytes) and links them; its release frees them; its private state gains the heads' addresses, the first interrupt head under each node and the load table (UHCI and OHCI 32 slots, EHCI 32 x 8).
- `tests/host/test_sched.c`, `test_sched_uhci.c`, `test_sched_ohci.c`, `test_sched_ehci.c` in place of the one `test_sched.c` of section 8, since each core's source is included whole and the three cannot share a unit; `scripts/test-usb.ps1` links `usbsched.c` into every test; `scripts/build-usb.ps1` and `tests/harness/run_harness.py` compile it.
- `tests/harness/tclass.c`: the command `tsched` of section 8, and its checks in `run_harness.py`.

**What the record left open, settled in the building.**
- **The interrupt heads' place.** `Skel[0]` (UHCI), `Head[0]` (OHCI) and `IntHead` (EHCI) keep no descriptor and no place in the controller's schedule; each stays as the list of every interrupt head by `Next`, so that the poll, the failure path of record 0018, OHCI's done queue lookup of record 0024 and the release walk the interrupt heads as before (section 5: "by a list of its own"). The chain under each node is a second link, `NodeNext`, which the unlink walks to find the word that points at the head (the node's link or the previous head's).
- **"Least loaded"** (section 4.1): the phase, and on EHCI the microframe with it, whose heaviest slot is lightest; the lowest phase, then the lowest microframe, on a tie. The weight is the endpoint's `MaxPacket` (times `Mult` for a high-speed endpoint on EHCI). The load is taken under the lock at `PipeOpen` and given back at `PipeClose`; a cancel or reset relinks the head under the node it keeps.
- **A placement refused.** `UsbSchedPlace` answers `USB_ERR_PARAM` for a table or period it cannot place; the core then frees the head and returns that status from `PipeOpen`. Nothing it is given today is refused; record 0022's budget check goes into `UsbSchedPlace` and returns its own status the same way.
- **Split endpoints** (section 4.2): placed on the tree by their frame period with microframe 0 the only one allowed, so that their S-mask stays 01h and their C-mask 1Ch; record 0022 widens the microframes allowed.
- **Memory** (section 7, "to be checked before the code"): 63 blocks of 32 bytes from the sub-pool for UHCI and OHCI (2,016 bytes), 63 of 128 for EHCI (8,064 bytes), at the controller's start; and in the core's private state, allocated with it, 756 bytes of addresses and lists and 128 bytes of load (UHCI, OHCI) or 1,024 (EHCI). What a smaller host can spare is that host's to read against these figures.

**The specification sections marked "to be checked".** Read in the documents (UHCI 1.1, OHCI 1.0a, EHCI 1.0): the OHCI tree of 63 statically disabled EDs is section 5.2.7.2, Figures 5-4 and 5-5, with the polling rate rule (the closest power of two below the endpoint's requirement, the least committed list) in 5.2.7.2.1 and the removal in 5.2.7.2.3; the HCCA's interrupt table is section 4.4.2.1. EHCI: a zero S-mask in a queue head reached from the periodic frame list "has undefined results" (section 3.6.2), repeated in section 4.10.7 ("Software must ensure that all queue heads in the periodic schedule have S-Mask set to a non-zero value"), which also gives the 2 ms example of S-mask 01h and 02h; the periodic schedule's order, longer poll rates nearest the frame list and the poll rate of one last, is section 4.6, Figure 4-8; Mult 00b is reserved and undefined (section 3.6.2). UHCI's example schedule is Figure 4 of section 1.2.2; the queue head and its links are section 3.3. The code's comments cite these.

**For the hosts.** A host that builds the UHCI, OHCI or EHCI core builds `src/common/usbsched.c` with it: a new unit in rdc-usb-windows's and rdc-usb-dos's source lists when they next take the core. No service, setting or structure of the seam changes.

**Not read.** Whether QEMU's emulations visit the tree as hardware would, and whether its EHCI honours the S-mask by microframe: QEMU's `hw/usb/hcd-uhci.c`, `hcd-ohci.c` and `hcd-ehci.c` were not read, so the harness's `tsched` reading is a reading of the core's layout in the emulator's memory, not of an interval on the wire. No high-speed hub's status endpoint, no high-bandwidth endpoint and no split endpoint is reachable in QEMU; those are read on the host models only. No physical controller (roadmap question 15).

## Questions for the maintainers

1. **The layout:** (a) the static tree of 63 dummy heads with 32 leaves, on all three cores (section 2, A); (b) per-slot lists with no dummies (B); (c) only the EHCI S-mask fixed, every endpoint still every frame (D). Answered: (a), the static tree of 63 dummy heads with 32 leaves, on all three cores (maintainers: "Static tree (Recommended)"), put to them as: "Interrupt intervals, Q1: how should the three controllers' periodic schedules be laid out so each interrupt endpoint is polled at its own interval?" The other options were per-slot lists, and the EHCI S-mask fix only. The answer adopted for the work is now the maintainers'; `docs/roadmap.md`, question 31.
2. **The longest period:** (a) 32 ms on all three; (b) 32 ms on OHCI and EHCI, 128 ms on UHCI as its example schedule shows; (c) a shorter tree (8 ms, 15 heads) to save memory on the smaller hosts, endpoints asking for more polled every 8 ms. Answered: (a), 32 ms on all three (maintainers: "32 ms everywhere (Recommended)"), put to them as: "Interrupt intervals, Q2: the longest polling period the schedule supports." The other options were 128 ms on UHCI, and 8 ms. The answer adopted for the work is now the maintainers'; `docs/roadmap.md`, question 31.
3. **The EHCI dummy heads' S-mask:** (a) 0, as the interrupt head now; (b) 01h with the overlay halted, so that no head in the periodic schedule has the undefined zero S-mask; the current interrupt head changed with them. Answered: (b), 01h with the overlay halted (maintainers: "01h, overlay halted (Recommended)"), put to them as: "Interrupt intervals, Q3: EHCI's dummy queue heads in the tree. Today's single interrupt head has S-mask 0, which the EHCI spec calls undefined." The other option was to keep 0. The answer adopted for the work is now the maintainers'; `docs/roadmap.md`, question 31.
4. **The EHCI high-bandwidth multiplier for interrupt endpoints:** (a) taken from `wMaxPacketSize` bits 12:11 (`USB_PIPE.Mult`) in this record's change; (b) left at 1, a record of its own. Answered: (a), taken from wMaxPacketSize bits 12:11 in this record's change (maintainers: "Honour it now (Recommended)"), put to them as: "Interrupt intervals, Q4: EHCI high-bandwidth interrupt endpoints (2 or 3 transactions per microframe, e.g. some webcams' or fast HID's). Today they get one." The other option was a record of its own later. The answer adopted for the work is now the maintainers'; `docs/roadmap.md`, question 31.
5. **Where the period function lives:** (a) a new file of `src/common` with its declarations in `usbnt.h`, beside `UsbIsoSlotUframes`; (b) in `usbxfer.c`, beside `UsbIsoSlotUframes`; (c) in each core, the rule written three times. Answered: (a), a new file of src/common (maintainers: "New src/common/usbsched.c (Recommended)"), put to them as: "Interrupt intervals, Q5: where the shared code that turns bInterval into a period and picks a slot lives." The other options were in usbxfer.c, and in each core. The answer adopted for the work is now the maintainers'; `docs/roadmap.md`, question 31.

### Answers adopted for the work

**Adopted for the work, open to the maintainers** (none of these is a maintainers' decision): Every answer below is now also the maintainers' answer, entered beside its question above.

1. **(a).** One structure for three cores, the one the OHCI specification prescribes, the smallest change to the cores' link and unlink, and the period record 0022 needs.
2. **(a).** Section 5.7.4 permits the shorter period; one rule, one test.
3. **(b).** It removes an undefined case rather than multiplying it; the cost is one word per dummy.
4. **(a).** The value is computed already and the field is next to the S-mask being written.
5. **(a).** The placement code is larger than a helper and record 0022 adds the budget to it; `usbxfer.c` is about transfers.
