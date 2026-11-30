# WINUSB 1.4's harness, reduced: the UHCI, OHCI and EHCI cores of `src/` in QEMU, first reading

The reading of design record 0008, section 7, step 7 (roadmap task 2.9): WINUSB 1.4's bare-metal test kernel, reduced to the USB controllers (`tests/harness`), built against the files of `src/` and booted in QEMU with UHCI, OHCI and EHCI controllers, a hub and devices. **All readings here are emulator readings**, in QEMU with its emulated controllers and devices. Every configuration was read **twice**, by two runs of `tests/harness/run_harness.py` from the same build commit, and the two gave the same result for every check. Nothing here was read on a real machine, and nothing on an operating system: the harness is its own host.

## Answer

The three controller cores of `src/` (`src/uhci/hcuhci.c`, `src/ohci/hcohci.c`, `src/ehci/hcehci.c`) and the foundation of `src/common` ran in QEMU under the harness's host of the interim seam with no thread and no interrupt, and **every check that was read passed**, in both runs: 325 checks per run over nine configurations, 319 passed, none failed, 6 not read (each with its reason, below). On each controller: the controller found on PCI and started, its root ports counted, every device at boot enumerated at the speed QEMU gives it and on the controller and port it is on, its device descriptor read twice and equal and its strings read, a control transfer (GET_DESCRIPTOR, GET_STATUS) completing, a hub bound and the devices behind it enumerated, an interrupt transfer (a keyboard's and a mouse's report) and a bulk transfer (a storage device's INQUIRY, READ CAPACITY, WRITE and READ of one block, the block read back equal) completing, a device hot-plugged and enumerated, and every device unplugged detected and released, the hub with the devices behind it; at the end no device left and no pipe left open by the test class's own accounting. On EHCI with companions a full-speed device was handed to the companion of its port, at boot and when hot-plugged; a build with one controller type only refused the others through `stubhc.c`'s placeholders.

**No fault in `src/` was found** by this reading. Three things were not read because QEMU would not present them (section "Not read").

## What was built

| | |
|---|---|
| Source | rdc-usb-core, commit `0bf551f` (the commit that brings `tests/harness`): the ten files of `src/` (`src/common/usbxfer.c`, `usbclass.c`, `usbenum.c`, `usbdisc.c`, `usbhub.c`, `dmapool.c`, `usbutil.c`; `src/uhci/hcuhci.c`, `src/ohci/hcohci.c`, `src/ehci/hcehci.c`) with `src/include/usbos.h` and `usbnt.h`, and `tests/harness/boot.S`, `os.c`, `main.c`, `stubhc.c`, `tclass.c` |
| Images | four: `all` (`HAVE_UHCI`, `HAVE_OHCI`, `HAVE_EHCI`, 15 units), `uhci`, `ohci` and `ehci` (one controller file each, the other two types `stubhc.c`'s placeholders, 13 units) |
| Compiler | GCC 15.2.0 (`gcc (Ubuntu 15.2.0-16ubuntu1) 15.2.0`), in WSL, Ubuntu 26.04.1 LTS, run as `wsl -e gcc` |
| Assembler, linker | GNU Binutils 2.46 (`GNU ld (GNU Binutils for Ubuntu) 2.46`), the same; `boot.S` through `gcc -c` |
| Flags | WINUSB 1.4's `harness/build.sh` line 7: `-m32 -ffreestanding -fno-builtin -nostdlib -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wdeclaration-after-statement -DUSB_HARNESS -fno-pic -fno-stack-protector -mno-sse -mno-mmx`, with `-Isrc/include -Itests/harness` for its `-I../src`, and the `-DHAVE_*` of the image |
| Link | `ld -m elf_i386 --no-warn-rwx-segments -z noexecstack -T tests/harness/link.ld` (WINUSB 1.4's line 12): an ELF32 kernel with a multiboot header, at 1 MB |
| Compiler output | none: no warning from any unit of any image, none from the link |
| Runner | `tests/harness/run_harness.py`, Python 3.14.4 |

The kernel needs no boot loader: QEMU's `-kernel` loads a multiboot image itself. The test class (`tests/harness/tclass.c`) is written new and registered by the harness in the class table; **no class driver of WINUSB 1.4's was built or run**.

## What it ran on

QEMU 11.1.0 (https://gitlab.com/qemu-project/qemu, commit e470268ff4), `qemu-system-i386` for Windows, no `-accel` option (QEMU's TCG). Every configuration:

```
qemu-system-i386 -machine pc -m 256 -display none -nodefaults -kernel kernel-<image>.elf
  -chardev socket,id=ser,host=127.0.0.1,port=<p>,server=on,wait=on -serial chardev:ser
  -qmp tcp:127.0.0.1:<q>,server=on,wait=off  <the controllers and devices below>
```

The serial port is the harness's console (its log and its commands); QMP carries `device_add`, `device_del` and the monitor's `sendkey a`, `mouse_move 10 -5` and `info usb`. The disk images are raw files of 16 MiB, made empty for each configuration. The harness ran with its defaults: log level `LOG_INFO`, `RdcUsbUseInterrupts` 0 (the controllers polled), no other setting.

| Configuration | Image | Controllers | Devices at boot | Hot-plugged, then removed |
|---|---|---|---|---|
| `uhci` | `all` | `piix3-usb-uhci` (2 ports) | `usb-kbd` port 1; `usb-hub` port 2 with `usb-storage` on its port 1 and `usb-mouse` on its port 2 | `usb-kbd` on hub port 3 |
| `uhci-only-image` | `uhci` | the same | the same | the same |
| `ohci` | `all` | `pci-ohci` (3 ports) | as `uhci` | `usb-kbd` on root port 3 |
| `ohci-only-image` | `ohci` | the same | the same | the same |
| `ehci-uhci` | `all` | `ich9-usb-ehci1` (1d.7, 6 ports) with `ich9-usb-uhci1` to `3` (1d.0 to 1d.2, two ports each) | `usb-storage` port 1; `usb-kbd,usb_version=1` port 2; `usb-mouse` port 3; `usb-hub` port 4 with `usb-storage` on its port 1 | `usb-kbd` on port 5 (high speed); `usb-kbd,usb_version=1` on port 6 (full speed) |
| `ehci-uhci-uhci-only-image` | `uhci` | the same | the same | `usb-kbd,usb_version=1` on port 5 |
| `ehci-ohci` | `all` | `ich9-usb-ehci1` (5.1) with `pci-ohci` (5.0, `num-ports=6`) | as `ehci-uhci` | as `ehci-uhci` |
| `ehci` | `all` | `usb-ehci` alone (6 ports) | `usb-storage` port 1; `usb-kbd` port 2; `usb-mouse` port 3 | `usb-kbd` on port 4; tried, refused by QEMU: `usb-kbd,usb_version=1` on port 5, `usb-hub` on port 6 |
| `ehci-only-image` | `ehci` | the same | the same | the same |

After the boot devices and the hot plug, each configuration removes the storage device behind the hub, then the hub with the devices still behind it, then each device on a root port, and asks the test class for its accounting (`tacct`) and the harness for its device list (`ls`).

## The readings

A cell is pass in both runs unless it says otherwise; "-" is not part of that configuration. The evidence of each check (the log line it was judged on) is in the runner's table and `results.json`; the lines quoted below are from the logs.

### The controllers

| Configuration | Controller | Found (PCI, id) | Started, root ports | In `ls` |
|---|---|---|---|---|
| `uhci`, `uhci-only-image` | UHCI | 00:02.0, 8086:7020, io c000 | "uhci: 2 ports at io c000" | running, 2 ports |
| `ohci`, `ohci-only-image` | OHCI | 00:02.0, 106b:003f | "ohci: 3 ports, revision 10" | running, 3 ports |
| `ehci-uhci` | EHCI | 00:1d.7, 8086:293a | "ehci: 6 ports, 3 companion controller(s)" | running, 6 ports |
| | UHCI 1 to 3 | 00:1d.0, .1, .2 (8086:2934, 2935, 2936) | "uhci: 2 ports" at io c000, c020, c040 | each running, 2 ports |
| `ehci-uhci-uhci-only-image` | EHCI | 00:1d.7 | refused: "EHCI at 00:1d.7 failed to start (-5)" (`stubhc.c`'s placeholder) | stopped, 0 ports |
| | UHCI 1 to 3 | as above | as above | each running, 2 ports |
| `ehci-ohci` | EHCI | 00:05.1, 8086:293a | "ehci: 6 ports, 1 companion controller(s)" | running, 6 ports |
| | OHCI | 00:05.0, 106b:003f | "ohci: 6 ports, revision 10" | running, 6 ports |
| `ehci`, `ehci-only-image` | EHCI | 00:02.0, 8086:24cd | "ehci: 6 ports, 0 companion controller(s)" | running, 6 ports |

### The devices

Columns: **Enum.**, enumerated at the speed and on the controller and port given (the core's "device N: ..., full speed, UHCI port 2 hub port 1, addr 3" line); **Desc.**, its strings read ("device N: QEMU QEMU USB Keyboard") and its device descriptor read again by the test class equal to enumeration's; **Ctl.**, GET_DESCRIPTOR (18 bytes) and GET_STATUS (2 bytes) completing with `USB_OK`; **Int.**, a report on its interrupt IN endpoint after `sendkey a` (keyboard: "len 8 data 00 00 04 ...", usage 04) or `mouse_move` (mouse: "len 4 data 00 0a fb 00"); **Bulk**, `tbot`: INQUIRY (36 bytes, vendor "QEMU"), TEST UNIT READY, READ CAPACITY (last LBA 32767, 512-byte blocks), WRITE(10) and READ(10) of LBA 1, "bad 0"; **Gone**, after `device_del` the core's "device N: removed" and the test class's "detach dev N pipes closed n".

| Configuration | Device (speed, controller, port) | Enum. | Desc. | Ctl. | Int. | Bulk | Gone |
|---|---|---|---|---|---|---|---|
| `uhci`, `uhci-only-image` | keyboard (full, UHCI 1) | pass | pass | pass | pass | - | pass |
| | hub (full, UHCI 2), "hub with 8 ports" | pass | pass | pass | - | - | pass, with the mouse behind it |
| | storage (full, UHCI 2, hub port 1) | pass | pass | pass | - | pass | pass |
| | mouse (full, UHCI 2, hub port 2) | pass | pass | pass | pass | - | pass (with the hub) |
| | keyboard hot-plugged (full, UHCI 2, hub port 3) | pass | pass | pass | - | - | pass |
| `ohci`, `ohci-only-image` | keyboard (full, OHCI 1) | pass | pass | pass | pass | - | pass |
| | hub (full, OHCI 2), "hub with 8 ports" | pass | pass | pass | - | - | pass, with the mouse behind it |
| | storage (full, OHCI 2, hub port 1) | pass | pass | pass | - | pass | pass |
| | mouse (full, OHCI 2, hub port 2) | pass | pass | pass | pass | - | pass (with the hub) |
| | keyboard hot-plugged (full, OHCI 3) | pass | pass | pass | - | - | pass |
| `ehci-uhci` | storage (high, EHCI 1) | pass | pass | pass | - | pass | pass |
| | keyboard, USB 1.1 (full, UHCI 1's port 2) | pass | pass | pass | pass | - | pass |
| | mouse (high, EHCI 3) | pass | pass | pass | pass | - | pass |
| | hub (full, UHCI 2's port 2) | pass | pass | pass | - | - | pass |
| | storage (full, UHCI 2's port 2, hub port 1) | pass | pass | pass | - | pass | pass |
| | keyboard hot-plugged (high, EHCI 5) | pass | pass | pass | - | - | pass |
| | keyboard, USB 1.1, hot-plugged on EHCI port 6 (full, UHCI 3's port 2) | pass | pass | pass | - | - | pass |
| `ehci-uhci-uhci-only-image` | keyboard, USB 1.1 (full, UHCI 1's port 2) | pass | pass | pass | pass | - | pass |
| | hub (full, UHCI 2's port 2) | pass | pass | pass | - | - | pass |
| | storage (full, UHCI 2's port 2, hub port 1) | pass | pass | pass | - | pass | pass |
| | storage and mouse, USB 2.0, EHCI ports 1 and 3 | not read | | | | | |
| | keyboard, USB 1.1, hot-plugged on EHCI port 5 | not read | | | | | |
| `ehci-ohci` | storage (high, EHCI 1) | pass | pass | pass | - | pass | pass |
| | keyboard, USB 1.1 (full, OHCI 2) | pass | pass | pass | pass | - | pass |
| | mouse (high, EHCI 3) | pass | pass | pass | pass | - | pass |
| | hub (full, OHCI 4) | pass | pass | pass | - | - | pass |
| | storage (full, OHCI 4, hub port 1) | pass | pass | pass | - | pass | pass |
| | keyboard hot-plugged (high, EHCI 5) | pass | pass | pass | - | - | pass |
| | keyboard, USB 1.1, hot-plugged on EHCI port 6 (full, OHCI 6) | pass | pass | pass | - | - | pass |
| `ehci`, `ehci-only-image` | storage (high, EHCI 1) | pass | pass | pass | - | pass | pass |
| | keyboard (high, EHCI 2) | pass | pass | pass | pass | - | pass |
| | mouse (high, EHCI 3) | pass | pass | pass | pass | - | pass |
| | keyboard hot-plugged (high, EHCI 4) | pass | pass | pass | - | - | pass |
| | a full-speed keyboard, a hub | not read | | | | | |

### At the end of each configuration

| Configuration | `tacct` (the test class's accounting) | `ls` | Error lines of the core |
|---|---|---|---|
| `uhci`, `uhci-only-image`, `ohci`, `ohci-only-image` | arrivals 5, detaches 5, devices 0, tracked 0, stale 0, pipes opened 5, closed 5, open 0, control transfers failed 0, reports 3 | no device | none |
| `ehci-uhci`, `ehci-ohci` | arrivals 7, detaches 7, devices 0, tracked 0, stale 0, opened 8, closed 8, open 0, failed 0, reports 3 | no device | none |
| `ehci-uhci-uhci-only-image` | arrivals 3, detaches 3, devices 0, tracked 0, stale 0, opened 3, closed 3, open 0, failed 0, reports 2 | no device | none but the EHCI's refused start, expected of that image |
| `ehci`, `ehci-only-image` | arrivals 4, detaches 4, devices 0, tracked 0, stale 0, opened 5, closed 5, open 0, failed 0, reports 3 | no device | none |

"Devices 0" counts the core's device slots in use (`UsbDevs[].InUse`); "stale" the test class's slots still held for a device that is gone. The harness has no memory accounting of its own: its `OsAlloc` and `OsDmaAlloc` take from a bump allocator and `OsFree` frees nothing (`os.c`), so a leak of the core's memory is not seen by this reading.

Every QEMU started was killed by its process id at the end of its configuration, and the runner read its exit (status 1, killed) each time.

## Not read

- **USB 2.0 devices behind a companion on an EHCI that is never configured** (`ehci-uhci-uhci-only-image`): with the EHCI refused by the image, QEMU kept the storage device and the mouse (USB 2.0, ports 1 and 3) at 480 Mb/s on the EHCI's bus (`info usb`: "Device 0.1, Port 1, Speed 480 Mb/s, Product QEMU USB MSD", "Device 0.2, Port 3, Speed 480 Mb/s, Product QEMU USB Mouse") and showed the companions no connection there; a USB 1.1 keyboard hot-plugged on port 5 stayed on the EHCI's bus as well ("Device 0.0, Port 5, Speed 12 Mb/s"), and the third UHCI saw no connection. The same hot plug with the EHCI running (`ehci-uhci`, port 6) was handed to the companion and read. This is QEMU's model of a port no driver of the EHCI has touched; how real ICH9 hardware routes such a port was not read.
- **A full-speed device or a hub on an EHCI with no companion** (`ehci`): QEMU refused both `device_add`s: 'speed mismatch trying to attach usb device "QEMU USB Keyboard" (full speed) to bus "hc.0", port "5" (high speed)', and the same for "QEMU USB Hub". So the EHCI's "no companion controller" path was not reached, and no hub was read on EHCI alone. QEMU's `usb-hub` is a full-speed device: **no high-speed hub was read anywhere, so no split transaction** (a full- or low-speed device behind a high-speed hub, the EHCI's transaction translator path) was read.
- **Low-speed devices**: QEMU's keyboard and mouse are full-speed devices; none at low speed was read.
- **Isochronous transfers**, the streams, `UsbTransferPages`, transfers longer than one 512-byte block or split across segments, a stalled endpoint and its clearing, a device reset (`UsbResetDevice`), a controller's stop, restart or shutdown (`UsbShutdown`; WINUSB 1.4's `hcreset` command is not carried), over-current, and a device that fails to enumerate.
- **Interrupts**: the harness has none; the controllers were polled (`RdcUsbUseInterrupts` 0), so the cores' interrupt paths (`Ops->Interrupt`) were not run.
- **WINUSB 1.4's own emulator tests** (`tbasic.py`, `tcompan.py`, `thotplug.py`): they need WINUSB 1.4's storage and HID class drivers (`tests/harness/README.md`), which are not in this repository; their paths were read through the test class instead, not through those drivers.
- **An Open Watcom build** of the harness: not made (what it needs is in `tests/harness/README.md`).
- Anything on a real machine, under KVM or another accelerator, or on an operating system.

## How to read it again

From the root of rdc-usb-core at the commit above, with GCC and binutils for i386 and QEMU (`tests/harness/README.md`):

```
python tests/harness/run_harness.py --cc "wsl -e gcc" --ld "wsl -e ld" --work <folder> --vm <folder>
```

The runner prints the table of checks per configuration and writes `results.json`, `build.log` and each configuration's serial and QEMU logs into the work folder. The logs of the two runs recorded here are not tracked.
