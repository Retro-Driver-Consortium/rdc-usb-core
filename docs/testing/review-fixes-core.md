# Fixes from a code review of contract 0.2, and bus mastering at the start (records 0005, 0016, 0018, 0019, 0024)

What was run for the fixes a code review of the contract 0.2 work (`8988115..7b095e2`) asked for, and for record 0018, section 8 (bus mastering turned on by the start), and the log formatter's `%p` (record 0005, section 4), on branch `wt/core-revfix`: the fixes at `609044f` (from `dev` at `7b095e2`), `dev` merged at `5f5b938` (record 0021), section 8 at `26b5576`, `dev` merged at `5597381` (record 0023) and `8d3c1dc` (the core's own build), the formatter's fix at `65c2849`, `dev` merged at `24ccd4f`; and what was read. Host tests and compiles on the build host; the harness in QEMU, emulator readings, each configuration once on each of two trees. No reading on a physical controller.

## The findings

| # | Finding | Read in the code | Fix | Record |
|---|---|---|---|---|
| 1 | A worker's read-modify-write of the run bits undoes a halt already reported: EHCI's doorbell (`AsyncWaitAdvance`, `USBCMD` with IAAD written from a value read before the halt), OHCI's list unlink (`EdUnlink`, `HcControl` read, a 2 ms sleep, the value written back with USBRESET's state overwritten) | real, both | a halt mark set under the lock by the host's halt and the fatal error's; both read-modify-writes made under the lock and only while the mark is clear; OHCI's list enables given back on a new read | 0018, section 7.2 and question 6; 0016 |
| 2 | `QhUnlink` answers "proven free" for a periodic queue head before it reads `Removed`, so a removed EHCI's interrupt transfer on client pages ends without the fence and its queue head is freed | real | the mark read first, so the periodic branch goes the asynchronous one's way to `QhKeep` | 0018, section 3.3 |
| 3 | `XhciStreamsOpen` frees the stream array and rings when its Configure Endpoint fails because the controller was removed or failed during the wait | real | the failure branch asks `XhciKeepMemory`; kept, the streams leave the endpoint unfreed; a stream open refused on `DmaKept` too | 0019 |
| 4 | UHCI and OHCI give a closed pipe's descriptors back to the shared DMA pool after a fatal error whose halt was not seen (`DmaKept`) | real | nothing given back on `DmaKept` (UHCI's queue head and TDs and isochronous TDs; OHCI's ED and TDs left on `Zombie` unreaped, its isochronous ring) | 0018, section 3.2, item 6 |
| 5 | An OHCI ED closed with a TD out is off its list and not yet on `Zombie` for a moment; a poll then finds its TD in no list and the walk, ending there and acknowledging the queue, drops the rest of the done queue | real, both parts | the ED put on `Zombie` in the same locked step that takes it off its list; the walk holds an unknown address (not acknowledged, walked again next time) and drops the rest only after 16 walks | 0024 and its question 4 |
| 6 | TD Size of a TRB counted from the bytes after it, wrong when a piece is not a whole number of packets (100 bytes at 1FFC1h, packets of 64: 1, where the specification gives 2) | real (control data stage and bulk path alike) | TD Size = the TD's packets less the whole packets sent to the end of the TRB, 0 on the last (xHCI 1.2, section 4.11.2.4) | 0019, G7 |
| 7 | The log formatter's `%p` (`src/common/usbutil.c`, `UsbVFormat`) read its argument as a `ULONG` and printed 8 digits: on an amd64 build it took half the pointer and every later argument of the line was misread | real | `%p` read as a pointer, printed at the pointer's full width (16 digits on a 64-bit build) | 0005, section 4 |
| - | Bus mastering turned on by discovery before the start halts and resets a controller left running (the maintainers' scope for this work) | as stated | discovery turns on the decoding only; each start turns bus mastering on after its reset, before it runs | 0018, section 8 and question 7 |

## The tests, before and after

Each figure is the test built with MSVC 6.0 and run; "before" is the core as it stood before the fix (the fix's file put back as on `dev`) or, where named, a copy altered in one place.

| Test | Cases added | Before | After |
|---|---|---|---|
| `test_ehci_stop.c` | finding 2: a removed controller's interrupt pipe with a transfer on client pages, fence done and refused; finding 1: the halt made between the doorbell's read of `USBCMD` and its write, the lock modelled | 7 failures (6 of finding 2, 1 of finding 1) | 0 |
| `test_irq_ohci.c` | finding 4: nothing given back on `DmaKept`; finding 1: the halt during the unlink's sleep and between its read and write of `HcControl` | 4 failures (2 of each); the unlink's first write moved out of the lock: 1 | 0 |
| `test_irq_uhci.c` | finding 4 | 2 failures | 0 |
| `test_ohci_done.c` | finding 5: a close during a poll's walk; an address unknown at one walk and known at the next; the unknown address held 15 walks | the core before does not build it (`DONE_WAIT_WALKS`); the ED listed on `Zombie` after the unlock again: 3 failures; `DONE_WAIT_WALKS` 1: 3 failures | 0 |
| `test_xhci_gaps.c` | finding 3: removed during the wait (fence done, refused), failed with the halt not seen; finding 6: a data stage and a bulk transfer at 1FFC1h | 9 failures (7 of finding 3, 2 of finding 6) | 0 |
| `test_format.c` (new) | finding 7: `%p` at the pointer's width, the next argument read right, a pointer's high half, a null pointer, the other conversions | 32-bit (MSVC 6.0, Open Watcom 2): 0 failures before and after (one width); 64-bit, built by hand with WDK 7.1's amd64 compiler (`cl` with `libcmt.lib` and `kernel32.lib` of the kit): 5 failures before | 0, 32-bit and 64-bit |
| bus mastering: `test_disc.c`, `test_ehci_stop.c`, `test_irq_ohci.c`, `test_irq_uhci.c`, `test_xhci_halt.c` | the Command register modelled; bus mastering off at the reset, on at Run/Stop, never on for a start refused | 2, 17, 18, 21, 10 failures | 0 each |

## The checks, at `5597381` and its documents

Then at `24ccd4f` (`dev` merged again, with the core's own build, and the formatter's fix): `scripts/build.ps1`, which runs every check below and the text, rule, folders' and identifier-length checks, "BUILD PASSED" (the text check 322 files, the rule check 15 files under `src/`, the twenty host tests 0 failures and 0 warnings with both compilers, 161 regions); `arrival.py make` with `src-usbnt.json` left the tree unchanged.

| Check | Result |
|---|---|
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the twenty host tests (with `test_format`) 0 failures each, 0 build warnings, with both compilers |
| `arrival.py make` with `src-usbnt.json` | the seven files written from the source and the regions byte for byte as committed (only the manifest's hashes rewritten after each change) |
| `arrival.py check` with `src-usbnt.json` | 161 regions applied, 0 differences |
| `arrival.py check` (candidate) and with `harness-usbnt.json`; `ranges.py check` | 0 differences; 0 failures (`src/common/usbdisc.c` with its new edit, `usbnt.h`, `usbos.h`) |
| `arrival.py --self-test`, `ranges.py --self-test` | 0 failures |
| `scripts/build-usb.ps1` (the NT 4.0 DDK, the Windows 2000 DDK, WDK 7.1, Open Watcom 2) | every unit ok, no warning; the link of `src/` 25 unresolved names, 0 outside the seam, with each toolchain |
| `tests/compile/build-contract.ps1` | every unit ok (MSVC 6.0, WDK 7.1, Open Watcom 2 at `-zp4` and `-zp8`, the NT 4.0 and Windows 2000 DDKs) |

## The harness

`tests/harness/run_harness.py --only <configuration>`, one configuration at a time, built with GCC 15.2.0 and GNU Binutils 2.46 in WSL, run in QEMU 11.1.0 (https://gitlab.com/qemu-project/qemu, commit e470268ff4), TCG, on the tree of `5597381` and again on that of `24ccd4f` (the formatter's fix in), with the same figures; each QEMU ended by the runner by its process id. Emulator readings, each configuration read twice, once per tree. Every start in them turns bus mastering on itself (discovery no longer does), so each controller's run reads section 8 on an emulated controller.

| Configuration | Result |
|---|---|
| `uhci` | 40 checks, 0 failed |
| `ohci` | 41 checks, 0 failed |
| `ehci` | 37 checks, 0 failed, 2 not read (a full-speed device and a hub on EHCI alone: QEMU refuses the speed mismatch, as before) |
| `xhci` | 71 checks, 0 failed, 1 not read (BIOS hand-off: QEMU's xHCI has no USB Legacy Support capability, as before) |

None of the races of findings 1 and 5, nor a removal or a fatal error, happens in QEMU; those are read in the host tests only.

## Four more fixes

An independent review of the branch found four more; each was read in the code and is real. Figures with MSVC 6.0; "before" is the branch at `04eba6f`, or the fixed core altered in one place.

| # | Finding | Fix | Record | Test, before / after |
|---|---|---|---|---|
| 1 | `QhUnlink` read `Removed` only before the periodic unlink's 2 ms wait: a removal marked during it still answered "proven free", so the cancel skipped `QhKeep` and the close freed the queue head | the mark read again after the wait | 0018, section 3.3 | `test_ehci_stop.c`, a removal marked during the wait: with the second read removed 2 failures / 0 |
| 2 | An isochronous pipe's close freed its ITDs while a retired one could head a done queue not yet walked, ahead of another pipe's TD, which the walk then dropped after 16 walks | the ring kept on `IsoZombie` while an ITD is out (`OISO.Own`), taken off `IsoList` in the same locked step, freed by `ZombieReap` | 0024, section 2 | `test_ohci_done.c`: with the close freeing at once 3 failures / 0 |
| 3 | Discovery left an inherited Bus Master bit on and no start turned it off before its halt and reset, so a controller the firmware left running kept mastering through the ownership waits | bus mastering off once the core owns the controller and has stopped it: after the firmware's hand-off (its schedule needs it until then) and the halt, before the reset; a controller that never halts left with it off | 0018, section 8 | the four start models with bus mastering on at first (`test_ehci_stop`, `test_irq_uhci`, `test_irq_ohci`, `test_xhci_halt`): before 23, 23, 20, 13 failures; with only the turning off after the halt removed 19, 22, 19, 11; turned off before the EHCI halt 1, before the xHCI hand-off 2; the never-halts branch's removed 1 each (EHCI, xHCI); after 0. A first build turned it off right after the hand-off; it was moved to after the halt so that a running schedule is not cut (a controller may take that as a system error); the xHCI harness reading's QEMU DMA failures are below |
| 4 | A start that failed after its reset left bus mastering on, and the shutdown passes over a controller not running | each start a wrapper around its body that turns bus mastering off again on a failure after it was turned on | 0018, section 8 | a start that fails after its reset (an allocation refused; EHCI a controller that does not start): with only the wrapper's turning off removed 1 failure in each of the four / 0 |

### Checks and readings with the four more fixes

At `966ac6b` (`dev` merged at `7152954`, with record 0022): `scripts/build.ps1` "BUILD PASSED" (the text check 323 files, the rule check 15 files under `src/`, the twenty host tests 0 failures and 0 warnings with MSVC 6.0 and Open Watcom 2, `arrival.py check` 195 regions and 0 differences, `ranges.py check` 0 failures, every compile ok on the four kits with 25 unresolved names and 0 outside the seam, the contract's compiles ok); `arrival.py make` wrote the copies under `src/` byte for byte as committed.

The harness, as above (QEMU 11.1.0, TCG, GCC 15.2.0 in WSL), one configuration at a time, each QEMU ended by the runner; emulator readings, single:

| Configuration | Result |
|---|---|
| `uhci` | 40 checks, 0 failed |
| `ohci` | 41 checks, 0 failed |
| `ehci` | 37 checks, 0 failed, 2 not read (as before) |
| `xhci` | 71 checks, 1 failed: "no guest error logged by QEMU" (`xhci_dma_read_u32s`, `xhci_dma_write_u32s`, `xhci_ring_chain_length`: "DMA memory access failed"); 1 not read (as before) |

The `xhci` failure is the turning off of bus mastering between the start's halt and its reset seen on QEMU: built once with that one call removed, the same configuration read 71 checks, 0 failed, and no guest error. QEMU's xHCI, left running by SeaBIOS, reads halted at once but still completes SeaBIOS's in-flight transfers into SeaBIOS's rings until HCRST; with bus mastering off those accesses fail. Record 0018, section 8 ("What QEMU shows") and its question 8 (roadmap question 49) asked whether the harness's check is to accept those lines; the maintainers chose that it does (the answer recorded by them). A first build turned bus mastering off right after the hand-off and read the same three lines; moving it after the halt did not change them, since QEMU's accesses come after HCHalted.

### The harness's check taught the window (question 49)

`tests/harness/run_harness.py`'s check "no guest error logged by QEMU" accepts QEMU's "DMA memory access failed" lines logged during the start of a controller the core found running (its line `running as found (...), halted`), up to the core's line after that controller's reset (`N ports`), in bytes of QEMU's log (`tests/harness/README.md`). A first version opened the window at the log's size read with the line before the halt's, and missed the lines in four runs of six (window from 146 to 146 bytes: the serial lines come in bursts, read after the guest has already halted the controller and QEMU logged the accesses). As built, the window opens at the end of the window before, or the log's start; the size is read from the open file rather than from its directory entry, which Windows may update late for a file QEMU holds open.

At `966ac6b` with this change (no change to `src/`), the same tools as above, emulator readings:

| Run | Result |
|---|---|
| `xhci`, five runs | 71 checks, 0 failed, each; four with "3 DMA failure line(s) before the reset of a controller found running accepted", one in which QEMU logged no guest error |
| `xhci --plant-guest-error`, two runs | 71 checks, 1 failed, each: the planted line ("xhci_dma_read_u32s: DMA memory access failed! (planted by --plant-guest-error)", past the log's end, outside every window) fails the check, the three real lines accepted |
| `uhci`, `ohci`, `ehci`, once each | 40, 41 and 37 checks, 0 failed (`ehci` 2 not read, as before) |
