# The interim seam's retained transfers (`UsbXferRetained`)

What was run for design record 0036 (rdc-usb-class-drivers' proposal P15: whether a controller core retains a transfer, asked with the seam's lock held) on branch `wt/p15`, from `dev` at `ea06612`, on the tree of the branch's commit. Host tests are register-model readings on the build host. No harness configuration was run and no guest was started: QEMU's controllers answer the doorbell and halt, so no retention state can be made there. Nothing was read on a physical machine or in an operating system.

## The checks

`scripts/build.ps1`, whole, with MSVC 6.0, the Windows 2000 DDK, WDK 7.1 and Open Watcom 2 set and the NT 4.0 DDK not set: it was not at hand, so its column of the compiles was not read.

| What | Result |
|---|---|
| The checks' self-tests, the text check, the rule check, the folders' step | every self-test 0 failures (`tests/test-checks.ps1` 8 cases, 0 failed); text check 401 files, ASCII with CRLF; rule check 17 files under `src/`, nothing found; every file under `src/` built by a step |
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the nineteen host tests 0 failures each, 0 build warnings |
| `scripts/build-usb.ps1`, the per-unit compiles and the link | every unit `ok` with the Windows 2000 DDK, WDK 7.1 and Open Watcom 2, among them `usbxfer.c`, `hcehci.c` and `hcxhci.c`; the link 25 names unresolved with each, 0 outside the seam. The step exits 1 because the NT 4.0 DDK's kit is not found, which stops `build.ps1` there; the steps after it were run one by one with the same settings |
| The contract compiles, the identifier lengths, RDCUQUAL's build | the contract compiles `ok` with every kit found (exit 1 for the NT 4.0 DDK not found); the identifier lengths `ok` with each compiler; RDCUQUAL's `build.cmd` built `rdcuqual.exe` |
| `arrival.py check --plan src-usbnt.json` | 7 files, 51,872 code tokens, 203 permitted regions (record 0036's six, and the operations tables' regions of record 0018 widened), 0 differences |
| `arrival.py make --plan src-usbnt.json` | the files written byte for byte as edited; the manifest's rows of `hcehci.c` and `hcxhci.c` take their new SHA-256, region counts and record text; the row of `hcohci.c`, found behind `dev`'s file (61 regions, an older SHA-256), brought up to date with it (62) |
| `ranges.py check` | 3 files, 52 ranges, 69 edits (record 0036's two inserts and its widening of record 0018's `HCD_OPS` edit), 0 failures; `usbxfer.c` and `usbnt.h` 0 differences |
| The other arrival and range checks of the build | `candidate/xhci98` 121 files, 0 differences; the rename map; `hcd-ranges.json` 0 failures; `candidate/usbnt` 0 differences; `tests/harness` 0 differences; `rdcuqual` 37 files, 0 differences |

## The host tests against altered copies

The five suites that carry record 0036's cases built with MSVC 6.0 against altered copies of the change, each made outside the repository and changing one file of `src/`. They call `UsbXferRetained`, so they were not built against `ea06612`'s `src/`.

| Built against | Suites run | Failures |
|---|---|---|
| this branch's `src/` | all five | 0 each |
| the shared layer answering TRUE for any busy transfer of a controller marked `DmaKept` (question 80, option (b)) | `test_irq_uhci`, `test_irq_ohci`, `test_irq_ehci`, `test_ehci_stop`, `test_xhci_gaps` | 2, 2, 2, 1, 1 |
| the shared layer answering FALSE always | `test_irq_ehci`, `test_ehci_stop`, `test_xhci_gaps` | 4, 11, 4 |
| the EHCI core answering FALSE | `test_irq_ehci`, `test_ehci_stop` | 4, 11 |
| the EHCI core answering TRUE for any transfer on client pages | `test_irq_ehci`, `test_ehci_stop` | 6, 9 |
| the EHCI operations table without `EhciRetained` | `test_irq_ehci`, `test_ehci_stop` | 4, 11 |
| the interim xHCI core answering FALSE | `test_xhci_gaps` | 4 |
| the interim xHCI core answering TRUE on a removed or kept controller | `test_xhci_gaps` | 1 |
| `EhciRelease` without its detach of `Priv` | `test_ehci_stop` | 1 |
| `XhciRelease` without its detach of `Priv` | `test_xhci_gaps` | 1 |

Every altered copy fails every suite run against it.

## What the cases read

- The EHCI core: a transfer held after a doorbell not answered at a cancel, after a removal the host could not fence (an asynchronous and an interrupt pipe), after a removal marked during the periodic unlink's wait, and on a controller that read all ones during the doorbell's wait, answered TRUE; still TRUE after a poll, after a stop that does not see the halt and after the refused release; FALSE once a stop that sees the halt has ended it. FALSE for transfers on their pipes, for those the cancel ended, for a fenced removal's transfers, and, at a fatal error whose halt is seen, for both; at one whose halt is not seen, TRUE for the transfer on client pages held and FALSE for the other.
- The interim xHCI core: at a host error whose halt is not seen, TRUE for the transfer held and FALSE for the other; a removed controller's held transfer TRUE when the host's fence is refused, still after the stop and the release, and none when it is done; the rings' case whose fence was refused at a cancel, TRUE.
- `DmaKept` alone: the halt at the host's request not seen, with transfers still on their pipes, in `test_ehci_stop`, `test_irq_ehci`, `test_irq_uhci`, `test_irq_ohci` and `test_xhci_gaps`: FALSE for each; in `test_ehci_stop` the cancels then end both as aborted and run their callbacks (the model's asynchronous schedule reading stopped, the queue heads are proven free).
- A query racing a release: made at every free of `EhciRelease` (after a halt seen at the stop) and of `XhciRelease` (after a clean stop), of a busy transfer on no list: FALSE each time, and `Priv` already NULL when the controller's state block is freed.
- The UHCI and OHCI cores: no transfer retained, before or after a fatal error whose halt is seen or not.
