# usb4

USB4 and Thunderbolt connection manager core.

`cm_rirqw.h`: the ring interrupt word's encoding, made from xHCI98's `cm_query.h` by `scripts/arrival/cm-ranges.json` (design record 0051, section 3), which tier A's `cm_rirq.h` includes in place of `cm_query.h`; its compile check is `tests/compile/usb4_alone.c`.

Tiers A and P of xHCI98's connection manager (design record 0004, section 3.2; record 0051, section 2): the protocol core and the PCI side of its tunnels, 30 files of xHCI98's `src/cm` and `net_frame.c` and `net_frame.h` of its `src/net`, flat, moved here from `candidate/xhci98/cm` and `net` by record 0051, step 2, their content unchanged by the move; one row each in `src/ARRIVAL-xhci98.tsv`, with source and working-file fingerprints. The adaptation record is `scripts/arrival/permitted-adapt.json`. Their C files are units of `scripts/build-usb.ps1` on the four toolchains and in its link; their suites are in `tests/xhci98` (record 0051, section 7).

`rdcutbt.c`: the connection manager's adapter (design record 0051, section 5, step 6), which fills tier A's `TBT_HOST` and `TBT_CFG` from the services of `src/include/rdcuhost.h` and defines the entries of `src/include/rdcutbt.h`: start, suspend, resume and stop asked and carried out as passes of one resumable work entry, the liveness monitor, the recovery of a lost host interface, and the tunnel changes handed out one by one. Its suites are `tests/host/test_tbt_adapt.c` and `test_tbt_park.c`.

`tbt_pcihp.c` and `tbt_pcihp.h` (names proposed): PCI Express hot plug done by the driver (design record 0059, step 1), written new: the ports a host grants watched, a card or dock that arrives behind one numbered and given windows by `tbt_brnum.c`'s `XhciTbtNumberBridgesAt` as it stands, its functions' memory BARs placed here, the USB host controllers among them told to the host to start, the slot's power and attention button, and removal; over the caller's configuration accessors with the time given by the caller, every delay a deadline. Its suite is `tests/host/test_pcihp.c`.

`rdcupcihp.c`: the hot plug's part of the contract (design record 0059, section 6, step 2), the entries `RdcuPciHp*` of `src/include/rdcutbt.h` over `tbt_pcihp.c`, the configuration space by `RdcuSvcPciReadAt` and `RdcuSvcPciWriteAt` and the time by `RdcuSvcClockMs`; called by no host yet. Its suite is `tests/host/test_pcihp_ct.c`.

`cm_status.h`, `cm_statb.h` and `cm_status.c`: xHCI98's status record of the connection manager, its layout and its builder (design record 0064, section 2), arrived whole with one row each in `src/ARRIVAL-xhci98.tsv`; the layout is not a part of the contract. Its suite is `tests/xhci98/test_cm_status.c`. rdc-usb-windows's copies leave at its pin move (record 0064, section 7).

`cm_oscs.c` and `cm_oscs.h` (names proposed): the SMBIOS half of the ASM4242 handover's known-board route (the SMBIOS identity's decode, its hash, the profiles and their match), xHCI98's `cm_oscp` lines placed by `scripts/arrival/oscp-ranges.json` (record 0064, section 4); the NT route's half is rdc-usb-windows's. Its suite is `tests/xhci98/test_cm_oscs.c`.

`rdcutbv.c` and `rdcutbv.h` (names proposed): the connection manager's view (record 0064, section 3), written new: the nodes of `RdcuTbtView` built from tier A's state and the status record's builder, pure; the adapter's entry is in `rdcutbt.c`. Its cases are in `tests/host/test_tbt_adapt.c`.
