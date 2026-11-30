# hostlib/vxd

The VxD helpers (design record 0035): what every VxD host of the RDC repositories needs beyond its own lifecycle and system services, in one copy. rdc-usb-dos decided them (its roadmap question 146); this repository holds them outside `src/` (question 68; `AGENTS.md`, "The second exception, the VxD helpers").

Record 0035's step 1 takes the helpers from the rdc-usb-windows VxD helper move snapshot and the WINUSB 1.2 snapshot, with the parts the record writes new. [Arrival evidence](../../docs/provenance/range-sources.tsv) records the source paths, SHA-256 and Git blob IDs.

## The files

| File | What | From |
|---|---|---|
| `rdcvlib.h` | The interface: the host's table `RDCV_HOST` with each callback's rules, the counters, the event, every function with the context it may be called in, the wrappers' and thunks' declarations | Moved from rdc-usb-windows's `rdcuhost.h` and `rdcuos.c`; the table and the functions written new (record 0035, section 3) |
| `rdcvcpu.h` | Port I/O, EFLAGS saved with interrupts off and put back, ESP read (Open Watcom `#pragma aux`) | Moved from `rdcuhost.h` |
| `rdcvexec.c` | The lock, the events, the waits, the work stack and its states, the one pump with its guard and owed work, the synchronous entry, the time-out's and the global event's bodies, the deadlines and their one-shot time-out, the stop's drain, the figures | Moved from `rdcuvxd.c` and `rdcuos.c`; the guard, the synchronous entry, the active count, the deadlines and the drain written new (sections 3.8, 3.9) |
| `rdcvclk.c` | The clock: VTD's real time, and with `RDCV_WIN3` Get_System_Time with its wait's step and the Windows 3.0 check (made up to three times), below VMM 3.0Ah the stalls' rates taken after the check and the stalls made of the time-stamp counter's ticks or of port 80h reads at the rate taken (question 1302); the dispatch by the clock chosen, the stalls and steps on VTD's counts wherever VTD is there; the time-stamp counter's rate and milliseconds, which confirm the waits, and its drop by a host (record 0035, section 13, questions 1258 to 1260 and 1302 to 1304) | VTD's arithmetic moved from `rdcuvxd.c`; the rest written new (section 3.3; rdc-usb-dos's record 0010, section 6.2) |
| `rdcvheap.c` | The pool split into a heap and whole DMA pages; the pool forgotten on a failed arm | Moved from `rdcuos.c` |
| `rdcvpci.c` | Mechanism #1, its probe, a raw read for the host's own walk, the answers of a function the host keeps, the fence | Moved from `rdcuos.c` and `rdcuvxd.c` |
| `rdcvlog.c` | The log: port E9h byte by byte, and COM1 when the host gives its base | Moved from `rdcuvxd.c` |
| `rdcvcom.c` | The COM1 sink with its bounded wait | From WINUSB's `platvxd.c` (`plat_putc`), by the arrival method |
| `rdcvvmm.c` | The prepare and the arm (the clock chosen by VMM version, the probe, the pool's ladder, the windows mapped ahead, the pool given back on a failed check), the stop, the register window on demand or from the table | The ladder and the window on demand moved from `rdcuvxd.c` and `rdcuos.c`; the rest written new (sections 3.3, 3.6, 3.10) |
| `rdcvswt.asm` | The work stack's switch and the fresh stack's thunk | Moved from rdc-usb-windows's `rdcuswt.asm` |
| `rdcvvtd.asm` | The wrappers of `VTD_Get_Real_Time` and `Cancel_Global_Event` | Moved from `rdcuswt.asm` |
| `rdcvsvc.asm` | The time-out's, the global event's and the deadline's thunks; the wrappers of `Get_VMM_Version`, `Get_System_Time`, `_PageAllocate`, `_PageFree`, `_MapPhysToLinear`, `Set_Global_Time_Out`, `Cancel_Time_Out` and `Schedule_Global_Event` | From WINUSB's `vxdent.asm`, by the arrival method; the deadline's thunk written new (section 3.9) |
| `services.txt` | Every VxD service the helpers call: its device, name, symbol, number (a check value) and the releases that have it | Written new (sections 5.2, 5.4) |

The range maps place the source lines. The source fingerprints and working-file manifests are under `docs/provenance/`. Run `scripts/refresh-arrival-sha.ps1 -Check` to verify the working files.

## How a host uses them

The host gives one `RDCV_HOST` to `rdcv_init` (its callbacks: the worker's body, the deferred run, the inline run, `after_event`, the deadlines' run, its kept functions, its log; its figures: the work stack, the period, the pass, the budget, the heap's part, the pool's ladder, the highest page, the clock, COM1, windows ahead or on demand). It calls `rdcv_prepare` and `rdcv_arm` at the messages record 0035, section 3.7, names for it, and `rdcv_stop` at `System_Exit`; it implements the core's services on the functions of `rdcvlib.h` in a seam file of its own, with a compile-time check there that `RDCV_PCI_ID_HIDDEN`, `RDCV_LOG_ERR` and `RDCV_LOG_INFO` equal the core's. A host whose walk of the bus needs the probe first calls `rdcv_pci_probe` before `rdcv_prepare`, which takes the same answer.

`RDCV_WIN3` builds the Windows 3.x paths: Get_System_Time's clock, and the wrappers of `Get_System_Time` and `_PageFree`, so that a Windows 95 host links neither (record 0035, section 5.4).

## The build

Each host compiles the C files with its own options and assembles the `.asm` files it needs with NASM (`-f obj`) against its own `vxdsvc.inc`, generated from its kit at each build; its build checks that the include defines every symbol of `services.txt` with that row's number. Here, `scripts/build-vxdh.ps1` compiles each C file alone with rdc-usb-windows's VxD options, warnings as errors, and assembles each `.asm` file against an include of placeholder numbers, both with and without `RDCV_WIN3`; `scripts/vxdh-services.py kits` checks `services.txt`'s numbers against the Windows 3.0 and 3.1 kits. The host tests are `tests/host/test_vxd_*.c` (`tests/host/README.md`).
