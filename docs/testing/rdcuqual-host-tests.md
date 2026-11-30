# RDCUQUAL host tests

`rdcuqual/test/run-host-tests.cmd` runs nine host suites over the tool's
host-buildable logic: the PCIINFO -> text diagnosis, the verdict, the routing,
the system description, the report name, `--edd`, the quirk table, the Tier D
fact sheet and the xHCI capability mapping. The two added here cover modules
the QEMU matrix leaves untested:

- `test_report.c` runs `report_controller` (report.c) whole through the log the
  runner opens: the fixed lines, the MMIO-not-accessible cut, the HCIVERSION
  floor and the accept-096 band, the three HCCPARAMS2 forms, the port map's
  class names, the routing and quirk composition, the active-gate results and
  the FACT/DEV seed lines. The DOS console, serial and pager entry points are
  stubbed in the runner; the raw-handle log path is exercised through the
  `_dos_write` stub, so its LF -> CRLF conversion runs too.
- `test_xhcicap.c` runs the DPMI register packing (map, unmap, the
  conventional-memory allocator and its protect/free book-keeping), `xhci_map`
  (BAR0 mapping and its refusals), `xhci_read_caps` (Tier B decode and the
  extended-capability walk over a fake 64 KB BAR window) and
  `xhci_classify_ports` (the companion-port pairing). `int386()` is stubbed.

The suites build with the same Open Watcom flags as the others; the runner
supplies the DOS entry points the two modules use, so no source file is
changed. The runner was run with Open Watcom 2 (the toolchain named in
`rdcuqual-first-reading.md`) and all nine suites passed: `test_report` 67
checks and `test_xhcicap` 93 checks, 0 failed, beside the arrived seven
(3,178 checks in all). What is not reachable on a host - the COM1 UART
writes, the console pager's keystroke, the real DPMI interrupt and the real
BAR0 MMIO window - is the tool's DOS and hardware half, exercised in DOS and
in QEMU.
