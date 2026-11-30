# The cores' names for their host, and the object comparison

The readings of design record 0056's steps 1 and after (roadmap task 2.3) on branch `wt/seam1`. Compiles and host tests on the build host; no guest was started, and nothing was read on a real controller. The comparison is of objects, not of a driver.

## Step 1: `usbhsvc.h` and `objcompare.py`

| Reading | Result |
|---|---|
| `python scripts/objcompare.py --base-rev 30ac2a3`: MSVC 6.0 with the NT 4.0 DDK and the Windows 2000 DDK, WDK 7.1 for amd64, Open Watcom 2 | 29 units on 4 kits: 116 objects the same, 0 differences |
| `python scripts/objcompare.py --self-test` | 44 cases, 0 failed |
| Faults planted in real objects (`usbxfer`, `hcehci`, `rdcukept` of each kit: a code bit changed, a relocation or fixup record dropped, a COFF relocation moved) | 33, each found |
| `scripts/build-usb.ps1` | every unit, `hsvc_seam.c` and `hsvc_contract.c` among them, compiled with no warning on the four kits; the contract form's link alone names 33 services of `rdcuhost.h` and nothing else |
| `test_hsvc`, MSVC 6.0 and Open Watcom 2 | 94 checks, 0 failed |
| Altered copies of `usbhsvc.h`'s contract form against `test_hsvc`, both compilers | 35, each failing: each of the 17 names that carry the controller on the other controller's host, and 18 of the bodies (the event's kind, the wait's answers, the whole sleep cut short, not made or made twice, a failed and a short read, the byte orders, the block's alignment, the mastering's answer, another function's address, a register's and a port's width, the log) |
| An `OsUnlock` left in the contract form's check, a prototype of it added | `build-usb.ps1` prints `OUTSIDE THE CONTRACT: OsUnlock` on each of the four kits; with no prototype the compilers warn of it, and Open Watcom's warning stops the script |
| `scripts/build.ps1` whole | `BUILD PASSED` |

## Step 2a: the call sites of `src/common`

| Reading | Result |
|---|---|
| `python scripts/objcompare.py --base-rev 30ac2a3` (the parent of step 1), the four kits | 29 units on 4 kits: 116 objects the same, 0 differences |
| `usbxfer.c`, `usbenum.c`, `usbdisc.c`, `usbhub.c` and `dmapool.c` compiled with `RDCU_ON_CONTRACT` (MSVC 6.0, by hand, not part of the build): each controller argument checked by the compiler as a `USB_HC *` | the names left undefined are those of record 0056's table of step 2a and no other, beside `IrqSyncRun`'s type (step 5) and `OS_PCI_ID_HIDDEN` of the scan (G-a) |
| `scripts/test-usb.ps1`, both compilers | in the build below, every program rebuilt: 82 programs with MSVC 6.0 and 82 with Open Watcom 2, each exit 0 |
| `ranges.py check`, `arrival.py check --plan src-usbnt.json`, the rule check | 0 failures, 0 differences, OK |
| `scripts/build.ps1` whole | `BUILD PASSED` |

The seam drops the argument, so no reading here shows that a site names the right controller, only that it names one: that is read at step 5 on the fake host. `tests/harness` (QEMU) was not run; its objects are of another compiler, not compared here.

## With dev `89c53a1` merged

The xHCI core's files are in `src/xhci`. `objcompare.py --base-rev 89c53a1`: 82 units on 4 kits, 328 objects the same, 0 differences. `scripts/build.ps1` whole: `BUILD PASSED`.

The independent review of the 79 call sites of step 2a read each as naming the right controller.

## Steps 2b to 2e: the controllers' call sites

Each step compared with `scripts/objcompare.py` against `f87dc46`, its own edits and those of the steps before it, on the four kits; the copies under `src/` checked against their source (`arrival.py check --plan src-usbnt.json`).

| Step | Objects | Arrival check |
|---|---|---|
| 2b, `hcuhci.c` | 328 the same, 0 differences | 0 differences |
| 2e, `hcxhci.c` | 328 the same, 0 differences | 0 differences |
| 2c, `hcohci.c` | 328 the same, 0 differences | 0 differences |
| 2d, `hcehci.c` | 328 the same, 0 differences | 0 differences |

Each of the four compiled with `RDCU_ON_CONTRACT` (MSVC 6.0, by hand): no argument of the wrong type, the names left undefined those of record 0056's table and no other.

| Whole | Result |
|---|---|
| `scripts/build.ps1` at 2e (`2a682d3`) | `BUILD PASSED` |
| `scripts/build.ps1` at 2d | `BUILD PASSED` |

`tests/harness` (QEMU) was not run.

## Step 3a: the done list, its epochs and the owner

| Reading | Result |
|---|---|
| `objcompare.py --base-rev 8b08f0c` (its parent's code) | 304 objects the same; 24 differ, as the step says: `usbxfer`, `usbdisc`, `usbenum`, `usbhub`, `usbclass` and `hcxhci` on each kit |
| `test_twohc`, MSVC 6.0 and Open Watcom 2 | 0 failures |
| Altered copies against `test_twohc` and `test_stopdrain` (GCC for i386, WSL) | 17, each failing: the owner from the pipe's device, kept after the end or a refusal, one list, the other's list taken, one epoch opened or waited, its own run not waited, freed at once, never, or though not removed, marked before its own run, the removal's list not taken, the ends with no owner dropped or taken twice, a list taken of a polled controller alone, the stop's epoch not opened |
| `scripts/test-usb.ps1`, both compilers | 83 programs with each, each exit 0 |
| `tsyncrundown.py` (GCC, WSL, ASan and UBSan) | 200 schedules and 100 submission failures, pass; it did not build from step 2a on, and follows `usbhsvc.h`'s names since |
| `tests/harness` | read below, each step's tree |
| `ranges.py check`, `arrival.py check --plan src-usbnt.json`, the rule check | 0 failures, 0 differences, OK |

`test_irq_uhci`, `test_irq_ohci`, `test_irq_ehci`, `test_sched_uhci`, `test_sched_ohci`, `test_sched_ehci` and `test_zlp_ehci` drove a controller not in the table and took its callbacks by `UsbPollAll`: they put it in the table now. `test_zlp_uhci`'s size of `USB_XFER` is 108 (160). No other suite's cases changed but `test_stopdrain`'s names.

## Step 3b: the pools and EHCI's inactive qTD

| Reading | Result |
|---|---|
| `objcompare.py --base-rev 8891c50` (3a) | 303 objects the same; 25 differ, as the step says: `dmapool`, `usbdisc`, `hcuhci`, `hcohci`, `hcehci` and `hcxhci` on each kit, and `usbxfer` on one |
| `test_twohc` (a pool for each controller) and `test_ehci_ctlsplit` (two controllers' inactive qTDs), MSVC 6.0 and Open Watcom 2 | 0 failures |
| Altered copies against them (GCC for i386, WSL) | 11, each failing: one pool, a block freed to the pool of no controller, the spare pool not taken or left listed, the pool dropped or forgotten at the removal, a kept controller's given on, no limit of pages, an address from another pool, one `StopTd`, `StopTd` not given back |
| `scripts/test-usb.ps1`, both compilers | 83 programs with each, each exit 0 |
| `ranges.py check`, `arrival.py check --plan src-usbnt.json`, the rule check | 0 failures, 0 differences, OK |

The suites that redirect the cores' `UsbDmaAlloc` and `UsbDmaFree` redirect `HsDmaAlloc` and `HsDmaFree`, the controller passed on.

## Step 3c: the hubs and the device slots

| Reading | Result |
|---|---|
| `objcompare.py --base-rev e26bd85` (3b) | 312 objects the same; 16 differ, as the step says: `usbdisc`, `usbenum`, `usbhub` and `usbxfer` on each kit |
| `test_twohc` (each controller its own hubs; a slot's generations), MSVC 6.0 and Open Watcom 2 | 0 failures |
| Altered copies against `test_twohc` (GCC for i386, WSL) | 11, each failing: the other controller's or every controller's hubs served, the wake or the numbers on the first controller, every controller's requests sent, the next from or the detach out of the other's table, the pass sending the first's alone, no wake taken or the first's alone, a generation count for each controller on the seam |
| `tsyncrundown.py` (GCC, WSL, ASan and UBSan) | 200 schedules and 100 submission failures, pass |
| `scripts/build.ps1` whole | `BUILD PASSED` |

## The harness, steps 3a to 3c

`tests/harness/run_harness.py`, every configuration but the seven `ctl-` ones (no altered QEMU), GCC 15.2.0 in WSL, QEMU for Windows `qemu-system-i386`, TCG; each step's tree on its own. Emulator readings, single.

| Tree | Checks |
|---|---|
| 3a (`8891c50`) | 1,838 checks: 1,820 pass, 0 fail, 18 not read |
| 3b (`e26bd85`) | 1,838 checks: 1,820 pass, 0 fail, 18 not read |
| 3c (`b92f2d3`) | 1,838 checks: 1,820 pass, 0 fail, 18 not read |

Not read: two controllers' callbacks on two processors (no such guest here); `test_twohc` models the other processor.

The unit set and the flags are `build-usb.ps1`'s. A host's own build, with other flags, is that host's reading when it moves its pin.
