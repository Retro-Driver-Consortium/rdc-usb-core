# 0116 - The VxD host's split pool, the controllers' bounds and the DOS pin
Proposed for design review, release 2 task 8.4, before its code is written. It amends [record 0035](0035-shared-vxd-helpers.md), sections 1, 3.10 and 5.3, for a host that supplies its DMA memory itself, and completes the part of rdc-usb-dos's record 0010, section 20.5 ("Core 8.4") that [record 0115](0115-vxd-service-clocks-across-interrupt-off.md) leaves open. The clock and wait work of that request is task 8.5 and record 0115 and is not repeated here. The queued transfers of rdc-usb-dos's request are [record 0117](0117-queued-transfers-uhci-ohci-ehci.md).

## 1. Scope and evidence

Task 8.4 reads, in rdc-usb-dos's record 0010, section 20.5: "deliver and identify the accepted DOS pin with the controller sets and shared helper interface above. Extend `rdcv_prepare` and `rdcvheap.c` for separate VMM heap and supplied locked XMS DMA without changing existing Windows hosts' allocation path. Supply per-controller start, cancellation, stop/mask and retention bounds and the pin's 4.12/4.14 port-work evidence." Record 0115, section 4, ends: "Allocation and the other task 8.4 evidence remain separate requirements of the same pin." DOS's section 19.3 asks that `rdcvheap.c` be the sole allocator for the VMM heap and the XMS DMA range, `rdcuvpol.c` retired. Four parts:

| Part | Where answered |
|---|---|
| The split pool: a VMM heap and a DMA range the host supplies, one allocator | Section 2 |
| The controllers' start, cancel, stop, mask and retention bounds | Section 3 |
| The 4.12 and 4.14 port-work evidence | Section 4 |
| The delivery and identification of the pin | Section 5 |

Read at the checkout of this record (core 0.2.0.0 at `cad2e732`):

- `hostlib/vxd/rdcvvmm.c`, `prepare_host`: one pool, `_PageAllocate`'d by the host's ladder, then `rdcv_heap_init(lin, phys, pages * 4096)`. `rdcvheap.c` gives the heap the host's `heap_part` and the rest, in whole pages, to `rdcv_dma_alloc`, a bump allocator that never gives a page back.
- `RdcuSvcDmaAlloc(host, size, align, boundary, devaddr)` and `RdcuSvcDmaFree(host, p, size)` (rdcuhost.h): the services a VxD host built on the helpers must implement. The callers depend on `align`, `boundary` and the free: xHCI's common block asks for an alignment of 8 KB when its scratchpad array exceeds a page and the start is refused when the device address is misaligned (`xhci_adapt.c`); `HsPageAllocOn` aligns a block over a page to its rounded size (`usbhsvc.h`); xHCI staging allocates and frees 64 KB slabs for each pipe; the class adapters take bounce buffers with a 64 KB boundary and free them at the pipe's close. A bump allocator with no free and page alignment on the linear offset cannot serve them: pages leak at every pipe reopen and alignment depends on what came before.
- `RdcuSvcDmaKeep(host)`: "the host keeps every block `RdcuSvcDmaAlloc` gave this controller", so a host's allocator tracks the owner of each block.
- DOS's real-mode allocator `src/dos/rdcuos.c` (`dma_take`, `dma_give`): a page bitmap, alignment on the physical address, boundary, the never-reuse accounting; the allocator DOS's section 19.3 wants moved here.
- AGENTS.md's second exception and `rdcvlib.h`: no file of `hostlib/vxd` includes a header of `src/`.

## 2. The split pool

### 2.1 What a host supplies, and what it guarantees

`RDCV_HOST` gains three members appended after `host_size`, so that no member of the structure moves: `dma_lin`, `dma_phys`, `dma_bytes`. This amends record 0115, section 4, where `host_size` is the last member: a host and the helpers are built from the same pinned `rdcvlib.h`, and the three members are read only where `host_size` equals this structure's size. The legacy `rdcv_prepare` and a qualified host that leaves all three 0 never read a range: the path is byte for byte what it is (an all-zero triple is the bypass, tested first, before any other check). A host that sets them supplies a range that it guarantees:

- locked, physically contiguous (the XMS lock under HIMEM, or the proof under EMM386 or paging that rdc-usb-dos's record 0010, section 20.2 and question 1183 state), mapped at `dma_lin` for the whole lifetime, with page-aligned addresses and length;
- unreachable by any bus master of an earlier lifetime: DOS's proof at 1606h of a verified halt or fence, or a fresh range. The helper cannot check this and does not claim to; it remembers a controller kept in this lifetime (section 2.3), and a controller kept in an earlier one is DOS's to exclude by replacing the range. The host-seam test is that the host refuses or replaces a range with a kept owner of the earlier lifetime; the helper has no memory of it.

The order of `rdcv_prepare_qualified` with a range, each step able to fail and each failure giving back what the earlier steps took:

1. All three members 0: the bypass, nothing below runs.
2. Argument checks with no VMM call, in overflow-safe form (the exclusive ends `dma_phys + dma_bytes` and `dma_lin + dma_bytes` tested as `bytes <= 0xFFFFFFFF - start`, never as a sum that wraps): every member a multiple of 4096; `dma_bytes` nonzero, at least 16 pages and at most `RDCV_DMA_MAX_PAGES` (8,192, 32 MB); `dma_lin` and `dma_phys` nonzero; the physical end not past 2^32 or past `(max_phys_page + 1) * 4096`. A failure is `RDCV_ERR_DMA` (-8, the next after `RDCV_ERR_FENCE`).
3. The VMM pool from the ladder (as now: `RDCV_ERR_NOPOOL` on refusal).
4. The overlap check, once the pool's linear address is known, in the same overflow-safe form: on overlap of the pool's linear span with the range's, the VMM pool is freed and `RDCV_ERR_DMA` returned, the range untouched.
5. The allocator's metadata (the run table and bitmap of 2.2) taken from the heap; failure frees the pool and returns `RDCV_ERR_NOPOOL`.
6. The remaining prepare steps that can fail (the PCI probe, the clock check, the windows mapped ahead) as they are.
7. Last, the range zeroed once (2.3) and the state set to prepared. A failure at 3 to 6 has written nothing to the range.

On the split path, `max_phys_page` bounds the supplied DMA range. The VMM
heap is allocated without that limit. rdc-usb-dos record 0010, section 6.3,
is being amended to match.

### 2.2 The pool, the range and one allocator

With a range supplied the VMM pool from the ladder is the heap alone: fixed pages, no contiguity or alignment flag asked, all of it the heap (`heap_part` does not apply). `rdcv_pool` answers `phys` 0 in that case, since the pool is no longer a contiguous physical run. The range is described by two structures in the heap, made at step 5:

- a **run table** with one slot per page, indexed by each run's first page. Each live slot records the page count and owner. A pending slot also records its scrub progress and the next pending slot in the FIFO. A slot with a zero page count is empty. The kept-owner bit applies to all live runs of that owner.
- a **page bitmap** (one bit a page, set for every page in a run), a quick map for the first-fit scan.

Entry points:

- `void *rdcv_dma_alloc_within(u32 size, u32 align, u32 boundary, u32 owner, u32 *phys)`: first fit, over the bitmap word by word, of a run of whole pages whose **physical** start (`dma_phys + offset`) is aligned to `align` (a power of two, at least a page) and which does not cross a multiple of `boundary` (a power of two at least a page, or 0); NULL when none fits or the table is full. `owner` is below `RDCV_DMA_OWNERS` (32), the host's slot for the controller.
- `int rdcv_dma_free(void *p, u32 size)`: valid only for the **exact run** an allocation returned: `p` is the run's first page's address, the page-rounded `size` equals the run's page count, the run is live and its owner is not kept. Anything else (an interior pointer, a shortened or enlarged size, a size that spans a neighbour, a run already pending or scrubbing, an address outside the range) is refused after validation and before any change: nothing is modified, `rdcv_stats.dma_bad_free` counts it, the first is logged. A free of a kept owner's run is the one silent no-op (the contract's "keep for the rest of the run", 2.3). `RdcuSvcDmaFree` "cannot fail": a refused free is a core bug and is logged, never an error returned to the core.

`rdcv_dma_alloc(size, &phys)`, the existing entry, with a range supplied calls `rdcv_dma_alloc_within(size, 4096, 0, 0, phys)`; with none supplied it is the bump allocator of `rdcvheap.c`, unchanged and not touching the run table. The host's `RdcuSvcDmaAlloc` and `RdcuSvcDmaFree` are wrappers on the two entry points; the wrapper maps its `RDCU_HOST` to the controller slot it already keeps and passes it as `owner`. DOS's `rdcuvpol.c` is retired and its tests move onto these.

**Work caps.** Allocation visits at most 256 bitmap words and examines at most 128 free extents per call. A word that proves its isolated holes too short is skipped without examining the individual extents. The search returns NULL if finding a fitting extent would exceed the cap. It uses bit scans to skip spans, rejects extents shorter than the request before checking alignment and boundary, and addresses the run slot directly. The bitmap scan and word updates run with interrupts enabled. Neither allocation nor scrub shifts run entries. Exact free looks up one slot.

**Exclusion.** Allocation, free and scrub serialize in interrupt-enabled work or pump context. An IRQ can set a kept-owner bit and read the published range, but cannot inspect or move the run table or bitmap. Saved-flags exclusion covers the allocation's final kept-owner check and publication, free's decision and enqueue, and the scrub's claim and final retirement. A free ordered before keep is already safe to release. One ordered after keep does nothing.

The alignment and boundary loss counters count skipped pages in the extent selected by a successful allocation. They include realignment after a boundary crossing. Rejected extents and failed requests contribute nothing.

### 2.3 Keep, scrub and the lifetime

- `void rdcv_dma_keep(u32 owner)` sets the kept-owner bit under saved flags from any context. Live runs of a kept owner stay allocated for the lifetime. Pending runs were already safe to release.
- The prepare zeros the range once and measures the time for each page using the available TSC. Arm converts the slowest page measurement at the qualified slow rate and calculates the scrub allowance with interrupts enabled before timer registration. The resulting page time is an estimate with 12.5 percent headroom, rounded conservatively. The reservation also includes the qualified interrupt allowance and bookkeeping. An overrun latches the span fault and fences USB for the session under record 0115, question 1692 (a). Startup time grows with the range size.
- The pump scrubs the FIFO head as an IF-enabled SYNC segment after callbacks. It chooses up to four pages that fit the qualified callback and pump-tail bounds and any enclosing reservation. The pump sets aside the fixed tail cost and all deferred-slot costs before it assigns the rest to scrub. It charges the whole scrub allowance before arming delivery, including room calculation, clock admission and sizing. Admission that would need a gap retry skips the pass. Sizing subtracts elapsed time from the reservation before starting the stores or releasing bitmap words. If even one page cannot fit at arm, it logs this once and pending pages stay unavailable for the lifetime. A transient lack of headroom skips a pass.
- A run stays unavailable until its last page is zero. Completion clears its bitmap and retires its slot. Allocation failure logs the number of pages still pending. Duplicate and inexact frees are refused.
- `rdcv_dma_range(u32 *lin, u32 *phys, u32 *bytes, u32 *high_bytes)`, any context, touches nothing: the range, and `high_bytes`, `dma_high * 4096`, the byte offset from `dma_phys` of the end of the highest page ever handed out, independent of what is in use now. DOS releases the suffix from `dma_phys + high_bytes`, rounded up to its XMS block granularity (it must round up, never down), at once, and holds the prefix until its proof (record 0010, section 20.2). It answers 0s before the prepare and for a host that supplied none.
- A failed prepare gives the VMM pool back as it does and leaves the range untouched. `rdcv_heap_drop` at a failed arm stops the heap and the range: both allocators answer NULL. The range is never freed by the helper; its release is DOS's, at 1606h, on the proof of record 0010. A second prepare stays refused ("once only"); a new lifetime supplies the range again.

### 2.4 How much DMA memory the controllers take

`hostlib/vxd` cannot read the cores' constants, and the need of an xHCI depends on the hardware (`commonBytes` from HCSPARAMS2's scratchpad count, up to 1,023 pages; 64 KB staging slabs; the 64 KB configuration block; the sub-pool's page for each size class). The core publishes it through the contract:

`RDCU_STATUS RdcuCtlDmaNeed(RDCU_CTL *ctl, RDCU_DMA_NEED *need)`, work context, after `RdcuCtlCreate`, never waiting, writing no register. Before the core has mapped its registers (every call before the start, and before the qualified arm gives the mapping) it answers the worst case its class can take (an xHCI: 1,023 scratchpad pages) with `Exact` 0; after the start it answers the controller's own figures with `Exact` 1; a controller that no longer answers (gone) answers `RDCU_E_GONE`. `RDCU_DMA_NEED`: `Base` (bytes the controller takes at its start with no device: frame list, skeleton, root hub default pipe, common block), `PerDevice`, `PerBulkPipe`, `PerIntPipe` (after record 0117), each rounded up to whole pages **per run** with the run's own alignment and boundary loss added, `Align`, `Boundary` (the largest it asks), and `Margin` (pages DOS adds for fragmentation). The contract version is 0.43, shared with record 0117: the one minor carries `RdcuCtlDmaNeed`, `RDCU_CAP_DMA_ZEROED`, `RDCU_CAP_SEGMENT_BOUNDED` and the queued-transfer statements, and whichever record merges first states it. `Base` and the other terms count pages, the table counts runs and is never the limit (2.2), so a page count is the whole need.

What it promises, and what it does not: **an admission guarantee for `Base` only**, allocated first from a range with no earlier allocation (the start is the first allocation at admission): a range of `Base` bytes starts the controller. The per-device and per-pipe terms and `Margin` are a **sizing estimate**, each with its alignment loss counted and the margin sized for holes of at most one run's slack per live run; a first-fit allocator with holes, kept pages and scrub-pending pages cannot promise more, and a pipe's open may still be refused on an `RdcuSvcDmaAlloc` failure, which the cores handle. The tests: a start on exactly `Base` bytes passes and one page less fails cleanly; the largest device and pipe set the core allows opens within `Base + n * PerDevice + m * PerPipe + Margin` against the fake allocator with kept runs and scrub-pending pages present (the scrub completed first), and a controller driven past its stated figure fails the case. DOS adds its own term (bounce buffers, class use; record 0010, section 19.3 and question 1187).

| Controller | Base (pages) | PerDevice (pages) | PerBulkPipe (pages) | PerIntPipe (pages) | Align and Boundary (bytes) | Margin (pages) |
|---|---:|---:|---:|---:|---:|---:|
| UHCI | 2 (frame list and the skeleton QH pool page) | 38 (device page, default QH and TDs, and a 16-page configuration run with up to 15 pages of alignment loss) | 66 (QH and up to 4,097 TDs at the minimum packet size the pipe open accepts) | 2 (QH and 3 TDs) | 65,536 | 15 per supported device slot |
| OHCI | 2 (HCCA and one shared ED page) | 33 (device page, endpoint zero and a 16-page configuration bounce with up to 15 pages of alignment loss) | 1 (ED and 12 TDs) | 1 (ED and 12 TDs) | 65,536 | 2 (one page per size class at start) |
| EHCI | 4 (frame list, halted qTD and two QH pages) | 34 (device page, endpoint zero and a 16-page configuration bounce with up to 15 pages of alignment loss) | 3 (QH and up to 80 qTDs) | 2 (QH and 3 qTDs) | 65,536 | 15 per supported device slot |
| xHCI | Common and enumeration scratch runs, with their 2 GiB boundary loss and common alignment loss; up to the configured staging slabs and one control slab, with one partial slab of boundary loss | The 64 KiB configuration run and its alignment loss | The ordinary pipe staging run, reserve slab, and largest stream ring and staging runs, with their boundary losses | One staging page and `HCD_PIPE_XFERS` small buffers, rounded and with boundary loss | 65,536 and 2,147,483,648 | One run of slack for the common, scratch, configuration, stream and pipe terms and each start slab |

### 2.5 Tests

`test_vxd_heap.c` and a new `tests/test-heap-mutations.py` (registered where the other mutation scripts are run, `tests/test-checks.ps1` and `tests/test-suite-coverage.py`):

- the existing pool cases unchanged, with a golden comparison of the heap and DMA addresses of a recorded run, and a legacy `rdcv_prepare` that never reads the three members; an all-zero triple on the qualified prepare is the same run;
- every refused shape of 2.1 step 2, with the overflow cases (an end that wraps), the overlap of step 4 (pool freed once, range untouched), a metadata failure at step 5, and the order of steps 3 to 7 (nothing written to the range before the last);
- the bitmap: alignment on the physical address, with a `dma_phys` whose linear offset is aligned and physical is not and the reverse; a boundary crossing; first fit; exhaustion; the loss statistics; the table full;
- the exact-run free: an interior pointer, a shortened size, an enlarged size, a size that spans two adjacent live runs, a run already `PENDING`, a free outside the range, a duplicate before the scrub; each refused with **no state change** (the table and bitmap compared byte for byte before and after);
- keep: a free after `rdcv_dma_keep` frees nothing and the run is never handed out; another owner's runs unaffected; a keep interleaved with a free and with a scrub's claim (the fake runs the keep at the exclusion's boundary and finds the free either wholly before or wholly after);
- scrub: a freed run cannot be allocated until scrubbed; up to four pages per call, short tails and IRQ service during a slow zero; the zero test on a poisoned range; the first use zeroed at prepare;
- the caps: a fragmented range of 8,192 pages and a full table, each operation's counted words and entries at most the caps, and the exclusion's total at most its limit;
- a failed arm: the VMM pool freed once, the range untouched, both allocators NULL;
- the xHCI start sequence (an 8 KB-aligned common block, 64 KB slabs with a 64 KB boundary, bounce buffers) repeated for 1,000 pipe reopens with no growth in `dma_peak`, the scrub running between reopens (otherwise the peak grows or an allocation fails by design);
- the scrub as a reserved segment: a short enclosing reservation defers the call, a short pump tail admits fewer pages, and a pump tail that cannot fit one page logs once. Allocate into an earlier hole while a run is pending and while a run is partly scrubbed. Completing either run preserves live neighbors and advances to the next pending slot.

Altered copies, each required to fail its case: alignment on the linear offset; the boundary check dropped; the exact-run check relaxed to a page-in-range check; the duplicate check dropped; the keep ignored; the keep outside the exclusion; a freed run allocatable before the scrub; the scrub dropped; the prepare's zeroing dropped or moved before the later steps; the overflow-unsafe end computation; the overlap check dropped; the range bound check removed; the flags dropped when no range is supplied; the legacy path made to read the members; a scan inside the exclusion, pending FIFO or resume state lost on insertion, completion fails to advance the FIFO, a kept owner can allocate, the pump does not debit the scrub; the scrub run outside a reservation or without its maximum; the run table sized below the page count with the need unchanged.

## 3. The controllers' bounds

Record 0115, section 7.9, tabulates the stop, cancel, close, release and BIOS-return steps of the four controllers with Bus Master Enable clear. What the request names and that table does not carry is the start, the interrupt mask and the retention.

### 3.1 Start waits park; stop waits stay as they are

Record 0115, section 7.1, defines a reservation as a pump callback from its entry to its park or return, at most `CallbackUs`, and refuses a stall whose bound exceeds the reservation's remainder, latching a span fault and fencing the generation (which under question 1692 (a) leaves USB off for the session). The start's register waits and two further start-only intervals are stalls today:

- UHCI: `UhciStartUp` polls `HCRESET` through `HsPollRegOn` with the start's stall budget. The stop halt and BIOS hand-back retain their stall polls;
- OHCI: `OhciStartUp` parks on the firmware-request and SMM ownership polls. HCCA and ED allocation precede HCR. PCI bus mastering is enabled ahead of HCR after USBRESET is verified, leaving the HCR-clear to USBOPERATIONAL span for MMIO alone;
- EHCI: `EhciStartUp` parks through `WaitOpSleep` for HCRESET and HCHalted clear, and requests the parking halt when the controller is found running. `EhciHandoff` parks at its existing 10 ms sleep. The stop and failed-start cleanup call the stall halt. A failed start clears Bus Master Enable only after the halt is proved and keeps DMA if the halt cannot be proved;
- xHCI: the start parks on legacy ownership, HCHalted, HCRST and CNR. The Intel post-HCRST floor uses a 2 ms sleep. A fresh zeroed grant skips the common-buffer zero. An explicit zero runs in four-page pieces on a qualified start and in one pass on other starts. Resume, quiesce and below-passive recovery keep their existing wait forms.

They change **for the start's callers, and for no other** (the start's waits only; `RdcuCtlStop` also runs in work context and keeps its stall form; a caller is a start caller by the function it is called from, not by the context it runs in), except the OHCI reset wait: a shared helper `HsPollReg` (in `usbhsvc.h`, after `HsSleepB`) reads the register, tests it, and otherwise sleeps with the sleep service (a park on the qualified path; the cancel word ends it with `HsAbandon`, as `HsSleepB` does) up to the time-out measured on `OsTimeMs`. EHCI's `WaitOpSleep` is its first user. A work-context start outside the qualified segment budget
polls in 20 us stalls for up to 1 ms per wait before it sleeps. The
qualified host states `RDCU_CAP_SEGMENT_BOUNDED` on every controller's
`RDCU_START.Caps` to select immediate parking on the first unsettled read.
The bit also selects segmented common-buffer zeroing on xHCI. For UHCI,
OHCI and EHCI, `UsbCtlStart` checks the size of `RDCU_START` before
setting the shared stall budget for the duration of the controller start.
A partial stall step exhausts the budget so the next unsettled read sleeps.
The xHCI start variant uses the same helper and leaves the 10 ms stall
phase of `XhciWaitForBitsTimed` for its existing callers. The fixed 2 ms
xHCI reset floor still uses the host sleep service.

**OHCI's `HCR` wait stays a stall poll, capped at 100 us** (OHCI 1.0a, section 5.1.1.4: after the reset completes the controller is in UsbSuspend and must be set operational within 2 ms, or it moves on by itself). The spec bound of the reset is 10 us; the loop is `RDCU_START_SEG_STALL_US`-bound and on a time-out the start fails (the cleanup path), never a park followed by a retry. **The span from the `HCR` read that sees it clear to the write of `CTL_HCFS_OPER` is one segment**: stall poll and register writes and schedule linking only, with no park, no sleep, no allocation and no log in it. **`OhciStartUp` takes the HCCA and ED allocations before the `HCR` write** (they only write memory), so that on every host, including one whose `RdcuSvcDmaAlloc` may wait, the span holds nothing that can wait, at most 2 ms and at most `CallbackUs`. A parking `HsPollReg` there would park at least one sleep minimum plus the dispatch delay (up to the 10 ms pump period) after the first read still sees `HCR` set, and the window would be gone on every OHCI start. UHCI, EHCI and xHCI have no such window after their reset, so their parking polls stand. A caller that is not a start keeps its present form and its present bound in record 0115, section 7.9: the stop's `EhciHalt` and `WaitOp` (shared with the start; the start calls the polling variant, the stop the stall variant, chosen by the caller, not by the helper), the xHCI stop-only whole-stall fallback (`HcdSvcWaitMs` under the quiesce's mark), and the xHCI recovery path that cannot sleep (`xhciCtlRecoverSettle`, the recovery DPC), which keeps the 1,000 us stall.

- The post-HCRST floor in the start (a start caller) is a sleep of 2 ms, never less than the 1 ms the erratum needs (a sleep is "at least"). If cancellation ends the sleep early, the start
  stalls for the full 1 ms floor before returning because the host clock may
  be too coarse to credit any part of the interrupted sleep.
  `InitBelowPassive` and the recovery DPC keep the stall.
- `xhciZeroCommonBuffer` is skipped where the block is fresh from `RdcuSvcDmaAlloc` on a host stating `RDCU_CAP_DMA_ZEROED` (the range path guarantees zeroed memory by 2.3's prepare zero and the scrub; the capability is the contract's statement that `RdcuSvcDmaAlloc` returns zeroed memory) and the block was not used by an earlier start; otherwise it zeroes in pieces of `RDCU_ZERO_PIECE_PAGES` (4) with a park between pieces on the qualified path (a work-context sleep of the minimum), so that no segment zeroes more than four pages. A qualified host requests this through `RDCU_CAP_SEGMENT_BOUNDED` in `RDCU_START.Caps`, independently of the fresh-DMA guarantee. Without that capability the explicit zero runs in one pass. Reset and reuse semantics are unchanged: the block reads zero at the step of the writes either way.

A sleeping poll observes a transition at the next host wake. Allow for
one sleep minimum and the host's dispatch delay, plus the initial stall
budget for hosts using it. For the qualified VxD, dispatch includes the
pump period (`RDCV_HOST.period_ms`, 10 ms) and `DispatchUs` from
record 0115.

The host suites measure the following healthy starts on a virtual wall
clock. Each cell lists elapsed milliseconds and sleep calls. The WDM
model uses a 16 ms clock and advances to the first tick that satisfies
the requested sleep plus 17 ms, then applies a dispatch delay of 0 or
16 ms. The EHCI host model waits for the requested sleep plus one
clock step, using steps of 10 and 16 ms. The measured xHCI HCRST and CNR
bits both settle 3 ms after the reset write. The table reports the extra
wait for HCRST after the reset floor and for CNR after HCRST. The before
measurements use the same clocks with the initial stall budget disabled.

| Start case | Per-wait wall time / sleeps | Full start before | Full start with stall-first polls |
|---|---|---:|---:|
| WDM xHCI, 0 ms dispatch delay | BIOS handoff 1/0, halt 1/0, reset floor 32/1, HCRST 0/0, CNR 0/0, run 32/1 | 432/13 | 368/11 |
| WDM xHCI, 16 ms dispatch delay | BIOS handoff 1/0, halt 1/0, reset floor 48/1, HCRST 0/0, CNR 0/0, run 48/1 | 544/11 | 448/9 |
| EHCI host, 10 ms guard, 1 ms transitions | halt 1/0, HCRESET 1/0, run 1/0 | 110/5 | 50/2 |
| EHCI host, 16 ms guard, 3 ms transitions | halt 32/1, HCRESET 32/1, run 32/1 | 176/5 | 176/5 |
| OHCI with the EHCI host sleep model, 10 ms guard, 1 ms IR transition | IR handoff 1/0 | 40/2 | 20/1 |
| UHCI with the EHCI host sleep model, 10 ms guard, 1 ms reset transition | HCRESET 1/0 | 90/4 | 70/3 |
| UHCI with the EHCI host sleep model, 16 ms guard, 3 ms reset transition | HCRESET 32/1 | 144/4 | 144/4 |

The full starts include the controller's other sleeps, including the
xHCI firmware settle and port-power waits where exercised. WDM adds
zero sleeps for common-buffer zeroing. In the qualified configuration,
the EHCI 1 ms transitions each still park once, for 28 ms and five
parks across the start. The qualified xHCI case parks once for BIOS
handoff, halt, the reset floor and HCRST, zero times for CNR, and twice
for run. The qualified UHCI 1 ms reset parks on the first unsettled read
with zero reset stalls, for 25 ms and four parks across the start.
All three qualified cases keep the 100 us start-segment stall cap.

### 3.2 The bounds, as formulas, and the tests that read them

A start has two bounds, stated apart: the **success path** (every wait taken to its end) and the **cleanup path** (a failed start's mask, halt and quiesce, which are stop forms and keep record 0115's bounds). Each wait's contribution is its time-out plus `ClockResolutionMs` plus one step plus, for a parking poll, one sleep minimum and the host dispatch delay. From the code at the checkout (a bound the test drives, not a figure this record fixes), with the outcome of a time-out beside it:

| Controller | Waits of the start | On time-out |
|---|---|---|
| UHCI | sleeps `UHCI_BEFORE_RESET_MS` (2 ms), `UHCI_GLOBAL_RESET_MS` (20 ms) and `UHCI_RUN_SETTLE_MS` (2 ms). The `HCRESET` poll parks to `UHCI_RESET_WAIT_MS` (100 ms), with a 1 ms sleep minimum and the dispatch delay | the start fails. Cleanup masks interrupts and uses the stop's halt poll, at most 500 stalls of 100 us, keeping DMA when halt cannot be proved |
| OHCI | The firmware request and SMM ownership polls park in 1 ms sleeps to `OHCI_FIRMWARE_WAIT_MS` and `OHCI_SMM_WAIT_MS` (1,000 ms each). The alternate bus reset delay is `OHCI_RESET_SLEEP_MS` (50 ms). HCR polls in `OHCI_HCR_STALL_US` (10 us) stalls to `OHCI_HCR_WAIT_US` (100 us). The operational settle is `OHCI_OPER_SLEEP_MS` (2 ms). Port power waits for the greater of `OHCI_POWER_MIN_MS` (20 ms) and POTPGT times `OHCI_POWER_UNIT_MS` (2 ms), at most 510 ms. | An ownership timeout logs and continues. An HCR timeout fails the start. Cleanup reads back the mask, waits for USBRESET in up to 500 stalls of 100 us, and keeps DMA if halt cannot be proved. |
| EHCI | Found-running halt (`EHCI_START_HALT_MS`, 50 ms), HCRESET (`EHCI_START_RESET_MS`, 250 ms) and HCHalted clear (`EHCI_START_RUN_MS`, 100 ms) poll in 1 ms sleeps. The handoff polls in `EHCI_HANDOFF_STEP_MS` (10 ms) sleeps for up to `EHCI_HANDOFF_MS` (1,000 ms) per capability, at most `EHCI_HANDOFF_CAPS` (16). CONFIGFLAG settles for `EHCI_CONFIG_SETTLE_MS` (5 ms) and switched ports power up for `EHCI_PORT_POWER_MS` (20 ms). | A register wait fails the start. Cleanup keeps the 100 us stall form for the halt, at most 50 ms plus clock resolution and one stall. A firmware timeout logs, forces BIOS Owned clear and continues. |
| xHCI | Legacy ownership to `XHCI_HANDOFF_TIMEOUT_MS`; halt to `XHCI_HALT_TIMEOUT_MS`; firmware settling for `XHCI_FW_HALT_WAIT_MS` in `XHCI_FW_HALT_STEP_MS` sleeps; four polls to `XHCI_RESET_TIMEOUT_MS` each (CNR clear before the write, previous HCRST clear, HCRST clear after the write, CNR clear after it); `XHCI_RESET_FLOOR_MS` between the write and its first poll; HCHalted clear to `XHCI_RUN_TIMEOUT_MS`; an initial port power delay and up to two power readback passes of `XHCI_PORT_POWER_SETTLE_MS` each, stepping by `XHCI_PORT_POWER_POLL_MS`. A qualified start that explicitly zeroes the common buffer adds at most one sleep per completed four-page piece before the last. | The handoff logs `handoff.bios.held` and continues on timeout. A halt, reset or run timeout fails the start. Port readback counts ports that missed the requested power state. Cancellation ends the start and enters its cleanup path. |

The mask (record 0109) and the retention are register-only or bookkeeping and wait on nothing: UHCI writes USBINTR 0, reads it back and proves the PCI mask; OHCI writes `HcInterruptDisable` and reads back; EHCI writes USBINTR 0 and reads back; the xHCI's is the register-only quiesce of record 0115, section 7.9 (`XhciCtlStop`, `xhciQuiesceBounded`, interrupts masked, Run/Stop clear), and its keep is `RdcuSvcDmaKeep` reaching the owner after a halt not proved. Retention is `Hc->DmaKept`, the OHCI zombie EDs whose TDs the done queue has not returned, EHCI's kept queue heads and `Held` transfers (record 0016), the xHCI's kept blocks; every kept block is reached by `rdcv_dma_keep` on the owner of its controller (2.3).

The tests are in each controller's contract suite (`test_uhci_ct.c`, `test_ohci_ct.c`, `test_ehci_ct.c`, `test_xhci_ctl.c`), through the fake host, which counts sleeps, stalls and parks, advances its clock and delivers a wake late by up to the pump period:

0. **OHCI's window.** The fake records the time from the `HCR` read that sees it clear to the `CTL_HCFS_OPER` write and requires at most 2 ms and no service call other than register access in between (no park, sleep, allocation or log), the allocations having been made before the `HCR` write; a never-clearing `HCR` fails the start within the 100 us segment stall cap.
1. **Every loop driven to its time-out.** For each wait of the table (the OHCI `HCR` poll in stalls against its 100 us cap, the rest in elapsed time) the fake holds the register at the value that never satisfies it; the suite asserts the outcome of the table's last column (the start fails, or continues with the note), that the elapsed fake time is at least the wait's bound and at most the bound plus `ClockResolutionMs` plus one step plus the sleep minimum plus the late wake, and that the start's sum is within the success formula, computed by the test from the constants the cores define beside the waits (`UHCI_RESET_WAIT_MS` and so on). A wait changed in the source changes its constant or fails.
2. **Segment stall and work cap.** Between two parks the fake records the stall total, the bytes zeroed and the metadata operations; the suite requires a stall total at most `RDCU_START_SEG_STALL_US` (100 us) plus the register reads' bookkeeping, at most four pages zeroed, and the allocator's capped operations (2.2) charged at the fake's cost, the largest admitted common buffer and a fragmented range included, the total at most `CallbackUs`.
3. **Cancel word.** Each start wait ends at the cancel word with `HsAbandon`. After it no register is written **except** the failed start's own obligations that the contract states (rdcuhost.h, the failed start's handshake: the interrupt mask, the halt and the keep); the test lists those writes and fails on any other. The stop-form waits keep record 0115's cancel behaviour and are tested there.
4. **Mask and retention paths** of all four controllers with the cancel word set: no wait, the registers read back, the keep reaching the owner, and the xHCI quiesce's whole-stall mark only inside its first halt wait.
5. **Cleanup path** bounds: each controller's failed-start cleanup within record 0115's stop bounds.

Altered copies: OHCI's `HCR` wait turned into a parking poll, or the allocations moved back between the reset and the operational write (the 0. span test fails); a parking poll turned back into a stall loop; the post-HCRST stall back in the start; the whole-buffer zero back in one piece; a stop-form wait changed to the polling form; a time-out lengthened or shortened; a wait that ignores the cancel word; the handoff made to fail the start; the keep not reaching the owner.

## 4. The 4.12 and 4.14 port-work evidence

Tasks 4.12 (xHCI root-port work at start for a host of the contract alone) and 4.14 ([record 0114](0114-xhci-gone-port-ticket-repoll.md)) are open in `docs/roadmap-release-2.md`, and rdc-usb-dos's xHCI step waits on them. This record asks nothing new of them. It makes them dependencies of the pin: the pin names the commit at which each is merged and the host suites that read it (`test_xhci_enumctl.c`, `test_xhci_gonelatch.c`, `test_xhci_gone.c` and the cases 4.14 adds). The pin is not produced until both are ticked.

## 5. Delivering and identifying the pin

DOS builds from its `core.commit` and the same input-manifest package ID. The core gives DOS what that needs in one statement whose every line is a fact that can be checked at any later commit. The statement is a deliverable of its own, **task 8.4-P**, after task 8.4's implementation and evidence are merged: task 8.4 is ticked at its own evidence (sections 2 to 4), not at the pin, so that producing the pin never waits on a task that requires the pin.

- **The commit and its tag.** The pin names one commit, the one the statement was authored on top of. The core's main is squash-only, and a squash makes a new commit, so the commit the statement names survives only through a tag: the maintainers create the tag `dos-pin-1` (`dos-pin-2` for a later pin) on that commit before DOS adopts it. I do not tag; the request is written here and repeated in the report that offers the pin. After the squash the tag, resolving to the named commit, is the authority, and the check requires it.
- **What holds each list.** The helper units are the files of `hostlib/vxd` that `scripts/build-vxdh.ps1` builds, read from its own list. The controller units are in a new file in the core, `scripts/dos-core-units.txt`, agreed with DOS (its record 0010, section 20.2, asks for a common inventory consumed by the VxD compile check): the three cores, the DOS selection of the xHCI units and `xhci_adapt_off.c`, the contract units of `src/common` and `src/include`. `scripts/xhci-part-lists.py` is rdc-usb-windows's list and is not the source. A test (`tests/test-dos-units.py`, run by `scripts/test-usb.ps1`) compiles every unit of the file for the four toolchains' compile-only check and fails if a file named is missing or a `src/` file the compile reaches is not named.
- **The statement.** `docs/testing/dos-pin.md` carries: the commit; the tag name; `RDCU_CONTRACT_VERSION`; the two lists with each file's SHA-256 at that commit; `hostlib/vxd/services.txt`'s hash; the tasks it carries (4.12, 4.14, 8.5, 8.4, 3.39 and their merge commits); and, for each suite and each altered-copy script, its name, its exit status and the SHA-256 of its log from **one named run at the pin commit**, whose log folder is retained with the statement (copied into the maintainers' release record folder and named there). Results are recorded, not regenerated.
- **The check.** `scripts/vxd-pin-report.py --check` resolves the tag (it must exist and peel to the named commit; before the tag exists, the commit must be an ancestor of `HEAD`), exports that commit's tree with `git archive`, regenerates everything the statement says of the lists and hashes from the tree and compares, recomputes the SHA-256 of every retained log file and compares it with the recorded digest, and requires each log's recorded exit status 0 and its header to name the same commit. It does not rerun suites. At a later commit it still passes, since it reads the named commit, not `HEAD`. The check lives in this script, not in `scripts/check-lists.ps1`, which checks the roadmap's lists.
- **When.** One pin carries tasks 4.12, 4.14, 8.5, 8.4 and 3.39 together (the maintainers' decision on question 1694): the statement is produced after all five are merged and every gate passes at one commit, and it is named by the tag `dos-pin-1`. **Tag request to the maintainers:** create `dos-pin-1` on the commit the statement names, before rdc-usb-dos adopts it; I never tag. There is no partial pin: if 3.39 is not ready when the rest is, no pin is offered.

## 6. What does not change

Sections 3 to 5 add statements, tests and one shared wait helper; section 2 adds an opt-in input to a helper no host uses today, and the contract gains `RdcuCtlDmaNeed`, `RDCU_CAP_DMA_ZEROED` and `RDCU_CAP_SEGMENT_BOUNDED`. The Windows-host start readings in section 3.1 show 64 and 96 ms
saved on xHCI, 60 ms saved with 1 ms EHCI transitions and 20 ms saved
on OHCI. UHCI saves 20 ms and one sleep with a 1 ms reset transition.
For the 3 ms EHCI and UHCI transitions, each poll takes the full 1 ms
stall budget and one sleep and observes the transition on the same
clock tick as the version that sleeps immediately. The extra
time at a register transition is bounded by one stall budget plus one
sleep and its dispatch delay, with the final read permitted after a
late wake. The WDM fixed reset-floor sleep accounts for 19 or 35 ms
in the two readings. The queued transfers are record 0117.

## 7. Dependants

| Consumer | What it reads of this change |
|---|---|
| rdc-usb-dos: `RDCUENH.386` and `RDCUW30.386` (its Phase 7, `src/win386`, `src/vxd`), `rdcuos.c`; `rdcuvpol.c` retired | The users of `dma_*`, the allocator entry points, `rdcv_dma_range`, `RdcuCtlDmaNeed` and the pin. DOS sets `RDCU_CAP_SEGMENT_BOUNDED` in `RDCU_START.Caps` on every controller. Its pool and XMS models (`enhpoolmodel.c`, `enhxmsmodel.c`) move onto the allocator |
| rdc-usb-windows | No host calls `rdcv_prepare` (`RDCUHCD.VXD` is retired, task 8.3). Its hosts take the start's polling sleep through the cores; `RdcuCtlDmaNeed` and `RDCU_CAP_DMA_ZEROED` are optional for them |
| rdc-usb-function-drivers, rdc-winhid, rdc-winwdm | None |

## 8. Questions for the maintainers

1693. **How does a host that owns its DMA memory give it to the helpers?** (a) Three appended members of `RDCV_HOST` checked at the prepare, the VMM pool then the heap alone, and two readings. (b) A service called between the prepare and the arm to hand the range over, which leaves a state in which the pool exists and the DMA does not. (c) The helper allocates from the XMS driver itself, which no kit service offers on the 3.x targets. (d) (a), with the range served by one allocator on the physical address with alignment, boundary, an exact-run free and keep for each owner, ported from DOS's `rdcuos.c`, the need published by the cores through the contract, and the scrub of 2.3 (recommended: the prepare stays one call, an existing host's path is what it was, the release rule stays DOS's, and DOS has one allocator, not a second on top of a bump). Taken under the maintainers' standing instruction, its recommended option (d), and confirmed by the maintainers.
1694. **When is the pin offered?** (a) Once, after tasks 4.12, 4.14, 8.5, 8.4 and 3.39 are merged and every gate passes at one commit, tagged by the maintainers as `dos-pin-1`, no pin without 3.39. (b) In steps, DOS's pin moving after each task. Decided by the maintainers: (a).
