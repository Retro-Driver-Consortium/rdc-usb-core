# The xHCI core's Renesas no-firmware log line, and TD Size below xHCI 1.0 (design record 0025, section 8)

Host-only: no guest was run. No Renesas uPD720201 or uPD720202 card without its firmware has been read, and no controller of xHCI 0.96 (not read).

## What was run

- `tests/host/test_xhci_quirk96.c` through `scripts/test-usb.ps1` with MSVC 6.0 and Open Watcom 2: 135 checks, 0 failures with each compiler; also built with GCC under WSL (-m32 -std=c89, XHCI_HOST_TEST, the files of test_cmd): 135 checks, 0 failures.
- The whole of `scripts/test-usb.ps1` on the branch: MSVC 6.0 and Open Watcom 2, 338 suite runs, each exit 0, none failed.
- `scripts/check-rules.py`: 203 files under src/, OK.
- Altered copies of `src/xhci/xhci_init.c`, `xhci_xfer.c`, `xhci.h` and `xhci_caps.c`, each built into the suite in the place of the file and each failing it: nine, each failing: the all-ones test dropped, the first identity changed, the device test widened to the vendor, the recovery test dropped, the note removed, the cap of 31 lowered to 30, the shift 10 changed to 9, the TRB's own bytes left out, the form's boundary moved to at or below 1.0 (built with GCC under WSL).

## What was checked, and against what

- The log line: `xhciReset`'s first wait, for Controller Not Ready to clear, as WINUSB makes it (`external/WINUSB/src/core/xhci.c`, lines 962 to 964), for the two identities record 0067 names. The register model is this project's reading of USBSTS and USBCMD, not a controller.
- TD Size below 1.0: against Linux's `xhci_td_remainder` and the linux-usb discussion of section 4.11.2.4 of the 0.96 specification, whose own page was not read (record 0025, section 8.2, question 1475). No change to the code was needed.

## Not read

The 0.96 specification's page; a Renesas card with no firmware; a controller of xHCI 0.96.
