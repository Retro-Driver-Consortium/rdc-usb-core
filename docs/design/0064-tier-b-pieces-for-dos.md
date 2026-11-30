# 0064: tier B's pieces for DOS: the status record's builder, the connection manager's view, the SMBIOS half of the known-board route and the PCI Express tunnel setting (roadmap task 5.7)

Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). An independent review checked and agrees with the design of the shipped DOS status builder, SMBIOS half, view and tunnel setting (questions 1320 to 1328). Its questions 1320 to 1328 decided under the maintainers' standing instruction, each by its recommended option, not the maintainers' own choice. It is the "small record" task 5.7 and record 0051, section 9, name, and lane C1 of rdc-usb-dos's record 0034 (section 11), which confirms the candidates and asks for two additions (its section 7.2, question 826).

[Record 0087](0087-snapshot-arrival-provenance.md) gives the live
snapshot and file-hash policy. Source revisions and comparison
commands below describe the historical work.

**Its number.** 0064 and questions 1320 to 1329 were set aside for this record; no record numbered 0064 is on `dev`, whose highest is 0062 (0063 is on a branch not yet merged). The contract's minor 0.17 is set aside for it: 0.14 and 0.15 were taken by record 0056's step 7 and record 0060's step 2a (on `dev` since this record was written) and 0.16 by record 0063's step 1, not yet on `dev`, so this record's minor follows theirs.

**Its base.** rdc-usb-core `7ebfbb6` (`dev`), contract 0.13. rdc-usb-windows `eeb24ec6` (`dev`). rdc-usb-dos's record 0034 as branch `wt/p10rec` holds it at `1a9c9b1` (proposed, its review pending). xHCI98 3.6.0.0 at `044021d0178de83f8c6b0818bc3aa1ecc10cc2f5`. Line numbers are those commits'.

**What was read, by SHA-256** (rdc-usb-core's and rdc-usb-windows's files as checked out, CRLF; xHCI98's by their blob ids at the commit above):

| File | SHA-256 or blob | Read |
|---|---|---|
| `src/include/rdcutbt.h` | `de6967a6006ce2572dc4c300d66c7a7e84ef77456916c71cc3fb35510c22c805` | whole |
| `src/include/rdcuhost.h` | `faf1c27ec0cce4fdb23699cfe4483db91145cc30c40de12c5b1544bcdf7668e0` | lines 80-90 (the minor), 420-520 (the identity, the settings' rules) |
| `src/usb4/rdcutbt.c` | `b90c00829e424cfc6dff8ba8000ae570b30dc1b583a9bf12e418227c2fe84bff` | lines 40-186 (its state), 573-592 (the settings taken), 747-832 (the two starts), 1455-1530 (the asks) |
| `src/usb4/tbt_u4cm.h` | `9cd876a20dc5a23f1849569da63d8b60980c32ae061d90a69bc85033d83b5a92` | lines 60-590 (the limits, the configuration, routers, adapters, tunnels, ports, links, kids), 940-1000 |
| `src/usb4/tbt_u4cm.c` | `351dec948675d2c6969f80e407fe0bc99c6c943742be6daa4bb78eb8b5e6d001` | lines 5915-5945 and 9526-9545 (the PCI Express tunnel's two builds), 9695-9715 (the kids' gate), 10013-10035 (the defaults); `Config.Approve` by a search: those three uses and the default |
| `src/usb4/tbt_icm.h` | `8a802c4b53c290a01f17bb98e94a388166b13fe330ea46a995780fdb85ab472d` | `TBT_ICM_DEVICE` and `TBT_ICM`, by a search |
| `tests/host/test_tbt_adapt.c` | `b5fef1ad70e809ac1900dd2d9b2231082a6e824e28d77d0b33bc106b19869654` | lines 1-400, 600-660, 1640-1822 |
| `scripts/arrival/cm-ranges.json` | `582c0f55f7025a26c1e73055d4e69ca36185dc5a5a3f803c6085e5979766372f` | whole (the form of a map that cuts a tier B file) |
| `docs/design/0051-connection-manager-move-and-adapter.md` | `d4d6c13c5f2ee4171ad676d952748ff0990853b8110e9c7e22a00493e28f46c9` | sections 5 and 9 |
| rdc-usb-dos `docs/design/0034-thunderbolt-and-usb4.md` (at `1a9c9b1`) | `3ea661614171b80e6277daea8d5c397a1f598e1db60deffaf87cb7d30977034e` | whole |
| rdc-usb-windows `src/include/rdcu_cm_status.h` | `a53ba0105278ea9e185d49f2dc361eb919460f2b400b7b5f4daa17ea6b68dace` | whole |
| rdc-usb-windows `src/wdm/cm/rdcu_cm_statb.h`, `rdcu_cm_status.c` | `fe312e1671537d062744eff4f4406442fa53a22cd82ae673db0dc030ecc40e9a`, `069404420e170532ba431c75115d2cc457d15eb8a5547059212bb59513ee8a16` | whole |
| rdc-usb-windows `src/wdm/cm/cm_oscp.h`, `cm_oscp.c` | `b621bddf3cb15702fbbcd6cdf990b42b8cc9b159a7482f4c51eff3b92fe2c240`, `de3fa66db5afb0152fece2e672c63b10763ba857a0e6c625ac1277ed4cc88c9e` | `cm_oscp.h` 1-90; `cm_oscp.c` 1-330 |
| rdc-usb-windows `tests/host/test_cm_oscp.c` | `49f983f735455798b5fc65ba52a42621084d60ee47eb7865c6a02cd4f03418b7` | by its functions' names |
| xHCI98 `src/cm/cm_status.h`, `cm_statb.h`, `cm_status.c` | blobs `302ce0300dab0f5bdc5123ffc80d639023e905fe`, `2418f140a4350a65212b11072b3a0284bca88bb3`, `07f6d73bce428e55995d0f1389bd28a8a802e21f` | whole, against rdc-usb-windows's copies |
| xHCI98 `src/cm/cm_oscp.h`, `cm_oscp.c` | blobs `52f04ba52983086ee525b59643f3b612c80c006a`, `8772bc34d43b5edcfbbbc0d6630616bf7ba4ef45` | whole, against rdc-usb-windows's copies |
| xHCI98 `test/test_cm_status.c`, `test/test_cm_oscp.c` | blobs `03cc3d0eb2cb3650f2c4cf8d4ed03680f70c65df`, `0d544e4833f83652a44451cc795a18c07f117d10` | whole; `test_cm_oscp.c` by its functions |
| WINUSB 1.2 `src/inc/winapi.h`, `src/core/tbt.c` | (`external/WINUSB` at `931b07fed072d1234be0c9c70c0760d43a746722`) | `winapi.h` 584-606 (`struct wintbnode`); `tbt.c` 1030-1115 (`tbt_api_tree`) |

Nothing was run for this record.

## 1. Where this stands

- **Record 0051, section 9** named two candidates for rdc-usb-dos's Phase 10 record to confirm: the status record's builder with its layout, and `cm_oscp`'s SMBIOS half; and decided that each moves "by a small record when rdc-usb-dos's Phase 10 record says it needs it, its rdc-usb-windows copy leaving in the same pair of changes". Task 5.7 waits on that record.
- **rdc-usb-dos's record 0034** (section 7.2, question 826) confirms both and asks for two more things of this repository: a view of the adapters and tunnels written new over tier A's state, given by an entry of the adapter (its section 7.1: the status record "has a summary of each router ... but no list of adapters, no lane state of each adapter, no tunnel's source and destination adapters and no tunnel's bandwidth"), and a setting for the software connection manager's PCI Express tunnels, which its switch `/NOTBPCIE` sets to 0 (its section 6). Its section 11 makes this lane C1, with the tests "the moved suites ...; the adapter's suite for the view's entry (each field known or not, on the fake fabric and the firmware model) and the setting, with altered copies".
- **The status record** in rdc-usb-windows: the layout `src/include/rdcu_cm_status.h` ("uses no DDK or Windows type", its head), the builder `src/wdm/cm/rdcu_cm_status.c` with `rdcu_cm_statb.h`. Read against xHCI98's `cm_status.h`, `cm_statb.h` and `cm_status.c` the three differ only in the names their arrival gave (the file names, the include guards, the settings' names in comments) and in comments added there (each function's context): no code differs. xHCI98's suite of the builder, `test/test_cm_status.c`, did not arrive in either repository.
- **`cm_oscp`** in rdc-usb-windows (`src/wdm/cm/cm_oscp.c`, `cm_oscp.h`, its suite `tests/host/test_cm_oscp.c`) left this repository by record 0051's step 4; read against xHCI98's, only comments differ. Its SMBIOS half is the decode of the raw tables (`CmOscpSmbios` with the static `cmOscpString`, `cmOscpSetShort` and `cmOscpIn`), the hash (`CmOscpHash`), the profiles (`CmOscpProfiles`, `CmOscpProfileCount`) and the match (`CmOscpMatch`), with the reasons, the three types and `CM_OSCP_STR_MAX`; the WMI node reader (`CmOscpWmiRaw`, with `cmOscpGet32`), the boot guard, the members, the read path, ECAM and the board's decision are NT's.
- **Tier A's PCI Express tunnels.** The software connection manager builds a port's tunnel where `cm->Config.Approve` holds and the port and its router have the adapters (`tbt_u4cm.c` 5920-5923), a kid's the same way (9530-9531), and serves the kids of a port only under the same flag (9707). Those are the flag's three uses; its default is TRUE (10016). The adapter sets it from `RdcUsbCmApprove` (`rdcutbt.c` 758). Under the firmware's connection manager the same setting is the approval policy (`TbtIcmSetApprovePolicy`, `rdcutbt.c` 809-810).

## 2. The status record's builder and its layout (question 1320)

**The decided form.** xHCI98's three files arrive whole into `src/usb4` under their own names, `cm_status.h` (the layout), `cm_statb.h` (the builder's header) and `cm_status.c` (the builder), as tiers A and P arrived (record 0004, section 3.2; record 0051, section 2): one row each in `src/ARRIVAL-xhci98.tsv`, held by `scripts/arrival/strip_compare.py --plan scripts/arrival/src-xhci98.json`, line endings LF to CRLF, comments that cite xHCI98's own records and tasks rewritten, a context comment added before each function as `AGENTS.md` asks. No code changes: `cm_statb.h` includes `tbt_icm.h`, `tbt_u4cm.h`, `tbt_topo.h` and `cm_status.h` by bare name, all of them in `src/usb4`, and its types are `rdcutypes.h`'s through them (`CM_STATUS_PUB`'s `PVOID` and `WCHAR` among them). The builder's suite, `test/test_cm_status.c`, arrives whole into `tests/xhci98` (`tests/xhci98/ARRIVAL.tsv`, `tests-xhci98.json`), its include path by the plan's rules. `cm_status.c` is a unit of `scripts/build-usb.ps1` on the four toolchains.

The layout is not a part of the contract: it stays a file of `src/usb4`, as its readers in rdc-usb-windows (the installer, the USB Tree) read bytes at offsets and no entry of the contract returns it. The view (section 3) gives a host what it needs of it.

**rdc-usb-windows's copies** leave in its pair change (section 7), its build taking these.

The alternatives: (b) rdc-usb-windows's renamed copies moved as they stand, as files written here (their code is xHCI98's, so the arrival's check would no longer hold them); (c) the builder alone, the layout left in rdc-usb-windows (the builder includes it).

## 3. The view (questions 1322, 1323 and 1324)

### 3.1 The entry and its layout

`rdcutbt.h` gains, at 0.17:

```c
RDCU_STATUS RdcuTbtView(RDCU_TBT *tbt, void *buffer, RDCU_SIZE max,
                        RDCU_SIZE *bytes);
```

It writes into the caller's buffer a head, `RDCU_TBT_VIEW_HEAD` (the view's version, `RDCU_TBT_VIEW_VERSION` 1; the head's and a node's sizes; the nodes written and the nodes a whole view needs; the kind of connection manager that runs), then as many nodes, `RDCU_TBT_VIEW_NODE`, as fit, every one of the same size. A node is one of five kinds: the host interface (`RDCU_TBT_VN_HOST`, always the first), a router (`_ROUTER`), an adapter (`_ADAPTER`), a tunnel (`_TUNNEL`) and a device the firmware's connection manager reports (`_DEVICE`). Its fields are 32-bit words and two names of 32 bytes: the depth; the port (the host USB4 port a router is behind, an adapter's number, a tunnel's host port, a device's link); the ids (vendor 15:0, device 31:16); the route (two words); the type (the host: the kind of connection manager; an adapter: its type as `ADP_CS_2` gives it; a tunnel: PCI Express, USB3 or DisplayPort); the state (a router: tier A's port state and its reason; an adapter: a lane adapter's `LANE_ADP_CS_1` as last read; a tunnel: up or kept as found); the status record's approval, generation, lanes and tunnels words of a router or a device; a tunnel's two adapters and the route of the router its first adapter is on; its bandwidth up and down in Mb/s; a router's adapter count; the short id (the UUID's last 16 bits, as the status record gives it, never more); the firmware's security level and version (the host); the vendor's and the model's names. Flags say USB4 or Thunderbolt 3, active, kept as found, approved.

**Known or not.** Each node carries `Known`, one bit for each field (`RDCU_TBT_VK_*`): set, the field holds a value; clear, the field holds `RDCU_TBT_VIEW_NONE` (all ones; a name all zero bytes), and a reader shows it as not known. A value of 0 is a value. The tunnels word packs three states (PCI Express in 3:0, USB3 in 7:4, DisplayPort in 11:8, as the status record packs them) and has three known bits, one for each: a state the record gives as unknown (`CM_ST_TUN_UNKNOWN`) has its bit clear and keeps that value in its four bits; with all three unknown the word is `RDCU_TBT_VIEW_NONE`. The encodings the approval, generation, lanes and tunnels words share with the status record are stated in `rdcutbt.h` (`RDCU_TBT_APPR_*`, `RDCU_TBT_GEN_*`, `RDCU_TBT_LANES_*`, `RDCU_TBT_TUN_*`) and checked equal to `cm_status.h`'s at compile time, so that no type or header of `src/usb4` crosses the contract (`rdcutbt.h`'s head). The record's own "unknown" values of these words (`CM_ST_APPR_UNKNOWN`, `CM_ST_GEN_UNKNOWN`, `CM_ST_LANES_UNKNOWN`) are not known in the node: the word is `RDCU_TBT_VIEW_NONE` and its bit clear.

**Which fields each kind has.** A field a kind does not list is never known in it.

| Kind | Fields | Flags |
|---|---|---|
| Host | type (the kind of connection manager), ids; firmware: security, firmware version | USB4 under the software connection manager |
| Router | depth, port, ids, route, state, approval, generation, lanes, tunnels, adapter count, short id, names | USB4 or Thunderbolt 3 from its generation; active when its approval is "approved" |
| Adapter | depth, port (its number), route (its router's), type, state (a lane adapter's) | active (read present) |
| Tunnel | depth and route (the far router's), port (the host port), type, state, its two adapters, the near router's route, bandwidth | active (up); kept as found |
| Device | depth, port (the link), ids, route, approval, generation, lanes, tunnels, short id, names | approved; kept as found for one approved before the system started |

**The answer.** `RDCU_OK` with `*bytes` the head and the nodes written; a whole view when `Nodes` equals `Needed`, else as many nodes as fit, in order (the reader asks again with a larger buffer). `RDCU_E_PARAM`, nothing written and `*bytes` 0, for a buffer or `bytes` of `RDCU_NULL` or `max` short of the head. `RDCU_E_BUSY`, nothing written, when called while `RdcuTbtWork` runs or is parked, or from inside a service the adapter called (counted as the other entries count it).

### 3.2 Where each node comes from (question 1324)

The view is built by a unit written new, `src/usb4/rdcutbv.c` (name proposed), pure: it reads tier A's state and calls the status record's builder, and touches no register and calls no service.

- **The host**: the kind as the start ended (`RDCU_TBT_STARTED.Kind`; not known before the start's end), the ids the start gave; under the firmware's connection manager its security level and its firmware's version as the status record gives them (`CM_ST_O_SECURITY`, `CM_ST_O_FW_VERSION`).
- **The routers and the devices**: the status record's entries, built by `CmStatusBuild` into a buffer of the handle's (`CM_ST_MAX_BYTES`, 3,200 bytes), one node for each entry, in the record's order: under the software connection manager each host port with a router or a state (the record's kind 2), each kid (kind 3) and each link below depth 1 (kind 3); under the firmware's, each device it reports (kind 1, a `_DEVICE` node). A word the record marks `CM_ST_UNKNOWN` (the ids, the route, the short id), or an approval, generation or lanes of the record's "unknown" value, is not known in the node; an empty name is not known. The record gives a link below depth 1 only its host port in its place word and leaves its depth and its port state 0 (`cm_status.c` 357-368 as xHCI98 has it): its node's depth is taken from the link's route (`TbtRouteDepth` of `TBT_U4_LINK.Child`), and its state is not known. A port's entry gives depth 1 and the host port; a kid's depth 2 and its host port. Before them, under the software connection manager, the host router (depth 0, route 0), which the record does not list. The record's host side (the tunnel ports' locations, their Windows 98 paths, the hand-over's tier) is the host's and is not built: the builder is given none of it.
- **The adapters**: for each router tier A holds a record of (the host router, each host port's router, each kid), one node for each adapter it read present (`TBT_U4_ADP.Present`, a type other than unused), in adapter order, with its type. The state of a lane adapter is known only for a host port's lane 0 whose `LANE_ADP_CS_1` tier A read on its own path for the port's present connection (`TBT_U4_PORT.LinkSeen`, `LinkGeneration`); tier A keeps no other adapter's lane state, and the view reads no register. A link below depth 1 has no router record: its node has no adapters.
- **The tunnels**: for each host port, its PCI Express tunnel and its USB3 tunnel while up, and a DisplayPort tunnel found at the start (`DpPreserved`); for each kid its PCI Express tunnel while up. The first adapter is the host router's (or a kid's parent's) PCI Express or USB3 downstream adapter that tier A paired with the port (`PcieDown`, `Usb3Down`, `ParentPcieDown`), the second the first adapter of the matching upstream type on the far router; the route of each router. A DisplayPort tunnel's adapters are not known (tier A records only that one was found). The bandwidth is never known at version 1: tier A keeps no allocation's size, only that one was written (`TBT_U4_E_BANDWIDTH`).

So under the firmware's connection manager the view holds the host and the devices, every adapter and tunnel being the firmware's; and before the start's end, after a stop, or in a state that ended inert or failed, the host alone.

### 3.3 Its context (question 1323)

Work, between passes: in the handle's work context while `RdcuTbtWork` neither runs nor is parked (record 0051, section 5.3: "never two at once"), so that tier A's state is the one the last pass left, unchanged while the view reads it. Never waits; calls no service. A host with no thread calls it from its timer's deferred run beside the handle's other entries, as rdc-usb-dos's record 0034 places its function `0013h`'s answer (section 3.2 there).

The alternatives (question 1322): (b) the status record given raw with two lists of adapters and tunnels beside it, the host matching them by route; (c) a byte layout at fixed offsets, as the status record's. (Question 1323): (b) any context, the view copying a snapshot tier A keeps under a lock of its own; (c) an ask, carried out inside `RdcuTbtWork`. (Question 1324): (b) the view reading the adapters' registers itself; (c) tier A changed to keep every adapter's lane state and each tunnel's bandwidth.

## 4. The SMBIOS half of `cm_oscp` (question 1321)

**The decided form.** A range map, `scripts/arrival/oscp-ranges.json`, in the form of `cm-ranges.json` (record 0051, section 3): xHCI98's `src/cm/cm_oscp.c`, `src/cm/cm_oscp.h` and `test/test_cm_oscp.c`, every line placed once, each range pinned by its SHA-1, checked by `ranges.py check --map scripts/arrival/oscp-ranges.json`, which `build.ps1` runs beside `cm-ranges.json`'s check. The SMBIOS half's lines go to three files of this repository (names proposed):

- `src/usb4/cm_oscs.c`: `CM_OSCP_STR_MAX`, the profiles, `CmOscpHash`, `cmOscpIn`, `cmOscpString`, `cmOscpSetShort`, `CmOscpSmbios` and `CmOscpMatch`; its include of `cm_oscs.h` an inserted line.
- `src/usb4/cm_oscs.h`: the reasons (all thirteen, `CM_OSCP_OK` to `CM_OSCP_SM_MISSING`, so that the WMI node reader's left with rdc-usb-windows keep their values), `CM_OSCP_SMBIOS`, `CM_OSCP_PCI`, `CM_OSCP_PROFILE`, the declarations of `CmOscpHash`, `CmOscpSmbios` and `CmOscpMatch`, and the two profile names; its include guard `CM_OSCS_H` and its include of `rdcutypes.h` inserted lines.
- `tests/xhci98/test_cm_oscs.c`: the suite's helpers and its three cases of the half (`test_smbios`, `test_smbios2`, `test_match`), with `main` calling those three; its include of `cm_oscs.h` an inserted line. `test-usb.ps1` builds it twice, as rdc-usb-windows builds its suite: once as is, and once with `CM_OSCP_RELEASE` (`test_cm_oscs_rel`), the profiles' two sets.

The rest is left out, class tier B, its place rdc-usb-windows's `src/wdm/cm/cm_oscp.c`, `cm_oscp.h` and `tests/host/test_cm_oscp.c`: the head comments, `cm_oscp.h`'s include guard and its include of `xhci_compat.h`, and each file's include of `cm_oscp.h` among it, so that rdc-usb-windows's files keep theirs; the suite's includes of the C library's headers and of `test_harness.h` are placed here. The suite's date-shaped BIOS date string (source lines 51 and 95) is replaced by a made-up ten-byte string by two edits of the map, so that no date is tracked; the decode's checks are unchanged. Every identifier keeps its name. `cmOscpIn` is placed here once, the map's `left_out_links` false (a left-out line's use of a static placed here then needs no linkage edit, as in `cm-ranges.json`); rdc-usb-windows's remainder needs its own `cmOscpIn` and an include of `cm_oscs.h`, by edits of its own arrival check, in its pair change (section 7). The head comments of the three are written here (comments are not compared). `cm_oscs.c` is a unit of `build-usb.ps1`.

The alternatives: (b) the whole of `cm_oscp` back into `src/usb4`, the NT route's parts with it; (c) the half written new here and rdc-usb-windows's copy left whole.

## 5. The PCI Express tunnel setting (question 1325)

**The decided form.** `rdcutbt.h`'s settings table takes the next index, its version going up to 2 (the rules of `RDCU_START.Settings`: required, never renumbered):

```c
#define RDCU_TBT_SET_TABLE_VERSION      2UL
...
#define RDCU_TBT_SET_PCIE_TUNNEL        12UL    /* RdcUsbCmPcieTunnel: 0 or 1 */
#define RDCU_TBT_SET_COUNT              13UL
```

the stored name proposed, its name and default the maintainers' (default 1). A value other than 0 or 1 is taken as the default, 1, and logged (the boolean rule `cm_vals.c` gives `RdcUsbCmUsb3Tunnel`: a refused value keeps the default).

Under the software connection manager the adapter folds it into tier A's flag: `U4Config.Approve` is `RdcUsbCmApprove` and this setting together. The flag's three uses are all the PCI Express tunnel's (section 1), so 0 builds no new PCI Express tunnel, on a host port or on a kid, and discovers, adopts and connects no new kid (`tbt_u4cm.c` 9707), the ports staying up with their USB3 tunnels as `RdcUsbCmApprove` 0 leaves them; a kid already held keeps its checks, its removal and its teardown (9661-9705), which come before that gate. Tier A is not changed. A tunnel tier A finds built at its start is kept as tier A keeps it (record 0051: "Pre-OS tunnels are the software CM's to discover and keep, never to reset", `tbt_hw.h` 47-48), as with `RdcUsbCmApprove` 0. Under the firmware's connection manager the setting is not used, and a start that finds it 0 logs so: the firmware builds the tunnels of the devices it approves, and rdc-usb-dos's `/NOTBPCIE` there grants no port of that host interface (its record 0034, section 6).

The alternatives: (b) a field of tier A's configuration, `TBT_U4_CONFIG`, read at the two builds and the kids' gate (three regions of `permitted-adapt.json`), the same behaviour; (c) no setting, the host leaving the tunnels' ports ungranted (rdc-usb-dos's alternative (c)), the devices behind them tunnelled and left unconfigured.

## 6. The contract's minor (question 1326)

0.17: the view (`RdcuTbtView`, its head, nodes and constants) and the settings table's version 2 with `RDCU_TBT_SET_PCIE_TUNNEL`. A host recompiles; a host of the connection manager fills the new setting (a start whose table is short of it is refused, `RDCU_E_PARAM`, as the rules of `RDCU_START.Settings` have it). `RDCU_TBT_CARRY_FORMAT` does not change (the carry is tier A's record, unchanged).

The alternatives: (b) two minors, one for the setting and one for the view; (c) the setting under the present table version, a host of version 1 given the default (against the settings' rules: an entry omitted "is an error, never taken as a silent default").

## 7. The pair change with rdc-usb-windows (question 1327)

**The decided form.** This branch changes rdc-usb-core alone; a lane of rdc-usb-windows makes the other half when its pin moves past this record's commit, as record 0051's pairs did:

- its copies leave: `src/include/rdcu_cm_status.h`, `src/wdm/cm/rdcu_cm_status.c` and `rdcu_cm_statb.h`, their readers (the installer, the USB Tree, `rdcu_cm_statos.c`, `rdcu_cm_qryos.c`) taking `cm_status.h` and `cm_statb.h` from the pinned checkout's `src/usb4`, its build linking `cm_status.c` from there, and their rows and renames leaving its arrival lists;
- `cm_oscp.c` and `cm_oscp.h` keep the NT route alone: `cm_oscp.h` includes `cm_oscs.h`, `cm_oscp.c` keeps its own `cmOscpIn`, and its build (the driver, the installer, `test_cm_oscp`) links `cm_oscs.c` from the pinned checkout; its suite keeps the NT cases, the SMBIOS half's three being here;
- any of its units that links `rdcutbt.c` links `rdcutbv.c` and `cm_status.c` beside it, and its settings table is filled at version 2 with `RdcUsbCmPcieTunnel` (no host of it calls the adapter yet, record 0051's task 5.4).

Until then each repository builds its own copy of the builder and of the SMBIOS half; they are the same code (section 1). rdc-usb-dos takes the view and the setting at its pin move after this record (its lane D0b).

The alternatives: (b) both halves in one change of each repository, merged together; (c) rdc-usb-windows keeping its copies for good, two copies of the builder.

## 8. The steps and what stays

One step, this branch: the record; the arrivals of section 2; the range map and its three files of section 4; `rdcutbt.h`'s view and setting with the minor in `rdcuhost.h`; `rdcutbv.c` and the adapter's entry and setting in `rdcutbt.c`; the suites (section 9). Host-only: nothing of it runs in a guest or on a machine until a host calls it.

**What stays.** Tier A and tier P as they are (no region of `permitted-adapt.json` is added); every entry of `rdcutbt.h` but the new one; the carry's format; the hot plug's part; `cm_noirq.*` and `net_upq.*` (rdc-usb-windows's, record 0051, section 9); `tests/xhci98/run-host-tests.cmd`, xHCI98's runner, which names neither new suite (`test-usb.ps1`, the build's runner, builds them).

## 9. How it is tested (question 1328)

- **The moved suites.** `test_cm_status` (whole, over `cm_status.c`), `test_cm_oscs` and `test_cm_oscs_rel` (from the map, over `cm_oscs.c`), in `test-usb.ps1` with Microsoft Visual C++ 6.0 and Open Watcom 2, with GCC while iterating.
- **The adapter's suite**, `tests/host/test_tbt_adapt.c`, over the fake fabric and the firmware model: the view of a software host with a USB4 device on a port (the host, the host router, the device router, their adapters, its two tunnels with their ends), every field's known bit for each node kind and the all-ones fill of a field not known; a Thunderbolt 3 device; a truncated view and its `Needed`; the refusals (no buffer, short of the head, a call while a pass is parked, a call from inside a service); the firmware host with a reported device; the view before the start's end; the setting at 0 on a fabric with no tunnel built before the start (no PCI Express tunnel built, the USB3 tunnel built, no `ACT_UP`), at 1, and a value of 2 taken as 1; the firmware start logging it; a link below depth 1 (its depth from its route, its state not known); a router's tunnels word with known and unknown states mixed.
- **Altered copies**: copies of `rdcutbv.c` and of the adapter's fold each changed in one place (a known bit dropped or set where not known, a node's order, a tunnel's end, a count, the truncation, the fold dropped), each of which the suite must fail; and of `cm_status.c` and `cm_oscs.c` at the fields their suites check. Run by hand; listed in the test record with each one's result.
- **The checks**: the arrival check of both plans, the new range map's check, the rule check, the text check, the lists check and the fragments' check.

Host-only: no guest reading, since nothing of it runs in a guest until a host calls it (rdc-usb-dos's lanes D3 and D6, rdc-usb-windows's pair change). The test record says so.

The alternatives: (b) a suite of its own for the view, beside the adapter's; (c) the moved suites alone.

## 10. Questions

Each decided under the maintainers' standing instruction (maintainers: "If agent raises a question or you need to make a decision, you may take the recommended option and consult [an independent review] with it."): the recommended option, (a), taken. An independent review agrees with the shipped designs in these questions. The words in brackets stand in for a name in the instruction as given.

1320. **The status record's builder and its layout** (section 2): (a) xHCI98's `cm_status.h`, `cm_statb.h` and `cm_status.c` arrive whole into `src/usb4` under their names, rows in `src/ARRIVAL-xhci98.tsv`, comments rewritten and context comments added, no code changed; the suite `test_cm_status.c` whole into `tests/xhci98`; the layout not part of the contract; (b) rdc-usb-windows's copies moved as files written here; (c) the builder alone. Recommended: (a).
1321. **The SMBIOS half of `cm_oscp`** (section 4): (a) a range map `oscp-ranges.json` over xHCI98's `cm_oscp.c`, `cm_oscp.h` and `test_cm_oscp.c`, the half in `src/usb4/cm_oscs.c` and `cm_oscs.h` with all thirteen reasons, its three cases in `tests/xhci98/test_cm_oscs.c` built twice, identifiers unchanged, the rest left out as rdc-usb-windows's; (b) the whole of `cm_oscp` back; (c) the half written new. Recommended: (a).
1322. **The view's form** (section 3.1): (a) one entry, `RdcuTbtView`, a head and nodes of one size, five kinds, each field with its known bit and all ones when not known, the status record's encodings restated in `rdcutbt.h` and checked equal; (b) the status record raw with lists beside it; (c) a byte layout at offsets. Recommended: (a).
1323. **The view's context** (section 3.3): (a) work, between passes, `RDCU_E_BUSY` while `RdcuTbtWork` runs or is parked or from inside a service, never waits, calls no service; (b) any context over a snapshot; (c) an ask inside `RdcuTbtWork`. Recommended: (a).
1324. **What the view knows** (section 3.2): (a) what tier A keeps and nothing read for it: the routers and devices by the status record's builder, the host router, the adapters of the routers tier A holds records of, a host lane 0's state where tier A read it for the present connection, the tunnels' ends from the adapters tier A paired, bandwidth not known at version 1, under the firmware the host and its devices alone; (b) registers read by the view; (c) tier A changed to keep more. Recommended: (a).
1325. **The PCI Express tunnel setting** (section 5): (a) `RDCU_TBT_SET_PCIE_TUNNEL`, index 12, the table's version 2, `RdcUsbCmPcieTunnel` proposed, default 1, a value other than 0 or 1 taken as 1 and logged; folded by the adapter into tier A's `Approve`, tier A unchanged; not used under the firmware, logged; (b) a field of `TBT_U4_CONFIG` with tier A adapted; (c) no setting. Recommended: (a).
1326. **The contract's minor** (section 6): (a) 0.17 for the view and the setting together; (b) two minors; (c) the setting under table version 1. Recommended: (a).
1327. **The pair change** (section 7): (a) this branch changes rdc-usb-core alone; a lane of rdc-usb-windows removes its copies, links `cm_status.c`, `cm_oscs.c` and, beside `rdcutbt.c`, `rdcutbv.c` from the pinned checkout, and fills the table at version 2, when its pin moves; (b) both halves merged together; (c) rdc-usb-windows keeping its copies. Recommended: (a).
1328. **The tests** (section 9): (a) the moved suites, the adapter's suite with the view's and the setting's cases on the fake fabric and the firmware model, altered copies run by hand, the checks; host-only; (b) a suite of its own for the view; (c) the moved suites alone. Recommended: (a).
