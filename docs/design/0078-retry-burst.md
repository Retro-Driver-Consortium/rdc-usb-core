# 0078: the retry's burst (contract 0.27)

Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). Written before its code; nothing is built and nothing was run for it. Its questions 1528 to 1531 are decided under the maintainers' standing instruction, each by its recommended option, not the maintainers' own choice; [an independent review] agreeing with each. The words in brackets stand in for a name in the instruction as given.

**What asks for it.** rdc-usb-windows's question 1910, the maintainers' decision ("we should move"; "better now than later"): task 2.11's remainder is release 1. Each of the thirteen features of its record 0060, section 5.1 moves into this repository by a record of its own (this repository's question 1195). This record moves the retry's burst. rdc-usb-dos, release 2, is a monolithic driver combining the cores and must reuse this logic. The moved logic carries no Windows assumption: no IRQL, IRP, PnP or power request, MDL, DMA adapter, registry, system time, kernel thread or NTSTATUS. It reaches the host through the contract's services or the xHCI part alone. What is Windows' alone stays in rdc-usb-windows.

**Its numbers.** Record 0078; questions 1528 to 1531 used, 1532 to 1535 unused. The contract stays 0.x through release 2 (maintainers). At integration this record takes 0.27, after record 0076's 0.26; its references and both hosts follow that number. The move follows 0077 and precedes 0079 in the lane plan.

**Its base.** rdc-usb-core dev `a8ff0f37`, contract 0.25; rdc-usb-windows dev `1d00e07d`. C paths below are this repository's, W paths are rdc-usb-windows's. Coordinates are current files at these bases unless explicitly called pinned source coordinates.

**What was read.** The core's AGENTS.md; the design index and records 0071 to 0073 for form; scripts/README.md, "The shared lists' fragments", and existing design-index and roadmap fragments. The lane plan and inventories A section 3 and appendices B to D, B section 5, C's mode 4 inventory were read as leads, with the retry facts verified in the files below. These inventories are working inputs, not provenance authorities.

- C: `src/include/rdcuhost.h` 99-100, 867-882, 987-1008 (version, controller lock, clocks); `src/include/rdcuxhc.h` 1-172 (the part and its three lists); `src/xhci/xhci_adapt_off.c` 281-305 and searches for the five injection names; `scripts/rules/xhci-part-entries.txt` 428-448, 491 and retry/helper searches; `scripts/rules/xhci-part-state.txt` 525-545 and related state searches.
- C: `src/xhci/xhci_retry.c` 1-718, `xhci_retry.h` (types, units, contexts and declarations), `xhci_retryctl.c` 1-114 and `xhci_retryctl.h` (whole); `xhci_ctl.c` retry call sites 226-282, 392-405, 664, 897; `hcd_svc.h` 187-190. `scripts/arrival/hcd-ranges.json` source identity and every `src/hcd_retry.c` partition; `tests/xhci98/run-host-tests.cmd` 420-422.
- W: `src/wdm/rdcu_hcd_retry.c` 1-645 (whole); `rdcu_hcd.h` 1255-1266, 2740-2752 (evidence and declarations); `rdcu_hcd_ctl.c` 187-193, 676-693 (settings), `rdcu_hcd_power.c` 477-496 (resume caller), `rdcu_hcd_door.c` at 2715 (lock-held status caller); `rdcu_hcd_inj.c` 711-780 (ones, port and hold providers); `docs/design/0060-rdcuxhci-onto-the-contract.md`, section 5.

This is a design, not a report of a build or guest reading. The source partitions below were read from the map; new pins must be computed from the pinned source during implementation, not from the current W files.

## 1. What moves and what stays

C means controller logic moved, W Windows plumbing retained, M a mixed function with its cut stated. Every row in this table names W `src/wdm/rdcu_hcd_retry.c`.

| Function and current lines | Cut and destination |
|---|---|
| `hcdRetrySeconds` 48-54 | C: rounding and saturation, internal in `src/xhci/xhci_retryburst.c` |
| `hcdRetrySysNow` 60-66 | M: Windows keeps `KeQuerySystemTime` and the shifts in the service provider; core calls `RdcuSvcClockUnits` |
| `hcdRetryInputsLocked` 75-116 | M: host supplies only section 2's facts; terminal derivation, core flags, slot scan and proofs move to retryburst |
| `hcdRetryManaged` 121-137 | C: managed-port map and count, retryburst |
| `hcdRetryFeed` 143-159 | C: location observers, break before sample, retryburst |
| `hcdRetryBreakAll` 164-174 | C: discard evidence and continuity, retryburst |
| `hcdRetrySweep` 184-323 | M: admission, short port holds, reads, generation checks, discard and feed move; five named test seams retain host providers pending 0085 |
| `HcdRetryStart` 327-349 | C: initialization, evidence reset and value note move behind setup entry |
| `HcdRetryThreadStep` 360-460 | M: observe/clean/sweep/due/arm move; current host facts and clock become services, wake becomes `RdcuSvcWakeWork` |
| `HcdRetryCommitLocked` 471-531 | M: hook calls retained through part; admission, read, revalidation and latch writes move into recovery's existing lock hold |
| `HcdRetryRecoverEndLocked` 539-570 | C: burst accounting and failed-resume completion with MarkGen, core internal |
| `HcdRetryResumeLatched` 581-632 | M: admission 593-594 and core writes 618-629 move; message eligibility 595-596, re-arm/loss/bar clearing 602-614 and SuspendHaltProven 616 stay host |
| `HcdRetryStatusLocked` 637-645 | M: core calculation uses the clock service; door transport and its controller-lock hold stay host |

W `src/wdm/rdcu_hcd.h` 1260-1266's RetryPort, RetrySweep, RetryManaged, RetryFeed, RetryHaveLast, RetryLast and RetryBreak move into C `src/xhci/xhci_core.h`. The evidence arrays and stamps are the controller work sequence's alone. RetryBreak is published and consumed under the controller lock. The extension's Retry remains where it is; no duplicate machine is introduced.

`xhci_retry.c` remains the pure decision unit; `xhci_retryctl.c` retains its revalidation, deferral, attempt, stop, leave, power and release-proof helpers. Their old comments about what stays host are updated. The new retryburst unit and header hold orchestration; all Managed/Feed/Break/Sweep/Start/ThreadStep/Commit/RecoverEnd functions become internal core calls, taking core state rather than a Windows controller. No new thread, timer or work item is added.

## 2. The contract and the xHCI part

### 2.1 Elapsed units (question 1528)

```
RDCU_U32 RdcuSvcClockUnits(void);
```

Add to `rdcuhost.h`, with the next minor and an explicit addition to the controller-lock service whitelist. One unit is exactly 2^20 times 100 ns, or 104.8576 ms. The result is the low 32 bits of the count of complete units, modulo 2^32 (a wrap after about fourteen years); epoch is host-defined and stable through a running lifetime. Context: any, including with the controller lock held; never waits, never acquires a contract lock, cannot fail. It advances across host sleep and interrupt-off time. It is not `RdcuSvcClockFine` or a statistics sample.

Windows implements the existing expression `((RDCU_U32)HighPart << 12) | ((RDCU_U32)LowPart >> 20)` after its system-time query. This preserves its quantization and corrections as well as its sleep behavior. The service does not promise monotonicity: an adjusted source can jump forward or backward. Core keeps unsigned subtraction, so a backward correction reads as a very long interval, exactly as `XhciTolRetrySysElapsed` does today (131-134). No rebasing or smoothing is added. DOS may supply a nondecreasing tick-derived count, but must account for sleep and interrupt-off elapsed time and convert to these exact units without cumulative truncation; a tick that simply stops during sleep does not meet this service.

The tolerance clock's nominal 100 ms ticks remain separate. LatchStamp/LatchWait and LatchSys retain their two-clock tests, floor, wrap and deadline precedence. `RdcuSvcClockMs` has a different rate, wrap and monotonic promise and no explicit sleep promise; dividing it by 100 cannot preserve every deadline or correction. Existing hosts and compile fakes implement the new symbol even when they never enable retry.

### 2.2 Live host facts (question 1529)

```
typedef struct RdcuRetryFacts {
    RDCU_U32 MessageLost;
    RDCU_U32 MessageBarred;
    RDCU_U32 MessageQueryReleased;
    RDCU_U32 MessageRemoval;
    RDCU_U32 Powered;
    RDCU_U32 SuspendedWhilePowered;
    RDCU_U32 Started;
    RDCU_U32 WindowLive;
    RDCU_U32 LifetimeAdmitted;
} RDCU_RETRY_FACTS;

void RdcuSvcRetryFacts(RDCU_HOST *host, RDCU_RETRY_FACTS *out);
```

Each field is 0 or 1, completely filled on every call. Context: work or deferred, controller lock held; no wait, allocation, re-entry, contract-lock acquisition or call into the core. The caller supplies the entire output; no pointer is retained. Add the service to the controller-lock whitelist. All publications it reads must share that lock or have lifetime exclusion already established by the caller. This service describes current host admission, not a start-time promise.

Windows maps MessageLost/Barred/QueryReleased/Removal to its Msg4 fields; Powered to its D0 equality, SuspendedWhilePowered to SuspendedInD0, Started to ControllerStarted, WindowLive to BarVa non-null, LifetimeAdmitted to its Plug and Play started state (PnpState equal to HCD_PNP_STARTED). They cross as facts, never as Windows enums. Started is separate from WindowLive because the healthy predicate at W 427 tests ControllerStarted alone; sweep admission at W 96-99 additionally tests the window, the core STARTED flag and ResourceBase. Combining them into one fact would change the healthy predicate.

The core reads CommonBufferPinned, extension flags, ShutLatched, Leave/LeaveGen, ThreadStop, CmdWaitLeave, SlotsInvalidated/Unproven, ReleaseProved, TerminalReleased, SlotDevice, ResumePhase and MarkGen itself. It derives terminal with MessageLost, rather than asking the host to compute core state. Device records remain stable on the work sequence; per-port holds retain DevicesLeft from the initial scan while all volatile host facts are refreshed. After record 0084 the message facts that its judge owns are read from core state; remaining host lifetime facts still come through the service, and unused message members are retired at that contract change, never shadowed in two owners.

### 2.3 Part entries and resume ordering (question 1531)

Declare these in `rdcuxhc.h`; implementation resolves the handle privately. None returns NTSTATUS or requires a host controller structure.

```
void RdcuXhciRetrySetup(RDCU_CTL *ctl, RDCU_U32 found,
                        RDCU_U32 raw, RDCU_U32 scale);
RDCU_U32 RdcuXhciRetryStatusLocked(RDCU_CTL *ctl, RDCU_U32 *value,
                                  RDCU_U32 *tries, RDCU_U32 *nextS);
RDCU_U32 RdcuXhciRetryResumeAdmitLocked(RDCU_CTL *ctl);
void RdcuXhciRetryResumeCommitLocked(RDCU_CTL *ctl);
```

Setup: work, start serialized before work begins, no contract lock held; initializes and logs as Start did, taking the controller lock only for the existing log path. `found` is the existing absent/DWORD/other-type category, `raw` the unmodified reading, `scale` the normalized divisor. It cannot fail.

StatusLocked: work or deferred, controller lock already held, no wait or recursive acquisition. Outputs all three status words using core tolerance time and ClockUnits; returns 1 only for EXCLUDED, preserving the door's RETRY_NEVER answer. Door holds the same lock around its whole reply.

ResumeAdmitLocked: work on the serialized resume path, lifecycle exclusion held before the controller lock; no wait. Reads fresh facts and core inputs; returns 1 only when the current forResume admission passes and neither MessageQueryReleased nor MessageRemoval is set. It writes no resumed state.

ResumeCommitLocked: work in the same serialized resume operation, lifecycle exclusion then controller lock held, no wait. Reproduces W 618-629: clears suspended/saved state, clears resume invalidation/keep flags, marks FAILED, advances MarkGen, marks ResumeFailed, breaks clean time, sets RetryBreak and logs. It is called only after a successful Admit and successful host re-arm (or no message delivery). It is an ordered completion of that admission, not a second independent admission with new side effects.

The Windows bridge takes Admit in a short hold, releases the controller lock, then calls HcdMsg4Live/Resume and latches a failed re-arm with the existing reason. It clears Msg4Barred in its own short hold after success, clears SuspendHaltProven outside the hold, then calls Commit in the final hold. Its outer lifecycle exclusion spans the sequence. Do not move re-arm into the core, introduce an unlocked state commit, or add a new revalidation after re-arm that changes this sequence. DOS calls Admit then Commit on its serialized lifecycle path with no message operation.

### 2.4 Test points and list retirement (questions 1530 and 1531)

**Verified correction to the plan's wording:** none of these five names is currently defined by `xhci_adapt_off.c`. `HcdInjResetAnswer` is already declared by `hcd_svc.h` 187-190 and called by core reset paths; the other four become core calls with this move. Add the missing off definitions to list (a), preserving their names and existing host providers until 0085. "Kept" means keeping those providers, not claiming five existing off definitions. No generic test service is added to `rdcuhost.h`.

| Part service signature in existing core types | Context, locks and off answer |
|---|---|
| `ULONG HcdInjResetAnswer(PXHCI_EXTENSION ext, ULONG opOffset, ULONG value)` | Preserve existing reset callers' contexts; retry calls under controller lock; never waits; returns value |
| `VOID HcdInjSweepBreak(struct _HCD_CONTROLLER *host)` | Work sequence, lifecycle exclusion held, controller lock released between port holds; no new wait; no action |
| `ULONG HcdInjRetryPortsc(struct _HCD_CONTROLLER *host, ULONG port, ULONG value)` | Work, controller lock held; never waits; returns value |
| `ULONG HcdInjRetryHeld(struct _HCD_CONTROLLER *host)` | Work, controller lock held; never waits; returns 0 |
| `ULONG HcdInjRetryOnes(struct _HCD_CONTROLLER *host, ULONG value)` | Work, controller lock held; never waits; returns value |

The host tag is opaque at this boundary, as existing part services are; no moved logic dereferences it. The host's injection leaf lock may be taken inside the controller lock, never conversely. "Unchanged" for a predicate means no synthetic hold; for a notification, no action. Calls retain XHCI_FLAVOUR_QEMU guards. 0085 replaces providers with core orchestration and retires these list (a) rows only when all core callers are converted.

At the burst cutover remove list (a)'s HcdRetryCommitLocked, HcdRetryRecoverEndLocked and HcdRetryThreadStep off definitions and host definitions together; `xhci_ctl.c` calls internal functions on its core state. HcdCtlStartSettings stays for the other settings; its retry portion calls Setup, including the adapter's absent-values path so DOS gets the same policy.

For list (b), retry-only callers of XhciTolRetryAdmit/Arm/BurstEnd/CleanBreak/CleanPass/CommitAdmit/CommitFinish/DueStep/Healthy/Init/NoteOnce/Observe/PortBreak/ReleaseBits/ResumeEnd/SampleGap/StatusWords/SweepEnd/SweepHold/SweepMissed and hcdRetryRevalLocked disappear behind the entries. Add the four handle entries to the part's documented surface. Regenerate the scanner's legacy entries list; remove an old row only when no host caller remains. XhciTolRetryScale remains while Windows normalizes the QEMU scale. HcdRetryLeave and lifecycle helpers remain if their host callers still exist. Shared lock, read, terminal, location and log helper rows are not removed wholesale.

For list (c), the retry block and its nested rows at 525-545, plus all touched controller/slot/proof/resume fields, lose only accesses actually converted. The door's status words no longer need direct Retry reads, but log/snapshot readers, injections' LeaveGen writer and other lifecycle readers can keep rows alive. Apply 0077's readers first and scan the whole host after each cut; do not infer row removal from moving a writer. Newly moved evidence fields stay internal and gain no host access rows.

## 3. Settings

The path is unchanged: Windows device-key reader in W `rdcu_hcd_ctl.c` 676-693, asked at start through HcdCtlStartSettings, passes found/raw/scale to the part's Setup entry, which calls XhciTolRetryInit. RdcUsbFailedRetrySec retains absent versus other-type versus DWORD, 0 off, valid 2 to 600 and fallback 5. RdcUsbQemuRetryScale retains its QEMU-only read, normalizer and note; production supplies 1. No setting name, range, default, reread point or INF changes. No registry status is passed into the core. Hosts without a registry supply the same neutral categories, including absent with raw 0 and scale 1 for the adapter's default path.

## 4. DOS

| Piece | Classification | Why |
|---|---|---|
| Elapsed deadline floor and status countdown | NEEDS HOST SERVICE RdcuSvcClockUnits | Exact unit and sleep/interrupt-off advancement required; a stopped timer is insufficient |
| Admission, clean-run host inputs and latched-resume admission | NEEDS HOST SERVICE RdcuSvcRetryFacts | Current lifecycle/power facts; DOS supplies zero message facts |
| Managed map, feed, break and sweep | AS IS | Existing register access and controller locks; one work-sequence owner |
| Setup and evidence arrays | AS IS | Neutral values and core storage, no registry |
| ThreadStep scheduling, due and arm | AS IS | Runs in the controller work pump with existing WakeWork; uses the two services above |
| Commit, revalidation and recovery-end accounting | AS IS | Runs inside core recovery's existing hold; same release proofs |
| Latched-resume state commit | AS IS | Serialized lifecycle bridge, no message re-arm on DOS |
| Injection call points | AS IS | Off answers until 0085; named part seams need no kernel facility |
| System-time query implementation | WINDOWS-ONLY | Windows provider detail, replaced by DOS's own elapsed source |
| Message connection/re-arm/loss reporting and SuspendHaltProven plumbing | WINDOWS-ONLY | Host delivery and power integration |
| Registry reads and door transport | WINDOWS-ONLY | DOS supplies values and may consume core status through its own interface |

This specifies required DOS behavior; it does not claim a DOS sleep clock has been implemented or measured.

## 5. Buildable steps

Each step is a core/Windows pair as record 0050 pair 2: core unit/header and build list first; Windows body deleted and callers converted against that exact core commit; Windows core pin updated. Intermediate wrappers forward, never run two implementations. The implementation changes only the appropriate lane fragments of shared maps/lists and preserves notices.

1. Add the clock/facts declarations, lock whitelist and next minor, the Setup and StatusLocked part declarations and forwarding implementations, all host/compile providers, and the retryburst unit/header in every core build list. Windows initially delegates handle wrappers to the existing bodies. ClockUnits uses the existing query expression; RetryFacts reads only host state. Existing images still link, all new symbols resolved. Only Setup and StatusLocked are declared and implemented in this step; the resume entries wait for step 4. The lane decision keeps all four entries at minor 26 in this branch; the step 4 additions complete that minor before integration.
2. Move evidence storage and Managed/Feed/Break/Sweep/Start to retryburst; move setup implementation there and convert start/settings callers. Add missing named off hook definitions and core declarations in the part, keeping host test providers. Delete Windows bodies as each core replacement is wired. No direct host field access remains inside the sweep.
3. Move Inputs/ThreadStep/Commit/RecoverEnd and seconds conversion. The lane decision temporarily exposes the core input calculation as XhciRetryInputsLocked in list (b) for HcdRetryResumeLatched, with one implementation in the core; step 4 retires that entry. Core pre-pass calls Step after containment, and recovery calls Commit/End at the existing sites inside its lock. Replace the wake and elapsed reads. Delete the three retry off providers and Windows bodies in the same pair; no duplicate symbols. Both start paths now initialize the feature rather than silently leaving it OFF.
4. Declare and implement ResumeAdmitLocked and ResumeCommitLocked together with the resume split in this step. Split the resume bridge into Admit and Commit, retaining the host re-arm sequence and saving the admitted terminal privately in the core for the final note, and convert the door to StatusLocked. Delete residual Windows calculations. Regenerate (a)/(b)/(c), retaining every still-used row; update comments and the Windows pin. Follow with the full final host checks below. The lane owner defers every guest reading to the single split regression set at the end.

For every arrived body or field, extend `scripts/arrival/hcd-ranges.json` over original xHCI98 source lines at commit `044021d0178de83f8c6b0818bc3aa1ecc10cc2f5`, not these current Windows line numbers. The present `src/hcd_retry.c` source has 720 lines: core partitions 110-126, 540-546, 548-553, 594-610, 612-625, 627-636 and 698-707 already feed retryctl; all other lines are currently host partitions. Repartition those host intervals and `src/hcd.h`'s evidence declarations, retaining every pinned source line exactly once, host or core. Compute exact new range SHA-1s from that source, list type/linkage/service edits with reasons and pins, and register written-new headers/wrappers in the map/plan. Do not use a current 645-line file as a 720-line source map.

Reconcile Windows permitted regions against the moved source: current retry regions name original lines 161, 164, 389 and 463. Remove or split overlapping regions and place each retained adaptation on its owning side; no broad exemption for the whole burst. Core changes to arrived xhci_ctl/retry units require permitted-adapt entries, separate from arrival-only differences. Update host field-path rules for moved evidence and keep both comparisons responsible for each source line. Implementation computes and verifies new pins before retiring old regions; this draft invents none.

Step 2 interim surface, under question 1531: while ThreadStep is host-owned, list (b) temporarily exposes XhciRetrySweep, XhciRetryBreakAll and XhciRetryTakeBreakLocked until step 3, and XhciRetrySetBreakLocked until step 4. List (a) temporarily exposes hcdRetryInputsLocked until step 3 moves the input calculation behind RdcuSvcRetryFacts. These are forwarding seams over one owner, not duplicate implementations. The handle-only wrappers live in xhci_retryentry.c, an adapter unit; xhci_retryburst.c keeps the controller orchestration visible to the first link.

## 6. How it is checked

Implementation adds `tests/host/test_xhci_retryburst.c` and `test_xhci_retryresume.c`, wires them into `scripts/test-usb.ps1`, and runs with MSVC 6.0 and Open Watcom 2, zero failures. Existing `tests/xhci98/test_retry.c` (run-host-tests.cmd's test_retry) remains the pure algorithm suite; `test_xhci_adapt` checks setup/default wiring and part entry behavior. Fake facts change between short holds, not only before entry. Record results in a testing record, with no guest claim from host tests.

The suites and deliberately altered copies must cover:

- Unit quantization, two-clock floor/deadline ties, status rounding, wrap and backward/forward correction, sleep with no work passes, interrupt-off advancement and QEMU scaling. Catch a ClockMs/100 replacement, wrong shifts and signed subtraction.
- Every admission row, powered/suspended transitions, message loss/bar, lifetime/window disappearance, pinned common memory, unproved release, outstanding slots and CmdWaitLeave. Catch a start-only snapshot, a cached per-port fact and merging Started with WindowLive.
- Managed/unmanaged ports, discarded-whole sweeps, LeaveGen changes after the first hold, no read after rejection, all-ones USBSTS/PORTSC, reset running, gaps, PP clear, break-before-sample, episodes and storm refusal. Catch missing generation comparison, partial observer feed and accidental CSC-as-edge use.
- Commit with recovery's lock continuously held, hook hold/ones, no capability read after all-ones status, unequal/failed seven-read decode, atomic latch/window updates, successful and exhausted bursts, stop ending a burst and leave deferral. Catch moved commit outside the hold, omitted proof or guard checks and duplicate attempt counts.
- Resume Admit/re-arm/Commit order, query-release/removal refusal, no commit after re-arm failure, exactly one MarkGen change before device re-presentation, evidence break and status under the caller's lock. Catch re-arm under controller lock and an unlocked commit. Test each named hook with active host provider and its off answer.

At every pair run the core range comparison (`scripts/arrival-usbnt/ranges.py check --map scripts/arrival/hcd-ranges.json`) and core arrival plans, plus Windows `scripts/arrival-wdm/arrival.py check` against its pinned core: both source/destination comparisons at 0 differences. Run core host suites, contract compiles, rule checks, Windows check-surface and list scans. Build all four rdcuxhci images, x86/amd64 times release/QEMU, with imports unchanged from the base; the new service is an internal host implementation, not a new kernel import. Compare setting readers, value categories, notes and INFs, and run settings and text checks plus `python scripts/gather-fragments.py check`.

After the last pair record QEMU readings on Windows 98 SE, Windows 2000 and Windows 7 x64 through the portable guest jobs: ordinary transfer/enumeration, terminal failure and retry burst, interrupted sweep/leave, status countdown, recovered and exhausted bursts, suspend/resume and the available message re-arm failures. Call them emulator readings, single where single, and say what each guest actually exercised. Missing delivery routes or injections are recorded as missing evidence, never inferred from another guest.

## 7. Risks and ordering

Lifecycle exclusion precedes controller lock; controller lock precedes the host injection leaf lock. Never acquire lifecycle exclusion under the controller lock. Preserve per-port unlocks, DevicesLeft's work-owned stability, and the single-hold commit; a service must not wait or re-lock. Evidence is work-owned except RetryBreak, whose publication is locked. Slot and DMA release proofs remain core-authoritative.

Follow 0077's reader move before pruning state rows. Mode 4's judge moves later in 0084, then injections in 0085; until then current facts and the named seams bridge their owners explicitly. Re-arm remains outside the controller lock and before resumed-state commit. The clock's adjusted-source behavior is intentional compatibility; any future monotonic policy needs its own behavior decision. DOS's sleep accounting is a host obligation, not an excuse to weaken the unit contract. The four image links and the regenerated surface expose any missing provider or premature list retirement before a guest reading.

## 8. Questions

1528. **The retry's elapsed clock** (2.1). (a) Add RdcuSvcClockUnits with exact units, unsigned wrap, sleep and interrupt-off advancement and adjusted-source behavior, retaining Windows' query and shifts; (b) use RdcuSvcClockMs with different rate/sleep/correction semantics; (c) keep the burst Windows-only. **Recommended: (a)**: only it preserves both existing deadlines and system-time corrections while allowing DOS's own source. Decided under the maintainers' standing instruction, its recommended option, not the maintainers' own choice; [an independent review] agreeing: (a).

1529. **Facts at each admission hold** (2.2). (a) RdcuSvcRetryFacts under controller lock, no wait, host facts only, with separate Started and WindowLive; after 0084 read judge-owned message facts in core; (b) a start-time snapshot; (c) pass the host controller into the core and read it there. **Recommended: (a)**: power, window and message lifetime change during sweeps and before commits; core-owned proofs never travel out and back. Decided under the maintainers' standing instruction, its recommended option, not the maintainers' own choice; [an independent review] agreeing: (a).

1530. **Test points while injections stay host** (2.4). (a) Preserve the five names and add their missing list (a) off answers until 0085; (b) add generic RdcuSvcTestHook; (c) remove the injection points. **Recommended: (a)**: preserves each point's context and existing host behavior without a generic service; verified code requires adding off definitions, rather than saying they already exist. Decided under the maintainers' standing instruction, its recommended option, not the maintainers' own choice; [an independent review] agreeing: (a).

1531. **Core burst and the host's remaining entries** (1, 2.3, 2.4). (a) Internal evidence and Managed/Feed/Break/Sweep/Start/ThreadStep/Commit/RecoverEnd, handle setup and lock-held status, two-phase latched resume with host re-arm outside controller lock before Commit; (b) keep host orchestration over the pure retry functions; (c) move Windows power/message dispatch into the core. **Recommended: (a)**: DOS shares the burst, recovery retains its atomic commit and Windows retains delivery ownership; remove list rows only after the last host use is gone. Decided under the maintainers' standing instruction, its recommended option, not the maintainers' own choice; [an independent review] agreeing: (a).

Questions 1532 to 1535 are unused.
