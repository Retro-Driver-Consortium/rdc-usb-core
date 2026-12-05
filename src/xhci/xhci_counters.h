/*
 * xhci_counters.h - the counter block the device matrix reads out of a live
 * guest.
 *
 * The harness reads these words through the QEMU monitor by byte offset, and
 * scripts\vm-matrix\gen-offsets.ps1 measures the offsets by compiling this
 * header under XHCI_HOST_TEST, with no ntddk.h. That is why it is a header of
 * its own and DDK-free: the controller FDO's extension holds kernel objects a
 * host compile cannot lay out, and an offset measured against stand-ins for
 * them would not be the kernel build's. Everything here is a ULONG, so the
 * x86 and amd64 layouts are the same.
 *
 * Embedded in HCD_CONTROLLER (hcd.h) as Counters, zeroed at every controller
 * start, and published by the qemu flavour's identity lines and its
 * XHCI_DBG_VALUE_CHANGED("<label>", cnt-><Field>) sites (hcd_log.c). The
 * labels, not these names, are what matrix-hcd.psd1 is written in; the table
 * that joins them is generated, so a field renamed here renames there.
 *
 * Writers: the controller thread writes the enumeration and select counters
 * plainly (it alone runs those paths); the event DPC writes under the
 * controller lock; a dispatch routine, which holds neither, interlocks.
 * hcd_log.c's poll copies the two the kept controller sequence keeps in
 * XHCI_EXTENSION, which no HCD path increments.
 */

#ifndef XHCI_COUNTERS_H
#define XHCI_COUNTERS_H

#include "xhci_types.h"

typedef struct _XHCIHC_COUNTERS {
    /* Enumeration: the bus's own Enable Slot and Address Device. The speed
     * pairs count each enumeration's successful Address Device once - the
     * port's decoded speed, and the speed the Slot Context it carried
     * decodes to - and never RESET_PORT's re-address of a kept slot. */
    ULONG SlotsEnabled;
    ULONG DevicesAddressed;
    ULONG PortSpeedHigh;
    ULONG PortSpeedFull;
    ULONG PortSpeedLow;
    ULONG SlotSpeedHigh;
    ULONG SlotSpeedFull;
    ULONG SlotSpeedLow;
    ULONG SpeedDisagreements;

    /* The bind: every non-default endpoint a SELECT_CONFIGURATION or
     * SELECT_INTERFACE names, counted once the URB names its interface, ends
     * opened or refused; the causes are counted beside the refusal. */
    ULONG EndpointsOpened;
    ULONG SelectEndpointsRequested;
    ULONG SelectEndpointsRefused;
    ULONG EndpointRefusalsType;
    ULONG EndpointRefusalsParams;
    ULONG EndpointRefusalsPool;
    ULONG EndpointConfigureFailures;
    ULONG EndpointsNoBandwidth;
    ULONG EndpointsNoResources;
    ULONG UrbsMalformed;
    /* A SELECT_CONFIGURATION or SELECT_INTERFACE answered with a failure,
     * once per request, so a select that fails after its
     * endpoints were opened on the controller - SET_CONFIGURATION or
     * SET_INTERFACE refused by the device - or on a malformed record is
     * still a refusal. BUFFER_TOO_SMALL is not one: it is the length probe
     * a client resizes from. Nor is a failure on a device proven to have
     * left its port (hcd_cfg.c, hcdCfgCountSelect): a select racing an
     * unplug is not a refusal. */
    ULONG SelectsFailed;

    /* The controller. */
    ULONG FatalStatus;
    ULONG TransferEventsUnclaimed;
    ULONG InterruptMaskFailures;
    ULONG CommandsGivenUp;

    /* Transfers on the URB path: a TD published is later completed by an
     * event or taken off the ring cancelled. The isochronous three are the
     * transfer engine's per-queue counts, summed as events move them. */
    ULONG TransfersSubmitted;
    ULONG TransfersCompleted;
    ULONG TransfersCancelled;
    ULONG IsoPacketsAnswered;
    ULONG IsoMissedService;
    ULONG IsoPacketErrors;

    /* Hubs. Published at zero until the bus serves a hub, so
     * the matrix's hub rows read a field rather than an absent label. */
    ULONG HubsStarted;
    ULONG TopoDescriptors;
    ULONG TopoDescriptorsBad;
    ULONG TopoHubSlotsMarked;
    ULONG TopoNodesDropped;
    ULONG TopoBehindHubAddressed;
    ULONG TopoBehindHubOpens;
    ULONG TopoBehindHubTooDeep;
    ULONG TopoTtProgrammed;

    /* SuperSpeed, appended so every earlier offset stands. The speed pair
     * counts as the High/Full/Low ones do (the port's decoded speed and the
     * Slot Context's) for the SuperSpeed class; SuperSpeedPlus counts the
     * addressed devices whose trained rate is above Gen 1x1, by rate. Then
     * the link: warm resets written (driver policy and recovery), hot resets
     * the xHC itself carried out warm (WRC seen after a PR), links given up
     * after the warm-reset budget - the device left to its USB 2.0
     * companion, the passive fallback - and SuperSpeed-capable devices (a
     * BOS with a SuperSpeed USB Device Capability) enumerated on a USB 2.0
     * companion port, which is that fallback seen from the other side. It
     * reads no BOS on the USB 2.0 path for this: it counts the held device
     * itself enumerating on its companion, matched by the identity the hold
     * read on the SuperSpeed port. Then the BOS reads that failed, and the
     * SuperSpeedPlus isochronous endpoints refused because their payload
     * does not fit the Endpoint Context. */
    ULONG PortSpeedSuper;
    ULONG SlotSpeedSuper;
    ULONG PortSpeedSuperPlus;
    ULONG SsWarmResets;
    ULONG SsResetsConverted;
    ULONG SsLinksGivenUp;
    ULONG SsDevicesOnUsb2;
    ULONG SsBosMissing;
    ULONG SsEndpointsEsitRefused;

    /* The SuperSpeed port's hold, appended: holds begun by kind - identified
     * and companion-paired (releasable), unidentified (no serial, no
     * descriptor, a failed identity read: until the next start), orphan - then
     * holds released, companion visits by some other device, send-back
     * requests refused, and holds dropped by a controller reset that took the
     * port out of SS.Disabled. */
    ULONG HoldsPaired;
    ULONG HoldsUnidentified;
    ULONG HoldsOrphan;
    ULONG HoldsReleased;
    ULONG HoldCompanionOthers;
    ULONG HoldRequestsRefused;
    ULONG HoldsDropped;

    /* SuperSpeed hubs, appended after the hold. The
     * SuperSpeed halves configured; hub pairs that look like the two halves
     * of one unit (a counter and nothing more); SET_HUB_DEPTH refused (the
     * hub not served); warm resets of SuperSpeed hub ports, and links given
     * up after the per-port budget - the device left to the hub's USB 2.0
     * half; C_PORT_CONFIG_ERROR seen; and devices behind a SuperSpeedPlus
     * hub given a SuperSpeedPlus Protocol Speed ID from the extended port
     * status, or given SuperSpeed's because none matched the rate. */
    ULONG SsHubsStarted;
    ULONG SsHubPairs;
    ULONG SsHubDepthRefused;
    ULONG SsHubWarmResets;
    ULONG SsHubLinksGivenUp;
    ULONG SsHubConfigErrors;
    ULONG SsHubDevicesPlus;
    ULONG SsHubRateUnmatched;

    /* Event delivery, appended. The three values as read (XHCI_POLL_NOT_FOUND
     * when not found) and in effect; the delivery and its reason
     * (XHCI_POLL_DELIVERY_*, XHCI_POLL_R_*), set at start and again at the
     * dead-line move; the pin's read status and value; the poller's role, the
     * period it last armed and the bus state that chose it (XHCI_POLL_BUS_*);
     * its runs and the runs that drained an event; the opportunistic peeks and
     * their hits; promotions, parks and kicks; arms replaced as displaced; the
     * shortest and longest interval between two runs (XHCI_POLL_NOT_FOUND
     * until one) and the intervals discarded; the watcher's looks, asserted
     * looks and stale pairs; the move (0 or 1); the attempts to retire the
     * line and the retirement's state (XHCI_POLL_RETIRED_*); and a start that
     * cleared a leftover PCI Interrupt Disable. Written at start before the
     * poller runs, then under the controller lock or PollLock (the poller's
     * own words). */
    ULONG IntrModeRead;
    ULONG IntrMode;
    ULONG IntrDelivery;
    ULONG IntrReason;
    ULONG IntrPinStatus;
    ULONG IntrPin;
    ULONG PollIdleMsRead;
    ULONG PollIdleMs;
    ULONG PollActiveMsRead;
    ULONG PollActiveMs;
    ULONG PollRole;
    ULONG PollPeriodLast;
    ULONG PollStateLast;
    ULONG PollRuns;
    ULONG PollRunsWithEvents;
    ULONG PollPeeks;
    ULONG PollPeekHits;
    ULONG PollPromotions;
    ULONG PollParks;
    ULONG PollKicks;
    ULONG PollArmsDisplaced;
    ULONG PollIntervalMinMs;
    ULONG PollIntervalMaxMs;
    ULONG PollIntervalsDiscarded;
    ULONG WatchLooks;
    ULONG WatchAsserted;
    ULONG WatchStalePairs;
    ULONG LineMoves;
    ULONG LineRetireAttempts;
    ULONG LineRetireState;
    ULONG IntxDisableCleared;
    /* The move's mask: 1 when both enables read back
     * down at the move's retirement attempt, whatever its IP step did. */
    ULONG LineMoveMasked;
    /* The three values' read status apart from their values:
     * XHCI_POLL_FOUND_* bits. */
    ULONG IntrValuesFound;

    /* Message-signalled interrupts on Vista and 7, appended: where the
     * IoConnectInterruptEx pair came from (HCD_MSI_ROUTINES_*); the
     * messages connected and the capability read (XHCI_POLL_DELIVERY_*);
     * the connection's NTSTATUS; the raw list's message descriptors; the
     * x86 helper's binding (XHCI_HLPR_STATE_*), its looks, the last
     * look's NTSTATUS and refusal (XHCI_HLPR_REFUSE_*; a bad routine pair
     * is not one of them but the MSI service's verdict, HlprMsiVerdict at
     * word 197) and the helper's
     * version; the last requirements filter's sequence, the list's class
     * (XHCI_MSI_CLASS_*), the outcome (XHCI_MSI_OUT_*), the mode it used
     * as read (XHCI_POLL_NOT_FOUND when not found), its configurations,
     * message and line members, and the descriptors a strip removed.
     * Written at each start, after the counters are zeroed, from the
     * controller's own record, and at each later filter. */
    ULONG MsiRoutines;
    ULONG MsiMessages;
    ULONG MsiCapability;
    ULONG MsiConnectStatus;
    ULONG MsiDescriptors;
    ULONG Msi86State;
    ULONG Msi86Looks;
    ULONG Msi86Status;
    ULONG Msi86Refusal;
    ULONG Msi86HelperVersion;
    ULONG MsiFilterSeq;
    ULONG MsiFilterClass;
    ULONG MsiFilterOutcome;
    ULONG MsiFilterMode;
    ULONG MsiFilterLists;
    ULONG MsiFilterMessages;
    ULONG MsiFilterLines;
    ULONG MsiFilterStripped;
    /* Selective suspend, stage A, appended contiguous at word 114, after the
     * MSI words, so stage B's follow them: the switch as read (0 absent, 1 a
     * DWORD, 2 another type) and in effect; the sequences begun by kind and
     * how they ended, the last refusal's reason (XHCI_SUSP_WHY_*); the
     * remote-wake feature set and cleared; wake events, those that claimed
     * nothing and the WAIT_WAKEs they completed; samples of another device
     * generation; D-IRPs pended, stale-epoch Dx completed and slow IRPs
     * deferred; the idle notification's batches, callbacks called and
     * returned, entries skipped, client cancels, callbacks abandoned and PDOs
     * quarantined; and log lines past the start's budget (hcd_susp.c). Thread
     * plainly, dispatch interlocked or under the controller lock, as above. */
    ULONG SuspSwitchRead;
    ULONG SuspSwitch;
    ULONG SuspSuspendsBegun;
    ULONG SuspResumesBegun;
    ULONG SuspWakesBegun;
    ULONG SuspSuspended;
    ULONG SuspActive;
    ULONG SuspRefused;
    ULONG SuspRefusedReason;
    ULONG SuspUncertain;
    ULONG SuspGone;
    ULONG SuspArms;
    ULONG SuspDisarms;
    ULONG SuspWakeEvents;
    ULONG SuspWakeUnclaimed;
    ULONG SuspWaitWakesCompleted;
    ULONG SuspStaleSamples;
    ULONG SuspDxPended;
    ULONG SuspDxStale;
    ULONG SuspSlowDeferred;
    ULONG IdleBatches;
    ULONG IdleCalls;
    ULONG IdleReturns;
    ULONG IdleSkips;
    ULONG IdleCancels;
    ULONG IdleAbandoned;
    ULONG IdleQuarantined;
    ULONG SuspNotesSuppressed;
    /* Selective suspend, stage B, appended contiguous at word 142:
     * FUNCTION_SUSPEND with options 03h the device took and arm steps whose
     * request was not taken; options 0 taken and disarms not taken (the device
     * cycled); SuperSpeed hub ports observed in U3 and verified back in U0;
     * GetStatus(interface) answered, failed (a STALL, failure or short answer)
     * and the capable bits they found; configurations with a function past
     * interface 31; FUNCTION_WAKE notifications received for a device, dropped
     * at receipt with the window closed, taken as a suspension's wake, taken
     * by a hub port's observation or a refusal's end, emptied by a closing
     * window or taken for a device not suspended, and naming no PDO's first
     * interface or one past 31; Device Notifications dropped with the switch
     * on (another type, or a slot with no device); and WAIT_WAKEs a
     * configuration left without a wake function. The DPC's under the
     * controller lock, the thread's plainly or under it. */
    ULONG SsSuspArms;
    ULONG SsSuspArmRefused;
    ULONG SsSuspDisarms;
    ULONG SsSuspDisarmFailed;
    ULONG SsSuspHubU3;
    ULONG SsSuspHubResumes;
    ULONG SsSuspCapReads;
    ULONG SsSuspCapFailed;
    ULONG SsSuspCapable;
    ULONG SsSuspFarInterfaces;
    ULONG FuncWakeEvents;
    ULONG FuncWakeClosed;
    ULONG FuncWakeAsEvent;
    ULONG FuncWakeInSequence;
    ULONG FuncWakeIgnored;
    ULONG FuncWakeUnattributed;
    ULONG DevNotifyDropped;
    ULONG SsSuspCapSettled;
    /* Composite devices as devnodes, appended at word 160: composite-parent
     * PDOs created, and function PDOs re-presented in place at a composite
     * FDO's start. The thread's plain writes. */
    ULONG CompositeParents;
    ULONG CompositeRepresented;
    /* USB 2.0 speed IDs behind a hub (the exception to decoding a port's
     * speed from its own PSI table), appended at word 162:
     * RdcUsbUsb2HubSpeedFallback as read (0 absent, 1 a DWORD, 2 another
     * type) and the policy in effect (1 on); every behind-hub placement
     * refused for want of a speed ID, USB 2.0 or SuperSpeed hub alike; each
     * placement that took the default ID; and the Slot IDs that hold a
     * device placed so, bit (Slot ID - 1) - not kept here (this word stays
     * 0) but computed by the door from the live records as it copies the
     * block (hcd_door.c). The start's writes and the thread's plain ones. */
    ULONG Usb2HubSpeedSwitchRead;
    ULONG Usb2HubSpeedFallbackOn;
    ULONG TopoBehindHubNoSpeed;
    ULONG Usb2HubSpeedFallbacks;
    ULONG Usb2HubSpeedFallbackSlots;
    /* Stream endpoints, appended at word 167: the soft retry's Reset Endpoints
     * for a stream's TD; stream rings a port reset or a recycle restarted at
     * their base; whether QEMU's stream-context quirk is armed on this
     * controller (1 on PCI 1B36:000D alone, set at each start); the Set TR
     * Dequeue commands that quirk completed; its resyncs that could not
     * finish, each failing the Stop or Reset Endpoint it followed; and the
     * extra Stop Endpoints QEMU's own device wakeup cost by restarting a
     * stopped endpoint. The thread's plain writes. */
    ULONG StreamRetryResets;
    ULONG StreamRingRestarts;
    ULONG QemuStreamQuirk;
    ULONG QemuStreamResyncs;
    ULONG QemuStreamResyncFailed;
    ULONG QemuStreamRestops;
    /* Controllers below xHCI 1.0, appended at word 173, each 0xFFFFFFFF from
     * HcdCountersStart until written ("not read"): the versions
     * (XhciVersionPairWord - bits 15:0 the register's HCIVERSION, 31:16 the
     * effective one, written from the start's version read whether or not its
     * check refused); RdcUsbXhciAccept096 as read (the DWORD, or 0xFFFFFFFF
     * absent or of another type); and the policy (XhciVersionPolicyWord - the
     * floor, the TD Size form, the qemu override, and bit 21 once the versions
     * word was written, which is what tells a register that read all ones from
     * one never read). The start's writes. */
    ULONG HciVersions;
    ULONG HciAccept096Value;
    ULONG HciVersionPolicy;
    /* A finer system timer while polling, appended contiguous at word 176:
     * RdcUsbPollFineTimer as read (XHCI_POLL_NOT_FOUND when not found) and in
     * effect; where the routine came from (XHCI_POLL_TMR_SRC_*) and the timer
     * thread's state (XHCI_POLL_TMR_THREAD_*); whether a request is held, the
     * holds, the releases, those a boundary forced, the holds a boundary
     * raced, and the poll runs whose interval crossed a call; the value asked
     * (100 ns) and what the last TRUE and the last FALSE returned; the last
     * release's cause (XHCI_POLL_TMR_CAUSE_*); the time held in this start in
     * whole ms, saturating; the phase observations, RELEASED then HELD, each
     * its count, sum in whole ms (saturating) and late intervals; and the x86
     * helper's two service verdicts (XHCI_HLPR_SVC_*). The thread's writes
     * under the controller lock, the DPC's under it and PollLock, the start's
     * before the thread. */
    ULONG TmrSwitchRead;
    ULONG TmrSwitch;
    ULONG TmrSource;
    ULONG TmrThread;
    ULONG TmrHeld;
    ULONG TmrHolds;
    ULONG TmrReleases;
    ULONG TmrReleasesForced;
    ULONG TmrHoldsRaced;
    ULONG TmrObsCrossed;
    ULONG TmrDesired;
    ULONG TmrActualHeld;
    ULONG TmrActualReleased;
    ULONG TmrReleaseCause;
    ULONG TmrHeldMs;
    ULONG TmrObsReleasedCount;
    ULONG TmrObsReleasedSumMs;
    ULONG TmrObsReleasedLate;
    ULONG TmrObsHeldCount;
    ULONG TmrObsHeldSumMs;
    ULONG TmrObsHeldLate;
    ULONG HlprMsiVerdict;
    ULONG HlprTimerVerdict;
    /* Linux's xHCI controller quirks, appended contiguous at word 199: one
     * packed word per value in xhci_quirk.h's order (XHCI_QK_*: the mode, its
     * normalization, the match, the effective policy, an override, the last
     * outcome and its reason, the value read - xhci_quirk.h, "One packed
     * word"), written at each start and at each action; then the PCI revision
     * (configuration byte 08h, logged, never matched) and the vendor and
     * device dword the lists were matched against; then the counts, copied
     * from the extension's quirk state by the thread's poll (hcd_log.c):
     * messages RdcUsbXhciMsiAvoid refused, suspend halts past 32 ms, the halt
     * delays made, the suspends that skipped their save, the stuck links
     * warm-reset, the padded stream blocks, the No Ops placed, the isochronous
     * Successes dropped, the interrupt endpoints RdcUsbXhciTiIntervalCap
     * capped, the ASMedia writes made and given up, the AMD bit's clears and
     * skips, the shutdown's EHCI writes and HCRSTs, and its log flushes
     * acknowledged drained, acknowledged with the sink off, and not
     * acknowledged. */
    ULONG QuirkMsiAvoid;
    ULONG QuirkStreamsOff;
    ULONG QuirkResumeReinit;
    ULONG QuirkShutdownToEhci;
    ULONG QuirkShutdownReset;
    ULONG QuirkHaltDelay;
    ULONG QuirkHaltTimeout;
    ULONG QuirkAsmediaFlow;
    ULONG QuirkTiIntervalCap;
    ULONG QuirkStuckLinkReset;
    ULONG QuirkStreamRingPad;
    ULONG QuirkControlLinkNoOp;
    ULONG QuirkIsochSuccess;
    ULONG QuirkAmdSuspendBit;
    ULONG QuirkPciRevision;
    ULONG QuirkIdentity;
    ULONG QuirkMsiRefused;
    ULONG QuirkHaltsLong;
    ULONG QuirkHaltDelays;
    ULONG QuirkSavesSkipped;
    ULONG QuirkStuckLinkResets;
    ULONG QuirkPaddedBlocks;
    ULONG QuirkLinkNoOps;
    ULONG QuirkIsochDropped;
    ULONG QuirkTiCapped;
    ULONG QuirkAsmWrites;
    ULONG QuirkAsmGiveUps;
    ULONG QuirkAmdBitClears;
    ULONG QuirkAmdBitSkips;
    ULONG QuirkShutEhciWrites;
    ULONG QuirkShutResets;
    ULONG QuirkShutFlushes;
    ULONG QuirkShutFlushSinkOff;
    ULONG QuirkShutFlushUnacked;
    /* Endpoint rings held until the controller drops them, appended at
     * word 233: the pool rings
     * held now, copied at each poll from the pool's own array - flat across
     * any number of interface switches that end where they began; pipes
     * held closed for an endpoint the controller may still have enabled
     * (stale), and held after a command whose completion was never seen
     * (pinned, until the slot goes); stale ones a later proof released;
     * selects that put the old pipes back after a refused or unissued
     * command; SELECT_INTERFACEs a one-setting STALL ended in success
     * through the clears; the rollbacks issued after a STALL, and those
     * whose clears completed so the old pipes were put back. The thread's
     * plain writes, the first under the controller lock at the poll. */
    ULONG PoolRingsInUse;
    ULONG RingsRetained;
    ULONG RingsPinned;
    ULONG RingsReleased;
    ULONG SelectsReattached;
    ULONG SelectStallSuccesses;
    ULONG SelectRollbacks;
    ULONG SelectRollbacksReopened;
    /* The composite devnode's own SELECT_CONFIGURATION, appended at word
     * 241: selects the parent
     * PDO recorded; selects it refused, and composite FDO starts whose own
     * sequence failed before the select reached it; endpoints of recorded
     * selects whose matched bInterval differs from the device's, and those
     * that did not match at all; function endpoints built from a record's
     * byte that differs from the device's. The parent's dispatch counts the
     * first four interlocked; the thread the last, plainly. */
    ULONG CompositeSelects;
    ULONG CompositeSelectRefused;
    ULONG CompositeRewrites;
    ULONG CompositeMismatches;
    ULONG CompositeIntervals;
    /* The storage transport decisions, appended at word 246:
     * one per XHCI_XPORT_WHY_* but NOT_UAS, in that order - UAS chosen of
     * the two, UAS alone, UAS alone with the force value set, Bulk-Only by
     * the force value, Bulk-Only for want of streams at SuperSpeed, and no
     * transport (UAS alone at SuperSpeed without streams). Counted by the
     * thread, plainly, at each PDO's creation (a function made again
     * included). */
    ULONG XportUas;
    ULONG XportUasOnly;
    ULONG XportUasOnlyForced;
    ULONG XportBotForced;
    ULONG XportBotNoStreams;
    ULONG XportNoStreams;
    /* The command-state checker (hcd_strict.c), appended at word 252: how
     * RdcUsbXhciCommandCheck
     * was read (0 absent, 1 a DWORD taken, 2 another type) and whether
     * the checker runs this start, written by the start (hcdReadValues);
     * then the commands checked, the preconditions a conforming xHC would
     * refuse, the spec's "undefined behavior" cases, and the commands
     * answered Slot Not Enabled, Parameter or Context State Error,
     * written by the thread, plainly, before and after each command. */
    ULONG StrictSwitchRead;
    ULONG StrictOn;
    ULONG StrictChecked;
    ULONG StrictViolations;
    ULONG StrictUndefined;
    ULONG StrictRefusals;
    /* A line another device holds asserted, named at the start, appended
     * at word 258,
     * written by the start before the connection on 98 SE and ME alone:
     * the walk's XHCI_POLL_HELD_* outcome (0 not looked for), the
     * functions read, the candidates not confirmed, the holder - bus
     * 15:8, device 7:3, function 2:0, its vendor 15:0 and device 31:16 -
     * and the Interrupt Line value compared. Diagnostic only. */
    ULONG HeldScan;
    ULONG HeldFunctions;
    ULONG HeldCandidates;
    ULONG HeldBdf;
    ULONG HeldId;
    ULONG HeldIrq;
    /* RdcUsbInterruptMode 4, appended at word 264, written by the start
     * (the values, the claim, the connection), by the controller thread's
     * brake look and by the lost connection's latch: RdcUsbMsiStrategy,
     * RdcUsbMsiIsaIrq, RdcUsbMsiShare, RdcUsbMsiPools, RdcUsbMsiInputFirst,
     * RdcUsbMsiInputLast and RdcUsbMsiInputBudget as read (FFFFFFFFh not
     * found or not read); the IRQ or input claimed or joined (0 none),
     * the functions on the claim, the claim's status, its Sci and Sources,
     * the picker's reason for each IRQ 0 to 15 a byte each (IRQ 4n in 7:0
     * of the n-th word); the vector; the stranded events this lifetime;
     * the lost connection's cause (HCD_MSG4_LOST_*); the claim's brake
     * counts and this function's own at the last look; the functions in
     * the image's refusal table (the latch one more); and the claim's
     * upper half - the pools scanned, the range, the I/O APICs and their
     * count, the highest input given a vector, the last translated and
     * its detail, the budget, the inputs this claim charged and the boot's
     * charges after it, the inputs refused for the budget, and the first
     * upper input refused in scope (input 15:8, reason 7:0). */
    ULONG Msg4Strategy;
    ULONG Msg4IsaIrq;
    ULONG Msg4Share;
    ULONG Msg4Pools;
    ULONG Msg4InputFirst;
    ULONG Msg4InputLast;
    ULONG Msg4Budget;
    ULONG Msg4Irq;
    ULONG Msg4Members;
    ULONG Msg4ClaimStatus;
    ULONG Msg4Sci;
    ULONG Msg4Sources;
    ULONG Msg4IrqReason0;
    ULONG Msg4IrqReason1;
    ULONG Msg4IrqReason2;
    ULONG Msg4IrqReason3;
    ULONG Msg4Vector;
    ULONG Msg4Stranded;
    ULONG Msg4Lost;
    ULONG Msg4BrakeEntries;
    ULONG Msg4BrakeStray;
    ULONG Msg4BrakeRun;
    ULONG Msg4MemberEntries;
    ULONG Msg4MemberStray;
    ULONG Msg4Refused;
    ULONG Msg4PoolsScanned;
    ULONG Msg4HighFirst;
    ULONG Msg4HighLast;
    ULONG Msg4HighIoApics;
    ULONG Msg4HighIoApicCount;
    ULONG Msg4HighEnd;
    ULONG Msg4HighLastInput;
    ULONG Msg4HighDetail;
    ULONG Msg4HighBudget;
    ULONG Msg4HighNew;
    ULONG Msg4HighSpent;
    ULONG Msg4HighBudgetRefused;
    ULONG Msg4HighFirstRefused;
    /* A stream endpoint's dequeues checked after a cancel, appended at
     * word 302: the read-backs of a stream just set and of the other
     * streams placed; the read-backs that differed, the Set TR Dequeues
     * sent again for them, the devices given up (either check,
     * RdcUsbXhciStreamDequeueRepair 1), the
     * positions the controller could not hold, and the holdable ones the
     * settle could not place (past a TD whose completion had not come). */
    ULONG StreamDeqChecked;
    ULONG StreamDeqMismatch;
    ULONG StreamDeqResent;
    ULONG StreamDeqGiveUps;
    ULONG StreamDeqUnplaced;
    ULONG StreamDeqUnsettled;
    /* The later client contract at this controller's device PDOs,
     * appended at word 308: the
     * USBD V1 interface answered and refused, the capability requests
     * answered and refused, the stream URBs served (opens, closes) and
     * refused, and two image-wide figures
     * the door writes at the read (no path increments them here): the
     * client URBs the bus's allocators hold and the frees refused as not
     * the bus's. Then every QUERY_INTERFACE a device PDO did not answer and
     * every internal IOCTL it refused (before the notes' dedup), and every
     * short IN transfer completed as USBD_STATUS_ERROR_SHORT_TRANSFER.
     * Dispatch and completion writers interlock; the thread's open and
     * close counts are plain. */
    ULONG UsbdxV1Answered;
    ULONG UsbdxV1Refused;
    ULONG UsbdxCapAnswered;
    ULONG UsbdxCapRefused;
    ULONG UsbdxStreamOpens;
    ULONG UsbdxStreamCloses;
    ULONG UsbdxStreamRefused;
    ULONG UsbdxClientUrbs;
    ULONG UsbdxForeignFrees;
    ULONG PdoQiUnanswered;
    ULONG PdoIoctlRefused;
    ULONG XferShortRefused;
    /* A controller whose stream Set TR Dequeue moves another stream, from word
     * 320: 1 when the controller is flagged; the stream commands the backstop
     * refused (0 unless the design has a defect); the endpoints that came to
     * owe a withheld position; the stream opens acknowledged to the contract;
     * the Error exits sent. Thread only. */
    ULONG StreamDeqUntrusted;
    ULONG StreamDeqWithheld;
    ULONG StreamDebts;
    ULONG StreamContractOpens;
    ULONG StreamErrorExits;
    /* At word 325: RdcUsbXhciStreamDequeueAvoid's packed word, the
     * fifteenth quirk value's, in the form of words 199 to 212
     * (xhci_quirk.h, XhciQuirkPacked). Copied with them. */
    ULONG QuirkStreamDequeueAvoid;
    /* At words 326 to 365: the logical timers' lateness (xhci_timers.h): for
     * timer i, the largest at 326 + i and the four bins (on time, within
     * the host's tick, within 50 ms, later) at 334 + 4i, saturating.
     * Copied by XhciTimersPublish. */
    ULONG TimerLateMax[8];
    ULONG TimerLate[32];
    /* At word 366, appended (design record 0072, section 8): the root
     * ports' enumeration note bursts their budget refused
     * (XhciEnumNoteCharge, XHCI_ENUM_NOTE_BUDGET), summed over the ports,
     * so that a port fallen quiet still shows what it dropped. Thread. */
    ULONG PortNotesSuppressed;
    ULONG Usb2FlapEngagements; /* word 367, serialized work */
} XHCIHC_COUNTERS, *PXHCIHC_COUNTERS;

XHCI_C_ASSERT(xhcihc_counters_all_ulong,
              sizeof(XHCIHC_COUNTERS) == 368 * sizeof(ULONG));

struct _XHCI_CORE;
/* Exclusive attempted-start work, no contract lock; nonwaiting. Call
 * before settlement counts and exclude poll/snapshot/start/stop. */
VOID HcdCountersStartBegin(struct _XHCI_CORE *core);

/* Serialized work, no lock held; controller then timer acquired internally.
 * Nonwaiting; state borrowed for this call only. */
VOID XhciCountersPoll(struct _XHCI_CORE *core);

#endif /* XHCI_COUNTERS_H */
