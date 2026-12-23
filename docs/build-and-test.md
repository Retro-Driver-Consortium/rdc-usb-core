# Build and test

Toolchains, how to build, the checks a change must pass, and how tests are run (roadmap tasks 0.2 to 0.6, 0.9, 6.1, 6.2 and 6.4).

One command runs everything the build host can run: the checks' self-tests, the text, rule, lists, package version and kit fallback checks, the folders' step, the host tests, the compiles on the four toolchains, the contract's compiles, the identifier lengths, RDCUQUAL's build, the VxD helpers' compile check, the arrival hash check, and the VxD waits' test images, stopping at the first failure:

```
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1
```

It ends with `BUILD PASSED` and exit 0, or with `ERROR: <step> failed (exit N). The build stops here.` and that exit code. What was read when it was run is in `docs/testing/build-checks.md`.

## The toolchains

The cores build, as 32-bit flat code on x86 and as native 64-bit code for amd64, with four toolchains (design record 0002, section 7; maintainers: "MSVC 6.0 + NT 4.0 DDK"): MSVC 6.0 with the Windows 2000 DDK, MSVC 6.0 with the NT 4.0 DDK, WDK 7.1 for amd64, and Open Watcom 2 at its pinned snapshot. These are the files rdc-usb-windows records in its `docs/build-and-test.md` and `tools/README.md`, the same files by the same SHA-256; each SHA-256 was computed with `sha256sum` over the maintainers' copy, and each version was read from the file or what it unpacks to (the compiler's banner; `inc/ntverp.h` of the Windows 2000 DDK; `inc/api/ntverp.h` of WDK 7.1; `ddk/inc/NTVERP.H` and the volume label of the NT 4.0 DDK image).

| Toolchain | File | Version | Size (bytes) | SHA-256 | Source |
|---|---|---|---|---|---|
| MSVC 6.0, the compiler of both DDK builds and of the host tests | `MSVC600.zip` | Visual C++ 6.0, `cl` 12.00.8804 | 47,050,976 | `a4c46a05039cc8f512043728c8132a830a04ffd68d6f038df100413ae6c21061` | https://github.com/itsmattkc/MSVC600 |
| The Windows 2000 DDK, with MSVC 6.0 | `WIN2KDDK.EXE` | Windows 2000 DDK, 5.00.2195 | 68,905,688 | `e81728f182a278fc749abe32a366ae6726f15ca5f2c9e43912672707a4df2213` | The repository https://github.com/KunYi/WDK_DDKArchive, from that repository's releases page |
| The NT 4.0 DDK, with MSVC 6.0 | `ddk/winnt40-ddk-4.00.1381.iso` | Windows NT 4.0 DDK, 4.00.1381 (volume `WINNT40_DDK`) | 164,300,800 | `1a4cf124c834c0138da13e19b98838abe50f59079219d6c55f9371cdd2d7ee17` | The maintainers' own media; no Microsoft download established |
| WDK 7.1, amd64 | `GRMWDK_EN_7600_1.ISO` | WDK 7.1.0, 7600.16385 | 649,877,504 | `5edc723b50ea28a070cad361dd0927df402b7a861a036bbcf11d27ebba77657d` | https://www.microsoft.com/en-us/download/details.aspx?id=11800 ("Windows Driver Kit Version 7.1.0") |
| Open Watcom 2, the compiler of the DOS and VxD hosts and of the host tests | `open-watcom-2_0-c-win-x64.exe`, the Windows x64 installer | The build made from commit `384387dcd4e58e7ad0f447fc2d89678274f1e810` of open-watcom-v2; each tool reports "Version 2.0 beta" and "(64-bit)" | 128,145,854 | `d4e496c593ef2acbc54d1eaeb31b31d9c62f86e39a09e61ada411ef34feaa01a` (as the releases page publishes it) | https://github.com/open-watcom/open-watcom-v2, the build made from that commit, from that repository's releases page |

The VxD helpers of `hostlib/vxd` (design record 0035) add NASM, the assembler rdc-usb-windows and rdc-usb-dos build their VxDs with (question 74: "Added to `docs/build-and-test.md` with the version and hash rdc-usb-windows records", decided under the maintainers' standing instruction):

| Toolchain | File | Version | Size (bytes) | SHA-256 | Source |
|---|---|---|---|---|---|
| NASM, the assembler of the VxD helpers' compile check and of their switch's host test (design record 0035, question 74) | `nasm-3.02-win64`, the folder the archive was extracted into (the archive is not kept), its `nasm.exe` | NASM 3.02 (`nasm -v`: "NASM version 3.02") | Not recorded | `161d0bfaff53c2f9e9f3e69fd0672323ebabafd1268976a5cec11be92a19aee7`, of the archive, as rdc-usb-windows's `tools/README.md` records it; the `nasm.exe` the build was read with: `04ec2385879f7e1c45dbe76c4020970555de48eeb97c23f59620ede061328f51` | https://www.nasm.us/pub/nasm/releasebuilds/3.02/win64/, as rdc-usb-windows's `tools/README.md` names it, to be confirmed against the download |

The Windows 3.0 and 3.1 DDKs are read by `scripts/vxdh-services.py kits` (the check of `hostlib/vxd/services.txt`'s numbers, run by hand with its test record, not by the build): the Windows 3.1 DDK's `386/INCLUDE/VMM.INC` and `VTD.INC`, and the Windows 3.0 DDK's first virtual device disk's `INCLUDE/VMM.INC` and `VTD.INC` expanded from its compressed files, each held by the script to its SHA-256; how each kit was read is rdc-usb-dos's record 0010's.

**Open Watcom 2's pinned snapshot** (maintainers: "The installed snapshot"; "I used this build of open watcom"): the build of https://github.com/open-watcom/open-watcom-v2 made from commit `384387dcd4e58e7ad0f447fc2d89678274f1e810`. Its other release files: `open-watcom-2_0-c-win-x86.exe`, 127,958,462 bytes, `d9d9a8478c5aa1136dc6949e3fde205d7e41c083f8d98abea9df01c3f21ea851`, the Windows x86 installer; `ow-snapshot.tar.xz`, 150,225,124 bytes, `89e90b7544cf3ea4a38124ec4c104a5027f31101405d7115c3f833daa465bb48`, the snapshot as an archive. Which installer the maintainers ran is not stated; the installed tree has `binnt64`, which fits the x64 one. An installed tree cannot be hashed as one file, so the snapshot is identified also by four of its files, paths from the install folder:

| File | What it is | Size (bytes) | SHA-256 |
|---|---|---|---|
| `binnt64/wcc386.exe` | Open Watcom C x86 32-bit Optimizing Compiler, Version 2.0 beta (64-bit) | 118,272 | `593d8963a93e544fa60b45b4f2138e5cdb17fc0039c2024cfee0fc0f5894c9d9` |
| `binnt64/wcc.exe` | Open Watcom C x86 16-bit Optimizing Compiler, Version 2.0 beta (64-bit) | 118,272 | `35936e76d3320649e316c1978aace0537e353aa55a3b1d22d5628f3de60fd595` |
| `binnt64/wlink.exe` | Open Watcom Linker Version 2.0 beta (64-bit) | 203,776 | `6a369145ad66069691dd01a7fae45e44223d030fbf8597cbc7d22dde9f7bf50d` |
| `binnt64/wasm.exe` | Open Watcom x86 Assembler Version 2.0 beta (64-bit) | 401,408 | `19f9d643c21fcd0e8702f4c1dc06622c835fe2c335695fb5f3760b8bf3596c63` |

Own-lineage arrivals are identified by snapshot name and each arrived file's SHA-256 and Git blob ID (maintainers: "Snapshot + hashes everywhere"). Third-party provenance retains its existing source pins (`AGENTS.md`, "Dates, and how a source is named").

**The host compiler of the tests** (task 0.6): the host tests of `tests/host` are console programs for the build host, built with MSVC 6.0 (`cl`, x86) and with Open Watcom 2's `wcl386 -bt=nt`, each with its own C library (a host test is not core code). The compile-only checks of `tests/compile` use the four toolchains above.

**Beside the toolchains**, nothing installed for them: Windows PowerShell 5.1, which ships with Windows; git; and Python 3 on `PATH` (the Microsoft Store's `python.exe` alias does not count), standard library only. The build was read with Python 3.14.4 (`python --version`).

### Unpacking each, and naming it to the build

No toolchain is tracked. Each is named by an environment variable; when the variable is not set, the scripts look in this repository's git-ignored `tools/` folder, where a kit may be linked (a junction or a copy) under the name each row gives. A variable that is set wins, and a kit found by neither fails the step that needs it. `scripts/check-kits.ps1` fails any script that reads one of these variables with no such fallback. No path given may hold a space.

| Variable | Names | How it is made from its file |
|---|---|---|
| `RDCU_MSVC6` | MSVC 6.0's root, holding `VC98` and `Common` | `MSVC600.zip` unpacked as it stands; `cl.exe` runs from `VC98/BIN` once `Common/MSDev98/Bin` (which holds `MSPDB60.DLL`) is on `PATH`, which the scripts arrange. No setup program is run. If unset, under `tools/MSVC600` or `tools/msvc6` |
| `RDCU_W2KDDK` | The Windows 2000 DDK's root, holding `inc/ddk` and `inc` | `WIN2KDDK.EXE` is a cabinet self-extractor; its cabinets extracted into one folder. No installer is run. If unset, under `tools/ntddk` |
| `RDCU_NT4DDK` | The NT 4.0 DDK's `ddk` folder, holding `inc` | The image's `ddk` folder extracted with 7-Zip. If unset, under `tools/nt4ddk` (the `ddk` folder) |
| `RDCU_WDK71` | WDK 7.1's root, holding `bin/x86/amd64`, `inc/ddk`, `inc/api` and `inc/crt` | The image's payload MSIs laid out with `msiexec /a <msi> TARGETDIR=<folder>`, an administrative install, which registers nothing. If unset, under `tools/WinDDK71` |
| `WATCOM` | Open Watcom 2's install folder, holding `binnt64` (or `binnt`) and `h` | The installer run; its four files checked against the table above. If unset, under `tools/watcom` |
| `RDCU_NASM` | The path of `nasm.exe` (the name rdc-usb-windows's build reads) | The archive extracted as it stands; no installer. If unset, under `tools/nasm/nasm.exe` |
| `RDCU_WIN31DDK` | The Windows 3.1 DDK's root, holding `WIN31/DDK/386/INCLUDE` (its `VMM.INC`, `VTD.INC` and `VPICD.INC`, which `scripts/build-vxdwait.ps1` holds to their SHA-256) | The kit's files extracted as they stand. If unset, under `tools/win31ddk` |

The scripts give each compiler its own `PATH`, `INCLUDE` and `LIB` for the call and put them back after; nothing machine-wide is changed.

`tests/test-dos-units.py` (the `test_dos_units` step of `scripts/test-usb.ps1`) compiles the DOS inventory with every kit in the table, so a gate run needs `RDCU_MSVC6`, `RDCU_NT4DDK`, `RDCU_W2KDDK`, `RDCU_WDK71` and `WATCOM` all set. A kit that is not set is reported as not identifying an installed kit and the step fails. On the maintainers' build host the kits are the extracted folders in the scratch kits folder (`MSVC600`, `ntddk` for the Windows 2000 DDK, `WinDDK71`, `watcom`) and the NT 4.0 DDK's `ddk` folder in its own extraction folder beside them.

The four queue mutation scripts (`tests/test-queue-shared-mutations.py`, `-ohci-`, `-uhci-` and `-ehci-`) give each nested suite build 600 seconds. `RDCU_QUEUE_TEST_TIMEOUT` (seconds) changes the limit on a slower host.

The five scripts of the interim seam's altered copies (`tests/test-common-seam-mutations.py`, `-uhci-`, `-ohci-`, `-ehcia-` and `-ehcib-`; [seam-altered-copies.md](testing/seam-altered-copies.md)) take over an hour together, so `scripts/test-usb.ps1` runs each with `--anchors` alone, which fails when a line a copy alters is no longer found once in the tree. Run the scripts themselves, with `RDCU_MSVC6` and `WATCOM` set, after a change to `src/common`, `src/uhci`, `src/ohci` or `src/ehci` or to the suites they name.

### Arrival manifests

The arrival check reads the manifests and working files in this tree.
No public upstream commit is pinned for own-lineage arrivals (maintainers: "Snapshot + hashes everywhere").

## From a fresh clone

1. Fetch each toolchain's file, check its SHA-256 (`certutil -hashfile <file> SHA256`, or `sha256sum`), and unpack it as the table above says; install Open Watcom 2 and check its four files.
2. Set `RDCU_MSVC6`, `RDCU_W2KDDK`, `RDCU_NT4DDK`, `RDCU_WDK71`, `WATCOM`, `RDCU_NASM` and `RDCU_WIN31DDK`.
3. Clone to a path without a space, check out with CRLF line endings (`.gitattributes` asks for them), and run `scripts\build.ps1`.

Each step of the build is a script that also runs on its own (`scripts/README.md`).

## The build

`scripts/build.ps1`, in order; each step runs in a process of its own and its exit code is the verdict:

1. **The checks' self-tests** exercise the package version, rule, embedding, shared text comparison, sizes, object comparison, services and kit checks, and run `tests/test-checks.ps1`. `-SkipSelfTests` is for scratch-tree build runs and is reported at the beginning and end of the build.
2. **The text check**, `scripts/check-text.ps1`.
3. **The source checks**, in this order.

   - The rule check, `scripts/check-rules.py`.
   - The lists check, `scripts/check-lists.ps1`.
   - The package version check, `python -B scripts/check-version.py`. A mismatch stops the build before the kit fallback check.
   - The kit fallback check, `scripts/check-kits.ps1`. The lists lint runs next and reports warnings.
4. **The folders step** checks that each file under `src/` is a build unit, a header, a README or `src/ARRIVAL-xhci98.tsv`.
5. **The host tests**, `scripts/test-usb.ps1`, with MSVC 6.0 and Open Watcom 2 (task 0.5); the VxD helpers' tests link their switch, `hostlib/vxd/rdcvswt.asm`, which NASM assembles first for the build host. A compiler, linker, assembler or manifest resource tool warning fails the build, including warnings from CVTRES (records 0091 and 0092). To exercise the gate with either compiler, run `scripts/test-usb.ps1 -WarningFixture -Compiler msvc6` or use `-Compiler ow`. Expect a diagnostic and exit 1.
6. **The compiles and the link**, `scripts/build-usb.ps1`: each file under `src/` compiled alone with each of the four toolchains, then every object of each toolchain linked into one image with no entry and no library, any unresolved name outside the host contract's services (`rdcuhost.h`'s `RdcuSvc` names, which `src/common/rdcukept.c` asks, design record 0038) and `RdcuCoreList`, which `src/common/rdcufront.c` reads and an image defines, a failure (task 6.2; design record 0008, section 7). The check of `usbhsvc.h`, `tests/compile/hsvc_contract.c`, is linked alone beside it, any unresolved name that is not an `RdcuSvc` name a failure (design record 0056). A third link is the xHCI core on the contract: every object of `src/xhci` with the adapter's two units (`xhci_adapt.c`, `xhci_adapt_dev.c`, which the first link leaves out), the first link's objects of `src/common` and the image's list `tests/compile/xhci_image.c` (`RdcuCoreList` with `RdcuCoreXhci`), any unresolved name that is not an `RdcuSvc` name, or none at all, a failure (design record 0061, step 5). In each of the three links names are compared with case, and a link error other than an unresolved name (a name defined twice, which Open Watcom's linker reports as warning W1027) is a failure too.
7. **The contract's compile-only checks**, `tests/compile/build-contract.ps1` (design record 0006).
8. **The identifier lengths**, `scripts/check-idlen.ps1` (task 6.4).
9. **RDCUQUAL's build**, `scripts/build-rdcuqual.ps1` (task 7.2, design record 0028, section 5): `rdcuqual/build.cmd`, the program's own build as it arrived from xHCI98, run with Open Watcom 2 in a copy of `rdcuqual/` and of the routing quirk's three files it reads (`xhci_pirq.c`, `xhci_pirq.h` and `xhci_types.h` of `src/xhci/`), under `out/rdcuqual-build` (since `build.cmd` writes beside its sources): its batch-file guard, its seven host suites (built for the build host with `wcl386 -bt=nt`) and the DOS program, `rdcuqual.exe`, with the DOS/32A extender of the same install as its stub. Besides the four files of the table above it uses `binnt64/wmake.exe`, `binnt64/wcl386.exe` and `binw/dos32a.exe` of the same install, whose sizes and hashes the record of its first reading gives (`docs/testing/rdcuqual-first-reading.md`).
9a. **The VxD helpers' compile check**, `scripts/build-vxdh.ps1` (design record 0035, section 6): every file under `hostlib/` built by a step (a `README.md`, `services.txt`, or a `.c`, `.h` or `.asm` file of `hostlib/vxd`), each C file compiled alone by Open Watcom 2 with rdc-usb-windows's VxD options, warnings as errors, and each assembly file assembled by NASM against an include of placeholder numbers made from `services.txt`, both as a Windows 95 host builds them and with `RDCV_WIN3`.
10. **The arrival hash check**, `scripts/refresh-arrival-sha.ps1 -Check`, verifies the working-file SHA-256 and Git blob ID in each arrival manifest, including files assembled from source ranges.
11. **The VxD waits' test images**, `scripts/build-vxdwait.ps1` (design record 0035, section 13), use the local `scripts/fixvxd.py` after linking. Outputs are `out/vxdwait/RDCVWT.386`, `RDCVWS.386` and `RDCVWN.386`, with their sizes and SHA-256 in `out/vxdwait/images.txt`. Task 8.5 uses these images for guest readings.

The steps that read source alone come before any toolchain, so a fault there costs no compile. Objects, logs and test programs go under `out/`, which git ignores.

## The checks

- **The text check** (task 0.3; `AGENTS.md`, "Commits and tracked text"): every file git tracks, and every file not yet added that `.gitignore` does not exclude, is ASCII with CRLF line endings, with no byte of 0x80 or above and no control byte other than TAB, CR and LF. Each fault is named with its file, offset, line and column. Its detector's cases run in memory on every run before any file is read. The approach is rdc-usb-windows's text check, written again here.
- **The rule check** (task 0.4; `AGENTS.md`, "The rule that defines this repository"), over every `.c` and `.h` file under `src/`, read as C tokens with comments and string literals taken out (`scripts/arrival/ctok.py`):
  - `#include <...>` is a fault, every such header being a kit's or a compiler's, unless `scripts/rules/exceptions.txt` lists it for that file; `#include "..."` must name, by its bare name, a file in the including file's own folder or in `src/include`, so that nothing reaches another controller's folder.
  - Every identifier is looked up in `scripts/rules/os-names.txt`, the list of names the check looks for, kept beside it: the NT kernel and HAL (by prefix, as `Ke*`), NT's kit-only types, Win32, the Windows 9x VMM and VxD services, DOS, BIOS and DPMI calls, port I/O and processor intrinsics, and the C runtime library. A function is a fault where it is called (so a local pointer named `free`, as `src/common/usbhub.c` has, is not), a type wherever it stands.
  - A function defined with external linkage in one controller folder (`src/uhci`, `src/ohci`, `src/ehci`, `src/xhci`, `src/usb4`) and named in another is a fault: what two controllers share goes to `src/common`.
  - A folder under `src/` the check does not place is a fault.
  - Each entry of `exceptions.txt` is `listed` (agreed by a maintainer) or `pending` (until a question is answered, printed by every run); an entry no file needs is a fault. One is pending: `src/include/usbhsvc.h`, its reason reworded at record 0056, step 11 (question 510); `usbos.h`'s entry went with the file.
- **The package version check** (design record 0084) reads the version from `rdcuqual/rdcu_version.h` and checks that RDCUQUAL's banners pass it through `TOOL_VERSION`. It compares any checked-in resource and INF version stamps with the header. Run `python -B scripts/check-version.py --self-test` to exercise matching stamps, stale and missing banners, and mismatched version fields.
- **The suite coverage**: every `.c` file under `src/` is exercised by a host suite, named in a source list of `scripts/test-usb.ps1` or `tests/xhci98/run-host-tests.cmd` or included by a test source the two scripts register, a test file no runner registers not read. A unit no suite exercises is listed in `scripts/rules/untested-units.txt` with its reason, and an entry that has become unnecessary is a fault. `scripts/check-suite-coverage.py` reads the two scripts with their comments removed (the PowerShell script's as PowerShell's own parser finds them, a built-in scanner standing in only where PowerShell is not on PATH, a script PowerShell rejects an error, and a here-string text rather than a source list; the batch file's a `rem` where a command starts, after `&`, `&&`, `|`, `||` or `(` as well as at a line's start, and a `::` line). An include is resolved to the file next to the including one first, as the compiler does, and a bare file name only when no folder is given. The check reads the script's quoted source lists; a table or variable the script builds and never uses is not told from one it does (a reviewer reads the script) and their generated lists expanded, so a mention in a comment is not coverage; `tests/test-suite-coverage.py` runs its planted cases and this tree's own coverage.
- **The identifier lengths** (task 6.4; design record 0002, section 7): for each length of a ladder from 31 to 1,024, a probe defines two external functions whose names differ only in the last character, compiled and linked as the core is, with MSVC 6.0 (x86, `-Gz`), WDK 7.1 (amd64) and Open Watcom 2 (`wcc386`); a toolchain keeps a length when it compiles with no warning, both names stand whole in the object, and the link succeeds. The check fails if a toolchain keeps fewer characters than the longest identifier in the code under `src/`. The readings are in `docs/testing/build-checks.md`.
- **The embedding check** (task 0.9), below; the build runs its self-test.

## The host tests

`scripts/test-usb.ps1` builds each test of `tests/host`, and the connection manager's suites of `tests/xhci98` (task 5.5), with MSVC 6.0 and Open Watcom 2 and runs it; a test that does not build, or exits other than 0, fails the step and so the build (`tests/host/README.md`). `tests/test-checks.ps1` shows the stop: in a scratch copy of the tree it plants each of these and sees the build stop at its own step with a non-zero exit, before the next step begins:

- a byte of 0x80 in `src/common/usbutil.c`: the text check;
- `#include <ntddk.h>` in `src/common/usbhub.c`, a call of `KeStallExecutionProcessor` in `src/common/usbutil.c`, and `#include "../ohci/hcohci.c"` in `src/ehci/hcehci.c`: the rule check;
- a literal version that overrides `TOOL_VERSION` in `rdcuqual/qual.h`: the package version check;
- a source file in `src/usb4`, which has no build step: the folders' step;
- a host test that fails on purpose (the scratch copy of `tests/host/test_format.c`, its `main` renamed and a `main` added that runs it and returns 1): the host tests;
- a stale arrival manifest row for `.gitignore`: the arrival hash check.

It also runs the text and rule checks on the scratch tree as it stands and sees them pass. The repository itself is not written; the scratch trees go under `-WorkDir` (default `%TEMP%`) and are removed.

**Not run by the build:** WINUSB 1.4's harness reduced to the controllers (`tests/harness`, run in QEMU by `tests/harness/run_harness.py`, which needs GCC and QEMU; `tests/harness/README.md`); `tests/host/tsyncrundown.py`, which needs GCC, POSIX threads and the sanitizers and runs on Linux (`tests/host/README.md`); xHCI98's suites as their own runner runs them (`tests/xhci98/run-host-tests.cmd`, MSVC 6.0 and WDK 7.1's amd64 compiler), the connection manager's seventeen among them run by the host tests' step too.

### Time limit of a test program

`scripts/test-usb.ps1` runs each host test program under a time limit, so a test that hangs cannot stall the run. The default is 120 seconds for one program; `-TestTimeout <seconds>` or `RDCU_TEST_TIMEOUT=<seconds>` in the environment sets another (the parameter wins; anything but a whole number of seconds from 1 to 2147483, 0 and a fraction included, is refused before any program runs). A program still running at the limit is killed with its child processes and reported as `FAILED, timed out after <n> s and killed`, whatever output it had written is shown (each stream split on its own, so a last line without a newline is not joined to the next stream), the lock beside its image is released as after any run, the run goes on with the next test, and the script exits 1 at the end. The limit covers the run of the program, not its build. The other scripts of this repository build or check; none of them runs a test program, so none has a limit.

### Reuse of test programs

While a change is iterated on, a host test is not built again when its inputs are unchanged. The reuse is for iteration only: a result that is recorded comes from a run that builds every test, `scripts/test-usb.ps1 -Rebuild` or `RDCU_REBUILD=1` in the environment, and `scripts/build.ps1`, the final check, sets `RDCU_REBUILD=1` for all its steps. A newly built program is a new file, which the build host may hold for minutes before it runs, and MSVC 6.0 and Open Watcom stamp the build time into every image, so a rebuild of an unchanged test costs that wait again.

So `scripts/test-usb.ps1` writes, beside each test image, a stamp: a SHA-256 over the bytes of the test's sources and of every file they include, whatever its name, followed through each file it includes in turn; a quoted include is looked for beside its includer, beside each file that encloses the includer (as MSVC looks), in the compiler's working folder, in the include folders and in the folders of every `*_INCLUDE` and of `INCLUDE`, an include in angle brackets in the working folder and those folders, and every file found in any of them is stamped, so the one the compiler takes is among them in either compiler's order (a quoted include found nowhere adds every file of the folders it was looked for in, the system folders aside); the bytes of every file in the compiler's folder and the toolchain's other folders on its `PATH` (its passes, linker, DLLs and configuration files), for Open Watcom also `binw` and everything under `lib386`; the bytes of every file in the folders of `LIB`; the compiler's path and working folder, the variables that steer the compiler and linker (`INCLUDE`, every `*_INCLUDE`, `LIB`, `LIBPATH`, `CL`, `_CL_`, `LINK`, `WATCOM`, `WCL`, `WCL386`, `WCC`, `WCC386`, `WLINK`, `FORCE`) and the command line. Every file is read again for every stamp; nothing is remembered between stamps.

A test gets no stamp, and is built every time, when what it reads cannot be known from that scan: an include of a macro (`#include NAME`); a preprocessor line the scanner does not read with confidence as an include (a comment between `#` and `include` or before the name, a trigraph or digraph for `#`, `#import`, `#include_next`, `#pragma include_alias`; line splices are joined first, as the preprocessor joins them); a response file (`@file`) or a forced include (`/FI`, `-fi=`) in the command line or in a variable that steers the compiler; a `FORCE` variable.

When the image and a stamp that matches are there, the test is not compiled or linked and the image is run, the output saying `reused (inputs unchanged)`; otherwise the test is built as before. The stamp holds the inputs' SHA-256, the image's and the build log's, and a reuse checks all three, so an image or log another build wrote since is not taken for this one. It is written only after a build that made the image, the compiler's exit code 0 and the image written after the build began, so an older image that a failed build could not replace is a failed build and is never stamped; it is written under a temporary name and renamed into place. An image whose stamp does not match is removed before the build.

The runner resolves a relative `-Out` against the PowerShell location.
Each compiler has a directory under that output and each suite has its own
subdirectory for compiler objects and generated inputs. The image, build log
and stamp stay in the compiler directory. A lock beside the image
(`<image>.lock`, opened for exclusive writing) protects the suite's files from
input generation through the reuse check, build, stamp and test execution.
The runner releases the handle it acquired. A nested acquisition of the same
image contends with that handle. The lock file persists after release and
holds an advisory PID for contention messages. Only the open writer
establishes ownership.

`scripts/test-testcache.ps1` checks reuse and lock behavior using a stand-in toolchain. With `-Compiler msvc6,ow` and the kits configured, it also runs selected host suites from a PowerShell location that differs from the process working directory. It checks the VxD build and reuse with a relative `-Out` and the separate objects of the two SMBIOS suites built with different defines. `tests/test-checks.ps1` selects MSVC 6.0 when `RDCU_MSVC6` is set and Open Watcom when `WATCOM` is set. Run the cases manually with `-Compiler` for kits available only through local tool discovery.

Test programs resolve relative `U4_TRACE` and optional capture paths against the runner's process working directory.

The reuse's limits, which a recorded run's rebuild does not have: includes are read by a scan of the text, not by preprocessing, so a file named by a construct the scanner does not model, beyond those that give no stamp, is not stamped (an include in a branch never taken is stamped all the same: a rebuild too many, never too few); a file the compiler or linker reads only through its own configuration, outside the folders hashed (a `wlink.lnk` that names another folder, a file named inside a configuration file), is not stamped; a comment before the `#` (`/* c */ #include X`) hides the directive from the scan; a relative include folder is resolved against the PowerShell location of the stamping script, even when the compiler runs in another; a toolchain or header changed while a test is being built may leave a stamp of the bytes read before the change; and every stamp reads the whole of the toolchain's and the libraries' folders, under a second each for MSVC 6.0 and Open Watcom.

## Embedding

rdc-usb-windows and rdc-usb-dos build the core from a sibling checkout (task 0.9):

- **The relative path:** `..\rdc-usb-core`, beside the embedding repository; each embedder's build takes another checkout by its own option (`-CoreDir`), as a worktree does.
- **The expected-commit record:** a text file in the embedding repository, one per part that builds against the core (rdc-usb-windows's `src/wdm/core.commit`, `src/nt/core.commit` and `src/vxd/core.commit`; rdc-usb-dos's `src/dos/core.commit`): comment lines starting with `#`, blank lines, and one other line, the full 40-digit commit of rdc-usb-core.
- **The check:** `scripts/check-embed.ps1`, run from the core's checkout:

  ```
  powershell -NoProfile -ExecutionPolicy Bypass -File ..\rdc-usb-core\scripts\check-embed.ps1 -Record src\nt\core.commit -Folders src/include,src/common,src/uhci,src/ohci,src/ehci,src/xhci
  ```

  It passes when the checkout's `HEAD` is the recorded commit, or, with `-Folders`, when the named folders at `HEAD` are the recorded commit's; it fails on a record that is not one 40-digit commit, on a checkout that lacks the recorded commit, and on any other `HEAD`. Changes in the checkout's working tree under those folders are a warning, not a failure: a build of them is not one of the recorded commit. `-CoreDir` names another checkout; by default it is the one the script is in. `-SelfTest` runs its nine cases on a scratch repository.

Each embedder's build holds its records to the same rule in its own scripts today; whether they call this check is their own change.
