# The OHCI core on the contract: record 0056, step 5c

The readings of design record 0056's step 5c (section 7, "Step 5c as built"; questions 1133 and 1134; roadmap task 2.3) on branch `wt/xmove5b`: `src/ohci/hcohci.c` in the contract build (its table `RdcuCoreOhci`, the state made at the create, the host's steps, the stop's proof, the pending word, the halt with no lock and its turns, the retirement), the shared layer's two additions (`USB_HC.IrqMode` and the first window latched by `UsbCtlStart`; `USB_HC.KeptTold`), and its host test `tests/host/test_ohci_ct.c`. The GCC builds, the preprocessor comparison, the altered copies and the arrival checks were run under WSL and on the build host; `scripts/test-usb.ps1`, `scripts/build-usb.ps1`, `tests/compile/build-contract.ps1` and `scripts/objcompare.py` on a second build host with copies of the same kits. No host runs the contract build yet: host-only, not visible in a guest.

| Reading | Result |
|---|---|
| `test_ohci_ct` with GCC 32-bit (`-std=c89 -pedantic -Wall -Wextra -ftrapv`, `RDCU_ON_CONTRACT`) | `all 212 checks passed` at `d9a8025` and at `7e37122`; `all 239 checks passed` at `468148a`; no warning |
| `test_ohci_ct` with mingw-w64's GCC for amd64 (`-std=c89 -Wall -Wextra -ftrapv`, `-D__int64="long long"`) | `all 212 checks passed` at `d9a8025`; `all 239 checks passed` at `468148a` |
| `test_ctlcommon` with GCC 32-bit, the shared layer's two additions in | `all 359 checks passed` |
| `src/ohci/hcohci.c`, both builds, GCC `-fsyntax-only`: 32-bit with `-pedantic -Wall -Wextra`, mingw-w64 amd64 with `-Wall -Wextra`, at `6b110dd` and at `468148a`; every unit of `src/common` the same way at `6b110dd` and at `468148a` | no warning |
| The seam build's preprocessed text (`gcc -E -P`, white space folded), the eleven units of `src/common` that `30e49e1` has, 32-bit and 64-bit, and the four controllers' files, 32-bit, against `30e49e1`, at `7e37122` and at `468148a` | the same, unit by unit |
| Twenty-three altered copies, each with `test_ohci_ct.c` of `7e37122`, GCC 32-bit | each fails: twenty-two with a count of failed checks, one by a fault |
| Twenty-seven altered copies (below), each with `test_ohci_ct.c` of `468148a`, GCC 32-bit | each fails with a count of failed checks |
| `scripts/arrival-usbnt/arrival.py check --plan src-usbnt.json` | 7 files, 448 permitted regions applied (101 of them `hcohci.c`'s), 0 differences: 65,262 code tokens at `7e37122`, 65,633 at `468148a` |
| `scripts/arrival-usbnt/ranges.py check` at `7e37122` and at `468148a` | 223 edits, 0 failures; `usbnt.h` 0 differences |
| `scripts/check-rules.py` | 178 files under `src/`, no operating-system header or name |
| `scripts/test-usb.ps1 -Rebuild` at `d9a8025` | exit 0; 98 programs with each of MSVC 6.0 and Open Watcom 2, each exit 0; `test_ohci_ct` `all 212 checks passed` with each, 0 build warnings with MSVC 6.0, 1 with Open Watcom 2 (W200, `OhciHalt`'s lock variable unassigned in the contract build); fixed at `7e37122` |
| `scripts/test-usb.ps1 -Rebuild` at `7e37122` | exit 0; 98 programs with each compiler, each exit 0; `test_ohci_ct` `all 212 checks passed` and `test_ctlcommon` `all 359 checks passed` with each, 0 build warnings for both |
| `scripts/test-usb.ps1 -Rebuild` at `468148a` | exit 0; 98 programs with each compiler, each exit 0; `test_ohci_ct` `all 239 checks passed` and `test_ctlcommon` `all 359 checks passed` with each, 0 build warnings for both |
| `scripts/build-usb.ps1` at `d9a8025`, `7e37122` and `468148a` | exit 0; the link of `src/` 172 names unresolved on each kit, 0 outside the seam; `rdcuctl.c` `ok` on the four kits |
| `tests/compile/build-contract.ps1` at `d9a8025`, `7e37122` and `468148a` | exit 0 |
| `scripts/objcompare.py --base-rev 30e49e1` at `d9a8025`, `7e37122` and `468148a` | exit 1 for its one difference: 91 units, 4 kits, 364 objects the same, the difference `rdcuctl.c`, a unit of this tree alone |

**The twenty-seven** and how many of the 239 checks each fails at `468148a`: the stop answering proven without a read (13); the stop not writing USBRESET again (6); a start that allocates plain memory (9); a field left over from the poison (1); a start refused before its bring-up stopping the controller (2); the interrupt switch not made in the start (6); the stop writing and stalling past its bound (1); the halt writing and stalling past its bound (1); the halt's mark set by a plain store (1); the turns not waited (10); a turn's count raised after the marks are read (5); the unlink's second half made after the mark (2); the pending word read, not taken (1); the pending word not published (4); the first step's failure ignored (6); the second step's failure ignored (4); a failed start not stopped (5); a failed step answered by the mapped status (2); the release leaving the start marked (6); the destroy freeing the state of a kept controller (2); the halt entry telling kept again (2); the notices telling kept again after the halt entry (2); the hand-back while started not refused (3); the interrupt bits not built from the mode (5); the state taken as started at the create (5); the retirement leaving a kept ED named by its pipe (1); the mode not latched at the start (6). At `7e37122` the first form of the test was failed by twenty-three of them as then written, the field left over from the poison by a fault (the whole state was then zeroed by the start).

The test found, as first written, the notice of memory kept made twice when `RdcuCtlHalt` was not proven and the stop followed (`Host.DmaKept` 2): fixed by `USB_HC.KeptTold` (question 1133) before the readings above.

Not read here: the models of `test_ohci_done` and `test_sched_ohci` on the fake host, a control transfer whose wait is cancelled, each sleep of section 4 cancelled in turn. The altered copies were not built with MSVC 6.0 or Open Watcom 2. Logs were kept with the runs and are not tracked.

## Step 5c's rest

The readings of record 0056's step 5c's rest (section 7, "Step 5c's rest as built"; questions 1173 to 1175) on branch `wt/ohci5c`: `src/ohci/hcohci.c`'s contract build (the start's reset of `OHC` in the lock's hold, the sleeps of class B of the start and the port reset abandoned, `EdWaitBack`'s sleep of class P stalling) and its new host test `tests/host/test_ohci_ctm.c`. The GCC builds, the preprocessor comparison, the altered copies and the arrival checks were run under WSL and on the build host, against `dev` at `29ccb07` where a reading compares; `scripts/test-usb.ps1`, `scripts/build-usb.ps1`, `tests/compile/build-contract.ps1` and `scripts/objcompare.py` on a second build host with copies of the same kits. Host-only, not visible in a guest.

| Reading | Result |
|---|---|
| `test_ohci_ctm` with GCC 32-bit (`-std=c89 -pedantic -Wall -Wextra -ftrapv`, `RDCU_ON_CONTRACT`) at `c79eca3` | `all 228 checks passed`; no warning |
| `test_ohci_ctm` with mingw-w64's GCC for amd64 (`-std=c89 -Wall -Wextra -ftrapv`, `-D__int64="long long"`), run on the build host, at `c79eca3` | `all 228 checks passed` |
| `test_ohci_ctm.c` of `c79eca3` with `dev`'s `hcohci.c` (`29ccb07`), GCC 32-bit | `58 of 228 checks failed`: each of the fourteen cases of a cancelled sleep of class B, the reset in the lock's hold and the class P wait; the enumeration, the cancelled control wait and the release with completions queued pass with it |
| `test_ohci_ct` with GCC 32-bit and with mingw-w64 amd64 at `c79eca3` | `all 239 checks passed` with each |
| The seam build's preprocessed text (`gcc -E -P`, white space folded), the twelve units of `src/common`, 32-bit and 64-bit, and the four controllers' files, 32-bit, against `29ccb07` | the same, unit by unit (28 comparisons) |
| Seventeen altered copies of `hcohci.c` (below), each with `test_ohci_ctm.c` and `test_ohci_ct.c` of `c79eca3`, GCC 32-bit | each fails `test_ohci_ctm` with a count of failed checks; `test_ohci_ct` passes with each |
| `scripts/arrival-usbnt/arrival.py check --plan src-usbnt.json` | 7 files, 72,575 code tokens, 459 permitted regions applied (101 of them `hcohci.c`'s), 0 differences |
| `scripts/arrival-usbnt/ranges.py check` | 223 edits, 0 failures |
| `scripts/check-rules.py` | 178 files under `src/`, no operating-system header or name |
| `scripts/test-usb.ps1 -Rebuild` at `c79eca3` | exit 0; 102 programs with each of MSVC 6.0 and Open Watcom 2, each exit 0; `test_ohci_ctm` `all 228 checks passed` and `test_ohci_ct` `all 239 checks passed` with each, 0 build warnings for both |
| `scripts/build-usb.ps1` at `c79eca3` | exit 0; the link of `src/` 172 names unresolved on each kit, 0 outside the seam; `rdcuctl.c` `ok` on the four kits |
| `tests/compile/build-contract.ps1` at `c79eca3` | exit 0 |
| `scripts/objcompare.py --base-rev 29ccb07` at `c79eca3` | exit 0: 92 units, 4 kits, 368 objects the same, 0 differences |

**The seventeen** and how many of the 228 checks each fails: the reset of `OHC` outside the lock again (1); `HostHalt` reset by a store (2); `CtlWriters` reset by a store (2); `FatalWord` reset by a store (2); the wait for the firmware's answer not abandoned (6); the wait for an SMM driver's release not abandoned (6); the wait after USBRESET not abandoned (4); the wait after the operational state not abandoned (8); the root hub's power-on wait not abandoned (8); the port's reset not abandoned (4); the port's settle not abandoned (2); the start's abandon answering `USB_ERR_IO` (2); the port reset's abandon answering `USB_ERR_TIMEOUT` (2); the port's reset abandoned after a write (2); the class P wait not stalling (2); the class P wait leaving at the word (2); the class P wait stalling 10 us (1).

The case of the release with completions queued found that a proven stop ends as aborted a transfer whose TD the controller had already retired into a done queue written back but not yet walked: the retirement walks no done queue (section 5.5's "every outstanding request not yet ended ends as aborted"); the test holds that as built.

The altered copies were not built with MSVC 6.0 or Open Watcom 2. Logs were kept with the runs and are not tracked.
