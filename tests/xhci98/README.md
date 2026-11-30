# tests/xhci98

xHCI98's host suites (its `test/`): the 35 suites of the xHCI core (`src/xhci`), the seventeen of the connection manager's tiers A and P (`src/usb4`) with the modelled host interface `tbt_fake.h`, the captured `tbt_topo_p14s.h` and the fake USB4 fabric `u4_fakefab.c` and `u4_fakefab.h`, the harness `test_harness.h`, the vectors `hub_port_vectors.h`, the runner `run-host-tests.cmd`, and `test_list.c`, written with the move of `xhci_list.h`'s lines (`scripts/arrival/hcd-ranges.json`). They were in `candidate/xhci98/test` until design record 0048, step 6, and record 0051, step 3, moved them here, their content unchanged but for the runner's paths and its head comments. The folder's name is record 0048's (section 8; proposed there).

`ARRIVAL.tsv` records each whole-file arrival from the xHCI98 3.6.0.0 snapshot, with the source and working-file SHA-256 and Git blob IDs. `scripts/refresh-arrival-sha.ps1 -Check` checks the working files.

A suite includes the files it tests by bare name (question 286); the runner's paths are the plan's rules (question 521).

```
tests\xhci98\run-host-tests.cmd
```

runs all of them with MSVC 6.0 (`MSVC6`, else `tools\MSVC600`), and two of them again with WDK 7.1's amd64 compiler (`WDK71`, else `tools\WinDDK71`), 55 runs. `scripts/test-usb.ps1` builds and runs the connection manager's seventeen (task 5.5) and the 36 suites of the xHCI core (task 4.9) with MSVC 6.0 and Open Watcom 2 (`docs/testing/xhci98-host-suites.md`).

Since design record 0064 (task 5.7): `test_cm_status.c`, xHCI98's suite of the status record's builder, arrived whole (one row in `ARRIVAL.tsv`); and `test_cm_oscs.c`, the three cases of the known-board route's SMBIOS half from xHCI98's `test_cm_oscp.c`, placed by `scripts/arrival/oscp-ranges.json`. `scripts/test-usb.ps1` builds both, the second twice (`test_cm_oscs_rel` with `CM_OSCP_RELEASE`); the runner `run-host-tests.cmd` names neither.
