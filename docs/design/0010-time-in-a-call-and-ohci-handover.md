# 0010 - The time a core runs inside one call, and the OHCI core's request for ownership

**Status: Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). The blanket agreement for existing records applies (roadmap, "Decided").** It changes the behaviour of `src/ehci/hcehci.c` (two waits that stalled now sleep after their first millisecond) and of `src/ohci/hcohci.c` (the ownership change is requested of an SMM driver without first disabling `MasterInterruptEnable`), each as regions of `scripts/arrival-usbnt/permitted-src.json` with their reasons, following record 0009's form. `candidate/usbnt` keeps WINUSB 1.4's text unchanged. The answers adopted for the work are under the questions at the end.

## What this record is

Two matters raised by the DOS host's readings of the UHCI, OHCI and EHCI cores (rdc-usb-dos, `docs/testing/dos-host-third-milestone.md`, emulator readings under TCG):

- **A. The time a host with no thread spends inside one call.** Record 0007 (section 4.4; maintainers: "A stated time budget") has such a host park the worker at the first `OsSleepMs` or `OsEventWait` after the call's budget is spent, 2 ms as the DOS host's test figure. What lies between two of those calls (a stall, a register poll, a loop, the log) cannot be parked. The DOS host read stretches of up to 30.5 ms (UHCI), 17.7 (OHCI), 21.1 (EHCI alone) and 13.3 (ICH9) between a resume and a park. This record lists every such place in `src/common`, `src/uhci`, `src/ohci` and `src/ehci`, measures them in the bare-metal harness, says which are the code's and which the log's or the emulator's, and changes the two that are clearly the code's and small.
- **B. The OHCI core's take-over from an SMM driver.** WINUSB 1.4's `OhciStart` disables `MasterInterruptEnable` before it writes `OwnershipChangeRequest`. By the OHCI specification that keeps the SMI an SMM driver waits for from being raised. The EHCI and UHCI take-overs are read the same way.
- **C. An abort of QEMU** when a hub on a UHCI companion is removed with a HID device behind it (raised by rdc-usb-class-drivers' HID harness): read to its cause, which is QEMU's; nothing changes for it.

**What changes.** `src/ehci/hcehci.c`: a helper `WaitOpSleep` (a register poll that stalls in 50 us steps for its first millisecond and sleeps in 1 ms steps after it) serves `AsyncWaitAdvance` and the end of `EhciPortReset`, with the parent's condition, order, 20 ms bound, error line and result. `src/ohci/hcohci.c`: where `InterruptRouting` is set, `OwnershipChange` is enabled and the request written with `MasterInterruptEnable` as the SMM driver left it, which is disabled, and read back, as soon as the wait ends, before a forced change of the routing and before the log; where it is clear, `MasterInterruptEnable` is disabled before the reset as before. The harness gains `tests/harness/ttime.c` and `run_harness.py --timing` and `--accel`, which measure without changing any arrived file or any file of `src/`.

**What stays.** Every other wait, the bounds, the interface of the controller operations, the seam (`src/include/usbos.h`), the shared layer, `candidate/usbnt` and the mirror. Nothing of the host contract (record 0006) changes.

## A. The time inside one call

### A.1 The inventory, by the code's own bounds

Line numbers are those of `src/` at rdc-usb-core `8ab4bca` (for `src/ehci/hcehci.c` and `src/uhci/hcuhci.c` they are WINUSB 1.4's, `candidate/usbnt`). "Parkable" means the wait is an `OsSleepMs` or `OsEventWait`, at which a host with no thread can park the worker; the work between two of them is what counts.

| Where | What runs with no wait service | Its bound in the code | Path |
|---|---|---|---|
| `hcehci.c` 162-179, `AsyncWaitAdvance` | Poll of `USBSTS.IAA` in `OsStallUs(50)` steps after ringing the doorbell | 20 ms, measured with `OsTimeMs` (`> 20`), so up to about 21 ms | Pipe close (`EhciPipeClose`, at every detach and class close), cancel (`EhciCancel`: timeouts, aborts, detach), pipe reset (`EhciPipeReset`: `UsbControl`'s recovery after a stall or error, `UsbResetPipeToggle`). No lock held (`QhUnlink` releases it before) |
| `hcehci.c` 520-527, `EhciPortReset` | Poll of `PORTSC.PR` in `OsStallUs(100)` steps after writing it 0 | 20 ms (`> 20`) | Enumeration of a root port (`UsbPortPoll`), `UsbResetDevice` |
| `hcehci.c` 139-156, `WaitOp` | Register poll in `OsStallUs(100)` steps | Its callers: `EhciStart` 373 (halt, 50 ms), 376 (`HCRESET`, 250 ms), 415 (run, 100 ms); `EhciStop` 452 (halt, 50 ms) | Controller start (init); stop |
| `hcuhci.c` 189-196, `UhciStart` | Poll of `USBCMD.HCRESET` in `OsStallUs(100)` steps | 100 ms | Init |
| `hcohci.c` 274-282, `OhciStart` | Poll of `HcCommandStatus.HCR` in `OsStallUs(10)` steps | 50 ms | Init |
| `hcuhci.c` 303, `UhciPortReset` | One `OsStallUs(50)` | 50 us | Enumeration |
| `usbdisc.c` 131-155, `UsbInit` | The PCI scan: buses 0 to `RdcUsbMaxPciBus` (default 255) by 32 devices by up to 8 functions, two or three configuration reads each | 8,192 functions at the least with the default | Init |
| `hcehci.c` 403-405, `hcuhci.c` 214-216, `hcohci.c` 298-300 | The frame lists filled (1,024, 1,024, 32 entries) | A few microseconds | Init |
| `EhciPoll` 1126-1151 (`CheckQh` over every QH, `IsoPoll` over up to 128 descriptors a pipe); `UhciPoll` 797 (`CheckQh` over up to `UHCI_MAX_XFER / 64 + 1` = 65 TDs a bulk QH); `OhciPoll` 983 (`CheckEd`, at most 12 TDs an ED) | Memory and register reads, no wait | Pipes times TDs | Steady state: the deferred run, not the worker |
| `usbenum.c` 485-536, `UsbPortPoll`; `usbhub.c` 402, `HubServiceAll` | A pass over the root ports (register reads) and the hubs (each status read a control transfer, which waits in `OsEventWait`) | Ports times hubs | Steady state |
| `UsbLog` (`usbutil.c` 209) through `OsLogStr` | One line formatted and written; the host writes it in the call (the DOS host to port E9h a byte at a time, the harness to COM1 a byte at a time) | At `LOG_INFO`: a line per controller started, per device enumerated (two or three, and the test class's own in the harness), per hub, per device removed; none in steady state | Init, enumeration, unplug |

Every other wait of these files is an `OsSleepMs` or an `OsEventWait`, already parkable: the EHCI and OHCI take-overs (10 ms steps up to 1,000 ms), the reset and recovery sleeps of `usbenum.c` (2, 10, 20, 50, 100 ms) and `usbhub.c` (power-good, 20 ms steps of `HubResetPort` up to 500 ms), `XferSync`'s busy retry and its wait after a cancel (1 ms), the periodic and isochronous unlinks of all three cores and `UhciCancel`, `OhciCancel`, `EdUnlink` (2 ms).

So, by the code's bounds, outside init and stop two waits can each run about 20 ms inline: `AsyncWaitAdvance` and the end of `EhciPortReset`. The DOS host's 21.09 and 21.15 ms stretches on EHCI alone, each about 1 ms over 20 ms, fit either; rdc-usb-dos's record infers `AsyncWaitAdvance`. In QEMU only the first can be long: QEMU's EHCI clears `PORTSC.PR` in the write that ends the reset (`hw/usb/hcd-ehci.c`, `ehci_port_write`, at QEMU `84f07211cc5b4fc6a371559bf8a5de4fb068e648`, version 11.1.0), while it sets `USBSTS.IAA` only from its work function, which the doorbell's write schedules as a bottom half and whose status is committed by `ehci_commit_irq` at the rate of the interrupt threshold.

### A.2 What the harness measured

`run_harness.py --timing` (`tests/harness/README.md`) times every stretch between two waits on the harness, per phase, with the TSC: `init` (from `UsbInit`'s entry to its first wait: the PCI scan and the first controller's start), `boot` (every other stretch until every device at boot, hubs and the devices behind them included, is enumerated), `bulk` (the test class's storage commands), `interrupt`, `steady` (3 s of polling and worker passes every 100 ms, no command), `plug` (each hot-plugged device enumerated: behind the hub on UHCI, at a root port elsewhere), `unplug` (the hot-plugged device and every device at boot removed). Each cell is the longest stretch in ms, then the part of it spent in the log, then the longest remainder (stretch less log) among the six longest of that phase. Single emulator readings, QEMU 11.1.0 on a Windows build host, the configurations run one at a time.

**Before** (rdc-usb-core `0c5e0f5`, the cores as at `8ab4bca`), **TCG** (`qemu-system-i386`):

| Configuration | init | boot | bulk | interrupt | steady | plug | unplug |
|---|---|---|---|---|---|---|---|
| uhci | 5.2 (log 0.8; rest 4.4) | 5.0 (log 3.7; rest 1.5) | 2.1 (log 1.8; rest 0.8) | 1.3 (log 1.0; rest 0.2) | 0.0 (log 0.0; rest 0.0) | 4.3 (log 4.1; rest 0.2) | 1.0 (log 0.8; rest 0.4) |
| uhci-only-image | 5.4 (log 0.9; rest 4.5) | 4.9 (log 4.8; rest 1.4) | 1.8 (log 1.4; rest 1.0) | 1.2 (log 1.0; rest 0.2) | 0.1 (log 0.0; rest 0.1) | 4.2 (log 4.1; rest 0.2) | 1.2 (log 0.6; rest 0.6) |
| ohci | 5.1 (log 1.0; rest 4.1) | 5.4 (log 4.1; rest 1.5) | 2.0 (log 1.6; rest 0.9) | 1.3 (log 1.0; rest 0.2) | 0.1 (log 0.0; rest 0.1) | 3.8 (log 3.7; rest 0.1) | 1.2 (log 0.7; rest 0.5) |
| ohci-only-image | 5.3 (log 0.8; rest 4.5) | 5.4 (log 3.9; rest 1.5) | 2.1 (log 1.8; rest 0.8) | 1.1 (log 0.9; rest 0.2) | 0.0 (log 0.0; rest 0.0) | 3.5 (log 3.4; rest 0.1) | 1.6 (log 0.7; rest 0.9) |
| ehci-uhci | 12.2 (log 3.7; rest 8.4) | 5.4 (log 3.7; rest 2.3) | 1.9 (log 1.7; rest 0.9) | 1.4 (log 1.1; rest 0.3) | 0.1 (log 0.0; rest 0.1) | 4.1 (log 4.0; rest 0.3) | 1.8 (log 1.0; rest 1.1) |
| ehci-uhci-uhci-only-image | 8.3 (log 3.6; rest 4.7) | 5.1 (log 3.7; rest 1.4) | 1.7 (log 1.3; rest 0.8) | 1.1 (log 1.0; rest 0.1) | 0.0 (log 0.0; rest 0.0) | - | 1.1 (log 0.9; rest 0.5) |
| ehci-ohci | 6.9 (log 1.9; rest 5.0) | 4.4 (log 3.1; rest 1.5) | 1.7 (log 1.3; rest 1.0) | 1.0 (log 0.9; rest 0.1) | 0.0 (log 0.0; rest 0.0) | 3.4 (log 3.3; rest 0.2) | 1.7 (log 0.9; rest 1.0) |
| ehci | 8.3 (log 0.8; rest 7.5) | 4.8 (log 3.2; rest 1.9) | 2.1 (log 1.5; rest 1.0) | 1.3 (log 1.1; rest 0.2) | 0.0 (log 0.0; rest 0.0) | 3.7 (log 3.6; rest 0.1) | 2.3 (log 0.5; rest 1.8) |
| ehci-only-image | 6.5 (log 0.8; rest 5.7) | 5.1 (log 4.6; rest 1.4) | 1.6 (log 1.4; rest 0.8) | 1.0 (log 0.8; rest 0.2) | 0.0 (log 0.0; rest 0.0) | 4.1 (log 3.9; rest 0.2) | 2.9 (log 0.9; rest 2.0) |

**Before, WHPX** (`qemu-system-x86_64 -accel whpx`, the same kernel):

| Configuration | init | boot | bulk | interrupt | steady | plug | unplug |
|---|---|---|---|---|---|---|---|
| uhci | 250.0 (log 4.1; rest 245.9) | 19.2 (log 19.2; rest 0.3) | 7.4 (log 7.4; rest 0.5) | 5.2 (log 5.1; rest 0.1) | 0.1 (log 0.0; rest 0.1) | 26.6 (log 26.6; rest 0.3) | 6.3 (log 6.2; rest 0.1) |
| uhci-only-image | 251.2 (log 4.0; rest 247.2) | 19.8 (log 19.6; rest 0.3) | 7.6 (log 7.5; rest 0.5) | 4.9 (log 4.8; rest 0.1) | 0.1 (log 0.0; rest 0.1) | 26.8 (log 26.7; rest 0.4) | 5.9 (log 5.8; rest 0.1) |
| ohci | 258.6 (log 5.3; rest 253.3) | 20.6 (log 20.4; rest 0.7) | 8.2 (log 8.2; rest 0.5) | 5.5 (log 5.5; rest 0.1) | 0.4 (log 0.0; rest 0.4) | 28.6 (log 28.5; rest 0.2) | 5.4 (log 5.3; rest 0.2) |
| ohci-only-image | 274.8 (log 4.4; rest 270.5) | 20.9 (log 20.8; rest 0.4) | 8.1 (log 8.0; rest 0.5) | 5.9 (log 5.8; rest 0.1) | 0.6 (log 0.0; rest 0.6) | 53.6 (log 53.5; rest 0.6) | 7.7 (log 7.6; rest 0.6) |
| ehci-uhci | 283.8 (log 18.8; rest 265.1) | 20.7 (log 20.7; rest 0.2) | 11.2 (log 11.1; rest 0.9) | 5.6 (log 5.3; rest 0.3) | 0.8 (log 0.0; rest 0.8) | 29.1 (log 29.1; rest 0.8) | 11.7 (log 7.2; rest 4.5) |
| ehci-uhci-uhci-only-image | 248.5 (log 20.0; rest 228.5) | 15.5 (log 15.4; rest 0.2) | 6.3 (log 6.3; rest 0.4) | 3.9 (log 3.8; rest 0.1) | 0.3 (log 0.0; rest 0.3) | - | 5.9 (log 5.7; rest 0.1) |
| ehci-ohci | 306.5 (log 9.3; rest 297.3) | 24.6 (log 24.4; rest 0.2) | 11.8 (log 11.8; rest 0.4) | 6.6 (log 6.2; rest 0.4) | 0.6 (log 0.0; rest 0.6) | 29.3 (log 29.2; rest 3.4) | 6.5 (log 5.1; rest 2.4) |
| ehci | 279.6 (log 4.6; rest 275.0) | 23.1 (log 23.1; rest 0.4) | 10.4 (log 10.4; rest 0.5) | 8.6 (log 8.4; rest 0.1) | 0.3 (log 0.0; rest 0.3) | 35.8 (log 35.8; rest 1.3) | 9.5 (log 6.8; rest 2.7) |
| ehci-only-image | 291.2 (log 4.9; rest 286.3) | 23.0 (log 22.9; rest 0.4) | 8.6 (log 8.5; rest 0.5) | 5.5 (log 5.4; rest 0.1) | 0.6 (log 0.0; rest 0.6) | 31.8 (log 31.8; rest 1.3) | 9.3 (log 7.9; rest 1.4) |

The longest deferred run (`UsbPollAll` or `UsbClassTick`, inside a wait or from the main loop) per phase, in ms, before; TCG, then WHPX:

| Configuration | init | boot | bulk | interrupt | steady | plug | unplug |
|---|---|---|---|---|---|---|---|
| uhci | - | 0.3 / 3.1 | 0.3 / 0.2 | 1.1 / 0.4 | 3.8 / 2.9 | 0.3 / 1.6 | 1.0 / 16.8 |
| uhci-only-image | - | 0.3 / 1.1 | 0.5 / 0.2 | 0.3 / 0.2 | 2.5 / 2.0 | 0.3 / 0.8 | 0.3 / 16.9 |
| ohci | - | 0.6 / 1.7 | 1.1 / 1.0 | 0.7 / 0.4 | 2.3 / 3.5 | 0.2 / 0.5 | 0.4 / 17.3 |
| ohci-only-image | - | 0.3 / 0.8 | 0.4 / 0.3 | 0.4 / 0.7 | 0.4 / 8.0 | 1.6 / 16.8 | 3.4 / 16.2 |
| ehci-uhci | - | 1.3 / 1.9 | 0.3 / 1.6 | 0.4 / 0.8 | 1.3 / 15.4 | 4.4 / 3.2 | 16.3 / 18.7 |
| ehci-uhci-uhci-only-image | - | 0.3 / 3.0 | 0.4 / 1.1 | 0.2 / 1.7 | 0.9 / 4.6 | - | 16.0 / 14.6 |
| ehci-ohci | - | 0.5 / 3.2 | 0.3 / 2.6 | 0.2 / 1.3 | 1.2 / 8.0 | 0.7 / 4.9 | 17.0 / 18.6 |
| ehci | - | 0.7 / 2.7 | 0.5 / 0.7 | 0.4 / 0.9 | 1.9 / 9.5 | 1.2 / 3.2 | 0.5 / 5.4 |
| ehci-only-image | - | 0.4 / 5.5 | 0.3 / 4.3 | 0.2 / 2.4 | 2.1 / 7.7 | 1.0 / 5.4 | 15.7 / 2.0 |

What the readings say:

- **Steady state is under the figure already.** No worker stretch of the `steady` phase reached 0.1 ms under TCG or 0.8 ms under WHPX, in any configuration. The deferred runs are the cores' polls and are microseconds of code; their longest, 2 to 4 ms under TCG and up to 15 ms under WHPX with no log and no stall in them, are the emulator's: a register access waits for QEMU's main loop (the same runs reached 16 to 19 ms while QEMU carried out a `device_del`, in every configuration, the code being the same).
- **Every enumeration and unplug stretch over 2 ms is the log.** Under TCG the log is 75 to 98 percent of each; under WHPX, where each serial byte is an exit to QEMU, 95 to 100 percent, and stretches of 15 to 54 ms are almost wholly the log. The remainder, under WHPX, is at most 0.6 ms on UHCI and OHCI and in every `boot` and `plug` phase; its largest, 1.3 to 4.5 ms in EHCI's `unplug`, holds the doorbell's stalls (0.1 to 0.6 ms read) and register accesses made while QEMU removed a device. Under TCG the remainders of 1 to 2 ms in enumeration are the emulator's: they are 0.2 to 0.4 ms under WHPX.
- **`AsyncWaitAdvance` stalled 0.05 to 1.06 ms** within one stretch in this run's EHCI unplugs under TCG (0.1 to 0.55 ms under WHPX), and up to 6.8 ms in three more TCG runs of the EHCI configurations (below); never near its 20 ms bound in the harness. QEMU's answer to the doorbell varies from run to run; why it is sometimes late was not read further. The 21 ms that the DOS host read is the bound.
- **Init is long and is not the cores' controller logic alone.** The `init` stretch, from `UsbInit` to its first wait, is 5 to 12 ms under TCG and 250 to 307 ms under WHPX, the log 1 to 19 ms of it: the PCI scan over 256 buses, an I/O exit a configuration access under WHPX. `WaitOp` stalled 1.3 to 1.6 ms in `EhciStart` under TCG (the controller's reset).

**After** (this record's changes, rdc-usb-core `cb95b5e`), **TCG**:

| Configuration | init | boot | bulk | interrupt | steady | plug | unplug |
|---|---|---|---|---|---|---|---|
| uhci | 4.9 (log 0.9; rest 4.0) | 5.7 (log 4.2; rest 1.7) | 2.1 (log 1.8; rest 0.8) | 1.5 (log 1.3; rest 0.2) | 0.1 (log 0.0; rest 0.1) | 4.9 (log 4.6; rest 0.3) | 1.5 (log 1.2; rest 0.5) |
| uhci-only-image | 4.6 (log 1.1; rest 3.5) | 18.1 (log 17.6; rest 2.2) | 11.3 (log 11.2; rest 0.8) | 0.8 (log 0.6; rest 0.1) | 0.2 (log 0.0; rest 0.2) | 3.0 (log 2.9; rest 0.1) | 0.7 (log 0.6; rest 0.5) |
| ohci | 6.7 (log 1.4; rest 5.2) | 5.9 (log 4.2; rest 1.8) | 2.4 (log 1.7; rest 0.9) | 1.4 (log 1.4; rest 0.1) | 0.1 (log 0.0; rest 0.1) | 3.8 (log 3.7; rest 0.1) | 1.2 (log 1.1; rest 0.6) |
| ohci-only-image | 4.0 (log 0.6; rest 3.4) | 4.4 (log 3.2; rest 2.8) | 1.9 (log 1.8; rest 0.8) | 1.6 (log 0.8; rest 0.7) | 0.0 (log 0.0; rest 0.0) | 3.4 (log 3.3; rest 0.1) | 1.7 (log 0.7; rest 1.0) |
| ehci-uhci | 8.6 (log 2.7; rest 5.9) | 4.4 (log 3.9; rest 1.8) | 5.1 (log 3.1; rest 2.0) | 1.5 (log 1.3; rest 0.3) | 0.1 (log 0.0; rest 0.1) | 5.3 (log 5.2; rest 0.4) | 16.9 (log 0.0; rest 16.9) |
| ehci-uhci-uhci-only-image | 8.8 (log 3.7; rest 5.1) | 4.8 (log 3.3; rest 1.9) | 2.0 (log 1.6; rest 0.9) | 1.1 (log 0.8; rest 0.3) | 0.1 (log 0.0; rest 0.1) | - | 1.6 (log 1.3; rest 0.8) |
| ehci-ohci | 7.5 (log 1.6; rest 5.9) | 4.9 (log 4.9; rest 2.2) | 1.7 (log 1.5; rest 0.9) | 1.9 (log 1.5; rest 0.4) | 0.2 (log 0.0; rest 0.2) | 8.4 (log 8.2; rest 1.4) | 7.5 (log 0.6; rest 6.9) |
| ehci | 7.0 (log 1.6; rest 5.4) | 4.9 (log 4.8; rest 1.9) | 2.1 (log 1.6; rest 1.1) | 1.2 (log 1.2; rest 0.1) | 0.0 (log 0.0; rest 0.0) | 6.7 (log 6.6; rest 0.1) | 6.8 (log 2.1; rest 4.7) |
| ehci-only-image | 11.6 (log 0.8; rest 10.8) | 4.5 (log 3.1; rest 1.5) | 1.7 (log 1.4; rest 0.9) | 1.3 (log 1.0; rest 0.2) | 0.1 (log 0.0; rest 0.1) | 13.2 (log 13.1; rest 0.1) | 7.4 (log 0.8; rest 6.6) |

**After, WHPX:**

| Configuration | init | boot | bulk | interrupt | steady | plug | unplug |
|---|---|---|---|---|---|---|---|
| uhci | 280.6 (log 5.0; rest 275.6) | 27.5 (log 27.5; rest 0.3) | 7.9 (log 7.9; rest 0.7) | 4.9 (log 4.9; rest 0.1) | 0.1 (log 0.0; rest 0.1) | 36.2 (log 36.1; rest 0.4) | 7.4 (log 7.3; rest 0.2) |
| uhci-only-image | 297.8 (log 4.5; rest 293.3) | 20.1 (log 20.0; rest 0.3) | 8.9 (log 8.9; rest 0.5) | 6.3 (log 6.2; rest 0.1) | 0.5 (log 0.0; rest 0.5) | 33.8 (log 33.8; rest 0.4) | 6.4 (log 6.2; rest 0.1) |
| ohci | 312.9 (log 4.5; rest 308.5) | 22.7 (log 22.6; rest 0.5) | 10.8 (log 10.8; rest 0.7) | 4.9 (log 4.8; rest 0.1) | 0.4 (log 0.0; rest 0.4) | 55.3 (log 55.2; rest 1.3) | 10.9 (log 10.8; rest 0.5) |
| ohci-only-image | 297.7 (log 4.5; rest 293.2) | 22.9 (log 22.7; rest 0.5) | 9.1 (log 8.9; rest 0.6) | 5.1 (log 5.0; rest 0.1) | 0.1 (log 0.0; rest 0.1) | 32.0 (log 32.0; rest 0.2) | 27.9 (log 26.7; rest 23.2) |
| ehci-uhci | 274.2 (log 15.5; rest 258.7) | 48.1 (log 47.9; rest 0.1) | 28.9 (log 28.9; rest 1.6) | 5.9 (log 5.7; rest 0.2) | 0.7 (log 0.0; rest 0.7) | 65.1 (log 65.0; rest 2.2) | 17.7 (log 17.1; rest 2.8) |
| ehci-uhci-uhci-only-image | 344.8 (log 27.9; rest 317.0) | 20.5 (log 20.4; rest 7.2) | 16.5 (log 16.5; rest 1.9) | 10.1 (log 10.0; rest 0.1) | 5.4 (log 0.0; rest 5.4) | - | 8.9 (log 8.9; rest 0.2) |
| ehci-ohci | 283.5 (log 8.7; rest 274.8) | 27.0 (log 27.0; rest 0.2) | 21.4 (log 21.4; rest 2.0) | 15.2 (log 15.0; rest 0.2) | 1.4 (log 0.0; rest 1.4) | 51.5 (log 51.5; rest 5.4) | 37.5 (log 32.3; rest 10.5) |
| ehci | 528.9 (log 5.4; rest 523.5) | 21.9 (log 21.7; rest 0.4) | 9.8 (log 9.8; rest 0.5) | 11.2 (log 11.0; rest 0.2) | 0.6 (log 0.0; rest 0.6) | 22.6 (log 22.6; rest 1.0) | 138.4 (log 23.3; rest 115.1) |
| ehci-only-image | 107.4 (log 0.9; rest 106.6) | 4.1 (log 4.1; rest 0.1) | 3.3 (log 3.3; rest 0.1) | 1.3 (log 1.3; rest 0.0) | 0.4 (log 0.0; rest 0.4) | 7.3 (log 7.3; rest 0.0) | 1.2 (log 0.9; rest 0.3) |

What the readings after say, beside those before:

- **Steady state:** unchanged, the worker's longest stretch at most 0.2 ms under TCG and 0.7 ms under WHPX, but one: 5.4 ms under WHPX in `ehci-uhci-uhci-only-image`, a worker pass with no log and no stall in it, in a phase whose deferred runs reached 13 ms 156 times; the emulator's, as before.
- **Enumeration and unplug:** the log, as before. Two remainders under TCG are not: 16.9 ms in `ehci-uhci`'s unplug, from the return of a UHCI `QhUnlink`'s sleep to the end of the worker pass, with no log and no stall (UHCI code this record does not change; the emulator's), and 4.7 to 6.9 ms in the EHCI unplugs, the doorbell's stalls added up (next point).
- **The doorbell.** The time stalled at the doorbell's poll within one stretch, the largest per configuration, in each of four TCG runs before (`before` above and three more of the EHCI configurations at `0c5e0f5`) and four after: before, 0.07 to 6.8 ms (6.5 to 6.8 ms in three configurations of one run, 3.7 and 6.0 ms in others); after, 0.1 to 1.7 ms in three runs and 5.6 ms once. After the change one wait stalls at most its first millisecond; a stretch that removes several async pipes with no sleep between them (the removal of a device: its bulk pipes and its endpoint 0, each a `QhUnlink`) adds their stalls when QEMU answers each doorbell within that millisecond. So A1 bounds each wait, not the stretch; sleeping from the first poll (A2) or a shorter stall (question 2) bounds the stretch.
- **The remainders under WHPX after** that are larger than before (115 ms in `ehci`'s unplug, a worker pass with 23 ms of log and no stall; 23 ms in `ohci-only-image`'s, an OHCI pass this record does not change; 529 ms of init in `ehci`, the PCI scan) hold no stall and no sleep of the changed code; that run's deferred runs reached 12 to 64 ms in every phase. They are the emulator's and the host's.

### A.3 Each stretch classified

| Stretch | Class | Change |
|---|---|---|
| `AsyncWaitAdvance` (20 ms bound) | Required by the specification: the unlinked QH may be reused only once the controller has answered the doorbell (EHCI 1.0, section 4.8.2, pages 72-73; 4.15.2.3, page 118). The wait is required; its being inline is not | Drafted: `WaitOpSleep`, a sleep after 1 ms |
| End of `EhciPortReset` (20 ms bound) | Required: the controller ends the reset within 2 ms of the write (EHCI 1.0, section 2.3.9, `PORTSC` Port Reset, page 28); inline is not | Drafted: `WaitOpSleep` |
| `WaitOp` in `EhciStart` (50, 250, 100 ms); `UhciStart`'s `HCRESET` (100 ms); `OhciStart`'s `HCR` (50 ms) | Required at start: the halt within 16 microframes after `Run/Stop` is cleared (EHCI 1.0, section 2.3.1, page 20); `HCRESET` cleared by the controller when its reset completes, no time given (EHCI 1.0, 2.3.1; UHCI 1.1, section 2.1.1); `HCR` within 10 us (OHCI 1.0a, section 5.1.1.4, page 42). Init only; each could be a sleep after a short stall, as `WaitOpSleep`, since each start function already sleeps | Not drafted: question 1 |
| `WaitOp` in `EhciStop` (50 ms) | Stop path; the halt within 2 ms. Its callers' context (unload, shutdown) is not known to allow a sleep | Not changed |
| `UsbInit`'s PCI scan | Avoidable in length (the host states `RdcUsbMaxPciBus`, as the DOS host does from the PCI BIOS); init only. Bounding it per call needs the scan in steps, a restructuring | Not changed: question 1 |
| The log inside a call | Only logging: the host writes each line inside the call | Not changed in the cores: question 3 |
| The deferred runs' long readings | The emulator's | None |

With the two EHCI waits made sleeps, no wait of the three cores or the common code stalls for more than 1 ms outside init and stop, by the code's bounds; steady state was under 2 ms before and is unchanged. What still exceeds 2 ms inside one call on a host with no thread: the log, as long as the host writes it inside the call; and init (the PCI scan, the controllers' resets and starts), which cannot meet 2 ms without its waits made sleeps and the scan made a sequence of steps. Whether the budget is to bind init is question 1.

### A.4 The change to the EHCI core, as drafted

`src/ehci/hcehci.c`, three regions of `permitted-src.json`:

- **`WaitOpSleep`** (in place of WINUSB 1.4's 162-179, with `AsyncWaitAdvance`): polls an operational register until `(value & Mask) == Val` or more than `TimeoutMs` have passed; the first 20 polls are followed by `OsStallUs(50)` (1 ms), the rest by `OsSleepMs(1)`. The test is the parent's (`OsTimeMs() - start > TimeoutMs`), so the bound is unchanged. A controller that answers within the first millisecond, as a physical one normally does for both waits, costs a host with a thread no sleep; on a host with no thread, every poll after it is a wait at which the worker can park.
- **`AsyncWaitAdvance`**: rings the doorbell as before and waits by `WaitOpSleep(e, EOP_USBSTS, STS_IAA, STS_IAA, 20)`; on time-out it goes on as the parent does.
- **What the 20 ms is.** It is the threshold at which the wait gives up, not a bound on when the call returns: once the wait sleeps, a sleep can end later than asked (a timer tick on NT, a park on a host with no thread), so the wait returns at the first look after 20 ms have passed.
- **`EhciPortReset`**: `start` removed; the end of the reset waited by `WaitOpSleep(e, EOP_PORTSC(Port), PORT_PR, 0, 20)`, with the parent's error line and `USB_ERR_TIMEOUT`.

**The context of the new sleeps** (the seam: `OsSleepMs` is for the worker's context only, record 0008; a park needs no lock held, record 0007, section 4.5). `AsyncWaitAdvance` is called only by `QhUnlink` for an async QH, after `OsUnlock`; `QhUnlink` already sleeps (`OsSleepMs(2)`) for a periodic QH, and its callers are `EhciPipeClose`, `EhciCancel` and `EhciPipeReset`, reached from `UsbClosePipe`, `UsbCancelPipe` (which calls the controller's cancel before it takes the lock, `usbxfer.c` 243-258), `UsbControl`'s recovery and `UsbResetPipeToggle`, none with the lock held; the UHCI and OHCI cancels of the same entries sleep 2 ms. `EhciPortReset` is called by `UsbPortPoll` and `UsbResetDevice`, which sleep before the call, and sleeps 50 ms itself before this wait. A caller that would make one of these calls from the deferred context would already be in breach on the periodic path and on the other two controllers; none was found.

**An open point, inherited, not changed here.** `AsyncWaitAdvance` returns nothing and its callers do not learn of a time-out (`hcehci.c` 199 on this branch; WINUSB 1.4's inline loop, 172-177, has the same hole): after 20 ms with no `IAA`, `EhciPipeClose` frees the QH and its qTDs, and `EhciCancel` and `EhciPipeReset` change the QH and link it again, although a time-out does not prove that the controller has dropped its cached references to the QH (EHCI 1.0, section 4.8.2, page 73: software "cannot disturb the removed queue heads until it knows that the host controller does not have a local copy"). A safe recovery needs `IAA` or another proof of quiescence, such as a halt seen in `USBSTS.HCHalted` after `Run/Stop` is cleared; a controller that halts during the wait is not recognised either. Not changed by this record.

**What a poll inside the sleep may do.** On a host whose `OsSleepMs` runs the deferred entry (the harness's `PollOnce`, the DOS host before its budget is spent), `EhciPoll` runs during the wait. The QH being unlinked is already off the software list (`QhUnlink` removes it under the lock), so the poll does not read it; `EhciCancel` reads it under the lock after the wait, as before.

## B. The take-over from the firmware

### B.1 OHCI: what the specification says

From OpenHCI 1.0a (the specification's public copy `hcir1_0a.pdf`, Release 1.0a, 686,057 bytes, SHA-256 `588a27e934e3fd17ade596321d482ffb2269db17576293cd646065abd59f2a98`, fetched from http://www.o3one.org/hwdocs/usb/hcir1_0a.pdf and read for this record; not tracked):

- **Section 5.1.1.3, page 40:** "Only the active Host Controller Driver is allowed to write to Host Controller registers or manipulate lists and queues, with the exception of writing the OwnershipChangeRequest bit to the HcCommandStatus register (only an OS driver does this)."
- **Section 5.1.1.3.3, "OS Driver, SMM Active", page 41:** the OS driver knows an SMM driver is active because `InterruptRouting` is set; it writes `OwnershipChangeRequest` and monitors `InterruptRouting`. "The SMM driver receives an Ownership Change interrupt; this causes the SMM driver to deconfigure all the devices it has configured on the USB, clear all interrupt masks, and disable all list processing. Finally, the SMM driver clears the InterruptRouting bit and returns control to the OS." (Section 5.1.1.3.4, page 41, is the case of a BIOS driver with no SMM, `InterruptRouting` clear.)
- **Section 6.5, "Interrupt Processing", page 105:** the controller requests an interrupt when all three are met: `MasterInterruptEnable` is set (the text says "in HcControl"; the bit is bit 31 of `HcInterruptEnable`, section 7.1.5), a bit in `HcInterruptStatus` is set, and its enable bit in `HcInterruptEnable` is set. "The notable exception for interrupt routing is the OwnershipChange event described in Section 6.5.8 which is always routed to the SMI pin": an exception to the routing, not to the enables.
- **Section 6.5.8, "OwnershipChange Event", page 107:** "This ensures that an interrupt is generated (unless it is masked) whenever ownership of the Host Controller is passed ... All interrupts resulting from an OwnershipChange event are not routable with the InterruptRouting bit ... and are delivered on the SMI pin only."
- **Section 7.1.3, `HcCommandStatus`, page 113:** `OwnershipChangeRequest` "is set by an OS HCD to request a change of control of the HC. When set HC will set the OwnershipChange field in HcInterruptStatus."
- **Section 7.1.4, `HcInterruptStatus`, pages 113-114:** "When a bit becomes set, a hardware interrupt is generated if the interrupt is enabled in the HcInterruptEnable register ... and the MasterInterruptEnable bit is set." For `OwnershipChange`: "This event, when unmasked, will always generate an System Management Interrupt (SMI) immediately."
- **Section 7.1.5, `HcInterruptEnable`, page 115:** "When a bit is set in the HcInterruptStatus register AND the corresponding bit in the HcInterruptEnable register is set AND the MasterInterruptEnable bit is set, then a hardware interrupt is requested on the host bus." Bit 30 enables the OwnershipChange interrupt; bit 31, `MasterInterruptEnable`, "is used by HCD as a Master Interrupt Enable."
- **Section 7.1.2, `HcControl`, `InterruptRouting`:** "If set, interrupts are routed to the System Management Interrupt. ... HCD uses this bit as a tag to indicate the ownership of HC."

**So the ownership-change SMI is gated by `MasterInterruptEnable` and by the `OwnershipChange` enable.** `InterruptRouting` does not route it (it always goes to SMI), but the enables do mask it.

### B.2 What WINUSB 1.4 does, and what that does

`src/ohci/hcohci.c` at `8ab4bca`, 251-264 (WINUSB 1.4 (its NT line, as it stood at 1.3), `candidate/usbnt/hcohci.c` 227-240, unchanged there): `Wr(o, OR_INTDISABLE, INT_MIE)` first, then `ctl = Rd(o, OR_CONTROL)`; if `InterruptRouting` is set, `OwnershipChangeRequest`, a wait of up to 1,000 ms in 10 ms sleeps for `InterruptRouting` to clear, and, if it has not, "ohci: BIOS did not release controller, forcing" and `InterruptRouting` cleared by the core.

By the text above, an SMM driver that owns the controller with `MasterInterruptEnable` set (it needs it for every SMI it takes) has it cleared by the core's first write, so the `OwnershipChange` status set by the request raises no SMI. The SMM driver is not told; it does not deconfigure its devices, clear its masks, stop its lists or clear `InterruptRouting`. The core waits 1,000 ms and forces the take-over: it clears `InterruptRouting`, resets the controller under the SMM driver, and the SMM driver's state (its legacy keyboard emulation, its traps of ports 60h and 64h, which on OHCI chipsets sit in the chipset's own emulation registers and not in the OHCI's) is left as it was. Whether a given SMM driver recovers from that is the firmware's. The core also writes `HcInterruptDisable`, a register of the active driver's, while it is not the active driver, which section 5.1.1.3 does not allow. This is read as a defect of the parent, by the specification; it has not been read on a machine.

**The others:**

- **WINUSB 1.2** (`external/WINUSB`, commit `931b07fed072d1234be0c9c70c0760d43a746722`, `src/core/ohci.c` 495-503, `ohci_handoff`): with `InterruptRouting` set, writes `HcInterruptEnable` = bit 30 (OwnershipChange) and then `OwnershipChangeRequest`, waits up to 1,000 ms for `InterruptRouting` to clear, and only then disables every interrupt (`ohci_start` and `ohci_early`, `HcInterruptDisable` = `C000007Fh`). It does not touch `MasterInterruptEnable` before the request.
- **Linux** (`drivers/usb/host/pci-quirks.c` at commit `adc218676eef25575469234709c2d87185ca223a`, Linux 6.12, `quirk_usb_handoff_ohci` from line 759, the hand-off at lines 789-806): the same order: `OHCI_INTR_OC` enabled, `OHCI_OCR` written, a wait for `OHCI_CTRL_IR` to clear, then every interrupt disabled. Its wait counter starts at 500 and drops by 10 around each `msleep(10)`, so it waits about 500 ms, whatever its comment ("5 seconds") says. (Read as interface documentation; nothing taken from it but the order.)

### B.3 The change to the OHCI core, as drafted

`src/ohci/hcohci.c`, three regions of `permitted-src.json`:

- `INT_OC` (`0x40000000`, bit 30, sections 7.1.4 and 7.1.5) defined beside the other interrupt bits.
- `HcControl` read first. Where `InterruptRouting` is clear (no SMM driver: a BIOS driver or none, sections 5.1.1.3.4 and 5.1.1.3.5), `MasterInterruptEnable` is disabled before the controller is put into reset, as WINUSB 1.4 does. Where it is set, `HcInterruptEnable` is written with `INT_OC` alone (a 1 sets the bit, a 0 leaves the others, section 7.1.5) and then `OwnershipChangeRequest`, as WINUSB 1.2 and Linux do; the wait and its 1,000 ms are the parent's.
- As soon as the wait ends, released or timed out, `MasterInterruptEnable` is disabled and `HcInterruptEnable` read back, so that the mask has reached the controller, before anything else: before a forced take-over clears `InterruptRouting`, and before either result line is logged. With `InterruptRouting` clear an event the firmware left enabled would otherwise raise an interrupt on the host bus (section 7.1.2) before any handler of the core's is connected (the NT host connects its interrupts after `UsbInit` returns, rdc-usb-windows `src/nt/ntmain.c`, `ConnectInterrupts` after `UsbInit`), on a line that may be shared. (The first draft of this change, `cb95b5e`, disabled it after the forced write; corrected.) The core disables every interrupt again and clears their status before it starts the controller (`HcInterruptDisable` and `HcInterruptStatus` = `C000007Fh`, 323-324 on this branch), as before.

**A deliberate deviation from the specification.** Writing `HcInterruptEnable` while the SMM driver owns the controller is outside OHCI 1.0a, section 5.1.1.3, which lets the inactive OS driver write `OwnershipChangeRequest` and nothing else. It is taken because the parent's order (disabling `MasterInterruptEnable`, also a write the section does not allow) suppresses the notification, and because WINUSB 1.2 and Linux write the `OwnershipChange` enable the same way: an implementation precedent, not an exception the specification makes. Writing only `OwnershipChangeRequest` is option B4.b below.

**What it does not cover.** Writing `INT_OC` alone does not set `MasterInterruptEnable`: where the firmware left it clear, no SMI is raised (section 6.5), the wait times out and the take-over is forced, as with the parent, but with every interrupt already masked. The `OwnershipChange` enable set by the core stays set until the later disable of every interrupt and the status clear (323-324).

**Exercised in a register model** (`tests/host/test_ohci_handover.c`, run by `scripts/test-usb.ps1` with MSVC 6.0 and Open Watcom 2 and under GCC with the address and undefined-behaviour sanitizers; 0 failures): the core's source with its `MmioRd32` and `MmioWr32` redirected to a model of the registers of sections 7.1.2 to 7.1.6, of the SMI and host interrupt outputs of section 6.5, and of an SMM driver that releases the controller 30 ms after the SMI of an ownership change or never. Cases: released in time, with the `OwnershipChange` enable left clear and left set by the firmware ("BIOS handoff done", no forced write, `MasterInterruptEnable` still set at the request, `OwnershipChange` enabled before it); `MasterInterruptEnable` left clear by the firmware (no SMI, forced after 1,000 ms); a dead SMM driver with an enabled event pending (forced); no SMM driver with a BIOS driver active (`MasterInterruptEnable` the first write, no request). In each: no interrupt raised on the host bus during the start, and, where forced, the mask written and a register read back before `InterruptRouting` is cleared and before the line is logged. The same test fails on `cb95b5e`'s order (3 failures: the forced write before the mask, an interrupt on the host bus with an event pending) and on WINUSB 1.4's (17: no SMI, the forced take-over where the SMM driver would have released the controller).

**It cannot be read in QEMU.** QEMU's OHCI models no SMM driver and no SMI pin; SeaBIOS drives the controller with `InterruptRouting` clear (rdc-usb-dos's third milestone read `HcControl` `000000B7h` and `HcInterruptEnable` `80000000h` as SeaBIOS left them), so the core takes the other path, which this change leaves as it was. The harness's OHCI configurations read that path.

**What a reading on a machine would be:** a machine whose firmware has USB legacy support on an OHCI controller through SMM (an OHCI chipset of the late 1990s or 2000s with "USB keyboard support" or "USB legacy support" enabled in its setup), with a USB keyboard on it. Before the core starts: `HcControl` (`InterruptRouting`, bit 8, set), `HcInterruptEnable` (`MasterInterruptEnable` and `OwnershipChange` as the firmware left them), `HcInterruptStatus`. Then the core's line and the time from the request to `InterruptRouting` clear, with WINUSB 1.4's order and with this record's: by the specification, "ohci: BIOS did not release controller, forcing" after 1,000 ms with WINUSB 1.4's where the firmware left `MasterInterruptEnable` set, and "ohci: BIOS handoff done" within tens of milliseconds with this record's. Then whether the keyboard on the PC's own keyboard controller still types, and, on DOS, whether the firmware's emulation of ports 60h and 64h has stopped. A reading with the firmware's legacy support off is the control (`InterruptRouting` clear, the path unchanged).

### B.4 EHCI and UHCI, read the same way

- **EHCI** (`src/ehci/hcehci.c` 286-314, `EhciHandoff`, WINUSB 1.4's): against EHCI 1.0 (the specification's copy `ehci-r10.pdf`, Revision 1.0, 1,108,693 bytes, SHA-256 `c58e21fc633794eaef2832e440ade26fbeaa79b33ca6d081ad28a54b53057f11`, fetched from https://0x04.net/~mwk/doc/usb/ehci-r10.pdf, Intel's own address having refused the download, and read for this record; not tracked), sections 2.1.7 and 2.1.8 (pages 11-13) and 5.1 (pages 121-122). The core finds the legacy support capability (ID 1), writes the OS Owned semaphore (byte 3 of `USBLEGSUP`, bit 24) by a byte write so as not to overwrite the BIOS's byte, as section 5.1 provides ("These fields are in adjacent bytes, which allows each agent ... to update their respective semaphore without overwriting the other"), waits up to 1,000 ms in 10 ms sleeps for the BIOS Owned semaphore (bit 16) to clear ("The OS waits for the BIOS Owned bit to go to a zero before attempting to use the EHCI controller. The time that OS must wait ... is beyond the scope of this specification"), and then writes 0 to `USBLEGCTLSTS`, disabling every SMI enable. No contradiction was found. Three remarks, none a defect by the specification: on time-out the core clears the BIOS's semaphore itself (a byte the protocol gives the BIOS; Linux does the same, `pci-quirks.c` 920-926 at the commit above); the core sets the OS Owned semaphore also when the BIOS does not own the controller (WINUSB 1.4's 308), where Linux sets it only when the BIOS does, with the comment that some systems are upset otherwise (885-904), and WINUSB sets it in both cases; and clearing `USBLEGCTLSTS` clears "SMI on OS Ownership Enable" (bit 13), which a hand-back to the BIOS would need, as WINUSB keeps it (`src/core/ehci.c` 502-506), while WINUSB 1.4 never hands the controller back. The DOS host's readings saw the OS Owned semaphore still set after a warm restart in QEMU, where the BIOS may then not claim the controller ("BIOS is only allowed to take ownership of the EHCI controller when the OS Owned bit is a zero", section 5.1); that is the hand-back's matter (rdc-usb-dos task 1.3), not this record's.
- **UHCI** (`src/uhci/hcuhci.c` 182-183): the core writes `8F00h` to `LEGSUP` (PCI configuration offset C0h) before it stops and resets the controller, and `2000h` after the start when interrupts are used. Against UHCI 1.1 (the design guide's copy `uhci11d.pdf`, Revision 1.1, 524,648 bytes, SHA-256 `ce6e77ffbb03e320a4407424d3f485a6cb450b20fde4185a6c67ef808ec223c2`, fetched from http://www.o3one.org/hwdocs/usb/uhci11d.pdf and read for this record; not tracked), section 5.2.1, pages 39-40: `8F00h` writes 1 to the write-clear status bits 15 and 11 to 8, and 0 to every enable (SMI on the USB interrupt, the traps of ports 60h and 64h, A20GATE pass-through, and `USBPIRQDEN`, bit 13, the routing of the USB interrupt to PIRQD); `2000h` sets `USBPIRQDEN` back alone. Section 5.1 (page 38): "No operating system should take control of the USB host controller while the Legacy Support hardware and software are enabled"; the core disables them first. UHCI defines no hand-shake with the SMM driver, so none is made. No contradiction was found; WINUSB 1.2 (`src/core/uhci.c` 470 and 496) and Linux (`pci-quirks.c` 656) write the same values.

## C. QEMU's abort when a hub on a UHCI companion is removed

**What was seen.** rdc-usb-class-drivers' HID harness (its `docs/testing/hid-core-harness.md`, configuration `ehci-uhci`): with ICH9's EHCI and its UHCI companions, `device_del` of a `usb-hub` that the EHCI had handed to a companion, with a keyboard or tablet behind it and its interrupt IN transfer outstanding, ends QEMU with `hw/usb/core.c:439: usb_handle_packet: assertion failed: (dev->state == 3)`, in seven of eight readings; never with the hub on a UHCI of its own or on an OHCI companion.

**Read again here** (rdc-usb-core's harness, the kernel of `cb95b5e` with its test class, which opens every HID interface's interrupt IN pipe; QEMU 11.1.0 under TCG; a script outside the repository driving the harness's `Guest`; each QEMU killed by its process id): ICH9 EHCI with three UHCI companions, a `usb-hub` on EHCI port 4 (full speed, so handed to the third companion), `usb-kbd` and `usb-mouse` behind it; once both HID pipes are open, `device_del` of the hub:

| Case | QEMU ended with that assertion |
|---|---|
| The hub removed with the keyboard and the mouse behind it | 8 of 8 |
| The keyboard removed first (1.5 s), then the hub with the mouse behind it | 4 of 4 |
| The keyboard, then the mouse, removed first, then the hub with nothing behind it | 0 of 4 |
| The same hub and devices on `piix3-usb-uhci` | 0 of 4 |
| The same on ICH9's EHCI with a six-port `pci-ohci` companion | 0 of 4 |

In one reading of the first case the core had already seen the hub's port change and removed the hub and the keyboard when QEMU ended: the mouse's TD was still active.

**Why, from QEMU's source** (`hw/usb`, at QEMU `84f07211cc5b4fc6a371559bf8a5de4fb068e648`, version 11.1.0; the build used reports 11.1.0 (commit e470268ff4), a commit not in QEMU's repository, so its source was not compared, but its message names the same line):

1. `device_del` of the hub runs `usb_qdev_unrealize` (`bus.c` 273-292): first `usb_device_detach` of the hub, then the hub's own `unrealize`.
2. The hub's detach reaches `ehci_detach` (`hcd-ehci.c` 718-744). The port is the companion's (`PORTSC_POWNER`), so it calls the companion's `detach` (`uhci_detach`, `hcd-uhci.c` 574-593, which cancels the queues of the hub alone), and then clears `PORTSC_POWNER`: "the port ownership is returned immediately to the EHCI controller".
3. Then `usb_hub_unrealize` (`dev-hub.c` 570-579) unregisters each hub port, which unparents the device behind it (`usb_unregister_port`, `bus.c` 382-389); that device's detach is `usb_hub_detach` (`dev-hub.c` 237-251), which tells the hub's upstream port: `ehci_child_detach` (`hcd-ehci.c` 747-759). `PORTSC_POWNER` is now clear, so it removes the EHCI's queues for the device and does not pass the call to the companion's `uhci_child_detach`, which is what would have freed the UHCI's queue for it.
4. The UHCI keeps a `UHCIQueue` whose endpoint's device is the removed one. At its next frame, `uhci_handle_td` (`hcd-uhci.c` 731-870) finds the guest's still-active TD's queue by token (`uhci_queue_find`, 156-166) and hands the packet to `q->ep->dev` (858, 865) without the check that `uhci_find_device` makes through `usb_find_device` (`core.c` 367-378: attached and in the default state); `usb_handle_packet` asserts that state (`core.c` 439). (The device's object may already be freed then.)

The OHCI emulation looks the device up for each TD (`ohci_find_device`, `hcd-ohci.c` 737 and 992), and a UHCI of its own receives the child's detach directly, which is why neither ends.

**The core's part.** The core cannot have acted: QEMU's frame timer reaches the TD within a millisecond of `device_del`, and the core learns of the removal only from the companion's port status at its next root port poll. Until then a TD for a device behind a hub is in the schedule on any controller; on a physical UHCI the port is disabled by the disconnect (UHCI 1.1, section 2.1.7, `PORTSC` bits 2 and 3) and the TD ends with the CRC/Time Out error (section 3.2.2, TD status bit 18), which the core reports as an error and which its detach then follows. Once the core has seen the change it removes what it had queued in the order UHCI allows: `UhciCancel` (`hcuhci.c` 839-863) terminates the QH's element pointer under the lock, waits 2 ms (two frames) and only then deactivates the TDs; `QhUnlink` (141-160) takes the QH out of the list under the lock and waits 2 ms before the QH and its TDs are freed or reused. UHCI 1.1 states no rule of its own for removing a QH from a running schedule; the wait of at least one frame is what keeps the controller from reading memory being reused. Nothing was found that a physical controller would object to, and no ordering of the core's can avoid the abort: QEMU ends before the guest can see the change, and an interrupt IN transfer of a HID device is outstanding by design. It is the emulator's.

**What a harness can do.** Remove the devices behind such a hub before the hub (0 of 4 above); or record the hub's removal on an EHCI with UHCI companions as not read, with QEMU's lines as the reason. A QEMU without the problem would have `ehci_detach` leave the companion's routing in place until the devices behind a companion's hub are detached, or `uhci_handle_td` check the queue's device; whether to report it to QEMU is question 7.

## The options

**For the time inside a call (A):**

- **A1. The two EHCI waits made sleeps after 1 ms (drafted).** Steady state unchanged and under 2 ms; each inline wait of enumeration and recovery at most 1 ms. Several async unlinks in one stretch (a device's removal) still add up when each is answered within its millisecond: up to 5.6 ms read under TCG (A.2).
- **A1'. The same with a shorter stall,** say 250 us (two microframes) before the first sleep: the sum over a device's three or four pipes stays near 1 ms, and a physical controller that answers within two microframes still costs a host with a thread no sleep. How fast physical controllers answer the doorbell was not read.
- **A2. The same, sleeping from the first poll.** Best for a host with no thread; on a host with a thread each pipe close, cancel and port reset whose controller has not answered at the first read costs a timer tick (10 to 15.6 ms on NT) instead of microseconds.
- **A3. The start waits made sleeps as well** (`EhciStart`'s three `WaitOp`, `UhciStart`'s and `OhciStart`'s resets), and the PCI scan made a sequence of steps: init within the budget too. The first part is three to five small regions like A1's; the scan is a restructuring of `UsbInit`, which record 0006's entry points would carry.
- **A4. No change in the cores;** the host's budget is checked after the fact and the 20 ms waits accepted as the longest step (record 0007, section 4.4, "What it does not bound").

**For the OHCI take-over (B):**

- **B4.a `OwnershipChange` enabled, `MasterInterruptEnable` left until after the change (drafted)**, as WINUSB 1.2 and Linux.
- **B4.b `MasterInterruptEnable` left, nothing written but `OwnershipChangeRequest`** while the SMM driver owns the controller: the letter of section 5.1.1.3; an SMM driver that left the `OwnershipChange` enable clear is then not told, as with WINUSB 1.4's order.
- **B4.c WINUSB 1.4's order kept.**

## Questions for the maintainers

1. **Does the time budget per call bind init?** (a) No: it binds steady state, enumeration, hubs, unplug and recovery; init (`UsbInit`: the PCI scan, each controller's take-over, reset and start) may run longer in one call, its waits that are sleeps still parking; (b) yes: A3, the start waits made sleeps and the PCI scan made steps; (c) init gets a stated figure of its own.
2. **The EHCI waits:** A1 (drafted: stalls for the first millisecond, then sleeps), A1' (a shorter stall), A2 (sleeps from the first poll), or A4 (no change)?
3. **The log inside a call**, which is every long enumeration and unplug stretch measured: (a) the host's matter: a host with no thread keeps the lines `OsLogStr` is given and writes them outside the call (the DOS host, its port E9h writer), no change in the cores; (b) the cores' lines at `LOG_INFO` on enumeration and removal moved to `LOG_DBG`; (c) both.
4. **The OHCI take-over:** B4.a (drafted), B4.b or B4.c? (B4.a is a deliberate deviation from section 5.1.1.3, B.3.)
5. **A reading of the OHCI take-over on a machine** with SMM legacy support on OHCI (B.3): which machine, and is it a condition of the change?
6. **EHCI's OS Owned semaphore when the BIOS does not own the controller:** (a) set as WINUSB 1.4 and WINUSB do (unchanged); (b) set only when the BIOS owns it, as Linux does?
7. **QEMU's abort at the removal of a hub on a UHCI companion (C):** (a) the harnesses remove the devices behind such a hub first, and the hub's removal with devices behind it on that machine is recorded as not read; (b) as (a), and the problem reported to QEMU with the lines above; (c) the case left out.

### Answers adopted for the work

**Adopted for the work, open to the maintainers** (none of these is a maintainers' decision):

1. **(a).** The budget binds steady state, enumeration, removal and recovery. Discovery and the controllers' start are exempt; their longest steps are those of A.1: the start resets' bounds (`EhciStart`'s `WaitOp`, 50, 250 and 100 ms; `UhciStart`'s `HCRESET`, 100 ms; `OhciStart`'s `HCR`, 50 ms; the take-overs' 1,000 ms waits, which sleep) and the PCI scan (8,192 functions at the least with `RdcUsbMaxPciBus` 255). A later reuse of a start during recovery (a controller restarted) needs its own treatment.
2. **A1, as drafted,** recorded as an improvement and not a 2 ms guarantee: each wait stalls at most its first millisecond, but several unlinks in one detach add up (A.2). A strict budget needs yields or checkpoints that know the budget.
3. **(a): the host buffers its log output.** `UsbLog` formats each line into a buffer on its own stack (`src/common/usbutil.c` 209-222) and hands it to `OsLogStr`, so a host with no thread copies the line into bounded storage of its own before returning and writes it out outside the budgeted call, with a stated behaviour when the storage is full (the lines dropped and counted, say). No log level of the cores changes. This is a requirement on such hosts; the DOS host is the first to need it.
4. **B4.a,** with the order of B.3 (the mask written and read back as soon as the wait ends, before a forced change of the routing and before the log) and the deviation from section 5.1.1.3 stated as in B.3.
5. **A reading on a physical OHCI machine** with the firmware's USB legacy support on, and a control reading with it off, is needed before the take-over is called shown; it is not a condition of merging. Before merging, the revised order is exercised in a register model (B.3, `tests/host/test_ohci_handover.c`): released in time, timed out and forced, the firmware's `MasterInterruptEnable` left clear, an enabled event pending at the take-over, and the order of the writes checked.
6. **(b), as a separate later change, not on this branch:** the EHCI core is to set the OS Owned semaphore only when it sees the BIOS Owned semaphore set. An open follow-up; its reason is the firmware trouble Linux records when the semaphore is set otherwise (`pci-quirks.c` 900-904 at the commit of B.2).
7. **(a).** The harnesses remove the devices behind such a hub before the hub; the hub's removal with devices behind it on a UHCI companion is recorded as not read, the emulator's fault (C). Whether to report it to QEMU is left to the maintainers.

## How it is tested

Emulator readings in QEMU 11.1.0 on a Windows build host, each single unless a count is given:

- **The harness** (`tests/harness`), every configuration, with the cores as drafted (`cb95b5e`): 381 checks, 374 pass, 0 fail, 7 not read, as at `8ab4bca`; the same with `--timing` under TCG and under WHPX (`qemu-system-x86_64 -accel whpx`), so the timing adds no check and changes no result.
- **The timing** (`run_harness.py --timing`), before and after, under TCG and WHPX (A.2).
- **The host test of the OHCI take-over** (`tests/host/test_ohci_handover.c`, B.3): 0 failures with MSVC 6.0, Open Watcom 2 and GCC; `test_class` unchanged, 0 failures.
- **The arrival checks:** `arrival.py check` with each of the three plans (`src-usbnt.json`: 15 regions applied, 0 differences), `ranges.py check`, the self-tests: 0 differences beyond the permitted ones, 0 failures. `scripts/build-usb.ps1`: every unit compiled with no warning with MSVC 6.0 and the NT 4.0 DDK, MSVC 6.0 and the Windows 2000 DDK, WDK 7.1's amd64 compiler and Open Watcom 2; 23 names unresolved, none outside the seam.
- **Not read:** the DOS host with these cores (rdc-usb-dos, whose readings raised this record, is to read them again); a physical EHCI's doorbell and port reset times; the OHCI take-over from an SMM driver (QEMU models none; B.3 says what a reading would be); the EHCI take-over from a BIOS that owns the controller (SeaBIOS in QEMU does not set the BIOS Owned semaphore); the NT 3.1 to 4.0 image with these cores.
