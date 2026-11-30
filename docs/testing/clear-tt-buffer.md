# Clear TT Buffer (record 0023)

What was run for design record 0023 (task 3.23), on branch `wt/cleartt` at `7d1a8fb`, then at `5a0c902` (three faults mended) and at `c72dc48` (`dev` merged, with record 0021), and what was read. Host tests and compiles on the build host; the harness's `ehci` configuration in QEMU, an emulator reading, single. No reading on a bus: QEMU reaches no transaction translator (record 0023, section 7), and no physical controller is planned (roadmap question 15). Task 3.23 is ticked on the host tests alone, as the maintainers answered (roadmap question 33, Q7).

## The checks

| Check | Result |
|---|---|
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2.0 beta | the fifteen host tests (with `test_ttclear`) 0 failures each, 0 build warnings, with both compilers |
| `test_ttclear.c` against 23 altered copies (MSVC 6.0) | each fails it (table below) |
| `arrival.py make` with `src-usbnt.json` | `src/ehci/hcehci.c` and `src/common/usbhub.c` written from the source and the regions, byte for byte as committed |
| `arrival.py check` with `src-usbnt.json` | 104 regions applied, 0 differences |
| `arrival.py check` (candidate) and with `harness-usbnt.json`; `ranges.py check` | 0 differences, 0 failures |
| `arrival.py --self-test`, `ranges.py --self-test` | 0 failures |
| `scripts/build-usb.ps1` | every unit ok with the NT 4.0 DDK, the Windows 2000 DDK, WDK 7.1 and Open Watcom 2, no warning; the link of `src/` 25 unresolved names, 0 outside the seam |
| `tests/compile/build-contract.ps1` | every unit ok (MSVC 6.0, WDK 7.1, Open Watcom 2 at `-zp4` and `-zp8`, the NT 4.0 and Windows 2000 DDKs) |

## The host test

`tests/host/test_ttclear.c` (`tests/host/README.md`): 20 cases on the EHCI core's own schedule memory, whose qTD tokens the test writes as the controller would, with a high speed hub attached through `HubAttach`, answering on its endpoint 0 through `fakeseam.c`'s `FakeWaitHook`. Read:

- The note on a split transaction error: a bulk IN halted with Transaction Error and the error counter at 0 ends with `USB_ERR_IO`, the pipe held and the worker woken once after the poll; nothing is sent from the poll. A bulk OUT halted with Babble likewise. A stall (halted, error counter not at 0) holds nothing and sends nothing.
- The note on a cancel: a cancel of a bulk IN left active (a device answering NAK) unlinks it through the doorbell, aborts it and holds the pipe; one request follows. A cancel that finds the transfer already retired holds nothing. A synchronous transfer timed out holds its pipe, and its retry sends the request first.
- The request: `bmRequestType` 23h, `bRequest` 8, `wValue` bits 3:0 the endpoint number, 10:4 the device address (5), 12:11 the type (2 for bulk, 0 for control), 14:13 zero, 15 the direction (IN 1, OUT 0), `wIndex` 1 for the single translator, `wLength` 0, each field checked apart; with `HubMtt` set, `wIndex` 3, the device's translator port.
- A control endpoint: a control transfer ended by a transaction error, then retried by the same caller: two requests, OUT then IN, both before the retry's setup packet reaches the device; the retry succeeds; the worker sends nothing after.
- The hold: the callback of the failed transfer submits again; the transfer is accepted and queued but not given to the core (its qTD not written, the queue head's next pointer terminated), and stays so across a poll; after the worker's request it is given to the core (first qTD active and linked) and completes; no second request. A cancel of the deferred transfer ends it as aborted with no doorbell and no descriptor written; the hold stays until the request is sent.
- A failed clear: the hub stalls the request (status -1), and does not answer it (status -3, after its 1,000 ms): one attempt, one line logged, the hold released, the deferred transfer given to the core, no retry. A control endpoint whose two requests are both stalled: both tried, one line logged, released.
- The rest of section 7: a report merged with one queued (one request per endpoint; the report taken once by `UsbTtClearTake`); a device released with its request queued (its address kept taken in `AddrMap` until the request is sent, then given back, the other addresses kept) and with none (given back at once); the hub detached with a request queued (the entry dropped, the hold released, the deferred transfer given to the core, nothing sent, a later report ignored); the worker's pass sending the request before the hub's own port requests; a full table of eight (the ninth report logged and not held; eight requests, oldest first); no request for a high speed device's error, an interrupt pipe's cancel, an isochronous pipe, or a controller marked removed.

## Altered copies

Each copy of `src/` and `tests/` was changed in one place, outside the repository, and `test_ttclear.c` built and run with MSVC 6.0; the unaltered copy: 0 failures.

| Alteration | Failures |
|---|---|
| the EHCI halt's report removed | 28 |
| the EHCI cancel's report removed | 11 |
| a stall reported too | 2 |
| `CheckQh` reads a deferred queue | 4 |
| a control endpoint cleared one way only | 4 |
| the direction bit inverted | 10 |
| the address at bit 3 | 23 |
| the type at bit 12 | 20 |
| `wIndex` the device's port on a single translator | 11 |
| `wIndex` always 1 | 1 |
| a failed request keeps the hold | 5 |
| a failed request not logged | 5 |
| the hold's end submits nothing | 4 |
| no merge | 3 |
| the address not kept | 1 |
| the hub's entries not dropped at its detach | 2 |
| the newest sent first | 6 |
| no deferral | 8 |
| a deferred queue cancelled through the core | 2 |
| no inline send | 9 |
| no wake | 2 |
| no forget at a pipe's close | 1 |
| the worker's requests not first in its pass | 2 |

The first version of the change, without `CheckQh`'s test of a deferred queue, failed the test (4 failures): the core's poll completed the deferred transfer from qTDs that did not describe it. The test was added to the core (record 0023, section 8).

## The harness

`tests/harness/run_harness.py --only ehci`, built with GCC 15.2.0 and GNU Binutils 2.46 in WSL, run in QEMU 11.1.0 (https://gitlab.com/qemu-project/qemu, commit e470268ff4), TCG, on the tree of `7d1a8fb` (its source files as committed); QEMU ended by the runner by its process id. Emulator reading, single.

| Configuration | Checks | Failed | Not read |
|---|---|---|---|
| `ehci` | 33 | 0 | 2 (a full speed device and a hub on EHCI alone: QEMU refuses the speed, as before) |

Every device there is high speed on a root port: no translator, no report; the transfers, hot plug and accounting read as before.

## Three faults of the first build

Found by reading the code after the first build; each is a case of `test_ttclear.c` that fails at `7d1a8fb` and passes at `5a0c902` (record 0023, section 8). Built at `7d1a8fb` with the three cases added, MSVC 6.0: 7 failures.

| Fault | Case | Failures at `7d1a8fb` |
|---|---|---|
| An entry keyed by the device's slot and `Gen`, which is given only after enumeration: a second device failing in the same slot at another address merged into the first's entry, its address never cleared | a device's slot taken again with a request still queued for the first (two requests for each address) | 2 |
| A pipe closed and opened again while its request was queued started unheld | a pipe closed and opened again with its request queued (held, its transfer deferred) | 2 |
| A synchronous control transfer deferred by a hold set after `XferSync`'s test (another caller's transfer failing during the busy loop) waited out its time-out | a synchronous control transfer deferred while it waited (`fakeseam.c`'s new `FakeSleepHook` fails the other transfer during the loop's sleep): completes, two requests, released | 3 |

A fourth point, a full table that holds nothing and keeps no address, is kept as built, with its reason in record 0023, section 8.

## After the fixes and the merge of `dev`

At `c72dc48` (record 0021's interval tree and `src/common/usbsched.c` merged; `src/ARRIVAL-usbnt.tsv` regenerated by `arrival.py make`):

| Check | Result |
|---|---|
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2.0 beta | the nineteen host tests 0 failures each, 0 build warnings; `test_ttclear` 23 cases |
| `arrival.py check` with `src-usbnt.json` | 145 regions applied, 0 differences; `make` leaves the sources as merged |
| `arrival.py check` (candidate) and with `harness-usbnt.json`; `ranges.py check` | 0 differences, 0 failures |
| `scripts/build-usb.ps1` | every unit ok with the four kits, no warning; the link 25 unresolved names, 0 outside the seam |
| `tests/compile/build-contract.ps1` | every unit ok |
| `tests/harness/run_harness.py --only ehci` (as above; QEMU ended by the runner) | 37 checks, 0 failed, 2 not read (the same two); emulator reading, single |

## Not read

- A clear on a bus: a high speed hub with a full or low speed device behind it, and a split made to fail (a device that answers NAK past a time-out, or one unplugged during a transfer). QEMU's EHCI hands such a device to a companion or refuses it, and its hub is full speed.
- A hub with a translator per port answering `wIndex` other than 1, other than on the host test's model.
