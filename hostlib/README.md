# hostlib

Code a host may link, kept in rdc-usb-core because more than one host's repository uses it (design record 0035, section 2; question 69, decided under the maintainers' standing instruction). It sits outside `src/` and its rule (`AGENTS.md`, "The second exception, the VxD helpers"): no core includes or calls anything here, and nothing here includes a header of `src/`.

| Folder | What | Its record |
|---|---|---|
| `vxd` | The VxD helpers shared by the VxD hosts of rdc-usb-windows (`RDCUHCD.VXD`) and rdc-usb-dos (`RDCUENH.386` and its Windows 95 driver) | 0035 |

A host compiles these sources from its sibling checkout of this repository at the commit its pin names, with its own options, as it compiles the cores (question 72); this repository's build compiles them as a check (`scripts/build-vxdh.ps1`) and runs their host tests, and ships no object.
