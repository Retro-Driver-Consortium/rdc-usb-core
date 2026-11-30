# 0015 - The interim xHCI core never reports as stopped a controller whose halt it has not seen

**Status: Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). The blanket agreement for existing records applies (roadmap, "Decided").** It changes the behaviour of `src/xhci-interim/hcxhci.c` by regions of `scripts/arrival-usbnt/permitted-src.json` with their reasons, as records 0012 and 0013 do, and the interim seam's header `src/include/usbnt.h` and `src/common/usbdisc.c` by edits of `scripts/arrival-usbnt/ranges.json`; `candidate/usbnt` keeps WINUSB 1.4's text unchanged. It is a fix within the rule for the interim core (record 0011, section 5, "What the interim core receives": hangs, interrupt storms or data loss found by work already happening), found by a reading of record 0013's code.

## What this record is

A finding, read here against the code and the hosts, and its fix: the interim xHCI core's stop (`XhciStop`) ignores whether its halt was seen and marks the controller stopped. A controller that has not halted may still read and write the memory the core gave it (its device context base address array, its command and event rings, its scratchpad pages, the endpoint rings and the contexts of each slot), and through them client buffers; a host that frees or reuses that memory after the stop corrupts whatever is put there next.

**What changes.**

- **The stop** clears Run/Stop and the interrupt enable and waits for HCHalted up to 100 ms (the start's halt bound, record 0013), not 50 ms. Not seen, or the controller reading all ones, or already marked removed: the controller's memory is marked kept (`Hc->DmaKept`), one line is logged, nothing more is written to it, and `Running` is cleared as before, so that no poll, interrupt or command touches it again.
- **The start's failure after Run/Stop is set** ("controller did not start"): Run/Stop is now cleared and the halt waited for as the stop does, with the same mark when it is not seen. WINUSB 1.4 returned with Run/Stop set and the controller holding the core's rings.
- **The release** (`XhciRelease`) refuses a kept controller with a status of its own, `USB_ERR_DMAKEPT`, and marks it kept when its own read of `USBSTS` does not show HCHalted; it frees nothing then, now and at any later call.
- **The interim seam** (`usbnt.h`) gains the status `USB_ERR_DMAKEPT` (-10), the field `USB_HC.DmaKept` (one byte of the existing padding, `Pad3`, so no other field moves), and `UsbShutdown` returns a status: `USB_ERR_DMAKEPT` when any controller is kept, else `USB_OK`. The header says what a host must do with it (section 4).

**What stays.** The halt and the 220 ms wait of record 0013 before every reset; `HCD_OPS` (each core's `Stop` stays `void`, so the UHCI, OHCI and EHCI cores and every host's own table compile unchanged); the services of the seam (`usbos.h`, its scope frozen); `rdcuhost.h`'s declarations; `WaitOp`'s stalls (section 5); the other cores; `candidate/usbnt` and the mirror.

**What it does not decide.** How a host keeps or fences memory past its own life (section 4, the hosts' changes, each in its own repository); the xHCI core proper (`src/xhci`), whose stop is record 0006's `RdcuCtlStop` with `RdcuSvcDmaKeep`, already written that way.

Line numbers are those of `src/` at rdc-usb-core `fdc97bd` unless WINUSB 1.4's are named ("USBNT", `src/` of WINUSB 1.4 (its NT line, as it stood at 1.3) at `bf571d257a2d3527edfa154f171f9290072ec799`, as `candidate/usbnt` holds it).

### What was read

- rdc-usb-core at `fdc97bd`: `src/xhci-interim/hcxhci.c`, `WaitOp` (221-238), `XhciStart` (629-840), `XhciStop` (842-855), `XhciDevFree` and `SlotFree` (1036-1054, 1139-1153), `XhciPoll` (1616-1686), `XhciInterrupt` (1688-1719), `XhciRelease` (1880-1904); `src/include/usbnt.h` (`HCD_OPS`, 257-278; `USB_HC`, 285-313; the core API, 323-330); `src/common/usbdisc.c` (`StartType`, 107-121; `UsbShutdown`, 186-205); `src/common/usbxfer.c` (`UsbReleaseController`, 160-171); `src/common/usbenum.c` (`DevRelease`, `UsbDevDetach`); `src/include/rdcuhost.h` (`RdcuSvcDmaFree`, `RdcuSvcDmaKeep`, `RdcuCtlStop`, `RdcuCtlRelease`); records 0006 (choice 8, "Teardown guarantees"; the row of `dma_keep`), 0011, 0012 and 0013.
- The hosts, read and not changed, each at the commit of its checkout, each pinning the core at `fdc97bd` (their `core.commit`): rdc-usb-windows at `7b5bec9`, `src/nt/ntmain.c` (`StopAll`, 271-336; `ShutdownStop`, 338-363; `DriverEntry`'s idle path, 445-460), `src/nt/ntos.c` (`OsDmaFree`, `NtDmaFreeAll`, 335-378), `src/nt/SOURCES` (it builds `hcxhci.c`), `src/vxd/rdcuvxd.c` (`usb_start`, `usb_stop`, the placeholder tables, 20-30 and 480-530), `src/wdm` (searched for `hcxhci`, `UsbShutdown` and `UsbReleaseController`: none); rdc-usb-dos at `a28dba4`, `src/dos/rdcuusb.c` (the worker's start, 440-456; `rdcu_usb_shutdown`, 630-635), `src/dos/rdcutest.c` (`ent_shutdown`, 440-451), `src/dos/rdcuinit.inc` (the boot loop, 280-325; `rdcu_fail`, 788-805), `src/dos/rdcuos.c` (`OsDmaFree`, 171-195), and its record 0002, sections 2 ("dma_keep is a quarantine") and 7.3 (the restart, where a host gives up on a controller by clearing bus mastering).
- xHCI 1.2, section 5.4.1 (`USBCMD`, page 393), as record 0013 quotes it from the copy record 0012 names: Run/Stop, "The xHC shall halt within 16 ms. after software clears the Run/Stop bit"; HCRST, "Software shall not set this bit to '1' when the HCHalted (HCH) bit in the USBSTS register is a '0'". Not opened again for this record.

## 1. The finding, verified

**The code (`XhciStop`, 842-855).** For a controller not marked removed it writes `USBCMD` with Run/Stop and the interrupt enable cleared, calls `WaitOp(x, XOP_USBSTS, STS_HCH, STS_HCH, 50)` and discards its result; in every case it then sets `Running` to 0. WINUSB 1.4's text is the same (WINUSB 1.4 782-792; record 0012 added only the test of `Removed`). So the finding holds as read: a halt not seen in 50 ms, or a controller that read all ones during the wait, is reported to the shared layer exactly as a controller that halted. `Stop` returns nothing (`usbnt.h` 260) and `UsbShutdown` returns nothing (`usbnt.h` 327; `usbdisc.c` 186-205), so no host can learn it.

**What follows inside the core.** With `Running` 0, `UsbPollAll` no longer polls the controller (`usbxfer.c` 149), `XhciInterrupt` returns "not ours" (1695), and `UsbReleaseController` passes its test of `Running` (`usbxfer.c` 166-168) and calls `XhciRelease`. `XhciRelease` reads `USBSTS` itself and refuses (`USB_ERR_IO`) unless HCHalted reads set (1887), and refuses a controller marked removed (1886, record 0012). So **the core's own frees are guarded**: a host that frees only through `UsbReleaseController` frees nothing of a controller that is still running at that read. The damage is in what the core cannot see: what a host frees itself after the stop, and a controller that halts nowhere the core looks.

**A second path of the same kind: the start's failure with Run/Stop set.** `XhciStart` sets Run/Stop (820), waits 100 ms for HCHalted to clear, and on a time-out returns `USB_ERR_IO` with Run/Stop still set (821-824); the controller then holds the core's event ring, command ring and DCBAA, and may start after the bound. `StartType` leaves `Running` 0 (`usbdisc.c` 113-118). Nothing stops it: `UsbShutdown` stops only controllers with `Running` set (201-203). And `XhciRelease` frees it if `USBSTS` reads HCHalted at that moment, which is what a controller that has not yet started reads.

**Which hosts reach it** (section 6 has each host's changes):

- **NT 3.1 to 4.0** (rdc-usb-windows `src/nt`, which builds `hcxhci.c`): at unload, system shutdown and a failed start of the worker thread, `StopAll` calls `UsbShutdown`, then `UsbReleaseController` for each controller, and gives every contiguous block back to the system (`NtDmaFreeAll`) only when every release returned `USB_OK`. A controller still running at the release is kept, by `XhciRelease`'s own read; **so the stop's defect alone does not corrupt memory there.** The start's failure does: when no controller starts, `DriverEntry` calls `StopAll` (445-454); an xHCI that timed out with Run/Stop set and still reads HCHalted is released, its scratchpad pages freed to the system at once (`OsDmaFree`, `MmFreeContiguousMemory`), and then every block (`NtDmaFreeAll`), while the controller may still start on those rings.
- **DOS** (rdc-usb-dos `src/dos`): `UsbShutdown` is reached only from the failed load (`rdcu_fail`, after the boot loop saw `RDCU_TR_NOUSB`, that is, `UsbInit` started no controller), which then unlocks and frees the whole XMS block that holds the pool. No xHCI is running there by `Running`, so the stop's defect is not reached; **the start's failure is**: an xHCI that timed out with Run/Stop set is left holding rings in a block DOS hands to the next program.
- **Windows 95 VxD** (rdc-usb-windows `src/vxd`): builds UHCI only; its `XhciOps` is a placeholder that refuses to start (`NoStart`). Not reached now. When it builds the interim core, its `usb_stop` at `System_Exit` calls `UsbShutdown` and keeps its pool to the end of Windows, after which the pages go back to the memory manager: there the stop's defect would be reached.
- **WDM** (rdc-usb-windows `src/wdm`): builds xHCI98's engine from `candidate/xhci98`, not the interim core; no reference to `hcxhci.c`, `UsbShutdown` or `UsbReleaseController`. Not reached.

**Verdict.** The finding is right about the core: an unproven halt is reported as a clean stop, and no host can tell. It is narrower than stated about the hosts today: the core's own release already re-reads the halt, so the NT driver's unload keeps the memory of a controller that is still running when it releases, and the DOS driver never stops a running xHCI. The same defect has a second form that both of those hosts do reach, the start that times out with Run/Stop set, which this record fixes with it.

## 2. What the core can do, and what it cannot

- **The halt is the only stop the specification gives software** (section 5.4.1): Run/Stop cleared, HCHalted within 16 ms. The stop's bound becomes 100 ms, the start's halt bound (record 0013), six times the specified figure; the extra 50 ms is spent only on a controller that is already failing.
- **A reset is no escalation.** HCRST "shall not" be set while HCHalted is clear (section 5.4.1); record 0013 made the start refuse rather than reset such a controller, and the stop does the same. There is no other escalation in the core's register set.
- **A second write of Run/Stop cleared** would change nothing the specification describes, and is not made.
- **Fencing the controller through PCI** (clearing Bus Master Enable in its command register) is a means outside the xHCI specification. The interim seam has `OsPciWrite`, but whether to fence, when, and what a fenced controller still owes (an interrupt line, the firmware's use after the host) is the host's: rdc-usb-dos record 0002, section 7.3 proposes it for its restart path as the host's own act. It is not made by the core here, and the PCI specifications were not read for this record (question 3).
- **A controller that reads all ones** has no halt to read (record 0012). It is not proof that it stopped mastering: the function may be behind a link that failed, or its decoding disabled while bus mastering stays on. Its memory is kept like that of a controller that did not halt. A host that knows the device is physically gone (a removal reported by the system) could give it back, but none of the hosts that build the interim core learns of a physical removal (NT 3.1 to 4.0, DOS and the VxD have no Plug and Play removal path for it), so the seam gains no way to say so (question 2); record 0012 already keeps a removed controller's memory at release.

## 3. The change

### 3.1 `src/xhci-interim/hcxhci.c`

Regions of `permitted-src.json`, each with this record and its reason:

1. **Before `XhciStart`** (the blank line WINUSB 1.4 616): `XhciHaltOwn(x, where)`, the halt of a controller that holds the core's memory: `USBCMD` read; not all ones, Run/Stop and the interrupt enable cleared and HCHalted waited for up to 100 ms (`WaitOp`). Seen: `TRUE`. Not seen, or all ones before or during the wait: `Hc->DmaKept` set, one line, `FALSE`, nothing more written. The lines: `xhci: did not halt <where> (command %08x, status %08x); its memory kept` and `xhci: controller gone <where>; its memory kept`.
2. **The start's time-out with Run/Stop set** (WINUSB 1.4 762): after its line `xhci: controller did not start`, `XhciHaltOwn(x, "after it did not start")`; the start still fails with `USB_ERR_IO`.
3. **`XhciStop`** (WINUSB 1.4 789-790, record 0012's region widened to hold both records): marked removed, `DmaKept` set and `xhci: removed at the stop; its memory kept` logged, no register touched; else `XhciHaltOwn(x, "at the stop")`. `Running` cleared in every case, as before (WINUSB 1.4 791, unchanged).
4. **`XhciRelease`** (WINUSB 1.4 1773-1774, record 0012's region widened): a controller marked removed or kept: `DmaKept` set, `USB_ERR_DMAKEPT`, nothing read or freed. `Running` set: `USB_ERR_IO`, as before. `USBSTS` all ones or HCHalted clear: `DmaKept` set, `USB_ERR_DMAKEPT`. The rest unchanged.

Context of each: work, no lock held, as the stop, the start and the release already are (`UsbShutdown`, `StartType`, `UsbReleaseController`).

### 3.2 The interim seam, `src/include/usbnt.h`

Edits of `ranges.json` on WINUSB 1.4 `usbnt.h`:

- After `USB_ERR_BUSY` (WINUSB 1.4 100): `#define USB_ERR_DMAKEPT (-10)`, with its comment.
- `USB_HC.Pad3[2]` (WINUSB 1.4 303) becomes `DmaKept` and `Pad3[1]`: no other field moves, so a host built against the old header and the core against the new agree on the layout.
- `void UsbShutdown(void)` (WINUSB 1.4 323) becomes `int UsbShutdown(void)`, with the host's duty in its comment (section 4). A host that ignores the result compiles unchanged.

### 3.3 `src/common/usbdisc.c`

Edits of `ranges.json` on WINUSB 1.4 `usbcore.c` 2269-2292 (`UsbShutdown`): it returns `int`; after the stop loop's call for each controller it tests `DmaKept` of every controller, stopped now or failed at its start, and returns `USB_ERR_DMAKEPT` when any is set, else `USB_OK`.

### 3.4 Not changed, and why

- **`HCD_OPS.Stop` stays `void`.** Making it return a status would change the UHCI, OHCI and EHCI cores and every host's own table (the VxD's placeholders) for no host that needs it; the mark on `USB_HC` carries the result to the shared layer and the host.
- **The EHCI core's stop has the same shape** (`EhciStop`, `src/ehci/hcehci.c` 475-489: its halt wait's result discarded); `EhciRelease` re-reads the halt before it frees (record 0003). It is not the interim core and is not changed here; it is recorded for the maintainers (question 4).
- **`XhciDevFree` frees a slot's memory when Disable Slot fails** (1139-1153; `SlotFree`, 1036-1054), into the shared sub-pool, which gives nothing back to the system (`dmapool.c`); at a stop the devices are detached before the controllers are stopped (`UsbShutdown`). A failed Disable Slot on a controller that then does not halt leaves blocks in the sub-pool that it may still reach; they are not reused after `UsbShutdown`, since nothing allocates then, and the host keeps the pool when `UsbShutdown` says so (section 4). The order and the sub-pool's reuse during the run are record 0006's (choices 4 and 6) and are not changed here.
- **The start's other failures** return without freeing what they allocated, an inherited behaviour record 0013 left as it is; none of them leaves Run/Stop set.

## 4. What a host must do (the contract)

Written into `usbnt.h` beside `USB_ERR_DMAKEPT`, `DmaKept` and `UsbShutdown`:

- **After `UsbShutdown`**, a result of `USB_ERR_DMAKEPT` means at least one controller may still read and write memory: the host frees nothing it gave the core for DMA (`OsDmaAlloc`'s blocks, which hold the shared sub-pool too) and no client buffer it gave to a transfer of a kept controller, for the rest of the system's run; it may unmap the controller's registers, since the core reads them no more. Each controller's `DmaKept` says which.
- **`UsbReleaseController`** returns `USB_ERR_DMAKEPT` for a kept controller, now and at every later call; the host keeps that controller's `USB_HC` and every block as above.
- **A host whose memory goes back to the system when it ends** (a failed DOS load that frees its XMS block; a VxD whose pages go back at the system's exit) keeps the memory past its end where it can (an XMS block left allocated and locked), or stops the controller mastering by a means of its own first and logs that it did, or logs that it could do neither.
- `RdcuCtlStop` and `RdcuSvcDmaKeep` in `rdcuhost.h` already state the same for the contract proper (record 0006, choice 8, step 2: "Not proven ... the core calls `dma_keep`"); their comments gain one sentence each: a stop whose wait ended "gone" is not proven, and the memory kept is kept past the host's unload.

## 5. A known path that cannot park: `WaitOp`

`WaitOp` (221-238) polls a register with `OsStallUs(200)` between reads until its bound: 1,000 ms for Controller Not Ready (659) and for HCRST and Controller Not Ready after the reset (734), 100 ms for the start's halt (687) and the start itself (821), and now 100 ms for the stop's halt (it was 50). On a host with no thread a stall is spent inside one call (record 0010; rdc-usb-dos record 0002), so these waits cannot park and hold the host's call for up to their bound, the timer interrupt held off on DOS meanwhile. Each is reached only on a controller that is slow or failing: a halt specified within 16 ms, a reset normally done in a few milliseconds. It is recorded as a known unparkable path of the interim core and not changed here: the parity rule allows the interim core fixes for hangs, storms and data loss only (record 0011, section 5), and a wait made of sleeps after its first millisecond, as record 0010 did for EHCI, would be a change of its own.

## 6. The hosts' changes

Each in its own repository, when its `core.commit` moves to the commit that brings this change; none is made here.

| Host | Frees memory after a stop? | Must change |
|---|---|---|
| rdc-usb-windows `src/nt` (NT 3.1 to 4.0) | Yes: `StopAll` frees each released controller's memory (`XhciRelease`) and then every block (`NtDmaFreeAll`) when all released | Nothing required: it already keeps everything when any `UsbReleaseController` is not `USB_OK`, and `USB_ERR_DMAKEPT` is such a result. Its log line "its memory kept (%d)" may name the status. The start's fix closes its idle path (`DriverEntry` with no controller started). |
| rdc-usb-windows `src/vxd` (Windows 95) | Not now: no xHCI starts (`NoStart`), and its pool is never freed by it; at `System_Exit` the pages go back with Windows | Nothing now. When it builds the interim core: test `UsbShutdown`'s result in `usb_stop`; on `USB_ERR_DMAKEPT`, for each controller with `DmaKept`, stop its bus mastering by its own means (the PCI command register) and log it, since its pages cannot outlive Windows. |
| rdc-usb-windows `src/wdm` | Not the interim core | Nothing. |
| rdc-usb-dos `src/dos` | Yes: `rdcu_fail` unlocks and frees the XMS block after `ent_shutdown`'s `UsbShutdown` | `rdcu_usb_shutdown` returns `UsbShutdown`'s result through `ent_shutdown`; on `USB_ERR_DMAKEPT` `rdcu_fail` leaves the XMS block allocated and locked (its handle forgotten, the driver still not installed) and logs it, as its record 0002, section 2 ("`dma_keep` is a quarantine") asks of a kept controller. Its restart path (record 0002, section 7.3), when it is built, reads `DmaKept` as its "halt not proven". |

## 7. How it is tested

- **A register-model host test, `tests/host/test_xhci_stop.c`,** in the pattern of `test_xhci_halt.c`: the core's source included, `MmioRd8`, `MmioRd32`, `MmioWr8`, `MmioWr32`, `OsSleepMs` and `OsStallUs` redirected to a model of the capability registers (two scratchpad buffers, so that `OsDmaAlloc` is reached), `USBCMD` (Run/Stop, HCRST) and `USBSTS` (HCHalted a given time after Run/Stop is cleared or never; cleared a given time after Run/Stop is set or never); `UsbDmaFree`, `OsDmaFree` and `OsFree` redirected to counters before the real ones, so that the test sees every release of memory by the core; linked with `src/common/usbdisc.c`, so that `UsbShutdown` is the shared layer's. Cases: a halt seen at once and one seen 70 ms late (beyond the old 50 ms bound): `DmaKept` clear, `UsbShutdown` `USB_OK`, the release frees; a halt that never comes: `Running` 0, `DmaKept` set and logged once, no register written after the wait, no reset, `UsbShutdown` and the release `USB_ERR_DMAKEPT`, nothing freed, and nothing freed by a second release after the controller has since halted; a controller that reads all ones at the stop and one that goes during the stop's wait; one already marked removed (no register read or written); the start whose controller does not start in its bound: Run/Stop cleared before the start fails and, the halt seen, not kept; one that goes as the start times out: kept. A controller that starts just after the start's bound and then never halts is not made: at the model's millisecond the start's last read already sees it running. The test needs the new names (`USB_ERR_DMAKEPT`, `DmaKept`), so it is not built against the parent; it is built against altered copies of the change (the stop's result ignored, the release not testing the mark, the start's time-out not stopping the controller), each of which must fail it.
- **`tests/host/test_irq_xhci.c`:** its release of a removed controller expects `USB_ERR_DMAKEPT` in place of `USB_ERR_IO`, and the mark set.
- **The other host tests, the arrival checks and the compiles** as record 0013: `scripts/test-usb.ps1` with MSVC 6.0 and Open Watcom 2; `arrival.py check` with `src-usbnt.json` and the candidate's plan; `ranges.py check`; `scripts/build-usb.ps1` where its kits are present.
- **Not read here:** the harness (`tests/harness`, QEMU), not run while the build host's processor is saturated by other work: its readings of the stop path would show only that a controller that halts is not kept, which the host test shows; a controller that does not halt cannot be made in QEMU. No guest, no physical machine.

## 8. The work done

On branch `wt/xhci-stop`, from `dev` at `fdc97bd`: this record (`a0be92d`); the code, its regions and edits, the header comments, and `test_irq_xhci.c`'s expectation of the new status (`c7c23d8`); the host test `test_xhci_stop.c` (`580202d`). No roadmap task is ticked. Readings (`docs/testing/xhci-unproven-stop.md`):

- **The host test:** `test_xhci_stop` 0 failures with MSVC 6.0 and Open Watcom 2; against three altered copies of the change (the stop as WINUSB 1.4 had it, the release not testing the mark, the start's time-out not stopping the controller), 18, 4 and 3 failures. The seven other host tests 0 failures.
- **The arrival checks:** `arrival.py check` with `src-usbnt.json` (52 regions applied, 0 differences) and with the candidate's plan; `make` byte for byte; `ranges.py check` 0 failures; every self-test 0 failures.
- **The compiles:** `scripts/build-usb.ps1` with the Windows 2000 DDK, WDK 7.1 and Open Watcom 2, every unit ok, none unresolved outside the seam; `hcxhci.c` with Open Watcom 2 at rdc-usb-dos's options, no message. The NT 4.0 DDK was not on the build host.
- **Owed:** the harness (not run: the build host's processor was saturated); the hosts' changes and their images (section 6).

## Questions for the maintainers

1. **The stop's bound:** (a) 100 ms, the start's halt bound; (b) 50 ms as WINUSB 1.4 had it; (c) 16 ms, the specified figure, plus a margin of the maintainers' choosing. Answered: as adopted for the work (maintainers: "Accept as adopted (Recommended)"), `docs/roadmap.md`, question 29.
2. **A controller that reads all ones at the stop:** (a) its memory kept, as for a halt not seen, with no way for a host to say the device is physically gone, since no host of the interim core can learn it; (b) a host-set mark ("physically removed") that lets the release free it. Answered: as adopted for the work (maintainers: "Accept as adopted (Recommended)"), `docs/roadmap.md`, question 29.
3. **Fencing by PCI bus mastering:** (a) the host's, by its own means, as section 6 lists; (b) the core clears Bus Master Enable through `OsPciWrite` when the halt is not seen, after the PCI specifications are read for it. Answered: as adopted for the work (maintainers: "Accept as adopted (Recommended)"), `docs/roadmap.md`, question 29.
4. **The EHCI core's stop,** which discards its halt wait's result in the same way: (a) left to a record of its own; (b) taken into this one. Answered: as adopted for the work (maintainers: "Accept as adopted (Recommended)"), `docs/roadmap.md`, question 29.

### Answers adopted for the work

**Adopted for the work, open to the maintainers** (none of these is a maintainers' decision):

1. **(a).** One bound for the halt, at the start and at the stop; the cost falls only on a failing controller.
2. **(a).** Record 0012 already keeps a removed controller's memory; a mark no host can set would be a feature with no user.
3. **(a).** The host decides what a fenced controller still owes; the core keeps to the xHCI registers it is written against.
4. **(a).** The EHCI core is not the interim core, its release re-reads the halt, and the rule for the interim core does not reach it.
