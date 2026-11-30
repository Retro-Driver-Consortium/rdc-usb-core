# Discovery passes over a function the host keeps from the core

What was run for design record 0014 (the scan of `UsbInit` reads nothing more of a function whose identity the host answers with `OS_PCI_ID_HIDDEN`, and still visits its device's other functions as the header type says) on branch `wt/disc`, from `dev` at `fdc97bd`: the code at `0d127ad`, the seam's comment at `305c588` (no code changed by it), the host test at `bfd447b`. Everything below was run on that last tree; the readings of the branch's first form (the test at `b5252cf`, 14 cases with counts only) are replaced by these. Host tests are readings on a model of PCI configuration space on the build host; the harness readings are **emulator readings**, in QEMU, each configuration read **once** (a single reading). Nothing was read on a physical machine or in an operating system, and no host that keeps a function from the core was run for the readings above: the Windows 95 host's change is rdc-usb-windows's, read there (see "Read again on dev, and the specification checked").

## The checks

| What | Result |
|---|---|
| `ranges.py check`, with `ranges.json` | 3 sources, 52 ranges, 36 edits (34 and record 0014's two), 0 failures; `src/common/usbdisc.c` and `src/include/usbos.h` 0 differences |
| The same with `fdc97bd`'s `ranges.json` against the branch's `src/` (read on the branch's first form) | 2 failures, the two insertions, each named at its line: the check sees the change where the map does not carry it |
| `ranges.py check --map scripts/arrival/hcd-ranges.json` | 0 failures |
| `arrival.py check`, the candidate's plan | 2 regions applied, 0 differences beyond them |
| `arrival.py check --plan src-usbnt.json` | 7 files, 38,827 code tokens, 50 permitted regions, 0 differences |
| `arrival.py check --plan harness-usbnt.json` | 6 files, 3,401 code tokens and 30 script lines, 24 permitted regions, 0 differences |
| `strip_compare.py` (`candidate/xhci98`) | 121 files, 619,324 code tokens and 260 script lines, 7 permitted regions, 0 differences; 16 files made from ranges left to `ranges.py` |
| Self-tests: `strip_compare.py` (51 checks), `apply_renames.py` (33), `find_citations.py` (42), `ranges.py`, `arrival.py` | 0 failures each |
| `scripts/build-usb.ps1`, MSVC 6.0 with the NT 4.0 DDK and with the Windows 2000 DDK, WDK 7.1 for amd64, Open Watcom 2 | every unit ok, no warning; the link of every object under `src/` 24 names unresolved with each kit, none outside the seam: the same 24 as before, no service added |
| `tests/compile/build-contract.ps1`, the five legs | every compile ok |
| `usbdisc.c` with Open Watcom 2 at rdc-usb-dos's options for its core image (`-q -bt=windows -mf -s -zl -ox -wx -we -zp4 -ei`) | no message |
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the eight host tests (`test_class`, `test_ohci_handover`, the four `test_irq_*`, `test_xhci_halt`, `test_disc`) 0 failures each, 0 build warnings |

No manifest was regenerated: the two files changed are destinations of the range map, not rows of `src/ARRIVAL-usbnt.tsv`, and no arrived-whole file changed.

## The host test, case by case

`tests/host/test_disc.c`, 0 failures with both compilers. A scan read is a read of the identity (offset 0, four bytes), the class (offset 8, four bytes) or the header type (offset `0Eh`, one byte); the counts are the test's own, checked exactly. "Trace" marks the four cases in which every read and write, the scan's and `AddControllerAt`'s, is compared in order (bus, device, function, offset, size) with a trace written out in the test. Bus 0 only unless said.

| Case | Found | Scan reads | What else is checked |
|---|---|---|---|
| Single-function devices: a UHCI, a display device, an OHCI | the two controllers | 38 | functions 1 to 7 of no device read; the controllers' BARs, interrupt line and command register as before |
| Multi-function devices: UHCI at 1D.0 to 1D.2 and EHCI at 1D.7; a bridge at 07.0 with IDE at 07.1 and UHCI at 07.2; an xHCI | six | 57 | trace; the three companions linked to their EHCI, the other UHCI not; started xHCI, EHCI, then UHCI |
| Function 0 kept (1D.0), controllers at 1D.1, 1D.2 and 1D.7 | the three | 43 | trace; the kept function read twice (identity, then header type), never written, mapped or added; the companions given linked |
| Function 0 kept, a controller at function 2 alone | the one | 41 | as above, without the trace |
| Function 0 kept, a single-function device | none, `UsbInit` returns `USB_ERR_NODEV` | 33 | trace; its functions 1 to 7 not read; nothing written anywhere |
| Functions 1 and 2 kept, one by the value and one by all ones | 1D.0 and 1D.7 | 42 | trace; each kept function read once |
| Function 0 hidden by all ones, as a host did before | none | 32 | the device left after one read, as before the change |
| Function 0 kept, header type `01h`, a UHCI at function 1 | none | 33 | bit 7 is clear: function 1 never read |
| Function 0 kept, header type `81h`, an OHCI at function 1 | the one | 41 | |
| Identities beside the value: `0002FFFFh`, `0000FFFFh`, `FFFEFFFFh`, `FFFF0001h`, each a controller the host shows | the four | 40 | present functions, taken as before, `0002FFFFh` with its vendor and device ID: the absent test and the test for the value each compare all 32 bits |
| The value answered by a function the host does not keep, a UHCI | none | 33 | passed over: read at its identity and header type, never written (the scan before record 0014 took it, below) |
| The rule broken: function 0 kept, its header type answered all ones, a multi-function device | the three | 43 | all ones has bit 7 set: the other functions are read |
| The rule broken on a single-function UHCI that answers at every function number | **seven, the aliases** | not counted | the controller the host meant to leave alone is taken at functions 1 to 7: what the true header type prevents |
| The same device with the rule kept | none | 33 | functions 1 to 7 not read, nothing written |
| A device not there, and one whose function 0 reads zero with a UHCI at function 1 | none | 32 | one read at each of the 32 devices; functions 1 to 7 not read |
| An empty machine, `RdcUsbMaxPciBus` at its default | none | 8,192 | no other read; no function 1 to 7 read; nothing written |
| Buses at the default: a PCI-to-PCI bridge on bus 0, an OHCI on bus 1, a multi-function bridge with an EHCI beside it on bus 5 | the two | 8,206 | the bridge read as any device (three reads) and not written: the scan walks the bus numbers |
| The same with `RdcUsbMaxPciBus` 0 | none | 34 | no bus but 0 read |
| Function 0 kept on bus 2, an OHCI at function 1 | the one | 105 | |
| `RdcUsbDisableControllers` 1 (no UHCI), 1D.0 kept | the EHCI | 43 | the UHCI functions not written |

**A device that is truly not there costs one read, as before: its functions 1 to 7 are never read.** That is checked in every case by the counts, and by name in seven.

## The same test against the parent and against altered copies

Built with Open Watcom 2, the test's source unchanged:

| Built against | Failures | Where |
|---|---|---|
| this branch's `src/` | 0 | |
| `fdc97bd`'s `src/` (the scan before record 0014; `OS_PCI_ID_HIDDEN` given on the compiler's command line) | 32 | only in cases in which a function answers the value, eleven of the twelve (the twelfth, the rule broken on a device that aliases, takes the seven aliases there too). In ten the host keeps it: the kept function's class is read, one scan read more per such function, so the counts, "read only at its identity and header type" and the three traces with a kept function fail, at the read where the class is read in place of the header type or the next function; what is found is the same. In the eleventh, the value answered by a UHCI the host does not keep, the parent **takes the controller**: that is the one difference in what is found, and record 0014 states it. Every case in which no function answers the value passes, the multi-function trace included: the same functions found and the same reads in the same order |
| the branch with functions 1 to 7 always read when function 0 is not there (option (b)) | 35 | every count and all four traces (at the second read: 00:00.1 in place of 00:01.0); functions 1 to 7 of single-function and absent devices read; an empty machine no longer 8,192 reads; the device whose function 0 reads zero, and the one hidden by all ones, give up a controller |
| the branch with a header type that is not zero taken for bit 7, at a kept function 0 | 3 | the case of header type `01h` alone: function 1 read and its controller taken |
| the branch with any identity whose vendor half is `FFFFh` taken for the value | 4 | the case of the identities beside the value alone: `0002FFFFh`, `0000FFFFh` and `FFFEFFFFh` not taken |

The parent's tree and the altered copies were made outside the repository and are not tracked; each altered copy changed only `src/common/usbdisc.c`.

## The harness

Built with GCC (`gcc (Ubuntu 15.2.0-16ubuntu1) 15.2.0`) and GNU Binutils in WSL, the five images with no output from any unit or link; run in QEMU 11.1.0 (https://gitlab.com/qemu-project/qemu, commit e470268ff4), TCG, the harness's defaults, the 14 configurations one after another; each QEMU killed by its process id at the end of its configuration. Run once on the branch's first form and once on this tree, whose `src/` differs from it by a comment; the two runs read the same.

| | Checks | Pass | Fail | Not read |
|---|---|---|---|---|
| This branch | 568 | 556 | 0 | 12 |
| `dev` at `fdc97bd` (`docs/testing/xhci-firmware-halt.md`, its branch as merged) | 568 | 556 | 0 | 12 |

The controllers found: 25 lines "found ... at bus:device.function" over the 14 configurations, among them the multi-function device of `ehci-uhci` and `xhci-ehci-uhci` (UHCI at 00:1d.0, 00:1d.1 and 00:1d.2, EHCI at 00:1d.7). Compared line for line (type, address, identity, interrupt line, base) with the serial logs kept from a run of the harness made for record 0012, which are not this repository's and not a run of `fdc97bd` itself: the same in every configuration. The harness's host answers `OS_PCI_ID_HIDDEN` for nothing and QEMU's devices do not, so the new branch is not reached there; what the run shows is that nothing else moved.

## Read again on dev, and the specification checked

Run on a tree made from `dev` at `ef1986f` with one change, to the text of record 0014 (no code, no test and no range map changed). `scripts/test-usb.ps1` with every test built again (`-Rebuild`), MSVC 6.0 and Open Watcom 2: 85 host tests with each compiler, every one exit 0 and 0 failures; `test_disc` 0 failures with both, 0 build warnings with both. Open Watcom 2 gave build warnings for nine of the connection manager's suites (`test_tbt_ring`, `test_tbt_icm`, `test_u4xd`, `test_u4cm`, `test_u4v2`, `test_tbt_adapt`, `test_tbt_park`, `test_tbt_select`, `test_tbt_hw`), none for `test_disc`; MSVC 6.0 gave none. `scripts/check-text.ps1`: 609 files, ASCII with CRLF endings. These are host readings on a model of configuration space; the harness was not run again: the branch harness reading above used `bfd447b`, based on `fdc97bd`, and `src/` has changed since for other records, so it says nothing of `dev`; `test_disc`'s passing on this tree is what shows the scan as it now stands.

**The PCI Local Bus Specification, read from a copy of revision 2.3** (`pci23.pdf`, 4,525,359 bytes, SHA-256 `db2e7dc54effb89aeb452c24064355827a7e93bd7438d35bde4efdaa252ab5ee`, third-party, not tracked), converted to text and read. It is not revision 3.0, which record 0014 first cited as reported; the page numbers differ and revision 3.0 was not read. Each entry of the record was found in revision 2.3:

| Entry of record 0014 | Revision 2.3 |
|---|---|
| Section 3.2.2.3.4: a multi-function device implements function 0 | printed page 35: multi-function devices are "required to always implement function 0" |
| Section 3.2.2.3.4: bit 7 of function 0's header type tells software whether to look at the other functions | printed page 35: clear, "no more functions for that Device Number will be checked"; set, "all remaining Function Numbers will be checked" |
| Section 3.2.2.3.4: a single-function device may answer at every function number as the same function | printed page 35: it "may optionally respond to all function numbers as the same function" or respond to function 0 only |
| Section 6.2.1: a vendor ID of `FFFFh` is invalid; the header type's bit 7 | printed page 196: "0FFFFh is an invalid value for Vendor ID"; bit 7 "is used to identify a multi-function device" |
| Section 6.1: absence is detected by the vendor ID, all ones being adequate | printed page 194: "Since 0FFFFh is an invalid Vendor ID, it is adequate for the host bus to PCI bridge to return a value of all 1's" |

The record's page numbers (53 and 54, 216, 214, as reported from revision 3.0) are 19 to 20 pages later than revision 2.3's; the section numbers are the same. A difference between revisions 2.3 and 3.0 in these sections is not excluded by this reading.

**The Windows 95 host.** Read in rdc-usb-windows (`docs/testing/rdcuhcd-hidden-function-discovery.md`), not here: emulator readings in QEMU, each start read once (single). With function 0 a UHCI that Windows' driver serves, the VxD kept it from the core and the core found and started the UHCI at function 1, which had no driver, and enumerated devices on its ports; the same machine with the image at the earlier pin did not find it. The EHCI whose companion Windows serves was left alone, its log line and admission read; EHCI is not built into that image, so what is driven did not differ (question 80). These close the Windows 95 host's items below, as emulator readings.

## Not read

- The NT 3.1 to 4.0 image and the DOS image at this commit: their own builds, when their pins move. Neither host answers the value; both pass configuration reads through.
- A physical machine, with a function that Windows keeps and a sibling it does not; a device that answers at every function number.
- The PCI Local Bus Specification, revision 3.0: only revision 2.3 was read (above). EHCI 1.0's sections 2.3.8 and 4.2.1 were read from the copy the record names.
- `tsyncrundown.py` was not run: it reads `usbxfer.c`, which did not change.
