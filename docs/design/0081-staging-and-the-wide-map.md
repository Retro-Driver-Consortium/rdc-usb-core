# 0081: staging options, lifecycle and the withdrawn wide map (contract 0.31)

Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). Written before its code; nothing is built and nothing was run for it. Its questions 1552 to 1554 are decided under the maintainers' standing instruction, each by its recommended option, not the maintainers' own choice; [an independent review] agreeing with each. The words in brackets stand in for a name in the instruction as given.

**What asks for it.** rdc-usb-windows's question 1910, the maintainers' decision ("we should move"; "better now than later"): task 2.11's remainder is release 1. Each of the thirteen features of that repository's record 0060, section 5.1, moves into this repository by a record of its own (this repository's question 1195). This record takes staging and the wide map. rdc-usb-dos, release 2's monolithic driver combining the cores, must reuse the logic. The moved logic carries no Windows assumption: no IRQL, IRP, PnP or power request, MDL, DMA adapter, registry, system time, kernel thread or NTSTATUS. It reaches its host through the contract's services or the xHCI part alone. Windows' mapping resources and diagnostics stay in rdc-usb-windows.

**Its numbers.** Record 0081; questions 1552 to 1554 used, 1555 unused. Contract 0.31 is this lane's allocation after records 0076 to 0080; at integration take the next minor after those actually merged, updating both repositories together. The contract stays 0.x through release 2 (maintainers). No code or contract header is changed by this draft.

**Its base.** Core dev `a8ff0f37`, contract 0.25; windows dev `1d00e07d`. Coordinates below are physical lines of the files read; the two primary Windows files were compared against that Windows base and have no differences. The inventories are proposals, not evidence of implementation or tests.

**What was read.** The core maintainers' guide; the design index and records 0071 to 0073; record 0050's paired-move rules; the lane plan and inventories A, B and C, especially B section 1 and A's BOT dependency. In core: `src/include/rdcuhost.h` 39-60 (contexts), 874-910 (locks), 1008-1037 (deferred scheduling), 1145-1158 (Xbuf), 1499-1506 (deferred entry); `src/include/rdcuxhc.h` 1-145 (part and start settings); `src/xhci/xhci_adapt_off.c` 146-149 and 305-329 (five hooks); `src/xhci/xhci_adapt.c` 287-301 (object initialization); `src/xhci/xhci_staging.c` 103-193 (byte helper and mapping), 1124-1252 (cancel, run and hold release), 1511-1778 (open, drain, close and DMA keep); `src/xhci/xhci_ctltimers.c` 99-178 (retry and hold timers); `src/xhci/xhci_xferio.c` 2928-2995 (wide withdrawal and close); `src/xhci/xhci_ctl.c` 882-1012 (stop and release). Lists (b) `scripts/rules/xhci-part-entries.txt` 360-366 and 468-469; (c) `scripts/rules/xhci-part-state.txt` 714-715 and 745-762. `scripts/arrival/hcd-ranges.json`'s source pin, stage and DMA partitions were read, not inferred from the Windows coordinates. `scripts/README.md` 39-69 and existing fragments give the fragment form. The existing stage-copy, stage-open, wide-open, timer and DMA-keep host suite files were located and their descriptions read.

In rdc-usb-windows: `src/wdm/rdcu_hcd_stage.c` 1-682 (whole); `rdcu_hcd_dma.c`'s function inventory 116-1162 and wide lifecycle 1132-1162; `rdcu_hcd_ctl.c` 731-753, 920-955, 4341-4378, 4959 and 5304 (settings and lifecycle); record 0060, section 5, especially 5.1 and the staging exception in its built W3 note. Inventories A and C were read for neighboring ownership; their other features are not moved here. The full HAL mapper and ledger bodies were not audited as portable algorithms. No DOS service implementation or guest was read or run for this draft.

## 1. What moves and what stays

C means core logic, W host plumbing, M the explicit split. Coordinates in this table are Windows `src/wdm/` unless prefixed core. The existing 1,778-line `xhci_staging.c` is already core, not newly moved code. Its admission, pools, copies, cancellation, reserve rules and timer algorithms stay recognizable.

| Function and file:line | Cut |
|---|---|
| `rdcu_hcd_stage.c:58,64` `hcdStageBytes` | W: local copy helper for the host's MDL consumers; core already has its own helper at `xhci_staging.c:103`. |
| `:96` `hcdStageDirect`; `:119` `hcdStageQemuDirect` | W: URB/MDL address selection, forced-window platform test and direct-address diagnostics. Move their diagnostic storage out of core, not their platform rules into it. |
| `:149` `hcdStageWinTake`; `:171` `hcdStageWinGive`; `:190` `hcdStageMap` | W: reserve actual host window, return it, map its MDL. |
| `:222` `hcdStageMapProbe`; `:271` `hcdStageProbeOpen`; `:307` `hcdStageProbeClose`; `:327` `hcdStageQemuDetached` | W: probe MDLs, mapping API checks and request-lifetime diagnostics. |
| `:353-422` `RdcuSvcXbufMap` | M: URB lookup, direct address, actual window reservation, partial MDL and mapping remain W. Failure-budget decision becomes a core entry called only after reservation. Successful temporary mapping reports to core for window count and retry reset. |
| `:427-444` `RdcuSvcXbufUnmap` | W: unmap temporary address and return actual host window; direct address needs no release. |
| `:453-459` `hcdStageKick` | M: replace queue-count and DPC insertion by a core pending obligation plus `RdcuSvcKick`; retain old provider until section 5's parity gate. |
| `:466-479` `RdcuSvcStageLock`, `RdcuSvcStageUnlock` | W: concrete lock and token; core uses their contract. |
| `:487-503` `hcdStageDpc`; `:509-512` `HcdStageDpcsInFlight`; `:520-523` `HcdStageDpcDone` | M: DPC object/count W until cutover; core owns pending/running/held obligation thereafter. Held work still completes exactly once. |
| `:532-547` `HcdStageInitObjects` | M: spin lock and old DPC W; core queue/closed/owner/timer/hold initialization C, once per object, with per-start reset kept distinct. |
| `:563-596` `HcdStageOpen` | M: core open/pool/admission sequencing C; StageNt, BotWin, probe and window allocation W. Host reports usable copy capacity, not an MDL count requirement for other hosts. |
| `:601-608` `HcdStageNotes` | W: host URB totals, after core's own notes. Remove callback into host and call host notes from host stop. |
| `:616-631` `HcdStageClose` | W: free windows, BotWin and probe only after core drain/release. Remove callback only when host cleanup is called explicitly after core release, including failed starts. |
| `:640-650` `HcdStageMdlVa`; `:658-682` `HcdStageCopyHead` | W: bounce/BOT CPU access through host MDLs. |
| `rdcu_hcd_dma.c:1142-1145` `HcdDmaWideOpen` | C call placement: internalize `XhciXferWideWithdraw` at start. |
| `:1153-1162` `HcdDmaWideClose` | M: core already owns detach/scan/free-or-retain; core lifecycle calls it. Host increments CommonBuffersKept from a typed close result once and keeps its diagnostic sink. |

The wide map is withdrawn, not a policy to enable large mappings: `XhciXferWideWithdraw` clears enabled/pool/scratch/refill and marks the check not run. `RdcUsbWideMap` remains read and noted but does not enable promotion. `XhciXferWideClose` still preserves an owned pool and frees an unowned pool outside the controller lock. This record does not revive promotion.

Every other DMA function stays W: `hcdLedgerEnter/Exit/Print` (116/130/143), `HcdDmaLedgerInit` (159), `hcdLedgerGateTake/Give` (174/181), `hcdLedgerJoinRec` (190), `HcdDmaLedgerDispatch` (212), `hcdLedgerJoin/Quit` (244/319), `HcdDmaKeepImage` (346), `hcdLedgerCharge/Return/Keep` (363/403/418); `hcdDmaAlloc/Free` (450/483), `hcdDmaEventRingOpen/Close` (511/573), `HcdDmaOpen` (591), `hcdDmaQemuTotals` (656), `HcdDmaAdapterClose` (683), `HcdDmaBlockAlloc/Free/Keep` (727/746/759); `hcdUxVa` (796), `hcdMapStart` (803), `hcdMapDoneDpc` (852), `hcdMapDpc` (872), `HcdDmaMapKick` (886), `hcdMapExecute` (910, prototype 789), `HcdDmaUxQueue/Unmap` (1008/1023), `HcdDmaInitObjects` (1044), `HcdDmaMapDrain` (1090). The event-ring sizing in the mixed `hcdDmaEventRingOpen` is another feature, excluded here. Adapter channels, map registers, asynchronous callbacks, quarantine and boot ledger are Windows lifetime rules. MapGrant/MapGrantRaw/Xstat.MapGrant/ChunkPages continue to describe the actual adapter grant; moving the two wide wrappers removes none of those accesses by itself.

## 2. The contract and the xHCI part

Add these typed declarations to `rdcuxhc.h`, with contract types only. They are proposed names, not entries present at the base:

```
typedef struct RdcuXhciStageOptions {
    RDCU_U32 Size;
    RDCU_U32 StagePoolFound, StagePoolValue;
    RDCU_U32 StagingFound, StagingValue;
    RDCU_U32 WideFound, WideValue;
    RDCU_U32 QemuPool, QemuFault;
    RDCU_U32 CopyMapCapacity;
} RDCU_XHCI_STAGE_OPTIONS;

typedef struct RdcuXhciStageSnapshot {
    RDCU_U32 Size;
    RDCU_U32 Staging, StagePoolFound, StagePoolValue;
    RDCU_U32 Slabs, FreeSlabs, ShortSlabs, WindowFailuresLeft;
    RDCU_U32 WindowMaps, RetryMs, WidePoolsKept;
} RDCU_XHCI_STAGE_SNAPSHOT;

RDCU_STATUS RdcuXhciStageConfigure(RDCU_CTL *ctl,
    const RDCU_XHCI_STAGE_OPTIONS *options);
RDCU_STATUS RdcuXhciStageSnapshot(RDCU_CTL *ctl,
    RDCU_XHCI_STAGE_SNAPSHOT *out);
RDCU_U32 RdcuXhciStageWindowPermit(RDCU_CTL *ctl);
void RdcuXhciStageMapObserved(RDCU_CTL *ctl, RDCU_U32 temporary);
```

Configure: work context, no contract lock held; only while stopped, before pool open, including from the start-settings hook after reset. Copy the whole input; never keep its pointer. Reject a short Size or non-xHCI controller with `RDCU_E_PARAM`, an active staging lifetime with `RDCU_E_BUSY`, without changes. Found words are 0 or 1; reject otherwise. Preserve raw DWORD values for existing pure decoders. A later start reapplies the snapshot after reset, not by writes into core fields. CopyMapCapacity is simultaneous usable CPU-copy mappings; direct-address hosts report at least one without allocating windows. Zero capacity with staging on refuses admission as zero windows does today. Host allocates resources before entering the core start; unused resources can be freed on any refusal. To retain the staging-off allocation behavior, it may Configure while stopped with capacity zero, read the effective Staging snapshot, allocate windows only when on, then Configure the actual capacity before start. This is configuration, not admission; only the core start opens admission. Its start-settings hook reapplies the saved raw snapshot and actual capacity after reset.

Snapshot: work context, no contract lock held; caller supplies Size, short Size refused with `RDCU_E_PARAM`, no partial output. Valid from create through release until destroy. Core takes controller then staging lock, copies its counters/options, releases both; never waits or calls the host while locked. WidePoolsKept is cumulative for the object, so the host can account deltas across releases without counting a retained pool twice. The pool decision and accounting live in core; the Windows ledger remains host-owned.

WindowPermit: deferred or work, no contract lock held; called by the Xbuf service only after it has reserved a real temporary-mapping slot, outside its window lock. Takes StageLock, tests/decrements the core-owned failure budget, releases it, never waits. Returns 0 for an injected refusal, 1 to attempt the map. Budget 255 keeps refusing without decrement; 0 permits. Direct addresses and exhaustion before slot reservation never call it. It is safe to call back into this entry from XbufMap: it does not call XbufMap or run deferred/work recursively. Concurrent permits are serialized. This moves the budget's ownership without guessing the route from an address.

MapObserved: deferred or work, no contract lock held, never waits; temporary is 0 or 1. Report once after a successful map, before returning its address. With 1, take StageLock, increment WindowMaps and reset RetryMs to the existing first retry period; with 0, leave both alone. Failed maps do not report success. The mapping is still host-owned and must be unmapped before callback. No NT, MDL, address-space or platform bit enters either entry. Host forced-window and probe options stay local. QemuFault carries the full raw fault word in the test flavour. The core decodes its own map-failure, hold and invalidation controls. Windows decodes its platform and request-log controls from the host copy. In release builds WindowPermit permits without a test budget; generic hold/pool/fault decoding remains compiled only where it is today.

No new `RdcuSvc` service is required: keep XbufMap/Unmap, DmaAlloc/Free/Keep, memory, locks, atomics, clocks, Sleep, Kick, DeferAt and WakeWork. The deferred stage run is internal to `RdcuCtlDeferred`, before its completion publication; retries/holds use the existing logical timer table. Preserve the old kick's context: StageLock may already be held. Use a locked helper when held and a wrapper taking StageLock when not; never acquire it recursively. Publish pending work through those helpers and ask Kick without running inline. One pending bit may coalesce kicks, but a kick during an active pass must cause another pass. Running and held work retain separate ownership until completion; an idempotent kick is not a reference count.

Lists change only in the pair removing the last external use:

- (a) `HcdStageNotes` and `HcdStageClose` disappear after host stop/failure calls its own notes/cleanup after core release; those bodies remain host functions, no longer core services. `HcdDmaWideClose` disappears when core release owns close and host uses the snapshot delta. `hcdStageKick` and `HcdStageDpcsInFlight` disappear only with deferred parity. QEMU `HcdStageDpcDone` is a related seam, not one of the off definitions; replace its discharge with the same core held-work discharge.
- (b) remove `XhciStageOpen/OpenPool/OpenEnd`, `XhciStageRun`, `XhciStageDrain`, `XhciXferWideWithdraw/Close` after all lifecycle callers convert. `XhciStagePages` remains the DMA service's concern and `XhciStageLedgerFits` remains while its host consumer exists. Shared log entries remain. The new typed part entries replace direct accesses, not an additional unlisted private API.
- (c) retire host writes/initialization of StageClosed, StageQueue, StageCopyQueue, StageOwners, StageTimerSet, StageHoldPoint/Phase/X, StagePoolFound/Value, Staging, QemuStagePool/Fault, StageMapInject, StageWindowMaps and StageRetryMs when their replacement is wired. StageNt and direct-MDL/detached/probe storage move to host state. Move their resets and the corresponding `XhciStageNotes` emissions (1705-1719) to host notes with their existing labels, so core no longer reads Windows-only diagnostic fields. Remove a global row only after counters and all other users have converted; record 0077's readers may still hold rows. Keep the actual map-grant fields until their own consumers change.

## 3. Settings

Device-key paths, names, ranges, defaults, absence handling, test-build guards and INFs do not change. `hcdReadValues`, reapplied through `HcdCtlStartSettings` after reset, remains the reader; `HcdCtlStartValues` alone is not the settings transport.

| Existing setting | Transport and owner |
|---|---|
| `RdcUsbStagePoolKiB` | Raw found/value to Configure; core retains StagePoolFound/Value and uses existing `XhciStagePoolSlabs`. |
| `RdcUsbDmaStaging` | Raw found/value to Configure; core applies existing `XhciStagingOn`, updates its effective Staging and DmaStaging mirror. |
| `RdcUsbWideMap` | Existing host WideSwitch and notes remain; raw found/value to core for its Xpipe observation, with promotion still withdrawn. |
| `RdcUsbQemuStagePool` | Existing absent sentinel to QemuPool; core bounds actual pool exactly as today. |
| `RdcUsbQemuStageFault` | Host supplies the full raw word to QemuFault in the test flavour. Forced Windows window, request logging and unproven-stop host actions retain their current host consumers and original setting bit encodings. Do not move the whole injection framework. |
| `RdcUsbQemuStageMapProbe` | Read and capped on host as today; probe allocation/results remain host diagnostics. Core needs copy capacity, not probe MDLs. |
| `RdcUsbQemuMapGrant` | Host's adapter-grant test value; remains host-side. |

## 4. DOS

These are reuse requirements, not claims that a DOS implementation has been run.

| Piece | Classification and reason |
|---|---|
| Typed options, pool budget and snapshot | AS IS: a host supplies raw values without a registry. |
| Admission, staging copies and reserve accounting already in core | AS IS with Xbuf mapping: direct addresses suffice; no MDL is needed. |
| Window-failure budget and map observation | AS IS: direct addresses bypass the budget; a host offering temporary mappings reports only those attempts/successes. |
| Open/pool/close and withdrawn wide lifecycle | AS IS with existing DMA services; preserve low device addresses and keep-on-unproven-halt. |
| Deferred stage pass, retry and test hold | AS IS with actively pumped deferred work and the existing clock/deadline services. |
| Windows window/probe MDLs, DMA adapter/map-register pump and ledger | WINDOWS-ONLY: concrete Windows mapping/lifetime resources; DOS supplies its own Xbuf and DMA services. |
| Host URB/direct-MDL diagnostics and BotWin | WINDOWS-ONLY representation; BOT's portable protocol consumes normalized bytes through record 0079's cut. |

A no-interrupt host must service `RdcuCtlDeferred` on kicks, ticks and due deadlines while work is parked. During drain, its Sleep/EventWait path pumps deferred work in bounded intervals, with no core lock held, and never recursively runs Work. Hold release and canceled retry discharge must still run. Merely sleeping until owners disappear deadlocks on a polled host. Once drained, no deferred stage path may regain a reference; destroy follows the existing stop exclusion.

Record 0079 relies on BotWin being allocated whenever resume-keep BOT needs short answers, even with staging off. `HcdStageCopyHead`'s exclusive BotWinBusy mapping and its lifetime must outlast BOT consumers. Splitting staging cleanup cannot make BotWin conditional on Staging or free it before BOT is joined. DOS's BOT byte observation supplies equivalent stable bytes without a Windows window.

## 5. Buildable paired steps

Each step is a core change paired with a Windows change and pin, as record 0050 pair 2 (`4c2446e6` in Windows). Each leaves one owner of each word and work obligation. Record 0079 precedes lifecycle cutover; record 0076's pump work precedes the deferred gate. Record 0080's queue can follow this move.

The Windows start opens the staging pool in `hcdStartBody` before `RdcuCtlStart`, whose reset and settings hook run later. While that order stands, the hook cannot call Configure on an open staging lifetime. Move the mapping entries first, with the existing open still initializing the failure budget, then move options, the snapshot and Windows diagnostics together with pool open. That pair can configure capacity before start and reapply it after reset before the core opens admission.

1. Add the typed permit and observation entries in a core unit/header, with core and host test/build source lists updated. Replace Windows' failure-budget decision and map accounting with those entries. The existing start initializes the budget and the old DPC remains the only executor.
2. Add the typed options, configuration and snapshot. Convert settings and move Windows-only storage into the host record. Internalize core initialization and open/pool/OpenEnd plus wide withdrawal in start. Host creates mapping resources first, reports capacity, then enters core start; host frees resources after failed-start core unwind. Reapply the saved options and capacity after reset, before opening admission. Carry every bit of the test-flavour QemuStageFault word in the typed input. The core's copy supplies bit 20 for the invalidation's late drain and bit 21 for the drain between reporting and claiming. Windows keeps the relation request, gap trace and existing drain call order. Core release owns wide close and stage close; host reads the kept delta, emits host notes and frees windows/probe/BotWin after all BOT consumers and staging owners are joined. Until that cleanup order is wired, retain the old cleanup hook. Reconcile all stop, suspend, refusal and failed-start paths.
3. Add pending/running/held deferred accounting and parity tests while the old DPC is still authoritative, without executing a second pass from the shadow state. Show parity for queue insertion failure/coalescing, kick during pass, all hold points, timer cancellation and stop during copy/publication. Then replace the DPC executor by serialized `RdcuCtlDeferred`, delete its body/count and held-DPC discharge callback, and convert every kick. Never count one obligation in both owners. Drain closes admission, cancels retry under StageLock, requests a pass to end waiters, and waits outside locks for pending/running/held, timer and StageOwners to reach zero before resource release. Keep hold-release timers pumpable during this wait.
4. Remove now-unused part declarations/off definitions/list rows, reconcile provenance and pin the final core in Windows. Run the complete checks and three guest readings after this last step; no release-1 task is ticked by this draft.

For every pair map original arrived lines over PINNED xHCI98 source coordinates, never current shortened Windows coordinates. `hcd-ranges.json` pins xHCI98 3.6.0.0, repository `https://github.com/yeokm1/xhci98`, commit `044021d0178de83f8c6b0818bc3aa1ecc10cc2f5`. Stage already has 26 core/21 host partitions; DMA 11 core/11 host. Core destinations already include `xhci_staging.c`, `xhci_ctltimers.c`, `xhci_pages.c` and `xhci_xferio.c`.

Candidate host source intervals for the remaining stage lifecycle include 1542-1563, 1577-1617, 1890-1927, 1931-1933, 1966-1969, 1982-1989, 2005-2006, 2029-2037, 2067-2072, 2091-2093 and 2130-2141; the MDL tail 2165-2203 stays host. DMA's host tail includes 1112-1125, 1147-1154 and 1156; split only lines whose bodies actually move, not whole wrappers containing host accounting. These are verified map partitions, not a claim that every listed line will move. At implementation read the pinned source to set exact new boundaries and hashes. Keep unchanged host portions placed exactly once. Reconcile `src/hcd.h` and `src/hcd_ctl.c` declarations/callers too. Reconcile Windows permitted-difference/adaptation regions and core map edits for moved and newly written bodies; never invent source ranges for new typed glue. Update manifests/hashes and Windows `src/wdm/core.commit` per pair. Shared additions use the implementing branch's fragments.

## 6. How it is checked

Extend `tests/host/test_xhci_stageopen.c`, `test_xhci_stagecopy.c`, `test_xhci_ctltimers.c`, `test_xhci_wideopen.c` and `test_xhci_dmakeep.c`; add `test_xhci_stagecontract.c` for the adapter/typed boundary. Run through `scripts/test-usb.ps1` with MSVC 6.0 and Open Watcom 2, zero failures. Exercise:

- Absent/present/raw option parity, restart reapplication, bad Size/found words and configure while active; pool allocation shortfall and missing mandatory slab, zero capacity, staging off with BOT bytes still available.
- Direct mapping leaves failure budget and retry period alone; no free window also leaves budget alone; reserved window consumes one finite failure, 255 persists, failed real map does not count success; successful temporary map increments once and resets retry. Two concurrent reservations cannot spend the same last failure. Map/unmap precedes callback even on cancel/copy-out retry.
- Deferred kick coalescing and kick during pass, each hold point across stop, cancellation before/after publication, timer cancel racing fire, and drain with no interrupts. Queued, running, held, copy and publication obligations cannot vanish early or leak. A fake host rejects recursive Work and copies/mapping under locks.
- Wide withdraw stays off for every switch value; owned pool retained, unowned pool freed outside lock; typed kept delta counted once. Unproven halt keeps staging DMA, never frees it through host cleanup. BotWin stays valid until BOT join even with staging disabled.

Altered copies must fail the suites: spend a budget on direct/no-window paths, reset retry on failure, count temporary success twice, omit a kick made during a pass, drop the held obligation before continuation, cancel a timer without discharging it, free before copy/hold drain, skip deferred pumping, enable withdrawn promotion, or double-count kept buffers. Existing copy/reserve/DMA tests remain gates; a test that merely repeats the implementation is insufficient.

Per pair require both arrival comparisons at 0 differences: core `scripts/arrival/strip_compare.py` with its plans, and Windows `scripts/arrival-wdm/arrival.py check`, with the paired pin and current permitted regions. Run core rules, fragment/list and text checks, Windows `check-surface`, settings/text checks and import gate. Build the four `rdcuxhci.sys` images (x86/amd64, release/qemu), with imports unchanged. No setting name, range, default, device-key path, INF or user text changes. Compare effective settings and existing diagnostic meanings before and after.

After the last step record portable guestq QEMU readings on Windows 98 SE, 2000 and 7 x64: staging on/off, pool starvation, transient/persistent map refusal, copy-out cancellation, held stop/restart, BOT keep with staging off and unproven-halt retention. Record each as an emulator reading, its image/settings and actual observations, including any unsupported leg; never claim a planned case was run. This draft's validation is only fragment and text checks.

## 7. Risks

Controller lock precedes StageLock, never the reverse. Xbuf mapping, copies, waits and frees happen outside both. Window reservation must release its host lock before WindowPermit or MapObserved takes StageLock. Drain runs in work context without locks, while deferred pumping remains possible; the stop's final exclusion comes only after discharge. Closing the outer deferred gate before hold/timer drain strands owners.

The largest order risk is copying outside the locks while stop releases mappings or request records. A serialized deferred gate alone proves neither the held continuation nor publication has ended. Require all obligations and existing StageOwners/StageTimerSet, not just the pending bit. BotWin is shared with record 0079; host map drain precedes wide close; core release precedes host windows' free. The exact Windows order is `RdcuCtlRelease`, StageSnapshot and host notes/window/BotWin/probe cleanup, `HcdDmaAdapterClose`, then eventual destroy. Release frees scratch/common DMA blocks but retains the core object until destroy (`xhci_adapt.c` 1655-1666 and 2775 onward); the scalar snapshot remains valid in that interval. Failed starts obey the same order. Restarts must not reset a retained pointer or count while it remains reachable after an unproven halt.

## 8. Questions

1552. **Options and pool ownership** (sections 1-3). (a) Core-owned typed snapshot of raw staging/pool options, effective state, accounting and window-failure budget, host retaining adapter/MDLs and mapping behind Xbuf and DMA services; (b) retain direct host writes into core fields; (c) move the Windows mapper wholesale. **Recommended: (a)**: the existing pool machine is already portable, and the typed seam preserves absence/raw values without Windows objects. Decided under the maintainers' standing instruction, not the maintainers' own choice; [an independent review] agreeing: (a).

1553. **Lifecycle and deferred drain** (sections 2, 4-7). (a) Internalize core sequencing and obligations, host notes/resource cleanup explicit after release; replace the DPC only after hold/drain parity, with one executor per step; (b) remove all five off hooks immediately, including resource close; (c) retain an independent staging executor forever. **Recommended: (a)**: the actual close and notes contain host-only work, while running/held obligations must survive until their drain proof holds. Decided under the maintainers' standing instruction, not the maintainers' own choice; [an independent review] agreeing: (a).

1554. **A reserved window's budget and observation** (sections 1-3, 6). (a) WindowPermit after actual slot reservation, core-owned budget, and MapObserved on successful temporary mapping; (b) leave route accounting and the window-failure budget host-side; (c) decrement before every XbufMap. **Recommended: (a)**: it satisfies core ownership without changing the verified rule that only an available window mapping consumes the budget; direct addresses and no-slot refusals never spend it. A success observation alone cannot implement this rule because injected refusals precede success. Decided under the maintainers' standing instruction, not the maintainers' own choice; [an independent review] agreeing: (a).

Question 1555 is unused.
