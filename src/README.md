# src

The code of this repository, every file written to the defining rule: no operating system header and no call of one, the host's services reached through the contract in `src/include`.

- `include/`: the contract with the host side (`include/README.md`).
- `common/`: code every controller shares: enumeration, hubs, descriptors, transfers, scheduling, logging (`common/README.md`).
- `uhci/`, `ohci/`, `ehci/`: the UHCI, OHCI and EHCI controller cores.
- `xhci/`: the xHCI controller core.
- `usb4/`: the USB4 and Thunderbolt connection manager.

`ARRIVAL-xhci98.tsv` records the xHCI98 arrivals. `docs/legal-provenance.md` records the WINUSB 1.4 arrivals and the retired source comparisons.
