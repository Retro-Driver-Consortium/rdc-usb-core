# The interim xHCI core in the harness, first reading

The reading of design record 0011, section 8 (roadmap task 3.8): WINUSB 1.4's `hcxhci.c`, copied into `src/xhci-interim`, with discovery taking xHCI functions again, built into the reduced harness (`tests/harness`) and booted in QEMU with xHCI controllers. **All readings here are emulator readings**, in QEMU with its emulated controllers and devices. The whole harness was read once; the three xHCI configurations were read **twice**, the same both times.

## Answer

The interim xHCI core ran under the harness's host of the interim seam, with no thread and no interrupt (the controllers polled), on `qemu-xhci` and `nec-usb-xhci`, and **every check that was read passed**:

| Reading | Configurations | Checks | Pass | Fail | Not read |
|---|---|---|---|---|---|
| The whole harness, once | 14 | 563 | 553 | 0 | 10 |
| of which the eleven that were there before | 11 | 381 | 374 | 0 | 7 |
| of which the three xHCI configurations | 3 | 182 | 179 | 0 | 3 |
| The three xHCI configurations, again | 3 | 182 | 179 | 0 | 3 |

The eleven configurations of before read exactly as their baseline (381 checks, 374 pass, 0 fail, 7 not read), with the image `all` now holding the xHCI core as well. On the xHCI machines: each controller found and started (HCI version 1.00, 64 slots, 32-byte contexts, no scratchpad), its ports counted; every device enumerated at its speed on its root port or behind the hub, its descriptors and strings read, a control transfer (GET_DESCRIPTOR compared with enumeration's, GET_STATUS); keyboard and mouse reports (interrupt IN); a storage device at SuperSpeed (bulk maximum packet 1,024) and one at high speed (512), and one at full speed behind the hub, each with one block, 4 KB and 64 KB written and read in one command, and the SuperSpeed and high-speed ones 8 MB written and read in one command (16,384 blocks, compared, 0 bytes bad); a UAS device at SuperSpeed with 4 streams opened on each of its status, data-in and data-out pipes (the device offers 16), and INQUIRY, TEST UNIT READY (a unit attention, then ready), READ CAPACITY, a block written and read back through the streams; hot plug at high and full speed on root ports and behind the hub, every unplug seen and the device released, no pipe left open; no error line from the core and an empty guest-error log.

**No fault in `src/` was found** by this reading.

## What was built

| | |
|---|---|
| Source | rdc-usb-core, branch `wt/xhci-interim` at the commit that adds this record's harness changes (`9e1236b`): the files of `src/` (`src/common/*.c`, the UHCI, OHCI and EHCI cores, `src/xhci-interim/hcxhci.c`), `src/include/usbos.h` and `usbnt.h`, and `tests/harness/boot.S`, `os.c`, `main.c`, `stubhc.c`, `stubxhci.c`, `tclass.c` |
| Images | five: `all` (`HAVE_UHCI`, `HAVE_OHCI`, `HAVE_EHCI`, `HAVE_XHCI`, 17 units), `uhci`, `ohci`, `ehci` and `xhci` (one controller file each, 14 units, the others the placeholders of `stubhc.c` and `stubxhci.c`) |
| Compiler, linker, flags | as `usbnt-harness-first-reading.md` records them: GCC 15.2.0 and GNU Binutils 2.46 in WSL, WINUSB 1.4's harness flags; no warning from any unit of any image, none from the link |

## What it ran on

QEMU 11.1.0 (https://gitlab.com/qemu-project/qemu, commit e470268ff4), `qemu-system-i386` for Windows, TCG, `-machine pc -m 256`, as before; disk images raw files of 16 MiB made empty for each configuration; the harness's defaults (`RdcUsbUseInterrupts` 0) and `RdcUsbOhciOutPackets=32`.

| Configuration | Image | Controllers | Devices at boot (QEMU port; the core's root port) | Hot-plugged, then removed |
|---|---|---|---|---|
| `xhci` | `all` | `qemu-xhci`, `p2=8,p3=6` (1b36:000d, 14 ports) | `usb-storage` 1 (SuperSpeed, root 1); `usb-uas` with a `scsi-hd` 4 (SuperSpeed, root 4); `usb-kbd` 2 (high, root 8); `usb-hub` 3 (full, root 9) with `usb-mouse` and `usb-storage` on its ports 1 and 2; `usb-storage` 7 (high, root 13) | `usb-kbd` on QEMU port 8 (high, root 14), on port 5 with `usb_version=1` (full, root 11), on hub port 3 |
| `xhci-nec` | `xhci` | `nec-usb-xhci`, `p2=6,p3=4` (1033:0194, 10 ports) | `usb-storage` 1 (SuperSpeed, root 1); `usb-uas` 4 (SuperSpeed, root 4); `usb-kbd` 2 (high, root 6); `usb-hub` 3 (root 7) with `usb-mouse` on its port 1; `usb-storage` 5 (high, root 9) | `usb-kbd` on QEMU port 6 (high, root 10) |
| `xhci-ehci-uhci` | `all` | ICH9 EHCI 1d.7 with UHCI 1d.0 to 1d.2, and `qemu-xhci` 1e.0 (8 ports) | on the EHCI: `usb-storage` port 1 (high), `usb-kbd` port 2 `usb_version=1` (full, on the first UHCI); on the xHCI: `usb-storage` 1 (SuperSpeed, root 1), `usb-mouse` 2 (high, root 6) | `usb-kbd` on xHCI QEMU port 3 (high, root 7) and on EHCI port 5 (high) |

QEMU's xHCI numbers its USB 3.0 ports first (1 to p3) and its USB 2.0 ports after them, as read from the core's log; a device on QEMU port n above p3 can only be a USB 2.0 device, which is how the high-speed sticks were made.

## Not read

- **The BIOS handoff** (three checks, one per xHCI machine): the core logged no handoff line, so its walk of the extended capabilities found no USB Legacy Support capability with the BIOS owning the controller under SeaBIOS; whether QEMU's xHCI offers the capability at all was not read.
- The seven of before, unchanged (QEMU's refusals on EHCI alone and an EHCI never configured, and the OHCI write with no budget stopped by QEMU's limit; `usbnt-harness-first-reading.md` and record 0009).
- Not tried: a high-speed or SuperSpeed hub (QEMU has neither), split transactions behind a high-speed hub, UAS at high speed (without streams), isochronous transfers, interrupt mode, controller reset or recovery, a command timeout, every gap of record 0011, section 4, and a physical controller.
