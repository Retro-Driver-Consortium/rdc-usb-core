# A Wi-Fi adapter and a UAS stick fail on a Renesas uPD720201

Known issue, open. Field report. Present with rdc-usb-windows 0.1.9.0 (core `c343f888`); core 0.2.1.0 (`92c34edc`, main `adb32626`) changes nothing on this path. The suspected fix is roadmap task 4.18.

## What was reported

On one machine (ASRock Z77 Extreme4, 32 GB RAM) with three xHCI controllers, all driven by `rdcuxhci.sys`: Intel 7 Series (8086:1E31), Renesas uPD720201 (1912:0014) on an add-in card, and ASMedia ASM1042.

- A NETGEAR A7000 Wi-Fi adapter (0846:9054, Realtek RTL8814AU, NETGEAR's own driver) stops working after a while on the Renesas card. It works with this core on the Intel controller, and it works on the Renesas card with Microsoft's USB 3.0 stack (the Windows 8.0 stack, also backported to Windows 7).
- A SanDisk stick (0781:55A9) on the Renesas card: a program would not start from it.

## The evidence

The reporter sent RDC USB Tree reports, kept by the maintainers:

| Report | System | rdc-usb-windows | Moment |
|---|---|---|---|
| A | Windows 7 | 0.1.5.0 | Adapter working on the Intel controller, port 3, USB 2 side |
| B | Windows XP x64 (5.2) | 0.1.9.0 | Saved right after the Wi-Fi broke |
| C | Windows XP x64 | 0.1.9.0 | Saved after the program failed to start from the stick (40 s after B) |
| D | Windows XP x64 | 0.1.9.0 | Not stated (27 s after C) |

Topology in B to D, on the Renesas controller:

- Port 5, a USB 2-only port, slot 2: the adapter at High Speed, bcdUSB 2.00. It has bulk IN 0x81, bulk OUT 0x02, 0x03 and 0x04 (512 bytes each) and interrupt IN 0x85 (bInterval 1). The NETGEAR driver key has `EnableUsbSS`=1, so on a stack that allows it the driver switches the chip to USB 3. The adapter enumerated once, at start (`enum.port.end=050A0000`), and was never reset or re-enumerated. Windows shows it started, problem code 0.
- Port 2, SuperSpeed, slot 1: the stick on `rdcuas.sys`, running UAS with streams.
- `RdcUsbForceBulkOnly` is 0 on every controller. In report A it was 1 on Intel and ASMedia and 0 on Renesas.

What the Renesas logs show:

- B to D have no `xfer.error`, no `xfer.unmatched`, no stream halt, no cycle mark, no strict-checker refusal, no endpoint halt, no missed service and no event-ring trouble. `xfer.error` is logged for every completion code other than success, short packet and stopped, at any verbosity.
- Transfers submitted minus completed stays at 5 for the whole controller: 10635/10630 (B), 44311/44306 (C), 46482/46477 (D). Nothing is stuck in the controller.
- The adapter's traffic, from the transfer-size table: its 30720-byte bulk-IN completions (the chip's receive aggregation) continue after "it broke" at about 10 a second, an access point's beacon rate (590 in B, 1026 in C, 1301 in D). Its small transfers, mostly sends, almost stop (an estimate after subtracting UAS command and status IUs). So after the failure the adapter still receives and completes on the bus; what stops is above or invisible to the controller's error reporting.
- The stick during the failed program start (B to C): about 11,850 commands moved 257 MB with sense 0, timeouts 0, aborts 0, resets 0 and no failures. The only new log entries are `door.desc.fail` for string descriptor reads by the report tool itself, which the Intel controller logs too.
- The stick in D: its SuperSpeed link was found in SS.Inactive while idle (last command 11.6 s before), `link.keep=00020000`, then `link.keep.done=00020000`, a warm reset that did not restore it; the port is then empty and the PDO removed (SsWarmResets 1, TransferEventsUnclaimed 3). The stick later shows on an Intel port, so the user may have moved it; a link drop of its own is not established.
- Report A, Renesas port 5: `xfer.unmatched=00020300`, then `xfer.error=00020304` and `00020B04` (slot 2, DCI 3 and DCI 0x0B, Transaction Error), then a port 5 connect change. That is the adapter being unplugged; the Intel log shows the same pattern at an unplug. The stick there ran Bulk-Only, and its `xfer.error=00010306` (a STALL) followed by a good CSW is the normal reject of an unsupported command.

## What is known and what is not

- The fault follows the controller: the same core works with both devices on Intel, and Microsoft's stack works with the adapter on the Renesas card. The Intel reading is from report A (Windows 7, 0.1.5.0); no reading of either device on the Intel or ASMedia ports under Windows XP x64 with 0.1.9.0 exists yet.
- Microsoft's stack was never read on Windows XP x64, so an effect of the XP x64 NETGEAR driver build, or of memory above 4 GB, is not excluded.
- No logged event shows what the adapter's endpoints did. The core's counters were not on (`RdcUsbUasPerf` absent).
- Linux gives the uPD720201 only `XHCI_ZERO_64B_REGS` (the core zeroes the same high halves at start, design record 0069) and a firmware loader for cards without a ROM (this card has one). It is not in Linux's broken-streams lists, nor in the core's `xhciQkStreamsOff`.
- Core 0.1.9.0 to 0.2.1.0 (records 0114 to 0120) changes isochronous transfers, start waits, the UHCI, OHCI and EHCI cores and the Set TR Dequeue recovery of record 0118, which acts only after an endpoint halts. Nothing here halted.

## Candidates, in order

1. A bulk TD that crosses a Link TRB in the middle of a packet. The core copies the Chain flag onto the Link TRB and flips the cycle at the wrap (`xhci_ring.c`, `xhci_xfer.c`) but does not make the TD's data before the Link TRB a whole number of packets. Linux does (`xhci-ring.c`, `xhci_align_td`, called from `xhci_queue_bulk_tx`): it shortens the last TRB before the Link TRB, or points it at a bounce buffer of at most one packet. Its comment on the bounce-mapping failure path, "Some host controllers survive", implies some do not. A receive buffer that does not start on a page boundary makes the page-cut TRB lengths not multiples of 512, so such a crossing happens in normal traffic. Roadmap task 4.18.
2. The doorbell write is posted without a read-back (`xhci_pci.c`, `xhci_xferio.c`); Linux reads it back to flush it. Roadmap task 4.18.
3. Short completions in the middle of a TD and IOC timing: the core treats Success with a residue as short and waits for the tail event or an empty event ring (`xhci_xfer.c`); Linux completes from the event it gets. No Event Data TRBs are used by either for bulk.
4. ERDP, EHB and interrupter moderation: both stacks publish dequeue progress during the drain; the captures show INTx, IMOD readback 0xA0 and UAS events still arriving, which weakens an interrupt-loss theory.
5. DMA above 4 GB: the Windows host asks for 32-bit DMA on every controller and refuses mapped addresses above 4 GB; one silent-success risk is that the `FlushAdapterBuffers` result on IN is ignored (rdc-usb-windows `rdcu_hcd_dma.c`). The same path serves Intel, which weakens this.
6. Two causes, not one: the NETGEAR XP x64 driver losing association or sending by itself, and the program not running on XP x64.

## Readings that would decide

1. On Windows XP x64 with 0.1.9.0 or later: the adapter and the stick on the Intel and ASMedia ports. A split between Intel and Renesas on the same system points at the core and the Renesas card.
2. A file of about 1 GB copied from the stick on the Renesas card and on Intel, compared byte for byte. Different copies point at wrong data on successful completions.
3. `RdcUsbDmaStaging`=1 on the Renesas controller's key, then both devices again.
4. `RdcUsbForceBulkOnly`=1 on the Renesas controller, for the stick.
5. `RdcUsbInterruptMode`=2 (polling), then interrupter moderation separately.
6. Memory limited to 4 GB.
7. `RdcUsbLogVerbosity`=2 on the Renesas key and a report saved right after a failure, with its time; a per-endpoint trace of slot 2.
8. On Windows 7, the same NETGEAR driver: rdc-usb-windows against Microsoft's backported stack on the Renesas port.
9. The uPD720201 firmware version (2.0.2.6 is the last release).
10. Whether Windows still shows the Wi-Fi as connected when it breaks.
11. After task 4.18: the adapter and the stick on a uPD720201 with the fix.
