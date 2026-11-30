# The controllers handed back to the firmware (record 0043, steps 2 to 6)

What was run for design record 0043, section 9, steps 2 to 5 (roadmap task 3.5), on branch `wt/hback2` from `dev` at `30bc4d2`, and what was read: the code of the four steps at `4b3b85d`, then `dev` at `e5884ef` merged (`c152b72`), every read of all ones refusing and OHCI's USBRESET held (`85e1680`), `dev` at `67ca322` merged (`6fba320`), and a read of all ones in every wait refusing (below); the host tests, altered copies and checks below are those of the fixed tree. Host tests on the build host and the checks, single readings; the harness's configurations of each controller in QEMU, emulator readings, single, which reach the starts' changes but not the hand-back (question 369).

## The changes

- **Step 2** (`cf8e74e`): `USB_BIOS_STATE`, the outcomes `USB_BIOS_*`, `HCD_OPS.BiosReturn` appended after `Resume`, `USB_HC.Bios` appended after `Retired`, and the declarations of `UsbBiosReturn` and `UsbBiosReturnAll`, in a block of their own in `src/include/usbnt.h`; in `src/common/usbdisc.c` the Command register noted by `AddControllerAt` before its write, the refusals of section 6 in their order, the preflight of each PCI device (section 7), the outcome logged, and the walk of all by type, OHCI, UHCI, EHCI, xHCI. Six edits of `scripts/arrival-usbnt/ranges.json`.
- **Step 3** (`05dc8e2`): the UHCI core's notes of `LEGSUP` before its first write, GRESET for 20 ms before HCRESET at every start, and `UhciBiosReturn` (HCRESET, the ports `000Ah`, the Command register, `LEGSUP` `8F00h` then `USBPIRQDEN` alone).
- **Step 4** (`55aaecc`): the OHCI core's notes, its start with a hand-back's request outstanding (only OwnershipChangeRequest until InterruptRouting reads set, within 1,000 ms), and `OhciBiosReturn`, the SMM driver's re-entry of OpenHCI 1.0a, section 5.1.1.3.6, with its retry.
- **Step 5** (`4b3b85d`): the EHCI and interim xHCI cores' notes in `EhciHandoff` and `XhciHandoff`, and `EhciBiosReturn` and `XhciBiosReturn` (the reset with HCHalted read set, xHCI's Controller Not Ready, the Command register, OS Owned written 0 whatever bit 13 reads).

Each core's steps are regions of `scripts/arrival-usbnt/permitted-src.json` (236 in all, from 226), the manifest's rows and the plan's records; WINUSB's lines have their rows in `docs/legal-provenance.md` (UHCI new, EHCI and xHCI extended). **All-ones reads refused, and OHCI's USBRESET held** (record 0043, "Every read of all ones, and the OHCI reset's hold"): a read of all ones at each core's Command-register helper, or at the last read of `USBLEGCTLSTS` (EHCI, xHCI), now refuses the hand-back with nothing more written and the controller still owed, where before the hand-back went on and cleared OS Owned; and the OHCI re-entry holds USBRESET for 50 ms, 500 counted stalls, before the request. Then a read of all ones in the wait for a reset (UHCI, EHCI, xHCI's HCRST and Controller Not Ready) or in the OHCI poll after the request refuses too, where before it ran out as a failed reset that then wrote the Command register, or as an unanswered request. Regions widened to hold them, 243 in all after the merges.

Questions 360 to 369 were decided under the maintainers' standing instruction, each its option (a). An independent review agreed with 360 and 363 to 369, and with 361 and 362 once the defects it found in the code were fixed ("The review's findings", below).

## The host tests

Five suites, new: `test_bios_order.c` (the shared layer over stub cores), `test_bios_uhci.c`, `test_bios_ohci.c`, `test_bios_ehci.c` and `test_bios_xhci.c` (each core over a register model, through `UsbBiosReturn`), their cases in `tests/host/README.md`. Each 0 failures with MSVC 6.0 and Open Watcom 2, 0 build warnings. `test_xhci_handoff.c` (step 1) passes unchanged.

**Against the code before the fixes.** Each core's suite built with its core as it was at `c26c541`: `test_bios_uhci` 3 failures, `test_bios_ohci` 4, `test_bios_ehci` 7, `test_bios_xhci` 7, the same with each compiler (the cases of an all-ones read at the Command register alone and at `USBLEGCTLSTS` alone, and the model's check of the USBRESET hold); and with its core as it was at `85e1680`, before the refusal in the waits: `test_bios_uhci` 2 failures, `test_bios_ohci` 1, `test_bios_ehci` 2, `test_bios_xhci` 4, the same with each compiler (the cases of an all-ones read in each wait).

**Against the cores before the change.** Each core's suite built with its core as it is on `dev` at `30bc4d2` (no `BiosReturn` in its table): `test_bios_uhci` 30 failures, `test_bios_ohci` 58, `test_bios_ehci` 27, `test_bios_xhci` 27, the same with each compiler. `test_bios_order` does not build against `dev`'s `usbdisc.c`, which has no entry.

**Altered copies.** 152 copies, each changing one behaviour of the change in one file (`usbdisc.c` 25, `hcuhci.c` 30, `hcohci.c` 36, `hcehci.c` 30, `hcxhci.c` 31; twelve added with the refusal at every read and the reset's hold: each helper's failure ignored or the helper going on after all ones, `USBLEGCTLSTS` read as all ones not refused, USBRESET not held or held 10 ms; six with the refusal in the waits: all ones not refused in each wait, and OHCI's poll taking all ones as routed), made outside the repository and not tracked, each built with its suite with MSVC 6.0 and with Open Watcom 2: every one fails it with both compilers, with the same count. In the first round, ten copies first survived, and the suites were given the cases that catch them before the final run: the refusals of a controller running, attached or kept when nothing is owed (M15, M18, M19); `Returned` not cleared by an OHCI start (O10); the EHCI status read of all ones not refused (E23) and xHCI's `HCCPARAMS1` check of all ones removed (X23, now caught by reads outside the window); a sleep in the reset's wait and a wait of one stall (E24, E26, X24: the models' resets now complete after several reads); an xHCI capability of another ID alone (X8).

`test_bios_order.c`, altered copies of `src/common/usbdisc.c`; failures, the same with each compiler:

| Copy | Failures |
|---|---|
| M1 UHCI before OHCI | 2 |
| M2 xHCI before EHCI | 1 |
| M3 no release pass | 6 |
| M4 a refusal stops the walk | 7 |
| M5 nothing owed counted | 1 |
| M6 preflight reads Running only | 7 |
| M7 a retired removed member blocks | 1 |
| M8 a retired present member passes | 2 |
| M9 a member not released passes | 3 |
| M10 a member with a device attached passes | 2 |
| M11 no preflight | 14 |
| M12 preflight with nothing owed | 2 |
| M13 relinquished again | 3 |
| M14 removed not refused | 4 |
| M15 kept not refused | 1 |
| M16 no release first | 6 |
| M17 a release answer lost | 2 |
| M18 running not refused | 1 |
| M19 attached not refused | 1 |
| M20 a table without BiosReturn refused | 1 |
| M21 a refusal's outcome not written | 12 |
| M22 busy before kept | 1 |
| M23 the Command register captured after the write | 1 |
| M24 all ones captured | 1 |
| M25 the walk's preflight after its hand-backs | 5 |

`test_bios_uhci.c`, of `src/uhci/hcuhci.c`; failures, the same with each compiler:

| Copy | Failures |
|---|---|
| U1 no global reset | 3 |
| U2 global reset 5 ms | 1 |
| U3 global reset before the halt | 1 |
| U4 noted after the first write | 30 |
| U5 Saved and Legsup at every start | 5 |
| U6 Owed cleared by a start | 11 |
| U7 Acquired not cleared by a start | 2 |
| U8 Returned not cleared by a start | 2 |
| U9 the enables' mask 0Fh | 2 |
| U10 no reset at the hand-back | 10 |
| U11 the ports not written | 2 |
| U12 the ports left enabled | 1 |
| U13 the Command register after LEGSUP | 2 |
| U14 the Command register not put back | 4 |
| U15 bus mastering left on | 1 |
| U16 the enables written back | 5 |
| U17 no 8F00h first | 1 |
| U18 a schedule register written | 1 |
| U19 bus mastering kept at a failed reset | 2 |
| U20 offered after a failed reset | 6 |
| U21 Owed kept after the hand-back | 4 |
| U22 Returned not set | 2 |
| U23 the outcome another | 3 |
| U24 a hand-back with nothing owed | 4 |
| U25 a sleep in the hand-back | 1 |
| U26 all ones not refused | 1 |
| U27 the table without BiosReturn | 20 |
| U28 the helper's failure ignored | 3 |
| U29 the helper going on after all ones | 3 |
| U30 all ones in the reset's wait not refused | 2 |

`test_bios_ohci.c`, of `src/ohci/hcohci.c`; failures, the same with each compiler:

| Copy | Failures |
|---|---|
| O1 Saved not noted | 15 |
| O2 Saved at every start | 1 |
| O3 Owed not set by the take-over | 64 |
| O4 Offered not cleared by the take-over | 2 |
| O5 Acquired not set | 17 |
| O6 a start ignores an outstanding request | 8 |
| O7 the outstanding request waited 100 ms | 1 |
| O8 a start masks before the request | 4 |
| O9 Offered kept after no answer at a start | 1 |
| O10 Returned not cleared by a start | 1 |
| O11 no step 0 | 3 |
| O12 a retry repeats every step | 2 |
| O13 HcControl not reset | 1 |
| O14 the interrupts not masked | 2 |
| O15 the status not cleared | 2 |
| O16 MasterInterruptEnable before the masks | 5 |
| O17 the Command register after the request | 8 |
| O18 memory decoding not kept | 1 |
| O19 OwnershipChange not enabled | 13 |
| O20 HceControl written | 3 |
| O21 the masks written again at the timeout | 6 |
| O22 a poll of ten | 5 |
| O23 a sleep in the poll | 1 |
| O24 Offered not set at the offer | 19 |
| O25 Owed kept when taken | 2 |
| O26 Returned not set | 1 |
| O27 all ones not refused | 1 |
| O28 a hand-back with nothing owed | 2 |
| O29 the table without BiosReturn | 45 |
| O30 a software reset in the hand-back | 1 |
| O31 USBRESET not held | 1 |
| O32 USBRESET held 10 ms | 1 |
| O33 the helper's failure ignored | 3 |
| O34 the helper going on after all ones | 3 |
| O35 all ones in the poll not refused | 1 |
| O36 all ones in the poll taken as routed | 2 |

`test_bios_ehci.c`, of `src/ehci/hcehci.c`; failures, the same with each compiler:

| Copy | Failures |
|---|---|
| E1 Saved not noted | 2 |
| E2 Saved at every take-over | 1 |
| E3 Owed not set by the take-over | 34 |
| E4 Acquired not set | 3 |
| E5 taken only from a BIOS that owned it | 2 |
| E6 Noted not set | 3 |
| E7 Acquired not cleared by a start | 1 |
| E8 Owed cleared by a start | 10 |
| E9 no capability check | 1 |
| E10 nothing owed not refused | 1 |
| E11 HCRESET without HCHalted | 1 |
| E12 no reset | 13 |
| E13 offered after a failed reset | 8 |
| E14 bus mastering kept at a failed reset | 2 |
| E15 the Command register after the offer | 7 |
| E16 the Command register not put back | 6 |
| E17 OS Owned cleared only with bit 13 | 1 |
| E18 OS Owned not cleared | 6 |
| E19 the outcome ignores bit 13 | 1 |
| E20 a write after the offer | 2 |
| E21 Owed kept | 1 |
| E22 Returned not set | 2 |
| E23 all ones not refused | 1 |
| E24 a sleep in the reset's wait | 1 |
| E25 the table without BiosReturn | 27 |
| E26 the reset's wait of one stall | 14 |
| E27 USBLEGCTLSTS all ones not refused | 4 |
| E28 the helper's failure ignored | 3 |
| E29 the helper going on after all ones | 3 |
| E30 all ones in the reset's wait not refused | 2 |

`test_bios_xhci.c`, of `src/xhci-interim/hcxhci.c`; failures, the same with each compiler:

| Copy | Failures |
|---|---|
| X1 Saved not noted | 2 |
| X2 Saved at every take-over | 1 |
| X3 Owed not set by the take-over | 37 |
| X4 Acquired not set | 2 |
| X5 Noted not set | 3 |
| X6 Returned not cleared by a start | 8 |
| X7 Owed cleared by a start | 9 |
| X8 no capability check | 1 |
| X9 the walk stops at the first capability | 1 |
| X10 nothing owed not refused | 1 |
| X11 HCRST without HCHalted | 1 |
| X12 no reset | 14 |
| X13 Controller Not Ready not waited for | 15 |
| X14 Controller Not Ready not checked | 2 |
| X15 offered after a failed reset | 9 |
| X16 bus mastering kept at a failed reset | 2 |
| X17 memory decoding not kept | 1 |
| X18 the Command register after the offer | 6 |
| X19 OS Owned cleared only with bit 13 | 1 |
| X20 the outcome ignores bit 13 | 1 |
| X21 a write after the offer | 2 |
| X22 Owed kept | 1 |
| X23 all ones not refused | 1 |
| X24 a sleep in the waits | 1 |
| X25 the table without BiosReturn | 30 |
| X26 the take-over's mask before record 0043 | 3 |
| X27 USBLEGCTLSTS all ones not refused | 4 |
| X28 the helper's failure ignored | 3 |
| X29 the helper going on after all ones | 3 |
| X30 all ones in HCRST's wait not refused | 2 |
| X31 all ones in Controller Not Ready's wait not refused | 2 |

## The checks

| Check | Result |
|---|---|
| `scripts/build.ps1`, the whole build with every kit named | `BUILD PASSED`, exit 0 |
| Its self-tests and `tests/test-checks.ps1` | every one `ok` |
| The text check | 560 files, ASCII with CRLF endings |
| The rule check | 19 files under `src/`, no fault |
| `scripts/test-usb.ps1` (the build's, every test rebuilt), MSVC 6.0 and Open Watcom 2 | 71 host tests with each, 142 runs, every one exit 0; 0 build warnings but the seven connection-manager suites of `candidate/xhci98/test` with Open Watcom 2's warnings, as on `dev` |
| `scripts/build-usb.ps1`, the four toolchains, and the link | every unit compiled, the link with no name outside the seam and the contract |
| The contract's compile-only checks, the identifier lengths, RDCUQUAL's build, the VxD helpers' compile check | pass |
| `arrival.py check --plan src-usbnt.json` | 7 files, 59,365 code tokens, 243 permitted regions, 0 differences, every manifest row matching its file |
| `arrival.py make --plan src-usbnt.json`, in a scratch copy | the seven files byte for byte; the manifest's rows of the four cores and of `src/common/usbhub.c` differ in their `design_record` column only, from the plan's records of those files, which the merges of records 0045 and 0046 did not bring up to date (as on `dev`; not changed here; record 0043's text is in both) |
| `ranges.py check`, `ranges.json` | 3 sources, 52 ranges, 122 edits, 0 failures; six destinations 0 differences |
| `ranges.py check`, `hcd-ranges.json`, `vxdhost-ranges.json`, `vxd-ranges.json`; `arrival.py check` (candidate) and with `harness-usbnt.json`; `strip_compare.py`, the candidate, `src-xhci98.json` and `rdcuqual.json` | 0 failures, 0 differences each |

## The harness (emulator readings)

Read once, on the tree of `4b3b85d`, before the merges of `dev` and the changes for all-ones reads and the reset's hold, and not read again: those changes touch only the hand-back's paths, which the harness does not reach, and the starts are as read.

`tests/harness/run_harness.py --only uhci ohci ehci-uhci ehci-ohci ehci xhci`, built with GCC 15.2.0 and GNU Binutils 2.46 in WSL, run in QEMU 11.1.0 (https://gitlab.com/qemu-project/qemu, commit `e470268ff4`), TCG, on the tree of `4b3b85d`; one QEMU at a time, each ended by the runner by its process id. Emulator readings, single.

| Configuration | Checks |
|---|---|
| `uhci` | 40, 0 failed |
| `ohci` | 41, 0 failed |
| `ehci-uhci` | 65, 0 failed, 1 not read (the hub's removal on a UHCI companion, QEMU 11.1.0 aborts, record 0010, C) |
| `ehci-ohci` | 57, 0 failed |
| `ehci` | 37, 0 failed, 2 not read (QEMU refuses a full-speed device on an EHCI alone) |
| `xhci` | 71, 0 failed, 1 not read (no USB Legacy Support capability under QEMU) |

311 checks, 0 failed, 4 not read. These read the starts as changed (UHCI's global reset before every reset, each core's notes), with every device enumerated and released; QEMU's controllers carry no USB Legacy Support capability, SeaBIOS sets no `LEGSUP` enable and QEMU emulates no SMM driver for OHCI, so nothing is owed in them, and the harness's `main.c` calls neither hand-back entry.

## The hand-back in the harness (step 6, emulator readings)

On branch `wt/hback6` from `dev` at `d62efb2`, whose only changes are in `tests/harness` (`bios.c`, new, and `run_harness.py`) and documents. `tests/harness/run_harness.py --only <the thirteen "-bios" configurations>` (tests/harness/README.md, "The hand-back to the firmware"), GCC 15.2.0 and GNU Binutils 2.46 in WSL, QEMU 11.1.0 (https://gitlab.com/qemu-project/qemu, commit `e470268ff4`), TCG. Emulator readings, single. Where a firmware owns a controller the harness played it: QEMU has none that does.

| Configuration | The firmware played | Checks | What the first hand-back answered |
|---|---|---|---|
| `uhci-bios` | `LEGSUP` `201Fh` | 44, 0 failed | `USB_OK`, NO_PROTOCOL; `LEGSUP` reads `2000h`, reset, halted, frame list base 0; writes `C0h` `8F00h`, `C0h` `2000h` (Command as found already) |
| `uhci-nopirq-bios` | `LEGSUP` `001Fh`, bus mastering off | 44, 0 failed | The same, `LEGSUP` `0000h`; writes Command `0103h` (as found, once), then `C0h` `8F00h`, `C0h` `0000h` |
| `uhci-unowned-bios` | nothing | 43, 0 failed | `USB_OK`, NOT_ACQUIRED, nothing written |
| `ohci-bios` | InterruptRouting | 46, 0 failed | `USB_ERR_TIMEOUT`, NO_ANSWER after 156 ms; `HcControl` 0, `HcInterruptEnable` `C0000000h`, OwnershipChangeRequest issued; still owed, offered |
| `ohci-nobm-bios` | InterruptRouting, bus mastering off | 46, 0 failed | The same, with Command `0103h` written once, as found |
| `ohci-unowned-bios` | nothing | 43, 0 failed | `USB_OK`, NOT_ACQUIRED, nothing written |
| `ehci-bios` | BIOS Owned | 42, 0 failed | `USB_OK`, SILENT; reset, halted, `CONFIGFLAG` 0; one write, OS Owned 0 (`6Bh`) |
| `ehci-smi-bios` | BIOS Owned and the SMI on OS Ownership Enable | 42, 0 failed | `USB_OK`, NOTIFIED; the same write |
| `ehci-unowned-bios` | nothing | 42, 0 failed | `USB_OK`, SILENT; owed all the same, since the start writes OS Owned |
| `ehci-uhci-bios` | `LEGSUP` `201Fh` on three companions; the EHCI as `ehci-smi-bios` | 96, 0 failed | `USB_OK`; UHCI NO_PROTOCOL each, then the EHCI NOTIFIED |
| `ehci-ohci-bios` | InterruptRouting; the EHCI as `ehci-smi-bios` | 66, 0 failed | `USB_ERR_TIMEOUT`; OHCI NO_ANSWER, then the EHCI NOTIFIED (the walk goes on) |
| `xhci-bios` | nothing (QEMU's xHCI has no capability) | 52, 0 failed | `USB_OK`, NO_CAPABILITY, nothing written |
| `xhci-ehci-uhci-bios` | as `ehci-uhci-bios`, beside an xHCI | 108, 0 failed | `USB_OK`; UHCI, EHCI, then xHCI NO_CAPABILITY |

714 checks, 0 failed. In every configuration: the first start's notes as the firmware played; `UsbShutdown` 0 and nothing kept; the lines in the order OHCI, UHCI, EHCI, xHCI; a second hand-back with no start between writes nothing for a controller relinquished (its outcome kept), and for the unanswered OHCI makes no configuration write and leaves every register as it read (its OwnershipChangeRequest bit is already set in QEMU, so the request's own write is not seen apart); the second start runs every controller, the devices enumerate again, each stick takes a block and the keyboard's key is read; after it a UHCI is owed nothing and an EHCI owed again; the OHCI's start waits for the outstanding request, logs `the firmware did not answer an outstanding ownership request; taking the controller` and runs, still owed; the second stop's hand-back answers NOT_ACQUIRED (UHCI), NO_ANSWER (OHCI), as before (EHCI) and NO_CAPABILITY (xHCI); no guest error.

**A finding.** QEMU's EHCI carries a USB Legacy Support capability (`HCCPARAMS` `00006880h`, EECP 68h, on `usb-ehci` and `ich9-usb-ehci1`), its bits plain read-write and no SMI behind them; records written before this one say it has none.

**Planted faults.** `--plant-bios`, a write of each controller after each hand-back: every one of the thirteen fails, 88 checks of 714.

**The harness's other configurations.** Every configuration, the thirteen included, in one run: 35 configurations, 1,830 checks, 0 failed, 18 not read (each with its reason, as in the records before). After `dev` at `db9d53b` was merged (the interrupt switch of record 0052 among it), the same run again: 35 configurations, 1,838 checks, 0 failed, 18 not read.

| Check | Result |
|---|---|
| `scripts/check-text.ps1` | `OK` |
| `arrival.py check --plan harness-usbnt.json` | 0 differences |

## The review's findings

On branch `wt/recfix` from `dev` at `e243ef1`. Host-only; not visible in a guest: the emulator's controllers do not read all ones at these reads.

- **Question 361.** `EhciHandoff` wrote `Saved` when it found the capability but set `Noted` only at its end, so that a read of all ones in the wait for the BIOS's release, or at `USBLEGCTLSTS`, ended the take-over with `Noted` clear and a later start could overwrite `Saved`. `Noted` is now set where `Saved` is written (`src/ehci/hcehci.c`).
- **Question 362.** `EhciBiosReturn` and `XhciBiosReturn` took CAPLENGTH, read with `MmioRd8`, as the operational registers' offset unchecked; a read of `FFh` now refuses the hand-back (`USB_ERR_NODEV`, `USB_BIOS_REFUSED`) before any register at that offset is read.
- **Found by the review of those fixes: the obligation after an interrupted take-over.** `EhciHandoff` set `Acquired` and `Owed` only after the wait for the BIOS's release, so that a read of all ones in that wait, after OS Owned was written, left the controller owed but not marked so, and a later hand-back answered `USB_BIOS_NOT_ACQUIRED` with OS Owned still set (record 0043, section 3: taken when OS Owned is written by the start). Both are now set before the OS Owned write, which follows on either path with no return between.
- **Found by the same review: the Command register at a reset that does not complete.** `UhciBiosReturn`, `EhciBiosReturn` and `XhciBiosReturn` turned bus mastering off through each core's helper, which writes nothing when the register reads `FFFFh` but returns nothing either, so the hand-back answered `USB_BIOS_RESET_FAILED`, not the refusal of question 362. Each now reads the register itself and refuses at `FFFFh`, nothing written (`src/uhci/hcuhci.c`, `src/ehci/hcehci.c`, `src/xhci-interim/hcxhci.c`).

New cases: in `test_bios_ehci.c`, a first take-over ended by all ones from `USBLEGSUP` in the release's wait (`Noted`, `Saved`, `Acquired` and `Owed` set; a hand-back with no take-over between relinquishing the controller; a take-over that finds BIOS Owned clear keeping `Saved`) and one ended at `USBLEGCTLSTS`, CAPLENGTH alone reading `FFh` at the hand-back, and HCRESET that never clears and a controller found running, each with the Command register reading all ones; in `test_bios_xhci.c`, CAPLENGTH alone reading `FFh`, and HCRST and Controller Not Ready that never clear and a controller found running, each with the Command register reading all ones; in `test_bios_uhci.c`, HCRESET that never clears with the Command register reading all ones. The byte-read models give `FFh` on CAPLENGTH alone.

`scripts/test-usb.ps1 -Rebuild`, MSVC 6.0 and Open Watcom 2: 85 host tests with each, 170 runs, every one exit 0, the five `test_bios_*` suites 0 failures with each; build warnings only in nine Open Watcom 2 runs of the connection-manager suites, which this change does not touch.

Altered copies, each undoing one fix, made outside the repository and not tracked, each built with the three suites with each compiler; the same counts with each (the suites not named, 0 failures):

| Copy | Failures |
|---|---|
| R1 EHCI's `Noted` set only at the end of the take-over | `test_bios_ehci` 4 |
| R2 EHCI's CAPLENGTH not refused | `test_bios_ehci` 1 |
| R3 xHCI's CAPLENGTH not refused | `test_bios_xhci` 1 |
| R4 EHCI's `Acquired` and `Owed` set only after the release's wait | `test_bios_ehci` 2 |
| R5 EHCI's Command register at a failed reset passing over all ones | `test_bios_ehci` 2 |
| R6 xHCI's, the same | `test_bios_xhci` 3 |
| R7 UHCI's, the same | `test_bios_uhci` 1 |

The arrival check's regions. The fixes change code in regions of `scripts/arrival-usbnt/permitted-src.json` (the take-over's notes in `EhciHandoff` and the region after them, and the regions that write `UhciBiosReturn`, `EhciBiosReturn` and `XhciBiosReturn`); that file is a check's plan, which the maintainers change, so its widening is not on this branch, and `arrival.py check --plan src-usbnt.json` on the branch reports the fixes as differences until it is applied. With it, on a copy of the branch's tree: 7 files, 62,127 code tokens, 426 permitted regions applied, 0 differences; `ranges.py check`, 0 failures. The three files' SHA-256 in `src/ARRIVAL-usbnt.tsv` are refreshed on the branch. The rule check, 161 files under `src/`, no fault; the text check, ASCII with CRLF endings; `scripts/build-usb.ps1`, the three cores compiled with each of the four toolchains, the link with no name outside the seam.

Not changed: the interim xHCI take-over, `XhciHandoff`, checks none of its reads for all ones (`HCCPARAMS1`, the capability, the wait for the release, `USBLEGCTLSTS`). Record 0043 sets no such rule for a take-over, and record 0042's (its section 5.2) is the EHCI core's; it is left as an open item. Closed since by question 1020 ("The take-over's reads of all ones", below).

WINUSB 1.4-pre read for both (`src/core/ehci.c` SHA-256 `8d71b68b82491a7781374a94b9e7587572051984fc51e77dac82711789ea95db`, `src/core/xhci.c` `804f0298e8b5555ac3ad148a5ba83d33d6e231b55217149405d292d21bee4192`): neither is in code taken from it. Its `legacy_release` and `bios_release` keep no first copy of the firmware's state and read no CAPLENGTH; its starts read CAPLENGTH unchecked (`ehci_start` and `xhci.c` line 1222; `src/nt/src/hcehci.c` line 362, `src/nt/src/hcxhci.c` line 631), outside any hand-back.

## The take-over's reads of all ones (question 1020)

On branch `wt/xhoff` from `dev` at `0e245d2`. Host-only; not visible in a guest: the emulator's controllers do not read all ones at these reads, and QEMU's xHCI offers no USB Legacy Support capability (record 0013).

The change (record 0043, "The take-over's reads of all ones"): `XhciHandoff` in `src/xhci-interim/hcxhci.c` returns `BOOLEAN`, `FALSE` at the first read of all ones (`HCCPARAMS1`, a capability's first dword, the legacy capability in the wait for the release, read once a pass, `USBLEGCTLSTS`, a Supported Protocol dword 2 or PSI dword), nothing more read or written; `XhciStartUp` logs "xhci: controller gone at the hand-off" and answers `USB_ERR_NODEV`; `Noted` set where `Saved` is written, `Acquired` and `Owed` before the OS Owned write. Nine regions of `scripts/arrival-usbnt/permitted-src.json` for the file (three merged into one at source lines 564-579, two widened, six added: 94 for the file, from 90), the manifest's row of `src/ARRIVAL-usbnt.tsv` (its SHA-256, 94 regions).

New cases in `test_bios_xhci.c` (`TakeOver`), through `XhciStart` where the start answers: `HCCPARAMS1` all ones; the legacy capability's first read; its first read in the wait, then a later take-over keeping `Saved` and a hand-back with no take-over between relinquishing the controller; its fourth read in the wait of a firmware that never releases; a firmware that never releases (forced after 1,000 ms, `USBLEGCTLSTS` written after); `USBLEGCTLSTS`; a capability of another ID; a Supported Protocol capability read whole, its dword 2 and its PSI dword; a read of all ones after a take-over noted. The model gained a Supported Protocol capability (USB 3, ports 1 and 2, one PSI), a firmware that never releases, and all ones at each of these reads.

`scripts/test-usb.ps1 -Rebuild`, MSVC 6.0 and Open Watcom 2: 86 host tests with each, 172 runs, every one exit 0; `test_bios_xhci` and `test_xhci_handoff` 0 failures with each.

Altered copies of `src/xhci-interim/hcxhci.c`, each undoing one part, made outside the repository and not tracked, each built with `test_bios_xhci.c` and `test_xhci_handoff.c` with each compiler; the same counts with each compiler, `test_xhci_handoff` 0 failures against every copy (it reads no all ones):

| Copy | `test_bios_xhci` |
|---|---|
| X1 `HCCPARAMS1` not tested | 4 failures |
| X2 a capability's first dword not tested | 5 failures |
| X3 the wait's read not tested | 6 failures |
| X4 `USBLEGCTLSTS` not tested | 2 failures |
| X5 a Supported Protocol dword 2 not tested | 2 failures |
| X6 a PSI dword not tested | 3 failures |
| X7 `Noted` set only at the end | 3 failures |
| X8 `Acquired` and `Owed` set after the OS Owned write and the wait | 2 failures |
| X9 the start passing over `FALSE` | 12 failures |
| X10 the file as on `dev` | does not build: `XhciHandoff` returns nothing there |

The arrival check, `arrival.py check --plan src-usbnt.json`: 7 files, 62,272 code tokens, 433 permitted regions applied, 0 differences; `arrival.py check` (the candidate), 0 differences; `ranges.py check`, 0 failures; the rule check, 163 files under `src/`, no fault; the text check, 613 files, ASCII with CRLF endings; `scripts/build-usb.ps1`, every unit ok with the Windows 2000 DDK, WDK 7.1 and Open Watcom 2, `hcxhci.c` among them, the link with 0 names outside the seam; the NT 4.0 DDK is not on the machine these ran on, so its column was skipped and the script exits 1 for that alone (its line 361).


## The start's reads before the take-over, and its wait for Controller Not Ready (questions 1040 and 1041)

On branch `wt/xhoff2` from `wt/xhoff` at `abbc7c9`. Host-only; not visible in a guest: the emulator's controllers do not read all ones at these reads, and a start that succeeds makes the same reads in the same order as before.

The change (record 0043, "The start's reads before the take-over, and its wait for Controller Not Ready"): `XhciStartUp` in `src/xhci-interim/hcxhci.c` reads `CAPLENGTH`, `RTSOFF`, `DBOFF`, `HCSPARAMS1`, `HCSPARAMS2`, the dword holding `HCIVERSION` and `HCCPARAMS1` through `XhciCapRead` before it allocates its private state, the first of all ones ending the start with "xhci: controller gone at its capability registers" and `USB_ERR_NODEV`, nothing more read, nothing written, nothing allocated; its wait for Controller Not Ready after the take-over is `WaitOpEnd`, whose answer -1 for a read of all ones ends the start with "xhci: controller gone while waiting for it to be ready" and `USB_ERR_NODEV`, its bound still `USB_ERR_IO`. Five regions of `scripts/arrival-usbnt/permitted-src.json` added for the file (source lines 215-232, 620, 631-633, 637-643, 647-650) and two widened (617 and 624): 99 for the file, from 94; the manifest's row of `src/ARRIVAL-usbnt.tsv` (its SHA-256, 99 regions).

New cases in `test_xhci_halt.c`: in `AllOnes`, the controller that reads all ones at the start now makes one read (`CAPLENGTH`), allocates nothing and is logged as gone; `CapGone`, a controller removed at each of the seven reads in turn (refused at that read, the reads before it in their order and none after it, nothing written, no take-over, at once, nothing allocated, the notes of an earlier take-over kept and the start's report cleared, logged once, bus mastering as the firmware left it, not kept, the release after it reading nothing), and a start that succeeds reading the seven first, in their order; `CnrGone`, a controller removed in the wait for Controller Not Ready at its third read, at its read after the 1,000 ms bound and at its first read (`USB_ERR_NODEV` at that read, no other register read, nothing written, logged as gone and not as not ready, not kept). The model gained a removal at a given read of the capability registers or of `USBSTS`, or at the first read of `USBSTS` from a given time. In `test_bios_xhci.c` (`TakeOver`): `HCCPARAMS1` all ones at the start's read (refused there, nothing allocated) and at the take-over's own read alone; `HCCPARAMS1` read by the start and all ones at the take-over's read (refused at the hand-off); a controller gone at the start, then the hand-back (`USB_ERR_NODEV`, `USB_BIOS_REFUSED`, not kept, nothing written, still owed). The case "Controller Not Ready for good" (`NotReady`) still answers `USB_ERR_IO`.

Host suites rebuilt with MSVC 6.0 and Open Watcom 2 (`scripts/test-usb.ps1 -Rebuild`, log `test-usb-1.log`, exit 0): every suite 0 failures on both compilers, 172 suite runs exit 0; `test_xhci_halt`, `test_bios_xhci` and `test_xhci_handoff` 0 failures, 0 build warnings on each. Mutants: the altered copies of `hcxhci.c` (`alt-results.log`, built on both compilers; the same counts on both) fail the new cases: `alloc` (halt 15, bios 4), `caplen` (halt 3), `cnrio` (halt 6), `cnrreread` (halt 2), `dwords` (halt 24, bios 1), `hoffhcc` (bios 6), `dev` (halt 40, bios does not build), `xhoff` (halt 37, bios 4); `test_xhci_handoff` 0 in all. `check-text` OK (613 files); `build-usb` per-unit compiles ok on MSVC 6.0 and Open Watcom 2, the NT 4 kit not present on this machine (as on `wt/xhoff`). Arrival and range checks: `arrival.py check --plan src-usbnt.json` 0 differences, candidate arrival 0, `ranges.py check` 0 failures, `check-rules` 163 files OK. Run on this machine, the second machine not used.

## EHCI after a failed ownership write

The EHCI register model in `tests/host/test_ehci_ct.c` covers hand-back
from a failed start with the firmware's schedule running or halted. A
failed or unverified assertion of OS Owned leaves USBCMD, CONFIGFLAG
and PCI Command untouched if OS Owned reads clear at hand-back. In
particular, bus mastering stays enabled. Timeout and busy cases keep
the hand-back owed until the model asserts OS Owned late. The uncounted
USBLEGCTLSTS case relatches an R/WC status bit between the write and
the enable readback.

The host suites ran serially on MSVC 6.0 and Open Watcom 2, with 159
passing legs per compiler, including 1,428 EHCI checks per compiler.
Two isolated altered copies built with MSVC 6.0 failed the EHCI suite:
skipping the ownership check failed 28 assertions, and verifying the
R/WC status in addition to the enables failed one.

The Windows 18.6-R reading still owes the behavior of the firmware
semaphores. It should record whether the forced BIOS Owned clear is
confirmed when the initial wait expires. The core logs an unconfirmed
uncounted forced clear and continues with takeover. On Windows 2000 and
XP, if firmware reasserts BIOS Owned after the forced clear and both
semaphores are set at hand-back, record the OS Owned clear and whether
USBCMD and CONFIGFLAG were left alone.

## EHCI quirk and PCI Command write results

The fake PCI host in `test_ehci_ct.c` exercises the AMD and VIA quirk
bits and both directions of Bus Master Enable. It supplies counted
success, an uncounted write that applies, an uncounted write that does
not apply, a reported write error, and a write whose read-back fails.
The test checks the register and the log. An unconfirmed emergency
bus-master clear during failed hand-back logs the failure and still
reports RESET_FAILED. The suite passed 1,533 checks on MSVC 6.0 and
Open Watcom 2.

## EHCI late OS Owned and a blocked assertion

The EHCI register model applies the timed-out assertion after release.
Hand-back reads HCCPARAMS and clears OS Owned without accessing the
operational registers or writing PCI Command. This holds with a running
firmware schedule, with the schedule halted and BIOS Owned still set,
and after BIOS Owned clears. The model also times out a VIA chip-fix
write and rejects the following ownership write with BUSY. Hand-back
reports NOT_ACQUIRED, clears Owed and leaves PCI configuration untouched.

The core host suites passed 159 legs each on MSVC 6.0 and Open Watcom 2.
The EHCI suite passed 1,572 checks per compiler with no build warnings.
The failed-resume case counts every MMIO access to verify that resume
retires the run while leaving those registers alone.

The ownership-gate host cases then brought the EHCI suite to 1,596
checks on each compiler, with no failures or build warnings. All 159
host legs passed per compiler. With MSVC 6.0, three isolated altered
copies removing one relinquish condition each (BIOS Owned set, assertion
pending, or assertion unconfirmed) each failed one EHCI check. A fourth
copy that discarded pending state on BUSY failed three EHCI checks.

## EHCI hand-back after firmware reclaim

The host model completes a takeover, then models firmware reclaim
before a fresh start. A timed-out VIA chip-fix write blocks the next OS
Owned assertion. Hand-back reads only HCCPARAMS in the MMIO window. It
reports NOT_ACQUIRED, clears Owed, leaves Returned clear and writes
nothing. The successful relinquish cases also check that OsOwnedSeen and
OsOwnedPending both clear.

All 159 host legs passed on each of MSVC 6.0 and Open Watcom 2.
The EHCI suite passed 1,609 checks per compiler with no build warnings.
On MSVC 6.0, keeping stale ownership evidence after the blocked
assertion failed one check. Omitting either flag clear after successful
relinquish failed two checks per altered copy.

## EHCI hand-back with OS Owned still set

The host model keeps OS Owned set after a successful takeover and stop.
A timed-out VIA chip-fix write blocks the next OS Owned assertion, and
OsOwnedSeen stays set. Hand-back while the write is pending resets
EHCI, drops CONFIGFLAG and leaves hand-back owed when the PCI Command
restore is blocked. Once the write is no longer pending, the retry
issues HCRESET, leaves CONFIGFLAG clear, restores PCI Command and
clears OS Owned.

All 159 host legs passed on each of MSVC 6.0 and Open Watcom 2.
The EHCI suite passed 1,620 checks per compiler with no build warnings.
An isolated MSVC 6.0 copy
that discarded OsOwnedSeen on every BUSY failed four checks covering
ownership evidence, reset and CONFIGFLAG, and the PCI Command restore.

## Not read

- A firmware that takes a controller back on a machine (record 0043, section 10, "Readings later"; question 15).
- The embedders' calls of the entries (rdc-usb-dos, rdc-usb-windows), each by its own record or task.
