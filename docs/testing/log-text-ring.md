# The log's text ring and export (design record 0037, step 1)

What was run for record 0037's step 1 (section 9; questions 985 to 988): `src/common/usblogx.c`, the contract's log entries at 0.9 in `src/include/rdcuhost.h`, and the feed `UsbLogTap` in `src/common/usbutil.c`. Host tests only: no host sets the ring up yet, so nothing of it runs in a guest, and no guest or emulator was read; host-only, not visible in a guest.

## The host test

`tests/host/test_logx.c` includes `usblogx.c` with `RDCU_LOGX_TEST` defined and links `usbutil.c` and the fake host of the contract (`tests/host/fakehost.c`). Every record put is also kept by a model in the test, which gives up its oldest whole records as section 3.4 says the ring must; what the ring serves is compared with it byte for byte. Its cases are listed in its head comment and in `tests/host/README.md`. Each case ends asserting that the fake recorded no violation.

| Build | Result |
|---|---|
| GCC, `-m32 -std=c89 -pedantic -Wall -Wextra -Wdeclaration-after-statement -fsanitize=address,undefined`, under WSL | no warning; "all 54854 checks passed", exit 0 |
| MSVC 6.0, `cl -nologo -W3`, the command line of `scripts/test-usb.ps1` | no warning; "all 54854 checks passed", exit 0 |
| Open Watcom 2, `wcl386 -zq -w3 -bt=nt`, the same | no warning; "all 54854 checks passed", exit 0 |

The MSVC 6.0 and Open Watcom 2 builds were made by a script of the same command lines outside the repository, and with `scripts/test-usb.ps1` in the whole build (below).

## Altered copies

Thirty-three copies of `usblogx.c` or `usbutil.c`, each with one change, made outside the repository and built with a copy of the test that includes the altered `usblogx.c`, with GCC (`-m32 -std=c89`, under WSL); each run exited 1, with the count of failed checks shown.

| Change | Failed checks |
|---|---|
| no carry into a position's high word | 2 |
| a record given up when the text fits exactly | 1 |
| no LF given to a text without one | 7 |
| the LF given not counted as a record | 2 |
| a text one byte above a quarter of the ring taken | 5 |
| no check of a clear between the looks | 2 |
| no check of the walk's bytes against `W2 - S` | 2 |
| no drop of a front below `T2` | 5 |
| positions compared as 32 bits | 2 |
| a cursor exactly 2^31 ahead taken as behind | 1 |
| no `CLEARED` | 3 |
| `NeededBytes` without the text's padding | 1,411 |
| the text's room not rounded down to 4 | 167 |
| three discards before `BUSY` | 1 |
| a refused contended put not counted | 2 |
| the newest bytes' front below `W2 - S` not dropped | 1 |
| mode 0's first record numbered one too high | 1,400 |
| an empty selection reached by a walk answered at once | 3 |
| a `BUSY` answer with no cursor given back | 1 |
| a clear that leaves the oldest record's number | 3 |
| the records dropped from the front not counted in `Lost` against a cursor held | 1 |
| the records dropped from the front counted in `Lost` with no cursor | 3 |
| the same counted against a cursor of another epoch or ahead of the log | 2 |
| the newest bytes of a ring empty at the first look given a second look | 2 |
| the counts' section written where it does not fit | 1,379 |
| a clear 2^31 or more records back taken as lying in a cursor's gap | 1 |
| a `BUSY` text section sized as empty in `NeededBytes` | 3 |
| two cursors taken | 1 |
| an ask naming a controller served | 1 |
| a second set-up taken | 1 |
| a put before the set-up not counted | 1 |
| `UsbHexDump`'s rows not fed | 2 |
| `UsbLog`'s line not fed | 2 |

## The checks

Run from the worktree on this machine, each from a script outside the repository:

| Check | Result |
|---|---|
| `tests/compile/build-contract.ps1` (MSVC 6.0, WDK 7.1 amd64, Open Watcom 2, the NT 4.0 and Windows 2000 DDKs; `contract_host.c` with the log's entries, the cursor's and the ask's layouts asserted) | exit 0, every compile "ok" |
| `scripts/build-usb.ps1` (every unit, `usblogx.c` among them, on the four toolchains, and the link) | exit 0; `usblogx.c` and `usbutil.c` "ok" on all four; the link of the objects under `src/` 135 unresolved names on each toolchain, "0 outside the seam" |
| `scripts/check-text.ps1`, `scripts/check-rules.py`, `scripts/check-lists.ps1`, `scripts/check-idlen.ps1` | exit 0 each |
| `scripts/arrival-usbnt/arrival.py check` with `src-usbnt.json` (the three regions of `usbutil.c`) | 0 differences |

## The whole build

`scripts/build.ps1` once, on this machine, at the branch's first commit (the branch changes `build-usb.ps1` and `test-usb.ps1`, whose lists the build reads): "BUILD PASSED", exit 0. Its host tests: 172 runs (86 tests, each with MSVC 6.0 and Open Watcom 2), every one exit 0; `test_logx` exit 0 with 0 build warnings on both, "all 54819 checks passed" on both; the build warnings it reported are Open Watcom 2's in nine tests of the connection manager, none in a file this branch changes. The two fixes made after it (the newest bytes of a ring empty at the first look answered 0 at once; records dropped from a copy's front counted in `Lost` only against a cursor held) were run with the host test and the checks above, not with a second whole build. Nor was the third: the export, given a buffer too short for the directory, no longer forms a pointer past it; the case of an exact 64-byte buffer holds the header-only answer, but no altered copy can show the pointer itself, which is never written through. Nor were the last two: a clear 2^31 or more records back no longer read as lying in a cursor's gap, and `NeededBytes` with the text answered `BUSY` the bound of a whole ring. Run on this machine, not the second, because it reads xHCI98, rdc-usb-windows and the WINUSB 1.4 and WINUSB mirrors as siblings, which the second machine's clones do not hold.

## Not read

- The controllers' sections, the xHCI98 notes' cases and the counters' cases of record 0037, section 7: not built in this step.
- An export called in interrupt context or with a contract lock held: `RdcuLogExport` calls only services the fake allows in every context, so the fake cannot see it; left with the controllers' part, which takes the controller lock.
- A writer on another processor: the fake has one thread; writers are injected at the reader's looks through its exchange hook.
- Any host: no host sets the ring up or sets `UsbLogTap` yet; each host's door is its own repository's change.
