# The xHCI DMA layer's steps 4 and 5: record 0058

The readings of design record 0058's steps 4 (the wide pool's open and close) and 5 (staging's DMA blocks on the contract's services) on branch `wt/dma45` (`bb4f734`, step 4; `687bc2f`, step 5; merged with `dev` at `c15e95d`) and rdc-usb-windows's `wt/dma45-w` (`3b518261`, `d6ca14c5`); questions 1145 to 1148; roadmap task 4.4. GCC runs and the arrival, range and rule checks were made on the build host (GCC under WSL); `scripts/build-usb.ps1`, `scripts/test-usb.ps1`, `scripts/objcompare.py`, xHCI98's suites and rdc-usb-windows's build and checks on a second build host with copies of the same kits. Each reading is single. Not read yet in a guest: the readings section 8 of the record names are jobs of the lane's guest list for the release rounds.

| Reading | Result |
|---|---|
| `ranges.py check --map scripts/arrival/hcd-ranges.json` | step 4: 15 sources, 419 ranges, 1,713 edits, 0 failures; step 5: 1,714 edits, 0 failures |
| `strip_compare.py`, `src-xhci98.json` and `tests-xhci98.json` | 104 and 59 files, 0 differences each, at both steps |
| `apply_renames.py --check-map`; the rule check | exit 0; 177 files under `src/`, no fault |
| `test_xhci_wideopen` (new) with GCC 32-bit, MSVC 6.0 and Open Watcom 2 | "2304 opens (1152 withdrawn, 2 pools made, 2 refused), 10 closes (1 freed, 8 kept); 0 failures" |
| Eight altered copies of `xhci_xferio.c` with `test_xhci_wideopen`, GCC 32-bit | each fails: 7,503, 8, 20, 2,348, 16, 19, 2,304 and 8 failures (record 0058, section 11) |
| `test_xhci_stageopen` (step 5's cases added), `test_xhci_dmakeep`, `test_xhci_stagecopy` and the eight tests that include `xhci_xferio.c`, GCC 32-bit | each 0 failures |
| Seven altered copies of `xhci_staging.c` with `test_xhci_stageopen`, GCC 32-bit | each fails: 6, 17, 8, 11, 6, 2 and 1 failures |
| `scripts/test-usb.ps1 -Rebuild`, MSVC 6.0 and Open Watcom 2 (second build host) | exit 0; 98 programs a compiler, each exit 0 |
| `scripts/build-usb.ps1` (second build host) | exit 0; every unit ok with the four kits; the link of `src` 172 unresolved with each kit, 108 of them the xHCI core's host names, 0 outside the seam |
| `objcompare.py --base-rev 16f81a9` at `bb4f734` | 358 objects the same, 6 different: `xhci_xferio` with the four kits; `xhci_enumctl` with the NT 4.0 and Windows 2000 DDKs, its source unchanged, one function's register choice (record 0058, section 11, step 4; its cause inferred) |
| `objcompare.py --base-rev 16f81a9` at `16f81a9` | 364 objects the same, 0 differences |
| `objcompare.py --base-rev bb4f734` at `687bc2f` | 360 objects the same, 4 different: `xhci_staging` with the four kits |
| xHCI98's suites, `tests/xhci98/run-host-tests.cmd`, `RDCU_HOST_AMD64_REQUIRED=1` | 55 suites, 594,712 checks, 0 failures, "Host tests PASSED." |
| rdc-usb-windows: `arrival.py check` at each pin, and `--self-test` | 0 differences (501 and 504 permitted regions); 0 failures |
| rdc-usb-windows: `test_csvc` (the DMA services added), GCC 32-bit and 64-bit, and `tests/run-host-tests.ps1` | 76 checks and 79 checks, 0 failures; 60 lines "OK" |
| Eight altered copies of `rdcu_hcd_csvc.c` with `test_csvc`, GCC 32-bit and 64-bit | each fails at both widths: 9, 3, 3, 2, 2, 11, 1 (2 at 64 bits) and 4 failures |
| rdc-usb-windows: `build-wdm.ps1`, the import check, the settings, arrival manifest and platform checks | `rdcuxhci.sys` built x86 and amd64, release and qemu, 291, 293, 0 and 8 warning lines, 76, 77, 66 and 67 imports; 12 binaries within their lists in each flavour; 214 settings, 315 rows, 305 C files pass |
| The text checks of both repositories | not run: refused on the build host by its permission settings; each changed file checked ASCII with CRLF line endings by a script of the lane's |
