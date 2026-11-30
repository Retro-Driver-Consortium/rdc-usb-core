# The sizes of each core (roadmap task 6.3)

What was run for roadmap task 6.3, on branch `wt/core-models` from `dev` at `18a3075` (`dev` at `e4b5965` merged in since), first at its commit `fd16d7f` and again after the fixes a code review asked for (the OHCI cancel's toggle, design record 0029, and `sizes.py`'s own: below), and what was read: `scripts/build-usb.ps1` (the per-unit compiles, now with the MSVC kits' assembly listings), `scripts/test-usb.ps1` (the host tests, which print the size lines), then `python scripts/sizes.py`. Build-host readings, single; the figures are of the code at that commit and change with it.

## Code, read-only data, data and BSS

Bytes of each core's objects as `build-usb.ps1` compiles them: `nt4`, MSVC 6.0 with the NT 4.0 DDK's free-build flags (`-Oxs -Gy -Gz`, the NT 3.1 to 4.0 driver's; the Windows 2000 DDK column is the same compiler and flags, the sources include no kit header); `wdk71`, WDK 7.1's amd64 compiler with `build-usb.ps1`'s flags, which ask for no optimization; `ow`, Open Watcom 2's `wcc386 -ox`. COFF sections summed by their characteristics, the amd64 unwind tables (`.pdata`, `.xdata`) left out, a communal variable counted as BSS; OMF segments by class (Open Watcom puts string literals in its `DATA` class, so its read-only column is 0 and they are counted as data), COMDEF as BSS.

| Kit | Core | Code | Read-only | Data | BSS |
|---|---|---|---|---|---|
| nt4 | `src/common` | 16,060 | 1,626 | 72 | 30,336 |
| nt4 | UHCI | 6,125 | 534 | 0 | 0 |
| nt4 | OHCI | 8,914 | 633 | 0 | 0 |
| nt4 | EHCI | 11,024 | 1,478 | 0 | 8 |
| nt4 | interim xHCI | 12,683 | 2,115 | 0 | 0 |
| wdk71 | `src/common` | 36,947 | 72 | 1,923 | 43,764 |
| wdk71 | UHCI | 13,167 | 168 | 489 | 3 |
| wdk71 | OHCI | 19,267 | 168 | 593 | 0 |
| wdk71 | EHCI | 23,642 | 184 | 1,497 | 16 |
| wdk71 | interim xHCI | 27,945 | 168 | 2,225 | 0 |
| ow | `src/common` | 18,366 | 0 | 1,698 | 30,333 |
| ow | UHCI | 6,736 | 0 | 534 | 0 |
| ow | OHCI | 9,824 | 0 | 633 | 0 |
| ow | EHCI | 12,281 | 0 | 1,476 | 8 |
| ow | interim xHCI | 13,766 | 0 | 2,115 | 0 |

The OHCI rows are of the core with design record 0029's fix in its corrected form (`EdCarryFromHead` and `EdTakeBack` by the ED's queue; at `fd16d7f` they were 8,780, 18,883 and 9,675 bytes of code); the others did not change. The BSS of `src/common` is mostly its fixed tables: the device table `UsbDevs[USB_MAX_DEVICES]` (`usbxfer.c`), the hub table (`usbhub.c`) and the DMA pool's page table of 512 entries (`dmapool.c`); one copy serves every controller.

## The controller's state and the memory a controller takes

Bytes, from the `size` lines the host tests print (`test_sched_uhci.c`, `test_sched_ohci.c`, `test_sched_ehci.c`, `test_xhci_gaps.c`; `sizes.py` refuses a test that does not exit 0 or that leaves out a line its core must print), built with MSVC 6.0 for x86 (Open Watcom 2 prints the same): `state` is the core's controller structure; `mem` what is taken with `OsAlloc` (the structure included), `dma` what is taken from the DMA pool, each request counted at the pool class that serves it (32 bytes doubled until it fits, `dmapool.c`); `start` the start, `pipe-...` the open of one pipe of that type, full speed on UHCI and OHCI (max packet 64, isochronous 1,023), high speed on EHCI (control 64, bulk 512, interrupt 64, isochronous 1,024) and the interim xHCI core (bulk 512).

| Core | state | mem start | DMA start | control pipe mem / DMA | bulk pipe mem / DMA | interrupt pipe mem / DMA | isochronous pipe mem / DMA |
|---|---|---|---|---|---|---|---|
| UHCI | 1,080 | 5,176 | 6,176 | 2,632 / 16,544 | 702 / 4,192 | 72 / 160 | 4,120 / 32,768 |
| OHCI | 1,876 | 1,876 | 2,368 | 236 / 416 | 236 / 416 | 236 / 416 | 960 / 2,080 |
| EHCI | 3,876 | 7,972 | 12,352 | 1,016 / 384 | 1,016 / 5,248 | 1,016 / 256 | 1,076 / 16,384 |
| Interim xHCI | 520 | 2,568 | 10,304 | (a device's slot with endpoint 0: 2,432 / 7,168) | 8,416 / 16,384 | not read | not read |

Since design record 0045 (roadmap task 3.32) an interrupt pipe takes one transfer descriptor more for its zero-length packet: UHCI 82 / 224 and EHCI 1,016 / 320 for the interrupt pipe, read from the same `size` lines (`zero-length-packet.md`); the other figures of the table are unchanged.

- UHCI: the start's DMA is the frame list (4,096), two skeleton QHs and the 63 QHs of the periodic tree (32 each); its `OsAlloc` the structure and the frame list's table of first isochronous TDs (4,096). A control pipe holds TDs for `USB_DEV_DATA_MAX` (2,048 bytes in 8-byte packets, 258 TDs of 64), a bulk pipe 65, an isochronous pipe its ring of 512.
- OHCI: the HCCA (256), three list heads and the 63 EDs of the tree; each general pipe one ED and 12 TDs, an isochronous pipe one ED and 64 isochronous TDs.
- EHCI: the frame list (4,096), the asynchronous head and the 63 queue heads of the tree (128 each), and on the first start of the process the 64-byte stop qTD every controller shares; its `OsAlloc` the structure and the table of first isochronous descriptors (4,096). A bulk pipe holds 80 qTDs (at least 1 MB a transfer).
- Interim xHCI, on the test's model (no scratchpad buffers, PAGESIZE 4 KB): the device context array, the command ring, the event ring and its segment table; a controller that asks for scratchpad buffers takes that many pages more, each `OsDmaAlloc`'d at PAGESIZE, outside the pool. Its interrupt and isochronous pipes were not read.

## The deepest stack

Bytes, from the assembly listings `build-usb.ps1` writes beside the MSVC kits' objects: each function's frame followed through its control flow (pushes, pops, the adjustments of the stack pointer, a stdcall callee popping what its decorated name says), each call adding its callee's deepest, and a jump to another function (a tail call) its deepest less the return address it reuses. A call or jump whose targets are not known would be reported as incomplete, its callee counting nothing and, for an x86 call, only the bytes pushed for it since the last call taken as its arguments (the prologue's saved registers apart, none when the caller pops them); none was, so every figure below is complete. `sizes.py --self-test`, run by the build, holds these rules on a listing written for it: saved registers kept across a call through an unknown pointer (40 bytes, where the first form of the script gave 32), a tail jump adding its target (36, where it gave 4), a jump through a register taken for a table jump only when its own register is loaded from a local table whose entries are the function's labels, with nothing else writing it in between (an unrelated register loaded, the register overwritten after the load, a table only compared, and a table of another function's labels each flagged incomplete; the first forms followed every label of the function), and the x86 and amd64 tables followed, a call through a pointer whose caller pops (16, where it gave 12), and a test that exits 1 or prints one size line refused. A call through an `HCD_OPS` member reaches the core's function in that slot; any other call through a pointer reaches the functions stored into that member by an assignment in the sources (a transfer's `Complete`), or else the functions whose address is taken that no assignment names (the hub class's `HubAttach`, from the class table). The host's services (`Os*`) count nothing: their stack is the host's. Each figure is the deepest path from any public function of `src/common` and the core, the return address included; "interrupt" the path from `UsbInterruptAll`.

| Kit | Core | Deepest | Its path | Interrupt |
|---|---|---|---|---|
| nt4 | UHCI | 1,012 | `UsbWorkerIteration` > `HubServiceAll` > `HubService` > `HubServicePort` > `UsbDevAttach` > `Enumerate` > `ReadStrings` > `ReadString` > `UsbGetDescriptor` > `UsbControl` > `XferSync` > `UsbCancelPipe` > `UsbPollAll` > `UhciPoll` > `CheckQh` > `UsbLog` > `UsbFormat` > `UsbVFormat` | 60 |
| nt4 | OHCI | 1,012 | the same to `UsbCancelPipe`, then `OhciCancel` > `EdWaitBack` > `DoneWalk` > `UsbLog` > `UsbFormat` > `UsbVFormat` | 48 |
| nt4 | EHCI | 1,036 | the same to `UsbPollAll`, then `EhciPoll` > `CheckQh` > `UsbTtClearReport` > `UsbLog` > `UsbFormat` > `UsbVFormat` | 48 |
| nt4 | interim xHCI | 1,124 | the same to `UsbCancelPipe`, then `XhciCancel` > `StopEp` > `UsbPollAll` > `XhciPoll` > `HandleTransferEvent` > `UsbLog` > `UsbFormat` > `UsbVFormat` | 48 |
| wdk71 | UHCI | 2,176 | the same to `UhciPoll`, then `UhciFail` > `UsbLog` > `UsbFormat` > `UsbVFormat` | 192 |
| wdk71 | OHCI | 2,128 | the same to `UsbPollAll`, then `OhciPoll` > `OhciFail` > `UsbLog` > `UsbFormat` > `UsbVFormat` | 136 |
| wdk71 | EHCI | 2,240 | as nt4's | 136 |
| wdk71 | interim xHCI | 2,480 | as nt4's | 152 |

Two recursions are counted one level only, and named with what each further level may add (the deepest path below the recursive function, an upper bound): `HubRemoveChildren`, once per tier of hubs (USB 2.0, section 4.1.1, at most five hubs below the root), at most 680 bytes a level with nt4 (EHCI 704, interim xHCI 792; with wdk71 1,488 to 1,840); and `UsbTtClearSend`, at most 652 to 764 with nt4 and 1,328 to 1,680 with wdk71. With five tiers of hubs the nt4 figure may grow by up to four levels of `HubRemoveChildren`, some 2,700 to 3,200 bytes; a completion callback a host or class driver gives is the host's, not counted. Open Watcom's stack was not read (no listing is made from its objects).

After those fixes the deepest stacks, their paths and the recursions read the same as at `fd16d7f`. The listings of the MSVC kits change nothing the compiler generates; `build-usb.ps1`'s table and link were as before (every unit ok on the four kits, 25 unresolved names each, 0 outside the seam).
