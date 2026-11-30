# Periodic bandwidth and transaction-translator placement (record 0022)

What was run for design record 0022 (task 3.22), on branch `wt/bandwidth` from `dev` at `62fbbd7` with `dev` at `ec64e6a` merged in, at its commits `aa544eb` (the code and host tests) and `28dca7b` (a comment's citation corrected), and what was read. Host tests and compiles on the build host; the harness in QEMU, emulator readings, single. No physical reading (roadmap question 15).

## The checks

| Check | Result |
|---|---|
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the nineteen host tests 0 failures each with each compiler, 0 build warnings; `test_sched`, `test_sched_uhci`, `test_sched_ohci` and `test_sched_ehci` with record 0022's cases (below) |
| `test_sched.c` with GCC 15.2.0 in WSL (`-std=c89 -pedantic -Wall -Wextra`, address and undefined-behaviour sanitizers) | 0 failures, 0 warnings |
| The host tests against twenty-five altered copies (Open Watcom 2), each made in a copy outside the repository and run, the tests named run | below |
| `arrival.py check` with `src-usbnt.json` | 164 regions applied, 0 differences |
| `arrival.py make` with `src-usbnt.json` | `src/uhci/hcuhci.c`, `src/ohci/hcohci.c` and `src/ehci/hcehci.c` byte for byte; the manifest's rows for them follow |
| `arrival.py check` (candidate), with `harness-usbnt.json`; `ranges.py check` | 0 differences, 0 differences, 0 failures |
| `arrival.py --self-test`, `ranges.py --self-test` | 0 failures each |
| `scripts/build-usb.ps1` | every unit ok with the NT 4.0 DDK, the Windows 2000 DDK, WDK 7.1 and Open Watcom 2, 0 warnings; the link of `src/` 25 unresolved names with each, 0 outside the seam |
| `tests/compile/build-contract.ps1` | the eleven compiles ok |

What record 0022's host cases read:

- `test_sched.c`: the transaction time of 39 cases (high speed interrupt and isochronous at 0, 1, 8, 64, 512 and 1,024 bytes and 3,072; full speed interrupt to 512, isochronous IN and OUT to 1,023; low speed IN and OUT to 64, and 1,024 taken as 64), each against a value worked by hand from USB 2.0, section 5.11.3, written beside it, and with a host delay added; the times without bit stuffing; a split transaction's high-speed time. Fourteen 64-byte full-speed endpoints of 1 ms (60,231 ns each with a delay of 1,000) admitted, the fifteenth refused with `USB_ERR_NOBW`, nothing charged and nothing moved; a placement to exactly 900,000 ns admitted and one nanosecond more refused; no limit placing over the budget; a close giving its time back and the refused endpoint then admitted; eight endpoints of 8 ms not moved for a 1 ms one that would fit only if they were; one high-speed endpoint of three 1,024-byte transactions (62,691 ns) in every microframe and a second refused. On a translator's tables: four full-speed 8-byte endpoints of 1 ms with start-splits in microframes 0 to 3 and C-masks 1Ch, 38h, 70h, E0h; four low-speed ones (167 bytes each) filling microframes 0 to 3 and a fifth refused, nothing charged, a full-speed one refused too, a forced one placed; a close giving its microframe back and the refused one taking it, the others not moved; endpoints of 8 ms filling phase 0 then phase 1, the frame time of each slot; the translator's frame time refused at 1,000,000 ns; the splits' high-speed time keeping a start-split out of a full microframe 0 and complete-splits out of a full microframe 4 (start in 3, C-mask E0h); a 400-byte isochronous OUT stream charged 188, 188 and 36 bytes in bus microframes 0 to 2 of every slot and six interrupt endpoints after it in microframes 2 and 3 only; a 1,023-byte stream charged 1,037 bytes from microframe 0, a second stream and an interrupt endpoint refused, 1,158 bytes refused on an empty translator; the refusals of a missing table and of periods below a frame; the log line's controller, device and endpoint.
- `test_sched_uhci.c`, `test_sched_ohci.c`: on each core, fourteen 64-byte interrupt endpoints of 1 ms admitted and the load table holding 14 x 60,231 ns in every slot, the fifteenth refused with `USB_ERR_NOBW`, no head, one log line ("device 0 endpoint 8f: no periodic bandwidth; refused"), nothing charged or moved, the tree whole; refused at 32 ms too; an 8-byte endpoint fitting in what is left; with the device a hub, the same endpoint placed over the budget with its log line and polled every frame; a close and the refused endpoint admitted; the table empty; a 1,023-byte isochronous IN charged 806,159 ns in every slot, a second refused with its log line, one 64-byte interrupt endpoint admitted beside it and a second refused, the charge given back at the close and the refused stream then admitted.
- `test_sched_ehci.c`: the split endpoints of record 0021's case now with a start-split in microframe 0 to 3 and the C-mask 1Ch shifted with it, read from the queue heads. A high-speed endpoint of three 1,024-byte transactions admitted in every microframe (62,691 ns in each slot), a second refused with its log line and nothing charged, a hub's status endpoint placed over the budget; the same as isochronous endpoints (3 x 20,614 ns), one of 8 microframes charged in microframe 0 of every frame only. Four low-speed 8-byte endpoints of 1 ms behind a hub, each queue head's S-mask 1 << i and C-mask 1Ch << i, no C-mask bit past microframe 7, the hub's address and port, each polled once a frame, the translator holding 167 bytes in bus microframes 0 to 3 and four pipes; the fifth refused with its log line; four more behind a second hub on its own translator; a close and the refused one admitted in the microframe freed, the others not moved; the second hub's device freed with its pipes open, a device later behind a hub in its slot given a translator of its own, both freed at their last pipe's close; a 1,023-byte full-speed isochronous OUT behind the first hub charged with start-splits in microframes 0 to 5 and 188 bytes in bus microframes 0 to 4 and 97 in 5, an interrupt endpoint after it refused and admitted after its close; no translator left and the load table empty.

The altered copies, and the failures each gave:

| Altered copy | Tests run: failures |
|---|---|
| `usbsched.c`: a high-speed interrupt transaction timed as isochronous | `test_sched` 15, `test_sched_ehci` 1 |
| `usbsched.c`: no bit stuffing in the worst case | `test_sched` 75, `test_sched_uhci` 11, `test_sched_ohci` 11, `test_sched_ehci` 3 |
| `usbsched.c`: the two Hub_LS_Setup terms left out | `test_sched` 20, `test_sched_ehci` 1 |
| `usbsched.c`: low-speed OUT timed as IN | `test_sched` 8 |
| `usbsched.c`: the limit not checked | `test_sched` 28, `test_sched_uhci` 14, `test_sched_ohci` 14, `test_sched_ehci` 11 |
| `usbsched.c`: a placement exactly at the limit refused | `test_sched` 4 |
| `usbsched.c`: a translator's bytes per microframe not checked | `test_sched` 45, `test_sched_ehci` 10 |
| `usbsched.c`: a translator's frame time not checked | `test_sched` 9 |
| `usbsched.c`: the splits' high-speed time not checked | `test_sched` 1 |
| `usbsched.c`: start-splits allowed in microframe 4 | `test_sched` 40, `test_sched_ehci` 13 |
| `usbsched.c`: the least room chosen, not the most | `test_sched` 4 |
| `usbsched.c`: a split's charge not taken back | `test_sched` 60, `test_sched_ehci` 4 |
| `usbsched.c`: a split's bytes all counted in its first microframe | `test_sched` 9, `test_sched_ehci` 7 |
| UHCI: a hub's status endpoint refused like any other | `test_sched_uhci` 3 |
| UHCI: an isochronous endpoint not charged | `test_sched_uhci` 5 |
| UHCI: an isochronous charge not taken back | `test_sched_uhci` 3 |
| UHCI: the interrupt weight the packet size, as record 0021 left it | `test_sched_uhci` 13 |
| OHCI: an isochronous endpoint not charged | `test_sched_ohci` 5 |
| OHCI: no host delay | `test_sched_ohci` 12 |
| EHCI: the C-mask 1Ch for every split endpoint, as before | `test_sched_ehci` 14 |
| EHCI: one budget for every translator | `test_sched_ehci` 7 |
| EHCI: a hub's device freed leaving its budget found | `test_sched_ehci` 1 |
| EHCI: the multiplier left out of a high-speed weight | `test_sched_ehci` 12 |
| EHCI: a split isochronous endpoint not charged | `test_sched_ehci` 5 |
| EHCI: a translator's budget freed while pipes are on it | `test_sched_ehci` stopped with an access violation (a freed budget used), so `test-usb.ps1` stopped and `test_sched`, after it, was not run |

## The harness

`tests/harness/run_harness.py --only <configuration>`, one configuration at a time, built with GCC 15.2.0 and GNU Binutils in WSL, run in QEMU 11.1.0 (https://gitlab.com/qemu-project/qemu, commit e470268ff4), QEMU's default accelerator (TCG); each QEMU ended by the runner by its process id. Emulator readings, single, of `aa544eb`'s `src/` (only a comment of `hcohci.c` changed since).

| Configuration | Checks | Failed | Not read | What was read |
|---|---|---|---|---|
| `uhci` | 40 | 0 | 0 | every row as before; `tsched`: 32 frames to their end, the keyboard and the mouse behind the hub (`bInterval` 10) each in 4 of frames 0 to 31, at phases 0 and 2; no error line from the core, so no endpoint refused |
| `ohci` | 41 | 0 | 0 | the same, on the HCCA |
| `ehci-uhci` | 65 | 0 | 1 (a hub's removal on a UHCI companion, at which QEMU 11.1.0 aborts) | the EHCI and its three UHCI companions each 32 frames to their end, no queue head with S-mask 0; the high-speed keyboard on the EHCI (`bInterval` 7) and the mouse on a companion each every 8 ms; no error line from the core |

The harness opens one HID pipe per device, the hub's status pipe and storage's bulk pipes; none comes near a budget, and none was refused.

## After merging `dev` at `0e651ea`

`dev`'s own build of the core (the text, rule, embedding and identifier-length checks and `scripts/build.ps1`) and record 0023's question 43 merged into the branch, with no change to `src/` code or the host tests; roadmap questions 43 and 46 kept, this record's after them as 48. `scripts/build.ps1` with every kit named: `BUILD PASSED`, exit 0: the self-tests, the text check (321 files, ASCII with CRLF), the rule check (15 files under `src/`, no operating-system header or name, no controller reaching into another), every file under `src/` built by a step, the nineteen host tests 0 failures and 0 build warnings with each compiler, every unit on the four toolchains with the link 25 unresolved names each and 0 outside the seam, the contract's compiles, the identifier lengths (the longest under `src/` 37 characters, not one of this change's), and the arrival and range checks (164 regions under `src/`, 0 differences). The harness was not read again: nothing it builds changed.

## After an independent review

Two findings answered (record 0022, section 9, "The review's findings"). A split isochronous IN's C-mask, in its charge and in the siTD `IsoSubmit` writes, now comes from its best-case bytes by USB 2.0, section 11.18.4, rule 3c (`IsoInCmask`), not from its payload's split count. A new case of `test_sched_ehci.c` (`IsoInCmasks`) opens split isochronous INs of 8, 175, 176, 188, 375 and 600 bytes behind a hub and reads the C-mask from the pipe's charge and from the siTD of a submitted packet: 1Ch, 1Ch, 3Ch, 3Ch, 7Ch, FCh. Against the code before the fix it gave 6 failures (176, 188 and 375 bytes, each in the charge and the siTD: 1Ch, 1Ch and 3Ch); after it, 0. A hub's status endpoint over the budget keeps its policy, its log line now saying that periodic transfers in its frames may run late; the UHCI, OHCI and EHCI cases add that an endpoint which fitted before it is refused after it (the overcommit goes no further), which passes before and after, the charge being unchanged.

Then: `scripts/test-usb.ps1`, the nineteen host tests 0 failures with each compiler, 0 build warnings; `arrival.py check` with `src-usbnt.json`, 165 regions applied (one new, for `IsoSubmit`'s mask; the region holding `SplitTimes` follows it), 0 differences, and `arrival.py make` byte for byte; `scripts/build.ps1` with every kit named, `BUILD PASSED`, exit 0 (the text check 321 files, the rule check, the units on the four toolchains with 25 unresolved names each and 0 outside the seam, the contract's compiles, the identifier lengths, the arrival and range checks). The harness's `ehci-uhci` configuration once more, as above: 65 checks, 0 failed, 1 not read (the hub's removal on a UHCI companion), the keyboard on the EHCI and the mouse on a companion each every 8 ms, no error line from the core; emulator reading, single. No split isochronous endpoint is reachable in QEMU, so the fix is read on the host model only.

## Not read

- A split transaction, a transaction translator and the placement of start-splits and complete-splits in QEMU: QEMU's `usb-hub` is a full-speed hub and its EHCI hands full- and low-speed devices to a companion, so none of it is reached there (record 0022, section 8); read on the host models only.
- An overload of an emulated bus, and whether QEMU's controllers model bus time; an isochronous client in the harness (its test class has none), so no refusal in the emulator.
- A physical controller.
