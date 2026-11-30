# 0079: the Bulk-Only machine's observers and resume orchestration move into the core (contract 0.28)

Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). Written before its code; nothing is built and nothing was run for it. Its questions 1536 to 1542 are decided under the maintainers' standing instruction, each by its recommended option, not the maintainers' own choice; [an independent review] agreeing with each. The words in brackets stand in for a name in the instruction as given. Question 1543 is unused.

**What asks for it.** rdc-usb-windows's question 1910, the maintainers' decision ("we should move"; "better now than later"): task 2.11's remainder is release 1; each of the thirteen features of windows record 0060 section 5.1 moves into this repository by a record of its own (this repository's question 1195). This record takes the Bulk-Only machine's remaining orchestration, not Windows' boot-storage policy. The point is that rdc-usb-dos (release 2), a monolithic driver combining the cores, reuses the logic. The moved logic carries no Windows assumption: no IRQL, IRP, PnP or power request, MDL, DMA adapter, registry, system time, kernel thread or NTSTATUS. It reaches the host through the contract's services or the xHCI part alone; what is Windows' alone stays in rdc-usb-windows. The contract stays 0.x through release 2 (maintainers).

**Its numbers.** Record 0079; questions 1536-1543, of which 1543 is unused. The header changes take minor 0.28 at integration, following record 0076 at 0.26 and record 0078 at 0.27. This record was based on 0.25. No stable 1.x contract is implied.

**Its base.** rdc-usb-core `dev` at `a8ff0f37`, contract 0.25; rdc-usb-windows `dev` at `1d00e07d`. C means a core path, W a windows path below; coordinates are current source coordinates, not xHCI98 source coordinates. The inventories are read-only leads, not arrival range boundaries.

**What was read.** The core maintainers' guide; `docs/design/README.md`; records 0071-0073; `scripts/README.md` section "The shared lists' fragments" and existing index and question fragments; the lane plan and inventories A section 2, B sections 3-4 and C's selective-suspend dependencies. Windows record 0060 section 5 (lines 70-113) and its configuration cutover (245-283); windows record 0058 sections 1-4; W:`src/wdm/rdcu_hcd_bot.c` 1-903, `rdcu_hcd_ctl.c` 151-153, 850-887, 1193-1228, `rdcu_hcd_io.c` 761 and 1066, `rdcu_hcd_cfg.c` 1783-1895, `rdcu_hcd_pdo.c` 2286-2315; W:`rdcu_hcd_ustor.c` 339-410 (SystemRoot), with the remaining function inventory checked against inventory A and windows record 0058. Core: `src/include/rdcuhost.h` 98-99, 434-467, 870-924, 972-996, 1141-1158; `rdcuxhc.h` 25-60 and 150-172; C:`src/xhci/xhci_bot.h` 1-55 and `xhci_bot.c` 45-617; `xhci_adapt.c` 429-612, 2570-2595; `xhci_adapt_off.c` 380-440; `xhci_enumctl.c` 6401, 6697-6760; `xhci_xferio.c` 2339 and 2568. Lists (b) `scripts/rules/xhci-part-entries.txt` 95-111 and (c) `scripts/rules/xhci-part-state.txt` 85-102, 705 and 719; `scripts/arrival/hcd-ranges.json` source commit, source list and existing shared-state ranges. No pinned BOT source range is asserted by the current Windows coordinates.

## 1. What moves and what stays

The pure protocol machine is already C:`src/xhci/xhci_bot.c`: Init, Selected, PortReset, Submit, Complete, class requests, clear halt, capacity/sense/CBW/CSW parsers, Keepable, SameMedium and TurSense. It is reused, not copied into a second machine. The new orchestration unit is `src/xhci/xhci_botctl.c`, with `xhci_botctl.h`. Every W coordinate in this table is `src/wdm/rdcu_hcd_bot.c`.

| Function | Cut and destination |
|---|---|
| hcdBotBudgetStart 59-65 | C: tolerance-clock origin and limit in botctl. |
| hcdBotBudgetSpent 69-77 | C: maximum of tolerance elapsed and counted sleeps, saturating at the limit. |
| hcdBotSleep 81-97 | M: 84-87's Windows relative delay stays behind RdcuSvcSleep; 88-96's budget accounting moves. A cancelled sleep aborts the check, never counts an unelapsed minimum. |
| hcdBotSleepSwitch 101-104 | C: the two already resolved setting words. |
| hcdBotSleepOn 109-122 | M: Windows sleep-state comparisons 114-119 stay host; the mask test moves. |
| hcdBotMdlBytes 128-136 | W: mapping an MDL is the host's work. |
| hcdBotReqBytes 140-146 | W: interpreting the host request's buffer and MDL. |
| hcdBotXferBytes 152-158 | W: interpreting the host transfer object. |
| hcdBotXferBytesCopy 166-177 | W: staged/wide-map buffer access, including HcdXbufRead; copy its answer before unmapping. |
| hcdBotPipe 182-196 | C: match the selected bulk endpoints and direction. |
| hcdBotShape 206-267 | C: walk the standing configuration; one BOT interface, one bulk endpoint each way, no stream pipes. |
| HcdBotAdmitLocked 272-287 | M: latch invalidation 278 and machine submission 283 move into core admission; host buffer extraction 284-286 stays host. |
| HcdBotXferEnd 293-380 | M: 311, 313-321, 356-375 decode the host transfer, normalize its outcome and copy readable bytes; 324-348 and 378 move as machine observations. The MDL-flags diagnostic stays host. |
| HcdBotSlowEnd 386-465 | M: Windows event/status translation stays at the boundary; 397-464's configuration shape and machine transitions move. |
| HcdBotXferRetired 472-477 | C: armed/done words and event signalling, including when keep is off. |
| hcdBotPortCycleLocked 482-494 | C: root port cycle/re-presentation checks. |
| HcdBotFlags 499-517 | M: the host supplies a portable sleep class; 507-515's BOT flags and keepability move. |
| HcdBotLatch 523-545 | M: host request-idle facts at 530-531 become section 2's service; core idle, shape, cycle tests and atomic latch/capacity capture move. |
| hcdBotXfer 560-646 | C: scratch-backed internal transfer, bounds, poll/drain, retirement and timeout containment, with contract lock and sleep types. |
| hcdBotCommand 656-703 | C: CBW, optional data IN, CSW; tag and residue checks, usable length. |
| hcdBotMediumCheck 716-823 | C: TUR, sense, bounded attention/becoming-ready retries and capacity comparison. |
| HcdBotReopen 839-887 | M: delay becomes RdcuSvcSleep, uniqueness RdcuSvcSerialHold; host request checks 860-861 become the idle service. Unpause, SYNC, latch clearing and release move. |
| HcdBotRestore 893-903 | C: HcdCfgResumeReplay with HCD_REPLAY_HOLD, then the medium check. |

W:`src/wdm/rdcu_hcd_ustor.c` stays whole. Every function from hcdUstorZero through HcdUstorUnload (142-1127), its state and lifecycle remain Windows-owned: following SystemRoot through Windows volume/disk objects, TargetDeviceRelation, USBSTOR identity, service Start repair and registry flush implement windows record 0058. This is Windows' own work, not arrived xHCI98 code and not the transport machine. Its pure boot-policy helpers stay there too. Neither that file nor its service policy acquires a core dependency from this record.

The transport framing rules and parsers keep `xhci_bot.h`'s Bulk-Only Transport 1.0 reference, especially usable data length in section 5.3.3. This is an ownership move, not a change of commands or protocol acceptance.

## 2. The contract and the xHCI part

### 2.1 Request-idle observation (1536)

```
RDCU_BOOL RdcuSvcDevRequestsIdle(RDCU_HOST *host, RDCU_DEV *dev);
```

New in `rdcuhost.h`. Deferred or work context, controller lock held; never waits, never retakes that lock, takes no other contract lock and invokes no core entry or completion. True means no host URB active and no host slow request queued for this device. Windows implements HcdIoUrbsIdle and the negation of HcdCfgDeviceQueuedLocked in the same hold. Admission and queue publication use that controller lock, so true remains a useful fact through the latch or reopen transaction. The allowed-service list at `RdcuSvcCtlLock` is extended explicitly.

Core checks its own queues and every affected pipe beside this fact: outstanding, waiting and gated adapter transfers count, not just a hardware TD. A root-port cycle or re-presentation refuses the latch/reopen. After record 0080 moves the configuration slow queue, that half becomes a core check and the host service reports only host-owned requests. Both sides change together; there is never a step that tests neither queue. A host with no additional request queue answers true, not an unconditional true for Windows.

### 2.2 Observers and byte lifetime (1537)

Internal forms in `xhci_botctl.h` use core device/pipe records and portable facts, not HCD_IO_REQUEST or HCD_URB_XFER. Admit is deferred/work with the controller lock held; it takes no lock. End is deferred/work with no lock held, captures bytes first and takes the controller lock only for machine updates. SlowEnd is work with no lock held and takes the controller lock for updates.

Admission is called by `xhciAdaptXferSubmitIn` in the hold that publishes an accepted RDCU_XFER, including waiting/gated acceptance. Rejected requests are not protocol submissions. The existing host path also clears the latch when no valid pipe resolves (W:`rdcu_hcd_io.c:762-764`), before it decides the final request outcome. Preserve that conservative invalidation through AdmitOutside below; moving only successful core submissions would miss it. Clear BotLatch for every accepted function request, including EP0 and non-BOT pipes, before the shape test; never clear it a second time on promotion from a waiting list. Completion is called before the transfer callback and before byte mappings disappear, once per accepted transfer; cancelled or failed transfers still feed the machine. Setup, direction, requested/moved lengths and normalized OK/STALL/CANCEL/ERROR facts accompany the copy.

A transfer record owns copies of the candidate CBW's 31 bytes at admission, the CSW's 13 bytes and up to 32 bytes of capacity/sense data at completion, and the one GET_MAX_LUN byte where applicable. Copy length and readability are explicit; absent/unreadable data is not zero-filled data claimed readable. The host copies bytes only it can read into that record before an unmap; MDL helpers stay host. At admission the host prepares the CBW copy before entering the core; completion-side access uses the existing RdcuSvcXbufMap/Unmap window while it is valid. No mapped pointer is kept across unlock, unmap or callback. Larger data transfers retain their full moved length even though only the bounded prefix is retained. A snapshot failure fails the machine closed; it does not fail an otherwise valid client transfer.

For the host URB path outside the core's completion observation, the temporary part boundary is:

```
void RdcuXhciBotAdmitOutside(RDCU_DEV *dev);
void RdcuXhciBotEnd(RDCU_DEV *dev, RDCU_PIPE *pipe, RDCU_XFER *xfer,
                   RDCU_U32 result, RDCU_U32 requested, RDCU_U32 moved,
                   const RDCU_U8 *setup, const RDCU_U8 *head,
                   RDCU_U32 headBytes);
void RdcuXhciBotSlowEnd(RDCU_DEV *dev, RDCU_PIPE *pipe,
                       RDCU_U32 event, RDCU_U32 result);
```

AdmitOutside: deferred/work, controller lock already held, takes no lock, never waits; only clears BotLatch for a host admission attempt not submitted through a core pipe. It does not feed Submit. End: deferred/work, no lock held, never waits, copies the caller's snapshot during the call. Setup is eight bytes or null; headBytes is at most 32 and zero when unreadable. Result uses the four BOT outcomes above, not NTSTATUS. SlowEnd: work, no lock held, may take the controller lock but never waits. Event is SELECT_CONFIG, SELECT_IFACE, RESET_CLEAR, RESET_PORT or OTHER, portable constants declared with the entries in `rdcuxhc.h`; success is the normalized result OK. A null pipe is valid for device events. Calls consume no host pointer beyond return.

W:`rdcu_hcd_io.c:1066` needs End only until its callback's observation is moved before the core callback; W:`rdcu_hcd_cfg.c:1783,1807,1830,1892` needs SlowEnd until record 0080 internalizes these notifications. Track an observed bit on the accepted transfer's carrier so an internal observation and the compatibility notification never both feed the machine. There is no general part entry duplicating HcdBotAdmitLocked: its valid-pipe call at W:`rdcu_hcd_io.c:761` is replaced by the adapter's own admission observer; the invalid/unreadable host-only path uses AdmitOutside until that admission boundary moves. The bounded snapshot is a part-owned addition to the transfer carrier, appended to RDCU_XHCI_XFER with an explicit validity flag; other cores read none of it. The proposed transfer carrier addition is:

```
#define RDCU_XFER_XHCI_BOT 0x00020000UL
typedef struct RdcuXhciBotBytes {
    RDCU_U32 SubmitBytes;
    RDCU_U32 EndBytes;
    RDCU_U32 HostEnd;
    RDCU_U32 Observed;
    RDCU_U8 Submit[32];
    RDCU_U8 End[32];
} RDCU_XHCI_BOT_BYTES;
```

Append `RDCU_XHCI_BOT_BYTES Bot` after Usbd in RDCU_XHCI_XFER. The flag means this enlarged carrier is present. SubmitBytes is 0 or 31; EndBytes is 0-32, never more than bytes actually read. HostEnd is 0 or 1, chosen before admission and immutable while accepted: 0 means the core obtains and observes completion bytes through XbufMap; 1 means the host callback obtains them and calls End before freeing its buffer. The host writes no live End snapshot concurrently with an internal observation. Observed is core-owned, reset at acceptance and set once under the controller lock; the transfer carrier remains valid during its callback even if the adapter node has been released. End receives xfer to find that carrier and ignores an observation already made. Core uses this once-only bit for both routes; a promoted transfer does not create a new observation owner. This compatibility mode permits the existing callback order during the paired move; the final Windows route supplies readable snapshots to the internal observer and stops using HostEnd. Rebuild the consumers with the new header. An ordinary RDCU_XFER uses core-owned snapshot storage and XbufMap, never reads beyond its base size, and needs no Windows buffer type.

### 2.3 Sleep class and settings inputs (1538)

```
void RdcuXhciBotSleepClass(RDCU_CTL *ctl, RDCU_U32 keepMask);
void RdcuXhciBotValues(RDCU_CTL *ctl, RDCU_U32 enabled,
                       RDCU_U32 keepMask, RDCU_U32 testDelayMs);
```

Both are part entries in `rdcuxhc.h`: work, no lock held, never wait, controller lock taken to publish the values. SleepClass is set before the suspend/keep walk, 1 for hibernation, 2 for standby and 0 for neither; these are portable keep mask values, never a Windows power enumeration. The keep decision uses the intersection with the resolved setting. Values is called from HcdCtlStartSettings after the core's reset of start values, not merely from the identity-dependent HcdCtlStartValues. Windows performs all registry/default/range decisions before this call. The release build passes testDelayMs zero; the test build retains its existing guard.

### 2.4 Core entries and the lists (1539)

Flags, Latch, Restore and Reopen remain internal orchestration names with core controller/device parameters. Flags and Latch: deferred/work, no lock held on entry, take the controller lock and never wait. Restore and Reopen: work on the controller work sequence, no lock held, may sleep. Retired: deferred/work, controller lock held, never waits; clears armed, sets done, signals the existing event without retaking the lock. Internal transfer/command/medium-check are work-only, powered, no lock held on entry; lock only around state or publication, never across sleep or drain. Budgets are local to that work sequence. The formerly file-global hcdBotTag becomes controller-owned; tags need uniqueness only among that controller's serialized internal commands, not across different devices' independent transports.

List (a): delete HcdBotFlags (off.c:389), HcdBotLatch (:396), HcdBotReopen (:403), HcdBotRestore (:419), HcdBotXferRetired (:426), each in the paired step that supplies its core body. Convert the enumctl and xferio callers to the core parameters in that step; keep-off is handled by real core state, never by retaining a second definition. Retired still signals even with keep off.

List (b): XhciBotBuildCbw, ClassRequest, ClearHalt, Complete, Init, Keepable, Other, ParseCapacity, ParseCsw, ParseSense, PortReset, SameMedium, Selected, Submit, TurSense and Usable cease host entries as their last observers move. XhciBotKeepDefault remains while ctl.c:872 uses it for Windows' default, and is removed only when that policy is host-local without changing its result. Add the named temporary part entries while host calls remain; remove End after the completion cut, SlowEnd with record 0080; AdmitOutside stays while Windows can reject a request before any core pipe is called. SleepClass and Values remain explicit part inputs. Shared lock, drain, logging, tolerance-clock and transfer helpers remain while other host users exist.

List (c): remove BOT observer accesses to Bot, Bot.Cap, Bot.LastUnknown, Bot.State, BotConfigured, BotDciIn/Out, BotKeeping, BotLatch, BotRecorded (including Kind/LastLbaLo), BotShape, BotXfer (including BytesTransferred/UsbdStatus), BotXferArmed/Done. Regenerate rows only when no host use remains, not merely when this file stops using them. The same holds for pipe configuration/queue/ring, scratch, PortCycle/PortRepresent, ResumeKeepOn/Bot and QemuBotDelayMs: configuration, resume, settings, logs and the door have other users. Record 0082 uses the internal Flags/Latch/Restore/Reopen, with a stable sleep mask, the atomic idle/capacity latch, paused replay, medium comparison and a final atomic uniqueness/idle recheck. Its portable client-state observation is separate from this service; a BOT flag never proves that a Windows PDO or a DOS client is ready.

## 3. Settings

Paths, names, ranges, defaults and INFs do not change. W:`rdcu_hcd_ctl.c:857-859` resolves RdcUsbResumeKeep (default on) to enabled; :868-875 resolves RdcUsbResumeKeepBot to the existing mask. The absent-setting Windows 2000 default remains the host's policy (1, other systems 0), including its platform detection; no Windows-version test enters core. :884-886 resolves RdcUsbQemuBotDelayMs in the QEMU flavour, 0-30000 ms else zero. HcdCtlStartSettings passes all three resolved words through Values after start reset. Reopen sleeps before the serial hold and aborts on cancellation. HcdCtlStartValues is not substituted for this reapplication path.

RdcUsbForceBulkOnly and RdcUsbBulkOnlyOwnId remain PDO identity policy (ctl.c:1193,1217 and pdo.c:2309-2312), including their current enumeration-time reading. They neither select medium-check commands nor become new core settings. Windows' usbstor Start policy remains in ustor; no setting path migrates with BOT.

## 4. DOS

These describe reuse requirements, not a claim that a DOS implementation was run.

| Moved piece | DOS use | Why |
|---|---|---|
| BudgetStart/Spent and Sleep | AS IS | Existing tolerance clock and RdcuSvcSleep, with cancellation and pumped deferred progress. |
| SleepSwitch/On and resolved values | AS IS | DOS supplies a keep mask and settings, no Windows sleep enum. |
| Pipe/Shape | AS IS | USB descriptors and core pipe/stream records only. |
| Admit observer | AS IS | Core admission and a bounded CBW snapshot; the host-only invalidation entry is unnecessary when DOS has no admission outside core. DOS maps its own buffer through existing services. |
| End observer | AS IS | Core completion plus copied bytes and portable outcome; no URB required. |
| SlowEnd observer | AS IS | Core configuration events; compatibility entry unnecessary after queue cutover. |
| PortCycle/Flags | AS IS | Core port and protocol state. |
| Latch | NEEDS HOST SERVICE RdcuSvcDevRequestsIdle | A DOS host with one client can answer from its own queue; core checks its queues beside it. |
| Internal transfer/Retired | AS IS | Scratch DMA, deferred drain, event and polling services already exist. |
| Command/MediumCheck/Restore | AS IS | USB framing/parsers, paused replay and existing scratch DMA/sleep, no OS command object. |
| Reopen | NEEDS HOST SERVICE RdcuSvcDevRequestsIdle | Existing serial hold is taken before the controller lock; host queue emptiness is still needed. |
| Buffer/MDL helpers retained by Windows | WINDOWS-ONLY | DOS supplies its own existing buffer mapping, not MDLs. |
| ustor and PDO identity policy retained by Windows | WINDOWS-ONLY | Windows system-volume, service and device-identity policy. |

## 5. The steps

The lane decision defers each pipe/shape and budget/sleep helper to the step that moves its callers; step 1 adds no temporary helper entry.

Each step is a buildable pair in record 0050 pair 2's form: core unit/header and build lists first; Windows body deleted and callers converted, not left as a second provider; then Windows' `src/wdm/core.commit` pins that core commit. Add host suites in the same step. No intermediate image links duplicate BOT definitions. Preceding poller/retry work supplies progress; record 0081's later staging/wide-map work must preserve this record's byte snapshot seam. Record 0080's streams grant can land independently; its slow queue follows the byte-path cut.

1. Add botctl unit/header, build lists and private budget/pipe/shape helpers, service declaration and Windows idle implementation, portable values and sleep-class inputs. Replace Windows helper bodies with core calls as they become used. Add part transfer snapshots with size/flag discipline; update both consumers and minor together. Keep existing public orchestration until its paired replacement is ready.
2. Move admission and completion observers: delete their Windows decision bodies, retain only byte capture, result normalization and the temporary End bridge if still required. Move SlowEnd decisions and convert all four cfg call sites to the portable event entry; keep the Windows slow queue. Delete unused parser entries only after checking all host callers. Prove a client transfer is observed once on every completion path, including fill refusal, cancel, waiting/gated and completion at once.
3. Move Flags/Latch and their enumctl callers; delete both off definitions in this step. Core takes one locked request-idle/pipe/cycle snapshot and records capacity. Windows supplies only portable sleep class and resolved settings. Keep failures closed.
4. Move internal transfer, command, medium check, Restore, Reopen and Retired. Delete their Windows bodies and the three matching off definitions in this step, converting enumctl/xferio callers. Preserve scratch taint/reset on timeout; use contract Sleep and SerialHold/Unhold. Finish the internal completion observation and remove the temporary End bridge when no host completion observation remains. Record 0080 later removes SlowEnd's bridge when it owns all slow dispatch. Record 0082 then relies on these real core bodies.
5. Regenerate the part's lists from the Windows build after the final cut, removing rows only without remaining users. Check settings/text and provenance, build all images, then record the guest readings. No task is ticked solely for this draft.

For every pair, add the corresponding arrival-map and manifest fragments and reconcile permitted regions. `hcd-ranges.json` is pinned to xHCI98 commit `044021d0178de83f8c6b0818bc3aa1ecc10cc2f5`; its present source list does not include `src/hcd_bot.c`. Add that source and partition its original lines into core and host ranges with hashes from the pinned source, plus the affected original `src/hcd_io.c`, `src/hcd_cfg.c` and `src/hcd.h` cuts. Windows arrival comparison subtracts exactly those ranges. Current W line numbers in section 1 must never be pasted into that map as original boundaries. Read and hash the pinned source at implementation, record exact boundaries there, and reconcile all existing Windows permitted regions (including later transfer-object changes) with core adaptations. Newly written bridges have their own reason/record, not invented original lines. `rdcu_hcd_ustor.c` has no source range to transfer and gets none. Preserve arrived notices and refresh each changed file's manifest hash.

## 6. How it is checked

New host suites `tests/host/test_xhci_botctl.c` and `tests/host/test_xadapt_bot.c`; retain `tests/xhci98/test_bot.c`, `tests/host/test_xhci_adapt.c` and `tests/host/test_xadapt_pipes.c` and the configuration/retry suites as regressions. Run core host suites with MSVC 6 and Open Watcom 2, zero failures. Planned cases and deliberately altered copies each suite must catch:

- botctl: idle service false independently for active host URB and queued slow request; core-only outstanding/waiting/gated work; non-keepable machine, pending port cycle and re-presentation; latch/capacity captured together. Altered copies omitting each check or recording capacity after unlock must fail.
- xadapt_bot: CBW, data, CSW, capacity, sense and GET_MAX_LUN in direct, MDL-backed and staged/wide-map snapshots; unreadable and short bytes; copied bytes survive poison-on-unmap; original full moved length retained. Observe accepted transfer once, including cancellation, fill error, gated wait, promotion and at-once completion. Altered copies observing twice, after unmap, only successful ends, or only hardware publication must fail.
- botctl: configuration/interface selects, pipe clear/reset, port reset and abort, including failures and shape/stream changes. Mutations skipping an event or keeping stale shape must fail. Keep off still retires internal transfer and signals the event.
- botctl: TUR success, no medium, four attention retries, becoming-ready bound (500 ms/10 s), overall 15 s and transfer 5 s bounds; capacity 10 to 16, changed block size/LBA, malformed CSW/tag/residue, scratch held/tainted and frozen device. Mutations bypassing a budget, usable-length bound, frozen check, medium comparison or timeout taint/reset must fail.
- botctl: cancellation at every sleep; uniqueness false; request arriving during QEMU delay; latch broken before reopen; serial hold before controller lock, no wait inside either hold, release only after both holds end. Instrumented host rejects reverse lock order and sleep under a hold. Mutations unpausing early or releasing before validation must fail.
- xadapt_bot: portable sleep masks 0/1/2 with both settings, start reset then reapplication, a base RDCU_XFER without part extension, failed snapshot, no Windows platform knowledge in core. Mutations reading beyond the base carrier or treating an absent snapshot as valid must fail.

Each pair requires both arrival comparisons at **0 differences**: core's `scripts/arrival-usbnt/ranges.py`/`scripts/arrival/strip_compare.py` against their plans and Windows' `scripts/arrival-wdm/arrival.py` against its gathered plan. Run each script's documented invocation for the pinned sources, reconcile permitted regions rather than widening exceptions to hide differences. Check the boundary with Windows `check-surface` and the part state/entry checks. Build the four `rdcuxhci.sys` images: x86 and amd64, release and qemu, with imports unchanged against the pre-move image of each flavour/architecture. Run both repositories' settings and text checks; compare setting paths, defaults, ranges, INFs and user text, with no changes expected. This draft itself runs only fragment validation and the core text check.

After the last implementation step and final Windows pin, use portable guestq jobs for QEMU readings on 98 SE, 2000 and 7 x64. Record install/start, BOT disk read/write and unplug/replug, configuration/reset, suspend/resume keep with same medium, changed medium/drop, queued/admitted request breaking the latch, cancellation and the QEMU reopen delay window; keep disabled as control. Windows 2000 additionally preserves its absent-setting keep default and its boot-storage service repair. Identify each emulator reading and any unsupported sleep leg explicitly; do not claim an unobserved leg. Guest readings complement the deterministic altered-copy suites; neither is described as already run.

## 7. Risks

The critical cut is one controller-lock transaction across host request admission and core latch/reopen. Passing a stale caller fact or querying a queue after unlock permits reopening with an admitted client. The service does not replace checks of the core's own queues. Record 0080 must switch ownership of its queue check in one paired change.

Reopen takes RdcuSvcSerialHold before the controller lock, as today, validates uniqueness/idle/latch/cycle/internal-retirement, unpauses and establishes SYNC in that hold, clears latch/keeping, unlocks in reverse order, then releases pipes. Delay is before both holds; cancellation leaves pipes paused for the drop. Neither sleep nor a completion callback is allowed inside a hold. Restore leaves replay paused until the medium verdict and final reopen; the bus's own timeout never frees scratch the hardware may still write.

Byte ownership crosses another cut: recording only after the Windows callback unmaps can silently lose CSW/sense evidence; observing both sides duplicates events. A snapshot validity flag and once-only observation are required, with short reads failing closed. No unbounded MDL mapping or copy is introduced under the controller lock. A change of tag storage must preserve in-flight command uniqueness and cannot reuse a live tag on restart.

Start reset can erase settings unless the host reapplies them at HcdCtlStartSettings. A portable mask must describe the sleep actually being entered, not a previous one. Record 0082's client observation and record 0083's suspend machine are distinct inputs and must not be inferred from BOT keepability. Readout/door users can keep list (c) rows alive after the writers move; do not remove them prematurely.

## 8. Questions

1536. **The request-idle fact** (section 2.1). (a) New RdcuSvcDevRequestsIdle under the controller lock, with core queue/pipe tests beside it and the slow-queue half internal after record 0080; (b) facts passed by the caller; (c) inspect the host's request records in core. **Recommended: (a)**: it observes current host-owned queues in the latch/reopen transaction without exposing an OS request. Decided under the maintainers' standing instruction, not the maintainers' own choice; [an independent review] agreeing, (a).

1537. **Observers and short bytes** (section 2.2). (a) Core observers on the adapter's RDCU_XFER path, bounded host snapshots before unmap, temporary End and SlowEnd part entries only for paths still outside that observation, and AdmitOutside for host-only latch invalidation; (b) permanent part entries for all three observers; (c) keep observing Windows transfer objects in core. **Recommended: (a)**: the accepted transfer has one observation owner and no MDL lifetime crosses the cut. Decided under the maintainers' standing instruction, not the maintainers' own choice; [an independent review] agreeing, (a).

1538. **The sleep class** (sections 2.3 and 3). (a) Host supplies a portable keep mask, and reapplies resolved settings after start reset; (b) pass a Windows system power state; (c) infer the sleep from the BOT machine. **Recommended: (a)**: the host knows the transition and the USB machine does not. Decided under the maintainers' standing instruction, not the maintainers' own choice; [an independent review] agreeing, (a).

1539. **The medium check and reopening** (sections 1 and 2.4). (a) Move internal transfer/command/check, Flags/Latch/Restore/Reopen/Retired to botctl with SerialHold before controller lock and matching off definitions deleted with their bodies; (b) leave the medium check in Windows; (c) reopen before the medium check finishes. **Recommended: (a)**: DOS reuses the same fence and USB logic, and no pipe is exposed before validation. Decided under the maintainers' standing instruction, not the maintainers' own choice; [an independent review] agreeing, (a).

1540. **Boot-storage and identity policy** (sections 1, 3 and 4). (a) Keep rdcu_hcd_ustor.c whole and PDO force/own-ID policy in Windows; (b) move ustor with BOT because windows record 0060 lists them together; (c) remove the policy. **Recommended: (a)**: verified Windows volume/service policy is not transport and has no xHCI98 arrival range. Decided under the maintainers' standing instruction, not the maintainers' own choice; [an independent review] agreeing, (a).

1541. **The paired move and lists** (sections 2.4 and 5). (a) Buildable core/Windows pairs, original pinned ranges, reconciled adaptations and updated pin, removing each list row only after its last host use; controller-owned internal tag count; (b) delete all BOT-related rows at once; (c) retain duplicate Windows and core bodies. **Recommended: (a)**: each image has one provider and every arrived line has one accounted location. Decided under the maintainers' standing instruction, not the maintainers' own choice; [an independent review] agreeing, (a).

1542. **The evidence** (section 6). (a) Named host suites with altered copies, both comparisons at zero differences, four images/import parity, settings/surface/text checks and final QEMU readings on 98 SE, 2000 and 7 x64; (b) builds alone; (c) guest readings alone. **Recommended: (a)**: locks, byte lifetime and uncommon failure paths need deterministic evidence beside the observed client behavior. Decided under the maintainers' standing instruction, not the maintainers' own choice; [an independent review] agreeing, (a).
