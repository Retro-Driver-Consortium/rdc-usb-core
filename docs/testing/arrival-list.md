# The arrival's list of the foundation: read for roadmap task 2.1

What was run and read to tick roadmap task 2.1, "The arrival's list: the files and line ranges of `usbcore.c`, `usbnt.h`, `dmapool.c` and `usbutil.c` that arrive, and the parts kept out (record 0005, section 5)". The list is design record 0008's (its sections 2, 3 and 5), agreed under the maintainers' blanket decision (maintainers: "Existing and future"; `docs/roadmap.md`, "Decided"), and held in machine-checked form by `scripts/arrival-usbnt/ranges.json` (`usbcore.c`, `usbnt.h`, `usbos.h`) and `src/ARRIVAL-usbnt.tsv` with `scripts/arrival-usbnt/src-usbnt.json` (the files that arrive whole, `dmapool.c` and `usbutil.c` among them). `dev` at `b6b3ab8f3812257b3bf080b8922bd2361084a496`, on a branch made from it with no change of code; Python 3.14.4; WINUSB 1.4's mirror at commit `bf571d257a2d3527edfa154f171f9290072ec799`. Host-only: build-host readings of the scripts, each run once (single); no host test, harness, guest or machine is read, and a guest cannot show a list.

## Answer

Every line of WINUSB 1.4's `usbcore.c` (2,292 lines), `usbnt.h` (437) and `usbos.h` (120) is placed once, in a file under `src/` or left out with its class and place; every range and edit is pinned and matches the source; each of the six files made from ranges compares with 0 differences; `dmapool.c` and `usbutil.c` arrive whole, compared with 0 differences beyond their permitted regions. Each row of record 0005, section 5 that bears on these files is placed as that record says.

## The runs

| What | Command | Result |
|---|---|---|
| The map's self-tests | `python scripts/arrival-usbnt/ranges.py --self-test` | "ranges.py self-test: 0 failures"; exit 0 |
| The wrapper's self-tests | `python scripts/arrival-usbnt/arrival.py --self-test` | "arrival.py self-test: 0 failures"; exit 0 |
| The source part of the check | `python scripts/arrival-usbnt/ranges.py check` | "source part: 3 files, 52 ranges, 181 edits; 0 failures" |
| The files made from ranges, compared by C tokens with comments removed | the same command | `src/common/usbxfer.c`, `usbenum.c`, `usbclass.c`, `usbdisc.c`, `src/include/usbnt.h` and `usbos.h`: "0 differences" each; "ranges check: 0 failures"; exit 0 |
| The files that arrive whole | `python scripts/arrival-usbnt/arrival.py check --plan scripts/arrival-usbnt/src-usbnt.json --source-repo <the mirror>` | "strip_compare: 7 files, 61985 code tokens and 0 script lines compared, 424 permitted regions applied (0 of them adaptations), 0 differences"; exit 0 |
| The candidate | `python scripts/arrival-usbnt/arrival.py check --source-repo <the mirror>` | "strip_compare: 22 files, 63095 code tokens and 443 script lines compared, 0 permitted regions applied (0 of them adaptations), 0 differences", the two regions of `permitted-differences.json` on `candidate/usbnt/usbos.h` applied; exit 0 |
| The report | `python scripts/arrival-usbnt/ranges.py report` | the tables below |

The edits are 181 where `ranges-self-tests.md` read 67: the design records merged since added theirs to the map, each pinned and with its reason, as the check requires. The 52 ranges are the same.

## What arrives

From `ranges.py report`:

| Destination | Ranges | Source lines | Edits |
|---|---|---|---|
| `src/common/usbxfer.c` | 6 | 670 | 58 |
| `src/common/usbenum.c` | 10 | 564 | 26 |
| `src/common/usbclass.c` | 1 | 84 | 8 |
| `src/common/usbdisc.c` | 5 | 225 | 40 |
| `src/include/usbnt.h` | 5 | 389 | 41 |
| `src/include/usbos.h` | 6 | 107 | 8 |

Of `usbcore.c`, 1,543 lines arrive in the four files of `src/common`; of `usbnt.h`, 389 lines in `src/include/usbnt.h` and its line 435 (`OsNotifyChange`) in `src/include/usbos.h`; of `usbos.h`, 106 lines. `dmapool.c` (114 lines) and `usbutil.c` (245) arrive whole as `src/common/dmapool.c` and `src/common/usbutil.c`, each a row of `src/ARRIVAL-usbnt.tsv` ("line endings LF to CRLF"; for `usbutil.c` also its one permitted region); the later changes to them are regions of `scripts/arrival-usbnt/permitted-src.json`, 15 in `dmapool.c` (record 0056, step 3b) and 1 in `usbutil.c` (the formatter's `%p`).

## What is kept out

From the same report, with each range's lines from `ranges.json`:

| Source | Lines | Class | Place |
|---|---|---|---|
| `usbcore.c` | 838-841 (4) | P-binding | `src/wdm` (rdc-usb-windows); G15 `dev_absent` |
| `usbcore.c` | 1331-1369 (39) | P-disc | `src/xhci`, from xHCI98 (`xhci_psw.c`) |
| `usbcore.c` | 1297-1299, 1547-1953 (410) | P-hotplug | task 5.6 |
| `usbcore.c` | 2066-2267 (202) | P-pnp | `src/wdm` (rdc-usb-windows), by record 0006's entries |
| `usbcore.c` | 1370-1415 (46) | X | stays out (maintainers: "Left out of the RDC USB repositories") |
| `usbcore.c` | 1416-1456 (41) | X | stays out (`rtsxpci.c`'s) |
| `usbcore.c` | 1954-1960 (7) | X | stays out (`src/usb4` from xHCI98) |
| `usbnt.h` | 381-406 (26) | P-binding | rdc-usb-class-drivers; `Cli*` rdc-usb-windows `src/nt` |
| `usbnt.h` | 430-434 (5) | P-binding | `src/wdm` (rdc-usb-windows) |
| `usbnt.h` | 419-423 (5) | P-pnp | `src/wdm` (rdc-usb-windows) |
| `usbnt.h` | 414-418, 424-427 (9) | X | stays out |
| `usbnt.h` | 428-429 (2) | X | stays out (gap U14) |
| `usbos.h` | 107 (1) | seam | not in the interim seam (gap U11) |
| `usbos.h` | 91-94, 103 (5) | seam | not in the interim seam (gap U12) |
| `usbos.h` | 112-119 (8) | seam | not in the interim seam (gap U13) |

## Record 0005, section 5, row by row

The rows of its table that name these files, with the lines record 0008, section 9 corrects:

| Record 0005, section 5 | In the map |
|---|---|
| Class binding by name, `BindInterfaces` (`usbcore.c` 857-926), to a registry of classes | `MarkClass` and `BindInterfaces`, 843-926, to `src/common/usbclass.c`, the class table (class P-binding); the binding globals and detach hook, 838-841, left out for `src/wdm` |
| The vendor-configuration choice, `ChooseConfig` (977-1006), to enumeration in `src/common` | `FirstIfClass` and `ChooseConfig`, 959-1006, to `src/common/usbenum.c` (class P-config) |
| PCI relocation and the SD, Realtek and I2C probes: left out | PCI relocation, 1370-1415, and `UsbPciExt` (`rtsxpci.c`'s), 1416-1456, left out (class X); in `usbnt.h` the HID over I2C lines, 414-418 and 424-425, and the PCI relocation lines, 426-427, left out (class X) |
| PCI hot plug done by the driver, `Hp*` (1548-1953): with the older systems' phases, by its own record | 1297-1299 and 1547-1953 left out for task 5.6 (class P-hotplug) |
| Controller discovery, companion linking, start order, `UsbInit` (1978-2065): the host's or a common helper (record 0006, choice 11) | 1326-1330, 1457-1546, 1961-1976, 1977-2065 and 2268-2292 to `src/common/usbdisc.c` (class P-disc), record 0008's interim placement |
| Intel EHCI-to-xHCI port routing, `IntelRouteToXhci` (1347-1369): `src/xhci`, from xHCI98 | 1331-1369 left out for `src/xhci`, from xHCI98 (`xhci_psw.c`) |
| The interrupt-or-poll policy, WINUSB 1.4's `UseInterrupts`: the host's, or a core request | the setting arrives in the cores under its decided name `RdcUsbUseInterrupts` (record 0008, "Decided"); the policy is records 0049 and 0052's |

The other rows name WINUSB's `usb.c`, WINUSB 1.4's `usbsleep.h` and xHCI98's files, none of them in the list of this task.

## Not read

- A planted fault in the real map or in the real plan (`tests/test-checks.ps1` plants faults for the whole build; not run here).
- The whole build: not run for this record.
