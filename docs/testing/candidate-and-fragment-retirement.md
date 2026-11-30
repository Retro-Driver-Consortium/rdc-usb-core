# Candidate and fragment retirement

## Readings at commit `81270aaf`

Record 0085 was checked on the Windows build host at this commit. Record
0087 later retired the remaining checkout-based comparisons and expanded
the live manifest check to seven manifests.

The gatherer integrated 63 fragments into 15 files. Each output matched
the corresponding dry-run output. Eight duplicate design-index rows
were later removed. The retired candidate inventory contains 25 files, of which 23
came from WINUSB 1.4. The source bytes for all 23 matched the recorded
upstream Git blob IDs. The 25 final file hashes and blob IDs were checked
against the pre-removal files and the core Git objects.

- `scripts/check-lists.ps1` passed with 97 ticked tasks.
- `scripts/refresh-arrival-sha.ps1 -Check` passed for three live manifests
  and 202 rows. Its 30 self-test checks passed.
- `tests/test-checks.ps1` passed all 19 cases.
- `scripts/arrival/ranges.py --self-test` passed. Its comparisons of the
  HCD, CM, known-board route, message-mode test and Windows VxD helper maps
  each reported zero differences at their pinned source commits.
- `scripts/arrival/strip_compare.py` reported zero differences for 105
  source files, 60 xHCI98 host suite files and 37 RDCUQUAL files. RDCUQUAL
  used its own rename map. The xHCI98 rename map check also passed.
- `git diff --check` passed. The retired trees and tools were absent from
  the tracked file list. The remaining path references are historical,
  provenance citations or the rule for ignored local reference material.

The build with named xHCI98 and rdc-usb-windows checkouts passed on the retry
with the local NASM executable and `-SkipSelfTests`. The check self-tests
passed on the first invocation and `tests/test-checks.ps1` passed again
with NASM on the corrected path. The build ran all 318 native host test
programs across MSVC 6.0 and Open Watcom, and passed the four compiler
configurations, the pinned source checks and the three VxD wait image
builds. The seven C and assembly files edited for citations had identical
code tokens or instruction lines before and after the edits. No guest or
QEMU session was run.

## Candidate toolchain readings

The retired `candidate/usbnt/README.md` recorded the header evidence and
the following compile readings before the candidate tree was removed.

- **Code, after `#include <ntddk.h>` (source line 43):** `ULONG_PTR` is defined as `unsigned long` when `_BASETSD_H_` and `_WIN64` are both undefined. `usbos.h` line 46 typedefs `USB_UPTR` from `ULONG_PTR`, which the NT 4.0 DDK 4.00.1381 does not define: none of its headers names `ULONG_PTR` or `basetsd.h`. The Windows 2000 DDK's `inc/ntdef.h` (line 138) and WDK 7.1's `inc/api/ntdef.h` (line 178) include `basetsd.h` unconditionally, and it defines `_BASETSD_H_` (its lines 21-22 and 19-20) and, on x86, `ULONG_PTR` as `unsigned long` (lines 88 and 139). So the definition is taken only with the NT 4.0 DDK, is the type the later kits give a 32-bit build, and is never taken on a 64-bit build.

WINUSB 1.4's release build is the NT 4.0 DDK's `build` with Visual C++ 4.0 (`src/SOURCES`, `src/MAKEFILE`; its `README.md`, "Building from source"); its 1.1 to 1.3 binaries and its Windows 2000/XP build come from MinGW-w64 (`build/ntbuild.sh`, `build/wdmbuild.sh`). The compiler decided here for the NT driver is MSVC 6.0 with the NT 4.0 DDK (maintainers). Each translation unit was compiled on its own with MSVC 6.0 (`cl` 12.00.8804), with the NT 4.0 DDK's free x86 flags as `docs/testing` of rdc-usb-windows records them (`-c -W3 -Gz -Zp8 -Gy -Oxs -Oy -GF -Zl -GX-` and the `makefile.def` defines), single readings, nothing linked. With `usbos.h` as changed above:

| Unit | NT 4.0 DDK 4.00.1381 (`ddk\inc`) | Windows 2000 DDK 5.00.2195 (`inc\ddk`, `inc`) |
|---|---|---|
| `hcuhci.c` | compiles, no warning at `/W3` | compiles, no warning |
| `hcohci.c` | compiles, no warning | compiles, no warning |
| `hcehci.c` | compiles, no warning | compiles, no warning |
| `dmapool.c` | compiles, no warning | compiles, no warning |
| `usbutil.c` | compiles, no warning | compiles, no warning |
| `usbhub.c` | compiles, no warning | compiles, no warning |
| `usbcore.c` | does not compile: `nvmehp.h` not found (line 12) | the same |

As WINUSB 1.4's text stood, before the change, every unit failed against the NT 4.0 DDK at `usbos.h` 46 (C2061 on `USB_UPTR`); against the Windows 2000 DDK the six compiled as now. Beside these, read once with WDK 7.1's amd64 `cl` (`-c -W3 -Zl -GS- -D_AMD64_ -D_WIN64`, the kit's `inc\ddk`, `inc\api`, `inc\crt`; flags of this reading, not WINUSB 1.4's, whose amd64 build is MinGW's): the six compile with no warning, so the definition is not taken there. With `-DUSB_HARNESS` and no kit, every unit fails at `usbos.h` 20, `unsigned long long` (C2632: MSVC 6.0 has no `long long`); not changed.

`usbcore.c` needs, beyond the files here, the headers of files that did not come: `nvmehp.h`, `tbt.h`, `sdcard.h`, `usbvideo.h`, `usbscsi.h` and `smbtp.h` (lines 12-17), and `pcireloc.c`, included as text (line 1377). Read, not compiled past the first: `RL_LOG` at 1376 is a variadic macro, which MSVC 6.0 does not have. Nothing was stubbed. No build output is kept in this repository.

### Candidate host test

`test/host/tsyncrundown.py` builds `usbcore.c`'s `SyncDone` and `XferSync`, cut out of the file, with GCC, POSIX threads and the address and undefined-behaviour sanitizers, and runs 200 schedules of a callback racing a timeout and 100 failed submissions. It reads `src/usbcore.c` beside WINUSB 1.4's `test/` unless `USB_SYNC_SOURCE` names the file, so here it is run with that variable (the path was not changed on arrival). On Linux (here, Ubuntu under WSL, GCC 15.2), from the repository's root:

```
USB_SYNC_SOURCE=candidate/usbnt/usbcore.c python3 candidate/usbnt/test/host/tsyncrundown.py
```

Read once: `PASS: 200 delayed callback/event/timeout schedules and 100 submission failures; caller context restored; no early return`.
