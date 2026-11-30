# 0083: selective suspend's link machine and its host facts (contract 0.34)

Written before implementation. The paired checks are recorded in [the testing record](../testing/selective-suspend-move.md). Its questions 1560 to 1567 are decided under the maintainers' standing instruction, each by its recommended option, not the maintainers' own choice; [an independent review] agreeing with each. The words in brackets stand in for a name in the instruction as given.

**What asks for it.** rdc-usb-windows's question 1910, the maintainers' decision ("we should move"; "better now than later"): task 2.11's remainder is release 1. Each of the thirteen features of that repository's record 0060 section 5.1 moves into this repository by a record of its own (this repository's question 1195). This record is selective suspend. rdc-usb-dos, release 2, is a monolithic driver combining the cores and must reuse the link logic. The moved logic carries no Windows assumption: no IRQL, IRP, PnP or power request, MDL, DMA adapter, registry, system time, kernel thread or NTSTATUS. It reaches its host through the contract's services or the xHCI part alone. Windows' own request ownership and presentation stay in rdc-usb-windows.

**Its numbers.** Record 0083; questions 1560-1567, all used, none unused. The contract remains 0.x through release 2 (maintainers). 0.26 in this draft means the next minor after the read base, 0.25; at integration take the next unused minor after the preceding split211 records, updating the title and both hosts together. Record 0083 takes 0.34 after record 0082 section 3.

**Its base.** rdc-usb-core dev at `cdf28b112ad53c5a51076095757dc7116f02862d`, this worktree's HEAD, contract 0.25. rdc-usb-windows dev `262a5f06` is the requested source base. The Windows checkout read is `775c474f04a9c1b2ce9b351086f56111c5ebf1a4`; a path-limited comparison against `262a5f06` found no change in `src/wdm/rdcu_hcd_susp.c` or `rdcu_hcd_ctl.c`. Windows line coordinates below are the checkout's, not coordinates for the arrival map. The latter uses xHCI98 commit `044021d0178de83f8c6b0818bc3aa1ecc10cc2f5` (xHCI98 3.6.0.0), already pinned by `scripts/arrival/hcd-ranges.json`.

**What was read.** The core maintainers' guide, design index and records 0071-0073 for form; the lane plan and inventories A, B and C (planning inputs, not source authority); `scripts/README.md` 39-69, `fragments/README.md` and the directive grammar of `scripts/gather-fragments.py` 1-73. Core: `src/include/rdcuhost.h` 48-54, 97-100, 866-911, 966-1040, 1490-1524; `src/include/rdcuxhc.h` 1-105; `src/xhci/xhci_adapt_off.c` 177-208 and 439-524; `scripts/rules/xhci-part-entries.txt` 371-410 and named rows by search, `xhci-part-state.txt` 76-78, 119-121, 150-166, 312-346, 702-703 and 772-796; `scripts/arrival/hcd-ranges.json` header/source list, searched for suspend; `src/xhci/xhci_susp.c` 1-25, `xhci_susp.h` 104-149 and declarations through 702; `xhci_enumctl.c` 8425-8460 and resume-keep definitions by search; `xhci_suspedge.c` 62-76 and `xhci_func.h` 47; `tests/xhci98/test_susp.c` and `tests/host/test_xhci_suspedge.c` head comments. Windows: record 0060 sections 5-6; `src/wdm/rdcu_hcd_susp.c` definition spans measured below, detailed bodies 80-394, 526-708, 1025-1074, 1368-2932, 3492-3534, 3677-3795, 3968-4000 and 4224-4291; remaining definitions classified by function inventory and targeted searches, not a full audit of every body. `rdcu_hcd_ctl.c` 116, 244, 695-710, 2963-2966, 4369-4395, 5350-5357 and lifecycle calls by search; `rdcu_hcd_power.c` 421-521 and settlement call sites; `rdcu_hcd_retry.c` 581-632; `rdcu_hcd_door.c` 3642 by search; `rdcu_hcd_susp.c` 4453-4457 for the callback reference injection. Pinned xHCI98 `src/hcd_susp.c`: measured 4339 lines, checked definition positions for Run 2039, DecideOne 2217, Service 2359, CfgExit 2674, UnlinkLocked 3302, UnlinkFinish 3326, ControllerDownLocked 3480, SettleStale 3509 and SettleLatched 3561. No USB specification was newly read: register encodings and protocol order are preserved from the existing pure helpers and executor. DOS implementation, guest behavior and a finished range partition were not tested or read as results.

## 1. What moves and what stays

### 1.1 The measured cut

Windows `src/wdm/rdcu_hcd_susp.c` has 4562 lines. Inventory C's 4339 is the pinned source's length, not this file's. The table measures declaration through closing brace, including internal comments and blank lines, excluding preceding comments and inter-function storage. C means controller logic after replacing host types and calls; W means Windows ownership/presentation; M means the cut in the last column. These are function-body measurements, not wholly movable line totals. All file:line coordinates in the table are `src/wdm/rdcu_hcd_susp.c` at the read Windows base.

| Function | File lines | Body lines | Cut | Destination or boundary |
|---|---|---|---|---|
| `hcdSuspHalted` | 80-83 | 4 | C | core executor, existing contract services |
| `hcdSuspNote` | 92-100 | 9 | M | atomic log budget shared with retained host writers |
| `hcdSuspNoteLocked` | 104-113 | 10 | M | same budget under controller lock |
| `hcdSuspHold` | 125-133 | 9 | C | core executor, existing contract services |
| `hcdSuspPause` | 139-145 | 7 | C | core executor, existing contract services |
| `hcdSuspEpState` | 151-166 | 16 | C | core executor, existing contract services |
| `hcdSuspPipe` | 170-173 | 4 | C | core executor, existing contract services |
| `hcdSuspPort` | 176-182 | 7 | C | core executor, existing contract services |
| `hcdSuspPdo` | 185-189 | 5 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspChainLength` | 198-210 | 13 | M | Read client count excluding composite parent |
| `hcdSuspServes` | 216-236 | 21 | M | core eligibility plus host presence/count/speed |
| `hcdSuspSs` | 241-247 | 7 | M | Read speed instead of first PDO |
| `hcdSuspOwn` | 253-259 | 7 | M | neutral ownership mask; parent excluded |
| `hcdSuspArmedAll` | 264-275 | 12 | M | union neutral per-client armed masks |
| `hcdSuspFwDrain` | 280-284 | 5 | C | core executor, existing contract services |
| `hcdSuspFwNote` | 295-335 | 41 | M | core attribution over neutral ordered masks |
| `hcdSuspRead` | 341-376 | 36 | M | host captures intent; core forms decision inputs |
| `hcdSuspCompletePower` | 404-430 | 27 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspCompleteWake` | 436-443 | 8 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspReportEnter` | 454-462 | 9 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspReportLeave` | 466-469 | 4 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspReportD0` | 476-498 | 23 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspTake` | 516-525 | 10 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspDoneNow` | 587-593 | 7 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspDoneComplete` | 599-623 | 25 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspDoneKickLocked` | 628-647 | 20 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspDoneExit` | 655-664 | 10 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspDoneThread` | 675-708 | 34 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspDoneAlloc` | 712-729 | 18 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspDoneCreate` | 735-758 | 24 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspDoneNew` | 771-806 | 36 | W | Windows request/presentation/worker lifetime retained |
| `HcdSuspDoneShutBar` | 822-839 | 18 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspDoneJoin` | 850-878 | 29 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspDoneGrowStep` | 890-925 | 36 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspGrowThread` | 934-958 | 25 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspDefer` | 969-983 | 15 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspFinishT` | 989-1014 | 26 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspClaimWakes` | 1025-1054 | 30 | M | core policy; host cancel/slot handshake |
| `hcdSuspClaimDue` | 1059-1074 | 16 | M | core due/count policy; actual host claim count |
| `hcdSuspITake` | 1100-1109 | 10 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspIFinish` | 1115-1126 | 12 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspIFinishT` | 1133-1146 | 14 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspIdleStatus` | 1150-1161 | 12 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspIdleTriggerLocked` | 1172-1198 | 27 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspIdleEndLocked` | 1210-1228 | 19 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspIdleOwnD0Locked` | 1234-1241 | 8 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspIdleDetachLocked` | 1250-1260 | 11 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspIdleBatchLocked` | 1271-1320 | 50 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspCbKick` | 1354-1359 | 6 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspGateClose` | 1368-1388 | 21 | C | core executor, existing contract services |
| `hcdSuspGateOpen` | 1397-1440 | 44 | C | core executor, existing contract services |
| `hcdSuspRequest` | 1450-1474 | 25 | C | core executor, existing contract services |
| `hcdSuspControl` | 1479-1484 | 6 | C | core executor, existing contract services |
| `hcdSuspEp0Queued` | 1492-1501 | 10 | C | core executor, existing contract services |
| `hcdSuspArmDrain` | 1509-1541 | 33 | C | core executor, existing contract services |
| `hcdSuspArm` | 1546-1557 | 12 | C | core executor, existing contract services |
| `hcdSuspRewind` | 1586-1625 | 40 | C | core executor, existing contract services |
| `hcdSuspStopWatch` | 1631-1645 | 15 | C | core executor, existing contract services |
| `hcdSuspStopUnwatch` | 1649-1663 | 15 | C | core executor, existing contract services |
| `hcdSuspFuncSuspend` | 1669-1682 | 14 | C | core executor, existing contract services |
| `hcdSuspSsArm` | 1695-1744 | 50 | M | core EP0 order; commit acknowledged client bits |
| `hcdSuspSsDisarm` | 1754-1775 | 22 | M | core EP0 order; clear acknowledged bits only |
| `hcdSuspStop` | 1783-1835 | 53 | C | core executor, existing contract services |
| `hcdSuspHubFailed` | 1839-1845 | 7 | C | core executor, existing contract services |
| `hcdSuspFwOpenNow` | 1852-1859 | 8 | C | core executor, existing contract services |
| `hcdSuspU3` | 1865-1927 | 63 | C | core executor, existing contract services |
| `hcdSuspPoll` | 1933-2035 | 103 | C | core executor, existing contract services |
| `hcdSuspSignal` | 2041-2089 | 49 | C | core executor, existing contract services |
| `hcdSuspU0` | 2093-2103 | 11 | C | core executor, existing contract services |
| `hcdSuspEndLocked` | 2114-2159 | 46 | M | core latch order; host claim/idle actions |
| `hcdSuspRun` | 2169-2336 | 168 | M | core sequence; host receipts/identity/undefer cut |
| `hcdSuspDecideOne` | 2350-2489 | 140 | M | core decision; atomic host fact/slot transaction |
| `HcdSuspService` | 2495-2518 | 24 | M | core pass loop; mixed DecideOne below it |
| `hcdSuspOwner` | 2528-2539 | 12 | C | core executor, existing contract services |
| `HcdSuspOwnsPort` | 2543-2546 | 4 | C | core executor, existing contract services |
| `hcdSuspSample` | 2552-2581 | 30 | M | core evidence; host claim and generation facts |
| `HcdSuspRootSample` | 2590-2602 | 13 | M | core classifier; Sample has claim/generation cut |
| `HcdSuspHubSample` | 2613-2642 | 30 | M | core evidence; lost branch needs generation |
| `HcdSuspSsHubSample` | 2653-2679 | 27 | M | core evidence; lost branch needs generation |
| `HcdSuspNotificationLocked` | 2691-2715 | 25 | C | core executor, existing contract services |
| `HcdSuspDeviceInit` | 2725-2732 | 8 | C | core executor, existing contract services |
| `HcdSuspLinkActive` | 2737-2740 | 4 | C | core executor, existing contract services |
| `HcdSuspDoorServes` | 2745-2748 | 4 | W | keep wrapper intact; door uses pure predicate |
| `HcdSuspDefers` | 2756-2759 | 4 | M | core predicate entry; host request-kind wrapper |
| `HcdSuspDeviceGone` | 2766-2775 | 10 | C | core executor, existing contract services |
| `hcdSuspCount` | 2783-2793 | 11 | C | core executor, existing contract services |
| `hcdSuspCfgServes` | 2800-2810 | 11 | C | core executor, existing contract services |
| `HcdSuspCfgEnter` | 2816-2827 | 12 | C | core executor, existing contract services |
| `HcdSuspCfgExit` | 2844-2932 | 89 | M | core descriptor/EP0/masks; host wake settlement |
| `hcdSuspRemoteWake` | 2942-2946 | 5 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspPdoEligible` | 2953-2959 | 7 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspPdoWasEligible` | 2964-2970 | 7 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspWakeOff9x` | 2976-2979 | 4 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspSiblingD0` | 2985-2995 | 11 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspWakeCancelWork` | 3002-3011 | 10 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspWakeCancel` | 3023-3049 | 27 | W | Windows request/presentation/worker lifetime retained |
| `HcdSuspPdoSetPower` | 3061-3150 | 90 | W | Windows request/presentation/worker lifetime retained |
| `HcdSuspPdoWaitWake` | 3162-3254 | 93 | W | Windows request/presentation/worker lifetime retained |
| `HcdSuspPdoCaps` | 3259-3282 | 24 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspSlotFinish` | 3289-3304 | 16 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspSlotCloseLocked` | 3317-3341 | 25 | W | Windows request/presentation/worker lifetime retained |
| `HcdSuspPdoClose` | 3351-3377 | 27 | W | Windows request/presentation/worker lifetime retained |
| `HcdSuspPdoRundown` | 3383-3391 | 9 | W | Windows request/presentation/worker lifetime retained |
| `HcdSuspPdoReopen` | 3400-3483 | 84 | W | Windows request/presentation/worker lifetime retained |
| `HcdSuspUnlinkLocked` | 3492-3512 | 21 | W | Windows settlement retained; section 1.4 |
| `HcdSuspUnlinkFinish` | 3518-3534 | 17 | W | Windows settlement retained; section 1.4 |
| `HcdSuspDoneStart` | 3546-3589 | 44 | W | Windows request/presentation/worker lifetime retained |
| `HcdSuspDoneDrain` | 3612-3667 | 56 | W | Windows request/presentation/worker lifetime retained |
| `HcdSuspControllerDownLocked` | 3677-3681 | 5 | C | core executor, existing contract services |
| `HcdSuspControllerUp` | 3687-3697 | 11 | C | core executor, existing contract services |
| `HcdSuspSettleStale` | 3708-3749 | 42 | W | Windows settlement retained; section 1.4 |
| `HcdSuspSettleLatched` | 3760-3795 | 36 | W | Windows settlement retained; section 1.4 |
| `hcdSuspIdleCancel` | 3808-3847 | 40 | W | Windows request/presentation/worker lifetime retained |
| `HcdSuspIdleSubmit` | 3860-3912 | 53 | W | Windows request/presentation/worker lifetime retained |
| `HcdSuspIdleSystem` | 3921-3947 | 27 | W | Windows request/presentation/worker lifetime retained |
| `HcdSuspIdleRundown` | 3968-4000 | 33 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspCbMove` | 4007-4022 | 16 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspCbAbandon` | 4028-4048 | 21 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspCbPhase` | 4052-4061 | 10 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspCbClaim` | 4072-4136 | 65 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspCbReturned` | 4149-4211 | 63 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspCbThread` | 4224-4291 | 68 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspCbExitWait` | 4299-4317 | 19 | W | Windows request/presentation/worker lifetime retained |
| `HcdSuspDriverInit` | 4327-4331 | 5 | W | Windows request/presentation/worker lifetime retained |
| `HcdSuspDriverUnload` | 4336-4354 | 19 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspCbJoin` | 4359-4364 | 6 | W | Windows request/presentation/worker lifetime retained |
| `hcdSuspCbDetach` | 4374-4406 | 33 | W | Windows request/presentation/worker lifetime retained |
| `HcdSuspCbStart` | 4417-4466 | 50 | W | Windows request/presentation/worker lifetime retained |
| `HcdSuspCbStop` | 4480-4528 | 49 | W | Windows request/presentation/worker lifetime retained |
| `HcdSuspQemuStopNote` | 4537-4561 | 25 | W | Windows request/presentation/worker lifetime retained |

Measured definitions: 36 C functions / 694 body lines, 23 M functions / 845 body lines, 71 W functions / 1839 body lines. Remaining file lines are declarations, macros, storage, comments and separators. Mixed lines are not wholly moved lines.

### 1.2 Corrections to the estimated first cut (question 1560)

DeviceInit, LinkActive, DeviceGone, CfgEnter, OwnsPort and controller down/up have controller bodies. Service calls DecideOne, which walks PDOs. RootSample reaches Sample's wake claims and generation; HubSample and SsHubSample directly reach PDO generation in their lost branches. CfgExit 2913-2926 directly claims wait-wake IRPs after publishing capability masks. Thus the whole proposed list is not PDO-free. Move its controller portions first, with typed facts/commit/publication bridges for the mixed portions. There is never a second independent machine in the off unit. Keep HcdSuspDoorServes 2745-2748 intact in Windows, including its call of XhciSuspDoorServes; the door depends on it.

### 1.3 Function-specific mixed cuts (question 1561)

- ChainLength, Serves and Ss: host facts give client count excluding the composite parent, presentation presence, hub-client exclusion and decoded speed; core checks the switch, Gone, hub, frozen state and maximum function count. A missing, oversized or unstable client set refuses suspension. New votes accept Low, Full, High, SuperSpeed and SuperSpeedPlus. Unknown speed supplies no clients in Windows. A latched wake uses the protocol already recorded for the suspended episode and does not depend on a fresh eligible vote. A host without clients reports none, not a fabricated PDO.
- Own, ArmedAll, FwNote and Read: replace HcdDevicePdoOf/DeviceExtension/Sibling by ordered function facts, ownership masks, armed masks, client identity and generation. Core retains USB ownership intersections, notification attribution, union and counters. Host translates its client states to portable logical states. No PDO pointer or Windows state enumeration enters the moved unit.
- ClaimWakes/ClaimDue and EndLocked: core chooses marked-success versus unsupported, wake watermark, latch and episode end. Host performs the cancel ownership handshake and reports actual claims. Core calls XhciSuspWakeCount with that number, never the number requested. Claims, latch and slot updates remain in the same controller-lock hold, published only after unlock.
- SsArm/SsDisarm: iterate ordered clients and ascending interfaces exactly as today. ArmNow, ownership and FwArmed become neutral per-client fields; on each successful EP0 request commit only that bit. An uncertain arm remains a timeout, not a recoverable refusal. Disarm stops at the first failure and clears only acknowledged bits.
- Run: move the switch and XhciSuspAdvance directly; per-step End/ClaimDue gives a host receipt, handed off after that step's unlock before the next step. Group in the log and generation in HcdEnumCycle come from stable identity facts. ACTIVE undefer uses record 0080's queue. ALONE uses HcdCfgFaultMarked; uncertain cycles use the current presentation generation, never a replacement's.
- DecideOne: core drains/takes notifications before reading function facts, chooses wake before a concurrently requested active state, calls XhciSuspDecide directly, and commits logical-state/hold/arm outputs. Host retains idle notification readiness, callback queue and cancellation. If no sequence runs, an idle-batch action is handed to the host; never execute its callback from the core.
- Sample/HubSample/SsHubSample: core classifies evidence, sets uncertain or wake-due under the lock, receives actual wake claims, then publishes. Cycle identity is a neutral generation fact. Wake uses RdcuSvcWakeWork, outside the hold for the sample; NotificationLocked may wake under the controller lock as allowed today.
- CfgExit: descriptor function-first parsing, GetStatus(interface), mask calculation, counters and publication move. The host's capability-change action claims unsupported wait-wakes in the same hold that publishes FwFirsts/FwCapable. Hand-off follows unlock, before the configuration call returns. No caller can omit that action on an unsuccessful configuration exit.

Every old dev->Host->Pdo site is represented by these facts or actions; the read base uses HcdDevicePdoOf instead. Neither spelling is permitted in the moved unit. IRP lists, pending counts, cancellation, reports, callback contexts and references remain host storage; a neutral receipt is a hand-off token, never an IRP disguised as a core request.

### 1.4 Settlement, workers and the door (questions 1562-1563)

SettleStale and SettleLatched are presentation settlement, not the link executor: they walk PDO slots, claim older pending requests and hand them to Windows workers under SuspDoneHolds. UnlinkLocked and UnlinkFinish close PDO slots, clear cancellation and defer Windows completions. Keep all four in Windows. The pure DxStale predicate remains reusable in xhci_susp.c. Their host code may read PowerEpoch/ShutLatched through the part until another record supplies an accessor; removing those rows now would be false.

The done/grow/callback workers also stay. Lines 526-565 explain why a completion on the enum thread can deadlock a wake whose client waits for D0 serviced by that thread. DoneThread 675-708 permits a blocked completion while another worker completes the request it needs. CbThread 4224-4291 permits a callback that never returns and teardown that abandons its context. Replacing them by the single serialized RdcuCtlWork entry repeats that failure. Core link progress becomes work-entry work; the host publication service enqueues claimed completions and callbacks to the existing independently progressing workers. This is a deliberate deviation from moving those workers into the work entry. No host callback is run while the power gate is held by that caller.

## 2. The contract and the xHCI part

### 2.1 Neutral facts and actions

Add declarations to `src/include/rdcuxhc.h`, under the next contract minor, with RDCU scalar types only. All carriers have Size and Version. Function arrays hold at most 16 entries, matching XHCI_FUNC_MAX (`src/xhci/xhci_func.h` 47); an oversized chain is refused, never truncated to an apparently eligible subset. Scalar fields are RDCU_U32 except the opaque receipt token, which is void * and is never dereferenced by core. Group/Generation remain distinct presentation identity fields. Receipt capacity preserves the existing 3 * 16 taken slots and 2 * 16 + 4 idle-taken slots (`rdcu_hcd_susp.c` 503-505, 1088). Use RDCU_DEV for device identity; the adapter supplies the handle for an unpresented device for the duration of a service, without promising it to a client. The host returns no clients for an unpresented device.

```c
RDCU_BOOL RdcuSvcXhciSuspRead(RDCU_HOST *host, RDCU_DEV *dev,
                             RDCU_XHCI_SUSP_FACTS *out);
void RdcuSvcXhciSuspCommit(RDCU_HOST *host, RDCU_DEV *dev,
                          const RDCU_XHCI_SUSP_ACTION *in,
                          RDCU_XHCI_SUSP_RECEIPT *out);
void RdcuSvcXhciSuspPublish(RDCU_HOST *host, RDCU_DEV *dev,
                           RDCU_XHCI_SUSP_RECEIPT *receipt);
```

Read and Commit: work context, controller lock held, no other contract lock; bounded, nonblocking, no allocation, callback or recursive core entry. Add these two explicitly to rdcuhost.h's controller-lock service whitelist (873-878); they are forbidden under the poll, staging or timer locks. The host's presentation chain is stable on the serialized work sequence; Windows teardown outside that sequence retains its existing chain/reference protection before entering it. Services acquire no PdoListLock inside the controller lock. Dispatch slot changes remain excluded by that same controller lock.

FACTS contains Present, ClientHub, SpeedClass, Count, Group, Generation and an ordered bounded array of FUNCTION records. Each FUNCTION has Id (host token, not a pointer), Sequence, State, Wanted, SleepPending, ActivePending, SleepEpoch, WakeRequested, Closed, WokeHold, InterfaceMask, ArmedMask and ArmNow. State/Wanted are logical ACTIVE or sleep depths 1-3, with no operating-system enumeration value promised. SleepPending/ActivePending mean outstanding client intent, not a kind of OS request. An absent client set or unsupported version returns false, Count zero, and permits no suspension. Order skips composite parents exactly as the current vote does and remains stable through the transaction. Core maps these facts to existing XHCI_SUSP_FUNC fields internally; historical names there do not make the public ABI a power-IRP ABI. Core calculates WakeFn from capability and ownership, not a host policy answer.

ACTION contains Kind, Count, function Id/Sequence pairs, output logical State/WokeHold/ArmNow, ToActive and CompleteSleep/CompleteActive flags, ArmedSet/ArmedClear masks, WakeWatermark and CapabilityMask as applicable. Kinds are APPLY_DECISION, CLAIM_WAKE_MARKED, CLAIM_WAKE_UNSUPPORTED, END_IDLE_EPISODE, TRY_IDLE_BATCH, ACK_ARMED and CAPABILITY_CHANGED. APPLY_DECISION carries the active ownership action with the completion flags to preserve slot order. Each action performs the corresponding old slot operations in section 1.3. Multiple actions in a hold retain source order. An Id/Sequence mismatch changes nothing for that client, requests a new work pass and never claims a newer intent. No device-side request is repeated solely because cancellation won. ACK_ARMED changes acknowledged hardware state even when cancellation has since removed a wake intent: it must still be disarmed.

RECEIPT contains a host-owned opaque Batch token, ClaimedWake count, BatchReady and Retry flags; no request address or status interpreted by core. It is initialized empty. Each bounded action appends to storage reserved before the pass, retaining client references until publication. A receipt holds the same bounded set of completions as HCD_SUSP_TAKEN and HCD_SUSP_ITAKEN, including report-only actions. No locked allocation is introduced. Core uses ClaimedWake for counters and XhciSuspWakeCount. Publish: work context, no contract lock, cannot fail, exactly once for each nonempty receipt immediately after its hold. It consumes the token and enqueues or wakes the Windows workers. A START with no pending active request still reports the active state synchronously in publication after releasing the controller lock. It claims ownership of no request for that report. Request completions and client callbacks run on their existing workers. Stop drains both unpublished reservations and published work before references are released; it cannot close admission between claim and hand-off without accounting for that receipt. Core does not inspect or free a host token. An empty receipt is harmless. A no-client host implements Read as false and Commit/Publish as empty operations.

The QEMU endpoint-state substitution in EpState keeps its existing xHCI-part injection seam until record 0082 section 4 replaces it; no kernel injection type crosses this cut. Existing services supply controller locking, atomic log budgeting, RdcuSvcStall, RdcuSvcClockMs, deferred progress and RdcuSvcWakeWork. EP0, command, port and hub operations use existing core functions. Hold keeps its minimum by short RdcuSvcStall(50) calls and advances SuspClockMs only after all steps, as today. HcdSuspDelay(host, ms) is an xHCI list (a) service called in work context without a lock. Windows answers it with the existing relative non-alertable delay, independent of the controller cancel word. The off host answers with RdcuSvcSleep. ArmDrain and Poll measure the original bound on RdcuSvcClockMs with unsigned subtraction across wrap. Windows floors interrupt time to milliseconds. The executor uses the original threshold on the host reading without adding a resolution step to the bound. The reading can differ from real elapsed time by less than one ClockResolutionMs step, including on a host that rounds to the nearest step. Each loop tests the sample before the deadline, as before, and uses the old 1 ms EP0/root or 10 ms hub delay between samples. Requested sample delays never advance SuspClockMs. This uses the work clock rather than the retry clock. A host that parks work during its delay must resume the same work sequence before another link step can run.

### 2.2 Entries and list retirement

New part entries, declared in rdcuxhc.h:

```c
void RdcuXhciSuspConfigure(RDCU_CTL *ctl, RDCU_U32 found,
                           RDCU_U32 value, RDCU_BOOL hostReady);
RDCU_BOOL RdcuXhciSuspDefers(RDCU_DEV *dev, RDCU_BOOL abortOnly);
```

Configure: start/work context, no lock on entry, takes/releases controller lock, before notifications or suspend service start. The initial reader caches requested policy in the host, provisions completion workers using that requested policy, then calls Configure with actual readiness before the core start. It must not turn off provisioning by asking for readiness before workers exist. The second start-values read reuses the latched provisioning outcome. found is absent/DWORD/other type; preserve the three-way read counter. Only DWORD 1 and hostReady enable; failure to provision workers cannot be undone by a second settings read. Defers: work or deferred context with the controller lock held, or serialized work with records stable; nonblocking, takes none; same link-state/abort-only predicate as HcdSuspDefers. Step 1 uses a Windows wrapper while the host owns the slow queue. After record 0080 takes the queue, it uses XhciSuspLinkActive before giving back the owed function releases and the common XhciSuspDefers predicate afterward. The queue passes its decoded abort kind and calls XhciSuspCfgEnter directly. The Windows wrapper and the part list rows for RdcuXhciSuspDefers and XhciSuspCfgEnter then retire. No new RDCU_CORE member. Existing internal moved functions change their controller argument to XHCI_CORE, never recover a Windows controller from it.

List (a): in step 1 remove DeviceInit, LinkActive, DeviceGone, CfgEnter and controller down/up bodies from xhci_adapt_off.c when the common core definitions and Windows callers land together. In step 2 remove CfgExit, Service, OwnsPort, RootSample, HubSample and SsHubSample after their mixed cuts use typed services. Route XhciSuspEdgeNotification directly to the common executor in step 2 (`xhci_suspedge.c` 65-76). HcdSuspNotificationLocked has no definition in xhci_adapt_off.c at this base; it is not a list-(a) row to claim removed. The enabled edge currently calls the Windows body, while the off build has no such enabled call. Delete the Windows body only when the common target is linked for both builds. Retain feature-off policy through zero clients/disabled Configure, not duplicate executor bodies. New neutral host services have off implementations, so hosts without selective suspend still link. List (a) is the file, not a guessed function total.

List (b): add the two new entries; convert Windows Defers callers. Remove XhciSuspAdvance, Begin, Decide, Evidence, FwOpen, FwReceive, FwTake, Gone, Latch, LinkInit, ObserveHub/Root/SsHub, RootEvidence, HubEvidence, SsHubEvidence, SsArmed, U3Issued, Uncertain, VerifyHub/Root/SsHub and WakeCount only when the all-Windows call scan finds none. Keep XhciSuspDoorServes for the intact door wrapper; keep Admit, Caps, Claim, DxStale, EpisodeEnds, Eligible, IdleBatchReady, IdleClaim, IdleSettle, IdleSubmit, ParentWant, PhaseAllowed, Publish, Handoff, WaitWakeAdmit and WakeClaims wherever remaining Windows request/callback code uses them. Shared register, command, hub, lock and logging entries are not deleted on this feature's account alone.

List (c): retire only executor-exclusive accesses after the same global scan: SuspClockMs, SuspFuncs and its decision fields, SuspWakeDue, pipe SuspStopWatch/SuspStopUntouched/SuspendPause and machine fields after their host writers move. Keep Susp.State/Armed and fields read by door/counters/PDO admission, FwFirsts/FwCapable/FwArmedAll where snapshots or host ownership still read them, PowerEpoch/PowerDown for settlement/admission, SuspOn for worker provisioning and DNCTRL startup, SuspIdle for host idle readiness, QemuSuspHoldDx for the host injection, and counters still written or read in Windows. Replace moved slot-fact accesses by Read/Commit, not direct access to core scratch arrays. `scripts/xhci-part-lists.py` and check-surface validate the resulting rows rather than enforce an invented total reduction. New entries are on (b); they are not off bodies on (a).

## 3. Settings

`RdcUsbSelectiveSuspend` stays in the same device-key path via hcdReadDword (`rdcu_hcd_ctl.c` 116, 701-710): only DWORD 1 enables, other values/types and absence disable, INFs still write their existing 0. Host passes found/value and worker readiness through Configure; read/switch counters and log text stay equivalent. The start's second read (4369-4395) preserves a worker-provisioning disable; DNCTRL uses the effective switch. No setting name, range, default, path or INF changes.

`RdcUsbQemuSuspHoldDx` (244, 2963-2966) remains a test-build value: host Commit applies its existing hold to completion claims, core never reads an IRP marker. `RdcUsbQemuThreadRefCb` (`rdcu_hcd_susp.c` 4453-4457) remains in callback-thread reference plumbing and has no core setting slot. The done worker's grower uses fixed constants and system time only in Windows; it is not a link-machine clock to move. Command timeout and tolerance settings consumed by existing command/control engines keep their readers and routes without a second suspend reader. This record adds no DOS setting default; the existing off default remains until a host supplies enabled policy and eligible client facts.

## 4. DOS

Each row is a moved piece or an explicitly retained boundary. AS IS refers to the resulting portable body with the already required contract host services implemented, not the Windows source unchanged.

| Piece | DOS use | Why |
|---|---|---|
| DeviceInit, LinkActive, DeviceGone | AS IS | core link lifetime and counters |
| ControllerDownLocked, ControllerUp | AS IS | core epoch/admission and controller lock |
| Serves/ChainLength/Ss cut | NEEDS HOST SERVICE RdcuSvcXhciSuspRead | client count, speed and intent |
| Read/Own/ArmedAll/FwNote cut | NEEDS HOST SERVICE RdcuSvcXhciSuspRead | portable client identity and masks |
| DecideOne and Run | AS IS | existing pure functions on work entry with normalized facts/actions |
| GateClose and GateOpen | AS IS | core pauses, endpoint contexts and stream doorbells |
| Hold/ArmDrain | AS IS | existing stall, clock and deferred pump |
| Pause between samples | NEEDS HOST SERVICE HcdSuspDelay | a short delay |
| Request/Control/Arm | AS IS | existing EP0 outcome path |
| Rewind/StopWatch/StopUnwatch/Stop | AS IS | core ring evidence, commands and rewind |
| FuncSuspend/SsArm/SsDisarm | AS IS | interface requests and acknowledged masks |
| HubFailed/FwOpenNow/U3 | AS IS | core ports, hubs and notification window |
| Poll/Signal/U0 | AS IS | timed samples use HcdSuspDelay and existing clock and port/hub access |
| EndLocked/ClaimDue policy | NEEDS HOST SERVICE RdcuSvcXhciSuspCommit | apply intent outcomes and return actual claims |
| Owner/OwnsPort/RootSample | AS IS | core topology and evidence |
| HubSample/SsHubSample/Sample | AS IS | core evidence and neutral generation |
| NotificationLocked/FwDrain | AS IS | core slot lifetime and work wake |
| CfgServes/CfgEnter/Count/CfgExit USB half | AS IS | descriptors, scratch and GetStatus |
| Claim/publication/capability settlement cut | NEEDS HOST SERVICE RdcuSvcXhciSuspPublish | host action hand-off after unlock |
| PDO idle detection, wait-wake and D-IRPs | WINDOWS-ONLY | requests, cancellation and power reports |
| Done/grow/callback workers and quarantine | WINDOWS-ONLY | Windows callback lifetime and joins |
| SettleStale/Latched and UnlinkLocked/Finish | WINDOWS-ONLY | Windows slots and completion ownership |
| DoorServes wrapper and user door | WINDOWS-ONLY | door presentation; pure predicate already core |

DOS reuses the link machine with existing timer, sleep, work-wake and EP0 services. Its client policy supplies the named neutral facts/actions before enabling the feature. No new generic timer or OS power subsystem is required. A nonblocking DOS callback may be dispatched by its work pump after hand-off; Windows workers' lifetime is not copied into DOS.

## 5. The buildable steps

Each is a paired core/Windows change following record 0050 pair 2. First core unit/header and build lists plus tests; then delete Windows bodies, convert callers, reconcile provenance and advance Windows' core pin to that paired core commit. No step leaves two authoritative link machines. Each passes section 6 before the next; records drafted in parallel are dependencies, not implemented facts.

1. Add `src/xhci/xhci_suspctl.c` and `.h` beside xhci_susp.c, core and Windows build lists, typed services/entries, Windows/off implementations and next minor. Move the controller bodies identified in section 1.2, ConfigEnter and notification counter support. Bridges still feed old mixed callers. Keep policy off without facts. Introduce Configure without changing worker provisioning. Remove replaced list-(a) bodies only with their common definitions linked in every image. Feature-off tests still start/stop and link.
2. Move all measured controller portions of the link executor, Service, samples, notification and CfgExit; call XhciSusp directly. Translate PDO access to section 2 transactions and consume receipts at the source points. Convert Windows callers to common core or part entries, deleting moved bodies. Move pipe gate, stop/rewind and function-wake policy with this unit; retain client slots in Windows. Wire the enum pass's existing suspend position, not a second work pass. Preserve minimum waits, polling bounds, EP0 outcomes, fault/cycle and undefer order. Retire only rows with no host reach.
3. Audit settlement last: retain SettleStale/Latched and Unlink* in Windows, using the common epoch and departure. Retain completion/callback workers and drain/abandon/joins. Test receipt ownership through removal/stop, then remove temporary forwarders and obsolete permissions. Keep the door wrapper and mode-4 lifecycle calls intact. Finish the ranges and paired pin. The guest readings run with the final split regression set. This step does not claim Windows settlement moved.

Add `src/hcd_susp.c` to hcd-ranges.json and place every one of its 4339 pinned lines once, as core or host. Record differences in Windows' 4562-line file as edits/permitted adaptations against source ranges; never pin working-file coordinates. Include affected `src/hcd.h` fields and callers' pinned files where needed; repartition existing sources' ranges without duplication. New ABI/adapter code has new_files or written_new entries with this record's reason, not fabricated source origin. Reconcile overlapping permitted regions in both repositories, keep Windows-only portions and remove superseded permissions only as code moves. Preserve notices and update legal-provenance/arrival manifests by fragments. Both comparisons independently give zero differences.

## 6. How it is checked

Run the core host suites with MSVC 6 and Open Watcom 2, zero failures, including `tests/xhci98/test_susp.c` and `tests/host/test_xhci_suspedge.c`. Add `tests/host/test_xhci_suspctl.c` (actual executor with fake clocks, EP0, commands, topology and clients), rdc-usb-windows's `tests/host/test_xhci_suspbridge.c` (Read/Commit/Publish and host ownership) and ordering checks in `test_x98_enumport.c` (unpowered deferral and invalidation before the powered link pass). The executor suite lands in step 2. The Windows bridge and powered-pass ordering checks land in step 3. Record 0082 section 3 owns the mode-4 lifecycle checks. Retain Windows suspend worker/cancel/callback tests and run them with the real new adapter, not a model completing everything inline.

Cover USB 2/SuperSpeed, root/downstream hubs, off/no-client, composite-parent exclusion, last-client sleep, active intent during suspend, partial arm/disarm, stale acknowledgement, notification before/inside/after window, slot reuse, lost clear, all-ones read, EP0 busy/stall/not-sent/abandoned, clean abort/ALONE, stream restart, clock wrap/coarse resolution, cancellation, parked continuation and one-shot publication. A deliberately early fake sleep must not defeat Hold's minimum or extend an elapsed deadline by repeated requested sleeps. Keep the source's xHCI section 4.6.9 rewind evidence rule: no speculative rewind on control, isochronous or streams.

Bridge/order tests require actual claim counts, cancel winning, generation replacement, capability loss on configuration failure, worker-provision failure followed by the second settings read, wake watermark/latch order, callback waiting for active intent, blocked completion plus a second completion, callback never returning, stop between claim/publication and removal before completion returns. Receipt references drain once; unpowered settlement needs no powered work pass.

Compile altered copies and require failure for each: completing wake inline on the work entry; swapping notification take and slot read; counting a requested claim when cancel won; clearing every armed bit after one disarm; opening the gate on uncertain/aborted stop; cycling a replacement generation; replay before keep acceptance; advancing dwell time after an incomplete stall; advancing dwell time on a sample delay; reading facts without the lock; publishing under the lock; dropping an unpublished receipt on stop; undoing host-ready disable at the second settings read; accepting FUNCTION_WAKE after window closure. Keep test_susp's exhaustive callback/cancel vectors.

Each step runs `python scripts/gather-fragments.py check`, text/settings/list/rule checks, xHCI part list generation/check and Windows check-surface. Core `scripts/arrival-usbnt/ranges.py check --map scripts/arrival/hcd-ranges.json` and Windows `scripts/arrival-wdm/arrival.py` comparisons both report 0 differences against pinned source with explicit permitted lists; run core whole-file arrival comparison too. Build core images and all four rdcuxhci.sys images (x86/amd64, release/qemu), imports unchanged against the pre-move baseline. Check setting names/paths/types/ranges/defaults, diagnostic strings and INF text unchanged.

The maintainers run the guest checks once with the final split regression set. That set records QEMU emulator readings on Windows 98 SE, 2000 and 7 x64, using portable guest jobs: enabled/disabled suspend, host resume, remote wake, downstream hub, composite client, unplug/removal during suspend, refused arm, uncertain timeout, callback waiting for D0 and controller sleep/recovery. Read traffic after wake, gates and counters; 98 SE specifically proves no enum-thread deadlock. State model limits; an unsupported wake/callback leg remains unobserved until a suitable custom model supplies it. These are emulator readings, not physical-machine readings. Record counts and any single reading explicitly in docs/testing; do not tick task 2.11 from this draft.

## 7. Risks and the other moves

The controller lock crosses facts/decision/commit only, never EP0, commands, sleep, publication or callbacks. Preserve PdoListLock-before-controller-lock in host settlement; services cannot reverse it. Preserve SuspDoneHolds from claim through hand-off/drain, and PowerPending/IdlePending until completion returns. A receipt does not permit early client release. Provision token storage before claims; disable the feature rather than start half provisioned.

Record 0082 is the other half of the resume decision (question 1564): it owns keep walk/eligibility, portable client observation and retained-device/endpoint replay eligibility; this record owns selective link state, function-wake window and pipe gate. A wait-wake/armed/arm-now client remains suspended for keep eligibility until host facts say otherwise. Share identity and observation vocabulary, but never alias a transient suspend array as a keep snapshot. Keep/invalidate precedes link service (`xhci_enumctl.c` 8221-8277 and 8453); no restart or undefer bypasses a failed keep or invalidated device.

Record 0078 precedes this move. Burst/recovery own controller reinitialization and terminal choices and cannot compete with a link sequence on the powered work sequence. Controller down advances PowerEpoch and bars admission first; stale host requests settle unpowered. Recovery invalidates/keeps devices before a new selective pass. Preserve latched resume's mode-4 re-arm before changing resumed failure state (`rdcu_hcd_retry.c` 581-632). An uncertain link stays gated and cycles once; it is not a new controller retry or an optimistic gate reopen.

Record 0082 section 3 owns mode 4's watchdog and message lifetime. Keep HcdMsg4Suspend after RdcuCtlSuspend and before SettleStale, and HcdMsg4Resume before RdcuCtlResume in normal controller resume (`rdcu_hcd_power.c` 442, 453, 492); keep the latched-retry call at `rdcu_hcd_retry.c` 606. Post-resume failed re-arm is latched after core resume so reinitialization cannot erase it. These sites are in controller power/retry, not rdcu_hcd_susp.c: this move neither relocates nor invents them. Mode-4 loss remains a resume terminal, not a USB wake or arm refusal.

Record 0080 supplies undefer/queue and failure hooks. Record 0076 supplies delivery/progress. Record 0082 section 1 owns the quirk readers, section 3 the mode-4 move and section 4 the generic injections. The lane builds the link executor after 0080's queue. Hardware state, client intent and windows race even on one CPU; monolithic DOS does not remove the locks.

## 8. Questions

1560. **The first seam bodies** (section 1.2 and 5). (a) move controller bodies first and split mixed samples, Service and CfgExit through typed transactions; (b) move the entire estimated PDO-free list unchanged; (c) leave the whole seam in Windows. **Recommended: (a)**: CfgExit and samples demonstrably reach PDO ownership; the split keeps the first core step buildable. Decided under the maintainers' standing instruction, its recommended option, not the maintainers' own choice; [an independent review] agreeing: (a).

1561. **The link executor and completion boundary** (section 1.3, 1.4 and 2). (a) move the link machine with neutral facts/actions and retain independent Windows completion/callback workers behind Publish; (b) run Windows completions and callbacks on the single core work entry; (c) leave the link executor in Windows. **Recommended: (a)**: the recorded wake deadlock and nonreturning callback lifetime forbid (b); core link progress itself belongs on the work entry. Decided under the maintainers' standing instruction, its recommended option, not the maintainers' own choice; [an independent review] agreeing: (a).

1562. **Settlement last** (section 1.4 and 5). (a) audit last and retain SettleStale/Latched and UnlinkLocked/Finish in Windows; (b) move PDO settle lists into core behind opaque request pointers; (c) duplicate ownership in both repositories. **Recommended: (a)**: these functions settle Windows slots/cancellation while reusable epoch and predicates are core logic. Decided under the maintainers' standing instruction, its recommended option, not the maintainers' own choice; [an independent review] agreeing: (a).

1563. **Windows admission and the door** (section 1.4 and 3). (a) retain PDO idle detection, wait-wake, D-IRPs, power plumbing and intact DoorServes wrapper; (b) move Windows representations into core; (c) disable selective suspend and the door. **Recommended: (a)**: typed facts carry portable intent without changing Windows client behavior or the door dependency. Decided under the maintainers' standing instruction, its recommended option, not the maintainers' own choice; [an independent review] agreeing: (a).

1564. **The resume keep boundary** (section 7). (a) 0082 owns keep eligibility/walk and this record owns selective link/gate; preserve keep/invalidate before link service; (b) combine both into one request-specific machine; (c) restart endpoints before the keep result. **Recommended: (a)**: stable identity and ordered decisions prevent replay onto a rejected or replaced device. Decided under the maintainers' standing instruction, its recommended option, not the maintainers' own choice; [an independent review] agreeing: (a).

1565. **Retry and mode-4 order** (section 7). (a) preserve controller-down/epoch, retry recovery and mode-4 Suspend/Resume sites with terminal order; (b) re-arm mode 4 after unrestricted link restart; (c) treat failed mode-4 re-arm as USB arm refusal. **Recommended: (a)**: controller terminals and uncertain links have different ownership; existing re-arm/loss-latch order survives reinitialization. Decided under the maintainers' standing instruction, its recommended option, not the maintainers' own choice; [an independent review] agreeing: (a).

1566. **Portable facts and waits** (section 2-4). (a) version typed Read/Commit/Publish and Configure/Defers at the next minor with existing time/progress services; (b) export request addresses and OS power values; (c) infer client state without a contract extension. **Recommended: (a)**: atomic portable intent, actual claims and post-lock receipts preserve cancellation and permit DOS use. Decided under the maintainers' standing instruction, its recommended option, not the maintainers' own choice; [an independent review] agreeing: (a).

1567. **Acceptance of the paired move** (section 5-6). (a) require host suites and altered-copy failures, both comparisons at zero, four unchanged-import images and final QEMU readings on 98 SE, 2000 and 7 x64; (b) accept a core compile alone; (c) tick task 2.11 on drafting this record. **Recommended: (a)**: regressions cross the host cut and need paired ownership/order checks. Decided under the maintainers' standing instruction, its recommended option, not the maintainers' own choice; [an independent review] agreeing: (a).
