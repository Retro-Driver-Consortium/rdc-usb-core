# RDCUQUAL: the limits its own documents state

Known issue, open. Design record 0028, section 7; roadmap task 7.4.

## What it is

RDCUQUAL arrived from xHCI98's XHCIQUAL (xHCI98 3.6.0.0 snapshot, `xhciqual/`). Its two documents, `xhciqual/README.md` and `xhciqual/hardware-testing.md` in that snapshot, did not come here as they stood (roadmap question 54; the second is carried rewritten as `rdcuqual/hardware-testing.md`, which cites none of the line numbers below); the limits they state of the program are recorded here so that they are not lost with them. Each item names the place that states it (`R` for `README.md`, `H` for `hardware-testing.md`, `M` for `main.c`'s usage text, line numbers in that snapshot). They are limits of the program as it arrived: none was found here, and none is changed by its arrival. Where they name the driver, xHCI98's `xhci98.sys` is read as this project's `rdcuxhci.sys`, built from the same code (rdc-usb-windows's `src/wdm` on `candidate/xhci98`).

## What it needs to run

- Real-mode DOS: under a Windows MS-DOS Prompt or Windows NT's MS-DOS (true version 5.50), `--edd` refuses with exit 2 before any disk is asked (R 1490-1493, M 331). Run at "Command prompt only" after a cold start: "Restart in MS-DOS mode" is not the same, since Windows has run and its driver has taken the controller (R 1495-1498).
- No EMM386, V86 monitor or paging manager: the DMA buffers need identity-mapped conventional memory (R 505-509, H 21-23). HIMEM.SYS is allowed and may be needed: the program is 32-bit flat under the DOS/32A extender and needs extended memory (R 510-515, H 25-42); DPMI services come from DOS/32A (R 196-199).
- Not booted from, and not logging through, the controller under test; a PS/2 keyboard, Legacy USB off where possible, since a USB keyboard can stop once the program takes the controller (R 506-518, H 53-57).
- A machine that stops responding needs a full power-off and a cold boot before another run (H 63-64).

## What a run does not prove

- The bare run and `--quick` are read only and cannot observe C2, C3 or C4, so they never qualify a controller (R 327-346, H 116-120). Any argument turns the bare run's quick scan off, so a modifier alone is not read only (R 539-545, 576-578, 618-619).
- `--poll-only` is active (ownership, reset, DMA, port resets); without the interrupt handler, xHCI and EHCI report C4 `SKIP` and the verdict is provisional (R 640-647, H 259-262, 735). `--irq-selftest` is xHCI only and is not a machine verdict (R 665-675).
- C4's interrupt proof is the PIC path: Windows 2000's APIC HALs route through the I/O APIC, which DOS does not test (R 11-14, H 610-619). The verdict is about the controller, not the driver on a system (R 8-10, H 932-936).
- OHCI's C4 is always a warning: it watches SOF and INTx and installs no vector, since QEMU's OHCI made DOS/32A fault at vector entry (R 691-694, 899-908, H 697-700).
- C6 and C8 use an xHCI controller's USB 2.0 ports only, never SuperSpeed; a controller with no USB 2.0 port is "qualified with caveats" at best, "a limit of this tool and not a fault" (R 688-691, 880, H 100, 125-127). C8 is informational (R 746-749).
- The interrupt routing it reads is the `$PIR` table only, not PCI BIOS B10Eh or ACPI `_PRT` (R 1364-1367, H 1098-1106); a `--gsi` mismatch is judged only against the number given (R 1231-1242).
- `--set-intel-ports` (xHCI C7) writes `XUSB2PR` and does not restore it on exit (R 564-565, H 926-930).

## What has not been read on hardware

Its documents say AMD xHCI is untested (R 981-986) and that the Intel 7/8-series routing classifier (C7) "has never run on hardware" (R 988-992). Nothing has been read on hardware here either (roadmap question 15: emulator readings only).

## What QEMU cannot reach

"QEMU proves these code paths and cleanup behaviour, not real firmware" (R 887-888, H 7-9): not the BIOS's hand-off, physical port routing or the board's PIC wiring. QEMU's controllers expose no PCI power-management capability, SeaBIOS leaves Memory Space Enable set and the BAR assigned, `qemu-xhci` reports PSIC 0 and has no Intel routing registers (R 283-293, 913-992, 1257-1259); those branches are covered by the host suites alone. The reading here, `docs/testing/rdcuqual-first-reading.md`, is of that kind.

## State

Open: limits of the program as it is, kept in view. A limit removed by a later change is recorded here when it is made.
