# The interim seam's end: record 0056, step 11

The readings of design record 0056's step 11 (roadmap task 2.3; section 14 of the record) on branch `wt/step11`: the interim seam gone from `src/`, the host suites and the harness. Host only: no guest is read, since the contract build's objects that a host links are the parent's but for the units the comparison below names.

| Reading | Result |
|---|---|
| `scripts/build.ps1` (the whole build) at `fca4ccad`, with xHCI98, WINUSB 1.4's and WINUSB's mirrors and rdc-usb-windows's checkout given | `BUILD PASSED`: every self-test (`test-checks: 29 cases, 0 failed`; `objcompare self-test: 46 cases, 0 failed`), the text, rule and lists checks, 128 host test programs with MSVC 6.0 and 128 with Open Watcom 2 each exit 0, `build-usb.ps1`'s compiles on nt4, w2k, wdk71 and ow and its three links (`163 unresolved, 104 of them the xHCI core's host names, 0 outside the contract`; `33 unresolved, ... 0 outside the contract`; `50 unresolved, ... 0 outside the contract`, on each kit), `build-contract.ps1`, the arrival and range checks (each 0 differences or failures) and the arrival hash check |
| `scripts/build-usb.ps1` at `00995936` (after question 1480's removal) | exit 0; the three links as above on each kit, `0 outside the contract` |
| `scripts/objcompare.py BASE NEW --leave-out usbdisc`: BASE the parent `6fc93dd6` built with `RDCU_ON_CONTRACT` on every unit, NEW `00995936` as it stands | `105 units, 4 kits (nt4 w2k wdk71 ow): 416 objects the same, 4 differences`, each `dmapool.obj` (record 0056, section 14, "The comparison") |
| `scripts/arrival-usbnt/ranges.py check`; `arrival.py check` with `src-usbnt.json`, with `harness-usbnt.json` and of the candidate | `ranges check: 0 failures`; `0 differences` each |
| `scripts/check-rules.py`, `check-suite-coverage.py`, `check-text.ps1`, `check-lists.ps1`, `gather-fragments.py check` | each OK (`105 units under src/` exercised) |
| `tests/harness/run_harness.py --build-only` with WSL GCC | `all-ct`, `ehci-ct`, `ohci-ct`, `uhci-ct` and `all-ct-irq` built, no compiler or linker output; `--list` names the 19 `-ct` configurations |

**What a suite no longer reads.** The 41 suites over `tests/host/fakeseam.c` went with it (question 1478); the cases record 0056, section 13.4 marks "not covered" by a contract suite are not run, and are release 2's task 2.3-2 (`docs/testing/untested-release-1.md`). The harness's configurations with no contract twin (the interim xHCI core's, the hand-back's, the control data stages', the hot plug's, `--timing`) went with the seam images (question 1479). `scripts/sizes.py`'s memory lines came from four of those suites and are not read. `tests/host/tsyncrundown.py` fails to build its program on this tree and on the parent alike (the contract form of `XferSync` it now cuts out needs types its prefix does not declare); it is not run by the build, and this step does not change it.

**Not read.** No guest; the harness images were built and not run in QEMU.
