# 0053: WINUSB 1.4-pre studied for improvements to the controller cores and the common code

A study, design only: it changes no code. The one patch it calls small is record 0054's. Its questions 441 to 443 are decided under the maintainers' standing instruction, each by its recommended option, not by the maintainers' own choice; an independent review agreeing.

**Its number.** 0053 and 0054, and questions 440 to 443, are used by no other branch or worktree (430 is branch `wt/vxdsleep`'s).

**Its base.** rdc-usb-core `81593b1`, whose line numbers it cites. WINUSB 1.4-pre is the snapshot of `legal-provenance.md`, "Read again: WINUSB 1.4-pre"; WINUSB 1.2 and WINUSB 1.4 (its NT line, as it stood at 1.3) are the [source snapshots](../legal-provenance.md#the-sources).

## 1. What this adds to the earlier reading

Roadmap task 2.6 read WINUSB 1.4-pre and listed its deltas (F1 to F12, W1 to W7; `legal-provenance.md`, records 0003 and 0005). Those rows stand and are not repeated; section 3 gives each a verdict. New here: the parts of WINUSB's own core (`src/core`) judged against these cores as code and not only as a base of rdc-usb-dos, the weaknesses of the forms an arrival would bring (section 4), points the earlier rows do not name (I1, I4, I5, I6, I12, I21), the second arrival file by file (section 5), and the list for the other repositories (section 6).

**How.** Each file of WINUSB 1.4-pre's `src/nt/src` compared with WINUSB 1.4's of the same name (`winusbnt.h` with `usbnt.h`), and each of `src/core`, `src/vxd`, `src/dos` and `src/pdr` with WINUSB 1.2's, white space and line endings set aside; every hunk of the controller, hub, shared-layer and USB core files read, and the function it changes read beside this repository's function. Where a file of section 6 is named, its hunks were read, except where it says not judged or in part, and its counterpart in the other repository was not read unless the entry says so. Nothing was run: no reading of WINUSB 1.4-pre is taken, and WINUSB's own figures are named as its own.

**Unchanged, so nothing to study:** `src/core/uhci.c`, `hub.c`, `pci.c`, `pcihp.c`, `acpi.c`, `tbt.c`, `nhi.c` and `icm.c` (the same text as WINUSB 1.2); `src/nt/src/pcireloc.c` (one comment line); `src/nt/src/tbt.c` (the include, and `TbtHostCount` moved to `usbcore.c`).

## 2. The improvements

Files of WINUSB 1.4-pre by path; the SHA-256 of `hcuhci.c`, `hcohci.c`, `hcehci.c`, `hcxhci.c`, `usbcore.c`, `usbhub.c`, `winusbnt.h`, `ntirq.c`, `src/core/ehci.c`, `xhci.c`, `ohci.c`, `uhci.c` and `usb.c` is in `legal-provenance.md`'s table, the others' in section 7.

| # | What WINUSB 1.4-pre does | What the core does now | Value | Risk | Controllers; hosts | Verdict |
|---|---|---|---|---|---|---|
| I1 | A control transfer's data stage built of as many qTDs as it needs, each at most five pages, the toggle of the next from the packets of the last, rounded up (`src/core/ehci.c`, `start_xfer`, 191 to 226, and `qtd_fill`, 152). WINUSB 1.2 splits too; 1.4 ends every qTD but the last on a whole packet, which 1.2 does not | One qTD of the whole length (`src/ehci/hcehci.c`, `EhciSubmit`, 2069 to 2077, and `FillTd`, 2003); OHCI one TD of the whole length (`src/ohci/hcohci.c:1286-1289`), but for a control OUT where `OutPackets` is set, which goes in parts of one data TD each (1283 to 1285). UHCI refuses what does not fit its TDs (`src/uhci/hcuhci.c:904-918`); the interim xHCI splits at 64 KB (`XhciSubmit`). `UsbControl` itself never passes 2,048 bytes (`src/common/usbxfer.c:623`), but rdc-usb-windows' EHCI driver submits a client's control transfer of up to 65,472 bytes on `Ep0` (its `src/wdm/ehci/usbdi.c`, lines 505 to 523 and 755, at `8e2a026`) | A fix: above 20,480 bytes less the buffer's offset in its page the EHCI qTD asks for more than five pages, 5000h being the most software may store (EHCI 1.0, section 3.5.3); above two pages the OHCI TD passes what one TD's buffer may be (OHCI 1.0a, section 4.3.1). WINUSB 1.4's and WINUSB 1.4-pre's `hcehci.c` and `hcohci.c` have the same limit. Found by reading; no failure of it has been read on a guest, an emulator or hardware | Low in itself; the control path of two cores | EHCI, OHCI; a host that submits its own control transfers (today rdc-usb-windows' EHCI driver) | Needs a design record; waits on `wt/irqbuild` (section 4.1 describes the change) |
| I2 | EHCI bulk and interrupt pipes queue several transfers behind an inactive dummy qTD (F5; `hcehci.c`, `RingReset`, `RingSubmit`, `RingCheck`; the same idea in `src/core/ehci.c`, `start_xfer` and `check_pipe`, with qTDs allocated for each transfer) | One transfer a pipe (`src/common/usbxfer.c:349`; `EhciSubmit`, `src/ehci/hcehci.c:2049`) | Throughput. WINUSB's own emulator figures: writes 51 to 75 MB/s and reads 86 to 95, with interrupts and queueing together (`src/nt/RELEASE-1.4-STATUS.md`) | High: cancel, halt, doorbell, kept transfers, Clear TT Buffer's hold, zero-length packets, sleep | EHCI; every host | Needs a design record (section 4.2 says what it must answer); waits on `wt/irqbuild` |
| I3 | A controller's interrupts on only after the handler is connected; a watchdog (F1) | Record 0052 | Fix | - | All four; every host | Already here by design: record 0052, its build on `wt/irqbuild` |
| I4 | A class table already registered is answered as registered and not added again (`usbcore.c`, `UsbRegisterClass`) | Added again: its `Arrival`, `Detach`, `Service` and `Tick` then run twice (`src/common/usbclass.c`, `UsbClassRegister`) | Small: a host that registers on a path it can take twice | Low | Common; every host | Patch now: record 0054. The version, size and `Match` and `Attach` checks of the same function are not taken: an entry here may have no `Attach` (a client), and the table carries no version |
| I5 | One transfer of several on a pipe cancelled: xHCI's TRBs made No Ops, the dequeue pointer moved only when the controller stands in them (`src/core/xhci.c`, `fifo_cancel`, 681); EHCI's qTDs relinked around (`src/core/ehci.c`, `ehci_cancel`, 383) | The whole pipe's queue is cancelled (`UsbCancelPipe`; the interim xHCI's `SkipRing` to the enqueue pointer). WINUSB's NT line has the same cancel, and its host starts again the requests aborted for another one (`usbdi.c`, 419 to 433) | A client with several transfers queued loses only the one cancelled, without the host's restart | Medium: a new operation on the seam; no host asks for it, and the interim xHCI gives way to xHCI98's core | xHCI now, EHCI after I2 | Needs a design record, when a host or class asks |
| I6 | When a transfer of several ends in a halt, those behind it end too (`src/core/xhci.c`, `fifo_event` and `fifo_flush`, as cancelled; `hcehci.c`, `RingCheck`, as an I/O error); WINUSB's xHCI then recovers the halt at the next submit | The interim xHCI ends the one that failed and leaves the rest queued until the owner's clear-halt cancels them (`src/xhci-interim/hcxhci.c:1918-1929`; `UsbResetPipeToggle`) | One rule for every core with a queue | Changes what a client with several queued sees | xHCI; EHCI with I2 | Needs a design record: part of I2's, so that both cores answer alike. A recovery at submit is not wanted: the clear-halt is the class's, and the device's side must be cleared with it |
| I7 | Root ports read at most every 16 ms unless the controller signalled a change (`usb.c`, `hub_scan`, 849 to 854; `portchg` set by EHCI, xHCI and OHCI; W3) | Every pass of `UsbWorkerIteration` reads every root port (`src/common/usbenum.c`, `UsbPortPoll`). rdc-usb-windows' NT host passes every 200 ms or on a wake, its EHCI driver when woken or every 100 ms; the DOS and VxD hosts once for each run of their worker | Fewer register reads where a host's worker runs often | Low in code; but how soon a plug is seen is agreed behaviour of each host, and with interrupts off no change is signalled | All four; DOS and VxD hosts | Needs a design record, after a reading of how many passes a second the DOS and VxD workers make; a host can also pace its own passes |
| I8 | Page lists in WINUSB's core, adjacent pages joined (`usb.c`, `usb_xfer_phys`) | `UsbXferPhys` (`src/common/usbxfer.c`), from WINUSB 1.4, joins them too | - | - | - | Already here |
| I9 | EHCI interrupt threshold 8 to 1 microframe; xHCI moderation 1,000 to 160 (40 microseconds) | EHCI `CMD_ITC_1UF` (`src/ehci/hcehci.c:48`); the interim xHCI 160 (`hcxhci.c:986`). xHCI98's core defaults to 4,000 with a setting of 10 to 4,000 (`candidate/xhci98/xhci.h:690-692`), its reasons in the comment there | - | - | EHCI, interim xHCI; xHCI98's core | Already here for the first two; not wanted as a change of the third (the default is xHCI98's choice, and the setting reaches 160) |
| I10 | A success event with bytes left taken as a short packet (`src/core/xhci.c`, `fifo_event`; WINUSB 1.4 (its NT line, as it stood at 1.3) already) | The interim xHCI makes it `CC_SHORT_PACKET`; xHCI98's `xhci_xfer.c`, from 2272 | - | - | xHCI | Already here |
| I11 | An xHCI ring's segment never crosses 64 KB (W1); a command refused on a lost controller (W2) | Interim segments are 4,096-byte blocks, xHCI98's are asserted within 64 KB (`candidate/xhci98/xhci.h:1122-1135`; the crossing rule at 961 and 3018); commands refused on a removed or failed controller | - | - | xHCI | Already here |
| I12 | TD Size counted from the bytes after the TRB (`src/core/xhci.c`, `put_td`, 407 to 409) | Counted from the whole packets sent so far (`XhciSubmit`, citing xHCI 1.2, section 4.11.2.4), which differs where a piece is not a multiple of the packet size | - | - | xHCI | Not wanted: the core's is the specification's |
| I13 | The first TRB of a TD handed over last (`ring_put_h`) | `RingPutEx` with its hold and `RingRelease` (`hcxhci.c`) | - | - | xHCI | Already here |
| I14 | A shared PCI line used, a line given up after more than 1,000 unclaimed interrupts in 250 ms (W4) | The hosts' handlers; record 0052's watchdog counts claimed ones | - | - | The hosts | Belongs to rdc-usb-dos and rdc-usb-windows' VxD |
| I15 | The DOS core's controllers kept, polled, until the Windows 3.x VxD takes them, then freed untouched (W5) | Record 0043's hand-back points; kept controllers of records 0016 and 0018 | - | - | The hosts | Belongs to rdc-usb-dos; a core entry that frees a controller without touching it would be its own record if asked |
| I16 | EHCI's interrupt claim by `USBINTR` (F3) | Record 0012 | - | - | EHCI | Already here; WINUSB's `src/core` still claims the others (W6) |
| I17 | UHCI's PIRQ enable at every start (F2) | Record 0049, section 5.1 | - | - | UHCI | Not wanted |
| I18 | Controller drivers registered at run time, a type with none refused at start (F7) | `src/common/usbdisc.c` names the four tables; a build stubs one | Builds with some cores | Low | Common | Not wanted unless a host asks; `usbdisc.c` waits on `wt/irqbuild` in any case |
| I19 | The ranked `Match`, the quirk attach, the device-reset hooks of the class table (F6) | Class and subclass in table order; rdc-usb-class-drivers' cores export reset functions of their own | For rdc-usb-class-drivers | Medium | Common | Needs a design record if rdc-usb-class-drivers asks; its reset hooks are the useful part |
| I20 | Detach order after a failed enumeration (F8); names, log prefix, split-driver imports, the harness (F9 to F12) | Nothing is bound before `Enumerate` succeeds | - | - | - | Not wanted |
| I21 | A bulk source and sink device model for QEMU with a set link rate, which shows a host that queues one transfer at a time losing its turnaround (`src/tests/qemu/dev-bulkperf.c`; its header names its author and GPL-2.0-or-later) | The harness has no such device | A measure for I2 | None to the cores: a patch of an emulator, outside this repository | EHCI, xHCI | Not wanted here as a file; named in I2's record as a tool a reading may use |

## 3. Verdicts on F1 to F12 and W1 to W7

F1: I3. F2: I17. F3: I16. F4 and W7: no change. F5: I2. F6: I19, and I4 of it. F7: I18. F8 to F12: I20. W1 and W2: I11. W3: I2, I7, I8 and I9. W4: I14. W5: I15. W6: rdc-usb-dos.

## 4. What is waiting, described

### 4.1 I1, the control data stage (waiting on `wt/irqbuild`, which changes `hcehci.c`, `hcohci.c` and their tests)

Written here from the specifications; none of WINUSB's text. Replaced by design record 0055, which is the record task 3.35 asked for; kept as history.

- **EHCI.** `EHCI_CTL_TDS` from 4 to 6: SETUP, up to four data qTDs and STATUS. The data stage cut as the bulk path cuts it: each qTD but the last the whole packets within `5000h` less the offset in its page (the longest stage, 65,535 bytes, needs at most four at every offset and packet size of 8 to 64, worked by a loop over them); a transfer that does not fit is refused (`USB_ERR_PARAM`) before anything is written to the queue head. The toggle of the first 1, of each next flipped when the one before held an odd number of packets (EHCI 1.0, section 3.6: the control queue head takes it from the qTD). Every data qTD's Alternate Next the STATUS qTD. `DataTd` becomes a first and a count: `CheckQh` sums `actual` over the data qTDs and, after a short one, passes over those still active up to the STATUS. A short control OUT does not occur. What reads `DataTd` and `NTd` elsewhere is read first.
- **OHCI** (question 441, superseded by record 0055's question 450: OHCI splits, in parts of one data TD, rounding on, so that no short packet halts; what follows is the decision as it was): a data stage that one TD cannot hold (`2000h` less the offset in its page) refused with `USB_ERR_PARAM` before anything is queued. Splitting it would need the stage's STATUS kept back when a TD in the middle ends short, since a short packet in a TD without buffer rounding halts the ED and one with it goes on to the next data TD.
- **UHCI, xHCI.** No change.
- **Tests.** The register models of `tests/host`: EHCI control IN and OUT of 20,480 bytes at offsets 0 and 64, 20,481, 32,768 and 65,472 bytes, a short packet and a stall in each qTD; no qTD asking for more than `5000h` less its offset, checked over every offset and the lengths about each edge; `MaxPacket` 8 and 64. OHCI the refusal at one byte past the edge and the transfer at it.
- **Until then** a host keeps its own control transfers on EHCI to 16,384 bytes (section 6).

### 4.2 I2 and I6, EHCI queueing: what its record must answer

1. **The order of the last write.** WINUSB's activation of the old dummy is a plain store after plain stores to memory not declared volatile (`RingSubmit`), which a compiler may move. Here it needs an ordering the record names for every compiler built.
2. **Room.** The ring keeps one qTD for the dummy, so a pipe holds one fewer: an interrupt pipe's qTDs (three here since record 0045, two in WINUSB) and the zero-length packet's are counted with the dummy; a transfer that fitted before must still fit.
3. **The halt.** `RingCheck` ends the transfers behind a halted one with `USB_ERR_IO`; record 0023's report (`UsbTtClearReport`) and its hold (`USB_TT_DEFERRED`, whose rule is that only a queue that is empty or already deferred is deferred) must be fitted, and I6's status chosen for the interim xHCI too.
4. **Cancel.** Records 0016, 0036 and 0038 keep a pipe's transfer when an unlink is not answered; a queue keeps them all, in order.
5. **`StopTd`.** The alternate next of an IN transfer becomes the new dummy instead of `StopTd`; the qTDs a short packet skips stay active in their slots until reused, so a slot that becomes the dummy is made inactive before any link reaches it.
6. **Sleep.** Record 0042 keeps transfers in memory over a suspend; the queue's links with them.
7. **The hosts.** `Hc->QueueOk` 1 on EHCI turns on what rdc-usb-class-drivers and the hosts do with it today for xHCI (UAS's condition there, `rdcuclac.c`, also asks for SuperSpeed), so each is read first.

## 5. A second candidate arrival, file by file

The maintainers allow one where it is easier; their answer for `src/nt` is that `candidate/usbnt` stays at WINUSB 1.4 (its NT line, as it stood at 1.3) and 1.4's changes come one by one (question 381). Judged again with the files in hand:

| File of WINUSB 1.4-pre | Worth arriving as a second candidate? |
|---|---|
| `src/nt/src/hcuhci.c`, `hcohci.c`, `hcxhci.c` | No: the interrupt switch alone, which record 0052 writes otherwise |
| `src/nt/src/hcehci.c` | No: the interrupt switch and its claim, and for the rest one feature (I2) that meets seven records' code here; its text is easier read beside the record than carried in a second copy |
| `src/nt/src/usbcore.c`, `winusbnt.h`, `usbhub.c`, `usbutil.c`, `usbos.h`, `dmapool.c` | No: the class table, which exists here in another form; `usbcls.c` beside it states GPL-2.0-only |
| `src/nt/harness/*`, `src/nt/test/*` of the three controllers | No: no change of substance (F12) |
| `src/core/ehci.c` | No for the cores. Its allocation of qTDs for each transfer, with the dummy, is the other form of I2 and is cited there |
| `src/core/xhci.c` | No: the xHCI core starts from xHCI98, and the interim core from WINUSB 1.4 queues already |
| `src/core/ohci.c`, `usb.c`, `uhci.c`, `hub.c` | No: a flag, the host policy of section 6, and no change |
| `src/nt/src/ntirq.c` | No: host code; record 0052's section 11 cites it as facts |

So none now (question 442). If I2's record finds WINUSB's text the better start, it is one group of functions of `hcehci.c`, taken by that record under the rules of `legal-provenance.md`, not a candidate.

**On what basis text could come.** `legal-provenance.md` records the author's permission as the maintainers report it, its copies read (WINUSB 1.2 and WINUSB 1.4 (its NT line, as it stood at 1.3)), and the later answer that code may arrive from WINUSB 1.4-pre (question 381); it lists as still to be added whether the permission names the Mozilla Public License 2.0. The snapshot's `LICENSE` is the GPL-3 text and the maintainers state GPL-2.0-or-later; both stand there. This study copies no text, and record 0054's patch is written from behaviour.

## 6. For the other repositories

Read as hunks of WINUSB's difference; whether the counterpart has it was not checked unless the entry says so. For a later study in each.

**rdc-usb-windows**

- Control transfers above 16,384 bytes on its EHCI driver: refused or cut until I1 is built (`src/wdm/ehci/usbdi.c:755`, read at `8e2a026`).
- `usbdi.c`: bulk and interrupt requests of a client on the wire together where `QueueOk`, pieces of one request kept together (`PipeRoom`, 365); requests aborted because another was cancelled started again in order (419 to 433); no copy of a client's buffer whose pages are all below 4 GB (`ZeroCopy`, 849). Its own `src/wdm/ehci/usbdi.c` is at one request a pipe (385, read at `8e2a026`).
- `usbdi.c`, `Plan` and `CdcDataFollows` (2474): a device whose descriptor names a class given whole on Windows 2000; a CDC communications interface and its data interface one function.
- `wdmmain.c`, `HcConnectIrq`: the interrupt from the translated resources, read by address arithmetic because GCC takes `List[1]` as one element. `ntirq.c`: the watchdog (record 0052). `ntmain.c`: interrupts on by default.
- `usbmsc.c`, `SynthSigPatch`: a disk signature shown, never written, for a medium with an MBR and none, so that Windows 2000 and XP mount a fixed disk's partitions (with rdc-usb-class-drivers).
- `ntos.c`, `OsReadFile`; `ntcli.c`, interface version 3 (queued asynchronous and isochronous transfers, the pipes of every interface, the buffer kept between transfers; read in part); `wdmbus.c`, `wdmtree.c`, `wdmflt.c`, `ntinput.c` (not judged).
- `src/core/usbwdm.c` and `src/vxd/pnpusb.c` (`wdm_pages`): the Windows 98 and ME bridge with the caller's pages, requests kept in order behind one in pieces, its table allocated when first used.
- `src/vxd/platvxd.c`, `calibrate_tsc` and `pit_tsc_10ms`: the calibration's waits for the VMM's clock bounded, with PIT channel 2 as the fallback; the PS/2 keyboard's LEDs no longer written behind VKD; a PCI device that shares an emulated card's line named in the log.

**rdc-usb-dos**

- W1 to W6; `usb.c`, `usb_irq_setup` and `usb_irq` (shared lines, the count by time); `usb_quiesce`, `usb_forget` and `corent.c`'s use of them; `usb_settle` again where a BIOS drive is on USB; `blk.c`: a BIOS disk plugged in again (its DPBs marked), a clone of a BIOS disk not taken for it, partitions of other file systems; `usbgen.c` (transfers for programs, with read-ahead; its head read); `src/dos/wuboot*.asm` (starting from a USB disk), `winstor.asm` and `platdos.c` (not judged).
- `src/vxd/platvxd.c`: the Windows 3.x VxD taking over at Sys_Critical_Init when started from a USB disk, its stop at Sys_Critical_Exit, and FastDisk for a USB BIOS drive.
- I12 (the TD Size) and W6 (the EHCI claim) are WINUSB's, where rdc-usb-dos rests on it.

**rdc-usb-class-drivers** (its record 0014 has read WINUSB again already; not read here)

- I19, the reset hooks and the ranking; `src/core/msc.c`, SYNCHRONIZE CACHE: any refusal but a departed device's taken as no write cache; `usbaudio.c`, `uaquirk.h`, `uavnd.h`, `uaudio.c`, `usbvideo.c`, `usbhid.c`, `hidparse.c`, `ptp.c`, `serchip.h`, `ntserial.c`, `userial.c`, `rtsxusb.c` (not judged; the serial files and `usbcls.c` state GPL-2.0-only, and parts name Linux as their source).

## 7. Files read beyond the earlier table

| File | SHA-256 |
|---|---|
| `src/core/usb.h` | `398208b6c3f0f79438d08934d14012a6b2088b90d7810e734a0af83dc18acd66` |
| `src/core/hub.c` (compared only) | `103071ff037a4aeded500e58a6c437a558322a1f1abc41f85cbc7d42148ef1a6` |
| `src/core/usbwdm.c` | `2eed3f050dbd671b47fb30a96bc420a5c0ea89ea3d76510230613de78ea4d6a4` |
| `src/core/usbgen.c` (its head) | `aa8629322814494a53f0a0fbd9760461c3890ae5dddd0aec065c609917f77c9e` |
| `src/core/msc.c` | `9c48b78d418fc5331054ffc476580d8ff703f41c56ff595791271fce3c507714` |
| `src/core/corent.c` (in part) | `6d0ab0c429b50406c5ac850786128c04b52cd587d2f26f45c62c55e431af591b` |
| `src/core/blk.c` | `a0c373b5fe0856aa5940b43e5cf15625f5dae6f0e5f06f46fa98dba84c254c19` |
| `src/nt/src/usbdi.c` | `f3a5fb43ebaee4361449ea809d1e299f3049785162a2fda62a875fd89a738043` |
| `src/nt/src/ntmain.c` | `f1d9c7189356ac2e04f1692ebc1e7b4e9013a1e0782289b33584451621afa62e` |
| `src/nt/src/ntos.c` | `0a1d86b88564e52ea0982d616292ea9a25d8cf0f9835605b3487f0cddd2db714` |
| `src/nt/src/ntcli.c` (in part) | `f72b2af8b4ea0a122c4e4bee05e6929ddd1cc0cdba0265ad1adc8887783814f2` |
| `src/nt/src/usbmsc.c` | `495758339f9777e0825abf49a2bb7420f41ad75b9246448b61517cc3c38ed799` |
| `src/nt/src/usbsleep.h` | `a3e67d561810b84dbfefc8e0bcedd6cb8329f2774ed973fb6d14d5c041b8ad6b` |
| `src/nt/src/wdmmain.c` | `fc513a4dd52abf9320f6dd15d6585c5be4867defa5729747ba0126e916281c6b` |
| `src/nt/src/wdmbus.c` (in part) | `69646039d01ee40214768ce5eaf926cd9df060595cb46cfdd860c53683d96922` |
| `src/nt/src/tbt.c` | `957fbbdf84b751f798f166f1168053be50fe5e0ec67f36ad70bd812e9f64b330` |
| `src/nt/src/pcireloc.c` (compared only) | `397ee4ca6780515d3b71fb5648567fc0e9defbc0b69578e54ac21a757438941d` |
| `src/vxd/platvxd.c` | `afb3af6d186087f304cbdada994c013d70381ca426dfe39fa324df5ab69685df` |
| `src/vxd/pnpusb.c` (in part) | `40f96cd924be7f3a6fc9a52f8057248d3677dcee527fe35a79f9c40bf5a0ddc2` |
| `src/tests/qemu/dev-bulkperf.c` (its head) | `0891c4df777f2762c5d09c378c0903934c7d04d0e248db06a3af0b862b2b3874` |

## 8. Questions

Decided under the maintainers' standing instruction (maintainers: "If agent raises a question or you need to make a decision, you may take the recommended option and consult [an independent review] with it."), the recommended option of each, an independent review agreeing.

- **441. OHCI's control data above one TD** (section 4.1): (a) refused (`USB_ERR_PARAM`) until a host submits one, EHCI's split built alone (recommended: the one host that submits its own control transfers drives EHCI only, and the short packet in the middle of an OHCI stage is the harder half); (b) both split. Decided as (a). Superseded by record 0055's question 450, (b), the decision and its review left as they were.
- **442. A second candidate arrival** (section 5): (a) none now (recommended); (b) `hcehci.c` beside `candidate/usbnt`'s; (c) all of `src/nt/src`'s controller and shared files. Decided as (a).
- **443. The order of what needs records** (section 2): (a) I1 first, after `wt/irqbuild`; then I2 with I6, after it; I7 after a reading; I5 and I19 when asked (recommended: I1 is the one fix); (b) I2 first, for throughput. Decided as (a).

## 9. The known issues of the code from WINUSB, read in WINUSB 1.4-pre

The maintainers asked, of issues in code that came from WINUSB, whether the new WINUSB has solved them (maintainers: "If the old winusb has issues, do also check the new winusb has solved that"). The design records, `docs/issues/`, the roadmap's open lines and the test records of this repository at `bdb6a93` were searched for a defect, gap or limit of code that came from WINUSB 1.2 or from WINUSB 1.4 (its NT line, as it stood at 1.3), as `legal-provenance.md` and the arrival manifests place it; the same function was then read in WINUSB 1.4-pre. Sections 1 to 6 are extended here, not repeated. Nothing was run; every "solved" is read in the source.

The list covers `src/uhci`, `src/ohci`, `src/ehci`, `src/xhci-interim` and `src/common` (the NT line at 1.3), and `hostlib/vxd`'s `rdcvsvc.asm` and `rdcvcom.c` (WINUSB 1.2) with the helpers beside them. Left out: xHCI98's code (`candidate/xhci98`, `src/usb4`, `rdcuqual`, whose `rdcuqual-stated-limits.md` is the one open issue of `docs/issues/`) and what was first written here.

Files without a folder are those of `src/nt/src`; the SHA-256 of each is in section 9.4. "State" is WINUSB 1.4-pre's; "already here" means that the record named closes it in this repository.

### 9.1 The controller cores

| # | Issue here (record) | WINUSB 1.4-pre: file, function (line) | State | Its fix and ours | Verdict |
|---|---|---|---|---|---|
| K1 | The EHCI handler claims Port Change, Frame List Rollover and Interrupt on Async Advance, which `USBINTR` does not enable (0012) | `hcehci.c`, `EhciInterrupt` (1292 to 1297): claims an enabled cause only | Partly | The claim is right (EHCI 1.0, sections 2.3.2 and 2.3.3). When it claims it still acknowledges Port Change and Frame List Rollover, which record 0012 does not | Already here |
| K2 | The UHCI handler claims the transaction causes with interrupts off (0012) | `hcuhci.c`, `UhciInterrupt` (834): unchanged | Not solved | - | Already here |
| K3 | The interim xHCI handler claims `USBSTS.EINT` and HSE, not `IMAN.IP` (0012; xHCI 1.2, section 4.17.2) | `hcxhci.c`, `XhciInterrupt` (1595): unchanged | Not solved | - | Already here |
| K4 | A controller that reads all ones is polled, and logged, for ever (0012) | `UhciPoll` (797), `OhciPoll` (904), `EhciPoll` (1256), `XhciPoll` (1547): no test of all ones | Not solved | `src/core/xhci.c`, `command` (244), alone refuses a command on a lost controller (W2) | Already here |
| K5 | A fatal controller error is logged and nothing else: the transfers never end (0018; 0019's G2) | `UhciPoll` (812 to 820), `OhciPoll` (913 to 919), `EhciPoll` (1271 to 1280): the same; `XhciPoll` reads no `USBSTS` | Not solved | With interrupts on, its default now, the UHCI, OHCI and EHCI handlers acknowledge the error and the poll, which looks only with interrupts off, never logs it: less than 1.3 did by default | Already here |
| K6 | An unanswered EHCI doorbell, and a stop whose halt is not seen, taken as success; memory the controller may reach given back (0015, 0016, 0044) | `hcehci.c`, `AsyncWaitAdvance` (165 to 182) returns nothing; `EhciStop` (448) drops the halt's result; `EhciRelease` (1370), `UhciRelease` (909), `OhciRelease` (1024), `XhciRelease` (1782) refuse with `USB_ERR_IO` and keep no mark | Not solved | Its queue (I2) widens it: `EhciCancel` (1325 to 1331) resets the ring, rewriting the qTD the controller may be in. `src/core/ehci.c` frees the qTDs after at most 50 ms whatever the answer (`doorbell`, 70; `ehci_cancel`) | Already here; item 4 of section 4.2 |
| K7 | Transfers on client pages of a removed EHCI end while the controller may still write them (0018, 0036, 0038) | `usbcore.c`, `UsbCancelPipe` (258): ends what is left as aborted, no fence | Not solved | - | Already here |
| K8 | The EHCI hand-off clears every SMI enable, so the BIOS cannot take the controller back (0017) | `hcehci.c`, `EhciHandoff` (313): unchanged. `src/core/ehci.c`, `legacy_handoff` (588): bit 13 kept, the status bits cleared | Not solved in the NT line; right in WINUSB's own core, in 1.2 already | EHCI 1.0, section 2.1.8; record 0017 is the same rule | Already here |
| K9 | The OHCI take-over disables `MasterInterruptEnable` before it asks the SMM driver, so no SMI is raised (0010, part B) | `hcohci.c`, `OhciStart` (227): unchanged. `src/core/ohci.c`, `ohci_handoff` (498): enables `OwnershipChange` and leaves the master enable | Not solved in the NT line; right in WINUSB's own core, in 1.2 already | OpenHCI 1.0a, section 5.1.1.3.3; record 0010 has the same order, and disables the master enable and reads it back afterwards | Already here |
| K10 | Stalls inside one call: the doorbell's and the port reset's 20 ms (0010, part A) | `AsyncWaitAdvance` (179), `EhciPortReset` (530): unchanged | Not solved | - | Already here |
| K11 | The OHCI done queue acknowledged, not walked, so a TD is reused that the controller still links (0009, question 6; 0024) | `hcohci.c`, `AckDone` (896), `OhciInterrupt` (960), `OhciSubmit` (776): unchanged | Not solved | - | Already here |
| K12 | An OHCI cancel loses the toggle of a part-done TD (0029) | `OhciCancel` (966), `EdSkipRest` (840): unchanged. `src/core/ohci.c`, `ed_flush` (180): keeps the ED's carry alone, the same loss | Not solved in either | OpenHCI 1.0a, section 4.3.1.3.4 | Already here |
| K13 | QEMU's OHCI stops at a large OUT (0009; the harness's `ohci-out-unlimited`) | `OhciSubmit` (793 to 813): unchanged | Not solved | The limit is the emulator's; the opt-in packet budget stays | Already here |
| K14 | Every interrupt endpoint polled every frame; EHCI S-mask in microframe 0 and `Mult` ignored (0021) | `EdLink` (148), `OhciStart` (272 to 276), `EhciStart` (406), `QhSetEndpoint` (271 to 280): unchanged. `src/core/ehci.c`, `qh_setup` (112): `Mult` honoured at high speed, in 1.2 already; the period not | Not solved; `Mult` right in WINUSB's own core | EHCI 1.0, section 3.6.2 | Already here |
| K15 | No bandwidth budget; the start-split always in microframe 0 (0022) | `QhSetEndpoint` (276 to 279); `src/core/ehci.c` (126 to 127): unchanged | Not solved | - | Already here |
| K16 | Clear TT Buffer never sent (0023) | The request is used in neither tree | Not solved | - | Already here |
| K17 | Multiple transaction translators not used (0046) | `usbhub.c`, `HubAttach` (182): `HubMtt` 0; `src/core/hub.c` (140): the same text as 1.2 | Not solved | - | Already here |
| K18 | No zero-length packet after an OUT of whole packets (0045) | None in the submit of any of the four files | Not solved | - | Already here |
| K19 | EHCI suspend and resume; `CONFIGFLAG` cleared at the stop of a controller with no companions (0040, 0042) | `EhciStop` (457): cleared always; a controller's sleep is a stop and a start with the devices' configuration put back (`usbsleep.h`, `UsbPortPoll`'s comment at 1409) | Not solved | Record 0042 suspends where the controller keeps its state | Already here |
| K20 | A control data stage above one qTD or one TD (I1; task 3.35) | Solved in `src/core/ehci.c` alone (section 2, I1); `OhciSubmit` (789) one TD, `XhciSubmit` (1364) one TRB, unchanged | Partly | As I1. The xHCI stage's 64 KB line (0019's G7) is closed here | Design record: 0055, on branch `wt/ctlsplit` |
| K21 | The EHCI chip workarounds and the BIOS hand-back, from WINUSB 1.2 (0020, 0043) | `src/core/ehci.c`, `ohci.c`, `uhci.c`: those functions as in 1.2 (F4); none of them in the NT line | Not applicable: no defect is recorded of them | - | No change |
| K22 | Interim xHCI, G1: no command abort after a time-out (0019) | `XhciCommand` (392 to 398): unchanged; `src/core/xhci.c`, `command` (257): returns, nothing aborted | Not solved in either | xHCI 1.2, section 4.6.1.2 | Already here |
| K23 | Interim xHCI, G3: `ERDP` written only after the drain (0011) | `XhciPoll` (1589): unchanged, 256 events; `src/core/xhci.c` (from 226) after its drain too, with 1,024 | Not solved | A larger ring only moves the edge | Not wanted: `src/xhci`'s (0011, section 5) |
| K24 | G4 and G6: every SuperSpeedPlus device as speed id 4; BSR never used (0011) | `XhciSpeedId` (419), `XhciDevSetAddress` (1030): unchanged | Not solved | - | Not wanted: `src/xhci`'s |
| K25 | G5: `PAGESIZE` not read (0019) | `XhciStart` (707 to 723): unchanged; `src/core/xhci.c` names the register and does not read it | Not solved in either | xHCI 1.2, sections 4.20 and 5.4.3 | Already here |
| K26 | G8 and G11: no Save and Restore State; a fixed command time-out of 2,000 ms (0011) | Unchanged | Not solved | - | Not wanted: `src/xhci`'s |
| K27 | G9 and G10: no Intel port routing; a register BAR above 4 GB skips the controller (0011, left out here by decision) | `usbcore.c`, `IntelRouteToXhci` (1515), `pcireloc.c`: as 1.3 | Solved there as in 1.3; nothing new | Its default of SuperSpeed only on 2000 and XP (1518) and the reason in the comment above it are a fact for rdc-usb-windows' question 502 | Not wanted here |
| K28 | A controller the firmware left running, reset without its halt seen (0013) | `XhciStart` (648 to 650): the halt asked for and its result dropped; no wait before the reset | Not solved | `src/core/xhci.c` writes `ERDP` again at every 64th poll for a BIOS that still polls (comment at 224), as 1.2 | Already here |

### 9.2 The common code and the VxD helpers

| # | Issue here (record) | WINUSB 1.4-pre: file, function (line) | State | Its fix and ours | Verdict |
|---|---|---|---|---|---|
| K29 | The wait of a synchronous transfer after its time-out and cancel has no bound (named as a candidate in rdc-usb-windows issue 0016) | `usbcore.c`, `XferSync` (326 to 333): the same loop | Not solved | Right as long as a cancel ends the transfer; a transfer kept (0016, 0036) breaks it, which 1.4-pre has no notion of | Design record, only if that issue's reading finds a thread there |
| K30 | `UsbCancelPipe` aborts the whole pipe and gives a count of 0 (I5; rdc-usb-windows' record 0021, E3, on its branch) | `usbcore.c` (269 to 271): unchanged. `src/core/xhci.c`, `fifo_cancel`, and `src/core/ehci.c`, `ehci_cancel`: one transfer taken off | Partly, in WINUSB's own core: one transfer; its count is still not given | As I5 | Design record (I5), when asked |
| K31 | A class table added twice (I4) | `usbcore.c`, `UsbRegisterClass` | Solved | Right | Already here (0054) |
| K32 | `UsbResetDevice` restores no configuration or setting (0046, section 1); `UsbShutdown` says nothing of a controller kept (0044) | `usbcore.c` (575, 2452): unchanged; the class table's reset hooks (I19) let each class restore its own | Partly | The hooks are the right place: what to restore is the class's knowledge | I19, when asked |
| K33 | The scan of every PCI bus (0010, A.1), a function kept from the core (0014), one lock for every controller and the other rows U1 to U20 of record 0008 | `usbcore.c`, `UsbInit` (2146): unchanged; the seam the same but for `OsReadFile` | Not solved | - | Design: the contract (Phase 2) |
| K34 | `hostlib/vxd`, task 8.5: a wait may end early when the count is stale as it begins, "and no second clock is read here" | `src/vxd/platvxd.c`, `plat_ms` (114): the processor's time stamp counter once calibrated, which runs with interrupts off; `calibrate_tsc` (648): against the VMM's clock over 50 ms, both waits now bounded, with PIT channel 2 (`pit_tsc_10ms`, 629) where that clock does not move | Solved for that cause, in 1.2 already; 1.4-pre's own part is the bound and the second measure | Right in kind, not as it stands: it needs a processor with the counter (WINUSB's manual asks for a Pentium; `cpu_features` is not called here); a rate that changes after the calibration makes every wait wrong; where neither measure works it takes 100 MHz; and port 61h and PIT channel 2 are reprogrammed under whatever holds the speaker | **Design record**: candidate 1 below |
| K35 | `rdcvsvc.asm` and `rdcvcom.c`, from `vxdent.asm` and `plat_putc` | `plat_putc` (98 to 108) the same text as 1.2; `vxdent.asm`'s differences touch no line taken | Not applicable: no defect is recorded of them | - | No change |
| K36 | Two readings the emulator did not allow: a hub's `device_del` on a UHCI companion (0010, part C), a split transfer made to fail (0023, "Not read") | Its status file names no such reading | Not applicable | The emulator's | No change |

### 9.3 Candidates, in order of value

None is a patch now. Of what is open here, WINUSB 1.4-pre (as 1.2) answers one that was not known (K34) and, in part, three known from section 2 (K20, K30, K32); every other row is closed here already or is not solved there.

1. **K34, task 8.5: a second clock for the VxD helpers' waits.** A design record of its own, written from the processor's and the 8254's documents and none of WINUSB's text: the counter only where CPUID reports it, calibrated by a bounded wait against the system's count, used to tell that a count is stale and never as the only clock, so that a machine without it, or one whose rate changes, keeps today's behaviour. Tests on the fakes: the counter running while VTD's count is held, its rate halved half-way, no counter.
2. **K20, then K6 within I2's record, K30 and K32,** in question 443's order, which this reading does not change.
3. **K29,** only if a thread is found there.

What it gives beside candidates: K1, K5 and K6 are weaknesses of the new text, so the answer of section 5, no second arrival, stands; and K8, K9 and K14 show that WINUSB's own core had right in 1.2 what its NT line, the base here, still has wrong, so a defect found in the base is to be looked for in both trees.

### 9.4 Files read for this section

| File of WINUSB 1.4-pre | SHA-256 |
|---|---|
| `src/nt/src/hcuhci.c` | `69154e16286617c3e8be702e57f138856fe4ebcf4b98b0be556084bd49a7ba13` |
| `src/nt/src/hcohci.c` | `1738edd9d5021bf3c4e1e355a91210ae00ba3f38e09cf9b4b6d3164e3aec5920` |
| `src/nt/src/hcehci.c` | `9a0a22c8ee2f5b0e652323254fc55ab1405034fbf9d639330f8fd9d3c64940ef` |
| `src/nt/src/hcxhci.c` | `da72cadfaaa42689dd9512b0534d75c2e55d17fbde2d2e5aee8e60fc6ac15784` |
| `src/nt/src/usbcore.c` | `92e0cac5dd3257e11d874dde074620d1eb092773315bea0e6868d4528734f668` |
| `src/nt/src/usbhub.c` | `ea91480592a359be2812d6b316f3cef7b97e41bdb79eed21374420bb6a473230` |
| `src/nt/src/pcireloc.c` (compared only) | `397ee4ca6780515d3b71fb5648567fc0e9defbc0b69578e54ac21a757438941d` |
| `src/nt/src/usbsleep.h` (as section 7) | `a3e67d561810b84dbfefc8e0bcedd6cb8329f2774ed973fb6d14d5c041b8ad6b` |
| `src/core/ehci.c` | `8d71b68b82491a7781374a94b9e7587572051984fc51e77dac82711789ea95db` |
| `src/core/xhci.c` | `804f0298e8b5555ac3ad148a5ba83d33d6e231b55217149405d292d21bee4192` |
| `src/core/ohci.c` | `f7e1cef445c192ee90d9cf6af77da2657e698ce1fbe44da1dc6028447c6c586b` |
| `src/core/uhci.c` (compared only) | `b44b53fce306bdf3b58877ac10caf2353f2690a9da5d30a38fb90096104c52eb` |
| `src/core/hub.c` (compared only) | `103071ff037a4aeded500e58a6c437a558322a1f1abc41f85cbc7d42148ef1a6` |
| `src/vxd/platvxd.c` | `afb3af6d186087f304cbdada994c013d70381ca426dfe39fa324df5ab69685df` |
| `src/vxd/vxdent.asm` (its differences) | `be73461f261fad904b90827886b7496f52c6c60722561b4f310a310f6a70e840` |

The specifications' sections are those the named records cite; none was read again for this section.
