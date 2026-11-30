# The source-range map and its check: self-tests and check

What was run for roadmap task 2.7 (design record 0008, section 5): `scripts/arrival-usbnt/ranges.py`, its self-tests and its check, on `dev` at `ea066128eea43c9859ba31f8477b609a621540fa`, from a worktree of that commit. Python 3.14.4; the source is WINUSB 1.4's mirror at commit `bf571d257a2d3527edfa154f171f9290072ec799`, found by `RDCU_USBNT_MIRROR`. Build-host readings, each run once (single). Nothing here runs on an emulator or a physical machine.

## Answer

The self-tests pass and the check passes: every line of WINUSB 1.4's `usbcore.c`, `usbnt.h` and `usbos.h` is placed once, every range and edit is pinned by its SHA-1 and matches the source, and each of the six destinations compares with 0 differences.

| What | Command | Result |
|---|---|---|
| The map's self-tests | `python scripts/arrival-usbnt/ranges.py --self-test` | "ranges.py self-test: 0 failures"; exit 0. The test has 23 expectations on a small invented source: a complete map passes; a line not placed, a line placed twice and a changed source line each fail, and further cases for overlap, pins, linkage and the destination comparison, each with its own planted fault |
| The wrapper's self-tests | `python scripts/arrival-usbnt/arrival.py --self-test` | "arrival.py self-test: 0 failures"; exit 0 |
| The source part of the check | `python scripts/arrival-usbnt/ranges.py check` | 3 files, 52 ranges, 67 edits; 0 failures |
| The destinations, compared by C tokens with comments removed | the same command | `src/common/usbxfer.c`, `usbenum.c`, `usbclass.c`, `usbdisc.c`, `src/include/usbnt.h` and `usbos.h`: 0 differences each; "ranges check: 0 failures"; exit 0 |

The map as it stands now, from `ranges.py report`:

| Destination | Ranges | Source lines | Edits |
|---|---|---|---|
| `src/common/usbxfer.c` | 6 | 670 | 17 |
| `src/common/usbenum.c` | 10 | 564 | 10 |
| `src/common/usbclass.c` | 1 | 84 | 8 |
| `src/common/usbdisc.c` | 5 | 225 | 13 |
| `src/include/usbnt.h` | 5 | 389 | 13 |
| `src/include/usbos.h` | 6 | 107 | 6 |

The lines left out are listed by the report with their class and place (the Plug and Play, hot-plug, binding and discovery parts that belong to other tasks or to rdc-usb-windows, and the parts that stay out).

## The count of edits

Record 0008, section 10 gave 35 edits when the first cut was made. The map now holds 67: the edits that later design records made to the same destinations were added to the map as the check requires, each pinned and with its reason. The figure of this record replaces the first cut's; the 52 ranges are the same.

## Not read

- A planted fault in the real map (`tests/test-checks.ps1` plants faults in a scratch tree for the whole build; it was not run here).
- The map's second use, `arrival/hcd-ranges.json` for the xHCI98 candidate, which has its own records.
