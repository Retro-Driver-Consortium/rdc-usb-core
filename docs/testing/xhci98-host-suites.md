# xHCI98's host suites of the xHCI core on the fake host (roadmap task 4.9)

Build-host readings, single, and light process (maintainers' instruction for a change to host tests and a build script alone). Nothing here is visible in a guest.

## What arrived, and what this adds

The 36 suites of the xHCI core arrived with design record 0048, step 6, and are in `tests/xhci98` with their rows in `tests/xhci98/ARRIVAL.tsv` (their `sha256_here` values are the arrival's, checked by `scripts/arrival/strip_compare.py --plan scripts/arrival/tests-xhci98.json`). This step brings no new file across: every file the suites test is in `src/xhci` (`src/ARRIVAL-xhci98.tsv`) and every suite is already a row. What it adds is `scripts/test-usb.ps1`'s list `$xcoreSuites`, the 36 suites each over the files of `src/xhci` that `tests/xhci98/run-host-tests.cmd` links with it, built with `XHCI_HOST_TEST` and the xHCI include folders that script already gives the xHCI tests, so that the script's two compilers run them beside the connection manager's seventeen. The cmd runner is unchanged and still gives the two amd64 legs.

## Readings

Single readings, each suite built from one command line of the compiler's own tools over the folders and flags `scripts/test-usb.ps1` gives an xHCI suite (MSVC 6.0: `-nologo -W3`; Open Watcom 2: `-zq -w3 -bt=nt`; WDK 7.1's amd64 cross compiler: `-nologo -W3` over the kit's CRT headers) and run directly.

| Suite | Checks | Suite | Checks |
|---|---|---|---|
| `test_membuf` | 2,338 | `test_tol` | 4,268 |
| `test_packet` | 237 | `test_retry` | 592 |
| `test_list` | 10 | `test_strict` | 6,642 |
| `test_ring` | 2,302 | `test_inj` | 1,722 |
| `test_cmd` | 1,143 | `test_susp` | 671 |
| `test_caps` | 1,305 | `test_log` | 4,496 |
| `test_port` | 722 | `test_dbg` | 35,573 |
| `test_ctx` | 347 | `test_desc` | 351 |
| `test_topo` | 2,257 | `test_xpipe` | 249,321 |
| `test_xfer` | 4,787 | `test_stage` | 2,117 |
| `test_iso` | 1,550 | `test_poll` | 562 |
| `test_td` | 67,789 | `test_quirk` | 1,284 |
| `test_enum` | 826 | `test_own` | 161,509 |
| `test_link` | 369 | `test_psw` | 945 |
| `test_pipe` | 19,212 | `test_pirq` | 402 |
| `test_func` | 1,036 | `test_hub` | 318 |
| `test_sshub` | 626 | `test_stream` | 329 |
| `test_xport` | 466 | `test_bot` | 163 |

- **MSVC 6.0:** 36 suites, 578,587 checks, 0 failures, no build warning.
- **Open Watcom 2:** 36 suites, 578,587 checks, 0 failures, after finding 1 was fixed. Build warnings: `test_cmd` 6, and one each in `test_list`, `test_topo`, `test_strict`, `test_quirk` and `test_pirq`.
- **WDK 7.1, amd64 cross compiler:** 36 suites, 578,587 checks, 0 failures, no build warning, after finding 2 was fixed. The cmd runner gives this compiler `test_packet` and `test_membuf` alone.

Every result line had a count above zero, as the runner requires.

## Findings

Both were fixed afterwards, as below; the counts above are those after the fixes.

1. **`src/xhci/xhci_pirq.c`, the local variable `interrupt` of `XhciPirqRun`, is a keyword in Open Watcom 2**, so `test_pirq` failed to compile there with E1009 and E1063 (MSVC 6.0 and WDK 7.1 accept it). Fixed: the local is named `irqOn`, a rename that changes no behaviour, with its entry in `scripts/arrival/permitted-adapt.json`; `scripts/test-usb.ps1` builds the suite with Open Watcom like the others and no longer skips it.
2. **`tests/xhci98/test_xfer.c` and `tests/xhci98/test_td.c` wrote `Reserved1` and `Reserved2` of `USBPORT_SCATTER_GATHER_ELEMENT`**, which exist only in the x86 form of the structure (`src/xhci/xhci_usbport.h`, under `#ifdef _WIN64` it has `Reserved1Lo` and `Reserved1Hi`), so the two suites did not build for amd64. Fixed: each write is made under `#ifdef _WIN64` or `#ifndef _WIN64` to match the compiled form, as four regions in `scripts/arrival/permitted-adapt.json`; both suites now build and pass for amd64.
