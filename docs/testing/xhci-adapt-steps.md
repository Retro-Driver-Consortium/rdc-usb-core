# The xHCI core's adapter to the host contract, by step (design record 0061)

Build-host readings. Nothing here was read in a guest: no image runs the adapter until a host of the contract lists `RdcuCoreXhci` (record 0061, section 7), so each step is "host-only; not visible in a guest".

## Step 1: the frame

**What was read.** On branch `wt/xadapt`, the files as committed with this record:

| File | SHA-256 |
|---|---|
| `src/xhci/xhci_adapt.c` | `735c167395a18d4053c2516ce686446c39b87e04be9efb4e43069ad84698a073` |
| `src/xhci/xhci_adapt.h` | `b1389e25453a74190997b3fa08614ce65fe302ebbb833b1ea0e123b004858275` |
| `tests/host/test_xhci_adapt.c` | `06e3441a1aa6e0a5b1c5b3f6b6656520664e1439bb58c728851c3c801b3c9d97` |

**How.** Open Watcom 2's `wcc386` (`-zq -w3 -bt=nt`, `RDCU_ON_CONTRACT` defined for the suite, the fake host and the front) compiled `tests/host/test_xhci_adapt.c` (which includes `src/xhci/xhci_adapt.c`), `tests/host/fakehost.c`, `src/common/rdcufront.c`, `src/xhci/xhci_core.c` and `src/xhci/xhci_xstat.c` with the include paths `scripts/test-usb.ps1` gives an xHCI suite, and `wlink` linked them as a console program, run directly; the same command lines that script makes, called by hand on the kit's tools. Single reading.

**What was observed.** `test_xhci_adapt: 0 failures`, no violation recorded by the fake host in any case. The fake host gained a host that takes no serial lock (`SerialNoLock`, with counts of the holds and unholds, appended to `RDCU_HOST`), so that the suite holds two controllers at once; its own self-test, `tests/host/test_fakehost.c`, built the same way, read `all 2463 checks passed`. The compile of `xhci_adapt.c` alone gave only warning W202 for the unused helpers of `xhci_list.h`, as every unit of `src/xhci` that includes it.

**Altered copies.** Sixteen copies of `xhci_adapt.c`, each with one change, each built against the same suite in place of the file under test (`XHCI_ADAPT_SRC`); every one failed it:

| Copy | Change | Result |
|---|---|---|
| head-table | the head's `Core` left `RDCU_NULL` | ended abnormally |
| core-host | the core given the object in place of the host's handle | 3 failures |
| find-live | the lookup not testing the live word | 1 failure |
| claim-loss | a lost reservation taken as won | 3 failures |
| dup-check | the second create for one host not refused | ended abnormally |
| polarity | `HcdDevicePdoExists` not inverted | 2 failures |
| unhold | the serial unhold not made | 13 failures |
| serial-token | the token not the controller's entry | 7 failures |
| serial-one-host | every unhold given one entry's host | ended abnormally |
| destroy-free | the object not freed at the destroy | 6 failures |
| release-entry | the entry not given back when the core's state is refused | ended abnormally |
| dev-head | the device's head not set | ended abnormally |
| pipe-head | the pipe's head not set | ended abnormally |
| iso-lists | the packet lists over the pipe's own host part | 2 failures |
| stamp-zero | a stamp of zero left zero | 1 failure |
| tolnow | the tolerance clock read from `RdcuSvcClockMs` | 1 failure |

**Not run.** MSVC 6.0; `scripts/test-usb.ps1` itself (it finds MSVC 6.0 and Open Watcom only through environment variables); `scripts/build-usb.ps1`'s unit build on the four kits, of which the adapter is not yet a unit (record 0061, section 7, "The link check"); the whole build. These are the batch's.

## Step 2: the transfer, the cancel and the completion gate

**What was read.** On branch `wt/xadapt`, the files as committed with this record:

| File | SHA-256 |
|---|---|
| `src/xhci/xhci_adapt.c` | `fab37c1c3d1cad78bed4e62e45ac166f77d70d4859de971a611663c7440db128` |
| `src/xhci/xhci_adapt.h` | `4499fc6d98e08e6fd64d29afeded5b7652799b084eee617edd0f974f92ee57c4` |
| `src/xhci/xhci_xferio.c` | `fc4fdf6b48d4418cd73b810f30b45d4b26768fb86046b564bc12c18e2d2eed39` |
| `src/xhci/xhci_xferio.h` | `6926f3233a8c171a032fe91e1d91a54af4014c2a7f1a82bcd58681473a00a5f3` |
| `src/xhci/xhci_ctl.c` | `90fd5a5bf384d8034e56a6b58d8ea35f5e5f208fb4344c0b8adc480170990f61` |
| `src/xhci/xhci_ctl.h` | `90ec37eee96f956948d9c601f77aa1e12b2b51d6cf4347fd2da10e0fb12e3a19` |
| `tests/host/test_xhci_adapt.c` | `5c07a164f5ba2d3b1224c9b9819244f7f22ec29d248d70e38d94f78ff01d2b15` |
| `tests/host/xadapt_rest.c` | `1fc56e90955d2e55501edfe5641ed51bd2c0674b479a071021e0c27687626f33` |
| `tests/host/fakehost.c` | `b0554894883b2dc0cd0d83cdcb95a8b7475863fef292727a78ee8a8b7dc1241c` |
| `tests/host/fakehost.h` | `132fde326f3d12f4f327416535125210f563568dc8a8ce87a709f33091784758` |
| `tests/host/test_fakehost.c` | `1f50c3c8ad5560424a5c340cbcda73ffded42230d3c0fa773c119cd3944c38ff` |

**How.** Each suite built and run on the build host with MSVC 6.0 (`cl -nologo -W3`) and Open Watcom 2 (`wcc386 -zq -w3 -bt=nt`, `wlink`), `RDCU_ON_CONTRACT` defined, with the include folders and the units `scripts/test-usb.ps1` gives `test_xhci_adapt` (`tests/host/test_xhci_adapt.c`, which includes `src/xhci/xhci_adapt.c`, with `fakehost.c`, `rdcufront.c`, `xhci_core.c`, `xhci_xstat.c`, `xhci_xferio.c`, `xhci_ctl.c`, `xhci_pipe.c`, `xhci_xpipe.c`, `xhci_pages.c`, `xhci_tol.c`, `rdcukept.c` and `xadapt_rest.c`) and `test_fakehost`; the same command lines that script makes, called on the kits' tools by path, since its fallback to kits linked into the worktree's `tools\` could not be set up for this reading. While the cases were written, the same units were built with gcc on the build host's Linux layer (`-m32`) and run. Single reading each.

**What was observed.** `test_xhci_adapt: 0 failures` with each compiler, no violation recorded by the fake host and no stray stub called in any case; `test_fakehost: all 2467 checks passed` with each (2463 at step 1; the four new checks are the unlock hook's). MSVC 6.0 gave no warning for the step's files once a signed and unsigned comparison of the suite was cast; Open Watcom only W202, for the unused helpers of `xhci_list.h`, as every unit of `src/xhci` that includes it.

**The fake host's additions.** A hook run once by `RdcuSvcCtlUnlock` when the controller lock is free (`FhCtlUnlockHook`): another context that waited for the lock taking it at that point, which places a request between the gate holder's last look and a later step. Its self-test covers it.

**Altered copies.** Each one change, to `src/xhci/xhci_adapt.c`, `xhci_xferio.c` or `xhci_ctl.c`, built against the same suite in place of the file under test (the adapter's through `XHCI_ADAPT_SRC`, the others as the unit linked); every one failed it, with Open Watcom 2 and with MSVC 6.0 alike, read with the code at the hashes above:

| Copy | File | Change |
|---|---|---|
| page-offset | adapt | the first byte's page offset not taken from `PageOffset` |
| devaddr-offset | adapt | not taken from `DevAddr` |
| waiting-order | adapt | a record handed to the last waiting transfer, not the first |
| cutoff-late | adapt | the work form waiting on the pipe's number after the hardware part, not its cutoff |
| leave-early | adapt | the node leaving its list at the pass's ending step, before the callback |
| token-released | adapt | the node taken from the record `HcdIoReleased` is given |
| owed-outside | adapt | the gate's owed look and its release in two holds of the lock |
| owed-dropped | adapt | a run that finds the gate held not owed |
| publish-first | adapt | the register's live word exchanged before its host and object are stored |
| free-locked | adapt | a node freed with the controller lock held |
| alloc-locked | adapt | a node allocated with the controller lock held |
| gate-open | adapt | a transfer submitted during a cancel not gated |
| waiting-unmarked | adapt | a cancel not ending the waiting transfers of its set |
| record-unmarked | adapt | a cancel not marking its records through the core's mark |
| held-left | adapt | a held transfer's node never taken off by the wait |
| gate-count | adapt | the gate's count not let go after the hardware part |
| kept-tell | adapt | the kept notices left out of the gate |
| end-own | adapt | the adapter's own ends left out of the gate |
| keptend-nowait | adapt | the kept end taking the gate while a pass holds it |
| release-hands-gone | adapt | a closed pipe's record handed to a waiting transfer |
| done-list | adapt | the core's done list not set up by the create |
| admission | adapt | a submit accepted before admission opened |
| pipe-listed | adapt | a pipe with a node listed reported idle to its teardown |
| pipe-owed | adapt | a pipe with a hardware part owed reported idle |
| flush-gated | adapt | a pipe's last drain leaving its gated transfers |
| flush-owed | adapt | a pipe's last drain leaving an owed hardware part |
| deferred-inline | adapt | the core's work paths running the gate, callbacks in work context |
| stopwork-ignored | adapt | the stop's own work context not running it |
| fail-device | adapt | a device kept by an unproven halt leaving its waiting and gated transfers |
| hold-devaddr | ctl | a `DevAddr` record held rather than retired |
| hold-nokick | ctl | no deferred run asked after the retirement |
| map-reached | xferio | a direct record's first chunk sent to the host's map |
| pass-map-reached | xferio | a later chunk sent to the host's map |
| wait-held-busy | xferio | the abort's wait counting a held record as busy |
| retire-queue | xferio | a retired `DevAddr` record's TD left on the engine's queue |
| pages-start | xferio | a later chunk's list made from the buffer's start |

Step 1's sixteen altered copies, run again against this suite, each fail it too, with each compiler. Some copies end the program abnormally or by the time limit rather than by a failed check (`cutoff-late` and `held-left` loop in a wait that cannot end); the rest by failed checks.

**What rdc-usb-windows takes from this step**, when it moves its pin to a commit with it (nothing of it is edited here): its `src/wdm` links `xhci_xferio.c` and `xhci_ctl.c`, so its images change in those two units. Its transfers name neither `Pages` nor `DevAddr`, so the direct path and the `DevAddr` retirement are not reached there; the abort's wait (`hcdWaitCancelledOne`) now counts a record the core holds as settled, which changes its `ABORT_PIPE` (`rdcu_hcd_cfg.c`, `hcdCfgAbort`), the configuration's cancel service, the recovery's dequeue, the reset's settle and the resume's settle after an unproven halt: such a wait now ends where it waited for good before. That repository's pin move needs its object comparison (`xhci_xferio` and `xhci_ctl` the units that differ), its suites, a line in its test records naming the fix, and its arrival check over this map (the replace added for `hcd_io.c` 2710 to 2717 lies inside a range already placed in `xhci_xferio.c`, so no line moves between the two repositories). Its own reading of an `ABORT_PIPE` after an unproven halt is for the final round on the release candidates.

**Checks.** `scripts/check-rules.py`; `scripts/arrival-usbnt/ranges.py check --map scripts/arrival/hcd-ranges.json` (0 failures, every destination 0 differences); `scripts/arrival/strip_compare.py --plan scripts/arrival/src-xhci98.json` (0 differences); `scripts/refresh-arrival-sha.ps1` (no row changed); `scripts/check-text.ps1`; `scripts/check-lists.ps1`.

**Not run.** `scripts/test-usb.ps1` itself (see "How"); `scripts/build-usb.ps1`'s unit build and the object comparison of rdc-usb-windows's images; the whole build. These are the batch's. No guest: nothing runs the adapter ("host-only; not visible in a guest").

## Step 3, its first part: the lifecycle and gap T1

**What was read.** On branch `wt/xadapt3`, the files as committed with this record, by their SHA-256 (as checked out, CRLF):

| File | SHA-256 |
|---|---|
| `src/include/rdcuhost.h` | `faf1c27ec0cce4fdb23699cfe4483db91145cc30c40de12c5b1544bcdf7668e0` |
| `src/xhci/xhci_adapt.c` | `6e1cf4d6503847e06a9375d34c55d91288cca93eda3cfb82984743ce4374c466` |
| `src/xhci/xhci_adapt.h` | `6515239e59e48b55d171c98c7de887c7bf485cebad2d3a3446bf1ecc51912810` |
| `tests/host/test_xhci_adapt.c` | `e88f1ed642770cae17ca15a0ab94d310da47651f8e712060ffd95274caa9ca7f` |
| `tests/host/xadapt_life.c` | `4a0af31a9c36bd356375cd1dc340b0a3b72fb77aaad3301d173c95fec49ddcc2` |
| `tests/host/xadapt_life.h` | `ff60a72e1b4fc13b7807d66cd571fe1bdbc89c140e8457a9dd397b995c01083f` |
| `tests/host/xadapt_rest.c` | `9660cc4ba6e26e7ca4a87d307cf17e500e388f424d01105a8fe41122b4fa694d` |
| `tests/host/fakehost.c` | `8d1c400c3c440893598bb549bc82edc55417b1491518d5319c3e8886718a1129` |
| `tests/host/fakehost.h` | `cee35e530e1242ffdb2cf0e5ca5f01e7346492c9d568ccb923e884780f54c2e1` |
| `tests/host/test_fakehost.c` | `d242972ac7e8e692960f5458bb9dbe6c078d390612c59723bc958697d9f856fe` |
| `tests/compile/contract_host.c` | `85c35d8e06b00a43127415d30f9a0911a48edae642bcda6c500c25edf0a12aea` |

**How.** As step 2's: each suite built and run on the build host with MSVC 6.0 (`cl -nologo -W3`) and Open Watcom 2 (`wcc386 -zq -w3 -bt=nt`, `wlink`), `RDCU_ON_CONTRACT` defined, with the include folders and the units `scripts/test-usb.ps1` now gives `test_xhci_adapt` (step 2's, with `src/xhci/xhci_timers.c`, `src/xhci/xhci_poll.c` and `tests/host/xadapt_life.c` added), and `test_fakehost`; the kits' tools called by path. While the cases were written, the same units were built with gcc on the build host's Linux layer (`-m32`) and run. Single reading each.

**What was observed.** `test_xhci_adapt: 0 failures` with each compiler, no violation recorded by the fake host, no stray stub called and no call of `xadapt_life.c`'s fakes outside its context in any case; `test_fakehost: all 2578 checks passed` with each (2467 at step 2; the new checks are the timer lock's: its row of the grid and `CaseTimerLock`). MSVC 6.0 gave no warning for the step's files; Open Watcom only W202 for the unused helpers of `xhci_list.h`, as every unit of `src/xhci` that includes it.

**The fake host's additions** (gap T1). `RdcuSvcTimerLock` and `RdcuSvcTimerUnlock`, one controller's lock like the others, with `FhTimerHeld`; the table's check refuses, with `FH_WHY_TIMER_HELD`, every service outside the timer lock's list (`RdcuSvcClockMs`, `RdcuSvcDeferAt`, the atomic operations) while it is held, a lock of the contract among them, so a lock taken inside it is refused. Its self-test calls the lock in the grid (alone, inside each lock and the serial hold, in each context), every service of the grid with the timer lock held, and the unlock not held, by another controller and with another token.

**`tests/host/xadapt_life.c`.** Fakes of the controller sequence the lifecycle reaches (the interrupt's claim and the event drain, the controller's initialization, interrupts and stop, the flags' update, the health poll, the frame sampler's and tolerance clock's starts, staging's drain, notes and close, the retry's stop, the poller's open, grant, peek, close, revoke, containment and pass, the enumeration's service, start, drop and leave bits, the quirks' start, write and publication, the DMA retention as the core makes it), each counting its calls and checking its context, and the pure values the start reads at their defaults. `xadapt_rest.c` loses the stubs of the names the adapter now defines and of those `xadapt_life.c` fakes.

**Altered copies.** Thirty-nine copies of `src/xhci/xhci_adapt.c`, each one change, built against the same suite in place of the file under test (`XHCI_ADAPT_SRC`); every one failed it, with gcc, Open Watcom 2 and MSVC 6.0 alike. The first thirty-seven were made from and run against the files at the commit before the counters' mirrors were set (`9e8967c`), the two mirror copies (`mirror-hubspeed`, `mirror-strict`) from and against the files as committed with this record:

| Copy | Change |
|---|---|
| drain-missing | the deferred entry without the event drain |
| drain-rearm-poll | the drain re-enabling the interrupter under a polled delivery |
| timers-missing | the deferred entry without the logical timers' run |
| deferred-closed | the deferred entry running after the close |
| isr-nokick | a claimed interrupt asking no deferred run |
| port-wake-missing | a port's change not waking the work entry |
| peek-missing | no poller's peek under a polled delivery |
| stopwork-unset | the stop not setting its own work context |
| stopwork-kept | the release leaving the stop's work context set |
| pinned-freed | the start's blocks given back after the core pinned them |
| timer-lock-ctl | the timer table's lock taken on the controller lock |
| work-cancel-ignored | the work entry running its pass with the cancel word set |
| work-before-start | the pre-pass and the enumeration before a start |
| start-irq-mask | the interrupt asked of a polled start's resource packet |
| start-busy | a second start taken |
| start-settings | a setting out of place taken |
| poll-open-line | the poller opened to serve under a line |
| drain-admit-closed | the drain's admission ignoring the close |
| report-port | the failure's place given the slot as its port |
| present-gone | `HcdCtlPresent` ignoring a stop told gone |
| work-gone-ignored | the cancel word's gone not kept |
| stop-gone-ignored | a stop's gone not kept |
| timeout-setting | the command timeout not taken from the settings |
| grant-missing | no poller's grant after the start |
| delivery-line-poll | a line's start taken as polled |
| enum-unpowered | the enumeration told not powered |
| poll-values-missing | the poller's mode and periods left unset, its periods zero |
| mirror-hubspeed | the hub speed fallback's counter mirror left unset |
| mirror-strict | the command checker's counter mirror left unset |
| release-mapped | the window left the core's after the release |
| suspdown-missing | the stop not moving selective suspend's epoch |
| leave-stop-missing | the stop not telling the enumeration's waits |
| leave-clear-missing | the start not clearing the stop's word |
| counters-release | the counters' mirror not read after the release |
| timers-open-start | the start not opening the timer table |
| scratch-missing | no enumeration scratch |
| revision-offset | the PCI revision read from another byte |
| create-table-open | the create not opening the table on its host |
| create-stage-open | the create leaving staging's admission open |

Steps 1 and 2's fifty-two altered copies, run again against the suite at `9e8967c`, each fail it too, with each compiler.

Two changes were tried and are not among them, since no case can tell them from the code: `HcdSvcConfigSpace` taking a short transfer for a success (the contract answers a short read or write `RDCU_E_SHORT`, so `RDCU_OK` with fewer bytes moved is no answer the fake host can give), and the release not setting the stop's work context (the stop has set it, and a release after a failed start runs no completion). Two found the cases short on the first run with gcc and are caught since the cases were made exact: the drain's admission ignoring the close (the close's case now leaves the controller's flags as started) and the PCI revision read from another byte (the case now writes the revision at 08h by its number and another value at 09h).

**What rdc-usb-windows takes from this part**, in the pair's other commit (its branch `wt/xadapt3w`): its bus driver's pin (`src/wdm/core.commit`) moved to this branch's commit, so that it builds against `rdcuhost.h` at 0.13. It links no adapter and defines neither timer service, since none of its code calls them; its own `HcdTimerLock` stays, and none of its code calls `RdcuCtlClose`, whose context the minor narrows to deferred or work. Its object comparison and its build at the new pin are the batch's.

**The contract's compile checks.** `tests/compile/build-contract.ps1`'s msvc6, ow and wdk71 legs, made as that script makes them with the kits called by path: `contract_host.c` (as it stands and with `RDCU_TEST_BUILD` and `RDCU_REG_INLINE`) and `core_table.c` with MSVC 6.0 (`-Za -W4 -WX -Gz -Zp8`), Open Watcom 2 at both packings and WDK 7.1's amd64 compiler (`-Za -W4 -WX`); `fakehost.c` with each; `contract_ntkit.c` and `fakehost_ntkit.c` with WDK 7.1's `ntddk.h`. Each compiled with no error.

**Checks.** `scripts/check-rules.py`; `scripts/arrival/strip_compare.py --plan scripts/arrival/src-xhci98.json`; `scripts/check-text.ps1`; `scripts/check-lists.ps1`.

**Not run.** `scripts/test-usb.ps1` itself; `tests/compile/build-contract.ps1` itself and its nt4 and w2k legs; `scripts/build-usb.ps1`'s unit build; the whole build. These are the batch's. No guest: nothing runs the adapter ("host-only; not visible in a guest").

## Step 3, its second part: the power entries, the halt, the delivery, the hand-back, the snapshot and the rest of the names

Design record 0061, "Step 3 as built: its second part", on branch `wt/xadapt3b`. This repository alone: `rdcuhost.h` is unchanged. The files read, by SHA-256 (as checked out, CRLF):

| File | SHA-256 |
|---|---|
| `src/xhci/xhci_adapt.c` | `ed1575c53f36b8e10bfa2e8f74e30b5ae86c94a9035f67e7ca7de33ff816e23b` |
| `src/xhci/xhci_adapt.h` | `7d74d497abd11fe6ec50f590a1ffee31e593cd9687ba59f27d34fbecbb392083` |
| `tests/host/test_xhci_adapt.c` | `11c1bc136ae354812f27ab0434782918da62438f8bde4d985ad7c31f256262b0` |
| `tests/host/xadapt_life.c` | `898dd51ff6dccfbd474470664125332c0df661c9782a4127fd50502b286aa732` |
| `tests/host/xadapt_life.h` | `37fb9d487ec25d482d22b226298b44bef950e0815f46e0221478a475d3a628ab` |
| `tests/host/xadapt_rest.c` | `39e24d80a4524318c6d331f8955188bfdc995d97ee3a7faec92cd9193b70ba5d` |
| `tests/host/fakehost.c` | `8d1c400c3c440893598bb549bc82edc55417b1491518d5319c3e8886718a1129` |
| `tests/host/fakehost.h` | `cee35e530e1242ffdb2cf0e5ca5f01e7346492c9d568ccb923e884780f54c2e1` |

**How.** As the first part's: `test_xhci_adapt` and `test_fakehost` built and run on the build host with MSVC 6.0 (`cl -nologo -W3`) and Open Watcom 2 (`wcc386 -zq -w3 -bt=nt`, `wlink`), `RDCU_ON_CONTRACT` defined, with the include folders and the units `scripts/test-usb.ps1` gives `test_xhci_adapt` (unchanged by this part), the kits' tools called by path; and with gcc on the build host's Linux layer (`-m32`) while the cases were written. Single reading each.

**What was observed.** `test_xhci_adapt: 0 failures` with each compiler, no violation recorded by the fake host, no stray stub called and no call of `xadapt_life.c`'s fakes outside its context in any case; `test_fakehost: all 2578 checks passed` with each. MSVC 6.0 gave no warning; Open Watcom only W202 for the unused helpers of `xhci_list.h`, as in the first part.

**`tests/host/xadapt_life.c`'s additions.** A model of the registers the second part's entries touch: USBCMD and USBSTS (Run/Stop cleared sets HCH where the suite asks; HCRST clears itself and CNR, or stays set with CNR), interrupter 0's IMAN with IP written one to clear, the USB Legacy Support capability's two dwords at a fixed offset, every read all ones when the suite asks, each write counted with its context and whether the controller lock was held; the take-over's record of the capability in the start's initialization; each access counted when the extension names no window or, for an operational register, not the decode's offset, and a read from which every register reads all ones; the core's suspend (`XhciSuspendController`, SUSPENDED set) and resume (`XhciResumeController`, answering as the suite sets, a reinitialization counted with its slots invalidated, or a restore), the suspend's, shutdown's and resumed quirks with the verdicts they are given, the left command's debt, the retry's power mark (under the controller lock), selective suspend's link and the failure's record; and an order kept by a sequence number. `xadapt_rest.c` loses the stubs of `HcdBotXferRetired`, `HcdCfgFlushDevice`, `HcdDoorFlushDevice` (now the adapter's) and `HcdSvcRecordWhyLocked` (now faked, the core's `XhciCtlResumeFailed` reaching it).

**The cases.** The members not built before a start answer as a controller with no lifetime. The suspend's order (the poller revoked, the quirk, the core's suspend) and words, a second suspend refused, the work entry telling the enumeration unpowered; a restoring resume (the latch cleared, the start generation advanced, the restore's debt, the phase's end, the resumed quirks, powered, the grant after the resume, the work entry woken), a reinitializing one (the keep left pending to the work entry, the run of failed recoveries ended) and a failed one (the phase failed, the core's recovery asked and the host told); a terminal not resumed; the refusals for a controller not suspended and gone. The shutdown's latch, its quirks' verdicts (ready, not in D0, not started) with the switchover allowing them, no suspend or stop. The halt's one write (Run/Stop cleared, the other bits kept, no reset, no lock), its bound of 32 ms by stalls, its keep told once, all ones. The delivery's moves both ways inside the interrupt's exclusion with the lock held (INTE and IE cleared with a pending IP left; IE then INTE set), the poller opened to serve and granted, its service revoked on the way back, the interrupt entry answering none after a move to polling, the refusals (a mode that is neither, a polled start switched on, failed, suspended) and all ones either way. The hand-back: busy before the release; the reset (one HCRST write, RsvdP as read) before the one write of the capability (OS Owned cleared, its other bits kept); the Command register put back from `PciCommand` with its other bits as read; `NOTIFIED`, the outcome kept on a second call with nothing written; not halted refused; a reset that does not complete (`RESET_FAILED`, bus mastering off, nothing offered) tried again to `SILENT`, no Command write with no `PciCommand` read; no capability, then a restart refused before the core's start, not acquired; a failed start with nothing claimed; a failed start whose take-over found the capability and wrote nothing, not acquired with nothing written; the memory kept; gone; and, owed, then a restart refused before the core's start, the hand-back through that start's window and the owing start's offset (every register access checked against both), with the controller gone before the reset, after its write, at USBLEGCTLSTS and at the Command register, each refused with nothing more written and still owed, then relinquished. The snapshot's copy, at most `max` bytes, its refusals, from deferred context. The blocks of the streams and rings (page-aligned from an address not on a page, given back, kept while pinned, a keep telling the host, a refusal), the settle clock, and the features off (the Bulk-Only words, the link's init and departure, the samples and passes changing nothing, the soft retry's contention by each of its four words).

**Altered copies.** Sixty-five copies of `src/xhci/xhci_adapt.c`, each one change, built against the same suite in place of the file under test (`XHCI_ADAPT_SRC`); every one failed it, with gcc, Open Watcom 2 and MSVC 6.0 alike, `snap-max` by the program's abnormal end (its copy of the whole block into the null buffer of the members' case), each other by a failed check. Made from and run against the files above:

| Copy | Change |
|---|---|
| susp-no-revoke | the suspend not revoking the poller's service |
| susp-quirk-after | the suspend's quirk after the core's suspend |
| susp-flag-unset | the suspend not marking the controller suspended |
| susp-phase | the resume's phase not set pending |
| susp-retry-arg | the retry's power mark given a resume's argument |
| susp-busy | a second suspend taken |
| powered-ignores | `HcdCtlPowered` ignoring the suspend |
| work-powered | the work entry telling the enumeration powered while suspended |
| resume-latch | the resume not clearing the shutdown's latch |
| resume-terminal-ignored | a terminal resumed |
| resume-fail-silent | a failed resume not asking the core's recovery |
| resume-keep-phase | a resume with nothing reinitialized not ending the phase |
| resume-no-grant | no poller's grant after the resume |
| resume-no-wake | the work entry not woken |
| resume-left | no left command's debt after a restore |
| resume-failures | the run of failed recoveries not ended by a reinitialization |
| resume-gen | the start generation not advanced |
| shut-latch | the shutdown not setting its latch |
| shut-psw | the quirks told the switchover held |
| ready-d0 | a suspended controller's verdict ready |
| halt-rs | the halt's write leaving Run/Stop set |
| halt-bound | the halt's poll stopping after 1 ms |
| halt-keep-each | the keep told at every halt not seen |
| halt-no-keep | no keep told |
| halt-unmapped | a controller with no window answering not halted |
| deliv-no-sync | the move to polling outside the interrupt's exclusion |
| deliv-hostpolled | the host's move not marked |
| deliv-ip-cleared | a pending IP cleared by the move |
| deliv-no-open | the poller not opened to serve |
| deliv-back-no-revoke | the poll's service not revoked on the way back |
| deliv-back-inte | INTE not set on the way back |
| deliv-param | a polled start switched on |
| deliv-already | a move to the mode already in force made again |
| deliv-gone-back | all ones on the way back taken as live |
| interrupt-polled-claim | the interrupt entry claiming after a move to polling |
| bios-no-halt-check | the hand-back resetting a controller not halted |
| bios-cmd-valid | the Command register written with no `PciCommand` read |
| bios-cmd-master | bus mastering not put back |
| bios-no-busmaster-off | a reset that did not complete leaving bus mastering on |
| bios-saved-state | the saved image left valid after the reset |
| bios-owed-kept | the controller still owed after its hand-back |
| bios-smi-bit | `NOTIFIED` whatever bit 13 reads |
| bios-os-owned | OS Owned not cleared |
| bios-start-owed | the start not recording the controller owed |
| bios-nocap | no capability and nothing acquired swapped |
| bios-hcrst-defined | the HCRST write carrying the other defined bits |
| bios-busy | a hand-back before the release taken |
| snap-max | the snapshot copying past `max` |
| stream-free-pinned | a block freed while the core's pin keeps the memory |
| stream-align | a block asked 16-byte aligned |
| settle-clock | the settle clock in microseconds |
| susp-init-state | a new device's link not made |
| susp-gone | a leaving device's link not made gone |
| retry-contended-paused | the soft retry not yielding to a paused pipe |
| bot-reopen | the reopening leaving the latch set |
| bot-retired | the bus's own transfer not marked done |
| start-pcicmd | the start not keeping `PciCommand` |

| bios-claim-unread | a capability found and not claimed counted owed |
| bios-none-kept | a restart refused before the core's start keeping the last start's "no capability" |
| bios-opoffset | the hand-back reaching the registers with the extension's offset, not the owing start's |
| start-base-late | the start giving the window only after what may fail |
| bios-gone-before | a controller gone before the reset taken as a reset that did not complete |
| bios-gone-after | a controller gone after the reset's write taken as one that did not complete |
| bios-legctl-ones | USBLEGCTLSTS read as all ones still offered |
| bios-cmd-ffff | a Command register read as FFFFh written |

Four found the cases short on their first run with gcc and are caught since the cases were made exact: `bios-saved-state` (the case now marks the image valid before the hand-back), `stream-align` (the fake host's next free address is now not on a page), `bios-busy` (its text was found twice; it is now the hand-back's own refusal) and `bios-gone-after` (the case now checks the Command register and the saved image left as they were).

**The earlier copies.** The ninety-one altered copies of steps 1 and 2 and of step 3's first part were run again with gcc alone against this part's suite at its first commit (`918e3d8`): eighty-seven built and failed it; four were not made, their text found twice (`start-busy`, `delivery-line-poll`, `suspdown-missing`, whose lines this part's code repeats) or no longer found (`enum-unpowered`, whose call this part changes). Single reading.

**Checks.** `scripts/check-rules.py`; `scripts/arrival/strip_compare.py --plan scripts/arrival/src-xhci98.json` (104 files, 69 permitted regions, 0 differences); `scripts/check-text.ps1` (682 files); `scripts/check-lists.ps1`.

**Not run.** `scripts/test-usb.ps1` itself; `scripts/build-usb.ps1`'s unit build; step 5's link of the adapter with no name left unresolved (not yet written); the whole build. These are the batch's. No guest: nothing runs the adapter ("host-only; not visible in a guest").



## Step 4: the device layer

**What was read.** On branch `wt/xadapt4`, after step 3's first part was merged into it, the files as committed with this record:

| File | SHA-256 |
|---|---|
| `src/xhci/xhci_adapt_dev.c` | `0aa7d0a7bfaebbbe5807fab30df0b2b83f20f4b074d7d38f9d36f4d4f5528761` |
| `src/xhci/xhci_adapt.c` | `730a1eb8220ae7e73f682d1aa61fe526eaebc1eed8d5758e30e181107d476478` |
| `src/xhci/xhci_adapt.h` | `88b7b8989f531e13c75e9ffd7423a1126f62cdf92d66f9b115993802a7112588` |
| `tests/host/test_xadapt_dev.c` | `da7c4a72b0e7c7557031733ad810cea5c830a6292ed36c119e8da07d5a312610` |
| `tests/host/xadapt_devrest.c` | `286685fcb5cf291f7a5bcc8a11d2da4ec9f26c9f448dc94a3f260b825e23a6ae` |
| `tests/host/test_xhci_adapt.c` | `a26b16d3728fa1eaafc287aac730955f0201f427ef5e432e5bbb2753a05c35c9` |
| `tests/host/xadapt_rest.c` | `9660cc4ba6e26e7ca4a87d307cf17e500e388f424d01105a8fe41122b4fa694d` |
| `tests/host/xadapt_life.c` | `4a0af31a9c36bd356375cd1dc340b0a3b72fb77aaad3301d173c95fec49ddcc2` |
| `tests/host/fakehost.c` | `8d1c400c3c440893598bb549bc82edc55417b1491518d5319c3e8886718a1129` |
| `tests/host/fakehost.h` | `cee35e530e1242ffdb2cf0e5ca5f01e7346492c9d568ccb923e884780f54c2e1` |

**How.** Each suite built and run on the build host with MSVC 6.0 (`cl -nologo -W3`) and Open Watcom 2 (`wcc386 -zq -w3 -bt=nt`, `wlink`), `RDCU_ON_CONTRACT` defined, with the include folders and the units `scripts/test-usb.ps1` gives each: `test_xhci_adapt` (its units as step 3's first part has them, with `src/xhci/xhci_adapt_dev.c` and `tests/host/xadapt_devrest.c` added) and `test_xadapt_dev` (`tests/host/test_xadapt_dev.c`, which includes `src/xhci/xhci_adapt_dev.c`, with `fakehost.c` and `rdcufront.c`); the same command lines that script makes, called on the kits' tools by path. The same units were also built with gcc on the build host's Linux layer (`-m32`) and run. Single reading each.

**What was observed.** With each of the three compilers, `test_xhci_adapt: 0 failures` and `test_xadapt_dev: all passed`, no violation recorded by the fake host and no stray stub called. MSVC 6.0 gave no warning for `xhci_adapt_dev.c` or `xadapt_devrest.c`; Open Watcom only W202 for the unused helpers of `xhci_list.h`, as every unit of `src/xhci` that includes it.

**Altered copies.** Fifty-one copies, each with one change, 48 to `src/xhci/xhci_adapt_dev.c` (built against both suites, the first through `XADAPT_DEV_SRC`, the second as the unit linked) and 3 to `src/xhci/xhci_adapt.c` (against `test_xhci_adapt`, through `XHCI_ADAPT_SRC`); every one failed a suite with MSVC 6.0, with Open Watcom 2 and with gcc alike, three of them (a scratch not tested before a control transfer, a scratch not tested before the copy, an answer's storage not tested) by the program's abnormal end rather than a failed check:

- the device layer: the two policies' forms swapped; a withdrawal of any request with `GET_DESCRIPTOR`'s request code; `wLength` against `length` not compared; an OUT data stage taken; the scratch's limit not checked; any policy taken; the absence not refusing a control transfer; the stop (`Started`), the controller gone (`Gone`), the cancel word not read, or read for its gone reason alone, admission, the shutdown or the scratch not checked; the scratch's count left by a STALL, not kept after a success, not cleared, or cleared only after the SETUP's test; the count not clipped to the data stage; a STALL answered as a failure, an abandonment as not sent; the copy's `max` ignored; SuperSpeedPlus dropped; low speed answered as full, an unknown class as high; the absence not refusing the information; a hub's port taken from the record's root port; the hub's record given as the parent in place of its handle; a hub's route string answered 0; a configuration length given with no configuration; the answer not cleared first; `MaxControl` 65536; `QueueOk` false; the serial descriptor's length short by its header, its type not 3, made from an unusable serial id, or one character short at the longest; the generation not taken from the count; a presentation leaving the device absent; a withdrawal not marking it; the transfer limit one byte larger; the control limit applied to bulk pipes; a page list's offset not counted against `SgMax`, an offset of a whole page taken, one page fewer than covered taken; no default pipe; the answer's storage not tested;
- the adapter: the presentation's words not set by a presentation, nor the absence by a withdrawal, the submit's limits not called.

**Checks.** `scripts/check-rules.py`; `scripts/arrival/strip_compare.py --plan scripts/arrival/src-xhci98.json` (0 differences); `scripts/check-text.ps1`; `scripts/check-lists.ps1`.

**Not run.** `scripts/test-usb.ps1` itself (see "How"); `scripts/build-usb.ps1`, of which neither adapter unit is a unit (record 0061, section 7, "The link check"); the whole build, the batch's. No object comparison: rdc-usb-windows links neither adapter unit, so no image of it changes. No guest: nothing runs the adapter ("host-only; not visible in a guest").


## Record 0050's pair 6 (record 0061, section 12)

**What was read.** On branch `wt/pair6b` (rdc-usb-core `dev` at `7ebfbb6` with `wt/xadapt4` at `02b2335` merged, `3255740`), the files as committed:

| File | SHA-256 |
|---|---|
| `src/xhci/xhci_core.c` | `bcbb7b59443cb7032ea918275537a663f09a689e85524d2b888c236106f7c5d4` |
| `src/xhci/xhci_cfgctl.c` | `92427644f0161780c0c24fd22051eedf11fc5ad9d3e2c51894e30c60f9b6b6eb` |
| `src/xhci/xhci_enumctl.c` | `49c0eb82a8e81694f73f2081b935bae8cd9de7a7928f9a92128733f7e116fba9` |
| `src/xhci/xhci_adapt.c` | `7374893ac2db8d58de28288f2ce7cfce834736050d5114ebc3102c456436f212` |
| `tests/host/test_xhci_cfgctl.c` | `30e947e4f930c61bb06df3a09b1af91fb3d465f6c9cffc059261e153c651a64b` |
| `tests/host/test_xhci_enumctl.c` | `1f9cd0e4e264693096a5adfd3d7b7bdc32cb533055570c2d3cbd2812a8a2e6fd` |
| `tests/host/test_xhci_corestate.c` | `fe474ad27e07e79c5aaf39cdf9c6d312427176ffdc8c79eb25a130e2f9e81d73` |
| `tests/host/test_xhci_ctl.c` | `00933a9e653ab294336e029acee66c367bc8603b22c946a617376a534636987e` |

**How.** Every suite of `scripts/test-usb.ps1` built and run on the build host with MSVC 6.0 and Open Watcom 2 by that script, single reading; the 24 xHCI suites whose files the pair touches (`test_xhci_timers`, `_dmakeep`, `_poller`, `_adapt`, `test_xadapt_dev`, `test_xhci_corestate`, `_ep0ctl`, `_enumctl`, `_cfgctl`, `_xfermark`, `_iso`, `_fill`, `_ctl`, `_gate`, `_stagecopy`, `_claim`, `_done`, `_gone`, `_plan`, `_promote`, `_wideopen`, `_hubctl`, `_stageopen`, `_pages`) also built with gcc on the build host's Linux layer (`-m32`, the units and include folders that script gives each) and run.

**What was observed.**

- At `a69b9cb`, the pair's first commit: with MSVC 6.0, every suite passed, 133 of them (the VxD helpers' suites not built, NASM not linked into the worktree's `tools` then); with Open Watcom 2, every suite but `test_xhci_ctl`, which failed two checks of its ownership case ("only the retired record completed", "no completion and no notice more"). The same suite built from `dev` at `7ebfbb6` with Open Watcom 2 passed, and the two builds' code of `xhci_ctl.c` disassembled the same: only the order of the suite's statics differed. The case set the default pipe's `XferCount` to 5 and used its fifth record, past the four of `HCD_PIPE_XFERS`, in the device's `Pipes[]`, which the hold walks next; so its end depended on what lay there. Fixed in the test (`178360b`): the case uses the four records.
- At `178360b`, NASM linked too: 143 suites with each compiler, every one exit 0 with 0 failures, `test_xhci_ctl` included. MSVC 6.0 warned once, C4101 for an unused local of `HcdHubPortDisable` in `xhci_hubctl.c`, a function the pair does not touch; Open Watcom 2 only W200 and W202 for unused helpers and fakes, `test_xhci_enumctl`'s five the same as at `dev`.
- With gcc, the 24 suites: 0 failures each, before and after the fix.
- No violation recorded by a fake host and no stray stub called in the suites the pair touches; the stubs that stood for the six interim names now stand for the contract's services (`RdcuSvcWakeWork`, `RdcuSvcMemAlloc`, `RdcuSvcMemFree`, `RdcuSvcSerialHold`, `RdcuSvcSerialUnhold`) or the core's `XhciMemFree`.

**New cases.** `test_xhci_cfgctl`, the replay's end (`hcdCfgReplayResume`) with a kept device's serial: with no twin, the hold, the pipes' unpause inside it under the controller lock, the unhold after the lock is let go, then the release; with a twin, the hold and its unhold at once, 0 and nothing unpaused; each hold by the host's handle and the device's host part, with no lock held. `test_xhci_enumctl`, the resume keep's serial (`hcdRkeepFlags`): one hold balanced by its unhold, by the host's and the device's handles, no lock held, a unique serial counting and a twin's not; no hold for a device with no serial. `test_xhci_corestate`: the core's free given NULL calls no `RdcuSvcMemFree`.

**Altered copies.** Nineteen copies, each with one change, built with gcc (`-m32`) against the suite named and each failing it with a failed check: in `xhci_enumctl.c` the uniqueness's unhold dropped, its answer turned, the record given as the device's handle, the twin's polarity at the call (`test_xhci_enumctl`); in `xhci_cfgctl.c` the replay's hold given the record, the twin path's unhold dropped, the unhold made under the controller lock, the resumed path's unhold dropped, a hold taken twice (`test_xhci_cfgctl`); in `xhci_core.c` the free's NULL test dropped, the free giving nothing back (`test_xhci_corestate`); in `xhci_hubctl.c` the wake given no host (`test_xhci_hubctl`); in `xhci_ctl.c`, for the fixed case, a held record not told kept to the completion pass, a retired record held (`test_xhci_ctl`); and five of rdc-usb-windows's `rdcu_hcd_csvc.c`, in its record. They were not built with MSVC 6.0 or Open Watcom 2. No copy covers the wakes of `xhci_devev.c`, `xhci_enumctl.c`, `xhci_xferio.c` and `xhci_poller.c`, whose cases count no wake (the poller's port-event path is reached by no case): those calls are held by the map's comparison and the object comparison.

**Checks.** `scripts/arrival-usbnt/ranges.py check --map scripts/arrival/hcd-ranges.json`: 15 files, 419 ranges, 1754 edits (the fragment's 39 gathered), 0 failures, every destination 0 differences. `scripts/arrival/strip_compare.py --plan scripts/arrival/src-xhci98.json`: 104 files, 0 differences. `scripts/check-rules.py`, `scripts/gather-fragments.py check`, `scripts/check-text.ps1` and `scripts/check-lists.ps1`: no fault.

**Object comparison.** `scripts/objcompare.py --base-rev 3255740` (its own `scripts/build-usb.ps1` builds of both trees, every kit found; the second link's list of `xhci-host-names.txt` held by that script, the six names gone): 95 units, 4 kits (nt4, w2k, wdk71, ow), 348 objects the same, 32 differing: `xhci_core`, `xhci_cfgctl`, `xhci_devev`, `xhci_enumctl`, `xhci_hubctl`, `xhci_poller`, `xhci_staging` and `xhci_xferio` with each kit, the units the pair edits. For `xhci_devev`, `xhci_hubctl`, `xhci_poller` and `xhci_xferio` the listing shows only the calls' targets changed (`HcdThreadWake` to `RdcuSvcWakeWork`, `HcdPoolAlloc` to `RdcuSvcMemAlloc`, `HcdPoolFree` to `XhciMemFree`), and for `xhci_staging` too but with WDK 7.1's amd64 compiler, whose code there is 16 bytes longer (inferred: the size widened to the 64-bit `RDCU_SIZE` for `RdcuSvcMemAlloc`; not read from a listing); `xhci_core`, `xhci_cfgctl` and `xhci_enumctl` change their code (`XhciMemFree`, the replay's hold, `hcdSerialUnique`).

**Not run.** The whole build, the batch's. No guest ("host-only; not visible in a guest"; record 0061, section 12).


## Step 5: the presence word and the link

**What was read.** On branch `wt/xadapt5` (rdc-usb-core `dev` at `d3a3a82` with `wt/xadapt3b` at `fc95961` and `wt/pair6b` at `f39962b` merged, then `889bcfd`, a suite's call of `HcdPoolFree`, which pair 6 took out of the core, made `XhciMemFree`), at `34eb00b`, the files as committed:

| File | SHA-256 |
|---|---|
| `src/xhci/xhci_adapt.c` | `59bcf45b452169ef1b3876c3e029fa2d34063d0d833f5bd455ac1008883387da` |
| `src/xhci/xhci_adapt_dev.c` | `a5eb93713d3c67645b317b49960932c9c717f9c0357a3e3b83a0122b935a6adf` |
| `src/xhci/xhci_adapt.h` | `fad640c3f7a83a2796ea06455506107a2de2030643964a5a9da717da8f487580` |
| `tests/host/test_xhci_adapt.c` | `edb6352b0e92243c6bb6bbae3861e04c5a213922cab4d7d724577caef6e1abc3` |
| `tests/host/test_xadapt_dev.c` | `a60d9ca413db0915e5b4af8ff2db28a02874f6559d674b8ca9e74f07f3eab514` |
| `scripts/build-usb.ps1` | `149ae0331260d3f2f54e22d817875b48001cba915af7240fa0fffda18698167b` |
| `tests/compile/xhci_image.c` | `7434f8992c9d865e8df2c21f2e2e82d792e34d1898694d34929720e8a2ec0a65` |

**How.** `scripts/test-usb.ps1` on the build host with MSVC 6.0 and Open Watcom 2, the kits linked into the worktree's `tools` folder: once with `-Rebuild` before the dormant keep's change (question 1347) and once after it, the second rebuilding the suites whose inputs had changed and reusing the rest. `scripts/build-usb.ps1` with every kit (nt4, w2k, wdk71, ow), twice the same way. `test_xhci_adapt` and `test_xadapt_dev` also built with gcc on the build host's Linux layer (`-m32`, the units and include folders that script gives each) while iterating. Single reading each.

**What was observed.**

- `scripts/test-usb.ps1`: 136 suites with each compiler, each exit 0 with 0 failures, both times; `test_xhci_adapt: 0 failures` and `test_xadapt_dev: all passed` with each. The VxD helpers' suites were not built (NASM not linked into the worktree's `tools`), so the script's own exit was 1 for that alone. Open Watcom 2 gave `test_xhci_adapt` 21 warnings, each W202 for an unused helper of `xhci_list.h`; MSVC 6.0 none.
- `scripts/build-usb.ps1`: exit 0. Every unit compiled with every kit, `xhci_adapt.c` and `xhci_adapt_dev.c` among them (Open Watcom only W202 for the unused helpers of `xhci_list.h`, as every unit of `src/xhci` that includes it), and the four units of `src/common` and `tests/compile/xhci_image.c` in their contract form. The first link, of `src/` without the adapter: 170 unresolved with each kit, 102 of them the names of `xhci-host-names.txt`, 0 outside the seam. The second, `hsvc_contract.c`: 33 unresolved, 0 outside. The third, the xHCI core on the contract: 47 unresolved with each kit, every one an `RdcuSvc` service of `rdcuhost.h`, no name of `xhci-host-names.txt`, of the seam or of anything else.
- No violation recorded by the fake host and no stray stub called in `test_xhci_adapt`.

**New cases.** In `test_xhci_adapt`'s presentation case: a device never presented, withdrawn, is not told absent, answered 0, its `Absent` set; a withdrawal of no device, 0; a refused presentation leaves `Presented` and `PdoGroup` 0 and is not told absent after; a presentation sets `Presented` and gives `PdoGroup` the generation; the withdrawal clears the word once, keeps the group and answers the host's ticket, a second report telling the host nothing; a presentation again a new generation and a new group; the dormant keep clears the word of a device in the slot table's last entry, which is then not told absent; a keep for a host with no controller tells the host and nothing more; after the review, a success other than `RDCU_OK` (1) passed back to the core, `Presented` and `PdoGroup` left 0 and not told absent after. In `test_xadapt_dev`: the generation passing over 0 at the count's wrap.

**Altered copies.** Fifteen, each with one change, each caught (the last of each kind below made after the review, "After the review"). Twelve of the two units, built with gcc (`-m32`) against both suites, each failing `test_xhci_adapt` or `test_xadapt_dev`: `Presented` not set by a presentation taken; `PdoGroup` not given the generation; the word and the group set by a refused presentation; every device told absent; the word left set by the withdrawal; the group cleared by it; the generation 0 kept at the wrap; no test for a device not given (the program's abnormal end); `Absent` set only for a presented device; the dormant keep leaving the word set; the keep passing over the slot table's last entry; any success not negative taken as a presentation. They were not built with MSVC 6.0 or Open Watcom 2. Three of the link check, each a copy of `scripts`, `src` and `tests/compile` with `scripts/build-usb.ps1 -Kit ow`, each exit 1 with the third link's fault named: `HcdTolNow`'s definition renamed in the adapter ("OUTSIDE THE CONTRACT: HcdTolNow"), and `tests/compile/xhci_image.c` left out of the link ("OUTSIDE THE CONTRACT: RdcuCoreList"); a second `RdcuCoreList` defined in `xhci_adapt_dev.c` (the third link's summary naming "other link errors", Open Watcom's W1027, exit 1; the same copy had passed, exit 0, before the review's fix).

**Object comparison.** `scripts/objcompare.py --base-rev 889bcfd` (its own `scripts/build-usb.ps1` builds of both trees, every kit found): 97 units, 4 kits, 388 objects the same, 2 differences: `xhci_adapt.c` and `xhci_adapt_dev.c`, "a unit of one tree alone", the two units this step adds to the script's list. No object of the first link changed.

**Checks.** `scripts/check-rules.py`; `scripts/arrival/strip_compare.py --plan scripts/arrival/src-xhci98.json` (104 files, 0 differences); `scripts/gather-fragments.py check`; `scripts/check-text.ps1`; `scripts/check-lists.ps1`: no fault.

**Not run.** The whole build, the batch's. No guest: nothing runs the adapter until a host lists `RdcuCoreXhci` ("host-only; not visible in a guest"); the first host of the contract to list it is rdc-usb-dos's (task 4.10). rdc-usb-windows links no adapter unit and nothing of it changes, so it has no reading for this step.

**After the review.** An independent review of the build script found two faults of the link helper that the third link took over, older than this step: a link error other than an unresolved name was only printed, and a name was matched to the list of services without case. `scripts/build-usb.ps1` (SHA-256 `0ac40438153f76d2b98038a91e6b3f8a1be9b0bb7f965f92f44cc450843d9dd3`) now fails each of its three links on any such error, Open Watcom's W1027 (a name defined twice, the second ignored) among them, and compares names with case; and, at the review's suggestion, `test_xhci_adapt` (`10895e9ff8a8cdf6c83f0cc37df996df3de1e455b082ffaaf4635a7ee2f1636f`) gained the case of a success other than `RDCU_OK`. Read again, single: `scripts/test-usb.ps1` with MSVC 6.0 and Open Watcom 2, `test_xhci_adapt: 0 failures` with each, the other suites reused and 136 with each compiler exit 0; `scripts/build-usb.ps1` with every kit, exit 0, the three links as above (170 unresolved, 102 of them the host names, 0 outside; 33; 47, every one an `RdcuSvc` service) and no other link error; the gcc altered copies again, the twelve each caught.

**With `dev` at `31421af` merged** (core batch 18, which carries step 3's second part and pair 6 as this branch merged them, with record 0063's step 1 and record 0056's step 8), read again, single: `scripts/test-usb.ps1 -Rebuild`, 137 suites with each compiler, each exit 0 (the VxD helpers' suites not built, as above); `scripts/build-usb.ps1` with every kit, exit 0, the three links 170, 33 and 47 unresolved as above with no other link error; `scripts/objcompare.py --base-rev 31421af`: 98 units, 4 kits, 392 objects the same, the 2 differences `xhci_adapt.c` and `xhci_adapt_dev.c`, units of this tree alone; the text, list, rule and arrival checks again, no fault.
