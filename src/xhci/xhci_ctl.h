/*
 * xhci_ctl.h - the xHCI core's start, recovery, containment and stop
 * (record 0039, record 0034's step 6): the interim forms of the
 * contract's entries, which xhci_ctl.c defines, and the calls they still
 * make to the host through the interim seam, each with what removes it,
 * as record 0039 lists them. Written new.
 *
 * Until the candidate moves into src/xhci the entries keep interim
 * names: XhciCtlPrePass is the pre-pass of RdcuCtlWork, called by the
 * host's work loop with its power gate held (question 140).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef XHCI_CTL_H
#define XHCI_CTL_H

#include "xhci.h"
#include "xhci_core.h"

/* ---- The core's entries (xhci_ctl.c) ---------------------------------- */

/*
 * The pre-pass (record 0039, section 4), in hcdPoll's order: the health
 * poll and its escalation, the counters' poll, mode 4's thread half, the
 * recovery, the terminal release, the poller's thread pass, the
 * containment, the retry's step. None of its bodies takes a gate: the host
 * holds its power gate for the whole call (question 140), and calls it
 * only while its controller is present.
 * Context: work; no contract lock held; the host's power gate held. May
 * wait (the recovery's continuations, the containment's proof).
 */
VOID XhciCtlPrePass(PXHCI_CORE hc);

/*
 * The lost-interrupt backstop (record 0039, section 4): the tolerance
 * clock's callback runs it on every tick before it re-arms. One peek
 * under the controller lock and at most one deferred run asked
 * (RdcuSvcKick); never a drain inline. Mode 4's watchdog is reached
 * under the controller lock. Context: deferred; no lock held.
 */
VOID XhciCtlBackstopTick(PXHCI_CORE hc);

/*
 * A resume whose reinitialization failed (record 0039, section 4: the
 * failure transition is the core's): the controller declared failed with
 * its reason recorded, a recovery asked, the host told through the
 * failure notice, which wakes its work entry. Context: work or deferred;
 * the controller lock not held.
 */
VOID XhciCtlResumeFailed(PXHCI_CORE hc);

/*
 * The containment's proof that the controller masters nothing (record
 * 0039, question 143): the Command register read, Bus Master Enable
 * cleared and read back clear, a read of all ones no proof; where it gives
 * none, the tunnel's statement through the seam. Returns XHCI_TOL_PROOF_*.
 * Also the proof of an invalidation no halt has proven (the host's
 * enumeration, until the enumeration moves). Context: work; no lock
 * held.
 */
ULONG XhciCtlProof(PXHCI_CORE hc);

/*
 * A transfer record the core holds (record 0039, section 5; record 0038's
 * helper): its request's own transfer (the record's Client, whose Context
 * is the host's request; record 0047, slice 6) queued once to be told
 * through RdcuSvcXferKept by the next deferred run, the record marked held
 * (Kept), the record and its request retained for the run. A record already held for its submission
 * is not held again. A record whose transfer names DevAddr is not held:
 * it is retired in software once (HcdIoRetireLocked) and a deferred run
 * asked, the contract ending such a transfer (design record 0061, section
 * 6). Returns 1 when it was queued now. Context: any the controller lock
 * is taken in; the controller lock held. Never waits.
 */
ULONG XhciCtlHoldLocked(PXHCI_CORE hc, PHCD_XFER x);

/*
 * Every record of a device's pipes, its streams' included, that is not
 * free, held as XhciCtlHoldLocked holds one: the drain of a device whose
 * transfers name client pages on memory the controller may still master
 * (the kept memory with staging off), which leaves its requests pending.
 * Returns the records queued now. Context: work; no lock held.
 */
ULONG XhciCtlHoldDevice(PXHCI_CORE hc, PHCD_USB_DEVICE dev);

/*
 * Whether the core holds the record (XhciCtlHoldLocked): the completion
 * pass takes a held record off the done list and leaves it, never ending
 * it. Context: any; the controller lock held.
 */
ULONG XhciCtlKeptLocked(PHCD_XFER x);

/*
 * The start's first step in the interim (record 0039, section 3.1, step
 * 1; question 243): the extension reset as every start resets it, the
 * quirks at their defaults, the shutdown's latch cleared, the kept queue
 * reset (RdcuKeptReset) and the core's words of
 * the last start and stop cleared. Called by the host at its start's top,
 * before it reads its settings into the extension, which the contract's
 * RDCU_START will carry instead once the settings move.
 * Context: work; no contract lock held; the host's power gate held.
 */
VOID XhciCtlStartReset(PXHCI_CORE hc);

/*
 * RdcuCtlStart's interim form (record 0039, section 3.1), from the
 * poller's open to admission, the host having mapped the window, opened
 * its DMA, staging's pool and the timers' delivery, connected the
 * interrupt (or settled a polled delivery) and built the resource packet
 * res. In order: the poller opened in its role; RDCU_STEP_BEFORE_RESET;
 * XhciCommandInit and XhciInitController; the tolerance, firmware, quirk
 * and stream values (the host's reads, through the seam); the start
 * generation advanced and STARTED set; RDCU_STEP_BEFORE_ENABLE; unless
 * polled, XhciEnableInterrupts with no lock held; the frame sampler and
 * the tolerance clock armed; admission opened last.
 *
 * A failure (section 3.5): RDCU_E_FAILED with InitStep and InitStatus
 * recorded, or the host's refusal at a step point. Inside the entry, from
 * the reset on, the controller stopped and, not proven, its memory kept;
 * the poller closed; the controller's timers shut; staging's admission
 * closed. No memory freed and the table left open; no admission opened,
 * so the release that follows runs no completion and makes no kept
 * notice. The host then hands the connectors back, disconnects and drains
 * its interrupt, and calls XhciCtlClose and XhciCtlRelease, never
 * XhciCtlStop. Context: work; no contract lock held; the host's power
 * gate held. May wait.
 */
RDCU_STATUS XhciCtlStart(PXHCI_CORE hc, PUSBPORT_RESOURCES res);

/* Work, no contract lock held, with a mapped and owned function. */
ULONG XhciCtlPswSafe(PXHCI_EXTENSION ext);

/* Exclusive lifecycle work, no contract lock held. End helper routing
 * only with current halt/fence proof or a known-gone instance. */
RDCU_STATUS XhciCtlPswEnd(PXHCI_CORE hc, ULONG proven, ULONG gone);

/*
 * RdcuCtlStop's interim form (record 0039, section 3.2): the stop order's
 * steps 1 to 3 and staging's drain. Before it the host has stopped its
 * fine timer, moved the suspend epoch, set its cancel word, run its work
 * entry to idle and joined its thread, and only then entered its power
 * gate; the host's RDCU_STEP_HALTED lets the gate go. In order:
 *
 *   1 staging's admission closed; the watchdog, the frame sampler and
 *     the tolerance clock shut, waited out until no callback of theirs
 *     runs; the retry's burst ended; the poller revoked, closed and its
 *     owed retirement contained, or recorded uncontained; the core's
 *     started word cleared. From here no RdcuSvcIrqSync;
 *   2 with the windows mapped, the interrupts disabled (no lock held:
 *     XhciDisableInterrupts takes the controller lock itself) and the
 *     controller stopped with its bound; not proven, the retention
 *     (XhciFailClosedDma). gone: not a proof; the retention, then one
 *     RdcuSvcBusMasterOff, whose RDCU_OK is a fence;
 *   3 RDCU_STEP_HALTED, its answer ignored;
 *   4 every device dropped (the host's enumeration until it moves), each
 *     transfer on client pages held when not proven and not fenced, one
 *     staged through the core's memory completed from it;
 *   5 staging drained (question 144), then its two timers shut.
 *
 * Returns 1 when the halt was proven, 0 otherwise, the host having been
 * told through RdcuSvcDmaKeep. Its own waits are ended by gone only.
 * Context: work; no contract lock held; the host's power gate held on
 * entry, let go by the host's step. May wait.
 */
ULONG XhciCtlStop(PXHCI_CORE hc, ULONG gone);

/*
 * RdcuCtlClose's interim form (record 0039, section 3.3): the timer table
 * closed and the close's word set, so the deferred entry returns at once
 * from here and no kick, wake, deadline or hold is asked. Before it the
 * host has disconnected its interrupt and waited out every interrupt
 * entry. Context: any. Never waits.
 */
VOID XhciCtlClose(PXHCI_CORE hc);

/*
 * RdcuCtlRelease's interim form (record 0039, section 3.4): for a start
 * that opened admission, every completion still queued run from this work
 * context and the kept queue ended (RdcuKeptEnd: the rest told, then
 * RdcuSvcKeptDone once); for a failed start neither. Then staging closed
 * and the core's memory freed when the halt was proven or left kept (the
 * host's frees, which read its kept word, in the interim). Before it the
 * host has closed and drained its delivery and drained its maps; no
 * deferred run can be running. Context: work; no contract lock held. May
 * wait.
 */
VOID XhciCtlRelease(PXHCI_CORE hc);

/* ---- The calls to the host (the interim seam of record 0039) --------- */

struct _HCD_CONTROLLER;

/* The host's words the bodies read where the work entry's guarantees do
 * not yet hold on this host (record 0039, section 4's table; question
 * 241): powered (in D0, not suspended in D0) and present (not removed).
 * Mode 4's words until mode 4 is settled for the contract: barred (its
 * bar or its loss latched) and lost (its loss latched). Context: any; the
 * controller lock held or not. */
ULONG HcdCtlPowered(struct _HCD_CONTROLLER *hc);
ULONG HcdCtlPresent(struct _HCD_CONTROLLER *hc);
ULONG HcdCtlMsg4Barred(struct _HCD_CONTROLLER *hc);
ULONG HcdCtlMsg4Lost(struct _HCD_CONTROLLER *hc);

/* The pre-pass's host steps, each the host function it was. Context: work;
 * no lock held; the host's power gate held, which none of them takes. */

VOID HcdMsg4LostThread(struct _HCD_CONTROLLER *hc);
VOID HcdMsg4Look(struct _HCD_CONTROLLER *hc);

/* A live mode-4 connection or a retained claim. Work, no contract
 * lock held, nonwaiting, no lock taken. */
ULONG HcdMsg4Live(struct _HCD_CONTROLLER *hc);

/* The containment's host step: the tunnel's statement (*asked set when
 * it was asked; returns whether the path reads back closed). Context:
 * work; no lock held. */
ULONG HcdCtlIsoProof(struct _HCD_CONTROLLER *hc, PULONG asked);

/* The stop's and the release's host steps (record 0039, section 8): the
 * windows mapped (the host's word), the poller closed, every device
 * dropped and parked requests released (the enumeration and the transfer
 * model until they move), the host's own readings and objects of
 * staging after the core's (its test build's counts; its window MDLs and
 * probe; record 0047, slice 8), the wide pool closed and the controller's
 * memory freed or kept (the host's frees, which read its kept word), the
 * completion pass. Context: work;
 * no lock held. */
ULONG HcdCtlWindowsMapped(struct _HCD_CONTROLLER *hc);
/* Core role selection from settled delivery and effective mode.
 * Context: work; no lock held; before poll admission. */
VOID HcdCtlPollOpen(PXHCI_CORE hc);
/* Host settings after controller identity. Work; no lock held. */
VOID HcdCtlStartValues(struct _HCD_CONTROLLER *hc);
ULONG HcdIoParkCloseAll(struct _HCD_CONTROLLER *hc);
VOID HcdDmaClose(struct _HCD_CONTROLLER *hc);
VOID HcdIoDeferred(struct _HCD_CONTROLLER *hc);
/* The kept queue's end (RdcuKeptEnd) made by the host once no completion
 * pass and no tell of its own can run beside it (record 0038's helper:
 * never at the same time as a callback or another tell). Context: work;
 * no lock held. May wait. */
VOID HcdCtlKeptEnd(struct _HCD_CONTROLLER *hc);

/* Backstop drain admission. Deferred, controller lock held. */
ULONG HcdCtlDrainAdmitted(struct _HCD_CONTROLLER *hc);
/* Mode-4 delivery facts. Work/deferred, controller lock held,
 * nonwaiting, takes no lock. */
ULONG HcdMsg4WatchedLocked(struct _HCD_CONTROLLER *hc);
ULONG HcdMsg4ServedLocked(struct _HCD_CONTROLLER *hc);
/* Loss publication. Work/deferred, no lock on entry. The host takes
 * the controller lock for the latch and releases it before waking work. */
VOID HcdCtlMsg4LostStranded(struct _HCD_CONTROLLER *hc);

#if defined(XHCI_FLAVOUR_QEMU)
/* The test build's injection hooks (until the hook table, G17). */
/* The recovery's attempt marked (fault 34's capability decode answering
 * all ones) for its first call, and unmarked after its calls. */
/* The test build's stop reported not proven (its stage fault's bit 0). */
ULONG HcdCtlQemuStopUnproven(struct _HCD_CONTROLLER *hc);
#endif

#endif /* XHCI_CTL_H */
