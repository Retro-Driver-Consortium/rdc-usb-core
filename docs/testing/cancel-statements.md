# The interim seam's cancel and a contiguous buffer, stated

What was run for design record 0045, sections 3.1 and 5 (roadmap task 3.33; rdc-usb-class-drivers' proposals P10 and P16) on branch `wt/cancelstmt`, from `dev` at `48c434c`, on the tree of the branch's commit. The change is comments in `src/include/usbnt.h` and host cases; no code of `src/` changes. Host tests are model readings on the build host. No harness configuration and no guest were run: nothing a harness reads changes. Nothing was read on a physical machine or in an operating system.

## The checks

| What | Result |
|---|---|
| `scripts/test-usb.ps1 -Rebuild`, MSVC 6.0 and Open Watcom 2 | the 56 host tests with each, 112 runs, every one exit 0, the script exit 0; `test_class`, `test_ohci_done`, `test_ehci_stop` and `test_xhci_stop` 0 failures and 0 build warnings with each; the build warnings are Open Watcom 2's in seven of xHCI98's connection manager suites of `candidate/xhci98/test`, which this change does not touch |
| `ranges.py check`, with `ranges.json` | 3 sources, 52 ranges, 111 edits (the five comment inserts of question 260 among them, and record 0036's `UsbXferRetained` insert with its comment brought up to date), 0 failures; `usbxfer.c`, `usbenum.c`, `usbclass.c`, `usbdisc.c`, `usbnt.h` and `usbos.h` 0 differences |
| `arrival.py check`, the three plans | the candidate's 0 differences beyond its 2 regions; the copies under `src/` 7 files, 52,077 code tokens, 203 permitted regions, 0 differences; the harness's 6 files, 0 differences. No arrived file of `src/ARRIVAL-usbnt.tsv` is changed, so no row of the manifest changes; `arrival.py make` was not run |
| `ranges.py`, `arrival.py` and the rule check, `--self-test` | 0 failures each |
| The rule check | 19 files under `src/`, no fault |
| The text check | every tracked and new file ASCII with CRLF endings |

## What the new cases read

- `test_class.c`, on a controller of the test's own whose poll ends each pipe's transfer in pipe order: a callback of pipe A, run first from the poll's detached list, calls `UsbCancelPipe` on pipe B, whose transfer is later in the same list. The cancel returns at once: no core `Cancel`, no poll; B's transfer already ended (`Busy` 0) and its callback not yet run; the outer poll runs it after.
- `test_ohci_done.c`: a transfer submitted during `OhciCancel`'s 2 ms wait, after another processor's poll there completed the transfer the cancel was for, is still on the queue when the shared abort loop runs and ends as aborted, `Actual` 0, its callback run by the cancel's own poll, its TD back. A transfer submitted from a callback of the cancel's final `UsbPollAll` stays queued after the cancel returns, its TD the controller's, and completes with `USB_OK` at the next retirement.
- `test_ehci_stop.c`: during a doorbell not answered, a synchronous `UsbTransfer` of 512 bytes on a contiguous buffer with a 100 ms time-out returns `USB_ERR_TIMEOUT` with nothing moved, the pipe empty, its queue head kept, nothing freed and nothing held (logged "0 transfer(s) on client pages"). Its wait is bounded by the test (10 s of the fake clock, through `FakeSleepHook`), so a core that held it fails the case instead of hanging. Then an asynchronous transfer on a contiguous buffer is ended as aborted with its callback run before the cancel returns, not retained; one on client pages on another pipe is held, busy, off its pipe, its callback not run, and retained.
- `test_xhci_stop.c`: a controller marked removed whose fence the host refuses, a bulk pipe with three transfers queued (client pages, a contiguous buffer, client pages): the cancel asks the fence once, ends the one on a contiguous buffer as aborted with its callback run before the cancel returns and not retained, and holds both on client pages, busy, both retained; the stop and the release keep the memory (`USB_ERR_DMAKEPT`), both still held and retained.

## The host cases against altered copies

Each copy changed one file of `src/`, made outside the repository from this branch's tree; the four suites built with MSVC 6.0 against it and run with a bound of 60 s each. The copies were removed after.

| Altered copy | `test_class` | `test_ohci_done` | `test_ehci_stop` | `test_xhci_stop` |
|---|---|---|---|---|
| `UsbCancelPipe` without its return at once on an empty queue | 4 failures | 0 | 1 | 0 |
| `UsbCancelPipe` calling the core's `Cancel` before its empty queue returns | 2 failures | 0 | 1 | 0 |
| The abort loop ending only the transfer first on the queue when the cancel began | 0 | 3 failures | 24 | 6 |
| The abort loop and the poll repeated until the queue reads empty | 0 | 3 failures | 0 | 0 |
| The cancel's final `UsbPollAll` left out | 0 | did not end within the bound | did not end within the bound | 2 failures |
| `QhKeep` holding every busy transfer, a contiguous buffer's too | 0 | 0 | 14 failures, 3 of them the new case's | 0 |
| `XhciFence` holding every busy transfer, a contiguous buffer's too | 0 | 0 | 0 | 6 failures |
| `XhciFence`'s walk ended at the first transfer it leaves on the pipe | 0 | 0 | 0 | 6 failures |

Every copy fails at least one new case: the first two `test_class`'s, the third and fourth `test_ohci_done`'s, the fifth `test_xhci_stop`'s (its two suites that did not end were not read further), the sixth `test_ehci_stop`'s synchronous case (the caller taken out of its wait at the bound), the last two `test_xhci_stop`'s.

## Not read

Record 0045, section 8's cases of the zero-length packet (task 3.32) and of the contract (tasks 1.9, 2.4 and 2.5), which are not this task's. No reading in QEMU: the statements change no behaviour.
