# The firmware record given by the host (record 0073, contract 0.25)

Host checks on `wt/rec0073`, on the code of `82ec2c45` and `4209d150`, from `528966a3`. This work changes tests, their registration, the compile checks, documentation and the arrival records; it changes no file under `src/`.

host-only; not read in a guest; the guest readings are rdc-usb-function-drivers record 0049's R4 to R6. The controllers and firmware below are models, not readings on hardware. Tasks 3.37 and 3.37-R remain unticked; the code is not recorded here as merged into dev.

## The cases

The existing fake host and each suite's register model run the first core, stop and release it, read its record before destruction, then create a separate second core over the same model. The baseline gives no record. The transfer cases give it, then hand back after release, including a restart without a record and with a different PCI Command value.

| Suite | Cases added | MSVC 6.0 checks | Open Watcom 2 checks |
|---|---|---:|---:|
| `test_uhci_ct` | No-record second owner not acquired; record restores the original PCI Command and USBPIRQDEN, with a reset and LEGSUP writes 8F00h then Legsup & 2000h; restart, zero flags, second record, every applicable malformed field, log level, size and record-read refusals, joined existing debt | 722 | 722 |
| `test_ohci_ct` | No-record second owner not acquired; record permits firmware re-entry and restores PCI Command; restart, zero flags, second record, every malformed field, log level, size and record-read refusals, existing debt joined, outstanding offer consumed by the take-over | 438 | 438 |
| `test_ehci_ct` | No-record second owner still owes; fake firmware answers the first ownership SMI; with record the original PCI Command is restored and live bit 13 chooses NOTIFIED or SILENT; restart and the common record cases | 1216 | 1216 |
| `test_xhci_adapt` | Two owners without and with a record; NOTIFIED and SILENT, live enable changed in either direction, restart, failed DMA allocation before decode with debt retained and hand-back refused without writes, later decode and hand-back clearing both debts, zero flags, every malformed field, text lines retained even when a start fails before decode, size and record-read refusals | 1378 | 1378 |
| `test_front` | A table with no CtlBiosRecord returns RDCU_E_NOT_SUPPLIED | 125 | 125 |
| `test_xhci_legctl` | Direct xhciBiosHandoff on a fake BAR: bit 13 set and clear, every other low enable zero, RsvdP preserved, read-only and RsvdZ zero, bits 31:29 one; firmware changes bit 13 at the ownership write in both directions and the later write uses its fresh read | 24 | 24 |

These are total suite check counts. The first three suites share `firmware_record_cases.h`; their models and hand-back observations remain in their own suites. The front gained one check; UHCI gained 131, OHCI 133 and EHCI 134 over their earlier counts. The xHCI adapter now counts every CHECK, including its existing cases.

The full rebuilt run passed: 132 suites with each compiler, 264 program results, all exit 0; the runner exited 0. Every touched suite passed with both compilers. MSVC 6.0 built each with no warning; Open Watcom 2 built the UHCI, OHCI, EHCI and front suites with no warning, and `test_xhci_adapt` with the 26 W200/W202 warnings it had before (unused static helpers of the units it links) and `test_xhci_legctl` with 11, as `test_xhci_fwhalt`, built the same way, has 10. The legacy suite uses `XHCI_INIT_SRC` to select an altered source.

The fake PCI-write callback records the UHCI LEGSUP writes and lets the EHCI firmware model relinquish BIOS Owned when OS Owned is written. It is reset with the fake host. The xHCI lifecycle model relinquishes BIOS Owned at its take-over. The refused-record text is read through UsbLogTap at LOG_ERR for the shared layer and through the contract text ring for xHCI; the undecoded-debt note is counted as well.

Each Id field is changed separately (vendor, device, class and revision), each of the three Reserved words separately, Size shortened by one, and each flag set to 2 separately. Non-UHCI Legsup is rejected. Larger record sizes and a different Version are accepted, as the design's validation permits. A 0.24-sized start changes neither firmware state nor the controller model, and a pre-start record read leaves its output unchanged.

## Contract compiles

`tests/compile/build-contract.ps1 -Kit msvc6,ow,wdk71,w2k -Out out/rec0073-contract`: 20 compiles, all `ok`, no warning, exit 0. The two Open Watcom packings are included, along with WDK 7.1's amd64 layouts and the Windows 2000 DDK coexistence checks. The NT 4.0 DDK leg was not requested in this run.

`core_table.c` fills CtlBiosRecord last and asserts every RDCU_BIOS_RECORD offset and its 56-byte size, the last member of RDCU_START and the last member of RDCU_CORE. `contract_host.c` calls RdcuCtlBiosRecord, supplies Firmware, and asserts contract 0.25 and the new start sizes on x86 and amd64.

## Altered copies

54 independently altered sources, each built and run once with each compiler: 108 assertion failures detected, no surviving copy, build failure or timeout counted as a detection. The unchanged baselines passed first on both compilers. The outputs are under the ignored `out/rec0073-alter`, the location authorized when the session could not write the requested scratch folder. `alter.py`, `mutations.json`, `results.json`, `commands.jsonl`, the source copies and each build, link and run log are kept there. The script compiles unchanged objects once per suite and replaces only the object containing the altered unit before linking each copy. No source under src/ is overwritten.

The two exit columns below are each altered program's nonzero result, MSVC 6.0 then Open Watcom 2; every result includes a failed assertion in that suite's run log.

| Alteration | Suite | MSVC 6.0 exit | Open Watcom 2 exit |
|---|---|---:|---:|
| `shared-size` | `test_ohci_ct` | 1 | 1 |
| `shared-vendor` | `test_ohci_ct` | 1 | 1 |
| `shared-device` | `test_ohci_ct` | 1 | 1 |
| `shared-class` | `test_ohci_ct` | 1 | 1 |
| `shared-revision` | `test_ohci_ct` | 1 | 1 |
| `shared-reserved0` | `test_ohci_ct` | 1 | 1 |
| `shared-reserved1` | `test_ohci_ct` | 1 | 1 |
| `shared-reserved2` | `test_ohci_ct` | 1 | 1 |
| `shared-flag-owed` | `test_ohci_ct` | 1 | 1 |
| `shared-flag-offered` | `test_ohci_ct` | 1 | 1 |
| `shared-flag-cmdvalid` | `test_ohci_ct` | 1 | 1 |
| `shared-legsup` | `test_ohci_ct` | 1 | 1 |
| `xhci-size` | `test_xhci_adapt` | 1 | 1 |
| `xhci-vendor` | `test_xhci_adapt` | 1 | 1 |
| `xhci-device` | `test_xhci_adapt` | 1 | 1 |
| `xhci-class` | `test_xhci_adapt` | 1 | 1 |
| `xhci-revision` | `test_xhci_adapt` | 1 | 1 |
| `xhci-reserved0` | `test_xhci_adapt` | 1 | 1 |
| `xhci-reserved1` | `test_xhci_adapt` | 1 | 1 |
| `xhci-reserved2` | `test_xhci_adapt` | 1 | 1 |
| `xhci-flag-owed` | `test_xhci_adapt` | 1 | 1 |
| `xhci-flag-offered` | `test_xhci_adapt` | 1 | 1 |
| `xhci-flag-cmdvalid` | `test_xhci_adapt` | 1 | 1 |
| `xhci-legsup` | `test_xhci_adapt` | 1 | 1 |
| `shared-legsup-type` | `test_uhci_ct` | 1 | 1 |
| `shared-second` | `test_ohci_ct` | 1 | 1 |
| `shared-given-marker` | `test_ohci_ct` | 1 | 1 |
| `shared-command-guard` | `test_ohci_ct` | 1 | 1 |
| `shared-command-valid` | `test_ohci_ct` | 1 | 1 |
| `shared-owed` | `test_uhci_ct` | 1 | 1 |
| `shared-owed-join` | `test_ohci_ct` | 1 | 1 |
| `shared-offered-copy` | `test_ohci_ct` | 1 | 1 |
| `shared-legsup-copy` | `test_uhci_ct` | 1 | 1 |
| `shared-noted` | `test_uhci_ct` | 1 | 1 |
| `shared-starts-refusal` | `test_ohci_ct` | 1 | 1 |
| `shared-failed-starts-refusal` | `test_ohci_ct` | 1 | 1 |
| `shared-before-start-refusal` | `test_ohci_ct` | 1 | 1 |
| `shared-start-size` | `test_ohci_ct` | 1 | 1 |
| `xhci-second` | `test_xhci_adapt` | 1 | 1 |
| `xhci-taken-marker` | `test_xhci_adapt` | 1 | 1 |
| `xhci-command-guard` | `test_xhci_adapt` | 1 | 1 |
| `xhci-command-valid` | `test_xhci_adapt` | 1 | 1 |
| `xhci-command-marker` | `test_xhci_adapt` | 1 | 1 |
| `xhci-given-debt` | `test_xhci_adapt` | 1 | 1 |
| `xhci-zero-debt` | `test_xhci_adapt` | 1 | 1 |
| `xhci-undecoded-refusal` | `test_xhci_adapt` | 1 | 1 |
| `xhci-given-cleared` | `test_xhci_adapt` | 1 | 1 |
| `xhci-record-decoded-debt` | `test_xhci_adapt` | 1 | 1 |
| `xhci-record-given-debt` | `test_xhci_adapt` | 1 | 1 |
| `xhci-start-seen-marker` | `test_xhci_adapt` | 1 | 1 |
| `xhci-start-seen-refusal` | `test_xhci_adapt` | 1 | 1 |
| `xhci-start-size` | `test_xhci_adapt` | 1 | 1 |
| `xhci-bit13` | `test_xhci_legctl` | 2 | 2 |
| `xhci-fresh-bit13` | `test_xhci_legctl` | 2 | 2 |

The shared and xHCI size, identity, reserved, flag and Legsup checks are removed one at a time. Other copies remove the second-record checks or markers, command-valid and command-preservation guards, the shared obligation's join, Offered and Legsup copies, Noted, each start-count guard, the before-start refusal, StartSeen, the xHCI given-debt retention and clear, each operand of the record's Owed union, the undecoded-debt refusal, and each start-size check. The last two drop bit 13 or use the stale read from before the ownership SMI.

The first run exposed a test gap: a shared-layer copy that replaced the join by an assignment survived because OHCI's outstanding-offer model reacquired the controller and set the debt again. The join case now gives Offered 0; the offer-copy case is separate. All 54 copies then failed an assertion on both compilers. No defect in src/ was found.

## Arrival and repository checks

- The xHCI comparison: 107 whole files, 403156 code tokens, 88 permitted regions (81 adaptations), zero differences. The new adaptation is source line 714 of xhci_init.c, pinned to the source commit, in the lane fragment; 48 range-made files are left to their range check.
- WINUSB 1.4's whole-file check: six files, 54667 code tokens, 403 regions, zero differences, including the manifest hash check. Its ranges check: three sources, 52 ranges, 227 edits, zero failures and zero destination differences.
- The three core-table regions in permitted-src.json and the two existing inserted blocks in ranges.json are edits of existing list items. They stay in the shared files under the "Not split" rule. The lane's new xHCI adaptation, changed manifest rows, roadmap task and README items are fragments. A split command confirmed that changed existing regions cannot be split as additions.
- The arrival hash check (`scripts/refresh-arrival-sha.ps1 -Check`): six manifests with two fragments gathered, 235 rows, every SHA-256 its file's, and its 38 self-test checks.
- Suite coverage (`scripts/check-suite-coverage.py`): 104 source units, all exercised, zero exemptions; its host test, `tests/test-suite-coverage.py`, passes.
- The text check, list check, rule check, gather-fragments check and git diff --check pass. The rule check retains its existing pending allowance for the compiler's stdarg.h; no new operating-system dependency is introduced.
- The whole build (`scripts/build.ps1`), on `a3e2d383` with this lane's fragments gathered into the shared lists as a batch gathers them: `BUILD PASSED`, `tests/test-checks.ps1` included. On the branch with the fragments not gathered, `tests/test-checks.ps1` fails two of its 29 cases (the arrival refresh in a scratch tree, which copies no `fragments/` folder, finds this lane's changed files stale); that is the scratch tree's view, not a stale row. No guest was run.

## Commands and artifacts

The final host-suite command is `scripts/test-usb.ps1 -Compiler msvc6,ow -Out out/rec0073-tu -Rebuild`, with RDCU_MSVC6, WATCOM, RDCU_WATCOM and RDCU_NASM pointing to the supplied kits. Its log is `out/rec0073-tu.log`; individual build logs and images are under out/rec0073-tu. Earlier iterations, including the test-only failures corrected before that final run, are kept in the ignored out folder. All compile runs were serial.

Other commands were `python out/rec0073-alter/alter.py`, the contract command above, `python scripts/gather-fragments.py check`, `python scripts/gather-fragments.py split --lane rec0073 scripts/arrival-usbnt/permitted-src.json scripts/arrival-usbnt/ranges.json`, the arrival strip comparison with src-xhci98.json, arrival-usbnt/arrival.py check with src-usbnt.json, arrival-usbnt/ranges.py check, refresh-arrival-sha.ps1 and its -Check, check-text.ps1, check-lists.ps1, check-rules.py, check-suite-coverage.py, tests/test-suite-coverage.py and git diff --check. Their results and the fixture limitations are stated above; source mirrors were read only at the pinned commits. No commit, push, merge, tag or guest run was made by this work.
