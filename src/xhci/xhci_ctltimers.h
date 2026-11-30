/*
 * xhci_ctltimers.h - the controller's timers that were the host's own
 * kernel timers, now logical timers of the core's table (xhci_timers.h;
 * record 0034, its third step): the frame counter's sampler, the
 * tolerance clock, staging's retry and the test build's hold poll, each
 * with its period and its rule kept. Written new. The call these timers
 * make to the host is the interim seam's until what it reaches moves: the
 * hold's letting go, which hands a record back to the host's completion
 * pass. The poller's peek is the core's since record 0034, step 4
 * (xhci_poller.c). The
 * lost-interrupt backstop's step is the core's since record 0039
 * (xhci_ctl.c, XhciCtlBackstopTick).
 */

#ifndef XHCI_CTLTIMERS_H
#define XHCI_CTLTIMERS_H

#include "xhci.h"
#include "xhci_core.h"

/* MFINDEX sampled this often, well inside its 2,048-frame lap, so the
 * frame number (XhciFrameNumber's masked delta) loses no lap while the
 * work thread is busy in a long command or control wait. */
#define HCD_FRAME_SAMPLE_MS 500UL

/* The timers the stop shuts at its first step, before staging's drain: the
 * watchdog, the sampler and the clock, which touch the controller. Staging's
 * two serve until its drain has joined them, the table closed after it. */
#define XHCI_TIMERS_CONTROLLER ((1UL << XHCI_TIMER_WATCHDOG) |              \
                                (1UL << XHCI_TIMER_FRAME) |                 \
                                (1UL << XHCI_TIMER_TOL))

/* The sampler and the clock armed, after the controller has started; once
 * per start, the clock's count already 0 (XhciTolStart). Each callback
 * arms its timer again for its period, measured from its run, until the
 * timer is shut or the table closed; the clock's count advances only with
 * an arm made, so a tick never comes once it is shut. Context: work. */
VOID XhciFrameTimerStart(PXHCI_CORE hc);
VOID XhciTolClockStart(PXHCI_CORE hc);
/* Staging's retry timer armed `ms` from now, the arm already counted by
 * the caller (StageTimerArmed, StageTimerSet); refused, that count is
 * taken back as a cancel that stopped it would. The staging lock held. */
VOID XhciStageRetryArmLocked(PXHCI_CORE hc, ULONG ms);
/* At staging's drain: an armed retry that has not begun taken back, its
 * count dropped; one a run claimed drops its own at its end. The staging
 * lock held. */
VOID XhciStageRetryCancelLocked(PXHCI_CORE hc);
#if defined(XHCI_FLAVOUR_QEMU)
/* The hold's first poll armed, HCD_STAGE_HOLD_POLL_MS from now; refused,
 * the hold is given up for this start (spent), its record and its owner
 * count taken back, and 0 returned. The staging lock held. */
ULONG XhciStageHoldArmLocked(PXHCI_CORE hc);
#endif

#endif
