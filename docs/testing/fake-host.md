# The fake host of the host contract (`tests/host/fakehost.c`)

What was run for roadmap task 1.5 (and the fake host's part of task 1.6): the fake host of the host contract (`src/include/rdcuhost.h`, version 0.4; design record 0006, "How a host test fakes the services") and its self-test, `tests/host/test_fakehost.c`, on branch `wt/fakehost` at `5c866c99ad1ec9aea113cd527d7db96aacda4759` (first read at `5889abecd45e88b10913046f96dbec5c03386252`, before each lock was tied to its controller; "The locks of one controller" below), from `dev` at `20c39e03b8ab28a3c80bdc66772b75a694e6ec6e`. These are host tests: readings on the build host, the fake checking calls a test makes. No core calls the fake yet, and no suite had moved onto it at those commits; the first suite to move, `test_kept.c`, and the fake's additions for it are read in "The suites on the fake" below. Nothing was read in an emulator, on a physical machine or in an operating system.

## What the fake holds

Every one of the 62 `RdcuSvc` services the header declares is defined, and the fake's table has one row for each: the list of the header's declarations (its function prototypes and its inline forms of the register accessors) and the names in the fake's table were compared by reading both, 62 names each, none missing on either side. Each row states the contexts the service may be called in (work, deferred, interrupt) and whether it may be called with the controller lock held, with the poll or staging lock held, and inside the serial hold, written from the service's comment and from the locks' lists in the header. Where the header's text leaves a rule open, the table takes `docs/roadmap.md`, question 177 (a lock's list against a service's own comment) and question 178 (whether the serial hold counts as a lock of the contract), each its option (a), decided under the maintainers' standing instruction and agreed by an independent review. A forbidden call is recorded with the service and the reason (`FH_WHY_*`) and then carried out, except a refused unlock or unhold, which leaves the lock held. Each lock is one controller's: the fake keeps the controller that took the controller lock, the poll lock, the staging lock or the serial hold, and gives a token that names both the lock and the controller, so an unlock by another controller, or with another lock's or another controller's token, is refused.

## The self-test

`scripts/test-usb.ps1`, both compilers (MSVC 6.0, "32-bit C/C++ Optimizing Compiler Version 12.00.8804 for 80x86", and Open Watcom 2's `wcl386 -bt=nt`, the pinned snapshot, `docs/build-and-test.md`), every host test of the step:

| What | MSVC 6.0 | Open Watcom 2 |
|---|---|---|
| `test_fakehost`, linked with `tests/host/fakehost.c` alone | exit 0, 0 build warnings, "all 2188 checks passed" | exit 0, 0 build warnings, "all 2188 checks passed" |
| the other 27 host tests of the step | each exit 0, 0 build warnings | each exit 0, 0 build warnings |

The 27 others are the same set with the same result as on `dev` at `20c39e03`, read before the branch's change; the step exits 0.

What the 2,188 checks cover:

- **The grid.** 58 services (all but `RdcuSvcCtlUnlock`, `RdcuSvcPollUnlock`, `RdcuSvcStageUnlock` and `RdcuSvcSerialUnhold`) are each called at 16 points: in work context with no lock, with the controller lock, with it and the poll lock, with it and the staging lock, with the poll or the staging lock alone, inside the serial hold, and inside it with the controller lock; in deferred context in the first six of those states; in interrupt context with no lock; and outside every entry. The locks of each point are taken through the fake's own services, with no violation recorded. The verdict at each point, accepted or refused with its reason (the context first, then the controller lock, the poll and staging locks and the serial hold), is held to the test's own table, written from the header apart from the fake's. Every one of the 58 is accepted at one point at least and refused at one point at least. For twenty-one services the contract allows every context and every lock (the atomic operations, `RdcuSvcStall`, `RdcuSvcClockMs`, `RdcuSvcClockFine`, `RdcuSvcKick`, `RdcuSvcDeferAt`, `RdcuSvcTickWant`, `RdcuSvcLogLine`, the register accessors and port I/O): their only refusal in the grid is the call outside every entry, which no contract context is, and the atomic add's refusal of a delta other than +1 or -1 below.
- **The unlocks and the unhold.** Each lock taken and released in work and in deferred context, the poll lock alone and inside the controller lock, the controller lock taken inside the serial hold: nothing recorded. Refused: an unlock or unhold of what is not held (each of the four); an unlock or unhold by another controller than the one that took it (the controller lock, the poll lock, the staging lock, the serial hold), the lock left held and then released by its own controller; an unlock given another lock's token (the poll lock's, the controller lock's) or the token another controller's lock gave (the controller, poll and staging locks), the lock left held; an unlock in interrupt context, the unhold in deferred context or with the controller lock held, two controller locks at once.
- **`RdcuSvcIrqSync`.** Its function runs in interrupt context and its value comes back, the caller's context restored; a lock taken in the function refused for its context; an event set, a register read, an exchange and a kick in the function with the controller lock held accepted; accepted at step 3 of the stop order, refused at steps 4 and 6.
- **Arguments.** An atomic delta of +2 refused, +1 and -1 accepted; an event set before it is initialized, and one initialized with a kind not stated, refused; a cancel reason of none refused and the word left; a host handle the fake did not initialize refused.
- **What the fake does.** Virtual time in microseconds and milliseconds, across the 32-bit wrap; the fine count at a set rate and absent at rate 0; a sleep cancelled at once with no time passed, and cancelled from the wait's deferred hook at the millisecond the hook set the word, the hook run in deferred context; gone not replaced by stopping; a synchronization event not set at its start, its signal consumed by a wait, reset, and set from the hook at a stated millisecond; a notification event staying set until reset; cancelled over signalled, the event left set; memory zeroed, counted, the Nth allocation failing; DMA memory aligned in CPU and device address, a block moved past the boundary it would cross, none placed above 4 GB, the last page below it given, the Nth failing, a block not given refused at its free, a boundary not a power of two refused; `RdcuSvcDeferAt` keeping the earliest asked time, a later ask never delaying it, across the wrap; configuration space read, read short, written and failed (the buffer zeroed); another function's space read and a function not there reading all ones, device 32 refused, "not supplied"; a physical window mapped and unmapped, "not supplied"; a client buffer mapped at its offset, busy, "not supplied"; the run-time store created, existing, never overwritten, kept and not kept, the boot value gone after a modelled restart and the persistent one kept, a setting outside the table refused; the log kept and dropped; the records of recovery, the bus master turned off, kept transfers and the upcalls; registers through plain memory and through a model, ports little-endian.

## The self-test against altered copies of the fake

`tests/host/test_fakehost.c` built with MSVC 6.0 (`cl -W3`) and with Open Watcom 2 (`wcl386 -w3 -bt=nt`) against altered copies of `tests/host/fakehost.c`, each made outside the repository with one change, to show that the test reads each part of the fake's table and its other checks.

| Built against | MSVC 6.0 checks failed | Open Watcom 2 checks failed |
|---|---|---|
| this branch's `fakehost.c` | 0 | 0 |
| `RdcuSvcSleep` allowed in deferred context | 6 | 6 |
| `RdcuSvcPciRead` allowed in interrupt context | 1 | 1 |
| `RdcuSvcEventInit` allowed with the controller lock held | 7 | 7 |
| `RdcuSvcWakeWork` allowed with the poll or staging lock held | 8 | 8 |
| `RdcuSvcXbufMap` allowed inside the serial hold | 1 | 1 |
| `RdcuSvcIrqSync` allowed with the poll or staging lock held | 8 | 8 |
| `RdcuSvcTickWant` refused with the poll or staging lock held (question 177 read the other way) | 8 | 8 |
| `RdcuSvcCtlLock` allowed with the controller lock held (nested) | 8 | 8 |
| a call outside every entry taken as work context | 58 | 58 |
| `RdcuSvcIrqSync` accepted at step 4 of the stop | 2 | 2 |
| `RdcuSvcIrqSync`'s function run in the caller's context | 2 | 2 |
| any atomic delta accepted | 1 | 1 |
| an event wait answering signalled over cancelled | 2 | 2 |
| `RdcuSvcDeferAt` keeping the latest asked time | 2 | 2 |
| `RdcuSvcDmaAlloc`, which may wait, allowed inside the serial hold | 1 | 1 |
| an unlock accepted when not held or held by another controller | 6 | 6 |
| `RdcuSvcXferKept` allowed in interrupt context | 1 | 1 |
| `RdcuSvcDevPresent` allowed in deferred context | 6 | 6 |
| an unlock by another controller accepted (held still checked) | 3 | 3 |
| the tokens naming the lock alone, not its controller | 6 | 6 |
| the unhold by another controller accepted | 2 | 2 |

Each altered copy exits 1 with each compiler. These are the readings at `5c866c99`; at `5889abec` the first eighteen rows were read with the same counts but for the unlock row, then an altered check of the controller lock alone that failed 3 checks; the last three rows are new.

## The locks of one controller

At `5889abec` the poll and staging locks kept a depth and a constant token with no owner, and the serial hold a depth alone: `RdcuSvcPollLock(A)` then `RdcuSvcPollUnlock(B, token)` recorded nothing and released the lock. From `5c866c99` each lock keeps the controller that took it and gives a token naming the lock and the controller. The self-test's cases for this (12 checks: the poll and staging locks and the serial hold released by another controller, and each of the three locks released with another controller's token) were built against the fake as it stood at `3b3780a9` (the same fake as `5889abec` with comments renumbered): all 12 failed with MSVC 6.0 and with Open Watcom 2, every other check passing.

## The fake on WDK 7.1 for amd64

`tests/host/fakehost.c` compiled alone with WDK 7.1's amd64 compiler (`cl -c -W4 -WX`, with the kit's `inc/crt` and `inc/api`), and `tests/host/test_fakehost.c` with `-W3 -WX` (at `-W4` its `CHECK` macro's `do { } while (0)` draws warning C4127, as it would in every host test that uses the pattern): both compile with no warning. Not linked or run: this shows the fake and its test are clean at 64-bit pointer width under that compiler, and no more. At that reading the fake was not compiled against the NT 4.0 or the Windows 2000 DDK ("The fake on the four toolchains", below, has it since): it is a host test with the C library of the compiler that builds it (`docs/build-and-test.md`, "The host compiler of the tests").

## The suites on the fake

Read on branch `wt/fakeuse` at `678bcf342ffe453b6c1a2dee684c26c115599af6`, from `dev` at `e7e276e5df67b1984fc098715750c0399d50e91f`.

Which suites carried a private fake of contract services: a search of `tests/host` for `RdcuSvc` found service definitions in `test_kept.c` (the controller lock, `RdcuSvcKick`, `RdcuSvcXferKept`, `RdcuSvcKeptDone`) and `test_xhci_timers.c` (`RdcuSvcClockMs`, `RdcuSvcDeferAt`), beside the fake and its self-test; the same search of the repository found the candidate's own suite `candidate/xhci98/test/test_cmd.c` (stand-ins of `RdcuSvcAtomicAdd`, `RdcuSvcStall`, the controller lock and `RdcuSvcClockMs`). The other host suites run on the interim seam's fake (`fakeseam.c`) or on `vxdfake`, which fake no `RdcuSvc` service. `test_kept.c` moved. `test_xhci_timers.c` did not: its file and the timers it tests are being changed on another branch. `test_cmd.c` did not: it is a file of the candidate, built by `candidate/xhci98/test/run-host-tests.cmd` and held by the arrival check (`scripts/arrival/permitted-adapt.json`), so its move is a change of the candidate's adaptation and is left to its own step.

What `test_kept.c` gained and kept. Its private fake is gone; it links `fakehost.c`. Each case states its context (a hold in work or deferred context, the controller lock taken through the fake around it; `RdcuKeptTell` in deferred, as from a deferred run; `RdcuKeptEnd` and `RdcuKeptReset` in work, as from `RdcuCtlRelease`; the hold made while a notice runs in deferred, as another processor's deferred run) and ends asserting that the fake recorded no violation and the controller lock is not held. Each of its assertions is kept: the private fake's own checks (the lock taken twice, an unlock not held or with another token) are now the fake's table and unlock checks, read through the violation count; the check that `RdcuSvcKeptDone` was not made with the lock held is now the table's (the service is refused with the controller lock held) and an explicit check of the violation count after the end. In "three held" the second hold is now made from deferred context. What the fake gained for it, each read by `test_fakehost.c` (11 new checks): each notice's transfer and Actual recorded beside its Context and Status (`KeptXfer`, `KeptActual`); the count of notices at the last `RdcuSvcKeptDone` (`KeptDoneAt`); a hook run by `RdcuSvcXferKept` after the notice is recorded, in the caller's context and with its locks (`KeptHook`, `KeptHookContext`), from which the controller lock can be taken and let go.

| What | MSVC 6.0 | Open Watcom 2 |
|---|---|---|
| `test_kept`, linked with `src/common/rdcukept.c` and `tests/host/fakehost.c` | exit 0, 0 build warnings, "all 84 checks passed" | exit 0, 0 build warnings, "all 84 checks passed" |
| `test_fakehost` | exit 0, 0 build warnings, "all 2199 checks passed" | exit 0, 0 build warnings, "all 2199 checks passed" |
| the other 27 host tests of `scripts/test-usb.ps1` | each exit 0, 0 build warnings | each exit 0, 0 build warnings |

The same step on `dev` at `e7e276e5`: every one of the 29 tests exit 0 with 0 build warnings with each compiler, `test_fakehost` 2,188 checks. `test_kept` printed no count there; built once with a counter added to a copy outside the repository, its checks numbered 84 in the test's own cases and 105 more in its private fake's lock checks, which the fake host's table and unlock checks now make on every call. No context violation was found in `src/common/rdcukept.c`: every call it makes is in a context and under the locks the contract allows.

Against altered copies, each made outside the repository with one change and built with MSVC 6.0 and Open Watcom 2 (failed checks, the same with each compiler; each altered build exits 1 where a check fails):

| Altered | `test_kept` failed | `test_fakehost` failed |
|---|---|---|
| `rdcukept.c`: each notice made with the controller lock held | 9 | 0 |
| `rdcukept.c`: `RdcuSvcKeptDone` made with the controller lock held | 8 | 0 |
| `rdcukept.c`: the hold taking the controller lock again inside its hold | 5 | 0 |
| `rdcukept.c`: the lock let go with another token | 21 | 0 |
| `fakehost.c`: the notice's transfer not recorded | 9 | 2 |
| `fakehost.c`: Actual recorded as 0 | 0 | 2 |
| `fakehost.c`: no count kept at `RdcuSvcKeptDone` | 5 | 2 |
| `fakehost.c`: the hook run before the notice is counted | 0 | 1 |
| `fakehost.c`: the hook not run | 6 | 5 |

`test_kept` does not see the two altered copies of the fake that read 0 there: every transfer it holds has Actual 0 at its notice, and its hook reads the count only to place its record. `test_fakehost` sees each.

## The fake on the four toolchains

Read for roadmap task 1.6 (question 490) on branch `wt/fakekits` at `8f1f02c023e534ae1a6ecfa46929c20313b707c1`, from `dev` at `bdb6a93`: `rdcuhost.h` at 0.6 (63 services) and `fakehost.c` unchanged from `dev`. Readings on the build host. `tests/compile/build-contract.ps1`, every kit, exit 0: its eleven compiles of the header (`contract-compile-checks.md`) and these seven of the fake, each with warnings as errors.

| Leg | Unit and flags | Result |
|---|---|---|
| `msvc6` | `fakehost.c`, `-W4 -WX -Gz -Zp8 -Zl` | `ok` |
| `wdk71` | `fakehost.c`, amd64, `-W4 -WX -Zl -GS-` | `ok` |
| `wdk71` | `fakehost_ntkit.c` (`fakehost.c` after WDK 7.1's `ntddk.h`), amd64, `-W3 -WX -Zl -GS-` | `ok` |
| `ow` | `fakehost.c`, `-bt=windows -mf -s -zl -ox -wx -we`, with `-zp4 -ei` and with `-zp8` | `ok`, `ok` |
| `nt4` | `fakehost_ntkit.c`, MSVC 6.0 with the NT 4.0 DDK, its free build's x86 flags, `-W3 -WX` | `ok` |
| `w2k` | `fakehost_ntkit.c`, MSVC 6.0 with the Windows 2000 DDK, the same flags | `ok` |

Altered copies of `tests/host/fakehost.c`, each in a copy of `src/include`, `tests/compile` and `tests/host` made outside the repository, the script run whole on each (exit 1 each time; the eleven compiles of the header `ok` in each):

| Altered | Which of the seven failed |
|---|---|
| `RdcuSvcStall`'s parameter `RDCU_U8`, not the header's `RDCU_U32` | all seven |
| a pointer returned as `RDCU_U32` | `wdk71`'s `fakehost.c`, at `-W4`; not `fakehost_ntkit.c`, at `-W3` |
| a type named `KIRQL`, which `ntddk.h` defines otherwise | the three compiles of `fakehost_ntkit.c`, and no other |
| a declaration after a statement | all seven |

The self-test. `scripts/test-usb.ps1 -Rebuild`, MSVC 6.0 and Open Watcom 2: exit 0, 158 program results, each exit 0, `test_fakehost` "all 2234 checks passed" with each compiler; build warnings only in seven Open Watcom builds of the connection manager's suites, W202 in their shared fake. A first run with no NASM named built no VxD helper test and exited 1 for that alone (140 results, each exit 0). Built for amd64 with WDK 7.1 (`cl -W3 -WX -GS- -MT`, `libcmt.lib` of its `lib/Crt/amd64`, `kernel32.lib` of its `lib/wnet/amd64`) and run on the build host, single: no warning, exit 0, "all 2234 checks passed". So the fake's checks hold at 64-bit pointer width as at 32-bit. On the NT 4.0 and Windows 2000 DDKs the fake is compiled only: it is a host test, and nothing of it is linked or run as a driver.

Not run: `scripts/build.ps1` as one run; of its steps, the ones that read nothing this branch changes. The branch changes `tests/compile/build-contract.ps1`, adds `tests/compile/fakehost_ntkit.c` and changes documents.

## What this does not show

The fake checks the calls made to it against its table; the table is a reading of the header, held to a second reading in the test. Where both readings are wrong in the same way the test passes: the two readings the header left open are questions 177 and 178, which an independent review agreed. No core runs on the fake yet; of the code under `src/`, only `src/common/rdcukept.c`'s calls have been checked against it (`test_kept.c`, below). `test_xhci_timers.c` and the candidate's `test_cmd.c` keep their private fakes for now. The fake has no thread and no second stack: the parked work entry of record 0007 and the threaded variant of record 0006's table are not modelled.
