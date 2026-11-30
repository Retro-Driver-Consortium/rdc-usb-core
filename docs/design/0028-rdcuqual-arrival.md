# 0028: RDCUQUAL: xHCI98's XHCIQUAL arrives in `rdcuqual/`, is built with its own toolchain and is checked against its source

Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). Its direction decided (maintainers: XHCIQUAL is carried here under the name RDCUQUAL, "As the only non OS agnostic part of that repo", with its source project's toolchain, `AGENTS.md`); its six questions (section 9) decided under the maintainers' standing instruction, each by its recommended option with [an independent review] agreeing, not by the maintainers' own choice ("Decided" below). Written before its files arrive.

[Record 0087](0087-snapshot-arrival-provenance.md) gives the live
snapshot and file-hash policy. Source revisions and comparison
commands below describe the historical work.

## Decided

Under the maintainers' standing instruction (maintainers: "If agent raises a question or you need to make a decision, you may take the recommended option and consult [an independent review] with it."): for each question of section 9 the recommended option was taken, and [an independent review] agreed with each. These are not the maintainers' own choices. The words in brackets stand in for a name in the instruction as given.

- Question 50, the folder: (a) `rdcuqual/`.
- Question 51, the user-visible strings: (a) the drafts of section 8 as made.
- Question 51, asked whether to approve the RDCUQUAL wording as it stands, the maintainers answered (maintainers: "Approved as it stands.").
- Question 52, the version printed: (a) `0.1.0.0`, in `rdcuqual/rdcu_version.h`.
- Question 53, the routing quirk's files: (a) read from `candidate/xhci98/` where they are, a later change of them made to keep RDCUQUAL building.
- Question 54, the documents: (b) `rdcuqual/README.md` written new now; the field guide (`hardware-testing.md`) carried rewritten before a download carries RDCUQUAL.
- Question 55, the QEMU readings and the exit-code check: (b) left out; readings made by hand and recorded in `docs/testing/`.

Then, asked how the first release handles RDCUQUAL (rdc-usb-windows's task 13.6), the maintainers chose (maintainers: "Write the guide now (Recommended)"). Done: `rdcuqual/hardware-testing.md`, listed in the arrival plan as written new, with no row in `ARRIVAL.tsv` (roadmap questions 1165 to 1170, decided under the maintainers' standing instruction).

## 1. Why

`docs/roadmap.md`, Phase 7: xHCI98's DOS tool XHCIQUAL, which checks a machine's USB controllers before a driver is installed, is carried here as RDCUQUAL. It is the one part of this repository that is not independent of an operating system: it is a DOS program, calls DOS, DPMI and the BIOS directly and drives the controller's registers itself. So it sits outside `src/`, in `rdcuqual/` (the folder name proposed, question 50), and the rule of `AGENTS.md` ("Nothing under `src/` includes an operating system's header") holds for `src/` whole. rdc-usb-windows's download (its task 13.6) and rdc-usb-dos's (its question 4, answered: "The one download carries RDCUQUAL as rdc-usb-core builds it") take the program as this repository builds it.

The tasks: 7.1, its files arrive as they stand, with their rows in `docs/legal-provenance.md`; 7.2, it builds with its own toolchain from a fresh clone, run by the scripts; 7.3, its output is named `RDCUQUAL.EXE`; 7.4, its outputs and limits as its own documents state them, recorded in `docs/issues/` where they are limits.

## 2. What arrives

From xHCI98 3.6.0.0, commit `044021d0178de83f8c6b0818bc3aa1ecc10cc2f5`, folder `xhciqual/` (its tracked files: 45, `git ls-files xhciqual` at that commit; the `results/` folder, the built objects and the QEMU logs in a checkout are not tracked there and do not come):

| Kind | Files | Into |
|---|---|---|
| The program | `main.c`, `pci.c`, `quirks.c`, `xhcicap.c`, `bringup.c`, `devid.c`, `legacy.c`, `irq.c`, `report.c`, `mmiodiag.c`, `route.c`, `verdict.c`, `sysinfo.c`, `sysprobe.c`, `stamp.c`, `edd.c`, `qual.h`, `stamp.h`, `irqasm.asm`, `sysasm.asm` (20) | `rdcuqual/` |
| Its build | `makefile` (wmake), `build.cmd` | `rdcuqual/` |
| Its batch files for the field | `1PROBE.BAT`, `2XPOLL.BAT`, `3XIRQ.BAT`, `4XEMPTY.BAT`, `5XDEV.BAT`, `QUALREP.BAT` (6) | `rdcuqual/` |
| Its host tests | `test/test_mmiodiag.c`, `test_verdict.c`, `test_route.c`, `test_sysinfo.c`, `test_stamp.c`, `test_edd.c`, `test_quirks.c`, `test/run-host-tests.cmd` (8) | `rdcuqual/test/` |
| The build's guard | `test/check-bat-eol.ps1`, which `build.cmd` runs before the compiles (every `.BAT` and `.CMD` under the folder above `rdcuqual` CRLF) | `rdcuqual/test/` |

37 files, one row each in `rdcuqual/ARRIVAL.tsv`, the manifest `scripts/arrival/apply_renames.py` writes (source path, blob SHA-1, the SHA-256 here, what changed).

Not carried, each for its reason:

- `SETENV.BAT`: an environment for xHCI98's own development shell (Open Watcom's NT headers, `C:\WATCOM`); `build.cmd` sets its own and does not call it.
- `README.md` and `hardware-testing.md`, the tool's two documents (1,543 and 1,152 lines): both cite xHCI98's own tasks, records, runs, releases and machines, with dates, on most pages, and name xHCI98's driver throughout. Whether they come, rewritten, is question 54. Until then `rdcuqual/README.md` is written new (what the program is, how it is built and checked, where it came from), and the limits they state are recorded in `docs/issues/` (task 7.4, section 7).
- `test/check-build-exit-codes.ps1`: a regression check of `build.cmd`'s exit codes for xHCI98's developers, run by hand after changing `build.cmd`, not a step of its build; it mutates two source files while it runs. Question 55 with the QEMU scripts.
- `test/run-qemu-test.cmd`, `run-qemu-matrix.ps1`, `run-win98-batch.ps1`, `win98-image.ps1`: the tool's QEMU readings, which boot a Windows 98 SE boot floppy or disk from xHCI98's git-ignored `tools\` and stage the program by xHCI98's paths. They do not run here as they stand. Question 55.

## 3. What it uses from outside its folder

XHCIQUAL builds against four files of xHCI98's `src/` (its `makefile`, `route.c` and `qual.h`, `test/run-host-tests.cmd`):

- `src/xhci_version.h`, for `XHCI_VER_STR`, the version the tool prints (`qual.h`, `TOOL_VERSION`). That header is xHCI98's package version with its release date and the list of xHCI98's files that read it, and is not in `candidate/xhci98`. **Adopted for the work:** `rdcuqual/rdcu_version.h` is written new, in the form of rdc-usb-windows's `src/include/rdcu_version.h` (`#define` lines and comments only), defining `XHCI_VER_STR` as `"0.1.0.0"`, the number rdc-usb-windows's package carries; the number is question 52. `qual.h`'s include becomes `"rdcu_version.h"` by a path rule.
- `src/xhci_pirq.c`, `src/xhci_pirq.h` and `src/xhci_compat.h`: the Intel PCH interrupt routing quirk's pure half, which the tool's routing report (`route.c`) shares with the driver, built with `XHCI_HOST_TEST` and no kit (xHCI98's `makefile`: "the routing report shares the driver's reviewed-pair table"). The three are in `candidate/xhci98/`, where other work changes the candidate (rdc-usb-windows's roadmap task 2.11, Phase 4 here).

The choice for the second, and its options:

- **(a) Read from `candidate/xhci98/` where they are, never written by this work (adopted for the work).** `route.c`'s include and the `makefile`'s two rules name `../candidate/xhci98/` in place of `../src/`, and `run-host-tests.cmd` names `..\..\candidate\xhci98\xhci_pirq.c`; nothing of `candidate/xhci98` is copied or edited. Why: the routing report states what the driver will do on the machine, and the driver (rdc-usb-windows's `src/wdm`) is built from `candidate/xhci98`; a copy would let the two tables part without a check noticing. `AGENTS.md` keeps one copy of xHCI98's core ("There is one copy, adapted in place"). The cost: a change of `candidate/xhci98/xhci_pirq.*` or `xhci_compat.h` (Phase 4 moves them into `src/xhci` and `src/common` behind the contract) must keep RDCUQUAL building, and the change's author sees it, since RDCUQUAL's build and its suite `test_route` are steps of `scripts/build.ps1` (section 5). Today the three are, code token for code token, xHCI98's (`strip_compare.py`: 0 differences; only their comments were rewritten), so the tool's table is xHCI98's.
- (b) A copy in `rdcuqual/`, with a note of where it came from: the tool stays as xHCI98 built it whatever the candidate becomes, but the two tables can part silently, and there are two copies of a file `AGENTS.md` keeps one of.
- (c) A copy compared with `candidate/xhci98` by a check: (b) with the parting caught; a second copy kept for no gain over (a).

## 4. What the arrival may change

The rules of `candidate/xhci98`'s arrival (`AGENTS.md`, "What that arrival may change"), applied here; nothing else:

1. **Paths and line endings** (task 7.1, the first commit): LF to CRLF; the path rules of section 3 (`../src/xhci_version.h` to `rdcu_version.h`, `../src/` to `../candidate/xhci98/` in an include and in the `makefile`, `..\..\src\` to `..\..\candidate\xhci98\` in `run-host-tests.cmd`). The program builds and its tests pass at this step with its own names (`XHCIQUAL.EXE`).
2. **The names** (task 7.3, its own commit), by a rename map of its own, `scripts/arrival/renames-rdcuqual.json` (not the single map `renames.json`, which rdc-usb-windows reads too, so that no row of this tool's reaches the other arrivals): the program's name `XHCIQUAL` and `xhciqual` become `RDCUQUAL` and `rdcuqual` wherever code or printed text names it (the output `rdcuqual.exe` and its map `rdcuqual.map`, the usage and banner lines, the default log `RDCUQUAL.LOG`, the batch files' commands and messages); the driver's file `xhci98.sys` becomes `rdcuxhci.sys` and the driver's name `xhci98` becomes `rdcuxhci` in printed text, the decided file name (rdc-usb-windows's record 0001, section 6.1); the settings it names in printed text (`XhciAccept096`, `XhciInterruptMode`, `XhciPollIdleMs` and the fifteen quirk settings of its quirk table, `XhciMsiAvoid` to `XhciAmdSuspendBitClear`) and the helper `xhcihlpr.sys` take the names `renames.json` decides for them (`RdcUsbXhciAccept096`, `RdcUsbInterruptMode`, `rdcuhlpr.sys` and so on), each a row of the map copied from that file's, in C strings only. The suites' expected lines follow by the same rows. The wording is approved (question 51); section 8 lists the changes.
3. **Text that cites xHCI98's own work:** a comment that cites xHCI98's tasks, design records, issues, runs, releases, owner's notes, files or dates is rewritten or removed, keeping the technical reason ("Rewrite on arrival"); a printed line that does is reworded the same way, as an entry of `scripts/arrival/permitted-rdcuqual.json` with its reason (one so far: `mmiodiag.c`'s PSI warning ends "(issue 11)", xHCI98's issue number, and its suite expects that line).

The arrival check compares the rest: each arrived file with its source, comments removed, the path rules, the map and the listed differences applied, token for token in a C file and line for line in a script, the text it prints included (`scripts/arrival/strip_compare.py`, with the plan `scripts/arrival/rdcuqual.json`). For files whose comments that check did not know, the plan gives each its comment syntax (`comment_syntax`: `make` for the `makefile`, `asm` for the two assembly files, `powershell` for the batch-file guard), read conservatively by `arrival_map.comment_lines`: in Open Watcom's wmake, the arrived makefile's dialect, a line that starts with `#` and is neither the continuation of a logical line (`&` or a backslash at the end of the line before) nor in an inline file (`<<`) or a `define` body; in the assembly files a `;` line outside a `COMMENT` block and not a continuation; in PowerShell a line that starts outside every string (`'...'`, `"..."`, here-strings) and block comment (`<# ... #>`, opened anywhere a token may start) with `#`, but `#requires`; every other line, a block comment's included, stays compared, and a construct left open fails the file; and the plan lists `rdcu_version.h` as written new (`new_files`), so that no file of the folder escapes the check. Both are opt-in keys of a plan, added to `strip_compare.py` and `apply_renames.py` with self-test cases; no other plan uses them, and the checks of `candidate/xhci98`, `candidate/usbnt`, `src/` and `tests/harness` read the same as before (0 differences).

## 5. How it is built

With its own toolchain (`AGENTS.md`): Open Watcom 2's `wcc386` and `wasm`, `wmake` and `wlink` with DOS/32A as the stub, by its own `build.cmd`, which first runs the batch-file guard and the seven host suites (`test/run-host-tests.cmd`, Open Watcom's NT target), then the `makefile`. The kit is the one `WATCOM` names, the same variable `scripts/build-usb.ps1` reads; `build.cmd`'s default `C:\WATCOM` applies when it is not set.

`scripts/build-rdcuqual.ps1` (written new) runs it from a fresh clone: it copies `rdcuqual/` and the three files of `candidate/xhci98/` that it reads into `out/rdcuqual/` in the same relative places, runs `build.cmd` there with `WATCOM` set, fails when `build.cmd` fails or `RDCUQUAL.EXE` is not made, and reports its size. The build is made outside the tree because `build.cmd` writes its objects, map and program beside its sources, and the arrival check fails a file in `rdcuqual/` that is not in its manifest. `scripts/build.ps1` runs it as a step of its own after the identifier lengths, and the arrival check of `rdcuqual/` beside the other arrival checks. The rule check reads only `src/`, so `rdcuqual/` does not reach it; the text check reads every tracked file, `rdcuqual/` included.

The program's stub is the kit's `binw/dos32a.exe` (DOS/32A, part of Open Watcom), which `wlink` embeds as the program's first part (xHCI98's `makefile`, `system dos32a`); it is a toolchain component, recorded in `docs/build-and-test.md` with the kit, not tracked here.

## 6. Provenance

`docs/legal-provenance.md`, "Code that has arrived", gains a row for `rdcuqual/*` (the 37 files, one row each in `rdcuqual/ARRIVAL.tsv`; xHCI98 3.6.0.0 at the commit above, `LICENSE` GPL-2.0-or-later; whether any arrived file carries a notice of its own, as the manifest's `notices_in_source` column reads it); `rdcuqual/rdcu_version.h` and `rdcuqual/README.md` are written new and are not arrived files.

## 7. Its outputs and limits (task 7.4)

The outputs as its documents state them (its `README.md` at the commit above, "Exit codes" and "Logging", and `main.c`'s usage text): exit 0, every actively tested controller met its criteria; 1, at least one not qualified, or any read-only run; 2, a usage error, no selected controller, or the refusal under Windows or Windows NT; 3, no controller failed and at least one qualified with caveats; 4, `--log-stamp` refused; no log unless `--log` or `--log-stamp` is given; `--serial` mirrors the output to COM1.

The limits its documents state are recorded in `docs/issues/` as one known issue, with the places that state each; the ones a QEMU reading cannot reach are named again in the test record. They are limits of the program as it arrives, not defects found here; none is changed by this record.

## 8. The approved user-visible strings (question 51)

Made by the map of section 4, item 2, and the one listed difference:

| Where | xHCI98's text | Approved text |
|---|---|---|
| Program and map names (`makefile`, batch files, `build.cmd`) | `XHCIQUAL.EXE`, `xhciqual.exe`, `xhciqual.map` | `RDCUQUAL.EXE`, `rdcuqual.exe`, `rdcuqual.map` |
| Banner, usage and help lines (`main.c`), refusals (`edd.c`, `main.c`) | `XHCIQUAL %s - ...`, `usage: XHCIQUAL ...`, `XHCIQUAL --edd refused: ...` | `RDCUQUAL` in each |
| Default log (`main.c`) | `XHCIQUAL.LOG` | `RDCUQUAL.LOG` |
| The driver named in verdicts and caveats (`main.c`, `verdict.c`, batch files) | `xhci98.sys polls it` and the like | `rdcuxhci.sys polls it` |
| The driver named in quirk and capability notes (`quirks.c`, `report.c`) | `xhci98 does not upload firmware`, `below xhci98's floor`, `xhci98 drives it with XhciAccept096` | `rdcuxhci ...`, `RdcUsbXhciAccept096` |
| Settings and the helper named in caveats and the quirk table (`verdict.c`, `quirks.c`) | `Set XhciInterruptMode to 2`, `XhciPollIdleMs`, `32-bit with the xhcihlpr.sys helper`, `XhciMsiAvoid (Linux XHCI_BROKEN_MSI)` and the other quirk settings | `RdcUsbInterruptMode`, `RdcUsbPollIdleMs`, `rdcuhlpr.sys`, `RdcUsbXhciMsiAvoid` and the others, as `renames.json` names them |
| PSI warning (`mmiodiag.c`) | `... cannot decode it (issue 11)` | `... cannot decode it (not rdcuxhci.sys)`, the fact its `hardware-testing.md` states of the driver since its 2.2.0.0 (it reads such an ID by its default meaning), short enough to keep the line within 80 columns; the suite's check label "the issue 11 warning" becomes "the PSI table warning" |
| Batch files' names | `1PROBE.BAT` ... `QUALREP.BAT` | Unchanged |
| Version printed | xHCI98's `3.6.0.0` | `0.1.0.0` (question 52) |

## 9. Questions for the maintainers

Each is entered in `docs/roadmap.md`, "Open questions", under the number given here. All six are decided ("Decided", above).

- **50. The folder's name.** (a) `rdcuqual/` (proposed, as `AGENTS.md` and `README.md` already name it); (b) `qual/`; (c) another name. `tools/` is git-ignored here (`.gitignore`, kits and local tools), so it is not offered.
- **51. The user-visible strings** (section 8). (a) The drafts as made; (b) only the program's own name changed, every other line as xHCI98 printed it (the driver named `xhci98.sys`, the setting `XhciAccept096`, "(issue 11)"); (c) other wording, row by row.
- **52. The version RDCUQUAL prints.** (a) `0.1.0.0`, rdc-usb-windows's package number, in `rdcuqual/rdcu_version.h` (adopted for the work); (b) a number of its own; (c) xHCI98's `3.6.0.0`, the release it came from.
- **53. The routing quirk's files** (section 3). (a) Read from `candidate/xhci98/` where they are, its later changes made to keep RDCUQUAL building (adopted for the work); (b) a copy in `rdcuqual/` with a note; (c) a copy compared with the candidate by a check.
- **54. The tool's documents.** (a) `README.md` and `hardware-testing.md` carried, their citations of xHCI98's work and their dates rewritten, the driver and tool named as in section 8; (b) `rdcuqual/README.md` as written new here, and the field guide (`hardware-testing.md`) carried rewritten later, before a download carries RDCUQUAL (adopted for the work); (c) neither carried; this repository's own pages written when needed.
- **55. The QEMU readings and the exit-code check** (section 2). (a) Ported: the QEMU matrix and the batch-file runs made to boot this project's MS-DOS 6.22 guest, and `check-build-exit-codes.ps1` carried; (b) left out, the readings made by hand and recorded in `docs/testing/` as each is made (adopted for the work); (c) the matrix ported, the Windows 98 batch runs and the exit-code check left out.

## 10. How it is tested

- `build.cmd`'s own steps through `scripts/build-rdcuqual.ps1`: the batch-file guard, the seven host suites (`test_mmiodiag`, `test_verdict`, `test_route`, `test_sysinfo`, `test_stamp`, `test_edd`, `test_quirks`) and the program's build, each with its figures, at the arrival as it stands and again after the names.
- The arrival check of `rdcuqual/` (0 differences), with the new keys' self-test cases, and the other arrival checks unchanged.
- `scripts/build.ps1` whole, with the two new steps.
- One run of `RDCUQUAL.EXE` on an MS-DOS 6.22 guest in QEMU with `qemu-xhci`, an emulator reading, single, recorded in `docs/testing/` with the command lines, what it printed and its exit code; what QEMU cannot reach (its own documents' list) is stated there and not read.


## Private paired USB3 reading

For task 7.2's paired-port qualification reading, prepare a disposable
RDCUQUAL build with scripts/build-rdcuqual.ps1 -FixtureUsb3, which calls
tests/fixtures/rdcuqual-usb3.py on the build copy. The private
C6 and C8 include paired USB3 ports. The qmodel-c controller has both
protocol groups, a shared slot type of zero, and a connected SuperSpeed
companion with PP set at reset. Record PP clearing and returning and
the resulting CCS value. This is evidence of the power-bit transition.
Run build.cmd in the fixture copy, including the report host suite with
its fixture label. The regular build and the arrived sources keep the
USB2-only qualification described above.
