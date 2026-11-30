# Tier B's pieces for DOS (design record 0064, task 5.7)

Build-host readings. Host-only; not visible in a guest: nothing of it runs in a guest or on a machine until a host calls the view or fills the setting (rdc-usb-dos's lanes D3 and D6, rdc-usb-windows's pair change; record 0064, section 9). Nothing here was read in a guest.

## What was built

On branch `wt/p10c1`: xHCI98's `cm_status.h`, `cm_statb.h` and `cm_status.c` arrived whole into `src/usb4` with the builder's suite `tests/xhci98/test_cm_status.c`; `cm_oscp`'s SMBIOS half placed by `scripts/arrival/oscp-ranges.json` in `src/usb4/cm_oscs.c`, `cm_oscs.h` and `tests/xhci98/test_cm_oscs.c`; the view, `RdcuTbtView` in `src/include/rdcutbt.h` with `src/usb4/rdcutbv.c` and the entry in `rdcutbt.c`; the setting `RDCU_TBT_SET_PCIE_TUNNEL` (table version 2); contract 0.17.

## The suites, with GCC

GCC 15.2 under WSL, `-m32 -std=gnu89 -DXHCI_HOST_TEST`, the files `scripts/test-usb.ps1` lists for each suite. A GCC run is the iteration build, not the build's; Open Watcom 2's run is below, and Microsoft Visual C++ 6.0's is the batch's whole build, not run here.

| Suite | Result |
|---|---|
| `test_cm_status` (over `cm_status.c`) | 149 checks, 0 failures |
| `test_cm_oscs` (over `cm_oscs.c`) | 38 checks, 0 failures |
| `test_cm_oscs_rel` (the same, with `CM_OSCP_RELEASE`) | 38 checks, 0 failures |
| `test_tbt_adapt` (the adapter, with `rdcutbv.c` and `cm_status.c`) | 1772 checks, 0 failures (1566 before the view's and the setting's cases) |

The new units also compile with no warning under `gcc -m32 -std=c89 -pedantic -Wall -Wextra -Wdeclaration-after-statement -c` (`rdcutbv.c`, `rdcutbt.c`, `cm_status.c`, `cm_oscs.c`).

What `test_tbt_adapt` reads of the view (`test_view`, `test_view_fw`): the refusals (no `bytes`, no buffer, a buffer short of the head, nothing written; a call from inside a service the adapter called, `RDCU_E_BUSY`, counted with the other reentries); before a start, the host alone with nothing known; after a stop asked before any start, the host alone with its kind not known; a software host with a USB4 device on port 1, every node checked by one rule (no field its kind does not hold, every field not known all ones, a name not known all zero bytes, a known name ended inside, each tunnel state's known bit set exactly where its four bits are not the unknown value), the host's kind and ids, the host router at depth 0 with its adapter count, its adapters in order with their types, port 1's lane 0 with the `LANE_ADP_CS_1` tier A read and every other adapter's state not known (port 2's lane 0 known exactly where tier A read it), the device's router (approved, up, its tunnels word, adapter count, lanes, short id), its adapters with no lane state, its PCI Express and USB3 tunnels with their two adapters, their routers and their bandwidth not known, and nothing else; a buffer for three nodes (the first three, `Needed` the whole count, the byte after them untouched) and one for the head alone (the byte after it untouched); a Thunderbolt 3 device on port 1 (in `test_actions`): its router's generation and flag, its PCI Express tunnel's two adapters, no USB3 tunnel; a kid at depth 2 and a link below it, set in tier A's records (the kid's state, lanes, tunnel, adapters and chained tunnel with the parent's adapter and route; the link's depth 3 from its route, its state, ids, lanes, adapters and tunnels not known); after the stop, the host alone; no register read or written by the two calls whose counters are checked (the software host's and the firmware host's whole views). While a pass is parked, in `tests/host/test_tbt_park.c` (`test_start`), the view is refused, `RDCU_E_BUSY`, `*bytes` 0, its buffer untouched, counted as a reentry. On the firmware model: the host's kind, ids, security level and firmware version; one device set in the firmware client's table, its place, ids, approval at boot (approved and found), short id, names, its PCI Express tunnel known and its USB3 and DisplayPort tunnels not; the same device with no route, ids or names, those not known; a host the firmware left alone, the host alone with the kind none. The setting (`test_setting`): 0, no PCI Express tunnel and the USB3 tunnel built, the port up, no `ACT_UP`; 0 with a tunnel found built at the start, kept and preserved; 2 taken as 1 and logged; `RdcUsbCmApprove` 0 apart from the setting; the firmware start with 0, one log line more than with 1.

## The suites, with Open Watcom 2

`scripts/test-usb.ps1 -Compiler ow` at the branch's second commit, on the build host, the kits linked into `tools\` (Open Watcom 2 and NASM): 145 runs, every one exit 0, among them `test_cm_status` 149 checks, `test_cm_oscs` and `test_cm_oscs_rel` 38 checks each, `test_tbt_adapt` 1758 checks (before the stop-before-start case, added after this run) and `test_tbt_park` 85 checks, 0 failures each, and the VxD helpers' tests. Build warnings in those suites are the fakes' (`tbt_fake.h`, `u4_fakefab.c`, `vxdfake\fakevmm.c`), none in the files this branch adds. Single run; Microsoft Visual C++ 6.0's suites, `build-usb.ps1` on the four toolchains and the whole build are the batch's.

## The altered copies

`alter.py` (run by hand under WSL, not tracked): 25 copies, each changed in one place, each built with GCC and run against the suite named; a copy is caught when the suite exits nonzero.

| Copy | Suite | Result |
|---|---|---|
| A1 a node's depth not known written 0 | `test_tbt_adapt` | caught, 10 failures |
| A2 a host lane 0's state not marked known | `test_tbt_adapt` | caught, 6 failures |
| A3 `Needed` not counted | `test_tbt_adapt` | caught, 60 failures |
| A4 a tunnel's far adapter wrong | `test_tbt_adapt` | caught, 4 failures |
| A5 a tunnel's near adapter wrong | `test_tbt_adapt` | caught, 4 failures |
| A6 a link's depth from its place word | `test_tbt_adapt` | caught, 1 failure |
| A7 a tunnel state's known bit inverted | `test_tbt_adapt` | caught, 7 failures |
| A8 a kid's tunnel's near router the host router | `test_tbt_adapt` | caught, 1 failure |
| A9 a device approved at boot not marked found | `test_tbt_adapt` | caught, 1 failure |
| A10 the host's ids known before a start | `test_tbt_adapt` | caught, 1 failure |
| A11 an empty name marked known | `test_tbt_adapt` | caught, 3 failures |
| A12 the order not kept after a short buffer | `test_tbt_adapt` | caught, 56 failures |
| A13 a router's adapter count dropped | `test_tbt_adapt` | caught, 1 failure |
| A14 the USB3 tunnel's node left out | `test_tbt_adapt` | caught, 2 failures |
| A15 tier A's state read after a stop | `test_tbt_adapt` | caught, 1 failure |
| A16 the view's reentry not refused | `test_tbt_adapt` | caught, 2 failures |
| A17 a buffer short of the head accepted | `test_tbt_adapt` | caught, 1 failure |
| A18 the setting not folded into tier A's approve | `test_tbt_adapt` | caught, 3 failures |
| A19 a value of 2 taken as 0 | `test_tbt_adapt` | caught, 73 failures |
| A20 the firmware's line not logged | `test_tbt_adapt` | caught, 1 failure |
| A21 the refused value not logged | `test_tbt_adapt` | caught, 1 failure |
| A22 the status record's short id the whole word | `test_cm_status` | caught, 4 failures |
| A23 the SMBIOS hash keeps trailing spaces | `test_cm_oscs` | caught, 1 failure |
| A24 the match ignores the subsystem | `test_cm_oscs` | caught, 1 failure |
| A25 a stop before any start reports a kind | `test_tbt_adapt` | caught, 1 failure |

25 of 25 caught (the last run, on the tree of the commit that added A25's case). Not covered by a copy: the view's handling of the status record's unknown approval (`CM_ST_APPR_UNKNOWN`), which no entry the builder writes holds (its two approval functions never answer it); the code keeps it not known, as section 3.1 of the record has it.

## The checks

- `ranges.py check --map scripts/arrival/oscp-ranges.json`: 3 files, 33 ranges, 6 edits; 0 differences in each of the three destinations.
- `strip_compare.py --plan scripts/arrival/src-xhci98.json`: 0 differences (the three arrived files among 107); `--plan scripts/arrival/tests-xhci98.json`: 0 differences (60 files).
- `refresh-arrival-sha.ps1 -Lane p10c1`: the four new rows' `sha256_here` written into the lane's fragments.
- `check-rules.py`: 191 files under `src/`, no operating-system header or name.
- `gather-fragments.py check`: every fragment gathers.
