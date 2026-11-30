# Tasks 5.1 to 5.5: the connection manager read where it stands

What was read to tick roadmap tasks 5.1, 5.2, 5.3 and 5.5 and to read task 5.4 again: design record 0051's steps 0 to 6, every one built (`cm-move-steps.md`, `rdcutbt.md`), as they stand at this repository's commit `8184ce3`, on a branch made from it with no change of code. Task 5.1 is read with them: the files of tiers A and P are in `src/usb4` and their suites in `tests/xhci98`, and record 0051's steps 0 to 5 are among those built. Read on the build host: host-only; not visible in a guest. No harness, no guest and no machine was read for this record. The kits are those of `docs/build-and-test.md`: MSVC 6.0, WDK 7.1's amd64 compiler and Open Watcom 2 for the suites; xHCI98 3.6.0.0 at `044021d0178de83f8c6b0818bc3aa1ecc10cc2f5` for the arrival checks.

## Task 5.2: tier B placed

| What | Read |
|---|---|
| `git ls-files` of this repository for `cm_oscp`, `cm_ports`, `cm_query.h` and `test_cm_oscp.c` | none |
| `git ls-files` of rdc-usb-windows at its `dev`, `4c9e008` | `src/wdm/cm/cm_oscp.c`, `cm_oscp.h`, `cm_ports.c`, `cm_ports.h`, `tests/host/test_cm_oscp.c`, and `src/include/rdcu_cm_query.h`, the one copy of `cm_query.h`; its `src/wdm/core.commit` pins this repository's `6e960ad` (record 0051's step 5) |
| rdc-usb-windows's `docs/testing/cm-move-steps.md`, steps 4 and 5 (read, not run again) | its images against the build before each step: 10 images, 0 differing, at step 4; 22 images, 0 differing, at step 5; `test_cm_oscp` and `test_cm_oscp_rel` 491 checks each in its `tests/run-host-tests.ps1` |
| `ranges.py check --map scripts/arrival/cm-ranges.json` | source part 1 file, 3 ranges, 2 edits, 0 failures; `src/usb4/cm_rirqw.h` 0 differences |
| The `CM_Q_` names of `src/usb4` and `tests/xhci98` outside `cm_rirqw.h`, by a search of the text | 21; 19 in code, each defined by `cm_rirqw.h` (28 definitions); the other two in comments alone (`CM_Q_RM_IRQ` and `CM_Q_IRQ_WHY_*`, `cm_rirq.h` lines 280 and 281) |

## Task 5.3: the types header

| What | Read |
|---|---|
| A search of `src`, `tests` and `hostlib` for an include of `xhci_compat.h` | none |
| The headers of `src/usb4` that include `"rdcutypes.h"` | 13: `cm_dsd.h`, `cm_live.h`, `cm_netr.h`, `cm_osc.h`, `cm_rirq.h`, `cm_vals.h`, `net_frame.h`, `tbt_hw.h`, `tbt_icm.h`, `tbt_ring.h`, `tbt_topo.h`, `tbt_u4cm.h`, `tbt_xdp.h`, the 13 of record 0051, section 1 |
| `src/include/rdcutypes.h` | `WCHAR` and `PCWSTR` at lines 37 and 38, under its `_NTDEF_` guard, with the width assertion at line 43 (question 401) |
| Every include of `src/usb4`'s files, by a search | each a file of `src/usb4` or of `src/include` (`rdcutypes.h`, `rdcuhost.h`, `rdcutbt.h`); no header of `src/xhci` and no types header of `src/usb4`'s own (question 392) |
| `scripts/check-rules.py`, and its self-test | 161 files under `src/`, no operating-system header or name, no controller reaching into another; the self-test 0 failures |

The xHCI core's files take their further names from `src/xhci/xhci_types.h` (record 0048, section 6; question 282), which defines no name `rdcutypes.h` defines; nothing of `src/usb4` includes it.

## Task 5.5: the suites

| What | Read |
|---|---|
| `scripts/test-usb.ps1 -Rebuild`, MSVC 6.0 and Open Watcom 2 | 85 test programs with each compiler; 169 of 170 built and exit 0; MSVC 6.0's build of `test_irq_uhci`, a suite of the UHCI core, stopped at `fatal error C1900: Il mismatch between 'P1' version '0' and 'P2' version '19970710'`. Run again without `-Rebuild`: 170 programs exit 0, `test_irq_uhci` built again among the 25 not reused and 0 failures, 145 reused with their inputs unchanged (single) |
| The connection manager's seventeen suites in that run | the same counts with each compiler: `test_cm` 322, `test_tbt_ring` 582, `test_tbt_icm` 1,133, `test_tbt_xdp` 271, `test_tbt_hw` 183, `test_tbt_topo` 1,156, `test_tbt_brnum` 561, `test_cm_osc` 175, `test_cm_live` 209, `test_tbt_select` 306, `test_u4cm` 2,123, `test_u4v2` 510, `test_u4xd` 281, `test_cm_dsd` 52, `test_cm_rirq` 442, `test_cm_net` 81, `test_net_frame` 5,163: 13,550 checks with each, 0 failures, as `cm-move-steps.md` counts them before the move; MSVC 6.0 with no build warning, Open Watcom 2 with 25 warnings in seven of them (`test_tbt_ring` 3, `test_tbt_icm` 6, `test_u4xd` 3, `test_u4cm` 3, `test_u4v2` 4, `test_tbt_select` 4, `test_tbt_hw` 2), as before |
| The adapter's two suites in that run | `test_tbt_adapt` 1,566 checks and `test_tbt_park` 83, 0 failures, with each compiler, the counts of `rdcutbt.md`; MSVC 6.0 with no build warning; Open Watcom 2 with 8 and 4, each in a fake (`tbt_fake.h`, `u4_fakefab.c`, `tests/host/vxdfake/fakevmm.c`), none in `rdcutbt.c` |
| `tests/xhci98/run-host-tests.cmd`, MSVC 6.0 and WDK 7.1's amd64 compiler, `RDCU_HOST_AMD64_REQUIRED=1` | 55 suites, `test_packet_amd64` and `test_membuf_amd64` among them, each with 0 failures; "Host tests PASSED.", exit 0 |
| `strip_compare.py` with the plan of `src/` (`src-xhci98.json`) | 104 files, 397,646 code tokens compared, 69 permitted regions applied (62 of them adaptations), 0 differences; 35 files made from source ranges left to `ranges.py` |
| `strip_compare.py --plan scripts/arrival/tests-xhci98.json` | 59 files, 709,716 code tokens and 273 script lines compared, 14 permitted regions applied (12 of them adaptations), 0 differences |
| `apply_renames.py --check-map`; `ranges.py check --map scripts/arrival/hcd-ranges.json` | exit 0; source part 9 files, 311 ranges, 597 edits, 0 failures |

xHCI98's suites of tier B that never arrived here (`test_cm_noirq`, `test_cm_status`, `test_cm_ports` and the rest, `docs/xhci98-arrival.md`, "Not here") are rdc-usb-windows's with their files (record 0051, section 7; question 395), as `test_cm_oscp` is since step 4.

## Task 5.4: the adapter, read again

Nothing of record 0051's adapter is left to build in this repository: step 6 is built (`rdcutbt.md`), and the suites above run it. What the record leaves out of the first form, the ring interrupt, the upcalls and tier P's accessor, comes each by a record of its own when a host needs it (record 0051, section 5.2, "Left out of the first form"). A search of rdc-usb-dos (`dev`, `97d22ef`), rdc-usb-windows (`4c9e008`) and rdc-usb-class-drivers (`a049a7f`) for `rdcutbt` and `RdcuTbt`: none; no host links the adapter, and `rdcucm.sys` keeps tier A's own interface (record 0051, section 5.1). The task stays open.

## The whole build

Not run for this record: `scripts/build.ps1` whole is run once over the branch these pieces join, when they are all in, and is recorded there.
