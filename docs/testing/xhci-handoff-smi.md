# The interim xHCI take-over keeps the SMI on OS Ownership Enable (record 0043, step 1)

What was run for design record 0043, section 9, step 1 (roadmap task 3.5), on branch `wt/hback1` from `dev` at `c14f4fa` (the code at `af480e0`), and what was read. Host tests on the build host and the checks, single readings; no emulator reading, no guest.

## The change

`XhciHandoff` in `src/xhci-interim/hcxhci.c` writes `USBLEGCTLSTS` as `(ctl & ~0000C011h) | E0000000h` in place of WINUSB 1.4's `(ctl & ~0000E011h) | E0000000h`: the SMI on Host System Error, PCI Command and BAR enables and the USB SMI enable cleared, the SMI on OS Ownership Enable (bit 13) kept as the firmware set it and never set by the core, the RsvdP bits 3:1 and 12:5 written as read, the RW1C status bits 31:29 written one (xHCI 1.2, sections 4.22.1 and 7.1.2, Table 7-5; record 0043, section 5.4). WINUSB 1.2's `bios_handoff` (`src/core/xhci.c` 921, read at `931b07f`) writes the same mask. One region of `scripts/arrival-usbnt/permitted-src.json` (source lines 580-581 of `candidate/usbnt/hcxhci.c`), the plan's record and the manifest's row of `src/ARRIVAL-usbnt.tsv` (its SHA-256, 38 regions), and the WINUSB row in `docs/legal-provenance.md`. Steps 2 to 6 of section 9 are not part of this branch.

## The host test

`tests/host/test_xhci_handoff.c`, over a model of the capability registers (record 0043, section 10; `tests/host/README.md`), nine cases (the RsvdP bits modelled as Table 7-5 gives them: 3:1, 12:5 and 19:17): bit 13 set by the firmware with three patterns of the RsvdP bits, the status bits latched between the core's read and its write, bit 13 clear, a firmware that never releases, a controller the firmware does not own, a capability of another ID walked past, no extended capability. 0 failures with MSVC 6.0 and with Open Watcom 2.

**Altered copies.** Fourteen copies of `src/xhci-interim/hcxhci.c`, each changing the change one way, made outside the repository and not tracked, each built with the test with MSVC 6.0 and with Open Watcom 2; each fails it with both, with the same counts:

| Copy | Failures |
|---|---|
| M1, dev's mask `E011h` (bit 13 cleared), the code before the change | 14 |
| M2, the RW1C bits not written one (`| E0000000h` dropped) | 2 |
| M3, EHCI's form `(ctl & 2000h) | E0000000h` (the RsvdP bits zeroed) | 14 |
| M4, the SMI on PCI Command Enable (14) kept | 14 |
| M5, the SMI on BAR Enable (15) kept | 14 |
| M6, the USB SMI Enable (0) kept | 14 |
| M7, the SMI on Host System Error Enable (4) kept | 14 |
| M8, bit 13 set by the core | 3 |
| M9, bit 31 not written one | 2 |
| M10, the RsvdP bits 12:5 and 3:1 zeroed with the enables | 14 |
| M11, the write made only when bit 13 is set | 5 |
| M12, a byte write in place of the 4-byte write | 45 |
| M13, `USBLEGCTLSTS` written before the semaphore exchange | 14 |
| M14, the RsvdP bits 19:17 cleared (mask `000EC011h`) | 14 |

M2 and M9 are caught only by the case whose status bits latch after the read: where they read set, writing back what was read clears them as well.

## The checks

| Check | Result |
|---|---|
| `scripts/test-usb.ps1 -Rebuild`, MSVC 6.0 and Open Watcom 2 | 60 host tests with each, 120 runs, every one exit 0; 0 build warnings but seven connection-manager suites of `candidate/xhci98/test` with Open Watcom 2's warnings, as on `dev` |
| `scripts/build-usb.ps1`, the four toolchains | every unit `ok`, `src/xhci-interim/hcxhci.c` among them; the NT-kit units `n/a` on Open Watcom 2 as before |
| `arrival.py check --plan src-usbnt.json` | 7 files, 55,947 code tokens, 224 permitted regions, 0 differences, every manifest row matching its file |
| `arrival.py make --plan src-usbnt.json` | the seven files and `src/ARRIVAL-usbnt.tsv` byte for byte |
| `arrival.py check` (candidate), with `harness-usbnt.json` | 0 differences each |
| `ranges.py check`, `ranges.json` | 3 sources, 52 ranges, 114 edits, 0 failures; six destinations 0 differences |
| `ranges.py check`, `hcd-ranges.json`, `vxdhost-ranges.json`, `vxd-ranges.json` | 0 failures each |
| `strip_compare.py`, the candidate; `src-xhci98.json`; `rdcuqual.json` | 170 files, 0 differences; 0 files, 0 differences; 37 files, 0 differences |
| `check-rules.py` | 19 files under `src/`, no fault |
| `check-text.ps1` | 540 files, ASCII with CRLF endings, this record among them |

**After the review and the merge of `dev`.** The test's model given the RsvdP bits 19:17 (xHCI 1.2, Table 7-5) and the fourteenth copy; then `dev` at `5fc44af` merged into the branch (`df268f3`), and run again there: `scripts/test-usb.ps1 -Rebuild`, 60 host tests with MSVC 6.0 and with Open Watcom 2, 120 runs, every one exit 0, `test_xhci_handoff` 0 failures with 0 build warnings with each, the same seven connection-manager suites alone with Open Watcom 2's warnings; the fourteen copies each failing it with both compilers, the counts above; `arrival.py check` with each of its three plans 0 differences (the src plan 224 regions, every manifest row matching its file); `ranges.py check` with its four maps 0 failures; the candidate's, `src-xhci98.json`'s and RDCUQUAL's comparisons 0 differences; the rule check 19 files, no fault; the text check 541 files, ASCII with CRLF endings.

## Not read

- The harness (`tests/harness`, QEMU): QEMU's xHCI has no USB Legacy Support capability (record 0013), so the change is not reached there.
- A firmware that serves the SMI on a machine, and the hand-back that raises it (record 0043, section 9, steps 2 to 6).
