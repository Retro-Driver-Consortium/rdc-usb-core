# 0082: the remaining readers, resume walk, watchdog, injections and shared helpers (contract 0.MM)

Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). Written before its code; nothing is built and nothing was run for it. Its questions 1520-1527 and 1556-1559 are decided under the maintainers' standing instruction, each by its recommended option, not the maintainers' own choice; [an independent review] agreeing with each. The words in brackets stand in for a name in the instruction as given.

**What asks for it.** rdc-usb-windows's question 1910, the maintainers' decision ("we should move"; "better now than later"): task 2.11's remainder is release 1, each of the thirteen features in Windows record 0060 section 5.1 moving here under core question 1195. The maintainers now ask for ONE combined, SHORT record for these remaining five features, replacing the separate drafts 0077, 0082, 0084, 0085 and 0086. The point is reuse by rdc-usb-dos, release 2's monolithic driver combining the cores. Moved logic has no Windows assumption: no IRQL, IRP, PnP or power request, MDL, DMA adapter, registry, system time, kernel thread or NTSTATUS. Host interactions use the contract's services or the xHCI part alone; Windows-only work stays in Windows. The EHCI helper audit is additional to the thirteen.

**Numbers and base.** Record 0082; questions 1520-1527 and 1556-1559 all used, none unused; no questions from the abandoned allocations 1568-1579. Core worktree HEAD `f5da8fdae7f6a9280bc931a5147a68f81145f694`, descended from core dev `a8ff0f37`, built contract 0.25; Windows dev reference `1d00e07d`; working source verified at `775c474f04a9c1b2ce9b351086f56111c5ebf1a4`. One minor for this entire record: **0.MM means the next minor at merge**, after the already merged contract changes; all following pairs use that same minor. Feature E takes contract minor 0.29, after record 0079 at 0.28. The contract stays 0.x through release 2 (maintainers). This draft changes no code or header.

**What was read.** The maintainers' guide, design index, records 0071-0073, scripts' fragment rules, the lane plan and inventories A-D; the five abandoned drafts and their corrections. W below means rdc-usb-windows; C means this repository; paths are repository-relative. Windows coordinates were checked in the lane's Windows tree; current core coordinates below supersede earlier draft coordinates. They are working-file coordinates, never proposed upstream range boundaries.

| Evidence read | Verified coordinates |
|---|---|
| W `docs/design/0060-rdcuxhci-onto-the-contract.md` | 74-96: section 5, part and settings |
| W `src/wdm/rdcu_hcd_quirk.c`, `rdcu_hcd_log.c` | quirk 60-141, 155-255, 269-444; log 52-62, 71-418, 436-495, 527-609: readers, publication, drain, reset, readiness and tickets |
| W `src/wdm/rdcu_hcd_ctl.c`, `rdcu_hcd_power.c`, `rdcu_hcd_door.c` | ctl 1140-1148, 2812-2882, 3043-3082, 3929-3954, 4335-4347, 4366 onward, 4585-4634, 5198-5381, 5409, 5602; power 434, 591-607, 1174-1208; door 1898-1920, 2216 onward, 2296-2310, 2541, 3549-3552, 3612-3745 |
| W client and watchdog | `src/wdm/rdcu_hcd_enum.c` 86-117; `rdcu_hcd_pdo.c` 635-659; `rdcu_msg4.c` 18-562 and `.h` 121-163, 169-328; `rdcu_m4gate.c` 15-34; `rdcu_hcd_msg4.c` 190-229, 281-460, 467-909; `rdcu_hcd_msgnt.c` 268, 885 |
| W injections | `src/wdm/rdcu_hcd_inj.c` 163-3354 and 3363-4114, especially 880-950, 1061-1172, 1450-1509, 3286-3306, 3655-3705; `rdcu_hcd.h` 1429-1590; ctl 1064-1088 and 4594-4626 |
| W shared helpers | `src/wdm/ehci/rdcu_ehci_pure.c` 62-86, 1217-1281, 1962-2074; `rdcu_ehci_os.c` 265, 480-501, 570, 1070; `rdcu_ehci_pure.h` 69-84, 964-987; `rdcu_ehci_tree.c:ReadText` 112 (three-argument LangPick call 124); `src/wdm/rdcu_wsvc_pure.c` 50-80, 96-154; `tests/host/test_ehci.c` 87-125, 1967-1984, 3655-3771 |
| C contract and seams | `src/include/rdcuhost.h` 39-99, 519-546, 675, 867-918, 980-1102; `rdcuxhc.h` 23-60, 123-151; `src/xhci/xhci_adapt_off.c` 86-176, 216-280, 537-551, 616-621, 649-703; lists `scripts/rules/xhci-part-entries.txt` 73-77, 179-243 and `xhci-part-state.txt` 185-391, 495-509, 639-640, 719-722 |
| C lifecycle and consumers | `src/xhci/xhci_ctl.c` 650, 682-745, 1017-1044; `xhci_adapt.c` 1413-1454, 2851-2859 and power entries following; `xhci_core.h` 643-652, 677-681; `xhci_enumctl.c` 6273-6309, 6326-6450, 6592 onward, 6736-6855; `xhci_enum.c` 674-707; `xhci_logx.c` 82-100; `xhci_pci.c` 120-207; `xhci_evt.c` 340-515 |
| C provenance/build form | `scripts/arrival/hcd-ranges.json` source identity and sources; scripts README's pair-2/range rules; `scripts/objcompare.py` 1-45; `scripts/check-text.ps1`; existing index/question fragments |

## 1. Quirk and counter readers; the door (1520-1524)

C = portable body; W = retained host body; M = the explicit split. Proposed signatures are normative, not existing functions. Below, `core` is a live `PXHCI_CORE`; host pointers are opaque. Work means serialized controller work/lifecycle context, not an arbitrary host thread. Windows work is PASSIVE_LEVEL; deferred is at most DISPATCH_LEVEL, locked calls run at DISPATCH_LEVEL. No pointer is retained unless a lifetime is explicitly stated.

| What moves | From (W file:function, lines) | To (C core unit) | What stays (Windows) |
|---|---|---|---|
| M: normalization/match, revision, notes, publish and stream consumer | `src/wdm/rdcu_hcd_quirk.c:HcdQuirkStart` 269-304; `rdcu_hcd_ctl.c:hcdStreamDeqApplies` 1140-1148 | `src/xhci/xhci_quirkctl.c` | `hcdQuirkRead` 60-72; tolerance/firmware in `HcdCtlStartValues`; QEMU stream hook after matching |
| M: pre-delivery avoid decision and final nine-word preservation | `rdcu_hcd_quirk.c:HcdQuirkMsiAvoid` 204-255, `Keep` 155-169, `PutBack` 173-187 | `xhci_quirkctl.c`, adapter reset boundary | identity/cache/filter plumbing (`ReadIdentity`, `AddDevice`, `FilterAvoid` 79-141), raw read, connection |
| M: per-attempt reset and mirror | `rdcu_hcd_log.c:HcdCountersStart` 527-552, `HcdCountersPoll` 566-609 | `src/xhci/xhci_counters.c` and `.h` | image-wide numbering/address diagnostics; ghost-PDO/URB trace 604-607 |
| M: mixed publication and bounded drain | `rdcu_hcd_log.c:hcdLogTolLocked` 71-155, `hcdLogCountersLocked` 162-418, `HcdLogFlush` 436-495 | `src/xhci/xhci_logx.c` and `.h` | host words, DbgPrint sink 52-62, wrong-context refusal, tickets/events/waits and `rdcu_hcd_quirk.c:HcdQuirkFlushAck` 436-444 |
| M: readiness decision for existing quirk runners | `rdcu_hcd_quirk.c:hcdQuirkReady` 313-322, `HcdQuirkSuspend` 328-331, `HcdQuirkShutdown` 341-371 | `xhci_quirkctl.c` and adapter facts | actual-power grants, QEMU stand-in/port-switch proof, shutdown flush wait 386-427 |
| W: door, no move | `src/wdm/rdcu_hcd_door.c` | none | IOCTL/wire layout, queues, WMI, GUID/name lifetime; EP0 already uses `RdcuDevControl`/`Data` at 3663/3668 |

| Name | Signature (header) | Context and IRQL on Windows | Locks held/taken | Lifetime |
|---|---|---|---|---|
| (b) pre-delivery decision | `ULONG HcdQuirkMsiAvoidRun(PXHCI_CORE core, ULONG found, ULONG value, ULONG mode, ULONG strips, XHCI_QUIRK_ID_READ *id)` (`xhci_quirkctl.h`) | exclusive start work/PASSIVE; PCI may wait | none on entry/taken | call-owned in/out `id={ULONG Identity,Known,Fresh;}`; no pointer saved; diagnostic identity lasts attempt |
| (b) reset | `VOID HcdCountersStartBegin(PXHCI_CORE core)` (`xhci_counters.h`) | exclusive attempted-start work/PASSIVE, nonwaiting | none; exclude poll/snapshot/start/stop | counters last until next attempted start; pending-attempt marker core-private |
| (b) mirror | `VOID XhciCountersPoll(PXHCI_CORE core)` (same) | work/PASSIVE, nonwaiting except locks | none on entry; controller then timer; unlock before traces | call only |
| (b) power fact | `VOID HcdQuirkPowerAccess(PXHCI_CORE core, ULONG allowed)` (`xhci_quirkctl.h`) | exclusive lifecycle work/PASSIVE, nonwaiting | none; excludes mapping, reset, other lifecycle/register operations | 0/1; ignores entire call if unmapped; otherwise transfers power-fact ownership until stop/release/new start |
| changed (b) runners | `VOID HcdQuirkSuspendRun(PXHCI_CORE core)`; `ULONG HcdQuirkShutdownRun(PXHCI_CORE core, ULONG pswAllowed)` (same) | exclusive lifecycle work/PASSIVE; PCI/register waits allowed | none; permission/unmap excluded through return | shutdown preserves existing attempted 0/1 result, `pswAllowed` 0/1 |
| new (a) stream milestone | `void HcdCtlStartStreamHook(struct _HCD_CONTROLLER *host)` (`rdcuxhc.h`) | exclusive start work/PASSIVE, may wait; no reentry/pass | none | once after neutral consumer; off no-op |
| new (a) sink | `RDCU_U32 HcdLogEmit(struct _HCD_CONTROLLER *host, const RDCU_U8 *bytes, RDCU_U32 count)` (`rdcuxhc.h`) | work/PASSIVE, may wait; no core reentry | no controller/timer/spin lock, acquires no contract lock | synchronous borrowed bytes; probe/acceptance below |
| new (a) host publication | `void HcdLogHostWordsLocked(struct _HCD_CONTROLLER *host, struct _XHCI_LOG *log, RDCU_U32 position)` (`rdcuxhc.h`) | work, controller held/DISPATCH, nonwaiting | takes NO lock; timer not held | log borrowed for callback; static ASCII labels copied by append; no retention/reentry except prescribed append |
| new (b) flush | `XHCI_LOG_FLUSH_RESULT XhciLogFlushRun(PXHCI_CORE core, ULONG reason, ULONG counters)` (`xhci_logx.h`) | work/PASSIVE; waits only in unlocked emitter | none on entry; controller holds for publication/chunks/result; timer never across host callback | result by value `{ULONG State,Decision,AcceptedBytes;}`; private busy bit allocation-to-destruction |

| Start/reset order and single owner | Required behavior |
|---|---|
| First reset (W ctl 5203), reset counters (5227), settle (5253), connect (5327), contract start (5378) | First reset invalidates core-private AttemptPrepared/MsiAvoidDecided and diagnostic identity; StartBegin zeros counters and sets HciVersions/HciAccept096Value/HciVersionPolicy to FFFFFFFF, marks prepared once BEFORE settlement counts. Allocation initializes markers 0. |
| Avoid decision at `hcdSettleDelivery` 3046, before `XhciPollDecideEx` 3059 | found is existing NONE/DWORD/OTHER, raw ignored unless DWORD; mode validated poll mode, strips the host count. Seed id from the host's sole persistent AddDevice cache; fresh PCI identity succeeds only if nonzero/non-all-ones. Failure keeps supplied Identity/Known, Fresh=0; success Fresh=1. Immediately refresh host identity and message-filter raw caches under start/filter exclusion. Preserve ID_KEPT versus ID_UNREAD, mode 3 override, mode 4 refusal, automatic avoidance, filter-strip and connection accounting, and identity-mismatch note after matching. |
| Second extension reset (C adapter 1454) | Immediately BEFORE it capture FINAL live nine words (Raw/Mode/Norm/Matched/On/Overridden/Outcome/Why for MSI_AVOID and MsiRefused), including mutations after decision at W ctl 3067 and connection. Restore only this attempt's decided slot and diagnostic identity after defaults; consume markers once. Do not capture counters: `XhciCtlStartReset` zeros Hc only, Counters lives outside it. Failed attempts keep observations until next first reset; no persistent old keep. |
| Off/unprepared start | Adapter calls StartBegin once after its reset, before settings, consumes marker; no MSI restore. Reset's `HcdQuirkStartBegin` sets default; off start sets no MSI value. A prior Windows decision never leaks into an ordinary off start. |
| Later settings/quirk phase | `HcdCtlStartSettings` keeps its signature, const call-lifetime start, exclusive work/no lock, may wait for settings; never resets counters/restores MSI. `HcdCtlStartValues` keeps tolerance/firmware and hands raw pairs through existing `XhciQuirkSetValue`; core revision/match/notes/publish/AsmFlow, THEN StreamSetDeqUntrusted and counter mirror, THEN stream hook. QEMU may re-mirror as today. |
| All poll callers | Replace C work pass 650 and adapter release, W failed-start 5409 and stop 5602 with XhciCountersPoll, preserving final mask/fatal observations. Host trace tail runs after Work returns and after explicit failure/stop polls; release relies on outer stop trace. Its placement moves later within the pass: same unlocked scalar reads, possibly later values, diagnostic only. Delete both HcdCountersPoll providers and (a) name together. |

| Permission fact | One writer and exact boundary |
|---|---|
| QuirkMapped | adapter alone: grant after window accepted; revoke before every unmap/release/failure. Host cannot grant mapping. |
| QuirkStarted | adapter alone: false during start/failure, true on successful start, clear before stop/release even if still mapped. |
| QuirkPowerAllowed/Owned | adapter initially grants permission for accepted powered start, Owned=0. Windows takes ownership with PowerAccess(1) after start and before suspend; retains permission through admission-down/halt/suspend and shutdown quirks; PowerAccess(0) BEFORE power.c 1206/actual loss, PowerAccess(1) only after confirmed D0 restoration before resume. Failed resume stays revoked. Adapter clears both on failure/stop/release/unmap; unmapped grants ignored. |
| Contract-only host | Without ownership, adapter revokes permission on successful suspend AFTER quirk/halt; restores on valid resume with actual power restored. Start,Suspend,Shutdown remains NOT_D0 with zero register/configuration accesses. Windows' part-owned shutdown-after-suspend still writes while D0. No new contract-only power obligation. |
| Readiness | !Started or !Mapped -> NOT_STARTED; else !PowerAllowed -> NOT_D0; else retain size/unreadable/all-ones/readback checks. PowerDown is admission, Suspended is hardware state, neither substitutes for actual permission. |

Publication positions below are constants 1-6 in `rdcuxhc.h`. Callback only calls `XhciLogAppend(log,label,value,1)` for these resident scalars in their existing order, taking no lock. Timer publication finishes first under controller->timer. Numeric positions are not a sorting rule; retain the tolerance block's original placement. QEMU `qemu.inj.deadline.isr` stays core-owned and guarded by XHCI_FLAVOUR_QEMU at its original location between hlpr.timer.verdict and susp.switch.read.

| Position | Insertion point | Host words |
|---|---|---|
| 1 / URB | after power.resumes | urb.completed, urb.gone, urb.unknown, ioctl.unknown |
| 2 / STREAMS | before enum.cmd.timedout | streams.ext.query, streams.ext.declare, streams.ext.read, streams.ext.refused |
| 3 / ENUM | after enum.cmd.busy.cleared | enum.cmd.busy.drains |
| 4 / SERIAL | after serial.readfailed | serial.duplicate |
| 5 / DOOR | after fastpoll.fallbacks | door.requests, pool.outstanding (existing plain scalar read) |
| 6 / ISOLATION | after tol.contained | tol.iso.held, tol.iso.asked, tol.iso.proofs |

| Flush protocol | Concrete rule |
|---|---|
| Sink readiness | null bytes/count 0 probes: return 1 promising full synchronous acceptance for the run, or 0 before any destructive drain. Each subsequent non-null chunk is 1..256 bytes, return MUST equal count; partial acceptance/withdrawal violates contract. Other null/count combinations invalid. Off emitter returns 0, off host words append nothing; DOS without sink likewise. |
| Guard/results | State INVALID=0, DISABLED=1, SINK_OFF=2, BUSY=3, NO_GO=4, DONE=5. Invalid signature calls nothing; private FlushBusy set/test/clear under controller lock, overlap/recursion returns BUSY without callback. External caller serializes sink settings, stop/unmap/destruction. Disabled returns before probe; refused probe before publication/Begin/drain. Begin decision valid only NO_GO/DONE, otherwise Decision=0. AcceptedBytes=0 except DONE (which may be empty). |
| Run | With busy reserved, probe unlocked; publication/Publishing and Begin in one controller hold, Publishing cleared before unlock. Non-GO/empty preserves cursors. GO drains <=256 bytes per controller hold, emits unlocked, counts full accepted bytes. Final hold increments DebugViewEmits once if nonzero, adds bytes, calls FlushEnd once; clear busy on EVERY exit. Destructive drain updates export cursors once per accepted chunk. No timer lock across a callback. |
| Host wrapper/ack | `ULONG HcdLogFlush(PHCD_CONTROLLER hc, ULONG reason, ULONG counters)` returns AcceptedBytes or 0 on guard/refusal; update declaration/callers. Wrong-context refusal remains host-counted before core entry. Worker captures ticket before run and acknowledges only captured ticket after completion with bytes!=0, after power gate release, never under spin lock. Wait/statistics remain Windows; update ShutFlushes/SinkOff/Unacked under controller lock, release before quirk republish. Newer ticket is never acknowledged by older run. |

Settings: fifteen existing quirk values keep names/ranges/defaults; non-MSI raw pairs reach existing SetValue, MSI raw pair/id reach the early entry (before RDCU_START exists). No new typed setting identifiers/table version. Log switches already use XhciLogApplySwitches. No INF/text changes. Typed settings would also preserve external defaults, but cost table/mapping expansion; duplicated off orchestration already exists and is not the preferred single path.

Door policy is unchanged: snapshot directly reads part state/counters/log in ONE controller hold (W question 1586), never presently calls RdcuCtlSnapshot/RdcuLogExport. Keep (a) HcdDoorService/HcdDoorFlushDevice and off definitions; keep door's (b)/(c) readers, RemovedDoorbells and host shutdown statistics. Remove reader-only rows only after last host use. New attempt/permission/busy facts are private, not part-state slots.

| Piece | DOS | Why |
|---|---|---|
| Quirk raw match, early avoid, counter reset/mirror | AS IS | neutral inputs/PCI and existing locks; no Windows cache/store |
| Publication/drain | NEEDS HOST SERVICE HcdLogEmit / HcdLogHostWordsLocked | pump serializes runs; no sink -> probe 0, no destructive drain; host words may be empty |
| Readiness/runners | AS IS for contract host; NEEDS HOST SERVICE existing PCI/register services | adapter default permission preserves suspended refusal; part host choosing PowerAccess owns actual-power transitions, never mapping |
| Filter/store/sink/tickets and door | WINDOWS-ONLY | Windows resource/user-interface/thread/event lifetime |

| Buildable pair | Core and Windows change together |
|---|---|
| Q1 | Move quirk matching/stream consumer, add stream service to (a), headers/off hook/build inputs; delete moved Windows body, retain raw/tolerance/firmware, pin. |
| Q2 | Add pre-delivery decision/reset protocol and StartBegin; convert early caller, both reset boundaries/off startup, delete Keep/PutBack, add (b) declarations in this pair, pin. |
| Q3 | Add counter unit/mirror, convert all four callers and host trace tail; delete (a) HcdCountersPoll and off body, pin. |
| Q4 | Move readiness and publication/flush, add three lifetime facts plus ownership marker, power grants and all three new (a) providers/off answers across Q1/Q4; add PowerAccess/FlushRun (b), convert signatures/tickets/host fields, pin. No door move. |

Checks: extend `test_xhci_quirkctl`, `test_xhci_adapt`, `test_xhci_ctl`, and new `tests/host/test_xhci_readers.c`. Catch altered copies moving reset after settlement, capturing before refusal, copying Counters, restoring failed/old attempts, or matching after stream consumption. Test early refusal, connection fallback/failure, success/restart, all three sentinels, AddDevice-success/read-failure, fresh changed identity/raw values, mismatch/filter refresh, forced/listed dequeue avoid and QEMU override. Permission cases: suspend AMD write, Windows shutdown-after-suspend writes, contract-only Start/Suspend/Shutdown NOT_D0 and zero accesses, powered-down, stopped-but-mapped-D0 NOT_STARTED, unmapped grant ignored, unreadable windows and revoked permission. Compare exact host/core publication order for both flavours; sink off/disabled/empty/BUSY/refused, wrong context, cursor preservation, multiple chunks/full acceptance, byte/result accounting, every busy exit and captured-ticket shutdown ack/statistics. Copies holding timer/controller across emission, recursively flushing, dropping QEMU guard or a host position must fail.

## 2. Resume keep's walk (1556-1557)

Section 2 coordinates use C `ebf0184364ab809847b3a9f6d51d2484a50063b9` (contract 0.28) and W dev `f64ab2c5835b0a61dcfb6ab9d50479d8834f2be8`. W's `src/wdm/core.commit:13` pins C `84fea251f14706a2bb37709be09db69ecdd8329a`, with the same `src/include` and `src/xhci` files as the C revision read here. In this section C file names are under `src/xhci` and W file names under `src/wdm` unless a full path is given.

### 2.1 Boundary and client observation

The core already owns the root-port walk, both keep verdicts, device identity and configuration replay. Record 0079's BOT latch, medium check and reopen are already in C `xhci_botctl.c:388-428,611-795`. W `rdcu_hcd_bot.c:1-19` now holds the host byte diagnostic. R1 replaces the remaining host callback at C `xhci_enumctl.c:6413` with a contract service. Windows keeps the PDO lookup and sibling walk, request and PnP ownership, its power gate, hardware routing and IRP completion policy. The resolved keep settings and sleep class follow the existing inputs (W `rdcu_hcd_ctl.c:4373-4375`, `rdcu_hcd_power.c:426-438`). There is no new setting, registry path, default or INF change.

In C `src/include/rdcuhost.h` beside the device observations:

```c
#define RDCU_DEV_CLIENT_STARTED    0x1UL
#define RDCU_DEV_CLIENT_SUSPENDED  0x2UL
#define RDCU_DEV_CLIENT_BUSY       0x4UL

RDCU_U32 RdcuSvcDevClientState(RDCU_HOST *host, RDCU_DEV *dev);
```

Call only on the controller's serialized work sequence, outside all contract locks, with a live device handle belonging to host for the entire call. The host must protect presentation lifetime through the lookup and walk. The service never waits, takes no contract lock, calls no core entry or completion and retains no handle or pointer. It returns a by-value observation with every other bit zero. No client gives zero. If facts cannot be established synchronously, clear STARTED and set BUSY. The observation has no reservation effect.

Windows enters at PASSIVE_LEVEL on the controller thread. Convert with `RdcuXhciDev(dev)`. The existing lookup is lock-free and keyed by device record, so it still finds the group when a slot is gone or changes. Its lifetime rule is the controller thread or a hold keeping the PDOs listed. The lookup here relies on the thread because it precedes the list hold (W `rdcu_hcd_pdo.c:624-659`, `rdcu_hcd_enum.c:78-117`). If a group exists, take only `PdoListLock` and walk every sibling at DISPATCH_LEVEL. STARTED requires each PDO to be Listed, Reported and PnP STARTED, with none Surprised, RemoveReceived, ParentLetGo, Closing or Dormant. Any WaitWakeIrp, FwArmed or ArmNow sets SUSPENDED. Any UrbsPending sets BUSY. Release the list lock before returning to PASSIVE_LEVEL. Deferred, interrupt and request contexts cannot use this service. A change to a client's state after the observation can race the verdict.

Map the three bits individually to the existing `XHCI_RKEEP_F_*` values. Keep the core's own `Susp.State` and `FwArmedAll` as independent SUSPENDED sources, distinct from record 0083's host inputs. The same observation feeds root-port resume and `hcdLinkKeep` for root or hub ports during powered inspection (C `xhci_enumctl.c:6325-6415,6417-6469`). Resume vetoes BUSY for otherwise eligible BOT/UAS storage. Clean non-storage can keep with BUSY. UAS resume requires the function's quiet declaration for this sleep, as well as a unique serial and the BUSY observation. Link keep tests STARTED and SUSPENDED and its own UAS eligibility and retry budget, without a BUSY or quiet-mark veto (C `xhci_enum.c:643-749`). BOT checks active and queued requests again under admission's lock.

### 2.2 Work order and holds

Work here means the controller's serialized work sequence with power available. In Windows the worker calls `RdcuCtlWork` at PASSIVE_LEVEL inside the power gate, also used to bracket suspend and resume (W `rdcu_hcd_ctl.c:4578-4583,4608-4629`, `rdcu_hcd_power.c:693-717`). The gate is a host waitable object, outside the contract locks. Its existing unsatisfied-wait fallback logs and proceeds after the retry bound, so the gate alone cannot be a portable lifetime guarantee (W `rdcu_hcd_ctl.c:3939-3962`, `rdcu_hcd_svc.c:42-75`). Below, controller and serial holds run at DISPATCH_LEVEL on Windows. Work between the holds runs at PASSIVE_LEVEL, including hardware waits and presentation calls.

| Order | Operation and lock boundaries |
|---|---|
| 1. Admit the walk | After successful reinitialization with slots invalidated, resume sets Ready and sets Pending if keep is enabled, then wakes work. A restore of controller state without slot invalidation does not set up a keep walk. Work takes invalidation and consumes Ready once under the controller lock. An unproven halt requires DMA-stop proof before drain. If proof fails, contain and keep transfers/mappings pinned. Ordinary invalidation takes the drop path. Invalidation runs before detach and port inspection (C `xhci_adapt.c:3142-3193`, `xhci_enumctl.c:8205-8285`). |
| 2. Classify existing root records in ascending port order | Forget old holds. Sample record, topology, configuration and suspend facts on the work sequence. Take and release controller lock for the existing EP0/pipe pause scan, then separately for BOT flags and the current quiet mark. A serial observation uses its own short serial hold, balanced immediately. Call the client service after the last controller unlock, then decide. Hubs and children do not enter resume keep. BOT candidates must then latch under a fresh controller hold. Check shape, machine keepability, core and host request idle and no port cycle/re-presentation, and capture capacity and latch in that same hold. A refused latch changes the verdict to BOT_STATE. The earlier PDO observation and pure verdict are outside this hold (C `xhci_enumctl.c:6312-6415,6748-6774`, `xhci_botctl.c:373-428`). |
| 3. Drain before settling | Unlink each kept record from its old slot and zero SlotId under controller lock. Outside that hold quiet the kept device. Pause EP0 and the other pipes, cancel and drain old work with the transport error, and empty rings under short controller holds. Start the drains of departing root and remaining slot records before waiting on any kept record. Then settle cancels and reclaim retired resources. Drop refused root records and hub subtrees, clear remaining slot records and forget the old slot/scratch state. No controller lock spans a settle wait, callback or departure. Draining all first prevents a mapping wait on one device from blocking release by another (C `xhci_enumctl.c:6775-6842`, `xhci_cfgctl.c:5604-5665`). |
| 4. Claim every kept ring set before enabling any new slot | Claim old pipe pool indices under controller lock using a distinct temporary ResumeRef for each root port. Mark failed or partial claims for drop. This prevents an early restore from allocating a later device's rings (C `xhci_enumctl.c:6476-6499,6843-6855`). |
| 5. Restore each candidate in ascending port order | Await connection, reset and require the same speed. Acknowledge the initialization/reset change bits before identification. Enable a slot with no spin lock across the command wait. Under controller lock install the slot and rehome the reserved rings. Outside that hold address the device, require the same link rank and compare all 18 device descriptor bytes, the saved configuration bytes if present, and the saved serial if previously read successfully. Rebuild endpoint and stream rings, configuration and alternates with short controller holds around queue/ring mutations, and wait outside the holds (C `xhci_enumctl.c:6546-6704`, `xhci_cfgctl.c:5667-5729`). |
| 6. Replay, observe the port, and finish | Ordinary replay resumes pipes in replay. UAS resume rechecks serial uniqueness with the outer serial hold and unpauses under controller lock inside it, then releases both before releasing queued work. This occurs before the final PORTSC read. BOT uses held replay and checks the medium while client pipes stay paused. Require a readable, connected and enabled port with neither CSC nor PEC since the acknowledgement. Only then call BOT reopen. Its optional test delay runs with neither lock held; take serial then controller lock to check uniqueness, intact latch, no internal transfer armed, both sets of queues idle and no cycle/re-presentation. Unpause and reset the BOT machine in this hold, unlock controller then serial, and release pipes afterwards. A failed BOT reopen leaves pipes paused for the drop. Each success advances ResumeEpoch under controller lock (C `xhci_cfgctl.c:5320-5393`, `xhci_enumctl.c:6694-6724,6852-6862`, `xhci_botctl.c:718-795`). |
| 7. Finish all survivors and retire the pass | Drop every failed candidate, even after a reset has been requested. Release leftover ResumeRef claims under controller lock. Freeze and withdraw the old presentation. A slotless record goes without a slot command. A newly enabled slot goes through disconnect teardown; a slot whose disable cannot be proved stays quarantined for invalidation. Advance the connection generation and feed disconnect. Once invalidation has kept, dropped or contained the devices, clear Pending atomically, then update resume phase and expire quiet marks under controller lock (C `xhci_enumctl.c:6501-6531,6075-6164,6864-6876,8268-8281`). |

### 2.3 Departure, arrival and elapsed waits

- A device absent at the first physical look can reappear during the connection wait. A replacement before the acknowledgement must pass speed, link rank and available identity comparisons. An unplug, replacement or enable change recorded between acknowledgement and the final look fails restore even if descriptors would match. Leave those change bits for normal inspection. A physical transition after the final look is handled by normal port service. That look is before the BOT reopen delay and is not atomic with the later latch/serial checks. Identical descriptors without a distinguishing serial cannot prove the same non-storage unit was present (C `xhci_enumctl.c:6546-6591,6618-6647,6675-6724`).
- A new arrival at an empty or dropped port is handled by ordinary inspection after invalidation, which marks the ports changed. The old presentation's withdrawal ticket can keep the port in Gone until the host has reported it missing. Windows clears the record lookup, list membership and device/handle pointers together under PdoListLock, releases it before finishing selective-suspend cleanup, deletion and relations notification, and uses its missing-report condition for the ticket. Final PDO deletion is not the port's condition. A serial twin listed on another controller before a storage reopen is seen under the serial hold. A request still outstanding between BOT observation and latch fails the idle check. Accepted core admission after latch clears it even if the request retires before reopen, as can the Windows no-pipe admission path. These fences do not reserve the PDO group or re-read the client snapshot (C `xhci_enumctl.c:5654-5698,8370-8450`, `xhci_adapt.c:649-655,2184-2211,3884-3891`, `xhci_botctl.c:205-218,410-425,731-778`; W `rdcu_hcd_pdo.c:1715-1747,2662-2677,2730-2797,2812-2850`, `rdcu_hcd_io.c:750-761`).
- A terminal controller or a failed reinitialization does not earn Ready. Failed reinitialization sets the failed phase, invalidates the quiet marks and requests recovery. If it left an invalidation pending, work follows ordinary invalidation or the unproven-DMA branch. Windows records the failed controller phase on its own path. A failed lower-stack D0 completes on the refusal path without the keep wait (C `xhci_adapt.c:3134-3193`, `xhci_ctl.c:750-767`, `xhci_enumctl.c:8227-8273`; W `rdcu_hcd_power.c:487-513,671-691`).
- The initial link wait counts up to 1000 ms in 10 ms steps. An already running reset can be polled for up to 1000 ms. The new reset uses 500 ms for USB2 or SuperSpeed hot reset and 1000 ms for warm reset, with 10 ms recovery after success. Those loops count requested sleep intervals and ignore the sleep result. EP0 quiet and each control transfer have separate 5000 ms deadlines. Commands use the configured timeout (default 5000 ms), with the existing isolation path's nominal 16000 ms verdict phase and absolute command-age bound from submission. Completion, abort, cancellation and timeout keep their existing outcomes and scratch/slot containment. Cancel settling uses 1 ms waits and deferred progress without a resume-specific rounds limit. There is no aggregate core walk deadline (C `xhci_enumctl.c:51-91,497-643,1892-1938,2128-2279,2327-2480,6262,6618-6632`, `xhci_hw.h:1074-1086`, `xhci_cfgctl.c:5648-5665`, `xhci_xferio.c:2041-2074`, `xhci_adapt.c:2760-2766`).
- BOT uses 5000 ms per command across CBW/data/CSW, 15000 ms for the medium check, and a 10000 ms becoming-ready budget with 500 ms retry sleeps. It polls internal transfer retirement in 5 ms sleeps, counts elapsed sleeps as a backstop to tolerance ticks, and refuses on cancelled sleep. An unretired internal transfer taints scratch and requests reset. A failed or changed medium takes the normal drop. The optional QEMU delay is outside these budgets (C `xhci_botctl.c:51-55,82-123,490-538,549-605,633-714,731-746`).
- Windows' D0 and direct system-power paths release the gate before the 10 ms polling loop, at PASSIVE_LEVEL with no spin lock. It stops on Pending clear or after 15000 ms of requested delays. At the cap the Windows completion proceeds, and the worker can still be blocked or restoring devices. The wait neither clears Pending nor cancels the walk. The diagnostic takes a brief controller hold after polling. This is Windows completion policy, separate from the core timeouts (W `rdcu_hcd_power.c:578-610,693-721,774-786`).

### 2.4 Services and DOS

The existing contract signatures below describe the walk's lock and wait boundaries. See C `src/include/rdcuhost.h:867-925,931-943,972-1010,1040-1046,1080-1112,1281-1313`.

| Existing service | Contract context and Windows implementation |
|---|---|
| `RDCU_TOKEN RdcuSvcCtlLock(RDCU_HOST *host)` / `void RdcuSvcCtlUnlock(RDCU_HOST *host, RDCU_TOKEN token)` | Work here (also deferred per contract). Acquire without a controller or inner lock. May nest inside serial. Windows enters at <= DISPATCH_LEVEL, holds at DISPATCH_LEVEL and restores the token's IRQL on release (W `rdcu_hcd_svc.c:1122-1141`). |
| `RDCU_BOOL RdcuSvcSerialHold(RDCU_HOST *host, RDCU_DEV *dev)` / `void RdcuSvcSerialUnhold(RDCU_HOST *host)` | Work, no contract lock on entry, no waits in the hold. Balance even on a duplicate. Windows takes the driver-wide serial spin lock and each controller's PdoListLock in turn, releases each list lock before returning with serial held at DISPATCH_LEVEL, then restores the saved IRQL at unhold (W `rdcu_hcd_csvc.c:144-181`, `rdcu_hcd_pdo.c:1715-1747`). |
| `RDCU_BOOL RdcuSvcDevRequestsIdle(RDCU_HOST *host, RDCU_DEV *dev)` | Deferred/work under controller lock, possibly inside serial, at DISPATCH_LEVEL in this walk. Takes no lock and never waits, reenters or completes. Windows checks active URBs in that hold. With record 0080 the core checks its configuration queue through XhciCfgQueueIdleLocked under the same hold. This is independent of DevClientState's BUSY bit (W `rdcu_hcd_csvc.c:46-70`, `rdcu_hcd_cfg.c:220`, `rdcu_hcd_io.c:297`). |
| `RDCU_U32 RdcuSvcSleep(RDCU_HOST *host, RDCU_U32 ms)` / `RDCU_U32 RdcuSvcEventWait(RDCU_HOST *host, RDCU_EVENT *ev, RDCU_U32 ms)` | Work, no contract lock across a wait, PASSIVE_LEVEL in Windows with no spin lock held. Deferred progress must run while work waits. Event reset/set can occur under controller lock, using `void RdcuSvcEventReset(RDCU_HOST *host, RDCU_EVENT *ev)` and `void RdcuSvcEventSet(RDCU_HOST *host, RDCU_EVENT *ev)`. The drain checks admission and the ring under controller lock, then asks `void RdcuSvcKick(RDCU_HOST *host)` unlocked to queue deferred work. No recursive work pass (C `xhci_adapt.c:2936-2956`; W `rdcu_hcd_svc.c:727-760,951-1029`, `rdcu_hcd_ctl.c:4036-4055`). |
| `RDCU_U32 RdcuSvcClockMs(void)` / `RDCU_U32 RdcuSvcAtomicXchg(volatile RDCU_U32 *p, RDCU_U32 value)` | Any context and IRQL, nonwaiting, no lock taken. The clock provides the wrapping elapsed time for deadlines. The exchange retires Pending from work (W `rdcu_hcd_svc.c:453-470,681-692`). |
| `void RdcuSvcWakeWork(RDCU_HOST *host)` | Any context, nonwaiting. Resume calls it after publishing the result. Windows queues or signals work without taking a contract lock. A threadless host records the wake and runs work only after the current entry unwinds (C `src/include/rdcuhost.h:1048-1058`; W `rdcu_hcd_csvc.c:76-94`). |
| `RDCU_U32 RdcuSvcRegRead32(volatile void *base, RDCU_U32 offset)` / `void RdcuSvcRegWrite32(volatile void *base, RDCU_U32 offset, RDCU_U32 value)` | Any context, nonwaiting register access on a valid window. The restore samples and acknowledges PORTSC in powered work at PASSIVE_LEVEL without a contract lock. Doorbell publication may use the accessor under controller lock at DISPATCH_LEVEL. DMA writes precede the doorbell (C `src/include/rdcuhost.h:1373-1398`, `xhci_pci.c:130`, `xhci_botctl.c:490-505`). |
| `void RdcuSvcDmaKeep(RDCU_HOST *host)` | Any context, nonwaiting. Unproven invalidation calls through the core's containment in work after releasing the controller lock. The host keeps the controller allocations, and the core separately pins transfers and client mappings (C `src/include/rdcuhost.h:846-854`, `xhci_adapt.c:2983-2990`, `xhci_enumctl.c:8230-8256`; W `rdcu_hcd_svc.c:1055-1067`). |
| `RDCU_U32 RdcuSvcDevAbsent(RDCU_HOST *host, RDCU_DEV *dev)` / `RDCU_BOOL RdcuSvcDevAbsentDone(RDCU_HOST *host, RDCU_U32 ticket)` / `RDCU_STATUS RdcuSvcDevPresent(RDCU_HOST *host, RDCU_DEV *dev)` | Work, no contract locks, PASSIVE_LEVEL for this path. Withdraw and present may wait. The ticket query never waits. Windows manages PDO lists under its own scoped PdoListLock holds and issues relations notifications outside them (W `rdcu_hcd_csvc.c:187-250`, `rdcu_hcd_pdo.c:2340,2662-2677,2730-2797,2812-2850`). |

DOS can reuse the walk, replay, identity and BOT medium check with the same serialized work and powered lifetime, elapsed time and sleep/deferred progress, DMA scratch and withdrawal protocol. It supplies the new observation from its own live clients and queues, with the same scope and bits. A host without an additional request queue answers true for the separate request-idle service. A host that presents no clients reports zero for client state. A host using serial identity must supply its uniqueness hold across presentations. PDOs, PnP relations, Windows power routing and the D0 polling delay are Windows-owned.

### 2.5 Buildable pair and evidence

R1 follows the lane order in section 6. Add the service, neutral bits, mapping and all mandatory providers in one buildable core/host pair. Take the record's minor if this is its first header pair. Convert the actual Windows provider in `rdcu_hcd_enum.c` and pin the paired core in `src/wdm/core.commit`. Remove `HcdPdoRkeepFlags` from list (a), its off definition and private declaration in the pair, and update feature comments. Keep the pinned host range 6488-6508 in place (`scripts/arrival/hcd-ranges.json`), reconcile its description, the core call-site and declaration edits, and the permitted Windows return-bit edits. No list (b) change or new core unit. Keep the ResumeKeepOn/Bot/Pending rows in (c) while the host has consumers. Ready is core-private and has no row in the current part. R1 takes contract 0.35 after records 0080, 0082 M and 0083.

Provide exactly one definition per link, including `fakehost.c` (FhRules, service enum and context self-test), `tests/compile/contract_host.c` (typed provider and address table), the harness and all linking hosts including Windows EHCI, and the VxD/9x-boot consumers. The DOS host builds with its separate 0.25 pin and supplies the services when it advances that pin in release 2. Check the enumctl suite and `enumctl_rest.c` together, and replace the old stubs in `ep0ctl_rest.c`, `x98_enumport_rest.c` and `x98_speedroot_rest.c`. Audit standalone and combined adapter suites for both a missing and a duplicate provider. A host without this walk may provide a zero result. Run the contract link and the host suites below with section 6's builds, list, source and surface checks. Final guests follow section 6 once, with only observed legs recorded. No new question.

| Suite | Required observations and altered copies that must fail |
|---|---|
| C `test_xhci_enumctl` | Drive real flags and both consumers. Check all eight mapped words separately from the verdicts, each core suspend source and host wake. Assert eligible UAS link keep with STARTED and refusal for absent STARTED or SUSPENDED. Assert eligible BOT/UAS BUSY refusal on resume and clean non-storage BUSY keep. Fail old/raw constants, swapped or dropped bits or sources, a skipped consumer and a blanket BUSY veto. |
| C `test_xhci_enumctl` walk and `test_xhci_ep0ctl` restore cases | Script at least two kept root records and a departing tree. Observe old slot unlink, all drains before the first settle, all claims before the first Enable Slot, per-port restore order, partial-claim release, identity/speed/rank failure, disappearance and replacement before and after the acknowledgement, final CSC/PEC or loss of enable, a pending withdrawal ticket and re-enumeration through ordinary inspection. Exercise link/reset deadline edges, failure after Enable Slot, halted/quarantined outcomes, DMA-unproven containment and Pending clear only after invalidation. Fail an early settle/restore/clear, a skipped claim cleanup, a final read that ignores or acknowledges the change, premature reuse of a port or slot, and a drain before DMA proof. |
| C `test_xhci_botctl`, `test_xhci_botctl_qemu`, adapter and configuration suites | Exercise actual latch/medium/reopen with active, waiting and gated requests, port cycle/re-presentation, a late serial twin, medium change, timeout and cancellation. Inject admission between snapshot and latch and after latch, including a request that retires before reopen and one during the QEMU delay. Assert serial before controller, release both before pipe release, and leave pipes paused on BOT failure. Fail bypassed host/core idle or latch checks, premature BOT unpause, scratch reuse after unretired transfer, or sleep inside either hold. Check UAS's separate quiet and uniqueness path. |
| C `test_fakehost`, `test_xhci_adapt`, `test_xhci_ep0ctl`, `test_x98_enumport`, `test_x98_speedroot` and contract link | Work-only, unlocked service and live matching handle during the call. In the context/lifetime harness reject deferred, request and interrupt calls, contract lock held, wrong host, expired handle and lookup without protected presentation. Fail waits or reentry from the service and a deferred-enabled service rule. |
| W new `test_hcd_clientstate` and power wait coverage | Compile the actual provider with host shims. Test no PDO, each exclusion, each wake source, pending URBs and a later sibling contributing each bit. Check the lock-free lookup lifetime, list hold across the scan and release on return. Fail old constants, omitted fields/siblings or a lock held past return. Drive the D0 polling body with a clearing Pending word and with a slow worker across the cap. Fail waiting with the gate held, clearing Pending at timeout, or extending the delay beyond the poll bound. |

## 3. Mode 4's watchdog (1525-1526)

**Deviation from the inventory's whole-file cut:** kernel-free resource decoding is still Windows-specific. Partition functions/types, never move CM_RESOURCE_LIST layouts, platform/library gates or time/status serialization into core. DOS supplies no Windows platform class.

| What moves | From (W file:function, lines) | To (C core unit) | What stays (Windows) |
|---|---|---|---|
| C: Window; ShareValue/MaxMembers | `src/wdm/rdcu_msg4.c` 18-29, 140-159 | `src/xhci/xhci_msg4.c`/`.h` | `xhciMsg4Value`, `xhciMsg4IsaIrq`, Decide 32-137 and XHCI_MSG4_IN/CLAIM: OS/library/claim policy |
| C: Bdf, Refused/RefusalAdd/RefusalCount, StrayStep, JudgeReset/Stranded/Drain/Tick, PackReasons | `rdcu_msg4.c` 277-477, corresponding types/constants | same | Le32/ShareScan/NameIsTranslated/NameIsOwn 166-270; resource layouts/names in `.h` 121-163; IsStartRefusal/RecordBuild/RecordState 484-562 and XHCI_M4REC_IN; all `rdcu_m4gate.c/.h` |
| C/M: judge wrapper/state/reset/reader | `src/wdm/rdcu_hcd_msg4.c` Restart 217-229, Stranded/Drain/Tick 871-909; StartReset 190-212, Connect 304/308-311, NoOpSeen 407-412, LostThread 611, Look 660/667 | `src/xhci/xhci_msg4ctl.c`/`.h`, private XHCI_CORE state | event/image lock/refusal-table lifetime, Live gate, readiness, connection/NoOp waits, suspend/rearm/query-stop/loss/Look library lifetime |
| C: ClearBusMaster and static hcdMsg4Gone renamed XhciMsg4ConfigGone | `rdcu_hcd_msg4.c` 425-460 | `xhci_msg4ctl.c` | real callers: msgnt 885 conditional disconnect/quarantine; HcdMsg4Gone 849 nonsurprise removal |
| W: message lifetime | `rdcu_hcd_msgnt.c`, `rdcu_hcd_msi86.c`, residual `rdcu_hcd_msg4.c` | none | all library, PnP/power, resource/registry/time/status plumbing; StrayRun remains host-owned under interrupt-object exclusion (msgnt 268, DpcBrake 639, start/connect 204/304) |

Pure helpers keep exact existing declarations below in `xhci_msg4.h`; all any context (Windows any IRQL with resident buffers), no waits/services/locks/allocation/retention. Caller serializes mutable judge/table/run and exclusively owns output storage. Table/image lifetime remains host-owned across devices. Pointer arguments required except mappedBar; output and inputs do not overlap.

| Name/signature (all start with XhciMsg4) | Return/effect |
|---|---|
| `ULONG XhciMsg4Window(PVOID mappedBar, ULONG barLength, ULONG_PTR *base, PULONG length)` | nonnull mappedBar and >=cap-register bytes -> 1 and address/length; else 0 and zero outputs; no BAR dereference |
| `ULONG XhciMsg4ShareValue(ULONG read)`; `ULONG XhciMsg4MaxMembers(ULONG share)` | sentinel -> 8, <2 -> 0, >16 ->16; MaxMembers identity |
| `ULONG XhciMsg4Bdf(ULONG bus, ULONG device, ULONG function)` | masked bus/device/function bits 15:8/7:3/2:0 |
| `ULONG XhciMsg4Refused(const XHCI_MSG4_REFUSALS *t, ULONG known, ULONG bdf)`; `ULONG XhciMsg4RefusalAdd(PXHCI_MSG4_REFUSALS t, ULONG known, ULONG bdf)`; `ULONG XhciMsg4RefusalCount(const XHCI_MSG4_REFUSALS *t)` | existing eight-slot algorithm; unknown latches, duplicate unchanged, full latches; Add returns 0 only full/no insertion, else 1; Count adds latch; Refused tests latch/known membership |
| `ULONG XhciMsg4StrayStep(PULONG run, ULONG claimed, ULONG pending)`; `VOID XhciMsg4PackReasons(const UCHAR *bytes16, PULONG words4)` | brake resets on claimed/pending, saturates 256, returns 1 on reaching limit only; pack four little-endian words |
| `VOID XhciMsg4JudgeReset(PXHCI_MSG4_JUDGE j, ULONG claims)`; `ULONG XhciMsg4JudgeStranded(PXHCI_MSG4_JUDGE j, ULONG now)`; `VOID XhciMsg4JudgeDrain(PXHCI_MSG4_JUDGE j, ULONG events, ULONG claims, ULONG now)`; `ULONG XhciMsg4JudgeTick(PXHCI_MSG4_JUDGE j, ULONG claims, ULONG now)` | Reset preserves Stranded/Tripped; Stranded trips once on eighth within 600 tolerance ticks; Drain resets run/deadline on changed claims, otherwise eighth event run sets now+1 deadline; Tick wrap-safe, trips once |

| New/changed part entry in `xhci_msg4ctl.h` | Signature | Context and IRQL on Windows | Locks held/taken | Lifetime/effect |
|---|---|---|---|---|
| (b) Fresh | `VOID HcdMsg4JudgeFresh(PXHCI_CORE core)` | exclusive start/connect work/PASSIVE before interrupts/deferred/watchdog admission | none held/taken | clears totals/trip, reset claims 0, increments generation, snapshots EventsTotal |
| (b) ResetLocked | `VOID HcdMsg4JudgeResetLocked(PXHCI_CORE core)` | deferred/work, held/DISPATCH | controller held, takes none | preserves totals/trip/look; resets from current claimed count, generation++ and event baseline atomically |
| (b) Restart | `VOID HcdMsg4JudgeRestart(PXHCI_CORE core)` | deferred/work, no lock, <=DISPATCH | takes controller once, calls ResetLocked | same preservation |
| (b) StrandedCount | `ULONG HcdMsg4StrandedCount(PXHCI_CORE core)` | work/PASSIVE | no lock on entry, controller around copy | by-value observation |
| (b) TakeLook | `ULONG HcdMsg4TakeLook(PXHCI_CORE core, ULONG due)` | work/PASSIVE, only after host eligibility | controller around test/clear | returns 1 iff due or core look latch; clear in SAME hold only on 1 |
| (b) DrainLocked | `VOID HcdMsg4DrainLocked(PXHCI_CORE core, PULONG lost)` | deferred/work, held/DISPATCH | controller held, takes none | always advances baseline; judges only watched; lost=0 |
| internal TickLocked/StrandedLocked | `VOID HcdMsg4TickLocked(PXHCI_CORE core, PULONG lost)`; `VOID HcdMsg4StrandedLocked(PXHCI_CORE core, PULONG lost)` | deferred/work, held/DISPATCH | controller held, takes none | new trip only ->lost=1, else 0; Stranded mirrors counter, sets look latch, logs |
| (b) PCI helpers | `VOID HcdMsg4ClearBusMaster(PXHCI_CORE core)`; `ULONG XhciMsg4ConfigGone(PXHCI_CORE core)` | work/PASSIVE; may wait through existing PCI services | none on entry or across PCI; ClearBusMaster takes the controller lock for its note | BME read/clear/write/readback; failed/all-ones initial read notes/returns; Gone=1 only successful all-ones identity read |

All these entries borrow core/output for call only, nonwaiting except PCI; storage valid through stop/release exclusion. Move Judge/Gen/Events/LookOwed to private core state, initialized zero at allocation, controller-locked after exclusive setup. StartReset and the initial Connect both use Fresh before delivery, keeping host initialization/StrayRun separate. Fresh clears the look latch at StartReset; initial Connect repeats the clear before delivery can owe a look. Cancel-stop reconnect still uses Restart, preserving the latch. NoOpSeen uses ResetLocked inside its existing 407-412 publication hold, never Restart (recursive lock). Recovery calls the existing host HcdMsg4Live predicate unlocked before Restart. This tests connection or retained claim even when not watched or served and avoids a second owner for connection lifetime. Successful re-arm and cancel-stop reconnect also retain the immediate Live check before Restart, preserving totals/trip/look. Backstop reads and compares core generation under the existing holds, with the kick and loss publication outside them. Retire HcdCtlMsg4JudgeGen entirely. The host DPC alone calls Drain at rdcu_hcd_ctl.c:3828. LostThread uses StrandedCount. Eligible Look uses TakeLook(now-LookAt>=10), updates host clock and calls library unlocked; ineligible Look never consumes; later notifications survive. Loss latch retains HcdThreadWake AFTER unlocking (WakeWork delegates to it). No new core stop/release BME caller; preserve the two real callers' conditional order.

The recovery also uses the existing Windows predicate as an (a) entry, ULONG HcdMsg4Live(host), work with no contract lock, nonwaiting, off returns 0. Retained (a) signatures use `struct _HCD_CONTROLLER *host`: `ULONG HcdCtlMsg4Barred(host)`, `ULONG HcdCtlMsg4Lost(host)` (deferred/work, controller optional, no lock, booleans); `ULONG HcdMsg4WatchedLocked(host)`, `ULONG HcdMsg4ServedLocked(host)` (controller held, no acquisition, watched or query-released service predicate); `VOID HcdCtlMsg4LostStranded(host)` (deferred/work, no lock, latch takes controller, wake unlocked); `VOID HcdMsg4LostThread(host)`, `VOID HcdMsg4Look(host)` (work pre-pass/no contract lock). All nonwaiting, borrowed host lifetime; off returns 0/no-op. Connection facts MessageLost/Barred/QueryReleased/Removal remain HOST-owned in record 0078's RdcuSvcRetryFacts; judge ownership does not retire them.

Settings: real route hcdSettleDelivery -> hcdMsg4Decide (ctl 2812-2882), retaining reader/platform/claim decisions in Windows; Share is separately normalized at 2853, not an XHCI_MSG4_IN member. Strategy/IsaIrq/Share, x86 Pools/upper InputFirst/Last/Budget, MsiAvoid, QemuMsg4Fail and Mode4Refusal retain names/ranges/defaults/paths. None enters moved judge.

| Piece | DOS | Why |
|---|---|---|
| Window/share/BDF/refusal/brake/packing and judge/wrappers/reset/look latch | AS IS, message judge unused | caller/core state only; off watched/served=0, drain updates baseline without trip, off Look no-op |
| PCI helpers | NEEDS HOST SERVICE existing RdcuSvcPciRead / RdcuSvcPciWrite | work-only PCI, no new teardown policy |
| Decision/decoder/gates/serialization and connection/loss/library lifetime | WINDOWS-ONLY | Windows/resource/time/status meanings |

| Buildable pair | Core and Windows change together |
|---|---|
| M1 | Add neutral xhci_msg4.c/.h, build lists, all thirteen pure (b) entries while raw judge still host-called; partition tests/provenance and whole-file arrival rows into ranges; retain Windows residual/decoder/gates; pin. |
| M2 | Add xhci_msg4ctl.c/.h and private state; convert EVERY start/connect/NoOp/recovery/re-arm/reconnect/reader/look/backstop/DPC/PCI site above, remove host/off TickLocked, StrandedLocked, Restart and JudgeGen (a) definitions together; expose the existing Live predicate with an off answer for recovery; add all (b) wrappers with first use, remove four raw judge (b) rows now internal, keep other nine helpers; pin. No direct host judge/latch/gen access or new (c) row. Keep Counters.Msg4* and Hc.Msg4NoLine rows wherever host readers remain. |

Checks: W `tests/host/test_msg4.c` exists, C `tests/xhci98/test_msg4.c` does not. Partition neutral vectors to new C `tests/host/test_xhci_msg4.c`; keep Windows decoder/decision/record vectors and `test_m4gate` in Windows, update both runners/includes/provenance. Add `test_xhci_msg4ctl` and extend `test_xhci_ctl`/`test_xhci_adapt`: pure wrap/deadline/table/brake vectors, Fresh versus preserving resets, atomic NoOp and generation change while backstop unlocked, baseline advance unwatched, single host drain, retained host StrayRun, off backstop, immediate look before ten ticks/ineligible preservation/later notification, real PCI caller conditions and no spin lock during PCI. Altered recursive NoOp reset, direct private host reads, double drain, late latch clear or Windows layout/time/class in core must fail. Update surface/rules/arrival/link after EACH pair, not a later repair step.

### Timing and locking checklist

This checklist uses the Windows line numbers at dev commit `f64ab2c5835b0a61dcfb6ab9d50479d8834f2be8`. The working-source coordinates apply to the rest of the record. Core references are from `ebf0184364ab809847b3a9f6d51d2484a50063b9`.

1. **Give normal interrupt delivery time to progress.** The tolerance timer runs the backstop at a nominal 100 ms cadence. A kick requires the same pending dequeue index, cycle, drain count and start generation for four elapsed tolerance ticks after the observation is stamped (`XHCI_TOL_BACKSTOP_TICKS` = `XHCI_TOL_TICKS(100)`). Eight event-bearing drains without a new claim arm a one-tick grace deadline, and a changed claim cancels it before the wrap-safe expiry test. Eight stranded observations within 600 ticks are the other trip path. Keep the same clock, thresholds and claim-before-expiry order in the moved judge. The timer cadence supplies no measured ISR or DPC latency bound. (C `src/xhci/xhci_ctltimers.c:77`, `src/xhci/xhci_tol.h:33-50`, `src/xhci/xhci_tol.c:472-500`, `tests/xhci98/test_tol.c:846-848`. W `src/wdm/rdcu_msg4.c:388`, `src/wdm/rdcu_msg4.c:414`, `src/wdm/rdcu_msg4.c:440`, `src/wdm/rdcu_msg4.h:224`.)
2. **Keep ISR exclusion and judge locking distinct.** The ISR takes no controller lock. Live readiness writes and the borrow strategy's stray run use interrupt-object exclusion. The host DPC calls the judge once after the deferred entry under the controller lock, advancing the event baseline even when unwatched. No Op success publishes the pass flag, snapshots claims and the event baseline, and advances the generation in one hold. Preserve these boundaries with the moved locked entries and the host's existing ISR path. (W `src/wdm/rdcu_hcd_ctl.c:3224`, `src/wdm/rdcu_hcd_ctl.c:3823`, `src/wdm/rdcu_hcd_msgnt.c:246`, `src/wdm/rdcu_hcd_msgnt.c:801`, `src/wdm/rdcu_hcd_msg4.c:407`, `src/wdm/rdcu_hcd_msg4.c:883`. C `src/xhci/xhci_evt.c:484`.)
3. **Recheck the watched generation after the kick.** Snapshot under the controller lock, kick unlocked, then charge a stranded observation only under a second hold with watching still active and the generation unchanged. Publish either loss result after unlocking and wake work after the loss latch releases the lock. Keep that order with the private core generation. (C `src/xhci/xhci_ctl.c:705`. W `src/wdm/rdcu_hcd_ctl.c:4270`, `src/wdm/rdcu_hcd_msg4.c:566`.)
4. **Keep temporary polling and return to interrupts on their existing paths.** During query-stop, prove masking before clearing readiness and disconnecting. After release, the backstop still serves the ring with tolerance off and leaves the judge unwatched. Cancel-stop reconnects, opens, resets the judge and then enables interrupts. Resume re-arms and resets before opening. Confirmed loss bars delivery and reports failure on NT 5. Keep these transitions in the host and call the moved reset only at the existing reset sites. (W `src/wdm/rdcu_hcd_msg4.c:515`, `src/wdm/rdcu_hcd_msg4.c:566`, `src/wdm/rdcu_hcd_msg4.c:601`, `src/wdm/rdcu_hcd_msg4.c:707-735`, `src/wdm/rdcu_hcd_msg4.c:762`, `src/wdm/rdcu_hcd_msg4.c:797-803`, `src/wdm/rdcu_hcd_msg4.c:810-819`. C `src/xhci/xhci_ctl.c:716`.)
5. **Keep the judge alive through teardown.** Shut and drain the timers and close the poller before disconnect. Bar re-arm under the controller lock, then clear readiness under ISR exclusion before mode-4 release. Try plain disconnect with proof of silence and the absence form only on eligible removal. If still connected, attempt BME clear before quarantine. Close the core and drain DPCs before release and BAR unmap. Keep this order, calling the moved PCI helpers at the existing work-context sites with no spin lock held. (C `src/xhci/xhci_ctl.c:876`, `src/xhci/xhci_evt.c:1002`. W `src/wdm/rdcu_hcd_ctl.c:4956-5054`, `src/wdm/rdcu_hcd_msg4.c:235`, `src/wdm/rdcu_hcd_msg4.c:480`, `src/wdm/rdcu_hcd_msg4.c:833`, `src/wdm/rdcu_hcd_msgnt.c:897`.)
6. **Gate judging to the live msi4nt connection.** NT 5 mode 4 requires a No Op witness and a claimed interrupt within the 500 ms startup wait. The borrow strategy's brake queues the host DPC and the claim strategy uses the library brake. Keep both paths and the host admission predicates. Native MSI uses the NT 6+ connection path. INTx uses the line ISR and the separate automatic line-to-poll path, with no mode-4 judge. (W `src/wdm/rdcu_hcd_msg4.c:329`, `src/wdm/rdcu_hcd_msg4.c:372`, `src/wdm/rdcu_hcd_msg4.c:636`, `src/wdm/rdcu_hcd_msg4.c:649`, `src/wdm/rdcu_hcd_msgnt.c:246`, `src/wdm/rdcu_hcd_msi86.c:735`, `src/wdm/rdcu_hcd_ctl.c:3687`. C `src/xhci/xhci_poller.c:677`, `src/xhci/xhci_poller.c:813`.)

## 4. Test build injections (1527, 1558)

Only XHCI_FLAVOUR_QEMU enables driver test code/state/services/reader strings; XHCI_HOST_TEST may enable pure suites, never release images. Existing `xhci_inj.c` is already core. No HcdInj definition exists in the current off unit; record 0078 adds five interim off hooks, retired here when actual consumers convert.

| What moves | From (`W:src/wdm/rdcu_hcd_inj.c`, function stems/ranges) | To (C core unit) | What stays (Windows) |
|---|---|---|---|
| C/M register/status/hold/containment/endpoint answers | HcdInj IsrDrop/StartHeld/StartRelease/ContainNoProof/PortscRead/PortscWrite/Usbsts/HealthUsbsts/EventSwallow/EventTake/EventDone/Doorbell/EpState/Withholds/Ep0Doorbell/PciCommand 163-573 | `src/xhci/xhci_testctl.c`/`.h` | QueueDrain DPC bookkeeping; Ep0 client binding -> neutral service; delete PORTSC/doorbell high-IRQL bypass, no GetIrql service |
| C retry/reset/configuration answers | hcdInj IrqArm/Clear/RetryArm; HcdInj RetryFailNow/RetryRunEnd/RetryOnes/RetryPortsc/RetryHeld/RecoverEarlyTake/DecodeAnswer/SweepBreak/CmdRingReset/ResetWritten/ResetAnswer/ClearHalt/SetInterface/EnumDesc/RecycleConfigure 583-1056 | same | existing production retry/config ownership; no system-time stamp |
| C/M FIFO/rendezvous/start/hardware/command work | QueueTake/QueueRelease/Rendezvous/SelectConfigure/StaleArm/RaceRing/RestartRace/RepairRace/Start/Running/PickPort/PortEvent/Hardware/Send/OwnCommand/Deliver/Ring/Abandon/CtxDequeue/Stop/HeldRing/HeldSecond/RetrySurvives/Command 1061-1981 (existing hcdInj/HcdInj linkage retained internally) | same | Start's registry/reader events/thread; actual power admission at Work boundary, not stale boolean; remove moved Hardware's inner gate |
| C/M endpoint/bulk work | Pick/PipeFire/Service/BulkPipe/BulkRing/BulkKick/BulkRelease/BulkAbandon/BulkGiveUp/InTd/TdOf/BulkLoseEvent/ArmBulk/BulkHead/BulkSetDequeue/BulkStop/BulkFire/ArmEndpoint/DisarmEndpoint 1986-2942 | same | Pick/ArmBulk presentation lookup -> neutral ClientPresent; no PDO pointer; transfer faults are not BOT transport logic |
| M milestone/live dispatch | StreamApply/StreamStart/PswStep/Fire/TakeValue/Poll 2951-3354 | same | milestone reader paths/fallback and platform switchover; Fire sends QSTOP to host; remove expiry's inner gate |
| C/M hang/command work | HangPlace/HangCommand/HangSubmitted/CmdDoorbell/CmdAbortWritten/HangLate/WaitLook/HangPortGone 3536-3848 | same | CmdDoorbell QSTOP trigger/QTEST/idle event via CommandHeld, ONLY on withholding |
| W reader/QSTOP exercise | ReaderNow/ReaderExit/Reader/ReaderStart/ReaderStop 3363-3525; QsStart/QsArm/QsEndNoteLocked/Exercise/RealEnter/RealLeave 3870-4114 | none | complete real-request/PnP event/route/thread lifecycle; QsStart/Arm are W, not mixed |

The guarded core record owns generic fault/FIFO/dedup/IRQ/endpoint/event/hang/target/retry/reset/rendezvous state, allocated with controller before feed/hooks, valid through final joined producer/hook/work; move each lock-protected subrecord whole. Windows owns physical independent test leaf, reader/QSTOP and power/lifecycle admission. InjDev compared only under slot lifetime; departure/rebuild invalidates same tokens/addresses, never dereference stale dev. Reset stamp becomes wrapping RdcuSvcClockMs AND removes division by 10000; preserve arg*10 ms, CNR/HCRST and forever. FIFO eight, overflow drops oldest/counts; successful changed reads only, failed reads never erase dedup. First admission ten tolerance ticks, max eight consumed per pass; release search takes other-sequence 23/0 and discards matching prefix without firing. Deliver resets the notification, publishes under the leaf, kicks deferred work, waits unlocked for up to one second and withdraws only an event still pending at the bound. The QEMU-only delivery wait ignores controller cancellation, as the original Windows wait did. A posted event can still be taken by an admitted deferred drain while work is joining. The Windows provider uses the nonalertable notification wait. The off provider polls acknowledgement with bounded RdcuSvcSleep slices. Neither provider reenters Work. Rendezvous <=600*100 ms, preserves unrelated queued values on timeout.

All following typed declarations are QEMU-only in `rdcuxhc.h`. `ctl`/`dev` live and matching; borrowed buffers/scalars, never retained. Wrong-core query returns false/zero, void entries do nothing. Every QEMU test host supplies the leaf and notice services, including a real independent leaf. The off unit supplies the polled delivery wait and the paced turn. Non-QEMU hosts see no references.

| Name | Signature | Context and IRQL on Windows | Locks held/taken | Lifetime/result |
|---|---|---|---|---|
| (b) Start | `RDCU_STATUS RdcuXhciTestStart(RDCU_CTL *ctl, const RDCU_XHCI_TEST_START *in)` | exclusive lifecycle work/PASSIVE before feeds/hooks | none | copied `{RDCU_U32 Size,InjectFound,InjectValue,StartHoldMs;}`; PARAM null/short, REFUSED other core, else OK; cap existing hold 3000; old producers joined/excluded first |
| (b) Feed | `void RdcuXhciTestFeed(RDCU_CTL *ctl, RDCU_U32 value)` | new test-producer context outside entries/PASSIVE on Windows reader; nonwaiting, may overlap Work | no lock; leaf internally, WakeWork after unlock | copies/dedups/enqueues only; cannot overlap old epoch after Start |
| (b) lock-free queries | `RDCU_BOOL RdcuXhciTestDropDelivery(RDCU_CTL *ctl)`; `RDCU_BOOL RdcuXhciTestStartHeld(RDCU_CTL *ctl)` | Drop interrupt; Held any; Windows any applicable IRQL | none, atomics only | Drop consumes/counts armed delivery once; Held portable deadline snapshot |
| (b) Milestones | `void RdcuXhciTestStreamStart(RDCU_CTL *ctl, RDCU_BOOL found, RDCU_U32 value)`; `RDCU_U32 RdcuXhciTestPswStep(RDCU_CTL *ctl, RDCU_BOOL found, RDCU_U32 value)` | work/PASSIVE, nonwaiting | none on entry; atomic/leaf as needed, log outside leaf | Stream applies found fault 21 once, else unchanged; Psw returns found 2C arg else 0, never switchover itself |
| (a) leaf | `RDCU_TOKEN RdcuSvcXhciTestLock(RDCU_HOST *host)`; `void RdcuSvcXhciTestUnlock(RDCU_HOST *host, RDCU_TOKEN token)` | deferred/work/test-producer, <=DISPATCH, spin only; never interrupt | matching independent leaf; nesting below | host creates before Start and keeps through last feed/hook/destruction; cannot fail |
| (a) rate | `void RdcuSvcXhciTestReadRate(RDCU_HOST *host, RDCU_BOOL fast)` | work/PASSIVE, nonwaiting | none | rendezvous entry/exit notice, Windows reader flag/wake; DOS no-op allowed |
| (a) binding | `RDCU_BOOL RdcuSvcXhciTestClientPresent(RDCU_HOST *host, RDCU_DEV *dev)` | deferred/work <=DISPATCH, nonwaiting | controller/leaf may be held, takes none | protected live binding, true accepted client, false absent; Windows stable HcdDevicePdoOf under lifetime hold; no object pointer |
| (a) host opcode | `RDCU_BOOL RdcuSvcXhciTestHostValue(RDCU_HOST *host, RDCU_U32 value)` | work/PASSIVE, nonwaiting, no reentry | none | QSTOP arming at FIFO position, true armed/false refused; DOS/off false; actual exercise later |
| (a) withheld command | `void RdcuSvcXhciTestCommandHeld(RDCU_HOST *host, RDCU_U32 slot, RDCU_U32 commandPA, RDCU_U32 tick)` | deferred/work, held/DISPATCH, nonwaiting | controller held, leaf released; callback may take leaf, never controller | exactly once ONLY when doorbell withheld, AFTER generic hang note; QSTOP trigger/route/event publication finishes before return; DOS/off no-op |
| (a) delivery wait | `void RdcuSvcXhciTestWaitDelivery(RDCU_HOST *host, RDCU_EVENT *event, const volatile RDCU_U32 *acked)` | work/PASSIVE | none held on entry | waits up to 1000 ms for the posted injection acknowledgement even if the controller is cancelled, with borrowed notification and acknowledgement pointers |
| (a) rendezvous turn | `void RdcuSvcXhciTestWaitTurn(RDCU_HOST *host)` | work/PASSIVE | none held on entry | paces one 100 ms turn even if the controller wait word is cancelled. Deferred and reader progress are permitted, with no recursive Work. |

At minor bump amend rdcuhost.h context vocabulary (39-66), lock order (72-78), controller/poll/staging allowed-call lists (867-894) and timer rule (902-918). Test-producer is nonwaiting host path outside controller entries, permitted Feed and interim Take/Release only, services leaf/unlock/WakeWork only; delays between completed calls do not become work context. Leaf is inside controller then poll OR staging (never both), or either alone, or alone; never reverse/recursive/interrupt; mutually unnested with timer. Controller allowed calls add leaf/CommandHeld/ClientPresent; poll/staging add leaf/ClientPresent, never CommandHeld. Inside leaf only bounded test state/atomics/ClockMs/ClientPresent and matching unlock; no log/ring lock/wait/store/other callback. Drop leaf before ring acquisition and revalidate captured identity. ContainNoProof's StageLock path is covered. QSTOP uses same physical leaf; a DOS test host supplies its own exclusion, never controller-lock recursion.

Internal hook contexts: register/reset/PORTSC deferred/work, controller optional except doorbell held; event/endpoint/command/retry answers retain caller's controller hold, no leaf on entry; interrupt uses only atomic Drop/Held. Narrow QEMU XhciReadPortsc/WritePortsc/WriteDoorbell to deferred/work; XhciIsr reads USBSTS/IMAN, no interrupt or IrqSync body reaches these three. Command/service/hardware/selection work starts unlocked, acquires controller then leaf as needed, releases before waits/logging; SweepBreak drops leaf before controller. Stall-only reset path never waits under lock.

| Work/gate order (W ctl 4594-4626) | Required cutover |
|---|---|
| Final T4 | retained Windows Exercise, gate enter, RdcuCtlWork internal test pre-pass Poll/Fire then admitted recovery rendezvous, normal pre-pass/work, gate leave. Unpowered pass may account FIFO/cancellation, never hardware/drain. Delete Hardware AND expiry inner gates on ALL exits; do not reenter bounded gate from core. Work exclusion supplies power/mapping lifetime. Fire now arms QSTOP after Exercise, accepted one-pass delay; Windows test must cover it. |
| Cancellation before a <=60 s gate-held rendezvous | Maintain QEMU standing route mask AND latched raises under controller lock even when IsolationApplies=0: observe raise before current early return, clear standing only, rendezvous entry clears latch only; every turn checks both. Stop raises STOP before thread join, removal REMOVE before I/O drain, power POWER before gate, direct leave DIRECT, shutdown SHUT. |
| Other concurrent gate waiters | Bracket hcdD0Finish success/refusal (power 676/689) with POWER; direct return-to-D0 (773) with DIRECT too. Count same-route QEMU POWER/DIRECT holders under controller lock, initialize before routes, decrement own bracket on every exit AFTER gate leave; last holder alone clears bit, storage through joined waiter. Existing raises/clears convert to same brackets. Start/reset/pnp gate takes are excluded by old-thread join/new-start serialization. |
| Door snapshot | HcdPowerGateTry (door 2296-2310) times out to busy memory-only answer, never registers or release of unowned gate; no cancellation bracket needed. Re-audit all gate callers: each new concurrent waiter raises route BEFORE wait or has explicit lifecycle exclusion. Bounded wait exhaustion is not exclusion. |

Settings transport unchanged: start Inject/StartHold -> TestStart; StreamStart controller then existing NT machine fallback -> TestStreamStart at same milestone; Psw 2C same fallback -> TestPswStep; live NT machine/9x controller successful reads -> Feed; ThreadRefReader stays host-only. Reader cadence normal 1000 ms/fast 100 ms, failure/yield/join/reference policy unchanged. Core holds no registry names. No setting/range/default/encoding/path/INF or external diagnostic text change, except stated wrapping-clock resolution and accepted QSTOP pass placement.

| Piece | DOS | Why |
|---|---|---|
| Generic trigger/FIFO/reset/hold/retry/config/register/command/ring faults | AS IS with polled progress | existing clocks/events/Kick, no reader thread; test host must supply leaf services |
| Endpoint/bulk target matching | NEEDS HOST SERVICE RdcuSvcXhciTestClientPresent | own accepted binding |
| Rendezvous/rate/host-opcode notices | NEEDS HOST SERVICE RdcuSvcXhciTestReadRate / HostValue / CommandHeld | no-op/false except own producer; feed during wait pump, never recursive Work |
| Lose-interrupt proof | NEEDS interrupt delivery (RdcuCtlInterrupt); none on wholly polled host | polled host cannot demonstrate lost interrupt |
| Reader, guards, QSTOP/real request/events and Windows gate | WINDOWS-ONLY | host lifetime/admission; DOS supplies serialized work |

| Buildable pair | Core and Windows change together |
|---|---|
| T1 | Add guarded unit/header/build inputs, declarations/context/leaf rules/minor and ALL mandatory providers; move FIFO/start, forward reader; old hook subrecords stay host-owned. Pin; supply interim Take/Release below to sole old host consumer. |
| T2 | Move register/reset/retry/containment/start-hold drain; delete corresponding host bodies and 0078's five interim off hooks ResetAnswer/SweepBreak/RetryPortsc/RetryHeld/RetryOnes (a), convert callers, gates/accessor comments, pin. |
| T3 | Move endpoint/bulk/ring/races/command/hang and their event delivery with client and withheld callbacks, portable waits/clocks, 0080/0081 normalized seams; delete bodies/state, update lists/pin, no second executor. |
| T4 | Move Poll/Fire/recovery rendezvous/stream argument decode into gated pre-pass; finish cancellation brackets and delete inner gates/temporary entries; retain reader/QSTOP only, regenerate surfaces/lists/pin. |

Interim QEMU part declarations: `RDCU_BOOL RdcuXhciTestTake(RDCU_CTL *ctl, RDCU_U32 *remaining, RDCU_U32 *value)` and `RDCU_BOOL RdcuXhciTestRelease(RDCU_CTL *ctl, RDCU_U32 seq, RDCU_U32 *value)`; test-producer context on controller thread outside entries, unlocked/nonwaiting, leaf internally, live borrowed outputs. Take's per-pass budget starts 8 and decrements for each popped value, refuses another pop at zero, and preserves ten-tick admission; Release consumes matching prefix only. `void RdcuXhciTestExpire(RDCU_CTL *ctl)` is work/lifecycle context/no contract lock, admitted drain, host MUST acquire power gate around call in T2-T3 even though old Poll is otherwise outside gate. Remove Take/Release/Expire at T4, with sole consumer converted. Every pair moves a whole protected subrecord, lists/providers/builds together.

### T1 implementation against the current tree

T1 uses contract 0.36 on its branch. It owns the trigger's start epoch,
FIFO, first admission and loss count. Windows still initializes the other
test subrecords. In particular the start-hold arm, query, release and
expired drain remain one Windows subrecord through T1. Windows reads the
hold after the latch note as before. T1 reserves StartHoldMs in the typed
packet and passes zero. T2 begins interpreting it when the hold owner
moves. T2 also supplies the hold/delivery entries, and T4 supplies the
stream and port-switch entries.

Windows' old poll charged the eight-value budget for every popped reading,
including matching sequences and unknown commands. T1 Take keeps that
charge and returns only a dispatchable value. A call can spend several
slots before it returns, so Windows calls until false. The serialized
interim consumer may publish unknown and overflow diagnostics under the
controller lock after dropping the leaf. The producer still calls only
the leaf pair and WakeWork. Release consumes the selected sequence itself,
so Windows keeps no copy of the trigger. A tolerance value below the start
sample opens admission as before, including a clock wrap or reset.

The Windows QSTOP provider is used from the existing withheld-command
hook in T1. It publishes after the generic hang note with the controller
lock continuously held. The QSTOP state, route and event remain Windows
owned. The reader rate provider kicks only on entry to fast mode. T1 has
no dependency on the 0080 or 0083 interfaces.

### T2 implementation against the current tree

The event swallow, take and completion hooks share the same endpoint
event and command-hang state as the T3 engine. They move with those
subrecords in T3, along with endpoint doorbell withholding and the
command-ring invalidation. T2's reset hook calls the retained Windows
hang invalidation before arming the portable slow-reset deadline.
The Windows dispatch and hardware selection in T2-T3 use guarded Arm,
Clear and Pass entries. They and Expired retire when their Windows
callers move to the core pre-pass. The typed start reads both settings before
the core latches them and still logs latch before hold.

The interim Windows expiry checks eligibility before waiting and calls
Expire only after actual gate acquisition. At the wait bound the caller
counts the deferral and leaves the expiry pending for the next pass.
The core rechecks after the wait, since normal command progress may
have released the hold. This deliberately fixes the test build's
unowned drain and release path. The release flavours compile no part
of the change. The host test exercises the exhausted wait, followed by
the next pass acquiring, expiring and releasing once.

### T3 implementation against the current tree

Endpoint and command hooks call the core engine directly. The suspend
path still in Windows calls the interim TestEpState entry, which returns
the observed register answer for an invalid handle. Record 0083 can call
the internal endpoint-state hook after the suspend path moves. The
Windows poll dispatch uses the interim TestArmWork entry until T4. The
stream injection uses the existing raw command and QEMU resync seams.
Raw command submission preserves the injection's ownership mark and
suppresses normal resync until the injection has read its own result.

The QEMU-only delivery service preserves the original one-second
nonalertable Windows wait. Work resets the notification and posts under
the test leaf, then kicks and waits with all locks released. Deferred
work can still take the injection after cancellation. The core withdraws
a still-pending event when the wait returns. Windows keeps its
notification primitive and DPC admission. The off unit waits using
short sleep steps and the core's acknowledgement word.

### T4 implementation against the current tree

Windows runs Exercise before the gated Work call. The test Work
admission uses the existing bounded event wait and calls Work or
releases the gate only after confirmed acquisition. A miss at the
bound counts a declined pass under qemu.inj.work.deferred. The FIFO
and the start-hold drain stay pending for the next admitted pass.
The core counts drops and dispatches values while unpowered. It
refuses a hardware fault or synthetic controller event and leaves
expiry and a recovery hold pending until power is admitted.

The pre-pass runs before hardware owed by cancels and the normal
controller pre-pass. Work reads cancellation again after injection
dispatch and any rendezvous so that a stop or removal that arrived
during the hold takes its ordinary exit. The QEMU standing mask and
the latch are published under the controller lock, including with
isolation off. The object starts with zero route counts. A new
trigger epoch resets the rendezvous arm and keeps the route state of
actual gate waiters. Recovery clears only the latch before entering
its hold, checks the standing and latched routes at each turn, and
also respects the contract's host cancellation word. The recycle and
cancel points keep their existing release and timeout behavior.

Windows keeps the original nonalertable 100 ms delay via the test
flavour's turn service. The off provider uses the contract clock and
sleep with a brief stall if sleep answers cancelled. An unexpired
turn never degenerates into a busy sequence of 600 cancelled sleeps
that bypasses the reader's cadence. On both milestone reads the host
still owns the registry path and whether the NT fallback is read.
The core owns the matching argument, publication and notes.

The D0 finish's success and refusal branches and both directions of
direct power bracket their gate. The existing suspend and direct
leave routes use the same counted brackets. Stop raises before its
thread join, removal before outstanding I/O drains, and shutdown
and mode 4 query-stop before taking the gate. A mode 4 cancel that
takes the gate already has its successful query's standing route.
Mode 4 release and the stop gate follow the worker join, while the
reset and contract start gates precede the new worker. The PnP
start's poller grant can run after the new worker starts, so it has
a QEMU POWER bracket too. The timed door snapshot retains its
existing memory-only busy path on gate timeout.

T4 retires the interim Take, Release, Expired, Expire, Pass, Arm,
Clear and ArmWork entries. The command path releases the start hold
internally. After record 0083 the suspend executor reads the endpoint
answer directly in the core. Record 0080 owns stream grants and
configuration work; the test engine uses the core stream resync and
raw command paths.

The standalone 9x Own host supplies the existing request-idle and retry
facts services for this integrated core. It submits directly to the core
queues and answers the retry facts from its polled controller lifetime.
Its retry clock converts the existing PIT and system-time samples to
record 0078's units from a wrap count and the low millisecond word,
sampled together with interrupts masked.
The Own clock suite checks the conversion and the standalone build links
against the integrated core.

Retire generic-only XhciInj (b) and InjOwnCmd/InjRvLeave/ring/slot/pipe/retry (c) accesses only after host consumers end; keep Qs helpers, encoding/reader helpers and CmdWaitLeave/Left/IsolationApplies used by QSTOP. Internalizing an injection use does not remove a shared helper row still used by another feature.

Checks: existing pure `test_inj` plus new `tests/host/test_xhci_testctl.c`, fakehost/adapter tests and Windows reader/QSTOP tests exercise ACTUAL moved bodies: eight-slot overflow/dedup/read failure, ten-tick/eight-value budget, release prefix/timeout, event ack/withdraw race, all generic hooks, wrap/forever reset, stale slot/ring token, start expiry at tolerance 0, deferred polled progress and missing/duplicate provider links. Altered nested Hardware/Expire gate, Expire outside gate, IRQ reaching PORTSC/doorbell, controller/leaf recursion, timer/leaf nesting, lost route with isolation off, transient route, two same-route waiters or feed across epoch must fail. Test concurrent stop/removal/power/direct/shutdown and door timeout cancellation; QSTOP next-pass arm/Exercise, held-only callback once, hang-note-before-qstop.trigger. Release surface/import/string scan must show no test code/state/provider/reader strings; run all test-flavour links and altered-copy oracles, not pure vectors alone.

## 5. rdcuehci.sys pure helpers (1559)

| What moves | From (W file:function, lines) | To (C core unit) | What stays (Windows) |
|---|---|---|---|
| C: clock arithmetic/type | `src/wdm/ehci/rdcu_ehci_pure.c:RdcuEhciClockInit/At` 62-86, `Step` 1962-1965, header 69-84 | `src/common/rdcuclock.c`/`.h` | KeTickCount/KeQueryTimeIncrement, TimeLock wrapper `rdcu_ehci_os.c` 480-501 |
| C: window decode | `rdcu_ehci_pure.c:RdcuEhciHcWindow` 1217-1238 | `src/common/rdcuhcwin.c`/`.h` | owned table/port gate/resource pick/discovery, class->type, Windows power restore |
| W: divergent strings/settings, NO consolidation here | `rdcu_ehci_pure.c` 1969-2000, 2018-2074 versus `src/wdm/rdcu_wsvc_pure.c` 50-80, 96-154 | none | separate Windows follow-up preserving/deciding differences and converting every caller |

No new contract service/part entry or list (a)/(b)/(c) change for these helpers; private shared-layer headers using existing contract scalar/window/class types. Use RDCU_U32 in the following declarations, not host ULONG aliases.

| Name | Signature | Context and IRQL on Windows | Locks held/taken | Lifetime/result |
|---|---|---|---|---|
| clock init | `int RdcuClockInit(RDCU_CLOCK *clock, RDCU_U32 tick, RDCU_U32 increment)` | pure any/any, never waits/calls services | none taken; exclusive before publication/reinit after readers stop | `{RDCU_U32 LastTick,Increment,Ms,Frac;}`; 0 increment ->100000; >4294957 returns 0 unchanged; else initialize and return 1 |
| clock at | `RDCU_U32 RdcuClockAt(RDCU_CLOCK *clock, RDCU_U32 tick)` | pure any/any, never waits/services | caller serializes mutable At, excludes init | initialized live clock, modulo tick delta, chunks<=1000, carry/10000 ms, frac<10000; returns wrapping Ms |
| resolution | `RDCU_U32 RdcuClockStep(const RDCU_CLOCK *clock)` | pure any/any, never waits/services | none, may run concurrently with At | only reads immutable Increment; `(Increment+9999)/10000`; init excluded through last reader |
| decode | `RDCU_U32 RdcuHcWindow(RDCU_U32 classReg, RDCU_U32 bar0, RDCU_U32 bar4, RDCU_U32 *start)` | pure any/any, never waits/services | none; output caller-exclusive | raw class DWORD at 08h, BAR0 at 10h/BAR4 at 20h; nonnull output zero first; UHCI IO if bit0 and masked FFE0 nonzero; OHCI/EHCI memory if !bit0 and masked FFFFFFF0 nonzero; else NONE; retain nothing |

**Corrected bound:** chunk*increment fitting is insufficient when Frac is added. For 1000-tick chunks with Frac<=9999, max increment 4294957 prevents overflow. Old increment 4294966 and ticks 0->2->1002 leave Frac=9932 before overflow. Host checks init failure before publication. Preserve controller->TimeLock, never reverse; At wrapper samples under TimeLock; Step resolution/wait readers remain lock-free.

The window move preserves observed behavior, not a claim that BAR attributes are zero: OHCI FEBF1008 -> FEBF1000, UHCI C05D -> C040. Memory low four bits are attributes excluded from address; generic IO BAR attributes differ from UHCI's 16-bit/32-byte-aligned FFE0 mask. No sizing/64-bit discovery is added. For E2, the specifications were read before code: Intel UHCI Design Guide
revision 1.1 sections 2.2.1-2.2.2, page 19 (class and USBBASE at 20h,
address bits 15:5); OpenHCI release 1.0a Appendix A, tables A-1/A-3/A-4,
pages 138-140 (class and BAR_OHCI at 10h); Intel EHCI revision 1.0
sections 2.1.2-2.1.3, page 9 (class and USBBASE at 10h); PCI Local Bus
revision 2.3 section 6.2.5.1, figures 6-5/6-6, pages 205-206 (memory
bits 3:0 are attributes, I/O bit 0 is the space indicator). These define
the register locations and encodings; this move preserves the existing
masks even for input attributes not prescribed for that controller.
The rdc-usb-windows sources for E1 and E2 are recorded by path, SHA-256
and Git blob ID in [range-sources.tsv](../provenance/range-sources.tsv).

The specifications were read at
https://stuff.mit.edu/afs/sipb/contrib/doc/specs/protocol/usb/UHCI11D.PDF,
https://dl.xkwy2018.com/downloads/documents/open_hci_1.pdf,
https://www.intel.ca/content/dam/www/public/us/en/documents/technical-specifications/ehci-specification-for-usb.pdf
and https://fricas.org/~p-wyk4/so/pci23.pdf. No specification artifact is
tracked.

Strings are not equivalent: EHCI three-argument LangPick falls back 0409, shared two-argument version invalid->0; EHCI StringAscii maps punctuation/substitutions/trims/clears failure and returns Boolean, shared copies low bytes and returns length/-1. ReadText still passes three arguments. StartSettings maps registry rows/logging and SMBus override; SettingsMake consumes already indexed values/states. Windows follow-up must preserve or separately decide these behaviors, adapt all callers/mappings/symbols, test invalid/truncated descriptors, punctuation/unsupported/trim/failure output, fallback, logging defaults/states and SMBus overrides. No drop-in replacement/deletion is authorized here. No setting name/range/default/INF change.

| Piece | DOS | Why |
|---|---|---|
| Clock accumulator | AS IS over suitable count | fixed-period increasing modulo-2^32 count, sample before full wrap; host resolution <=16 ms rounded up and progress with interrupts disabled. Direct 18.2 Hz BIOS ticks (~55 ms) do not conform; accumulator alone proves no clock-source conformance. Source conformance to RdcuSvcClockMs's interrupts-off rule belongs to the host and is unchanged by this move; the Windows KeTickCount source remains an open host question, outside this move. |
| Window decode | AS IS | raw PCI class/BAR integers, no host resources |
| Kernel clock/owned table/port gate/resource find/pick and divergent helpers | WINDOWS-ONLY | kernel/PnP/presentation/registry policy |

| Buildable pair | Core and Windows change together |
|---|---|
| E1 | Add clock unit/header/build/staging/tests; Windows ehci/core.commit pin, sources/staging/host-suite links, convert static Clock, init failure, At/Step callers including waits/resolution and tests BEFORE deleting old type/API/body; run remaining test_ehci. |
| E2 | Add decode unit/header/build/tests and ehci pin/link/staging changes; convert HcIsOwned and actual FindHc->FindWalk->HcIsOwned->decode chain. PortInWindow uses supplied rows, does not call decode. Convert ALL RDCU_EHCI_WIN_* consumers: OwnedAddKind/FindController/HeaderCheckKind/HeaderBar/PickWindow/WindowType/PortInWindow, pnp 678/859/898/2334-2344/2427 and tests/comments; then remove old names, run remaining test_ehci. |

Checks: new `tests/host/test_clock.c` and `test_hcwin.c`, retarget W `test_ehci` clock/window vectors and keep discovery integration. Clock: fractional carry/unchanged tick/zero fallback/1000 and 1001/multiple chunks/tick and ms wrap, max increment with nonzero carry, reject 4294958 unchanged and old failure example; increment 160000 gives 16 ms, 160001 gives 17 (arithmetic valid but host must reject resolution). Source must separately prove interrupts-disabled advancement; cannot detect a missed full wrap. Altered signed delta/lost carry/unsafe bound/mutable Step must fail. Decode: three classes/revision/unknown/xHCI/type/zero/masked-zero and two attribute examples; wrong BAR/mask/kind fails. Helpers were written new in Windows, no fictitious xHCI98 ranges: preserve origin/notices and record provenance. Additionally build rdcuehci release/qemu with `scripts/build-ehci.ps1 -CoreDir <core>` (x86 only), unchanged imports, besides lane's four xHCI images. No rdcuehci amd64 or Windows object-identity claim. In the final guest run after E1/E2 and final pins, require rdcuehci.sys emulator readings on 98 SE and 2000 for discovery/enumeration and storage write/read compare, exercising the moved clock/window helpers; build/imports/test_ehci alone do not close E validation. The lane still requires 7 x64 with rdcuxhci.sys; no rdcuehci.sys reading is required there because its build is x86-only, and its INF deliberately excludes Vista and later even on x86 (W src/wdm/ehci/sources and scripts/build-ehci.ps1, INF gate). This does not add an amd64 EHCI image or change supported systems. Follow-up: wt/split211-c82eh must carry this E1/E2 validation requirement into the final lane run and record the readings; wt/split211-c82qk and wt/split211-c82m4 need no step changes from these corrections.

## 6. Shared rules

| Rule | Required implementation/evidence |
|---|---|
| One owner, one minor | Every pair introduces core unit/header/build registration, deletes moved Windows body/converts all callers, supplies providers and reconciles declarations/off definitions/(a)/(b)/(c) and exact Windows core pin TOGETHER, as record 0050 pair 2. A protected subrecord never has two owners/executors. First header pair takes next minor once; later pairs use it. All linking hosts/fakes/version assertions updated, no delayed boundary repair. Each step a separately revertable commit pair. |
| Order | Q1-Q4 after poller; R1 after BOT/queue/staging and alongside selective suspend; M1-M2 after those prerequisites; T1-T4 last, using 0078/0080/0081 normalized seams, not re-moving their owners. E1/E2 independent. Lock risks are normative at each feature's table; no host wait under controller/timer/leaf, serial before controller before inner lock. |
| Part rows | Remove only at last HOST use, never by prefix. Keep door/counter/shutdown-stat/ResumeKeep and QSTOP consumers, host message predicates and host retry facts. New private core facts have no host field-path substitution. Regenerate all flavours' surface/state inventories per pair and run Windows check-surface plus core rules/link checks. |
| Arrived ranges | `scripts/arrival/hcd-ranges.json` maps ranges from xHCI98 3.6.0.0. The source file fingerprints are in `docs/provenance/range-sources.tsv`. Partition source hcd_quirk/log/ctl/power/enum/msg4/inj and hcd.h declarations/state where arrived, plus original xhci_msg4.c/.h neutral partition; every ORIGINAL source line core or host exactly once. Record range and edit fingerprints from the source snapshot. Retire affected whole-file rows/plans, reconcile permitted regions/field paths/deletions; new code/headers as new_files or pinned insertions with reason, not invented arrived ranges. Windows retained files compare source less moved ranges; no broad exemption. |
| Per-pair provenance | Run the core's `scripts/refresh-arrival-sha.ps1 -Check` against the tracked manifests (record 0087) and verify the Windows side in its repository. Keep the approved adaptations and range records current. |
| Host builds/checks | Core host suites MSVC 6.0 and Open Watcom 2, including all test_xhci_adapt* and feature seam/altered-copy tests, zero failures; contract link, `scripts/build-usb.ps1`, suite coverage/rules/list/text checks. Windows remaining host suites, settings/path/default/INF/text and surface checks per step; four rdcuxhci images x86/amd64 x release/qemu with imports unchanged against previous pair. Include pinned function-driver builds compiling xHCI. The DOS and USB-boot VxD consumer builds belong to release 2. E pairs additionally build both x86 rdcuehci images/import gates. |
| Object scope for E pairs | Additionally require `python scripts/objcompare.py --base-rev <previous-core> --leave-out rdcuclock,rdcuhcwin` compares unaffected CORE units only (E1 excludes only rdcuclock); record exclusions. Compare moved bodies to preceding Windows source with only named type/name substitutions and clock bound guard; record caller/build deltas. Changed/new units and Windows images are not claimed identical. |
| Final guests ONCE | No per-move or per-batch guest run. After all thirteen moves/final pins, lane split regression set: QEMU 98 SE, ME, 2000, XP, 7 x64, 10 x64; storage write/read compare, HID, unplug during write, injected failure/recovery, suspend/resume where rig supports, plus lane x98issues legs. Include clean/changed/removed/busy-storage/non-storage-BUSY/wake-armed resume cases. 7 x64 uses rdcuxhci. Include section 5's rdcuehci.sys readings on 98 SE and 2000 in this same final run after E1/E2 and final pins. Record each emulator reading and only observed legs. Regression stops further merges until fixed. |

The Windows 95 OSR2 and Windows NT 4.0 WinWDM guest legs belong to release 2 (roadmap question 1569). The USB-boot xHCI reading belongs to release 2 (questions 1569 and 1570, task 2.12).

## 7. Questions

1520. **Reader handoff** (1). (a) Raw found/value part handoff, match then stream consumer/hook; (b) extend typed settings preserving external names/defaults. **Recommended: (a)**: preserves pre-start and identity-dependent order without table expansion. Decided under the maintainers' standing instruction, not the maintainers' own choice; [an independent review] agreeing: (a).

1521. **Pre-delivery attempt** (1). (a) Early core decision, single host identity cache, final nine-word capture at second reset and counters reset once before delivery; (b) maintain authoritative copied keep at every accounting mutation. **Recommended: (a)**: captures final refusal/connection outcomes without redundant counter copy or stale restart state. Decided under the maintainers' standing instruction, not the maintainers' own choice; [an independent review] agreeing: (a).

1522. **Publication and flush** (1). (a) Six ordered host append positions, full-acceptance sink probe, bounded unlocked emission and concrete result/busy guard; (b) publish separate host/core blocks with a newly defined ordering. **Recommended: (a)**: preserves existing byte sequence, cursor and shutdown accounting with explicit host interaction. Decided under the maintainers' standing instruction, not the maintainers' own choice; [an independent review] agreeing: (a).

1523. **Register permission** (1). (a) Adapter alone owns mapping/started, explicit part power ownership and default contract-only suspend revocation; (b) redesign every host's power obligation in the main contract. **Recommended: (a)**: keeps Windows shutdown-after-halt writes and contract-only suspended NOT_D0 while forbidding access after actual power loss. Decided under the maintainers' standing instruction, not the maintainers' own choice; [an independent review] agreeing: (a).

1524. **Door** (1). (a) Keep Windows door and its existing direct single-hold snapshot; (b) separately convert its wire formatter to exports with a new consistency design. **Recommended: (a)**: no controller body remains there to move; EP0 already uses contract transfers. Decided under the maintainers' standing instruction, not the maintainers' own choice; [an independent review] agreeing: (a).

1525. **Mode-4 partition** (3). (a) Neutral helper/judge function/type partition, Windows decoder/gates/serialization retained; (b) first design neutral replacements for those Windows formats/policies. **Recommended: (a)**: DDK-free Windows layout/time/status is still Windows-specific, DOS needs none of it. Decided under the maintainers' standing instruction, not the maintainers' own choice; [an independent review] agreeing: (a).

1526. **Watchdog state and notifications** (3). (a) Private core judge/gen/baseline/look latch, locked reset plus unlocked wrapper and consume/snapshot entries; host StrayRun/connection facts stay host-owned; (b) keep judge storage host-owned and pass a complete neutral state each call. **Recommended: (a)**: one state owner, atomic NoOp and look consumption, unchanged backstop generation and message lifetime. Decided under the maintainers' standing instruction, not the maintainers' own choice; [an independent review] agreeing: (a).

1527. **Generic test seam** (4). (a) Guarded typed producer/feed/leaf/client/host-opcode seam, Windows reader/QSTOP retained; (b) serialized test scripts with generic orchestration retained per host. **Recommended: (a)**: DOS can exercise the actual core faults with polled progress; no OS object/IRQL query enters core and release images carry none. Decided under the maintainers' standing instruction, not the maintainers' own choice; [an independent review] agreeing: (a).

1556. **Client observation** (2). (a) Work-only three-bit snapshot service, same lookup lifetime as current walk, no reservation; (b) pass normalized client snapshot as typed work-entry input. **Recommended: (a)**: both keep consumers query at their existing observation point without aging input across work scheduling. Decided under the maintainers' standing instruction, not the maintainers' own choice; [an independent review] agreeing: (a).

1557. **Client snapshot ownership** (2). (a) Current bounded host walk and distinct BOT/suspend proofs; (b) synchronized host-maintained normalized cache with a defined freshness rule. **Recommended: (a)**: preserves siblings/wake/URB behavior without cache updates at every host transition; neither choice moves PDO state into core or promises lasting stability. Decided under the maintainers' standing instruction, not the maintainers' own choice; [an independent review] agreeing: (a).

1558. **Test execution and gate** (4). (a) Gated internal Work pre-pass, delete inner gates, route cancellation/counting and accepted next-pass QSTOP exercise; (b) add a separate serialized portable test work entry with equivalent admission/cancellation. **Recommended: (a)**: one executor and actual power lifetime, no nested bounded gate or outside-work drain. Decided under the maintainers' standing instruction, not the maintainers' own choice; [an independent review] agreeing: (a).

1559. **Shared arithmetic helpers** (5). (a) Two common pure units, checked clock increment bound, existing window masks, complete consumer/test cutover and separate divergent Windows follow-up; (b) retain both computations in Windows and implement separate DOS copies. **Recommended: (a)**: shares real portable logic with explicit clock-source limits, without conflating different string/settings behavior or claiming Windows object identity. Decided under the maintainers' standing instruction, not the maintainers' own choice; [an independent review] agreeing: (a).
