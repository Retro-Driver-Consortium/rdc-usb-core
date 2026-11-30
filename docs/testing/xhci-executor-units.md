# Host suites for the xHCI core's executor-move units

The units that arrived in `src/xhci` from rdc-usb-windows by `scripts/arrival/hcd-ranges.json` (design record 0050 and the executor note it follows) shipped with no host suite that links them. This record holds the suites written for them and what each was read against. It has one section for each group of units; a section is written by the lane that wrote its suites.

Host-only: each unit is a service of the core that a guest reaches only through the whole driver, and a suite here reads its decisions on a fake host, case by case. Nothing here is a reading of a controller. Each section was written by the lane that wrote its suites.

## The device layer and selective suspend's edge

`src/xhci/xhci_devev.c`, the layer the core calls into (command completions to the waiter, slot-fatal marks, Transfer Events matched to the pipes' queues and retired, the stream trace, the soft retry's replay, the stop's settle, the save gate, the invalidation and the root ports' change marks), and `src/xhci/xhci_suspedge.c`, selective suspend's edge (the Device Notification hook and the Stop Endpoint completion's evidence), built only under `XHCI_SUSP`. No unit was edited.

### The suites

- `tests/host/test_xhci_devev.c`: 527 checks. It includes the unit (`XHCI_DEVEV_C_PATH` names it, so an altered copy can be built in its place) and links the transfer engine, the rings, the tolerance rules, the pipe's packet rules, the streams' and `xhci_devcall.c`. The host is fake: the controller lock with its depth, the event set and the thread's wake, the note ring and its error budget, the system time, the completion pass, the hub's and Bulk-Only's retirement paths, the cycle mark, the doorbell, and the doorbell again behind a completion (`HcdIoRingAgainLocked`, record 0070, read by `test_xhci_ringagain`). The model is a controller with three devices, pipes with their own rings and queues, real TDs submitted through the engine and real Transfer Events built from the specification's fields. Cases: the three command-completion entries and a left command's end (each term of its match alone); the slot-fatal marks (range, once-only note, wake); a Transfer Event matched on a bulk, interrupt, EP0, hub-status and Bulk-Only record (retirement path, counts, the location's progress, the stall's halt, a stream pipe's fault, the thread's EP0 recovery); the histogram and the error notes by completion code, with the budget's two answers; an event for no pipe, in no TD, a trailing or stale one, one above 4 GB, a refused code, a Stopped code, each with what is counted, noted (eight unmatched notes only) and marked for the device cycle at each tolerance, and the reason a fatal code stages with and without a matched device; the isochronous Ring Underrun and Overrun (counts, the doorbell and its nine withholding states, the dry stamp); endpoints with streams (the trace entry of every event, the stream a ring resolves to, a halt no stream claims drained on the endpoint, Event Data and high-half events); the trace's entries, wrap and capture; the soft retry (three diverts, the fourth through, the replay by token, recovered, out of scope); the drain's settle (one TD, two, a stream's, the first and last slots) and the stop's settle in its three verdicts; the save gate (each busy term, each record state, streams, the first and last slots and endpoints, the guard armed only when idle), commit and spoil; the invalidation; the root ports' marks at their limits; and that the Device Notification hook does nothing without `XHCI_SUSP`.
- `tests/host/test_xhci_suspedge.c`: 50 checks, built with `XHCI_SUSP` (`XHCI_SUSPEDGE_C_PATH` names the unit). It links the rings, the engine, the tolerance and packet rules and `xhci_susp.c`; the executor's two entries are fakes. Cases: the Stop Endpoint evidence not read without the watch and the earlier answer kept; untouched for the invalid-length code, and for Stopped with the first TRB's whole length left; touched for a moved byte, a short-packet stop, a latched or isochronous TD, a control or isochronous pipe, an empty queue, a TRB other than the head's first, a pointer off the ring, the pointer's low bits masked; a zero-length TD; the notification hook with the switch off and on, a Function Wake and another type, the host's handle; the device's departure.
- `scripts/test-usb.ps1`: two rows, `test_xhci_devev` and `test_xhci_suspedge` (with `XHCI_SUSP`), in the xHCI group.

### What was read

| Reading | Result |
|---|---|
| Both suites with GCC 32-bit under WSL (`-std=c89 -pedantic -Wall -Wextra`, `__stdcall` and `__cdecl` defined empty, `-Wno-error` for the layout asserts' variable-length-array pedwarns, the include folders of `scripts/test-usb.ps1`) | `test_xhci_devev` 527 checks, `test_xhci_suspedge` 50 checks, 0 failures, exit 0 |
| Both suites with mingw-w64's amd64 compiler (LLP64, the shipped ABI), run on the build host | the same counts, 0 failures, exit 0 |
| `scripts/test-usb.ps1 -Compiler msvc6` at the branch's head | 156 programs, each exit 0, 0 build warnings; `test_xhci_devev` 527 checks and `test_xhci_suspedge` 50 checks, 0 failures |
| 307 altered copies of `xhci_devev.c`, one behaviour each, built into `test_xhci_devev` in the unit's place, GCC 32-bit | all compile; 276 fail the suite; 31 survive (below) |
| 43 altered copies of `xhci_suspedge.c`, one behaviour each, built into `test_xhci_suspedge`, GCC 32-bit | all compile; all 43 fail the suite |

A plain `gcc -m64` build is refused by `src/include/rdcutypes.h` (long is 32 bits on the four toolchains; amd64 Windows is LLP64), as it is for every existing xHCI suite; mingw-w64's amd64 compiler is the 64-bit reading. The altered copies were run at 32 bits only.

The 31 altered copies that survive are not caught: 17 change a term no state the model can reach tells apart (a slot 0 or endpoint 0 whose table entry is always empty, a location 0 that reads the byte before the port table, a stream's identifier above 255, a completion list that is empty unless the action says complete, a return count nothing reads, an endpoint cycle condition that the stream halt drain takes first, the order of two stream ids' lookup range, a settle that an unread stop has nothing to settle for, a place read that fails only on a NULL argument, EP0's slot in a walk whose control TDs never hold a deferral); the other 14 sit behind a state that needs the engine's refused retire or a real isochronous request (the pipe's drain owed after a refused retire or an isochronous error, an isochronous pipe left Halted, EP0's recovery counts on a refused retire, the isochronous engine's refusal and sum, the plain and the passed form of the settle, which differ only for an isochronous error's hold). Those states are exercised by the transfer engine's own suites (`tests/xhci98/test_xfer.c`, `test_iso.c`) but not through this layer.

### Not read

Open Watcom 2 (the batch's run of `scripts/test-usb.ps1`); no guest. The isochronous request's real Transfer Events and the refused retire through this layer (above).

## The controller services

Six units of `src/xhci` arrived from the bus driver (`scripts/arrival/hcd-ranges.json`) with no host suite linking them: `xhci_ctltimers.c`, `xhci_reset.c`, `xhci_retryctl.c`, `xhci_quirkctl.c`, `xhci_strictchk.c` and `xhci_cntrace.c`. Each suite includes its unit, so that an altered copy can be built in its place (`XHCI_CTLTIMERS_C_PATH` and the like), links the pure files the unit calls (named below) and writes every other call the unit makes as a fake of its own that records what it was given, in what order and with which lock held. No unit was edited.

| Suite | Unit | Linked | Checks | Altered copies |
|---|---|---|---|---|
| `tests/host/test_xhci_ctltimers.c` | `xhci_ctltimers.c`, built with the qemu flavour's hold poll | `xhci_timers.c` | 2226 | 45 |
| `tests/host/test_xhci_reset.c` | `xhci_reset.c` | `xhci_tol.c`, `xhci_whyrec.c` | 96 | 42 |
| `tests/host/test_xhci_retryctl.c` | `xhci_retryctl.c` | `xhci_retry.c`, `xhci_tol.c` | 69 | 27 |
| `tests/host/test_xhci_quirkctl.c` | `xhci_quirkctl.c` | `xhci_quirk.c` | 244 | 124 |
| `tests/host/test_xhci_strictchk.c` | `xhci_strictchk.c`, with the test build's trace channel compiled in | `xhci_strict.c`, `xhci_mem.c` | 184 | 100 |
| `tests/host/test_xhci_cntrace.c` | `xhci_cntrace.c`, with the test build's trace channel compiled in (`XHCI_DBG_TRACE`) | none | 515 | 127 |

What each suite reads:

- `test_xhci_ctltimers`: the sampler and the tolerance clock armed at their periods and armed again from each run (the period measured from the run, never again once shut or the table closed), the sample and the poll's peek under the controller lock in that order, the backstop's step before the clock's count and the count only with an arm made, each controller's own core read back from the arm's context; staging's retry arm, run (armed word under staging's lock, the copy-outs, the pass, the count dropped, the pass made with admission closed too), refusal and cancel (never of a run that has claimed it, never with the armed word clear); the hold poll's first arm and refusal, each poll up to the last, a closed admission and a refused arm letting the hold go once with the point, the record, the closed word and a pass number, and the lock not held at the let-go.
- `test_xhci_reset`: the first request (mask inside the lock and before the latch, latch, recovery requested, count, ring, the two notes, the host told with the lock let go and after the record), a controller not initialized, one already failed (counted, not kept, not masked, told again), the place read from the slot's record (slot 0, a slot past the last, a free slot, a device, the port and the extra masked to a byte), the placed form, a request while a left command's debt stands (deferred with its place, counted, noted for the first four only, a reason that reports the controller going ahead), no extension, and the record, stage and place entries.
- `test_xhci_retryctl`: the capability guard's revalidation (not needed, equal, different, failed; nothing written), the burst's deferral and attempts, the lifetime's end (ended outcome, the note and its packing, the lock), the leave flag's writes by path, phase and outcome with the generation, a suspend and a resume, the proved invalidation, and that the entries named `...Locked` take no lock.
- `test_xhci_quirkctl`: the start's defaults, the refused message interrupt, the counter block's copy (every packed word and count to its own counter, no other touched), the note, the ASMedia write (the eight accesses in order and width, the wait's reads and 50 us stalls, 1000 reads, FFh, a failed read, each of six writes failing, the second wait giving up), the AMD suspend bit (bit 17 of C12Ch, the window's bound at both sides, all ones, each skip reason), the shutdown's routing hand-back and reset (every refusal, the first failure reported with the second register still made, both published once, nothing published when nothing was attempted), the resume's stuck-link arming of each USB 3 root port, the link no-op and its count.
- `test_xhci_strictchk`: what `HcdStrictBefore` reads (type, key with bit 9, slot, endpoint, the slot's state from the Output Slot Context and the host's own enable map, the endpoint's raw state, DCI 0 as 7), the verdict's report once per (command, slot state, EP state) pair with its counter, trace and note, the pairs of the map's second word and the pairs a narrower index would join, the Configure Endpoint scan of each added or dropped endpoint (rows 6 and 7, bits 0 and 1 not endpoints, none with DC set, a pointer elsewhere or a slot never enabled), the completion's marks, precondition codes counted and traced once per (command, code, predicted or not), the start and the forgotten slots, and no change to the command, the contexts or the snapshot.
- `test_xhci_cntrace`: the 63 sites of `hcdCountersTrace` against a table of label and field written from the file as it arrived: every site once in order, each field once, change-gated, the block not written, one site per changed field, and each site's budget of `XHCI_DBG_VALUE_LIMIT` lines.

### What was run

- Each suite built with GCC 15.2.0 under WSL at `-m32 -std=gnu89 -Wall -Wextra` (`XHCI_HOST_TEST`, `src/xhci`, `src/include`, `src/common` and `tests/host` as include folders, `-D__stdcall=`), and at 64 bits with GCC 13 mingw-w64 for amd64 Windows (`x86_64-w64-mingw32-gcc`, the same flags, `-D__int64="long long"`), the executable run on the build host; the layout assertions of the headers hold at both widths: each suite passes with the checks in the table, 0 failures, at both. A Linux 64-bit GCC cannot build the headers (`long` is 64 bits there and `rdcutypes.h` stops it).
- The altered copies of the table, each one change to its unit, built into the suite in the unit's place at both widths: 465 copies in all, 464 each compiling and failing the suite with a failed check at both widths, the unaltered baseline having passed first. They are in six groups, one per unit: the periods, orders, locks and counts of `xhci_ctltimers.c`; the mask, latch, record, notice and place of `xhci_reset.c`; the entries of `xhci_retryctl.c`; every condition, constant, count, outcome, note and publication of `xhci_quirkctl.c`; every condition, field, bit and map index of `xhci_strictchk.c`; each site of `xhci_cntrace.c` dropped and read from the next site's field, and a label changed. The one copy that no suite can fail is equivalent: `hcdStrictEnabled` taking ids up to 63 where `hcdStrictMark` already refuses those above 32.
- `scripts/test-usb.ps1`'s MSVC 6.0 (`-nologo -W3`) and Open Watcom 2 (`-zq -w3 -bt=nt`) builds of the six suites with the rows of the script: each exit 0, the same check counts, 0 build warnings.

### Found

No defect in a unit. One piece of code that no input reaches: in `HcdQuirkShutdownRun`, the reset's skip branch for a host that is not ready names `XHCI_QK_WHY_NOT_STARTED` when the reason is `XHCI_QK_WHY_NONE`, which `ready` having been derived from that reason makes impossible. Left as it stands.

### Not read

The text of each trace line of `xhci_strictchk.c` beyond the prefix each case checks. No guest, no controller. The suites run with the rest of `scripts/test-usb.ps1` at the batch's whole build.

## The snapshot layout, the call-outs and the reset reason record

Three small units of `src/xhci` arrived from the bus driver's own files by
`scripts/arrival/hcd-ranges.json` and had no host suite: the layout of the
snapshot's HCD region (`xhci_snap.c`), the five call-outs the core answers
itself and the queue sums the transfer events make (`xhci_devcall.c`), and a
reset request's reason record (`xhci_whyrec.c`). Each unit's suite runs with
no controller: no register is read and no host service is called but the
reason record's one log note, which the suite records itself.

### The suites

`tests/host/test_xhci_snap.c` includes `xhci_snap.c` unchanged, as
`tests/xhci98/test_cmd.c` includes `xhci_cmd.c`, and checks the region's
format against literals of `xhci.h` rather than the unit's own names: every
header word `XhciSnapHcdHead` answers, the words it leaves to the door
answered 0; the extension's and the tolerance state's offsets against the
structures' layout read from objects in the test; the image's length in words
for 0, 1, 4, 255, 256 and a huge port count, held to `XHCI_MAX_ROOT_PORTS`;
`XhciSnapHcdLocate` at each boundary (the first and last header word, a
port's first and last word, the counters' first and last, one past the end)
and at every index of a 0-, 4- and 255-port image walked in order, with no
gap, no record or word outside its part, and the parts' counts exact; the
unit's layout constants, each against the format's number, and every
`XHCI_C_ASSERT` of `xhci_snap.c` re-evaluated at run time with those
constants as operands, so a constant moved alone fails even where the moved
word is one `XhciSnapHcdHead` does not answer; the sizes of the counter
block, the routing record, stage 2, the transfer readings, the tolerance
counters, a location, the reset reasons, the retry state and the tolerance
state; and `XhciSnapHcdFlags`'s three bits alone and together, any nonzero
value taken as set.

`tests/host/test_xhci_devcall.c` includes `xhci_devcall.c` unchanged and
checks `hcdTolSumQueue`: each of a queue's four counts less the baseline
already summed (Errors, BadCodes, UnmatchedEvents, ForeignEvents), added to
its own controller-wide counter alone, all four together, nothing moved,
two events in a row where the second baseline is the first queue's count (the
sums then equal the queue's own counts, so no move is added twice), a move
across the top of a 32-bit count, the queue itself unchanged, and no other
field of the tolerance state touched. The five call-outs the core answers
itself (the slots' deferred work and resume sweep, the root hub's deferred
work, its report and its retirement) leave the extension byte for byte as
they found it, and the report answers 0 whatever the extension holds.

`tests/host/test_xhci_whyrec.c` includes `xhci_whyrec.c` unchanged and links
the real reason ring, `src/xhci/xhci_tol.c`; the log is the suite's recorder.
A request that begins a recovery is counted by its reason and kept whole
(reason, extra byte, slot, root port, route, VID:PID, the tolerance clock and
the recoveries begun before it), its note logged as
`ctrl.failed.why` with the reason in 31:24, the root port in 23:16, the slot
in 15:8 and the extra byte in 7:0, and the ring's latch cleared. A request
that does not begin one is counted and not kept: the ring, its count, its next
slot and its latch stay as they were and nothing is logged, including after
kept records. The extra byte and the root port are held to 8 bits while the
slot and the other place fields are copied whole; a reason outside the
defined codes is counted and kept as `XHCI_WHY_NONE` while the note carries
the request's own low byte; the clock and the recovery count are the
extension's at the call; and the ring holds the last four records, the fifth
overwriting the oldest, its count never above four and its next slot taken
modulo four.

### Readings

| Reading | Result |
|---|---|
| `test_xhci_snap` with GCC 32-bit under WSL (`wslcc.py`: `-m32 -std=c89 -pedantic -Wall -Wextra -Werror`), the unit included unchanged | `test_xhci_snap: 34592 checks, 0 failures`, exit 0 |
| `test_xhci_devcall`, the same command | `test_xhci_devcall: 73 checks, 0 failures`, exit 0 |
| `test_xhci_whyrec` with `xhci_tol.c` linked, the same command | `test_xhci_whyrec: 133 checks, 0 failures`, exit 0 |
| `test_xhci_snap` against the moved-offset copy of `xhci_snap.c` | compiles; 1 failure (the first port record's offset reads 4068) |
| `test_xhci_snap` against the moved-boundary copy of `xhci_snap.c` | compiles; 16 failures (every counter's first index taken for a port's) |
| `test_xhci_snap` against the moved-constant copy of `xhci.h` (`XHCI_SNAPSHOT_HCD_XSTAT_AT` from 51 to 52, the unit unchanged) | compiles; 2 failures (the readings' offset reads 52, the readings end at 111) |
| `test_xhci_devcall` against the doubled-counter copy of `xhci_devcall.c` | compiles; 7 failures (the bad-code move added to the errors as well) |
| `test_xhci_whyrec` against the wrongly-kept copy of `xhci_whyrec.c` | compiles; 10 failures (a request that began nothing kept, the latch cleared) |

The five altered copies are one edit each: `XhciSnapHcdHead`'s
`XHCI_SNAPSHOT_HCD_PORTS_AT` answering four bytes past the header;
`XhciSnapHcdLocate`'s port boundary changed from `<` to `<=`; a second
`QueueErrors +=` added beside the bad-code move; `XhciTolWhyRecord`'s
`begins` argument replaced by 1; and the header's
`XHCI_SNAPSHOT_HCD_XSTAT_AT` moved from 51 to 52. Each was compiled in
place of the real file (the altered copy first on the include path) and the
unaltered baseline passes first, above. The last is a wrapper header that
includes the real `xhci.h` and redefines the one constant, with a wrapper
unit that includes it before the real `xhci_snap.c`: the constant is the
header's, and the unit does not answer it, so the wrappers are what put it
in the translation unit the suite reads, whose `C_ASSERT` is a no-op under
GCC as in the baseline.

### The GCC build

The units' `XHCI_C_ASSERT`s take a condition built from `XHCI_FIELD_OFFSET`,
which casts a member's address; GCC does not fold that to an integer
constant, so the assertion's size is a variable-length array and a
file-scope VLA is an error. Each suite therefore, under `__GNUC__` only,
includes `xhci_types.h` first, makes `XHCI_C_ASSERT` an empty structure
declaration and defines `__stdcall` empty (the miniport ABI's convention,
which GCC on Linux does not know). `test_xhci_snap.c`'s `test_layout_constants`
checks each constant the assertions name against the format's number, and
its `test_relations` re-evaluates every one of `xhci_snap.c`'s own
assertions with those constants as operands, so the GCC build keeps
`-Werror` rather than demoting the pedwarns; the headers' other assertions
are not rebuilt by these suites, and the kit compilers, which keep them, are
their reading.

A Linux LP64 GCC build is refused by the width assertions of
`src/include/rdcutypes.h`. Windows amd64 is LLP64; a mingw-w64 amd64 run was
not made for these three suites.

### Not read

`scripts/test-usb.ps1` itself: it is a PowerShell script and is not run from
this lane, so its three new rows are read but the MSVC 6.0 and Open Watcom 2
legs are not readings of this record. `scripts/check-text.ps1` and
`scripts/check-lists.ps1`: no Python form. No controller and no guest: these
suites are host-only.
