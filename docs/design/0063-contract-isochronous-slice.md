# 0063: the contract's isochronous slice: the bus frame, an explicit start frame, each packet's result, each core's mapping and the shared layer's part (roadmap tasks 2.3 and 4.11; record 0006, choice 1 and "What is deliberately left out")

Its questions 1308 to 1319 decided under the maintainers' standing instruction, each by its recommended option, not the maintainers' own choice; [an independent review] agreeing, 1315 as revised after it. Agreed under the maintainers' blanket decision ("Existing and future": a record agreed once an independent review agrees it). Not by the maintainers' own choice. Written before its code; step 1 built after it was agreed (section 9, "Step 1 as built"). Its questions 1330 to 1336, raised by step 2 and by rdc-usb-dos's record 0035 (section 13), decided the same way, each by its recommended option, not the maintainers' own choice, [an independent review] agreeing, 1333 and 1334 as revised after it; step 2 built with them (section 9, "Step 2 as built"). Its questions 1373 to 1375, raised by step 2x, decided the same way, [an independent review] agreeing; step 2x built with them (section 9, "Step 2x as built").

**Its number.** 0063 and questions 1308 to 1319 were set aside for this record; no record numbered 0063 is on `dev`, whose highest is 0062. The contract's minor 0.16 is set aside for its step 1: 0.14 and 0.15 are taken by branches not yet on `dev` (record 0056's step 7, record 0060's step 2a), so this record's minor follows theirs. Questions 1330 to 1339 were set aside for step 2; it takes 1330 to 1336. Step 2 keeps the contract at 0.16: it adds nothing to `rdcuhost.h`.

**Its base.** rdc-usb-core `7ebfbb6` (`dev`). Line numbers are that commit's. The other repositories at their `dev`: rdc-usb-windows `eeb24ec6`, rdc-usb-class-drivers `3f08fa8`, rdc-usb-dos `77d9b92`, rdc-winwdm `2347792`.

**What was read, by SHA-256** (as checked out, CRLF):

| File | SHA-256 | Read |
|---|---|---|
| `src/include/rdcuhost.h` | `faf1c27ec0cce4fdb23699cfe4483db91145cc30c40de12c5b1544bcdf7668e0` | lines 160-410, 570-615, 793-802, 830-855, 1175-1200, 1636-1760 |
| `src/include/rdcucore.h` | `c671644668ca57f51eeb89bab8aec093a497bc3e76ad97b616ebd839dd6b2f0a` | whole |
| `src/include/usbnt.h` | `f600469f1cff059b68ba2a7e9445da652b175d07c8944dc5b2097927f22af384` | lines 90-120, 140-260, 425-500, 590-660, 1085-1140 |
| `src/common/rdcufront.c` | `7a499910decf88f4553a243f4281fd7f9eaeb4e81f32f392c23ec798aaaac06d` | its entries, by a search |
| `src/common/rdcudev.c` | `18004dac98c815fc72fbff300d278dc1b358e9f5eb9a03bfe6131492e6c174e1` | lines 795-1000; 1221, 1340 |
| `src/common/usbxfer.c` | `87b8cb3e0c4e77674308f6da47dde9313eb8fffed5bbf94d486c67e1f9d3b0b8` | lines 780-785, 858-864, 1350-1354, 1533-1551 |
| `src/uhci/hcuhci.c` | `bc738b29f34f2e4112857278d662d8503475f5ca96e5b99a473ee4b2e7e32f8d` | lines 20-25, 100-110, 425-465, 625-870 |
| `src/ohci/hcohci.c` | `db95476f04106c360b1fd337f0068dbba99495b9101cffd27c125dcd87056a79` | lines 25-30, 200-220, 660-670, 830-850, 975-1060 |
| `src/ehci/hcehci.c` | `271922cdb7c2a2f87736c3851cca870394e2d5cdff76934c17d438c45f3b0d46` | lines 150-155, 220-230, 1335-1340, 1535-1545, 1730-1790, 1885-2020, 2040-2050 |
| `src/xhci-interim/hcxhci.c` | `cedf01e1d6f72bdf4e7e22976928aaf5dda648abe081fb30a25c973490e303a4` | lines 120-125, 1000-1004, 1630-1790 |
| `src/xhci/xhci_xferio.c` | `fc4fdf6b48d4418cd73b810f30b45d4b26768fb86046b564bc12c18e2d2eed39` | lines 836-1200, 1318 |
| `src/xhci/xhci_pipe.c`, `xhci_pipe.h` | `dadafcbcd878910c4760d713f85f0698f492646aea0e06a8a1d5d0adcccadfc9`, `8551a90b805b936cf2c1c26c5f781ed1cba199554ddded52b526548f732d7842` | lines 1740-1760; 720-760 |
| `src/xhci/xhci.h`, `xhci_hw.h` | `dafb08d3b0bd93fde6aaefc2af941b22aed0260dfa6853561ac08718b5dd3a29`, `4fdc266e95b987689c85bfc1c580040c7fb6414a93f5e3a25bd658dd93118f5e` | lines 140-175, 620-640, 4005-4012; 375-440 |
| `src/xhci/xhci_init.c` | `d500ea83dd86f74e45a3914a79d1e55ea9ae5983d4716e7073c20443a3902913` | lines 2691-2945 |
| `src/xhci/xhci_xfer.c` | `7bb79074149fddb51fbd2786b3e0cf960e125f1a134cc349655f5ff756dfaeb8` | lines 3650-3757 |
| `src/xhci/xhci_adapt.c` | `6e1cf4d6503847e06a9375d34c55d91288cca93eda3cfb82984743ce4374c466` | lines 1237-1250 (its table) |

Records 0006 (choice 1; "What is deliberately left out"), 0045 (sections 2.1 and 4), 0056 (sections 6.3 and 6.5; question 1159) and 0061 (sections 4 and 6), as the sections named. In rdc-usb-class-drivers: records 0003 (its table of `uac2`, `uac1` and `uvc98`), 0008 (sections 1 and 3.5; question 50), 0014 (section 8.3) and 0020 (by a search: no isochronous need of its own; the MIDI core is on bulk endpoints), `src/include/rdcuclle.h` (lines 183-192, 251, 283) and the roadmap's tasks 1.3, 7.10 and 8.1. In rdc-usb-windows: `src/wdm/rdcu_hcd_urb.c` (lines 1431-1441, 2008-2030, 2104-2116) and `rdcu_hcd_io.c` (lines 745-752). In rdc-winwdm: `src/host/husb.c` (lines 410-416). In rdc-usb-dos: the roadmap's tasks 8.1, 9.1 and 9.3.

**Not read:** the cores' isochronous completion paths beyond UHCI's `IsoPoll` (`hcuhci.c` 829-868) and the interim xHCI core's `IsoFinish` and `IsoEvent` (`hcxhci.c` 1702-1768); the xHCI engine's `XhciXferSubmitIso` and `XhciXferBuildIso` (`xhci_xfer.c`) beyond its frame policy (3650-3757); the class cores' streaming code. Nothing was run for this record's sections 1 to 8.

## Decided

Under the maintainers' standing instruction (maintainers: "If agent raises a question or you need to make a decision, you may take the recommended option and consult [an independent review] with it."): for each of questions 1308 to 1319 the recommended option was taken; [an independent review] agreeing, 1315 as revised after it (the late packets and the overlap the three cores' alone). The words in brackets stand in for a name in the instruction as given.

- Question 1308, the entries: (a), two: `RdcuCtlFrame`, the controller's bus frame, and `RdcuPipeIsoInfo`, an isochronous pipe's limits with the frame (section 4.2).
- Question 1309, the microframe: (a), read in the same hold where the controller has one (EHCI, xHCI), `RDCU_NO_MICROFRAME` elsewhere (section 4.1).
- Question 1310, the frame query's context: (a), deferred or work with no contract lock held; a host that answers above that keeps its own last answer (section 4.2).
- Question 1311, the frame axis: (a), xHCI98's rules made the contract's, with a clock's guard for a lap (section 4.1).
- Question 1312, the host's timing: (a), no new service; a transfer's end comes from its last packet's interrupt or the host's poll, and the owner sizes its queue from the pipe's limits (section 4.6).
- Question 1313, `StartFrame` at the end: (a), always the frame of packet 0 as scheduled (section 4.4).
- Question 1314, an explicit start the core cannot place by frame: (a), xHCI98's publication with Start Isoch ASAP kept, stated, and flagged in the pipe's limits (section 4.4).
- Question 1315, the window, the lead and late packets: (a), as section 4.4.
- Question 1316, the status: (a), `RDCU_E_FRAME` (section 4.3).
- Question 1317, a packet's `Length` on the xHCI core: (a), the owner's, read and never written (section 6).
- Question 1318, the steps and the lanes: (a), as section 9.
- Question 1319, the tables before each core's step: (a), the new members `RDCU_NULL` until that core's step, the front answering `RDCU_E_NOT_SUPPLIED` (section 4.5).

For questions 1330 to 1336 the recommended option was taken in the same way, [an independent review] agreeing, 1333 and 1334 as revised after it:

- Question 1330, the interim xHCI core under a host of the seam: (a), its pipe's capacity stated (section 2.2), no axis and no explicit start for it in this record (section 13, M1).
- Question 1331, the slice on the seam: (a), `UsbFrame` and `UsbIsoInfo`, the seam's forms of the two entries, in both builds, step 2 (section 9, "Step 2 as built"; section 13, M2).
- Question 1332, the clock of rule 5 on the seam: (a), `OsTimeMs`, which the contract build maps to `RdcuSvcClockMs` (section 4.1; section 13, M3).
- Question 1333, how an owner tells a late restart: (a), by `StartFrame` against the frames it expected, no new member (section 4.7; section 13, M4).
- Question 1334, a pipe's capacity in frames: (a), `MaxPackets` also a conservative figure of a pipe's descriptor storage across its transfers, each core's storage in frames stated, no host-sized ring in release 1 (section 5; section 13, M5).
- Question 1335, the cores' part in the shared layer: (a), `HCD_OPS.FrameRead`, `USB_HC.IsoMaxPackets` and the three cores' window as constants, the axis read by `src/common/usbiso.c` (section 9, "Step 2 as built").
- Question 1336, `StartFrame` of a transfer no core placed: (a), the start asked given back (section 9, "Step 2 as built").

For questions 1373 to 1375, raised as step 2x was built, the recommended option was taken in the same way, [an independent review] agreeing:

- Question 1373, where the xHCI core's lap guard is kept: (a), a pure unit written new, the clock appended to `XHCI_CORE` (section 9, "Step 2x as built").
- Question 1374, the owner's packet lengths and rdc-usb-windows's host: (a), read as question 1317 decided, that host filling them at its pin move.
- Question 1375, where the xHCI core refuses an isochronous transfer at the submit: (a), the adapter's submit before acceptance, `hcdIsoAdmit` kept behind.

## 1. Why, and who waits on it

The contract has carried an isochronous transfer since its first form: the packet list (`RDCU_ISO_PACKET`, `rdcuhost.h` 259-268), a start policy (`RDCU_ISO_ASAP`, `RDCU_ISO_AT_FRAME`, 281-283) and a paragraph on frames (367-375). Record 0006 left isochronous timing unverified (choice 1) and "the isochronous timing guarantees the hosts must give" to "the isochronous record" (its "What is deliberately left out"). This is that record. Roadmap task 4.11 lists WINUSB's isochronous scheduling as an improvement candidate, each by its own record before any work; this record takes from it only what the contract's slice needs (section 7) and leaves the rest a candidate.

What is missing: no entry gives a client the bus frame, so no client can choose an explicit start frame; the shared layer refuses one (`RDCU_ISO_AT_FRAME` answered `RDCU_E_NOT_SUPPLIED`, `rdcudev.c` 915-917; record 0056, question 1159); a packet whose frame has passed has no status of its own; the cores' figures (how far ahead, how many packets) are not told to a client; and `StartFrame` is written back by the xHCI core alone, for an ASAP transfer alone (`xhci_xferio.c` 1160-1162).

Who waits on it, release 1:

- rdc-usb-class-drivers' task 1.3, its lower edge's isochronous slice, and through it task 7.10 (the audio stream engine, "after task 1.3's isochronous slice with a bus frame query and an explicit start frame", its roadmap line 293) and task 8.1 (video, "isochronous and bulk streaming"). Its adapter over the interim seam answers an explicit start frame `RDCUCL_E_NOT_SUPPLIED` (its record 0008, section 3.5 and question 50); its lower edge carries `RDCUCL_XF_ISO_ASAP` and `StartFrame` (`rdcuclle.h` 251, 283) but no frame query.
- rdc-usb-dos's tasks 8.1 (the four cores' isochronous transfers with feedback endpoints, "with the timing their hosts must give them"), 9.1 and 9.3 (cameras through the class video core).
- rdc-usb-windows's URB path reads the xHCI core's frame number by calling `XhciFrameNumber` on the core's own extension (`rdcu_hcd_urb.c` 1441, 2024) and answers the microframe form `STATUS_NOT_SUPPORTED` (2104-2116); rdc-winwdm answers `GET_CURRENT_FRAME_NUMBER` with 0 (`husb.c` 414-415).

## 2. What each core does today

| Core | Frame counter read | Start of a stream | Window | A late packet | Packets in one transfer | `StartFrame` |
|---|---|---|---|---|---|---|
| UHCI (`hcuhci.c`) | `FRNUM` bits 10:0 (`UR_FRNUM`, 22), set to 0 at the start (429) and extended to 32 bits by its delta, `FrameUpdate` (633-639), under the lock, only when an isochronous transfer is submitted or polled | the pipe's next free frame (`IsoNext`) while it is not before now + 2; else now + `USB_ISO_RESTART_FRAMES` (8, `usbnt.h` 1099), `IsoLate` set when it had started (785-791) | the transfer's end at most 900 frames after now, else `USB_ERR_BUSY` (792-794) | a TD still active after its frame: `USB_ERR_IO` (852-855) | 512 TDs a pipe (`UISO_TDS`, 105) | not read; `X->IsoFrame` set (820) |
| OHCI (`hcohci.c`) | `FMNUMBER` bits 15:0 (`OR_FMNUMBER`, 27), extended the same way (836-842) | the same rule (994-1000) | 30,000 frames (1001-1003) | as the done queue returns it | 64 TDs a pipe, up to eight packets in one (`OISO_TDS`, 203; 1004-1020) | not read; `X->IsoFrame` set (1052) |
| EHCI (`hcehci.c`) | `FRINDEX`, 14 bits of microframes, extended to a 32-bit microframe count (`UfExt`, 153; 1541) | the same rule in microframes, now + 16, the restart aligned to the interval up to a frame (1907-1913); a controller asleep refuses (1898-1900) | 900 frames (1914-1916) | as its completion reads it | 128 descriptors a pipe (`EISO_DESC`, 225) | not read; `X->IsoFrame` set to the start's frame (2013) |
| Interim xHCI (`hcxhci.c`) | none | every TD with Start Isoch ASAP (`TRB_SIA`, 124; 1680) | the ring's | Missed Service: `USB_ERR_IO`, `IsoLate` set (1760-1765) | its ring's | not read |
| xHCI (`src/xhci`, xHCI98's engine) | `MFINDEX` bits 13:3, a 32-bit frame number by deltas, monotone across a halt, a suspend and a reset, a controller that cannot be read answered with one more (`XhciFrameNumber`, `xhci_hw.h` 381-396, `xhci_init.c` 2691); `XhciFrameIdNow` under the lock (`xhci_hw.h` 398-415) | ASAP: Start Isoch ASAP, after the queued TDs; an explicit `StartFrame`: the engine's Frame ID policy of section 4.4, with its first-TD-only path for a fresh flow on a controller without CFC; otherwise Start Isoch ASAP, noted and counted (`hcdIsoPublish`, `xhci_xferio.c` 1059-1074; `xhci_xfer.c` 3663-3757) | an explicit `StartFrame` no more than 895 frames after now (`XHCI_FRAME_ID_WINDOW_END`, `xhci.h` 172) and no more than 1,024 before it (`XHCI_PIPE_ISO_START_RANGE`, `xhci_pipe.h` 727; `XhciPipeIsoStartOk`, `xhci_pipe.c` 1752-1759), else refused (`hcdIsoAdmit`, `xhci_xferio.c` 965-970) | moved to the next service by Start Isoch ASAP | the pipe's `IsoMaxPackets`, 62 on a pool ring and up to 128 on a ring page (`xhci_xferio.c` 946-952) | written for ASAP with the frame chosen (1160-1162) |

The shared layer of the UHCI, OHCI and EHCI cores on the contract (`rdcudev.c`, record 0056's step 7): a packet above 65,535 bytes is `RDCU_E_PARAM`, the seam's packet length being 16 bits (`usbnt.h` 147-152; `rdcudev.c` 921-925); a page list on an isochronous pipe is `RDCU_E_NOT_SUPPLIED` (896-902); every packet starts at `USB_ERR_BUSY` and one no core finished takes the transfer's end at the trampoline (`DlDone`, 800-829). The xHCI core takes `StartPolicy` through `x->Asap` (`xhci_xferio.c` 1318), and derives each packet's `Length` from the next packet's `Offset`, writing it into the owner's list (`hcdIsoPackets`, 858-883), the layout of a URB, whose packets have no length. Its table on the contract gives no `PipeOpen` yet (`xhci_adapt.c` 1237-1250), so no isochronous pipe of it is open on a host of the contract until record 0061's step 4.

### 2.1 A defect found: UHCI's count is not the controller's (D1)

The UHCI core's start (`UhciStartUp`) zeroes its count, `FrameExt`, with its last reading (`hcuhci.c` 296-297, the contract build's reset), sets `FRNUM` to 0 (429), sets Run/Stop (433), sleeps 2 ms (434) and only then takes its last reading from the register (462). From then on the count is the controller's frame less that reading, r0. `IsoLink` puts a packet for frame f in the list entry `f & 1023` (641-650), which the controller reaches when its own frame is f, while the core's count reads f - r0. So with r0 above 0 a packet goes out r0 frames before the core's count says, and the core's lead of 2 frames against its count (786) is a lead of 2 - r0 against the controller: with r0 of 2 or more, a continuing stream may put a packet in an entry the controller has already passed that lap, which is then not sent: it stays active until `IsoPoll` clears and unlinks it (852-855, 863), which can be before the controller's next lap reaches the entry, and is answered `USB_ERR_IO`. Inferred from the code; not read on a controller, and r0 not measured (the 2 ms sleep makes it about 2 on a controller that counts from its Run/Stop). WINUSB 1.4-pre (`src/nt/src/hcuhci.c`, SHA-256 `69154e16286617c3e8be702e57f138856fe4ebcf4b98b0be556084bd49a7ba13`, its start at 219 and 248, `FrameUpdate` at 342-345): the same code, not solved. The axis corrects it (section 4.1, rule 2: the low bits are the counter's), step 3u.

### 2.2 The interim xHCI core's pipe (question 1330)

rdc-usb-dos's image builds the interim xHCI core, not `src/xhci` (section 13, M1). Its isochronous pipe's ring has `ISO_SEGS` (4) segments of `SEG_TRBS` (256) TRBs, a link in each (`hcxhci.c` 120, 123, 1331), and holds `RingCapacity`, 4 x 255 - 1 = 1,019 TRBs (324-327), across the pipe's transfers: each packet takes one TRB, two where it crosses a 64 KB boundary, and a submit for which the ring has no room is refused `USB_ERR_BUSY` (1652-1658). So a pipe holds at least 509 packets queued, 1,019 where no packet crosses a 64 KB boundary, in service intervals of the endpoint: at an interval of one frame, more than 500 ms. Every TD goes with Start Isoch ASAP (1680), so the core has no window and no lead; a packet the controller could not serve in its interval is Missed Service, `USB_ERR_IO`, with the pipe's `IsoLate` set (1760-1765). It keeps no frame axis: its table has no `FrameRead` (section 9, "Step 2 as built"), so the seam's `UsbFrame` and `UsbIsoInfo` answer it `USB_ERR_PARAM` and it takes no explicit start frame. Read from the code; no figure here was measured.

## 3. What does not change

The packet list and its members; packet i in the i-th service interval after the start, the interval the endpoint's (`UsbIsoSlotUframes`, `usbxfer.c` 1537-1551: 2^(bInterval-1) microframes at high and SuperSpeed, frames at full speed); the ownership and the callback's argument (record 0045, section 4); the transfer's `Status`: `RDCU_OK` for a transfer that ran to its end whatever its packets' statuses, as the cores end it (`hcuhci.c` 866), else the status that ended it, a short IN never `RDCU_E_SHORT` (record 0056, question 1159); `Actual` the sum of the packets' `Actual`; a page list on an isochronous pipe of the UHCI, OHCI and EHCI cores, still `RDCU_E_NOT_SUPPLIED` (a limit of record 0056 this record keeps); the interim xHCI core, which gives out no `RDCU_CTL` and stays on Start Isoch ASAP; each core's bandwidth and placement (records 0021 and 0022); the URB translation, which stays in rdc-usb-windows.

## 4. The contract's slice, 0.16

### 4.1 The frame axis (questions 1309 and 1311)

Every controller has one frame number from its `RdcuCtlCreate` to its `RdcuCtlDestroy`: a 32-bit count of 1 ms frames that wraps from 0xFFFFFFFF to 0 and is compared modulo 2^32 (the paragraph "Frames" as it stands). A core keeps it by these rules, which are `XhciFrameNumber`'s made the contract's:

1. **It never goes back.** Two answers in turn, a and b, have b - a below 2^31.
2. **While the controller's counter runs** (started, not suspended, halted, failed or gone), a reading made less than a half lap of the counter after the one before (1,024 frames for an 11-bit frame counter, by the host's clock), the ordinary case, advances by the counter's own delta, which is then never ambiguous; a later reading is rule 5's. And its low bits equal the counter's frame bits (UHCI's 11, OHCI's 16, EHCI's and xHCI's 11 of microframe counters' bits 13:3): an explicit start frame names the frame the controller's list or ring is indexed by.
3. **While it does not run,** each answer is one more than the last. A reader that waits for a frame to pass never waits forever on a stopped bus (xHCI98's reason: usbport's wait after an open, `xhci_hw.h` 381-396).
4. **When it runs again,** the first reading moves forward to the next value whose low bits equal the counter's, at most one lap.
5. **A lap's guard** (question 1311): a reading made a half lap or more after the one before, by the host's clock (`RdcuSvcClockMs`), takes the clock's elapsed time for the advance, set to the nearest value whose low bits equal the counter's, a tie going forward. A host whose deferred runs stall for seconds then loses no lap: the clock's difference is within one resolution step of real time (at most 16 ms, `rdcuhost.h` 793-802), far less than half a lap. Rule 1 holds because the advance is at least the elapsed time less half a lap plus one, which is positive. An elapsed time of 2^30 ms or more is taken as 2^30 ms, so that one advance stays below 2^31 (rule 1); the axis then falls behind real time by the rest, still forward, which only a controller left unread for more than twelve days would show, and a 32-bit clock that wrapped whole between two readings is not told apart.

**The clock on the seam** (question 1332): the three cores keep the axis in both builds (section 7), and the host's clock of rule 5 is the seam's `OsTimeMs` (`usbos.h` 69), which the contract build maps to `RdcuSvcClockMs` (`usbhsvc.h` 159): the shared layer reads it, in `UsbIsoFrameNow` (section 9, "Step 2 as built"), and nothing else. A host of the seam gives the same rule's clock it gives today: on rdc-usb-dos, the time stamp counter calibrated against the PIT, or the PIT clock (its record 0035, section 4).

**The microframe** (question 1309): where the controller counts microframes (EHCI's `FRINDEX` bits 2:0, xHCI's `MFINDEX` bits 2:0), the microframe of the same reading, 0 to 7; `RDCU_NO_MICROFRAME` (0xFFFFFFFF) where it does not (UHCI, OHCI) and while the counter does not run. rdc-usb-windows's bus interface can then answer `QueryBusTimeEx` (2104-2116) from a reading in one hold.

### 4.2 The entries (questions 1308 and 1310)

```c
#define RDCU_NO_MICROFRAME      0xFFFFFFFFUL

typedef struct RdcuFrame {
    RDCU_U32    Frame;          /* the frame axis, section 4.1 */
    RDCU_U32    Microframe;     /* 0 to 7, or RDCU_NO_MICROFRAME */
} RDCU_FRAME;

RDCU_STATUS RdcuCtlFrame(RDCU_CTL *ctl, RDCU_FRAME *now);
```

`RdcuCtlFrame`: the controller's frame now. `RDCU_OK` from the create to the destroy, a stopped controller's answer by rule 3; `RDCU_E_PARAM` for a `now` of `RDCU_NULL`. Context: deferred, work; no contract lock held (question 1310); it takes the controller lock as `XhciFrameNumber` does. Never waits. A host that must answer above deferred context (rdc-usb-windows's bus interface above `DISPATCH_LEVEL`, 2008-2030) answers its own last reading, as it does today from the core's word.

```c
#define RDCU_ISOF_MOVES         0x00000001UL    /* question 1314 */

typedef struct RdcuIsoInfo {
    RDCU_U32    Frame;          /* now, as RdcuCtlFrame */
    RDCU_U32    Microframe;
    RDCU_U32    IntervalUframes;/* between two packets: 2^(bInterval-1) microframes
                                   at high and SuperSpeed, 8 times 2^(bInterval-1) at
                                   full speed */
    RDCU_U32    MaxPackets;     /* the most packets one transfer may hold: a transfer
                                   of more is refused RDCU_E_PARAM */
    RDCU_U32    MaxPacketBytes; /* the largest packet: wMaxPacketSize times its
                                   transactions, or the SuperSpeed Max ESIT Payload */
    RDCU_U32    Lead;           /* frames: a packet whose position is before Frame + Lead
                                   when submitted is late (section 4.4) */
    RDCU_U32    Ahead;          /* frames: the latest StartFrame taken is Frame + Ahead */
    RDCU_U32    Behind;         /* frames: the earliest is Frame - Behind */
    RDCU_U32    Span;           /* frames: no packet after Frame + Span; 0, no bound
                                   but MaxPackets */
    RDCU_U32    Flags;          /* RDCU_ISOF_* */
} RDCU_ISO_INFO;

RDCU_STATUS RdcuPipeIsoInfo(RDCU_PIPE *pipe, RDCU_ISO_INFO *info);
```

`RdcuPipeIsoInfo`: an isochronous pipe's limits, with the frame read in the same call. `RDCU_OK`; `RDCU_E_PARAM` for a pipe not isochronous or an `info` of `RDCU_NULL`; `RDCU_E_GONE` once the device's absence notice has begun. Context: deferred, work; no contract lock held. Never waits. The limits are the pipe's from its open to its close; only `Frame` and `Microframe` change between two calls. A port reset's gate (`RdcuSvcDevResetBegin`) leaves it open at every step, as it leaves `RdcuDevInfo`: it only reads and never waits. rdc-usb-class-drivers' lower edge states at its open the most packets of one transfer (its record 0008, section 3.5, "The capacity"): `MaxPackets` gives it.

### 4.3 The status (question 1316)

```c
#define RDCU_E_FRAME            (-17L)  /* a frame outside the window (0.16; record 0063) */
```

One meaning, a frame outside what the pipe can take: an `RdcuXferSubmit` refused for its `StartFrame` (section 4.4), and a packet not sent because its frame had passed. A URB translation maps the first to `USBD_STATUS_BAD_START_FRAME` and the second to `USBD_STATUS_ISO_NOT_ACCESSED_LATE`; class lower edges to their own.

### 4.4 Where packets go (questions 1313, 1314 and 1315)

At the submit, under the controller lock, with now the axis read then and the pipe's next position the one after its last packet queued. A position is a frame and a microframe; now's microframe is the reading's where the controller counts microframes (EHCI), else 0, and now + n frames means the position n frames on at now's microframe, so that EHCI's lead stays 16 microframes and its restart 64, as today (`hcehci.c` 1908, 1912).

- **`RDCU_ISO_ASAP`.** While the pipe's queued packets run to a position not before now + `Lead`, the transfer starts at the next position (a stream continues without a gap); otherwise at now + the core's restart lead (each core's own, 8 frames on the UHCI, OHCI and EHCI cores) rounded up to the interval's boundary, at most a frame (EHCI's rule, 1911-1912; microframe 0 on UHCI and OHCI, which count none), a pipe that had started noted late as today. A transfer whose last packet would fall after now + `Span` is refused `RDCU_E_BUSY`: the queue is full; submit again after a completion.
- **`RDCU_ISO_AT_FRAME`, every core.** Packet 0 at microframe 0 of `StartFrame`, packet i `i * IntervalUframes` microframes after it. Refused `RDCU_E_FRAME`, nothing queued: a `StartFrame` after now + `Ahead` or before now - `Behind` (the window).
- **`RDCU_ISO_AT_FRAME`, the UHCI, OHCI and EHCI cores** (no `RDCU_ISOF_MOVES`). Refused `RDCU_E_FRAME` too, nothing queued: a transfer whose last packet falls after now + `Span`; one whose every packet is late; one that starts before the pipe's next position while the pipe still has packets at or after now + `Lead` (an overlap). Otherwise accepted: its leading packets whose positions are before now + `Lead` are late, not sent, each answered `RDCU_E_FRAME` with `Actual` 0; the rest go in their frames. A `StartFrame` after the pipe's next position leaves those frames empty.
- **`RDCU_ISO_AT_FRAME`, the xHCI core** (question 1314; `RDCU_ISOF_MOVES` set). After the window, its engine's own choice stands, as xHCI98 makes it, all or nothing for the transfer (`hcdIsoPublish`, `xhci_xferio.c` 1059-1074, 1110-1141; `XhciXferIsoFramePolicy`, `XhciXferIsoStartPlan` and `XhciXferIsoUsesFrameIds`, `xhci_xfer.c` 3663-3757): no Frame ID on a controller below xHCI 1.0, nor without a frame sample; with CFC, Frame IDs on every TD when the packets' cadence agrees with the endpoint's and every packet's frame is inside the Frame ID window; without CFC, a Frame ID on the first TD alone, for a transfer that starts a data flow (`HCD_PIPE.IsoFlowFresh`) on an endpoint whose interval is a frame or less, when that frame is inside the window; otherwise Start Isoch ASAP for every TD, after the TDs queued. It drops no packet as late and refuses no overlap: a late start moves rather than loses its first packets, which `RDCU_ISOF_MOVES` tells an owner.
- **`StartFrame` at the end** (question 1313): before the callback starts, the core writes into the owner's transfer the frame of packet 0 as scheduled, for both policies: the frame chosen for an ASAP transfer; the frame given, for one at a frame placed by frame; for one the xHCI core published with Start Isoch ASAP, its estimate, the pipe's next frame while its queue holds a transfer, else now + IST + 1, the values `hcdIsoPublish` takes for an ASAP start (1124-1128). Today that function keeps the requested frame as `start` for an explicit start whatever it publishes (1122-1123) and sets the pipe's next frame from it (1163-1164); step 2x computes the estimate for a moved start, keeps it for the end, and sets the pipe's next frame from it. With `Status`, `Actual` and each packet's results `StartFrame` is guaranteed in a callback's argument (record 0045, section 4, extended).

The figures each core states are section 5's.

### 4.5 The cores' tables and the front (question 1319)

`RDCU_CORE` gains two members after its last, `CtlFrame` and `PipeIsoInfo`, of the entries' forms; a table written before them, with fewer initializers, has them `RDCU_NULL` (C89 zeroes the members an initializer leaves out). The front's `RdcuCtlFrame` and `RdcuPipeIsoInfo` answer `RDCU_E_NOT_SUPPLIED` with nothing done where the member is `RDCU_NULL`, as for record 0057's optional members (question 1118). Every core leaves them `RDCU_NULL` until its own step (section 9), and the shared layer's `RDCU_ISO_AT_FRAME` stays `RDCU_E_NOT_SUPPLIED` until step 2.

### 4.6 The host's timing (question 1312)

No new service and no new host guarantee. A transfer's end is taken by the deferred entry after its last packet's frame: the UHCI, OHCI and EHCI cores set the interrupt on the last packet's descriptor when the controller's interrupt is in use (`hcuhci.c` 805-807; `hcohci.c` 1029-1030), and in polled delivery the host's poll serves it. An owner keeps a stream full by keeping queued, ahead of now, at least its host's lateness of a deferred run plus `Lead` plus its own time from a callback to its next submit; `Span` and `MaxPackets` bound how much it may queue. Each host measures its lateness under load before claiming a figure (record 0006, choice 5): rdc-usb-dos's task 8.1 for the DOS driver, rdc-usb-windows's and rdc-winwdm's for theirs.

### 4.7 Each packet's result

| A packet | `Status` | `Actual` |
|---|---|---|
| Moved: an OUT sent; an IN that arrived, short or not | `RDCU_OK` | its bytes |
| A bus error (CRC, bit stuffing, time-out, overrun, underrun, a missed service, a descriptor still active after its frame) | `RDCU_E_IO` | 0, or what arrived where the controller says |
| Babble | `RDCU_E_BABBLE` | 0 |
| Late at the submit (section 4.4) | `RDCU_E_FRAME` | 0 |
| Not yet sent when a cancel or the stop ended the transfer | `RDCU_E_CANCELLED` | 0 |
| Its device or controller gone | `RDCU_E_GONE` | 0 |
| Not finished by any core for another reason | the transfer's end, or `RDCU_E_IO` where the transfer ended well (`DlDone`, as today) | 0 |

**A stream restarted late** (question 1333). No member says it: an ASAP owner tells it by `StartFrame`, which gives packet 0's frame but not its microframe. With S its last transfer's `StartFrame` and t that transfer's packets times `IntervalUframes`, the next transfer continues at a frame from S + floor(t / 8) to S + floor((t + 7) / 8), compared modulo 2^32; exactly S + t / 8 when t is a whole number of frames, as it always is at full speed. A later transfer whose written `StartFrame` is after that range was restarted, on the UHCI, OHCI and EHCI cores at now + the restart lead; the frames between are about those its stream lost, the microframes not recovered. A restart is never inside that range: it is made only when the pipe's next position is before now + `Lead`, and the restart lead, 6 frames more, puts it past the range's end. On the seam, `USB_XFER.IsoFrame` is the same frame, and the pipe's `IsoLate` says the stream ran dry at least once (`usbnt.h`). rdc-usb-dos's stream, which goes 10 ms further ahead after each late restart (WINUSB's `usb_iso_late`; its record 0035, section 4), takes the mark from it.

## 5. Each core's mapping

| | UHCI | OHCI | EHCI | xHCI |
|---|---|---|---|---|
| The axis read from | `FRNUM` & 0x7FF | `FMNUMBER` & 0xFFFF | `FRINDEX` >> 3 & 0x7FF, microframe `FRINDEX` & 7 | `MFINDEX` >> 3, as `XhciFrameNumber` and `XhciFrameSample` read it; its microframe read in the same hold (step 2x) |
| Kept in | the shared layer's axis in `USB_HC`, which replaces `FrameExt` | the same | the same, beside `UfExt`, which counts microframes on the axis | `XHCI_EXTENSION.FrameNumber`, its writers (`XhciFrameNumber`, `xhci_init.c` 2728, 2762, 2802; `XhciFrameSample`, 2941) given rule 5's guard and a clock reading kept beside the frame (step 2x): today each advances by the masked delta alone, so a 2,048 ms gap between two samples would advance by none. `XhciFrameIdNow`, which the publication calls under the controller lock and which rebuilds the frame from the last sample by a masked delta (2884-2885), is preceded in that hold by the guarded `XhciFrameSample` (step 2x), so that a publication delayed by a lap after the admission's reading still sees the frame now |
| `Lead` | 2 (`hcuhci.c` 786) | 2 (`hcohci.c` 995) | 2, compared in microframes from the reading's (16 microframes, `hcehci.c` 1908) | IST + 1 frames (`hcdIsoPublish`'s ASAP start, 1127) |
| Restart lead | 8 | 8 | 8, in microframes from the reading's, rounded up to the interval up to a frame (1912) | IST + 1 |
| `Ahead` | 900 | 900 | 900 | 895 |
| `Behind` | 1,024 | 1,024 | 1,024 | 1,024 |
| `Span` | 900 (the frame list's 1,024 entries less a margin, as today) | 900 (today's 30,000 narrowed to the others', below) | 900 | 0 (its ring bounds it) |
| `MaxPackets` | 512, what an empty ring holds (`UISO_TDS`, `hcuhci.c` 781) | 63 by default, up to 512 with the opt-in setting (section 15), at one packet to an ITD. Up to eight consecutive packets can share an ITD. The contract refuses a transfer above the granted figure with `RDCU_E_PARAM` | 128: a split pipe takes one descriptor a packet (`hcehci.c` 1927), a high-speed pipe one a frame for every packet of that frame (1961-2003), so an empty ring holds 128 packets at any interval; it can take more where a high-speed frame holds several packets, but a contract transfer of more than 128 is refused `RDCU_E_PARAM`; a high-speed frame's packets lie within seven pages of its first or the transfer is refused (1994-1995), a limit of the buffer, not of the count | `IsoMaxPackets` |
| Queued across a pipe's transfers (question 1334) | 512 TDs, one a packet (781): 512 packets, at an interval of one frame 512 frames | 63 usable ITDs by default, up to 512 with the opt-in setting (section 15). Each holds one packet, or up to eight of one transfer at an interval of one frame whose buffers run on within two pages | 128 descriptors (`EISO_DESC`): a split pipe one a packet (1927), so 128 packets, at an interval of one frame 128 frames; a high-speed pipe one for each frame a transfer has packets in (1971), so at least 128 packets, and at an interval of a frame or less up to 128 frames, fewer where two transfers share a frame; longer intervals leave frames empty and cover more | its ring's, not read for this row (step 2x states it) |
| `MaxPacketBytes` | `wMaxPacketSize` | `wMaxPacketSize` | `wMaxPacketSize` times its transactions (`Mult`, 1918) | the Max ESIT Payload, up to 65,536 where the xHC and the burst count allow it. One packet may span pages (section 14, contract 0.44) |
| `RDCU_ISOF_MOVES` | no | no | no | yes |

The three cores of WINUSB 1.4 are given one window, 900 frames ahead and 1,024 behind, so that an owner's numbers do not depend on the controller under a full-speed device: OHCI's 30,000 (`hcohci.c` 1001) is a limit of its 16-bit frame field, not of a stream's need, and no consumer of section 1 queues more than a second. `Behind` 1,024 is xHCI98's `XHCI_PIPE_ISO_START_RANGE`, so a client of rdc-usb-windows's URB path is answered alike on every core.

**What a pipe holds** (question 1334). On the three cores `MaxPackets` is also a conservative figure of the pipe's descriptor storage: its ring has room for at least `MaxPackets` packets queued across its transfers, and a submit for which the ring has no room is refused `RDCU_E_BUSY` (`USB_ERR_BUSY`, `hcuhci.c` 781, `hcohci.c` 1012, `hcehci.c` 1927 and 1971). Room is not the only bound: a submit is admitted by the lead, `Span` and the placement too (section 4.4), so an owner that keeps no more than `MaxPackets` packets queued, the last of them not after now + `Span`, is never refused for room, and in frames it may count on the smaller of `MaxPackets` x `IntervalUframes` / 8 and `Span`. The row above gives each core's own storage: at an interval of one frame UHCI holds 512 packets, 512 frames, more than a stream of 150 ms; OHCI by default holds at least 63 packets, covering 63 frames, and an opt-in pipe can hold up to 512 packets at one per ITD (section 15); EHCI's split pipe 128 packets, covering 128 ms, so a full-speed stream behind a transaction translator at an interval of one frame holds 128 ms; a high-speed pipe at an interval of a frame or less at most 128 frames, and more at longer intervals. OHCI takes the host queue request under task 4.11 (section 15). An owner whose target is more than its pipe holds is bounded by the pipe, as WINUSB's own DOS stream is bounded by its packets (rdc-usb-dos's record 0035, section 4).

## 6. The xHCI core's packet lengths (question 1317)

The contract says the owner fills each packet's `Length` and the core fills `Actual` and `Status` (`rdcuhost.h` 349-352). `hcdIsoPackets` writes `Length` from the offsets instead, because xHCI98's engine was written for a URB, whose packets carry none. On the contract the owner's `Length` is read and never written: the check becomes each packet's `Offset + Length` within the buffer and not past the next packet's `Offset`, and `Length` at most the endpoint's Max ESIT Payload. A gap between two packets is allowed, as on the other cores. The change is an adaptation of an arrived file and so an entry of `scripts/arrival/permitted-adapt.json` with its reason (`AGENTS.md`, "Adapting the candidate in place"); rdc-usb-windows's host, whose URB translation fills `Length` from the offsets before the submit, sees the same lengths.

Section 14 widens the xHCI Max ESIT Payload and maps the bytes of each packet across physical runs. The owner's offsets and lengths still describe the transfer, including any gaps.

## 7. The shared layer

A pure unit, `src/common/rdcuiso.c` with `src/include/rdcuiso.h` (beside `rdcucore.h`, so that every build that compiles `src/common` finds it), private to the cores, that includes `rdcutypes.h` alone, calls no service and keeps no state of its own: the cores' locks guard what it is given. `rdcutypes.h` and not `rdcuhost.h`, so that the interim seam's build, which every host of the seam compiles from `src/common` (rdc-usb-dos among them, with a header of its own named `rdcuhost.h`, as `rdcufront.c`'s head records), takes it too: the three cores' frame counters move onto it in both builds (step 3). Its answers are codes of its own (`RDCU_ISOP_*`), which the caller maps to the seam's or the contract's. Built in step 1, used from step 2.

- **The axis.** `RDCU_ISO_AXIS` (the frame, the counter's last reading, the clock's at it, whether the counter ran) with `RdcuIsoAxisInit`, `RdcuIsoAxisRead(axis, raw, mask, ms)`, the rules 2, 4 and 5 of section 4.1 for a counter whose frame bits are `mask` (0x7FF or 0xFFFF), and `RdcuIsoAxisIdle(axis)`, rule 3.
- **The place.** `RdcuIsoPlace(ask, plan)`: section 4.4's rules for both policies, from the policy, `StartFrame`, the packet count, the interval in microframes, now with its microframe, the pipe's figures (`Lead`, the restart lead, `Ahead`, `Behind`, `Span`) and whether the pipe has started with its next position; it answers its OK with packet 0's frame and microframe, the count of late packets, whether a stream restarted late and the pipe's next position, or its codes for `RDCU_E_FRAME`, `RDCU_E_BUSY` and `RDCU_E_PARAM` (a count of 0 or above 4,096, an interval of 0, above 2^18 or not a power of two, a figure of 2^30 or more, a policy not listed: bounds that keep every difference of two positions below 2^31). It is the three cores' rules; the xHCI core applies its window alone (section 4.4) and does not call it. `RdcuIsoPacketAt(plan, interval, i, frame, microframe)` gives packet i's position.

What WINUSB 1.4's isochronous scheduling (task 4.11's candidate) adds beyond this, its stream scheduling across transfers, stays a candidate; the cores' own restart rule is kept as it stands (section 2).

## 8. Tests

- **Step 1, host-only, not visible in a guest.** `tests/host/test_isoslice.c` over `rdcuiso.c` alone: the axis's five rules (a counter's wrap; readings at 1, 1,023 and 1,024 frames apart against the clock; idle answers; the move forward after idle and its bound; the 32-bit wrap; OHCI's 16-bit counter; a pseudo-random run of readings checked against a model of true time, the answer always the true frame plus one constant while the counter runs); each rule of section 4.4 at its edges, both policies, at full and high speed with intervals of 1, 2, 8 and 64 microframes, across the 32-bit wrap; the refusals. `tests/host/test_front.c` gains the two entries through a model core with and without the members. Built with GCC (32-bit and 64-bit, `-std=c89 -pedantic -Wall -Wextra -Werror`), then with MSVC 6.0 or Open Watcom 2 in `scripts/test-usb.ps1`; altered copies of `rdcuiso.c` and `rdcufront.c`, each failing a check. `tests/compile` builds the header on its four kits through `build-contract.ps1` in the batch's whole build.
- **Steps 2 and 3.** The shared layer's wiring on the fake host of the contract (`test_ctdev.c`, the device layer's suite) and its seam forms on the fake seam host (`test_isoseam.c`), as built (section 9, "Step 2 as built"); each core's on its register model (`test_sched_uhci.c`, `test_sched_ohci.c`, `test_sched_ehci.c` already execute isochronous transfers against a device model, task 3.3): an explicit start in its frame's list entry, late packets not linked and answered `RDCU_E_FRAME`, the axis across a suspend and a restart, `StartFrame` written back; the xHCI core on `test_xhci_adapt.c` with its engine's existing suites (`test_xhci_iso.c`). Altered copies for each rule.
- **Guests.** None for this record (the maintainers' minimal smoke set): the frame axis and an explicit start are read by the class and DOS consumers' own steps, on QEMU's `usb-audio` where their records say so, and any isochronous use not read is listed as untested in `testing/untested-release-1.md`.

## 9. The steps and the lanes (question 1318)

| Step | What | Depends on | Can run beside | Contract |
|---|---|---|---|---|
| 1 | The declarations of section 4 in `rdcuhost.h` and `rdcucore.h`, the front's two entries, `rdcuiso.c` and `rdcuiso.h`, `test_isoslice.c` and `test_front.c`'s rows, altered copies; every core's members `RDCU_NULL` | this record | - | 0.16 |
| 2 | The shared layer's wiring: `USB_HC`'s axis and an `HCD_OPS` member that reads the counter (appended, `RDCU_NULL` in a core not yet moved), `USB_XFER`'s start policy and frame (appended), `USB_ERR_FRAME` mapped to `RDCU_E_FRAME`, `rdcudev.c`'s `RdcuCtlFrame` and `RdcuPipeIsoInfo` for the three cores, `RDCU_ISO_AT_FRAME` accepted where the core's member is set, `StartFrame` written in `DlDone`; the seam's `UsbFrame` and `UsbIsoInfo` (question 1331); the fake seam's tests | 1 | 2x | 0.16 |
| 2x | The xHCI core: rule 5's guard in every writer of its axis (`XhciFrameNumber`, `XhciFrameSample`) with the clock kept beside it, the guarded sample taken in the publication's hold before `XhciFrameIdNow`, and tests of a stalled sampling and of a publication delayed a lap with no sample between; `CtlFrame` over `XhciFrameNumber` with its microframe; `PipeIsoInfo` from the pipe, `MaxPacketBytes` at most 4,096; before a contract transfer is accepted, one of more than `IsoMaxPackets` packets refused `RDCU_E_PARAM`, no ownership kept and no callback (today the count is checked by `hcdIsoAdmit`, `xhci_xferio.c` 950-953, whose place against the adapter's acceptance step 2x reads and, where it is after it, moves the check before), tested at `MaxPackets` and one more, on a pool ring and a ring page, for both policies; section 6's lengths; `HCD_USBD_BAD_START_FRAME` as `RDCU_E_FRAME`; a moved start's estimate kept for `StartFrame` and the pipe's next frame set from it, `StartFrame` written for both policies; its permitted adaptations | 1; record 0061's step 4 for a pipe to open | 2, 3u, 3o, 3e | 0.16 |
| 3u, 3o, 3e | UHCI, OHCI and EHCI each: its counter's member, `FrameExt` (or `UfExt`'s base) on the axis, `IsoSubmit` through `RdcuIsoPlace` with late packets not linked, its `MaxPackets` (section 5) given to the shared layer, which refuses a contract transfer of more `RDCU_E_PARAM`, its table's two members set; its register model's rows, the `MaxPackets` boundary among them | 2 | each other, 2x | 0.16 |
| C | Consumers, each in its own repository and record once the core's pin moves: rdc-usb-class-drivers' task 1.3 isochronous slice (a frame query in its lower edge, the adapter's rows on the contract); rdc-usb-dos's task 8.1; rdc-usb-windows's URB path through `RdcuCtlFrame` when its xHCI host moves to the contract; rdc-winwdm's `GET_CURRENT_FRAME_NUMBER` | 2 and the core's step for the controller they use | each other | - |

Each step is one branch, reviewed and merged in its batch; steps 2 and 2x, then 3u, 3o and 3e, are the parallel lanes. No step changes the seam's own (non-contract) build but step 1's new unit, which no core calls in step 1, step 2's appended members, its status `USB_ERR_FRAME` and its new unit `usbiso.c` with the seam's two functions (question 1331), which no core calls in step 2, and the three cores' frame counter. On OHCI and EHCI the counter keeps its numbers: each starts its count and its last reading at 0 (`hcohci.c` 411-412, `hcehci.c` 1116-1117), so its first update makes the count equal the controller's, as the axis's first reading does. On UHCI it does not, by design: step 3u corrects D1 (section 2.1).

### Steps for the amendment (section 14)

| Step | What | Depends on | Can run beside | Contract |
|---|---|---|---|---|
| A1 | Overflow table, run validation and builder fixtures. Prepare wide chains with the old open bound still applied. | 2x | A2 | 0.43 |
| A2 | Prepare completion classification, event-loss fencing and their fixtures behind the old live behavior. | 2x | A1 | 0.43 |
| A3 | Prepare packet-run fill, direct contract mapping, packed shares and copy-back with fixtures. Keep the existing live path. | A1 | A2 | 0.43 |
| A4 | Prepare the event and transfer ring allocations, wrap ownership, event admission and wide request sizing with open and publish fixtures. Keep the legacy open, allocation, submission and reporting behavior live in 0.43. | A1, A2, A3 | - | 0.43 |
| A5 | Activate the endpoint and ETE gates, event ring sizing, wide counts, record and share allocations, submit and builder enforcement, event admission, loss fence, DMA map rule and ring publication with public reporting, contract 0.44 and settings table version 4 in the same change. Verify the boundaries, both host views and the settings pin-move fixtures in section 14.7. Each consumer adopts the pin together with its version 4 settings producers in section 14.6. | A4 | - | 0.44 |


### Step 1 as built

On `wt/iso`, after this record was agreed. Contract 0.16 in `src/include/rdcuhost.h`: `RDCU_E_FRAME` (-17); the frame axis's rules beside `RDCU_FRAME` and `RDCU_NO_MICROFRAME`; `RDCU_ISO_INFO` with `RDCU_ISOF_MOVES`; `RdcuCtlFrame` and `RdcuPipeIsoInfo`; the transfer description's "Frames" restated as section 4.4 has it, `StartFrame` added to what the core fills and to what a callback's argument guarantees; the device layer's statement that a table may leave the two out until its step, and that a port reset's gate leaves `RdcuPipeIsoInfo` open. `src/include/rdcucore.h`: `CtlFrame` and `PipeIsoInfo` after `LogClear`, following the 0.15 log members. `src/common/rdcufront.c`: the two entries, each `RDCU_E_NOT_SUPPLIED` with nothing done where its member is `RDCU_NULL`. The pure unit of section 7, `src/common/rdcuiso.c` with `src/include/rdcuiso.h`, its answers `RDCU_ISOP_*`, listed in `scripts/build-usb.ps1`'s units. Tests: `tests/host/test_isoslice.c` (in `scripts/test-usb.ps1`), `tests/host/test_front.c`'s case of the two entries, `tests/compile/contract_host.c`'s assertions of the version, the status and the two structures' layouts and a use of each name, `tests/compile/core_table.c`'s count of members and the two given their entries. The four cores' tables are not touched: C89 gives the two members `RDCU_NULL` in each, as question 1319 has it; GCC's `-Wextra` notes the initializers missing in them (`-Wmissing-field-initializers`, a warning, not an error; read for the UHCI, OHCI and EHCI cores, the xHCI core's table written the same way) until each core's step sets them. No core calls the unit yet, and `RDCU_ISO_AT_FRAME` stays `RDCU_E_NOT_SUPPLIED` on the shared layer until step 2. The readings: `docs/testing/contract-isochronous.md`.

### Step 2 as built

On `wt/iso2`, from `wt/iso` with record 0056's step 7's rest (contract 0.14) and record 0060's step 2a (0.15) merged first, as the minors' order has it: `RDCU_CORE`'s `CtlFrame` and `PipeIsoInfo` follow the log part's three members (`LogEntries`, `LogPart`, `LogClear`) and stay last, `tests/compile/core_table.c` asserting both parts. The contract stays 0.16: `rdcuhost.h` gains nothing.

- **`usbnt.h`, both builds** (question 1335). `USB_ERR_FRAME` (-13), the contract's `RDCU_E_FRAME`, which `UsbCtlStatus` maps (`rdcuctl.c`). `HCD_OPS.FrameRead(Hc, &Raw, &Mask, &Uf)`, appended after `Retire` in the contract build's table and after `IrqStep` in the seam's: the counter's frame bits, their mask (0x7FF or 0xFFFF) and the microframe of the same reading or `USB_NO_UFRAME`, under the lock, registers alone, `FALSE` when the counter does not run; `NULL` in every core until its step 3. `USB_HC.IsoAxis` (`RDCU_ISO_AXIS`, so `usbnt.h` includes `rdcuiso.h`) and `USB_HC.IsoMaxPackets`, appended: the axis zeroed with the state, which is `RdcuIsoAxisInit`'s, and the core's `MaxPackets` set at its start, 0 for a core without `FrameRead`. `USB_XFER.IsoPolicy` and `IsoStart`, appended, with `USB_ISO_ASAP` and `USB_ISO_AT_FRAME`: the start asked, which a core with `FrameRead` reads and never writes; `USB_XFER.IsoFrame` is its answer, packet 0's frame on the axis as scheduled. The three cores' window of section 5 as `USB_ISO_LEAD_FRAMES` (2), `USB_ISO_AHEAD_FRAMES` (900), `USB_ISO_BEHIND_FRAMES` (1,024) and `USB_ISO_SPAN_FRAMES` (900), beside `USB_ISO_RESTART_FRAMES` (8). `USB_ISO_INFO`, the seam's form of `RDCU_ISO_INFO`, its members the same.
- **`src/common/usbiso.c`, new, both builds** (questions 1331, 1332 and 1335). `UsbIsoFrameNow(Hc, &Uf)`, the lock held: while the controller runs (`Running`, and not `Sleeping`, `Failed`, `Removed` or `Retired`) and `FrameRead` answers `TRUE`, `RdcuIsoAxisRead` with the counter's bits, its mask and `OsTimeMs`; otherwise `RdcuIsoAxisIdle` and `USB_NO_UFRAME`. `UsbFrame(Hc, &Frame, &Uf)` and `UsbIsoInfo(Pipe, &Info)`, the seam's forms of the two entries: each takes the lock, never waits, and answers `USB_ERR_PARAM` with nothing written for a core without `FrameRead` (the interim xHCI core among them); `UsbIsoInfo` answers `USB_ERR_PARAM` for a pipe not open or not isochronous and `USB_ERR_NODEV` for a device gone (`Gone`; in the contract build once its absence notice has begun, `Absent`, the boundary `RdcuPipeIsoInfo` states), and gives `IntervalUframes` from `USB_PIPE.IsoSlots`, `MaxPackets` from `USB_HC.IsoMaxPackets`, `MaxPacketBytes` as `wMaxPacketSize` times `Mult` at high speed, the window's constants and `Flags` 0. Its own unit, so that the units every host of the seam links (`usbxfer.c`, `usbdisc.c`) take no new call: a host that calls neither links neither `usbiso.c` nor `rdcuiso.c`; a core that calls `UsbIsoFrameNow` (steps 3u, 3o, 3e) brings both into every build of it.
- **`src/common/rdcudev.c`, the contract build.** `UsbDlCtlFrame` and `UsbDlPipeIsoInfo`, over `UsbFrame` and `UsbIsoInfo`: `RDCU_E_PARAM` for a `now` or an `info` of `RDCU_NULL` or a pipe not isochronous, `RDCU_E_NOT_SUPPLIED` with nothing written for a core without `FrameRead`, `RDCU_E_GONE` once the device's absence notice has begun (`RdcuPipeIsoInfo`, as `RdcuDevInfo`). No table names them yet: each core's step 3 sets its two members to them. `Check`: a policy other than `RDCU_ISO_ASAP` and `RDCU_ISO_AT_FRAME` is `RDCU_E_PARAM`; `RDCU_ISO_AT_FRAME` is accepted where the core has `FrameRead` and `RDCU_E_NOT_SUPPLIED` elsewhere, as before; a transfer of more packets than `USB_HC.IsoMaxPackets`, once the core sets it, is `RDCU_E_PARAM` before the core is called. `Submit` passes the policy and `StartFrame` as `IsoPolicy` and `IsoStart` and sets `IsoFrame` to `StartFrame`. The window, the span, the overlap and late packets are the core's placement under the lock in its submit (`RdcuIsoPlace`, step 3): the core answers `USB_ERR_FRAME` for a refused start, which the submit answers `RDCU_E_FRAME`, and writes `USB_ERR_FRAME` into a late packet's status, which `DlDone` answers `RDCU_E_FRAME`. A request held (a cancel's gate, a Clear TT Buffer's hold) is placed when it is given; one the core refuses then ends with that status in its callback, each unfinished packet with it (`DlDone`, as today). `DlDone` writes `StartFrame` from `IsoFrame` for every isochronous transfer (question 1313).
- **`StartFrame` of a transfer no core placed** (question 1336): a transfer ended before a core placed it (cancelled while held, or ended by the stop before it was given) gives back the `StartFrame` it was submitted with, which `Submit` put in `IsoFrame`. Until a core's step 3, its `IsoFrame` is its own count's frame (`FrameExt`, `UfExt`), written back as today's cores write it, which is not on the axis; no owner can compare it with the axis then, `RdcuCtlFrame` answering `RDCU_E_NOT_SUPPLIED`.
- **Tests.** `tests/host/test_ctdev.c`'s case of the wiring in the contract build, its model core given `FrameRead` or not, and `tests/host/test_isoseam.c`, new, the seam's forms in the seam's own build on the fake host of the seam (`tests/host/README.md`); the suites that link `rdcudev.c` link `usbiso.c` and `rdcuiso.c` (`scripts/test-usb.ps1`, the GCC commands in `tests/host/README.md`); `scripts/build-usb.ps1` lists `usbiso.c`; `tests/host/test_zlp_uhci.c`'s check of `USB_XFER`'s size follows the two members (116 bytes in a 32-bit build, 168 in a 64-bit one). Altered copies of `rdcudev.c`, `usbiso.c` and `rdcuctl.c` each fail one of the two. The readings: `docs/testing/contract-isochronous.md`, "Step 2".

What steps 3u, 3o and 3e each add on this: the core's `FrameRead` (UHCI `FRNUM`, OHCI `FMNUMBER`, EHCI `FRINDEX` with its microframe; `FALSE` while asleep or reading all ones), its `FrameExt` (or `UfExt`'s base) replaced by `UsbIsoFrameNow` on `USB_HC.IsoAxis`, its `IsoSubmit` through `RdcuIsoPlace` with `IsoPolicy` and `IsoStart`, late packets not linked and given `USB_ERR_FRAME`, a refused start `USB_ERR_FRAME` and a full ring `USB_ERR_BUSY`, `IsoFrame` from the plan, `USB_HC.IsoMaxPackets` set at its start (section 5), and its table's `CtlFrame` and `PipeIsoInfo` set to `UsbDlCtlFrame` and `UsbDlPipeIsoInfo`; with its register model's rows (section 8). A submitter of the seam that does not zero its `USB_XFER` sets `IsoPolicy` once its core reads it.

### Step 2x as built

On `wt/x63s2x`, from `dev` after record 0065 (contract 0.18) and step 3u had merged, with record 0060's step 2c (`wt/x60s2c`) under it, both touching `src/xhci/xhci_adapt.c`. The contract stays 0.16's slice: `rdcuhost.h` and `rdcucore.h` gain nothing. Questions 1373 to 1375 (section 12) were raised and decided as it was built.

- **The frame axis and its guard** (section 4.1; question 1373). `XhciFrameNumber` (`src/xhci/xhci_init.c`) becomes `XhciFrameRead(ext, &microframe)`, which also answers the microframe of the same reading of MFINDEX (bits 2:0), `XHCI_FRAMEAX_NO_MICROFRAME` (0xFFFFFFFF, `RDCU_NO_MICROFRAME`'s value) on its stall path, and `XhciFrameNumber` is that read with no microframe. Its synced branch and `XhciFrameSample` advance the published number by `XhciFrameaxAdvance` (`src/xhci/xhci_frameax.c`, written new, pure): below half a lap (1,024 ms) by the host's clock since the last reading the counter's masked delta, as before; from half a lap the elapsed time, at most 2^30, moved to the nearest value whose low eleven bits are the counter's, a tie forward (rule 5). The clock, `RdcuSvcClockMs`, is read at each reading of MFINDEX and kept in `XHCI_CORE.FrameClockMs`, appended at the end of `XHCI_CORE`, outside the extension, so that no field moves. The resync after a stall (rule 4) and the stall path (rule 3) are unchanged. `xhci_init.c`'s changes are four regions of `scripts/arrival/permitted-adapt.json`; `XHCI_CORE`'s field is in the closing insert of `xhci_core.h` in `scripts/arrival/hcd-ranges.json`.
- **The publication** (section 5, the xHCI column). `hcdIsoPublish` (`src/xhci/xhci_xferio.c`) calls `XhciFrameSample` in its hold before `XhciFrameIdNow`, so that a publication made a lap after the admission's reading sees the frame now. An explicit start whose plan is neither Frame IDs on every TD nor the first TD's (`XHCI_ISO_START_FRAME_IDS`, `XHCI_ISO_START_FIRST_FRAME_ID`) goes with Start Isoch ASAP and takes the estimate an ASAP start takes, the pipe's next frame while its queue holds a transfer, else now + IST + 1; `StartFrame` and the pipe's next frame are written from the frame so chosen for both policies once the publication is accepted, and neither for a refused one (question 1313).
- **The packets' lengths** (section 6; question 1374). `hcdIsoPackets` reads each packet's `Length`, the owner's, and never writes it: `Offset + Length` within the buffer and not past the next packet's `Offset`, `Length` at most the Max ESIT Payload; a gap between two packets is allowed. rdc-usb-windows's `rdcuxhci.sys` writes each packet's `Length` 0 before its submit (its `src/wdm/rdcu_hcd_io.c` 774 at `72a816cd`) and relied on the core to derive it: it fills each `Length` from the URB's offsets when its pin moves past this step, a follow-up of that repository.
- **The table** (sections 4.2 and 5). `RdcuCoreXhci`'s `CtlFrame` answers `XhciFrameRead` and its microframe; `PipeIsoInfo` the pipe's limits: `IntervalUframes` 2^Interval of its Endpoint Context, `MaxPackets` its `IsoMaxPackets`, `MaxPacketBytes` its Max ESIT Payload up to a page, `Lead` the controller's IST + 1 frames (1 before a start has decoded IST), `Ahead` 895, `Behind` 1,024, `Span` 0, `RDCU_ISOF_MOVES`; `RDCU_E_PARAM` for a pipe not isochronous or no storage, `RDCU_E_GONE` once the device's absence notice has begun.
- **The submit's refusals** (question 1375). Before a transfer is accepted, so that no ownership is kept and no callback runs: an isochronous transfer with no packet list, no packet, more packets than the pipe's `IsoMaxPackets` or a policy not listed is `RDCU_E_PARAM` (`XhciAdaptXferLimits`, `src/xhci/xhci_adapt_dev.c`), and an explicit start outside 1,024 frames behind to 895 ahead of the frame read then is `RDCU_E_FRAME`. `hcdIsoAdmit` keeps its own checks behind them as they arrived; a start that the window held at the submit but not at the fill ends in its callback, `HCD_USBD_BAD_START_FRAME` now `RDCU_E_FRAME` there, for the transfer and for each of its packets, none sent (`hcdXferRdcuStatus`, `hcdIsoRdcuStatus`, the adapter's `xhciAdaptStatusOf`; section 4.7).
- **What links it.** `xhci_frameax.c` is in `scripts/build-usb.ps1`'s list of `src/xhci` and in `test_cmd`'s link (`scripts/test-usb.ps1`, and `tests/xhci98/run-host-tests.cmd`, its entry of `permitted-adapt.json` widened); `scripts/arrival/src-xhci98.json` names it and its header written new. rdc-usb-windows's own build of the core's files takes it at its pin move.
- **Tests.** `tests/host/test_xhci_frameax.c`, new, over the pure guard (rule 5's cases, a stalled sampling from 1,024 to 65,536 ms, the tie, the cap, a run against true time on a 1 ms and a 16 ms clock); `tests/host/test_xhci_iso.c` (the lengths against a model of section 6's rule, the sample before the Frame ID's reading, the moved start's estimate idle and behind queued TDs, a new flow's first Frame ID keeping the frame asked, `StartFrame` for both policies, nothing written for a refused publication, the bad start frame's status); `tests/host/test_xhci_adapt.c` (the two entries over a fake of the frame read, the pipe's limits and their refusals, the packet bound at `MaxPackets` and one more on a pool ring and a ring page for both policies, the window's edges across the 32-bit wrap). `tests/xhci98/test_cmd.c`, which includes `xhci_init.c`, gains `test_frame_axis` (regions of `permitted-adapt.json`; its clock and MFINDEX stand-ins variables, 0 elsewhere): the guard through the real `XhciFrameRead`, `XhciFrameSample` and `XhciFrameIdNow`, the clock kept, a sample and a Frame ID after a lap and more with no reading between, as a publication delayed after the admission's reading has them, and the microframe of each reading. The publication's own call of the sample before the Frame ID is `test_xhci_iso`'s, on stubs. The readings: `docs/testing/contract-isochronous.md`, "Step 2x".

Host-only, not visible in a guest: no host of the contract opens an isochronous pipe of the xHCI core yet (the adapter's table gives no `PipeOpen`).

## 10. Risks

- **A lap lost before step 2.** Until a core keeps the axis, nothing reads its counter between two isochronous submits; the axis's rule 5 is what step 2 adds, and step 1's tests cover it.
- **The window narrowed on OHCI.** An owner that queued beyond 900 frames on OHCI now gets `RDCU_E_BUSY`; no client of section 1 does.
- **The xHCI core's moved starts** differ from the other cores' late packets; `RDCU_ISOF_MOVES` tells an owner, and the written `StartFrame` says where a transfer went.
- **Two numbers, one counter.** The xHCI core keeps its own axis (`XhciFrameNumber`) and the other three the shared layer's; both meet section 4.1, and `test_isoslice.c` and the xHCI suites test each against the same rules.

## 11. What stays

The packet list, the transfer description's members, the ownership, the callback's argument as record 0045 states it (with `StartFrame` added to what it guarantees), each core's bandwidth and placement, the page-list limit of the three cores, the interim xHCI core, rdc-usb-windows's URB translation and its interim seam to the xHCI core. The A5 amendment retains the URB packet representation and changes WDM staged IN routing as described in section 14.6.

## 12. Questions

- **1308. The entries** (section 4.2): (a) two, `RdcuCtlFrame` for the controller's frame and `RdcuPipeIsoInfo` for a pipe's limits with the frame (recommended: a URB's `GET_CURRENT_FRAME_NUMBER` and a bus interface need the controller's frame with no pipe, and a class lower edge needs a pipe's limits at its open); (b) `RdcuPipeIsoInfo` alone; (c) the frame a member of `RDCU_STARTED` read by the host. Decided as (a).
- **1309. The microframe** (section 4.1): (a) read in the same hold where the controller counts microframes, `RDCU_NO_MICROFRAME` elsewhere and while the counter does not run (recommended: rdc-usb-windows's `QueryBusTimeEx` needs it from one reading, and it costs one register read the frame takes anyway); (b) frames only. Decided as (a).
- **1310. The frame query's context** (section 4.2): (a) deferred or work, no contract lock held, the controller lock taken (recommended: `XhciFrameNumber` takes it, and a reading in one hold with the axis's update needs it; a host above that keeps its own last answer, as rdc-usb-windows does); (b) any context, a published word read without the lock. Decided as (a).
- **1311. The frame axis** (section 4.1): (a) xHCI98's rules, monotone, congruent with the counter while it runs, one more than the last answer while it does not, forward to congruent after, with a lap's guard by the host's clock (recommended: they are what usbport's waits needed of xHCI98, and the guard keeps a lap on a host whose deferred runs stall); (b) the counter extended by its delta alone, as the three cores do today. Decided as (a).
- **1312. The host's timing** (section 4.6): (a) no new service or guarantee: a transfer's end from its last packet's interrupt or the host's poll, the owner sizing its queue from `RdcuPipeIsoInfo` and its host's measured lateness (recommended: the cores already set the interrupt on the last packet, and a bound no host has measured would be a claim); (b) a stated bound on a deferred run's lateness in the contract; (c) a periodic tick asked through `RdcuSvcTickWant` while an isochronous pipe is open. Decided as (a).
- **1313. `StartFrame` at the end** (section 4.4): (a) written before the callback with packet 0's frame as scheduled, for both policies, the xHCI core's estimate for a transfer it moved (recommended: usbdi gives it back, an ASAP owner needs it to continue at a frame, and the xHCI core writes it for ASAP already); (b) for ASAP alone; (c) never. Decided as (a).
- **1314. An explicit start the core cannot place by frame** (section 4.4): (a) xHCI98's publication with Start Isoch ASAP kept, stated in the contract and flagged by `RDCU_ISOF_MOVES` (recommended: parity with xHCI98, whose comment records that Windows 7's `usbaudio.sys` gives every transfer of an asynchronous stream an explicit start, `xhci_xferio.c` 1067-1069); (b) refused `RDCU_E_FRAME`; (c) the late packets dropped as on the other cores. Decided as (a).
- **1315. The window, the lead and late packets** (section 4.4): (a) on every core a start outside now - `Behind` to now + `Ahead` refused `RDCU_E_FRAME`; on the UHCI, OHCI and EHCI cores also a last packet after now + `Span` and a transfer all late or overlapping the queued packets refused `RDCU_E_FRAME`, and leading late packets not sent and answered `RDCU_E_FRAME`, positions compared in microframes where the controller counts them; the xHCI core's engine choosing after the window, as question 1314 keeps it (recommended: usbdi's own split between a bad start frame and a packet not accessed late, which the URB path maps, and each core's figures stated); (b) a late start moved to ASAP on every core; (c) every late start refused. Decided as (a).
- **1316. The status** (section 4.3): (a) `RDCU_E_FRAME`, one new status for both (recommended: one meaning, a frame outside what the pipe takes, which the URB translation tells apart by where it comes); (b) `RDCU_E_PARAM` at the submit and `RDCU_E_IO` for a packet, as today. Decided as (a).
- **1317. A packet's `Length` on the xHCI core** (section 6): (a) the owner's, read and never written, checked against the next packet's offset and the Max ESIT Payload (recommended: the contract says the owner fills it, and a gap between packets is allowed on the other cores); (b) derived from the offsets as today, the contract restated. Decided as (a).
- **1318. The steps and the lanes** (section 9): (a) as section 9, step 1 the contract and the pure unit, then the shared layer and the xHCI core side by side, then the three cores side by side, host-only (recommended: each lane touches one core's files); (b) one step. Decided as (a).
- **1319. The tables before each core's step** (section 4.5): (a) the two members `RDCU_NULL` until that core's step, the front answering `RDCU_E_NOT_SUPPLIED` (recommended: as question 1118, and a table written before them needs no edit); (b) every core's members set at once in one step. Decided as (a).
- **1330. The interim xHCI core under a host of the seam** (section 2.2; section 13, M1): (a) its pipe's capacity stated from its code, no frame axis and no explicit start for it in this record, a host of the seam sizing its queue from the stated figure (recommended: rdc-usb-dos's image builds it and needs only the figure for an ASAP stream, and an axis for it would be a new core step beside record 0061's move to `src/xhci`, which keeps xHCI98's axis); (b) an axis and the seam's two functions for it now; (c) the stated figure alone, the DOS host waiting for `src/xhci` for any sound on xHCI. Decided as (a).
- **1331. The slice on the seam** (section 9, "Step 2 as built"; section 13, M2): (a) `UsbFrame` and `UsbIsoInfo`, the seam's forms of `RdcuCtlFrame` and `RdcuPipeIsoInfo`, in both builds, in a unit of their own, step 2 (recommended: rdc-usb-dos's host and rdc-usb-class-drivers' adapter run on the seam in release 1 and need a pipe's limits at its open and the frame for an explicit start, and the contract's entries are then a thin layer over them); (b) the contract's entries alone, the seam's hosts ASAP only with figures from this record. Decided as (a).
- **1332. Rule 5's clock on the seam** (section 4.1; section 13, M3): (a) `OsTimeMs`, the seam's clock, which the contract build maps to `RdcuSvcClockMs` (recommended: one call in both builds, and each host of the seam already gives it); (b) a clock asked of the host for the axis alone. Decided as (a).
- **1333. How an owner tells a stream restarted late** (section 4.7; section 13, M4): (a) by `StartFrame` against the frames where its last transfer's next position may fall (one frame at full speed, at most two at high speed, the microframe not given), stated, no new member; on the seam `USB_XFER.IsoFrame` and `USB_PIPE.IsoLate` (recommended: `StartFrame` is written back for both policies from step 2, a restart's written frame is always after that range, and a new member would change 0.16's layout); (b) a flag in the completed transfer. Decided as (a).
- **1334. A pipe's capacity in frames** (section 5; section 13, M5): (a) `MaxPackets` stated as also a conservative figure of a pipe's descriptor storage across its transfers, admission bounded by the lead, `Span` and the placement besides, each core's storage in frames stated, no host-sized ring in release 1, a larger ring a candidate under task 4.11 (recommended: the figures follow from the rings as they stand, and sizing a ring per host is a change of each core's allocation that no step of this record makes); (b) a member of `RDCU_ISO_INFO` for the frames a pipe holds; (c) a setting for the ring's size. Decided as (a).
- **1335. The cores' part in the shared layer** (section 9, "Step 2 as built"): (a) `HCD_OPS.FrameRead` reading the counter's bits, mask and microframe under the lock, `USB_HC.IsoMaxPackets` set at the start, the three cores' window as constants of `usbnt.h`, the axis read and kept by `src/common/usbiso.c` alone (recommended: one place keeps the axis's rules for the three cores, each core reads only its register, and the window is section 5's for all three); (b) each core keeping its own axis and answering the figures itself. Decided as (a).
- **1336. `StartFrame` of a transfer no core placed** (section 9, "Step 2 as built"): (a) the start asked given back (recommended: no frame was scheduled, an owner at a frame gets its own frame back, and an ASAP owner gets what it put there); (b) 0. Decided as (a).
- **1373. Where the xHCI core's lap guard is kept** (section 9, "Step 2x as built"): (a) its arithmetic a pure unit written new, `src/xhci/xhci_frameax.c`, called by `XhciFrameRead` and `XhciFrameSample`, the clock at the last reading in `XHCI_CORE.FrameClockMs`, appended outside the extension (recommended: the rule tested apart from the controller sequence `xhci_init.c` needs, and the extension's layout and the snapshot's offsets unchanged); (b) the arithmetic in `xhci_init.c` and the clock in the extension (the snapshot's offsets move, and the rule is tested only through `test_cmd`'s controller model); (c) `rdcuiso.c`'s axis for the xHCI core too (a second axis beside `FrameNumber`, which rdc-usb-windows's URB path reads). Decided as (a).
- **1374. The owner's packet lengths and rdc-usb-windows's host** (section 6; section 9, "Step 2x as built"): `rdcuxhci.sys` writes each packet's `Length` 0 and relies on the core to derive it. (a) the core reads the owner's `Length` as question 1317 decided, and rdc-usb-windows fills each `Length` from the URB's offsets when its pin moves past this step, a follow-up of that repository (recommended: the contract's rule in one place, and that host's change is two lines of its fill); (b) the core derives the lengths when every packet's `Length` is 0 (two meanings of one list); (c) section 6 left until that host changes. Decided as (a).
- **1375. Where the xHCI core refuses an isochronous transfer at the submit** (section 4.4; section 9, "Step 2x as built"): (a) in the adapter's submit before the transfer is accepted, the packet count, the list and the policy `RDCU_E_PARAM` and the window `RDCU_E_FRAME` against the frame read then, `hcdIsoAdmit` keeping its own checks as they arrived, a start stale by the fill ending `RDCU_E_FRAME` in its callback (recommended: no ownership kept and no callback for a refused transfer, and the arrived engine unchanged there); (b) `hcdIsoAdmit` moved before the acceptance (the record's fill split from its admission). Decided as (a).

- **1376. How a host requests a pipe queue** (section 15): (a) request milliseconds with a default of 0 and report the granted packet count per pipe (recommended: the same duration can apply to different intervals while default rings keep their sizes); (b) set a fixed larger ring for every OHCI pipe. Decided as (a) under the standing instruction.
- **1377. Failure to allocate the requested OHCI ring** (section 15): (a) refuse the pipe with the existing out-of-memory error (recommended: the host can rely on the reported reservation); (b) open with a smaller ring. Decided as (a) under the standing instruction.

- **1378. EHCI pipe grant and scope** (sections 16.1-16.2). (a) Grant the interval-derived count with eight spare packets and a floor of 128. Clamp at 2,048 and reserve one iTD per granted packet. Keep split pipes at 128 siTDs and apply the feedback rule in question 1383 (recommended). (b) Reserve only for fully packed frames. Decided as (a) under the standing instruction.
- **1379. EHCI allocation and schedule lifetime** (sections 16.2 and 16.5). (a) Allocate at open, unwind a shortage and open with the setting-zero ring, and use the existing window, unlink and halt proofs. Carry the worst-case reservation into DOS pool sizing at the pin move (recommended). (b) Refuse the open on a shortage. Decided as (a) under the standing instruction.
- **1380. EHCI high-bandwidth submission** (sections 16.3-16.4). (a) Preflight each opted-in high-speed request, keep the periodic budget, and allow 256 KiB with a per-request packet check and live descriptor charges on pipes reporting the flag in question 1382 (recommended). (b) Raise the controller-wide byte limit. Decided as (a) under the standing instruction.
- **1381. DOS setting and verification** (sections 16.4-16.7). (a) Keep DOS's single shared 320 ms setting for OHCI and xHCI sound admission. Use 150 ms as the camera planner's minimum sizing target. Keep zero as the contract default, check aggregate admission and the DOS DMA budget, and test baseline and deep modes in the host and emulator paths (recommended). (b) Set DOS to 150 ms for the camera. Decided as (a) under the standing instruction.
- **1382. EHCI deep pipe limits** (section 16.4). (a) Report `RDCU_ISOF_DEEP` (0x2) in `RDCU_ISO_INFO.Flags` in contract 0.46, with the 256 KiB per-request ceiling and room for `MaxPackets` packets however the requests divide them (recommended). (b) Derive the limits from the controller type. Decided as (a) under the standing instruction.
- **1383. EHCI high-speed feedback grant** (section 16.1). (a) Keep a high-speed isochronous IN endpoint with feedback usage at the 128-packet floor (recommended). (b) Size it from the shared setting like a data endpoint. Decided as (a) under the standing instruction.


### Amendment questions

- **Q-A1. Extended TBC (decided by the maintainers).** Core 0.2.1.0 implements the complete extended encoding and its fixtures. ETE defaults to off behind the setting in section 14.1 until a reading on a real controller with ETC is recorded (task 4.15-R). This is the hardware-evidence gate for enabling the default. The standing rule still calls for implementing the supported path and retaining the encoding and ring limits that apply in the effective mode.
- **Q-A2. Wording.** Use the existing status and refusal count. Document the ETE setting and default as specified in section 14.1.


## 13. Input from rdc-usb-dos's record 0035

rdc-usb-dos's record 0035 (the sound core on DOS), section 4.1, read against this record as first drafted, lists where it and its host do not meet, M1 to M7. Its host's figures: a deferred run at each timer tick while DOS is safe, 18.2 a second, 54.9 ms apart; about 93 ms between services in the worst case while DOS is safe (its estimate: a tick plus the longest call read, 38.0 ms, emulator readings without sound); 173 to 195 polls a second with `/RTC`; no bound while DOS is unsafe. Each is answered here:

| | Asked | Answer |
|---|---|---|
| M1 | What the interim xHCI core's pipe holds, or that DOS waits for `src/xhci` | Stated: at least 509 packets, 1,019 where none crosses a 64 KB boundary, ASAP only, no axis (section 2.2; question 1330) |
| M2 | A seam entry for a pipe's limits (`MaxPackets`, `Lead`, `Span`, the frame) in step 2 | `UsbIsoInfo` and `UsbFrame`, step 2, for the UHCI, OHCI and EHCI cores once each core's step 3 gives `FrameRead` (question 1331) |
| M3 | The seam's clock named for rule 5 | `OsTimeMs` (section 4.1; question 1332) |
| M4 | A mark of a late restart in the completed transfer | `StartFrame` against the frames its last transfer's next position may fall in, stated; the microframes lost not recovered (section 4.7; question 1333) |
| M5 | The pipe's capacity in frames, and whether a host may ask more descriptors | Stated per core, `MaxPackets` a conservative figure of a pipe's descriptor storage, admission bounded by the lead, `Span` and the placement besides; no host-sized ring in release 1 (section 5; question 1334). At a one-frame interval the full-speed split pipe of EHCI holds 128 packets, covering 128 ms: a stream of 150 ms behind a transaction translator does not fit and is bounded to that |
| M6 | Rule 5 tested with a gap of several seconds | `test_isoslice.c` reads after 3,000 and 5,000 ms (step 1) and `test_ctdev.c` through the shared layer after 7,000 ms (step 2) |
| M7 | Nothing (no new host service) | Agreed |

## 14. Amendment: xHCI isochronous packets above one page

The maintainers place this amendment in core 0.2.1.0 (task 4.15). At A5 the xHCI core opens SuperSpeed and SuperSpeedPlus isochronous endpoints with a Max ESIT Payload above 4,096 bytes when the endpoint parameters, burst encoding and ring can carry the interval. One contract packet is one service interval and one Isoch TD, which can carry several physical runs. The WDM bridge and the DOS host keep the same transfer and packet structures.

### 14.1 Endpoint parameters and scheduling

- Use ceil(ceil(payload / MaxPacketSize) / (MaxBurstSize + 1)) to test required bursts on both selection/reservation and direct open, following the existing parser check in xhci_pipe.c:793-805. With LEC clear the limit is three bursts and 49,152 bytes (48 KiB). SS Mult 0 through 2 permits one through three bursts even with LEC. With LEC set the legacy two-bit XHCI_TRB_TBC_MAX is 3, encoding four bursts and at most 65,536 bytes (64 KiB). With effective ETE, admit a fifth through a thirty-second burst under the SSP service model, subject to the other endpoint and ring checks. With ETE off, refuse a wide pipe requiring more than four bursts with counted XHCI_PIPE_ESIT_REFUSED, even on a controller with ETC. With ETC present, refusal above four bursts while ETE is clear follows the default exact-count policy even though the controller supports extended encoding. With ETE on, use the same refusal for a thirty-third burst. Section 4.11.2.3 describes the legacy fields as hints when LEC is set, ETC is clear and Max ESIT Payload exceeds 64 KiB. This amendment retains the exact-count admission rule on those controllers. Keep descriptor validation and the zero-bandwidth case.
- Max ESIT Payload Lo has 16 bits. Hi has eight bits with LEC and is reserved zero otherwise (xHCI 1.2c, Tables 6-8 and 6-11 and section 6.2.3.8, p.420). The combined field holds up to 16 MiB minus one. The TD encoding sets the lower ceiling: 31 full bursts of 16 packets plus up to 16 packets in the last burst described by TLBPC, each at most 1,024 bytes, gives 512 USB packets and 524,288 bytes (512 KiB). For a given endpoint the bound is 32 * (MaxBurstSize + 1) * MaxPacketSize, further bounded by the descriptor and admitted ring. Apply the applicable raw field and byte bounds to SSP dwBytesPerInterval before rounding (xhci_pipe.c:734-750), and check the burst count independently. With LEC, 65,535 is Hi 0, Lo 0xffff, 65,536 is Hi 1, Lo 0, and 524,288 is Hi 8, Lo 0. A payload above 48 KiB requires SSP and LEC. hcdCfgCountEndpoint counts ESIT refusals in SsEndpointsEsitRefused.
- Reject an SSP companion with dwBytesPerInterval zero and positive MaxPacketSize as XHCI_PIPE_MALFORMED in the parser used by selection/reservation and direct open. Today xhci_pipe.c:722-752 and 793-811 can accept it, and XhciPipeZeroBandwidth tests MaxPacketSize alone (275-278). It escapes the packet-length bound at xhci_xferio.c:939-959, supplies no staged share (xhci_staging.c:1379-1386) and reaches a builder that refuses zero MaxEsitPayload (xhci_xfer.c:3857-3862). Preserve the valid zero-bandwidth alternate with MaxPacketSize zero and the zero-byte TD on an active endpoint as separate cases.
- For pre-1.0 controllers keep the present endpoint payload cap of 4,096 bytes (xhci_pipe.c:57,796-798), the legacy KiB form and the one-burst builder limit. Enforce the cap and the one-burst limit through counted ESIT refusal at selection/reservation and direct open, before configuring the pipe. Preserve valid zero-bandwidth alternates. Widening the legacy form needs a pre-1.0 specification basis for its encoding.
- USBWIN 1.3, src/core/xhci.c lines 1018-1110 in the Windows repository's USBWIN-1.3 snapshot, checks the TBC and TLBPC formulas only. Its ASAP path emits one Isoch TRB per packet, with ISP on IN and IOC every eighth packet and on the last queued in that batch. It has no chain, Frame ID or event-ring budget. It agrees with xhciXferIsoBurstFields: TDPC is max(1, ceil(length / MaxPacketSize)), TBC is ceil(TDPC / (MaxBurstSize + 1)) - 1, and TLBPC is (TDPC - 1) mod (MaxBurstSize + 1). A zero-byte interval still consumes one TD (sections 4.14.1 and 4.14.2.1). No code is copied.
- Keep XHCI_PIPE_AVG_TRB_ISOCH at 3,072 (xhci_pipe.c:44,706). Section 4.14.1.1 gives 3 KiB as a reasonable initial estimate and defines the average as average TD bytes divided by average TRBs per TD, including Link, No Op and Event Data TRBs. The xHC uses Average TRB Length for system-bus bandwidth (Table 6-11). Max ESIT Payload separately reserves USB bus time (section 6.2.3.8). Check that the estimate survives endpoint context programming (xhci_cfgctl.c:503-509 and xhci_ctx.c:328-343) with staging enabled and disabled. Measure actual bandwidth and timing on a controller.

HCCPARAMS2 bit 6 is Extended TBC Capability (ETC), defined in section 5.3.9, Table 5-16. Read it through the existing reachable HCCPARAMS2 path (xhci_init.c:739-743 and xhci_caps.c:1455-1459). Treat an absent register, a pre-1.0 controller or LEC clear as ETC unavailable. Extended TBC Enable (ETE) is controller-wide in USBCMD bit 14 (section 5.4.1, Table 5-20). Set ETE only with ETC and an explicit opt-in, before Run/Stop is set and before any Isoch TD can be published. Keep the mode fixed for the ring lifetime. Preserve it on operational USBCMD writes and across halt and save/restore, and reprogram it after reset before enabling producers. Check restart and restore with both narrow and wide pipes. Leave the optional Extended TBC TRB Status Enable (TSC_EN) clear, independently of ETC_TSC.

Name the start setting RdcUsbXhciExtendedTbc, following RdcUsbXhciCommandTimeoutMs (rdc-usb-windows src/wdm/rdcu_hcd_ctl.c:373,1207-1208). Append RDCU_SET_XHCI_EXTENDED_TBC at index 8 and advance RDCU_SET_TABLE_VERSION to 4 and RDCU_SET_COUNT to 9 with contract 0.44 (src/include/rdcuhost.h:651-703,734-735). Read it in HcdCtlStartSettings (xhci_adapt_off.c:285-329 and the corresponding Windows part). Every host supplies the indexed entry for every controller class, with RDCU_SET_ABSENT and value 0 when the setting is unset. Section 14.6 gives the pin-move requirements. Only FOUND with value 1 opts in. An ABSENT or INVALID entry or any other value keeps ETE clear. Document this setting here, in the contract settings table and in the Windows and DOS host setting documentation when their pins move. Log the effective mode at start. Narrow pipes use legacy encoding by default. Explicit opt-in on a capable controller selects extended encoding for every isochronous pipe, because ETE is controller-wide. The default-off evidence gate is lifted by the recorded real-controller reading in 4.15-R.

xhci_cfgctl.c builds the input context through XhciBuildEndpointContext in xhci_ctx.c. Program Max Packet Size, Max Burst Size, Interval, Average TRB Length and Max ESIT Payload Lo/Hi from the admitted endpoint. Under LEC leave Mult reserved zero, since the xHC derives the burst budget from the payload and packet and burst sizes (Table 6-8, sections 4.14.2.1 and 4.14.2.1.3). The Endpoint Context has no ETE field. Carry the effective controller mode from open to the builder for every isochronous pipe. Follow section 4.6.6 for Add/Drop Context flags, with a replacement using Drop and Add for its DCI and the old producer fenced before reuse. Require successful Configure Endpoint before the matching USB SET_CONFIGURATION or SET_INTERFACE and before publication. Failure takes the existing command unwind and returns provisional resources.

### 14.2 Mapping and building a packet

USBPORT_ISO_PACKET keeps its size, fields and existing one- and two-fragment meanings. For a core-owned packet with FragmentCount greater than two, its first two runs are inline and Reserved0 is a zero-based index in the request's overflow table. Reserved0 is unused by usbport and ignored for the original counts. XHCI_ISO_REQUEST carries a pointer and populated run count, with no table for the original callers. A run is address Lo, address Hi and length. Store the table beside each transfer's packet block, with room for at most MaxPackets times max(T - 2, 0) runs, where T is defined below. The record owns both through the mapped wait and publication. Reset both on reuse. XhciPipeIsoFragments remains the old page-split helper for its existing fixtures. The core fill walks the actual runs.

Use one normalization rule to size and build wide contract isochronous requests (MaxEsitPayload > 4,096). Narrow requests stay on their present mapping, staging and placement paths. Walk packet bytes in Pages or DevAddr for direct DMA and at packed offsets in the staged share. Check the logical packet extent against Length by subtraction before adding offsets, then prove coverage in the page list, contiguous device range or share. Check the page extent including PageOffset, page alignment, and 32-bit device addresses through the last byte. Merge adjacent pieces within a packet only inside the same 64 KiB window and cut every contiguous run at each window boundary before storing it. Each normalized run emits one data TRB, including one 17-bit count of 65,536 for an aligned contiguous 64 KiB packet. An unaligned contiguous 64 KiB packet emits two. A zero-length packet emits one empty TRB with no source lookup or DMA, even if other packets have data or the caller's sparse buffer has nonzero Length with every packet empty.

Replace hcdPlanChunk at contract start (xhci_adapt.c:506-513), the capped direct SG build and dispatch (xhci_xferio.c:691-722,774-794), and the old hcdIsoFill page split and hcdSgPa lookup for isochronous packets (1020-1045). Replace the staged StageIsoBase span gates (xhci_xferio.c:1394-1400 and HcdStageIsoFill in xhci_staging.c:819-839) with checked packed-byte coverage. Keep those chunk and SG rules for their other callers. Retain the independent device MaxTransfer and SgMax bounds (2 MiB, xhci_adapt_dev.c:118-133), including PageOffset plus Length for Pages. MaxPackets and MaxPacketBytes alone do not guarantee that the buffer span is admissible.

For wide requests the builder checks the inline runs and overflow range (pointer, index and count by subtraction), each high dword, each run's last address and window, and the count against the per-packet T used at open. Start with remaining = Length, check Length against Max ESIT Payload, subtract each nonzero run only if it fits remaining, and require zero remaining at the end. For an empty packet require exactly one zero run. Validate all packets and count the real emitted TRBs before emission or ring writes. The core-owned path emits the normalized runs without further splitting. For legacy one- and two-fragment callers keep xhciXferEmitIsoFragment's window splitting and count those emitted TRBs before reservation. Both paths emit an Isoch TRB with Frame ID or SIA and burst fields, then Normal TRBs. CH is set on all but the last, ISP is set on every IN data TRB, and IOC and any BEI are on the last only. Keep the existing BEI cadence and frame policy.

For wide TDs on xHCI 1.0 and later, let L be the TD's bytes, M the USB Max Packet Size and S the cumulative bytes through the current TRB. Where the field is TD Size, each non-final TRB encodes min(31, ceil(L / M) - floor(S / M)). The final TRB encodes zero, including for partial USB packets and zero-byte TDs. At L = 3,000 and M = 1,024, a non-final TRB ending at S = 1,500 encodes 2, and the tail encodes 0. At L = 49,152 and M = 1,024, a non-final TRB ending at S = 4,096 encodes 31. An aligned 65,536-byte packet in a single Isoch TRB has TD Size zero with ETE clear. Keep the existing KiB calculation (xhci_xfer.c:335-357,3558-3602) for the pre-1.0 endpoint bounds in section 14.1.

In xhci_xfer.c, xhciXferIsoBurstFields validates the computed TBC and TLBPC against the selected encoding before any masking. With ETE clear, encode TBC using XHCI_TRB_TBC in DW3 bits 8:7 and use XHCI_TRB_TD_SIZE in DW2 bits 21:17. With ETE set, encode TBC (burst count minus one, 0 through 31) in the initial Isoch TRB's five-bit DW2 TD Size/TBC field, at bits 21:17, and write DW3 bits 8:7 zero with TSC_EN clear. In both modes DW3 bits 19:16 hold TLBPC (USB packets in the last burst minus one, 0 through 15). The chained Normal TRBs still carry ordinary TD Size in DW2 bits 21:17, including zero on the Normal tail. This follows sections 4.11.2.3, 4.11.2.4 and 6.4.1.3, Tables 6-33 and 6-34, and the Normal TRB definition in Table 6-21. Name the extended packing explicitly alongside XHCI_TRB_TBC and XHCI_TRB_TD_SIZE in xhci.h. A single Isoch TRB is both head and tail and retains TBC with ETE set. The final-TRB TD Size clear must leave it intact.

### 14.3 Ring space and admission

RdcUsbDmaStaging 0 is the default. Use the worst-case count T only to size and admit wide requests. This guarantees a request of the reported count even when every packet starts at the worst offset on discontiguous Pages. A bound based on a particular buffer would only be known at submit. The unstaged worst case T for L greater than zero is ceil((L + 4,095) / 4,096), or floor((L - 2) / 4,096) + 2 for L >= 2. The simpler floor((L - 1) / 4,096) + 2 is a conservative bound and can be one high when L is one past a page multiple. Use the exact bound, with T = 1 for L = 0 or 1. A physical page cannot straddle a 64 KiB boundary, and the merges never create such a crossing. At the endpoint maximum this is T = 13 at 48 KiB and T = 17 at 64 KiB. For a contiguous staged packet use the same worst-offset formula with 65,536 in place of 4,096, giving T = 2 at 48 and 64 KiB and T = 9 at 512 KiB. At 512 KiB the unstaged bound is T = 129. Choose T from the pipe's actual staging mode before allocating the packet records. Use the endpoint maximum even for a request whose actual runs merge down to fewer TRBs.

A transfer ring segment must fit within one 64 KiB window (section 4.9, p.153 and Table 6-1). Keep each wide isochronous TD contiguous within that segment. Keep narrow TDs on the existing Link and publication rules. If the next TD will not fit before the Link, plan up to T - 1 standalone Transfer No Ops with CH, ISP and IOC clear (sections 4.11.5.1, 4.11.7, 4.11.7.1 and 6.4.1.4). The group has at most one wrap. Keep its first and last physical data-slot indices, slot count and starting cycle, and record the padding range separately from its packet TDs. The packet iterator walks owned slots in ring order, skipping the Link and typed padding before advancing the packet ordinal. It returns the head and tail of each packet TD and classifies a pointer into padding separately. The present walk treats each TD from FirstIndex as a packet (xhci_xfer.c:4114-4131), so a standalone No Op would shift subsequent results.

Build the group and padding with the first physical slot held invalid, clear Link CH at the wrap, and commit by publishing that slot's cycle after the complete group is visible (xhci_ring.c:671-707). Busy leaves the slots, enqueue position and cycle intact. Physical ownership covers cancellation, cancellation No Ops, dry settlement and reclamation. Choose restart dequeue and DCS from the first physical slot of the surviving group, including leading padding, or from the enqueue index and cycle if there is no survivor (current restart selection in xhci_xfer.c:3069-3105). Preserve the physical range and cycle when replacing cancelled slots with No Ops. A stop naming padding can supply a physical stop position to the stop/cancel path with zero packet bytes. An error naming padding follows pipe recovery without answering or advancing a packet (today a failed lookup takes recovery at xhci_xfer.c:4333-4349). Final-tail retirement requires the last packet's tail and physical group ownership. Measure the longest consecutive pad's effect on service cadence on a controller (section 6.4.1.4).

For wide pipes, raise the page-ring limit XHCI_ISO_PAGE_MAX_RING_TRBS from 256 to 512 (510 data slots), with XHCI_XFER_MAX_ISO_PAGE_TRBS and the controller's IsoTrbs scratch following it. IsoTdLengths still has 128 entries. The segment is at most 8 KiB, with at most 16 KiB allocated under the padding quirk. For a wide page ring, in hcdCfgIsoPage call RdcuSvcDmaAlloc in work context with page alignment and boundary 65,536 for the full requested block, including quirk padding. Keep XhciRingInit's physical extent check and the pool ring's existing checked placement. HcdDmaStreamAlloc currently uses a shared 2 GiB boundary (xhci_cfgctl.c:906,5841-5862 and xhci_adapt.c:4282-4299). Keep it for streams and keep the share allocator's large boundary (xhci_staging.c:1289,1390-1395). Free with the existing DMA lifetime and keep rules, using the same requested bytes, VA and device address. Windows tracks the full backing bytes on an aligned suballocation retry (rdcu_hcd_csvc.c:395-458), while DOS searches its arena for a fitting extent (rdcuos.c:217-259). On failed allocation or extent check fall back to an admitted pool ring, releasing the page grant above the pool charge. Roll back the full backing allocation and all credits on later open failure. Keep XhciPipeIsoPageWanted at Interval <= 2, with the existing QEMU force and quirk handling subject to the same admission. Also seek a page ring at any interval if the pool cannot guarantee one maximum-size packet. Fall back only when the pool can provide that guarantee.

Account for isochronous producers per event ring under the controller lock. Of N entries reserve 63 for other producers and one for the Event Ring Full indication. Admit new wide reservations only within N - 64. Charge each active or reserved isochronous ring that can publish its usable slots plus nine. A short plus IOC tail takes at most two events on at least two data slots, and the extra nine cover a dry event per publication and one running. Reserve the stop/cancel command and stop-event overhead from the other-producer headroom and hold a stopped ring's data charge through the fence. BEI delays interrupts and still consumes event entries (Table 6-34). Charge twice the usable slots plus nine for XHCI_QK_ISOCH_SUCCESS, allowing one extra success per error TRB (xhci_xfer.c:4214-4235), and keep those pipes on the pool. A ring that cannot publish at all needs no charge.

Contract-only hosts currently use the 256-entry segment in the common block (xhci_mem.c:123-127, xhci.h:940 and xhci_adapt_off.c:361-366). The Windows part separately selects its larger ring through RdcUsbXhciEventRingTrbs and XhciEventRingPick, which holds pre-1.0 controllers at 256 (rdcu_hcd_ctl.c:313-314,927-956 and xhci_caps.c:1231-1243). At A5 prefer a separate XHCI_EVENT_RING_BIG_TRBS segment for the contract-only path on a validated xHCI 1.0 or later controller. Allocate and zero it in exclusive start work before programming the ERST. Use page alignment and a 64 KiB boundary, and validate the returned device extent. HcdSvcEventRing supplies the chosen segment to xhciProgramEventRing, which already sets ERST size from the returned count (xhci_init.c:1520-1548). The separate grant avoids moving the common-block regions and adds 16 KiB (four DOS arena pages) per controller, retaining the existing 4 KiB page in the common block. DOS rounds grants to pages and searches for a free aligned run within the boundary, from an arena capped at 2,048 pages (rdcuos.c:55,92-100,216-256). Keep the in-block 256 for pre-1.0 controllers or if the optional grant fails or returns an invalid extent. Release an unused grant on fallback and include the live segment in the existing start unwind, safe stop and DMA retention rules (xhci_adapt.c:1865-1879,3322-3348). Keep the chosen segment through the controller start lifetime.

A wide page grant adds 16 to 448 slots above the pool's 62 while leaving room for one ordinary pool pipe. Reserve wide credits before allocation or enable, including forced, quirk and replacement cases. A full page plus the reserved pool allowance needs 64 + 519 + 71 = 654 entries. At 256 entries the budget is 192, and an otherwise empty ledger can grant a 112-slot wide page (121 charged) with 71 left for one pool. At 1,024 entries the budget is 960. Duplex audio with feedback costs 3 * 71 = 213 on pool rings or 263 with one 112-slot page. Webcam plus microphone costs 2 * 71 = 142 on pools or 192 with one such page. A full wide page plus two ordinary pools costs 661 and fits at 1,024.

Keep the narrow pipe's existing grant and allocation rules, including pool fallback, quirk and replacement behavior. Size narrow pages with the legacy page cap, effective event capacity from before this amendment (256 on the contract-only path) and narrow-only charges. This keeps the larger event ring and the new wide reservations from changing narrow allocations. Today XhciPipeIsoGrant allows for two pool base charges (xhci_pipe.c:297-321), while hcdCfgIsoPage charges a pool even when no budget remains (xhci_cfgctl.c:879-899). Preserve that compatibility behavior, including the third narrow pool at 256 entries (213 charged against 192, an overage of 21). A narrow page followed by two narrow pools also opens at 256 (263 charged). Record all narrow charges in the actual ledger, including the doubled charge for the success quirk. If a legacy narrow open exhausts or exceeds the target, allow its existing publication path and rely on the loss fence in section 14.5. Refuse new wide reservations that would exceed the actual budget with the existing resource failure. Reuse live credits only after the old producer is fenced and ERDP has passed its remaining events. Until then count both reservations in the actual ledger, including replacements admitted by the narrow compatibility rule.

For wide publication, apply the same lifetime to space inside each reservation: a retired data-slot or publication allowance cannot back a new publication until the associated events have been accounted for and the corresponding ERDP write is visible to the controller. When completion is by cancellation, dry settlement, or a quirk sequence with a possible late duplicate, keep the allowance until the endpoint has passed the affected TDs or has stopped, and the drain has consumed their events and published ERDP. Gate a retry on that fence and on sufficient allowance for the entire planned group. Return unused provisional credits on rollback and retain live credits until the same producer and ERDP fence on close. If other producers exceed their headroom or the controller reports a loss, use section 14.5.

| Usable physical slots | T = 13 | T = 17 | T = 4 | T = 2 |
|---|---|---|---|---|
| Pool, 62 | 4 / 3 | 3 / 2 | 15 / 14 | 31 / 30 |
| Budget-limited page, 112 | 8 / 7 | 6 / 5 | 28 / 27 | 56 / 55 |
| Full page, 510 | 39 / 38 | 30 / 29 | 127 / 126 | 255 / 254 |

For wide pipes each cell is raw depth / guaranteed depth for a group at any ring index, in intervals (microframes at Interval 0). Multiply by 2^Interval for the microframe depth at other intervals. The guarantee charges up to T - 1 wrap No Ops. At the worst starting offset, 4,097 bytes uses two pages and 4,098 uses three. The table precedes the 128-packet cap and the staging-share limit. The full page guarantees 38 microframes (4.75 ms) at 48 KiB unstaged, against three on the pool, at Interval 0. First-copy time and DOS deferred service within the scheduling lead require separate readings.

For a wide pipe with capacity C, a ring guarantees one maximum-size TD at any enqueue index when 2 * T - 1 <= C. A TD also cannot occupy more data slots than are free, even when it needs no padding. The payload bound for the atomic TD and padding rule is (floor((C + 1) / 2) - 1) times the split unit plus one, capped by the endpoint and encoding rules above. Use 4,096 as the split unit for direct Pages admission and 65,536 for the staged mode. DevAddr can use fewer slots, while one advertised limit must also cover Pages. The limits below apply before checking staging allocation or current free slots.

| Ring kind | Usable data slots | Maximum unstaged payload | Maximum staged payload | Guaranteed depth at 512 KiB, unstaged / staged before share |
|---|---:|---:|---:|---:|
| Pool | 62 | 122,881 bytes | 524,288 bytes | 0 / 6 |
| Budget-limited page example | 112 | 225,281 bytes | 524,288 bytes | 0 / 11 |
| Full page | 510 | 524,288 bytes | 524,288 bytes | 2 / 55 |

Use the actual admitted C for other grants. The largest unstaged interval needs at least 257 data slots to hold the worst TD and wrap padding. Reserve enough event credits for the needed grant before open. If no supported ring can hold the maximum TD and its required padding, refuse the endpoint with counted XHCI_PIPE_ESIT_REFUSED, with no partial TD or reduced MaxPacketBytes. If a ring could hold it but credits or memory are unavailable, return the existing resource failure and unwind. Temporary occupancy after a successful open follows the busy and retry rule below.

For MaxEsitPayload <= 4,096, preserve IsoMaxPackets, packet block and share allocation, emitted TRBs and publication. Use 62 on a pool and min(page capacity, 128) on a page (xhci_cfgctl.c:1081-1095), with the existing staged share and submit checks. Do not apply T, add wrap padding or gate narrow publication on event credits. Preserve XHCI_XFER_ISO_TOO_LARGE for a built group larger than total capacity and XHCI_XFER_BUSY for temporary occupancy, with the existing held-queue path when an earlier group is pending (xhci_xfer.c:3998-4013, xhci_xferio.c:1625-1645). The common loss fence and an explicitly enabled controller-wide ETE mode apply as described in sections 14.5 and 14.1.

For a wide pipe set IsoMaxPackets to min(floor((capacity - (T - 1)) / T), 128, floor(share / MaxEsitPayload)) when staged, omitting the share term when unstaged. Keep zero-bandwidth refusal separate. Determine mode, admitted capacity and share first, then size the wide packet block and overflow table from the same count and T. IsoMaxPackets is the field used by allocation, public reporting, synchronous submit, hcdIsoAdmit and builder setup (xhci_cfgctl.c:1081-1095, xhci_adapt.c:2218-2221, xhci_adapt_dev.c:139-150 and xhci_xferio.c:950-959,1108-1114). Activate these together at A5. hcdIsoAdmit checks count, lengths and start. Wide publication checks real occupied slots including padding and available event allowances before any ring write. A legal wide group exceeding current space returns XHCI_XFER_BUSY. HcdIoMapped holds it in pipe order with RingWait and retries after reclamation and ERDP credit return. XHCI_XFER_ISO_TOO_LARGE is defensive for wide requests. Keep synchronous over-count refusal before ownership or callback.

### 14.4 Staging shares

The old 0x20000 cap would hold two complete 48 KiB packets if such a pipe could open. The present one-page endpoint cap prevents that (xhci_pipe.c:793-798). Keep that byte cap for payloads through 4,096. For larger payloads, target the full-page 48 KiB unstaged guaranteed depth of 38 intervals across the eight HCD_ISO_PIPE_XFERS records. The per-record cap is ceil(38 / 8) times the actual endpoint payload, or five full packets. Allocate a share of payload times the smaller of that five-packet target and the ring's request limit. For narrow pipes keep XhciStageIsoShare and the existing whole-pipe sizing (xhci_stage.c:88 and xhci_staging.c:1379-1394). The share capacity does not replace the existing advertised packet count. Round the whole pipe allocation to a page, after checking multiplication and rounding. At 48 KiB the wide cap is 240 KiB per record and 1,920 KiB per pipe. At 64 KiB it is 320 KiB per record and 2,560 KiB per pipe. With all eight records available this permits up to 40 intervals on the staged full page at Interval 0, subject to actual occupancy. Staged IsoMaxPackets is five for those payloads on either ring when all five fit. The core's IsoTrbs scratch is separate. A share larger than one 64 KiB window remains contiguous, with each packet cut at window boundaries.

For wide requests pack packet data in the share by prefix sum of the requested Lengths. Keep original offsets for clients and for copy-back. The old StageIsoBase span includes gaps and the tail of the buffer, so its size is not bounded by PacketCount times Max ESIT Payload. For OUT copy each packet from the caller's Offset to the packed offset. For IN copy back only successful or short packets' Actual at the original Offset, respecting the DMA visibility and cancellation rules. Use requested lengths to advance the share offset even for failed, zero or short packets. Unused gaps and trailing bytes stay untouched.

The existing Windows boot ledger (rdcu_hcd_dma.c and rdcu_ledger.h) charges page-rounded live and kept allocations through RdcuSvcDmaAlloc at XHCI_STAGE_LEDGER_CAP, 64 MiB. Keep that cap and charge once, including across allocation failures, teardown and retained DMA. At 512 KiB the five-packet target is 2.5 MiB per record and eight records charge 20 MiB per pipe before its other resources. All three example ring capacities can admit five staged intervals at this size. The independent 2 MiB transfer span still bounds a request to at most four full 512 KiB packets, with the existing page-offset rule possibly reducing that further. Never charge or allocate based on the raw 24-bit field maximum. DOS's DMA arena is host-owned (rdcuos.c, at most 2,048 pages) and its service can also refuse. Keep open failure on unavailable shares, with the prior allocations and event credits returned. The default unstaged path needs none of this share memory.

### 14.5 Completion

ETE changes the Isoch head's scheduling field. Transfer Event format and residual accounting stay the same (section 6.4.2.1, Table 6-38). Compute Actual from the owned data TRBs' Transfer Lengths and the event residual, independent of TBC and TD Size.

Section 4.10.1.1.2's short-packet rules and section 6.4.2.1, Table 6-38, distinguish the event naming the TRB that ended short from the event at the IOC tail. The xHC skips the remaining data and generates the IOC tail event with the original condition, normally repeating the residual. The initial event's Transfer Length is the residual of the named TRB. Actual is the sum of data lengths from the TD head through that TRB minus this residual, equivalently TD length minus the residual and all lengths after that TRB. The residual must fit the named TRB before recording a first measurement. For example, in a 4,096 + 4,096 + 512 chain with a middle event carrying residual 128, Actual is 8,064 bytes, even though a tail event can repeat 128.

Resolve ownership, padding and packet index before interpreting the residual. Classify an answered packet before first-event residual validation. The current sum and ResidualRejects update precede the answered-packet branch (xhci_xfer.c:4391-4402,4423-4455). A repeated IOC tail can retire its owned group once and changes neither status, bytes nor ResidualRejects, even with a residual of 700 on a 512-byte tail. For a fresh residual-bearing completion, require the residual to fit the named data TRB. In other cases use the completion code's own rules. Preserve existing final-tail recovery with its ownership proof and preserve trustworthy answered results during normal finalisation.

Measure a fresh Short Packet at the final data TRB normally, including on narrow page-crossing IN. The pointer and residual cannot distinguish a genuine final-TRB short from a duplicate whose first event was lost (xhci_xfer.c:4378-4389). Rejecting an unanswered tail on that shape alone would discard valid bytes. Use the loss latch to decide whether results from the drain are trustworthy.

xHCI 1.2c section 4.11.3.1 specifies the original ISP event and the subsequent IOC event. Section 4.9.4 and Figure 4-12 reserve the last entry for Event Ring Full and require the xHC to post it before resuming processing that ring. Table 6-90 code 21 and section 6.4.2.6 (Tables 6-51 and 6-52) identify the Host Controller Event. For TD-related Event Lost, section 4.10.1 and Table 6-90 code 32 require the endpoint to halt, so its TD cannot continue normally to the IOC tail. Internal Event Lost conditions are implementation-specific (Table 6-90 code 32). The ordering guarantee used here covers the Event Ring Full stop and the halted TD, with no assumption that an internal Event Lost report precedes unrelated surviving events. This fence is for the core's one event ring (xhci_mem.c:123-127, xhci_init.c:1544-1548).

Latch Event Ring Full or Event Lost on a Host Controller Event, or Event Lost on a Transfer Event, before TD dispatch or pointer attribution. The existing handlers escalate controller events and classify Transfer Event Lost as fatal (xhci_evt.c:212-235, xhci_xfer.c:231-236). Hold the drain's results through its final ERDP write and loss decision before allowing staged copy-out or callbacks (drain and ERDP sites in xhci_evt.c:854-965). If the drain exhausts its bound with more events pending, hold the results across the continuation. While loss is latched, freeze publication and credit reuse and suppress any surviving tail's result. Invalidate pending results from the affected drain, including queued staged copy-out and callbacks. Fail affected outstanding requests once as controller failures with zero Actual for invalidated packets. Keep DMA and credits owned until the existing stop/reset and drain or retention path makes release safe. Clear the latch and resume with a clean event ring and ledger.

Keep Missed Service as a zero-byte failed interval and apply the skipped TD attribution in section 4.10.3.2. A later event can mark intervening unanswered intervals NOT_ACCESSED. Ring Underrun (OUT) and Ring Overrun (IN) are pipe-level dry events even with a nonzero pointer, and xhci_devev.c handles them before per-TD completion. Preserve settlement, flow reset and doorbell behavior (sections 4.10.3.1, 4.11.2.3 and 4.11.3.1). Stopped, Stopped - Length Invalid and Stopped - Short Packet go through the stop/cancel path before packet completion (xhci_devev.c:756-767). Its ISO path does not latch packet bytes (xhci_xfer.c:1703-1709). Keep this behavior, including for the special Stopped - Short Packet accumulator in section 4.11.3.1 and Table 6-38. An interrupted packet reports no partial bytes.

### 14.6 The contract and its consumers

Advance RDCU_CONTRACT_MINOR from 43 to 44 at A5, with the endpoint, sizing, submission and publication changes in the same revision (section 9). Record that RDCU_ISO_INFO.MaxPacketBytes from PipeIsoInfo is the actual Max ESIT Payload of an admitted SS or SSP xHCI endpoint, up to 524,288 bytes, and that MaxPackets is the worst-case ring/share count for wide pipes and the existing packet count for narrow pipes. For other speeds retain the largest-packet definition based on wMaxPacketSize and its transactions. Remove the RDCU_PAGE_SIZE clamp in xhci_adapt.c:2218-2221 and update rdcuhost.h:518-522. The representation, caller's Length and the other three cores' limits stay as they are.

The narrow count is a compatibility invariant. Applying the wide formula at a 4,096-byte maximum would change the pool from 62 to 30 and a 112-slot page from 112 to 55. The narrow branch preserves requests already accepted at 62 and 112. DOS checks the client count at open (rdc-usb-dos src/adapt/rdcuclad.c:1247-1257). Function-driver audio passes the planned count to pipe open and supports 32 in the high-speed plan (src/class/audio/rdcuaues.c:821-825,907,955 and tests/host/rdcuautd.c:105-108). High-speed video asks for 32 (src/class/video/rdcuvdco.c:91,1255-1260). WDM submits the isochronous URB with its full NumberOfPackets (rdc-usb-windows src/wdm/rdcu_hcd_io.c:609-623,1325-1329,1601), so counts 31 through 62 that already fit the pool keep working.

Document the staged IN map rule at RDCU_XFER and RdcuSvcXbufMap in rdcuhost.h. During wide staged xHCI isochronous IN, the core writes successful Actual ranges through the host's writable CPU view before completion. That view must remain authoritative through completion and teardown. The host must prevent DMA unmap, flush or copy-back from overwriting those ranges or modifying gaps, failed packets or the buffer tail. The staged core DMA targets only the private share. Keep the existing device-address fields valid for submit. The existing RdcuXhciStageSnapshot reports the effective mode in work context before I/O starts, and RdcuXhciStageConfigure refuses mode changes while staging is active (xhci_stagecontract.c:27-66). Windows can latch that mode for the controller's I/O lifetime, refreshing on restart. No new per-transfer field is needed.

A host pinned at contract 0.43 continues to use its pinned core and its eight-entry settings table (version 3). Each consumer takes the 0.44 core only with its pin move, rebuilding the host and core together and moving the settings producers to version 4 in the same consumer change.

RdcuCtlStart dispatches to the selected core (src/common/rdcufront.c:100-104). UsbCtlStart, shared by UHCI, OHCI and EHCI, rejects a count below RDCU_SET_COUNT with USB_ERR_PARAM (src/common/rdcuctl.c:163-172), translated to RDCU_E_PARAM by those cores. The xHCI adapter has the same count and index checks and returns RDCU_E_PARAM directly (src/xhci/xhci_adapt.c:1708-1720). These branches give a parameter error without a settings mismatch log and do not check SettingsVersion. An eight-entry table therefore blocks every controller class when RDCU_SET_COUNT becomes 9.

At A5 use one shared start settings check for all four cores. For a readable start header, require Start.Version to match the core's contract 0.44 and SettingsVersion to be at least 4. Require at least nine entries with their IDs in index order, checking the count before reading the entries. Refuse a contract or table mismatch with RDCU_E_PARAM before controller start work. Emit a diagnostic through the existing host log service that gives the supplied and required contract version, settings version and entry count for a version or count mismatch. Keep the indexed table rule in rdcuhost.h:663-668. RDCU_SET_ABSENT describes an entry the host supplied for an unset value. Treating a missing slot as ABSENT would hide a stale producer and allow a mixed pin to start.

| Consumer read | Effect of the amendment |
|---|---|
| Windows src/wdm/ehci/usbdi.c, 62, 527, 1106, 1284-1288 | Stores both figures in ULONG. Uses MaxPackets to batch and MaxPacketBytes to validate the distance between offsets. Its EHCI values stay the same. |
| Windows src/wdm/rdcu_hcd_urb.c and rdcu_hcd_io.c | The URB parser checks the table, offsets and 128-packet dispatch limit. Length and results are ULONG, with pipe-specific bounds enforced by the core. Current staged IN can copy into the MDL view (xhci_staging.c:193-207,925-942 and rdcu_hcd_stage.c:346-395) and then flush a retained HAL mapping (rdcu_hcd_dma.c:774-785,1235-1247 and rdcu_hcd_io.c:984-994,1667-1685). A HAL with a separate IN backing buffer could overwrite the staged bytes. The explicit bounce path already supplies a writable bounce VA and copies Actual at packet offsets (rdcu_hcd_stage.c:365-371 and rdcu_hcd_io.c:925-942,999-1017). |
| Windows src/wdm/rdcu_hcd_door.c:1030-1056 and src/wdm/rdcu_perf.h:138-145,179-186 | The live report passes MaxEsitPayload. The helper rounds to USB packets and then clamps at 48, so qualifying SSP intervals of 49 through 512 USB packets are undercounted. |
| Windows src/wdm/pages/rdcupg.c:301-319 | The descriptor summary passes ESIT zero. Its fields support the existing estimate and do not convey the live SSP ESIT. |
| Windows src/wdm/rdcu_hcd_door.c, 1030-1056 | RdcuPerfAddPipe reports periodic bandwidth from pipe->Ep.MaxEsitPayload and Interval. Its value already comes from the endpoint. |
| Windows src/vxd/msbv/adapt/rdcuclad.c and DOS src/adapt/rdcuclad.c | Use the client's MaxPackets to allocate records, compare it with the core's MaxPackets at open, and limit transfers to it. Neither consumes MaxPacketBytes. A client asking for more packets than the actual pipe supports already gets the existing limit failure, including on the pool fallback. |
| rdc-usb-function-drivers, src/include/rdcuclle.h, src/adapt/rdcuclau.c and rdcuclaw.c, src/class/audio/rdcuaues.c and src/class/video/rdcuvdco.c | This is the available successor checkout to rdc-usb-class-drivers. Audio and video choose the packet count they ask the lower edge to support. The Windows audio URB adapter bounds and sizes the URB count from that request and the direct adapters apply the check above. No MaxPacketBytes consumer was found here or in the external-drivers C sources. A class request with a fixed count larger than the pipe can hold still needs a compatible request shape. |

| Repository | File | Requested change | Reason |
|---|---|---|---|
| rdc-usb-windows | src/wdm/rdcu_hcd_io.c, rdcu_hcd_dma.c, rdcu_hcd_stage.c and tests/host/test_hcdmap.c, test_isofill.c | For nonempty wide staged xHCI isochronous IN, use the controller's effective staging mode to queue explicit bounce before HcdDmaUxQueue, even when the URB would fit the map registers. Fill Pages from that bounce, keep Mapped clear and MapBase null, and return the bounce VA from XbufMap. Retain it through completion and copy only successful Actual ranges to the MDL. Bounce allocation failure follows the existing resource failure path. Keep unstaged mapped IN's normal flush and the existing callbacks and cancellation handshake. | A HAL IN flush cannot replace bytes the core staged. The core supplies the mode and map contract, while WDM owns the DMA mapping and chooses the bounce. |
| rdc-usb-windows | src/wdm/rdcu_perf.h, rdcu_hcd_door.c, pages/rdcupg.c and tests/host/test_perf.c | Count up to 512 USB packets for the live admitted SSP isochronous ESIT, using checked ceiling division by MaxPacketSize. Accumulate the contribution without overflow before the existing display cap. Pass the SSP qualifier from the live endpoint when needed, since the display speed can group SS and SSP. Keep HS and SS calculations, zero-ESIT descriptor fallback and final display capping. Add 49,152-, 49,153-, 65,536-, 65,537- and 524,288-byte cases at MPS 1,024 (48, 49, 64, 65 and 512 USB packets) at a long enough interval, checking the sum before capping and the distinct reported contribution. | The 48-packet ceiling undercounts live SSP reservation. |
| rdc-usb-windows | src/wdm/core.commit and scripts/build-wdm.ps1 | Move the WDM pin to 0.44. Add src/common/rdcustart.h to $frontRels and the pinned paths. | The build stages src/xhci, src/include and a fixed list from src/common. xhci_adapt.c includes rdcustart.h. |
| rdc-usb-windows | src/wdm/rdcu_hcd_ctl.c, hcdStartContract | Populate RDCU_START entry 8 (RDCU_SET_XHCI_EXTENDED_TBC) as RDCU_SET_FOUND with the value read from RdcUsbXhciExtendedTbc when found. Supply RDCU_SET_ABSENT with value 0 when unset and preserve invalid state. Push SettingCount 9 and SettingsVersion 4. | The core reads start->Settings[8]. The host's HcdCtlStartSettings alone does not convey the opt-in. |
| rdc-usb-windows | src/wdm/ehci/rdcu_ehci_pnp.c, rdcu_ehci_os.c, rdcu_ehci_pure.h and rdcu_ehci_pure.c | Raise RDCU_EHCI_SET_COUNT from 8 to 9 and extend StartRow and StartDefault. Supply the unused entry 8 as RDCU_SET_ABSENT with value 0 and push table version 4. | OS_ASSERT requires RDCU_EHCI_SET_COUNT to equal RDCU_SET_COUNT. |
| rdc-usb-windows | VxD src/vxd/msbv/rdcumsbh.c:1083-1098 and rdcumsbo.c:882,948-949 | At the 0.44 pin move, add explicit slot 8 to def[] and supply RDCU_SET_XHCI_EXTENDED_TBC under RdcUsbXhciExtendedTbc, with RDCU_SET_ABSENT and value 0 when unset, SettingCount 9 and SettingsVersion 4. | The shared VxD fill supplies the settings for the controller starts. |
| rdc-usb-dos | core.commit and DOS build lists | Move the core pin to 0.44 and include src/common/rdcustart.h in the pinned build inputs. The core inventory scripts/dos-core-units.txt already lists it. | All four cores use the shared start check. |
| rdc-usb-dos | src/dos/rdcusvc.c and rdcuhcc.c | Add explicit slot 8 to def[] and have rdcu_svc_settings supply RDCU_SET_XHCI_EXTENDED_TBC under RdcUsbXhciExtendedTbc, with RDCU_SET_ABSENT and value 0 when unset. Rebuild rdcuhcc.c, which already uses the contract count and table version constants, to push count 9 and version 4. | The direct start and handover paths use the same settings fill. |
| rdc-usb-dos | src/dos/rdcuapid.c, src/include/rdcuho.h and rdcuho.inc, and src/vxd/rdcuvxd.c | Move the handover layout version and capacity together in producer and receiver, carry all nine entries with table version 4, and preserve the handover's state encoding. Update the VxD table-version validation and its exact contract-version check for 0.44. | The eight-row handover makes rdho_setting_state return UNKNOWN for ID 8, so the core refuses every Windows 3.x start made through the old layout. |
| rdc-usb-windows and rdc-usb-dos | Windows src/vxd/msbv/adapt/rdcuclad.c and DOS src/adapt/rdcuclad.c | At the pin move, exercise fixed-count open at the unchanged narrow limit and one above on pool and page rings, then the new limits on wide pipes. Record any class request requiring a separate batching change in its repository. | The lower edges check MaxPackets at open (Windows 1133-1140, DOS 1247-1257). |

### 14.7 Host fixtures and provenance

Use the existing fixtures and their suites in scripts/test-usb.ps1 and tests/xhci98. For each altered copy, change one rule in a scratch copy of the source, compile and run the same fixture and record the failing checks as in docs/testing/contract-isochronous.md and xhci-isopub.md. The unaltered suites must pass first. Preserve the existing one- and two-fragment fixtures. Exercise the C89 builds with MSVC 6.0 and Open Watcom 2 as well as the 32-bit host suite where available.

| Area and fixtures | New checks | Altered copies to catch |
|---|---|---|
| tests/xhci98/test_pipe.c, current SS and SSP rows around 2040-2157 | SS 48 KiB with LEC clear and set, SS 4,097 and implicit 8 KiB, SSP 49,152 without LEC and 49,153 with LEC. Use fake HCCPARAMS2 with LEC and ETC independently set and clear, including absent HCCPARAMS2. With ETC and explicit opt-in, admit a fifth and an eighth burst when the ring fits. With ETC and the default or an explicit 0, refuse the fifth burst. Check 65,537 and 524,288 and their context fields, and reject 524,289 at MPS 1,024 and MaxBurstSize 15 as a thirty-third burst. Without ETC refuse a fifth burst, including 65,537 at MPS 1,024 and MaxBurstSize 15. Refuse SSP 49,153 without LEC, 2^24 and all bits set. Exercise active SSP zero payload on both parse routes, valid zero bandwidth, and pre-1.0 cap and one-burst limit. Check Lo/Hi and Mult at 65,535 and 65,536 with LEC and refusal at 65,536 without. Verify programmed Average TRB Length 3,072 in both staging modes. | Restore the page cap for 1.0+, round before the raw bound, accept active zero ESIT, ignore LEC, truncate Hi, retain the four-burst gate with effective ETE or bypass it with ETE clear, allow ETC without LEC, or widen the pre-1.0 cap. |
| Controller init, Configure Endpoint and tests/xhci98/test_iso.c and test_td.c | Check default, absent, invalid, 0 and 1 settings with and without ETC. Check that the default leaves narrow TRBs in legacy form. Check ETE before publication, consistency across reset and resume, Configure Endpoint failure unwind and unchanged context reserved bits. On an ETE controller exercise narrow and wide pipes together, TBC values 0, 3, 4 and 31, full and partial last bursts, a single-TRB TD with nonzero TBC, and a multi-TRB TD with nonzero ordinary TD Size on a middle Normal TRB and zero on the tail. Check ETC with and without ETC_TSC while TSC_EN stays clear. Check residual attribution on a wide TD in both completion routes. | Set ETE without ETC, lose it on restart, use legacy bits or truncate the extended count, clear TBC on a single-TRB tail, or write TBC or reserved bits on Normal continuations. |
| Wide ring and staging admission | Submit at and one byte above the 62- and 112-slot unstaged limits with maximally split Pages. Test a grant just below and at 257 slots for 512 KiB, page promotion at longer intervals, pool fallback, the 129/9 TRB bounds at arbitrary offsets and wraps, temporary busy, and no credit leak. Check the 20 MiB rounded share and cumulative ledger refusal and rollback. Cover MaxTransfer independently. | Admit a ring that cannot guarantee one TD, keep the two-TRB staging bound, omit wrap padding, or bypass the ledger or the request span check. |
| tests/host/test_xhci_iso.c and test_xhci_isopub.c, plus real submit-to-publication integration | Use real normalization, SG bypass, builder and publication for both Pages and DevAddr, beyond the stub coverage in scripts/test-usb.ps1:245-254. Include unaligned 48 and 64 KiB across discontiguous pages, 4,097/4,098 at worst offset, merging adjacent pages, more than 32 pages per request, insufficient source extent, high address, held-record reuse, mixed empty and wide packets, and an all-empty packet list with a nonempty sparse span. Check independent MaxTransfer and PageOffset/SgMax refusal. | Keep any replaced gate, require SG for an empty packet, lose a fragment, merge across a window, or drop the extent or end-address check. |
| tests/xhci98/test_iso.c and test_td.c | Inline and overflow runs, malformed indices/counts, checked sum, zero-byte TD on an active endpoint, Frame ID/SIA, burst fields up to 3/15, saturated TD Size and the non-saturated cumulative example in section 14.2 with a partial final USB packet. Check one Isoch TRB for an aligned contiguous 65,536 bytes and two TRBs if unaligned, legacy 64 KiB split, KiB form under the retained cap and ISP/CH/IOC/BEI. | Read beyond the table, omit validation or split, round the cumulative packet count upward, or move IOC/BEI from the tail. |
| test_pipe, test_iso, test_xhci_iso and test_xhci_isopub | At 256 entries open three narrow pool pipes and check 213 charged against 192. Also open a 112-slot narrow page and two narrow pools and check 263 charged. At 1,024 check the duplex audio and feedback and webcam plus microphone sets, including the full wide page plus two pools case. Check wide refusal on exhausted credits, concurrent opens, forced/quirk and replacement cases, and no reuse before ERDP. Check the ERST size and 16 KiB arena grant, invalid extent and allocation failure fallback to 256, and unwind and retention. Drive direct ring allocation fit, host retry or unavailable extent, invalid returned extent, fallback and failure after ring allocation. Check rollback of the full host backing bytes and of event credits. On 62/112/510-slot rings submit exactly the guaranteed number of full 64 KiB packets and one above (unstaged 2/5/29, staged 5/5/5), at a wrap index. Check actual staging occupancy and ring space separately. | Undercharge a pool or quirk, lend still-live replacement credits, return credits before ERDP, omit ring boundary or pad allowance, leak host backing or credits, or confuse share fit with ring fit. |
| tests/host/test_xhci_isobudget.c and test_xhci_isoerdp.c | Model a controller stop that clears the event-credit ledger before freeing a published wide pipe. Drive a clean ERDP verdict for its late return. Direct returns, allocation rollbacks and fenced returns saturate at zero if the charge no longer exists. | Restore the unguarded pending-credit subtractions and check both ledger totals after the verdict. |
| tests/xhci98/test_iso.c and tests/host/test_xhci_isopub.c | Leading and interior padding with a short, skipped service and the final tail. Stop and error pointers into padding. Cancel a group with a surviving neighbor whose restart is at leading padding across a cycle change. Verify physical No Op coverage, restart index/DCS, dry settlement, reclamation and exactly one retirement. Busy retry preserves prior slots, Link, enqueue and cycle. | Count a No Op as a packet, publish from the first packet, set Link CH, restart after padding, or mutate the ring on busy. |
| tests/xhci98/test_stage.c and tests/host/test_xhci_stageopen.c and test_xhci_stagecopy.c | Wide share formula, narrow cap, eight records, rounded bytes, ledger limits and rollback, all-empty, holes and trailing bytes, short IN copy-back and failed/cancelled IN. | Retain two-packet cap, use unrounded charge, copy using StageIsoBase span, stride by Actual, copy a failed packet, leak a charge. |
| tests/xhci98/test_iso.c and tests/host/test_xhci_iso.c | Middle short followed by a duplicate residual of 700 on a 512-byte tail: preserve status, bytes and ResidualRejects and retire once. Check a bad fresh residual, a single-TRB short, a genuine short on the last TRB of a wide TD, and a narrow page-crossing IN short at its tail (700 + 324 bytes, residual 100, Actual 924). Drop the earlier event, then inject each of Host Controller Event Ring Full, Host Controller Event Lost and Transfer Event Lost before a surviving tail. Also queue a result earlier in the same drain and verify it is held and discarded when loss is read, including across a bounded drain continuation. Assert zero untrusted Actual, no staged copy and recovery once. Keep skipped service, dry settlement and stop without partial Actual. | Validate the duplicate as a fresh event, reject a genuine tail short, release results before the drain verdict, trust the tail after loss, complete on a dry pointer, or recycle credits after loss. |
| Settings pin move in tests/host/test_uhci_ct.c and tests/host/test_xhci_adapt.c with tests/host/fakehost.c | Through RdcuCtlStart, submit an otherwise valid 0.44 start with nine indexed entries, table version 4 and entry 8 ABSENT. Expect RDCU_OK, with ETE off on xHCI. Repeat from a stopped controller with an actual eight-entry table and expect RDCU_E_PARAM before controller start work, with a log giving the supplied count of 8 and required count of 9. Independently test a nine-entry table claiming version 3 and a start claiming contract 0.43. Expect RDCU_E_PARAM and a diagnostic identifying each version mismatch. Run these fixtures before the consumer pin moves. | Accept a short table, synthesize its missing slot, ignore either version mismatch, or omit the refusal diagnostic. |
| tests/host/test_xhci_adapt.c and Windows tests/host/test_hcdmap.c, test_isofill.c and test_perf.c with the consumer pin move | Read 48, 64 and 512 KiB through PipeIsoInfo and check A5 allocation, enforcement and reporting together. Test formerly accepted aligned narrow requests with one TRB per packet at 62 on a pool and 112 on a 112-slot page, using the same allocation and publication and checking over-count, real TRB overflow and temporary busy as before. Exercise 32-packet DOS/VxD open and WDM URBs at 31, 32 and 62. Test a wide staged IN that would fit the HAL map, using a fake IN copy-back backend to assert that the new route acquires no HAL map and never flushes it. Test wide staged explicit bounce IN and unstaged mapped IN with gaps and a short, preserving gap and tail sentinels. Check the live and fallback bandwidth calculations in section 14.6. | Keep the page clamp, bypass count checks, keep the old staged HAL map and flush after staged copy, copy gaps or narrow Actual, or clamp admitted SSP at 48 or 64 USB packets. |

Task 4.15 requires the host fixtures. Task 4.15-R records the separate real-controller reading required to lift the ETE default-off gate. Record 0047's Windows 98 SE xHCI usb-audio reading exercised the narrow path, and docs/testing/xhci-isopub.md is a host fixture. The bare-metal contract harness's controller runs in tests/harness cover the other three cores, and docs/testing/untested-release-1.md lists the release-pin xHCI iso reading as open. The Windows qemu-models-xhci.md SSP model changes port speed reporting, with a SuperSpeed storage device. No wide isochronous endpoint model was found in these records. Stock usb-audio cannot show the required descriptor. usb-host would need a qualifying physical device and verified passthrough of its wide endpoint and isochronous data. A future Windows and DOS leg needs either such a device or a model that exposes SS/SSP companions and moves wide IN and OUT data, with controlled shorts and missed intervals. Read both modes, wrap and the 48 KiB and LEC boundaries. The current xHCI emulator does not expose ETC. For 4.15-R use a real controller that advertises LEC and ETC. Read ETE before Run/Stop and after reset or restore, and transfer a payload requiring at least five bursts with the setting enabled. Exercise the Isoch head and chained Normal TRBs, verify the configured Max ESIT Payload and completion residuals, and compare with the refusal at the default setting. An emulator can exercise the fixtures ahead of that reading. The actual timing and controller bandwidth effects are to check.

The code steps enter every changed arrived region in scripts/arrival/permitted-adapt.json under record 0063, with its reason, and refresh the destination SHA-256 and Git blob ID. The expected arrived files include xhci_caps.c, xhci_init.c, xhci_ctx.c, xhci_pipe.c and .h, xhci_xfer.c and .h, xhci_ring.c (and its declarations in xhci.h), xhci_stage.c and .h, xhci_usbport.h if clarifying the core-only use in its comment, and the affected tests/xhci98 suites. The orchestration and record changes reach xhci_evt.c, xhci_adapt_off.c, xhci_xferio.c and .h, xhci_staging.c and .h, xhci_cfgctl.c, xhci_rec.h, xhci_core.h, xhci_adapt.c and its internal declarations as needed. Check each against the arrival list and cover its arrived regions. The adapter written here and rdcuhost.h follow their own provenance. Run scripts/refresh-arrival-sha.ps1 -Check with the code steps.

## 15. A pipe's reserved queue (task 4.11)

Contract 0.45 adds `RDCU_SET_ISO_QUEUE_MS` as entry 9 of settings table
version 5. Hosts store it as `RdcUsbIsoQueueMs`. It requests a queued duration
in milliseconds across each isochronous pipe's transfers. xHCI uses it
as a sizing target and reports the actual grant, which can be smaller
or larger. OHCI applies the sizing rule below.
The default, 0, requests no change to any core's ring.

OHCI grants 63 packets by default. For a nonzero request it rounds
`QueueMs * 8 / IntervalUframes` up, adds eight packets of headroom and
clamps the result to 63 through 512. It allocates one ITD per granted
packet and one dummy. The sizing follows USBWIN 1.3's per-stream packet
count as a design reference. USBWIN 1.3 has yet to ship and provides no
field evidence for this rule.

`MaxPackets` reports the grant per pipe. It remains the largest single
transfer and the least packet capacity across the pipe's transfers, with
admission still subject to the existing placement window. UHCI and EHCI
use their controller figures. EHCI does not consume this setting and
keeps its 128-descriptor limit. Section 15.1.1 describes the xHCI clamp.

If an OHCI pipe's requested ring cannot be allocated, the open returns
the existing out-of-memory error, frees partial allocations and leaves
the periodic schedule uncharged. The host tests cover the default and
opt-in capacities, the clamp, different pipe intervals, allocation
failure and reclamation, and packet completion past index 255.

The Windows and DOS host pins need the tenth settings entry and the new
contract version when they move to this step.

### 15.1 xHCI request engine and reserved queues

For xHCI, the per-pipe grant is the bound for one request and for the
aggregate of up to 24 live requests. Use the decoded endpoint interval
in microframes, round up, add eight and cap at 512 (1,024 at an interval of
one microframe, section 15.7). The pool and legacy
pages retain their own grants at setting 0: eight records, a 62-packet
pool and up to 128 packets per page request. The narrow page on the
contract event-ring path grants 112 packets before other charges. A
native 1,024-entry event ring can grant a 254-slot narrow page, with the
128-packet request limit.

Section 15.7 replaces what this section says of the builder workspace, the
64-byte packet slot, the ring-pad extent and their sizes.

The request engine accepts up to 512 packets with caller-supplied TD
length storage. The inline 62-entry layout and the controller's existing
inline scratch retain their sizes. The engine tests exercise 512
single-TRB packets, two-TRB packets at the 328-packet full-speed target,
and sequences of 20 and 24 groups.

A 1,024-TRB segment leaves at most 1,022 usable entries after the Link
and spare. Two TRBs per packet can therefore exceed the limit at 512
packets. A one-TRB-per-packet path with a DMA slot contained within a
64 KiB window can guarantee the full grant with P + 2 TRBs, including
the Link with Toggle Cycle and the spare (xHCI section 4.9, Table 6-1).
When the path can produce two TRBs per packet and uses wrap padding,
the sizing needs 2P + 3 TRBs. Clamp the grant before reserving a deep ring (section 15.1.1).

A deep open reserves the ring capacity plus 25 entries against the
actual event ring in the shared isochronous ledger, leaving the
64-entry global reserve. A 256-entry event ring cannot grant deep mode.
Credits for a published ring remain charged until the existing loss
and ERDP fence. A shared arena holds P packet slots. Each record owns a
chain through completion and status writeback, including cancellations
out of submit order. The first deep open allocates the controller's
builder workspace. The builder and workspace reference count use the same
controller lock. The last proven release frees the workspace. An unproven
controller stop keeps the arena and workspace with the ring, even when
bus-master fencing allows the client transfers to complete.

Before a stopped deep endpoint drops cancelled records or reuses its
transfer ring, work waits for a clean event drain that publishes ERDP
after the stop. A lost or unconfirmed drain leaves the pipe paused for
recovery. A detached pipe whose producer is gone queues its ring and arena
for release at that same fence. Reset of the event ring after HCRST
also ends the old event lifetime. Alternate switches reserve the new
pipe against the combined ledger while the old pipe can still be
restored. The old pipe's setting-zero charge is lent only as setting
zero lends it, when a legacy page is sized (section 15.1.1).

Direct I/O walks the caller's DMA pages or contiguous address without
the fixed scatter/gather table. A payload of up to a page can require
two TRBs. The 320 ms full-speed grant is 328 packets, 659 physical
TRBs, and 682 event credits. A one-byte payload needs one TRB per
packet. Wide endpoints, global staging and the duplicate-success
quirk use the legacy path (section 15.1.1). Packet DMA staging remains a later step.

The contract adapter latches settings entry 9 at start and reports the
grant through PipeIsoInfo and submit validation. DOS contract hosts can
supply the setting with staging off. Windows hosts leave it at 0. The
WDM bus driver constructs a settings array with entry 9 absent. Its
HcdSvcEventRing chooses the event segment independently and keeps its
own ERDP handling. WDM shares the adapter's HcdPipeHostBytes and
HcdPipeHostInit. It retains the setting-0 path and needs no host change
for this feature.

With RdcUsbIsoQueueMs enabled the adapter asks for a separate
4,096-entry event segment, including on xHCI 0.96. That is the largest
count one ERST entry can give (xHCI 0.96, section 6.5). HCSPARAMS2's ERST
Max bounds the number of segments, which stays one, so no controller
reports a limit that forbids it. The segment uses 64 KiB on a 64 KiB line
and leaves 4,032 event credits after the 64-entry reserve. On xHCI 1.0
that is 3,072 credits more than setting zero has. Two full-speed 1 ms
pipes requesting 320 ms reserve 682 credits each and get 328 packets each
(section 15.1.1). If that block is missing, not on a 64 KiB line or at
address zero, the adapter asks for a 2,048-entry segment of 32 KiB, notes
iso.segment and keeps the setting. Legacy narrow and wide pipes charge the same ledger,
including during alternate changes.
Deferred service and the stale-event walk can cover the full segment.

If the smaller allocation fails too or its returned extent is
unusable, log the fallback and start as setting zero does, with its event
segment (section 14.3) and its grants. The ISOCH_SUCCESS quirk excludes
deep mode because duplicate success events invalidate its event budget.

A deep pipe uses only its private transfer ring. It still holds the pool
entry its setting-zero open would, which counts in the pool reservations
credited to a configuration switch (section 15.1.1). Replay reinitializes
its private segment.
The indexed record keeps a cursor while a request owns its chain.
Taking or returning the chain resets the cursor. A sequential pass
reads each link once.

The adapter also needs per-pipe transfer DMA and CPU memory for the
records, the arena and the shared builder workspace. Each DMA segment needs 4 KiB alignment and must fit
within one 64 KiB window. The underlying ring-pad quirk can double the
requested transfer extent before page rounding.

The following allocation sizes exclude allocator overhead, caller
packet lists, request nodes and the pre-carved pool index. x86 applies
to DOS and Windows 9x/NT x86. The second column for each depth gives
Windows NT amd64 sizes.

| Bytes | 328/24 x86 | 328/24 amd64 | 512/24 x86 | 512/24 amd64 |
|---|---:|---:|---:|---:|
| Packet slots, including USBD status and links | 20,992 | 20,992 | 32,768 | 32,768 |
| Arena header and indexed records | 2,024 | 2,120 | 2,024 | 2,120 |
| Pipe and host prefixes with 24 records and host fields | 35,732 | 39,904 | 35,732 | 39,904 |
| Additional host packet arrays | 0 | 0 | 0 | 0 |
| Total ordinary memory per pipe | 58,748 | 63,016 | 70,524 | 74,792 |
| Transfer-ring DMA, without ring padding | 12,288 | 12,288 | 12,288 | 12,288 |

The accepted fixed record growth also applies at setting zero. The
device layer allocates one USB_PIPE per pipe. The xHCI adapter allocates
one XHCI_CORE per controller. The sizes below are compiler measurements
with the WDM x86 and amd64 layouts used for the shared sources.

| Record | x86 baseline bytes | x86 current bytes | x86 increase | amd64 baseline bytes | amd64 current bytes | amd64 increase |
|---|---:|---:|---:|---:|---:|---:|
| USB_PIPE | 120 | 124 | 4 | 200 | 208 | 8 |
| XHCI_CORE | 441,528 | 441,556 | 28 | 457,856 | 457,896 | 40 |
| OHCI controller | 3,328 | 3,328 | 0 | 4,480 | 4,480 | 0 |

USB_PIPE carries the per-pipe grant. XHCI_CORE carries the setting, drain
and retire state, and shared workspace reference. OHCI stores its
setting in the old fatal latch's slot, including its padding. The
private allocation for the default OHCI ITD ring keeps the baseline
size.

An arena slot is 64 bytes, including 56 for the engine packet and
4 for the exact USBD status. Each indexed record is 84 bytes on x86
and 88 on amd64. Each core transfer record is 1,448 or 1,608 bytes
respectively, with another 8 or 16 bytes of host transfer fields.
The workspace costs 18,400 bytes once per controller, in ordinary
memory, and the opt-in event segment costs 65,536 DMA bytes once, or
32,768 where only the smaller one was to be had.
The two-TRB 328-packet configuration uses 24 KiB of transfer DMA
with the ring-pad quirk. The one-TRB 512-packet configuration uses
20 KiB with that quirk. The largest split-packet grant is 510, using 1,023 physical TRBs and
1,046 event entries.

For Windows the ordinary memory figures are nonpaged allocations.
For DOS the DMA pool supplies three pages per pipe for either example
without the quirk, plus sixteen pages per controller for the opt-in
event segment. The opt-in estimate from RdcuCtlDmaNeed reserves the
worst-case padded transfer extent of eight pages and the sixteen event
pages, also when the start had to take the smaller segment. With boundary
slack it adds 31 Base pages, fifteen PerIntPipe pages per candidate
periodic endpoint, and 24 Margin pages.
The pre-start query has no settings yet. A DOS host that sizes a fixed
pool before delivering the opt-in setting includes those same additions
in its initial provision. Setting 0 keeps the existing estimate.

Memory in the DOS driver's default pool of 3,840 KB, which leaves 576 DMA
pages, for the configuration it is sized by (two xHCI controllers among
eight, other blocks 155 pages, estimate), with a duplex pair of 320 ms
pipes and two OHCI reservations. Placing the actual blocks first fit, for
every position of the pool in a 64 KiB window and of the 2 GiB line,
needs at most 484 pages, where the 32 KiB segments need 464. Both fit. A
host that adds up the query's worst-case terms instead counts 24 pages
more per controller, 48 in all: the DOS pool check's sum goes from 558 to
606, above 576. Its next core pin must model the blocks or raise the
default to 4,096 KB, which leaves 615 pages. A 64 KiB block
that a fragmented pool cannot give costs depth only, as above.

Stage 2 needs packet DMA slots, OUT fill, IN
copy-back at the original caller offsets, and retention through failed
stop. The current narrow global-staging share is capped at 128 KiB per
record and must cover the span from the first packet offset through the
end of the buffer. Even a 328-packet full-speed request at 1,023 bytes per
packet can exceed that cap without gaps. A share also preserves the
caller's spacing and cannot prevent a packet from crossing a 64 KiB
line. A future deep staging path must prove its packet and TRB grant before
exposing an endpoint.

#### 15.1.1 Clamp the requested depth

A nonzero setting must not make a system worse than setting zero.
An endpoint that opens at setting zero opens at every setting and reports
at least as many packets, and the reserved event credits pass the ring's
usable count only where setting zero's do. The limits of that claim are
listed below. The requested depth is therefore a target. The open gives as much of it as
the event ring can hold and never refuses because of it.

**Admission rules.** The controller keeps two counters under its lock.

- `IsoCapOut` is the setting-zero ledger. Every open, at every setting,
  adds exactly the charge that setting zero makes for the same open.
- `IsoOptionalOut` holds the credits above that charge. Only a private
  ring has any.

1. *Admission is setting zero's.* One routine (`hcdCfgIsoSize`) decides
   whether an isochronous endpoint opens, which page it gets and what it is
   charged. It reads the setting-zero ledger, the setting-zero event ring
   size and the counts an alternate switch lends, and nothing about the
   optional credits. A wide pipe and a legacy page pipe have that size and
   charge unchanged.
2. *The pool entry is setting zero's.* A private ring takes the pool entry
   its setting-zero open would take, and gives it back where the
   setting-zero pipe would, even if the private ring itself must be held
   for a proof. The per-device cap, the pool's fairness rule, the switch
   reservation and the replay claims see the same counts.
3. *Optional credits come only from the added entries.* With U0 and U9
   the usable credits (the event entries less the 64 reserve) of the
   setting-zero and the opt-in segment, L the setting-zero ledger
   and X the optional credits outstanding, a private ring of setting-zero
   charge c gets at most U9 - X - max(U0, L + c) optional credits.
4. *Both parts live together.* A pipe's setting-zero charge and its
   optional credits are taken in one lock hold, never change while the pipe
   is open, enter the fence together at close and return at the same
   clean drain or proven controller stop. Replay keeps both. Releasing the
   controller clears both, whether or not its stop was proven: the next
   start resets the controller and programs a new event ring. Setting zero
   always cleared its ledger there. A nonzero setting used to keep it after
   an unproven stop, and then refused later opens.
5. *The packet count is setting zero's or more.* A pipe without a private
   ring reports setting zero's packets, one TRB each. A private ring is
   taken only when it gives more packets than that, two TRBs each.

**Proof.** Take the same sequence of opens, closes, switches and drains
at setting zero and at the opt-in setting, with allocations that succeed
alike. By rules 1, 2 and 4, induction over the sequence gives the same
admissions, the same pool counts and L = S0 after each step, where S0 is
the setting-zero ledger's value in the setting-zero run. The opt-in outstanding
count is S9 = L + X. Rule 3 keeps X <= U9 - U0, because it admits
optional credits only up to that bound and other steps only lower X. So

    S9 <= S0 + (U9 - U0)

after every step. S9 > U9 then implies S0 > U0. No open needs to
reserve room for a later one or for a sibling in the same
transaction, since optional credits never use what the setting-zero ledger
can still charge. A private ring that cannot be allocated returns both
parts of its charge and its pool entry, and the open continues as
setting zero's.

**Limits.**

- *A close without proof.* If a published pipe closes while its endpoint is
  not Disabled, setting zero keeps the charge until the controller stops,
  and a private ring returns both parts when the proof and the drain
  arrive. L is then below S0, and later admissions can differ either way: a
  later open can be refused only at the nonzero setting, or admitted only
  there and take the count past U9. Rule 1 still admits against U0 and rule 3 still bounds X, so
  S9 <= U9 wherever L <= U0. The closes of the driver itself follow a
  successful deconfigure, disabled endpoints or a slot that is gone.
- *Memory.* The proof takes allocations that succeed alike. On a fixed pool
  the event segment and the private rings use memory that a later open
  would have at setting zero. A host with such a pool provisions for them
  with RdcuCtlDmaNeed.
- *The reserve is an allowance.* The 64 entries stand for the bulk,
  interrupt, command and port events between two drains. They are not a
  bound on them at any setting: bulk streams alone can pass them. An opt-in
  segment adds exactly as many entries as it adds credits, so it leaves
  those events the same room as setting zero, no less and no more.

The setting-zero event ring has 1,024 entries from xHCI 1.0 and 256 below
(section 14.3).

| xHCI | Setting-zero entries | Opt-in entries | U9 - U0 |
|---|---:|---:|---:|
| 1.0 and later | 1,024 | 4,096 | 3,072 |
| 1.0 and later, smaller segment | 1,024 | 2,048 | 1,024 |
| 0.96 | 256 | 4,096 | 3,840 |
| 0.96, smaller segment | 256 | 2,048 | 1,792 |

If the controller cannot allocate either opt-in segment, it latches
setting-zero behavior for the start, including narrow sizing, submission,
close and replay, and tries the setting-zero segment on hardware that
supports it before the common 256-entry one. There are then no optional
credits and one ledger, so the degraded segment admits and charges exactly
as setting zero does.

**Sizing.** Let P be the interval-derived target, capped at 512, or 1,024 at
an interval of one microframe (section 15.7, which also replaces the
1,024-TRB limit and the figures below for such pipes).
Keep the setting-zero page or pool ring when it already covers P.
Otherwise choose the largest private grant at or below P within the
limit of rule 3, and use it only if it improves on the setting-zero ring.
A one-byte payload needs P' + 2 physical TRBs. Payloads of 2 through 4,096
bytes need 2P' + 3, including the Link TRB, spare slot and wrap padding.
The charge is the ring capacity (physical TRBs minus two) plus 24 records
plus one. A private ring that improves on the setting-zero ring always has
the larger charge.

The setting-zero ring in that comparison counts one packet per TRB, up to
its 128-packet request cap: 62 on a pool ring and 112 on a page. A
request of that many packets that all split needs more TRBs than the ring
has and is refused at submit. A nonzero setting refuses no such request
that setting zero takes. It takes some that setting zero refuses, because
without staging it reads the caller's addresses directly: contiguous
memory splits a packet only at a 64 KiB line, not at each page, and the
fixed scatter/gather table does not bound the request.

Setting-zero opens also cover payloads above 4,096 bytes, the
duplicate-success quirk, global staging and an unavailable fence. A wide
page has at most 512 physical TRBs. Its request fits floor((capacity -
(runs - 1)) / runs), with the existing staging adjustment where
applicable. 128 is a legacy request cap and provides no guaranteed floor.

On xHCI 1.0 a full-speed 1 ms, 320 ms pipe gets 328 packets in 659 TRBs
for 682 credits, 611 of them optional. The full segment holds five such
pipes and has 17 optional credits left, so both directions of a headset
and its feedback endpoint get their depth. A high-speed pipe of 510 packets
charges 1,046 credits, 925 of them optional, or 975 once its page is
refused. Three fit, and a fourth has 197 left and gets 121 packets.

With the smaller segment on xHCI 1.0 the second full-speed pipe gets the
other 413 optional credits, for 484 credits, 461 TRBs and 229 packets, and
emits iso.clamp. Eleven more narrow pool opens bring the total to 1,947
credits. The twelfth takes it to 2,018 of 1,984, with 994 of 960 at
setting zero for the same fourteen pipes. A second high-speed pipe has 99
left and gets 72 packets. On xHCI 0.96 both full-speed pipes get 328
packets.

Report the actual grant through PipeIsoInfo and enforce it before
accepting a request. When the configuration transaction commits a pipe
with a grant below P, emit one iso.clamp note at the iso.page log level,
with P in bits 31:16 and the actual grant in bits 15:0. Rollback and
resume replay emit no clamp note.

Boundary grants calculated for an idle opt-in event segment of either size on
xHCI 1.0 with the production 32-ring pool, staging off and no quirks. The
table assumes each endpoint opens alone and all allocations succeed.
Rows give the decoded service interval.
Each cell gives the grant at 320 ms / 20 ms. High-speed endpoints
support up to 3,072 bytes per interval. The larger payloads are
SuperSpeed cases.

| Interval | Target | 2 or 4,096 bytes | 4,097 bytes (2 runs) | 9,216 bytes (4 runs) |
|---|---:|---:|---:|---:|
| 125 us | 512 / 168 | 510 / 168 | 128 / 128 | 126 / 126 |
| 250 us | 512 / 88 | 510 / 112 | 128 / 128 | 126 / 126 |
| 500 us | 512 / 48 | 510 / 112 | 128 / 128 | 126 / 126 |
| 1 ms | 328 / 28 | 328 / 62 | 30 / 30 | 14 / 14 |
| FS 1 ms, 1,023 bytes | 328 / 28 | 328 / 62 | | |

The 512-TRB wide page limit and the 256-TRB narrow legacy page limit
do not constrain the private deep segment. Deep scratch holds 1,022
TRBs and request arrays hold 512 packets. Deep DMA is at most 16 KiB
without ring padding and 32 KiB with it. The counters and the segment's
count add 16 bytes to XHCI_CORE and 4 to a pipe on x86, and 24 and 8 on
amd64.

### 15.2 Queue review corrections

Deep xHCI groups use the same indivisible scheduling as wide groups.
After a stopped producer or a retiring pipe asks for a fence, request
deferred service even when the event ring has no interrupt outstanding.
A successful controller reinitialization discards the old event ring
and lets serialized work reclaim its retired pipes. A submission held
by an unfinished drain is retried after the clean ERDP publication.
Section 15.1.1 replaces the opt-in legacy admission minimum with
the actual grant. Setting zero retains the legacy grant and
fallback.

Bound the OHCI done walk by the descriptors in the open and zombie
rings. Include the enabled OHCI isochronous allocation in the
post-start periodic DMA estimate. Narrow xHCI counts one TRB per
packet in its advertised grant and charges two slots for a split
packet.

Host fixtures exercise contract submit, deferred service, abort,
cancellation, reinitialization, DMA unwind and a handoff exceeding
4,096 ITDs. Run the controller and contract checks on both host
compilers and compile the shared xHCI sources for WDM.

### 15.3. Tail events, idle rings and the opt-in grant

A deep pipe keeps an indexed group after a short until its promised IOC
arrives or an endpoint event or stopped dequeue proves passage. A dry
endpoint event lets an empty software queue reclaim trailing cancelled
No Ops. Stop and cancellation drain the old events before rewriting
the TRBs, so a dry event from before the rewrite cannot reclaim them.

When opted in, a proven legacy or wide close schedules the deferred
drain that returns its credits. Opted-in replay restores the original
private segment and grant.
For opt-in private rings, charge two ring positions per packet whenever
the endpoint can send a packet larger than one byte. This applies to
the deep grant. The advertised legacy grant is setting zero's (section
15.1.1). Deep rings
also reserve space for wrap padding. The guarantee covers both contiguous
and page-listed DMA buffers, including packets split at a boundary. Unstaged opt-in legacy requests
with caller-supplied DMA addresses read those addresses per packet, so
gaps between packets do not consume fixed scatter/gather table entries.
Setting zero keeps the one-TRB legacy grant and the existing request limit.

OHCI stores one-byte packet indices through 256 ITDs and two-byte indices
above that size. The ITD count uses padding in the pipe header, and the
arrays follow the header without stored pointers. The default allocation
keeps its previous size.

Exercise publication, cancellation, event drain, device close, replay
and the work entry on the host. Check the OHCI allocation size with the
default ring and complete a request through the widened packet indices.


### 15.4. Setting-zero compatibility and allocator accounting

A dry xHCI endpoint can reclaim the cancelled No Ops still occupying
the ring when its software queue has emptied. Apply that proof to deep
rings and to opted-in legacy rings. The 62-position legacy pool ring can
then hold a 31-packet request with two TRBs per packet even after a
trailing cancellation. The model must fetch the old suffix and validate
its cycle, type and interrupt bit before reporting a dry endpoint.

With the setting at zero, resume replay uses the configured pool ring
in endpoint form. In the 62-position case this applies even when the
endpoint opened with a 112-position private page. A proven close leaves
its returned credits
pending for the next existing drain. An opted-in or deep producer can
schedule that drain itself. The worker at 320 ms reaps backing after
either a clean deferred drain or event-ring initialization following
HCRST provides the fence proof.

An OHCI controller with an opted-in ITD ring uses the ownership bound
for its done walk. Both live and zombie ITD rings contribute to the
bound. At setting zero both the ordinary and the indexed walks keep
the 4096-descriptor cap and their original WDH handling. Post-start
periodic DMA sizing with the setting enabled charges one 32-byte block
per ITD and one for the ED in the same size class. The maximum ring has
513 ITDs including the dummy tail, so its 514 blocks require five pages
at 128 blocks per page.

### 15.5. Opt-in event segment and DMA lifetime

On xHCI, a host-returned device address of zero cannot initialize an
event ring. Reject it for the opt-in segment, return the allocation at
its original size, and use the existing logged fallback. The setting-zero
allocation path keeps its existing behavior. Report the opt-in DMA
allowances only while the controller is started, including retained
sleep. After release, the estimate returns to its pre-start figures.

Check the programmed ERST on xHCI 0.96 with an accepted segment and
with non-null rejected backing. Query DMA need before start, during
the opt-in start, and after release on the same controller. Exercise
a narrow private page with wide credits outstanding, a fatal event
past the old restore-walk bound, and an alternate switch at the pool
cap with detached and retained pipes.

### 15.6. Resume keep with private rings

An opted-in deep isochronous pipe may take the existing resume keep
when the device meets its other eligibility rules. Legacy isochronous
pipes still refuse resume keep, and link recovery still refuses every
isochronous pipe. The quiet pass ends outstanding transfers before
replay. The private segment and its grant stay with the open pipe.

After HCRST resets pool ownership, claim only the open pipes that
have a pool index. Move those rings from the temporary reference to
the enabled slot before replay. Drop releases any partial claim by
owner. Exercise the invalidation walk and production endpoint replay
with a mixed device. Check the surviving presentation, pool counts,
temporary reference, private segment and grant.

### 15.7 More than 512 packets at 125 us

**Need.** The cap of 512 packets (510 where a packet can need two TRBs) is
at most 64 ms at a service interval of 125 us. A host that needs a queue near
100 ms then refuses every high-speed isochronous stream on xHCI, where EHCI
grants up to 2,048 packets (section 16.1). At 1 ms the same cap is 512 ms.
The cap is therefore too small only for the shortest interval.

**Decision.** The target of a pipe whose interval is one microframe is
capped at 1,024 packets, 128 ms. Every longer interval keeps the cap of
512, which is at least as long. The target formula of section 15.1.1, the
settings entry and its table version, and the contract's structures and
version do not change: `MaxPackets` already reports the grant, "which can
be smaller or larger" than the request. No host has to change. A host that
sizes a fixed pool takes the memory figures below.

**Setting zero.** Nothing in this section applies to a controller whose
effective `RdcUsbIsoQueueMs` is 0, the Windows value. The target is 0, no
private ring is tried, and the legacy ring, block, scratch and event ring
stay as they are, with the same allocations and the same TRBs. The sizes of
`XHCI_CORE`, the pipe and the transfer record do not change either.

**Ring.** One segment of 2P + 3 TRBs, as today: for P = 1,024 that is 2,051
TRBs, 32,816 bytes, nine host pages. The allocation keeps its page alignment
and its 64 KiB boundary, so the segment never crosses a 64 KiB line (xHCI
section 6, Table 6-1). A second segment through a Link TRB was not taken:
the ring's index arithmetic, the containment and cancel walks and the
sizing proof all rest on one segment, a second Link and its wrap padding
cost entries, and the total is the same number of pages. Its only gain
would be two smaller runs, which the fallback below makes unnecessary.
2,048 TRBs would save one page and hold only 1,022 two-TRB packets.

A controller with the ring-pad quirk (the VIA VL805 is one) prefetches past
the end of a segment. The private ring doubled its extent for it, which at
2,051 TRBs would pass 64 KiB. Every private ring now takes its pages and one
page more under the quirk. That is ten pages for the 2,051-TRB ring, and five
instead of eight for 1,023 TRBs. Legacy pages keep the doubling. The basis is
Linux's own allocation for these parts (`xhci-mem.c`, `xhci_mem_init`, with
`XHCI_TRB_OVERFETCH`: the segment pool's blocks are twice `TRB_SEGMENT_SIZE`,
which is 4 KiB), a 4 KiB segment followed by 4 KiB. That it is enough behind a
larger segment is an inference: a
controller learns where a segment ends only from its Link TRB, so how far it
reads past one is a property of its fetch and not of the segment's length.
It was not measured on a part.

**Fallback.** Nine contiguous pages can be missing where four are not. An
open with 32 records (below, "Records") that cannot be built returns the memory,
the pool entry and both charges, and tries once more within the limits of
before, 512 packets and 1,024 TRBs, with its credits worked out afresh. After
that it opens as setting zero does. So, with the same memory left, no open
gets less than before. A larger ring does leave less memory to the opens
after it. The log gets a note `iso.retry` with the packets given up and the
ring's pages when the retry is made, and `iso.clamp` with the first target and
the actual grant once the pipe is open, so a host's refusal of the short
queue can be traced to the memory.

**Packets that need two TRBs.** The guarantee is unchanged: every packet
within the grant may need two TRBs, wherever it lies, and the wrap can cost
one more.

**Event ring.** It stays one segment of 4,096 entries, with 4,032 usable.
Each private ring reserves its capacity, for the events that name its TRBs,
and one entry a record and one more for its dry and stop events (25 with 24
records, 33 with 32), before it opens. Both charges stay
until a clean drain has published ERDP after the producer's end, or the
controller has stopped. The rules and the proof of section 15.1.1 do not
depend on the size of the cap, and neither does the bound they give: with L
the setting-zero ledger, X the optional credits, and U0 and U9 the usable
entries, X never passes U9 - U0, however many deep pipes there are, so
L + X <= U9 wherever L <= U0. The limits stated there stay: narrow
setting-zero opens are not refused for credits, so L can pass U0, a close
without proof can make the two ledgers differ, and the 64 entries kept for
other events are an allowance and not a bound on them. The pipes share the segment, first come first served:

| 125 us pipes, xHCI 1.0, 4,096 entries | Credits | Optional | Packets |
|---|---:|---:|---:|
| First | 2,082 | 1,961 | 1,024 |
| Second | 1,182 | 1,111 | 574 |
| Third | setting zero's | 0 | setting zero's |

(The first pipe's setting-zero page leaves none for the second, whose
setting-zero charge is then 71 and not 121.) Before, three such pipes had 510
packets each. After a 1,024-packet pipe
one full-speed 1 ms pipe still gets its 328 packets and a second one 272.
A host that must open several opens the one that needs the depth first, or
asks for a shorter time. With the 2,048-entry segment the first pipe gets
555 packets. A pipe that finds too few credits left is clamped, never
refused, and says so.

**Frame IDs and order.** 1,024 packets are 128 frames, inside the window of
IST + 1 to 895 frames (xHCI section 4.11.2.5). On a controller with
Contiguous Frame ID, where every TD names its frame, the start must be at
least IST + 1 and at most 768 frames ahead for the last packet to stay in the
window. Without it only the first TD names a frame and only that frame is
checked. A request that does not fit goes out with SIA, as now. At
an interval of 1 ms 1,024 packets would not fit the window, one more reason
for the longer intervals to keep 512. TDs are published in submission order
in one ring, and a group becomes visible with the cycle bit of its first
TRB, so the order rules do not change.

**Records.** A request beyond the pipe's records waits in the adapter and is
not on the ring, so the records bound the queue as the packets do. A host
whose transfers are at most 64 KiB gives 32 packets of 2,048 bytes in one, and
24 of those are 96 ms. A pipe whose grant needs the larger ring, or passes 512
packets, therefore has 32 records, which hold 1,024 packets in requests of 32.
Every other private ring keeps 24. The event charge follows: the ring's
capacity, one dry event a record and one stop event, 33 entries over the
capacity with 32 records and 25 with 24. Where the credits left allow neither
more than 512 packets nor a ring of more than 1,024 TRBs, the pipe gets 24
records and exactly what the smaller target gives. (512 packets of two TRBs
need 1,027 and keep 32 records.) A request of 32 packets of 3,072 bytes passes 64 KiB, so such a host
gives 21 in one, and 32 requests are 84 ms. More records are not taken for
that: a host reaches the grant with transfers of 96 KiB.

The arena holds P packet slots, and its indices are 16 bits wide.

**Memory.** Two changes keep one 1,024-packet pipe near the total that one
510-packet pipe takes today, and its ordinary memory below it.

1. *The packet slot shrinks from 64 to 24 bytes.* A private ring's packet is
   at most 4,096 bytes in at most two runs below 4 GiB, so its lengths fit
   16 bits and the high address words, the microframe and the reserved words
   are not needed. The status word is the engine's until the request's
   completion, which writes the reported status over it before the adapter
   copies it out and returns the slot. The builder expands a slot into a
   packet on its stack.
2. *The builder workspace goes.* Private rings built each request in a
   shared block of 1,022 TRBs and 512 lengths, 18,400 bytes, and copied it.
   A request of 1,024 packets would need 36,864. The builder's first pass
   already proves every packet and the TRB count and writes nothing. It now
   also finds the place of the wrap padding, and the second pass writes each
   TD to the ring as it is built. The first TRB is written with the wrong
   cycle bit and set last, by the same ring writer the copying path uses,
   so the store order, the Link TRB's cycle and chain bits and the cancel
   record are the same. Room is checked before the first store, and the
   packets belong to the record under the controller lock, so the second pass
   cannot fail. If it ever did, the TRBs behind the head would be valid to a
   controller that a later, shorter group leads past its own end. The writer
   therefore gives every slot it wrote, and the Link, the cycle bit of a slot
   not produced yet before it returns the error. The order in which the
   controller sees the stores rests on what every ring of this core rests on:
   the ring is `RdcuSvcDmaAlloc` memory, coherent with the processor on the
   x86 and amd64 systems the hosts run on, which make one processor's stores
   visible in program order, and the ring is written through volatile
   pointers, so that the compiler keeps that order. The head's store comes
   last on a running endpoint too. Legacy pipes keep their scratch, which is in the controller's record.

| Bytes, x86, no quirk | 510 packets, before | 1,024 packets | Difference |
|---|---:|---:|---:|
| Transfer-ring DMA | 16,384 | 36,864 | +20,480 |
| Arena header and records | 2,024 | 2,696 | +672 |
| Packet slots | 32,640 | 24,576 | -8,064 |
| Builder workspace, once per controller | 18,400 | 0 | -18,400 |
| Pipe and host records | 35,928 | 47,640 | +11,712 |
| Total | 105,376 | 111,776 | +6,400 |

DMA pages rise by five and ordinary memory falls by 14,080 bytes. (The
pipe's record has grown by 196 bytes since the table of section 15.1.) A further
pipe on the same controller, which had no workspace of its own to give up,
takes 24,800 bytes more at 1,024 packets than it took at 510. With the
ring-pad quirk the ring goes from eight pages to ten. A 328-packet pipe takes
three pages as before (four instead of six with the quirk) and 12,448 bytes
less ordinary memory, besides the workspace. Every host that sets entry 9 has
these savings, at any depth.

`RdcuCtlDmaNeed` after a start with a nonzero setting counts ten pages for a
private ring instead of eight: Base plus 31 pages as before, PerIntPipe plus
19 instead of 15, Margin plus 26 instead of 24.

**Cancel, stop and fence.** A cancel rewrites at most the ring's 2,049 usable
TRBs, twice as many as before. The fence waits for one clean drain of the
event ring, whose size and bound do not change. Finding the packet of an event
walks the packets of its own request from the first, so the cost of an event
grows with the packets in one request, not with the queue. Hosts keep the
queue as several requests of moderate length. One request may still have as
many packets as the grant, within the adapter's 2 MiB for one transfer.

**Checks.** On both compilers: the target at each interval and at settings
around the cap; the grant, ring, credits and allocation sizes of one, two and
three pipes; a full ring of two-TRB packets, over the wrap at every enqueue
position; a single request of 1,024 packets through completion, and one past
2 MiB refused; the direct writer against the copying one for the same requests
at every position and both cycle states; a busy and an abandoned write
followed by a shorter group; Frame IDs at the window's edge; a cancel over the
wrap beside a surviving request, and the fence; the memory fallback; the
quirk's page; and the need query. A trace of setting zero, with every
allocation and every TRB, is compared with the trace of the tree before this
change. Altered copies cover each rule.

## 16. EHCI reserved queues (task 4.11)

### 16.1 Packet grant and descriptor count

DOS may go 93 ms between service turns. The camera planner allows another
4 ms of lead and 1 ms to submit, for a 98 ms queue target. YUY2 at 640 x 480
and 30 frames/s produces 18,432,000 payload bytes/s before UVC headers.
The high-speed alternate carries up to 3,072 bytes every 125 us.

On EHCI a contract packet occupies one service interval and one iTD
transaction word at high speed. With Mult 3, that word schedules up to
three 1,024-byte bus transactions in one microframe. The 0.2.1.0 pipe
advertises 128 packets, the largest single request and the conservative
aggregate figure. Its ring has 128 descriptors. Packing can allow more
than 128 packets across legacy requests because it charges descriptors.

Latch the existing RdcUsbIsoQueueMs setting at controller start. For
a high-speed isochronous pipe with a nonzero setting, let I be its
decoded interval in microframes. Grant P = clamp(ceil(QueueMs * 8 / I)
+ 8, 128, 2048). Guard the calculation before multiplying QueueMs by
eight. Clamp at 2,048 and never refuse an open for exceeding that cap.
Eight packets cover a full interval-1 frame of headroom. The floor keeps
the existing advertised packet count. The cap bounds descriptor DMA
to 256 KiB (64 host pages) and
bounds the lock-held walks and allocation work. QueueMs is a sizing
request subject to that cap and the existing placement window. Report
P using USB_PIPE.IsoMaxPackets, which UsbIsoInfo and the contract submit
check already consult. A high-speed isochronous IN endpoint with
feedback usage (bmAttributes usage 01b, USB 2.0 section 9.6.6) keeps
the 128-packet floor for any nonzero setting. That grant covers the
DOS sound engine's RDCUAU_ES_FB_SLOTS * RDCUAU_ES_FB_PACKETS and
reserves four descriptor pages. The deep pipe rules still apply.

The setting must never leave a pipe less descriptor room than setting
zero, whose ring
charges descriptors and so holds more than 128 packets when requests pack
several into a frame. Charge the deep ring the same way. Reject one request
over P with PARAM, and one that needs more descriptors than are free
with BUSY. The high-speed ring reserves P iTDs because a request may
end at any microframe and a different request cannot share its iTD. A
packet needs at most one iTD, so P packets always fit, however the
requests divide them. P is never below 128, so a request sequence that
fits the setting-zero ring also fits the deep one.
There is no fixed request-count charge in this ring. Transfer records
and packet results retain their existing separate allocations. A submit
during a cancel is held and given afterwards, as at setting zero.

| Interval and request | Packets granted | iTDs if fully packed from a frame boundary | Reserved DMA bytes and 4 KiB pages |
|---|---:|---:|---:|
| 125 us, 98 ms | 792 (784 + 8) | 99 (98 for the target alone) | 101,376, 25 pages |
| 250 us, 98 ms | 400 (392 + 8) | 100 (four packets per iTD) | 51,200, 13 pages |
| 125 us, 150 ms | 1,208 | 151 | 154,624, 38 pages |
| 125 us, 160 ms | 1,288 | 161 | 164,864, 41 pages |
| 125 us (interval 1), 320 ms | 2,568 clamped to 2,048 | 256 | 262,144, 64 pages |
| 250 us (interval 2), 320 ms | 1,288 | 322 | 164,864, 41 pages |
| Interval 8 or more, 320 ms (one-frame case shown) | 328 | 328 (one per frame) | 41,984, 11 pages (41 pages budgeted for DOS) |
| High-speed feedback IN, 320 ms | 128 (floor) | Depends on interval | 16,384, four pages |

The 320 ms interval-8 row shows the one-packet-per-frame case.
Longer intervals also use one iTD per packet and compute P from
their actual interval, so they can grant fewer packets. The 41-page
DOS planning allowance for this row is conservative. The 328 iTDs
occupy 41,984 bytes, or 11 pages after rounding.

Each descriptor occupies 128 bytes including its software words.
The interval-1 target's 98 packed iTDs occupy 12,544 bytes, or 12,672
bytes for 99 with headroom. Interval 2 packs at most four and interval
4 at most two. At intervals of eight microframes or longer, or with
one-packet requests at any interval, one packet consumes one iTD.
The interval-2 example can therefore use all 400 iTDs. The interval-1
98 ms grant can use all 792. A full-speed split behind a hub TT stays at
128 packets and 128 siTDs (16,384 bytes, four pages), one siTD per packet,
with the existing TT budget, masks and 64 KiB request limit. Full-speed
sound behind a TT therefore has about 128 ms at a 1 ms interval. The DOS
camera need is high-speed and the TT path needs its own queue and
bandwidth evidence before its reservation changes.

### 16.2 Open, frame links and lifetime

Follow OHCI's IsoOpen/OISO ownership. In work context, before taking
the schedule lock, allocate the EISO header with parallel virtual
pointer and 32-bit DMA address arrays sized to the descriptor grant.
The zero and split paths keep their original allocation size and
128 entries. A ring of 128 takes each 128-byte block from HsDmaAlloc. A
larger one takes whole zeroed pages from HsPageAlloc, 32 descriptors to a
page, and then checks the reserve of section 16.5. Initialize
the software state and, under the lock, charge bandwidth and publish
the pipe only when all allocations and schedule admission succeed.
If ordinary memory, any descriptor allocation or the reserve fails, give
back every page or block obtained and open with the setting-zero ring, its
limits and no deep flag. A larger ring's pages also go back to the host at a
bandwidth refusal and at the close. The close first waits as below, and
leaves the pages where the controller's memory is kept (DmaKept). A ring
refused at the open was never on the schedule, so its pages always go back. Report USB_ERR_NOMEM when that fails too. A bandwidth refusal
returns USB_ERR_NOBW and frees the reservation. No allocation or
retry with a smaller grant occurs on submit or under the schedule lock.

Keep the 1,024-entry Frames[] array and IsoFirst[] software heads.
IsoSubmit builds one iTD per frame touched by a request and prepends it
to that frame's chain in front of the interrupt tree. SW_NEXT and
SW_LINKED track ownership in the chain, SW_FRAME identifies the frame,
and SW_FIRST, SW_COUNT and SW_SLOT identify the request's packets.
Keep the ring FIFO and substitute its actual length in every index,
poll, unlink and free. Deep submit preflights the entire request under
the lock before editing live links or changing ring, packet or next-frame
state. In particular, a capacity failure at the ring head must leave
every older descriptor linked.

A 98 ms interval-1 run covers 98 frame slots when aligned, or 99 if
started mid-frame. With the eight spare packets filled, it covers 99 or
100. A request boundary within a frame adds a descriptor to the same
slot. One pipe contributes at most eight iTDs to an interval-1 frame,
four at interval 2, two at interval 4 and one at interval 8 or above.
IsoLink remains constant time. IsoUnlink scans only that slot's
IsoFirst chain, linear in the descriptors there from all pipes.
IsoUnlinkAll scans the reserved ring once and incurs that per-slot
cost for each linked descriptor. It leaves unrelated isochronous
descriptors and the interrupt tree linked.

RdcuIsoPlace keeps the 2-frame lead, 8-frame ASAP restart lead (with
alignment), 900-frame ahead and Span limits, and 1,024-frame look-back
for explicit starts. Span is measured from now, so the restart lead
consumes part of the available window. A full 160 ms interval-1 run
with headroom ends about 169 frames ahead. Long intervals and sparse
explicit placements can meet Span before exhausting P. Keep the
existing FRAME/BUSY distinction and the late-prefix results. A slot
may still hold a prior lap's descriptor whose frame has passed. The new one is
linked before it, as at setting zero, and deferred service retires the old one.
Frame-list wrap uses frame
modulo 1,024 and ring wrap uses the reservation count independently.

IOC in interrupt mode still marks the request's last serviced slot.
IsoPoll uses the same path after interrupts and in poll mode. It waits
until the last frame plus two, reads the transaction results, unlinks
and returns its descriptor charges, then ends the request.
Close and whole-pipe cancel unlink and clear Active under the lock.
Keep the existing IsoCancel proof with HsSleepWhole(2) outside the
lock before reusing or freeing anything a running controller could
have fetched. Keep the existing halt and retained-DMA rules when
hardware quiescence is unproven. Remove the pipe from IsoList and
release its bandwidth charge before freeing its arrays. A completion
arriving during close must never find freed descriptors or complete a
request twice. Cancel-one for the middle of a live isochronous queue
continues to return false. Whole-pipe cancel ends all the requests.

Suspend follows record 0042, sections 5.1 and 6. After the halt is seen,
unlink all isochronous descriptors and end outstanding requests as
aborted. Keep the open pipe's reservation and bandwidth charge.
While asleep, submit returns BUSY and poll skips FRINDEX. A retained
resume accepts new requests with the same grant and restart lead.
A lost resume follows the existing stop path.

### 16.3 High-bandwidth page layout and bus time

Keep the EHCI 1.0 iTD format (section 3.3), with Mult 1 through 3,
eight transaction words and seven 4 KiB page pointers. A 3,072-byte
packet can straddle two pages. Eight packed packets occupy 24,576
bytes, exactly six pages when aligned and at most seven starting at
any offset within the first page (seven pages cover 28,672 bytes).
The pointers encode one contiguous seven-page run beginning at the
page of the first serviced packet in that request's frame, as in
IsoSubmit. A later packet with a gap fits only if its start and, when
nonempty, its final byte are in that run. A packet starting below the
base or reaching an eighth page is outside the layout even if the sum
of lengths is small. A zero-length packet still needs an encodable
start. Validate DevAddr before the shared transfer record narrows it to
32 bits. Check the actual start and end without wrap and only write
representable pointer words. The host continues to supply
contiguous DMA below 4 GiB. Page-listed isochronous buffers still
return NOT_SUPPLIED.

On the deep path, a packet over MaxPacket * Mult, a buffer range
outside the request, address overflow or an unencodable layout for
the placed frame returns USB_ERR_PARAM. A layout failure on a late
packet matters only to the extent of the request's ordinary buffer
and length validation, since that packet has no descriptor. Frame
policy is decided by RdcuIsoPlace. A legal placement with an occupied
ring returns USB_ERR_BUSY. In particular a permanent seven-page layout
failure after successful placement takes PARAM on the deep path.
The legacy bad-layout BUSY result stays in the zero and split paths.

Keep the per-microframe periodic charge. IsoOpen passes the
UsbSchedBusTime weight for one transaction times Mult to UsbSchedPlace
at the existing phase, with the 100,000 ns high-speed periodic limit
(80 percent of 125 us, USB 2.0 section 5.11.3 and record 0022).
For intervals of at least a frame it conservatively charges microframe
zero every frame. Extending the queue occupies more frames without
buying more bus time in any one microframe.

### 16.4 Request bytes and DOS admission

The 0.2.1.0 EHCI MaxXfer of 65,536 bytes fits only 21 full 3,072-byte
packets. Contract minor 0.46 adds RDCU_ISOF_DEEP (0x2) to the existing
RDCU_ISO_INFO.Flags field, with no structure or settings-table change.
The flag means the pipe's per-request ceiling is 256 KiB and MaxPackets
is descriptor room across requests, still subject to Span. At 3,072 bytes the ceiling fits 85 full
packets. The independent packet limit P also bounds each request.

Publish the flag and the per-pipe IsoMaxPackets after successful
opt-in high-speed EHCI open, including a grant at the 128-packet
floor. The shared byte validation in rdcudev.c keys on the flag. The
device-wide MaxTransfer stays at 65,536. Hosts must consult
RdcuPipeIsoInfo and must not infer the ceiling from the controller type.
Control, bulk, interrupt and legacy isochronous limits stay as before.

The DOS camera planner (src/common/rdcucamp.c) aims at 150 ms using
six to sixteen transfers of 32 or 64 packets. With 3,072 bytes per
packet and the deep byte ceiling, it reaches 16 x 64 = 1,024 packets
(128 ms), at 196,608 bytes per transfer and 3 MiB of caller DMA.
P must be at least 1,024 for that plan. At interval 1, 128 ms already
grants 1,032 packets, and the 150 and 320 ms settings also admit it
by packet count. DOS keeps its single shared 320 ms setting because
OHCI and xHCI sound admission is built on it (328 packets at a 1 ms
interval). The camera planner uses 150 ms as its minimum sizing
target and passes no separate camera setting.

When the DOS pin moves, the planner must derive its per-request byte
limit from the pipe flag and also check Transfers x Packets <=
MaxPackets, the count whose descriptors always fit on a deep pipe, and
the frames against Span, which long intervals reach first. Its current
per-request packet check alone can let later submissions return BUSY. This admission change
belongs in rdc-usb-dos.

The DOS DMA pool is the binding constraint for this camera plan.
At the maximum pool, a base of about 270 DMA pages from the DOS
camera test record, 768 caller-buffer pages and 64 camera descriptor
pages give about 1,100 pages against an estimated 1,018 to 1,036
available. The roughly 1.8 MB frame store must also fit in the pool.
With the current split, the planner must size to the 98 ms target
plus 8 ms of restart lead and one transfer, about 112 to 116 ms.
Fourteen 64-packet transfers cover 112 ms and use 672 caller DMA
pages, leaving a narrow fit. A different pool split could support
the full 16-transfer plan. Verify actual peak use in the emulator
legs in section 16.7.

### 16.5 Host memory and setting-zero compatibility

At 3,072 bytes per packet the host supplies 2,408,448 data bytes for
98 ms, or 2,433,024 bytes for the 792-packet grant. These caller
buffers are separate from packet lists, request records and video
frame storage. The core only chains their DMA addresses through the
descriptors.

DOS poolsplit.py already budgets 102 isochronous DMA pages for xHCI
and OHCI. It needs an EHCI allowance when the DOS pin moves. Reserve
for the worst case of one iTD per granted packet, even where packet
packing would use fewer descriptors.

| Queue setting | Pages reserved per camera pipe | Estimated pages for camera and high-speed duplex audio with feedback |
|---|---:|---:|
| 150 ms | 38 | 98 |
| 320 ms | 64 | 187 |

The combined figures are conservative planning estimates before
crediting the feedback floor. The 128-packet feedback reservation
uses four pages. The page budgets and pool fit above are estimates,
using the recorded base usage where available. The emulator run
will record peak concurrent pool use.

DOS obtains the descriptor pages from its DMA pool. A 4 KiB page
holds 32 descriptors. The ordinary pointer/address
arrays cost P times 8 bytes on x86 and P times 12 on amd64, plus the
pipe header and allocator overhead. For 792 entries that is 6,336
or 9,504 bytes. Windows 9x and NT keep setting zero. If they ever
opt in, the same descriptor DMA and arrays are nonpaged, giving
roughly 106 KiB on x86 or 109 KiB on amd64 for the 98 ms setting
including page rounding and excluding the header and caller buffers.
The 150/160 ms descriptor extents alone are 152/164 KiB of backing.

In EhciCtlDmaNeed, after a successful opted-in start, report
PerIntPipe as the maximum of the existing interrupt estimate, the
four-page split ring, and ceil(P at interval 1 / 32). That means
25, 38, 41 or at most 64 pages in the examples. Other fields and
alignment stay as before. The estimate covers retained sleep and
returns to baseline after release. For a fixed pool sized before
start, DOS provisions the same per-candidate periodic allowance
itself and separately reserves the caller's DMA buffers.

A deep ring must not cost a later pipe its open. The core's allocator never
returns a page to the host before the release, so a ring drawn from it, or an
attempt that failed part way, would leave the next bulk or interrupt pipe
without pages. Two rules bound that:

1. A ring above 128 descriptors owns whole host pages and returns them at a
   failed attempt, a bandwidth refusal and a close. A ring of 128 keeps to
   the allocator, as at setting zero, at every setting.
2. With the ring's pages in hand, the open takes 50 further single pages and
   gives them back. When the host cannot give all 50, the ring is given back
   and the pipe opens with the setting-zero ring.

The 50 pages are the DMA figures below added up for what a camera's
neighbours open after it: one more device (PerDevice, 34), two bulk
pipes (3 each), one interrupt pipe (2) and two 128-descriptor rings (4
each). PerDevice is a device page, two pages for endpoint 0 and 31 pages for
a 64 KiB configuration bounce wherever it falls. rdc-usb-dos has read a
stick behind an EHCI at about 20 pages in all, its storage buffer included.
The reserve holds such a stick, a hub, a keyboard and the descriptor rings of
two sound pipes.

It does not cover playing sound on DOS. rdc-usb-dos has read 66 bounce pages
for the data and feedback pipes of one sound function, and its retained bridge
can take 33 more in one run when its heap is short. A sound device opened after
the camera needs its own share of the DOS budget.

This is a bound, and an exact promise is not possible: the core cannot see
how many pages the host has left after the reserve, nor what will be opened
later. The limits are:

- Later opens are covered up to 50 pages together. Past them a pipe can be
  refused that setting zero would have opened.
- The probe takes single pages. It does not show that a 64 KiB run is left.
- Pages the host or a client takes for itself, such as transfer buffers,
  come out of the same 50.
- The probe is made per open and per controller. Controllers sharing one pool
  share the reserve.
- A host that sizes its pool from RdcuCtlDmaNeed must provision PerIntPipe
  for each candidate pipe, and 50 pages beyond everything in use at the open,
  or the pipe gets 128 packets. PerIntPipe does not include the 50.
- A host that logs a refused page logs one line when the reserve is short.

At zero, only the new internal size/count fields carry the baseline
values. Keep the original allocation byte counts, request byte limit,
descriptor allocation order, link writes, completion rules, return
codes and DMA figures. Use the existing private header padding or
derive sizes from the legacy layout where needed. Keep the original
USB_HC.IsoMaxPackets fallback at 128. The baseline DMA figures in
pages are Base 4, PerDevice 34, PerBulkPipe 3, PerIntPipe 2 and
Margin 960, with 64 KiB Align and Boundary. The legacy isochronous
allocation itself remains four pages despite that historical estimate.

### 16.6 USBWIN 1.3 design reference

USBWIN 1.3 has yet to ship and supplies no field proof. In its
src/core/usb.c lines 556-590, npkt is ahead_us / period_us + 8
(integer division), clamped to 16 through 1,024. The buffer ceiling
defaults to 256 KiB, and src/core/uvc.c sets 2 MiB for video.
Allocation failure retries at three quarters of the preceding
packet count while the count is above 32, and effective ahead is
recomputed from the resulting count minus eight. Its src/core/ehci.c
lines 820-860 and the setup around lines 750-764 use one iTD per
frame, ppf packets per iTD and nslot iTDs in a ring.

At 125 us and 3,072 bytes the DOS 150 ms reference wants 1,208
packets, clamps to 1,024, then fits 682 under 2 MiB. That is
2,095,104 buffer bytes and 86 iTDs at eight packets per iTD.
The recomputed lead is (682 - 8) * 125 us = 84.25 ms.
Here the setting sizes the descriptor reservation at open and the
host supplies transfer buffers. The camera plans against the grant
the open reports, which an allocation failure leaves at 128. Hosts that
leave the setting at zero keep the 0.2.1.0 behavior. Use the
reference for sizing comparisons only.

### 16.7 Checks and order of work

- In tests/host/test_ehci_ct.c extend CaseIso through the contract
  entry points. Check the single-request packet and byte bounds,
  full ring and one-over BUSY, and a 98 ms 3,072-byte queue
  covering at least 784 services with the 792 grant. Include 49
  and 80 packets per request, packed iTD counts and request boundary
  splits. Fill with one-packet interval-2 requests to prove the
  worst descriptor use. Exercise multiple pipes in the same slot,
  ring wrap and frame-list wrap, late explicit prefixes, a frame
  slot shared with a prior lap, Span refusal, and restart after draining.
- Check that 320 ms at interval 1 computes 2,568 and clamps to
  2,048. Exercise QueueMs near 2^32 to prove the overflow guard.
  Change the settings table after start and verify that the latched
  value still sizes subsequently opened pipes. Check 16- and
  32-microframe intervals and longer intervals with placements that
  reach Span before P. Check that high-speed feedback IN reports the
  128-packet floor at 320 ms.
- Test Mult 1 through 3 and the unchanged periodic budget. At Mult 3
  accept 3,072 bytes per packet and return PARAM for 3,073 bytes.
  Accept aligned and unaligned 24,576-byte frames spanning six or
  seven pages, including individual packets crossing a page. Refuse
  an eighth page, an address below the base, overflow and oversized
  packets. Compare PARAM and BUSY and verify no live chain, cursor,
  bandwidth charge or packet result changes on a refused deep submit.
  Prove default and opted-in-controller split siTD behavior behind
  a TT, including one descriptor per packet and its existing masks.
- Fail the ordinary allocation, each page of the ring and each page of the
  reserve in turn, and each block of the setting-zero ring. Count allocations and frees, and separately check bandwidth
  refusal after allocation. Inspect reclamation after late
  completion racing close, whole-pipe cancel and suspend/resume,
  including lost resume and unproven halt. A middle cancel-one
  must leave the queue intact. Verify DMA need before start, at both
  settings during start and kept sleep, and after release.
- With every number of free host pages from 0 to 130, open a camera pipe, two
  bulk pipes, an interrupt pipe, sound OUT, feedback IN and a third bulk pipe
  at setting zero and at 320 ms, once with the camera kept open and once with
  it closed before the others. Every open setting zero accepts, 320 ms
  accepts. Cancel and close a ring with all of its 400 descriptors linked
  and check each descriptor and frame slot.
- Run the baseline figures case against the 0.2.1.0 values above,
  including 128 slots and its original allocation sizes on each
  compiler, 128/129 packet and 65,536/65,537 byte boundaries,
  legacy page-layout status and unchanged register/link and callback
  traces. Use altered copies to catch a default grant or sizing
  change, off-by-one capacity or wrap, early reuse, a leaked
  allocation and a partial publish.
- Verify the flag on opted-in EHCI deep pipes, including feedback IN
  at the floor. Verify that an OHCI or xHCI pipe with nonzero
  IsoMaxPackets keeps the 65,536-byte request limit. Verify that
  a submit during a cancel is held on a deep pipe as on any other. Replay
  one random run of submits and polls on two pipes at setting zero and at deep
  settings: what setting zero accepts, the deep pipe accepts.
- Run the full host loop, including the EHCI and OHCI contract
  suites and the xHCI suites, on MSVC 6.0 and Open Watcom 2.
- The checked-in tests/harness runner already exercises QEMU
  usb-ehci and the EHCI sleep legs. The existing rdc-models test
  build adds usb-uvc to usb-ehci. Its high-speed descriptors in
  hw/usb/dev-uvc.c offer three 1,024-byte transactions and the
  YUY2 640 x 480 mode. The DOS camera runner in rdc-usb-dos,
  tests/dos-host/camrun.py, uses that combination. With the new DOS
  pin, run the isochronous large-mode leg on MS-DOS 6.22 and FreeDOS
  1.4 at setting zero and at the shared 320 ms setting. Record the
  negotiated alternate, frame spans, service gaps, packet and restart
  results, captures and peak pool use. Include an observed or controlled 93 ms service gap
  in the opt-in leg. Use the existing EHCI TT model for a split
  regression and record peak pool use with camera and sound running
  together in the opt-in leg.
  Record these as emulator readings. They do not measure physical
  bus timing. This design has no new guest reading.

Review this design first. Then implement the EHCI ring, admission and
DMA estimate in src/ehci/hcehci.c and scoped byte validation in
src/common/rdcudev.c. Use the existing IsoMaxPackets
field in src/include/usbnt.h. Publish RDCU_ISOF_DEEP with the
per-pipe count through UsbIsoInfo in src/common/usbiso.c. Define
and document the flag in src/include/rdcuhost.h as contract 0.46.
Add the fixtures in tests/host/test_ehci_ct.c and run the normal
build, host and provenance loop. Update applicable provenance ranges
and destination hashes with the implementation and record what ran in
docs/testing/. Then move the DOS pin, keep the shared 320 ms setting,
update the DMA pool model and camera admission, and revise the DOS
sound record 0035 introduction and docs/testing/dos-pin.md. Update
their statement that "UHCI and EHCI keep their controller-specific
capacities" to describe high-speed EHCI honoring setting 9 and
full-speed EHCI behind a TT keeping 128 siTDs. The rdc-usb-windows
hosts keep supplying zero on their next pin move. Run the guest legs after the DOS change and
record their results before closing their reading.

**Not for this record.** On 0.2.1.0, xHCI's deep cap of 512 packets
gives at most 64 ms at high-speed interval 1. The segment bound
(2P + 3 <= 1,022 TRBs for 3,072-byte packets) also caps P near 509.
640 x 480 YUY2 on xHCI therefore cannot reach the planner's 98 ms
target. Record this in the DOS camera record when updating that
repository.
