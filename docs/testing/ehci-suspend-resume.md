# An EHCI controller suspended and resumed with its devices kept

What was run for design record 0042 (roadmap task 3.29) on branch `wt/ehcisusp`, from `dev` at `48c434c`. Host tests are model readings on the build host. No harness configuration and no guest were run: the QEMU harness (`tests/harness`) has no suspend or resume path, so none was read; a machine's or a guest's sleep is rdc-usb-windows' task 24.6. The harness has read it since, on branch `wt/corenext2`: "In the harness", below.

## The checks

| What | Result |
|---|---|
| `scripts/test-usb.ps1 -Rebuild`, MSVC 6.0 and Open Watcom 2 | the 58 host tests with each, 116 runs, every one exit 0; `test_ehci_sleep` and `test_sleep` 0 failures with each; 0 build warnings with MSVC 6.0, and with Open Watcom 2 but in seven connection-manager suites (`test_tbt_ring`, `test_u4xd`, `test_tbt_select`, `test_tbt_icm`, `test_tbt_hw`, `test_u4v2`, `test_u4cm`, 2 to 6 each), which build `candidate/xhci98` files this change does not touch |
| `scripts/build-usb.ps1`, WDK 7.1's amd64 compiler and Open Watcom 2 | every unit of `src/` "ok" with each, `hcehci.c`, `usbdisc.c`, `usbxfer.c` and `usbhub.c` among them; the link per toolchain: 30 unresolved names, 0 outside the seam and the contract. The NT 4.0 and Windows 2000 DDKs were not at hand, so the MSVC 6.0 columns were not run and the script exits 1 for their absence alone |
| `ranges.py check`, with `ranges.json` | 3 sources, 52 ranges, 109 edits, 0 failures; six destinations 0 differences |
| `ranges.py` and `arrival.py`, `--self-test` | 0 failures each |
| `arrival.py check --plan src-usbnt.json` | 7 files, 55,657 code tokens, 217 permitted regions (`hcehci.c` 76, `usbhub.c` 7), 0 differences; the manifest's rows of `hcehci.c` and `usbhub.c` take the files' SHA-256 as `arrival.py check` reads them |
| `arrival.py check`, the candidate's and the harness's plans | 0 differences each |
| `strip_compare.py` over `candidate/xhci98`, `apply_renames.py --check-map`, `ranges.py check --map hcd-ranges.json`, RDCUQUAL's plan | 0 differences each |
| The rule check | 19 files under `src/`, no fault |
| The text check | every tracked and new file ASCII with CRLF endings |

## What the search found

Section 4.1 asks the code task to confirm by a search that no register access is reached outside the lock from a pipe path other than the doorbell's. Every `OpRd` and `OpWr` of `src/ehci/hcehci.c` reachable from `PipeOpen`, `PipeClose`, `Submit`, `Cancel`, `PipeReset`, `DevInit`, `DevFree`, `DevUpdate` and `Retained`: `AsyncWaitAdvance` (from `QhUnlink`, reached by a close, a cancel and a pipe reset), counted in `RegUsers` and passing a controller marked asleep with no read; `UframeUpdate`'s read of `FRINDEX` from `IsoSubmit`, made with the lock held and refused while asleep. `QhLink`, `QhUnlink`'s periodic wait, `IsoOpen`, `IsoCancel`, `IsoClose`, `EhciSubmit`, `EhciDevUpdate`, `EhciDevFree` and `EhciRetained` touch memory only; `QhKeep` asks the host's `OsPciBusMasterOff` for a removed controller, configuration space, not a register. No other access was found.

## The altered copies

Each copy was built into `test_ehci_sleep` with MSVC 6.0 and run, the file restored after; the working tree read clean at the end. `test_sleep.c`'s twelve were run the same way into it. Twenty-five of the twenty-six copies of `test_ehci_sleep`'s list fail it; the twenty-sixth, the shared layer's poll alone, fails `test_sleep`. Run on `test_ehci_sleep` twenty times with MSVC 6.0 and ten with Open Watcom 2, the same result each time.

`test_ehci_sleep`:

| Copy | Caught by |
|---|---|
| a suspend that writes `CONFIGFLAG` | case 1, `CONFIGFLAG` written |
| a resume that takes the list bases for a loss | case 1, the resume not `USB_OK` |
| a resume that does not take `CONFIGFLAG` 0 for a loss | case 2, power lost not `USB_ERR_LOST` |
| a resume that ends Force Port Resume before 20 ms (2 ms) | case 1, its end less than 20 ms after its start |
| a resume that skips the chip fixes | case 5, 53h bit 3 not set again |
| `UsbPollAll` polling a sleeping controller | not by this test: the core's own `Asleep` guard in `EhciPoll` reads nothing; `test_sleep` case 1 fails it |
| `EhciPoll` without its `Asleep` guard | case 13, a register read by the detach's poll before the stop's read of `USBCMD` |
| a cancel that reads a register while asleep (`AsyncWaitAdvance` without its `Asleep` test) | case 8, a register read while sleeping |
| a hub service that serves a sleeping hub | case 10, a request given to the sleeping hub |
| a resume that keeps a device whose port reads a change | case 4, the replugged device not detached |
| a suspend that does not end isochronous transfers | case 8, the isochronous transfer not ended before the suspend returned |
| a suspend that clears Run/Stop without `HaltMark` and `Suspending` | case 14, a doorbell rung after the marks |
| a suspend that returns before `RegUsers` is 0 | case 14, the cancel still counted at the return |
| a suspend that masks `USBINTR` without acknowledging `USBSTS` (both acknowledgements taken out) | case 16, causes left, the line asserted |
| a `UsbTtClearSend` that sends to a sleeping hub (`TtNext`) | case 17, a request given to the hub during the sleep |
| a resume that checks all ones only at its first read (its waits taking all ones for a value) | case 18, gone at the start's wait not `USB_ERR_NODEV` |
| a fallback that releases the controller itself | case 2 and 19, the private state freed by the resume |
| a halt that sets `HaltMark` without `HostHalt` | case 20 (i), its mark not set |
| a halt not counted in `RegUsers` | case 20 (i), the halt not counted |
| a halt that reads a register while `Asleep` is set | case 20 (iv), a register touched in the low-power state |
| a suspend that skips the drain on a failure | case 20 (i), the suspend answering while the halt is in its loop |
| a resume that clears the marks or answers `USB_ERR_LOST` with `HostHalt` set (its two reads of `HostHalt` before a lost state taken out) | case 20 (v), `USB_ERR_LOST` |
| a resume that answers after step 4 without its drain | case 20 (vi), the resume answering while the halt is in its loop |
| an `EhciRelease` that frees with `RegUsers` above 0 | case 20 (ii), the release not refused |
| a halt that reads a register without checking `Retired` under the lock | case 20 (vi), an access after the window is unmapped |
| a drain that sleeps with the lock held | case 14, a sleep with the lock held (in two of four runs the program then did not end, killed after 120 s: caught either way) |

`test_sleep`:

| Copy | Caught by |
|---|---|
| `HubServiceAll` serving a sleeping hub | case 1, a control transfer to the sleeping hub |
| `TtNext` sending to a sleeping hub | case 7, both variants |
| `UsbTtClearSend(Pipe)` releasing a pipe whose entry waits on a sleeping hub | case 7, both variants |
| `UsbPollAll` polling a sleeping controller | case 1 |
| `UsbInterruptController` calling a sleeping controller | case 1 |
| `UsbSubmit` taking an isochronous transfer to a sleeping controller | case 1 |
| `UsbResumeController` releasing a controller stopped at the suspend | case 5 |
| `UsbResumeController` keeping a device whose port reads a change | case 2 |
| `UsbSuspendController` marking after the core's `Suspend` | cases 1 and 3 |
| `UsbResumeController` clearing the marks before the core's `Resume` | cases 2 and 4 |
| `UsbResumeController` not waking the worker | case 2 |
| `UsbSuspendController` not running the callbacks | case 1 |

## Merged with dev

`dev` merged into the branch at `8ce8962` (record 0048 and the cancel statements of record 0045 among it); the roadmap's open questions kept in number order (dev's 260 to 263 and 280 to 289, this branch's 270 to 275). Then: `scripts/test-usb.ps1 -Rebuild` with MSVC 6.0 and Open Watcom 2, the 58 host tests with each, 116 runs, every one exit 0, the same seven connection-manager suites alone with Open Watcom 2's warnings; `ranges.py check` 3 sources, 52 ranges, 114 edits, 0 failures, six destinations 0 differences; `arrival.py check` with each of its three plans 0 differences, every manifest row matching its file; the hcd map, the candidate's comparison, RDCUQUAL's plan 0 differences; the rule check 19 files, no fault; the text check 538 files, ASCII with CRLF endings.

## After the review of the code

The review of the branch at `83690b6` found five defects; each is fixed with a case that fails against the code before:

- The suspend now fails the controller on a host system error its handler acknowledged and kept (`EHC.Fatal`), and on one raised after its first read of `USBSTS`, instead of acknowledging it away. Cases 16 (a handler's kept error; an error raised as the suspend clears Run/Stop): `USB_ERR_IO`, failed, stopped.
- The resume reads `HostHalt` again before every answer but `USB_OK` and `USB_ERR_NODEV`, after its drain. Case 20 (viii): a controller that does not run at the resume, the host's halt made at the fallback's read of `USBCMD` before its own halt: `USB_ERR_IO`, never `USB_ERR_LOST`.
- Each `PORTSC` write of the port resume is made under the lock, only while `HostHalt` reads clear. Case 20 (vi) asserts that no Force Port Resume is ended on the controller the host halted.
- `UsbSuspendController` waits out a run of callbacks another processor took, by the stop's epoch (record 0041, question 203). `test_stopdrain.c` case (h): the suspended controller's ended transfer, taken by another controller's poll, is called back before the suspend returns.
- The hand-off takes a read of all ones as a removal at once and writes nothing after it (question 274 as revised). Case 6: the controller gone while the firmware still holds it: `USB_ERR_NODEV`, no write after the read of all ones, no forced ownership.

| What | Result |
|---|---|
| `scripts/test-usb.ps1 -Rebuild`, MSVC 6.0 and Open Watcom 2 | the 58 host tests with each, 116 runs, every one exit 0; `test_ehci_sleep`, `test_sleep`, `test_stopdrain`, `test_ehci_stop`, `test_ehci_handoff` and `test_ehci_chip` 0 failures with each; 0 build warnings but Open Watcom 2's in the same seven connection-manager suites |
| `arrival.py check`, each of its three plans | 0 differences each; the src plan 7 files, 55,947 code tokens, 223 permitted regions (`hcehci.c` 82), every manifest row matching its file |
| `ranges.py check` | 0 failures, six destinations 0 differences |
| The hcd map, the candidate's comparison, RDCUQUAL's plan, both `--self-test` | 0 differences or failures each |
| The rule check | 19 files under `src/`, no fault |
| The text check | every tracked and new file ASCII with CRLF endings |

The altered copies were run again with MSVC 6.0, the thirty-two of the list below each failing its test, the code files byte for byte as before the run afterwards:

| Copy | Caught by |
|---|---|
| the twenty-six above, their patterns brought to the code (the copy without the acknowledgements of `USBSTS` taking out both again) | as above |
| a suspend that does not read the fatal error a handler kept (all three of its reads taken out; with any one left the error is still found) | case 16, a handler's kept error |
| a suspend that acknowledges a later host system error unhandled | case 16, an error raised after the first read |
| a resume that answers `USB_ERR_LOST` after a halt that ended before its fallback halt | case 20 (viii) |
| a port resume that writes `PORTSC` after the host halted | case 20 (vi), a Force Port Resume ended on the halted controller |
| a suspend that does not wait out a run another processor took | `test_stopdrain` case (h) |
| a hand-off that takes all ones for continued BIOS ownership | case 6, a write after the read of all ones |

Limits, kept: a controller found gone during a resume answers `USB_ERR_NODEV` even when the host has halted it too (the shared layer then stops it with `Gone`, keeping it, as for a halt); the resume's `USB_OK` path makes the one `UsbPollAll` of section 3.2, without the epoch's wait the suspend now makes; the copy whose drain sleeps with the lock held is caught at its first such sleep but in some runs the program then does not end, the second thread's bound in `Join` not reaching the main thread's own waits.

## In the harness

What was run on branch `wt/corenext2`, from `dev` at `0e245d2`: the harness's sleep path (`tests/harness/sleep.c`, the `all-sleep` image and the configurations `ehci-sleep`, `ehci-uhci-sleep` and `ehci-ohci-sleep` of `run_harness.py`; `tests/harness/README.md`, "An EHCI suspended and resumed"). These are emulator readings, in QEMU 11.1.0 (`qemu-system-i386`, TCG) with the harness built by GCC 15.2.0 under WSL, each configuration run once in the run below: single readings. The harness is the host that scans of record 0042, section 10.2; it lowers no device state, so no D3hot, no power lost and no firmware at a resume is read: the two lost states are played by the harness writing the controller between the suspend and the resume.

| What | Result |
|---|---|
| `run_harness.py --build-only` | the twelve images, `all-sleep` among them, each "ok", 0 with output |
| `ehci-sleep` (EHCI alone: a high-speed stick, keyboard and mouse) | 93 checks, 0 failed |
| `ehci-uhci-sleep` (ICH9 EHCI with three UHCI companions: the stick and the mouse on the EHCI, the keyboard and a hub with a full-speed stick on companions) | 107 checks, 0 failed |
| `ehci-ohci-sleep` (EHCI with one OHCI companion, the same devices) | 107 checks, 0 failed |

What the checks read, in each configuration, in four sleeps in turn, each judgement resting on a record the runner requires once of each EHCI of the inventory taken at boot (its index and its number of ports) and of each of its ports (its state, its frame pair and its answer; a missing, a duplicate or an unexpected record, or a command that timed out, fails):

- **Nothing lost.** `UsbSuspendController` `USB_OK` (0 to 3 ms over the twelve suspends); the controller marked sleeping, still running, its private state kept; `USBCMD` with Run/Stop and both schedule enables clear, `USBSTS` HCHalted, `USBINTR` 0, `CONFIGFLAG` 1; each enabled port of the EHCI's own reading Suspend and Port Enabled (`PORTSC` 1085h), each port a companion owns unchanged but its change bits; `FRINDEX` the same in two reads 50 ms apart. A key pressed in the sleep: not reported with the keyboard on the EHCI, reported by the companion with the keyboard on a companion. `UsbResumeController` `USB_OK` (34 to 39 ms, this sleep and the next); running with both schedules, HCHalted clear, `CONFIGFLAG` 1, no port of its own reading Suspend or Force Port Resume (1005h), `FRINDEX` advancing; every device kept (no removal line, no second arrival), a block written and read on each stick, a key read; no error line from the EHCI core.
- **The mouse unplugged in the sleep** (`device_del`, a high-speed device on EHCI port 3): the suspend as above; the resume `USB_OK`; the mouse detached, every other device kept and used.
- **`CONFIGFLAG` written 0 in the sleep:** `CONFIGFLAG` read 0 after the write; the controller still marked sleeping, and nothing enumerated on any controller from before the write to after 1 s and a worker pass; `UsbResumeController` `USB_ERR_LOST`, the core's line "state lost in the sleep (CONFIGFLAG 0)"; the harness's `UsbReleaseController` and `UsbStartController` 0; every device of the EHCI detached, then every device enumerated again at its speed on its controller and used. QEMU kept the ports routed to the EHCI after the write (`PORTSC` 1085h on the stick's port, Port Owner clear).
- **HCRESET in the sleep:** the reset read complete (HCRESET clear) and `CONFIGFLAG` 0; then the same, the core's line again "CONFIGFLAG 0" (QEMU's reset clears it). QEMU's reset gave every port to the companions where there are some (`PORTSC` 3000h on each, a check of those configurations), so this sleep reads the companions' hold-off: nothing enumerated on a companion while the EHCI slept, the high-speed stick enumerated again on the EHCI after the start.

At the end: no pipe left open of a device gone (`tacct`, `stale 0`), no guest error logged by QEMU, each QEMU process ended. In the companion configurations the companions' devices were also enumerated again after each lost state.

The table is the sixth run, made after the branch's independent reviews: their findings made the runner require every record once, of the controllers it found at boot by their indices, open the window of the hold-off before the write, check HCRESET's completion and, where there are companions, its routing, and say a companion's port unchanged rather than not written. The first run, of `ehci-sleep` alone, read `FRINDEX` 5 ms apart: after two of its resumes the two reads were equal with `USBSTS` reading running, and the window was made 50 ms; the second, of the three, passed every check with that window; the third added the check that nothing is enumerated while the EHCI sleeps. After `dev` was merged into the branch (at `e048114`, the roadmap's questions kept in number order), the three were run again: 80, 93 and 93 checks, 0 failed; then, with the reviews' checks, 93, 107 and 107, twice.

### Altered copies in the harness

Each copy is `src/` and `tests/harness` copied from the branch with one replacement, run through the three configurations (`alt.py` in the work's scratch, not tracked), with the runner of the fifth run (before the controllers were checked by their indices; the counts below are of that runner):

| Copy | Result |
|---|---|
| the suspend writing each port without Suspend | 5 checks failed in each configuration: the ports not suspended, the core's "did not read suspended" lines |
| the suspend leaving Run/Stop set | 55 to 57 failed in each: the suspend `USB_ERR_DMAKEPT`, the controller stopped and kept |
| the resume not taking `CONFIGFLAG` 0 for a loss | 13 to 15 failed in each: the resume after `CONFIGFLAG` 0 `USB_OK`, no fallback |
| the resume giving no port Force Port Resume | 6 to 8 failed in each: the ports left suspended, the devices removed and enumerated again |
| the resume leaving the schedules off | 7 to 9 failed in each: the schedules clear, `FRINDEX` standing, the stick's block not written |
| the port poll's hold-off reading only the controller's own mark, not its EHCI's | 0 failed in `ehci-sleep` (no companion); 3 failed in each companion configuration: the stick enumerated on a companion at full speed while the EHCI slept after HCRESET |
| `UsbResumeController` keeping every root port's device whatever its port reads | not caught: 0 failed in each; the unplugged mouse is detached all the same by the port poll that follows the resume. `test_sleep` case 2 catches it on the host |

## Not read

- A suspend's `USBCMD` write made outside the lock (record 0042, section 11's copy "clears Run/Stop outside the lock"): the test's threads switch only at sleeps and stalls, never between a read and a write, so a read-modify-write outside the lock with no wait inside it cannot be told from one under it; the copy made is the one without `HaltMark`, which case 14 fails.
- A resume that ends Force Port Resume while halted: the copy made ends it before 20 ms, which case 1 fails; case 1 checks also that every end of Force Port Resume was written while the model ran.
- Any machine or guest: `rdcuehci.sys`'s power requests on the pair are rdc-usb-windows' task 24.6. The harness's readings above lower no device state, so D3hot, a lost auxiliary well and a firmware at the resume are read on the host models alone (cases 1 to 3 and 6 of `test_ehci_sleep`).
