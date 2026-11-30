# The connection manager's adapter: its host tests

What was run for design record 0051, step 6 (roadmap task 5.4; questions 540 to 546), on branch `wt/rdcutbt` from `dev` at `46435a5`, with what an independent review asked since (the carried record, the rate's arithmetic, the stack's account, each function's context): `src/usb4/rdcutbt.c` and `src/include/rdcutbt.h` at contract 0.7, with `tests/host/test_tbt_adapt.c` and `tests/host/test_tbt_park.c`. Read on the build host; no controller, no emulator and no system: every reading is a host test's, on xHCI98's fake USB4 fabric (`u4_fakefab.c`) and fake host interface (`tbt_fake.h`). Nothing of rdc-usb-windows links the adapter and nothing of it was built here.

## The suites

| Suite | On | MSVC 6.0 | Open Watcom 2 |
|---|---|---|---|
| `test_tbt_adapt` | the fake host of the contract (`fakehost.c`) | 1,566 checks, 0 failures | 1,566 checks, 0 failures |
| `test_tbt_park` | the VxD helpers' executor and switch (`hostlib/vxd`), a work stack of the size the adapter states | 83 checks, 0 failures | 83 checks, 0 failures |
| `test_fakehost` | itself, with the hooks this step adds | 2,246 checks, 0 failures | 2,246 checks, 0 failures |

`test_tbt_adapt` was also run with a host GCC under the address and undefined-behaviour sanitizers (`-m32`), 1,566 checks, 0 failures and no report.

What they cover is their head comments' and record 0051, section 8's; every bullet there has its cases. Three things are said here as they were done:

- an entry called outside work context is refused by the test's own host wrappers, as a host's rule: the adapter's entries that call no service cannot see their context;
- the settle of a suspend and of the stop parks because the test gives those pumps no budget; the start's wait, a poll pass's and a rebuilding resume's park on the stated budget of 2 ms;
- in the enumeration of a suspend and a stop, a call "inside the pass" is made at its first wait, or, where that pass does not wait, at its end; the cases named in the record are each made at their exact point by the exchange's hook.

## The mutants

Each a copy of `rdcutbt.c` (one, the quiescing, the test's own, `MUT_NO_QUIESCE`), each failing with both compilers: the sleep a stall; the cancel word ignored; `Cancelled` answering `RDCU_CANCEL_STOPPING`; the make-up dropped; the make-up read against the clock; the cancelled sleep's part credited; the asks in one word; the claim before the read of `StopWord`; a replaced ask's end not recorded; an ask carried out inside `RdcuTbtAsk`; an ask begun inside a parked pass; the teardown without its quiescing; the actions drained while parked; the clock's carry dropped. And four more: the firmware client's recovery in the pass that tells the loss, a drained port not barred, a write past the liveness gate, a block freed whose rings are not proven stopped. 18 of 18, read before the changes below. And, with a host GCC under the sanitizers alone, eight of the carried record and of the rate's arithmetic: the record not given to tier A, not taken from it, its age, its function's ids and its subsystem not checked, a replaced start's record lost, and the two ceilings of the rate wrapping, 8 of 8 caught; and nine over the record as it then stood (its handing on dropped, or kept for a start never begun alone; its mark, format and size each unchecked; the clean-up's mark kept; not given to tier A; its age; a gone interface), 9 of 9 caught. Two host interfaces run side by side, each with its own block, are a case. The write past the gate was not caught by the suite as first written, which gained a case for it.

## The figures

- **The work stack.** Measured, over a start, polls, a suspend, two resumes, a removal and the stop, with the fake fabric's model and the C library on it: 3,340 bytes with MSVC 6.0 (no optimization), 3,016 with Open Watcom 2. Summed, from the assembly listings of `rdcutbt.c` and the files of tier A it calls, compiled with MSVC 6.0 on x86 with the code flags of `build-usb.ps1`'s NT 4.0 column, by the walk of `scripts/sizes.py` (each function's frame followed through its control flow, each call adding its callee's deepest), a call through a pointer taken to every function of these files stored there:

  | Sequence | Bytes |
  |---|---|
  | `RdcuTbtWork`, the deepest (a recovery's discovery, a nested teardown at a safe point) | 4,904 |
  | the start, software, and firmware | 4,836, and 2,552 |
  | `TbtU4Poll`, and `TbtIcmPoll` | 4,776, and 3,276 |
  | a suspend, a resume, the stop | 3,820, 4,716, 3,416 |
  | the firmware client's recovery | 2,884 |

  Both clients' callbacks are counted on every path, though one client runs; a safe point's nested teardown is counted once, and the safe point inside it once more without a teardown, as tier A's `InTeardown` has it. The walk counts a recursion one level; seven functions recurse (`tbtIcmCommand`, `tbtIcmLog`, `tbtU4XdLog`, `tbtIcmOwedAfter`, `tbtIcmXdEnd`, `tbtIcmXdNow`, `tbtU4XdNow`), their further level 6,812 bytes in all, most of it networking's, which the adapter turns off: 11,716 with every one of them taken again. `RDCU_TBT_NEEDS.WorkStackBytes`, 16,384, leaves 4,668 for the host's services on that stack: a controller's deferred run nested in an inline wait (its core's poll and the log, inside the 1,124 bytes of `core-sizes.md`'s deepest path, with a completion callback that is the host's), the executor's own park, the log and an interrupt. It is provisional, and the header says so: Open Watcom's and amd64's frames were not summed (an amd64 host has threads), and no host's services were. The walk was made by a script of the reading's own over `sizes.py`'s functions; `sizes.py` itself does not read `src/usb4`.
- **The stall runs.** The longest run of stalls with no sleep between: 58,760 us while a Thunderbolt 3 device's EEPROM is read, 10,240 us across a start, a resume, a removal and a router that does not answer. `LongestRunUs` is 100,000. The fake fabric answers at once: a real host interface takes longer.
- **The stop under `RDCU_CANCEL_STOPPING`.** Its pass stalled 1,000 us, the settle made up. `StoppingRunUs` is 10,000.
- **The state.** 44,632 bytes in 32 bits (the software connection manager's 42,480 and the firmware client's 23,716 share their place), asked of `RdcuSvcMemAlloc` in one block: a host whose heap is smaller than that, as the VxD helpers' default of 64 KB shared with a controller core may be, sizes it for this.

## The other checks

- `scripts/test-usb.ps1 -Rebuild` with MSVC 6.0 and Open Watcom 2: 83 test programs with each, all exit 0.
- `scripts/build-usb.ps1`: every unit compiled with the NT 4.0 DDK, the Windows 2000 DDK, WDK 7.1's amd64 compiler and Open Watcom 2, `src/usb4/rdcutbt.c` with no warning on any; the link leaves 135 names on each, 0 outside the seam. Run before a last change of comments in `rdcutbt.c`.
- `tests/compile/build-contract.ps1`: 18 compiles on the five legs, all ok, `rdcutbt.h` among what they include, its layouts asserted.
- `check-rules.py` over `src/` and its self-test; the text check; `strip_compare.py` with both plans and its self-test, `apply_renames.py --check-map`, `ranges.py check` over `hcd-ranges.json` and `cm-ranges.json`: 0 failures.
- After the merge of `dev` at `89cd670`, at `ec4fbda`: `scripts/build.ps1` whole, passed (exit 0): 84 test programs with each of MSVC 6.0 and Open Watcom 2, all exit 0, the adapter's two suites with the counts above; `rdcutbt.c` ok on the four kits; the arrival and range checks 0 failures.
- Not run: the candidate's `run-host-tests.cmd`, any build of rdc-usb-windows, rdc-usb-dos or rdc-usb-class-drivers over contract 0.7, any emulator.
