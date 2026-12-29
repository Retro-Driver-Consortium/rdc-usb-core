/*
 * xhci_timers.h - the core's logical timers (record 0034, its first step):
 * each a deadline on the host's wrapping millisecond clock (RdcuSvcClockMs),
 * served by the core's deferred run XhciTimersRun, which one host request
 * (RdcuSvcDeferAt) brings; and the bookkeeping of that one delivery, the
 * same for every host (the record's rundown and handshake). Written new;
 * the record's third step adds the controller's other timers
 * (xhci_ctltimers.c), a timer shut on its own and a cancel.
 */

#ifndef XHCI_TIMERS_H
#define XHCI_TIMERS_H

#include "xhci_types.h"
#include "rdcuhost.h"

/* The logical timers, by index: their count and the counter block's room
 * for them (record 0034, section 4.7). The index is also the timer's place
 * in the counter block's lateness words. */
#define XHCI_TIMER_WATCHDOG         0UL     /* the command engine's watchdog */
#define XHCI_TIMER_STAGE_RETRY      1UL     /* staging's retry               */
#define XHCI_TIMER_STAGE_HOLD       2UL     /* the test build's hold poll    */
#define XHCI_TIMER_FRAME            3UL     /* the frame counter's sampler   */
#define XHCI_TIMER_TOL              4UL     /* the tolerance clock           */
#define XHCI_TIMER_POLL             5UL     /* the poller (step 4)           */
#define XHCI_TIMER_COUNT            6UL
#define XHCI_TIMER_COUNT_MAX        8UL
#define XHCI_TIMER_CONTEXT_BYTES    32UL
/* The longest interval an arm may ask, and so the longest any deadline is
 * outstanding: under half the clock's range (section 4.3). */
#define XHCI_TIMER_LIMIT_MS         0x7FFFFFFFUL
/* The lateness bins: on time; up to the host's tick; up to 50 ms; later. */
#define XHCI_TIMER_LATE_BINS        4UL
#define XHCI_TIMER_LATE_SOON_MS     50UL

/* What XhciTimerArm did. */
#define XHCI_TIMER_ARM_MADE         0UL     /* armed, a pending arm replaced  */
#define XHCI_TIMER_ARM_STALE        1UL     /* older than the one armed: kept
                                             * the armed one, counted          */
#define XHCI_TIMER_ARM_REFUSED      2UL     /* closed or the timer shut, a bad
                                             * index or context, or past the
                                             * interval's bound                */

/* A timer's callback: the owner the table was opened with, and the copy of
 * the arm's context. Runs in deferred context, the table lock not held, no
 * lock of the contract held on entry. */
typedef VOID XHCI_TIMER_FIRE(PVOID owner, PVOID context);
/* Whether an incoming context is older than the one armed (a stale arm). */
typedef ULONG XHCI_TIMER_OLDER(const UCHAR *context, ULONG contextLength,
                               const UCHAR *heldContext, ULONG heldLength);

typedef struct _XHCI_TIMER {
    ULONG Armed;
    ULONG Deadline;                 /* on RdcuSvcClockMs, while Armed       */
    ULONG Identity;                 /* the arm's sequence number            */
    ULONG ClaimedDue;               /* the deadline of the arm last claimed */
    XHCI_TIMER_FIRE *Fire;
    XHCI_TIMER_OLDER *Older;
    ULONG ContextLength;
    UCHAR Context[XHCI_TIMER_CONTEXT_BYTES];
    ULONG Arms;
    ULONG Superseded;
    ULONG Stale;
    ULONG Refused;
    ULONG Fired;
    ULONG LateMax;
    ULONG Late[XHCI_TIMER_LATE_BINS];
    ULONG Shut;                     /* no arm made (XhciTimersShut)         */
    ULONG Firing;                   /* claimed by a run, its callback not
                                     * yet back                             */
    ULONG Claimed;                  /* the Identity a run last claimed or a
                                     * cancel took back                     */
} XHCI_TIMER;

/* The table, one per controller, in the core's state. Every word is under
 * the table lock (HcdTimerLock), the innermost of the core's locks. */
typedef struct _XHCI_TIMERS {
    PVOID Host;                     /* the host's handle                    */
    PVOID Owner;                    /* handed to every callback             */
    ULONG Closed;
    ULONG Running;                  /* a run is inside XhciTimersRun        */
    ULONG Owed;                     /* a run came while one was inside      */
    ULONG Sequence;
    ULONG TickMs;                   /* the host's tick, for the bins        */
    ULONG Runs;
    ULONG RunsEmpty;                /* runs that served nothing             */
    ULONG RunsOwed;
    XHCI_TIMER Timer[XHCI_TIMER_COUNT];
#if defined(XHCI_FLAVOUR_QEMU)
    ULONG WatchdogMute;
    ULONG WatchdogMutedArms;
#endif
} XHCI_TIMERS, *PXHCI_TIMERS;

/* What a made arm was given, under the table lock: its number in the
 * table's order of arms and its deadline on the clock. */
typedef struct _XHCI_TIMER_ARMED {
    ULONG Sequence;
    ULONG Deadline;
} XHCI_TIMER_ARMED;

#if defined(XHCI_FLAVOUR_QEMU)
#define XHCI_TIMER_ARM_MUTED 3UL
/* Context: work; timer lock released on entry. */
VOID XhciTimerMuteWatchdog(PXHCI_TIMERS t, ULONG mute);
/* Context: deferred or work; timer and controller locks released. */
ULONG XhciTimerArmWatchdog(PXHCI_TIMERS t, ULONG milliseconds,
                           const VOID *context, ULONG contextLength,
                           XHCI_TIMER_FIRE *fire, XHCI_TIMER_OLDER *older,
                           XHCI_TIMER_ARMED *armed);
#endif

/* The rung a watched sequence last armed (issue 0012; record 0034, section
 * 4.6): written under the owner's lock when an arm is made, read under it,
 * never replaced by an older arm's (XhciTimerRungPublish). */
typedef struct _XHCI_TIMER_RUNG {
    ULONG Valid;
    ULONG Epoch;
    ULONG Generation;
    ULONG Phase;
    ULONG Attempt;
    ULONG Sequence;                 /* the arm's XHCI_TIMER_ARMED.Sequence  */
    ULONG Deadline;                 /* the armed deadline itself            */
} XHCI_TIMER_RUNG;

/* At each start, before any arm: every timer disarmed and every count
 * zeroed, the table open. Context: work; the table not in use. */
VOID XhciTimersOpen(PXHCI_TIMERS t, PVOID host, PVOID owner, ULONG tickMs);
/* The table closed: no arm is made and no run serves anything from here.
 * Context: any; no lock of the core held. Never waits. */
VOID XhciTimersClose(PXHCI_TIMERS t);
/* The timers of `mask` (bit i for timer i) shut while the table stays open
 * for the others: each disarmed, no arm of it made from here. Returns the
 * mask of those whose callback is running (claimed by a run and not yet
 * back), which the caller waits out by calling again until it returns 0.
 * Undone only by XhciTimersOpen. Context: any; no lock of the core held.
 * Never waits. */
ULONG XhciTimersShut(PXHCI_TIMERS t, ULONG mask);
/* Timer `index`'s latest arm taken back: 1 when it will never be served
 * (disarmed here, or dropped by a close or a shut before any run claimed
 * it), 0 when a run claimed it (its callback runs or has run) or there is
 * no arm to take back: a kernel timer's cancel's answer. Context: any; no
 * lock of the core held, or any but the table lock. Never waits. */
ULONG XhciTimerCancel(PXHCI_TIMERS t, ULONG index);
/* Arms timer `index` for `milliseconds` from now with a copy of `context`;
 * an arm already pending is replaced, unless `older` says the incoming
 * context is older than its (stale). Asks the host for the earliest run.
 * A made arm's number and deadline are written to *armed when it is not
 * NULL. Context: deferred or work; no lock of the core held, or any but
 * the table lock. Never waits. */
ULONG XhciTimerArm(PXHCI_TIMERS t, ULONG index, ULONG milliseconds,
                   const VOID *context, ULONG contextLength,
                   XHCI_TIMER_FIRE *fire, XHCI_TIMER_OLDER *older,
                   XHCI_TIMER_ARMED *armed);
/* The deferred run: serves every due timer once, in the order of their
 * deadlines on the wrapping clock (the lower index on a tie), each
 * claimed with its context copied under the table lock and fired with the
 * lock released; a run that finds another inside records owed work and
 * returns, and the one inside passes again; at its end the earliest
 * deadline is asked of the host, even when nothing was served. Context:
 * deferred; no lock of the contract held on entry. */
VOID XhciTimersRun(PXHCI_TIMERS t);
/* The lateness words copied into the counter block: lateMax[i] and
 * late[i * XHCI_TIMER_LATE_BINS + bin], for XHCI_TIMER_COUNT_MAX timers.
 * Context: deferred or work; the controller lock held or not, the table
 * lock not held. */
VOID XhciTimersPublish(PXHCI_TIMERS t, PULONG lateMax, PULONG late);
/* A made arm's rung published (1) or kept out (0), under the owner's lock:
 * an arm publishes after its arm returns, so two arms can publish out of
 * the order they were made in; the rung held is kept when it is newer in
 * the watchdog's order of arms (epoch, then generation, both modular, then
 * phase, then attempt: XhciCmdTimerOlder's order), or of the same rung and
 * not older in the table's order of arms (Sequence, modular). The deadline
 * published is the armed one. Pure. */
ULONG XhciTimerRungPublish(XHCI_TIMER_RUNG *rung, const XHCI_TIMER_ARMED *armed,
                           ULONG epoch, ULONG generation, ULONG phase,
                           ULONG attempt);
/* Whether a rung of the sequence (epoch, generation) is armed and moving:
 * its deadline ahead, or passed within graceMs. Pure. */
ULONG XhciTimerRungMoving(const XHCI_TIMER_RUNG *rung, ULONG epoch,
                          ULONG generation, ULONG now, ULONG graceMs);

/* A synchronous waiter's decision (issue 0012; record 0034, its waiter),
 * taken at every look, in each of its phases: give up (1) once the absolute
 * bound fixed at the submit is reached, whatever the ladder publishes;
 * before it, only when the nominal wait is over (nominalOver) and the
 * sequence's rung is not moving (no rung of this epoch and generation, or
 * its deadline passed by more than graceMs: a missing, refused or stale
 * arm). Pure. */
ULONG XhciTimerWaitGiveUp(const XHCI_TIMER_RUNG *rung, ULONG epoch,
                          ULONG generation, ULONG now, ULONG bound,
                          ULONG nominalOver, ULONG graceMs);
/* The waiter's next wait, read on the clock immediately before it: sliceMs,
 * or the time left to the bound when that is shorter; 0 once the bound is
 * reached, when no wait begins and the waiter looks again at once. Pure. */
ULONG XhciTimerWaitSlice(ULONG now, ULONG bound, ULONG sliceMs);

/* The command watchdog's order of arms (xhci_cmdtimer.c). */
ULONG XhciCmdTimerOlder(const UCHAR *context, ULONG contextLength,
                        const UCHAR *heldContext, ULONG heldLength);

/* ---- The one delivery each host keeps (record 0034, 4.1 and 4.4) ----
 * Every function is called by the host under its delivery lock, which is
 * never held while the core is called; each answers what the host does
 * next with its own timer. Pure: no service is called. */
typedef struct _XHCI_DEFER {
    ULONG Closed;
    ULONG Pending;                  /* the host's timer is armed            */
    ULONG Running;                  /* its deferred routine is running      */
    ULONG Asked;                    /* a request made while running         */
    ULONG Due;                      /* the armed or asked time, on the clock */
    ULONG InFlight;                 /* armed, queued and running deliveries */
} XHCI_DEFER;

#define XHCI_DEFER_NONE     0UL     /* nothing to do                          */
#define XHCI_DEFER_ARM      1UL     /* arm for *delay ms, at least one       */
#define XHCI_DEFER_EARLIER  2UL     /* cancel the timer; then report the
                                     * cancel's answer to XhciDeferCancelled  */
#define XHCI_DEFER_CANCEL   3UL     /* at the close: cancel the timer and
                                     * report the answer                      */

VOID XhciDeferOpen(XHCI_DEFER *d);
/* A request of RdcuSvcDeferAt: ms from now. */
ULONG XhciDeferAsk(XHCI_DEFER *d, ULONG now, ULONG ms, PULONG delay);
/* The answer of the cancel XHCI_DEFER_EARLIER or XHCI_DEFER_CANCEL asked
 * for: TRUE (the timer stopped) or FALSE (its routine is queued or
 * running and keeps its count). Returns XHCI_DEFER_ARM when the host is to
 * arm again for *delay. */
ULONG XhciDeferCancelled(XHCI_DEFER *d, ULONG stopped, ULONG now,
                         PULONG delay);
/* The routine's entry: returns whether the core is to be called. */
ULONG XhciDeferEnter(XHCI_DEFER *d);
/* The routine's exit, after the core's run: XHCI_DEFER_ARM with *delay
 * when a request came meanwhile; else the delivery's count dropped.
 * *idle is set when no delivery is left. */
ULONG XhciDeferLeave(XHCI_DEFER *d, ULONG now, PULONG delay, PULONG idle);
/* The close: XHCI_DEFER_CANCEL when the timer is armed. *idle is set when
 * no delivery is left. */
ULONG XhciDeferClose(XHCI_DEFER *d, PULONG idle);

/* The table lock, the interim seam's (record 0034, section 4.2): the
 * host's spin lock, innermost. Context: deferred, work. */
RDCU_TOKEN HcdTimerLock(PVOID host);
VOID HcdTimerUnlock(PVOID host, RDCU_TOKEN token);

#endif
