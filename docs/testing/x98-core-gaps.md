# Older-controller replays of record 0074

Initial host readings of the code in `151b676d`, with no change under
`src/`. The additional readings below cover the sleep-mark changes in
`89a49c90`; the source tree was not edited for these readings.
These supersede the older-controller reset and frame-watch gaps in
[x98-controller-replays.md](x98-controller-replays.md). The original
xHCI-specific stranded-port gap there is not closed by this record.

## Cause and controller coverage

Issue 15's cause is inheriting a hardware-ended reset and mistaking its
completion for a new reset's completion. The xHCI replay is already in
`test_x98_enumport`. OHCI has the same cause: PRS is hardware-ended and
PRSC must be acknowledged before a new PRS. EHCI and UHCI end PR in
software; their existing full 50 ms pulse is pinned instead. This is a
reset analogue, not a replay of the Setup storage stack or UAS selection.

Issue 2's readable but unresponsive controller has a frame-counter
analogue on UHCI, OHCI and EHCI. All three polls are covered through their
real failure paths. The root-port change diagnostic is shared enumeration
code, applicable to connected, disabled non-SuperSpeed root ports on all
four controller types; one OHCI fake covers that shared path. The
companion-owner and SuperSpeed exclusions remain part of the predicate.

These same core paths are embedded by the Windows host, including
`rdcuehci.sys` with the UHCI and OHCI cores described by that repository's
record 0052. This reading does not execute that host, Windows' own USB
drivers, Setup, a guest or a real controller. Their behaviour is not
inferred from the host fakes.

## Cases and models

- `test_x98_ohci.c`: an inherited PRS ends after 40 ms, for Full and Low
  Speed; the write observer proves PRSC clear precedes the new PRS. The
  new reset lasts 30 ms in the model and its completion is waited for.
  A PRSC standing alone is also cleared first. The device subsequently
  enumerates at its true speed. An inherited reset that never ends times
  out without an own PRS; two root polls increase `PortRetry`, with no
  device attached.
- `test_x98_uhci.c`: PR already set at reset entry, for Full and Low
  Speed; the core writes PR, holds it for exactly 50 ms, writes zero,
  enables the port and subsequently enumerates at the same speed.
- `test_x98_ehci.c`: PR already set at reset entry; the full 50 ms pulse
  and zero write precede High Speed enumeration to address 1. A small
  control-endpoint responder writes back the real qTD tokens and supplies
  device and configuration descriptors.
- `x98_framewatch.h`, included by each replay: frozen and running at
  249 and 250 ms, one failure notification and one stopped-counter log,
  one queued request ended once with `USB_ERR_IO`; moving frames over
  two seconds; every should-not-count predicate (UHCI RS, EGSM, FGR,
  HCHalted; OHCI UsbSuspend; EHCI RS and HCHalted); 600 ms gaps resetting
  the watch followed by a 400 ms gap that covers the threshold; stop,
  release and start, with the old watch and port count poisoned before
  the next start, and a fresh 249 ms budget after it.
- OHCI root polls: CSC refuses to clear on a connected, disabled port;
  no line before the third poll, one `LOG_ERR` line on the third, none
  on the fourth or fifth. An enabled reading breaks the run; a new run
  logs on its third poll. A single ordinary connect change never logs.
  `UsbLogTap` captures only the two diagnostic messages; error-level
  filtering proves the port line's level without extending the fake host.
- Direct `UsbFrameWatch` unit in the OHCI replay: Counts FALSE before
  and after synchronization, first reading, changed frame, exact 250 ms,
  exact 500 ms gap, 501 ms gap, and clock wrap from `0xFFFFFF80` through
  the 249 and 250 ms boundaries.

The four contract models now advance their frame register with elapsed
fake-clock time only while running, with a freeze switch. UHCI uses the
11-bit frame value, OHCI the 16-bit value and EHCI eight microframes per
millisecond modulo 14 bits. Exact OHCI and UHCI register-value tests use
the freeze switch. EHCI's existing frame-axis cases explicitly select
their former deterministic one-frame-per-read progression; their expected
values and isochronous placement checks are unchanged.

The original MSVC 6.0 OHCI replay reproduced two addressing failures.
A scratch copy disabling only the model's frame advancement, with the
original replay and a diagnostic observer, reproduced them again: both
printed `frame counter stopped at 0000 for 250 ms` before failing to
address. With the running frame model both speed replays pass.

## Build and readings

`powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test-usb.ps1
-Compiler msvc6 -Out <scratch> -Rebuild`, and the same command with
`-Compiler ow`, built and ran the complete registered host suites.
The focused readings used the same script with its test table filtered
only after all registrations. The supplied earlier filter is placed
before later registrations and therefore does not reliably select only
the requested suites. No tracked runner or registration needed changing.
The twelve focused executables from each final full build were also
launched directly, each returning 0. Each full compiler run built and
passed all 138 registered suites, including the xHCI and connection
manager suites; neither full run had a build failure or timeout.

| Suite | MSVC 6.0 checks | Open Watcom 2 checks |
|---|---:|---:|
| test_uhci_ct | 722 | 722 |
| test_ohci_ct | 438 | 438 |
| test_ohci_ctm | 228 | 228 |
| test_ehci_ct | 1216 | 1216 |
| test_x98_uhci | 104 | 104 |
| test_x98_ohci | 142 | 142 |
| test_x98_ehci | 93 | 93 |
| test_ctdev | 901 | 901 |
| test_ctlcommon | 1503 | 1503 |
| test_isoslice | 116 | 116 |
| test_logx_ct | 834200 | 834200 |
| test_format | count not printed; passed | count not printed; passed |

The eleven counted suites report 839663 checks per compiler, zero
failures, plus the formatter's passing run. The three replay suites
report 339 checks per compiler. The replay and touched model builds
have zero warnings. MSVC 6.0 reports the existing constant-overflow
warning in `test_isoslice.c`; the passing run is not called warning-free.

## Altered copies

Nineteen separate scratch trees, never tracked, each change the named
source alone. All build with MSVC 6.0 using the same suite registrations
and flags. All 29 resulting executables return 1 from assertions, with
no build failure or timeout. Columns U, O and E are the UHCI, OHCI and
EHCI replay failure counts; a dash means that suite was not selected.

| Copy | Change | U | O | E |
|---|---|---:|---:|---:|
| ohci-wait | bypass inherited PRS wait | - | 8 | - |
| ohci-prsc | omit standing PRSC clear | - | 15 | - |
| uhci-reset50 | shorten reset pulse to 1 ms | 2 | - | - |
| ehci-reset50 | shorten reset pulse to 1 ms | - | - | 1 |
| watch-threshold | report stalled immediately on unchanged reading | 6 | 12 | 3 |
| watch-counts | helper ignores Counts FALSE | 4 | 3 | 2 |
| watch-gap | omit long-gap reset | 1 | 2 | 1 |
| watch-start | omit start's watch clear | 1 | 2 | 2 |
| watch-frame | omit changed-frame reset | 3 | 8 | 1 |
| stand-start | omit start's port count clear | - | 1 | - |
| stand-reset | omit port-run reset | - | 2 | - |
| stand-threshold | diagnose on second poll | - | 7 | - |
| unit-wrap | require Now to be numerically past Since | - | 1 | - |
| unit-250 | use greater-than instead of at-least | - | 3 | - |
| unit-500 | restart at 500 instead of past 500 ms | - | 1 | - |
| unit-first | first synchronized reading reports stalled | - | 18 | - |
| uhci-counts | core ignores its counting predicate | 4 | - | - |
| ohci-counts | core ignores its counting predicate | - | 1 | - |
| ehci-counts | core ignores its counting predicate | - | - | 2 |

`ohci-wait` and `ohci-prsc` alter `src/ohci/hcohci.c`; the two pulse
copies alter their respective controller source. `watch-threshold`,
`watch-counts`, `watch-gap`, `watch-frame` and the four `unit-*` copies alter
`src/common/usbutil.c`; `watch-start` and `stand-start` alter `src/common/rdcuctl.c`;
`stand-reset` and `stand-threshold` alter `src/common/usbenum.c`. Each controller
`*-counts` copy alters only its controller source. The additional
`ohci-fake-still` diagnosis copy alters the fake model and adds a log
observer to the original replay; its 14 checks have the two original
addressing failures. It is separate from the 19 source-defect copies.

The text check passed 760 files with ASCII and CRLF endings (16
self-test cases). The list check passed 97 ticked tasks and unique task
numbers; the fragment check passed 14 fragments of eight shared lists.
The source-rule check passed 200 source files with its existing pending
`stdarg.h` exception. `git diff --check` was clean.

## Finding and limits

FINDING: `src/ohci/hcohci.c:760` uses `elapsed > 200` before a 10 ms
sleep. An inherited PRS that never clears therefore returns timeout at
210 ms in this model, one sleep beyond the stated 200 ms bound. The
passing test accepts the observed 200-to-210 ms bounded timeout; it does
not claim an exact 200 ms exit. No source fix was made.

No guest, emulator or real hardware reading was submitted or run. Windows
host integration, Windows' own drivers and the Setup storage path remain
outside these core host readings. There is no newly missing core
behaviour reported as a permanently failing test.


## Additional lifecycle and clock readings

The seven requested suites were rebuilt and run against the source tree
containing `89a49c90`, using MSVC 6.0 and Open Watcom 2. These are focused
host readings, separate from the earlier full-suite readings above.

- EHCI retained suspend and resume go through `RdcuCoreEhci.CtlSuspend`
  and `CtlResume`. The empty controller has a frozen FRINDEX, 100 ms of
  prior observations and a 200 ms sleep; no poll is injected during sleep.
  The reading before and after is identical, and the observation gap is
  under 500 ms. Suspend and resume clear every `PortStand` entry, including
  index zero; counts are seeded separately at both boundaries. The first
  resumed poll and the poll at 249 ms do not fail. At 250 sampled ms after
  the first resumed poll the controller fails and reports once.
- OHCI inherited-reset cancellation covers both STOPPING and GONE. The
  fake host sets the cancel word inside the first sleep while inherited
  PRS is running, and hardware completion sets PRSC in that same step.
  The reset returns the appropriate abandoned status, with speed
  untouched and no subsequent register write, particularly no PRSC clear
  or new PRS. STOPPING proves halt and frees storage; GONE retains DMA
  that cannot be proved unreachable. Cancellation wins over simultaneous
  completion. This is design record 0056's class B, not a timeout case.
- EHCI all-ones FRINDEX reads disarm an already armed watch on each of
  four passes spanning 400 ms. The controller stays present, with no
  failure notification or stopped-counter log. Valid frozen reads then
  get their own 250 ms budget. UHCI and OHCI have the same explicit
  all-ones command/control and frame exclusions in their respective
  `FrameStopped` counting predicates, feeding the same `UsbFrameWatch`;
  the EHCI register replay covers this condition without claiming to
  execute the other two cores' all-ones paths.
- Every inactive-state case now begins with an armed watch and checks
  that the state disarms it. UHCI's existing cases include USBCMD FGR
  with RS still set and EGSM with RS still set, both with frozen FRNUM;
  neither fails during 800 ms of passes. Separate altered copies remove
  each exclusion to demonstrate detection.
- EHCI uses the fake host's real `FhClockStep = 16` quantization. Frozen
  and moving frames stay healthy at sampled elapsed time 240 ms, including
  an input clock advance to 255 ms that remains on that tick. At 256
  sampled ms, the first tick reaching 250 ms, only frozen frames fail.
  Moving frames remain healthy through two seconds. These assertions
  concern sampled elapsed time, not an exact real-time lower bound.

The cause mapping above still applies: inherited hardware-ended reset is
OHCI-specific among the three older cores; the observation and sampled
clock rules apply to all three. Retained sleep here is EHCI's retained
suspend/resume path. These host readings do not exercise Windows' own
drivers or the Windows host embedding the cores.

The focused command uses the existing scratch `run.py` helper, which
copies `scripts/test-usb.ps1` and filters its table after all registrations:
`python <helper>/run.py <checkout> <scratch> msvc6 test_x98_ehci
 test_x98_ohci test_x98_uhci test_ehci_ct test_ohci_ctm test_ohci_ct
 test_uhci_ct`, repeated with `ow`. The helper passes `-Rebuild` to the
repository runner. Neither helper nor compiler output is tracked.

| Suite | MSVC 6.0 checks | Open Watcom 2 checks |
|---|---:|---:|
| test_x98_ehci | 203 | 203 |
| test_x98_ohci | 160 | 160 |
| test_x98_uhci | 108 | 108 |
| test_ehci_ct | 1216 | 1216 |
| test_ohci_ctm | 228 | 228 |
| test_ohci_ct | 438 | 438 |
| test_uhci_ct | 722 | 722 |

Each compiler built and passed all seven suites: 3075 checks, zero
failures, zero build warnings and no timeout. The three x98 replay suites
account for 471 checks per compiler. The unchanged four contract suites
account for 2604 checks per compiler.

Eight further scratch source trees, never tracked, built with MSVC 6.0.
Each executable returned 1 from the assertions, with no build failure or
timeout. Each copy changes only the named source file. The counts below
are failures out of the suite's checks in the preceding table.

| Copy | Source change | Suite | Failures |
|---|---|---|---:|
| ehci-sleep-marks | omit watch and port clears in EhciCtlMarks | test_x98_ehci | 70 |
| ehci-suspend-marks | clear only when Mark is zero | test_x98_ehci | 34 |
| ehci-resume-marks | clear only when Mark is nonzero | test_x98_ehci | 33 |
| ohci-wait-abandon | replace inherited wait's HsSleepB abandonment with plain HsSleep | test_x98_ohci | 6 |
| ehci-frame-ones | omit all-ones frame exclusion | test_x98_ehci | 5 |
| uhci-fgr | omit FGR exclusion | test_x98_uhci | 1 |
| uhci-egsm | omit EGSM exclusion | test_x98_uhci | 1 |
| coarse-threshold | require elapsed time greater than 256 ms | test_x98_ehci | 4 |

The four `ehci-*` copies change `src/ehci/hcehci.c`, `ohci-wait-abandon`
changes `src/ohci/hcohci.c`, the two `uhci-*` copies change
`src/uhci/hcuhci.c`, and `coarse-threshold` changes
`src/common/usbutil.c`. The OHCI altered wait is observable: even though
its plain sleep returns cancelled, ignoring that result lets it read the
completed reset and write PRSC clear and a new PRS before its next
class-B sleep abandons. The new assertions catch both writes and the
changed port state.

No additional source defect was found. The previously recorded OHCI
210 ms timeout observation remains. No guest job, emulator or physical
hardware reading was submitted or run; no source file was edited.

The additional text check passed 763 files with ASCII and CRLF endings
(16 self-test cases). The list check passed 97 ticked tasks and unique
task numbers; the fragment check passed 16 fragments of eight shared
lists. The source-rule check passed 200 source files with its existing
pending `stdarg.h` exception. `git diff --check` was clean.

## EHCI frame-watch failure without a proven halt

A further focused host reading adds
`FrameWatchNoHalt` to `test_x98_ehci.c`. The existing EHCI register model's
`HaltNever` switch refuses to set USBSTS.HCHalted after Run/Stop is cleared.
FRINDEX is frozen while the controller initially reports running. Two bulk
pipes queue the existing contract suite's requests: `SubmitClient` supplies
a client's request on pages and `Submit` supplies a core transfer on client
pages, as in the record 0016/0038 retention cases.

At 249 sampled ms both requests remain busy with no controller failure.
At 250 ms the frame watch fails the controller and clears Run/Stop, but
HCHalted remains clear. `Hc->DmaKept` is set and `RdcuSvcDmaKeep` is
observed once. The client's request is removed from its outstanding list,
its pipe marked kept, and `RdcuSvcXferKept` observed once for that request.
The core transfer moves to `E->Held`. Both stay busy with no callback.
`RdcuSvcReportFailed` and the "frame counter stopped" line occur once.
Further deferred passes repeat none of those notices and preserve both
requests. A subsequent stop still cannot prove halt; close, release and
destroy call back neither request, and DMA storage remains retained.
The reading checks the existing retention behaviour without changing it.

This is the EHCI failure path's DMA-safety branch for issue 2. The cause
mapping above remains: a stopped running frame counter affects UHCI,
OHCI and EHCI; this additional reading exercises EHCI's existing unproven
halt handling. It adds no Windows-driver or other-controller reading.

The scratch `run.py` helper described above ran
`python <helper>/run.py <checkout> <scratch> msvc6 test_x98_ehci test_ehci_ct`,
repeated with `ow`, using the repository runner with `-Rebuild`.

| Suite | MSVC 6.0 checks | Open Watcom 2 checks |
|---|---:|---:|
| test_x98_ehci | 223 | 223 |
| test_ehci_ct | 1216 | 1216 |

Each compiler passed both suites: 1439 checks, zero failures, zero build
warnings and no timeout. These focused readings supersede only these two
suites' earlier counts; no full-suite rerun is claimed.

One scratch copy, `ehci-unproven-complete`, changes only
`src/ehci/hcehci.c`: the two queue-head `FailPipe` calls in `EhciFail` pass
TRUE for Halted when Why is non-NULL (the frame-stop failure path), even
though the controller did not halt. Built with MSVC 6.0, `test_x98_ehci`
returns 1 with six failures out of 223 checks. The failures catch the
missing kept notice and held transfer, premature callbacks, and loss of
retention through later polls and stop. The copy is untracked.

No new source defect or GAP was found. The earlier OHCI soft-timeout
finding remains. No source file was edited, no commit created, and no
guest, emulator or real-hardware job submitted or run.

The text check passed 763 files with ASCII and CRLF endings (16 self-test
cases). The list check passed 97 ticked tasks and unique task numbers;
the fragment check passed 16 fragments of eight shared lists. The source
rule check passed 200 files with its existing pending `stdarg.h`
exception. `git diff --check` was clean.
