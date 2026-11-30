# The host contract's compile checks (`tests/compile/build-contract.ps1`)

What was run for roadmap task 1.6, the compile-only checks of the host contract's first form (`src/include/rdcuhost.h`, version 0.4, with `src/include/rdcustream.h`; design record 0006, "The header's first form"), on branch `wt/fakehost` at `5889abecd45e88b10913046f96dbec5c03386252` (from `dev` at `20c39e03b8ab28a3c80bdc66772b75a694e6ec6e`; the branch changes nothing the checks read), and again at that `dev` commit with the same result. These are compiles on the build host: nothing is linked or run, and no core defines the contract's entries yet.

## What the checks are

`tests/compile/contract_host.c` is a dummy host that defines every service of the header and calls every entry a core will define, so that each compiler checks each declaration against a definition or a call; it asserts the size and the offsets of each structure that crosses the boundary (`RDCU_XFER`, `RDCU_START`, `RDCU_WINDOW`, `RDCU_ISO_PACKET`, `RDCU_EVENT`, `RDCU_STARTED`, `RDCU_SETTING`, `RDCU_FAIL_PLACE`, `RDCU_HOOKS`) and the streams meanings' types and bits, the same numbers for every x86 leg and their own for amd64. It is compiled twice per leg: as it stands, and with `RDCU_TEST_BUILD` and `RDCU_REG_INLINE` defined. `tests/compile/contract_ntkit.c` includes the kit's `ntddk.h`, record 0008's interim seam (`usbnt.h`, with `usbos.h`) and the two contract headers together, and asserts that an NT host's event wrapper and lock token fit the contract's storage.

## The compiles

`tests/compile/build-contract.ps1`, every kit, each named by its environment variable (`docs/build-and-test.md`): MSVC 6.0 (its banner: "32-bit C/C++ Optimizing Compiler Version 12.00.8804 for 80x86"), WDK 7.1's amd64 compiler (its banner: "C/C++ Optimizing Compiler Version 15.00.30729.207 for x64"), Open Watcom 2's `wcc386` ("Version 2.0 beta (64-bit)", `binnt64/wcc386.exe` of SHA-256 `593d8963a93e544fa60b45b4f2138e5cdb17fc0039c2024cfee0fc0f5894c9d9`, the file of the pinned snapshot's table), the NT 4.0 DDK (`inc/ntverp.h`: build 1381) and the Windows 2000 DDK (`inc/ntverp.h`: build 2195), each of the last two with MSVC 6.0.

| Leg | Unit and flags | Result |
|---|---|---|
| `msvc6` | `contract_host.c`, `-Za -W4 -WX -Gz -Zp8 -Zl`, plain and test build | `ok`, `ok` |
| `wdk71` | `contract_host.c`, `-Za -W4 -WX -Zl -GS-`, plain and test build | `ok`, `ok` |
| `wdk71` | `contract_ntkit.c`, WDK 7.1's `ntddk.h`, `-W3 -WX` | `ok` |
| `ow` | `contract_host.c`, `-bt=windows -mf -s -zl -ox -wx -we -za -zp4 -ei`, plain and test build | `ok`, `ok` |
| `ow` | `contract_host.c`, the same with `-zp8` and the default enum size, plain and test build | `ok`, `ok` |
| `nt4` | `contract_ntkit.c`, the NT 4.0 DDK's free-build x86 flags, `-W3 -WX` | `ok` |
| `w2k` | `contract_ntkit.c`, the same flags with the Windows 2000 DDK's headers, `-W3 -WX` | `ok` |

Eleven compiles, every one with no warning; the script exits 0. Every leg compiles with warnings as errors, so "ok" is also "no warning".

## A wrong expected size

In a copy of `src/include` and `tests/compile` made outside the repository, the expected size of `RDCU_XFER` in `contract_host.c` was changed from 112 bytes on x86 and 176 on amd64 to 116 and 180, and the script was run on the copy with `-Kit msvc6,wdk71,ow`: every compile of `contract_host.c` failed (MSVC 6.0 both, WDK 7.1 both, Open Watcom 2 all four), `contract_ntkit.c`, which does not carry the assertion, compiled, and the script exited 1. So each of the three compilers stops on an assertion of the layout that does not hold.

## Version 0.6

What was run for roadmap task 1.9 (record 0045, sections 2.6, 3.2, 4, 5 and 6), on branch `wt/ctr06` at `a148d938623a88f5c4fc74535a49ef37cda4a136`, from `dev` at `2f08e06`: `rdcuhost.h` at 0.6 with `RDCU_XFER_ZERO_PACKET`, its other changes comments; `contract_host.c` asserting the minor version, the two flags' values and that they are bits apart, and setting both in a transfer. Readings on the build host; no emulator and no machine.

| What | Result |
|---|---|
| `tests/compile/build-contract.ps1`, every kit | the eleven compiles `ok`, no warning, exit 0; the sizes and offsets asserted unchanged |
| The same on copies of `src/include` and `tests/compile` with `rdcuhost.h` altered: the flag absent, the flag 0x00000001, the flag 0x00000004, `RDCU_XFER_SHORT_OK` 0x00000002, the minor 5 | each copy: the eight compiles of `contract_host.c` failed, the three of `contract_ntkit.c`, which asserts none of it, `ok`; exit 1 |
| `scripts/test-usb.ps1 -Rebuild`, every host test, MSVC 6.0 and Open Watcom 2 | exit 0; 156 program results, none but exit 0; build warnings only in seven Open Watcom builds of the connection manager's suites, W202 in their shared fake |
| `scripts/build-usb.ps1`, the NT 4.0 DDK, the Windows 2000 DDK, WDK 7.1 and Open Watcom 2 | exit 0; every file `ok` with each that takes it; the link 30 names unresolved with each, 0 outside the seam |
| `scripts/check-idlen.ps1` | exit 0 |
| `scripts/arrival-usbnt/ranges.py check` against WINUSB 1.4, and with `hcd-ranges.json` against xHCI98 | 0 failures each |
| The text check, the rule check | exit 0 each |

Not run: `scripts/build.ps1` as one run, so not its self-tests, RDCUQUAL's build, the VxD helpers' compile check or the other arrival checks, none of which reads the changed files; rdc-usb-windows's and rdc-usb-dos's builds against this header. No core defines the contract's entries, so nothing here reads the stated behaviour; the scenarios that will are task 2.5's.

## The fake host among the checks

Since task 1.6's end the script compiles the fake host too (`tests/host/fakehost.c`, and `tests/compile/fakehost_ntkit.c`, which is it after a kit's `ntddk.h`): seven compiles beside the eleven above, eighteen in all, read in `fake-host.md`, "The fake on the four toolchains". The eleven are unchanged.

## What this does not show

Nothing here is linked or run. The checks hold the header's declarations, its layouts and its coexistence with an NT kit's headers and the interim seam; they say nothing of how any host implements a service. The fake host that a host test links (`tests/host/fakehost.c`, task 1.5) is recorded in `docs/testing/fake-host.md`.
