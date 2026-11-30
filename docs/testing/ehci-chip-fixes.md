# WINUSB's three EHCI chip workarounds

What was run for design record 0020 (the AMD-8111's EHCI not taken by discovery; the SB600/SB700 A12 and VT6212 configuration bits set at the EHCI start) on branch `wt/ehci-quirks`, from `dev` at `d50c455`: the code at `7e56e05`, the host tests at `ff8649e`. Host tests are model readings on the build host.

**No emulator reading was made, and none is possible.** QEMU emulates none of the four chips (record 0020, section 6): its PCI EHCI models are Intel's, and it has no AMD-8111, ATI/AMD SB600 or SB700 SMBus or EHCI, or VIA VT6212 function, so the harness (`tests/harness`) cannot reach the new code. Nothing was read on a physical machine: none with one of these chips was available.

## The checks

| What | Result |
|---|---|
| `ranges.py check`, with `ranges.json` | 3 sources, 52 ranges, 43 edits (record 0020's one in `src/common/usbdisc.c`), 0 failures; `src/common/usbdisc.c` 0 differences |
| `ranges.py check --map scripts/arrival/hcd-ranges.json` | 0 failures |
| `arrival.py check --plan src-usbnt.json` | 7 files, 39,964 code tokens, 62 permitted regions (record 0020's two of `src/ehci/hcehci.c`), 0 differences |
| `arrival.py check`, the candidate's plan | 2 regions applied, 0 differences beyond them |
| `strip_compare.py`, `candidate/xhci98` | 121 files, 7 permitted regions, 0 differences |
| Self-tests: `arrival.py`, `ranges.py` | 0 failures each |
| Every tracked file | ASCII, no control byte but TAB, CR and LF |
| `scripts/build-usb.ps1`, the four kits (MSVC 6.0 with the NT 4.0 DDK and with the Windows 2000 DDK, WDK 7.1's amd64 compiler, Open Watcom 2) | every unit "ok" with each kit, no warning; the link of the objects under `src/` per toolchain: 24 unresolved names, 0 outside the seam |
| `src/ehci/hcehci.c` and `src/common/usbdisc.c` with Open Watcom 2 at rdc-usb-dos's options for its core image (`-q -bt=windows -mf -s -zl -ox -wx -we -zp4 -ei`) | no message |
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the eleven host tests (with `test_ehci_chip`) 0 failures each, 0 build warnings |

## The host tests against altered copies

Each copy of the branch's `src/` was altered at one place and `scripts/test-usb.ps1 -Compiler ow` run over it. The copies were made outside the repository and are not tracked.

| Altered | Failures | Where |
|---|---|---|
| discovery's rule removed (the AMD-8111's EHCI taken, as on `d50c455`) | `test_disc` 11 | the AMD-8111 case: the EHCI in the table, read past its class, written and mapped, linked to its companions, three controllers started, no line |
| discovery's rule by vendor alone (1022h) | `test_disc` 4 | the other AMD EHCIs not taken, a line logged for them |
| 1002:4396 fixed whatever the SMBus says | `test_ehci_chip` 16 | the scan not made; 53h written at SMBus revisions 3Ah, 39h, 40h, with none, beyond `RdcUsbMaxPciBus`, behind a kept function and at an alias |
| SMBus revision 3Ah taken too | `test_ehci_chip` 2 | 3Ah written and logged |
| the SMBus scan on bus 0 alone | `test_ehci_chip` 2 | the whole scan's count; the SMBus function on bus 3 not found |
| the SMBus scan reading functions 1 to 7 of every device | `test_ehci_chip` 2 | a kept function read past its identity and header type; an alias of a single-function device read |
| VT6212 at any revision | `test_ehci_chip` 4 | 4Bh read at revisions 5Fh, 70h, 00h, and the count at 60h |
| VT6212's 4Bh written when bit 5 is already set | `test_ehci_chip` 3 | written; the "already set" line missing, also at a second start |
| 53h written as 08h, the other bits lost | `test_ehci_chip` 2 | the kept bits, on the SB600 and the SB700 |
| the call moved after the BIOS hand-off | `test_ehci_chip` 2 | the fix after the hand-off's first configuration access, on both starts (it stays before the first register write: the hand-off writes no register) |

`test_ehci_chip.c` names `EhciChipFixes`, so it is not built against `d50c455`'s `src/`.

## Question 1's union

What was run for record 0020's question 1 as the maintainers answered it ("Union of both (Recommended)"), on branch `wt/ehci-quirks-2`, from `dev` at `6b8fa7a`, the code and its host tests at `5265ed4`: `EhciChipFixes` sets 53h bit 3 on 1002:4386 at any SMBus revision, and on 1002:4396 when the SMBus function 1002:4385 reads revision 3Bh, or 10h-1Fh, 3Ah or 3Bh (record 0020, section 3.2). Host tests are model readings on the build host; no emulator or machine reading, for the reasons above.

| What | Result |
|---|---|
| `ranges.py check`, with `ranges.json` | 3 sources, 52 ranges, 43 edits, 0 failures |
| `ranges.py check --map scripts/arrival/hcd-ranges.json` | 0 failures |
| `arrival.py check --plan src-usbnt.json` | 7 files, 40,014 code tokens, 62 permitted regions (record 0020's region of `src/ehci/hcehci.c` with the widened condition), 0 differences |
| `arrival.py check`, the candidate's plan | 2 regions applied, 0 differences beyond them |
| Self-tests: `arrival.py`, `ranges.py` | 0 failures each |
| Every tracked file | ASCII, no control byte but TAB, CR and LF |
| `scripts/build-usb.ps1`, the four kits | every unit "ok" with each kit, no warning; the link of the objects under `src/` per toolchain: 24 unresolved names, 0 outside the seam |
| `src/ehci/hcehci.c` with Open Watcom 2 at rdc-usb-dos's options for its core image (`-q -bt=windows -mf -s -zl -ox -wx -we -zp4 -ei`) | no message |
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the eleven host tests (with `test_ehci_chip`) 0 failures each, 0 build warnings |

Eight copies of the branch's `src/`, each with the condition on 1002:4396 altered, were run with `scripts/test-usb.ps1 -Compiler ow`, outside the repository and not tracked:

| The condition altered to | `test_ehci_chip` failures | Where |
|---|---|---|
| 3Bh alone (WINUSB's, as before the answer) | 6 | 3Ah, 10h and 1Fh not written, not logged |
| 10h-1Fh or 3Bh (3Ah left out) | 2 | 3Ah |
| 3Ah or 3Bh (10h-1Fh left out) | 4 | 10h and 1Fh |
| 10h-20h, 3Ah or 3Bh | 2 | 20h written |
| 0Fh-1Fh, 3Ah or 3Bh | 2 | 0Fh written |
| 10h-1Fh or 30h-3Fh (the whole SB700 range) | 6 | 39h, 3Ch and 30h written |
| 10h-1Fh or 3Ah-3Ch | 2 | 3Ch written |
| 10h-1Fh or 39h-3Bh | 2 | 39h written |

## Not read

- An emulator reading: none possible (above).
- A physical machine with an AMD-8111, an SB600, an SB700 or a VT6212.
- What the two bits do in the chips, and the AMD-8111's erratum: no datasheet or erratum read (record 0020, "What was read").
- The hosts with this core: rdc-usb-windows's NT 3.1 to 4.0 image and Windows 95 VxD, rdc-usb-dos's image, each when its `core.commit` moves; none needs a change (record 0020, section 4).
