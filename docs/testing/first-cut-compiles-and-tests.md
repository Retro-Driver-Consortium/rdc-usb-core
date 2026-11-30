# The first cut of record 0008: compiles, link, tsyncrundown.py and test_class.c

What was run for roadmap task 2.8 (design record 0008, sections 7 and 10), and `tests/host/tsyncrundown.py` as mended: the files of WINUSB 1.4's code under `src/` as they stand on `dev` at `ea066128eea43c9859ba31f8477b609a621540fa`, compiled per unit with four toolchains and linked, `tests/host/tsyncrundown.py` against `src/common/usbxfer.c`, and `tests/host/test_class.c`. The first readings are of the tree as it is now; each step of section 7 as it landed is read in its own part below. Build-host readings, each run once (single). Nothing here runs on an emulator or a physical machine.

## Answer

The compiles, the link, `test_class.c` and `tsyncrundown.py` pass. `tsyncrundown.py` first failed against `src/common/usbxfer.c` because its generated prefix was out of date with record 0023; the prefix was brought up to date (a change to the test only, nothing under `src/`) and the test then passed on both files. The failing first run is kept below.

| Reading | Result |
|---|---|
| `scripts/build-usb.ps1`, 12 units of `src/` and the seam's 4 checks, with the NT 4.0 DDK, the Windows 2000 DDK, WDK 7.1 (amd64) and Open Watcom 2 | every unit "ok" with every toolchain, no warning; `seam_ntkit.c` and `types_ntkit.c` not built for Open Watcom 2 (no NT kit); exit 0 |
| The link of every object under `src/`, no entry point, no library, nothing stubbed | with each of the four toolchains, 25 names unresolved, 0 outside the seam; all are the interim seam's services: `OsAlloc`, `OsDmaAlloc`, `OsDmaFree`, `OsEventInit`, `OsEventReset`, `OsEventSet`, `OsEventWait`, `OsFree`, `OsGetConfig`, `OsIn16`, `OsLock`, `OsLogStr`, `OsMapMmio`, `OsNotifyChange`, `OsOut16`, `OsOut32`, `OsOut8`, `OsPciBusMasterOff`, `OsPciRead`, `OsPciWrite`, `OsSleepMs`, `OsStallUs`, `OsTimeMs`, `OsUnlock`, `OsWakeWorker` |
| `scripts/test-usb.ps1`, `test_class` with MSVC 6.0 and with Open Watcom 2 | "PASS: test_class, 0 failures" with each, exit 0, 0 build warnings |
| The same script, all of its host tests | 20 tests, each with both compilers: 40 runs, each exit 0 with 0 build warnings, every test reporting 0 failures |
| `python3 tests/host/tsyncrundown.py` (GCC 15.2.0, Python 3.14.4, WSL Ubuntu), with the prefix as it was | FAILED, exit 1: the test's generated C did not compile (4 errors, below) |
| The same after the prefix was brought up to date | "PASS: 200 delayed callback/event/timeout schedules and 100 submission failures; caller context restored; no early return"; exit 0 |
| `python3 tests/host/tsyncrundown.py candidate/usbnt/usbcore.c`, with the new prefix | the same PASS line; exit 0 (nothing regressed); it also passed with the old prefix |

### The tsyncrundown.py failure, and its mending

The test cuts `SyncDone` and `XferSync` out of the file it reads and compiles them with a prefix of its own that declares the types they use. Since record 0023 (Clear TT Buffer), `XferSync` in `src/common/usbxfer.c` reads `X->Pipe->TtHold`, tests `USB_TT_DEFERRED` and calls `UsbTtClearSend`, none of which the prefix declares. GCC stops with:

- `'USB_PIPE' has no member named 'TtHold'` (twice)
- `implicit declaration of function 'UsbTtClearSend'`
- `'USB_TT_DEFERRED' undeclared`

So the test's prefix was out of date with `usbxfer.c`. The mending is in `tests/host/tsyncrundown.py` only: the prefix's `USB_PIPE` gained a `UCHAR TtHold` field (zero throughout, as the test never holds a pipe), `UsbTtClearSend` a no-op stub, and the `USB_TT_*` constants are no longer hand copies: the script reads each `#define USB_TT_...` from the header of the tree the selected source is in (`usbnt.h` beside the file, else `src/include/usbnt.h` next to its folder) and writes it into the prefix. A source with no such header or no such constant (WINUSB 1.4's own `usbcore.c`) gets none, and a constant whose text is not a single numeric literal stops the test with an error (read once with a header whose constant was `(0x01<<1)`: exit 1, "is not a single numeric literal"). `SyncDone` and `XferSync` are still cut out of the file as it stands, so the hold's branches in `XferSync` (the `TtHold` tests and `UsbTtClearSend` calls) are compiled but never taken: the test reads the lifetime of the callback, event and transfer, not the hold, which `test_ttclear.c` reads.

## Each step of record 0008, section 7, as it landed

Each step's commit was checked out alone in a temporary detached worktree and read with the scripts and tests that commit carried, with the same kits. The seam's two compile checks were all that step 2 had to compile; its commit carries no build script, so step 3's `scripts/build-usb.ps1`, cut to those two checks, was used there. Step 7 (the reduced harness) is an emulator reading and is recorded in `usbnt-harness-first-reading.md`; step 8 is rdc-usb-windows's.

| Step | Commit | Range check (`ranges.py`) | Units compiled with NT 4.0 DDK, Windows 2000 DDK, WDK 7.1, Open Watcom 2 | Other readings |
|---|---|---|---|---|
| 1 The map and its check | `6775c06` | self-test 0 failures; source part 3 files, 52 ranges, 9 edits, 0 failures | not applicable | none |
| 2 The headers | `3e880cc` | self-test 0 failures; 9 edits; `usbnt.h` and `usbos.h` 0 differences | `seam_alone.c`, `seam_ntkit.c`: ok with every kit, no warning (`seam_ntkit.c` not for Open Watcom 2) | none |
| 3 The files that move whole | `4de7a67` | the same, 9 edits, 0 failures | `dmapool.c`, `usbutil.c`, `usbhub.c`, `hcuhci.c`, `hcohci.c`, `hcehci.c` and the seam's two checks: all ok, no warning | none |
| 4 `usbxfer.c` | `facf7ee` | 35 edits; `usbxfer.c` and both headers 0 differences | the above and `usbxfer.c`: all ok, no warning | `tsyncrundown.py` (GCC, WSL): PASS, 200 schedules and 100 submission failures |
| 5 `usbclass.c` and `usbenum.c` | `69ef7f5` | 35 edits; `usbxfer.c`, `usbenum.c`, `usbclass.c` and both headers 0 differences | the above and `usbclass.c`, `usbenum.c`: all ok, no warning | `tsyncrundown.py` PASS; `test_class` with MSVC 6.0 and Open Watcom 2: 0 failures, 0 build warnings |
| 6 `usbdisc.c` | `5c18793` | 35 edits; the six destinations 0 differences | the ten files of `src/` and the seam's two checks: all ok, no warning | the link of every object, no entry, no library: 23 names unresolved with each of the four kits, 0 outside the seam; `tsyncrundown.py` PASS; `test_class` as in step 5 |

Every step compiles and every reading at its step passes. Each is a single reading.

## What it ran on

| | |
|---|---|
| Source | rdc-usb-core, `dev` at `ea066128eea43c9859ba31f8477b609a621540fa`, a worktree with no change |
| MSVC 6.0 | `cl` 12.00.8804, with the NT 4.0 DDK (4.00.1381) and with the Windows 2000 DDK (5.00.2195) |
| WDK 7.1 | build 7600, its amd64 compiler |
| Open Watcom 2 | `wcc386` and `wcl386`, Version 2.0 beta (64-bit), the pinned snapshot of `docs/build-and-test.md` |
| GCC for `tsyncrundown.py` | 15.2.0 in WSL Ubuntu, with the address and undefined-behaviour sanitizers, Python 3.14.4 |
| Flags | those of `scripts/build-usb.ps1`: the NT 4.0 DDK's free build's for the x86 MSVC kits, `-W3`; `-w3` for Open Watcom |

The kits are those of `docs/build-and-test.md`, from the build host's kit folders; the NT 4.0 DDK's `ddk` folder was the extracted copy kept apart from the others.

## What the task asks, and what was not read

- The first cut's figures have moved on since section 10 gave them: ten files compiled then, 12 units now; 23 names unresolved then, 25 now (`OsPciBusMasterOff` and `OsDmaFree` are now referenced). All are inside the seam.
- `tsyncrundown.py`, a test of the lifetime in `XferSync`, has no MSVC or Open Watcom build: it needs POSIX threads, C11 atomics and the sanitizers.
- The hub entry's own binding is not exercised by `test_class.c` (`HubAttach` needs a controller model, task 2.5).
