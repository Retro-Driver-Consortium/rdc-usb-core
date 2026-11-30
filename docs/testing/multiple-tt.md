# Multiple transaction translators (record 0046)

What was run for design record 0046 (roadmap task 3.30) on branch `wt/mtt`, from `dev` at `e15867b`, and what was read. Host tests, compiles and checks on the build host; one emulator reading, single, with a local QEMU model of a high-speed hub. No reading on a bus: no hub with a TT per port, no split transaction against a port's TT and no xHCI controller acting on MTT has been read in this project, and none is planned (roadmap question 15). Task 3.30 is ticked on the host tests, as question 239 decided; the tick says that the core writes what the record designs, not that the operation was validated on a bus.

## The checks

| Check | Result |
|---|---|
| `scripts/build.ps1` (the checks' self-tests, the text and rule checks, the folders' step, the host tests, the compiles and the link, the contract's compiles, the identifier lengths, RDCUQUAL's build, the VxD helpers' compile check, the arrival and range checks), its kits named by `RDCU_MSVC6`, `RDCU_W2KDDK`, `RDCU_NT4DDK`, `RDCU_WDK71`, `WATCOM` and `RDCU_NASM` | `BUILD PASSED`, exit 0 |
| `scripts/test-usb.ps1 -Rebuild`, MSVC 6.0 and Open Watcom 2.0 beta | 61 test programs with each compiler, every one exit 0 (`test_hubmtt` and `test_xhci_mtt` with them); 0 build warnings with MSVC 6.0; with Open Watcom, 0 build warnings but in seven of the connection manager's candidate suites (`test_tbt_ring`, `test_tbt_icm`, `test_tbt_hw`, `test_tbt_select`, `test_u4cm`, `test_u4v2`, `test_u4xd`), files this work does not touch |
| The existing host tests | unchanged but `test_sched_ehci.c` and `test_ttclear.c`, which gain cases at their ends; every existing case passes as before, and `test_sched_ehci`'s `size` lines read as before |
| `scripts/build-usb.ps1` | every unit ok with the NT 4.0 DDK, the Windows 2000 DDK, WDK 7.1 and Open Watcom 2; the link of `src/` 30 unresolved names with each, 0 outside the seam |
| `arrival.py check` with `src-usbnt.json` | 225 regions applied, 0 differences; the manifest's rows of `src/ehci/hcehci.c` and `src/common/usbhub.c` with their SHA-256 |
| `ranges.py check` (`ranges.json`) | 0 failures; `src/include/usbnt.h` compared with 0 differences, its two new comments needing no edit (question 312) |
| The other arrival and range checks, the rule check, the text check | 0 differences, 0 failures; OK |
| After the length checks of `HubMttEndpoint` and `dev` at `5fc44af` merged: `scripts/build.ps1` with the same kits | `BUILD PASSED`, exit 0; 61 test programs with each compiler, every one exit 0, the warnings as above; the copies under `src/` 225 regions applied, 0 differences; the link 30 unresolved names with each toolchain, 0 outside the seam |
| The altered copies (below) | 27, each failing its test with MSVC 6.0; the unaltered copy passing |

## The host tests

**`tests/host/test_hubmtt.c`** (new; `tests/host/README.md`): the hub class's `HubAttach` with `HubSelectTt` and `HubMttEndpoint` on the EHCI core's own schedule memory, a model hub answering its endpoint 0 (answered, stalled, or not answered and ended by the shared layer's 1,000 ms), every setup packet kept in order with, at each `SET_INTERFACE`, `HubMtt`, whether the hub was published, whether an interrupt queue head of the hub was in the schedule, and the `PORT_POWER` requests before it. `RdcUsbHubMultiTt` is answered by the fake host (`FakeConfigName`, `FakeConfigValue`, `FakeConfigReads`), the `HUB`'s allocation counted (`FakeAllocs`, `FakeFrees`). Read:

- A hub of protocol 2 with setting 1, the setting at 1: the setting read once; the requests in order the hub descriptor, one `SET_INTERFACE` (01h, 0Bh, `wValue` 1, `wIndex` 0, `wLength` 0), four `PORT_POWER`; while it was outstanding `HubMtt` 0, the hub not published, no status pipe, no port powered; after it `USB_OK`, `HubMtt` 1, the status pipe on setting 1's endpoint 82h with its packet size 2, the line `device 0: hub with 4 ports, a TT per port`, no other line of record 0046.
- A hub of protocol 1, with one setting and with a setting 1: nothing sent, the setting not read, `HubMtt` 0, the pipe on 81h, the line with no suffix.
- A hub of protocol 2 whose configuration has no usable setting 1 (none, one of protocol 1, one on interface 1, one whose only endpoint is OUT with an IN endpoint after the next interface; and truncated: setting 1's endpoint descriptor of bLength 2 as the configuration's last bytes, one of bLength 6, and setting 1's interface descriptor of bLength 8, each followed by the bytes of a whole descriptor that a read past its bLength or past the configuration's end would take): nothing sent, the setting read once, single TT, the pipe on 81h, the line `hub reports multiple TTs but has no setting for them; single TT` once.
- Setting 1 stalled: one `SET_INTERFACE`, before the ports are powered, single TT, the pipe on 81h, the line `multiple TTs refused; single TT` once.
- Setting 1 not answered, setting 0 answered: `SET_INTERFACE` to setting 1 then setting 0, both before the first `PORT_POWER` and before the hub is published; single TT, the pipe on 81h, the refused line once.
- Both failing (setting 0 not answered; setting 0 stalled): `USB_ERR_IO`, the hub not published, `IsHub` and `HubMtt` 0, no block kept (`FakeAllocs` less `FakeFrees` 0 across the attach), two `SET_INTERFACE`, no `PORT_POWER`, no status pipe, `hub setting failed (-3)` or `(-1)` once, no `hub with` line.
- The setting at 0, not set, and 2, with a hub of protocol 2 with setting 1: the attach as before, nothing sent.
- A hub at full speed behind a high-speed device's TT (the EHCI's root ports carry high speed alone), of protocol 0 and of protocol 2: nothing sent, the setting not read.

**`tests/host/test_xhci_mtt.c`** (new): what `HubMtt` 1 turns on in the interim xHCI core (`FillSlotCtx`, unchanged), on `test_xhci_gaps.c`'s register model extended: Enable Slot naming slots 1, 2, 3 in turn; the whole input context of each Address Device, Configure Endpoint and Evaluate Context copied with its command and slot; endpoint 0's transfer ring walked at each slot doorbell, its setup packets kept, each request answered (a Transfer Event on the Status TRB), stalled (on the Setup TRB) or not answered; the shared layer and the hub class linked; devices built in `UsbDevAttach`'s order of calls. Read (xHCI 1.2, sections 4.5.2 and 6.2.2):

- The setting at 1, setting 1 selected: one `SET_INTERFACE`, before the hub's first Configure Endpoint and before every `PORT_POWER`; the hub's Address Device with neither Hub nor MTT; that Configure Endpoint's slot context Hub 1, MTT 1, Context Entries 5, high speed, 4 ports, TTT 2, no TT of its own; its input control context adding the slot and DCI 5 alone (endpoint 82h), the endpoint context at DCI 5 an interrupt IN with its ring, DCI 3 empty; `HubMtt` 1, the log line with its suffix.
- Setting 1 stalled, and not answered with setting 0 answered: the requests in order, before the Configure Endpoint, which has MTT 0 and adds DCI 3; both failing: `USB_ERR_IO`, no Configure Endpoint, the device not a hub, the blocks balanced.
- Behind the hub with a TT per port: a full-speed device on port 3 (Address Device: MTT 1, TT Hub Slot ID the hub's slot, TT Port Number 3); a full-speed hub on port 4, sent no `SET_INTERFACE` (Address Device and its first Configure Endpoint: MTT 1, the high-speed hub's slot and port 4; Hub 1, 3 ports, TTT 0, DCI 3); a low-speed device on that hub's port 2 (MTT 1, the high-speed hub's slot and port 4, not the full-speed hub's slot nor port 2).
- The setting at 0, not set, and a hub of protocol 1 with the setting at 1: no `SET_INTERFACE` to any device, MTT 0 in every context captured (ten or more), the TT slot and port as above, nothing of record 0046 logged.

**`tests/host/test_sched_ehci.c`**, `BudgetMultiTt` (after `BudgetSplit`), with `HubMtt` set on the hub by hand:

- `HubMtt` 1, low-speed 8-byte interrupt IN endpoints of 1 ms: four on port 1 admitted with S-masks 01h, 02h, 04h, 08h; a fifth on port 1 refused with `USB_ERR_NOBW`; the same on port 2 admitted with S-mask 01h; two `ETT`s, ports 1 and 2, `Hub` the hub, 4 and 1 pipes, 167 bytes each.
- `HubMtt` 0: the fifth refused on port 1 and on port 2; one `ETT` of port 0 with 4 pipes; after the pipe in microframe 3 closes, port 2's admitted in 08h on the same `ETT`.
- A full-speed hub on port 3 with a full-speed and a low-speed child: one `ETT` of port 3, 2 pipes, their queue heads with the hub's address and port 3.
- The high-speed microframe table shared: high-speed isochronous endpoints leaving less than a start-split's time in microframe 0 of every frame slot; then on port 1, and again on port 2, three splits admitted outside microframe 0 and a fourth refused, admitted in microframe 0 once the high-speed endpoints close.
- Port 2's pipe closed: its `ETT` freed, port 1's kept. `EhciDevFree` of the hub with pipes open: `Hub` cleared in the `ETT`s of ports 1, 2 and 3; every pipe closed: no `ETT`, the load table empty.
- The queue heads' Hub Addr and Port Number (bits 22:16 and 29:23) the hub's address and the device's `TtPort`, with `HubMtt` 1 and 0.
- A split isochronous OUT of 1,023 bytes on port 1: alone, S-mask 3Fh, 1,037 bytes, its `ETT` port 1; opened again beside a low-speed interrupt endpoint on port 2 in microframe 0, the same S-mask, C-mask, start, node and bytes; its siTD's Hub Addr 5 and Port Number 1 (bits 22:16 and 30:24); with `HubMtt` 0, a stream on port 2 charged to the `ETT` of port 0, its siTD's Port Number 2.

**`tests/host/test_ttclear.c`**, five cases at its end, on the test's model hub of four ports (ports 2 and 4, question 314):

- `HubMtt` 1: an entry left for address 0, endpoint 0, on port 2 (its device released) does not hold a new endpoint 0 at address 0 on port 4, and holds one on port 2; its two requests (OUT, IN) with `wIndex` 2. `HubMtt` 0: the port 4 endpoint held; `wIndex` 1.
- `HubMtt` 1: a device detached from port 3 with a bulk transfer left active: its address kept taken until the worker sends the request, `wIndex` 3, then given back.
- Reports for one address and endpoint on ports 2 and 4: with `HubMtt` 1 two requests, `wIndex` 2 and 4; with `HubMtt` 0 one, `wIndex` 1.
- The case "a translator per port" unchanged, passing.

## Altered copies

Each copy of `src/` and `tests/host/` was changed in one place, outside the repository, and the test named built and run with MSVC 6.0; the unaltered copy: 0 failures.

| Alteration | Test | Failures |
|---|---|---|
| `HubMtt` set to 1 before `SET_INTERFACE` is sent | `test_hubmtt` | 4 |
| the selection made after the ports are powered | `test_hubmtt` | 17 |
| the status pipe opened on setting 0's endpoint after setting 1 is selected | `test_hubmtt` | 2 |
| a stall followed by `SET_INTERFACE` to setting 0 | `test_hubmtt` | 1 |
| a failure other than a stall taken as a stall, no second request | `test_hubmtt` | 20 |
| both requests failing, the attach not failed | `test_hubmtt` | 12 |
| the `HUB` not freed when the selection fails | `test_hubmtt` | 2 |
| any value of the setting but 0 taken as 1 | `test_hubmtt` | 6 |
| the device's protocol not checked | `test_hubmtt` | 9 |
| setting 1's protocol not checked | `test_hubmtt` | 7 |
| an endpoint descriptor's bLength not checked before its fields are read | `test_hubmtt` | 14 |
| an interface descriptor's bLength not checked before its fields are read | `test_hubmtt` | 7 |
| the device's speed not checked | `test_hubmtt` | 7 |
| the log line's suffix dropped | `test_hubmtt` | 1 |
| `TtFind` ignoring the port | `test_sched_ehci` | 13 |
| `TtKey` ignoring `HubMtt` (always `TtPort`) | `test_sched_ehci` | 14 |
| `TtKey` always 0 | `test_sched_ehci` | 15 |
| a new `ETT`'s port not stamped in `EhciPipeOpen` | `test_sched_ehci` | 29 |
| a new `ETT`'s port not stamped in `IsoOpen` | `test_sched_ehci` | 2 |
| `TtMatch` ignoring the port | `test_ttclear` | 4 |
| `TtPortOf` ignoring `HubMtt` (always `TtPort`) | `test_ttclear` | 18 |
| `TtPortOf` always 1 | `test_ttclear` | 9 |
| MTT not set for a full- or low-speed device behind the hub (`FillSlotCtx`) | `test_xhci_mtt` | 4 |
| a nested device given its parent's slot (`Dev->Parent` for `Dev->TtHub`) | `test_xhci_mtt` | 8 |
| a nested device given its own port (`Dev->Port` for `Dev->TtPort`) | `test_xhci_mtt` | 8 |
| the status pipe opened before the selection | `test_xhci_mtt` | 13 |
| MTT set after a failed selection | `test_xhci_mtt` | 6 |

The two `FillSlotCtx` alterations change code this work leaves as it was (`src/xhci-interim/hcxhci.c`): they show that `test_xhci_mtt.c` reads the contexts record 0046 relies on. The status pipe opened before the selection crashed `test_xhci_mtt` after its failures were printed, in its teardown (the altered error path frees the `HUB` while it is still published); the test prints with no buffering, so the failures are kept.

## The emulator reading

Single, one run of each configuration, under QEMU's TCG (the setting at 1, at 0, and setting 1 stalled also under WHPX), with a local build of QEMU that models a high-speed hub with one TT or a TT per port and checks each split queue head's hub address, port, speed, C bit and masks; it is not part of this repository and none of it is carried here: `qemu-system-x86_64 --version` "QEMU emulator version 11.1.2 (v11.1.2-dirty)", SHA-256 `b662418e7458d12aaaf23794e08b5d2ff3bc65dc92aa02d94dede3e7f8cce9d0`. The harness's `ehci` image (`tests/harness`, built from this branch's working tree before its commit, by WSL's GCC 15.2.0 and ld 2.46), an EHCI with no companion, the model hub on its port 1, a full-speed keyboard on the hub's port 1 and a low-speed keyboard on its port 2, `RdcUsbHubMultiTt` given on the kernel's command line; the runner a script outside the repository built on `run_harness.py`'s build and guest. Read:

| Run | Hub | The core's lines | `SET_INTERFACE` seen by the model |
|---|---|---|---|
| setting 1 | a TT per port | `device 0: hub with 8 ports, a TT per port` | setting 1, answered |
| setting 0, and not given | a TT per port | `device 0: hub with 8 ports` | none |
| setting 1, setting 1 stalled | a TT per port | `device 0: multiple TTs refused; single TT`, then `hub with 8 ports` | setting 1 only |
| setting 1, setting 1 failed | a TT per port | the same | setting 1, then setting 0, answered |
| setting 1, both failed | a TT per port | `device 0: hub setting failed (-2)`, then `no driver for this device`; no keyboard enumerated | setting 1, setting 0 |
| setting 1 | one TT | `device 0: hub with 8 ports` | none |

In every run but the last but one, both keyboards enumerated behind the hub, their interrupt pipes opened and their reports for three keys arrived (six each, the full-speed keyboard's read in two runs of its own, QEMU's `sendkey` reaching the keyboard added last); the model counted no badly formed split queue head and no fault of a TT in any run, and no guest error was logged. The keyboards' queue heads: with the setting at 1 on the hub with a TT per port, both start-splits in microframe 0 (S-mask 01h), one on each port's TT; at 0, and after the stall, the low-speed keyboard's moved to microframe 1 (S-mask 02h), both on the hub's single TT. Not read: Clear TT Buffer (no transfer failed); a TT's contention, a split answered NAK or with an error, isochronous splits and siTDs (this model completes every split at once and keeps no budget of its own); hot plug and removal; C-masks; the failure configurations under WHPX.

## Not read

- Any hub with a TT per port, or any xHCI controller acting on MTT, on hardware (record 0046, section 10).
- The stack figures of `docs/testing/core-sizes.md`, not read again: `HubAttach` gains one call level (`HubSelectTt`, then `UsbSetInterface` and `UsbControl`).
- The hosts' follow-on tasks (record 0046, section 13.4), not made.

## Contract 0.19 (record 0066)

What was run for design record 0066 on branch `wt/hubmtt`, from `dev` at `c6e0fb00`: `RDCU_DEV_INFO`'s `HubMtt` and `TtPort`, answered by the shared layer's `UsbDlDevInfo` and the xHCI adapter's `XhciAdaptDevInfo`. Host-only: nothing here changes what a controller is sent, and no guest can show the two words until a host reads them; no guest was run.

| Check | Result |
|---|---|
| `scripts/test-usb.ps1 -Compiler msvc6 -Rebuild`, MSVC 6.0 | 143 test programs, every one exit 0, `test_ctdev` 773 checks and `test_xadapt_dev`, `test_hubmtt`, `test_xhci_mtt`, `test_uhci_ct`, `test_ehci_ct`, `test_xhci_ct`, `test_front` and `test_xhci_adapt` among them; build warnings only in `test_isoslice` (C4307) and `test_xhci_hubctl` (C4101), files this work does not touch; the script's exit 1 from the VxD helpers' tests alone, not built (no NASM named) |
| Open Watcom 2 | not run |
| GCC 32-bit under WSL, while iterating | `test_ctdev` (773 checks), `test_xadapt_dev`, `test_uhci_ct` (580), `test_ehci_ct` (1069), `test_xhci_ct` (383), `test_xhci_adapt`: 0 failures each |
| `tests/compile/contract_host.c`, GCC `-m32 -fsyntax-only` | compiles: the version 19, `HubMtt` at 76, `TtPort` at 80, size 84 |
| `rdcuhost.h` alone, GCC `-m64` (LP64, the amd64 shape of `RDCU_U32` and pointers) | `MaxControl` 84, `HubMtt` 88, `TtPort` 92, size 96 |
| `scripts/check-text.ps1`, `check-lists.ps1`, `check-rules.py`, `check-idlen.ps1`, `gather-fragments.py check` | OK each |

The WDK 7.1 amd64 compile of `contract_host.c` (`build-contract`, part of the whole build) was not run; its amd64 asserts are the batch build's.

**Altered copies**, each built with GCC 32-bit against its test; the unaltered copies 0 failures:

| Alteration | Test | Failures |
|---|---|---|
| the adapter's `HubMtt` without `HubMarked` | `test_xadapt_dev` | 2 |
| the adapter's `HubMtt` without the hub object | `test_xadapt_dev` | 2 |
| the adapter's `HubMtt` from the TT hub's `TtMulti` | `test_xadapt_dev` | 8 |
| the adapter's `HubMtt` never set | `test_xadapt_dev` | 2 |
| the adapter's `TtPort` always 0 | `test_xadapt_dev` | 2 |
| the adapter's `TtPort` the device's own port | `test_xadapt_dev` | 4 |
| the shared layer's `HubMtt` never set | `test_ctdev` | 4 |
| the shared layer's `HubMtt` the TT hub's | `test_ctdev` | 6 |
| the shared layer's `HubMtt` for every hub | `test_ctdev` | 8 |
| the shared layer's `TtPort` without the `TtHub` test | `test_ctdev` | 2 |
| the shared layer's `TtPort` the device's own port | `test_ctdev` | 13 |
| the shared layer's `TtPort` always 0 | `test_ctdev` | 8 |
| `rdcuhost.h`: `HubMtt` and `TtPort` swapped | `contract_host.c` | 2 compile errors |
| `rdcuhost.h`: `TtPort` left out | `contract_host.c` | 2 compile errors |
| `rdcuhost.h`: a pointer after the two | `contract_host.c` | 1 compile error |

**`test_ctdev.c`, `TestTtInfo`**, mirroring `test_xhci_mtt.c`'s cases on the interim seam: the model core's device on root port 1 a high-speed hub of device protocol 2 with a setting 1 of protocol 2 and a full-speed device on its port 1, the hub class's real `HubSelectTt` run on the contract build. `RdcUsbHubMultiTt` 1 and `SET_INTERFACE` answered: one request, the hub's `HubMtt` `RDCU_TRUE` read through the child's `Parent`; the request stalled: one request, `RDCU_FALSE`; `RdcUsbHubMultiTt` 0: no request, `RDCU_FALSE`. In each, the hub not presented, the child's `TtPort` 1 and `HubMtt` `RDCU_FALSE`, the hub's `TtPort` 0. Not covered on the contract: a request not answered and setting 0 answered, both failing, and a hub of protocol 1, which `test_xhci_mtt.c` and `test_hubmtt.c` hold on the seam.
