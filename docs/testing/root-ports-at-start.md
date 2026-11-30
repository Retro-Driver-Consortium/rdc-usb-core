# The xHCI root ports enumerated from the start (record 0075)

Host checks on `wt/coreenum`, against record 0075's code at `e8463545` with its comments as of `5c9ca1e4`, from `a8ff0f37`. The tests change no file under `src/`.

host-only; not read in a guest. The controller, root port and firmware are models, not readings on hardware. No guest or harness was run here.

## The cases

| Suite | Cases added | MSVC 6.0 checks | Open Watcom 2 checks |
|---|---|---:|---:|
| `test_xhci_adapt` | Contract-only start through the front: root hub started, every PortChange word all ones, unchanged SettleAsked, one extra wake of its own host, lock released, no mark during controller initialization; stale request cleared before settings; fresh objects refused for DMA, controller initialization and parameters leave the root hub not started and ask no wake (the bitmap stays clear here because the lifecycle model's `HcdEnumInit` is a stub; the core's own `HcdEnumInit` marks every port at each start, record 0075, section 1.2); stop and restart mark again; a part host leaves the root hub stopped, the bitmap clear and no extra wake | 1513 | 1513 |
| `test_x98_enumport` | Real HcdEnumService over a connected scripted PORTSC with CSC, a started controller and scratch storage: pending port work ignored while RootHubStarted is clear, then inspected after the adapter's marking; PORTSC read and CSC acknowledgement observed, lock released, intentional background fakes called and no stray stub called | 41 | 41 |

These are total suite check counts. Copies of the original tests at `8319aabf` report 1379 and 24 respectively, with both compilers. No new suite or registration was needed.

The adapter suite renames the off unit's settings entry and wraps it. Its part-host case calls those defaults then clears RootPortsAtStart, modelling a host whose own settings do not write that word; the wrapper observes that the adapter cleared a stale request before asking for settings. All other cases retain the off unit's behaviour. The lifecycle fake records RootHubStarted inside XhciInitController, reached by XhciCtlStart before success. Wake deltas use fakehost.c's per-host Wakes counter, with the part-host start as the ordinary-start baseline.

The enumeration case calls HcdEnumService itself. It sets pending change bits before the first pass so removing the root-hub guard is observable. After the adapter's RootHubStarted and all-word PortChange marking, the managed connected port is read twice (inspection and hold resolution), and CSC is acknowledged once. The link-feed fake returns no action, stopping before device creation. Ten background calls intentionally return empty work or a stationary clock; each has a counter checked as called. All other rest-file stubs still count stray calls, and that count stays zero.

## The runs and warnings

`scripts/test-usb.ps1 -Compiler msvc6`, then `-Compiler ow`, with `RDCU_REBUILD=1`: 138 suites with each compiler, 276 program results, all exit 0; both compiler runs exit 0. The whole run was made again on the branch's final tests and comments, with the same counts.

Both touched suites build with no MSVC 6.0 warning. Open Watcom 2 reports 26 warnings for the adapter suite and five for the enumeration suite. The original test sources were also rebuilt with both compilers in `out/coreenum-alter/`, including the original enumeration rest file. Their warning messages and counts match exactly: no new warning in either touched suite. The unchanged full run reports three MSVC warnings and 162 Open Watcom warnings across all suites.

## Altered copies

Nine independently altered copies, each built with both compilers and each caught by failing CHECKs (18 failing test executions). Every final altered build succeeded and every test exited 1. Nothing under src/ was altered. Copies, generated runners, build outputs and logs are under the ignored `out/coreenum-alter/`.

| Copy | Alteration | Suite | MSVC 6.0 failing checks | Open Watcom 2 failing checks |
|---|---|---|---:|---:|
| `off-request` | Off settings do not set RootPortsAtStart | `test_xhci_adapt` | 34 | 34 |
| `clear-request` | Start does not clear RootPortsAtStart before settings | `test_xhci_adapt` | 2 | 2 |
| `before-start` | Marking moved before XhciCtlStart | `test_xhci_adapt` | 18 | 18 |
| `failed-start` | Marking moved before the start-status check | `test_xhci_adapt` | 17 | 17 |
| `root-word` | RootHubStarted not set | `test_xhci_adapt` | 2 | 2 |
| `last-port-word` | Last PortChange word not marked | `test_xhci_adapt` | 2 | 2 |
| `wake` | Work wake omitted | `test_xhci_adapt` | 2 | 2 |
| `settle` | SettleAsked incremented | `test_xhci_adapt` | 2 | 2 |
| `enum-guard` | RootHubStarted removed from the service's port-loop guard | `test_x98_enumport` | 4 | 4 |

`python out/make-alter.py` makes each copy and a runner derived from scripts/test-usb.ps1, retaining its source lists, options and includes but selecting one suite and its altered-source macro. `powershell -NoProfile -ExecutionPolicy Bypass -File out/run-alter.ps1` runs each compiler sequentially. An initial MSVC macro-quoting error caused build failures; those do not count, and the final table is from the corrected complete rerun. The original-source warning comparison uses `out/make-baseline.py`, `out/fix-baseline.py` and `out/run-baseline.ps1`; an initial enumeration comparison lacked its original rest file and was corrected before recording its result.

## Repository checks

- `powershell -NoProfile -ExecutionPolicy Bypass -File scripts/check-text.ps1`: passed, ASCII and CRLF.
- `powershell -NoProfile -ExecutionPolicy Bypass -File scripts/check-lists.ps1`: passed.
- `python scripts/check-rules.py`: passed; its existing pending stdarg.h exception remains reported.
- `python scripts/gather-fragments.py check`: passed; the test-record index addition is a fragment.
- `python scripts/check-suite-coverage.py`: passed: 104 units under `src/`, each named by a host suite, included by one, or listed as untested (0 exempt).
- `scripts/refresh-arrival-sha.ps1 -Check`: passed: 6 manifests with 2 fragments gathered, 235 rows.
- `git diff --check`: passed.

No defect in src/ was found. All test execution was on the host; the guest evidence belongs to the repositories named by record 0075.
