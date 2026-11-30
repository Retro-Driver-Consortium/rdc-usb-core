# 0080: streams' grant and the configuration's slow queue and failure hooks (contract 0.32)

The grant rule moved in step 1, the typed boundary arrived in step 2,
and Windows switched to the core worker in step 3. Step 4 closes the
departing-device flush seam. The implementation amendments in sections 2
and 5 record the lane's decisions and the Windows behavior they preserve.
Questions 1544 to 1550 are decided under the maintainers' standing instruction, each by its recommended option, not the maintainers' own choice; [an independent review] agreeing with each. The words in brackets stand in for a name in the instruction as given.

**What asks for it.** rdc-usb-windows's question 1910, the maintainers' decision ("we should move"; "better now than later"): task 2.11's remainder is release 1. Each of the thirteen features of Windows record 0060, section 5.1, moves here by a record of its own (this repository's question 1195). This record takes the streams' grant and the configuration's slow queue and failure hooks. rdc-usb-dos, release 2, a monolithic driver combining the cores, reuses their logic. Moved code carries no Windows assumption: no IRQL, IRP, PnP or power request, MDL, DMA adapter, registry, system time, kernel thread or NTSTATUS. It reaches the host through the contract's services or the xHCI part alone; Windows' own work stays in rdc-usb-windows.

**Its numbers.** Record 0080; questions 1544 to 1551 reserved, 1544 to 1550 used, 1551 unused. The grant step changes no contract header. The queue's declarations in `src/include/rdcuxhc.h` take 0.32 after record 0081 at 0.31. The contract stays 0.x through release 2 (maintainers). The grant is independent. The queue follows records 0076, 0078, 0079 and 0081, and record 0082, section 1, which took over the quirk and counter readers from the abandoned record 0077.

**Its base.** Core `dev` at `a8ff0f37`, contract 0.25; Windows `dev` at `1d00e07d`. W below means rdc-usb-windows, C this repository. The principal Windows files (`rdcu_hcd_cfg.c`, `rdcu_usbdx.c`, `rdcu_hcd_csvc.c`) were compared with that Windows base and have no changes. Inventories A, B and C are planning evidence, not source coordinates or test results; their Windows head differs from this base. Facts used here were checked against the files.

**What was read.** The core maintainers' guide; `docs/design/README.md`; records 0071-0073 for form; record 0050, sections 10.1-10.2 (the buildable pair); `scripts/README.md` 39-65 (fragments); the lane plan and inventories A, B and C, especially B sections 2-3. W `docs/design/0060-rdcuxhci-onto-the-contract.md` 74-100 (section 5), and section 17's configuration mapping by search. W `src/wdm/rdcu_hcd_cfg.c` 100-465, 500-599, 1382-1457, 1543-1594 and 1600-1922; its definition list and remaining adapters by search, not their whole bodies. W `src/wdm/rdcu_usbdx.c` 366-383; `rdcu_hcd_csvc.c` 307-328; `rdcu_hcd_ctl.c` 802-813, 947-949 and 1140-1166, with start-value call sites by search. C `src/include/rdcuhost.h` 39-69, 99-100, 868-887, 1008-1027; `rdcuxhc.h` 1-100; `src/xhci/xhci_cfgctl.c` 2807-2844, 5998-6070 and grant/retry/service call sites 6052, 6371, 6473 and 6593-6597; `xhci_cfgctl.h` 59-60 and 200-218; `xhci_adapt_off.c` 553-614; `xhci_adapt.c` 2485-2537 (FailDevice and its lifetime comment). Lists (b)/(c) were searched for configuration/stream/queue reaches. The range map's source pin, source list and configuration rows were read programmatically. Pinned xHCI98 `src/hcd_cfg.c` 7296-7337, 7572-7590, relevant definition sites and host range boundaries, and `src/xhci_usbdx.c` 353-362 were read through git. The head of `tests/host/test_xhci_cfgctl.c` and the stream suite's location were checked. No build or guest was run. Reset/selection adapter bodies outside the ranges named were not audited for a further move.

## 1. What moves and what stays

C means controller policy; W Windows plumbing; M the stated cut. Windows coordinates below are not arrival-map coordinates. Abbreviated cfg means W `src/wdm/rdcu_hcd_cfg.c`.

| Function and file:line | Cut |
|---|---|
| cfg:1919-1922 `HcdStreamsGrantOk`; W `src/wdm/rdcu_usbdx.c:370-379` `XhciUsbdxGrantCheck` | C: the rule moves beside `xhci_stream.c`, called directly inside C `xhci_cfgctl.c:6052` before building allocations. Reject zero planned, overgrant and a short exact grant. Delete wrapper and off stub. |
| cfg:1382 `hcdCfgStreamsOpenHost`, :1411 `hcdCfgStreamsCloseHandle` | M: host keeps PDO ownership and request validation; reports the pipe identity, count and neutral exact flag. The core resolves the live handle after releases. Controller validation and transaction are already in core open/close. |
| cfg:1446 `hcdCfgStaticStreams`, :1543 `hcdCfgStreamsRequest`, :1587 `hcdCfgStreamsEnd` | W: Windows 8 static streams choose exact; private requests choose partial. URB layouts, declarations, outputs, status mapping and completion stay. Common dispatch joins the neutral core queue. |
| cfg:128-212 `HcdCfgQueue` | M: unreadable/gone/shutdown admission and BotLatch reset move; IRP stamps, references, pending publication, parked unreadable requests and delayed refusal stay. Admission and publication remain one controller-lock transaction. |
| cfg:220-241 `HcdCfgDeviceQueuedLocked` | M: replace IRP traversal with core pending-operation facts. The host retains custody and its request counts. Only withdrawn completions use a temporary host list. |
| cfg:288 `hcdCfgDeferredHas`, :304 `hcdCfgDeferCancel`, :330 `hcdCfgDefer`, :362 `hcdCfgDeferredTake` | M: link-deferral policy, order and accounting move; IRP links, Closing and cancel-routine arbitration stay. A flush cannot steal an IRP owned by its cancel routine. |
| cfg:400 `HcdCfgFlushPdoDeferred`, :437 `HcdCfgUndefer` | M: host identifies its binding and claims wrappers; core cancels that binding's deferred operations or restores deferred work to the ready head in original order. Closing precedes detachment. |
| cfg:507 `hcdCfgTakeDevice`, :537-554 `HcdCfgFlushDevice`, :569-599 `HcdCfgShutFlush` | M: core selects device/all operations and outcomes, deferred first then ready; host claims wrappers, parks or completes outside locks. Shutdown still requires other work excluded and admission closed. |
| cfg:89 `hcdCfgUrbOf`, :106 `hcdCfgHeldHandle`, :245 `hcdCfgComplete`, :467 `hcdCfgHoldUnreadable` | W: decoding, Windows status writeback, reference release, abort horizon and parked lifetime. Core returns neutral containment disposition, never a URB or dispatch stamp. |
| cfg:1611-1652 `hcdCfgRetryContended` | M: move contention judgement; normalized queued kind/device/endpoint replace IRP decoding. Host decoder remains until the authoritative queue switches. |
| cfg:1666-1909 `HcdCfgSlowRun` | M: failure/scratch guards, release claiming, suspend deferral, releaseOne/Again/Settled order, normalized dispatch, BOT SlowEnd, recovery put-back and final settlement move. Composite references, mask/source capture, Windows judgement/writeback, pipe request latch and completion stay host. |
| W `src/wdm/rdcu_hcd_csvc.c:316-328` `HcdCfgReleaseEnter/Leave` | W services retained in list (a): close/open the host request gate protecting submit/cancel from freed pipes. Core uses them around queue transactions too. |
| C `src/xhci/xhci_adapt.c:2494` `HcdCfgFailDevice` | Already C; retains ownership of the transfer failure of an unproven halt. Normal departure flushes the core's slow queue before pipe drain and reference waiting. On an unproven Windows stop without staging, the host still flushes the core queue once after the controller stop returns and logs the completed count. |

Selection decoder/free/write helpers (cfg:612-734), `hcdCfgDevUsbd` (:940), `hcdCfgOpenAt` (:957), select adapters (:1003, :1120, :1140, :1162, :1319) and `HcdCfgSelectSource` (:1291) keep Windows marshaling and composite-reference lifetime. Their invocation becomes preparation/result handling around a normalized transaction. Kernel-free `rdcu_hcd_cfgpure.c` still describes a Windows ABI. `HcdCfgPipeOffset`, `HcdCfgResetBegin/Restore/End` (:782, :810, :849, :899) remain the host's reset upcalls. Their optional descriptor-arithmetic refinement is outside this move and does not hold up the queue.

## 2. The contract and the xHCI part

### 2.1 Grant first (question 1544)

Private helper in `src/xhci/xhci_stream.h`, implemented beside its planning rule:

```
RDCU_U32 XhciStreamGrantOk(RDCU_U32 requested, RDCU_U32 planned,
                          RDCU_U32 exact);
```

Any context, no lock, state or service. Any nonzero exact requires equality; planned must be nonzero and at most requested. Call inside the existing work-context open before allocation, pause, control transfer or hardware mutation. Step 1 deletes only HcdStreamsGrantOk from list (a), its off definition and declaration. No list (b)/(c) row goes: the host still opens/closes and observes streams. No contract minor for this step.

### 2.2 Neutral operations (questions 1545 and 1548)

Add neutral types and these entries to `rdcuxhc.h` at the next minor:

```
RDCU_STATUS RdcuXhciCfgSubmitLocked(RDCU_CTL *ctl, RDCU_XHCI_CFG_LINK *link);
void RdcuXhciCfgCancelLocked(RDCU_CTL *ctl, RDCU_XHCI_CFG_LINK *link);
void RdcuXhciCfgClaimableLocked(RDCU_CTL *ctl, RDCU_XHCI_CFG_LINK *link);
RDCU_BOOL RdcuXhciCfgWithdraw(RDCU_DEV *dev, RDCU_XHCI_CFG_LINK *link);
RDCU_XHCI_CFG_LINK *RdcuXhciCfgClaimBindingLocked(RDCU_DEV *dev, void *binding);
void RdcuXhciCfgLinkReadyLocked(RDCU_DEV *dev);
RDCU_U32 RdcuXhciCfgPendingLocked(RDCU_DEV *dev);
void RdcuXhciCfgFlush(RDCU_DEV *dev, RDCU_U32 reason);
RDCU_U32 RdcuXhciCfgFlushAll(RDCU_CTL *ctl, RDCU_U32 reason);
void RdcuSvcXhciCfgDone(RDCU_HOST *host, void *cookie,
                       const RDCU_XHCI_CFG_RESULT *result);
void RdcuSvcXhciCfgDescribe(RDCU_HOST *host, RDCU_XHCI_CFG_LINK *link,
                           RDCU_XHCI_CFG_OP *op);
```

The queue link is two pointer-sized words; Windows supplies the IRP's
existing list entry, so admission adds no allocation. The host describes
a live token under the controller lock with a neutral OP containing: device handle and optional pipe identity, kind, binding token, cookie, explicitly sized request descriptor data, interface/alternate list and capacities, function scope and mask, requested streams and exact flag. Kinds are select configuration/interface, abort, reset host/device/both, reset port and open/close streams; no OS request code. Reset-port is explicit, not a missing-URB convention. RESULT carries contract status, exact transaction reason/outcome, valid
partial selection answers, stream count, negotiated `StreamFlags` and
handles. Selection uses zero-based handles paired with the opened DCIs
and descriptor offsets. If an endpoint open fails partway through a
whole-device select, the core closes the earlier opens and clears the
answer count. Windows keeps the reset-offset bookkeeping for those
opens, as it did when it wrote the offsets at open time. Stream handles
start at index 1. Windows
translates the result and clears index 0 and unused slots of a successful
private stream-open reply.

Host validates client ownership and pins or copies request descriptor and mask inputs before submit. Windows request buffers stay in the host. It retains the device, binding, queue link and input storage until Done
or a successful withdrawal transfers completion to the host. Windows'
selection and streams marshaling uses the controller's existing work
sequence and one controller-owned work record. A queued pipe operation carries a device handle and an endpoint address or existing contract pipe handle as identity. The operation keeps no pipe reference through the owed releases. With the device gate closed after those releases, dispatch resolves the identity against the device's live pipes and checks the host's ownership. A target freed by the releases receives the same invalid-pipe answer as today. A stored handle is used for comparison until the lookup proves it is live.
The queued reset and abort lookup accepts data endpoints and live stream
pipes. A default-pipe identity gives the existing invalid-pipe answer.

A function select takes the current composite descriptor at dispatch. Inside the device gate after the owed releases, PREPARE finds and references the current composite record under the same host exclusion used today. While holding that reference, it copies the bytes to a core-owned buffer and returns status. The core uses that copy to program the interval. The buffer is reserved in the controller record, bounded by the descriptor's 16-bit wTotalLength, so the copy adds no dispatch-time allocation failure.

Windows' whole-device select keeps the pre-walk and its partial writeback before RdcuDevSelectConfig (Windows record 0060, question 1622). A short entry leaves the active configuration intact. A host using the direct selection carrier without a pre-walk still reaches hcdCfgSelectOnce, whose own short-entry refusal follows deconfiguration. Function selection keeps its existing carrier and function-scope validation. The core executes the neutral selection, reset and streams transactions. Windows layouts, lengths and writeback cookies stay host. Reset-port invokes the contract reset upcalls as before.

All Locked entries: deferred/work context, or host request context expressly extended for these entries by this minor; this controller's lock already held. Nonblocking, no lock acquisition or completion, only an allowed work wake. This explicitly extends today's request-context whitelist for these entries alone. Submit refusal takes no ownership and has no Done. On success the core owns OP until one Done or a successful withdrawal. Unreadable/gone/shutdown admission yields neutral host hold/refuse disposition; BotLatch reset, core admission and host wrapper publication are atomic under the same lock. No successfully published wrapper may lack an admitted token and retained references.

Pending facts: ready and deferred tokens by device and binding, a per-device count, kind, normalized endpoint identity (resolve a stream to its endpoint), sequence order, cancellation/closing marks and queued/claimed/deferred/returning/done ownership. Deferred tokens are grouped by slot to preserve shutdown order. BOT checks the ready and deferred queues before asking the host about its remaining transfers. BOT pending includes ready and deferred as today's DeviceQueuedLocked does; executing work is serialized with BOT. Retry contention preserves today's ready-queue scope: cancel/paused/closed/AbortAll first, then same-device reset port or abort/reset/sync-reset of that endpoint. Do not start counting deferred operations or clear-stall as additional retry contention.

CancelLocked marks an operation the core owns without transferring its storage. The host still arbitrates deferred IRPs using the clear-cancel-routine handshake and releases the cancel lock before taking the controller lock. ClaimableLocked records that the host arbiter won the wrapper. It neither reorders work nor authorizes a second execution. A busy flush claim leaves the entry for the winning cancel routine. LinkReadyLocked asks the host to claim that device's entries and restores
the ones it owns to the ready head in order.

For binding close while unpowered, the host publishes Closing before asking the core to find and arbitrate
that binding's deferred wrappers under the controller lock. For a cancel routine that wins during flush, the cancel routine claims its wrapper. In either case the host calls Withdraw with the controller lock already held. Withdraw is nonblocking in request, deferred or work context. It removes the queued entry and returns true if the host owns completion. The host completes and releases the request's device reference after dropping the lock, in the original caller's context. The core never delivers Done for a withdrawn entry, and a racing dispatch sees it gone.

Flush/FlushAll: serialized work, no contract lock on entry; lock only for detach/mark, then outcomes outside it. FlushAll requires work excluded and admission closed. It returns the count
it completed for the shutdown and unproven-stop log. Reasons distinguish removal, unreadable containment and shutdown; unreadable asks the host to hold rather than complete as departed. Done: work context, no contract lock, device gate already open, for operations dispatched by the core, including its flush outcomes. The result is valid only during the callback. The host's arbiter maps/writes/completes at most once and drops references once. A host without submissions receives no unsolicited Done; its off implementation is a no-op. DOS supplies a normal result sink and pumps work.

### 2.3 Worker, gate and lists (questions 1545-1547)

`XhciCfgService` keeps releases first, then the internal slow pass. Check ControllerFailed/ScratchTainted/ScratchHeld before dequeue. Claim FuncRelease in the same lock hold as dequeue. Return debt before link deferral; retain the inactive-link abort exception. Close the device gate before any transaction using existing list-(a) services:

```
VOID HcdCfgReleaseEnter(struct _HCD_CONTROLLER *host,
                        struct _HCD_USB_DEVICE *dev);
VOID HcdCfgReleaseLeave(struct _HCD_CONTROLLER *host,
                        struct _HCD_USB_DEVICE *dev);
```

Both run in serialized work context without a contract lock. Enter may wait for admitted host submit/cancel callers to return; Leave opens admission and services held/owed request work. They stay because W csvc:316-328 wraps HcdIoGateClose/Open, protecting freed pipes. Serial-ID exclusion is not this gate. A serialized DOS host may implement them trivially; a concurrent host must provide exclusion. No configuration completion occurs between Enter and Leave.

Inside the gate run claimed releases; split owed/held by the captured function mask; re-record unrelated debt. On new failure restore held debt, reopen the gate, return the same operation to the ready head and stop the pass. Successful interface settlement removes its bit before final debt return; failed/partial selection keeps the rest. Dispatch core transactions, then record 0079's neutral BOT SlowEnd event. Host pipe-latch preparation for abort must precede core cancel, outside the controller lock; it is a host transaction-preparation hook, not core URB decoding. Leave precedes Done on every branch.

The host preparation hook, declared in the part, is:

```
RDCU_STATUS RdcuSvcXhciCfgPrepare(RDCU_HOST *host, RDCU_XHCI_CFG_OP *op,
                                 RDCU_U32 phase, RDCU_XHCI_CFG_PREP *prep,
                                 const RDCU_XHCI_CFG_RESULT *result);
```

The phases never complete a request or execute a controller transaction.
DEFER runs in work. CLAIM can also run during binding close. Both run
with the controller lock already held and never wait. This preserves Windows' existing lock order in hcdCfgDefer and hcdCfgDeferredTake: the old worker installs or clears the cancel routine under the controller lock, and the cancel routine drops its own lock before taking the controller lock to detach. Keeping this exclusion across publication avoids a cancel racing an unprotected wrapper. DEFER installs the deferred-wrapper handshake. A pre-publication cancellation won by DEFER increments the same deferral
counter as Windows did and returns cancelled. A closing binding refuses
deferral before the count and also completes cancelled. CLAIM returns RDCU_E_BUSY if the cancel routine owns the wrapper and leaves it queued for withdrawal. A busy ownership claim produces no Done.

PREPARE and FINISH run inside device exclusion with no contract lock held. PREPARE handles the dispatch-time composite copy, pipe ownership validation, request latching and the Windows pre-walk. FINISH writes answers, opens no pipes and handles no completion. SETTLE
then drops Windows' stream declarations after BOT sees the selection,
while the gate still excludes other requests. A PREPARE refusal follows the same gate and completion sequence. Done runs after the gate opens. A host with no wrappers can supply neutral selection inputs directly. The off preparation service returns success.

List (a): the new Describe, Prepare and Done services gain off definitions with the behavior stated above; Windows supplies their real adapters. Step 1 removes GrantOk only. At queue switch remove SlowRun and RetryContended plus off definitions. Step 4 removes the departing-device FlushDevice shell and off definition. FailDevice continues to settle transfers for a kept device. ReleaseEnter/Leave and SelectSource serve the device gate and generic interface-select path.

List (b) records the Windows host's observed reach. RdcuXhciCfgFlush
leaves it once the core's device drain uses the private queue entry.
RdcuXhciCfgCancelLocked, RdcuXhciCfgClaimableLocked and
RdcuXhciCfgPendingLocked also have no Windows caller. All four entries
remain declared for hosts using the neutral queue. Windows' all-device
flush returns the completed count for shutdown and the unproven-stop log.

List (b): remove hcdCfgReleaseOne/Again/Settled (479-481) after the last host worker call. Remove hcdCfgStreamsOpen/Close (485-486) only after all direct host calls use normalized queue operations. No separate synchronous RdcuXhciStreamsOpen/Close is needed in release 1: private calls remain through the grant step, then become internal queue dispatch. Keep HcdCfgPipe, endpoint/held-endpoint helpers, reset halves, selection and stream-planning rows wherever host adapters or other features still use them. FaultMarked/Rewind, ResumeReplay and QemuStreamResync have other consumers. New public entries above are declared in the part; the private worker is not an additional host entry.

List (c): retire this worker's uses of HCD_USB_DEVICE Controller.SlotHost.SlowDeferred (108), FuncRelease (118), BotLatch (93), XHCI_CORE Counters.SuspSlowDeferred (336), ScratchHeld (726) and failure/admission fields. Delete a row only after a whole-tree surface inventory proves no other host reader/writer remains. Shared rows, including ShutLatched, stay while other consumers remain; replace remaining adapter observations with typed results/snapshots as those consumers convert. Do not remove all Streams/Closed/Gone or counters because the worker moved.

Record 0079's request-idle service initially includes a host slow-queue fact. Once this queue moves, that half is the core's PendingLocked under the same lock as the BOT latch. The host service then reports host request activity only, without an obsolete slow-list traversal or double counting.

## 3. Settings

Grant has no setting; exact/partial is request policy. No setting name, range, default, reader path or INF changes.

RdcUsbXhciStreamsOff stays the quirk reader's effective XHCI_QK_STREAMS_OFF, consumed by XhciQuirkStreamsHcc1 inside C cfgctl:6019-6021; record 0082, section 1 owns reader normalization. RdcUsbXhciStreamDequeueRepair stays W ctl:806-811's start path to StreamDeqRepair; hcdStreamDeqApplies (:1140) derives untrusted dequeue from the quirk and preserves resync initialization. RdcUsbQemuBigRefuse stays W ctl:947-949's QEMU reader to the existing numeric flag; record 0085 owns later injection normalization. The queue consumes effective core facts, never registry names. Until those moves replace direct start writes, the existing part start-value path remains authoritative; no new RDCU_START setting identifier is implied.

The queue adds no setting. Tolerance, recovery, staging, BOT and suspend decisions retain their readers/order; host output byte limits retain the existing command-byte observation. Core does not read a registry value to format a Windows URB.

## 4. DOS

| Piece | Verdict | Why |
|---|---|---|
| Grant | AS IS | Argument-only rule; caller chooses exact/partial. |
| Admission, pending facts and retry contention | AS IS | Neutral tokens and controller lock. |
| Worker, release order and failure put-back | AS IS with the work pump | Existing DMA, waits and locks; no kernel thread. |
| Link deferral and device/all flush | AS IS with the work pump | Neutral tokens and actively pumped drain. |
| Device request exclusion | NEEDS HOST SERVICE HcdCfgReleaseEnter/Leave | Existing part services; trivial for serialized request entry, real exclusion for concurrent entry. |
| Host preparation | NEEDS HOST SERVICE RdcuSvcXhciCfgPrepare | Request bookkeeping; trivial where there are no host wrappers. |
| Result delivery | NEEDS HOST SERVICE RdcuSvcXhciCfgDone | Neutral result sink and lifetime. |
| IRP/PDO cancel arbitration and marshaling | WINDOWS-ONLY | Object lifetime, layouts, writeback/status and completion. |
| Retained composite/reset adapters | WINDOWS-ONLY | Client bindings and handle restoration; transactions already core. |

No interrupt is intrinsic. DOS must pump deferred work during waits and resume parked work without recursively entering work. Sleeping without progress cannot drain operations. No rdcu_hcd_ustor.c logic moves here.

## 5. The steps, each buildable

Every step is a record 0050 pair-2 style companion pair: core unit/header and build list, moved Windows body deleted and callers converted, provenance reconciled, Windows core.commit pin updated. Shared-list additions use fragments; existing entries follow the shared-file change rule. Readings for implemented steps are in the testing records.

1. Grant alone: add rule in xhci_stream.c/.h and tests/build coverage; call directly in cfgctl; remove wrapper, declaration and off stub. Remove host pure helper only after checking remaining callers, forwarding any retained caller to the core rule. Preserve host exact/partial adapters. No queue or minor dependency; refusal before allocation.
2. Typed boundary, old worker authoritative: after records 0076, 0078, 0079 and 0081 and record 0082, section 1, add neutral types and queue unit xhci_cfgqueue.c/.h with build lists, part entries and services at 0.32, and host preparation and result adapters. Implement the dispatch-time composite descriptor copy, pipe lookup after owed releases and the two selection refusal paths in section 2.2, with the locked cancel arbitration in section 2.3. The old worker alone executes production operations. Test the new executor separately, including a composite record replaced before dispatch, a pipe freed by an owed release, and host withdrawal on unpowered binding close and on a cancel win during flush. Extend request-context permission expressly and rebuild both sides together. Keep every old seam still called.
3. One scheduling switch: convert submit/defer/undefer/cancel/binding close/device-all flush to tokens, wire XhciCfgService to core worker, delete old host scheduling/policy body in the same pair. Windows reuses the IRP's existing queue storage for the two-word link.
Binding close uses a local completion list after withdrawal. The host
describes the existing request buffers and raw pipe addresses under the
controller lock. Private stream opens return their negotiated flags,
and alternate selects reread the active descriptor on success before
opening their endpoints. A partial open closes the endpoints this request
opened in their original open order. The suspend wake update and raw select
status finalization precede the BOT event and the declaration cleanup. Switch pending facts, BotLatch reset, retry contention, 0079's idle half, release ordering, normalized dispatch and BOT events together. A forwarding shell may not run a second worker. Keep gate services and completion adapters. No half-converted production mode.
4. Close obsolete seams: the core's departing-device drain sends a
normal removal or unreadable disposition to the core queue before pipe
drain and reference waiting. Delete the forwarding Windows function,
its off definition and the unused list rows after the surface inventory.
Keep the existing Windows shutdown and unproven-stop timing, counts
and status. The Windows worker clears its work record at each PREPARE,
including the short function-select carrier, and writes the private
stream grant, negotiated flags and cleared unused handle slots on
success. Finish failure, stop and cancel coverage. Guest readings run
with the final split regression set.

Arrival coordinates: hcd-ranges.json pins xHCI98 commit 044021d0178de83f8c6b0818bc3aa1ecc10cc2f5. Current Windows lines above never become source lines in that map. Its src/hcd_cfg.c HOST spans include 139-604 (queue/deferral/flush), 7005-7174 (stream adapters), 7282-7337 (contention), 7576-7590 and 7592-7759 (old service's host portions). Repartition actual moved subranges only, every source line placed once. Pinned retry body is 7296-7337; old HcdCfgService starts at 7574 and is not called SlowRun there. Grant helper is pinned src/xhci_usbdx.c:353-362, not Windows 370-379. Add that source to the checked range plan with other lines classified host, integrate Windows exclusions and carry the prototype range; do not import the whole ABI. The wrapper and later gate wiring are adaptations, not invented pinned bodies.

Preserve notices, hash pinned ranges/edits, mark new queue infrastructure written here, reconcile Windows scripts/arrival-wdm/permitted-differences.json, core scripts/arrival/permitted-adapt.json and range edits without overlap/stale regions. Adjust src/hcd.h, src/hcd_ctl.c and src/hcd_svc.c ranges only for real affected pinned lines. Both comparisons must give 0 differences. Shared range exclusions account for moved host lines; broad permitted regions may not conceal them. Each Windows companion pins the exact core commit.

## 6. How it is checked (question 1550)

The suites are tests/host/test_xhci_streamgrant.c, test_xhci_cfgqueue.c and test_xhci_cfgqueue_host.c, alongside test_xhci_cfgctl.c and tests/xhci98/test_stream.c. See the [step 1](../testing/0080-streamgrant-step1.md), [step 2](../testing/0080-configuration-queue-step2.md), [step 3](../testing/0080-configuration-queue-step3.md), and [step 4](../testing/0080-configuration-queue-step4.md) testing records for their readings. Run core host suites with MSVC 6 and Open Watcom 2, 0 failures, Windows pure/adaptor suites, part/off links and contract compile checks. The first partial link omits the contract adapter and allows seven adapter definitions used by the configuration queue. This allowance is applied by name across the partial image. The third link includes the adapter, resolves those names and checks the completed xHCI core against the host contract.

| Suite | Required cases; altered copies it must catch |
|---|---|
| streamgrant | Zero/overgrant/equal/partial/exact-short/boundaries/nonzero exact; accept zero/overgrant/exact-short, require partial equality, or allocate before refusal. |
| cfgqueue | FIFO, deferred-first flush and restored order, binding cancellation, stream endpoint contention, reset-port scope; reverse deferred order, match stream rather than endpoint, count deferred retry contention, lose pending decrement, allow two workers. |
| cfgqueue | Release before select, held mask after partial selection, head put-back after failure, scratch/failure guards, inactive-link abort, shutdown admission; reapply settled release after select, lose held debt, continue with held scratch, omit post-release failure check. |
| cfgqueue_host | Cancel before publication, during deferral, after claim and during flush, binding close, cancel-owned wrapper retained until withdrawal, host completion on unpowered close and a cancel win during flush, and one result/reference release; steal cancel ownership, dispatch a withdrawn entry or double complete. |
| cfgqueue_host | Competing submit/cancel excluded while releases free pipes; gate open before every result/put-back; omit Leave on error, complete behind gate or call Done under lock. |
| cfgqueue_host | Open three endpoint offsets in descriptor order after selection and return each handle/DCI/offset at the same index. Close the first open after a second-open refusal, return no live answers and retain only the first DCI/offset pair. After a refused alternate select, reopen the old DCIs in mask order and report each restored bit. Catch open before select, skipped rollback, shifted offset or answer index, wrong DCI, missing restore and a missing restored bit. Catch a binding claim that takes the first deferred entry even when a later entry owns the requested binding. |
| cfgctl/stream | Exact/partial open, rollback/debt, endpoint versus stream abort, retained DMA, reset handle identity; bypass grant or free a controller-reachable stream ring. |

Use a no-thread fake host with pumped deferred work and parked work stack: wake during pass retained, no recursive work during waits, drain with no operation/reference left except documented retained DMA. Gate tests schedule a competing request, not just count calls.

Every pair: both arrival comparisons 0 differences, check-surface and three-list reconciliation, core rules/header checks, settings/text checks and python scripts/gather-fragments.py check. Build the four rdcuxhci.sys images (x86/amd64, release/qemu), imports unchanged from preceding matching images. Check reader paths/names/ranges/defaults, INF and user text unchanged. Record actual commands, totals, altered-copy results and limits in testing records; none is a result of this proposal.

The [endpoint readings](../testing/0080-configuration-queue-endpoints.md)
record these tests and their altered copies.

The Windows host suites exercise the pure configuration walk and reply
functions and the private-stream reply writer. The Windows driver builds
cover the IRP/PDO adapters in rdcu_hcd_cfg.c. The host suites do not run
Describe, Prepare or Done with an IRP/PDO, including their cancel
handshake, gate ordering, select/stream writeback and slot offset updates.
The core model checks the result fields those adapters consume.

After the last step, portable guestq QEMU readings on Windows 98 SE, 2000 and 7 x64: enumeration/configuration, alternate select, bulk traffic, pipe reset/abort, queued port reset, unplug while queued, failure/recovery and stop/shutdown. Exercise partial private streams, exact refusal, close and endpoint abort with an emulated streams device or explicit test request where available. These guests do not prove the Windows 8 static URB interface; test its layout/writeback on host and record additional guest evidence separately. Missing emulator capability is a coverage limit, never a successful streams reading. Call all such readings emulator readings.

## 7. Risks

Admission/publication crosses the controller lock: a token without retained wrapper references races removal; a wrapper without a token races BOT idle. Cancel ownership crosses a different host lock: release it first, never wait/complete under controller lock. Resolve queued pipe identities after owed releases. Keep request descriptor and mask inputs valid throughout the transaction, and keep the dispatch-time composite descriptor copy through its last use.

Ordering is observable: reversed deferred insertion changes configuration; late release closes pipes a successful select just opened. Failure after release must restore debt and put the same operation ahead of later work. Unreadable parked lifetime is not device departure. Request gates remain necessary after queue ownership moves; serial hold cannot replace them. Stop closes admission and excludes work before FlushAll. Adapter retained DMA ownership stays unchanged. Shared list rows cannot disappear before their other consumers. The coherent queue switch follows staging/BOT rather than shipping competing schedulers.

## 8. Questions

1544. **The grant rule** (sections 1 and 2.1). (a) Move the pure rule into core open as the independent first step, delete callback/off stub, keep neutral exact/partial flag and Windows writeback; (b) keep asking Windows to judge the plan; (c) accept short exact grants. **Recommended: (a)**: verified argument-only rule, already checked before allocation. Decided under the maintainers' standing instruction, by the recommended option, not the maintainers' own choice; [an independent review] agreeing: (a).

1545. **One slow queue** (sections 2 and 5). (a) Core policy/order with normalized operations, pending facts and cancel tokens, one authoritative worker at each step; (b) move an IRP-shaped queue; (c) keep two production schedulers. **Recommended: (a)**: DOS reuses policy with one owner per operation. Decided under the maintainers' standing instruction, by the recommended option, not the maintainers' own choice; [an independent review] agreeing: (a).

1546. **Failure and exclusion** (sections 1 and 2.3). (a) Internalize contention/neutral flush, retain ReleaseEnter/Leave in (a) while Windows submit/cancel needs their gate, preserve already-core FailDevice; (b) delete gates at queue move; (c) duplicate transfer failure ownership. **Recommended: (a)**: verified hooks close/open HcdIoGate to protect pipes, a guarantee queue ownership does not supply. Decided under the maintainers' standing instruction, by the recommended option, not the maintainers' own choice; [an independent review] agreeing: (a).

1547. **Separate streams entries** (section 2.3). (a) No separate RdcuXhciStreamsOpen/Close in release 1; private calls stay for grant, later internal queue dispatch; (b) add synchronous entries beside queue operations; (c) expose Windows static URB layouts. **Recommended: (a)**: queue supplies the neutral boundary without another lifetime path. Decided under the maintainers' standing instruction, by the recommended option, not the maintainers' own choice; [an independent review] agreeing: (a).

1548. **Pending and completion ownership** (section 2.2). (a) Publish normalized facts with admission under lock, retain host cancel arbitration and withdrawal, complete core-dispatched work after the gate opens; (b) keep BOT/retry traversing a second host scheduler; (c) let flush steal cancel-owned wrappers. **Recommended: (a)**: one admitted-operation truth with Windows cancel guarantees preserved. Decided under the maintainers' standing instruction, by the recommended option, not the maintainers' own choice; [an independent review] agreeing: (a).

1549. **Scope and settings** (sections 1 and 3). (a) Keep Windows reset/selection/stream marshaling and existing setting paths/ranges/defaults/INFs; move stated controller policy and typed dispatch; (b) move all kernel-free Windows ABI; (c) change stream defaults here. **Recommended: (a)**: purity alone does not make a Windows layout useful to DOS. Decided under the maintainers' standing instruction, by the recommended option, not the maintainers' own choice; [an independent review] agreeing: (a).

1550. **Proof of the cut** (sections 5 and 6). (a) Companion pairs, pinned ranges, both comparisons at 0 differences, host suites/altered copies, four images/import parity and final QEMU readings on 98 SE, 2000 and 7 x64; (b) compile Windows only; (c) rely on existing transaction suites. **Recommended: (a)**: new risks are order/lifetime/ownership across the boundary. Decided under the maintainers' standing instruction, by the recommended option, not the maintainers' own choice; [an independent review] agreeing: (a).

Question 1551 is unused.
