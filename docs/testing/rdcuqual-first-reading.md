# RDCUQUAL, first reading

The reading of design record 0028, section 10 (roadmap tasks 7.1 to 7.4): RDCUQUAL, xHCI98's XHCIQUAL as it arrived in `rdcuqual/`, built by its own `build.cmd` with Open Watcom 2, its host suites run, its arrival check run, and one active run of the program on an MS-DOS 6.22 guest in QEMU with `qemu-xhci`. **The run of the program is an emulator reading**, in QEMU with its emulated controller and devices, and it is **single**: the final build read once (an earlier run, of the build before the last commit changed the strings, read the same, below).

The field guide's testing status for this reading was emulator-only.
There were no real-hardware readings, no AMD xHCI controller readings,
and no reading of the Intel 7- and 8-series port-routing classifier
(check C7) on a real machine.

## Answer

- **Build:** `scripts/build-rdcuqual.ps1` ran `rdcuqual/build.cmd` in a copy under `out/`: the batch-file guard (all 8 `.BAT` and `.CMD` CRLF), the seven host suites with 0 failures (`test_mmiodiag` 300 checks, `test_verdict` 101, `test_route` 175, `test_sysinfo` 266, `test_stamp` 45, `test_edd` 232, `test_quirks` 1,899; 3,018 in all), and the program, `rdcuqual.exe`, 178,494 bytes, with no warning (`wcc386 -wx`, warnings are errors).
- **Arrival check:** 37 files, 95,375 code tokens and 531 script lines compared with xHCI98's files, 0 differences.
- **`scripts/build.ps1` whole** with its two new steps: BUILD PASSED; and RDCUQUAL's build from a fresh clone (below).
- **The run:** on QEMU's `qemu-xhci` (1B36:000D) with a USB mouse on a USB 2.0 port and a USB storage device on a USB 3.0 port, `RDCUQUAL xhci` took the controller, reset it, completed a command, took its interrupt on IRQ 11, reset the port with the mouse and identified the mouse; verdict `CONTROLLER QUALIFIED`, exit code 0; the log it wrote on `C:` is the same, byte for byte, as what it sent to COM1.
- **What it does not show:** what QEMU cannot reach, as the program's own documents list it (`docs/issues/rdcuqual-stated-limits.md`): no BIOS hand-off (QEMU's xHCI has no legacy-support capability), no PCI power-management capability, Memory Space Enable already set by SeaBIOS, no Protocol Speed ID table (PSIC 0), no Intel routing registers, and C6 and C8 on the USB 2.0 ports only (the storage device on port 1, a USB 3.0 port, was not touched: "USB3 companion (not tested here)"). None of these was read.

## What was built

| | |
|---|---|
| Source | rdc-usb-core, branch `wt/core-qual` at `d6f84cf` (the comments rewritten; code tokens as at `e96b547`, the arrival with its names), `rdcuqual/` and `candidate/xhci98/xhci_pirq.c`, `xhci_pirq.h`, `xhci_compat.h` |
| Toolchain | Open Watcom 2, the pinned snapshot of `docs/build-and-test.md` (`binnt64/wcc386.exe`, `wasm.exe`, `wlink.exe` with the hashes there), with `binnt64/wmake.exe` (347,648 bytes, SHA-256 `34fc4c2437be36b7fdb3326fdbc0d095a407320ee0b998c95fb71b8eb43f11df`), `binnt64/wcl386.exe` for the host suites (134,656 bytes, `5b83e642480438fe9a5f0510f8d9594fc2ac8a63e511f2660c5dfffd4ada9380`) and the stub `binw/dos32a.exe` (27,504 bytes, `d189be603e72f79d3c2f68114eb34d0cab8bd9744ef0f327497d57bcd8e16817`) of the same install |
| Command | `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build-rdcuqual.ps1`, `WATCOM` naming the install |
| Program | `out\rdcuqual-build\rdcuqual\rdcuqual.exe`, 178,494 bytes, SHA-256 `dcd4e916732affab395ed8df2dca9b004c7422d52425d61baae4845e9ea1e5eb` (the banner's build stamp, `__DATE__` and `__TIME__`, makes each build's bytes differ) |

At the arrival as it stands (`6b3faf0`, the program still `xhciqual.exe`) the same build made 178,350 bytes with the same suites passing; with the names (`e96b547`), 178,398 bytes.

## The whole build, and a fresh clone

- `scripts\build.ps1` whole, on the branch at `8958137` (after `dev` was merged in), with the kits named as `docs/build-and-test.md` says and xHCI98's checkout and WINUSB 1.4's mirror given: **BUILD PASSED**, 24 steps, every self-test included; its two new steps read as above (`rdcuqual.exe` 178,494 bytes; the arrival check of `rdcuqual/`, 0 differences), and every other arrival and range check 0 differences.
- A fresh clone of the branch at `8958137` (`git clone`, CRLF checkout): `scripts\build-rdcuqual.ps1` with `WATCOM` set made `rdcuqual.exe`, 178,494 bytes, the seven host suites passing as above; the arrival check of `rdcuqual/` there, 0 differences.

## What it ran on

| | |
|---|---|
| Emulator | QEMU 11.1.0, https://gitlab.com/qemu-project/qemu, built from commit `e470268ff4` (as its version string names it), `qemu-system-i386` for Windows, TCG |
| Machine | `-machine pc,usb=off -cpu pentium -m 64 -vga std -display none -net none -rtc base=localtime`: i440FX and PIIX3, SeaBIOS 1.17.0, https://gitlab.com/qemu-project/seabios, commit `b52ca86e094d`, the build QEMU carries (as the program read its version from SMBIOS) |
| Guest | MS-DOS 6.22, installed from its three floppies as rdc-usb-dos's `tests/guests/README.md` says ("Setting up the guests", step 1): the read-only base image, a raw 256 MB disk, run on a qcow2 overlay made for the run (`qemu-img create -f qcow2 -b BASE -F raw`); its `CONFIG.SYS` `SETVER.EXE`, `HIMEM.SYS`, `DOS=HIGH`, `FILES=30`; its `AUTOEXEC.BAT` `SMARTDRV.EXE /X`, `PROMPT`, `PATH`, `TEMP`; no EMM386 |
| Program's disk | a second IDE disk, QEMU's virtual FAT of a host folder with `snapshot=on` (writes discarded), holding `RDCUQUAL.EXE`, `RDCUQUAL.MAP` and `RUN.BAT`; drive `D:` in the guest |
| Controller and devices | `-device qemu-xhci,id=xhci,msi=off,msix=off` (forced to its line interrupt, as XHCIQUAL's own QEMU test runs it); `-device usb-storage` on `bus=xhci.0,port=1` with a blank 8 MiB raw image; `-device usb-mouse` on `bus=xhci.0,port=2` |
| Output | `-serial file:...`: the program's `--serial` copy; the guest driven at its prompt over QMP with rdc-usb-dos's `tests/guests/dosvm.py` (`type`, `text`, `quit`) |

`RUN.BAT` ran, in the guest:

```
D:\RDCUQUAL xhci --serial --no-wait --no-page --log C:\RQXHCI.LOG --done-flag C:\RQXHCI.FLG
```

and wrote its exit code, tested from 5 down with `IF ERRORLEVEL`, to `C:\RQEXIT.TXT`. After QEMU stopped, `RQXHCI.LOG`, `RQXHCI.FLG` and `RQEXIT.TXT` were read from the overlay (converted to raw, read with rdc-usb-dos's `tests/guests/fatimg.py get`).

## What was read

The program's output, as it sent it to COM1 (the banner's build stamp left out):

```
RDCUQUAL 0.1.0.0 (build ...) - USB host controller qualification
System:  QEMU Standard PC (i440FX + PIIX, 1996), version pc-i440fx-11.1
CPU:     pc-i440fx-11.1 (GenuineIntel family 05h model 04h stepping 3), socket CPU 0
RAM:     63 MB usable (INT 15h E820, 2 ranges)
DOS:     6.22 (Microsoft); not under Windows
PCI IRQ routing table ($PIR, read only): at F55A0h, version 1.0, 128 bytes
  6 slot entries, checksum OK; router 00:01.0, compatible 8086:122E
Mode: FULL (active bring-up tests)
Families: xHCI
Found 1 selected USB host controller(s).

Running active tests on xHCI 1B36:000D...
  C1 handoff: PASS  no USBLEGSUP cap - nothing to hand off
  C2 reset:   PASS  HCRST+CNR in 0 ms
  C3 DMA:     PASS  No-Op completion in 0 ms
  C4 IRQ:     PASS  one-shot ISR fired on IRQ 11 (level per ELCR) (ISR count 1)
  C6: port 6 connect (PORTSC=00020EE1), resetting...
  C6: port 6 reset ok in 0 ms, High-Speed (480 Mb/s)
  C6 ports:   PASS  1 connect(s), 1 reset(s) ok, 1 port event(s)
  C8: port 6 slot 1 addr 1: 0627:0001 "QEMU USB Mouse"

==== Controller 00:03.0 - 1B36:000D rev 01 ====
  quirks: none known for this VID/DID
  PCI: cmd=0107 (MSE=1 BME=1 INTxDis=0)  pin=INTA#  line=IRQ 11
  PCI caps: PM=0 MSI=0(en=0) MSI-X=0 PCIe=0
  Routing: registers not applicable - not a reviewed Intel 7/8/9-series or C610 xHCI; nothing read
  PCI PM: capability absent (no D-state or PME support)
  HCIVERSION 1.00  CAPLENGTH 64  ContextSize 32  AC64=1  PPC=0
  MaxSlots 64  MaxIntrs 16  MaxPorts 8  Scratchpad 0  PAGESIZE 00000001
  USBLEGSUP: absent (no BIOS handoff needed)
  Protocol USB 2.0 @0020: ports 5-8, slot type 0, PSIC 0
  Protocol USB 3.0 @0030: ports 1-4, slot type 0, PSIC 0
  ...
  C8 devices:  PASS  1 of 1 device(s) identified (informational)
    port  6: 0627:0001 rev 0.00  USB 2.00  High-Speed (480 Mb/s)  addr 1  MPS0 64
             class 00/00/00 (per-interface)  1 iface(s), first 03/01/02 (HID)
             "QEMU" "QEMU USB Mouse"

---- Verdict for 1B36:000D ----
  ==> CONTROLLER QUALIFIED for cross-target driver development

Done. Report copied to C:\RQXHCI.LOG.
```

(Lines left out at `...` and between: the `$PIR` table's six slot rows and its note on device 1Ch, BAR0 and HCCPARAMS2, the port map, the raw extended-capability dwords, the Tier C results repeated, and the `FACT` and `DEV` lines; all in the log.) The screen ended `RQEXIT 0`; `RQEXIT.TXT` read `RQEXIT 0`; `RQXHCI.FLG` was there (0 bytes); `RQXHCI.LOG` (4,167 bytes) was the serial copy line for line. QEMU wrote nothing to its standard error.

The same run of the build at `e96b547` (before the setting names of the last commit's strings, 178,398 bytes, SHA-256 `3cd88098ef129dfc954d762369b3b17a1bc4de705dbb79f52d85f8bb600c197c`), on a fresh overlay of the same base, printed the same lines but the build stamp, with exit code 0.

## What was not read

- Anything on hardware (roadmap question 15).
- The program's other modes: the bare read-only quick scan, `--probe-only`, `--poll-only`, `--irq-selftest`, `--edd`, the EHCI and OHCI families, the field batch files; xHCI98's QEMU matrix, which reads them, did not come (roadmap question 55).
- What QEMU cannot reach (above, and `docs/issues/rdcuqual-stated-limits.md`).
