# The contract's isochronous slice: record 0063, step 1

The readings of design record 0063's step 1 (section 9, "Step 1 as built"; roadmap tasks 2.3 and 4.11) on branch `wt/iso`: contract 0.16 in `src/include/rdcuhost.h` and `rdcucore.h`, the front's two entries in `src/common/rdcufront.c`, and the shared layer's pure part, `src/common/rdcuiso.c` with `src/include/rdcuiso.h`, with their host tests `tests/host/test_isoslice.c` and `tests/host/test_front.c`. Nothing calls the pure unit yet and no core fills the two members, so the tests run the unit alone and the front against its model cores, with no controller and no fake host: host-only, not visible in a guest. GCC runs under WSL on the build host; Open Watcom 2's on the build host through `scripts/test-usb.ps1`.

| Reading | Result |
|---|---|
| `test_isoslice` with GCC 32-bit (`-std=c89 -pedantic -Wall -Wextra -Werror -ftrapv`) | `all 116 checks passed` |
| `test_isoslice` with GCC 32-bit under `-fsanitize=address,undefined -fno-sanitize-recover=all` | `all 116 checks passed`, no sanitizer line |
| `test_isoslice` with mingw-w64's GCC for amd64 (`-std=c89 -pedantic -Wall -Wextra -Werror`), run on the build host | `all 116 checks passed` |
| `test_front` with GCC 32-bit and 64-bit (`-std=c89 -pedantic -Wall -Wextra -Werror -ftrapv`, `RDCU_ON_CONTRACT`), and 32-bit under the sanitizers | `all 118 checks passed`, each (109 before this step, nine added: each of three model cores' two entries, through its member or answered `RDCU_E_NOT_SUPPLIED` with nothing written) |
| Twenty-five altered copies of `rdcuiso.c` (below), each with `test_isoslice.c`, GCC 32-bit | each fails, with a count of failed checks |
| Five altered copies of `rdcufront.c` (below), each with `test_front.c`, GCC 32-bit, `RDCU_ON_CONTRACT` | each fails: four with a count of failed checks, one by a fault (exit code 11 as the run reported it, a segmentation fault: its member called through `RDCU_NULL`) |
| `tests/compile/contract_host.c` and `core_table.c`, GCC 32-bit `-fsyntax-only -std=c89 -pedantic -Wall -Wextra -Werror`, and `core_table.c` 64-bit | no warning |
| `src/common/rdcuiso.c`, GCC 32-bit `-fsyntax-only -std=c89 -pedantic -Wall -Wextra -Werror` | no warning |
| `src/uhci/hcuhci.c`, `src/ohci/hcohci.c` and `src/ehci/hcehci.c`, each in its contract build, GCC 32-bit `-fsyntax-only -Wall -Wextra` | one warning each, `missing initializer for field 'CtlFrame'` at its table: C89 gives the two members `RDCU_NULL` there, as the record's question 1319 has it, and steps 3u, 3o and 3e set them; the xHCI core's table, written the same way, not compiled here |
| `scripts/check-rules.py` | `OK: rule check: 186 files under src/`, the one pending line it had before |
| `scripts/test-usb.ps1 -Compiler ow` | see below |

**The twenty-five** of `rdcuiso.c`, each with the number of the 116 checks it fails: rule 4 removed, the first reading keeping 0 (19); rule 2 unmasked (8); the lap's guard removed (6); a tie going back (1); no bound of 2^30 on an elapsed time (1); an idle answer repeating (6); an idle answer leaving the axis running (7); an ASAP stream's continuation ignoring now's microframe (1); the restart not rounded to the interval (4); `Ahead` off by one (3); `Behind` not checked (1); no overlap refused (5); late packets counted by their frame alone (3); a transfer of late packets alone accepted (4); the span checked on the first packet (7); `RDCU_ISOP_E_BUSY` and `RDCU_ISOP_E_FRAME` swapped (7); no bound on the count (2); an interval not a power of two taken (1); the next position at the last packet (11); a restart never noted (2); a refusal of the span writing the plan (2); the span compared by frame alone, its microframe dropped (3); the overlap tested on the pipe's next position rather than its last packet queued (3); that last packet's borrow from the frame lost (1); a microframe of 8 taken (1). Checks were added where a copy first passed: a span refused writes no plan (for each policy), the borrow case (the last packet queued at 1002.7 before a lead of 1003.0).

**The five** of `rdcufront.c`: `RdcuCtlFrame` calling a member left `RDCU_NULL` (a fault); `RdcuCtlFrame` never calling its member (4); `RdcuPipeIsoInfo` answering `RDCU_OK` for a member left `RDCU_NULL` (1); `RdcuPipeIsoInfo` passing no `info` (2); `RdcuCtlFrame` passing no `now` (2).

**Open Watcom 2** (`scripts/test-usb.ps1 -Compiler ow -Rebuild`, private output folder): 142 programs, each exit 0, `test_front` among them, `all 118 checks passed`, 0 build warnings. The programs with build warnings have Open Watcom's W202 and W200 alone, in `xhci_list.h` and the xHCI98 and connection manager suites' own files and fakes, none in a file this step changes. In that run the new test was named `test_iso`, which is also the name of xHCI98's suite in `tests/xhci98`: the script's list took xHCI98's, so the run built and ran that suite under the name and not the new test. The new test was renamed `test_isoslice` and the script run again over the same folder, reusing the programs whose inputs had not changed: 143 programs, each exit 0, `test_isoslice` among them, `all 106 checks passed`, 0 build warnings, xHCI98's `test_iso` as in the first run. The pure unit's two corrections after it (the span compared as a position, the overlap tested on the last packet queued) and the ten checks added for them were run with GCC alone, at 32 and 64 bits and under the sanitizers (rows above); Open Watcom 2 was not run again, no local slot being free.

Not run: MSVC 6.0's suites (one compiler suite in a lane, the batch's whole build runs both), `scripts/build-usb.ps1` and `tests/compile/build-contract.ps1` on their kits (the batch's whole build), `scripts/check-idlen.ps1`. The altered copies were not built with MSVC 6.0 or Open Watcom 2. Logs were kept with the runs and are not tracked.

## Step 2

The readings of record 0063's step 2 (section 9, "Step 2 as built") on branch `wt/iso2`, with record 0056's step 7's rest and record 0060's step 2a merged in first: `usbnt.h`'s members and status, `src/common/usbiso.c`, `rdcuctl.c`'s mapping and `rdcudev.c`'s two entries and its submit, with `tests/host/test_ctdev.c`'s case of them in the contract build and `tests/host/test_isoseam.c` in the seam's. No core sets `FrameRead` yet, so the tests drive the shared layer through a model core (`test_ctdev`) and a table made by hand (`test_isoseam`): host-only, not visible in a guest. GCC runs under WSL on the build host; MSVC 6.0's and Open Watcom 2's on the build host through `scripts/test-usb.ps1`.

| Reading | Result |
|---|---|
| `test_ctdev` with GCC 32-bit (`-std=c89 -pedantic -Wall -Wextra -Werror -Wno-missing-field-initializers`, `RDCU_ON_CONTRACT`), plainly and under `-fsanitize=address,undefined -fno-sanitize-recover=all` (leak detection off: the suite's kept transfers stay the controller's by design) | `all 663 checks passed`, each (609 before this step, 54 added) |
| `test_isoseam` with GCC 32-bit (the same flags, no define), plainly and under the sanitizers | `all 27 checks passed`, each |
| `test_front`, `test_isoslice` (GCC 32-bit, as above) | `all 118 checks passed`, `all 116 checks passed`, unchanged |
| `test_ohci_ctm`, `test_ctlcommon`, `test_ohci_ct`, `test_uhci_ct`, `test_ehci_ct` with GCC 32-bit, linking `usbiso.c` and `rdcuiso.c` | 228, 627, 242 and 347 checks all passed; `553 checks, 0 failure(s)` |
| After `dev` (batch 17) was merged in: the same GCC suites again, and `test_xhci_ct`, new on `dev`, linking the two units | the same counts; `test_xhci_ct: 382 checks, 0 failures`; MSVC 6.0 and Open Watcom 2 not run again after that merge |
| After the review's fix (the contract's `RdcuPipeIsoInfo` refused at the absence notice, not at `Gone`, `usbiso.c` and `rdcudev.c`; `test_ctdev`'s case of a device gone before its notice): the GCC suites, plainly and under the sanitizers, and the altered copies again | the same counts and verdicts as above, the altered copies as listed below; MSVC 6.0 and Open Watcom 2 not run again |
| Every unit of `src/common`, the UHCI, OHCI and EHCI cores and the interim xHCI core, GCC 32-bit `-c` in each build | before `dev`'s batch 17 was merged in: every one compiles but the interim xHCI core in the contract build (`OsGetConfig` undeclared), a reading from before that core's contract adaptation (record 0056, step 7x, on `dev` with batch 17); after the merge, every one compiles, the interim xHCI core in its contract build among them |
| `tests/compile/contract_host.c` and `core_table.c`, GCC 32-bit | compile, with the log part's members and the slice's two in order |
| Twenty-five altered copies of `rdcudev.c`, `usbiso.c` and `rdcuctl.c` (below), each with `test_ctdev`, GCC 32-bit | each fails, with a count of failed checks |
| Twenty altered copies of `usbiso.c` (below), each with `test_isoseam`, GCC 32-bit | each fails, with a count of failed checks |
| `scripts/check-rules.py` | `OK: rule check: 191 files under src/`, the one pending line it had before |
| `scripts/test-usb.ps1` (MSVC 6.0 and Open Watcom 2) | see below |

**The twenty-five** with `test_ctdev`: an explicit start let through to a core without `FrameRead`; a policy not listed accepted; `MaxPackets` itself refused; one packet above it accepted; `StartFrame` not written back; the policy not passed to the core; the start frame not passed; a transfer no core placed giving back no start; `RdcuCtlFrame` and `RdcuPipeIsoInfo` without the member answering `RDCU_E_PARAM`; the microframe not given; the seam's refusal not mapped, the absence answered `RDCU_E_PARAM`; `MaxPackets` copied from another member; in `usbiso.c` a sleeping controller's counter read, an idle answer given a microframe, the clock not read, the counter's mask not the core's, a gone device's limits given, the contract's limits refused at `Gone`, before the absence notice (with `test_ctdev` alone), `Behind` wrong, the interval in `bInterval`, limits given by a core without `FrameRead`, the microframe read not given, the frame not the axis's; in `rdcuctl.c` `USB_ERR_FRAME` not mapped. **The twenty** with `test_isoseam`: the ten of `usbiso.c` above but the one at `Gone`, and a controller not running, failed, removed or retired read, a high-speed pipe's transactions not counted, a full-speed packet multiplied, a pipe not open given limits, the counter read without the lock, `Span` not given, the seam's clock not read. Checks were added where a copy first passed: `MaxPackets` set apart from `wMaxPacketSize` in `test_ctdev`; seventy seconds unread on OHCI's 16-bit counter (beyond a whole lap) and a full-speed pipe with `Mult` set in `test_isoseam`.

**MSVC 6.0 and Open Watcom 2** (`scripts/test-usb.ps1`, private output folder, in a local heavy slot): the first run, with `-Rebuild`, failed one program with both compilers, `test_zlp_uhci`, whose check of `USB_XFER`'s size the two members appended move (108 to 116 bytes, 32-bit); the check was changed to follow them. The second run, reusing the programs whose inputs had not changed: 136 programs with each compiler, each exit 0, `test_ctdev` (`all 663 checks passed`), `test_isoseam` (`all 27 checks passed`) and `test_zlp_uhci` among them; the script's exit code 1 there was its VxD helpers' tests, not built because NASM was not linked into the worktree, and Open Watcom 2 noted one warning in `test_isoseam.c` (W201, a check of constants alone), which was changed to check the answer's members. The third run, NASM linked, over the same folder: 146 programs with each compiler, each exit 0 (the VxD helpers' tests among them), `test_isoseam` rebuilt, `all 27 checks passed` and 0 build warnings with each; script exit code 0.

Not run: `scripts/build-usb.ps1` and `tests/compile/build-contract.ps1` on their kits (the batch's whole build), `scripts/check-idlen.ps1`; the GCC suites at 64 bits (the build host's WSL GCC is LP64, where `rdcutypes.h` refuses a 64-bit `ULONG`); the altered copies with MSVC 6.0 or Open Watcom 2. Logs were kept with the runs and are not tracked.

## Step 3u

The readings of record 0063's step 3u (section 9, step 3u) on branch `wt/iso3u`, from `wt/iso2`: the UHCI core's slice (`src/uhci/hcuhci.c`): `UhciFrameRead` in `HCD_OPS.FrameRead` (FRNUM's 11 frame bits, no microframe, defect D1 corrected), the core's own frame extension replaced by `UsbIsoFrameNow` on `USB_HC.IsoAxis`, `IsoSubmit` through `RdcuIsoPlace` with late packets not linked and answered `USB_ERR_FRAME`, a refused start answered `USB_ERR_FRAME` with `IsoFrame` not written, a full ring `USB_ERR_BUSY` and `IsoFrame` from the plan, `USB_HC.IsoMaxPackets` 512 at the start, and the table's `CtlFrame` and `PipeIsoInfo` `UsbDlCtlFrame` and `UsbDlPipeIsoInfo`; with `tests/host/test_uhci_ct.c`'s rows. The contract register model does not execute the schedule, so a transfer is placed and its descriptors read back, not run; the seam's `test_sched_uhci.c` executes its isochronous IN and OUT unchanged through the new `IsoSubmit`. Host-only, not visible in a guest. GCC runs under WSL on the build host.

| Reading | Result |
|---|---|
| `test_uhci_ct` with GCC 32-bit (`-std=c89 -pedantic -Wall -Wextra -Werror -Wno-unused-parameter`, `RDCU_ON_CONTRACT`) | `all 375 checks passed` (347 before this step, 28 added) |
| `test_sched_uhci`, `test_irq_uhci`, `test_bios_uhci`, `test_gone_uhci` and `test_zlp_uhci` with GCC 32-bit (the same flags, and `-Wno-missing-field-initializers` where the test has stub cores' tables), each linking `usbiso.c` and `rdcuiso.c` | each `0 failure(s)` |
| Seven altered copies of `hcuhci.c` (below), each with `test_uhci_ct`, GCC 32-bit | each compiles and fails, with a count of failed checks |
| `scripts/check-rules.py` | `OK: rule check: 192 files under src/`, the one pending line it had before |

**The seven** of `hcuhci.c`, each with the number of the 375 checks it fails: `IsoMaxPackets` not set at the start (2); the table's two members left `RDCU_NULL` (5); `FrameRead` returning FRNUM whole with a 16-bit mask, the D1 offset back (8); a late packet linked (1); the ring's bound one short (3); `IsoFrame` written from the start asked, not the plan (1); a refused start writing `IsoFrame` (1).

Not run: `scripts/test-usb.ps1` (MSVC 6.0 and Open Watcom 2), `scripts/build-usb.ps1` and `tests/compile/build-contract.ps1` on their kits (the batch's whole build), `scripts/check-idlen.ps1`, `scripts/check-text.ps1` and `scripts/check-lists.ps1` (no Python form of them in this repository), the harness's build and run in QEMU (a guest reading, held for the release rounds); the GCC suites at 64 bits (the build host's WSL GCC is LP64, where `rdcutypes.h` refuses a 64-bit `ULONG`, as step 2 recorded); `test_irq_thread`, whose Win32 thread calls have no WSL GCC form. The altered copies were not built with MSVC 6.0 or Open Watcom 2. Logs were kept with the runs and are not tracked.

## Step 2x

The readings of record 0063's step 2x (section 9, "Step 2x as built") on branch `wt/x63s2x`, from `dev` with record 0060's step 2c (`wt/x60s2c`) under it: the xHCI core's frame axis with its lap guard (`src/xhci/xhci_frameax.c`, `xhci_init.c`'s `XhciFrameRead` and `XhciFrameSample`), the publication's sample, a moved start's estimate and `StartFrame` (`src/xhci/xhci_xferio.c`), the owner's packet lengths, and the adapter's `CtlFrame`, `PipeIsoInfo` and the submit's refusals (`src/xhci/xhci_adapt.c`, `xhci_adapt_dev.c`). Host-only, not visible in a guest: no host of the contract opens an isochronous pipe of the xHCI core yet.

| Reading | Result |
|---|---|
| `scripts/test-usb.ps1 -Rebuild`, MSVC 6.0 and Open Watcom 2, in a local heavy slot, at the code commit | 152 test programs a compiler; every one exit 0 but `test_xhci_fill` with MSVC 6.0 (1 failure: its check that the admission wrote the packets' lengths, which step 2x reverses; Open Watcom 2's build of it came after the test was changed, while the run went on); `test_xhci_frameax: 44 checks, 0 failures`, `test_xhci_iso`, `test_xhci_adapt`, `test_xhci_claim`, `test_xhci_done`, `test_xhci_gone`, `test_xhci_plan`, `test_xhci_promote`, `test_xhci_wideopen`, `test_xhci_xfermark`, `test_xhci_ctl` `0 failures` each and `test_cmd: 1143 checks, 0 failures`, with each compiler; Open Watcom 2's warnings in the suites the step touches each W202 (a static function of `src/xhci/xhci_list.h` or of the suite defined but not used): `test_xhci_frameax` 5, `test_cmd` 11 (6 before the step, five from `xhci_frameax.c`), `test_xhci_adapt` 26 (as before) |
| The same script after `test_xhci_fill.c`'s and `test_xhci_adapt.c`'s change, its cache rebuilding the two | 304 runs, each exit 0, 249 of the programs reused as their inputs were unchanged; `test_xhci_fill` and `test_xhci_adapt` `0 failures` with each compiler |
| `test_xhci_frameax`, `test_xhci_iso` and `test_xhci_adapt` with GCC 32-bit under WSL (`-std=c89 -pedantic -Wall -Wextra`, `__stdcall` and `__cdecl` defined empty) | `test_xhci_frameax: 44 checks, 0 failures`; `test_xhci_iso: 0 failures`; `test_xhci_adapt: 0 failures` |
| Twenty-five altered copies (below), each with its suite, GCC 32-bit under WSL alone | each compiles and fails, with a count of failed checks |
| `scripts/arrival/strip_compare.py` with `src-xhci98.json`, against xHCI98's checkout | 0 differences, 73 permitted regions applied (66 of them adaptations; four new, of `xhci_init.c`) |
| `scripts/arrival-usbnt/ranges.py check --map scripts/arrival/hcd-ranges.json`, against xHCI98's checkout | 0 failures, every destination 0 differences |

**The twenty-five**, each with the count of failed checks. Of `xhci_adapt.c`, with `test_xhci_adapt`: the window not checked at the submit (3); `Ahead` one more (1); `RDCU_ISOF_MOVES` not set (1); `MaxPacketBytes` not capped at a page (1); the microframe written 0 (2); `HCD_USBD_BAD_START_FRAME` not mapped (1); `RDCU_E_GONE` not answered (1); `Lead` without its frame (1). Of `xhci_adapt_dev.c`, with `test_xhci_adapt`: the packet bound one more (4); the policy not checked (2); a list of no packet accepted (2). Of `xhci_xferio.c`, with `test_xhci_iso`: no sample in the publication's hold (1); the sample after `XhciFrameIdNow` (1); a moved start keeping the frame asked (3); `StartFrame` written for ASAP alone (2); the lengths derived from the offsets as before (10,630); a packet past the next one's offset accepted (337); a packet past the buffer accepted (26); `HCD_USBD_BAD_START_FRAME` not mapped (1); a new flow's first Frame ID taken as moved (1). Of `xhci_frameax.c`, with `test_xhci_frameax`: no guard (23); the tie going back (2); the elapsed time not capped (2); the guard from a whole lap (1); every advance forward (5).

**After the review's findings** (the packets of a transfer whose start the admission refused at the fill answered `RDCU_E_FRAME`, `hcdIsoRdcuStatus`; the guard driven through the real frame reads, `test_cmd`'s `test_frame_axis`):

| Reading | Result |
|---|---|
| `test_xhci_iso` and `test_cmd` with GCC 32-bit under WSL | `test_xhci_iso: 0 failures`; `test_cmd: 1156 checks, 0 failures` (1143 before, 13 added) |
| `test_cmd` with the altered `xhci_frameax.c` of no guard, GCC 32-bit | 4 failures |
| Two altered copies of `xhci_init.c`, each with `test_cmd`, GCC 32-bit: the clock not kept by `XhciFrameRead`; `XhciFrameSample` by the counter's delta alone | 1 failure; 4 failures |
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2, its cache rebuilding the changed suites | 304 runs, each exit 0, 238 of the programs reused; `test_cmd: 1156 checks, 0 failures` and `test_xhci_iso: 0 failures` with each compiler, Open Watcom 2 giving `test_cmd` the 11 W202 warnings of the first run |
| `scripts/arrival/strip_compare.py` with `tests-xhci98.json` | 0 differences, 19 permitted regions applied (17 of them adaptations) |
| `scripts/refresh-arrival-sha.ps1` | three rows refreshed in the lane's fragments: `src/xhci/xhci_init.c`, `tests/xhci98/test_cmd.c`, `tests/xhci98/run-host-tests.cmd`; then `-Check` clean |

Not run: `scripts/build-usb.ps1` and `tests/compile/build-contract.ps1` on their kits (the batch's whole build), `scripts/objcompare.py`; the altered copies with MSVC 6.0 or Open Watcom 2. These readings left one gap: no suite ran `hcdIsoPublish` over the real frame reads (the publication's order of the sample and the Frame ID was `test_xhci_iso`'s, on stubs). `tests/host/test_xhci_isopub.c`, added later on this branch and registered in `scripts/test-usb.ps1`, closes it (`docs/testing/xhci-isopub.md`).

## Step 3o

The readings of record 0063's step 3o (section 9, "What steps 3u, 3o and 3e each add"; roadmap task 2.3) on branch `wt/iso3o`, the OHCI core's wiring of the slice built on step 2 (`src/ohci/hcohci.c`): `HCD_OPS.FrameRead` over FMNUMBER's 16 bits with no microframe, onto the axis through `UsbIsoFrameNow` in place of `FrameExt` and `FrameRaw`; `IsoSubmit` placed by `RdcuIsoPlace` with `IsoPolicy` and `IsoStart`, its leading late packets not linked and answered `USB_ERR_FRAME`, a refused start `USB_ERR_FRAME`, a full ring `USB_ERR_BUSY`, `IsoFrame` from the plan; `USB_HC.IsoMaxPackets` 63 at the start; the table's `CtlFrame` and `PipeIsoInfo` set to `UsbDlCtlFrame` and `UsbDlPipeIsoInfo`. Tested on `tests/host/test_ohci_ct.c` (the frame counter, the pipe's capacity and the table's two entries) and `tests/host/test_sched_ohci.c` (an explicit start in its frame with `StartFrame` written back, late packets not linked, a start outside the window refused); `scripts/test-usb.ps1` and `tests/harness/run_harness.py` link `usbiso.c` and `rdcuiso.c` with the core. Host-only, not visible in a guest.

| Reading | Result |
|---|---|
| `test_ohci_ct` with GCC 32-bit (`RDCU_ON_CONTRACT`) | 251 checks, 0 failures |
| `test_sched_ohci`, `test_ohci_done`, `test_irq_ohci`, `test_bios_ohci` and `test_ohci_ctlsplit` with GCC 32-bit | each 0 failures or OK |
| `test_ohci_ctm`, `test_ctdev`, `test_isoseam`, `test_isoslice` and `test_front` with GCC 32-bit | 228, 663, 27, 116 and 118 checks, 0 failures |
| `test_isoslice` and `test_front` with GCC 64-bit | `test_front` 118 checks; `test_isoslice` refused by `rdcutypes.h`'s 32-bit `ULONG` rule, as its record has it |
| `scripts/check-rules.py` | `OK: rule check: 192 files under src/` |

Not run in the lane: MSVC 6.0's and Open Watcom 2's suites, `scripts/build-usb.ps1` and `tests/compile/build-contract.ps1` on their kits (the batch's whole build), and the altered copies with the two compilers. The permitted regions of `hcohci.c` in `scripts/arrival-usbnt/permitted-src.json` are the lane's, the operations table's and the core's table widened in the batch.

## Step 3e

The readings of record 0063's step 3e (section 9, "What steps 3u, 3o and 3e each add"; roadmap task 2.3) on branch `wt/iso3e`, the EHCI core's wiring of the slice built on step 2: `EhciFrameRead` in `HCD_OPS` (`FRINDEX` >> 3 and its microframe, FALSE while asleep or reading all ones), `UfExt` read through `UsbIsoFrameNow` on `USB_HC.IsoAxis`, `IsoSubmit` placed through `RdcuIsoPlace` with `IsoPolicy` and `IsoStart`, late packets not linked and answered `USB_ERR_FRAME`, a refused start `USB_ERR_FRAME` and a full ring `USB_ERR_BUSY`, `IsoFrame` from the plan, `USB_HC.IsoMaxPackets` 128 at the start, and the table's `CtlFrame` and `PipeIsoInfo` set to `UsbDlCtlFrame` and `UsbDlPipeIsoInfo`; `scripts/test-usb.ps1` links `usbiso.c` and `rdcuiso.c` into every test that includes the core, the harness (`tests/harness/run_harness.py`) the same. Tested on `tests/host/test_ehci_ct.c` (the contract build, its new cases) and `tests/host/test_sched_ehci.c` (the seam build, whose isochronous transfers run through the new submit). Host-only, not visible in a guest. GCC runs under WSL on the build host; MSVC 6.0's and Open Watcom 2's run in the batch's `scripts/test-usb.ps1` step, not in the lane.

| Reading | Result |
|---|---|
| `test_ehci_ct` with GCC 32-bit (`-std=c89 -pedantic -Wall -Wextra -Werror -Wno-unused-parameter`, `RDCU_ON_CONTRACT`) | `613 checks, 0 failure(s)` (553 before this step, 60 added) |
| `test_sched_ehci` with GCC 32-bit (the same flags, no define), linking `usbiso.c` and `rdcuiso.c` | `0 failures` |
| Nine altered copies of `hcehci.c` (below), each with `test_ehci_ct`, GCC 32-bit | each fails: eight with a count of failed checks, one by a fault (exit code 11, a segmentation fault: its `CtlFrame` called through `RDCU_NULL`) |
| `scripts/check-rules.py` | `OK: rule check: 192 files under src/`, the one pending line it had before |

**The nine** of `hcehci.c`, each with the number of the 613 checks it fails: `FrameRead` giving the raw `FRINDEX`, not its frame bits (13); `FrameRead` giving a microframe of 7 (10); a late packet answered `USB_ERR_BUSY`, not `USB_ERR_FRAME` (1); a late packet linked (2); `IsoFrame` one frame off the plan (2); `IsoMaxPackets` not set at the start (4); the restart lead one frame short (3); a refused start answered `USB_ERR_BUSY`, not `USB_ERR_FRAME` (3); the table's `CtlFrame` left `RDCU_NULL` (a fault, its member called through it).

Not run: MSVC 6.0's and Open Watcom 2's suites (one compiler suite in a lane; the batch's whole build runs both), `scripts/build-usb.ps1` on its kits (the batch's whole build, which compiles the core on the amd64 WDK 7.1 kit among them), `scripts/test-usb.ps1` (a PowerShell script, not run from this lane), `scripts/check-text.ps1` and `scripts/check-lists.ps1` (no Python equivalent in this repository); the GCC suites at 64 bits (the build host's WSL GCC is LP64, where `rdcutypes.h` refuses a 64-bit `ULONG`). Logs were kept with the runs and are not tracked.

## After the review of step 3e

The EHCI core keeps a pipe's next position as a frame on the frame axis and its microframe, in the core's own pipe state (`EISO.NextFrame` and `NextUf`), not as `USB_PIPE.IsoNext`'s 32-bit count of microframes, whose frame bits are 29: a stream whose next frame is at or above 0x20000000, or whose frames straddle it, is placed where its first transfer's packets end, and an explicit start over those frames is refused; the count is still written for the field's own meaning. The completion's wait for a transfer's last frame takes the difference modulo the microframe count's lap, 2^29 frames, so that a transfer whose frames straddle it is not taken as passed as soon as it is queued. `test_ehci_ct` reaches the placement alone; `test_sched_ehci` runs the same streams through its register and device model, so its transfers also complete.

| Reading | Result |
|---|---|
| `test_ehci_ct` with GCC 32-bit (`-std=c89 -pedantic -Wall -Wextra -Werror -Wno-unused-parameter`, `RDCU_ON_CONTRACT`) | `629 checks, 0 failure(s)` (613 before the fix, 16 added) |
| `test_sched_ehci` with GCC 32-bit (the same flags, no define), linking `usbiso.c` and `rdcuiso.c` | `0 failures` |
| Four altered copies of `hcehci.c` (below), GCC 32-bit, each with both suites | the next position read again from `IsoNext`, masked where it is read and masked where it is stored: 4 checks of `test_ehci_ct` and 11 of `test_sched_ehci` fail; the completion's difference taken modulo 2^32: 2 checks of `test_sched_ehci` fail, `test_ehci_ct` reaching no completion |
| The other host tests that include `src/ehci/hcehci.c`, GCC 32-bit (`test_irq_ehci`, `test_ehci_handoff`, `test_ehci_mode`, `test_ttclear`, `test_hubmtt`, `test_zlp_ehci`, `test_ehci_ctlsplit`, `test_ehci_stop`, `test_ehci_chip`, `test_bios_ehci`) | each exits 0; `test_ehci_handoff`, `test_ehci_stop` and `test_bios_ehci` write partial `HCD_OPS` tables of their own and built with `-Wno-missing-field-initializers` (record 0063, step 1) |
| `scripts/check-rules.py` | `OK: rule check: 192 files under src/`, the one pending line it had before |
| `scripts/check-text.ps1`'s rule, by a Python equivalent | `719 files, ASCII with CRLF endings` (16 self-test cases) |
| `scripts/check-lists.ps1`'s summary check, by a Python equivalent, the fragments gathered first | `77 ticked tasks, every summary sentence agrees`; `8 fragment(s) of 5 shared list(s), each gathers` |

**The four** of `hcehci.c`: the next position read from `USB_PIPE.IsoNext` and shifted right, as before the fix; the same masked to 29 bits where it is read; masked to 29 bits where it is stored; the completion's difference taken modulo 2^32, as before the fix.

Not run: MSVC 6.0's and Open Watcom 2's suites (one compiler suite in a lane; the batch's whole build runs both), `scripts/build-usb.ps1` on its kits (the batch's whole build, which compiles the core on the amd64 WDK 7.1 kit among them), `scripts/test-usb.ps1` and the two check scripts as PowerShell (not run from this lane; their rules ran as the Python equivalents above), the GCC suites at 64 bits (the build host's WSL GCC is LP64, where `rdcutypes.h` refuses a 64-bit `ULONG`), and `test_ehci_sleep.c`, which runs its second thread on Win32 fibers and so has no GCC build here. Logs were kept with the runs and are not tracked.

## Task 4.15, steps A1 and A2

These are x86 host readings of record 0063, sections 14.2, 14.5 and 14.7.
The wide packets and the event loss fence were enabled in fixtures. Contract
0.43 still uses the old endpoint limit, packet count, allocation and
publication. The xHCI ring and device layer models were run separately.

| Command or fixture | Host reading |
|---|---|
| `scripts/test-usb.ps1 -Suite test_iso,test_td -Rebuild`, before the builder and residual changes, MSVC 6.0 and Open Watcom 2 | Exit 1. On each compiler `test_iso` exited 5 with two failed overflow-chain checks and three failed tail or residual checks. `test_td` passed all 67,792 checks. The NASM preflight also reported its unset path in this run. |
| `scripts/test-usb.ps1 -Suite test_xhci_gonelatch -Rebuild`, before the fence, MSVC 6.0 and Open Watcom 2 | Exit 1. Both executables failed 19 checks for the provisional result, continuation, loss verdict and surviving tail. |
| `scripts/test-usb.ps1 -Suite test_iso,test_td,test_xhci_devev,test_xhci_gonelatch,test_xhci_gonelatch_qemu -Rebuild`, MSVC 6.0 and Open Watcom 2 | Exit 0. Each compiler passed 1,639, 67,800, 571, 104 and 109 checks respectively, with zero build warnings. |
| `scripts/test-usb.ps1 -Suite test_iso,test_td,test_xfer,test_cmd,test_xhci_iso,test_xhci_isopub,test_xhci_adapt,test_xhci_devev,test_xhci_gonelatch,test_xhci_gonelatch_qemu,test_xhci_suspedge,test_xhci_fill,test_xhci_claim,test_xhci_done,test_xhci_ringagain,test_xhci_gone,test_xhci_plan,test_xhci_promote,test_xhci_wideopen,test_xhci_stagecopy,test_xhci_reset,test_xhci_dmakeep,test_xhci_fwhalt,test_xhci_stageopen,test_xhci_stageopen_qemu,test_xhci_xfermark,test_xhci_zero64,test_pipe -Rebuild`, MSVC 6.0 and Open Watcom 2 | Exit 0. All 28 suites passed on each compiler. The six suites covering the final staging and publication changes were then rebuilt with `-Suite test_xhci_stagecopy,test_xhci_stageopen,test_xhci_stageopen_qemu,test_xhci_dmakeep,test_xhci_iso,test_iso -Rebuild` and passed on both compilers. |
| Altered copies compiled with MSVC 6.0, `-W3`, `XHCI_HOST_TEST` and the same test entry wrapper | All 28 compiled and each failed at least one fixture check. This first reading of the altered copies was made on MSVC 6.0 only. |
| The same 28 altered copies, each applied to a scratch copy of the tree and run with `scripts/test-usb.ps1 -Suite <fixture> -Rebuild`, MSVC 6.0 and Open Watcom 2, after the drain and reset change below | Each run exited 1 with zero build warnings, failing the same number of checks on both compilers as listed below, except the head IOC/BEI change, which failed 159 checks on MSVC 6.0 and 158 on Open Watcom 2. |

The builder checked overflow indices, counts, addresses, byte sums and
normalization before emission. Aligned 65,536 bytes occupied one TRB,
unaligned 65,536 bytes occupied two, and an empty interval used one empty
Isoch TRB. The fixture reads covered legacy 3/15 burst fields, Frame ID and
SIA, ISP, CH, IOC and BEI, cumulative packet TD Size with partial and saturated
counts, and the pre-1.0 KiB form at 3 KiB.

The completion model measured 8,064 bytes from the middle of a
4,096 + 4,096 + 512 byte chain. The IOC tail's duplicate residual of 700
left those bytes, status and ResidualRejects intact and retired the TD once.
A fresh narrow 700 + 324 byte tail short with residual 100 still measured
924 bytes. A duplicate IOC tail no longer counts in ResidualRejects: it is
classified as answered before the residual is validated. A fresh residual of 325 on its 324-byte tail now fails with zero
Actual. The engine continues to report DATA_UNDERRUN for an isochronous
short, and the contract reports the successful interval with its measured
bytes. The dry event with a TD pointer rang the endpoint again without
answering a packet, and Stopped Short Packet recorded no partial bytes.

Event Ring Full, Host Controller Event Lost and Transfer Event Lost each
prevented the surviving tail from reaching the transfer engine. The bounded
dispatch fixture held an earlier result to the continuation and observed one
loss verdict after ERDP and one recovery request. The device fixture kept
the invalidated retirement and the outstanding DMA owned for recovery. The
staging fixture suppressed a copy that still carried old bytes, and the
publication fixture refused ring reuse through the pending verdict and loss.

The altered copies failed the following number of checks. For the overflow
index, overflow count, per-packet run bound, high dword, window, merge, sum
and preflight changes the counts were 2, 2, 2, 2, 4, 2, 2 and 8. The KiB,
burst, empty-address, legacy split, cumulative rounding, saturation and
head IOC/BEI changes failed 6, 4, 1, 2, 1,873, 2,770 and 159. Validating
a duplicate, accepting a residual up to the TD prefix, and rejecting a
fresh tail short failed 2, 2 and 30. Releasing at the bound and dispatching
after loss failed 9 and 3. Omitting each of the three loss latches failed
2 apiece. Bypassing the provisional queue, dry dispatch, publication fence,
staged copy suppression and byte invalidation failed 4, 15, 2, 3 and 2.

The record's older tail-short reference already measured a fresh narrow
tail in the tree used for these readings. The preparatory change adds the
named-TRB residual bound and moves duplicate handling ahead of it. It reuses
the existing cumulative TD Size arithmetic and legacy splitting. The run
bound is supplied explicitly in fixture requests until the wide open and
mapping steps supply it. The loss fence holds ISO results before the
existing DoneList and StageCopyQueue rather than placing provisional
results on those queues.

No guest or controller reading, combined recovery on a live controller,
full build gate or GCC run was made. The Open Watcom altered-copy run is
recorded in the table above.

### Held results at a pipe drain and at a new event ring

Three paths left results the fence held on the provisional list. A pipe drain
(a cancel, a close or a device gone) between two passes of one event drain
left the pipe's held results linked, for a later verdict to retire after the
pipe had ended. A reset or restart that programmed a clean event ring
cleared the owed verdict but left the held results linked. The DevAddr
hold's software retirement of one record (HcdIoRetireLocked) put a held or
lost record on the done list while it was still linked, so a later verdict
or pipe drain could retire it again. The hold now takes the record off both
lists first, with its bytes discarded. The pipe drain now
unlinks the pipe's held results, repairs the tail and releases them once as
lost. The new event ring moves every held result to the lost records, marked
lost with its Actual discarded, for the existing stop/reset or retained-device
release.

| Command or fixture | Host reading |
|---|---|
| `scripts/test-usb.ps1 -Suite test_xhci_iso`, the drain fixture before the change, MSVC 6.0 | Exit 1, 16 failed checks: the drained pipe's held records stayed linked, the tail was not repaired and the records were not released, for the cancel, close and device-gone drains and for a drain of the list's middle and head. |
| test_xhci_iso hold retirement cases | HcdIoRetireLocked on a held record between two others and on the last held record: the record leaves the list, the tail repaired, on the done list once with its bytes discarded. On a lost record: it leaves the lost records, and the pipe's drain does not release it again. |
| test_xhci_iso drain fixture | Cancel, close and device-gone drains between passes, with the drained pipe's records at the head and tail and another pipe's record between them, and at the middle and tail with the other pipe's record at the head. Records already lost on this pipe and on another pipe: this pipe's released once with the loss status, an outstanding lost record drained with the loss status, the other pipe's left until its own drain. |
| New test_xhci_fencestop | The real event drain, device layer, transfer engine, pipe drain and event ring programming on a modelled BAR. A bounded first pass holds two shorts. A cancel races the drain. The continuation reads Event Ring Full, Host Controller Event Lost or Transfer Event Lost and suppresses the surviving tail, asking one reset. The stop keeps the latch, and the stop's two drains release every record once with zero Actual, no staged copy and the loss status. Publication is refused from the first pass until the restart's clean event ring, which clears the latch; a short after the restart is measured as 924 bytes and retired once. A reset and restart between passes moves the held results to the lost records before the next drain, whose verdict retires nothing of the old ring. A cancel's drain between passes releases the held results once, and the next verdict retires nothing again. |
| `scripts/test-usb.ps1 -Suite test_xhci_iso,test_xhci_isopub,test_xhci_devev,test_xhci_gonelatch,test_xhci_gonelatch_qemu,test_xhci_isofill,test_xhci_isomap,test_xhci_fencestop,test_iso,test_td,test_xhci_suspedge,test_xhci_fwhalt,test_xhci_zero64,test_xhci_quirk96,test_xhci_legctl,test_cmd,test_xhci_adapt,test_xhci_stagecopy,test_xhci_isostage -Rebuild` | Exit 0, 19 suites per compiler on MSVC 6.0 and Open Watcom 2, zero build warnings. test_xhci_fencestop passed 314 checks on each compiler; test_iso, test_td, test_xhci_devev and test_xhci_gonelatch passed 1,639, 67,800, 571 and 104 checks. |
| Eleven altered copies, run as the 28 above, MSVC 6.0 and Open Watcom 2 | Each run exited 1 with zero build warnings and the same count on both compilers. |

The eleven altered copies failed these checks per compiler. Leaving the held
results linked in the shared unlink of the pipe drain and the hold failed 19
in test_xhci_iso and 9 in test_xhci_fencestop. Not repairing the tail failed
4, and releasing the held results without marking them lost failed 4. In the
hold's retirement, skipping the held list failed 1 and skipping the lost
records failed 1. In the release of lost records, releasing another pipe's
record failed 2, never releasing this pipe's record failed 13, and draining an outstanding lost record with the drain's status
failed 1, all in test_xhci_iso. In test_xhci_fencestop, leaving the held
results linked at the new event ring failed 15, moving them without the loss
mark failed 10, and a loss verdict that retired the held results as trusted
failed 30.

## Task 4.15, step A3

These are x86 host fixture readings for record 0063, sections 14.2, 14.3,
14.4 and 14.7. The fixture installs a wide pipe with the preparatory block
sizing before submitting through RdcuXferSubmit. The adapter's ordinary
endpoint open and IsoMaxPackets are still in effect for contract 0.43.
The submit fixture uses the adapter's modelled host and the real packet
fill, transfer engine and ring publication. The staging fixtures model
the contract DMA allocator and client buffer mapping.

| Command or fixture | Host reading |
|---|---|
| `scripts/test-usb.ps1 -Suite test_xhci_isofill,test_xhci_isostage -Rebuild`, before A3 | Exit 1 with zero build warnings on MSVC 6.0 and Open Watcom 2. Packet fill failed two checks and the wide staging cases failed five on each compiler. |
| `scripts/test-usb.ps1 -Suite test_xhci_isomap,test_xhci_isofill,test_xhci_isostage,test_xhci_isostageopen,test_stage,test_xhci_stageopen,test_xhci_stageopen_qemu,test_xhci_stagecopy,test_xhci_dmakeep,test_xhci_iso,test_xhci_isopub,test_xhci_adapt,test_iso,test_td,test_xhci_fill,test_xhci_plan,test_xhci_claim,test_xhci_done,test_xhci_ringagain,test_xhci_gone,test_xhci_promote,test_xhci_wideopen,test_xadapt_bot,test_xadapt_dev,test_xhci_pages -Rebuild` | Exit 0, 25 suites per compiler, zero build warnings. The new fixtures passed 31, 14, 17 and 10 checks respectively on each compiler. The three additional run sizing checks passed on both compilers in a final `-Suite test_xhci_isofill -Rebuild` (exit 0, 17 checks). The existing engine and staging arithmetic suites passed 1,639, 67,800 and 2,117 checks for test_iso, test_td and test_stage. The adapter suite passed 2,403 checks per compiler. |
| `scripts/refresh-arrival-sha.ps1 -Root <scratch arrival tree>` and `scripts/refresh-arrival-sha.ps1 -Check` | Both exit 0. Five rows refreshed in two manifests. The check verified 288 rows in seven manifests, and both runs passed 33 self-test checks. |
| `python -B scripts/check-rules.py` | Exit 0. The check covered 225 files under src/ and printed the existing pending stdarg.h entry. |
| `scripts/check-lists.ps1` | Exit 0. The summaries and unique numbers agreed across the two roadmap files, with 102 ticked tasks. |
| `scripts/check-text.ps1` | Exit 1. The only reported file was the concurrent test_xhci_fencestop.c, with 343 LF line endings. |
| `scripts/check-text.ps1 -Root <A3 text tree>` | Exit 0. All 18 A3 files passed, with 16 self-test cases. |
| `scripts/test-usb.ps1 -Suite test_xhci_isofill,test_xhci_isomap,test_xhci_iso,test_xhci_isopub,test_xhci_adapt -Rebuild` | Exit 0, five suites on each compiler, zero build warnings. Packet fill and submit through publication passed 17 and 31 checks per compiler. |
| `git diff --check` | Exit 0. |

The direct fixture published unaligned 48 and 64 KiB packets from
discontiguous Pages in one request spanning over 32 pages. It published
DevAddr runs, held and released a reused record for a mixed empty and
64 KiB request, and published zero-byte TRBs for empty lists with sparse
and zero-length spans. The limit cases included independent MaxTransfer,
PageOffset plus Length, short page-list coverage, and a device range
whose last byte exceeded 32 bits. The fill fixture also checked window
splits, adjacent-page merges and the two-run and three-run worst offsets
at 4,097 and 4,098 bytes.

The staged fixture packed OUT bytes across holes and copied a short IN
packet followed by failed, empty and successful intervals. It checked
the original offsets, untouched holes and tail, and suppression for
cancellation, lost events and pinned DMA without a retirement event.
The open fixture measured eight 49,153-byte-payload shares rounded
together, the 20 MiB grant at 512 KiB, allocator refusal at the modelled
64 MiB live-plus-kept limit, and release and reuse of the rounded charge.

The code keeps XhciStageIsoShare for the existing callers and fixtures,
which also exercise its historical cap at hypothetical wide payloads.
The packed formula is in XhciStageIsoSharePacked. The ledger remains in
the host allocator. The adapter's direct walk uses the original Pages
or DevAddr because its SG list is itself the result of the capped map.
RDCU_DEVADDR is 32 bits, so the direct high-address checks cover addition
and the device range through its last byte. The preparatory sizing
function is used to provision fixture records. The live allocation
continues using the existing block size. A scoped submit adapter supplies
the A1 engine with those runs around the existing publication function.
Packed copy-back has a separate dispatch branch so the A2 copy-out
function retains its existing body.

Each of 20 altered copies was rebuilt in scratch with the affected
`scripts/test-usb.ps1 -Suite <fixture> -Rebuild` command. Every command
exited 1 on the fixture failure, with zero warnings and the same number
of failed checks on MSVC 6.0 and Open Watcom 2.

| Fixture | Altered rule and failed checks per compiler |
|---|---|
| test_xhci_isofill | Conservative worst-offset bound (1), require a source for empty packets (1), merge across 64 KiB (1), omit merging (1), drop logical extent (1), drop page-list extent (1), drop the device end-address check (1), retain the staged preflight span gate (1). |
| test_xhci_isomap | Retain hcdPlanChunk (4), use the capped SG dispatch for the wide request (5; 1 since the guard below), shorten an overflow run (1), relax MaxTransfer (4), drop PageOffset plus Length from SgMax (4). |
| test_xhci_isostage | Keep the old staged span in the share fill (6), use the old byte cap for packed sizing (3), advance by Actual (1), copy a failed packet (1). |
| test_xhci_isostageopen | Use an unrounded grant (1), omit the grant free (2), bypass the live-plus-kept ledger limit (3). |

The 20 altered copies were run again after the drain and reset change in
the A1 and A2 section, each on a scratch copy of the tree with the same
`scripts/test-usb.ps1 -Suite <fixture> -Rebuild` command. Nineteen exited 1
with zero warnings and the counts in the table on both MSVC 6.0 and Open
Watcom 2. The capped SG dispatch ended test_xhci_isomap with an access
violation on both compilers before its count was printed. The same altered
copy ended the same way on the unchanged A3 sources. test_xhci_isomap now
ends on its counted failure when a request misses the ring, without running
the completion pass on the record. With that guard the capped SG copy failed
1 check on each compiler instead of crashing, and three copies that also stop
at that point failed fewer: retaining hcdPlanChunk 1, relaxing MaxTransfer 2
and dropping PageOffset plus Length from SgMax 2, on both compilers.

No guest, hardware, Windows boot-ledger, GCC or full-gate reading was made.

## Task 4.15, step A4

These are x86 host readings for record 0063, sections 14.3 and 14.7.
Fixtures set the private XHCI_CORE.IsoWideRings latch. A5 can set the
same latch during activation. Ordinary 0.43 starts leave it clear and
use the legacy open, publication, event ring and reporting paths.

| Command or fixture | Host reading |
|---|---|
| `scripts/test-usb.ps1 -Suite test_xhci_isowrap -Rebuild` before wrap publication | Exit 1 on MSVC 6.0 and Open Watcom 2, with 16 failed checks out of 37 per compiler. |
| `scripts/test-usb.ps1 -Suite test_xhci_isobudget -Rebuild` before admission | Exit 1 on both compilers, with one failed check out of 20 per compiler. |
| `scripts/test-usb.ps1 -Suite test_xhci_isofill,test_xhci_isomap -Rebuild` around the RingWait fix | Before the fix, the submit fixture failed two checks per compiler. After the fix both suites exited 0, with 21 and 39 checks per compiler. |
| `scripts/test-usb.ps1 -Suite test_xhci_isobudget,test_xhci_isowrap,test_xhci_isoevent,test_xhci_isoerdp,test_xhci_isofill,test_xhci_isomap,test_xhci_isostage,test_xhci_isostageopen,test_xhci_cfgctl,test_x98_cfgdeq,test_x98_resetorder,test_xhci_ep0ctl,test_xhci_adapt,test_xhci_iso,test_xhci_isopub,test_xhci_fencestop,test_iso,test_td,test_pipe,test_stage,test_ring,test_xhci_devev,test_xhci_dmakeep -Rebuild` | Exit 0, 23 suites per compiler, zero build warnings. |
| `scripts/test-usb.ps1 -Suite test_xhci_isowrap -Rebuild` with the final padding-pressure and 129/9-slot cases | Exit 0, 134 checks on each compiler and zero build warnings. |
| `scripts/refresh-arrival-sha.ps1 -Root <scratch arrival tree>` | Exit 0. Eleven destination rows refreshed across two manifests. A second refresh updated the transfer I/O row after the RingWait fix, also exit 0. |
| `scripts/refresh-arrival-sha.ps1 -Check` | Exit 0. The check verified 288 rows in seven manifests. Each refresh and check passed 33 self-test checks. |
| `python -B scripts/check-rules.py` | Exit 0, 225 files checked and the existing pending stdarg.h entry printed. |
| `scripts/check-lists.ps1` | Exit 0, 102 ticked tasks and unique numbers across both roadmap files. |
| `scripts/check-text.ps1` | Exit 0, 932 files and 16 self-test cases. |
| `git --no-optional-locks diff --check` | Exit 0. |

The 23-suite run reported the same readings on MSVC 6.0 and Open Watcom 2.

| Suite | Checks per compiler |
|---|---:|
| test_xhci_isobudget | 162 |
| test_xhci_isowrap | 106 |
| test_xhci_isoevent | 42 |
| test_xhci_isoerdp | 39 |
| test_xhci_isofill | 21 |
| test_xhci_isomap | 39 |
| test_xhci_isostage | 17 |
| test_xhci_isostageopen | 10 |
| test_x98_cfgdeq | 33 |
| test_x98_resetorder | 50 |
| test_xhci_ep0ctl | 1,859 |
| test_xhci_adapt | 2,403 |
| test_xhci_fencestop | 314 |
| test_iso | 1,639 |
| test_td | 67,800 |
| test_pipe | 19,212 |
| test_stage | 2,117 |
| test_ring | 2,302 |
| test_xhci_devev | 571 |

test_xhci_cfgctl, test_xhci_iso, test_xhci_isopub and test_xhci_dmakeep
each exited 0 and report outcomes without a total check count.

At 256 entries the aggregate charge was 213 for three narrow pool
pipes and 263 for one 112-slot narrow page and two pools, against the
192-entry target. The two-pipe cases charged 142 and 192. Those narrow
charges and allocation choices also held with the larger event ring.
A full wide page with two narrow pools charged 661 against 960.
A second open interleaved during the first allocator call saw the
provisional reservation. The replacement case supplied a borrow
allowance and still refused the wide open. The success quirk charged
133 on its pool, and the ring-padding quirk included the larger backing
in its 64 KiB boundary check. The 256- and 257-slot grants straddled the
direct 512 KiB cutoff at a longer interval. The budget arithmetic
agreed with the design record.

The event tests read the 1,024-entry ERST and separate 16 KiB grant,
alignment past a crossing extent, invalid extent and allocation refusal
fallback, a retained allocation on pinned stop, and release on normal
unwind. The drain fixture read the old reservation at the final ERDP
write and the reduced count after a clean verdict. A loss verdict kept
the charge. The transfer ring open fixture read exact free arguments
and fallback or rollback when the backing crossed 64 KiB or a later
open step failed.

The publication fixture submitted the full 64 KiB packet count and one
above on 62-, 112- and 510-slot rings at a wrap. The direct counts were
2, 5 and 29 and the staged counts were 5, 5 and 5. It checked both
leading and interior padding, short and skipped packets, a stop and
an error into padding, cancel and restart across a cycle change, dry
settlement, and a single retirement. A group with room for its packet
but no room for its padding returned busy with its slots, Link, enqueue
index and cycle intact. The contract submit fixture checked that a
wide request stayed mapped in RingWait until reclamation and then
published in pipe order.

The exact 62- and 112-slot endpoint payload boundaries were checked at
open. The fill fixture counted 129 direct runs and nine packed runs
for a 512 KiB packet at arbitrary offsets. The ring fixture placed TDs
of those lengths across wrap. Submitting a payload above the legacy
four-burst builder limit through the complete endpoint path remains an
A5 reading. The existing pipe suite exercised the force policy in
isolation. The combined QEMU force and open path was outside this host
reading.

The altered copies each ran `scripts/test-usb.ps1 -Suite <fixture> -Rebuild`
with both compilers. All 22 rules below were caught on both compilers,
with exit 1 and zero build warnings. The table lists failures per
compiler. The wrap readings for the first six wrap alterations use
the 128-check version of that fixture. The padding-room alteration
uses the final fixture. An earlier alteration that moved the whole
drain verdict before ERDP caused an access violation in the publication
probe on both compilers. Moving only credit return before ERDP gave the
counted failure in the table.

| Fixture | Altered rule and failed checks per compiler |
|---|---|
| test_xhci_isobudget | Admit an unfit grant (9), bypass the aggregate ledger (15), lend the replacement's live credits (2), undercharge pool (61), undercharge success quirk (2), pass the stream DMA boundary (7), omit wide ring extent check (6), skip backing free after failure (1), ignore the staging share limit (2). |
| test_xhci_isofill | Keep the two-run stage cap (3). |
| test_xhci_isomap | Keep chunk exclusivity for wide groups (2). |
| test_xhci_isowrap | Omit padding (42), count padding as a packet (6), commit at the first packet (8), set Link CH (2), restart after padding (2), write a slot on busy (1), omit padding from the space check (5). |
| test_xhci_isoerdp | Return credits before writing ERDP (1). |
| test_xhci_isoevent | Keep the old segment (5), skip returned extent validation (2), free a retained event segment (2). |

No altered rule survived. These readings do not cover a guest, a real
controller's padding cadence, a Windows boot ledger or backing retry,
a DOS arena, GCC or the full gate.

## A5 activation

The first expanded endpoint fixture ran against 34112ccf with only its
fixture edits. MSVC 6.0 and Open Watcom each ran 19,214 checks and failed
six. The old page cap refused SS at 4,097 bytes, an implicit 8 KiB and
48 KiB with LEC clear or set. It also refused the SSP 48 KiB and
49,153-byte cases with their applicable capability settings.

The contract start fixtures passed a nine-entry version 4 table with
slot 8 absent. With separate eight-entry storage, version 3, or
contract 0.43 they read RDCU_E_PARAM and the supplied and required
values in the host log. The UHCI fixture counted no controller I/O or
start step during the refusals, and the xHCI fixture counted no core
initialization or DMA allocation. The xHCI start setting fixture
exercised ABSENT, INVALID, FOUND 0, FOUND 1 and FOUND 2.

The xHCI register model read ETE before Run/Stop with LEC, ETC and
opt-in, including a capability value with ETC_TSC. It read ETE clear
on the default, on ETC without LEC, on LEC without ETC and on the
unavailable HCCPARAMS2 value. It checked halt, resume through reset,
and resume through restore, with TSC_EN clear. The Configure Endpoint
fixture drove selection of a five-burst SSP endpoint with staging
enabled and disabled, capturing Max ESIT Payload, Mult and Average
TRB Length at context construction. A failed command sent no
SET_CONFIGURATION and returned provisional backing and credits. The
direct context builder fixture read Lo and Hi at 65,535, 65,536,
65,537 and 524,288 bytes, with Mult zero and Average TRB Length
3,072.

The adapter and real submit-to-ring fixture read 48, 64 and 512 KiB
through PipeIsoInfo, refused an over-count and published aligned
requests at the fixture's guaranteed counts. The 512 KiB submission
used a 257-slot ring, and the head carried TBC 31. Aligned narrow
requests reached the ring at 62 packets on a pool and 112 packets on
a page, and a 32-packet request reached the pool. The narrow allocation fixture
also opened a pool pipe with the optional page allocation unavailable
and confirmed capacity for that request. The ring allocation,
share ledger, event segment and fence fixtures also ran. The
configure, reporting and publication fixtures use separate model
backends. The publication fixture provisions its pipe record.

The setting is decoded at the xHCI adapter's common start entry beside
HcdCtlStartSettings. This gives the same indexed setting to the
standalone and host-part start paths. The shared start check is kept
in a private common header because the xHCI image links separately
from the common USB controller lifecycle. The arrived parser keeps its
call shape and takes controller mode bits where it previously took the
LEC word.

The Windows consumer pin move needs its own change. It must provide
table version 4 on every controller class and route wide staged IN
through an authoritative writable CPU view without a HAL DMA unmap,
flush or copy-back that overwrites successful ranges or touches gaps,
failed packets or the buffer tail. Its current pin and the Windows
and DOS runtime readings were outside this change. A real ETC
controller reading for task 4.15-R is pending. The 32-packet reading
here is a host fixture rather than a DOS or VxD guest run. The full
gate was left to the lane.

### Altered copies

The scratch runs used the same fixture with a single altered rule and
a 25-second timeout. On each compiler, 53 of the 56 copies failed
counted checks. The first raw-bound alteration retained the independent
24-bit check, and the first four-burst alteration retained the burst
check. The first Normal-TRB alteration matched the saturated TD Size
in its long TD. Those three copies passed. The subsequent raw-before-
round, bypass-burst-count and normal-extended-final copies made each
rule observable, including a Normal continuation with an unsaturated
TD Size. The lost-list fixture now ends on its counted assertion if
the link is still present, before entering the drain. The window
fixture reads the two runs of a contiguous DMA extent which crosses
64 KiB.

| Alteration | Fixture | MSVC 6.0 failed checks | Open Watcom failed checks |
|---|---|---:|---:|
| page-cap | test_pipe | 18 | 18 |
| raw-bound | test_pipe | 0 | 0 |
| active-zero | test_pipe | 1 | 1 |
| ignore-lec | test_pipe | 9 | 9 |
| keep-four | test_pipe | 6 | 6 |
| bypass-four | test_pipe | 0 | 0 |
| legacy-page | test_pipe | 1 | 1 |
| legacy-burst | test_pipe | 1 | 1 |
| etc-without-lec | test_caps | 1 | 1 |
| ete-without-etc | test_xhci_zero64 | 12 | 12 |
| ete-with-run | test_xhci_zero64 | 8 | 8 |
| ete-legacy-field | test_iso | 3 | 3 |
| ete-single-tail | test_iso | 2 | 2 |
| normal-extended | test_iso | 0 | 0 |
| report-clamp | test_xhci_adapt | 3 | 3 |
| latch-off | test_xhci_adapt | 1 | 1 |
| stale-count | test_uhci_ct | 3 | 3 |
| stale-version | test_uhci_ct | 3 | 3 |
| stale-contract | test_uhci_ct | 3 | 3 |
| no-lost-unlink | test_xhci_iso | 2 | 2 |
| no-fill-window | test_xhci_isofill | 2 | 2 |
| raw-before-round | test_pipe | 1 | 1 |
| bypass-burst-count | test_pipe | 2 | 2 |
| normal-extended-final | test_iso | 1 | 1 |
| lost-ete-halt | test_xhci_zero64 | 4 | 4 |
| truncated-esit-hi | test_ctx | 5 | 5 |
| invalid-ete-setting | test_xhci_adapt | 1 | 1 |
| no-pin-diagnostic | test_uhci_ct | 3 | 3 |
| omit-count-check | test_xhci_isomap | 5 | 5 |
| no-loss-admission | test_xhci_devev | 4 | 4 |
| exclusive-wide | test_xhci_isomap | 2 | 2 |
| unfit-grant | test_xhci_isobudget | 9 | 9 |
| no-ledger | test_xhci_isobudget | 15 | 15 |
| loan-replacement | test_xhci_isobudget | 2 | 2 |
| undercharge-pool | test_xhci_isobudget | 61 | 61 |
| undercharge-quirk | test_xhci_isobudget | 2 | 2 |
| wrong-ring-boundary | test_xhci_isobudget | 7 | 7 |
| omit-ring-extent | test_xhci_isobudget | 6 | 6 |
| leak-backing | test_xhci_isobudget | 1 | 1 |
| ignore-share-fit | test_xhci_isobudget | 2 | 2 |
| two-staged-runs | test_xhci_isofill | 3 | 3 |
| no-padding | test_xhci_isowrap | 46 | 46 |
| pad-as-packet | test_xhci_isowrap | 6 | 6 |
| commit-after-pad | test_xhci_isowrap | 8 | 8 |
| chained-link | test_xhci_isowrap | 2 | 2 |
| restart-after-pad | test_xhci_isowrap | 2 | 2 |
| mutate-busy | test_xhci_isowrap | 2 | 2 |
| event-old-segment | test_xhci_isoevent | 5 | 5 |
| event-bad-extent | test_xhci_isoevent | 2 | 2 |
| event-no-retention | test_xhci_isoevent | 2 | 2 |
| ignore-configure-failure | test_xhci_isobudget | 4 | 4 |
| lose-wide-average | test_xhci_isobudget | 3 | 3 |
| copy-after-loss | test_xhci_stagecopy | 3 | 3 |
| trust-tail | test_xhci_gonelatch | 3 | 3 |
| early-verdict | test_xhci_gonelatch | 9 | 9 |
| narrow-pool-31 | test_xhci_isobudget | 1 | 1 |


### Host runs

The targeted host runs passed 35 distinct suites under MSVC 6.0 and
35 under Open Watcom 2, with zero build warnings on these readings.
The compile-only contract check passed four MSVC legs and eight
Open Watcom legs. A cell marked Passed is a suite that does not print
its total check count.

| Suite | MSVC 6.0 checks | Open Watcom checks |
|---|---:|---:|
| test_caps | 2,620 | 2,620 |
| test_cmd | 1,379 | 1,379 |
| test_ctdev | 1,082 | 1,082 |
| test_ctlcommon | 1,503 | 1,503 |
| test_ctx | 373 | 373 |
| test_ehci_ct | 43,674 | 43,674 |
| test_fakehost | 2,664 | 2,664 |
| test_front | 131 | 131 |
| test_iso | 1,659 | 1,659 |
| test_ohci_ct | 42,520 | 42,520 |
| test_ohci_ctm | 229 | 229 |
| test_pipe | 19,248 | 19,248 |
| test_stage | 2,117 | 2,117 |
| test_td | 67,800 | 67,800 |
| test_uhci_ct | 76,124 | 76,124 |
| test_xadapt_bot | 539 | 539 |
| test_xadapt_dev | Passed | Passed |
| test_xadapt_pipes | 541 | 541 |
| test_xhci_adapt | 2,430 | 2,430 |
| test_xhci_cfgctl | Passed | Passed |
| test_xhci_devev | 571 | 571 |
| test_xhci_gonelatch | 104 | 104 |
| test_xhci_iso | Passed | Passed |
| test_xhci_isobudget | 186 | 186 |
| test_xhci_isoerdp | 39 | 39 |
| test_xhci_isoevent | 42 | 42 |
| test_xhci_isofill | 22 | 22 |
| test_xhci_isomap | 76 | 76 |
| test_xhci_isopub | Passed | Passed |
| test_xhci_isostage | 17 | 17 |
| test_xhci_isostageopen | 10 | 10 |
| test_xhci_isowrap | 134 | 134 |
| test_xhci_stagecopy | Passed | Passed |
| test_xhci_stageopen | Passed | Passed |
| test_xhci_zero64 | 441 | 441 |


The arrival refresh recorded 49 changed arrived regions. The arrival
check matched 288 rows across seven manifests with 33 self-test
checks. The rule, roadmap, text and diff checks passed.

The tests ran the endpoint fixture before activation. The settings,
context and lifecycle fixtures were expanded during integration. The
staged HAL route and guest timing still need consumer readings.

The late-free fixture in test_xhci_isobudget models HcdDmaClose clearing the
ledger before a published wide pipe is freed. It checks that the free
queues the late credits. test_xhci_isoerdp starts from that pending state
and drives the clean ERDP verdict. Before the guards, the latter fixture
failed two of 55 checks on each compiler, with both totals wrapping to
0xFFFFFFB9. With the guards, test_xhci_isobudget passed 200 checks and
test_xhci_isoerdp passed 55 on each compiler.

The following altered copies each ran with
`scripts/test-usb.ps1 -Suite <fixture> -Rebuild` on MSVC 6.0 and Open
Watcom 2. Each built with zero warnings and exited 1. The counts are
failed checks.

| Altered copy | Suite | MSVC 6.0 | Open Watcom 2 |
|---|---|---:|---:|
| Delete the lost-list unlink loop and its local declaration from HcdIoRetireLocked in xhci_xferio.c. | test_xhci_iso | 2 | 2 |
| Delete the 64 KiB window cut and its local from hcdIsoFillRuns in xhci_xferio.c. Keep the window check on merging adjacent runs. | test_xhci_isofill | 2 | 2 |
| Restore the unguarded total and wide pending-credit subtractions in XhciSlotIsoDrainVerdict in xhci_devev.c. | test_xhci_isoerdp | 2 | 2 |

The first copy failed the two lost-record unlink checks. The second
failed the nine-run contiguous DMA and 64 KiB window checks. The third
failed both checks that the ledgers stayed at zero after the ERDP verdict.

## Task 4.11, a pipe's reserved queue

`test_ohci_ct` passed 43,107 checks with each host compiler, with no
build warnings. The fake controller and host covered the 63-packet default,
the 328- and 168-packet grants at 320 ms on 1 ms and 2 ms pipes, the
512-packet clamp, and completion at packet indices beyond 255. A failed
DMA page allocation after some ITDs had been allocated left the periodic
schedule uncharged. The test checked descriptor returns at pipe close
and the host's allocation counters at controller teardown.

The xHCI request engine fixture passed 3,435 checks on each host compiler.
With external workspace it published and completed a single 512-packet
request and a 328-packet request with two TRBs per packet. It rejected
a request one packet above either grant. A repeat publication crossed
the Link, including one wrap pad for the split case, and reported a
short packet at index 256. Separate runs queued 20 groups of 16 and 24
groups totalling 512 packets, with no completions and with every queued
packet charged to ring occupancy.

The xHCI event budget fixture passed 216 checks on each host compiler.
It confirmed the default eight records, the 62-packet pool and the
112-slot narrow page on the contract path. The narrow page with a native
1,024-entry event ring had 254 usable slots, a 128-packet request bound,
one page of DMA and a 263-entry event charge. The two fixtures built
with zero warnings.

A scratch copy with the engine limit reduced to 327 failed on both host
compilers. Each run failed 76 checks, including publication at both
328 and 512 packets.

The complete xHCI and adapter host sweep, including the ISO and TD
engine suites, passed 78 suites with each host compiler in 19 minutes
and 8 seconds, with zero build warnings. The two focused fixtures
were also rebuilt and passed on both compilers after the last fixture
edit. The contract compile check passed all 20 jobs on the four
available toolchains. The NT 4.0 DDK leg was unavailable.


### xHCI stage 1b

On the build host, the configuration fixture opened a 320 ms full-speed
pipe with 328 packet slots, 24 records, 659 TRBs and 682 reserved events.
It accepted the pipe's packet limit in submit validation and refused
one over. A one-byte endpoint also opened at the 512-packet clamp.
The fixture injected failure in the record, ring, arena and controller
workspace allocations. Each failure returned the pool index and left
both the memory counters and event ledger at baseline. It also checked
the 256-entry event ring, the exact event-budget boundary on a 1,024-entry
ring, global staging refusal, and the default 62-packet pool. The
legacy page cases continued to exercise eight records and their existing
grants.

The real transfer engine on the modelled controller published 20 requests
of 16 packets and 24 mixed requests totalling 328 packets. Cancelling
a middle group returned its slots for immediate reuse. The fixture walked
the recovered free chain and checked that it contained exactly 328 distinct
slots. A full split request crossed the Link and returned the short
result at packet index 256. The adapter fixture also checked the start
latch, the DMA estimate, and acceptance and refusal at the contract submit.

MSVC 6.0 and Open Watcom 2 each passed the 284 configuration budget checks,
2,026 event and publication checks, and 2,471 adapter checks, with zero
build warnings. The compile-only contract check passed all 20 jobs on
MSVC 6.0, Open Watcom 2, the Windows 2000 DDK and WDK 7.1.

The full host sweep rebuilt and passed all 78 suites per compiler,
including the ISO and TD engine suites. The longest parallel batch
took 1 minute 32 seconds on MSVC 6.0 and 7 minutes 40 seconds on
Open Watcom 2. Both sweeps had zero build warnings. The xHCI contract
image's link check passed on Open Watcom 2, the Windows 2000 DDK and
WDK 7.1.

Remaining deep-pipe evidence covers the event ledger and ERDP with
late completions, reset and unplug, and retained DMA after a failed
stop. Packet DMA staging and host provisioning are later work.

### Task 4.11 queue and fence follow-up

The xHCI adapter fixture submitted 24 nonempty requests through
`RdcuXferSubmit` before delivering any completion. The live ring held
all 328 packets without an exclusive owner. Contract cancellation
returned every request and the adapter returned every slot. The
configuration and event fixture stopped a lone deep producer after the
Stop Endpoint command-completion pass had already emptied the event
ring. Its sleeping work thread ran deferred service only on a kick.
It exercised a middle cancellation, reuse of the returned chain,
abort, and replay after the normal controller initialization performed
HCRST. It also retired a split group across the Link through Transfer
Events and the production done pass.

Closing a published pipe after the final Disable Slot event asked for
another drain. The real deferred verdict released its credits and made
its DMA eligible for work to free. A second case restarted the
controller before deferred service could take the kick. Reinitializing
the event ring provided the proof used by the same work reaper. A
bounded pass with more events pending held the first submission on an
empty deep pipe until a clean ERDP publication let it reach the ring.

The xHCI allocation fixture granted 112 slots for the 40 ms request
at a four-microframe interval. Failure of that page allocation refused
the open and returned the pool reservation and credits. With the queue
setting at zero the same failure retained the 62-slot fallback.

OHCI's normal and indexed walks accepted handoffs longer than 4,096
links. In the normal walk the model chained 4,608 ITDs from nine
512-packet contract submissions into one WDH handoff. Every ownership
bit was returned and no pipe was left on the zombie list. The
post-start estimate then reported six periodic pages with the setting
on. Section 15.4's checks below record the corrected shared-page count.
A 512-packet contract submit filled its pipe and delivered each packet's result. A single
513-packet submit against that grant returned `RDCU_E_PARAM` before
allocating request memory or writing any ring or schedule state.

The narrow xHCI grant clarification changes only the contract text.
A split packet consumes two of the slots counted by the grant, including
with the queue setting at zero.

The following altered copies built on MSVC 6.0 with zero warnings.
Each suite exited 1. The last column counts failed checks.

| Alteration | Suite | Failed checks |
|---|---|---:|
| Restore the exclusive gate for nonempty deep groups | test_xhci_isomap | 2 |
| Remove the stop fence's deferred kick | test_xhci_fencestop | 7 |
| Remove the retiring pipe's deferred kick | test_xhci_fencestop | 4 |
| Omit the reinitialization proof for retiring pipes | test_xhci_fencestop | 2 |
| Refuse BUSY publication on an empty deep pipe | test_xhci_fencestop | 2 |
| Drop the comparison of actual and requested legacy grants | test_xhci_isobudget | 1 |
| Restore a 4,096-link limit to the normal OHCI walk | test_ohci_ct | 513 |
| Omit the enabled OHCI DMA estimate | test_ohci_ct | 2 |
| Skip the adapter's release of deep packet slots | test_xhci_isomap | 2 |
| Restore the OHCI controller-wide packet check | test_ohci_ct | 3 |
| Allow one packet above the grant in contract validation | test_ohci_ct | 1 |

The 85-suite sweep passed on MSVC 6.0 and Open Watcom 2, with zero
build warnings. It covered the xHCI, xHCI adapter and OHCI suite
families, the UHCI and EHCI controller tables, the shared device and
controller tests, the front, and the ISO and TD engine suites. The
configuration-dequeue and reset-order fixtures also passed on both
compilers. The focused checks included 47,743 in `test_ohci_ct`, 313
in `test_xhci_isobudget`, 130 in `test_xhci_isomap`, 1,199 in
`test_xhci_fencestop` and 78 in `test_xhci_isoerdp`.

The compile-only contract check passed 20 jobs on MSVC 6.0, Open
Watcom 2, the Windows 2000 DDK and WDK 7.1. The NT 4.0 DDK leg was
unavailable. The 24 WDM checks compiled the configuration, device-event,
adapter, transfer I/O, transfer engine and staging sources for x86
and amd64 in release and QEMU forms with warnings treated as errors.
Suite coverage, the arrival manifest check and the Git whitespace
check passed.

## The tail, idle-ring, replay and storage checks in section 15.3

| Case | Host reading |
|---|---|
| Deep split tail | A four-byte page-listed IN packet gets a short on its first TRB. An empty event-ring drain leaves the indexed record and packet chain owned. Its later IOC returns one completion with the short length. |
| Trailing cancel | A one-byte pipe publishes groups of 1 and 327 packets. The cancel service stops the pipe, fences the events and replaces the trailing group with No Ops. The front group's IOC leaves one slot free. The endpoint's underrun then lets a single 328-packet request publish. |
| Closing a legacy or wide producer | The model drains Disable Slot before close. Close requests another deferred pass, which releases the charge from the shared ledger and the wide ledger where applicable. |
| Replay | Controller initialization and configuration replay keep a legacy ring page. The transfer start publishes all 112 one-byte packets or 56 split packets in 112 TRBs. The split case uses a page list larger than the fixed scatter/gather array. The adapter separately submits the 56-packet grant through RdcuXferSubmit and publishes 60 TRBs for contiguous DMA and 112 for the noncontiguous page list. |
| Minimum after fallback | The open fixture gives a 112-slot legacy page a 56-packet split grant. A page allocation failure unwinds when the resulting 31-packet pool grant falls below the requested minimum. The setting-zero fixture keeps its original count. |
| Default OHCI allocation | The real 64-ITD open is measured against the fixed-array allocation size. The large done-list case returns all 4,608 ITDs from nine pipes. The six-page estimate in this reading was corrected by the shared-page check below. |
| Production work entry | The close and HCRST fixtures exercise the real fence and free the backed allocations in the reaper. In the adapter fixture a work wake goes through RdcuCtlWork and must dispatch the reaper in work context. |

The earlier contract-submit checks still cover 24 nonempty xHCI groups
on the ring at once, the deferred retry on an empty deep pipe, and
OHCI's acceptance of 512 packets and rejection of 513 on a 512-grant
pipe. The threaded-style fake only runs the deferred pass in the
stop/abort sleep when the production fence schedules it.

The altered copies below built on MSVC 6.0 with zero warnings and each
suite exited 1.

| Alteration | Suite | Failed checks |
|---|---|---:|
| Settle a deep split group at an empty drain | test_xhci_fencestop | 1 |
| Leave idle cancelled No Ops unreclaimed | test_xhci_fencestop | 3 |
| Skip the legacy and wide close kick | test_xhci_fencestop | 4 |
| Replace the replayed legacy page with its pool ring | test_xhci_fencestop | 2 |
| Use the nominal narrow packet count for opt-in admission | test_xhci_isobudget | 8 |
| Allocate two-byte packet indices for the default OHCI ring | test_ohci_ct | 2 |
| Omit the reaper call from the adapter work entry | test_xhci_adapt | 1 |
| Use the old map path for opt-in direct legacy requests | test_xhci_fencestop | 6 |
| Restore fixed-map span planning in the adapter for opt-in direct narrow requests | test_xhci_isomap | 2 |

The 85-suite sweep passed on MSVC 6.0 and Open Watcom 2 with zero build
warnings. It covered every registered test_xhci_*, test_xadapt_* and
test_ohci_* suite, test_uhci_ct, test_ehci_ct, test_ctdev, test_ctlcommon,
test_front, test_iso and test_td. Both compilers passed 1,635 checks in
test_xhci_fencestop, 136 in test_xhci_isomap, 78 in test_xhci_isoerdp,
319 in test_xhci_isobudget and 47,745 in test_ohci_ct.

The contract compile check passed 20 jobs across MSVC 6.0, Open Watcom 2,
WDK 7.1 and the Windows 2000 DDK. The NT 4.0 DDK leg was unavailable.
All 24 shared-source WDM compiles passed with warnings treated as errors.
They covered the six xHCI configuration, event, adapter, transfer I/O,
transfer engine and staging files on x86 and amd64 in release and QEMU
forms. The suite coverage check counted 118 covered units with zero
exemptions. The arrival check verified 288 rows in seven manifests.
The changed-file ASCII and CRLF check and Git whitespace check passed.


## Setting-zero compatibility and allocator accounting (section 15.4)

| Case | Host reading |
|---|---|
| Trailing cancellation | The opted-in 62-position legacy ring carries one single-TRB packet followed by 30 split packets. After cancellation the front IOC leaves two slots free. The fake controller fetches all 60 cancelled positions as silent No Ops with the expected cycle and then reports the underrun. All 31 split packets publish on the recovered ring. The deep variant also fetches its cancelled suffix. |
| Replay | At zero the production replay restores the 62-position endpoint-kind pool ring. A mapped 63-packet submission builds 63 TRBs and is refused at publication. Opted-in 112-position private pages still publish their full single-TRB and split grants after replay. |
| OHCI done walk | The production deferred entry returns a 4,608-ITD chain from nine pipes, including a closed pipe whose ITDs are still on the zombie list. The setting-zero ordinary walk acknowledges WDH after 4,096 out of 4,097 descriptors. The indexed walk leaves WDH pending at the same bound. |
| Close credit timing | With the final command already drained, setting-zero narrow and wide closes leave credits charged and request no follow-up pass. At 320 ms each requests the pass and the pass returns the charge. |
| Layout | The layout probes compiled the baseline and current headers on MSVC 6.0 x86 and WDK 7.1 amd64. USB_PIPE grew by 4 and 8 bytes and XHCI_CORE grew by 28 and 40 bytes respectively. The private OHCI controller stayed at 3,328 and 4,480 bytes respectively. The host fixture also checks the default private 64-ITD pipe allocation. |
| DMA estimate | RdcuCtlDmaNeed reports five pages for the maximum periodic allocation. The fake host starts that allocation with no free 32-byte blocks and measures five new pages for the ED and 513 ITDs. |
| Work entry | At 320 ms the production adapter work entry retains backing before the fence, then frees backing, workspace and credits after the close's deferred drain or the HCRST event-ring initialization. The separate adapter dispatch fixture also uses 320 ms. |

The contract submit cases still cover 24 nonempty deep groups publishing
together and OHCI accepting 512 packets and refusing 513 on a 512-grant
pipe. The stop fixture sleeps until its requested deferred pass is
serviced. The empty deep-pipe fixture retries an occupied drain on the
clean ERDP pass.

Each of the following altered copies built on MSVC 6.0 with zero warnings
and failed its host fixture.

| Alteration | Failed checks |
|---|---:|
| Limit dry reclaim to deep xHCI pipes | 4 |
| Replay private xHCI pages at setting zero | 2 |
| Apply the ownership bound at setting zero | 2 |
| Omit live OHCI ITD rings from the ownership bound | 4,097 |
| Omit zombie OHCI ITD rings from the ownership bound | 505 |
| Kick the close drain at setting zero | 4 |
| Charge the OHCI ED a separate DMA page | 3 |
| Remove the xHCI cancellation No Op rewrite | 10 |
| Run the adapter reaper only at 1 ms | 2 |


All 85 selected host suites passed on MSVC 6.0 and Open Watcom 2 with
zero build warnings, including the final rebuild of the changed fence
and OHCI fixtures. On each compiler test_xhci_fencestop passed 2,381
checks and test_ohci_ct passed 47,815. The 20 available contract compile
jobs passed across MSVC 6.0, Open Watcom 2, WDK 7.1 and the Windows 2000
DDK. The NT 4.0 DDK leg was unavailable. The 24 shared-source WDM
compiles passed with warnings treated as errors, spanning six xHCI
sources, x86 and amd64, and release and QEMU variants. The suite coverage
check passed for 118 units, the arrival check passed for 288 rows in
seven manifests, and the ASCII, source CRLF and Git whitespace checks
passed. These were build-host runs.

## Opt-in xHCI event capacity and packet lookup

The contract start fixture models xHCI 0.96 and 1.0 capability reads
and calls the adapter's production event segment service. On 0.96
setting zero chose the 256-entry segment. At 320 ms the 0.96 start
chose a zeroed 2,048-entry segment in one 64 KiB window. Failing the
segment allocation on either controller version left the common
segment usable and logged the fallback. The post-start DMA query
included all eight event pages and the boundary allowance.

The Configure Endpoint fixture used the corresponding event counts
and opened playback and capture at 328 packets each on a 0.96 model.
Both private rings remained on replay. The two deep pipes and a
legacy pool pipe charged 1,435 credits and used one pool entry.
With the common segment, the playback endpoint opened with a
62-packet legacy grant. The ISOCH_SUCCESS quirk still refused the
deep request. Configuration teardown returned the exact pool entry,
DMA and credits it acquired.

A separate configuration beside the two deep reservations fitted a
519-credit wide legacy page and reached 1,883 credits. Adding a
second such page refused the configuration and restored the prior
1,364 credits. The deferred drain fixture processed 1,364 events from
the 2,048-entry segment before publishing its clean ERDP verdict.

The contract submitted 24 nonempty groups to a single pipe without
waiting for a completion. It also submitted one 512-packet request
and refused 513 packets on that pipe before queueing. The 512-packet
publication bounded its slot-link reads by eight times the packet
count. Releasing a chain dropped its cursor, and a paused submission
checked the cursor at the new head before its first lookup.

Separate altered copies failed these host checks after restoring the
version gate, removing the allocation fallback, reducing the
opt-in segment to 1,024 entries, restarting every packet lookup at
the head, skipping the new-chain cursor initialization for a
one-packet request, and allocating an unused pool ring for a deep pipe.


MSVC 6.0 and Open Watcom 2 each passed all 85 selected host suites
with zero build warnings. The selection covered every registered
test_xhci_*, test_xadapt_* and test_ohci_* suite, plus test_uhci_ct,
test_ehci_ct, test_ctdev, test_ctlcommon, test_front, test_iso and
test_td. The existing fence and OHCI tests again covered the sleeping
stop-fence path, retirement after deferred drain or HCRST, publication
retry on an empty ring, minimum-grant rollback, the 4,608-ITD handoff
and the five-page OHCI DMA estimate.

The contract compile check passed 18 compilations across MSVC 6.0,
Open Watcom 2 and WDK 7.1. The WDM shared-source compile check passed
all 24 x86 and amd64 Release and QEMU combinations. Suite coverage
reported 118 units with no exemptions. The arrival check matched
288 manifest rows, and git diff --check passed. The existing DOS
inventory contains all four changed core C units.


## Opt-in event ring, DMA release and pool reservations

| Finding | Build-host reading |
|---|---|
| Zero device address | The 0.96 contract start received non-null DMA backing at address zero. It returned the original 32 KiB allocation during start, logged the fallback and started with the common 256-entry segment. The fake host checked the free's pointer and size. |
| DMA lifetime | On the same controller, the 320 ms start added 15 Base, 15 PerIntPipe and 16 Margin pages. After stop and release, the query returned the pre-start values with Exact clear. |
| ERST programming | The contract start fixture used the production programming step. Its ERST and ERDP named the selected 2,048-entry segment on 0.96. A non-null allocation crossing 64 KiB was freed and the table and dequeue named the common 256-entry segment. The setting-zero 0.96 start also used the common segment. |
| Narrow page | Configure Endpoint opened a narrow legacy page with 386 wide credits included in the 1,750 outstanding. It granted 154 ring positions for 77 split packets and reached 1,913 reserved events. Teardown returned the new 163 credits and preserved the prior reservations. |
| Restore stale walk | The production resume consumed 1,024 stale events and then a Host Controller Event with Event Ring Full. It reported the fatal restore verdict and reinitialized the controller. |
| Alternate switch | With all 16 device pool entries held, the switch reserved exactly one replacement entry. The detached and retained poolless deep rings contributed zero. The two-entry replacement was refused and rolled back, and the one-entry replacement succeeded. |


The altered copies below were built and run separately with MSVC 6.0
and Open Watcom 2. Each exited 1 with zero build warnings and the same
failed-check count on both compilers.

| Alteration | Suite | Failed checks per compiler |
|---|---|---:|
| Accept device address zero for the opt-in segment | test_xhci_isoevent | 7 |
| Keep opt-in additions after the started lifetime | test_xhci_isoevent | 5 |
| Program the ERST size from the common layout | test_xhci_isoevent | 1 |
| Accept a segment crossing 64 KiB | test_xhci_isoevent | 9 |
| Clamp the narrow page to the common event count | test_xhci_isobudget | 2 |
| Subtract the wide reservation from the narrow page's counted credits | test_xhci_isobudget | 2 |
| Restore the 1,024-entry stale-walk bound | test_xhci_isoerdp | 4 |
| Count detached poolless pipes as pool replacements | test_xhci_isobudget | 2 |
| Count retained poolless pipes as pool replacements | test_xhci_isobudget | 2 |


MSVC 6.0 and Open Watcom 2 each passed all 85 selected suites with
zero build warnings. The selection covered every registered
test_xhci_*, test_xadapt_* and test_ohci_* suite plus test_uhci_ct,
test_ehci_ct, test_ctdev, test_ctlcommon, test_front, test_iso and
test_td. On each compiler test_xhci_isoevent passed 116 checks,
test_xhci_isobudget passed 357, test_xhci_isoerdp passed 136,
test_xhci_fencestop passed 2,381 and test_ohci_ct passed 47,815.

The contract check passed the 20 available compiles across MSVC 6.0,
Open Watcom 2, WDK 7.1 and the Windows 2000 DDK. The NT 4.0 DDK was
unavailable. All 24 shared-source WDM compiles passed with warnings
treated as errors across x86 and amd64, Release and QEMU. Suite coverage
passed for 118 units with zero exemptions. The arrival check matched
288 rows across seven manifests. ASCII, CRLF and Git whitespace checks
passed. The changed core units are already in the DOS source inventory.

### Resume keep across HCRST with a mixed device

The host fixture in `test_xhci_ep0ctl` drove the production invalidation
walk with a started root device, a pool-backed bulk pipe and a private
deep isochronous pipe. It observed the same presentation and a new slot
and resume epoch. At the modeled replay boundary exactly one ring
belonged to the new slot, and the temporary reference was clear. The
same fixture checked that setting zero and legacy isochronous grants
still refuse resume keep, and that the link recovery check still sees
the deep pipe as isochronous.

`test_xhci_fencestop` drove production controller reinitialization,
pool ownership and endpoint replay for the mixed pair. HCRST cleared
the old ownership. The sole pool entry moved through the temporary
owner to the slot and both endpoints reopened. The deep endpoint
retained its original private addresses, segment capacity, packet and
transfer grant, and event credits.

In a scratch copy with only the sentinel guard removed from
`hcdRkeepClaim`, `test_xhci_ep0ctl` exited 1 on both compilers, with two
failed checks and zero build warnings. The failed checks covered
presentation survival and final ownership. The production version
passed 1,900 checks and `test_xhci_fencestop` passed 2,397 checks.

MSVC 6.0 and Open Watcom 2 each passed all 89 requested suites with
zero build warnings. The selection was every registered `test_xhci_*`,
`test_xadapt_*` and `test_x98_*` suite plus `test_ohci_ct`,
`test_ctdev`, `test_ctlcommon` and `test_front`.

The WDM shared-source checks passed 28 compiles across x86 and amd64,
Release and QEMU, with warnings treated as errors. Suite coverage
covered 118 units with zero exemptions and the arrival check matched
288 rows across seven manifests. ASCII, CRLF and Git whitespace checks
passed. The DOS inventory already lists `src/xhci/xhci_enumctl.c`, the
only changed build unit under `src/`. Verification was host-only.

## xHCI queue-grant clamp (record 0063, section 15.1.1)

On 0.2.1.0 (227085d9), a host fixture called hcdCfgPipeNew for a
125 us endpoint with a 2-byte payload, 320 ms requested and 2,048
event entries. Both MSVC 6.0 and Open Watcom 2 reported a failed check
because the open returned no pipe. The clamp replaces that refusal.

These are host readings on the fake controller, without a guest run.

**Paired replay.** test_xhci_isobudget runs one seeded sequence of opens,
closes, configuration selects, alternate switches and clean drains at
setting zero with 1,024 event entries, then again with 320 ms requested
and 2,048 entries, and again with 4,096. It uses 48 seeds of 410 steps
each, with 15, 8, 2 or no bulk rings already held on the same device. The
endpoints are narrow, wide, zero-bandwidth and long-interval ones,
private-ring candidates and wide ones that need a page to open. After
every step an opt-in run must have the same admission, setting-zero
ledger, wide and fenced counts and pool counts as the first, no pipe with
fewer packets, and S9 <= S0 + (U9 - U0). It may pass its own usable
credits only where setting zero has passed its own. The seeds must
reach the per-device pool cap, a granted and a refused mandatory page,
an overcommitted setting-zero ledger and a private ring, or the test
fails. The replay models a drain by the return a proven stop
makes. test_xhci_fencestop takes a private ring's two-part charge through the
deferred service's own drain.

**Alternate replay.** The first replay's alternate has one long-interval
endpoint, which never asks for a page, so nothing there depends on the
charges a switch lends. A second replay of 40 seeds and 240 steps switches
among three alternates of one to three narrow and wide endpoints at 125 us
to 1 ms, which do ask for pages. Commands fail, SET_INTERFACE stalls,
the switch rolls back, and private rings lose their memory. It
runs on xHCI 1.0 and 0.96 with both opt-in segments. Each step keeps the
rules above, the same alternate, and both counters equal to the charges of
the open, held and fenced pipes.

**Fixed sequences.** With 4,096 entries both 320 ms full-speed pipes get
328 packets, five such pipes fit and leave 17 optional credits, and three
high-speed ones leave 197. A headset's two directions and its feedback
endpoint are followed by a camera's 500 us and 1 ms endpoints, and every
pipe reports 62 packets or more on either segment. Fifteen bulk rings
and one private ring fill a device's
pool cap, and the next narrow endpoint is refused at both settings with
923 credits out at setting zero and 1,947 at 320 ms with 2,048 entries.
A switch at that cap replaces a private ring by another. Twelve narrow pipes
leave 108 setting-zero credits, and a wide endpoint of 33 runs is
refused at both settings and on the degraded 1,024-entry segment.
Fourteen narrow opens after two private rings give 2,018 credits where
setting zero has 994. A private ring whose endpoint is still enabled is held
with its credits while its pool entry goes back. A published pool-ring
pipe closed while its endpoint runs keeps its charge at both settings.

**Segments and restarts.** test_xhci_isoevent starts the controller through
the contract. The 64 KiB block refused, given at address zero or across a
64 KiB line leads to the 2,048-entry segment with the setting kept. The
smaller block lost in the same ways leads to a setting-zero start on 1,024
or 256 entries. The 64 KiB
block is requested with 64 KiB alignment and the smaller ones with page
alignment, all within a 64 KiB boundary. Each allocation is freed at its own size, ERST and ERDP name
the segment taken, and a later reinitialization gets the same one. With credits
seeded in all six counters, a proven and an unproven stop each release and
restart with every counter at zero, at setting zero and at 320 ms. In
test_xhci_fencestop a fallback start returns a fenced charge at the controller
reset and replays an open wide pipe on its page.

**Unwinding.** Each allocation of a private ring fails in turn. The pipe
that opens instead has only the setting-zero charge, and close returns every ring,
pool entry, credit and memory block. Closed pipes keep both parts
of their charge until the clean drain, and a return after a stop has cleared
the counters leaves them at zero. The boundary table's rows check the
grant, ring size, charge, and submit at the grant and at one more.

**Altered copies.** Thirty-three copies with one change each ran on MSVC 6.0
against seven suites, and every one fails. Among them are a switch that
does not lend a private ring's charge, a private ring or its legacy retry
that ignores the charge lent, one that ignores the reserved pool entry, a
release that keeps the optional credits or keeps all credits after an
unproven stop, a reset in a fallback start that keeps the fenced charge, a
fallback replay onto the pool ring, a 64 KiB block asked for on a page, a close that takes every proof as
given, and a legacy grant of half the packets.

**Results.** On MSVC 6.0 and Open Watcom 2 test_xhci_isobudget passed
2,615,257 checks and test_xhci_isoevent 367. All 164 registered host suites passed with
zero build warnings on each compiler. The 44 WDM compiles passed on
MSVC 6.0 x86 and WDK 7.1 amd64, Release and QEMU, with warnings treated as
errors. No guest was run.

## EHCI reserved queues (record 0063, section 16)

The contract fixture opened high-speed pipes at setting zero and at
nonzero settings through the 2,048-packet cap. It changed the input
settings after start and observed the latched values on new opens. At
98 ms it read 792 packets at interval 1 and 400 at interval 2. At 150
and 160 ms it read 1,208 and 1,288 at interval 1. At 320 ms the
interval-1 grant was 2,048, the interval-8 grant was 328, and the
interval-16 and interval-32 grants were 168 and 128. At 321 ms the
interval-16 grant was 169, rounded up. The largest
32-bit setting also reached the cap. Feedback IN retained 128 packets
and reported the deep flag. A full-speed pipe on an opted-in
controller used 128 siTDs and kept its start and complete masks. Both
that pipe and a setting-zero high-speed pipe accepted a 65,536-byte
request and refused 65,537 bytes.

The interval-1 test submitted 49- and 80-packet requests at 3,072
bytes per packet. It covered 784 services in 98 ms, then took 792
packets in 109 iTDs. The next request was accepted because descriptors
were still free. A single 793-packet request returned PARAM. Another fixture filled all 400 interval-2 descriptors
with single-packet requests, crossed the frame-list wrap, drained,
and reused its wrapped ring. A request placed on a slot that still held a
prior lap's descriptor was linked before it, as at setting zero. Closing one pipe preserved another
pipe's existing link in the same frame slot.

The 150 ms fixture submitted sixteen 64-packet requests, or 1,024
packets across that pipe's queue. Each request carried
196,608 bytes and the set represented 3 MiB of caller DMA and 128 ms
of service. The fixture observed 128 packed iTDs, an unaligned frame
using seven pages, and PARAM for an eighth page, a 3,073-byte packet,
an extent crossing 4 GiB, and a request above 256 KiB.
The fixture checked kept suspend, resumed submission, cancel and
replay, callback counts, and full release. A middle cancel-one was
refused. These host tests model the schedule and do not transfer
camera data.

The fixture injected the ordinary allocation failure, a failure of each of
the 25 pages of the 792-descriptor grant and of each of the 50 pages of the
reserve (section 16.5), and a failure of each block of the setting-zero ring.
An open with a failed opt-in allocation returned every page to the host,
retried at the setting-zero grant and published the fallback without the
deep flag. A bandwidth refusal and a close returned every page of the ring,
the refusal without changing the existing load. When the controller's memory
became kept inside a close's wait, the ring's pages were not given back. With
the memory already kept, an open refused part way, at the reserve or for
bandwidth returned all its pages. The DMA need test kept Base 4, PerDevice 34,
PerBulkPipe 3, Margin 960, and 64 KiB alignment and boundary. The
setting-zero PerIntPipe stayed at two pages and the enabled estimate
rose to at most 64 pages. Kept sleep retained the estimate and
release restored the baseline. Compile-time comparisons against the
previous controller state and ring layouts matched the controller-state
allocation and the 128-entry ring allocation on MSVC 6.0, Open Watcom
2, and WDK 7.1 x86 and amd64.

A paired run opens two pipes and gives them one random sequence of 600
packed and single-packet submits, ASAP or at a named frame, and polls at
setting zero, then again at 1, 98 and 320 ms, at intervals 1, 2, 4 and 16 microframes and with feedback
usage, for 16 seeds. The deep pipes accepted every request that setting zero
had accepted. Setting zero had more than 792 packets queued in that run, so
a packet total capped at the grant would have failed it.

A deferred poll run inside a cancel's unlocked wait credited no cancelled
OUT packet, on a deep pipe and on a split pipe of an opted-in controller.
Neither did one inside a close's wait. A submit made during the cancel was
held and given after it. A deep queue ended its
request once through a resume that lost the state and through a suspend
whose halt was not seen. The same split pipe gave the same limits at
setting zero and at 320 ms.

A deep ring takes its pages from the host other pipes use. A sweep gave the
host 0 to 130 free pages before the first open, then opened a camera pipe,
two bulk pipes, an interrupt pipe, sound OUT, feedback IN and a third bulk
pipe, at setting zero and at 320 ms, with the camera kept open and with it
closed again before the others. At each of the 131 counts in both orders,
320 ms opened every pipe setting zero opened. The 2,048-packet ring was first
granted at 114 free pages, its 64 and the reserve of 50. The sweep takes
single pages only and does not include a second device or a client's own
buffers. Drawn from the core's allocator without the reserve, the same ring
failed the sweep.

A cancel and a close of a ring with all 400 interval-2 descriptors linked left
no descriptor linked or active and no frame slot occupied. While they were
linked, each descriptor's DMA address was its own place in its page, and the
frame list or the link before it named that address. A deep pipe placed
past the 2^29-frame lap of the microframe count kept each descriptor's frame
on the axis. A packet starting in the seventh page and ending in the eighth
was refused.

Thirteen altered copies of `hcehci.c` each failed `test_ehci_ct` on MSVC 6.0: the
reserve ignored, a reserve of 40, the ring drawn from the allocator, the
kept-memory rule ignored, the ring's later pages not given back, an unlink
that stops at 128, the end-of-packet page check widened, the grant rounded
down, the frame taken from the microframe count, the poll reading a
request marked off the hardware, one address for a whole page of descriptors,
the frame entry one descriptor off, and the kept-memory rule applied to a
refused open.

MSVC 6.0 and Open Watcom 2 each passed 81,707 checks in
`test_ehci_ct` with zero build warnings, and each passed the 149 host suites
for xHCI, OHCI, UHCI, EHCI and the shared contract fixtures. The contract compile check
passed 20 legs using MSVC 6.0, Open Watcom 2, WDK 7.1 and the Windows
2000 DDK. The WDK 7.1 shared-source WDM check compiled six units
(`rdcudev.c`, `usbiso.c`, `usbxfer.c`, `rdcuctl.c`, `hcehci.c`,
and `xhci_adapt.c`) for x86 and amd64, Release and QEMU, with
warnings treated as errors. Suite coverage passed for 118 units with
zero exemptions. Its 19 self-tests and the arrival check for 288 rows
in seven manifests passed.

No guest jobs ran. The 3 MiB camera plan is a host-test admission
reading, and the DOS pool fit at simultaneous camera and sound load
remains unmeasured. The DOS camera planner and the hosts' pins are
unchanged.

## xHCI pipes of 1,024 packets

These are x86 host readings for record 0063, section 15.7.

| Fixture | What was read |
|---|---|
| Setting zero, opens | `test_xhci_isobudget` opens and closes pairs of pipes at five intervals and eight payloads on 1.0 and 0.96 event rings, with staging on and off, with and without wide rings, and with credits already taken. The size and order of every allocation, the DMA limits, each pipe's grant, ring, records and charges, and the sizes of `XHCI_CORE`, `HCD_PIPE` and `HCD_XFER` give one trace value. The same fixture built in the tree before the change gave the same value, which the test now holds. |
| Setting zero, transfers | `test_xhci_fencestop` runs 384 requests at two intervals, in both directions, with whole and page-crossing packets, over many laps of the pool ring, from the fill through the events to the callback. The bytes of the whole ring with its cycle bits, the transfer's place, the request blocks and the client's results give one value, again the one of the tree before the change. |
| Target and grant | Exact targets, grants, rings and credits at 62, 63, 64, 126 and 127 ms and at the largest setting, for 125 us and 250 us. Only 125 us passes 512. |
| Memory | 36,864 DMA bytes for 1,024 packets, 40,960 with the ring-pad quirk's page, one arena of 24 bytes a packet, 32 records, no workspace. 328 packets take 12,288 and 16,384. |
| Retry | A pipe with 32 records retries once. With no run of nine pages the pipe gets 510 packets in four pages, with none of four either the setting-zero page. The retry keeps both old limits, also at one TRB a packet, and is noted once with the packets and pages given up, the quirk's page included, and credits and the pool entry are held once. |
| Several pipes | The first 125 us pipe takes 1,961 of the 3,072 optional credits and leaves 1,111. With fewer credits left, the pipe keeps 32 records while its grant passes 512 packets or its ring 1,024 TRBs (512 packets of two TRBs still do, 512 of one do not), and below that it is the smaller target's with 24. |
| Records | 32 requests are on the ring of a 32-record pipe at once and one cancel takes them all. Through the contract, a camera's 29 requests of 32 packets of 2,048 bytes are all on the ring, 116 ms, three more fill the grant, and the next one waits. |
| Direct writer | For a 15-slot ring, every enqueue position, both cycles, 1 to 15 packets and three packet shapes, the ring, the record and the answers equal those of the copying path. A walk by cycle bits runs the group and stops at its end. |
| Full-speed sound | 20 requests of sixteen 1 ms packets stay queued on the 659-TRB ring over several laps, in both directions, whole and split: in the engine against the copying path, and through the fill, the events and the callback with each packet's bytes and status. |
| Given up | A group abandoned after any number of TRBs at any position leaves the producer and the Link as they were, and a shorter group after it is all a controller would run. A slot changed under the build refuses the request the same way, before and after the Link, and shorter requests then follow on the same ring. |
| Full grant | 1,024 packets of two TRBs fit at all 2,050 enqueue positions, are answered packet by packet, and are cancelled over the wrap beside a request that stays. With Contiguous Frame ID every TD names its frame up to a start 768 frames ahead; without it the first TD does, also at 769. |
| Contract | One request of 1,024 packets and 2 MiB is accepted, one byte more is refused, and sixteen requests of 64 packets of 3,072 bytes fill the grant while a further one waits. |

`tests/test-xhci-isoqueue-mutations.py` holds 33 altered copies: of the
target, the ring, the records, the credits, the memory, the retry and its note,
the need query, the ring writer and its abandoned group, the padding, the
packet slots, the cancel, and setting zero. MSVC 6.0 and Open Watcom 2 each
built every copy without a warning, and each copy failed its named check. The
full run of `scripts/test-usb.ps1` passed 174 suites with each compiler.
The page after a ring under the ring-pad quirk was not read on such a
controller.

### Guest readings of the 1,024-packet pipe

Emulator readings, one run each; nothing was read on a real controller.
Sound at 125 us: rdc-usb-dos at `a0cd9f82`, which asks for 320 ms, with the
pool model and the core pin of the 1,024-packet queue put in for the reading
only; QEMU's `qemu-xhci` with the high-speed model `usb-uac` (48 kHz, one
packet a microframe).

| Core | MS-DOS 6.22 | FreeDOS 1.4 |
|---|---|---|
| `1703a411`, 512 packets at most | Both starts refused, "queue growth": the 128 ms the stream asks are 1,024 packets | Not read in this run |
| `5d7f3efe`, 1,024 packets | A 440 Hz tone and a 697 Hz file played, 2 s each, both whole in the capture | The same |

The rig ends both later runs as failed on one check, a line in the log with
xHCI's interrupt rate. No earlier xHCI sound run of the rig met it either: it
is the rig's, and every other check passed.

It does not show playing in real time. The two sounds took about 14 s each,
and the driver's service lateness rose to 26 s on MS-DOS and 25 s on
FreeDOS; on QEMU's EHCI the same device, read earlier, kept time with a
lateness of at most 105 ms. The same model at one packet a microframe was as
slow on QEMU's xHCI under Windows 98 SE before this change
(rdc-usb-function-drivers, `docs/testing/uac-qemu-models-readings.md`: 6 s of
sound in 30.8 s), so the slowness is taken for the emulator's, which was not
proved. That the queue rides out a late service in real time is therefore
still to be read, as is a camera.

Windows, where the setting stays 0 and no pipe has this queue: XP SP3 with
the test build of rdc-usb-windows' xHCI driver at `a7a94ebe` on `qemu-xhci`,
its own `usbaudio.sys` and QEMU's full-speed `usb-audio`, a 5 s tone at
48 kHz. With the core at `0d9d07bc` and at `fd02c116` the
captures, analysed after the runs, hold the same 4.95 s of the tone. No rig of the repositories plays 96 kHz on the
xHCI driver.
