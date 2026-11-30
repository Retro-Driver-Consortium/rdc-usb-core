# The OHCI core's opt-in OUT packet budget (record 0009)

What was run for design record 0009 (task 3.7), the setting `RdcUsbOhciOutPackets`, on branch `wt/ohciout`, and what was read. It ticks task 3.7 alone, for the work that task still had (the host test, the record, the readings); it says nothing of Phase 3's other tasks or of its exit. Host tests and compiles on the build host; the harness in QEMU, emulator readings, single. No physical reading (roadmap question 15).

## The code read

The budget's code is on `dev` (`src/ohci/hcohci.c`, merged from the branch that drafted it, with records 0010, 0012, 0018, 0024 and 0029 in the same file); this branch changes no line of `src/ohci`. It was read against the maintainers' answers:

- Questions 1 to 4: `OhciStart` reads `OsGetConfig("RdcUsbOhciOutPackets", 0)`, raises 1 and 2 to `OHCI_OUT_MIN` (3) and logs the budget when it is not 0; with 0 the TDs are WINUSB 1.4's. The harness passes 32.
- Question 22 (the length 0 of an aborted transfer): `CheckEd` queues no next part while `OhciCancel` runs (`Cancelling`), and leaves the transfer to `UsbCancelPipe`, which completes it aborted with length 0, whether parts had retired or not.
- Question 23 and record 0024 (question 40): `CheckEd` continues a transfer, as it completes one, only when every TD of the part the controller retired has come back from the done queue, and `QueueTds` takes only TDs the done queue has returned; a part that finds too few answers `USB_ERR_BUSY`, which `CheckEd` turns into the transfer's `USB_ERR_IO` with the bytes of the parts retired; no state of the pipe is kept, and a later submission is refused only when it needs more TDs than are free (record 0009, section "A later part that finds no TD", roadmap question 85).

No change of the code was needed. The setting is now entry 1 of the contract's table of settings (`RDCU_SET_OHCI_OUT_PACKETS`, default 0, table version 2; record 0009, section "The setting in the contract's table of settings", roadmap question 84); no core reads that entry yet.

## The host test

`tests/host/test_ohci_parts.c` (`tests/host/README.md`), built and run by `scripts/test-usb.ps1`.

| Build | Result |
|---|---|
| MSVC 6.0 | 0 failures, 0 build warnings |
| Open Watcom 2 | 0 failures, 0 build warnings |

Against altered copies of `src/ohci/hcohci.c` (Open Watcom 2), each made outside the repository and not tracked, each failing it:

| Altered copy | Failures |
|---|---|
| the setting not read (budget always 0) | 29 |
| a budget of 1 or 2 not raised to 3 | 5 |
| no `Cancelling` check in `CheckEd` (a poll during the cancel's wait queues the next part) | 1 |
| the bytes of the parts retired not carried (`X->Hc[2]`) | 12 |
| a later control data part queued DATA1 in place of the carry | 7 |
| the STATUS queued in every control part | 75 |
| no steps kept for the SETUP and the STATUS of a control part | 12 |
| IN transfers split as well | 3 |
| a part continued before the done queue returns its TDs | 2 |
| a part one byte past a multiple of the packet size | 12 |
| the SETUP queued in every control part | 74 |
| a cancelled transfer completed with the bytes of the parts retired | 1 |
| only the first TD of a part waited for before the next part (a part of two TDs, the second back at a later write-back) | 1 |

## The checks

At `eeb2d4e`, `scripts/build.ps1` with the kits found (the NT 4.0 DDK not among them): every self-test passed, with `tests/test-checks.ps1`; the text check (400 files) and the rule check (17 files under `src/`) passed; every file under `src/` built by a step. The build stops at `scripts/build-usb.ps1` because the NT 4.0 DDK was not found; the steps after it were run one by one.

| Check | Result |
|---|---|
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the 21 host tests (with `test_ohci_parts`) 0 failures each, 0 build warnings; run again after the case of a part of two TDs was added to `test_ohci_parts.c`, with the same result |
| `scripts/build-usb.ps1` | every unit ok with the Windows 2000 DDK, WDK 7.1 and Open Watcom 2; the link of `src/` 25 unresolved names, 0 outside the seam, with each; the NT 4.0 DDK not found |
| `tests/compile/build-contract.ps1` | every unit ok with the kits found (the contract's table of settings at version 2, filled by the compile-only host); the NT 4.0 DDK not found |
| `scripts/check-idlen.ps1` | ok; the longest identifier still 37 characters (`RDCU_SET_OHCI_OUT_PACKETS_DEFAULT` is 33) |
| `scripts/build-rdcuqual.ps1` | ok |
| `strip_compare.py` (candidate `xhci98`), `apply_renames.py --check-map`, `ranges.py check` with `hcd-ranges.json` and with `ranges.json` | 0 differences, 0 failures |
| `arrival.py check` with the candidate's plan, `src-usbnt.json` (197 regions) and `harness-usbnt.json` | 0 differences beyond the permitted ones |
| `strip_compare.py` with `rdcuqual.json` | 0 differences |

## The harness

`tests/harness/run_harness.py --only ohci ohci-only-image ehci-ohci ohci-parts ohci-out-unlimited`, at `eeb2d4e` (its `src/ohci` that of `dev` at `ea06612`), built with GCC 15.2.0 and GNU Binutils 2.46 in WSL, run in QEMU 11.1.0 (https://gitlab.com/qemu-project/qemu, commit e470268ff4), `qemu-system-i386`, TCG; every configuration but `ohci-out-unlimited` with `RdcUsbOhciOutPackets=32` on the kernel's command line; each QEMU ended by the runner by its process id. Emulator readings, single. The same configurations were read once before at `ea06612` with the same counts.

| Configuration | Checks | Failed | Not read |
|---|---|---|---|
| `ohci` | 41 | 0 | 0 |
| `ohci-only-image` | 41 | 0 | 0 |
| `ehci-ohci` | 57 | 0 | 0 |
| `ohci-parts` | 17 | 0 | 0 |
| `ohci-out-unlimited` | 5 | 0 | 1 (the 64 KB write with no budget: QEMU stopped the controller, "ohci: Too many endpoint descriptors in loop", the emulator's limit, QEMU commit `98e5a8eb`) |

Read in them: on every OHCI the core's line "ohci: OUT transfers in parts of at most 32 packets", and none with no budget; the 64 KB write and read of each stick compared on OHCI, the budget's 32 parts; in `ohci-parts` the cancel at a part boundary and before the first part retired (each one completion, status `USB_ERR_ABORTED`, length 0, the stick then reset and a one-block write and read passing), the error on the second part (a stall with length 2,048, those bytes read back equal), a control OUT of 2,048 bytes as one RNDIS request answered with its RequestID, an interrupt OUT of 4,096 bytes; no error line from the core and an empty guest-error log in every configuration. QEMU passes no data toggle to its devices, so the toggles across parts are read only by the host test.

## Not read

- The NT 3.1 to 4.0, Windows 95 and DOS images with this core at this commit (each host already answers the setting; record 0009, section "What each host does when it next takes the core").
- A physical OHCI controller; interrupt mode; a cancel racing a poll on another processor; the speed of a write; an error on a later part of a control transfer; a QEMU without commit `98e5a8eb`, on which `ohci-out-unlimited`'s last row would be read.
- A later part that finds no TD free (roadmap question 85): no case of the host test makes TDs that never come back before a part that needs more TDs than the first.
