# xHCI test-build injection move

## Record 0082, T1

Core base `d76f91b3` and Windows base `410cb8be`. The new test-build
contract is 0.36. The Windows builds used the paired core working tree
with the base pin. The lane pins the T1 core commit before committing
Windows.

The core takes the start latch, eight-slot input queue, duplicate
suppression, overflow accounting, first admission, sequence
classification and selective rendezvous dequeue. The old
`hcdInjQueueTake`, `hcdInjQueueRelease` and `hcdInjTakeValue` bodies
leave `rdcu_hcd_inj.c` together with the moved parts of `HcdInjStart`,
`HcdInjPoll`, `HcdInjRendezvous` and `hcdInjReader`. The two core
destinations are `xhci_testctl.c` and `xhci_testctl.h`.

The 13 moved ranges cover 149 pinned xHCI98 source lines. They are
`src/hcd_inj.c` 118-121, 1027-1045, 1047-1076, 1132-1133, 1306-1317,
1324, 3173-3189, 3242-3249, 3250-3258, 3259-3267 and 3360-3376, and
`src/hcd.h` 2554-2555 and 2556-2574.

Windows provides all six guarded test services. The old reader keeps
its cadence, input lookup, events and thread join. It feeds successful
reads only. The existing work pass dispatches values returned by the
core. The QSTOP claim and notification use the host service while the
same controller lock is held, after the generic hang note. The hold
arm and hooks remain a single Windows subrecord through T1. Section 4
of the design record describes these phase boundaries and the interim
consumer context.

List (b) loses `XhciInjTake` and `XhciInjTriggerStart` and gains
`RdcuXhciTestStart`, `RdcuXhciTestFeed`, `RdcuXhciTestTake` and
`RdcuXhciTestRelease`. There are zero removals from the off definitions
and state list. Regeneration from the four builds and the Windows
state inventory yields the same 417 entry names and 579 state paths.

| Validation | Observation |
|---|---|
| Core pinned range check | 20 sources, 562 ranges, 1952 edits, 56 destinations, zero differences |
| Core whole-file arrival | 107 files, 403177 code tokens, 89 permitted regions, zero differences |
| Windows arrival | 153 files, 569586 code tokens, 1727 permitted regions in 76 files, 144 line rules, zero differences |
| Core host suites | 152 suites on MSVC 6.0 and 152 on Open Watcom 2, zero failing suites. Includes `test_inj`, `test_xhci_adapt` and the real `test_xhci_testctl` bodies |
| Core build and contract link | NT 4, Windows 2000, WDK 7.1 and Open Watcom completed with zero unexpected link names. The contract minor assertion compiled on MSVC 6.0 |
| Windows host suites | 123 suite runs, zero failures |
| Windows state and IRQL | 5638 accesses in 34 files, zero outside the state list. 1157 functions in 34 files, zero IRQL or lock gaps |
| Rules, part lists, fragments and text | Passed. Core source rules cover 215 files. Core fragments 52 across 14 lists and Windows fragments 91 across 12 lists |
| Images and imports | All four `rdcuxhci.sys` builds linked. Both import gates passed for 12 binaries each. The four xHCI import sets matched their base images |

| Image | Warning lines | Bytes | Imports | Part symbols taken | Unlisted |
|---|---:|---:|---:|---:|---:|
| x86 release | 270 | 575309 | 76 | 345 | 0 |
| x86 qemu | 272 | 673565 | 77 | 442 | 0 |
| amd64 release | 0 | 629760 | 66 | 345 | 0 |
| amd64 qemu | 12 | 1223680 | 67 | 442 | 0 |

The surface inventory reads a native-object build for amd64. Each
surface read has 52 Windows and 74 core objects. Six selected injection
and reader strings are present in each qemu image and zero in each
release image. The test unit defines four test entries and asks for
two leaf services in each qemu build. The Windows unit defines all
six providers. Those two units carry zero test entry or provider
symbols in both release-object inventories.

The real FIFO suite makes 165 checks on each compiler. It covers
missing input, a wrong controller handle, start-latched sequence
suppression, missed reads, deduplication including zero, overflow,
ten-tick admission, eight consumed values, unknown sequence accounting,
release prefix removal, retained suffix, tolerance-clock rollover,
a fresh epoch and wake after unlock. Eight altered copies failed this
suite on MSVC 6.0.

| Alteration | Failing checks |
|---|---:|
| Accept a repeated reading | 2 |
| Wake with the leaf held | 23 |
| Drop the incoming value at overflow | 3 |
| Admit after nine ticks | 3 |
| Stop after the first pop | 15 |
| Accept the arming sequence as release | 4 |
| Keep the release prefix in the count | 1 |
| Carry reader validity across start | 3 |

One link with the leaf provider omitted and one link with it duplicated
were rejected.

The Windows settings check exited 1 both at the starting pair and at
T1. Both runs reported the same 20 diagnostics for installer and boot
converter settings.

For DOS, 71 xHCI translation units compiled with the DOS build's flags
and zero failures. This reading covers the core slice. The whole DOS
image build belongs to the lane.

The standalone 9x Own build used the pinned class sources. The
base and T1 both reached the VxD link and stopped on the same three
undefined host providers, `RdcuSvcDevRequestsIdle`, `RdcuSvcRetryFacts`
and `RdcuSvcClockUnits`. Neither link reported a test service.
The function-driver tree supplies the class sources to this build.

T1 uses no 0080 or 0083 interface. Later pairs cover the start-hold
and hardware hooks, endpoint and command behaviour, the gated test
pre-pass and route cancellation. The lane's final guest regression
owns emulator readings.

## Record 0082, T2

The builds used the T2 working trees on core `8303dd6d` and Windows
`75f49da9`. The Windows build used the core working tree with the T1
pin. The lane pins the T2 core commit before committing Windows.
T2 continues at contract 0.36 and adds five guarded interim entries:
`RdcuXhciTestArm`, `RdcuXhciTestClear`, `RdcuXhciTestExpired`,
`RdcuXhciTestExpire` and `RdcuXhciTestPass`. It supplies the
`RdcuXhciTestDropDelivery` and `RdcuXhciTestStartHeld` bodies declared
in T1. The core temporarily calls the guarded `HcdInjResetHang` host
hook to invalidate the hang state that moves in T3.

The core owns IRQ drop and retirement, startup hold and expiry, PORTSC
and USBSTS answers, containment and PCI command answers, retry and
recovery injection, slow reset, and the clear-halt, interface,
descriptor and recycle-configuration answers. It takes their state
from Windows's `rdcu_hcd.h` and the implementation from
`rdcu_hcd_inj.c` into `xhci_testctl.h` and `xhci_testctl.c`. The
health, PCI, reset, startup, staging, configuration and retry callers
use the core answers directly. Windows retains event delivery, endpoint
doorbell withholding and command-ring invalidation with their T3 state.
It also retains the work pass, dispatch and power admission through T3.

The move takes 591 pinned xHCI98 lines in 52 ranges, 547 lines in 41
ranges from `src/hcd_inj.c` and 44 lines in 11 ranges from `src/hcd.h`.
The former cover `HcdInjIsrDrop`, `HcdInjStartHeld`,
`HcdInjStartRelease`, `HcdInjContainNoProof`, `HcdInjPortscRead`,
`HcdInjPortscWrite`, `HcdInjUsbsts` and `HcdInjHealthUsbsts`,
`HcdInjPciCommand`, `hcdInjIrqArm`, `hcdInjRetryArm`, the retry
answers, `HcdInjRecoverEarlyTake`, `HcdInjDecodeAnswer`,
`HcdInjSweepBreak`, `HcdInjResetAnswer`, the slow-reset part of
`HcdInjResetWritten`, `HcdInjClearHalt`, `HcdInjSetInterface`,
`HcdInjEnumDesc`, `HcdInjRecycleConfigure`, and the corresponding
parts of Clear, Start, Hardware, Fire and Poll. The source range map
records the exact boundaries. Reset timing uses wrapping milliseconds.

The interim Windows expiry tests eligibility before the power gate
wait. At the wait bound it increments the test build's
`InjStartHoldDeferred` count, records the deferral and leaves the hold
pending. The next pass can acquire the gate and expire the hold. Only
a caller that acquires the gate may attempt expiry and release the
gate. The core rechecks eligibility after the wait because command
progress may withdraw the hold. This is the deliberate T2 fix in
section 4 of the design record.

List (a) drops five off hooks: `HcdInjResetAnswer`,
`HcdInjSweepBreak`, `HcdInjRetryPortsc`, `HcdInjRetryHeld` and
`HcdInjRetryOnes`. List (b) drops 17 names and adds the seven test
entries above. List (c) drops the host write of `Hc.Retry.LeaveGen`.
The four object inventories and Windows state inventory produce the
same 407 entry names and 578 state rows as the updated lists.

| Validation | Observation |
|---|---|
| Core pinned range check | 20 sources, 665 ranges, 2005 edits, 56 destinations, zero differences |
| Core whole-file arrival | 107 files, 403122 code tokens, 104 permitted regions including 97 adaptations, zero differences |
| Windows arrival | 153 files, 566377 code tokens, 1718 permitted regions in 76 files, 144 line rules, zero differences. Self-test passed |
| Core host suites | 152 suites each on MSVC 6.0 and Open Watcom 2, zero failing suites. Each ran 444 `test_xhci_testctl` checks and 1662 `test_xhci_adapt` checks |
| Core build and contract link | NT 4, Windows 2000, WDK 7.1 and Open Watcom completed. Each xHCI image reported 148 unresolved names, including 86 xHCI host names, zero outside the contract |
| Windows host suites | 125 suite runs, zero failures. `test_injgate` passed 37 checks each on x86 and amd64 |
| Windows state and IRQL | 5449 accesses in 34 files, zero outside the part. 1132 functions in 34 files and the one gate header function each have context and lock statements |
| Rules, fragments and text | Rules cover 215 core files. Core fragments 53 across 14 lists and Windows fragments 91 across 12 lists. Text checks passed in both worktrees |
| Windows imports | Both import gates passed for 12 binaries each. The four xHCI import sets match the pre-move baseline |
| DOS core compile | 71 xHCI translation units with the DOS release flags, zero failures |

| Image | Warning lines | Bytes | Imports | Part symbols taken | Unlisted |
|---|---:|---:|---:|---:|---:|
| x86 release | 270 | 575309 | 76 | 345 | 0 |
| x86 qemu | 272 | 673741 | 77 | 432 | 0 |
| amd64 release | 0 | 629760 | 66 | 345 | 0 |
| amd64 qemu | 12 | 1223680 | 67 | 432 | 0 |

Each surface check read 52 Windows and 74 core native objects. Each
release image contains zero of the eight sampled injection and
reader strings, and each qemu image contains all eight. The core
test unit and Windows injection unit have zero test symbols in the
two release object inventories.

The gate test uses the same admission body as the driver. It covers
no expiry, one exhausted wait with one deferral, acquisition
after 99 misses, exactly one drain and release when still eligible,
and a hold withdrawn during acquisition. Three altered admission
bodies failed as expected: fall through after exhaustion (9 failing
checks), release the unowned gate (6), and omit the deferral increment
(4). The core suite covers the actual register, reset, retry, config,
IRQ and start-hold hooks, including wrapping reset time and the
expiry drain at tolerance zero.

The Windows settings check exited 1 with the same 20 diagnostics as
T1, in the installer and boot converter. The standalone 9x Own build
with pinned class sources compiled and reached the same link failure
as T1: `RdcuSvcDevRequestsIdle`, `RdcuSvcRetryFacts` and
`RdcuSvcClockUnits`. The integrated standalone link is recorded below. The DOS result
covers compilation of the xHCI units.

T2 uses no 0080 or 0083 interface. T3 covers the remaining endpoint,
ring, event and command logic. T4 covers the internal test pre-pass
and cancellation, and removes the interim admission seam.

## Record 0082, T3

The controller fields and 52 function bodies of the endpoint, bulk,
command, race, hang and synthetic event engine move from
`src/wdm/rdcu_hcd_inj.c` and `rdcu_hcd.h` to `src/xhci/xhci_testctl.c`
and `xhci_testctl.h`. The range map partitions 1934 pinned source lines
in 100 ranges. The Windows-specific DPC enqueue helper is retired. The
core asks for deferred work through the same Windows DPC admission.

| Piece | Former Windows functions or stems |
|---|---|
| Event and endpoint hooks | EventSwallow, EventTake, EventDone, Doorbell, EpState, Withholds, Ep0Doorbell |
| Configure and dequeue races | SelectConfigure, StaleArm, RaceRing, RestartRace, RepairRace |
| Command and endpoint work | Send, OwnCommand, Deliver, Ring, Abandon, CtxDequeue, Stop, HeldRing, HeldSecond, RetrySurvives, Command, Pick, PipeFire, Service |
| Bulk and endpoint arming | BulkPipe, BulkRing, BulkKick, BulkRelease, BulkAbandon, BulkGiveUp, InTd, TdOf, BulkLoseEvent, ArmBulk, BulkHead, BulkSetDequeue, BulkStop, BulkFire, ArmEndpoint, DisarmEndpoint |
| Hang and invalidation | CmdRingReset, ResetHang, HangPlace, HangCommand, HangSubmitted, CmdDoorbell, CmdAbortWritten, HangLate, WaitLook, HangPortGone |

The Windows host provides the QEMU-only `RdcuSvcXhciTestWaitDelivery`
using the same nonalertable wait of up to one second. A posted event
can be taken after cancellation. The core withdraws an event still
pending after the wait. The off unit uses short sleeps and reads the
acknowledgement, including after a cancelled sleep. The host provider
of QSTOP is called only after the generic note and while the controller
remains locked. Stale dequeue publication rechecks slot and pipe
identity under the controller lock before arming the leaf state.

The qemu-only entries `RdcuXhciTestArmWork` and `RdcuXhciTestEpState`
keep the existing Windows dispatch and suspend callers working.
The branch stays at 0.36 and the version comment names the new wait.
The part's inventories remove 47 entry rows and 20 state rows, and
add the two interim entries. Shared command, ring and QSTOP helpers
with remaining Windows calls stay listed. The resulting lists have
362 entries and 558 state rows.

| Check | Result |
|---|---|
| Core range comparison | 20 sources, 820 ranges, 2138 edits, 56 destinations, 0 differences |
| Core whole-file comparison | 107 files, 403066 code tokens, 122 permitted regions including 115 adaptations, 0 differences |
| Core build and contract link | All four kit builds passed. Each xHCI image held 148 unresolved contract names, including 86 xHCI host names, with 0 outside the contract |
| Core host suites | 152 runs on each compiler, 0 failures. The injection suite passed 572 checks and the adapter suite passed 1662 checks per compiler |
| Core rules, fragments and text | Rules passed over 215 files. 53 fragments in 14 lists gathered. Text passed over 871 tracked files |
| Windows arrival | 153 files, 553977 code tokens, 1640 regions in 76 files, 144 line rules, 0 differences |
| Windows host suites | 125 runs passed, including 37 gate checks each on x86 and amd64 |
| Windows state and IRQL | 4624 accesses in 34 files, 1062 distinct pairs and 0 outside the part. 1080 functions in 34 files, 0 IRQL or lock gaps |
| Windows imports, fragments and text | Both imports checks passed for 12 binaries each. 91 fragments in 12 lists gathered. Text passed over 1765 tracked files |
| Windows settings | The same 20 installer and boot-converter diagnostics as T2 |
| DOS xHCI compile | 71 release units and the QEMU off unit compiled, 0 failures |

| Image | Warning lines | Bytes | Imports | Names taken from core | Unlisted |
|---|---:|---:|---:|---:|---:|
| x86 release | 270 | 575309 | 76 | 345 | 0 |
| x86 qemu | 272 | 672893 | 77 | 387 | 0 |
| amd64 release | 0 | 629760 | 66 | 345 | 0 |
| amd64 qemu | 12 | 1223680 | 67 | 387 | 0 |

The surface reading used 52 Windows objects and 74 core objects per
image. The four import sets match the pre-move baseline. The two
release builds contain no test symbol in either
injection unit and none of the eight sampled injection and reader
strings. The two qemu builds contain all eight strings.

The injection suite drives the actual event publication, deferred
take and acknowledgement, timeout withdrawal, stale-slot refusal,
hang invalidation and withheld-command notice. It checks the notice
count, controller hold and ordering after the generic hang note.
An ad hoc host model outside the tracked suites checked five Windows
wait schedules, including stop before and during the wait, each followed
by a deferred take. An ad hoc polled-wait run covered four schedules,
including clock wrap, acknowledgement and timeout after cancellation.

| Altered body | Failing checks |
|---|---:|
| Omit the delivery wait | 2 |
| Leave a timed-out injection pending | 1 |
| Publish a stale dequeue after slot identity changes | 1 |
| Tell the host about withholding before the generic note | 1 |
| Divide the reset elapsed milliseconds by 10000 again | 1 |
| Omit the leaf acquire on the retry USBSTS answer | 185 |

The integrated suspend, stream resync and raw command paths are
recorded below. The 9x Own link was not rerun at T3. There were no
guest readings. T4 moves the remaining
dispatch, hardware work and rendezvous into the admitted core pre-pass,
brackets cancellation and retires interim entries and inner gates.

## Record 0082, T4

Eight remaining bodies move from `src/wdm/rdcu_hcd_inj.c` into
`src/xhci/xhci_testctl.c`: Rendezvous, Running, PickPort, PortEvent,
Hardware, StreamApply, Fire and Poll. StreamStart and PswStep pass the
Windows reading to typed core entries for argument decoding and
publication. The remaining Clear wrapper folds into the core's
existing state clear. The map moves 298 pinned lines in 34 ranges,
including the rendezvous fields and entries from `src/hcd.h`.
Configuration's three call sites use the internal rendezvous.

The QEMU Windows work loop runs Exercise before attempting its power
gate. Its admission helper defers an exhausted pass, counts the miss
and keeps startup expiry pending. The admitted core work runs the
injection pre-pass before ordinary work. Unpowered pre-passes account
for readings and refuse hardware or synthetic controller events. The
100 ms turn service preserves the Windows nonalertable delay. The
off service uses the wrapping clock and allows polled deferred work.
The standing and transient recovery routes use the controller lock,
including with isolation off. POWER and DIRECT keep a count for
overlapping gate waiters. The first clear leaves the bit set. D0
finish, direct resume and the PnP poller grant bracket their waits.

The gate audit traced STOP to the thread join and REMOVE to the
outstanding-I/O drain. SHUT and mode 4 QSTOP raise before taking the
gate. Mode 4 cancel retains the successful query's standing route.
Mode 4 release and lifecycle stop have joined the controller thread
before taking the gate. The early reset and contract start gates run
before the new thread. The door's timeout gives a memory-only busy
answer. Existing Windows gate callers outside the test work loop
retain the host's bounded-wait fallback.

The contract remains 0.36. The part retires eight interim entries
(Take, Release, Expired, Expire, Pass, Arm, Clear and ArmWork) and
nine former Windows helper rows. StreamStart and PswStep add two
entry rows. Three core state rows leave: Hc.Quirk.Mode, InjRvLeave and
QemuResyncOff. RecoveryRequested becomes write-only and
StreamSetDeqUntrusted becomes read-only for Windows. The inventories
finish at 347 entries and 555 state rows. TestEpState still serves a
Windows suspend caller.

| Check | Result |
|---|---|
| Core range comparison | 20 sources, 849 ranges, 2180 edits, 56 destinations, 0 differences |
| Core whole-file comparison | 107 files, 403066 code tokens, 122 permitted regions, 0 differences |
| Core build and contract link | All four kits passed. The portable xHCI contract link has 54 unresolved contract services in each kit, 0 outside the contract |
| Core host suites | 152 runs on each compiler, 0 failures. The adapter passed 1662 checks per compiler. The final injection suite passed 4639 checks on each compiler |
| Core rules, lists, fragments and text | 215 source files, 347 entries, 555 state rows, 53 fragments in 14 lists and 871 text files passed |
| Windows arrival | 153 files, 552610 code tokens, 1624 permitted regions in 76 files, 144 line rules, 0 differences |
| Windows host suites | 125 runs passed. The integrated gate and next-pass rerun is recorded below |
| Windows state and IRQL | 4567 accesses in 34 files, 1056 distinct pairs, 0 outside the part. 1072 functions in 34 files, 0 gaps |
| Windows imports, fragments and text | Both import gates passed for 12 binaries each. 91 fragments in 12 lists and 1765 text files passed |
| Windows settings | The check reports the same 20 diagnostics as T3 in the installer, the data-names list and the boot converter |
| DOS xHCI compile | 71 release units and 1 QEMU off unit compiled, 0 failures |

| WDM image | Warning lines | Bytes | Imports | Names taken from core | Unlisted |
|---|---:|---:|---:|---:|---:|
| x86 release | 270 | 575309 | 76 | 345 | 0 |
| x86 qemu | 272 | 673149 | 77 | 371 | 0 |
| amd64 release | 0 | 629760 | 66 | 345 | 0 |
| amd64 qemu | 12 | 1223680 | 67 | 371 | 0 |

The four import sets match the pre-move baseline. The native surface
checks read 52 Windows and 74 core objects for each image. Each set of
126 release objects has zero test symbols. Neither release image has
any of the eight sampled test strings, and both qemu images have all
eight.

The core injection suite drove the actual pre-pass for unpowered
work, start-hold expiry, recovery timeout, event admission and route
publication between rendezvous turns. An ad hoc host run of the
actual enumeration route entries passed 4645 checks with isolation
off, including simulated stop, removal, power, direct, shutdown and
query-stop. An ad hoc run of the off provider covered two wrapping
100 ms turn schedules, one with cancelled sleeps. Both runs were
outside the tracked suites. The Windows gate test
runs the actual work admission with a model of Exercise and FIFO
arming. The door's actual admission and release branches passed
four modeled gate schedules, including timeout and retry after release.

| Altered body | Failing checks |
|---|---:|
| Post the synthetic event while unpowered | 1 |
| Run the expiry drain while unpowered | 1 |
| Enter recovery rendezvous while unpowered | 2 |
| Discard transient routes | 6 |
| Clear the first of two POWER waiters | 2 |
| Clear the first of two DIRECT waiters | 2 |
| Clear standing routes on rendezvous entry | 3 |
| Publish test routes after the isolation check | 6 |
| Enter Work after gate exhaustion | 8 |
| Run Exercise after Work | 3 |

Deleting the wait-turn provider yielded one unresolved symbol.
Defining it twice yielded one multiply defined symbol. The existing
event, endpoint and withheld-command checks ran with the new tests.
The full suite run covered the final code. The injection suite was
rerun on both compilers after extending the expiry admission case.

The standalone 9x Own build with its pinned class sources still
reported three baseline missing services: RdcuSvcDevRequestsIdle,
RdcuSvcRetryFacts and RdcuSvcClockUnits. The integrated link and the
stream, raw command and suspend paths are recorded below. There were
no guest readings.

## Integration with records 0080 and 0083

The core contract is 0.36, after the configuration queue at 0.32,
the mode-4 watchdog at 0.33 and the selective suspend machine at 0.34.
The suspend executor reads the same guarded endpoint answer as the
other core consumers. It follows record 0083's client facts and receipt
path. The Windows endpoint-answer wrapper and the unused host
start-release wrapper are retired. The command path keeps its core
start-release helper.

The stream-start milestone owns the resync override in the guarded
test record. The existing configuration queue and grant remain the
owners of stream state. Injection commands use the core raw path;
bulk stops use the core resync after reading the dequeue. A granted
stream's dequeue is protected from the synthetic short-transfer move.
An exclusive start clears the preceding epoch's bulk-loss watch under
the controller lock. The target lookups reject a missing device before
reading its departure flag.

The tracked injection suite drives the actual input, pre-pass, engine,
endpoint and command bodies on a live slot, pipe and ring fixture.
The fixture supplies client presence, command completion, a stopped
event, the dequeue context and doorbell recording. The suite covers
bulk wait, held, loss and clear, stale transfer identity, end-on-command
completion, a stopped event swallowed under the controller lock, and
raw-command use. It also drives the powered PED and OC paths, the stream
quirk flag, rendezvous clear and the interrupt register-access guard.
The gate test now drives two exhausted waits and checks both deferrals.

| Altered body | Failing checks |
|---|---:|
| Accept a replaced bulk TD after Stop | 2 |
| Omit release after the bulk Stop event | 2 |
| Skip the command that ends the fault | 5 |
| Read PORTSC from the interrupt drop path | 4 |
| Omit the PED port event | 2 |
| Carry old bulk-loss identity into a new epoch | 1 |
| Permit the dequeue command on a contract stream | 2 |
| Increment the Windows deferral only on the first exhaustion | 2 |

| Check | Integrated result |
|---|---|
| Core host suites | 159 runs per compiler, zero failures. The injection suite passed 5760 checks per compiler |
| Core build | Four kits, zero out-of-contract names. The portable xHCI contract link recorded 54 unresolved services per kit |
| Core range comparison | 28 sources, 1018 ranges, 2483 edits and 65 compared destinations, zero differences |
| Core whole-file comparisons | 105 core, 60 test and 37 qualification files, zero differences |
| Rules and lists | 223 core files, 314 entries, 472 state rows and 59 fragment files in 15 lists |
| Windows host suites | 137 runs passed. The gate suite passed 36 checks on x86 and amd64 |
| Windows arrival | 153 files, 541028 code tokens, 1649 permitted regions and 144 line rules, zero differences |
| Windows state and IRQL | 4047 accesses in 34 files, 960 distinct pairs, zero outside the part. 1006 functions, zero IRQL or lock gaps |
| Windows builds and imports | WDM release and QEMU on x86 and amd64, and EHCI release and QEMU on x86. 13 binaries per flavour preserved the exact dev import sets |
| Windows settings | The same 21 installer and boot converter diagnostics as dev |
| Standalone 9x Own | Linked against the integrated core and pinned class sources. Own host suite passed 30159 checks in each of four configurations and caught all 55 altered copies |

The two native release inventories each cover 130 objects and contain
zero injection symbols. Neither release image contains any of the eight
sampled test strings. The QEMU images each contain all eight. These are
build and host readings. Guest readings remain a separate run.
