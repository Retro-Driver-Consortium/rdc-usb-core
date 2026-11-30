# The connection manager's suites of tiers A and P: the arrival and their runs

What was run for the arrival of xHCI98's host suites of the connection manager's tiers A and P, with their modelled host interface and fake USB4 fabric, in `candidate/xhci98/test` (roadmap task 5.5; question 95, which lets them run before the contract; questions 193 and 194), on branch `wt/cmsuites` at `bf75e2e`, its parent `dev` at `7d1d015`; the arrival check run again after two of the labels' entries became regions (below). Source: xHCI98 3.6.0.0, commit `044021d0178de83f8c6b0818bc3aa1ecc10cc2f5`, read through its git objects. Read on the build host; no controller, no emulator: every reading here is a host model's.

## What arrived

The seventeen suites of xHCI98's runner whose every source file is in the candidate (the 32 files of tiers A and P and `cm_query.h`, arrived at `4b67b1a`), each with the files xHCI98's runner links with it:

| Suite | Linked with (in `candidate/xhci98`) |
|---|---|
| `test_cm` | `cm/cm_vals.c` |
| `test_tbt_ring` | `cm/tbt_ring.c` |
| `test_tbt_icm` | `cm/tbt_icm.c`, `cm/tbt_xdp.c`, `cm/tbt_ring.c` |
| `test_tbt_xdp` | `cm/tbt_xdp.c`, `cm/tbt_ring.c` |
| `test_tbt_hw` | `cm/cm_vals.c`, `cm/tbt_hw.c`, `cm/tbt_icm.c`, `cm/tbt_xdp.c`, `cm/tbt_ring.c` |
| `test_tbt_topo` | `cm/tbt_topo.c`, `cm/tbt_chain.c` |
| `test_tbt_brnum` | `cm/tbt_brnum.c`, `cm/tbt_topo.c` |
| `test_cm_osc` | `cm/cm_osc.c`, `cm/cm_oscc.c` |
| `test_cm_live` | `cm/cm_live.c` |
| `test_tbt_select` | `cm/tbt_hw.c`, `cm/tbt_icm.c`, `cm/tbt_xdp.c`, `cm/tbt_ring.c` |
| `test_u4cm`, `test_u4v2`, `test_u4xd` | `test/u4_fakefab.c`, `cm/tbt_u4cm.c`, `cm/tbt_xdp.c`, `cm/tbt_hw.c`, `cm/tbt_icm.c`, `cm/tbt_ring.c` |
| `test_cm_dsd` | `cm/cm_dsd.c` |
| `test_cm_rirq` | `cm/cm_rirq.c` |
| `test_cm_net` | `cm/cm_netr.c` |
| `test_net_frame` | `net/net_frame.c` |

With them `tbt_fake.h` (the host interface, header-only), `tbt_topo_p14s.h` (a captured configuration space) and the fake fabric `u4_fakefab.c` and `u4_fakefab.h`: 21 files, one row each in `ARRIVAL.tsv`.

Not here, each needing a file that did not arrive with tiers A and P: `test_cm_noirq`, `test_cm_pwrr`, `test_cm_nvlink`, `test_cm_call`, `test_cm_eject`, `test_cm_irq` and `test_cm_irq_amd64`, `test_cm_breq` and `test_cm_breq_amd64`, `test_cm_iso`, `test_cm_marks`, `test_cm_tagid`, `test_cm_status`, `test_cm_query`, `test_cm_qnet`, `test_cm_snap`, `test_net_upq`; and `test_cm_ports`, which reads the connection manager's INFs (`candidate/xhci98/README.md`, "Not here"). The suites of the tools and of the installer are not the core's.

## The arrival check

| Check | Result |
|---|---|
| `strip_compare.py --plan scripts/arrival/candidate-xhci98.json`, the whole candidate | 175 files, 1,154,295 code tokens and 277 script lines (260 before: the runner's seventeen lines), 57 permitted regions (50 of them adaptations), 0 differences; 30 files made from ranges left to `ranges.py` |
| `ranges.py check --map scripts/arrival/hcd-ranges.json` | 0 failures |
| `apply_renames.py --check-map` | exit 0; the 32 rows added (question 193) each found in xHCI98's `test/` |
| Self-tests: `strip_compare.py` (85 checks), `apply_renames.py` (39), `find_citations.py` (42) | 0 failures each |
| `find_citations.py` over the 21 files | 356 citations in 229 comments as they arrived; 15 in 13 after the rewrite, each kept on purpose: usb4-emu's documents cited as interface documentation (`ICM-PROTOCOL.md`, `WIN98-TEST.md`, `USB4-HOSTS.md`, `TB-SWCM-HOSTS.md`, `captures/ORICO-ASM2464.md`), `u4_fakefab.c`'s copyright line and its citation of xHCI98's `legal-provenance.md`, and "host B", a far host of a test, not a machine |
| String literals of the 21 files read for citations (labels) | 39 reworded in `permitted-differences.json`: 37 as entries (two of them, in `test_tbt_icm.c` and `test_cm_rirq.c`, citing a section by number alone, found on a second reading), and the two whose source text carries a date (in `test_cm.c` and `test_tbt_hw.c`) as regions, each source line pinned by its SHA-1, so that the list holds no dated text; with them the arrival check, the range check and the text check again: 175 files, 59 permitted regions (50 of them adaptations), 0 differences; ranges 0 failures; and `scripts/test-usb.ps1` again, 44 tests with each compiler, exit 0, the counts below unchanged; the vendor text `xHCI98` that `test_tbt_xdp` expects is the code's, kept |
| `ARRIVAL.tsv` | the 21 rows' SHA-256 and the runner's match the files (the runner's row had been stale on `dev`); `xhci_cmd.c` and `test_cmd.c` are stale on `dev` and were left to their own branch |
| `scripts/check-text.ps1` | 503 files, ASCII with CRLF endings (16 self-test cases) |

## The runs

### `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2

Run whole, `-Out` in a scratch folder, with MSVC 6.0 (`cl` 12.00.8804, `RDCU_MSVC6`), Open Watcom 2 (`wcl386`, "Version 2.0 beta", 64-bit, `WATCOM`) and NASM 3.02 (`RDCU_NASM`). Every test of the script, 44 with each compiler, exit 0; the seventeen suites with `XHCI_HOST_TEST`:

| Suite | Checks | Failures (MSVC 6.0 / Open Watcom 2) | Build warnings (MSVC 6.0 / Open Watcom 2) |
|---|---|---|---|
| `test_cm` | 322 | 0 / 0 | 0 / 0 |
| `test_tbt_ring` | 582 | 0 / 0 | 0 / 3 |
| `test_tbt_icm` | 1,133 | 0 / 0 | 0 / 6 |
| `test_tbt_xdp` | 271 | 0 / 0 | 0 / 0 |
| `test_tbt_hw` | 183 | 0 / 0 | 0 / 2 |
| `test_tbt_topo` | 1,156 | 0 / 0 | 0 / 0 |
| `test_tbt_brnum` | 561 | 0 / 0 | 0 / 0 |
| `test_cm_osc` | 175 | 0 / 0 | 0 / 0 |
| `test_cm_live` | 209 | 0 / 0 | 0 / 0 |
| `test_tbt_select` | 306 | 0 / 0 | 0 / 4 |
| `test_u4cm` | 2,123 | 0 / 0 | 0 / 3 |
| `test_u4v2` | 510 | 0 / 0 | 0 / 4 |
| `test_u4xd` | 281 | 0 / 0 | 0 / 3 |
| `test_cm_dsd` | 52 | 0 / 0 | 0 / 0 |
| `test_cm_rirq` | 442 | 0 / 0 | 0 / 0 |
| `test_cm_net` | 81 | 0 / 0 | 0 / 0 |
| `test_net_frame` | 5,163 | 0 / 0 | 0 / 0 |
| Total | 13,550 with each compiler | 0 | 0 / 25 |

Open Watcom 2's 25 warnings, all in the suites and the fakes, none in `cm/` or `net/`: W202, a static function that a suite does not call (four of `tbt_fake.h`'s, `fakeTraceMark`, `fakeQueueRaw`, `fakeCfgRead` and `fakeCfgWrite`, and one of `test_tbt_icm.c`'s own); and W200, a variable the suite names only in `(void)x;` to quiet another compiler (in `test_tbt_icm.c`, `test_tbt_ring.c` and `test_u4v2.c`, and `u4_fakefab.c`'s `pr` and `pa`). They are arrived code, left as it stands.

A planted failure: a scratch copy with `test_cm`'s first expectation changed (1 to 2) built by both compilers ran 322 checks, 1 failure, exit 1, the line named; so a failure is seen.

### `candidate/xhci98/test/run-host-tests.cmd`, MSVC 6.0 and WDK 7.1

The candidate's own runner, xHCI98's, with `MSVC6` and `WDK71` set: each suite with `cl /W3 /WX /Za /DXHCI_HOST_TEST`, the two amd64 legs (`test_packet_amd64`, `test_membuf_amd64`) with WDK 7.1's amd64 compiler. 58 suites, the seventeen among them with the same counts as above, each with 0 failures and none stopped by a warning; "Host tests PASSED.", exit 0. Its output folder under `test/out` (ignored) was removed afterwards.

### Under GCC

Not run: the candidate's types assert 32-bit `ULONG`, `LONG` and pointers (`src/include/rdcutypes.h`), so a 64-bit GCC build stops at those asserts, and the build host's GCC has no 32-bit libraries. The readings above are the only ones.

## Not run

- The suites listed under "Not here", above.
- `scripts/build.ps1` whole: its host-test step is `test-usb.ps1`, run above; the DDK compiles and the harness do not reach these files.
